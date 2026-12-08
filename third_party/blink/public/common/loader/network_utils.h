// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_PUBLIC_COMMON_LOADER_NETWORK_UTILS_H_
#define THIRD_PARTY_BLINK_PUBLIC_COMMON_LOADER_NETWORK_UTILS_H_

#include <string_view>

#include "base/memory/scoped_refptr.h"
#include "base/types/optional_ref.h"
#include "net/http/http_response_headers.h"
#include "services/network/public/mojom/fetch_api.mojom-forward.h"
#include "third_party/blink/public/common/common_export.h"

class GURL;

namespace net {
class HttpRequestHeaders;
}  // namespace net

namespace url {
class Origin;
}  // namespace url

namespace blink {
namespace network_utils {

// Returns true if the headers indicate that this resource should always be
// revalidated or not cached.
BLINK_COMMON_EXPORT bool AlwaysAccessNetwork(
    const scoped_refptr<net::HttpResponseHeaders>& headers);

// Returns the accept header for image resources.
BLINK_COMMON_EXPORT const char* ImageAcceptHeader();

// Sets or update Accept header based on `request_destination`.
BLINK_COMMON_EXPORT void SetAcceptHeader(
    net::HttpRequestHeaders& headers,
    network::mojom::RequestDestination request_destination);

// Returns a Accept header string for `request_destination`.
BLINK_COMMON_EXPORT const char* GetAcceptHeaderForDestination(
    network::mojom::RequestDestination request_destination);

// Returns true if the Ping-From header should be stripped on a redirect to
// `new_url` for a hyperlink-auditing or no-cors request. Strips Ping-From
// when `request_initiator` is missing or opaque, or on cross-origin
// redirects unless `ping_from` is a valid http: URL.
// https://html.spec.whatwg.org/multipage/links.html#hyperlink-auditing
BLINK_COMMON_EXPORT bool ShouldStripPingFromOnRedirect(
    std::string_view ping_from,
    base::optional_ref<const url::Origin> request_initiator,
    const GURL& new_url);

}  // namespace network_utils
}  // namespace blink

#endif  // THIRD_PARTY_BLINK_PUBLIC_COMMON_LOADER_NETWORK_UTILS_H_
