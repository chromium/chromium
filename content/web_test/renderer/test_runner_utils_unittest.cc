// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/web_test/renderer/test_runner_utils.h"

#include <string_view>

#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace content {

class TestRunnerTest : public testing::Test {};

TEST_F(TestRunnerTest, ParseWebSettingsString_Basic) {
  auto result = TestRunnerUtils::ParseWebSettingsString("key:value");
  EXPECT_THAT(result, testing::ElementsAre(testing::Pair("key", "value")));
}

TEST_F(TestRunnerTest, ParseWebSettingsString_Multiple) {
  auto result =
      TestRunnerUtils::ParseWebSettingsString("key1:value1,key2:value2");
  EXPECT_THAT(result, testing::ElementsAre(testing::Pair("key1", "value1"),
                                           testing::Pair("key2", "value2")));
}

TEST_F(TestRunnerTest, ParseWebSettingsString_Empty) {
  auto result = TestRunnerUtils::ParseWebSettingsString("");
  EXPECT_THAT(result, testing::ElementsAre());
}

TEST_F(TestRunnerTest, ParseWebSettingsString_BasicWithTrailingComma) {
  auto result = TestRunnerUtils::ParseWebSettingsString("key:value,");
  EXPECT_THAT(result, testing::ElementsAre(testing::Pair("key", "value")));
}

TEST_F(TestRunnerTest, ParseWebSettingsString_InvalidFormat) {
  auto result = TestRunnerUtils::ParseWebSettingsString("key;value");
  EXPECT_THAT(result, testing::ElementsAre());
}

TEST_F(TestRunnerTest, ParseWebSettingsString_TrimmingSpace) {
  auto result = TestRunnerUtils::ParseWebSettingsString(" key: value ");
  EXPECT_THAT(result, testing::ElementsAre(testing::Pair("key", "value")));
}

TEST_F(TestRunnerTest, ParseWebSettingsString_TrimmingLineBreak) {
  auto result =
      TestRunnerUtils::ParseWebSettingsString("key1:value1,\nkey2:value2");
  EXPECT_THAT(result, testing::ElementsAre(testing::Pair("key1", "value1"),
                                           testing::Pair("key2", "value2")));
}

TEST_F(TestRunnerTest, RedirectWPTResourceScript_Redirected) {
  constexpr struct {
    std::string_view input;
    std::string_view expected;
  } kCases[] = {
      // Scripts canonically in `external/wpt/resources/`.
      {"file:///src/third_party/blink/web_tests/resources/testharness.js",
       "file:///src/third_party/blink/web_tests/external/wpt/resources/"
       "testharness.js"},
      {"file:///src/third_party/blink/web_tests/resources/check-layout-th.js",
       "file:///src/third_party/blink/web_tests/external/wpt/resources/"
       "check-layout-th.js"},
      // Scripts canonically in `wpt_tools/`.
      {"file:///src/third_party/blink/web_tests/resources/testdriver.js",
       "file:///src/third_party/wpt_tools/src/resources/testdriver.js"},
      {"file:///src/third_party/blink/web_tests/resources/"
       "testdriver-actions.js",
       "file:///src/third_party/wpt_tools/src/resources/testdriver-actions.js"},
      // A relative `<script src>` from a test resolves to a canonicalized URL.
      {"file:///src/third_party/blink/web_tests/fast/dom/../../resources/"
       "testharness.js",
       "file:///src/third_party/blink/web_tests/external/wpt/resources/"
       "testharness.js"},
  };
  for (const auto& [input, expected] : kCases) {
    EXPECT_EQ(TestRunnerUtils::RedirectWPTResourceScript(GURL(input)),
              GURL(expected))
        << input;
  }
}

TEST_F(TestRunnerTest, RedirectWPTResourceScript_Unchanged) {
  for (std::string_view url : {
           // Chromium-specific scripts have no canonical copy elsewhere.
           "file:///src/third_party/blink/web_tests/resources/"
           "testharnessreport.js",
           "file:///src/third_party/blink/web_tests/resources/"
           "testdriver-vendor.js",
           // Already canonical.
           "file:///src/third_party/blink/web_tests/external/wpt/resources/"
           "testharness.js",
           // Not under `web_tests/resources/`.
           "file:///src/third_party/blink/web_tests/fast/resources/"
           "testharness.js",
           // Served over HTTP, which Apache aliases instead.
           "http://127.0.0.1:8000/resources/testharness.js",
       }) {
    EXPECT_EQ(TestRunnerUtils::RedirectWPTResourceScript(GURL(url)), GURL(url))
        << url;
  }
}

}  // namespace content
