//
//  NPCxxEngine.mm
//  NeptuneKernel
//

#import "NPCxxEngine.h"

static NSString * const kClangReplPath = @"/opt/homebrew/opt/llvm/bin/clang-repl";
static const NSTimeInterval kCellTimeout = 15.0;

// A single constant boundary marker, reused for every cell (including
// historical ones baked into _history). Since every replay re-prints one
// marker per persisted cell plus one for the newest, splitting the full
// output on this token and taking the second-to-last segment always yields
// exactly the newest cell's own output - see NPCxxEngine.h for why a fresh
// clang-repl invocation replaying full history is necessary at all.
static NSString * const kMarkerToken = @"@@NP_CELL_BOUNDARY@@";
static NSString * const kMarkerStatement =
    @"printf(\"%s\\n\", \"@@NP_CELL_BOUNDARY@@\"); fprintf(stderr, \"%s\\n\", \"@@NP_CELL_BOUNDARY@@\");\n";

// clang-repl's non-interactive (piped) input reader only reliably evaluates
// a brace-delimited block (a loop, an if, a function body...) when it's on
// one physical line - given the same text split across multiple lines, it
// either hangs waiting for more input or spins re-parsing nothing forever
// (verified directly against clang-repl, independent of this app). C++
// doesn't care about physical line breaks for parsing, so collapsing each
// cell to as few lines as possible sidesteps this. Preprocessor directives
// are the exception - `#include` etc. must stay on their own line - so
// those are preserved as-is and everything else is joined with spaces.
// Known limitation: a `//` line comment will swallow the rest of its
// (now-flattened) line; use `/* */` instead for now.
static NSString *FlattenForReplInput(NSString *source) {
    NSArray<NSString *> *lines = [source componentsSeparatedByString:@"\n"];
    NSMutableString *result = [NSMutableString string];
    NSMutableString *run = [NSMutableString string];
    void (^flushRun)(void) = ^{
        if (run.length > 0) {
            [result appendString:run];
            [result appendString:@"\n"];
            [run setString:@""];
        }
    };
    for (NSString *line in lines) {
        NSString *trimmed = [line stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceCharacterSet]];
        if ([trimmed hasPrefix:@"#"]) {
            flushRun();
            [result appendString:line];
            [result appendString:@"\n"];
        } else {
            if (run.length > 0) {
                [run appendString:@" "];
            }
            [run appendString:line];
        }
    }
    flushRun();
    return result;
}

@implementation NPCxxEngine {
    NSMutableArray<NSString *> *_history;
}

- (instancetype)init {
    self = [super init];
    if (self) {
        _history = [NSMutableArray arrayWithObject:@"#include <iostream>\n#include <cstdio>\n#include <string>\n"];
    }
    return self;
}

- (void)runSource:(NSString *)source
    streamHandler:(void (^)(NSString *, BOOL))streamHandler
            reply:(void (^)(BOOL, NSArray<NSDictionary<NSString *, NSString *> *> *))reply {
    NSString *flattenedSource = FlattenForReplInput(source);

    NSMutableString *fullInput = [NSMutableString string];
    for (NSString *entry in self->_history) {
        [fullInput appendString:entry];
    }
    [fullInput appendString:flattenedSource];
    [fullInput appendString:kMarkerStatement];

    NSTask *task = [[NSTask alloc] init];
    task.executableURL = [NSURL fileURLWithPath:kClangReplPath];
    NSPipe *stdInPipe = [NSPipe pipe];
    NSPipe *stdOutPipe = [NSPipe pipe];
    NSPipe *stdErrPipe = [NSPipe pipe];
    task.standardInput = stdInPipe;
    task.standardOutput = stdOutPipe;
    task.standardError = stdErrPipe;

    NSError *launchError = nil;
    if (![task launchAndReturnError:&launchError]) {
        reply(NO, @[@{@"kind": @"error", @"text": launchError.localizedDescription ?: @"Failed to launch clang-repl."}]);
        return;
    }

    NSFileHandle *stdInHandle = stdInPipe.fileHandleForWriting;
    @try {
        [stdInHandle writeData:[fullInput dataUsingEncoding:NSUTF8StringEncoding]];
        // clang-repl only evaluates its input once it sees EOF on stdin - see
        // the header comment for why this engine re-invokes it per cell
        // rather than keeping one instance running.
        [stdInHandle closeFile];
    } @catch (NSException *exception) {
        // Ignore; failure surfaces below via the task's exit state / missing marker.
    }

    NSTimeInterval deadline = [NSDate timeIntervalSinceReferenceDate] + kCellTimeout;
    while (task.isRunning && [NSDate timeIntervalSinceReferenceDate] < deadline) {
        usleep(10 * 1000);
    }
    if (task.isRunning) {
        [task terminate];
        [stdOutPipe.fileHandleForReading closeFile];
        [stdErrPipe.fileHandleForReading closeFile];
        // Deliberately NOT added to _history: replaying a hung cell on every
        // future run would wedge the whole notebook until Restart Kernel.
        reply(NO, @[@{@"kind": @"error",
                      @"text": @"This cell timed out (it may be stuck in an infinite loop) and was stopped. "
                                "It was not added to the kernel's state, so later cells are unaffected."}]);
        return;
    }

    NSData *stdoutData = [[stdOutPipe fileHandleForReading] readDataToEndOfFile];
    NSData *stderrData = [[stdErrPipe fileHandleForReading] readDataToEndOfFile];
    // Explicitly closed rather than left to ARC/autorelease-pool timing -
    // see main.mm's per-request @autoreleasepool comment for why that matters.
    [stdOutPipe.fileHandleForReading closeFile];
    [stdErrPipe.fileHandleForReading closeFile];
    NSString *stdoutText = [[NSString alloc] initWithData:stdoutData encoding:NSUTF8StringEncoding] ?: @"";
    NSString *stderrText = [[NSString alloc] initWithData:stderrData encoding:NSUTF8StringEncoding] ?: @"";

    NSString *markerLine = [kMarkerToken stringByAppendingString:@"\n"];
    NSArray<NSString *> *outParts = [stdoutText componentsSeparatedByString:markerLine];
    NSArray<NSString *> *errParts = [stderrText componentsSeparatedByString:markerLine];
    NSString *newOutput = outParts.count >= 2 ? outParts[outParts.count - 2] : stdoutText;
    NSString *newError = errParts.count >= 2 ? errParts[errParts.count - 2] : stderrText;

    if (newOutput.length > 0) {
        streamHandler(newOutput, NO);
    }
    if (newError.length > 0) {
        streamHandler(newError, YES);
    }

    BOOL hadError = [newError containsString:@"error:"];
    if (!hadError) {
        NSString *historyEntry = [flattenedSource stringByAppendingString:kMarkerStatement];
        [self->_history addObject:historyEntry];
    }

    reply(!hadError, @[]);
}

@end
