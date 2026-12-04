// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_PUBLIC_PROVIDER_WEB_SUSTAINED_PAGE_API_H_
#define IOS_PUBLIC_PROVIDER_WEB_SUSTAINED_PAGE_API_H_

@class NSError;
@class UIImage;
@class WKSnapshotConfiguration;
@class WKWebView;
@class WKWebViewConfiguration;

namespace web::provider {

// Returns whether sustained page mode is supported by the provider. The value
// can change while the app runs, so callers must not cache it.
bool IsSustainedPageSupported();

// Prepares `configuration` for sustained page mode if supported by the
// provider. Returns whether `configuration` was prepared.
bool PrepareWebViewConfigurationForSustainedPage(
    WKWebViewConfiguration* configuration);

// Updates sustained page mode for `web_view`, created from a prepared
// configuration. Must be called after `web_view` is created and after each
// main frame navigation it commits.
void UpdateSustainedPage(WKWebView* web_view);

// Takes a snapshot of `web_view` if supported by the provider. Returns whether
// the provider takes the snapshot: if true, `completion` is called once with
// the result; if false, `completion` is never called.
bool TakeSustainedPageSnapshot(WKWebView* web_view,
                               WKSnapshotConfiguration* configuration,
                               void (^completion)(UIImage* snapshot,
                                                  NSError* error));

}  // namespace web::provider

#endif  // IOS_PUBLIC_PROVIDER_WEB_SUSTAINED_PAGE_API_H_
