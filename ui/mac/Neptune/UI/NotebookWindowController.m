//
//  NotebookWindowController.m
//  Neptune
//

#import "NotebookWindowController.h"
#import "NPNotebookDocument.h"
#import "CellViewController.h"
#import "NPKernelClient.h"

static NSToolbarItemIdentifier const NPAddCellItemIdentifier = @"NPAddCellItem";
static NSToolbarItemIdentifier const NPRestartKernelItemIdentifier = @"NPRestartKernelItem";

/// A vertically-flipped container so stacked cell views lay out top-down
/// inside the scroll view, with the scroll position starting at the top.
@interface NPFlippedView : NSView
@end
@implementation NPFlippedView
- (BOOL)isFlipped {
    return YES;
}
@end

@interface NotebookWindowController () <NSToolbarDelegate, CellViewControllerDelegate>

@property (nonatomic, strong) NSScrollView *scrollView;
@property (nonatomic, strong) NSStackView *stackView;
@property (nonatomic, strong) NSMutableArray<CellViewController *> *cellControllers;
@property (nonatomic, strong) NPKernelClient *kernelClient;
@property (nonatomic, assign) NSInteger executionCounter;

@end

@implementation NotebookWindowController

- (instancetype)init {
    self = [super initWithWindow:nil];
    if (self) {
        _cellControllers = [NSMutableArray array];
        _kernelClient = [[NPKernelClient alloc] init];
        [self buildWindow];
        [self buildContent];
        [self buildToolbar];
    }
    return self;
}

#pragma mark - Construction

- (void)buildWindow {
    NSRect frame = NSMakeRect(0, 0, 900, 640);
    NSWindowStyleMask style = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                              NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable;
    NSWindow *window = [[NSWindow alloc] initWithContentRect:frame
                                                    styleMask:style
                                                      backing:NSBackingStoreBuffered
                                                        defer:NO];
    window.minSize = NSMakeSize(480, 360);
    window.releasedWhenClosed = NO;
    [window center];
    self.window = window;
}

- (void)buildContent {
    self.scrollView = [[NSScrollView alloc] initWithFrame:self.window.contentView.bounds];
    self.scrollView.translatesAutoresizingMaskIntoConstraints = NO;
    self.scrollView.hasVerticalScroller = YES;
    self.scrollView.hasHorizontalScroller = NO;
    self.scrollView.autohidesScrollers = YES;
    self.scrollView.drawsBackground = YES;
    self.scrollView.backgroundColor = [NSColor windowBackgroundColor];

    NPFlippedView *documentView = [[NPFlippedView alloc] initWithFrame:NSZeroRect];
    documentView.translatesAutoresizingMaskIntoConstraints = NO;
    self.scrollView.documentView = documentView;

    self.stackView = [NSStackView stackViewWithViews:@[]];
    self.stackView.orientation = NSUserInterfaceLayoutOrientationVertical;
    self.stackView.alignment = NSLayoutAttributeLeading;
    self.stackView.spacing = 12;
    self.stackView.translatesAutoresizingMaskIntoConstraints = NO;
    [documentView addSubview:self.stackView];

    [NSLayoutConstraint activateConstraints:@[
        [self.stackView.topAnchor constraintEqualToAnchor:documentView.topAnchor constant:16],
        [self.stackView.leadingAnchor constraintEqualToAnchor:documentView.leadingAnchor constant:16],
        [self.stackView.trailingAnchor constraintEqualToAnchor:documentView.trailingAnchor constant:-16],
        [self.stackView.bottomAnchor constraintEqualToAnchor:documentView.bottomAnchor constant:-16],
        [self.stackView.widthAnchor constraintEqualToAnchor:self.scrollView.contentView.widthAnchor constant:-32],
    ]];

    self.window.contentView = self.scrollView;
}

- (void)buildToolbar {
    NSToolbar *toolbar = [[NSToolbar alloc] initWithIdentifier:@"NotebookToolbar"];
    toolbar.delegate = self;
    toolbar.displayMode = NSToolbarDisplayModeIconAndLabel;
    self.window.toolbar = toolbar;
}

#pragma mark - Document sync

- (void)reloadFromDocument {
    for (CellViewController *controller in self.cellControllers) {
        [self.stackView removeArrangedSubview:controller.view];
        [controller.view removeFromSuperview];
    }
    [self.cellControllers removeAllObjects];

    NPNotebookDocument *document = (NPNotebookDocument *)self.document;
    for (NPCell *cell in document.cells) {
        [self appendCellController:[self makeControllerForCell:cell]];
    }
}

- (CellViewController *)makeControllerForCell:(NPCell *)cell {
    CellViewController *controller = [[CellViewController alloc] initWithCell:cell];
    controller.delegate = self;
    return controller;
}

- (void)appendCellController:(CellViewController *)controller {
    [self.cellControllers addObject:controller];
    [self.stackView addArrangedSubview:controller.view];
    [controller.view.widthAnchor constraintEqualToAnchor:self.stackView.widthAnchor].active = YES;
}

#pragma mark - Actions

- (void)addCellButtonTapped:(id)sender {
    NPNotebookDocument *document = (NPNotebookDocument *)self.document;
    NPCell *newCell = [[NPCell alloc] initWithLanguage:document.cells.lastObject.language ?: NPCellLanguageCPP source:@""];
    [document insertCell:newCell atIndex:document.cells.count];
    [self appendCellController:[self makeControllerForCell:newCell]];
}

- (void)restartKernelButtonTapped:(id)sender {
    [self.kernelClient restart];
    self.executionCounter = 0;
    NPNotebookDocument *document = (NPNotebookDocument *)self.document;
    for (NPCell *cell in document.cells) {
        cell.executionCount = 0;
    }
    for (CellViewController *controller in self.cellControllers) {
        [controller refresh];
    }
}

#pragma mark - CellViewControllerDelegate

- (void)cellViewControllerDidChangeSource:(CellViewController *)controller {
    [self.document updateChangeCount:NSChangeDone];
}

- (void)cellViewControllerDidChangeLanguage:(CellViewController *)controller {
    [self.document updateChangeCount:NSChangeDone];
}

- (void)cellViewControllerRequestsDelete:(CellViewController *)controller {
    NSUInteger index = [self.cellControllers indexOfObject:controller];
    if (index == NSNotFound) {
        return;
    }

    NPNotebookDocument *document = (NPNotebookDocument *)self.document;
    [self.stackView removeArrangedSubview:controller.view];
    [controller.view removeFromSuperview];
    [self.cellControllers removeObjectAtIndex:index];
    [document removeCellAtIndex:index];

    if (self.cellControllers.count == 0) {
        NPCell *newCell = [[NPCell alloc] initWithLanguage:NPCellLanguageCPP source:@""];
        [document insertCell:newCell atIndex:0];
        [self appendCellController:[self makeControllerForCell:newCell]];
    }
}

- (void)cellViewControllerRequestsRun:(CellViewController *)controller {
    NPCell *cell = controller.cell;
    cell.outputs = @[];
    [controller setRunning:YES];
    [controller refresh];

    __weak typeof(self) weakSelf = self;
    __weak typeof(controller) weakController = controller;
    [self.kernelClient runCellWithIdentifier:cell.identifier
                                     language:cell.language
                                       source:cell.source
                                outputHandler:^(NSString *text, BOOL isStderr) {
        NPCellOutput *chunk = [NPCellOutput outputWithKind:(isStderr ? NPCellOutputKindStderr : NPCellOutputKindStdout)
                                                        text:text];
        cell.outputs = [cell.outputs arrayByAddingObject:chunk];
        [weakController refresh];
    }
                                   completion:^(BOOL success, NSArray<NPCellOutput *> *outputs) {
        if (outputs.count > 0) {
            cell.outputs = [cell.outputs arrayByAddingObjectsFromArray:outputs];
        }
        weakSelf.executionCounter += 1;
        cell.executionCount = weakSelf.executionCounter;
        [weakController setRunning:NO];
        [weakController refresh];
        [weakSelf.document updateChangeCount:NSChangeDone];
    }];
}

#pragma mark - NSToolbarDelegate

- (NSArray<NSToolbarItemIdentifier> *)toolbarDefaultItemIdentifiers:(NSToolbar *)toolbar {
    return @[NPAddCellItemIdentifier, NPRestartKernelItemIdentifier];
}

- (NSArray<NSToolbarItemIdentifier> *)toolbarAllowedItemIdentifiers:(NSToolbar *)toolbar {
    return @[NPAddCellItemIdentifier, NPRestartKernelItemIdentifier];
}

- (nullable NSToolbarItem *)toolbar:(NSToolbar *)toolbar
      itemForItemIdentifier:(NSToolbarItemIdentifier)itemIdentifier
  willBeInsertedIntoToolbar:(BOOL)flag {
    if ([itemIdentifier isEqualToString:NPAddCellItemIdentifier]) {
        NSToolbarItem *item = [[NSToolbarItem alloc] initWithItemIdentifier:itemIdentifier];
        item.label = @"Add Cell";
        item.image = [NSImage imageWithSystemSymbolName:@"plus" accessibilityDescription:@"Add Cell"];
        item.target = self;
        item.action = @selector(addCellButtonTapped:);
        return item;
    }
    if ([itemIdentifier isEqualToString:NPRestartKernelItemIdentifier]) {
        NSToolbarItem *item = [[NSToolbarItem alloc] initWithItemIdentifier:itemIdentifier];
        item.label = @"Restart Kernel";
        item.image = [NSImage imageWithSystemSymbolName:@"arrow.clockwise" accessibilityDescription:@"Restart Kernel"];
        item.target = self;
        item.action = @selector(restartKernelButtonTapped:);
        return item;
    }
    return nil;
}

@end
