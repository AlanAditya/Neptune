//
//  CellViewController.h
//  Neptune
//

#import <Cocoa/Cocoa.h>
#import "NPCell.h"

NS_ASSUME_NONNULL_BEGIN

@class CellViewController;

@protocol CellViewControllerDelegate <NSObject>
- (void)cellViewControllerDidChangeSource:(CellViewController *)controller;
- (void)cellViewControllerDidChangeLanguage:(CellViewController *)controller;
- (void)cellViewControllerRequestsDelete:(CellViewController *)controller;
- (void)cellViewControllerRequestsRun:(CellViewController *)controller;
@end

/// One notebook cell: language picker, an auto-growing code editor, and
/// (once M3 lands execution) an output area below it.
@interface CellViewController : NSViewController

@property (nonatomic, strong, readonly) NPCell *cell;
@property (nonatomic, weak) id<CellViewControllerDelegate> delegate;

- (instancetype)initWithCell:(NPCell *)cell;

/// Re-reads execution count / outputs from `cell` and updates the view.
- (void)refresh;

/// Disables the Run button and shows a busy state while the kernel runs this cell.
- (void)setRunning:(BOOL)running;

@end

NS_ASSUME_NONNULL_END
