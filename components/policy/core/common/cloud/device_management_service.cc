// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/policy/core/common/cloud/device_management_service.h"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check_op.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/rand_util.h"
#include "base/strings/escape.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "build/build_config.h"
#include "components/policy/core/common/cloud/network_name_cache.h"
#include "components/policy/core/common/features.h"
#include "components/policy/core/common/policy_logger.h"
#include "components/policy/proto/device_management_backend.pb.h"
#include "net/base/load_flags.h"
#include "net/base/net_errors.h"
#include "net/base/proxy_chain.h"
#include "net/base/url_util.h"
#include "net/http/http_response_headers.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "url/gurl.h"

namespace em = enterprise_management;

namespace policy {

namespace {

const char kPostContentType[] = "application/protobuf";

// Maximum total retries (connection errors plus configuration-requested
// retries) must fit below the kRequestFailed UMA sentinel.
static_assert(2 * DeviceManagementService::kMaxRetries <
                  static_cast<int>(DMServerRequestSuccess::kRequestFailed),
              "Maximum retries must be less than 10 which is uma sample of "
              "request failed.");
static_assert(DeviceManagementService::kMaxRetries == 3,
              "Update DMServerConfigRetryResult when changing kMaxRetries.");

DMServerConfigRetryResult GetConfigRetrySuccessBucket(int config_retries) {
  switch (config_retries) {
    case 1:
      return DMServerConfigRetryResult::kSucceededAfter1Retry;
    case 2:
      return DMServerConfigRetryResult::kSucceededAfter2Retries;
    case 3:
      return DMServerConfigRetryResult::kSucceededAfter3Retries;
    default:
      NOTREACHED();
  }
}

// Delay after first unsuccessful upload attempt. After each additional failure,
// the delay increases exponentially. Can be changed for testing to prevent
// timeouts.
long g_retry_delay_ms = 10000;

bool IsProxyError(int net_error) {
  switch (net_error) {
    case net::ERR_PROXY_CONNECTION_FAILED:
    case net::ERR_TUNNEL_CONNECTION_FAILED:
    case net::ERR_PROXY_AUTH_UNSUPPORTED:
    case net::ERR_MANDATORY_PROXY_CONFIGURATION_FAILED:
    case net::ERR_PROXY_CERTIFICATE_INVALID:
    case net::ERR_SOCKS_CONNECTION_FAILED:
    case net::ERR_SOCKS_CONNECTION_HOST_UNREACHABLE:
      return true;
  }
  return false;
}

bool IsConnectionError(int net_error) {
  switch (net_error) {
    case net::ERR_NETWORK_CHANGED:
    case net::ERR_NAME_NOT_RESOLVED:
    case net::ERR_INTERNET_DISCONNECTED:
    case net::ERR_ADDRESS_UNREACHABLE:
    case net::ERR_CONNECTION_TIMED_OUT:
    case net::ERR_NAME_RESOLUTION_FAILED:
      return true;
  }
  return false;
}

bool FailedWithProxy(const DeviceManagementService::JobConfiguration& config,
                     const std::string& mime_type,
                     int response_code,
                     int net_error,
                     bool was_fetched_via_proxy) {
  if (IsProxyError(net_error)) {
    LOG_POLICY(WARNING, CBCM_ENROLLMENT)
        << "Proxy failed while contacting dmserver.";
    return true;
  }

  if (net_error == net::OK &&
      response_code == DeviceManagementService::kSuccess &&
      was_fetched_via_proxy && !config.IsExpectedResponseMimeType(mime_type)) {
    // The proxy server can be misconfigured but pointing to an existing
    // server that replies to requests. Try to recover if a successful
    // request that went through a proxy returns an unexpected mime type.
    LOG_POLICY(WARNING, CBCM_ENROLLMENT)
        << "Got bad mime-type in response from dmserver that was "
        << "fetched via a proxy.";
    return true;
  }

  return false;
}

std::string ResponseCodeToString(int response_code) {
  switch (response_code) {
    case DeviceManagementService::kSuccess:
      return "Success";
    case DeviceManagementService::kInvalidArgument:
      return "InvalidArgument";
    case DeviceManagementService::kInvalidAuthCookieOrDMToken:
      return "InvalidAuthCookieOrDMToken";
    case DeviceManagementService::kMissingLicenses:
      return "MissingLicenses";
    case DeviceManagementService::kDeviceManagementNotAllowed:
      return "DeviceManagementNotAllowed";
    case DeviceManagementService::kInvalidURL:
      return "InvalidURL";
    case DeviceManagementService::kInvalidSerialNumber:
      return "InvalidSerialNumber";
    case DeviceManagementService::kDomainMismatch:
      return "DomainMismatch";
    case DeviceManagementService::kDeviceIdConflict:
      return "DeviceIdConflict";
    case DeviceManagementService::kDeviceNotFound:
      return "DeviceNotFound";
    case DeviceManagementService::kPendingApproval:
      return "PendingApproval";
    case DeviceManagementService::kRequestTooLarge:
      return "RequestTooLarge";
    case DeviceManagementService::kConsumerAccountWithPackagedLicense:
      return "ConsumerAccountWithPackagedLicense";
    case DeviceManagementService::kTooManyRequests:
      return "TooManyRequests";
    case DeviceManagementService::kInternalServerError:
      return "InternalServerError";
    case DeviceManagementService::kServiceUnavailable:
      return "ServiceUnavailable";
    case DeviceManagementService::kPolicyNotFound:
      return "PolicyNotFound";
    case DeviceManagementService::kDeprovisioned:
      return "Deprovisioned";
    case DeviceManagementService::kArcDisabled:
      return "ArcDisabled";
    case DeviceManagementService::kInvalidDomainlessCustomer:
      return "InvalidDomainlessCustomer";
    case DeviceManagementService::kTosHasNotBeenAccepted:
      return "TosHasNotBeenAccepted";
    case DeviceManagementService::kIllegalAccountForPackagedEDULicense:
      return "IllegalAccountForPackagedEDULicense";
    case DeviceManagementService::kInvalidPackagedDeviceForKiosk:
      return "InvalidPackagedDeviceForKiosk";
    case DeviceManagementService::kOrgUnitEnrollmentLimitExceeded:
      return "OrgUnitEnrollmentLimitExceeded";
  }

  return base::NumberToString(response_code);
}

base::TimeDelta GetQueueSlotTimeout() {
  base::TimeDelta timeout = features::kDMServerRequestQueueSlotTimeout.Get();
  return (timeout.is_positive() && !timeout.is_inf())
             ? timeout
             : features::kDMServerRequestQueueSlotTimeout.default_value;
}

void RecordQueueWaitTime(
    DeviceManagementService::JobConfiguration::JobType type,
    base::TimeDelta wait_time) {
  base::UmaHistogramMediumTimes(
      base::StrCat(
          {"Enterprise.DMServerRequestQueueWaitTime.",
           DeviceManagementService::JobConfiguration::GetJobTypeAsString(
               type)}),
      wait_time);
}

void RecordQueueWatchdogEvicted(
    DeviceManagementService::JobConfiguration::JobType type,
    bool evicted) {
  base::UmaHistogramBoolean(
      base::StrCat(
          {"Enterprise.DMServerRequestQueueWatchdogEvicted.",
           DeviceManagementService::JobConfiguration::GetJobTypeAsString(
               type)}),
      evicted);
}

}  // namespace

// While these are declared as constexpr in the header file, they also need to
// be defined here so that references can be retrieved when needed.  For
// example, setting one of these constants as an argument to base::BindOnce()
// requires such a reference.
const int DeviceManagementService::kSuccess;
const int DeviceManagementService::kInvalidArgument;
const int DeviceManagementService::kInvalidAuthCookieOrDMToken;
const int DeviceManagementService::kMissingLicenses;
const int DeviceManagementService::kDeviceManagementNotAllowed;
const int DeviceManagementService::kInvalidURL;
const int DeviceManagementService::kInvalidSerialNumber;
const int DeviceManagementService::kDomainMismatch;
const int DeviceManagementService::kDeviceIdConflict;
const int DeviceManagementService::kDeviceNotFound;
const int DeviceManagementService::kPendingApproval;
const int DeviceManagementService::kRequestTooLarge;
const int DeviceManagementService::kConsumerAccountWithPackagedLicense;
const int DeviceManagementService::kTooManyRequests;
const int DeviceManagementService::kInternalServerError;
const int DeviceManagementService::kServiceUnavailable;
const int DeviceManagementService::kPolicyNotFound;
const int DeviceManagementService::kDeprovisioned;
const int DeviceManagementService::kArcDisabled;
const int DeviceManagementService::kInvalidDomainlessCustomer;
const int DeviceManagementService::kTosHasNotBeenAccepted;
const int DeviceManagementService::kIllegalAccountForPackagedEDULicense;
const int DeviceManagementService::kInvalidPackagedDeviceForKiosk;
const int DeviceManagementService::kOrgUnitEnrollmentLimitExceeded;

// LINT.IfChange(EnterpriseDMServerRequest)
// static
std::string DeviceManagementService::JobConfiguration::GetJobTypeAsString(
    JobType type) {
  // Please also update EnterpriseDMServerRequest in
  // tools/metrics/histograms/metadata/enterprise/histograms.xml when updating
  // this.
  //
  // Please keep sorted by returned string (case-insensitive).
  switch (type) {
    case DeviceManagementService::JobConfiguration::
        TYPE_ANDROID_MANAGEMENT_CHECK:
      return "AndroidManagementCheck";
    case DeviceManagementService::JobConfiguration::TYPE_API_AUTH_CODE_FETCH:
      return "ApiAuthCodeFetch";
    case DeviceManagementService::JobConfiguration::TYPE_ATTRIBUTE_UPDATE:
      return "AttributeUpdate";
    case DeviceManagementService::JobConfiguration::
        TYPE_ATTRIBUTE_UPDATE_PERMISSION:
      return "AttributeUpdatePermission";
    case DeviceManagementService::JobConfiguration::TYPE_AUTO_ENROLLMENT:
      return "AutoEnrollment";
    case DeviceManagementService::JobConfiguration::
        TYPE_BROWSER_UPLOAD_PUBLIC_KEY:
      return "BrowserUploadPublicKey";
    case DeviceManagementService::JobConfiguration::
        TYPE_CERT_BASED_REGISTRATION:
      return "CertBasedRegistration";
    case DeviceManagementService::JobConfiguration::
        TYPE_CERT_PROVISIONING_REQUEST:
      return "CertProvisioningRequest";
    case DeviceManagementService::JobConfiguration::TYPE_CHECK_USER_ACCOUNT:
      return "CheckUserAccount";
    case DeviceManagementService::JobConfiguration::TYPE_CHROME_DESKTOP_REPORT:
      return "ChromeDesktopReport";
    case DeviceManagementService::JobConfiguration::TYPE_CHROME_OS_USER_REPORT:
      return "ChromeOsUserReport";
    case DeviceManagementService::JobConfiguration::TYPE_CHROME_PROFILE_REPORT:
      return "ChromeProfileReport";
    case DeviceManagementService::JobConfiguration::TYPE_DEVICE_STATE_RETRIEVAL:
      return "DeviceStateRetrieval";
    case DeviceManagementService::JobConfiguration::TYPE_GCM_ID_UPDATE:
      return "GcmIdUpdate";
    case DeviceManagementService::JobConfiguration::
        TYPE_INITIAL_ENROLLMENT_STATE_RETRIEVAL:
      return "InitialEnrollmentStateRetrieval";
    case DeviceManagementService::JobConfiguration::TYPE_INVALID:
      return "Invalid";
    case DeviceManagementService::JobConfiguration::TYPE_OIDC_REGISTRATION:
      return "OidcRegistration";
    case DeviceManagementService::JobConfiguration::TYPE_POLICY_FETCH:
      return "PolicyFetch";
    case DeviceManagementService::JobConfiguration::
        TYPE_PSM_HAS_DEVICE_STATE_REQUEST:
      return "PSMDeviceStateRequest";
    case DeviceManagementService::JobConfiguration::TYPE_REQUEST_SAML_URL:
      return "PublicSamlUserRequest";
    case DeviceManagementService::JobConfiguration::TYPE_REGISTRATION:
      return "Registration";
    case DeviceManagementService::JobConfiguration::TYPE_REMOTE_COMMANDS:
      return "RemoteCommands";
    case DeviceManagementService::JobConfiguration::TYPE_RENEW_DM_TOKEN:
      return "RenewDmToken";
    // Type TOKEN_ENROLLMENT was renamed to BROWSER_REGISTRATION when device
    // token-based enrollment was added, but unfortunately we have to keep the
    // stringified job type as "TokenEnrollment" because this string defines
    // an UMA metric.
    case DeviceManagementService::JobConfiguration::TYPE_BROWSER_REGISTRATION:
      return "TokenEnrollment";
    case DeviceManagementService::JobConfiguration::TYPE_UNREGISTRATION:
      return "Unregistration";
    case DeviceManagementService::JobConfiguration::TYPE_UPLOAD_CERTIFICATE:
      return "UploadCertificate";
    case DeviceManagementService::JobConfiguration::
        TYPE_UPLOAD_ENCRYPTED_REPORT:
      return "UploadEncryptedReport";
    case DeviceManagementService::JobConfiguration::TYPE_UPLOAD_EUICC_INFO:
      return "UploadEuiccInfo";
    case DeviceManagementService::JobConfiguration::
        TYPE_UPLOAD_POLICY_VALIDATION_REPORT:
      return "UploadPolicyValidationReport";
    case DeviceManagementService::JobConfiguration::
        TYPE_UPLOAD_REAL_TIME_REPORT:
      return "UploadrealtimeReport";
    case DeviceManagementService::JobConfiguration::TYPE_UPLOAD_STATUS:
      return "UploadStatus";
    case DeviceManagementService::JobConfiguration::
        TYPE_USER_MANAGEMENT_STATUS_AND_POLICIES:
      return "UserManagementStatusAndPolicies";
    case DeviceManagementService::JobConfiguration::
        TYPE_TOKEN_BASED_DEVICE_REGISTRATION:
      return "TokenBasedDeviceRegistration";
    case DeviceManagementService::JobConfiguration::
        TYPE_UPLOAD_FM_REGISTRATION_TOKEN:
      return "UploadFmRegistrationToken";
    case DeviceManagementService::JobConfiguration::
        TYPE_POLICY_AGENT_REGISTRATION:
      return "PolicyAgentRegistration";
    // TODO(b/263367348): Remove the Active Directory types below, after they're
    // removed from the corresponding enum.
    case DeviceManagementService::JobConfiguration::
        TYPE_ACTIVE_DIRECTORY_ENROLL_PLAY_USER:
    case DeviceManagementService::JobConfiguration::
        TYPE_ACTIVE_DIRECTORY_PLAY_ACTIVITY:
      NOTREACHED() << "Invalid job type: " << type;
    case DeviceManagementService::JobConfiguration::
        TYPE_DETERMINE_PROMOTION_ELIGIBILITY:
      return "DeterminePromotionEligibility";
    case DeviceManagementService::JobConfiguration::
        TYPE_GENERATE_CHROME_PROFILE_CHALLENGE:
      return "GenerateChromeProfileChallenge";
  }
}
// LINT.ThenChange(//tools/metrics/histograms/metadata/enterprise/histograms.xml:EnterpriseDMServerRequest)

std::optional<DeviceManagementService::JobConfiguration::QueueingInfo>
DeviceManagementService::JobConfiguration::GetQueueingInfo() const {
  return std::nullopt;
}

JobConfigurationBase::JobConfigurationBase(
    JobType type,
    DMAuth auth_data,
    std::optional<std::string> oauth_token,
    bool use_cookies,
    scoped_refptr<network::SharedURLLoaderFactory> factory)
    : type_(type),
      factory_(factory),
      auth_data_(std::move(auth_data)),
      oauth_token_(std::move(oauth_token)),
      use_cookies_(use_cookies) {
  CHECK(!auth_data_.has_oauth_token()) << "Use |oauth_token| instead";

#if !BUILDFLAG(IS_IOS)
  if (oauth_token_ && auth_data_.token_type() != DMAuthTokenType::kOidc) {
    // Put the oauth token in the query parameters for platforms that are not
    // iOS. On iOS we are trying the oauth token in the request headers
    // (crbug.com/1312158). We might want to use the iOS approach on all
    // platforms at some point.
    AddParameter(dm_protocol::kParamOAuthToken, *oauth_token_);
  }
#endif
}

JobConfigurationBase::~JobConfigurationBase() = default;

JobConfigurationBase::JobType JobConfigurationBase::GetType() {
  return type_;
}

const JobConfigurationBase::ParameterMap&
JobConfigurationBase::GetQueryParams() {
  return query_params_;
}

void JobConfigurationBase::AddParameter(const std::string& name,
                                        const std::string& value) {
  query_params_[name] = value;
}

const DMAuth& JobConfigurationBase::GetAuth() const {
  return auth_data_;
}

std::string JobConfigurationBase::GetContentType() {
  return kPostContentType;
}

bool JobConfigurationBase::IsExpectedResponseMimeType(
    std::string_view mime_type) const {
  return mime_type == "application/x-protobuffer";
}

bool JobConfigurationBase::AreCookiesUsed() {
  return use_cookies_;
}

scoped_refptr<network::SharedURLLoaderFactory>
JobConfigurationBase::GetUrlLoaderFactory() {
  return factory_;
}

net::NetworkTrafficAnnotationTag
JobConfigurationBase::GetTrafficAnnotationTag() {
  switch (type_) {
    case DeviceManagementService::JobConfiguration::TYPE_REGISTRATION:
    case DeviceManagementService::JobConfiguration::
        TYPE_CERT_BASED_REGISTRATION:
    case DeviceManagementService::JobConfiguration::TYPE_BROWSER_REGISTRATION:
    case DeviceManagementService::JobConfiguration::TYPE_OIDC_REGISTRATION:
    case DeviceManagementService::JobConfiguration::
        TYPE_TOKEN_BASED_DEVICE_REGISTRATION:
    case DeviceManagementService::JobConfiguration::TYPE_CHECK_USER_ACCOUNT:
    case DeviceManagementService::JobConfiguration::TYPE_UNREGISTRATION:
    case DeviceManagementService::JobConfiguration::TYPE_UPLOAD_CERTIFICATE:
      return net::DefineNetworkTrafficAnnotation("device_management_enrollment",
                                                 R"(
        semantics {
          sender: "Cloud Policy"
          description:
            "Communication with the Cloud Policy backend to enroll/unenroll "
            "the browser or device or a specific profile for management. This "
            "establishes the trust relationship and fetches the initial "
            "management tokens."
          trigger:
            "User signs into a managed account, an enrollment token is "
            "present on the machine, or a managed profile flow is initiated."
          data:
            "Machine name, OS details (version, architecture), browser "
            "version, enrollment or authentication tokens, and a unique "
            "Client/Device ID."
          user_data {
            type: ACCESS_TOKEN
            type: DEVICE_ID
            type: HW_OS_INFO
          }
          destination: GOOGLE_OWNED_SERVICE
          last_reviewed: "2026-04-29"
          internal {
            contacts {
              email: "cbe-eng@google.com"
            }
          }
        }
        policy {
          cookies_allowed: NO
          setting:
            "This feature cannot be controlled by Chrome settings, but users "
            "can sign out of Chrome to prevent signin-based management."
          policy_exception_justification:
            "Must be configured explicitly by the admin."
        })");

    case DeviceManagementService::JobConfiguration::TYPE_UPLOAD_STATUS:
    case DeviceManagementService::JobConfiguration::TYPE_CHROME_DESKTOP_REPORT:
    case DeviceManagementService::JobConfiguration::TYPE_CHROME_PROFILE_REPORT:
      return net::DefineNetworkTrafficAnnotation("device_management_reporting",
                                                 R"(
        semantics {
          sender: "Cloud Policy"
          description:
            "Sends periodic status reports, browser/profile inventory data, "
            "and telemetry from the managed browser to the Cloud Policy "
            "backend."
          trigger:
            "Periodic inventory timers (e.g., every 24 hours) or status "
            "upload triggers."
          data:
            "Browser and profile inventory (extension IDs, versions), basic "
            "system telemetry (CPU/RAM usage), and device/authentication "
            "identifiers."
          user_data {
            type: ACCESS_TOKEN
            type: DEVICE_ID
            type: PROFILE_DATA
            type: USAGE_AND_PERFORMANCE_METRICS
          }
          destination: GOOGLE_OWNED_SERVICE
          legacy_api_url: "https://m.google.com/devicemanagement/data/api"
          last_reviewed: "2026-12-09"
          internal {
            contacts {
              email: "cbe-eng@google.com"
            }
          }
        }
        policy {
          cookies_allowed: NO
          setting:
            "This feature cannot be controlled by Chrome settings, but users "
            "can sign out of Chrome to prevent signin-based management."
          policy_exception_justification:
            "Must be configured explicitly by the admin."
        })");

    case DeviceManagementService::JobConfiguration::
        TYPE_UPLOAD_REAL_TIME_REPORT:
    case DeviceManagementService::JobConfiguration::
        TYPE_UPLOAD_ENCRYPTED_REPORT:
      return net::DefineNetworkTrafficAnnotation(
          "device_management_realtime_and_encrypted_reporting", R"(
        semantics {
          sender: "Cloud Policy"
          description:
            "Sends real-time security events and encrypted reporting records "
            "from the managed browser to the Chrome Reporting API."
          trigger:
            "Immediate triggers from security events (e.g., data loss "
            "prevention or malware detection triggers) or scheduled encrypted "
            "reporting uploads."
          data:
            "Security event metadata (URLs, file hashes, user names), "
            "encrypted reporting payloads, and authentication/device "
            "identifiers."
          user_data {
            type: ACCESS_TOKEN
            type: DEVICE_ID
            type: PROFILE_DATA
            type: USAGE_AND_PERFORMANCE_METRICS
            type: SENSITIVE_URL
            type: FILE_DATA
          }
          destination: GOOGLE_OWNED_SERVICE
          api_service_name: "chromereporting-pa.googleapis.com"
          last_reviewed: "2026-12-09"
          internal {
            contacts {
              email: "cbe-eng@google.com"
            }
          }
        }
        policy {
          cookies_allowed: NO
          setting:
            "This feature cannot be controlled by Chrome settings, but users "
            "can sign out of Chrome to prevent signin-based management."
          policy_exception_justification:
            "Must be configured explicitly by the admin."
        })");

    case DeviceManagementService::JobConfiguration::TYPE_REMOTE_COMMANDS:
      return net::DefineNetworkTrafficAnnotation(
          "device_management_remote_commands", R"(
        semantics {
          sender: "Cloud Policy"
          description:
            "Communication used to receive and report results for remote "
            "management commands issued by administrators, such as clearing "
            "browsing data or forcing extension updates."
          trigger:
            "Periodic polling by the client or a push notification 'nudge' "
            "from the server."
          data:
            "The result and status of executing the remote command (e.g., "
            "success or failure with error details)."
          user_data {
            type: ACCESS_TOKEN
            type: DEVICE_ID
          }
          destination: GOOGLE_OWNED_SERVICE
          last_reviewed: "2026-04-29"
          internal {
            contacts {
              email: "cbe-eng@google.com"
            }
          }
        }
        policy {
          cookies_allowed: NO
          setting:
            "This feature cannot be controlled by Chrome settings, but users "
            "can sign out of Chrome to disable it."
          chrome_policy {
            BrowserSignin {
              policy_options {mode: MANDATORY}
              BrowserSignin: 0
            }
          }
        })");

    // TODO: crbug.com/507736506 - Separate these into granular annotations.
    case DeviceManagementService::JobConfiguration::TYPE_POLICY_FETCH:
    case DeviceManagementService::JobConfiguration::
        TYPE_UPLOAD_POLICY_VALIDATION_REPORT:
    case DeviceManagementService::JobConfiguration::
        TYPE_BROWSER_UPLOAD_PUBLIC_KEY:
    case DeviceManagementService::JobConfiguration::TYPE_API_AUTH_CODE_FETCH:
    case DeviceManagementService::JobConfiguration::
        TYPE_DETERMINE_PROMOTION_ELIGIBILITY:
    case DeviceManagementService::JobConfiguration::
        TYPE_GENERATE_CHROME_PROFILE_CHALLENGE:
    case DeviceManagementService::JobConfiguration::
        TYPE_USER_MANAGEMENT_STATUS_AND_POLICIES:
    case DeviceManagementService::JobConfiguration::TYPE_GCM_ID_UPDATE:
    case DeviceManagementService::JobConfiguration::
        TYPE_UPLOAD_FM_REGISTRATION_TOKEN:
    case DeviceManagementService::JobConfiguration::TYPE_REQUEST_SAML_URL:
    case DeviceManagementService::JobConfiguration::TYPE_INVALID:
    // TODO: crbug.com/507736506 - These are platform-specific
    // (ChromeOS/Android) and should be annotated appropriately.
    case DeviceManagementService::JobConfiguration::TYPE_AUTO_ENROLLMENT:
    case DeviceManagementService::JobConfiguration::TYPE_DEVICE_STATE_RETRIEVAL:
    case DeviceManagementService::JobConfiguration::
        TYPE_ATTRIBUTE_UPDATE_PERMISSION:
    case DeviceManagementService::JobConfiguration::TYPE_ATTRIBUTE_UPDATE:
    case DeviceManagementService::JobConfiguration::
        TYPE_ANDROID_MANAGEMENT_CHECK:
    case DeviceManagementService::JobConfiguration::
        TYPE_ACTIVE_DIRECTORY_ENROLL_PLAY_USER:
    case DeviceManagementService::JobConfiguration::
        TYPE_ACTIVE_DIRECTORY_PLAY_ACTIVITY:
    case DeviceManagementService::JobConfiguration::
        TYPE_INITIAL_ENROLLMENT_STATE_RETRIEVAL:
    case DeviceManagementService::JobConfiguration::TYPE_CHROME_OS_USER_REPORT:
    case DeviceManagementService::JobConfiguration::
        TYPE_CERT_PROVISIONING_REQUEST:
    case DeviceManagementService::JobConfiguration::
        TYPE_PSM_HAS_DEVICE_STATE_REQUEST:
    case DeviceManagementService::JobConfiguration::TYPE_UPLOAD_EUICC_INFO:
    case DeviceManagementService::JobConfiguration::
        TYPE_POLICY_AGENT_REGISTRATION:
    case DeviceManagementService::JobConfiguration::TYPE_RENEW_DM_TOKEN:
      return net::DefineNetworkTrafficAnnotation("device_management_service",
                                                 R"(
        semantics {
          sender: "Cloud Policy"
          description:
            "Communication with the Cloud Policy backend, used to check for "
            "the existence of cloud policy for the signed-in account, and to "
            "load/update cloud policy if it exists. Also used to register "
            "for push notifications and for various other management tasks."
          trigger:
            "Sign in to Chrome, enroll for Chrome Browser Cloud Management, "
            "periodic refreshes, or when push notification tokens change."
          data:
            "Authentication tokens, device identifiers, push notification "
            "tokens, and other diagnostic information."
          user_data {
            type: ACCESS_TOKEN
            type: DEVICE_ID
            type: HW_OS_INFO
          }
          destination: GOOGLE_OWNED_SERVICE
          last_reviewed: "2026-04-29"
          internal {
            contacts {
              email: "cbe-eng@google.com"
            }
          }
        }
        policy {
          cookies_allowed: YES
          cookies_store: "user"
          setting:
            "This feature cannot be controlled by Chrome settings, but users "
            "can sign out of Chrome to disable it."
          chrome_policy {
            BrowserSignin {
              policy_options {mode: MANDATORY}
              BrowserSignin: 0
            }
          }
        })");
  }
}

std::unique_ptr<network::ResourceRequest>
JobConfigurationBase::GetResourceRequest(bool bypass_proxy, int last_error) {
  auto rr = std::make_unique<network::ResourceRequest>();

  // Build the URL for the request, including parameters.
  GURL url = GetURL(last_error);
  for (ParameterMap::const_iterator entry(query_params_.begin());
       entry != query_params_.end(); ++entry) {
    url = net::AppendQueryParameter(url, entry->first, entry->second);
  }

  rr->url = std::move(url);
  rr->method = "POST";
  rr->load_flags =
      net::LOAD_DISABLE_CACHE | (bypass_proxy ? net::LOAD_BYPASS_PROXY : 0);

  if (use_cookies_) {
    rr->credentials_mode = network::mojom::CredentialsMode::kInclude;
    rr->site_for_cookies = net::SiteForCookies::FromUrl(rr->url);
  } else {
    rr->credentials_mode = network::mojom::CredentialsMode::kOmit;
  }

  // Disable secure DNS for requests related to device management to allow for
  // recovery in the event of a misconfigured secure DNS policy.
  rr->trusted_params = network::ResourceRequest::TrustedParams();
  rr->trusted_params->disable_secure_dns = true;

#if BUILDFLAG(IS_IOS)
  // Put the oauth token in the request headers on iOS. We might want
  // to use this approach on the other platforms at some point. This approach
  // will be tried first on iOS (crbug.com/1312158). Technically, the
  // DMServer should already be able to handle the oauth token in the
  // request headers, but we prefer to try the approach on iOS first to
  // avoid breaking the other platforms with unexpected issues.
  if (oauth_token_ && !oauth_token_->empty()) {
    rr->headers.SetHeader(dm_protocol::kAuthHeader,
                          base::StrCat({dm_protocol::kOAuthTokenHeaderPrefix,
                                        " ", *oauth_token_}));
  }
#endif

  // If auth data is specified, use it to build the request.
  switch (auth_data_.token_type()) {
    case DMAuthTokenType::kNoAuth:
      break;
    case DMAuthTokenType::kDm:
      rr->headers.SetHeader(dm_protocol::kAuthHeader,
                            std::string(dm_protocol::kDMTokenAuthHeaderPrefix) +
                                auth_data_.dm_token());
      break;
    case DMAuthTokenType::kEnrollment:
      rr->headers.SetHeader(
          dm_protocol::kAuthHeader,
          std::string(dm_protocol::kEnrollmentTokenAuthHeaderPrefix) +
              auth_data_.enrollment_token());
      break;
    case DMAuthTokenType::kOauth:
      // OAuth token is transferred as a HTTP query parameter.
      break;
    case DMAuthTokenType::kOidc:
      if (oauth_token_ && !oauth_token_.value().empty()) {
        rr->headers.SetHeader(
            dm_protocol::kAuthHeader,
            base::StrCat({dm_protocol::kOidcAuthHeaderPrefix,
                          dm_protocol::kOidcAuthTokenHeaderPrefix,
                          *oauth_token_, ",",
                          dm_protocol::kOidcIdTokenHeaderPrefix,
                          auth_data_.oidc_id_token()}));
      } else {
        rr->headers.SetHeader(
            dm_protocol::kAuthHeader,
            base::StrCat({dm_protocol::kOidcAuthHeaderPrefix,
                          dm_protocol::kOidcEncryptedUserInfoPrefix,
                          auth_data_.oidc_id_token()}));
      }
      break;
  }

  return rr;
}

bool JobConfigurationBase::ShouldRecordUma() const {
  return true;
}

DeviceManagementService::Job::RetryMethod JobConfigurationBase::ShouldRetry(
    int response_code,
    const std::string& response_body) {
  // By default, no need to retry based on the contents of the response.
  return DeviceManagementService::Job::NO_RETRY;
}

std::optional<base::TimeDelta> JobConfigurationBase::GetTimeoutDuration() {
  return timeout_;
}

// A device management service job implementation.
class DeviceManagementService::JobImpl : public Job {
 public:
  JobImpl(const scoped_refptr<base::SequencedTaskRunner>& task_runner,
          std::unique_ptr<JobConfiguration> config,
          base::WeakPtr<DeviceManagementService> service)
      : config_(std::move(config)),
        task_runner_(task_runner),
        service_(std::move(service)) {}
  JobImpl(const JobImpl&) = delete;
  JobImpl& operator=(const JobImpl&) = delete;
  ~JobImpl() override;

  void Start();
  base::WeakPtr<JobImpl> GetWeakPtr() { return weak_ptr_factory_.GetWeakPtr(); }

  std::optional<JobConfiguration::QueueingInfo> GetQueueingInfo() const {
    return config_->GetQueueingInfo();
  }
  JobConfiguration::JobType GetJobType() const { return config_->GetType(); }
  void SetActiveLease(std::string scope_key, uint64_t lease_id) {
    active_lease_scope_ = std::move(scope_key);
    active_lease_id_ = lease_id;
  }
  void ClearActiveLease() {
    active_lease_scope_.reset();
    active_lease_id_ = 0;
  }
  void SetPendingQueueScope(std::string scope_key) {
    pending_queue_scope_ = std::move(scope_key);
  }
  void ClearPendingQueueScope() { pending_queue_scope_.reset(); }

 private:
  friend class JobForTesting;

  void CreateUrlLoader();
  void ReleaseLeaseIfHeld();
  void OnRetryTimerFired();

  // Callback for `SimpleURLLoader`. Extracts data from |response_body| and
  // |url_loader_| and passes it on to |OnURLLoaderCompleteInternal|.
  void OnURLLoaderComplete(std::optional<std::string> response_body);

  // Interprets URL loading data and either schedules a retry or hands the data
  // off to |HandleResponseData|.
  RetryMethod OnURLLoaderCompleteInternal(const std::string& response_body,
                                          const std::string& mime_type,
                                          int net_error,
                                          int response_code,
                                          bool was_fetched_via_proxy,
                                          bool is_test = false);
  // Logs failed jobs an jobs that succeeded after retry.
  // Then hands the response data off to |config_|.
  RetryMethod HandleResponseData(const std::string& response_body,
                                 const std::string& mime_type,
                                 int net_error,
                                 int response_code,
                                 bool was_fetched_via_proxy);
  RetryMethod ShouldRetry(const std::string& response_body,
                          const std::string& mime_type,
                          int response_code,
                          int net_error,
                          bool was_fetched_via_proxy);
  base::TimeDelta GetRetryDelay(RetryMethod method) const;
  void RecordConfigRetryResultUma(bool succeeded) const;
  int total_retries() const {
    return connection_retries_count_ + config_retries_count_;
  }

  std::unique_ptr<JobConfiguration> config_;
  bool bypass_proxy_ = false;

  // Number of times that this job has been retried due to connection errors.
  int connection_retries_count_ = 0;

  // Number of times that this job has been retried per JobConfiguration.
  int config_retries_count_ = 0;

  // Network error code passed of last call to HandleResponseData().
  int last_error_ = 0;

  std::unique_ptr<network::SimpleURLLoader> url_loader_;
  scoped_refptr<base::SequencedTaskRunner> task_runner_;
  base::WeakPtr<DeviceManagementService> service_;
  // Scope key and lease ID for the slot currently held by this job.
  // `active_lease_id_` is 0 when no lease is held (valid lease IDs start at 1)
  // and is non-zero if and only if `active_lease_scope_` is populated.
  std::optional<std::string> active_lease_scope_;
  uint64_t active_lease_id_ = 0;
  std::optional<std::string> pending_queue_scope_;
  SEQUENCE_CHECKER(sequence_checker_);
  base::WeakPtrFactory<JobImpl> weak_ptr_factory_{this};
};

DeviceManagementService::JobImpl::~JobImpl() {
  ReleaseLeaseIfHeld();
  if (pending_queue_scope_ && service_) {
    std::string scope = std::move(*pending_queue_scope_);
    pending_queue_scope_.reset();
    service_->RemovePendingQueuedJob(scope, this);
  }
}

void DeviceManagementService::JobImpl::ReleaseLeaseIfHeld() {
  if (!active_lease_scope_) {
    return;
  }
  std::string scope = std::move(*active_lease_scope_);
  uint64_t lease_id = active_lease_id_;
  active_lease_scope_.reset();
  active_lease_id_ = 0;
  if (service_) {
    service_->ReleaseScopeLease(scope, lease_id, config_->GetType());
  }
}

void DeviceManagementService::JobImpl::OnRetryTimerFired() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!service_) {
    return;
  }
  if (active_lease_scope_) {
    Start();
  } else {
    service_->OnJobRetryReady(this);
  }
}

void DeviceManagementService::JobImpl::CreateUrlLoader() {
  auto rr = config_->GetResourceRequest(bypass_proxy_, last_error_);
  auto annotation = config_->GetTrafficAnnotationTag();
  url_loader_ = network::SimpleURLLoader::Create(std::move(rr), annotation);
  url_loader_->AttachStringForUpload(config_->GetPayload(),
                                     config_->GetContentType());
  url_loader_->SetAllowHttpErrorResults(true);
  if (config_->GetTimeoutDuration()) {
    url_loader_->SetTimeoutDuration(config_->GetTimeoutDuration().value());
  }
}

void DeviceManagementService::JobImpl::OnURLLoaderComplete(
    std::optional<std::string> response_body) {
  int response_code = 0;
  bool was_fetched_via_proxy = false;
  std::string mime_type;
  if (url_loader_->ResponseInfo()) {
    was_fetched_via_proxy =
        url_loader_->ResponseInfo()->proxy_chain.IsValid() &&
        !url_loader_->ResponseInfo()->proxy_chain.is_direct();
    mime_type = url_loader_->ResponseInfo()->mime_type;
    if (url_loader_->ResponseInfo()->headers) {
      response_code = url_loader_->ResponseInfo()->headers->response_code();
    }
  }

  OnURLLoaderCompleteInternal(std::move(response_body).value_or(""), mime_type,
                              url_loader_->NetError(), response_code,
                              was_fetched_via_proxy);
}

DeviceManagementService::Job::RetryMethod
DeviceManagementService::JobImpl::OnURLLoaderCompleteInternal(
    const std::string& response_body,
    const std::string& mime_type,
    int net_error,
    int response_code,
    bool was_fetched_via_proxy,
    bool is_test) {
  RetryMethod retry_method =
      ShouldRetry(response_body, mime_type, response_code, net_error,
                  was_fetched_via_proxy);

  if (retry_method == Job::NO_RETRY) {
    // Release the slot before invoking the completion callback so re-entrant
    // jobs do not see this finishing job as still holding the lease.
    ReleaseLeaseIfHeld();
    HandleResponseData(response_body, mime_type, net_error, response_code,
                       was_fetched_via_proxy);
    return retry_method;
  }

  config_->OnBeforeRetry(response_code, response_body);
  const base::TimeDelta retry_delay = GetRetryDelay(retry_method);
  LOG_POLICY(WARNING, CBCM_ENROLLMENT)
      << "Request of type "
      << JobConfiguration::GetJobTypeAsString(config_->GetType())
      << " failed (net_error = " << net::ErrorToString(net_error) << " ("
      << net_error
      << "), response_code = " << ResponseCodeToString(response_code) << "( "
      << response_code << ")), retrying in " << retry_delay.InMilliseconds()
      << "ms.";
  if (!is_test) {
    // Release the slot during delayed backoff so waiting jobs can proceed.
    // Immediate retries retain their active lease (if not watchdog-evicted) so
    // they are not preempted before retrying.
    if (retry_method == Job::RETRY_WITH_DELAY) {
      ReleaseLeaseIfHeld();
    }
    if (GetQueueingInfo().has_value() &&
        base::FeatureList::IsEnabled(
            features::kQueueContendingDMServerRequests)) {
      task_runner_->PostDelayedTask(
          FROM_HERE,
          base::BindOnce(&DeviceManagementService::JobImpl::OnRetryTimerFired,
                         GetWeakPtr()),
          retry_delay);
      return retry_method;
    }
    task_runner_->PostDelayedTask(
        FROM_HERE,
        base::BindOnce(&DeviceManagementService::JobImpl::Start, GetWeakPtr()),
        retry_delay);
  }
  return retry_method;
}

DeviceManagementService::Job::RetryMethod
DeviceManagementService::JobImpl::HandleResponseData(
    const std::string& response_body,
    const std::string& mime_type,
    int net_error,
    int response_code,
    bool was_fetched_via_proxy) {
  if (net_error != net::OK) {
    if (config_->ShouldRecordUma()) {
      // Using histogram functions which allows runtime histogram name.
      base::UmaHistogramEnumeration(config_->GetUmaName(),
                                    DMServerRequestSuccess::kRequestFailed);
      RecordConfigRetryResultUma(/*succeeded=*/false);
    }
    LOG_POLICY(WARNING, CBCM_ENROLLMENT)
        << "Request of type "
        << JobConfiguration::GetJobTypeAsString(config_->GetType())
        << " failed (net_error = " << net::ErrorToString(net_error) << " ("
        << net_error << ")).";
    config_->OnURLLoadComplete(this, net_error, response_code, std::string());
    return RetryMethod::NO_RETRY;
  }

  if (response_code != kSuccess) {
    LOG_POLICY(WARNING, CBCM_ENROLLMENT)
        << "Request of type "
        << JobConfiguration::GetJobTypeAsString(config_->GetType())
        << " failed (response_code = " << ResponseCodeToString(response_code)
        << " (" << response_code << ")).";
    if (config_->ShouldRecordUma()) {
      base::UmaHistogramEnumeration(config_->GetUmaName(),
                                    DMServerRequestSuccess::kRequestError);
      base::UmaHistogramSparse(
          base::StrCat(
              {"Enterprise.DMServerResponseCode.",
               JobConfiguration::GetJobTypeAsString(config_->GetType())}),
          response_code);
      RecordConfigRetryResultUma(/*succeeded=*/false);
    }
  } else {
    // Success with total_retries() retries.
    const int retries = total_retries();
    if (retries) {
      LOG_POLICY(WARNING, CBCM_ENROLLMENT)
          << "Request of type "
          << JobConfiguration::GetJobTypeAsString(config_->GetType())
          << " succeeded after " << retries << " retries.";
    }
    if (config_->ShouldRecordUma()) {
      base::UmaHistogramExactLinear(
          config_->GetUmaName(), retries,
          static_cast<int>(DMServerRequestSuccess::kMaxValue) + 1);
      RecordConfigRetryResultUma(/*succeeded=*/true);
    }
  }

  config_->OnURLLoadComplete(this, net_error, response_code, response_body);
  return NO_RETRY;
}

DeviceManagementService::Job::RetryMethod
DeviceManagementService::JobImpl::ShouldRetry(const std::string& response_body,
                                              const std::string& mime_type,
                                              int response_code,
                                              int net_error,
                                              bool was_fetched_via_proxy) {
  last_error_ = net_error;
  if (!bypass_proxy_ && FailedWithProxy(*config_, mime_type, response_code,
                                        net_error, was_fetched_via_proxy)) {
    // Retry the job immediately if it failed due to a broken proxy, by
    // bypassing the proxy on the next try.
    bypass_proxy_ = true;
    return RETRY_IMMEDIATELY;
  }

  // Early device policy fetches on ChromeOS and Auto-Enrollment checks are
  // often interrupted during ChromeOS startup when network is not yet ready.
  // Allowing the fetcher to retry once after that is enough to recover; allow
  // it to retry up to 3 times just in case.
  if (IsConnectionError(net_error) && connection_retries_count_ < kMaxRetries) {
    ++connection_retries_count_;
    if (config_->GetType() ==
        DeviceManagementService::JobConfiguration::TYPE_POLICY_FETCH) {
      // We must not delay when retrying policy fetch, because it is a blocking
      // call when logging in.
      return RETRY_IMMEDIATELY;
    }
    return RETRY_WITH_DELAY;
  }

  // The request didn't fail due to a retryable network error, or the limit of
  // network retry attempts has been reached. Ask the config if the response
  // should be retried.
  if (config_retries_count_ < kMaxRetries) {
    RetryMethod retry_method =
        config_->ShouldRetry(response_code, response_body);
    if (retry_method != NO_RETRY) {
      ++config_retries_count_;
      if (config_->ShouldRecordUma() && net_error == net::OK &&
          response_code != 0) {
        base::UmaHistogramSparse(
            base::StrCat(
                {"Enterprise.DMServerRetryResponseCode.",
                 JobConfiguration::GetJobTypeAsString(config_->GetType())}),
            response_code);
      }
      return retry_method;
    }
  }

  return NO_RETRY;
}

void DeviceManagementService::JobImpl::RecordConfigRetryResultUma(
    bool succeeded) const {
  if (config_retries_count_ == 0) {
    return;
  }
  const DMServerConfigRetryResult result =
      succeeded ? GetConfigRetrySuccessBucket(config_retries_count_)
                : DMServerConfigRetryResult::kFailed;
  base::UmaHistogramEnumeration(
      base::StrCat({"Enterprise.DMServerConfigRetryResult.",
                    JobConfiguration::GetJobTypeAsString(config_->GetType())}),
      result);
}

base::TimeDelta DeviceManagementService::JobImpl::GetRetryDelay(
    RetryMethod method) const {
  switch (method) {
    case RETRY_WITH_DELAY: {
      CHECK_GT(total_retries(), 0);
      const int exponent = std::min(total_retries(), kMaxRetries) - 1;
      const base::TimeDelta max_delay =
          base::Milliseconds(int64_t{g_retry_delay_ms} << exponent);
      // Apply 50% downward jitter ([50%, 100%) of the exponential delay) to
      // desynchronize concurrent client retries (e.g. HTTP 429 bursts).
      return max_delay.is_positive()
                 ? base::RandTimeDelta(max_delay / 2, max_delay)
                 : base::TimeDelta();
    }
    case RETRY_IMMEDIATELY:
      return base::TimeDelta();
    case NO_RETRY:
      NOTREACHED();
  }
}

// Per-scope serialization state owned by `DeviceManagementService` for a single
// browser or profile scope key: tracks the active lease holder, its watchdog
// timer, and queued waiters awaiting dispatch.
struct DeviceManagementService::ScopeQueue {
  // Metadata for a job waiting in `pending`, ordered by `(priority,
  // sequence_number)`.
  struct PendingQueueEntry {
    base::WeakPtr<JobImpl> job;
    JobConfiguration::QueuePriority priority;
    uint64_t sequence_number = 0;
    base::TimeTicks enqueue_time;
  };

  ScopeQueue() = default;
  ScopeQueue(const ScopeQueue&) = delete;
  ScopeQueue& operator=(const ScopeQueue&) = delete;
  ScopeQueue(ScopeQueue&&) = delete;
  ScopeQueue& operator=(ScopeQueue&&) = delete;
  ~ScopeQueue() = default;

  // Current slot holder and its lease ID. `active_lease_id` is 0 when no lease
  // is active (valid lease IDs start at 1) and is non-zero while a lease is
  // held for `active_job`.
  base::WeakPtr<JobImpl> active_job;
  uint64_t active_lease_id = 0;
  base::OneShotTimer watchdog_timer;
  std::vector<PendingQueueEntry> pending;
};

DeviceManagementService::~DeviceManagementService() = default;

DeviceManagementService::JobForTesting::JobForTesting() = default;
DeviceManagementService::JobForTesting::JobForTesting(JobImpl* job_impl)
    : job_impl_(job_impl ? job_impl->GetWeakPtr() : base::WeakPtr<JobImpl>{}) {}
DeviceManagementService::JobForTesting::JobForTesting(const JobForTesting&) =
    default;
DeviceManagementService::JobForTesting::JobForTesting(
    JobForTesting&&) noexcept = default;
DeviceManagementService::JobForTesting&
DeviceManagementService::JobForTesting::operator=(const JobForTesting&) =
    default;
DeviceManagementService::JobForTesting&
DeviceManagementService::JobForTesting::operator=(JobForTesting&&) noexcept =
    default;
DeviceManagementService::JobForTesting::~JobForTesting() = default;

bool DeviceManagementService::JobForTesting::IsActive() const {
  return job_impl_.get();
}

void DeviceManagementService::JobForTesting::Deactivate() {
  return job_impl_.reset();
}

DeviceManagementService::JobConfiguration*
DeviceManagementService::JobForTesting::GetConfigurationForTesting() const {
  CHECK(IsActive());
  return job_impl_.get()->config_.get();
}

DeviceManagementService::Job::RetryMethod
DeviceManagementService::JobForTesting::SetResponseForTesting(
    int net_error,
    int response_code,
    const std::string& response_body,
    const std::string& mime_type,
    bool was_fetched_via_proxy) {
  CHECK(IsActive());
  return job_impl_.get()->OnURLLoaderCompleteInternal(
      response_body, mime_type, net_error, response_code, was_fetched_via_proxy,
      /*is_test=*/true);
}

std::pair<std::unique_ptr<DeviceManagementService::Job>,
          DeviceManagementService::JobForTesting>
DeviceManagementService::CreateJobForTesting(
    std::unique_ptr<JobConfiguration> config) {
  CHECK(config);
  auto job =
      std::make_unique<JobImpl>(task_runner_, std::move(config), GetWeakPtr());
  JobForTesting job_for_testing(job.get());  // IN-TEST
  return std::make_pair(std::move(job), std::move(job_for_testing));
}

const scoped_refptr<base::SequencedTaskRunner> DeviceManagementService::GetTaskRunnerForTesting() {
  return task_runner_;
}

std::unique_ptr<DeviceManagementService::Job>
DeviceManagementService::CreateJob(std::unique_ptr<JobConfiguration> config) {
  CHECK(config);
  std::unique_ptr<JobImpl> job =
      std::make_unique<JobImpl>(task_runner_, std::move(config), GetWeakPtr());
  AddJob(job.get());
  return job;
}

void DeviceManagementService::ScheduleInitialization(
    int64_t delay_milliseconds) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (initialized_) {
    return;
  }
  task_runner_->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(&DeviceManagementService::Initialize,
                     weak_ptr_factory_.GetWeakPtr()),
      base::Milliseconds(delay_milliseconds));
}

void DeviceManagementService::Initialize() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (initialized_) {
    return;
  }
  initialized_ = true;

  StartQueuedJobs();
}

void DeviceManagementService::Shutdown() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  weak_ptr_factory_.InvalidateWeakPtrs();
  queued_jobs_.clear();
  scope_queues_.clear();
}

void DeviceManagementService::SetNetworkNameCache(
    std::unique_ptr<NetworkNameCache> network_name_cache) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  network_name_cache_ = std::move(network_name_cache);
}

DeviceManagementService::DeviceManagementService(
    std::unique_ptr<Configuration> configuration)
    : configuration_(std::move(configuration)),
      initialized_(false),
      task_runner_(base::SequencedTaskRunner::GetCurrentDefault()) {
  DCHECK(configuration_);
}

void DeviceManagementService::JobImpl::Start() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  CreateUrlLoader();
  url_loader_->DownloadToStringOfUnboundedSizeUntilCrashAndDie(
      config_->GetUrlLoaderFactory().get(),
      base::BindOnce(&DeviceManagementService::JobImpl::OnURLLoaderComplete,
                     GetWeakPtr()));
}

// static
void DeviceManagementService::SetRetryDelayForTesting(long retry_delay_ms) {
  CHECK_GE(retry_delay_ms, 0);
  g_retry_delay_ms = retry_delay_ms;
}

void DeviceManagementService::AddJob(JobImpl* job) {
  if (initialized_) {
    EnqueueOrStartJob(job);
  } else {
    queued_jobs_.push_back(job->GetWeakPtr());
  }
}

base::WeakPtr<DeviceManagementService> DeviceManagementService::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

void DeviceManagementService::StartQueuedJobs() {
  DCHECK(initialized_);
  JobQueue jobs_to_start;
  jobs_to_start.swap(queued_jobs_);
  auto has_queueing_info = [](const base::WeakPtr<JobImpl>& job) {
    return job && job->GetQueueingInfo().has_value();
  };
  // Sort startup-buffered jobs by priority before dispatching so a
  // higher-priority job buffered later acquires the scope slot first. Only
  // query the feature when at least one scoped job is buffered to avoid
  // activating Finch studies on unmanaged clients.
  if (jobs_to_start.size() >= 2 &&
      std::ranges::any_of(jobs_to_start, has_queueing_info) &&
      base::FeatureList::IsEnabled(
          features::kQueueContendingDMServerRequests)) {
    auto priority_rank = [](const base::WeakPtr<JobImpl>& job) -> int {
      if (!job) {
        return std::numeric_limits<int>::max();
      }
      std::optional<JobConfiguration::QueueingInfo> info =
          job->GetQueueingInfo();
      if (!info) {
        return -1;
      }
      return static_cast<int>(info->priority);
    };
    std::stable_sort(jobs_to_start.begin(), jobs_to_start.end(),
                     [&priority_rank](const base::WeakPtr<JobImpl>& a,
                                      const base::WeakPtr<JobImpl>& b) {
                       return priority_rank(a) < priority_rank(b);
                     });
  }
  for (auto& job : jobs_to_start) {
    if (job.get()) {
      EnqueueOrStartJob(job.get());
    }
  }
}

void DeviceManagementService::EnqueueOrStartJob(JobImpl* job) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::optional<JobConfiguration::QueueingInfo> info = job->GetQueueingInfo();
  if (!info || !base::FeatureList::IsEnabled(
                   features::kQueueContendingDMServerRequests)) {
    job->Start();
    return;
  }

  std::unique_ptr<ScopeQueue>& scope_queue_ptr = scope_queues_[info->scope_key];
  if (!scope_queue_ptr) {
    scope_queue_ptr = std::make_unique<ScopeQueue>();
  }
  ScopeQueue& scope_queue = *scope_queue_ptr;
  // Start immediately only if the scope is idle and has no queued waiters;
  // otherwise enqueue so re-entrant jobs arriving before a posted
  // `PumpScopeQueue` cannot jump ahead of existing waiters.
  if (!scope_queue.active_job && scope_queue.pending.empty()) {
    GrantScopeLeaseAndStart(info->scope_key, scope_queue, job,
                            /*wait_time=*/base::TimeDelta());
    return;
  }

  job->SetPendingQueueScope(info->scope_key);
  scope_queue.pending.push_back(ScopeQueue::PendingQueueEntry{
      job->GetWeakPtr(), info->priority, ++next_sequence_number_,
      base::TimeTicks::Now()});
  if (!scope_queue.active_job) {
    // Schedule a pump in case the active job was already cleared while waiters
    // remain queued.
    task_runner_->PostTask(
        FROM_HERE,
        base::BindOnce(&DeviceManagementService::PumpScopeQueue,
                       weak_ptr_factory_.GetWeakPtr(), info->scope_key));
  }
}

void DeviceManagementService::OnJobRetryReady(JobImpl* job) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(initialized_);
  EnqueueOrStartJob(job);
}

void DeviceManagementService::GrantScopeLeaseAndStart(
    const std::string& scope_key,
    ScopeQueue& scope_queue,
    JobImpl* job,
    base::TimeDelta wait_time) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (job->GetJobType() != JobConfiguration::TYPE_INVALID) {
    RecordQueueWaitTime(job->GetJobType(), wait_time);
  }

  const uint64_t lease_id = ++next_lease_id_;
  scope_queue.active_job = job->GetWeakPtr();
  scope_queue.active_lease_id = lease_id;
  job->SetActiveLease(scope_key, lease_id);
  scope_queue.watchdog_timer.Start(
      FROM_HERE, GetQueueSlotTimeout(),
      base::BindOnce(&DeviceManagementService::OnScopeWatchdogTimeout,
                     weak_ptr_factory_.GetWeakPtr(), scope_key, lease_id));
  job->Start();
}

void DeviceManagementService::ReleaseScopeLease(
    const std::string& scope_key,
    uint64_t lease_id,
    JobConfiguration::JobType job_type) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = scope_queues_.find(scope_key);
  // Defensive guard: ignore a release whose lease ID is no longer active
  // (watchdog eviction already clears the evicted job's lease).
  if (it == scope_queues_.end() || it->second->active_lease_id != lease_id) {
    return;
  }

  ScopeQueue& scope_queue = *it->second;
  scope_queue.watchdog_timer.Stop();
  scope_queue.active_job.reset();
  scope_queue.active_lease_id = 0;

  if (job_type != JobConfiguration::TYPE_INVALID) {
    RecordQueueWatchdogEvicted(job_type, /*evicted=*/false);
  }

  if (scope_queue.pending.empty()) {
    scope_queues_.erase(it);
    return;
  }

  // Post rather than starting inline to avoid re-entering job callbacks from
  // inside completion or job destruction.
  task_runner_->PostTask(
      FROM_HERE, base::BindOnce(&DeviceManagementService::PumpScopeQueue,
                                weak_ptr_factory_.GetWeakPtr(), scope_key));
}

void DeviceManagementService::RemovePendingQueuedJob(
    const std::string& scope_key,
    JobImpl* job) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = scope_queues_.find(scope_key);
  if (it == scope_queues_.end()) {
    return;
  }

  ScopeQueue& scope_queue = *it->second;
  std::erase_if(scope_queue.pending,
                [job](const ScopeQueue::PendingQueueEntry& entry) {
                  return !entry.job || entry.job.get() == job;
                });
  if (!scope_queue.active_job && scope_queue.pending.empty()) {
    scope_queues_.erase(it);
  }
}

void DeviceManagementService::OnScopeWatchdogTimeout(
    const std::string& scope_key,
    uint64_t lease_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = scope_queues_.find(scope_key);
  if (it == scope_queues_.end() || it->second->active_lease_id != lease_id) {
    return;
  }

  // Evict the lease without canceling the slow in-flight request; clearing the
  // job's lease ensures its eventual completion cannot release a newer holder.
  ScopeQueue& scope_queue = *it->second;
  if (JobImpl* evicted_job = scope_queue.active_job.get()) {
    if (evicted_job->GetJobType() != JobConfiguration::TYPE_INVALID) {
      RecordQueueWatchdogEvicted(evicted_job->GetJobType(), /*evicted=*/true);
    }
    evicted_job->ClearActiveLease();
  }
  scope_queue.active_job.reset();
  scope_queue.active_lease_id = 0;

  PumpScopeQueue(scope_key);
}

void DeviceManagementService::PumpScopeQueue(const std::string& scope_key) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = scope_queues_.find(scope_key);
  if (it == scope_queues_.end()) {
    return;
  }

  ScopeQueue& scope_queue = *it->second;
  if (scope_queue.active_job) {
    return;
  }

  std::erase_if(
      scope_queue.pending,
      [](const ScopeQueue::PendingQueueEntry& entry) { return !entry.job; });
  if (scope_queue.pending.empty()) {
    scope_queues_.erase(it);
    return;
  }

  // Pick the highest-priority pending job (smallest enum value), breaking ties
  // in FIFO order by `sequence_number`.
  auto best_it =
      std::min_element(scope_queue.pending.begin(), scope_queue.pending.end(),
                       [](const ScopeQueue::PendingQueueEntry& a,
                          const ScopeQueue::PendingQueueEntry& b) {
                         if (a.priority != b.priority) {
                           return a.priority < b.priority;
                         }
                         return a.sequence_number < b.sequence_number;
                       });

  ScopeQueue::PendingQueueEntry next_entry = std::move(*best_it);
  scope_queue.pending.erase(best_it);

  JobImpl* next_job = next_entry.job.get();
  next_job->ClearPendingQueueScope();
  GrantScopeLeaseAndStart(scope_key, scope_queue, next_job,
                          base::TimeTicks::Now() - next_entry.enqueue_time);
}

}  // namespace policy
