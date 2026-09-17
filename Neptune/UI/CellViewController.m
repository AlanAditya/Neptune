//
//  CellViewController.m
//  Neptune
//

#import "CellViewController.h"
#import "CodeEditorTextView.h"

static const CGFloat kHeaderHeight = 28;
static const CGFloat kMinEditorHeight = 32;
static const CGFloat kSidePadding = 8;

@interface CellViewController () <NSTextViewDelegate>

@property (nonatomic, strong, readwrite) NPCell *cell;

@property (nonatomic, strong) NSTextField *executionCountLabel;
@property (nonatomic, strong) NSPopUpButton *languagePopUp;
@property (nonatomic, strong) NSButton *runButton;
@property (nonatomic, strong) NSButton *deleteButton;
@property (nonatomic, strong) CodeEditorTextView *editorTextView;
@property (nonatomic, strong) CodeEditorTextView *outputTextView;

@property (nonatomic, strong) NSLayoutConstraint *editorHeightConstraint;
@property (nonatomic, strong) NSLayoutConstraint *outputHeightConstraint;
@property (nonatomic, strong) NSLayoutConstraint *outputTopConstraint;

@end

@implementation CellViewController

- (instancetype)initWithCell:(NPCell *)cell {
    self = [super initWithNibName:nil bundle:nil];
    if (self) {
        _cell = cell;
    }
    return self;
}

- (void)loadView {
    NSView *container = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 640, 120)];
    container.wantsLayer = YES;
    container.layer.backgroundColor = [NSColor windowBackgroundColor].CGColor;
    container.layer.cornerRadius = 6;
    container.layer.borderWidth = 1;
    container.layer.borderColor = [NSColor separatorColor].CGColor;
    self.view = container;

    [self buildHeader];
    [self buildEditor];
    [self buildOutputView];
    [self layoutSubviews];

    [self refresh];
}

#pragma mark - Construction

- (void)buildHeader {
    self.executionCountLabel = [NSTextField labelWithString:@"[ ]"];
    self.executionCountLabel.font = [NSFont monospacedDigitSystemFontOfSize:12 weight:NSFontWeightRegular];
    self.executionCountLabel.textColor = [NSColor secondaryLabelColor];
    self.executionCountLabel.translatesAutoresizingMaskIntoConstraints = NO;
    [self.view addSubview:self.executionCountLabel];

    self.languagePopUp = [[NSPopUpButton alloc] initWithFrame:NSZeroRect pullsDown:NO];
    [self.languagePopUp addItemWithTitle:@"C++"];
    [[self.languagePopUp itemAtIndex:0] setRepresentedObject:NPCellLanguageCPP];
    [self.languagePopUp addItemWithTitle:@"Objective-C++"];
    [[self.languagePopUp itemAtIndex:1] setRepresentedObject:NPCellLanguageObjCPP];
    self.languagePopUp.target = self;
    self.languagePopUp.action = @selector(languageChanged:);
    self.languagePopUp.translatesAutoresizingMaskIntoConstraints = NO;
    [self.view addSubview:self.languagePopUp];

    self.runButton = [NSButton buttonWithImage:[NSImage imageWithSystemSymbolName:@"play.fill" accessibilityDescription:@"Run Cell"]
                                          target:self
                                          action:@selector(runTapped:)];
    self.runButton.bezelStyle = NSBezelStyleTexturedRounded;
    self.runButton.bordered = NO;
    self.runButton.translatesAutoresizingMaskIntoConstraints = NO;
    [self.view addSubview:self.runButton];

    self.deleteButton = [NSButton buttonWithImage:[NSImage imageWithSystemSymbolName:@"trash" accessibilityDescription:@"Delete Cell"]
                                             target:self
                                             action:@selector(deleteTapped:)];
    self.deleteButton.bezelStyle = NSBezelStyleTexturedRounded;
    self.deleteButton.bordered = NO;
    self.deleteButton.translatesAutoresizingMaskIntoConstraints = NO;
    [self.view addSubview:self.deleteButton];
}

- (void)buildEditor {
    self.editorTextView = [[CodeEditorTextView alloc] initWithFrame:NSZeroRect];
    self.editorTextView.delegate = self;
    self.editorTextView.translatesAutoresizingMaskIntoConstraints = NO;
    [self.view addSubview:self.editorTextView];
}

- (void)buildOutputView {
    self.outputTextView = [[CodeEditorTextView alloc] initWithFrame:NSZeroRect];
    self.outputTextView.editable = NO;
    self.outputTextView.selectable = YES;
    self.outputTextView.textColor = [NSColor secondaryLabelColor];
    self.outputTextView.drawsBackground = YES;
    self.outputTextView.backgroundColor = [NSColor controlBackgroundColor];
    self.outputTextView.translatesAutoresizingMaskIntoConstraints = NO;
    self.outputTextView.hidden = YES;
    [self.view addSubview:self.outputTextView];
}

- (void)layoutSubviews {
    NSView *v = self.view;

    self.editorHeightConstraint = [self.editorTextView.heightAnchor constraintGreaterThanOrEqualToConstant:kMinEditorHeight];
    self.outputHeightConstraint = [self.outputTextView.heightAnchor constraintEqualToConstant:0];
    self.outputTopConstraint = [self.outputTextView.topAnchor constraintEqualToAnchor:self.editorTextView.bottomAnchor constant:0];

    [NSLayoutConstraint activateConstraints:@[
        // Header
        [self.executionCountLabel.leadingAnchor constraintEqualToAnchor:v.leadingAnchor constant:kSidePadding],
        [self.executionCountLabel.topAnchor constraintEqualToAnchor:v.topAnchor constant:6],
        [self.executionCountLabel.widthAnchor constraintGreaterThanOrEqualToConstant:36],

        [self.languagePopUp.leadingAnchor constraintEqualToAnchor:self.executionCountLabel.trailingAnchor constant:8],
        [self.languagePopUp.centerYAnchor constraintEqualToAnchor:self.executionCountLabel.centerYAnchor],

        [self.runButton.leadingAnchor constraintEqualToAnchor:self.languagePopUp.trailingAnchor constant:8],
        [self.runButton.centerYAnchor constraintEqualToAnchor:self.executionCountLabel.centerYAnchor],

        [self.deleteButton.trailingAnchor constraintEqualToAnchor:v.trailingAnchor constant:-kSidePadding],
        [self.deleteButton.centerYAnchor constraintEqualToAnchor:self.executionCountLabel.centerYAnchor],

        // Editor
        [self.editorTextView.topAnchor constraintEqualToAnchor:v.topAnchor constant:kHeaderHeight],
        [self.editorTextView.leadingAnchor constraintEqualToAnchor:v.leadingAnchor constant:kSidePadding],
        [self.editorTextView.trailingAnchor constraintEqualToAnchor:v.trailingAnchor constant:-kSidePadding],
        self.editorHeightConstraint,

        // Output
        self.outputTopConstraint,
        [self.outputTextView.leadingAnchor constraintEqualToAnchor:v.leadingAnchor constant:kSidePadding],
        [self.outputTextView.trailingAnchor constraintEqualToAnchor:v.trailingAnchor constant:-kSidePadding],
        self.outputHeightConstraint,
        [self.outputTextView.bottomAnchor constraintEqualToAnchor:v.bottomAnchor constant:-kSidePadding],
    ]];
}

#pragma mark - Refresh

- (void)refresh {
    self.executionCountLabel.stringValue = self.cell.executionCount > 0
        ? [NSString stringWithFormat:@"[%ld]", (long)self.cell.executionCount]
        : @"[ ]";

    if (![self.editorTextView.string isEqualToString:self.cell.source]) {
        self.editorTextView.string = self.cell.source ?: @"";
    }

    for (NSMenuItem *item in self.languagePopUp.itemArray) {
        if ([item.representedObject isEqual:self.cell.language]) {
            [self.languagePopUp selectItem:item];
            break;
        }
    }

    [self updateEditorHeight];
    [self updateOutputView];
}

- (void)updateEditorHeight {
    NSLayoutManager *layoutManager = self.editorTextView.layoutManager;
    NSTextContainer *textContainer = self.editorTextView.textContainer;
    [layoutManager ensureLayoutForTextContainer:textContainer];
    CGFloat used = [layoutManager usedRectForTextContainer:textContainer].size.height;
    CGFloat height = used + self.editorTextView.textContainerInset.height * 2;
    self.editorHeightConstraint.constant = MAX(height, kMinEditorHeight);
}

- (void)updateOutputView {
    NSArray<NPCellOutput *> *outputs = self.cell.outputs;
    if (outputs.count == 0) {
        self.outputTextView.hidden = YES;
        self.outputHeightConstraint.constant = 0;
        self.outputTopConstraint.constant = 0;
        return;
    }

    NSMutableString *combined = [NSMutableString string];
    for (NPCellOutput *output in outputs) {
        if (combined.length > 0) {
            [combined appendString:@"\n"];
        }
        [combined appendString:output.text];
    }
    self.outputTextView.string = combined;
    self.outputTextView.hidden = NO;
    self.outputTopConstraint.constant = 8;

    NSLayoutManager *layoutManager = self.outputTextView.layoutManager;
    NSTextContainer *textContainer = self.outputTextView.textContainer;
    [layoutManager ensureLayoutForTextContainer:textContainer];
    CGFloat used = [layoutManager usedRectForTextContainer:textContainer].size.height;
    self.outputHeightConstraint.constant = MAX(used + self.outputTextView.textContainerInset.height * 2, 20);
}

#pragma mark - Actions

- (void)languageChanged:(id)sender {
    self.cell.language = self.languagePopUp.selectedItem.representedObject;
    [self.delegate cellViewControllerDidChangeLanguage:self];
}

- (void)deleteTapped:(id)sender {
    [self.delegate cellViewControllerRequestsDelete:self];
}

- (void)runTapped:(id)sender {
    [self.delegate cellViewControllerRequestsRun:self];
}

- (void)setRunning:(BOOL)running {
    self.runButton.enabled = !running;
    self.runButton.image = [NSImage imageWithSystemSymbolName:(running ? @"hourglass" : @"play.fill")
                                       accessibilityDescription:@"Run Cell"];
}

#pragma mark - NSTextViewDelegate

- (void)textDidChange:(NSNotification *)notification {
    self.cell.source = self.editorTextView.string;
    [self updateEditorHeight];
    [self.delegate cellViewControllerDidChangeSource:self];
}

@end
