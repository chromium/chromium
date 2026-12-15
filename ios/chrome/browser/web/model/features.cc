// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/web/model/features.h"

namespace web {

BASE_FEATURE(kWebPageTextZoomIPad, base::FEATURE_DISABLED_BY_DEFAULT);

}  // namespace web

BASE_FEATURE(kStripVariationsHeaderOnRedirect,
             base::FEATURE_ENABLED_BY_DEFAULT);

bool IsStripVariationsHeaderOnRedirectEnabled() {
  return base::FeatureList::IsEnabled(kStripVariationsHeaderOnRedirect);
}
