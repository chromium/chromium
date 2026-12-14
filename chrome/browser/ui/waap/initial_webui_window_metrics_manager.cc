// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/waap/initial_webui_window_metrics_manager.h"

#include "base/check.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_init_state.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/waap/initial_webui_metrics_dispatcher.h"
#include "chrome/browser/ui/waap/waap_ui_metrics_service.h"
#include "third_party/blink/public/common/features.h"
#include "ui/base/base_window.h"
#include "ui/base/mojom/window_show_state.mojom.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

DEFINE_USER_DATA(InitialWebUIWindowMetricsManager);

InitialWebUIWindowMetricsManager::InitialWebUIWindowMetricsManager(
    BrowserWindowInterface* browser)
    : waap_service_(WaapUIMetricsService::Get(browser->GetProfile())),
      browser_(browser),
      metrics_dispatcher_(waap_service_, this),
      scoped_data_holder_(browser->GetUnownedUserDataHost(), *this),
      was_created_with_existing_windows_(
          ProfileBrowserCollection::GetForProfile(browser->GetProfile())
              ->GetSize() > 0) {
  // A window created minimized (e.g. by session restore) only paints once the
  // user restores it, so skip its latency metrics from construction. This
  // covers pre-show flushes and early closes, as well as platforms where the
  // native window does not report `IsMinimized()` before it is shown.
  if (const BrowserInitState* init_state = BrowserInitState::From(browser_);
      init_state && init_state->initial_show_state() ==
                        ui::mojom::WindowShowState::kMinimized) {
    should_skip_latency_metrics_ = true;
  }
}

InitialWebUIMetricsDispatcher&
InitialWebUIWindowMetricsManager::GetMetricsDispatcher() {
  return metrics_dispatcher_;
}

InitialWebUIWindowMetricsManager::~InitialWebUIWindowMetricsManager() {
  CHECK(waap_service_);
  // A skipped window (e.g. one created minimized) may stay unpainted until the
  // user brings it forward, so avoid emitting termination or close latency
  // metrics for it.
  if (should_skip_latency_metrics_) {
    return;
  }

  RecordUnpaintedTermination(UnpaintedTerminationReason::kWindowClosed);

  if (!WaapUIMetricsService::IsStartupBrowserWindowFirstPaintRecorded() &&
      !skip_startup_metrics_for_testing_ &&
      window_show_first_requested_time_.has_value()) {
    waap_service_->OnStartupBrowserWindowClosedBeforeFirstPaint(
        *window_show_first_requested_time_, base::TimeTicks::Now());
  } else if (!is_new_window_first_paint_recorded_ &&
             window_creation_info_.has_value()) {
    waap_service_->OnNewWindowBrowserWindowClosedBeforeFirstPaint(
        window_creation_info_->source, was_created_with_existing_windows_,
        window_creation_info_->creation_time, base::TimeTicks::Now());
  }
}

void InitialWebUIWindowMetricsManager::RecordUnpaintedTermination(
    UnpaintedTerminationReason reason) {
  if (unpainted_termination_recorded_ || should_skip_latency_metrics_ ||
      reload_button_first_paint_time_.has_value()) {
    return;
  }
  unpainted_termination_recorded_ = true;

  if (browser_window_first_paint_time_.has_value()) {
    RecordPaintedAtBrowserFirstPaint(/*painted=*/false);
    RecordPaintedWithin10Seconds(/*painted=*/false);
    if (reason == UnpaintedTerminationReason::kWindowClosed) {
      waap_service_->OnReloadButtonBrowserWindowClosedBeforePaint(
          base::TimeTicks::Now() - *browser_window_first_paint_time_);
    }
  }

  using waap::InitialWebUISurfaceSyncResult;
  const bool closed = (reason == UnpaintedTerminationReason::kWindowClosed);
  RecordSurfaceSyncResult(
      browser_window_first_paint_time_.has_value()
          ? (closed ? InitialWebUISurfaceSyncResult::
                          kClosedAfterBrowserPresentation
                    : InitialWebUISurfaceSyncResult::
                          kRenderProcessGoneAfterBrowserPresentation)
          : (closed ? InitialWebUISurfaceSyncResult::
                          kClosedBeforeBrowserPresentation
                    : InitialWebUISurfaceSyncResult::
                          kRenderProcessGoneBeforeBrowserPresentation));
}

void InitialWebUIWindowMetricsManager::RecordPaintedAtBrowserFirstPaint(
    bool painted) {
  if (!painted_at_browser_first_paint_recorded_) {
    painted_at_browser_first_paint_recorded_ = true;
    waap_service_->OnReloadButtonPaintedAtBrowserFirstPaint(painted);
  }
}

void InitialWebUIWindowMetricsManager::RecordPaintedWithin10Seconds(
    bool painted) {
  if (!painted_within_10s_recorded_) {
    painted_within_10s_recorded_ = true;
    unpainted_10s_timer_.Stop();
    waap_service_->OnReloadButtonPaintedWithin10SecondsAfterBrowserPaint(
        painted);
  }
}

void InitialWebUIWindowMetricsManager::RecordSurfaceSyncResult(
    waap::InitialWebUISurfaceSyncResult result) {
  if (!surface_sync_result_recorded_ &&
      base::FeatureList::IsEnabled(blink::features::kInitialWebUISurfaceSync)) {
    surface_sync_result_recorded_ = true;
    waap_service_->OnInitialWebUISurfaceSyncResult(result);
  }
}

void InitialWebUIWindowMetricsManager::
    RecordSurfaceSyncTimeToPaintAfterBrowserPresentation(
        base::TimeDelta delta) {
  if (!surface_sync_result_recorded_ &&
      base::FeatureList::IsEnabled(blink::features::kInitialWebUISurfaceSync)) {
    waap_service_->OnSurfaceSyncTimeToPaintAfterBrowserPresentation(delta);
  }
}

void InitialWebUIWindowMetricsManager::OnReloadButtonRenderProcessGone() {
  CHECK(waap_service_);
  RecordUnpaintedTermination(UnpaintedTerminationReason::kRenderProcessGone);
}

void InitialWebUIWindowMetricsManager::OnUnpainted10sTimeout() {
  if (should_skip_latency_metrics_) {
    return;
  }
  CHECK(waap_service_);
  RecordPaintedAtBrowserFirstPaint(/*painted=*/false);
  RecordPaintedWithin10Seconds(/*painted=*/false);
}

InitialWebUIWindowMetricsManager* InitialWebUIWindowMetricsManager::From(
    BrowserWindowInterface* browser_window_interface) {
  return browser_window_interface
             ? Get(browser_window_interface->GetUnownedUserDataHost())
             : nullptr;
}

void InitialWebUIWindowMetricsManager::SetWindowCreationInfo(
    waap::NewWindowCreationSource source,
    base::TimeTicks creation_time,
    base::TimeTicks trigger_time) {
  CHECK(!creation_time.is_null());
  window_creation_info_ = WindowCreationInfo{
      .source = source,
      .creation_time = creation_time,
      .trigger_time = trigger_time,
  };
}

void InitialWebUIWindowMetricsManager::OnBrowserWindowShowRequested(
    base::TimeTicks time) {
  CHECK(!time.is_null());
  CHECK(window_creation_info_.has_value());
  if (should_skip_latency_metrics_ ||
      (browser_->GetWindow() && browser_->GetWindow()->IsMinimized())) {
    should_skip_latency_metrics_ = true;
    return;
  }
  if (!window_show_first_requested_time_.has_value()) {
    window_show_first_requested_time_ = time;
  }
}

void InitialWebUIWindowMetricsManager::OnBrowserWindowFirstPresentation(
    base::TimeTicks timestamp) {
  if (should_skip_latency_metrics_ || timestamp.is_null()) {
    return;
  }
  // Ensures only one startup window is recorded per browser process.
  // `WaapUIMetricsService::OnBrowserWindowFirstPresentation()` below marks the
  // startup browser window first paint as recorded.
  const bool is_startup_first_paint_recorded =
      WaapUIMetricsService::IsStartupBrowserWindowFirstPaintRecorded();
  CHECK(waap_service_);

  if (window_show_first_requested_time_.has_value()) {
    // Record ShowRequestedToFirstPaint metric.
    if (!is_startup_first_paint_recorded &&
        !skip_startup_metrics_for_testing_) {
      waap_service_->OnStartupBrowserWindowShowRequestedToFirstPaint(
          *window_show_first_requested_time_, timestamp);
    } else if (!is_new_window_first_paint_recorded_ &&
               window_creation_info_.has_value()) {
      waap_service_->OnNewWindowBrowserWindowShowRequestedToFirstPaint(
          window_creation_info_->source, was_created_with_existing_windows_,
          *window_show_first_requested_time_, timestamp);
    }
  }

  if (!browser_window_first_paint_time_.has_value()) {
    browser_window_first_paint_time_ = timestamp;
    const bool reload_button_painted =
        reload_button_first_paint_time_.has_value();
    if (reload_button_painted) {
      if (!unpainted_termination_recorded_) {
        RecordPaintedAtBrowserFirstPaint(/*painted=*/true);
        RecordPaintedWithin10Seconds(/*painted=*/true);
        RecordSurfaceSyncResult(
            waap::InitialWebUISurfaceSyncResult::kPaintedByBrowserPresentation);
      }
    } else if (!unpainted_termination_recorded_) {
      unpainted_10s_timer_.Start(
          FROM_HERE, base::Seconds(10),
          base::BindOnce(
              &InitialWebUIWindowMetricsManager::OnUnpainted10sTimeout,
              weak_ptr_factory_.GetWeakPtr()));
    } else {
      RecordPaintedAtBrowserFirstPaint(/*painted=*/false);
    }
    RecordPaintDeltaIfAvailable();
  }

  if (!is_startup_first_paint_recorded && !skip_startup_metrics_for_testing_) {
    is_new_window_first_paint_recorded_ = true;
    waap_service_->OnBrowserWindowFirstPresentation(timestamp);
  } else if (!is_new_window_first_paint_recorded_ &&
             window_creation_info_.has_value()) {
    is_new_window_first_paint_recorded_ = true;
    waap_service_->OnNewWindowBrowserWindowFirstPresentation(
        window_creation_info_->source, was_created_with_existing_windows_,
        window_creation_info_->creation_time, timestamp,
        window_creation_info_->trigger_time);
  }
}

void InitialWebUIWindowMetricsManager::OnBrowserWindowCreated() {
  CHECK(waap_service_);
  waap_service_->OnBrowserWindowCreated();
}

void InitialWebUIWindowMetricsManager::OnReloadButtonFirstPaint(
    base::TimeTicks timestamp,
    bool is_startup) {
  if (should_skip_latency_metrics_ || timestamp.is_null()) {
    return;
  }
  CHECK(waap_service_);

  if (!reload_button_first_paint_time_.has_value()) {
    reload_button_first_paint_time_ = timestamp;
    is_startup_reload_button_first_paint_ = is_startup;
    if (browser_window_first_paint_time_.has_value() &&
        !unpainted_termination_recorded_) {
      const bool painted_at_first_paint =
          timestamp <= *browser_window_first_paint_time_;
      RecordPaintedAtBrowserFirstPaint(painted_at_first_paint);

      const bool painted_within_10s =
          (timestamp - *browser_window_first_paint_time_) <= base::Seconds(10);
      RecordPaintedWithin10Seconds(painted_within_10s);
      if (!surface_sync_result_recorded_) {
        const base::TimeDelta delta =
            timestamp - *browser_window_first_paint_time_;
        if (delta <= base::TimeDelta()) {
          RecordSurfaceSyncResult(waap::InitialWebUISurfaceSyncResult::
                                      kPaintedByBrowserPresentation);
        } else {
          RecordSurfaceSyncTimeToPaintAfterBrowserPresentation(delta);
          RecordSurfaceSyncResult(waap::InitialWebUISurfaceSyncResult::
                                      kPaintedAfterBrowserPresentation);
        }
      }
    }
    RecordPaintDeltaIfAvailable();
  }

  if (is_startup) {
    is_new_window_reload_button_first_paint_recorded_ = true;
  } else if (!is_new_window_reload_button_first_paint_recorded_ &&
             window_creation_info_.has_value()) {
    is_new_window_reload_button_first_paint_recorded_ = true;
    waap_service_->OnNewWindowReloadButtonFirstPaint(
        window_creation_info_->source, was_created_with_existing_windows_,
        window_creation_info_->creation_time, timestamp);
  }
}

void InitialWebUIWindowMetricsManager::OnReloadButtonFirstContentfulPaint(
    base::TimeTicks timestamp,
    bool is_startup) {
  if (should_skip_latency_metrics_ || timestamp.is_null()) {
    return;
  }
  CHECK(waap_service_);

  if (is_startup) {
    is_new_window_reload_button_first_contentful_paint_recorded_ = true;
  } else if (!is_new_window_reload_button_first_contentful_paint_recorded_ &&
             window_creation_info_.has_value()) {
    is_new_window_reload_button_first_contentful_paint_recorded_ = true;
    waap_service_->OnNewWindowReloadButtonFirstContentfulPaint(
        window_creation_info_->source, was_created_with_existing_windows_,
        window_creation_info_->creation_time, timestamp);
  }
}

void InitialWebUIWindowMetricsManager::SkipStartupForTesting() {
  skip_startup_metrics_for_testing_ = true;
}

void InitialWebUIWindowMetricsManager::RecordPaintDeltaIfAvailable() {
  CHECK(waap_service_);
  if (!browser_window_first_paint_time_.has_value() ||
      !reload_button_first_paint_time_.has_value()) {
    return;
  }

  base::TimeDelta delta =
      *reload_button_first_paint_time_ - *browser_window_first_paint_time_;

  if (!unpainted_termination_recorded_) {
    waap_service_->OnBrowserPaintToReloadButtonPaint(delta);
  }

  // We only care about positive deltas.
  if (delta.is_negative()) {
    return;
  }

  // Only the window whose reload button paint was recorded as the startup
  // paint records the startup gap, so that the gap always pairs with
  // `InitialWebUI.Startup.ReloadButton.FirstPaint`.
  if (is_startup_reload_button_first_paint_) {
    waap_service_->OnStartupBrowserWindowToReloadButtonFirstPaintGap(
        *browser_window_first_paint_time_, *reload_button_first_paint_time_);
  } else if (!new_window_delta_recorded_ && window_creation_info_.has_value()) {
    // Handle New Window metrics once per window.
    new_window_delta_recorded_ = true;
    waap_service_->OnNewWindowBrowserWindowToReloadButtonFirstPaintGap(
        window_creation_info_->source, was_created_with_existing_windows_,
        *browser_window_first_paint_time_, *reload_button_first_paint_time_);
  }
}

// static
void InitialWebUIWindowMetricsManager::ResetForTesting() {
  WaapUIMetricsService::ResetForTesting();
}
