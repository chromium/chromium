// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_TAB_SEARCH_BUBBLE_HOST_H_
#define CHROME_BROWSER_UI_VIEWS_TAB_SEARCH_BUBBLE_HOST_H_

#include <optional>

#include "base/memory/raw_ptr.h"
#include "base/observer_list.h"
#include "base/time/time.h"
#include "chrome/browser/ui/views/bubble/webui_bubble_manager.h"
#include "chrome/browser/ui/views/bubble/webui_bubble_manager_observer.h"
#include "chrome/browser/ui/views/tabs/tab_slot_controller.h"
#include "chrome/browser/ui/webui/tab_search/tab_search.mojom.h"
#include "chrome/browser/ui/webui/tab_search/tab_search_ui.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/controls/button/menu_button_controller.h"
#include "ui/views/widget/widget_observer.h"
#include "ui/views/widget/widget_utils.h"

namespace views {
class Widget;
}  // namespace views

class BrowserWindowInterface;
class Profile;
class TabSearchBubbleHostObserver;

// TabSearchBubbleHost assumes responsibility for configuring its button,
// showing / hiding the tab search bubble and handling metrics collection.
class TabSearchBubbleHost : public views::WidgetObserver,
                            public WebUIBubbleManagerObserver {
 public:
  TabSearchBubbleHost(views::Button* button,
                      BrowserWindowInterface* browser_window_interface);
  // Constructs a host anchored via a `ui::TrackedElement` resolved through
  // `BrowserElements::From(browser_window_interface)` (or an explicit screen
  // rect passed to `ShowTabSearchBubble()`), without requiring a
  // `views::Button` or `BrowserView`. `browser_window_interface` must be
  // non-null and must outlive this `TabSearchBubbleHost` instance.
  TabSearchBubbleHost(BrowserWindowInterface* browser_window_interface,
                      ui::ElementIdentifier anchor_element_id);
  TabSearchBubbleHost(const TabSearchBubbleHost&) = delete;
  TabSearchBubbleHost& operator=(const TabSearchBubbleHost&) = delete;
  ~TabSearchBubbleHost() override;

  // views::WidgetObserver:
  void OnWidgetVisibilityChanged(views::Widget* widget, bool visible) override;
  void OnWidgetDestroying(views::Widget* widget) override;

  // WebUIBubbleManagerObserver:
  void BeforeBubbleWidgetShowed(views::Widget* widget) override;

  void AddObserver(TabSearchBubbleHostObserver* observer);
  void RemoveObserver(TabSearchBubbleHostObserver* observer);

  // When this is called the bubble may already be showing or be loading in.
  // This returns true if the method call results in the creation of a new Tab
  // Search bubble. If `anchor_rect` is provided, it is used directly as the
  // bubble's screen-coordinate anchor rect.
  bool ShowTabSearchBubble(bool triggered_by_keyboard_shortcut = false,
                           std::optional<gfx::Rect> anchor_rect = std::nullopt);
  void CloseTabSearchBubble();

  WebUIBubbleManager* webui_bubble_manager_for_testing() {
    return webui_bubble_manager_.get();
  }

  const std::optional<base::TimeTicks>& bubble_created_time_for_testing()
      const {
    return bubble_created_time_;
  }

 private:
  TabSearchBubbleHost(views::Button* button,
                      BrowserWindowInterface* browser_window_interface,
                      ui::ElementIdentifier anchor_element_id);

  void ButtonPressed(const ui::Event& event);
  // Resolves the bubble anchor using `anchor_rect`, then `button_`, then
  // `anchor_element_id_`. Rejects zero `gfx::Rect(0, 0, 0, 0)` values (while
  // allowing non-zero point rects) and returns `std::nullopt` if no valid
  // anchor is available.
  std::optional<WebUIBubbleManager::Anchor> ResolveAnchor(
      std::optional<gfx::Rect> anchor_rect);

  TabSearchUI* GetTabSearchUI();

  // The anchor button for the tab search bubble. May be null when anchored via
  // `anchor_element_id_`.
  const raw_ptr<views::Button> button_;

  // Optional element identifier used to resolve a `ui::TrackedElement` anchor
  // when `button_` is null.
  const ui::ElementIdentifier anchor_element_id_;

  const raw_ptr<Profile> profile_;

  const raw_ptr<BrowserWindowInterface> browser_window_interface_;

  std::unique_ptr<WebUIBubbleManager> webui_bubble_manager_;

  views::WidgetOpenTimer widget_open_timer_;

  // Timestamp for when the current bubble was created.
  std::optional<base::TimeTicks> bubble_created_time_;

  base::ObserverList<TabSearchBubbleHostObserver> observers_;

  // A lock to keep its `button_` pressed while |bubble_| is showing or in the
  // process of being shown.
  std::unique_ptr<views::MenuButtonController::PressedLock> pressed_lock_;

  base::ScopedObservation<views::Widget, views::WidgetObserver>
      bubble_widget_observation_{this};

  base::ScopedObservation<WebUIBubbleManager, WebUIBubbleManagerObserver>
      webui_bubble_manager_observer_{this};
};

#endif  // CHROME_BROWSER_UI_VIEWS_TAB_SEARCH_BUBBLE_HOST_H_
