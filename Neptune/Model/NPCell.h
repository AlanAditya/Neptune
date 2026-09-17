//
//  NPCell.h
//  Neptune
//

#import <Foundation/Foundation.h>
#import "NPCellOutput.h"

NS_ASSUME_NONNULL_BEGIN

typedef NSString *NPCellLanguage NS_TYPED_ENUM;
/// Incremental, persistent-state execution via the embedded clang Interpreter.
extern NPCellLanguage const NPCellLanguageCPP;
/// Recompile-accumulated-declarations-and-run execution (see kernel design notes).
extern NPCellLanguage const NPCellLanguageObjCPP;

/// One cell in a notebook: a block of source in a single language, plus
/// whatever output was produced the last time it was run.
@interface NPCell : NSObject

@property (nonatomic, copy, readonly) NSString *identifier;
@property (nonatomic, copy) NPCellLanguage language;
@property (nonatomic, copy) NSString *source;
@property (nonatomic, copy) NSArray<NPCellOutput *> *outputs;
/// 0 means "never run", matching Jupyter's blank `[ ]` prompt.
@property (nonatomic, assign) NSInteger executionCount;

- (instancetype)initWithLanguage:(NPCellLanguage)language source:(NSString *)source;

- (NSDictionary<NSString *, id> *)dictionaryRepresentation;
+ (nullable instancetype)cellFromDictionary:(NSDictionary<NSString *, id> *)dictionary;

@end

NS_ASSUME_NONNULL_END
