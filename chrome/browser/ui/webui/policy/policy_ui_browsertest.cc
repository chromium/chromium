// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stddef.h>

#include <memory>
#include <string_view>
#include <utility>
#include <vector>

#include "base/cfi_buildflags.h"
#include "base/command_line.h"
#include "base/containers/flat_map.h"
#include "base/feature_list.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/simple_test_clock.h"
#include "base/test/with_feature_override.h"
#include "base/threading/thread_restrictions.h"
#include "base/time/clock.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/enterprise/browser_management/management_service_factory.h"
#include "chrome/browser/enterprise/reporting/cloud_profile_reporting_service.h"
#include "chrome/browser/enterprise/reporting/cloud_profile_reporting_service_factory.h"
#include "chrome/browser/policy/profile_policy_connector_builder.h"
#include "chrome/browser/policy/schema_registry_service.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/url_constants.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/platform_browser_test.h"
#include "components/enterprise/browser/enterprise_switches.h"
#include "components/enterprise/browser/reporting/common_pref_names.h"
#include "components/policy/core/browser/browser_policy_connector.h"
#include "components/policy/core/browser/webui/policy_status_provider.h"
#include "components/policy/core/common/cloud/cloud_policy_core.h"
#include "components/policy/core/common/cloud/cloud_policy_manager.h"
#include "components/policy/core/common/cloud/cloud_policy_refresh_scheduler.h"
#include "components/policy/core/common/cloud/cloud_policy_store.h"
#include "components/policy/core/common/cloud/enterprise_metrics.h"
#include "components/policy/core/common/cloud/mock_cloud_policy_client.h"
#include "components/policy/core/common/enterprise_management_status_util.h"
#include "components/policy/core/common/external_data_fetcher.h"
#include "components/policy/core/common/features.h"
#include "components/policy/core/common/management/scoped_management_service_override_for_testing.h"
#include "components/policy/core/common/mock_configuration_policy_provider.h"
#include "components/policy/core/common/policy_logger.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_namespace.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/core/common/schema.h"
#include "components/policy/policy_constants.h"
#include "components/policy/proto/device_management_backend.pb.h"
#include "components/strings/grit/components_strings.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/scoped_accessibility_mode_override.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/accessibility/ax_mode.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
#include "chrome/browser/google/google_update_policy_fetcher.h"
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/login/test/device_state_mixin.h"
#include "chrome/browser/ash/login/test/logged_in_user_mixin.h"
#include "chrome/browser/ash/profiles/profile_helper.h"
#include "chrome/test/base/mixin_based_in_process_browser_test.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/device_api/managed_configuration_api.h"
#include "chrome/browser/download/download_prefs.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/web_applications/isolated_web_apps/isolated_web_app_url_info.h"
#include "chrome/browser/web_applications/isolated_web_apps/test/isolated_web_app_builder.h"
#include "chrome/browser/web_applications/test/os_integration_test_override_impl.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/account_id/account_id.h"
#include "extensions/browser/extension_registrar.h"
#include "extensions/browser/install_verifier.h"
#include "extensions/common/extension_builder.h"
#include "extensions/common/features/simple_feature.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "ui/gfx/geometry/rect.h"
#include "url/origin.h"
#endif  // !BUILDFLAG(IS_ANDROID)

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/enterprise/reporting/browser_launch/scoped_initial_command_line.h"
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS)

using testing::_;
using testing::Return;

namespace {

// Allows waiting until the policy schema for a |PolicyNamespace| has been made
// available by a |Profile|'s |SchemaRegistry|.
class PolicySchemaAvailableWaiter : public policy::SchemaRegistry::Observer {
 public:
  PolicySchemaAvailableWaiter(Profile* profile,
                              const policy::PolicyNamespace& policy_namespace)
      : registry_(profile->GetPolicySchemaRegistryService()->registry()),
        policy_namespace_(policy_namespace) {}

  PolicySchemaAvailableWaiter(const PolicySchemaAvailableWaiter&) = delete;
  PolicySchemaAvailableWaiter& operator=(const PolicySchemaAvailableWaiter&) =
      delete;

  ~PolicySchemaAvailableWaiter() override { registry_->RemoveObserver(this); }

  // Starts waiting for a policy schema to be available for the
  // |policy_namespace_| that has been passed to the constructor. Returns
  // immediately if the policy schema is already available.
  void Wait() {
    if (RegistryHasSchemaForNamespace()) {
      return;
    }
    registry_->AddObserver(this);
    run_loop_.Run();
  }

 private:
  bool RegistryHasSchemaForNamespace() {
    const policy::ComponentMap* map =
        registry_->schema_map()->GetComponents(policy_namespace_.domain);
    if (!map) {
      return false;
    }
    return map->find(policy_namespace_.component_id) != map->end();
  }

  // policy::SchemaRegistry::Observer:
  void OnSchemaRegistryUpdated(bool has_new_schemas) override {
    if (RegistryHasSchemaForNamespace()) {
      run_loop_.Quit();
    }
  }

  const raw_ptr<policy::SchemaRegistry> registry_;
  const policy::PolicyNamespace policy_namespace_;
  base::RunLoop run_loop_;
};

std::vector<std::string> PopulateExpectedPolicy(
    const std::string& name,
    const std::string& value,
    const std::string& source,
    const policy::PolicyMap::Entry* policy_map_entry,
    bool unknown,
    const std::string& identifier = "chrome") {
  std::vector<std::string> expected_policy;

  // Populate expected policy name.
  expected_policy.push_back(name);

  // Populate expected policy value.
  expected_policy.push_back(value);

  // Populate expected source name.
  expected_policy.push_back(source);

  // Populate expected scope.
  if (policy_map_entry) {
    expected_policy.push_back(l10n_util::GetStringUTF8(
        policy_map_entry->scope == policy::POLICY_SCOPE_MACHINE
            ? IDS_POLICY_SCOPE_DEVICE
            : IDS_POLICY_SCOPE_USER));
  } else {
    expected_policy.emplace_back();
  }

  // Populate expected level.
  if (policy_map_entry) {
    expected_policy.push_back(l10n_util::GetStringUTF8(
        policy_map_entry->level == policy::POLICY_LEVEL_RECOMMENDED
            ? IDS_POLICY_LEVEL_RECOMMENDED
            : IDS_POLICY_LEVEL_MANDATORY));
  } else {
    expected_policy.emplace_back();
  }

  // Populate expected status.
  if (unknown) {
    expected_policy.push_back(l10n_util::GetStringUTF8(IDS_POLICY_LABEL_ERROR));
  } else if (!policy_map_entry) {
    expected_policy.push_back(l10n_util::GetStringUTF8(IDS_POLICY_UNSET));
  } else {
    expected_policy.push_back(l10n_util::GetStringUTF8(IDS_POLICY_OK));
  }

  // Populate expected identifier.
  expected_policy.push_back(identifier);

  return expected_policy;
}
}  // namespace

class PolicyUITestBase : public PlatformBrowserTest {
 public:
  PolicyUITestBase() = default;

  PolicyUITestBase(const PolicyUITestBase&) = delete;
  PolicyUITestBase& operator=(const PolicyUITestBase&) = delete;

  ~PolicyUITestBase() override = default;

 protected:
  // PlatformBrowserTest implementation.
  void SetUpInProcessBrowserTestFixture() override {
#if !BUILDFLAG(IS_CHROMEOS)
    base::CommandLine::ForCurrentProcess()->AppendSwitch(
        switches::kEnableChromeBrowserCloudManagement);
#endif
    provider_.SetDefaultReturns(/*is_initialization_complete_return=*/true,
                                /*is_first_policy_load_complete_return=*/true);
    policy::BrowserPolicyConnector::SetPolicyProviderForTesting(&provider_);
    policy::PushProfilePolicyConnectorProviderForTesting(&provider_);
  }

  // Uses the |MockConfiguratonPolicyProvider| installed for testing to publish
  // |policy| for |policy_namespace|.
  void UpdateProviderPolicyForNamespace(
      const policy::PolicyNamespace& policy_namespace,
      const policy::PolicyMap& policy) {
    policy::PolicyBundle bundle;
    bundle.Get(policy_namespace) = policy.Clone();
    provider_.UpdatePolicy(std::move(bundle));
  }

  void VerifyPolicies(std::vector<std::vector<std::string>> expected_policies);

  void VerifyReportButton(bool visible);

  content::WebContents* web_contents() {
    return chrome_test_utils::GetActiveWebContents(this);
  }

  testing::NiceMock<policy::MockConfigurationPolicyProvider> provider_;
};

void PolicyUITestBase::VerifyPolicies(
    std::vector<std::vector<std::string>> expected_policies) {
  ASSERT_TRUE(
      content::NavigateToURL(web_contents(), GURL(chrome::kChromeUIPolicyURL)));

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
  // Google Update policies are fetched asynchronously and always displayed
  // eventually.
  for (const auto& key_value : GetGoogleUpdatePolicySchemas()) {
    expected_policies.push_back(
        PopulateExpectedPolicy(key_value.first, std::string(), std::string(),
                               nullptr, false, "updater"));
  }
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)

  // Retrieve the text contents of the policy table cells for all policies.
  // Policy rendering is async under Mojo. Poll to avoid race conditions with
  // DOM rendering. The test fails with a timeout if the condition is never met.
  const std::string javascript =
      "new Promise(resolve => {"
      "  const check = () => {"
      "    var entries = getAllPolicyTables();"
      "    var policies = [];"
      "    for (var i = 0; i < entries.length; ++i) {"
      "      var items = getAllPolicyRows(entries[i]);"
      "      for (var j = 0; j < items.length; ++j) {"
      "        var children = getAllPolicyRowDivs(items[j]);"
      "        var values = [];"
      "        for(var k = 0; k < children.length - 1; ++k) {"
      "          values.push(children[k].textContent.trim());"
      "        }"
      "        values.push(entries[i].dataModel.id || '');"
      "        policies.push(values);"
      "      }"
      "    }"
      "    if (policies.length === " +
      base::NumberToString(expected_policies.size()) +
      ") {"
      "      resolve(JSON.stringify(policies));"
      "    } else {"
      "      setTimeout(check, 50);"
      "    }"
      "  };"
      "  check();"
      "});";
  std::string json =
      content::EvalJs(web_contents(), javascript).ExtractString();
  std::optional<base::Value> value_ptr =
      base::JSONReader::Read(json, base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  ASSERT_TRUE(value_ptr);
  ASSERT_TRUE(value_ptr->is_list());
  const base::ListValue& actual_policies = value_ptr->GetList();

  // Verify that the cells contain the expected strings for all policies.
  ASSERT_EQ(expected_policies.size(), actual_policies.size());
  for (size_t i = 0; i < expected_policies.size(); ++i) {
    const std::vector<std::string> expected_policy = expected_policies[i];
    ASSERT_TRUE(actual_policies[i].is_list());
    const base::ListValue& actual_policy = actual_policies[i].GetList();
    ASSERT_EQ(expected_policy.size(), actual_policy.size());
    for (size_t j = 0; j < expected_policy.size(); ++j) {
      const std::string* value = actual_policy[j].GetIfString();
      ASSERT_TRUE(value);
      if (expected_policy[j] != *value) {
        EXPECT_EQ(expected_policy[j], *value);
      }
    }
  }
}

void PolicyUITestBase::VerifyReportButton(bool visible) {
  bool expect_visible = visible;
#if BUILDFLAG(IS_CHROMEOS)
  // The report button is never visible on ChromeOS. We force `expect_visible`
  // to false here to prevent the JS promise from polling indefinitely and
  // timing out.
  expect_visible = false;
#endif  // BUILDFLAG(IS_CHROMEOS)

  // Poll until the report button's visibility matches our expectation.
  // This cleanly handles asynchronous WebUI updates (on Windows and macOS)
  // while resolving immediately on other platforms.
  const std::string kJavaScript = base::StringPrintf(
      "new Promise(resolve => {"
      "  const check = () => {"
      "    var display = getReportButtonVisibility();"
      "    if ((display === 'none') === %s) {"
      "      resolve(display);"
      "    } else {"
      "      setTimeout(check, 50);"
      "    }"
      "  };"
      "  check();"
      "});",
      expect_visible ? "false" : "true");

  std::string ret =
      content::EvalJs(web_contents(), kJavaScript).ExtractString();

#if !BUILDFLAG(IS_CHROMEOS)
  EXPECT_EQ(visible, ret != "none");
#else
  EXPECT_FALSE(ret != "none");
#endif
}

class PolicyUITest : public base::test::WithFeatureOverride,
                     public PolicyUITestBase {
 public:
  PolicyUITest()
      : base::test::WithFeatureOverride(
            policy::features::kPolicyPageMojoMigration) {}
};

INSTANTIATE_FEATURE_OVERRIDE_TEST_SUITE(PolicyUITest);

#if BUILDFLAG(IS_CHROMEOS)
class PolicyUIStatusTest : public MixinBasedInProcessBrowserTest {
 public:
  void SetUpOnMainThread() override {
    MixinBasedInProcessBrowserTest::SetUpOnMainThread();
    logged_in_user_mixin_.LogInUser();
    // By default DeviceStateMixin sets public key version to 17 whereas policy
    // test server inside LoggedInUserMixin has only one version. By setting
    // public_key_version to 1, we make device policy requests succeed and thus
    // device policy timestamp set.
    device_state_.RequestDevicePolicyUpdate()
        ->policy_data()
        ->set_public_key_version(1);
  }

  bool ReadStatusFor(const std::string& policy_legend,
                     base::flat_map<std::string, std::string>* policy_status);
  bool ReloadPolicies();
  bool ReloadPolicies(content::WebContents* contents);

 protected:
  ash::DeviceStateMixin device_state_{
      &mixin_host_,
      ash::DeviceStateMixin::State::OOBE_COMPLETED_CLOUD_ENROLLED};
  ash::LoggedInUserMixin logged_in_user_mixin_{
      &mixin_host_, /*test_base=*/this, embedded_test_server(),
      ash::LoggedInUserMixin::LogInType::kManaged};
};

bool PolicyUIStatusTest::ReadStatusFor(
    const std::string& policy_legend,
    base::flat_map<std::string, std::string>* policy_status) {
  // Retrieve the text contents of the status table with specified heading.
  const std::string javascript = R"JS(
    (function() {
      function readStatus() {
        // Wait for the status box to appear in case page just loaded.
        const app = document.querySelector('policy-app');
        const statusSection = app && app.shadowRoot ?
            app.shadowRoot.querySelector('#status-section') : null;
        if (!statusSection || statusSection.hidden) {
          return new Promise(resolve => {
            window.requestIdleCallback(resolve);
          }).then(readStatus);
        }

        const policies = getPolicyFieldsets();
        const statuses = {};
        for (let i = 0; i < policies.length; ++i) {
          const statusHeading = policies[i]
            .querySelector('.status-box-heading').textContent;
          const entries = {};
          const rows = policies[i]
            .querySelectorAll('.status-entry div:nth-child(2)');
          for (let j = 0; j < rows.length; ++j) {
            entries[rows[j].className.split(' ')[0]] = rows[j].textContent
              .trim();
          }
          statuses[statusHeading.trim()] = entries;
        }
        return JSON.stringify(statuses);
      };
      return new Promise(resolve => {
        window.requestIdleCallback(resolve);
      }).then(readStatus);
    })();
  )JS";
  content::WebContents* contents =
      chrome_test_utils::GetActiveWebContents(this);
  std::string json = content::EvalJs(contents, javascript).ExtractString();
  std::optional<base::Value> statuses =
      base::JSONReader::Read(json, base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  if (!statuses.has_value() || !statuses->is_dict()) {
    return false;
  }
  const base::DictValue& status_dict = statuses->GetDict();
  const base::DictValue* actual_entries = status_dict.FindDict(policy_legend);
  if (!actual_entries) {
    return false;
  }
  for (const auto entry : *actual_entries) {
    policy_status->insert_or_assign(entry.first, entry.second.GetString());
  }
  return true;
}

bool PolicyUIStatusTest::ReloadPolicies() {
  content::WebContents* contents =
      chrome_test_utils::GetActiveWebContents(this);
  return ReloadPolicies(contents);
}

bool PolicyUIStatusTest::ReloadPolicies(content::WebContents* contents) {
  return content::ExecJs(contents, "reloadPolicies()");
}

#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_F(PolicyUIStatusTest, CheckPolicyUiInGuestProfile) {
  // Verifies that the page opens in guest session.
  const BrowserWindowInterface* policy_browser = OpenURLOffTheRecord(
      browser()->GetProfile(), GURL(chrome::kChromeUIPolicyURL));
  ASSERT_TRUE(policy_browser);
  content::WebContents* contents =
      policy_browser->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(ReloadPolicies(contents));
}
#endif  // !BUILDFLAG(IS_ANDROID)

IN_PROC_BROWSER_TEST_F(PolicyUIStatusTest,
                       ShowsZeroSecondsSinceRefreshAfterReloadingPolicies) {
  // Verifies that the time since refresh of a policy set is set to 0 seconds
  // after "Reload policies" button is pressed and policies are reloaded.

  // Mock time in policy server and classes used by refresh logic.
  base::Time now = base::Time::Now();
  logged_in_user_mixin_.GetEmbeddedPolicyTestServerMixin()
      ->UpdatePolicyTimestamp(now);
  base::SimpleTestClock status_provider_clock_mock;
  status_provider_clock_mock.SetNow(now);
  auto status_provider_clock_mock_closure =
      policy::PolicyStatusProvider::OverrideClockForTesting(
          &status_provider_clock_mock);
  base::SimpleTestClock policy_refresher_clock_mock;
  policy_refresher_clock_mock.SetNow(now);
  auto policy_refresher_clock_mock_closure =
      policy::CloudPolicyRefreshScheduler::OverrideClockForTesting(
          &policy_refresher_clock_mock);

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(),
                                           GURL(chrome::kChromeUIPolicyURL)));
  ASSERT_TRUE(ReloadPolicies());

  base::flat_map<std::string, std::string> status;
  ASSERT_TRUE(ReadStatusFor("User policies", &status));
  EXPECT_EQ(status["time-since-last-refresh"], "0 secs ago");
  EXPECT_EQ(status["time-since-last-fetch-attempt"], "0 secs ago");
  ASSERT_TRUE(ReadStatusFor("Device policies", &status));
  EXPECT_EQ(status["time-since-last-refresh"], "0 secs ago");
  EXPECT_EQ(status["time-since-last-fetch-attempt"], "0 secs ago");
}

IN_PROC_BROWSER_TEST_F(PolicyUIStatusTest, ShowsCorrectTimesSinceRefresh) {
  // Verifies that the time since refresh of a policy set is correctly computed.

  // Mock time in policy server and classes used by refresh logic.
  base::Time now = base::Time::Now();
  logged_in_user_mixin_.GetEmbeddedPolicyTestServerMixin()
      ->UpdatePolicyTimestamp(now);
  base::SimpleTestClock status_provider_clock_mock;
  status_provider_clock_mock.SetNow(now);
  auto status_provider_clock_mock_closure =
      policy::PolicyStatusProvider::OverrideClockForTesting(
          &status_provider_clock_mock);
  base::SimpleTestClock policy_refresher_clock_mock;
  policy_refresher_clock_mock.SetNow(now);
  auto policy_refresher_clock_mock_closure =
      policy::CloudPolicyRefreshScheduler::OverrideClockForTesting(
          &policy_refresher_clock_mock);

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(),
                                           GURL(chrome::kChromeUIPolicyURL)));
  ASSERT_TRUE(ReloadPolicies());
  status_provider_clock_mock.Advance(base::Hours(1));
  policy_refresher_clock_mock.Advance(base::Hours(1));
  // Refresh the page without reloading policies.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(),
                                           GURL(chrome::kChromeUIPolicyURL)));

  base::flat_map<std::string, std::string> status;
  ASSERT_TRUE(ReadStatusFor("User policies", &status));
  EXPECT_EQ(status["time-since-last-refresh"], "1 hour ago");
  EXPECT_EQ(status["time-since-last-fetch-attempt"], "1 hour ago");
  ASSERT_TRUE(ReadStatusFor("Device policies", &status));
  EXPECT_EQ(status["time-since-last-refresh"], "1 hour ago");
  EXPECT_EQ(status["time-since-last-fetch-attempt"], "1 hour ago");
}

IN_PROC_BROWSER_TEST_F(PolicyUIStatusTest,
                       ShowsCorrectRefreshTimesAfterFailedReload) {
  // Verifies that the time since refresh of a policy set is correctly updated
  // after a failed attempt to update policies.

  // Mock time in policy server and classes used by refresh logic.
  base::Time now = base::Time::Now();
  logged_in_user_mixin_.GetEmbeddedPolicyTestServerMixin()
      ->UpdatePolicyTimestamp(now);
  base::SimpleTestClock status_provider_clock_mock;
  status_provider_clock_mock.SetNow(now);
  auto status_provider_clock_mock_closure =
      policy::PolicyStatusProvider::OverrideClockForTesting(
          &status_provider_clock_mock);
  base::SimpleTestClock policy_refresher_clock_mock;
  policy_refresher_clock_mock.SetNow(now);
  auto policy_refresher_clock_mock_closure =
      policy::CloudPolicyRefreshScheduler::OverrideClockForTesting(
          &policy_refresher_clock_mock);

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(),
                                           GURL(chrome::kChromeUIPolicyURL)));
  ASSERT_TRUE(ReloadPolicies());
  logged_in_user_mixin_.GetEmbeddedPolicyTestServerMixin()->SetPolicyFetchError(
      500);
  status_provider_clock_mock.Advance(base::Hours(1));
  policy_refresher_clock_mock.Advance(base::Hours(1));
  ASSERT_TRUE(ReloadPolicies());

  base::flat_map<std::string, std::string> status;
  ASSERT_TRUE(ReadStatusFor("User policies", &status));
  EXPECT_EQ(status["time-since-last-refresh"], "1 hour ago");
  EXPECT_EQ(status["time-since-last-fetch-attempt"], "0 secs ago");
  ASSERT_TRUE(ReadStatusFor("Device policies", &status));
  EXPECT_EQ(status["time-since-last-refresh"], "1 hour ago");
  EXPECT_EQ(status["time-since-last-fetch-attempt"], "0 secs ago");
}
#endif  // BUILDFLAG(IS_CHROMEOS)

IN_PROC_BROWSER_TEST_P(PolicyUITest, LogsPageRedirectsOnChromeOS) {
  // Verifies that navigating to chrome://policy/logs redirects to
  // chrome://policy on ChromeOS, but stays on the logs page on other platforms.
  content::WebContents* contents = web_contents();
  GURL logs_url = GURL(chrome::kChromeUIPolicyURL).Resolve("logs");
  GURL policy_url = GURL(chrome::kChromeUIPolicyURL);

  // We use LoadURL and WaitForLoadStop to avoid NavigateToURL's strict URL
  // check.
  contents->GetController().LoadURL(logs_url, content::Referrer(),
                                    ui::PAGE_TRANSITION_TYPED, std::string());
  EXPECT_TRUE(content::WaitForLoadStop(contents));

#if BUILDFLAG(IS_CHROMEOS)
  if (policy::PolicyLogger::GetInstance()->IsPolicyLoggingEnabled()) {
    EXPECT_EQ(contents->GetLastCommittedURL(), logs_url);
  } else {
    EXPECT_EQ(contents->GetLastCommittedURL(), policy_url);
  }
#else
  EXPECT_EQ(contents->GetLastCommittedURL(), logs_url);
#endif
}

IN_PROC_BROWSER_TEST_P(PolicyUITest, SendPolicyNames) {
  // Verifies that the names of known policies are sent to the UI and processed
  // there correctly by checking that the policy table contains all policies in
  // the correct order.

  // Expect that the policy table contains all known policies in alphabetical
  // order and none of the policies have a set value.
  std::vector<std::vector<std::string>> expected_policies;
  policy::Schema chrome_schema =
      policy::Schema::Wrap(policy::GetChromeSchemaData());
  ASSERT_TRUE(chrome_schema.valid());
  for (policy::Schema::Iterator it = chrome_schema.GetPropertiesIterator();
       !it.IsAtEnd(); it.Advance()) {
    expected_policies.push_back(PopulateExpectedPolicy(
        it.key(), std::string(), std::string(), nullptr, false));
  }

#if !BUILDFLAG(IS_CHROMEOS)
  // Add policies found in the Policy Precedence table.
  for (auto* policy : policy::metapolicy::kPrecedence) {
    expected_policies.push_back(PopulateExpectedPolicy(
        policy, std::string(), std::string(), nullptr, false, "precedence"));
  }
#endif  // !BUILDFLAG(IS_CHROMEOS)

  // Retrieve the contents of the policy table from the UI and verify that it
  // matches the expectation.
  VerifyPolicies(expected_policies);
}

IN_PROC_BROWSER_TEST_P(PolicyUITest, SendPolicyValues) {
  // Verifies that policy values are sent to the UI and processed there
  // correctly by setting the values of four known and one unknown policy and
  // checking that the policy table contains the policy names, values and
  // metadata in the correct order.
  policy::PolicyMap values;
  std::map<std::string, std::string> expected_values;

  // Set the values of four existing policies.
  base::ListValue blocked_urls;
  blocked_urls.Append("site1.com");
  blocked_urls.Append("site2.com");
  blocked_urls.Append("site3.com");
  values.Set(policy::key::kURLBlocklist, policy::POLICY_LEVEL_MANDATORY,
             policy::POLICY_SCOPE_USER, policy::POLICY_SOURCE_CLOUD,
             base::Value(std::move(blocked_urls)), nullptr);
  expected_values[policy::key::kURLBlocklist] =
      R"(["site1.com","site2.com","site3.com"])";
  values.Set(policy::key::kHomepageLocation, policy::POLICY_LEVEL_MANDATORY,
             policy::POLICY_SCOPE_MACHINE, policy::POLICY_SOURCE_CLOUD,
             base::Value("http://google.com"), nullptr);
  expected_values[policy::key::kHomepageLocation] = "http://google.com";
  values.Set(policy::key::kSafeBrowsingProtectionLevel,
             policy::POLICY_LEVEL_RECOMMENDED, policy::POLICY_SCOPE_USER,
             policy::POLICY_SOURCE_CLOUD, base::Value(1), nullptr);
  expected_values[policy::key::kSafeBrowsingProtectionLevel] = "1";
  values.Set(policy::key::kPasswordLeakDetectionEnabled,
             policy::POLICY_LEVEL_RECOMMENDED, policy::POLICY_SCOPE_MACHINE,
             policy::POLICY_SOURCE_CLOUD, base::Value(true), nullptr);
  expected_values[policy::key::kPasswordLeakDetectionEnabled] = "true";
  // Set the value of a policy that does not exist.
  const std::string kUnknownPolicy = "NoSuchThing";
  values.Set(kUnknownPolicy, policy::POLICY_LEVEL_MANDATORY,
             policy::POLICY_SCOPE_USER, policy::POLICY_SOURCE_PLATFORM,
             base::Value(true), nullptr);
  expected_values[kUnknownPolicy] = "true";
  const std::string kUnknownPolicyWithDots = "no.such.thing";
  values.Set(kUnknownPolicyWithDots, policy::POLICY_LEVEL_MANDATORY,
             policy::POLICY_SCOPE_USER, policy::POLICY_SOURCE_PLATFORM,
             base::Value("blub"), nullptr);
  expected_values[kUnknownPolicyWithDots] = "blub";

  provider_.UpdateChromePolicy(values);

  // Expect that the policy table contains, in order:
  // * All known policies whose value has been set, in alphabetical order.
  // * The unknown policy.
  // * All known policies whose value has not been set, in alphabetical order.
  std::vector<std::vector<std::string>> expected_policies;
  size_t first_unset_position = 0;
  policy::Schema chrome_schema =
      policy::Schema::Wrap(policy::GetChromeSchemaData());
  ASSERT_TRUE(chrome_schema.valid());
  for (policy::Schema::Iterator props = chrome_schema.GetPropertiesIterator();
       !props.IsAtEnd(); props.Advance()) {
    std::map<std::string, std::string>::const_iterator it =
        expected_values.find(props.key());
    const std::string value =
        it == expected_values.end() ? std::string() : it->second;
    const std::string source =
        it == expected_values.end() ? std::string() : "Cloud";
    const policy::PolicyMap::Entry* metadata = values.Get(props.key());
    expected_policies.insert(
        metadata ? expected_policies.begin() + first_unset_position++
                 : expected_policies.end(),
        PopulateExpectedPolicy(props.key(), value, source, metadata, false));
  }
  expected_policies.insert(
      expected_policies.begin() + first_unset_position++,
      PopulateExpectedPolicy(kUnknownPolicy, expected_values[kUnknownPolicy],
                             "Platform", values.Get(kUnknownPolicy), true));
  expected_policies.insert(
      expected_policies.begin() + first_unset_position++,
      PopulateExpectedPolicy(
          kUnknownPolicyWithDots, expected_values[kUnknownPolicyWithDots],
          "Platform", values.Get(kUnknownPolicyWithDots), true));

#if !BUILDFLAG(IS_CHROMEOS)
  // Add policies found in the Policy Precedence table.
  for (auto* policy : policy::metapolicy::kPrecedence) {
    expected_policies.push_back(
        PopulateExpectedPolicy(policy, std::string(), std::string(),
                               values.Get(policy), false, "precedence"));
  }
#endif  // !BUILDFLAG(IS_CHROMEOS)

  // Retrieve the contents of the policy table from the UI and verify that it
  // matches the expectation.
  VerifyPolicies(expected_policies);
}

IN_PROC_BROWSER_TEST_P(PolicyUITest, ExportManagementServiceInformation) {
  policy::ScopedManagementServiceOverrideForTesting platform_management(
      policy::ManagementServiceFactory::GetForPlatform(),
      policy::EnterpriseManagementAuthority::CLOUD |
          policy::EnterpriseManagementAuthority::COMPUTER_LOCAL);
  policy::ScopedManagementServiceOverrideForTesting browser_management(
      policy::ManagementServiceFactory::GetForProfile(
          Profile::FromBrowserContext(web_contents()->GetBrowserContext())),
      policy::EnterpriseManagementAuthority::CLOUD_DOMAIN |
          policy::EnterpriseManagementAuthority::DOMAIN_LOCAL);

  ASSERT_TRUE(
      content::NavigateToURL(web_contents(), GURL(chrome::kChromeUIPolicyURL)));
  std::string json = content::EvalJs(web_contents(), R"(
    (async () => {
      const {BrowserProxy} = await import('./browser_proxy.js');
      const {GetPoliciesReason} = await import('./policy.mojom-webui.js');
      return await BrowserProxy.getPolicies(GetPoliciesReason.kExport);
    })()
  )")
                         .ExtractString();
  std::optional<base::Value> value = base::JSONReader::Read(json, 0);
  ASSERT_TRUE(value);
  ASSERT_TRUE(value->is_dict());
  const base::DictValue* status = value->GetDict().FindDict("status");
  ASSERT_TRUE(status);
  const base::DictValue* management_service =
      status->FindDict(policy::kManagementServiceKey);
  ASSERT_TRUE(management_service);

  const base::ListValue* platform_status =
      management_service->FindList(policy::kPlatformManagementStatusKey);
  ASSERT_TRUE(platform_status);
  EXPECT_THAT(*platform_status,
              testing::ElementsAre("Cloud", "Computer Local"));

  const base::ListValue* browser_status =
      management_service->FindList(policy::kBrowserManagementStatusKey);
  ASSERT_TRUE(browser_status);
  EXPECT_THAT(*browser_status,
              testing::ElementsAre("Cloud Domain", "Domain Local"));
}

IN_PROC_BROWSER_TEST_P(PolicyUITest, ReportButton) {
  ASSERT_TRUE(
      content::NavigateToURL(web_contents(), GURL(chrome::kChromeUIPolicyURL)));

  // Hide by default.
  VerifyReportButton(/*visible=*/false);

  // Turn on with the policy
  policy::PolicyMap policy_map;
  policy_map.Set(policy::key::kCloudReportingEnabled,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_MACHINE,
                 policy::POLICY_SOURCE_CLOUD, base::Value(true), nullptr);
  provider_.UpdateChromePolicy(policy_map);
  VerifyReportButton(/*visible=*/true);

  // Hide while policy is off.
  policy_map.Set(policy::key::kCloudReportingEnabled,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_MACHINE,
                 policy::POLICY_SOURCE_CLOUD, base::Value(false), nullptr);
  provider_.UpdateChromePolicy(policy_map);
  VerifyReportButton(/*visible=*/false);
}

IN_PROC_BROWSER_TEST_P(PolicyUITest, ReportButtonWithProfileReporting) {
  ASSERT_TRUE(
      content::NavigateToURL(web_contents(), GURL(chrome::kChromeUIPolicyURL)));

  // Hide by default.
  VerifyReportButton(/*visible=*/false);

  // Turn on with the policy
  policy::PolicyMap policy_map;
  policy_map.Set(policy::key::kCloudProfileReportingEnabled,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_MACHINE,
                 policy::POLICY_SOURCE_CLOUD, base::Value(true), nullptr);
  provider_.UpdateChromePolicy(policy_map);
  VerifyReportButton(/*visible=*/true);

  // Hide while policy is off.
  policy_map.Set(policy::key::kCloudProfileReportingEnabled,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_MACHINE,
                 policy::POLICY_SOURCE_CLOUD, base::Value(false), nullptr);
  provider_.UpdateChromePolicy(policy_map);
  VerifyReportButton(/*visible=*/false);
}

IN_PROC_BROWSER_TEST_P(PolicyUITest, ReportButtonWithSaasUsageReporting) {
  ASSERT_TRUE(
      content::NavigateToURL(web_contents(), GURL(chrome::kChromeUIPolicyURL)));

  // Hide by default.
  VerifyReportButton(/*visible=*/false);

  base::ListValue domains;
  domains.Append("example.com");
  policy::PolicyMap policy_map;

#if !BUILDFLAG(IS_CHROMEOS)
  // Turn on with browser SaaS usage policy.
  policy_map.Set(policy::key::kSaasUsageReportingDomainUrlsForBrowsers,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_MACHINE,
                 policy::POLICY_SOURCE_CLOUD, base::Value(domains.Clone()),
                 nullptr);
  provider_.UpdateChromePolicy(policy_map);
  VerifyReportButton(/*visible=*/true);

  // Hide while policy list is empty.
  policy_map.Set(policy::key::kSaasUsageReportingDomainUrlsForBrowsers,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_MACHINE,
                 policy::POLICY_SOURCE_CLOUD, base::Value(base::ListValue()),
                 nullptr);
  provider_.UpdateChromePolicy(policy_map);
  VerifyReportButton(/*visible=*/false);
#endif  // !BUILDFLAG(IS_CHROMEOS)

  // Turn on with profile SaaS usage policy.
  policy_map.Set(policy::key::kSaasUsageReportingDomainUrlsForProfiles,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
                 policy::POLICY_SOURCE_CLOUD, base::Value(domains.Clone()),
                 nullptr);
  provider_.UpdateChromePolicy(policy_map);
  VerifyReportButton(/*visible=*/true);
}

#if !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_P(PolicyUITest, ReportButtonOTRProfile) {
  BrowserWindowInterface* otr_browser = OpenURLOffTheRecord(
      browser()->GetProfile(), GURL(chrome::kChromeUIPolicyURL));
  ASSERT_TRUE(otr_browser);
  content::WebContents* otr_contents =
      otr_browser->GetTabStripModel()->GetActiveWebContents();

  // Concretely assert that CloudProfileReportingServiceFactory returns nullptr
  // for OTR profile, so no reporting service / scheduler is available.
  EXPECT_EQ(
      nullptr,
      enterprise_reporting::CloudProfileReportingServiceFactory::GetForProfile(
          otr_browser->GetProfile()));

  // Turn on the reporting policy.
  policy::PolicyMap policy_map;
  policy_map.Set(policy::key::kCloudProfileReportingEnabled,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_MACHINE,
                 policy::POLICY_SOURCE_CLOUD, base::Value(true), nullptr);
  provider_.UpdateChromePolicy(policy_map);

  // Verify the button is NOT visible in the OTR profile, even when enabled by
  // policy.
  const std::string kJavaScript = "getReportButtonVisibility();";
  std::string visibility =
      content::EvalJs(otr_contents, kJavaScript).ExtractString();
  EXPECT_EQ("none", visibility);

  // Verify that uploading a report does not crash and completes, i.e. the
  // upload button is re-enabled, even though no report scheduler is available.
  // The (hidden) button is clicked directly so that the request goes through
  // the same transport as a user-initiated upload.
  static constexpr char kUploadReport[] = R"JS(
    new Promise((resolve, reject) => {
      const button = document.querySelector('policy-app')
          .shadowRoot.querySelector('#upload-report');
      if (!button) {
        reject(new Error('Upload report button not found'));
        return;
      }
      let sawDisabled = false;
      const observer = new MutationObserver(() => {
        if (button.disabled) {
          sawDisabled = true;
        } else if (sawDisabled) {
          observer.disconnect();
          resolve();
        }
      });
      observer.observe(button, {attributes: true, attributeFilter: ['disabled']});
      button.click();
    });
  )JS";
  EXPECT_TRUE(content::ExecJs(otr_contents, kUploadReport));
}
#endif  // !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_ANDROID)

IN_PROC_BROWSER_TEST_P(PolicyUITest, ReloadPolicies) {
  ASSERT_TRUE(
      content::NavigateToURL(web_contents(), GURL(chrome::kChromeUIPolicyURL)));

  // Clicking "Reload policies" must trigger a user-requested policy refresh.
  // Serve the same policies again so that the refresh completes and the
  // updated policies are sent back to the page.
  EXPECT_CALL(provider_,
              RefreshPolicies(policy::PolicyFetchReason::kUserRequest))
      .Times(testing::AtLeast(1))
      .WillRepeatedly(testing::Invoke(
          &provider_,
          &policy::MockConfigurationPolicyProvider::RefreshWithSamePolicies));

  // `reloadPolicies()` resolves once the reload button has been re-enabled,
  // which only happens after the page has received the refreshed policies.
  EXPECT_TRUE(content::ExecJs(web_contents(), "reloadPolicies()"));
}

IN_PROC_BROWSER_TEST_P(PolicyUITest, StatusUpdated) {
  static constexpr char kInitialUsername[] = "user@example.com";
  static constexpr char kInitialClientId[] = "fake_client_id";
  static constexpr char kUpdatedUsername[] = "updated_user@example.com";
  static constexpr char kUpdatedClientId[] = "updated_client_id";

  auto* policy_manager = GetProfile()->GetCloudPolicyManager();
  ASSERT_TRUE(policy_manager);
  if (!policy_manager->core()->client()) {
    policy_manager->core()->Connect(
        std::make_unique<policy::MockCloudPolicyClient>());
  }
  auto policy_data = std::make_unique<enterprise_management::PolicyData>();
  policy_data->set_state(enterprise_management::PolicyData::ACTIVE);
  policy_data->set_username(kInitialUsername);
  policy_data->set_device_id(kInitialClientId);
  policy_manager->core()->store()->set_policy_data_for_testing(
      std::move(policy_data));

  ASSERT_TRUE(
      content::NavigateToURL(web_contents(), GURL(chrome::kChromeUIPolicyURL)));

  const std::string kListenForStatusUpdateJs = R"(
    (async () => {
      const {BrowserProxy} = await import('./browser_proxy.js');
      window.statusUpdatedData = null;
      BrowserProxy.listenForStatusUpdated((status) => {
        window.statusUpdatedData = status;
      });
      return true;
    })();
  )";
  ASSERT_EQ(true, content::EvalJs(web_contents(), kListenForStatusUpdateJs));

  // Update policy data and trigger SendStatus() via preference change.
  auto updated_policy_data =
      std::make_unique<enterprise_management::PolicyData>();
  updated_policy_data->set_state(enterprise_management::PolicyData::ACTIVE);
  updated_policy_data->set_username(kUpdatedUsername);
  updated_policy_data->set_device_id(kUpdatedClientId);
  policy_manager->core()->store()->set_policy_data_for_testing(
      std::move(updated_policy_data));

  // Triggers SendStatus on the C++ side.
  g_browser_process->local_state()->SetTime(
      enterprise_reporting::kLastUploadSucceededTimestamp, base::Time::Now());

  const std::string kWaitForStatusUpdateJs = base::StringPrintf(
      R"(
    new Promise(resolve => {
      const check = () => {
        const user = window.statusUpdatedData && window.statusUpdatedData.user;
        if (user &&
            user.username === '%s' &&
            user.clientId === '%s' &&
            user.domain === 'example.com' &&
            user.policyDescriptionKey === 'statusUser' &&
            user.error === false) {
          resolve(true);
        } else {
          setTimeout(check, 50);
        }
      };
      check();
    });
  )",
      kUpdatedUsername, kUpdatedClientId);
  EXPECT_EQ(true, content::EvalJs(web_contents(), kWaitForStatusUpdateJs));
}

// TODO(crbug.com/442259475): Crashes on Android WebUI.
#if !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_ANDROID)
class PolicyPrecedenceUITest
    : public PolicyUITestBase,
      public ::testing::WithParamInterface<std::tuple<
          /*cloud_policy_overrides_platform_policy=*/bool,
          /*cloud_user_policy_overrides_cloud_machine_policy=*/bool,
          /*is_user_affiliated=*/bool,
          /*is_mojo_enabled=*/bool>> {
 public:
  PolicyPrecedenceUITest() {
    feature_list_.InitWithFeatureState(
        policy::features::kPolicyPageMojoMigration, std::get<3>(GetParam()));
  }

  bool CloudPolicyOverridesPlatformPolicy() { return std::get<0>(GetParam()); }

  bool CloudUserPolicyOverridesCloudMachinePolicy() {
    return std::get<1>(GetParam());
  }

  bool IsUserAffiliated() { return std::get<2>(GetParam()); }

  void ValidatePrecedenceValue(const std::string& precedence_row_value) {
    if (CloudPolicyOverridesPlatformPolicy() &&
        CloudUserPolicyOverridesCloudMachinePolicy() && IsUserAffiliated()) {
      EXPECT_EQ(precedence_row_value,
                "Cloud user > Cloud machine > Platform machine > "
                "Platform user");
    } else if (CloudPolicyOverridesPlatformPolicy()) {
      EXPECT_EQ(precedence_row_value,
                "Cloud machine > Platform machine > Platform user > "
                "Cloud user");
    } else if (CloudUserPolicyOverridesCloudMachinePolicy() &&
               IsUserAffiliated()) {
      EXPECT_EQ(precedence_row_value,
                "Platform machine > Cloud user > Cloud machine > "
                "Platform user");
    } else {
      EXPECT_EQ(precedence_row_value,
                "Platform machine > Cloud machine > Platform user > "
                "Cloud user");
    }
  }

  // Used to retrieve the contents of the policy precedence rows.
  const std::string kJavaScript =
      "new Promise(resolve => {"
      "  const check = () => {"
      "    const precedence_row = getPrecedenceRowValue();"
      "    if (precedence_row && precedence_row.textContent.trim() !== '') {"
      "      resolve(precedence_row.textContent.trim());"
      "    } else {"
      "      setTimeout(check, 50);"
      "    }"
      "  };"
      "  check();"
      "});";

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Verify that the precedence order displayed in the Policy Precedence table is
// correct.
IN_PROC_BROWSER_TEST_P(PolicyPrecedenceUITest, PrecedenceOrder) {
  // Set precedence policies.
  policy::PolicyMap policy_map;

  if (IsUserAffiliated()) {
    base::flat_set<std::string> affiliation_ids;
    affiliation_ids.insert("12345");
    // Treat user as affiliated by setting identical user and device IDs.
    policy_map.SetUserAffiliationIds(affiliation_ids);
    policy_map.SetDeviceAffiliationIds(affiliation_ids);
  }

  policy_map.Set(policy::key::kCloudPolicyOverridesPlatformPolicy,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_MACHINE,
                 policy::POLICY_SOURCE_PLATFORM,
                 base::Value(CloudPolicyOverridesPlatformPolicy()), nullptr);
  policy_map.Set(policy::key::kCloudUserPolicyOverridesCloudMachinePolicy,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_MACHINE,
                 policy::POLICY_SOURCE_PLATFORM,
                 base::Value(CloudUserPolicyOverridesCloudMachinePolicy()),
                 nullptr);
  provider_.UpdateChromePolicy(policy_map);

  // Retrieve the contents of the policy precedence rows.
  ASSERT_TRUE(
      content::NavigateToURL(web_contents(), GURL(chrome::kChromeUIPolicyURL)));
  std::string precedence_row_value =
      content::EvalJs(web_contents(), kJavaScript).ExtractString();

  ValidatePrecedenceValue(precedence_row_value);
}

INSTANTIATE_TEST_SUITE_P(PolicyPrecedenceUITestInstance,
                         PolicyPrecedenceUITest,
                         testing::Combine(testing::Bool(),
                                          testing::Bool(),
                                          testing::Bool(),
                                          testing::Bool()));
#endif  // !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_ANDROID)

namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;

void SetHomepageAndUrlBlocklistPolicies(
    policy::MockConfigurationPolicyProvider& provider) {
  policy::PolicyMap policy_map;
  policy_map.Set(policy::key::kHomepageLocation, policy::POLICY_LEVEL_MANDATORY,
                 policy::POLICY_SCOPE_MACHINE, policy::POLICY_SOURCE_CLOUD,
                 base::Value("https://example.com"), nullptr);
  base::ListValue blocked_urls;
  blocked_urls.Append("blocked.example.com");
  policy_map.Set(policy::key::kURLBlocklist, policy::POLICY_LEVEL_MANDATORY,
                 policy::POLICY_SCOPE_MACHINE, policy::POLICY_SOURCE_CLOUD,
                 base::Value(std::move(blocked_urls)), nullptr);
  provider.UpdateChromePolicy(policy_map);
}

[[nodiscard]] bool WaitForChromePolicyTableReady(
    content::WebContents* web_contents) {
  constexpr char kWaitForRowsJs[] = R"(
    (async () => {
      while (true) {
        const table = getChromePolicyTable();
        if (table && getAllPolicyRows(table).length > 0) {
          await document.querySelector('policy-app').updateComplete;
          await table.updateComplete;
          return true;
        }
        await new Promise(r => setTimeout(r, 50));
      }
    })();
  )";
  return content::EvalJs(web_contents, kWaitForRowsJs) == true;
}

std::vector<std::string> EvalStringVec(content::WebContents* web_contents,
                                       std::string_view script) {
  std::vector<std::string> result;
  for (content::EvalJsResult eval_result =
           content::EvalJs(web_contents, script);
       const auto& val : eval_result.ExtractList()) {
    result.push_back(val.GetString());
  }
  return result;
}

[[nodiscard]] bool SetToolbarSearchValue(content::WebContents* web_contents,
                                         std::string_view query) {
  return content::EvalJs(
             web_contents,
             content::JsReplace("setToolbarSearchValue($1)", query)) == true;
}

[[nodiscard]] bool SetColumnCheckbox(content::WebContents* web_contents,
                                     std::string_view column_id,
                                     bool checked) {
  return content::EvalJs(web_contents,
                         content::JsReplace("setColumnCheckbox($1, $2)",
                                            column_id, checked)) == true;
}

[[nodiscard]] bool TogglePolicyRowExpanded(content::WebContents* web_contents,
                                           std::string_view policy_name) {
  return content::EvalJs(web_contents,
                         content::JsReplace("togglePolicyRowExpanded($1)",
                                            policy_name)) == true;
}

constexpr char kHomepageDetailElementCountJs[] =
    "getChromePolicyRow('HomepageLocation').shadowRoot.querySelectorAll("
    "'.row:not(.policy.row), policy-conflict').length";

}  // namespace

IN_PROC_BROWSER_TEST_P(PolicyUITest, FilterPoliciesViaUrlAndSearchSync) {
  SetHomepageAndUrlBlocklistPolicies(provider_);
  content::ScopedAccessibilityModeOverride ax_mode(
      web_contents(), ui::kAXModeComplete | ui::AXMode::kScreenReader);

  const GURL initial_url =
      GURL(chrome::kChromeUIPolicyURL).Resolve("?filter=Homepage&extra=1");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), initial_url));
  {
    SCOPED_TRACE("waiting for initial filtered policy table");
    ASSERT_TRUE(WaitForChromePolicyTableReady(web_contents()));
  }

  EXPECT_EQ(content::EvalJs(web_contents(), "getToolbarSearchValue()"),
            "Homepage");
  EXPECT_THAT(EvalStringVec(web_contents(), "getVisiblePolicies()"),
              ElementsAre(policy::key::kHomepageLocation));
  EXPECT_EQ(0, content::EvalJs(web_contents(), kHomepageDetailElementCountJs));
  const int initial_entries = web_contents()->GetController().GetEntryCount();

  // Create a second same-document history entry via a fragment navigation,
  // update its filter via `replaceState`, and verify that `HistoryGoBack`
  // fires `popstate` to restore `Homepage`.
  ASSERT_TRUE(content::NavigateToURL(
      web_contents(), GURL(chrome::kChromeUIPolicyURL)
                          .Resolve("?filter=Homepage&extra=1#section")));
  EXPECT_EQ(web_contents()->GetController().GetEntryCount(),
            initial_entries + 1);

  ASSERT_TRUE(SetToolbarSearchValue(web_contents(), "URLBlock"));
  EXPECT_EQ(web_contents()->GetLastCommittedURL().query(),
            "filter=URLBlock&extra=1");
  EXPECT_EQ(web_contents()->GetController().GetEntryCount(),
            initial_entries + 1);
  EXPECT_THAT(EvalStringVec(web_contents(), "getVisiblePolicies()"),
              ElementsAre(policy::key::kURLBlocklist));

  ASSERT_TRUE(content::HistoryGoBack(web_contents()));
  {
    SCOPED_TRACE("waiting for policy table after HistoryGoBack");
    ASSERT_TRUE(WaitForChromePolicyTableReady(web_contents()));
  }
  EXPECT_EQ(web_contents()->GetLastCommittedURL().query(),
            "filter=Homepage&extra=1");
  EXPECT_EQ(content::EvalJs(web_contents(), "getToolbarSearchValue()"),
            "Homepage");
  EXPECT_THAT(EvalStringVec(web_contents(), "getVisiblePolicies()"),
              ElementsAre(policy::key::kHomepageLocation));

  ASSERT_TRUE(SetToolbarSearchValue(web_contents(), ""));
  EXPECT_EQ(web_contents()->GetLastCommittedURL().query(), "extra=1");
  EXPECT_THAT(
      EvalStringVec(web_contents(), "getVisiblePolicies()"),
      ElementsAre(policy::key::kHomepageLocation, policy::key::kURLBlocklist));
}

IN_PROC_BROWSER_TEST_P(PolicyUITest,
                       NormalizeUnknownSubpathPreservesUrlFilter) {
  SetHomepageAndUrlBlocklistPolicies(provider_);
  content::ScopedAccessibilityModeOverride ax_mode(
      web_contents(), ui::kAXModeComplete | ui::AXMode::kScreenReader);

  // Unrecognized subpaths normalize `pathname` to `/` via `replaceState` while
  // preserving `?filter=`.
  const GURL unknown_subpath_url =
      GURL(chrome::kChromeUIPolicyURL).Resolve("unknown-path?filter=Homepage");
  const GURL normalized_url =
      GURL(chrome::kChromeUIPolicyURL).Resolve("?filter=Homepage");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), unknown_subpath_url,
                                     normalized_url));
  {
    SCOPED_TRACE("waiting for policy table after subpath normalization");
    ASSERT_TRUE(WaitForChromePolicyTableReady(web_contents()));
  }
  EXPECT_EQ(web_contents()->GetLastCommittedURL(), normalized_url);
  EXPECT_EQ(content::EvalJs(web_contents(), "getToolbarSearchValue()"),
            "Homepage");
  EXPECT_THAT(EvalStringVec(web_contents(), "getVisiblePolicies()"),
              ElementsAre(policy::key::kHomepageLocation));

  ASSERT_TRUE(SetToolbarSearchValue(web_contents(), ""));
  EXPECT_FALSE(web_contents()->GetLastCommittedURL().has_query());
  EXPECT_THAT(
      EvalStringVec(web_contents(), "getVisiblePolicies()"),
      ElementsAre(policy::key::kHomepageLocation, policy::key::kURLBlocklist));
}

IN_PROC_BROWSER_TEST_P(PolicyUITest,
                       ColumnsDropdownMultiSelectAndExpandedRows) {
  SetHomepageAndUrlBlocklistPolicies(provider_);

  ASSERT_TRUE(
      content::NavigateToURL(web_contents(), GURL(chrome::kChromeUIPolicyURL)));
  {
    SCOPED_TRACE("waiting for policy table");
    ASSERT_TRUE(WaitForChromePolicyTableReady(web_contents()));
  }

  // Ensure all 5 optional columns are checked regardless of initial viewport
  // width (such as narrow Android phone emulators), verifying `#columnsMenu`
  // stays open across toggles.
  for (std::string_view col : {"value", "source", "scope", "level", "status"}) {
    ASSERT_TRUE(SetColumnCheckbox(web_contents(), col, true));
  }
  EXPECT_THAT(EvalStringVec(web_contents(), "getCheckedColumns()"),
              ElementsAre("value", "source", "scope", "level", "status"));

  ASSERT_EQ("source",
            content::EvalJs(web_contents(), "sortChromePoliciesBy('source')"));

  ASSERT_TRUE(SetColumnCheckbox(web_contents(), "source", false));
  ASSERT_TRUE(SetColumnCheckbox(web_contents(), "level", false));

  EXPECT_EQ(content::EvalJs(web_contents(),
                            "getChromePolicyTable().mostRecentSortedColumn"),
            "name");
  EXPECT_THAT(EvalStringVec(web_contents(), "getCheckedColumns()"),
              ElementsAre("value", "scope", "status"));
  EXPECT_THAT(EvalStringVec(web_contents(), "getVisibleHeaders()"),
              ElementsAre("name", "value", "scope", "status"));
  EXPECT_THAT(
      EvalStringVec(web_contents(), "getVisibleCells('HomepageLocation')"),
      ElementsAre("name", "value", "scope", "messages", "toggle"));
  // Hidden cells keep their DOM nodes so `getAllPolicyRowDivs()` callers still
  // read all 6 column texts plus the toggle cell.
  EXPECT_THAT(
      EvalStringVec(web_contents(), "getPolicyRowDivTexts('HomepageLocation')"),
      ElementsAre(policy::key::kHomepageLocation, "https://example.com",
                  "Cloud", l10n_util::GetStringUTF8(IDS_POLICY_SCOPE_DEVICE),
                  l10n_util::GetStringUTF8(IDS_POLICY_LEVEL_MANDATORY),
                  l10n_util::GetStringUTF8(IDS_POLICY_OK), ""));

  // Detail subtrees render lazily only while the policy row is expanded.
  EXPECT_EQ(0, content::EvalJs(web_contents(), kHomepageDetailElementCountJs));

  ASSERT_TRUE(
      TogglePolicyRowExpanded(web_contents(), policy::key::kHomepageLocation));
  EXPECT_THAT(
      EvalStringVec(web_contents(), "getVisibleDetailRows('HomepageLocation')"),
      ElementsAre("value", "source", "level"));
  EXPECT_EQ(
      content::EvalJs(web_contents(),
                      "getPolicyDetailRowValue('HomepageLocation', 'source')"),
      "Cloud");

  for (std::string_view col : {"value", "scope", "status"}) {
    ASSERT_TRUE(SetColumnCheckbox(web_contents(), col, false));
  }
  EXPECT_THAT(EvalStringVec(web_contents(), "getCheckedColumns()"), IsEmpty());
  EXPECT_THAT(EvalStringVec(web_contents(), "getVisibleHeaders()"),
              ElementsAre("name"));
  EXPECT_THAT(
      EvalStringVec(web_contents(), "getVisibleCells('HomepageLocation')"),
      ElementsAre("name", "toggle"));
  EXPECT_THAT(
      EvalStringVec(web_contents(), "getVisibleDetailRows('HomepageLocation')"),
      ElementsAre("value", "source", "scope", "level", "messages"));

  ASSERT_TRUE(
      TogglePolicyRowExpanded(web_contents(), policy::key::kHomepageLocation));
  EXPECT_EQ(0, content::EvalJs(web_contents(), kHomepageDetailElementCountJs));
}

IN_PROC_BROWSER_TEST_P(PolicyUITest, MoreActionsMenuOpensBelowButton) {
  SetHomepageAndUrlBlocklistPolicies(provider_);

  ASSERT_TRUE(
      content::NavigateToURL(web_contents(), GURL(chrome::kChromeUIPolicyURL)));
  {
    SCOPED_TRACE("waiting for policy table");
    ASSERT_TRUE(WaitForChromePolicyTableReady(web_contents()));
  }

  static constexpr char kMeasureMoreActionsMenuJs[] = R"JS(
    (async () => {
      const app = document.querySelector('policy-app');
      const button = app.shadowRoot.querySelector('#more-actions-button');
      const icon = button.querySelector('cr-icon');
      const menu = app.shadowRoot.querySelector('#actionMenu');
      const dialog = menu.getDialog();
      // Widen `#more-actions-button` beyond `#actionMenu` so horizontal
      // `BEFORE_END` and `AFTER_START` alignments do not coincide.
      button.style.minWidth = '240px';
      await Promise.all([
        app.updateComplete,
        button.updateComplete,
        icon.updateComplete,
        menu.updateComplete,
      ]);

      const initiallyClosed = !menu.open && !dialog.open;

      // Click the button directly.
      button.click();
      await Promise.all([app.updateComplete, menu.updateComplete]);
      const openAfterButtonClick = menu.open && dialog.open;
      const buttonRect = button.getBoundingClientRect();
      const dialogRect = dialog.getBoundingClientRect();
      const viewportWidth = document.scrollingElement.clientWidth;
      const viewportHeight = document.scrollingElement.clientHeight;
      menu.close();
      const closedAfterClose = !menu.open && !dialog.open;

      // Blur the button, then click the slotted suffix `cr-icon` directly
      // to verify `e.currentTarget` anchors and restores focus to `cr-button`.
      button.blur();
      const focusClearedBeforeIconClick =
          app.shadowRoot.activeElement !== button;
      icon.click();
      await Promise.all([app.updateComplete, menu.updateComplete]);
      const iconDialogRect = dialog.getBoundingClientRect();
      menu.close();
      const focusAfterIconClose = app.shadowRoot.activeElement === button;

      return {
        initiallyClosed,
        openAfterButtonClick,
        closedAfterClose,
        focusClearedBeforeIconClick,
        focusAfterIconClose,
        viewportWidth,
        viewportHeight,
        buttonLeft: buttonRect.left,
        buttonBottom: buttonRect.bottom,
        buttonWidth: buttonRect.width,
        buttonHeight: buttonRect.height,
        dialogLeft: dialogRect.left,
        dialogTop: dialogRect.top,
        dialogWidth: dialogRect.width,
        dialogHeight: dialogRect.height,
        iconDialogLeft: iconDialogRect.left,
        iconDialogTop: iconDialogRect.top,
      };
    })();
  )JS";

  content::EvalJsResult eval_result =
      content::EvalJs(web_contents(), kMeasureMoreActionsMenuJs);
  ASSERT_TRUE(eval_result.is_ok()) << eval_result.ExtractError();
  ASSERT_TRUE(eval_result.is_dict());
  const base::DictValue& result = eval_result.ExtractDict();

  EXPECT_EQ(result.FindBool("initiallyClosed"), true);
  EXPECT_EQ(result.FindBool("openAfterButtonClick"), true);
  EXPECT_EQ(result.FindBool("closedAfterClose"), true);
  // Guards the icon-click focus check: the button must not already hold focus,
  // or `<dialog>` would restore it and hide a wrong anchor element.
  EXPECT_EQ(result.FindBool("focusClearedBeforeIconClick"), true);
  EXPECT_EQ(result.FindBool("focusAfterIconClose"), true);

  const double viewport_width = result.FindDouble("viewportWidth").value();
  const double viewport_height = result.FindDouble("viewportHeight").value();
  const double button_left = result.FindDouble("buttonLeft").value();
  const double button_bottom = result.FindDouble("buttonBottom").value();
  const double button_width = result.FindDouble("buttonWidth").value();
  const double button_height = result.FindDouble("buttonHeight").value();
  const double dialog_left = result.FindDouble("dialogLeft").value();
  const double dialog_top = result.FindDouble("dialogTop").value();
  const double dialog_width = result.FindDouble("dialogWidth").value();
  const double dialog_height = result.FindDouble("dialogHeight").value();

  ASSERT_GT(button_height, 0.0);
  ASSERT_GT(dialog_height, 0.0);
  ASSERT_GT(button_width, dialog_width);
  // Preconditions: viewport fits the widened button and has room below it so
  // `cr-action-menu` does not clamp horizontally or flip upward.
  ASSERT_LE(button_left + button_width, viewport_width);
  ASSERT_LE(button_bottom + dialog_height, viewport_height);

  // Menu opens cleanly below the button and aligns to its inline-start edge.
  EXPECT_NEAR(dialog_top, button_bottom, 1.0);
  EXPECT_NEAR(dialog_left, button_left, 1.0);

  // Clicking the slotted suffix `cr-icon` produces the exact same anchor rect.
  EXPECT_NEAR(result.FindDouble("iconDialogTop").value(), button_bottom, 1.0);
  EXPECT_NEAR(result.FindDouble("iconDialogLeft").value(), dialog_left, 1.0);
}

#if !BUILDFLAG(IS_ANDROID)
// TODO(https://crbug.com/1027135) Add tests to verify extension policies are
// exported correctly.
class ExtensionPolicyUITest
    : public PolicyUITestBase,
      public ::testing::WithParamInterface<std::tuple<bool, bool>> {
 public:
  ExtensionPolicyUITest() {
    feature_list_.InitWithFeatureState(
        policy::features::kPolicyPageMojoMigration, std::get<1>(GetParam()));
  }

  bool UseSigninProfile() const { return std::get<0>(GetParam()); }

  Profile* extension_profile() {
#if BUILDFLAG(IS_CHROMEOS)
    if (UseSigninProfile()) {
      return ash::ProfileHelper::GetSigninProfile();
    }
#endif  // BUILDFLAG(IS_CHROMEOS)
    return chrome_test_utils::GetProfile(this);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// TODO(crbug.com/41429868) Flaky time outs on Linux Chromium OS ASan
// LSan bot.
#if defined(ADDRESS_SANITIZER)
#define MAYBE_ExtensionLoadAndSendPolicy DISABLED_ExtensionLoadAndSendPolicy
#else
#define MAYBE_ExtensionLoadAndSendPolicy ExtensionLoadAndSendPolicy
#endif
IN_PROC_BROWSER_TEST_P(ExtensionPolicyUITest,
                       MAYBE_ExtensionLoadAndSendPolicy) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir_;
  ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());

  const std::string kNormalBooleanPolicy = "normal_boolean";
  const std::string kSensitiveBooleanPolicy = "sensitive_boolean";
  const std::string kSensitiveStringPolicy = "sensitive_string";
  const std::string kSensitiveObjectPolicy = "sensitive_object";
  const std::string kSensitiveArrayPolicy = "sensitive_array";
  const std::string kSensitiveIntegerPolicy = "sensitive_integer";
  const std::string kSensitiveNumberPolicy = "sensitive_number";
  std::string json_data = R"({
    "type": "object",
    "properties": {
      "normal_boolean": {
        "type": "boolean"
      },
      "sensitive_boolean": {
        "type": "boolean",
        "sensitiveValue": true
      },
      "sensitive_string": {
        "type": "string",
        "sensitiveValue": true
      },
      "sensitive_object": {
        "type": "object",
        "additionalProperties": {
          "type": "boolean"
        },
        "sensitiveValue": true
      },
      "sensitive_array": {
        "type": "array",
        "items": {
          "type": "boolean"
        },
        "sensitiveValue": true
      },
      "sensitive_integer": {
        "type": "integer",
        "sensitiveValue": true
      },
      "sensitive_number": {
        "type": "number",
        "sensitiveValue": true
      }
    }
  })";

  const std::string schema_file = "schema.json";
  base::FilePath schema_path = temp_dir_.GetPath().AppendASCII(schema_file);
  base::WriteFile(schema_path, json_data);

  // Build extension that contains the policy schema.
  auto storage = base::DictValue().Set("managed_schema", schema_file);

  auto manifest = base::DictValue()
                      .Set("name", "test")
                      .Set("version", "1")
                      .Set("manifest_version", 2)
                      .Set("storage", std::move(storage));

  extensions::ExtensionBuilder builder;
  builder.SetPath(temp_dir_.GetPath());
  builder.SetManifest(std::move(manifest));
  builder.SetLocation(
      extensions::mojom::ManifestLocation::kExternalPolicyDownload);

  // Install extension.
  scoped_refptr<const extensions::Extension> extension = builder.Build();

  // Bypass "signin_screen" feature only enabled for allowlisted extensions.
  extensions::SimpleFeature::ScopedThreadUnsafeAllowlistForTest allowlist(
      extension->id());
  // Disable extension install verification.
  extensions::ScopedInstallVerifierBypassForTest ignore_install_verification_;

  extensions::ExtensionRegistrar::Get(extension_profile())
      ->OnExtensionInstalled(extension.get(), syncer::StringOrdinal(), 0);

  policy::PolicyDomain policy_domain =
      UseSigninProfile() ? policy::POLICY_DOMAIN_SIGNIN_EXTENSIONS
                         : policy::POLICY_DOMAIN_EXTENSIONS;
  const policy::PolicyNamespace extension_policy_namespace(policy_domain,
                                                           extension->id());
  PolicySchemaAvailableWaiter(extension_profile()->GetOriginalProfile(),
                              extension_policy_namespace)
      .Wait();

  std::vector<std::vector<std::string>> expected_chrome_policies;
  policy::Schema chrome_schema =
      policy::Schema::Wrap(policy::GetChromeSchemaData());
  ASSERT_TRUE(chrome_schema.valid());

  for (policy::Schema::Iterator it = chrome_schema.GetPropertiesIterator();
       !it.IsAtEnd(); it.Advance()) {
    expected_chrome_policies.push_back(PopulateExpectedPolicy(
        it.key(), std::string(), std::string(), nullptr, false));
  }

#if !BUILDFLAG(IS_CHROMEOS)
  // Add policies found in the precedence policy table.
  for (auto* policy : policy::metapolicy::kPrecedence) {
    expected_chrome_policies.push_back(PopulateExpectedPolicy(
        policy, std::string(), std::string(), nullptr, false, "precedence"));
  }
#endif  // !BUILDFLAG(IS_CHROMEOS)

  // Add extension policy to expected policy list.
  std::vector<std::vector<std::string>> expected_policies =
      expected_chrome_policies;
  expected_policies.push_back(
      PopulateExpectedPolicy(kNormalBooleanPolicy, std::string(), std::string(),
                             nullptr, false, extension->id()));
  expected_policies.push_back(
      PopulateExpectedPolicy(kSensitiveArrayPolicy, std::string(),
                             std::string(), nullptr, false, extension->id()));
  expected_policies.push_back(
      PopulateExpectedPolicy(kSensitiveBooleanPolicy, std::string(),
                             std::string(), nullptr, false, extension->id()));
  expected_policies.push_back(
      PopulateExpectedPolicy(kSensitiveIntegerPolicy, std::string(),
                             std::string(), nullptr, false, extension->id()));
  expected_policies.push_back(
      PopulateExpectedPolicy(kSensitiveNumberPolicy, std::string(),
                             std::string(), nullptr, false, extension->id()));
  expected_policies.push_back(
      PopulateExpectedPolicy(kSensitiveObjectPolicy, std::string(),
                             std::string(), nullptr, false, extension->id()));
  expected_policies.push_back(
      PopulateExpectedPolicy(kSensitiveStringPolicy, std::string(),
                             std::string(), nullptr, false, extension->id()));

  // Verify if policy UI includes policy that extension have.
  VerifyPolicies(expected_policies);

  base::DictValue object_value;
  object_value.Set("objectProperty", true);
  base::ListValue array_value;
  array_value.Append(true);

  policy::PolicyMap values;
  values.Set(kNormalBooleanPolicy, policy::POLICY_LEVEL_MANDATORY,
             policy::POLICY_SCOPE_USER, policy::POLICY_SOURCE_CLOUD,
             base::Value(true), nullptr);
  values.Set(kSensitiveArrayPolicy, policy::POLICY_LEVEL_MANDATORY,
             policy::POLICY_SCOPE_USER, policy::POLICY_SOURCE_CLOUD,
             base::Value(std::move(array_value)), nullptr);
  values.Set(kSensitiveBooleanPolicy, policy::POLICY_LEVEL_MANDATORY,
             policy::POLICY_SCOPE_USER, policy::POLICY_SOURCE_CLOUD,
             base::Value(true), nullptr);
  values.Set(kSensitiveIntegerPolicy, policy::POLICY_LEVEL_MANDATORY,
             policy::POLICY_SCOPE_USER, policy::POLICY_SOURCE_CLOUD,
             base::Value(42), nullptr);
  values.Set(kSensitiveNumberPolicy, policy::POLICY_LEVEL_MANDATORY,
             policy::POLICY_SCOPE_USER, policy::POLICY_SOURCE_CLOUD,
             base::Value(3.141), nullptr);
  values.Set(kSensitiveObjectPolicy, policy::POLICY_LEVEL_MANDATORY,
             policy::POLICY_SCOPE_USER, policy::POLICY_SOURCE_CLOUD,
             base::Value(std::move(object_value)), nullptr);
  values.Set(kSensitiveStringPolicy, policy::POLICY_LEVEL_MANDATORY,
             policy::POLICY_SCOPE_USER, policy::POLICY_SOURCE_CLOUD,
             base::Value("value"), nullptr);
  UpdateProviderPolicyForNamespace(extension_policy_namespace, values);

  // Add extension policy with values to expected policy list.
  const std::string mask_value = "********";
  std::vector<std::vector<std::string>> expected_policies_with_values =
      expected_chrome_policies;
  expected_policies_with_values.push_back(PopulateExpectedPolicy(
      kNormalBooleanPolicy, "true", "Cloud", values.Get(kNormalBooleanPolicy),
      false, extension->id()));
  expected_policies_with_values.push_back(PopulateExpectedPolicy(
      kSensitiveArrayPolicy, mask_value, "Cloud",
      values.Get(kSensitiveArrayPolicy), false, extension->id()));
  expected_policies_with_values.push_back(PopulateExpectedPolicy(
      kSensitiveBooleanPolicy, mask_value, "Cloud",
      values.Get(kSensitiveBooleanPolicy), false, extension->id()));
  expected_policies_with_values.push_back(PopulateExpectedPolicy(
      kSensitiveIntegerPolicy, mask_value, "Cloud",
      values.Get(kSensitiveIntegerPolicy), false, extension->id()));
  expected_policies_with_values.push_back(PopulateExpectedPolicy(
      kSensitiveNumberPolicy, mask_value, "Cloud",
      values.Get(kSensitiveNumberPolicy), false, extension->id()));
  expected_policies_with_values.push_back(PopulateExpectedPolicy(
      kSensitiveObjectPolicy, mask_value, "Cloud",
      values.Get(kSensitiveObjectPolicy), false, extension->id()));
  expected_policies_with_values.push_back(PopulateExpectedPolicy(
      kSensitiveStringPolicy, mask_value, "Cloud",
      values.Get(kSensitiveStringPolicy), false, extension->id()));
  VerifyPolicies(expected_policies_with_values);
}

INSTANTIATE_TEST_SUITE_P(All,
                         ExtensionPolicyUITest,
                         testing::Combine(
#if BUILDFLAG(IS_CHROMEOS)
                             testing::Values(false, true),
#else
                             testing::Values(false),
#endif
                             testing::Bool()));

namespace {

constexpr char kTestIwaAppName[] = "Test Isolated Web App";
constexpr char kIwaConfigurationUrl[] = "/conf.json";
constexpr char kIwaConfigurationHash[] = "test_hash_123";
constexpr char kIwaConfigurationData[] = R"(
{
  "setting1": "value1",
  "setting2": 42
}
)";

std::unique_ptr<net::test_server::HttpResponse> HandleIwaConfigRequest(
    const net::test_server::HttpRequest& request) {
  if (request.relative_url == kIwaConfigurationUrl) {
    auto response = std::make_unique<net::test_server::BasicHttpResponse>();
    response->set_code(net::HTTP_OK);
    response->set_content(kIwaConfigurationData);
    response->set_content_type("application/json");
    return response;
  }
  return nullptr;
}

}  // namespace

class WebAppManagedConfigurationPolicyUITest
    : public base::test::WithFeatureOverride,
      public PolicyUITestBase {
 public:
  WebAppManagedConfigurationPolicyUITest()
      : base::test::WithFeatureOverride(
            policy::features::kPolicyPageMojoMigration) {
    scoped_feature_list_.InitWithFeatures(
        {
#if !BUILDFLAG(IS_CHROMEOS)
            features::kIsolatedWebApps,
#endif  // !BUILDFLAG(IS_CHROMEOS)
            features::kIsolatedWebAppDevMode},
        {});
  }

  void SetUpOnMainThread() override {
    PolicyUITestBase::SetUpOnMainThread();
    embedded_test_server()->RegisterRequestHandler(
        base::BindRepeating(&HandleIwaConfigRequest));
    ASSERT_TRUE(embedded_test_server()->Start());
  }

  Profile* profile() { return chrome_test_utils::GetProfile(this); }

  web_app::IsolatedWebAppUrlInfo InstallTestIwa() {
    return web_app::IsolatedWebAppBuilder(
               web_app::ManifestBuilder().SetName(kTestIwaAppName))
        .BuildBundle()
        ->InstallChecked(profile());
  }

  void SetWebAppManagedConfiguration(const url::Origin& origin) {
    base::ListValue configs = base::ListValue().Append(
        base::DictValue()
            .Set(ManagedConfigurationAPI::kOriginKey, origin.GetURL().spec())
            .Set(ManagedConfigurationAPI::kManagedConfigurationUrlKey,
                 embedded_test_server()->GetURL(kIwaConfigurationUrl).spec())
            .Set(ManagedConfigurationAPI::kManagedConfigurationHashKey,
                 kIwaConfigurationHash));

    policy::PolicyMap policies;
    policies.Set(policy::key::kManagedConfigurationPerOrigin,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
                 policy::POLICY_SOURCE_CLOUD, base::Value(std::move(configs)),
                 nullptr);
    UpdateProviderPolicyForNamespace(
        policy::PolicyNamespace(policy::POLICY_DOMAIN_CHROME, std::string()),
        policies);
  }

  void ClearWebAppManagedConfiguration() {
    policy::PolicyMap policies;
    UpdateProviderPolicyForNamespace(
        policy::PolicyNamespace(policy::POLICY_DOMAIN_CHROME, std::string()),
        policies);
  }

  bool WaitForWebAppTable(std::string_view serialized_origin) {
    const std::string kWaitForTableJs = base::StringPrintf(
        "new Promise(resolve => {"
        "  const check = () => {"
        "    var entries = getAllPolicyTables();"
        "    for (var i = 0; i < entries.length; ++i) {"
        "      if (entries[i].dataModel && entries[i].dataModel.id === '%s') {"
        "        var rows = getAllPolicyRows(entries[i]);"
        "        if (rows.length === 2) {"
        "          resolve(true);"
        "          return;"
        "        }"
        "      }"
        "    }"
        "    setTimeout(check, 50);"
        "  };"
        "  check();"
        "});",
        std::string(serialized_origin).c_str());
    return content::EvalJs(web_contents(), kWaitForTableJs).ExtractBool();
  }

  bool WaitForWebAppTableGone(std::string_view serialized_origin) {
    const std::string kWaitForTableGoneJs = base::StringPrintf(
        "new Promise(resolve => {"
        "  const check = () => {"
        "    var entries = getAllPolicyTables();"
        "    var found = false;"
        "    for (var i = 0; i < entries.length; ++i) {"
        "      if (entries[i].dataModel && entries[i].dataModel.id === '%s') {"
        "        found = true;"
        "        break;"
        "      }"
        "    }"
        "    if (!found) {"
        "      resolve(true);"
        "      return;"
        "    }"
        "    setTimeout(check, 50);"
        "  };"
        "  check();"
        "});",
        std::string(serialized_origin).c_str());
    return content::EvalJs(web_contents(), kWaitForTableGoneJs).ExtractBool();
  }

  bool WaitForWebAppTableWithHeading(std::string_view serialized_origin,
                                     std::string_view expected_heading) {
    const std::string kWaitForTableJs = base::StringPrintf(
        "new Promise(resolve => {"
        "  const check = () => {"
        "    var entries = getAllPolicyTables();"
        "    for (var i = 0; i < entries.length; ++i) {"
        "      if (entries[i].dataModel && entries[i].dataModel.id === '%s') {"
        "        var headerEl = "
        "entries[i].shadowRoot.querySelector('h2.header');"
        "        var rows = getAllPolicyRows(entries[i]);"
        "        if (headerEl && headerEl.textContent.trim() === '%s' && "
        "rows.length === 2) {"
        "          resolve(true);"
        "          return;"
        "        }"
        "      }"
        "    }"
        "    setTimeout(check, 50);"
        "  };"
        "  check();"
        "});",
        std::string(serialized_origin).c_str(),
        std::string(expected_heading).c_str());
    return content::EvalJs(web_contents(), kWaitForTableJs).ExtractBool();
  }

  std::optional<base::DictValue> GetWebAppTableData(
      std::string_view serialized_origin) {
    const std::string js = base::StringPrintf(
        "(() => {"
        "  var entries = getAllPolicyTables();"
        "  for (var i = 0; i < entries.length; ++i) {"
        "    if (entries[i].dataModel && entries[i].dataModel.id === '%s') {"
        "      var rows = getAllPolicyRows(entries[i]);"
        "      var entriesMap = {};"
        "      for (var j = 0; j < rows.length; ++j) {"
        "        var divs = getAllPolicyRowDivs(rows[j]);"
        "        if (divs.length >= 2) {"
        "          entriesMap[divs[0].textContent.trim()] = "
        "divs[1].textContent.trim();"
        "        }"
        "      }"
        "      var headerEl = entries[i].shadowRoot.querySelector('h2.header');"
        "      var idEl = entries[i].shadowRoot.querySelector('p.id');"
        "      return JSON.stringify({"
        "        name: entries[i].dataModel.name,"
        "        headerText: headerEl ? headerEl.textContent.trim() : '',"
        "        id: entries[i].dataModel.id,"
        "        isExtension: entries[i].dataModel.isExtension,"
        "        isWebApp: entries[i].dataModel.isWebApp,"
        "        idHidden: idEl ? idEl.hidden : true,"
        "        idText: idEl ? idEl.textContent.trim() : '',"
        "        entries: entriesMap"
        "      });"
        "    }"
        "  }"
        "  return '';"
        "})();",
        std::string(serialized_origin).c_str());
    std::string result_json =
        content::EvalJs(web_contents(), js).ExtractString();
    if (result_json.empty()) {
      return std::nullopt;
    }
    std::optional<base::Value> result_value = base::JSONReader::Read(
        result_json, base::JSON_PARSE_CHROMIUM_EXTENSIONS);
    if (!result_value || !result_value->is_dict()) {
      return std::nullopt;
    }
    return std::move(result_value->GetDict());
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  web_app::OsIntegrationTestOverrideBlockingRegistration faked_os_integration_;
};

INSTANTIATE_FEATURE_OVERRIDE_TEST_SUITE(WebAppManagedConfigurationPolicyUITest);

IN_PROC_BROWSER_TEST_P(WebAppManagedConfigurationPolicyUITest,
                       IwaManagedConfigurationTableSurfacedOnPage) {
  web_app::IsolatedWebAppUrlInfo url_info = InstallTestIwa();
  const std::string serialized_origin = url_info.origin().Serialize();
  SetWebAppManagedConfiguration(url_info.origin());

  ASSERT_TRUE(
      content::NavigateToURL(web_contents(), GURL(chrome::kChromeUIPolicyURL)));

  EXPECT_TRUE(WaitForWebAppTable(serialized_origin));

  std::optional<base::DictValue> dict = GetWebAppTableData(serialized_origin);
  ASSERT_TRUE(dict.has_value());
  EXPECT_THAT(dict->FindString("name"),
              testing::Pointee(testing::Eq(kTestIwaAppName)));
  EXPECT_THAT(dict->FindString("headerText"),
              testing::Pointee(testing::Eq(kTestIwaAppName)));
  EXPECT_THAT(dict->FindString("id"),
              testing::Pointee(testing::Eq(serialized_origin)));
  EXPECT_EQ(dict->FindBool("isExtension"), false);
  EXPECT_EQ(dict->FindBool("isWebApp"), true);
  EXPECT_EQ(dict->FindBool("idHidden"), false);
  EXPECT_THAT(dict->FindString("idText"),
              testing::Pointee(testing::Eq(serialized_origin)));

  const base::DictValue* entries = dict->FindDict("entries");
  ASSERT_TRUE(entries);
  EXPECT_THAT(entries->FindString("setting1"),
              testing::Pointee(testing::Eq("\"value1\"")));
  EXPECT_THAT(entries->FindString("setting2"),
              testing::Pointee(testing::Eq("42")));
}

IN_PROC_BROWSER_TEST_P(WebAppManagedConfigurationPolicyUITest,
                       PwaManagedConfigurationTableSurfacedOnPage) {
  constexpr char kDocsAppName[] = "Docs Progressive Web App";
  constexpr char kSheetsAppName[] = "Sheets Progressive Web App";
  const GURL docs_url("https://docs.example.com/document/app.html");
  const GURL sheets_url("https://docs.example.com/spreadsheets/app.html");
  const url::Origin shared_origin = url::Origin::Create(docs_url);
  const std::string serialized_origin = shared_origin.Serialize();

  SetWebAppManagedConfiguration(shared_origin);

  ASSERT_TRUE(
      content::NavigateToURL(web_contents(), GURL(chrome::kChromeUIPolicyURL)));

  // 1. Before any PWA installation on `shared_origin`, the origin is shown as
  // the section heading and the secondary origin ID line is hidden.
  EXPECT_TRUE(
      WaitForWebAppTableWithHeading(serialized_origin, serialized_origin));
  std::optional<base::DictValue> before_install =
      GetWebAppTableData(serialized_origin);
  ASSERT_TRUE(before_install.has_value());
  EXPECT_THAT(before_install->FindString("name"),
              testing::Pointee(testing::Eq("")));
  EXPECT_THAT(before_install->FindString("headerText"),
              testing::Pointee(testing::Eq(serialized_origin)));
  EXPECT_EQ(before_install->FindBool("idHidden"), true);

  // 2. Install the first subpath PWA (Docs). The single section heading updates
  // to `kDocsAppName` and the origin moves to the secondary ID row.
  web_app::test::InstallDummyWebApp(profile(), kDocsAppName, docs_url);

  EXPECT_TRUE(WaitForWebAppTableWithHeading(serialized_origin, kDocsAppName));
  std::optional<base::DictValue> after_first_install =
      GetWebAppTableData(serialized_origin);
  ASSERT_TRUE(after_first_install.has_value());
  EXPECT_THAT(after_first_install->FindString("name"),
              testing::Pointee(testing::Eq(kDocsAppName)));
  EXPECT_THAT(after_first_install->FindString("headerText"),
              testing::Pointee(testing::Eq(kDocsAppName)));
  EXPECT_EQ(after_first_install->FindBool("idHidden"), false);
  EXPECT_THAT(after_first_install->FindString("idText"),
              testing::Pointee(testing::Eq(serialized_origin)));

  // 3. Install a second subpath PWA (Sheets) on the same origin. Both apps now
  // have their own section on chrome://policy with `serialized_origin` as their
  // secondary ID row.
  web_app::test::InstallDummyWebApp(profile(), kSheetsAppName, sheets_url);

  EXPECT_TRUE(WaitForWebAppTableWithHeading(serialized_origin, kDocsAppName));
  EXPECT_TRUE(WaitForWebAppTableWithHeading(serialized_origin, kSheetsAppName));
}

IN_PROC_BROWSER_TEST_P(
    WebAppManagedConfigurationPolicyUITest,
    IwaManagedConfigurationTableRemovedWhenConfigurationCleared) {
  web_app::IsolatedWebAppUrlInfo url_info = InstallTestIwa();
  const std::string serialized_origin = url_info.origin().Serialize();
  SetWebAppManagedConfiguration(url_info.origin());

  ASSERT_TRUE(
      content::NavigateToURL(web_contents(), GURL(chrome::kChromeUIPolicyURL)));

  EXPECT_TRUE(WaitForWebAppTable(serialized_origin));

  ClearWebAppManagedConfiguration();

  EXPECT_TRUE(WaitForWebAppTableGone(serialized_origin));
}

IN_PROC_BROWSER_TEST_P(
    WebAppManagedConfigurationPolicyUITest,
    IwaManagedConfigurationTableSurfacedWhenInstalledAfterConfigurationSet) {
  std::unique_ptr<web_app::ScopedBundledIsolatedWebApp> bundle =
      web_app::IsolatedWebAppBuilder(
          web_app::ManifestBuilder().SetName(kTestIwaAppName))
          .BuildBundle();
  web_app::IsolatedWebAppUrlInfo url_info =
      web_app::IsolatedWebAppUrlInfo::CreateFromSignedWebBundleId(
          bundle->web_bundle_id());
  const std::string serialized_origin = url_info.origin().Serialize();

  SetWebAppManagedConfiguration(url_info.origin());

  ASSERT_TRUE(
      content::NavigateToURL(web_contents(), GURL(chrome::kChromeUIPolicyURL)));

  // Before installation, the section is visible with the origin rendered as the
  // heading, while dataModel.name is empty and the secondary ID row is hidden.
  EXPECT_TRUE(
      WaitForWebAppTableWithHeading(serialized_origin, serialized_origin));
  std::optional<base::DictValue> before_install =
      GetWebAppTableData(serialized_origin);
  ASSERT_TRUE(before_install.has_value());
  EXPECT_THAT(before_install->FindString("name"),
              testing::Pointee(testing::Eq("")));
  EXPECT_THAT(before_install->FindString("headerText"),
              testing::Pointee(testing::Eq(serialized_origin)));
  EXPECT_EQ(before_install->FindBool("idHidden"), true);

  bundle->InstallChecked(profile());

  // After installation, the heading updates to the app name and the origin
  // appears in the secondary ID row.
  EXPECT_TRUE(
      WaitForWebAppTableWithHeading(serialized_origin, kTestIwaAppName));
  std::optional<base::DictValue> after_install =
      GetWebAppTableData(serialized_origin);
  ASSERT_TRUE(after_install.has_value());
  EXPECT_THAT(after_install->FindString("name"),
              testing::Pointee(testing::Eq(kTestIwaAppName)));
  EXPECT_THAT(after_install->FindString("headerText"),
              testing::Pointee(testing::Eq(kTestIwaAppName)));
  EXPECT_EQ(after_install->FindBool("idHidden"), false);
  EXPECT_THAT(after_install->FindString("idText"),
              testing::Pointee(testing::Eq(serialized_origin)));
}

IN_PROC_BROWSER_TEST_P(
    WebAppManagedConfigurationPolicyUITest,
    IwaManagedConfigurationTableHeadingUpdatedWhenAppUninstalled) {
  web_app::IsolatedWebAppUrlInfo url_info = InstallTestIwa();
  const std::string serialized_origin = url_info.origin().Serialize();
  SetWebAppManagedConfiguration(url_info.origin());

  ASSERT_TRUE(
      content::NavigateToURL(web_contents(), GURL(chrome::kChromeUIPolicyURL)));

  EXPECT_TRUE(
      WaitForWebAppTableWithHeading(serialized_origin, kTestIwaAppName));

  web_app::test::UninstallWebApp(profile(), url_info.app_id());

  // After uninstallation, the table remains visible with the origin rendered as
  // the heading and the secondary ID row hidden.
  EXPECT_TRUE(
      WaitForWebAppTableWithHeading(serialized_origin, serialized_origin));
  std::optional<base::DictValue> after_uninstall =
      GetWebAppTableData(serialized_origin);
  ASSERT_TRUE(after_uninstall.has_value());
  EXPECT_THAT(after_uninstall->FindString("name"),
              testing::Pointee(testing::Eq("")));
  EXPECT_THAT(after_uninstall->FindString("headerText"),
              testing::Pointee(testing::Eq(serialized_origin)));
  EXPECT_EQ(after_uninstall->FindBool("idHidden"), true);
}

#if !BUILDFLAG(IS_CHROMEOS)
constexpr char kCheckBannerJs[] =
    "(() => {"
    "  const app = document.querySelector('policy-app');"
    "  return !!app && "
    "!!app.shadowRoot.querySelector('#command-line-arguments-warning');"
    "})();";

constexpr char kGetCommandLineArgsJs[] =
    "(() => {"
    "  const app = document.querySelector('policy-app');"
    "  const el = app && "
    "app.shadowRoot.querySelector('#command-line-arguments');"
    "  return el ? el.textContent : '';"
    "})();";

IN_PROC_BROWSER_TEST_F(PolicyUITestBase, NoWarningWithoutCommandLineArguments) {
  base::CommandLine empty_command_line(
      base::FilePath(FILE_PATH_LITERAL("chrome")));
  enterprise_reporting::ScopedInitialCommandLine override_cli(
      &empty_command_line);

  ASSERT_TRUE(
      content::NavigateToURL(web_contents(), GURL(chrome::kChromeUIPolicyURL)));

  EXPECT_EQ(false, content::EvalJs(web_contents(), kCheckBannerJs));
}

IN_PROC_BROWSER_TEST_F(PolicyUITestBase, ShowsWarningWithCommandLineArguments) {
  base::CommandLine custom_command_line(
      base::FilePath(FILE_PATH_LITERAL("chrome")));
  custom_command_line.AppendSwitch("test-custom-argument");
  enterprise_reporting::ScopedInitialCommandLine override_cli(
      &custom_command_line);

  ASSERT_TRUE(
      content::NavigateToURL(web_contents(), GURL(chrome::kChromeUIPolicyURL)));

  EXPECT_EQ(true, content::EvalJs(web_contents(), kCheckBannerJs));
  EXPECT_THAT(
      content::EvalJs(web_contents(), kGetCommandLineArgsJs).ExtractString(),
      testing::HasSubstr("test-custom-argument"));
}

IN_PROC_BROWSER_TEST_F(PolicyUITestBase,
                       NoWarningWithIgnoredCommandLineArguments) {
  base::CommandLine custom_command_line(
      base::FilePath(FILE_PATH_LITERAL("chrome")));
  custom_command_line.AppendSwitchASCII(switches::kProfileDirectory, "Default");
  enterprise_reporting::ScopedInitialCommandLine override_cli(
      &custom_command_line);

  ASSERT_TRUE(
      content::NavigateToURL(web_contents(), GURL(chrome::kChromeUIPolicyURL)));

  EXPECT_EQ(false, content::EvalJs(web_contents(), kCheckBannerJs));
}

IN_PROC_BROWSER_TEST_F(PolicyUITestBase,
                       ShowsWarningWithCustomAndIgnoredCommandLineArguments) {
  base::CommandLine custom_command_line(
      base::FilePath(FILE_PATH_LITERAL("chrome")));
  // kProfileDirectory is in the ignore list.
  custom_command_line.AppendSwitchASCII(switches::kProfileDirectory, "Default");
  custom_command_line.AppendSwitch("test-custom-argument");
  enterprise_reporting::ScopedInitialCommandLine override_cli(
      &custom_command_line);

  ASSERT_TRUE(
      content::NavigateToURL(web_contents(), GURL(chrome::kChromeUIPolicyURL)));

  EXPECT_EQ(true, content::EvalJs(web_contents(), kCheckBannerJs));

  // Ignored switch must not appear.
  EXPECT_THAT(
      content::EvalJs(web_contents(), kGetCommandLineArgsJs).ExtractString(),
      testing::Not(testing::HasSubstr(switches::kProfileDirectory)));
  EXPECT_THAT(
      content::EvalJs(web_contents(), kGetCommandLineArgsJs).ExtractString(),
      testing::HasSubstr("test-custom-argument"));
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

namespace {

[[nodiscard]] bool WaitForSmallScreenMediaQuery(
    content::WebContents* web_contents,
    bool expected_matches) {
  return content::EvalJs(web_contents,
                         content::JsReplace("waitForSmallScreenMediaQuery($1)",
                                            expected_matches)) == true;
}

}  // namespace

IN_PROC_BROWSER_TEST_P(PolicyUITest,
                       SmallScreenDefaultValueColumnAndManualOverride) {
  SetHomepageAndUrlBlocklistPolicies(provider_);

  // Start at a narrow viewport (`<= 768px`) to verify that `value` is the only
  // optional column shown by default and hidden columns appear on expand.
  ui_test_utils::SetAndWaitForBounds(*browser(), gfx::Rect(0, 0, 600, 700));
  ASSERT_TRUE(
      content::NavigateToURL(web_contents(), GURL(chrome::kChromeUIPolicyURL)));
  {
    SCOPED_TRACE("waiting for small-screen policy table");
    ASSERT_TRUE(WaitForChromePolicyTableReady(web_contents()));
    ASSERT_TRUE(WaitForSmallScreenMediaQuery(web_contents(),
                                             /*expected_matches=*/true));
  }

  EXPECT_THAT(EvalStringVec(web_contents(), "getVisibleHeaders()"),
              ElementsAre("name", "value"));
  EXPECT_THAT(
      EvalStringVec(web_contents(), "getVisibleCells('HomepageLocation')"),
      ElementsAre("name", "value", "toggle"));

  ASSERT_TRUE(
      TogglePolicyRowExpanded(web_contents(), policy::key::kHomepageLocation));
  EXPECT_THAT(
      EvalStringVec(web_contents(), "getVisibleDetailRows('HomepageLocation')"),
      ElementsAre("value", "source", "scope", "level", "messages"));
  EXPECT_EQ(
      content::EvalJs(web_contents(),
                      "getPolicyDetailRowValue('HomepageLocation', 'source')"),
      "Cloud");

  // Widen past `768px` before any manual column toggle to verify that all
  // optional columns automatically appear and are not duplicated in detail
  // rows.
  ui_test_utils::SetAndWaitForBounds(*browser(), gfx::Rect(0, 0, 1024, 700));
  {
    SCOPED_TRACE("waiting for desktop-width media query");
    ASSERT_TRUE(WaitForSmallScreenMediaQuery(web_contents(),
                                             /*expected_matches=*/false));
  }
  EXPECT_THAT(
      EvalStringVec(web_contents(), "getVisibleHeaders()"),
      ElementsAre("name", "value", "source", "scope", "level", "status"));
  EXPECT_THAT(
      EvalStringVec(web_contents(), "getVisibleDetailRows('HomepageLocation')"),
      ElementsAre("value"));

  // Manually customize columns (`value` + `source`), then shrink back to
  // `<= 768px` to verify the manual selection overrides the viewport default.
  for (std::string_view col : {"scope", "level", "status"}) {
    ASSERT_TRUE(SetColumnCheckbox(web_contents(), col, false));
  }
  ui_test_utils::SetAndWaitForBounds(*browser(), gfx::Rect(0, 0, 600, 700));
  {
    SCOPED_TRACE("waiting for small-screen resize after manual override");
    ASSERT_TRUE(WaitForSmallScreenMediaQuery(web_contents(),
                                             /*expected_matches=*/true));
  }
  EXPECT_THAT(EvalStringVec(web_contents(), "getVisibleHeaders()"),
              ElementsAre("name", "value", "source"));

  // Reloading at `<= 768px` resets the ephemeral manual override back to the
  // narrow-viewport default (`value` only).
  ASSERT_TRUE(
      content::NavigateToURL(web_contents(), GURL(chrome::kChromeUIPolicyURL)));
  {
    SCOPED_TRACE("waiting for reloaded small-screen policy table");
    ASSERT_TRUE(WaitForChromePolicyTableReady(web_contents()));
    ASSERT_TRUE(WaitForSmallScreenMediaQuery(web_contents(),
                                             /*expected_matches=*/true));
  }
  EXPECT_THAT(EvalStringVec(web_contents(), "getVisibleHeaders()"),
              ElementsAre("name", "value"));
}

#endif  // !BUILDFLAG(IS_ANDROID)
