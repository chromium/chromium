// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Shared browser-window eligibility and event-emission helpers for Desktop
// Critical User Journey emitters that target `kBrowserViewElementId`.

#ifndef CHROME_BROWSER_METRICS_CRITICAL_USER_JOURNEYS_CRITICAL_USER_JOURNEY_BROWSER_UTILS_H_
#define CHROME_BROWSER_METRICS_CRITICAL_USER_JOURNEYS_CRITICAL_USER_JOURNEY_BROWSER_UTILS_H_

#include "ui/base/interaction/element_tracker.h"

class BrowserWindowInterface;

namespace metrics {

// Returns whether `browser_window` is closing or scheduled for deletion.
// Returns true if `browser_window` is null.
bool IsBrowserClosing(BrowserWindowInterface* browser_window);

// Returns whether `browser_window` is eligible for Desktop Critical User
// Journey tracking (regular profile, normal browser window, and not closing).
// Returns false if `browser_window` is null.
bool IsEligibleBrowserForCuj(BrowserWindowInterface* browser_window);

// Emits `event_type` on `kBrowserViewElementId` for `browser_window` if it is
// eligible for Critical User Journey tracking. No-op if `browser_window` is
// null or ineligible.
void EmitBrowserCujEvent(BrowserWindowInterface* browser_window,
                         ui::CustomElementEventType event_type);

}  // namespace metrics

#endif  // CHROME_BROWSER_METRICS_CRITICAL_USER_JOURNEYS_CRITICAL_USER_JOURNEY_BROWSER_UTILS_H_
