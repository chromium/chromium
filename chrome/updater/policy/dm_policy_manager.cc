// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/updater/policy/dm_policy_manager.h"

#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/containers/to_vector.h"
#include "base/enterprise_util.h"
#include "base/logging.h"
#include "base/memory/scoped_refptr.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/string_util.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/enterprise_companion/device_management_storage/dm_storage.h"
#include "chrome/updater/constants.h"
#include "chrome/updater/policy/manager.h"
#include "chrome/updater/protos/omaha_settings.pb.h"
#include "device_management_backend.pb.h"

namespace updater {

namespace {

using ::wireless_android_enterprise_devicemanagement::ROLLOUT_DEFAULT;
using ::wireless_android_enterprise_devicemanagement::ROLLOUT_FAST;
using ::wireless_android_enterprise_devicemanagement::ROLLOUT_SLOW;
using ::wireless_android_enterprise_devicemanagement::RolloutValue_MAX;
using ::wireless_android_enterprise_devicemanagement::RolloutValue_MIN;

static_assert(ROLLOUT_DEFAULT == kPolicyRolloutDefault);
static_assert(ROLLOUT_SLOW == kPolicyRolloutSlow);
static_assert(ROLLOUT_FAST == kPolicyRolloutFast);
static_assert(RolloutValue_MIN == kPolicyRolloutDefault);
static_assert(RolloutValue_MAX == kPolicyRolloutFast);

int PolicyValueFromProtoInstallDefaultValue(
    ::wireless_android_enterprise_devicemanagement::InstallDefaultValue
        install_default_value) {
  switch (install_default_value) {
    case ::wireless_android_enterprise_devicemanagement::
        INSTALL_DEFAULT_DISABLED:
      return kPolicyDisabled;
    case ::wireless_android_enterprise_devicemanagement::
        INSTALL_DEFAULT_ENABLED_MACHINE_ONLY:
      return kPolicyEnabledMachineOnly;
    case ::wireless_android_enterprise_devicemanagement::
        INSTALL_DEFAULT_ENABLED:
    default:
      return kPolicyEnabled;
  }
}

int PolicyValueFromProtoInstallValue(
    ::wireless_android_enterprise_devicemanagement::InstallValue
        install_value) {
  switch (install_value) {
    case ::wireless_android_enterprise_devicemanagement::INSTALL_DISABLED:
      return kPolicyDisabled;
    case ::wireless_android_enterprise_devicemanagement::
        INSTALL_ENABLED_MACHINE_ONLY:
      return kPolicyEnabledMachineOnly;
    case ::wireless_android_enterprise_devicemanagement::INSTALL_FORCED:
      return kPolicyForceInstallMachine;
    case ::wireless_android_enterprise_devicemanagement::INSTALL_ENABLED:
    default:
      return kPolicyEnabled;
  }
}

int PolicyValueFromProtoUpdateValue(
    ::wireless_android_enterprise_devicemanagement::UpdateValue update_value) {
  switch (update_value) {
    case ::wireless_android_enterprise_devicemanagement::UPDATES_DISABLED:
      return kPolicyDisabled;

    case ::wireless_android_enterprise_devicemanagement::MANUAL_UPDATES_ONLY:
      return kPolicyManualUpdatesOnly;

    case ::wireless_android_enterprise_devicemanagement::AUTOMATIC_UPDATES_ONLY:
      return kPolicyAutomaticUpdatesOnly;

    case ::wireless_android_enterprise_devicemanagement::UPDATES_ENABLED:
    default:
      return kPolicyEnabled;
  }
}

}  // namespace

DMPolicyManager::DMPolicyManager(
    const ::wireless_android_enterprise_devicemanagement::
        OmahaSettingsClientProto& omaha_settings,
    std::optional<bool> override_is_managed_device)
    : is_managed_device_(override_is_managed_device.value_or(true)),
      omaha_settings_(omaha_settings) {}

DMPolicyManager::~DMPolicyManager() = default;

bool DMPolicyManager::HasActiveDevicePolicies() const {
  return is_managed_device_;
}

std::string DMPolicyManager::source() const {
  return kSourceDMPolicyManager;
}

std::optional<bool> DMPolicyManager::CloudPolicyOverridesPlatformPolicy()
    const {
  if (!omaha_settings_.has_cloud_policy_overrides_platform_policy()) {
    return std::nullopt;
  }

  return omaha_settings_.cloud_policy_overrides_platform_policy();
}

std::optional<base::TimeDelta> DMPolicyManager::GetLastCheckPeriod() const {
  if (!omaha_settings_.has_auto_update_check_period_minutes()) {
    return std::nullopt;
  }

  return base::Minutes(omaha_settings_.auto_update_check_period_minutes());
}

std::optional<UpdatesSuppressedTimes>
DMPolicyManager::GetUpdatesSuppressedTimes() const {
  if (!omaha_settings_.has_updates_suppressed()) {
    return std::nullopt;
  }

  const auto& updates_suppressed = omaha_settings_.updates_suppressed();
  if (!updates_suppressed.has_start_hour() ||
      !updates_suppressed.has_start_minute() ||
      !updates_suppressed.has_duration_min()) {
    return std::nullopt;
  }

  // The proto fields are `int64`. Narrowing a value outside the `int` range
  // could wrap it into a valid one.
  const int64_t start_hour = updates_suppressed.start_hour();
  const int64_t start_minute = updates_suppressed.start_minute();
  const int64_t duration_min = updates_suppressed.duration_min();
  if (!base::IsValueInRangeForNumericType<int>(start_hour) ||
      !base::IsValueInRangeForNumericType<int>(start_minute) ||
      !base::IsValueInRangeForNumericType<int>(duration_min)) {
    return std::nullopt;
  }

  return UpdatesSuppressedTimes{
      .start_hour_ = static_cast<int>(start_hour),
      .start_minute_ = static_cast<int>(start_minute),
      .duration_minute_ = static_cast<int>(duration_min),
  };
}

std::optional<std::string> DMPolicyManager::GetDownloadPreference() const {
  if (!omaha_settings_.has_download_preference()) {
    return std::nullopt;
  }

  return omaha_settings_.download_preference();
}

std::optional<int> DMPolicyManager::GetPackageCacheSizeLimitMBytes() const {
  return std::nullopt;
}

std::optional<int> DMPolicyManager::GetPackageCacheExpirationTimeDays() const {
  return std::nullopt;
}

std::optional<std::string> DMPolicyManager::GetProxyMode() const {
  if (!omaha_settings_.has_proxy_mode()) {
    return std::nullopt;
  }

  return omaha_settings_.proxy_mode();
}

std::optional<std::string> DMPolicyManager::GetProxyPacUrl() const {
  if (!omaha_settings_.has_proxy_pac_url()) {
    return std::nullopt;
  }

  return omaha_settings_.proxy_pac_url();
}

std::optional<std::string> DMPolicyManager::GetProxyServer() const {
  if (!omaha_settings_.has_proxy_server()) {
    return std::nullopt;
  }

  return omaha_settings_.proxy_server();
}

const ::wireless_android_enterprise_devicemanagement::ApplicationSettings*
DMPolicyManager::GetAppSettings(const std::string& app_id) const {
  const auto& repeated_app_settings = omaha_settings_.application_settings();
  for (const auto& app_settings_proto : repeated_app_settings) {
#if BUILDFLAG(IS_MAC)
    // BundleIdentifier is preferred over AppGuid as product ID on Mac.
    // If not found, fall back to AppGuid below.
    if (app_settings_proto.has_bundle_identifier() &&
        base::EqualsCaseInsensitiveASCII(app_settings_proto.bundle_identifier(),
                                         app_id)) {
      return &app_settings_proto;
    }
#endif  // BUILDFLAG(IS_MAC)
    if (app_settings_proto.has_app_guid() &&
        base::EqualsCaseInsensitiveASCII(app_settings_proto.app_guid(),
                                         app_id)) {
      return &app_settings_proto;
    }
  }
  return nullptr;
}

std::optional<int> DMPolicyManager::GetEffectivePolicyForAppInstalls(
    const std::string& app_id) const {
  const auto* app_settings = GetAppSettings(app_id);
  if (app_settings && app_settings->has_install()) {
    return PolicyValueFromProtoInstallValue(app_settings->install());
  }

  // Fallback to global-level settings.
  if (omaha_settings_.has_install_default()) {
    return PolicyValueFromProtoInstallDefaultValue(
        omaha_settings_.install_default());
  }

  return std::nullopt;
}

std::optional<int> DMPolicyManager::GetEffectivePolicyForAppUpdates(
    const std::string& app_id) const {
  const auto* app_settings = GetAppSettings(app_id);
  if (app_settings && app_settings->has_update()) {
    return PolicyValueFromProtoUpdateValue(app_settings->update());
  }

  // Fallback to global-level settings.
  if (omaha_settings_.has_update_default()) {
    return PolicyValueFromProtoUpdateValue(omaha_settings_.update_default());
  }

  return std::nullopt;
}

std::optional<std::string> DMPolicyManager::GetTargetVersionPrefix(
    const std::string& app_id) const {
  const auto* app_settings = GetAppSettings(app_id);
  if (!app_settings || !app_settings->has_target_version_prefix()) {
    return std::nullopt;
  }

  return app_settings->target_version_prefix();
}

std::optional<std::string> DMPolicyManager::GetTargetChannel(
    const std::string& app_id) const {
  const auto* app_settings = GetAppSettings(app_id);
  if (!app_settings || !app_settings->has_target_channel()) {
    return std::nullopt;
  }

  return app_settings->target_channel();
}

std::optional<bool> DMPolicyManager::IsRollbackToTargetVersionAllowed(
    const std::string& app_id) const {
  const auto* app_settings = GetAppSettings(app_id);
  if (!app_settings || !app_settings->has_rollback_to_target_version()) {
    return std::nullopt;
  }

  return (app_settings->rollback_to_target_version() ==
          ::wireless_android_enterprise_devicemanagement::
              ROLLBACK_TO_TARGET_VERSION_ENABLED);
}

std::optional<int> DMPolicyManager::GetMajorVersionRolloutPolicy(
    const std::string& app_id) const {
  const auto* app_settings = GetAppSettings(app_id);
  if (!app_settings || !app_settings->has_major_version_rollout_policy()) {
    return std::nullopt;
  }

  return app_settings->major_version_rollout_policy();
}

std::optional<int> DMPolicyManager::GetMinorVersionRolloutPolicy(
    const std::string& app_id) const {
  const auto* app_settings = GetAppSettings(app_id);
  if (!app_settings || !app_settings->has_minor_version_rollout_policy()) {
    return std::nullopt;
  }

  return app_settings->minor_version_rollout_policy();
}

std::optional<std::vector<std::string>> DMPolicyManager::GetForceInstallApps()
    const {
  std::vector<std::string> force_install_apps;
  for (const auto& app_settings_proto :
       omaha_settings_.application_settings()) {
    const std::string app_id = [&app_settings_proto, this] {
      if (app_settings_proto.install() != kPolicyForceInstallMachine &&
          omaha_settings_.install_default() != kPolicyForceInstallMachine) {
        return std::string();
      }
#if BUILDFLAG(IS_MAC)
      if (app_settings_proto.has_bundle_identifier()) {
        return app_settings_proto.bundle_identifier();
      }
#endif
      return app_settings_proto.app_guid();
    }();
    if (!app_id.empty()) {
      force_install_apps.push_back(app_id);
    }
  }
  return force_install_apps.empty()
             ? std::nullopt
             : std::optional<std::vector<std::string>>(force_install_apps);
}

std::optional<std::vector<std::string>> DMPolicyManager::GetAppsWithPolicy()
    const {
  return base::ToVector(omaha_settings_.application_settings(),
                        [](const auto& app_settings) {
#if BUILDFLAG(IS_MAC)
                          if (app_settings.has_bundle_identifier()) {
                            return app_settings.bundle_identifier();
                          }
#endif  // BUILDFLAG(IS_MAC)
                          return app_settings.app_guid();
                        });
}

std::optional<
    wireless_android_enterprise_devicemanagement::OmahaSettingsClientProto>
GetOmahaPolicySettings(
    scoped_refptr<device_management_storage::DMStorage> dm_storage) {
  static constexpr char kGoogleUpdatePolicyType[] =
      "google/machine-level-omaha";

  wireless_android_enterprise_devicemanagement::OmahaSettingsClientProto
      omaha_settings;
  std::optional<enterprise_management::PolicyData> policy_data =
      dm_storage->ReadPolicyData(kGoogleUpdatePolicyType);
  if (!policy_data || !policy_data->has_policy_value()) {
    return std::nullopt;
  }
  if (!omaha_settings.ParseFromString(policy_data->policy_value())) {
    VLOG(1) << "Failed to parse OmahaSettingsClientProto";
    return std::nullopt;
  }
  return omaha_settings;
}

scoped_refptr<PolicyManagerInterface> CreateDMPolicyManager(
    std::optional<bool> override_is_managed_device) {
  scoped_refptr<device_management_storage::DMStorage> default_dm_storage =
      device_management_storage::GetDefaultDMStorage();
  if (!default_dm_storage) {
    return nullptr;
  }
  std::optional<
      ::wireless_android_enterprise_devicemanagement::OmahaSettingsClientProto>
      omaha_settings = GetOmahaPolicySettings(default_dm_storage);
  if (!omaha_settings) {
    return nullptr;
  }
  return base::MakeRefCounted<DMPolicyManager>(*omaha_settings,
                                               override_is_managed_device);
}

}  // namespace updater
