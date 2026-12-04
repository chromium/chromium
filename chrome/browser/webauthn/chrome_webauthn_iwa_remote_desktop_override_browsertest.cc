// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
// This test is not executed on Android because Isolated Web Apps (IWAs)
// are not supported on Android.

#include <memory>
#include <string>
#include <string_view>

#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/enterprise/util/affiliation.h"
#include "chrome/browser/policy/chrome_browser_policy_connector.h"
#include "chrome/browser/policy/profile_policy_connector.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/web_applications/isolated_web_apps/test/isolated_web_app_builder.h"
#include "chrome/browser/web_applications/test/os_integration_test_override_impl.h"
#include "chrome/browser/web_applications/web_app_command_scheduler.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/browser/webauthn/webauthn_pref_names.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/policy/core/browser/browser_policy_connector.h"
#include "components/policy/core/common/mock_configuration_policy_provider.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/policy_constants.h"
#include "components/prefs/pref_service.h"
#include "components/services/app_service/public/cpp/app_launch_util.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/scoped_authenticator_environment_for_testing.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_launcher.h"
#include "device/fido/virtual_fido_device_factory.h"
#include "testing/gmock/include/gmock/gmock.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_switches.h"
#include "chrome/browser/ash/login/test/cryptohome_mixin.h"
#include "chrome/browser/ash/login/test/device_state_mixin.h"
#include "chrome/browser/ash/login/test/user_auth_config.h"
#include "chrome/browser/ash/policy/affiliation/affiliation_mixin.h"
#include "chrome/browser/ash/policy/affiliation/affiliation_test_helper.h"
#include "chrome/browser/ash/policy/core/device_policy_cros_browser_test.h"
#include "chrome/browser/ash/profiles/profile_helper.h"
#include "chromeos/ash/components/cryptohome/cryptohome_parameters.h"
#include "components/account_id/account_id.h"
#include "components/user_manager/user_manager.h"
#endif

namespace {

static constexpr char kGetAssertionCredID1234ExampleCom[] = R"((() => {
  let cred_id = new Uint8Array([1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16]);
  return navigator.credentials.get({
    publicKey: {
      challenge: cred_id,
      rpId: "www.example.com",
      timeout: 10000,
      userVerification: 'discouraged',
      allowCredentials: [{ type: 'public-key', id: cred_id }],
      extensions: {
        remoteDesktopClientOverride: {
          origin: "https://www.example.com",
          sameOriginWithAncestors: true
        }
      }
    }
  }).then(c => 'webauthn: OK',
           e => 'error ' + e);
})())";

static constexpr char kMakeCredentialCrossDomainIWA[] = R"((() => {
      return navigator.credentials.create({ publicKey: {
        rp: { id: "www.example.com", name: "" },
        user: { id: new Uint8Array([0]), name: "foo", displayName: "" },
        pubKeyCredParams: [{type: "public-key", alg: -7}],
        challenge: new Uint8Array([0]),
        timeout: 10000,
        userVerification: 'discouraged',
        extensions: {
          remoteDesktopClientOverride: {
                  origin: "https://www.example.com",
                  sameOriginWithAncestors: true
                }
        },
      }}).then(c => 'webauthn: OK',
              e => 'error ' + e);
    })())";

static constexpr uint8_t kCredentialID[] = {1, 2,  3,  4,  5,  6,  7,  8,
                                            9, 10, 11, 12, 13, 14, 15, 16};

#if !BUILDFLAG(IS_CHROMEOS)
constexpr char kAffiliationId[] = "test-affiliation-id";
#endif  // !BUILDFLAG(IS_CHROMEOS)

std::string PrintParam(testing::TestParamInfo<bool> is_affiliated) {
  return base::StringPrintf("%sAffiliated", is_affiliated.param ? "" : "Not");
}
// This file tests WebAuthn features that depend on user affiliation (user
// is expected to be affiliated to use remoteDesktopClientOverride on CrOS)
class WebAuthnIWARemoteDesktopOverrideBrowserTest :
#if BUILDFLAG(IS_CHROMEOS)
    public policy::DevicePolicyCrosBrowserTest,
#else
    public InProcessBrowserTest,
#endif
    public ::testing::WithParamInterface<bool> {
 public:
  WebAuthnIWARemoteDesktopOverrideBrowserTest() {
#if BUILDFLAG(IS_CHROMEOS)
    crypto_home_mixin_.MarkUserAsExisting(affiliation_mixin_.account_id());
    crypto_home_mixin_.ApplyAuthConfig(
        affiliation_mixin_.account_id(),
        ash::test::UserAuthConfig::Create(ash::test::kDefaultAuthSetup));

    affiliation_mixin_.set_affiliated(GetParam());
#endif
    scoped_feature_list_.InitAndEnableFeature(features::kIsolatedWebApps);
  }

  WebAuthnIWARemoteDesktopOverrideBrowserTest(
      const WebAuthnIWARemoteDesktopOverrideBrowserTest&) = delete;
  WebAuthnIWARemoteDesktopOverrideBrowserTest& operator=(
      const WebAuthnIWARemoteDesktopOverrideBrowserTest&) = delete;

 protected:
#if BUILDFLAG(IS_CHROMEOS)
  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitch(
        switches::kEnableExperimentalWebPlatformFeatures);
    ::policy::AffiliationTestHelper::AppendCommandLineSwitchesForLoginManager(
        command_line);
    ::policy::DevicePolicyCrosBrowserTest::SetUpCommandLine(command_line);
  }
#else
  void SetUpInProcessBrowserTestFixture() override {
    InProcessBrowserTest::SetUpInProcessBrowserTestFixture();
    policy_provider_.SetDefaultReturns(
        /*is_initialization_complete_return=*/true,
        /*is_first_policy_load_complete_return=*/true);
    policy::BrowserPolicyConnector::SetPolicyProviderForTesting(
        &policy_provider_);
  }
#endif

  void SetUpOnMainThread() override {
#if BUILDFLAG(IS_CHROMEOS)
    policy::DevicePolicyCrosBrowserTest::SetUpOnMainThread();
#else
    InProcessBrowserTest::SetUpOnMainThread();
#endif

#if !BUILDFLAG(IS_CHROMEOS)
    const base::flat_set<std::string> affiliation_ids =
        GetParam() ? base::flat_set<std::string>({kAffiliationId})
                   : base::flat_set<std::string>();
    browser_policy_connector()->SetDeviceAffiliatedIdsForTesting(
        affiliation_ids);
    profile()->GetProfilePolicyConnector()->SetUserAffiliationIdsForTesting(
        affiliation_ids);
#endif
  }

  policy::ChromeBrowserPolicyConnector* browser_policy_connector() {
    return static_cast<policy::ChromeBrowserPolicyConnector*>(
        g_browser_process->browser_policy_connector());
  }

  Profile* profile() {
#if BUILDFLAG(IS_CHROMEOS)
    return ::ash::ProfileHelper::Get()->GetProfileByAccountId(
        affiliation_mixin_.account_id());
#else
    return browser()->GetProfile();
#endif
  }

  void VerifyAffiliationExpectations() {
#if BUILDFLAG(IS_CHROMEOS)
    const user_manager::User* user = user_manager::UserManager::Get()->FindUser(
        affiliation_mixin_.account_id());
    EXPECT_EQ(GetParam(), user->IsAffiliated());
    EXPECT_TRUE(user->is_logged_in());
#else
    ASSERT_TRUE(profile());
    EXPECT_EQ(GetParam(), enterprise_util::IsProfileAffiliated(profile()));
#endif
  }

  // Builds an IWA whose permissions policy allows it to create and get
  // credentials.
  std::unique_ptr<web_app::ScopedBundledIsolatedWebApp> BuildWebAuthnApp() {
    return web_app::IsolatedWebAppBuilder(
               web_app::ManifestBuilder()
                   // Allow IWA to create and get creds, without permission to
                   // create a cred we will face '"error NotAllowedError: The
                   // 'publickey-credentials-create' feature is not enabled in
                   // this document. Permissions Policy may be used to delegate
                   // Web Authentication capabilities to cross-origin child
                   // frames."'
                   .AddPermissionsPolicy(
                       network::mojom::PermissionsPolicyFeature::
                           kPublicKeyCredentialsCreate,
                       true, {})
                   .AddPermissionsPolicy(
                       network::mojom::PermissionsPolicyFeature::
                           kPublicKeyCredentialsGet,
                       true, {}))
        .BuildBundle();
  }

  // Returns an authenticator environment with a credential registered for the
  // RP ID that the remoteDesktopClientOverride requests below claim.
  std::unique_ptr<content::ScopedAuthenticatorEnvironmentForTesting>
  CreateAuthenticatorEnvironment() {
    auto virtual_device_factory =
        std::make_unique<device::test::VirtualFidoDeviceFactory>();
    EXPECT_TRUE(virtual_device_factory->mutable_state()->InjectRegistration(
        kCredentialID, "www.example.com"));
    return std::make_unique<content::ScopedAuthenticatorEnvironmentForTesting>(
        std::move(virtual_device_factory));
  }

  // Runs create() and get() requests that use the remoteDesktopClientOverride
  // extension in `app_frame`, and checks that both succeed.
  void ExpectRemoteDesktopClientOverrideAllowed(
      content::RenderFrameHost* app_frame) {
    EXPECT_EQ("webauthn: OK",
              content::EvalJs(app_frame, kMakeCredentialCrossDomainIWA));
    EXPECT_EQ("webauthn: OK",
              content::EvalJs(app_frame, kGetAssertionCredID1234ExampleCom));
  }

  // Runs the same requests, and checks that both fail with an error that
  // contains `error`.
  void ExpectRemoteDesktopClientOverrideRejected(
      content::RenderFrameHost* app_frame,
      std::string_view error) {
    EXPECT_THAT(content::EvalJs(app_frame, kMakeCredentialCrossDomainIWA)
                    .ExtractString(),
                testing::HasSubstr(error));
    EXPECT_THAT(content::EvalJs(app_frame, kGetAssertionCredID1234ExampleCom)
                    .ExtractString(),
                testing::HasSubstr(error));
  }

#if !BUILDFLAG(IS_CHROMEOS)
  // Sets the WebAuthenticationRemoteDesktopAllowedOrigins policy to `origin`,
  // from the given scope and source. The policy map carries matching
  // affiliation IDs if the test parameter is true.
  void SetAllowedOriginsPolicy(std::string_view origin,
                               policy::PolicyScope scope,
                               policy::PolicySource source) {
    policy::PolicyMap policies;
    if (GetParam()) {
      policies.SetUserAffiliationIds({kAffiliationId});
      policies.SetDeviceAffiliationIds({kAffiliationId});
    }
    policies.Set(policy::key::kWebAuthenticationRemoteDesktopAllowedOrigins,
                 policy::POLICY_LEVEL_MANDATORY, scope, source,
                 base::Value(base::ListValue().Append(origin)), nullptr);
    policy_provider_.UpdateChromePolicy(policies);
  }

  // Sets the policy to the IWA's origin from the given scope and source, and
  // checks that the IWA can use the remoteDesktopClientOverride extension,
  // whether or not the user is affiliated.
  void ExpectPolicyAppliesWithoutAffiliation(policy::PolicyScope scope,
                                             policy::PolicySource source) {
    VerifyAffiliationExpectations();

    std::unique_ptr<web_app::ScopedBundledIsolatedWebApp> app =
        BuildWebAuthnApp();
    auto url_info = app->Install(profile());
    SetAllowedOriginsPolicy("isolated-app://" + url_info->origin().host(),
                            scope, source);

    std::unique_ptr<content::ScopedAuthenticatorEnvironmentForTesting>
        auth_env = CreateAuthenticatorEnvironment();

    content::RenderFrameHost* app_frame =
        OpenApp(url_info->app_id(), profile());

    EXPECT_FALSE(
        profile()
            ->GetPrefs()
            ->GetList(webauthn::pref_names::kRemoteDesktopAllowedOrigins)
            .empty());
    ExpectRemoteDesktopClientOverrideAllowed(app_frame);
  }
#endif  // !BUILDFLAG(IS_CHROMEOS)

  base::test::ScopedFeatureList scoped_feature_list_;
  web_app::OsIntegrationTestOverrideBlockingRegistration
      os_integration_override_;
#if BUILDFLAG(IS_CHROMEOS)
  policy::DevicePolicyCrosTestHelper test_helper_;
  policy::AffiliationMixin affiliation_mixin_{&mixin_host_, &test_helper_};
  ash::CryptohomeMixin crypto_home_mixin_{&mixin_host_};
#else
  testing::NiceMock<policy::MockConfigurationPolicyProvider> policy_provider_;
#endif

  content::RenderFrameHost* OpenApp(const webapps::AppId& app_id,
                                    Profile* profile) {
    auto* provider = web_app::WebAppProvider::GetForWebApps(profile);
    auto url = std::nullopt;

    base::test::TestFuture<content::WebContents*> future;
    provider->scheduler().LaunchApp(
        app_id, url,
        base::BindOnce([](base::WeakPtr<BrowserWindowInterface>,
                          base::WeakPtr<content::WebContents> web_contents,
                          apps::LaunchContainer) {
          return web_contents.get();
        }).Then(future.GetCallback()));

    auto* web_contents = future.Get();
    content::WaitForLoadStop(web_contents);
    return web_contents->GetPrimaryMainFrame();
  }
};

IN_PROC_BROWSER_TEST_P(WebAuthnIWARemoteDesktopOverrideBrowserTest,
                       PRE_IWAsPolicyAndPrefsSetDifferentRp_id) {
#if BUILDFLAG(IS_CHROMEOS)
  policy::AffiliationTestHelper::PreLoginUser(affiliation_mixin_.account_id());
#endif
}

IN_PROC_BROWSER_TEST_P(WebAuthnIWARemoteDesktopOverrideBrowserTest,
                       IWAsPolicyAndPrefsSetDifferentRp_id) {
  // Test that WebAuthn works inside of IWAs (call to navigator.credentials.get
  // allowed and processed). Positive case with policy and prefs set, rp_id
  // not equals to IWAs caller origin, set in extension, and affiliated/non
  // affiliated user
#if BUILDFLAG(IS_CHROMEOS)
  policy::AffiliationTestHelper::LoginUser(affiliation_mixin_.account_id());
#endif

  VerifyAffiliationExpectations();

  std::unique_ptr<web_app::ScopedBundledIsolatedWebApp> app =
      BuildWebAuthnApp();
  auto url_info = app->Install(profile());
  const std::string iwa_origin = "isolated-app://" + url_info->origin().host();
#if BUILDFLAG(IS_CHROMEOS)
  // Put IWA origin to prefs to emulate values set by
  // WebAuthenticationRemoteDesktopAllowedOrigins policy
  PrefService* prefs = Profile::FromBrowserContext(profile())->GetPrefs();
  prefs->SetList(webauthn::pref_names::kRemoteDesktopAllowedOrigins,
                 base::ListValue().Append(iwa_origin));
#else
  // Set the policy from user-level cloud policy, which only applies to
  // affiliated users.
  SetAllowedOriginsPolicy(iwa_origin, policy::POLICY_SCOPE_USER,
                          policy::POLICY_SOURCE_CLOUD);
#endif  // BUILDFLAG(IS_CHROMEOS)

  // Create and register creds with rp_id equals to caller origin set in
  // remoteDesktopClientOverride extension.
  std::unique_ptr<content::ScopedAuthenticatorEnvironmentForTesting> auth_env =
      CreateAuthenticatorEnvironment();

  content::RenderFrameHost* app_frame = OpenApp(url_info->app_id(), profile());

  if (GetParam()) {
    ExpectRemoteDesktopClientOverrideAllowed(app_frame);
    return;
  }
#if BUILDFLAG(IS_CHROMEOS)
  // The pref is set, but the browser rejects the extension because the user
  // isn't affiliated.
  ExpectRemoteDesktopClientOverrideRejected(
      app_frame,
      "error NotAllowedError: This origin is not permitted to use the "
      "'remoteDesktopClientOverride' extension.");
#else
  // The policy isn't applied for unaffiliated users, so the extension isn't
  // enabled and the request is treated as a claim of another RP ID.
  EXPECT_TRUE(profile()
                  ->GetPrefs()
                  ->GetList(webauthn::pref_names::kRemoteDesktopAllowedOrigins)
                  .empty());
  ExpectRemoteDesktopClientOverrideRejected(app_frame, "error SecurityError");
#endif  // BUILDFLAG(IS_CHROMEOS)
}

#if !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_P(WebAuthnIWARemoteDesktopOverrideBrowserTest,
                       MachinePlatformPolicyAppliesWithoutAffiliation) {
  // Values from machine-level platform policy apply whether or not the user is
  // affiliated.
  ExpectPolicyAppliesWithoutAffiliation(policy::POLICY_SCOPE_MACHINE,
                                        policy::POLICY_SOURCE_PLATFORM);
}

IN_PROC_BROWSER_TEST_P(WebAuthnIWARemoteDesktopOverrideBrowserTest,
                       UserPlatformPolicyAppliesWithoutAffiliation) {
  // Values from user-level platform policy, such as HKCU on Windows, apply
  // whether or not the user is affiliated.
  ExpectPolicyAppliesWithoutAffiliation(policy::POLICY_SCOPE_USER,
                                        policy::POLICY_SOURCE_PLATFORM);
}

IN_PROC_BROWSER_TEST_P(WebAuthnIWARemoteDesktopOverrideBrowserTest,
                       MachineCloudPolicyAppliesWithoutAffiliation) {
  // Values from machine-level cloud policy, such as Chrome Enterprise Core,
  // apply whether or not the user is affiliated.
  ExpectPolicyAppliesWithoutAffiliation(policy::POLICY_SCOPE_MACHINE,
                                        policy::POLICY_SOURCE_CLOUD);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

INSTANTIATE_TEST_SUITE_P(WebAuthnAffiliationCheck,
                         WebAuthnIWARemoteDesktopOverrideBrowserTest,
                         ::testing::Bool(),
                         PrintParam);

}  // namespace
