// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROMECAST_BROWSER_ANDROID_CAST_CONTENT_WINDOW_ANDROID_H_
#define CHROMECAST_BROWSER_ANDROID_CAST_CONTENT_WINDOW_ANDROID_H_

#include "chromecast/browser/android/jni_headers/CastContentWindowAndroid_shared_jni.h"
#include "chromecast/browser/cast_content_window.h"
#include "content/public/browser/web_contents.h"
#include "third_party/jni_zero/jni_zero.h"

namespace chromecast {

// Android implementation of CastContentWindow, which displays WebContents in
// CastWebContentsActivity.
class CastContentWindowAndroid : public CastContentWindow {
 public:
  explicit CastContentWindowAndroid(mojom::CastWebViewParamsPtr params);

  CastContentWindowAndroid(const CastContentWindowAndroid&) = delete;
  CastContentWindowAndroid& operator=(const CastContentWindowAndroid&) = delete;

  ~CastContentWindowAndroid() override;

  // CastContentWindow implementation:
  void CreateWindow(mojom::ZOrder z_order,
                    VisibilityPriority visibility_priority) override;
  void GrantScreenAccess() override;
  void RevokeScreenAccess() override;
  void EnableTouchInput(bool enabled) override;
  void RequestVisibility(VisibilityPriority visibility_priority) override;
  bool HandlesBackPress() const override;

  // Called through JNI.
  void OnActivityStopped();
  void OnVisibilityChange(int visibility_type);

 private:
  bool web_contents_attached_;
  jni_zero::ScopedJavaGlobalRef<JCastContentWindowAndroid> java_window_;
};

}  // namespace chromecast

#endif  // CHROMECAST_BROWSER_ANDROID_CAST_CONTENT_WINDOW_ANDROID_H_
