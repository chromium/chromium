// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/updater/policy/service.h"

#include <stddef.h>

#include <algorithm>
#include <array>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/files/file_util.h"
#include "base/json/json_string_value_serializer.h"
#include "base/json/values_util.h"
#include "base/memory/scoped_refptr.h"
#include "base/process/launch.h"
#include "base/process/process.h"
#include "base/test/task_environment.h"
#include "base/test/test_timeouts.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/enterprise_companion/global_constants.h"
#include "chrome/updater/constants.h"
#include "chrome/updater/external_constants.h"
#include "chrome/updater/external_constants_builder.h"
#include "chrome/updater/external_constants_override.h"
#include "chrome/updater/policy/dm_policy_manager.h"
#include "chrome/updater/policy/manager.h"
#include "chrome/updater/policy/platform_policy_manager.h"
#include "chrome/updater/policy/policy_manager.h"
#include "chrome/updater/protos/omaha_settings.pb.h"
#include "chrome/updater/test/integration_tests_impl.h"
#include "chrome/updater/test/test_scope.h"
#include "chrome/updater/test/unit_test_util.h"
#include "chrome/updater/updater_branding.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/strings/str_format.h"

#if BUILDFLAG(IS_WIN)
#include "base/test/test_reg_util_win.h"
#include "chrome/updater/util/win_util.h"
#include "chrome/updater/win/win_constants.h"
#elif BUILDFLAG(IS_MAC)
#include <CoreFoundation/CoreFoundation.h>
#include <errno.h>
#include <signal.h>
#include <stdint.h>
#include <unistd.h>

#include <string_view>

#include "base/apple/scoped_cftyperef.h"
#include "base/command_line.h"
#include "base/files/scoped_temp_file.h"
#include "base/logging.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/test/multiprocess_test.h"
#include "base/threading/platform_thread.h"
#include "chrome/updater/util/mac_util.h"
#include "testing/multiprocess_func_list.h"
#endif

namespace updater {

namespace {

#if BUILDFLAG(IS_WIN)
constexpr char kGlobalPolicyKey[] = "";
#else
constexpr char kGlobalPolicyKey[] = "global";
#endif

#if BUILDFLAG(IS_MAC)
constexpr char kPolicyFilePathSwitch[] = "policy-file-path";
constexpr char kPolicySourcesOutputSwitch[] = "policy-sources-output";
constexpr char kWithDmPolicySwitch[] = "with-dm-policy";

// Exit codes returned by `PolicyManagersCheckManagedPreferences`.
enum class ManagedPreferencesCheckResult : int {
  kMatched = 0,
  kFatalError = 1,
  kSynchronizeFailed = 2,
  kAppSynchronizeFailed = 3,
  kValueNull = 4,
  kValueNotDictionary = 5,
  kValueNotForced = 6,
  kValueStale = 7,
};

std::string DescribeManagedPreferencesCheckResult(int exit_code) {
  switch (exit_code) {
    case std::to_underlying(ManagedPreferencesCheckResult::kMatched):
      return "matched";
    case std::to_underlying(ManagedPreferencesCheckResult::kFatalError):
      return "fatal error in child process";
    case std::to_underlying(ManagedPreferencesCheckResult::kSynchronizeFailed):
      return "CFPreferencesSynchronize failed";
    case std::to_underlying(
        ManagedPreferencesCheckResult::kAppSynchronizeFailed):
      return "CFPreferencesAppSynchronize failed";
    case std::to_underlying(ManagedPreferencesCheckResult::kValueNull):
      return "CFPreferencesCopyAppValue returned null";
    case std::to_underlying(ManagedPreferencesCheckResult::kValueNotDictionary):
      return "CFPreferencesCopyAppValue did not return dictionary";
    case std::to_underlying(ManagedPreferencesCheckResult::kValueNotForced):
      return "CFPreferencesAppValueIsForced returned false";
    case std::to_underlying(ManagedPreferencesCheckResult::kValueStale):
      return "CFPreferencesCopyAppValue returned stale policies";
    default:
      return base::StrCat(
          {"unexpected child exit code ", base::NumberToString(exit_code)});
  }
}

bool IsRetryableManagedPreferencesCheckResult(int exit_code) {
  switch (exit_code) {
    case std::to_underlying(ManagedPreferencesCheckResult::kSynchronizeFailed):
    case std::to_underlying(
        ManagedPreferencesCheckResult::kAppSynchronizeFailed):
    case std::to_underlying(ManagedPreferencesCheckResult::kValueNull):
    case std::to_underlying(ManagedPreferencesCheckResult::kValueNotDictionary):
    case std::to_underlying(ManagedPreferencesCheckResult::kValueNotForced):
    case std::to_underlying(ManagedPreferencesCheckResult::kValueStale):
      return true;
    default:
      return false;
  }
}
#endif

using ::testing::ElementsAre;
using ::testing::Optional;
using ::testing::PrintToString;
using ::testing::ValuesIn;

MATCHER_P2(PolicyEntry,
           source,
           policy,
           "is a policy entry with source " + PrintToString(source) +
               " and policy value " + PrintToString(policy)) {
  if (arg.source != source) {
    *result_listener << "whose source is " << PrintToString(arg.source)
                     << " (expected " << PrintToString(source) << ")";
    return false;
  }
  if (arg.policy != policy) {
    *result_listener << "whose policy value is " << PrintToString(arg.policy)
                     << " (expected " << PrintToString(policy) << ")";
    return false;
  }
  return true;
}

std::vector<std::string> ReadPolicyManagerSources(bool with_dm_policy) {
  PolicyService::PolicyManagers managers(CreateExternalConstants());
  if (with_dm_policy) {
    auto omaha_settings =
        std::make_unique<::wireless_android_enterprise_devicemanagement::
                             OmahaSettingsClientProto>();
    managers.ResetDeviceManagementManager(
        base::MakeRefCounted<DMPolicyManager>(*omaha_settings, true));
  } else {
    managers.ResetDeviceManagementManager({});
  }
  return base::ToVector(managers.managers(), &PolicyManagerInterface::source);
}

}  // namespace

using PolicyManagers = std::vector<scoped_refptr<PolicyManagerInterface>>;

void PolicyService::SetManagersForTesting(updater::PolicyManagers managers) {
  policy_managers_->SetManagersForTesting(std::move(managers));
}

// The Policy Manager Interface is implemented by policy managers such as Group
// Policy and Device Management.
class FakePolicyManager : public PolicyManagerInterface {
 public:
  FakePolicyManager(bool has_active_device_policies, const std::string& source)
      : has_active_device_policies_(has_active_device_policies),
        source_(source) {}

  std::string source() const override { return source_; }

  bool HasActiveDevicePolicies() const override {
    return has_active_device_policies_;
  }

  void SetCloudPolicyOverridesPlatformPolicy(
      bool cloud_policy_overrides_platform_policy) {
    cloud_policy_overrides_platform_policy_ =
        cloud_policy_overrides_platform_policy;
  }

  std::optional<bool> CloudPolicyOverridesPlatformPolicy() const override {
    return cloud_policy_overrides_platform_policy_;
  }

  std::optional<base::TimeDelta> GetLastCheckPeriod() const override {
    return std::nullopt;
  }

  std::optional<UpdatesSuppressedTimes> GetUpdatesSuppressedTimes()
      const override {
    return suppressed_times_;
  }

  void SetUpdatesSuppressedTimes(
      const UpdatesSuppressedTimes& suppressed_times) {
    suppressed_times_ = suppressed_times;
  }

  std::optional<std::string> GetDownloadPreference() const override {
    return download_preference_.empty()
               ? std::nullopt
               : std::make_optional(download_preference_);
  }

  void SetDownloadPreference(const std::string& preference) {
    download_preference_ = preference;
  }

  std::optional<int> GetPackageCacheSizeLimitMBytes() const override {
    return cache_size_limit_;
  }

  void SetPackageCacheSizeLimitMBytes(int size_limit) {
    cache_size_limit_ = std::make_optional(size_limit);
  }

  std::optional<int> GetPackageCacheExpirationTimeDays() const override {
    return cache_expiration_time_;
  }

  void SetPackageCacheExpirationTimeDays(int expiration_time) {
    cache_expiration_time_ = std::make_optional(expiration_time);
  }

  void SetInstallPolicy(const std::string& app_id, int install_policy) {
    install_policies_[app_id] = install_policy;
  }

  std::optional<int> GetEffectivePolicyForAppInstalls(
      const std::string& app_id) const override {
    auto value = install_policies_.find(app_id);
    return value == install_policies_.end() ? std::nullopt
                                            : std::make_optional(value->second);
  }

  std::optional<int> GetEffectivePolicyForAppUpdates(
      const std::string& app_id) const override {
    auto value = update_policies_.find(app_id);
    return value == update_policies_.end() ? std::nullopt
                                           : std::make_optional(value->second);
  }

  void SetUpdatePolicy(const std::string& app_id, int update_policy) {
    update_policies_[app_id] = update_policy;
  }

  std::optional<std::string> GetProxyMode() const override {
    return proxy_mode_.empty() ? std::nullopt : std::make_optional(proxy_mode_);
  }

  void SetProxyMode(const std::string& proxy_mode) { proxy_mode_ = proxy_mode; }

  std::optional<std::string> GetProxyPacUrl() const override {
    return proxy_pac_url_.empty() ? std::nullopt
                                  : std::make_optional(proxy_pac_url_);
  }

  void SetProxyPacUrl(const std::string& proxy_pac_url) {
    proxy_pac_url_ = proxy_pac_url;
  }

  std::optional<std::string> GetProxyServer() const override {
    return proxy_server_.empty() ? std::nullopt
                                 : std::make_optional(proxy_server_);
  }

  void SetProxyServer(const std::string& proxy_server) {
    proxy_server_ = proxy_server;
  }

  std::optional<bool> IsRollbackToTargetVersionAllowed(
      const std::string& app_id) const override {
    return std::nullopt;
  }

  std::optional<std::string> GetTargetChannel(
      const std::string& app_id) const override {
    auto value = channels_.find(app_id);
    return value == channels_.end() ? std::nullopt
                                    : std::make_optional(value->second);
  }

  void SetChannel(const std::string& app_id, std::string channel) {
    channels_[app_id] = std::move(channel);
  }

  std::optional<std::string> GetTargetVersionPrefix(
      const std::string& app_id) const override {
    auto value = target_version_prefixes_.find(app_id);
    return value == target_version_prefixes_.end()
               ? std::nullopt
               : std::make_optional(value->second);
  }

  void SetTargetVersionPrefix(const std::string& app_id,
                              std::string target_version_prefix) {
    target_version_prefixes_[app_id] = std::move(target_version_prefix);
  }

  std::optional<int> GetMajorVersionRolloutPolicy(
      const std::string& app_id) const override {
    auto value = major_version_rollout_policies_.find(app_id);
    return value == major_version_rollout_policies_.end()
               ? std::nullopt
               : std::make_optional(value->second);
  }

  void SetMajorVersionRolloutPolicy(const std::string& app_id, int policy) {
    major_version_rollout_policies_[app_id] = policy;
  }

  std::optional<int> GetMinorVersionRolloutPolicy(
      const std::string& app_id) const override {
    auto value = minor_version_rollout_policies_.find(app_id);
    return value == minor_version_rollout_policies_.end()
               ? std::nullopt
               : std::make_optional(value->second);
  }

  void SetMinorVersionRolloutPolicy(const std::string& app_id, int policy) {
    minor_version_rollout_policies_[app_id] = policy;
  }

  std::optional<std::vector<std::string>> GetForceInstallApps() const override {
    return std::nullopt;
  }

  std::optional<std::vector<std::string>> GetAppsWithPolicy() const override {
    std::set<std::string> apps_with_policy;
    std::ranges::transform(
        install_policies_,
        std::inserter(apps_with_policy, apps_with_policy.end()),
        [](const auto& kv) { return kv.first; });
    std::ranges::transform(
        update_policies_,
        std::inserter(apps_with_policy, apps_with_policy.end()),
        [](const auto& kv) { return kv.first; });
    std::ranges::transform(
        channels_, std::inserter(apps_with_policy, apps_with_policy.end()),
        [](const auto& kv) { return kv.first; });
    return base::ToVector(apps_with_policy);
  }

 private:
  ~FakePolicyManager() override = default;

  bool has_active_device_policies_;
  std::optional<bool> cloud_policy_overrides_platform_policy_;
  std::string source_;
  std::optional<UpdatesSuppressedTimes> suppressed_times_;
  std::optional<int> cache_size_limit_;
  std::optional<int> cache_expiration_time_;
  std::string download_preference_;
  std::string proxy_mode_;
  std::string proxy_server_;
  std::string proxy_pac_url_;
  std::map<std::string, int> install_policies_;
  std::map<std::string, int> update_policies_;
  std::map<std::string, std::string> channels_;
  std::map<std::string, std::string> target_version_prefixes_;
  std::map<std::string, int> major_version_rollout_policies_;
  std::map<std::string, int> minor_version_rollout_policies_;
};

class PolicyServiceTest : public ::testing::Test {
 protected:
  static scoped_refptr<PolicyService> CreatePolicyServiceForTesting(
      PolicyManagers managers) {
    auto policy_service = base::MakeRefCounted<PolicyService>(
        /*external_constants=*/nullptr,
        /*persisted_data=*/nullptr);
    policy_service->SetManagersForTesting(std::move(managers));
    return policy_service;
  }

  base::test::TaskEnvironment environment_;
};

TEST_F(PolicyServiceTest, DefaultPolicyValue) {
  auto policy_service =
      CreatePolicyServiceForTesting({GetDefaultValuesPolicyManager()});
  EXPECT_EQ(policy_service->source(), "Default");

  EXPECT_FALSE(policy_service->CloudPolicyOverridesPlatformPolicy());

  PolicyStatus<std::string> version_prefix =
      policy_service->GetTargetVersionPrefix("");
  EXPECT_FALSE(version_prefix);

  PolicyStatus<base::TimeDelta> last_check =
      policy_service->GetLastCheckPeriod();
  ASSERT_TRUE(last_check);
  EXPECT_EQ(last_check.policy(), base::Minutes(270));
  EXPECT_THAT(last_check.all_policies(),
              testing::ElementsAre(PolicyEntry("Default", base::Minutes(270))));

  PolicyStatus<int> app_installs =
      policy_service->GetPolicyForAppInstalls("test1");
  ASSERT_TRUE(app_installs);
  EXPECT_EQ(app_installs.policy(), 1);
  EXPECT_THAT(app_installs.all_policies(),
              testing::ElementsAre(PolicyEntry("Default", 1)));

  PolicyStatus<int> app_updates =
      policy_service->GetPolicyForAppUpdates("test1");
  ASSERT_TRUE(app_updates);
  EXPECT_EQ(app_updates.policy(), 1);
  EXPECT_THAT(app_updates.all_policies(),
              testing::ElementsAre(PolicyEntry("Default", 1)));

  PolicyStatus<bool> rollback_allowed =
      policy_service->IsRollbackToTargetVersionAllowed("test1");
  ASSERT_TRUE(rollback_allowed);
  EXPECT_EQ(rollback_allowed.policy(), false);
  EXPECT_THAT(rollback_allowed.all_policies(),
              testing::ElementsAre(PolicyEntry("Default", false)));

  PolicyStatus<int> major_version_rollout_policy =
      policy_service->GetMajorVersionRolloutPolicy("test1");
  EXPECT_FALSE(major_version_rollout_policy);

  PolicyStatus<int> minor_version_rollout_policy =
      policy_service->GetMinorVersionRolloutPolicy("test1");
  EXPECT_FALSE(minor_version_rollout_policy);
}

TEST_F(PolicyServiceTest, ValidatePolicyValues) {
  {
    auto manager = base::MakeRefCounted<FakePolicyManager>(true, "manager");
    manager->SetDownloadPreference("unknown-download-preferences");
    manager->SetProxyMode("random-value");

    auto policy_service = CreatePolicyServiceForTesting(
        {std::move(manager), GetDefaultValuesPolicyManager()});
    EXPECT_FALSE(policy_service->CloudPolicyOverridesPlatformPolicy());
    EXPECT_FALSE(policy_service->GetDownloadPreference());
    EXPECT_FALSE(policy_service->GetProxyMode());
  }

  {
    auto manager = base::MakeRefCounted<FakePolicyManager>(true, "manager");
    manager->SetCloudPolicyOverridesPlatformPolicy(false);
    manager->SetDownloadPreference("cacheable");
    manager->SetProxyMode("auto_detect");

    auto policy_service = CreatePolicyServiceForTesting(
        {std::move(manager), GetDefaultValuesPolicyManager()});
    EXPECT_TRUE(policy_service->CloudPolicyOverridesPlatformPolicy());
    EXPECT_FALSE(policy_service->CloudPolicyOverridesPlatformPolicy().policy());
    EXPECT_TRUE(policy_service->GetDownloadPreference());
    EXPECT_EQ(policy_service->GetDownloadPreference().policy(), "cacheable");
    EXPECT_TRUE(policy_service->GetProxyMode());
    EXPECT_EQ(policy_service->GetProxyMode().policy(), "auto_detect");
  }
}

TEST_F(PolicyServiceTest, SinglePolicyManager) {
  auto manager = base::MakeRefCounted<FakePolicyManager>(true, "test_source");
  manager->SetCloudPolicyOverridesPlatformPolicy(true);
  manager->SetChannel("app1", "test_channel");
  manager->SetUpdatePolicy("app2", 3);
  auto policy_service = CreatePolicyServiceForTesting({std::move(manager)});
  EXPECT_EQ(policy_service->source(), "test_source");

  EXPECT_TRUE(policy_service->CloudPolicyOverridesPlatformPolicy());
  EXPECT_TRUE(policy_service->CloudPolicyOverridesPlatformPolicy().policy());
  PolicyStatus<std::string> app1_channel =
      policy_service->GetTargetChannel("app1");
  ASSERT_TRUE(app1_channel);
  EXPECT_EQ(app1_channel.policy(), "test_channel");
  EXPECT_EQ(app1_channel.conflict_policy(), std::nullopt);
  EXPECT_THAT(app1_channel.all_policies(),
              ElementsAre(PolicyEntry("test_source", "test_channel")));

  PolicyStatus<std::string> app2_channel =
      policy_service->GetTargetChannel("app2");
  EXPECT_FALSE(app2_channel);
  EXPECT_EQ(app2_channel.conflict_policy(), std::nullopt);
  EXPECT_TRUE(app2_channel.all_policies().empty());

  PolicyStatus<int> app1_update_status =
      policy_service->GetPolicyForAppUpdates("app1");
  EXPECT_FALSE(app1_update_status);
  EXPECT_EQ(app1_update_status.conflict_policy(), std::nullopt);
  EXPECT_TRUE(app1_update_status.all_policies().empty());

  PolicyStatus<int> app2_update_status =
      policy_service->GetPolicyForAppUpdates("app2");
  EXPECT_TRUE(app2_update_status);
  EXPECT_EQ(app2_update_status.policy(), 3);
  EXPECT_EQ(app2_update_status.conflict_policy(), std::nullopt);
  EXPECT_THAT(app2_update_status.all_policies(),
              ElementsAre(PolicyEntry("test_source", 3)));
}

TEST_F(PolicyServiceTest, VersionRolloutPolicies) {
  auto manager = base::MakeRefCounted<FakePolicyManager>(true, "test_source");
  manager->SetMajorVersionRolloutPolicy("app1", 1);
  manager->SetMinorVersionRolloutPolicy("app1", 2);
  auto policy_service = CreatePolicyServiceForTesting({std::move(manager)});

  PolicyStatus<int> major_policy =
      policy_service->GetMajorVersionRolloutPolicy("app1");
  ASSERT_TRUE(major_policy);
  EXPECT_EQ(major_policy.policy(), 1);

  PolicyStatus<int> minor_policy =
      policy_service->GetMinorVersionRolloutPolicy("app1");
  ASSERT_TRUE(minor_policy);
  EXPECT_EQ(minor_policy.policy(), 2);
}

// Tests that `PolicyService` ignores rollout policies other than the
// `kPolicyRollout*` values. A valid policy from another manager applies, with
// no conflict, and `kPolicyRolloutDefault` (0) remains an active value.
TEST_F(PolicyServiceTest, VersionRolloutPoliciesIgnoreInvalid) {
  static constexpr auto kInvalidValues = std::to_array<int>({
      std::numeric_limits<int>::min(),
      kPolicyNotSet,
      kPolicyRolloutFast + 1,
      std::numeric_limits<int>::max(),
  });
  auto valid_manager = base::MakeRefCounted<FakePolicyManager>(
      /*has_active_device_policies=*/true, "valid_source");
  valid_manager->SetMajorVersionRolloutPolicy("app1", kPolicyRolloutSlow);
  valid_manager->SetMinorVersionRolloutPolicy("app1", kPolicyRolloutFast);

  for (int invalid : kInvalidValues) {
    SCOPED_TRACE(invalid);
    auto invalid_manager = base::MakeRefCounted<FakePolicyManager>(
        /*has_active_device_policies=*/true, "invalid_source");
    invalid_manager->SetMajorVersionRolloutPolicy("app1", invalid);
    invalid_manager->SetMinorVersionRolloutPolicy("app1", invalid);

    // The invalid policies alone don't apply.
    scoped_refptr<PolicyService> policy_service =
        CreatePolicyServiceForTesting({invalid_manager});
    PolicyStatus<int> major_policy =
        policy_service->GetMajorVersionRolloutPolicy("app1");
    PolicyStatus<int> minor_policy =
        policy_service->GetMinorVersionRolloutPolicy("app1");
    EXPECT_FALSE(major_policy);
    EXPECT_TRUE(major_policy.all_policies().empty());
    EXPECT_FALSE(minor_policy);
    EXPECT_TRUE(minor_policy.all_policies().empty());

    // Valid policies apply in either priority order without conflict.
    const auto expect_valid = [](const PolicyStatus<int>& status,
                                 int expected) {
      EXPECT_THAT(status.effective_policy(),
                  Optional(PolicyEntry("valid_source", expected)));
      EXPECT_FALSE(status.conflict_policy());
      EXPECT_THAT(status.all_policies(),
                  ElementsAre(PolicyEntry("valid_source", expected)));
    };
    for (PolicyManagers& managers :
         std::to_array({PolicyManagers{invalid_manager, valid_manager},
                        PolicyManagers{valid_manager, invalid_manager}})) {
      policy_service = CreatePolicyServiceForTesting(std::move(managers));
      expect_valid(policy_service->GetMajorVersionRolloutPolicy("app1"),
                   kPolicyRolloutSlow);
      expect_valid(policy_service->GetMinorVersionRolloutPolicy("app1"),
                   kPolicyRolloutFast);
    }
  }

  // `kPolicyRolloutDefault` (0) is valid and overrides a lower-priority value.
  auto default_rollout_manager = base::MakeRefCounted<FakePolicyManager>(
      /*has_active_device_policies=*/true, "default_source");
  default_rollout_manager->SetMajorVersionRolloutPolicy("app1",
                                                        kPolicyRolloutDefault);
  default_rollout_manager->SetMinorVersionRolloutPolicy("app1",
                                                        kPolicyRolloutDefault);
  auto fast_rollout_manager = base::MakeRefCounted<FakePolicyManager>(
      /*has_active_device_policies=*/true, "fast_source");
  fast_rollout_manager->SetMajorVersionRolloutPolicy("app1",
                                                     kPolicyRolloutFast);
  fast_rollout_manager->SetMinorVersionRolloutPolicy("app1",
                                                     kPolicyRolloutFast);

  scoped_refptr<PolicyService> policy_service =
      CreatePolicyServiceForTesting({default_rollout_manager});
  EXPECT_THAT(
      policy_service->GetMajorVersionRolloutPolicy("app1").effective_policy(),
      Optional(PolicyEntry("default_source", kPolicyRolloutDefault)));
  EXPECT_THAT(
      policy_service->GetMinorVersionRolloutPolicy("app1").effective_policy(),
      Optional(PolicyEntry("default_source", kPolicyRolloutDefault)));

  policy_service = CreatePolicyServiceForTesting(
      {default_rollout_manager, fast_rollout_manager});
  for (const PolicyStatus<int>& status :
       {policy_service->GetMajorVersionRolloutPolicy("app1"),
        policy_service->GetMinorVersionRolloutPolicy("app1")}) {
    EXPECT_THAT(status.effective_policy(),
                Optional(PolicyEntry("default_source", kPolicyRolloutDefault)));
    EXPECT_THAT(status.conflict_policy(),
                Optional(PolicyEntry("fast_source", kPolicyRolloutFast)));
    EXPECT_THAT(
        status.all_policies(),
        ElementsAre(PolicyEntry("default_source", kPolicyRolloutDefault),
                    PolicyEntry("fast_source", kPolicyRolloutFast)));
  }
}

TEST_F(PolicyServiceTest, MultiplePolicyManagers) {
  PolicyManagers managers;

  auto manager = base::MakeRefCounted<FakePolicyManager>(true, "Group Policy");
  manager->SetCloudPolicyOverridesPlatformPolicy(false);
  UpdatesSuppressedTimes updates_suppressed_times = {
      .start_hour_ = 5, .start_minute_ = 10, .duration_minute_ = 30};
  manager->SetUpdatesSuppressedTimes(updates_suppressed_times);
  manager->SetPackageCacheSizeLimitMBytes(1000);
  manager->SetInstallPolicy("app1", 0);
  manager->SetChannel("app1", "channel_gp");
  manager->SetUpdatePolicy("app2", 1);
  manager->SetUpdatePolicy(enterprise_companion::kCompanionAppId, 0);
  managers.push_back(std::move(manager));

  manager = base::MakeRefCounted<FakePolicyManager>(true, "Device Management");
  manager->SetUpdatesSuppressedTimes(updates_suppressed_times);
  manager->SetPackageCacheExpirationTimeDays(60);
  manager->SetInstallPolicy("app1", 1);
  manager->SetChannel("app1", "channel_dm");
  manager->SetUpdatePolicy("app1", 3);
  managers.push_back(std::move(manager));

  manager = base::MakeRefCounted<FakePolicyManager>(true, "DictValuePolicy");
  manager->SetProxyMode("direct");
  manager->SetProxyPacUrl("url://proxyurl");
  manager->SetProxyServer("test-server");
  manager->SetDownloadPreference("cacheable");
  updates_suppressed_times = {
      .start_hour_ = 1, .start_minute_ = 1, .duration_minute_ = 20};
  manager->SetInstallPolicy(enterprise_companion::kCompanionAppId, 0);
  manager->SetUpdatesSuppressedTimes(updates_suppressed_times);
  manager->SetChannel("app1", "channel_DictValuePolicy");
  manager->SetTargetVersionPrefix("app1", "103.3.");
  manager->SetUpdatePolicy("app1", 2);
  manager->SetInstallPolicy("app2", 2);
  managers.push_back(std::move(manager));

  // The default policy manager.
  managers.push_back(GetDefaultValuesPolicyManager());

  auto policy_service = CreatePolicyServiceForTesting(std::move(managers));
  EXPECT_EQ(policy_service->source(),
            "Group Policy;Device Management;DictValuePolicy;Default");

  EXPECT_TRUE(policy_service->CloudPolicyOverridesPlatformPolicy());
  EXPECT_FALSE(policy_service->CloudPolicyOverridesPlatformPolicy().policy());
  EXPECT_THAT(
      policy_service->GetPackageCacheSizeLimitMBytes().effective_policy(),
      Optional(PolicyEntry("Group Policy", 1000)));
  EXPECT_THAT(
      policy_service->GetPackageCacheExpirationTimeDays().effective_policy(),
      Optional(PolicyEntry("Device Management", 60)));
  EXPECT_THAT(policy_service->GetProxyMode().effective_policy(),
              Optional(PolicyEntry("DictValuePolicy", "direct")));
  EXPECT_THAT(policy_service->GetProxyPacUrl().effective_policy(),
              Optional(PolicyEntry("DictValuePolicy", "url://proxyurl")));
  EXPECT_THAT(policy_service->GetProxyServer().effective_policy(),
              Optional(PolicyEntry("DictValuePolicy", "test-server")));

  PolicyStatus<UpdatesSuppressedTimes> suppressed_time_status =
      policy_service->GetUpdatesSuppressedTimes();
  ASSERT_TRUE(suppressed_time_status);
  EXPECT_TRUE(suppressed_time_status.conflict_policy());
  EXPECT_THAT(
      suppressed_time_status.effective_policy(),
      Optional(PolicyEntry(
          "Group Policy",
          UpdatesSuppressedTimes{
              .start_hour_ = 5, .start_minute_ = 10, .duration_minute_ = 30})));

  PolicyStatus<std::string> channel_status =
      policy_service->GetTargetChannel("app1");
  ASSERT_TRUE(channel_status);
  EXPECT_THAT(channel_status.effective_policy(),
              Optional(PolicyEntry("Group Policy", "channel_gp")));
  EXPECT_THAT(channel_status.conflict_policy(),
              Optional(PolicyEntry("Device Management", "channel_dm")));
  EXPECT_EQ(channel_status.policy(), "channel_gp");
  EXPECT_THAT(
      channel_status.all_policies(),
      ElementsAre(PolicyEntry("Group Policy", "channel_gp"),
                  PolicyEntry("Device Management", "channel_dm"),
                  PolicyEntry("DictValuePolicy", "channel_DictValuePolicy")));

  PolicyStatus<int> companion_app_install_status =
      policy_service->GetPolicyForAppInstalls(
          enterprise_companion::kCompanionAppId);
  EXPECT_FALSE(companion_app_install_status)
      << "Companion app install cannot be disabled.";

  PolicyStatus<int> companion_app_update_status =
      policy_service->GetPolicyForAppUpdates(
          enterprise_companion::kCompanionAppId);
  EXPECT_FALSE(companion_app_update_status)
      << "Companion app update cannot be disabled.";

  PolicyStatus<int> app1_install_status =
      policy_service->GetPolicyForAppInstalls("app1");
  ASSERT_TRUE(app1_install_status);
  EXPECT_THAT(app1_install_status.effective_policy(),
              Optional(PolicyEntry("Group Policy", 0)));
  EXPECT_THAT(app1_install_status.conflict_policy(),
              Optional(PolicyEntry("Device Management", 1)));
  EXPECT_EQ(app1_install_status.policy(), 0);
  EXPECT_THAT(app1_install_status.all_policies(),
              ElementsAre(PolicyEntry("Group Policy", 0),
                          PolicyEntry("Device Management", 1),
                          PolicyEntry("Default", 1)));

  PolicyStatus<int> app1_update_status =
      policy_service->GetPolicyForAppUpdates("app1");
  ASSERT_TRUE(app1_update_status);
  EXPECT_THAT(app1_update_status.effective_policy(),
              Optional(PolicyEntry("Device Management", 3)));
  EXPECT_THAT(app1_update_status.conflict_policy(),
              Optional(PolicyEntry("DictValuePolicy", 2)));
  EXPECT_EQ(app1_update_status.policy(), 3);
  EXPECT_THAT(app1_update_status.all_policies(),
              ElementsAre(PolicyEntry("Device Management", 3),
                          PolicyEntry("DictValuePolicy", 2),
                          PolicyEntry("Default", 1)));

  PolicyStatus<int> app2_install_status =
      policy_service->GetPolicyForAppInstalls("app2");
  ASSERT_TRUE(app2_install_status);
  EXPECT_THAT(app2_install_status.effective_policy(),
              Optional(PolicyEntry("DictValuePolicy", 2)));
  EXPECT_THAT(app2_install_status.conflict_policy(),
              Optional(PolicyEntry("Default", 1)));
  EXPECT_EQ(app2_install_status.policy(), 2);
  EXPECT_THAT(app2_install_status.all_policies(),
              ElementsAre(PolicyEntry("DictValuePolicy", 2),
                          PolicyEntry("Default", 1)));

  PolicyStatus<int> app2_update_status =
      policy_service->GetPolicyForAppUpdates("app2");
  ASSERT_TRUE(app2_update_status);
  EXPECT_THAT(app2_update_status.effective_policy(),
              Optional(PolicyEntry("Group Policy", 1)));
  EXPECT_EQ(app2_update_status.policy(), 1);
  EXPECT_EQ(app2_update_status.conflict_policy(), std::nullopt);
  EXPECT_THAT(
      app2_update_status.all_policies(),
      ElementsAre(PolicyEntry("Group Policy", 1), PolicyEntry("Default", 1)));

  PolicyStatus<std::string> download_preference_status =
      policy_service->GetDownloadPreference();
  ASSERT_TRUE(download_preference_status);
  EXPECT_THAT(download_preference_status.effective_policy(),
              Optional(PolicyEntry("DictValuePolicy", "cacheable")));
  EXPECT_EQ(download_preference_status.conflict_policy(), std::nullopt);

  EXPECT_EQ(policy_service->GetAllPoliciesAsString(),
            absl::StrFormat(
                "{\n"
                "  CloudPolicyOverridesPlatformPolicy = false (Group Policy)\n"
                "  DownloadPreference = cacheable (DictValuePolicy)\n"
                "  LastCheckPeriod = 16200 s (Default)\n"
                "  PackageCacheExpires = 60 (Device Management)\n"
                "  PackageCacheSizeLimit = 1000 (Group Policy)\n"
                "  ProxyMode = direct (DictValuePolicy)\n"
                "  ProxyPacURL = url://proxyurl (DictValuePolicy)\n"
                "  ProxyServer = test-server (DictValuePolicy)\n"
                "  UpdatesSuppressed = 5, 10, 30 (Group Policy)\n"
                "  \"app1\": {\n"
                "    Install = 0 (Group Policy)\n"
                "    RollbackToTargetVersionAllowed = false (Default)\n"
                "    TargetChannel = channel_gp (Group Policy)\n"
                "    TargetVersionPrefix = 103.3. (DictValuePolicy)\n"
                "    Update = 3 (Device Management)\n"
                "  }\n"
                "  \"app2\": {\n"
                "    Install = 2 (DictValuePolicy)\n"
                "    RollbackToTargetVersionAllowed = false (Default)\n"
                "    Update = 1 (Group Policy)\n"
                "  }\n"
                "  \"%s\": {\n"
                "    \n"
                "  }\n"
                "}\n",
                enterprise_companion::kCompanionAppId));

  EXPECT_EQ(
      policy_service->GetAllPolicies(),
      base::DictValue()
          .Set("policiesByName",
               base::DictValue()
                   .Set("CloudPolicyOverridesPlatformPolicy",
                        base::DictValue()
                            .Set("valuesBySource",
                                 base::DictValue().Set("Group Policy", false))
                            .Set("prevailingSource", "Group Policy"))
                   .Set("LastCheckPeriod",
                        base::DictValue()
                            .Set("valuesBySource",
                                 base::DictValue().Set("Default",
                                                       base::TimeDeltaToValue(
                                                           base::Minutes(270))))
                            .Set("prevailingSource", "Default"))
                   .Set("UpdatesSuppressed",
                        base::DictValue()
                            .Set("valuesBySource",
                                 base::DictValue()
                                     .Set("Group Policy",
                                          base::DictValue()
                                              .Set("StartHour", 5)
                                              .Set("StartMinute", 10)
                                              .Set("Duration", 30))
                                     .Set("DictValuePolicy",
                                          base::DictValue()
                                              .Set("StartHour", 1)
                                              .Set("StartMinute", 1)
                                              .Set("Duration", 20))
                                     .Set("Device Management",
                                          base::DictValue()
                                              .Set("StartHour", 5)
                                              .Set("StartMinute", 10)
                                              .Set("Duration", 30)))
                            .Set("prevailingSource", "Group Policy"))
                   .Set("DownloadPreference",
                        base::DictValue()
                            .Set("valuesBySource",
                                 base::DictValue().Set("DictValuePolicy",
                                                       "cacheable"))
                            .Set("prevailingSource", "DictValuePolicy"))
                   .Set("PackageCacheSizeLimit",
                        base::DictValue()
                            .Set("valuesBySource",
                                 base::DictValue().Set("Group Policy", 1000))
                            .Set("prevailingSource", "Group Policy"))
                   .Set("PackageCacheExpires",
                        base::DictValue()
                            .Set("valuesBySource",
                                 base::DictValue().Set("Device Management", 60))
                            .Set("prevailingSource", "Device Management"))
                   .Set("ProxyMode",
                        base::DictValue()
                            .Set("valuesBySource",
                                 base::DictValue().Set("DictValuePolicy",
                                                       "direct"))
                            .Set("prevailingSource", "DictValuePolicy"))
                   .Set("ProxyPacURL",
                        base::DictValue()
                            .Set("valuesBySource",
                                 base::DictValue().Set("DictValuePolicy",
                                                       "url://proxyurl"))
                            .Set("prevailingSource", "DictValuePolicy"))
                   .Set("ProxyServer",
                        base::DictValue()
                            .Set("valuesBySource",
                                 base::DictValue().Set("DictValuePolicy",
                                                       "test-server"))
                            .Set("prevailingSource", "DictValuePolicy")))
          .Set(
              "policiesByAppId",
              base::DictValue()
                  .Set(
                      "app1",
                      base::DictValue()
                          .Set("Install",
                               base::DictValue()
                                   .Set("valuesBySource",
                                        base::DictValue()
                                            .Set("Group Policy", 0)
                                            .Set("Device Management", 1)
                                            .Set("Default", 1))
                                   .Set("prevailingSource", "Group Policy"))
                          .Set(
                              "Update",
                              base::DictValue()
                                  .Set("valuesBySource",
                                       base::DictValue()
                                           .Set("Device Management", 3)
                                           .Set("DictValuePolicy", 2)
                                           .Set("Default", 1))
                                  .Set("prevailingSource", "Device Management"))
                          .Set("TargetChannel",
                               base::DictValue()
                                   .Set("valuesBySource",
                                        base::DictValue()
                                            .Set("Group Policy", "channel_gp")
                                            .Set("Device Management",
                                                 "channel_dm")
                                            .Set("DictValuePolicy",
                                                 "channel_DictValuePolicy"))
                                   .Set("prevailingSource", "Group Policy"))
                          .Set("TargetVersionPrefix",
                               base::DictValue()
                                   .Set("valuesBySource",
                                        base::DictValue().Set("DictValuePolicy",
                                                              "103.3."))
                                   .Set("prevailingSource", "DictValuePolicy"))
                          .Set("RollbackToTargetVersionAllowed",
                               base::DictValue()
                                   .Set("valuesBySource",
                                        base::DictValue().Set("Default", false))
                                   .Set("prevailingSource", "Default")))
                  .Set(
                      "app2",
                      base::DictValue()
                          .Set("Install",
                               base::DictValue()
                                   .Set("valuesBySource",
                                        base::DictValue()
                                            .Set("DictValuePolicy", 2)
                                            .Set("Default", 1))
                                   .Set("prevailingSource", "DictValuePolicy"))
                          .Set("Update",
                               base::DictValue()
                                   .Set("valuesBySource",
                                        base::DictValue()
                                            .Set("Group Policy", 1)
                                            .Set("Default", 1))
                                   .Set("prevailingSource", "Group Policy"))
                          .Set("RollbackToTargetVersionAllowed",
                               base::DictValue()
                                   .Set("valuesBySource",
                                        base::DictValue().Set("Default", false))
                                   .Set("prevailingSource", "Default")))));
}

TEST_F(PolicyServiceTest, MultiplePolicyManagers_WithUnmanagedOnes) {
  PolicyManagers managers;

  auto manager =
      base::MakeRefCounted<FakePolicyManager>(true, "Device Management");
  manager->SetUpdatesSuppressedTimes(
      {.start_hour_ = 5, .start_minute_ = 10, .duration_minute_ = 30});
  manager->SetChannel("app1", "channel_dm");
  manager->SetUpdatePolicy("app1", 3);
  managers.push_back(std::move(manager));

  manager = base::MakeRefCounted<FakePolicyManager>(true, "DictValuePolicy");
  manager->SetUpdatesSuppressedTimes(
      {.start_hour_ = 1, .start_minute_ = 1, .duration_minute_ = 20});
  manager->SetChannel("app1", "channel_DictValuePolicy");
  manager->SetUpdatePolicy("app1", 2);
  manager->SetDownloadPreference("cacheable");
  managers.push_back(std::move(manager));

  managers.push_back(GetDefaultValuesPolicyManager());

  manager = base::MakeRefCounted<FakePolicyManager>(false, "Group Policy");
  manager->SetUpdatesSuppressedTimes(
      {.start_hour_ = 5, .start_minute_ = 10, .duration_minute_ = 30});
  manager->SetChannel("app1", "channel_gp");
  manager->SetUpdatePolicy("app2", 1);
  managers.push_back(std::move(manager));

  auto policy_service = CreatePolicyServiceForTesting(std::move(managers));
  EXPECT_EQ(policy_service->source(),
            "Device Management;DictValuePolicy;Default");

  EXPECT_THAT(
      policy_service->GetUpdatesSuppressedTimes().effective_policy(),
      Optional(PolicyEntry(
          "Device Management",
          UpdatesSuppressedTimes{
              .start_hour_ = 5, .start_minute_ = 10, .duration_minute_ = 30})));

  PolicyStatus<std::string> channel_status =
      policy_service->GetTargetChannel("app1");
  ASSERT_TRUE(channel_status);
  EXPECT_THAT(channel_status.effective_policy(),
              Optional(PolicyEntry("Device Management", "channel_dm")));
  EXPECT_THAT(
      channel_status.conflict_policy(),
      Optional(PolicyEntry("DictValuePolicy", "channel_DictValuePolicy")));
  EXPECT_EQ(channel_status.policy(), "channel_dm");
  EXPECT_THAT(
      channel_status.all_policies(),
      ElementsAre(PolicyEntry("Device Management", "channel_dm"),
                  PolicyEntry("DictValuePolicy", "channel_DictValuePolicy"),
                  PolicyEntry("Group Policy", "channel_gp")));

  PolicyStatus<int> app1_update_status =
      policy_service->GetPolicyForAppUpdates("app1");
  ASSERT_TRUE(app1_update_status);
  EXPECT_THAT(app1_update_status.effective_policy(),
              Optional(PolicyEntry("Device Management", 3)));
  EXPECT_THAT(app1_update_status.conflict_policy(),
              Optional(PolicyEntry("DictValuePolicy", 2)));
  EXPECT_EQ(app1_update_status.policy(), 3);
  EXPECT_THAT(app1_update_status.all_policies(),
              ElementsAre(PolicyEntry("Device Management", 3),
                          PolicyEntry("DictValuePolicy", 2),
                          PolicyEntry("Default", 1)));

  PolicyStatus<int> app2_update_status =
      policy_service->GetPolicyForAppUpdates("app2");
  ASSERT_TRUE(app2_update_status);
  EXPECT_EQ(app2_update_status.conflict_policy(), std::nullopt);
  EXPECT_THAT(app2_update_status.effective_policy(),
              Optional(PolicyEntry("Default", 1)));
  EXPECT_EQ(app2_update_status.policy(), 1);
  EXPECT_THAT(
      app2_update_status.all_policies(),
      ElementsAre(PolicyEntry("Default", 1), PolicyEntry("Group Policy", 1)));

  PolicyStatus<std::string> download_preference_status =
      policy_service->GetDownloadPreference();
  ASSERT_TRUE(download_preference_status);
  EXPECT_THAT(download_preference_status.effective_policy(),
              Optional(PolicyEntry("DictValuePolicy", "cacheable")));
  EXPECT_EQ(download_preference_status.policy(), "cacheable");
  EXPECT_EQ(download_preference_status.conflict_policy(), std::nullopt);

  EXPECT_FALSE(policy_service->GetPackageCacheSizeLimitMBytes());

  EXPECT_EQ(policy_service->GetAllPoliciesAsString(),
            "{\n"
            "  DownloadPreference = cacheable (DictValuePolicy)\n"
            "  LastCheckPeriod = 16200 s (Default)\n"
            "  UpdatesSuppressed = 5, 10, 30 (Device Management)\n"
            "  \"app1\": {\n"
            "    Install = 1 (Default)\n"
            "    RollbackToTargetVersionAllowed = false (Default)\n"
            "    TargetChannel = channel_dm (Device Management)\n"
            "    Update = 3 (Device Management)\n"
            "  }\n"
            "  \"app2\": {\n"
            "    Install = 1 (Default)\n"
            "    RollbackToTargetVersionAllowed = false (Default)\n"
            "    Update = 1 (Default)\n"
            "  }\n"
            "}\n");
}

struct PolicyServiceAreUpdatesSuppressedTestCase {
  const UpdatesSuppressedTimes updates_suppressed_times;
  const std::string time_string;
  const bool expect_updates_suppressed;
};

class PolicyServiceAreUpdatesSuppressedTest
    : public ::testing::WithParamInterface<
          PolicyServiceAreUpdatesSuppressedTestCase>,
      public PolicyServiceTest {};

INSTANTIATE_TEST_SUITE_P(
    PolicyServiceAreUpdatesSuppressedTestCases,
    PolicyServiceAreUpdatesSuppressedTest,
    ValuesIn(std::vector<PolicyServiceAreUpdatesSuppressedTestCase>{
        // Suppress starting 12:00 for 959 minutes.
        {.updates_suppressed_times = {.start_hour_ = 12,
                                      .start_minute_ = 0,
                                      .duration_minute_ = 959},
         .time_string = "Sat, 01 July 2023 01:15:00",
         .expect_updates_suppressed = true},

        // Suppress starting 12:00 for 959 minutes.
        {.updates_suppressed_times = {.start_hour_ = 12,
                                      .start_minute_ = 0,
                                      .duration_minute_ = 959},
         .time_string = "Sat, 01 July 2023 04:15:00",
         .expect_updates_suppressed = false},

        // Suppress starting 00:00 for 959 minutes.
        {.updates_suppressed_times = {.start_hour_ = 0,
                                      .start_minute_ = 0,
                                      .duration_minute_ = 959},
         .time_string = "Sat, 01 July 2023 04:15:00",
         .expect_updates_suppressed = true},

        // Suppress starting 00:00 for 959 minutes.
        {.updates_suppressed_times = {.start_hour_ = 0,
                                      .start_minute_ = 0,
                                      .duration_minute_ = 959},
         .time_string = "Sat, 01 July 2023 16:15:00",
         .expect_updates_suppressed = false},

        // Suppress starting 18:00 for 12 hours.
        {.updates_suppressed_times = {.start_hour_ = 18,
                                      .start_minute_ = 0,
                                      .duration_minute_ = 12 * 60},
         .time_string = "Sat, 01 July 2023 05:15:00",
         .expect_updates_suppressed = true},

        // Suppress starting 18:00 for 12 hours.
        {.updates_suppressed_times = {.start_hour_ = 18,
                                      .start_minute_ = 0,
                                      .duration_minute_ = 12 * 60},
         .time_string = "Sat, 01 July 2023 06:15:00",
         .expect_updates_suppressed = false},
    }));

TEST_P(PolicyServiceAreUpdatesSuppressedTest, TestCases) {
  auto manager = base::MakeRefCounted<FakePolicyManager>(true, "Group Policy");
  manager->SetUpdatesSuppressedTimes(GetParam().updates_suppressed_times);

  base::Time time;
  ASSERT_TRUE(base::Time::FromString(GetParam().time_string.c_str(), &time));
  EXPECT_EQ(GetParam().expect_updates_suppressed,
            CreatePolicyServiceForTesting({std::move(manager)})
                ->AreUpdatesSuppressed(time));
}

#if BUILDFLAG(IS_WIN)
// Tests that updates aren't suppressed at a time that can't be converted to
// local time, such as `base::Time::Max()` on Windows.
TEST_F(PolicyServiceTest, AreUpdatesSuppressedUnconvertibleTime) {
  EXPECT_FALSE(AreUpdatesSuppressed(
      {.start_hour_ = 0, .start_minute_ = 0, .duration_minute_ = 960},
      base::Time::Max()));
}
#endif  // BUILDFLAG(IS_WIN)

// Tests that `PolicyService` ignores an invalid `UpdatesSuppressed` policy. A
// valid policy from another manager applies, with no conflict.
TEST_F(PolicyServiceTest, UpdatesSuppressedTimesIgnoresInvalid) {
  static constexpr UpdatesSuppressedTimes kValidTimes = {
      .start_hour_ = 5, .start_minute_ = 10, .duration_minute_ = 30};
  base::DictValue invalid_policies;
  invalid_policies.Set("updatessuppressedstarthour", 24);
  invalid_policies.Set("updatessuppressedstartmin", 0);
  invalid_policies.Set("updatessuppresseddurationmin", 60);
  auto valid_manager = base::MakeRefCounted<FakePolicyManager>(
      /*has_active_device_policies=*/true, kSourceDMPolicyManager);
  valid_manager->SetUpdatesSuppressedTimes(kValidTimes);

  // The invalid policy alone doesn't apply.
  PolicyStatus<UpdatesSuppressedTimes> status =
      CreatePolicyServiceForTesting(
          {CreateDictPolicyManager(invalid_policies.Clone()),
           GetDefaultValuesPolicyManager()})
          ->GetUpdatesSuppressedTimes();
  EXPECT_FALSE(status);
  EXPECT_TRUE(status.all_policies().empty());

  // A valid policy from a lower-priority manager applies instead.
  status = CreatePolicyServiceForTesting(
               {CreateDictPolicyManager(invalid_policies.Clone()),
                valid_manager, GetDefaultValuesPolicyManager()})
               ->GetUpdatesSuppressedTimes();
  EXPECT_THAT(status.effective_policy(),
              Optional(PolicyEntry(kSourceDMPolicyManager, kValidTimes)));
  EXPECT_FALSE(status.conflict_policy());
  EXPECT_THAT(status.all_policies(),
              ElementsAre(PolicyEntry(kSourceDMPolicyManager, kValidTimes)));

  // The invalid policy doesn't conflict with a higher-priority valid policy.
  status =
      CreatePolicyServiceForTesting(
          {valid_manager, CreateDictPolicyManager(std::move(invalid_policies)),
           GetDefaultValuesPolicyManager()})
          ->GetUpdatesSuppressedTimes();
  EXPECT_THAT(status.effective_policy(),
              Optional(PolicyEntry(kSourceDMPolicyManager, kValidTimes)));
  EXPECT_FALSE(status.conflict_policy());
  EXPECT_THAT(status.all_policies(),
              ElementsAre(PolicyEntry(kSourceDMPolicyManager, kValidTimes)));
}

TEST_F(PolicyServiceTest, PolicyServiceProxyConfiguration_Get) {
  // Test proxy mode "auto_detect".
  auto manager = base::MakeRefCounted<FakePolicyManager>(true, "manager");
  manager->SetProxyMode("auto_detect");
  manager->SetProxyPacUrl("pac://server");
  manager->SetProxyServer("proxy_server");
  auto policy_service = CreatePolicyServiceForTesting(
      {std::move(manager), GetDefaultValuesPolicyManager()});
  std::optional<PolicyServiceProxyConfiguration> proxy_configuration =
      PolicyServiceProxyConfiguration::Get(policy_service);
  ASSERT_TRUE(proxy_configuration);
  ASSERT_TRUE(proxy_configuration->proxy_auto_detect);
  ASSERT_FALSE(proxy_configuration->proxy_pac_url);
  ASSERT_FALSE(proxy_configuration->proxy_url);

  // Test proxy mode "fixed_servers".
  manager = base::MakeRefCounted<FakePolicyManager>(true, "manager");
  manager->SetProxyMode("fixed_servers");
  manager->SetProxyPacUrl("pac://server");
  manager->SetProxyServer("proxy_server");
  policy_service = CreatePolicyServiceForTesting(
      {std::move(manager), GetDefaultValuesPolicyManager()});
  proxy_configuration = PolicyServiceProxyConfiguration::Get(policy_service);
  ASSERT_TRUE(proxy_configuration);
  ASSERT_FALSE(proxy_configuration->proxy_auto_detect);
  ASSERT_FALSE(proxy_configuration->proxy_pac_url);
  ASSERT_TRUE(proxy_configuration->proxy_url);
  ASSERT_EQ(*proxy_configuration->proxy_url, "proxy_server");

  // Test proxy mode "pac_script".
  manager = base::MakeRefCounted<FakePolicyManager>(true, "manager");
  manager->SetProxyMode("pac_script");
  manager->SetProxyPacUrl("pac://server");
  manager->SetProxyServer("proxy_server");
  policy_service = CreatePolicyServiceForTesting(
      {std::move(manager), GetDefaultValuesPolicyManager()});
  proxy_configuration = PolicyServiceProxyConfiguration::Get(policy_service);
  ASSERT_TRUE(proxy_configuration);
  ASSERT_FALSE(proxy_configuration->proxy_auto_detect);
  ASSERT_TRUE(proxy_configuration->proxy_pac_url);
  ASSERT_EQ(proxy_configuration->proxy_pac_url, "pac://server");
  ASSERT_FALSE(proxy_configuration->proxy_url);

  // Test unknown proxy mode.
  manager = base::MakeRefCounted<FakePolicyManager>(true, "manager");
  manager->SetProxyMode("unknown");
  manager->SetProxyPacUrl("pac://server");
  manager->SetProxyServer("proxy_server");
  policy_service = CreatePolicyServiceForTesting(
      {std::move(manager), GetDefaultValuesPolicyManager()});
  ASSERT_FALSE(PolicyServiceProxyConfiguration::Get(policy_service));
}

class PolicyManagersTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ASSERT_NO_FATAL_FAILURE(DeleteOverridesFile());

#if BUILDFLAG(IS_WIN)
    ASSERT_NO_FATAL_FAILURE(
        registry_overrides_.OverrideRegistry(HKEY_LOCAL_MACHINE));
#endif
  }

  void TearDown() override {
    DeleteOverridesFile();
    DeletePlatformPolicies();
  }

  void DeleteOverridesFile() {
#if BUILDFLAG(IS_MAC)
    if (!IsSystemInstall(GetUpdaterScopeForTesting())) {
      GTEST_SKIP() << "test skipped for user install.";
    }

    if (base::PathExists(*overrides_file_path_)) {
      ASSERT_NO_FATAL_FAILURE(RunCommand(
          {"/usr/bin/sudo", "/bin/rm", overrides_file_path_->value()},
          /*check_result=*/true));
    }
#else
    ASSERT_TRUE(base::DeleteFile(*overrides_file_path_))
        << *overrides_file_path_;
#endif
  }

#if BUILDFLAG(IS_MAC)
  void RunCommand(const std::vector<std::string>& argv,
                  bool check_result = false) const {
    base::Process process = base::LaunchProcess(argv, {});
    ASSERT_TRUE(process.IsValid())
        << "Failed to launch command: " << base::JoinString(argv, " ");
    int exit_code = -1;
    const bool exited = process.WaitForExitWithTimeout(
        TestTimeouts::action_timeout(), &exit_code);
    if (!exited) {
      process.Terminate(/*exit_code=*/1, /*wait=*/true);
    }
    ASSERT_TRUE(exited) << "Timed out waiting for command: "
                        << base::JoinString(argv, " ");
    if (check_result) {
      ASSERT_EQ(exit_code, 0)
          << "Command failed: " << base::JoinString(argv, " ");
    }
  }

  std::optional<base::FilePath> GetManagedPreferencesPath() const {
    const std::optional<base::FilePath> library_path =
        GetLibraryFolderPath(UpdaterScope::kSystem);
    if (!library_path) {
      return std::nullopt;
    }
    return library_path->AppendUTF8("Managed Preferences")
        .AppendUTF8(LEGACY_GOOGLE_UPDATE_APPID ".plist");
  }

  void FlushPreferencesCache() const {
    // Record existing root and user cfprefsd PIDs before killing cfprefsd so we
    // don't accidentally read cached preferences from a dying instance.
    std::vector<pid_t> old_cfprefsd_pids;
    std::string pgrep_output;
    if (base::GetAppOutput(
            {"/usr/bin/pgrep", "-u",
             base::StrCat({"0,", base::NumberToString(geteuid())}), "-x",
             "cfprefsd"},
            &pgrep_output)) {
      for (std::string_view line :
           base::SplitStringPiece(pgrep_output, "\n", base::TRIM_WHITESPACE,
                                  base::SPLIT_WANT_NONEMPTY)) {
        int pid = 0;
        if (base::StringToInt(line, &pid) && pid > 0) {
          old_cfprefsd_pids.push_back(static_cast<pid_t>(pid));
        }
      }
    }

    // Flush the preferences cache and wait for old cfprefsd instances to exit.
    ASSERT_NO_FATAL_FAILURE(
        RunCommand({"/usr/bin/sudo", "/usr/bin/killall", "cfprefsd"},
                   /*check_result=*/false));
    ASSERT_TRUE(test::WaitFor(
        [&] {
          return std::ranges::none_of(old_cfprefsd_pids, [](pid_t pid) {
            return kill(pid, 0) == 0 || errno != ESRCH;
          });
        },
        [] {
          VLOG(0) << "Still waiting for old cfprefsd processes to exit...";
        }))
        << "Timed out waiting for old cfprefsd processes to exit.";
  }
#endif

  void DeletePlatformPolicies() {
#if BUILDFLAG(IS_MAC)
    if (!has_platform_policies_) {
      return;
    }
    has_platform_policies_ = false;
    const std::optional<base::FilePath> policy_file_path =
        GetManagedPreferencesPath();
    ASSERT_TRUE(policy_file_path.has_value());
    if (base::PathExists(*policy_file_path)) {
      ASSERT_NO_FATAL_FAILURE(
          RunCommand({"/usr/bin/sudo", "/bin/rm", policy_file_path->value()},
                     /*check_result=*/true));
    }
    ASSERT_NO_FATAL_FAILURE(FlushPreferencesCache());
#endif
  }

  void SetPlatformPolicies(const base::DictValue& policies) {
#if BUILDFLAG(IS_MAC)
    const std::optional<base::FilePath> policy_file_path =
        GetManagedPreferencesPath();
    ASSERT_TRUE(policy_file_path.has_value());

    has_platform_policies_ = true;
    if (!base::PathExists(*policy_file_path)) {
      ASSERT_NO_FATAL_FAILURE(
          RunCommand({"/usr/bin/sudo", "/usr/bin/plutil", "-create", "binary1",
                      policy_file_path->value()},
                     /*check_result=*/true));
    }

    std::string policy_json_string;
    JSONStringValueSerializer serializer(&policy_json_string);
    ASSERT_TRUE(serializer.Serialize(policies));
    ASSERT_NO_FATAL_FAILURE(RunCommand(
        {"/usr/bin/sudo", "/usr/bin/plutil", "-replace", "updatePolicies",
         "-json", policy_json_string, policy_file_path->value()},
        /*check_result=*/true));

    ASSERT_NO_FATAL_FAILURE(FlushPreferencesCache());

    // Wait by probing in fresh child processes for the restarted cfprefsd to
    // serve the updated forced managed preferences. Each attempt runs in a
    // fresh process because CoreFoundation caches an absent Managed
    // Preferences source per-process once `CFPreferencesCopyAppValue()`
    // observes it missing, so retrying in the same process cannot recover from
    // a transient null read. Use `action_max_timeout()` so there is headroom
    // beyond launchd's default 10-second `ThrottleInterval`.
    static constexpr base::TimeDelta kOutputInterval = base::Seconds(10);
    const base::TimeTicks deadline =
        base::TimeTicks::Now() + TestTimeouts::action_max_timeout();
    base::TimeTicks notify_next = base::TimeTicks::Now() + kOutputInterval;
    std::string wait_status = "starting";
    bool matched = false;
    while (base::TimeTicks::Now() < deadline) {
      base::CommandLine command_line =
          base::GetMultiProcessTestChildBaseCommandLine();
      command_line.AppendSwitchPath(kPolicyFilePathSwitch, *policy_file_path);
      base::Process child = base::SpawnMultiProcessTestChild(
          "PolicyManagersCheckManagedPreferences", command_line, {});
      ASSERT_TRUE(child.IsValid());

      const base::TimeDelta remaining =
          std::max(deadline - base::TimeTicks::Now(), base::TimeDelta());
      int exit_code = -1;
      const bool exited =
          base::WaitForMultiprocessTestChildExit(child, remaining, &exit_code);
      if (!exited) {
        base::TerminateMultiProcessTestChild(child, /*exit_code=*/1,
                                             /*wait=*/true);
        wait_status = "child probe timed out";
        break;
      }

      if (exit_code ==
          std::to_underlying(ManagedPreferencesCheckResult::kMatched)) {
        matched = true;
        break;
      }

      wait_status = DescribeManagedPreferencesCheckResult(exit_code);
      ASSERT_TRUE(IsRetryableManagedPreferencesCheckResult(exit_code))
          << "PolicyManagersCheckManagedPreferences failed: " << wait_status;

      if (notify_next < base::TimeTicks::Now()) {
        VLOG(0) << "Still waiting for cfprefsd (" << wait_status << ")...";
        notify_next += kOutputInterval;
      }
      const base::TimeDelta sleep_time = std::min(
          TestTimeouts::tiny_timeout(), deadline - base::TimeTicks::Now());
      if (sleep_time > base::TimeDelta()) {
        base::PlatformThread::Sleep(sleep_time);
      }
    }
    ASSERT_TRUE(matched) << "Timed out waiting for cfprefsd: " << wait_status;
#else
    test::SetPlatformPolicies(policies);
#endif
  }

  // Returns the ordered `source()` names of `PolicyService::PolicyManagers`
  // constructed from `CreateExternalConstants()` (with an active
  // `DMPolicyManager` when `with_dm_policy` is true). On macOS, runs in a fresh
  // child process so CoreFoundation's per-process `CFPrefsSearchListSource`
  // cache cannot carry over a stale "no Managed Preferences" state from earlier
  // tests in the same test-launcher batch.
  std::vector<std::string> GetPolicyManagerSources(bool with_dm_policy) const {
#if BUILDFLAG(IS_MAC)
    base::ScopedTempFile output_file;
    if (!output_file.Create()) {
      ADD_FAILURE() << "Failed to create temp file for policy sources.";
      return {};
    }
    base::CommandLine command_line =
        base::GetMultiProcessTestChildBaseCommandLine();
    command_line.AppendSwitchPath(kPolicySourcesOutputSwitch,
                                  output_file.path());
    if (with_dm_policy) {
      command_line.AppendSwitch(kWithDmPolicySwitch);
    }
    base::Process child = base::SpawnMultiProcessTestChild(
        "PolicyManagersReadSources", command_line, {});
    if (!child.IsValid()) {
      ADD_FAILURE() << "Failed to spawn PolicyManagersReadSources child.";
      return {};
    }
    int exit_code = -1;
    if (!base::WaitForMultiprocessTestChildExit(
            child, TestTimeouts::action_timeout(), &exit_code)) {
      base::TerminateMultiProcessTestChild(child, /*exit_code=*/1,
                                           /*wait=*/true);
      ADD_FAILURE() << "Timed out waiting for PolicyManagersReadSources child.";
      return {};
    }
    if (exit_code != 0) {
      ADD_FAILURE() << "PolicyManagersReadSources child exited with "
                    << exit_code;
      return {};
    }
    std::string output;
    if (!base::ReadFileToString(output_file.path(), &output)) {
      ADD_FAILURE() << "Failed to read policy sources from "
                    << output_file.path();
      return {};
    }
    return base::SplitString(output, "\n", base::TRIM_WHITESPACE,
                             base::SPLIT_WANT_NONEMPTY);
#else
    return ReadPolicyManagerSources(with_dm_policy);
#endif
  }

 private:
  const std::optional<base::FilePath> overrides_file_path_ =
      GetOverrideFilePath(GetUpdaterScopeForTesting());

#if BUILDFLAG(IS_MAC)
  bool has_platform_policies_ = false;
#elif BUILDFLAG(IS_WIN)
  registry_util::RegistryOverrideManager registry_overrides_;
  base::test::TaskEnvironment environment_;
#endif
};

TEST_F(PolicyManagersTest, NullExternalConstants) {
  PolicyService::PolicyManagers managers({});
  ASSERT_EQ(managers.managers().size(), size_t{1});
  EXPECT_EQ(managers.managers()[0]->source(), "Default");
}

TEST_F(PolicyManagersTest, MachineUnmanaged) {
  ASSERT_TRUE(ExternalConstantsBuilder().SetMachineManaged(false).Overwrite());
  PolicyService::PolicyManagers managers(CreateExternalConstants());
  managers.ResetDeviceManagementManager({});

  ASSERT_EQ(managers.managers().size(),
            size_t{1 + kPlatformPolicyManagerDefined});
  EXPECT_EQ(managers.managers()[0]->source(), "Default");
  if (kPlatformPolicyManagerDefined) {
    EXPECT_EQ(managers.managers()[0 + kPlatformPolicyManagerDefined]->source(),
              kSourcePlatformPolicyManager);
  }
}

TEST_F(PolicyManagersTest, ValidDeviceManagementManager) {
  ASSERT_TRUE(ExternalConstantsBuilder().SetMachineManaged(false).Overwrite());
  auto omaha_settings =
      std::make_unique<::wireless_android_enterprise_devicemanagement::
                           OmahaSettingsClientProto>();
  auto dm_policy = base::MakeRefCounted<DMPolicyManager>(*omaha_settings, true);
  PolicyService::PolicyManagers managers(CreateExternalConstants());
  managers.ResetDeviceManagementManager(dm_policy);

  ASSERT_EQ(managers.managers().size(),
            size_t{2 + kPlatformPolicyManagerDefined});
  EXPECT_EQ(managers.managers()[0]->source(), "Device Management");
  EXPECT_EQ(managers.managers()[1]->source(), "Default");
  if (kPlatformPolicyManagerDefined) {
    EXPECT_EQ(managers.managers()[1 + kPlatformPolicyManagerDefined]->source(),
              kSourcePlatformPolicyManager);
  }
}

TEST_F(PolicyManagersTest, ValidDictPlatformPolicies) {
#if BUILDFLAG(IS_MAC)
  if (!IsSystemInstall(GetUpdaterScopeForTesting())) {
    GTEST_SKIP() << "test skipped for user install.";
  }
#endif

  base::DictValue dict_policies;
  dict_policies.Set("a", 1);

  ASSERT_TRUE(ExternalConstantsBuilder()
                  .SetMachineManaged(true)
                  .SetDictPolicies(dict_policies)
                  .Overwrite());

  base::DictValue policies;
  policies.Set(kGlobalPolicyKey,
               base::DictValue().Set("CloudPolicyOverridesPlatformPolicy",
                                     kPolicyEnabled));
  ASSERT_NO_FATAL_FAILURE(SetPlatformPolicies(policies));

  const std::vector<std::string> sources =
      GetPolicyManagerSources(/*with_dm_policy=*/false);
  ASSERT_EQ(sources.size(), size_t{2 + kPlatformPolicyManagerDefined});
  EXPECT_EQ(sources[0], "DictValuePolicy");
  if (kPlatformPolicyManagerDefined) {
    EXPECT_EQ(sources[0 + kPlatformPolicyManagerDefined],
              kSourcePlatformPolicyManager);
  }
  EXPECT_EQ(sources[1 + kPlatformPolicyManagerDefined], "Default");
}

TEST_F(PolicyManagersTest, ValidDeviceManagementPlatformPolicyNoCloudOverride) {
#if BUILDFLAG(IS_MAC)
  if (!IsSystemInstall(GetUpdaterScopeForTesting())) {
    GTEST_SKIP() << "test skipped for user install.";
  }
#endif

  ASSERT_TRUE(ExternalConstantsBuilder().SetMachineManaged(true).Overwrite());

  base::DictValue policies;
  policies.Set(kGlobalPolicyKey,
               base::DictValue().Set("CloudPolicyOverridesPlatformPolicy",
                                     kPolicyDisabled));
  ASSERT_NO_FATAL_FAILURE(SetPlatformPolicies(policies));

  const std::vector<std::string> sources =
      GetPolicyManagerSources(/*with_dm_policy=*/true);
  ASSERT_EQ(sources.size(), size_t{2 + kPlatformPolicyManagerDefined});
  if (kPlatformPolicyManagerDefined) {
    EXPECT_EQ(sources[0], kCloudPolicyOverridesPlatformPolicyDefaultValue
                              ? "Device Management"
                              : kSourcePlatformPolicyManager);
    EXPECT_EQ(sources[1], kCloudPolicyOverridesPlatformPolicyDefaultValue
                              ? kSourcePlatformPolicyManager
                              : "Device Management");
  } else {
    EXPECT_EQ(sources[0], "Device Management");
  }

  EXPECT_EQ(sources[1 + kPlatformPolicyManagerDefined], "Default");
}

TEST_F(PolicyManagersTest, ValidDeviceManagementPlatformPolicyCloudOverride) {
#if BUILDFLAG(IS_MAC)
  if (!IsSystemInstall(GetUpdaterScopeForTesting())) {
    GTEST_SKIP() << "test skipped for user install.";
  }
#endif

  ASSERT_TRUE(ExternalConstantsBuilder().SetMachineManaged(true).Overwrite());

  base::DictValue policies;
  policies.Set(kGlobalPolicyKey,
               base::DictValue().Set("CloudPolicyOverridesPlatformPolicy",
                                     kPolicyEnabled));
  ASSERT_NO_FATAL_FAILURE(SetPlatformPolicies(policies));

  const std::vector<std::string> sources =
      GetPolicyManagerSources(/*with_dm_policy=*/true);
  ASSERT_EQ(sources.size(), size_t{2 + kPlatformPolicyManagerDefined});
  EXPECT_EQ(sources[0], "Device Management");
  if (kPlatformPolicyManagerDefined) {
    EXPECT_EQ(sources[0 + kPlatformPolicyManagerDefined],
              kSourcePlatformPolicyManager);
  }
  EXPECT_EQ(sources[1 + kPlatformPolicyManagerDefined], "Default");
}

TEST_F(PolicyManagersTest,
       ValidDictDeviceManagementPlatformPolicyCloudOverride) {
#if BUILDFLAG(IS_MAC)
  if (!IsSystemInstall(GetUpdaterScopeForTesting())) {
    GTEST_SKIP() << "test skipped for user install.";
  }
#endif

  base::DictValue dict_policies;
  dict_policies.Set("a", 1);

  ASSERT_TRUE(ExternalConstantsBuilder()
                  .SetMachineManaged(true)
                  .SetDictPolicies(dict_policies)
                  .Overwrite());

  base::DictValue policies;
  policies.Set(kGlobalPolicyKey,
               base::DictValue().Set("CloudPolicyOverridesPlatformPolicy",
                                     kPolicyEnabled));
  ASSERT_NO_FATAL_FAILURE(SetPlatformPolicies(policies));

  const std::vector<std::string> sources =
      GetPolicyManagerSources(/*with_dm_policy=*/true);
  ASSERT_EQ(sources.size(), size_t{3 + kPlatformPolicyManagerDefined});
  EXPECT_EQ(sources[0], "DictValuePolicy");
  EXPECT_EQ(sources[1], "Device Management");
  if (kPlatformPolicyManagerDefined) {
    EXPECT_EQ(sources[1 + kPlatformPolicyManagerDefined],
              kSourcePlatformPolicyManager);
  }

  EXPECT_EQ(sources[2 + kPlatformPolicyManagerDefined], "Default");
}

#if BUILDFLAG(IS_MAC)
MULTIPROCESS_TEST_MAIN(PolicyManagersCheckManagedPreferences) {
  const base::FilePath policy_file_path =
      base::CommandLine::ForCurrentProcess()->GetSwitchValuePath(
          kPolicyFilePathSwitch);
  if (policy_file_path.empty()) {
    LOG(ERROR) << "Missing --" << kPolicyFilePathSwitch;
    return std::to_underlying(ManagedPreferencesCheckResult::kFatalError);
  }

  std::optional<std::vector<uint8_t>> plist_bytes =
      base::ReadFileToBytes(policy_file_path);
  if (!plist_bytes.has_value()) {
    LOG(ERROR) << "Failed to read " << policy_file_path;
    return std::to_underlying(ManagedPreferencesCheckResult::kFatalError);
  }
  base::apple::ScopedCFTypeRef<CFDataRef> plist_data(
      CFDataCreate(kCFAllocatorDefault, plist_bytes->data(),
                   base::checked_cast<CFIndex>(plist_bytes->size())));
  if (!plist_data) {
    LOG(ERROR) << "CFDataCreate failed";
    return std::to_underlying(ManagedPreferencesCheckResult::kFatalError);
  }
  base::apple::ScopedCFTypeRef<CFPropertyListRef> plist(
      CFPropertyListCreateWithData(kCFAllocatorDefault, plist_data.get(),
                                   kCFPropertyListImmutable, nullptr, nullptr));
  if (!plist || CFGetTypeID(plist.get()) != CFDictionaryGetTypeID()) {
    LOG(ERROR) << "Failed to parse plist dictionary from " << policy_file_path;
    return std::to_underlying(ManagedPreferencesCheckResult::kFatalError);
  }
  const CFStringRef key = CFSTR("updatePolicies");
  CFPropertyListRef expected_policies =
      CFDictionaryGetValue(static_cast<CFDictionaryRef>(plist.get()), key);
  if (!expected_policies ||
      CFGetTypeID(expected_policies) != CFDictionaryGetTypeID()) {
    LOG(ERROR) << "Missing updatePolicies dictionary in " << policy_file_path;
    return std::to_underlying(ManagedPreferencesCheckResult::kFatalError);
  }

  const CFStringRef domain = CFSTR(LEGACY_GOOGLE_UPDATE_APPID);
  if (!CFPreferencesSynchronize(domain, kCFPreferencesAnyUser,
                                kCFPreferencesCurrentHost)) {
    return std::to_underlying(
        ManagedPreferencesCheckResult::kSynchronizeFailed);
  }
  if (!CFPreferencesAppSynchronize(domain)) {
    return std::to_underlying(
        ManagedPreferencesCheckResult::kAppSynchronizeFailed);
  }
  base::apple::ScopedCFTypeRef<CFPropertyListRef> actual_policies(
      CFPreferencesCopyAppValue(key, domain));
  if (!actual_policies) {
    return std::to_underlying(ManagedPreferencesCheckResult::kValueNull);
  }
  if (CFGetTypeID(actual_policies.get()) != CFDictionaryGetTypeID()) {
    return std::to_underlying(
        ManagedPreferencesCheckResult::kValueNotDictionary);
  }
  if (!CFPreferencesAppValueIsForced(key, domain)) {
    return std::to_underlying(ManagedPreferencesCheckResult::kValueNotForced);
  }
  if (!CFEqual(actual_policies.get(), expected_policies)) {
    return std::to_underlying(ManagedPreferencesCheckResult::kValueStale);
  }
  return std::to_underlying(ManagedPreferencesCheckResult::kMatched);
}

MULTIPROCESS_TEST_MAIN(PolicyManagersReadSources) {
  const base::CommandLine* command_line =
      base::CommandLine::ForCurrentProcess();
  const base::FilePath output_path =
      command_line->GetSwitchValuePath(kPolicySourcesOutputSwitch);
  if (output_path.empty()) {
    LOG(ERROR) << "Missing --" << kPolicySourcesOutputSwitch;
    return 1;
  }

  std::vector<std::string> sources =
      ReadPolicyManagerSources(command_line->HasSwitch(kWithDmPolicySwitch));
  if (!base::WriteFile(output_path, base::JoinString(sources, "\n"))) {
    LOG(ERROR) << "Failed to write policy manager sources to " << output_path;
    return 1;
  }
  return 0;
}
#endif

}  // namespace updater
