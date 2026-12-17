// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/policy/core/common/cloud/reporting_job_configuration_base.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/feature_list.h"
#include "base/functional/callback.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/metrics/histogram_functions.h"
#include "base/path_service.h"
#include "base/strings/string_util.h"
#include "base/values.h"
#include "components/enterprise/common/proto/synced_from_google3/chrome_reporting_entity.pb.h"
#include "components/policy/core/common/cloud/cloud_policy_util.h"
#include "components/policy/core/common/cloud/device_management_service.h"
#include "components/policy/core/common/cloud/dm_auth.h"
#include "components/policy/core/common/features.h"
#include "components/version_info/version_info.h"
#include "google_apis/google_api_keys.h"
#include "net/base/net_errors.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "url/gurl.h"

namespace policy {

// Strings for |DeviceDictionaryBuilder|.
const char
    ReportingJobConfigurationBase::DeviceDictionaryBuilder::kDeviceKey[] =
        "device";
const char ReportingJobConfigurationBase::DeviceDictionaryBuilder::kDMToken[] =
    "dmToken";
const char ReportingJobConfigurationBase::DeviceDictionaryBuilder::kClientId[] =
    "clientId";
const char
    ReportingJobConfigurationBase::DeviceDictionaryBuilder::kOSVersion[] =
        "osVersion";
const char
    ReportingJobConfigurationBase::DeviceDictionaryBuilder::kOSPlatform[] =
        "osPlatform";
const char ReportingJobConfigurationBase::DeviceDictionaryBuilder::kName[] =
    "name";
const char
    ReportingJobConfigurationBase::DeviceDictionaryBuilder::kDeviceFqdn[] =
        "deviceFqdn";
const char
    ReportingJobConfigurationBase::DeviceDictionaryBuilder::kNetworkName[] =
        "networkName";

// static
base::DictValue
ReportingJobConfigurationBase::DeviceDictionaryBuilder::BuildDeviceDictionary(
    const std::string& dm_token,
    const std::string& client_id,
    NetworkNameCache* network_name_cache) {
  base::DictValue device_dictionary;
  device_dictionary.Set(kDMToken, dm_token);
  device_dictionary.Set(kClientId, client_id);
  device_dictionary.Set(kOSVersion, GetOSVersion());
  device_dictionary.Set(kOSPlatform, GetOSPlatform());
  device_dictionary.Set(kName, GetDeviceName());
  if (base::FeatureList::IsEnabled(
          policy::features::kEnhancedSecurityEventFields)) {
    device_dictionary.Set(kDeviceFqdn, GetDeviceFqdn());
    device_dictionary.Set(kNetworkName, GetNetworkName(network_name_cache));
  }
  return device_dictionary;
}

// static
::chrome::cros::reporting::proto::Device
ReportingJobConfigurationBase::DeviceDictionaryBuilder::BuildDeviceProto(
    const std::string& dm_token,
    const std::string& client_id,
    NetworkNameCache* network_name_cache) {
  ::chrome::cros::reporting::proto::Device device;
  device.set_dm_token(dm_token);
  device.set_client_id(client_id);
  device.set_os_version(GetOSVersion());
  device.set_os_platform(GetOSPlatform());
  device.set_name(GetDeviceName());
  if (base::FeatureList::IsEnabled(
          policy::features::kEnhancedSecurityEventFields)) {
    device.set_device_fqdn(GetDeviceFqdn());
    device.set_network_name(GetNetworkName(network_name_cache));
  }
  return device;
}

// static
std::string
ReportingJobConfigurationBase::DeviceDictionaryBuilder::GetDMTokenPath() {
  return GetStringPath(kDMToken);
}

// static
std::string
ReportingJobConfigurationBase::DeviceDictionaryBuilder::GetClientIdPath() {
  return GetStringPath(kClientId);
}

// static
std::string
ReportingJobConfigurationBase::DeviceDictionaryBuilder::GetOSVersionPath() {
  return GetStringPath(kOSVersion);
}

// static
std::string
ReportingJobConfigurationBase::DeviceDictionaryBuilder::GetOSPlatformPath() {
  return GetStringPath(kOSPlatform);
}

// static
std::string
ReportingJobConfigurationBase::DeviceDictionaryBuilder::GetNamePath() {
  return GetStringPath(kName);
}

// static
std::string
ReportingJobConfigurationBase::DeviceDictionaryBuilder::GetDeviceFqdnPath() {
  return GetStringPath(kDeviceFqdn);
}

// static
std::string
ReportingJobConfigurationBase::DeviceDictionaryBuilder::GetNetworkNamePath() {
  return GetStringPath(kNetworkName);
}

// static
std::string
ReportingJobConfigurationBase::DeviceDictionaryBuilder::GetStringPath(
    std::string_view leaf_name) {
  return base::JoinString({kDeviceKey, leaf_name}, ".");
}

// Strings for |BrowserDictionaryBuilder|.
const char
    ReportingJobConfigurationBase::BrowserDictionaryBuilder::kBrowserKey[] =
        "browser";
const char
    ReportingJobConfigurationBase::BrowserDictionaryBuilder::kBrowserId[] =
        "browserId";
const char
    ReportingJobConfigurationBase::BrowserDictionaryBuilder::kUserAgent[] =
        "userAgent";
const char
    ReportingJobConfigurationBase::BrowserDictionaryBuilder::kMachineUser[] =
        "machineUser";
const char
    ReportingJobConfigurationBase::BrowserDictionaryBuilder::kChromeVersion[] =
        "chromeVersion";

// static
base::DictValue
ReportingJobConfigurationBase::BrowserDictionaryBuilder::BuildBrowserDictionary(
    bool include_device_info) {
  base::DictValue browser_dictionary;

  base::FilePath browser_id;
  if (base::PathService::Get(base::DIR_EXE, &browser_id)) {
    browser_dictionary.Set(kBrowserId, browser_id.AsUTF8Unsafe());
  }

  if (include_device_info) {
    browser_dictionary.Set(kMachineUser, GetOSUsername());
  }

  browser_dictionary.Set(kChromeVersion, version_info::GetVersionNumber());
  return browser_dictionary;
}

// static
::chrome::cros::reporting::proto::Browser
ReportingJobConfigurationBase::BrowserDictionaryBuilder::BuildBrowserProto(
    bool include_device_info) {
  ::chrome::cros::reporting::proto::Browser browser;
  base::FilePath browser_id;
  if (base::PathService::Get(base::DIR_EXE, &browser_id)) {
    browser.set_browser_id(browser_id.AsUTF8Unsafe());
  }

  if (include_device_info) {
    browser.set_machine_user(GetOSUsername());
  }

  browser.set_chrome_version(std::string(version_info::GetVersionNumber()));
  return browser;
}

// static
std::string
ReportingJobConfigurationBase::BrowserDictionaryBuilder::GetBrowserIdPath() {
  return GetStringPath(kBrowserId);
}

// static
std::string
ReportingJobConfigurationBase::BrowserDictionaryBuilder::GetUserAgentPath() {
  return GetStringPath(kUserAgent);
}

// static
std::string
ReportingJobConfigurationBase::BrowserDictionaryBuilder::GetMachineUserPath() {
  return GetStringPath(kMachineUser);
}

// static
std::string ReportingJobConfigurationBase::BrowserDictionaryBuilder::
    GetChromeVersionPath() {
  return GetStringPath(kChromeVersion);
}

// static
std::string
ReportingJobConfigurationBase::BrowserDictionaryBuilder::GetStringPath(
    std::string_view leaf_name) {
  return base::JoinString({kBrowserKey, leaf_name}, ".");
}

std::string ReportingJobConfigurationBase::GetPayload() {
  // Move context keys to the payload.
  if (context_.has_value()) {
    payload_.Merge(std::move(*context_));
    context_.reset();
  }

  // Allow children to mutate the payload if need be.
  UpdatePayloadBeforeGetInternal();

  std::string payload_string = base::WriteJson(payload_).value_or("");

  // Record UMA request payload size
  base::UmaHistogramCounts1M("Browser.ERP.SingleRequestPayloadSize",
                             payload_string.size());

  return payload_string;
}

bool ReportingJobConfigurationBase::IsExpectedResponseMimeType(
    std::string_view mime_type) const {
  if (base::FeatureList::IsEnabled(
          policy::features::kReportingAcceptExpectedMimeTypeFromProxy) &&
      mime_type == "application/json") {
    return true;
  }
  return JobConfigurationBase::IsExpectedResponseMimeType(mime_type);
}

std::string ReportingJobConfigurationBase::GetUmaName() {
  DCHECK(ShouldRecordUma());
  return GetUmaString() + GetJobTypeAsString(GetType());
}

DeviceManagementService::Job::RetryMethod
ReportingJobConfigurationBase::ShouldRetry(int response_code,
                                           const std::string& response_body) {
  // If the request wasn't successfully processed at all, resending it won't do
  // anything. Don't retry.
  if (response_code != DeviceManagementService::kSuccess) {
    return DeviceManagementService::Job::NO_RETRY;
  }

  // Allow child to determine if any portion of the message should be retried.
  return ShouldRetryInternal(response_code, response_body);
}

void ReportingJobConfigurationBase::OnBeforeRetry(
    int response_code,
    const std::string& response_body) {
  // If the request wasn't successful, don't try to retry.
  if (response_code != DeviceManagementService::kSuccess) {
    return;
  }

  OnBeforeRetryInternal(response_code, response_body);
}

void ReportingJobConfigurationBase::OnURLLoadComplete(
    DeviceManagementService::Job* job,
    int net_error,
    int response_code,
    const std::string& response_body) {
  std::optional<base::Value> response = base::JSONReader::Read(
      response_body, base::JSON_PARSE_CHROMIUM_EXTENSIONS);

  // Parse the response even if |response_code| is not a success since the
  // response data may contain an error message.
  // Map the net_error/response_code to a DeviceManagementStatus.
  DeviceManagementStatus status;
  if (net_error != net::OK) {
    status = DM_STATUS_REQUEST_FAILED;
  } else {
    switch (response_code) {
      case DeviceManagementService::kSuccess:
        status = DM_STATUS_SUCCESS;
        break;
      case DeviceManagementService::kInvalidArgument:
        status = DM_STATUS_REQUEST_INVALID;
        break;
      case DeviceManagementService::kInvalidAuthCookieOrDMToken:
        status = DM_STATUS_SERVICE_MANAGEMENT_TOKEN_INVALID;
        break;
      case DeviceManagementService::kDeviceManagementNotAllowed:
        status = DM_STATUS_SERVICE_MANAGEMENT_NOT_SUPPORTED;
        break;
      default:
        // Handle all unknown 5xx HTTP error codes as temporary and any other
        // unknown error as one that needs more time to recover.
        if (response_code >= 500 && response_code <= 599) {
          status = DM_STATUS_TEMPORARY_UNAVAILABLE;
        } else {
          status = DM_STATUS_HTTP_STATUS_ERROR;
        }
        break;
    }
  }

  auto response_dict = response && response->is_dict()
                           ? std::make_optional(std::move(*response).TakeDict())
                           : std::nullopt;
  std::move(callback_).Run(job, status, response_code,
                           std::move(response_dict));
}

DeviceManagementService::Job::RetryMethod
ReportingJobConfigurationBase::ShouldRetryInternal(
    int response_code,
    const std::string& response_body) {
  return JobConfigurationBase::ShouldRetry(response_code, response_body);
}

void ReportingJobConfigurationBase::OnBeforeRetryInternal(
    int response_code,
    const std::string& response_body) {}

void ReportingJobConfigurationBase::UpdatePayloadBeforeGetInternal() {}

GURL ReportingJobConfigurationBase::GetURL(int last_error) const {
  return GURL(server_url_);
}

ReportingJobConfigurationBase::ReportingJobConfigurationBase(
    JobType type,
    scoped_refptr<network::SharedURLLoaderFactory> factory,
    DMAuth auth_data,
    const std::string& server_url,
    UploadCompleteCallbackDeprecated callback)
    : JobConfigurationBase(type,
                           std::move(auth_data),
                           /*oauth_token=*/std::nullopt,
                           /*use_cookies=*/false,
                           factory),
      callback_(std::move(callback)),
      server_url_(server_url) {}

ReportingJobConfigurationBase::~ReportingJobConfigurationBase() = default;

void ReportingJobConfigurationBase::InitializePayloadWithDeviceInfo(
    const std::string& dm_token,
    const std::string& client_id,
    NetworkNameCache* network_name_cache) {
  payload_.Set(DeviceDictionaryBuilder::kDeviceKey,
               DeviceDictionaryBuilder::BuildDeviceDictionary(
                   dm_token, client_id, network_name_cache));
  InitializePayload(/*include_device_info=*/true);
}

void ReportingJobConfigurationBase::InitializePayloadWithoutDeviceInfo() {
  InitializePayload(/*include_device_info=*/false);
}

void ReportingJobConfigurationBase::InitializePayload(
    bool include_device_info) {
  AddParameter("key", google_apis::GetAPIKey());
  payload_.Set(
      BrowserDictionaryBuilder::kBrowserKey,
      BrowserDictionaryBuilder::BuildBrowserDictionary(include_device_info));
}

}  // namespace policy
