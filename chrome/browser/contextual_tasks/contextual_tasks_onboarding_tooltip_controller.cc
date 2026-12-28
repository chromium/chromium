// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/contextual_tasks_onboarding_tooltip_controller.h"

#include <utility>

#include "base/check_is_test.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/user_metrics.h"
#include "base/metrics/user_metrics_action.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_panel_controller.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_utils.h"
#include "chrome/browser/feature_engagement/tracker_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/views/contextual_tasks/contextual_tasks_onboarding_bubble_view.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/side_panel/side_panel.h"
#include "components/contextual_search/contextual_search_session_handle.h"
#include "components/contextual_tasks/public/features.h"
#include "components/contextual_tasks/public/prefs.h"
#include "components/feature_engagement/public/tracker.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/web_contents.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_keyboard_event.h"
#include "ui/base/interaction/element_events.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/views/bubble/bubble_anchor.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

namespace contextual_tasks {

namespace {

gfx::NativeView GetBrowserParentWindow(BrowserWindowInterface* browser_window) {
  if (!browser_window) {
    return gfx::NativeView();
  }
  BrowserView* browser_view =
      BrowserView::GetBrowserViewForBrowser(browser_window);
  if (!browser_view || !browser_view->GetWidget()) {
    return gfx::NativeView();
  }
  return browser_view->GetWidget()->GetNativeView();
}

}  // namespace

ContextualTasksOnboardingTooltipController::PanelWebContentsObserver::
    PanelWebContentsObserver(
        ContextualTasksOnboardingTooltipController& controller)
    : controller_(controller) {}

ContextualTasksOnboardingTooltipController::PanelWebContentsObserver::
    ~PanelWebContentsObserver() = default;

void ContextualTasksOnboardingTooltipController::PanelWebContentsObserver::
    ObserveWebContents(content::WebContents* web_contents) {
  Observe(web_contents);
}

void ContextualTasksOnboardingTooltipController::PanelWebContentsObserver::
    DidGetUserInteraction(const blink::WebInputEvent& event) {
  // A mouse press or a touch dismisses the bubble, as does activating a
  // control with Enter or Space. Scrolling, typing in a text field, and other
  // key presses do not.
  bool is_dismissing_event = false;
  switch (event.GetType()) {
    case blink::WebInputEvent::Type::kMouseDown:
    case blink::WebInputEvent::Type::kTouchStart:
      is_dismissing_event = true;
      break;
    case blink::WebInputEvent::Type::kRawKeyDown:
    case blink::WebInputEvent::Type::kKeyDown: {
      const int key_code =
          static_cast<const blink::WebKeyboardEvent&>(event).windows_key_code;

      // Only Enter and Space dismiss the bubble, and only if the user isn't
      // typing in a text field.
      is_dismissing_event =
          (key_code == ui::VKEY_RETURN || key_code == ui::VKEY_SPACE) &&
          !web_contents()->IsFocusedElementEditable();
      break;
    }
    default:
      break;
  }
  if (is_dismissing_event && controller_->IsBubbleShowing()) {
    controller_->CloseBubble();
  }
}

ContextualTasksOnboardingTooltipController::
    ContextualTasksOnboardingTooltipController(
        BrowserWindowInterface* browser_window,
        Profile* profile)
    : browser_window_(browser_window), profile_(profile) {}

ContextualTasksOnboardingTooltipController::
    ~ContextualTasksOnboardingTooltipController() {
  CloseBubble();
}

void ContextualTasksOnboardingTooltipController::SetEntryPoint(
    omnibox::ChromeAimEntryPoint entry_point) {
  if (entry_point_ != entry_point) {
    CloseBubbleWidget();
  }
  entry_point_ = entry_point;
  EnsureSubscribed();
  RefreshWebContentsObservations();
  RefreshTabContextSubscription();

  if (ui::ElementContext context = GetElementContext()) {
    if (ui::TrackedElement* element =
            ui::ElementTracker::GetElementTracker()->GetFirstMatchingElement(
                kContextualTasksFaviconsElementId, context)) {
      MaybeShowBubble(element);
    }
  }
}

void ContextualTasksOnboardingTooltipController::CloseBubble() {
  entry_point_.reset();
  active_web_contents_observer_.ObserveWebContents(nullptr);
  toolbar_web_contents_observer_.ObserveWebContents(nullptr);
  CloseBubbleWidget();
}

bool ContextualTasksOnboardingTooltipController::IsBubbleShowing() const {
  return bubble_widget_ != nullptr && !bubble_widget_->IsClosed();
}

void ContextualTasksOnboardingTooltipController::SetContextOverrideForTesting(
    ui::ElementContext context) {
  CHECK_IS_TEST();
  context_override_for_testing_ = context;
}

void ContextualTasksOnboardingTooltipController::
    SetHasAutomaticActiveTabForTesting(
        std::optional<bool> has_automatic_active_tab) {
  CHECK_IS_TEST();
  has_automatic_active_tab_for_testing_ = has_automatic_active_tab;
  OnTabContextUpdated(contextual_search::TabContextState());
}

void ContextualTasksOnboardingTooltipController::OnViewBoundsChanged(
    views::View* observed_view) {
  if (!IsBubbleShowing() || side_panel_update_pending_) {
    return;
  }
  // This is called in the middle of a layout, before the panel's `WebContents`
  // has been moved to its new position. Re-anchor once the layout is done.
  side_panel_update_pending_ = true;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(
          &ContextualTasksOnboardingTooltipController::OnSidePanelBoundsSettled,
          weak_ptr_factory_.GetWeakPtr()));
}

void ContextualTasksOnboardingTooltipController::OnViewIsDeleting(
    views::View* observed_view) {
  side_panel_observation_.Reset();
}

void ContextualTasksOnboardingTooltipController::OnWidgetDestroying(
    views::Widget* widget) {
  if (widget == bubble_widget_.get()) {
    impression_delay_timer_.Stop();
    active_variant_.reset();
    bubble_widget_observation_.Reset();
  }
}

void ContextualTasksOnboardingTooltipController::EnsureSubscribed() {
  // The anchor's bounds inside the panel's `WebContents` don't change when the
  // side panel itself moves or resizes, so no bounds-changed event fires for
  // it. Follow the side panel's bounds so that the bubble stays attached to its
  // anchor however the panel changes: animated or not, or resized.
  if (!side_panel_observation_.IsObserving()) {
    if (BrowserView* browser_view =
            browser_window_
                ? BrowserView::GetBrowserViewForBrowser(browser_window_)
                : nullptr;
        browser_view && browser_view->side_panel()) {
      side_panel_observation_.Observe(browser_view->side_panel());
    }
  }
  if (is_subscribed_) {
    return;
  }
  ui::ElementContext context = GetElementContext();
  if (!context) {
    return;
  }

  is_subscribed_ = true;
  auto* tracker = ui::ElementTracker::GetElementTracker();
  // Safe because `element_subscriptions_` is owned by `this`.
  element_subscriptions_.push_back(tracker->AddElementShownCallback(
      kContextualTasksFaviconsElementId, context,
      base::BindRepeating(
          &ContextualTasksOnboardingTooltipController::OnFaviconsElementShown,
          base::Unretained(this))));
  element_subscriptions_.push_back(tracker->AddElementHiddenCallback(
      kContextualTasksFaviconsElementId, context,
      base::BindRepeating(
          &ContextualTasksOnboardingTooltipController::OnFaviconsElementHidden,
          base::Unretained(this))));
  element_subscriptions_.push_back(tracker->AddCustomEventCallback(
      ui::kElementBoundsChangedEvent, context,
      base::BindRepeating(&ContextualTasksOnboardingTooltipController::
                              OnFaviconsElementBoundsChanged,
                          base::Unretained(this))));
}

void ContextualTasksOnboardingTooltipController::
    RefreshWebContentsObservations() {
  if (!browser_window_) {
    return;
  }
  if (auto* panel_controller =
          ContextualTasksPanelController::From(browser_window_)) {
    active_web_contents_observer_.ObserveWebContents(
        panel_controller->GetActiveWebContents());
    toolbar_web_contents_observer_.ObserveWebContents(
        panel_controller->GetToolbarWebContents());
  }
}

void ContextualTasksOnboardingTooltipController::
    RefreshTabContextSubscription() {
  contextual_search::ContextualSearchSessionHandle* session_handle =
      GetSessionHandle();
  if (subscribed_session_handle_.get() == session_handle) {
    return;
  }
  if (!session_handle) {
    subscribed_session_handle_ = nullptr;
    tab_context_subscription_ = {};
    return;
  }
  subscribed_session_handle_ = session_handle->AsWeakPtr();
  // Safe because `tab_context_subscription_` is owned by `this`.
  tab_context_subscription_ =
      session_handle->SubscribeTabContext(base::BindRepeating(
          &ContextualTasksOnboardingTooltipController::OnTabContextUpdated,
          base::Unretained(this)));
}

void ContextualTasksOnboardingTooltipController::OnTabContextUpdated(
    const contextual_search::TabContextState& state) {
  if (active_variant_ ==
          ContextualTasksOnboardingBubbleView::Variant::kOnboarding &&
      !HasAutomaticActiveTab()) {
    CloseBubbleWidget();
    return;
  }
  if (!IsBubbleShowing() && HasAutomaticActiveTab()) {
    if (ui::ElementContext context = GetElementContext()) {
      if (ui::TrackedElement* element =
              ui::ElementTracker::GetElementTracker()->GetFirstMatchingElement(
                  kContextualTasksFaviconsElementId, context)) {
        MaybeShowBubble(element);
      }
    }
  }
}

void ContextualTasksOnboardingTooltipController::CloseBubbleWidget() {
  impression_delay_timer_.Stop();
  active_variant_.reset();

  if (bubble_widget_) {
    bubble_widget_observation_.Reset();
    // Reset via a local so re-entrant callbacks observe a null `bubble_widget_`
    // while `~Widget()` closes the `CLIENT_OWNS_WIDGET` native window
    // asynchronously.
    std::unique_ptr<views::Widget> widget = std::move(bubble_widget_);
    widget.reset();
  }
}

void ContextualTasksOnboardingTooltipController::OnFaviconsElementShown(
    ui::TrackedElement* element) {
  RefreshWebContentsObservations();
  RefreshTabContextSubscription();
  MaybeShowBubble(element);
}

void ContextualTasksOnboardingTooltipController::OnFaviconsElementHidden(
    ui::TrackedElement* element) {
  CloseBubbleWidget();
}

void ContextualTasksOnboardingTooltipController::OnFaviconsElementBoundsChanged(
    ui::TrackedElement* element) {
  if (!element || element->identifier() != kContextualTasksFaviconsElementId) {
    return;
  }
  UpdateBubbleAnchorBounds();
}

void ContextualTasksOnboardingTooltipController::OnSidePanelBoundsSettled() {
  side_panel_update_pending_ = false;
  if (!IsBubbleShowing()) {
    return;
  }
  // Moving the side panel invalidates the layout of its `WebContents`. Lay out
  // now so that the anchor's screen bounds are up to date.
  if (BrowserView* browser_view =
          BrowserView::GetBrowserViewForBrowser(browser_window_);
      browser_view && browser_view->GetWidget()) {
    browser_view->GetWidget()->LayoutRootViewIfNecessary();
  }
  UpdateBubbleAnchorBounds();
}

void ContextualTasksOnboardingTooltipController::UpdateBubbleAnchorBounds() {
  if (!IsBubbleShowing()) {
    return;
  }
  if (views::WidgetDelegate* widget_delegate =
          bubble_widget_->widget_delegate()) {
    if (auto* delegate = widget_delegate->AsBubbleDialogDelegate()) {
      delegate->OnAnchorBoundsChanged();
    }
  }
}

// LINT.IfChange(ContextualTasksTooltipLogic)
void ContextualTasksOnboardingTooltipController::MaybeShowBubble(
    ui::TrackedElement* anchor_element) {
  if (IsBubbleShowing() || !anchor_element || !entry_point_.has_value() ||
      !views::Widget::GetWidgetForNativeView(anchor_element->GetNativeView())) {
    return;
  }
  if (bubble_widget_) {
    CloseBubbleWidget();
  }
  const bool show_debug_ui_border =
      ContextualTasksUiService::IsDebugUiBordersEnabledForProfile(profile_);
  if (IsAskGoogleEntryPointEligible()) {
    if (ShouldShowVariant(
            ContextualTasksOnboardingBubbleView::Variant::kAskGoogle)) {
      bubble_widget_ = ContextualTasksOnboardingBubbleView::CreateAndShow(
          views::BubbleAnchor(anchor_element),
          ContextualTasksOnboardingBubbleView::Variant::kAskGoogle,
          base::BindOnce(
              &ContextualTasksOnboardingTooltipController::OnAcceptPressed,
              weak_ptr_factory_.GetWeakPtr(),
              ContextualTasksOnboardingBubbleView::Variant::kAskGoogle),
          base::BindRepeating(
              &ContextualTasksOnboardingTooltipController::OnLearnMorePressed,
              weak_ptr_factory_.GetWeakPtr(),
              ContextualTasksOnboardingBubbleView::Variant::kAskGoogle),
          GetBrowserParentWindow(browser_window_), show_debug_ui_border);

      if (bubble_widget_) {
        RefreshWebContentsObservations();
        active_variant_ =
            ContextualTasksOnboardingBubbleView::Variant::kAskGoogle;
        ask_google_session_impression_count_++;
        bubble_widget_observation_.Observe(bubble_widget_.get());
      }
    }
    return;
  }

  if (ShouldShowVariant(
          ContextualTasksOnboardingBubbleView::Variant::kOnboarding)) {
    bubble_widget_ = ContextualTasksOnboardingBubbleView::CreateAndShow(
        views::BubbleAnchor(anchor_element),
        ContextualTasksOnboardingBubbleView::Variant::kOnboarding,
        base::BindOnce(
            &ContextualTasksOnboardingTooltipController::OnAcceptPressed,
            weak_ptr_factory_.GetWeakPtr(),
            ContextualTasksOnboardingBubbleView::Variant::kOnboarding),
        base::BindRepeating(
            &ContextualTasksOnboardingTooltipController::OnLearnMorePressed,
            weak_ptr_factory_.GetWeakPtr(),
            ContextualTasksOnboardingBubbleView::Variant::kOnboarding),
        GetBrowserParentWindow(browser_window_), show_debug_ui_border);
    if (bubble_widget_) {
      RefreshWebContentsObservations();
      active_variant_ =
          ContextualTasksOnboardingBubbleView::Variant::kOnboarding;
      bubble_widget_observation_.Observe(bubble_widget_.get());
      impression_delay_timer_.Start(
          FROM_HERE,
          base::Milliseconds(
              GetContextualTasksOnboardingTooltipImpressionDelay()),
          base::BindOnce(
              &ContextualTasksOnboardingTooltipController::
                  OnImpressionTimerFired,
              weak_ptr_factory_.GetWeakPtr(),
              ContextualTasksOnboardingBubbleView::Variant::kOnboarding));
    }
  }
}

bool ContextualTasksOnboardingTooltipController::IsAskGoogleEntryPointEligible()
    const {
  const bool is_omnibox_entry_point =
      base::FeatureList::IsEnabled(omnibox::kWebUIOmniboxAskGAboutThisPage) &&
      (entry_point_ == omnibox::ChromeAimEntryPoint::
                           DESKTOP_CHROME_COBROWSE_OMNIBOX_TAB_SEARCH ||
       entry_point_ == omnibox::ChromeAimEntryPoint::
                           DESKTOP_CHROME_COBROWSE_OMNIBOX_ACTION ||
       entry_point_ ==
           omnibox::ChromeAimEntryPoint::
               DESKTOP_CHROME_COBROWSE_OMNIBOX_CONTEXTUAL_SUGGESTION ||
       entry_point_ == omnibox::ChromeAimEntryPoint::
                           DESKTOP_CHROME_COBROWSE_OMNIBOX_POPUP_BUTTON);

  const bool is_updated_entry_point =
      (AreContextualTasksUpdatedEntryPointsEnabled(profile_) ||
       IsLensOverlaySideDoorEnabled(profile_)) &&
      (entry_point_ == omnibox::ChromeAimEntryPoint::
                           DESKTOP_CHROME_PAGE_CONTEXT_MENU_ASK_GOOGLE ||
       entry_point_ ==
           omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_APP_MENU_ASK_GOOGLE ||
       entry_point_ == omnibox::ChromeAimEntryPoint::
                           DESKTOP_CHROME_CHROMNIENT_HOMEWORK_ACTION_CHIP);

  return is_omnibox_entry_point || is_updated_entry_point;
}

bool ContextualTasksOnboardingTooltipController::HasAutomaticActiveTab() const {
  if (has_automatic_active_tab_for_testing_.has_value()) {
    CHECK_IS_TEST();
    return *has_automatic_active_tab_for_testing_;
  }
  if (const contextual_search::ContextualSearchSessionHandle* session_handle =
          GetSessionHandle()) {
    return !session_handle->GetPendingDelayedTabIds().empty();
  }
  return false;
}

bool ContextualTasksOnboardingTooltipController::ShouldShowVariant(
    ContextualTasksOnboardingBubbleView::Variant variant) const {
  if (!IsContextualTasksRearchitectureEnabled() &&
      !IsContextualTasksSidePanelRearchitectureEnabled()) {
    return false;
  }
  if (!profile_ || !profile_->GetPrefs()) {
    return false;
  }
  PrefService* prefs = profile_->GetPrefs();
  bool bypass_cap =
      base::FeatureList::IsEnabled(kContextualTasksBypassDismissedCap);

  if (variant == ContextualTasksOnboardingBubbleView::Variant::kAskGoogle) {
    if (!IsAskGoogleEntryPointEligible()) {
      return false;
    }
    if (!bypass_cap &&
        prefs->GetInteger(kContextualTasksAskGTooltipDismissedCount) >=
            GetContextualTasksAskGTooltipDismissedCap()) {
      return false;
    }
    return ask_google_session_impression_count_ <
           GetContextualTasksAskGTooltipSessionImpressionCap();
  }

  if (!base::FeatureList::IsEnabled(kContextualTasksShowOnboardingTooltip) ||
      !HasAutomaticActiveTab()) {
    return false;
  }
  if (!bypass_cap &&
      prefs->GetInteger(kContextualTasksOnboardingTooltipDismissedCount) >=
          GetContextualTasksOnboardingTooltipDismissedCap()) {
    return false;
  }
  return onboarding_session_impression_count_ <
         GetContextualTasksShowOnboardingTooltipSessionImpressionCap();
}
// LINT.ThenChange(//chrome/browser/resources/contextual_tasks/app.ts:ContextualTasksTooltipLogic)

void ContextualTasksOnboardingTooltipController::OnAcceptPressed(
    ContextualTasksOnboardingBubbleView::Variant variant) {
  const bool impression_pending = impression_delay_timer_.IsRunning();
  impression_delay_timer_.Stop();
  active_variant_.reset();

  if (variant == ContextualTasksOnboardingBubbleView::Variant::kOnboarding) {
    // Accepting before the impression delay elapsed still counts as having
    // seen the tooltip, so that every Accepted follows a Shown.
    if (impression_pending) {
      base::RecordAction(
          base::UserMetricsAction("ContextualTasks.OnboardingTooltip.Shown"));
      base::UmaHistogramBoolean("ContextualTasks.OnboardingTooltip.Shown",
                                true);
    }
    base::RecordAction(
        base::UserMetricsAction("ContextualTasks.OnboardingTooltip.Accepted"));
    base::UmaHistogramBoolean("ContextualTasks.OnboardingTooltip.Accepted",
                              true);
  }

  if (profile_) {
    if (PrefService* prefs = profile_->GetPrefs()) {
      if (variant == ContextualTasksOnboardingBubbleView::Variant::kAskGoogle) {
        prefs->SetInteger(
            kContextualTasksAskGTooltipDismissedCount,
            prefs->GetInteger(kContextualTasksAskGTooltipDismissedCount) + 1);
      } else {
        prefs->SetInteger(
            kContextualTasksOnboardingTooltipDismissedCount,
            prefs->GetInteger(kContextualTasksOnboardingTooltipDismissedCount) +
                1);
        prefs->SetInteger(kContextualTasksSessionCountPostOnboarding, 0);
      }
    }

    if (variant == ContextualTasksOnboardingBubbleView::Variant::kOnboarding) {
      if (auto* tracker =
              feature_engagement::TrackerFactory::GetForBrowserContext(
                  profile_)) {
        tracker->NotifyEvent("contextual_tasks_onboarding_dismissed");
      }
    }
  }
}

void ContextualTasksOnboardingTooltipController::OnLearnMorePressed(
    ContextualTasksOnboardingBubbleView::Variant variant) {
  if (!browser_window_) {
    return;
  }
  GURL help_url(variant ==
                        ContextualTasksOnboardingBubbleView::Variant::kAskGoogle
                    ? GetContextualTasksTabHelpUrl()
                    : GetContextualTasksOnboardingTooltipHelpUrl());
  if (!help_url.is_valid()) {
    return;
  }
  if (auto* panel_controller =
          ContextualTasksPanelController::From(browser_window_)) {
    panel_controller->OpenUrlInNewTab(help_url);
    return;
  }
  browser_window_->OpenGURL(
      help_url, ui::mojom::WindowOpenDisposition::kNewForegroundTab);
}

void ContextualTasksOnboardingTooltipController::OnImpressionTimerFired(
    ContextualTasksOnboardingBubbleView::Variant variant) {
  if (variant == ContextualTasksOnboardingBubbleView::Variant::kOnboarding) {
    onboarding_session_impression_count_++;
    base::RecordAction(
        base::UserMetricsAction("ContextualTasks.OnboardingTooltip.Shown"));
    base::UmaHistogramBoolean("ContextualTasks.OnboardingTooltip.Shown", true);
  }
}

ui::ElementContext
ContextualTasksOnboardingTooltipController::GetElementContext() const {
  if (context_override_for_testing_) {
    CHECK_IS_TEST();
    return context_override_for_testing_;
  }
  if (!browser_window_) {
    return ui::ElementContext();
  }
  auto* browser_elements = BrowserElements::From(browser_window_);
  return browser_elements ? browser_elements->GetContext()
                          : ui::ElementContext();
}

contextual_search::ContextualSearchSessionHandle*
ContextualTasksOnboardingTooltipController::GetSessionHandle() {
  if (!browser_window_) {
    return nullptr;
  }
  auto* panel_controller =
      ContextualTasksPanelController::From(browser_window_);
  return panel_controller
             ? panel_controller->GetContextualSearchSessionHandleForPanel()
             : nullptr;
}

const contextual_search::ContextualSearchSessionHandle*
ContextualTasksOnboardingTooltipController::GetSessionHandle() const {
  if (!browser_window_) {
    return nullptr;
  }
  auto* panel_controller =
      ContextualTasksPanelController::From(browser_window_);
  return panel_controller
             ? panel_controller->GetContextualSearchSessionHandleForPanel()
             : nullptr;
}

}  // namespace contextual_tasks
