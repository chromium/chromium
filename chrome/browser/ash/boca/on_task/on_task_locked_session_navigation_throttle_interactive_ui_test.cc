// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <cstddef>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>

#include "ash/constants/ash_features.h"
#include "ash/public/cpp/system/toast_data.h"
#include "ash/webui/boca_ui/url_constants.h"
#include "ash/wm/window_state.h"
#include "base/base64.h"
#include "base/callback_list.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/escape.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "chrome/browser/ash/boca/boca_manager.h"
#include "chrome/browser/ash/boca/boca_manager_factory.h"
#include "chrome/browser/ash/boca/on_task/locked_session_window_tracker_factory.h"
#include "chrome/browser/ash/boca/on_task/on_task_locked_controller.h"
#include "chrome/browser/ash/boca/on_task/on_task_locked_session_navigation_throttle.h"
#include "chrome/browser/ash/boca/on_task/on_task_system_web_app_manager_impl.h"
#include "chrome/browser/ash/system_web_apps/system_web_app_manager.h"
#include "chrome/browser/platform_util.h"
#include "chrome/browser/preloading/scoped_prewarm_feature_list.h"
#include "chrome/browser/ui/ash/system_web_apps/system_web_app_ui_utils.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/chromeos/locked_state/locked_state_controller.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/unload_controller.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/interactive_test_utils.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chromeos/ash/components/boca/on_task/notification_constants.h"
#include "chromeos/ash/components/boca/on_task/on_task_notifications_manager.h"
#include "chromeos/ash/components/boca/on_task/util/mock_clock.h"
#include "chromeos/ash/components/boca/proto/bundle.pb.h"
#include "chromeos/ash/components/browser_delegate/browser_delegate.h"
#include "chromeos/ash/components/system_web_apps/system_web_app_type.h"
#include "components/sessions/core/session_id.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/webid/identity_credential_source.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/url_loader_interceptor.h"
#include "extensions/common/extension_urls.h"
#include "net/dns/mock_host_resolver.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/controllable_http_response.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "services/network/public/cpp/resource_request_body.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/base/base_window.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

using ::testing::NotNull;

namespace ash {
namespace {

constexpr char kTabUrl1Host[] = "www.example.com";
constexpr char kTabUrl1SubDomainHost[] = "example.child.com";
constexpr char kTabUrl1FrontSubDomainHost[] = "sub.example.com";
constexpr char kTabUrl2Host[] = "www.company.org";
constexpr char kTabUrlRedirectHost[] = "redirect-url.com";
constexpr char kTabGoogleHost[] = "www.google.com";
constexpr char kTabGoogleDocsHost[] = "docs.google.com";

constexpr char kFakeSamlAuthnRequestXml[] =
    "<samlp:AuthnRequest xmlns:samlp=\"urn:oasis:names:tc:SAML:2.0:protocol\" "
    "ID=\"_123456\" Version=\"2.0\" IssueInstant=\"2026-12-11T00:00:00Z\"/>";
constexpr char kFakeSamlResponseXml[] =
    "<samlp:Response xmlns:samlp=\"urn:oasis:names:tc:SAML:2.0:protocol\" "
    "ID=\"_654321\" Version=\"2.0\" IssueInstant=\"2026-12-11T00:00:00Z\"/>";

std::string MakeEncodedSamlQueryPayload() {
  return base::EscapeQueryParamValue(
      base::Base64Encode(kFakeSamlAuthnRequestXml), /*use_plus=*/false);
}

void SubmitPostFormAndWait(content::WebContents* web_contents,
                           const GURL& action_url,
                           std::string_view field_name,
                           std::string_view field_value) {
  content::TestNavigationObserver nav_observer(web_contents, 1);
  ASSERT_TRUE(content::ExecJs(web_contents,
                              content::JsReplace(
                                  R"(
            const form = document.createElement('form');
            form.method = 'POST';
            form.action = $1;
            const input = document.createElement('input');
            input.type = 'hidden';
            input.name = $2;
            input.value = $3;
            form.appendChild(input);
            document.body.appendChild(form);
            form.submit();
          )",
                                  action_url.spec(), field_name, field_value)));
  nav_observer.Wait();
}

// Runs `trigger_close` and waits for `browser` to finish closing, asserting
// that close was not cancelled (e.g. by a `beforeunload` warning).
void RunAndExpectCloseWithoutCancel(BrowserWindowInterface* browser,
                                    base::OnceClosure trigger_close) {
  ui_test_utils::BrowserDestroyedObserver closed_observer(browser);
  bool close_cancelled = false;
  {
    base::RunLoop run_loop;
    const base::CallbackListSubscription close_cancelled_subscription =
        browser->RegisterBrowserCloseCancelled(base::BindLambdaForTesting(
            [&close_cancelled, &run_loop](
                BrowserWindowInterface*,
                BrowserWindowInterface::ClosingStatus) {
              close_cancelled = true;
              run_loop.Quit();
            }));
    const base::CallbackListSubscription did_close_subscription =
        browser->RegisterBrowserDidClose(base::BindLambdaForTesting(
            [&run_loop](BrowserWindowInterface*) { run_loop.Quit(); }));

    std::move(trigger_close).Run();
    run_loop.Run();
  }
  ASSERT_FALSE(close_cancelled);
  closed_observer.Wait();
}

// Registers a `beforeunload` handler and grants user activation on
// `web_contents` so closing its browser triggers a close warning.
void InstallBeforeUnloadHandler(content::WebContents* web_contents) {
  ASSERT_THAT(web_contents, NotNull());
  ASSERT_TRUE(
      content::ExecJs(web_contents,
                      "window.addEventListener('beforeunload', (event) => {"
                      "  event.preventDefault();"
                      "  event.returnValue = '';"
                      "});"));
  content::PrepContentsForBeforeUnloadTest(web_contents);
  ASSERT_TRUE(web_contents->NeedToFireBeforeUnloadOrUnloadEvents());
}

// Fake delegate implementation for the `OnTaskNotificationsManager` to minimize
// dependency on Ash UI.
class FakeOnTaskNotificationsManagerDelegate
    : public boca::OnTaskNotificationsManager::Delegate {
 public:
  FakeOnTaskNotificationsManagerDelegate() = default;
  ~FakeOnTaskNotificationsManagerDelegate() override = default;

  void ShowToast(ash::ToastData toast_data) override {
    notifications_shown_.insert(toast_data.id);
  }

  bool WasNotificationShown(const std::string& id) {
    return notifications_shown_.contains(id);
  }

 private:
  std::set<std::string> notifications_shown_;
};

// Fake implementation of IdentityCredentialSource to simplify testing FedCM
// oauth flows.
class FakeIdentityCredentialSource
    : public content::webid::IdentityCredentialSource {
 public:
  FakeIdentityCredentialSource() = default;
  ~FakeIdentityCredentialSource() override = default;

  void GetIdentityCredentialSuggestions(
      const std::vector<GURL>& embedder_requested_idps,
      GetIdentityCredentialSuggestionsCallback callback) override {}

  bool HasPendingRequest() override { return true; }

  bool SelectAccount(const url::Origin& idp_origin,
                     const std::string& account_id) override {
    return true;
  }

  void SetEmbedderLoginRequest(
      const url::Origin& idp_origin,
      const std::string& account_id,
      base::OnceCallback<void(content::webid::FederatedLoginResult)> callback)
      override {}
};

class OnTaskLockedSessionNavigationThrottleInteractiveUITestBase
    : public InProcessBrowserTest,
      public testing::WithParamInterface<bool> {
 protected:
  OnTaskLockedSessionNavigationThrottleInteractiveUITestBase() {
    // Initialize the MockClock.
    boca::MockClock::Get();

    // Enable Boca and consumer experience for testing purposes. This is used
    // to set up the Boca SWA for OnTask.
    scoped_feature_list_.InitWithFeatureStates(
        {{features::kBoca, true},
         {features::kBocaConsumer, true},
         {features::kOnDeviceSpeechRecognition, true},
         {::features::kUseUnifiedLockedStateController, GetParam()}});
  }

  bool IsLockedForOnTask(BrowserWindowInterface* browser) {
    if (::features::IsUseUnifiedLockedStateControllerEnabled()) {
      return chromeos::LockedStateController::From(browser)
          ->IsLockedForOnTask();
    }
    return boca::OnTaskLockedController::From(browser)->is_locked_for_on_task();
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    SystemWebAppManager::Get(profile())->InstallSystemAppsForTesting();
    system_web_app_manager_ =
        std::make_unique<boca::OnTaskSystemWebAppManagerImpl>(profile());

    // Set up notifications manager with the fake delegate for testing purposes.
    auto fake_notifications_delegate =
        std::make_unique<FakeOnTaskNotificationsManagerDelegate>();
    fake_notifications_delegate_ptr_ = fake_notifications_delegate.get();
    LockedSessionWindowTrackerFactory::GetForBrowserContext(profile())
        ->SetNotificationManagerForTesting(
            boca::OnTaskNotificationsManager::CreateForTest(
                std::move(fake_notifications_delegate)));
  }

  void TearDownOnMainThread() override {
    system_web_app_manager_.reset();
    fake_notifications_delegate_ptr_ = nullptr;
    InProcessBrowserTest::TearDownOnMainThread();
  }

  // Creates a new background tab with the specified url and navigation
  // restrictions, and waits until the specified url has been loaded.
  // Returns the newly created tab id.
  SessionID CreateBackgroundTabAndWait(
      SessionID window_id,
      const GURL& url,
      ::boca::LockedNavigationOptions::NavigationType restriction_level) {
    content::TestNavigationObserver navigation_observer(url);
    navigation_observer.StartWatchingNewWebContents();
    const SessionID tab_id =
        system_web_app_manager()->CreateBackgroundTabWithUrl(window_id, url,
                                                             restriction_level);
    navigation_observer.Wait();
    return tab_id;
  }

  void SpawnChildTabWithURL(
      const BrowserWindowInterface* browser,
      const GURL& url,
      std::optional<std::string> window_features = std::nullopt,
      bool ignore_uncommitted_navigations = true) {
    content::WebContents* const active_web_contents =
        browser->GetTabStripModel()->GetActiveWebContents();
    content::TestNavigationObserver navigation_observer(
        active_web_contents, 1, content::MessageLoopRunner::QuitMode::IMMEDIATE,
        ignore_uncommitted_navigations);
    navigation_observer.StartWatchingNewWebContents();
    std::string js_code;
    if (window_features.has_value()) {
      js_code = content::JsReplace("window.open($1, '_blank', $2);", url,
                                   window_features.value());
    } else {
      js_code = content::JsReplace("window.open($1, '_blank');", url);
    }
    ASSERT_TRUE(content::ExecJs(active_web_contents, js_code));
    navigation_observer.WaitForNavigationFinished();
  }

  BrowserWindowInterface* FindBocaSystemWebAppBrowser() {
    ash::BrowserDelegate* delegate = FindSystemWebAppBrowser(
        profile(), SystemWebAppType::BOCA, ash::BrowserType::kApp);
    return delegate ? &delegate->GetBrowser() : nullptr;
  }

  void VerifyUrlBlockedToastShown(bool toast_was_shown) {
    boca::MockClock::Get().Advance(boca::kOnTaskNotificationCountdownInterval);
    content::RunAllTasksUntilIdle();
    EXPECT_EQ(fake_notifications_delegate_ptr_->WasNotificationShown(
                  boca::kOnTaskUrlBlockedToastId),
              toast_was_shown);
  }

  void WaitForUrlBlocklistUpdate() {
    // We rely on web content updates reported by the tab strip model to update
    // the OnTask URL blocklist. We advance the timer and wait for these updates
    // here.
    boca::MockClock::Get().Advance(base::Seconds(1));
    content::RunAllTasksUntilIdle();
  }

  Profile* profile() { return browser()->GetProfile(); }

  boca::OnTaskSystemWebAppManagerImpl* system_web_app_manager() const {
    return system_web_app_manager_.get();
  }

 private:
  // TODO(https://crbug.com/423465927): Explore a better approach to make the
  // existing tests run with the prewarm feature enabled.
  test::ScopedPrewarmFeatureList scoped_prewarm_feature_list_{
      test::ScopedPrewarmFeatureList::PrewarmState::kDisabled};

  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<boca::OnTaskSystemWebAppManagerImpl> system_web_app_manager_;
  raw_ptr<FakeOnTaskNotificationsManagerDelegate>
      fake_notifications_delegate_ptr_;
};

class OnTaskLockedSessionNavigationThrottleInteractiveUITest
    : public OnTaskLockedSessionNavigationThrottleInteractiveUITestBase {
 protected:
  void SetUpOnMainThread() override {
    OnTaskLockedSessionNavigationThrottleInteractiveUITestBase::
        SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    embedded_test_server()->AddDefaultHandlers(GetChromeTestDataDir());
    ASSERT_TRUE(embedded_test_server()->Start());
  }
};

IN_PROC_BROWSER_TEST_P(OnTaskLockedSessionNavigationThrottleInteractiveUITest,
                       AllowFormSubmission) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window. This is needed to activate
  // the navigation throttle.
  const SessionID window_id = boca_app_browser->GetSessionID();
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});

  // Open and submit form. Verify the form was submitted by looking at the
  // visible URL (in case the navigation has not been committed yet).
  const GURL form_url(embedded_test_server()->GetURL("/form.html"));
  CreateBackgroundTabAndWait(window_id, form_url,
                             ::boca::LockedNavigationOptions::OPEN_NAVIGATION);
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      boca_app_browser,
      GURL("javascript:document.getElementById('form').submit()")));
  EXPECT_NE(tab_strip_model->GetActiveWebContents()->GetVisibleURL(), form_url);
}

IN_PROC_BROWSER_TEST_P(OnTaskLockedSessionNavigationThrottleInteractiveUITest,
                       BlockCWSAccess) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window. This is needed to activate
  // the navigation throttle.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});

  // Spawn tab for testing purposes.
  const GURL tab_url = embedded_test_server()->GetURL(kTabUrl1Host, "/");
  CreateBackgroundTabAndWait(window_id, tab_url,
                             ::boca::LockedNavigationOptions::OPEN_NAVIGATION);
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 2);

  // Attempt to navigate to CWS and verify it is blocked.
  tab_strip_model->ActivateTabAt(1);
  ASSERT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            tab_url);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      boca_app_browser, extension_urls::GetWebstoreLaunchURL()));
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            tab_url);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      boca_app_browser, extension_urls::GetNewWebstoreLaunchURL()));
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            tab_url);
}

IN_PROC_BROWSER_TEST_P(OnTaskLockedSessionNavigationThrottleInteractiveUITest,
                       NoNavigationThrottleRegisteredWithoutTracker) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  const SessionID window_id = boca_app_browser->GetSessionID();
  CreateBackgroundTabAndWait(
      window_id, embedded_test_server()->GetURL(kTabUrl1Host, "/"),
      ::boca::LockedNavigationOptions::DOMAIN_NAVIGATION);
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 2);

  // Verify nav throttle is not created even for navigations that are outside
  // the specified restriction.
  tab_strip_model->ActivateTabAt(1);
  content::RunAllTasksUntilIdle();
  const GURL different_domain_url =
      embedded_test_server()->GetURL(kTabUrl2Host, "/");
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(boca_app_browser, different_domain_url));
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            different_domain_url);
}

IN_PROC_BROWSER_TEST_P(OnTaskLockedSessionNavigationThrottleInteractiveUITest,
                       BlockUrlsForBlockNavRestriction) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});

  // Spawn tab for testing purposes.
  CreateBackgroundTabAndWait(window_id,
                             embedded_test_server()->GetURL(kTabUrl1Host, "/"),
                             ::boca::LockedNavigationOptions::BLOCK_NAVIGATION);
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);
  WaitForUrlBlocklistUpdate();

  // Navigate to other URLs and verify they are blocked.
  const GURL url_1_front_subdomain =
      embedded_test_server()->GetURL(kTabUrl1FrontSubDomainHost, "/");
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(boca_app_browser, url_1_front_subdomain));
  EXPECT_NE(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            url_1_front_subdomain);

  const GURL url_1_with_path =
      embedded_test_server()->GetURL(kTabUrl1Host, "/some-path");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(boca_app_browser, url_1_with_path));
  EXPECT_NE(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            url_1_with_path);

  const GURL url_1_subdomain =
      embedded_test_server()->GetURL(kTabUrl1SubDomainHost, "/some-path");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(boca_app_browser, url_1_subdomain));
  EXPECT_NE(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            url_1_subdomain);

  const GURL different_domain_url =
      embedded_test_server()->GetURL(kTabUrl2Host, "/");
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(boca_app_browser, different_domain_url));
  EXPECT_NE(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            different_domain_url);
  VerifyUrlBlockedToastShown(/*toast_was_shown=*/true);
}

IN_PROC_BROWSER_TEST_P(OnTaskLockedSessionNavigationThrottleInteractiveUITest,
                       AllowNavigationsToBocaHomepage) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});

  // Spawn tab for testing purposes.
  CreateBackgroundTabAndWait(window_id,
                             embedded_test_server()->GetURL(kTabUrl1Host, "/"),
                             ::boca::LockedNavigationOptions::BLOCK_NAVIGATION);
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);
  WaitForUrlBlocklistUpdate();

  // Navigate to Boca homepage and verify it goes through.
  const GURL boca_app_url(boca::kChromeBocaAppUntrustedURL);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(boca_app_browser, boca_app_url));
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            boca_app_url);
  VerifyUrlBlockedToastShown(/*toast_was_shown=*/false);
}

IN_PROC_BROWSER_TEST_P(OnTaskLockedSessionNavigationThrottleInteractiveUITest,
                       AllowUrlsForOpenNavRestriction) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});

  // Spawn tab for testing purposes.
  CreateBackgroundTabAndWait(window_id,
                             embedded_test_server()->GetURL(kTabUrl1Host, "/"),
                             ::boca::LockedNavigationOptions::OPEN_NAVIGATION);
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);
  WaitForUrlBlocklistUpdate();

  // Navigate to other URLs and verify they are not blocked.
  const GURL url_1_front_subdomain =
      embedded_test_server()->GetURL(kTabUrl1FrontSubDomainHost, "/");
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(boca_app_browser, url_1_front_subdomain));
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            url_1_front_subdomain);

  const GURL url_1_with_path =
      embedded_test_server()->GetURL(kTabUrl1Host, "/some-path");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(boca_app_browser, url_1_with_path));
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            url_1_with_path);

  const GURL url_1_subdomain =
      embedded_test_server()->GetURL(kTabUrl1SubDomainHost, "/some-path");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(boca_app_browser, url_1_subdomain));
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            url_1_subdomain);

  const GURL different_domain_url =
      embedded_test_server()->GetURL(kTabUrl2Host, "/");
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(boca_app_browser, different_domain_url));
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            different_domain_url);
  VerifyUrlBlockedToastShown(/*toast_was_shown=*/false);
}

IN_PROC_BROWSER_TEST_P(OnTaskLockedSessionNavigationThrottleInteractiveUITest,
                       AllowAndBlockUrlsForSameDomainNavRestriction) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});

  // Spawn tab for testing purposes.
  CreateBackgroundTabAndWait(
      window_id, embedded_test_server()->GetURL(kTabUrl1Host, "/"),
      ::boca::LockedNavigationOptions::DOMAIN_NAVIGATION);
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);
  WaitForUrlBlocklistUpdate();

  // Navigate to URLs that should be allowed to go through.
  const GURL url_1_with_path =
      embedded_test_server()->GetURL(kTabUrl1Host, "/some-path");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(boca_app_browser, url_1_with_path));
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            url_1_with_path);
  WaitForUrlBlocklistUpdate();

  const GURL url_1_front_subdomain =
      embedded_test_server()->GetURL(kTabUrl1FrontSubDomainHost, "/");
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(boca_app_browser, url_1_front_subdomain));
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            url_1_front_subdomain);
  WaitForUrlBlocklistUpdate();
  VerifyUrlBlockedToastShown(/*toast_was_shown=*/false);

  // Navigate to URLs that should be blocked.
  const GURL url_1_subdomain =
      embedded_test_server()->GetURL(kTabUrl1SubDomainHost, "/some-path");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(boca_app_browser, url_1_subdomain));
  EXPECT_NE(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            url_1_subdomain);
  WaitForUrlBlocklistUpdate();

  const GURL different_domain_url =
      embedded_test_server()->GetURL(kTabUrl2Host, "/");
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(boca_app_browser, different_domain_url));
  EXPECT_NE(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            different_domain_url);
  VerifyUrlBlockedToastShown(/*toast_was_shown=*/true);
}

IN_PROC_BROWSER_TEST_P(OnTaskLockedSessionNavigationThrottleInteractiveUITest,
                       AllowAndBlockUrlsForOneLevelDeepNavRestriction) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});

  // Spawn tab for testing purposes.
  CreateBackgroundTabAndWait(
      window_id, embedded_test_server()->GetURL(kTabUrl1Host, "/"),
      ::boca::LockedNavigationOptions::LIMITED_NAVIGATION);
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);
  WaitForUrlBlocklistUpdate();

  // Navigate one level deep and verify it goes through.
  const GURL different_domain_url =
      embedded_test_server()->GetURL(kTabUrl2Host, "/");
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(boca_app_browser, different_domain_url));
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            different_domain_url);
  WaitForUrlBlocklistUpdate();
  VerifyUrlBlockedToastShown(/*toast_was_shown=*/false);

  // Attempt to navigate one more level and verify it does not go through.
  const GURL different_domain_url_with_path =
      embedded_test_server()->GetURL(kTabUrl2Host, "/some-page");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(boca_app_browser,
                                           different_domain_url_with_path));
  EXPECT_NE(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            different_domain_url_with_path);
  VerifyUrlBlockedToastShown(/*toast_was_shown=*/true);
}

IN_PROC_BROWSER_TEST_P(OnTaskLockedSessionNavigationThrottleInteractiveUITest,
                       AllowAndBlockUrlsForOneLevelDeepNavRestrictionOnNewTab) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});

  // Spawn tab for testing purposes.
  const GURL tab_url = embedded_test_server()->GetURL(kTabUrl1Host, "/");
  CreateBackgroundTabAndWait(
      window_id, tab_url, ::boca::LockedNavigationOptions::LIMITED_NAVIGATION);
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);
  WaitForUrlBlocklistUpdate();

  // Spawn a child tab to simulate opening a new link.
  const GURL different_domain_url =
      embedded_test_server()->GetURL(kTabUrl2Host, "/");
  SpawnChildTabWithURL(boca_app_browser, different_domain_url);
  ASSERT_EQ(tab_strip_model->count(), 3);
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            different_domain_url);
  WaitForUrlBlocklistUpdate();

  // Any further navigation attempts to other URLs should fail on this child tab
  // because we have already met the 1LD requirement.
  const GURL different_domain_url_with_path =
      embedded_test_server()->GetURL(kTabUrl2Host, "/some-page");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(boca_app_browser,
                                           different_domain_url_with_path));
  EXPECT_NE(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            different_domain_url_with_path);
  VerifyUrlBlockedToastShown(/*toast_was_shown=*/true);
  WaitForUrlBlocklistUpdate();

  // Switch to the parent tab and verify we can still navigate one level deep.
  tab_strip_model->ActivateTabAt(1);
  WaitForUrlBlocklistUpdate();
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(boca_app_browser, different_domain_url));
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            different_domain_url);
}

IN_PROC_BROWSER_TEST_P(OnTaskLockedSessionNavigationThrottleInteractiveUITest,
                       BackgroundTabNavigationEnforcesCorrectNavRestriction) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});

  // Spawn foreground tab (Tab 1) with OPEN_NAVIGATION.
  const GURL tab_url_1 = embedded_test_server()->GetURL(kTabUrl1Host, "/");
  CreateBackgroundTabAndWait(window_id, tab_url_1,
                             ::boca::LockedNavigationOptions::OPEN_NAVIGATION);

  // Spawn background tab (Tab 2) with BLOCK_NAVIGATION.
  const GURL tab_url_2 = embedded_test_server()->GetURL(kTabUrl2Host, "/");
  CreateBackgroundTabAndWait(window_id, tab_url_2,
                             ::boca::LockedNavigationOptions::BLOCK_NAVIGATION);
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 3);

  // Activate Tab 1 (so Tab 2 is in the background).
  tab_strip_model->ActivateTabAt(1);
  WaitForUrlBlocklistUpdate();

  // Attempt to navigate Tab 2 (background) to a different URL.
  content::WebContents* const background_contents =
      tab_strip_model->GetWebContentsAt(2);
  const GURL different_domain_url =
      embedded_test_server()->GetURL(kTabUrl1Host, "/some-page");
  EXPECT_FALSE(
      content::NavigateToURL(background_contents, different_domain_url));

  // Verify the navigation was blocked on the background tab.
  EXPECT_EQ(background_contents->GetLastCommittedURL(), tab_url_2);
  VerifyUrlBlockedToastShown(/*toast_was_shown=*/true);
}

IN_PROC_BROWSER_TEST_P(OnTaskLockedSessionNavigationThrottleInteractiveUITest,
                       BackgroundTabNavigationEnforcesUnknownNavRestriction) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});

  // Spawn foreground tab (Tab 1) with OPEN_NAVIGATION.
  const GURL tab_url_1 = embedded_test_server()->GetURL(kTabUrl1Host, "/");
  CreateBackgroundTabAndWait(window_id, tab_url_1,
                             ::boca::LockedNavigationOptions::OPEN_NAVIGATION);

  // Spawn background tab (Tab 2) with NAVIGATION_TYPE_UNKNOWN.
  const GURL tab_url_2 = embedded_test_server()->GetURL(kTabUrl2Host, "/");
  CreateBackgroundTabAndWait(
      window_id, tab_url_2,
      ::boca::LockedNavigationOptions::NAVIGATION_TYPE_UNKNOWN);
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 3);

  // Activate Tab 1 (so Tab 2 is in the background).
  tab_strip_model->ActivateTabAt(1);
  WaitForUrlBlocklistUpdate();

  // Attempt to navigate Tab 2 (background) to a different URL.
  content::WebContents* const background_contents =
      tab_strip_model->GetWebContentsAt(2);
  const GURL different_domain_url =
      embedded_test_server()->GetURL(kTabUrl1Host, "/some-page");
  EXPECT_FALSE(
      content::NavigateToURL(background_contents, different_domain_url));

  // Verify the navigation was blocked on the background tab.
  EXPECT_EQ(background_contents->GetLastCommittedURL(), tab_url_2);
  VerifyUrlBlockedToastShown(/*toast_was_shown=*/true);
}

IN_PROC_BROWSER_TEST_P(OnTaskLockedSessionNavigationThrottleInteractiveUITest,
                       BlockNewChildTabWhenParentOneLevelDeepQuotaIsConsumed) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});

  // Spawn parent tab with LIMITED_NAVIGATION.
  const GURL parent_url = embedded_test_server()->GetURL(kTabUrl1Host, "/");
  CreateBackgroundTabAndWait(
      window_id, parent_url,
      ::boca::LockedNavigationOptions::LIMITED_NAVIGATION);
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);
  WaitForUrlBlocklistUpdate();

  // Navigate the parent tab to a different URL to consume its 1LD quota.
  const GURL different_domain_url =
      embedded_test_server()->GetURL(kTabUrl2Host, "/");
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(boca_app_browser, different_domain_url));
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            different_domain_url);
  WaitForUrlBlocklistUpdate();

  // Now try to spawn a child tab from the parent tab. The new tab navigation
  // should be blocked since the parent's budget is consumed.
  const GURL different_domain_url_with_path =
      embedded_test_server()->GetURL(kTabUrl2Host, "/some-page");
  SpawnChildTabWithURL(boca_app_browser, different_domain_url_with_path,
                       /*window_features=*/std::nullopt,
                       /*ignore_uncommitted_navigations=*/false);
  content::RunAllTasksUntilIdle();

  // Since the navigation was blocked, the new tab should have been
  // closed/removed by the window tracker.
  EXPECT_EQ(tab_strip_model->count(), 2);
  VerifyUrlBlockedToastShown(/*toast_was_shown=*/true);
}

IN_PROC_BROWSER_TEST_P(
    OnTaskLockedSessionNavigationThrottleInteractiveUITest,
    BlockNewNoopenerChildTabWhenParentOneLevelDeepQuotaIsConsumed) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});

  // Spawn parent tab with LIMITED_NAVIGATION.
  const GURL parent_url = embedded_test_server()->GetURL(kTabUrl1Host, "/");
  CreateBackgroundTabAndWait(
      window_id, parent_url,
      ::boca::LockedNavigationOptions::LIMITED_NAVIGATION);
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);
  WaitForUrlBlocklistUpdate();

  // Navigate the parent tab to a different URL to consume its 1LD quota.
  const GURL different_domain_url =
      embedded_test_server()->GetURL(kTabUrl2Host, "/");
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(boca_app_browser, different_domain_url));
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            different_domain_url);
  WaitForUrlBlocklistUpdate();

  // Now try to spawn a child tab from the parent tab using noopener. The new
  // tab navigation should be blocked since the parent's budget is consumed.
  const GURL different_domain_url_with_path =
      embedded_test_server()->GetURL(kTabUrl2Host, "/some-page");
  SpawnChildTabWithURL(boca_app_browser, different_domain_url_with_path,
                       /*window_features=*/"noopener",
                       /*ignore_uncommitted_navigations=*/false);
  content::RunAllTasksUntilIdle();

  // Since the navigation was blocked, the new tab should have been
  // closed/removed by the window tracker.
  EXPECT_EQ(tab_strip_model->count(), 2);
  VerifyUrlBlockedToastShown(/*toast_was_shown=*/true);
}

IN_PROC_BROWSER_TEST_P(
    OnTaskLockedSessionNavigationThrottleInteractiveUITest,
    AllowAndBlockUrlsForSameDomainAndOneLevelDeepNavRestriction) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});

  // Spawn tab for testing purposes.
  const GURL url_1 = embedded_test_server()->GetURL(kTabUrl1Host, "/");
  CreateBackgroundTabAndWait(
      window_id, url_1,
      ::boca::LockedNavigationOptions::
          SAME_DOMAIN_OPEN_OTHER_DOMAIN_LIMITED_NAVIGATION);
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);
  WaitForUrlBlocklistUpdate();

  auto* const on_task_blocklist =
      LockedSessionWindowTrackerFactory::GetForBrowserContext(profile())
          ->on_task_blocklist();
  ASSERT_TRUE(on_task_blocklist->CanPerformOneLevelNavigation(
      tab_strip_model->GetActiveWebContents()));

  // Navigate to a subdomain and verify it goes through.
  const GURL url_1_front_subdomain =
      embedded_test_server()->GetURL(kTabUrl1FrontSubDomainHost, "/");
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(boca_app_browser, url_1_front_subdomain));
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            url_1_front_subdomain);
  ASSERT_TRUE(on_task_blocklist->CanPerformOneLevelNavigation(
      tab_strip_model->GetActiveWebContents()));
  WaitForUrlBlocklistUpdate();

  // Any attempt to navigate to a different domain should also go through (one
  // level deep).
  const GURL different_domain_url =
      embedded_test_server()->GetURL(kTabUrl2Host, "/");
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(boca_app_browser, different_domain_url));
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            different_domain_url);
  ASSERT_FALSE(on_task_blocklist->CanPerformOneLevelNavigation(
      tab_strip_model->GetActiveWebContents()));
  WaitForUrlBlocklistUpdate();

  // Subsequent navigation attempts to a different domain should be blocked.
  const GURL different_domain_url_with_path =
      embedded_test_server()->GetURL(kTabUrl2Host, "/some-path");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(boca_app_browser,
                                           different_domain_url_with_path));
  EXPECT_NE(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            different_domain_url_with_path);
  VerifyUrlBlockedToastShown(/*toast_was_shown=*/true);
}

IN_PROC_BROWSER_TEST_P(
    OnTaskLockedSessionNavigationThrottleInteractiveUITest,
    AllowAndBlockUrlsForSameDomainAndOneLevelDeepNavRestrictionOnNewPage) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});

  // Spawn tab for testing purposes.
  const GURL tab_url = embedded_test_server()->GetURL(kTabUrl1Host, "/");
  CreateBackgroundTabAndWait(
      window_id, tab_url,
      ::boca::LockedNavigationOptions::
          SAME_DOMAIN_OPEN_OTHER_DOMAIN_LIMITED_NAVIGATION);
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);
  WaitForUrlBlocklistUpdate();

  // Spawn a child tab to simulate opening a new link but with the same URL as
  // the parent tab.
  SpawnChildTabWithURL(boca_app_browser, tab_url);
  ASSERT_EQ(tab_strip_model->count(), 3);
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            tab_url);
  WaitForUrlBlocklistUpdate();

  // Attempt to navigate to a subdomain and verify it goes through.
  const GURL url_1_front_subdomain =
      embedded_test_server()->GetURL(kTabUrl1Host, "/some-page");
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(boca_app_browser, url_1_front_subdomain));
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            url_1_front_subdomain);
  WaitForUrlBlocklistUpdate();

  // Attempt to navigate one level deep to a different domain and verify it goes
  // through.
  const GURL different_domain_url =
      embedded_test_server()->GetURL(kTabUrl2Host, "/");
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(boca_app_browser, different_domain_url));
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            different_domain_url);
  WaitForUrlBlocklistUpdate();

  // Any further navigation attempts to other URLs should fail on this tab.
  const GURL different_domain_url_with_path =
      embedded_test_server()->GetURL(kTabUrl2Host, "/some-page");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(boca_app_browser,
                                           different_domain_url_with_path));
  EXPECT_NE(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            different_domain_url_with_path);
  VerifyUrlBlockedToastShown(/*toast_was_shown=*/true);

  // Switch back to the parent tab and navigate 1LD by spawning a new child tab.
  tab_strip_model->ActivateTabAt(1);
  WaitForUrlBlocklistUpdate();

  SpawnChildTabWithURL(boca_app_browser, different_domain_url);
  ASSERT_EQ(tab_strip_model->count(), 4);
  ASSERT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            different_domain_url);
  WaitForUrlBlocklistUpdate();

  // Any further navigation on this tab should be blocked.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(boca_app_browser,
                                           different_domain_url_with_path));
  EXPECT_NE(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            different_domain_url_with_path);
}

IN_PROC_BROWSER_TEST_P(OnTaskLockedSessionNavigationThrottleInteractiveUITest,
                       ClosePopupIfNotOauth) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});
  system_web_app_manager()->SetPinStateForSystemWebAppWindow(/*pinned=*/true,
                                                             window_id);
  ASSERT_TRUE(platform_util::IsBrowserLockedFullscreen(boca_app_browser));

  // Spawn popup and verify it gets closed on nav completion.
  auto* const window_tracker =
      LockedSessionWindowTrackerFactory::GetInstance()->GetForBrowserContext(
          profile());
  ASSERT_TRUE(window_tracker->CanOpenNewPopup());
  const size_t original_browser_count =
      GlobalBrowserCollection::GetInstance()->GetSize();
  BrowserWindowInterface* const popup_browser = CreateBrowserWindow(
      BrowserWindowCreateParams(BrowserWindowInterface::TYPE_APP_POPUP,
                                profile(), /*from_user_gesture=*/true));
  content::RunAllTasksUntilIdle();
  ASSERT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(),
            original_browser_count + 1);
  EXPECT_FALSE(window_tracker->CanOpenNewPopup());

  ui_test_utils::BrowserDestroyedObserver popup_closed_observer(popup_browser);
  NavigateParams navigate_params(
      popup_browser, embedded_test_server()->GetURL(kTabUrl1Host, "/"),
      ui::PAGE_TRANSITION_LINK);
  navigate_params.disposition =
      ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  ui_test_utils::NavigateToURL(&navigate_params);
  popup_closed_observer.Wait();
  EXPECT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(),
            original_browser_count);
}

IN_PROC_BROWSER_TEST_P(OnTaskLockedSessionNavigationThrottleInteractiveUITest,
                       ClosePopupWithBeforeUnloadHandlerIfNotOauth) {
  // Set up a local test server with a controllable subresource so we can
  // register a `beforeunload` handler and grant user activation after
  // navigation commit but before `DidFinishLoad` fires.
  net::EmbeddedTestServer local_server;
  net::test_server::ControllableHttpResponse delayed_script_response(
      &local_server, "/delayed.js");
  local_server.RegisterRequestHandler(base::BindLambdaForTesting(
      [](const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        if (request.relative_url != "/popup.html") {
          return nullptr;
        }
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        response->set_content_type("text/html");
        response->set_content(
            "<!doctype html><script src='/delayed.js'></script>");
        return response;
      }));
  ASSERT_TRUE(local_server.Start());

  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track and pin the app window.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});
  system_web_app_manager()->SetPinStateForSystemWebAppWindow(/*pinned=*/true,
                                                             window_id);
  ASSERT_TRUE(platform_util::IsBrowserLockedFullscreen(boca_app_browser));

  // Spawn a non-OAuth popup and pause after commit before load completes.
  auto* const window_tracker =
      LockedSessionWindowTrackerFactory::GetInstance()->GetForBrowserContext(
          profile());
  ASSERT_TRUE(window_tracker->CanOpenNewPopup());
  const size_t original_browser_count =
      GlobalBrowserCollection::GetInstance()->GetSize();
  const GURL popup_url = local_server.GetURL(kTabUrl1Host, "/popup.html");
  content::TestNavigationObserver navigation_observer(popup_url);
  navigation_observer.set_wait_event(
      content::TestNavigationObserver::WaitEvent::kNavigationFinished);
  navigation_observer.StartWatchingNewWebContents();
  ui_test_utils::BrowserCreatedObserver popup_created_observer;
  ui_test_utils::NavigateToURLWithDisposition(
      boca_app_browser, popup_url, ui::mojom::WindowOpenDisposition::kNewPopup,
      ui_test_utils::BROWSER_TEST_NO_WAIT);
  BrowserWindowInterface* const popup_browser = popup_created_observer.Wait();
  ASSERT_THAT(popup_browser, NotNull());
  ASSERT_EQ(popup_browser->GetType(), BrowserWindowInterface::TYPE_APP_POPUP);
  navigation_observer.WaitForNavigationFinished();
  ASSERT_TRUE(navigation_observer.last_navigation_succeeded());
  delayed_script_response.WaitForRequest();
  ASSERT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(),
            original_browser_count + 1);
  EXPECT_FALSE(window_tracker->CanOpenNewPopup());

  ASSERT_NO_FATAL_FAILURE(InstallBeforeUnloadHandler(
      popup_browser->GetTabStripModel()->GetActiveWebContents()));
  auto* const unload_controller = UnloadController::From(popup_browser);
  ASSERT_THAT(unload_controller, NotNull());
  EXPECT_FALSE(
      unload_controller->force_skip_warning_user_on_close_for_testing());
  EXPECT_TRUE(unload_controller->TabsNeedBeforeUnloadFired());
  EXPECT_EQ(
      unload_controller->GetBrowserClosingStatusForTesting(),
      BrowserWindowInterface::ClosingStatus::kDeniedUnloadHandlersNeedTime);

  // Complete the popup load and verify it closes without close cancellation.
  RunAndExpectCloseWithoutCancel(
      popup_browser, base::BindLambdaForTesting([&delayed_script_response]() {
        delayed_script_response.Send(net::HTTP_OK, "application/javascript",
                                     "");
        delayed_script_response.Done();
      }));
  EXPECT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(),
            original_browser_count);
  EXPECT_TRUE(window_tracker->CanOpenNewPopup());
}

IN_PROC_BROWSER_TEST_P(OnTaskLockedSessionNavigationThrottleInteractiveUITest,
                       RejectNonHttpOauthLoginSpoofing) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});
  system_web_app_manager()->SetPinStateForSystemWebAppWindow(/*pinned=*/true,
                                                             window_id);
  ASSERT_TRUE(platform_util::IsBrowserLockedFullscreen(boca_app_browser));

  auto* const window_tracker =
      LockedSessionWindowTrackerFactory::GetInstance()->GetForBrowserContext(
          profile());

  // Navigate to a URL that has client_id but uses a non-HTTP scheme
  // (e.g. data:). It should NOT be recognized as OAuth start and should not
  // trigger oauth_in_progress.
  content::TestNavigationObserver nav_observer(
      boca_app_browser->GetTabStripModel()->GetActiveWebContents(), 1);

  ASSERT_TRUE(content::ExecJs(
      boca_app_browser->GetTabStripModel()->GetActiveWebContents(),
      "window.location.href = 'data:text/html,hello?client_id=123';"));

  nav_observer.Wait();

  EXPECT_FALSE(window_tracker->oauth_in_progress());
}

IN_PROC_BROWSER_TEST_P(OnTaskLockedSessionNavigationThrottleInteractiveUITest,
                       RejectStatelessOauthMarkers) {
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});

  const GURL assigned_url =
      embedded_test_server()->GetURL(kTabUrl1Host, "/title1.html");
  CreateBackgroundTabAndWait(window_id, assigned_url,
                             ::boca::LockedNavigationOptions::BLOCK_NAVIGATION);
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);
  WaitForUrlBlocklistUpdate();

  // Ordinary cross-domain URL is blocked.
  const GURL blocked_control_url =
      embedded_test_server()->GetURL(kTabUrl2Host, "/title2.html");
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(boca_app_browser, blocked_control_url));
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            assigned_url);

  auto* const window_tracker =
      LockedSessionWindowTrackerFactory::GetInstance()->GetForBrowserContext(
          profile());
  ASSERT_FALSE(window_tracker->oauth_in_progress());

  // Supplying completion query keys without an active OAuth flow must be
  // blocked.
  const GURL completion_marker_url = embedded_test_server()->GetURL(
      kTabUrl2Host, "/title2.html?code=x&access_token=x&id_token=x");
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(boca_app_browser, completion_marker_url));
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            assigned_url);
  EXPECT_FALSE(window_tracker->oauth_in_progress());

  // Supplying a bare client_id without required OAuth start parameters
  // (response_type) must be blocked and must not set oauth_in_progress.
  const GURL start_marker_url = embedded_test_server()->GetURL(
      kTabUrl2Host, "/title2.html?client_id=not-an-oauth-flow");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(boca_app_browser, start_marker_url));
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            assigned_url);
  EXPECT_FALSE(window_tracker->oauth_in_progress());
}

IN_PROC_BROWSER_TEST_P(OnTaskLockedSessionNavigationThrottleInteractiveUITest,
                       AllowOauthPopups) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});
  system_web_app_manager()->SetPinStateForSystemWebAppWindow(/*pinned=*/true,
                                                             window_id);
  ASSERT_TRUE(platform_util::IsBrowserLockedFullscreen(boca_app_browser));

  // Spawn tab for testing purposes.
  const GURL url_1 = embedded_test_server()->GetURL(kTabUrl1Host, "/");
  CreateBackgroundTabAndWait(
      window_id, url_1, ::boca::LockedNavigationOptions::DOMAIN_NAVIGATION);
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);
  WaitForUrlBlocklistUpdate();

  // Spawn popup and simulate oauth request.
  //
  // In order to successfully simulate an oauth flow, we use an interceptor to
  // allow referencing arbitrary paths on the origin used to process the oauth
  // request without worrying that the corresponding test files exist.
  content::URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](content::URLLoaderInterceptor::RequestParams* params) {
        if (params->url_request.url.GetHost() == kTabUrlRedirectHost) {
          content::URLLoaderInterceptor::WriteResponse(
              "chrome/test/data/title2.html", params->client.get());
          return true;
        }
        // Not handled by us.
        return false;
      }));

  const size_t original_browser_count =
      GlobalBrowserCollection::GetInstance()->GetSize();
  auto* const window_tracker =
      LockedSessionWindowTrackerFactory::GetInstance()->GetForBrowserContext(
          profile());
  ASSERT_TRUE(window_tracker->CanOpenNewPopup());
  NavigateParams navigate_params(
      boca_app_browser,
      embedded_test_server()->GetURL(
          kTabUrlRedirectHost,
          "/authenticate?client_id=123&response_type=code"),
      ui::PAGE_TRANSITION_LINK);
  navigate_params.disposition = ui::mojom::WindowOpenDisposition::kNewPopup;
  navigate_params.window_action = NavigateParams::WindowAction::kShowWindow;
  ui_test_utils::NavigateToURL(&navigate_params);
  BrowserWindowInterface* const popup_browser = navigate_params.browser;

  ui_test_utils::BrowserActivationWaiter popup_activation_waiter(popup_browser);
  popup_activation_waiter.WaitForActivation();
  ASSERT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(),
            original_browser_count + 1);
  EXPECT_FALSE(popup_browser->IsDeleteScheduled());
  EXPECT_FALSE(window_tracker->CanOpenNewPopup());
  ASSERT_TRUE(window_tracker->oauth_in_progress());

  // The oauth popup in reality should close once the login flow is complete.
  // This is normally done through a redirect with an auto close window query,
  // but we simulate this in the test.
  ui_test_utils::BrowserDestroyedObserver popup_closed_observer(popup_browser);
  window_tracker->set_oauth_in_progress(false, nullptr);
  ui_test_utils::NavigateToURLWithDisposition(
      popup_browser,
      embedded_test_server()->GetURL(kTabUrlRedirectHost,
                                     "/redirect?code=secret"),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_NO_WAIT);
  popup_closed_observer.Wait();
  EXPECT_TRUE(window_tracker->CanOpenNewPopup());
}

IN_PROC_BROWSER_TEST_P(OnTaskLockedSessionNavigationThrottleInteractiveUITest,
                       AllowFedCmOauthPopups) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});
  system_web_app_manager()->SetPinStateForSystemWebAppWindow(/*pinned=*/true,
                                                             window_id);
  ASSERT_TRUE(platform_util::IsBrowserLockedFullscreen(boca_app_browser));

  // Spawn tab for testing purposes.
  const GURL url_1 = embedded_test_server()->GetURL(kTabUrl1Host, "/");
  CreateBackgroundTabAndWait(
      window_id, url_1, ::boca::LockedNavigationOptions::DOMAIN_NAVIGATION);
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);
  WaitForUrlBlocklistUpdate();

  // Set up fake IdentityCredentialSource to stub FedCM requests.
  FakeIdentityCredentialSource fake_credential_source;
  auto* const window_tracker =
      LockedSessionWindowTrackerFactory::GetInstance()->GetForBrowserContext(
          profile());
  window_tracker->SetIdentityCredentialSourceForTesting(
      &fake_credential_source);

  // Spawn oauth popup. FedCM flow should be automatically detected when the
  // popup window is created and loaded.
  const size_t original_browser_count =
      GlobalBrowserCollection::GetInstance()->GetSize();
  ASSERT_TRUE(window_tracker->CanOpenNewPopup());
  NavigateParams navigate_params(
      boca_app_browser,
      embedded_test_server()->GetURL(kTabUrl1Host, "/title2.html"),
      ui::PAGE_TRANSITION_LINK);
  navigate_params.disposition = ui::mojom::WindowOpenDisposition::kNewPopup;
  navigate_params.window_action = NavigateParams::WindowAction::kShowWindow;
  ui_test_utils::NavigateToURL(&navigate_params);
  BrowserWindowInterface* const popup_browser = navigate_params.browser;
  ui_test_utils::BrowserActivationWaiter popup_activation_waiter(popup_browser);
  popup_activation_waiter.WaitForActivation();
  ASSERT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(),
            original_browser_count + 1);
  EXPECT_FALSE(window_tracker->CanOpenNewPopup());
  ASSERT_TRUE(window_tracker->oauth_in_progress());
  content::RunAllTasksUntilIdle();

  // Simulate FedCM oauth completion and verify that the popup window is closed.
  ui_test_utils::BrowserDestroyedObserver popup_closed_observer(popup_browser);
  window_tracker->TriggerFedCmFederatedLoginCompletionForTesting(true);
  popup_closed_observer.Wait();
  EXPECT_TRUE(window_tracker->CanOpenNewPopup());
  EXPECT_FALSE(window_tracker->oauth_in_progress());

  window_tracker->SetIdentityCredentialSourceForTesting(nullptr);
}

IN_PROC_BROWSER_TEST_P(
    OnTaskLockedSessionNavigationThrottleInteractiveUITest,
    CloseFedCmOauthPopupWithBeforeUnloadHandlerOnCompletion) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track and pin the app window.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});
  system_web_app_manager()->SetPinStateForSystemWebAppWindow(/*pinned=*/true,
                                                             window_id);
  ASSERT_TRUE(platform_util::IsBrowserLockedFullscreen(boca_app_browser));

  // Spawn tab for testing purposes.
  const GURL url_1 = embedded_test_server()->GetURL(kTabUrl1Host, "/");
  CreateBackgroundTabAndWait(
      window_id, url_1, ::boca::LockedNavigationOptions::DOMAIN_NAVIGATION);
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);
  WaitForUrlBlocklistUpdate();

  // Set up fake `IdentityCredentialSource` to stub FedCM requests.
  FakeIdentityCredentialSource fake_credential_source;
  auto* const window_tracker =
      LockedSessionWindowTrackerFactory::GetInstance()->GetForBrowserContext(
          profile());
  window_tracker->SetIdentityCredentialSourceForTesting(
      &fake_credential_source);
  base::ScopedClosureRunner reset_credential_source(base::BindOnce(
      &LockedSessionWindowTracker::SetIdentityCredentialSourceForTesting,
      base::Unretained(window_tracker), nullptr));

  // Spawn an authorized FedCM OAuth popup.
  const size_t original_browser_count =
      GlobalBrowserCollection::GetInstance()->GetSize();
  ASSERT_TRUE(window_tracker->CanOpenNewPopup());
  NavigateParams navigate_params(
      boca_app_browser,
      embedded_test_server()->GetURL(kTabUrl1Host, "/title2.html"),
      ui::PAGE_TRANSITION_LINK);
  navigate_params.disposition = ui::mojom::WindowOpenDisposition::kNewPopup;
  navigate_params.window_action = NavigateParams::WindowAction::kShowWindow;
  ui_test_utils::NavigateToURL(&navigate_params);
  BrowserWindowInterface* const popup_browser = navigate_params.browser;
  ASSERT_THAT(popup_browser, NotNull());
  ui_test_utils::BrowserActivationWaiter popup_activation_waiter(popup_browser);
  popup_activation_waiter.WaitForActivation();
  ASSERT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(),
            original_browser_count + 1);
  EXPECT_FALSE(window_tracker->CanOpenNewPopup());
  ASSERT_TRUE(window_tracker->oauth_in_progress());
  content::RunAllTasksUntilIdle();

  // Register a `beforeunload` handler and grant user activation in the popup.
  // While OAuth is in progress, the popup should retain close warnings.
  ASSERT_NO_FATAL_FAILURE(InstallBeforeUnloadHandler(
      popup_browser->GetTabStripModel()->GetActiveWebContents()));
  auto* const unload_controller = UnloadController::From(popup_browser);
  ASSERT_THAT(unload_controller, NotNull());
  EXPECT_FALSE(
      unload_controller->force_skip_warning_user_on_close_for_testing());
  EXPECT_TRUE(unload_controller->TabsNeedBeforeUnloadFired());
  EXPECT_EQ(
      unload_controller->GetBrowserClosingStatusForTesting(),
      BrowserWindowInterface::ClosingStatus::kDeniedUnloadHandlersNeedTime);

  // Complete FedCM login and verify the popup closes without close
  // cancellation.
  RunAndExpectCloseWithoutCancel(
      popup_browser,
      base::BindOnce(&LockedSessionWindowTracker::
                         TriggerFedCmFederatedLoginCompletionForTesting,
                     base::Unretained(window_tracker), true));
  EXPECT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(),
            original_browser_count);
  EXPECT_TRUE(window_tracker->CanOpenNewPopup());
  EXPECT_FALSE(window_tracker->oauth_in_progress());
}

IN_PROC_BROWSER_TEST_P(
    OnTaskLockedSessionNavigationThrottleInteractiveUITest,
    CloseFedCmOauthPopupWithActiveBeforeUnloadDialogOnCompletion) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track and pin the app window.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});
  system_web_app_manager()->SetPinStateForSystemWebAppWindow(/*pinned=*/true,
                                                             window_id);
  ASSERT_TRUE(platform_util::IsBrowserLockedFullscreen(boca_app_browser));

  // Spawn tab for testing purposes.
  const GURL url_1 = embedded_test_server()->GetURL(kTabUrl1Host, "/");
  CreateBackgroundTabAndWait(
      window_id, url_1, ::boca::LockedNavigationOptions::DOMAIN_NAVIGATION);
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);
  WaitForUrlBlocklistUpdate();

  // Set up fake `IdentityCredentialSource` to stub FedCM requests.
  FakeIdentityCredentialSource fake_credential_source;
  auto* const window_tracker =
      LockedSessionWindowTrackerFactory::GetInstance()->GetForBrowserContext(
          profile());
  window_tracker->SetIdentityCredentialSourceForTesting(
      &fake_credential_source);
  base::ScopedClosureRunner reset_credential_source(base::BindOnce(
      &LockedSessionWindowTracker::SetIdentityCredentialSourceForTesting,
      base::Unretained(window_tracker), nullptr));

  // Spawn an authorized FedCM OAuth popup.
  const size_t original_browser_count =
      GlobalBrowserCollection::GetInstance()->GetSize();
  ASSERT_TRUE(window_tracker->CanOpenNewPopup());
  NavigateParams navigate_params(
      boca_app_browser,
      embedded_test_server()->GetURL(kTabUrl1Host, "/title2.html"),
      ui::PAGE_TRANSITION_LINK);
  navigate_params.disposition = ui::mojom::WindowOpenDisposition::kNewPopup;
  navigate_params.window_action = NavigateParams::WindowAction::kShowWindow;
  ui_test_utils::NavigateToURL(&navigate_params);
  BrowserWindowInterface* const popup_browser = navigate_params.browser;
  ASSERT_THAT(popup_browser, NotNull());
  ui_test_utils::BrowserActivationWaiter popup_activation_waiter(popup_browser);
  popup_activation_waiter.WaitForActivation();
  ASSERT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(),
            original_browser_count + 1);
  ASSERT_TRUE(window_tracker->oauth_in_progress());
  content::RunAllTasksUntilIdle();

  // Register a `beforeunload` handler and trigger a user close attempt so a
  // `beforeunload` dialog is already active before OAuth completes.
  ASSERT_NO_FATAL_FAILURE(InstallBeforeUnloadHandler(
      popup_browser->GetTabStripModel()->GetActiveWebContents()));

  popup_browser->GetWindow()->Close();
  ASSERT_THAT(ui_test_utils::WaitForAppModalDialog(), NotNull());
  ASSERT_FALSE(popup_browser->IsDeleteScheduled());

  // Complete FedCM login and verify the popup still closes cleanly while the
  // `beforeunload` dialog is open.
  RunAndExpectCloseWithoutCancel(
      popup_browser,
      base::BindOnce(&LockedSessionWindowTracker::
                         TriggerFedCmFederatedLoginCompletionForTesting,
                     base::Unretained(window_tracker), true));
  EXPECT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(),
            original_browser_count);
  EXPECT_TRUE(window_tracker->CanOpenNewPopup());
  EXPECT_FALSE(window_tracker->oauth_in_progress());
}

IN_PROC_BROWSER_TEST_P(OnTaskLockedSessionNavigationThrottleInteractiveUITest,
                       AllowFedCmOAuthInSameWindow) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});

  // Set up fake IdentityCredentialSource to stub FedCM requests.
  FakeIdentityCredentialSource fake_credential_source;
  auto* const window_tracker =
      LockedSessionWindowTrackerFactory::GetInstance()->GetForBrowserContext(
          profile());
  window_tracker->SetIdentityCredentialSourceForTesting(
      &fake_credential_source);

  // Simulate FedCM oauth request in the same tab.
  const size_t original_browser_count =
      GlobalBrowserCollection::GetInstance()->GetSize();
  ASSERT_TRUE(window_tracker->CanOpenNewPopup());
  NavigateParams navigate_params(
      boca_app_browser,
      embedded_test_server()->GetURL(kTabUrl1Host, "/title2.html"),
      ui::PAGE_TRANSITION_LINK);
  navigate_params.disposition = ui::mojom::WindowOpenDisposition::kCurrentTab;
  ui_test_utils::NavigateToURL(&navigate_params);

  // While we do not explicitly track this oauth request, we can verify that the
  // window is not scheduled for deletion.
  EXPECT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(),
            original_browser_count);
  EXPECT_TRUE(window_tracker->CanOpenNewPopup());
  EXPECT_FALSE(window_tracker->oauth_in_progress());

  // Simulate FedCM oauth completion. The window should still remain intact.
  window_tracker->TriggerFedCmFederatedLoginCompletionForTesting(true);
  EXPECT_TRUE(window_tracker->CanOpenNewPopup());
  EXPECT_FALSE(window_tracker->oauth_in_progress());

  window_tracker->SetIdentityCredentialSourceForTesting(nullptr);
}

IN_PROC_BROWSER_TEST_P(OnTaskLockedSessionNavigationThrottleInteractiveUITest,
                       CloseUnauthorizedPopupsDuringOAuth) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});
  system_web_app_manager()->SetPinStateForSystemWebAppWindow(/*pinned=*/true,
                                                             window_id);
  ASSERT_TRUE(platform_util::IsBrowserLockedFullscreen(boca_app_browser));

  // Spawn tab for testing purposes.
  const GURL url_1 = embedded_test_server()->GetURL(kTabUrl1Host, "/");
  CreateBackgroundTabAndWait(
      window_id, url_1, ::boca::LockedNavigationOptions::DOMAIN_NAVIGATION);
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);
  WaitForUrlBlocklistUpdate();

  // Spawn popup and simulate oauth request.
  content::URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](content::URLLoaderInterceptor::RequestParams* params) {
        if (params->url_request.url.GetHost() == kTabUrlRedirectHost) {
          content::URLLoaderInterceptor::WriteResponse(
              "chrome/test/data/title2.html", params->client.get());
          return true;
        }
        return false;
      }));

  const size_t original_browser_count =
      GlobalBrowserCollection::GetInstance()->GetSize();
  auto* const window_tracker =
      LockedSessionWindowTrackerFactory::GetInstance()->GetForBrowserContext(
          profile());
  ASSERT_TRUE(window_tracker->CanOpenNewPopup());
  NavigateParams navigate_params(
      boca_app_browser,
      embedded_test_server()->GetURL(
          kTabUrlRedirectHost,
          "/authenticate?client_id=123&response_type=code"),
      ui::PAGE_TRANSITION_LINK);
  navigate_params.disposition = ui::mojom::WindowOpenDisposition::kNewPopup;
  navigate_params.window_action = NavigateParams::WindowAction::kShowWindow;
  ui_test_utils::NavigateToURL(&navigate_params);
  BrowserWindowInterface* const popup_browser = navigate_params.browser;

  ui_test_utils::BrowserActivationWaiter popup_activation_waiter(popup_browser);
  popup_activation_waiter.WaitForActivation();
  ASSERT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(),
            original_browser_count + 1);
  EXPECT_FALSE(window_tracker->CanOpenNewPopup());
  ASSERT_TRUE(window_tracker->oauth_in_progress());

  // Spawn an unauthorized popup. It should be eventually closed by the window
  // tracker.
  NavigateParams unauthorized_nav_params(
      boca_app_browser, embedded_test_server()->GetURL(kTabUrl2Host, "/"),
      ui::PAGE_TRANSITION_LINK);
  unauthorized_nav_params.disposition =
      ui::mojom::WindowOpenDisposition::kNewPopup;
  unauthorized_nav_params.window_action =
      NavigateParams::WindowAction::kShowWindow;
  ui_test_utils::NavigateToURL(&unauthorized_nav_params);
  BrowserWindowInterface* const unauthorized_popup =
      unauthorized_nav_params.browser;
  ui_test_utils::BrowserDestroyedObserver unauthorized_popup_closed_observer(
      unauthorized_popup);
  unauthorized_popup_closed_observer.Wait();

  // The authorized oauth popup and SWA window should still be open.
  EXPECT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(),
            original_browser_count + 1);

  window_tracker->set_oauth_in_progress(false, nullptr);
}

IN_PROC_BROWSER_TEST_P(OnTaskLockedSessionNavigationThrottleInteractiveUITest,
                       CloseUnauthorizedRegularWindowsDuringOAuth) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});
  system_web_app_manager()->SetPinStateForSystemWebAppWindow(/*pinned=*/true,
                                                             window_id);
  ASSERT_TRUE(platform_util::IsBrowserLockedFullscreen(boca_app_browser));
  auto* const window_tracker =
      LockedSessionWindowTrackerFactory::GetInstance()->GetForBrowserContext(
          profile());

  const size_t original_browser_count =
      GlobalBrowserCollection::GetInstance()->GetSize();
  ASSERT_TRUE(window_tracker->CanOpenNewPopup());
  ASSERT_FALSE(window_tracker->oauth_in_progress());

  // Spawn an authorized oauth popup.
  content::URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](content::URLLoaderInterceptor::RequestParams* params) {
        if (params->url_request.url.GetHost() == kTabUrlRedirectHost) {
          content::URLLoaderInterceptor::WriteResponse(
              "chrome/test/data/title2.html", params->client.get());
          return true;
        }
        return false;
      }));

  NavigateParams navigate_params(
      boca_app_browser,
      embedded_test_server()->GetURL(
          kTabUrlRedirectHost,
          "/authenticate?client_id=123&response_type=code"),
      ui::PAGE_TRANSITION_LINK);
  navigate_params.disposition = ui::mojom::WindowOpenDisposition::kNewPopup;
  navigate_params.window_action = NavigateParams::WindowAction::kShowWindow;
  ui_test_utils::NavigateToURL(&navigate_params);
  BrowserWindowInterface* const popup_browser = navigate_params.browser;

  ui_test_utils::BrowserActivationWaiter popup_activation_waiter(popup_browser);
  popup_activation_waiter.WaitForActivation();
  ASSERT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(),
            original_browser_count + 1);
  EXPECT_FALSE(window_tracker->CanOpenNewPopup());
  ASSERT_TRUE(window_tracker->oauth_in_progress());

  // Spawn a regular browser window and verify it gets closed because it's not
  // authorized.
  BrowserWindowInterface* const unauthorized_regular_browser =
      CreateBrowserWindowForTesting(
          BrowserWindowCreateParams(BrowserWindowInterface::TYPE_NORMAL,
                                    profile(), /*from_user_gesture=*/true));
  ui_test_utils::BrowserDestroyedObserver destroyed_observer(
      unauthorized_regular_browser);

  // Wait for it to be minimized by OnBrowserActivated.
  // We need to ensure activation happens to trigger our logic.
  unauthorized_regular_browser->GetWindow()->Show();
  unauthorized_regular_browser->GetWindow()->Activate();
  destroyed_observer.Wait();

  // Verify it is closed (total browser count should be original + 1 (SWA +
  // OAuth popup)).
  ASSERT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(),
            original_browser_count + 1);
  EXPECT_FALSE(popup_browser->IsDeleteScheduled());

  // Cleanup authorized popup.
  ui_test_utils::BrowserDestroyedObserver popup_closed_observer(popup_browser);
  window_tracker->set_oauth_in_progress(false, nullptr);
  ui_test_utils::NavigateToURLWithDisposition(
      popup_browser,
      embedded_test_server()->GetURL(kTabUrlRedirectHost,
                                     "/redirect?code=secret"),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_NO_WAIT);
  popup_closed_observer.Wait();
  EXPECT_TRUE(window_tracker->CanOpenNewPopup());
}

IN_PROC_BROWSER_TEST_P(OnTaskLockedSessionNavigationThrottleInteractiveUITest,
                       OAuthStartedInTheMiddleOfAnotherOauthProcess) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});
  system_web_app_manager()->SetPinStateForSystemWebAppWindow(/*pinned=*/true,
                                                             window_id);
  ASSERT_TRUE(platform_util::IsBrowserLockedFullscreen(boca_app_browser));

  // Spawn tab for testing purposes.
  const GURL url_1 = embedded_test_server()->GetURL(kTabUrl1Host, "/");
  CreateBackgroundTabAndWait(
      window_id, url_1, ::boca::LockedNavigationOptions::DOMAIN_NAVIGATION);
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);
  WaitForUrlBlocklistUpdate();

  // Before we simulate an oauth flow within the same popup, we set oauth to be
  // in process.
  auto* const window_tracker =
      LockedSessionWindowTrackerFactory::GetInstance()->GetForBrowserContext(
          profile());
  window_tracker->set_oauth_in_progress(true, nullptr);

  // Spawn popup and simulate oauth request.
  //
  // In order to successfully simulate an oauth flow, we use an interceptor to
  // allow referencing arbitrary paths on the origin used to process the oauth
  // request without worrying that the corresponding test files exist.
  content::URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](content::URLLoaderInterceptor::RequestParams* params) {
        if (params->url_request.url.GetHost() == kTabUrlRedirectHost) {
          content::URLLoaderInterceptor::WriteResponse(
              "chrome/test/data/title2.html", params->client.get());
          return true;
        }
        // Not handled by us.
        return false;
      }));

  const size_t original_browser_count =
      GlobalBrowserCollection::GetInstance()->GetSize();
  NavigateParams navigate_params(
      boca_app_browser,
      embedded_test_server()->GetURL(
          kTabUrlRedirectHost,
          "/authenticate?client_id=123&response_type=code"),
      ui::PAGE_TRANSITION_LINK);
  navigate_params.disposition = ui::mojom::WindowOpenDisposition::kNewPopup;
  navigate_params.window_action = NavigateParams::WindowAction::kShowWindow;
  ui_test_utils::NavigateToURL(&navigate_params);
  BrowserWindowInterface* const popup_browser = navigate_params.browser;

  ui_test_utils::BrowserActivationWaiter popup_activation_waiter(popup_browser);
  popup_activation_waiter.WaitForActivation();
  ASSERT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(),
            original_browser_count + 1);
  EXPECT_FALSE(popup_browser->IsDeleteScheduled());
  EXPECT_FALSE(window_tracker->CanOpenNewPopup());

  // The oauth popup in reality should close once the login flow is complete.
  // This is normally done through a redirect with an auto close window query,
  // but we simulate this in the test.
  ui_test_utils::BrowserDestroyedObserver popup_closed_observer(popup_browser);
  window_tracker->set_oauth_in_progress(false, nullptr);
  ui_test_utils::NavigateToURLWithDisposition(
      popup_browser,
      embedded_test_server()->GetURL(kTabUrlRedirectHost,
                                     "/redirect?code=secret"),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_NO_WAIT);
  popup_closed_observer.Wait();
  EXPECT_TRUE(window_tracker->CanOpenNewPopup());
}

IN_PROC_BROWSER_TEST_P(OnTaskLockedSessionNavigationThrottleInteractiveUITest,
                       SuccessNavigationProceedsWithRedirects) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});

  // Spawn tab for testing purposes.
  const GURL url_1 = embedded_test_server()->GetURL(kTabUrl1Host, "/");
  CreateBackgroundTabAndWait(
      window_id, url_1, ::boca::LockedNavigationOptions::DOMAIN_NAVIGATION);
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);
  WaitForUrlBlocklistUpdate();

  // Trigger a redirect chain and verify it goes through.
  const GURL url_1_front_subdomain =
      embedded_test_server()->GetURL(kTabUrl1FrontSubDomainHost, "/");
  const GURL redirect_url = embedded_test_server()->GetURL(
      kTabUrlRedirectHost, "/server-redirect?" + url_1_front_subdomain.spec());
  const GURL url_1_redirect = embedded_test_server()->GetURL(
      kTabUrl1Host, "/server-redirect?" + redirect_url.spec());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(boca_app_browser, url_1_redirect));
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            url_1_front_subdomain);
}

IN_PROC_BROWSER_TEST_P(OnTaskLockedSessionNavigationThrottleInteractiveUITest,
                       SuccessNavigationProceedsWithClientRedirects) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});

  // Spawn tab for testing purposes.
  const GURL url_1 = embedded_test_server()->GetURL(kTabUrl1Host, "/");
  CreateBackgroundTabAndWait(
      window_id, url_1, ::boca::LockedNavigationOptions::DOMAIN_NAVIGATION);
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);
  WaitForUrlBlocklistUpdate();

  // Trigger a client redirect and verify it goes through.
  const GURL url_1_front_subdomain =
      embedded_test_server()->GetURL(kTabUrl1FrontSubDomainHost, "/");
  const GURL url_1_redirect = embedded_test_server()->GetURL(
      kTabUrl1Host, "/client-redirect?" + url_1_front_subdomain.spec());
  ui_test_utils::NavigateToURLBlockUntilNavigationsComplete(boca_app_browser,
                                                            url_1_redirect, 2);
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            url_1_front_subdomain);
}

IN_PROC_BROWSER_TEST_P(OnTaskLockedSessionNavigationThrottleInteractiveUITest,
                       CloseNewTabWhenUrlNavigationBlocked) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});

  // Spawn tab for testing purposes.
  const GURL url_1 = embedded_test_server()->GetURL(kTabUrl1Host, "/");
  CreateBackgroundTabAndWait(window_id, url_1,
                             ::boca::LockedNavigationOptions::BLOCK_NAVIGATION);
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);
  WaitForUrlBlocklistUpdate();

  // Spawn child tab with a disallowed URL and verify the new tab is closed
  // subsequently.
  const GURL different_domain_url =
      embedded_test_server()->GetURL(kTabUrl2Host, "/");
  ASSERT_TRUE(content::ExecJs(
      tab_strip_model->GetActiveWebContents(),
      content::JsReplace("window.open($1, '_blank');", different_domain_url)));
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(tab_strip_model->count(), 2);
  VerifyUrlBlockedToastShown(/*was-toast_shown=*/true);
}

IN_PROC_BROWSER_TEST_P(OnTaskLockedSessionNavigationThrottleInteractiveUITest,
                       BackForwardReloadNavigationSuccess) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});

  // Spawn tab for testing purposes.
  const GURL url_1 =
      embedded_test_server()->GetURL(kTabUrl1Host, "/title1.html");
  CreateBackgroundTabAndWait(
      window_id, url_1, ::boca::LockedNavigationOptions::DOMAIN_NAVIGATION);
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);
  WaitForUrlBlocklistUpdate();

  // Navigate to an accepted URL to test content navigation behavior.
  const GURL url_1_front_subdomain = embedded_test_server()->GetURL(
      kTabUrl1FrontSubDomainHost, "/title2.html");
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(boca_app_browser, url_1_front_subdomain));
  ASSERT_EQ(tab_strip_model->GetActiveWebContents()->GetVisibleURL(),
            url_1_front_subdomain);
  WaitForUrlBlocklistUpdate();

  // Back navigation.
  auto* const active_web_contents = tab_strip_model->GetActiveWebContents();
  ASSERT_TRUE(chrome::CanGoBack(active_web_contents));
  chrome::GoBack(active_web_contents);
  ASSERT_TRUE(content::WaitForLoadStop(active_web_contents));
  EXPECT_EQ(active_web_contents->GetLastCommittedURL(), url_1);

  // Forward navigation.
  ASSERT_TRUE(chrome::CanGoForward(active_web_contents));
  chrome::GoForward(active_web_contents);
  ASSERT_TRUE(content::WaitForLoadStop(active_web_contents));
  EXPECT_EQ(active_web_contents->GetLastCommittedURL(), url_1_front_subdomain);

  // Reload navigation.
  ASSERT_TRUE(chrome::CanReload(boca_app_browser));
  content::TestNavigationObserver navigation_observer(active_web_contents);
  chrome::Reload(boca_app_browser,
                 ui::mojom::WindowOpenDisposition::kCurrentTab);
  navigation_observer.WaitForNavigationFinished();
  EXPECT_EQ(active_web_contents->GetLastCommittedURL(), url_1_front_subdomain);
}

IN_PROC_BROWSER_TEST_P(
    OnTaskLockedSessionNavigationThrottleInteractiveUITest,
    BackForwardReloadNavigationWithOneLevelDeepNavRestriction) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});

  // Spawn tab for testing purposes.
  const GURL url_1 =
      embedded_test_server()->GetURL(kTabUrl1Host, "/title1.html");
  CreateBackgroundTabAndWait(
      window_id, url_1, ::boca::LockedNavigationOptions::LIMITED_NAVIGATION);
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);
  WaitForUrlBlocklistUpdate();

  // Navigate to an accepted URL to test content navigation behavior.
  const GURL url_1_front_subdomain = embedded_test_server()->GetURL(
      kTabUrl1FrontSubDomainHost, "/title2.html");
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(boca_app_browser, url_1_front_subdomain));
  ASSERT_EQ(tab_strip_model->GetActiveWebContents()->GetVisibleURL(),
            url_1_front_subdomain);
  WaitForUrlBlocklistUpdate();

  // Back navigation.
  auto* const active_web_contents = tab_strip_model->GetActiveWebContents();
  ASSERT_TRUE(chrome::CanGoBack(active_web_contents));
  chrome::GoBack(active_web_contents);
  ASSERT_TRUE(content::WaitForLoadStop(active_web_contents));
  EXPECT_EQ(active_web_contents->GetLastCommittedURL(), url_1);

  // Forward navigation.
  ASSERT_TRUE(chrome::CanGoForward(active_web_contents));
  chrome::GoForward(active_web_contents);
  ASSERT_TRUE(content::WaitForLoadStop(active_web_contents));
  EXPECT_EQ(active_web_contents->GetLastCommittedURL(), url_1_front_subdomain);

  // Reload navigation.
  ASSERT_TRUE(chrome::CanReload(boca_app_browser));
  content::TestNavigationObserver navigation_observer(active_web_contents);
  chrome::Reload(boca_app_browser,
                 ui::mojom::WindowOpenDisposition::kCurrentTab);
  navigation_observer.WaitForNavigationFinished();
  EXPECT_EQ(active_web_contents->GetLastCommittedURL(), url_1_front_subdomain);
}

IN_PROC_BROWSER_TEST_P(OnTaskLockedSessionNavigationThrottleInteractiveUITest,
                       BlockPostMethodNavigationRequests) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});

  // Spawn tab for testing purposes.
  const GURL url_1 = embedded_test_server()->GetURL(kTabUrl1Host, "/");
  CreateBackgroundTabAndWait(
      window_id, url_1, ::boca::LockedNavigationOptions::DOMAIN_NAVIGATION);
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);
  WaitForUrlBlocklistUpdate();

  // Submit post request and verify it gets blocked.
  NavigateParams navigate_params(
      boca_app_browser,
      embedded_test_server()->GetURL(kTabUrl1Host, "/echotitle"),
      ui::PAGE_TRANSITION_LINK);
  navigate_params.disposition = ui::mojom::WindowOpenDisposition::kCurrentTab;
  navigate_params.post_data =
      network::ResourceRequestBody::CreateFromCopyOfBytes(
          base::as_byte_span("TestContent"));
  ui_test_utils::NavigateToURL(&navigate_params);
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            url_1);
}

IN_PROC_BROWSER_TEST_P(OnTaskLockedSessionNavigationThrottleInteractiveUITest,
                       BlockExtensionSpawnedNewTabAndOAuthUrl) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});

  // Spawn a restricted tab.
  const GURL url_1 = embedded_test_server()->GetURL(kTabUrl1Host, "/");
  CreateBackgroundTabAndWait(
      window_id, url_1, ::boca::LockedNavigationOptions::DOMAIN_NAVIGATION);
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);
  WaitForUrlBlocklistUpdate();

  // Simulate an extension or context menu ("Search Google for...") opening a
  // new foreground tab without an opener to a different domain.
  const GURL different_domain_url =
      embedded_test_server()->GetURL(kTabUrl2Host, "/");
  NavigateParams new_tab_params(boca_app_browser, different_domain_url,
                                ui::PAGE_TRANSITION_LINK);
  new_tab_params.disposition =
      ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  ui_test_utils::NavigateToURL(&new_tab_params);
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(tab_strip_model->count(), 2);
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            url_1);

  // Simulate an extension opening a new tab with an OAuth login URL on a
  // disallowed domain. Verify the navigation is blocked, the new tab is closed,
  // and `oauth_in_progress` is not poisoned.
  auto* const window_tracker =
      LockedSessionWindowTrackerFactory::GetInstance()->GetForBrowserContext(
          profile());
  ASSERT_FALSE(window_tracker->oauth_in_progress());
  const GURL oauth_url = embedded_test_server()->GetURL(
      kTabUrlRedirectHost, "/authenticate?client_id=123&response_type=code");
  NavigateParams oauth_nav_params(boca_app_browser, oauth_url,
                                  ui::PAGE_TRANSITION_LINK);
  oauth_nav_params.disposition =
      ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  ui_test_utils::NavigateToURL(&oauth_nav_params);
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(tab_strip_model->count(), 2);
  EXPECT_FALSE(window_tracker->oauth_in_progress());
}

IN_PROC_BROWSER_TEST_P(OnTaskLockedSessionNavigationThrottleInteractiveUITest,
                       AllowSamlPopups) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});
  system_web_app_manager()->SetPinStateForSystemWebAppWindow(/*pinned=*/true,
                                                             window_id);
  ASSERT_TRUE(platform_util::IsBrowserLockedFullscreen(boca_app_browser));

  // Spawn tab for testing purposes.
  const GURL url_1 = embedded_test_server()->GetURL(kTabUrl1Host, "/");
  CreateBackgroundTabAndWait(window_id, url_1,
                             ::boca::LockedNavigationOptions::BLOCK_NAVIGATION);
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);
  WaitForUrlBlocklistUpdate();

  content::URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](content::URLLoaderInterceptor::RequestParams* params) {
        if (params->url_request.url.GetHost() == kTabUrlRedirectHost ||
            params->url_request.url.GetPath() == "/saml/acs") {
          content::URLLoaderInterceptor::WriteResponse(
              "chrome/test/data/title2.html", params->client.get());
          return true;
        }
        return false;
      }));

  const size_t original_browser_count =
      GlobalBrowserCollection::GetInstance()->GetSize();
  auto* const window_tracker =
      LockedSessionWindowTrackerFactory::GetInstance()->GetForBrowserContext(
          profile());
  ASSERT_TRUE(window_tracker->CanOpenNewPopup());

  // Spawn an app popup with a SAML HTTP-Redirect AuthnRequest.
  const GURL saml_start_url = embedded_test_server()->GetURL(
      kTabUrlRedirectHost, "/sso?SAMLRequest=" + MakeEncodedSamlQueryPayload());
  NavigateParams navigate_params(boca_app_browser, saml_start_url,
                                 ui::PAGE_TRANSITION_LINK);
  navigate_params.disposition = ui::mojom::WindowOpenDisposition::kNewPopup;
  navigate_params.window_action = NavigateParams::WindowAction::kShowWindow;
  ui_test_utils::NavigateToURL(&navigate_params);
  BrowserWindowInterface* const popup_browser = navigate_params.browser;

  ui_test_utils::BrowserActivationWaiter popup_activation_waiter(popup_browser);
  popup_activation_waiter.WaitForActivation();
  ASSERT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(),
            original_browser_count + 1);
  EXPECT_FALSE(popup_browser->IsDeleteScheduled());
  EXPECT_FALSE(window_tracker->CanOpenNewPopup());
  ASSERT_TRUE(window_tracker->oauth_in_progress());

  // Submit a SAMLResponse POST form inside the popup to complete auth.
  const GURL acs_url =
      embedded_test_server()->GetURL(kTabUrl1Host, "/saml/acs");
  content::WebContents* const popup_contents =
      popup_browser->GetTabStripModel()->GetActiveWebContents();
  SubmitPostFormAndWait(popup_contents, acs_url, "SAMLResponse",
                        base::Base64Encode(kFakeSamlResponseXml));
  EXPECT_EQ(popup_contents->GetLastCommittedURL(), acs_url);

  // Close the popup and verify tracking state resets.
  ui_test_utils::BrowserDestroyedObserver popup_closed_observer(popup_browser);
  popup_browser->GetWindow()->Close();
  popup_closed_observer.Wait();
  EXPECT_TRUE(window_tracker->CanOpenNewPopup());
  EXPECT_FALSE(window_tracker->oauth_in_progress());
}

IN_PROC_BROWSER_TEST_P(OnTaskLockedSessionNavigationThrottleInteractiveUITest,
                       AllowPopupAuthFlowWhenInitialRequestRedirectsToLogin) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});
  system_web_app_manager()->SetPinStateForSystemWebAppWindow(/*pinned=*/true,
                                                             window_id);
  ASSERT_TRUE(platform_util::IsBrowserLockedFullscreen(boca_app_browser));

  // Spawn tab for testing purposes.
  const GURL url_1 = embedded_test_server()->GetURL(kTabUrl1Host, "/");
  CreateBackgroundTabAndWait(window_id, url_1,
                             ::boca::LockedNavigationOptions::BLOCK_NAVIGATION);
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);
  WaitForUrlBlocklistUpdate();

  // Start a test server whose `/connect/authorize` (OAuth) and `/sso` (SAML)
  // endpoints immediately 302-redirect to a plain login page without top-level
  // auth-start parameters (mirroring IdPs opened via `chrome.windows.create`).
  const GURL login_url =
      embedded_test_server()->GetURL(kTabUrlRedirectHost, "/title2.html");
  net::test_server::EmbeddedTestServer idp_redirect_server;
  idp_redirect_server.RegisterRequestHandler(base::BindLambdaForTesting(
      [&](const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        const std::string path = request.GetURL().GetPath();
        if (path == "/connect/authorize" || path == "/sso") {
          auto response =
              std::make_unique<net::test_server::BasicHttpResponse>();
          response->set_code(net::HTTP_FOUND);
          response->AddCustomHeader("Location", login_url.spec());
          return response;
        }
        return nullptr;
      }));
  ASSERT_TRUE(idp_redirect_server.Start());

  const size_t original_browser_count =
      GlobalBrowserCollection::GetInstance()->GetSize();
  auto* const window_tracker =
      LockedSessionWindowTrackerFactory::GetInstance()->GetForBrowserContext(
          profile());
  ASSERT_TRUE(window_tracker->CanOpenNewPopup());

  // 1. OAuth popup initial navigation that 302-redirects to a login page.
  {
    const GURL oauth_start_url = idp_redirect_server.GetURL(
        kTabUrlRedirectHost,
        "/connect/authorize?response_type=code&client_id=123&"
        "redirect_uri=https%3A%2F%2Fwww.example.com%2Fcallback");
    NavigateParams navigate_params(boca_app_browser, oauth_start_url,
                                   ui::PAGE_TRANSITION_LINK);
    navigate_params.disposition = ui::mojom::WindowOpenDisposition::kNewPopup;
    navigate_params.window_action = NavigateParams::WindowAction::kShowWindow;
    ui_test_utils::NavigateToURL(&navigate_params);
    BrowserWindowInterface* const popup_browser = navigate_params.browser;

    ui_test_utils::BrowserActivationWaiter popup_activation_waiter(
        popup_browser);
    popup_activation_waiter.WaitForActivation();
    ASSERT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(),
              original_browser_count + 1);
    EXPECT_FALSE(popup_browser->IsDeleteScheduled());
    EXPECT_FALSE(window_tracker->CanOpenNewPopup());
    EXPECT_TRUE(window_tracker->oauth_in_progress());
    EXPECT_EQ(popup_browser->GetTabStripModel()
                  ->GetActiveWebContents()
                  ->GetLastCommittedURL(),
              login_url);

    ui_test_utils::BrowserDestroyedObserver popup_closed_observer(
        popup_browser);
    popup_browser->GetWindow()->Close();
    popup_closed_observer.Wait();
    EXPECT_TRUE(window_tracker->CanOpenNewPopup());
    EXPECT_FALSE(window_tracker->oauth_in_progress());
  }

  // 2. SAML popup initial navigation that 302-redirects to a login page.
  {
    const GURL saml_start_url = idp_redirect_server.GetURL(
        kTabUrlRedirectHost,
        "/sso?SAMLRequest=" + MakeEncodedSamlQueryPayload());
    NavigateParams navigate_params(boca_app_browser, saml_start_url,
                                   ui::PAGE_TRANSITION_LINK);
    navigate_params.disposition = ui::mojom::WindowOpenDisposition::kNewPopup;
    navigate_params.window_action = NavigateParams::WindowAction::kShowWindow;
    ui_test_utils::NavigateToURL(&navigate_params);
    BrowserWindowInterface* const popup_browser = navigate_params.browser;

    ui_test_utils::BrowserActivationWaiter popup_activation_waiter(
        popup_browser);
    popup_activation_waiter.WaitForActivation();
    ASSERT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(),
              original_browser_count + 1);
    EXPECT_FALSE(popup_browser->IsDeleteScheduled());
    EXPECT_FALSE(window_tracker->CanOpenNewPopup());
    EXPECT_TRUE(window_tracker->oauth_in_progress());
    EXPECT_EQ(popup_browser->GetTabStripModel()
                  ->GetActiveWebContents()
                  ->GetLastCommittedURL(),
              login_url);

    ui_test_utils::BrowserDestroyedObserver popup_closed_observer(
        popup_browser);
    popup_browser->GetWindow()->Close();
    popup_closed_observer.Wait();
    EXPECT_TRUE(window_tracker->CanOpenNewPopup());
    EXPECT_FALSE(window_tracker->oauth_in_progress());
  }
}

IN_PROC_BROWSER_TEST_P(OnTaskLockedSessionNavigationThrottleInteractiveUITest,
                       AllowInTabSamlFlowThroughCompletion) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});

  // Spawn a strictly restricted tab (`BLOCK_NAVIGATION`).
  const GURL sp_url =
      embedded_test_server()->GetURL(kTabUrl1Host, "/title1.html");
  CreateBackgroundTabAndWait(window_id, sp_url,
                             ::boca::LockedNavigationOptions::BLOCK_NAVIGATION);
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);
  WaitForUrlBlocklistUpdate();

  content::WebContents* const active_tab =
      tab_strip_model->GetActiveWebContents();
  auto* const window_tracker =
      LockedSessionWindowTrackerFactory::GetInstance()->GetForBrowserContext(
          profile());

  content::URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](content::URLLoaderInterceptor::RequestParams* params) {
        if (params->url_request.url.GetHost() == kTabUrlRedirectHost) {
          content::URLLoaderInterceptor::WriteResponse(
              "chrome/test/data/title2.html", params->client.get());
          return true;
        }
        return false;
      }));

  // Step 1: Start SAML login in-tab via HTTP-Redirect binding.
  const GURL saml_start_url = embedded_test_server()->GetURL(
      kTabUrlRedirectHost, "/sso?SAMLRequest=" + MakeEncodedSamlQueryPayload());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(boca_app_browser, saml_start_url));
  EXPECT_EQ(active_tab->GetLastCommittedURL(), saml_start_url);
  EXPECT_TRUE(window_tracker->IsTabAuthFlowInProgressForTesting(active_tab));
  EXPECT_FALSE(window_tracker->oauth_in_progress());

  // Step 2: Submit an interactive credential POST on the same IdP domain.
  const GURL idp_login_url =
      embedded_test_server()->GetURL(kTabUrlRedirectHost, "/login");
  SubmitPostFormAndWait(active_tab, idp_login_url, "username", "student1");
  EXPECT_EQ(active_tab->GetLastCommittedURL(), idp_login_url);
  EXPECT_TRUE(window_tracker->IsTabAuthFlowInProgressForTesting(active_tab));

  // Step 3: Unrelated cross-domain navigation during the SAML flow is blocked.
  const GURL unrelated_url =
      embedded_test_server()->GetURL(kTabUrl2Host, "/title2.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(boca_app_browser, unrelated_url));
  EXPECT_EQ(active_tab->GetLastCommittedURL(), idp_login_url);

  // Step 4: Complete SAML via HTTP-POST `SAMLResponse` to the SP's ACS, which
  // redirects back to the locked SP URL.
  const GURL sp_acs_redirect_url = embedded_test_server()->GetURL(
      kTabUrl1Host, "/server-redirect?" + sp_url.spec());
  SubmitPostFormAndWait(active_tab, sp_acs_redirect_url, "SAMLResponse",
                        base::Base64Encode(kFakeSamlResponseXml));
  EXPECT_EQ(active_tab->GetLastCommittedURL(), sp_url);
  EXPECT_FALSE(window_tracker->HasTabAuthFlow(active_tab));

  // Step 5: After completion, navigating back to the IdP without a new auth
  // start is blocked again by `BLOCK_NAVIGATION`.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(boca_app_browser, idp_login_url));
  EXPECT_EQ(active_tab->GetLastCommittedURL(), sp_url);
}

IN_PROC_BROWSER_TEST_P(OnTaskLockedSessionNavigationThrottleInteractiveUITest,
                       AllowInTabBrokeredOidcToSamlFlowThroughCompletion) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});

  const GURL sp_url =
      embedded_test_server()->GetURL(kTabUrl1Host, "/title1.html");
  CreateBackgroundTabAndWait(
      window_id, sp_url, ::boca::LockedNavigationOptions::DOMAIN_NAVIGATION);
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);
  WaitForUrlBlocklistUpdate();

  content::WebContents* const active_tab =
      tab_strip_model->GetActiveWebContents();
  auto* const window_tracker =
      LockedSessionWindowTrackerFactory::GetInstance()->GetForBrowserContext(
          profile());

  static constexpr char kUniloginBrokerHost[] = "broker.unilogin.test";
  static constexpr char kMunicipalIdpHost[] = "idp.kommune.test";

  content::URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](content::URLLoaderInterceptor::RequestParams* params) {
        const GURL& url = params->url_request.url;
        if (url.GetPath() != "/server-redirect" &&
            (url.GetHost() == kUniloginBrokerHost ||
             url.GetHost() == kMunicipalIdpHost ||
             url.GetPath() == "/saml/acs")) {
          content::URLLoaderInterceptor::WriteResponse(
              "chrome/test/data/title2.html", params->client.get());
          return true;
        }
        return false;
      }));

  // Step 1: Allowed SP `/server-redirect` bounces to Unilogin Broker via OIDC.
  const GURL broker_oidc_url = embedded_test_server()->GetURL(
      kUniloginBrokerHost, "/auth?client_id=app&response_type=code");
  const GURL sp_login_redirect = embedded_test_server()->GetURL(
      kTabUrl1Host, "/server-redirect?" + broker_oidc_url.spec());
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(boca_app_browser, sp_login_redirect));
  EXPECT_EQ(active_tab->GetLastCommittedURL(), broker_oidc_url);
  EXPECT_TRUE(window_tracker->IsTabAuthFlowInProgressForTesting(active_tab));

  // Step 2: Broker selector redirects to municipal IdP via SAMLRequest.
  const GURL municipal_saml_url = embedded_test_server()->GetURL(
      kMunicipalIdpHost,
      "/adfs/ls?SAMLRequest=" + MakeEncodedSamlQueryPayload());
  const GURL broker_to_idp_redirect = embedded_test_server()->GetURL(
      kUniloginBrokerHost, "/server-redirect?" + base::EscapeQueryParamValue(
                                                     municipal_saml_url.spec(),
                                                     /*use_plus=*/false));
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(boca_app_browser, broker_to_idp_redirect));
  EXPECT_EQ(active_tab->GetLastCommittedURL(), municipal_saml_url);
  EXPECT_TRUE(window_tracker->IsTabAuthFlowInProgressForTesting(active_tab));

  // Step 3: Student submits credentials on the municipal IdP.
  const GURL municipal_login_url =
      embedded_test_server()->GetURL(kMunicipalIdpHost, "/adfs/ls/login");
  SubmitPostFormAndWait(active_tab, municipal_login_url, "user", "student1");
  EXPECT_EQ(active_tab->GetLastCommittedURL(), municipal_login_url);

  // Step 4: Municipal IdP posts SAMLResponse to the intermediate broker ACS.
  const GURL broker_acs_url =
      embedded_test_server()->GetURL(kUniloginBrokerHost, "/broker/acs");
  SubmitPostFormAndWait(active_tab, broker_acs_url, "SAMLResponse",
                        base::Base64Encode(kFakeSamlResponseXml));
  EXPECT_EQ(active_tab->GetLastCommittedURL(), broker_acs_url);
  EXPECT_TRUE(window_tracker->IsTabAuthFlowInProgressForTesting(active_tab));

  // Step 5: Broker posts SAMLResponse back to the SP's ACS, completing auth.
  const GURL sp_acs_url =
      embedded_test_server()->GetURL(kTabUrl1Host, "/saml/acs");
  SubmitPostFormAndWait(active_tab, sp_acs_url, "SAMLResponse",
                        base::Base64Encode(kFakeSamlResponseXml));
  EXPECT_EQ(active_tab->GetLastCommittedURL(), sp_acs_url);
  EXPECT_FALSE(window_tracker->HasTabAuthFlow(active_tab));

  // Step 6: Subsequent navigation to municipal IdP is blocked.
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(boca_app_browser, municipal_login_url));
  EXPECT_EQ(active_tab->GetLastCommittedURL(), sp_acs_url);
}

IN_PROC_BROWSER_TEST_P(OnTaskLockedSessionNavigationThrottleInteractiveUITest,
                       AllowInTabSamlHttpPostBindingStart) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});

  const GURL sp_url =
      embedded_test_server()->GetURL(kTabUrl1Host, "/title1.html");
  CreateBackgroundTabAndWait(window_id, sp_url,
                             ::boca::LockedNavigationOptions::BLOCK_NAVIGATION);
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);
  WaitForUrlBlocklistUpdate();

  content::WebContents* const active_tab =
      tab_strip_model->GetActiveWebContents();
  auto* const window_tracker =
      LockedSessionWindowTrackerFactory::GetInstance()->GetForBrowserContext(
          profile());

  content::URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](content::URLLoaderInterceptor::RequestParams* params) {
        if (params->url_request.url.GetHost() == kTabUrlRedirectHost) {
          content::URLLoaderInterceptor::WriteResponse(
              "chrome/test/data/title2.html", params->client.get());
          return true;
        }
        return false;
      }));

  // Start SAML via HTTP-POST binding (`SAMLRequest` in POST form body).
  const GURL idp_sso_url =
      embedded_test_server()->GetURL(kTabUrlRedirectHost, "/sso");
  SubmitPostFormAndWait(active_tab, idp_sso_url, "SAMLRequest",
                        base::Base64Encode(kFakeSamlAuthnRequestXml));
  EXPECT_EQ(active_tab->GetLastCommittedURL(), idp_sso_url);
  EXPECT_TRUE(window_tracker->IsTabAuthFlowInProgressForTesting(active_tab));

  // Complete back to the SP URL.
  const GURL sp_acs_redirect_url = embedded_test_server()->GetURL(
      kTabUrl1Host, "/server-redirect?" + sp_url.spec());
  SubmitPostFormAndWait(active_tab, sp_acs_redirect_url, "SAMLResponse",
                        base::Base64Encode(kFakeSamlResponseXml));
  EXPECT_EQ(active_tab->GetLastCommittedURL(), sp_url);
  EXPECT_FALSE(window_tracker->HasTabAuthFlow(active_tab));
}

IN_PROC_BROWSER_TEST_P(OnTaskLockedSessionNavigationThrottleInteractiveUITest,
                       RejectSpoofedAndUnboundedSamlMarkers) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});

  const GURL sp_url =
      embedded_test_server()->GetURL(kTabUrl1Host, "/title1.html");
  CreateBackgroundTabAndWait(window_id, sp_url,
                             ::boca::LockedNavigationOptions::BLOCK_NAVIGATION);
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);
  WaitForUrlBlocklistUpdate();

  content::WebContents* const active_tab =
      tab_strip_model->GetActiveWebContents();
  auto* const window_tracker =
      LockedSessionWindowTrackerFactory::GetInstance()->GetForBrowserContext(
          profile());

  content::URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](content::URLLoaderInterceptor::RequestParams* params) {
        const GURL& url = params->url_request.url;
        if (url.GetPath() != "/server-redirect" &&
            url.GetHost() == kTabUrlRedirectHost) {
          content::URLLoaderInterceptor::WriteResponse(
              "chrome/test/data/title2.html", params->client.get());
          return true;
        }
        return false;
      }));

  // 1. Short or non-Base64 SAMLRequest query values must be blocked.
  const GURL short_saml_url = embedded_test_server()->GetURL(
      kTabUrl2Host, "/title2.html?SAMLRequest=short");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(boca_app_browser, short_saml_url));
  EXPECT_EQ(active_tab->GetLastCommittedURL(), sp_url);
  EXPECT_FALSE(window_tracker->HasTabAuthFlow(active_tab));

  const GURL invalid_b64_url = embedded_test_server()->GetURL(
      kTabUrl2Host,
      "/title2.html?SAMLRequest=!!!not-valid-base64-payload-at-all!!!");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(boca_app_browser, invalid_b64_url));
  EXPECT_EQ(active_tab->GetLastCommittedURL(), sp_url);
  EXPECT_FALSE(window_tracker->HasTabAuthFlow(active_tab));

  // 2. Stateless SAMLResponse POST without an active auth flow must be blocked.
  const GURL disallowed_acs_url =
      embedded_test_server()->GetURL(kTabUrl2Host, "/title2.html");
  SubmitPostFormAndWait(active_tab, disallowed_acs_url, "SAMLResponse",
                        base::Base64Encode(kFakeSamlResponseXml));
  EXPECT_EQ(active_tab->GetLastCommittedURL(), sp_url);
  EXPECT_FALSE(window_tracker->HasTabAuthFlow(active_tab));

  // 3. Short or invalid-Base64 SAMLRequest POST body must be blocked.
  SubmitPostFormAndWait(active_tab, disallowed_acs_url, "SAMLRequest",
                        base::Base64Encode("too-short"));
  EXPECT_EQ(active_tab->GetLastCommittedURL(), sp_url);
  EXPECT_FALSE(window_tracker->HasTabAuthFlow(active_tab));

  // 4. Extension-spawned uncommitted tab with valid SAMLRequest must be blocked
  // and closed.
  const GURL valid_saml_url = embedded_test_server()->GetURL(
      kTabUrlRedirectHost, "/sso?SAMLRequest=" + MakeEncodedSamlQueryPayload());
  NavigateParams new_tab_params(boca_app_browser, valid_saml_url,
                                ui::PAGE_TRANSITION_LINK);
  new_tab_params.disposition =
      ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  ui_test_utils::NavigateToURL(&new_tab_params);
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(tab_strip_model->count(), 2);
  EXPECT_FALSE(window_tracker->oauth_in_progress());

  // 5. In-tab auth flow must still block redirects to sensitive URLs (such as
  // Chrome Web Store) and enforce the hop cap, blocking further IdP hops
  // (including chained SAMLRequest attempts) once exhausted.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(boca_app_browser, valid_saml_url));
  EXPECT_EQ(active_tab->GetLastCommittedURL(), valid_saml_url);
  ASSERT_TRUE(window_tracker->IsTabAuthFlowInProgressForTesting(active_tab));

  const GURL cws_redirect_url = embedded_test_server()->GetURL(
      kTabUrlRedirectHost,
      "/server-redirect?" + extension_urls::GetNewWebstoreLaunchURL().spec());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(boca_app_browser, cws_redirect_url));
  EXPECT_EQ(active_tab->GetLastCommittedURL(), valid_saml_url);

  // Auth-completion markers pointing to an arbitrary disallowed non-participant
  // host must be blocked during an active in-tab flow.
  const GURL disallowed_saml_query_url = embedded_test_server()->GetURL(
      kTabUrl2Host,
      "/title2.html?SAMLResponse=" +
          base::EscapeQueryParamValue(base::Base64Encode(kFakeSamlResponseXml),
                                      /*use_plus=*/false));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(boca_app_browser,
                                           disallowed_saml_query_url));
  EXPECT_EQ(active_tab->GetLastCommittedURL(), valid_saml_url);

  SubmitPostFormAndWait(active_tab, disallowed_acs_url, "SAMLResponse",
                        base::Base64Encode(kFakeSamlResponseXml));
  EXPECT_EQ(active_tab->GetLastCommittedURL(), valid_saml_url);

  const GURL disallowed_oauth_complete_url = embedded_test_server()->GetURL(
      kTabUrl2Host, "/title2.html?code=123&state=456");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(boca_app_browser,
                                           disallowed_oauth_complete_url));
  EXPECT_EQ(active_tab->GetLastCommittedURL(), valid_saml_url);

  // An unrelated cross-domain 302 from the active IdP (e.g., an external
  // Help/Privacy redirect) must not promote the unrelated domain to
  // `auth_provider_url` or `participant_urls`.
  const GURL cross_domain_redirect_url = embedded_test_server()->GetURL(
      kTabUrlRedirectHost, "/server-redirect?" + disallowed_acs_url.spec());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(boca_app_browser,
                                           cross_domain_redirect_url));
  EXPECT_EQ(active_tab->GetLastCommittedURL(), disallowed_acs_url);

  const GURL cross_domain_followup_url =
      embedded_test_server()->GetURL(kTabUrl2Host, "/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(boca_app_browser,
                                           cross_domain_followup_url));
  EXPECT_EQ(active_tab->GetLastCommittedURL(), disallowed_acs_url);

  ASSERT_TRUE(ui_test_utils::NavigateToURL(boca_app_browser,
                                           disallowed_saml_query_url));
  EXPECT_EQ(active_tab->GetLastCommittedURL(), disallowed_acs_url);

  GURL last_allowed_url = valid_saml_url;
  // Exhaust the remaining per-tab hop budget and verify it is strictly bounded.
  static constexpr size_t kMaxExpectedHops = 20;
  size_t hops = 0;
  while (window_tracker->IsTabAuthFlowInProgressForTesting(active_tab)) {
    ASSERT_LT(hops, kMaxExpectedHops);
    const GURL hop_url = embedded_test_server()->GetURL(
        kTabUrlRedirectHost, "/step-" + base::NumberToString(hops++));
    ASSERT_TRUE(ui_test_utils::NavigateToURL(boca_app_browser, hop_url));
    EXPECT_EQ(active_tab->GetLastCommittedURL(), hop_url);
    last_allowed_url = hop_url;
  }
  EXPECT_GT(hops, 0u);

  const GURL over_limit_url =
      embedded_test_server()->GetURL(kTabUrlRedirectHost, "/over-limit");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(boca_app_browser, over_limit_url));
  EXPECT_EQ(active_tab->GetLastCommittedURL(), last_allowed_url);

  const GURL chained_saml_over_limit_url = embedded_test_server()->GetURL(
      kTabUrlRedirectHost,
      "/sso-again?SAMLRequest=" + MakeEncodedSamlQueryPayload());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(boca_app_browser,
                                           chained_saml_over_limit_url));
  EXPECT_EQ(active_tab->GetLastCommittedURL(), last_allowed_url);
}

IN_PROC_BROWSER_TEST_P(
    OnTaskLockedSessionNavigationThrottleInteractiveUITest,
    AllowInitialParentTabRedirectToSamlFlowThroughCompletion) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});

  content::URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](content::URLLoaderInterceptor::RequestParams* params) {
        const GURL& url = params->url_request.url;
        if (url.GetPath() != "/server-redirect" &&
            (url.GetHost() == kTabUrlRedirectHost ||
             url.GetPath() == "/saml/acs")) {
          content::URLLoaderInterceptor::WriteResponse(
              "chrome/test/data/title2.html", params->client.get());
          return true;
        }
        return false;
      }));

  // Simulate a teacher-pushed curriculum URL that immediately 302-redirects to
  // a SAML IdP during initial background tab creation (while the navigation
  // throttle is temporarily disabled).
  const GURL saml_idp_url = embedded_test_server()->GetURL(
      kTabUrlRedirectHost, "/sso?SAMLRequest=" + MakeEncodedSamlQueryPayload());
  const GURL teacher_pushed_url = embedded_test_server()->GetURL(
      kTabUrl1Host,
      "/server-redirect?" + base::EscapeQueryParamValue(saml_idp_url.spec(),
                                                        /*use_plus=*/false));
  content::TestNavigationObserver navigation_observer(saml_idp_url);
  navigation_observer.StartWatchingNewWebContents();
  system_web_app_manager()->CreateBackgroundTabWithUrl(
      window_id, teacher_pushed_url,
      ::boca::LockedNavigationOptions::DOMAIN_NAVIGATION);
  navigation_observer.Wait();
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);
  WaitForUrlBlocklistUpdate();

  content::WebContents* const active_tab =
      tab_strip_model->GetActiveWebContents();
  ASSERT_EQ(active_tab->GetLastCommittedURL(), saml_idp_url);
  auto* const window_tracker =
      LockedSessionWindowTrackerFactory::GetInstance()->GetForBrowserContext(
          profile());

  // Submitting credentials on the IdP lazily initializes the tab's auth flow
  // from the initial redirect chain and proceeds.
  const GURL idp_login_url =
      embedded_test_server()->GetURL(kTabUrlRedirectHost, "/login");
  SubmitPostFormAndWait(active_tab, idp_login_url, "username", "student1");
  EXPECT_EQ(active_tab->GetLastCommittedURL(), idp_login_url);
  EXPECT_TRUE(window_tracker->IsTabAuthFlowInProgressForTesting(active_tab));

  // Completing SAML back to the SP clears the auth flow.
  const GURL sp_acs_url =
      embedded_test_server()->GetURL(kTabUrl1Host, "/saml/acs");
  SubmitPostFormAndWait(active_tab, sp_acs_url, "SAMLResponse",
                        base::Base64Encode(kFakeSamlResponseXml));
  EXPECT_EQ(active_tab->GetLastCommittedURL(), sp_acs_url);
  EXPECT_FALSE(window_tracker->HasTabAuthFlow(active_tab));
}

IN_PROC_BROWSER_TEST_P(
    OnTaskLockedSessionNavigationThrottleInteractiveUITest,
    AllowInTabAuthFlowWhenStartRedirectsToSiblingSubdomainLogin) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});

  const GURL sp_url =
      embedded_test_server()->GetURL(kTabUrl1Host, "/title1.html");
  CreateBackgroundTabAndWait(window_id, sp_url,
                             ::boca::LockedNavigationOptions::BLOCK_NAVIGATION);
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);
  WaitForUrlBlocklistUpdate();

  content::WebContents* const active_tab =
      tab_strip_model->GetActiveWebContents();
  auto* const window_tracker =
      LockedSessionWindowTrackerFactory::GetInstance()->GetForBrowserContext(
          profile());

  static constexpr char kBrokerHost[] = "broker.unilogin.test";
  static constexpr char kLoginSubdomainHost[] = "login.unilogin.test";

  const GURL sibling_login_url =
      embedded_test_server()->GetURL(kLoginSubdomainHost, "/signin");
  const GURL sibling_submit_url =
      embedded_test_server()->GetURL(kLoginSubdomainHost, "/authenticate");
  const GURL sp_acs_url =
      embedded_test_server()->GetURL(kTabUrl1Host, "/saml/acs");

  // Host a broker `/auth` endpoint that immediately 302-redirects to a plain
  // sibling-subdomain login page without auth-start query parameters.
  net::test_server::EmbeddedTestServer broker_redirect_server;
  broker_redirect_server.RegisterRequestHandler(base::BindLambdaForTesting(
      [&](const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        if (request.GetURL().GetPath() == "/auth") {
          auto response =
              std::make_unique<net::test_server::BasicHttpResponse>();
          response->set_code(net::HTTP_FOUND);
          response->AddCustomHeader("Location", sibling_login_url.spec());
          return response;
        }
        return nullptr;
      }));
  ASSERT_TRUE(broker_redirect_server.Start());

  const GURL broker_auth_url = broker_redirect_server.GetURL(
      kBrokerHost, "/auth?client_id=app&response_type=code");
  const GURL broker_acs_url =
      broker_redirect_server.GetURL(kBrokerHost, "/broker/acs");

  content::URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](content::URLLoaderInterceptor::RequestParams* params) {
        const GURL& url = params->url_request.url;
        if (url.GetPath() != "/auth" &&
            (url.GetHost() == kLoginSubdomainHost ||
             url.GetHost() == kBrokerHost || url.GetPath() == "/saml/acs")) {
          content::URLLoaderInterceptor::WriteResponse(
              "chrome/test/data/title2.html", params->client.get());
          return true;
        }
        return false;
      }));

  // Step 1: In-tab auth starts on `broker.unilogin.test` with OAuth params and
  // immediately 302-redirects to a sibling subdomain login page without
  // auth-start query parameters.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(boca_app_browser, broker_auth_url));
  EXPECT_EQ(active_tab->GetLastCommittedURL(), sibling_login_url);
  EXPECT_TRUE(window_tracker->IsTabAuthFlowInProgressForTesting(active_tab));

  // Step 2: Submitting credentials on the redirected sibling subdomain login
  // page must proceed.
  SubmitPostFormAndWait(active_tab, sibling_submit_url, "username", "student1");
  EXPECT_EQ(active_tab->GetLastCommittedURL(), sibling_submit_url);
  EXPECT_TRUE(window_tracker->IsTabAuthFlowInProgressForTesting(active_tab));

  // Step 3: Returning a SAMLResponse to the previously visited broker
  // participant must proceed.
  SubmitPostFormAndWait(active_tab, broker_acs_url, "SAMLResponse",
                        base::Base64Encode(kFakeSamlResponseXml));
  EXPECT_EQ(active_tab->GetLastCommittedURL(), broker_acs_url);
  EXPECT_TRUE(window_tracker->IsTabAuthFlowInProgressForTesting(active_tab));

  // Step 4: Completing back to the SP clears the auth flow.
  SubmitPostFormAndWait(active_tab, sp_acs_url, "SAMLResponse",
                        base::Base64Encode(kFakeSamlResponseXml));
  EXPECT_EQ(active_tab->GetLastCommittedURL(), sp_acs_url);
  EXPECT_FALSE(window_tracker->HasTabAuthFlow(active_tab));
}

class OnTaskLockedSessionNavigationThrottleWorkspaceNavigationInteractiveUITest
    : public OnTaskLockedSessionNavigationThrottleInteractiveUITestBase {
 protected:
  // Override the embedded test server accessor so we use the HTTPS server that
  // we set up for the test.
  net::EmbeddedTestServer* embedded_test_server() { return &https_server_; }

  void SetUpOnMainThread() override {
    OnTaskLockedSessionNavigationThrottleInteractiveUITestBase::
        SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    embedded_test_server()->AddDefaultHandlers(GetChromeTestDataDir());
    embedded_test_server()->SetSSLConfig(
        net::test_server::EmbeddedTestServer::CERT_OK);
    ASSERT_TRUE(embedded_test_server()->Start());
  }

 private:
  // In order to prevent HTTPS redirects with workspace URL navigation, we set
  // up a test server that supports SSL.
  net::EmbeddedTestServer https_server_{
      net::test_server::EmbeddedTestServer::TYPE_HTTPS};
};

IN_PROC_BROWSER_TEST_P(
    OnTaskLockedSessionNavigationThrottleWorkspaceNavigationInteractiveUITest,
    AllowAndBlockUrlsForWorkspaceNavRestriction) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});

  // Spawn tab for testing purposes.
  CreateBackgroundTabAndWait(
      window_id, embedded_test_server()->GetURL(kTabGoogleHost, "/"),
      ::boca::LockedNavigationOptions::WORKSPACE_NAVIGATION);
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);
  WaitForUrlBlocklistUpdate();

  // Navigate to URLs that should be allowed to go through.
  const GURL google_docs_url =
      embedded_test_server()->GetURL(kTabGoogleDocsHost, "/some-doc");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(boca_app_browser, google_docs_url));
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            google_docs_url);
  WaitForUrlBlocklistUpdate();

  const GURL google_search_url =
      embedded_test_server()->GetURL(kTabGoogleHost, "/search?q=test");
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(boca_app_browser, google_search_url));
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            google_search_url);
  WaitForUrlBlocklistUpdate();
  VerifyUrlBlockedToastShown(/*toast_was_shown=*/false);

  // Navigate to URLs that should be blocked.
  const GURL different_domain_url =
      embedded_test_server()->GetURL(kTabUrl2Host, "/");
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(boca_app_browser, different_domain_url));
  EXPECT_NE(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            different_domain_url);
  VerifyUrlBlockedToastShown(/*toast_was_shown=*/true);
}

IN_PROC_BROWSER_TEST_P(
    OnTaskLockedSessionNavigationThrottleWorkspaceNavigationInteractiveUITest,
    AllowAndBlockUrlsForWorkspaceNavRestrictionOnNewTab) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});

  // Spawn tab for testing purposes.
  CreateBackgroundTabAndWait(
      window_id, embedded_test_server()->GetURL(kTabGoogleHost, "/"),
      ::boca::LockedNavigationOptions::WORKSPACE_NAVIGATION);
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);
  WaitForUrlBlocklistUpdate();

  // Spawn child tab to simulate opening a new link.
  const GURL google_docs_url =
      embedded_test_server()->GetURL(kTabGoogleDocsHost, "/some-doc");
  SpawnChildTabWithURL(boca_app_browser, google_docs_url);
  content::RunAllTasksUntilIdle();
  ASSERT_EQ(tab_strip_model->count(), 3);
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            google_docs_url);
  WaitForUrlBlocklistUpdate();
  VerifyUrlBlockedToastShown(/*toast_was_shown=*/false);

  // Verify we cannot navigate to other URLs.
  const GURL different_domain_url =
      embedded_test_server()->GetURL(kTabUrl2Host, "/");
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(boca_app_browser, different_domain_url));
  EXPECT_NE(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            different_domain_url);
  VerifyUrlBlockedToastShown(/*toast_was_shown=*/true);
}

IN_PROC_BROWSER_TEST_P(
    OnTaskLockedSessionNavigationThrottleWorkspaceNavigationInteractiveUITest,
    BlockWorkspaceUrlsForOtherNavRestriction) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});

  // Spawn tab for testing purposes.
  CreateBackgroundTabAndWait(
      window_id, embedded_test_server()->GetURL(kTabUrl1Host, "/"),
      ::boca::LockedNavigationOptions::DOMAIN_NAVIGATION);
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);
  WaitForUrlBlocklistUpdate();

  // Verify sub-domains are allowed.
  const GURL url_1_front_subdomain =
      embedded_test_server()->GetURL(kTabUrl1FrontSubDomainHost, "/");
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(boca_app_browser, url_1_front_subdomain));
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            url_1_front_subdomain);
  WaitForUrlBlocklistUpdate();
  VerifyUrlBlockedToastShown(/*toast_was_shown=*/false);

  // Verify workspace URL navigations are blocked.
  const GURL google_docs_url =
      embedded_test_server()->GetURL(kTabGoogleDocsHost, "/some-doc");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(boca_app_browser, google_docs_url));
  EXPECT_NE(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            google_docs_url);

  const GURL google_url = embedded_test_server()->GetURL(kTabGoogleHost, "/");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(boca_app_browser, google_url));
  EXPECT_NE(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            google_url);
  VerifyUrlBlockedToastShown(/*toast_was_shown=*/true);
}

IN_PROC_BROWSER_TEST_P(
    OnTaskLockedSessionNavigationThrottleWorkspaceNavigationInteractiveUITest,
    BlockRedirectsCreatedAsSeparateNavigationRequests) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});

  // Spawn tab for testing purposes.
  CreateBackgroundTabAndWait(
      window_id, embedded_test_server()->GetURL(kTabUrl1Host, "/"),
      ::boca::LockedNavigationOptions::LIMITED_NAVIGATION);
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);
  WaitForUrlBlocklistUpdate();

  // Simulate URL redirect as a separate navigation request.
  const GURL google_redirect_url = embedded_test_server()->GetURL(
      kTabGoogleHost, "/url?q=https://www.foo.com");
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(boca_app_browser, google_redirect_url));
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            google_redirect_url);

  const GURL url_1 = embedded_test_server()->GetURL(kTabUrl1Host, "/");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(boca_app_browser, url_1));
  EXPECT_NE(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            url_1);
  VerifyUrlBlockedToastShown(/*toast_was_shown=*/true);
}

IN_PROC_BROWSER_TEST_P(
    OnTaskLockedSessionNavigationThrottleWorkspaceNavigationInteractiveUITest,
    AllowOneLevelDeepNavigationWithGoogleCaptcha) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});

  // Spawn tab for testing purposes.
  CreateBackgroundTabAndWait(
      window_id, embedded_test_server()->GetURL(kTabUrl1Host, "/"),
      ::boca::LockedNavigationOptions::LIMITED_NAVIGATION);
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);
  WaitForUrlBlocklistUpdate();

  // Navigate to Google search and simulate Captcha redirect.
  const GURL google_search_url =
      embedded_test_server()->GetURL(kTabGoogleHost, "/search?q=test");
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(boca_app_browser, google_search_url));
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            google_search_url);

  const GURL google_captcha_url =
      embedded_test_server()->GetURL(kTabGoogleHost, "/sorry/index");
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(boca_app_browser, google_captcha_url));
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            google_captcha_url);
  VerifyUrlBlockedToastShown(/*toast_was_shown=*/false);
}

INSTANTIATE_TEST_SUITE_P(All,
                         OnTaskLockedSessionNavigationThrottleInteractiveUITest,
                         testing::Bool());

INSTANTIATE_TEST_SUITE_P(
    All,
    OnTaskLockedSessionNavigationThrottleWorkspaceNavigationInteractiveUITest,
    testing::Bool());

}  // namespace
}  // namespace ash
