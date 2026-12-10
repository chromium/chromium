// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/enterprise/proxy/model/features.h"

BASE_FEATURE(kSecureGatewayPageLoadMetrics, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kEnterpriseProxyStartupGate, base::FEATURE_DISABLED_BY_DEFAULT);

bool IsEnterpriseProxyStartupGateEnabled() {
  return base::FeatureList::IsEnabled(kEnterpriseProxyStartupGate);
}
