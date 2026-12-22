// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ENTERPRISE_NET_CORE_MOCK_ENTERPRISE_PROXY_SERVICE_H_
#define COMPONENTS_ENTERPRISE_NET_CORE_MOCK_ENTERPRISE_PROXY_SERVICE_H_

#include "base/memory/scoped_refptr.h"
#include "components/enterprise/net/core/enterprise_proxy_service.h"
#include "net/proxy_resolution/proxy_config.h"
#include "testing/gmock/include/gmock/gmock.h"

class GURL;

namespace net {
class AuthChallengeInfo;
class HttpResponseHeaders;
}  // namespace net

namespace enterprise_net {

class MockEnterpriseProxyService : public EnterpriseProxyService {
 public:
  MockEnterpriseProxyService();
  ~MockEnterpriseProxyService() override;

  void NotifyObservers();

  MOCK_METHOD(net::ProxyConfig::DynamicRoutingConfig,
              GetDynamicRoutingConfig,
              (),
              (const, override));

  MOCK_METHOD(base::DictValue, GetDebugInfo, (), (const, override));

  MOCK_METHOD(void, ForceRefreshAllConfigs, (), (override));
  MOCK_METHOD(bool, IsRefreshInProgress, (), (const, override));
  MOCK_METHOD(bool, HasDomainsPendingInitialRules, (), (const, override));
  MOCK_METHOD(bool, HasManagedProvisioningDomains, (), (const, override));
  MOCK_METHOD(ProxyAuthChallengeMatch,
              ClassifyProxyAuthChallenge,
              (const net::AuthChallengeInfo& auth_info,
               const GURL& destination_url,
               const scoped_refptr<net::HttpResponseHeaders>& response_headers,
               bool first_auth_attempt),
              (override));
  MOCK_METHOD(void,
              FetchProxyAuthCredentials,
              (ProxyAuthChallengeMatch match,
               ProxyAuthChallengeCallback callback),
              (override));
};

}  // namespace enterprise_net

#endif  // COMPONENTS_ENTERPRISE_NET_CORE_MOCK_ENTERPRISE_PROXY_SERVICE_H_
