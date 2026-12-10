// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/testing/earl_grey_mcp/eg_mcp_app_introspector.h"

#import <objc/runtime.h>

#import <cstdlib>
#import <string>
#import <string_view>

#import "base/apple/foundation_util.h"
#import "base/check.h"
#import "base/no_destructor.h"
#import "base/strings/sys_string_conversions.h"

namespace {

// Dictionary keys for introspected class and method metadata.
NSString* const kClassNameKey = @"className";
NSString* const kSuperclassNameKey = @"superclass";
NSString* const kClassMethodsKey = @"classMethods";
NSString* const kInstanceMethodsKey = @"instanceMethods";
NSString* const kReturnTypeKey = @"returnType";
NSString* const kArgTypesKey = @"argTypes";

// Bundled JSON5 config filename and top-level keys for introspector filters.
NSString* const kConfigFileName = @"mcp_config.json5";
NSString* const kExcludedClassesConfigKey = @"excluded_classes";
NSString* const kExcludedSelectorsConfigKey = @"excluded_selectors";
NSString* const kIncludedClassPrefixesConfigKey = @"included_class_prefixes";
NSString* const kIncludedClassSuffixesConfigKey = @"included_class_suffixes";
NSString* const kIncludedClassesConfigKey = @"included_classes";

// First argument index in split method type tokens after return (0), `self`
// (1), and `_cmd` (2).
constexpr NSUInteger kFirstSplitArgTokenIndex = 3;

// Advances `pos` past a balanced group starting with `openChar` and ending with
// `closeChar`.
size_t SkipBalancedGroup(std::string_view text,
                         size_t pos,
                         char openChar,
                         char closeChar) {
  int depth = 0;
  while (pos < text.size()) {
    if (text[pos] == openChar) {
      ++depth;
    } else if (text[pos] == closeChar) {
      --depth;
      if (depth == 0) {
        return pos + 1;
      }
    }
    ++pos;
  }
  return text.size();
}

// Consumes a single Objective-C type token from `encoding` starting at `pos`
// and returns the index immediately following the type token.
size_t ConsumeSingleTypeToken(std::string_view encoding, size_t pos) {
  while (pos < encoding.size() && (encoding[pos] == 'r' ||   // const
                                   encoding[pos] == 'n' ||   // in
                                   encoding[pos] == 'N' ||   // inout
                                   encoding[pos] == 'o' ||   // out
                                   encoding[pos] == 'O' ||   // bycopy
                                   encoding[pos] == 'R' ||   // byref
                                   encoding[pos] == 'V' ||   // oneway
                                   encoding[pos] == '^')) {  // pointer
    ++pos;
  }
  if (pos >= encoding.size()) {
    return pos;
  }
  char ch = encoding[pos];
  if (ch == '{') {
    return SkipBalancedGroup(encoding, pos, '{', '}');
  }
  if (ch == '(') {
    return SkipBalancedGroup(encoding, pos, '(', ')');
  }
  if (ch == '[') {
    return SkipBalancedGroup(encoding, pos, '[', ']');
  }
  if (ch == '@') {
    ++pos;
    if (pos < encoding.size() && encoding[pos] == '?') {
      return pos + 1;
    }
    if (pos < encoding.size() && encoding[pos] == '"') {
      ++pos;
      while (pos < encoding.size() && encoding[pos] != '"') {
        ++pos;
      }
      return pos < encoding.size() ? pos + 1 : pos;
    }
    return pos;
  }
  return pos + 1;
}

// Immutable runtime filtering rules loaded once from `mcp_config.json5`.
// All collections are validated non-nil and contain only non-empty strings.
struct IntrospectorConfig {
  // Exact class names excluded from introspection even if an inclusion rule
  // matches (e.g. internal plumbing `*AppInterface` classes).
  NSSet<NSString*>* excluded_classes;
  // Exact selector names omitted from every discovered class's method maps.
  NSSet<NSString*>* excluded_selectors;
  // Class name prefixes that qualify a class for introspection (e.g. `GREY`).
  NSArray<NSString*>* included_class_prefixes;
  // Class name suffixes that qualify a class for introspection.
  NSArray<NSString*>* included_class_suffixes;
  // Exact class names that qualify for introspection regardless of prefix or
  // suffix.
  NSSet<NSString*>* included_classes;
};

// Extracts and validates a required array of non-empty strings for `key` from
// `configDictionary`.
NSArray<NSString*>* ReadStringArray(NSDictionary* configDictionary,
                                    NSString* key) {
  NSArray* rawArray = base::apple::ObjCCast<NSArray>(configDictionary[key]);
  CHECK(rawArray) << base::SysNSStringToUTF8(kConfigFileName)
                  << " missing or non-array key: "
                  << base::SysNSStringToUTF8(key);
  NSMutableArray<NSString*>* strings =
      [NSMutableArray arrayWithCapacity:rawArray.count];
  for (NSObject* element in rawArray) {
    NSString* entry = base::apple::ObjCCast<NSString>(element);
    CHECK(entry && entry.length > 0)
        << base::SysNSStringToUTF8(kConfigFileName)
        << " has invalid entry under key: " << base::SysNSStringToUTF8(key);
    [strings addObject:entry];
  }
  return strings;
}

// Loads and validates the introspector filter config from `kConfigFileName`.
IntrospectorConfig LoadIntrospectorConfig() {
  NSBundle* bundle = [NSBundle bundleForClass:[EGMCPAppIntrospector class]];
  NSURL* url = [bundle URLForResource:kConfigFileName withExtension:nil];
  CHECK(url) << "Failed to locate " << base::SysNSStringToUTF8(kConfigFileName)
             << " in bundle.";
  NSError* error = nil;
  NSData* data = [NSData dataWithContentsOfURL:url options:0 error:&error];
  CHECK(data) << "Failed to read " << base::SysNSStringToUTF8(kConfigFileName)
              << ": "
              << (error ? base::SysNSStringToUTF8(error.localizedDescription)
                        : "unknown error");
  error = nil;
  NSObject* parsed =
      [NSJSONSerialization JSONObjectWithData:data
                                      options:NSJSONReadingJSON5Allowed
                                        error:&error];
  NSDictionary* dictionary = base::apple::ObjCCast<NSDictionary>(parsed);
  CHECK(dictionary) << "Failed to parse "
                    << base::SysNSStringToUTF8(kConfigFileName) << ": "
                    << (error ? base::SysNSStringToUTF8(
                                    error.localizedDescription)
                              : "top-level value is not an object");
  return IntrospectorConfig{
      .excluded_classes = [NSSet
          setWithArray:ReadStringArray(dictionary, kExcludedClassesConfigKey)],
      .excluded_selectors =
          [NSSet setWithArray:ReadStringArray(dictionary,
                                              kExcludedSelectorsConfigKey)],
      .included_class_prefixes =
          ReadStringArray(dictionary, kIncludedClassPrefixesConfigKey),
      .included_class_suffixes =
          ReadStringArray(dictionary, kIncludedClassSuffixesConfigKey),
      .included_classes = [NSSet
          setWithArray:ReadStringArray(dictionary, kIncludedClassesConfigKey)],
  };
}

// Returns the cached introspector filter config loaded from
// `mcp_config.json5`.
const IntrospectorConfig& GetIntrospectorConfig() {
  static const base::NoDestructor<IntrospectorConfig> config(
      LoadIntrospectorConfig());
  return *config;
}

// Returns YES if `className` matches an EarlGrey inclusion rule in
// `mcp_config.json5`. Returns NO for empty, `_`-prefixed,
// `NSKVONotifying_`-prefixed, and `excluded_classes` names even when they
// match an inclusion rule.
BOOL IsEarlGreyRelevantClassName(NSString* className,
                                 const IntrospectorConfig& config) {
  if (!className.length || [className hasPrefix:@"_"] ||
      [className hasPrefix:@"NSKVONotifying_"] ||
      [config.excluded_classes containsObject:className]) {
    return NO;
  }
  for (NSString* prefix in config.included_class_prefixes) {
    if ([className hasPrefix:prefix]) {
      return YES;
    }
  }
  for (NSString* suffix in config.included_class_suffixes) {
    if ([className hasSuffix:suffix]) {
      return YES;
    }
  }
  return [config.included_classes containsObject:className];
}

// Extracts a `returnType`/`argTypes` metadata dictionary for `method`, or
// returns nil if `method` has no parseable type encoding.
NSDictionary<NSString*, id>* ExtractMethodMetadata(Method method) {
  const char* rawEncoding = method_getTypeEncoding(method);
  if (!rawEncoding) {
    return nil;
  }
  NSArray<NSString*>* tokens = [EGMCPAppIntrospector
      splitMethodTypeEncoding:base::SysUTF8ToNSString(rawEncoding)];
  if (tokens.count == 0) {
    return nil;
  }

  NSMutableArray<NSString*>* argTypes = [NSMutableArray array];
  for (NSUInteger i = kFirstSplitArgTokenIndex; i < tokens.count; ++i) {
    [argTypes addObject:tokens[i]];
  }
  return @{
    kReturnTypeKey : tokens[0],
    kArgTypesKey : argTypes,
  };
}

// Copies all direct methods on `targetClass` (class or metaclass) into a
// selector-keyed dictionary.
NSDictionary<NSString*, NSDictionary<NSString*, id>*>*
CopyDirectMethodsForClass(Class targetClass, const IntrospectorConfig& config) {
  NSMutableDictionary<NSString*, NSDictionary<NSString*, id>*>*
      methodsDictionary = [NSMutableDictionary dictionary];
  unsigned int methodCount = 0;
  Method* methodList = class_copyMethodList(targetClass, &methodCount);
  if (!methodList) {
    return methodsDictionary;
  }

  for (unsigned int i = 0; i < methodCount; ++i) {
    Method method = methodList[i];
    SEL selector = method_getName(method);
    NSString* selectorName = NSStringFromSelector(selector);
    // Skip compiler-generated C++ hooks (`.cxx_construct`/`.cxx_destruct`),
    // private runtime selectors (`_*`), and configured plumbing selectors.
    if (!selectorName.length || [selectorName hasPrefix:@"."] ||
        [selectorName hasPrefix:@"_"] ||
        [config.excluded_selectors containsObject:selectorName]) {
      continue;
    }
    // `class_copyMethodList` lists category overrides before the class's
    // original methods; keep the first (active) entry for each selector.
    if (methodsDictionary[selectorName]) {
      continue;
    }
    NSDictionary<NSString*, id>* metadata = ExtractMethodMetadata(method);
    if (metadata) {
      methodsDictionary[selectorName] = metadata;
    }
  }
  free(methodList);
  return methodsDictionary;
}

// Returns the class metadata dictionary (`className`, `superclass`,
// `classMethods`, `instanceMethods`) for `targetClass`.
NSDictionary<NSString*, id>* IntrospectClass(Class targetClass,
                                             NSString* className,
                                             const IntrospectorConfig& config) {
  Class metaclass = object_getClass(targetClass);
  NSDictionary<NSString*, NSDictionary<NSString*, id>*>* classMethods =
      CopyDirectMethodsForClass(metaclass, config);
  NSDictionary<NSString*, NSDictionary<NSString*, id>*>* instanceMethods =
      CopyDirectMethodsForClass(targetClass, config);

  Class superclass = class_getSuperclass(targetClass);
  NSString* superclassName = superclass ? NSStringFromClass(superclass) : @"";
  return @{
    kClassNameKey : className,
    kSuperclassNameKey : superclassName,
    kClassMethodsKey : classMethods,
    kInstanceMethodsKey : instanceMethods,
  };
}

}  // namespace

@implementation EGMCPAppIntrospector

#pragma mark - Public

+ (NSDictionary<NSString*, NSDictionary<NSString*, id>*>*)
    introspectLoadedEarlGreyClasses {
  NSMutableDictionary<NSString*, NSDictionary<NSString*, id>*>* result =
      [NSMutableDictionary dictionary];
  unsigned int classCount = 0;
  Class* classList = objc_copyClassList(&classCount);
  if (!classList) {
    return result;
  }

  const IntrospectorConfig& config = GetIntrospectorConfig();
  for (unsigned int i = 0; i < classCount; ++i) {
    @autoreleasepool {
      NSString* className =
          base::SysUTF8ToNSString(class_getName(classList[i]));
      if (!IsEarlGreyRelevantClassName(className, config)) {
        continue;
      }
      result[className] = IntrospectClass(classList[i], className, config);
    }
  }
  free(classList);
  return result;
}

+ (NSString*)sanitizeMethodTypeEncoding:(NSString*)rawEncoding {
  if (!rawEncoding.length) {
    return @"";
  }
  std::string input = base::SysNSStringToUTF8(rawEncoding);
  std::string output;
  output.reserve(input.size());
  size_t pos = 0;
  while (pos < input.size()) {
    if (input[pos] == '^' && pos + 1 < input.size() && input[pos + 1] == '{') {
      output += "^v";
      pos = SkipBalancedGroup(input, pos + 1, '{', '}');
      continue;
    }
    output.push_back(input[pos]);
    ++pos;
  }
  return base::SysUTF8ToNSString(output);
}

+ (NSArray<NSString*>*)splitMethodTypeEncoding:(NSString*)rawEncoding {
  NSMutableArray<NSString*>* tokens = [NSMutableArray array];
  if (!rawEncoding.length) {
    return tokens;
  }
  std::string input = base::SysNSStringToUTF8(rawEncoding);
  size_t pos = 0;
  while (pos < input.size()) {
    size_t nextPos = ConsumeSingleTypeToken(input, pos);
    if (nextPos <= pos) {
      break;
    }
    std::string_view tokenView =
        std::string_view(input).substr(pos, nextPos - pos);
    if (NSString* token = base::SysUTF8ToNSString(tokenView)) {
      [tokens addObject:token];
    }
    pos = nextPos;
    while (pos < input.size() && ((input[pos] >= '0' && input[pos] <= '9') ||
                                  input[pos] == '-' || input[pos] == '+')) {
      ++pos;
    }
  }
  return tokens;
}

@end
