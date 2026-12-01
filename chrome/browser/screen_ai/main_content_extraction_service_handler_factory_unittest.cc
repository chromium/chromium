// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/screen_ai/main_content_extraction_service_handler_factory.h"

#include "chrome/browser/screen_ai/main_content_extraction_service_handler.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace screen_ai {

class MainContentExtractionServiceHandlerFactoryTest : public testing::Test {
 protected:
  content::BrowserTaskEnvironment task_environment_;
  TestingProfile profile_;
};

TEST_F(MainContentExtractionServiceHandlerFactoryTest, OneHandlerForProfile) {
  MainContentExtractionServiceHandler* handler =
      MainContentExtractionServiceHandlerFactory::GetForBrowserContext(
          &profile_);
  EXPECT_TRUE(handler);
  EXPECT_EQ(MainContentExtractionServiceHandlerFactory::GetForBrowserContext(
                &profile_),
            handler);
}

TEST_F(MainContentExtractionServiceHandlerFactoryTest,
       NoHandlerWithoutBrowserContext) {
  EXPECT_FALSE(MainContentExtractionServiceHandlerFactory::GetForBrowserContext(
      nullptr));
}

}  // namespace screen_ai
