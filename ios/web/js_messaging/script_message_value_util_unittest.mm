// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/web/js_messaging/script_message_value_util.h"

#import <Foundation/Foundation.h>

#import <memory>
#import <optional>

#import "base/debug/dump_without_crashing.h"
#import "base/values.h"
#import "ios/web/public/js_messaging/script_message_dict_value.h"
#import "ios/web/public/js_messaging/script_message_value.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace web {

namespace {

// Number of times `DumpWithoutCrashing` was called during a test.
int g_dump_without_crashing_count = 0;

void CountDumpWithoutCrashing() {
  ++g_dump_without_crashing_count;
}

}  // namespace

class ScriptMessageValueUtilTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    g_dump_without_crashing_count = 0;
    base::debug::ResetDumpWithoutCrashingThrottlingForTesting();
    base::debug::SetDumpWithoutCrashingFunction(&CountDumpWithoutCrashing);
  }

  void TearDown() override {
    base::debug::SetDumpWithoutCrashingFunction(nullptr);
    PlatformTest::TearDown();
  }
};

// Tests whether the CreateScriptMessageValue function can create a
// ScriptMessageValue object from a NSString.
TEST_F(ScriptMessageValueUtilTest, ConvertNSStringToScriptMessageValue) {
  NSString* string_element = @"test_string";

  ScriptMessageValue value = CreateScriptMessageValue(string_element);

  ASSERT_EQ(base::Value::Type::STRING, value.type());
  EXPECT_EQ("test_string", value.GetValue().GetString());
}

// Tests whether the CreateScriptMessageValue function can create a
// ScriptMessageValue object from an integer.
TEST_F(ScriptMessageValueUtilTest, ConvertIntegerToScriptMessageValue) {
  NSNumber* integer_element = @(3);

  ScriptMessageValue value = CreateScriptMessageValue(integer_element);

  ASSERT_EQ(base::Value::Type::INTEGER, value.type());
  EXPECT_EQ(3, value.GetValue().GetInt());
}

// Tests whether the CreateScriptMessageValue function can create a
// ScriptMessageValue object from a double.
TEST_F(ScriptMessageValueUtilTest, ConvertDoubleToScriptMessageValue) {
  NSNumber* double_element = @3.14;

  ScriptMessageValue value = CreateScriptMessageValue(double_element);

  ASSERT_EQ(base::Value::Type::DOUBLE, value.type());
  EXPECT_EQ(3.14, value.GetValue().GetDouble());
}

// Tests whether the CreateScriptMessageValue function can create a
// ScriptMessageValue object from a Boolean.
TEST_F(ScriptMessageValueUtilTest, ConvertBooleanToScriptMessageValue) {
  NSNumber* bool_element = @YES;

  ScriptMessageValue value = CreateScriptMessageValue(bool_element);

  ASSERT_EQ(base::Value::Type::BOOLEAN, value.type());
  EXPECT_TRUE(value.GetValue().GetBool());
}

// Tests whether the CreateScriptMessageValue function can create a
// ScriptMessageValue object from a NSDictionary.
TEST_F(ScriptMessageValueUtilTest, ConvertNSDictionaryToScriptMessageValue) {
  NSDictionary* dict_element = @{@"key" : @"value"};

  ScriptMessageValue value = CreateScriptMessageValue(dict_element);

  ASSERT_EQ(base::Value::Type::DICT, value.type());
  EXPECT_EQ(value.GetDict().size(), 1u);
}

// Tests whether the CreateScriptMessageValue function can create a
// ScriptMessageValue object from a NSArray.
TEST_F(ScriptMessageValueUtilTest, ConvertNSArrayToScriptMessageValue) {
  NSArray* array_element = @[ @"item1", @"item2" ];

  ScriptMessageValue value = CreateScriptMessageValue(array_element);

  ASSERT_EQ(base::Value::Type::LIST, value.type());
  EXPECT_EQ(value.GetList().size(), 2u);
}

// Tests that `CreateScriptMessageValue()` creates a `NONE` `ScriptMessageValue`
// from `NSNull`.
TEST_F(ScriptMessageValueUtilTest, ConvertNSNullToScriptMessageValue) {
  ScriptMessageValue value = CreateScriptMessageValue([NSNull null]);

  EXPECT_EQ(base::Value::Type::NONE, value.type());
}

// Tests that `CreateScriptMessageValue()` converts unsupported types such as
// `NSDate`, which WebKit produces for a JavaScript `Date`, to a NONE value and
// reports them instead of crashing.
TEST_F(ScriptMessageValueUtilTest, ConvertNSDateToScriptMessageValue) {
  ScriptMessageValue value = CreateScriptMessageValue([NSDate date]);

  EXPECT_EQ(base::Value::Type::NONE, value.type());
  EXPECT_EQ(1, g_dump_without_crashing_count);
}

// Tests that an `NSDate` entry nested in an `NSDictionary` is converted to a
// NONE value and reported when the key is looked up.
TEST_F(ScriptMessageValueUtilTest, ConvertNestedNSDateInNSDictionary) {
  ScriptMessageDictValue dict(@{@"key" : [NSDate date]});

  std::optional<ScriptMessageValue> entry = dict.Find("key");
  ASSERT_TRUE(entry.has_value());
  EXPECT_EQ(base::Value::Type::NONE, entry->type());
  EXPECT_EQ(1, g_dump_without_crashing_count);
}

}  // namespace web
