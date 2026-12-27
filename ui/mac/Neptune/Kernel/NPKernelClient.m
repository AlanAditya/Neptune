//
//  NPKernelClient.m
//  Neptune
//
//  Starts the Neptune kernel, a separate program, and talks to it over its
//  stdin and stdout. See kernel/src/main.cpp for the wire protocol.
//

#import "NPKernelClient.h"

@interface NPKernelClient ()
@property (nonatomic, strong, nullable) NSTask *task;
@property (nonatomic, strong, nullable) NSFileHandle *stdInHandle;
@property (nonatomic, strong) NSMutableData *incomingBuffer;
@property (nonatomic, strong) NSMutableDictionary<NSString *, NPKernelOutputHandler> *activeHandlers;
@property (nonatomic, strong) NSMutableDictionary<NSString *, NPKernelRunCompletion> *activeCompletions;
@end

@implementation NPKernelClient

- (instancetype)init {
    self = [super init];
    if (self) {
        _incomingBuffer = [NSMutableData data];
        _activeHandlers = [NSMutableDictionary dictionary];
        _activeCompletions = [NSMutableDictionary dictionary];
    }
    return self;
}

/// The installed kernel (see kernel/README.md); the VS Code extension looks in the same places.
- (nullable NSString *)kernelExecutablePath {
    NSArray<NSString *> *candidates = @[
        NSProcessInfo.processInfo.environment[@"NEPTUNE_KERNEL"] ?: @"",
        [NSHomeDirectory() stringByAppendingPathComponent:@".neptune/bin/neptune-kernel"],
        @"/opt/homebrew/bin/neptune-kernel",
        @"/usr/local/bin/neptune-kernel",
    ];
    for (NSString *path in candidates) {
        if ([NSFileManager.defaultManager isExecutableFileAtPath:path]) {
            return path;
        }
    }
    return nil;
}

- (void)connect {
    if (self.task && self.task.isRunning) {
        return;
    }

    NSString *kernelPath = [self kernelExecutablePath];
    if (!kernelPath) {
        return;
    }
    NSTask *task = [[NSTask alloc] init];
    task.executableURL = [NSURL fileURLWithPath:kernelPath];

    NSPipe *stdInPipe = [NSPipe pipe];
    NSPipe *stdOutPipe = [NSPipe pipe];
    task.standardInput = stdInPipe;
    task.standardOutput = stdOutPipe;
    task.standardError = [NSPipe pipe]; // the kernel's own diagnostics aren't user-facing

    __weak typeof(self) weakSelf = self;
    stdOutPipe.fileHandleForReading.readabilityHandler = ^(NSFileHandle *handle) {
        NSData *data = handle.availableData;
        if (data.length == 0) {
            return;
        }
        [weakSelf handleIncomingData:data];
    };

    // Cells run inside the kernel, so one can take it down. The next run starts a new one.
    task.terminationHandler = ^(NSTask *ended) {
        dispatch_async(dispatch_get_main_queue(), ^{
            NPKernelClient *client = weakSelf;
            if (client.task != ended) {
                return;
            }
            client.task = nil;
            client.stdInHandle = nil;
            [client.incomingBuffer setLength:0];
            [client failActiveRuns:@"The kernel crashed. Its variables are gone; run the cells again."];
        });
    };

    NSError *error = nil;
    if (![task launchAndReturnError:&error]) {
        NSLog(@"NPKernelClient: failed to launch kernel: %@", error);
        return;
    }

    self.task = task;
    self.stdInHandle = stdInPipe.fileHandleForWriting;
}

- (void)restart {
    [self.task.standardOutput fileHandleForReading].readabilityHandler = nil;
    [self.task terminate];
    self.task = nil;
    self.stdInHandle = nil;
    [self.incomingBuffer setLength:0];
    [self failActiveRuns:@"The kernel was restarted."];
    [self connect];
}

- (void)failActiveRuns:(NSString *)reason {
    NSArray<NPKernelRunCompletion> *completions = self.activeCompletions.allValues;
    [self.activeHandlers removeAllObjects];
    [self.activeCompletions removeAllObjects];
    for (NPKernelRunCompletion completion in completions) {
        completion(NO, @[[NPCellOutput outputWithKind:NPCellOutputKindError text:reason]]);
    }
}

- (void)runCellWithIdentifier:(NSString *)identifier
                      language:(NPCellLanguage)language
                        source:(NSString *)source
                 outputHandler:(NPKernelOutputHandler)outputHandler
                    completion:(NPKernelRunCompletion)completion {
    [self connect];

    if (outputHandler) {
        self.activeHandlers[identifier] = [outputHandler copy];
    }
    self.activeCompletions[identifier] = [completion copy];

    NSDictionary *request = @{@"id": identifier, @"language": language, @"source": source};
    NSData *encoded = [NSJSONSerialization dataWithJSONObject:request options:0 error:nil];
    if (!encoded || !self.stdInHandle) {
        [self.activeHandlers removeObjectForKey:identifier];
        [self.activeCompletions removeObjectForKey:identifier];
        NPCellOutput *errorOutput = [NPCellOutput outputWithKind:NPCellOutputKindError
                                                              text:@"Couldn't start the Neptune kernel. Install it from the project's kernel folder: "
                                                                   "cmake -S kernel -B build && cmake --build build && cmake --install build"];
        completion(NO, @[errorOutput]);
        return;
    }

    NSMutableData *line = [encoded mutableCopy];
    [line appendData:[@"\n" dataUsingEncoding:NSUTF8StringEncoding]];
    @try {
        [self.stdInHandle writeData:line];
    } @catch (NSException *exception) {
        [self.activeHandlers removeObjectForKey:identifier];
        [self.activeCompletions removeObjectForKey:identifier];
        NPCellOutput *errorOutput = [NPCellOutput outputWithKind:NPCellOutputKindError
                                                              text:@"Lost connection to the kernel process."];
        completion(NO, @[errorOutput]);
    }
}

#pragma mark - Wire protocol

- (void)handleIncomingData:(NSData *)data {
    dispatch_async(dispatch_get_main_queue(), ^{
        [self.incomingBuffer appendData:data];
        NSData *newline = [@"\n" dataUsingEncoding:NSUTF8StringEncoding];
        NSRange range;
        while ((range = [self.incomingBuffer rangeOfData:newline
                                                  options:0
                                                    range:NSMakeRange(0, self.incomingBuffer.length)]).location != NSNotFound) {
            NSData *lineData = [self.incomingBuffer subdataWithRange:NSMakeRange(0, range.location)];
            [self.incomingBuffer replaceBytesInRange:NSMakeRange(0, range.location + 1) withBytes:NULL length:0];
            [self handleLine:lineData];
        }
    });
}

- (void)handleLine:(NSData *)lineData {
    if (lineData.length == 0) {
        return;
    }
    NSDictionary *message = [NSJSONSerialization JSONObjectWithData:lineData options:0 error:nil];
    if (![message isKindOfClass:[NSDictionary class]]) {
        return;
    }

    NSString *identifier = message[@"id"];
    NSString *type = message[@"type"];
    if (![identifier isKindOfClass:[NSString class]] || ![type isKindOfClass:[NSString class]]) {
        return;
    }

    if ([type isEqualToString:@"output"]) {
        NPKernelOutputHandler handler = self.activeHandlers[identifier];
        if (handler) {
            handler(message[@"text"] ?: @"", [message[@"stderr"] boolValue]);
        }
        return;
    }

    if ([type isEqualToString:@"done"]) {
        NPKernelRunCompletion completion = self.activeCompletions[identifier];
        [self.activeHandlers removeObjectForKey:identifier];
        [self.activeCompletions removeObjectForKey:identifier];
        if (!completion) {
            return;
        }
        NSMutableArray<NPCellOutput *> *outputs = [NSMutableArray array];
        for (NSDictionary *dict in message[@"outputs"]) {
            NPCellOutput *output = [NPCellOutput outputFromDictionary:dict];
            if (output) {
                [outputs addObject:output];
            }
        }
        completion([message[@"success"] boolValue], outputs);
    }
}

@end
