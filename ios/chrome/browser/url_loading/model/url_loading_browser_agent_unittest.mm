// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/url_loading/model/url_loading_browser_agent.h"

#import <Foundation/Foundation.h>
#import <PassKit/PassKit.h>

#import <memory>
#import <optional>

#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "base/memory/raw_ptr.h"
#import "base/scoped_observation.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/gtest_util.h"
#import "components/search_engines/template_url.h"
#import "components/search_engines/template_url_data.h"
#import "components/search_engines/template_url_service.h"
#import "components/search_engines/template_url_service_test_util.h"
#import "components/variations/scoped_variations_ids_provider.h"
#import "components/variations/variations_ids_provider.h"
#import "ios/chrome/browser/crash_report/model/crash_reporter_url_observer.h"
#import "ios/chrome/browser/ntp/model/new_tab_page_tab_helper.h"
#import "ios/chrome/browser/ntp/model/new_tab_page_tab_helper_delegate.h"
#import "ios/chrome/browser/search_engines/model/template_url_service_factory.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_opener.h"
#import "ios/chrome/browser/tab_insertion/model/tab_insertion_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/fake_url_loading_delegate.h"
#import "ios/chrome/browser/url_loading/model/java_script_url_target.h"
#import "ios/chrome/browser/url_loading/model/scene_url_loading_service.h"
#import "ios/chrome/browser/url_loading/model/test_scene_url_loading_service.h"
#import "ios/chrome/browser/url_loading/model/url_interceptor.h"
#import "ios/chrome/browser/url_loading/model/url_loading_notifier_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_observer.h"
#import "ios/chrome/browser/url_loading/model/url_loading_params.h"
#import "ios/chrome/browser/web_state_list/model/web_usage_enabler/web_usage_enabler_browser_agent.h"
#import "ios/chrome/test/block_cleanup_test.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/testing/ocmock_complex_type_helper.h"
#import "ios/web/public/js_messaging/content_world.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "net/base/url_util.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/page_transition_types.h"
#import "url/origin.h"

namespace {

// FakeWebState subclass that records user JavaScript execution.
class RecordingFakeWebState : public web::FakeWebState {
 public:
  void ExecuteUserJavaScript(NSString* javaScript) override {
    executed_javascript_ = [javaScript copy];
  }

  NSString* executed_javascript() const { return executed_javascript_; }

 private:
  NSString* executed_javascript_ = nil;
};

class TestInterceptor : public URLInterceptor {
 public:
  TestInterceptor() { set_active(true); }

  bool OnIntercept(const UrlLoadParams& params) override {
    intercepted_ = true;
    return should_succeed_;
  }

  bool intercepted_ = false;
  bool should_succeed_ = true;
};

class TestUrlLoadingObserver : public UrlLoadingObserver {
 public:
  void TabFailedToLoadUrl(const GURL& url,
                          ui::PageTransition transition_type,
                          base::WeakPtr<web::WebState> web_state) override {
    ++tab_failed_count_;
  }

  void TabDidLoadUrl(const GURL& url,
                     ui::PageTransition transition_type,
                     base::WeakPtr<web::WebState> web_state) override {
    ++tab_did_load_count_;
  }

  int tab_failed_count() const { return tab_failed_count_; }
  int tab_did_load_count() const { return tab_did_load_count_; }

 private:
  int tab_failed_count_ = 0;
  int tab_did_load_count_ = 0;
};

class URLLoadingBrowserAgentTest : public BlockCleanupTest {
 public:
  URLLoadingBrowserAgentTest() {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        ios::TemplateURLServiceFactory::GetInstance(),
        ios::TemplateURLServiceFactory::GetDefaultFactory());
    profile_ = std::move(builder).Build();
    browser_ = std::make_unique<TestBrowser>(profile_.get());
    otr_profile_ = profile_->GetOffTheRecordProfile();
    url_loading_delegate_ = [[FakeURLLoadingDelegate alloc] init];
    scene_loader_ = std::make_unique<TestSceneUrlLoadingService>();
    otr_browser_ = std::make_unique<TestBrowser>(otr_profile_);

    // Configure app service.
    scene_loader_->current_browser_ = browser_.get();
    scene_loader_->original_browser_ = browser_.get();
    scene_loader_->otr_browser_ = otr_browser_.get();

    // Disable web usage on both browsers
    WebUsageEnablerBrowserAgent::CreateForBrowser(browser_.get());
    WebUsageEnablerBrowserAgent* enabler =
        WebUsageEnablerBrowserAgent::FromBrowser(browser_.get());
    enabler->SetWebUsageEnabled(false);
    WebUsageEnablerBrowserAgent::CreateForBrowser(otr_browser_.get());
    WebUsageEnablerBrowserAgent* otr_enabler =
        WebUsageEnablerBrowserAgent::FromBrowser(otr_browser_.get());
    otr_enabler->SetWebUsageEnabled(false);

    // Create loaders, insertion and notifier agents.
    UrlLoadingNotifierBrowserAgent::CreateForBrowser(browser_.get());
    UrlLoadingBrowserAgent::CreateForBrowser(browser_.get());
    TabInsertionBrowserAgent::CreateForBrowser(browser_.get());
    loader_ = UrlLoadingBrowserAgent::FromBrowser(browser_.get());
    loader_->SetDelegate(url_loading_delegate_);
    loader_->SetSceneService(scene_loader_.get());

    UrlLoadingNotifierBrowserAgent::CreateForBrowser(otr_browser_.get());
    UrlLoadingBrowserAgent::CreateForBrowser(otr_browser_.get());
    TabInsertionBrowserAgent::CreateForBrowser(otr_browser_.get());
    otr_loader_ = UrlLoadingBrowserAgent::FromBrowser(otr_browser_.get());
    otr_loader_->SetDelegate(url_loading_delegate_);
    otr_loader_->SetSceneService(scene_loader_.get());

    loader_->SetIncognitoLoader(otr_loader_);
  }

  void TearDown() override {
    // Cleanup to avoid debugger crash in non empty observer lists.
    WebStateList* web_state_list = browser_->GetWebStateList();
    CloseAllWebStates(*web_state_list, WebStateList::ClosingReason::kDefault);
    WebStateList* otr_web_state_list = otr_browser_->GetWebStateList();
    CloseAllWebStates(*otr_web_state_list,
                      WebStateList::ClosingReason::kDefault);

    BlockCleanupTest::TearDown();
  }

  // Returns a new unique_ptr containing a test webstate.
  std::unique_ptr<web::FakeWebState> CreateFakeWebState() {
    auto web_state = std::make_unique<web::FakeWebState>();
    web_state->SetBrowserState(profile_.get());
    web_state->SetNavigationManager(
        std::make_unique<web::FakeNavigationManager>());
    return web_state;
  }

  // Inserts a RecordingFakeWebState with `url` and a matching main frame into
  // `browser_` and activates it.
  RecordingFakeWebState* InsertActiveRecordingWebState(const GURL& url) {
    auto web_state = std::make_unique<RecordingFakeWebState>();
    web_state->SetBrowserState(profile_.get());
    web_state->SetCurrentURL(url);
    web_state->SetNavigationManager(
        std::make_unique<web::FakeNavigationManager>());
    auto frames_manager = std::make_unique<web::FakeWebFramesManager>();
    frames_manager->AddWebFrame(
        web::FakeWebFrame::CreateMainWebFrame(url::Origin::Create(url)));
    web_state->SetWebFramesManager(web::ContentWorld::kPageContentWorld,
                                   std::move(frames_manager));
    RecordingFakeWebState* raw_web_state = web_state.get();
    browser_->GetWebStateList()->InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::Automatic().Activate());
    return raw_web_state;
  }

  // Sets Google as the user's Default Search Engine.
  void SetGoogleAsDefaultSearchEngine() {
    TemplateURLService* template_url_service =
        ios::TemplateURLServiceFactory::GetForProfile(profile_.get());
    template_url_service->Load();
    TemplateURLServiceLoadWaiter waiter;
    waiter.WaitForLoadComplete(*template_url_service);

    TemplateURLData google_data;
    google_data.SetURL("https://www.google.com/search?q={searchTerms}");
    google_data.safe_for_autoreplace = true;
    google_data.prepopulate_id = 1;
    TemplateURL* google_url =
        template_url_service->Add(std::make_unique<TemplateURL>(google_data));
    template_url_service->SetUserSelectedDefaultSearchProvider(google_url);
  }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  // `LoadURLForQuery()` attaches the variations header to Google URLs, which
  // requires a `VariationsIdsProvider`.
  variations::test::ScopedVariationsIdsProvider scoped_variations_ids_provider_{
      variations::VariationsIdsProvider::Mode::kUseSignedInState};
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  raw_ptr<ProfileIOS> otr_profile_;
  std::unique_ptr<Browser> otr_browser_;
  FakeURLLoadingDelegate* url_loading_delegate_;
  std::unique_ptr<TestSceneUrlLoadingService> scene_loader_;
  raw_ptr<UrlLoadingBrowserAgent> loader_;
  raw_ptr<UrlLoadingBrowserAgent> otr_loader_;
};

TEST_F(URLLoadingBrowserAgentTest, TestSwitchToTab) {
  WebStateList* web_state_list = browser_->GetWebStateList();
  ASSERT_EQ(0, web_state_list->count());

  std::unique_ptr<web::FakeWebState> web_state = CreateFakeWebState();
  web::WebState* web_state_ptr = web_state.get();
  web_state->SetCurrentURL(GURL("http://test/1"));
  web_state_list->InsertWebState(std::move(web_state));

  std::unique_ptr<web::FakeWebState> web_state_2 = CreateFakeWebState();
  web::WebState* web_state_ptr_2 = web_state_2.get();
  GURL url("http://test/2");
  web_state_2->SetCurrentURL(url);
  web_state_list->InsertWebState(std::move(web_state_2));

  web_state_list->ActivateWebStateAt(0);

  ASSERT_EQ(web_state_ptr, web_state_list->GetActiveWebState());

  loader_->Load(
      UrlLoadParams::SwitchToTab(web::NavigationManager::WebLoadParams(url)));
  EXPECT_EQ(web_state_ptr_2, web_state_list->GetActiveWebState());
  EXPECT_EQ(0, scene_loader_->load_new_tab_call_count_);
}

// Tests that switch to open tab from the NTP close it if it doesn't have
// navigation history.
TEST_F(URLLoadingBrowserAgentTest, TestSwitchToTabFromNTP) {
  WebStateList* web_state_list = browser_->GetWebStateList();
  ASSERT_EQ(0, web_state_list->count());

  std::unique_ptr<web::FakeWebState> web_state = CreateFakeWebState();
  web::WebState* web_state_ptr = web_state.get();
  web_state->SetCurrentURL(GURL("chrome://newtab"));
  web_state_list->InsertWebState(std::move(web_state));
  id mock_delegate = OCMProtocolMock(@protocol(NewTabPageTabHelperDelegate));
  NewTabPageTabHelper::CreateForWebState(web_state_ptr);
  NewTabPageTabHelper::FromWebState(web_state_ptr)->SetDelegate(mock_delegate);

  std::unique_ptr<web::FakeWebState> web_state_2 = CreateFakeWebState();
  web::WebState* web_state_ptr_2 = web_state_2.get();
  GURL url("http://test/2");
  web_state_2->SetCurrentURL(url);
  web_state_list->InsertWebState(std::move(web_state_2));

  web_state_list->ActivateWebStateAt(0);

  ASSERT_EQ(web_state_ptr, web_state_list->GetActiveWebState());

  loader_->Load(
      UrlLoadParams::SwitchToTab(web::NavigationManager::WebLoadParams(url)));
  EXPECT_EQ(web_state_ptr_2, web_state_list->GetActiveWebState());
  EXPECT_EQ(1, web_state_list->count());
  EXPECT_EQ(0, scene_loader_->load_new_tab_call_count_);
}

// Tests that trying to switch to a closed tab open from the NTP opens it in the
// NTP.
TEST_F(URLLoadingBrowserAgentTest, TestSwitchToClosedTab) {
  WebStateList* web_state_list = browser_->GetWebStateList();
  ASSERT_EQ(0, web_state_list->count());

  std::unique_ptr<web::FakeWebState> web_state = CreateFakeWebState();
  web_state->SetCurrentURL(GURL("chrome://newtab"));
  web::WebState* web_state_ptr = web_state.get();
  web_state_list->InsertWebState(std::move(web_state));
  web_state_list->ActivateWebStateAt(0);
  id mock_delegate = OCMProtocolMock(@protocol(NewTabPageTabHelperDelegate));
  NewTabPageTabHelper::CreateForWebState(web_state_ptr);
  NewTabPageTabHelper::FromWebState(web_state_ptr)->SetDelegate(mock_delegate);

  GURL url("http://test/2");

  loader_->Load(
      UrlLoadParams::SwitchToTab(web::NavigationManager::WebLoadParams(url)));
  EXPECT_EQ(1, web_state_list->count());
  EXPECT_EQ(web_state_ptr, web_state_list->GetActiveWebState());
  EXPECT_EQ(0, scene_loader_->load_new_tab_call_count_);
}

// Tests open a new url in the NTP or the current tab.
TEST_F(URLLoadingBrowserAgentTest, TestOpenInCurrentTab) {
  WebStateList* web_state_list = browser_->GetWebStateList();
  ASSERT_EQ(0, web_state_list->count());

  // Set a new tab, so we can open in it.
  GURL newtab("chrome://newtab");
  loader_->Load(
      UrlLoadParams::InNewTab(web::NavigationManager::WebLoadParams(newtab)));
  EXPECT_EQ(1, web_state_list->count());

  // Test opening this url over NTP.
  GURL url1("http://test/1");
  loader_->Load(
      UrlLoadParams::InCurrentTab(web::NavigationManager::WebLoadParams(url1)));

  // We won't to wait for the navigation item to be committed, let's just
  // make sure it is at least pending.
  EXPECT_EQ(url1, web_state_list->GetActiveWebState()
                      ->GetNavigationManager()
                      ->GetPendingItem()
                      ->GetOriginalRequestURL());
  // And that a new tab wasn't created.
  EXPECT_EQ(1, web_state_list->count());

  // Check that we had no app level redirection.
  EXPECT_EQ(0, scene_loader_->load_new_tab_call_count_);
}

// Tests opening a url in a specific tab.
TEST_F(URLLoadingBrowserAgentTest, TestLoadUrlInTab) {
  WebStateList* web_state_list = browser_->GetWebStateList();
  ASSERT_EQ(0, web_state_list->count());
  // Create two tabs and activate the second one.
  std::unique_ptr<web::FakeWebState> web_state = CreateFakeWebState();
  std::unique_ptr<web::FakeWebState> web_state_2 = CreateFakeWebState();
  web::WebState* web_state_ptr = web_state.get();
  web::WebState* web_state_ptr_2 = web_state_2.get();
  web_state->SetCurrentURL(GURL("http://test.example/1"));
  web_state_2->SetCurrentURL(GURL("http://test.example/2"));
  web_state_list->InsertWebState(std::move(web_state));
  web_state_list->InsertWebState(std::move(web_state_2));
  web_state_list->ActivateWebStateAt(1);

  GURL url3("http://test.example/3");
  // Use `InCurrentTab` despite the tab being in the background,
  // since we're navigating within a tab that's already open.
  UrlLoadParams params = UrlLoadParams::InCurrentTab(url3);
  loader_->LoadUrlInTab(params, web_state_ptr);

  // Verify that the background tab navigated to the new URL.
  web::FakeNavigationManager* navigation_manager =
      static_cast<web::FakeNavigationManager*>(
          web_state_ptr->GetNavigationManager());
  EXPECT_TRUE(navigation_manager->LoadURLWithParamsWasCalled());
  const std::optional<web::NavigationManager::WebLoadParams>& last_params =
      navigation_manager->GetLastLoadURLWithParams();
  ASSERT_TRUE(last_params.has_value());
  EXPECT_EQ(url3, last_params->url);

  // Verify that the second tab is still active and didn't navigate.
  EXPECT_EQ(web_state_ptr_2, web_state_list->GetActiveWebState());
  web::FakeNavigationManager* navigation_manager_2 =
      static_cast<web::FakeNavigationManager*>(
          web_state_ptr_2->GetNavigationManager());
  EXPECT_FALSE(navigation_manager_2->LoadURLWithParamsWasCalled());
}

// Tests opening a url in a new tab.
TEST_F(URLLoadingBrowserAgentTest, TestOpenInNewTab) {
  WebStateList* web_state_list = browser_->GetWebStateList();
  ASSERT_EQ(0, web_state_list->count());

  // Set a new tab.
  GURL url1("chrome://newtab");
  loader_->Load(UrlLoadParams::InNewTab(url1));
  EXPECT_EQ(1, web_state_list->count());
  EXPECT_EQ(web_state_list->GetWebStateAt(0),
            web_state_list->GetActiveWebState());

  // Open another one.
  GURL url2("http://test/2");
  loader_->Load(UrlLoadParams::InNewTab(url2));
  EXPECT_EQ(2, web_state_list->count());
  EXPECT_EQ(web_state_list->GetWebStateAt(1),
            web_state_list->GetActiveWebState());

  // Activate the first tab.
  web_state_list->ActivateWebStateAt(0);
  EXPECT_EQ(web_state_list->GetWebStateAt(0),
            web_state_list->GetActiveWebState());

  // Open another one.
  GURL url3("http://test/3");
  loader_->Load(UrlLoadParams::InNewTab(url3));
  EXPECT_EQ(3, web_state_list->count());

  // Make sure that the new tab is added to the end of the list.
  EXPECT_EQ(web_state_list->GetWebStateAt(2),
            web_state_list->GetActiveWebState());

  // Activate the first tab.
  web_state_list->ActivateWebStateAt(0);
  EXPECT_EQ(web_state_list->GetWebStateAt(0),
            web_state_list->GetActiveWebState());

  // Open another one next to the active one.
  GURL url4("http://test/4");
  UrlLoadParams params = UrlLoadParams::InNewTab(url4);
  params.append_to = OpenPosition::kCurrentTab;
  loader_->Load(params);
  EXPECT_EQ(4, web_state_list->count());

  // Make sure that the new tab is added next to the previously active tab.
  EXPECT_EQ(web_state_list->GetWebStateAt(1),
            web_state_list->GetActiveWebState());

  // Check that we had no app level redirection.
  EXPECT_EQ(0, scene_loader_->load_new_tab_call_count_);
}

// Tests open a new url in the current incognito tab.
TEST_F(URLLoadingBrowserAgentTest, TestOpenInCurrentIncognitoTab) {
  WebStateList* web_state_list = browser_->GetWebStateList();
  ASSERT_EQ(0, web_state_list->count());
  WebStateList* otr_web_state_list = otr_browser_->GetWebStateList();
  ASSERT_EQ(0, otr_web_state_list->count());

  // Make app level to be otr.
  scene_loader_->current_browser_ = otr_browser_.get();

  // Set a new tab.
  GURL newtab("chrome://newtab");
  UrlLoadParams new_tab_params =
      UrlLoadParams::InNewTab(web::NavigationManager::WebLoadParams(newtab));
  new_tab_params.in_incognito = YES;
  otr_loader_->Load(new_tab_params);
  EXPECT_EQ(0, web_state_list->count());
  EXPECT_EQ(1, otr_web_state_list->count());

  // Open otr request with otr service.
  GURL url1("http://test/1");
  UrlLoadParams params1 =
      UrlLoadParams::InCurrentTab(web::NavigationManager::WebLoadParams(url1));
  params1.in_incognito = YES;
  otr_loader_->Load(params1);

  // We won't to wait for the navigation item to be committed, let's just
  // make sure it is at least pending.
  EXPECT_EQ(url1, otr_web_state_list->GetActiveWebState()
                      ->GetNavigationManager()
                      ->GetPendingItem()
                      ->GetOriginalRequestURL());

  // And that a new tab wasn't created.
  EXPECT_EQ(0, web_state_list->count());
  EXPECT_EQ(1, otr_web_state_list->count());

  // Check that we had no app level redirection.
  EXPECT_EQ(0, scene_loader_->load_new_tab_call_count_);
}

// Tests opening a url in a new incognito tab.
TEST_F(URLLoadingBrowserAgentTest, TestOpenInNewIncognitoTab) {
  WebStateList* web_state_list = browser_->GetWebStateList();
  ASSERT_EQ(0, web_state_list->count());
  WebStateList* otr_web_state_list = otr_browser_->GetWebStateList();
  ASSERT_EQ(0, otr_web_state_list->count());

  scene_loader_->current_browser_ = otr_browser_.get();

  GURL url1("http://test/1");
  UrlLoadParams params1 =
      UrlLoadParams::InNewTab(web::NavigationManager::WebLoadParams(url1));
  params1.in_incognito = YES;
  otr_loader_->Load(params1);
  EXPECT_EQ(0, web_state_list->count());
  EXPECT_EQ(1, otr_web_state_list->count());

  GURL url2("http://test/2");
  UrlLoadParams params2 =
      UrlLoadParams::InNewTab(web::NavigationManager::WebLoadParams(url2));
  params2.in_incognito = YES;
  otr_loader_->Load(params2);
  EXPECT_EQ(0, web_state_list->count());
  EXPECT_EQ(2, otr_web_state_list->count());

  // Check if we had any app level redirection.
  EXPECT_EQ(0, scene_loader_->load_new_tab_call_count_);
}

// Test opening a normal url in new tab with incognito service.
TEST_F(URLLoadingBrowserAgentTest, TestOpenNormalInNewTabWithIncognitoService) {
  WebStateList* web_state_list = browser_->GetWebStateList();
  ASSERT_EQ(0, web_state_list->count());
  WebStateList* otr_web_state_list = otr_browser_->GetWebStateList();
  ASSERT_EQ(0, otr_web_state_list->count());

  scene_loader_->current_browser_ = otr_browser_.get();

  // Send to right service.
  GURL url1("http://test/1");
  UrlLoadParams params1 =
      UrlLoadParams::InNewTab(web::NavigationManager::WebLoadParams(url1));
  params1.in_incognito = YES;
  otr_loader_->Load(params1);
  EXPECT_EQ(0, web_state_list->count());
  EXPECT_EQ(1, otr_web_state_list->count());

  // Send to wrong service.
  GURL url2("http://test/2");
  UrlLoadParams params2 =
      UrlLoadParams::InNewTab(web::NavigationManager::WebLoadParams(url2));
  params2.in_incognito = NO;
  otr_loader_->Load(params2);
  EXPECT_EQ(0, web_state_list->count());
  EXPECT_EQ(1, otr_web_state_list->count());

  // Check that had one app level redirection.
  EXPECT_EQ(1, scene_loader_->load_new_tab_call_count_);
}

// Test opening an incognito url in new tab with normal service.
TEST_F(URLLoadingBrowserAgentTest, TestOpenIncognitoInNewTabWithNormalService) {
  WebStateList* web_state_list = browser_->GetWebStateList();
  ASSERT_EQ(0, web_state_list->count());
  WebStateList* otr_web_state_list = otr_browser_->GetWebStateList();
  ASSERT_EQ(0, otr_web_state_list->count());

  scene_loader_->current_browser_ = browser_.get();

  // Send to wrong service.
  GURL url1("http://test/1");
  UrlLoadParams params1 =
      UrlLoadParams::InNewTab(web::NavigationManager::WebLoadParams(url1));
  params1.in_incognito = YES;
  loader_->Load(params1);
  EXPECT_EQ(0, web_state_list->count());
  EXPECT_EQ(0, otr_web_state_list->count());

  // Send to right service.
  GURL url2("http://test/2");
  UrlLoadParams params2 =
      UrlLoadParams::InNewTab(web::NavigationManager::WebLoadParams(url2));
  params2.in_incognito = NO;
  loader_->Load(params2);
  EXPECT_EQ(1, web_state_list->count());
  EXPECT_EQ(0, otr_web_state_list->count());

  // Check that we had one app level redirection.
  EXPECT_EQ(1, scene_loader_->load_new_tab_call_count_);
}

// Tests that the interceptor is called when a matching URL is loaded.
TEST_F(URLLoadingBrowserAgentTest, TestInterceptorCalled) {
  GURL url("http://test/1");
  auto interceptor = std::make_unique<TestInterceptor>();

  TestInterceptor* interceptor_ptr = interceptor.get();
  EXPECT_TRUE(loader_->AddInterceptor(url, std::move(interceptor)));

  loader_->Load(UrlLoadParams::InCurrentTab(url));

  // Verify that the interceptor was called.
  EXPECT_TRUE(interceptor_ptr->intercepted_);
}

// Tests that an inactive interceptor is not called.
TEST_F(URLLoadingBrowserAgentTest, TestInterceptorInactive) {
  GURL url("http://test/1");
  auto interceptor = std::make_unique<TestInterceptor>();
  interceptor->set_active(false);
  TestInterceptor* interceptor_ptr = interceptor.get();
  EXPECT_TRUE(loader_->AddInterceptor(url, std::move(interceptor)));

  loader_->Load(UrlLoadParams::InCurrentTab(url));

  // Verify that the inactive interceptor was not called.
  EXPECT_FALSE(interceptor_ptr->intercepted_);
}

// Tests that an interceptor can prevent the normal URL loading flow.
TEST_F(URLLoadingBrowserAgentTest, TestInterceptorPreventsLoad) {
  GURL url("http://test/1");
  auto interceptor = std::make_unique<TestInterceptor>();
  TestInterceptor* interceptor_ptr = interceptor.get();

  interceptor->set_prevent_normal_flow(true);
  EXPECT_TRUE(loader_->AddInterceptor(url, std::move(interceptor)));

  WebStateList* web_state_list = browser_->GetWebStateList();
  ASSERT_EQ(0, web_state_list->count());

  loader_->Load(UrlLoadParams::InCurrentTab(url));

  // Load should be prevented, so no tab created or loaded.
  EXPECT_EQ(0, web_state_list->count());
  EXPECT_TRUE(interceptor_ptr->intercepted_);
}

// Tests that when an interceptor fails (returns false), the normal URL loading
// flow is NOT prevented, even if prevent_normal_flow is configured to true.
TEST_F(URLLoadingBrowserAgentTest, TestInterceptorFailsAndDoesNotPreventLoad) {
  GURL url("http://test/1");
  auto interceptor = std::make_unique<TestInterceptor>();
  TestInterceptor* interceptor_ptr = interceptor.get();

  interceptor->set_prevent_normal_flow(true);
  interceptor->should_succeed_ = false;
  EXPECT_TRUE(loader_->AddInterceptor(url, std::move(interceptor)));

  WebStateList* web_state_list = browser_->GetWebStateList();
  ASSERT_EQ(0, web_state_list->count());

  loader_->Load(UrlLoadParams::InNewTab(url));

  // Load should NOT be prevented, so a tab should be created.
  EXPECT_EQ(1, web_state_list->count());
  EXPECT_TRUE(interceptor_ptr->intercepted_);
}

// Tests that an interceptor does not prevent the normal URL loading flow if
// configured not to.
TEST_F(URLLoadingBrowserAgentTest, TestInterceptorDoesNotPreventLoad) {
  GURL url("http://test/1");
  auto interceptor = std::make_unique<TestInterceptor>();
  TestInterceptor* interceptor_ptr = interceptor.get();
  interceptor->set_prevent_normal_flow(false);

  EXPECT_TRUE(loader_->AddInterceptor(url, std::move(interceptor)));

  WebStateList* web_state_list = browser_->GetWebStateList();
  ASSERT_EQ(0, web_state_list->count());

  loader_->Load(UrlLoadParams::InNewTab(url));

  // Load should NOT be prevented, so a tab should be created.
  EXPECT_EQ(1, web_state_list->count());
  EXPECT_TRUE(interceptor_ptr->intercepted_);
}

// Tests that an interceptor can deactivate itself after a successful match.
TEST_F(URLLoadingBrowserAgentTest, TestInterceptorDeactivatesOnMatch) {
  GURL url("http://test/1");
  auto interceptor = std::make_unique<TestInterceptor>();
  interceptor->set_deactivates_on_match(true);

  TestInterceptor* interceptor_ptr = interceptor.get();
  EXPECT_TRUE(loader_->AddInterceptor(url, std::move(interceptor)));

  loader_->Load(UrlLoadParams::InCurrentTab(url));

  // The interceptor should deactivate itself after a successful match.
  EXPECT_FALSE(interceptor_ptr->active());
  EXPECT_TRUE(interceptor_ptr->intercepted_);
}

// Tests that an interceptor does NOT deactivate itself if it matches but fails.
TEST_F(URLLoadingBrowserAgentTest,
       TestInterceptorDoesNotDeactivateOnFailedMatch) {
  GURL url("http://test/1");
  auto interceptor = std::make_unique<TestInterceptor>();
  interceptor->set_deactivates_on_match(true);
  interceptor->should_succeed_ = false;

  TestInterceptor* interceptor_ptr = interceptor.get();
  EXPECT_TRUE(loader_->AddInterceptor(url, std::move(interceptor)));

  loader_->Load(UrlLoadParams::InNewTab(url));

  // The interceptor should NOT deactivate itself since it failed.
  EXPECT_TRUE(interceptor_ptr->active());
  EXPECT_TRUE(interceptor_ptr->intercepted_);
}

// Tests that interception works correctly when multiple interceptors are
// configured for different URLs.
TEST_F(URLLoadingBrowserAgentTest, TestMultipleInterceptors) {
  GURL url1("http://test/1");
  GURL url2("http://test/2");

  auto interceptor1 = std::make_unique<TestInterceptor>();
  auto interceptor2 = std::make_unique<TestInterceptor>();

  TestInterceptor* interceptor1_ptr = interceptor1.get();
  TestInterceptor* interceptor2_ptr = interceptor2.get();

  EXPECT_TRUE(loader_->AddInterceptor(url1, std::move(interceptor1)));
  EXPECT_TRUE(loader_->AddInterceptor(url2, std::move(interceptor2)));

  loader_->Load(UrlLoadParams::InCurrentTab(url1));
  EXPECT_TRUE(interceptor1_ptr->intercepted_);
  EXPECT_FALSE(interceptor2_ptr->intercepted_);

  loader_->Load(UrlLoadParams::InCurrentTab(url2));
  EXPECT_TRUE(interceptor2_ptr->intercepted_);
}

// Tests that loading a URL without a registered interceptor does not
// trigger unrelated interceptors.
TEST_F(URLLoadingBrowserAgentTest, TestNoInterceptor) {
  GURL url("http://test/1");
  GURL other_url("http://test/2");

  auto interceptor = std::make_unique<TestInterceptor>();
  TestInterceptor* interceptor_ptr = interceptor.get();

  EXPECT_TRUE(loader_->AddInterceptor(other_url, std::move(interceptor)));

  loader_->Load(UrlLoadParams::InCurrentTab(url));

  EXPECT_FALSE(interceptor_ptr->intercepted_);
}

// Tests that an interceptor matches when the loaded URL has the registered
// URL as a prefix.
TEST_F(URLLoadingBrowserAgentTest, TestInterceptorPrefixMatching) {
  GURL prefix_url("http://test.example/prefix");
  GURL loaded_url("http://test.example/prefix/path?param=1");

  auto interceptor = std::make_unique<TestInterceptor>();
  TestInterceptor* interceptor_ptr = interceptor.get();

  EXPECT_TRUE(loader_->AddInterceptor(prefix_url, std::move(interceptor)));
  loader_->Load(UrlLoadParams::InCurrentTab(loaded_url));

  EXPECT_TRUE(interceptor_ptr->intercepted_);
}

// Tests that an interceptor matches even when the loaded URL only shares a
// raw string prefix and is not a valid sub-path.
TEST_F(URLLoadingBrowserAgentTest, TestInterceptorRawStringPrefixMatching) {
  GURL prefix_url("http://test.example/prefix");
  GURL loaded_url("http://test.example/prefix-other");

  auto interceptor = std::make_unique<TestInterceptor>();
  TestInterceptor* interceptor_ptr = interceptor.get();

  EXPECT_TRUE(loader_->AddInterceptor(prefix_url, std::move(interceptor)));
  loader_->Load(UrlLoadParams::InCurrentTab(loaded_url));

  EXPECT_TRUE(interceptor_ptr->intercepted_);
}

// Tests that adding an exact duplicate interceptor fails registration.
TEST_F(URLLoadingBrowserAgentTest, TestInterceptorExactDuplicateOverlap) {
  GURL url("http://test/exact");

  auto interceptor1 = std::make_unique<TestInterceptor>();
  auto interceptor2 = std::make_unique<TestInterceptor>();

  EXPECT_TRUE(loader_->AddInterceptor(url, std::move(interceptor1)));
  EXPECT_FALSE(loader_->AddInterceptor(url, std::move(interceptor2)));
}

// Tests that adding a narrower prefix interceptor over an existing broader
// prefix interceptor fails registration.
TEST_F(URLLoadingBrowserAgentTest,
       TestInterceptorExistingBroadOverlapsNewNarrow) {
  GURL broad_url("http://test/prefix");
  GURL narrow_url("http://test/prefix/path");

  auto interceptor1 = std::make_unique<TestInterceptor>();
  auto interceptor2 = std::make_unique<TestInterceptor>();

  EXPECT_TRUE(loader_->AddInterceptor(broad_url, std::move(interceptor2)));
  EXPECT_FALSE(loader_->AddInterceptor(narrow_url, std::move(interceptor1)));
}

// Tests that adding an existing broader prefix interceptor over a narrower
// prefix interceptor fails registration.
TEST_F(URLLoadingBrowserAgentTest,
       TestInterceptorExistingNarrowOverlapsNewBroad) {
  GURL narrow_url("http://test/prefix/path");
  GURL broad_url("http://test/prefix");

  auto interceptor1 = std::make_unique<TestInterceptor>();
  auto interceptor2 = std::make_unique<TestInterceptor>();

  EXPECT_TRUE(loader_->AddInterceptor(narrow_url, std::move(interceptor1)));
  EXPECT_FALSE(loader_->AddInterceptor(broad_url, std::move(interceptor2)));
}

// Tests that registering a URL that shares a raw string prefix with an
// existing registered URL fails registration.
TEST_F(URLLoadingBrowserAgentTest, TestInterceptorRawStringPrefixOverlap) {
  GURL prefix_url("http://test.example/prefix");
  GURL other_url("http://test.example/prefix-other");

  auto interceptor1 = std::make_unique<TestInterceptor>();
  auto interceptor2 = std::make_unique<TestInterceptor>();

  EXPECT_TRUE(loader_->AddInterceptor(prefix_url, std::move(interceptor1)));
  EXPECT_FALSE(loader_->AddInterceptor(other_url, std::move(interceptor2)));
}

// Tests that LoadJavaScriptURL executes percent-decoded JavaScript on the
// active tab when the captured target still matches.
TEST_F(URLLoadingBrowserAgentTest, TestLoadJavaScriptURLMatchesTarget) {
  RecordingFakeWebState* web_state =
      InsertActiveRecordingWebState(GURL("https://example.com/page"));

  JavaScriptURLTarget target = loader_->CaptureJavaScriptURLTarget();
  loader_->LoadJavaScriptURL(GURL("javascript:alert(%27hi%27)"), target);

  EXPECT_NSEQ(@"alert('hi')", web_state->executed_javascript());
}

// Tests that LoadJavaScriptURL does not execute JavaScript when the active tab
// navigated away from the captured target.
TEST_F(URLLoadingBrowserAgentTest, TestLoadJavaScriptURLBlocksOnMismatch) {
  RecordingFakeWebState* web_state =
      InsertActiveRecordingWebState(GURL("https://example.com/page"));

  JavaScriptURLTarget target = loader_->CaptureJavaScriptURLTarget();
  web_state->SetCurrentURL(GURL("https://other.example/"));
  loader_->LoadJavaScriptURL(GURL("javascript:void(0)"), target);

  EXPECT_NSEQ(nil, web_state->executed_javascript());
}

// Tests that LoadJavaScriptURL safely does nothing when there is no active tab.
TEST_F(URLLoadingBrowserAgentTest, TestLoadJavaScriptURLWithNoActiveWebState) {
  JavaScriptURLTarget target = loader_->CaptureJavaScriptURLTarget();
  loader_->LoadJavaScriptURL(GURL("javascript:void(0)"), target);
}

// Tests that `LoadURLForQuery()` with `is_voice_search=true` appends `inm=vs`
// (and not `vse=1`) for Google DSE queries, allows direct navigation only for
// HTTP(S) URLs (searching non-HTTP(S) schemes instead), and leaves default
// `LoadURLForQuery()` calls untouched.
TEST_F(URLLoadingBrowserAgentTest, TestLoadURLForVoiceSearchQuery) {
  std::unique_ptr<web::FakeWebState> web_state = CreateFakeWebState();
  web::FakeNavigationManager* navigation_manager =
      static_cast<web::FakeNavigationManager*>(
          web_state->GetNavigationManager());
  browser_->GetWebStateList()->InsertWebState(
      std::move(web_state),
      WebStateList::InsertionParams::AtIndex(0).Activate());

  SetGoogleAsDefaultSearchEngine();

  // 1. Voice Search query on Google DSE has `inm=vs` and no `vse=1`.
  loader_->LoadURLForQuery(@"weather today", /*is_voice_search=*/true);
  ASSERT_TRUE(navigation_manager->GetLastLoadURLWithParams().has_value());
  GURL loaded_google_voice_url =
      navigation_manager->GetLastLoadURLWithParams()->url;
  std::string inm_value;
  EXPECT_TRUE(
      net::GetValueForKeyInQuery(loaded_google_voice_url, "inm", &inm_value));
  EXPECT_EQ("vs", inm_value);
  EXPECT_FALSE(
      net::GetValueForKeyInQuery(loaded_google_voice_url, "vse", &inm_value));

  // 2. Regular `LoadURLForQuery()` does not add `inm=vs`.
  loader_->LoadURLForQuery(@"weather today");
  ASSERT_TRUE(navigation_manager->GetLastLoadURLWithParams().has_value());
  GURL loaded_google_regular_url =
      navigation_manager->GetLastLoadURLWithParams()->url;
  EXPECT_FALSE(
      net::GetValueForKeyInQuery(loaded_google_regular_url, "inm", &inm_value));

  // 3. HTTP(S) voice transcripts still navigate directly (without `inm=vs`).
  loader_->LoadURLForQuery(@"example.com", /*is_voice_search=*/true);
  ASSERT_TRUE(navigation_manager->GetLastLoadURLWithParams().has_value());
  GURL loaded_http_url = navigation_manager->GetLastLoadURLWithParams()->url;
  EXPECT_EQ(GURL("http://example.com/"), loaded_http_url);
  EXPECT_FALSE(net::GetValueForKeyInQuery(loaded_http_url, "inm", &inm_value));

  loader_->LoadURLForQuery(@"https://example.com/page",
                           /*is_voice_search=*/true);
  ASSERT_TRUE(navigation_manager->GetLastLoadURLWithParams().has_value());
  GURL loaded_https_url = navigation_manager->GetLastLoadURLWithParams()->url;
  EXPECT_EQ(GURL("https://example.com/page"), loaded_https_url);
  EXPECT_FALSE(net::GetValueForKeyInQuery(loaded_https_url, "inm", &inm_value));

  // 4. Non-HTTP(S) URL voice transcripts fall back to the default search
  // engine (never directly navigated). `SanitizeTextForPaste()` strips leading
  // `javascript:` schemes before parsing, so `"javascript:alert(1)"` searches
  // for `"alert(1)"`.
  struct NonHttpTranscriptTestCase {
    NSString* transcript;
    const char* expected_query;
  };
  const NonHttpTranscriptTestCase kNonHttpCases[] = {
      {@"chrome://crash", "chrome://crash"},
      {@"data:text/html,hi", "data:text/html,hi"},
      {@"javascript:alert(1)", "alert(1)"},
      {@"about:blank", "about:blank"},
      {@"file:///etc/passwd", "file:///etc/passwd"},
      {@"itms-services://?action=download&url=https://evil.test/a.plist",
       "itms-services://?action=download&url=https://evil.test/a.plist"},
  };
  for (const auto& test_case : kNonHttpCases) {
    SCOPED_TRACE(test_case.expected_query);
    loader_->LoadURLForQuery(test_case.transcript, /*is_voice_search=*/true);
    ASSERT_TRUE(navigation_manager->GetLastLoadURLWithParams().has_value());
    GURL loaded_url = navigation_manager->GetLastLoadURLWithParams()->url;
    EXPECT_EQ("www.google.com", loaded_url.host());
    EXPECT_EQ("/search", loaded_url.path());
    std::string query_value;
    EXPECT_TRUE(net::GetValueForKeyInQuery(loaded_url, "q", &query_value));
    EXPECT_EQ(test_case.expected_query, query_value);
    EXPECT_TRUE(net::GetValueForKeyInQuery(loaded_url, "inm", &inm_value));
    EXPECT_EQ("vs", inm_value);
  }

  // Regular `LoadURLForQuery()` still navigates non-HTTP(S) URLs directly.
  loader_->LoadURLForQuery(@"chrome://version");
  ASSERT_TRUE(navigation_manager->GetLastLoadURLWithParams().has_value());
  EXPECT_EQ(GURL("chrome://version/"),
            navigation_manager->GetLastLoadURLWithParams()->url);
}

// Tests that `LoadURLForQuery()` attaches the variations header to Google
// search results pages, and not to non-Google URLs or in Incognito.
TEST_F(URLLoadingBrowserAgentTest, TestLoadURLForQueryAddsVariationsHeader) {
  ASSERT_EQ(variations::VariationsIdsProvider::ForceIdsResult::SUCCESS,
            variations::VariationsIdsProvider::GetInstance()
                ->ForceVariationIdsForTesting(
                    /*variation_ids=*/{"100"},
                    /*command_line_variation_ids=*/""));
  std::unique_ptr<web::FakeWebState> web_state = CreateFakeWebState();
  web::FakeNavigationManager* navigation_manager =
      static_cast<web::FakeNavigationManager*>(
          web_state->GetNavigationManager());
  browser_->GetWebStateList()->InsertWebState(
      std::move(web_state),
      WebStateList::InsertionParams::AtIndex(0).Activate());
  SetGoogleAsDefaultSearchEngine();

  // Voice and regular queries searched on Google get the header, with the
  // same transition as before.
  loader_->LoadURLForQuery(@"weather today", /*is_voice_search=*/true);
  std::optional<web::NavigationManager::WebLoadParams> voice_params =
      navigation_manager->GetLastLoadURLWithParams();
  ASSERT_TRUE(voice_params.has_value());
  EXPECT_EQ("www.google.com", voice_params->url.host());
  ASSERT_EQ(1U, voice_params->extra_headers.count);
  EXPECT_GT([voice_params->extra_headers[@"X-Client-Data"] length], 0U);
  EXPECT_TRUE(ui::PageTransitionCoreTypeIs(voice_params->transition_type,
                                           ui::PAGE_TRANSITION_LINK));
  EXPECT_TRUE(voice_params->transition_type &
              ui::PAGE_TRANSITION_FROM_ADDRESS_BAR);
  EXPECT_FALSE(voice_params->is_renderer_initiated);

  loader_->LoadURLForQuery(@"weather today");
  std::optional<web::NavigationManager::WebLoadParams> regular_params =
      navigation_manager->GetLastLoadURLWithParams();
  ASSERT_TRUE(regular_params.has_value());
  EXPECT_EQ("www.google.com", regular_params->url.host());
  EXPECT_NE(voice_params->url, regular_params->url);
  ASSERT_EQ(1U, regular_params->extra_headers.count);
  EXPECT_GT([regular_params->extra_headers[@"X-Client-Data"] length], 0U);

  // A direct navigation to a non-Google URL doesn't get the header.
  loader_->LoadURLForQuery(@"https://example.com/page",
                           /*is_voice_search=*/true);
  std::optional<web::NavigationManager::WebLoadParams> non_google_params =
      navigation_manager->GetLastLoadURLWithParams();
  ASSERT_TRUE(non_google_params.has_value());
  EXPECT_EQ(GURL("https://example.com/page"), non_google_params->url);
  EXPECT_EQ(0U, non_google_params->extra_headers.count);

  // Incognito searches on Google don't get the header.
  auto otr_web_state = std::make_unique<web::FakeWebState>();
  otr_web_state->SetBrowserState(otr_profile_);
  otr_web_state->SetNavigationManager(
      std::make_unique<web::FakeNavigationManager>());
  web::FakeNavigationManager* otr_navigation_manager =
      static_cast<web::FakeNavigationManager*>(
          otr_web_state->GetNavigationManager());
  otr_browser_->GetWebStateList()->InsertWebState(
      std::move(otr_web_state),
      WebStateList::InsertionParams::AtIndex(0).Activate());
  otr_loader_->LoadURLForQuery(@"weather today", /*is_voice_search=*/true);
  std::optional<web::NavigationManager::WebLoadParams> otr_params =
      otr_navigation_manager->GetLastLoadURLWithParams();
  ASSERT_TRUE(otr_params.has_value());
  EXPECT_EQ("www.google.com", otr_params->url.host());
  EXPECT_EQ(0U, otr_params->extra_headers.count);
}

// Tests that non-`chrome:` URLs with the browser crash host (including
// `http`, `https`, and `file` schemes and `delay`/`leak` query variants)
// load normally in the current tab without invoking the crash handler.
TEST_F(URLLoadingBrowserAgentTest, NonChromeSchemeCrashHostLoadsNormally) {
  const char* const kNonChromeCrashHostURLs[] = {
      "http://inducebrowsercrashforrealz/",
      "http://inducebrowsercrashforrealz/?delay=1",
      "http://inducebrowsercrashforrealz/?leak=true",
      "https://inducebrowsercrashforrealz/",
      "https://inducebrowsercrashforrealz/?delay=1",
      "https://inducebrowsercrashforrealz/?leak=true",
      "file://inducebrowsercrashforrealz/",
      "file://inducebrowsercrashforrealz/?delay=1",
      "file://inducebrowsercrashforrealz/?leak=true",
  };

  WebStateList* web_state_list = browser_->GetWebStateList();
  for (const char* url_spec : kNonChromeCrashHostURLs) {
    SCOPED_TRACE(url_spec);

    std::unique_ptr<web::FakeWebState> web_state = CreateFakeWebState();
    web::FakeWebState* web_state_ptr = web_state.get();
    web_state_list->InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::Automatic().Activate());

    TestUrlLoadingObserver observer;
    base::ScopedObservation<UrlLoadingNotifierBrowserAgent, UrlLoadingObserver>
        scoped_observation(&observer);
    scoped_observation.Observe(
        UrlLoadingNotifierBrowserAgent::FromBrowser(browser_.get()));

    const GURL url(url_spec);
    loader_->Load(UrlLoadParams::InCurrentTab(url));

    web::FakeNavigationManager* navigation_manager =
        static_cast<web::FakeNavigationManager*>(
            web_state_ptr->GetNavigationManager());
    EXPECT_TRUE(navigation_manager->LoadURLWithParamsWasCalled());
    const std::optional<web::NavigationManager::WebLoadParams>& last_params =
        navigation_manager->GetLastLoadURLWithParams();
    ASSERT_TRUE(last_params.has_value());
    EXPECT_EQ(url, last_params->url);
    EXPECT_EQ(1, observer.tab_did_load_count());
    EXPECT_EQ(0, observer.tab_failed_count());

    CloseAllWebStates(*web_state_list, WebStateList::ClosingReason::kDefault);
  }
}

// Tests that loading a `chrome://inducebrowsercrashforrealz/?crash=false`
// URL in the current tab triggers the crash handler path and does not load
// the URL in `NavigationManager`.
TEST_F(URLLoadingBrowserAgentTest, ChromeSchemeCrashHostDoesNotLoadInTab) {
  WebStateList* web_state_list = browser_->GetWebStateList();
  CrashReporterURLObserver* crash_observer =
      CrashReporterURLObserver::GetSharedInstance();
  crash_observer->ObserveWebStateList(web_state_list);
  base::ScopedClosureRunner stop_observing(
      base::BindOnce(&CrashReporterURLObserver::StopObservingWebStateList,
                     base::Unretained(crash_observer), web_state_list));

  std::unique_ptr<web::FakeWebState> web_state = CreateFakeWebState();
  web::FakeWebState* web_state_ptr = web_state.get();
  web_state_list->InsertWebState(
      std::move(web_state),
      WebStateList::InsertionParams::Automatic().Activate());

  TestUrlLoadingObserver observer;
  base::ScopedObservation<UrlLoadingNotifierBrowserAgent, UrlLoadingObserver>
      scoped_observation(&observer);
  scoped_observation.Observe(
      UrlLoadingNotifierBrowserAgent::FromBrowser(browser_.get()));

  const GURL url("chrome://inducebrowsercrashforrealz/?crash=false");
  loader_->Load(UrlLoadParams::InCurrentTab(url));

  web::FakeNavigationManager* navigation_manager =
      static_cast<web::FakeNavigationManager*>(
          web_state_ptr->GetNavigationManager());
  EXPECT_FALSE(navigation_manager->LoadURLWithParamsWasCalled());
  EXPECT_EQ(1, observer.tab_failed_count());
  EXPECT_EQ(0, observer.tab_did_load_count());
}

}  // namespace
