//
//  NPCell.m
//  Neptune
//

#import "NPCell.h"

NPCellLanguage const NPCellLanguageCPP = @"cpp";
NPCellLanguage const NPCellLanguageObjCPP = @"objcpp";

@implementation NPCell

- (instancetype)initWithLanguage:(NPCellLanguage)language source:(NSString *)source {
    self = [super init];
    if (self) {
        _identifier = [[NSUUID UUID] UUIDString];
        _language = [language copy];
        _source = [source copy];
        _outputs = @[];
        _executionCount = 0;
    }
    return self;
}

- (NSDictionary<NSString *, id> *)dictionaryRepresentation {
    NSMutableArray<NSDictionary *> *outputDicts = [NSMutableArray arrayWithCapacity:self.outputs.count];
    for (NPCellOutput *output in self.outputs) {
        [outputDicts addObject:[output dictionaryRepresentation]];
    }
    return @{
        @"id": self.identifier,
        @"language": self.language,
        @"source": self.source ?: @"",
        @"outputs": outputDicts,
        @"executionCount": @(self.executionCount),
    };
}

+ (nullable instancetype)cellFromDictionary:(NSDictionary<NSString *, id> *)dictionary {
    NSString *language = dictionary[@"language"];
    NSString *source = dictionary[@"source"];
    if (![language isKindOfClass:[NSString class]] || ![source isKindOfClass:[NSString class]]) {
        return nil;
    }

    NPCell *cell = [[self alloc] initWithLanguage:language source:source];

    NSString *identifier = dictionary[@"id"];
    if ([identifier isKindOfClass:[NSString class]] && identifier.length > 0) {
        cell->_identifier = [identifier copy];
    }

    NSNumber *executionCount = dictionary[@"executionCount"];
    if ([executionCount isKindOfClass:[NSNumber class]]) {
        cell.executionCount = executionCount.integerValue;
    }

    NSArray *outputDicts = dictionary[@"outputs"];
    if ([outputDicts isKindOfClass:[NSArray class]]) {
        NSMutableArray<NPCellOutput *> *outputs = [NSMutableArray arrayWithCapacity:outputDicts.count];
        for (id outputDict in outputDicts) {
            if ([outputDict isKindOfClass:[NSDictionary class]]) {
                NPCellOutput *output = [NPCellOutput outputFromDictionary:outputDict];
                if (output) {
                    [outputs addObject:output];
                }
            }
        }
        cell.outputs = outputs;
    }

    return cell;
}

@end
