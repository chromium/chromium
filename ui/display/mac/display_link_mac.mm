// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/display/mac/display_link_mac.h"

#include "base/feature_list.h"
#include "base/mac/mac_util.h"
#include "base/metrics/histogram_macros.h"
#include "base/numerics/safe_conversions.h"
#include "base/task/bind_post_task.h"
#include "ui/display/display_features.h"
#include "ui/display/mac/ca_display_link_mac.h"
#include "ui/display/mac/cv_display_link_mac.h"
#include "ui/display/mac/external_display_link_mac.h"
#include "ui/display/mac/screen_utils_mac.h"
#include "ui/display/types/display_constants.h"

namespace ui {

bool SkipPostTaskForCallbacks() {
  return base::FeatureList::IsEnabled(
      display::features::kSkipPostTaskForCallbacks);
}

////////////////////////////////////////////////////////////////////////////////
// DisplayLinkMac

// Static
bool DisplayLinkMac::SupportsDisplayLinkMacInBrowser() {
  if (!@available(macos 14.0, *)) {
    return false;
  }

  return base::FeatureList::IsEnabled(
      display::features::kCADisplayLinkInBrowser);
}

// Static
bool DisplayLinkMac::SupportsCADisplayLinkInGPU() {
  if (!@available(macos 14.0, *)) {
    return false;
  }

  if (!base::FeatureList::IsEnabled(display::features::kCADisplayLinkInGpu)) {
    return false;
  }

  // The minimum version required for the Finch experiment default is set to
  // macOS 15.0.
  const int min_version =
      display::features::kCADisplayLinkInGpuMinMacOSMajorVersion.Get();

  return base::mac::MacOSMajorVersion() >= min_version;
}

base::TimeTicks DisplayLinkMac::ComputeDisplayTime(
    base::TimeTicks latch_time,
    base::TimeTicks current_display_time,
    base::TimeTicks next_display_time,
    base::TimeDelta frame_interval) const {
  return latch_time;
}

// static
scoped_refptr<DisplayLinkMac> DisplayLinkMac::GetForDisplay(
    int64_t vsync_display_id) {
  // Convert int64_t to uint32_t. A negative id is an internal constant such as
  // display::kInvalidDisplayId, which is invalid for creating a CADisplayLink.
  // CGDirectDisplayID has a type of uint32_t.
  if (!base::IsValueInRangeForNumericType<CGDirectDisplayID>(
          vsync_display_id)) {
    return nullptr;
  }

  CGDirectDisplayID display_id =
      static_cast<CGDirectDisplayID>(vsync_display_id);

  scoped_refptr<DisplayLinkMac> display_link;
  // CADisplayLink is available only for MacOS 14.0+.
  if (SupportsCADisplayLinkInGPU()) {
    display_link = CADisplayLinkMac::GetForDisplay(display_id);
    if (!display_link) {
      return CVDisplayLinkMac::GetForDisplay(display_id);
    }
    return display_link;
  }

  if (SupportsDisplayLinkMacInBrowser()) {
    display_link = ExternalDisplayLinkMac::GetForDisplay(display_id);
    if (display_link) {
      return display_link;
    }
    // Fallback to CVDisplayLinkMac if failed.
  }

  // macOS (10.4, 15.0): CVDisplayLink is introduced in 10.4 and deprecated
  // in 15.0.
  return CVDisplayLinkMac::GetForDisplay(display_id);
}

void DisplayLinkMac::RecordDisplayLinkCreation(bool success) {
  UMA_HISTOGRAM_BOOLEAN("Viz.ExternalBeginFrameSourceMac.DisplayLink.Create2",
                        success);
}

// static
base::TimeDelta DisplayLinkMac::GetScreenDefaultRefreshInterval(
    int64_t vsync_display_id) {
  if (!base::IsValueInRangeForNumericType<CGDirectDisplayID>(
          vsync_display_id)) {
    return base::Hertz(60);
  }

  CGDirectDisplayID display_id =
      static_cast<CGDirectDisplayID>(vsync_display_id);
  return display::GetCGRefreshInterval(display_id);
}

std::unique_ptr<PresentationCallbackMac>
DisplayLinkMac::RegisterPresentationCallback(
    PresentationCallbackMac::Callback callback) {
  NOTREACHED();
}

////////////////////////////////////////////////////////////////////////////////
// VSyncCallbackMac

VSyncCallbackMac::VSyncCallbackMac(UnregisterCallback unregister_callback,
                                   Callback callback,
                                   bool post_callback_to_ctor_thread)
    : unregister_callback_(std::move(unregister_callback)) {
  if (post_callback_to_ctor_thread) {
    auto lambda = [](base::WeakPtr<VSyncCallbackMac> weak_this,
                     Callback callback, VSyncParamsMac params) {
      if (weak_this) {
        callback.Run(params);
      }
    };
    auto callback_for_current_thread =
        base::BindRepeating(lambda, weak_factory_.GetWeakPtr(), callback);
    callback_for_displaylink_thread_ =
        base::BindPostTaskToCurrentDefault(callback_for_current_thread);
  } else {
    callback_for_displaylink_thread_ = std::move(callback);
  }
}

VSyncCallbackMac::~VSyncCallbackMac() {
  std::move(unregister_callback_).Run(this);
}

base::WeakPtr<VSyncCallbackMac> VSyncCallbackMac::GetWeakPtr() {
  return weak_factory_.GetWeakPtr();
}

////////////////////////////////////////////////////////////////////////////////
// PresentationCallbackMac

PresentationCallbackMac::PresentationCallbackMac(
    UnregisterCallback unregister_callback,
    Callback callback,
    bool post_callback_to_ctor_thread)
    : unregister_callback_(std::move(unregister_callback)) {
  if (post_callback_to_ctor_thread) {
    auto lambda = [](base::WeakPtr<PresentationCallbackMac> weak_this,
                     Callback callback, int64_t drawable_id,
                     base::TimeTicks time) {
      if (weak_this) {
        callback.Run(drawable_id, time);
      }
    };
    auto callback_for_current_thread =
        base::BindRepeating(lambda, weak_factory_.GetWeakPtr(), callback);
    callback_for_displaylink_thread_ =
        base::BindPostTaskToCurrentDefault(callback_for_current_thread);
  } else {
    callback_for_displaylink_thread_ = std::move(callback);
  }
}

PresentationCallbackMac::~PresentationCallbackMac() {
  std::move(unregister_callback_).Run(this);
}

base::WeakPtr<PresentationCallbackMac> PresentationCallbackMac::GetWeakPtr() {
  return weak_factory_.GetWeakPtr();
}

}  // namespace ui
