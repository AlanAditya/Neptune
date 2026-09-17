//
//  main.mm
//  NeptuneKernel
//
//  Plain command-line tool, launched by the app via NSTask (not a bundled
//  XPC service — see NPKernelClient.m for why). Speaks a tiny newline-
//  delimited JSON protocol over stdin/stdout:
//
//   in:  {"id": "<cellID>", "language": "cpp"|"objcpp", "source": "..."}
//   out: {"type": "output", "id": "<cellID>", "stderr": bool, "text": "..."}   (0+, streamed live)
//   out: {"type": "done", "id": "<cellID>", "success": bool, "outputs": [...]} (exactly 1, terminal)
//
//  Requests are handled one at a time, in the order received — matches how a
//  notebook actually runs cells, and keeps this loop free of thread juggling.
//

#import <Foundation/Foundation.h>
#import "NPCxxEngine.h"
#import "NPObjCxxEngine.h"

static void WriteJSONLine(NSDictionary *object) {
    NSData *data = [NSJSONSerialization dataWithJSONObject:object options:0 error:nil];
    if (!data) {
        return;
    }
    NSMutableData *line = [data mutableCopy];
    [line appendData:[@"\n" dataUsingEncoding:NSUTF8StringEncoding]];
    [[NSFileHandle fileHandleWithStandardOutput] writeData:line];
}

int main(int argc, const char *argv[]) {
    @autoreleasepool {
        NPCxxEngine *cxxEngine = [[NPCxxEngine alloc] init];
        NPObjCxxEngine *objCxxEngine = [[NPObjCxxEngine alloc] init];

        NSFileHandle *stdIn = [NSFileHandle fileHandleWithStandardInput];
        NSMutableData *buffer = [NSMutableData data];
        NSData *newline = [@"\n" dataUsingEncoding:NSUTF8StringEncoding];

        while (YES) {
            NSData *chunk = [stdIn availableData];
            if (chunk.length == 0) {
                break; // EOF - the app quit or closed the pipe.
            }
            [buffer appendData:chunk];

            NSRange range;
            while ((range = [buffer rangeOfData:newline
                                         options:0
                                           range:NSMakeRange(0, buffer.length)]).location != NSNotFound) {
                NSData *lineData = [buffer subdataWithRange:NSMakeRange(0, range.location)];
                [buffer replaceBytesInRange:NSMakeRange(0, range.location + 1) withBytes:NULL length:0];
                if (lineData.length == 0) {
                    continue;
                }

                NSDictionary *request = [NSJSONSerialization JSONObjectWithData:lineData options:0 error:nil];
                if (![request isKindOfClass:[NSDictionary class]]) {
                    continue;
                }
                NSString *identifier = request[@"id"];
                NSString *source = request[@"source"];
                if (![identifier isKindOfClass:[NSString class]] || ![source isKindOfClass:[NSString class]]) {
                    continue;
                }
                NSString *language = request[@"language"];

                // Each request handled inside its own autorelease pool. Without
                // this, everything autoreleased while handling a cell (NSPipe/
                // NSFileHandle instances, JSON/string temporaries...) lives for
                // the whole process lifetime instead of being freed once that
                // cell is done - confirmed via `lsof` piling up leaked pipe file
                // descriptors after just a few cell runs, which made later
                // NSTask runs' EOF/completion detection increasingly unreliable.
                @autoreleasepool {
                    void (^streamHandler)(NSString *, BOOL) = ^(NSString *text, BOOL isStderr) {
                        WriteJSONLine(@{@"type": @"output", @"id": identifier, @"stderr": @(isStderr), @"text": text});
                    };
                    void (^reply)(BOOL, NSArray<NSDictionary<NSString *, NSString *> *> *) =
                        ^(BOOL success, NSArray<NSDictionary<NSString *, NSString *> *> *outputs) {
                        WriteJSONLine(@{@"type": @"done", @"id": identifier, @"success": @(success), @"outputs": outputs});
                    };

                    if ([language isEqualToString:@"objcpp"]) {
                        [objCxxEngine runSource:source streamHandler:streamHandler reply:reply];
                    } else {
                        [cxxEngine runSource:source streamHandler:streamHandler reply:reply];
                    }
                }
            }
        }
    }
    return 0;
}
