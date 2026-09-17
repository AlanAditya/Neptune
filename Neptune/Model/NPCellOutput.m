//
//  NPCellOutput.m
//  Neptune
//

#import "NPCellOutput.h"

NPCellOutputKind const NPCellOutputKindStdout = @"stdout";
NPCellOutputKind const NPCellOutputKindStderr = @"stderr";
NPCellOutputKind const NPCellOutputKindError = @"error";
NPCellOutputKind const NPCellOutputKindResult = @"result";

@implementation NPCellOutput

+ (instancetype)outputWithKind:(NPCellOutputKind)kind text:(NSString *)text {
    NPCellOutput *output = [[self alloc] init];
    output.kind = kind;
    output.text = text;
    return output;
}

- (NSDictionary<NSString *, id> *)dictionaryRepresentation {
    return @{
        @"kind": self.kind,
        @"text": self.text ?: @"",
    };
}

+ (nullable instancetype)outputFromDictionary:(NSDictionary<NSString *, id> *)dictionary {
    NSString *kind = dictionary[@"kind"];
    NSString *text = dictionary[@"text"];
    if (![kind isKindOfClass:[NSString class]] || ![text isKindOfClass:[NSString class]]) {
        return nil;
    }
    return [self outputWithKind:kind text:text];
}

@end
