// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/enterprise/browser/reporting/report_util.h"

#include <optional>

#include "base/files/file_path.h"
#include "base/json/json_writer.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "base/values.h"
#include "build/build_config.h"
#include "components/certificate_matching/certificate_principal_pattern.h"
#include "components/device_signals/core/browser/signals_types.h"
#include "components/device_signals/core/common/signals_features.h"
#include "components/enterprise/connectors/core/reporting_constants.h"
#include "components/policy/proto/device_management_backend.pb.h"
#include "crypto/sha2.h"

namespace {

std::string SettingValueToString(
    enterprise_management::SettingValue setting_value) {
  switch (setting_value) {
    case enterprise_management::SettingValue::UNKNOWN:
      return "Unknown";
    case enterprise_management::SettingValue::DISABLED:
      return "Disabled";
    case enterprise_management::SettingValue::ENABLED:
      return "Enabled";
  }
}

base::ListValue RepeatedFieldptrToList(
    const google::protobuf::RepeatedPtrField<std::string>& field_values) {
  base::ListValue string_list;
  for (auto field_value : field_values) {
    string_list.Append(field_value);
  }

  return string_list;
}

#if BUILDFLAG(IS_WIN)
base::DictValue AvProductToDict(
    enterprise_management::AntiVirusProduct av_product) {
  base::DictValue antivirus_dict;
  switch (av_product.state()) {
    case enterprise_management::AntiVirusProduct::ON:
      antivirus_dict.Set("state", "On");
      break;
    case enterprise_management::AntiVirusProduct::OFF:
      antivirus_dict.Set("state", "Off");
      break;
    case enterprise_management::AntiVirusProduct::SNOOZED:
      antivirus_dict.Set("state", "Snoozed");
      break;
    case enterprise_management::AntiVirusProduct::EXPIRED:
      antivirus_dict.Set("state", "Expired");
      break;
  }
  antivirus_dict.Set("display_name", av_product.display_name());

  return antivirus_dict;
}
#endif  // BUILDFLAG(IS_WIN)

}  // namespace

namespace enterprise_reporting {

// Retry starts with 2 minute delay and is doubled with every failure.
const net::BackoffEntry::Policy kDefaultReportUploadBackoffPolicy = {
    0,  // Number of initial errors to ignore before applying
        // exponential back-off rules.
    base::Minutes(2).InMilliseconds(),  // Initial delay
    2,     // Factor by which the waiting time will be multiplied.
    0.1,   // Fuzzing percentage.
    -1,    // No maximum delay.
    -1,    // It's up to the caller to reset the backoff time.
    false  // Do not always use initial delay.
};

namespace em = enterprise_management;

std::string ObfuscateFilePath(const std::string& file_path) {
  return crypto::SHA256HashString(file_path);
}

em::SettingValue TranslateSettingValue(
    device_signals::SettingValue setting_value) {
  switch (setting_value) {
    case device_signals::SettingValue::UNKNOWN:
      return em::SettingValue::UNKNOWN;
    case device_signals::SettingValue::DISABLED:
      return em::SettingValue::DISABLED;
    case device_signals::SettingValue::ENABLED:
      return em::SettingValue::ENABLED;
  }
}

em::ProfileSignalsReport::PasswordProtectionTrigger
TranslatePasswordProtectionTrigger(
    std::optional<safe_browsing::PasswordProtectionTrigger> trigger) {
  if (trigger == std::nullopt) {
    return em::ProfileSignalsReport::POLICY_UNSET;
  }
  switch (trigger.value()) {
    case safe_browsing::PasswordProtectionTrigger::PASSWORD_PROTECTION_OFF:
      return em::ProfileSignalsReport::PASSWORD_PROTECTION_OFF;
    case safe_browsing::PasswordProtectionTrigger::PASSWORD_REUSE:
      return em::ProfileSignalsReport::PASSWORD_REUSE;
    case safe_browsing::PasswordProtectionTrigger::PHISHING_REUSE:
      return em::ProfileSignalsReport::PHISHING_REUSE;
    case safe_browsing::PasswordProtectionTrigger::
        PASSWORD_PROTECTION_TRIGGER_MAX:
      NOTREACHED();
  }
}

em::ProfileSignalsReport::RealtimeUrlCheckMode TranslateRealtimeUrlCheckMode(
    enterprise_connectors::EnterpriseRealTimeUrlCheckMode mode) {
  switch (mode) {
    case enterprise_connectors::EnterpriseRealTimeUrlCheckMode::
        REAL_TIME_CHECK_DISABLED:
      return em::ProfileSignalsReport::DISABLED;
    case enterprise_connectors::EnterpriseRealTimeUrlCheckMode::
        REAL_TIME_CHECK_FOR_MAINFRAME_ENABLED:
      return em::ProfileSignalsReport::ENABLED_MAIN_FRAME;
  }
}

em::ProfileSignalsReport::SafeBrowsingLevel TranslateSafeBrowsingLevel(
    safe_browsing::SafeBrowsingState level) {
  switch (level) {
    case safe_browsing::SafeBrowsingState::NO_SAFE_BROWSING:
      return em::ProfileSignalsReport::NO_SAFE_BROWSING;
    case safe_browsing::SafeBrowsingState::STANDARD_PROTECTION:
      return em::ProfileSignalsReport::STANDARD_PROTECTION;
    case safe_browsing::SafeBrowsingState::ENHANCED_PROTECTION:
      return em::ProfileSignalsReport::ENHANCED_PROTECTION;
  }
}

em::AppBoundEncryptionState TranslateAppBoundEncryptionState(
    device_signals::AppBoundEncryptionState state) {
  switch (state) {
    case device_signals::AppBoundEncryptionState::kUnspecified:
      return em::APP_BOUND_ENCRYPTION_STATE_UNSPECIFIED;
    case device_signals::AppBoundEncryptionState::kEnabled:
      return em::APP_BOUND_ENCRYPTION_STATE_ENABLED;
    case device_signals::AppBoundEncryptionState::kDisabledByPolicy:
      return em::APP_BOUND_ENCRYPTION_STATE_DISABLED_BY_POLICY;
    case device_signals::AppBoundEncryptionState::kUnsupportedRoamingProfile:
      return em::APP_BOUND_ENCRYPTION_STATE_UNSUPPORTED_ROAMING_PROFILE;
    case device_signals::AppBoundEncryptionState::kUnsupportedInstallOrPath:
      return em::APP_BOUND_ENCRYPTION_STATE_UNSUPPORTED_INSTALL_OR_PATH;
    case device_signals::AppBoundEncryptionState::kServiceFailure:
      return em::APP_BOUND_ENCRYPTION_STATE_SERVICE_FAILURE;
  }
}

#if BUILDFLAG(IS_WIN)
std::unique_ptr<em::AntiVirusProduct> TranslateAvProduct(
    device_signals::AvProduct av_product) {
  auto av_product_in_report = std::make_unique<em::AntiVirusProduct>();
  switch (av_product.state) {
    case device_signals::AvProductState::kOn:
      av_product_in_report->set_state(em::AntiVirusProduct::ON);
      break;
    case device_signals::AvProductState::kOff:
      av_product_in_report->set_state(em::AntiVirusProduct::OFF);
      break;
    case device_signals::AvProductState::kSnoozed:
      av_product_in_report->set_state(em::AntiVirusProduct::SNOOZED);
      break;
    case device_signals::AvProductState::kExpired:
      av_product_in_report->set_state(em::AntiVirusProduct::EXPIRED);
      break;
  }

  av_product_in_report->set_display_name(av_product.display_name);

  return av_product_in_report;
}
#endif  // BUILDFLAG(IS_WIN)

namespace {

// Populates `signals_dict` with the security signals in
// `chrome_profile_report_request`. Returns false if the report doesn't contain
// a browser report for exactly one profile, in which case only the
// device-level signals are populated.
bool PopulateSecuritySignalsDict(
    const em::ChromeProfileReportRequest& chrome_profile_report_request,
    base::DictValue& signals_dict) {
  signals_dict.Set("Error", "No error found in report");

  if (chrome_profile_report_request.has_browser_device_identifier()) {
    auto browser_device_identifier =
        chrome_profile_report_request.browser_device_identifier();
    signals_dict.Set("display_name", browser_device_identifier.computer_name());
    signals_dict.Set("serial_number",
                     browser_device_identifier.serial_number());
    signals_dict.Set("host_name", browser_device_identifier.host_name());
  }

  if (chrome_profile_report_request.has_os_report()) {
    auto os_report = chrome_profile_report_request.os_report();
    signals_dict.Set("device_enrollment_domain",
                     os_report.device_enrollment_domain());
    signals_dict.Set("device_manufacturer", os_report.device_manufacturer());
    signals_dict.Set("device_model", os_report.device_model());
    signals_dict.Set("disk_encryption",
                     SettingValueToString(os_report.disk_encryption()));
    signals_dict.Set("mac_addresses",
                     RepeatedFieldptrToList(os_report.mac_addresses()));
    signals_dict.Set("operating_system", os_report.name());
    signals_dict.Set("os_firewall",
                     SettingValueToString(os_report.os_firewall()));
    signals_dict.Set("screen_lock_secured",
                     SettingValueToString(os_report.screen_lock_secured()));
    signals_dict.Set("system_dns_servers",
                     RepeatedFieldptrToList(os_report.system_dns_servers()));
    signals_dict.Set("os_version", os_report.version());

#if BUILDFLAG(IS_WIN)
    signals_dict.Set("machine_guid", os_report.machine_guid());
    signals_dict.Set("secure_boot_mode",
                     SettingValueToString(os_report.secure_boot_mode()));
    signals_dict.Set("windows_machine_domain",
                     os_report.windows_machine_domain());
    signals_dict.Set("windows_user_domain", os_report.windows_user_domain());

    base::ListValue anti_virus_list;
    for (auto antivirus_info : os_report.antivirus_info()) {
      anti_virus_list.Append(AvProductToDict(antivirus_info));
    }

    signals_dict.Set("antivirus_info", std::move(anti_virus_list));

    signals_dict.Set("hotfixes", RepeatedFieldptrToList(os_report.hotfixes()));
#elif BUILDFLAG(IS_LINUX)
    if (os_report.has_distribution_version()) {
      signals_dict.Set("distribution_version",
                       os_report.distribution_version());
    }
#elif BUILDFLAG(IS_ANDROID)
    signals_dict.Set("has_potentially_harmful_apps",
                     os_report.has_potentially_harmful_apps());
    signals_dict.Set("verified_apps_enabled",
                     os_report.verified_apps_enabled());
    signals_dict.Set("security_patch_ms",
                     base::NumberToString(os_report.security_patch_ms()));
#elif BUILDFLAG(IS_IOS)
    if (os_report.has_ios_specific_attributes() &&
        os_report.ios_specific_attributes().has_vendor_id()) {
      signals_dict.Set("vendor_id",
                       os_report.ios_specific_attributes().vendor_id());
    }
#endif
  }

  if (!chrome_profile_report_request.has_browser_report()) {
    return false;
  }

  auto browser_report = chrome_profile_report_request.browser_report();
  signals_dict.Set("browser_version", browser_report.browser_version());

  if (browser_report.chrome_user_profile_infos_size() != 1) {
    return false;
  }

  auto chrome_user_profile_info = browser_report.chrome_user_profile_infos(0);
  signals_dict.Set("profile_id", chrome_user_profile_info.profile_id());

  if (chrome_user_profile_info.has_profile_signals_report()) {
    auto profile_signals_report =
        chrome_user_profile_info.profile_signals_report();
    signals_dict.Set("built_in_dns_client_enabled",
                     profile_signals_report.built_in_dns_client_enabled());
    signals_dict.Set(
        "chrome_remote_desktop_app_blocked",
        profile_signals_report.chrome_remote_desktop_app_blocked());
    signals_dict.Set(
        "password_protection_warning_trigger",
        static_cast<int>(
            profile_signals_report.password_protection_warning_trigger()));
    signals_dict.Set("profile_enrollment_domain",
                     profile_signals_report.profile_enrollment_domain());
    signals_dict.Set(
        "realtime_url_check_mode",
        static_cast<int>(profile_signals_report.realtime_url_check_mode()));
    signals_dict.Set(
        "safe_browsing_protection_level",
        static_cast<int>(
            profile_signals_report.safe_browsing_protection_level()));
    signals_dict.Set("site_isolation_enabled",
                     profile_signals_report.site_isolation_enabled());
    if (profile_signals_report.has_app_bound_encryption_state()) {
      signals_dict.Set(
          "app_bound_encryption_state",
          static_cast<int>(
              profile_signals_report.app_bound_encryption_state()));
    }

    // Providers section
    signals_dict.Set("file_downloaded_providers",
                     RepeatedFieldptrToList(
                         profile_signals_report.file_downloaded_providers()));
    signals_dict.Set("file_attached_providers",
                     RepeatedFieldptrToList(
                         profile_signals_report.file_attached_providers()));
    signals_dict.Set("bulk_data_entry_providers",
                     RepeatedFieldptrToList(
                         profile_signals_report.bulk_data_entry_providers()));
    signals_dict.Set(
        "print_providers",
        RepeatedFieldptrToList(profile_signals_report.print_providers()));
    signals_dict.Set("security_event_providers",
                     RepeatedFieldptrToList(
                         profile_signals_report.security_event_providers()));

    signals_dict.Set("certificates_count",
                     chrome_user_profile_info.certificates_size());
    signals_dict.Set("certificates_were_truncated",
                     chrome_user_profile_info.certificates_were_truncated());

    if (chrome_profile_report_request.has_attestation_payload()) {
      auto attestation_payload =
          chrome_profile_report_request.attestation_payload();
      signals_dict.Set("attestation timestamp",
                       attestation_payload.timestamp());
      signals_dict.Set("attestation nonce", attestation_payload.nonce());
      // Do not print the attestation blob itself as it's too large to display
      // in logs.
      signals_dict.Set("attestation generation error",
                       attestation_payload.attestation_error());
    }
  }

  return true;
}

}  // namespace

std::string GetSecuritySignalsInReport(
    const em::ChromeProfileReportRequest& chrome_profile_report_request) {
  base::DictValue signals_dict;
  bool is_complete =
      PopulateSecuritySignalsDict(chrome_profile_report_request, signals_dict);
  // Incomplete reports are serialized compactly. This format is part of the
  // attestation content binding, so it must not change.
  int options = is_complete ? base::JSONWriter::OPTIONS_PRETTY_PRINT : 0;

  std::string signals_json;
  base::JSONWriter::WriteWithOptions(signals_dict, options, &signals_json);
  return signals_json;
}

base::DictValue GetSecuritySignalsDictInReport(
    const em::ChromeProfileReportRequest& chrome_profile_report_request,
    bool include_policy_summary) {
  base::DictValue signals_dict;
  PopulateSecuritySignalsDict(chrome_profile_report_request, signals_dict);

  if (include_policy_summary &&
      chrome_profile_report_request.has_browser_report()) {
    int policy_count = 0;
    for (const auto& profile_info :
         chrome_profile_report_request.browser_report()
             .chrome_user_profile_infos()) {
      policy_count += profile_info.chrome_policies_size();
    }
    if (policy_count > 0) {
      signals_dict.Set(
          "chrome_policies",
          base::StringPrintf("[%d %s collected but omitted for readability]",
                             policy_count,
                             policy_count == 1 ? "policy" : "policies"));
    }
  }

  return signals_dict;
}

bool IsUsableCertificateSelector(const base::Value& selector) {
  const base::DictValue* selector_dict = selector.GetIfDict();
  if (!selector_dict) {
    return false;
  }
  // An empty dictionary matches every certificate.
  if (selector_dict->empty()) {
    return true;
  }
  auto issuer_pattern =
      certificate_matching::CertificatePrincipalPattern::ParseFromOptionalDict(
          selector_dict->FindDict("ISSUER"), "CN", "L", "O", "OU");
  auto subject_pattern =
      certificate_matching::CertificatePrincipalPattern::ParseFromOptionalDict(
          selector_dict->FindDict("SUBJECT"), "CN", "L", "O", "OU");
  return !issuer_pattern.Empty() || !subject_pattern.Empty();
}

int GetCurrentContentBindingsVersion() {
  return 1;
}

void RecordReportGenerationErrorMetric(ReportGenerationError error) {
  static constexpr char kReportGenerationErrorMetricsName[] =
      "Enterprise.CloudReportingReportGenerationError";
  base::UmaHistogramEnumeration(kReportGenerationErrorMetricsName, error);
}

}  // namespace enterprise_reporting
