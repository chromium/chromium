// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromeos/components/quick_answers/search_result_loader.h"

#include <optional>
#include <string_view>
#include <utility>

#include "base/functional/bind.h"
#include "base/i18n/language_tag.h"
#include "base/json/json_writer.h"
#include "base/strings/escape.h"
#include "base/types/optional_util.h"
#include "chromeos/components/quick_answers/quick_answers_model.h"
#include "chromeos/components/quick_answers/search_result_parsers/search_response_parser.h"
#include "chromeos/services/assistant/public/shared/constants.h"
#include "net/base/url_util.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "url/gurl.h"

namespace quick_answers {
namespace {

// The JSON we generate looks like this:
// {
//   "query": {
//     "raw_query": "23 cm"
//   }
//   "client_id": {
//     "client_type": "EXPERIMENTAL"
//   }
//   "request_context": {
//     "language_context": {
//        "language_code": "en-US"
//      }
//   }
// }
//
// Which is:
// DICT
//   "query": DICT
//     "raw_query": STRING
//   "client_id": DICT
//     "client_type": STRING
//   "request_context": DICT
//     "language_context": DICT
//       "language_code": STRING

constexpr std::string_view kQueryKey = "query";
constexpr std::string_view kRawQueryKey = "rawQuery";
constexpr std::string_view kClientTypeKey = "clientType";
constexpr std::string_view kClientIdKey = "clientId";
constexpr std::string_view kClientType = "QUICK_ANSWERS_CROS";
constexpr std::string_view kLanguageCodeKey = "languageCode";
constexpr std::string_view kLanguageContextKey = "languageContext";
constexpr std::string_view kRequestContextKey = "requestContext";

std::string BuildSearchRequestPayload(
    const std::string& selected_text,
    const base::i18n::LanguageTag* device_language) {
  base::DictValue payload;

  base::DictValue query;
  query.Set(kRawQueryKey, selected_text);
  payload.Set(kQueryKey, std::move(query));

  // TODO(llin): Change the client type.
  base::DictValue client_id;
  client_id.Set(kClientTypeKey, kClientType);
  payload.Set(kClientIdKey, std::move(client_id));

  base::DictValue request_context;
  base::DictValue language_context;
  language_context.Set(kLanguageCodeKey, device_language
                                             ? device_language->tag_string()
                                             : std::string_view());
  request_context.Set(kLanguageContextKey, std::move(language_context));
  payload.Set(kRequestContextKey, std::move(request_context));

  return base::WriteJson(payload).value_or("");
}

}  // namespace

SearchResultLoader::SearchResultLoader(
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
    ResultLoaderDelegate* delegate)
    : ResultLoader(url_loader_factory, delegate) {}

SearchResultLoader::~SearchResultLoader() = default;

void SearchResultLoader::BuildRequest(
    const PreprocessedOutput& preprocessed_output,
    BuildRequestCallback callback) const {
  GURL url = GURL(chromeos::assistant::kKnowledgeApiEndpoint);

  // Add encoded request payload.
  url = net::AppendOrReplaceQueryParameter(
      url, chromeos::assistant::kPayloadParamName,
      BuildSearchRequestPayload(
          preprocessed_output.query,
          base::OptionalToPtr(
              preprocessed_output.intent_info.device_language)));

  auto resource_request = std::make_unique<network::ResourceRequest>();
  resource_request->url = url;
  resource_request->site_for_cookies =
      net::SiteForCookies::FromUrl(resource_request->url);
  std::move(callback).Run(std::move(resource_request), std::string());
}

void SearchResultLoader::ProcessResponse(
    const PreprocessedOutput& preprocessed_output,
    std::optional<std::string> response_body,
    ResponseParserCallback complete_callback) {
  std::move(complete_callback).Run(ParseSearchResponse(*response_body));
}

}  // namespace quick_answers
