// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/public/provider/web/sustained_page_api.h"

namespace web::provider {

bool IsSustainedPageSupported() {
  return false;
}

bool PrepareWebViewConfigurationForSustainedPage(
    WKWebViewConfiguration* configuration) {
  return false;
}

void UpdateSustainedPage(WKWebView* web_view) {}

bool TakeSustainedPageSnapshot(WKWebView* web_view,
                               WKSnapshotConfiguration* configuration,
                               void (^completion)(UIImage* snapshot,
                                                  NSError* error)) {
  return false;
}

}  // namespace web::provider
