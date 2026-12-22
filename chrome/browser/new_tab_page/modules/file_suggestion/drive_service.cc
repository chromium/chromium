// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/new_tab_page/modules/file_suggestion/drive_service.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/hash/hash.h"
#include "base/i18n/language_tag.h"
#include "base/i18n/number_formatting.h"
#include "base/json/json_reader.h"
#include "base/metrics/field_trial_params.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/new_tab_page/modules/file_suggestion/consumer_drive_helper.h"
#include "chrome/browser/new_tab_page/modules/modules_constants.h"
#include "chrome/browser/new_tab_page/new_tab_page_util.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "components/search/ntp_features.h"
#include "components/segmentation_platform/public/constants.h"
#include "components/segmentation_platform/public/prediction_options.h"
#include "components/segmentation_platform/public/result.h"
#include "components/segmentation_platform/public/segmentation_platform_service.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/primary_account_access_token_fetcher.h"
#include "google_apis/gaia/gaia_constants.h"
#include "mojo/public/cpp/bindings/clone_traits.h"
#include "net/base/load_flags.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"

namespace {
#if BUILDFLAG(IS_LINUX)
constexpr char kPlatform[] = "LINUX";
#elif BUILDFLAG(IS_WIN)
constexpr char kPlatform[] = "WINDOWS";
#elif BUILDFLAG(IS_MAC)
constexpr char kPlatform[] = "MAC_OS";
#elif BUILDFLAG(IS_CHROMEOS)
constexpr char kPlatform[] = "CHROME_OS";
#elif BUILDFLAG(IS_ANDROID)
constexpr char kPlatform[] = "ANDROID";
#else
constexpr char kPlatform[] = "UNSPECIFIED_PLATFORM";
#endif
constexpr char kRequestBody[] = R"({
  "client_info": {
    "platform_type": "%s",
    "scenario_type": "CHROME_NTP_FILES",
    "language_code": "%s",
    "request_type": "LIVE_REQUEST",
    "client_tags": {
      "name": "%s"
    }
  },
  "max_suggestions": %d,
  "type_detail_fields": "%s"
})";
constexpr int kDefaultNumFilesRequested = 6;
constexpr int kWidgetPlatformMaxFilesRequested = 20;
constexpr char kDefaultTypeDetailFields[] =
    "drive_item.title,drive_item.mimeType";
constexpr char kWidgetPlatformTypeDetailFields[] =
    "drive_item.title,drive_item.mimeType,drive_item.lastModified,"
    "drive_item.lastViewedByMe,drive_item.sharedWithMe,drive_item.actionItem";

std::optional<base::Time> ParseTimestamp(const base::DictValue& dict,
                                         std::string_view dotted_path) {
  std::optional<std::string_view> timestamp_str =
      dict.FindStrByDottedPath(dotted_path);
  if (!timestamp_str.has_value()) {
    return std::nullopt;
  }
  base::Time parsed_time;
  if (!base::Time::FromUTCString(std::string(*timestamp_str).c_str(),
                                 &parsed_time)) {
    return std::nullopt;
  }
  return parsed_time;
}

file_suggestion::mojom::TimeBucket ComputeTimeBucket(
    const base::DictValue& item_dict) {
  std::optional<base::Time> activity_time =
      ParseTimestamp(item_dict, "justification.eventTime");
  if (!activity_time.has_value()) {
    for (const char* path :
         {"driveItem.lastViewedByMe", "driveItem.lastModified",
          "driveItem.sharedWithMe"}) {
      std::optional<base::Time> candidate = ParseTimestamp(item_dict, path);
      if (candidate.has_value() &&
          (!activity_time.has_value() || *candidate > *activity_time)) {
        activity_time = candidate;
      }
    }
  }
  return ComputeDriveTimeBucket(activity_time);
}

bool HasUnansweredMention(const base::DictValue& item_dict) {
  const base::ListValue* action_items =
      item_dict.FindListByDottedPath("driveItem.actionItem");
  if (!action_items) {
    return false;
  }
  for (const auto& action_item : *action_items) {
    const base::DictValue* action_dict = action_item.GetIfDict();
    if (!action_dict) {
      continue;
    }
    std::optional<std::string_view> type = action_dict->FindStr("type");
    if (type && *type == "MENTION") {
      return true;
    }
  }
  return false;
}
// Maximum accepted size of an ItemSuggest response. 1MB.
constexpr int kMaxResponseSize = 1024 * 1024;
const char server_url[] = "https://appsitemsuggest-pa.googleapis.com/v1/items";
constexpr net::NetworkTrafficAnnotationTag kTrafficAnnotation =
    net::DefineNetworkTrafficAnnotation("drive_service", R"(
      semantics {
        sender: "Drive Service"
        description:
          "The Drive Service requests suggestions for Drive files from "
          "the Drive ItemSuggest API. The response will be displayed in NTP's "
          "Drive Module."
        trigger:
          "Each time a user navigates to the NTP while "
          "the Drive module is enabled and the user is "
          "signed in."
        data:
          "OAuth2 access token."
        destination: GOOGLE_OWNED_SERVICE
        api_service_name: "appsitemsuggest-pa.googleapis.com"
      }
      policy {
        cookies_allowed: NO
        setting:
          "Users can control this feature by (1) selecting "
          "a non-Google default search engine in Chrome "
          "settings under 'Search Engine', (2) signing out, "
          "or (3) disabling the Drive module."
        chrome_policy {
          DefaultSearchProviderEnabled {
            policy_options {mode: MANDATORY}
            DefaultSearchProviderEnabled: false
          }
          BrowserSignin {
            policy_options {mode: MANDATORY}
            BrowserSignin: 0
          }
          NTPCardsVisible {
            NTPCardsVisible: false
          }
        }
      })");
constexpr char kFakeData[] = R"({
  "item": [
    {
      "itemId": "foo",
      "url": "https://docs.google.com",
      "driveItem": {
        "title": "Drive Module Design Doc",
        "mimeType": "application/vnd.google-apps.document"
      },
      "justification": {
        "unstructuredJustificationDescription": {
          "textSegment": [{"text": "You opened yesterday"}]
        }
      }
    },
    {
      "itemId": "bar",
      "url": "https://sheets.google.com",
      "driveItem": {
        "title": "Monthly Presentation Schedule",
        "mimeType": "application/vnd.google-apps.spreadsheet"
      },
      "justification": {
        "unstructuredJustificationDescription": {
          "textSegment": [{"text": "You opened today"}]
        }
      }
    },
    {
      "itemId": "baz",
      "url": "https://slides.google.com",
      "driveItem": {
        "title": "File With A Really Really Really Really Really Long Name",
        "mimeType": "application/vnd.google-apps.presentation"
      },
      "justification": {
        "unstructuredJustificationDescription": {
          "textSegment": [{"text": "You opened on Monday"}]
        }
      }
    },
    {
      "itemId": "qux",
      "url": "https://slides.google.com",
      "driveItem": {
        "title": "Cutest Kittens on the Web",
        "mimeType": "application/vnd.google-apps.presentation"
      },
      "justification": {
        "unstructuredJustificationDescription": {
          "textSegment": [{"text": "You opened on Monday"}]
        }
      }
    },
    {
      "itemId": "foobar",
      "url": "https://docs.google.com",
      "driveItem": {
        "title": "Budgeting Notes",
        "mimeType": "application/vnd.google-apps.document"
      },
      "justification": {
        "unstructuredJustificationDescription": {
          "textSegment": [{"text": "You opened yesterday"}]
        }
      }
    },
    {
      "itemId": "bazqux",
      "url": "https://sheets.google.com",
      "driveItem": {
        "title": "1",
        "mimeType": "application/vnd.google-apps.spreadsheet"
      },
      "justification": {
        "unstructuredJustificationDescription": {
          "textSegment": [{"text": "You opened today"}]
        }
      }
    }
  ]
})";

const char kBaseFileIconUrl[] =
    "https://drive-thirdparty.googleusercontent.com/32/type/";

base::TimeDelta GetCacheMaxAge(DriveService::Backend backend) {
  if (backend == DriveService::Backend::kConsumerDriveApi) {
    return kConsumerDriveCacheMaxAge;
  }
  return base::Seconds(base::GetFieldTrialParamByFeatureAsInt(
      ntp_features::kNtpDriveModule,
      ntp_features::kNtpDriveModuleCacheMaxAgeSParam, 0));
}

void RecordRequestResult(DriveService::Backend backend,
                         ItemSuggestRequestResult result) {
  base::UmaHistogramEnumeration(
      backend == DriveService::Backend::kConsumerDriveApi
          ? "NewTabPage.ConsumerDrive.RequestResult"
          : "NewTabPage.Drive.ItemSuggestRequestResult",
      result);
}

}  // namespace

file_suggestion::mojom::TimeBucket ComputeDriveTimeBucket(
    std::optional<base::Time> activity_time) {
  if (!activity_time.has_value()) {
    return file_suggestion::mojom::TimeBucket::kToday;
  }
  const base::Time now = base::Time::Now();
  const base::Time midnight_today = now.LocalMidnight();
  if (*activity_time >= midnight_today) {
    return file_suggestion::mojom::TimeBucket::kToday;
  }
  if (*activity_time >= midnight_today.LocalMidnightWithOffset(-1)) {
    return file_suggestion::mojom::TimeBucket::kYesterday;
  }
  base::Time::Exploded now_exploded;
  now.LocalExplode(&now_exploded);
  const int days_since_sunday = now_exploded.day_of_week;
  if (*activity_time >=
      midnight_today.LocalMidnightWithOffset(-days_since_sunday)) {
    return file_suggestion::mojom::TimeBucket::kEarlierThisWeek;
  }
  // Cap Last week at < 7 calendar days ago and Earlier this month at < 30
  // calendar days ago to align with ItemSuggest's TimeClassification cutoffs
  // ("in the past week" vs. "in the past month" vs. "in the past year").
  if (*activity_time >= midnight_today.LocalMidnightWithOffset(-6)) {
    return file_suggestion::mojom::TimeBucket::kLastWeek;
  }
  const int earlier_this_month_offset =
      std::min(now_exploded.day_of_month - 1, 29);
  if (*activity_time >=
      midnight_today.LocalMidnightWithOffset(-earlier_this_month_offset)) {
    return file_suggestion::mojom::TimeBucket::kEarlierThisMonth;
  }
  return file_suggestion::mojom::TimeBucket::kEarlier;
}

DriveService::~DriveService() = default;

DriveService::DriveService(
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
    signin::IdentityManager* identity_manager,
    segmentation_platform::SegmentationPlatformService*
        segmentation_platform_service,
    const base::i18n::LanguageTag& application_locale)
    : url_loader_factory_(std::move(url_loader_factory)),
      identity_manager_(identity_manager),
      segmentation_platform_service_(segmentation_platform_service),
      application_locale_(application_locale) {}

void DriveService::GetDriveFiles(GetFilesCallback get_files_callback,
                                 Backend backend) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  callbacks_.push_back(std::move(get_files_callback));
  if (callbacks_.size() > 1) {
    return;
  }

  in_flight_backend_ = backend;
  if (in_flight_backend_ == Backend::kItemSuggest &&
      base::FeatureList::IsEnabled(ntp_features::kNtpDriveModuleSegmentation)) {
    GetDriveModuleSegmentationData();
  } else {
    GetDriveFilesInternal();
  }
}

bool DriveService::GetDriveModuleSegmentationData() {
  segmentation_platform::PredictionOptions options;
  options.on_demand_execution = true;
  segmentation_platform_service_->GetClassificationResult(
      segmentation_platform::kDesktopNtpModuleKey, options, nullptr,
      base::IgnoreArgs<const segmentation_platform::ClassificationResult&>(
          base::BindOnce(&DriveService::GetDriveFilesInternal,
                         base::Unretained(this))));
  return true;
}

void DriveService::GetDriveFilesInternal() {
  // Skip fetch and jump straight to data parsing when serving fake data.
  if (in_flight_backend_ == Backend::kItemSuggest &&
      base::GetFieldTrialParamValueByFeature(
          ntp_features::kNtpDriveModule,
          ntp_features::kNtpDriveModuleDataParam) == "fake") {
    ProcessParsedJson(
        base::JSONReader::ReadDict(kFakeData, base::JSON_PARSE_RFC));
    return;
  }

  if (!identity_manager_) {
    LogModuleError(ntp_features::kNtpDriveModule, "missing IdentityManager");
    RunCallbacks({});
    return;
  }

  // TODO(crbug.com/597012747): Evaluate switching kConsumerDriveApi to a
  // narrower OAuth scope (e.g. drive.metadata.readonly) via a dedicated
  // OAuthConsumerId once the scope is registered and allowlisted.
  token_fetcher_ = std::make_unique<signin::PrimaryAccountAccessTokenFetcher>(
      signin::OAuthConsumerId::kNtpDriveService, identity_manager_,
      base::BindOnce(&DriveService::OnTokenReceived,
                     weak_factory_.GetWeakPtr()),
      signin::PrimaryAccountAccessTokenFetcher::Mode::kImmediate,
      (in_flight_backend_ == Backend::kConsumerDriveApi ||
       base::FeatureList::IsEnabled(
           ntp_features::kNtpDriveModuleHistorySyncRequirement))
          ? signin::ConsentLevel::kSignin
          : signin::ConsentLevel::kSync);
}

void DriveService::OnTokenReceived(GoogleServiceAuthError error,
                                   signin::AccessTokenInfo token_info) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  token_fetcher_.reset();
  if (error.state() != GoogleServiceAuthError::NONE) {
    LogModuleError(ntp_features::kNtpDriveModule, error.error_message());
    RunCallbacks({});
    return;
  }

  // Skip fetch if data is cached and not expired.
  // TODO(crbug.com/40773636): Leverage the standard HTTP cache once ItemSuggest
  // supports GET requests.
  const base::TimeDelta cache_max_age = GetCacheMaxAge(in_flight_backend_);
  if (cached_json_ && cached_json_token_ == token_info.token &&
      cached_json_backend_ == in_flight_backend_ &&
      cache_max_age.is_positive() &&
      /* We use std::max to guard against negative cache ages. This can happen,
         for instance, when modifying the local clock. */
      std::max(base::Time::Now() - cached_json_time_, base::TimeDelta()) <
          cache_max_age) {
    ProcessParsedJson(
        base::JSONReader::ReadDict(*cached_json_, base::JSON_PARSE_RFC),
        /*from_cache=*/true);
    return;
  }

  CHECK(!url_loader_, base::NotFatalUntil::M161);
  if (in_flight_backend_ == Backend::kConsumerDriveApi) {
    url_loader_ = CreateConsumerDriveUrlLoader(token_info.token);
  } else {
    auto resource_request = std::make_unique<network::ResourceRequest>();
    resource_request->method = "POST";
    resource_request->url = GURL(server_url);
    // Cookies should not be allowed.
    resource_request->credentials_mode = network::mojom::CredentialsMode::kOmit;
    // Ignore cache for fresh results.
    resource_request->load_flags =
        net::LOAD_BYPASS_CACHE | net::LOAD_DISABLE_CACHE;
    resource_request->headers.SetHeader(net::HttpRequestHeaders::kContentType,
                                        "application/json");
    resource_request->headers.SetHeader(net::HttpRequestHeaders::kAuthorization,
                                        "Bearer " + token_info.token);

    url_loader_ = network::SimpleURLLoader::Create(std::move(resource_request),
                                                   kTrafficAnnotation);
    url_loader_->SetRetryOptions(0, network::SimpleURLLoader::RETRY_NEVER);
    const bool widget_platform_enabled =
        base::FeatureList::IsEnabled(ntp_features::kNtpWidgetPlatform);
    const int num_files_requested = widget_platform_enabled
                                        ? kWidgetPlatformMaxFilesRequested
                                        : kDefaultNumFilesRequested;
    const char* type_detail_fields = widget_platform_enabled
                                         ? kWidgetPlatformTypeDetailFields
                                         : kDefaultTypeDetailFields;
    url_loader_->AttachStringForUpload(
        base::StringPrintf(
            kRequestBody, kPlatform,
            std::string(application_locale_.tag_string()).c_str(),
            base::GetFieldTrialParamValueByFeature(
                ntp_features::kNtpDriveModule,
                ntp_features::kNtpDriveModuleExperimentGroupParam)
                .c_str(),
            num_files_requested, type_detail_fields),
        "application/json");
  }
  url_loader_->DownloadToString(
      url_loader_factory_.get(),
      base::BindOnce(&DriveService::OnJsonReceived, weak_factory_.GetWeakPtr(),
                     token_info.token),
      kMaxResponseSize);
  base::UmaHistogramSparse("NewTabPage.Modules.DataRequest",
                           base::PersistentHash(ntp_modules::kDriveModuleId));
}

void DriveService::OnJsonReceived(const std::string& token,
                                  std::optional<std::string> response_body) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  const int net_error = url_loader_->NetError();
  url_loader_.reset();

  if (net_error == net::OK && response_body) {
    std::optional<base::DictValue> dict =
        base::JSONReader::ReadDict(*response_body, base::JSON_PARSE_RFC);
    const bool is_valid =
        dict.has_value() && (in_flight_backend_ == Backend::kConsumerDriveApi
                                 ? dict->FindList("files") != nullptr
                                 : dict->FindList("item") != nullptr);
    if (is_valid) {
      cached_json_ = std::move(response_body);
      cached_json_time_ = base::Time::Now();
      cached_json_token_ = token;
      cached_json_backend_ = in_flight_backend_;
    }
    ProcessParsedJson(std::move(dict), /*from_cache=*/false);
    return;
  }

  if (net_error != net::OK) {
    LogModuleError(
        ntp_features::kNtpDriveModule,
        base::StrCat({"net error ", base::NumberToString(net_error)}));
  } else if (!response_body) {
    LogModuleError(ntp_features::kNtpDriveModule, "no JSON response body");
  }
  RecordRequestResult(in_flight_backend_,
                      ItemSuggestRequestResult::kNetworkError);
  RunCallbacks({});
}

void DriveService::ProcessParsedJson(std::optional<base::DictValue> dict,
                                     bool from_cache) {
  if (!dict.has_value()) {
    LogModuleError(ntp_features::kNtpDriveModule, "JSON parse error");
    if (!from_cache) {
      RecordRequestResult(in_flight_backend_,
                          ItemSuggestRequestResult::kJsonParseError);
    }
    RunCallbacks({});
    return;
  }

  if (in_flight_backend_ == Backend::kConsumerDriveApi) {
    ItemSuggestRequestResult request_result =
        ItemSuggestRequestResult::kSuccess;
    std::optional<std::vector<file_suggestion::mojom::FilePtr>> document_list =
        ParseConsumerDriveFiles(*dict, request_result);
    if (!document_list.has_value()) {
      LogModuleError(ntp_features::kNtpDriveModule, "no files in JSON");
      if (!from_cache) {
        RecordRequestResult(in_flight_backend_,
                            ItemSuggestRequestResult::kContentError);
      }
      RunCallbacks({});
      return;
    }
    if (!from_cache) {
      RecordRequestResult(in_flight_backend_, request_result);
    }
    base::UmaHistogramCounts100("NewTabPage.ConsumerDrive.FileCount",
                                document_list->size());
    RunCallbacks(std::move(*document_list));
    return;
  }

  auto* items = dict->FindList("item");
  if (!items) {
    LogModuleError(ntp_features::kNtpDriveModule, "no items in JSON");
    base::UmaHistogramEnumeration("NewTabPage.Drive.ItemSuggestRequestResult",
                                  ItemSuggestRequestResult::kContentError);
    RunCallbacks({});
    return;
  }
  ItemSuggestRequestResult request_result = ItemSuggestRequestResult::kSuccess;
  std::vector<file_suggestion::mojom::FilePtr> document_list;
  for (const auto& item : *items) {
    const auto& item_dict = item.GetDict();
    auto* title = item_dict.FindStringByDottedPath("driveItem.title");
    auto* mime_type = item_dict.FindStringByDottedPath("driveItem.mimeType");
    auto* justification_text_segments = item_dict.FindListByDottedPath(
        "justification.unstructuredJustificationDescription.textSegment");
    if (!justification_text_segments ||
        justification_text_segments->size() == 0) {
      request_result = ItemSuggestRequestResult::kContentError;
      continue;
    }
    std::string justification_text;
    for (auto& text_segment : *justification_text_segments) {
      auto* justification_text_path = text_segment.GetDict().FindString("text");
      if (!justification_text_path) {
        request_result = ItemSuggestRequestResult::kContentError;
        continue;
      }
      justification_text += *justification_text_path;
    }
    auto* id = item_dict.FindString("itemId");
    auto* item_url = item_dict.FindString("url");
    if (!title || !mime_type || justification_text.empty() || !id ||
        !item_url || !GURL(*item_url).is_valid()) {
      request_result = ItemSuggestRequestResult::kContentError;
      continue;
    }
    auto mojo_drive_doc = file_suggestion::mojom::File::New();
    mojo_drive_doc->title = *title;
    mojo_drive_doc->icon_url = GURL(kBaseFileIconUrl + *mime_type);
    mojo_drive_doc->justification_text = justification_text;
    mojo_drive_doc->id = *id;
    mojo_drive_doc->item_url = GURL(*item_url);
    mojo_drive_doc->recommendation_type = std::nullopt;
    if (base::FeatureList::IsEnabled(ntp_features::kNtpWidgetPlatform)) {
      mojo_drive_doc->time_bucket = ComputeTimeBucket(item_dict);
      mojo_drive_doc->has_mention = HasUnansweredMention(item_dict);
    }
    document_list.push_back(std::move(mojo_drive_doc));
    if (base::FeatureList::IsEnabled(ntp_features::kNtpWidgetPlatform) &&
        document_list.size() >= kWidgetPlatformMaxFilesRequested) {
      break;
    }
  }
  base::UmaHistogramEnumeration("NewTabPage.Drive.ItemSuggestRequestResult",
                                request_result);
  base::UmaHistogramCounts100("NewTabPage.Drive.FileCount",
                              document_list.size());
  RunCallbacks(std::move(document_list));
}

void DriveService::RunCallbacks(
    std::vector<file_suggestion::mojom::FilePtr> files) {
  std::vector<GetFilesCallback> callbacks = std::move(callbacks_);
  callbacks_.clear();
  for (auto& callback : callbacks) {
    std::move(callback).Run(mojo::Clone(files));
  }
}
