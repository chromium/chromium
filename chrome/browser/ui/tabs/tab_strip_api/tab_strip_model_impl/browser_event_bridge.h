// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_TABS_TAB_STRIP_API_TAB_STRIP_MODEL_IMPL_BROWSER_EVENT_BRIDGE_H_
#define CHROME_BROWSER_UI_TABS_TAB_STRIP_API_TAB_STRIP_MODEL_IMPL_BROWSER_EVENT_BRIDGE_H_

#include <stdint.h>

#include <optional>

#include "base/callback_list.h"
#include "base/memory/raw_ref.h"
#include "base/scoped_observation.h"
#include "ui/display/display_observer.h"
#include "ui/views/widget/widget_observer.h"

class BrowserWindowInterface;
enum class BrowserThemeChangeType;

namespace display {
class Display;
}

namespace gfx {
class Rect;
}

namespace views {
class Widget;
}

namespace tabs_api::tab_strip_model {

class TabStripModelEventBridge;

// Bridges browser-window level events into the tab strip event stream. This
// mirrors TabStripModelEventBridge but observes the browser window rather than
// the TabStripModel.
class BrowserEventBridge : public views::WidgetObserver,
                           public display::DisplayObserver {
 public:
  BrowserEventBridge(BrowserWindowInterface& browser_window_interface,
                     TabStripModelEventBridge& event_bridge);
  BrowserEventBridge(const BrowserEventBridge&) = delete;
  BrowserEventBridge& operator=(const BrowserEventBridge&) = delete;
  ~BrowserEventBridge() override;

 private:
  // Favicons are rasterized against the active color provider and device scale
  // factor, so they must be re-emitted when the theme, window active/inactive
  // frame state, or display scale factor changes.
  void OnBrowserThemeChanged(BrowserThemeChangeType change_type);
  void OnBrowserWindowActivationChanged(
      BrowserWindowInterface* browser_window_interface);
  void ObserveWidgetIfAvailable();
  void MaybeNotifyDeviceScaleFactorChanged();

  // views::WidgetObserver:
  void OnWidgetDestroying(views::Widget* widget) override;
  void OnWidgetBoundsChanged(views::Widget* widget,
                             const gfx::Rect& new_bounds) override;

  // display::DisplayObserver:
  void OnDisplayMetricsChanged(const display::Display& display,
                               uint32_t changed_metrics) override;

  raw_ref<BrowserWindowInterface> browser_window_interface_;
  raw_ref<TabStripModelEventBridge> event_bridge_;
  base::CallbackListSubscription theme_changed_subscription_;
  base::CallbackListSubscription did_become_active_subscription_;
  base::CallbackListSubscription did_become_inactive_subscription_;
  base::ScopedObservation<views::Widget, views::WidgetObserver>
      widget_observation_{this};
  display::ScopedOptionalDisplayObserver display_observer_{this};
  std::optional<float> last_device_scale_factor_;
};

}  // namespace tabs_api::tab_strip_model

#endif  // CHROME_BROWSER_UI_TABS_TAB_STRIP_API_TAB_STRIP_MODEL_IMPL_BROWSER_EVENT_BRIDGE_H_
