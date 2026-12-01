// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef NET_PROXY_RESOLUTION_PROXY_RESOLVER_APPLE_REQUEST_INTERNAL_H_
#define NET_PROXY_RESOLUTION_PROXY_RESOLVER_APPLE_REQUEST_INTERNAL_H_

#include <CoreFoundation/CFURL.h>

namespace net {

class ProxyList;

namespace internal {

// Legacy PAC fallback. Runs on the calling thread, but shares synchronization
// with the async executor in proxy_resolver_apple_request.cc.
// TODO(crbug.com/570599719): Remove this header once
// `features::kAsyncProxyResolverApple` launches.
int ResolvePacUrlSynchronously(CFURLRef pac_url,
                               CFURLRef query_url,
                               ProxyList& proxy_list);

}  // namespace internal
}  // namespace net

#endif  // NET_PROXY_RESOLUTION_PROXY_RESOLVER_APPLE_REQUEST_INTERNAL_H_
