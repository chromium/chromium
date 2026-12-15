// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_WEB_MODEL_FEATURES_H_
#define IOS_CHROME_BROWSER_WEB_MODEL_FEATURES_H_

#import "base/feature_list.h"

namespace web {

// Re-enables text zoom on iPad.
BASE_DECLARE_FEATURE(kWebPageTextZoomIPad);

}  // namespace web

// Killswitch for stripping the X-Client-Data variations header on redirects to
// ineligible destinations.
BASE_DECLARE_FEATURE(kStripVariationsHeaderOnRedirect);
bool IsStripVariationsHeaderOnRedirectEnabled();

#endif  // IOS_CHROME_BROWSER_WEB_MODEL_FEATURES_H_
