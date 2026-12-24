// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/service/glic_offscreen_rendering_controller.h"

#include "base/feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/glic/public/features.h"
#include "content/public/browser/web_contents.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/application_status_listener.h"
#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/offscreen_rendering/android/offscreen_rendering_manager_android.h"
#include "content/public/browser/visibility.h"
#include "ui/gfx/geometry/size.h"
#endif

namespace glic {

GlicOffscreenRenderingController::GlicOffscreenRenderingController(
    Delegate& delegate)
    : delegate_(delegate) {
#if BUILDFLAG(IS_ANDROID)
  if (base::FeatureList::IsEnabled(features::kGlicAndroidOffscreenRendering)) {
    is_app_in_background_ =
        !base::android::ApplicationStatusListener::HasVisibleActivities();
    app_status_listener_ =
        base::android::ApplicationStatusListener::New(base::BindRepeating(
            &GlicOffscreenRenderingController::OnApplicationStateChanged,
            base::Unretained(this)));
  }
#endif
}

GlicOffscreenRenderingController::~GlicOffscreenRenderingController() = default;

bool GlicOffscreenRenderingController::IsActive() const {
#if BUILDFLAG(IS_ANDROID)
  return offscreen_hold_.IsActive();
#else
  return false;
#endif
}

void GlicOffscreenRenderingController::SetHiddenInitializing(
    bool initializing) {
  if (is_hidden_initializing_ == initializing) {
    return;
  }
  is_hidden_initializing_ = initializing;
  UpdateState();
}

void GlicOffscreenRenderingController::UpdateState() {
#if BUILDFLAG(IS_ANDROID)
  if (!base::FeatureList::IsEnabled(features::kGlicAndroidOffscreenRendering)) {
    return;
  }

  if (!ShouldRenderOffscreen()) {
    Stop();
    return;
  }

  content::WebContents* contents = delegate_->GetOffscreenRenderingContents();
  if (contents && offscreen_hold_.IsActive() &&
      contents == offscreen_hold_.web_contents()) {
    // `Host::UpdateVisibility()` can hide an already-attached offscreen
    // `WebContents` (e.g., when hidden init clears its visibility override
    // while actuation continues in the background). Re-apply `VISIBLE` so
    // offscreen rendering keeps producing frames.
    if (contents->GetVisibility() != content::Visibility::VISIBLE) {
      contents->UpdateWebContentsVisibility(content::Visibility::VISIBLE);
    }
    return;
  }

  Stop();
  contents = delegate_->GetOffscreenRenderingContents();
  if (!ShouldRenderOffscreen() || !contents) {
    return;
  }
  offscreen_hold_ = offscreen_rendering::AcquireOffscreenRenderingHold(
      contents, gfx::Size(),
      offscreen_rendering::OffscreenRenderingCaller::kGlic);
#endif  // BUILDFLAG(IS_ANDROID)
}

void GlicOffscreenRenderingController::Stop() {
#if BUILDFLAG(IS_ANDROID)
  content::WebContents* existing = offscreen_hold_.web_contents();
  base::WeakPtr<content::WebContents> contents =
      existing ? existing->GetWeakPtr() : nullptr;
  offscreen_hold_.Release();
  if (contents) {
    contents->UpdateWebContentsVisibility(delegate_->GetExpectedVisibility());
  }
#endif  // BUILDFLAG(IS_ANDROID)
}

#if BUILDFLAG(IS_ANDROID)
bool GlicOffscreenRenderingController::ShouldRenderOffscreen() const {
  return is_app_in_background_ && !delegate_->HasActiveEmbedder() &&
         (is_hidden_initializing_ || delegate_->IsActuating() ||
          delegate_->IsAwaitingResponse() ||
          delegate_->HasActiveExperimentalTriggeringSession());
}

void GlicOffscreenRenderingController::OnApplicationStateChanged(
    base::android::ApplicationState state) {
  const bool in_background =
      state != base::android::APPLICATION_STATE_HAS_RUNNING_ACTIVITIES &&
      state != base::android::APPLICATION_STATE_HAS_PAUSED_ACTIVITIES;
  if (is_app_in_background_ == in_background) {
    return;
  }
  is_app_in_background_ = in_background;
  UpdateState();
}
#endif

}  // namespace glic
