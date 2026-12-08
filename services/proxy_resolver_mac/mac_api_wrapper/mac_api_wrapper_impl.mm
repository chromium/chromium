// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/proxy_resolver_mac/mac_api_wrapper/mac_api_wrapper_impl.h"

#include <CFNetwork/CFNetwork.h>
#include <SystemConfiguration/SystemConfiguration.h>

#include <utility>

#include "base/apple/bridging.h"
#include "base/apple/scoped_cftyperef.h"
#include "net/base/apple/url_conversions.h"
#include "net/base/url_util.h"
#include "net/proxy_resolution/proxy_resolver_apple_request.h"

namespace proxy_resolver_mac {
namespace {

NSURL* GetNSURLForProxyResolution(const GURL& url) {
  // The system resolver expects HTTP(S) schemes for WebSocket URLs.
  return net::NSURLWithGURL(url.SchemeIsWSOrWSS()
                                ? net::ChangeWebSocketSchemeToHttpScheme(url)
                                : url);
}

class PacRequestImpl : public MacAPIWrapper::PacRequest {
 public:
  template <typename PacSource>
  PacRequestImpl(PacSource source,
                 CFURLRef query_url,
                 MacAPIWrapper::PacResultCallback callback)
      : request_(source, query_url, std::move(callback)) {}

 private:
  net::ProxyResolverAppleRequest request_;
};

template <typename PacSource>
std::unique_ptr<MacAPIWrapper::PacRequest> CreatePacRequest(
    PacSource source,
    const GURL& query_url,
    MacAPIWrapper::PacResultCallback callback) {
  NSURL* ns_url = GetNSURLForProxyResolution(query_url);
  if (!source || !ns_url) {
    return nullptr;
  }
  return std::make_unique<PacRequestImpl>(
      source, base::apple::NSToCFPtrCast(ns_url), std::move(callback));
}

}  // namespace

// static
std::unique_ptr<MacAPIWrapper> MacAPIWrapper::Create() {
  return std::make_unique<MacAPIWrapperImpl>();
}

MacAPIWrapperImpl::MacAPIWrapperImpl() = default;

MacAPIWrapperImpl::~MacAPIWrapperImpl() = default;

base::apple::ScopedCFTypeRef<CFDictionaryRef> MacAPIWrapperImpl::CopyProxies() {
  return base::apple::ScopedCFTypeRef<CFDictionaryRef>(
      SCDynamicStoreCopyProxies(nullptr));
}

base::apple::ScopedCFTypeRef<CFArrayRef> MacAPIWrapperImpl::CopyProxiesForURL(
    const GURL& url,
    CFDictionaryRef proxy_settings) {
  NSURL* ns_url = GetNSURLForProxyResolution(url);
  if (!ns_url) {
    return base::apple::ScopedCFTypeRef<CFArrayRef>();
  }

  return base::apple::ScopedCFTypeRef<CFArrayRef>(CFNetworkCopyProxiesForURL(
      base::apple::NSToCFPtrCast(ns_url), proxy_settings));
}

std::unique_ptr<MacAPIWrapper::PacRequest> MacAPIWrapperImpl::ExecutePacFromUrl(
    CFURLRef pac_url,
    const GURL& query_url,
    PacResultCallback callback) {
  return CreatePacRequest(pac_url, query_url, std::move(callback));
}

std::unique_ptr<MacAPIWrapper::PacRequest> MacAPIWrapperImpl::ExecutePacScript(
    CFStringRef script,
    const GURL& query_url,
    PacResultCallback callback) {
  return CreatePacRequest(script, query_url, std::move(callback));
}

}  // namespace proxy_resolver_mac
