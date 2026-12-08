// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/public/common/loader/network_utils.h"

#include <string_view>

#include "base/feature_list.h"
#include "base/types/optional_ref.h"
#include "media/media_buildflags.h"
#include "net/http/http_request_headers.h"
#include "services/network/public/cpp/constants.h"
#include "services/network/public/mojom/fetch_api.mojom.h"
#include "third_party/blink/public/common/buildflags.h"
#include "third_party/blink/public/common/features.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

namespace blink {
namespace network_utils {

namespace {

constexpr char kJsonAcceptHeader[] = "application/json,*/*;q=0.5";
constexpr char kStylesheetAcceptHeader[] = "text/css,*/*;q=0.1";
constexpr char kWebBundleAcceptHeader[] = "application/webbundle;v=b2";
constexpr char kTextAcceptHeader[] = "text/plain,*/*;q=0.5";

}  // namespace

bool AlwaysAccessNetwork(
    const scoped_refptr<net::HttpResponseHeaders>& headers) {
  if (!headers)
    return false;

  // RFC 2616, section 14.9.
  return headers->HasHeaderValue("cache-control", "no-cache") ||
         headers->HasHeaderValue("cache-control", "no-store") ||
         headers->HasHeaderValue("pragma", "no-cache") ||
         headers->HasHeaderValue("vary", "*");
}

const char* ImageAcceptHeader() {
#if BUILDFLAG(ENABLE_JXL_DECODER) && BUILDFLAG(ENABLE_DAV1D_DECODER)
  if (base::FeatureList::IsEnabled(features::kJXLImageFormat)) {
    return "image/jxl,image/avif,image/webp,image/apng,image/svg+xml,image/*,*/"
           "*;q=0.8";
  }
  return "image/avif,image/webp,image/apng,image/svg+xml,image/*,*/*;q=0.8";
#elif BUILDFLAG(ENABLE_JXL_DECODER)
  if (base::FeatureList::IsEnabled(features::kJXLImageFormat)) {
    return "image/jxl,image/webp,image/apng,image/svg+xml,image/*,*/*;q=0.8";
  }
  return "image/webp,image/apng,image/svg+xml,image/*,*/*;q=0.8";
#elif BUILDFLAG(ENABLE_DAV1D_DECODER)
  return "image/avif,image/webp,image/apng,image/svg+xml,image/*,*/*;q=0.8";
#else
  return "image/webp,image/apng,image/svg+xml,image/*,*/*;q=0.8";
#endif
}

void SetAcceptHeader(net::HttpRequestHeaders& headers,
                     network::mojom::RequestDestination request_destination) {
  if (request_destination == network::mojom::RequestDestination::kJson ||
      request_destination == network::mojom::RequestDestination::kStyle ||
      request_destination == network::mojom::RequestDestination::kText ||
      request_destination == network::mojom::RequestDestination::kWebBundle ||
      request_destination == network::mojom::RequestDestination::kXslt) {
    headers.SetHeader(net::HttpRequestHeaders::kAccept,
                      GetAcceptHeaderForDestination(request_destination));
    return;
  }
  // Calling SetHeaderIfMissing() instead of SetHeader() because JS can
  // manually set an accept header on an XHR.
  headers.SetHeaderIfMissing(
      net::HttpRequestHeaders::kAccept,
      GetAcceptHeaderForDestination(request_destination));
}

const char* GetAcceptHeaderForDestination(
    network::mojom::RequestDestination request_destination) {
  if (request_destination == network::mojom::RequestDestination::kStyle ||
      request_destination == network::mojom::RequestDestination::kXslt) {
    return kStylesheetAcceptHeader;
  } else if (request_destination ==
             network::mojom::RequestDestination::kImage) {
    return ImageAcceptHeader();
  } else if (request_destination ==
             network::mojom::RequestDestination::kWebBundle) {
    return kWebBundleAcceptHeader;
  } else if (request_destination == network::mojom::RequestDestination::kJson) {
    return kJsonAcceptHeader;
  } else if (request_destination == network::mojom::RequestDestination::kText) {
    return kTextAcceptHeader;
  } else {
    return network::kDefaultAcceptHeaderValue;
  }
}

bool ShouldStripPingFromOnRedirect(
    std::string_view ping_from,
    base::optional_ref<const url::Origin> request_initiator,
    const GURL& new_url) {
  const bool is_missing_or_opaque_initiator =
      !request_initiator.has_value() || request_initiator->opaque();
  if (is_missing_or_opaque_initiator) {
    return true;
  }
  const GURL ping_from_url(ping_from);
  const bool is_http_ping_from =
      ping_from_url.is_valid() && ping_from_url.SchemeIs(url::kHttpScheme);
  return !is_http_ping_from && !request_initiator->IsSameOriginWith(new_url);
}

}  // namespace network_utils
}  // namespace blink
