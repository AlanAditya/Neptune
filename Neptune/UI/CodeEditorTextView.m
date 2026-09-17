//
//  CodeEditorTextView.m
//  Neptune
//

#import "CodeEditorTextView.h"

@implementation CodeEditorTextView

- (instancetype)initWithFrame:(NSRect)frameRect {
    self = [super initWithFrame:frameRect];
    if (self) {
        [self np_commonInit];
    }
    return self;
}

- (instancetype)initWithCoder:(NSCoder *)coder {
    self = [super initWithCoder:coder];
    if (self) {
        [self np_commonInit];
    }
    return self;
}

- (void)np_commonInit {
    self.font = [NSFont monospacedSystemFontOfSize:13 weight:NSFontWeightRegular];
    self.richText = NO;
    self.allowsUndo = YES;
    self.automaticQuoteSubstitutionEnabled = NO;
    self.automaticDashSubstitutionEnabled = NO;
    self.automaticSpellingCorrectionEnabled = NO;
    self.automaticTextReplacementEnabled = NO;
    self.continuousSpellCheckingEnabled = NO;
    self.textContainerInset = NSMakeSize(6, 8);
    self.verticallyResizable = YES;
    self.horizontallyResizable = NO;
    self.textContainer.widthTracksTextView = YES;
    self.textContainer.containerSize = NSMakeSize(self.textContainer.containerSize.width, CGFLOAT_MAX);
}

@end
