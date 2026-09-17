//
//  NPCellOutput.h
//  Neptune
//

#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

typedef NSString *NPCellOutputKind NS_TYPED_ENUM;
extern NPCellOutputKind const NPCellOutputKindStdout;
extern NPCellOutputKind const NPCellOutputKindStderr;
extern NPCellOutputKind const NPCellOutputKindError;
extern NPCellOutputKind const NPCellOutputKindResult;

/// A single chunk of output produced by running a cell (stdout, stderr,
/// a compiler diagnostic, or a printed expression result).
@interface NPCellOutput : NSObject

@property (nonatomic, copy) NPCellOutputKind kind;
@property (nonatomic, copy) NSString *text;

+ (instancetype)outputWithKind:(NPCellOutputKind)kind text:(NSString *)text;

- (NSDictionary<NSString *, id> *)dictionaryRepresentation;
+ (nullable instancetype)outputFromDictionary:(NSDictionary<NSString *, id> *)dictionary;

@end

NS_ASSUME_NONNULL_END
