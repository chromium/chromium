// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/ttc_keyed_service.h"

#include <memory>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/enterprise_policy_checker.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ttc/core/features.h"
#include "chrome/browser/ttc/core/session_controller.h"
#include "chrome/browser/ttc/core/session_controller_impl.h"
#include "chrome/browser/ttc/core/session_journal_impl.h"
#include "chrome/browser/ttc/core/states.h"
#include "chrome/browser/ttc/core/ttc_keyed_service_factory.h"
#include "chrome/test/base/testing_profile.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/ttc/app/public/conversation.h"
#include "components/ttc/app/public/error_codes.h"
#include "components/ttc/app/public/page_context_types.h"
#include "components/ttc/app/public/tool_types.h"
#include "content/public/browser/browser_context.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/shell_dialogs/fake_select_file_dialog.h"

namespace ttc {

namespace {
class FakeConversation : public Conversation {
 public:
  explicit FakeConversation(SessionController& session_controller,
                            base::RepeatingClosure on_stopped = {})
      : session_controller_(session_controller),
        on_stopped_(std::move(on_stopped)) {}
  ~FakeConversation() override = default;

  void Start() override { is_started_ = true; }
  void Stop() override {
    is_started_ = false;
    if (on_stopped_) {
      on_stopped_.Run();
    }
  }
  void SendTextInput(const std::string& text) override {}
  void SendContextUpdate(PageContextUpdate update) override {}
  void OnPageContextInvalidated() override {}
  void SetMicMuted(bool muted) override {}
  void SetHotlAudioSink(HotlAudioSinkCallback sink) override {}
  void SetAudioCaptureTap(AudioCaptureTapCallback tap) override {}
  SessionJournal& GetJournal() override {
    return session_controller_->GetJournal();
  }

  bool is_started() const { return is_started_; }

 private:
  const raw_ref<SessionController> session_controller_;
  bool is_started_ = false;
  base::RepeatingClosure on_stopped_;
};
}  // namespace

class TtcKeyedServiceUnitTest : public testing::Test {
 public:
  TtcKeyedServiceUnitTest() {
    scoped_feature_list_.InitAndEnableFeature(kTtc);
    // Registered with the factory so that TtcKeyedService::Get() returns it,
    // which sessions rely on to create their actor task, and so that the actor
    // service, whose tasks refer to this service, shuts down before this
    // service is destroyed.
    service_ = static_cast<TtcKeyedService*>(
        TtcKeyedServiceFactory::GetInstance()->SetTestingFactoryAndUse(
            &profile_,
            base::BindRepeating(&TtcKeyedServiceUnitTest::CreateService,
                                base::Unretained(this))));
  }
  ~TtcKeyedServiceUnitTest() override = default;

  std::unique_ptr<KeyedService> CreateService(
      content::BrowserContext* context) {
    return std::make_unique<TtcKeyedService>(
        Profile::FromBrowserContext(context),
        base::BindRepeating(&TtcKeyedServiceUnitTest::CreateFakeConversation,
                            base::Unretained(this)));
  }

  std::unique_ptr<Conversation> CreateFakeConversation(
      SessionController& session_controller,
      std::unique_ptr<AudioController>) {
    return std::make_unique<FakeConversation>(
        session_controller,
        base::BindRepeating(&TtcKeyedServiceUnitTest::OnConversationStopped,
                            base::Unretained(this)));
  }

  void OnConversationStopped() { conversation_stopped_count_++; }

  int conversation_stopped_count() const { return conversation_stopped_count_; }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  TestingProfile profile_;
  base::test::ScopedFeatureList scoped_feature_list_;
  raw_ptr<TtcKeyedService> service_ = nullptr;
  int conversation_stopped_count_ = 0;
};

TEST_F(TtcKeyedServiceUnitTest, EndSessionDoesNotCrash) {
  ASSERT_EQ(service_->session_controller(), nullptr);
  service_->EndSession();
}

TEST_F(TtcKeyedServiceUnitTest, MicMuteNeedsLiveSession) {
  EXPECT_FALSE(service_->SetMicMuted(true));
  EXPECT_FALSE(service_->IsMicMuted());

  // A session that isn't live yet can't be muted either.
  service_->StartSession();
  EXPECT_FALSE(service_->SetMicMuted(true));
  EXPECT_FALSE(service_->IsMicMuted());
}

TEST_F(TtcKeyedServiceUnitTest, SavingDebugTraceNeedsInMemoryJournal) {
  EXPECT_FALSE(service_->CanSaveActiveSessionDebugTrace());
  // No-op without a session.
  service_->SaveActiveSessionDebugTrace();

  // Nor with a session that doesn't keep its journal in memory.
  ASSERT_FALSE(SessionJournalImpl::IsInMemoryJournalEnabled());
  service_->StartSession();
  EXPECT_FALSE(service_->CanSaveActiveSessionDebugTrace());
}

// The in-memory journal can get enabled after the service is created, e.g. on
// Android, where dogfood clients are only known once the accounts are.
TEST_F(TtcKeyedServiceUnitTest, SavesDebugTraceOnceInMemoryJournalEnabled) {
  bool dialog_opened = false;
  ui::FakeSelectFileDialog::ScopedFactory factory;
  factory.SetOpenCallback(
      base::BindLambdaForTesting([&] { dialog_opened = true; }));
  base::test::ScopedFeatureList in_memory_journal(kTtcInMemoryJournal);

  service_->StartSession();
  ASSERT_TRUE(service_->CanSaveActiveSessionDebugTrace());
  service_->SaveActiveSessionDebugTrace();
  EXPECT_TRUE(dialog_opened);

  service_->EndSession();
}

TEST_F(TtcKeyedServiceUnitTest, StartSession) {
  EXPECT_FALSE(service_->is_session_active());
  service_->StartSession();
  EXPECT_TRUE(service_->is_session_active());
}

// TODO(crbug.com/584598112): Death tests under threaded BrowserTaskEnvironment
// are flaky on Android.
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_StartSessionFailsIfAlreadyStarted \
  DISABLED_StartSessionFailsIfAlreadyStarted
#else
#define MAYBE_StartSessionFailsIfAlreadyStarted \
  StartSessionFailsIfAlreadyStarted
#endif
TEST_F(TtcKeyedServiceUnitTest, MAYBE_StartSessionFailsIfAlreadyStarted) {
  service_->StartSession();
  EXPECT_DEATH_IF_SUPPORTED(service_->StartSession(), "");
  EXPECT_TRUE(service_->is_session_active());
}

// Only one session runs at a time in the whole browser. Starting one ends the
// session of another profile.
TEST_F(TtcKeyedServiceUnitTest, StartSessionEndsOtherProfilesSession) {
  TestingProfile other_profile;
  auto* other_service = static_cast<TtcKeyedService*>(
      TtcKeyedServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          &other_profile,
          base::BindRepeating(&TtcKeyedServiceUnitTest::CreateService,
                              base::Unretained(this))));
  std::vector<ServiceState> states;
  base::CallbackListSubscription subscription =
      service_->RegisterStateChangedCallback(
          base::BindLambdaForTesting([&](ServiceState state) {
            states.push_back(state);
            // The old session is gone before the new one exists, so the two
            // never capture the microphone at the same time.
            EXPECT_FALSE(other_service->is_session_active());
          }));

  service_->StartSession();
  ASSERT_TRUE(service_->is_session_active());

  other_service->StartSession();
  EXPECT_FALSE(service_->is_session_active());
  EXPECT_TRUE(other_service->is_session_active());
  EXPECT_THAT(states, testing::ElementsAre(ServiceState::kSessionActive,
                                           ServiceState::kSessionInactive));
  EXPECT_EQ(conversation_stopped_count(), 1);

  // And the other way around.
  service_->StartSession();
  EXPECT_TRUE(service_->is_session_active());
  EXPECT_FALSE(other_service->is_session_active());
  EXPECT_EQ(conversation_stopped_count(), 2);
}

// A session that the user ended, or that its profile's shutdown ended, doesn't
// get in the way of the next one.
TEST_F(TtcKeyedServiceUnitTest, StartSessionAfterOtherProfilesSessionIsGone) {
  {
    TestingProfile other_profile;
    auto* other_service = static_cast<TtcKeyedService*>(
        TtcKeyedServiceFactory::GetInstance()->SetTestingFactoryAndUse(
            &other_profile,
            base::BindRepeating(&TtcKeyedServiceUnitTest::CreateService,
                                base::Unretained(this))));
    other_service->StartSession();
    other_service->EndSession();

    service_->StartSession();
    EXPECT_TRUE(service_->is_session_active());
    service_->EndSession();

    // Left active when its profile is destroyed.
    other_service->StartSession();
  }

  service_->StartSession();
  EXPECT_TRUE(service_->is_session_active());
}

// A session that finished ends in a posted task. If another profile's session
// replaced it meanwhile, that task must leave the new session alone.
TEST_F(TtcKeyedServiceUnitTest, PostedEndLeavesOtherProfilesSessionAlone) {
  TestingProfile other_profile;
  auto* other_service = static_cast<TtcKeyedService*>(
      TtcKeyedServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          &other_profile,
          base::BindRepeating(&TtcKeyedServiceUnitTest::CreateService,
                              base::Unretained(this))));
  service_->StartSession();
  service_->session_controller()->EndSessionAsync();

  other_service->StartSession();
  EXPECT_FALSE(service_->is_session_active());
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(other_service->is_session_active());

  // The other profile's session is still the one to replace.
  service_->StartSession();
  EXPECT_FALSE(other_service->is_session_active());
}

TEST_F(TtcKeyedServiceUnitTest, EndSessionRemovesController) {
  service_->StartSession();
  ASSERT_NE(service_->session_controller(), nullptr);
  service_->EndSession();
  EXPECT_EQ(service_->session_controller(), nullptr);
}

TEST_F(TtcKeyedServiceUnitTest, ShutdownRemovesController) {
  service_->StartSession();
  ASSERT_NE(service_->session_controller(), nullptr);
  service_->Shutdown();
  EXPECT_EQ(service_->session_controller(), nullptr);
}

TEST_F(TtcKeyedServiceUnitTest, ConversationStartedAndStoppedWithSession) {
  service_->StartSession();
  SessionController* controller = service_->session_controller();
  ASSERT_NE(controller, nullptr);
  auto* conversation = static_cast<FakeConversation*>(
      &static_cast<SessionControllerImpl*>(controller)->conversation());
  ASSERT_NE(conversation, nullptr);
  EXPECT_TRUE(conversation->is_started());
  EXPECT_EQ(conversation_stopped_count(), 0);

  service_->EndSession();
  EXPECT_EQ(service_->session_controller(), nullptr);
  EXPECT_EQ(conversation_stopped_count(), 1);
}

TEST_F(TtcKeyedServiceUnitTest, EndSessionAsyncEndsSession) {
  service_->StartSession();
  SessionController* controller = service_->session_controller();
  ASSERT_NE(controller, nullptr);

  // The session is marked finished right away and torn down asynchronously.
  controller->EndSessionAsync();
  EXPECT_EQ(controller->GetSessionLifecycle(), SessionLifecycle::kFinished);

  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return service_->session_controller() == nullptr; }));
}

TEST_F(TtcKeyedServiceUnitTest, ErrorEndsSession) {
  service_->StartSession();
  SessionController* controller = service_->session_controller();
  ASSERT_NE(controller, nullptr);

  controller->OnError(ErrorCode::kUnknown);
  EXPECT_EQ(controller->GetSessionLifecycle(), SessionLifecycle::kFinished);

  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return service_->session_controller() == nullptr; }));
}

// Tools that act on the tracked tab fail cleanly when the session has no tab
// to act on, on every platform.
TEST_F(TtcKeyedServiceUnitTest, TabToolWithoutTrackedContentsFails) {
  service_->StartSession();
  SessionController* controller = service_->session_controller();
  ASSERT_NE(controller, nullptr);

  base::test::TestFuture<ToolResponse> future;
  ToolRequest tool_request;
  tool_request.name = "reload_page";
  std::vector<PendingToolCall> batch;
  batch.emplace_back(std::move(tool_request), future.GetCallback());
  controller->ProcessToolCallBatch(std::move(batch));

  ToolResponse response = future.Take();
  ASSERT_FALSE(response.Ok());
  EXPECT_EQ(response.error().code,
            actor::mojom::ActionResultCode::kTabWentAway);
}

TEST_F(TtcKeyedServiceUnitTest, EnterprisePolicyChecker) {
  // A regular profile should have a non-null enterprise policy checker.
  EXPECT_NE(service_->enterprise_policy_checker(), nullptr);

  auto mock_checker = std::make_unique<actor::MockPolicyChecker>(
      actor::EnterprisePolicyChecker::UrlBlockReason::kExplicitlyBlocked);
  actor::MockPolicyChecker* raw_checker = mock_checker.get();
  service_->SetEnterprisePolicyCheckerForTesting(std::move(mock_checker));
  EXPECT_EQ(service_->enterprise_policy_checker(), raw_checker);
}

}  // namespace ttc
