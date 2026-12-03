// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/safe_browsing/model/features.h"

// Enables PhishGuard protection for non-GAIA enterprise passwords on iOS,
// including password protection pings, modal warnings, and change password URL
// observation.
BASE_FEATURE(kEnterprisePasswordProtectionIOS,
             base::FEATURE_ENABLED_BY_DEFAULT);

bool IsEnterprisePasswordProtectionIOSEnabled() {
  return base::FeatureList::IsEnabled(kEnterprisePasswordProtectionIOS);
}
