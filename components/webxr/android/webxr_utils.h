// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_WEBXR_ANDROID_WEBXR_UTILS_H_
#define COMPONENTS_WEBXR_ANDROID_WEBXR_UTILS_H_

#include "content/public/android/content_public_browser_jni/WebContents_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

namespace content {
struct GlobalRenderFrameHostId;
class WebContents;
}  // namespace content

// Functions in this file are currently GVR/ArCore specific functions. If other
// platforms need the same function here, please move it to
// components/webxr/*util.cc|h
namespace webxr {

content::WebContents* GetWebContents(
    const content::GlobalRenderFrameHostId& frame_id);

jni_zero::ScopedJavaLocalRef<JWebContents> GetJavaWebContents(
    const content::GlobalRenderFrameHostId& frame_id);

}  // namespace webxr

#endif  // COMPONENTS_WEBXR_ANDROID_WEBXR_UTILS_H_
