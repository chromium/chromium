// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/enterprise/proxy/model/fake_proxy_configuration_provider.h"

#import <utility>

#import "url/gurl.h"

FakeProxyConfigurationProvider::FakeProxyConfigurationProvider(
    web::BrowserState* browser_state)
    : web::ProxyConfigurationProvider(browser_state) {}

FakeProxyConfigurationProvider::~FakeProxyConfigurationProvider() = default;

void FakeProxyConfigurationProvider::AddProxiedHost(std::string host) {
  proxied_hosts_.insert(std::move(host));
}

web::ProxyConfigurationProvider::ProxyRoute
FakeProxyConfigurationProvider::GetProxyRoute(const GURL& url) const {
  if (proxied_hosts_.empty()) {
    return ProxyRoute::kNoProxyConfigurations;
  }
  return proxied_hosts_.contains(url.host()) ? ProxyRoute::kProxied
                                             : ProxyRoute::kDirect;
}
