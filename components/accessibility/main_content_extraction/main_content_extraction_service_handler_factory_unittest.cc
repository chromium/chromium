// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/accessibility/main_content_extraction/main_content_extraction_service_handler_factory.h"

#include "base/functional/callback_helpers.h"
#include "base/test/scoped_feature_list.h"
#include "components/accessibility/main_content_extraction/main_content_extraction_service_handler.h"
#include "components/accessibility/screen_ai/screen_ai_library_provider.h"
#include "components/accessibility/screen_ai/test/fake_library_provider.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_browser_context.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/accessibility/ax_features.mojom-features.h"

namespace screen_ai {

class MainContentExtractionServiceHandlerFactoryTest : public testing::Test {
 public:
  MainContentExtractionServiceHandlerFactoryTest() {
    MainContentExtractionServiceHandlerFactory::EnsureFactoryBuilt();

    off_the_record_browser_context_.set_is_off_the_record(true);

    // A `content::TestBrowserContext` does not tell the keyed service
    // factories when it is created and destroyed, so the test does it.
    BrowserContextDependencyManager* dependency_manager =
        BrowserContextDependencyManager::GetInstance();
    dependency_manager->MarkBrowserContextLive(&browser_context_);
    dependency_manager->MarkBrowserContextLive(
        &off_the_record_browser_context_);
  }

  ~MainContentExtractionServiceHandlerFactoryTest() override {
    // Destroys the handlers before their library providers, which the browser
    // contexts own.
    BrowserContextDependencyManager* dependency_manager =
        BrowserContextDependencyManager::GetInstance();
    dependency_manager->DestroyBrowserContextServices(
        &off_the_record_browser_context_);
    dependency_manager->DestroyBrowserContextServices(&browser_context_);
  }

 protected:
  // The main content extraction service is enabled by default. The tests make
  // sure of it, because a handler only asks for the library when its service
  // is enabled.
  base::test::ScopedFeatureList feature_list_{
      ax::mojom::features::kScreenAIMainContentExtractionEnabled};

  // In the browser, the code that provides the library sets its getter at
  // startup. Here the test provides the library.
  ScopedLibraryProviderGetterForTesting library_provider_getter_{
      &GetFakeLibraryProvider};
  content::BrowserTaskEnvironment task_environment_;
  content::TestBrowserContext browser_context_;
  content::TestBrowserContext off_the_record_browser_context_;
};

// The normal case: the browser context has a library provider, so it gets a
// handler, and always the same one.
TEST_F(MainContentExtractionServiceHandlerFactoryTest,
       OneHandlerForBrowserContext) {
  AddFakeLibraryProvider(&browser_context_);

  MainContentExtractionServiceHandler* handler =
      MainContentExtractionServiceHandlerFactory::GetForBrowserContext(
          &browser_context_);
  EXPECT_TRUE(handler);
  EXPECT_EQ(MainContentExtractionServiceHandlerFactory::GetForBrowserContext(
                &browser_context_),
            handler);
}

TEST_F(MainContentExtractionServiceHandlerFactoryTest,
       NoHandlerWithoutBrowserContext) {
  EXPECT_FALSE(MainContentExtractionServiceHandlerFactory::GetForBrowserContext(
      nullptr));
}

// Some browser contexts have no library provider, like the System profile in
// the browser. They get no handler.
TEST_F(MainContentExtractionServiceHandlerFactoryTest,
       NoHandlerWithoutLibraryProvider) {
  EXPECT_FALSE(MainContentExtractionServiceHandlerFactory::GetForBrowserContext(
      &browser_context_));
}

// By default, a keyed service factory gives no service to an off-the-record
// browser context. This factory gives it its own handler.
TEST_F(MainContentExtractionServiceHandlerFactoryTest,
       OwnHandlerForOffTheRecordBrowserContext) {
  AddFakeLibraryProvider(&browser_context_);
  AddFakeLibraryProvider(&off_the_record_browser_context_);

  MainContentExtractionServiceHandler* handler =
      MainContentExtractionServiceHandlerFactory::GetForBrowserContext(
          &browser_context_);
  MainContentExtractionServiceHandler* off_the_record_handler =
      MainContentExtractionServiceHandlerFactory::GetForBrowserContext(
          &off_the_record_browser_context_);
  EXPECT_TRUE(handler);
  EXPECT_TRUE(off_the_record_handler);
  EXPECT_NE(off_the_record_handler, handler);
}

// A handler uses the library provider of its own browser context. In the
// browser, the provider of an off-the-record profile does not record that the
// library was used, so its handler must not get another provider.
TEST_F(MainContentExtractionServiceHandlerFactoryTest,
       HandlerUsesLibraryProviderOfItsBrowserContext) {
  FakeLibraryProvider& provider = AddFakeLibraryProvider(&browser_context_);
  FakeLibraryProvider& off_the_record_provider =
      AddFakeLibraryProvider(&off_the_record_browser_context_);

  MainContentExtractionServiceHandler* handler =
      MainContentExtractionServiceHandlerFactory::GetForBrowserContext(
          &browser_context_);
  MainContentExtractionServiceHandler* off_the_record_handler =
      MainContentExtractionServiceHandlerFactory::GetForBrowserContext(
          &off_the_record_browser_context_);
  ASSERT_TRUE(handler);
  ASSERT_TRUE(off_the_record_handler);

  // `GetServiceStateAsync()` asks the provider of the handler for the
  // library. The fake providers never answer, so no service process starts.
  off_the_record_handler->GetServiceStateAsync(base::DoNothing());
  EXPECT_EQ(off_the_record_provider.library_request_count(), 1);
  EXPECT_EQ(provider.library_request_count(), 0);

  handler->GetServiceStateAsync(base::DoNothing());
  EXPECT_EQ(off_the_record_provider.library_request_count(), 1);
  EXPECT_EQ(provider.library_request_count(), 1);
}

}  // namespace screen_ai
