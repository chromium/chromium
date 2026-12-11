// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef ANDROID_WEBVIEW_BROWSER_GFX_AW_PICTURE_H_
#define ANDROID_WEBVIEW_BROWSER_GFX_AW_PICTURE_H_

#include <cstdint>

#include "base/android/scoped_java_ref.h"
#include "third_party/skia/include/core/SkRefCnt.h"

class SkPicture;

namespace android_webview {

// This class can outlive the WebView it was created from. It is self-contained
// and independent of the WebView once constructed.
class AwPicture {
 public:
  AwPicture(sk_sp<SkPicture> picture);

  AwPicture() = delete;
  AwPicture(const AwPicture&) = delete;
  AwPicture& operator=(const AwPicture&) = delete;

  ~AwPicture();

  // Methods called from Java.
  int32_t GetWidth() const;
  int32_t GetHeight() const;
  void Draw(const base::android::JavaRef<jobject>& canvas);

 private:
  sk_sp<SkPicture> picture_;
};

}  // android_webview

#endif  // ANDROID_WEBVIEW_BROWSER_GFX_AW_PICTURE_H_
