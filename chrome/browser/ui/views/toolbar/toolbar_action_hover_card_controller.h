// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_TOOLBAR_TOOLBAR_ACTION_HOVER_CARD_CONTROLLER_H_
#define CHROME_BROWSER_UI_VIEWS_TOOLBAR_TOOLBAR_ACTION_HOVER_CARD_CONTROLLER_H_

#include <memory>
#include <optional>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "chrome/browser/ui/toolbar/toolbar_actions_model.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/gfx/geometry/point.h"
#include "ui/views/animation/bubble_slide_animator.h"
#include "ui/views/animation/widget_fade_animator.h"
#include "ui/views/view.h"
#include "ui/views/view_observer.h"

namespace content {
class WebContents;
}

namespace views {
class BubbleAnchor;
class Widget;
}  // namespace views

class ToolbarActionHoverCardBubbleView;
class ToolbarActionViewModel;
enum class ToolbarActionHoverCardUpdateType;

// Controls how hover cards are shown and hidden for toolbar actions.
class ToolbarActionHoverCardController : public views::ViewObserver {
 public:
  class Delegate {
   public:
    virtual ~Delegate() = default;

    // Returns the widget hosting the extensions container.
    virtual views::Widget* GetHoverCardParentWidget() = 0;

    // Returns the active WebContents for the browser window.
    virtual content::WebContents* GetHoverCardWebContents() = 0;

    // Returns the view model for `action_id`, or nullptr if not found.
    virtual ToolbarActionViewModel* GetHoverCardActionViewModel(
        const ToolbarActionsModel::ActionId& action_id) = 0;

    // Returns the anchor for `action_id`, or a null BubbleAnchor if the action
    // is not currently visible or anchorable.
    virtual views::BubbleAnchor GetHoverCardAnchor(
        const ToolbarActionsModel::ActionId& action_id) const = 0;

    // Returns whether `action_id` currently has keyboard focus.
    virtual bool IsHoverCardActionFocused(
        const ToolbarActionsModel::ActionId& action_id) const = 0;

    // Returns whether any view or element in the extensions container currently
    // has keyboard focus.
    virtual bool IsExtensionsContainerFocused() const = 0;
  };

  // `delegate` must be non-null and outlive `this`.
  explicit ToolbarActionHoverCardController(Delegate* delegate);
  ~ToolbarActionHoverCardController() override;

  // Returns whether hover card animations should be shown on the current
  // device.
  static bool UseAnimations();

  static void SetMouseLocationForTesting(std::optional<gfx::Point> location) {
    test_mouse_location_ = location;
  }

  static void SetDisableAnimationsForTesting(bool disable) {
    disable_animations_for_testing_ = disable;
  }

  ToolbarActionHoverCardBubbleView* hover_card_for_testing() {
    return hover_card_;
  }

  bool IsHoverCardVisible() const;
  bool IsHoverCardShowingForAction(
      const ToolbarActionsModel::ActionId& action_id) const;
  void UpdateHoverCard(std::optional<ToolbarActionsModel::ActionId> action_id,
                       ToolbarActionHoverCardUpdateType update_type);

  void OnHoverCardMouseEntered();
  void OnHoverCardMouseExited();

 private:
  friend class ToolbarActionHoverCardBubbleViewUITest;

  class EventSniffer;

  bool IsMouseOverHoverCard() const;
  bool IsMouseOverAnchorView() const;

  void UpdateOrShowHoverCard(const ToolbarActionsModel::ActionId& action_id,
                             ToolbarActionHoverCardUpdateType update_type);
  void UpdateHoverCardContent(const ToolbarActionsModel::ActionId& action_id);

  void CreateHoverCard(views::BubbleAnchor anchor);
  void ShowHoverCard(bool is_initial,
                     const ToolbarActionsModel::ActionId& intended_action_id);
  void HideHoverCard(bool force = false);

  bool ShouldShowImmediately(
      const ToolbarActionsModel::ActionId& action_id) const;

  views::BubbleAnchor GetTargetAnchor() const;

  // Determines if `target_action_id_` is still valid. Call this when entering
  // ToolbarActionHoverCardController from an asynchronous callback.
  bool TargetActionIsValid() const;

  // Called when the target action's ui::TrackedElement anchor is hidden or
  // unregistered (e.g. removed, unpinned, or overflowed). Serves the same role
  // for TrackedElement anchors that OnViewIsDeleting() and
  // OnViewVisibilityChanged() serve for views::View anchors.
  void OnTargetElementHidden(ui::TrackedElement* element);

  // Animator events:
  void OnFadeAnimationEnded(views::WidgetFadeAnimator* animator,
                            views::WidgetFadeAnimator::FadeType fade_type);
  void OnSlideAnimationProgressed(views::BubbleSlideAnimator* animator,
                                  double value);
  void OnSlideAnimationComplete(views::BubbleSlideAnimator* animator);

  // views::ViewObserver:
  void OnViewIsDeleting(views::View* observed_view) override;
  void OnViewVisibilityChanged(views::View* observed_view,
                               views::View* starting_view,
                               bool visible) override;

  // Timestamp of the last time the hover card is hidden by the mouse leaving
  // the tab strip. This is used for reshowing the hover card without delay if
  // the mouse reenters within a given amount of time.
  base::TimeTicks last_mouse_exit_timestamp_;

  std::optional<ToolbarActionsModel::ActionId> target_action_id_;
  const raw_ref<Delegate> delegate_;
  raw_ptr<ToolbarActionHoverCardBubbleView> hover_card_ = nullptr;
  bool creating_hover_card_ = false;

  base::ScopedObservation<views::View, views::ViewObserver>
      hover_card_observation_{this};
  base::ScopedObservation<views::View, views::ViewObserver>
      target_action_view_observation_{this};
  raw_ptr<ui::TrackedElement> target_element_ = nullptr;
  ui::ElementTracker::Subscription target_element_hidden_subscription_;
  std::unique_ptr<EventSniffer> event_sniffer_;

  // Used to animate the tab hover card's opacity when visible or not.
  std::unique_ptr<views::WidgetFadeAnimator> fade_animator_;
  // Fade animations interfere with browser tests so we disable them in tests.
  static bool disable_animations_for_testing_;
  static std::optional<gfx::Point> test_mouse_location_;

  // Used to animate the tab hover card's movement between tabs.
  std::unique_ptr<views::BubbleSlideAnimator> slide_animator_;

  base::CallbackListSubscription fade_complete_subscription_;
  base::CallbackListSubscription slide_progressed_subscription_;
  base::CallbackListSubscription slide_complete_subscription_;

  // Ensure that this timer is destroyed before anything else is cleaned up.
  base::OneShotTimer delayed_show_timer_;
  base::OneShotTimer delayed_hide_timer_;
  base::WeakPtrFactory<ToolbarActionHoverCardController> weak_ptr_factory_{
      this};
};

#endif  // CHROME_BROWSER_UI_VIEWS_TOOLBAR_TOOLBAR_ACTION_HOVER_CARD_CONTROLLER_H_
