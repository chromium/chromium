// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "android_webview/browser/aw_screen_orientation_delegate.h"

#include "android_webview/browser/aw_contents_client_bridge.h"
#include "content/public/browser/web_contents.h"
#include "services/device/public/mojom/screen_orientation_lock_types.mojom-shared.h"

namespace android_webview {

AwScreenOrientationDelegate::AwScreenOrientationDelegate() {
  content::WebContents::SetScreenOrientationDelegate(this);
}

AwScreenOrientationDelegate::~AwScreenOrientationDelegate() {
  content::WebContents::SetScreenOrientationDelegate(nullptr);
}

bool AwScreenOrientationDelegate::FullScreenRequired(
    content::WebContents* web_contents) {
  return true;
}

bool AwScreenOrientationDelegate::Lock(
    content::WebContents* web_contents,
    device::mojom::ScreenOrientationLockType lock_orientation) {
  AwContentsClientBridge* bridge =
      AwContentsClientBridge::FromWebContents(web_contents);
  if (!bridge) {
    return false;
  }
  return bridge->LockScreenOrientation(lock_orientation);
}

bool AwScreenOrientationDelegate::ScreenOrientationProviderSupported(
    content::WebContents* web_contents) {
  AwContentsClientBridge* bridge =
      AwContentsClientBridge::FromWebContents(web_contents);
  return bridge && bridge->IsScreenOrientationLockSupported();
}

void AwScreenOrientationDelegate::Unlock(content::WebContents* web_contents) {
  if (AwContentsClientBridge* bridge =
          AwContentsClientBridge::FromWebContents(web_contents)) {
    bridge->UnlockScreenOrientation();
  }
}

}  // namespace android_webview
