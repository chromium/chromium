// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/variations/net/variations_url_loader_throttle.h"

#include <optional>
#include <string>

#include "components/variations/net/variations_http_headers.h"
#include "components/variations/variations.mojom.h"
#include "services/network/public/cpp/resource_request.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace variations {
namespace {

variations::mojom::VariationsHeadersPtr MakeTestVariationsHeaders() {
  auto headers = variations::mojom::VariationsHeaders::New();
  headers->headers_map[variations::mojom::GoogleWebVisibility::ANY] =
      "any-context-header";
  headers->headers_map[variations::mojom::GoogleWebVisibility::FIRST_PARTY] =
      "first-party-header";
  return headers;
}

TEST(VariationsURLLoaderThrottleTest,
     WillStartRequestStripsPreExistingHeaderWhenHeadersNull) {
  VariationsURLLoaderThrottle throttle(/*variations_headers=*/nullptr);
  blink::URLLoaderThrottle* base_throttle = &throttle;

  network::ResourceRequest request;
  request.url = GURL("https://www.google.com/");
  request.cors_exempt_headers.SetHeader(kClientDataHeader, "stale-header");

  bool defer = false;
  base_throttle->WillStartRequest(&request, &defer);

  EXPECT_FALSE(request.cors_exempt_headers.HasHeader(kClientDataHeader));
}

TEST(VariationsURLLoaderThrottleTest,
     WillStartRequestStripsPreExistingHeaderForIneligibleUrl) {
  for (const char* ineligible_url :
       {"https://www.example.com/", "http://www.google.com/"}) {
    VariationsURLLoaderThrottle throttle(MakeTestVariationsHeaders());
    blink::URLLoaderThrottle* base_throttle = &throttle;

    network::ResourceRequest request;
    request.url = GURL(ineligible_url);
    request.cors_exempt_headers.SetHeader(kClientDataHeader, "stale-header");

    bool defer = false;
    base_throttle->WillStartRequest(&request, &defer);

    EXPECT_FALSE(request.cors_exempt_headers.HasHeader(kClientDataHeader))
        << ineligible_url;
  }
}

TEST(VariationsURLLoaderThrottleTest, GetOwnerRequiresHttpsTopFrameOrigin) {
  // An http:// Google top-frame origin must not be treated as Owner::kGoogle,
  // so requests receive ANY headers rather than FIRST_PARTY headers.
  {
    VariationsURLLoaderThrottle throttle(
        MakeTestVariationsHeaders(),
        url::Origin::Create(GURL("http://www.google.com/")));
    blink::URLLoaderThrottle* base_throttle = &throttle;

    network::ResourceRequest request;
    request.url = GURL("https://www.google.com/");
    request.request_initiator =
        url::Origin::Create(GURL("https://www.google.com/"));
    request.is_outermost_main_frame = false;

    bool defer = false;
    base_throttle->WillStartRequest(&request, &defer);

    EXPECT_EQ(request.cors_exempt_headers.GetHeader(kClientDataHeader),
              std::optional<std::string>("any-context-header"));
  }

  // An https:// Google top-frame origin is treated as Owner::kGoogle and
  // receives FIRST_PARTY headers.
  {
    VariationsURLLoaderThrottle throttle(
        MakeTestVariationsHeaders(),
        url::Origin::Create(GURL("https://www.google.com/")));
    blink::URLLoaderThrottle* base_throttle = &throttle;

    network::ResourceRequest request;
    request.url = GURL("https://www.google.com/");
    request.request_initiator =
        url::Origin::Create(GURL("https://www.google.com/"));
    request.is_outermost_main_frame = false;

    bool defer = false;
    base_throttle->WillStartRequest(&request, &defer);

    EXPECT_EQ(request.cors_exempt_headers.GetHeader(kClientDataHeader),
              std::optional<std::string>("first-party-header"));
  }
}

}  // namespace
}  // namespace variations
