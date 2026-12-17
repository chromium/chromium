// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/zoom/browser_window_zoom_observer.h"

#include <utility>

#include "base/metrics/histogram_functions.h"
#include "base/sequence_checker.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "chrome/browser/ui/browser_command_controller.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/tabs/public/tab_interface.h"
#include "components/zoom/zoom_controller.h"

DEFINE_USER_DATA(BrowserWindowZoomObserver);

BrowserWindowZoomObserver::BrowserWindowZoomObserver(
    BrowserWindowInterface* browser)
    : browser_(browser),
      scoped_unowned_user_data_(browser->GetUnownedUserDataHost(), *this) {
  // TODO(crbug.com/452120900): TabStripModel auto-unregistered by dtor
  browser_->GetTabStripModel()->AddObserver(this);
}

BrowserWindowZoomObserver::~BrowserWindowZoomObserver() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

// static
BrowserWindowZoomObserver* BrowserWindowZoomObserver::From(
    BrowserWindowInterface* browser) {
  return Get(browser->GetUnownedUserDataHost());
}

// static
const BrowserWindowZoomObserver* BrowserWindowZoomObserver::From(
    const BrowserWindowInterface* browser) {
  return Get(browser->GetUnownedUserDataHost());
}

base::CallbackListSubscription
BrowserWindowZoomObserver::RegisterZoomChangedCallback(
    ZoomChangedCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return zoom_changed_callbacks_.Add(std::move(callback));
}

bool BrowserWindowZoomObserver::IsObservingZoomControllerForTesting(
    zoom::ZoomController& zoom_controller) const {
  return zoom_observations_.IsObservingSource(&zoom_controller);
}

void BrowserWindowZoomObserver::OnZoomControllerDestroyed(
    zoom::ZoomController* zoom_controller) {
  if (zoom_observations_.IsObservingSource(zoom_controller)) {
    zoom_observations_.RemoveObservation(zoom_controller);
  }
}

void BrowserWindowZoomObserver::OnZoomChanged(
    const zoom::ZoomController::ZoomChangedEventData& data) {
  if (data.web_contents !=
      browser_->GetTabStripModel()->GetActiveWebContents()) {
    return;
  }
  NotifyZoomChanged(data.can_show_bubble, ZoomChangeSource::kActiveTabZoom);
  // Update zoom commands state (zoom in/out/reset enabled/disabled).
  chrome::BrowserCommandController::From(browser_)->ZoomStateChanged();
}

void BrowserWindowZoomObserver::OnTabStripModelChanged(
    TabStripModel* tab_strip_model,
    const TabStripModelChange& change,
    const TabStripSelectionChange& selection) {
  if (change.type() == TabStripModelChange::kInserted) {
    for (const auto& contents : change.GetInsert()->contents) {
      zoom::ZoomController* zoom_controller =
          zoom::ZoomController::FromWebContents(contents.contents);
      if (zoom_controller) {
        zoom_observations_.AddObservation(zoom_controller);
      }
    }
  } else if (change.type() == TabStripModelChange::kRemoved) {
    for (const auto& contents : change.GetRemove()->contents) {
      zoom::ZoomController* zoom_controller =
          zoom::ZoomController::FromWebContents(contents.contents);
      if (zoom_controller &&
          zoom_observations_.IsObservingSource(zoom_controller)) {
        zoom_observations_.RemoveObservation(zoom_controller);
      }
    }
  } else if (change.type() == TabStripModelChange::kReplaced) {
    auto* const replace = change.GetReplace();
    zoom::ZoomController* old_zoom_controller =
        zoom::ZoomController::FromWebContents(replace->old_contents);
    if (old_zoom_controller &&
        zoom_observations_.IsObservingSource(old_zoom_controller)) {
      zoom_observations_.RemoveObservation(old_zoom_controller);
    }
    zoom::ZoomController* new_zoom_controller =
        zoom::ZoomController::FromWebContents(replace->new_contents);
    if (new_zoom_controller) {
      zoom_observations_.AddObservation(new_zoom_controller);
    }
  }

  // Refresh zoom UI when the active tab changes.
  tabs::TabInterface* const new_tab = selection.new_state.active_tab();
  if (selection.active_tab_changed() && new_tab && new_tab->GetContents()) {
    NotifyZoomChanged(/*can_show_bubble=*/false,
                      ZoomChangeSource::kActiveTabSwitch);
  }
}

void BrowserWindowZoomObserver::NotifyZoomChanged(bool can_show_bubble,
                                                  ZoomChangeSource source) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  base::UmaHistogramEnumeration(
      "Browser.Window.ListenerObservation.ZoomChanged.Source", source);
  base::ElapsedTimer timer;
  zoom_changed_callbacks_.Notify(can_show_bubble);
  base::UmaHistogramCustomMicrosecondsTimes(
      "Browser.Window.ListenerObservation.DispatchDuration.ZoomChanged",
      timer.Elapsed(), base::Microseconds(1), base::Seconds(1), 50);
}
