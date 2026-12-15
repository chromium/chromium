// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/renderer_host/navigation_redirect_sanitizer.h"

#include <string>
#include <utility>
#include <vector>

#include "base/memory/scoped_refptr.h"
#include "base/strings/string_view_util.h"
#include "base/time/time.h"
#include "net/base/ip_address.h"
#include "net/base/ip_endpoint.h"
#include "net/base/load_timing_internal_info.h"
#include "net/cookies/site_for_cookies.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_version.h"
#include "net/url_request/redirect_info.h"
#include "net/url_request/referrer_policy.h"
#include "services/network/public/mojom/link_header.mojom.h"
#include "services/network/public/mojom/parsed_headers.mojom.h"
#include "services/network/public/mojom/service_worker_router_info.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/navigation/navigation_params.mojom.h"
#include "third_party/blink/public/mojom/navigation/prefetched_signed_exchange_info.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace content {

namespace {

blink::mojom::PrefetchedSignedExchangeInfoPtr MakePrefetchedSxg(
    const GURL& outer_url,
    const GURL& inner_url) {
  auto info = blink::mojom::PrefetchedSignedExchangeInfo::New();
  info->outer_url = outer_url;
  info->inner_url = inner_url;
  return info;
}

blink::mojom::NavigationRedirectParamsPtr MakeRedirectParams(
    scoped_refptr<net::HttpResponseHeaders> headers) {
  net::RedirectInfo info;
  info.new_url = GURL("https://target.example/path?secret=1");
  info.new_method = "POST";
  info.new_referrer = "https://old-referrer.example/private?token=1";
  info.original_initiator = url::Origin::Create(GURL("https://init.example"));
  info.status_code = 307;
  info.new_site_for_cookies =
      net::SiteForCookies::FromUrl(GURL("https://target.example/"));
  info.insecure_scheme_was_upgraded = true;
  info.is_signed_exchange_fallback_redirect = true;
  info.new_referrer_policy = net::ReferrerPolicy::NO_REFERRER;
  info.critical_ch_restart_time = base::TimeTicks() + base::Milliseconds(42);

  auto head = network::mojom::URLResponseHead::New();
  head->headers = std::move(headers);
  head->network_accessed = true;
  head->remote_endpoint = net::IPEndPoint(net::IPAddress(10, 0, 0, 1), 443);
  head->parsed_headers = network::mojom::ParsedHeaders::New();
  auto link = network::mojom::LinkHeader::New();
  link->href = GURL("https://target.example/parsed?secret=2");
  head->parsed_headers->link_headers.push_back(std::move(link));
  head->url_list_via_service_worker = {GURL("https://target.example/sw?s=1")};
  head->cache_storage_cache_name = "secret-cache";
  head->service_worker_router_info =
      network::mojom::ServiceWorkerRouterInfo::New();
  head->dns_aliases = {"internal.corp"};
  head->load_timing_internal_info = net::LoadTimingInternalInfo();
  head->request_cookies.emplace_back("sid", "secret");

  return blink::mojom::NavigationRedirectParams::New(std::move(info),
                                                     std::move(head));
}

TEST(NavigationRedirectSanitizerTest, AllowlistsRedirectInfoAndResponseHead) {
  auto headers =
      base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 307 Custom");
  auto original = MakeRedirectParams(std::move(headers));
  const base::TimeTicks expected_ch_time =
      original->redirect_info.critical_ch_restart_time;

  auto non_final = BuildSanitizedRedirectParams(
      *original, /*is_final_entry=*/false, /*sanitize_final_url=*/false,
      "https://final-referrer.example/", {});
  EXPECT_EQ(GURL("https://target.example/"), non_final->redirect_info.new_url);
  EXPECT_EQ("POST", non_final->redirect_info.new_method);
  EXPECT_EQ("https://final-referrer.example/",
            non_final->redirect_info.new_referrer);
  EXPECT_EQ(base::TimeTicks(),
            non_final->redirect_info.critical_ch_restart_time);
  EXPECT_FALSE(non_final->redirect_info.original_initiator.has_value());
  EXPECT_EQ(-1, non_final->redirect_info.status_code);
  EXPECT_TRUE(non_final->redirect_info.new_site_for_cookies.IsNull());
  EXPECT_FALSE(non_final->redirect_info.insecure_scheme_was_upgraded);
  EXPECT_FALSE(non_final->redirect_info.is_signed_exchange_fallback_redirect);
  EXPECT_EQ(net::ReferrerPolicy::CLEAR_ON_TRANSITION_FROM_SECURE_TO_INSECURE,
            non_final->redirect_info.new_referrer_policy);

  ASSERT_TRUE(non_final->response_head);
  EXPECT_TRUE(non_final->response_head->network_accessed);
  EXPECT_EQ(net::IPEndPoint(), non_final->response_head->remote_endpoint);
  EXPECT_FALSE(non_final->response_head->parsed_headers);
  EXPECT_TRUE(non_final->response_head->url_list_via_service_worker.empty());
  EXPECT_TRUE(non_final->response_head->cache_storage_cache_name.empty());
  EXPECT_FALSE(non_final->response_head->service_worker_router_info);
  EXPECT_TRUE(non_final->response_head->dns_aliases.empty());
  EXPECT_FALSE(non_final->response_head->load_timing_internal_info);
  EXPECT_TRUE(non_final->response_head->request_cookies.empty());

  auto final_kept = BuildSanitizedRedirectParams(
      *original, /*is_final_entry=*/true, /*sanitize_final_url=*/false,
      "https://final-referrer.example/", {});
  EXPECT_EQ(GURL("https://target.example/path?secret=1"),
            final_kept->redirect_info.new_url);
  EXPECT_EQ(expected_ch_time,
            final_kept->redirect_info.critical_ch_restart_time);

  auto final_sanitized = BuildSanitizedRedirectParams(
      *original, /*is_final_entry=*/true, /*sanitize_final_url=*/true,
      "https://final-referrer.example/", {});
  EXPECT_EQ(GURL("https://target.example/"),
            final_sanitized->redirect_info.new_url);
  EXPECT_EQ(expected_ch_time,
            final_sanitized->redirect_info.critical_ch_restart_time);

  auto null_head = blink::mojom::NavigationRedirectParams::New(
      original->redirect_info, nullptr);
  auto sanitized_null_head =
      BuildSanitizedRedirectParams(*null_head, /*is_final_entry=*/true,
                                   /*sanitize_final_url=*/false, "", {});
  EXPECT_FALSE(sanitized_null_head->response_head);

  auto null_headers = MakeRedirectParams(nullptr);
  auto sanitized_null_headers =
      BuildSanitizedRedirectParams(*null_headers, /*is_final_entry=*/true,
                                   /*sanitize_final_url=*/false, "", {});
  ASSERT_TRUE(sanitized_null_headers->response_head);
  EXPECT_FALSE(sanitized_null_headers->response_head->headers);
}

TEST(NavigationRedirectSanitizerTest, NormalizesStatusLineAndHttpVersion) {
  {
    auto original = MakeRedirectParams(
        base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/0.9 200"));
    ASSERT_EQ(net::HttpVersion(0, 9),
              original->response_head->headers->GetHttpVersion());
    auto sanitized =
        BuildSanitizedRedirectParams(*original, /*is_final_entry=*/false,
                                     /*sanitize_final_url=*/false, "", {});
    const auto& headers = *sanitized->response_head->headers;
    EXPECT_EQ(net::HttpVersion(1, 1), headers.GetHttpVersion());
    EXPECT_EQ(200, headers.response_code());
    EXPECT_EQ("OK", headers.GetStatusText());
  }
  {
    auto original =
        MakeRedirectParams(base::MakeRefCounted<net::HttpResponseHeaders>(
            "HTTP/2.0 302 Secret Reason"));
    auto sanitized =
        BuildSanitizedRedirectParams(*original, /*is_final_entry=*/false,
                                     /*sanitize_final_url=*/false, "", {});
    const auto& headers = *sanitized->response_head->headers;
    EXPECT_EQ(net::HttpVersion(2, 0), headers.GetHttpVersion());
    EXPECT_EQ(302, headers.response_code());
    EXPECT_EQ("Found", headers.GetStatusText());
  }
  {
    auto original =
        MakeRedirectParams(base::MakeRefCounted<net::HttpResponseHeaders>(
            "HTTP/1.0 599 Secret Reason"));
    auto sanitized =
        BuildSanitizedRedirectParams(*original, /*is_final_entry=*/false,
                                     /*sanitize_final_url=*/false, "", {});
    const auto& headers = *sanitized->response_head->headers;
    EXPECT_EQ(net::HttpVersion(1, 0), headers.GetHttpVersion());
    EXPECT_EQ(599, headers.response_code());
    EXPECT_EQ("Unknown Status Code", headers.GetStatusText());
  }
}

TEST(NavigationRedirectSanitizerTest,
     CopiesAllowedHeadersAndAlwaysAccessNetworkTokens) {
  auto headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      base::MakeStringViewWithNulChars(
          "HTTP/1.1 302 Found\0"
          "Timing-Allow-Origin: https://a.example, https://b.example\0"
          "Timing-Allow-Origin: https://bad.example\rinjected\0"
          "Timing-Allow-Origin: https://c.example\0"
          "Cache-Control: no-cache, no-store, no-cache=\"secret\", private, "
          "max-age=60\0"
          "Pragma: no-cache\0"
          "Vary: *, Cookie\0"
          "Location: https://target.example/secret?token=1\0"
          "Refresh: 0; url=https://target.example/secret\0"
          "Content-Location: https://target.example/secret\0"
          "Link: <https://target.example/preload>; rel=preload\0"
          "X-Secret: sensitive\0\0"));
  auto original = MakeRedirectParams(std::move(headers));

  auto sanitized = BuildSanitizedRedirectParams(
      *original, /*is_final_entry=*/true, /*sanitize_final_url=*/false, "", {});
  const auto& out = *sanitized->response_head->headers;

  EXPECT_EQ("https://a.example, https://b.example, https://c.example",
            out.GetNormalizedHeader("Timing-Allow-Origin"));
  EXPECT_TRUE(out.HasHeaderValue("Cache-Control", "no-cache"));
  EXPECT_TRUE(out.HasHeaderValue("Cache-Control", "no-store"));
  EXPECT_FALSE(out.HasHeaderValue("Cache-Control", "no-cache=\"secret\""));
  EXPECT_FALSE(out.HasHeaderValue("Cache-Control", "private"));
  EXPECT_FALSE(out.HasHeaderValue("Cache-Control", "max-age=60"));
  EXPECT_TRUE(out.HasHeaderValue("Pragma", "no-cache"));
  EXPECT_TRUE(out.HasHeaderValue("Vary", "*"));
  EXPECT_FALSE(out.HasHeaderValue("Vary", "Cookie"));
  EXPECT_FALSE(out.HasHeader("Location"));
  EXPECT_FALSE(out.HasHeader("Refresh"));
  EXPECT_FALSE(out.HasHeader("Content-Location"));
  EXPECT_FALSE(out.HasHeader("Link"));
  EXPECT_FALSE(out.HasHeader("X-Secret"));
}

TEST(NavigationRedirectSanitizerTest,
     FiltersPrefetchedSxgLinkHeadersOnFinalHopOnly) {
  auto headers =
      base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 303 See Other");
  headers->SetHeader(
      "Link",
      "<https://dist.example/preload?secret=1>; rel=preload, "
      "<https://dist.example/wrong-type.sxg>; rel=\"alternate\"; "
      "type=\"application/octet-stream\"; anchor=\"https://pub.example/a.js\", "
      "<https://dist.example/unmatched.sxg>; rel=\"alternate\"; "
      "type=\"application/signed-exchange;v=b3\"; "
      "anchor=\"https://pub.example/a.js\", "
      "<https://dist.example/a,b.sxg>; rel=\"alternate\"; "
      "type=\"application/signed-exchange;v=b3\"; "
      "anchor=\"https://pub.example/wrong.js\", "
      "<https://dist.example/a,b.sxg>; rel=\"alternate\"; "
      "type=\"application/signed-exchange;v=b3\"; "
      "anchor=\"https://pub.example/a.js\"; variants-04, "
      "<https://dist.example/a,b.sxg>; REL=\"ALTERNATE\"; "
      "TYPE=\"APPLICATION/SIGNED-EXCHANGE;V=B3\"; "
      "anchor=\"https://pub.example/a.js\"; "
      "variants-04=\"accept;image/jpeg;image/webp\"; "
      "variant-key-04=\"image/webp\"; x-secret=\"leak\", "
      "<https://dist.example/root.sxg>; rel=\"alternate\"; "
      "type=\"application/signed-exchange;v=b3\"; "
      "anchor=\"https://pub.example\"");
  auto original = MakeRedirectParams(std::move(headers));

  std::vector<blink::mojom::PrefetchedSignedExchangeInfoPtr> sxgs;
  sxgs.push_back(nullptr);
  sxgs.push_back(MakePrefetchedSxg(GURL("https://dist.example/a,b.sxg"),
                                   GURL("https://pub.example/a.js")));
  sxgs.push_back(MakePrefetchedSxg(GURL("https://dist.example/root.sxg"),
                                   GURL("https://pub.example/")));

  // Non-final hops drop Link even when prefetched signed exchanges are present.
  auto non_final =
      BuildSanitizedRedirectParams(*original, /*is_final_entry=*/false,
                                   /*sanitize_final_url=*/false, "", sxgs);
  EXPECT_FALSE(non_final->response_head->headers->HasHeader("Link"));

  // Final hop keeps only matching rel=alternate SXG entries, preserving commas
  // inside target URLs and non-canonical anchor strings verbatim.
  auto final_entry =
      BuildSanitizedRedirectParams(*original, /*is_final_entry=*/true,
                                   /*sanitize_final_url=*/false, "", sxgs);
  EXPECT_EQ(
      "<https://dist.example/a,b.sxg>; rel=\"alternate\"; "
      "type=\"application/signed-exchange;v=b3\"; "
      "anchor=\"https://pub.example/a.js\"; "
      "variants-04=\"accept;image/jpeg;image/webp\"; "
      "variant-key-04=\"image/webp\", "
      "<https://dist.example/root.sxg>; rel=\"alternate\"; "
      "type=\"application/signed-exchange;v=b3\"; "
      "anchor=\"https://pub.example\"",
      final_entry->response_head->headers->GetNormalizedHeader("Link"));
}

}  // namespace

}  // namespace content
