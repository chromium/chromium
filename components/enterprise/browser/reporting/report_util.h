// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ENTERPRISE_BROWSER_REPORTING_REPORT_UTIL_H_
#define COMPONENTS_ENTERPRISE_BROWSER_REPORTING_REPORT_UTIL_H_

#include <string>

#include "base/values.h"
#include "build/build_config.h"
#include "components/device_signals/core/browser/signals_types.h"
#include "components/policy/proto/device_management_backend.pb.h"

#if BUILDFLAG(IS_WIN)
#include "components/device_signals/core/common/win/win_types.h"
#endif  // BUILDFLAG(IS_WIN)

#include "net/base/backoff_entry.h"

namespace enterprise_reporting {

extern const net::BackoffEntry::Policy kDefaultReportUploadBackoffPolicy;

// Represents the error of a report generation attempt.
// tools/metrics/histograms/metadata/enterprise/enums.xml.
// LINT.IfChange(ReportGenerationError)
enum class ReportGenerationError {
  kProfileEmptyReport = 0,  // Profile report generation failed.
  kBrowserEmptyReport,  // Browser report generation failed.
  kMaxValue = kBrowserEmptyReport
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/enterprise/enums.xml:EnterpriseCloudReportingReportGenerationError)

// Returns the obfusted `file_path` string with SHA256 algorithm.
std::string ObfuscateFilePath(const std::string& file_path);

enterprise_management::SettingValue TranslateSettingValue(
    device_signals::SettingValue setting_value);

enterprise_management::ProfileSignalsReport::PasswordProtectionTrigger
TranslatePasswordProtectionTrigger(
    std::optional<safe_browsing::PasswordProtectionTrigger> trigger);

enterprise_management::ProfileSignalsReport::RealtimeUrlCheckMode
TranslateRealtimeUrlCheckMode(
    enterprise_connectors::EnterpriseRealTimeUrlCheckMode mode);

enterprise_management::ProfileSignalsReport::SafeBrowsingLevel
TranslateSafeBrowsingLevel(safe_browsing::SafeBrowsingState level);

enterprise_management::AppBoundEncryptionState TranslateAppBoundEncryptionState(
    device_signals::AppBoundEncryptionState state);

#if BUILDFLAG(IS_WIN)
std::unique_ptr<enterprise_management::AntiVirusProduct> TranslateAvProduct(
    device_signals::AvProduct av_product);
#endif  // BUILDFLAG(IS_WIN)

// Utility function to convert report proto to readable, JSON format that
// contains security signals-related fields only. Only
// `ChromeProfileReportRequest` is currently supported.
std::string GetSecuritySignalsInReport(
    const enterprise_management::ChromeProfileReportRequest&
        chrome_profile_report_request);

// Returns the security signals in `chrome_profile_report_request`, with the
// same fields as `GetSecuritySignalsInReport()`. If `include_policy_summary` is
// true, a summary of the policies included in the report is also added. This
// is meant for debugging surfaces (e.g. chrome://connectors-internals) and must
// not be used for the report's attestation payload.
base::DictValue GetSecuritySignalsDictInReport(
    const enterprise_management::ChromeProfileReportRequest&
        chrome_profile_report_request,
    bool include_policy_summary = false);

// Returns whether `selector`, an entry of the
// SecuritySignalsClientCertificatesSelectors policy, selects client
// certificates. Only dictionaries are used. An empty dictionary matches every
// certificate, like an empty AutoSelectCertificateForUrls filter. Any other
// dictionary needs a non-empty ISSUER or SUBJECT pattern, so a selector with
// keys but no usable ISSUER or SUBJECT value (such as only unknown keys, or
// only empty or non-string values) is skipped instead of matching every
// certificate.
bool IsUsableCertificateSelector(const base::Value& selector);

void RecordReportGenerationErrorMetric(ReportGenerationError error);

}  // namespace enterprise_reporting

#endif  // COMPONENTS_ENTERPRISE_BROWSER_REPORTING_REPORT_UTIL_H_
