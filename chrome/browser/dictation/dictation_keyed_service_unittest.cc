// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/dictation/dictation_keyed_service.h"

#include <optional>
#include <string>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ref.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/dictation/callback_target.h"
#include "chrome/browser/dictation/dictation_context_fetcher.h"
#include "chrome/browser/dictation/dictation_keyed_service_factory.h"
#include "chrome/browser/dictation/dom_target.h"
#include "chrome/browser/dictation/fake_model_broker.h"
#include "chrome/browser/dictation/features.h"
#include "chrome/browser/dictation/listener_stream_provider.h"
#include "chrome/browser/dictation/metrics.h"
#include "chrome/browser/dictation/noop_session_ui.h"
#include "chrome/browser/dictation/reviewing_page_status_ui_controller.h"
#include "chrome/browser/dictation/scoped_global_hotkey.h"
#include "chrome/browser/dictation/session_ui.h"
#include "chrome/browser/dictation/session_ui_delegate.h"
#include "chrome/browser/dictation/stream_provider.h"
#include "chrome/browser/dictation/test_util.h"
#include "chrome/browser/optimization_guide/mock_optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service_factory.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/toasts/api/toast_id.h"
#include "chrome/browser/ui/toasts/test/mock_toast_controller.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/testing_profile.h"
#include "components/language/core/browser/pref_names.h"
#include "components/optimization_guide/core/model_execution/model_broker_client.h"
#include "components/optimization_guide/core/model_execution/on_device_features.h"
#include "components/optimization_guide/public/mojom/model_broker.mojom.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/browser/global_dom_node_id.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/test/back_forward_cache_util.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "extensions/browser/test_event_router.h"
#include "media/base/media_switches.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/dom/dom_node_id.h"
#include "ui/base/accelerators/accelerator.h"
#include "url/gurl.h"

namespace dictation {

class DictationKeyedServiceTest : public testing::Test {
 public:
  DictationKeyedServiceTest()
      : scoped_feature_list_(CreateEnablingFeatureList()),
        web_contents_(
            content::WebContentsTester::CreateTestWebContents(&profile_,
                                                              nullptr)),
        tab_weak_factory_(&tab_) {
    content::WebContentsTester::For(web_contents_.get())
        ->NavigateAndCommit(GURL("https://example.com/initial"));
    ON_CALL(tab_, GetWeakPtr())
        .WillByDefault(testing::Return(tab_weak_factory_.GetWeakPtr()));
    ON_CALL(tab_, GetContents())
        .WillByDefault(testing::Return(web_contents_.get()));
    ON_CALL(tab_, CanShowModalUI()).WillByDefault(testing::Return(true));
    ON_CALL(tab_, RegisterWillDetach(testing::_))
        .WillByDefault([this](tabs::TabInterface::WillDetach cb) {
          return tab_detach_callbacks_.Add(std::move(cb));
        });
    webui::SetTabInterface(web_contents_.get(), &tab_);
    profile_.GetPrefs()->SetBoolean(prefs::kPrefDictationOnboardingCompleted,
                                    true);
    extensions::CreateAndUseTestEventRouter(&profile_);
    // Go through the factory so that DictationKeyedService::Get() (used by
    // HotkeyManager) returns `service_`.
    DictationKeyedServiceFactory::GetInstance()->SetTestingFactory(
        &profile_, base::BindRepeating([](content::BrowserContext* context)
                                           -> std::unique_ptr<KeyedService> {
          return std::make_unique<MockDictationKeyedService>(
              Profile::FromBrowserContext(context));
        }));
    service_ = static_cast<MockDictationKeyedService*>(
        DictationKeyedService::Get(&profile_));
    CHECK(service_);
  }
  ~DictationKeyedServiceTest() override {
    // `service_` is owned by `profile_`, which outlives `tab_` and
    // `web_contents_`, so end any session that may refer to them.
    if (SessionController* const controller = service_->session_controller()) {
      controller->EndSessionSynchronously(DictationStreamEndTrigger::kTest);
    }
    webui::SetTabInterface(web_contents_.get(), nullptr);
  }

 protected:
  ui::Accelerator hotkey() { return GetDictationHotkeyFromPrefs(&profile_); }
  FakeGlobalAcceleratorListener& global_listener() {
    return service_->fake_global_listener();
  }
  // Null unless Dictation is listening and hotkeys are enabled.
  ScopedGlobalHotkey* global_hotkey() {
    HotkeyManager* manager = service_->hotkey_manager_for_testing();
    return manager ? manager->global_hotkey_for_testing() : nullptr;
  }
  void StartContextMenuSession() {
    service_->StartSessionForTesting(tab_, EmptyTarget(),
                                     DictationSessionEntryPoint::kContextMenu);
  }

  // Returns the ID of a node in the test page.
  content::GlobalDOMNodeId TargetInPage(int dom_node_id) {
    return content::GlobalDOMNodeId{
        web_contents_->GetPrimaryMainFrame()->GetWeakDocumentPtr(),
        blink::DOMNodeIdType(dom_node_id)};
  }

  // Ends the session as its close button does, and waits for it to end.
  void EndSessionFromUi() {
    SessionController* const controller = service_->session_controller();
    ASSERT_NE(controller, nullptr);
    controller->UiRequestEndSession();
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return !service_->session_controller(); }));
  }

  bool StartSessionAndGetReviewingPageStatus(tabs::TabInterface& tab) {
    service_->StartSessionForTesting(tab, EmptyTarget(),
                                     DictationSessionEntryPoint::kContextMenu);
    auto* controller = service_->session_controller();
    CHECK(controller);
    auto* mock_ui = static_cast<MockSessionUi*>(controller->ui_for_testing());
    CHECK(mock_ui);
    const bool shown = mock_ui->show_reviewing_page_status();
    service_->session_controller()->EndSessionSynchronously(
        DictationStreamEndTrigger::kTest);
    return shown;
  }

  std::unique_ptr<Target> MakeCallbackTarget(
      CallbackTarget::CommitCallback on_commit) {
    return std::make_unique<CallbackTarget>(&tab_, DictationUrlCategory::kGlic,
                                            std::move(on_commit),
                                            base::NullCallback());
  }

  SessionParams MakeHeadlessParams() {
    SessionParams params;
    params.entry_point = DictationSessionEntryPoint::kSelectionOverlay;
    params.ui_factory = base::BindLambdaForTesting(
        [this](tabs::TabInterface& tab,
               SessionUiDelegate& delegate) -> std::unique_ptr<SessionUi> {
          ++custom_ui_created_count_;
          return std::make_unique<NoopSessionUi>(tab, delegate);
        });
    return params;
  }

  int custom_ui_created_count_ = 0;

  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  TestingProfile profile_;
  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<content::WebContents> web_contents_;
  base::RepeatingCallbackList<void(tabs::TabInterface*,
                                   tabs::TabInterface::DetachReason)>
      tab_detach_callbacks_;
  tabs::MockTabInterface tab_;
  base::WeakPtrFactory<tabs::TabInterface> tab_weak_factory_;
  raw_ptr<MockDictationKeyedService> service_;
};

TEST_F(DictationKeyedServiceTest, StartSessionWithNullTarget) {
  ASSERT_EQ(service_->session_controller(), nullptr);
  service_->StartSessionForTesting(tab_, EmptyTarget(),
                                   DictationSessionEntryPoint::kContextMenu);
  EXPECT_NE(service_->session_controller(), nullptr);
}

TEST_F(DictationKeyedServiceTest, EndSessionRemovesController) {
  service_->StartSessionForTesting(tab_, EmptyTarget(),
                                   DictationSessionEntryPoint::kContextMenu);
  ASSERT_NE(service_->session_controller(), nullptr);
  service_->session_controller()->EndSessionSynchronously(
      DictationStreamEndTrigger::kTest);
  EXPECT_EQ(service_->session_controller(), nullptr);
}

TEST_F(DictationKeyedServiceTest,
       RecordsMetricsOnInitializationAndStartSession) {
  base::HistogramTester histogram_tester;

  auto service = std::make_unique<MockDictationKeyedService>(&profile_);
  histogram_tester.ExpectUniqueSample(kIsEnabledOnProfileInitHistogramName,
                                      true, 1);

  service->StartSessionForTesting(tab_, EmptyTarget(),
                                  DictationSessionEntryPoint::kContextMenu);
  histogram_tester.ExpectUniqueSample(kSessionStartSourceHistogramName,
                                      DictationSessionEntryPoint::kContextMenu,
                                      1);
  histogram_tester.ExpectUniqueSample(
      kStreamStartTriggerHistogramName,
      DictationStreamStartTrigger::kSessionStart, 1);
}

TEST_F(DictationKeyedServiceTest, UpdateAudioLevelPropagatesToController) {
  service_->StartSessionForTesting(tab_, EmptyTargetId(),
                                   DictationSessionEntryPoint::kContextMenu);
  auto* controller = service_->session_controller();
  ASSERT_NE(controller, nullptr);

  auto* mock_ui = static_cast<MockSessionUi*>(controller->ui_for_testing());
  ASSERT_NE(mock_ui, nullptr);

  EXPECT_CALL(*mock_ui, UpdateAudioLevel(0.5f));
  service_->UpdateAudioLevel(0.5f);
}

TEST_F(DictationKeyedServiceTest, HotkeyIgnoredIfNoActiveBrowser) {
  ASSERT_EQ(service_->session_controller(), nullptr);
  service_->ToggleHotkeyHandler();
  EXPECT_EQ(service_->session_controller(), nullptr);
}

TEST_F(DictationKeyedServiceTest, HotkeyManagerLifecycle) {
  EXPECT_NE(service_->hotkey_manager_for_testing(), nullptr);

  profile_.GetPrefs()->SetInteger(prefs::kVoiceTypingSettings, 2);
  EXPECT_EQ(service_->hotkey_manager_for_testing(), nullptr);

  profile_.GetPrefs()->SetInteger(prefs::kVoiceTypingSettings, 0);
  EXPECT_NE(service_->hotkey_manager_for_testing(), nullptr);
}

TEST_F(DictationKeyedServiceTest, ShouldShowSettingsPage) {
  EXPECT_TRUE(service_->ShouldShowSettingsPage());

  profile_.GetPrefs()->SetBoolean(prefs::kPrefDictationOnboardingCompleted,
                                  false);
  EXPECT_FALSE(service_->ShouldShowSettingsPage());
  EXPECT_TRUE(service_->ShouldShowContextMenuItem());

  profile_.GetPrefs()->SetBoolean(prefs::kPrefDictationOnboardingCompleted,
                                  true);
  EXPECT_TRUE(service_->ShouldShowSettingsPage());

  profile_.GetPrefs()->SetInteger(prefs::kVoiceTypingSettings, 2);
  EXPECT_FALSE(service_->ShouldShowSettingsPage());
}

TEST_F(DictationKeyedServiceTest, GlobalHotkeyRegisteredOnlyWhileListening) {
  EXPECT_EQ(global_hotkey(), nullptr);
  EXPECT_FALSE(global_listener().IsListeningFor(hotkey()));

  StartContextMenuSession();
  SessionController* controller = service_->session_controller();
  ASSERT_NE(controller, nullptr);
  ASSERT_EQ(controller->GetState(), SessionState::kStreamInitializing);
  ASSERT_NE(global_hotkey(), nullptr);
  EXPECT_TRUE(global_hotkey()->is_registered());
  EXPECT_TRUE(global_listener().IsListeningFor(hotkey()));

  controller->FinalizeAndShutdown(DictationStreamEndTrigger::kTest);
  EXPECT_EQ(controller->GetState(), SessionState::kFinalizing);
  EXPECT_EQ(global_hotkey(), nullptr);
  EXPECT_FALSE(global_listener().IsListeningFor(hotkey()));
}

TEST_F(DictationKeyedServiceTest,
       GlobalHotkeyUnregisteredWhenSessionEndsWhileListening) {
  StartContextMenuSession();
  ASSERT_TRUE(global_listener().IsListeningFor(hotkey()));

  service_->session_controller()->HostTabDidClose();
  ASSERT_EQ(service_->session_controller(), nullptr);
  EXPECT_EQ(global_hotkey(), nullptr);
  EXPECT_FALSE(global_listener().IsListeningFor(hotkey()));
}

TEST_F(DictationKeyedServiceTest, GlobalHotkeyUnregisteredOnPolicyDisable) {
  StartContextMenuSession();
  ASSERT_TRUE(global_listener().IsListeningFor(hotkey()));

  profile_.GetPrefs()->SetInteger(prefs::kVoiceTypingSettings, 2);
  EXPECT_EQ(global_hotkey(), nullptr);
  EXPECT_FALSE(global_listener().IsListeningFor(hotkey()));
}

TEST_F(DictationKeyedServiceTest, GlobalHotkeyPressEndsStream) {
  StartContextMenuSession();
  SessionController* controller = service_->session_controller();
  ASSERT_NE(controller, nullptr);
  ASSERT_NE(controller->attached_stream_provider(), nullptr);

  // No browser window is active in this test, so the press must only stop
  // the stream (and never start a new one).
  EXPECT_CALL(*service_, ToggleHotkeyHandler()).Times(0);
  global_listener().Press(hotkey());
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return !controller->attached_stream_provider(); }));

  EXPECT_EQ(controller->attached_stream_provider(), nullptr);
  EXPECT_EQ(controller->GetState(), SessionState::kFinalizing);
  EXPECT_EQ(global_hotkey(), nullptr);
  EXPECT_FALSE(global_listener().IsListeningFor(hotkey()));
}

TEST_F(DictationKeyedServiceTest, TabChangedCallbackNotified) {
  int callback_count = 0;
  base::CallbackListSubscription subscription =
      service_->AddDictationTabChangedCallback(base::BindLambdaForTesting(
          [&callback_count](tabs::TabInterface* tab) { callback_count++; }));

  EXPECT_EQ(callback_count, 1);
  EXPECT_EQ(service_->GetActiveDictationTab(), nullptr);

  service_->StartSessionForTesting(tab_, EmptyTarget(),
                                   DictationSessionEntryPoint::kContextMenu);
  EXPECT_EQ(callback_count, 2);
  EXPECT_EQ(service_->GetActiveDictationTab(), &tab_);

  service_->session_controller()->EndSessionSynchronously(
      DictationStreamEndTrigger::kTest);
  EXPECT_EQ(callback_count, 3);
  EXPECT_EQ(service_->GetActiveDictationTab(), nullptr);
}

TEST_F(DictationKeyedServiceTest, UiSuppressingTabIndicatorSkipsTabCallbacks) {
  service_->set_ui_policy(/*show_tab_indicator=*/false,
                          /*register_global_hotkey=*/true);

  int callback_count = 0;
  base::CallbackListSubscription subscription =
      service_->AddDictationTabChangedCallback(base::BindLambdaForTesting(
          [&callback_count](tabs::TabInterface* tab) { callback_count++; }));

  EXPECT_EQ(callback_count, 1);
  EXPECT_EQ(service_->GetActiveDictationTab(), nullptr);

  StartContextMenuSession();
  ASSERT_NE(service_->session_controller(), nullptr);
  EXPECT_EQ(callback_count, 1);
  EXPECT_EQ(service_->GetActiveDictationTab(), nullptr);

  service_->session_controller()->EndSessionSynchronously(
      DictationStreamEndTrigger::kTest);
  EXPECT_EQ(callback_count, 1);
  EXPECT_EQ(service_->GetActiveDictationTab(), nullptr);
}

TEST_F(DictationKeyedServiceTest,
       UiSuppressingGlobalHotkeyDoesNotRegisterGlobalHotkey) {
  service_->set_ui_policy(/*show_tab_indicator=*/true,
                          /*register_global_hotkey=*/false);

  StartContextMenuSession();
  SessionController* controller = service_->session_controller();
  ASSERT_NE(controller, nullptr);
  ASSERT_EQ(controller->GetState(), SessionState::kStreamInitializing);
  EXPECT_EQ(global_hotkey(), nullptr);
  EXPECT_FALSE(global_listener().IsListeningFor(hotkey()));

  // Transitioning into kTranscribing must also keep the global hotkey
  // unregistered.
  auto* stream_provider =
      static_cast<MockStreamProvider*>(controller->attached_stream_provider());
  ASSERT_NE(stream_provider, nullptr);
  ON_CALL(*stream_provider, GetState())
      .WillByDefault(
          testing::Return(StreamProvider::StreamState::kTranscribing));
  controller->DidUpdateStreamProviderState(
      *stream_provider, StreamProvider::StreamState::kInitializing);
  ASSERT_EQ(controller->GetState(), SessionState::kTranscribing);
  EXPECT_EQ(global_hotkey(), nullptr);
  EXPECT_FALSE(global_listener().IsListeningFor(hotkey()));

  // Triggering a hotkey update via shortcut pref change while the session is
  // listening must still keep the global hotkey unregistered.
  profile_.GetPrefs()->SetString(prefs::kVoiceTypingHotkey, "Alt+Shift+D");
  EXPECT_EQ(global_hotkey(), nullptr);
  EXPECT_FALSE(global_listener().IsListeningFor(hotkey()));
}

TEST_F(DictationKeyedServiceTest, SessionEndedCallbackNotifiedWithTarget) {
  std::vector<blink::DOMNodeIdType> targets;
  base::CallbackListSubscription subscription =
      service_->AddSessionEndedCallback(base::BindLambdaForTesting(
          [&targets](const content::GlobalDOMNodeId& target) {
            targets.push_back(target.target_element_dom_id);
          }));

  service_->StartSessionForTesting(tab_, TargetDetails(TargetInPage(1)),
                                   DictationSessionEntryPoint::kContextMenu);
  // Stopping dictation isn't enough; the session must end.
  service_->session_controller()->EndDictationStream(
      DictationStreamEndTrigger::kTest);
  EXPECT_TRUE(targets.empty());

  // Reported when the session ends, with the field it was invoked on.
  EndSessionFromUi();
  EXPECT_THAT(targets, testing::ElementsAre(blink::DOMNodeIdType(1)));

  // Every session counts, whether or not it inserted text.
  service_->StartSessionForTesting(tab_, TargetDetails(TargetInPage(2)),
                                   DictationSessionEntryPoint::kContextMenu);
  EndSessionFromUi();
  EXPECT_THAT(targets, testing::ElementsAre(blink::DOMNodeIdType(1),
                                            blink::DOMNodeIdType(2)));
}

TEST_F(DictationKeyedServiceTest,
       SessionEndedCallbackNotifiedWhenServiceEndsSession) {
  int callback_count = 0;
  base::CallbackListSubscription subscription =
      service_->AddSessionEndedCallback(base::BindLambdaForTesting(
          [&callback_count](const content::GlobalDOMNodeId&) {
            ++callback_count;
          }));

  // Disabling Dictation by policy makes the service end the session, which
  // goes through the controller like any other session end.
  service_->StartSessionForTesting(tab_, TargetDetails(TargetInPage(1)),
                                   DictationSessionEntryPoint::kContextMenu);
  profile_.GetPrefs()->SetInteger(prefs::kVoiceTypingSettings, 2);
  EXPECT_EQ(service_->session_controller(), nullptr);
  EXPECT_EQ(callback_count, 1);
}

TEST_F(DictationKeyedServiceTest, SessionEndedCallbackNotifiedWithoutDocument) {
  int callback_count = 0;
  base::CallbackListSubscription subscription =
      service_->AddSessionEndedCallback(base::BindLambdaForTesting(
          [&callback_count](const content::GlobalDOMNodeId&) {
            ++callback_count;
          }));

  service_->StartSessionForTesting(tab_, TargetDetails(TargetInPage(1)),
                                   DictationSessionEntryPoint::kContextMenu);
  // Navigating away destroys the target's document, as long as it isn't kept
  // in the back/forward cache, and ends the session. Listeners are still told,
  // and decide what to do with a target whose page is gone.
  content::DisableBackForwardCacheForTesting(
      web_contents_.get(), content::BackForwardCache::TEST_REQUIRES_NO_CACHING);
  content::WebContentsTester::For(web_contents_.get())
      ->NavigateAndCommit(GURL("https://other.example/"));
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !service_->session_controller(); }));
  EXPECT_EQ(callback_count, 1);
}

TEST_F(DictationKeyedServiceTest,
       ReviewingPageStatusExpiresAfter60MinutesOnSameDocument) {
  // First invocation on the open document shows the disclaimer.
  EXPECT_TRUE(StartSessionAndGetReviewingPageStatus(tab_));

  // Subsequent invocation before 60 minutes have elapsed is suppressed and
  // does not reset the 60-minute expiration timer.
  task_environment_.FastForwardBy(base::Minutes(20));
  EXPECT_FALSE(StartSessionAndGetReviewingPageStatus(tab_));

  // Once the 60-minute cooldown has elapsed with the same page left open,
  // the disclaimer is shown again and starts a new 60-minute cooldown.
  task_environment_.FastForwardBy(
      ReviewingPageStatusUiController::kCooldownPeriod - base::Minutes(20));
  EXPECT_TRUE(StartSessionAndGetReviewingPageStatus(tab_));
  EXPECT_FALSE(StartSessionAndGetReviewingPageStatus(tab_));
}

TEST_F(DictationKeyedServiceTest,
       ReviewingPageStatusShownOnCrossDocumentButNotSameDocumentNavigation) {
  EXPECT_TRUE(StartSessionAndGetReviewingPageStatus(tab_));

  // A same-document navigation (e.g. fragment change or SPA pushState) keeps
  // the same content::Page, so the PageUserData flag suppresses the disclaimer.
  content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://example.com/initial#section"),
      web_contents_->GetPrimaryMainFrame())
      ->CommitSameDocument();
  EXPECT_FALSE(StartSessionAndGetReviewingPageStatus(tab_));

  // A cross-document navigation creates a new content::Page, so the disclaimer
  // is shown immediately.
  content::WebContentsTester::For(web_contents_.get())
      ->NavigateAndCommit(GURL("https://example.com/new-page"));
  EXPECT_TRUE(StartSessionAndGetReviewingPageStatus(tab_));
}

TEST_F(DictationKeyedServiceTest,
       ReviewingPageStatusTrackedIndependentlyPerDocument) {
  std::unique_ptr<content::WebContents> web_contents_2 =
      content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
  content::WebContentsTester::For(web_contents_2.get())
      ->NavigateAndCommit(GURL("https://example.com/initial"));

  tabs::MockTabInterface tab_2;
  base::WeakPtrFactory<tabs::TabInterface> tab_2_weak_factory(&tab_2);
  ON_CALL(tab_2, GetWeakPtr())
      .WillByDefault(testing::Return(tab_2_weak_factory.GetWeakPtr()));
  ON_CALL(tab_2, GetContents())
      .WillByDefault(testing::Return(web_contents_2.get()));

  // First invocation in Tab 1 on https://example.com/initial shows the
  // disclaimer and puts Tab 1's document on cooldown.
  EXPECT_TRUE(StartSessionAndGetReviewingPageStatus(tab_));

  // Opening a second tab to the same URL (https://example.com/initial) is a
  // separate document instance, so the disclaimer is shown there too.
  task_environment_.FastForwardBy(base::Minutes(5));
  EXPECT_TRUE(StartSessionAndGetReviewingPageStatus(tab_2));

  // Subsequent invocation in Tab 2 within its 60-minute cooldown is suppressed.
  EXPECT_FALSE(StartSessionAndGetReviewingPageStatus(tab_2));

  // After 55 more minutes (60 minutes total for Tab 1, 55 minutes for Tab 2),
  // Tab 1's cooldown has expired while Tab 2's cooldown is still active.
  task_environment_.FastForwardBy(
      ReviewingPageStatusUiController::kCooldownPeriod - base::Minutes(5));
  EXPECT_TRUE(StartSessionAndGetReviewingPageStatus(tab_));
  EXPECT_FALSE(StartSessionAndGetReviewingPageStatus(tab_2));
}

TEST_F(DictationKeyedServiceTest,
       TriggerSessionWithCallbackTargetCompletesWithLatestTranscript) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;
  service_->set_use_real_stream_provider(true);

  int tab_changed_count = 0;
  base::CallbackListSubscription tab_sub =
      service_->AddDictationTabChangedCallback(base::BindLambdaForTesting(
          [&](tabs::TabInterface*) { ++tab_changed_count; }));
  ASSERT_EQ(tab_changed_count, 1);

  int session_ended_count = 0;
  base::CallbackListSubscription ended_sub =
      service_->AddSessionEndedCallback(base::BindLambdaForTesting(
          [&](const content::GlobalDOMNodeId&) { ++session_ended_count; }));

  std::optional<std::u16string> completed_transcript;
  base::WeakPtr<SessionController> controller = service_->TriggerSession(
      MakeCallbackTarget(
          base::BindLambdaForTesting([&](std::u16string transcript) {
            completed_transcript = std::move(transcript);
          })),
      MakeHeadlessParams());
  ASSERT_TRUE(controller);
  EXPECT_EQ(custom_ui_created_count_, 1);
  EXPECT_EQ(service_->GetActiveDictationTab(), nullptr);
  // NoopSessionUi returns false for ShouldShowTabIndicator() and
  // ShouldRegisterGlobalHotkey().
  EXPECT_EQ(tab_changed_count, 1);
  EXPECT_EQ(global_hotkey(), nullptr);
  EXPECT_FALSE(global_listener().IsListeningFor(hotkey()));

  histogram_tester.ExpectUniqueSample(
      kSessionStartSourceHistogramName,
      DictationSessionEntryPoint::kSelectionOverlay, 1);
  histogram_tester.ExpectUniqueSample(kSessionUrlCategoryHistogramName,
                                      DictationUrlCategory::kGlic, 1);
  EXPECT_EQ(
      user_action_tester.GetActionCount(kSelectionOverlayInvocationActionName),
      1);

  StreamProvider* provider = controller->attached_stream_provider();
  ASSERT_NE(provider, nullptr);

  provider->OnStreamStateChanged(StreamProvider::StreamState::kTranscribing,
                                 StreamErrorReason::kNone);
  provider->OnTranscriptionUpdated("hel", /*is_final=*/false);
  provider->OnTranscriptionUpdated("hello", /*is_final=*/false);
  EXPECT_FALSE(completed_transcript.has_value());

  controller->FinalizeAndShutdown(DictationStreamEndTrigger::kTest);
  EXPECT_EQ(controller->GetState(), SessionState::kFinalizing);

  provider->OnTranscriptionUpdated("hello world", /*is_final=*/true);
  provider->OnStreamStateChanged(StreamProvider::StreamState::kComplete,
                                 StreamErrorReason::kNone);

  EXPECT_EQ(completed_transcript, u"hello world");
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return service_->session_controller() == nullptr; }));
  EXPECT_FALSE(controller);
  EXPECT_EQ(tab_changed_count, 1);
  // No DOM target was set, so DOM-target session-ended listeners aren't fired.
  EXPECT_EQ(session_ended_count, 0);
}

TEST_F(DictationKeyedServiceTest,
       TriggerSessionWithCallbackTargetCancelDiscardsTranscription) {
  service_->set_use_real_stream_provider(true);
  bool completed = false;

  base::WeakPtr<SessionController> controller =
      service_->TriggerSession(MakeCallbackTarget(base::BindLambdaForTesting(
                                   [&](std::u16string) { completed = true; })),
                               MakeHeadlessParams());
  ASSERT_TRUE(controller);

  StreamProvider* provider = controller->attached_stream_provider();
  ASSERT_NE(provider, nullptr);
  provider->OnTranscriptionUpdated("draft", /*is_final=*/false);

  controller->EndSessionSynchronously(DictationStreamEndTrigger::kTest);
  EXPECT_FALSE(controller);
  EXPECT_EQ(service_->session_controller(), nullptr);
  EXPECT_FALSE(completed);
}

TEST_F(DictationKeyedServiceTest,
       TriggerSessionWithCallbackTargetFailedEndsSession) {
  service_->set_use_real_stream_provider(true);
  bool completed = false;
  base::test::TestFuture<void> ended_future;

  base::WeakPtr<SessionController> controller =
      service_->TriggerSession(MakeCallbackTarget(base::BindLambdaForTesting(
                                   [&](std::u16string) { completed = true; })),
                               MakeHeadlessParams());
  ASSERT_TRUE(controller);

  base::CallbackListSubscription state_sub =
      controller->AddSessionStateChangedCallback(
          base::BindLambdaForTesting([&](SessionState state) {
            if (state == SessionState::kEnded) {
              ended_future.SetValue();
            }
          }));

  StreamProvider* provider = controller->attached_stream_provider();
  ASSERT_NE(provider, nullptr);
  provider->OnStreamStateChanged(StreamProvider::StreamState::kFailed,
                                 StreamErrorReason::kNoMicrophone);

  ASSERT_TRUE(ended_future.Wait());
  EXPECT_FALSE(completed);
  EXPECT_FALSE(controller);
  EXPECT_EQ(service_->session_controller(), nullptr);
}

TEST_F(DictationKeyedServiceTest,
       TriggerSessionPreemptionBetweenUiTypesAndPolicyDisable) {
  service_->set_use_real_stream_provider(true);

  // Start a default bubble session, then preempt with a custom UI session on
  // the same tab.
  StartContextMenuSession();
  ASSERT_NE(service_->session_controller(), nullptr);
  EXPECT_EQ(custom_ui_created_count_, 0);
  EXPECT_EQ(service_->GetActiveDictationTab(), &tab_);

  bool first_ended = false;
  base::WeakPtr<SessionController> first = service_->TriggerSession(
      MakeCallbackTarget(base::DoNothing()), MakeHeadlessParams());
  ASSERT_TRUE(first);
  EXPECT_EQ(custom_ui_created_count_, 1);
  EXPECT_EQ(service_->GetActiveDictationTab(), nullptr);

  base::CallbackListSubscription first_sub =
      first->AddSessionStateChangedCallback(
          base::BindLambdaForTesting([&](SessionState state) {
            if (state == SessionState::kEnded) {
              first_ended = true;
            }
          }));

  // Starting a second custom-UI session ends the first.
  bool second_ended = false;
  base::WeakPtr<SessionController> second = service_->TriggerSession(
      MakeCallbackTarget(base::DoNothing()), MakeHeadlessParams());
  ASSERT_TRUE(second);
  EXPECT_TRUE(first_ended);
  EXPECT_FALSE(first);

  base::CallbackListSubscription second_sub =
      second->AddSessionStateChangedCallback(
          base::BindLambdaForTesting([&](SessionState state) {
            if (state == SessionState::kEnded) {
              second_ended = true;
            }
          }));

  // Triggering a standard bubble session on the same tab ends the custom UI
  // session and recreates the default UI (never reusing NoopSessionUi).
  SessionParams bubble_params;
  bubble_params.entry_point = DictationSessionEntryPoint::kContextMenu;
  base::WeakPtr<SessionController> bubble = service_->TriggerSession(
      std::make_unique<DomTarget>(TargetDetails(TargetInPage(1)),
                                  /*show_partials=*/false),
      std::move(bubble_params));
  ASSERT_TRUE(bubble);
  EXPECT_TRUE(second_ended);
  EXPECT_FALSE(second);
  EXPECT_EQ(custom_ui_created_count_, 2);
  EXPECT_EQ(service_->GetActiveDictationTab(), &tab_);

  // Policy disable ends an active custom-UI session and blocks new ones.
  bool third_ended = false;
  base::WeakPtr<SessionController> third = service_->TriggerSession(
      MakeCallbackTarget(base::DoNothing()), MakeHeadlessParams());
  ASSERT_TRUE(third);
  base::CallbackListSubscription third_sub =
      third->AddSessionStateChangedCallback(
          base::BindLambdaForTesting([&](SessionState state) {
            if (state == SessionState::kEnded) {
              third_ended = true;
            }
          }));

  profile_.GetPrefs()->SetInteger(prefs::kVoiceTypingSettings, 2);
  EXPECT_TRUE(third_ended);
  EXPECT_FALSE(third);
  EXPECT_EQ(service_->session_controller(), nullptr);

  EXPECT_FALSE(service_->TriggerSession(MakeCallbackTarget(base::DoNothing()),
                                        MakeHeadlessParams()));
}

TEST_F(DictationKeyedServiceTest,
       CallbackTargetSkipsPageContextAndDeliversRaw) {
  service_->set_use_real_stream_provider(true);
  std::optional<std::u16string> committed;

  base::WeakPtr<SessionController> controller = service_->TriggerSession(
      MakeCallbackTarget(base::BindLambdaForTesting(
          [&](std::u16string text) { committed = std::move(text); })),
      MakeHeadlessParams());
  ASSERT_TRUE(controller);
  StreamProvider* provider = controller->attached_stream_provider();
  ASSERT_NE(provider, nullptr);
  Target* target = provider->GetTarget();
  ASSERT_NE(target, nullptr);
  EXPECT_EQ(target->AsDomTarget(), nullptr);
  EXPECT_EQ(target->CreateContextFetcher(), nullptr);

  // CallbackTarget does not apply DOM transcription formatting, so the trailing
  // period is expected to be preserved verbatim.
  provider->OnTranscriptionUpdated("raw text.", /*is_final=*/true);
  provider->OnStreamStateChanged(StreamProvider::StreamState::kComplete,
                                 StreamErrorReason::kNone);
  EXPECT_EQ(committed, u"raw text.");
}

TEST_F(DictationKeyedServiceTest,
       TriggerSessionWithCustomSessionUiReceivesAudioLevelAndErrors) {
  class RecordingSessionUi final : public NoopSessionUi {
   public:
    RecordingSessionUi(tabs::TabInterface& tab,
                       SessionUiDelegate& delegate,
                       std::vector<float>& levels,
                       std::vector<StreamErrorReason>& errors)
        : NoopSessionUi(tab, delegate), levels_(levels), errors_(errors) {}
    ~RecordingSessionUi() override = default;

    void UpdateAudioLevel(float audio_level) override {
      levels_->push_back(audio_level);
    }
    void OnError(StreamType stream_type, StreamErrorReason reason) override {
      errors_->push_back(reason);
    }

   private:
    const raw_ref<std::vector<float>> levels_;
    const raw_ref<std::vector<StreamErrorReason>> errors_;
  };

  service_->set_use_real_stream_provider(true);
  std::vector<float> audio_levels;
  std::vector<StreamErrorReason> error_reasons;

  SessionParams params = MakeHeadlessParams();
  params.ui_factory = base::BindLambdaForTesting(
      [&](tabs::TabInterface& tab,
          SessionUiDelegate& delegate) -> std::unique_ptr<SessionUi> {
        return std::make_unique<RecordingSessionUi>(tab, delegate, audio_levels,
                                                    error_reasons);
      });

  base::WeakPtr<SessionController> controller = service_->TriggerSession(
      MakeCallbackTarget(base::DoNothing()), std::move(params));
  ASSERT_TRUE(controller);
  EXPECT_EQ(service_->GetActiveDictationTab(), nullptr);
  EXPECT_FALSE(global_listener().IsListeningFor(hotkey()));

  service_->UpdateAudioLevel(0.25f);
  service_->UpdateAudioLevel(0.75f);
  EXPECT_THAT(audio_levels, testing::ElementsAre(0.25f, 0.75f));

  StreamProvider* provider = controller->attached_stream_provider();
  ASSERT_NE(provider, nullptr);
  provider->OnStreamStateChanged(StreamProvider::StreamState::kFailed,
                                 StreamErrorReason::kNoMicrophone);
  EXPECT_THAT(error_reasons,
              testing::ElementsAre(StreamErrorReason::kNoMicrophone));
  controller->EndSessionSynchronously(DictationStreamEndTrigger::kTest);
  EXPECT_FALSE(controller);
}

TEST_F(DictationKeyedServiceTest,
       TriggerSessionFailsClosedWhenOnboardingIncompleteAndModalUiUnavailable) {
  profile_.GetPrefs()->SetBoolean(prefs::kPrefDictationOnboardingCompleted,
                                  false);
  ON_CALL(tab_, CanShowModalUI()).WillByDefault(testing::Return(false));

  bool committed = false;
  base::WeakPtr<SessionController> controller =
      service_->TriggerSession(MakeCallbackTarget(base::BindLambdaForTesting(
                                   [&](std::u16string) { committed = true; })),
                               MakeHeadlessParams());
  EXPECT_FALSE(controller);
  EXPECT_EQ(service_->session_controller(), nullptr);
  EXPECT_FALSE(committed);
}

TEST_F(DictationKeyedServiceTest, NoopSessionUiEndsSessionOnTabDelete) {
  base::WeakPtr<SessionController> controller = service_->TriggerSession(
      MakeCallbackTarget(base::DoNothing()), MakeHeadlessParams());
  ASSERT_TRUE(controller);

  // Non-delete detach (e.g. moving tab between windows) keeps session alive.
  tab_detach_callbacks_.Notify(
      &tab_, tabs::TabInterface::DetachReason::kInsertIntoOtherWindow);
  EXPECT_TRUE(controller);
  EXPECT_NE(service_->session_controller(), nullptr);

  // Tab delete ends session synchronously.
  tab_detach_callbacks_.Notify(&tab_,
                               tabs::TabInterface::DetachReason::kDelete);
  EXPECT_FALSE(controller);
  EXPECT_EQ(service_->session_controller(), nullptr);
}

TEST_F(DictationKeyedServiceTest, AvailabilityChangedCallbackNotified) {
  std::vector<bool> notifications;
  base::CallbackListSubscription subscription =
      service_->AddAvailabilityChangedCallback(base::BindLambdaForTesting(
          [&](bool available) { notifications.push_back(available); }));

  EXPECT_TRUE(notifications.empty());

  // Disable via policy: true -> false.
  profile_.GetPrefs()->SetInteger(prefs::kVoiceTypingSettings, 2);
  // Redundant connector install while disabled must not re-notify.
  service_->DidInstallConnector();
  // Re-enable via policy: false -> true.
  profile_.GetPrefs()->SetInteger(prefs::kVoiceTypingSettings, 0);
  // Switching between enabled policy values (0 -> 1) or redundant connector
  // install while already ready must not re-notify.
  profile_.GetPrefs()->SetInteger(prefs::kVoiceTypingSettings, 1);
  service_->DidInstallConnector();

  EXPECT_THAT(notifications, testing::ElementsAre(false, true));
}

TEST_F(DictationKeyedServiceTest,
       TriggerSessionPreemptionRecordsAutoDoneAndPreemptsSelectionOverlay) {
  service_->set_use_real_stream_provider(true);
  base::HistogramTester histogram_tester;

  // Start a kSelectionOverlay session without a custom ui_factory.
  service_->StartSessionForTesting(
      tab_, EmptyTarget(), DictationSessionEntryPoint::kSelectionOverlay);
  base::WeakPtr<SessionController> overlay_session =
      service_->session_controller()->GetWeakPtr();
  ASSERT_TRUE(overlay_session);

  // Triggering a standard DOM session must preempt the selection-overlay
  // session (even without ui_factory) and end its stream with
  // kNewSessionTriggered (recording kAutoDone, not kAutoCancelled).
  SessionParams dom_params;
  dom_params.entry_point = DictationSessionEntryPoint::kContextMenu;
  base::WeakPtr<SessionController> dom_session = service_->TriggerSession(
      std::make_unique<DomTarget>(TargetDetails(TargetInPage(1)),
                                  /*show_partials=*/false),
      std::move(dom_params));
  EXPECT_FALSE(overlay_session);
  ASSERT_TRUE(dom_session);

  histogram_tester.ExpectUniqueSample(kStreamExitReasonHistogramName,
                                      DictationStreamExitStatus::kAutoDone, 1);
}

namespace {

class DictationKeyedServiceOnDeviceTriggerTest : public testing::Test {
 public:
  DictationKeyedServiceOnDeviceTriggerTest() : tab_weak_factory_(&tab_) {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {{kDictation,
          {{"use_component_extension", "false"},
           {"auto_session_end_delay", "0ms"}}},
         {kDictationOnDeviceSetting, {}},
         {media::kOnDeviceWebSpeechSmallExpertModel, {}}},
        {});

    TestingProfile::Builder builder;
    builder.AddTestingFactory(
        OptimizationGuideKeyedServiceFactory::GetInstance(),
        base::BindRepeating(
            [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
              return std::make_unique<
                  testing::NiceMock<MockOptimizationGuideKeyedService>>();
            }));
    builder.AddTestingFactory(
        DictationKeyedServiceFactory::GetInstance(),
        base::BindRepeating([](content::BrowserContext* context)
                                -> std::unique_ptr<KeyedService> {
          return std::make_unique<testing::NiceMock<MockDictationKeyedService>>(
              Profile::FromBrowserContext(context));
        }));
    profile_ = builder.Build();
    profile_->GetPrefs()->SetString(language::prefs::kAcceptLanguages,
                                    "en-US,en");
    mock_opt_guide_ = static_cast<MockOptimizationGuideKeyedService*>(
        OptimizationGuideKeyedServiceFactory::GetForProfile(profile_.get()));
    service_ = static_cast<MockDictationKeyedService*>(
        DictationKeyedService::Get(profile_.get()));
    CHECK(mock_opt_guide_);
    CHECK(service_);

    web_contents_ = content::WebContentsTester::CreateTestWebContents(
        profile_.get(), nullptr);
    content::WebContentsTester::For(web_contents_.get())
        ->NavigateAndCommit(GURL("https://example.com/initial"));
    ON_CALL(tab_, GetWeakPtr())
        .WillByDefault(testing::Return(tab_weak_factory_.GetWeakPtr()));
    ON_CALL(tab_, GetContents())
        .WillByDefault(testing::Return(web_contents_.get()));
    ON_CALL(tab_, GetBrowserWindowInterface())
        .WillByDefault(testing::Return(&mock_browser_));
    ON_CALL(tab_, CanShowModalUI()).WillByDefault(testing::Return(true));
    ON_CALL(tab_, RegisterWillDetach(testing::_))
        .WillByDefault([this](tabs::TabInterface::WillDetach cb) {
          return tab_detach_callbacks_.Add(std::move(cb));
        });
    webui::SetTabInterface(web_contents_.get(), &tab_);

    profile_->GetPrefs()->SetBoolean(prefs::kPrefDictationOnboardingCompleted,
                                     true);
    extensions::CreateAndUseTestEventRouter(profile_.get());
  }

  ~DictationKeyedServiceOnDeviceTriggerTest() override {
    if (SessionController* const controller = service_->session_controller()) {
      controller->EndSessionSynchronously(DictationStreamEndTrigger::kTest);
    }
    webui::SetTabInterface(web_contents_.get(), nullptr);
    service_ = nullptr;
    mock_opt_guide_ = nullptr;
    web_contents_.reset();
    profile_.reset();
  }

 protected:
  void EnableOnDeviceAndSubscribe() {
    EXPECT_CALL(*mock_opt_guide_, CreateModelBrokerClient()).WillOnce([this]() {
      return std::make_unique<optimization_guide::ModelBrokerClient>(
          fake_broker_.BindAndPassRemote(), /*logger=*/nullptr);
    });
    profile_->GetPrefs()->SetBoolean(prefs::kVoiceTypingOnDeviceEnabled, true);
    CHECK(fake_broker_.WaitForSubscriber());
    CHECK(base::test::RunUntil(
        [this]() { return !fake_broker_.asset_requests().empty(); }));
    fake_broker_.ClearAssetRequests();
  }

  std::unique_ptr<DomTarget> MakeDomTarget() {
    return std::make_unique<DomTarget>(
        TargetDetails(content::GlobalDOMNodeId{
            web_contents_->GetPrimaryMainFrame()->GetWeakDocumentPtr(),
            blink::DOMNodeIdType(1)}),
        service_->ShouldShowPartials());
  }

  base::WeakPtr<SessionController> TriggerDomSession(
      SessionParams params = SessionParams()) {
    return service_->TriggerSession(MakeDomTarget(), std::move(params));
  }

  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<TestingProfile> profile_;
  raw_ptr<MockOptimizationGuideKeyedService> mock_opt_guide_;
  raw_ptr<MockDictationKeyedService> service_;
  std::unique_ptr<content::WebContents> web_contents_;
  tabs::MockTabInterface tab_;
  testing::NiceMock<MockBrowserWindowInterface> mock_browser_;
  testing::NiceMock<MockToastController> mock_toast_controller_{&mock_browser_};
  base::RepeatingCallbackList<void(tabs::TabInterface*,
                                   tabs::TabInterface::DetachReason)>
      tab_detach_callbacks_;
  base::WeakPtrFactory<tabs::TabInterface> tab_weak_factory_;
  FakeModelBroker fake_broker_;
};

TEST_F(DictationKeyedServiceOnDeviceTriggerTest,
       StartsSessionWhenModelAvailable) {
  EnableOnDeviceAndSubscribe();
  fake_broker_.SendAvailable();
  EXPECT_CALL(mock_toast_controller_, MaybeShowToast(testing::_)).Times(0);

  base::WeakPtr<SessionController> controller = TriggerDomSession();
  ASSERT_TRUE(controller);
  EXPECT_EQ(service_->session_controller(), controller.get());
}

TEST_F(DictationKeyedServiceOnDeviceTriggerTest,
       ShowsInitializingToastWhenBrokerStatePending) {
  EnableOnDeviceAndSubscribe();
  EXPECT_CALL(mock_toast_controller_,
              MaybeShowToast(
                  testing::Field(&ToastParams::toast_id,
                                 ToastId::kDictationOnDeviceModelInitializing)))
      .Times(1);

  EXPECT_FALSE(TriggerDomSession());
  EXPECT_EQ(service_->session_controller(), nullptr);
}

TEST_F(DictationKeyedServiceOnDeviceTriggerTest,
       ShowsDownloadingToastAndRequestsUserBlockingWhenPendingAssets) {
  EnableOnDeviceAndSubscribe();
  fake_broker_.SendUnavailable(
      optimization_guide::mojom::ModelUnavailableReason::kPendingAssets);
  EXPECT_CALL(
      mock_toast_controller_,
      MaybeShowToast(testing::Field(
          &ToastParams::toast_id, ToastId::kDictationOnDeviceModelDownloading)))
      .Times(1);

  EXPECT_FALSE(TriggerDomSession());
  EXPECT_EQ(service_->session_controller(), nullptr);

  ASSERT_TRUE(base::test::RunUntil(
      [this]() { return !fake_broker_.asset_requests().empty(); }));
  ASSERT_EQ(fake_broker_.asset_requests().size(), 1u);
  EXPECT_EQ(fake_broker_.asset_requests()[0].use_case,
            optimization_guide::ToUseCaseName(
                optimization_guide::mojom::OnDeviceFeature::
                    kSpeechRecognitionSmallExpertModel));
  EXPECT_EQ(fake_broker_.asset_requests()[0].priority,
            optimization_guide::mojom::AssetRequestPriority::kUserBlocking);
}

TEST_F(DictationKeyedServiceOnDeviceTriggerTest,
       ShowsDownloadingToastAndRequestsUserBlockingWhenPendingUsage) {
  EnableOnDeviceAndSubscribe();
  fake_broker_.SendUnavailable(
      optimization_guide::mojom::ModelUnavailableReason::kPendingUsage);
  EXPECT_CALL(
      mock_toast_controller_,
      MaybeShowToast(testing::Field(
          &ToastParams::toast_id, ToastId::kDictationOnDeviceModelDownloading)))
      .Times(1);

  EXPECT_FALSE(TriggerDomSession());
  EXPECT_EQ(service_->session_controller(), nullptr);

  ASSERT_TRUE(base::test::RunUntil(
      [this]() { return !fake_broker_.asset_requests().empty(); }));
  ASSERT_EQ(fake_broker_.asset_requests().size(), 1u);
  EXPECT_EQ(fake_broker_.asset_requests()[0].use_case,
            optimization_guide::ToUseCaseName(
                optimization_guide::mojom::OnDeviceFeature::
                    kSpeechRecognitionSmallExpertModel));
  EXPECT_EQ(fake_broker_.asset_requests()[0].priority,
            optimization_guide::mojom::AssetRequestPriority::kUserBlocking);
}

TEST_F(DictationKeyedServiceOnDeviceTriggerTest,
       ShowsUnsupportedToastWhenNotSupportedWithoutExtraRequest) {
  EnableOnDeviceAndSubscribe();
  fake_broker_.SendUnavailable(
      optimization_guide::mojom::ModelUnavailableReason::kNotSupported);
  EXPECT_CALL(
      mock_toast_controller_,
      MaybeShowToast(testing::Field(
          &ToastParams::toast_id, ToastId::kDictationOnDeviceModelUnsupported)))
      .Times(1);

  EXPECT_FALSE(TriggerDomSession());
  EXPECT_EQ(service_->session_controller(), nullptr);
  fake_broker_.FlushForTesting();
  EXPECT_TRUE(fake_broker_.asset_requests().empty());
}

TEST_F(DictationKeyedServiceOnDeviceTriggerTest,
       ShowsUnsupportedToastAndRequestsUserBlockingWhenTransientError) {
  EnableOnDeviceAndSubscribe();
  fake_broker_.SendUnavailable(
      optimization_guide::mojom::ModelUnavailableReason::kTransientError);
  EXPECT_CALL(
      mock_toast_controller_,
      MaybeShowToast(testing::Field(
          &ToastParams::toast_id, ToastId::kDictationOnDeviceModelUnsupported)))
      .Times(1);

  EXPECT_FALSE(TriggerDomSession());
  EXPECT_EQ(service_->session_controller(), nullptr);

  ASSERT_TRUE(base::test::RunUntil(
      [this]() { return !fake_broker_.asset_requests().empty(); }));
  ASSERT_EQ(fake_broker_.asset_requests().size(), 1u);
  EXPECT_EQ(fake_broker_.asset_requests()[0].priority,
            optimization_guide::mojom::AssetRequestPriority::kUserBlocking);
}

TEST_F(DictationKeyedServiceOnDeviceTriggerTest,
       ShowsUnsupportedToastWhenAcceptLanguageUnsupported) {
  EnableOnDeviceAndSubscribe();
  fake_broker_.SendAvailable();
  profile_->GetPrefs()->SetString(language::prefs::kAcceptLanguages,
                                  "sv-SE,en-US");
  EXPECT_CALL(
      mock_toast_controller_,
      MaybeShowToast(testing::Field(
          &ToastParams::toast_id, ToastId::kDictationOnDeviceModelUnsupported)))
      .Times(1);

  EXPECT_FALSE(TriggerDomSession());
  EXPECT_EQ(service_->session_controller(), nullptr);
}

TEST_F(DictationKeyedServiceOnDeviceTriggerTest,
       NotReadyEndsExistingActiveSession) {
  // Start a cloud session before enabling on-device dictation.
  ASSERT_TRUE(TriggerDomSession());
  ASSERT_NE(service_->session_controller(), nullptr);

  EnableOnDeviceAndSubscribe();
  fake_broker_.SendUnavailable(
      optimization_guide::mojom::ModelUnavailableReason::kPendingAssets);
  EXPECT_CALL(
      mock_toast_controller_,
      MaybeShowToast(testing::Field(
          &ToastParams::toast_id, ToastId::kDictationOnDeviceModelDownloading)))
      .Times(1);

  EXPECT_FALSE(TriggerDomSession());
  EXPECT_EQ(service_->session_controller(), nullptr);
}

TEST_F(DictationKeyedServiceOnDeviceTriggerTest,
       CustomUiFactorySuppressesToastWhenNotReady) {
  EnableOnDeviceAndSubscribe();
  fake_broker_.SendUnavailable(
      optimization_guide::mojom::ModelUnavailableReason::kPendingAssets);
  EXPECT_CALL(mock_toast_controller_, MaybeShowToast(testing::_)).Times(0);

  SessionParams params;
  params.entry_point = DictationSessionEntryPoint::kSelectionOverlay;
  params.ui_factory = base::BindRepeating(
      [](tabs::TabInterface& tab,
         SessionUiDelegate& delegate) -> std::unique_ptr<SessionUi> {
        return std::make_unique<NoopSessionUi>(tab, delegate);
      });
  EXPECT_FALSE(TriggerDomSession(std::move(params)));
  EXPECT_EQ(service_->session_controller(), nullptr);
}

TEST_F(DictationKeyedServiceOnDeviceTriggerTest,
       WebSpeechApiBackendParamIsGatedOnModelAvailability) {
  base::test::ScopedFeatureList backend_feature_list;
  backend_feature_list.InitAndEnableFeatureWithParameters(
      kDictation, {{"use_component_extension", "false"},
                   {"web_speech_api_backend", "true"}});
  EXPECT_CALL(*mock_opt_guide_, CreateModelBrokerClient()).WillOnce([this]() {
    return std::make_unique<optimization_guide::ModelBrokerClient>(
        fake_broker_.BindAndPassRemote(), /*logger=*/nullptr);
  });
  EXPECT_CALL(mock_toast_controller_,
              MaybeShowToast(
                  testing::Field(&ToastParams::toast_id,
                                 ToastId::kDictationOnDeviceModelInitializing)))
      .Times(1);

  EXPECT_FALSE(TriggerDomSession());
  EXPECT_EQ(service_->session_controller(), nullptr);

  fake_broker_.SendAvailable();
  EXPECT_CALL(mock_toast_controller_, MaybeShowToast(testing::_)).Times(0);
  ASSERT_TRUE(TriggerDomSession());
  EXPECT_NE(service_->session_controller(), nullptr);
}

TEST_F(DictationKeyedServiceOnDeviceTriggerTest,
       EvalModeBypassesOnDeviceAvailabilityCheck) {
  base::test::ScopedFeatureList eval_feature_list;
  eval_feature_list.InitAndEnableFeatureWithParameters(
      kDictation,
      {{"use_component_extension", "false"}, {"eval_mode", "true"}});
  EXPECT_CALL(*mock_opt_guide_, CreateModelBrokerClient()).Times(0);
  profile_->GetPrefs()->SetBoolean(prefs::kVoiceTypingOnDeviceEnabled, true);

  ASSERT_TRUE(TriggerDomSession());
  EXPECT_NE(service_->session_controller(), nullptr);
}

TEST_F(DictationKeyedServiceOnDeviceTriggerTest,
       TriggerSessionChecksOnboardingBeforeOnDeviceAvailability) {
  profile_->GetPrefs()->SetBoolean(prefs::kPrefDictationOnboardingCompleted,
                                   false);
  ON_CALL(tab_, CanShowModalUI()).WillByDefault(testing::Return(false));
  EnableOnDeviceAndSubscribe();
  fake_broker_.SendUnavailable(
      optimization_guide::mojom::ModelUnavailableReason::kPendingAssets);
  EXPECT_CALL(mock_toast_controller_, MaybeShowToast(testing::_)).Times(0);

  EXPECT_FALSE(TriggerDomSession());
  EXPECT_EQ(service_->session_controller(), nullptr);
  fake_broker_.FlushForTesting();
  EXPECT_TRUE(fake_broker_.asset_requests().empty());
}

TEST_F(DictationKeyedServiceOnDeviceTriggerTest,
       DidCompleteOnboardingChecksOnDeviceAvailability) {
  profile_->GetPrefs()->SetBoolean(prefs::kPrefDictationOnboardingCompleted,
                                   false);
  EnableOnDeviceAndSubscribe();
  fake_broker_.SendUnavailable(
      optimization_guide::mojom::ModelUnavailableReason::kPendingAssets);
  EXPECT_CALL(
      mock_toast_controller_,
      MaybeShowToast(testing::Field(
          &ToastParams::toast_id, ToastId::kDictationOnDeviceModelDownloading)))
      .Times(1);

  service_->DidCompleteOnboarding(tab_, MakeDomTarget(), SessionParams());
  EXPECT_EQ(service_->session_controller(), nullptr);
}

}  // namespace

TEST_F(DictationKeyedServiceTest, OnDeviceBackendAndPartialsDisabledByDefault) {
  EXPECT_FALSE(service_->ShouldUseOnDeviceBackend());
  EXPECT_FALSE(service_->ShouldShowPartials());

  service_->set_use_real_stream_provider(true);
  StartContextMenuSession();
  ASSERT_NE(service_->session_controller(), nullptr);
  const auto* provider = static_cast<const ListenerStreamProvider*>(
      service_->session_controller()->attached_stream_provider());
  ASSERT_NE(provider, nullptr);
  EXPECT_FALSE(provider->use_on_device_backend_for_testing());
  ASSERT_NE(provider->GetTarget(), nullptr);
  const DomTarget* dom_target = provider->GetTarget()->AsDomTarget();
  ASSERT_NE(dom_target, nullptr);
  EXPECT_FALSE(dom_target->show_partials());
}

TEST_F(DictationKeyedServiceTest, OnDevicePrefIgnoredWhenSettingFlagDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kDictationOnDeviceSetting);
  profile_.GetPrefs()->SetBoolean(prefs::kVoiceTypingOnDeviceEnabled, true);

  EXPECT_FALSE(service_->ShouldUseOnDeviceBackend());
  EXPECT_FALSE(service_->ShouldShowPartials());
}

TEST_F(DictationKeyedServiceTest,
       OnDevicePrefEnablesBackendAndPartialsWhenSettingFlagEnabled) {
  base::test::ScopedFeatureList feature_list(kDictationOnDeviceSetting);
  profile_.GetPrefs()->SetBoolean(prefs::kVoiceTypingOnDeviceEnabled, true);

  EXPECT_TRUE(service_->ShouldUseOnDeviceBackend());
  EXPECT_TRUE(service_->ShouldShowPartials());

  service_->set_use_real_stream_provider(true);
  StartContextMenuSession();
  ASSERT_NE(service_->session_controller(), nullptr);
  const auto* provider = static_cast<const ListenerStreamProvider*>(
      service_->session_controller()->attached_stream_provider());
  ASSERT_NE(provider, nullptr);
  EXPECT_TRUE(provider->use_on_device_backend_for_testing());
  ASSERT_NE(provider->GetTarget(), nullptr);
  const DomTarget* dom_target = provider->GetTarget()->AsDomTarget();
  ASSERT_NE(dom_target, nullptr);
  EXPECT_TRUE(dom_target->show_partials());
}

TEST_F(DictationKeyedServiceTest,
       WebSpeechApiBackendParamDoesNotForcePartials) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kDictation, {{"web_speech_api_backend", "true"}});

  EXPECT_TRUE(service_->ShouldUseOnDeviceBackend());
  EXPECT_FALSE(service_->ShouldShowPartials());
}

TEST_F(DictationKeyedServiceTest,
       ShowPartialsParamDoesNotForceOnDeviceBackend) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(kDictation,
                                                  {{"show_partials", "true"}});

  EXPECT_FALSE(service_->ShouldUseOnDeviceBackend());
  EXPECT_TRUE(service_->ShouldShowPartials());
}

TEST_F(DictationKeyedServiceTest, EvalModeDisablesWebSpeechApiBackendParam) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kDictation, {{"eval_mode", "true"}, {"web_speech_api_backend", "true"}});

  EXPECT_FALSE(service_->ShouldUseOnDeviceBackend());
}

TEST_F(DictationKeyedServiceTest,
       EvalModeDisablesOnDevicePrefBackendAndPartials) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{kDictation, {{"eval_mode", "true"}}}, {kDictationOnDeviceSetting, {}}},
      {});
  profile_.GetPrefs()->SetBoolean(prefs::kVoiceTypingOnDeviceEnabled, true);

  EXPECT_FALSE(service_->ShouldUseOnDeviceBackend());
  EXPECT_FALSE(service_->ShouldShowPartials());
}

TEST_F(DictationKeyedServiceTest,
       EvalModeStillAllowsExplicitShowPartialsParam) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kDictation, {{"eval_mode", "true"}, {"show_partials", "true"}});

  EXPECT_FALSE(service_->ShouldUseOnDeviceBackend());
  EXPECT_TRUE(service_->ShouldShowPartials());
}

}  // namespace dictation
