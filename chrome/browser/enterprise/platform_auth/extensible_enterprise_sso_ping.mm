// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/enterprise/platform_auth/extensible_enterprise_sso_ping.h"

#import <AuthenticationServices/AuthenticationServices.h>
#import <Foundation/Foundation.h>

#include <optional>
#include <string>
#include <string_view>

#include "base/check.h"
#include "base/json/json_reader.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/string_util.h"
#include "base/strings/sys_string_conversions.h"
#include "base/values.h"
#include "chrome/browser/enterprise/platform_auth/extensible_enterprise_sso_metadata.h"
#include "components/policy/core/common/policy_logger.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_util.h"

namespace {

using enterprise_auth::kPingFailureReasonHistogram;
using enterprise_auth::PingSsoFailureReason;

constexpr NSString* kProtocolVersionKey = @"chrome_sso_protocol_ver";
constexpr NSString* kProtocolVersion = @"1";
constexpr NSString* kAuthHeadersField = @"chrome_sso_auth_headers";

void RecordFailureReason(PingSsoFailureReason reason) {
  base::UmaHistogramEnumeration(kPingFailureReasonHistogram, reason);
}

// Returns whether `response` is a successful SSO response. Header fields are
// looked up with `valueForHTTPHeaderField:` because it matches names
// case-insensitively.
bool ValidateResponse(NSHTTPURLResponse* response) {
  if (!response) {
    LOG_POLICY(WARNING, EXTENSIBLE_SSO)
        << "[ExtensibleEnterpriseSSO] Ping SSO failed: no response.";
    RecordFailureReason(PingSsoFailureReason::kNoResponse);
    return false;
  }

  static constexpr NSString* kErrorField = @"chrome_sso_error";
  NSString* error = [response valueForHTTPHeaderField:kErrorField];
  if (error) {
    LOG_POLICY(WARNING, EXTENSIBLE_SSO)
        << "[ExtensibleEnterpriseSSO] Ping SSO failed with an SSO extension "
           "error: "
        << base::SysNSStringToUTF8(error);
    RecordFailureReason(PingSsoFailureReason::kExtensionError);
    return false;
  }

  NSString* version = [response valueForHTTPHeaderField:kProtocolVersionKey];
  if (!version) {
    LOG_POLICY(WARNING, EXTENSIBLE_SSO)
        << "[ExtensibleEnterpriseSSO] Ping SSO failed: missing protocol "
           "version.";
    RecordFailureReason(PingSsoFailureReason::kMissingProtocolVersion);
    return false;
  }
  if (![version isEqualToString:kProtocolVersion]) {
    LOG_POLICY(WARNING, EXTENSIBLE_SSO)
        << "[ExtensibleEnterpriseSSO] Ping SSO failed: unexpected protocol "
           "version: "
        << base::SysNSStringToUTF8(version);
    RecordFailureReason(PingSsoFailureReason::kUnexpectedProtocolVersion);
    return false;
  }

  NSString* headers_field =
      [response valueForHTTPHeaderField:kAuthHeadersField];
  if (!headers_field) {
    LOG_POLICY(WARNING, EXTENSIBLE_SSO)
        << "[ExtensibleEnterpriseSSO] Ping response is missing the headers "
           "entry";
    RecordFailureReason(PingSsoFailureReason::kMissingAuthHeaders);
    return false;
  }

  return true;
}

// Returns the JSON object in the `kAuthHeadersField` header field of
// `response`, or `std::nullopt` if the field is not a JSON object.
std::optional<base::DictValue> GetAuthHeadersDictionary(
    NSHTTPURLResponse* response) {
  NSString* auth_headers_json =
      [response valueForHTTPHeaderField:kAuthHeadersField];
  CHECK(auth_headers_json);

  std::optional<base::DictValue> auth_headers = base::JSONReader::ReadDict(
      base::SysNSStringToUTF8(auth_headers_json), base::JSON_PARSE_RFC);
  if (!auth_headers) {
    LOG_POLICY(WARNING, EXTENSIBLE_SSO)
        << "[ExtensibleEnterpriseSSO] Ping auth headers are not a JSON object.";
    RecordFailureReason(PingSsoFailureReason::kMalformedAuthHeaders);
  }
  return auth_headers;
}

// Validates `header_name` and `raw_value` against the Ping SSO protocol rules
// and HTTP header syntax. Returns the validated header value, or `std::nullopt`
// if the header should be dropped.
std::optional<std::string> ExtractValidHeaderValue(
    std::string_view header_name,
    const base::Value& raw_value) {
  // Only headers with this prefix are accepted from the SSO extension, so that
  // it cannot set standard request headers.
  static constexpr char kAuthHeaderNamePrefix[] = "x-";
  if (!base::StartsWith(header_name, kAuthHeaderNamePrefix,
                        base::CompareCase::INSENSITIVE_ASCII) ||
      !net::HttpUtil::IsValidHeaderName(header_name)) {
    LOG_POLICY(WARNING, EXTENSIBLE_SSO)
        << "[ExtensibleEnterpriseSSO] Dropping Ping header with invalid name: "
        << header_name;
    return std::nullopt;
  }

  const std::string* header_value = raw_value.GetIfString();
  if (!header_value) {
    LOG_POLICY(WARNING, EXTENSIBLE_SSO)
        << "[ExtensibleEnterpriseSSO] Dropping Ping header whose value is not "
           "a string: "
        << header_name;
    return std::nullopt;
  }

  if (!net::HttpUtil::IsValidHeaderValue(*header_value)) {
    LOG_POLICY(WARNING, EXTENSIBLE_SSO)
        << "[ExtensibleEnterpriseSSO] Dropping Ping header with invalid value: "
        << header_name;
    return std::nullopt;
  }

  if (!net::HttpUtil::IsSafeHeader(header_name, *header_value)) {
    LOG_POLICY(WARNING, EXTENSIBLE_SSO)
        << "[ExtensibleEnterpriseSSO] Dropping Ping header because it was "
           "deemed unsafe: "
        << header_name;
    return std::nullopt;
  }

  return *header_value;
}

}  // namespace

@implementation SSOServicePingAuthControllerDelegate

- (std::string)identityProviderName {
  return enterprise_auth::kPingIdentityProvider;
}

- (ASAuthorizationSingleSignOnRequest*)createRequest {
  static constexpr NSString* kRequestedOperation = @"chrome_sso_get_headers";
  static constexpr NSString* kUrlOption = @"chrome_sso_url";

  ASAuthorizationSingleSignOnRequest* request =
      [self.authProvider createRequest];

  request.requestedOperation = kRequestedOperation;
  request.userInterfaceEnabled = NO;
  request.authorizationOptions = @[
    [NSURLQueryItem queryItemWithName:kUrlOption
                                value:self.authProvider.url.absoluteString],
    [NSURLQueryItem queryItemWithName:kProtocolVersionKey
                                value:kProtocolVersion],
  ];
  return request;
}

// An example of the response header fields:
// {
//   "chrome_sso_protocol_ver": "1",
//   "chrome_sso_auth_headers": "{
//     \"X-Auth-Header-1\": \"abcdefg\",
//     \"x-client-request-id\": \"requestidhere\"
//   }"
// }
- (std::optional<net::HttpRequestHeaders>)getHeadersFromHttpResponse:
    (NSHTTPURLResponse*)response {
  if (!ValidateResponse(response)) {
    return std::nullopt;
  }

  std::optional<base::DictValue> auth_headers_dictionary =
      GetAuthHeadersDictionary(response);
  if (!auth_headers_dictionary.has_value()) {
    return std::nullopt;
  }

  net::HttpRequestHeaders auth_headers;
  for (const auto [header_name, raw_value] : *auth_headers_dictionary) {
    std::optional<std::string> header_value =
        ExtractValidHeaderValue(header_name, raw_value);
    if (!header_value) {
      continue;
    }

    VLOG_POLICY(2, EXTENSIBLE_SSO)
        << "[ExtensibleEnterpriseSSO] Ping header added: " << header_name;
    auth_headers.SetHeader(header_name, *header_value);
  }

  if (auth_headers.IsEmpty() && !auth_headers_dictionary->empty()) {
    // If all headers were rejected return nullopt to signify failure.
    RecordFailureReason(PingSsoFailureReason::kAllHeadersRejected);
    return std::nullopt;
  }

  return auth_headers;
}

- (void)authorizationController:(ASAuthorizationController*)controller
           didCompleteWithError:(NSError*)error {
  RecordFailureReason(PingSsoFailureReason::kOsError);
  [super authorizationController:controller didCompleteWithError:error];
}

@end
