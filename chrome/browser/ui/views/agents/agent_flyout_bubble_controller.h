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
#include "base/timer/timer.h"
#include "chrome/browser/ui/views/bubble/webui_bubble_manager_observer.h"
#include "components/prefs/pref_change_registrar.h"
#include "extensions/common/extension_id.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/events/event_observer.h"
#include "ui/views/bubble/bubble_anchor.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/mouse_watcher.h"
#include "ui/views/view_tracker.h"
#include "ui/views/widget/widget_observer.h"

class BrowserWindowInterface;
class ExtensionPopup;
class GURL;
class WebUIBubbleManager;

namespace extensions {
class Extension;
}  // namespace extensions

namespace gfx {
class Point;
}  // namespace gfx

namespace views {
class EventMonitor;
class Widget;
}  // namespace views

namespace agents {

// Shows the flyout for one agent or for all agents in a bubble: either the
// chrome://agents-flyout WebUI or, for one agent, the agent extension's action
// popup, depending on the flyout content preference. There is at most one
// flyout per window, so showing the flyout for one target replaces the flyout
// for any other. The anchor is supplied by the caller so this is independent
// of where the agents' entry points live.
class AgentFlyoutBubbleController : public ui::EventObserver,
                                    public views::MouseWatcherListener,
                                    public views::WidgetObserver,
                                    public WebUIBubbleManagerObserver {
 public:
  // What a flyout shows: a single agent, or all agents.
  struct Target {
    // Returns the target for the agent backed by `extension_id`.
    static Target ForAgent(const extensions::ExtensionId& extension_id);

    // Returns the target for all agents.
    static Target AllAgents();

    friend bool operator==(const Target&, const Target&) = default;

    // The agent to show, or std::nullopt for all agents.
    std::optional<extensions::ExtensionId> extension_id;
  };

  explicit AgentFlyoutBubbleController(BrowserWindowInterface* browser);
  AgentFlyoutBubbleController(const AgentFlyoutBubbleController&) = delete;
  AgentFlyoutBubbleController& operator=(const AgentFlyoutBubbleController&) =
      delete;
  ~AgentFlyoutBubbleController() override;

  // Shows the flyout for the agent backed by `extension_id`, anchored to
  // `anchor` (which must be non-null). If that agent's flyout is already
  // showing for hover, promotes it to persistent (reopening if the anchor
  // changed); does nothing if a persistent flyout is already showing.
  void Show(views::BubbleAnchor anchor,
            const extensions::ExtensionId& extension_id);

  // Like Show(), but the flyout doesn't take activation from the window, and
  // closes shortly after the pointer leaves both the anchor and the flyout, or
  // right away on a mouse press outside them. Reopens if already showing for
  // hover on a different anchor.
  void ShowForHover(views::BubbleAnchor anchor,
                    const extensions::ExtensionId& extension_id);

  // Like Show(), but for all agents. Promotes an all-agents flyout showing for
  // a notification to persistent.
  void ShowAll(views::BubbleAnchor anchor);

  // Shows the flyout for all agents anchored to `anchor` to notify the user of
  // an alert. The flyout doesn't take activation from the window. It closes
  // after it is visible for a delay without the pointer over it, unless a
  // screen reader is on. Leaves a showing single-agent flyout alone, keeps a
  // showing all-agents flyout as it is, and restarts the delay of a showing
  // notification flyout. Returns whether the all-agents flyout is showing
  // afterwards.
  bool ShowAllForNotification(views::BubbleAnchor anchor);

  // Closes the flyout if it is showing.
  void Close();

  // Sets the bubble arrow alignment used when showing the flyout. Closes any
  // currently open flyout if the arrow changes.
  void SetArrow(views::BubbleBorder::Arrow arrow);
  views::BubbleBorder::Arrow arrow() const { return arrow_; }

  bool IsShowing() const;

  // Returns true if the flyout is showing for `target`.
  bool IsShowingFor(const Target& target) const;

  bool is_showing_for_hover() const {
    return IsShowing() && show_mode_ == ShowMode::kHover;
  }

  bool is_showing_for_notification() const {
    return IsShowing() && show_mode_ == ShowMode::kNotification;
  }

  // Returns true if a persistent flyout for `target` is still closing from
  // losing focus or finished closing within
  // `views::kMinimumTimeBetweenButtonClicks`, so a mouse press on the anchor
  // button that dismissed the flyout does not reopen it on release.
  bool WasRecentlyClosedByDeactivation(const Target& target) const;

  // ui::EventObserver:
  void OnEvent(const ui::Event& event) override;

  // views::MouseWatcherListener:
  void MouseMovedOutOfHost() override;

  // views::WidgetObserver:
  void OnWidgetClosing(views::Widget* widget) override;
  void OnWidgetDestroying(views::Widget* widget) override;
  void OnWidgetVisibilityChanged(views::Widget* widget, bool visible) override;

  // WebUIBubbleManagerObserver:
  void BeforeBubbleWidgetShowed(views::Widget* widget) override;

  WebUIBubbleManager* bubble_manager_for_testing() {
    return bubble_manager_.get();
  }

  base::OneShotTimer* GetNotificationDismissTimerForTesting();

 private:
  class HoverArea;

  // How the flyout is shown.
  enum class ShowMode {
    // Takes activation and stays open until dismissed.
    kPersistent,
    // Doesn't take activation, and closes when the pointer leaves the anchor
    // and the flyout.
    kHover,
    // Doesn't take activation.
    kNotification,
  };

  void ShowImpl(views::BubbleAnchor anchor,
                const Target& target,
                ShowMode show_mode);

  // Makes the showing hover or notification flyout persistent.
  void PromoteToPersistent();

  // Starts the dismiss delay for the notification flyout and watches the
  // pointer to pause it.
  void StartNotificationDismissal();

  // Stops the notification dismiss delay and stops watching the pointer.
  void StopNotificationDismissal();

  // Restarts the notification dismiss delay, unless the flyout isn't visible
  // yet, a screen reader is on, or the pointer is over the flyout.
  void RestartNotificationDismissTimer();

  // Whether `screen_point` is over the visible flyout.
  bool IsInFlyout(const gfx::Point& screen_point) const;

  // Shows the flyout content picked by the flyout content preference for
  // `target_` in `show_mode_`. Returns false if nothing was shown.
  bool ShowFlyoutContent(views::BubbleAnchor anchor);

  // Shows the action popup of `target_`. Returns false if the agent's
  // action is hidden or has no popup for the active tab.
  bool ShowExtensionPopup(views::BubbleAnchor anchor);

  // Shows `popup_url` for `extension` inside an `ExtensionPopup` bubble
  // anchored to `anchor`.
  bool ShowExtensionPopupForUrl(views::BubbleAnchor anchor,
                                const extensions::Extension& extension,
                                const GURL& popup_url);

  // Closes the extension popup or WebUI bubble, whichever is showing.
  void CloseFlyoutContent();

  // Synchronously finishes closing the widget returned by GetBubbleWidget() if
  // it is closing asynchronously.
  void FinishClosing();

  // Returns the widget of the shown extension popup if there is one, else the
  // WebUI bubble's widget.
  views::Widget* GetBubbleWidget() const;

  // Whether `screen_point` is over the hover anchor or the visible flyout.
  bool IsInHoverArea(const gfx::Point& screen_point) const;

  void StopWatchingHover();

  const raw_ptr<BrowserWindowInterface> browser_;

  // The target whose flyout is showing or was last shown, if any.
  std::optional<Target> target_;

  // Created for `target_`, since the target is part of the WebUI URL.
  std::unique_ptr<WebUIBubbleManager> bubble_manager_;
  // Declared after `bubble_manager_` so that it is destroyed first, and stops
  // observing before the manager is destroyed.
  base::ScopedObservation<WebUIBubbleManager, WebUIBubbleManagerObserver>
      bubble_manager_observation_{this};
  base::ScopedObservation<views::Widget, views::WidgetObserver>
      bubble_widget_observation_{this};
  // The agent's extension popup while it is shown. Its widget is observed by
  // `bubble_widget_observation_`, and this is cleared when it is destroyed.
  raw_ptr<ExtensionPopup> extension_popup_ = nullptr;

  // Closes the flyout when the flyout content preference changes.
  PrefChangeRegistrar pref_change_registrar_;

  // How the flyout is shown or was last shown.
  ShowMode show_mode_ = ShowMode::kPersistent;
  views::BubbleBorder::Arrow arrow_ = views::BubbleBorder::TOP_RIGHT;

  // Tracks when a persistent flyout was dismissed via deactivation so clicking
  // the anchor button closes it instead of reopening on release.
  base::TimeTicks last_deactivation_close_time_;
  std::optional<Target> last_deactivation_close_target_;

  // Set while a hover flyout is shown, to close it when the pointer leaves.
  views::ViewTracker hover_anchor_;
  ui::SafeElementReference hover_anchor_element_;
  std::unique_ptr<views::MouseWatcher> mouse_watcher_;

  // Set while a notification flyout is shown, to dismiss it.
  base::OneShotTimer notification_dismiss_timer_;
  std::unique_ptr<views::EventMonitor> notification_event_monitor_;
};

}  // namespace agents

#endif  // CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_FLYOUT_BUBBLE_CONTROLLER_H_
