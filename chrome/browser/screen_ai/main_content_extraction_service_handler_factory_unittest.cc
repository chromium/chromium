// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/accessibility/main_content_extraction/main_content_extraction_service_handler_factory.h"

#include "chrome/test/base/testing_profile.h"
#include "components/accessibility/main_content_extraction/main_content_extraction_service_handler.h"
#include "components/accessibility/screen_ai/screen_ai_library_provider.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace screen_ai {

namespace {

ScreenAILibraryProvider* GetNoLibraryProvider(content::BrowserContext*) {
  return nullptr;
}

}  // namespace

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

TEST_F(MainContentExtractionServiceHandlerFactoryTest,
       OwnHandlerForOffTheRecordProfile) {
  MainContentExtractionServiceHandler* off_the_record_handler =
      MainContentExtractionServiceHandlerFactory::GetForBrowserContext(
          profile_.GetPrimaryOTRProfile(/*create_if_needed=*/true));
  EXPECT_TRUE(off_the_record_handler);
  EXPECT_NE(off_the_record_handler,
            MainContentExtractionServiceHandlerFactory::GetForBrowserContext(
                &profile_));
}

// Some browser contexts have no library provider, like the System profile.
// They get no handler.
TEST_F(MainContentExtractionServiceHandlerFactoryTest,
       NoHandlerWithoutLibraryProvider) {
  ScopedLibraryProviderGetterForTesting getter(&GetNoLibraryProvider);
  EXPECT_FALSE(MainContentExtractionServiceHandlerFactory::GetForBrowserContext(
      &profile_));
}

}  // namespace screen_ai
