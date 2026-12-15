// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef ANDROID_WEBVIEW_BROWSER_AW_SCREEN_ORIENTATION_DELEGATE_H_
#define ANDROID_WEBVIEW_BROWSER_AW_SCREEN_ORIENTATION_DELEGATE_H_

#include "content/public/browser/screen_orientation_delegate.h"
#include "services/device/public/mojom/screen_orientation_lock_types.mojom-shared.h"

namespace content {
class WebContents;
}  // namespace content

namespace android_webview {

// Process-wide ScreenOrientationDelegate implementation for Android WebView
// that multiplexes orientation lock and unlock requests to the per-WebContents
// AwContentsClientBridge.
class AwScreenOrientationDelegate : public content::ScreenOrientationDelegate {
 public:
  AwScreenOrientationDelegate();

  AwScreenOrientationDelegate(const AwScreenOrientationDelegate&) = delete;
  AwScreenOrientationDelegate& operator=(const AwScreenOrientationDelegate&) =
      delete;

  ~AwScreenOrientationDelegate() override;

  // content::ScreenOrientationDelegate:
  bool FullScreenRequired(content::WebContents* web_contents) override;
  bool Lock(content::WebContents* web_contents,
            device::mojom::ScreenOrientationLockType lock_orientation) override;
  bool ScreenOrientationProviderSupported(
      content::WebContents* web_contents) override;
  void Unlock(content::WebContents* web_contents) override;
};

}  // namespace android_webview

#endif  // ANDROID_WEBVIEW_BROWSER_AW_SCREEN_ORIENTATION_DELEGATE_H_
