//
//  NPObjCxxEngine.h
//  NeptuneKernel
//
//  Objective-C++ cells: clang-repl's incremental Interpreter doesn't reliably
//  support Objective-C, so this stays on subprocess recompile-and-run even
//  after M4 lands the real interpreter for C++. Each successful run's source
//  is remembered and re-included verbatim ahead of later cells, so functions
//  and classes defined in one cell are visible to later ones — but a cell
//  that only contains executable statements (no `int main`) gets wrapped in
//  a generated main(), and mixing top-level declarations into such a cell
//  won't compile (matches C++'s own rule against nested function definitions).
//

#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

@interface NPObjCxxEngine : NSObject

- (void)runSource:(NSString *)source
    streamHandler:(void (^)(NSString *text, BOOL isStderr))streamHandler
            reply:(void (^)(BOOL success, NSArray<NSDictionary<NSString *, NSString *> *> *outputs))reply;

@end

NS_ASSUME_NONNULL_END
