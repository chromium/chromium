// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/toolbar/webui_avatar_toolbar_button.h"

#include <algorithm>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_is_test.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/task/single_thread_task_runner.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/chrome_typography.h"
#include "chrome/browser/ui/views/profiles/avatar_toolbar_button_state_manager.h"
#include "chrome/browser/ui/views/profiles/profile_menu_coordinator.h"
#include "chrome/browser/ui/views/toolbar/webui_toolbar_web_view.h"
#include "components/browser_apis/ui_controllers/toolbar/toolbar_ui_api_data_model.mojom.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/user_education/common/user_education_class_properties.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/models/image_model.h"
#include "ui/base/models/image_model_utils.h"
#include "ui/base/webui/web_ui_util.h"
#include "ui/color/color_provider.h"
#include "ui/color/color_provider_key.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/text_utils.h"
#include "ui/native_theme/native_theme.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/bubble/bubble_anchor.h"
#include "ui/views/style/typography.h"
#include "ui/views/style/typography_provider.h"
#include "ui/views/view.h"

namespace {

toolbar_ui_api::mojom::AvatarToolbarButtonState MapAvatarState(
    ::AvatarToolbarButtonState state) {
  switch (state) {
    case ::AvatarToolbarButtonState::kGuestSession:
      return toolbar_ui_api::mojom::AvatarToolbarButtonState::kGuestSession;
    case ::AvatarToolbarButtonState::kIncognitoProfile:
      return toolbar_ui_api::mojom::AvatarToolbarButtonState::kIncognitoProfile;
    case ::AvatarToolbarButtonState::kEnterpriseIsolatedProfile:
      return toolbar_ui_api::mojom::AvatarToolbarButtonState::
          kEnterpriseIsolatedProfile;
    case ::AvatarToolbarButtonState::kExplicitTextShowing:
      return toolbar_ui_api::mojom::AvatarToolbarButtonState::
          kExplicitTextShowing;
    case ::AvatarToolbarButtonState::kOnSignin:
      return toolbar_ui_api::mojom::AvatarToolbarButtonState::kOnSignin;
    case ::AvatarToolbarButtonState::kShowIdentityName:
      return toolbar_ui_api::mojom::AvatarToolbarButtonState::kShowIdentityName;
    case ::AvatarToolbarButtonState::kSigninPending:
      return toolbar_ui_api::mojom::AvatarToolbarButtonState::kSigninPending;
    case ::AvatarToolbarButtonState::kSyncPaused:
      return toolbar_ui_api::mojom::AvatarToolbarButtonState::kSyncPaused;
    case ::AvatarToolbarButtonState::kUpgradeClientError:
      return toolbar_ui_api::mojom::AvatarToolbarButtonState::
          kUpgradeClientError;
    case ::AvatarToolbarButtonState::kPassphraseError:
      return toolbar_ui_api::mojom::AvatarToolbarButtonState::kPassphraseError;
    case ::AvatarToolbarButtonState::kBookmarksLimitExceeded:
      return toolbar_ui_api::mojom::AvatarToolbarButtonState::
          kBookmarksLimitExceeded;
    case ::AvatarToolbarButtonState::kSyncError:
      return toolbar_ui_api::mojom::AvatarToolbarButtonState::kSyncError;
    case ::AvatarToolbarButtonState::kPasskeysLockedError:
      return toolbar_ui_api::mojom::AvatarToolbarButtonState::
          kPasskeysLockedError;
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
    case ::AvatarToolbarButtonState::kPromo:
      return toolbar_ui_api::mojom::AvatarToolbarButtonState::kPromo;
#endif
    case ::AvatarToolbarButtonState::kManagement:
      return toolbar_ui_api::mojom::AvatarToolbarButtonState::kManagement;
    case ::AvatarToolbarButtonState::kNormal:
      return toolbar_ui_api::mojom::AvatarToolbarButtonState::kNormal;
  }
  NOTREACHED();
}

}  // namespace

WebUIAvatarToolbarButton::WebUIAvatarToolbarButton(
    WebUIToolbarControlDelegate* delegate)
    : delegate_(delegate) {
  // Only build the state manager when `WebUIAvatarButton` is enabled,
  // `delegate_` provides a browser, and ProfileManager exists -- lightweight
  // test doubles don't set up a full browser_process environment (notably no
  // ProfileManager), which AvatarToolbarButtonStateManager's initialization
  // depends on.
  if (features::IsWebUIAvatarButtonEnabled() && delegate_->GetBrowser() &&
      g_browser_process && g_browser_process->profile_manager()) {
    state_manager_ = std::make_unique<AvatarToolbarButtonStateManager>(
        *this, delegate_->GetBrowser());
    state_manager_->InitializeStates();
  }
}

WebUIAvatarToolbarButton::~WebUIAvatarToolbarButton() = default;

void WebUIAvatarToolbarButton::Initialize() {
  if (delegate_->GetView()->GetWidget()) {
    CHECK(!is_initialized_);
    is_initialized_ = true;
    UpdateState();
  }
}

void WebUIAvatarToolbarButton::SetAvatarButtonHovered(bool hovered) {
  if (hovered != hovered_) {
    hovered_ = hovered;
    if (state_manager_ && !hovered_) {
      state_manager_->NotifyMouseExited();
    }
    UpdateState();
  }
}

void WebUIAvatarToolbarButton::SetAvatarButtonFocused(bool focused) {
  if (focused != focused_) {
    focused_ = focused;
    if (state_manager_ && !focused_) {
      state_manager_->NotifyBlur();
    }
    UpdateState();
  }
}

void WebUIAvatarToolbarButton::UpdateIcon() {
  if (delegate_->GetView()->GetWidget()) {
    UpdateState();
    if (state_manager_) {
      state_manager_->NotifyIconUpdated();
      state_manager_->NotifyIPHPromoChanged(IsShowingIPHPromo());
    }
  }
}

void WebUIAvatarToolbarButton::UpdateText() {
  if (delegate_->GetView()->GetWidget()) {
    UpdateState();
  }
}

void WebUIAvatarToolbarButton::SetAnnounceCallbackForTesting(
    base::OnceCallback<void(std::u16string)> callback) {
  CHECK_IS_TEST();
  announce_callback_for_testing_ = std::move(callback);
}

void WebUIAvatarToolbarButton::AnnounceInternal(std::u16string text) {
  if (announce_callback_for_testing_) {
    std::move(announce_callback_for_testing_).Run(text);
  }
  if (delegate_->GetView()->GetWidget()) {
    delegate_->GetView()->GetViewAccessibility().AnnounceAlert(std::move(text));
  }
}

bool WebUIAvatarToolbarButton::IsShowingIPHPromo() const {
  return is_showing_iph_promo_;
}

bool WebUIAvatarToolbarButton::IsMouseHovered() const {
  return hovered_;
}

bool WebUIAvatarToolbarButton::HasFocus() const {
  return focused_;
}

views::DialogDelegate* WebUIAvatarToolbarButton::GetDialogDelegate() {
  // TODO(crbug.com/470045174): Implement dialog delegate from WebUI if needed.
  return nullptr;
}

void WebUIAvatarToolbarButton::AddObserver(
    AvatarToolbarButtonInterface::Observer* observer) {
  if (state_manager_) {
    state_manager_->AddObserver(observer);
  }
}

void WebUIAvatarToolbarButton::RemoveObserver(
    AvatarToolbarButtonInterface::Observer* observer) {
  if (state_manager_) {
    state_manager_->RemoveObserver(observer);
  }
}

void WebUIAvatarToolbarButton::ButtonPressed(bool is_source_accelerator) {
  if (!IsButtonEnabled()) {
    return;
  }

  if (state_manager_ && delegate_->GetView()->GetWidget()) {
    state_manager_->HandleButtonPressed(is_source_accelerator);
  }
}

base::ScopedClosureRunner WebUIAvatarToolbarButton::SetExplicitButtonState(
    const std::u16string& text,
    std::optional<std::u16string> accessibility_label,
    std::optional<base::RepeatingCallback<void(bool is_source_accelerator)>>
        explicit_action,
    bool should_announce) {
  if (state_manager_ && delegate_->GetView()->GetWidget()) {
    if (should_announce) {
      // Announce with a delay: if passwords are being uploaded, the OS may be
      // showing a keychain dialog. The keychain dialog is closing and focus is
      // moving back to Chrome. Announcing during this process may result in the
      // announcement to be dropped.
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
          FROM_HERE,
          base::BindOnce(&WebUIAvatarToolbarButton::AnnounceInternal,
                         weak_ptr_factory_.GetWeakPtr(), text),
          AvatarToolbarButtonInterface::kAccessibilityAnnouncementDelay);
    }
    return state_manager_->SetExplicitState(
        text, std::move(accessibility_label), std::move(explicit_action));
  }
  return base::ScopedClosureRunner();
}

bool WebUIAvatarToolbarButton::HasExplicitButtonState() const {
  return state_manager_ && state_manager_->HasExplicitButtonState();
}

bool WebUIAvatarToolbarButton::HasActivePromo() const {
  return state_manager_ && state_manager_->HasActivePromo();
}

bool WebUIAvatarToolbarButton::IsReadyForIPH() const {
  return state_manager_ && delegate_->GetView()->GetWidget();
}

void WebUIAvatarToolbarButton::ClearActiveStateForTesting() {
  CHECK(state_manager_);
  StateProvider* state_provider = state_manager_->GetActiveStateProvider();
  CHECK(state_provider);
  state_provider->ClearForTesting();  // IN-TEST
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
void WebUIAvatarToolbarButton::ForceShowingPromoForTesting() {
  CHECK(state_manager_);
  state_manager_->ForceShowingPromoForTesting();  // IN-TEST
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

void WebUIAvatarToolbarButton::NotifyIPHPromoChanged(bool has_promo) {
  if (is_showing_iph_promo_ == has_promo) {
    return;
  }
  is_showing_iph_promo_ = has_promo;
  if (state_manager_ && delegate_->GetView()->GetWidget()) {
    state_manager_->NotifyIPHPromoChanged(has_promo);
  }
}

void WebUIAvatarToolbarButton::OnControlsAppearInactiveChanged() {
  UpdateState();
}

bool WebUIAvatarToolbarButton::IsButtonEnabled() const {
  if (!state_manager_) {
    return false;
  }
  Profile* profile = delegate_->GetBrowser()->GetProfile();
  bool is_enabled = AvatarToolbarButtonInterface::CanShowForProfile(profile);
#if BUILDFLAG(IS_CHROMEOS)
  is_enabled = is_enabled && !profile->IsGuestSession() &&
               !(profile->IsOffTheRecord() &&
                 profile->GetOTRProfileID().IsCaptivePortal());
#endif
  return is_enabled;
}

void WebUIAvatarToolbarButton::UpdateState() {
  if (!state_manager_ || !is_initialized_ ||
      !delegate_->GetView()->GetWidget()) {
    return;
  }

  StateProvider* state_provider = state_manager_->GetActiveStateProvider();
  if (!state_provider) {
    return;
  }

  auto state = toolbar_ui_api::mojom::AvatarControlState::New();

  state->state = MapAvatarState(state_manager_->GetActiveState());

  bool is_enabled = IsButtonEnabled();

  const ui::ColorProvider* const color_provider =
      delegate_->GetView()->GetColorProvider();
  if (color_provider) {
    int icon_size = GetLayoutConstant(LayoutConstant::kToolbarButtonIconSize);
    bool is_label_present = !state_provider->GetText().empty();
    SkColor icon_color;
    if (is_label_present) {
      std::optional<SkColor> highlight_color =
          state_provider->GetHighlightTextColor(*color_provider);
      icon_color = highlight_color.value_or(color_provider->GetColor(
          kColorAvatarButtonHighlightDefaultForeground));
    } else if (IsShowingIPHPromo()) {
      icon_color = color_provider->GetColor(kColorToolbarFeaturePromoHighlight);
    } else {
      icon_color = color_provider->GetColor(kColorToolbarButtonIcon);
    }

    auto [icon, icon_type] =
        state_provider->GetAvatarIcon(icon_size, icon_color, *color_provider);

    // Native AvatarToolbarButton uses this icon for STATE_DISABLED, which is
    // also shown while the window is inactive on Mac.
    if (!is_enabled || delegate_->GetState().controls_appear_inactive) {
      icon = ui::GetDefaultDisabledIconFromImageModel(icon);
    }

    avatar_icon_handle_ = delegate_->GetIconTable().RegisterImageModelTryReuse(
        icon, avatar_icon_handle_);
    state->icon = avatar_icon_handle_;

    // In forced-colors mode, supply a hovered/active placeholder icon
    // rasterized with `kColorToolbarButtonIconHovered` (`HighlightText`) so the
    // pre-rasterized silhouette remains readable against the opaque `Highlight`
    // ink-drop overlay on hover, press, or menu-open.
    const ui::NativeTheme* const theme = delegate_->GetView()->GetNativeTheme();
    if (is_enabled && theme &&
        theme->forced_colors() != ui::ColorProviderKey::ForcedColors::kNone &&
        icon_type == AvatarIconType::kPlaceholder) {
      avatar_hovered_icon_handle_ =
          delegate_->GetIconTable().RegisterImageModelTryReuse(
              state_provider->GetForcedColorsHoveredPlaceholderIcon(
                  icon_size, *color_provider),
              avatar_hovered_icon_handle_);
    } else {
      avatar_hovered_icon_handle_ = toolbar_ui_api::IconHandle();
    }
    state->hovered_icon = avatar_hovered_icon_handle_;
  } else {
    avatar_icon_handle_ = toolbar_ui_api::IconHandle();
    avatar_hovered_icon_handle_ = toolbar_ui_api::IconHandle();
    state->icon = avatar_icon_handle_;
    state->hovered_icon = avatar_hovered_icon_handle_;
  }

  state->text = state_provider->GetText();
  state->tooltip = state_provider->GetAvatarTooltipText();
  state->has_linear_gradient_ring =
      state_provider->ShouldShowGradientAvatarRing();

  auto [name, description] =
      state_manager_->GetAccessibilityLabels(state_provider->GetText());
  state->accessibility_name = name;
  state->accessibility_description = description;
  state->enabled = is_enabled;
  state->prevent_overflow = prevent_overflow_count_ > 0;

  if (delegate_) {
    const int old_width = GetWidth();
    delegate_->OnAvatarControlStateChanged(std::move(state));
    if (GetWidth() != old_width) {
      delegate_->OnPreferredSizeChanged();
    }
  }
}

int WebUIAvatarToolbarButton::GetWidth() const {
  if (!features::IsWebUIAvatarButtonEnabled() || !delegate_ ||
      !delegate_->GetBrowser() ||
      !AvatarToolbarButtonInterface::CanShowForProfile(
          delegate_->GetBrowser()->GetProfile())) {
    return 0;
  }

  const int button_height =
      GetLayoutConstant(LayoutConstant::kToolbarButtonHeight);
  const toolbar_ui_api::mojom::AvatarControlStatePtr& state =
      delegate_->GetState().avatar_control_state;
  if (!state || state->text.empty()) {
    return button_height;
  }

  // Matches avatar_button.css and toolbar_chip_button.css when `has-label` and
  // `has-prefix-icon` are set:
  // - Inner button width (`min-width: var(--toolbar-chip-height)`):
  //   padding-inline-start (`AVATAR_CHIP_PADDING.left()`) +
  //   icon (`kToolbarButtonIconSize`) +
  //   icon-label spacing (`kAvatarChipIconLabelSpacing`) +
  //   text width (`CONTEXT_TOOLBAR_BUTTON`) +
  //   padding-inline-end (`AVATAR_CHIP_PADDING.right() + button_height / 4`).
  //   `has_linear_gradient_ring` subtracts `ring_delta` from both side paddings
  //   while adding `2 * ring_delta` to `#icon`, leaving the sum unchanged.
  // - Guest session border (`#button[has-border]`): 1px on each side (+2px).
  // - Expanded inline margins on `#button`:
  //   `2 * (kToolbarButtonRefreshExpandedMargin - kToolbarIconDefaultMargin)`.
  constexpr int kAvatarChipIconLabelSpacing = 6;
  constexpr int kGuestBorderWidth = 2;
  const gfx::Insets chip_padding =
      ::GetLayoutInsets(LayoutInset::AVATAR_CHIP_PADDING);
  const int icon_size =
      GetLayoutConstant(LayoutConstant::kToolbarButtonIconSize);
  const int label_side_spacing = button_height / 4;
  const int text_width = gfx::GetStringWidth(
      state->text, views::TypographyProvider::Get().GetFont(
                       CONTEXT_TOOLBAR_BUTTON, views::style::STYLE_PRIMARY));
  const int inner_button_width =
      std::max(button_height, chip_padding.width() + icon_size +
                                  kAvatarChipIconLabelSpacing + text_width +
                                  label_side_spacing);
  const int border_width =
      state->state ==
              toolbar_ui_api::mojom::AvatarToolbarButtonState::kGuestSession
          ? kGuestBorderWidth
          : 0;
  const int expanded_margins =
      2 *
      (GetLayoutConstant(LayoutConstant::kToolbarButtonRefreshExpandedMargin) -
       GetLayoutConstant(LayoutConstant::kToolbarIconDefaultMargin));
  return inner_button_width + border_width + expanded_margins;
}

void WebUIAvatarToolbarButton::UpdateAccessibilityLabel() {
  UpdateState();
}

void WebUIAvatarToolbarButton::RunWhenVisible(WhenVisibleCallback callback) {
  // In unit tests, there may be no browser object.
  if (!delegate_->GetBrowser()) {
    return;
  }

  // App windows (`ToolbarView::DisplayMode::kCustomTab`) never construct
  // `WebUIToolbarWebView` and instead use `WebAppFrameToolbarView`'s Views
  // `AvatarToolbarButton`.
  //
  // If the button is never shown for this profile (e.g., regular profiles on
  // ChromeOS or DevTools windows), it will never become visible, so there's no
  // point in waiting for it. Run `callback` immediately with the parent toolbar
  // view as a fallback anchor, since the WebUI toolbar view itself may be
  // hidden when no WebUI controls are shown.
  if (!AvatarToolbarButtonInterface::CanShowForProfile(
          delegate_->GetBrowser()->GetProfile())) {
    views::View* view = delegate_->GetView();
    views::View* anchor_view = (view && view->parent()) ? view->parent() : view;
    std::move(callback).Run(views::BubbleAnchor(anchor_view),
                            base::ScopedClosureRunner());
    return;
  }

  // Prevent overflow even if the button is currently visible, as the caller
  // may show a bubble anchored to it, and the button must remain visible as
  // long as that bubble is open.
  base::ScopedClosureRunner keep_visible = PreventOverflow();

  if (ui::TrackedElement* element = GetVisibleButtonElement()) {
    std::move(callback).Run(views::BubbleAnchor(element),
                            std::move(keep_visible));
    return;
  }

  // Otherwise, the button is not visible, most likely because it has
  // overflowed. PreventOverflow() above will have pushed a state update telling
  // the WebUI to show it, so wait until it's visible. `keep_visible` is bound
  // to the callback, so overflow stays prevented while waiting.
  pending_callbacks_.push_back(base::BindOnce(
      [](WhenVisibleCallback cb, base::ScopedClosureRunner keep_visible,
         views::BubbleAnchor anchor) {
        std::move(cb).Run(anchor, std::move(keep_visible));
      },
      std::move(callback), std::move(keep_visible)));
  if (!button_shown_subscription_) {
    BrowserElements* const elements =
        BrowserElements::From(delegate_->GetBrowser());
    CHECK(elements);
    button_shown_subscription_ =
        ui::ElementTracker::GetElementTracker()->AddElementShownCallback(
            kToolbarAvatarButtonElementId, elements->GetContext(),
            base::BindRepeating(&WebUIAvatarToolbarButton::OnButtonShown,
                                base::Unretained(this)));
  }
}

base::ScopedClosureRunner WebUIAvatarToolbarButton::PreventOverflow() {
  ++prevent_overflow_count_;
  // Need to UpdateState() if we're starting to prevent overflow, to inform the
  // WebUI. Otherwise, incrementing has no effect.
  if (prevent_overflow_count_ == 1) {
    UpdateState();
  }
  return base::ScopedClosureRunner(
      base::BindOnce(&WebUIAvatarToolbarButton::OnPreventOverflowReleased,
                     weak_ptr_factory_.GetWeakPtr()));
}

void WebUIAvatarToolbarButton::OnPreventOverflowReleased() {
  CHECK_GT(prevent_overflow_count_, 0);
  --prevent_overflow_count_;
  // Need to UpdateState() if we're no longer preventing overflow, to inform the
  // WebUI. Otherwise, decrementing is a no-op.
  if (prevent_overflow_count_ == 0) {
    UpdateState();
  }
}

ui::TrackedElement* WebUIAvatarToolbarButton::GetVisibleButtonElement() {
  BrowserElements* const elements =
      BrowserElements::From(delegate_->GetBrowser());
  // The BrowserElements class is owned by the browser, so should always exist
  // as long as the browser does, and this class should be torn down with the
  // browser.
  CHECK(elements);
  return elements->GetElement(kToolbarAvatarButtonElementId);
}

void WebUIAvatarToolbarButton::OnButtonShown(ui::TrackedElement* element) {
  // ElementTracker passes nullptr to subsequent shown-callbacks if an earlier
  // subscriber hid the element during notification.
  if (!element) {
    return;
  }
  // This is always true, because there's no way to cancel requests.
  CHECK(!pending_callbacks_.empty());

  button_shown_subscription_ = {};
  std::vector<base::OnceCallback<void(views::BubbleAnchor)>> callbacks =
      std::exchange(pending_callbacks_, {});

  // Callbacks are not expected to synchronously destroy the button or hide the
  // element.
  base::WeakPtr<WebUIAvatarToolbarButton> self = weak_ptr_factory_.GetWeakPtr();
  for (auto& callback : callbacks) {
    CHECK(self);
    std::move(callback).Run(views::BubbleAnchor(element));
  }
}
