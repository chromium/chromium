// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_writer.h"
#include "base/location.h"
#include "base/metrics/statistics_recorder.h"
#include "base/notreached.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/escape.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/bind_post_task.h"
#include "base/task/current_thread.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/test/test_mock_time_task_runner.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/autofill/personal_data_manager_factory.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/chrome_content_browser_client.h"
#include "chrome/browser/content_settings/cookie_settings_factory.h"
#include "chrome/browser/extensions/api/identity/web_auth_flow.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_init_params.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/signin/account_consistency_mode_manager.h"
#include "chrome/browser/signin/account_preview_service_factory.h"
#include "chrome/browser/signin/account_reconcilor_factory.h"
#include "chrome/browser/signin/chrome_device_id_helper.h"
#include "chrome/browser/signin/chrome_signin_client_test_util.h"
#include "chrome/browser/signin/chrome_signin_helper.h"
#include "chrome/browser/signin/dice_response_handler.h"
#include "chrome/browser/signin/dice_response_handler_factory.h"
#include "chrome/browser/signin/dice_tab_helper.h"
#include "chrome/browser/signin/dice_web_signin_interceptor.h"
#include "chrome/browser/signin/dice_web_signin_interceptor_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/signin_ui_util.h"
#include "chrome/browser/signin/signin_util.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/sync/user_event_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/signin/signin_view_controller.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/browser/ui/views/profiles/dice_web_signin_interception_bubble_view.h"
#include "chrome/browser/ui/webui/signin/history_sync_optin_service.h"
#include "chrome/browser/ui/webui/signin/history_sync_optin_service_factory.h"
#include "chrome/browser/ui/webui/signin/login_ui_test_utils.h"
#include "chrome/browser/ui/webui/signin/signin_ui_error.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/url_constants.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/user_education/interactive_feature_promo_test.h"
#include "components/autofill/core/browser/data_manager/personal_data_manager.h"
#include "components/content_settings/core/browser/cookie_settings.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/embedder_support/user_agent_utils.h"
#include "components/feature_engagement/public/feature_list.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/prefs/pref_service.h"
#include "components/search/ntp_features.h"
#include "components/signin/core/browser/account_reconcilor.h"
#include "components/signin/core/browser/dice_header_helper.h"
#include "components/signin/core/browser/signin_header_helper.h"
#include "components/signin/public/base/account_consistency_method.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/base/signin_client.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/base/signin_pref_names.h"
#include "components/signin/public/base/signin_prefs.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/browser/account_preview/test_account_preview_service.h"
#include "components/signin/public/identity_manager/account_capabilities_test_mutator.h"
#include "components/signin/public/identity_manager/accounts_in_cookie_jar_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/signin/public/identity_manager/primary_account_mutator.h"
#include "components/sync/base/pref_names.h"
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/service/sync_prefs.h"
#include "components/sync/service/sync_service.h"
#include "components/sync/service/sync_user_settings.h"
#include "components/sync_user_events/user_event_service.h"
#include "components/user_education/views/help_bubble_view.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_launcher.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_utils.h"
#include "google_apis/gaia/gaia_constants.h"
#include "google_apis/gaia/gaia_id.h"
#include "google_apis/gaia/gaia_switches.h"
#include "google_apis/gaia/gaia_urls.h"
#include "net/base/features.h"
#include "net/dns/mock_host_resolver.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "net/test/embedded_test_server/request_handler_util.h"
#include "services/network/public/cpp/resource_request.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/loader/url_loader_throttle.h"
#include "ui/base/interaction/state_observer.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "url/gurl.h"

#if BUILDFLAG(ENABLE_BOUND_SESSION_CREDENTIALS)
#include "components/signin/public/identity_manager/access_token_fetcher.h"
#include "components/signin/public/identity_manager/access_token_info.h"
#include "crypto/scoped_fake_unexportable_key_provider.h"
#include "crypto/sign.h"
#endif  // BUILDFLAG(ENABLE_BOUND_SESSION_CREDENTIALS)

using net::test_server::BasicHttpResponse;
using net::test_server::HttpRequest;
using net::test_server::HttpResponse;
using signin::AccountConsistencyMethod;

namespace {

constexpr int kAccountReconcilorDelayMs = 10;

enum SignoutType {
  kSignoutTypeFirst = 0,

  kAllAccounts = 0,       // Sign out from all accounts.
  kMainAccount = 1,       // Sign out from main account only.
  kSecondaryAccount = 2,  // Sign out from secondary account only.

  kSignoutTypeLast
};

const char kAuthorizationCode[] = "authorization_code";
const char kBoundTokenRegistrationJwt[] = "bound_token_registration_jwt";
const char kDiceResponseHeader[] = "X-Chrome-ID-Consistency-Response";
const char kChromeSyncEndpointURL[] = "/signin/chrome/sync";
const char kEnableSyncURL[] = "/enable_sync";
const char kGoogleSignoutResponseHeader[] = "Google-Accounts-SignOut";
const char kMainGmailEmail[] = "main_email@gmail.com";
const char kNoDiceRequestHeader[] = "NoDiceHeader";
const char kOAuth2TokenExchangeURL[] = "/oauth2/v4/token";
const char kOAuth2TokenRevokeURL[] = "/o/oauth2/revoke";
const char kSecondaryEmail[] = "secondary_email@example.com";
const char kSigninURL[] = "/signin";
const char kSyncDuringOAuthOutageURL[] = "/sync/outage";
const char kSignoutURL[] = "/signout";
const char kAddAccountURL[] = "/AddSession";
constexpr char kBlankPageURL[] = "/blank";

// Test response that does not complete synchronously. It must be unblocked by
// calling the completion closure.
class BlockedHttpResponse : public net::test_server::BasicHttpResponse {
 public:
  explicit BlockedHttpResponse(
      base::OnceCallback<void(base::OnceClosure)> callback)
      : callback_(std::move(callback)) {}

  void SendResponse(
      base::WeakPtr<net::test_server::HttpResponseDelegate> delegate) override {
    // Called on the IO thread to unblock the response.
    base::OnceClosure unblock_response =
        base::BindOnce(&BlockedHttpResponse::SendResponseInternal,
                       weak_factory_.GetWeakPtr(), delegate);
    // Bind the callback to the current sequence to ensure invoking `Run()` from
    // any thread will run the callback on the current sequence.
    base::OnceClosure unblock_from_any_thread =
        base::BindPostTaskToCurrentDefault(std::move(unblock_response));
    // Pass |unblock_any_thread| to the caller on the UI thread.
    content::GetUIThreadTaskRunner({})->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback_),
                                  std::move(unblock_from_any_thread)));
  }

 private:
  void SendResponseInternal(
      base::WeakPtr<net::test_server::HttpResponseDelegate> delegate) {
    if (delegate) {
      BasicHttpResponse::SendResponse(delegate);
    }
  }
  base::OnceCallback<void(base::OnceClosure)> callback_;

  base::WeakPtrFactory<BlockedHttpResponse> weak_factory_{this};
};

void AddCanShowHistorySyncOptInsWithoutMinorModeCapability(
    signin::IdentityManager* identity_manager) {
  CoreAccountInfo core_account_info =
      identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  AccountInfo account_info =
      identity_manager->FindExtendedAccountInfo(core_account_info);

  // Triggers immediate drawing of sync-consent button. Without that, screens
  // would be delayed to give chances for capabilities to load and then
  // present minor-safe screen; but the sync button is present on the screen
  // for the duration of that load (just invisible and not clickable), which
  // is difficult to be expressed in those tests without examining CSS.
  AccountCapabilitiesTestMutator mutator(&account_info);
  mutator.set_can_show_history_sync_opt_ins_without_minor_mode_restrictions(
      true);
  signin::UpdateAccountInfoForAccount(identity_manager, account_info);
}

namespace FakeGaia {

// Handler for a blank Gaia page with no Dice headers.
std::unique_ptr<HttpResponse> HandleBlankPageURL(const HttpRequest& request) {
  if (!net::test_server::ShouldHandle(request, kBlankPageURL)) {
    return nullptr;
  }

  auto http_response = std::make_unique<BasicHttpResponse>();
  http_response->set_content_type("text/html");
  http_response->set_content("<html><body></body></html>");
  http_response->AddCustomHeader("Cache-Control", "no-store");
  return std::move(http_response);
}

// Handler for the signin page on the embedded test server.
// The response has the content of the Dice request header in its body, and has
// the Dice response header.
// Handles both the "Chrome Sync" endpoint and the old endpoint.
std::unique_ptr<HttpResponse> HandleSigninURL(
    const std::string& main_email,
    const base::RepeatingCallback<void(const std::string&)>& callback,
    const HttpRequest& request) {
  if (!net::test_server::ShouldHandle(request, kSigninURL) &&
      !net::test_server::ShouldHandle(request, kChromeSyncEndpointURL) &&
      !net::test_server::ShouldHandle(request, kAddAccountURL)) {
    return nullptr;
  }

  // Extract Dice request header.
  std::string header_value = kNoDiceRequestHeader;
  auto it = request.headers.find(signin::kDiceRequestHeader);
  if (it != request.headers.end()) {
    header_value = it->second;
  }

  content::GetUIThreadTaskRunner({})->PostTask(
      FROM_HERE, base::BindOnce(callback, header_value));

  // Add the SIGNIN dice header.
  std::unique_ptr<BasicHttpResponse> http_response(new BasicHttpResponse);
  if (header_value != kNoDiceRequestHeader) {
    GURL url = request.GetURL();
    std::string_view query = url.query();
    bool is_outage = (query.find("outage=true") != std::string::npos);

    std::string header_value_to_add;
    if (is_outage) {
      header_value_to_add = base::StringPrintf(
          "action=SIGNIN,authuser=1,id=%s,email=%s,no_authorization_code=true",
          signin::GetTestGaiaIdForEmail(main_email).ToString().c_str(),
          main_email.c_str());
    } else {
      header_value_to_add = base::StringPrintf(
          "action=SIGNIN,authuser=1,id=%s,email=%s,authorization_code=%s,"
          "eligible_for_token_binding=ES256 RS256",
          signin::GetTestGaiaIdForEmail(main_email).ToString().c_str(),
          main_email.c_str(), kAuthorizationCode);
    }
    http_response->AddCustomHeader(kDiceResponseHeader, header_value_to_add);
    // Like Gaia, set the Gaia cookies on sign-in. SameSite=None allows cookies
    // to be set when loaded in a cross-site iframe.
    http_response->AddCustomHeader(
        "Set-Cookie",
        "SAPISID=fake; Path=/; Secure; SameSite=None; Max-Age=86400");
  }

  // When hitting the Chrome Sync endpoint, redirect to kEnableSyncURL, which
  // adds the ENABLE_SYNC dice header.
  if (net::test_server::ShouldHandle(request, kChromeSyncEndpointURL)) {
    http_response->set_code(net::HTTP_FOUND);  // 302 redirect.
    http_response->AddCustomHeader("location", kEnableSyncURL);
  }

  http_response->AddCustomHeader("Cache-Control", "no-store");
  return std::move(http_response);
}

// Handler for the Gaia endpoint adding the ENABLE_SYNC dice header.
std::unique_ptr<HttpResponse> HandleEnableSyncURL(
    const std::string& main_email,
    const base::RepeatingCallback<void(base::OnceClosure)>& callback,
    const HttpRequest& request) {
  if (!net::test_server::ShouldHandle(request, kEnableSyncURL)) {
    return nullptr;
  }

  std::unique_ptr<BlockedHttpResponse> http_response =
      std::make_unique<BlockedHttpResponse>(callback);
  http_response->AddCustomHeader(
      kDiceResponseHeader,
      base::StringPrintf(
          "action=ENABLE_SYNC,authuser=1,id=%s,email=%s",
          signin::GetTestGaiaIdForEmail(main_email).ToString().c_str(),
          main_email.c_str()));
  http_response->AddCustomHeader("Cache-Control", "no-store");
  return std::move(http_response);
}

std::unique_ptr<HttpResponse> HandleEnableSyncDuringOAuthOutage(
    const std::string& main_email,
    const HttpRequest& request) {
  if (!net::test_server::ShouldHandle(request, kSyncDuringOAuthOutageURL)) {
    return nullptr;
  }

  auto http_response = std::make_unique<BasicHttpResponse>();
  http_response->AddCustomHeader(
      kDiceResponseHeader,
      base::StringPrintf(
          "action=ENABLE_SYNC,authuser=1,id=%s,email=%s",
          signin::GetTestGaiaIdForEmail(main_email).ToString().c_str(),
          main_email.c_str()));
  http_response->AddCustomHeader("Cache-Control", "no-store");
  return std::move(http_response);
}

// Handler for the signout page on the embedded test server.
// Responds with a Google-Accounts-SignOut header for the main account, the
// secondary account, or both (depending on the SignoutType, which is encoded in
// the query string).
std::unique_ptr<HttpResponse> HandleSignoutURL(
    const std::string& main_email,
    const base::RepeatingClosure& callback,
    const HttpRequest& request) {
  if (!net::test_server::ShouldHandle(request, kSignoutURL)) {
    return nullptr;
  }

  content::GetUIThreadTaskRunner({})->PostTask(FROM_HERE, callback);

  // Build signout header.
  int query_value;
  EXPECT_TRUE(base::StringToInt(request.GetURL().GetQuery(), &query_value));
  SignoutType signout_type = static_cast<SignoutType>(query_value);
  EXPECT_GE(signout_type, kSignoutTypeFirst);
  EXPECT_LT(signout_type, kSignoutTypeLast);
  std::string signout_header_value;
  if (signout_type == kAllAccounts || signout_type == kMainAccount) {
    GaiaId main_gaia_id = signin::GetTestGaiaIdForEmail(main_email);
    signout_header_value =
        base::StringPrintf("email=\"%s\", obfuscatedid=\"%s\", sessionindex=1",
                           main_email.c_str(), main_gaia_id.ToString().c_str());
  }
  if (signout_type == kAllAccounts || signout_type == kSecondaryAccount) {
    if (!signout_header_value.empty()) {
      signout_header_value += ", ";
    }
    GaiaId secondary_gaia_id = signin::GetTestGaiaIdForEmail(kSecondaryEmail);
    signout_header_value += base::StringPrintf(
        "email=\"%s\", obfuscatedid=\"%s\", sessionindex=2", kSecondaryEmail,
        secondary_gaia_id.ToString().c_str());
  }

  std::unique_ptr<BasicHttpResponse> http_response(new BasicHttpResponse);
  http_response->AddCustomHeader(kGoogleSignoutResponseHeader,
                                 signout_header_value);
  http_response->AddCustomHeader("Cache-Control", "no-store");
  return std::move(http_response);
}

// Handler for OAuth2 token exchange.
// Checks that the request is well formatted and returns a refresh token in a
// JSON dictionary.
std::unique_ptr<HttpResponse> HandleOAuth2TokenExchangeURL(
    const base::RepeatingCallback<void(base::OnceClosure)>& callback,
    const HttpRequest& request) {
  if (!net::test_server::ShouldHandle(request, kOAuth2TokenExchangeURL)) {
    return nullptr;
  }

  // Check that the authorization code is somewhere in the request body.
  if (!request.has_content) {
    return nullptr;
  }
  if (request.content.find(kAuthorizationCode) == std::string::npos) {
    return nullptr;
  }

  std::unique_ptr<BlockedHttpResponse> http_response =
      std::make_unique<BlockedHttpResponse>(callback);

  base::DictValue response = base::DictValue()
                                 .Set("access_token", "access_token")
                                 .Set("refresh_token", "new_refresh_token")
                                 .Set("expires_in", 9999);

  // If the request contains binding registration token, include successful
  // binding result in the response and verify that the client passed the
  // version information in the headers.
  if (request.content.find(kBoundTokenRegistrationJwt) != std::string::npos) {
    response.Set("refresh_token_type", "bound_to_key");
    std::optional<std::string> version_header_value;
    std::optional<std::string> platform_header_value;
    if (auto it = request.headers.find("Sec-CH-UA-Full-Version-List");
        it != request.headers.end()) {
      version_header_value = it->second;
    }
    if (auto it = request.headers.find("Sec-CH-UA-Platform");
        it != request.headers.end()) {
      platform_header_value = it->second;
    }
    auto ua_metadata = embedder_support::GetUserAgentMetadata();
    EXPECT_EQ(version_header_value,
              ua_metadata.SerializeBrandFullVersionList());
    EXPECT_EQ(platform_header_value, "\"" + ua_metadata.platform + "\"");
  }

  http_response->set_content(*base::WriteJson(response));
  http_response->set_content_type("text/plain");
  http_response->AddCustomHeader("Cache-Control", "no-store");
  return std::move(http_response);
}

// Handler for OAuth2 token revocation.
std::unique_ptr<HttpResponse> HandleOAuth2TokenRevokeURL(
    const base::RepeatingClosure& callback,
    const HttpRequest& request) {
  if (!net::test_server::ShouldHandle(request, kOAuth2TokenRevokeURL)) {
    return nullptr;
  }

  content::GetUIThreadTaskRunner({})->PostTask(FROM_HERE, callback);

  std::unique_ptr<BasicHttpResponse> http_response(new BasicHttpResponse);
  http_response->AddCustomHeader("Cache-Control", "no-store");
  return std::move(http_response);
}

// Handler for ServiceLogin on the embedded test server.
// Calls the callback with the dice request header, or kNoDiceRequestHeader if
// there is no Dice header.
std::unique_ptr<HttpResponse> HandleChromeSigninEmbeddedURL(
    const base::RepeatingCallback<void(const std::string&)>& callback,
    const HttpRequest& request) {
  if (!net::test_server::ShouldHandle(request, "/embedded/setup/windows")) {
    return nullptr;
  }

  std::string dice_request_header(kNoDiceRequestHeader);
  auto it = request.headers.find(signin::kDiceRequestHeader);
  if (it != request.headers.end()) {
    dice_request_header = it->second;
  }
  content::GetUIThreadTaskRunner({})->PostTask(
      FROM_HERE, base::BindOnce(callback, dice_request_header));

  std::unique_ptr<BasicHttpResponse> http_response(new BasicHttpResponse);
  http_response->AddCustomHeader("Cache-Control", "no-store");
  return std::move(http_response);
}

}  // namespace FakeGaia

}  // namespace

class DiceBrowserTest : public InProcessBrowserTest,
                        public AccountReconcilor::Observer,
                        public signin::IdentityManager::Observer {
 public:
  DiceBrowserTest(const DiceBrowserTest&) = delete;
  DiceBrowserTest& operator=(const DiceBrowserTest&) = delete;

 protected:
  ~DiceBrowserTest() override = default;

  explicit DiceBrowserTest(const std::string& main_email = kMainGmailEmail)
      : main_email_(main_email),
        https_server_(net::EmbeddedTestServer::TYPE_HTTPS),
        enable_sync_requested_(false),
        signout_requested_(false),
        token_requested_(false),
        refresh_token_available_(false),
        token_revoked_notification_count_(0),
        token_revoked_count_(0),
        reconcilor_blocked_count_(0),
        reconcilor_unblocked_count_(0),
        reconcilor_started_count_(0) {
    https_server_.RegisterDefaultHandler(
        base::BindRepeating(&FakeGaia::HandleBlankPageURL));
    https_server_.RegisterDefaultHandler(base::BindRepeating(
        &FakeGaia::HandleSigninURL, main_email_,
        base::BindRepeating(&DiceBrowserTest::OnSigninRequest,
                            base::Unretained(this))));
    https_server_.RegisterDefaultHandler(base::BindRepeating(
        &FakeGaia::HandleEnableSyncURL, main_email_,
        base::BindRepeating(&DiceBrowserTest::OnEnableSyncRequest,
                            base::Unretained(this))));
    https_server_.RegisterDefaultHandler(base::BindRepeating(
        &FakeGaia::HandleEnableSyncDuringOAuthOutage, main_email_));
    https_server_.RegisterDefaultHandler(base::BindRepeating(
        &FakeGaia::HandleSignoutURL, main_email_,
        base::BindRepeating(&DiceBrowserTest::OnSignoutRequest,
                            base::Unretained(this))));
    https_server_.RegisterDefaultHandler(base::BindRepeating(
        &FakeGaia::HandleOAuth2TokenExchangeURL,
        base::BindRepeating(&DiceBrowserTest::OnTokenExchangeRequest,
                            base::Unretained(this))));
    https_server_.RegisterDefaultHandler(base::BindRepeating(
        &FakeGaia::HandleOAuth2TokenRevokeURL,
        base::BindRepeating(&DiceBrowserTest::OnTokenRevocationRequest,
                            base::Unretained(this))));
    https_server_.RegisterDefaultHandler(base::BindRepeating(
        &FakeGaia::HandleChromeSigninEmbeddedURL,
        base::BindRepeating(&DiceBrowserTest::OnChromeSigninEmbeddedRequest,
                            base::Unretained(this))));
    signin::SetDiceAccountReconcilorBlockDelayForTesting(
        kAccountReconcilorDelayMs);
  }

  // Navigates to the given path on the test server.
  void NavigateToURL(const std::string& path) {
    ASSERT_TRUE(
        ui_test_utils::NavigateToURL(browser(), https_server_.GetURL(path)));
  }

  // Returns the identity manager.
  signin::IdentityManager* GetIdentityManager() {
    return IdentityManagerFactory::GetForProfile(browser()->GetProfile());
  }

  // Returns the account ID associated with |main_email_| and its associated
  // gaia ID.
  CoreAccountId GetMainAccountID() {
    return GetIdentityManager()->PickAccountIdForAccount(
        signin::GetTestGaiaIdForEmail(main_email_), main_email_);
  }

  // Returns the account ID associated with kSecondaryEmail and its associated
  // gaia ID.
  CoreAccountId GetSecondaryAccountID() {
    return GetIdentityManager()->PickAccountIdForAccount(
        signin::GetTestGaiaIdForEmail(kSecondaryEmail), kSecondaryEmail);
  }

  std::string GetDeviceId() {
    return GetSigninScopedDeviceIdForProfile(browser()->GetProfile());
  }

  // Signin with a main account and add token for a secondary account.
  void SetupSignedInAccounts() {
    // Signin main account.
    AccountInfo primary_account_info = signin::MakePrimaryAccountAvailable(
        GetIdentityManager(), main_email_, signin::ConsentLevel::kSignin);
    ASSERT_TRUE(
        GetIdentityManager()->HasAccountWithRefreshToken(GetMainAccountID()));
    ASSERT_FALSE(
        GetIdentityManager()->HasAccountWithRefreshTokenInPersistentErrorState(
            GetMainAccountID()));
    ASSERT_EQ(GetMainAccountID(), GetIdentityManager()->GetPrimaryAccountId(
                                      signin::ConsentLevel::kSignin));

    // Add a token for a secondary account.
    AccountInfo secondary_account_info =
        signin::MakeAccountAvailable(GetIdentityManager(), kSecondaryEmail);
    ASSERT_TRUE(GetIdentityManager()->HasAccountWithRefreshToken(
        secondary_account_info.GetAccountId()));
    ASSERT_FALSE(
        GetIdentityManager()->HasAccountWithRefreshTokenInPersistentErrorState(
            secondary_account_info.GetAccountId()));
  }

  // Navigate to a Gaia URL setting the Google-Accounts-SignOut header.
  void SignOutWithDice(SignoutType signout_type) {
    NavigateToURL(base::StringPrintf("%s?%i", kSignoutURL, signout_type));
    EXPECT_EQ(1, reconcilor_blocked_count_);
    WaitForReconcilorUnblockedCount(1);

    base::RunLoop().RunUntilIdle();
  }

  // Navigates to a blank top-level Gaia page (with no Dice response headers)
  // and waits for the navigation's AccountReconcilor lock to be released.
  void NavigateToBlankGaiaPage() {
    NavigateToURL(kBlankPageURL);
    EXPECT_EQ(1, reconcilor_blocked_count_);
    WaitForReconcilorUnblockedCount(1);
  }

  // Verifies that the Dice request header sent to Gaia matches the expected
  // value (including `primary_account_id` if `primary_account_gaia_id` is
  // non-empty).
  void ExpectDiceRequestHeader(const GaiaId& primary_account_gaia_id) {
    std::string client_id = GaiaUrls::GetInstance()->oauth2_chrome_client_id();
    std::string primary_account_part =
        primary_account_gaia_id.empty()
            ? ""
            : base::StrCat({"primary_account_id=",
                            primary_account_gaia_id.ToString(), ","});
    EXPECT_EQ(
        base::StringPrintf("version=%s,client_id=%s,device_id=%s,"
                           "%slinked_accounts=1,"
                           "signin_mode=all_accounts,"
                           "signout_mode=show_confirmation",
                           signin::DiceHeaderHelper::GetDiceProtocolVersion(),
                           client_id.c_str(), GetDeviceId().c_str(),
                           primary_account_part.c_str()),
        dice_request_header_);
  }

  // Verifies that a Dice signin request sent the expected request header,
  // fetched and stored the refresh token, and blocked/unblocked the reconcilor.
  void VerifySigninWithDice(int expected_reconcilor_blocked_count) {
    ExpectDiceRequestHeader(GaiaId());

    // Check that the token was requested and added to the token service.
    SendRefreshTokenResponse();
    EXPECT_TRUE(
        GetIdentityManager()->HasAccountWithRefreshToken(GetMainAccountID()));

    EXPECT_EQ(expected_reconcilor_blocked_count, reconcilor_blocked_count_);
    WaitForReconcilorUnblockedCount(expected_reconcilor_blocked_count);
    // Only count reconciles started after the signin request blocked the
    // reconcilor. Earlier ones (e.g. triggered by the startup /ListAccounts
    // response arriving during a previous navigation) are unrelated.
    EXPECT_EQ(
        1, reconcilor_started_count_ - reconcilor_started_count_at_last_block_);
  }

  // Verifies that signing out the main account put it in a persistent auth
  // error state without removing the secondary account, revoked the main token
  // on the server, and blocked/unblocked the reconcilor.
  void VerifyMainAccountSignedOut(int expected_reconcilor_blocked_count) {
    // Token for main account is revoked on server but not notified in the
    // client.
    WaitForTokenRevokedCount(1);
    EXPECT_EQ(0, token_revoked_notification_count_);

    // Check that the user is in error state.
    EXPECT_EQ(GetMainAccountID(), GetIdentityManager()->GetPrimaryAccountId(
                                      signin::ConsentLevel::kSignin));
    EXPECT_TRUE(
        GetIdentityManager()->HasAccountWithRefreshToken(GetMainAccountID()));
    EXPECT_TRUE(
        GetIdentityManager()->HasAccountWithRefreshTokenInPersistentErrorState(
            GetMainAccountID()));
    EXPECT_TRUE(GetIdentityManager()->HasAccountWithRefreshToken(
        GetSecondaryAccountID()));

    EXPECT_EQ(expected_reconcilor_blocked_count, reconcilor_blocked_count_);
    WaitForReconcilorUnblockedCount(expected_reconcilor_blocked_count);
  }

  // InProcessBrowserTest:
  void SetUp() override {
    ASSERT_TRUE(https_server_.InitializeAndListen());
    InProcessBrowserTest::SetUp();
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    const GURL& base_url = https_server_.base_url();
    command_line->AppendSwitchASCII(switches::kGaiaUrl, base_url.spec());
    // Make the test server the Google origin as well, so that the cookies it
    // sets are Gaia cookies, as observed by the Gaia cookie listener.
    command_line->AppendSwitchASCII(switches::kGoogleUrl, base_url.spec());
    command_line->AppendSwitchASCII(switches::kGoogleApisUrl, base_url.spec());
    command_line->AppendSwitchASCII(switches::kLsoUrl, base_url.spec());
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    https_server_.StartAcceptingConnections();

    identity_manager_observation_.Observe(GetIdentityManager());
    // Wait for the token service to be ready.
    if (!GetIdentityManager()->AreRefreshTokensLoaded()) {
      WaitForClosure(&tokens_loaded_quit_closure_);
    }
    ASSERT_TRUE(GetIdentityManager()->AreRefreshTokensLoaded());

    AccountReconcilor* reconcilor =
        AccountReconcilorFactory::GetForProfile(browser()->GetProfile());

    // Reconcilor starts as soon as the token service finishes loading its
    // credentials. Abort the reconcilor here to make sure tests start in a
    // stable state.
    reconcilor->AbortReconcile();
    reconcilor->SetState(signin_metrics::AccountReconcilorState::kOk);
    account_reconcilor_observation_.Observe(reconcilor);
  }

  void TearDownOnMainThread() override {
    identity_manager_observation_.Reset();
    account_reconcilor_observation_.Reset();
    InProcessBrowserTest::TearDownOnMainThread();
  }

  // Calls |closure| if it is not null and resets it after.
  void RunClosureIfValid(base::OnceClosure closure) {
    if (closure) {
      std::move(closure).Run();
    }
  }

  // Creates and runs a RunLoop until |closure| is called.
  void WaitForClosure(base::OnceClosure* closure) {
    base::RunLoop run_loop;
    *closure = run_loop.QuitClosure();
    run_loop.Run();
  }

  // FakeGaia callbacks:
  virtual void OnSigninRequest(const std::string& dice_request_header) {
    EXPECT_EQ(dice_request_header != kNoDiceRequestHeader,
              IsReconcilorBlocked());
    dice_request_header_ = dice_request_header;
  }

  void OnChromeSigninEmbeddedRequest(const std::string& dice_request_header) {
    dice_request_header_ = dice_request_header;
    RunClosureIfValid(std::move(chrome_signin_embedded_quit_closure_));
  }

  virtual void OnEnableSyncRequest(base::OnceClosure unblock_response_closure) {
    EXPECT_TRUE(IsReconcilorBlocked());
    enable_sync_requested_ = true;
    RunClosureIfValid(std::move(enable_sync_requested_quit_closure_));
    unblock_enable_sync_response_closure_ = std::move(unblock_response_closure);
  }

  void OnSignoutRequest() {
    signout_requested_ = true;
    RunClosureIfValid(std::move(signout_requested_quit_closure_));
  }

  void OnTokenExchangeRequest(base::OnceClosure unblock_response_closure) {
    // The token must be exchanged only once.
    EXPECT_FALSE(token_requested_);
    EXPECT_TRUE(IsReconcilorBlocked());
    token_requested_ = true;
    RunClosureIfValid(std::move(token_requested_quit_closure_));
    unblock_token_exchange_response_closure_ =
        std::move(unblock_response_closure);
  }

  void OnTokenRevocationRequest() {
    ++token_revoked_count_;
    RunClosureIfValid(std::move(token_revoked_quit_closure_));
  }

  // AccountReconcilor::Observer:
  void OnBlockReconcile() override {
    ++reconcilor_blocked_count_;
    reconcilor_started_count_at_last_block_ = reconcilor_started_count_;
  }
  void OnUnblockReconcile() override {
    ++reconcilor_unblocked_count_;
    RunClosureIfValid(std::move(unblock_count_quit_closure_));
  }
  void OnStateChanged(signin_metrics::AccountReconcilorState state) override {
    if (state == signin_metrics::AccountReconcilorState::kRunning) {
      ++reconcilor_started_count_;
    }
  }

  // signin::IdentityManager::Observer
  void OnPrimaryAccountChanged(
      const signin::PrimaryAccountChangeEvent& event) override {
    if (event.GetEventTypeFor(signin::ConsentLevel::kSignin) ==
        signin::PrimaryAccountChangeEvent::Type::kSet) {
      RunClosureIfValid(std::move(on_primary_account_set_quit_closure_));
    }
  }

  void OnRefreshTokenUpdatedForAccount(
      const CoreAccountInfo& account_info) override {
    if (account_info.account_id == GetMainAccountID()) {
      refresh_token_available_ = true;
      RunClosureIfValid(std::move(refresh_token_available_quit_closure_));
    }
  }

  void OnRefreshTokenRemovedForAccount(
      const CoreAccountId& account_id) override {
    ++token_revoked_notification_count_;
  }

  void OnRefreshTokensLoaded() override {
    RunClosureIfValid(std::move(tokens_loaded_quit_closure_));
  }

  void OnIdentityManagerShutdown(
      signin::IdentityManager* identity_manager) override {
    identity_manager_observation_.Reset();
    // `AccountReconcilor::Observer` has no shutdown hook; `KeyedService`
    // two-phase shutdown runs `IdentityManager::Shutdown()` before
    // `~AccountReconcilor()` checks that its observer list is empty.
    account_reconcilor_observation_.Reset();
  }

  // Returns true if the account reconcilor is currently blocked.
  bool IsReconcilorBlocked() {
    EXPECT_GE(reconcilor_blocked_count_, reconcilor_unblocked_count_);
    EXPECT_LE(reconcilor_blocked_count_, reconcilor_unblocked_count_ + 1);
    return (reconcilor_unblocked_count_ + 1) == reconcilor_blocked_count_;
  }

  // Waits until |reconcilor_unblocked_count_| reaches |count|.
  void WaitForReconcilorUnblockedCount(int count) {
    if (reconcilor_unblocked_count_ == count) {
      return;
    }

    ASSERT_EQ(count - 1, reconcilor_unblocked_count_);
    // Wait for the timeout after the request is complete.
    WaitForClosure(&unblock_count_quit_closure_);
    EXPECT_EQ(count, reconcilor_unblocked_count_);
  }

  // Waits until the user consented at the `kSignin` level.
  void WaitForSigninSucceeded() {
    if (GetIdentityManager()
            ->GetPrimaryAccountId(signin::ConsentLevel::kSignin)
            .empty()) {
      WaitForClosure(&on_primary_account_set_quit_closure_);
    }
    AddCanShowHistorySyncOptInsWithoutMinorModeCapability(GetIdentityManager());
  }

  // Waits for the ENABLE_SYNC request to hit the server, and unblocks the
  // response. If this is not called, ENABLE_SYNC will not be sent by the
  // server.
  // Note: this does not wait for the response to reach Chrome.
  void SendEnableSyncResponse() {
    if (!enable_sync_requested_) {
      WaitForClosure(&enable_sync_requested_quit_closure_);
    }
    DCHECK(unblock_enable_sync_response_closure_);
    std::move(unblock_enable_sync_response_closure_).Run();
  }

  // Waits until the token request is sent to the server, the response is
  // received and the refresh token is available. If this is not called, the
  // refresh token will not be sent by the server.
  void SendRefreshTokenResponse() {
    // Wait for the request hitting the server.
    if (!token_requested_) {
      WaitForClosure(&token_requested_quit_closure_);
    }
    EXPECT_TRUE(token_requested_);
    // Unblock the server response.
    DCHECK(unblock_token_exchange_response_closure_);
    std::move(unblock_token_exchange_response_closure_).Run();
    // Wait for the response coming back.
    if (!refresh_token_available_) {
      WaitForClosure(&refresh_token_available_quit_closure_);
    }
    EXPECT_TRUE(refresh_token_available_);
  }

  void WaitForTokenRevokedCount(int count) {
    EXPECT_LE(token_revoked_count_, count);
    while (token_revoked_count_ < count) {
      WaitForClosure(&token_revoked_quit_closure_);
    }
    EXPECT_EQ(count, token_revoked_count_);
  }

  void UpdateAccountInfoForAccount(AccountInfo account_info) {
    // Fill the account info.
    account_info = AccountInfo::Builder(account_info)
                       .SetFullName("fullname")
                       .SetGivenName("givenname")
                       .SetHostedDomain(std::string())
                       .SetLocale("en")
                       .SetAvatarUrl("https://example.com")
                       .Build();
    // Fill in the required account capabilities for the sign in intercept.
    AccountCapabilitiesTestMutator mutator(&account_info);
    mutator.set_is_subject_to_parental_controls(false);
    mutator.set_is_subject_to_enterprise_features(false);
    mutator.set_is_subject_to_account_level_enterprise_policies(false);

    CHECK(account_info.IsValid());
    signin::UpdateAccountInfoForAccount(GetIdentityManager(), account_info);
  }

  const std::string main_email_;
  net::EmbeddedTestServer https_server_;
  bool enable_sync_requested_;
  bool signout_requested_;
  bool token_requested_;
  bool refresh_token_available_;
  int token_revoked_notification_count_;
  int token_revoked_count_;
  int reconcilor_blocked_count_;
  int reconcilor_unblocked_count_;
  int reconcilor_started_count_;
  int reconcilor_started_count_at_last_block_ = 0;
  std::string dice_request_header_;

  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::Observer>
      identity_manager_observation_{this};
  base::ScopedObservation<AccountReconcilor, AccountReconcilor::Observer>
      account_reconcilor_observation_{this};

  // Unblocks the server responses.
  base::OnceClosure unblock_token_exchange_response_closure_;
  base::OnceClosure unblock_enable_sync_response_closure_;

  // Used for waiting asynchronous events.
  base::OnceClosure enable_sync_requested_quit_closure_;
  base::OnceClosure signout_requested_quit_closure_;
  base::OnceClosure token_requested_quit_closure_;
  base::OnceClosure token_revoked_quit_closure_;
  base::OnceClosure refresh_token_available_quit_closure_;
  base::OnceClosure chrome_signin_embedded_quit_closure_;
  base::OnceClosure unblock_count_quit_closure_;
  base::OnceClosure tokens_loaded_quit_closure_;
  base::OnceClosure on_primary_account_set_quit_closure_;

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Checks that signin on Gaia triggers the fetch for a refresh token.
IN_PROC_BROWSER_TEST_F(DiceBrowserTest, Signin) {
  base::HistogramTester histogram_tester;
  EXPECT_EQ(0, reconcilor_started_count_);

  // Navigate to Gaia and sign in.
  NavigateToURL(kSigninURL);

  VerifySigninWithDice(/*expected_reconcilor_blocked_count=*/1);
  // Sync should not be enabled.
  EXPECT_TRUE(GetIdentityManager()
                  ->GetPrimaryAccountId(signin::ConsentLevel::kSignin)
                  .empty());
  histogram_tester.ExpectUniqueSample(
      "Signin.DiceResponseHeader.IsOutermostMainFrame.Signin", true, 1);
}

// Checks that signin via XMLHttpRequest from a top-level Gaia page triggers
// the fetch for a refresh token and strips the Dice response header.
// Note: fetch() goes through the same path as XMLHttpRequest, covered by
// `SignoutViaFetch` below.
IN_PROC_BROWSER_TEST_F(DiceBrowserTest, SigninViaXHR) {
  base::HistogramTester histogram_tester;
  EXPECT_EQ(0, reconcilor_started_count_);

  NavigateToBlankGaiaPage();
  const int initial_reconcilor_blocked_count = reconcilor_blocked_count_;

  // Trigger sign-in via XMLHttpRequest and verify that the Dice response
  // header is stripped before JS can read it.
  EXPECT_EQ(true, content::EvalJs(
                      browser()->tab_strip_model()->GetActiveWebContents(),
                      content::JsReplace(
                          R"(new Promise((resolve, reject) => {
                         const xhr = new XMLHttpRequest();
                         xhr.open('GET', $1);
                         xhr.onload = () => resolve(
                             xhr.getResponseHeader($2) === null);
                         xhr.onerror = () => reject('XHR failed');
                         xhr.send();
                       }))",
                          kSigninURL, kDiceResponseHeader)));

  VerifySigninWithDice(initial_reconcilor_blocked_count + 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.DiceResponseHeader.IsOutermostMainFrame.Signin", true, 1);
}

#if BUILDFLAG(ENABLE_BOUND_SESSION_CREDENTIALS)
class DiceBrowserTestWithBoundSessionCredentialsEnabled
    : public DiceBrowserTest {
 private:
  base::test::ScopedFeatureList scoped_feature_list_{
      switches::kEnableChromeRefreshTokenBinding};
  crypto::ScopedFakeUnexportableKeyProvider scoped_key_provider_;
};

// Checks that signin on Gaia triggers the fetch for a refresh token.
IN_PROC_BROWSER_TEST_F(DiceBrowserTestWithBoundSessionCredentialsEnabled,
                       SigninWithTokenBinding) {
  // Navigate to Gaia and sign in.
  NavigateToURL(kSigninURL);

  // Check that the bound token was requested and added to the token service.
  SendRefreshTokenResponse();
  EXPECT_TRUE(GetIdentityManager()->HasAccountWithBoundRefreshToken(
      GetMainAccountID()));
}

class DiceBrowserTestWithTokenBindingUpgrade : public DiceBrowserTest {
 public:
  DiceBrowserTestWithTokenBindingUpgrade() {
    const std::string test_name =
        testing::UnitTest::GetInstance()->current_test_info()->name();
    if (base::StartsWith(test_name, "PRE_PRE_")) {
      // We need to run the first step of the test with disabled token binding.
      feature_list_.InitWithFeatures(
          {}, {switches::kEnableChromeRefreshTokenBindingUpgrade,
               switches::kEnableChromeRefreshTokenBinding});
    } else {
      feature_list_.InitWithFeatures(
          {switches::kEnableChromeRefreshTokenBindingUpgrade,
           switches::kEnableChromeRefreshTokenBinding},
          {});
    }

    https_server_.RegisterDefaultHandler(base::BindRepeating(
        &DiceBrowserTestWithTokenBindingUpgrade::HandleIssueToken,
        base::Unretained(this)));
    https_server_.RegisterDefaultHandler(base::BindRepeating(
        &DiceBrowserTestWithTokenBindingUpgrade::HandleUpgradeToken,
        base::Unretained(this)));
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    DiceBrowserTest::SetUpCommandLine(command_line);
    // TODO(crbug.com/525502425): Revisit this. The base class `DiceBrowserTest`
    // should ideally have a default handler for issuetoken requests so that
    // setting this switch globally in the base class doesn't break other tests
    // that trigger background token fetches.
    command_line->AppendSwitchASCII(switches::kOAuthAccountManagerUrl,
                                    https_server_.base_url().spec());
  }

  std::unique_ptr<HttpResponse> HandleIssueToken(const HttpRequest& request) {
    if (request.relative_url != "/v1/issuetoken") {
      return nullptr;
    }

    auto response = std::make_unique<BasicHttpResponse>();
    response->set_code(net::HTTP_OK);
    response->set_content_type("application/json");

    auto response_dict = base::DictValue()
                             .Set("issueAdvice", "auto")
                             .Set("token", "test_access_token")
                             .Set("expiresIn", "3600")
                             .Set("grantedScopes", "email");

    if (request.content.find("check_bound_token_upgrade_eligibility=true") !=
        std::string::npos) {
      response_dict.Set(
          "boundTokenUpgradeInfo",
          base::DictValue()
              .Set("challenge", "test_upgrade_challenge")
              .Set("supportedAlgorithms",
                   base::ListValue().Append("ES256").Append("RS256")));
    }

    response->set_content(*base::WriteJson(response_dict));
    return response;
  }

  std::unique_ptr<HttpResponse> HandleUpgradeToken(const HttpRequest& request) {
    if (request.relative_url != "/v1/upgradetoken") {
      return nullptr;
    }

    auto response = std::make_unique<BasicHttpResponse>();
    response->set_code(net::HTTP_OK);

    if (upgrade_token_loop_closure_) {
      std::move(upgrade_token_loop_closure_).Run();
    }
    return response;
  }

  void WaitForTokenBindingKeyReady() {
    base::RunLoop run_loop;
    // `GenerateBindingKeyRegistrationToken()` triggers generation of a binding
    // key which is going to be reused for the upgrade flow. Completion of this
    // callback ensures that we're ready for the upgrade flow.
    bool success = GetIdentityManager()->GenerateBindingKeyRegistrationToken(
        {crypto::sign::ECDSA_SHA256}, "dummy_auth_code",
        base::IgnoreArgs<
            std::optional<signin::BindingKeyRegistrationTokenResult>>(
            run_loop.QuitClosure()));
    ASSERT_TRUE(success);
    run_loop.Run();
  }

 protected:
  // This needs to be a consumer with a scope that is not requested
  // automatically after sign-in.
  static constexpr signin::OAuthConsumerId kTestConsumerId =
      signin::OAuthConsumerId::kExtensionsIdentityAPI;

  base::test::ScopedFeatureList feature_list_;
  crypto::ScopedFakeUnexportableKeyProvider scoped_key_provider_;

  base::OnceClosure upgrade_token_loop_closure_;
};

IN_PROC_BROWSER_TEST_F(DiceBrowserTestWithTokenBindingUpgrade,
                       PRE_PRE_DiceSigninWithUpgradeBinding) {
  ASSERT_FALSE(
      base::FeatureList::IsEnabled(switches::kEnableChromeRefreshTokenBinding));

  // Sign-in to Chrome with an unbound LST.
  ASSERT_NO_FATAL_FAILURE(SetupSignedInAccounts());
  ASSERT_TRUE(
      GetIdentityManager()->HasAccountWithRefreshToken(GetMainAccountID()));
  ASSERT_FALSE(GetIdentityManager()->HasAccountWithBoundRefreshToken(
      GetMainAccountID()));
}

IN_PROC_BROWSER_TEST_F(DiceBrowserTestWithTokenBindingUpgrade,
                       PRE_DiceSigninWithUpgradeBinding) {
  ASSERT_TRUE(
      base::FeatureList::IsEnabled(switches::kEnableChromeRefreshTokenBinding));
  ASSERT_TRUE(base::FeatureList::IsEnabled(
      switches::kEnableChromeRefreshTokenBindingUpgrade));

  // 1. Make sure that we are still signed in with unbound LST.
  ASSERT_TRUE(
      GetIdentityManager()->HasAccountWithRefreshToken(GetMainAccountID()));
  ASSERT_FALSE(GetIdentityManager()->HasAccountWithBoundRefreshToken(
      GetMainAccountID()));

  // 2. Wait for the background key generation task to finish.
  WaitForTokenBindingKeyReady();

  base::RunLoop upgrade_token_loop;
  upgrade_token_loop_closure_ = upgrade_token_loop.QuitClosure();

  // 3. Trigger an IssueToken flow.
  base::test::TestFuture<GoogleServiceAuthError, signin::AccessTokenInfo>
      future;
  std::unique_ptr<signin::AccessTokenFetcher> fetcher =
      GetIdentityManager()->CreateAccessTokenFetcherForAccount(
          GetMainAccountID(), kTestConsumerId, future.GetCallback(),
          signin::AccessTokenFetcher::Mode::kImmediate);

  EXPECT_EQ(future.Get<GoogleServiceAuthError>(),
            GoogleServiceAuthError::AuthErrorNone());

  // Wait for the upgrade token request to be sent and completed.
  upgrade_token_loop.Run();

  // Verify that a new binding key is saved in memory.
  EXPECT_TRUE(GetIdentityManager()->HasAccountWithBoundRefreshToken(
      GetMainAccountID()));
  EXPECT_FALSE(GetIdentityManager()->GetWrappedBindingKey().empty());
}

IN_PROC_BROWSER_TEST_F(DiceBrowserTestWithTokenBindingUpgrade,
                       DiceSigninWithUpgradeBinding) {
  ASSERT_TRUE(
      base::FeatureList::IsEnabled(switches::kEnableChromeRefreshTokenBinding));

  // Verify that the token loaded from the database is still bound.
  EXPECT_TRUE(GetIdentityManager()->HasAccountWithBoundRefreshToken(
      GetMainAccountID()));
  EXPECT_FALSE(GetIdentityManager()->GetWrappedBindingKey().empty());
}
#endif  // BUILDFLAG(ENABLE_BOUND_SESSION_CREDENTIALS)

// Checks that the account reconcilor is blocked when where was OAuth
// outage in Dice, and unblocked after the timeout.
IN_PROC_BROWSER_TEST_F(DiceBrowserTest, SupportOAuthOutageInDice) {
  DiceResponseHandler* dice_response_handler =
      DiceResponseHandlerFactory::GetForProfile(browser()->GetProfile());
  scoped_refptr<base::TestMockTimeTaskRunner> task_runner =
      new base::TestMockTimeTaskRunner();
  dice_response_handler->SetTaskRunner(task_runner);
  NavigateToURL(base::StrCat({kSigninURL, "?outage=true"}));
  // Check that the Dice request header was sent.
  ExpectDiceRequestHeader(GaiaId());
  // Check that the reconcilor was blocked and not unblocked before timeout.
  EXPECT_EQ(1, reconcilor_blocked_count_);
  EXPECT_EQ(0, reconcilor_unblocked_count_);
  task_runner->FastForwardBy(
      base::Hours(kLockAccountReconcilorTimeoutHours / 2));
  EXPECT_EQ(0, reconcilor_unblocked_count_);
  task_runner->FastForwardBy(
      base::Hours((kLockAccountReconcilorTimeoutHours + 1) / 2));
  // Wait until reconcilor is unblocked.
  WaitForReconcilorUnblockedCount(1);
}

// Checks that the ENABLE_SYNC header is gracefully handled by Chrome during an
// OAuth outage.
// This is a regression test for https://crbug.com/483610401.
IN_PROC_BROWSER_TEST_F(DiceBrowserTest,
                       EnableSyncHeadersGracefullyHandledDuringOAuthOutage) {
  base::HistogramTester histogram_tester;
  DiceResponseHandler* dice_response_handler =
      DiceResponseHandlerFactory::GetForProfile(browser()->GetProfile());
  scoped_refptr<base::TestMockTimeTaskRunner> task_runner =
      new base::TestMockTimeTaskRunner();
  dice_response_handler->SetTaskRunner(task_runner);
  NavigateToURL(base::StrCat({kSigninURL, "?outage=true"}));
  // Check that the Dice request header was sent.
  ExpectDiceRequestHeader(GaiaId());
  // Check that the reconcilor was blocked.
  EXPECT_EQ(1, reconcilor_blocked_count_);
  EXPECT_EQ(0, reconcilor_unblocked_count_);

  NavigateToURL(kSyncDuringOAuthOutageURL);

  histogram_tester.ExpectUniqueSample(
      "Signin.DiceEnableSyncHeaderAccountInfoIsPresent", /*sample=*/0,
      /*expected_bucket_count=*/1);
}

// Checks that re-auth on Gaia triggers the fetch for a refresh token.
IN_PROC_BROWSER_TEST_F(DiceBrowserTest, Reauth) {
  EXPECT_EQ(0, reconcilor_started_count_);

  // Start from a signed-in state.
  ASSERT_NO_FATAL_FAILURE(SetupSignedInAccounts());
  EXPECT_EQ(1, reconcilor_started_count_);

  // Navigate to Gaia and sign in again with the main account.
  NavigateToURL(kSigninURL);

  // Check that the Dice request header was sent.
  ExpectDiceRequestHeader(signin::GetTestGaiaIdForEmail(main_email_));

  // Check that the token was requested and added to the token service.
  SendRefreshTokenResponse();
  EXPECT_EQ(GetMainAccountID(), GetIdentityManager()->GetPrimaryAccountId(
                                    signin::ConsentLevel::kSignin));

  // Old token must not be revoked (see http://crbug.com/40585591).
  EXPECT_EQ(0, token_revoked_notification_count_);

  EXPECT_EQ(1, reconcilor_blocked_count_);
  WaitForReconcilorUnblockedCount(1);
  EXPECT_EQ(2, reconcilor_started_count_);
}

// Checks that the Dice signout flow works and deletes all tokens.
IN_PROC_BROWSER_TEST_F(DiceBrowserTest, SignoutMainAccount) {
  base::HistogramTester histogram_tester;
  // Start from a signed-in state.
  ASSERT_NO_FATAL_FAILURE(SetupSignedInAccounts());

  // Signout from main account.
  SignOutWithDice(kMainAccount);

  VerifyMainAccountSignedOut(/*expected_reconcilor_blocked_count=*/1);
  histogram_tester.ExpectUniqueSample(
      "Signin.DiceResponseHeader.IsOutermostMainFrame.Signout", true, 1);
}

// Checks that signout via fetch() from a top-level Gaia page invalidates the
// main account.
// Note: XMLHttpRequest goes through the same path as fetch(), covered by
// `SigninViaXHR` above.
IN_PROC_BROWSER_TEST_F(DiceBrowserTest, SignoutViaFetch) {
  base::HistogramTester histogram_tester;
  // Start from a signed-in state.
  ASSERT_NO_FATAL_FAILURE(SetupSignedInAccounts());

  NavigateToBlankGaiaPage();
  const int initial_reconcilor_blocked_count = reconcilor_blocked_count_;

  // Signout from main account via fetch().
  ASSERT_TRUE(content::ExecJs(
      browser()->tab_strip_model()->GetActiveWebContents(),
      content::JsReplace(
          "fetch($1).then(response => response.text())",
          base::StringPrintf("%s?%i", kSignoutURL, kMainAccount))));

  VerifyMainAccountSignedOut(initial_reconcilor_blocked_count + 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.DiceResponseHeader.IsOutermostMainFrame.Signout", true, 1);
}

// Checks that signing out from a secondary account does not delete the main
// token.
IN_PROC_BROWSER_TEST_F(DiceBrowserTest, SignoutSecondaryAccount) {
  // Start from a signed-in state.
  ASSERT_NO_FATAL_FAILURE(SetupSignedInAccounts());

  // Signout from secondary account.
  SignOutWithDice(kSecondaryAccount);

  // Check that the user is still signed in from main account, but secondary
  // token is deleted.
  EXPECT_EQ(GetMainAccountID(), GetIdentityManager()->GetPrimaryAccountId(
                                    signin::ConsentLevel::kSignin));
  EXPECT_TRUE(
      GetIdentityManager()->HasAccountWithRefreshToken(GetMainAccountID()));
  EXPECT_FALSE(GetIdentityManager()->HasAccountWithRefreshToken(
      GetSecondaryAccountID()));
  EXPECT_EQ(1, token_revoked_notification_count_);
  WaitForTokenRevokedCount(1);
  EXPECT_EQ(1, reconcilor_blocked_count_);
  WaitForReconcilorUnblockedCount(1);
}

// Checks that the Dice signout flow works and deletes all tokens.
IN_PROC_BROWSER_TEST_F(DiceBrowserTest, SignoutAllAccounts) {
  // Start from a signed-in state.
  ASSERT_NO_FATAL_FAILURE(SetupSignedInAccounts());

  // Signout from all accounts.
  SignOutWithDice(kAllAccounts);

  // Check that the user is in error state.
  EXPECT_EQ(GetMainAccountID(), GetIdentityManager()->GetPrimaryAccountId(
                                    signin::ConsentLevel::kSignin));
  EXPECT_TRUE(
      GetIdentityManager()->HasAccountWithRefreshToken(GetMainAccountID()));
  EXPECT_TRUE(
      GetIdentityManager()->HasAccountWithRefreshTokenInPersistentErrorState(
          GetMainAccountID()));
  EXPECT_FALSE(GetIdentityManager()->HasAccountWithRefreshToken(
      GetSecondaryAccountID()));

  // Token for main account is revoked on server but not notified in the client.
  EXPECT_EQ(1, token_revoked_notification_count_);
  WaitForTokenRevokedCount(2);

  EXPECT_EQ(1, reconcilor_blocked_count_);
  WaitForReconcilorUnblockedCount(1);
}

// Checks that the Dice signout flow works and deletes all tokens.
IN_PROC_BROWSER_TEST_F(DiceBrowserTest, RevokePrimaryAccountInAuthErrorState) {
  // Start from a signed-in state.
  ASSERT_NO_FATAL_FAILURE(SetupSignedInAccounts());

  // Signout from main account.
  SignOutWithDice(kMainAccount);

  // Check that the user is in error state.
  ASSERT_TRUE(
      GetIdentityManager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  ASSERT_TRUE(
      GetIdentityManager()->HasAccountWithRefreshToken(GetMainAccountID()));
  ASSERT_TRUE(
      GetIdentityManager()->HasAccountWithRefreshTokenInPersistentErrorState(
          GetMainAccountID()));
}

// Base fixture for testing Dice response headers received from cross-site
// iframes (both direct navigations and subresource requests).
class DiceIframeBrowserTest : public DiceBrowserTest {
 protected:
  // Loads the Gaia `path` in an iframe of a page that is cross-site with Gaia,
  // and waits until the iframe finishes loading.
  void LoadGaiaInCrossSiteIframe(const std::string& path) {
    ASSERT_TRUE(ui_test_utils::NavigateToURL(
        browser(), GURL("data:text/html,<iframe id='frame'></iframe>")));
    content::WebContents* web_contents =
        browser()->tab_strip_model()->GetActiveWebContents();
    ASSERT_TRUE(
        content::ExecJs(web_contents, content::JsReplace(
                                          R"(new Promise((resolve, reject) => {
                 const frame = document.getElementById('frame');
                 frame.onload = () => resolve();
                 frame.onerror = () => reject('iframe load failed');
                 frame.src = $1;
               }))",
                                          https_server_.GetURL(path).spec())));
  }

  // Flushes tasks already queued on the UI thread (including any
  // `ProcessDiceHeader` task posted by `ProcessDiceResponseHeaderIfExists()`
  // if a Dice response header was not ignored).
  void FlushUIThreadTasks() {
    base::RunLoop run_loop;
    content::GetUIThreadTaskRunner({})->PostTask(FROM_HERE,
                                                 run_loop.QuitClosure());
    run_loop.Run();
  }

  // Expected `IsReconcilorBlocked()` state when `OnEnableSyncRequest` fires:
  // false for direct iframe navigations (`URLLoaderThrottle`) and true for
  // subresource fetches initiated from a Gaia iframe
  // (`ProxyingURLLoaderFactory`).
  std::optional<bool> expect_reconcilor_blocked_on_enable_sync_;

 private:
  // In an iframe navigation, Chrome attaches the Dice request header without
  // blocking AccountReconcilor (reconcilor is only blocked on outermost main
  // frame navigations).
  void OnSigninRequest(const std::string& dice_request_header) override {
    EXPECT_FALSE(IsReconcilorBlocked());
    dice_request_header_ = dice_request_header;
  }

  // Immediately unblocks the ENABLE_SYNC response (so
  // `LoadGaiaInCrossSiteIframe` and `fetch()` complete without calling
  // `SendEnableSyncResponse()`) and verifies the expected `AccountReconcilor`
  // state.
  void OnEnableSyncRequest(
      base::OnceClosure unblock_response_closure) override {
    ASSERT_TRUE(expect_reconcilor_blocked_on_enable_sync_.has_value());
    EXPECT_EQ(*expect_reconcilor_blocked_on_enable_sync_,
              IsReconcilorBlocked());
    enable_sync_requested_ = true;
    RunClosureIfValid(std::move(enable_sync_requested_quit_closure_));
    std::move(unblock_response_closure).Run();
  }
};

// Tests that Dice sign-out response headers received from subframes (both
// direct navigations and subresource requests) are ignored.
class DiceIframeSignoutBrowserTest : public DiceIframeBrowserTest {
 protected:
  // Verifies that FakeGaia served the sign-out response and that Chrome ignored
  // it, leaving all signed-in accounts untouched.
  void VerifyIframeSignoutIgnored(
      const base::HistogramTester& histogram_tester) {
    if (!signout_requested_) {
      WaitForClosure(&signout_requested_quit_closure_);
    }
    EXPECT_TRUE(signout_requested_);
    // Wait until `ProcessDiceResponseHeaderIfExists()` has processed the
    // response, then flush any `ProcessDiceHeader` task it would have posted.
    ASSERT_TRUE(base::test::RunUntil([&] {
      return histogram_tester.GetBucketCount(
                 "Signin.DiceResponseHeader.IsOutermostMainFrame.Signout",
                 false) == 1;
    }));
    FlushUIThreadTasks();

    histogram_tester.ExpectUniqueSample(
        "Signin.DiceResponseHeader.IsOutermostMainFrame.Signout", false, 1);
    EXPECT_EQ(GetMainAccountID(), GetIdentityManager()->GetPrimaryAccountId(
                                      signin::ConsentLevel::kSignin));
    EXPECT_TRUE(
        GetIdentityManager()->HasAccountWithRefreshToken(GetMainAccountID()));
    EXPECT_FALSE(
        GetIdentityManager()->HasAccountWithRefreshTokenInPersistentErrorState(
            GetMainAccountID()));
    EXPECT_TRUE(GetIdentityManager()->HasAccountWithRefreshToken(
        GetSecondaryAccountID()));
    EXPECT_EQ(0, token_revoked_notification_count_);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_{
      switches::kDiceSignoutResponseHeaderOutermostMainFrameOnly};
};

// A Dice sign-out header received on an iframe navigation has no effect on the
// accounts. Regression test for the hardening from crbug.com/499225975.
IN_PROC_BROWSER_TEST_F(DiceIframeSignoutBrowserTest, IframeCannotSignOut) {
  base::HistogramTester histogram_tester;
  ASSERT_NO_FATAL_FAILURE(SetupSignedInAccounts());

  LoadGaiaInCrossSiteIframe(
      base::StringPrintf("%s?%i", kSignoutURL, kAllAccounts));

  VerifyIframeSignoutIgnored(histogram_tester);
}

// A Dice sign-out header received on a fetch() request from inside a cross-site
// Gaia iframe (ProxyingURLLoaderFactory path) has no effect on the accounts.
IN_PROC_BROWSER_TEST_F(DiceIframeSignoutBrowserTest, IframeFetchCannotSignOut) {
  base::HistogramTester histogram_tester;
  ASSERT_NO_FATAL_FAILURE(SetupSignedInAccounts());

  LoadGaiaInCrossSiteIframe(kBlankPageURL);
  content::RenderFrameHost* iframe =
      content::ChildFrameAt(browser()
                                ->tab_strip_model()
                                ->GetActiveWebContents()
                                ->GetPrimaryMainFrame(),
                            0);
  ASSERT_TRUE(iframe);

  ASSERT_TRUE(content::ExecJs(
      iframe, content::JsReplace(
                  "fetch($1).then(response => response.text())",
                  base::StringPrintf("%s?%i", kSignoutURL, kAllAccounts))));

  VerifyIframeSignoutIgnored(histogram_tester);
}

// Tests that Dice ENABLE_SYNC response headers (which normally sign a
// web-only account into Chrome) are ignored when received from subframes.
class DiceIframeEnableSyncBrowserTest : public DiceIframeBrowserTest {
 protected:
  void VerifyIframeEnableSyncIgnored(
      const base::HistogramTester& histogram_tester) {
    if (!enable_sync_requested_) {
      WaitForClosure(&enable_sync_requested_quit_closure_);
    }
    EXPECT_TRUE(enable_sync_requested_);
    // Wait until `ProcessDiceResponseHeaderIfExists()` has processed the
    // response, then flush any `ProcessDiceHeader` task it would have posted.
    ASSERT_TRUE(base::test::RunUntil([&] {
      return histogram_tester.GetBucketCount(
                 "Signin.DiceResponseHeader.IsOutermostMainFrame.EnableSync",
                 false) == 1;
    }));
    FlushUIThreadTasks();

    histogram_tester.ExpectUniqueSample(
        "Signin.DiceResponseHeader.IsOutermostMainFrame.EnableSync", false, 1);
    EXPECT_FALSE(
        GetIdentityManager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
    EXPECT_TRUE(
        GetIdentityManager()->HasAccountWithRefreshToken(GetMainAccountID()));
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_{
      switches::kDiceEnableSyncResponseHeaderOutermostMainFrameOnly};
};

// Direct iframe navigation.
IN_PROC_BROWSER_TEST_F(DiceIframeEnableSyncBrowserTest,
                       IframeCannotSignInToChrome) {
  base::HistogramTester histogram_tester;
  expect_reconcilor_blocked_on_enable_sync_ = false;
  signin::MakeAccountAvailable(GetIdentityManager(), main_email_);
  ASSERT_FALSE(
      GetIdentityManager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));

  LoadGaiaInCrossSiteIframe(kEnableSyncURL);

  VerifyIframeEnableSyncIgnored(histogram_tester);
}

// Subresource fetch() from a cross-site Gaia iframe.
IN_PROC_BROWSER_TEST_F(DiceIframeEnableSyncBrowserTest,
                       IframeFetchCannotSignInToChrome) {
  base::HistogramTester histogram_tester;
  expect_reconcilor_blocked_on_enable_sync_ = true;
  signin::MakeAccountAvailable(GetIdentityManager(), main_email_);
  ASSERT_FALSE(
      GetIdentityManager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));

  LoadGaiaInCrossSiteIframe(kBlankPageURL);
  content::RenderFrameHost* iframe =
      content::ChildFrameAt(browser()
                                ->tab_strip_model()
                                ->GetActiveWebContents()
                                ->GetPrimaryMainFrame(),
                            0);
  ASSERT_TRUE(iframe);

  EXPECT_EQ(true,
            content::EvalJs(iframe, content::JsReplace(
                                        "fetch($1).then(response => "
                                        "response.headers.get($2) === null)",
                                        kEnableSyncURL, kDiceResponseHeader)));

  VerifyIframeEnableSyncIgnored(histogram_tester);
}

// A Dice SIGNIN header received on an iframe navigation is still processed
// (e.g. for Ambient Passkeys use case).
IN_PROC_BROWSER_TEST_F(DiceIframeBrowserTest, IframeCanSignIn) {
  base::HistogramTester histogram_tester;
  LoadGaiaInCrossSiteIframe(kSigninURL);

  ExpectDiceRequestHeader(GaiaId());
  SendRefreshTokenResponse();
  EXPECT_TRUE(
      GetIdentityManager()->HasAccountWithRefreshToken(GetMainAccountID()));
  histogram_tester.ExpectUniqueSample(
      "Signin.DiceResponseHeader.IsOutermostMainFrame.Signin", false, 1);
}

namespace {

constexpr char kPageWithEarlyHintsURL[] = "/page_with_early_hints";
constexpr char kEarlyHintsTargetURL[] = "/early_hints_target";
constexpr char kEarlyHintsSignoutAction[] = "signout";
constexpr char kEarlyHintsSigninAction[] = "signin";
constexpr char kOtherEmail[] = "other_email@gmail.com";

// Page sending an interim 103 Early Hints response with a `rel=preload`
// Link header pointing at `preload_url`, followed by a regular 200 response.
class PageWithEarlyHintsResponse : public net::test_server::HttpResponse {
 public:
  explicit PageWithEarlyHintsResponse(const GURL& preload_url)
      : preload_url_(preload_url) {}

  void SendResponse(
      base::WeakPtr<net::test_server::HttpResponseDelegate> delegate) override {
    delegate->SendResponseHeaders(
        net::HTTP_EARLY_HINTS, "Early Hints",
        {{"Link", base::StrCat({"<", preload_url_.spec(),
                                ">; rel=preload; as=image"})}});
    delegate->SendResponseHeaders(
        net::HTTP_OK, "OK",
        {{"Content-Type", "text/html"}, {"Cache-Control", "no-store"}});
    delegate->SendContentsAndFinish("<html><body>page</body></html>");
  }

 private:
  const GURL preload_url_;
};

// Fake Gaia endpoint targeted by the Early Hints preload. Records whether the
// request carried the Dice request header, and replies with a 302 redirect
// carrying a Dice response header.
// - The response header is always sent, even if the request had no Dice
//   request header. This checks that Chrome ignores Dice response headers on
//   the preload, independently of whether it sent the request header.
// - A redirect is used because Opaque Response Blocking would strip the
//   headers of a final response to this cross-site image request, which
//   would make the test pass even without the fix.
std::unique_ptr<HttpResponse> HandleEarlyHintsTarget(
    const std::string& main_email,
    const base::RepeatingCallback<void(bool)>& callback,
    const HttpRequest& request) {
  if (!net::test_server::ShouldHandle(request, kEarlyHintsTargetURL)) {
    return nullptr;
  }

  content::GetUIThreadTaskRunner({})->PostTask(
      FROM_HERE, base::BindOnce(callback, request.headers.contains(
                                              signin::kDiceRequestHeader)));

  auto http_response = std::make_unique<BasicHttpResponse>();
  http_response->set_code(net::HTTP_FOUND);
  http_response->AddCustomHeader("Location", "/");
  http_response->AddCustomHeader("Cache-Control", "no-store");

  const std::string action(request.GetURL().query());
  if (action == kEarlyHintsSignoutAction) {
    http_response->AddCustomHeader(
        kGoogleSignoutResponseHeader,
        base::StringPrintf(
            "email=\"%s\", obfuscatedid=\"%s\", sessionindex=1, "
            "email=\"%s\", obfuscatedid=\"%s\", sessionindex=2",
            main_email.c_str(),
            signin::GetTestGaiaIdForEmail(main_email).ToString().c_str(),
            kSecondaryEmail,
            signin::GetTestGaiaIdForEmail(kSecondaryEmail).ToString().c_str()));
  } else if (action == kEarlyHintsSigninAction) {
    http_response->AddCustomHeader(
        kDiceResponseHeader,
        base::StringPrintf(
            "action=SIGNIN,authuser=1,id=%s,email=%s,authorization_code=%s",
            signin::GetTestGaiaIdForEmail(kOtherEmail).ToString().c_str(),
            kOtherEmail, kAuthorizationCode));
  } else {
    NOTREACHED() << "Unexpected action: " << action;
  }
  return std::move(http_response);
}

// Throttle notifying when the browser processed a redirect of the request.
class RedirectObserverThrottle : public blink::URLLoaderThrottle {
 public:
  explicit RedirectObserverThrottle(base::RepeatingClosure on_redirect)
      : on_redirect_(std::move(on_redirect)) {}

  void WillRedirectRequest(
      net::RedirectInfo* redirect_info,
      const network::mojom::URLResponseHead& response_head,
      bool* defer,
      network::HttpRequestHeadersUpdateParams* headers_update_params) override {
    // Dice response headers are processed in a task posted to the UI thread
    // with the same traits (see chrome_signin_helper.cc). This throttle runs
    // after signin::URLLoaderThrottle, so `on_redirect_` runs after that task.
    content::GetUIThreadTaskRunner({})->PostTask(FROM_HERE, on_redirect_);
  }

 private:
  base::RepeatingClosure on_redirect_;
};

// Appends a `RedirectObserverThrottle` after the Chrome throttles for requests
// to `kEarlyHintsTargetURL`.
class EarlyHintsTestContentBrowserClient : public ChromeContentBrowserClient {
 public:
  explicit EarlyHintsTestContentBrowserClient(
      base::RepeatingClosure on_target_redirect)
      : on_target_redirect_(std::move(on_target_redirect)) {}

  std::vector<std::unique_ptr<blink::URLLoaderThrottle>>
  CreateURLLoaderThrottles(
      const network::ResourceRequest& request,
      content::BrowserContext* browser_context,
      const base::RepeatingCallback<content::WebContents*()>& wc_getter,
      content::NavigationUIData* navigation_ui_data,
      content::FrameTreeNodeId frame_tree_node_id,
      std::optional<int64_t> navigation_id) override {
    std::vector<std::unique_ptr<blink::URLLoaderThrottle>> throttles =
        ChromeContentBrowserClient::CreateURLLoaderThrottles(
            request, browser_context, wc_getter, navigation_ui_data,
            frame_tree_node_id, navigation_id);
    if (request.url.GetPath() == kEarlyHintsTargetURL) {
      throttles.push_back(
          std::make_unique<RedirectObserverThrottle>(on_target_redirect_));
    }
    return throttles;
  }

 private:
  base::RepeatingClosure on_target_redirect_;
};

}  // namespace

// Checks that a cross-site page cannot use a 103 Early Hints preload of a Gaia
// URL to modify the signed-in state of the profile. See crbug.com/574509887.
class DiceEarlyHintsBrowserTest : public DiceBrowserTest {
 protected:
  // Host of the fake Gaia.
  static constexpr char kGaiaHost[] = "a.test";
  // Host of the page sending Early Hints, cross-site with Gaia.
  static constexpr char kCrossSiteHost[] = "b.test";

  DiceEarlyHintsBrowserTest() {
    // EmbeddedTestServer only supports HTTP/1.1.
    scoped_feature_list_.InitAndEnableFeature(
        net::features::kEnableEarlyHintsOnHttp11);
    https_server_.SetSSLConfig(net::EmbeddedTestServer::CERT_TEST_NAMES);
    https_server_.RegisterRequestHandler(base::BindRepeating(
        &DiceEarlyHintsBrowserTest::HandlePageWithEarlyHints,
        base::Unretained(this)));
    https_server_.RegisterRequestHandler(base::BindRepeating(
        &HandleEarlyHintsTarget, main_email_,
        base::BindRepeating(&DiceEarlyHintsBrowserTest::OnEarlyHintsTarget,
                            base::Unretained(this))));
  }

  // DiceBrowserTest:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    const GURL gaia_url = https_server_.GetURL(kGaiaHost, "/");
    command_line->AppendSwitchASCII(switches::kGaiaUrl, gaia_url.spec());
    command_line->AppendSwitchASCII(switches::kGoogleUrl, gaia_url.spec());
    command_line->AppendSwitchASCII(switches::kGoogleApisUrl, gaia_url.spec());
    command_line->AppendSwitchASCII(switches::kLsoUrl, gaia_url.spec());
  }

  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    DiceBrowserTest::SetUpOnMainThread();
    browser_client_ = std::make_unique<EarlyHintsTestContentBrowserClient>(
        base::BindRepeating(&DiceEarlyHintsBrowserTest::OnEarlyHintsRedirect,
                            base::Unretained(this)));
    browser_client_setting_.emplace(browser_client_.get());
  }

  void TearDownOnMainThread() override {
    // The server holds request handlers bound to `this` (unretained). Shut it
    // down so that no handler can run on a destroyed fixture.
    EXPECT_TRUE(https_server_.ShutdownAndWaitUntilComplete());
    browser_client_setting_.reset();
    browser_client_.reset();
    DiceBrowserTest::TearDownOnMainThread();
  }

  // Navigates to a page on `kCrossSiteHost` that sends a 103 Early Hints
  // response asking Chrome to preload a fake Gaia URL. That Gaia URL replies
  // with a redirect carrying the Dice response header selected by `action`
  // (`kEarlyHintsSignoutAction` or `kEarlyHintsSigninAction`). Returns once
  // the preload request reached the fake Gaia and Chrome finished processing
  // the redirect.
  void NavigateToPageWithEarlyHints(const std::string& action) {
    ASSERT_TRUE(ui_test_utils::NavigateToURL(
        browser(), https_server_.GetURL(
                       kCrossSiteHost,
                       base::StrCat({kPageWithEarlyHintsURL, "?", action}))));
    if (early_hints_target_request_count_ == 0) {
      WaitForClosure(&early_hints_target_quit_closure_);
    }
    ASSERT_EQ(1, early_hints_target_request_count_);

    // Wait until the browser processed the redirect response of the preload,
    // including any Dice response header processing it may trigger.
    if (!early_hints_redirect_processed_) {
      WaitForClosure(&early_hints_redirect_quit_closure_);
    }
  }

  int early_hints_target_request_count_ = 0;
  bool early_hints_target_had_dice_request_header_ = false;

 private:
  std::unique_ptr<HttpResponse> HandlePageWithEarlyHints(
      const HttpRequest& request) {
    if (!net::test_server::ShouldHandle(request, kPageWithEarlyHintsURL)) {
      return nullptr;
    }
    const GURL preload_url = https_server_.GetURL(
        kGaiaHost,
        base::StrCat({kEarlyHintsTargetURL, "?", request.GetURL().query()}));
    return std::make_unique<PageWithEarlyHintsResponse>(preload_url);
  }

  void OnEarlyHintsTarget(bool had_dice_request_header) {
    ++early_hints_target_request_count_;
    early_hints_target_had_dice_request_header_ = had_dice_request_header;
    RunClosureIfValid(std::move(early_hints_target_quit_closure_));
  }

  void OnEarlyHintsRedirect() {
    early_hints_redirect_processed_ = true;
    RunClosureIfValid(std::move(early_hints_redirect_quit_closure_));
  }

  base::OnceClosure early_hints_target_quit_closure_;
  bool early_hints_redirect_processed_ = false;
  base::OnceClosure early_hints_redirect_quit_closure_;
  std::unique_ptr<EarlyHintsTestContentBrowserClient> browser_client_;
  std::optional<content::ScopedContentBrowserClientSetting>
      browser_client_setting_;
  base::test::ScopedFeatureList scoped_feature_list_;
};

// A preload whose response carries `Google-Accounts-SignOut` must neither
// invalidate the primary account nor remove secondary accounts.
IN_PROC_BROWSER_TEST_F(DiceEarlyHintsBrowserTest, PreloadCannotSignOut) {
  ASSERT_NO_FATAL_FAILURE(SetupSignedInAccounts());

  NavigateToPageWithEarlyHints(kEarlyHintsSignoutAction);

  // The Dice request header must not be sent on the cross-site preload.
  EXPECT_FALSE(early_hints_target_had_dice_request_header_);
  EXPECT_EQ(0, reconcilor_blocked_count_);

  // The signed-in state must be unchanged.
  EXPECT_EQ(GetMainAccountID(), GetIdentityManager()->GetPrimaryAccountId(
                                    signin::ConsentLevel::kSignin));
  EXPECT_TRUE(
      GetIdentityManager()->HasAccountWithRefreshToken(GetMainAccountID()));
  EXPECT_FALSE(
      GetIdentityManager()->HasAccountWithRefreshTokenInPersistentErrorState(
          GetMainAccountID()));
  EXPECT_TRUE(GetIdentityManager()->HasAccountWithRefreshToken(
      GetSecondaryAccountID()));
  EXPECT_EQ(0, token_revoked_notification_count_);
}

// A preload whose response carries a Dice SIGNIN header must not add an
// account to the profile.
IN_PROC_BROWSER_TEST_F(DiceEarlyHintsBrowserTest, PreloadCannotSignIn) {
  NavigateToPageWithEarlyHints(kEarlyHintsSigninAction);

  // The Dice request header must not be sent on the cross-site preload.
  EXPECT_FALSE(early_hints_target_had_dice_request_header_);
  EXPECT_EQ(0, reconcilor_blocked_count_);

  // The authorization code must not be exchanged, and no account added.
  EXPECT_EQ(0u,
            DiceResponseHandlerFactory::GetForProfile(browser()->GetProfile())
                ->GetPendingDiceTokenFetchersCountForTesting());
  EXPECT_FALSE(token_requested_);
  EXPECT_TRUE(GetIdentityManager()->GetAccountsWithRefreshTokens().empty());
}

// Checks that Dice request header is not set from request from WebUI.
// See https://crbug.com/40391545
#if BUILDFLAG(IS_WIN)
IN_PROC_BROWSER_TEST_F(DiceBrowserTest, NoDiceFromWebUI) {
  // Navigate to Gaia and from the native tab, which uses an extension.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL("chrome:chrome-signin?reason=6")));

  // Check that the request had no Dice request header.
  if (dice_request_header_.empty()) {
    WaitForClosure(&chrome_signin_embedded_quit_closure_);
  }
  EXPECT_EQ(kNoDiceRequestHeader, dice_request_header_);
  EXPECT_EQ(0, reconcilor_blocked_count_);
  WaitForReconcilorUnblockedCount(0);
}
#endif

// Tests that turning off Dice via preferences works when singed out.
IN_PROC_BROWSER_TEST_F(DiceBrowserTest, PRE_TurnOffDice_SignedOut) {
  ASSERT_FALSE(
      GetIdentityManager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  ASSERT_TRUE(AccountConsistencyModeManager::IsDiceEnabledForProfile(
      browser()->GetProfile()));

  // Turn off Dice for this profile.
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      prefs::kSigninAllowedOnNextStartup, false);
}

IN_PROC_BROWSER_TEST_F(DiceBrowserTest, TurnOffDice_SignedOut) {
  // Check that Dice is disabled.
  EXPECT_FALSE(
      browser()->GetProfile()->GetPrefs()->GetBoolean(prefs::kSigninAllowed));
  EXPECT_FALSE(browser()->GetProfile()->GetPrefs()->GetBoolean(
      prefs::kSigninAllowedOnNextStartup));
  EXPECT_FALSE(AccountConsistencyModeManager::IsDiceEnabledForProfile(
      browser()->GetProfile()));

  EXPECT_FALSE(
      GetIdentityManager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));

  // Navigate to Gaia and sign in.
  NavigateToURL(kSigninURL);
  // Check that the Dice request header was not sent.
  EXPECT_EQ(kNoDiceRequestHeader, dice_request_header_);
  EXPECT_EQ(0, reconcilor_blocked_count_);
  WaitForReconcilorUnblockedCount(0);
}

// Tests that turning off Dice via preferences works when signed in.
//
// Regression test for crbug.com/40794285
IN_PROC_BROWSER_TEST_F(DiceBrowserTest, PRE_TurnOffDice_SignedIn) {
  ASSERT_NO_FATAL_FAILURE(SetupSignedInAccounts());

  ASSERT_TRUE(
      GetIdentityManager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  ASSERT_TRUE(AccountConsistencyModeManager::IsDiceEnabledForProfile(
      browser()->GetProfile()));

  // Turn off Dice for this profile.
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      prefs::kSigninAllowedOnNextStartup, false);
}

IN_PROC_BROWSER_TEST_F(DiceBrowserTest, TurnOffDice_SignedIn) {
  // Check that Dice is disabled.
  EXPECT_FALSE(
      browser()->GetProfile()->GetPrefs()->GetBoolean(prefs::kSigninAllowed));
  EXPECT_FALSE(browser()->GetProfile()->GetPrefs()->GetBoolean(
      prefs::kSigninAllowedOnNextStartup));
  EXPECT_FALSE(AccountConsistencyModeManager::IsDiceEnabledForProfile(
      browser()->GetProfile()));

  EXPECT_FALSE(
      GetIdentityManager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  EXPECT_FALSE(
      GetIdentityManager()->HasAccountWithRefreshToken(GetMainAccountID()));
  EXPECT_TRUE(GetIdentityManager()->GetAccountsWithRefreshTokens().empty());

  // Navigate to Gaia and sign in.
  NavigateToURL(kSigninURL);
  // Check that the Dice request header was not sent.
  EXPECT_EQ(kNoDiceRequestHeader, dice_request_header_);
  EXPECT_EQ(0, reconcilor_blocked_count_);
  WaitForReconcilorUnblockedCount(0);
}

// Checks that Dice is disabled in incognito mode.
IN_PROC_BROWSER_TEST_F(DiceBrowserTest, Incognito) {
  BrowserWindowInterface* incognito_browser = CreateBrowserWindowForTesting(
      BrowserWindowCreateParams(browser()->GetProfile()->GetPrimaryOTRProfile(
                                    /*create_if_needed=*/true),
                                /*from_user_gesture=*/true));

  // Check that Dice is disabled.
  EXPECT_FALSE(AccountConsistencyModeManager::IsDiceEnabledForProfile(
      incognito_browser->GetProfile()));
}

// Tests that the profile is signed in if the ENABLE_SYNC response is received
// after the refresh token.
IN_PROC_BROWSER_TEST_F(DiceBrowserTest, SignInAfterToken) {
  base::HistogramTester histogram_tester;
  EXPECT_EQ(0, reconcilor_started_count_);

  // Signin using the Chrome Sync endpoint.
  signin_metrics::AccessPoint access_point =
      signin_metrics::AccessPoint::kSettings;
  SigninViewController::From(browser())->ShowEnableHistorySyncTab(
      access_point,
      signin_metrics::PromoAction::PROMO_ACTION_NEW_ACCOUNT_NO_EXISTING_ACCOUNT,
      /*email_hint=*/std::string());

  // Receive token.
  EXPECT_FALSE(
      GetIdentityManager()->HasAccountWithRefreshToken(GetMainAccountID()));
  SendRefreshTokenResponse();
  EXPECT_TRUE(
      GetIdentityManager()->HasAccountWithRefreshToken(GetMainAccountID()));

  // Receive ENABLE_SYNC.
  SendEnableSyncResponse();

  // Check that the Dice request header was sent, with signout confirmation.
  ExpectDiceRequestHeader(GaiaId());

  content::WebContents* tab_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  base::RunLoop ntp_run_loop;
  content::DidFinishNavigationObserver ntp_url_observer(
      tab_contents,
      base::BindLambdaForTesting(
          [&ntp_run_loop](content::NavigationHandle* navigation_handle) {
            const GURL& url = navigation_handle->GetURL();
            // Some test flags (e.g. ForceWebRequestProxyForTest) can change
            // whether the reported NTP URL is chrome://newtab or
            // chrome://new-tab-page.
            if (url == chrome::ChromeUINewTabPageURLAsGURL() ||
                url == chrome::ChromeUINewTabURLAsGURL()) {
              ntp_run_loop.Quit();
            }
          }));

  WaitForSigninSucceeded();
  EXPECT_EQ(GetMainAccountID(), GetIdentityManager()->GetPrimaryAccountId(
                                    signin::ConsentLevel::kSignin));
  histogram_tester.ExpectUniqueSample("Signin.SignIn.Completed", access_point,
                                      1);

  EXPECT_EQ(1, reconcilor_blocked_count_);
  WaitForReconcilorUnblockedCount(1);
  EXPECT_EQ(1, reconcilor_started_count_);

  // Check that the tab was navigated to the NTP.
  ntp_run_loop.Run();

  // Expect that metrics related to the browser signin stage are recorded.
  histogram_tester.ExpectBucketCount(
      "Signin.SigninManager.SetPrimaryAccountSigninInStage",
      PrimaryAccountSettingGaiaIntegrationState::kOnTokenExchangeSuccess,
      /*expected_count=*/1);
  histogram_tester.ExpectBucketCount(
      "Signin.SigninManager.SetPrimaryAccountSigninInStage",
      PrimaryAccountSettingGaiaIntegrationState::kOnSyncHeaderReceived,
      /*expected_count=*/1);
  // The interception bubble should not have been shown.
  histogram_tester.ExpectBucketCount(
      "Signin.Intercept.HeuristicOutcome",
      SigninInterceptionHeuristicOutcome::kInterceptChromeSignin, 0);
  // A Sync header on time event has been recorded.
  histogram_tester.ExpectUniqueSample("Signin.SigninManager.SyncHeaderTimeout",
                                      false, 1);

  // Both LST and Sync Header are received so their time difference must be
  // recorded.
  histogram_tester.ExpectTotalCount(
      "Signin.SigninManager.SyncHeaderArrivalTimeWindowAfterLst", 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.DiceResponseHeader.IsOutermostMainFrame.Signin", true, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.DiceResponseHeader.IsOutermostMainFrame.EnableSync", true, 1);
}

// Tests that the account is signed in if the ENABLE_SYNC response is received
// before the refresh token, and the history sync opt-in is offered.
// https://crbug.com/40692152
IN_PROC_BROWSER_TEST_F(DiceBrowserTest, ProfileSignInBeforeToken) {
  base::HistogramTester histogram_tester;
  EXPECT_EQ(0, reconcilor_started_count_);

  ui_test_utils::UrlLoadObserver enable_sync_url_observer(
      https_server_.GetURL(kEnableSyncURL));

  // Signin using the Chrome Sync endpoint.
  SigninViewController::From(browser())->ShowEnableHistorySyncTab(
      signin_metrics::AccessPoint::kSettings,
      signin_metrics::PromoAction::PROMO_ACTION_NEW_ACCOUNT_NO_EXISTING_ACCOUNT,
      /*email_hint=*/std::string());

  // Receive ENABLE_SYNC.
  SendEnableSyncResponse();
  // Wait for the page to be fully loaded.
  enable_sync_url_observer.Wait();

  // Receive token.
  EXPECT_FALSE(
      GetIdentityManager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  EXPECT_FALSE(
      GetIdentityManager()->HasAccountWithRefreshToken(GetMainAccountID()));
  SendRefreshTokenResponse();

  ui_test_utils::UrlLoadObserver ntp_url_observer(
      (chrome::ChromeUINewTabURLAsGURL()));

  EXPECT_EQ(1, reconcilor_blocked_count_);
  WaitForReconcilorUnblockedCount(1);
  EXPECT_EQ(1, reconcilor_started_count_);

  // Check that the tab was navigated to the NTP.
  ntp_url_observer.Wait();

  EXPECT_TRUE(
      GetIdentityManager()->HasAccountWithRefreshToken(GetMainAccountID()));
  EXPECT_EQ(GetMainAccountID(), GetIdentityManager()->GetPrimaryAccountId(
                                    signin::ConsentLevel::kSignin));

  AddCanShowHistorySyncOptInsWithoutMinorModeCapability(GetIdentityManager());

  // Check that the Dice request header was sent, with signout confirmation.
  ExpectDiceRequestHeader(GaiaId());

  ASSERT_TRUE(base::test::RunUntil([&] {
    return SigninViewController::From(browser())->ShowsModalDialog();
  }));
  EXPECT_TRUE(login_ui_test_utils::ConfirmHistorySyncOptinDialog(browser()));
  EXPECT_EQ(signin::ConsentLevel::kSignin,
            signin::GetPrimaryAccountConsentLevel(GetIdentityManager()));
  EXPECT_TRUE(SyncServiceFactory::GetForProfile(browser()->GetProfile())
                  ->GetUserSettings()
                  ->GetSelectedTypes()
                  .Has(syncer::UserSelectableType::kHistory));

  // The interception bubble should not have been shown.
  histogram_tester.ExpectBucketCount(
      "Signin.Intercept.HeuristicOutcome",
      SigninInterceptionHeuristicOutcome::kInterceptChromeSignin, 0);
  // A Sync header on time event has been recorded.
  histogram_tester.ExpectUniqueSample("Signin.SigninManager.SyncHeaderTimeout",
                                      false, 1);
  // Both LST and Sync Header are received so their time difference must be
  // recorded.
  histogram_tester.ExpectTotalCount(
      "Signin.SigninManager.SyncHeaderArrivalTimeWindowAfterLst", 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.DiceResponseHeader.IsOutermostMainFrame.Signin", true, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.DiceResponseHeader.IsOutermostMainFrame.EnableSync", true, 1);
}

class DiceBrowserSiginInInterceptionInteractiveTest
    : public InteractiveBrowserTestMixin<DiceBrowserTest> {
 public:
  void WaitForHistogramSample(std::string_view histogram_name,
                              base::HistogramBase::Sample32 sample,
                              base::HistogramBase::Count32 expected_count,
                              const base::HistogramTester& histogram_tester) {
    // Continue if histogram was already recorded.
    if (histogram_tester.GetBucketCount(histogram_name, sample) ==
        expected_count) {
      return;
    }
    // Else, wait until the histogram bucket is recorded.
    base::RunLoop run_loop;
    auto histogram_observer = std::make_unique<
        base::StatisticsRecorder::ScopedHistogramSampleObserver>(
        histogram_name,
        base::BindLambdaForTesting([&](std::string_view histogram_name,
                                       uint64_t name_hash,
                                       base::HistogramBase::Sample32 sample) {
          if (histogram_tester.GetBucketCount(histogram_name, sample) ==
              expected_count) {
            run_loop.Quit();
          }
        }));
    run_loop.Run();
  }
};

// Tests that the Uno interception bubble may be shown if the Sync header
// has not arrived within a timeout window.
IN_PROC_BROWSER_TEST_F(DiceBrowserSiginInInterceptionInteractiveTest,
                       ShowsUnoBubbleWhenSyncHeaderArrivalExceedsTimeout) {
  base::HistogramTester histogram_tester;
  EXPECT_EQ(0, reconcilor_started_count_);
  auto uno_bubble_retry_delay = base::Milliseconds(500);
  auto scoped_interception_bubble_delay =
      DiceTabHelper::SetScopedInterceptionBubbleTimerForTesting(
          uno_bubble_retry_delay);

  // Signin using the Chrome Sync endpoint.
  signin_metrics::AccessPoint access_point =
      signin_metrics::AccessPoint::kSettings;
  SigninViewController::From(browser())->ShowEnableHistorySyncTab(
      access_point,
      signin_metrics::PromoAction::PROMO_ACTION_NEW_ACCOUNT_NO_EXISTING_ACCOUNT,
      /*email_hint=*/std::string());

  // Receive token.
  EXPECT_FALSE(
      GetIdentityManager()->HasAccountWithRefreshToken(GetMainAccountID()));
  SendRefreshTokenResponse();
  EXPECT_TRUE(
      GetIdentityManager()->HasAccountWithRefreshToken(GetMainAccountID()));

  AccountInfo account_info =
      signin::MakeAccountAvailable(GetIdentityManager(), main_email_);
  UpdateAccountInfoForAccount(account_info);

  auto* interceptor =
      DiceWebSigninInterceptorFactory::GetForProfile(browser()->GetProfile());
  // Wait for the first interception attempt to be triggered. It should not be
  // intercepted.
  WaitForHistogramSample(
      "Signin.Intercept.HeuristicOutcome",
      static_cast<base::HistogramBase::Sample32>(
          SigninInterceptionHeuristicOutcome::kAbortChromeSignin),
      1, histogram_tester);

  // On timeout, the second interception attempt should succeed and display the
  // interception bubble.
  RunTestSequence(WaitForShow(
      DiceWebSigninInterceptionBubbleView::kDiceWebSigninInterceptionBubble));

  EXPECT_TRUE(interceptor->has_interception_bubble_handle_for_testing());
  histogram_tester.ExpectBucketCount(
      "Signin.Intercept.HeuristicOutcome",
      SigninInterceptionHeuristicOutcome::kInterceptChromeSignin, 1);
  histogram_tester.ExpectUniqueSample("Signin.SigninManager.SyncHeaderTimeout",
                                      true, 1);

  // The sync header was not received so the histogram recording it's time
  // difference from the LST is not recorded.
  histogram_tester.ExpectTotalCount(
      "Signin.SigninManager.SyncHeaderArrivalTimeWindowAfterLst", 0);
}

// Enables the account preview for the Chrome Signin (UNO) bubble, with a fake
// `AccountPreviewService` that holds the preview callback until the test
// releases it. This allows controlling the window between the interceptor
// deciding to show the UNO bubble and the bubble actually being shown.
class DiceBrowserSigninInterceptionWithAccountPreviewTest
    : public DiceBrowserSiginInInterceptionInteractiveTest {
 public:
  DiceBrowserSigninInterceptionWithAccountPreviewTest() {
    // Long fetch timeout so that the bubble is only shown when the test
    // releases the preview callback.
    feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/
        {{switches::kEnableAccountPreviewPreferredAccount, {}},
         {switches::kEnableAccountPreviewPreferredAccountIntercept,
          {{switches::kAccountPreviewPreferredAccountInterceptFetchTimeout.name,
            "60s"}}}},
        /*disabled_features=*/{});
  }

  void SetUpInProcessBrowserTestFixture() override {
    DiceBrowserSiginInInterceptionInteractiveTest::
        SetUpInProcessBrowserTestFixture();
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(
                base::BindRepeating([](content::BrowserContext* context) {
                  AccountPreviewServiceFactory::GetInstance()
                      ->SetTestingFactory(
                          context,
                          base::BindRepeating(
                              [](content::BrowserContext*)
                                  -> std::unique_ptr<KeyedService> {
                                auto service = std::make_unique<
                                    signin::TestAccountPreviewService>();
                                service->set_defer_callbacks(true);
                                return service;
                              }));
                }));
  }

  signin::TestAccountPreviewService* account_preview_service() {
    return static_cast<signin::TestAccountPreviewService*>(
        AccountPreviewServiceFactory::GetForProfile(browser()->GetProfile()));
  }

  DiceWebSigninInterceptor* interceptor() {
    return DiceWebSigninInterceptorFactory::GetForProfile(
        browser()->GetProfile());
  }

  // Completes the token exchange and provides the account info needed by the
  // interceptor.
  void CompleteTokenExchange() {
    SendRefreshTokenResponse();
    ASSERT_TRUE(
        GetIdentityManager()->HasAccountWithRefreshToken(GetMainAccountID()));
    AccountInfo account_info =
        GetIdentityManager()->FindExtendedAccountInfoByAccountId(
            GetMainAccountID());
    ASSERT_FALSE(account_info.IsEmpty());
    UpdateAccountInfoForAccount(account_info);
  }

  // Waits until the interceptor chose the UNO bubble and is waiting for the
  // account preview data before showing it.
  void WaitForUnoBubblePendingOnAccountPreview(
      const base::HistogramTester& histogram_tester) {
    WaitForHistogramSample(
        "Signin.Intercept.HeuristicOutcome",
        static_cast<base::HistogramBase::Sample32>(
            SigninInterceptionHeuristicOutcome::kInterceptChromeSignin),
        1, histogram_tester);
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return account_preview_service()->has_pending_callback(); }));
    ASSERT_FALSE(interceptor()->has_interception_bubble_handle_for_testing());
    ASSERT_FALSE(
        GetIdentityManager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  }

  // Sends the ENABLE_SYNC header while the account preview fetch is still
  // pending.
  void SignInWithEnableSyncDuringAccountPreviewFetch() {
    SendEnableSyncResponse();
    WaitForSigninSucceeded();
    ASSERT_EQ(GetMainAccountID(), GetIdentityManager()->GetPrimaryAccountId(
                                      signin::ConsentLevel::kSignin));
    ASSERT_TRUE(account_preview_service()->has_pending_callback());
  }

  // Completes the account preview fetch and checks the status of the Uno
  // bubble. `TriggerCallback()` runs the preview callback synchronously, and
  // the interceptor synchronously shows the bubble or aborts, so no wait is
  // needed.
  void CompleteAccountPreviewAndExpectNoUnoBubble(
      const base::HistogramTester& histogram_tester) {
    ASSERT_TRUE(account_preview_service()->has_pending_callback());
    account_preview_service()->TriggerCallback(
        signin::AccountPreviewService::AccountPreviewPreference());

    EXPECT_FALSE(interceptor()->has_interception_bubble_handle_for_testing())
        << "The UNO bubble is shown although the user is signed in.";
    EXPECT_FALSE(interceptor()->is_interception_in_progress());
    EXPECT_TRUE(
        GetIdentityManager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
    histogram_tester.ExpectUniqueSample(
        "Signin.Intercept.ChromeSignin.BubbleIneligibleBeforeShow",
        /*sample=*/true, /*expected_bucket_count=*/1);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  base::CallbackListSubscription create_services_subscription_;
};

// Regression test for crbug.com/556653119: In a Chrome sign-in tab if
// 1) the ENABLE_SYNC header is late and the interception retries
// the uno bubble and
// 2) the ENABLE_SYNC header arrived while the account preview is being fetched,
// the UNO bubble must not be shown afterwards.
IN_PROC_BROWSER_TEST_F(DiceBrowserSigninInterceptionWithAccountPreviewTest,
                       NoUnoBubbleWhenSignedInDuringPreviewFetchOnBubbleRetry) {
  base::HistogramTester histogram_tester;
  auto scoped_interception_bubble_delay =
      DiceTabHelper::SetScopedInterceptionBubbleTimerForTesting(
          base::Milliseconds(100));

  SigninViewController::From(browser())->ShowEnableHistorySyncTab(
      signin_metrics::AccessPoint::kSettings,
      signin_metrics::PromoAction::PROMO_ACTION_NEW_ACCOUNT_NO_EXISTING_ACCOUNT,
      /*email_hint=*/std::string());
  DiceTabHelper* tab_helper = DiceTabHelper::FromWebContents(
      browser()->tab_strip_model()->GetActiveWebContents());
  ASSERT_TRUE(tab_helper);
  ASSERT_TRUE(tab_helper->IsChromeSigninInProgress());

  CompleteTokenExchange();
  // First attempt: aborted, this is a Chrome sign-in tab.
  WaitForHistogramSample(
      "Signin.Intercept.HeuristicOutcome",
      static_cast<base::HistogramBase::Sample32>(
          SigninInterceptionHeuristicOutcome::kAbortChromeSignin),
      1, histogram_tester);
  // Retry: the ENABLE_SYNC header did not arrive in time.
  WaitForHistogramSample("Signin.SigninManager.SyncHeaderTimeout",
                         /*sample=*/true, /*expected_count=*/1,
                         histogram_tester);
  WaitForUnoBubblePendingOnAccountPreview(histogram_tester);

  SignInWithEnableSyncDuringAccountPreviewFetch();
  CompleteAccountPreviewAndExpectNoUnoBubble(histogram_tester);
}

// Regression test for crbug.com/556653119:
// 1) If the Chrome sign-in endpoint is used in a regular tab (no dice tab
// helper), resulting in a sign-in interception and 2) then the ENABLE_SYNC
// header arrives and signs the user in while the account preview is in
// progress, the UNO bubble must not be shown.
IN_PROC_BROWSER_TEST_F(DiceBrowserSigninInterceptionWithAccountPreviewTest,
                       NoUnoBubbleWhenSignedInDuringPreviewFetchFromWebTab) {
  base::HistogramTester histogram_tester;

  // Direct navigation to the sign-in Gaia point that will sends back an
  // ENABLE_SYNC header.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), https_server_.GetURL(kChromeSyncEndpointURL),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_NO_WAIT);
  ASSERT_FALSE(DiceTabHelper::FromWebContents(
      browser()->tab_strip_model()->GetActiveWebContents()));

  CompleteTokenExchange();
  WaitForUnoBubblePendingOnAccountPreview(histogram_tester);
  histogram_tester.ExpectBucketCount(
      "Signin.Intercept.HeuristicOutcome",
      SigninInterceptionHeuristicOutcome::kAbortChromeSignin, 0);

  SignInWithEnableSyncDuringAccountPreviewFetch();
  CompleteAccountPreviewAndExpectNoUnoBubble(histogram_tester);
}

// Observes whether the refresh token of `account_id` was removed from an
// `IdentityManager`, e.g. when the account is moved to another profile.
class RefreshTokenRemovedStateObserver
    : public ui::test::ObservationStateObserver<
          bool,
          signin::IdentityManager,
          signin::IdentityManager::Observer> {
 public:
  RefreshTokenRemovedStateObserver(signin::IdentityManager* identity_manager,
                                   const CoreAccountId& account_id)
      : ObservationStateObserver(identity_manager), account_id_(account_id) {}

  // ui::test::ObservationStateObserver:
  bool GetStateObserverInitialState() const override {
    return !source()->HasAccountWithRefreshToken(account_id_);
  }

  // signin::IdentityManager::Observer:
  void OnRefreshTokenUpdatedForAccount(
      const CoreAccountInfo& account_info) override {
    if (account_info.account_id == account_id_) {
      OnStateObserverStateChanged(false);
    }
  }
  void OnRefreshTokenRemovedForAccount(
      const CoreAccountId& account_id) override {
    if (account_id == account_id_) {
      OnStateObserverStateChanged(true);
    }
  }
  void OnIdentityManagerShutdown(
      signin::IdentityManager* identity_manager) override {
    OnObservationStateObserverSourceDestroyed();
  }

 private:
  const CoreAccountId account_id_;
};

// Tests accepting the interception bubbles shown by the interception retry on a
// Chrome sign-in tab, when the ENABLE_SYNC header waiting times out.
//
// On a Chrome sign-in tab, the first interception attempt is aborted, and the
// Dice sign-in session completes right after the token exchange, while no
// interception is in progress. Accepting a bubble shown by the retry must
// proceed rather than wait for the session completion forever.
// Regression test for crbug.com/577057774.
class DiceBrowserSigninInterceptionOnRetryTest
    : public DiceBrowserSiginInInterceptionInteractiveTest {
 public:
  // Adds an entry for a new profile path to the `ProfileAttributesStorage`,
  // with the Gaia ID and email of the main account. This only adds metadata:
  // the profile is not created or loaded, and has no account nor primary
  // account. It is enough for the interceptor to offer to switch to that
  // profile when the main account signs in in the current profile.
  void AddOtherProfileEntryForMainAccount() {
    ProfileManager* profile_manager = g_browser_process->profile_manager();
    const base::FilePath profile_path =
        profile_manager->GenerateNextProfileDirectoryPath();
    ProfileAttributesInitParams params;
    params.profile_path = profile_path;
    params.profile_name = u"ExistingProfile";
    params.gaia_id = signin::GetTestGaiaIdForEmail(main_email_);
    params.user_name = base::UTF8ToUTF16(main_email_);
    profile_manager->GetProfileAttributesStorage().AddProfile(
        std::move(params));
  }

  // Signs in with the main account from a Chrome sign-in tab. The ENABLE_SYNC
  // header is not received, so the interception is retried when the retry
  // timer fires. Waits until the first interception attempt is aborted, and
  // returns the main account.
  CoreAccountId SigninWithMainAccountInChromeSigninTab(
      const base::HistogramTester& histogram_tester) {
    // Sign in from a Chrome sign-in entry point (e.g. the profile menu).
    SigninViewController::From(browser())->ShowEnableHistorySyncTab(
        signin_metrics::AccessPoint::kProfileMenuPrimaryButton,
        signin_metrics::PromoAction::
            PROMO_ACTION_NEW_ACCOUNT_NO_EXISTING_ACCOUNT,
        /*email_hint=*/std::string());
    // Receive the token and the account info.
    SendRefreshTokenResponse();
    const CoreAccountId account_id = GetMainAccountID();
    EXPECT_TRUE(GetIdentityManager()->HasAccountWithRefreshToken(account_id));
    UpdateAccountInfoForAccount(
        GetIdentityManager()->FindExtendedAccountInfoByAccountId(account_id));

    // The first interception attempt is aborted because this is a Chrome
    // sign-in tab.
    WaitForHistogramSample(
        "Signin.Intercept.HeuristicOutcome",
        static_cast<base::HistogramBase::Sample32>(
            SigninInterceptionHeuristicOutcome::kAbortChromeSignin),
        1, histogram_tester);
    return account_id;
  }

  // Waits for the interception bubble shown by the retry, checks that its
  // heuristic outcome is `expected_outcome`, and clicks its accept button.
  // Then waits until `account_id` is moved out of the profile of
  // `identity_manager`.
  void AcceptInterceptionBubbleShownOnRetry(
      SigninInterceptionHeuristicOutcome expected_outcome,
      const base::HistogramTester& histogram_tester,
      signin::IdentityManager* identity_manager,
      const CoreAccountId& account_id) {
    DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kBubbleWebContentsId);
    DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(RefreshTokenRemovedStateObserver,
                                        kAccountRemovedFromProfile);
    const DeepQuery kAcceptButton = {"dice-web-signin-intercept-app",
                                     "#acceptButton"};

    RunTestSequence(
        ObserveState(kAccountRemovedFromProfile,
                     std::make_unique<RefreshTokenRemovedStateObserver>(
                         identity_manager, account_id)),
        // The account is in the profile before the bubble is accepted.
        CheckState(kAccountRemovedFromProfile, false),
        // The retry shows the interception bubble.
        WaitForShow(DiceWebSigninInterceptionBubbleView::
                        kDiceWebSigninInterceptionBubble),
        CheckResult(
            [&]() {
              return histogram_tester.GetBucketCount(
                  "Signin.Intercept.HeuristicOutcome", expected_outcome);
            },
            1),
        // Click the accept button of the bubble.
        InstrumentNonTabWebView(kBubbleWebContentsId,
                                DiceWebSigninInterceptionBubbleView::
                                    kDiceWebSigninInterceptionBubble),
        WaitForJsResultAt(kBubbleWebContentsId, kAcceptButton,
                          "el => !el.disabled", true,
                          /*element_must_be_present_at_start=*/false),
        ExecuteJsAt(kBubbleWebContentsId, kAcceptButton, "el => el.click()",
                    ExecuteJsMode::kFireAndForget),
        // The account is moved out of the current profile.
        WaitForState(kAccountRemovedFromProfile, true));
  }
};

// Tests accepting the profile switch bubble, offering to switch to another
// profile of the main account.
//
// The test ends once the account is moved. The rest of the flow (moving the
// sign-in tab to the other profile) only happens once the account is in the
// cookies of the other profile, which never happens in this test (the fake Gaia
// does not support adding accounts to the cookies), and is cancelled by the
// teardown.
IN_PROC_BROWSER_TEST_F(DiceBrowserSigninInterceptionOnRetryTest,
                       AcceptProfileSwitchBubbleShownOnRetry) {
  base::HistogramTester histogram_tester;
  auto scoped_interception_bubble_delay =
      DiceTabHelper::SetScopedInterceptionBubbleTimerForTesting(
          base::Milliseconds(100));
  AddOtherProfileEntryForMainAccount();

  const CoreAccountId account_id =
      SigninWithMainAccountInChromeSigninTab(histogram_tester);
  AcceptInterceptionBubbleShownOnRetry(
      SigninInterceptionHeuristicOutcome::kInterceptProfileSwitch,
      histogram_tester, GetIdentityManager(), account_id);
}

// Tests that user is signed in to the browser when the Dice "add account" tab
// is used.
IN_PROC_BROWSER_TEST_F(DiceBrowserTest, BrowserSignInFromAddAccountTab) {
  base::HistogramTester histogram_tester;
  // Signin using the Add account endpoint.
  SigninViewController::From(browser())->ShowDiceAddAccountTab(
      signin_metrics::AccessPoint::kAddressBubble,
      /*email_hint=*/std::string());

  DiceTabHelper* tab_helper = DiceTabHelper::FromWebContents(
      browser()->tab_strip_model()->GetActiveWebContents());
  ASSERT_TRUE(tab_helper);
  EXPECT_EQ(signin_metrics::Reason::kSigninPrimaryAccount,
            tab_helper->signin_reason());
  EXPECT_TRUE(tab_helper->IsChromeSigninInProgress());

  // Receive token.
  EXPECT_FALSE(
      GetIdentityManager()->HasAccountWithRefreshToken(GetMainAccountID()));
  SendRefreshTokenResponse();
  EXPECT_TRUE(
      GetIdentityManager()->HasAccountWithRefreshToken(GetMainAccountID()));

  // Interception is aborted because this is a Chrome sign-in tab.
  histogram_tester.ExpectBucketCount(
      "Signin.Intercept.HeuristicOutcome",
      SigninInterceptionHeuristicOutcome::kAbortChromeSignin, 1);

  // Receive ENABLE_SYNC.
  SendEnableSyncResponse();

  WaitForSigninSucceeded();
  EXPECT_TRUE(
      GetIdentityManager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  histogram_tester.ExpectBucketCount(
      "Signin.SigninManager.SetPrimaryAccountSigninInStage",
      PrimaryAccountSettingGaiaIntegrationState::kOnTokenExchangeSuccess,
      /*expected_count=*/1);
  histogram_tester.ExpectBucketCount(
      "Signin.SigninManager.SetPrimaryAccountSigninInStage",
      PrimaryAccountSettingGaiaIntegrationState::kOnSyncHeaderReceived,
      /*expected_count=*/1);
}

// Tests that a signed in user gets the history sync optin dialog,
// after Sync an ENABLE_SYNC response and the user is not syncing
// history. Accepting the dialog results in enabling the history
// sync preference.
IN_PROC_BROWSER_TEST_F(DiceBrowserTest, EnableHistorySyncOptin) {
  base::HistogramTester histogram_tester;
  EXPECT_EQ(0, reconcilor_started_count_);

  // Signin from the settings page.
  signin_metrics::AccessPoint access_point =
      signin_metrics::AccessPoint::kSettings;
  SigninViewController::From(browser())->ShowEnableHistorySyncTab(
      access_point,
      signin_metrics::PromoAction::PROMO_ACTION_NEW_ACCOUNT_NO_EXISTING_ACCOUNT,
      /*email_hint=*/std::string());

  // Receive token.
  SendRefreshTokenResponse();
  // Receive ENABLE_SYNC.
  SendEnableSyncResponse();
  WaitForSigninSucceeded();

  EXPECT_EQ(GetMainAccountID(), GetIdentityManager()->GetPrimaryAccountId(
                                    signin::ConsentLevel::kSignin));

  // Disable all user selectable types.
  auto* sync_service =
      SyncServiceFactory::GetForProfile(browser()->GetProfile());
  sync_service->GetUserSettings()->SetSelectedTypes(
      /*sync_everything=*/false, syncer::UserSelectableTypeSet());
  ASSERT_FALSE(sync_service->GetUserSettings()->GetSelectedTypes().Has(
      syncer::UserSelectableType::kHistory));
  ASSERT_FALSE(sync_service->GetUserSettings()->GetSelectedTypes().Has(
      syncer::UserSelectableType::kTabs));
  ASSERT_FALSE(sync_service->GetUserSettings()->GetSelectedTypes().Has(
      syncer::UserSelectableType::kSavedTabGroups));
  histogram_tester.ExpectUniqueSample("Signin.SignIn.Completed", access_point,
                                      1);
  EXPECT_EQ(1, reconcilor_blocked_count_);
  WaitForReconcilorUnblockedCount(1);
  EXPECT_EQ(1, reconcilor_started_count_);

  // Wait until the next modal screen (history sync optin) is present.
  ASSERT_TRUE(base::test::RunUntil([&] {
    return SigninViewController::From(browser())->ShowsModalDialog();
  }));

  // Dismiss the History Sync Optin UI.
  EXPECT_TRUE(login_ui_test_utils::ConfirmHistorySyncOptinDialog(browser()));
  EXPECT_TRUE(sync_service->GetUserSettings()->GetSelectedTypes().Has(
      syncer::UserSelectableType::kHistory));
  EXPECT_TRUE(sync_service->GetUserSettings()->GetSelectedTypes().Has(
      syncer::UserSelectableType::kTabs));
  EXPECT_TRUE(sync_service->GetUserSettings()->GetSelectedTypes().Has(
      syncer::UserSelectableType::kSavedTabGroups));
}

// Regression test for crbug.com/552764207.
// Tests that the history sync optin dialog is not shown (and the browser does
// not crash) when a concurrent sign-in flow made a different account primary
// while this Gaia sign-in flow was in progress.
IN_PROC_BROWSER_TEST_F(DiceBrowserTest,
                       NoHistorySyncOptinForNonPrimaryAccount) {
  base::HistogramTester histogram_tester;

  // Signin from the settings page.
  signin_metrics::AccessPoint access_point =
      signin_metrics::AccessPoint::kSettings;
  SigninViewController::From(browser())->ShowEnableHistorySyncTab(
      access_point,
      signin_metrics::PromoAction::PROMO_ACTION_NEW_ACCOUNT_NO_EXISTING_ACCOUNT,
      /*email_hint=*/std::string());

  // Receive token.
  SendRefreshTokenResponse();

  // Simulate a concurrent sign-in flow completing with another account, which
  // becomes the primary account while this flow is still in progress.
  signin::MakePrimaryAccountAvailable(GetIdentityManager(), kSecondaryEmail,
                                      signin::ConsentLevel::kSignin);
  ASSERT_EQ(GetSecondaryAccountID(), GetIdentityManager()->GetPrimaryAccountId(
                                         signin::ConsentLevel::kSignin));

  // Receive ENABLE_SYNC for the account of this flow, which is not the primary
  // account.
  SendEnableSyncResponse();
  ASSERT_TRUE(base::test::RunUntil([&] {
    return histogram_tester.GetBucketCount(
               "Signin.EnableSyncHeader.AccountMatchesPrimaryAccount",
               /*sample=*/false) == 1;
  }));

  // The history sync optin flow is not started and the primary account is
  // unchanged.
  EXPECT_EQ(GetSecondaryAccountID(), GetIdentityManager()->GetPrimaryAccountId(
                                         signin::ConsentLevel::kSignin));
  EXPECT_EQ(nullptr, HistorySyncOptinServiceFactory::GetForProfile(
                         browser()->GetProfile())
                         ->GetHistorySyncOptinHelperForTesting());
  EXPECT_FALSE(SigninViewController::From(browser())->ShowsModalDialog());
}

// Regression test for crbug.com/454921096.
// Tests that if the entry point for a sign in tab is updated to a value
// that should not offer the history sync optin flow, then the initialized
// history sync optin flow is aborted.
IN_PROC_BROWSER_TEST_F(DiceBrowserTest,
                       SkipsHistorySyncScreenOnUnexpectedEntryPoint) {
  EXPECT_EQ(0, reconcilor_started_count_);

  // Open the sign-in tab from the settings page but do not complete the signin.
  signin_metrics::AccessPoint access_point =
      signin_metrics::AccessPoint::kSettings;
  SigninViewController::From(browser())->ShowEnableHistorySyncTab(
      access_point,
      signin_metrics::PromoAction::PROMO_ACTION_NEW_ACCOUNT_NO_EXISTING_ACCOUNT,
      /*email_hint=*/std::string());

  // Open the signin tab from the tabs history page (reuses the previous sign
  // in tab with an updated entry point).
  access_point = signin_metrics::AccessPoint::kRecentTabs;
  signin_ui_util::SignInAndEnableHistorySync(browser(), browser()->GetProfile(),
                                             access_point);
  // Receive token.
  SendRefreshTokenResponse();

  // Receive ENABLE_SYNC.
  SendEnableSyncResponse();
  WaitForSigninSucceeded();

  EXPECT_EQ(GetMainAccountID(), GetIdentityManager()->GetPrimaryAccountId(
                                    signin::ConsentLevel::kSignin));

  EXPECT_EQ(1, reconcilor_blocked_count_);
  WaitForReconcilorUnblockedCount(1);
  EXPECT_EQ(1, reconcilor_started_count_);
  auto* sync_service =
      SyncServiceFactory::GetForProfile(browser()->GetProfile());

  // The history sync screen should not be shown, the history and tabs syncing
  // is auto-enabled post-signin.
  ASSERT_TRUE(base::test::RunUntil([&] {
    return HistorySyncOptinServiceFactory::GetForProfile(
               browser()->GetProfile())
               ->GetHistorySyncOptinHelperForTesting() == nullptr;
  }));
  EXPECT_TRUE(sync_service->GetUserSettings()->GetSelectedTypes().Has(
      syncer::UserSelectableType::kHistory));
  EXPECT_TRUE(sync_service->GetUserSettings()->GetSelectedTypes().Has(
      syncer::UserSelectableType::kTabs));
  EXPECT_TRUE(sync_service->GetUserSettings()->GetSelectedTypes().Has(
      syncer::UserSelectableType::kSavedTabGroups));
}

// Regression test for crbug.com/454293971.
// Tests that when a signed-out user without any account turns on history sync
// from the "Tabs from other devices" page, the sign-in is handled as a Chrome
// sign-in: it is not intercepted as a web sign-in, and history sync is enabled
// once the user is signed in.
IN_PROC_BROWSER_TEST_F(DiceBrowserTest,
                       SignInAndEnableHistorySyncWhenSignedOut) {
  base::HistogramTester histogram_tester;
  ASSERT_TRUE(GetIdentityManager()->GetAccountsWithRefreshTokens().empty());

  signin_ui_util::SignInAndEnableHistorySync(
      browser(), browser()->GetProfile(),
      signin_metrics::AccessPoint::kRecentTabs);

  // Receive token. The web sign-in interceptor aborts, as this is a Chrome
  // sign-in.
  SendRefreshTokenResponse();
  ASSERT_TRUE(base::test::RunUntil([&] {
    return histogram_tester.GetBucketCount(
               "Signin.Intercept.HeuristicOutcome",
               static_cast<base::HistogramBase::Sample32>(
                   SigninInterceptionHeuristicOutcome::kAbortChromeSignin)) ==
           1;
  }));

  // Receive ENABLE_SYNC.
  SendEnableSyncResponse();
  WaitForSigninSucceeded();
  EXPECT_EQ(GetMainAccountID(), GetIdentityManager()->GetPrimaryAccountId(
                                    signin::ConsentLevel::kSignin));
  histogram_tester.ExpectUniqueSample(
      "Signin.Intercept.HeuristicOutcome",
      SigninInterceptionHeuristicOutcome::kAbortChromeSignin, 1);

  // History sync is enabled, without showing the history sync optin screen.
  auto* sync_service =
      SyncServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_TRUE(sync_service->GetUserSettings()->GetSelectedTypes().Has(
      syncer::UserSelectableType::kHistory));
  EXPECT_TRUE(sync_service->GetUserSettings()->GetSelectedTypes().Has(
      syncer::UserSelectableType::kTabs));
  EXPECT_TRUE(sync_service->GetUserSettings()->GetSelectedTypes().Has(
      syncer::UserSelectableType::kSavedTabGroups));
  EXPECT_EQ(nullptr, HistorySyncOptinServiceFactory::GetForProfile(
                         browser()->GetProfile())
                         ->GetHistorySyncOptinHelperForTesting());
  EXPECT_FALSE(SigninViewController::From(browser())->ShowsModalDialog());
}

class DiceBrowserTestWithExplicitSignin : public DiceBrowserTest {
 public:
  // Sets the user choice for Chrome Signin on `main_email_`.
  void SetChromeSigninChoice(ChromeSigninUserChoice choice) {
    SigninPrefs(*browser()->GetProfile()->GetPrefs())
        .SetChromeSigninInterceptionUserChoice(
            signin::GetTestGaiaIdForEmail(main_email_), choice);
  }

  // Signs in `main_email_`.
  void SimulateWebSigninMainAccount() {
    NavigateToURL(kSigninURL);
    SendRefreshTokenResponse();
    WaitForReconcilorUnblockedCount(1);
  }
};

IN_PROC_BROWSER_TEST_F(DiceBrowserTestWithExplicitSignin,
                       SigninWithChoiceRemembered_NoChoiceDefault) {
  // Sign in with no prior user action -- same as
  // `ChromeSigninUserChoice::kNoChoice`.
  SimulateWebSigninMainAccount();

  EXPECT_FALSE(
      GetIdentityManager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  ASSERT_EQ(GetIdentityManager()->GetAccountsWithRefreshTokens().size(), 1u);
  EXPECT_TRUE(gaia::AreEmailsSame(
      GetIdentityManager()->GetAccountsWithRefreshTokens()[0].email,
      main_email_));
}

IN_PROC_BROWSER_TEST_F(DiceBrowserTestWithExplicitSignin,
                       SigninWithChoiceRemembered_NoChoice) {
  // Simulates no previous choice yet.
  SetChromeSigninChoice(ChromeSigninUserChoice::kNoChoice);

  SimulateWebSigninMainAccount();

  EXPECT_FALSE(
      GetIdentityManager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  ASSERT_EQ(GetIdentityManager()->GetAccountsWithRefreshTokens().size(), 1u);
  EXPECT_TRUE(gaia::AreEmailsSame(
      GetIdentityManager()->GetAccountsWithRefreshTokens()[0].email,
      main_email_));
}

IN_PROC_BROWSER_TEST_F(DiceBrowserTestWithExplicitSignin,
                       SigninWithChoiceRemembered_DoNotSignin) {
  // Simulates a previous choice done with do not sign in.
  SetChromeSigninChoice(ChromeSigninUserChoice::kDoNotSignin);

  SimulateWebSigninMainAccount();

  EXPECT_FALSE(
      GetIdentityManager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  ASSERT_EQ(GetIdentityManager()->GetAccountsWithRefreshTokens().size(), 1u);
  EXPECT_TRUE(gaia::AreEmailsSame(
      GetIdentityManager()->GetAccountsWithRefreshTokens()[0].email,
      main_email_));
}

IN_PROC_BROWSER_TEST_F(DiceBrowserTestWithExplicitSignin,
                       SigninWithChoiceRemembered_AlwaysAsk) {
  // Simulates a previous choice done with always ask, expecting the Chrome
  // Signin bubble to show.
  SetChromeSigninChoice(ChromeSigninUserChoice::kAlwaysAsk);

  SimulateWebSigninMainAccount();

  EXPECT_FALSE(
      GetIdentityManager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
}

// TODO(crbug.com/580414545): Re-enable this test.
IN_PROC_BROWSER_TEST_F(DiceBrowserTestWithExplicitSignin,
                       DISABLED_SigninWithChoiceRemembered_Signin) {
  base::HistogramTester histogram_tester;

  // Simulates a previous choice done with Always sign in.
  SetChromeSigninChoice(ChromeSigninUserChoice::kSignin);

  SimulateWebSigninMainAccount();

  EXPECT_TRUE(
      GetIdentityManager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  histogram_tester.ExpectUniqueSample(
      "Signin.SignIn.Offered",
      signin_metrics::AccessPoint::kSigninChoiceRemembered, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SignIn.Started",
      signin_metrics::AccessPoint::kSigninChoiceRemembered, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SignIn.Completed",
      signin_metrics::AccessPoint::kSigninChoiceRemembered, 1);
}

// TODO(crbug.com/580414545): Re-enable this test.
IN_PROC_BROWSER_TEST_F(DiceBrowserTestWithExplicitSignin,
                       DISABLED_AutoSigninWhenAccountAllowedByPattern) {
  g_browser_process->local_state()->SetString(
      prefs::kGoogleServicesUsernamePattern, ".*@gmail.com");

  SetChromeSigninChoice(ChromeSigninUserChoice::kSignin);
  SimulateWebSigninMainAccount();

  EXPECT_EQ(
      GetIdentityManager()->HasPrimaryAccount(signin::ConsentLevel::kSignin),
      true);
  // In auto signin, we don't show a modal, just fail silently
  EXPECT_EQ(SigninViewController::From(browser())->ShowsModalDialog(), false);
}

IN_PROC_BROWSER_TEST_F(
    DiceBrowserTestWithExplicitSignin,
    SigninDisallowedWithSilentFailureWhenAccountNotAllowedByPattern) {
  g_browser_process->local_state()->SetString(
      prefs::kGoogleServicesUsernamePattern, ".*@restricted.com");

  SetChromeSigninChoice(ChromeSigninUserChoice::kSignin);
  SimulateWebSigninMainAccount();

  EXPECT_EQ(
      GetIdentityManager()->HasPrimaryAccount(signin::ConsentLevel::kSignin),
      false);
  // In auto signin, we don't show a modal, just fail silently
  EXPECT_EQ(SigninViewController::From(browser())->ShowsModalDialog(), false);
}

IN_PROC_BROWSER_TEST_F(
    DiceBrowserTestWithExplicitSignin,
    SetPrimaryAccountAfterEnableSyncWhenAccountAllowedByPattern) {
  g_browser_process->local_state()->SetString(
      prefs::kGoogleServicesUsernamePattern, ".*@gmail.com");

  // Signin using the Chrome Sync endpoint.
  signin_metrics::AccessPoint access_point =
      signin_metrics::AccessPoint::kSettings;
  SigninViewController::From(browser())->ShowEnableHistorySyncTab(
      access_point,
      signin_metrics::PromoAction::PROMO_ACTION_NEW_ACCOUNT_NO_EXISTING_ACCOUNT,
      /*email_hint=*/std::string());

  SendRefreshTokenResponse();
  SendEnableSyncResponse();
  WaitForSigninSucceeded();

  EXPECT_EQ(
      GetIdentityManager()->HasPrimaryAccount(signin::ConsentLevel::kSignin),
      true);
}

IN_PROC_BROWSER_TEST_F(
    DiceBrowserTestWithExplicitSignin,
    NoPrimaryAccountChangeAfterEnableSyncWhenAccountDisallowedByPattern) {
  g_browser_process->local_state()->SetString(
      prefs::kGoogleServicesUsernamePattern, ".*@restricted.com");

  // Signin using the Chrome Sync endpoint.
  signin_metrics::AccessPoint access_point =
      signin_metrics::AccessPoint::kSettings;
  SigninViewController::From(browser())->ShowEnableHistorySyncTab(
      access_point,
      signin_metrics::PromoAction::PROMO_ACTION_NEW_ACCOUNT_NO_EXISTING_ACCOUNT,
      /*email_hint=*/std::string());

  // Receive token.
  SendRefreshTokenResponse();

  base::test::TestFuture<Profile*, content::WebContents*, const SigninUIError&>
      show_signin_error_future;
  DiceTabHelper::FromWebContents(
      browser()->GetTabStripModel()->GetActiveWebContents())
      ->UpdateSigninErrorCallback(
          show_signin_error_future.GetRepeatingCallback());

  // Receive ENABLE_SYNC.
  SendEnableSyncResponse();

  std::ignore = show_signin_error_future.Wait();

  EXPECT_EQ(
      GetIdentityManager()->HasPrimaryAccount(signin::ConsentLevel::kSignin),
      false);
}

class DiceBrowserTestWithAutoAcceptFlag
    : public DiceBrowserTestWithExplicitSignin {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    DiceBrowserTestWithExplicitSignin::SetUpCommandLine(command_line);
    command_line->AppendSwitch(switches::kBrowserSigninAutoAccept);
  }
};

IN_PROC_BROWSER_TEST_F(DiceBrowserTestWithAutoAcceptFlag, AutoSignin) {
  base::HistogramTester histogram_tester;

  SimulateWebSigninMainAccount();

  EXPECT_TRUE(
      GetIdentityManager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  histogram_tester.ExpectUniqueSample(
      "Signin.SignIn.Completed",
      signin_metrics::AccessPoint::kSigninChoiceRemembered, 1);

  // Expect that metrics related to the browser signin stage are not recorded
  // for the web sigin case.
  histogram_tester.ExpectTotalCount(
      "Signin.SigninManager.SetPrimaryAccountSigninInStage", 0);
}

class DiceBrowserTestWithChromeSigninIPH
    : public InteractiveFeaturePromoTestMixin<
          DiceBrowserTestWithExplicitSignin> {
 public:
  DiceBrowserTestWithChromeSigninIPH()
      : InteractiveFeaturePromoTestMixin(UseDefaultTrackerAllowingPromos(
            {feature_engagement::
                 kIPHExplicitBrowserSigninPreferenceRememberedFeature})) {}

  void SimulateExtendedAccountInfoFetched() {
    CoreAccountInfo core_account_info =
        GetIdentityManager()->GetPrimaryAccountInfo(
            signin::ConsentLevel::kSignin);
    AccountInfo account_info =
        GetIdentityManager()->FindExtendedAccountInfo(core_account_info);
    account_info = AccountInfo::Builder(account_info)
                       .SetFullName("First Last")
                       .SetGivenName("First")
                       .SetHostedDomain(std::string())
                       .SetAvatarUrl("https://example.com")
                       .Build();
    signin::UpdateAccountInfoForAccount(GetIdentityManager(), account_info);
  }

  void CloseIPH() {
    RunTestSequence(
        PressButton(user_education::HelpBubbleView::kCloseButtonIdForTesting),
        WaitForHide(
            user_education::HelpBubbleView::kHelpBubbleElementIdForTesting),
        CheckResult(
            [this]() {
              return BrowserUserEducationInterface::From(browser())
                  ->IsFeaturePromoActive(
                      feature_engagement::
                          kIPHExplicitBrowserSigninPreferenceRememberedFeature);
            },
            false));
  }

  void SignoutAndResetState() {
    signin::ClearPrimaryAccount(GetIdentityManager());

    // Reset internal state to sign in again.
    token_requested_ = false;
    refresh_token_available_ = false;
    reconcilor_unblocked_count_ = 0;
    reconcilor_blocked_count_ = 0;

    EXPECT_FALSE(
        GetIdentityManager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  }
};

IN_PROC_BROWSER_TEST_F(DiceBrowserTestWithChromeSigninIPH,
                       SigninRememberedIPH) {
  // The IPH can be shown after 14 days. Use 15 in the test to avoid any
  // precision problem.
  base::TimeDelta kIPHReshowDelay = base::Days(15);
  // Simulates a previous choice done with Always sign in.
  SetChromeSigninChoice(ChromeSigninUserChoice::kSignin);

  base::HistogramTester histogram_tester;
  SimulateWebSigninMainAccount();

  EXPECT_TRUE(
      GetIdentityManager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  histogram_tester.ExpectUniqueSample(
      "Signin.SignIn.Completed",
      signin_metrics::AccessPoint::kSigninChoiceRemembered, 1);

  CoreAccountInfo core_account_info =
      GetIdentityManager()->GetPrimaryAccountInfo(
          signin::ConsentLevel::kSignin);
  AccountInfo account_info =
      GetIdentityManager()->FindExtendedAccountInfo(core_account_info);

  // IPH not showing yet, waiting for the name.
  ASSERT_FALSE(account_info.GetGivenName().has_value());
  EXPECT_FALSE(
      BrowserUserEducationInterface::From(browser())->IsFeaturePromoActive(
          feature_engagement::
              kIPHExplicitBrowserSigninPreferenceRememberedFeature));

  // IPH shown after receiving the name.
  SimulateExtendedAccountInfoFetched();
  RunTestSequence(
      WaitForPromo(feature_engagement::
                       kIPHExplicitBrowserSigninPreferenceRememberedFeature));

  // Sign-in once more, the IPH is not shown again.
  CloseIPH();
  SignoutAndResetState();
  SimulateWebSigninMainAccount();
  EXPECT_TRUE(
      GetIdentityManager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  histogram_tester.ExpectUniqueSample(
      "Signin.SignIn.Completed",
      signin_metrics::AccessPoint::kSigninChoiceRemembered, 2);
  SimulateExtendedAccountInfoFetched();
  EXPECT_FALSE(
      BrowserUserEducationInterface::From(browser())->IsFeaturePromoActive(
          feature_engagement::
              kIPHExplicitBrowserSigninPreferenceRememberedFeature));

  // The IPH can be reshown two weeks after the signout.
  RunTestSequence(AdvanceTime(kIPHReshowDelay));
  SignoutAndResetState();
  SimulateWebSigninMainAccount();
  SimulateExtendedAccountInfoFetched();
  // IPH does not reshow yet, because the delay was before the signout event.
  EXPECT_FALSE(
      BrowserUserEducationInterface::From(browser())->IsFeaturePromoActive(
          feature_engagement::
              kIPHExplicitBrowserSigninPreferenceRememberedFeature));
  SignoutAndResetState();
  // Wait 2 weeks after the signout event (by overriding the last signout date).
  SigninPrefs(*browser()->GetProfile()->GetPrefs())
      .SetChromeLastSignoutTime(core_account_info.gaia,
                                base::Time::Now() - kIPHReshowDelay);
  SimulateWebSigninMainAccount();
  SimulateExtendedAccountInfoFetched();
  // IPH can now show again.
  RunTestSequence(
      WaitForPromo(feature_engagement::
                       kIPHExplicitBrowserSigninPreferenceRememberedFeature));
}

namespace {

constexpr char kLinkedSigninURL[] = "/signin/linked";
constexpr std::string_view kLinkedAuthCodePrefix = "linked_auth_code_";

std::optional<std::string> ExtractAuthCodeFromRequest(
    const HttpRequest& request) {
  if (!request.has_content) {
    return std::nullopt;
  }
  base::StringViewPairs pairs;
  base::SplitStringIntoKeyValueViewPairs(request.content, '=', '&', &pairs);
  for (const auto& [key, value] : pairs) {
    if (key == "code" && !value.empty()) {
      return base::UnescapeBinaryURLComponent(
          value, base::UnescapeRule::REPLACE_PLUS_WITH_SPACE);
    }
  }
  return std::nullopt;
}

}  // namespace

// Test fixture for multi-account DICE linked-account flows.
//
// `HandleLinkedSigninRequest()` and `HandleLinkedTokenExchangeRequest()` run on
// the embedded test server's IO thread and are stateless (configured via
// request URL query parameters and auth-code prefixes), posting notifications
// to the UI thread. `pending_token_responses_` is accessed exclusively on the
// UI thread, and `TearDownOnMainThread()` shuts down `https_server_` before
// destruction so the `base::Unretained(this)` handlers cannot outlive this
// fixture.
class DiceLinkedAccountsBrowserTest : public DiceBrowserTest {
 public:
  DiceLinkedAccountsBrowserTest() {
    https_server_.RegisterRequestHandler(base::BindRepeating(
        &DiceLinkedAccountsBrowserTest::HandleLinkedSigninRequest,
        base::Unretained(this)));
    https_server_.RegisterRequestHandler(base::BindRepeating(
        &DiceLinkedAccountsBrowserTest::HandleLinkedTokenExchangeRequest,
        base::Unretained(this)));
  }

 protected:
  void TearDownOnMainThread() override {
    EXPECT_TRUE(https_server_.ShutdownAndWaitUntilComplete());
    pending_token_responses_.clear();
    DiceBrowserTest::TearDownOnMainThread();
  }

  static std::string BuildLinkedSigninURL(
      const std::vector<std::string>& emails,
      std::optional<std::string_view> meta_header = std::nullopt) {
    std::vector<std::string> query_params;
    query_params.reserve(emails.size() + (meta_header.has_value() ? 1 : 0));
    for (const std::string& email : emails) {
      query_params.push_back(base::StrCat(
          {"email=", base::EscapeQueryParamValue(email, /*use_plus=*/true)}));
    }
    if (meta_header.has_value()) {
      query_params.push_back(
          base::StrCat({"meta=", base::EscapeQueryParamValue(
                                     *meta_header, /*use_plus=*/true)}));
    }
    if (query_params.empty()) {
      return kLinkedSigninURL;
    }
    return base::StrCat(
        {kLinkedSigninURL, "?", base::JoinString(query_params, "&")});
  }

  static std::string FormatMetaHeader(std::string_view initiator_email,
                                      bool primary_is_connected) {
    return base::StringPrintf(
        "initiator_id=%s;primary_is_connected=%d",
        signin::GetTestGaiaIdForEmail(std::string(initiator_email))
            .ToString()
            .c_str(),
        primary_is_connected ? 1 : 0);
  }

  CoreAccountId GetAccountIdForEmail(const std::string& email) {
    return GetIdentityManager()->PickAccountIdForAccount(
        signin::GetTestGaiaIdForEmail(email), email);
  }

  bool HasTokenRequest(const std::string& email) const {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    return pending_token_responses_.contains(email);
  }

  void WaitForTokenRequest(const std::string& email) {
    ASSERT_TRUE(base::test::RunUntil([&] { return HasTokenRequest(email); }));
  }

  void SendTokenResponseAndWaitForAdded(const std::string& email) {
    WaitForTokenRequest(email);
    auto node = pending_token_responses_.extract(email);
    ASSERT_TRUE(node);
    std::move(node.mapped()).Run();
    CoreAccountId account_id = GetAccountIdForEmail(email);
    ASSERT_TRUE(base::test::RunUntil([&] {
      return GetIdentityManager()->HasAccountWithRefreshToken(account_id);
    }));
  }

 private:
  static std::string GetAuthCodeForEmail(std::string_view email) {
    return base::StrCat({kLinkedAuthCodePrefix, email});
  }

  std::unique_ptr<HttpResponse> HandleLinkedSigninRequest(
      const HttpRequest& request) {
    if (!net::test_server::ShouldHandle(request, kLinkedSigninURL)) {
      return nullptr;
    }

    std::string header_value = kNoDiceRequestHeader;
    if (auto it = request.headers.find(signin::kDiceRequestHeader);
        it != request.headers.end()) {
      header_value = it->second;
    }
    content::GetUIThreadTaskRunner({})->PostTask(
        FROM_HERE,
        base::BindOnce(&DiceLinkedAccountsBrowserTest::OnSigninRequest,
                       base::Unretained(this), header_value));

    auto http_response = std::make_unique<BasicHttpResponse>();
    http_response->AddCustomHeader("Cache-Control", "no-store");

    net::test_server::RequestQuery queries =
        net::test_server::ParseQuery(request.GetURL());
    auto emails_it = queries.find("email");
    if (header_value == kNoDiceRequestHeader || emails_it == queries.end() ||
        emails_it->second.empty()) {
      return http_response;
    }

    const std::vector<std::string>& emails = emails_it->second;
    std::vector<std::string> account_entries;
    account_entries.reserve(emails.size());
    for (size_t i = 0; i < emails.size(); ++i) {
      const std::string& email = emails[i];
      account_entries.push_back(base::StringPrintf(
          "action=SIGNIN;authuser=%zu;id=%s;email=%s;authorization_code=%s;"
          "eligible_for_token_binding=ES256 RS256",
          i + 1, signin::GetTestGaiaIdForEmail(email).ToString().c_str(),
          email.c_str(), GetAuthCodeForEmail(email).c_str()));
    }
    http_response->AddCustomHeader(kDiceResponseHeader,
                                   base::JoinString(account_entries, ","));
    if (auto meta_it = queries.find("meta");
        meta_it != queries.end() && !meta_it->second.empty()) {
      http_response->AddCustomHeader(signin::kDiceLinkedAccountsMetaHeader,
                                     meta_it->second.front());
    }
    http_response->AddCustomHeader(
        "Set-Cookie", "SAPISID=fake; Path=/; Secure; Max-Age=86400");
    return http_response;
  }

  std::unique_ptr<HttpResponse> HandleLinkedTokenExchangeRequest(
      const HttpRequest& request) {
    if (!net::test_server::ShouldHandle(request, kOAuth2TokenExchangeURL)) {
      return nullptr;
    }

    std::optional<std::string> auth_code = ExtractAuthCodeFromRequest(request);
    if (!auth_code.has_value()) {
      return nullptr;
    }

    std::optional<std::string_view> email =
        base::RemovePrefix(*auth_code, kLinkedAuthCodePrefix);
    if (!email.has_value() || email->empty()) {
      return nullptr;
    }

    auto http_response = std::make_unique<BlockedHttpResponse>(
        base::BindOnce(&DiceLinkedAccountsBrowserTest::OnLinkedTokenRequest,
                       base::Unretained(this), std::string(*email)));
    base::DictValue response =
        base::DictValue()
            .Set("access_token", "access_" + *auth_code)
            .Set("refresh_token", "refresh_" + *auth_code)
            .Set("expires_in", 9999);
    http_response->set_content(*base::WriteJson(response));
    http_response->set_content_type("text/plain");
    http_response->AddCustomHeader("Cache-Control", "no-store");
    return http_response;
  }

  void OnLinkedTokenRequest(std::string email,
                            base::OnceClosure unblock_closure) {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    EXPECT_TRUE(IsReconcilorBlocked());
    EXPECT_FALSE(pending_token_responses_.contains(email));
    pending_token_responses_[std::move(email)] = std::move(unblock_closure);
  }

  std::map<std::string, base::OnceClosure> pending_token_responses_;
  base::test::ScopedFeatureList scoped_feature_list_{
      switches::kDiceLinkedAccounts};
};

// Tests that when a signed-in profile receives a multi-account DICE response
// with `primary_is_connected=1`, tokens are fetched in parallel (`kAll`),
// interception is suppressed (`kAbortAccountConnected`), and all accounts are
// added directly to the active profile.
IN_PROC_BROWSER_TEST_F(DiceLinkedAccountsBrowserTest,
                       PrimaryConnected_ParallelFetch_NoInterception) {
  static constexpr char kInitiatorEmail[] = "initiator@gmail.com";
  static constexpr char kLinkedSecondaryEmail1[] =
      "linked_secondary1@gmail.com";

  // While signed out, verify `linked_accounts=1` is sent without
  // `primary_account_id`.
  NavigateToURL(kLinkedSigninURL);
  ExpectDiceRequestHeader(GaiaId());
  WaitForReconcilorUnblockedCount(1);

  // Sign in the primary account.
  AccountInfo primary_info = signin::MakePrimaryAccountAvailable(
      GetIdentityManager(), main_email_, signin::ConsentLevel::kSignin);

  // Configure a 2-account connected response (`primary_is_connected=1`) and
  // navigate to Gaia.
  base::HistogramTester histogram_tester;
  NavigateToURL(BuildLinkedSigninURL(
      {kInitiatorEmail, kLinkedSecondaryEmail1},
      FormatMetaHeader(kInitiatorEmail, /*primary_is_connected=*/true)));

  ExpectDiceRequestHeader(primary_info.GetGaiaId());

  // Verify both token requests arrive in parallel (`FetchMode::kAll`) before
  // either response is sent.
  WaitForTokenRequest(kInitiatorEmail);
  WaitForTokenRequest(kLinkedSecondaryEmail1);

  // Fulfill the secondary account first, then the initiator account.
  SendTokenResponseAndWaitForAdded(kLinkedSecondaryEmail1);
  SendTokenResponseAndWaitForAdded(kInitiatorEmail);
  WaitForReconcilorUnblockedCount(2);

  // All 3 accounts remain in the source profile with no interception UI.
  EXPECT_EQ(1U, g_browser_process->profile_manager()->GetNumberOfProfiles());
  EXPECT_EQ(
      primary_info.GetAccountId(),
      GetIdentityManager()->GetPrimaryAccountId(signin::ConsentLevel::kSignin));
  EXPECT_TRUE(GetIdentityManager()->HasAccountWithRefreshToken(
      GetAccountIdForEmail(kInitiatorEmail)));
  EXPECT_TRUE(GetIdentityManager()->HasAccountWithRefreshToken(
      GetAccountIdForEmail(kLinkedSecondaryEmail1)));

  histogram_tester.ExpectUniqueSample(
      "Signin.DiceLinkedAccountsMetaHeaderStatus",
      signin::DiceHeaderHelper::DiceLinkedAccountsMetaHeaderStatus::kValid, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.Dice.LinkedAccounts.MultiAccountCount", 2, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.Dice.InvalidPrimaryConnectedInUnsignedProfile", false, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.Intercept.HeuristicOutcome",
      SigninInterceptionHeuristicOutcome::kAbortAccountConnected, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.Dice.LinkedAccounts.SessionResult.All",
      DiceResponseHandler::LinkedAccountsSessionResult::kAllSucceeded, 1);
  histogram_tester.ExpectTotalCount(
      "Signin.Dice.LinkedAccounts.Latency.InitiatorTokenFetch", 1);
  histogram_tester.ExpectTotalCount(
      "Signin.Dice.LinkedAccounts.Latency.TotalSessionDuration", 1);
}
