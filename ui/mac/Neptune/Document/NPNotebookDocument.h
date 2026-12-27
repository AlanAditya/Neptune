//
//  NPNotebookDocument.h
//  Neptune
//

#import <Cocoa/Cocoa.h>
#import "NPCell.h"

NS_ASSUME_NONNULL_BEGIN

extern NSString * const NPNotebookDocumentType;

/// An .nbcpp notebook: an ordered list of cells, persisted as JSON.
@interface NPNotebookDocument : NSDocument

@property (nonatomic, strong, readonly) NSMutableArray<NPCell *> *cells;

- (void)insertCell:(NPCell *)cell atIndex:(NSUInteger)index;
- (void)removeCellAtIndex:(NSUInteger)index;

@end

NS_ASSUME_NONNULL_END
