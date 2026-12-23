// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <Foundation/Foundation.h>

#import <iterator>
#import <map>
#import <set>
#import <string>
#import <type_traits>

#import "base/strings/sys_string_conversions.h"
#import "base/values.h"
#import "ios/web/public/js_messaging/script_message_dict_value.h"
#import "ios/web/public/js_messaging/script_message_list_value.h"
#import "ios/web/public/js_messaging/script_message_value.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

namespace {
// Creates a populated dict for use in tests.
NSDictionary* test_dict() {
  return @{
    @"boolKey" : @YES,
    @"intKey" : @42,
    @"doubleKey" : @3.14,
    @"stringKey" : @"hello",
  };
}
}  // namespace

namespace web {

using ScriptMessageDictValueTest = PlatformTest;

// Tests whether the `empty()` function returns true when invoked on a
// dictionary with no elements.
TEST_F(ScriptMessageDictValueTest, EmptyFunctionIsTrueWhenDictIsEmpty) {
  NSDictionary* empty_ns_dict = @{};
  ScriptMessageDictValue empty_dict(empty_ns_dict);
  EXPECT_TRUE(empty_dict.empty());
}

// Tests whether the `size()` function returns zero when invoked on an empty
// dictionary.
TEST_F(ScriptMessageDictValueTest, DictSizeIsZeroWhenDictIsEmpty) {
  NSDictionary* empty_ns_dict = @{};
  ScriptMessageDictValue empty_dict(empty_ns_dict);
  EXPECT_EQ(0u, empty_dict.size());
}

// Tests whether the `empty()` function returns false when a dictionary does
// contain elements.
TEST_F(ScriptMessageDictValueTest, EmptyFunctionIsFalseWhenDictIsNonempty) {
  ScriptMessageDictValue dict(test_dict());
  EXPECT_FALSE(dict.empty());
}

// Tests whether the `size()` function returns the correct number of elements
// in the dictionary.
TEST_F(ScriptMessageDictValueTest, DictSizeIsNonzeroWhenDictIsNonempty) {
  ScriptMessageDictValue dict(test_dict());
  EXPECT_EQ(4u, dict.size());
}

// Tests whether the `contains()` function returns true when given a key that
// does exist within the dictionary.
TEST_F(ScriptMessageDictValueTest, ContainsReturnsTrueWhenAPresentKeyIsGiven) {
  ScriptMessageDictValue dict(test_dict());
  EXPECT_TRUE(dict.contains("boolKey"));
}

// Tests whether the `contains()` function returns false if given a key that
// does not exist within the dictionary.
TEST_F(ScriptMessageDictValueTest,
       ContainsReturnsFalseWhenANonExistentKeyIsGiven) {
  ScriptMessageDictValue dict(test_dict());
  EXPECT_FALSE(dict.contains("nonExistentKey"));
}

// Tests that the `Find*()` family of functions returns the correct value.
TEST_F(ScriptMessageDictValueTest, FindFunctionsSuccessfullyReturnValue) {
  ScriptMessageDictValue dict(test_dict());
  EXPECT_EQ(true, dict.FindBool("boolKey").value_or(false));
  EXPECT_EQ(42, dict.FindInt("intKey").value_or(0));
  EXPECT_EQ(3.14, dict.FindDouble("doubleKey").value_or(0.0));
  // Double getter should work for int as well
  EXPECT_EQ(42.0, dict.FindDouble("intKey").value_or(0.0));
  EXPECT_EQ("hello", dict.FindString("stringKey").value_or(""));
}

// Tests whether the `Find*()` family of functions returns `std::nullopt` when
// given a key that does not exist in the dictionary.
TEST_F(ScriptMessageDictValueTest,
       FindFunctionsReturnEmptyOptionalForNonexistentKeys) {
  ScriptMessageDictValue dict(test_dict());
  EXPECT_FALSE(dict.FindBool("missing").has_value());
  EXPECT_FALSE(dict.FindInt("missing").has_value());
  EXPECT_FALSE(dict.FindDouble("missing").has_value());
  EXPECT_FALSE(dict.FindString("missing").has_value());
}

// Tests extraction of nested collections (Dict).
TEST_F(ScriptMessageDictValueTest, DictShouldSupportNestedDicts) {
  NSDictionary* ns_dict = @{
    @"dictKey" : @{@"innerKey" : @"innerVal"},
    @"stringKey" : @"notACollection",
  };
  ScriptMessageDictValue dict(ns_dict);

  std::optional<ScriptMessageDictValue> inner_dict = dict.FindDict("dictKey");
  ASSERT_TRUE(inner_dict);
  EXPECT_EQ("innerVal", inner_dict->FindString("innerKey").value_or(""));
}

// Tests that a dictionary containing a list can be iterated through.
TEST_F(ScriptMessageDictValueTest, DictShouldSupportNestedLists) {
  NSDictionary* ns_dict = @{
    @"listKey" : @[ @0.0, @1.0 ],
  };
  ScriptMessageDictValue dict(ns_dict);

  std::optional<ScriptMessageListValue> inner_list = dict.FindList("listKey");
  ASSERT_TRUE(inner_list);
  size_t index = 0;
  for (const ScriptMessageValue value : *inner_list) {
    EXPECT_EQ(base::Value::Type::DOUBLE, value.type());
    EXPECT_NSEQ(@(value.GetValue().GetDouble()), ns_dict[@"listKey"][index]);
    index++;
  }
}

// Tests generic base::Value conversion via Find().
TEST_F(ScriptMessageDictValueTest, GenericFindShouldReturnBaseValue) {
  NSDictionary* ns_dict = @{
    @"stringKey" : @"hello",
  };
  ScriptMessageDictValue dict(ns_dict);

  const std::optional<std::string> val = dict.FindString("stringKey");
  ASSERT_TRUE(val);
  EXPECT_EQ("hello", val.value());
}

// Tests move operations.
TEST_F(ScriptMessageDictValueTest, DictShouldSupportMoveOperations) {
  NSDictionary* ns_dict = @{@"key" : @"value"};
  ScriptMessageDictValue original(ns_dict);

  // Move construction
  ScriptMessageDictValue moved_constructed(std::move(original));
  EXPECT_EQ("value", moved_constructed.FindString("key").value_or(""));

  // Move assignment
  ScriptMessageDictValue moved_assigned(nullptr);
  moved_assigned = std::move(moved_constructed);
  EXPECT_EQ("value", moved_assigned.FindString("key").value_or(""));
}

// Tests that `begin()` equals `end()` for an empty dictionary.
TEST_F(ScriptMessageDictValueTest, EmptyDictBeginEqualsEnd) {
  static_assert(std::forward_iterator<ScriptMessageDictIterator>);
  static_assert(
      std::is_same_v<
          std::iterator_traits<ScriptMessageDictIterator>::iterator_category,
          std::input_iterator_tag>);
  static_assert(
      std::is_nothrow_move_constructible_v<ScriptMessageDictIterator>);
  static_assert(std::is_nothrow_move_assignable_v<ScriptMessageDictIterator>);

  ScriptMessageDictValue empty_dict(@{});
  EXPECT_EQ(empty_dict.begin(), empty_dict.end());

  size_t count = 0;
  for (const auto& [key, value] : empty_dict) {
    ++count;
  }
  EXPECT_EQ(0u, count);
}

// Tests that forward iteration traverses all distinct keys and supports
// multi-pass iterator copies.
TEST_F(ScriptMessageDictValueTest, DictSupportsForwardIterators) {
  ScriptMessageDictValue dict(test_dict());
  ASSERT_FALSE(dict.empty());

  auto first = dict.begin();
  auto copy = first;
  EXPECT_EQ(first, copy);
  ++first;
  EXPECT_NE(first, copy);
  EXPECT_EQ((*copy).first, (*dict.begin()).first);

  auto previous = copy++;
  EXPECT_EQ(previous, dict.begin());
  EXPECT_EQ(copy, first);

  std::set<std::string> seen_keys;
  for (auto iter = dict.begin(); iter != dict.end(); ++iter) {
    const auto [key, value] = *iter;
    EXPECT_TRUE(dict.contains(key));
    EXPECT_TRUE(seen_keys.insert(key).second);
  }
  EXPECT_EQ(dict.size(), seen_keys.size());
  EXPECT_EQ(dict.size(),
            static_cast<size_t>(std::distance(dict.begin(), dict.end())));
}

// Tests that range-based `for` iteration traverses a
// `const ScriptMessageDictValue&`, including `NSNull` entries.
TEST_F(ScriptMessageDictValueTest, DictSupportsRangeBasedLoopSyntax) {
  static constexpr char kFirstKey[] = "firstKey";
  static constexpr char kFirstVal[] = "firstVal";
  static constexpr char kSecondKey[] = "secondKey";
  static constexpr char kSecondVal[] = "secondVal";
  static constexpr char kNullKey[] = "nullKey";

  NSDictionary* ns_dict = @{
    base::SysUTF8ToNSString(kFirstKey) : base::SysUTF8ToNSString(kFirstVal),
    base::SysUTF8ToNSString(kSecondKey) : base::SysUTF8ToNSString(kSecondVal),
    base::SysUTF8ToNSString(kNullKey) : [NSNull null],
  };
  const ScriptMessageDictValue dict(ns_dict);

  std::map<std::string, base::Value::Type> seen_types;
  std::map<std::string, std::string> seen_strings;
  for (const auto& [key, value] : dict) {
    seen_types[key] = value.type();
    if (value.type() == base::Value::Type::STRING) {
      seen_strings[key] = value.GetValue().GetString();
    }
  }

  ASSERT_EQ(3u, seen_types.size());
  EXPECT_EQ(base::Value::Type::STRING, seen_types[kFirstKey]);
  EXPECT_EQ(base::Value::Type::STRING, seen_types[kSecondKey]);
  EXPECT_EQ(base::Value::Type::NONE, seen_types[kNullKey]);
  EXPECT_EQ(kFirstVal, seen_strings[kFirstKey]);
  EXPECT_EQ(kSecondVal, seen_strings[kSecondKey]);
}

// Tests that non-`NSString` keys in an `NSDictionary` are dropped on
// construction so `empty()`, `size()`, and iteration agree.
TEST_F(ScriptMessageDictValueTest, DictIterationSkipsNonStringKeys) {
  static constexpr char kValidKey[] = "validKey";
  static constexpr char kValidVal[] = "validVal";
  static constexpr char kIgnoredVal[] = "ignoredNumberKey";

  NSDictionary* ns_dict = @{
    @1 : base::SysUTF8ToNSString(kIgnoredVal),
    base::SysUTF8ToNSString(kValidKey) : base::SysUTF8ToNSString(kValidVal),
  };
  const ScriptMessageDictValue dict(ns_dict);

  EXPECT_FALSE(dict.empty());
  EXPECT_EQ(1u, dict.size());
  EXPECT_EQ(1, std::distance(dict.begin(), dict.end()));

  std::map<std::string, std::string> seen_entries;
  for (const auto& [key, value] : dict) {
    ASSERT_EQ(base::Value::Type::STRING, value.type());
    seen_entries[key] = value.GetValue().GetString();
  }

  ASSERT_EQ(1u, seen_entries.size());
  EXPECT_EQ(kValidVal, seen_entries[kValidKey]);
}

// Tests that a dictionary containing only non-`NSString` keys is treated as
// empty and has `begin() == end()`.
TEST_F(ScriptMessageDictValueTest, DictIterationNoStringKeys) {
  const ScriptMessageDictValue dict(@{@1 : @"1", @2 : @"2"});

  EXPECT_TRUE(dict.empty());
  EXPECT_EQ(0u, dict.size());
  EXPECT_EQ(dict.begin(), dict.end());
}

// Tests that `Clone()` returns an empty dictionary when invoked on an empty
// dictionary.
TEST_F(ScriptMessageDictValueTest, CloneEmptyDict) {
  const ScriptMessageDictValue empty_dict(@{});
  const ScriptMessageDictValue cloned_empty = empty_dict.Clone();
  EXPECT_TRUE(cloned_empty.empty());
  EXPECT_EQ(0u, cloned_empty.size());
}

// Tests that `Clone()` copies dictionary contents without consuming the
// original.
TEST_F(ScriptMessageDictValueTest, ClonePopulatedDict) {
  const ScriptMessageDictValue dict(@{
    @"string" : @"value",
    @"int" : @42,
    @"bool" : @YES,
    @"nested" : @{@"inner" : @"nested_value"},
  });
  const ScriptMessageDictValue cloned = dict.Clone();

  EXPECT_EQ(4u, dict.size());
  EXPECT_EQ(4u, cloned.size());
  EXPECT_EQ("value", cloned.FindString("string"));
  EXPECT_EQ(42, cloned.FindInt("int"));
  EXPECT_EQ(true, cloned.FindBool("bool"));
  std::optional<ScriptMessageDictValue> nested = cloned.FindDict("nested");
  ASSERT_TRUE(nested.has_value());
  EXPECT_EQ("nested_value", nested->FindString("inner"));
}

// Tests that `Clone()` isolates the copy from mutations to an underlying
// mutable dictionary.
TEST_F(ScriptMessageDictValueTest, CloneIsolatesFromMutableSource) {
  NSMutableDictionary* mutable_dict =
      [NSMutableDictionary dictionaryWithDictionary:@{@"key" : @"original"}];
  const ScriptMessageDictValue from_mutable(mutable_dict);
  const ScriptMessageDictValue cloned = from_mutable.Clone();

  mutable_dict[@"key"] = @"mutated";
  mutable_dict[@"added"] = @"extra";

  EXPECT_EQ(1u, cloned.size());
  EXPECT_EQ("original", cloned.FindString("key"));
  EXPECT_FALSE(cloned.contains("added"));
}

}  // namespace web
