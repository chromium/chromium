// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/embedder_support/android/view/content_view_render_view.h"
#include <android/bitmap.h>

#include <memory>

#include "base/android/jni_string.h"
#include "base/functional/bind.h"
#include "base/lazy_instance.h"
#include "cc/slim/layer.h"
#include "content/public/browser/android/compositor.h"
#include "content/public/browser/web_contents.h"
#include "ui/android/view_android.h"
#include "ui/android/window_android.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/gfx/android/java_bitmap.h"
#include "ui/gfx/geometry/size.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/embedder_support/android/view_jni/ContentViewRenderView_jni.h"

using jni_zero::JavaRef;

namespace embedder_support {

ContentViewRenderView::ContentViewRenderView(
    JavaRef<JContentViewRenderView> obj,
    gfx::NativeWindow root_window)
    : java_obj_(obj), root_window_(root_window), current_surface_format_(0) {}

ContentViewRenderView::~ContentViewRenderView() = default;

// static
static jni_zero::JniUniquePtr<ContentViewRenderView>
JNI_ContentViewRenderView_Init(JavaRef<JContentViewRenderView> obj,
                               JavaRef<JWindowAndroid> jroot_window_android) {
  gfx::NativeWindow root_window =
      ui::WindowAndroid::FromJavaWindowAndroid(jroot_window_android);
  return jni_zero::MakeUnique<ContentViewRenderView>(obj, root_window);
}

void ContentViewRenderView::SetCurrentWebContents(
    JavaRef<JWebContents> jweb_contents) {
  InitCompositor();
  content::WebContents* web_contents =
      content::WebContents::FromJavaWebContents(jweb_contents);
  compositor_->SetRootLayer(web_contents
                                ? web_contents->GetNativeView()->GetLayer()
                                : scoped_refptr<cc::slim::Layer>());
}

void ContentViewRenderView::OnPhysicalBackingSizeChanged(
    JavaRef<JWebContents> jweb_contents,
    int32_t width,
    int32_t height) {
  content::WebContents* web_contents =
      content::WebContents::FromJavaWebContents(jweb_contents);
  gfx::Size size(width, height);
  web_contents->GetNativeView()->OnPhysicalBackingSizeChanged(size);
}

void ContentViewRenderView::SurfaceCreated() {
  current_surface_format_ = 0;
  InitCompositor();
}

void ContentViewRenderView::SurfaceDestroyed() {
  // When we switch from Chrome to other app we can't detach child surface
  // controls because it leads to a visible hole: b/157439199. To avoid this we
  // don't detach surfaces if the surface is going to be destroyed, they will be
  // detached and freed by OS.
  compositor_->PreserveChildSurfaceControls();

  compositor_->SetSurface(nullptr, false, nullptr);
  current_surface_format_ = 0;
}

std::optional<int> ContentViewRenderView::SurfaceChanged(
    int32_t format,
    int32_t width,
    int32_t height,
    JavaRef<JSurface> surface,
    JavaRef<JInputTransferToken> browser_input_token) {
  std::optional<int> surface_handle = std::nullopt;
  if (current_surface_format_ != format) {
    current_surface_format_ = format;
    surface_handle = compositor_->SetSurface(
        surface, true /* can_be_used_with_surface_control */,
        browser_input_token);
  }
  compositor_->SetWindowBounds(gfx::Size(width, height));
  return surface_handle;
}

void ContentViewRenderView::SetOverlayVideoMode(bool enabled) {
  compositor_->SetRequiresAlphaChannel(enabled);
  compositor_->SetBackgroundColor(enabled ? SK_ColorTRANSPARENT
                                          : SK_ColorWHITE);
  compositor_->SetNeedsComposite();
}

void ContentViewRenderView::UpdateLayerTreeHost() {
  // TODO(wkorman): Rename Layout to UpdateLayerTreeHost in all Android
  // Compositor related classes.
}

void ContentViewRenderView::DidSwapFrame(int pending_frames) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_obj_->didSwapFrame(env);
}

void ContentViewRenderView::InitCompositor() {
  if (!compositor_)
    compositor_.reset(content::Compositor::Create(this, root_window_));
}

}  // namespace embedder_support

DEFINE_JNI(ContentViewRenderView)
