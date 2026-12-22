// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_THIN_WEBVIEW_THIN_WEBVIEW_INITIALIZER_H_
#define COMPONENTS_THIN_WEBVIEW_THIN_WEBVIEW_INITIALIZER_H_

#include "components/embedder_support/android/context_menu_jni/ContextMenuPopulatorFactory_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

namespace content {
class WebContents;
}  // namespace content

namespace ui {
class WindowAndroid;
}  // namespace ui

namespace thin_webview::android {

// A helper class to help in attaching tab helpers and context menu populator.
class ThinWebViewInitializer {
 public:
  static void SetInstance(ThinWebViewInitializer* instance);
  static ThinWebViewInitializer* GetInstance();

  ThinWebViewInitializer() = default;

  ThinWebViewInitializer(const ThinWebViewInitializer&) = delete;
  ThinWebViewInitializer& operator=(const ThinWebViewInitializer&) = delete;

  ~ThinWebViewInitializer() = default;

  // Sets up theming support for the WebContents.
  virtual void SetUpTheming(content::WebContents* web_contents) = 0;

  // Updates the ColorProviderSource of `web_contents` for `host_window` (or
  // detaches from the host window when `host_window` is nullptr).
  virtual void UpdateColorProviderSource(content::WebContents* web_contents,
                                         ui::WindowAndroid* host_window) = 0;

  // Adopts the specified WebContents as a light version of a browser tab,
  // attaching all the associated tab helpers that are needed for the
  // WebContents to serve in that role.
  virtual void AttachTabHelpers(content::WebContents* web_contents,
                                bool enable_permission_requests,
                                bool enable_browser_autofill = true) = 0;

  // Set the context menu populator factory for the web contents. This allows
  // the ThinWebView to show a context menu on long press.
  virtual void SetContextMenuPopulatorFactory(
      content::WebContents* web_contents,
      jni_zero::JavaRef<JContextMenuPopulatorFactory> jpopulator_factory) = 0;
};

}  // namespace thin_webview::android

#endif  // COMPONENTS_THIN_WEBVIEW_THIN_WEBVIEW_INITIALIZER_H_
