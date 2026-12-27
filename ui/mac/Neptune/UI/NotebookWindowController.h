//
//  NotebookWindowController.h
//  Neptune
//

#import <Cocoa/Cocoa.h>

NS_ASSUME_NONNULL_BEGIN

@interface NotebookWindowController : NSWindowController

/// Builds cell views from the owning NPNotebookDocument's current cells.
/// Call once after this controller has been added to its document.
- (void)reloadFromDocument;

@end

NS_ASSUME_NONNULL_END
