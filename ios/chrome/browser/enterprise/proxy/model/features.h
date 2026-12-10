// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_ENTERPRISE_PROXY_MODEL_FEATURES_H_
#define IOS_CHROME_BROWSER_ENTERPRISE_PROXY_MODEL_FEATURES_H_

#import "base/feature_list.h"

// Kill switch for recording the results of the page loads with Secure Gateway
// routes, as estimating their route iterates through the domains of the proxy
// configurations on each page load.
BASE_DECLARE_FEATURE(kSecureGatewayPageLoadMetrics);

// Enables holding main-frame HTTP(S) navigations at profile startup until the
// initial enterprise proxy rules have been applied to WebKit, or until the
// startup gate's deadline expires.
BASE_DECLARE_FEATURE(kEnterpriseProxyStartupGate);

// Returns whether `kEnterpriseProxyStartupGate` is enabled.
bool IsEnterpriseProxyStartupGateEnabled();

#endif  // IOS_CHROME_BROWSER_ENTERPRISE_PROXY_MODEL_FEATURES_H_
