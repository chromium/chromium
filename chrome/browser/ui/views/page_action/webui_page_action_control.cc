// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/page_action/webui_page_action_control.h"

#include <stdint.h>

#include <utility>
#include <variant>

#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/notreached.h"
#include "base/task/sequenced_task_runner.h"
#include "base/types/expected.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/page_action/action_ids.h"
#include "chrome/browser/ui/page_action/page_action_controller.h"
#include "chrome/browser/ui/page_action/page_action_model.h"
#include "chrome/browser/ui/page_action/page_action_properties_provider.h"
#include "chrome/browser/ui/page_action/page_action_triggers.h"
#include "chrome/browser/ui/side_panel/side_panel_action_callback.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/tabs/public/tab_features.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/page_action/anchored_message_view.h"
#include "chrome/browser/ui/views/page_action/page_action_view_util.h"
#include "chrome/browser/ui/views/page_action/webui_page_action_view.h"
#include "chrome/browser/ui/views/toolbar/webui_toolbar_web_view.h"
#include "chrome/browser/ui/webui/webui_toolbar/utils/toolbar_button_utils.h"
#include "chrome/grit/generated_resources.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "mojo/public/mojom/base/error.mojom.h"
#include "ui/actions/actions.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/color/color_id.h"
#include "ui/color/color_variant.h"
#include "ui/gfx/color_utils.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/widget/widget.h"

namespace page_actions {

using MojomPageActionId = toolbar_ui_api::mojom::PageActionId;

namespace {

using Code = mojo_base::mojom::Code;
using Error = mojo_base::mojom::Error;

// Applies `icon_color` to `image` if it is a vector icon; non-vector images
// (or a null `icon_color`, which only happens when no ColorProvider is
// available) are returned untouched.
ui::ImageModel ApplyIconColor(ui::ImageModel image,
                              std::optional<ui::ColorVariant> icon_color) {
  if (!icon_color.has_value() || !image.IsVectorIcon()) {
    return image;
  }
  const auto& vector_icon_model = image.GetVectorIcon();
  return ui::ImageModel::FromVectorIcon(
      *vector_icon_model.vector_icon(), *icon_color,
      vector_icon_model.icon_size(), vector_icon_model.badge_icon());
}

// Resolves the color applied to the page action's vector icons. Mirrors
// `PageActionView::UpdateIconImage()`, which always recolors vector icons
// (ignoring any color baked into the ActionItem's image) and uses the same
// color for both the primary icon and the trailing icon.
//
// Returns a logical `ui::ColorId` wherever possible so that the registered
// `ImageModel` is re-resolved against the current theme when
// `IconTable::OnThemeChanged()` re-rasterizes it; `GetState()` is not re-run
// on a same-tab theme change, so a baked-in `SkColor` would otherwise go stale.
// Only the blended `kCascadingAccent` color is physical, since it is derived
// from two theme colors.
ui::ColorVariant ResolveIconColor(
    const page_actions::PageActionModelInterface& model,
    const ui::ColorProvider& color_provider,
    bool is_anchored_message_visible) {
  switch (model.GetColorSource()) {
    case page_actions::PageActionColorSource::kCascadingAccent: {
      const SkColor default_color =
          color_provider.GetColor(ui::kColorFocusableBorderFocused);
      // Page actions are displayed on the toolbar, so `kColorToolbar` is used
      // as the background color for contrast calculations (matching what
      // `views::GetCascadingBackgroundColor()` resolves in native Views via
      // `ToolbarView`).
      const SkColor background_color = color_provider.GetColor(kColorToolbar);
      return color_utils::BlendForMinContrast(
                 default_color, background_color,
                 /*high_contrast_foreground=*/std::nullopt,
                 color_utils::kMinimumVisibleContrastRatio)
          .color;
    }
    case page_actions::PageActionColorSource::kForeground:
      // Mirrors `PageActionView::GetForegroundColor()`: an explicit foreground
      // color override takes precedence.
      if (const std::optional<ui::ColorId> override_fg_color_id =
              model.GetOverrideForegroundColorId();
          override_fg_color_id.has_value()) {
        return *override_fg_color_id;
      }
      // Otherwise, `IconLabelBubbleView::GetForegroundColor()` uses the tonal
      // color while painted on a solid background, which for `PageActionView`
      // (`PaintedOnSolidBackground()`) means the suggestion chip or the
      // anchored message bubble is showing.
      if (model.ShouldShowSuggestionChip() || is_anchored_message_visible) {
        return kColorOmniboxIconForegroundTonal;
      }
      // Finally, fall back to the surrounding location bar foreground color
      // (`LocationBarView::GetIconLabelBubbleSurroundingForegroundColor()`).
      return kColorOmniboxActionIcon;
  }
}

}  // namespace

// Instantiated per ActionId.
class WebUIPageActionControl::WebUIPageActionDelegate
    : public page_actions::PageActionController::Delegate,
      public page_actions::PageActionModelObserver,
      public page_actions::AnchoredMessageBubbleView::Delegate {
 public:
  WebUIPageActionDelegate(actions::ActionId action_id,
                          actions::ActionItem& action_item,
                          WebUIPageActionControl& owner)
      : action_id_(action_id), action_item_(action_item), owner_(owner) {}
  ~WebUIPageActionDelegate() override;

  // Updates the observed PageActionController (e.g. when the active tab
  // changes), resetting existing observations and any active anchored message.
  void SetController(page_actions::PageActionController* controller);
  void UpdateStateAndNotify();

  // page_actions::PageActionController::Delegate:
  void SetIsChipShowingChangedCallback(
      IsChipShowingChangedCallback callback) override {
    is_chip_showing_changed_callback_ = std::move(callback);
  }
  void SetImageAnimationStartedCallback(
      ImageAnimationStartedCallback callback) override {
    image_animation_started_callback_ = std::move(callback);
  }
  void SetAnchoredMessageCloseCallback(
      base::RepeatingClosure callback) override {
    anchored_message_close_callback_ = std::move(callback);
  }
  void SetAnchoredMessageExpandCallback(
      base::RepeatingClosure callback) override {
    anchored_message_expand_callback_ = std::move(callback);
  }
  void SetAnchoredMessageCollapseCallback(
      base::RepeatingClosure callback) override {
    anchored_message_collapse_callback_ = std::move(callback);
  }
  void SetAnchoredMessageDowngradeCallback(
      base::RepeatingClosure callback) override {
    anchored_message_downgrade_callback_ = std::move(callback);
  }
  void SetClickCallback(
      base::RepeatingCallback<void(page_actions::PageActionTrigger)> callback)
      override {
    click_callback_ = std::move(callback);
  }

  // page_actions::PageActionModelObserver:
  void OnPageActionModelChanged(
      const page_actions::PageActionModelInterface& model) override;
  void OnPageActionModelWillBeDeleted(
      const page_actions::PageActionModelInterface& model) override;

  // page_actions::AnchoredMessageBubbleView::Delegate:
  void AnchoredMessageChipClick() override;
  void CloseAnchoredMessage() override;
  void AnchoredMessageExpanded() override;
  void AnchoredMessageCollapsed() override;

  // Returns whether an anchored message bubble is currently visible for this
  // action. A message is not considered visible while it animates out.
  bool IsAnchoredMessageVisible() const {
    return anchored_message_ && !anchored_message_->is_closing();
  }

  // Returns the AnchoredMessageBubbleView (including while it animates out), or
  // nullptr if none exists. For testing.
  page_actions::AnchoredMessageBubbleView*
  GetAnchoredMessageForTesting()  // IN-TEST
      const {
    return anchored_message_;
  }

  // Returns the current mojo state for this page action to be sent to WebUI, or
  // nullptr if the action is not visible. When `commit_to_cache` is true,
  // updates `old_state_` to the returned state.
  toolbar_ui_api::mojom::PageActionStatePtr GetState(
      bool commit_to_cache = false);

  // Handles a user click on the page action from WebUI, triggering registered
  // click callbacks and invoking the underlying ActionItem.
  void NotifyClick(PageActionTrigger trigger);

  // Routes a suggestion chip visibility state change notification from WebUI to
  // the controller callback.
  void NotifyChipShowingChanged(bool is_showing);

  // Returns the currently observed PageActionModel, or nullptr if not
  // observing.
  const page_actions::PageActionModelInterface* GetObservedModel() const {
    return observation_.IsObserving() ? observation_.GetSource() : nullptr;
  }

  // Returns the active PageActionController for this delegate, or nullptr.
  page_actions::PageActionController* GetController() const {
    return controller_;
  }

 private:
  // Creates and displays the anchored message bubble for `model`. If the bubble
  // is already visible, updates its content in place. If it is animating out,
  // re-attaches the anchor, updates its content, and animates it back in once
  // the anchor is ready. If the anchor element is not yet rendered/tracked in
  // WebUI, registers an ElementTracker callback to defer bubble creation.
  void CreateAndShowAnchoredMessage(
      const page_actions::PageActionModelInterface& model);

  // Callback invoked by ElementTracker when the WebUI anchor element is
  // displayed, creating or re-anchoring the deferred anchored message bubble
  // and refreshing the pushed WebUI state.
  void OnElementShownForAnchoredMessage(ui::TrackedElement* element);

  // Callback invoked when the anchored message bubble widget is closed. Posts
  // tasks to destroy the widget and delegate asynchronously, notifies the
  // controller if the message was not already animating out, and refreshes
  // the pushed WebUI state.
  void OnAnchoredMessageWidgetClose(views::Widget::ClosedReason closed_reason);

  // Notifies the controller that the anchored message has closed if the model
  // still requests showing it.
  void NotifyControllerOfMessageClose();

  void CloseWidgetDeferred(base::WeakPtr<views::Widget> widget_to_close);

  // Recomputes `PageActionState` and anchored message ordering state, notifying
  // `owner_` if either changed.
  void RefreshStateAndNotify();

  // Clears cached icon handles and any active mojo state sent to WebUI,
  // notifying the owner if the state changed.
  void ResetCachedState();

  // Cancels any pending `ResetChipShowingOnHide()` task if one is scheduled.
  void CancelPendingChipReset();

  // Deferred callback that clears `PageActionModel::is_chip_showing_` after the
  // action hides, mirroring `PageActionView::NotifyIsChipShowingChange()` while
  // avoiding re-entrancy into `PageActionModel::NotifyChange()`.
  void ResetChipShowingOnHide();

  const actions::ActionId action_id_;
  // Safe because the ActionItem tree is owned by BrowserActions (via
  // BrowserWindowFeatures), which is owned by Browser. The delegate is owned
  // by WebUIPageActionControl -> WebUILocationBar -> WebUIToolbarWebView ->
  // ToolbarView -> BrowserView -> BrowserWindow, which is also owned by
  // Browser. Browser destructor destroys BrowserWindow (and thus this delegate)
  // before BrowserWindowFeatures (and thus the ActionItem tree), ensuring
  // action_item_ outlives this delegate.
  const raw_ref<actions::ActionItem> action_item_;
  // Safe because the owner WebUIPageActionControl owns this delegate (via
  // std::unique_ptr in `delegates_` map), so the owner must outlive this
  // delegate.
  const raw_ref<WebUIPageActionControl> owner_;

  // Pointer to the active tab's controller. Updated when the active tab
  // changes. The controller is owned by TabFeatures (which is owned by TabModel
  // which is owned by TabStripModel). We reset/update this pointer in
  // SetController(). If the model is deleted (e.g. tab closed), we reset this
  // to nullptr in OnPageActionModelWillBeDeleted().
  raw_ptr<page_actions::PageActionController> controller_ = nullptr;
  base::ScopedObservation<page_actions::PageActionModelInterface,
                          page_actions::PageActionModelObserver>
      observation_{this};
  base::CallbackListSubscription action_item_subscription_;

  // Callbacks registered by PageActionController via RegisterCallbacks() in
  // SetController(). These are not overridden individually in tests; tests
  // interact with WebUIPageActionControl via PageActionController or public
  // methods on WebUIPageActionControl.
  IsChipShowingChangedCallback is_chip_showing_changed_callback_ =
      base::DoNothing();
  ImageAnimationStartedCallback image_animation_started_callback_ =
      base::DoNothing();
  base::RepeatingClosure anchored_message_close_callback_ = base::DoNothing();
  base::RepeatingClosure anchored_message_expand_callback_ = base::DoNothing();
  base::RepeatingClosure anchored_message_collapse_callback_ =
      base::DoNothing();
  base::RepeatingClosure anchored_message_downgrade_callback_ =
      base::DoNothing();
  base::RepeatingCallback<void(page_actions::PageActionTrigger)>
      click_callback_ = base::DoNothing();

  // The last state sent to the WebUI. Null if the action was not visible.
  toolbar_ui_api::mojom::PageActionStatePtr old_state_;
  bool was_visible_ = false;
  bool was_chip_visible_ = false;
  bool was_anchored_message_showing_ = false;
  uint32_t visibility_token_ = 0;

  toolbar_ui_api::IconHandle cached_icon_;
  toolbar_ui_api::IconHandle cached_trailing_icon_;

  // The AnchoredMessageBubbleView is owned and destroyed by the
  // DialogClientView of `anchored_message_widget_`.
  raw_ptr<page_actions::AnchoredMessageBubbleView> anchored_message_ = nullptr;
  std::unique_ptr<views::Widget> anchored_message_widget_;
  base::CallbackListSubscription element_shown_subscription_;
  // Dedicated exclusively to `ResetChipShowingOnHide()`: `HasWeakPtrs()` tracks
  // whether a hide reset is pending, and invalidating it must not cancel
  // anchored-message callbacks bound to `weak_factory_`.
  base::WeakPtrFactory<WebUIPageActionDelegate> chip_reset_weak_factory_{this};
  base::WeakPtrFactory<WebUIPageActionDelegate> weak_factory_{this};
};

WebUIPageActionControl::WebUIPageActionDelegate::~WebUIPageActionDelegate() {
  if (anchored_message_widget_) {
    anchored_message_ = nullptr;
    anchored_message_widget_.reset();
  }
  element_shown_subscription_ = {};
  observation_.Reset();
}

void WebUIPageActionControl::WebUIPageActionDelegate::SetController(
    page_actions::PageActionController* controller) {
  const bool should_close_anchored_message =
      observation_.IsObserving() &&
      observation_.GetSource()->ShouldShowAnchoredMessage();
  const bool should_reset_outgoing_chip_showing =
      chip_reset_weak_factory_.HasWeakPtrs();
  CancelPendingChipReset();
  if (anchored_message_widget_) {
    anchored_message_ = nullptr;
    anchored_message_widget_.reset();
  }
  element_shown_subscription_ = {};
  observation_.Reset();
  action_item_subscription_ = {};
  // Reset the widget and model observation first so notifying the outgoing
  // controller does not re-enter `OnPageActionModelChanged()`.
  if (should_close_anchored_message) {
    CloseAnchoredMessage();
  }
  // If the outgoing controller had a pending hide reset, post it directly
  // against its callback (which holds a `WeakPtr` to the outgoing controller)
  // so switching away does not drop the reset or touch the incoming controller.
  if (should_reset_outgoing_chip_showing) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(is_chip_showing_changed_callback_,
                                  /*is_chip_showing=*/false));
  }
  controller_ = controller;
  was_visible_ = false;
  was_chip_visible_ = false;
  was_anchored_message_showing_ = false;

  if (controller_) {
    controller_->RegisterCallbacks(page_actions::PageActionPassKey(),
                                   action_id_, this);
    controller_->AddObserver(action_id_, observation_);
    action_item_subscription_ =
        controller_->CreateActionItemSubscription(&*action_item_);
    OnPageActionModelChanged(*observation_.GetSource());
  } else {
    is_chip_showing_changed_callback_ = base::DoNothing();
    image_animation_started_callback_ = base::DoNothing();
    anchored_message_close_callback_ = base::DoNothing();
    anchored_message_expand_callback_ = base::DoNothing();
    anchored_message_collapse_callback_ = base::DoNothing();
    anchored_message_downgrade_callback_ = base::DoNothing();
    click_callback_ = base::DoNothing();
    ResetCachedState();
  }
}

void WebUIPageActionControl::WebUIPageActionDelegate::ResetCachedState() {
  cached_icon_ = {};
  cached_trailing_icon_ = {};
  if (old_state_) {
    old_state_ = nullptr;
    owner_->NotifyPageActionStateChanged();
  }
}

void WebUIPageActionControl::WebUIPageActionDelegate::UpdateStateAndNotify() {
  if (observation_.IsObserving()) {
    OnPageActionModelChanged(*observation_.GetSource());
  }
}

void WebUIPageActionControl::WebUIPageActionDelegate::OnPageActionModelChanged(
    const page_actions::PageActionModelInterface& model) {
  CHECK_EQ(&model, GetObservedModel());
  const bool visible = model.GetVisible();
  if (was_visible_ && !visible) {
    ++visibility_token_;
  }
  was_visible_ = visible;
  const bool is_chip_visible = visible && model.ShouldShowSuggestionChip();

  if (model.GetShouldAnnounceChip() && !was_chip_visible_ && is_chip_visible) {
    owner_->AnnounceAlert(model.GetText());
  }
  was_chip_visible_ = is_chip_visible;

  const bool should_show_anchored_message =
      visible && model.ShouldShowAnchoredMessage();
  if (should_show_anchored_message) {
    CreateAndShowAnchoredMessage(model);
  } else {
    element_shown_subscription_ = {};
    // Animate out before computing state so `IsAnchoredMessageVisible()`
    // reflects `is_closing()` when notifying `owner_` to re-order icons.
    if (IsAnchoredMessageVisible()) {
      anchored_message_->AnimateOut();
      NotifyControllerOfMessageClose();
    } else if (was_anchored_message_showing_) {
      NotifyControllerOfMessageClose();
    }
  }

  RefreshStateAndNotify();

  if (!visible) {
    if (model.IsChipShowing() && !chip_reset_weak_factory_.HasWeakPtrs()) {
      // Defer to avoid re-entrancy into `PageActionModel::NotifyChange()`,
      // mirroring `PageActionView::NotifyIsChipShowingChange()`. Post after
      // `RefreshStateAndNotify()` so any queued WebUI state push hiding the
      // icon runs ahead of the reset.
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(&WebUIPageActionDelegate::ResetChipShowingOnHide,
                         chip_reset_weak_factory_.GetWeakPtr()));
    }
  } else if (model.ShouldShowSuggestionChip()) {
    // The action became visible again with a suggestion chip before the
    // deferred hide reset ran. `WebUIToolbarWebView` may coalesce the transient
    // hide in its pending state push so `<page-action-icon>` never unmounts,
    // so cancel the pending reset rather than clobbering the visible chip
    // state.
    CancelPendingChipReset();
  }
}

void WebUIPageActionControl::WebUIPageActionDelegate::CancelPendingChipReset() {
  if (chip_reset_weak_factory_.HasWeakPtrs()) {
    chip_reset_weak_factory_.InvalidateWeakPtrs();
  }
}

void WebUIPageActionControl::WebUIPageActionDelegate::ResetChipShowingOnHide() {
  // Clear `HasWeakPtrs()` before invoking the callback, since the executing
  // `OnceCallback` still holds its `WeakPtr` alive and re-entrant observers may
  // inspect `HasWeakPtrs()`.
  CancelPendingChipReset();
  CHECK(observation_.IsObserving());
  const PageActionModelInterface* model = observation_.GetSource();
  // Also reset if the action hid, collapsed its chip, and re-showed in the same
  // task before this callback ran.
  if ((!model->GetVisible() || !model->ShouldShowSuggestionChip()) &&
      model->IsChipShowing()) {
    is_chip_showing_changed_callback_.Run(/*is_chip_showing=*/false);
  }
}

void WebUIPageActionControl::WebUIPageActionDelegate::RefreshStateAndNotify() {
  const auto* model = GetObservedModel();
  const bool visible = model && model->GetVisible();
  const bool should_show_anchored_message =
      visible && model->ShouldShowAnchoredMessage();
  const bool anchored_message_changed =
      (was_anchored_message_showing_ != should_show_anchored_message);
  was_anchored_message_showing_ = should_show_anchored_message;

  // Only check for navigation URL changes if this action is currently visible
  // or was previously visible. Actions that remain invisible have no WebUI
  // icon element and cannot trigger spurious icon animations.
  if (visible || old_state_) {
    owner_->MaybeAdvanceTabSwitchTokenForActiveTab();
  }

  toolbar_ui_api::mojom::PageActionStatePtr new_state = GetState();

  // An anchored message change alters the relative ordering of page action
  // icons in GetPageActionStates(), even when `IsAnchoredMessageVisible()` is
  // still false (for example, while waiting for the WebUI anchor element to be
  // tracked). Therefore, also notify the owner when `anchored_message_changed`
  // flips to re-order icons.
  if (!old_state_.Equals(new_state) || anchored_message_changed) {
    old_state_ = std::move(new_state);
    owner_->NotifyPageActionStateChanged();
  }
}

void WebUIPageActionControl::WebUIPageActionDelegate::
    OnPageActionModelWillBeDeleted(
        const page_actions::PageActionModelInterface& model) {
  CancelPendingChipReset();
  anchored_message_ = nullptr;
  anchored_message_widget_.reset();
  element_shown_subscription_ = {};
  observation_.Reset();
  action_item_subscription_ = {};
  controller_ = nullptr;
  was_visible_ = false;
  was_chip_visible_ = false;
  was_anchored_message_showing_ = false;
  ResetCachedState();
}

toolbar_ui_api::mojom::PageActionStatePtr
WebUIPageActionControl::WebUIPageActionDelegate::GetState(
    bool commit_to_cache) {
  if (!observation_.IsObserving()) {
    if (commit_to_cache) {
      old_state_ = nullptr;
    }
    return nullptr;
  }
  const auto* model = observation_.GetSource();
  if (!model->GetVisible()) {
    if (commit_to_cache) {
      old_state_ = nullptr;
    }
    return nullptr;
  }

  const bool is_anchored_message_visible = IsAnchoredMessageVisible();

  auto state = toolbar_ui_api::mojom::PageActionState::New();
  state->page_action_id =
      webui_toolbar::ActionIdToMojomPageActionId(action_id_);
  state->accessible_name = model->GetAccessibleName();
  state->tooltip_text = model->GetTooltipText();
  if (model->ShouldShowAnchoredMessage() && !state->tooltip_text.empty()) {
    state->tooltip_text = l10n_util::GetStringFUTF16(
        IDS_PAGE_ACTION_ANCHORED_MESSAGE_SHOWING, state->tooltip_text);
  }
  ui::ImageModel image_model = model->GetImage();

  // `view` may be null in unit tests.
  auto* view = owner_->webui_delegate_->GetView();
  const ui::ColorProvider* color_provider =
      view ? view->GetColorProvider() : nullptr;

  std::optional<ui::ColorVariant> icon_color;
  if (color_provider) {
    icon_color =
        ResolveIconColor(*model, *color_provider, is_anchored_message_visible);
  }

  image_model = ApplyIconColor(std::move(image_model), icon_color);
  state->icon = cached_icon_ =
      owner_->webui_delegate_->GetIconTable().RegisterImageModelTryReuse(
          image_model, cached_icon_);
  state->text = model->GetText();
  state->should_show_chip = model->ShouldShowSuggestionChip();
  state->should_animate_chip_in = model->GetShouldAnimateChipIn();
  state->should_animate_chip_out = model->GetShouldAnimateChipOut();

  if (color_provider) {
    if (const std::optional<ui::ColorId> override_bg_color_id =
            model->GetOverrideBackgroundColorId();
        override_bg_color_id.has_value()) {
      state->background_color_override =
          color_provider->GetColor(*override_bg_color_id);
    }
    if (const std::optional<ui::ColorId> override_fg_color_id =
            model->GetOverrideForegroundColorId();
        override_fg_color_id.has_value()) {
      state->foreground_color_override =
          color_provider->GetColor(*override_fg_color_id);
    }
  }
  std::string identifier_name;
  page_actions::PageActionPropertiesProvider provider;
  if (provider.Contains(action_id_)) {
    ui::ElementIdentifier element_id =
        provider.GetProperties(action_id_).element_identifier;
    if (element_id) {
      identifier_name = element_id.GetName();
    }
  }
  state->identifier = tracked_element::mojom::TrackedElementIdentifier::New(
      std::move(identifier_name),
      /*secondary_identifier=*/std::string());
  state->is_active = model->GetActionActive();

  // Pass the current tab switch and per-action visibility tokens to the WebUI
  // so it can detect tab switches or hidden->visible re-appearances, suppress
  // stale animations, and synchronize chip state.
  state->tab_switch_token = owner_->tab_switch_token_;
  state->visibility_token = visibility_token_;

  switch (model->GetAnimationStyle()) {
    case page_actions::PageActionAnimationStyle::kStandard:
      state->animation_style =
          toolbar_ui_api::mojom::PageActionAnimationStyle::kStandard;
      break;
    case page_actions::PageActionAnimationStyle::kSlideAndCrossfade:
      state->animation_style =
          toolbar_ui_api::mojom::PageActionAnimationStyle::kSlideAndCrossfade;
      break;
  }

  state->show_trailing_icon = model->GetShowTrailingIcon();
  state->is_anchored_message_visible = is_anchored_message_visible;

  if (model->GetTrailingImage().has_value()) {
    state->trailing_icon = cached_trailing_icon_ =
        owner_->webui_delegate_->GetIconTable().RegisterImageModelTryReuse(
            ApplyIconColor(*model->GetTrailingImage(), icon_color),
            cached_trailing_icon_);
  } else {
    state->trailing_icon = std::nullopt;
    cached_trailing_icon_ = {};
  }
  if (commit_to_cache && controller_ == owner_->active_controller_) {
    old_state_ = state.Clone();
  }
  return state;
}

void WebUIPageActionControl::WebUIPageActionDelegate::NotifyClick(
    PageActionTrigger trigger) {
  // Ignore clicks received during shutdown.
  if (!observation_.IsObserving() || !observation_.GetSource()->GetVisible()) {
    return;
  }

  if (IsAnchoredMessageVisible() ||
      observation_.GetSource()->ShouldShowAnchoredMessage()) {
    anchored_message_downgrade_callback_.Run();
    return;
  }

  click_callback_.Run(trigger);

  auto builder =
      actions::ActionInvocationContext::Builder()
          .SetProperty(page_actions::kPageActionTriggerKey, trigger)
          .SetProperty(page_actions::kPageActionEntryPointKey,
                       page_actions::PageActionEntryPoint::kSuggestionChip);
  if (auto side_panel_trigger =
          GetSidePanelOpenTriggerForPageAction(action_item_->GetActionId())) {
    builder = std::move(builder).SetProperty(kSidePanelOpenTriggerKey,
                                             *side_panel_trigger);
  }
  action_item_->InvokeAction(std::move(builder).Build());
}

void WebUIPageActionControl::WebUIPageActionDelegate::NotifyChipShowingChanged(
    bool is_showing) {
  if (!observation_.IsObserving()) {
    return;
  }
  const PageActionModelInterface* model = observation_.GetSource();
  // Ignore late in-flight Mojo notifications claiming the chip is showing after
  // the action has already hidden or no longer requests a suggestion chip.
  if (is_showing &&
      (!model->GetVisible() || !model->ShouldShowSuggestionChip())) {
    return;
  }
  CancelPendingChipReset();
  is_chip_showing_changed_callback_.Run(is_showing);
}

void WebUIPageActionControl::WebUIPageActionDelegate::
    AnchoredMessageChipClick() {
  click_callback_.Run(page_actions::PageActionTrigger::kMouse);
  auto builder =
      actions::ActionInvocationContext::Builder()
          .SetProperty(page_actions::kPageActionTriggerKey,
                       page_actions::PageActionTrigger::kMouse)
          .SetProperty(page_actions::kPageActionEntryPointKey,
                       page_actions::PageActionEntryPoint::kAnchoredMessage);
  if (auto side_panel_trigger =
          GetSidePanelOpenTriggerForPageAction(action_item_->GetActionId())) {
    builder = std::move(builder).SetProperty(kSidePanelOpenTriggerKey,
                                             *side_panel_trigger);
  }
  action_item_->InvokeAction(std::move(builder).Build());
  anchored_message_close_callback_.Run();
}

void WebUIPageActionControl::WebUIPageActionDelegate::CloseAnchoredMessage() {
  anchored_message_close_callback_.Run();
}

void WebUIPageActionControl::WebUIPageActionDelegate::
    AnchoredMessageExpanded() {
  anchored_message_expand_callback_.Run();
}

void WebUIPageActionControl::WebUIPageActionDelegate::
    AnchoredMessageCollapsed() {
  anchored_message_collapse_callback_.Run();
}

void WebUIPageActionControl::WebUIPageActionDelegate::
    CreateAndShowAnchoredMessage(
        const page_actions::PageActionModelInterface& model) {
  if (anchored_message_ && !anchored_message_->is_closing()) {
    anchored_message_->UpdateContent(model);
    return;
  }

  BrowserWindowInterface* browser = owner_->GetBrowser();
  if (!browser) {
    return;
  }

  const ui::ElementIdentifier anchor_element_id =
      page_actions::PageActionPropertiesProvider()
          .GetProperties(action_id_)
          .element_identifier;
  CHECK(anchor_element_id);

  views::BubbleAnchor anchor(
      BrowserElements::From(browser)->GetElement(anchor_element_id));
  if (anchor.IsNull()) {
    // In WebUI toolbar, the UI renders asynchronously in the WebContents, so
    // the anchor element (e.g. the toolbar-chip-button) may not have been
    // painted or registered with ElementTracker yet when the anchored message
    // is requested. In that case, subscribe to ElementTracker to wait for the
    // element to be shown before creating and anchoring the bubble.
    element_shown_subscription_ =
        ui::ElementTracker::GetElementTracker()->AddElementShownCallback(
            anchor_element_id, BrowserElements::From(browser)->GetContext(),
            base::BindRepeating(
                &WebUIPageActionControl::WebUIPageActionDelegate::
                    OnElementShownForAnchoredMessage,
                weak_factory_.GetWeakPtr()));
    return;
  }

  // Reverse a closing bubble's exit animation. If `anchor` was null, the early
  // return above defers this until OnElementShownForAnchoredMessage().
  if (anchored_message_) {
    anchored_message_->SetAnchor(anchor);
    anchored_message_->UpdateContent(model);
    anchored_message_->AnimateIn();
    return;
  }

  auto message_delegate =
      std::make_unique<page_actions::AnchoredMessageBubbleView>(anchor, model,
                                                                *this);
  anchored_message_ = message_delegate.get();

  // AnchoredMessageBubbleView inherits from both BubbleDialogDelegate and View,
  // returning `this` from `GetContentsView()`. During CreateBubble's Widget
  // initialization, DialogClientView adds the contents view to the View
  // hierarchy (via ClientView::ViewHierarchyChanged -> AddChildViewAt), taking
  // ownership of the View. When the Widget is destroyed, DialogClientView is
  // destroyed and deletes its child contents view (the
  // AnchoredMessageBubbleView instance). Therefore, releasing
  // `message_delegate` here does not leak memory.
  anchored_message_widget_ = views::BubbleDialogDelegate::CreateBubble(
      message_delegate.release(),
      base::BindOnce(&WebUIPageActionControl::WebUIPageActionDelegate::
                         OnAnchoredMessageWidgetClose,
                     weak_factory_.GetWeakPtr()));

  if (anchored_message_widget_) {
    anchored_message_->AnimateIn();
  } else {
    anchored_message_ = nullptr;
  }
}

void WebUIPageActionControl::WebUIPageActionDelegate::
    OnElementShownForAnchoredMessage(ui::TrackedElement* element) {
  element_shown_subscription_ = {};
  if (observation_.IsObserving() &&
      observation_.GetSource()->ShouldShowAnchoredMessage() &&
      observation_.GetSource()->GetVisible()) {
    CreateAndShowAnchoredMessage(*observation_.GetSource());
    RefreshStateAndNotify();
  }
}

void WebUIPageActionControl::WebUIPageActionDelegate::
    OnAnchoredMessageWidgetClose(views::Widget::ClosedReason closed_reason) {
  if (!anchored_message_) {
    return;
  }
  CHECK(anchored_message_widget_);
  const bool already_closing = anchored_message_->is_closing();
  anchored_message_ = nullptr;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(
          &WebUIPageActionControl::WebUIPageActionDelegate::CloseWidgetDeferred,
          weak_factory_.GetWeakPtr(), anchored_message_widget_->GetWeakPtr()));

  if (!already_closing) {
    NotifyControllerOfMessageClose();
    RefreshStateAndNotify();
  }
}

void WebUIPageActionControl::WebUIPageActionDelegate::
    NotifyControllerOfMessageClose() {
  if (observation_.IsObserving() &&
      observation_.GetSource()->ShouldShowAnchoredMessage()) {
    CloseAnchoredMessage();
  }
}

void WebUIPageActionControl::WebUIPageActionDelegate::CloseWidgetDeferred(
    base::WeakPtr<views::Widget> widget_to_close) {
  if (anchored_message_widget_ &&
      anchored_message_widget_.get() == widget_to_close.get()) {
    anchored_message_widget_.reset();
  }
}

WebUIPageActionControl::WebUIPageActionControl(
    actions::ActionItem* root_action_item)
    : root_action_item_(root_action_item) {
  for (actions::ActionId action_id : page_actions::kActionIds) {
    actions::ActionItem* action_item = nullptr;
    if (root_action_item) {
      action_item =
          actions::ActionManager::Get().FindAction(action_id, root_action_item);
    }
    if (action_item) {
      delegates_[action_id] = std::make_unique<WebUIPageActionDelegate>(
          action_id, *action_item, *this);
      views_[action_id] =
          std::make_unique<WebUIPageActionView>(action_id, *this);
    }
  }
}

WebUIPageActionControl::~WebUIPageActionControl() = default;

void WebUIPageActionControl::Init(WebUIToolbarControlDelegate* webui_delegate) {
  webui_delegate_ = webui_delegate;
}

PageActionViewInterface* WebUIPageActionControl::GetPageActionViewInterface(
    actions::ActionId action_id) {
  auto it = views_.find(action_id);
  if (it != views_.end()) {
    return it->second.get();
  }
  return nullptr;
}

BrowserWindowInterface* WebUIPageActionControl::GetBrowser() {
  return webui_delegate_ ? webui_delegate_->GetBrowser() : nullptr;
}

const page_actions::PageActionModelInterface*
WebUIPageActionControl::GetObservedModel(actions::ActionId action_id) const {
  auto it = delegates_.find(action_id);
  if (it != delegates_.end()) {
    return it->second->GetObservedModel();
  }
  return nullptr;
}

page_actions::PageActionController* WebUIPageActionControl::GetController(
    actions::ActionId action_id) {
  auto it = delegates_.find(action_id);
  if (it != delegates_.end()) {
    return it->second->GetController();
  }
  return nullptr;
}

void WebUIPageActionControl::UpdateController(
    content::WebContents* web_contents) {
  tabs::TabInterface* tab =
      web_contents ? tabs::TabInterface::MaybeGetFromContents(web_contents)
                   : nullptr;
  page_actions::PageActionController* new_controller =
      tab ? page_actions::PageActionController::From(tab) : nullptr;

  const bool tab_changed = active_controller_ != new_controller;

  if (tab_changed) {
    active_controller_subscription_ = {};
    active_controller_ = new_controller;
    active_tab_ = active_controller_ ? tab : nullptr;

    if (active_controller_) {
      active_controller_subscription_ =
          active_controller_->RegisterOnWillDestroyCallback(
              base::BindOnce(&WebUIPageActionControl::OnControllerDestroying,
                             base::Unretained(this)));
    }

    // Increment the tab switch token to signal to the WebUI that the
    // active tab has changed. This allows the WebUI to suppress transition
    // icon animations and update chip states immediately on tab switches.
    ++tab_switch_token_;
    last_visible_url_spec_ =
        web_contents ? web_contents->GetVisibleURL().spec() : std::string();
    last_committed_url_spec_ = web_contents
                                   ? web_contents->GetLastCommittedURL().spec()
                                   : std::string();

    // Only re-initialize delegates if the tab (and controller) actually
    // changed.
    for (auto& [action_id, delegate] : delegates_) {
      delegate->SetController(active_controller_);
    }
    return;
  }

  // Same-tab navigation: increment the tab switch token and notify WebUI
  // immediately when either the visible or committed URL changes so page-load
  // icon animations are suppressed while subsequent in-page user interactions
  // (e.g. starring/unstarring via the bubble) can animate.
  if (web_contents && MaybeAdvanceTabSwitchTokenForUrlChange(*web_contents)) {
    for (auto& [action_id, delegate] : delegates_) {
      delegate->UpdateStateAndNotify();
    }
  }
}

void WebUIPageActionControl::SetShouldHidePageActions(
    bool should_hide_page_actions) {
  if (active_controller_) {
    active_controller_->SetShouldHidePageActions(should_hide_page_actions);
  }
}

void WebUIPageActionControl::OnThemeChanged() {
  // `UpdateStateAndNotify()` diffs against the last pushed state, so only page
  // actions whose resolved colors actually changed notify the WebUI.
  for (auto& [action_id, delegate] : delegates_) {
    delegate->UpdateStateAndNotify();
  }
}

std::vector<toolbar_ui_api::mojom::PageActionStatePtr>
WebUIPageActionControl::GetPageActionStates(bool commit_to_cache) {
  // Three possible states of page actions: anchored message, chip, icon.
  // There can be multiple chips and/or icons, but at most one anchored message.
  // We place the anchored message action (if any) first, followed by chips in
  // initial-order, then all other icons in initial-order. This matches the
  // behavior of PageActionContainerView::NormalizePageActionViewOrder().
  toolbar_ui_api::mojom::PageActionStatePtr anchored_message_state;
  std::vector<toolbar_ui_api::mojom::PageActionStatePtr> chip_states;
  std::vector<toolbar_ui_api::mojom::PageActionStatePtr> icon_states;

  for (actions::ActionId action_id : page_actions::kActionIds) {
    auto it = delegates_.find(action_id);
    if (it != delegates_.end()) {
      auto state = it->second->GetState(commit_to_cache);
      if (state) {
        if (it->second->IsAnchoredMessageVisible() ||
            (it->second->GetObservedModel() &&
             it->second->GetObservedModel()->ShouldShowAnchoredMessage())) {
          CHECK(!anchored_message_state);
          anchored_message_state = std::move(state);
        } else if (state->should_show_chip) {
          chip_states.push_back(std::move(state));
        } else {
          icon_states.push_back(std::move(state));
        }
      }
    }
  }

  std::vector<toolbar_ui_api::mojom::PageActionStatePtr> states;
  states.reserve((anchored_message_state ? 1 : 0) + chip_states.size() +
                 icon_states.size());
  if (anchored_message_state) {
    states.push_back(std::move(anchored_message_state));
  }
  for (auto& s : chip_states) {
    states.push_back(std::move(s));
  }
  for (auto& s : icon_states) {
    states.push_back(std::move(s));
  }
  return states;
}

void WebUIPageActionControl::OnPageActionClick(
    toolbar_ui_api::mojom::PageActionId action_id,
    PageActionTrigger trigger,
    toolbar_ui_api::mojom::ToolbarUIService::OnPageActionClickCallback
        callback) {
  auto it =
      delegates_.find(webui_toolbar::MojomPageActionIdToActionId(action_id));
  if (it == delegates_.end()) {
    std::move(callback).Run(base::unexpected(
        Error::New(Code::kInvalidArgument, "Invalid PageActionId")));
    return;
  }

  it->second->NotifyClick(trigger);
  std::move(callback).Run(std::monostate());
}

void WebUIPageActionControl::OnPageActionChipShowingChanged(
    toolbar_ui_api::mojom::PageActionId action_id,
    bool is_showing,
    toolbar_ui_api::mojom::ToolbarUIService::
        OnPageActionChipShowingChangedCallback callback) {
  auto it =
      delegates_.find(webui_toolbar::MojomPageActionIdToActionId(action_id));
  if (it == delegates_.end()) {
    std::move(callback).Run(base::unexpected(
        Error::New(Code::kInvalidArgument, "Invalid PageActionId")));
    return;
  }

  it->second->NotifyChipShowingChanged(is_showing);
  std::move(callback).Run(std::monostate());
}

bool WebUIPageActionControl::IsAnchoredMessageShowing(
    actions::ActionId action_id) const {
  auto it = delegates_.find(action_id);
  if (it != delegates_.end()) {
    return it->second->IsAnchoredMessageVisible();
  }
  return false;
}

page_actions::AnchoredMessageBubbleView*
WebUIPageActionControl::GetAnchoredMessageForTesting(  // IN-TEST
    actions::ActionId action_id) {
  auto it = delegates_.find(action_id);
  if (it != delegates_.end()) {
    return it->second->GetAnchoredMessageForTesting();  // IN-TEST
  }
  return nullptr;
}

void WebUIPageActionControl::NotifyPageActionStateChanged() {
  if (webui_delegate_) {
    webui_delegate_->OnPageActionChanged(
        GetPageActionStates(/*commit_to_cache=*/true));
  }
}

void WebUIPageActionControl::AnnounceAlert(const std::u16string& announcement) {
  if (webui_delegate_) {
    webui_delegate_->AnnounceAlert(announcement);
  }
}

void WebUIPageActionControl::OnControllerDestroying(
    page_actions::PageActionController& controller) {
  CHECK_EQ(active_controller_, &controller);
  UpdateController(nullptr);
}

bool WebUIPageActionControl::MaybeAdvanceTabSwitchTokenForUrlChange(
    content::WebContents& web_contents) {
  const std::string& visible_url = web_contents.GetVisibleURL().spec();
  const std::string& committed_url = web_contents.GetLastCommittedURL().spec();
  if (visible_url == last_visible_url_spec_ &&
      committed_url == last_committed_url_spec_) {
    return false;
  }
  last_visible_url_spec_ = visible_url;
  last_committed_url_spec_ = committed_url;
  ++tab_switch_token_;
  return true;
}

void WebUIPageActionControl::MaybeAdvanceTabSwitchTokenForActiveTab() {
  if (content::WebContents* web_contents =
          active_tab_ ? active_tab_->GetContents() : nullptr) {
    MaybeAdvanceTabSwitchTokenForUrlChange(*web_contents);
  }
}

}  // namespace page_actions
