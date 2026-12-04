// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_LOCATION_BAR_WEBUI_LOCATION_BAR_H_
#define CHROME_BROWSER_UI_VIEWS_LOCATION_BAR_WEBUI_LOCATION_BAR_H_

#include <variant>

#include "base/auto_reset.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/views/bubble/webui_bubble_reopen_suppressor.h"
#include "chrome/browser/ui/views/location_bar/content_setting_image_view.h"
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"
#include "chrome/browser/ui/views/location_bar/webui_content_setting_image_control.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_presenter_delegate.h"
#include "chrome/browser/ui/views/omnibox/webui_readonly_omnibox.h"
#include "chrome/browser/ui/views/page_action/webui_page_action_control.h"
#include "components/browser_apis/ui_controllers/toolbar/icon_handle.h"
#include "components/browser_apis/ui_controllers/toolbar/toolbar_ui_api_data_model.mojom.h"
#include "mojo/public/mojom/base/error.mojom.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/views/mouse_constants.h"

class BrowserWindowInterface;
class OmniboxController;
class OmniboxPopupPresenterBase;
class OmniboxPopupView;
class OmniboxPopupViewWebUI;
class PermissionDashboardController;
class WebUIPermissionDashboard;
class Profile;
class WebUIToolbarControlDelegate;

namespace content {
struct ContextMenuParams;
}  // namespace content

namespace gfx {
class Point;
}  // namespace gfx

namespace views {
class FocusManager;
}  // namespace views

// A LocationBar implementation using WebUI.
class WebUILocationBar : public LocationBar,
                         public LocationBarTesting,
                         public ContentSettingImageViewDelegate,
                         public WebUIReadOnlyOmnibox::UpdatePropagator,
                         public OmniboxPopupPresenterDelegate {
 public:
  WebUILocationBar(BrowserWindowInterface* browser,
                   LocationBarView::Delegate* delegate);
  ~WebUILocationBar() override;

  void Init(WebUIToolbarControlDelegate* delegate);

  // WebUIReadOnlyOmnibox::UpdatePropagator:
  void PropagateOmniboxUpdate(
      toolbar_ui_api::mojom::OmniboxViewStatePtr update) override;
  void PropagateApplyFocusRingToAimButton(bool force_focus) override;
  void PropagateFocusRequest(
      toolbar_ui_api::mojom::FocusRequestTarget target) override;
  void OpenOmniboxIfFullPopup(bool query_zps) override;
  void OnOmniboxFocusChanged(bool focused) override;

  // Called from WebUIToolbarWebView:
  void OnThemeChanged();
  base::expected<std::monostate, mojo_base::mojom::ErrorPtr> OnOmniboxAction(
      toolbar_ui_api::mojom::OmniboxActionPtr action);
  // Updates whether a descendant of `<location-bar>` has DOM focus in the
  // WebUI and recomputes effective `focus_within_` using Views focus.
  void SetDomFocusWithin(bool focused);

  // Synchronously restores `focus_within_` when the toolbar WebView regains
  // Views focus via focus restore or a direct focus change (such as
  // `ChromeWebContentsViewFocusHelper::RestoreFocus()` on a tab switch) while
  // `dom_focus_within_` is true. Skips mouse clicks, tab traversal, active
  // menus, and full-popup mode so the renderer reports post-interaction focus.
  void RestoreFocusWithinIfDomFocused();
  void OnToolbarFocused();
  void OnBlur();

  void HandleContextMenu(views::Widget* widget,
                         const gfx::Point& point,
                         ui::mojom::MenuSourceType source_type,
                         const content::ContextMenuParams& menu_params);

  // LocationBar:
  void FocusLocation(bool is_user_initiated,
                     bool clear_focus_if_failed) override;
  void FocusSearch() override;

  void UpdateFocusBehavior(bool toolbar_visible) override;
  void UpdateContentSettingsIcons() override;
  void SaveStateToContents(content::WebContents* contents) override;
  void Revert() override;
  OmniboxView* GetOmniboxView() override;
  OmniboxPopupView* GetOmniboxPopupView() override;
  OmniboxPopupPresenterDelegate* GetPresenterDelegate() override;
  OmniboxController* GetOmniboxController() override;
  bool ShouldCloseOmniboxPopup(ui::MouseEvent* event) override;
  ChipController* GetChipController() override;
  PermissionDashboardController* GetPermissionDashboardController() override;
  content::WebContents* GetWebContents() override;
  void SetPermissionPromptShowing(bool showing) override;
  void AnnounceAlert(const std::u16string& announcement) override;
  bool CanAnnounceAlert() const override;

  // LocationBarTesting:
  LocationBarModel* GetLocationBarModel() override;
  std::optional<bubble_anchor_util::AnchorConfiguration> GetChipAnchor()
      override;
  ui::TrackedElement* GetAnchorOrNull() override;
  ui::ElementContext GetElementContext() const override;
  bool in_popup_state_transition() const override;
  BrowserWindowInterface* GetBrowser() override;
  Profile* GetProfile() override;
  void OnChanged() override;
  void UpdateWithoutTabRestore() override;
  bool IsInitialized() const override;
  bool IsVisible() const override;
  bool IsDrawn() const override;
  bool IsFullscreen() const override;
  bool IsEditingOrEmpty() const override;
  bool IsMouseHovered() const override;
  bool IsFocusWithin() const override;
  void InvalidateLayout() override;
  gfx::Rect Bounds() const override;
  gfx::Rect BoundsInScreen() const override;
  gfx::Size MinimumSize() const override;
  gfx::Size PreferredSize() const override;
  void Update(content::WebContents* contents) override;
  void ResetTabState(content::WebContents* contents) override;
  bool HasSecurityStateChanged() override;
  LocationBarTesting* GetLocationBarForTesting() override;
  bool TestContentSettingImagePressed(size_t index) override;
  bool IsContentSettingBubbleShowing(size_t index) override;
  bool IsContentSettingImageVisible(size_t index) override;
  views::Widget* GetContentSettingBubbleWidget(size_t index) override;

  // Left hand side (LHS) chip events (called from WebUIToolbarWebView)
  void OnLhsChipMousePressed(
      toolbar_ui_api::mojom::LhsChipIdentifier identifier,
      bool is_middle_click);
  void OnLhsChipClicked(toolbar_ui_api::mojom::LhsChipIdentifier identifier,
                        bool is_mouse_interaction,
                        uint32_t state_token);
  void OnLhsChipPointerEntered(
      toolbar_ui_api::mojom::LhsChipIdentifier identifier);
  void OnLhsChipPointerExited(
      toolbar_ui_api::mojom::LhsChipIdentifier identifier);
  void OnLhsChipExpandAnimationEnded(
      toolbar_ui_api::mojom::LhsChipIdentifier identifier);
  void OnLhsChipCollapseAnimationEnded(
      toolbar_ui_api::mojom::LhsChipIdentifier identifier);
  void OnLhsChipDrag(toolbar_ui_api::mojom::LhsChipIdentifier identifier,
                     ui::mojom::DragEventSource source);

  // Pane traversal (F6) treats the permission chips as a pane right before the
  // toolbar, like `PermissionDashboardView` with the Views location bar. The
  // chips aren't Views, so `BrowserView::GetAccessiblePanes()` can't list them.
  //
  // Returns whether a permission chip has focus.
  // TODO(crbug.com/585053540): This only knows about focus that
  // `FocusPermissionChip()` moved to a chip, and assumes it stays there until
  // focus leaves the location bar or moves to the omnibox through the browser.
  // Have the WebUI report chip focus changes instead.
  bool IsPermissionChipFocused() const;
  // Moves focus to the permission request chip. Like
  // `views::WidgetDelegate::TryFocusPane()`, returns whether focus moved there,
  // which it doesn't if the chip isn't visible or the toolbar can't take focus,
  // e.g. in fullscreen.
  bool FocusPermissionChip();

  WebUIContentSettingImageControl& content_setting_image_control() {
    return content_setting_image_control_;
  }

  page_actions::WebUIPageActionControl& page_action_control() {
    return page_action_control_;
  }

  page_actions::PageActionViewInterface* GetPageActionViewInterface(
      actions::ActionId action_id) {
    return page_action_control_.GetPageActionViewInterface(action_id);
  }

  // ContentSettingImageViewDelegate:
  bool ShouldHideContentSettingImage() override;
  content::WebContents* GetContentSettingWebContents() override;
  ContentSettingBubbleModelDelegate* GetContentSettingBubbleModelDelegate()
      override;

  // OmniboxPopupPresenterDelegate:
  views::Widget* GetLocationBarWidget() override;
  OmniboxPopupFileSelector* GetOmniboxPopupFileSelector() const override;
  OmniboxPopupAimPresenter* GetOmniboxPopupAimPresenter() const override;
  views::View* GetLocationBarFocusRestoreView() override;
  bool is_full_webui_omnibox() const override;
  void SetRestoreFocusOnWindowReactivation(bool restore) override;

  void SetSuppressionThresholdForTesting(base::TimeDelta threshold);
  // Directly sets `focus_within_` and notifies observers for tests.
  void SetFocusWithinForTesting(bool focused) { SetFocusWithin(focused); }
  // Returns whether the renderer last reported DOM focus inside the location
  // bar.
  bool IsDomFocusWithinForTesting() const { return dom_focus_within_; }

  // Returns the presenter that shows the omnibox popup's WebUI in a widget, or
  // null before the popup view is created.
  // TODO(crbug.com/585197660): Remove; tests should use the popup host.
  OmniboxPopupPresenterBase* GetOmniboxPopupPresenterForTesting() {
    return omnibox_popup_presenter_;
  }

  // Overrides how long popup focus requests are debounced after a popup state
  // change (see `OpenOmniboxIfFullPopup()`).
  [[nodiscard]] static base::AutoReset<base::TimeDelta>
  SetPopupStateTransitionDurationForTesting(base::TimeDelta duration);

 private:
  void OnMiddleClickPaste(base::TimeTicks event_timestamp, std::u16string text);

  friend class WebUILocationBarTest;
  friend class WebUILocationBarViewsFocusTest;
  friend class WebUIPermissionChipTest;

  // Determines whether the location icon should be overridden while a chip is
  // being displayed.
  bool ShouldChipOverrideLocationIcon();
  bool ShouldHideRHSIcons();

  void OnMovedOrShown(ui::TrackedElement* element);
  void OnPopupStateChanged(OmniboxPopupState old_state,
                           OmniboxPopupState new_state);
  void NotifyPopupControlsChanged();
  void ClearInPopupStateTransition();

  // Creates `omnibox_popup_aim_presenter_` if it doesn't exist yet and the
  // profile is eligible for the AI Mode popup. Returns whether it exists.
  bool CreateOmniboxPopupAimPresenterIfEligible();

  // Retries creating the AI Mode popup presenter until it succeeds.
  void OnAimEligibilityChanged();

  void UpdateLocationBarFlagsState();
  void UpdateSelectedKeywordState();
  void RefreshAiModePageAction();

  // Updates the state of the LHS location bar chips (e.g. security chip) and
  // pushes it to the WebUI.
  void UpdateLhsChipsState(bool icon_known = false);

  void UpdatePageActions(content::WebContents* contents);

  // Updates the state of the content setting models (e.g. camera, microphone,
  // sensors) to reflect status on the current page. Pushes the updated
  // right-hand side content setting states to the WebUI. Returns true if the
  // state of at least one left-hand side permission chip changed, indicating
  // that `UpdateLhsChipsState()` should be called.
  bool UpdateContentSettingModels();

  ui::ImageModel UpdateLocationIcon(
      toolbar_ui_api::mojom::SecurityLevel security_level,
      bool is_text_dangerous);

  void OnIconFetched(const gfx::Image& image);

  void ShowPageInfoBubble();
  void OnPageInfoBubbleClosed(views::Widget::ClosedReason closed_reason,
                              bool reload_prompt);

  void HandleFocusRequestForFullPopup(
      toolbar_ui_api::mojom::FocusRequestTarget target,
      bool was_focused);

  views::FocusManager* GetFocusManager();
  void UpdateFocusWithin();
  void SetFocusWithin(bool focused);

  // Returns whether a permission chip is visible, and so can take focus.
  // TODO(crbug.com/585053540): Support the indicator chip too. For now this
  // only covers the request chip.
  bool HasFocusablePermissionChip() const;

  raw_ptr<BrowserWindowInterface> browser_ = nullptr;
  raw_ptr<LocationBarView::Delegate> delegate_ = nullptr;
  raw_ptr<WebUIToolbarControlDelegate> toolbar_delegate_ = nullptr;

  ui::ElementTracker::Subscription moved_subscription_;
  ui::ElementTracker::Subscription shown_subscription_;

  // Must be declared before `permission_dashboard_controller_` because the
  // `permission_dashboard_controller_` depends on models owned by
  // `content_setting_image_control_` during teardown.
  WebUIContentSettingImageControl content_setting_image_control_;
  page_actions::WebUIPageActionControl page_action_control_;


  std::unique_ptr<WebUIPermissionDashboard> permission_dashboard_;
  std::unique_ptr<PermissionDashboardController>
      permission_dashboard_controller_;

  std::unique_ptr<OmniboxController> omnibox_controller_;
  std::unique_ptr<WebUIReadOnlyOmnibox> omnibox_view_;
  std::unique_ptr<OmniboxPopupViewWebUI> omnibox_popup_view_;
  // Non-owning pointer to the presenter owned by `omnibox_popup_view_`.
  // Declared after `omnibox_popup_view_` so it is destroyed first in reverse
  // member order.
  // TODO(crbug.com/585197660): Remove, going through `omnibox_popup_view_`'s
  // popup host instead.
  raw_ptr<OmniboxPopupPresenterBase> omnibox_popup_presenter_ = nullptr;
  const bool using_full_popup_;
  // The presenter controlling the showing of the AI mode popup. Null until the
  // profile is eligible for it.
  std::unique_ptr<OmniboxPopupAimPresenter> omnibox_popup_aim_presenter_;
  // Set while waiting for the profile to become eligible for the AI mode popup.
  base::CallbackListSubscription aim_eligibility_subscription_;
  std::unique_ptr<OmniboxPopupFileSelector> omnibox_popup_file_selector_;
  base::CallbackListSubscription popup_state_changed_subscription_;

  bool is_initialized_ = false;

  // Whether a descendant of the WebUI `<location-bar>` element currently has
  // DOM focus, as last reported via Mojo. Combined with Views focus on the
  // toolbar WebView in `UpdateFocusWithin()` and
  // `RestoreFocusWithinIfDomFocused()`.
  bool dom_focus_within_ = false;

  // Keeps track of whether any of our descendant elements effectively has focus
  // (`dom_focus_within_` AND Views focus on the toolbar WebView, plus
  // synchronous focus requests in `PropagateFocusRequest()`).
  bool focus_within_ = false;

  // Whether `FocusPermissionChip()` moved focus to a permission chip, and focus
  // hasn't left the location bar or moved to the omnibox through the browser
  // since. See `IsPermissionChipFocused()`.
  bool permission_chip_focus_requested_ = false;

  bool restore_focus_on_window_reactivation_ = false;

  // Whether to paint AIM button as focused (with focus still on omnibox).
  bool force_aim_button_focus_ring_ = false;

  bool in_popup_state_transition_ = false;

  toolbar_ui_api::IconHandle location_icon_;
  security_state::SecurityLevel last_update_security_level_ =
      security_state::NONE;

  WebUIBubbleReopenSuppressor page_info_reopen_suppressor_;

  std::optional<std::u16string> last_search_keyword_;
  std::optional<bool> last_is_keyword_selected_;
  toolbar_ui_api::IconHandle keyword_icon_;

  base::WeakPtrFactory<WebUILocationBar> focus_request_weak_ptr_factory_{this};
  base::WeakPtrFactory<WebUILocationBar> weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_UI_VIEWS_LOCATION_BAR_WEBUI_LOCATION_BAR_H_
