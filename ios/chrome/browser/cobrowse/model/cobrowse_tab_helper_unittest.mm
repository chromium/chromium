// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/cobrowse/model/cobrowse_tab_helper.h"

#import "base/functional/bind.h"
#import "base/no_destructor.h"
#import "base/run_loop.h"
#import "base/task/sequenced_task_runner.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/values.h"
#import "components/omnibox/browser/mock_aim_eligibility_service.h"
#import "components/prefs/pref_service.h"
#import "components/search_engines/template_url_service.h"
#import "ios/chrome/browser/aim/model/ios_chrome_aim_eligibility_service_factory.h"
#import "ios/chrome/browser/cobrowse/model/cobrowse_browser_agent.h"
#import "ios/chrome/browser/cobrowse/model/cobrowse_context.h"
#import "ios/chrome/browser/cobrowse/shared/metrics/assistant_aim_metrics_constants.h"
#import "ios/chrome/browser/composebox/public/features.h"
#import "ios/chrome/browser/search_engines/model/template_url_service_factory.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/tab_grid_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/test/fake_scene_state.h"
#import "ios/chrome/browser/shared/model/browser/browser_provider_interface.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_opener.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

class CobrowseTabHelperTest : public PlatformTest {
 public:
  CobrowseTabHelperTest() {
    feature_list_.InitWithFeatures({kAimCobrowse, kAssistantContainer}, {});

    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        ios::TemplateURLServiceFactory::GetInstance(),
        ios::TemplateURLServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        IOSChromeAimEligibilityServiceFactory::GetInstance(),
        base::BindOnce([](ProfileIOS& profile) {
          auto service =
              std::make_unique<testing::NiceMock<MockAimEligibilityService>>(
                  *profile.GetPrefs(),
                  ios::TemplateURLServiceFactory::GetForProfile(profile),
                  nullptr, IdentityManagerFactory::GetForProfile(profile));
          ON_CALL(*service, IsFuseboxEligible())
              .WillByDefault(testing::Return(true));
          ON_CALL(*service, IsCobrowseEligible())
              .WillByDefault(testing::Return(true));
          return service;
        }));
    profile_ = std::move(builder).Build();

    TemplateURLService* template_url_service =
        ios::TemplateURLServiceFactory::GetForProfile(profile_.get());
    template_url_service->Load();

    // Add default search provider
    TemplateURLData data;
    data.SetURL("https://www.google.com/search?q={searchTerms}");
    TemplateURL* template_url =
        template_url_service->Add(std::make_unique<TemplateURL>(data));
    template_url_service->SetUserSelectedDefaultSearchProvider(template_url);

    scene_state_ = [[FakeSceneState alloc] initWithProfile:profile_.get()];
    scene_state_.sceneSessionID = "FakeScene";

    // Create a mock command handler for SceneCommands and register it.
    mock_scene_commands_handler_ = OCMProtocolMock(@protocol(SceneCommands));
    [browser()->GetCommandDispatcher()
        startDispatchingToTarget:mock_scene_commands_handler_
                     forProtocol:@protocol(SceneCommands)];

    CobrowseBrowserAgent::CreateForBrowser(browser());
  }

  ~CobrowseTabHelperTest() override {
    [scene_state_ shutdown];
    scene_state_ = nil;
  }

  // Creates a new WebState with the given `url`, adds it to the list and
  // returns a pointer to it.
  web::FakeWebState* CreateAndInsertWebState(const GURL& url) {
    return CreateAndInsertWebStateWithOptions(url, browser(),
                                              /*opener=*/nullptr);
  }

  // Creates a new WebState with the given `url` and `opener`, adds it to the
  // list and returns a pointer to it.
  web::FakeWebState* CreateAndInsertWebStateWithOpener(const GURL& url,
                                                       web::WebState* opener) {
    return CreateAndInsertWebStateWithOptions(url, browser(), opener);
  }

  // Creates a new incognito WebState with the given `url`, adds it to the
  // list and returns a pointer to it.
  web::FakeWebState* CreateAndInsertIncognitoWebState(const GURL& url) {
    return CreateAndInsertWebStateWithOptions(url, incognito_browser(),
                                              /*opener=*/nullptr);
  }

  // Creates a new incognito WebState with the given `url` and `opener`, adds
  // it to the list and returns a pointer to it.
  web::FakeWebState* CreateAndInsertIncognitoWebStateWithOpener(
      const GURL& url,
      web::WebState* opener) {
    return CreateAndInsertWebStateWithOptions(url, incognito_browser(), opener);
  }

  // Returns the regular profile.
  TestProfileIOS* profile() { return profile_.get(); }

  // Returns the mock SceneCommandsHandler.
  id mock_scene_commands_handler() { return mock_scene_commands_handler_; }

  // Returns the CobrowseBrowserAgent for the regular browser.
  CobrowseBrowserAgent* agent() {
    return CobrowseBrowserAgent::FromBrowser(browser());
  }

  // Returns the fake SceneState.
  FakeSceneState* scene_state() { return scene_state_; }

 private:
  // Creates a new WebState with options, adds it to the Browser's list and
  // returns a pointer to it.
  web::FakeWebState* CreateAndInsertWebStateWithOptions(const GURL& url,
                                                        Browser* browser,
                                                        web::WebState* opener) {
    auto web_state = std::make_unique<web::FakeWebState>();
    web_state->SetBrowserState(browser->GetProfile());
    web_state->SetNavigationManager(
        std::make_unique<web::FakeNavigationManager>());
    web_state->SetCurrentURL(url);

    CobrowseTabHelper::CreateForWebState(
        web_state.get(),
        ios::TemplateURLServiceFactory::GetForProfile(browser->GetProfile()));

    WebStateList* web_state_list = browser->GetWebStateList();
    auto insertion_params = WebStateList::InsertionParams::Automatic();
    if (opener != nullptr) {
      const int opener_index = web_state_list->GetIndexOfWebState(opener);
      CHECK_NE(opener_index, WebStateList::kInvalidIndex);
      insertion_params.WithOpener(WebStateOpener(opener));
    }

    const int insertion_index = web_state_list->InsertWebState(
        std::move(web_state), std::move(insertion_params));
    return static_cast<web::FakeWebState*>(
        web_state_list->GetWebStateAt(insertion_index));
  }

  // Returns the regular browser.
  Browser* browser() {
    return scene_state_.browserProviderInterface.mainBrowser;
  }

  // Returns the incognito browser.
  Browser* incognito_browser() {
    return scene_state_.browserProviderInterface.incognitoBrowser;
  }

  web::WebTaskEnvironment task_environment_;
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<TestProfileIOS> profile_;
  FakeSceneState* scene_state_;
  id mock_scene_commands_handler_;
};

// Tests that showAssistant is called when navigating in a new tab if the opener
// was an AIM URL and the enable flag is enabled.
TEST_F(CobrowseTabHelperTest, TriggerAssistantFromOpener) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kEnableCobrowseOnAimSrpTap);

  GURL aim_url("https://www.google.com/search?q=test&udm=50");
  GURL next_url("https://www.example.com");

  web::FakeWebState* opener = CreateAndInsertWebState(aim_url);
  web::FakeWebState* web_state = CreateAndInsertWebStateWithOpener({}, opener);
  web_state->WasShown();
  CobrowseTabHelper* tab_helper = CobrowseTabHelper::FromWebState(web_state);

  web::FakeNavigationContext context;
  context.SetUrl(next_url);

  OCMExpect([mock_scene_commands_handler() showAssistantInMinimizedState:YES]);

  tab_helper->DidStartNavigation(web_state, &context);

  EXPECT_OCMOCK_VERIFY(mock_scene_commands_handler());
}

// Tests that showAssistant is NOT called when navigating in a new tab if the
// opener was an AIM URL but the flag is disabled by default.
TEST_F(CobrowseTabHelperTest, NoTriggerFromOpenerWhenFlagDisabled) {
  GURL aim_url("https://www.google.com/search?q=test&udm=50");
  GURL next_url("https://www.example.com");

  web::FakeWebState* opener = CreateAndInsertWebState(aim_url);
  web::FakeWebState* web_state = CreateAndInsertWebStateWithOpener({}, opener);
  web_state->WasShown();
  CobrowseTabHelper* tab_helper = CobrowseTabHelper::FromWebState(web_state);

  web::FakeNavigationContext context;
  context.SetUrl(next_url);

  [[mock_scene_commands_handler() reject] showAssistantInMinimizedState:YES];

  tab_helper->DidStartNavigation(web_state, &context);

  EXPECT_OCMOCK_VERIFY(mock_scene_commands_handler());
}

// Tests that showAssistant is NOT called when navigating in a new tab if the
// opener was NOT an AIM URL.
TEST_F(CobrowseTabHelperTest, NoTriggerFromNonAimOpener) {
  GURL non_aim_url("https://www.google.com/search?q=test");
  GURL next_url("https://www.example.com");

  web::FakeWebState* opener = CreateAndInsertWebState(non_aim_url);
  web::FakeWebState* web_state = CreateAndInsertWebStateWithOpener({}, opener);
  CobrowseTabHelper* tab_helper = CobrowseTabHelper::FromWebState(web_state);

  web::FakeNavigationContext context;
  context.SetUrl(next_url);

  [[mock_scene_commands_handler() reject] showAssistant];

  tab_helper->DidStartNavigation(web_state, &context);

  EXPECT_OCMOCK_VERIFY(mock_scene_commands_handler());
}

// Tests that showAssistant is NOT called when navigating in the same tab,
// even if it's an AIM URL, because it doesn't have an opener.
TEST_F(CobrowseTabHelperTest, NoTriggerInSameTab) {
  GURL aim_url("https://www.google.com/search?q=test&udm=50");
  GURL non_aim_url("https://www.google.com/search?q=test");

  web::FakeWebState* web_state = CreateAndInsertWebState({});
  CobrowseTabHelper* tab_helper = CobrowseTabHelper::FromWebState(web_state);

  web_state->SetCurrentURL(aim_url);

  web::FakeNavigationContext context;
  context.SetUrl(non_aim_url);

  [[mock_scene_commands_handler() reject] showAssistant];

  tab_helper->DidStartNavigation(web_state, &context);

  EXPECT_OCMOCK_VERIFY(mock_scene_commands_handler());
}

// Tests that showAssistant is NOT called when navigating in an incognito
// browser.
TEST_F(CobrowseTabHelperTest, NoTriggerInIncognito) {
  GURL aim_url("https://www.google.com/search?q=test&udm=50");
  GURL next_url("https://www.example.com");

  // Create an opener WebState in the incognito browser.
  web::FakeWebState* incognito_opener =
      CreateAndInsertIncognitoWebState(aim_url);

  // Create a new WebState with the opener in the incognito browser.
  web::FakeWebState* incognito_web_state =
      CreateAndInsertIncognitoWebStateWithOpener({}, incognito_opener);

  CobrowseTabHelper* incognito_tab_helper =
      CobrowseTabHelper::FromWebState(incognito_web_state);

  // In an incognito browser, CobrowseBrowserAgent is not created, so the
  // delegate and scene commands handler should be null.

  web::FakeNavigationContext context;
  context.SetUrl(next_url);

  [[mock_scene_commands_handler() reject] showAssistant];

  incognito_tab_helper->DidStartNavigation(incognito_web_state, &context);

  EXPECT_OCMOCK_VERIFY(mock_scene_commands_handler());
}

// Tests that closeAssistant is NOT called when navigating to a regular search
// URL.
TEST_F(CobrowseTabHelperTest, NoCloseAssistantOnRegularSearchNavigation) {
  GURL search_url("https://www.google.com/search?q=test");

  web::FakeWebState* web_state = CreateAndInsertWebState({});
  CobrowseTabHelper* tab_helper = CobrowseTabHelper::FromWebState(web_state);

  web::FakeNavigationContext context;
  context.SetUrl(search_url);

  [[[mock_scene_commands_handler() reject] ignoringNonObjectArgs]
      closeAssistantWithReason:AssistantAimDismissalReason::kUnknown];
  [[mock_scene_commands_handler() reject] hideAssistant];

  tab_helper->DidStartNavigation(web_state, &context);

  EXPECT_OCMOCK_VERIFY(mock_scene_commands_handler());
}

// Tests that hideAssistant is NOT called when navigating to about:blank.
TEST_F(CobrowseTabHelperTest, NoHideAssistantOnAboutBlankNavigation) {
  GURL about_blank_url("about:blank");

  web::FakeWebState* web_state = CreateAndInsertWebState({});
  web_state->WasShown();
  CobrowseTabHelper* tab_helper = CobrowseTabHelper::FromWebState(web_state);

  web::FakeNavigationContext context;
  context.SetUrl(about_blank_url);

  [[[mock_scene_commands_handler() reject] ignoringNonObjectArgs]
      closeAssistantWithReason:AssistantAimDismissalReason::kUnknown];
  [[mock_scene_commands_handler() reject] hideAssistant];
  [[mock_scene_commands_handler() reject] showAssistant];
  [[mock_scene_commands_handler() reject] showAssistantInMinimizedState:YES];

  tab_helper->DidStartNavigation(web_state, &context);

  EXPECT_OCMOCK_VERIFY(mock_scene_commands_handler());
}

// Tests that showAssistant is NOT called when navigating to about:blank even
// if the opener was an AIM URL.
TEST_F(CobrowseTabHelperTest, NoTriggerFromOpenerOnAboutBlankNavigation) {
  GURL aim_url("https://www.google.com/search?q=test&udm=50");
  GURL about_blank_url("about:blank");

  web::FakeWebState* opener = CreateAndInsertWebState(aim_url);
  web::FakeWebState* web_state = CreateAndInsertWebStateWithOpener({}, opener);
  web_state->WasShown();
  CobrowseTabHelper* tab_helper = CobrowseTabHelper::FromWebState(web_state);

  web::FakeNavigationContext context;
  context.SetUrl(about_blank_url);

  [[mock_scene_commands_handler() reject] showAssistantInMinimizedState:YES];
  [[mock_scene_commands_handler() reject] hideAssistant];

  tab_helper->DidStartNavigation(web_state, &context);

  EXPECT_OCMOCK_VERIFY(mock_scene_commands_handler());
}

// Tests that hideAssistant is called when navigating to an AIM search URL.
TEST_F(CobrowseTabHelperTest, HideAssistantOnAimSearchNavigation) {
  GURL aim_search_url("https://www.google.com/search?q=test&udm=50");

  web::FakeWebState* web_state = CreateAndInsertWebState({});
  web_state->WasShown();
  CobrowseTabHelper* tab_helper = CobrowseTabHelper::FromWebState(web_state);

  web::FakeNavigationContext context;
  context.SetUrl(aim_search_url);

  OCMExpect([mock_scene_commands_handler() hideAssistant]);

  tab_helper->DidStartNavigation(web_state, &context);

  EXPECT_OCMOCK_VERIFY(mock_scene_commands_handler());
}

// Tests that hideAssistant is called when navigating to an AIM Zero State
// search URL.
TEST_F(CobrowseTabHelperTest, HideAssistantOnAimZeroStateSearchNavigation) {
  GURL aim_zero_state_url("https://www.google.com/?udm=50");

  web::FakeWebState* web_state = CreateAndInsertWebState({});
  web_state->WasShown();
  CobrowseTabHelper* tab_helper = CobrowseTabHelper::FromWebState(web_state);

  web::FakeNavigationContext context;
  context.SetUrl(aim_zero_state_url);

  OCMExpect([mock_scene_commands_handler() hideAssistant]);

  tab_helper->DidStartNavigation(web_state, &context);

  EXPECT_OCMOCK_VERIFY(mock_scene_commands_handler());
}

// Tests that hideAssistant is called when navigating to the NTP, and
// showAssistant is restored when navigating to a normal web page.
TEST_F(CobrowseTabHelperTest, HideOnNtpAndRestoreOnNormalNavigation) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kEnableCobrowseOnAimSrpTap);

  GURL aim_url("https://www.google.com/search?q=test&udm=50");
  GURL ntp_url("chrome://newtab");
  GURL normal_url("https://www.example.com");

  web::FakeWebState* opener = CreateAndInsertWebState(aim_url);

  web::FakeWebState* web_state = CreateAndInsertWebStateWithOpener({}, opener);
  web_state->WasShown();

  CobrowseTabHelper* tab_helper = CobrowseTabHelper::FromWebState(web_state);

  // 1. Start session by navigating to a normal page.
  web::FakeNavigationContext context1;
  context1.SetUrl(normal_url);
  OCMExpect([mock_scene_commands_handler() showAssistantInMinimizedState:YES]);
  tab_helper->DidStartNavigation(web_state, &context1);
  EXPECT_OCMOCK_VERIFY(mock_scene_commands_handler());

  // 2. Navigate to NTP -> should hide.
  web::FakeNavigationContext context2;
  context2.SetUrl(ntp_url);
  OCMExpect([mock_scene_commands_handler() hideAssistant]);
  tab_helper->DidStartNavigation(web_state, &context2);
  EXPECT_OCMOCK_VERIFY(mock_scene_commands_handler());

  // 3. Navigate to a normal page again -> should restore (show).
  web::FakeNavigationContext context3;
  context3.SetUrl(normal_url);
  OCMExpect([mock_scene_commands_handler() showAssistantInMinimizedState:YES]);
  tab_helper->DidStartNavigation(web_state, &context3);
  EXPECT_OCMOCK_VERIFY(mock_scene_commands_handler());
}

// Tests that showAssistant is NOT called when navigating in a new tab from an
// AIM URL if Cobrowse is ineligible at runtime (even if the feature flag is
// enabled).
TEST_F(CobrowseTabHelperTest, NoTriggerWhenNotEligible) {
  MockAimEligibilityService* service = static_cast<MockAimEligibilityService*>(
      IOSChromeAimEligibilityServiceFactory::GetForProfile(profile()));
  EXPECT_CALL(*service, IsCobrowseEligible())
      .WillRepeatedly(testing::Return(false));

  GURL aim_url("https://www.google.com/search?q=test&udm=50");
  GURL next_url("https://www.example.com");

  web::FakeWebState* opener = CreateAndInsertWebState(aim_url);
  web::FakeWebState* web_state = CreateAndInsertWebStateWithOpener({}, opener);

  CobrowseTabHelper* tab_helper = CobrowseTabHelper::FromWebState(web_state);
  ASSERT_NE(tab_helper, nullptr);

  web::FakeNavigationContext context;
  context.SetUrl(next_url);

  [[mock_scene_commands_handler() reject] showAssistant];

  tab_helper->DidStartNavigation(web_state, &context);

  EXPECT_OCMOCK_VERIFY(mock_scene_commands_handler());
}

// Tests that SetCobrowseContext rejects a context update with an empty query
// UNLESS the context has attached items.
TEST_F(CobrowseTabHelperTest,
       SetCobrowseContextRejectsEmptyQueryUnlessHasAttachments) {
  // 1. Initial valid context.
  GURL valid_url("https://www.google.com/search?q=valid&udm=50");
  CobrowseContext* valid_context =
      [[CobrowseContext alloc] initWithURL:valid_url];
  agent()->SetCobrowseContext(valid_context);
  EXPECT_EQ(agent()->GetCobrowseContext(), valid_context);

  // 2. Empty query context WITHOUT attachments should be REJECTED.
  GURL empty_query_url("https://www.google.com/search?q=&udm=50");
  CobrowseContext* empty_query_context =
      [[CobrowseContext alloc] initWithURL:empty_query_url];
  agent()->SetCobrowseContext(empty_query_context);
  // The agent should ignore the empty query context and keep the valid one.
  EXPECT_EQ(agent()->GetCobrowseContext(), valid_context);

  // 3. Empty query context WITH attachments should be ACCEPTED.
  CobrowseContext* empty_query_with_attachment_context =
      [[CobrowseContext alloc] initWithURL:empty_query_url];
  // Mock an attachment item. A non-empty array is sufficient.
  empty_query_with_attachment_context.attachedTabItems =
      @[ [[NSObject alloc] init] ];

  agent()->SetCobrowseContext(empty_query_with_attachment_context);
  EXPECT_EQ(agent()->GetCobrowseContext(), empty_query_with_attachment_context);

  // 4. Empty query context WITH valid server session tokens should be ACCEPTED.
  GURL valid_session_url("https://www.google.com/search?q=&udm=50&cinpts=123");
  CobrowseContext* valid_session_context =
      [[CobrowseContext alloc] initWithURL:valid_session_url];
  agent()->SetCobrowseContext(valid_session_context);
  // The agent should accept the update because it has a valid session token,
  // even without attachments.
  EXPECT_EQ(agent()->GetCobrowseContext(), valid_session_context);

  // 5. If transitioning from a non-empty query to an empty query without
  // attachments, it should be REJECTED (simulates the chip tap bug).
  // First, set a valid non-empty query context.
  GURL valid_query_url("https://www.google.com/search?q=hello&udm=50");
  CobrowseContext* valid_query_context =
      [[CobrowseContext alloc] initWithURL:valid_query_url];
  agent()->SetCobrowseContext(valid_query_context);
  EXPECT_EQ(agent()->GetCobrowseContext(), valid_query_context);

  // Now, attempt to transition to an empty query with session tokens.
  GURL buggy_chip_url("https://www.google.com/search?q=&udm=50&mstk=abc");
  CobrowseContext* buggy_chip_context =
      [[CobrowseContext alloc] initWithURL:buggy_chip_url];
  agent()->SetCobrowseContext(buggy_chip_context);
  // The agent should REJECT the update because the transition is from a
  // valid query to an empty query without attachments, simulating the chip tap
  // bug.
  EXPECT_EQ(agent()->GetCobrowseContext(), valid_query_context);
}

// Tests that a cross-document navigation closes the assistant and terminates
// the session when `kEphemeralBottomSheet` is enabled.
TEST_F(CobrowseTabHelperTest,
       CloseAssistantOnCrossDocumentNavigationWhenEphemeral) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kEphemeralBottomSheet);

  web::FakeWebState* web_state =
      CreateAndInsertWebState(GURL("https://www.example.com"));
  web_state->WasShown();
  agent()->SetSessionActive(true);
  CobrowseTabHelper* tab_helper = CobrowseTabHelper::FromWebState(web_state);

  web::FakeNavigationContext context;
  context.SetUrl(GURL("https://www.example.com/next"));
  context.SetIsSameDocument(false);

  OCMExpect([mock_scene_commands_handler()
      closeAssistantWithReason:AssistantAimDismissalReason::
                                   kWebpageNavigation]);

  tab_helper->DidStartNavigation(web_state, &context);

  EXPECT_OCMOCK_VERIFY(mock_scene_commands_handler());
  EXPECT_FALSE(agent()->IsSessionActive());
}

// Tests that a reload closes the assistant and terminates the session when
// `kEphemeralBottomSheet` is enabled.
TEST_F(CobrowseTabHelperTest, CloseAssistantOnReloadWhenEphemeral) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kEphemeralBottomSheet);

  web::FakeWebState* web_state =
      CreateAndInsertWebState(GURL("https://www.example.com"));
  web_state->WasShown();
  agent()->SetSessionActive(true);
  CobrowseTabHelper* tab_helper = CobrowseTabHelper::FromWebState(web_state);

  web::FakeNavigationContext context;
  context.SetUrl(GURL("https://www.example.com"));
  context.SetPageTransition(ui::PAGE_TRANSITION_RELOAD);
  context.SetIsSameDocument(false);

  OCMExpect([mock_scene_commands_handler()
      closeAssistantWithReason:AssistantAimDismissalReason::kWebpageReload]);

  tab_helper->DidStartNavigation(web_state, &context);

  EXPECT_OCMOCK_VERIFY(mock_scene_commands_handler());
  EXPECT_FALSE(agent()->IsSessionActive());
}

// Tests that a cross-document back/forward navigation to a previously reloaded
// history entry closes the assistant with `kWebpageNavigation` (rather than
// `kWebpageReload`) and terminates the session when `kEphemeralBottomSheet` is
// enabled.
TEST_F(CobrowseTabHelperTest,
       CloseAssistantWithWebpageNavigationOnBackForwardReloadWhenEphemeral) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kEphemeralBottomSheet);

  web::FakeWebState* web_state =
      CreateAndInsertWebState(GURL("https://www.example.com"));
  web_state->WasShown();
  agent()->SetSessionActive(true);
  CobrowseTabHelper* tab_helper = CobrowseTabHelper::FromWebState(web_state);

  web::FakeNavigationContext context;
  context.SetUrl(GURL("https://www.example.com/previous"));
  context.SetPageTransition(ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_RELOAD | ui::PAGE_TRANSITION_FORWARD_BACK));
  context.SetIsSameDocument(false);

  OCMExpect([mock_scene_commands_handler()
      closeAssistantWithReason:AssistantAimDismissalReason::
                                   kWebpageNavigation]);

  tab_helper->DidStartNavigation(web_state, &context);

  EXPECT_OCMOCK_VERIFY(mock_scene_commands_handler());
  EXPECT_FALSE(agent()->IsSessionActive());
}

// Tests that same-document navigations (such as anchor jumps, `pushState`, and
// `replaceState`) do not close the assistant when `kEphemeralBottomSheet` is
// enabled.
TEST_F(CobrowseTabHelperTest,
       NoCloseAssistantOnSameDocumentNavigationWhenEphemeral) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kEphemeralBottomSheet);
  base::HistogramTester histogram_tester;

  web::FakeWebState* web_state =
      CreateAndInsertWebState(GURL("https://www.example.com"));
  web_state->WasShown();
  agent()->SetSessionActive(true);
  CobrowseTabHelper* tab_helper = CobrowseTabHelper::FromWebState(web_state);

  [[[mock_scene_commands_handler() reject] ignoringNonObjectArgs]
      closeAssistantWithReason:AssistantAimDismissalReason::kUnknown];

  // Simulate `pushState` / anchor navigation (`PAGE_TRANSITION_LINK`).
  web::FakeNavigationContext push_state_context;
  push_state_context.SetUrl(GURL("https://www.example.com?pushed"));
  push_state_context.SetPageTransition(ui::PAGE_TRANSITION_LINK);
  push_state_context.SetIsSameDocument(true);
  tab_helper->DidStartNavigation(web_state, &push_state_context);
  EXPECT_TRUE(agent()->IsSessionActive());

  // Simulate `replaceState` (`PAGE_TRANSITION_CLIENT_REDIRECT`).
  web::FakeNavigationContext replace_state_context;
  replace_state_context.SetUrl(GURL("https://www.example.com?replaced"));
  replace_state_context.SetPageTransition(ui::PAGE_TRANSITION_CLIENT_REDIRECT);
  replace_state_context.SetIsSameDocument(true);
  tab_helper->DidStartNavigation(web_state, &replace_state_context);
  EXPECT_TRUE(agent()->IsSessionActive());

  EXPECT_OCMOCK_VERIFY(mock_scene_commands_handler());
  // Both same-document navigations occurred in the same session, so the
  // preserved event is logged once per session.
  histogram_tester.ExpectUniqueSample(
      kAssistantAimEphemeralPreservedEventHistogram,
      AssistantAimEphemeralPreservedEvent::kSameDocumentNavigation, 1);
}

// Tests that a same-document back/forward navigation to an entry whose stored
// transition is `PAGE_TRANSITION_RELOAD` combined with
// `PAGE_TRANSITION_FORWARD_BACK` does not close the assistant when
// `kEphemeralBottomSheet` is enabled.
TEST_F(CobrowseTabHelperTest,
       NoCloseAssistantOnSameDocumentBackForwardReloadWhenEphemeral) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kEphemeralBottomSheet);
  base::HistogramTester histogram_tester;

  web::FakeWebState* web_state =
      CreateAndInsertWebState(GURL("https://www.example.com#section"));
  web_state->WasShown();
  agent()->SetSessionActive(true);
  CobrowseTabHelper* tab_helper = CobrowseTabHelper::FromWebState(web_state);

  web::FakeNavigationContext context;
  context.SetUrl(GURL("https://www.example.com"));
  context.SetPageTransition(ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_RELOAD | ui::PAGE_TRANSITION_FORWARD_BACK));
  context.SetIsSameDocument(true);

  [[[mock_scene_commands_handler() reject] ignoringNonObjectArgs]
      closeAssistantWithReason:AssistantAimDismissalReason::kUnknown];

  tab_helper->DidStartNavigation(web_state, &context);

  EXPECT_OCMOCK_VERIFY(mock_scene_commands_handler());
  EXPECT_TRUE(agent()->IsSessionActive());
  histogram_tester.ExpectUniqueSample(
      kAssistantAimEphemeralPreservedEventHistogram,
      AssistantAimEphemeralPreservedEvent::kSameDocumentNavigation, 1);
}

// Tests that a cross-document client redirect does not close the assistant when
// `kEphemeralBottomSheet` is enabled.
TEST_F(CobrowseTabHelperTest, NoCloseAssistantOnClientRedirectWhenEphemeral) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kEphemeralBottomSheet);
  base::HistogramTester histogram_tester;

  web::FakeWebState* web_state =
      CreateAndInsertWebState(GURL("https://www.example.com"));
  web_state->WasShown();
  agent()->SetSessionActive(true);
  CobrowseTabHelper* tab_helper = CobrowseTabHelper::FromWebState(web_state);

  web::FakeNavigationContext context;
  context.SetUrl(GURL("https://www.example.com/redirected"));
  context.SetPageTransition(ui::PAGE_TRANSITION_CLIENT_REDIRECT);
  context.SetIsSameDocument(false);

  [[[mock_scene_commands_handler() reject] ignoringNonObjectArgs]
      closeAssistantWithReason:AssistantAimDismissalReason::kUnknown];

  tab_helper->DidStartNavigation(web_state, &context);

  EXPECT_OCMOCK_VERIFY(mock_scene_commands_handler());
  EXPECT_TRUE(agent()->IsSessionActive());
  histogram_tester.ExpectUniqueSample(
      kAssistantAimEphemeralPreservedEventHistogram,
      AssistantAimEphemeralPreservedEvent::kRedirect, 1);
}

// Tests that a cross-document navigation does not close the assistant when
// `kEphemeralBottomSheet` is disabled.
TEST_F(CobrowseTabHelperTest,
       NoCloseAssistantOnNavigationWhenEphemeralDisabled) {
  web::FakeWebState* web_state =
      CreateAndInsertWebState(GURL("https://www.example.com"));
  web_state->WasShown();
  agent()->SetSessionActive(true);
  CobrowseTabHelper* tab_helper = CobrowseTabHelper::FromWebState(web_state);

  web::FakeNavigationContext context;
  context.SetUrl(GURL("https://www.example.com/next"));
  context.SetIsSameDocument(false);

  [[[mock_scene_commands_handler() reject] ignoringNonObjectArgs]
      closeAssistantWithReason:AssistantAimDismissalReason::kUnknown];

  tab_helper->DidStartNavigation(web_state, &context);

  EXPECT_OCMOCK_VERIFY(mock_scene_commands_handler());
  EXPECT_TRUE(agent()->IsSessionActive());
}

// Tests that a pending `ShowAssistant` task posted from `WasShown` does not
// re-open the assistant if the session was terminated before the task runs.
TEST_F(CobrowseTabHelperTest, WasShownDoesNotShowAssistantAfterSessionEnded) {
  web::FakeWebState* web_state =
      CreateAndInsertWebState(GURL("https://www.example.com"));
  agent()->SetSessionActive(true);

  [[mock_scene_commands_handler() reject] showAssistant];

  // Showing the WebState posts `ShowAssistant` asynchronously.
  web_state->WasShown();

  // Terminate the session before the posted task executes.
  agent()->SetSessionActive(false);

  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();

  EXPECT_OCMOCK_VERIFY(mock_scene_commands_handler());
}

// Tests that an uncommitted AIM navigation does not update the active cobrowse
// context or persist its thread ID to prefs.
TEST_F(CobrowseTabHelperTest, DoesNotUpdateContextOnUncommittedAimNavigation) {
  GURL initial_url(
      "https://www.google.com/search?udm=50&q=initial&mtid=initial_mtid&"
      "mstk=initial_mstk");
  agent()->SetCobrowseContext(
      [[CobrowseContext alloc] initWithURL:initial_url]);
  agent()->SetSessionActive(true);

  web::FakeWebState* web_state =
      CreateAndInsertWebState(GURL("https://www.example.com/page"));
  web_state->WasShown();
  CobrowseTabHelper* tab_helper = CobrowseTabHelper::FromWebState(web_state);

  web::FakeNavigationContext context;
  context.SetUrl(
      GURL("https://www.google.com/search?udm=50&q=uncommitted&mtid=bad_mtid&"
           "mstk=bad_mstk"));
  context.SetIsRendererInitiated(true);
  context.SetHasCommitted(false);

  OCMExpect([mock_scene_commands_handler() hideAssistant]);
  tab_helper->DidStartNavigation(web_state, &context);
  tab_helper->DidFinishNavigation(web_state, &context);

  EXPECT_OCMOCK_VERIFY(mock_scene_commands_handler());
  EXPECT_NSEQ(agent()->GetCobrowseContext().searchQuery, @"initial");
  EXPECT_NSEQ(agent()->GetCobrowseContext().serverID, @"initial_mtid");
  const base::DictValue& session_map =
      profile()->GetPrefs()->GetDict(prefs::kCobrowseSessionActiveMap);
  const base::DictValue* session_dict =
      session_map.FindDict(scene_state().sceneSessionID);
  ASSERT_NE(session_dict, nullptr);
  EXPECT_EQ(session_dict->FindStr("mtid"), "initial_mtid");
}

// Tests that a download AIM navigation does not update the active cobrowse
// context.
TEST_F(CobrowseTabHelperTest, DoesNotUpdateContextOnDownloadAimNavigation) {
  GURL initial_url(
      "https://www.google.com/search?udm=50&q=initial&mtid=initial_mtid");
  agent()->SetCobrowseContext(
      [[CobrowseContext alloc] initWithURL:initial_url]);
  agent()->SetSessionActive(true);

  web::FakeWebState* web_state = CreateAndInsertWebState(initial_url);
  web_state->WasShown();
  CobrowseTabHelper* tab_helper = CobrowseTabHelper::FromWebState(web_state);

  web::FakeNavigationContext context;
  context.SetUrl(
      GURL("https://www.google.com/search?udm=50&q=download&mtid=bad_mtid"));
  context.SetHasCommitted(true);
  context.SetIsDownload(true);

  OCMExpect([mock_scene_commands_handler() hideAssistant]);
  tab_helper->DidStartNavigation(web_state, &context);
  tab_helper->DidFinishNavigation(web_state, &context);

  EXPECT_OCMOCK_VERIFY(mock_scene_commands_handler());
  EXPECT_NSEQ(agent()->GetCobrowseContext().searchQuery, @"initial");
  EXPECT_NSEQ(agent()->GetCobrowseContext().serverID, @"initial_mtid");
}

// Tests that a committed error page for an AIM URL does not update the active
// cobrowse context.
TEST_F(CobrowseTabHelperTest,
       DoesNotUpdateContextOnCommittedErrorPageAimNavigation) {
  GURL initial_url(
      "https://www.google.com/search?udm=50&q=initial&mtid=initial_mtid");
  agent()->SetCobrowseContext(
      [[CobrowseContext alloc] initWithURL:initial_url]);
  agent()->SetSessionActive(true);

  web::FakeWebState* web_state = CreateAndInsertWebState(initial_url);
  web_state->WasShown();
  CobrowseTabHelper* tab_helper = CobrowseTabHelper::FromWebState(web_state);

  web::FakeNavigationContext context;
  context.SetUrl(
      GURL("https://www.google.com/search?udm=50&q=failed&mtid=bad_mtid"));
  context.SetHasCommitted(true);
  context.SetError([NSError errorWithDomain:NSURLErrorDomain
                                       code:NSURLErrorNotConnectedToInternet
                                   userInfo:nil]);

  OCMExpect([mock_scene_commands_handler() hideAssistant]);
  tab_helper->DidStartNavigation(web_state, &context);
  tab_helper->DidFinishNavigation(web_state, &context);

  EXPECT_OCMOCK_VERIFY(mock_scene_commands_handler());
  EXPECT_NSEQ(agent()->GetCobrowseContext().searchQuery, @"initial");
  EXPECT_NSEQ(agent()->GetCobrowseContext().serverID, @"initial_mtid");
}

// Tests that reloading an AIM URL does not update the active cobrowse context.
TEST_F(CobrowseTabHelperTest, DoesNotUpdateContextOnReloadAimNavigation) {
  GURL initial_url(
      "https://www.google.com/search?udm=50&q=initial&mtid=initial_mtid");
  agent()->SetCobrowseContext(
      [[CobrowseContext alloc] initWithURL:initial_url]);
  agent()->SetSessionActive(true);

  web::FakeWebState* web_state = CreateAndInsertWebState(initial_url);
  web_state->WasShown();
  CobrowseTabHelper* tab_helper = CobrowseTabHelper::FromWebState(web_state);

  web::FakeNavigationContext context;
  context.SetUrl(
      GURL("https://www.google.com/search?udm=50&q=reloaded&mtid=bad_mtid"));
  context.SetPageTransition(ui::PAGE_TRANSITION_RELOAD);
  context.SetHasCommitted(true);

  tab_helper->DidStartNavigation(web_state, &context);
  tab_helper->DidFinishNavigation(web_state, &context);

  EXPECT_NSEQ(agent()->GetCobrowseContext().searchQuery, @"initial");
  EXPECT_NSEQ(agent()->GetCobrowseContext().serverID, @"initial_mtid");
}

// Tests that committed AIM navigations (cross-document, same-document
// follow-ups, and back/forward) update the active cobrowse context only after
// committing.
TEST_F(CobrowseTabHelperTest, UpdatesContextOnCommittedAimNavigation) {
  GURL initial_url(
      "https://www.google.com/search?udm=50&q=initial&mtid=mtid_1");
  agent()->SetCobrowseContext(
      [[CobrowseContext alloc] initWithURL:initial_url]);
  agent()->SetSessionActive(true);

  web::FakeWebState* web_state =
      CreateAndInsertWebState(GURL("https://www.example.com"));
  web_state->WasShown();
  CobrowseTabHelper* tab_helper = CobrowseTabHelper::FromWebState(web_state);

  // Cross-document AIM navigation updates context on finish, not start.
  web::FakeNavigationContext cross_doc_context;
  cross_doc_context.SetUrl(
      GURL("https://www.google.com/search?udm=50&q=updated&mtid=mtid_2"));
  cross_doc_context.SetHasCommitted(true);

  OCMExpect([mock_scene_commands_handler() hideAssistant]);
  tab_helper->DidStartNavigation(web_state, &cross_doc_context);
  EXPECT_NSEQ(agent()->GetCobrowseContext().searchQuery, @"initial");

  tab_helper->DidFinishNavigation(web_state, &cross_doc_context);
  EXPECT_NSEQ(agent()->GetCobrowseContext().searchQuery, @"updated");
  EXPECT_NSEQ(agent()->GetCobrowseContext().serverID, @"mtid_2");

  // Same-document follow-up AIM navigation updates context on finish.
  web::FakeNavigationContext same_doc_context;
  same_doc_context.SetUrl(
      GURL("https://www.google.com/search?udm=50&q=followup&mtid=mtid_3"));
  same_doc_context.SetIsRendererInitiated(true);
  same_doc_context.SetIsSameDocument(true);
  same_doc_context.SetHasCommitted(true);

  OCMExpect([mock_scene_commands_handler() hideAssistant]);
  tab_helper->DidStartNavigation(web_state, &same_doc_context);
  EXPECT_NSEQ(agent()->GetCobrowseContext().searchQuery, @"updated");

  tab_helper->DidFinishNavigation(web_state, &same_doc_context);
  EXPECT_NSEQ(agent()->GetCobrowseContext().searchQuery, @"followup");
  EXPECT_NSEQ(agent()->GetCobrowseContext().serverID, @"mtid_3");

  // Back/forward navigation to an AIM page updates context on finish.
  web::FakeNavigationContext back_forward_context;
  back_forward_context.SetUrl(initial_url);
  back_forward_context.SetPageTransition(ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_LINK | ui::PAGE_TRANSITION_FORWARD_BACK));
  back_forward_context.SetHasCommitted(true);

  OCMExpect([mock_scene_commands_handler() hideAssistant]);
  tab_helper->DidStartNavigation(web_state, &back_forward_context);
  EXPECT_NSEQ(agent()->GetCobrowseContext().searchQuery, @"followup");

  tab_helper->DidFinishNavigation(web_state, &back_forward_context);
  EXPECT_OCMOCK_VERIFY(mock_scene_commands_handler());
  EXPECT_NSEQ(agent()->GetCobrowseContext().searchQuery, @"initial");
  EXPECT_NSEQ(agent()->GetCobrowseContext().serverID, @"mtid_1");
}
