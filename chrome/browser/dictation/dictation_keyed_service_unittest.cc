// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/dictation/dictation_keyed_service.h"

#include <vector>

#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/dictation/dictation_keyed_service_factory.h"
#include "chrome/browser/dictation/dom_target.h"
#include "chrome/browser/dictation/metrics.h"
#include "chrome/browser/dictation/reviewing_page_status_ui_controller.h"
#include "chrome/browser/dictation/scoped_global_hotkey.h"
#include "chrome/browser/dictation/test_util.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/testing_profile.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/browser/global_dom_node_id.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/test/back_forward_cache_util.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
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
    profile_.GetPrefs()->SetBoolean(prefs::kPrefDictationOnboardingCompleted,
                                    true);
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
      controller->EndSessionSynchronously();
    }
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
    service_->session_controller()->EndSessionSynchronously();
    return shown;
  }

  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  TestingProfile profile_;
  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<content::WebContents> web_contents_;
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
  service_->session_controller()->EndSessionSynchronously();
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

  service_->session_controller()->EndSessionSynchronously();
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

  service_->session_controller()->EndSessionSynchronously();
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

}  // namespace dictation
