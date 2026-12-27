//
//  CodeEditorTextView.h
//  Neptune
//

#import <Cocoa/Cocoa.h>

NS_ASSUME_NONNULL_BEGIN

/// A plain-text NSTextView configured for editing source code: monospaced,
/// no autocorrect/substitution, undo enabled. Syntax highlighting lands later.
@interface CodeEditorTextView : NSTextView
@end

NS_ASSUME_NONNULL_END
