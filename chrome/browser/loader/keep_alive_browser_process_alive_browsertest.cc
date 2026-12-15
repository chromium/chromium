// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string>

#include "base/functional/callback_helpers.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/chrome_content_browser_client.h"
#include "chrome/browser/lifetime/application_lifetime.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chrome/browser/loader/features.h"
#include "chrome/browser/loader/keep_alive_request_browsertest_util.h"
#include "chrome/browser/profiles/keep_alive/profile_keep_alive_types.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_test_util.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/keep_alive_registry/keep_alive_registry.h"
#include "components/keep_alive_registry/keep_alive_types.h"
#include "components/policy/core/browser/browser_policy_connector.h"
#include "components/policy/core/common/mock_configuration_policy_provider.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/policy_constants.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/keep_alive_url_loader_utils.h"
#include "net/http/http_request_headers.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"

// Browser tests for features::kKeepAliveBrowserProcessAlive, which keeps the
// browser process (via ScopedKeepAlive) and the requests' profiles (via
// ScopedProfileKeepAlive) alive while browser-side fetch keepalive loaders
// (KeepAliveURLLoader) have requests in flight, so that fetch keepalive and
// fetchLater requests are not aborted when the last browser window closes
// before they complete. See https://crbug.com/408010432.

// Fixture with both the fetch keepalive in-browser migration and the
// process-alive hold enabled.
class FetchKeepAliveProcessAliveBrowserTest
    : public ChromeKeepAliveRequestBrowserTestBase {
 public:
  FetchKeepAliveProcessAliveBrowserTest() {
    InitFeatureList({{blink::features::kKeepAliveInBrowserMigration, {}},
                     {features::kKeepAliveBrowserProcessAlive, {}}});
  }

 protected:
  std::unique_ptr<net::test_server::ControllableHttpResponse>
  StartInFlightKeepAliveRequest(content::WebContents* contents) {
    auto request_handler =
        std::move(RegisterRequestHandlers({kKeepAliveEndpoint})[0]);
    if (!server()->Start() ||
        !content::NavigateToURL(
            contents,
            GetKeepAlivePageURL(kPrimaryHost, kKeepAliveEndpoint,
                                net::HttpRequestHeaders::kGetMethod))) {
      return nullptr;
    }
    request_handler->WaitForRequest();
    return request_handler;
  }
};

// Verifies that a KeepAliveOrigin::FETCH_KEEPALIVE_REQUEST keepalive is
// registered while a fetch keepalive request is in flight, and unregistered
// once the request completes.
IN_PROC_BROWSER_TEST_F(FetchKeepAliveProcessAliveBrowserTest,
                       RegistersKeepAliveWhileRequestInFlight) {
  auto* registry = KeepAliveRegistry::GetInstance();
  ASSERT_FALSE(
      registry->IsOriginRegistered(KeepAliveOrigin::FETCH_KEEPALIVE_REQUEST));

  const std::string target_url = kKeepAliveEndpoint;
  auto request_handler = std::move(RegisterRequestHandlers({target_url})[0]);
  ASSERT_TRUE(server()->Start());

  ASSERT_TRUE(content::NavigateToURL(
      web_contents(),
      GetKeepAlivePageURL(kPrimaryHost, target_url,
                          net::HttpRequestHeaders::kGetMethod)));

  request_handler->WaitForRequest();
  EXPECT_TRUE(
      registry->IsOriginRegistered(KeepAliveOrigin::FETCH_KEEPALIVE_REQUEST));

  request_handler->Send(k200TextResponse);
  request_handler->Done();
  loaders_observer().WaitForTotalOnCompleteForwarded({net::OK});

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !registry->IsOriginRegistered(
        KeepAliveOrigin::FETCH_KEEPALIVE_REQUEST);
  }));
}

#if !BUILDFLAG(IS_MAC)
IN_PROC_BROWSER_TEST_F(FetchKeepAliveProcessAliveBrowserTest,
                       KeepsProcessAliveUntilRequestCompletes) {
  auto* registry = KeepAliveRegistry::GetInstance();
  const std::string target_url = kKeepAliveEndpoint;
  auto request_handler = std::move(RegisterRequestHandlers({target_url})[0]);
  ASSERT_TRUE(server()->Start());

  ASSERT_TRUE(content::NavigateToURL(
      web_contents(),
      GetKeepAlivePageURL(kPrimaryHost, target_url,
                          net::HttpRequestHeaders::kGetMethod)));
  request_handler->WaitForRequest();
  ASSERT_TRUE(
      registry->IsOriginRegistered(KeepAliveOrigin::FETCH_KEEPALIVE_REQUEST));

  CloseBrowserSynchronously(browser());
  EXPECT_TRUE(GlobalBrowserCollection::GetInstance()->IsEmpty());
  EXPECT_FALSE(browser_shutdown::IsTryingToQuit());
  EXPECT_TRUE(registry->IsRestartAllowed());

  request_handler->Send(k200TextResponse);
  request_handler->Done();

  ASSERT_TRUE(base::test::RunUntil(
      []() { return browser_shutdown::IsTryingToQuit(); }));
  EXPECT_FALSE(
      registry->IsOriginRegistered(KeepAliveOrigin::FETCH_KEEPALIVE_REQUEST));
}
#endif  // !BUILDFLAG(IS_MAC)

#if !BUILDFLAG(IS_CHROMEOS)
// Verifies that every profile with in-flight fetch keepalive loaders is held
// via ScopedProfileKeepAlive, not only the first one (crbug.com/408010432).
IN_PROC_BROWSER_TEST_F(FetchKeepAliveProcessAliveBrowserTest,
                       HoldsEveryProfileWithInFlightLoaders) {
  ProfileManager* profile_manager = g_browser_process->profile_manager();
  Profile* first_profile = browser()->GetProfile();
  Profile& second_profile = profiles::testing::CreateProfileSync(
      profile_manager,
      profile_manager->user_data_dir().AppendASCII("Profile 2"));

  ChromeContentBrowserClient client;
  Profile* otr_profile =
      first_profile->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  EXPECT_FALSE(client.AcquireFetchKeepAliveRequestHold(*otr_profile));
  EXPECT_FALSE(profile_manager->HasKeepAliveForTesting(
      first_profile, ProfileKeepAliveOrigin::kFetchKeepAlive));

  base::ScopedClosureRunner first_token =
      client.AcquireFetchKeepAliveRequestHold(*first_profile);
  EXPECT_TRUE(first_token);
  base::ScopedClosureRunner second_token =
      client.AcquireFetchKeepAliveRequestHold(second_profile);
  EXPECT_TRUE(second_token);

  EXPECT_TRUE(profile_manager->HasKeepAliveForTesting(
      first_profile, ProfileKeepAliveOrigin::kFetchKeepAlive));
  EXPECT_TRUE(profile_manager->HasKeepAliveForTesting(
      &second_profile, ProfileKeepAliveOrigin::kFetchKeepAlive));

  // ~ScopedProfileKeepAlive removes the keepalive via a posted task when
  // features::kDestroyProfileOnBrowserClose is enabled, so wait for it.
  first_token.RunAndReset();
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return !profile_manager->HasKeepAliveForTesting(
        first_profile, ProfileKeepAliveOrigin::kFetchKeepAlive);
  }));
  EXPECT_TRUE(profile_manager->HasKeepAliveForTesting(
      &second_profile, ProfileKeepAliveOrigin::kFetchKeepAlive));

  second_token.RunAndReset();
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return !profile_manager->HasKeepAliveForTesting(
        &second_profile, ProfileKeepAliveOrigin::kFetchKeepAlive);
  }));
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

// Fixture with the fetch keepalive in-browser migration enabled but the
// process-alive hold explicitly disabled.
class FetchKeepAliveProcessAliveDisabledBrowserTest
    : public ChromeKeepAliveRequestBrowserTestBase {
 public:
  FetchKeepAliveProcessAliveDisabledBrowserTest() {
    InitFeatureList({{blink::features::kKeepAliveInBrowserMigration, {}}});
    disabled_features_.InitAndDisableFeature(
        features::kKeepAliveBrowserProcessAlive);
  }

 private:
  base::test::ScopedFeatureList disabled_features_;
};

// Verifies that no KeepAliveOrigin::FETCH_KEEPALIVE_REQUEST keepalive is
// registered for an in-flight fetch keepalive request when
// features::kKeepAliveBrowserProcessAlive is disabled.
IN_PROC_BROWSER_TEST_F(FetchKeepAliveProcessAliveDisabledBrowserTest,
                       DoesNotRegisterKeepAliveWhenFeatureDisabled) {
  auto* registry = KeepAliveRegistry::GetInstance();
  ASSERT_FALSE(
      registry->IsOriginRegistered(KeepAliveOrigin::FETCH_KEEPALIVE_REQUEST));

  const std::string target_url = kKeepAliveEndpoint;
  auto request_handler = std::move(RegisterRequestHandlers({target_url})[0]);
  ASSERT_TRUE(server()->Start());

  ASSERT_TRUE(content::NavigateToURL(
      web_contents(),
      GetKeepAlivePageURL(kPrimaryHost, target_url,
                          net::HttpRequestHeaders::kGetMethod)));
  request_handler->WaitForRequest();

  EXPECT_FALSE(
      registry->IsOriginRegistered(KeepAliveOrigin::FETCH_KEEPALIVE_REQUEST));

  request_handler->Send(k200TextResponse);
  request_handler->Done();
  loaders_observer().WaitForTotalOnCompleteForwarded({net::OK});
}

IN_PROC_BROWSER_TEST_F(FetchKeepAliveProcessAliveBrowserTest,
                       IncognitoDoesNotRegisterKeepAlive) {
  auto* registry = KeepAliveRegistry::GetInstance();
  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();
  auto request_handler = StartInFlightKeepAliveRequest(
      incognito_browser->GetTabStripModel()->GetActiveWebContents());
  ASSERT_TRUE(request_handler);
  EXPECT_FALSE(
      registry->IsOriginRegistered(KeepAliveOrigin::FETCH_KEEPALIVE_REQUEST));

  request_handler->Send(k200TextResponse);
  request_handler->Done();
  CloseBrowserSynchronously(incognito_browser);
}

#if !BUILDFLAG(IS_MAC) && !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(FetchKeepAliveProcessAliveBrowserTest,
                       ExplicitQuitReleasesHoldWithoutWaitingForRequest) {
  auto* registry = KeepAliveRegistry::GetInstance();
  auto request_handler = StartInFlightKeepAliveRequest(web_contents());
  ASSERT_TRUE(request_handler);
  ASSERT_TRUE(
      registry->IsOriginRegistered(KeepAliveOrigin::FETCH_KEEPALIVE_REQUEST));

  chrome::AttemptUserExit();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !registry->IsOriginRegistered(
               KeepAliveOrigin::FETCH_KEEPALIVE_REQUEST) &&
           browser_shutdown::IsTryingToQuit();
  }));
}
#endif  // !BUILDFLAG(IS_MAC) && !BUILDFLAG(IS_CHROMEOS)

// FetchKeepaliveDurationSecondsOnShutdown is future_on ChromeOS.
#if !BUILDFLAG(IS_CHROMEOS)
class FetchKeepAliveProcessAlivePolicyBrowserTest
    : public FetchKeepAliveProcessAliveBrowserTest,
      public testing::WithParamInterface<int> {
 public:
  void SetUpInProcessBrowserTestFixture() override {
    FetchKeepAliveProcessAliveBrowserTest::SetUpInProcessBrowserTestFixture();
    policy_provider_.SetDefaultReturns(
        /*is_initialization_complete_return=*/true,
        /*is_first_policy_load_complete_return=*/true);
    policy::BrowserPolicyConnector::SetPolicyProviderForTesting(
        &policy_provider_);
  }

  void SetKeepAliveDurationPolicy(int seconds) {
    policy::PolicyMap policies;
    policies.Set(policy::key::kFetchKeepaliveDurationSecondsOnShutdown,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
                 policy::POLICY_SOURCE_CLOUD, base::Value(seconds), nullptr);
    policy_provider_.UpdateChromePolicy(policies);
  }

 private:
  testing::NiceMock<policy::MockConfigurationPolicyProvider> policy_provider_;
};

// TODO(crbug.com/597321374): Re-enable on Mac.
#if BUILDFLAG(IS_MAC)
#define MAYBE_ManagedPolicyCapsHoldDuration \
  DISABLED_ManagedPolicyCapsHoldDuration
#else
#define MAYBE_ManagedPolicyCapsHoldDuration ManagedPolicyCapsHoldDuration
#endif
IN_PROC_BROWSER_TEST_P(FetchKeepAliveProcessAlivePolicyBrowserTest,
                       MAYBE_ManagedPolicyCapsHoldDuration) {
  SetKeepAliveDurationPolicy(GetParam());
  auto request_handler = StartInFlightKeepAliveRequest(web_contents());
  ASSERT_TRUE(request_handler);
  auto* registry = KeepAliveRegistry::GetInstance();
  Profile* profile = browser()->GetProfile();
  if (GetParam() == 0) {
    EXPECT_FALSE(
        registry->IsOriginRegistered(KeepAliveOrigin::FETCH_KEEPALIVE_REQUEST));
  } else {
    EXPECT_TRUE(
        registry->IsOriginRegistered(KeepAliveOrigin::FETCH_KEEPALIVE_REQUEST));
    EXPECT_TRUE(registry->WouldRestartWithout({KeepAliveOrigin::BROWSER}));
    EXPECT_TRUE(g_browser_process->profile_manager()->HasKeepAliveForTesting(
        profile, ProfileKeepAliveOrigin::kFetchKeepAlive));
  }

  CloseBrowserSynchronously(browser());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !registry->IsOriginRegistered(
               KeepAliveOrigin::FETCH_KEEPALIVE_REQUEST)
#if !BUILDFLAG(IS_MAC)
           && browser_shutdown::IsTryingToQuit();
#else
           && !g_browser_process->profile_manager()->HasKeepAliveForTesting(
                  profile, ProfileKeepAliveOrigin::kFetchKeepAlive);
#endif  // !BUILDFLAG(IS_MAC)
  }));

#if BUILDFLAG(IS_MAC)
  request_handler->Send(k200TextResponse);
  request_handler->Done();
#endif  // BUILDFLAG(IS_MAC)
}

INSTANTIATE_TEST_SUITE_P(All,
                         FetchKeepAliveProcessAlivePolicyBrowserTest,
                         testing::Values(0, 1));
#endif  // !BUILDFLAG(IS_CHROMEOS)
