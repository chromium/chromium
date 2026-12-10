// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/ai/on_device_translation/create_translator_client.h"

#include <array>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>

#include "base/location.h"
#include "base/test/test_future.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/devtools/console_message.mojom-shared.h"
#include "third_party/blink/public/mojom/frame/user_activation_notification_type.mojom-blink.h"
#include "third_party/blink/public/mojom/on_device_translation/translation_manager.mojom-blink.h"
#include "third_party/blink/public/mojom/on_device_translation/translator.mojom-blink.h"
#include "third_party/blink/public/platform/browser_interface_broker_proxy.h"
#include "third_party/blink/public/platform/task_type.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_tester.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_dom_exception.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_translator.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_translator_create_options.h"
#include "third_party/blink/renderer/core/dom/abort_controller.h"
#include "third_party/blink/renderer/core/dom/abort_signal.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/dom_exception.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/inspector/console_message.h"
#include "third_party/blink/renderer/core/inspector/console_message_storage.h"
#include "third_party/blink/renderer/core/inspector/inspector_issue_storage.h"
#include "third_party/blink/renderer/core/inspector/protocol/audits.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/modules/ai/on_device_translation/translator.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/blink/renderer/platform/wtf/text/strcat.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/wtf_size_t.h"
#include "v8/include/v8.h"

namespace blink {
namespace {

namespace Api = protocol::Audits::BuiltInAIApiEnum;
namespace Reason = protocol::Audits::BuiltInAIIssueReasonEnum;
using mojom::blink::CanCreateTranslatorResult;
using mojom::blink::CreateTranslatorError;
using mojom::blink::CreateTranslatorResult;
using mojom::blink::TranslationManager;
using mojom::blink::TranslationManagerCreateTranslatorClient;

class FakeTranslationManager : public TranslationManager {
 public:
  void Bind(mojo::ScopedMessagePipeHandle handle) {
    receiver_.reset();
    receiver_.Bind(
        mojo::PendingReceiver<TranslationManager>(std::move(handle)));
  }

  void TranslationAvailable(
      mojom::blink::TranslatorLanguageCodePtr /*source_lang*/,
      mojom::blink::TranslatorLanguageCodePtr /*target_lang*/,
      TranslationAvailableCallback callback) override {
    ASSERT_FALSE(pending_availability_);
    pending_availability_ = std::move(callback);
    if (availability_requested_ && !availability_requested_->IsReady()) {
      availability_requested_->SetValue();
    }
    if (!should_defer_availability_) {
      FlushAvailability();
    }
  }

  void CreateTranslator(
      mojo::PendingRemote<TranslationManagerCreateTranslatorClient> client,
      mojom::blink::TranslatorCreateOptionsPtr options) override {
    ++create_calls_;
    ASSERT_FALSE(pending_client_.is_bound());
    pending_client_.Bind(std::move(client));
    if (!create_error_) {
      mojo::PendingRemote<mojom::blink::Translator> translator;
      translator_receiver_ = translator.InitWithNewPipeAndPassReceiver();
      pending_client_->OnResult(
          CreateTranslatorResult::NewTranslator(std::move(translator)),
          std::move(options->source_lang), std::move(options->target_lang),
          std::nullopt);
      pending_client_.reset();
      return;
    }
    if (create_requested_ && !create_requested_->IsReady()) {
      create_requested_->SetValue();
    }
    if (!should_defer_create_) {
      FlushCreateError();
    }
  }

  void ExpectAvailabilityRequest() {
    availability_requested_ = std::make_unique<base::test::TestFuture<void>>();
  }

  void WaitForAvailabilityRequest() {
    ASSERT_TRUE(availability_requested_);
    ASSERT_TRUE(availability_requested_->Wait());
  }

  void ExpectCreateRequest() {
    create_requested_ = std::make_unique<base::test::TestFuture<void>>();
  }

  void WaitForCreateRequest() {
    ASSERT_TRUE(create_requested_);
    ASSERT_TRUE(create_requested_->Wait());
  }

  void FlushAvailability() {
    ASSERT_TRUE(pending_availability_);
    std::move(pending_availability_).Run(availability_);
  }

  void FlushCreateError() {
    ASSERT_TRUE(pending_client_.is_bound());
    ASSERT_TRUE(create_error_);
    pending_client_->OnResult(CreateTranslatorResult::NewError(*create_error_),
                              nullptr, nullptr, std::nullopt);
    pending_client_.FlushForTesting();
    pending_client_.reset();
  }

  void SetAvailability(CanCreateTranslatorResult availability) {
    availability_ = availability;
  }
  void SetCreateError(std::optional<CreateTranslatorError> create_error) {
    create_error_ = create_error;
  }
  void SetShouldDeferAvailability(bool should_defer_availability) {
    should_defer_availability_ = should_defer_availability;
  }
  void SetShouldDeferCreate(bool should_defer_create) {
    should_defer_create_ = should_defer_create;
  }
  int CreateCalls() const { return create_calls_; }
  void ResetCreateCalls() { create_calls_ = 0; }

 private:
  CanCreateTranslatorResult availability_ = CanCreateTranslatorResult::kReadily;
  std::optional<CreateTranslatorError> create_error_ =
      CreateTranslatorError::kNotSupportedLanguage;
  bool should_defer_availability_ = false;
  bool should_defer_create_ = false;
  int create_calls_ = 0;

  mojo::Receiver<TranslationManager> receiver_{this};
  TranslationAvailableCallback pending_availability_;
  mojo::Remote<TranslationManagerCreateTranslatorClient> pending_client_;
  mojo::PendingReceiver<mojom::blink::Translator> translator_receiver_;
  std::unique_ptr<base::test::TestFuture<void>> availability_requested_;
  std::unique_ptr<base::test::TestFuture<void>> create_requested_;
};

class CreateTranslatorClientTest : public SimTest {
 protected:
  void SetUp() override {
    SimTest::SetUp();
    LoadPage("<!DOCTYPE html><body></body>");
  }

  void TearDown() override {
    if (GetDocument().domWindow()) {
      Window().GetBrowserInterfaceBroker().SetBinderForTesting(
          TranslationManager::Name_, {});
    }
    SimTest::TearDown();
  }

  void LoadPage(const String& html) {
    SimRequest request("https://example.com/", "text/html");
    LoadURL("https://example.com/");
    request.Complete(html);
    Window().GetBrowserInterfaceBroker().SetBinderForTesting(
        TranslationManager::Name_,
        BindRepeating(&FakeTranslationManager::Bind, Unretained(&fake_)));
  }

  InspectorIssueStorage& Issues() {
    return GetDocument().GetPage()->GetInspectorIssueStorage();
  }

  ConsoleMessageStorage& Console() {
    return GetDocument().GetPage()->GetConsoleMessageStorage();
  }

  size_t WarningCount() {
    ConsoleMessageStorage& console = Console();
    size_t count = 0;
    for (wtf_size_t i = 0; i < console.size(); ++i) {
      ConsoleMessage* message = console.at(i);
      count +=
          message->GetLevel() == mojom::blink::ConsoleMessageLevel::kWarning &&
          !message->Message().empty();
    }
    return count;
  }

  ScriptPromise<Translator> Create(ScriptState* state,
                                   const String& target,
                                   AbortSignal* signal = nullptr) {
    auto* options = TranslatorCreateOptions::Create();
    options->setSourceLanguage("en");
    options->setTargetLanguage(target);
    if (signal) {
      options->setSignal(signal);
    }
    DummyExceptionStateForTesting exception_state;
    auto promise = Translator::create(state, options, exception_state);
    EXPECT_FALSE(exception_state.HadException());
    return promise;
  }

  void FlushInternalDefaultTasks(ExecutionContext* execution_context) {
    base::test::TestFuture<void> flushed;
    execution_context->GetTaskRunner(TaskType::kInternalDefault)
        ->PostTask(FROM_HERE, flushed.GetCallback());
    ASSERT_TRUE(flushed.Wait());
  }

  void ExpectRejected(ScriptState* state,
                      ScriptPromise<Translator> promise,
                      const char* expected_name = nullptr) {
    ScriptPromiseTester tester(state, promise);
    tester.WaitUntilSettled();
    ASSERT_TRUE(tester.IsRejected());
    auto* exception = V8DOMException::ToWrappable(state->GetIsolate(),
                                                  tester.Value().V8Value());
    ASSERT_TRUE(exception);
    if (expected_name) {
      EXPECT_EQ(exception->name(), expected_name);
    }
  }

  protocol::Audits::BuiltInAIIssueDetails* ExpectIssue(
      std::string_view reason,
      std::string_view target) {
    InspectorIssueStorage& issues = Issues();
    if (issues.size() != 1u) {
      ADD_FAILURE() << "Expected 1 issue, got " << issues.size();
      return nullptr;
    }
    auto* issue = issues.at(0);
    EXPECT_EQ(issue->getCode(),
              protocol::Audits::InspectorIssueCodeEnum::BuiltInAIIssue);
    auto* details = issue->getDetails()->getBuiltInAIIssueDetails(nullptr);
    if (!details) {
      ADD_FAILURE() << "Missing BuiltInAIIssueDetails";
      return nullptr;
    }
    EXPECT_EQ(details->getApi(), Api::Translator);
    EXPECT_EQ(details->getReason().Utf8(), reason);
    EXPECT_EQ(details->getSourceLanguage(g_empty_string), "en");
    EXPECT_EQ(details->getTargetLanguage(g_empty_string).Utf8(), target);
    return details;
  }

  ScopedTranslationAPIForTest translation_api_enabled_{true};
  FakeTranslationManager fake_;
};

TEST_F(CreateTranslatorClientTest, AllErrorsAndUnavailableResultsEmitIssues) {
  ScriptState* state = ToScriptStateForMainWorld(GetDocument().GetFrame());
  ScriptState::Scope scope(state);
  auto Verify = [&](std::string_view reason, std::string_view target) {
    Issues().Clear();
    Console().Clear();
    ExpectRejected(state, Create(state, String::FromUtf8(target)));
    auto* details = ExpectIssue(reason, target);
    ASSERT_TRUE(details);
    EXPECT_FALSE(details->hasSourceCodeLocation());
    EXPECT_EQ(WarningCount(), 1u);
  };

  {
    using enum CreateTranslatorError;
    constexpr auto kErrors =
        std::to_array<std::pair<CreateTranslatorError, std::string_view>>({
            {kInvalidBinary, Reason::InitializationFailed},
            {kInvalidFunctionPointer, Reason::InitializationFailed},
            {kFailedToInitialize, Reason::InitializationFailed},
            {kFailedToCreateTranslator, Reason::InitializationFailed},
            {kServiceCrashed, Reason::InitializationFailed},
            {kDisallowedByPolicy, Reason::DisallowedByPolicy},
            {kExceedsServiceCountLimitation, Reason::ServiceLimitExceeded},
            {kExceedsPendingTaskCountLimitation, Reason::ServiceLimitExceeded},
            {kInvalidVersion, Reason::InitializationFailed},
            {kInvalidStoragePartition, Reason::InvalidStoragePartition},
            {kNotSupportedLanguage, Reason::UnsupportedLanguage},
            {kLibraryInstallFailed, Reason::DownloadFailed},
            {kLanguagePackDownloadFailed, Reason::DownloadFailed},
            {kNotEnoughDiskSpace, Reason::InsufficientDiskSpace},
            {kOffline, Reason::Offline},
            {kUnsupportedDevice, Reason::UnsupportedDevice},
            {kDataSaverEnabled, Reason::DataSaverEnabled},
            {kExceedsLanguagePackCountLimitation,
             Reason::LanguagePackLimitExceeded},
            {kMeteredConnectionBlocked, Reason::MeteredConnectionBlocked},
        });
    static_assert(kErrors.size() == static_cast<size_t>(kMaxValue));
    fake_.SetAvailability(CanCreateTranslatorResult::kReadily);
    for (const auto& [error, reason] : kErrors) {
      fake_.SetCreateError(error);
      Verify(reason, "ja");
    }
  }

  {
    using enum CanCreateTranslatorResult;
    constexpr auto kUnavailable =
        std::to_array<std::pair<CanCreateTranslatorResult, std::string_view>>({
            {kNoNotSupportedLanguage, Reason::UnsupportedLanguage},
            {kNoServiceCrashed, Reason::InitializationFailed},
            {kNoDisallowedByPolicy, Reason::DisallowedByPolicy},
            {kNoExceedsServiceCountLimitation, Reason::ServiceLimitExceeded},
            {kNoInvalidStoragePartition, Reason::InvalidStoragePartition},
            {kNoUnsupportedDevice, Reason::UnsupportedDevice},
            {kNoNotEnoughDiskSpace, Reason::InsufficientDiskSpace},
            {kNoDataSaverEnabled, Reason::DataSaverEnabled},
            {kNoMeteredConnectionBlocked, Reason::MeteredConnectionBlocked},
        });
    constexpr size_t kUnavailableCount =
        static_cast<size_t>(kMaxValue) -
        static_cast<size_t>(kAfterDownloadTranslatorCreationRequired);
    static_assert(kUnavailable.size() == kUnavailableCount);
    fake_.ResetCreateCalls();
    for (const auto& [availability, reason] : kUnavailable) {
      fake_.SetAvailability(availability);
      Verify(reason, "fr");
    }
    EXPECT_EQ(fake_.CreateCalls(), 0);
  }

  // Masked availability + user activation proceeds to OnResult and emits once.
  fake_.ResetCreateCalls();
  fake_.SetAvailability(CanCreateTranslatorResult::kNoNotEnoughDiskSpace);
  fake_.SetCreateError(CreateTranslatorError::kOffline);
  LocalFrame::NotifyUserActivation(
      GetDocument().GetFrame(),
      mojom::blink::UserActivationNotificationType::kTest);
  Verify(Reason::Offline, "es");
  EXPECT_EQ(fake_.CreateCalls(), 1);
}

TEST_F(CreateTranslatorClientTest, CapturesSourceLocationAcrossAsyncAndGc) {
  constexpr char kUrl[] = "https://example.com/app.js";
  for (bool is_on_result : {false, true}) {
    SimSubresourceRequest script(kUrl, "text/javascript");
    LoadPage(
        "<!DOCTYPE html><script src='https://example.com/app.js'>"
        "</script>");
    Issues().Clear();
    fake_.SetAvailability(
        is_on_result ? CanCreateTranslatorResult::kReadily
                     : CanCreateTranslatorResult::kNoNotSupportedLanguage);
    fake_.SetCreateError(CreateTranslatorError::kOffline);
    fake_.SetShouldDeferAvailability(!is_on_result);
    fake_.SetShouldDeferCreate(is_on_result);
    if (is_on_result) {
      fake_.ExpectCreateRequest();
    } else {
      fake_.ExpectAvailabilityRequest();
    }
    script.Complete(StrCat(
        {is_on_result ? "\n\n" : "\n",
         R"(const promise = Translator.create({sourceLanguage:'en',targetLanguage:'de'});
promise.catch(() => {});
window.translatorPromise = promise;)"}));
    if (is_on_result) {
      fake_.WaitForCreateRequest();
    } else {
      fake_.WaitForAvailabilityRequest();
    }
    ThreadState::Current()->CollectAllGarbageForTesting();
    if (is_on_result) {
      fake_.FlushCreateError();
    } else {
      fake_.FlushAvailability();
    }

    ScriptState* state = ToScriptStateForMainWorld(GetDocument().GetFrame());
    ScriptState::Scope scope(state);
    v8::Local<v8::Value> promise_value;
    ASSERT_TRUE(state->GetContext()
                    ->Global()
                    ->Get(state->GetContext(),
                          V8String(state->GetIsolate(), "translatorPromise"))
                    .ToLocal(&promise_value));
    ASSERT_TRUE(promise_value->IsPromise());
    auto promise = ScriptPromise<Translator>::FromV8Promise(
        state->GetIsolate(), promise_value.As<v8::Promise>());
    ExpectRejected(state, promise);

    auto* details = ExpectIssue(
        is_on_result ? Reason::Offline : Reason::UnsupportedLanguage, "de");
    ASSERT_TRUE(details && details->hasSourceCodeLocation());
    auto* location = details->getSourceCodeLocation(nullptr);
    EXPECT_EQ(location->getUrl(), kUrl);
    EXPECT_EQ(location->getLineNumber(), is_on_result ? 2 : 1);
    EXPECT_GE(location->getColumnNumber(), 0);
    EXPECT_TRUE(location->hasScriptId());
  }
}

TEST_F(CreateTranslatorClientTest, NoIssueOnSuccessMissingGestureOrAbort) {
  ScriptState* state = ToScriptStateForMainWorld(GetDocument().GetFrame());
  ScriptState::Scope scope(state);

  fake_.SetCreateError(std::nullopt);
  ScriptPromiseTester tester(state, Create(state, "ja"));
  tester.WaitUntilSettled();
  ASSERT_TRUE(tester.IsFulfilled());
  auto* translator =
      V8Translator::ToWrappable(state->GetIsolate(), tester.Value().V8Value());
  ASSERT_TRUE(translator);
  EXPECT_EQ(translator->sourceLanguage(), "en");
  EXPECT_EQ(translator->targetLanguage(), "ja");
  EXPECT_EQ(fake_.CreateCalls(), 1);
  EXPECT_EQ(Issues().size(), 0u);
  EXPECT_EQ(WarningCount(), 0u);

  fake_.SetCreateError(CreateTranslatorError::kOffline);
  fake_.SetAvailability(
      CanCreateTranslatorResult::kAfterDownloadLanguagePackNotReady);
  ExpectRejected(state, Create(state, "ja"), "NotAllowedError");
  EXPECT_EQ(Issues().size(), 0u);
  EXPECT_EQ(WarningCount(), 0u);

  for (bool is_on_result : {false, true}) {
    fake_.SetAvailability(
        is_on_result ? CanCreateTranslatorResult::kReadily
                     : CanCreateTranslatorResult::kNoUnsupportedDevice);
    fake_.SetShouldDeferAvailability(!is_on_result);
    fake_.SetShouldDeferCreate(is_on_result);
    if (is_on_result) {
      fake_.ExpectCreateRequest();
    } else {
      fake_.ExpectAvailabilityRequest();
    }
    auto* abort_controller = AbortController::Create(state);
    auto promise = Create(state, "ja", abort_controller->signal());
    if (is_on_result) {
      fake_.WaitForCreateRequest();
    } else {
      fake_.WaitForAvailabilityRequest();
    }
    abort_controller->abort(state);
    ExpectRejected(state, promise, "AbortError");
    if (is_on_result) {
      fake_.FlushCreateError();
    } else {
      fake_.FlushAvailability();
      FlushInternalDefaultTasks(&Window());
    }
    EXPECT_EQ(Issues().size(), 0u);
    EXPECT_EQ(WarningCount(), 0u);
  }
}

TEST_F(CreateTranslatorClientTest, ContextDestroyedSuppressesIssue) {
  for (bool is_on_result : {false, true}) {
    ScriptState* state = ToScriptStateForMainWorld(GetDocument().GetFrame());
    ScriptState::Scope scope(state);
    Persistent<LocalDOMWindow> old_window = &Window();
    fake_.SetAvailability(
        is_on_result ? CanCreateTranslatorResult::kReadily
                     : CanCreateTranslatorResult::kNoUnsupportedDevice);
    fake_.SetCreateError(CreateTranslatorError::kOffline);
    fake_.SetShouldDeferAvailability(!is_on_result);
    fake_.SetShouldDeferCreate(is_on_result);
    if (is_on_result) {
      fake_.ExpectCreateRequest();
    } else {
      fake_.ExpectAvailabilityRequest();
    }
    (void)Create(state, "ja");
    if (is_on_result) {
      fake_.WaitForCreateRequest();
    } else {
      fake_.WaitForAvailabilityRequest();
    }

    // Navigating destroys the old window and triggers ContextDestroyed().
    LoadPage("<!DOCTYPE html><body></body>");
    EXPECT_TRUE(old_window->IsContextDestroyed());
    Issues().Clear();
    Console().Clear();

    if (is_on_result) {
      fake_.FlushCreateError();
    } else {
      fake_.FlushAvailability();
      FlushInternalDefaultTasks(old_window);
    }
    EXPECT_EQ(Issues().size(), 0u);
    EXPECT_EQ(WarningCount(), 0u);
  }
}

}  // namespace
}  // namespace blink
