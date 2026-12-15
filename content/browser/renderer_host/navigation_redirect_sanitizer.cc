// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/renderer_host/navigation_redirect_sanitizer.h"

#include <stddef.h>

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "components/link_header_util/link_header_util.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_status_code.h"
#include "net/http/http_util.h"
#include "net/http/http_version.h"
#include "net/url_request/redirect_info.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "third_party/blink/public/common/web_package/signed_exchange_consts.h"
#include "third_party/blink/public/mojom/navigation/navigation_params.mojom.h"
#include "third_party/blink/public/mojom/navigation/prefetched_signed_exchange_info.mojom.h"
#include "url/gurl.h"

namespace content {

namespace {

constexpr auto kAllowedRedirectHttpVersions = std::to_array<net::HttpVersion>({
    net::HttpVersion(1, 0),
    net::HttpVersion(1, 1),
    net::HttpVersion(2, 0),
});
constexpr net::HttpVersion kFallbackRedirectHttpVersion(1, 1);

constexpr auto kAllowedRedirectResponseHeaders =
    std::to_array<std::string_view>({
        // Required for Navigation Timing's timing allow check list.
        "Timing-Allow-Origin",
    });

// Fixed (header, token) pairs inspected by
// blink::network_utils::AlwaysAccessNetwork(). Uses literals rather than
// net::HttpResponseHeaders::k* constants because dllimport array addresses are
// not constant expressions in Windows component builds.
constexpr auto kAllowedRedirectResponseHeaderTokens =
    std::to_array<std::pair<std::string_view, std::string_view>>({
        {"cache-control", "no-cache"},
        {"cache-control", "no-store"},
        {"Pragma", "no-cache"},
        {"Vary", "*"},
    });

void AppendAllowedHeaderLines(
    const net::HttpResponseHeaders& source,
    std::vector<std::pair<std::string_view, std::string>>& out_headers) {
  size_t iter = 0;
  std::string name;
  std::string value;
  while (source.EnumerateHeaderLines(&iter, &name, &value)) {
    for (std::string_view allowed_name : kAllowedRedirectResponseHeaders) {
      if (base::EqualsCaseInsensitiveASCII(name, allowed_name) &&
          net::HttpUtil::IsValidHeaderValue(value)) {
        out_headers.emplace_back(allowed_name, std::move(value));
        break;
      }
    }
  }
}

void AppendAllowedPrefetchedSxgLinkHeaders(
    const net::HttpResponseHeaders& source,
    base::span<const blink::mojom::PrefetchedSignedExchangeInfoPtr>
        prefetched_signed_exchanges,
    std::vector<std::pair<std::string_view, std::string>>& out_headers) {
  if (prefetched_signed_exchanges.empty()) {
    return;
  }
  std::optional<std::string> link_header = source.GetNormalizedHeader("Link");
  if (!link_header) {
    return;
  }

  for (const auto& token : link_header_util::SplitLinkHeader(*link_header)) {
    std::unordered_map<std::string, std::optional<std::string>> params;
    std::optional<std::string> link_url =
        link_header_util::ParseLinkHeaderValue(token, params);
    if (!link_url) {
      continue;
    }

    auto find_value =
        [&params](std::string_view key) -> std::optional<std::string_view> {
      auto it = params.find(std::string(key));
      if (it == params.end() || !it->second) {
        return std::nullopt;
      }
      return *it->second;
    };

    const std::optional<std::string_view> rel = find_value("rel");
    const std::optional<std::string_view> type = find_value("type");
    const std::optional<std::string_view> anchor = find_value("anchor");
    if (!rel || !base::EqualsCaseInsensitiveASCII(*rel, "alternate") || !type ||
        !base::EqualsCaseInsensitiveASCII(*type,
                                          blink::kSignedExchangeMimeType) ||
        !anchor || anchor->empty()) {
      continue;
    }

    const GURL alt_url(*link_url);
    const GURL anchor_url(*anchor);
    if (!alt_url.is_valid() || !anchor_url.is_valid()) {
      continue;
    }

    const bool matches_prefetched = std::ranges::any_of(
        prefetched_signed_exchanges, [&](const auto& exchange) {
          return exchange && exchange->outer_url == alt_url &&
                 exchange->inner_url == anchor_url;
        });
    if (!matches_prefetched) {
      continue;
    }

    // Reconstruct the Link entry with only the parameters inspected by
    // blink::AlternateSignedExchangeResourceInfo, preserving `*anchor` verbatim
    // so Blink's exact-string map lookup against the inner Link header matches.
    std::string rebuilt =
        base::StrCat({"<", alt_url.spec(), ">; rel=\"alternate\"; type=\"",
                      blink::kSignedExchangeMimeType,
                      "\"; anchor=", net::HttpUtil::Quote(*anchor)});
    if (auto it = params.find(blink::kSignedExchangeVariantsHeader);
        it != params.end()) {
      if (!it->second) {
        continue;
      }
      base::StrAppend(&rebuilt, {"; ", blink::kSignedExchangeVariantsHeader,
                                 "=", net::HttpUtil::Quote(*it->second)});
    }
    if (auto it = params.find(blink::kSignedExchangeVariantKeyHeader);
        it != params.end()) {
      if (!it->second) {
        continue;
      }
      base::StrAppend(&rebuilt, {"; ", blink::kSignedExchangeVariantKeyHeader,
                                 "=", net::HttpUtil::Quote(*it->second)});
    }
    if (net::HttpUtil::IsValidHeaderValue(rebuilt)) {
      out_headers.emplace_back("Link", std::move(rebuilt));
    }
  }
}

scoped_refptr<net::HttpResponseHeaders> BuildSanitizedRedirectHeaders(
    const net::HttpResponseHeaders& original,
    base::span<const blink::mojom::PrefetchedSignedExchangeInfoPtr>
        prefetched_signed_exchanges) {
  net::HttpVersion version = original.GetHttpVersion();
  if (!std::ranges::contains(kAllowedRedirectHttpVersions, version)) {
    version = kFallbackRedirectHttpVersion;
  }

  const int status_code = original.response_code();
  const std::string status =
      base::StrCat({base::NumberToString(status_code), " ",
                    net::GetHttpReasonPhrase(status_code)});
  net::HttpResponseHeaders::Builder builder(version, status);

  std::vector<std::pair<std::string_view, std::string>> owned_headers;
  AppendAllowedHeaderLines(original, owned_headers);
  AppendAllowedPrefetchedSxgLinkHeaders(original, prefetched_signed_exchanges,
                                        owned_headers);
  for (const auto& [name, value] : owned_headers) {
    builder.AddHeader(name, value);
  }
  for (const auto& [name, token] : kAllowedRedirectResponseHeaderTokens) {
    if (original.HasHeaderValue(name, token)) {
      builder.AddHeader(name, token);
    }
  }

  return builder.Build();
}

network::mojom::URLResponseHeadPtr BuildSanitizedRedirectResponseHead(
    const network::mojom::URLResponseHead* original,
    base::span<const blink::mojom::PrefetchedSignedExchangeInfoPtr>
        prefetched_signed_exchanges) {
  if (!original) {
    return nullptr;
  }
  auto sanitized = network::mojom::URLResponseHead::New();
  sanitized->network_accessed = original->network_accessed;
  if (original->headers) {
    sanitized->headers = BuildSanitizedRedirectHeaders(
        *original->headers, prefetched_signed_exchanges);
  }
  return sanitized;
}

net::RedirectInfo BuildSanitizedRedirectInfo(const net::RedirectInfo& original,
                                             bool is_final_entry,
                                             bool sanitize_final_url,
                                             std::string_view final_referrer) {
  net::RedirectInfo sanitized;
  sanitized.new_url = (is_final_entry && !sanitize_final_url)
                          ? original.new_url
                          : original.new_url.DeprecatedGetOriginAsURL();
  sanitized.new_method = original.new_method;
  sanitized.new_referrer = std::string(final_referrer);
  if (is_final_entry) {
    sanitized.critical_ch_restart_time = original.critical_ch_restart_time;
  }
  return sanitized;
}

}  // namespace

blink::mojom::NavigationRedirectParamsPtr BuildSanitizedRedirectParams(
    const blink::mojom::NavigationRedirectParams& original,
    bool is_final_entry,
    bool sanitize_final_url,
    std::string_view final_referrer,
    base::span<const blink::mojom::PrefetchedSignedExchangeInfoPtr>
        prefetched_signed_exchanges) {
  return blink::mojom::NavigationRedirectParams::New(
      BuildSanitizedRedirectInfo(original.redirect_info, is_final_entry,
                                 sanitize_final_url, final_referrer),
      BuildSanitizedRedirectResponseHead(
          original.response_head.get(),
          is_final_entry
              ? prefetched_signed_exchanges
              : base::span<
                    const blink::mojom::PrefetchedSignedExchangeInfoPtr>()));
}

}  // namespace content
