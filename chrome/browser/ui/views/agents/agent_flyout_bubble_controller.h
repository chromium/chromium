// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_FLYOUT_BUBBLE_CONTROLLER_H_
#define CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_FLYOUT_BUBBLE_CONTROLLER_H_

#include <memory>
#include <optional>

#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "chrome/browser/ui/views/bubble/webui_bubble_manager_observer.h"
#include "extensions/common/extension_id.h"
#include "ui/views/mouse_watcher.h"
#include "ui/views/view_tracker.h"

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
                                    public WebUIBubbleManagerObserver {
 public:
  explicit AgentFlyoutBubbleController(BrowserWindowInterface* browser);
  AgentFlyoutBubbleController(const AgentFlyoutBubbleController&) = delete;
  AgentFlyoutBubbleController& operator=(const AgentFlyoutBubbleController&) =
      delete;
  ~AgentFlyoutBubbleController() override;

  // Shows the flyout for the agent backed by `extension_id`, anchored to
  // `anchor`. Does nothing if that agent's flyout is already showing.
  void Show(views::View* anchor, const extensions::ExtensionId& extension_id);

  // Like Show(), but the flyout doesn't take activation from the window, and
  // closes shortly after the pointer leaves both `anchor` and the flyout, or
  // right away on a mouse press outside them.
  void ShowForHover(views::View* anchor,
                    const extensions::ExtensionId& extension_id);

  // Closes the flyout if it is showing.
  void Close();

  bool IsShowing() const;

  // The agent whose flyout is showing or was last shown, if any.
  const std::optional<extensions::ExtensionId>& extension_id() const {
    return extension_id_;
  }

  // views::MouseWatcherListener:
  void MouseMovedOutOfHost() override;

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

  // Whether the flyout is being shown for a hover.
  bool showing_for_hover_ = false;

  // Set while a hover flyout is shown, to close it when the pointer leaves.
  views::ViewTracker hover_anchor_;
  std::unique_ptr<views::MouseWatcher> mouse_watcher_;
};

}  // namespace agents

#endif  // CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_FLYOUT_BUBBLE_CONTROLLER_H_
