//
//  NPNotebookDocument.mm
//  Neptune
//

#import "NPNotebookDocument.h"
#import "NotebookWindowController.h"

NSString * const NPNotebookDocumentType = @"com.aditya.neptune.notebook";

@interface NPNotebookDocument ()
@property (nonatomic, strong, readwrite) NSMutableArray<NPCell *> *cells;
@end

@implementation NPNotebookDocument

- (instancetype)init {
    self = [super init];
    if (self) {
        _cells = [NSMutableArray arrayWithObject:[[NPCell alloc] initWithLanguage:NPCellLanguageCPP source:@""]];
    }
    return self;
}

- (BOOL)autosavesInPlace {
    return YES;
}

- (void)makeWindowControllers {
    NotebookWindowController *controller = [[NotebookWindowController alloc] init];
    [self addWindowController:controller];
    [controller reloadFromDocument];
}

- (void)insertCell:(NPCell *)cell atIndex:(NSUInteger)index {
    [self.cells insertObject:cell atIndex:index];
    [self updateChangeCount:NSChangeDone];
}

- (void)removeCellAtIndex:(NSUInteger)index {
    if (index >= self.cells.count) {
        return;
    }
    [self.cells removeObjectAtIndex:index];
    [self updateChangeCount:NSChangeDone];
}

#pragma mark - Persistence

- (nullable NSData *)dataOfType:(NSString *)typeName error:(NSError **)outError {
    NSMutableArray<NSDictionary *> *cellDicts = [NSMutableArray arrayWithCapacity:self.cells.count];
    for (NPCell *cell in self.cells) {
        [cellDicts addObject:[cell dictionaryRepresentation]];
    }
    NSDictionary *root = @{
        @"format": @1,
        @"cells": cellDicts,
    };
    NSData *data = [NSJSONSerialization dataWithJSONObject:root
                                                     options:NSJSONWritingPrettyPrinted | NSJSONWritingSortedKeys
                                                       error:outError];
    return data;
}

- (BOOL)readFromData:(NSData *)data ofType:(NSString *)typeName error:(NSError **)outError {
    if (data.length == 0) {
        self.cells = [NSMutableArray arrayWithObject:[[NPCell alloc] initWithLanguage:NPCellLanguageCPP source:@""]];
        return YES;
    }

    NSDictionary *root = [NSJSONSerialization JSONObjectWithData:data options:0 error:outError];
    if (![root isKindOfClass:[NSDictionary class]]) {
        if (outError) {
            *outError = [NSError errorWithDomain:NSCocoaErrorDomain
                                             code:NSFileReadCorruptFileError
                                         userInfo:@{NSLocalizedDescriptionKey: @"This notebook file is not valid JSON."}];
        }
        return NO;
    }

    NSArray *cellDicts = root[@"cells"];
    if (![cellDicts isKindOfClass:[NSArray class]]) {
        if (outError) {
            *outError = [NSError errorWithDomain:NSCocoaErrorDomain
                                             code:NSFileReadCorruptFileError
                                         userInfo:@{NSLocalizedDescriptionKey: @"This notebook file is missing its cells."}];
        }
        return NO;
    }

    NSMutableArray<NPCell *> *cells = [NSMutableArray arrayWithCapacity:cellDicts.count];
    for (id cellDict in cellDicts) {
        if ([cellDict isKindOfClass:[NSDictionary class]]) {
            NPCell *cell = [NPCell cellFromDictionary:cellDict];
            if (cell) {
                [cells addObject:cell];
            }
        }
    }
    if (cells.count == 0) {
        [cells addObject:[[NPCell alloc] initWithLanguage:NPCellLanguageCPP source:@""]];
    }
    self.cells = cells;
    return YES;
}

@end
