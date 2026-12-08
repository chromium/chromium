// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/permissions/chip/webui_permission_chip.h"

#include <optional>
#include <string>
#include <string_view>

#include "base/check.h"
#include "base/logging.h"
#include "base/notreached.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/passwords/ui_utils.h"
#include "chrome/browser/ui/views/location_bar/webui_location_bar.h"
#include "chrome/browser/ui/views/permissions/chip/permission_chip_view.h"
#include "chrome/browser/ui/webui/webui_toolbar/icon_table.h"
#include "ui/base/base_window.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/gfx/paint_vector_icon.h"
#include "ui/gfx/vector_icon_types.h"
#include "ui/views/widget/widget.h"

namespace {

// Returns the iconset name the WebUI chip renders for `icon`, e.g.
// "webui-toolbar-shared:videocam", or an empty string for no icon. The mapping
// lives in `webui_toolbar::IconTable` (see KnownIcons() in icon_table.cc).
// Only request types with request chip text
// (`PermissionRequest::GetRequestChipText(LOUD_REQUEST)`) can show a request
// chip; the others always use a prompt bubble. The chip's icons must map to the
// `webui-toolbar-shared` iconset, because the chip is also used by the
// contextual tasks toolbar, which doesn't load the `webui-toolbar` iconset.
std::string GetIconName(const gfx::VectorIcon& icon) {
  if (icon.is_empty()) {
    return std::string();
  }
  if (std::optional<std::string_view> name =
          webui_toolbar::IconTable::GetKnownIconsetName(icon)) {
    return std::string(*name);
  }
  // Ambient sign-in requests use `GooglePasswordManagerVectorIcon()`. In
  // branded builds that's the multicolor Google Password Manager logo, which
  // isn't in the public iconset, so use the monochrome password manager icon.
  // In other builds it's a key icon, which IconTable already maps.
  // TODO(crbug.com/582361456): In branded builds, map the Google Password
  // Manager logo to an internal iconset (like `internal-icons` in
  // webui_toolbar/internal/icons.ts) instead of the monochrome fallback.
  if (&icon == &GooglePasswordManagerVectorIcon()) {
    return "webui-toolbar-shared:password_manager";
  }
  // A new permission icon needs an entry in KnownIcons() and an SVG in
  // webui_toolbar_shared/icons.ts.
  DUMP_WILL_BE_NOTREACHED() << "No WebUI icon for " << icon.name;
  return std::string();
}

// TODO(crbug.com/502597958): This C++/Mojo type conversion code could be
// simplified with a `ToolbarUIService` mojom_traits file.
toolbar_ui_api::mojom::PermissionChipTheme GetMojoTheme(
    PermissionChipTheme theme) {
  switch (theme) {
    case PermissionChipTheme::kNormalVisibility:
      return toolbar_ui_api::mojom::PermissionChipTheme::kNormalVisibility;
    case PermissionChipTheme::kLowVisibility:
      return toolbar_ui_api::mojom::PermissionChipTheme::kLowVisibility;
    case PermissionChipTheme::kInUseActivityIndicator:
      return toolbar_ui_api::mojom::PermissionChipTheme::
          kInUseActivityIndicator;
    case PermissionChipTheme::kBlockedActivityIndicator:
      return toolbar_ui_api::mojom::PermissionChipTheme::
          kBlockedActivityIndicator;
    case PermissionChipTheme::kOnSystemBlockedActivityIndicator:
      return toolbar_ui_api::mojom::PermissionChipTheme::
          kOnSystemBlockedActivityIndicator;
  }
  NOTREACHED();
}

toolbar_ui_api::mojom::PermissionPromptStyle GetMojoPromptStyle(
    PermissionPromptStyle style) {
  switch (style) {
    case PermissionPromptStyle::kBubbleOnly:
      return toolbar_ui_api::mojom::PermissionPromptStyle::kBubbleOnly;
    case PermissionPromptStyle::kChip:
      return toolbar_ui_api::mojom::PermissionPromptStyle::kChip;
    case PermissionPromptStyle::kLocationBarRightIcon:
      return toolbar_ui_api::mojom::PermissionPromptStyle::
          kLocationBarRightIcon;
    case PermissionPromptStyle::kQuietChip:
      return toolbar_ui_api::mojom::PermissionPromptStyle::kQuietChip;
  }
  NOTREACHED();
}

toolbar_ui_api::mojom::PermissionAction GetMojoPermissionAction(
    std::optional<permissions::PermissionAction> action) {
  if (!action.has_value()) {
    return toolbar_ui_api::mojom::PermissionAction::kUnspecified;
  }
  switch (*action) {
    case permissions::PermissionAction::GRANTED:
      return toolbar_ui_api::mojom::PermissionAction::kGranted;
    case permissions::PermissionAction::DENIED:
      return toolbar_ui_api::mojom::PermissionAction::kDenied;
    case permissions::PermissionAction::DISMISSED:
      return toolbar_ui_api::mojom::PermissionAction::kDismissed;
    case permissions::PermissionAction::IGNORED:
      return toolbar_ui_api::mojom::PermissionAction::kIgnored;
    case permissions::PermissionAction::REVOKED:
      return toolbar_ui_api::mojom::PermissionAction::kRevoked;
    case permissions::PermissionAction::GRANTED_ONCE:
      return toolbar_ui_api::mojom::PermissionAction::kGrantedOnce;
  }
  NOTREACHED();
}

}  // namespace

WebUIPermissionChip::WebUIPermissionChip(LocationBar* location_bar,
                                         ui::ElementIdentifier element_id)
    : location_bar_(location_bar), element_id_(element_id) {
  CHECK(element_id_);
}

WebUIPermissionChip::~WebUIPermissionChip() = default;

void WebUIPermissionChip::SetVisible(bool visible) {
  if (is_visible_ == visible) {
    return;
  }
  ++state_token_;
  is_visible_ = visible;
  if (!is_visible_) {
    RunPendingAnchorCallback();
  }
  NotifyVisibilityChanged();
  UpdateState();
}

bool WebUIPermissionChip::GetVisible() const {
  return is_visible_;
}

std::u16string WebUIPermissionChip::GetTooltipText() const {
  return tooltip_;
}

void WebUIPermissionChip::SetChipIcon(const gfx::VectorIcon& icon) {
  icon_name_ = GetIconName(icon);
  UpdateState();
}

void WebUIPermissionChip::SetChipIcon(const gfx::VectorIcon* icon) {
  if (icon) {
    SetChipIcon(*icon);
  }
}

void WebUIPermissionChip::SetMessage(std::u16string message) {
  message_ = message;
  // Mirror Views' `LabelButton::SetTextInternal()`, which resets the accessible
  // name to the new text. A name set by `SetAccessibilityName()` only lasts
  // until the next message, so it can't go stale when the message changes or
  // the chip switches tabs.
  accessibility_name_ = message_;
  UpdateState();
}

void WebUIPermissionChip::SetTooltipText(const std::u16string& tooltip) {
  tooltip_ = tooltip;
  UpdateState();
}

void WebUIPermissionChip::SetTheme(PermissionChipTheme theme) {
  theme_ = theme;
  UpdateState();
}

void WebUIPermissionChip::SetUserDecision(
    std::optional<permissions::PermissionAction> user_decision) {
  user_decision_ = user_decision;
  UpdateState();
}

void WebUIPermissionChip::SetBlockedIconShowing(bool should_show_blocked_icon) {
  should_show_blocked_icon_ = should_show_blocked_icon;
  UpdateState();
}

void WebUIPermissionChip::SetPermissionPromptStyle(
    PermissionPromptStyle prompt_style) {
  prompt_style_ = prompt_style;
  UpdateState();
}

void WebUIPermissionChip::AnimateCollapse(base::TimeDelta duration) {
  // Mirror Native Views' gfx::SlideAnimation::BeginAnimating() behavior:
  // if the animation is already targeting this state, do nothing. This prevents
  // us from hanging indefinitely on `is_animating_` since the frontend won't
  // fire an IPC for a redundant DOM state.
  if (should_collapse_) {
    return;
  }
  should_collapse_ = true;
  UpdateState();
  // CSS transitions and Web Animations with a 0s duration often do not fire
  // transitionend or animationend events, so complete the collapse
  // synchronously.
  if (duration.is_zero()) {
    FinishAnimation(AnimationState::kCollapsed);
    return;
  }
  is_animating_ = true;
}

void WebUIPermissionChip::AnimateExpand(base::TimeDelta duration) {
  // Mirror Native Views' gfx::SlideAnimation::BeginAnimating() behavior:
  // if the animation is already targeting this state, do nothing. This prevents
  // us from hanging indefinitely on `is_animating_` since the frontend won't
  // fire an IPC for a redundant DOM state.
  if (!should_collapse_) {
    return;
  }
  is_fully_collapsed_ = false;
  should_collapse_ = false;
  UpdateState();
  // CSS transitions and Web Animations with a 0s duration often do not fire
  // transitionend or animationend events, so complete the expand synchronously.
  if (duration.is_zero()) {
    FinishAnimation(AnimationState::kExpanded);
    return;
  }
  is_animating_ = true;
}

void WebUIPermissionChip::AnimateToFit(base::TimeDelta duration) {
  AnimateExpand(duration);
}

void WebUIPermissionChip::ResetAnimation(AnimationState state) {
  ++state_token_;
  bool was_animating = is_animating_;
  is_animating_ = false;

  // Instantly snap the C++ backend to the requested state.
  is_fully_collapsed_ = (state == AnimationState::kCollapsed);

  // Synchronize the Mojo target state with the C++ backend state.
  // Note: This triggers a DOM update on the frontend. We must not rely on the
  // frontend's subsequent asynchronous IPC to notify observers because C++
  // callers (e.g., ChipController) expect ResetAnimation to be fully
  // synchronous. The `is_animating_ = false` assignment above acts as a
  // firewall, ensuring we safely drop the WebUI's late, redundant IPC.
  should_collapse_ = is_fully_collapsed_;

  // In Native Views, gfx::Animation::Reset() calls Stop(), which synchronously
  // fires AnimationEnded() if the animation was currently running. We must
  // mirror that synchronous callback here.
  if (was_animating) {
    if (is_fully_collapsed_) {
      observers_.Notify(&Observer::OnCollapseAnimationEnded);
    } else {
      observers_.Notify(&Observer::OnExpandAnimationEnded);
    }
  }

  UpdateState();
}

bool WebUIPermissionChip::IsFullyCollapsed() const {
  return is_fully_collapsed_;
}

bool WebUIPermissionChip::IsAnimating() const {
  return is_animating_;
}

void WebUIPermissionChip::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void WebUIPermissionChip::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

base::CallbackListSubscription WebUIPermissionChip::AddVisibilityCallback(
    base::RepeatingClosure callback) {
  return visibility_callbacks_.Add(std::move(callback));
}

void WebUIPermissionChip::SetAccessibilityIgnored(bool is_ignored) {
  // No-op for WebUI. When the chip is hidden in WebUI, it is given the
  // `visibility: hidden` CSS property, meaning it naturally drops out of the
  // accessibility tree without needing explicit aria-hidden flags.
}

void WebUIPermissionChip::SetAccessibilityName(const std::u16string& name) {
  accessibility_name_ = name;
  UpdateState();
}

void WebUIPermissionChip::AnnounceText(const std::u16string& text) {
  location_bar_->AnnounceAlert(text);
}

void WebUIPermissionChip::AnnounceAlert(const std::u16string& text) {
  location_bar_->AnnounceAlert(text);
}

bool WebUIPermissionChip::IsMouseHovered() const {
  return is_mouse_hovered_;
}

void WebUIPermissionChip::SetPressedCallback(
    base::RepeatingCallback<void(bool)> callback) {
  pressed_callback_ = std::move(callback);
}

views::BubbleAnchor WebUIPermissionChip::GetAnchor() {
  // 1. Anchor to the element registered for `element_id_` in the current
  // context. It may not be registered yet (WebUI registration is async), in
  // which case fall back below.
  if (ui::ElementContext context = location_bar_->GetElementContext()) {
    if (ui::TrackedElement* element =
            ui::ElementTracker::GetElementTracker()->GetFirstMatchingElement(
                element_id_, context)) {
      return views::BubbleAnchor(element);
    }
  }

  // 2. The WebUI element tracker registration happens asynchronously over Mojo.
  // If a permission is requested before the WebUI has finished registering the
  // chip element, fallback to the location bar container to prevent a crash.
  if (ui::TrackedElement* element = location_bar_->GetAnchorOrNull()) {
    return views::BubbleAnchor(element);
  }

  // 3. If this is a secondary surface (such as a side panel), return an empty
  // bubble anchor so the permission fails and closes instead of anchoring to
  // the main browser window.
  if (!location_bar_->ShouldFallbackToWindowContentsAnchor()) {
    return views::BubbleAnchor();
  }

  // 4. Fallback to the main window contents view if the location bar is also
  // not yet tracked.
  BrowserWindowInterface* browser = location_bar_->GetBrowser();
  if (!browser || !browser->GetWindow()) {
    return views::BubbleAnchor();
  }
  views::Widget* widget = views::Widget::GetWidgetForNativeWindow(
      browser->GetWindow()->GetNativeWindow());
  return widget ? views::BubbleAnchor(widget->GetContentsView())
                : views::BubbleAnchor();
}

void WebUIPermissionChip::WaitForAnchor(base::OnceClosure callback) {
  CHECK(!pending_anchor_callback_);
  // Look for the element in the same context `GetAnchor()` uses.
  const ui::ElementContext context = location_bar_->GetElementContext();

  // 1. If the element is already tracked, run the callback immediately and let
  // `GetAnchor()` pick the anchor.
  if (context &&
      ui::ElementTracker::GetElementTracker()->GetFirstMatchingElement(
          element_id_, context)) {
    std::move(callback).Run();
    return;
  }

  // 2. Otherwise, subscribe to the ElementTracker and wait for the element to
  // appear. The context may not be available yet (e.g. the WebUI hasn't
  // finished loading), so listen in all contexts and check the context once
  // the element is shown.
  pending_anchor_callback_ = std::move(callback);
  element_shown_subscription_ =
      ui::ElementTracker::GetElementTracker()
          ->AddElementShownInAnyContextCallback(
              element_id_,
              base::BindRepeating(&WebUIPermissionChip::OnAnchorElementShown,
                                  weak_factory_.GetWeakPtr()));
  anchor_fallback_timer_.Start(
      FROM_HERE, kAnchorFallbackTimeout,
      base::BindOnce(&WebUIPermissionChip::RunPendingAnchorCallback,
                     weak_factory_.GetWeakPtr()));
}

void WebUIPermissionChip::OnAnchorElementShown(ui::TrackedElement* element) {
  // Like `GetAnchor()`, only consider the element in the location bar's
  // context, so that e.g. a chip with the same ID in another window doesn't
  // count.
  if (element->context() != location_bar_->GetElementContext()) {
    return;
  }
  RunPendingAnchorCallback();
}

void WebUIPermissionChip::RunPendingAnchorCallback() {
  element_shown_subscription_ = {};
  anchor_fallback_timer_.Stop();
  if (pending_anchor_callback_) {
    std::move(pending_anchor_callback_).Run();
  }
}

void WebUIPermissionChip::SetBubbleOwner(BubbleOwnerDelegate* owner) {
  bubble_owner_ = owner;
}

void WebUIPermissionChip::ExecuteForTesting() {
  if (pressed_callback_) {
    pressed_callback_.Run(/*is_pointer_interaction=*/false);
  }
}

void WebUIPermissionChip::EndAnimationForTesting() {
  FinishAnimation(should_collapse_ ? AnimationState::kCollapsed
                                   : AnimationState::kExpanded);
}

void WebUIPermissionChip::FinishAnimation(AnimationState state) {
  is_animating_ = false;
  is_fully_collapsed_ = (state == AnimationState::kCollapsed);
  if (state == AnimationState::kExpanded) {
    // Do not announce the chip here. `ChipController` owns the decision of
    // whether the chip should be announced: the announcement is suppressed
    // when the prompt bubble starts open, because the bubble fires its own
    // `ax::mojom::Event::kAlert`. Announcing unconditionally here would make
    // screen readers speak the permission request twice. See
    // `ChipController::ShowPermissionUi()` and
    // `ChipController::AnnouncePermissionRequestForAccessibility()`.
    observers_.Notify(&Observer::OnExpandAnimationEnded);
  } else {
    observers_.Notify(&Observer::OnCollapseAnimationEnded);
  }
}

void WebUIPermissionChip::OnExpandAnimationEnded() {
  // Ignore blind IPCs sent by the WebUI frontend after a forced synchronous
  // snap triggered by ResetAnimation().
  if (!is_animating_) {
    return;
  }
  // Ignore stale IPCs if a new animation or reset was triggered before the
  // frontend finished processing the previous one.
  if (should_collapse_) {
    return;
  }
  FinishAnimation(AnimationState::kExpanded);
}

void WebUIPermissionChip::OnCollapseAnimationEnded() {
  // Ignore blind IPCs sent by the WebUI frontend after a forced synchronous
  // snap triggered by ResetAnimation().
  if (!is_animating_) {
    return;
  }
  // Ignore stale IPCs if a new animation or reset was triggered before the
  // frontend finished processing the previous one.
  if (!should_collapse_) {
    return;
  }
  FinishAnimation(AnimationState::kCollapsed);
}

void WebUIPermissionChip::OnMousePressed() {
  observers_.Notify(&Observer::OnMousePressed);
}

bool WebUIPermissionChip::OnClickedIfCurrent(bool is_pointer_interaction,
                                             uint32_t state_token) {
  // Drop stale clicks: the WebUI echoes the token it rendered with, so a
  // mismatch means the chip's backing model changed while the click IPC was
  // in flight (e.g. across a tab switch or same-tab navigation). See
  // crbug.com/557279024.
  if (state_token_ != state_token) {
    VLOG(1) << "Dropped stale chip click for " << element_id_
            << ": received token " << state_token << " != current token "
            << state_token_;
    return false;
  }
  if (pressed_callback_) {
    pressed_callback_.Run(is_pointer_interaction);
  }
  return true;
}

void WebUIPermissionChip::OnMouseEntered() {
  is_mouse_hovered_ = true;
  if (bubble_owner_ &&
      (bubble_owner_->IsBubbleShowing() || bubble_owner_->IsAnimating())) {
    return;
  }
  if (bubble_owner_) {
    bubble_owner_->RestartTimersOnMouseHover();
  }
}

void WebUIPermissionChip::OnMouseExited() {
  is_mouse_hovered_ = false;
}

void WebUIPermissionChip::OnFocusChanged(bool focused) {
  has_focus_ = focused;
}

toolbar_ui_api::mojom::PermissionChipStatePtr WebUIPermissionChip::GetState()
    const {
  auto state = toolbar_ui_api::mojom::PermissionChipState::New();
  state->is_visible = is_visible_;
  state->icon_name = icon_name_;
  state->message = message_;
  state->tooltip = tooltip_;
  state->theme = GetMojoTheme(theme_);
  state->user_decision = GetMojoPermissionAction(user_decision_);
  state->should_show_blocked_icon = should_show_blocked_icon_;
  state->prompt_style = GetMojoPromptStyle(prompt_style_);
  // In a declarative WebUI architecture, the Mojo state represents the target
  // state that triggers the browser's CSS animation engine. We serialize
  // `should_collapse_` (the target state) rather than `is_fully_collapsed_`
  // (the actual C++ state), because sending the target state is what commands
  // the frontend to begin its CSS transition.
  state->is_fully_collapsed = should_collapse_;
  state->accessibility_name = accessibility_name_;
  state->state_token = state_token_;
  return state;
}

void WebUIPermissionChip::NotifyVisibilityChanged() {
  observers_.Notify(&Observer::OnChipVisibilityChanged, is_visible_);
  visibility_callbacks_.Notify();
}

void WebUIPermissionChip::UpdateState() {
  location_bar_->OnChanged();
}

std::u16string WebUIPermissionChip::GetTextForTesting() const {
  return message_;
}

PermissionChipTheme WebUIPermissionChip::GetThemeForTesting() const {
  return theme_;
}

bool WebUIPermissionChip::GetIsRequestForTesting() const {
  switch (theme_) {
    case PermissionChipTheme::kNormalVisibility:
    case PermissionChipTheme::kLowVisibility:
      return true;
    case PermissionChipTheme::kBlockedActivityIndicator:
    case PermissionChipTheme::kOnSystemBlockedActivityIndicator:
    case PermissionChipTheme::kInUseActivityIndicator:
      return false;
  }
}
