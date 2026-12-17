// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/testing/earl_grey_mcp/eg_mcp_value_marshaling.h"

#import <CoreGraphics/CoreGraphics.h>
#import <objc/runtime.h>

#import <cmath>
#import <cstdint>
#import <string>
#import <string_view>

#import "base/apple/foundation_util.h"
#import "base/check.h"
#import "base/strings/string_util.h"
#import "base/strings/sys_string_conversions.h"
#import "ios/testing/earl_grey_mcp/eg_mcp_object_store.h"

namespace {

// Returns whether `type_hint` refers to `NSURL` as a standalone type name
// (excluding subclasses or unrelated types such as `NSURLRequest`).
bool IsNSURLTypeHint(NSString* type_hint) {
  if (!type_hint.length) {
    return false;
  }
  std::string hint = base::SysNSStringToUTF8(type_hint);
  constexpr std::string_view kTarget = "NSURL";
  auto is_ident_char = [](char ch) {
    return base::IsAsciiAlpha(ch) || base::IsAsciiDigit(ch) || ch == '_';
  };
  size_t pos = hint.find(kTarget);
  while (pos != std::string::npos) {
    bool left_ok = (pos == 0) || !is_ident_char(hint[pos - 1]);
    size_t end = pos + kTarget.size();
    bool right_ok = (end == hint.size()) || !is_ident_char(hint[end]);
    if (left_ok && right_ok) {
      return true;
    }
    pos = hint.find(kTarget, pos + 1);
  }
  return false;
}

// Binds a struct argument into `invocation` at `arg_index`.
bool BindStructOrPointerArgument(NSInvocation* invocation,
                                 NSUInteger arg_index,
                                 std::string_view raw_type,
                                 id json_arg,
                                 NSString** error_out) {
  // A non-dictionary argument leaves `dict` nil, which yields zeroed fields.
  NSDictionary* dict = base::apple::ObjCCast<NSDictionary>(json_arg);
  if (raw_type.starts_with("{CGPoint=")) {
    CGPoint point =
        CGPointMake([dict[@"x"] doubleValue], [dict[@"y"] doubleValue]);
    [invocation setArgument:&point atIndex:arg_index];
    return true;
  }
  if (raw_type.starts_with("{CGVector=")) {
    CGVector vector =
        CGVectorMake([dict[@"dx"] doubleValue], [dict[@"dy"] doubleValue]);
    [invocation setArgument:&vector atIndex:arg_index];
    return true;
  }
  if (raw_type.starts_with("{CGSize=")) {
    CGSize size =
        CGSizeMake([dict[@"width"] doubleValue], [dict[@"height"] doubleValue]);
    [invocation setArgument:&size atIndex:arg_index];
    return true;
  }
  if (raw_type.starts_with("{CGRect=")) {
    CGRect rect =
        CGRectMake([dict[@"x"] doubleValue], [dict[@"y"] doubleValue],
                   [dict[@"width"] doubleValue], [dict[@"height"] doubleValue]);
    [invocation setArgument:&rect atIndex:arg_index];
    return true;
  }
  if (raw_type.starts_with("{_NSRange=")) {
    NSRange range = NSMakeRange([dict[@"location"] unsignedIntegerValue],
                                [dict[@"length"] unsignedIntegerValue]);
    [invocation setArgument:&range atIndex:arg_index];
    return true;
  }
  if (error_out) {
    *error_out = [NSString
        stringWithFormat:@"Unsupported struct/pointer argument encoding '%@'",
                         base::SysUTF8ToNSString(raw_type)];
  }
  return false;
}

// Returns whether `sel` belongs to an ARC method family (`alloc`, `copy`,
// `mutableCopy`, `new`) whose object result is returned +1 retained. `init` is
// left out on purpose: it also consumes `self`, which `NSInvocation` passes
// unretained, so its result is already balanced. eDO applies the same rule.
// This only holds when `init` returns `self`; a local `init` that returns nil
// or a replacement object is not balanced.
bool SelectorReturnsRetainedObject(SEL sel) {
  std::string_view name(sel_getName(sel));
  while (!name.empty() && name.front() == '_') {
    name.remove_prefix(1);
  }
  for (std::string_view family : {"alloc", "copy", "mutableCopy", "new"}) {
    if (!name.starts_with(family)) {
      continue;
    }
    if (name.size() == family.size() ||
        !base::IsAsciiLower(name[family.size()])) {
      return true;
    }
  }
  return false;
}

// Converts an Objective-C object return value `obj` into a JSON-compatible
// value or stores it in `object_store` as a typed handle. Returns nil when
// `obj` is a non-finite `NSNumber` that cannot be serialized as JSON.
id ConvertObjectReturnValue(id obj,
                            NSString* return_type_hint,
                            EGMCPObjectStore* object_store) {
  if (!obj || obj == [NSNull null]) {
    return [NSNull null];
  }
  if ([obj isProxy]) {
    return [object_store storeObject:obj withTypeHint:return_type_hint];
  }
  if ([obj isKindOfClass:[NSString class]]) {
    return obj;
  }
  if (NSNumber* number = base::apple::ObjCCast<NSNumber>(obj)) {
    if (!std::isfinite(number.doubleValue)) {
      return nil;
    }
    return number;
  }
  if (NSURL* url = base::apple::ObjCCast<NSURL>(obj)) {
    return url.absoluteString ?: [NSNull null];
  }
  if (NSError* error = base::apple::ObjCCast<NSError>(obj)) {
    return eg_mcp::SerializeNSError(error);
  }
  if ([NSJSONSerialization isValidJSONObject:obj]) {
    return obj;
  }
  return [object_store storeObject:obj withTypeHint:return_type_hint];
}

// Returns `fields`, or nil if any value is NaN or infinite, since non-finite
// numbers are not JSON-serializable (e.g. `CGRectNull` has infinite origins).
NSDictionary<NSString*, NSNumber*>* FiniteFieldsOrNil(
    NSDictionary<NSString*, NSNumber*>* fields) {
  for (NSNumber* value in fields.allValues) {
    if (!std::isfinite(value.doubleValue)) {
      return nil;
    }
  }
  return fields;
}

}  // namespace

namespace eg_mcp {

std::string_view StripEncodingQualifiers(const char* raw_encoding) {
  if (!raw_encoding) {
    return {};
  }
  std::string_view encoding(raw_encoding);
  while (!encoding.empty() &&
         (encoding.front() == 'r' || encoding.front() == 'n' ||
          encoding.front() == 'N' || encoding.front() == 'o' ||
          encoding.front() == 'O' || encoding.front() == 'R' ||
          encoding.front() == 'V')) {
    encoding.remove_prefix(1);
  }
  return encoding;
}

bool BindInvocationArgument(NSInvocation* invocation,
                            NSUInteger arg_index,
                            const char* raw_encoding,
                            NSString* declared_type_hint,
                            id json_arg,
                            EGMCPObjectStore* object_store,
                            NSString** error_out) {
  std::string_view type = StripEncodingQualifiers(raw_encoding);
  // C strings and objects created while binding are only kept alive by an
  // `invocation` that retains its arguments.
  CHECK(invocation.argumentsRetained);
  if (type.empty()) {
    if (error_out) {
      *error_out = @"Missing argument type encoding";
    }
    return false;
  }
  if (json_arg == [NSNull null]) {
    json_arg = nil;
  }

  switch (type.front()) {
    case 'B': {
      bool val = [json_arg respondsToSelector:@selector(boolValue)]
                     ? [json_arg boolValue]
                     : false;
      [invocation setArgument:&val atIndex:arg_index];
      return true;
    }
    case 'c': {
      char val = [json_arg respondsToSelector:@selector(charValue)]
                     ? [json_arg charValue]
                     : 0;
      [invocation setArgument:&val atIndex:arg_index];
      return true;
    }
    case 'C': {
      uint8_t val = [json_arg respondsToSelector:@selector(unsignedCharValue)]
                        ? [json_arg unsignedCharValue]
                        : 0;
      [invocation setArgument:&val atIndex:arg_index];
      return true;
    }
    case 's': {
      int16_t val = [json_arg respondsToSelector:@selector(shortValue)]
                        ? [json_arg shortValue]
                        : 0;
      [invocation setArgument:&val atIndex:arg_index];
      return true;
    }
    case 'S': {
      uint16_t val = [json_arg respondsToSelector:@selector(unsignedShortValue)]
                         ? [json_arg unsignedShortValue]
                         : 0;
      [invocation setArgument:&val atIndex:arg_index];
      return true;
    }
    case 'i': {
      int val = [json_arg respondsToSelector:@selector(intValue)]
                    ? [json_arg intValue]
                    : 0;
      [invocation setArgument:&val atIndex:arg_index];
      return true;
    }
    case 'I': {
      uint32_t val = [json_arg respondsToSelector:@selector(unsignedIntValue)]
                         ? [json_arg unsignedIntValue]
                         : 0;
      [invocation setArgument:&val atIndex:arg_index];
      return true;
    }
    case 'q': {
      int64_t val = [json_arg respondsToSelector:@selector(longLongValue)]
                        ? [json_arg longLongValue]
                        : 0;
      [invocation setArgument:&val atIndex:arg_index];
      return true;
    }
    case 'Q': {
      uint64_t val =
          [json_arg respondsToSelector:@selector(unsignedLongLongValue)]
              ? [json_arg unsignedLongLongValue]
              : 0;
      [invocation setArgument:&val atIndex:arg_index];
      return true;
    }
    case 'f': {
      float val = [json_arg respondsToSelector:@selector(floatValue)]
                      ? [json_arg floatValue]
                      : 0.0f;
      [invocation setArgument:&val atIndex:arg_index];
      return true;
    }
    case 'd': {
      double val = [json_arg respondsToSelector:@selector(doubleValue)]
                       ? [json_arg doubleValue]
                       : 0.0;
      [invocation setArgument:&val atIndex:arg_index];
      return true;
    }
    case '*': {
      if (!json_arg) {
        const char* c_str = nullptr;
        [invocation setArgument:&c_str atIndex:arg_index];
        return true;
      }
      NSString* str = base::apple::ObjCCast<NSString>(json_arg);
      if (!str) {
        str = [json_arg description];
      }
      // `retainArguments` makes `invocation` copy the C string, so it does not
      // need to outlive this scope.
      const char* c_str = str.UTF8String;
      [invocation setArgument:&c_str atIndex:arg_index];
      return true;
    }
    case ':': {
      if (!json_arg) {
        SEL null_sel = nullptr;
        [invocation setArgument:&null_sel atIndex:arg_index];
        return true;
      }
      NSString* sel_name = base::apple::ObjCCast<NSString>(json_arg);
      if (!sel_name) {
        sel_name = [json_arg description];
      }
      SEL sel_val = NSSelectorFromString(sel_name ?: @"");
      [invocation setArgument:&sel_val atIndex:arg_index];
      return true;
    }
    case '@': {
      // Objective-C encodes block parameters as `@?`. With `retainArguments`
      // enabled, `setArgument:` calls `Block_copy` on non-nil block values, so
      // non-nil JSON arguments must be rejected to avoid memory corruption.
      if (type.starts_with("@?")) {
        if (json_arg) {
          if (error_out) {
            *error_out = @"Block parameters only accept null/nil arguments";
          }
          return false;
        }
        id block_arg = nil;
        [invocation setArgument:&block_arg atIndex:arg_index];
        return true;
      }
      id obj_arg = json_arg;
      if (NSString* str_arg = base::apple::ObjCCast<NSString>(json_arg)) {
        if ([EGMCPObjectStore isHandleString:str_arg]) {
          obj_arg = [object_store objectForHandle:str_arg];
          if (!obj_arg) {
            if (error_out) {
              *error_out = [NSString
                  stringWithFormat:@"Unknown or released handle '%@'", str_arg];
            }
            return false;
          }
        } else if (IsNSURLTypeHint(declared_type_hint)) {
          obj_arg = [NSURL URLWithString:str_arg];
          if (!obj_arg) {
            if (error_out) {
              *error_out = [NSString
                  stringWithFormat:@"Invalid URL string '%@'", str_arg];
            }
            return false;
          }
        }
      }
      [invocation setArgument:&obj_arg atIndex:arg_index];
      return true;
    }
    case '{':
      return BindStructOrPointerArgument(invocation, arg_index, type, json_arg,
                                         error_out);
    default:
      if (error_out) {
        *error_out =
            [NSString stringWithFormat:@"Unsupported argument encoding '%@'",
                                       base::SysUTF8ToNSString(type)];
      }
      return false;
  }
}

NSDictionary<NSString*, id>* SerializeNSError(NSError* error) {
  return @{
    @"domain" : error.domain ?: @"",
    @"code" : @(error.code),
    @"localizedDescription" : error.localizedDescription ?: @"",
  };
}

id ExtractReturnValue(NSInvocation* invocation,
                      NSString* return_type_hint,
                      EGMCPObjectStore* object_store) {
  std::string_view raw_return =
      StripEncodingQualifiers(invocation.methodSignature.methodReturnType);
  if (raw_return.empty() || raw_return.front() == 'v') {
    return [NSNull null];
  }

  switch (raw_return.front()) {
    case 'B': {
      bool val = false;
      [invocation getReturnValue:&val];
      return @(val);
    }
    case 'c': {
      char val = 0;
      [invocation getReturnValue:&val];
      if (return_type_hint && ([return_type_hint isEqualToString:@"BOOL"] ||
                               [return_type_hint isEqualToString:@"bool"])) {
        return @(static_cast<BOOL>(val));
      }
      return @(val);
    }
    case 'C': {
      uint8_t val = 0;
      [invocation getReturnValue:&val];
      return @(val);
    }
    case 's': {
      int16_t val = 0;
      [invocation getReturnValue:&val];
      return @(val);
    }
    case 'S': {
      uint16_t val = 0;
      [invocation getReturnValue:&val];
      return @(val);
    }
    case 'i': {
      int val = 0;
      [invocation getReturnValue:&val];
      return @(val);
    }
    case 'I': {
      uint32_t val = 0;
      [invocation getReturnValue:&val];
      return @(val);
    }
    case 'q': {
      int64_t val = 0;
      [invocation getReturnValue:&val];
      return @(val);
    }
    case 'Q': {
      uint64_t val = 0;
      [invocation getReturnValue:&val];
      return @(val);
    }
    case 'f': {
      float val = 0.0f;
      [invocation getReturnValue:&val];
      if (!std::isfinite(val)) {
        return nil;
      }
      return @(val);
    }
    case 'd': {
      double val = 0.0;
      [invocation getReturnValue:&val];
      if (!std::isfinite(val)) {
        return nil;
      }
      return @(val);
    }
    case '*': {
      const char* c_str = nullptr;
      [invocation getReturnValue:&c_str];
      return c_str ? @(c_str) : [NSNull null];
    }
    case ':': {
      SEL sel_val = nullptr;
      [invocation getReturnValue:&sel_val];
      if (!sel_val) {
        return [NSNull null];
      }
      return NSStringFromSelector(sel_val);
    }
    case '@':
    case '#': {
      CFTypeRef raw_ref = nullptr;
      [invocation getReturnValue:&raw_ref];
      // `NSInvocation` does not balance the +1 result of retained-return
      // method families (including remote eDO returns), so transfer ownership
      // to ARC for those selectors.
      id retained_obj = nil;
      if (SelectorReturnsRetainedObject(invocation.selector)) {
        retained_obj = (__bridge_transfer id)raw_ref;
      } else {
        retained_obj = (__bridge id)raw_ref;
      }
      return ConvertObjectReturnValue(retained_obj, return_type_hint,
                                      object_store);
    }
    case '{': {
      if (raw_return.starts_with("{CGPoint=")) {
        CGPoint point = {};
        [invocation getReturnValue:&point];
        return FiniteFieldsOrNil(@{@"x" : @(point.x), @"y" : @(point.y)});
      }
      if (raw_return.starts_with("{CGVector=")) {
        CGVector vector = {};
        [invocation getReturnValue:&vector];
        return FiniteFieldsOrNil(@{@"dx" : @(vector.dx), @"dy" : @(vector.dy)});
      }
      if (raw_return.starts_with("{CGSize=")) {
        CGSize size = {};
        [invocation getReturnValue:&size];
        return FiniteFieldsOrNil(
            @{@"width" : @(size.width),
              @"height" : @(size.height)});
      }
      if (raw_return.starts_with("{CGRect=")) {
        CGRect rect = {};
        [invocation getReturnValue:&rect];
        return FiniteFieldsOrNil(@{
          @"x" : @(rect.origin.x),
          @"y" : @(rect.origin.y),
          @"width" : @(rect.size.width),
          @"height" : @(rect.size.height),
        });
      }
      if (raw_return.starts_with("{_NSRange=")) {
        NSRange range = NSMakeRange(0, 0);
        [invocation getReturnValue:&range];
        return @{@"location" : @(range.location), @"length" : @(range.length)};
      }
      return nil;
    }
    default:
      return nil;
  }
}

}  // namespace eg_mcp
