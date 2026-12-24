// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/offscreen_rendering/android/offscreen_rendering_manager_android.h"

#include <stdint.h>

#include <memory>
#include <utility>

#include "base/check.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/supports_user_data.h"
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/offscreen_rendering/android/jni_headers/OffscreenRenderingManager_jni.h"
#include "content/public/browser/android/compositor.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/web_contents.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/view_android.h"
#include "ui/android/window_android.h"
#include "ui/gfx/geometry/size.h"

namespace offscreen_rendering {

namespace {

const void* const kLegacyOffscreenHoldUserDataKey =
    &kLegacyOffscreenHoldUserDataKey;

class LegacyOffscreenHoldData : public base::SupportsUserData::Data {
 public:
  explicit LegacyOffscreenHoldData(ScopedOffscreenRenderingHold hold)
      : hold_(std::move(hold)) {}
  ~LegacyOffscreenHoldData() override = default;

  bool IsActive() const { return hold_.IsActive(); }

 private:
  ScopedOffscreenRenderingHold hold_;
};

}  // namespace

ScopedOffscreenRenderingHold::ScopedOffscreenRenderingHold() = default;

ScopedOffscreenRenderingHold::ScopedOffscreenRenderingHold(
    jni_zero::ScopedJavaGlobalRef<jobject> java_hold,
    base::WeakPtr<content::WebContents> web_contents)
    : java_hold_(std::move(java_hold)),
      web_contents_(std::move(web_contents)) {}

ScopedOffscreenRenderingHold::ScopedOffscreenRenderingHold(
    ScopedOffscreenRenderingHold&& other) noexcept
    : java_hold_(std::move(other.java_hold_)),
      web_contents_(std::move(other.web_contents_)) {
  other.web_contents_.reset();
}

ScopedOffscreenRenderingHold& ScopedOffscreenRenderingHold::operator=(
    ScopedOffscreenRenderingHold&& other) {
  if (this != &other) {
    ScopedOffscreenRenderingHold old(std::move(*this));
    java_hold_ = std::move(other.java_hold_);
    web_contents_ = std::move(other.web_contents_);
    other.web_contents_.reset();
  }
  return *this;
}

ScopedOffscreenRenderingHold::~ScopedOffscreenRenderingHold() {
  Release();
}

void ScopedOffscreenRenderingHold::Release() {
  if (!java_hold_ && !web_contents_) {
    return;
  }
  CHECK_CURRENTLY_ON(content::BrowserThread::UI);
  jni_zero::ScopedJavaGlobalRef<jobject> hold = std::move(java_hold_);
  web_contents_.reset();
  if (hold) {
    if (jni_zero::GetVM() != nullptr) {
      Java_OffscreenRenderingManager_releaseHoldFromNative(
          jni_zero::AttachCurrentThread(), hold);
    } else {
      hold.Release();
    }
  }
}

bool ScopedOffscreenRenderingHold::IsActive() const {
  if (!java_hold_ || jni_zero::GetVM() == nullptr) {
    return false;
  }
  CHECK_CURRENTLY_ON(content::BrowserThread::UI);
  return Java_OffscreenRenderingManager_isHoldActiveFromNative(
      jni_zero::AttachCurrentThread(), java_hold_);
}

ScopedOffscreenRenderingHold::operator bool() const {
  return IsActive();
}

ScopedOffscreenRenderingHold AcquireOffscreenRenderingHold(
    content::WebContents* web_contents,
    const gfx::Size& size) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI);
  if (!web_contents || web_contents->IsBeingDestroyed() ||
      jni_zero::GetVM() == nullptr) {
    return ScopedOffscreenRenderingHold();
  }
  jni_zero::ScopedJavaLocalRef<jobject> java_web_contents =
      web_contents->GetJavaWebContents();
  if (!java_web_contents) {
    return ScopedOffscreenRenderingHold();
  }
  base::WeakPtr<content::WebContents> weak_web_contents =
      web_contents->GetWeakPtr();

  JNIEnv* env = jni_zero::AttachCurrentThread();
  jni_zero::ScopedJavaLocalRef<jobject> local_hold =
      Java_OffscreenRenderingManager_acquireHoldFromNative(
          env, java_web_contents, size.width(), size.height());
  if (!local_hold) {
    return ScopedOffscreenRenderingHold();
  }

  return ScopedOffscreenRenderingHold(
      jni_zero::ScopedJavaGlobalRef<jobject>(env, local_hold),
      std::move(weak_web_contents));
}

void StartOffscreenRenderingForWebContents(content::WebContents* web_contents) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI);
  if (!web_contents) {
    return;
  }
  auto* existing = static_cast<LegacyOffscreenHoldData*>(
      web_contents->GetUserData(kLegacyOffscreenHoldUserDataKey));
  if (existing && existing->IsActive()) {
    return;
  }
  base::WeakPtr<content::WebContents> weak_web_contents =
      web_contents->GetWeakPtr();
  ScopedOffscreenRenderingHold hold =
      AcquireOffscreenRenderingHold(web_contents, gfx::Size());
  if (!weak_web_contents) {
    return;
  }
  if (hold) {
    weak_web_contents->SetUserData(
        kLegacyOffscreenHoldUserDataKey,
        std::make_unique<LegacyOffscreenHoldData>(std::move(hold)));
  } else {
    weak_web_contents->RemoveUserData(kLegacyOffscreenHoldUserDataKey);
  }
}

void StopOffscreenRenderingForWebContents(content::WebContents* web_contents) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI);
  if (!web_contents) {
    return;
  }
  web_contents->RemoveUserData(kLegacyOffscreenHoldUserDataKey);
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
