// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_POLICY_CORE_COMMON_CLOUD_REPORTING_JOB_CONFIGURATION_BASE_H_
#define COMPONENTS_POLICY_CORE_COMMON_CLOUD_REPORTING_JOB_CONFIGURATION_BASE_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "base/functional/callback.h"
#include "base/values.h"
#include "components/policy/core/common/cloud/cloud_policy_constants.h"
#include "components/policy/core/common/cloud/device_management_service.h"
#include "components/policy/policy_export.h"

namespace chrome::cros::reporting::proto {
class Browser;
class Device;
class UploadEventsRequest;
}  // namespace chrome::cros::reporting::proto

namespace policy {

class DMAuth;
class NetworkNameCache;

// Base for common elements in JobConfigurations for the Reporting pipeline.
// Ensures the following elements are added to each request.
// Device dictionary:
// "device": {
//   "dmToken": "abcdef1234",
//   "clientId": "abcdef1234",
//   "osVersion": "10.0.0.0",
//   "osPlatform": "Windows",
//   "name": "George"
// }
//
// Browser dictionary:
// "browser": {
//   "browserId": "abcdef1234",
//   "chromeVersion": "10.0.0.0",
//   "machineUser": "abcdef1234"
// }
class POLICY_EXPORT ReportingJobConfigurationBase
    : public JobConfigurationBase {
 public:
  // Callback used once the job is complete.
  using UploadCompleteCallback = base::OnceCallback<void(
      DeviceManagementService::Job* job,
      DeviceManagementStatus status,
      int response_code,
      std::optional<base::DictValue>,
      const ::chrome::cros::reporting::proto::UploadEventsRequest&)>;

  // DEPRECATED: Callback used once the job is complete (JSON format).
  using UploadCompleteCallbackDeprecated =
      base::OnceCallback<void(DeviceManagementService::Job* job,
                              DeviceManagementStatus status,
                              int response_code,
                              std::optional<base::DictValue>)>;

  // Builds a Device dictionary for uploading information about the device to
  // the server.
  class POLICY_EXPORT DeviceDictionaryBuilder {
   public:
    // Dictionary Key Name
    static const char kDeviceKey[];

    // `network_name_cache` is used to report the network name when enhanced
    // security event fields are enabled. It may be null.
    static base::DictValue BuildDeviceDictionary(
        const std::string& dm_token,
        const std::string& client_id,
        NetworkNameCache* network_name_cache);
    static ::chrome::cros::reporting::proto::Device BuildDeviceProto(
        const std::string& dm_token,
        const std::string& client_id,
        NetworkNameCache* network_name_cache);

    static std::string GetDMTokenPath();
    static std::string GetClientIdPath();
    static std::string GetOSVersionPath();
    static std::string GetOSPlatformPath();
    static std::string GetNamePath();
    static std::string GetDeviceFqdnPath();
    static std::string GetNetworkNamePath();

   private:
    static std::string GetStringPath(std::string_view leaf_name);

    // Keys used in Device dictionary.
    static const char kDMToken[];
    static const char kClientId[];
    static const char kOSVersion[];
    static const char kOSPlatform[];
    static const char kName[];
    static const char kDeviceFqdn[];
    static const char kNetworkName[];
  };

  // Builds a Browser dictionary for uploading information about the browser to
  // the server.
  class POLICY_EXPORT BrowserDictionaryBuilder {
   public:
    // Dictionary Key Name
    static const char kBrowserKey[];

    static base::DictValue BuildBrowserDictionary(bool include_device_info);

    static ::chrome::cros::reporting::proto::Browser BuildBrowserProto(
        bool include_device_info);

    static std::string GetBrowserIdPath();
    static std::string GetUserAgentPath();
    static std::string GetMachineUserPath();
    static std::string GetChromeVersionPath();

   private:
    static std::string GetStringPath(std::string_view leaf_name);

    // Keys used in Browser dictionary.
    static const char kBrowserId[];
    static const char kUserAgent[];
    static const char kMachineUser[];
    static const char kChromeVersion[];
  };

  ReportingJobConfigurationBase(const ReportingJobConfigurationBase&) = delete;
  ReportingJobConfigurationBase& operator=(
      const ReportingJobConfigurationBase&) = delete;

  // DeviceManagementService::JobConfiguration
  std::string GetPayload() override;
  bool IsExpectedResponseMimeType(std::string_view mime_type) const override;
  std::string GetUmaName() override;
  DeviceManagementService::Job::RetryMethod ShouldRetry(
      int response_code,
      const std::string& response_body) override;
  void OnBeforeRetry(int reponse_code,
                     const std::string& response_body) override;
  void OnURLLoadComplete(DeviceManagementService::Job* job,
                         int net_error,
                         int response_code,
                         const std::string& response_body) override;
  GURL GetURL(int last_error) const override;

 protected:
  // |type| indicates which type of job.
  // |callback| will be called on upload completion.
  ReportingJobConfigurationBase(
      JobType type,
      scoped_refptr<network::SharedURLLoaderFactory> factory,
      DMAuth auth_data,
      const std::string& server_url,
      UploadCompleteCallbackDeprecated callback);
  ~ReportingJobConfigurationBase() override;

  // Allows children to determine if a retry should be done.
  virtual DeviceManagementService::Job::RetryMethod ShouldRetryInternal(
      int response_code,
      const std::string& response_body);

  // Allows children to perform actions before a retry.
  virtual void OnBeforeRetryInternal(int response_code,
                                     const std::string& response_body);

  // Allows children to provide final mutations to |payload_| before completion
  // of |GetPayload| call.
  virtual void UpdatePayloadBeforeGetInternal();

  // Returns an identifying string for UMA.
  virtual std::string GetUmaString() const = 0;

  // Initializes request payload including the "device" and
  // "browser.machineUser" fields (see comment at the top of the file).
  // `network_name_cache` may be null.
  void InitializePayloadWithDeviceInfo(const std::string& dm_token,
                                       const std::string& client_id,
                                       NetworkNameCache* network_name_cache);

  // Initializes request payload without the "device" and "browser.machineUser"
  // fields.
  void InitializePayloadWithoutDeviceInfo();

  base::DictValue payload_;

  // Available to set additional fields by the child. An example of a context
  // being generated can be seen with the ::reporting::GetContext function. Once
  // |GetPayload| is called, |context_| will be merged into the payload and
  // reset.
  std::optional<base::DictValue> context_;

  UploadCompleteCallbackDeprecated callback_;

 private:
  // Initializes request payload except for the "device" field. If
  // |include_device_info| is false, the "browser.machineUser" field (see
  // comment at the top of the file) is excluded from the payload.
  void InitializePayload(bool include_device_info);

  const std::string server_url_;
};

}  // namespace policy

#endif  // COMPONENTS_POLICY_CORE_COMMON_CLOUD_REPORTING_JOB_CONFIGURATION_BASE_H_
