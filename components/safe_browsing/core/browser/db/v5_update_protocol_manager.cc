// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/safe_browsing/core/browser/db/v5_update_protocol_manager.h"

#include <algorithm>
#include <optional>
#include <utility>

#include "base/base64url.h"
#include "base/functional/bind.h"
#include "base/memory/ptr_util.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/histogram_macros.h"
#include "base/rand_util.h"
#include "base/sequence_checker.h"
#include "base/strings/escape.h"
#include "base/strings/stringprintf.h"
#include "components/safe_browsing/core/browser/db/v5_hash_list_rice_decoder.h"
#include "components/safe_browsing/core/browser/db/v5_rice.h"
#include "components/safe_browsing/core/common/utils.h"
#include "crypto/hash.h"
#include "google_apis/google_api_keys.h"
#include "net/base/load_flags.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_status_code.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "services/network/public/mojom/url_response_head.mojom.h"

namespace {

// Maximum time to wait before issuing the next update request when honoring a
// server-supplied `minimum_wait_duration`.
constexpr base::TimeDelta kMaxUpdateWaitDuration = base::Days(7);

// Backoff policy for V5 update requests.
// With initial_delay_ms = 30 minutes, multiply_factor = 2.0, and
// jitter_factor = 0.5, the backoff delay increases exponentially with
// subsequent failures and has random jitter in [0.5 * base, base]:
//  - 1st failure: 15 min - 30 min
//  - 2nd failure: 30 min to 1 hour
//  - 3rd failure: 1 hour to 2 hours
//  - 4th failure: 2 hours to 4 hours
//  - Subsequent failures continue doubling up to the 24 hour maximum backoff
//    cap.
const net::BackoffEntry::Policy kV5UpdateBackoffPolicy = {
    0,                    // num_errors_to_ignore
    30 * 60 * 1000,       // initial_delay_ms (30 minutes)
    2.0,                  // multiply_factor (exponentially increases delays
                          // by 2x for each new failure)
    0.5,                  // jitter_factor (randomly reduces the delay by up
                          // to 50%)
    24 * 60 * 60 * 1000,  // maximum_backoff_ms (24 hours)
    -1,                   // entry_lifetime_ms (never discard)
    false,                // always_use_initial_delay
};

void RecordSBUpdateResult(safe_browsing::V4OperationResult v4_result) {
  UMA_HISTOGRAM_ENUMERATION(
      "SafeBrowsing.SBUpdate.Result", v4_result,
      safe_browsing::V4OperationResult::OPERATION_RESULT_MAX);
}

}  // namespace

namespace safe_browsing {

// V5UpdateProtocolManager implementation --------------------------------

V5UpdateProtocolManager::V5UpdateProtocolManager(
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
    const SBProtocolConfig& config,
    V5UpdateCallback update_callback)
    : SBUpdateProtocolManager(std::move(url_loader_factory), config),
      update_callback_(update_callback),
      backoff_entry_(
          std::make_unique<net::BackoffEntry>(&kV5UpdateBackoffPolicy)) {
  // Do not auto-schedule updates. Let the owner (SBLocalDatabaseManager) do it
  // when it is ready to process updates.
}

V5UpdateProtocolManager::~V5UpdateProtocolManager() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

bool V5UpdateProtocolManager::IsUpdateScheduled() const {
  return update_timer_.IsRunning();
}

void V5UpdateProtocolManager::ScheduleNextUpdate(
    std::unique_ptr<StoreStateMap> store_state_map) {
  // Convert input to format closer to what the v5 request will expect.
  std::vector<ListIdentifierAndVersion> list_identifier_to_version_mapping;
  CHECK(!store_state_map->empty());
  for (auto& [list_id, client_version] : *store_state_map) {
    list_identifier_to_version_mapping.push_back(
        ListIdentifierAndVersion(list_id, std::move(client_version)));
  }
  ScheduleNextUpdateInternal(/*back_off=*/false,
                             std::move(list_identifier_to_version_mapping));
}

void V5UpdateProtocolManager::ScheduleNextUpdateInternal(
    bool back_off,
    std::vector<ListIdentifierAndVersion> list_identifier_to_version_mapping) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (config_.disable_auto_update) {
    CHECK(!IsUpdateScheduled());
    return;
  }

  // Schedule the new update.
  base::TimeDelta next_update_interval = GetNextUpdateInterval(back_off);
  ScheduleNextUpdateAfterInterval(
      next_update_interval, std::move(list_identifier_to_version_mapping));
}

void V5UpdateProtocolManager::ScheduleNextUpdateAfterInterval(
    base::TimeDelta interval,
    std::vector<ListIdentifierAndVersion> list_identifier_to_version_mapping) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(interval >= base::TimeDelta());

  next_update_time_ = base::Time::Now() + interval;
  // Unschedule any current timer.
  update_timer_.Stop();
  update_timer_.Start(
      FROM_HERE, interval,
      base::BindOnce(&V5UpdateProtocolManager::IssueUpdateRequest,
                     weak_factory_.GetWeakPtr(),
                     std::move(list_identifier_to_version_mapping)));
}

void V5UpdateProtocolManager::IssueUpdateRequest(
    std::vector<ListIdentifierAndVersion> list_identifier_to_version_mapping) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // There must not already be an update request pending.
  CHECK(!request_);

  net::NetworkTrafficAnnotationTag traffic_annotation =
      net::DefineNetworkTrafficAnnotation("safe_browsing_v5_update", R"(
       semantics {
          sender: "Safe Browsing"
          description:
            "Safe Browsing periodically issues a request to Google to get the "
            "latest database of blocklisted or allowlisted URL hashes."
          trigger:
            "On a timer, generally multiple times each hour."
          data:
             "The state of the local DB is sent so the server can send just "
             "the changes. This doesn't include any user data."
          destination: GOOGLE_OWNED_SERVICE
          api_service_name: "safebrowsing.googleapis.com"
          internal {
            contacts {
              email: "thefrog@chromium.org"
            }
            contacts {
              email: "chrome-counter-abuse-alerts@google.com"
            }
          }
          user_data {
            type: NONE
          }
          last_reviewed: "2026-04-24"
        }
        policy {
          cookies_allowed: NO
          setting:
            "Users can disable Safe Browsing by checking 'No protection' in "
            "Chromium settings under Security > Safe Browsing. The feature is "
            "enabled by default."
          chrome_policy {
            SafeBrowsingProtectionLevel {
              policy_options {mode: MANDATORY}
              SafeBrowsingProtectionLevel: 0
            }
          }
          chrome_policy {
            SafeBrowsingEnabled {
              policy_options {mode: MANDATORY}
              SafeBrowsingEnabled: false
            }
          }
          deprecated_policies: "SafeBrowsingEnabled"
        })");

  auto resource_request = std::make_unique<network::ResourceRequest>();
  std::string request_base64 =
      GetBase64SerializedUpdateRequestProto(list_identifier_to_version_mapping);
  std::string url = base::StringPrintf(
      "%s/hashLists:batchGet?$req=%s&$ct=application/x-protobuf",
      GetSbV5UrlPrefix(), request_base64.c_str());
  auto api_key = google_apis::GetAPIKey();
  if (!api_key.empty()) {
    base::StringAppendF(&url, "&key=%s",
                        base::EscapeQueryParamValue(api_key, true).c_str());
  }
  resource_request->url = GURL(url);
  resource_request->method = "GET";
  resource_request->load_flags = net::LOAD_DISABLE_CACHE;
  resource_request->credentials_mode = network::mojom::CredentialsMode::kOmit;
  SBProtocolManagerUtil::SetV5UserAgentHeader(&resource_request->headers,
                                              config_);

  std::unique_ptr<network::SimpleURLLoader> loader =
      network::SimpleURLLoader::Create(std::move(resource_request),
                                       traffic_annotation);
  loader->SetTimeoutDuration(base::Seconds(kTimerUpdateWaitSecMax));
  base::TimeTicks request_start_time = base::TimeTicks::Now();
  loader->DownloadToStringOfUnboundedSizeUntilCrashAndDie(
      url_loader_factory_.get(),
      base::BindOnce(&V5UpdateProtocolManager::OnURLLoaderComplete,
                     weak_factory_.GetWeakPtr(),
                     std::move(list_identifier_to_version_mapping),
                     request_start_time));

  request_ = std::move(loader);
}

// static
std::string V5UpdateProtocolManager::GetBase64SerializedUpdateRequestProto(
    const std::vector<ListIdentifierAndVersion>&
        list_identifier_to_version_mapping) {
  // Build the request.
  V5::BatchGetHashListsRequest request;
  for (const auto& entry : list_identifier_to_version_mapping) {
    const auto& list_name = GetV5ListName(entry.list_identifier);
    const auto& list_version = entry.list_version;
    request.add_names(list_name);
    if (!list_version.empty()) {
      request.add_version(list_version);
    }
  }

  // Serialize and Base64 encode.
  std::string request_data;
  request.SerializeToString(&request_data);
  return base::Base64UrlEncode(request_data,
                               base::Base64UrlEncodePolicy::INCLUDE_PADDING);
}

void V5UpdateProtocolManager::OnURLLoaderComplete(
    std::vector<ListIdentifierAndVersion> list_identifier_to_version_mapping,
    base::TimeTicks request_start_time,
    std::optional<std::string> response_body) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  int response_code = 0;
  if (request_->ResponseInfo() && request_->ResponseInfo()->headers) {
    response_code = request_->ResponseInfo()->headers->response_code();
  }

  base::expected<ParsedResponse, V5OperationResult> result =
      OnURLLoaderCompleteInternal(request_->NetError(), response_code,
                                  request_start_time, std::move(response_body),
                                  list_identifier_to_version_mapping);

  request_.reset();
  base::UmaHistogramEnumeration(
      "SafeBrowsing.V5Update.Result",
      result.has_value() ? V5OperationResult::kSuccess : result.error());
  if (result.has_value()) {
    // Set the next update interval based on the minimum wait duration
    // across lists.
    next_update_interval_ = result.value().minimum_wait_duration;
    // The caller should update its state now based on the parsed response.
    // The callback must call `ScheduleNextUpdate()` at the end to resume
    // downloading updates.
    update_callback_.Run(std::move(result.value().hash_list_map));
  } else {
    ScheduleNextUpdateInternal(
        /*back_off=*/true, std::move(list_identifier_to_version_mapping));
  }
}

base::expected<V5UpdateProtocolManager::ParsedResponse,
               V5UpdateProtocolManager::V5OperationResult>
V5UpdateProtocolManager::OnURLLoaderCompleteInternal(
    int net_error,
    int response_code,
    base::TimeTicks request_start_time,
    const std::optional<std::string>& response_body,
    const std::vector<ListIdentifierAndVersion>&
        list_identifier_to_version_mapping) {
  RecordHttpResponseOrErrorCode("SafeBrowsing.V5Update.Network.Result",
                                net_error, response_code);
  bool timed_out = (net_error == net::ERR_TIMED_OUT);
  if (!timed_out) {
    // v4 did not set a timeout within the network request directly, so we
    // omit it here for a fair comparison between v4 and v5.
    RecordHttpResponseOrErrorCode("SafeBrowsing.SBUpdate.Network.Result",
                                  net_error, response_code);
  }
  RecordNetworkTimeHistograms("SafeBrowsing.V5Update.Network.Time",
                              request_start_time);
  base::UmaHistogramBoolean("SafeBrowsing.V5Update.Network.TimedOut",
                            timed_out);
  base::UmaHistogramBoolean("SafeBrowsing.SBUpdate.Network.TimedOut",
                            timed_out);

  // Used for chrome://safe-browsing debugging page.
  last_response_code_ = response_code;
  last_response_time_ = base::Time::Now();

  // Return early if hit a net error or an http error.
  if (net_error != net::OK) {
    RecordSBUpdateResult(V4OperationResult::NETWORK_ERROR);
    return base::unexpected(V5OperationResult::kNetworkError);
  }
  if (response_code != net::HTTP_OK) {
    RecordSBUpdateResult(V4OperationResult::HTTP_ERROR);
    return base::unexpected(V5OperationResult::kHttpError);
  }

  RecordSBUpdateResult(V4OperationResult::STATUS_200);
  ResetUpdateErrors();
  base::expected<ParsedResponse, V5ParseResult> parsed_response =
      ParseUpdateResponse(response_body, list_identifier_to_version_mapping);
  base::UmaHistogramEnumeration("SafeBrowsing.V5Update.Parse.Result",
                                parsed_response.has_value()
                                    ? V5ParseResult::kSuccess
                                    : parsed_response.error());
  base::UmaHistogramCounts1M("SafeBrowsing.V5Update.ResponseSizeKB",
                             response_body.value_or("").size() / 1024);
  base::UmaHistogramCounts1M("SafeBrowsing.SBUpdate.ResponseSizeKB",
                             response_body.value_or("").size() / 1024);
  if (!parsed_response.has_value()) {
    RecordSBUpdateResult(V4OperationResult::PARSE_ERROR);
    return base::unexpected(V5OperationResult::kParseError);
  }
  return std::move(parsed_response.value());
}

base::expected<V5UpdateProtocolManager::ParsedResponse,
               V5UpdateProtocolManager::V5ParseResult>
V5UpdateProtocolManager::ParseUpdateResponse(
    const std::optional<std::string>& response_body,
    const std::vector<ListIdentifierAndVersion>&
        list_identifier_to_version_mapping) {
  V5::BatchGetHashListsResponse server_response;
  if (!response_body.has_value() || response_body.value().empty() ||
      !server_response.ParseFromString(response_body.value())) {
    return base::unexpected(V5ParseResult::kParseFromStringError);
  }

  if (static_cast<int>(list_identifier_to_version_mapping.size()) !=
      server_response.hash_lists_size()) {
    return base::unexpected(V5ParseResult::kMismatchedSizeError);
  }
  std::map<ListIdentifier, V5::HashList> parsed_response;
  std::optional<base::TimeDelta> overall_minimum_wait_duration;
  for (int i = 0; i < server_response.hash_lists_size(); ++i) {
    V5::HashList& hash_list = *server_response.mutable_hash_lists(i);
    // The v5 API sends back the lists in the same order as requested.
    ListIdentifier list_identifier =
        list_identifier_to_version_mapping[i].list_identifier;

    if (hash_list.name().empty() ||
        hash_list.name() != GetV5ListName(list_identifier)) {
      return base::unexpected(V5ParseResult::kMismatchedNameError);
    }

    PrefixSize expected_hash_prefix_length =
        GetV5ListPrefixSize(list_identifier);
    std::optional<PrefixSize> actual_hash_prefix_length;
    switch (hash_list.compressed_additions_case()) {
      case V5::HashList::kAdditionsFourBytes:
        actual_hash_prefix_length = 4;
        break;
      case V5::HashList::kAdditionsEightBytes:
        actual_hash_prefix_length = 8;
        break;
      case V5::HashList::kAdditionsSixteenBytes:
        actual_hash_prefix_length = 16;
        break;
      case V5::HashList::kAdditionsThirtyTwoBytes:
        actual_hash_prefix_length = 32;
        break;
      case V5::HashList::COMPRESSED_ADDITIONS_NOT_SET:
        break;
    }
    if (actual_hash_prefix_length.has_value() &&
        expected_hash_prefix_length != actual_hash_prefix_length.value()) {
      return base::unexpected(V5ParseResult::kMismatchedPrefixLengthError);
    }

    V5InputValidationResult validation_result =
        v5_hash_list_rice_decoder::ValidateHashList(hash_list);
    base::UmaHistogramEnumeration(
        "SafeBrowsing.V5Update.RiceInputValidationResult", validation_result);
    if (validation_result != V5InputValidationResult::kSuccess) {
      return base::unexpected(V5ParseResult::kInvalidRiceFieldError);
    }

    bool has_additions = hash_list.compressed_additions_case() !=
                         V5::HashList::COMPRESSED_ADDITIONS_NOT_SET;
    bool has_removals = hash_list.has_compressed_removals();
    bool has_changes = has_additions || has_removals;

    const std::string& expected_checksum = hash_list.sha256_checksum();
    if (has_changes && expected_checksum.empty()) {
      return base::unexpected(V5ParseResult::kChecksumMissingError);
    }
    if (!expected_checksum.empty() &&
        expected_checksum.size() != crypto::hash::kSha256Size) {
      return base::unexpected(V5ParseResult::kChecksumSizeError);
    }

    // Save off the smallest `minimum_wait_duration` across lists, capped at
    // `kMaxUpdateWaitDuration`, and use that to determine when next to trigger
    // an update request.
    std::optional<base::TimeDelta> list_minimum_wait_duration;
    if (hash_list.has_minimum_wait_duration()) {
      const auto& duration = hash_list.minimum_wait_duration();
      // Per `V5::Duration`, non-zero `seconds` and `nanos` must have the same
      // sign, so either field being negative indicates a negative or malformed
      // duration.
      if (duration.seconds() < 0 || duration.nanos() < 0) {
        return base::unexpected(V5ParseResult::kNegativeDurationError);
      }
      list_minimum_wait_duration =
          std::min(base::Seconds(duration.seconds()) +
                       base::Nanoseconds(duration.nanos()),
                   kMaxUpdateWaitDuration);
    } else {
      // If minimum_wait_duration is unset (or 0, handled above), clients are
      // expected to fetch immediately. Note that this is not expected to happen
      // in our case because we are not setting any client-specified constraints
      // that would trigger an unset (or 0) minimum_wait_duration. But, we
      // respect the server's response if it responds this way regardless and
      // track this with a histogram below.
      list_minimum_wait_duration = base::TimeDelta();
    }
    if (!overall_minimum_wait_duration.has_value() ||
        list_minimum_wait_duration.value() <
            overall_minimum_wait_duration.value()) {
      overall_minimum_wait_duration = list_minimum_wait_duration.value();
    }

    V5::HashList list_to_insert;
    list_to_insert.Swap(&hash_list);
    parsed_response[list_identifier] = std::move(list_to_insert);
  }

  bool unexpected_duration = overall_minimum_wait_duration.value().is_zero();
  base::UmaHistogramBoolean(
      "SafeBrowsing.V5Update.UnexpectedMinimumWaitDuration",
      unexpected_duration);
  return ParsedResponse(std::move(parsed_response),
                        overall_minimum_wait_duration.value());
}

V5UpdateProtocolManager::ListIdentifierAndVersion::ListIdentifierAndVersion(
    ListIdentifier list_identifier,
    std::string list_version)
    : list_identifier(list_identifier), list_version(std::move(list_version)) {}

V5UpdateProtocolManager::ParsedResponse::ParsedResponse() = default;

V5UpdateProtocolManager::ParsedResponse::ParsedResponse(
    std::map<ListIdentifier, V5::HashList> hash_list_map,
    base::TimeDelta minimum_wait_duration)
    : hash_list_map(std::move(hash_list_map)),
      minimum_wait_duration(minimum_wait_duration) {}

V5UpdateProtocolManager::ParsedResponse::~ParsedResponse() = default;
V5UpdateProtocolManager::ParsedResponse::ParsedResponse(ParsedResponse&&) =
    default;
V5UpdateProtocolManager::ParsedResponse&
V5UpdateProtocolManager::ParsedResponse::operator=(ParsedResponse&&) = default;

void V5UpdateProtocolManager::ResetUpdateErrors() {
  backoff_entry_->Reset();
}

base::TimeDelta V5UpdateProtocolManager::GetNextBackOffInterval() {
  backoff_entry_->InformOfRequest(/*succeeded=*/false);
  return backoff_entry_->GetTimeUntilRelease();
}

void V5UpdateProtocolManager::RecordProtocolSpecificNextUpdateInterval(
    base::TimeDelta interval) {
  base::UmaHistogramCustomTimes("SafeBrowsing.V5Update.NextUpdateInterval",
                                interval, base::Seconds(1), base::Hours(24),
                                50);
}

}  // namespace safe_browsing
