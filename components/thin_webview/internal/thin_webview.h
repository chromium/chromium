// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_THIN_WEBVIEW_INTERNAL_THIN_WEBVIEW_H_
#define COMPONENTS_THIN_WEBVIEW_INTERNAL_THIN_WEBVIEW_H_

#include <jni.h>

#include "base/memory/raw_ptr.h"
#include "components/thin_webview/internal/compositor_view_impl.h"
#include "content/public/android/content_public_browser_jni/WebContents_shared_jni.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/window_android.h"

namespace web_contents_delegate_android {
class WebContentsDelegateAndroid;
}  // namespace web_contents_delegate_android

namespace thin_webview::android {

// Native counterpart of ThinWebViewImpl.java.
class ThinWebView : public content::WebContentsObserver {
 public:
  ThinWebView(CompositorView* compositor_view,
              ui::WindowAndroid* window_android);

  ThinWebView(const ThinWebView&) = delete;
  ThinWebView& operator=(const ThinWebView&) = delete;

  ~ThinWebView() override;

  void SetWebContents(JNIEnv* env,
                      jni_zero::JavaRef<JWebContents> jweb_contents,
                      jni_zero::JavaRef<jobject> jweb_contents_delegate,
                      bool enable_permission_requests,
                      bool support_theming,
                      bool enable_browser_autofill);

  void SetContextMenuPopulatorFactory(
      JNIEnv* env,
      jni_zero::JavaRef<jobject> jpopulator_factory);

  void SizeChanged(JNIEnv* env, int32_t width, int32_t height);

 private:
  friend class ThinWebViewTest;

  // content::WebContentsObserver overrides:
  void PrimaryPageChanged(content::Page& page) override;

  void SetWebContents(
      content::WebContents* web_contents,
      web_contents_delegate_android::WebContentsDelegateAndroid* delegate,
      bool enable_permission_requests,
      bool support_theming,
      bool enable_browser_autofill);
  void ResizeWebContents(const gfx::Size& size);
  void ResetColorProviderSourceIfStillHosted();

  raw_ptr<CompositorView, DanglingUntriaged> compositor_view_;
  raw_ptr<ui::WindowAndroid> window_android_;
  std::unique_ptr<web_contents_delegate_android::WebContentsDelegateAndroid>
      web_contents_delegate_;
  gfx::Size view_size_;
  base::WeakPtr<content::WebContents> web_contents_;
};

}  // namespace thin_webview::android

#endif  // COMPONENTS_THIN_WEBVIEW_INTERNAL_THIN_WEBVIEW_H_
