// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/enterprise/net/core/mock_enterprise_proxy_service.h"

namespace enterprise_net {

MockEnterpriseProxyService::MockEnterpriseProxyService() = default;

MockEnterpriseProxyService::~MockEnterpriseProxyService() = default;

void MockEnterpriseProxyService::NotifyObservers() {
  NotifyDynamicRoutingStatusChanged();
}

}  // namespace enterprise_net
