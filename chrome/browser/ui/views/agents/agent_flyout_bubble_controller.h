// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_FLYOUT_BUBBLE_CONTROLLER_H_
#define CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_FLYOUT_BUBBLE_CONTROLLER_H_

#include <memory>
#include <optional>

#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "chrome/browser/ui/views/bubble/webui_bubble_manager_observer.h"
#include "extensions/common/extension_id.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/mouse_watcher.h"
#include "ui/views/view_tracker.h"
#include "ui/views/widget/widget_observer.h"

class BrowserWindowInterface;
class WebUIBubbleManager;

namespace gfx {
class Point;
}  // namespace gfx

namespace views {
class View;
class Widget;
}  // namespace views

namespace agents {

// Shows the chrome://agents-flyout.top-chrome WebUI for an agent in a bubble.
// There is at most one flyout per window, so showing the flyout for one agent
// replaces the flyout for any other. The anchor is supplied by the caller so
// this is independent of where the agents' entry points live.
class AgentFlyoutBubbleController : public views::MouseWatcherListener,
                                    public views::WidgetObserver,
                                    public WebUIBubbleManagerObserver {
 public:
  explicit AgentFlyoutBubbleController(BrowserWindowInterface* browser);
  AgentFlyoutBubbleController(const AgentFlyoutBubbleController&) = delete;
  AgentFlyoutBubbleController& operator=(const AgentFlyoutBubbleController&) =
      delete;
  ~AgentFlyoutBubbleController() override;

  // Shows the flyout for the agent backed by `extension_id`, anchored to
  // `anchor`. If that agent's flyout is already showing for hover, promotes it
  // to persistent; does nothing if a persistent flyout is already showing.
  void Show(views::View* anchor, const extensions::ExtensionId& extension_id);

  // Like Show(), but the flyout doesn't take activation from the window, and
  // closes shortly after the pointer leaves both `anchor` and the flyout, or
  // right away on a mouse press outside them.
  void ShowForHover(views::View* anchor,
                    const extensions::ExtensionId& extension_id);

  // Closes the flyout if it is showing.
  void Close();

  // Sets the bubble arrow alignment used when showing the flyout. Closes any
  // currently open flyout if the arrow changes.
  void SetArrow(views::BubbleBorder::Arrow arrow);
  views::BubbleBorder::Arrow arrow() const { return arrow_; }

  bool IsShowing() const;
  bool is_showing_for_hover() const {
    return IsShowing() && showing_for_hover_;
  }

  // Returns true if a persistent flyout for `extension_id` is still closing
  // from losing focus or finished closing within
  // `views::kMinimumTimeBetweenButtonClicks`, so a mouse press on the anchor
  // button that dismissed the flyout does not reopen it on release.
  bool WasRecentlyClosedByDeactivation(
      const extensions::ExtensionId& extension_id) const;

  // The agent whose flyout is showing or was last shown, if any.
  const std::optional<extensions::ExtensionId>& extension_id() const {
    return extension_id_;
  }

  // views::MouseWatcherListener:
  void MouseMovedOutOfHost() override;

  // views::WidgetObserver:
  void OnWidgetClosing(views::Widget* widget) override;
  void OnWidgetDestroying(views::Widget* widget) override;

  // WebUIBubbleManagerObserver:
  void BeforeBubbleWidgetShowed(views::Widget* widget) override;

  WebUIBubbleManager* bubble_manager_for_testing() {
    return bubble_manager_.get();
  }

 private:
  class HoverArea;

  void ShowImpl(views::View* anchor,
                const extensions::ExtensionId& extension_id,
                bool for_hover);

  views::Widget* GetBubbleWidget() const;

  // Whether `screen_point` is over the hover anchor or the visible flyout.
  bool IsInHoverArea(const gfx::Point& screen_point) const;

  void StopWatchingHover();

  const raw_ptr<BrowserWindowInterface> browser_;
  std::optional<extensions::ExtensionId> extension_id_;
  // Created for `extension_id_`, since the agent is part of the WebUI URL.
  std::unique_ptr<WebUIBubbleManager> bubble_manager_;
  // Declared after `bubble_manager_` so that it is destroyed first, and stops
  // observing before the manager is destroyed.
  base::ScopedObservation<WebUIBubbleManager, WebUIBubbleManagerObserver>
      bubble_manager_observation_{this};
  base::ScopedObservation<views::Widget, views::WidgetObserver>
      bubble_widget_observation_{this};

  // Whether the flyout is being shown for a hover.
  bool showing_for_hover_ = false;
  views::BubbleBorder::Arrow arrow_ = views::BubbleBorder::TOP_RIGHT;

  // Tracks when a persistent flyout was dismissed via deactivation so clicking
  // the anchor button closes it instead of reopening on release.
  base::TimeTicks last_deactivation_close_time_;
  std::optional<extensions::ExtensionId> last_deactivation_close_extension_id_;

  // Set while a hover flyout is shown, to close it when the pointer leaves.
  views::ViewTracker hover_anchor_;
  std::unique_ptr<views::MouseWatcher> mouse_watcher_;
};

}  // namespace agents

#endif  // CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_FLYOUT_BUBBLE_CONTROLLER_H_
