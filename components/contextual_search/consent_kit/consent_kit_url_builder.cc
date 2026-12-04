// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/contextual_search/consent_kit/consent_kit_url_builder.h"

#include <string>
#include <vector>

#include "base/base64.h"
#include "base/i18n/language_tag.h"
#include "base/json/json_writer.h"
#include "base/logging.h"
#include "base/strings/string_number_conversions.h"
#include "base/uuid.h"
#include "base/values.h"
#include "net/base/url_util.h"
#include "url/gurl.h"

namespace drive {

namespace {

// Base URL for the desktop ConsentKit UI, loaded in an iframe.
constexpr char kConsentKitBaseUrl[] =
    "https://consent.google.com/signedin/landing";

// Base URL for the mobile ConsentKit UI, loaded top-level in a WebView.
constexpr char kConsentKitWebViewBaseUrl[] =
    "https://consent.google.com/signedin/embedded/landing";

}  // namespace

ConsentKitUrlBuilder::ConsentKitUrlBuilder() = default;
ConsentKitUrlBuilder::~ConsentKitUrlBuilder() = default;

void ConsentKitUrlBuilder::SetSessionIndex(int session_index) {
  session_index_ = session_index;
}

void ConsentKitUrlBuilder::SetLocale(const base::i18n::LanguageTag& locale) {
  locale_ = locale;
}

void ConsentKitUrlBuilder::SetFlowId(int32_t flow_id) {
  flow_id_ = flow_id;
}

void ConsentKitUrlBuilder::SetProductId(int32_t product_id) {
  product_id_ = product_id;
}

void ConsentKitUrlBuilder::SetProductSurface(int32_t product_surface) {
  product_surface_ = product_surface;
}

void ConsentKitUrlBuilder::SetEntrypointId(const std::string& entrypoint_id) {
  entrypoint_id_ = entrypoint_id;
}

void ConsentKitUrlBuilder::SetHostOrigins(
    std::vector<std::string> host_origins) {
  host_origins_ = std::move(host_origins);
}

void ConsentKitUrlBuilder::SetDarkMode(bool is_dark_mode) {
  is_dark_mode_ = is_dark_mode;
}

void ConsentKitUrlBuilder::SetUseWebViewEndpoint(bool use_web_view_endpoint) {
  use_web_view_endpoint_ = use_web_view_endpoint;
}

GURL ConsentKitUrlBuilder::Build() {
  // Manually construct 0-indexed JSPB arrays to match the wire format expected
  // by the ConsentKit server.
  //
  // PrivacyPrimitiveConfig layout:
  // [
  //   0: FlowParams [flow_id]
  //   1: ProductEntryPoint [product_id, product_surface, entrypoint_opaque_id]
  //   2: SessionInfo [ [null, null, session_id] ] (SharedConsentSessionId)
  //   3: PresentationParams [locale]
  //   4: WebPlatformParams [ [session_index], integration_type ]
  // ]

  base::ListValue flow_params = base::ListValue().Append(flow_id_);

  base::ListValue product_entry_point = base::ListValue::with_capacity(3)
                                            .Append(product_id_)
                                            .Append(product_surface_)
                                            .Append(entrypoint_id_);

  base::ListValue shared_consent_session_id =
      base::ListValue::with_capacity(3)
          .Append(base::Value())
          .Append(base::Value())
          .Append(base::Uuid::GenerateRandomV4().AsLowercaseString());

  base::ListValue session_info =
      base::ListValue().Append(std::move(shared_consent_session_id));

  base::ListValue presentation_params = base::ListValue::with_capacity(2)
                                            .Append(locale_.tag_string())
                                            .Append(is_dark_mode_ ? 2 : 1);

  base::ListValue user_info = base::ListValue().Append(session_index_);

  base::ListValue web_platform_params = base::ListValue::with_capacity(2)
                                            .Append(std::move(user_info))
                                            .Append(1);  // WEB_SEARCH_EMBEDDED

  base::ListValue config_list = base::ListValue::with_capacity(5)
                                    .Append(std::move(flow_params))
                                    .Append(std::move(product_entry_point))
                                    .Append(std::move(session_info))
                                    .Append(std::move(presentation_params))
                                    .Append(std::move(web_platform_params));

  std::string json_config;
  if (!base::JSONWriter::Write(config_list, &json_config)) {
    DLOG(ERROR) << "Failed to serialize PrivacyPrimitiveConfig to JSON";
    return GURL();  // Invalid URL
  }

  // --- Assemble URL ---
  GURL url(use_web_view_endpoint_ ? kConsentKitWebViewBaseUrl
                                  : kConsentKitBaseUrl);

  // Required Parameters:
  url = net::AppendQueryParameter(url, "ppc", json_config);
  url = net::AppendQueryParameter(url, "authuser",
                                  base::NumberToString(session_index_));
  url = net::AppendQueryParameter(url, "hl", locale_.tag_string());
  if (!use_web_view_endpoint_) {
    for (const auto& origin : host_origins_) {
      url = net::AppendQueryParameter(url, "origin", origin);
    }
  }
  url = net::AppendQueryParameter(url, "allowNonWebView", "true");

  if (is_dark_mode_) {
    url = net::AppendQueryParameter(url, "theme", "2");
    url = net::AppendQueryParameter(url, "color_scheme", "dark");
  } else {
    url = net::AppendQueryParameter(url, "theme", "1");
    url = net::AppendQueryParameter(url, "color_scheme", "light");
  }

  return url;
}

}  // namespace drive
