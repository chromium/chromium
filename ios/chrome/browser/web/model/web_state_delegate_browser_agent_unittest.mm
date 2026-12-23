// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/web/model/web_state_delegate_browser_agent.h"

#import <set>
#import <utility>

#import "base/functional/callback_helpers.h"
#import "base/memory/raw_ptr.h"
#import "base/run_loop.h"
#import "base/test/bind.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/test_future.h"
#import "components/content_settings/core/browser/host_content_settings_map.h"
#import "components/infobars/core/confirm_infobar_delegate.h"
#import "components/infobars/core/infobar.h"
#import "components/strings/grit/components_strings.h"
#import "ios/chrome/browser/app_launcher/model/app_launcher_abuse_detector.h"
#import "ios/chrome/browser/app_launcher/model/app_launcher_tab_helper.h"
#import "ios/chrome/browser/app_launcher/model/app_launcher_tab_helper_browser_presentation_provider.h"
#import "ios/chrome/browser/app_launcher/model/app_launcher_tab_helper_delegate.h"
#import "ios/chrome/browser/content_settings/model/host_content_settings_map_factory.h"
#import "ios/chrome/browser/enterprise/data_controls/model/data_controls_tab_helper.h"
#import "ios/chrome/browser/geolocation/model/geolocation_manager.h"
#import "ios/chrome/browser/infobars/model/infobar_manager_impl.h"
#import "ios/chrome/browser/infobars/model/overlays/default_infobar_overlay_request_factory.h"
#import "ios/chrome/browser/infobars/model/overlays/infobar_overlay_request_inserter.h"
#import "ios/chrome/browser/infobars/model/overlays/infobar_overlay_tab_helper.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_tab_helper.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_control_state.h"
#import "ios/chrome/browser/intelligence/actor/util/actor_dialog_utils.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request_callback_installer.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request_queue.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request_queue_callback_installer.h"
#import "ios/chrome/browser/overlays/model/public/web_content_area/http_auth_overlay.h"
#import "ios/chrome/browser/overlays/model/public/web_content_area/java_script_alert_dialog_overlay.h"
#import "ios/chrome/browser/permissions/model/permissions_metrics.h"
#import "ios/chrome/browser/permissions/model/permissions_tab_helper.h"
#import "ios/chrome/browser/reader_mode/model/reader_mode_content_tab_helper.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/incognito_lock_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/incognito_state.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/snapshots/model/snapshot_source_tab_helper.h"
#import "ios/chrome/browser/snapshots/model/snapshot_tab_helper.h"
#import "ios/chrome/browser/tab_insertion/model/tab_insertion_browser_agent.h"
#import "ios/chrome/browser/tabs/model/tabs_dependency_installer_manager.h"
#import "ios/chrome/browser/web/model/blocked_popup_tab_helper.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/testing/scoped_block_swizzler.h"
#import "ios/web/common/features.h"
#import "ios/web/public/navigation/navigation_item.h"
#import "ios/web/public/permissions/permissions.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/fakes/fake_web_state_delegate.h"
#import "ios/web/public/test/web_state_test_util.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/ui/crw_web_view_proxy.h"
#import "ios/web/public/ui/java_script_dialog_presenter.h"
#import "ios/web/public/web_state.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util.h"
#import "ui/base/models/image_model.h"
#import "ui/base/mojom/window_open_disposition.mojom-shared.h"
#import "url/origin.h"

const char kURL1[] = "https://www.some.url.com";
const char kURL2[] = "https://www.some.url2.com";

namespace {

// OverlayRequestCallbackInstaller that counts how many requests were added to
// an OverlayRequestQueue, even if they are subsequently closed or cancelled.
class CountingOverlayRequestCallbackInstaller
    : public OverlayRequestCallbackInstaller {
 public:
  explicit CountingOverlayRequestCallbackInstaller(int* request_count)
      : request_count_(request_count) {}
  ~CountingOverlayRequestCallbackInstaller() override = default;

 private:
  // OverlayRequestCallbackInstaller:
  const OverlayRequestSupport* GetRequestSupport() const override {
    return OverlayRequestSupport::All();
  }
  void InstallCallbacksInternal(OverlayRequest* request) override {
    ++(*request_count_);
  }

  raw_ptr<int> request_count_;
};

class StubAppLauncherTabHelperDelegate : public AppLauncherTabHelperDelegate {
 public:
  void CompleteAppLaunch() {
    CHECK(app_launch_completion_);
    CHECK(back_to_app_completion_);
    std::move(app_launch_completion_).Run(/*success=*/true);
    std::move(back_to_app_completion_).Run();
  }

  // Whether `LaunchAppForTabHelper()` was called and the launch has not been
  // completed yet.
  bool IsAppLaunchPending() const { return !!app_launch_completion_; }

  // AppLauncherTabHelperDelegate:
  void LaunchAppForTabHelper(
      AppLauncherTabHelper* tab_helper,
      const GURL& url,
      base::OnceCallback<void(bool)> completion,
      base::OnceCallback<void()> back_to_app_completion) override {
    app_launch_completion_ = std::move(completion);
    back_to_app_completion_ = std::move(back_to_app_completion);
  }
  void ShowAppLaunchAlert(AppLauncherTabHelper* tab_helper,
                          AppLauncherAlertCause cause,
                          base::OnceCallback<void(bool)> completion) override {
    std::move(completion).Run(/*user_allowed=*/false);
  }

 private:
  base::OnceCallback<void(bool)> app_launch_completion_;
  base::OnceCallback<void()> back_to_app_completion_;
};

}  // namespace

@interface WebStateDelegateTestAppLauncherPresentationProvider
    : NSObject <AppLauncherTabHelperBrowserPresentationProvider>
@end

@implementation WebStateDelegateTestAppLauncherPresentationProvider

- (BOOL)isBrowserPresentingUI {
  return NO;
}

@end

// Test fixture for WebStateDelegateTabHelper.
class WebStateDelegateBrowserAgentTest : public PlatformTest {
 public:
  WebStateDelegateBrowserAgentTest()
      : WebStateDelegateBrowserAgentTest(base::test::ScopedFeatureList()) {}
  ~WebStateDelegateBrowserAgentTest() override = default;

 protected:
  // Initializes `feature_list_` before `task_environment_` is constructed.
  explicit WebStateDelegateBrowserAgentTest(
      base::test::ScopedFeatureList feature_list)
      : feature_list_(std::move(feature_list)) {
    // Ensure RequestToLaunchApp() treats the application as active on device
    // bots.
    application_state_swizzler_ = std::make_unique<ScopedBlockSwizzler>(
        [UIApplication class], @selector(applicationState), ^{
          return UIApplicationStateActive;
        });
    profile_ = TestProfileIOS::Builder().Build();
    browser_ = std::make_unique<TestBrowser>(profile_.get());
    TabInsertionBrowserAgent::CreateForBrowser(browser_.get());
    WebStateDelegateBrowserAgent::CreateForBrowser(browser_.get());
    app_launcher_presentation_provider_ =
        [[WebStateDelegateTestAppLauncherPresentationProvider alloc] init];
  }

  web::WebStateDelegate* delegate() {
    return WebStateDelegateBrowserAgent::FromBrowser(browser_.get());
  }

  web::WebState* InsertNewWebState(const GURL& url) {
    web::NavigationManager::WebLoadParams load_params(url);
    load_params.transition_type = ui::PAGE_TRANSITION_TYPED;

    web::WebState::CreateParams create_params(browser_->GetProfile());
    create_params.created_with_opener = false;

    std::unique_ptr<web::WebState> web_state =
        web::WebState::Create(create_params);
    OverlayRequestQueue::CreateForWebState(web_state.get());
    InfoBarManagerImpl::CreateForWebState(web_state.get());
    BlockedPopupTabHelper::CreateForWebState(web_state.get());
    SnapshotTabHelper::CreateForWebState(web_state.get());
    SnapshotSourceTabHelper::CreateForWebState(web_state.get());
    PermissionsTabHelper::CreateForWebState(web_state.get());
    data_controls::DataControlsTabHelper::CreateForWebState(web_state.get());
    web_state->GetNavigationManager()->LoadURLWithParams(load_params);

    WebStateList* web_state_list = browser_->GetWebStateList();
    web_state_list->InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::Automatic().Activate());
    return web_state_list->GetActiveWebState();
  }

  web::FakeWebState* InsertFakeWebState(const GURL& url) {
    auto web_state = std::make_unique<web::FakeWebState>();
    web_state->SetBrowserState(profile_.get());
    web_state->SetNavigationManager(
        std::make_unique<web::FakeNavigationManager>());
    web_state->SetCurrentURL(url);
    web_state->WasShown();
    OverlayRequestQueue::CreateForWebState(web_state.get());
    InfoBarManagerImpl::CreateForWebState(web_state.get());
    PermissionsTabHelper::CreateForWebState(web_state.get());
    web::FakeWebState* raw_web_state = web_state.get();
    browser_->GetWebStateList()->InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::Automatic().Activate());
    return raw_web_state;
  }

  AppLauncherTabHelper* AttachAppLauncherTabHelper(web::WebState* web_state) {
    AppLauncherTabHelper::CreateForWebState(
        web_state, [[AppLauncherAbuseDetector alloc] init],
        /*incognito=*/false);
    AppLauncherTabHelper* tab_helper =
        AppLauncherTabHelper::FromWebState(web_state);
    tab_helper->SetDelegate(&app_launcher_delegate_);
    tab_helper->SetBrowserPresentationProvider(
        app_launcher_presentation_provider_);
    return tab_helper;
  }

  ActorTabHelper* AttachActorTabHelper(web::WebState* web_state,
                                       actor::ActorControlState control_state) {
    ActorTabHelper::CreateForWebState(web_state);
    ActorTabHelper* tab_helper = ActorTabHelper::FromWebState(web_state);
    tab_helper->SetControlState(control_state);
    return tab_helper;
  }

  std::unique_ptr<OverlayRequestQueueCallbackInstaller>
  InstallCountingOverlayRequestInstaller(web::WebState* web_state,
                                         OverlayModality modality,
                                         int* request_count) {
    std::unique_ptr<OverlayRequestQueueCallbackInstaller> queue_installer =
        OverlayRequestQueueCallbackInstaller::Create(web_state, modality);
    queue_installer->AddRequestCallbackInstaller(
        std::make_unique<CountingOverlayRequestCallbackInstaller>(
            request_count));
    return queue_installer;
  }

 protected:
  // Declared before `task_environment_` so feature overrides are initialized
  // before it starts and outlive its destruction.
  base::test::ScopedFeatureList feature_list_;
  web::WebTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<ScopedBlockSwizzler> application_state_swizzler_;
  std::unique_ptr<TestProfileIOS> profile_;
  StubAppLauncherTabHelperDelegate app_launcher_delegate_;
  WebStateDelegateTestAppLauncherPresentationProvider*
      app_launcher_presentation_provider_;
  std::unique_ptr<TestBrowser> browser_;
};

// Test that CreateNewWebState() creates a new web state in the correct place.
TEST_F(WebStateDelegateBrowserAgentTest, CreateNewWebState) {
  web::WebState* web_state = InsertNewWebState(GURL(kURL1));
  web::WebState* web_state2 =
      delegate()->CreateNewWebState(web_state, GURL(kURL2), GURL(kURL1), true);
  EXPECT_NE(web_state2, nullptr);

  // Check that it was inserted correctly
  EXPECT_EQ(browser_->GetWebStateList()->GetIndexOfWebState(web_state2),
            browser_->GetWebStateList()->GetIndexOfWebState(web_state) + 1);
}

// Test that CreateNewWebState() doesn't create a popup if popups aren't
// enabled.
TEST_F(WebStateDelegateBrowserAgentTest, CreateNewWebStateAndPopup) {
  web::WebState* web_state = InsertNewWebState(GURL(kURL1));

  // Verify that this webstate's popups are blocked
  BlockedPopupTabHelper* popup_helper =
      BlockedPopupTabHelper::FromWebState(web_state);
  EXPECT_TRUE(popup_helper->ShouldBlockPopup(GURL(kURL1)));
  // Create a new webstate without user initiation.
  web::WebState* web_state2 =
      delegate()->CreateNewWebState(web_state, GURL(kURL2), GURL(kURL1), false);
  // Expect that the webstate isn't created, returned, or inserted into the\
  // web state list.
  EXPECT_EQ(web_state2, nullptr);
  EXPECT_EQ(browser_->GetWebStateList()->count(), 1);
}

// Test that CreateNewWebState() and CloseWebState() are dropped (including
// from background opener WebStates) while a call-prompt app launch (e.g.
// facetime-audio:) is pending in the active WebState, and allowed again once
// the launch resolves.
TEST_F(WebStateDelegateBrowserAgentTest,
       DropWindowRequestsDuringCallPromptLaunch) {
  web::WebState* opener_web_state = InsertNewWebState(GURL(kURL1));
  AttachAppLauncherTabHelper(opener_web_state);
  web::WebState* active_web_state = InsertNewWebState(GURL(kURL1));
  AppLauncherTabHelper* tab_helper =
      AttachAppLauncherTabHelper(active_web_state);
  active_web_state->WasShown();

  tab_helper->RequestToLaunchApp(GURL("facetime-audio://+1234"), GURL(kURL1),
                                 /*link_transition=*/true,
                                 /*is_user_initiated=*/true,
                                 /*user_tapped_recently=*/true);
  ASSERT_TRUE(tab_helper->IsCallPromptLaunchPending());

  // Window open and close requests from both the active WebState and a
  // background opener WebState are dropped while the call prompt is pending.
  EXPECT_EQ(nullptr, delegate()->CreateNewWebState(
                         active_web_state, GURL(kURL2), GURL(kURL1), true));
  EXPECT_EQ(nullptr, delegate()->CreateNewWebState(
                         opener_web_state, GURL(kURL2), GURL(kURL1), true));
  delegate()->CloseWebState(active_web_state);
  delegate()->CloseWebState(opener_web_state);
  EXPECT_EQ(browser_->GetWebStateList()->count(), 2);

  // Once the call prompt launch completes, window requests succeed again.
  app_launcher_delegate_.CompleteAppLaunch();
  ASSERT_FALSE(tab_helper->IsCallPromptLaunchPending());
  EXPECT_NE(nullptr, delegate()->CreateNewWebState(
                         active_web_state, GURL(kURL2), GURL(kURL1), true));
  EXPECT_EQ(browser_->GetWebStateList()->count(), 3);
}

// Test that window open and close requests are allowed while an app launch
// that shows no iOS system prompt (e.g. calshow:) is pending. Chrome is
// backgrounded for the whole round-trip for those schemes, so the renderer is
// suspended and there is nothing to spoof; dropping the requests would instead
// orphan tabs, since a page that launches an app and then closes itself gets
// no second chance to call `window.close()`.
TEST_F(WebStateDelegateBrowserAgentTest,
       AllowWindowRequestsDuringNonPromptLaunch) {
  WebStateList* web_state_list = browser_->GetWebStateList();
  web::WebState* active_web_state = InsertNewWebState(GURL(kURL1));
  AppLauncherTabHelper* tab_helper =
      AttachAppLauncherTabHelper(active_web_state);
  active_web_state->WasShown();

  tab_helper->RequestToLaunchApp(GURL("calshow://1234"), GURL(kURL1),
                                 /*link_transition=*/true,
                                 /*is_user_initiated=*/true,
                                 /*user_tapped_recently=*/true);
  // The launch is under way, but it shows no system prompt.
  ASSERT_TRUE(app_launcher_delegate_.IsAppLaunchPending());
  ASSERT_FALSE(tab_helper->IsCallPromptLaunchPending());

  EXPECT_NE(nullptr, delegate()->CreateNewWebState(
                         active_web_state, GURL(kURL2), GURL(kURL1), true));
  EXPECT_EQ(web_state_list->count(), 2);

  // The DOM insertion above activated the new WebState. Re-activate the
  // launching WebState so the close request below is evaluated against it.
  web_state_list->ActivateWebStateAt(
      web_state_list->GetIndexOfWebState(active_web_state));

  delegate()->CloseWebState(active_web_state);
  EXPECT_EQ(web_state_list->count(), 1);
}

// Test that CloseWebState() removed the web state from the web state list.
TEST_F(WebStateDelegateBrowserAgentTest, CloseWebState) {
  web::WebState* web_state = InsertNewWebState(GURL(kURL1));
  delegate()->CloseWebState(web_state);
  EXPECT_EQ(browser_->GetWebStateList()->count(), 0);
}

// Test that the new tab options for OpenURLFromWebState() creates new web
// states and activates them appropriately.
TEST_F(WebStateDelegateBrowserAgentTest, OpenURLNewTabs) {
  web::WebState* web_state = InsertNewWebState(GURL(kURL1));
  web::WebState::OpenURLParams fg_open_params(
      GURL(kURL2), web::Referrer(),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui::PAGE_TRANSITION_LINK, false);
  web::WebState* web_state2 =
      delegate()->OpenURLFromWebState(web_state, fg_open_params);
  EXPECT_EQ(browser_->GetWebStateList()->count(), 2);
  // `kNewForegroundTab` should activate the newly added webstate.
  EXPECT_EQ(browser_->GetWebStateList()->GetActiveWebState(), web_state2);

  web::WebState::OpenURLParams bg_open_params(
      GURL(kURL2), web::Referrer(),
      ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
      ui::PAGE_TRANSITION_LINK, false);
  delegate()->OpenURLFromWebState(web_state, bg_open_params);
  EXPECT_EQ(browser_->GetWebStateList()->count(), 3);
  // `kNewBackgroundTab` should *not* activate the newly added webstate, so
  // web_state2 should still be active.
  EXPECT_EQ(browser_->GetWebStateList()->GetActiveWebState(), web_state2);
}

// Tests that OpenURLFromWebState() correctly copies the text fragment.
TEST_F(WebStateDelegateBrowserAgentTest,
       OpenURLWithInternalScrollToTextFragment) {
  web::WebState* web_state = InsertNewWebState(GURL(kURL1));
  web::WebState::OpenURLParams open_params(
      GURL(kURL2), web::Referrer(),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui::PAGE_TRANSITION_LINK, false);
  open_params.internal_scroll_to_text_fragment = "start,end";
  web::WebState* web_state2 =
      delegate()->OpenURLFromWebState(web_state, open_params);

  ASSERT_TRUE(web_state2);
  web::NavigationItem* pending_item =
      web_state2->GetNavigationManager()->GetPendingItem();
  ASSERT_TRUE(pending_item);
  ASSERT_TRUE(pending_item->GetInternalScrollToTextFragment().has_value());
  EXPECT_EQ("start,end",
            pending_item->GetInternalScrollToTextFragment().value());
}

// Tests that OpenURLFromWebState() doesn't create a new tab with the
// `kCurrentTab` option.
TEST_F(WebStateDelegateBrowserAgentTest, OpenURLCurrentTab) {
  InsertNewWebState(GURL(kURL1));
  web::WebState::OpenURLParams open_params(
      GURL(kURL2), web::Referrer(),
      ui::mojom::WindowOpenDisposition::kCurrentTab, ui::PAGE_TRANSITION_LINK,
      false);
  EXPECT_EQ(browser_->GetWebStateList()->count(), 1);
}

// Tests that OpenURLFromWebState() returns nullptr without crashing if the
// source WebState is not in the WebStateList.
TEST_F(WebStateDelegateBrowserAgentTest,
       OpenURLFromWebStateNotInWebStateListReturnsNullptr) {
  auto standalone_web_state = std::make_unique<web::FakeWebState>();
  standalone_web_state->SetBrowserState(profile_.get());
  web::WebState::OpenURLParams fg_open_params(
      GURL(kURL2), web::Referrer(),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui::PAGE_TRANSITION_LINK, false);
  EXPECT_EQ(nullptr, delegate()->OpenURLFromWebState(standalone_web_state.get(),
                                                     fg_open_params));

  web::WebState::OpenURLParams bg_open_params(
      GURL(kURL2), web::Referrer(),
      ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
      ui::PAGE_TRANSITION_LINK, false);
  EXPECT_EQ(nullptr, delegate()->OpenURLFromWebState(standalone_web_state.get(),
                                                     bg_open_params));

  web::WebState::OpenURLParams popup_open_params(
      GURL(kURL2), web::Referrer(), ui::mojom::WindowOpenDisposition::kNewPopup,
      ui::PAGE_TRANSITION_LINK, false);
  EXPECT_EQ(nullptr, delegate()->OpenURLFromWebState(standalone_web_state.get(),
                                                     popup_open_params));
}

// Tests that OnAuthRequired() adds an HTTP authentication overlay request to
// the WebState's OverlayRequestQueue at OverlayModality::kWebContentArea.
TEST_F(WebStateDelegateBrowserAgentTest, OnAuthRequired) {
  NSURLProtectionSpace* protection_space =
      [[NSURLProtectionSpace alloc] initWithProxyHost:@"http://chromium.test"
                                                 port:0
                                                 type:nil
                                                realm:nil
                                 authenticationMethod:nil];
  NSURLCredential* credential =
      [[NSURLCredential alloc] initWithUser:@""
                                   password:@""
                                persistence:NSURLCredentialPersistenceNone];
  web::WebStateDelegate::HTTPAuthCallback callback =
      base::BindOnce(^(NSString* user, NSString* password){
      });
  web::WebState* web_state = InsertNewWebState(GURL(kURL1));
  delegate()->OnAuthRequired(web_state, protection_space, credential,
                             std::move(callback));

  // Verify that an HTTP auth overlay request has been created for the WebState.
  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      web_state, OverlayModality::kWebContentArea);
  ASSERT_TRUE(queue);
  OverlayRequest* request = queue->front_request();
  EXPECT_TRUE(request);
  EXPECT_TRUE(request->GetConfig<HTTPAuthOverlayRequestConfig>());
}

// Test that OnProxyAuthChallenge defaults to OnAuthRequired and adds an HTTP
// auth overlay request for non-managed profiles.
TEST_F(WebStateDelegateBrowserAgentTest,
       OnProxyAuthChallenge_DefaultsToOnAuthRequired) {
  if (@available(iOS 18.1, *)) {
    NSURLProtectionSpace* protection_space =
        [[NSURLProtectionSpace alloc] initWithProxyHost:@"http://chromium.test"
                                                   port:0
                                                   type:nil
                                                  realm:nil
                                   authenticationMethod:nil];
    NSURLCredential* credential =
        [[NSURLCredential alloc] initWithUser:@""
                                     password:@""
                                  persistence:NSURLCredentialPersistenceNone];
    web::WebState* web_state = InsertNewWebState(GURL(kURL1));
    delegate()->OnProxyAuthChallenge(web_state, protection_space, credential,
                                     /*failure_response=*/nil,
                                     base::DoNothing());

    OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
        web_state, OverlayModality::kWebContentArea);
    ASSERT_TRUE(queue);
    OverlayRequest* request = queue->front_request();
    ASSERT_TRUE(request);
    EXPECT_TRUE(request->GetConfig<HTTPAuthOverlayRequestConfig>());
  } else {
    GTEST_SKIP() << "Requires iOS 18.1+";
  }
}

// Tests that GetJavaScriptDialogPresenter() returns an overlay-based JavaScript
// dialog presenter.
TEST_F(WebStateDelegateBrowserAgentTest, GetJavaScriptDialogPresenter) {
  // Verify that the delegate returns a non-null presenter.
  web::WebState* web_state = InsertNewWebState(GURL(kURL1));
  web::JavaScriptDialogPresenter* presenter =
      delegate()->GetJavaScriptDialogPresenter(web_state);
  EXPECT_TRUE(presenter);

  // Present a JavaScript alert.
  GURL kOriginUrl("http://chromium.test");
  presenter->RunJavaScriptAlertDialog(
      web_state, url::Origin::Create(kOriginUrl), @"", base::DoNothing());

  // Verify that JavaScript alert OverlayRequest has been added to the
  // WebState's queue.
  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      web_state, OverlayModality::kWebContentArea);
  ASSERT_TRUE(queue);
  OverlayRequest* request = queue->front_request();
  EXPECT_TRUE(request);
  EXPECT_TRUE(request->GetConfig<JavaScriptAlertDialogRequest>());
}

// Tests that copy is allowed by default for non-enterprise profiles.
TEST_F(WebStateDelegateBrowserAgentTest, ShouldAllowCopy) {
  web::WebState* web_state = InsertNewWebState(GURL(kURL1));
  base::RunLoop run_loop;
  delegate()->ShouldAllowCopy(web_state,
                              base::BindLambdaForTesting([&](bool allowed) {
                                EXPECT_TRUE(allowed);
                                run_loop.Quit();
                              }));
  run_loop.Run();
}

// Tests that paste is allowed by default for non-enterprise profiles.
TEST_F(WebStateDelegateBrowserAgentTest, ShouldAllowPaste) {
  web::WebState* web_state = InsertNewWebState(GURL(kURL1));
  base::RunLoop run_loop;
  delegate()->ShouldAllowPaste(web_state,
                               base::BindLambdaForTesting([&](bool allowed) {
                                 EXPECT_TRUE(allowed);
                                 run_loop.Quit();
                               }));
  run_loop.Run();
}

// Tests that cut is allowed by default for non-enterprise profiles.
TEST_F(WebStateDelegateBrowserAgentTest, ShouldAllowCut) {
  web::WebState* web_state = InsertNewWebState(GURL(kURL1));
  base::RunLoop run_loop;
  delegate()->ShouldAllowCut(web_state,
                             base::BindLambdaForTesting([&](bool allowed) {
                               EXPECT_TRUE(allowed);
                               run_loop.Quit();
                             }));
  run_loop.Run();
}

// Tests that HandlePermissionsDecisionRequest immediately grants permission
// when HostContentSettingsMap has an explicit ALLOW rule and
// kDomainLevelSitePermissions is enabled.
TEST_F(WebStateDelegateBrowserAgentTest,
       HandlePermissionsDecisionRequestExplicitAllow) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kDomainLevelSitePermissions);
  base::HistogramTester histogram_tester;

  web::FakeWebState* web_state = InsertFakeWebState(GURL(kURL1));

  scoped_refptr<HostContentSettingsMap> settings_map =
      ios::HostContentSettingsMapFactory::GetForProfile(profile_.get());
  settings_map->SetContentSettingDefaultScope(
      GURL(kURL1), GURL(kURL1), ContentSettingsType::MEDIASTREAM_CAMERA,
      CONTENT_SETTING_ALLOW);

  base::test::TestFuture<web::PermissionDecision> decision_future;
  delegate()->HandlePermissionsDecisionRequest(
      web_state, @[ @(web::PermissionCamera) ],
      url::Origin::Create(web_state->GetLastCommittedURL()),
      base::CallbackToBlock(decision_future.GetCallback()));
  EXPECT_EQ(web::PermissionDecisionGrant, decision_future.Get());
  histogram_tester.ExpectUniqueSample(
      kPermissionRequestResolutionCameraHistogram,
      IOSPermissionRequestResolution::kAllowedBySavedSetting, 1);
}

// Tests that HandlePermissionsDecisionRequest denies a request from a
// document that hasn't committed yet, e.g. a popup scripted by its opener while
// its first navigation is pending, without showing a prompt.
TEST_F(WebStateDelegateBrowserAgentTest,
       HandlePermissionsDecisionRequestDeniedBeforeFirstCommit) {
  base::HistogramTester histogram_tester;
  web::FakeWebState* web_state = InsertFakeWebState(GURL());

  base::test::TestFuture<web::PermissionDecision> decision_future;
  delegate()->HandlePermissionsDecisionRequest(
      web_state, @[ @(web::PermissionMicrophone) ],
      url::Origin::Create(GURL(kURL1)),
      base::CallbackToBlock(decision_future.GetCallback()));

  EXPECT_EQ(web::PermissionDecisionDeny, decision_future.Get());
  EXPECT_EQ(0U, OverlayRequestQueue::FromWebState(
                    web_state, OverlayModality::kWebContentArea)
                    ->size());
  histogram_tester.ExpectUniqueSample(
      kPermissionRequestResolutionMicrophoneHistogram,
      IOSPermissionRequestResolution::kDeniedOriginMismatch, 1);
}

// Tests that HandlePermissionsDecisionRequest denies a request whose origin
// no longer matches the committed document, e.g. because the requesting
// document was replaced while the request was in flight.
TEST_F(WebStateDelegateBrowserAgentTest,
       HandlePermissionsDecisionRequestDeniedForOtherOrigin) {
  base::HistogramTester histogram_tester;
  web::FakeWebState* web_state = InsertFakeWebState(GURL(kURL1));

  base::test::TestFuture<web::PermissionDecision> decision_future;
  delegate()->HandlePermissionsDecisionRequest(
      web_state, @[ @(web::PermissionCamera) ],
      url::Origin::Create(GURL("https://requester.example.com")),
      base::CallbackToBlock(decision_future.GetCallback()));

  EXPECT_EQ(web::PermissionDecisionDeny, decision_future.Get());
  EXPECT_EQ(0U, OverlayRequestQueue::FromWebState(
                    web_state, OverlayModality::kWebContentArea)
                    ->size());
  histogram_tester.ExpectUniqueSample(
      kPermissionRequestResolutionCameraHistogram,
      IOSPermissionRequestResolution::kDeniedOriginMismatch, 1);
}

// Tests that HandlePermissionsDecisionRequest prompts for a request from the
// committed document's origin.
TEST_F(WebStateDelegateBrowserAgentTest,
       HandlePermissionsDecisionRequestPromptsForCommittedOrigin) {
  web::FakeWebState* web_state = InsertFakeWebState(GURL(kURL1));

  delegate()->HandlePermissionsDecisionRequest(
      web_state, @[ @(web::PermissionCamera) ],
      url::Origin::Create(GURL(kURL1)),
      ^(web::PermissionDecision decision){
      });

  EXPECT_EQ(1U, OverlayRequestQueue::FromWebState(
                    web_state, OverlayModality::kWebContentArea)
                    ->size());
}

// Tests that HandlePermissionsDecisionRequest immediately denies permission
// when HostContentSettingsMap has an explicit BLOCK rule and
// kDomainLevelSitePermissions is enabled.
TEST_F(WebStateDelegateBrowserAgentTest,
       HandlePermissionsDecisionRequestExplicitBlock) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kDomainLevelSitePermissions);
  base::HistogramTester histogram_tester;

  web::FakeWebState* web_state = InsertFakeWebState(GURL(kURL1));

  scoped_refptr<HostContentSettingsMap> settings_map =
      ios::HostContentSettingsMapFactory::GetForProfile(profile_.get());
  settings_map->SetContentSettingDefaultScope(
      GURL(kURL1), GURL(kURL1), ContentSettingsType::MEDIASTREAM_MIC,
      CONTENT_SETTING_BLOCK);

  base::test::TestFuture<web::PermissionDecision> decision_future;
  delegate()->HandlePermissionsDecisionRequest(
      web_state, @[ @(web::PermissionMicrophone) ],
      url::Origin::Create(web_state->GetLastCommittedURL()),
      base::CallbackToBlock(decision_future.GetCallback()));
  EXPECT_EQ(web::PermissionDecisionDeny, decision_future.Get());
  histogram_tester.ExpectUniqueSample(
      kPermissionRequestResolutionMicrophoneHistogram,
      IOSPermissionRequestResolution::kDeniedBySavedSetting, 1);
}

// Tests that HandlePermissionsDecisionRequest immediately denies permission
// without presenting a dialog when one requested permission is ALLOW but
// another is BLOCK.
TEST_F(WebStateDelegateBrowserAgentTest,
       HandlePermissionsDecisionRequestMixedBlockAndAllow) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kDomainLevelSitePermissions);
  base::HistogramTester histogram_tester;

  web::FakeWebState* web_state = InsertFakeWebState(GURL(kURL1));

  scoped_refptr<HostContentSettingsMap> settings_map =
      ios::HostContentSettingsMapFactory::GetForProfile(profile_.get());
  settings_map->SetContentSettingDefaultScope(
      GURL(kURL1), GURL(kURL1), ContentSettingsType::MEDIASTREAM_CAMERA,
      CONTENT_SETTING_ALLOW);
  settings_map->SetContentSettingDefaultScope(
      GURL(kURL1), GURL(kURL1), ContentSettingsType::MEDIASTREAM_MIC,
      CONTENT_SETTING_BLOCK);

  base::test::TestFuture<web::PermissionDecision> decision_future;
  delegate()->HandlePermissionsDecisionRequest(
      web_state, @[ @(web::PermissionCamera), @(web::PermissionMicrophone) ],
      url::Origin::Create(web_state->GetLastCommittedURL()),
      base::CallbackToBlock(decision_future.GetCallback()));
  EXPECT_EQ(web::PermissionDecisionDeny, decision_future.Get());
  histogram_tester.ExpectUniqueSample(
      kPermissionRequestResolutionCameraAndMicrophoneHistogram,
      IOSPermissionRequestResolution::kDeniedBySavedSetting, 1);

  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      web_state, OverlayModality::kWebContentArea);
  EXPECT_EQ(0U, queue->size());
}

// Fixture for testing `HandlePermissionsDecisionRequest` denied-permission
// recording with `kBlockedPermissionsBadge` parameterized before
// `WebTaskEnvironment` starts.
class WebStateDelegateBlockedPermissionsBadgeTest
    : public WebStateDelegateBrowserAgentTest,
      public testing::WithParamInterface<bool> {
 public:
  WebStateDelegateBlockedPermissionsBadgeTest()
      : WebStateDelegateBrowserAgentTest(
            GetParam()
                ? base::test::ScopedFeatureList(
                      {kDomainLevelSitePermissions, kBlockedPermissionsBadge})
                : base::test::ScopedFeatureList({kDomainLevelSitePermissions},
                                                {kBlockedPermissionsBadge})) {}
};

// Tests that `HandlePermissionsDecisionRequest` records only permissions with
// an explicit per-site `CONTENT_SETTING_BLOCK` exception (excluding allowed
// permissions in a mixed request and wildcard global-default blocks) when
// `kBlockedPermissionsBadge` is enabled, and records nothing when disabled.
TEST_P(WebStateDelegateBlockedPermissionsBadgeTest,
       RecordsOnlyExplicitBlocksWhenEnabled) {
  const GURL url(kURL1);
  web::FakeWebState* web_state = InsertFakeWebState(url);

  scoped_refptr<HostContentSettingsMap> settings_map =
      ios::HostContentSettingsMapFactory::GetForProfile(profile_.get());
  settings_map->SetContentSettingDefaultScope(
      url, url, ContentSettingsType::MEDIASTREAM_CAMERA, CONTENT_SETTING_ALLOW);
  settings_map->SetContentSettingDefaultScope(
      url, url, ContentSettingsType::MEDIASTREAM_MIC, CONTENT_SETTING_BLOCK);

  const url::Origin origin = url::Origin::Create(url);
  base::test::TestFuture<web::PermissionDecision> mixed_future;
  delegate()->HandlePermissionsDecisionRequest(
      web_state, @[ @(web::PermissionCamera), @(web::PermissionMicrophone) ],
      origin, base::CallbackToBlock(mixed_future.GetCallback()));
  EXPECT_EQ(web::PermissionDecisionDeny, mixed_future.Get());

  PermissionsTabHelper* tab_helper =
      PermissionsTabHelper::FromWebState(web_state);
  const std::set<web::Permission> expected_denied =
      GetParam() ? std::set<web::Permission>{web::PermissionMicrophone}
                 : std::set<web::Permission>{};
  EXPECT_EQ(expected_denied, tab_helper->denied_permissions());

  // A wildcard global-default block denies the request without recording it.
  settings_map->SetContentSettingDefaultScope(
      url, url, ContentSettingsType::MEDIASTREAM_CAMERA,
      CONTENT_SETTING_DEFAULT);
  settings_map->SetDefaultContentSetting(
      ContentSettingsType::MEDIASTREAM_CAMERA, CONTENT_SETTING_BLOCK);
  base::test::TestFuture<web::PermissionDecision> default_block_future;
  delegate()->HandlePermissionsDecisionRequest(
      web_state, @[ @(web::PermissionCamera) ], origin,
      base::CallbackToBlock(default_block_future.GetCallback()));
  EXPECT_EQ(web::PermissionDecisionDeny, default_block_future.Get());
  EXPECT_EQ(expected_denied, tab_helper->denied_permissions());
}

INSTANTIATE_TEST_SUITE_P(All,
                         WebStateDelegateBlockedPermissionsBadgeTest,
                         testing::Bool());

// Tests that HandlePermissionsDecisionRequest falls back to presenting a dialog
// when one requested permission is ALLOW but another is unconfigured (ASK).
TEST_F(WebStateDelegateBrowserAgentTest,
       HandlePermissionsDecisionRequestMixedAllowAndUnconfigured) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kDomainLevelSitePermissions);
  base::HistogramTester histogram_tester;

  web::FakeWebState* web_state = InsertFakeWebState(GURL(kURL1));

  scoped_refptr<HostContentSettingsMap> settings_map =
      ios::HostContentSettingsMapFactory::GetForProfile(profile_.get());
  settings_map->SetContentSettingDefaultScope(
      GURL(kURL1), GURL(kURL1), ContentSettingsType::MEDIASTREAM_CAMERA,
      CONTENT_SETTING_ALLOW);

  const url::Origin origin =
      url::Origin::Create(web_state->GetLastCommittedURL());
  delegate()->HandlePermissionsDecisionRequest(
      web_state, @[ @(web::PermissionCamera), @(web::PermissionMicrophone) ],
      origin,
      ^(web::PermissionDecision decision){
      });

  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      web_state, OverlayModality::kWebContentArea);
  EXPECT_EQ(1U, queue->size());
  histogram_tester.ExpectUniqueSample(
      kPermissionRequestResolutionCameraAndMicrophoneHistogram,
      IOSPermissionRequestResolution::kPromptShown, 1);
}

// Tests that when `kDomainLevelSitePermissions` is disabled (with
// `kDenyPermissionsInBackground` left enabled by default), configured content
// settings are bypassed and the dialog is presented.
TEST_F(WebStateDelegateBrowserAgentTest,
       HandlePermissionsDecisionRequestFeatureDisabledFallsBackToDialog) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kDomainLevelSitePermissions);
  base::HistogramTester histogram_tester;

  web::FakeWebState* web_state = InsertFakeWebState(GURL(kURL1));

  scoped_refptr<HostContentSettingsMap> settings_map =
      ios::HostContentSettingsMapFactory::GetForProfile(profile_.get());
  settings_map->SetContentSettingDefaultScope(
      GURL(kURL1), GURL(kURL1), ContentSettingsType::MEDIASTREAM_CAMERA,
      CONTENT_SETTING_ALLOW);

  const url::Origin origin =
      url::Origin::Create(web_state->GetLastCommittedURL());
  delegate()->HandlePermissionsDecisionRequest(
      web_state, @[ @(web::PermissionCamera) ], origin,
      ^(web::PermissionDecision decision){
      });

  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      web_state, OverlayModality::kWebContentArea);
  EXPECT_EQ(1U, queue->size());
  histogram_tester.ExpectUniqueSample(
      kPermissionRequestResolutionCameraHistogram,
      IOSPermissionRequestResolution::kPromptShown, 1);
}

// Tests that when both `kDomainLevelSitePermissions` and
// `kDenyPermissionsInBackground` are disabled, a hidden tab with a saved
// setting bypasses background denial and saved settings and presents the
// dialog.
TEST_F(WebStateDelegateBrowserAgentTest,
       HandlePermissionsDecisionRequestBothFlagsDisabledFallsBackToDialog) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitFromCommandLine(
      /*enable_features=*/"",
      /*disable_features=*/
      "DenyPermissionsInBackground,DomainLevelSitePermissions");
  base::HistogramTester histogram_tester;

  web::FakeWebState* web_state = InsertFakeWebState(GURL(kURL1));
  web_state->WasHidden();

  scoped_refptr<HostContentSettingsMap> settings_map =
      ios::HostContentSettingsMapFactory::GetForProfile(profile_.get());
  settings_map->SetContentSettingDefaultScope(
      GURL(kURL1), GURL(kURL1), ContentSettingsType::MEDIASTREAM_CAMERA,
      CONTENT_SETTING_ALLOW);

  delegate()->HandlePermissionsDecisionRequest(
      web_state, @[ @(web::PermissionCamera) ],
      url::Origin::Create(web_state->GetLastCommittedURL()),
      ^(web::PermissionDecision decision){
      });

  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      web_state, OverlayModality::kWebContentArea);
  EXPECT_EQ(1U, queue->size());
  histogram_tester.ExpectUniqueSample(
      kPermissionRequestResolutionCameraHistogram,
      IOSPermissionRequestResolution::kPromptShown, 1);
}

// Tests that `HandlePermissionsDecisionRequest` still denies permission when
// the WebState is not visible and `kDomainLevelSitePermissions` is disabled
// (with `kDenyPermissionsInBackground` left enabled by default).
TEST_F(WebStateDelegateBrowserAgentTest,
       HandlePermissionsDecisionRequestDeniedInBackgroundWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kDomainLevelSitePermissions);
  base::HistogramTester histogram_tester;

  web::FakeWebState* web_state = InsertFakeWebState(GURL(kURL1));
  web_state->WasHidden();

  base::test::TestFuture<web::PermissionDecision> decision_future;
  delegate()->HandlePermissionsDecisionRequest(
      web_state, @[ @(web::PermissionCamera) ],
      url::Origin::Create(web_state->GetLastCommittedURL()),
      base::CallbackToBlock(decision_future.GetCallback()));
  EXPECT_EQ(web::PermissionDecisionDeny, decision_future.Get());
  histogram_tester.ExpectUniqueSample(
      kPermissionRequestResolutionCameraHistogram,
      IOSPermissionRequestResolution::kDeniedInBackground, 1);

  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      web_state, OverlayModality::kWebContentArea);
  EXPECT_EQ(0U, queue->size());
}

// Tests that HandlePermissionsDecisionRequest immediately denies permission
// when the WebState is not visible, even if the domain has an explicit ALLOW
// rule.
TEST_F(WebStateDelegateBrowserAgentTest,
       HandlePermissionsDecisionRequestDeniedWhenNotVisible) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kDomainLevelSitePermissions);
  base::HistogramTester histogram_tester;

  web::FakeWebState* web_state = InsertFakeWebState(GURL(kURL1));
  web_state->WasHidden();

  scoped_refptr<HostContentSettingsMap> settings_map =
      ios::HostContentSettingsMapFactory::GetForProfile(profile_.get());
  settings_map->SetContentSettingDefaultScope(
      GURL(kURL1), GURL(kURL1), ContentSettingsType::MEDIASTREAM_CAMERA,
      CONTENT_SETTING_ALLOW);

  base::test::TestFuture<web::PermissionDecision> decision_future;
  delegate()->HandlePermissionsDecisionRequest(
      web_state, @[ @(web::PermissionCamera) ],
      url::Origin::Create(web_state->GetLastCommittedURL()),
      base::CallbackToBlock(decision_future.GetCallback()));
  EXPECT_EQ(web::PermissionDecisionDeny, decision_future.Get());
  histogram_tester.ExpectUniqueSample(
      kPermissionRequestResolutionCameraHistogram,
      IOSPermissionRequestResolution::kDeniedInBackground, 1);

  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      web_state, OverlayModality::kWebContentArea);
  EXPECT_EQ(0U, queue->size());
}

// Tests that HandlePermissionsDecisionRequest immediately denies permission
// for multiple permissions in a background tab and records the combined
// histogram.
TEST_F(WebStateDelegateBrowserAgentTest,
       HandlePermissionsDecisionRequestDeniedInBackgroundMultiplePermissions) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kDomainLevelSitePermissions);
  base::HistogramTester histogram_tester;

  web::FakeWebState* web_state = InsertFakeWebState(GURL(kURL1));
  web_state->WasHidden();

  base::test::TestFuture<web::PermissionDecision> decision_future;
  delegate()->HandlePermissionsDecisionRequest(
      web_state, @[ @(web::PermissionCamera), @(web::PermissionMicrophone) ],
      url::Origin::Create(web_state->GetLastCommittedURL()),
      base::CallbackToBlock(decision_future.GetCallback()));
  EXPECT_EQ(web::PermissionDecisionDeny, decision_future.Get());
  histogram_tester.ExpectUniqueSample(
      kPermissionRequestResolutionCameraAndMicrophoneHistogram,
      IOSPermissionRequestResolution::kDeniedInBackground, 1);

  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      web_state, OverlayModality::kWebContentArea);
  EXPECT_EQ(0U, queue->size());
}

// Tests that RequestGeolocationPermission returns
// PermissionDecisionShowDefaultPrompt without presenting a dialog when system
// location authorization is authorized.
TEST_F(WebStateDelegateBrowserAgentTest,
       RequestGeolocationPermissionAuthorizedShowsDefaultPrompt) {
  ScopedBlockSwizzler auth_status_swizzler(
      [GeolocationManager class], @selector(authorizationStatus), ^{
        return kCLAuthorizationStatusAuthorizedWhenInUse;
      });

  auto web_state = std::make_unique<web::FakeWebState>();
  OverlayRequestQueue::CreateForWebState(web_state.get());

  base::test::TestFuture<web::PermissionDecision> decision_future;
  delegate()->RequestGeolocationPermission(
      web_state.get(), GURL(kURL1),
      base::CallbackToBlock(decision_future.GetCallback()));
  EXPECT_EQ(web::PermissionDecisionShowDefaultPrompt, decision_future.Get());

  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      web_state.get(), OverlayModality::kWebContentArea);
  EXPECT_EQ(0U, queue->size());
}

// Tests that RequestGeolocationPermission returns
// PermissionDecisionShowDefaultPrompt without presenting a dialog when system
// location authorization is not determined.
TEST_F(WebStateDelegateBrowserAgentTest,
       RequestGeolocationPermissionNotDeterminedShowsDefaultPrompt) {
  ScopedBlockSwizzler auth_status_swizzler(
      [GeolocationManager class], @selector(authorizationStatus), ^{
        return kCLAuthorizationStatusNotDetermined;
      });

  auto web_state = std::make_unique<web::FakeWebState>();
  OverlayRequestQueue::CreateForWebState(web_state.get());

  base::test::TestFuture<web::PermissionDecision> decision_future;
  delegate()->RequestGeolocationPermission(
      web_state.get(), GURL(kURL1),
      base::CallbackToBlock(decision_future.GetCallback()));
  EXPECT_EQ(web::PermissionDecisionShowDefaultPrompt, decision_future.Get());

  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      web_state.get(), OverlayModality::kWebContentArea);
  EXPECT_EQ(0U, queue->size());
}

// Tests that RequestGeolocationPermission presents an infobar banner only once
// when system location authorization is denied and
// `kNewGeolocationPermissionDelegate` is enabled, and tapping Continue presents
// the settings dialog.
TEST_F(WebStateDelegateBrowserAgentTest,
       RequestGeolocationPermissionDeniedPresentsBannerOnce) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      web::features::kNewGeolocationPermissionDelegate);
  ScopedBlockSwizzler auth_status_swizzler(
      [GeolocationManager class], @selector(authorizationStatus), ^{
        return kCLAuthorizationStatusDenied;
      });

  auto web_state = std::make_unique<web::FakeWebState>();
  web_state->SetNavigationManager(
      std::make_unique<web::FakeNavigationManager>());
  InfoBarManagerImpl::CreateForWebState(web_state.get());
  OverlayRequestQueue::CreateForWebState(web_state.get());
  infobars::InfoBarManager* manager =
      InfoBarManagerImpl::FromWebState(web_state.get());
  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      web_state.get(), OverlayModality::kWebContentArea);

  // First request should present the banner.
  base::test::TestFuture<web::PermissionDecision> first_decision;
  delegate()->RequestGeolocationPermission(
      web_state.get(), GURL(kURL1),
      base::CallbackToBlock(first_decision.GetCallback()));
  EXPECT_EQ(1U, manager->infobars().size());
  ConfirmInfoBarDelegate* infobar_delegate =
      manager->infobars()[0]->delegate()->AsConfirmInfoBarDelegate();
  ASSERT_NE(nullptr, infobar_delegate);
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_IOS_GEOLOCATION_SYSTEM_PERMISSION_INFOBAR_BANNER_TITLE),
            infobar_delegate->GetTitleText());
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_IOS_GEOLOCATION_SYSTEM_PERMISSION_INFOBAR_BANNER_MESSAGE),
            infobar_delegate->GetMessageText());
  EXPECT_EQ(
      l10n_util::GetStringUTF16(IDS_CONTINUE),
      infobar_delegate->GetButtonLabel(ConfirmInfoBarDelegate::BUTTON_OK));
  EXPECT_FALSE(infobar_delegate->GetIcon().IsEmpty());

  // Tapping "Continue" should trigger the overlay dialog in kWebContentArea.
  EXPECT_EQ(0U, queue->size());
  infobar_delegate->Accept();
  EXPECT_EQ(1U, queue->size());
  queue->CancelAllRequests();
  EXPECT_EQ(0U, queue->size());
  EXPECT_EQ(web::PermissionDecisionDeny, first_decision.Get());

  // A subsequent request should immediately deny without presenting a banner.
  base::test::TestFuture<web::PermissionDecision> second_decision;
  delegate()->RequestGeolocationPermission(
      web_state.get(), GURL(kURL1),
      base::CallbackToBlock(second_decision.GetCallback()));
  EXPECT_EQ(web::PermissionDecisionDeny, second_decision.Get());
  EXPECT_EQ(1U, manager->infobars().size());
  EXPECT_EQ(0U, queue->size());

  // Even after 24 hours, the banner should not be presented again.
  task_environment_.FastForwardBy(base::Days(1));
  base::test::TestFuture<web::PermissionDecision> later_decision;
  delegate()->RequestGeolocationPermission(
      web_state.get(), GURL(kURL1),
      base::CallbackToBlock(later_decision.GetCallback()));
  EXPECT_EQ(web::PermissionDecisionDeny, later_decision.Get());
  EXPECT_EQ(1U, manager->infobars().size());
  EXPECT_EQ(0U, queue->size());
}

// Tests that dismissing the geolocation prompt infobar denies permission.
TEST_F(WebStateDelegateBrowserAgentTest,
       RequestGeolocationPermissionDismissBannerDeniesPermission) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      web::features::kNewGeolocationPermissionDelegate);
  ScopedBlockSwizzler auth_status_swizzler(
      [GeolocationManager class], @selector(authorizationStatus), ^{
        return kCLAuthorizationStatusDenied;
      });

  auto web_state = std::make_unique<web::FakeWebState>();
  web_state->SetNavigationManager(
      std::make_unique<web::FakeNavigationManager>());
  InfoBarManagerImpl::CreateForWebState(web_state.get());
  infobars::InfoBarManager* manager =
      InfoBarManagerImpl::FromWebState(web_state.get());

  base::test::TestFuture<web::PermissionDecision> decision;
  delegate()->RequestGeolocationPermission(
      web_state.get(), GURL(kURL1),
      base::CallbackToBlock(decision.GetCallback()));
  EXPECT_EQ(1U, manager->infobars().size());
  ConfirmInfoBarDelegate* infobar_delegate =
      manager->infobars()[0]->delegate()->AsConfirmInfoBarDelegate();
  ASSERT_NE(nullptr, infobar_delegate);
  infobar_delegate->InfoBarDismissed();
  EXPECT_EQ(web::PermissionDecisionDeny, decision.Get());
}

// Tests that RequestGeolocationPermission denies immediately without presenting
// a dialog when system location authorization is restricted.
TEST_F(WebStateDelegateBrowserAgentTest,
       RequestGeolocationPermissionRestrictedDeniesPermission) {
  ScopedBlockSwizzler auth_status_swizzler(
      [GeolocationManager class], @selector(authorizationStatus), ^{
        return kCLAuthorizationStatusRestricted;
      });

  auto web_state = std::make_unique<web::FakeWebState>();
  OverlayRequestQueue::CreateForWebState(web_state.get());

  base::test::TestFuture<web::PermissionDecision> decision_future;
  delegate()->RequestGeolocationPermission(
      web_state.get(), GURL(kURL1),
      base::CallbackToBlock(decision_future.GetCallback()));
  EXPECT_EQ(web::PermissionDecisionDeny, decision_future.Get());

  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      web_state.get(), OverlayModality::kWebContentArea);
  EXPECT_EQ(0U, queue->size());
}

// Tests that `RequestGeolocationPermission()` falls back to the default prompt
// without presenting an infobar or recording the last-shown pref when
// `kNewGeolocationPermissionDelegate` is disabled and system location is
// denied.
TEST_F(WebStateDelegateBrowserAgentTest,
       RequestGeolocationPermissionDeniedFlagDisabledShowsDefaultPrompt) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      web::features::kNewGeolocationPermissionDelegate);
  ScopedBlockSwizzler auth_status_swizzler(
      [GeolocationManager class], @selector(authorizationStatus), ^{
        return kCLAuthorizationStatusDenied;
      });

  auto web_state = std::make_unique<web::FakeWebState>();
  web_state->SetNavigationManager(
      std::make_unique<web::FakeNavigationManager>());
  InfoBarManagerImpl::CreateForWebState(web_state.get());
  OverlayRequestQueue::CreateForWebState(web_state.get());

  base::test::TestFuture<web::PermissionDecision> decision_future;
  delegate()->RequestGeolocationPermission(
      web_state.get(), GURL(kURL1),
      base::CallbackToBlock(decision_future.GetCallback()));
  EXPECT_EQ(web::PermissionDecisionShowDefaultPrompt, decision_future.Get());
  EXPECT_TRUE(
      InfoBarManagerImpl::FromWebState(web_state.get())->infobars().empty());
  EXPECT_EQ(0U, OverlayRequestQueue::FromWebState(
                    web_state.get(), OverlayModality::kWebContentArea)
                    ->size());
  EXPECT_TRUE(GetApplicationContext()
                  ->GetLocalState()
                  ->GetTime(prefs::kIosGeolocationSystemPromptLastShownTime)
                  .is_null());
}

// Tests that `CreateNewWebState()` delegates new-tab requests to
// `ActorTabHelper` while `kActorControlled`.
TEST_F(WebStateDelegateBrowserAgentTest,
       CreateNewWebStateDelegatesToActorTabHelper) {
  auto web_state = std::make_unique<web::FakeWebState>();
  auto navigation_manager = std::make_unique<web::FakeNavigationManager>();
  web::FakeNavigationManager* raw_navigation_manager = navigation_manager.get();
  web_state->SetNavigationManager(std::move(navigation_manager));
  ActorTabHelper::CreateForWebState(web_state.get());

  web::FakeWebState* raw_web_state = web_state.get();
  browser_->GetWebStateList()->InsertWebState(
      std::move(web_state),
      WebStateList::InsertionParams::Automatic().Activate());

  ActorTabHelper::FromWebState(raw_web_state)
      ->SetControlState(actor::ActorControlState::kActorControlled);

  EXPECT_EQ(nullptr, delegate()->CreateNewWebState(raw_web_state, GURL(kURL2),
                                                   GURL(kURL1),
                                                   /*initiated_by_user=*/true));
  ASSERT_TRUE(raw_navigation_manager->LoadURLWithParamsWasCalled());
  EXPECT_EQ(GURL(kURL2),
            raw_navigation_manager->GetLastLoadURLWithParams()->url);
}

// Tests that `HandlePermissionsDecisionRequest()` immediately denies permission
// without queuing an overlay request when the tab is currently being actuated
// by an actor task.
TEST_F(WebStateDelegateBrowserAgentTest,
       HandlePermissionsDecisionRequest_AutoRejectsWhileActuating) {
  base::HistogramTester histogram_tester;
  web::FakeWebState* web_state = InsertFakeWebState(GURL(kURL1));
  AttachActorTabHelper(web_state, actor::ActorControlState::kActorControlled);

  int overlay_request_count = 0;
  std::unique_ptr<OverlayRequestQueueCallbackInstaller> queue_installer =
      InstallCountingOverlayRequestInstaller(
          web_state, OverlayModality::kWebContentArea, &overlay_request_count);

  base::test::TestFuture<web::PermissionDecision> decision_future;
  delegate()->HandlePermissionsDecisionRequest(
      web_state, @[ @(web::PermissionCamera) ],
      url::Origin::Create(web_state->GetLastCommittedURL()),
      base::CallbackToBlock(decision_future.GetCallback()));
  EXPECT_EQ(web::PermissionDecisionDeny, decision_future.Get());
  EXPECT_EQ(0, overlay_request_count);
  histogram_tester.ExpectUniqueSample(
      kPermissionRequestResolutionCameraHistogram,
      IOSPermissionRequestResolution::kDeniedDuringActuation, 1);
  histogram_tester.ExpectUniqueSample(
      kActorDialogSuppressedHistogram,
      IOSDialogDuringActuation::kCameraPermission, 1);
}

// Tests that `HandlePermissionsDecisionRequest()` records the microphone bucket
// when auto-rejecting a microphone-only request while actuating.
TEST_F(WebStateDelegateBrowserAgentTest,
       HandlePermissionsDecisionRequest_AutoRejectsMicrophoneWhileActuating) {
  base::HistogramTester histogram_tester;
  web::FakeWebState* web_state = InsertFakeWebState(GURL(kURL1));
  AttachActorTabHelper(web_state, actor::ActorControlState::kActorControlled);

  base::test::TestFuture<web::PermissionDecision> decision_future;
  delegate()->HandlePermissionsDecisionRequest(
      web_state, @[ @(web::PermissionMicrophone) ],
      url::Origin::Create(web_state->GetLastCommittedURL()),
      base::CallbackToBlock(decision_future.GetCallback()));
  EXPECT_EQ(web::PermissionDecisionDeny, decision_future.Get());
  histogram_tester.ExpectUniqueSample(
      kPermissionRequestResolutionMicrophoneHistogram,
      IOSPermissionRequestResolution::kDeniedDuringActuation, 1);
  histogram_tester.ExpectUniqueSample(
      kActorDialogSuppressedHistogram,
      IOSDialogDuringActuation::kMicrophonePermission, 1);
}

// Tests that `HandlePermissionsDecisionRequest()` records the combined camera
// and microphone bucket when auto-rejecting both permissions while actuating.
TEST_F(WebStateDelegateBrowserAgentTest,
       HandlePermissionsDecisionRequest_AutoRejectsCameraAndMicWhileActuating) {
  base::HistogramTester histogram_tester;
  web::FakeWebState* web_state = InsertFakeWebState(GURL(kURL1));
  AttachActorTabHelper(web_state, actor::ActorControlState::kActorControlled);

  base::test::TestFuture<web::PermissionDecision> decision_future;
  delegate()->HandlePermissionsDecisionRequest(
      web_state, @[ @(web::PermissionCamera), @(web::PermissionMicrophone) ],
      url::Origin::Create(web_state->GetLastCommittedURL()),
      base::CallbackToBlock(decision_future.GetCallback()));
  EXPECT_EQ(web::PermissionDecisionDeny, decision_future.Get());
  histogram_tester.ExpectUniqueSample(
      kPermissionRequestResolutionCameraAndMicrophoneHistogram,
      IOSPermissionRequestResolution::kDeniedDuringActuation, 1);
  histogram_tester.ExpectUniqueSample(
      kActorDialogSuppressedHistogram,
      IOSDialogDuringActuation::kCameraAndMicrophonePermission, 1);
}

// Tests that `HandlePermissionsDecisionRequest()` does not auto-reject when the
// tab is not being actuated.
TEST_F(WebStateDelegateBrowserAgentTest,
       HandlePermissionsDecisionRequest_DoesNotAutoRejectWhenNotActuating) {
  base::HistogramTester histogram_tester;
  web::FakeWebState* web_state = InsertFakeWebState(GURL(kURL1));
  AttachActorTabHelper(web_state, actor::ActorControlState::kInactive);

  int overlay_request_count = 0;
  std::unique_ptr<OverlayRequestQueueCallbackInstaller> queue_installer =
      InstallCountingOverlayRequestInstaller(
          web_state, OverlayModality::kWebContentArea, &overlay_request_count);

  const url::Origin origin =
      url::Origin::Create(web_state->GetLastCommittedURL());
  delegate()->HandlePermissionsDecisionRequest(
      web_state, @[ @(web::PermissionCamera) ], origin,
      ^(web::PermissionDecision decision){
      });
  EXPECT_EQ(1, overlay_request_count);
  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      web_state, OverlayModality::kWebContentArea);
  EXPECT_EQ(1U, queue->size());
  histogram_tester.ExpectTotalCount(kActorDialogSuppressedHistogram, 0);
}

// Tests that `HandlePermissionsDecisionRequest()` does not auto-reject when the
// `kActorSuppressDialogs` feature is disabled.
TEST_F(WebStateDelegateBrowserAgentTest,
       HandlePermissionsDecisionRequest_DoesNotAutoRejectWhenFeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(kActorSuppressDialogs);

  base::HistogramTester histogram_tester;
  web::FakeWebState* web_state = InsertFakeWebState(GURL(kURL1));
  AttachActorTabHelper(web_state, actor::ActorControlState::kActorControlled);

  int overlay_request_count = 0;
  std::unique_ptr<OverlayRequestQueueCallbackInstaller> queue_installer =
      InstallCountingOverlayRequestInstaller(
          web_state, OverlayModality::kWebContentArea, &overlay_request_count);

  const url::Origin origin =
      url::Origin::Create(web_state->GetLastCommittedURL());
  delegate()->HandlePermissionsDecisionRequest(
      web_state, @[ @(web::PermissionCamera) ], origin,
      ^(web::PermissionDecision decision){
      });
  EXPECT_EQ(1, overlay_request_count);
  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      web_state, OverlayModality::kWebContentArea);
  EXPECT_EQ(1U, queue->size());
  histogram_tester.ExpectTotalCount(kActorDialogSuppressedHistogram, 0);
}

// Tests that `HandlePermissionsDecisionRequest()` does not auto-reject when the
// `kActorSuppressDialogsPermissionsParam` parameter is disabled.
TEST_F(WebStateDelegateBrowserAgentTest,
       HandlePermissionsDecisionRequest_DoesNotAutoRejectWhenParamDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kActorSuppressDialogs,
      {{kActorSuppressDialogsPermissionsParam, "false"}});

  base::HistogramTester histogram_tester;
  web::FakeWebState* web_state = InsertFakeWebState(GURL(kURL1));
  AttachActorTabHelper(web_state, actor::ActorControlState::kActorControlled);

  int overlay_request_count = 0;
  std::unique_ptr<OverlayRequestQueueCallbackInstaller> queue_installer =
      InstallCountingOverlayRequestInstaller(
          web_state, OverlayModality::kWebContentArea, &overlay_request_count);

  const url::Origin origin =
      url::Origin::Create(web_state->GetLastCommittedURL());
  delegate()->HandlePermissionsDecisionRequest(
      web_state, @[ @(web::PermissionCamera) ], origin,
      ^(web::PermissionDecision decision){
      });
  EXPECT_EQ(1, overlay_request_count);
  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      web_state, OverlayModality::kWebContentArea);
  EXPECT_EQ(1U, queue->size());
  histogram_tester.ExpectTotalCount(kActorDialogSuppressedHistogram, 0);
}

// Tests that `RequestGeolocationPermission()` immediately denies permission
// without presenting an infobar or queuing an overlay request when the tab is
// currently being actuated by an actor task and
// `kNewGeolocationPermissionDelegate` is enabled.
TEST_F(WebStateDelegateBrowserAgentTest,
       RequestGeolocationPermission_AutoRejectsWhileActuating) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      web::features::kNewGeolocationPermissionDelegate);
  ScopedBlockSwizzler swizzler([GeolocationManager class],
                               @selector(authorizationStatus), ^{
                                 return kCLAuthorizationStatusDenied;
                               });
  base::HistogramTester histogram_tester;
  web::FakeWebState* web_state = InsertFakeWebState(GURL(kURL1));
  InfobarOverlayRequestInserter::CreateForWebState(
      web_state, &DefaultInfobarOverlayRequestFactory);
  InfobarOverlayTabHelper::CreateForWebState(web_state);
  AttachActorTabHelper(web_state, actor::ActorControlState::kActorControlled);

  int web_content_overlay_count = 0;
  std::unique_ptr<OverlayRequestQueueCallbackInstaller>
      web_content_queue_installer = InstallCountingOverlayRequestInstaller(
          web_state, OverlayModality::kWebContentArea,
          &web_content_overlay_count);

  int infobar_banner_overlay_count = 0;
  std::unique_ptr<OverlayRequestQueueCallbackInstaller>
      infobar_banner_queue_installer = InstallCountingOverlayRequestInstaller(
          web_state, OverlayModality::kInfobarBanner,
          &infobar_banner_overlay_count);

  base::test::TestFuture<web::PermissionDecision> decision_future;
  delegate()->RequestGeolocationPermission(
      web_state, GURL(kURL1),
      base::CallbackToBlock(decision_future.GetCallback()));
  EXPECT_EQ(web::PermissionDecisionDeny, decision_future.Get());
  EXPECT_TRUE(InfoBarManagerImpl::FromWebState(web_state)->infobars().empty());
  EXPECT_EQ(0, web_content_overlay_count);
  EXPECT_EQ(0, infobar_banner_overlay_count);
  EXPECT_TRUE(GetApplicationContext()
                  ->GetLocalState()
                  ->GetTime(prefs::kIosGeolocationSystemPromptLastShownTime)
                  .is_null());
  histogram_tester.ExpectUniqueSample(
      kActorDialogSuppressedHistogram,
      IOSDialogDuringActuation::kGeolocationPermission, 1);
}

// Tests that `RequestGeolocationPermission()` still auto-rejects and records
// dialog suppression during actuation when `kNewGeolocationPermissionDelegate`
// is disabled and system location is authorized.
TEST_F(WebStateDelegateBrowserAgentTest,
       RequestGeolocationPermission_AutoRejectsWhileActuatingWhenFlagDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      web::features::kNewGeolocationPermissionDelegate);
  ScopedBlockSwizzler swizzler(
      [GeolocationManager class], @selector(authorizationStatus), ^{
        return kCLAuthorizationStatusAuthorizedWhenInUse;
      });
  base::HistogramTester histogram_tester;
  web::FakeWebState* web_state = InsertFakeWebState(GURL(kURL1));
  AttachActorTabHelper(web_state, actor::ActorControlState::kActorControlled);

  base::test::TestFuture<web::PermissionDecision> decision_future;
  delegate()->RequestGeolocationPermission(
      web_state, GURL(kURL1),
      base::CallbackToBlock(decision_future.GetCallback()));
  EXPECT_EQ(web::PermissionDecisionDeny, decision_future.Get());
  histogram_tester.ExpectUniqueSample(
      kActorDialogSuppressedHistogram,
      IOSDialogDuringActuation::kGeolocationPermission, 1);
}

// Tests that `RequestGeolocationPermission()` denies during actuation without
// presenting an infobar or recording dialog suppression when
// `kNewGeolocationPermissionDelegate` is disabled and system location is
// denied.
TEST_F(WebStateDelegateBrowserAgentTest,
       RequestGeolocationPermission_DeniedFlagDisabledAutoRejectsNoMetrics) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      web::features::kNewGeolocationPermissionDelegate);
  ScopedBlockSwizzler swizzler([GeolocationManager class],
                               @selector(authorizationStatus), ^{
                                 return kCLAuthorizationStatusDenied;
                               });
  base::HistogramTester histogram_tester;
  web::FakeWebState* web_state = InsertFakeWebState(GURL(kURL1));
  AttachActorTabHelper(web_state, actor::ActorControlState::kActorControlled);

  base::test::TestFuture<web::PermissionDecision> decision_future;
  delegate()->RequestGeolocationPermission(
      web_state, GURL(kURL1),
      base::CallbackToBlock(decision_future.GetCallback()));
  EXPECT_EQ(web::PermissionDecisionDeny, decision_future.Get());
  EXPECT_TRUE(InfoBarManagerImpl::FromWebState(web_state)->infobars().empty());
  EXPECT_TRUE(GetApplicationContext()
                  ->GetLocalState()
                  ->GetTime(prefs::kIosGeolocationSystemPromptLastShownTime)
                  .is_null());
  histogram_tester.ExpectTotalCount(kActorDialogSuppressedHistogram, 0);
}

// Tests that `RequestGeolocationPermission()` does not auto-reject when the
// tab is not being actuated.
TEST_F(WebStateDelegateBrowserAgentTest,
       RequestGeolocationPermission_DoesNotAutoRejectWhenNotActuating) {
  ScopedBlockSwizzler swizzler(
      [GeolocationManager class], @selector(authorizationStatus), ^{
        return kCLAuthorizationStatusAuthorizedWhenInUse;
      });
  base::HistogramTester histogram_tester;
  web::FakeWebState* web_state = InsertFakeWebState(GURL(kURL1));
  AttachActorTabHelper(web_state, actor::ActorControlState::kInactive);

  base::test::TestFuture<web::PermissionDecision> decision_future;
  delegate()->RequestGeolocationPermission(
      web_state, GURL(kURL1),
      base::CallbackToBlock(decision_future.GetCallback()));
  EXPECT_EQ(web::PermissionDecisionShowDefaultPrompt, decision_future.Get());
  histogram_tester.ExpectTotalCount(kActorDialogSuppressedHistogram, 0);
}

// Tests that `RequestGeolocationPermission()` does not auto-reject when the
// `kActorSuppressDialogs` feature is disabled.
TEST_F(WebStateDelegateBrowserAgentTest,
       RequestGeolocationPermission_DoesNotAutoRejectWhenFeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(kActorSuppressDialogs);

  ScopedBlockSwizzler swizzler(
      [GeolocationManager class], @selector(authorizationStatus), ^{
        return kCLAuthorizationStatusAuthorizedWhenInUse;
      });
  base::HistogramTester histogram_tester;
  web::FakeWebState* web_state = InsertFakeWebState(GURL(kURL1));
  AttachActorTabHelper(web_state, actor::ActorControlState::kActorControlled);

  base::test::TestFuture<web::PermissionDecision> decision_future;
  delegate()->RequestGeolocationPermission(
      web_state, GURL(kURL1),
      base::CallbackToBlock(decision_future.GetCallback()));
  EXPECT_EQ(web::PermissionDecisionShowDefaultPrompt, decision_future.Get());
  histogram_tester.ExpectTotalCount(kActorDialogSuppressedHistogram, 0);
}

// Tests that `RequestGeolocationPermission()` does not auto-reject when the
// `kActorSuppressDialogsPermissionsParam` parameter is disabled.
TEST_F(WebStateDelegateBrowserAgentTest,
       RequestGeolocationPermission_DoesNotAutoRejectWhenParamDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kActorSuppressDialogs,
      {{kActorSuppressDialogsPermissionsParam, "false"}});

  ScopedBlockSwizzler swizzler(
      [GeolocationManager class], @selector(authorizationStatus), ^{
        return kCLAuthorizationStatusAuthorizedWhenInUse;
      });
  base::HistogramTester histogram_tester;
  web::FakeWebState* web_state = InsertFakeWebState(GURL(kURL1));
  AttachActorTabHelper(web_state, actor::ActorControlState::kActorControlled);

  base::test::TestFuture<web::PermissionDecision> decision_future;
  delegate()->RequestGeolocationPermission(
      web_state, GURL(kURL1),
      base::CallbackToBlock(decision_future.GetCallback()));
  EXPECT_EQ(web::PermissionDecisionShowDefaultPrompt, decision_future.Get());
  histogram_tester.ExpectTotalCount(kActorDialogSuppressedHistogram, 0);
}

// Tests that when `kDomainLevelSitePermissions` has an explicit ALLOW rule,
// `HandlePermissionsDecisionRequest()` still denies during actuation without
// recording dialog suppression metrics.
TEST_F(WebStateDelegateBrowserAgentTest,
       HandlePermissionsDecisionRequest_DomainLevelAllowStillDeniesNoMetrics) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kDomainLevelSitePermissions);
  base::HistogramTester histogram_tester;

  web::FakeWebState* web_state = InsertFakeWebState(GURL(kURL1));
  AttachActorTabHelper(web_state, actor::ActorControlState::kActorControlled);

  scoped_refptr<HostContentSettingsMap> settings_map =
      ios::HostContentSettingsMapFactory::GetForProfile(profile_.get());
  settings_map->SetContentSettingDefaultScope(
      GURL(kURL1), GURL(kURL1), ContentSettingsType::MEDIASTREAM_CAMERA,
      CONTENT_SETTING_ALLOW);

  base::test::TestFuture<web::PermissionDecision> decision_future;
  delegate()->HandlePermissionsDecisionRequest(
      web_state, @[ @(web::PermissionCamera) ],
      url::Origin::Create(web_state->GetLastCommittedURL()),
      base::CallbackToBlock(decision_future.GetCallback()));
  EXPECT_EQ(web::PermissionDecisionDeny, decision_future.Get());
  histogram_tester.ExpectUniqueSample(
      kPermissionRequestResolutionCameraHistogram,
      IOSPermissionRequestResolution::kDeniedDuringActuation, 1);
  histogram_tester.ExpectTotalCount(kActorDialogSuppressedHistogram, 0);
}

// Tests that when `kDomainLevelSitePermissions` denies a backgrounded tab,
// `HandlePermissionsDecisionRequest()` does not record actor dialog metrics.
TEST_F(WebStateDelegateBrowserAgentTest,
       HandlePermissionsDecisionRequest_BackgroundedTabRecordsNoDialogMetrics) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kDomainLevelSitePermissions);
  base::HistogramTester histogram_tester;

  web::FakeWebState* web_state = InsertFakeWebState(GURL(kURL1));
  web_state->WasHidden();
  AttachActorTabHelper(web_state, actor::ActorControlState::kActorControlled);

  base::test::TestFuture<web::PermissionDecision> decision_future;
  delegate()->HandlePermissionsDecisionRequest(
      web_state, @[ @(web::PermissionCamera) ],
      url::Origin::Create(web_state->GetLastCommittedURL()),
      base::CallbackToBlock(decision_future.GetCallback()));
  EXPECT_EQ(web::PermissionDecisionDeny, decision_future.Get());
  histogram_tester.ExpectUniqueSample(
      kPermissionRequestResolutionCameraHistogram,
      IOSPermissionRequestResolution::kDeniedInBackground, 1);
  histogram_tester.ExpectTotalCount(kActorDialogSuppressedHistogram, 0);
}

// Tests that WebStateDelegateBrowserAgent does not overwrite or clear the
// delegate of a Reader Mode content WebState when dependencies are installed
// and uninstalled via TabsDependencyInstallerManager.
TEST_F(WebStateDelegateBrowserAgentTest,
       DoesNotOverwriteOrClearReaderModeWebStateDelegate) {
  auto browser = std::make_unique<TestBrowser>(profile_.get());
  TabsDependencyInstallerManager::CreateForBrowser(browser.get());
  WebStateDelegateBrowserAgent::CreateForBrowser(browser.get());
  TabsDependencyInstallerManager* manager =
      TabsDependencyInstallerManager::FromBrowser(browser.get());

  web::WebState::CreateParams create_params(profile_.get());
  std::unique_ptr<web::WebState> reader_mode_web_state =
      web::WebState::Create(create_params);
  ReaderModeContentTabHelper::CreateForWebState(reader_mode_web_state.get());

  web::FakeWebStateDelegate custom_delegate;
  reader_mode_web_state->SetDelegate(&custom_delegate);
  ASSERT_EQ(&custom_delegate, reader_mode_web_state->GetDelegate());

  manager->InstallDependencies(reader_mode_web_state.get());
  EXPECT_EQ(&custom_delegate, reader_mode_web_state->GetDelegate());

  manager->UninstallDependencies(reader_mode_web_state.get());
  EXPECT_EQ(&custom_delegate, reader_mode_web_state->GetDelegate());

  reader_mode_web_state->SetDelegate(nullptr);
}

// Tests that `OnNewWebViewCreated()` does not make a locked Incognito WebView
// first responder, while allowing unlocked Incognito and regular WebViews.
TEST_F(WebStateDelegateBrowserAgentTest,
       OnNewWebViewCreated_BlockedWhenIncognitoLocked) {
  SceneState* scene_state = [[SceneState alloc] init];
  TestBrowser otr_browser(profile_->GetOffTheRecordProfile(), scene_state);
  TabInsertionBrowserAgent::CreateForBrowser(&otr_browser);
  WebStateDelegateBrowserAgent::CreateForBrowser(&otr_browser);
  web::WebStateDelegate* otr_delegate =
      WebStateDelegateBrowserAgent::FromBrowser(&otr_browser);

  web::FakeWebState otr_web_state;
  otr_web_state.SetBrowserState(profile_->GetOffTheRecordProfile());
  id mock_locked_otr_proxy = OCMProtocolMock(@protocol(CRWWebViewProxy));
  otr_web_state.SetWebViewProxy(mock_locked_otr_proxy);

  OCMReject([mock_locked_otr_proxy becomeFirstResponder]);
  for (IncognitoLockState lock_state :
       {IncognitoLockState::kReauth, IncognitoLockState::kSoftLock}) {
    scene_state.incognitoState.lockState = lock_state;
    otr_delegate->OnNewWebViewCreated(&otr_web_state);
  }
  EXPECT_OCMOCK_VERIFY(mock_locked_otr_proxy);
  [mock_locked_otr_proxy stopMocking];

  // Use a separate mock when unlocking because `OCMReject` persists across
  // `EXPECT_OCMOCK_VERIFY`.
  id mock_unlocked_otr_proxy = OCMProtocolMock(@protocol(CRWWebViewProxy));
  otr_web_state.SetWebViewProxy(mock_unlocked_otr_proxy);
  scene_state.incognitoState.lockState = IncognitoLockState::kNone;
  OCMExpect([mock_unlocked_otr_proxy becomeFirstResponder]);
  otr_delegate->OnNewWebViewCreated(&otr_web_state);
  EXPECT_OCMOCK_VERIFY(mock_unlocked_otr_proxy);

  // Regular browser remains unaffected even when Incognito is locked in the
  // same scene.
  TestBrowser regular_browser(profile_.get(), scene_state);
  TabInsertionBrowserAgent::CreateForBrowser(&regular_browser);
  WebStateDelegateBrowserAgent::CreateForBrowser(&regular_browser);
  web::WebStateDelegate* regular_delegate =
      WebStateDelegateBrowserAgent::FromBrowser(&regular_browser);

  web::FakeWebState regular_web_state;
  regular_web_state.SetBrowserState(profile_.get());
  id mock_regular_proxy = OCMProtocolMock(@protocol(CRWWebViewProxy));
  regular_web_state.SetWebViewProxy(mock_regular_proxy);

  scene_state.incognitoState.lockState = IncognitoLockState::kReauth;
  OCMExpect([mock_regular_proxy becomeFirstResponder]);
  regular_delegate->OnNewWebViewCreated(&regular_web_state);
  EXPECT_OCMOCK_VERIFY(mock_regular_proxy);
}
