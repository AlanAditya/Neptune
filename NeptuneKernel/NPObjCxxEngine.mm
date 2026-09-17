//
//  NPObjCxxEngine.mm
//  NeptuneKernel
//

#import "NPObjCxxEngine.h"

// Prefixes that mean "this cell is itself a top-level declaration" (a class,
// a function, an #import/#define...) - such cells are safe to splice back in
// verbatim at global scope. Anything else is assumed to be ordinary
// executable statements (like a bare NSLog call), which are NOT legal at
// global scope in Objective-C++ - those get wrapped in their own named
// function and called from the new cell's main(), in original order.
// Known limitation: a cell that declares a variable without one of these
// prefixes (e.g. `int counter = 0;`) gets wrapped too, so that variable
// won't persist into later cells - matches this engine's textual-replay
// design rather than a real interpreter (see NPObjCxxEngine.h).
static NSArray<NSString *> *TopLevelDeclarationPrefixes(void) {
    static NSArray<NSString *> *prefixes;
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        prefixes = @[@"@interface", @"@implementation", @"@protocol", @"@class",
                     @"#import", @"#include", @"#define"];
    });
    return prefixes;
}

static BOOL IsTopLevelDeclaration(NSString *source) {
    NSString *trimmed = [source stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
    for (NSString *prefix in TopLevelDeclarationPrefixes()) {
        if ([trimmed hasPrefix:prefix]) {
            return YES;
        }
    }
    return NO;
}

// Replaying history means every earlier statement-cell's side effects (e.g.
// its NSLog calls) genuinely re-run on every subsequent cell's run, so the
// compiled binary's full output is a replay of everything so far, not just
// the newest cell's contribution. A boundary marker is printed after each
// replayed historical cell and after the new cell's own code; only the
// segment between the last two markers - the newest cell's output - is
// shown. (Same technique NPCxxEngine uses for the same underlying reason.)
static NSString * const kMarkerToken = @"@@NP_OBJCXX_BOUNDARY@@";
static NSString * const kMarkerStatement =
    @"printf(\"%s\\n\", \"@@NP_OBJCXX_BOUNDARY@@\"); fprintf(stderr, \"%s\\n\", \"@@NP_OBJCXX_BOUNDARY@@\");\n";

@implementation NPObjCxxEngine {
    NSMutableArray<NSString *> *_history;
}

- (instancetype)init {
    self = [super init];
    if (self) {
        _history = [NSMutableArray array];
    }
    return self;
}

- (void)runSource:(NSString *)source
    streamHandler:(void (^)(NSString *, BOOL))streamHandler
            reply:(void (^)(BOOL, NSArray<NSDictionary<NSString *, NSString *> *> *))reply {
    BOOL hasOwnMain = [source containsString:@"int main("];

    NSMutableString *buffer = [NSMutableString string];
    [buffer appendString:@"#import <Foundation/Foundation.h>\n"];

    NSMutableString *replayCalls = [NSMutableString string];
    [self->_history enumerateObjectsUsingBlock:^(NSString *prior, NSUInteger index, BOOL *stop) {
        if (IsTopLevelDeclaration(prior)) {
            [buffer appendFormat:@"%@\n", prior];
        } else {
            NSString *fnName = [NSString stringWithFormat:@"__np_cell_%lu", (unsigned long)index];
            [buffer appendFormat:@"static void %@(void) {\n%@\n}\n", fnName, prior];
            [replayCalls appendFormat:@"%@();\n%@", fnName, kMarkerStatement];
        }
    }];

    if (hasOwnMain) {
        [buffer appendString:source];
    } else if (IsTopLevelDeclaration(source)) {
        // A pure declaration (a new function/class/#import) has nothing to
        // "run" itself - splice it in at global scope like a history entry,
        // available starting with the *next* cell, and just replay history
        // so far so earlier cells' state stays correct.
        [buffer appendFormat:@"%@\n", source];
        [buffer appendFormat:@"int main(int argc, const char *argv[]) {\n@autoreleasepool {\n%@%@\n}\nreturn 0;\n}\n",
                              replayCalls, kMarkerStatement];
    } else {
        [buffer appendFormat:@"int main(int argc, const char *argv[]) {\n@autoreleasepool {\n%@%@\n%@\n}\nreturn 0;\n}\n",
                              replayCalls, source, kMarkerStatement];
    }

    NSString *identifier = [[NSUUID UUID] UUIDString];
    NSString *tempDir = NSTemporaryDirectory();
    NSString *sourcePath = [tempDir stringByAppendingPathComponent:[identifier stringByAppendingPathExtension:@"mm"]];
    NSString *binaryPath = [tempDir stringByAppendingPathComponent:identifier];

    NSError *writeError = nil;
    [buffer writeToFile:sourcePath atomically:YES encoding:NSUTF8StringEncoding error:&writeError];
    if (writeError) {
        reply(NO, @[@{@"kind": @"error", @"text": writeError.localizedDescription}]);
        return;
    }

    NSTask *compileTask = [[NSTask alloc] init];
    compileTask.executableURL = [NSURL fileURLWithPath:@"/usr/bin/clang++"];
    compileTask.arguments = @[@"-fobjc-arc", @"-fmodules", @"-framework", @"Foundation", sourcePath, @"-o", binaryPath];
    NSPipe *compileErrorPipe = [NSPipe pipe];
    NSPipe *compileStdoutPipe = [NSPipe pipe];
    compileTask.standardError = compileErrorPipe;
    compileTask.standardOutput = compileStdoutPipe;

    NSError *launchError = nil;
    if (![compileTask launchAndReturnError:&launchError]) {
        [[NSFileManager defaultManager] removeItemAtPath:sourcePath error:nil];
        reply(NO, @[@{@"kind": @"error", @"text": launchError.localizedDescription ?: @"Failed to launch clang++."}]);
        return;
    }
    [compileTask waitUntilExit];

    NSData *compileErrorData = [[compileErrorPipe fileHandleForReading] readDataToEndOfFile];
    NSString *compileErrors = [[NSString alloc] initWithData:compileErrorData encoding:NSUTF8StringEncoding] ?: @"";
    // Explicitly closed rather than left to ARC/autorelease-pool timing -
    // see main.mm's per-request @autoreleasepool comment for why that matters.
    [compileErrorPipe.fileHandleForReading closeFile];
    [compileStdoutPipe.fileHandleForReading closeFile];

    if (compileTask.terminationStatus != 0) {
        [[NSFileManager defaultManager] removeItemAtPath:sourcePath error:nil];
        reply(NO, @[@{@"kind": @"error", @"text": compileErrors.length > 0 ? compileErrors : @"Compilation failed."}]);
        return;
    }

    [self->_history addObject:source];

    NSTask *runTask = [[NSTask alloc] init];
    runTask.executableURL = [NSURL fileURLWithPath:binaryPath];
    NSPipe *stdoutPipe = [NSPipe pipe];
    NSPipe *stderrPipe = [NSPipe pipe];
    runTask.standardOutput = stdoutPipe;
    runTask.standardError = stderrPipe;

    NSError *runLaunchError = nil;
    if (![runTask launchAndReturnError:&runLaunchError]) {
        [[NSFileManager defaultManager] removeItemAtPath:sourcePath error:nil];
        [[NSFileManager defaultManager] removeItemAtPath:binaryPath error:nil];
        reply(NO, @[@{@"kind": @"error", @"text": runLaunchError.localizedDescription ?: @"Failed to run compiled binary."}]);
        return;
    }
    // Read to completion rather than streaming live: the markers used to
    // isolate the newest cell's output only make sense once the whole run
    // has finished (see kMarkerStatement above).
    NSData *runStdoutData = [[stdoutPipe fileHandleForReading] readDataToEndOfFile];
    NSData *runStderrData = [[stderrPipe fileHandleForReading] readDataToEndOfFile];
    [runTask waitUntilExit];
    [stdoutPipe.fileHandleForReading closeFile];
    [stderrPipe.fileHandleForReading closeFile];

    [[NSFileManager defaultManager] removeItemAtPath:sourcePath error:nil];
    [[NSFileManager defaultManager] removeItemAtPath:binaryPath error:nil];

    NSString *runStdoutText = [[NSString alloc] initWithData:runStdoutData encoding:NSUTF8StringEncoding] ?: @"";
    NSString *runStderrText = [[NSString alloc] initWithData:runStderrData encoding:NSUTF8StringEncoding] ?: @"";

    NSString *markerLine = [kMarkerToken stringByAppendingString:@"\n"];
    NSArray<NSString *> *outParts = [runStdoutText componentsSeparatedByString:markerLine];
    NSArray<NSString *> *errParts = [runStderrText componentsSeparatedByString:markerLine];
    NSString *newOutput = outParts.count >= 2 ? outParts[outParts.count - 2] : runStdoutText;
    NSString *newError = errParts.count >= 2 ? errParts[errParts.count - 2] : runStderrText;

    if (newOutput.length > 0) {
        streamHandler(newOutput, NO);
    }
    if (newError.length > 0) {
        streamHandler(newError, YES);
    }
    reply(YES, @[]);
}

@end
