// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/toolbar/toolbar_action_hover_card_controller.h"

#include <optional>

#include "base/callback_list.h"
#include "base/check_deref.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/ui/toolbar/toolbar_action_hover_card_types.h"
#include "chrome/browser/ui/toolbar/toolbar_action_view_model.h"
#include "chrome/browser/ui/toolbar/toolbar_actions_model.h"
#include "chrome/browser/ui/views/toolbar/toolbar_action_hover_card_bubble_view.h"
#include "content/public/browser/web_contents.h"
#include "extensions/common/extension_features.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/display/screen.h"
#include "ui/events/event.h"
#include "ui/events/event_observer.h"
#include "ui/views/bubble/bubble_anchor.h"
#include "ui/views/event_monitor.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"
#if defined(USE_AURA)
#include "ui/aura/env.h"
#endif

namespace {

constexpr base::TimeDelta kTriggerDelay = base::Milliseconds(300);
constexpr base::TimeDelta kHoverCardSlideDuration = base::Milliseconds(200);

views::BubbleAnchor NormalizeAnchor(views::BubbleAnchor anchor) {
  if (ui::TrackedElement* element = anchor.GetIfElement()) {
    if (auto* element_views = element->AsA<views::TrackedElementViews>()) {
      return views::BubbleAnchor(element_views->view());
    }
  }
  return anchor;
}

bool AreSameAnchors(const views::BubbleAnchor& a,
                    const views::BubbleAnchor& b) {
  views::BubbleAnchor norm_a = NormalizeAnchor(a);
  views::BubbleAnchor norm_b = NormalizeAnchor(b);
  if (norm_a.IsNull() || norm_b.IsNull()) {
    return norm_a.IsNull() && norm_b.IsNull();
  }
  if (const views::View* a_view = norm_a.GetIfView()) {
    return a_view == norm_b.GetIfView();
  }
  if (const ui::TrackedElement* a_element = norm_a.GetIfElement()) {
    return a_element == norm_b.GetIfElement();
  }
  return false;
}

}  // namespace

// static
bool ToolbarActionHoverCardController::disable_animations_for_testing_ = false;

// static
std::optional<gfx::Point>
    ToolbarActionHoverCardController::test_mouse_location_;

//-------------------------------------------------------------------
// ToolbarActionHoverCardController::EventSniffer

// Listens in on the browser event stream and hides an associated hover card
// on any keypress, mouse click, or gesture.
class ToolbarActionHoverCardController::EventSniffer
    : public ui::EventObserver {
 public:
  explicit EventSniffer(ToolbarActionHoverCardController* controller)
      : controller_(controller) {
    // Note that null is a valid value for the second parameter here; if for
    // some reason there is no native window it simply falls back to
    // application-wide event-sniffing, which for this case is better than not
    // watching events at all.
    views::Widget* parent_widget =
        controller_->delegate_->GetHoverCardParentWidget();
    event_monitor_ = views::EventMonitor::CreateWindowMonitor(
        this,
        parent_widget ? parent_widget->GetNativeWindow() : gfx::NativeWindow(),
        {ui::EventType::kKeyPressed, ui::EventType::kKeyReleased,
         ui::EventType::kMousePressed, ui::EventType::kMouseReleased,
         ui::EventType::kGestureBegin, ui::EventType::kGestureEnd});
  }

  ~EventSniffer() override = default;

 protected:
  // ui::EventObserver:
  void OnEvent(const ui::Event& event) override {
    bool close_hover_card = true;
    if (event.IsKeyEvent()) {
      close_hover_card =
          event.AsKeyEvent()->key_code() == ui::VKEY_RETURN ||
          event.AsKeyEvent()->key_code() == ui::VKEY_ESCAPE ||
          event.AsKeyEvent()->key_code() == ui::VKEY_SPACE ||
          !controller_->delegate_->IsExtensionsContainerFocused();
    }

    if (close_hover_card) {
      controller_->UpdateHoverCard(std::nullopt,
                                   ToolbarActionHoverCardUpdateType::kEvent);
    }
  }

 private:
  const raw_ptr<ToolbarActionHoverCardController> controller_;
  std::unique_ptr<views::EventMonitor> event_monitor_;
};

//-------------------------------------------------------------------
// ToolbarActionHoverCardController

ToolbarActionHoverCardController::ToolbarActionHoverCardController(
    Delegate* delegate)
    : delegate_(CHECK_DEREF(delegate)) {}

ToolbarActionHoverCardController::~ToolbarActionHoverCardController() = default;

// static
bool ToolbarActionHoverCardController::UseAnimations() {
  return gfx::Animation::ShouldRenderRichAnimation();
}

bool ToolbarActionHoverCardController::IsHoverCardVisible() const {
  return hover_card_ != nullptr && hover_card_->GetWidget() &&
         !hover_card_->GetWidget()->IsClosed();
}

bool ToolbarActionHoverCardController::IsHoverCardShowingForAction(
    const ToolbarActionsModel::ActionId& action_id) const {
  views::BubbleAnchor anchor = delegate_->GetHoverCardAnchor(action_id);
  return !anchor.IsNull() &&
         delegate_->GetHoverCardActionViewModel(action_id) &&
         delegate_->GetHoverCardWebContents() && IsHoverCardVisible() &&
         !fade_animator_->IsFadingOut() &&
         AreSameAnchors(GetTargetAnchor(), anchor);
}

void ToolbarActionHoverCardController::UpdateHoverCard(
    std::optional<ToolbarActionsModel::ActionId> action_id,
    ToolbarActionHoverCardUpdateType update_type) {
  if (!base::FeatureList::IsEnabled(
          extensions_features::kExtensionsMenuAccessControl)) {
    return;
  }

  // TODO(crbug.com/40857356): Check if we need to handle never displaying a
  // hover card for a toolbar action that is closing (pin was removed).

  // Treat an invalid, removed, or not-yet-anchorable `action_id` (e.g. a stale
  // or untrusted ID from WebUI, or a button still animating in) as having no
  // target so we safely hide or no-op rather than attempting to show a card
  // without a valid model or anchor.
  views::BubbleAnchor new_anchor;
  if (action_id) {
    new_anchor = delegate_->GetHoverCardAnchor(*action_id);
    if (!delegate_->GetHoverCardActionViewModel(*action_id) ||
        new_anchor.IsNull()) {
      action_id = std::nullopt;
      new_anchor = views::BubbleAnchor();
    }
  }

  views::BubbleAnchor observed_anchor;
  if (target_action_view_observation_.IsObserving()) {
    observed_anchor =
        views::BubbleAnchor(target_action_view_observation_.GetSource());
  } else if (target_element_) {
    observed_anchor = views::BubbleAnchor(target_element_.get());
  }

  // Update this ASAP so that if we try to fade-in and we have the wrong target
  // then when the fade timer elapses we won't incorrectly try to fade in on the
  // wrong action.
  if (target_action_id_ != action_id ||
      !AreSameAnchors(observed_anchor, new_anchor)) {
    delayed_show_timer_.Stop();
    target_action_view_observation_.Reset();
    target_element_hidden_subscription_ = {};
    target_element_ = nullptr;
    if (!action_id && slide_animator_) {
      // Stop any in-flight slide animation before releasing observation of the
      // previous anchor so `desired_anchor_` cannot outlive its underlying
      // View or TrackedElement while `delayed_hide_timer_` is pending.
      slide_animator_->StopAnimation();
    }
    target_action_id_ = action_id;
    if (action_id) {
      if (views::View* view = new_anchor.GetIfView()) {
        target_action_view_observation_.Observe(view);
      } else if (ui::TrackedElement* element = new_anchor.GetIfElement()) {
        target_element_ = element;
        target_element_hidden_subscription_ =
            ui::ElementTracker::GetElementTracker()->AddElementHiddenCallback(
                element->identifier(), element->context(),
                base::BindRepeating(
                    &ToolbarActionHoverCardController::OnTargetElementHidden,
                    base::Unretained(this)));
      }
    }
  }

  // If there's nothing to attach to then there's no point in creating a card.
  if (!hover_card_ && (!action_id || !delegate_->GetHoverCardWebContents() ||
                       !delegate_->GetHoverCardParentWidget())) {
    return;
  }

  switch (update_type) {
    case ToolbarActionHoverCardUpdateType::kHover:
      if (!action_id) {
        last_mouse_exit_timestamp_ = base::TimeTicks::Now();
      }
      break;
    case ToolbarActionHoverCardUpdateType::kToolbarActionUpdated:
      if (!action_id.has_value()) {
        break;
      }
      CHECK(IsHoverCardShowingForAction(*action_id), base::NotFatalUntil::M162);
      break;
    case ToolbarActionHoverCardUpdateType::kToolbarActionRemoved:
      // Should not have an action associated.
      CHECK(!action_id.has_value(), base::NotFatalUntil::M162);
      break;
    case ToolbarActionHoverCardUpdateType::kEvent:
      // No special action taken for this type of event.
      break;
    case ToolbarActionHoverCardUpdateType::kFocus:
      // No special action taken for this type of event.
      break;
  }

  if (action_id && delegate_->GetHoverCardWebContents()) {
    delayed_hide_timer_.Stop();
    UpdateOrShowHoverCard(*action_id, update_type);
  } else {
    if (slide_animator_) {
      slide_animator_->StopAnimation();
    }
    if (update_type == ToolbarActionHoverCardUpdateType::kHover &&
        !disable_animations_for_testing_) {
      delayed_hide_timer_.Start(
          FROM_HERE, kTriggerDelay,
          base::BindOnce(&ToolbarActionHoverCardController::HideHoverCard,
                         weak_ptr_factory_.GetWeakPtr(), /*force=*/false));
    } else {
      HideHoverCard(/*force=*/true);
    }
  }
}

void ToolbarActionHoverCardController::UpdateOrShowHoverCard(
    const ToolbarActionsModel::ActionId& action_id,
    ToolbarActionHoverCardUpdateType update_type) {
  views::BubbleAnchor action_anchor = delegate_->GetHoverCardAnchor(action_id);
  CHECK(!action_anchor.IsNull(), base::NotFatalUntil::M162);

  // Close is asynchronous, so make sure that if we're closing we clear out all
  // of our data *now* rather than waiting for the deletion message.
  if (hover_card_ && hover_card_->GetWidget()->IsClosed()) {
    OnViewIsDeleting(hover_card_);
  }

  // Cancel any pending fades.
  if (hover_card_ && fade_animator_->IsFadingOut()) {
    fade_animator_->CancelFadeOut();
  }

  if (hover_card_) {
    UpdateHoverCardContent(action_id);

    // If widget is already visible and anchored to the correct action we
    // should not try to reset the anchor or reshow.
    if (!UseAnimations() || (hover_card_->IsSameAnchor(action_anchor) &&
                             !slide_animator_->is_animating())) {
      slide_animator_->SnapToAnchor(action_anchor);
    } else {
      slide_animator_->AnimateToAnchor(action_anchor);
    }
    return;
  }

  // Maybe make hover card visible. Disabling animations for testing also
  // eliminates the show timer, lest the tests have to be significantly more
  // complex and time-consuming.
  const bool is_initial = !ShouldShowImmediately(action_id);
  if (is_initial && !disable_animations_for_testing_) {
    delayed_show_timer_.Start(
        FROM_HERE, kTriggerDelay,
        base::BindOnce(&ToolbarActionHoverCardController::ShowHoverCard,
                       weak_ptr_factory_.GetWeakPtr(), true, action_id));
  } else {
    // Just in case, cancel the timer. This shouldn't cancel a delayed capture
    // since delayed capture only happens when the hover card already exists,
    // and this code is only invoked if there is no hover card yet.
    delayed_show_timer_.Stop();
    CHECK(target_action_id_ == action_id, base::NotFatalUntil::M162);
    ShowHoverCard(is_initial, action_id);
  }
}

void ToolbarActionHoverCardController::UpdateHoverCardContent(
    const ToolbarActionsModel::ActionId& action_id) {
  content::WebContents* web_contents = delegate_->GetHoverCardWebContents();
  CHECK(web_contents, base::NotFatalUntil::M162);

  // If the hover card is transitioning between extensions, we need to do a
  // cross-fade.
  views::BubbleAnchor action_anchor = delegate_->GetHoverCardAnchor(action_id);
  if (!hover_card_->IsSameAnchor(action_anchor)) {
    hover_card_->SetTextFade(0.0);
  }

  ToolbarActionViewModel* const action_view_model =
      delegate_->GetHoverCardActionViewModel(action_id);
  CHECK(action_view_model);
  std::u16string extension_name = action_view_model->GetActionName();
  std::u16string action_title = action_view_model->GetActionTitle(web_contents);
  // Hover card only uses the action title when it's different than the
  // extension name.
  action_title =
      extension_name == action_title ? std::u16string() : action_title;
  ToolbarActionViewModel::HoverCardState state =
      action_view_model->GetHoverCardState(web_contents);
  ToolbarActionViewModel::HoverCardUiState ui_state =
      action_view_model->GetHoverCardUiState(state, web_contents);

  hover_card_->UpdateCardContent(extension_name, action_title,
                                 std::move(ui_state));
}

void ToolbarActionHoverCardController::CreateHoverCard(
    views::BubbleAnchor anchor) {
  CHECK(!anchor.IsNull(), base::NotFatalUntil::M162);

  hover_card_ = new ToolbarActionHoverCardBubbleView(
      anchor, weak_ptr_factory_.GetWeakPtr());
  hover_card_observation_.Observe(hover_card_.get());
  event_sniffer_ = std::make_unique<EventSniffer>(this);

  slide_animator_ = std::make_unique<views::BubbleSlideAnimator>(hover_card_);
  slide_animator_->SetSlideDuration(kHoverCardSlideDuration);
  slide_progressed_subscription_ =
      slide_animator_->AddSlideProgressedCallback(base::BindRepeating(
          &ToolbarActionHoverCardController::OnSlideAnimationProgressed,
          weak_ptr_factory_.GetWeakPtr()));
  slide_complete_subscription_ =
      slide_animator_->AddSlideCompleteCallback(base::BindRepeating(
          &ToolbarActionHoverCardController::OnSlideAnimationComplete,
          weak_ptr_factory_.GetWeakPtr()));

  fade_animator_ =
      std::make_unique<views::WidgetFadeAnimator>(hover_card_->GetWidget());
  fade_complete_subscription_ =
      fade_animator_->AddFadeCompleteCallback(base::BindRepeating(
          &ToolbarActionHoverCardController::OnFadeAnimationEnded,
          weak_ptr_factory_.GetWeakPtr()));
}

void ToolbarActionHoverCardController::ShowHoverCard(
    bool is_initial,
    const ToolbarActionsModel::ActionId& intended_action_id) {
  // Make sure the hover card isn't accidentally shown if it's already visible
  // or if the anchor is gone or changed.
  if (hover_card_ || target_action_id_ != intended_action_id ||
      !TargetActionIsValid()) {
    return;
  }

  views::BubbleAnchor anchor =
      delegate_->GetHoverCardAnchor(*target_action_id_);
  CreateHoverCard(anchor);
  UpdateHoverCardContent(*target_action_id_);
  slide_animator_->UpdateTargetBounds(anchor);
  // TODO(crbug.com/40857356): Do we need to fix widget stack order? Revisit
  // this, specially after adding IPH.

  if (!is_initial || !UseAnimations()) {
    hover_card_->GetWidget()->Show();
    return;
  }

  fade_animator_->FadeIn();
}

void ToolbarActionHoverCardController::HideHoverCard(bool force) {
  if (!force && (IsMouseOverHoverCard() || IsMouseOverAnchorView())) {
    return;
  }

  if (!hover_card_ || hover_card_->GetWidget()->IsClosed()) {
    return;
  }

  // Cancel any pending fade-in.
  if (fade_animator_->IsFadingIn()) {
    fade_animator_->CancelFadeIn();
  }

  // This needs to be called whether we're doing a fade or a pop out.
  slide_animator_->StopAnimation();
  if (!UseAnimations()) {
    hover_card_->GetWidget()->Close();
    return;
  }
  if (fade_animator_->IsFadingOut()) {
    return;
  }

  fade_animator_->FadeOut();
}

bool ToolbarActionHoverCardController::ShouldShowImmediately(
    const ToolbarActionsModel::ActionId& action_id) const {
  // If less than `kShowWithoutDelayTimeBuffer` time has passed since the hover
  // card was last visible then it is shown immediately. This is to account for
  // if hover unintentionally leaves the extensions container.
  constexpr base::TimeDelta kShowWithoutDelayTimeBuffer =
      base::Milliseconds(300);
  base::TimeDelta elapsed_time =
      base::TimeTicks::Now() - last_mouse_exit_timestamp_;

  bool within_delay_time_buffer = !last_mouse_exit_timestamp_.is_null() &&
                                  elapsed_time <= kShowWithoutDelayTimeBuffer;
  // Hover cards should be shown without delay if triggered within the time
  // buffer or if the action is keyboard focused.
  return within_delay_time_buffer ||
         delegate_->IsHoverCardActionFocused(action_id);
}

views::BubbleAnchor ToolbarActionHoverCardController::GetTargetAnchor() const {
  if (!hover_card_) {
    return views::BubbleAnchor();
  }
  if (slide_animator_->is_animating()) {
    return slide_animator_->desired_anchor();
  }
  return hover_card_->GetAnchor();
}

bool ToolbarActionHoverCardController::TargetActionIsValid() const {
  // TODO(crbug.com/40857356): Explore more conditions where an action is
  // no longer valid.
  if (!target_action_id_ || !delegate_->GetHoverCardParentWidget() ||
      !delegate_->GetHoverCardWebContents() ||
      !delegate_->GetHoverCardActionViewModel(*target_action_id_)) {
    return false;
  }
  views::BubbleAnchor anchor =
      delegate_->GetHoverCardAnchor(*target_action_id_);
  if (anchor.IsNull()) {
    return false;
  }
  if (const views::View* view = anchor.GetIfView()) {
    return view->GetVisible();
  }
  return true;
}

void ToolbarActionHoverCardController::OnTargetElementHidden(
    ui::TrackedElement* element) {
  if (!target_action_id_) {
    return;
  }
  views::BubbleAnchor anchor =
      delegate_->GetHoverCardAnchor(*target_action_id_);
  if (!element || element == target_element_ || anchor.IsNull() ||
      anchor.GetIfElement() == element ||
      AreSameAnchors(GetTargetAnchor(), views::BubbleAnchor(element))) {
    UpdateHoverCard(std::nullopt,
                    ToolbarActionHoverCardUpdateType::kToolbarActionRemoved);
  }
}

void ToolbarActionHoverCardController::OnFadeAnimationEnded(
    views::WidgetFadeAnimator* animator,
    views::WidgetFadeAnimator::FadeType fade_type) {
  if (fade_type == views::WidgetFadeAnimator::FadeType::kFadeOut) {
    hover_card_->GetWidget()->Close();
  }
}

void ToolbarActionHoverCardController::OnSlideAnimationProgressed(
    views::BubbleSlideAnimator* animator,
    double value) {
  if (hover_card_) {
    hover_card_->SetTextFade(value);
  }
}

void ToolbarActionHoverCardController::OnSlideAnimationComplete(
    views::BubbleSlideAnimator* animator) {
  CHECK(hover_card_, base::NotFatalUntil::M162);
  // Make sure we're displaying the new text at 100% opacity, and none of the
  // old text.
  hover_card_->SetTextFade(1.0);
}

void ToolbarActionHoverCardController::OnViewIsDeleting(
    views::View* observed_view) {
  if (hover_card_ == observed_view) {
    delayed_show_timer_.Stop();
    delayed_hide_timer_.Stop();
    hover_card_observation_.Reset();
    event_sniffer_.reset();
    slide_progressed_subscription_ = base::CallbackListSubscription();
    slide_complete_subscription_ = base::CallbackListSubscription();
    fade_complete_subscription_ = base::CallbackListSubscription();
    slide_animator_.reset();
    fade_animator_.reset();
    hover_card_ = nullptr;
  } else if (target_action_view_observation_.IsObservingSource(observed_view)) {
    UpdateHoverCard(std::nullopt,
                    ToolbarActionHoverCardUpdateType::kToolbarActionRemoved);
    // These postconditions should always be met after calling
    // UpdateHoverCard(std::nullopt, ...)
    CHECK(!target_action_id_.has_value(), base::NotFatalUntil::M162);
    CHECK(!target_action_view_observation_.IsObserving(),
          base::NotFatalUntil::M162);
  }
}

void ToolbarActionHoverCardController::OnViewVisibilityChanged(
    views::View* observed_view,
    views::View* starting_view,
    bool visible) {
  // Only care about target action view becoming invisible.
  if (!target_action_view_observation_.IsObservingSource(observed_view)) {
    return;
  }
  // If visibility anywhere in the hierarchy changed to false, then the target
  // view is not visible, so treat it as if it is going away.
  if (!visible) {
    OnViewIsDeleting(observed_view);
  }
}

void ToolbarActionHoverCardController::OnHoverCardMouseEntered() {
  delayed_hide_timer_.Stop();
}

void ToolbarActionHoverCardController::OnHoverCardMouseExited() {
  if (IsMouseOverAnchorView()) {
    return;
  }
  delayed_hide_timer_.Start(
      FROM_HERE, kTriggerDelay,
      base::BindOnce(&ToolbarActionHoverCardController::HideHoverCard,
                     weak_ptr_factory_.GetWeakPtr(), /*force=*/false));
}

bool ToolbarActionHoverCardController::IsMouseOverHoverCard() const {
  if (!hover_card_ || !hover_card_->GetWidget()) {
    return false;
  }
  gfx::Rect bounds = hover_card_->GetWidget()->GetWindowBoundsInScreen();
  if (test_mouse_location_.has_value()) {
    return bounds.Contains(test_mouse_location_.value());
  }
#if defined(USE_AURA)
  if (bounds.Contains(aura::Env::GetInstance()->last_mouse_location())) {
    return true;
  }
#endif
  return bounds.Contains(display::Screen::Get()->GetCursorScreenPoint());
}

bool ToolbarActionHoverCardController::IsMouseOverAnchorView() const {
  if (!target_action_id_) {
    return false;
  }
  views::BubbleAnchor anchor =
      delegate_->GetHoverCardAnchor(*target_action_id_);
  if (anchor.IsNull()) {
    return false;
  }
  gfx::Rect bounds = anchor.GetAnchorRect();
  if (test_mouse_location_.has_value()) {
    return bounds.Contains(test_mouse_location_.value());
  }
#if defined(USE_AURA)
  if (bounds.Contains(aura::Env::GetInstance()->last_mouse_location())) {
    return true;
  }
#endif
  return bounds.Contains(display::Screen::Get()->GetCursorScreenPoint());
}
