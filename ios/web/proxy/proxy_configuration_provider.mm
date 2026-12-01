// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/web/public/proxy/proxy_configuration_provider.h"

#import <Foundation/Foundation.h>
#import <Network/Network.h>
#import <WebKit/WebKit.h>

#import <optional>
#import <string>
#import <string_view>
#import <vector>

#import "base/check.h"
#import "base/functional/bind.h"
#import "base/logging.h"
#import "base/memory/ptr_util.h"
#import "base/strings/string_number_conversions.h"
#import "base/strings/string_util.h"
#import "base/task/thread_pool.h"
#import "ios/web/public/browser_state.h"
#import "ios/web/public/thread/web_thread.h"
#import "ios/web/web_state/ui/wk_web_view_configuration_provider.h"
#import "url/gurl.h"
#import "url/url_util.h"

namespace web {

namespace {

using ProxyRoute = ProxyConfigurationProvider::ProxyRoute;

// A key used to associate a `ProxyConfigurationProvider` with a `BrowserState`.
constexpr char kProxyConfigurationProviderKeyName[] =
    "proxy_configuration_provider";

// Match or excluded domain of a proxy configuration that matches every host,
// as in the routing rules.
constexpr std::string_view kAllHostsDomain = "*";
// Prefix of the match or excluded domains of a proxy configuration that only
// match the subdomains of a domain, as in the routing rules.
constexpr std::string_view kSubdomainsPrefix = "*.";

// Returns whether `domain`, a match or excluded domain of a proxy
// configuration, matches the canonical `host`.
bool DomainMatchesHost(std::string_view domain, std::string_view host) {
  if (domain == kAllHostsDomain) {
    return true;
  }
  if (domain.starts_with(kSubdomainsPrefix)) {
    // `url::DomainIs()` only matches a domain with a leading dot to its
    // subdomains.
    domain.remove_prefix(1);
  }
  // Hosts are case-insensitive, and `url::DomainIs()` expects a lowercase
  // domain, like the canonical `host`.
  return url::DomainIs(host, base::ToLowerASCII(domain));
}

// Returns whether `config` applies to `host`: one of its match domains matches
// `host`, or it has none, and none of its excluded domains does. The match
// domains are checked first, as a configuration has every excluded domain of
// the direct rules before it.
bool ConfigAppliesToHost(nw_proxy_config_t config, std::string_view host)
    API_AVAILABLE(ios(17.0)) {
  __block bool has_match_domains = false;
  __block bool matched = false;
  nw_proxy_config_enumerate_match_domains(config, ^(const char* domain) {
    has_match_domains = true;
    matched = matched || DomainMatchesHost(domain, host);
  });
  if (has_match_domains && !matched) {
    return false;
  }
  __block bool excluded = false;
  nw_proxy_config_enumerate_excluded_domains(config, ^(const char* domain) {
    excluded = excluded || DomainMatchesHost(domain, host);
  });
  return !excluded;
}

// Returns the route that WebKit takes to load `url` with the proxy `configs`
// set on the `WKWebsiteDataStore`.
ProxyRoute GetProxyRouteWithConfigs(NSArray<nw_proxy_config_t>* configs,
                                    const GURL& url) API_AVAILABLE(ios(17.0)) {
  if (configs.count == 0) {
    return ProxyRoute::kNoProxyConfigurations;
  }
  if (!url.is_valid() ||
      !(url.SchemeIsHTTPOrHTTPS() || url.SchemeIsWSOrWSS())) {
    return ProxyRoute::kDirect;
  }
  // The domains of the direct rules are excluded from the configurations after
  // them, so `url` is proxied if any configuration applies, whatever their
  // order.
  const std::string_view host = url.host();
  for (nw_proxy_config_t config in configs) {
    if (ConfigAppliesToHost(config, host)) {
      return ProxyRoute::kProxied;
    }
  }
  return ProxyRoute::kDirect;
}

// Maps `rules` into Apple's native `Network.framework` configuration
// objects on a background thread. Returns `std::nullopt` early if `cancel_flag`
// is set.
std::optional<NSArray<nw_proxy_config_t>*> MapProxyRulesToNative(
    std::vector<ProxyRule> rules,
    scoped_refptr<base::RefCountedData<base::AtomicFlag>> cancel_flag)
    API_AVAILABLE(ios(17.0)) {
  CHECK(!web::WebThread::CurrentlyOn(web::WebThread::UI));

  NSMutableArray<nw_proxy_config_t>* native_configs = [NSMutableArray array];
  std::vector<std::string> accumulated_bypass_domains;

  for (const ProxyRule& rule : rules) {
    if (cancel_flag && cancel_flag->data.IsSet()) {
      return std::nullopt;
    }

    if (!rule.proxy_server.has_value()) {
      // Direct connection rule: collect `match_domains` as bypass domains.
      for (const std::string& domain : rule.match_domains) {
        accumulated_bypass_domains.push_back(domain);
      }
      continue;
    }

    if (!rule.proxy_server->is_http() && !rule.proxy_server->is_https()) {
      // TODO(crbug.com/476405339): Support additional proxy schemes once
      // resolved. Currently, only HTTP and HTTPS proxies (HTTP/1.1 CONNECT)
      // are supported by Apple's `Network.framework` HTTP CONNECT proxy API.
      LOG(WARNING) << "Unsupported proxy scheme: "
                   << static_cast<int>(rule.proxy_server->scheme())
                   << ". Only HTTP and HTTPS proxies are currently supported "
                      "(see crbug.com/476405339).";
      continue;
    }

    std::string port_str =
        base::NumberToString(rule.proxy_server->host_port_pair().port());
    nw_endpoint_t endpoint = nw_endpoint_create_host(
        rule.proxy_server->host_port_pair().host().c_str(), port_str.c_str());
    nw_protocol_options_t tls_options =
        rule.proxy_server->is_https() ? nw_tls_create_options() : nullptr;
    nw_proxy_config_t native_config =
        nw_proxy_config_create_http_connect(endpoint, tls_options);

    for (const std::string& domain : rule.match_domains) {
      nw_proxy_config_add_match_domain(native_config, domain.c_str());
    }

    // Attach accumulated bypass domains as exclusions to enforce precedence
    for (const std::string& excluded_domain : accumulated_bypass_domains) {
      nw_proxy_config_add_excluded_domain(native_config,
                                          excluded_domain.c_str());
    }

    [native_configs addObject:native_config];
  }

  return [native_configs copy];
}

}  // namespace

// static
ProxyConfigurationProvider& ProxyConfigurationProvider::FromBrowserState(
    BrowserState* browser_state) {
  DCHECK(browser_state);
  if (!browser_state->GetUserData(kProxyConfigurationProviderKeyName)) {
    browser_state->SetUserData(
        kProxyConfigurationProviderKeyName,
        base::WrapUnique(new ProxyConfigurationProvider(browser_state)));
  }
  return *(static_cast<ProxyConfigurationProvider*>(
      browser_state->GetUserData(kProxyConfigurationProviderKeyName)));
}

ProxyConfigurationProvider::ProxyConfigurationProvider(
    BrowserState* browser_state)
    : browser_state_(browser_state) {
  DCHECK(browser_state_);
}

ProxyConfigurationProvider::~ProxyConfigurationProvider() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

ProxyConfigurationProvider::RequestId
ProxyConfigurationProvider::UpdateProxyConfiguration(
    std::vector<ProxyRule> rules) API_AVAILABLE(ios(17.0)) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (cancel_flag_) {
    cancel_flag_->data.Set();
  }
  cancel_flag_ = base::MakeRefCounted<base::RefCountedData<base::AtomicFlag>>();
  const RequestId request_id = request_id_generator_.GenerateNextId();

  // Mapping proxy rules to native Apple proxy configurations is performed on a
  // background thread to avoid blocking the main UI sequence when processing
  // large sets of rules.
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE,
      {base::MayBlock(), base::TaskPriority::USER_BLOCKING,
       base::TaskShutdownBehavior::SKIP_ON_SHUTDOWN},
      base::BindOnce(&MapProxyRulesToNative, std::move(rules), cancel_flag_),
      base::BindOnce(
          &ProxyConfigurationProvider::OnNativeProxyConfigurationsMapped,
          weak_ptr_factory_.GetWeakPtr(), cancel_flag_, request_id));
  return request_id;
}

void ProxyConfigurationProvider::OnNativeProxyConfigurationsMapped(
    scoped_refptr<base::RefCountedData<base::AtomicFlag>> cancel_flag,
    RequestId request_id,
    std::optional<NSArray<nw_proxy_config_t>*> native_configs) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (cancel_flag->data.IsSet() || !native_configs.has_value()) {
    return;
  }

  WKWebViewConfigurationProvider& config_provider =
      WKWebViewConfigurationProvider::FromBrowserState(browser_state_);
  WKWebsiteDataStore* data_store = config_provider.GetWebsiteDataStore();
  if (data_store) {
    data_store.proxyConfigurations = *native_configs;
    NotifyProxyConfigurationsApplied(request_id, [*native_configs count]);
  }
}

base::CallbackListSubscription
ProxyConfigurationProvider::RegisterProxyConfigurationsAppliedCallback(
    ProxyConfigurationsAppliedCallbackList::CallbackType callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return proxy_configurations_applied_callbacks_.Add(std::move(callback));
}

ProxyConfigurationProvider::ProxyRoute
ProxyConfigurationProvider::GetProxyRoute(const GURL& url) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Proxy configurations can only be set from iOS 17.
  if (@available(iOS 17.0, *)) {
    return GetProxyRouteWithConfigs(
        WKWebViewConfigurationProvider::FromBrowserState(browser_state_)
            .GetWebsiteDataStore()
            .proxyConfigurations,
        url);
  }
  return ProxyRoute::kNoProxyConfigurations;
}

void ProxyConfigurationProvider::NotifyProxyConfigurationsApplied(
    RequestId request_id,
    size_t config_count) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  proxy_configurations_applied_callbacks_.Notify(request_id, config_count);
}

}  // namespace web
