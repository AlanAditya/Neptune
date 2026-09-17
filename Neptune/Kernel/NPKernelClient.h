//
//  NPKernelClient.h
//  Neptune
//

#import <Foundation/Foundation.h>
#import "NPCell.h"
#import "NPCellOutput.h"

NS_ASSUME_NONNULL_BEGIN

typedef void (^NPKernelOutputHandler)(NSString *text, BOOL isStderr);
typedef void (^NPKernelRunCompletion)(BOOL success, NSArray<NPCellOutput *> *outputs);

/// Owns the XPC connection to NeptuneKernel.xpc for one notebook window.
/// Connects lazily and reconnects transparently if the kernel process dies.
@interface NPKernelClient : NSObject

/// Runs one cell in the (out-of-process) kernel. `outputHandler` is called as
/// output streams in; `completion` is called once when the run finishes.
- (void)runCellWithIdentifier:(NSString *)identifier
                      language:(NPCellLanguage)language
                        source:(NSString *)source
                 outputHandler:(NPKernelOutputHandler _Nullable)outputHandler
                    completion:(NPKernelRunCompletion)completion;

/// Drops the current kernel connection and starts a fresh one, discarding
/// whatever session state (e.g. incremental C++ interpreter state) it held.
- (void)restart;

@end

NS_ASSUME_NONNULL_END
