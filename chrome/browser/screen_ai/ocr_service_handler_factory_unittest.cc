// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/accessibility/ocr/ocr_service_handler_factory.h"

#include "chrome/test/base/testing_profile.h"
#include "components/accessibility/ocr/ocr_service_handler.h"
#include "components/accessibility/screen_ai/screen_ai_library_provider.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace screen_ai {

namespace {

ScreenAILibraryProvider* GetNoLibraryProvider(content::BrowserContext*) {
  return nullptr;
}

}  // namespace

class OcrServiceHandlerFactoryTest : public testing::Test {
 protected:
  content::BrowserTaskEnvironment task_environment_;
  TestingProfile profile_;
};

TEST_F(OcrServiceHandlerFactoryTest, OneHandlerForProfile) {
  OcrServiceHandler* handler =
      OcrServiceHandlerFactory::GetForBrowserContext(&profile_);
  EXPECT_TRUE(handler);
  EXPECT_EQ(OcrServiceHandlerFactory::GetForBrowserContext(&profile_), handler);
}

TEST_F(OcrServiceHandlerFactoryTest, NoHandlerWithoutBrowserContext) {
  EXPECT_FALSE(OcrServiceHandlerFactory::GetForBrowserContext(nullptr));
}

TEST_F(OcrServiceHandlerFactoryTest, OwnHandlerForOffTheRecordProfile) {
  OcrServiceHandler* off_the_record_handler =
      OcrServiceHandlerFactory::GetForBrowserContext(
          profile_.GetPrimaryOTRProfile(/*create_if_needed=*/true));
  EXPECT_TRUE(off_the_record_handler);
  EXPECT_NE(off_the_record_handler,
            OcrServiceHandlerFactory::GetForBrowserContext(&profile_));
}

// Some browser contexts have no library provider, like the System profile.
// They get no handler.
TEST_F(OcrServiceHandlerFactoryTest, NoHandlerWithoutLibraryProvider) {
  ScopedLibraryProviderGetterForTesting getter(&GetNoLibraryProvider);
  EXPECT_FALSE(OcrServiceHandlerFactory::GetForBrowserContext(&profile_));
}

}  // namespace screen_ai
