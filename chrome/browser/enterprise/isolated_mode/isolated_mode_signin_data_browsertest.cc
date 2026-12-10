// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "chrome/browser/enterprise/isolated_mode/test/isolated_mode_browsing_data_browsertest_base.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_pref_names.h"
#include "components/signin/public/base/signin_prefs.h"
#include "components/signin/public/identity_manager/accounts_in_cookie_jar_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/network_connection_change_simulator.h"
#include "google_apis/gaia/gaia_auth_test_util.h"
#include "google_apis/gaia/gaia_auth_util.h"
#include "google_apis/gaia/gaia_id.h"
#include "google_apis/gaia/gaia_switches.h"
#include "google_apis/gaia/gaia_urls.h"
#include "net/base/network_change_notifier.h"
#include "net/cookies/canonical_cookie.h"
#include "net/cookies/cookie_options.h"
#include "net/cookies/cookie_partition_key_collection.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "services/network/public/mojom/cookie_manager.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace enterprise_isolated_mode {

namespace {

constexpr char kGaiaHost[] = "accounts.google.com";
constexpr char kGaiaWebSignInPath[] = "/test-web-signin";
constexpr char kCanaryEmail[] = "isolated.gaia.canary@example.com";
constexpr char kCanaryGaiaId[] = "isolated-gaia-id-canary-98765";
constexpr char kCanarySapisid[] = "isolated-sapisid-cookie-canary-98765";
constexpr char kCanarySid[] = "isolated-sid-cookie-canary-98765";
constexpr char kCanaryLsid[] = "isolated-lsid-cookie-canary-98765";

struct GaiaAccountConfig {
  std::string email;
  GaiaId gaia_id;
  std::string sapisid_cookie;
  std::string sid_cookie;
  std::string lsid_cookie;
};

// Waits until `identity_manager`'s cookie-jar account list is fresh and returns
// it, or `std::nullopt` if waiting times out.
std::optional<signin::AccountsInCookieJarInfo> GetFreshAccountsInCookieJar(
    signin::IdentityManager* identity_manager) {
  if (!base::test::RunUntil([&]() {
        return identity_manager->GetAccountsInCookieJar().AreAccountsFresh();
      })) {
    return std::nullopt;
  }
  return identity_manager->GetAccountsInCookieJar();
}

// Returns the serialized cookie line for `url` in `profile`, including both
// non-HttpOnly (`SAPISID`) and HttpOnly (`SID`, `LSID`) cookies.
std::string GetAllCookiesForUrl(Profile* profile, const GURL& url) {
  base::test::TestFuture<const net::CookieAccessResultList&,
                         const net::CookieAccessResultList&>
      future;
  profile->GetDefaultStoragePartition()
      ->GetCookieManagerForBrowserProcess()
      ->GetCookieList(url, net::CookieOptions::MakeAllInclusive(),
                      net::CookiePartitionKeyCollection::ContainsAll(),
                      future.GetCallback());
  return net::CanonicalCookie::BuildCookieLine(future.Get<0>());
}

// Verifies that `profile`'s account-related sign-in prefs and cached
// `IdentityManager` cookie-jar accounts are empty. Non-account prefs (such as
// `kSigninAllowed` and `kGoogleServicesSigninScopedDeviceId`, which have
// non-empty or profile-type-specific defaults) are intentionally excluded.
void ExpectSignInPrefsAndCachedAccountsEmpty(Profile& profile) {
  PrefService* prefs = profile.GetPrefs();
  EXPECT_THAT(prefs->GetString(prefs::kGaiaCookieLastListAccountsBinaryData),
              testing::IsEmpty());
  EXPECT_THAT(prefs->GetList(prefs::kAccountInfo), testing::IsEmpty());
  EXPECT_THAT(prefs->GetString(prefs::kGoogleServicesAccountId),
              testing::IsEmpty());
  EXPECT_THAT(prefs->GetString(prefs::kGoogleServicesLastSignedInUsername),
              testing::IsEmpty());
  EXPECT_THAT(prefs->GetString(prefs::kGoogleServicesLastSyncingGaiaId),
              testing::IsEmpty());
  EXPECT_THAT(prefs->GetString(prefs::kGoogleServicesLastSyncingUsername),
              testing::IsEmpty());
  EXPECT_FALSE(prefs->GetBoolean(prefs::kGoogleServicesConsentedToSync));
  EXPECT_FALSE(prefs->GetBoolean(prefs::kExplicitBrowserSignin));
  EXPECT_FALSE(SigninPrefs(*prefs).HasAccountPrefs(GaiaId(kCanaryGaiaId)));

  const signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfileIfExists(&profile);
  EXPECT_NE(identity_manager, nullptr);
  if (identity_manager) {
    EXPECT_THAT(
        identity_manager->GetCachedAccountsInCookieJar().GetAllAccounts(),
        testing::IsEmpty());
  }
}

// Fake Gaia sign-in and `/ListAccounts` server handler.
// `HandleRequest()` runs on `https_server_`'s IO thread; `config_` is
// initialized at construction before `https_server_` starts and never mutated.
class SigninRequestHandler : public HttpsRequestHandler {
 public:
  explicit SigninRequestHandler(GaiaAccountConfig config)
      : config_(std::move(config)) {}
  SigninRequestHandler(const SigninRequestHandler&) = delete;
  SigninRequestHandler& operator=(const SigninRequestHandler&) = delete;
  ~SigninRequestHandler() override = default;

  // HttpsRequestHandler:
  std::unique_ptr<net::test_server::HttpResponse> HandleRequest(
      const net::test_server::HttpRequest& request) override {
    if (!base::StartsWith(GetHeaderValue(request, "Host"), kGaiaHost)) {
      return nullptr;
    }

    const GURL request_url = request.GetURL();
    std::string_view path = request_url.path();
    if (path == kGaiaWebSignInPath) {
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/html");
      response->set_content("<html><body>Signed in</body></html>");
      response->AddCustomHeader(
          "Set-Cookie",
          base::StrCat({"SAPISID=", config_.sapisid_cookie,
                        "; Path=/; Domain=.google.com; Max-Age=3600; "
                        "SameSite=None; Secure"}));
      response->AddCustomHeader(
          "Set-Cookie", base::StrCat({"SID=", config_.sid_cookie,
                                      "; Path=/; Domain=.google.com; HttpOnly; "
                                      "Max-Age=3600; SameSite=None; Secure"}));
      response->AddCustomHeader(
          "Set-Cookie",
          base::StrCat({"LSID=", config_.lsid_cookie,
                        "; Path=/; HttpOnly; Max-Age=3600; SameSite=None; "
                        "Secure"}));
      return response;
    }
    if (base::StartsWith(path, "/ListAccounts")) {
      std::vector<gaia::CookieParams> accounts;
      if (!config_.sapisid_cookie.empty() &&
          GetHeaderValue(request, "Cookie")
                  .find(base::StrCat({"SAPISID=", config_.sapisid_cookie})) !=
              std::string::npos) {
        accounts.push_back({
            .email = config_.email,
            .gaia_id = config_.gaia_id,
            .valid = true,
            .signed_out = false,
            .verified = true,
        });
      }
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content(
          gaia::CreateListAccountsResponseInBinaryFormat(accounts));
      return response;
    }
    return nullptr;
  }

 private:
  const GaiaAccountConfig config_;
};

}  // namespace

class IsolatedModeSigninDataBrowserTest
    : public IsolatedModeBrowsingDataBrowserTestBase {
 public:
  IsolatedModeSigninDataBrowserTest() = default;
  IsolatedModeSigninDataBrowserTest(const IsolatedModeSigninDataBrowserTest&) =
      delete;
  IsolatedModeSigninDataBrowserTest& operator=(
      const IsolatedModeSigninDataBrowserTest&) = delete;
  ~IsolatedModeSigninDataBrowserTest() override = default;

  // InProcessBrowserTest:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    IsolatedModeBrowsingDataBrowserTestBase::SetUpCommandLine(command_line);
    command_line->AppendSwitchASCII(::switches::kGaiaUrl,
                                    GetHttpsURL(kGaiaHost, "/").spec());
  }

 protected:
  // IsolatedModeBrowsingDataBrowserTestBase:
  std::vector<std::string> GetHttpsCertHostnames() const override {
    return {kGaiaHost};
  }

  std::unique_ptr<HttpsRequestHandler> CreateHttpsRequestHandler() override {
    return std::make_unique<SigninRequestHandler>(GaiaAccountConfig{
        .email = kCanaryEmail,
        .gaia_id = GaiaId(kCanaryGaiaId),
        .sapisid_cookie = kCanarySapisid,
        .sid_cookie = kCanarySid,
        .lsid_cookie = kCanaryLsid,
    });
  }
};

// Verifies that signing into Gaia in the Isolated Mode web content area
// ingests Gaia session cookies (`SAPISID`, `SID`, `LSID`) via HTTP `Set-Cookie`
// headers and populates the Isolated Mode `IdentityManager` cookie jar while
// leaving zero account or cookie artifacts on the parent profile or on disk
// after session termination.
IN_PROC_BROWSER_TEST_F(IsolatedModeSigninDataBrowserTest,
                       ContentAreaGaiaSignInDoesNotLeaveArtifacts) {
  // Ensure `NetworkConnectionTracker` reports online in hermetic/offline test
  // sandboxes so `GaiaCookieManagerService` does not defer `/ListAccounts`
  // calls.
  content::NetworkConnectionChangeSimulator network_change_simulator;
  network_change_simulator.SetConnectionType(
      net::NetworkChangeNotifier::CONNECTION_ETHERNET);

  BrowserWindowInterface* isolated_browser = CreateIsolatedModeBrowser();
  ASSERT_TRUE(isolated_browser);
  Profile* isolated_profile = isolated_browser->GetProfile();
  Profile* regular_profile = browser()->GetProfile();
  ASSERT_TRUE(regular_profile);
  const GURL gaia_url = GaiaUrls::GetInstance()->gaia_url();

  signin::IdentityManager* isolated_identity_manager =
      IdentityManagerFactory::GetForProfile(isolated_profile);
  signin::IdentityManager* regular_identity_manager =
      IdentityManagerFactory::GetForProfile(regular_profile);
  ASSERT_TRUE(isolated_identity_manager);
  ASSERT_TRUE(regular_identity_manager);
  ASSERT_NE(isolated_identity_manager, regular_identity_manager);

  // Drain any initial cookie-jar checks on both profiles before navigating to
  // the Gaia sign-in endpoint so no pre-cookie `/ListAccounts` response can
  // race with the post-sign-in update and `regular_identity_manager` does not
  // clear `kGaiaCookieLastListAccountsBinaryData` after sign-in.
  const auto is_empty_cookie_jar = testing::Optional(testing::Property(
      "GetAllAccounts", &signin::AccountsInCookieJarInfo::GetAllAccounts,
      testing::IsEmpty()));
  ASSERT_THAT(GetFreshAccountsInCookieJar(isolated_identity_manager),
              is_empty_cookie_jar);
  ASSERT_THAT(GetFreshAccountsInCookieJar(regular_identity_manager),
              is_empty_cookie_jar);
  // Also assert the pre-sign-in cookie store is empty and flush the
  // `CookieManager` pipe so `GaiaCookieManagerService`'s cookie change listener
  // is registered before navigation even when
  // `kSkipListAccountsWithoutGaiaCookies` is disabled.
  ASSERT_THAT(GetAllCookiesForUrl(isolated_profile, gaia_url),
              testing::IsEmpty());

  // Navigate to the Gaia web sign-in endpoint so the network stack ingests
  // `Set-Cookie` headers for `SAPISID`, `SID`, and `LSID`, which in turn
  // triggers `GaiaCookieManagerService`'s `/ListAccounts` fetch.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      isolated_browser, GetHttpsURL(kGaiaHost, kGaiaWebSignInPath)));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    const signin::AccountsInCookieJarInfo cookie_jar =
        isolated_identity_manager->GetAccountsInCookieJar();
    return cookie_jar.AreAccountsFresh() &&
           !cookie_jar.GetAllAccounts().empty();
  }));

  // Verify the Isolated Mode `IdentityManager` and `CookieStore` observed the
  // signed-in web account and all three Gaia cookies while the regular
  // profile's `IdentityManager` and `CookieStore` remain empty.
  const signin::AccountsInCookieJarInfo isolated_cookie_jar =
      isolated_identity_manager->GetAccountsInCookieJar();
  ASSERT_TRUE(isolated_cookie_jar.AreAccountsFresh());
  EXPECT_THAT(isolated_cookie_jar.GetAllAccounts(),
              testing::ElementsAre(testing::AllOf(
                  testing::Field(&gaia::ListedAccount::email, kCanaryEmail),
                  testing::Field(&gaia::ListedAccount::gaia_id,
                                 GaiaId(kCanaryGaiaId)))));
  EXPECT_THAT(GetAllCookiesForUrl(isolated_profile, gaia_url),
              testing::AllOf(testing::HasSubstr(kCanarySapisid),
                             testing::HasSubstr(kCanarySid),
                             testing::HasSubstr(kCanaryLsid)));

  const std::string encoded_list_accounts =
      isolated_profile->GetPrefs()->GetString(
          prefs::kGaiaCookieLastListAccountsBinaryData);
  ASSERT_FALSE(encoded_list_accounts.empty());
  EXPECT_THAT(regular_profile->GetPrefs()->GetString(
                  prefs::kGaiaCookieLastListAccountsBinaryData),
              testing::IsEmpty());

  EXPECT_THAT(GetFreshAccountsInCookieJar(regular_identity_manager),
              is_empty_cookie_jar);
  EXPECT_THAT(GetAllCookiesForUrl(regular_profile, gaia_url),
              testing::IsEmpty());
  EXPECT_FALSE(regular_identity_manager->HasPrimaryAccount(
      signin::ConsentLevel::kSignin));

  ASSERT_NO_FATAL_FAILURE(CloseIsolatedBrowserAndVerifyClean(
      isolated_browser, {kCanaryEmail, kCanaryGaiaId, kCanarySapisid,
                         kCanarySid, kCanaryLsid, encoded_list_accounts}));

  // Verify parent profile sign-in prefs and cached `IdentityManager` state
  // remain empty in memory after OTR teardown.
  {
    SCOPED_TRACE("regular_profile");
    ExpectSignInPrefsAndCachedAccountsEmpty(*regular_profile);
  }
  EXPECT_THAT(GetFreshAccountsInCookieJar(regular_identity_manager),
              is_empty_cookie_jar);
  EXPECT_THAT(GetAllCookiesForUrl(regular_profile, gaia_url),
              testing::IsEmpty());

  // Reopen Isolated Mode and verify the new Isolated Mode sign-in prefs,
  // `IdentityManager`, and `CookieStore` start empty, then wait for full OTR
  // profile destruction.
  BrowserWindowInterface* new_isolated_browser = CreateIsolatedModeBrowser();
  ASSERT_TRUE(new_isolated_browser);
  Profile* new_isolated_profile = new_isolated_browser->GetProfile();
  ASSERT_TRUE(new_isolated_profile);
  signin::IdentityManager* new_isolated_identity_manager =
      IdentityManagerFactory::GetForProfile(new_isolated_profile);
  ASSERT_TRUE(new_isolated_identity_manager);
  // Verify the reopened Isolated Mode profile's sign-in prefs and cached
  // cookie-jar accounts start empty before waiting for a fresh cookie-jar
  // check.
  {
    SCOPED_TRACE("new_isolated_profile");
    ExpectSignInPrefsAndCachedAccountsEmpty(*new_isolated_profile);
  }
  EXPECT_THAT(GetFreshAccountsInCookieJar(new_isolated_identity_manager),
              is_empty_cookie_jar);
  EXPECT_THAT(GetAllCookiesForUrl(new_isolated_profile, gaia_url),
              testing::IsEmpty());
  CloseIsolatedBrowser(new_isolated_browser);
}

}  // namespace enterprise_isolated_mode
