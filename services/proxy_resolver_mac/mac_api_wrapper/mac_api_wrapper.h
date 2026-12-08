// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef SERVICES_PROXY_RESOLVER_MAC_MAC_API_WRAPPER_MAC_API_WRAPPER_H_
#define SERVICES_PROXY_RESOLVER_MAC_MAC_API_WRAPPER_MAC_API_WRAPPER_H_

#include <CoreFoundation/CoreFoundation.h>

#include <memory>

#include "base/apple/scoped_cftyperef.h"
#include "base/functional/callback_forward.h"
#include "url/gurl.h"

namespace net {
class ProxyList;
}  // namespace net

namespace proxy_resolver_mac {

// Abstract interface for macOS SystemConfiguration and CFNetwork proxy
// resolution APIs. This abstraction allows for testing without making actual
// system calls.
class MacAPIWrapper {
 public:
  // Destroying the request on the calling sequence cancels callback delivery.
  class PacRequest {
   public:
    virtual ~PacRequest() = default;
  };

  // Receives a net error, the proxy list, and ownership of any CFNetwork error.
  using PacResultCallback = base::OnceCallback<
      void(int, net::ProxyList, base::apple::ScopedCFTypeRef<CFErrorRef>)>;

  virtual ~MacAPIWrapper() = default;

  // Creates a MacAPIWrapper instance for production use.
  static std::unique_ptr<MacAPIWrapper> Create();

  // Wraps SCDynamicStoreCopyProxies() to get the system proxy configuration.
  // The "Copy" naming follows Apple's Core Foundation convention indicating
  // the caller takes ownership of the returned object.
  // Returns nullptr on failure.
  virtual base::apple::ScopedCFTypeRef<CFDictionaryRef> CopyProxies() = 0;

  // Wraps CFNetworkCopyProxiesForURL() to resolve proxies for a given URL.
  // The "Copy" naming follows Apple's Core Foundation convention indicating
  // the caller takes ownership of the returned object.
  // |url| is the URL to resolve proxies for.
  // |proxy_settings| is the proxy configuration from CopyProxies().
  // PAC URL/script entries require subsequent evaluation by the caller.
  // Returns nullptr on failure.
  virtual base::apple::ScopedCFTypeRef<CFArrayRef> CopyProxiesForURL(
      const GURL& url,
      CFDictionaryRef proxy_settings) = 0;

  // Fetches and evaluates the PAC script at `pac_url` for the destination
  // `query_url` and posts completion back to the calling sequence. Returns
  // nullptr without invoking the callback if evaluation could not be started.
  virtual std::unique_ptr<PacRequest> ExecutePacFromUrl(
      CFURLRef pac_url,
      const GURL& query_url,
      PacResultCallback callback) = 0;

  // Evaluates the inline PAC `script` for the destination `query_url` and posts
  // completion back to the calling sequence. Returns nullptr without invoking
  // the callback if evaluation could not be started.
  virtual std::unique_ptr<PacRequest> ExecutePacScript(
      CFStringRef script,
      const GURL& query_url,
      PacResultCallback callback) = 0;
};

}  // namespace proxy_resolver_mac

#endif  // SERVICES_PROXY_RESOLVER_MAC_MAC_API_WRAPPER_MAC_API_WRAPPER_H_
