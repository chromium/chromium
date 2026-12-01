// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef NET_PROXY_RESOLUTION_PROXY_RESOLVER_APPLE_REQUEST_H_
#define NET_PROXY_RESOLUTION_PROXY_RESOLVER_APPLE_REQUEST_H_

#include <CoreFoundation/CoreFoundation.h>

#include "base/apple/scoped_cftyperef.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "net/base/net_export.h"

namespace net {

class ProxyList;

// Executes one PAC URL or inline script on the shared CFNetwork run loop.
// Construct and destroy on the caller's sequence. Completion is always posted
// back to that sequence; destruction cancels delivery without blocking it.
class NET_EXPORT ProxyResolverAppleRequest {
 public:
  // Returns a net error, the proxy list, and ownership of any CFNetwork error.
  using ResultCallback = base::OnceCallback<
      void(int, ProxyList, base::apple::ScopedCFTypeRef<CFErrorRef>)>;

  ProxyResolverAppleRequest(CFURLRef pac_url,
                            CFURLRef query_url,
                            ResultCallback callback);
  ProxyResolverAppleRequest(CFStringRef script,
                            CFURLRef query_url,
                            ResultCallback callback);
  ~ProxyResolverAppleRequest();

  ProxyResolverAppleRequest(const ProxyResolverAppleRequest&) = delete;
  ProxyResolverAppleRequest& operator=(const ProxyResolverAppleRequest&) =
      delete;

 private:
  class Context;

  ProxyResolverAppleRequest(CFURLRef pac_url,
                            CFStringRef script,
                            CFURLRef query_url,
                            ResultCallback callback);
  void OnResult(int net_error,
                ProxyList proxy_list,
                base::apple::ScopedCFTypeRef<CFErrorRef> error);

  ResultCallback callback_;
  scoped_refptr<Context> context_;
  SEQUENCE_CHECKER(sequence_checker_);
  base::WeakPtrFactory<ProxyResolverAppleRequest> weak_factory_{this};
};

}  // namespace net

#endif  // NET_PROXY_RESOLUTION_PROXY_RESOLVER_APPLE_REQUEST_H_
