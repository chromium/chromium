// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SAFE_BROWSING_MODEL_FEATURES_H_
#define IOS_CHROME_BROWSER_SAFE_BROWSING_MODEL_FEATURES_H_

#include "base/feature_list.h"

BASE_DECLARE_FEATURE(kEnterprisePasswordProtectionIOS);

// Returns true when enterprise password protection is enabled on iOS.
bool IsEnterprisePasswordProtectionIOSEnabled();

#endif  // IOS_CHROME_BROWSER_SAFE_BROWSING_MODEL_FEATURES_H_
