// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/accessibility/ocr/ocr_service_handler_factory.h"

#include <memory>
#include <utility>

#include "base/callback_list.h"
#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/supports_user_data.h"
#include "base/test/bind.h"
#include "base/test/gtest_util.h"
#include "base/test/scoped_feature_list.h"
#include "components/accessibility/ocr/ocr_service_handler.h"
#include "components/accessibility/screen_ai/screen_ai_library_provider.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "content/public/browser/browser_context.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_browser_context.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "services/screen_ai/public/mojom/screen_ai_service.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/accessibility/ax_features.mojom-features.h"

namespace screen_ai {

namespace {

// The key of the library provider that a test gives to a browser context.
constexpr const void* kLibraryProviderKey = &kLibraryProviderKey;

// A library provider without a library. It counts the requests for the
// library and never answers them. The browser context that gets it owns it.
class FakeLibraryProvider : public ScreenAILibraryProvider,
                            public base::SupportsUserData::Data {
 public:
  // ScreenAILibraryProvider:
  base::FilePath GetBinaryPath() const override { return base::FilePath(); }
  void RecordUsage() override {}
  base::CallbackListSubscription EnsureLibraryAvailable(
      base::OnceCallback<void(bool)> callback) override {
    ++library_request_count_;
    return {};
  }

  int library_request_count() const { return library_request_count_; }

 private:
  int library_request_count_ = 0;
};

// Gives `context` a library provider and returns it.
FakeLibraryProvider* AddFakeLibraryProvider(content::BrowserContext* context) {
  auto provider = std::make_unique<FakeLibraryProvider>();
  FakeLibraryProvider* provider_ptr = provider.get();
  context->SetUserData(kLibraryProviderKey, std::move(provider));
  return provider_ptr;
}

// The getter that the tests register. Returns the library provider that the
// test gave to `context`, or null if it gave none.
ScreenAILibraryProvider* GetFakeLibraryProvider(
    content::BrowserContext* context) {
  return static_cast<FakeLibraryProvider*>(
      context->GetUserData(kLibraryProviderKey));
}

}  // namespace

class OcrServiceHandlerFactoryTest : public testing::Test {
 public:
  OcrServiceHandlerFactoryTest() {
    OcrServiceHandlerFactory::EnsureFactoryBuilt();

    off_the_record_browser_context_.set_is_off_the_record(true);

    // A `content::TestBrowserContext` does not tell the keyed service
    // factories when it is created and destroyed, so the test does it.
    BrowserContextDependencyManager* dependency_manager =
        BrowserContextDependencyManager::GetInstance();
    dependency_manager->MarkBrowserContextLive(&browser_context_);
    dependency_manager->MarkBrowserContextLive(
        &off_the_record_browser_context_);
  }

  ~OcrServiceHandlerFactoryTest() override {
    // Destroys the handlers before their library providers, which the browser
    // contexts own.
    BrowserContextDependencyManager* dependency_manager =
        BrowserContextDependencyManager::GetInstance();
    dependency_manager->DestroyBrowserContextServices(
        &off_the_record_browser_context_);
    dependency_manager->DestroyBrowserContextServices(&browser_context_);
  }

 protected:
  // The OCR service is enabled by default. The tests make sure of it, because
  // a handler only asks for the library when its service is enabled.
  base::test::ScopedFeatureList feature_list_{
      ax::mojom::features::kScreenAIOCREnabled};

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
TEST_F(OcrServiceHandlerFactoryTest, OneHandlerForBrowserContext) {
  AddFakeLibraryProvider(&browser_context_);

  OcrServiceHandler* handler =
      OcrServiceHandlerFactory::GetForBrowserContext(&browser_context_);
  EXPECT_TRUE(handler);
  EXPECT_EQ(OcrServiceHandlerFactory::GetForBrowserContext(&browser_context_),
            handler);
}

TEST_F(OcrServiceHandlerFactoryTest, NoHandlerWithoutBrowserContext) {
  EXPECT_FALSE(OcrServiceHandlerFactory::GetForBrowserContext(nullptr));
}

// Some browser contexts have no library provider, like the System profile in
// the browser. They get no handler.
TEST_F(OcrServiceHandlerFactoryTest, NoHandlerWithoutLibraryProvider) {
  EXPECT_FALSE(
      OcrServiceHandlerFactory::GetForBrowserContext(&browser_context_));
}

// By default, a keyed service factory gives no service to an off-the-record
// browser context. This factory gives it its own handler.
TEST_F(OcrServiceHandlerFactoryTest, OwnHandlerForOffTheRecordBrowserContext) {
  AddFakeLibraryProvider(&browser_context_);
  AddFakeLibraryProvider(&off_the_record_browser_context_);

  OcrServiceHandler* handler =
      OcrServiceHandlerFactory::GetForBrowserContext(&browser_context_);
  OcrServiceHandler* off_the_record_handler =
      OcrServiceHandlerFactory::GetForBrowserContext(
          &off_the_record_browser_context_);
  EXPECT_TRUE(handler);
  EXPECT_TRUE(off_the_record_handler);
  EXPECT_NE(off_the_record_handler, handler);
}

// A handler uses the library provider of its own browser context. In the
// browser, the provider of an off-the-record profile does not record that the
// library was used, so its handler must not get another provider.
TEST_F(OcrServiceHandlerFactoryTest,
       HandlerUsesLibraryProviderOfItsBrowserContext) {
  FakeLibraryProvider* provider = AddFakeLibraryProvider(&browser_context_);
  FakeLibraryProvider* off_the_record_provider =
      AddFakeLibraryProvider(&off_the_record_browser_context_);

  OcrServiceHandler* handler =
      OcrServiceHandlerFactory::GetForBrowserContext(&browser_context_);
  OcrServiceHandler* off_the_record_handler =
      OcrServiceHandlerFactory::GetForBrowserContext(
          &off_the_record_browser_context_);
  ASSERT_TRUE(handler);
  ASSERT_TRUE(off_the_record_handler);

  // `GetServiceStateAsync()` asks the provider of the handler for the
  // library. The fake providers never answer, so no service process starts.
  off_the_record_handler->GetServiceStateAsync(base::DoNothing());
  EXPECT_EQ(off_the_record_provider->library_request_count(), 1);
  EXPECT_EQ(provider->library_request_count(), 0);

  handler->GetServiceStateAsync(base::DoNothing());
  EXPECT_EQ(off_the_record_provider->library_request_count(), 1);
  EXPECT_EQ(provider->library_request_count(), 1);
}

// Users of a handler, like `OpticalCharacterRecognizer`, can live longer than
// the handler. They learn from the shutdown callback when to stop using it. A
// user that is destroyed before the handler drops its subscription, and is not
// called anymore.
TEST_F(OcrServiceHandlerFactoryTest, ShutdownRunsShutdownCallbacks) {
  AddFakeLibraryProvider(&browser_context_);
  OcrServiceHandler* handler =
      OcrServiceHandlerFactory::GetForBrowserContext(&browser_context_);
  ASSERT_TRUE(handler);

  int first_count = 0;
  int dropped_count = 0;
  int last_count = 0;
  base::CallbackListSubscription first = handler->AddShutdownCallback(
      base::BindLambdaForTesting([&first_count]() { ++first_count; }));
  base::CallbackListSubscription dropped = handler->AddShutdownCallback(
      base::BindLambdaForTesting([&dropped_count]() { ++dropped_count; }));
  base::CallbackListSubscription last = handler->AddShutdownCallback(
      base::BindLambdaForTesting([&last_count]() { ++last_count; }));
  dropped = {};
  EXPECT_EQ(first_count, 0);
  EXPECT_EQ(last_count, 0);

  // The keyed service system calls `Shutdown()` when the browser context is
  // destroyed, before it destroys the handler.
  handler->Shutdown();
  EXPECT_EQ(first_count, 1);
  EXPECT_EQ(dropped_count, 0);
  EXPECT_EQ(last_count, 1);
}

// A callback that is added after the shutdown runs at once. So a user that
// gets the handler too late also learns that it must not use it.
TEST_F(OcrServiceHandlerFactoryTest, ShutdownCallbackRunsAtOnceAfterShutdown) {
  AddFakeLibraryProvider(&browser_context_);
  OcrServiceHandler* handler =
      OcrServiceHandlerFactory::GetForBrowserContext(&browser_context_);
  ASSERT_TRUE(handler);

  // The same happens to a callback that is added while the shutdown
  // callbacks run.
  int nested_count = 0;
  base::CallbackListSubscription nested;
  base::CallbackListSubscription outer = handler->AddShutdownCallback(
      base::BindLambdaForTesting([&nested, handler, &nested_count]() {
        nested = handler->AddShutdownCallback(
            base::BindLambdaForTesting([&nested_count]() { ++nested_count; }));
        EXPECT_EQ(nested_count, 1);
      }));
  handler->Shutdown();
  EXPECT_EQ(nested_count, 1);

  int late_count = 0;
  base::CallbackListSubscription late = handler->AddShutdownCallback(
      base::BindLambdaForTesting([&late_count]() { ++late_count; }));
  EXPECT_EQ(late_count, 1);
}

using OcrServiceHandlerFactoryDeathTest = OcrServiceHandlerFactoryTest;

// Normally the users of a handler stop using it when the shutdown callback
// runs. Here the handler is asked for the service after its shutdown, which is
// a bug, so it crashes.
TEST_F(OcrServiceHandlerFactoryDeathTest, BindServiceAfterShutdown) {
  AddFakeLibraryProvider(&browser_context_);
  OcrServiceHandler* handler =
      OcrServiceHandlerFactory::GetForBrowserContext(&browser_context_);
  ASSERT_TRUE(handler);
  handler->Shutdown();

  EXPECT_CHECK_DEATH_WITH(
      handler->BindService(mojo::PendingReceiver<mojom::ScreenAIAnnotator>()),
      "has_shut_down_");
}

}  // namespace screen_ai
