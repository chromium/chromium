// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/sessions/content/content_serialized_navigation_driver.h"

#include "base/auto_reset.h"
#include "components/sessions/core/serialized_navigation_driver.h"
#include "components/sessions/core/serialized_navigation_entry.h"
#include "components/sessions/core/serialized_navigation_entry_test_helper.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace sessions {

namespace {

class TestContentSerializedNavigationDriver
    : public ContentSerializedNavigationDriver {
 public:
  TestContentSerializedNavigationDriver() = default;
  ~TestContentSerializedNavigationDriver() override = default;
};

}  // namespace

// Tests that PageState data is properly sanitized when post data is present.
TEST(ContentSerializedNavigationDriverTest, PickleSanitizationWithPostData) {
  ContentSerializedNavigationDriver* driver =
      ContentSerializedNavigationDriver::GetInstance();
  SerializedNavigationEntry navigation =
      SerializedNavigationEntryTestHelper::CreateNavigationForTest();
  ASSERT_TRUE(navigation.has_post_data());

  // When post data is present, the page state should be sanitized.
  std::string sanitized_page_state =
      driver->GetSanitizedPageStateForPickle(&navigation);
  EXPECT_EQ(std::string(), sanitized_page_state);
}

// Tests that PageState data is left unsanitized when post data is absent.
TEST(ContentSerializedNavigationDriverTest, PickleSanitizationNoPostData) {
  ContentSerializedNavigationDriver* driver =
      ContentSerializedNavigationDriver::GetInstance();
  SerializedNavigationEntry navigation =
      SerializedNavigationEntryTestHelper::CreateNavigationForTest();
  SerializedNavigationEntryTestHelper::SetHasPostData(false, &navigation);
  ASSERT_FALSE(navigation.has_post_data());

  std::string sanitized_page_state =
      driver->GetSanitizedPageStateForPickle(&navigation);
  EXPECT_EQ(test_data::kEncodedPageState, sanitized_page_state);
}

// Tests that SetInstanceForTesting() can override an already-initialized
// singleton and restores the previous instance when the AutoReset is destroyed.
TEST(ContentSerializedNavigationDriverTest, SetInstanceForTesting) {
  ContentSerializedNavigationDriver* default_driver =
      ContentSerializedNavigationDriver::GetInstance();
  ASSERT_NE(nullptr, default_driver);

  TestContentSerializedNavigationDriver test_driver;
  {
    base::AutoReset<ContentSerializedNavigationDriver*> reset =
        ContentSerializedNavigationDriver::SetInstanceForTesting(&test_driver);
    EXPECT_EQ(&test_driver, ContentSerializedNavigationDriver::GetInstance());
    EXPECT_EQ(&test_driver, SerializedNavigationDriver::Get());
  }

  EXPECT_EQ(default_driver, ContentSerializedNavigationDriver::GetInstance());
  EXPECT_EQ(default_driver, SerializedNavigationDriver::Get());
}

}  // namespace sessions
