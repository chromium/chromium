// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/screen_ai/public/optical_character_recognizer.h"

#include <memory>

#include "base/memory/scoped_refptr.h"
#include "base/test/test_future.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/screen_ai/screen_ai_library_provider_impl.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_webui_profile.h"
#include "chrome/test/base/testing_profile.h"
#include "components/accessibility/ocr/ocr_service_handler_factory.h"
#include "components/accessibility/screen_ai/screen_ai_library_provider.h"
#include "content/public/test/browser_task_environment.h"
#include "services/screen_ai/public/mojom/screen_ai_service.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace screen_ai {

// Normally a recognizer asks the OCR service handler of its profile to start
// the service, and it is ready when the service is. These tests check what it
// does when there is no handler to ask.
class OpticalCharacterRecognizerTest : public testing::Test {
 protected:
  content::BrowserTaskEnvironment task_environment_;
  // The browser sets the getter of the library provider at startup. In unit
  // tests this normally happens when a `TestingProfile` is created, but one
  // of these tests has none. So the tests set the getter of the browser
  // themselves, and only while they run.
  ScopedLibraryProviderGetterForTesting library_provider_getter_{
      &ScreenAILibraryProviderImpl::GetForBrowserContext};
};

// Some profiles have no handler. The recognizer of such a profile tells that
// it is not ready.
TEST_F(OpticalCharacterRecognizerTest, NotReadyForProfileWithoutHandler) {
  webui::ScopedTopChromeWebUIProfileForTesting top_chrome_webui_profile;
  Profile* profile = webui::GetTopChromeWebUIProfile();
  ASSERT_TRUE(profile);
  ASSERT_FALSE(OcrServiceHandlerFactory::GetForBrowserContext(profile));

  base::test::TestFuture<bool> status;
  scoped_refptr<OpticalCharacterRecognizer> ocr =
      OpticalCharacterRecognizer::CreateWithStatusCallback(
          profile, mojom::OcrClientType::kTest, status.GetCallback());

  EXPECT_FALSE(status.Get());
  EXPECT_FALSE(ocr->is_ready());
}

// The recognizer starts to initialize in a posted task. Here the profile is
// destroyed before that task runs.
TEST_F(OpticalCharacterRecognizerTest, NotReadyWhenProfileIsDestroyedFirst) {
  auto profile = std::make_unique<TestingProfile>();

  base::test::TestFuture<bool> status;
  scoped_refptr<OpticalCharacterRecognizer> ocr =
      OpticalCharacterRecognizer::CreateWithStatusCallback(
          profile.get(), mojom::OcrClientType::kTest, status.GetCallback());
  profile.reset();

  EXPECT_FALSE(status.Get());
  EXPECT_FALSE(ocr->is_ready());
}

}  // namespace screen_ai
