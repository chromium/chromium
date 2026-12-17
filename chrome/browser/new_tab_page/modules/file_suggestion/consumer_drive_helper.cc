// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/new_tab_page/modules/file_suggestion/consumer_drive_helper.h"

#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/i18n/icubridge/date_time_formatter.h"
#include "base/i18n/icubridge/icu_bridge.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chrome/grit/generated_resources.h"
#include "net/base/load_flags.h"
#include "net/base/url_util.h"
#include "net/http/http_request_headers.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "ui/base/l10n/l10n_util.h"
#include "url/gurl.h"

namespace {

constexpr char kConsumerDriveFilesEndpoint[] =
    "https://www.googleapis.com/drive/v3/files";
constexpr char kBaseFileIconUrl[] =
    "https://drive-thirdparty.googleusercontent.com/32/type/";
constexpr int kMaxFilesRequested = 20;

constexpr net::NetworkTrafficAnnotationTag kConsumerDriveTrafficAnnotation =
    net::DefineNetworkTrafficAnnotation("consumer_drive_service", R"(
      semantics {
        sender: "Consumer Drive Service"
        description:
          "The Consumer Drive Service requests recent Google Drive files for "
          "signed-in consumer accounts from the Google Drive REST API v3. "
          "The response will be displayed in the New Tab Page's Google Drive "
          "widget."
        trigger:
          "Each time a signed-in user navigates to the New Tab Page while the "
          "consumer Google Drive widget is enabled."
        user_data {
          type: ACCESS_TOKEN
        }
        data:
          "OAuth2 access token identifying the signed-in Google account."
        destination: GOOGLE_OWNED_SERVICE
        api_service_name: "drive.googleapis.com"
        internal {
          contacts {
            email: "chrome-desktop-ntp@google.com"
          }
        }
        last_reviewed: "2026-12-14"
      }
      policy {
        cookies_allowed: NO
        setting:
          "Users can control this feature by (1) selecting a non-Google "
          "default search engine in Chrome settings under 'Search Engine', "
          "(2) signing out, or (3) disabling the Google Drive widget."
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

GURL BuildConsumerDriveRequestUrl() {
  GURL url(kConsumerDriveFilesEndpoint);
  url = net::AppendQueryParameter(url, "orderBy", "recency desc");
  url = net::AppendQueryParameter(
      url, "q",
      "trashed = false and mimeType != 'application/vnd.google-apps.folder'");
  url = net::AppendQueryParameter(url, "pageSize",
                                  base::NumberToString(kMaxFilesRequested));
  url = net::AppendQueryParameter(
      url, "fields",
      "files(id,name,mimeType,webViewLink,viewedByMeTime,modifiedTime)");
  return url;
}

std::optional<base::Time> ParseTimestamp(const base::DictValue& dict,
                                         std::string_view key) {
  const std::string* timestamp_str = dict.FindString(key);
  if (!timestamp_str) {
    return std::nullopt;
  }
  base::Time parsed_time;
  if (!base::Time::FromUTCString(timestamp_str->c_str(), &parsed_time)) {
    return std::nullopt;
  }
  return parsed_time;
}

std::optional<base::Time> GetMostRecentTime(
    std::initializer_list<std::optional<base::Time>> candidates) {
  std::optional<base::Time> result;
  for (const auto& candidate : candidates) {
    if (candidate.has_value() &&
        (!result.has_value() || *candidate > *result)) {
      result = candidate;
    }
  }
  return result;
}

file_suggestion::mojom::TimeBucket ComputeTimeBucket(
    std::optional<base::Time> activity_time) {
  if (!activity_time.has_value()) {
    return file_suggestion::mojom::TimeBucket::kRecent;
  }
  const base::TimeDelta age = base::Time::Now() - *activity_time;
  if (age < base::Days(7)) {
    return file_suggestion::mojom::TimeBucket::kRecent;
  }
  if (age < base::Days(14)) {
    return file_suggestion::mojom::TimeBucket::kLastWeek;
  }
  return file_suggestion::mojom::TimeBucket::kEarlierThisMonth;
}

std::u16string FormatActivityDate(base::Time time, base::Time now) {
  base::Time::Exploded time_exploded;
  base::Time::Exploded now_exploded;
  time.LocalExplode(&time_exploded);
  now.LocalExplode(&now_exploded);
  const auto& formatter =
      base::i18n::IcuBridge::GetInstance().date_time_formatter();
  if (time_exploded.year == now_exploded.year) {
    return formatter.Format(time, base::i18n::datetime_options::MD::Medium());
  }
  return formatter.Format(time, base::i18n::datetime_options::YMD::Medium());
}

std::string CreateJustificationText(std::optional<base::Time> viewed_time,
                                    std::optional<base::Time> modified_time) {
  if (!viewed_time.has_value() && !modified_time.has_value()) {
    return l10n_util::GetStringUTF8(
        IDS_NTP_MODULES_CONSUMER_DRIVE_RECENTLY_USED);
  }

  const bool is_edited =
      modified_time.has_value() &&
      (!viewed_time.has_value() || *modified_time >= *viewed_time);
  const base::Time activity_time = is_edited ? *modified_time : *viewed_time;
  const base::Time now = base::Time::Now();
  const base::Time midnight_today = now.LocalMidnight();
  const base::Time midnight_yesterday =
      midnight_today.LocalMidnightWithOffset(-1);
  if (activity_time >= midnight_today) {
    return l10n_util::GetStringUTF8(
        is_edited ? IDS_NTP_MODULES_CONSUMER_DRIVE_EDITED_TODAY
                  : IDS_NTP_MODULES_CONSUMER_DRIVE_OPENED_TODAY);
  }
  if (activity_time >= midnight_yesterday) {
    return l10n_util::GetStringUTF8(
        is_edited ? IDS_NTP_MODULES_CONSUMER_DRIVE_EDITED_YESTERDAY
                  : IDS_NTP_MODULES_CONSUMER_DRIVE_OPENED_YESTERDAY);
  }
  return l10n_util::GetStringFUTF8(
      is_edited ? IDS_NTP_MODULES_CONSUMER_DRIVE_EDITED_DATE
                : IDS_NTP_MODULES_CONSUMER_DRIVE_OPENED_DATE,
      FormatActivityDate(activity_time, now));
}

}  // namespace

std::unique_ptr<network::SimpleURLLoader> CreateConsumerDriveUrlLoader(
    const std::string& access_token) {
  auto resource_request = std::make_unique<network::ResourceRequest>();
  resource_request->method = net::HttpRequestHeaders::kGetMethod;
  resource_request->url = BuildConsumerDriveRequestUrl();
  // Cookies should not be allowed.
  resource_request->credentials_mode = network::mojom::CredentialsMode::kOmit;
  // Ignore HTTP cache for fresh results.
  resource_request->load_flags =
      net::LOAD_BYPASS_CACHE | net::LOAD_DISABLE_CACHE;
  resource_request->headers.SetHeader(net::HttpRequestHeaders::kAuthorization,
                                      base::StrCat({"Bearer ", access_token}));

  auto url_loader = network::SimpleURLLoader::Create(
      std::move(resource_request), kConsumerDriveTrafficAnnotation);
  url_loader->SetRetryOptions(0, network::SimpleURLLoader::RETRY_NEVER);
  return url_loader;
}

std::optional<std::vector<file_suggestion::mojom::FilePtr>>
ParseConsumerDriveFiles(const base::DictValue& dict,
                        ItemSuggestRequestResult& request_result) {
  const base::ListValue* files = dict.FindList("files");
  if (!files) {
    return std::nullopt;
  }

  std::vector<file_suggestion::mojom::FilePtr> document_list;
  for (const auto& item : *files) {
    const base::DictValue* item_dict = item.GetIfDict();
    if (!item_dict) {
      request_result = ItemSuggestRequestResult::kContentError;
      continue;
    }

    const std::string* id = item_dict->FindString("id");
    const std::string* title = item_dict->FindString("name");
    const std::string* mime_type = item_dict->FindString("mimeType");
    const std::string* web_view_link = item_dict->FindString("webViewLink");
    if (!id || id->empty() || !title || title->empty() || !mime_type ||
        mime_type->empty() || !web_view_link) {
      request_result = ItemSuggestRequestResult::kContentError;
      continue;
    }

    GURL item_url(*web_view_link);
    GURL icon_url(base::StrCat({kBaseFileIconUrl, *mime_type}));
    if (!item_url.is_valid() || !item_url.SchemeIsHTTPOrHTTPS() ||
        !icon_url.is_valid() || !icon_url.SchemeIsHTTPOrHTTPS()) {
      request_result = ItemSuggestRequestResult::kContentError;
      continue;
    }

    std::optional<base::Time> viewed_time =
        ParseTimestamp(*item_dict, "viewedByMeTime");
    std::optional<base::Time> modified_time =
        ParseTimestamp(*item_dict, "modifiedTime");

    auto mojo_drive_doc = file_suggestion::mojom::File::New();
    mojo_drive_doc->id = *id;
    mojo_drive_doc->title = *title;
    mojo_drive_doc->icon_url = std::move(icon_url);
    mojo_drive_doc->item_url = std::move(item_url);
    mojo_drive_doc->justification_text =
        CreateJustificationText(viewed_time, modified_time);
    mojo_drive_doc->recommendation_type = std::nullopt;
    // TODO(crbug.com/597012747): Hide the widget when no files have been
    // modified or opened in the last 90 days.
    mojo_drive_doc->time_bucket =
        ComputeTimeBucket(GetMostRecentTime({viewed_time, modified_time}));
    mojo_drive_doc->has_mention = false;
    document_list.push_back(std::move(mojo_drive_doc));

    if (document_list.size() >= kMaxFilesRequested) {
      break;
    }
  }
  return document_list;
}
