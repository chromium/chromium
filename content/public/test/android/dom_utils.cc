// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/view_android.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "content/public/test/android/content_test_jni/DOMUtils_jni.h"

using jni_zero::JavaRef;

namespace content {

// Returns the amount of the top controls height if controls are in the state
// of shrinking Blink's view size, otherwise 0.
static int32_t JNI_DOMUtils_GetTopControlsShrinkBlinkHeight(
    JNIEnv* env,
    JavaRef<JWebContents> jweb_contents) {
  WebContents* web_contents = WebContents::FromJavaWebContents(jweb_contents);

  // Android obtains the top control size via WebContentsDelegate.
  WebContentsDelegate* delegate = web_contents->GetDelegate();
  // LINT.IfChange(GetTopControlsShrinkBlinkHeight)
  if (!delegate) {
    return 0;
  }
  return delegate->DoBrowserControlsShrinkRendererSize(web_contents)
             ? delegate->GetTopControlsHeight()
             : delegate->GetTopControlsMinHeight();
  // LINT.ThenChange()
}

}  // namespace content

DEFINE_JNI(DOMUtils)
