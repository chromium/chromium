// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/browser_window_theme_observer/browser_window_theme_observer.h"

#include <utility>

#include "base/check.h"
#include "base/metrics/histogram_functions.h"
#include "base/sequence_checker.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/ui_features.h"
#include "ui/native_theme/native_theme.h"

DEFINE_USER_DATA(BrowserWindowThemeObserver);

BrowserWindowThemeObserver::BrowserWindowThemeObserver(
    BrowserWindowInterface* browser)
    : scoped_unowned_user_data_(browser->GetUnownedUserDataHost(), *this) {
  ThemeService* theme_service =
      ThemeServiceFactory::GetForProfile(browser->GetProfile());
  CHECK(theme_service);
  theme_service_observation_.Observe(theme_service);

  // Native theme bridging is gated on
  // `features::kBrowserWindowListenerObservation`, matching
  // `BrowserWidget::OnNativeThemeUpdated()` so `BrowserView` is not notified
  // twice.
  if (features::IsBrowserWindowListenerObservationEnabled()) {
    native_theme_observation_.Observe(
        ui::NativeTheme::GetInstanceForNativeUi());
  }
}

BrowserWindowThemeObserver::~BrowserWindowThemeObserver() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

// static
BrowserWindowThemeObserver* BrowserWindowThemeObserver::From(
    BrowserWindowInterface* browser) {
  return Get(browser->GetUnownedUserDataHost());
}

// static
const BrowserWindowThemeObserver* BrowserWindowThemeObserver::From(
    const BrowserWindowInterface* browser) {
  return Get(browser->GetUnownedUserDataHost());
}

base::CallbackListSubscription
BrowserWindowThemeObserver::RegisterThemeChangedCallback(
    ThemeChangedCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return theme_changed_callbacks_.Add(std::move(callback));
}

void BrowserWindowThemeObserver::NotifyThemeChanged(
    BrowserThemeChangeType type) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  base::UmaHistogramEnumeration(
      "Browser.Window.ListenerObservation.ThemeChanged.Type", type);
  base::ElapsedTimer timer;
  theme_changed_callbacks_.Notify(type);
  base::UmaHistogramCustomMicrosecondsTimes(
      "Browser.Window.ListenerObservation.DispatchDuration.ThemeChanged",
      timer.Elapsed(), base::Microseconds(1), base::Seconds(1), 50);
}

void BrowserWindowThemeObserver::OnThemeChanged() {
  NotifyThemeChanged(BrowserThemeChangeType::kBrowserTheme);
}

void BrowserWindowThemeObserver::OnNativeThemeUpdated(
    ui::NativeTheme* observed_theme) {
  NotifyThemeChanged(BrowserThemeChangeType::kNativeTheme);
}

void BrowserWindowThemeObserver::SetNativeTheme(ui::NativeTheme* native_theme) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!features::IsBrowserWindowListenerObservationEnabled()) {
    return;
  }
  if (native_theme &&
      native_theme_observation_.IsObservingSource(native_theme)) {
    return;
  }
  native_theme_observation_.Reset();
  if (native_theme) {
    native_theme_observation_.Observe(native_theme);
  }
}

bool BrowserWindowThemeObserver::IsObservingNativeTheme(
    ui::NativeTheme* native_theme) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return native_theme &&
         native_theme_observation_.IsObservingSource(native_theme);
}

bool BrowserWindowThemeObserver::IsObservingNativeThemeForTesting() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return native_theme_observation_.IsObserving();
}
