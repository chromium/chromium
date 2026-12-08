// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_PERMISSIONS_CHIP_WEBUI_PERMISSION_CHIP_H_
#define CHROME_BROWSER_UI_VIEWS_PERMISSIONS_CHIP_WEBUI_PERMISSION_CHIP_H_

#include <optional>
#include <string>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "chrome/browser/ui/views/permissions/chip/permission_chip_interface.h"
#include "chrome/browser/ui/views/permissions/chip/permission_chip_theme.h"
#include "chrome/browser/ui/views/permissions/permission_prompt_style.h"
#include "components/browser_apis/ui_controllers/toolbar/toolbar_ui_api_data_model.mojom.h"
#include "components/permissions/permission_actions_history.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/gfx/vector_icon_types.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"

class LocationBar;

class WebUIPermissionChip : public PermissionChipInterface {
 public:
  // `element_id` identifies the tracked WebUI element the permission bubble
  // anchors to. It must be valid.
  WebUIPermissionChip(LocationBar* location_bar,
                      ui::ElementIdentifier element_id);
  ~WebUIPermissionChip() override;

  // PermissionChipInterface:
  void SetVisible(bool visible) override;
  bool GetVisible() const override;
  PermissionChipTheme GetThemeForTesting() const override;
  std::u16string GetTooltipText() const override;
  std::u16string GetTextForTesting() const override;
  bool GetIsRequestForTesting() const override;
  void SetChipIcon(const gfx::VectorIcon& icon) override;
  void SetChipIcon(const gfx::VectorIcon* icon) override;
  void SetMessage(std::u16string message) override;
  void SetTooltipText(const std::u16string& tooltip) override;
  void SetTheme(PermissionChipTheme theme) override;
  void SetUserDecision(
      std::optional<permissions::PermissionAction> user_decision) override;
  void SetBlockedIconShowing(bool should_show_blocked_icon) override;
  void SetPermissionPromptStyle(PermissionPromptStyle prompt_style) override;
  void AnimateCollapse(base::TimeDelta duration) override;
  void AnimateExpand(base::TimeDelta duration) override;
  void AnimateToFit(base::TimeDelta duration) override;
  void ResetAnimation(AnimationState state) override;
  bool IsFullyCollapsed() const override;
  bool IsAnimating() const override;
  void AddObserver(Observer* observer) override;
  void RemoveObserver(Observer* observer) override;
  [[nodiscard]] base::CallbackListSubscription AddVisibilityCallback(
      base::RepeatingClosure callback) override;
  void SetAccessibilityIgnored(bool is_ignored) override;
  void SetAccessibilityName(const std::u16string& name) override;
  void AnnounceText(const std::u16string& text) override;
  void AnnounceAlert(const std::u16string& text) override;
  bool IsMouseHovered() const override;
  void SetPressedCallback(
      base::RepeatingCallback<void(bool)> callback) override;
  views::BubbleAnchor GetAnchor() override;
  void WaitForAnchor(base::OnceClosure callback) override;
  void SetBubbleOwner(BubbleOwnerDelegate* owner) override;
  void ExecuteForTesting() override;
  void EndAnimationForTesting() override;

  // Called from WebUI
  void OnExpandAnimationEnded();
  void OnCollapseAnimationEnded();
  void OnMousePressed();
  // Runs the pressed callback only if `state_token` (the token the WebUI
  // rendered the chip with, echoed back in the click IPC) matches
  // `state_token()`, and returns whether it did. A mismatch means the click is
  // stale, e.g. it was queued before a tab or task switch, so it is dropped.
  // This is the only click entry point, so WebUI clicks can't skip the check.
  bool OnClickedIfCurrent(bool is_pointer_interaction, uint32_t state_token);
  void OnMouseEntered();
  void OnMouseExited();
  void OnFocusChanged(bool focused);

  // Whether the chip has focus in the WebUI, as last reported by it.
  bool HasFocus() const { return has_focus_; }

  // Returns the declarative target state for the WebUI frontend.
  // Note: For animations, this returns what the UI *should* transition to
  // (e.g., `should_collapse_`), not the instantaneous physical state of the UI.
  toolbar_ui_api::mojom::PermissionChipStatePtr GetState() const;

  uint32_t state_token() const { return state_token_; }
  bool has_pressed_callback() const { return !pressed_callback_.is_null(); }

 private:
  friend class WebUIPermissionChipTest;
  // For `InvalidateStateToken()`.
  friend class WebUIPermissionDashboard;

  // How long `WaitForAnchor()` waits for the chip element to be shown before
  // timing out and running the callback anyway. `GetAnchor()` then returns a
  // fallback anchor.
  static constexpr base::TimeDelta kAnchorFallbackTimeout = base::Seconds(3);

  // Bumps `state_token_` without pushing it to the WebUI. Private so that
  // tokens are only invalidated through
  // `WebUIPermissionDashboard::InvalidateStateTokens()`.
  void InvalidateStateToken() { ++state_token_; }

  void NotifyVisibilityChanged();
  void UpdateState();
  void FinishAnimation(AnimationState state);

  raw_ptr<LocationBar> location_bar_;
  const ui::ElementIdentifier element_id_;

  // An epoch counter that increments whenever the chip's visibility or
  // animation state changes (e.g. on navigations and prompt resets via
  // `ChipController`), and on tab or side panel task switches
  // (`InvalidateStateToken()`, via
  // `WebUIPermissionDashboard::InvalidateStateTokens()`). The WebUI echoes the
  // token it rendered the chip with in its click IPC
  // (`OnLhsChipClicked()` in the main toolbar, `OnChipClicked()` in Contextual
  // Tasks), and `OnClickedIfCurrent()` drops clicks whose token doesn't match,
  // so actions don't run against an obsolete tab, task or request model.
  // Note: Initialized to 1 so that 0 is reserved as an invalid/sentinel token.
  uint32_t state_token_ = 1;
  bool is_visible_ = false;
  std::string icon_name_;
  std::u16string message_;
  std::u16string tooltip_;
  PermissionChipTheme theme_ = PermissionChipTheme::kNormalVisibility;
  std::optional<permissions::PermissionAction> user_decision_;
  bool should_show_blocked_icon_ = false;
  PermissionPromptStyle prompt_style_ = PermissionPromptStyle::kChip;

  // True only when the chip has fully finished its collapse animation.
  bool is_fully_collapsed_ = true;
  // Collapse request sent over Mojo to the WebUI, which instantly triggers CSS
  // animations on the frontend.
  bool should_collapse_ = true;

  bool is_animating_ = false;
  std::u16string accessibility_name_;
  bool is_mouse_hovered_ = false;
  bool has_focus_ = false;

  raw_ptr<BubbleOwnerDelegate> bubble_owner_ = nullptr;

  base::RepeatingCallback<void(bool)> pressed_callback_;

  // Matching the behavior of native Views PermissionChipView.
  // Allow reentrancy in observer list to prevent crash when the second
  // notification was attempted while the first was still in progress.
  base::ObserverList<
      Observer,
      /*check_empty=*/false,
      base::ObserverListReentrancyPolicy::kAllowReentrancyUntriaged>
      observers_;
  base::RepeatingClosureList visibility_callbacks_;

  void OnAnchorElementShown(ui::TrackedElement* element);
  void RunPendingAnchorCallback();

  base::CallbackListSubscription element_shown_subscription_;
  base::OneShotTimer anchor_fallback_timer_;
  base::OnceClosure pending_anchor_callback_;
  base::WeakPtrFactory<WebUIPermissionChip> weak_factory_{this};
};

#endif  // CHROME_BROWSER_UI_VIEWS_PERMISSIONS_CHIP_WEBUI_PERMISSION_CHIP_H_
