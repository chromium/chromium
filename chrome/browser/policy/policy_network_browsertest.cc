// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string_view>
#include <utility>

#include "base/command_line.h"
#include "base/compiler_specific.h"
#include "base/containers/span_reader.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/intranet_redirect_detector.h"
#include "chrome/browser/net/profile_network_context_service.h"
#include "chrome/browser/net/profile_network_context_service_factory.h"
#include "chrome/browser/net/system_network_context_manager.h"
#include "chrome/browser/policy/policy_test_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "components/heap_profiling/in_process/heap_profiler_parameters.h"
#include "components/omnibox/browser/intranet_redirector_state.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/policy_constants.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/network_service_instance.h"
#include "content/public/browser/network_service_util.h"
#include "content/public/browser/service_process_host.h"
#include "content/public/browser/service_process_info.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/page_type.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/base/features.h"
#include "net/dns/dns_test_util.h"
#include "net/dns/mock_host_resolver.h"
#include "net/dns/public/util.h"
#include "net/ssl/ssl_config.h"
#include "net/ssl/ssl_server_config.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/ssl_test_util.h"
#include "net/test/test_doh_server.h"
#include "services/cert_verifier/public/mojom/cert_verifier_service_factory.mojom.h"
#include "services/network/public/mojom/host_resolver.mojom.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "services/network/public/mojom/network_service.mojom.h"
#include "services/network/public/mojom/ssl_config.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/boringssl/src/include/openssl/nid.h"
#include "third_party/boringssl/src/include/openssl/ssl.h"
#include "third_party/boringssl/src/include/openssl/tls1.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_switches.h"
#include "chrome/browser/ash/login/saml/fake_saml_idp_mixin.h"
#include "chrome/browser/ash/login/screens/error_screen.h"
#include "chrome/browser/ash/login/test/auth_ui_utils.h"
#include "chrome/browser/ash/login/test/cryptohome_mixin.h"
#include "chrome/browser/ash/login/test/device_state_mixin.h"
#include "chrome/browser/ash/login/test/oobe_base_test.h"
#include "chrome/browser/ash/login/test/oobe_screen_waiter.h"
#include "chrome/browser/ash/login/test/oobe_screens_utils.h"
#include "chrome/browser/ash/login/test/session_manager_state_waiter.h"
#include "chrome/browser/ash/login/users/test_users.h"
#include "chrome/browser/ash/policy/core/device_policy_cros_test_helper.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/ash/login/login_display_host.h"
#include "chrome/browser/ui/webui/ash/login/error_screen_handler.h"
#include "chrome/test/base/fake_gaia_mixin.h"
#include "chromeos/ash/components/browser_context_helper/browser_context_helper.h"
#include "content/public/test/test_navigation_observer.h"
#include "net/base/net_errors.h"
#endif

#if !BUILDFLAG(IS_CHROMEOS)
#include <cstdint>
#include <optional>

#include "base/byte_size.h"
#include "base/numerics/safe_conversions.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/generated_code_cache_settings.h"
#include "content/public/common/content_client.h"
#endif

#if !BUILDFLAG(IS_ANDROID)
// Used by DisableWithNewProfile test. See the comment in above that test.
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/ui_test_utils.h"
#endif

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/gmock_callback_support.h"
#include "chrome/browser/policy/profile_policy_connector.h"
#include "chrome/browser/policy/schema_registry_service.h"
#include "chrome/browser/profiles/profile_impl.h"
#include "components/policy/core/common/cloud/cloud_external_data_manager.h"
#include "components/policy/core/common/cloud/cloud_policy_constants.h"
#include "components/policy/core/common/cloud/mock_user_cloud_policy_store.h"
#include "components/policy/core/common/cloud/profile_cloud_policy_manager.h"
#include "components/policy/core/common/cloud/user_cloud_policy_manager.h"
#include "components/policy/core/common/mock_policy_service.h"
#include "components/policy/core/common/policy_namespace.h"
#include "components/policy/core/common/policy_service.h"
#include "services/network/test/test_network_connection_tracker.h"
#endif

namespace policy {

namespace {

// Returns an SSLServerConfig that causes the test server to reject any TLS
// handshake unless it specifies the three TLS 1.3 cipher names in the expected
// order for CNSA, which is different from the default order. This effectively
// causes the connection to fail unless the PreferSlowCiphers policy is
// correctly configured for "cnsa".
net::SSLServerConfig GetServerConfigForPreferSlowCiphersTest() {
  const auto kExpectedCipherNamesWithPolicy = std::to_array<const char*>(
      {"TLS_AES_256_GCM_SHA384", "TLS_AES_128_GCM_SHA256",
       "TLS_CHACHA20_POLY1305_SHA256"});

  net::SSLServerConfig ssl_config;
  ssl_config.version_min = net::SSL_PROTOCOL_VERSION_TLS1_3;
  ssl_config.version_max = net::SSL_PROTOCOL_VERSION_TLS1_3;
  // Make the test server only accept the expected TLS 1.3 ciphers in the
  // order specified by the policy, or otherwise reject the handshake.
  ssl_config.client_hello_callback_for_testing =
      base::BindLambdaForTesting([&](const SSL_CLIENT_HELLO* client_hello) {
        // Each cipher is encoded as a two-byte, big-endian integer.
        CHECK(client_hello->cipher_suites_len % 2 == 0);
        // SAFETY: BoringSSL API guarantees that `client_hello->cipher_suites`
        // and `client_hello->ciphers_suites_len` describe a valid span.
        auto cipher_suites_reader = base::SpanReader{UNSAFE_BUFFERS(base::span{
            client_hello->cipher_suites, client_hello->cipher_suites_len})};
        uint16_t value;
        std::vector<std::string> cipher_names;
        while (cipher_suites_reader.ReadU16BigEndian(value)) {
          // Skip values we don't recognize as any TLS 1.3 cipher.
          const SSL_CIPHER* cipher = SSL_get_cipher_by_value(value);
          if (!cipher || SSL_CIPHER_get_min_version(cipher) != TLS1_3_VERSION) {
            continue;
          }
          cipher_names.emplace_back(SSL_CIPHER_standard_name(cipher));
        }
        return !std::ranges::search(cipher_names,
                                    kExpectedCipherNamesWithPolicy)
                    .empty();
      });
  return ssl_config;
}

// Returns an SSLServerConfig that causes the test server to reject any TLS
// handshake unless the client offers ML-KEM-1024 for key exchange, which it
// only does if the PreferSlowKexAlgorithms policy is set to "cnsa2".
net::SSLServerConfig GetServerConfigForPreferSlowKexAlgorithmsTest() {
  net::SSLServerConfig ssl_config;
  ssl_config.curves_for_testing = {NID_ML_KEM_1024};
  return ssl_config;
}

bool IsCnsa2KeyExchange(const network::mojom::SSLConfig& config) {
  return config.named_groups_preset ==
         network::mojom::SSLNamedGroupsPreset::kCnsa2;
}

bool IsCnsaCipherOrder(const network::mojom::SSLConfig& config) {
  return config.tls13_cipher_prefer_aes_256;
}

// Describes one of the SSL compliance policies, which share plumbing and
// structure, so that tests can be written generically.
struct ComplianceTestParams {
  // Suffix used in the gtest name.
  const char* name;
  const char* policy_key;
  const char* pref_name;
  // The policy value selecting the configuration compliant with a given scheme.
  const char* compliant_value;
  // The policy value selecting the default configuration.
  const char* default_value;
  // Returns a server config that rejects the handshake unless the client is
  // configured with `compliant_value`.
  net::SSLServerConfig (*server_config)();
  // Returns whether `config` reflects the compliant setting.
  bool (*is_compliant)(const network::mojom::SSLConfig&);
};

constexpr ComplianceTestParams kKeyExchangePolicyParams{
    "KeyExchange",
    key::kPreferSlowKexAlgorithms,
    prefs::kPreferSlowKexAlgorithms,
    "cnsa2",
    "default",
    &GetServerConfigForPreferSlowKexAlgorithmsTest,
    &IsCnsa2KeyExchange,
};

constexpr ComplianceTestParams kCiphersPolicyParams{
    "Ciphers",
    key::kPreferSlowCiphers,
    prefs::kPreferSlowCiphers,
    "cnsa",
    "default",
    &GetServerConfigForPreferSlowCiphersTest,
    &IsCnsaCipherOrder,
};

bool GetLocalStateBooleanPref(const std::string& pref_name) {
  return g_browser_process->local_state()->GetBoolean(pref_name);
}

std::optional<std::string> GetManagedStringPref(
    PrefService* prefs,
    const std::string_view pref_name) {
  if (prefs->IsManagedPreference(pref_name)) {
    return prefs->GetString(pref_name);
  }
  return std::nullopt;
}

std::optional<std::string> GetLocalStateManagedStringPref(
    const std::string_view pref_name) {
  return GetManagedStringPref(g_browser_process->local_state(), pref_name);
}

}  // namespace

class SSLPolicyTest : public PolicyTest {
 public:
  SSLPolicyTest() = default;
  ~SSLPolicyTest() override = default;

  void TearDownOnMainThread() override {
    ASSERT_TRUE(https_server_.ShutdownAndWaitUntilComplete());
    PolicyTest::TearDownOnMainThread();
  }

 protected:
  struct LoadResult {
    bool success;
    std::u16string title;
  };

  bool StartTestServer(const net::SSLServerConfig& ssl_config) {
    https_server_.SetSSLConfig(net::EmbeddedTestServer::CERT_OK, ssl_config);
    https_server_.ServeFilesFromSourceDirectory("chrome/test/data");
    return https_server_.Start();
  }

  LoadResult LoadPage(std::string_view path) {
    return LoadPage(https_server_.GetURL(path));
  }

  LoadResult LoadPage(const GURL& url) {
    EXPECT_TRUE(NavigateToUrl(url, this));
    content::WebContents* web_contents =
        chrome_test_utils::GetActiveWebContents(this);
    if (web_contents->GetController().GetLastCommittedEntry()->GetPageType() ==
        content::PAGE_TYPE_ERROR) {
      return LoadResult{false, u""};
    }
    return LoadResult{true, web_contents->GetTitle()};
  }

  void ExpectVersionOrCipherMismatch() {
    content::WebContents* web_contents =
        chrome_test_utils::GetActiveWebContents(this);
    EXPECT_TRUE(content::EvalJs(web_contents,
                                "document.body.innerHTML.indexOf('ERR_SSL_"
                                "VERSION_OR_CIPHER_MISMATCH') >= 0")
                    .ExtractBool());
  }

  net::EmbeddedTestServer https_server_{net::EmbeddedTestServer::TYPE_HTTPS};
};

class SSLCompliancePolicyTest
    : public SSLPolicyTest,
      public testing::WithParamInterface<ComplianceTestParams> {
 protected:
  const ComplianceTestParams& params() const { return GetParam(); }

  bool StartComplianceTestServer() {
    return StartTestServer(params().server_config());
  }

  // Sets the policy under test to `value` at machine scope and waits for the
  // resulting SSLConfig to reach the network service.
  void SetMachinePolicy(const char* value) {
    PolicyMap policies;
    policies.Set(params().policy_key, POLICY_LEVEL_MANDATORY,
                 POLICY_SCOPE_MACHINE, POLICY_SOURCE_PLATFORM,
                 base::Value(value), nullptr);
    UpdateProviderPolicy(policies);
    g_browser_process->system_network_context_manager()
        ->FlushSSLConfigManagerForTesting();
    content::FlushNetworkServiceInstanceForTesting();
  }

  std::optional<std::string> GetProfileManagedPref() {
    return GetManagedStringPref(chrome_test_utils::GetProfile(this)->GetPrefs(),
                                params().pref_name);
  }

  std::optional<std::string> GetLocalStateManagedPref() {
    return GetLocalStateManagedStringPref(params().pref_name);
  }

  // Returns the SSLConfig that this Profile's ProfileNetworkContextService
  // would hand to a newly created NetworkContext at this time, which should be
  // the NetworkService-global config with this Profile's SSLConfigOverlay
  // applied on top.
  network::mojom::SSLConfigPtr GetProfileInitialSSLConfig() {
    network::mojom::NetworkContextParams params;
    cert_verifier::mojom::CertVerifierCreationParams cert_verifier_params;
    ProfileNetworkContextServiceFactory::GetForContext(
        chrome_test_utils::GetProfile(this))
        ->ConfigureNetworkContextParams(/*in_memory=*/false, base::FilePath(),
                                        &params, &cert_verifier_params);
    return std::move(params.initial_ssl_config);
  }

// The user-scope policy tests are limited to Win/Mac/Linux:
// - ChromeOS has a different setup for user policies. It has no machine-level
//   value for these policies (only the separate DeviceLoginScreen* device
//   policies), so there is no machine/user conflict. Also, the primary user's
//   profile policy is proxied into local_state, so it isn't Profile-only
//   either.
// - Android can't support these tests: ProfileImpl only consults
//   SetCloudPolicyManagerFactoryForTesting() on Windows, Mac, and Linux, so
//   there is no way to give the testing Profile a user policy source aside from
//   the browser-wide `provider_`.
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  // Gives the Profile a UserCloudPolicyManager with a mock store, so that tests
  // can set user-scope policy alongside the machine-scope `provider_`.
  void SetUpInProcessBrowserTestFixture() override {
    SSLPolicyTest::SetUpInProcessBrowserTestFixture();
    ProfileImpl::SetCloudPolicyManagerFactoryForTesting(
        base::BindRepeating(&CreateUserCloudPolicyManager));
  }

  void TearDownInProcessBrowserTestFixture() override {
    ProfileImpl::SetCloudPolicyManagerFactoryForTesting({});
    SSLPolicyTest::TearDownInProcessBrowserTestFixture();
  }

  // Sets the policy under test to `value` at user scope, as cloud user policy
  // would. This reaches only the Profile's PolicyService.
  void SetUserPolicy(const char* value) {
    Profile* profile = chrome_test_utils::GetProfile(this);
    UserCloudPolicyManager* manager = profile->GetUserCloudPolicyManager();
    auto* store =
        static_cast<MockUserCloudPolicyStore*>(manager->core()->store());

    // Wait for the update to be merged into the Profile's PolicyService.
    MockPolicyServiceProviderUpdateObserver observer;
    base::RunLoop run_loop;
    EXPECT_CALL(observer, OnProviderUpdatePropagated(testing::_))
        .Times(testing::AnyNumber());
    EXPECT_CALL(observer, OnProviderUpdatePropagated(manager))
        .WillOnce(base::test::RunClosure(run_loop.QuitClosure()));
    base::ScopedObservation<PolicyService,
                            PolicyService::ProviderUpdateObserver>
        observation(&observer);
    observation.Observe(profile->GetProfilePolicyConnector()->policy_service());

    SetPolicy(&store->policy_map_, params().policy_key, base::Value(value));
    store->NotifyStoreLoaded();
    run_loop.Run();
  }

  // Returns the merged entry from the Profile's PolicyService.
  const PolicyMap::Entry* GetProfilePolicyEntry() {
    return chrome_test_utils::GetProfile(this)
        ->GetProfilePolicyConnector()
        ->policy_service()
        ->GetPolicies(PolicyNamespace(POLICY_DOMAIN_CHROME, std::string()))
        .Get(params().policy_key);
  }

 private:
  static std::variant<std::unique_ptr<UserCloudPolicyManager>,
                      std::unique_ptr<ProfileCloudPolicyManager>>
  CreateUserCloudPolicyManager(Profile* profile) {
    auto store = std::make_unique<testing::NiceMock<MockUserCloudPolicyStore>>(
        dm_protocol::GetChromeUserPolicyType());
    store->NotifyStoreLoaded();
    auto manager = std::make_unique<UserCloudPolicyManager>(
        std::move(store), /*extension_install_user_store=*/nullptr,
        /*component_policy_cache_path=*/base::FilePath(),
        /*external_data_manager=*/nullptr,
        base::SingleThreadTaskRunner::GetCurrentDefault(),
        network::TestNetworkConnectionTracker::CreateGetter());
    manager->Init(profile->GetPolicySchemaRegistryService()->registry());
    return manager;
  }
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
};

INSTANTIATE_TEST_SUITE_P(
    /*no prefix*/,
    SSLCompliancePolicyTest,
    testing::Values(kKeyExchangePolicyParams, kCiphersPolicyParams),
    [](const testing::TestParamInfo<ComplianceTestParams>& info) {
      return std::string(info.param.name);
    });

IN_PROC_BROWSER_TEST_P(SSLCompliancePolicyTest, MachinePolicy) {
  ASSERT_TRUE(StartComplianceTestServer());

  ASSERT_EQ(GetLocalStateManagedPref(), std::nullopt);
  ASSERT_EQ(GetProfileManagedPref(), std::nullopt);
  ASSERT_FALSE(params().is_compliant(*GetProfileInitialSSLConfig()));
  // Should fail to load a page from the test server because, by default, we
  // don't use the policy-compliant configuration.
  ASSERT_FALSE(LoadPage("/title2.html").success);

  // Set the policy to the default value explicitly.
  SetMachinePolicy(params().default_value);
  // Page load should still fail.
  EXPECT_EQ(GetLocalStateManagedPref(), params().default_value);
  EXPECT_FALSE(LoadPage("/title2.html").success);

  // Set the policy-compliant value at machine scope.
  SetMachinePolicy(params().compliant_value);
  // Page load should now succeed.
  EXPECT_EQ(GetLocalStateManagedPref(), params().compliant_value);
  LoadResult result = LoadPage("/title2.html");
  EXPECT_TRUE(result.success);
  EXPECT_EQ(u"Title Of Awesomeness", result.title);
  // A machine-scope value is applied to the Profile prefs as well as to
  // local_state, and the Profile's SSLConfigOverlay reflects it in the
  // SSLConfig handed to the Profile's NetworkContexts.
  EXPECT_EQ(GetProfileManagedPref(), params().compliant_value);
  EXPECT_TRUE(params().is_compliant(*GetProfileInitialSSLConfig()));

  // Set the policy to an unrecognized value; this falls back to the default
  // configuration.
  SetMachinePolicy("bogus");
  // Page load should now fail.
  EXPECT_EQ(GetLocalStateManagedPref(), "bogus");
  EXPECT_FALSE(LoadPage("/title2.html").success);
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
// A user-scope value applies to the Profile's NetworkContexts only; the
// browser-wide configuration, controlled by local_state, is unaffected.
IN_PROC_BROWSER_TEST_P(SSLCompliancePolicyTest,
                       UserPolicyAppliesOnlyToProfile) {
  ASSERT_TRUE(StartComplianceTestServer());

  ASSERT_EQ(GetLocalStateManagedPref(), std::nullopt);
  ASSERT_EQ(GetProfileManagedPref(), std::nullopt);
  ASSERT_FALSE(params().is_compliant(*GetProfileInitialSSLConfig()));
  ASSERT_FALSE(LoadPage("/title2.html").success);

  // Set the policy-compliant value at user scope.
  SetUserPolicy(params().compliant_value);

  EXPECT_EQ(GetLocalStateManagedPref(), std::nullopt);
  EXPECT_EQ(GetProfileManagedPref(), params().compliant_value);
  EXPECT_TRUE(params().is_compliant(*GetProfileInitialSSLConfig()));

  const PolicyMap::Entry* entry = GetProfilePolicyEntry();
  ASSERT_TRUE(entry);
  EXPECT_EQ(entry->scope, POLICY_SCOPE_USER);
  EXPECT_TRUE(entry->conflicts.empty());

  // Page load via the Profile NetworkContext should now succeed.
  LoadResult result = LoadPage("/title2.html");
  EXPECT_TRUE(result.success);
  EXPECT_EQ(u"Title Of Awesomeness", result.title);
}

// When the two scopes disagree, the machine value overrides the user value.
IN_PROC_BROWSER_TEST_P(SSLCompliancePolicyTest,
                       MachineScopeOverridesUserScope) {
  ASSERT_TRUE(StartComplianceTestServer());
  const auto kOptions =
      std::to_array({params().default_value, params().compliant_value});
  for (const size_t machine_value_index : {0, 1}) {
    const char* machine_value = kOptions[machine_value_index];
    const char* user_value =
        kOptions[(machine_value_index + 1) % kOptions.size()];
    SetMachinePolicy(machine_value);
    SetUserPolicy(user_value);

    bool is_compliant = machine_value == params().compliant_value;
    EXPECT_EQ(GetProfileManagedPref(), machine_value);
    EXPECT_EQ(GetLocalStateManagedPref(), machine_value);
    EXPECT_EQ(params().is_compliant(*GetProfileInitialSSLConfig()),
              is_compliant);
    EXPECT_EQ(LoadPage("/title2.html").success, is_compliant);

    const PolicyMap::Entry* entry = GetProfilePolicyEntry();
    ASSERT_TRUE(entry);
    EXPECT_EQ(entry->scope, POLICY_SCOPE_MACHINE);
    // The conflict is reported as informational, because the policy specifies
    // `uses_machine_and_user_values`.
    ASSERT_EQ(entry->conflicts.size(), 1u);
    EXPECT_EQ(entry->conflicts[0].entry().scope, POLICY_SCOPE_USER);
    EXPECT_TRUE(entry->HasMessage(PolicyMap::MessageType::kInfo));
    EXPECT_FALSE(entry->HasMessage(PolicyMap::MessageType::kWarning));
  }
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_CHROMEOS)
// Tests for the device login screen policies on ChromeOS, using a SAML login
// flow for ease of testing. SAML-related test code is adapted from
// //chrome/browser/ash/login/saml/saml_browsertest.cc.
class SSLDeviceLoginScreenPolicyTest : public ash::OobeBaseTest {
 public:
  SSLDeviceLoginScreenPolicyTest() {
    // Delay starting the SAML test server to customize the server behavior for
    // each test.
    fake_saml_idp_.set_auto_start_saml_servers(false);
    // Prevent the default FakeGaia configuration from overwriting SAML configs.
    fake_gaia_.set_initialize_configuration(false);
  }

  ~SSLDeviceLoginScreenPolicyTest() override = default;

  void SetUpCommandLine(base::CommandLine* command_line) override {
    ash::OobeBaseTest::SetUpCommandLine(command_line);
    command_line->AppendSwitch(ash::switches::kOobeSkipPostLogin);
    command_line->AppendSwitch(ash::switches::kAllowFailedPolicyFetchForTest);
  }

  void SetUpOnMainThread() override {
    ash::OobeBaseTest::SetUpOnMainThread();
    login_profile_ = Profile::FromBrowserContext(
        ash::BrowserContextHelper::Get()->GetSigninBrowserContext());
    ASSERT_TRUE(login_profile_);
    policy_helper_.InstallOwnerKey();
  }

  void TearDownOnMainThread() override {
    login_profile_ = nullptr;
    ash::OobeBaseTest::TearDownOnMainThread();
  }

  bool StartFakeSamlServerWithConfig(const net::SSLServerConfig& ssl_config) {
    fake_saml_idp_.saml_server()->SetSSLConfig(
        ash::FakeSamlIdpMixin::GetServerCertConfig(), ssl_config);
    return fake_saml_idp_.StartSamlServersNow();
  }

  std::optional<std::string> GetLoginProfileManagedStringPref(
      const std::string_view pref_name) {
    return GetManagedStringPref(login_profile_->GetPrefs(), pref_name);
  }

  void RefreshDevicePoliciesAndWaitForPrefChange(
      const std::string_view pref_name) {
    PrefService* prefs = login_profile_->GetPrefs();
    ASSERT_TRUE(prefs);

    PrefChangeRegistrar registrar;
    base::test::TestFuture<std::string_view> pref_changed_future;
    registrar.Init(prefs);
    registrar.Add(pref_name,
                  base::BindRepeating(
                      pref_changed_future.GetRepeatingCallback(), pref_name));
    policy_helper_.RefreshDevicePolicy();
    EXPECT_EQ(pref_name, pref_changed_future.Take());
  }

  // If `expected_net_error` is std::nullopt, then SAML login is expected to
  // succeed. Otherwise this expects to see an error screen when attempting to
  // load the SAML page.
  void SetUpAndAttemptSamlLogin(
      std::optional<net::Error> expected_net_error = std::nullopt) {
    fake_gaia_.fake_gaia()->RegisterSamlUser(account_id_.GetUserEmail(),
                                             fake_saml_idp_.GetSamlPageUrl());
    fake_gaia_.fake_gaia()->SetConfigurationHelper(account_id_.GetUserEmail(),
                                                   "fake-auth-SID-cookie",
                                                   "fake-auth-LSID-cookie");
    fake_gaia_.SetupFakeGaiaForLogin(account_id_.GetUserEmail(),
                                     account_id_.GetGaiaId(),
                                     FakeGaiaMixin::kFakeRefreshToken);
    fake_saml_idp_.SetLoginHTMLTemplate("saml_login.html");

    ash::OobeUI* oobe_ui = ash::LoginDisplayHost::default_host()->GetOobeUI();
    ash::test::OobeScreenWatcher<ash::ErrorScreenView> error_screen_watcher(
        oobe_ui);

    // Wait for the Gaia signin UI to load (in a webview).
    std::unique_ptr<ash::test::GaiaPageActor> gaia_ui =
        ash::test::AwaitGaiaSigninUI();

    std::optional<content::TestNavigationObserver>
        navigation_net_error_observer;
    if (expected_net_error.has_value()) {
      // Observe the OOBE UI and its children, including the signin webview, for
      // the expected net::Error.
      content::WebContents* oobe_web_contents =
          ash::LoginDisplayHost::default_host()->GetOobeWebContents();
      navigation_net_error_observer.emplace(oobe_web_contents,
                                            *expected_net_error);
      for (content::WebContents* wc :
           oobe_web_contents->GetInnerWebContents()) {
        navigation_net_error_observer->WatchWebContents(wc);
      }
    }

    // Submit the user's email to load the SAML page.
    gaia_ui->SubmitFullAuthEmail(account_id_);

    if (expected_net_error.has_value()) {
      navigation_net_error_observer->WaitForNavigationFinished();
      EXPECT_FALSE(navigation_net_error_observer->last_navigation_succeeded());
      EXPECT_EQ(navigation_net_error_observer->last_net_error_code(),
                *expected_net_error);
      const GURL& error_nav_url =
          navigation_net_error_observer->last_navigation_url();
      GURL::Replacements remove_query_str;
      remove_query_str.ClearQuery();
      EXPECT_EQ(error_nav_url.ReplaceComponents(remove_query_str),
                fake_saml_idp_.GetSamlPageUrl());

      if (!error_screen_watcher.has_target_screen_been_shown()) {
        ash::OobeScreenWaiter(ash::ErrorScreenView::kScreenId).Wait();
      }
      EXPECT_TRUE(error_screen_watcher.has_target_screen_been_shown());
      // The ErrorScreen sees issues with SAML page loading as "offline".
      // We don't currently see the ash::NetworkError::ERROR_REASON_FRAME_ERROR
      // that has been passed to ErrorScreen.
      EXPECT_EQ(oobe_ui->GetErrorScreen()->GetErrorState(),
                ash::NetworkError::ERROR_STATE_OFFLINE);
      return;
    }

    auto saml_waiter = CreateGaiaPageEventWaiter("samlPageLoaded");
    // The back button appears when the UI is ready.
    WaitForGaiaPageBackButtonUpdate();
    saml_waiter->Wait();
    // Fill in the SAML IdP form and submit.
    SigninFrameJS().TypeIntoPath("fake_user", {"Email"});
    SigninFrameJS().TypeIntoPath("fake_password", {"Password"});
    SigninFrameJS().TapOn("Submit");
    ash::test::WaitForPrimaryUserSessionStart();
    EXPECT_FALSE(error_screen_watcher.has_target_screen_been_shown());
  }

 protected:
  AccountId account_id_ = AccountId::FromUserEmailGaiaId(
      ash::saml_test_users::kFirstUserCorpExampleComEmail,
      FakeGaiaMixin::kFakeUserGaiaId);
  ash::CryptohomeMixin cryptohome_mixin_{&mixin_host_};
  ash::DeviceStateMixin device_state_{
      &mixin_host_,
      ash::DeviceStateMixin::State::OOBE_COMPLETED_CLOUD_ENROLLED};
  DevicePolicyCrosTestHelper policy_helper_;
  FakeGaiaMixin fake_gaia_{&mixin_host_};
  ash::FakeSamlIdpMixin fake_saml_idp_{&mixin_host_, &fake_gaia_};
  raw_ptr<Profile> login_profile_ = nullptr;
};

IN_PROC_BROWSER_TEST_F(SSLDeviceLoginScreenPolicyTest,
                       DeviceLoginScreenPreferSlowKexAlgorithmsPolicy) {
  // Set up the SAML server so it only allows clients supporting ML-KEM-1024.
  net::SSLServerConfig ssl_config;
  ssl_config.curves_for_testing = {NID_ML_KEM_1024};
  ASSERT_TRUE(StartFakeSamlServerWithConfig(ssl_config));

  // Check the initial state (no device or user policy).
  ASSERT_EQ(GetLoginProfileManagedStringPref(prefs::kPreferSlowKexAlgorithms),
            std::nullopt);
  ASSERT_EQ(GetLocalStateManagedStringPref(prefs::kPreferSlowKexAlgorithms),
            std::nullopt);

  // Set the device login screen policy to cnsa2 to prefer ML-KEM-1024.
  policy_helper_.device_policy()
      ->payload()
      .mutable_deviceloginscreenpreferslowkexalgorithms()
      ->set_value("cnsa2");
  RefreshDevicePoliciesAndWaitForPrefChange(prefs::kPreferSlowKexAlgorithms);
  content::FlushNetworkServiceInstanceForTesting();

  // The pref is now set to the correct value in the login profile, and the
  // local state is unaffected.
  EXPECT_EQ(GetLoginProfileManagedStringPref(prefs::kPreferSlowKexAlgorithms),
            "cnsa2");
  EXPECT_EQ(GetLocalStateManagedStringPref(prefs::kPreferSlowKexAlgorithms),
            std::nullopt);

  // Login should succeed.
  SetUpAndAttemptSamlLogin();
}

IN_PROC_BROWSER_TEST_F(
    SSLDeviceLoginScreenPolicyTest,
    PreferSlowKexAlgorithmsDefaultOnLoginScreen_HandshakeFails) {
  // Set up the SAML server so it only allows clients supporting ML-KEM-1024.
  net::SSLServerConfig ssl_config;
  ssl_config.curves_for_testing = {NID_ML_KEM_1024};
  ASSERT_TRUE(StartFakeSamlServerWithConfig(ssl_config));

  // Without the value "cnsa2" for the device login screen policy, SAML login
  // should not work because we cannot negotiate any group for key exchange.
  ASSERT_EQ(GetLoginProfileManagedStringPref(prefs::kPreferSlowKexAlgorithms),
            std::nullopt);
  SetUpAndAttemptSamlLogin(net::ERR_SSL_VERSION_OR_CIPHER_MISMATCH);
}

IN_PROC_BROWSER_TEST_F(SSLDeviceLoginScreenPolicyTest,
                       DeviceLoginScreenPreferSlowCiphersPolicy) {
  // Set up the SAML server so it only allows clients with the CNSA cipher list
  // order.
  ASSERT_TRUE(
      StartFakeSamlServerWithConfig(GetServerConfigForPreferSlowCiphersTest()));

  // Check the initial state (no device or user policy).
  ASSERT_EQ(GetLoginProfileManagedStringPref(prefs::kPreferSlowCiphers),
            std::nullopt);
  ASSERT_EQ(GetLocalStateManagedStringPref(prefs::kPreferSlowCiphers),
            std::nullopt);

  // Set the device login screen policy to cnsa to prefer the TLS 1.3 ciphers in
  // the expected order.
  policy_helper_.device_policy()
      ->payload()
      .mutable_deviceloginscreenpreferslowciphers()
      ->set_value("cnsa");
  RefreshDevicePoliciesAndWaitForPrefChange(prefs::kPreferSlowCiphers);

  // The pref is now set to the correct value in the login profile, and the
  // local state is unaffected.
  EXPECT_EQ(GetLoginProfileManagedStringPref(prefs::kPreferSlowCiphers),
            "cnsa");
  EXPECT_EQ(GetLocalStateManagedStringPref(prefs::kPreferSlowCiphers),
            std::nullopt);

  // Login should succeed.
  SetUpAndAttemptSamlLogin();
}

IN_PROC_BROWSER_TEST_F(SSLDeviceLoginScreenPolicyTest,
                       PreferSlowCiphersDefaultOnLoginScreen_HandshakeFails) {
  // Set up the SAML server so it only allows clients with the CNSA cipher list
  // order.
  ASSERT_TRUE(
      StartFakeSamlServerWithConfig(GetServerConfigForPreferSlowCiphersTest()));

  // Without the value "cnsa" for the device login screen policy, SAML login
  // should not work because the test server rejects the handshake.
  ASSERT_EQ(GetLoginProfileManagedStringPref(prefs::kPreferSlowCiphers),
            std::nullopt);
  SetUpAndAttemptSamlLogin(net::ERR_SSL_VERSION_OR_CIPHER_MISMATCH);
}
#endif  // BUILDFLAG(IS_CHROMEOS)

// Tests the interaction between features::kCryptographyComplianceCnsa and the
// policies. The test parameter indicates whether the feature is enabled.
class SSLPolicyTestWithCnsaFeature : public SSLPolicyTest,
                                     public testing::WithParamInterface<bool> {
 public:
  SSLPolicyTestWithCnsaFeature() {
    features_.InitWithFeatureState(features::kCryptographyComplianceCnsa,
                                   IsCnsaFeatureEnabled());
  }

  bool IsCnsaFeatureEnabled() const { return GetParam(); }

 private:
  base::test::ScopedFeatureList features_;
};

INSTANTIATE_TEST_SUITE_P(/*no prefix*/,
                         SSLPolicyTestWithCnsaFeature,
                         testing::Bool());

IN_PROC_BROWSER_TEST_P(SSLPolicyTestWithCnsaFeature,
                       CryptographyComplianceFeatureKeyExchange) {
  net::SSLServerConfig ssl_config;
  ssl_config.curves_for_testing = {NID_ML_KEM_1024};
  ASSERT_TRUE(StartTestServer(ssl_config));

  // If the policies disable CNSA behavior, the base::Feature can override and
  // enable it.
  {
    PolicyMap policies;
    SetPolicy(&policies, key::kPreferSlowKexAlgorithms, base::Value("default"));
#if BUILDFLAG(IS_CHROMEOS)
    SetPolicy(&policies, key::kDeviceLoginScreenPreferSlowKexAlgorithms,
              base::Value("default"));
#endif
    UpdateProviderPolicy(policies);
    content::FlushNetworkServiceInstanceForTesting();
  }

  EXPECT_EQ(GetLocalStateManagedStringPref(prefs::kPreferSlowKexAlgorithms),
            "default");
  LoadResult result = LoadPage("/title2.html");
  EXPECT_EQ(result.success, IsCnsaFeatureEnabled());

  // If the policy enables CNSA behavior, it is enabled regardless of the
  // base::Feature.
  {
    PolicyMap policies;
    SetPolicy(&policies, key::kPreferSlowKexAlgorithms, base::Value("cnsa2"));
#if BUILDFLAG(IS_CHROMEOS)
    SetPolicy(&policies, key::kDeviceLoginScreenPreferSlowKexAlgorithms,
              base::Value("cnsa2"));
#endif
    UpdateProviderPolicy(policies);
    content::FlushNetworkServiceInstanceForTesting();
  }

  EXPECT_EQ(GetLocalStateManagedStringPref(prefs::kPreferSlowKexAlgorithms),
            "cnsa2");
  result = LoadPage("/title2.html");
  EXPECT_TRUE(result.success);
}

IN_PROC_BROWSER_TEST_P(SSLPolicyTestWithCnsaFeature,
                       CryptographyComplianceFeatureCiphers) {
  ASSERT_TRUE(StartTestServer(GetServerConfigForPreferSlowCiphersTest()));

  // If the policy disables CNSA behavior, the base::Feature can override and
  // enable it.
  {
    PolicyMap policies;
    SetPolicy(&policies, key::kPreferSlowCiphers, base::Value("default"));
#if BUILDFLAG(IS_CHROMEOS)
    SetPolicy(&policies, key::kDeviceLoginScreenPreferSlowCiphers,
              base::Value("default"));
#endif
    UpdateProviderPolicy(policies);
    content::FlushNetworkServiceInstanceForTesting();
  }

  EXPECT_EQ(GetLocalStateManagedStringPref(prefs::kPreferSlowCiphers),
            "default");
  LoadResult result = LoadPage("/title2.html");
  EXPECT_EQ(result.success, IsCnsaFeatureEnabled());

  // If the policy enables CNSA behavior, it is enabled regardless of the
  // base::Feature.
  {
    PolicyMap policies;
    SetPolicy(&policies, key::kPreferSlowCiphers, base::Value("cnsa"));
#if BUILDFLAG(IS_CHROMEOS)
    SetPolicy(&policies, key::kDeviceLoginScreenPreferSlowCiphers,
              base::Value("cnsa"));
#endif
    UpdateProviderPolicy(policies);
    content::FlushNetworkServiceInstanceForTesting();
  }

  EXPECT_EQ(GetLocalStateManagedStringPref(prefs::kPreferSlowCiphers), "cnsa");
  result = LoadPage("/title2.html");
  EXPECT_TRUE(result.success);
}

class ECHPolicyTest : public SSLPolicyTest {
 public:
  // a.test is covered by `CERT_TEST_NAMES`.
  static constexpr std::string_view kHostname = "a.test";
  static constexpr std::string_view kPublicName = "public-name.test";
  static constexpr std::string_view kDohServerHostname = "doh.test";

  static constexpr std::string_view kECHSuccessTitle = "Negotiated ECH";
  static constexpr std::string_view kECHFailureTitle = "Did not negotiate ECH";

  ECHPolicyTest() : ech_server_{net::EmbeddedTestServer::TYPE_HTTPS} {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/
        {{net::features::kUseDnsHttpsSvcb,
          {{"UseDnsHttpsSvcbEnforceSecureResponse", "true"}}}},
        /*disabled_features=*/{});
  }

  void SetUpOnMainThread() override {
    // Configure `ech_server_` to enable and require ECH.
    net::SSLServerConfig server_config;
    std::vector<uint8_t> ech_config_list;
    server_config.ech_keys = net::MakeTestEchKeys(
        kPublicName, /*max_name_len=*/64, &ech_config_list);
    ASSERT_TRUE(server_config.ech_keys);
    ech_server_.RegisterRequestHandler(
        base::BindRepeating(&ECHPolicyTest::HandleRequest));
    ech_server_.SetSSLConfig(net::EmbeddedTestServer::CERT_TEST_NAMES,
                             server_config);

    ASSERT_TRUE(ech_server_.Start());

    // Start a DoH server, which ensures we use a resolver with HTTPS RR
    // support. Configure it to serve records for `ech_server_`.
    doh_server_.SetHostname(kDohServerHostname);
    url::SchemeHostPort ech_host(GetURL("/"));
    doh_server_.AddAddressRecord(ech_host.host(),
                                 net::IPAddress::IPv4Localhost());
    doh_server_.AddRecord(net::BuildTestHttpsServiceRecord(
        net::dns_util::GetNameForHttpsQuery(ech_host),
        /*priority=*/1, /*service_name=*/ech_host.host(),
        {net::BuildTestHttpsServiceEchConfigParam(ech_config_list)}));
    ASSERT_TRUE(doh_server_.Start());

    // Add a single bootstrapping rule so we can resolve the DoH server.
    host_resolver()->AddRule(kDohServerHostname, "127.0.0.1");

    // The net stack doesn't enable DoH when it can't find a system DNS config
    // (see https://crbug.com/40198483).
    SetReplaceSystemDnsConfig();

    // Via policy, configure the network service to use `doh_server_`.
    UpdateProviderPolicy(PolicyMapWithDohServer());
    content::FlushNetworkServiceInstanceForTesting();
  }

  PolicyMap PolicyMapWithDohServer() {
    PolicyMap policies;
    SetPolicy(&policies, key::kDnsOverHttpsMode, base::Value("secure"));
    SetPolicy(&policies, key::kDnsOverHttpsTemplates,
              base::Value(doh_server_.GetTemplate()));
    return policies;
  }

  GURL GetURL(std::string_view path) {
    return ech_server_.GetURL(kHostname, path);
  }

 private:
  static std::unique_ptr<net::test_server::HttpResponse> HandleRequest(
      const net::test_server::HttpRequest& request) {
    auto response = std::make_unique<net::test_server::BasicHttpResponse>();
    response->set_content_type("text/html; charset=utf-8");
    if (request.ssl_info->encrypted_client_hello) {
      response->set_content(
          base::StrCat({"<title>", kECHSuccessTitle, "</title>"}));
    } else {
      response->set_content(
          base::StrCat({"<title>", kECHFailureTitle, "</title>"}));
    }
    return response;
  }

  base::test::ScopedFeatureList scoped_feature_list_;
  net::TestDohServer doh_server_;
  net::EmbeddedTestServer ech_server_;
};

IN_PROC_BROWSER_TEST_F(ECHPolicyTest, ECHEnabledPolicy) {
  // By default, the policy does not inhibit ECH.
  EXPECT_TRUE(GetLocalStateBooleanPref(prefs::kEncryptedClientHelloEnabled));
  LoadResult result = LoadPage(GetURL("/a"));
  EXPECT_TRUE(result.success);
  EXPECT_EQ(base::ASCIIToUTF16(kECHSuccessTitle), result.title);

  // Disable the policy.
  PolicyMap policies = PolicyMapWithDohServer();
  SetPolicy(&policies, key::kEncryptedClientHelloEnabled, base::Value(false));
  UpdateProviderPolicy(policies);
  content::FlushNetworkServiceInstanceForTesting();

  // ECH should no longer be enabled.
  EXPECT_FALSE(GetLocalStateBooleanPref(prefs::kEncryptedClientHelloEnabled));
  result = LoadPage(GetURL("/b"));
  EXPECT_TRUE(result.success);
  EXPECT_EQ(base::ASCIIToUTF16(kECHFailureTitle), result.title);
}

// https://crbug.com/475587477 means that requests shortly after the network
// service starts can fail or crash the browser process on DCHECK-enabled
// builds. Skip tests that restart the network service on Windows for now.
// TODO(https://crbug.com/475587477): Remove this and enable the tests on
// Windows.
constexpr bool kSuffersFromBug475587477 = BUILDFLAG(IS_WIN);

// TLS13EarlyDataPolicyTest relies on the fact that EmbeddedTestServer
// uses HTTP/1.1 without connection reuse (unless the protocol is explicitly
// specified). If EmbeddedTestServer ever gains connection reuse by default,
// we'll need to force it off.
class TLS13EarlyDataPolicyTestBase
    : public SSLPolicyTest,
      public ::testing::WithParamInterface<bool> {
 public:
  static constexpr std::string_view kHostname = "a.test";
  static constexpr std::string_view kEarlyDataCheckPath = "/test-request";
  static constexpr std::string_view kEarlyDataAcceptedTitle = "accepted";
  static constexpr std::string_view kEarlyDataNotAcceptedTitle = "not accepted";

  // net::features::kEnableTLS13EarlyData will be enabled or disabled depending
  // on the value of `feature_enabled`.
  explicit TLS13EarlyDataPolicyTestBase(bool feature_enabled)
      : test_server_{net::EmbeddedTestServer::TYPE_HTTPS} {
    std::vector<base::test::FeatureRef> enabled_features;
    std::vector<base::test::FeatureRef> disabled_features;
    auto& happy_eyeballs_feature_list =
        GetParam() ? enabled_features : disabled_features;
    happy_eyeballs_feature_list.emplace_back(net::features::kHappyEyeballsV3);
    auto& early_data_feature_list =
        feature_enabled ? enabled_features : disabled_features;
    early_data_feature_list.emplace_back(net::features::kEnableTLS13EarlyData);
    // Heap profiling makes the tests that call
    // content::RestartNetworkService() flakily crash. so force it off.
    // TODO(crbug.com/470131729): Re-enable heap profiler reporting.
    disabled_features.emplace_back(heap_profiling::kHeapProfilerReporting);

    feature_list_.InitWithFeatures(enabled_features, disabled_features);
    // This is needed for the tests that restart the network service to work.
    content::ForceOutOfProcessNetworkService();
  }

  void SetUpOnMainThread() override {
    net::SSLServerConfig server_config;
    server_config.early_data_enabled = true;
    test_server_.RegisterRequestHandler(
        base::BindRepeating(&TLS13EarlyDataPolicyTestBase::HandleRequest));
    test_server_.SetSSLConfig(net::EmbeddedTestServer::CERT_TEST_NAMES,
                              server_config);
    ASSERT_TRUE(test_server_.Start());

    host_resolver()->AddRule(kHostname, "127.0.0.1");
  }

  GURL GetURL(std::string_view path) {
    return test_server_.GetURL(kHostname, path);
  }

  GURL GetTestPageURL() { return GetURL("/index.html"); }

  void NavigateToTestPage() {
    ASSERT_TRUE(NavigateToUrl(GetTestPageURL(), this));
  }

  std::string FetchResourceForEarlyDataCheck(
      content::WebContents* for_web_contents = nullptr) {
    if (!for_web_contents) {
      for_web_contents = chrome_test_utils::GetActiveWebContents(this);
    }
    // Navigating to the test page can trigger speculative preconnects to the
    // test server. Such a socket does a full handshake in parallel with the
    // navigation's connection, before any session ticket is cached, and then
    // sits idle. If the fetch below picked it up, its request would not be
    // sent as early data. Close all connections (which also cancels pending
    // preconnects) so that the fetch makes a new connection that resumes a
    // cached session. This does not clear the session cache.
    base::test::TestFuture<void> close_future;
    for_web_contents->GetBrowserContext()
        ->GetDefaultStoragePartition()
        ->GetNetworkContext()
        ->CloseAllConnections(close_future.GetCallback());
    EXPECT_TRUE(close_future.Wait());
    content::EvalJsResult result = content::EvalJs(
        for_web_contents, content::JsReplace(R"(
      fetch($1).then(res => res.text())
    )",
                                             GetURL(kEarlyDataCheckPath)));
    return result.ExtractString();
  }

  static void RestartNetworkServiceAndWaitUntilReady() {
    // This is a DCHECK() just because a CHECK() would lead to an unreachable
    // code compiler error on Windows.
    DCHECK(!kSuffersFromBug475587477);

    content::RestartNetworkService();
    content::FlushNetworkServiceInstanceForTesting();
  }

 private:
  static std::unique_ptr<net::test_server::HttpResponse> HandleRequest(
      const net::test_server::HttpRequest& request) {
    auto response = std::make_unique<net::test_server::BasicHttpResponse>();
    response->AddCustomHeader("Connection", "close");
    if (request.GetURL().GetPath() == kEarlyDataCheckPath) {
      response->set_content_type("text/plain; charset=utf-8");
      if (request.ssl_info->early_data_accepted) {
        response->set_content(kEarlyDataAcceptedTitle);
      } else {
        response->set_content(kEarlyDataNotAcceptedTitle);
      }
    } else {
      response->set_content_type("text/html; charset=utf-8");
      response->set_content("<html></html>");
    }
    return response;
  }

  base::test::ScopedFeatureList feature_list_;
  net::EmbeddedTestServer test_server_;
};

class TLS13EarlyDataPolicyTest : public TLS13EarlyDataPolicyTestBase {
 public:
  TLS13EarlyDataPolicyTest()
      : TLS13EarlyDataPolicyTestBase(/*feature_enabled=*/false) {}
};

INSTANTIATE_TEST_SUITE_P(, TLS13EarlyDataPolicyTest, ::testing::Bool());

IN_PROC_BROWSER_TEST_P(TLS13EarlyDataPolicyTest,
                       TLS13EarlyDataPolicyNoOverride) {
  EXPECT_FALSE(GetLocalStateBooleanPref(prefs::kTLS13EarlyDataEnabled));

  NavigateToTestPage();

  EXPECT_EQ(FetchResourceForEarlyDataCheck(), kEarlyDataNotAcceptedTitle);
}

// TODO(crbug.com/418717917, crbug.com/419211957): Flaky on Windows and Android.
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_ANDROID)
#define MAYBE_TLS13EarlyDataPolicyEnable DISABLED_TLS13EarlyDataPolicyEnable
#else
#define MAYBE_TLS13EarlyDataPolicyEnable TLS13EarlyDataPolicyEnable
#endif
IN_PROC_BROWSER_TEST_P(TLS13EarlyDataPolicyTest,
                       MAYBE_TLS13EarlyDataPolicyEnable) {
  PolicyMap policies;
  SetPolicy(&policies, key::kTLS13EarlyDataEnabled, base::Value(true));
  UpdateProviderPolicy(policies);
  EXPECT_TRUE(GetLocalStateBooleanPref(prefs::kTLS13EarlyDataEnabled));
  content::FlushNetworkServiceInstanceForTesting();

  NavigateToTestPage();

  EXPECT_EQ(FetchResourceForEarlyDataCheck(), kEarlyDataAcceptedTitle);
}

IN_PROC_BROWSER_TEST_P(TLS13EarlyDataPolicyTest, TLS13EarlyDataPolicyDisable) {
  PolicyMap policies;
  SetPolicy(&policies, key::kTLS13EarlyDataEnabled, base::Value(false));
  UpdateProviderPolicy(policies);
  EXPECT_FALSE(GetLocalStateBooleanPref(prefs::kTLS13EarlyDataEnabled));

  NavigateToTestPage();

  EXPECT_EQ(FetchResourceForEarlyDataCheck(), kEarlyDataNotAcceptedTitle);
}

// TODO(crbug.com/475587477, crbug.com/477510552): Flaky on Windows and Android.
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_ANDROID)
#define MAYBE_EnableWithRestart DISABLED_EnableWithRestart
#else
#define MAYBE_EnableWithRestart EnableWithRestart
#endif
IN_PROC_BROWSER_TEST_P(TLS13EarlyDataPolicyTest, MAYBE_EnableWithRestart) {
  PolicyMap policies;
  SetPolicy(&policies, key::kTLS13EarlyDataEnabled, base::Value(true));
  UpdateProviderPolicy(policies);
  EXPECT_TRUE(GetLocalStateBooleanPref(prefs::kTLS13EarlyDataEnabled));
  content::FlushNetworkServiceInstanceForTesting();

  // Restart to ensure that the policy setting persists.
  RestartNetworkServiceAndWaitUntilReady();

  NavigateToTestPage();

  EXPECT_EQ(FetchResourceForEarlyDataCheck(), kEarlyDataAcceptedTitle);
}

class TLS13EarlyDataPolicyEnabledByDefaultTest
    : public TLS13EarlyDataPolicyTestBase {
 public:
  TLS13EarlyDataPolicyEnabledByDefaultTest()
      : TLS13EarlyDataPolicyTestBase(/*feature_enabled=*/true) {}
};

INSTANTIATE_TEST_SUITE_P(,
                         TLS13EarlyDataPolicyEnabledByDefaultTest,
                         ::testing::Bool());

IN_PROC_BROWSER_TEST_P(TLS13EarlyDataPolicyEnabledByDefaultTest, Disable) {
  PolicyMap policies;
  SetPolicy(&policies, key::kTLS13EarlyDataEnabled, base::Value(false));
  UpdateProviderPolicy(policies);
  EXPECT_FALSE(GetLocalStateBooleanPref(prefs::kTLS13EarlyDataEnabled));
  content::FlushNetworkServiceInstanceForTesting();

  NavigateToTestPage();

  EXPECT_EQ(FetchResourceForEarlyDataCheck(), kEarlyDataNotAcceptedTitle);
}

IN_PROC_BROWSER_TEST_P(TLS13EarlyDataPolicyEnabledByDefaultTest,
                       DisableWithRestart) {
  if (kSuffersFromBug475587477) {
    GTEST_SKIP()
        << "Test is flaky on this platform due to https://crbug.com/475587477";
  }
  PolicyMap policies;
  SetPolicy(&policies, key::kTLS13EarlyDataEnabled, base::Value(false));
  UpdateProviderPolicy(policies);
  EXPECT_FALSE(GetLocalStateBooleanPref(prefs::kTLS13EarlyDataEnabled));
  content::FlushNetworkServiceInstanceForTesting();

  // Restart to ensure that the policy setting persists.
  RestartNetworkServiceAndWaitUntilReady();

  NavigateToTestPage();

  EXPECT_EQ(FetchResourceForEarlyDataCheck(), kEarlyDataNotAcceptedTitle);
}

#if !BUILDFLAG(IS_ANDROID)
// This test doesn't work on Android because off-the-record profiles work
// differently there. The behavior being tested is cross-platform, so it is not
// critical to test on Android, but it would be better.
// TODO(crbug.com/469517452): Make this test work on Android as well. Probably
// some extra abstractions should be added to policy_test_utils.h.
IN_PROC_BROWSER_TEST_P(TLS13EarlyDataPolicyEnabledByDefaultTest,
                       DisableWithNewOTPProfile) {
  PolicyMap policies;
  SetPolicy(&policies, key::kTLS13EarlyDataEnabled, base::Value(false));
  UpdateProviderPolicy(policies);
  EXPECT_FALSE(GetLocalStateBooleanPref(prefs::kTLS13EarlyDataEnabled));
  content::FlushNetworkServiceInstanceForTesting();

  BrowserWindowInterface* incognito_browser = CreateBrowserWindowForTesting(
      BrowserWindowCreateParams(browser()->GetProfile()->GetPrimaryOTRProfile(
                                    /*create_if_needed=*/true),
                                /*from_user_gesture=*/true));

  auto* render_frame_host = ui_test_utils::NavigateToURLWithDisposition(
      incognito_browser, GetTestPageURL(),
      ui::mojom::WindowOpenDisposition::kOffTheRecord,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  ASSERT_TRUE(render_frame_host);

  EXPECT_EQ(FetchResourceForEarlyDataCheck(
                incognito_browser->tab_strip_model()->GetActiveWebContents()),
            kEarlyDataNotAcceptedTitle);
}

// Creating arbitrary user profiles via `ProfileManager` is not supported on
// ChromeOS, so this test cannot work there.
#if !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_P(TLS13EarlyDataPolicyEnabledByDefaultTest,
                       DisableWithNewRegularProfile) {
  PolicyMap policies;
  SetPolicy(&policies, key::kTLS13EarlyDataEnabled, base::Value(false));
  UpdateProviderPolicy(policies);
  EXPECT_FALSE(GetLocalStateBooleanPref(prefs::kTLS13EarlyDataEnabled));
  content::FlushNetworkServiceInstanceForTesting();

  ProfileManager* profile_manager = g_browser_process->profile_manager();
  base::FilePath profile_path =
      profile_manager->user_data_dir().AppendASCII("New Profile");

  base::test::TestFuture<Profile*> profile_future;
  profile_manager->CreateProfileAsync(profile_path,
                                      profile_future.GetCallback());
  Profile* new_profile = profile_future.Get();

  BrowserWindowInterface* new_browser = CreateBrowser(new_profile);

  auto* render_frame_host = ui_test_utils::NavigateToURLWithDisposition(
      new_browser, GetTestPageURL(),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  ASSERT_TRUE(render_frame_host);

  EXPECT_EQ(FetchResourceForEarlyDataCheck(
                new_browser->tab_strip_model()->GetActiveWebContents()),
            kEarlyDataNotAcceptedTitle);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

#endif  // !BUILDFLAG(IS_ANDROID)

#if !BUILDFLAG(IS_CHROMEOS)
class DiskCacheSizePolicyTest
    : public PolicyTest,
      public ::testing::WithParamInterface<std::optional<int>> {
 public:
  DiskCacheSizePolicyTest() = default;
  ~DiskCacheSizePolicyTest() override = default;

  std::optional<int> disk_cache_size() const { return GetParam(); }

  void SetUpInProcessBrowserTestFixture() override {
    PolicyTest::SetUpInProcessBrowserTestFixture();
    if (disk_cache_size().has_value()) {
      PolicyMap policies;
      SetPolicy(&policies, key::kDiskCacheSize,
                base::Value(disk_cache_size().value()));
      UpdateProviderPolicy(policies);
    }
  }
};

IN_PROC_BROWSER_TEST_P(DiskCacheSizePolicyTest, PolicyWorks) {
  PrefService* local_state = g_browser_process->local_state();
  if (disk_cache_size().has_value()) {
    EXPECT_TRUE(local_state->IsManagedPreference(prefs::kDiskCacheSize));
    EXPECT_EQ(disk_cache_size().value(),
              local_state->GetInteger(prefs::kDiskCacheSize));
  } else {
    EXPECT_FALSE(local_state->IsManagedPreference(prefs::kDiskCacheSize));
  }

  network::mojom::NetworkContextParams context_params;
  cert_verifier::mojom::CertVerifierCreationParams cert_params;
  ProfileNetworkContextServiceFactory::GetForContext(
      chrome_test_utils::GetProfile(this))
      ->ConfigureNetworkContextParams(/*in_memory=*/false, base::FilePath(),
                                      &context_params, &cert_params);

  int expected = disk_cache_size().value_or(0);
  EXPECT_EQ(expected, context_params.http_cache_max_size);

  std::optional<base::ByteSize> expected_shared_dict;
  if (expected > 0) {
    expected_shared_dict =
        base::ByteSize(base::checked_cast<uint64_t>(expected));
  }
  EXPECT_EQ(expected_shared_dict,
            context_params.shared_dictionary_cache_max_size);

  EXPECT_EQ(expected, content::GetContentClientForTesting()
                          ->browser()
                          ->GetGeneratedCodeCacheSettings(
                              chrome_test_utils::GetProfile(this))
                          .size_in_bytes());
}

INSTANTIATE_TEST_SUITE_P(All,
                         DiskCacheSizePolicyTest,
                         ::testing::Values(std::nullopt, 0, 100 * 1024 * 1024));

class DiskCacheSizeCommandLinePolicyTest
    : public PolicyTest,
      public ::testing::WithParamInterface<bool> {
 public:
  DiskCacheSizeCommandLinePolicyTest() = default;
  ~DiskCacheSizeCommandLinePolicyTest() override = default;

  bool is_policy_set() const { return GetParam(); }

  void SetUpInProcessBrowserTestFixture() override {
    PolicyTest::SetUpInProcessBrowserTestFixture();
    if (is_policy_set()) {
      PolicyMap policies;
      SetPolicy(&policies, key::kDiskCacheSize, base::Value(100 * 1024 * 1024));
      UpdateProviderPolicy(policies);
    }
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitchASCII(switches::kDiskCacheSize, "12345");
    PolicyTest::SetUpCommandLine(command_line);
  }
};

IN_PROC_BROWSER_TEST_P(DiskCacheSizeCommandLinePolicyTest, PolicyWorks) {
  PrefService* local_state = g_browser_process->local_state();
  if (is_policy_set()) {
    EXPECT_TRUE(local_state->IsManagedPreference(prefs::kDiskCacheSize));
    EXPECT_EQ(100 * 1024 * 1024,
              local_state->GetInteger(prefs::kDiskCacheSize));
  } else {
    EXPECT_FALSE(local_state->IsManagedPreference(prefs::kDiskCacheSize));
  }

  network::mojom::NetworkContextParams context_params;
  cert_verifier::mojom::CertVerifierCreationParams cert_params;
  ProfileNetworkContextServiceFactory::GetForContext(
      chrome_test_utils::GetProfile(this))
      ->ConfigureNetworkContextParams(/*in_memory=*/false, base::FilePath(),
                                      &context_params, &cert_params);

  int expected = is_policy_set() ? 100 * 1024 * 1024 : 12345;
  EXPECT_EQ(expected, context_params.http_cache_max_size);

  std::optional<base::ByteSize> expected_shared_dict;
  if (expected > 0) {
    expected_shared_dict =
        base::ByteSize(base::checked_cast<uint64_t>(expected));
  }
  EXPECT_EQ(expected_shared_dict,
            context_params.shared_dictionary_cache_max_size);

  EXPECT_EQ(expected, content::GetContentClientForTesting()
                          ->browser()
                          ->GetGeneratedCodeCacheSettings(
                              chrome_test_utils::GetProfile(this))
                          .size_in_bytes());
}

INSTANTIATE_TEST_SUITE_P(All,
                         DiskCacheSizeCommandLinePolicyTest,
                         ::testing::Bool());
#endif  // !BUILDFLAG(IS_CHROMEOS)

namespace {

class DNSInterceptionChecksEnabledPolicyTest : public PolicyTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    PolicyTest::SetUpCommandLine(command_line);
    // Stops `IntranetRedirectDetector` from sending probes, whose results would
    // overwrite `prefs::kLastKnownIntranetRedirectOrigin`. The detector checks
    // this switch after its policy check.
    command_line->AppendSwitch(::switches::kDisableBackgroundNetworking);
  }

 protected:
  void SetDetectorPolicies(bool dns_interception_checks_enabled) {
    PolicyMap policies;
    SetPolicy(&policies, key::kIntranetRedirectBehavior,
              base::Value(std::to_underlying(
                  omnibox::IntranetRedirectorBehavior::
                      ENABLE_INTERCEPTION_CHECKS_AND_INFOBARS)));
    SetPolicy(&policies, key::kDNSInterceptionChecksEnabled,
              base::Value(dns_interception_checks_enabled));
    UpdateProviderPolicy(policies);
  }
};

IN_PROC_BROWSER_TEST_F(DNSInterceptionChecksEnabledPolicyTest,
                       DisablingClearsLastKnownRedirectOrigin) {
  static constexpr char kRedirectOrigin[] = "http://redirect.example/";
  PrefService* local_state = g_browser_process->local_state();

  SetDetectorPolicies(/*dns_interception_checks_enabled=*/true);
  local_state->SetString(prefs::kLastKnownIntranetRedirectOrigin,
                         kRedirectOrigin);

  // Verify the browser-wide detector was already created at startup before
  // seeding; lazy construction here would read `kRedirectOrigin` instead.
  EXPECT_TRUE(IntranetRedirectDetector::RedirectOrigin().is_empty());

  // The browser-wide detector read the pref at startup, so use a new one that
  // picks up the seeded origin.
  IntranetRedirectDetector detector;
  // `OnDnsConfigChanged()` is private on `IntranetRedirectDetector`, so invoke
  // it via the public Mojo client interface.
  network::mojom::DnsConfigChangeManagerClient* dns_client = &detector;

  dns_client->OnDnsConfigChanged();
  EXPECT_EQ(local_state->GetString(prefs::kLastKnownIntranetRedirectOrigin),
            kRedirectOrigin);

  SetDetectorPolicies(/*dns_interception_checks_enabled=*/false);
  dns_client->OnDnsConfigChanged();
  EXPECT_TRUE(
      local_state->GetString(prefs::kLastKnownIntranetRedirectOrigin).empty());
}

class WPADQuickCheckEnabledPolicyTest
    : public PolicyTest,
      public ::testing::WithParamInterface<bool> {
 public:
  bool quick_check_enabled() const { return GetParam(); }

  void SetUpInProcessBrowserTestFixture() override {
    PolicyTest::SetUpInProcessBrowserTestFixture();
    PolicyMap policies;
    SetPolicy(&policies, key::kWPADQuickCheckEnabled,
              base::Value(quick_check_enabled()));
    UpdateProviderPolicy(policies);
  }
};

IN_PROC_BROWSER_TEST_P(WPADQuickCheckEnabledPolicyTest,
                       SetsPacQuickCheckEnabled) {
  PrefService* local_state = g_browser_process->local_state();
  EXPECT_TRUE(local_state->IsManagedPreference(prefs::kQuickCheckEnabled));
  EXPECT_EQ(quick_check_enabled(),
            local_state->GetBoolean(prefs::kQuickCheckEnabled));

  network::mojom::NetworkContextParamsPtr system_context_params =
      g_browser_process->system_network_context_manager()
          ->CreateDefaultNetworkContextParams();
  EXPECT_EQ(quick_check_enabled(),
            system_context_params->pac_quick_check_enabled);

  network::mojom::NetworkContextParams profile_context_params;
  cert_verifier::mojom::CertVerifierCreationParams cert_params;
  ProfileNetworkContextServiceFactory::GetForContext(
      chrome_test_utils::GetProfile(this))
      ->ConfigureNetworkContextParams(/*in_memory=*/false, base::FilePath(),
                                      &profile_context_params, &cert_params);
  EXPECT_EQ(quick_check_enabled(),
            profile_context_params.pac_quick_check_enabled);
}

INSTANTIATE_TEST_SUITE_P(All,
                         WPADQuickCheckEnabledPolicyTest,
                         ::testing::Bool());

}  // namespace

class BasicAuthOverHttpPolicyTest : public PolicyTest {
 protected:
  void SetUpOnMainThread() override {
    PolicyTest::SetUpOnMainThread();
    const base::FilePath data_dir(FILE_PATH_LITERAL("chrome/test/data"));
    http_server_.AddDefaultHandlers(data_dir);
    https_server_.AddDefaultHandlers(data_dir);
    ASSERT_TRUE(http_server_.Start());
    ASSERT_TRUE(https_server_.Start());
  }

  void SetBasicAuthOverHttpEnabled(bool enabled) {
    PolicyMap policies;
    SetPolicy(&policies, key::kBasicAuthOverHttpEnabled, base::Value(enabled));
    UpdateProviderPolicy(policies);
    content::FlushNetworkServiceInstanceForTesting();
  }

  // Loads a page that sends a Basic auth XHR with valid credentials, and
  // returns the page title, which holds the XHR status.
  std::u16string FetchWithBasicAuth(const net::EmbeddedTestServer& server) {
    EXPECT_TRUE(NavigateToUrl(
        server.GetURL("/login/xhr_with_credentials.html#secret"), this));
    return chrome_test_utils::GetActiveWebContents(this)->GetTitle();
  }

  net::EmbeddedTestServer http_server_;
  net::EmbeddedTestServer https_server_{net::EmbeddedTestServer::TYPE_HTTPS};
};

IN_PROC_BROWSER_TEST_F(BasicAuthOverHttpPolicyTest, BlocksBasicAuthOnHttp) {
  EXPECT_TRUE(GetLocalStateBooleanPref(prefs::kBasicAuthOverHttpEnabled));

  SetBasicAuthOverHttpEnabled(false);
  EXPECT_FALSE(GetLocalStateBooleanPref(prefs::kBasicAuthOverHttpEnabled));
  EXPECT_EQ(u"status=401", FetchWithBasicAuth(http_server_));
  EXPECT_EQ(u"status=200", FetchWithBasicAuth(https_server_));

  SetBasicAuthOverHttpEnabled(true);
  EXPECT_EQ(u"status=200", FetchWithBasicAuth(http_server_));
}

}  // namespace policy
