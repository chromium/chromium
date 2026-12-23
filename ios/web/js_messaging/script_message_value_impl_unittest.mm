// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <optional>
#import <string>
#import <string_view>

#import "base/values.h"
#import "ios/web/public/js_messaging/script_message_list_value.h"
#import "ios/web/public/js_messaging/script_message_value.h"
#import "testing/platform_test.h"

namespace web {

using ScriptMessageValueTest = PlatformTest;

// Tests that the default constructor initializes to a NONE type.
TEST_F(ScriptMessageValueTest, DefaultConstructor) {
  ScriptMessageValue message_value;
  ASSERT_EQ(base::Value::Type::NONE, message_value.type());
  EXPECT_EQ(base::Value(), message_value.GetValue());
}

// Tests initialization with a boolean value.
TEST_F(ScriptMessageValueTest, BoolConstructor) {
  ScriptMessageValue message_value_true(true);
  EXPECT_TRUE(message_value_true.GetValue().GetBool());

  ScriptMessageValue message_value_false(false);
  EXPECT_FALSE(message_value_false.GetValue().GetBool());
}

// Tests initialization with a string.
TEST_F(ScriptMessageValueTest, StringConstructor) {
  std::string string_val = "hello";
  ScriptMessageValue message_value(std::move(string_val));
  ASSERT_EQ(base::Value::Type::STRING, message_value.type());
  EXPECT_EQ("hello", message_value.GetValue().GetString());
}

// Tests initialization with a double value.
TEST_F(ScriptMessageValueTest, DoubleConstructor) {
  double double_val = 3.14;
  ScriptMessageValue message_value(double_val);
  ASSERT_EQ(base::Value::Type::DOUBLE, message_value.type());
  EXPECT_EQ(3.14, message_value.GetValue().GetDouble());
}

// Tests initialization with a NSDictionary
TEST_F(ScriptMessageValueTest, ValueShouldSupportDictConstruction) {
  NSDictionary* ns_dict = @{@"key" : @"value"};
  ScriptMessageValue message_value(ns_dict);
  ASSERT_EQ(base::Value::Type::DICT, message_value.type());
}

// Tests that `GetIfDict` returns a pointer to the dictionary when the value is
// a dictionary, and `nullptr` otherwise.
TEST_F(ScriptMessageValueTest, GetIfDict) {
  NSDictionary* ns_dict = @{@"key" : @"value"};
  ScriptMessageValue dict_value(ns_dict);
  const ScriptMessageDictValue* dict = dict_value.GetIfDict();
  ASSERT_NE(nullptr, dict);
  EXPECT_EQ("value", dict->FindString("key"));

  ScriptMessageValue none_value;
  EXPECT_EQ(nullptr, none_value.GetIfDict());

  ScriptMessageValue bool_value(true);
  EXPECT_EQ(nullptr, bool_value.GetIfDict());

  NSArray* ns_array = @[ @"key", @"value" ];
  ScriptMessageValue list_value(ns_array);
  EXPECT_EQ(nullptr, list_value.GetIfDict());
}

// Tests that `GetIfList()` returns a pointer to the list when the value is a
// list, and `nullptr` otherwise.
TEST_F(ScriptMessageValueTest, GetIfList) {
  const ScriptMessageValue list_value(@[ @"key", @"value" ]);
  const ScriptMessageListValue* list = list_value.GetIfList();
  ASSERT_NE(nullptr, list);
  ASSERT_EQ(2u, list->size());
  std::optional<ScriptMessageValue> front = list->front();
  ASSERT_TRUE(front.has_value());
  EXPECT_EQ("key", front->GetIfStr());
  std::optional<ScriptMessageValue> back = list->back();
  ASSERT_TRUE(back.has_value());
  EXPECT_EQ("value", back->GetIfStr());

  const ScriptMessageValue empty_list_value(@[]);
  const ScriptMessageListValue* empty_list = empty_list_value.GetIfList();
  ASSERT_NE(nullptr, empty_list);
  EXPECT_TRUE(empty_list->empty());

  const ScriptMessageValue none_value;
  EXPECT_EQ(nullptr, none_value.GetIfList());

  const ScriptMessageValue bool_value(true);
  EXPECT_EQ(nullptr, bool_value.GetIfList());

  const ScriptMessageValue int_value(42);
  EXPECT_EQ(nullptr, int_value.GetIfList());

  const ScriptMessageValue double_value(3.14);
  EXPECT_EQ(nullptr, double_value.GetIfList());

  const ScriptMessageValue string_value(std::string("value"));
  EXPECT_EQ(nullptr, string_value.GetIfList());

  const ScriptMessageValue dict_value(@{@"key" : @"value"});
  EXPECT_EQ(nullptr, dict_value.GetIfList());
}

// Tests that `GetIfStr()` returns a view of the stored string for all string
// constructors, including empty and non-ASCII UTF-16 strings.
TEST_F(ScriptMessageValueTest, GetIfStrReturnsViewForStringValues) {
  const ScriptMessageValue string_value(std::string("string_value"));
  EXPECT_EQ("string_value", string_value.GetIfStr());

  const ScriptMessageValue empty_string_value(std::string(""));
  EXPECT_EQ("", empty_string_value.GetIfStr());

  const ScriptMessageValue string_view_value(
      std::string_view("string_view_value"));
  EXPECT_EQ("string_view_value", string_view_value.GetIfStr());

  const ScriptMessageValue u16_string_view_value(
      std::u16string_view(u"utf16_h\u00e9llo"));
  EXPECT_EQ("utf16_h\xC3\xA9llo", u16_string_view_value.GetIfStr());
}

// Tests that `GetIfStr()` returns `std::nullopt` for all non-string value
// types.
TEST_F(ScriptMessageValueTest, GetIfStrReturnsNulloptForNonStringValues) {
  const ScriptMessageValue none_value;
  EXPECT_EQ(std::nullopt, none_value.GetIfStr());

  const ScriptMessageValue bool_value(true);
  EXPECT_EQ(std::nullopt, bool_value.GetIfStr());

  const ScriptMessageValue int_value(42);
  EXPECT_EQ(std::nullopt, int_value.GetIfStr());

  const ScriptMessageValue double_value(3.14);
  EXPECT_EQ(std::nullopt, double_value.GetIfStr());

  const ScriptMessageValue dict_value(@{@"key" : @"value"});
  EXPECT_EQ(std::nullopt, dict_value.GetIfStr());

  const ScriptMessageValue list_value(@[ @"key", @"value" ]);
  EXPECT_EQ(std::nullopt, list_value.GetIfStr());
}

// Tests initialization with a NSArray
TEST_F(ScriptMessageValueTest, ValueShouldSupportArrayConstruction) {
  NSArray* ns_array = @[ @"key", @"value" ];
  ScriptMessageValue message_value(ns_array);
  ASSERT_EQ(base::Value::Type::LIST, message_value.type());
}

// Tests move construction and move assignment.
TEST_F(ScriptMessageValueTest, MoveOperations) {
  ScriptMessageValue original(true);

  // Move construction
  ScriptMessageValue moved_constructed(std::move(original));
  EXPECT_TRUE(moved_constructed.GetValue().GetBool());

  // Move assignment
  ScriptMessageValue moved_assigned;
  moved_assigned = std::move(moved_constructed);
  EXPECT_TRUE(moved_assigned.GetValue().GetBool());
}

// Tests that `Clone()` copies a NONE value without consuming the original.
TEST_F(ScriptMessageValueTest, CloneNone) {
  const ScriptMessageValue original;
  const ScriptMessageValue cloned = original.Clone();
  EXPECT_EQ(base::Value::Type::NONE, original.type());
  EXPECT_EQ(base::Value::Type::NONE, cloned.type());
  EXPECT_EQ(base::Value(), cloned.GetValue());
}

// Tests that `Clone()` copies a boolean value without consuming the original.
TEST_F(ScriptMessageValueTest, CloneBool) {
  const ScriptMessageValue original(true);
  const ScriptMessageValue cloned = original.Clone();
  ASSERT_EQ(base::Value::Type::BOOLEAN, original.type());
  ASSERT_EQ(base::Value::Type::BOOLEAN, cloned.type());
  EXPECT_TRUE(original.GetValue().GetBool());
  EXPECT_TRUE(cloned.GetValue().GetBool());
}

// Tests that `Clone()` copies an integer value without consuming the original.
TEST_F(ScriptMessageValueTest, CloneInt) {
  const ScriptMessageValue original(42);
  const ScriptMessageValue cloned = original.Clone();
  ASSERT_EQ(base::Value::Type::INTEGER, original.type());
  ASSERT_EQ(base::Value::Type::INTEGER, cloned.type());
  EXPECT_EQ(42, original.GetValue().GetInt());
  EXPECT_EQ(42, cloned.GetValue().GetInt());
}

// Tests that `Clone()` copies a double value without consuming the original.
TEST_F(ScriptMessageValueTest, CloneDouble) {
  const ScriptMessageValue original(3.14);
  const ScriptMessageValue cloned = original.Clone();
  ASSERT_EQ(base::Value::Type::DOUBLE, original.type());
  ASSERT_EQ(base::Value::Type::DOUBLE, cloned.type());
  EXPECT_EQ(3.14, original.GetValue().GetDouble());
  EXPECT_EQ(3.14, cloned.GetValue().GetDouble());
}

// Tests that `Clone()` copies a string value without consuming the original.
TEST_F(ScriptMessageValueTest, CloneString) {
  const ScriptMessageValue original(std::string("hello"));
  const ScriptMessageValue cloned = original.Clone();
  ASSERT_EQ(base::Value::Type::STRING, original.type());
  ASSERT_EQ(base::Value::Type::STRING, cloned.type());
  EXPECT_EQ("hello", original.GetIfStr());
  EXPECT_EQ("hello", cloned.GetIfStr());
}

// Tests that `Clone()` copies a dictionary value and isolates the copy from
// mutations to an underlying mutable dictionary.
TEST_F(ScriptMessageValueTest, CloneDict) {
  NSMutableDictionary* mutable_dict =
      [NSMutableDictionary dictionaryWithDictionary:@{@"key" : @"value"}];
  const ScriptMessageValue original(mutable_dict);
  const ScriptMessageValue cloned = original.Clone();
  mutable_dict[@"key"] = @"mutated";

  ASSERT_EQ(base::Value::Type::DICT, cloned.type());
  EXPECT_EQ("value", cloned.GetDict().FindString("key"));
}

// Tests that `Clone()` copies a list value and isolates the copy from mutations
// to an underlying mutable array.
TEST_F(ScriptMessageValueTest, CloneList) {
  NSMutableArray* mutable_array =
      [NSMutableArray arrayWithArray:@[ @"first", @"second" ]];
  const ScriptMessageValue original(mutable_array);
  const ScriptMessageValue cloned = original.Clone();
  mutable_array[0] = @"mutated";
  [mutable_array addObject:@"third"];

  ASSERT_EQ(base::Value::Type::LIST, cloned.type());
  EXPECT_EQ(2u, cloned.GetList().size());
  std::optional<ScriptMessageValue> front = cloned.GetList().front();
  ASSERT_TRUE(front.has_value());
  EXPECT_EQ("first", front->GetIfStr());
}

}  // namespace web
