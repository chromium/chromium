// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/viz/test/mock_helper.h"

#include <string>

#include "testing/gtest/include/gtest/gtest-spi.h"

namespace {
class TestingMock {
 public:
  MOCK_METHOD0(Test, void(void));
};

TEST(ExpectMockFailureTest, FailsWhenNoMock) {
  EXPECT_NONFATAL_FAILURE({ EXPECT_MOCK_FAILURE({ ; }); }, "");
}

TEST(ExpectMockFailureTest, FailsWhenMockSucceeds) {
  EXPECT_NONFATAL_FAILURE(
      {
        EXPECT_MOCK_FAILURE({
          ::testing::NiceMock<TestingMock> t1;
          EXPECT_CALL(t1, Test());

          t1.Test();
        });
      },
      "");
}

TEST(ExpectMockFailureTest, PassesWhenMockFailsForMissing) {
  EXPECT_MOCK_FAILURE({
    ::testing::NiceMock<TestingMock> t1;
    EXPECT_CALL(t1, Test());
  });
}

TEST(ExpectMockFailureTest, PassesWhenMockFailsForUnexpected) {
  EXPECT_MOCK_FAILURE({
    ::testing::StrictMock<TestingMock> t1;
    t1.Test();
  });
}

TEST(ExpectMockFailureTest, SuppressesStackTrace) {
  static bool suppressed_inside = false;
  static bool stack_empty_inside = false;
  suppressed_inside = false;
  stack_empty_inside = false;

  EXPECT_MOCK_FAILURE({
    suppressed_inside =
        ::testing::internal::IsGTestStackTraceSuppressedForCurrentThread();
    stack_empty_inside =
        ::testing::internal::GetCurrentOsStackTraceExceptTop(0).empty();
    ::testing::StrictMock<TestingMock> t1;
    t1.Test();
  });

  EXPECT_TRUE(suppressed_inside);
  EXPECT_TRUE(stack_empty_inside);
  EXPECT_FALSE(
      ::testing::internal::IsGTestStackTraceSuppressedForCurrentThread());
}

TEST(ExpectMockFailureTest, UnmatchedFailureStillCapturesStackTrace) {
  if (::testing::internal::GetCurrentOsStackTraceExceptTop(0).empty()) {
    GTEST_SKIP() << "Stack trace capture is unavailable in this build.";
  }

  ::testing::TestPartResultArray outer_failures;
  {
    ::testing::ScopedFakeTestPartResultReporter outer_reporter(
        ::testing::ScopedFakeTestPartResultReporter::
            INTERCEPT_ONLY_CURRENT_THREAD,
        &outer_failures);
    EXPECT_MOCK_FAILURE({ ; });
  }

  ASSERT_EQ(outer_failures.size(), 1);
  EXPECT_NE(std::string(outer_failures.GetTestPartResult(0).message())
                .find("Stack trace:"),
            std::string::npos);
}

}  // namespace
