// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/browser_active_state_manager/browser_active_state_manager.h"

#include <utility>

#include "base/metrics/histogram_functions.h"
#include "base/metrics/user_metrics.h"
#include "base/sequence_checker.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"

DEFINE_USER_DATA(BrowserActiveStateManager);

BrowserActiveStateManager::BrowserActiveStateManager(
    BrowserWindowInterface& browser)
    : browser_(browser),
      scoped_unowned_user_data_(browser.GetUnownedUserDataHost(), *this) {}

BrowserActiveStateManager::~BrowserActiveStateManager() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

// static
BrowserActiveStateManager* BrowserActiveStateManager::From(
    BrowserWindowInterface* browser) {
  return browser ? Get(browser->GetUnownedUserDataHost()) : nullptr;
}

// static
const BrowserActiveStateManager* BrowserActiveStateManager::From(
    const BrowserWindowInterface* browser) {
  return browser ? Get(browser->GetUnownedUserDataHost()) : nullptr;
}

bool BrowserActiveStateManager::IsActive() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return is_active_;
}

void BrowserActiveStateManager::DidBecomeActive() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!is_active_) {
    is_active_ = true;
    base::UmaHistogramBoolean(
        "Browser.Window.ListenerObservation.ActiveChanged.IsActive", true);
    base::ElapsedTimer timer;
    did_become_active_callback_list_.Notify(&browser_.get());
    base::UmaHistogramCustomMicrosecondsTimes(
        "Browser.Window.ListenerObservation.DispatchDuration.ActiveChanged",
        timer.Elapsed(), base::Microseconds(1), base::Seconds(1), 50);
    base::RecordAction(base::UserMetricsAction("ActiveBrowserChanged"));
  }
}

void BrowserActiveStateManager::DidBecomeInactive() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (is_active_) {
    is_active_ = false;
    base::UmaHistogramBoolean(
        "Browser.Window.ListenerObservation.ActiveChanged.IsActive", false);
    base::ElapsedTimer timer;
    did_become_inactive_callback_list_.Notify(&browser_.get());
    base::UmaHistogramCustomMicrosecondsTimes(
        "Browser.Window.ListenerObservation.DispatchDuration.ActiveChanged",
        timer.Elapsed(), base::Microseconds(1), base::Seconds(1), 50);
  }
}

base::CallbackListSubscription
BrowserActiveStateManager::RegisterDidBecomeActive(
    BrowserWindowInterface::DidBecomeActiveCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return did_become_active_callback_list_.Add(std::move(callback));
}

base::CallbackListSubscription
BrowserActiveStateManager::RegisterDidBecomeInactive(
    BrowserWindowInterface::DidBecomeInactiveCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return did_become_inactive_callback_list_.Add(std::move(callback));
}
