// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/accessibility/ocr/optical_character_recognizer.h"

#include <memory>
#include <utility>

#include "base/callback_list.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/supports_user_data.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/gtest_util.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "components/accessibility/ocr/ocr_service_handler.h"
#include "components/accessibility/ocr/ocr_service_handler_factory.h"
#include "components/accessibility/screen_ai/screen_ai_library_provider.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_browser_context.h"
#include "services/screen_ai/public/mojom/screen_ai_service.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/accessibility/ax_features.mojom-features.h"

namespace screen_ai {

namespace {

// The key of the library provider that a test gives to the browser context.
constexpr const void* kLibraryProviderKey = &kLibraryProviderKey;

// A library provider without a library. It never answers the requests for the
// library. The browser context that gets it owns it.
class FakeLibraryProvider : public ScreenAILibraryProvider,
                            public base::SupportsUserData::Data {
 public:
  // ScreenAILibraryProvider:
  base::FilePath GetBinaryPath() const override { return base::FilePath(); }
  void RecordUsage() override {}
  base::CallbackListSubscription EnsureLibraryAvailable(
      base::OnceCallback<void(bool)> callback) override {
    return {};
  }
};

// The getter that the tests register. Returns the library provider that the
// test gave to `context`, or null if it gave none.
ScreenAILibraryProvider* GetFakeLibraryProvider(
    content::BrowserContext* context) {
  return static_cast<FakeLibraryProvider*>(
      context->GetUserData(kLibraryProviderKey));
}

// A recognizer that is ready from the start, without a service. Most tests
// give it a handler that never starts the service, and check the requests
// that a ready recognizer gets after its handler has shut down. A death test
// gives it no handler. `on_destroyed` runs when the recognizer is destroyed.
class ReadyOpticalCharacterRecognizer : public OpticalCharacterRecognizer {
 public:
  explicit ReadyOpticalCharacterRecognizer(
      OcrServiceHandler* handler,
      base::OnceClosure on_destroyed = base::OnceClosure())
      : OpticalCharacterRecognizer(handler, mojom::OcrClientType::kTest),
        on_destroyed_(std::move(on_destroyed)) {
    ready_ = true;
  }

 private:
  ~ReadyOpticalCharacterRecognizer() override {
    if (on_destroyed_) {
      std::move(on_destroyed_).Run();
    }
  }

  base::OnceClosure on_destroyed_;
};

// Calls `PerformOCR()` on the current sequence. Gives `callback` the answer,
// and whether the answer came on this sequence.
void PerformOcrOnCurrentSequence(
    scoped_refptr<OpticalCharacterRecognizer> ocr,
    base::OnceCallback<void(bool, mojom::VisualAnnotationPtr)> callback) {
  ocr->PerformOCR(
      SkBitmap(),
      base::BindOnce(
          [](scoped_refptr<base::SequencedTaskRunner> task_runner,
             base::OnceCallback<void(bool, mojom::VisualAnnotationPtr)>
                 callback,
             mojom::VisualAnnotationPtr annotation) {
            std::move(callback).Run(task_runner->RunsTasksInCurrentSequence(),
                                    std::move(annotation));
          },
          base::SequencedTaskRunner::GetCurrentDefault(), std::move(callback)));
}

}  // namespace

// Normally a recognizer asks its OCR service handler to start the service, and
// it is ready when the service is. These tests check what it does when it has
// no handler, and when its handler shuts down.
class OpticalCharacterRecognizerTest : public testing::Test {
 public:
  OpticalCharacterRecognizerTest() {
    OcrServiceHandlerFactory::EnsureFactoryBuilt();

    // A `content::TestBrowserContext` does not tell the keyed service
    // factories when it is created and destroyed, so the test does it.
    BrowserContextDependencyManager::GetInstance()->MarkBrowserContextLive(
        browser_context_.get());
  }

  ~OpticalCharacterRecognizerTest() override {
    if (browser_context_) {
      DestroyBrowserContext();
    }
  }

 protected:
  // Gives the browser context a library provider, and returns the OCR service
  // handler that the browser context then gets. This handler never gets the
  // library, so a recognizer that asks it for the service keeps waiting. The
  // handler must not exist yet.
  OcrServiceHandler* GetHandlerWithoutLibrary() {
    browser_context_->SetUserData(kLibraryProviderKey,
                                  std::make_unique<FakeLibraryProvider>());
    return OcrServiceHandlerFactory::GetForBrowserContext(
        browser_context_.get());
  }

  // Destroys the browser context as the browser destroys a profile: its keyed
  // services shut down and are destroyed first. So the OCR service handler
  // shuts down, and then its library provider goes away with the browser
  // context.
  void DestroyBrowserContext() {
    BrowserContextDependencyManager::GetInstance()
        ->DestroyBrowserContextServices(browser_context_.get());
    browser_context_.reset();
  }

  // The OCR service is enabled by default. The tests make sure of it, because
  // a handler only asks for the library when its service is enabled.
  base::test::ScopedFeatureList feature_list_{
      ax::mojom::features::kScreenAIOCREnabled};
  // In the browser, the code that provides the library sets its getter at
  // startup. Here the test provides the library.
  ScopedLibraryProviderGetterForTesting library_provider_getter_{
      &GetFakeLibraryProvider};
  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<content::TestBrowserContext> browser_context_ =
      std::make_unique<content::TestBrowserContext>();
};

// A browser context without a library provider has no handler, like the
// System profile in the browser. A recognizer that gets no handler tells that
// it is not ready.
TEST_F(OpticalCharacterRecognizerTest, NotReadyWithoutHandler) {
  OcrServiceHandler* handler =
      OcrServiceHandlerFactory::GetForBrowserContext(browser_context_.get());
  ASSERT_FALSE(handler);

  base::test::TestFuture<bool> status;
  scoped_refptr<OpticalCharacterRecognizer> ocr =
      OpticalCharacterRecognizer::CreateWithStatusCallback(
          handler, mojom::OcrClientType::kTest, status.GetCallback());

  EXPECT_FALSE(status.Get());
  EXPECT_FALSE(ocr->is_ready());
}

// The recognizer starts to initialize in a posted task. Here the browser
// context is destroyed before that task runs, which shuts the handler down.
TEST_F(OpticalCharacterRecognizerTest, NotReadyWhenHandlerShutsDownFirst) {
  OcrServiceHandler* handler = GetHandlerWithoutLibrary();
  ASSERT_TRUE(handler);

  base::test::TestFuture<bool> status;
  scoped_refptr<OpticalCharacterRecognizer> ocr =
      OpticalCharacterRecognizer::CreateWithStatusCallback(
          handler, mojom::OcrClientType::kTest, status.GetCallback());
  DestroyBrowserContext();

  EXPECT_FALSE(status.Get());
  EXPECT_FALSE(ocr->is_ready());
}

// A handler shuts down some time before it is destroyed. A recognizer that
// gets such a handler does not ask it for the service.
TEST_F(OpticalCharacterRecognizerTest, NotReadyWithHandlerThatHasShutDown) {
  OcrServiceHandler* handler = GetHandlerWithoutLibrary();
  ASSERT_TRUE(handler);
  handler->Shutdown();

  base::test::TestFuture<bool> status;
  scoped_refptr<OpticalCharacterRecognizer> ocr =
      OpticalCharacterRecognizer::CreateWithStatusCallback(
          handler, mojom::OcrClientType::kTest, status.GetCallback());

  EXPECT_FALSE(status.Get());
  EXPECT_FALSE(ocr->is_ready());
}

// Here the handler shuts down while the recognizer waits for the service. The
// handler tells the recognizer, which is not ready from then on.
TEST_F(OpticalCharacterRecognizerTest,
       NotReadyWhenHandlerShutsDownWhileWaiting) {
  OcrServiceHandler* handler = GetHandlerWithoutLibrary();
  ASSERT_TRUE(handler);

  scoped_refptr<OpticalCharacterRecognizer> ocr =
      OpticalCharacterRecognizer::Create(handler, mojom::OcrClientType::kTest);
  // The recognizer asks the handler for the service in a posted task. Wait
  // for a task that is posted after it.
  base::test::TestFuture<void> initialize_started;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, initialize_started.GetCallback());
  ASSERT_TRUE(initialize_started.Wait());
  EXPECT_FALSE(ocr->StatusAvailableForTesting());

  DestroyBrowserContext();
  EXPECT_TRUE(ocr->StatusAvailableForTesting());
  EXPECT_FALSE(ocr->is_ready());
}

// A request that a client sends from another sequence holds a reference to
// the recognizer until its answer comes. Here the client drops its own
// reference, so the request holds the last one. Then the handler shuts down,
// which drops the request, and with it the recognizer. The recognizer must
// not touch itself once it is destroyed.
TEST_F(OpticalCharacterRecognizerTest, HandlerShutdownDropsLastReference) {
  OcrServiceHandler* handler = GetHandlerWithoutLibrary();
  ASSERT_TRUE(handler);
  base::test::TestFuture<void> destroyed;
  scoped_refptr<OpticalCharacterRecognizer> ocr =
      base::MakeRefCounted<ReadyOpticalCharacterRecognizer>(
          handler, destroyed.GetCallback());
  OpticalCharacterRecognizer* ocr_ptr = ocr.get();

  SkBitmap bitmap;
  bitmap.allocN32Pixels(1, 1);
  base::ThreadPool::CreateSequencedTaskRunner({})->PostTask(
      FROM_HERE,
      base::BindOnce(
          [](scoped_refptr<OpticalCharacterRecognizer> ocr,
             const SkBitmap& bitmap) {
            ocr->PerformOCR(
                bitmap, base::DoNothingAs<void(mojom::VisualAnnotationPtr)>());
          },
          std::move(ocr), bitmap));
  // Wait until the client has called and dropped its reference. Its request
  // is then in the queue of the UI thread, which is this thread.
  base::ThreadPoolInstance::Get()->FlushForTesting();

  // Let the UI thread send the request. The handler has no library, so the
  // service disconnects, but only in a task that comes after this one.
  base::test::TestFuture<void> request_sent;
  content::GetUIThreadTaskRunner()->PostTask(FROM_HERE,
                                             request_sent.GetCallback());
  ASSERT_TRUE(request_sent.Wait());
  ASSERT_FALSE(destroyed.IsReady());
  ASSERT_TRUE(ocr_ptr->is_connected());

  DestroyBrowserContext();
  EXPECT_TRUE(destroyed.IsReady());
}

// A recognizer without a handler has no service to connect to.
TEST_F(OpticalCharacterRecognizerTest, DoesNotConnectWithoutHandler) {
  base::test::TestFuture<bool> status;
  scoped_refptr<OpticalCharacterRecognizer> ocr =
      OpticalCharacterRecognizer::CreateWithStatusCallback(
          /*handler=*/nullptr, mojom::OcrClientType::kTest,
          status.GetCallback());
  ASSERT_FALSE(status.Get());

  ocr->MaybeConnectToOcrService();
  EXPECT_FALSE(ocr->is_connected());
}

using OpticalCharacterRecognizerDeathTest = OpticalCharacterRecognizerTest;

// Normally a recognizer without a handler is never ready, and every request
// checks that before it connects. Here a recognizer is ready without a
// handler, which is a bug, so connecting it crashes.
TEST_F(OpticalCharacterRecognizerDeathTest, ConnectWhenReadyWithoutHandler) {
  scoped_refptr<OpticalCharacterRecognizer> ocr =
      base::MakeRefCounted<ReadyOpticalCharacterRecognizer>(
          /*handler=*/nullptr);
  ASSERT_TRUE(ocr->is_ready());

  EXPECT_CHECK_DEATH_WITH(ocr->MaybeConnectToOcrService(), "is_ready");
}

// Clients on more than one sequence can use the same recognizer, and each
// gets its answer on its own sequence. A client checks `is_ready()` on its
// sequence, and the recognizer then posts the request to the UI thread. Here
// the handler shuts down before the UI thread gets to the requests, so the
// recognizer answers without the service.
TEST_F(OpticalCharacterRecognizerTest, PerformOcrAnswersOnEachCallingSequence) {
  OcrServiceHandler* handler = GetHandlerWithoutLibrary();
  ASSERT_TRUE(handler);
  scoped_refptr<OpticalCharacterRecognizer> ocr =
      base::MakeRefCounted<ReadyOpticalCharacterRecognizer>(handler);
  ASSERT_TRUE(ocr->is_ready());

  base::test::TestFuture<bool, mojom::VisualAnnotationPtr> first_result;
  base::ThreadPool::CreateSequencedTaskRunner({})->PostTask(
      FROM_HERE, base::BindOnce(&PerformOcrOnCurrentSequence, ocr,
                                first_result.GetSequenceBoundCallback()));
  // Wait until the first client has called, then let the second one call.
  base::ThreadPoolInstance::Get()->FlushForTesting();
  base::test::TestFuture<bool, mojom::VisualAnnotationPtr> second_result;
  base::ThreadPool::CreateSequencedTaskRunner({})->PostTask(
      FROM_HERE, base::BindOnce(&PerformOcrOnCurrentSequence, ocr,
                                second_result.GetSequenceBoundCallback()));
  base::ThreadPoolInstance::Get()->FlushForTesting();
  DestroyBrowserContext();

  auto [first_on_client_sequence, first_annotation] = first_result.Take();
  EXPECT_TRUE(first_on_client_sequence);
  ASSERT_TRUE(first_annotation);
  EXPECT_TRUE(first_annotation->lines.empty());
  auto [second_on_client_sequence, second_annotation] = second_result.Take();
  EXPECT_TRUE(second_on_client_sequence);
  ASSERT_TRUE(second_annotation);
  EXPECT_TRUE(second_annotation->lines.empty());
}

// Normally a client keeps its recognizer until it has its answers. Here a
// client on another sequence asks if OCR is busy, and the last reference to
// the recognizer goes away before the UI thread gets to the request. The
// request keeps the recognizer alive until then. The recognizer is not
// ready, so it answers without the service.
TEST_F(OpticalCharacterRecognizerTest,
       RequestFromOtherSequenceKeepsRecognizerAlive) {
  base::test::TestFuture<bool> status;
  scoped_refptr<OpticalCharacterRecognizer> ocr =
      OpticalCharacterRecognizer::CreateWithStatusCallback(
          /*handler=*/nullptr, mojom::OcrClientType::kTest,
          status.GetCallback());
  ASSERT_FALSE(status.Get());

  base::test::TestFuture<bool> is_busy;
  // `Unretained`, so that the task of the client holds no reference. The test
  // keeps the recognizer alive until that task has run.
  base::ThreadPool::PostTask(
      FROM_HERE, base::BindOnce(&OpticalCharacterRecognizer::IsOCRBusy,
                                base::Unretained(ocr.get()),
                                is_busy.GetSequenceBoundCallback()));
  // Wait until the client has called. Its request is then in the queue of
  // the UI thread, which is this thread, so it has not run yet.
  base::ThreadPoolInstance::Get()->FlushForTesting();
  ocr.reset();

  EXPECT_FALSE(is_busy.Get());
}

// A client on another sequence sets the callback that tells it when the
// service disconnects. The recognizer sets it on the UI thread, which is the
// thread that runs it. Here the handler has no library, so the service
// disconnects as soon as the recognizer connects to it.
TEST_F(OpticalCharacterRecognizerTest,
       DisconnectedCallbackSetFromOtherSequence) {
  OcrServiceHandler* handler = GetHandlerWithoutLibrary();
  ASSERT_TRUE(handler);
  scoped_refptr<OpticalCharacterRecognizer> ocr =
      OpticalCharacterRecognizer::Create(handler, mojom::OcrClientType::kTest);

  base::test::TestFuture<int> disconnected;
  base::ThreadPool::PostTask(
      FROM_HERE,
      base::BindOnce(
          &OpticalCharacterRecognizer::SetDisconnectedCallback, ocr,
          base::BindRepeating(disconnected.GetRepeatingCallback(), 1)));
  // Wait until the client has called. Its request is then in the queue of
  // the UI thread, which is this thread, so it has not run yet.
  base::ThreadPoolInstance::Get()->FlushForTesting();

  // Set another callback directly on the UI thread. The request of the client
  // runs after it and replaces it. Had the client set its callback on its own
  // sequence, this one would stay.
  ocr->SetDisconnectedCallback(
      base::BindRepeating(disconnected.GetRepeatingCallback(), 2));
  base::test::TestFuture<void> client_request_done;
  content::GetUIThreadTaskRunner()->PostTask(FROM_HERE,
                                             client_request_done.GetCallback());
  ASSERT_TRUE(client_request_done.Wait());

  ocr->MaybeConnectToOcrService();
  EXPECT_EQ(disconnected.Get(), 1);
}

}  // namespace screen_ai
