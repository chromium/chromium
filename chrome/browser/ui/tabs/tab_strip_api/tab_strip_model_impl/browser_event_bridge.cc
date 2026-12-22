// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/tab_strip_api/tab_strip_model_impl/browser_event_bridge.h"

#include "base/check.h"
#include "base/functional/bind.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window_theme_observer/browser_window_theme_observer.h"
#include "chrome/browser/ui/tabs/tab_strip_api/tab_strip_model_impl/converters/tab_converters.h"
#include "chrome/browser/ui/tabs/tab_strip_api/tab_strip_model_impl/tab_strip_model_event_bridge.h"
#include "ui/base/base_window.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/views/widget/widget.h"

namespace tabs_api::tab_strip_model {

BrowserEventBridge::BrowserEventBridge(
    BrowserWindowInterface& browser_window_interface,
    TabStripModelEventBridge& event_bridge)
    : browser_window_interface_(browser_window_interface),
      event_bridge_(event_bridge) {
  auto* const theme_observer =
      BrowserWindowThemeObserver::From(&browser_window_interface);
  CHECK(theme_observer);
  theme_changed_subscription_ =
      theme_observer->RegisterThemeChangedCallback(base::BindRepeating(
          &BrowserEventBridge::OnBrowserThemeChanged, base::Unretained(this)));
  did_become_active_subscription_ =
      browser_window_interface.RegisterDidBecomeActive(base::BindRepeating(
          &BrowserEventBridge::OnBrowserWindowActivationChanged,
          base::Unretained(this)));
  did_become_inactive_subscription_ =
      browser_window_interface.RegisterDidBecomeInactive(base::BindRepeating(
          &BrowserEventBridge::OnBrowserWindowActivationChanged,
          base::Unretained(this)));
  ObserveWidgetIfAvailable();
}

BrowserEventBridge::~BrowserEventBridge() = default;

void BrowserEventBridge::OnBrowserThemeChanged(
    BrowserThemeChangeType change_type) {
  event_bridge_->NotifyFaviconsChanged();
}

void BrowserEventBridge::OnBrowserWindowActivationChanged(
    BrowserWindowInterface* browser_window_interface) {
  ObserveWidgetIfAvailable();
  event_bridge_->NotifyFaviconsChanged(/*default_favicons_only=*/true);
}

void BrowserEventBridge::ObserveWidgetIfAvailable() {
  if (widget_observation_.IsObserving()) {
    return;
  }
  ui::BaseWindow* const window = browser_window_interface_->GetWindow();
  if (!window) {
    return;
  }
  gfx::NativeWindow native_window = window->GetNativeWindow();
  if (!native_window) {
    return;
  }
  if (views::Widget* widget =
          views::Widget::GetWidgetForNativeWindow(native_window)) {
    widget_observation_.Observe(widget);
    last_device_scale_factor_ = converters::ResolveDeviceScaleFactor(
        &browser_window_interface_.get(), /*model=*/nullptr, /*tab=*/nullptr);
  }
}

void BrowserEventBridge::MaybeNotifyDeviceScaleFactorChanged() {
  if (!widget_observation_.IsObserving()) {
    return;
  }
  const float current_dsf = converters::ResolveDeviceScaleFactor(
      &browser_window_interface_.get(), /*model=*/nullptr, /*tab=*/nullptr);
  if (last_device_scale_factor_.has_value() &&
      *last_device_scale_factor_ == current_dsf) {
    return;
  }
  last_device_scale_factor_ = current_dsf;
  event_bridge_->NotifyFaviconsChanged();
}

void BrowserEventBridge::OnWidgetDestroying(views::Widget* widget) {
  widget_observation_.Reset();
  last_device_scale_factor_.reset();
}

void BrowserEventBridge::OnWidgetBoundsChanged(views::Widget* widget,
                                               const gfx::Rect& new_bounds) {
  MaybeNotifyDeviceScaleFactorChanged();
}

void BrowserEventBridge::OnDisplayMetricsChanged(
    const display::Display& display,
    uint32_t changed_metrics) {
  if (!(changed_metrics &
        display::DisplayObserver::DISPLAY_METRIC_DEVICE_SCALE_FACTOR)) {
    return;
  }
  MaybeNotifyDeviceScaleFactorChanged();
}

}  // namespace tabs_api::tab_strip_model
