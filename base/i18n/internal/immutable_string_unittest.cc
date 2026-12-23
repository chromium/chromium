// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/i18n/internal/immutable_string.h"

#include <string_view>
#include <utility>

#include "testing/gtest/include/gtest/gtest.h"

namespace base::i18n_internal {

TEST(ImmutableStringTest, EmptyStringConstructor) {
  constexpr ImmutableString str;
  EXPECT_EQ(str.AsString(), "");
}

TEST(ImmutableStringTest, DefaultConstructor) {
  ImmutableString str;
  EXPECT_EQ(str.AsString(), "");
}

TEST(ImmutableStringTest, ConstevalConstructorEmpty) {
  constexpr ImmutableString str = ImmutableString({""});
  EXPECT_EQ(str.AsString(), "");
}

TEST(ImmutableStringTest, ConstexprConstructor) {
  constexpr ImmutableString str = ImmutableString({"ab", "-", "cd"});
  EXPECT_EQ(str.AsString(), "ab-cd");
}

TEST(ImmutableStringTest, ConstevalConstructorSmall) {
  constexpr ImmutableString str = ImmutableString({"hello"});
  EXPECT_EQ(str.AsString(), "hello");
}

TEST(ImmutableStringTest, ConstevalConstructorWithOtherConstant) {
  constexpr std::string_view kStr = "hello";
  constexpr ImmutableString str = ImmutableString({kStr});
  EXPECT_EQ(str.AsString(), "hello");
}

TEST(ImmutableStringTest, ConstevalConstructorMaxSmallSize) {
  ImmutableString str({"123456789012"});
  EXPECT_EQ(str.AsString(), "123456789012");
}

TEST(ImmutableStringTest, JoinPartsSmall) {
  std::string_view parts[] = {"hello", " ", "world"};
  ImmutableString str(parts);
  EXPECT_EQ(str.AsString(), "hello world");
}

TEST(ImmutableStringTest, JoinPartsLarge) {
  std::string_view parts[] = {"this",        " is ",    "a ",    "much ",
                              "longer ",     "string ", "that ", "will ",
                              "definitely ", "exceed ", "the ",  "small ",
                              "stack ",      "buffer ", "limit"};
  ImmutableString str(parts);
  EXPECT_EQ(str.AsString(),
            "this is a much longer string that will definitely exceed the "
            "small stack buffer limit");
}

TEST(ImmutableStringTest, CopyAndMove) {
  constexpr ImmutableString str1 = ImmutableString({"test"});
  ImmutableString str2(str1);
  EXPECT_EQ(str2.AsString(), "test");

  ImmutableString str3 = std::move(str1);
  EXPECT_EQ(str3.AsString(), "test");
}

TEST(ImmutableStringTest, LargeStringAtCompileTimeConstexprVariable) {
  constexpr ImmutableString str = ImmutableString(
      ImmutableString::ForceConstevalConstructor{},
      "this is a very long string that exceeds the stack limit");
  EXPECT_EQ(str.AsString(),
            "this is a very long string that exceeds the stack limit");
}

TEST(ImmutableStringTest, LargeStringAtCompileTimeStaticAssert) {
  static_assert([] {
    constexpr ImmutableString str =
        ImmutableString(ImmutableString::ForceConstevalConstructor{},
                        "123456789123456789123456789");
    return str.AsString() == "123456789123456789123456789";
  }() == true);
}

TEST(ImmutableStringTest, LargeStringAtCompileTimeCopy) {
  auto get_str = [] {
    constexpr ImmutableString str =
        ImmutableString(ImmutableString::ForceConstevalConstructor{},
                        "123456789123456789123456789");
    return str;
  };

  const ImmutableString copy_str = get_str();
  EXPECT_EQ(copy_str.AsString(), "123456789123456789123456789");
}

TEST(ImmutableStringTest, CopyOfLargeStringOwnsItsBuffer) {
  std::string_view parts[] = {"a string that is too long ", "for the stack"};
  const ImmutableString str(parts);
  const ImmutableString copy(str);
  EXPECT_EQ(copy.AsString(), "a string that is too long for the stack");
  EXPECT_NE(copy.AsString().data(), str.AsString().data());
}

TEST(ImmutableStringTest, AssignBetweenStorageTypes) {
  std::string_view large_parts[] = {"a string that is too long ",
                                    "for the stack"};
  const ImmutableString strings[] = {
      ImmutableString({"small"}),
      ImmutableString(large_parts),
      ImmutableString(ImmutableString::ForceConstevalConstructor{},
                      "a long compile-time string literal"),
  };
  for (const ImmutableString& from : strings) {
    for (const ImmutableString& to : strings) {
      ImmutableString copy_assigned = to;
      copy_assigned = from;
      EXPECT_EQ(copy_assigned.AsString(), from.AsString());

      ImmutableString move_assigned = to;
      ImmutableString moved = from;
      move_assigned = std::move(moved);
      EXPECT_EQ(move_assigned.AsString(), from.AsString());
    }
  }
}

TEST(ImmutableStringTest, SelfAssignment) {
  std::string_view parts[] = {"a string that is too long ", "for the stack"};
  ImmutableString str(parts);
  ImmutableString& alias = str;
  str = alias;
  EXPECT_EQ(str.AsString(), "a string that is too long for the stack");
  str = std::move(alias);
  EXPECT_EQ(str.AsString(), "a string that is too long for the stack");
}

TEST(ImmutableStringTest, AssignBetweenStorageTypesAtCompileTime) {
  static_assert([] {
    ImmutableString str({"small"});
    str = ImmutableString(ImmutableString::ForceConstevalConstructor{},
                          "a long compile-time string literal");
    if (str.AsString() != "a long compile-time string literal") {
      return false;
    }
    ImmutableString copy(str);
    str = ImmutableString({"small"});
    return str.AsString() == "small" &&
           copy.AsString() == "a long compile-time string literal";
  }());
}

}  // namespace base::i18n_internal
