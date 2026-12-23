// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "base/apple/foundation_util.h"
#import "base/check_op.h"
#import "base/strings/sys_string_conversions.h"
#import "ios/web/js_messaging/script_message_value_util.h"
#import "ios/web/js_messaging/web_view_js_utils.h"
#import "ios/web/public/js_messaging/script_message_dict_value.h"
#import "ios/web/public/js_messaging/script_message_list_value.h"
#import "ios/web/public/js_messaging/script_message_value.h"

namespace {

// Returns the object associated with `key` in `dict` if the type of that
// object matches `expected_type`. Otherwise returns `nullptr`.
id GetDictElementAndMatchType(NSDictionary* dict,
                              std::string_view key,
                              CFTypeID expected_type) {
  id element = [dict objectForKey:base::SysUTF8ToNSString(key)];
  if (!element || CFGetTypeID((__bridge CFTypeRef)element) != expected_type) {
    return nullptr;
  }

  return element;
}

// Returns `dict` if all keys are `NSString` instances, or a copy of `dict`
// containing only entries with `NSString` keys.
NSDictionary* FilterStringKeys(NSDictionary* dict) {
  bool has_non_string_key = false;
  for (id key in dict) {
    if (!base::apple::ObjCCast<NSString>(key)) {
      has_non_string_key = true;
      break;
    }
  }
  if (!has_non_string_key) {
    return dict;
  }
  NSMutableDictionary* filtered =
      [NSMutableDictionary dictionaryWithCapacity:[dict count]];
  for (id key in dict) {
    if (NSString* string_key = base::apple::ObjCCast<NSString>(key)) {
      filtered[string_key] = dict[string_key];
    }
  }
  return filtered;
}

}  // namespace

namespace web {

ScriptMessageDictIterator::ScriptMessageDictIterator() = default;

ScriptMessageDictIterator::ScriptMessageDictIterator(PassKey,
                                                     NSDictionary* data,
                                                     NSArray<NSString*>* keys,
                                                     size_t index)
    : data_(data), keys_(keys), index_(index) {
  CHECK_LE(index_, [keys_ count]);
}

ScriptMessageDictIterator::ScriptMessageDictIterator(
    const ScriptMessageDictIterator&) = default;
ScriptMessageDictIterator& ScriptMessageDictIterator::operator=(
    const ScriptMessageDictIterator&) = default;
ScriptMessageDictIterator::ScriptMessageDictIterator(
    ScriptMessageDictIterator&&) noexcept = default;
ScriptMessageDictIterator& ScriptMessageDictIterator::operator=(
    ScriptMessageDictIterator&&) noexcept = default;
ScriptMessageDictIterator::~ScriptMessageDictIterator() = default;

ScriptMessageDictIterator::value_type ScriptMessageDictIterator::operator*()
    const {
  CHECK_LT(index_, [keys_ count]);
  NSString* key = keys_[index_];
  return {base::SysNSStringToUTF8(key),
          CreateScriptMessageValue([data_ objectForKey:key])};
}

ScriptMessageDictIterator& ScriptMessageDictIterator::operator++() {
  ++index_;
  return *this;
}

ScriptMessageDictIterator ScriptMessageDictIterator::operator++(int) {
  ScriptMessageDictIterator copy = *this;
  ++(*this);
  return copy;
}

bool operator==(const ScriptMessageDictIterator& a,
                const ScriptMessageDictIterator& b) {
  if (a.data_ != b.data_) {
    return false;
  }
  const bool a_at_end = a.index_ >= [a.keys_ count];
  const bool b_at_end = b.index_ >= [b.keys_ count];
  if (a_at_end || b_at_end) {
    return a_at_end == b_at_end;
  }
  return a.index_ == b.index_;
}

ScriptMessageDictValue::ScriptMessageDictValue(ScriptMessageDictValue&&) =
    default;
ScriptMessageDictValue& ScriptMessageDictValue::operator=(
    ScriptMessageDictValue&&) = default;

ScriptMessageDictValue::ScriptMessageDictValue(NSDictionary* value)
    : data_(FilterStringKeys(value)) {}

ScriptMessageDictValue::~ScriptMessageDictValue() = default;

ScriptMessageDictValue ScriptMessageDictValue::Clone() const {
  return ScriptMessageDictValue([data_ copy]);
}

bool ScriptMessageDictValue::empty() const {
  return [data_ count] == 0;
}

size_t ScriptMessageDictValue::size() const {
  return [data_ count];
}

bool ScriptMessageDictValue::contains(std::string_view key) const {
  return [data_ objectForKey:base::SysUTF8ToNSString(key)] != nil;
}

ScriptMessageDictIterator ScriptMessageDictValue::begin() const {
  using PassKey = ScriptMessageDictIterator::PassKey;
  return ScriptMessageDictIterator(PassKey{}, data_, [data_ allKeys], 0);
}

ScriptMessageDictIterator ScriptMessageDictValue::end() const {
  using PassKey = ScriptMessageDictIterator::PassKey;
  return ScriptMessageDictIterator(PassKey{}, data_, nil, 0);
}

std::optional<ScriptMessageValue> ScriptMessageDictValue::Find(
    std::string_view key) {
  id element = [data_ objectForKey:base::SysUTF8ToNSString(key)];
  if (element == nil) {
    return std::nullopt;
  }

  return CreateScriptMessageValue(element);
}

std::optional<bool> ScriptMessageDictValue::FindBool(
    std::string_view key) const {
  id element = GetDictElementAndMatchType(data_, key, CFBooleanGetTypeID());
  if (!element) {
    return std::nullopt;
  }
  return [element boolValue];
}

std::optional<int> ScriptMessageDictValue::FindInt(std::string_view key) const {
  id element = GetDictElementAndMatchType(data_, key, CFNumberGetTypeID());
  if (!element) {
    return std::nullopt;
  }
  return [element intValue];
}

std::optional<double> ScriptMessageDictValue::FindDouble(
    std::string_view key) const {
  id element = GetDictElementAndMatchType(data_, key, CFNumberGetTypeID());
  if (!element) {
    return std::nullopt;
  }
  return [element doubleValue];
}

std::optional<std::string> ScriptMessageDictValue::FindString(
    std::string_view key) const {
  id element = GetDictElementAndMatchType(data_, key, CFStringGetTypeID());
  if (!element) {
    return std::nullopt;
  }
  return base::SysNSStringToUTF8(element);
}

std::optional<ScriptMessageDictValue> ScriptMessageDictValue::FindDict(
    std::string_view key) const {
  id element = GetDictElementAndMatchType(data_, key, CFDictionaryGetTypeID());
  if (!element) {
    return std::nullopt;
  }
  return ScriptMessageDictValue((NSDictionary*)element);
}

std::optional<ScriptMessageListValue> ScriptMessageDictValue::FindList(
    std::string_view key) const {
  id element = GetDictElementAndMatchType(data_, key, CFArrayGetTypeID());
  if (!element) {
    return std::nullopt;
  }
  return ScriptMessageListValue((NSArray*)element);
}

}  // namespace web
