// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ANDROID_OVERLAY_PANEL_OVERLAY_PANEL_CONTENT_H_
#define CHROME_BROWSER_ANDROID_OVERLAY_PANEL_OVERLAY_PANEL_CONTENT_H_

#include <memory>

#include "chrome/android/chrome_jni_headers/OverlayPanelContent_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

namespace content {
class WebContents;
}  // namespace content

namespace web_contents_delegate_android {
class WebContentsDelegateAndroid;
}  // namespace web_contents_delegate_android

// Manages the native extraction and request logic for Contextual Search,
// and interacts with the Java OverlayPanelContent for UX.
// Most of the work is done by the associated ContextualSearchDelegate.
class OverlayPanelContent {
 public:
  // Constructs a native manager associated with the Java manager.
  OverlayPanelContent();

  OverlayPanelContent(const OverlayPanelContent&) = delete;
  OverlayPanelContent& operator=(const OverlayPanelContent&) = delete;

  virtual ~OverlayPanelContent();

  void OnPhysicalBackingSizeChanged(content::WebContents* web_contents,
                                    int32_t width,
                                    int32_t height);

  // Takes ownership of the WebContents which holds the panel content.
  void SetWebContents(
      JNIEnv* env,
      content::WebContents* web_contents,
      jni_zero::JavaRef<JWebContentsDelegateAndroid> jweb_contents_delegate);

  // Destroys the WebContents.
  void DestroyWebContents();

  // Sets the delegate used to convert navigations to intents.
  void SetInterceptNavigationDelegate(
      JNIEnv* env,
      jni_zero::JavaRef<JInterceptNavigationDelegate> delegate,
      content::WebContents* web_contents);

  // Update the browser controls for the held web contents.
  void UpdateBrowserControlsState(bool are_controls_hidden);

 private:
  // The WebContents that holds the panel content.
  std::unique_ptr<content::WebContents> web_contents_;
  std::unique_ptr<web_contents_delegate_android::WebContentsDelegateAndroid>
      web_contents_delegate_;
};

#endif  // CHROME_BROWSER_ANDROID_OVERLAY_PANEL_OVERLAY_PANEL_CONTENT_H_
