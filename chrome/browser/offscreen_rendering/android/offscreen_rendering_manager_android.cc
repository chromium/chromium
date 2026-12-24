// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/offscreen_rendering/android/offscreen_rendering_manager_android.h"

#include <stdint.h>

#include "base/check.h"
#include "base/memory/scoped_refptr.h"
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/offscreen_rendering/android/jni_headers/OffscreenRenderingManager_jni.h"
#include "content/public/browser/android/compositor.h"
#include "content/public/browser/web_contents.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/view_android.h"
#include "ui/android/window_android.h"

namespace offscreen_rendering {

void StartOffscreenRenderingForWebContents(content::WebContents* web_contents) {
  if (web_contents && jni_zero::GetVM() != nullptr &&
      web_contents->GetJavaWebContents()) {
    OffscreenRenderingManagerJni::startOffscreenRenderingForWebContents(
        jni_zero::AttachCurrentThread(), web_contents->GetJavaWebContents());
  }
}

void StopOffscreenRenderingForWebContents(content::WebContents* web_contents) {
  if (web_contents && jni_zero::GetVM() != nullptr &&
      web_contents->GetJavaWebContents()) {
    OffscreenRenderingManagerJni::stopOffscreenRenderingForWebContents(
        jni_zero::AttachCurrentThread(), web_contents->GetJavaWebContents());
  }
}

OffscreenRenderingManagerAndroid::OffscreenRenderingManagerAndroid(
    ui::WindowAndroid* window,
    int width,
    int height) {
  CHECK(window);
  offscreen_compositor_.reset(
      content::Compositor::CreateOffscreen(this, window));

  // Initialize with the provided size. If multiple tabs with different sizes
  // are used, they will each resize themselves, but the compositor's window
  // bounds only need to be large enough to encompass them if we were doing
  // readback from the root layer (which we aren't).
  offscreen_compositor_->SetWindowBounds(gfx::Size(width, height));

  root_layer_ = cc::slim::Layer::Create();
  offscreen_compositor_->SetRootLayer(root_layer_);
}

OffscreenRenderingManagerAndroid::~OffscreenRenderingManagerAndroid() {
  offscreen_compositor_->SetRootLayer(nullptr);
  offscreen_compositor_.reset();
  root_layer_ = nullptr;
}

void OffscreenRenderingManagerAndroid::StartOffscreenRendering(
    content::WebContents* web_contents,
    int width,
    int height) {
  CHECK(web_contents);

  ui::ViewAndroid* view = web_contents->GetNativeView();
  CHECK(view && view->GetLayer());

  gfx::Size size(width, height);
  web_contents->Resize(gfx::Rect(size));
  view->OnPhysicalBackingSizeChanged(size);

  if (view->GetLayer()->parent() != root_layer_) {
    root_layer_->AddChild(view->GetLayer());
  }
  offscreen_compositor_->SetNeedsComposite();
  frame_rate_throttler_.SetThrottled(web_contents, /*should_throttle=*/true);
}

void OffscreenRenderingManagerAndroid::StopOffscreenRendering(
    content::WebContents* web_contents) {
  CHECK(web_contents);
  frame_rate_throttler_.SetThrottled(web_contents, /*should_throttle=*/false);

  ui::ViewAndroid* view = web_contents->GetNativeView();
  if (view && view->GetLayer() && view->GetLayer()->parent() == root_layer_) {
    view->GetLayer()->RemoveFromParent();
  }
}

}  // namespace offscreen_rendering

// JNI Bridge Functions
static jni_zero::JniUniquePtr<
    offscreen_rendering::OffscreenRenderingManagerAndroid>
JNI_OffscreenRenderingManager_Init(ui::WindowAndroid* window,
                                   int32_t width,
                                   int32_t height) {
  return jni_zero::MakeUnique<
      offscreen_rendering::OffscreenRenderingManagerAndroid>(window, width,
                                                             height);
}

static TabAndroid* JNI_OffscreenRenderingManager_GetTabForWebContents(
    JNIEnv* env,
    content::WebContents* web_contents) {
  if (!web_contents) {
    return nullptr;
  }
  return TabAndroid::FromWebContents(web_contents);
}

DEFINE_JNI(OffscreenRenderingManager)
