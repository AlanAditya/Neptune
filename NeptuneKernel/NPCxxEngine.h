//
//  NPCxxEngine.h
//  NeptuneKernel
//
//  Real persistent C++ state across cells, achieved by re-running Homebrew
//  LLVM's `clang-repl` fresh for every cell, each time feeding it the full
//  accumulated history of prior cells plus the new one, and extracting only
//  the newest cell's output slice (see NPCxxEngine.mm for why: clang-repl
//  only evaluates its input once it sees EOF on stdin, so a single
//  long-lived process fed incrementally never produces any output at all —
//  and linking clang::Interpreter directly into this binary hit a real,
//  unresolved Homebrew-clang/Apple-SDK header incompatibility). This is
//  O(n) per cell / O(n^2) per notebook, which is an accepted trade-off for
//  now in exchange for correctness — clang-repl's own incremental parser
//  handles cells that mix declarations and statements correctly, which a
//  naive text-concatenation approach cannot (see NPObjCxxEngine's doc
//  comment for that failure mode, which this sidesteps for C++).
//

#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

@interface NPCxxEngine : NSObject

- (void)runSource:(NSString *)source
    streamHandler:(void (^)(NSString *text, BOOL isStderr))streamHandler
            reply:(void (^)(BOOL success, NSArray<NSDictionary<NSString *, NSString *> *> *outputs))reply;

@end

NS_ASSUME_NONNULL_END
