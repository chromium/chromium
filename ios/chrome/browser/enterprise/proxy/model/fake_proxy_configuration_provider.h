// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_ENTERPRISE_PROXY_MODEL_FAKE_PROXY_CONFIGURATION_PROVIDER_H_
#define IOS_CHROME_BROWSER_ENTERPRISE_PROXY_MODEL_FAKE_PROXY_CONFIGURATION_PROVIDER_H_

#import <functional>
#import <set>
#import <string>

#import "ios/web/public/proxy/proxy_configuration_provider.h"

class GURL;

namespace web {
class BrowserState;
}  // namespace web

// Fake `web::ProxyConfigurationProvider` that proxies the hosts given to it,
// and loads the others directly. It has no proxy configuration until a host is
// given.
class FakeProxyConfigurationProvider : public web::ProxyConfigurationProvider {
 public:
  explicit FakeProxyConfigurationProvider(web::BrowserState* browser_state);
  FakeProxyConfigurationProvider(const FakeProxyConfigurationProvider&) =
      delete;
  FakeProxyConfigurationProvider& operator=(
      const FakeProxyConfigurationProvider&) = delete;
  ~FakeProxyConfigurationProvider() override;

  // Proxies the URLs whose host is `host`.
  void AddProxiedHost(std::string host);

  // web::ProxyConfigurationProvider:
  ProxyRoute GetProxyRoute(const GURL& url) const override;

 private:
  std::set<std::string, std::less<>> proxied_hosts_;
};

#endif  // IOS_CHROME_BROWSER_ENTERPRISE_PROXY_MODEL_FAKE_PROXY_CONFIGURATION_PROVIDER_H_
