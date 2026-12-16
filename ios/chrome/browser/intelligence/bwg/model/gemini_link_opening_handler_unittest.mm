// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/model/gemini_link_opening_handler.h"

#import <UIKit/UIKit.h>

#import <memory>
#import <string_view>

#import "base/memory/raw_ptr.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/metrics/user_action_tester.h"
#import "base/test/run_until.h"
#import "base/test/scoped_feature_list.h"
#import "base/values.h"
#import "components/policy/core/browser/url_list/policy_blocklist_service.h"
#import "components/policy/core/browser/url_list/url_blocklist_manager.h"
#import "components/policy/core/browser/url_list/url_list_policy_pref_names.h"
#import "components/prefs/pref_service.h"
#import "components/search_engines/template_url.h"
#import "components/search_engines/template_url_data.h"
#import "components/search_engines/template_url_service.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/policy_url_blocking/model/policy_url_blocking_service_factory.h"
#import "ios/chrome/browser/search_engines/model/template_url_service_factory.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/shared/public/commands/open_new_tab_command.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/url_loading/model/fake_url_loading_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_notifier_browser_agent.h"
#import "ios/web/public/test/web_task_environment.h"
#import "net/base/apple/url_conversions.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "url/gurl.h"

namespace {

constexpr char kTestURL[] = "https://www.example.com/";

}  // namespace

// Test fixture for GeminiLinkOpeningHandler.
class GeminiLinkOpeningHandlerTest : public PlatformTest {
 protected:
  GeminiLinkOpeningHandlerTest() {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        ios::TemplateURLServiceFactory::GetInstance(),
        ios::TemplateURLServiceFactory::GetDefaultFactory());
    profile_ = std::move(builder).Build();
    browser_ = std::make_unique<TestBrowser>(profile_.get());

    // Create the notifier and inject the fake URL loading browser agent.
    UrlLoadingNotifierBrowserAgent::CreateForBrowser(browser_.get());
    FakeUrlLoadingBrowserAgent::InjectForBrowser(browser_.get());

    // Get the fake URL loader from the browser.
    url_loader_ = FakeUrlLoadingBrowserAgent::FromUrlLoadingBrowserAgent(
        UrlLoadingBrowserAgent::FromBrowser(browser_.get()));
    policy_blocklist_service_ =
        PolicyBlocklistServiceFactory::GetForProfile(profile_.get());
    template_url_service_ =
        ios::TemplateURLServiceFactory::GetForProfile(profile_.get());

    mock_application_ = OCMClassMock([UIApplication class]);
    OCMStub([mock_application_ sharedApplication]).andReturn(mock_application_);

    mock_scene_commands_handler_ = OCMProtocolMock(@protocol(SceneCommands));
    mock_gemini_commands_handler_ = OCMProtocolMock(@protocol(GeminiCommands));

    // Initialize the link opening handler with the fake loader, profile
    // services, and mock command handlers.
    link_opening_handler_ = [[GeminiLinkOpeningHandler alloc]
             initWithURLLoader:url_loader_
        policyBlocklistService:policy_blocklist_service_
            templateURLService:template_url_service_];
    link_opening_handler_.sceneHandler = mock_scene_commands_handler_;
    link_opening_handler_.geminiHandler = mock_gemini_commands_handler_;
  }

  ~GeminiLinkOpeningHandlerTest() override {
    [link_opening_handler_ disconnect];
    [mock_application_ stopMocking];
  }

  // Expects `UIApplication` to attempt opening `expected_url` with
  // `UIApplicationOpenURLOptionUniversalLinksOnly: @YES` and invokes its
  // completion handler with `opened`.
  void ExpectUniversalLinkAttempt(std::string_view expected_url, bool opened) {
    NSURL* expected_nsurl = net::NSURLWithGURL(GURL(expected_url));
    OCMExpect(
        [mock_application_ openURL:expected_nsurl
                           options:@{
                             UIApplicationOpenURLOptionUniversalLinksOnly : @YES
                           }
                 completionHandler:[OCMArg isNotNil]])
        .andDo(^(NSInvocation* invocation) {
          void* raw_completion = nullptr;
          [invocation getArgument:&raw_completion atIndex:4];
          void (^completion)(BOOL) = (__bridge void (^)(BOOL))raw_completion;
          ASSERT_TRUE(completion);
          completion(opened ? YES : NO);
        });
  }

  // Rejects any call to `UIApplication openURL:options:completionHandler:`.
  void RejectUniversalLinkAttempt() {
    [[mock_application_ reject] openURL:[OCMArg any]
                                options:[OCMArg any]
                      completionHandler:[OCMArg any]];
  }

  // Configures Google as the default search provider on
  // `template_url_service_`.
  void ConfigureGoogleDefaultSearchProvider() {
    ASSERT_TRUE(template_url_service_);
    template_url_service_->Load();
    TemplateURLData google_data;
    google_data.SetShortName(u"Google");
    google_data.SetKeyword(u"google.com");
    google_data.SetURL("https://www.google.com/search?q={searchTerms}");
    TemplateURL* google_url =
        template_url_service_->Add(std::make_unique<TemplateURL>(google_data));
    ASSERT_TRUE(google_url);
    template_url_service_->SetUserSelectedDefaultSearchProvider(google_url);
  }

  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  raw_ptr<FakeUrlLoadingBrowserAgent> url_loader_ = nullptr;
  raw_ptr<PolicyBlocklistService> policy_blocklist_service_ = nullptr;
  raw_ptr<TemplateURLService> template_url_service_ = nullptr;
  id mock_application_;
  id mock_scene_commands_handler_;
  id mock_gemini_commands_handler_;
  base::UserActionTester user_action_tester_;
  GeminiLinkOpeningHandler* link_opening_handler_;
};

// Tests that when Copresence is enabled, openURLInNewTab uses
// URLLoadingAgent to load the correct URL.
TEST_F(GeminiLinkOpeningHandlerTest, TestOpenURLInNewTabWithCopresence) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{kPageActionMenu},
      /*disabled_features=*/{});
  ExpectUniversalLinkAttempt(kTestURL, /*opened=*/false);

  [link_opening_handler_ openURLInNewTab:@(kTestURL)];

  // Verify the URL was passed to the loader.
  EXPECT_OCMOCK_VERIFY(mock_application_);
  EXPECT_EQ(kTestURL, url_loader_->last_params.web_params.url.spec());
}

// Tests that closePresentedViewsAndOpenURLInNewTab calls the Scene Command
// openURLInNewTab to load the correct URL.
TEST_F(GeminiLinkOpeningHandlerTest, TestClosePresentedViewsAndOpenURL) {
  RejectUniversalLinkAttempt();
  // Expect that openURLInNewTab is called with the correct URL.
  OCMExpect([mock_scene_commands_handler_
      closePresentedViewsAndOpenURL:[OCMArg checkWithBlock:^BOOL(
                                                OpenNewTabCommand* command) {
        return command.URL.spec() == kTestURL;
      }]]);

  [link_opening_handler_ closePresentedViewsAndOpenURLInNewTab:@(kTestURL)];

  EXPECT_OCMOCK_VERIFY(mock_application_);
  EXPECT_OCMOCK_VERIFY(mock_scene_commands_handler_);
}

// Tests that openURLInNewTab records the appropriate user action.
TEST_F(GeminiLinkOpeningHandlerTest, TestOpenURLInNewTabRecordsUserAction) {
  ExpectUniversalLinkAttempt(kTestURL, /*opened=*/false);

  [link_opening_handler_ openURLInNewTab:@(kTestURL)];

  // Verify that the URL opened user action was recorded.
  EXPECT_OCMOCK_VERIFY(mock_application_);
  EXPECT_EQ(1, user_action_tester_.GetActionCount("MobileGeminiURLOpened"));
}

// Tests that closePresentedViewsAndOpenURLInNewTab records the appropriate user
// action.
TEST_F(GeminiLinkOpeningHandlerTest,
       TestClosePresentedViewsAndOpenURLRecordsUserAction) {
  [link_opening_handler_ closePresentedViewsAndOpenURLInNewTab:@(kTestURL)];

  // Verify that the URL opened user action was recorded.
  EXPECT_EQ(1, user_action_tester_.GetActionCount("MobileGeminiURLOpened"));
}

// Tests that openURLInNewTab handles empty URL gracefully.
TEST_F(GeminiLinkOpeningHandlerTest, TestOpenURLInNewTabWithEmptyURL) {
  RejectUniversalLinkAttempt();

  [link_opening_handler_ openURLInNewTab:@""];

  // The URL will be invalid so the loader should not be called.
  EXPECT_OCMOCK_VERIFY(mock_application_);
  EXPECT_FALSE(url_loader_->last_params.web_params.url.is_valid());
  EXPECT_TRUE(url_loader_->last_params.web_params.url.is_empty());
}

// Tests that closePresentedViewsAndOpenURLInNewTab handles empty URL
// gracefully.
TEST_F(GeminiLinkOpeningHandlerTest,
       TestClosePresentedViewsAndOpenURLWithEmptyURL) {
  // Expect that openURLInNewTab is not called.
  [[mock_scene_commands_handler_ reject]
      closePresentedViewsAndOpenURL:[OCMArg any]];

  [link_opening_handler_ closePresentedViewsAndOpenURLInNewTab:@""];

  EXPECT_OCMOCK_VERIFY(mock_scene_commands_handler_);
}

// Tests that opening a URL calls minimizeGeminiIfInvoked on GeminiCommands.
TEST_F(GeminiLinkOpeningHandlerTest, TestOpenURLCallsMinimizeGeminiIfInvoked) {
  ExpectUniversalLinkAttempt(kTestURL, /*opened=*/false);
  OCMExpect([mock_gemini_commands_handler_ minimizeGeminiIfInvoked]);

  [link_opening_handler_ openURLInNewTab:@(kTestURL)];

  EXPECT_OCMOCK_VERIFY(mock_application_);
  EXPECT_OCMOCK_VERIFY(mock_gemini_commands_handler_);
}

// Tests that opening an invalid URL does not call minimizeGeminiIfInvoked.
TEST_F(GeminiLinkOpeningHandlerTest,
       TestOpenInvalidURLDoesNotCallMinimizeGeminiIfInvoked) {
  [[mock_gemini_commands_handler_ reject] minimizeGeminiIfInvoked];

  [link_opening_handler_ openURLInNewTab:@""];

  EXPECT_OCMOCK_VERIFY(mock_gemini_commands_handler_);
}

// Test that openImmersiveLearningCardURLInWebModal: forwards the URL to
// GeminiCommands.
TEST_F(GeminiLinkOpeningHandlerTest,
       TestOpenImmersiveLearningCardURLInWebModal) {
  // OCMock compares C++ reference args by address, so capture the URL instead.
  __block GURL opened_url;
  OCMExpect([mock_gemini_commands_handler_ showGeminiWebModalForURL:GURL()])
      .ignoringNonObjectArgs()
      .andDo(^(NSInvocation* invocation) {
        const GURL* url = nullptr;
        [invocation getArgument:&url atIndex:2];
        opened_url = *url;
      });

  [link_opening_handler_
      openImmersiveLearningCardURLInWebModal:[NSURL URLWithString:@(kTestURL)]];

  EXPECT_OCMOCK_VERIFY(mock_gemini_commands_handler_);
  EXPECT_EQ(GURL(kTestURL), opened_url);
}

// Test that openImmersiveLearningCardURLInWebModal: records the URL opened and
// web modal opened user actions.
TEST_F(GeminiLinkOpeningHandlerTest,
       TestOpenImmersiveLearningCardURLInWebModalRecordsUserAction) {
  [link_opening_handler_
      openImmersiveLearningCardURLInWebModal:[NSURL URLWithString:@(kTestURL)]];

  EXPECT_EQ(1, user_action_tester_.GetActionCount("MobileGeminiURLOpened"));
  EXPECT_EQ(1, user_action_tester_.GetActionCount(
                   "MobileGeminiImmersiveLearningCardWebModalOpened"));
}

// Test that openImmersiveLearningCardURLInWebModal: ignores a nil URL.
TEST_F(GeminiLinkOpeningHandlerTest,
       TestOpenImmersiveLearningCardURLInWebModalWithNilURL) {
  [[[mock_gemini_commands_handler_ reject] ignoringNonObjectArgs]
      showGeminiWebModalForURL:GURL()];

  [link_opening_handler_ openImmersiveLearningCardURLInWebModal:nil];

  EXPECT_OCMOCK_VERIFY(mock_gemini_commands_handler_);
  EXPECT_EQ(0, user_action_tester_.GetActionCount("MobileGeminiURLOpened"));
  EXPECT_EQ(0, user_action_tester_.GetActionCount(
                   "MobileGeminiImmersiveLearningCardWebModalOpened"));
}

// Test that openImmersiveLearningCardURLInWebModal: opens the URL in a new tab
// instead of the web modal when the `gemini_quizzes_open_in_new_tab` arm is
// enabled.
TEST_F(GeminiLinkOpeningHandlerTest,
       TestOpenImmersiveLearningCardURLInNewTabWhenParamEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kGeminiQuizzes, {{kGeminiQuizzesOpenInNewTabParam, "true"}});
  RejectUniversalLinkAttempt();
  [[[mock_gemini_commands_handler_ reject] ignoringNonObjectArgs]
      showGeminiWebModalForURL:GURL()];
  OCMExpect([mock_gemini_commands_handler_ minimizeGeminiIfInvoked]);

  [link_opening_handler_
      openImmersiveLearningCardURLInWebModal:[NSURL URLWithString:@(kTestURL)]];

  EXPECT_OCMOCK_VERIFY(mock_application_);
  EXPECT_OCMOCK_VERIFY(mock_gemini_commands_handler_);
  EXPECT_EQ(GURL(kTestURL), url_loader_->last_params.web_params.url);
  EXPECT_EQ(1, user_action_tester_.GetActionCount("MobileGeminiURLOpened"));
}

// Test that openImmersiveLearningCardURLInWebModal: does not open a new tab
// when the `gemini_quizzes_open_in_new_tab` arm is disabled.
TEST_F(GeminiLinkOpeningHandlerTest,
       TestOpenImmersiveLearningCardURLDoesNotOpenNewTabByDefault) {
  base::test::ScopedFeatureList scoped_feature_list(kGeminiQuizzes);

  [link_opening_handler_
      openImmersiveLearningCardURLInWebModal:[NSURL URLWithString:@(kTestURL)]];

  EXPECT_TRUE(url_loader_->last_params.web_params.url.is_empty());
}

// Tests that calling `disconnect` clears handlers and prevents subsequent URL
// loads, command dispatches, and user action recordings.
TEST_F(GeminiLinkOpeningHandlerTest, TestDisconnect) {
  [link_opening_handler_ disconnect];

  RejectUniversalLinkAttempt();
  [[mock_scene_commands_handler_ reject]
      closePresentedViewsAndOpenURL:[OCMArg any]];
  [[mock_gemini_commands_handler_ reject] minimizeGeminiIfInvoked];
  [[[mock_gemini_commands_handler_ reject] ignoringNonObjectArgs]
      showGeminiWebModalForURL:GURL()];

  [link_opening_handler_ openURLInNewTab:@(kTestURL)];
  [link_opening_handler_ closePresentedViewsAndOpenURLInNewTab:@(kTestURL)];
  [link_opening_handler_
      openImmersiveLearningCardURLInWebModal:[NSURL URLWithString:@(kTestURL)]];

  EXPECT_TRUE(url_loader_->last_params.web_params.url.is_empty());
  EXPECT_EQ(0, user_action_tester_.GetActionCount("MobileGeminiURLOpened"));
  EXPECT_EQ(0, user_action_tester_.GetActionCount(
                   "MobileGeminiImmersiveLearningCardWebModalOpened"));
  EXPECT_OCMOCK_VERIFY(mock_application_);
  EXPECT_OCMOCK_VERIFY(mock_scene_commands_handler_);
  EXPECT_OCMOCK_VERIFY(mock_gemini_commands_handler_);
}

// Tests that an eligible HTTPS URL handled by a Universal Link does not open a
// new tab or minimize Gemini, and still records the URL opened user action.
TEST_F(GeminiLinkOpeningHandlerTest,
       TestOpenURLInNewTabOpensUniversalLinkWhenHandled) {
  constexpr std::string_view kYouTubeURL =
      "https://www.youtube.com/watch?v=dQw4w9WgXcQ";
  ExpectUniversalLinkAttempt(kYouTubeURL, /*opened=*/true);
  [[mock_gemini_commands_handler_ reject] minimizeGeminiIfInvoked];

  [link_opening_handler_ openURLInNewTab:base::SysUTF8ToNSString(kYouTubeURL)];

  EXPECT_OCMOCK_VERIFY(mock_application_);
  EXPECT_OCMOCK_VERIFY(mock_gemini_commands_handler_);
  EXPECT_TRUE(url_loader_->last_params.web_params.url.is_empty());
  EXPECT_EQ(1, user_action_tester_.GetActionCount("MobileGeminiURLOpened"));
}

// Tests that a crafted HTTPS URL containing a Google domain substring falls
// back to a Chrome tab without mutating characters like `[` and `]` when
// `UniversalLinksOnly` reports it unhandled.
TEST_F(GeminiLinkOpeningHandlerTest,
       TestOpenURLInNewTabFallsBackForCraftedSubstringURL) {
  constexpr std::string_view kCraftedURL =
      "https://phishing.example/?x[0]=youtube.com/";
  ExpectUniversalLinkAttempt(kCraftedURL, /*opened=*/false);
  OCMExpect([mock_gemini_commands_handler_ minimizeGeminiIfInvoked]);

  [link_opening_handler_ openURLInNewTab:base::SysUTF8ToNSString(kCraftedURL)];

  EXPECT_OCMOCK_VERIFY(mock_application_);
  EXPECT_OCMOCK_VERIFY(mock_gemini_commands_handler_);
  EXPECT_EQ(kCraftedURL, url_loader_->last_params.web_params.url.spec());
  EXPECT_EQ(1, user_action_tester_.GetActionCount("MobileGeminiURLOpened"));
}

// Tests that `openURLInNewTab:` skips Universal Links for non-HTTPS schemes
// (e.g., `http:`, `shortcuts:`, `app-settings:`) and loads them via Chrome.
TEST_F(GeminiLinkOpeningHandlerTest,
       TestOpenURLInNewTabSkipsUniversalLinksForNonHttpsSchemes) {
  RejectUniversalLinkAttempt();

  for (std::string_view non_https_url : {
           "http://www.youtube.com/watch?v=123",
           "shortcuts://run-shortcut?name=test",
           "app-settings:",
       }) {
    SCOPED_TRACE(non_https_url);
    [link_opening_handler_
        openURLInNewTab:base::SysUTF8ToNSString(non_https_url)];
    EXPECT_EQ(GURL(non_https_url), url_loader_->last_params.web_params.url);
  }

  EXPECT_OCMOCK_VERIFY(mock_application_);
  EXPECT_EQ(3, user_action_tester_.GetActionCount("MobileGeminiURLOpened"));
}

// Tests that `openURLInNewTab:` skips Universal Links when the URL is blocked
// by enterprise `URLBlocklist`, falling through to Chrome so policy blocking
// can display its error page.
TEST_F(GeminiLinkOpeningHandlerTest,
       TestOpenURLInNewTabSkipsUniversalLinksForBlocklistedURL) {
  base::ListValue blocklist;
  blocklist.Append("youtube.com");
  profile_->GetPrefs()->SetList(policy::policy_prefs::kUrlBlocklist,
                                std::move(blocklist));

  GURL blocked_url("https://www.youtube.com/watch?v=123");
  ASSERT_TRUE(base::test::RunUntil([&] {
    return policy_blocklist_service_->GetURLBlocklistState(blocked_url) ==
           policy::URLBlocklist::URLBlocklistState::URL_IN_BLOCKLIST;
  }));
  RejectUniversalLinkAttempt();

  [link_opening_handler_
      openURLInNewTab:@"https://www.youtube.com/watch?v=123"];

  EXPECT_OCMOCK_VERIFY(mock_application_);
  EXPECT_EQ(blocked_url, url_loader_->last_params.web_params.url);
  EXPECT_EQ(1, user_action_tester_.GetActionCount("MobileGeminiURLOpened"));
}

// Tests that `URLAllowlist` precedence over `URLBlocklist` still allows
// Universal Link handoff.
TEST_F(GeminiLinkOpeningHandlerTest,
       TestOpenURLInNewTabAllowsUniversalLinksForAllowlistedURL) {
  base::ListValue blocklist;
  blocklist.Append("*");
  profile_->GetPrefs()->SetList(policy::policy_prefs::kUrlBlocklist,
                                std::move(blocklist));
  base::ListValue allowlist;
  allowlist.Append("youtube.com");
  profile_->GetPrefs()->SetList(policy::policy_prefs::kUrlAllowlist,
                                std::move(allowlist));

  constexpr std::string_view kAllowedURL =
      "https://www.youtube.com/watch?v=123";
  ASSERT_TRUE(base::test::RunUntil([&] {
    return policy_blocklist_service_->GetURLBlocklistState(GURL(kAllowedURL)) ==
           policy::URLBlocklist::URLBlocklistState::URL_IN_ALLOWLIST;
  }));
  ExpectUniversalLinkAttempt(kAllowedURL, /*opened=*/true);

  [link_opening_handler_ openURLInNewTab:base::SysUTF8ToNSString(kAllowedURL)];

  EXPECT_OCMOCK_VERIFY(mock_application_);
  EXPECT_TRUE(url_loader_->last_params.web_params.url.is_empty());
  EXPECT_EQ(1, user_action_tester_.GetActionCount("MobileGeminiURLOpened"));
}

// Tests that `openURLInNewTab:` fails closed and skips Universal Links when
// `PolicyBlocklistService` is unavailable.
TEST_F(GeminiLinkOpeningHandlerTest,
       TestOpenURLInNewTabSkipsUniversalLinksWithoutBlocklistService) {
  GeminiLinkOpeningHandler* handler = [[GeminiLinkOpeningHandler alloc]
           initWithURLLoader:url_loader_
      policyBlocklistService:nullptr
          templateURLService:template_url_service_];
  handler.geminiHandler = mock_gemini_commands_handler_;
  RejectUniversalLinkAttempt();

  [handler openURLInNewTab:@(kTestURL)];
  [handler disconnect];

  EXPECT_OCMOCK_VERIFY(mock_application_);
  EXPECT_EQ(GURL(kTestURL), url_loader_->last_params.web_params.url);
}

// Tests that `openURLInNewTab:` keeps default search engine search and root
// URLs in Chrome rather than handing them off via Universal Links.
TEST_F(GeminiLinkOpeningHandlerTest,
       TestOpenURLInNewTabSkipsUniversalLinksForDefaultSearchEngineURLs) {
  ConfigureGoogleDefaultSearchProvider();
  RejectUniversalLinkAttempt();

  for (std::string_view search_url : {
           "https://www.google.com/search?q=cats",
           "https://www.google.com/",
       }) {
    SCOPED_TRACE(search_url);
    [link_opening_handler_ openURLInNewTab:base::SysUTF8ToNSString(search_url)];
    EXPECT_EQ(GURL(search_url), url_loader_->last_params.web_params.url);
  }

  EXPECT_OCMOCK_VERIFY(mock_application_);
}

// Tests that non-search paths on the DSE origin and ecosystem subdomains still
// allow Universal Link handoff.
TEST_F(GeminiLinkOpeningHandlerTest,
       TestOpenURLInNewTabAllowsUniversalLinksForEcosystemURLs) {
  ConfigureGoogleDefaultSearchProvider();

  for (std::string_view ecosystem_url : {
           "https://www.google.com/maps/place/Paris",
           "https://maps.google.com/?q=Paris",
       }) {
    SCOPED_TRACE(ecosystem_url);
    ExpectUniversalLinkAttempt(ecosystem_url, /*opened=*/true);
    [link_opening_handler_
        openURLInNewTab:base::SysUTF8ToNSString(ecosystem_url)];
  }

  EXPECT_OCMOCK_VERIFY(mock_application_);
  EXPECT_TRUE(url_loader_->last_params.web_params.url.is_empty());
  EXPECT_EQ(2, user_action_tester_.GetActionCount("MobileGeminiURLOpened"));
}

// Tests that disconnecting before the Universal Link completion handler runs
// prevents fallback tab loads and metric recording.
TEST_F(GeminiLinkOpeningHandlerTest,
       TestDisconnectBeforeUniversalLinkCompletionIgnoresFallback) {
  __block void (^captured_completion)(BOOL) = nil;
  OCMExpect([mock_application_
                          openURL:[NSURL URLWithString:@(kTestURL)]
                          options:@{
                            UIApplicationOpenURLOptionUniversalLinksOnly : @YES
                          }
                completionHandler:[OCMArg isNotNil]])
      .andDo(^(NSInvocation* invocation) {
        void* raw_completion = nullptr;
        [invocation getArgument:&raw_completion atIndex:4];
        captured_completion = [(__bridge void (^)(BOOL))raw_completion copy];
      });
  [[mock_gemini_commands_handler_ reject] minimizeGeminiIfInvoked];

  [link_opening_handler_ openURLInNewTab:@(kTestURL)];
  ASSERT_TRUE(captured_completion);

  [link_opening_handler_ disconnect];
  captured_completion(YES);
  captured_completion(NO);

  EXPECT_OCMOCK_VERIFY(mock_application_);
  EXPECT_OCMOCK_VERIFY(mock_gemini_commands_handler_);
  EXPECT_TRUE(url_loader_->last_params.web_params.url.is_empty());
  EXPECT_EQ(0, user_action_tester_.GetActionCount("MobileGeminiURLOpened"));
}
