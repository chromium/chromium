// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/cobrowse/model/cobrowse_browser_agent.h"

#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_command_line.h"
#import "base/test/scoped_feature_list.h"
#import "base/time/time.h"
#import "components/contextual_search/pref_names.h"
#import "components/google/core/common/google_switches.h"
#import "components/prefs/pref_registry_simple.h"
#import "components/prefs/pref_service.h"
#import "components/prefs/scoped_user_pref_update.h"
#import "ios/chrome/browser/aim/model/ios_chrome_aim_eligibility_service_factory.h"
#import "ios/chrome/browser/aim/model/mock_ios_chrome_aim_eligibility_service.h"
#import "ios/chrome/browser/cobrowse/model/cobrowse_context.h"
#import "ios/chrome/browser/cobrowse/shared/metrics/assistant_aim_metrics_constants.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state_prefs.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/tab_grid_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/test/fake_scene_state.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/start_surface/ui_bundled/start_surface_util.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "net/base/url_util.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "url/gurl.h"

namespace {

base::DictValue CreateSessionPrefDict(std::string_view server_id,
                                      std::string_view turn_id,
                                      std::string_view query = "") {
  base::DictValue dict;
  dict.Set("mtid", server_id);
  if (!turn_id.empty()) {
    dict.Set("mstk", turn_id);
  }
  if (!query.empty()) {
    dict.Set("q", query);
  }
  return dict;
}

// Configure `service` for CobrowseBrowserAgentTest.
std::unique_ptr<MockIOSChromeAimEligibilityService>
ConfigureIOSChromeAimEligibilityService(
    std::unique_ptr<MockIOSChromeAimEligibilityService> service) {
  ON_CALL(*service, IsFuseboxEligible()).WillByDefault(testing::Return(true));
  ON_CALL(*service, IsCobrowseEligible()).WillByDefault(testing::Return(true));
  return service;
}

}  // namespace

class CobrowseBrowserAgentTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();

    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        IOSChromeAimEligibilityServiceFactory::GetInstance(),
        base::BindOnce(
            &MockIOSChromeAimEligibilityService::CreateTestingProfileService)
            .Then(base::BindOnce(&ConfigureIOSChromeAimEligibilityService)));
    personal_profile_ =
        profile_manager_.AddProfileWithBuilder(std::move(builder));

    scene_state_ =
        [[FakeSceneState alloc] initWithProfile:personal_profile_.get()];
    scene_state_.sceneSessionID = "test_session_id";
    scene_state_.prefs = [[SceneStatePrefs alloc]
        initWithProfileManager:&profile_manager_
                   profileName:personal_profile_->GetProfileName()
             sessionIdentifier:scene_state_.sceneSessionID];

    browser_ =
        std::make_unique<TestBrowser>(personal_profile_.get(), scene_state_);

    scoped_feature_list_.InitWithFeatures({kAimCobrowse, kAssistantContainer},
                                          {});
  }

  void TearDown() override {
    [scene_state_ shutdown];
    scene_state_.prefs = nil;
    scene_state_ = nil;
    PlatformTest::TearDown();
  }

  // Registers and returns a strict mock `SceneCommands` handler on `browser_`.
  id RegisterMockSceneHandler() {
    id mock_scene_handler = OCMStrictProtocolMock(@protocol(SceneCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:mock_scene_handler
                     forProtocol:@protocol(SceneCommands)];
    return mock_scene_handler;
  }

  // Foundational environment fixtures must precede profile/browser state so
  // teardown occurs in reverse declaration order (`browser_` before
  // `scene_state_` and `personal_profile_`).
  base::test::ScopedFeatureList scoped_feature_list_;
  web::WebTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<TestProfileIOS> personal_profile_;
  FakeSceneState* scene_state_;
  std::unique_ptr<TestBrowser> browser_;
};

// Test that `CobrowseBrowserAgent` restores the conversation URL with `q`,
// `mstk`, and `mtid` from prefs.
TEST_F(CobrowseBrowserAgentTest, RestoresContextFromPrefs) {
  ScopedDictPrefUpdate update(personal_profile_->GetPrefs(),
                              prefs::kCobrowseSessionActiveMap);
  update->Set(
      "test_session_id",
      CreateSessionPrefDict("my_server_id_123", "my_turn_id_456", "my query"));

  CobrowseBrowserAgent::CreateForBrowser(browser_.get());
  CobrowseBrowserAgent* agent =
      CobrowseBrowserAgent::FromBrowser(browser_.get());

  EXPECT_TRUE(agent->IsSessionActive());

  CobrowseContext* context = agent->GetCobrowseContext();
  ASSERT_TRUE(context != nil);
  EXPECT_NSEQ(context.searchQuery, @"my query");
  EXPECT_NSEQ(context.serverID, @"my_server_id_123");
  EXPECT_NSEQ(context.turnID, @"my_turn_id_456");

  std::string value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(context.url, "q", &value));
  EXPECT_EQ(value, "my query");
  EXPECT_TRUE(net::GetValueForKeyInQuery(context.url, "mstk", &value));
  EXPECT_EQ(value, "my_turn_id_456");
  EXPECT_TRUE(net::GetValueForKeyInQuery(context.url, "mtid", &value));
  EXPECT_EQ(value, "my_server_id_123");
}

// Test that `CobrowseBrowserAgent` restores the conversation URL when `q` is
// absent from prefs.
TEST_F(CobrowseBrowserAgentTest, RestoresContextFromPrefsWithoutQuery) {
  ScopedDictPrefUpdate update(personal_profile_->GetPrefs(),
                              prefs::kCobrowseSessionActiveMap);
  update->Set("test_session_id",
              CreateSessionPrefDict("my_server_id_123", "my_turn_id"));

  CobrowseBrowserAgent::CreateForBrowser(browser_.get());
  CobrowseBrowserAgent* agent =
      CobrowseBrowserAgent::FromBrowser(browser_.get());

  EXPECT_TRUE(agent->IsSessionActive());

  CobrowseContext* context = agent->GetCobrowseContext();
  ASSERT_TRUE(context != nil);
  EXPECT_NSEQ(context.searchQuery, @"");
  EXPECT_NSEQ(context.serverID, @"my_server_id_123");
  EXPECT_NSEQ(context.turnID, @"my_turn_id");

  std::string value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(context.url, "q", &value));
  EXPECT_EQ(value, "");
  EXPECT_TRUE(net::GetValueForKeyInQuery(context.url, "mstk", &value));
  EXPECT_EQ(value, "my_turn_id");
  EXPECT_TRUE(net::GetValueForKeyInQuery(context.url, "mtid", &value));
  EXPECT_EQ(value, "my_server_id_123");
}

// Tests that `CobrowseBrowserAgent` respects `--google-base-url` when restoring
// a persisted session from prefs so cold-start restores do not contact live
// Google servers in tests.
TEST_F(CobrowseBrowserAgentTest, RestoresContextUsingCommandLineGoogleBaseURL) {
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      switches::kGoogleBaseURL, "http://localhost:12345");

  ScopedDictPrefUpdate update(personal_profile_->GetPrefs(),
                              prefs::kCobrowseSessionActiveMap);
  update->Set(
      "test_session_id",
      CreateSessionPrefDict("my_server_id_123", "my_turn_id_456", "my query"));

  CobrowseBrowserAgent::CreateForBrowser(browser_.get());
  CobrowseBrowserAgent* agent =
      CobrowseBrowserAgent::FromBrowser(browser_.get());

  EXPECT_TRUE(agent->IsSessionActive());

  CobrowseContext* context = agent->GetCobrowseContext();
  ASSERT_TRUE(context != nil);
  const GURL& url = context.url;
  EXPECT_EQ(url.scheme(), "http");
  EXPECT_EQ(url.host(), "localhost");
  EXPECT_EQ(url.port(), "12345");
  EXPECT_EQ(url.path(), "/search");
  EXPECT_NSEQ(context.searchQuery, @"my query");
  EXPECT_NSEQ(context.serverID, @"my_server_id_123");
  EXPECT_NSEQ(context.turnID, @"my_turn_id_456");
}

// Test that loading a conversation stores `q`, `mtid`, and `mstk` into prefs.
TEST_F(CobrowseBrowserAgentTest, StoresQueryServerIDAndTurnIDInPrefs) {
  CobrowseBrowserAgent::CreateForBrowser(browser_.get());
  CobrowseBrowserAgent* agent =
      CobrowseBrowserAgent::FromBrowser(browser_.get());

  agent->SetSessionActive(true);
  GURL loaded_url("https://www.google.com/"
                  "search?udm=50&q=hello&mtid=server_99&mstk=turn_88");
  CobrowseContext* loaded_context =
      [[CobrowseContext alloc] initWithURL:loaded_url];
  agent->SetCobrowseContext(loaded_context);

  const base::DictValue& active_map =
      personal_profile_->GetPrefs()->GetDict(prefs::kCobrowseSessionActiveMap);
  const base::DictValue* session_dict = active_map.FindDict("test_session_id");
  ASSERT_NE(session_dict, nullptr);
  const std::string* stored_query = session_dict->FindString("q");
  const std::string* stored_mtid = session_dict->FindString("mtid");
  const std::string* stored_mstk = session_dict->FindString("mstk");
  ASSERT_NE(stored_query, nullptr);
  ASSERT_NE(stored_mtid, nullptr);
  ASSERT_NE(stored_mstk, nullptr);
  EXPECT_EQ(*stored_query, "hello");
  EXPECT_EQ(*stored_mtid, "server_99");
  EXPECT_EQ(*stored_mstk, "turn_88");
}

TEST_F(CobrowseBrowserAgentTest, NoActiveSessionInPrefs) {
  CobrowseBrowserAgent::CreateForBrowser(browser_.get());
  CobrowseBrowserAgent* agent =
      CobrowseBrowserAgent::FromBrowser(browser_.get());

  EXPECT_FALSE(agent->IsSessionActive());
  EXPECT_EQ(agent->GetCobrowseContext(), nil);
}

// Tests that the cobrowse session is not restored if the start surface should
// be shown.
TEST_F(CobrowseBrowserAgentTest,
       DoesNotRestoreContextWhenStartSurfaceShouldBeShown) {
  test::SetStartSurfaceSessionObjectForSceneStateForTesting(
      scene_state_, base::Time::Now() - base::Hours(8));

  ScopedDictPrefUpdate update(personal_profile_->GetPrefs(),
                              prefs::kCobrowseSessionActiveMap);
  update->Set("test_session_id",
              CreateSessionPrefDict("my_server_id_123", "my_turn_id_456"));

  CobrowseBrowserAgent::CreateForBrowser(browser_.get());
  CobrowseBrowserAgent* agent =
      CobrowseBrowserAgent::FromBrowser(browser_.get());

  EXPECT_FALSE(agent->IsSessionActive());
  EXPECT_EQ(agent->GetCobrowseContext(), nil);
  EXPECT_FALSE(personal_profile_->GetPrefs()
                   ->GetDict(prefs::kCobrowseSessionActiveMap)
                   .contains("test_session_id"));
}

// Tests that TerminateSession clears the active session and context.
TEST_F(CobrowseBrowserAgentTest, TerminateSessionClearsStateAndContext) {
  ScopedDictPrefUpdate update(personal_profile_->GetPrefs(),
                              prefs::kCobrowseSessionActiveMap);
  update->Set("test_session_id",
              CreateSessionPrefDict("my_server_id_123", "my_turn_id_456"));

  id mock_scene_handler = RegisterMockSceneHandler();

  CobrowseBrowserAgent::CreateForBrowser(browser_.get());
  CobrowseBrowserAgent* agent =
      CobrowseBrowserAgent::FromBrowser(browser_.get());

  EXPECT_TRUE(agent->IsSessionActive());
  EXPECT_NE(agent->GetCobrowseContext(), nil);

  OCMExpect([mock_scene_handler
      closeAssistantWithReason:AssistantAimDismissalReason::kUnknown]);
  agent->TerminateSession(AssistantAimDismissalReason::kUnknown);

  EXPECT_FALSE(agent->IsSessionActive());
  EXPECT_EQ(agent->GetCobrowseContext(), nil);
  EXPECT_FALSE(personal_profile_->GetPrefs()
                   ->GetDict(prefs::kCobrowseSessionActiveMap)
                   .contains("test_session_id"));
  EXPECT_OCMOCK_VERIFY(mock_scene_handler);
}

// Tests that transitioning to foreground active terminates the active session
// when the start surface should be shown.
TEST_F(CobrowseBrowserAgentTest,
       TerminatesSessionOnForegroundActiveWhenStartSurfaceShouldBeShown) {
  ScopedDictPrefUpdate update(personal_profile_->GetPrefs(),
                              prefs::kCobrowseSessionActiveMap);
  update->Set("test_session_id",
              CreateSessionPrefDict("my_server_id_123", "my_turn_id_456"));

  id mock_scene_handler = RegisterMockSceneHandler();

  CobrowseBrowserAgent::CreateForBrowser(browser_.get());
  CobrowseBrowserAgent* agent =
      CobrowseBrowserAgent::FromBrowser(browser_.get());

  EXPECT_TRUE(agent->IsSessionActive());
  EXPECT_NE(agent->GetCobrowseContext(), nil);

  test::SetStartSurfaceSessionObjectForSceneStateForTesting(
      scene_state_, base::Time::Now() - base::Hours(8));

  OCMExpect(
      [mock_scene_handler closeAssistantWithReason:AssistantAimDismissalReason::
                                                       kStartSurfaceTimeout]);
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;

  EXPECT_FALSE(agent->IsSessionActive());
  EXPECT_EQ(agent->GetCobrowseContext(), nil);
  EXPECT_FALSE(personal_profile_->GetPrefs()
                   ->GetDict(prefs::kCobrowseSessionActiveMap)
                   .contains("test_session_id"));
  EXPECT_OCMOCK_VERIFY(mock_scene_handler);
}

// Test that `CobrowseBrowserAgent` does not restore the session when
// `kSearchContentSharingSettings` policy is disabled.
TEST_F(CobrowseBrowserAgentTest,
       DoesNotRestoreContextWhenSearchContentSharingDisabled) {
  personal_profile_->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kDisabled));

  ScopedDictPrefUpdate update(personal_profile_->GetPrefs(),
                              prefs::kCobrowseSessionActiveMap);
  update->Set("test_session_id",
              CreateSessionPrefDict("my_server_id_123", "my_turn_id_456"));

  CobrowseBrowserAgent::CreateForBrowser(browser_.get());
  CobrowseBrowserAgent* agent =
      CobrowseBrowserAgent::FromBrowser(browser_.get());

  EXPECT_FALSE(agent->IsSessionActive());
  EXPECT_EQ(agent->GetCobrowseContext(), nil);
}

// Test that disabling `kSearchContentSharingSettings` policy dynamically
// terminates an active cobrowse session.
TEST_F(CobrowseBrowserAgentTest,
       TerminatesSessionWhenSearchContentSharingDisabled) {
  ScopedDictPrefUpdate update(personal_profile_->GetPrefs(),
                              prefs::kCobrowseSessionActiveMap);
  update->Set("test_session_id",
              CreateSessionPrefDict("my_server_id_123", "my_turn_id_456"));

  id mock_scene_handler = RegisterMockSceneHandler();

  CobrowseBrowserAgent::CreateForBrowser(browser_.get());
  CobrowseBrowserAgent* agent =
      CobrowseBrowserAgent::FromBrowser(browser_.get());

  EXPECT_TRUE(agent->IsSessionActive());
  EXPECT_NE(agent->GetCobrowseContext(), nil);

  OCMExpect(
      [mock_scene_handler closeAssistantWithReason:AssistantAimDismissalReason::
                                                       kEligibilityRevoked]);
  personal_profile_->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kDisabled));

  EXPECT_FALSE(agent->IsSessionActive());
  EXPECT_EQ(agent->GetCobrowseContext(), nil);
  EXPECT_FALSE(personal_profile_->GetPrefs()
                   ->GetDict(prefs::kCobrowseSessionActiveMap)
                   .contains("test_session_id"));
  EXPECT_OCMOCK_VERIFY(mock_scene_handler);
}

// Tests that `CobrowseBrowserAgent` does not restore the session from prefs on
// cold start when `kEphemeralBottomSheet` is enabled.
TEST_F(CobrowseBrowserAgentTest,
       DoesNotRestoreContextFromPrefsWhenEphemeralBottomSheetEnabled) {
  base::test::ScopedFeatureList feature_list(kEphemeralBottomSheet);
  ScopedDictPrefUpdate update(personal_profile_->GetPrefs(),
                              prefs::kCobrowseSessionActiveMap);
  update->Set(
      "test_session_id",
      CreateSessionPrefDict("my_server_id_123", "my_turn_id_456", "my query"));

  CobrowseBrowserAgent::CreateForBrowser(browser_.get());
  CobrowseBrowserAgent* agent =
      CobrowseBrowserAgent::FromBrowser(browser_.get());

  EXPECT_FALSE(agent->IsSessionActive());
  EXPECT_EQ(agent->GetCobrowseContext(), nil);
}

// Tests that activating a session and updating its context does not store
// session restoration values in prefs when `kEphemeralBottomSheet` is enabled.
TEST_F(CobrowseBrowserAgentTest,
       DoesNotStoreSessionInPrefsWhenEphemeralBottomSheetEnabled) {
  base::test::ScopedFeatureList feature_list(kEphemeralBottomSheet);
  CobrowseBrowserAgent::CreateForBrowser(browser_.get());
  CobrowseBrowserAgent* agent =
      CobrowseBrowserAgent::FromBrowser(browser_.get());

  agent->SetSessionActive(true);
  GURL loaded_url("https://www.google.com/"
                  "search?udm=50&q=hello&mtid=server_99&mstk=turn_88");
  CobrowseContext* loaded_context =
      [[CobrowseContext alloc] initWithURL:loaded_url];
  agent->SetCobrowseContext(loaded_context);

  const base::DictValue& active_map =
      personal_profile_->GetPrefs()->GetDict(prefs::kCobrowseSessionActiveMap);
  EXPECT_FALSE(active_map.contains("test_session_id"));
}

// Tests that opening a new active tab or switching tabs terminates the session
// and closes the assistant when `kEphemeralBottomSheet` is enabled.
TEST_F(CobrowseBrowserAgentTest,
       TerminatesSessionOnActiveTabChangeWhenEphemeralEnabled) {
  base::test::ScopedFeatureList feature_list(kEphemeralBottomSheet);
  id mock_scene_handler = RegisterMockSceneHandler();

  CobrowseBrowserAgent::CreateForBrowser(browser_.get());
  CobrowseBrowserAgent* agent =
      CobrowseBrowserAgent::FromBrowser(browser_.get());

  WebStateList* web_state_list = browser_->GetWebStateList();
  web_state_list->InsertWebState(
      std::make_unique<web::FakeWebState>(),
      WebStateList::InsertionParams::Automatic().Activate());

  agent->SetSessionActive(true);
  agent->SetCobrowseContext(
      [[CobrowseContext alloc] initWithURL:GURL("https://www.google.com/search?"
                                                "udm=50&q=hello")]);

  // Opening a new active tab terminates the session with `kNewTab`.
  OCMExpect([mock_scene_handler
      closeAssistantWithReason:AssistantAimDismissalReason::kNewTab]);
  web_state_list->InsertWebState(
      std::make_unique<web::FakeWebState>(),
      WebStateList::InsertionParams::Automatic().Activate());

  EXPECT_FALSE(agent->IsSessionActive());
  EXPECT_EQ(agent->GetCobrowseContext(), nil);
  EXPECT_OCMOCK_VERIFY(mock_scene_handler);

  // Switching back to the first tab terminates a new active session with
  // `kTabSwitch`.
  agent->SetSessionActive(true);
  OCMExpect([mock_scene_handler
      closeAssistantWithReason:AssistantAimDismissalReason::kTabSwitch]);
  web_state_list->ActivateWebStateAt(0);

  EXPECT_FALSE(agent->IsSessionActive());
  EXPECT_OCMOCK_VERIFY(mock_scene_handler);

  // Closing the active tab terminates a new active session with `kTabClosed`.
  agent->SetSessionActive(true);
  OCMExpect([mock_scene_handler
      closeAssistantWithReason:AssistantAimDismissalReason::kTabClosed]);
  web_state_list->CloseWebStateAt(0, WebStateList::ClosingReason::kDefault);

  EXPECT_FALSE(agent->IsSessionActive());
  EXPECT_OCMOCK_VERIFY(mock_scene_handler);

  // Replacing the active tab (e.g. prerender activation) terminates a new
  // active session with `kWebpageNavigation`.
  agent->SetSessionActive(true);
  OCMExpect(
      [mock_scene_handler closeAssistantWithReason:AssistantAimDismissalReason::
                                                       kWebpageNavigation]);
  web_state_list->ReplaceWebStateAt(0, std::make_unique<web::FakeWebState>());

  EXPECT_FALSE(agent->IsSessionActive());
  EXPECT_OCMOCK_VERIFY(mock_scene_handler);

  // Detaching the active tab without closing terminates a new active session
  // with `kTabSwitch`.
  agent->SetSessionActive(true);
  OCMExpect([mock_scene_handler
      closeAssistantWithReason:AssistantAimDismissalReason::kTabSwitch]);
  std::unique_ptr<web::WebState> detached_web_state =
      web_state_list->DetachWebStateAt(0);

  EXPECT_TRUE(detached_web_state);
  EXPECT_FALSE(agent->IsSessionActive());
  EXPECT_OCMOCK_VERIFY(mock_scene_handler);
}

// Tests that background tab insertions and closures do not terminate the
// session when `kEphemeralBottomSheet` is enabled.
TEST_F(CobrowseBrowserAgentTest,
       DoesNotTerminateSessionOnBackgroundTabChangesWhenEphemeralEnabled) {
  base::test::ScopedFeatureList feature_list(kEphemeralBottomSheet);
  id mock_scene_handler = RegisterMockSceneHandler();

  CobrowseBrowserAgent::CreateForBrowser(browser_.get());
  CobrowseBrowserAgent* agent =
      CobrowseBrowserAgent::FromBrowser(browser_.get());

  WebStateList* web_state_list = browser_->GetWebStateList();
  web_state_list->InsertWebState(
      std::make_unique<web::FakeWebState>(),
      WebStateList::InsertionParams::Automatic().Activate());
  agent->SetSessionActive(true);

  [[[mock_scene_handler reject] ignoringNonObjectArgs]
      closeAssistantWithReason:AssistantAimDismissalReason::kUnknown];

  // Opening a background tab does not change the active tab.
  web_state_list->InsertWebState(std::make_unique<web::FakeWebState>(),
                                 WebStateList::InsertionParams::Automatic());
  EXPECT_TRUE(agent->IsSessionActive());

  // Closing the background tab does not change the active tab.
  web_state_list->CloseWebStateAt(1, WebStateList::ClosingReason::kDefault);
  EXPECT_TRUE(agent->IsSessionActive());

  EXPECT_OCMOCK_VERIFY(mock_scene_handler);
}

// Tests that switching tabs does not terminate the session when
// `kEphemeralBottomSheet` is disabled.
TEST_F(CobrowseBrowserAgentTest,
       DoesNotTerminateSessionOnActiveTabChangeWhenEphemeralDisabled) {
  id mock_scene_handler = RegisterMockSceneHandler();

  CobrowseBrowserAgent::CreateForBrowser(browser_.get());
  CobrowseBrowserAgent* agent =
      CobrowseBrowserAgent::FromBrowser(browser_.get());

  WebStateList* web_state_list = browser_->GetWebStateList();
  web_state_list->InsertWebState(
      std::make_unique<web::FakeWebState>(),
      WebStateList::InsertionParams::Automatic().Activate());
  agent->SetSessionActive(true);

  [[[mock_scene_handler reject] ignoringNonObjectArgs]
      closeAssistantWithReason:AssistantAimDismissalReason::kUnknown];
  web_state_list->InsertWebState(
      std::make_unique<web::FakeWebState>(),
      WebStateList::InsertionParams::Automatic().Activate());

  EXPECT_TRUE(agent->IsSessionActive());
  EXPECT_OCMOCK_VERIFY(mock_scene_handler);
}

// Tests that entering the Tab Grid terminates the session and closes the
// assistant when `kEphemeralBottomSheet` is enabled.
TEST_F(CobrowseBrowserAgentTest,
       TerminatesSessionOnEnterTabGridWhenEphemeralEnabled) {
  base::test::ScopedFeatureList feature_list(kEphemeralBottomSheet);
  id mock_scene_handler = RegisterMockSceneHandler();

  CobrowseBrowserAgent::CreateForBrowser(browser_.get());
  CobrowseBrowserAgent* agent =
      CobrowseBrowserAgent::FromBrowser(browser_.get());
  agent->SetSessionActive(true);
  agent->SetCobrowseContext(
      [[CobrowseContext alloc] initWithURL:GURL("https://www.google.com/search?"
                                                "udm=50&q=hello")]);

  OCMExpect([mock_scene_handler
      closeAssistantWithReason:AssistantAimDismissalReason::kTabGrid]);
  scene_state_.tabGridState.tabGridVisible = YES;

  EXPECT_FALSE(agent->IsSessionActive());
  EXPECT_EQ(agent->GetCobrowseContext(), nil);
  EXPECT_OCMOCK_VERIFY(mock_scene_handler);
}

// Tests that entering the Tab Grid does not terminate the session when
// `kEphemeralBottomSheet` is disabled.
TEST_F(CobrowseBrowserAgentTest,
       DoesNotTerminateSessionOnEnterTabGridWhenEphemeralDisabled) {
  id mock_scene_handler = RegisterMockSceneHandler();

  CobrowseBrowserAgent::CreateForBrowser(browser_.get());
  CobrowseBrowserAgent* agent =
      CobrowseBrowserAgent::FromBrowser(browser_.get());
  agent->SetSessionActive(true);

  [[[mock_scene_handler reject] ignoringNonObjectArgs]
      closeAssistantWithReason:AssistantAimDismissalReason::kUnknown];
  scene_state_.tabGridState.tabGridVisible = YES;

  EXPECT_TRUE(agent->IsSessionActive());
  EXPECT_OCMOCK_VERIFY(mock_scene_handler);
}

// Tests that backgrounding and foregrounding the app preserves the session and
// logs `EphemeralPreservedEvent::kAppBackgrounded` when `kEphemeralBottomSheet`
// is enabled (provided the Start Surface timeout has not elapsed).
TEST_F(CobrowseBrowserAgentTest,
       PreservesSessionOnAppBackgroundWhenEphemeralEnabled) {
  base::test::ScopedFeatureList feature_list(kEphemeralBottomSheet);
  base::HistogramTester histogram_tester;
  id mock_scene_handler = RegisterMockSceneHandler();

  CobrowseBrowserAgent::CreateForBrowser(browser_.get());
  CobrowseBrowserAgent* agent =
      CobrowseBrowserAgent::FromBrowser(browser_.get());
  agent->SetSessionActive(true);

  [[[mock_scene_handler reject] ignoringNonObjectArgs]
      closeAssistantWithReason:AssistantAimDismissalReason::kUnknown];
  scene_state_.activationLevel = SceneActivationLevelBackground;
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  // A second background transition in the same session does not log a duplicate
  // preserved-event sample.
  scene_state_.activationLevel = SceneActivationLevelBackground;
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;

  EXPECT_TRUE(agent->IsSessionActive());
  histogram_tester.ExpectUniqueSample(
      kAssistantAimEphemeralPreservedEventHistogram,
      AssistantAimEphemeralPreservedEvent::kAppBackgrounded, 1);
  EXPECT_OCMOCK_VERIFY(mock_scene_handler);
}

// Tests that `RecordEphemeralPreservedEvent()` does not log when no session is
// active.
TEST_F(CobrowseBrowserAgentTest, DoesNotLogPreservedEventWhenSessionInactive) {
  base::test::ScopedFeatureList feature_list(kEphemeralBottomSheet);
  base::HistogramTester histogram_tester;

  CobrowseBrowserAgent::CreateForBrowser(browser_.get());
  CobrowseBrowserAgent* agent =
      CobrowseBrowserAgent::FromBrowser(browser_.get());
  ASSERT_FALSE(agent->IsSessionActive());

  scene_state_.activationLevel = SceneActivationLevelBackground;
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  agent->RecordEphemeralPreservedEvent(
      AssistantAimEphemeralPreservedEvent::kSameDocumentNavigation);

  histogram_tester.ExpectTotalCount(
      kAssistantAimEphemeralPreservedEventHistogram, 0);
}

// Tests that `RecordEphemeralPreservedEvent()` does not log when
// `kEphemeralBottomSheet` is disabled.
TEST_F(CobrowseBrowserAgentTest,
       DoesNotLogPreservedEventWhenEphemeralDisabled) {
  base::HistogramTester histogram_tester;

  CobrowseBrowserAgent::CreateForBrowser(browser_.get());
  CobrowseBrowserAgent* agent =
      CobrowseBrowserAgent::FromBrowser(browser_.get());
  agent->SetSessionActive(true);

  scene_state_.activationLevel = SceneActivationLevelBackground;
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  agent->RecordEphemeralPreservedEvent(
      AssistantAimEphemeralPreservedEvent::kSameDocumentNavigation);

  histogram_tester.ExpectTotalCount(
      kAssistantAimEphemeralPreservedEventHistogram, 0);
}

// Tests that pausing and resuming the same session (as happens on close
// snackbar Undo) does not reset preserved-event deduplication, whereas
// terminating the session and starting a new one does.
TEST_F(CobrowseBrowserAgentTest,
       PreservedEventDeduplicationSurvivesResumeAndResetsOnTerminate) {
  base::test::ScopedFeatureList feature_list(kEphemeralBottomSheet);
  base::HistogramTester histogram_tester;
  id mock_scene_handler = RegisterMockSceneHandler();

  CobrowseBrowserAgent::CreateForBrowser(browser_.get());
  CobrowseBrowserAgent* agent =
      CobrowseBrowserAgent::FromBrowser(browser_.get());
  agent->SetSessionActive(true);

  scene_state_.activationLevel = SceneActivationLevelBackground;
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  histogram_tester.ExpectUniqueSample(
      kAssistantAimEphemeralPreservedEventHistogram,
      AssistantAimEphemeralPreservedEvent::kAppBackgrounded, 1);

  // Close tap calls `SetSessionActive(false)` and snackbar Undo calls
  // `SetSessionActive(true)` without terminating the session. Backgrounding
  // again in the same session should not log a second sample.
  agent->SetSessionActive(false);
  agent->SetSessionActive(true);
  scene_state_.activationLevel = SceneActivationLevelBackground;
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  histogram_tester.ExpectUniqueSample(
      kAssistantAimEphemeralPreservedEventHistogram,
      AssistantAimEphemeralPreservedEvent::kAppBackgrounded, 1);

  // Terminating the session and starting a new one resets deduplication.
  OCMExpect(
      [mock_scene_handler closeAssistantWithReason:AssistantAimDismissalReason::
                                                       kWebpageNavigation]);
  agent->TerminateSession(AssistantAimDismissalReason::kWebpageNavigation);
  agent->SetSessionActive(true);
  scene_state_.activationLevel = SceneActivationLevelBackground;
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  histogram_tester.ExpectUniqueSample(
      kAssistantAimEphemeralPreservedEventHistogram,
      AssistantAimEphemeralPreservedEvent::kAppBackgrounded, 2);
  EXPECT_OCMOCK_VERIFY(mock_scene_handler);
}

// Tests that reopening a session within 3 minutes of an automatic ephemeral
// dismissal logs both the overall and trigger-specific
// `TimeToReopenAfterAutoDismissal` histograms, whereas reopening after 3
// minutes or after a non-automatic dismissal does not.
TEST_F(CobrowseBrowserAgentTest, TimeToReopenAfterAutoDismissal) {
  base::test::ScopedFeatureList feature_list(kEphemeralBottomSheet);
  base::HistogramTester histogram_tester;

  CobrowseBrowserAgent::CreateForBrowser(browser_.get());
  CobrowseBrowserAgent* agent =
      CobrowseBrowserAgent::FromBrowser(browser_.get());

  // Reopening within 3 minutes of a navigation dismissal logs overall and
  // `.Navigation`.
  agent->SetSessionActive(true);
  agent->TerminateSession(AssistantAimDismissalReason::kWebpageNavigation);
  task_environment_.FastForwardBy(base::Seconds(12));
  agent->SetSessionActive(true);

  histogram_tester.ExpectUniqueTimeSample(
      kAssistantAimTimeToReopenAfterAutoDismissalHistogram, base::Seconds(12),
      1);
  histogram_tester.ExpectUniqueTimeSample(
      kAssistantAimTimeToReopenAfterAutoDismissalNavigationHistogram,
      base::Seconds(12), 1);

  // Reopening after a manual close (without `TerminateSession`) does not
  // double-log the earlier automatic dismissal.
  agent->SetSessionActive(false);
  task_environment_.FastForwardBy(base::Seconds(5));
  agent->SetSessionActive(true);
  histogram_tester.ExpectTotalCount(
      kAssistantAimTimeToReopenAfterAutoDismissalHistogram, 1);

  // Reopening within 3 minutes of a sheet link click logs overall and
  // `.SheetLinkClick`.
  agent->TerminateSession(AssistantAimDismissalReason::kSheetLinkClick);
  task_environment_.FastForwardBy(base::Seconds(8));
  agent->SetSessionActive(true);

  histogram_tester.ExpectTotalCount(
      kAssistantAimTimeToReopenAfterAutoDismissalHistogram, 2);
  histogram_tester.ExpectUniqueTimeSample(
      kAssistantAimTimeToReopenAfterAutoDismissalSheetLinkClickHistogram,
      base::Seconds(8), 1);

  // Reopening within 3 minutes of a tab change logs overall and `.TabChange`.
  agent->TerminateSession(AssistantAimDismissalReason::kTabGrid);
  task_environment_.FastForwardBy(base::Seconds(6));
  agent->SetSessionActive(true);

  histogram_tester.ExpectTotalCount(
      kAssistantAimTimeToReopenAfterAutoDismissalHistogram, 3);
  histogram_tester.ExpectUniqueTimeSample(
      kAssistantAimTimeToReopenAfterAutoDismissalTabChangeHistogram,
      base::Seconds(6), 1);

  // Reopening after more than 3 minutes does not log.
  agent->TerminateSession(AssistantAimDismissalReason::kTabSwitch);
  task_environment_.FastForwardBy(base::Minutes(4));
  agent->SetSessionActive(true);

  histogram_tester.ExpectTotalCount(
      kAssistantAimTimeToReopenAfterAutoDismissalHistogram, 3);
  histogram_tester.ExpectTotalCount(
      kAssistantAimTimeToReopenAfterAutoDismissalTabChangeHistogram, 1);

  // Reopening after a non-automatic dismissal does not log.
  agent->TerminateSession(AssistantAimDismissalReason::kEligibilityRevoked);
  task_environment_.FastForwardBy(base::Seconds(5));
  agent->SetSessionActive(true);

  histogram_tester.ExpectTotalCount(
      kAssistantAimTimeToReopenAfterAutoDismissalHistogram, 3);

  // A non-automatic `TerminateSession` firing while no session is active
  // clears any pending auto-dismissal timestamp so a later reopen does not log.
  agent->TerminateSession(AssistantAimDismissalReason::kWebpageNavigation);
  agent->TerminateSession(AssistantAimDismissalReason::kStartSurfaceTimeout);
  task_environment_.FastForwardBy(base::Seconds(5));
  agent->SetSessionActive(true);

  histogram_tester.ExpectTotalCount(
      kAssistantAimTimeToReopenAfterAutoDismissalHistogram, 3);
}
