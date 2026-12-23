// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_TOOLBAR_WEBUI_TOOLBAR_WEB_VIEW_H_
#define CHROME_BROWSER_UI_VIEWS_TOOLBAR_WEBUI_TOOLBAR_WEB_VIEW_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "chrome/browser/ui/browser_command_controller.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/toolbar/pinned_toolbar_actions.h"
#include "chrome/browser/ui/views/toolbar/toolbar_controller.h"
#include "chrome/browser/ui/views/toolbar/webui_app_menu_control.h"
#include "chrome/browser/ui/views/toolbar/webui_avatar_toolbar_button.h"
#include "chrome/browser/ui/views/toolbar/webui_back_forward_control.h"
#include "chrome/browser/ui/views/toolbar/webui_battery_saver_control.h"
#include "chrome/browser/ui/views/toolbar/webui_glic_actor_task_icon_control.h"
#include "chrome/browser/ui/views/toolbar/webui_glic_control.h"
#include "chrome/browser/ui/views/toolbar/webui_home_control.h"
#include "chrome/browser/ui/views/toolbar/webui_media_toolbar_button.h"
#include "chrome/browser/ui/views/toolbar/webui_overflow_button.h"
#include "chrome/browser/ui/views/toolbar/webui_performance_intervention_control.h"
#include "chrome/browser/ui/views/toolbar/webui_pinned_toolbar_actions.h"
#include "chrome/browser/ui/views/toolbar/webui_reload_control.h"
#include "chrome/browser/ui/views/toolbar/webui_split_tabs_control.h"
#include "chrome/browser/ui/views/toolbar/webui_toolbar_extensions_container_wrapper.h"
#include "chrome/browser/ui/webui/webui_toolbar/adapters/toolbar_state_fetcher.h"
#include "chrome/browser/ui/webui/webui_toolbar/browser_controls_service.h"
#include "chrome/browser/ui/webui/webui_toolbar/icon_table.h"
#include "chrome/browser/ui/webui/webui_toolbar/toolbar_ui_service.h"
#include "chrome/browser/ui/webui/webui_toolbar/webui_toolbar_ui.h"
#include "chrome/common/webui_url_constants.h"
#include "components/browser_apis/ui_controllers/toolbar/toolbar_ui_api.mojom.h"
#include "components/browser_apis/ui_controllers/toolbar/toolbar_ui_api_data_model.mojom.h"
#include "content/public/browser/scoped_accessibility_mode.h"
#include "content/public/browser/web_contents_observer.h"
#include "third_party/skia/include/core/SkRegion.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/pointer/touch_ui_controller.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/layout/flex_layout_types.h"
#include "ui/views/view.h"

class BrowserWindowInterface;
class ExtensionsContainerViews;
class MediaToolbarButton;
class WebUILocationBar;
class WebUIOverflowButton;
class WebUIToolbarUI;
class WebUIToolbarInternalWebView;

// This has to be forward declared and stored in unique_ptrs<> due to the
// separate toolbar/impl targets in BUILD.gn.
namespace browser_controls_api {
class BrowserControlsAdapterImpl;
}

namespace webui_toolbar {
class WebUIToolbarDropNavigator;
}

namespace content {
struct ContextMenuParams;
}  // namespace content

namespace views {
class AccessiblePaneView;
struct ProposedLayout;
class WebView;
}  // namespace views

// An interface to allow toolbar controls to communicate with the parent
// WebUIToolbarWebView.
class WebUIToolbarControlDelegate {
 public:
  virtual ~WebUIToolbarControlDelegate() = default;

  virtual BrowserWindowInterface* GetBrowser() = 0;
  virtual chrome::BrowserCommandController* GetCommandController() = 0;
  virtual views::View* GetView() = 0;
  // Returns the internal view that's the actual WebView.
  virtual views::View* GetInternalWebView() = 0;
  virtual content::WebContents* GetWebContents() = 0;
  virtual WebUIToolbarUI* GetWebUIToolbarUI() const = 0;

  // Announces an alert to accessibility screen readers.
  virtual void AnnounceAlert(const std::u16string& announcement) = 0;

  virtual webui_toolbar::IconTable& GetIconTable() = 0;

  // Indicate preferred size of a toolbar control has changed. This results in
  // synchronously fully recalculating layout to see if anything needs to be
  // changed, so should only be called when something actually changed.
  virtual void OnPreferredSizeChanged() = 0;

  // Indicates a toolbar control's state has changed.
  virtual void OnReloadControlStateChanged(
      toolbar_ui_api::mojom::ReloadControlStatePtr state) = 0;
  virtual void OnSplitTabsControlStateChanged(
      toolbar_ui_api::mojom::SplitTabsControlStatePtr state) = 0;
  virtual void OnBackForwardStateChanged() = 0;
  virtual void OnHomeControlStateChanged(
      toolbar_ui_api::mojom::HomeControlStatePtr state) = 0;
  virtual void OnPerformanceInterventionControlStateChanged(
      toolbar_ui_api::mojom::PerformanceInterventionControlStatePtr state) = 0;
  virtual void OnAppMenuControlStateChanged(
      toolbar_ui_api::mojom::AppMenuControlStatePtr state) = 0;
  virtual void OnOverflowButtonControlStateChanged(
      toolbar_ui_api::mojom::OverflowButtonControlStatePtr state) = 0;
  virtual void OnBatterySaverControlStateChanged(
      toolbar_ui_api::mojom::BatterySaverControlStatePtr state) = 0;
  virtual void OnOmniboxViewStateChanged(
      toolbar_ui_api::mojom::OmniboxViewStatePtr state) = 0;
  virtual void OnLocationBarFlagsChanged(
      toolbar_ui_api::mojom::LocationBarFlagsPtr state) = 0;
  virtual void OnSelectedKeywordChanged(
      toolbar_ui_api::mojom::SelectedKeywordStatePtr state) = 0;
  virtual void OnLhsChipsStateChanged(
      toolbar_ui_api::mojom::LhsChipsStatePtr state) = 0;
  virtual void OnPinnedToolbarActionsStateChanged(
      std::vector<toolbar_ui_api::mojom::PinnedToolbarActionStatePtr>
          state) = 0;
  virtual void OnExtensionsStateChanged(
      std::vector<extensions_bar::mojom::ExtensionActionInfoPtr> state) = 0;
  virtual void OnContentSettingChanged(
      std::vector<toolbar_ui_api::mojom::ContentSettingImageStatePtr>
          state) = 0;
  virtual void OnPageActionChanged(
      std::vector<toolbar_ui_api::mojom::PageActionStatePtr> state) = 0;
  virtual void OnAvatarControlStateChanged(
      toolbar_ui_api::mojom::AvatarControlStatePtr state) = 0;
  virtual void OnMediaControlStateChanged(
      toolbar_ui_api::mojom::MediaControlStatePtr state) = 0;
  virtual void OnGlicButtonStateChanged(
      toolbar_ui_api::mojom::GlicButtonStatePtr state) = 0;
  virtual void OnGlicActorTaskIconStateChanged(
      toolbar_ui_api::mojom::GlicActorTaskIconStatePtr state) = 0;
  virtual void OnFocusRequested(
      toolbar_ui_api::mojom::FocusRequestTarget target) = 0;
  // Like `OnFocusRequested()`, but focuses the internal WebView with
  // `pane->SetPaneFocus()`, so that `pane` gets pane focus.
  virtual void OnPaneFocusRequested(
      views::AccessiblePaneView* pane,
      toolbar_ui_api::mojom::FocusRequestTarget target) = 0;

  virtual void OverflowButtonClicked(ui::ElementIdentifier identifier) = 0;

  virtual std::optional<GURL> ConsumeDroppedUrl(
      const gfx::PointF& drop_position) = 0;

  // Read the latest state.
  virtual const toolbar_ui_api::mojom::ToolbarState& GetState() const = 0;
};

// A view that displays one or more adjacent controls on the toolbar as a single
// WebView. Which controls are displayed is controlled by the IsWebUI*Enabled()
// series of methods declared in chrome/browser/ui/ui_features.h. Enabling
// features to display toolbar components that are non-adjacent will result in
// incorrect display order of buttons on the toolbar.
class WebUIToolbarWebView
    : public views::View,
      public views::FocusChangeListener,
      public content::WebContentsObserver,
      public toolbar_ui_api::ToolbarUIService::ToolbarUIServiceDelegate,
      public ToolbarController::WebUIToolbarControllerDelegate,
      public browser_controls_api::BrowserControlsService::
          BrowserControlsServiceDelegate,
      public WebUIToolbarUI::DependencyProvider,
      public WebUIToolbarControlDelegate,
      public webui_toolbar::IconTable::Delegate {
  METADATA_HEADER(WebUIToolbarWebView, views::View)

 public:
  // `location_bar` may be null; `pane` may be null in tests.
  WebUIToolbarWebView(BrowserWindowInterface* browser,
                      chrome::BrowserCommandController* controller,
                      std::unique_ptr<WebUILocationBar> location_bar,
                      views::AccessiblePaneView* pane);
  WebUIToolbarWebView(const WebUIToolbarWebView&) = delete;
  WebUIToolbarWebView& operator=(const WebUIToolbarWebView&) = delete;
  ~WebUIToolbarWebView() override;

  ReloadControl* GetReloadControl();
  WebUIPinnedToolbarActions* GetPinnedToolbarActions() {
    return &pinned_toolbar_actions_;
  }
  AvatarToolbarButtonInterface* GetAvatarToolbarButtonInterface();
  MediaToolbarButton* GetMediaToolbarButton();
  WebUIAppMenuControl* GetAppMenuControl() { return &app_menu_control_; }
  ExtensionsContainerViews* extensions_container_views();
  const WebUIAppMenuControl* GetAppMenuControl() const {
    return &app_menu_control_;
  }
  WebUIOverflowButton& overflow_button_for_testing() {
    return overflow_button_;
  }
  WebUISplitTabsControl& split_tabs_control_for_testing() {
    return split_tabs_control_;
  }
  WebUIBatterySaverControl& battery_saver_control_for_testing() {
    return battery_saver_control_;
  }

  void SetIsMaximizedOrFullscreen(bool maximized_or_fullscreen);
  void SetBackForwardEnabled(int command_id, bool enabled);
  void SetForwardVisible(bool visible);
  glic::ToolbarGlicButtonInterface* GetGlicControl() { return &glic_control_; }
  WebUIGlicActorTaskIconControl* GetGlicActorTaskIconControl() {
    return &glic_actor_task_icon_control_;
  }

  // Cleans up UI dependencies and destroys the hosted WebContents.
  // Called early during window teardown (forwarded via
  // ToolbarView::DestroyWebUIToolbarWebContents) as well as in the destructor.
  void DestroyWebContents();

  // Called by the owner (e.g. `ToolbarView::Init()`) once all toolbar
  // components needed by `WebUIToolbarUI::Init()` (such as the location bar)
  // have been initialized. Triggers `MaybeInitWebUI()`, which initializes the
  // WebUI immediately if its navigation has already finished and committed, or
  // defers initialization until `DidFinishNavigation()`.
  void ToolbarInitialized();

  // May be nullptr.
  WebUILocationBar* GetLocationBar() { return location_bar_.get(); }

  // WebUIToolbarUI::DependencyProvider:
  base::WeakPtr<DependencyProvider> GetWeakPtr() override;
  browser_controls_api::BrowserControlsService::BrowserControlsServiceDelegate*
  GetBrowserControlsDelegate() override;
  toolbar_ui_api::ToolbarUIService::ToolbarUIServiceDelegate*
  GetToolbarUIServiceDelegate() override;
  std::unique_ptr<toolbar_ui_api::ToolbarStateFetcher> GetToolbarStateFetcher()
      override;
  std::unique_ptr<toolbar_ui_api::IconTableFetcher> GetIconTableFetcher()
      override;
  CommandUpdater* GetCommandUpdater() override;
  OmniboxController* GetOmniboxController() override;

  // ToolbarUIService::ToolbarUIServiceDelegate:
  void HandleContextMenu(toolbar_ui_api::mojom::ContextMenuType menu_type,
                         const gfx::RectF& bounds_in_css_pixels,
                         ui::mojom::MenuSourceType source,
                         std::optional<uint32_t> show_menu_token) override;
  void ShowOverflowMenu(
      std::vector<toolbar_ui_api::mojom::OverflowMenuItemPtr> controls,
      const gfx::RectF& bounds_in_css_pixels,
      ui::mojom::MenuSourceType source,
      toolbar_ui_api::mojom::ToolbarUIService::ShowOverflowMenuCallback
          callback) override;
  void ShowContentSettingsBubble(
      ::toolbar_ui_api::mojom::ContentSettingImageType type,
      bool is_pointer_interaction,
      toolbar_ui_api::mojom::ToolbarUIService::ShowContentSettingsBubbleCallback
          callback) override;
  void OnContentSettingImagePointerDown(
      ::toolbar_ui_api::mojom::ContentSettingImageType type) override;
  void OnPageActionClick(
      ::toolbar_ui_api::mojom::PageActionId action_id,
      ::toolbar_ui_api::mojom::PageActionTrigger trigger,
      ::toolbar_ui_api::mojom::ToolbarUIService::OnPageActionClickCallback
          callback) override;
  void OnPageActionChipShowingChanged(
      ::toolbar_ui_api::mojom::PageActionId action_id,
      bool is_showing,
      ::toolbar_ui_api::mojom::ToolbarUIService::
          OnPageActionChipShowingChangedCallback callback) override;
  void OnPageInitialized() override;
  void InvokePinnedToolbarAction(
      toolbar_ui_api::mojom::PinnedToolbarAction action_id) override;
  void OnLocationBarFocusWithinChanged(
      toolbar_ui_api::mojom::LocationBarFocusWithin focus_within) override;
  void MovePinnedToolbarAction(
      toolbar_ui_api::mojom::PinnedToolbarAction action_id,
      int32_t target_index) override;
  void MovePinnedToolbarActionBy(
      toolbar_ui_api::mojom::PinnedToolbarAction action_id,
      int32_t delta) override;
  void MoveExtensionAction(const std::string& extension_id,
                           int32_t target_index) override;
  void MoveExtensionActionBy(const std::string& extension_id,
                             int32_t delta) override;
  void OnLhsChipMousePressed(
      toolbar_ui_api::mojom::LhsChipIdentifier identifier,
      bool is_middle_click) override;
  void OnLhsChipClicked(toolbar_ui_api::mojom::LhsChipIdentifier identifier,
                        bool is_mouse_interaction,
                        uint32_t state_token) override;
  void OnLhsChipPointerEntered(
      toolbar_ui_api::mojom::LhsChipIdentifier identifier) override;
  void OnLhsChipPointerExited(
      toolbar_ui_api::mojom::LhsChipIdentifier identifier) override;
  void OnLhsChipExpandAnimationEnded(
      toolbar_ui_api::mojom::LhsChipIdentifier identifier) override;
  void OnLhsChipCollapseAnimationEnded(
      toolbar_ui_api::mojom::LhsChipIdentifier identifier) override;
  void OnLhsChipDrag(toolbar_ui_api::mojom::LhsChipIdentifier identifier,
                     ui::mojom::DragEventSource source) override;
  void OnHomeButtonDropUrl() override;
  void OnHomeButtonDropFile(const gfx::PointF& drop_position) override;
  void OnHomeButtonDropText(const std::string& text) override;
  void OnToolbarDropUrl() override;
  void OnToolbarDropText(const std::string& text) override;
  void OnToolbarDropFile(const gfx::PointF& drop_position) override;
  base::expected<std::monostate, mojo_base::mojom::ErrorPtr> OnOmniboxAction(
      toolbar_ui_api::mojom::OmniboxActionPtr action) override;
  void ShowAvatarMenu() override;
  void SetAvatarButtonHovered(bool hovered) override;
  void SetAvatarButtonFocused(bool focused) override;
  void SetAvatarButtonIPHPromoShowing(bool showing) override;
  void OnAppMenuFocusChanged(bool focused) override;
  void ExecuteExtensionAction(
      extensions_bar::mojom::ExtensionActionIdPtr id) override;
  void ShowExtensionContextMenu(extensions_bar::mojom::ExtensionActionIdPtr id,
                                ui::mojom::MenuSourceType source) override;
  void UpdateExtensionHoverCard(
      const std::optional<std::string>& extension_id,
      toolbar_ui_api::mojom::ExtensionHoverCardUpdateType update_type) override;
  base::expected<toolbar_ui_api::mojom::AdjustOmniboxTextForCopyResultPtr,
                 mojo_base::mojom::ErrorPtr>
  AdjustOmniboxTextForCopy(const std::u16string& text,
                           int32_t selection_start) override;
  void OnPerformanceInterventionButtonClicked() override;
  void OnMediaButtonClicked() override;
  void OnGlicButtonClicked() override;
  void OnGlicActorTaskIconClicked() override;

  // BrowserControlsService::BrowserControlsServiceDelegate:
  void PermitLaunchUrl() override;
  base::TimeTicks GetNavigationStartTicks() const override;

  // views::View:
  void AddedToWidget() override;
  void RemovedFromWidget() override;
  void OnThemeChanged() override;
  gfx::Size GetMinimumSize() const override;
  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override;
  void OnBoundsChanged(const gfx::Rect& previous_bounds) override;
  void PreferredSizeChanged() override;
  void OnBlur() override;

  // views::FocusChangeListener:
  void OnWillChangeFocus(views::View* focused_before,
                         views::View* focused_now) override;
  void OnKeyboardAccessibleChanged(bool keyboard_accessible) override;

  // content::WebContentsObserver:
  void DidStartNavigation(
      content::NavigationHandle* navigation_handle) override;
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;
  void DidFirstVisuallyNonEmptyPaint() override;
  void PrimaryMainFrameRenderProcessGone(
      base::TerminationStatus status) override;

  // ToolbarController::WebUIToolbarControllerDelegate:
  bool IsOverflowed(
      ui::ElementIdentifier identifier,
      const views::ProposedLayout* proposed_layout) const override;
  bool IsEnabled(ui::ElementIdentifier identifier) const override;
  void OverflowButtonClicked(ui::ElementIdentifier identifier) override;

  // webui_toolbar::IconTable::Delegate:
  const ui::ColorProvider* GetColorProvider() const override;
  float GetScaleFactor() const override;

  // Returns the FlexSpecification for determining the size of `this`. The
  // returned value must not outlive `this`, since it includes a bound callback.
  //
  // `navigation_button_flex_order` and `location_bar_flex_order` are the
  // FlexLayout orders that would be used by the home and forward buttons and
  // the non-WebUI views for the location bar, respectively, if WebUI controls
  // are not enabled. Note that `navigation_button_flex_order` is actually
  // between the home and forward button orders, so it's the right order if
  // only one of the two is being handled by WebUI.
  //
  // The WebUI toolbar is a single View within the toolbar's FlexLayout object
  // so can have only a single order/priority in any single layout call by the
  // FlexLayout. However, it can contain elements that should have
  // non-consecutive priorities when it comes to using available horizontal
  // space in the toolbar to reach their preferred sizes. To handle this, the
  // FlexSpecification uses a vector of RuleAndPredicates to determine which
  // single order to use for the WebUIToolbarWebView as a whole.
  //
  // When there's not a lot of space, the WebUIToolbarWebView as a whole uses
  // `location_bar_flex_order` (the higher priority one), to try and claim as
  // much space for the location bar as it can. When there's enough space to fit
  // the location bar at its preferred width, the WebUIToolbarWebView uses
  // `navigation_button_flex_order`, and returns a FlexLayoutRule that forces
  // the location bar to always be at least its preferred width, even when
  // calculating the minimum size.
  //
  // If features::IsWebUIToolbarFullyEnabled() is true, which means the WebUI
  // toolbar is managing all controls, then this method must not be called,
  // since layout will be handled in Javascript, instead of by FlexLayout.
  views::FlexSpecification GetFlexSpecification(
      int navigation_button_flex_order,
      int location_bar_flex_order);

  // Focuses `web_view_` (via `pane_->SetPaneFocus()` when `pane_` is set, or
  // `web_view_->RequestFocus()` otherwise) and directs JS focus to the first
  // focusable toolbar control via our own Mojo interface (rather than asking
  // Blink) so `keyboard_navigable` is updated and flushed ahead of the focus
  // request. Recording `kFirstFocusable` before Views focus changes also
  // prevents `OnInternalWebViewFocused()` from restoring `location_bar_` focus
  // (such as marking `IsFocusWithin()` true when DOM focus was previously
  // inside the location bar).
  void FocusFirstFocusable();

  // Called upon receiving focus due to IDC_FOCUS_NEXT_PANE & friends to
  // adjust JS focus appropriately. Unlike `FocusFirstFocusable()`, it doesn't
  // prefer the first focusable element, but rather the location bar, even
  // opening zero-suggest.
  void AdjustForPaneFocus();

  // Special path for omnibox context menu, since it needs the `params`.
  void HandleOmniboxContextMenu(const gfx::Point& point,
                                ui::mojom::MenuSourceType source_type,
                                content::ContextMenuParams params);

  void EnsureWidgetActive();

  // Called by the internal WebView when it gains views focus. Delivers a focus
  // request that was waiting for views focus, if any, or notifies
  // `location_bar_`.
  void OnInternalWebViewFocused();

  // Returns whether `point`, in `this`'s coordinates, lies in a part of the
  // WebUI toolbar that is not covered by an interactive control, and should
  // therefore be treated as part of the window caption. This mirrors how the
  // native toolbar treats its empty space when the vertical tab strip is shown,
  // so that window dragging, double-click and the system context menu behave
  // the same. The draggable area is declared by the WebUI through the
  // `app-region` CSS property.
  bool IsPositionInWindowCaption(const gfx::Point& point) const;

  // Updates the area of the WebUI, in the internal WebView's coordinates, that
  // is declared draggable via `app-region`. Called by the internal WebView.
  void SetDraggableRegion(SkRegion draggable_region);

  // Enables collecting the WebUI's draggable regions. They are only needed
  // while IsPositionInWindowCaption() is used, i.e. while the vertical tab
  // strip is shown, so the owner enables them only then.
  void SetDraggableRegionsEnabled(bool enabled);

  void SetDidFirstNonEmptyPaintCallbackForTesting(base::OnceClosure callback);
  // Overrides the TickClock used by `this` until the returned
  // ScopedClosureRunner is destroyed; `clock` must outlive the runner.
  [[nodiscard]] base::ScopedClosureRunner SetTickClockForTesting(
      const base::TickClock* clock);
  views::WebView* GetWebViewForTesting();
  WebUIPerformanceInterventionControl*
  GetPerformanceInterventionControlForTesting() {
    return &performance_intervention_control_;
  }
  bool IsPendingForTesting() const {
    return initialization_state_ == InitializationState::kPending;
  }

  // Returns whether a focus request from `OnFocusRequested()` has not yet been
  // handed to the WebUI, see `MaybeFlushPendingFocusRequest()`.
  bool HasPendingFocusRequestForTesting() const {
    return pending_focus_request_.has_value();
  }

  // Defers `OnPageInitialized()` until the returned runner is run or
  // destroyed, keeping the toolbar in `InitializationState::kPending`. Useful
  // for deterministically testing events (such as window activation or frame
  // updates) that race with initial WebUI page load during startup.
  [[nodiscard]] base::ScopedClosureRunner HoldPageInitializationForTesting();

  // Returns the current width of the WebUI location bar. Does this by computing
  // the layout, given the current WebUI toolbar size, rather than by inspecting
  // any location bar state. May only be called when the WebUI location bar is
  // enabled.
  int GetLocationBarWidthForTesting() const;

  WebUIToolbarUI* GetWebUIToolbarUIForTesting() const {
    return GetWebUIToolbarUI();
  }

  // Synchronously performs the state push that PostPushToolbarState() has
  // coalesced into a pending task, if any.
  void FlushPendingToolbarState();

 private:
  FRIEND_TEST_ALL_PREFIXES(WebUIToolbarWebViewBrowserTest,
                           StatePushNotDeferredMoreThan100ms);
  FRIEND_TEST_ALL_PREFIXES(WebUIToolbarWebViewPixelBrowserTest,
                           CheckReloadButtonColor);
  FRIEND_TEST_ALL_PREFIXES(WebUIToolbarWebViewPixelBrowserTest,
                           CheckBackButtonColor);
  FRIEND_TEST_ALL_PREFIXES(WebUIToolbarWebViewPixelBrowserTest,
                           CheckForwardButtonColor);
  FRIEND_TEST_ALL_PREFIXES(WebUIToolbarWebViewPixelBrowserTest,
                           CheckSplitTabsButtonColor);
  FRIEND_TEST_ALL_PREFIXES(WebUIToolbarWebViewPixelBrowserTest,
                           CheckHomeButtonColor);
  FRIEND_TEST_ALL_PREFIXES(WebUIToolbarWebViewPixelBrowserTest,
                           CheckBatterySaverButtonShowHide);
  FRIEND_TEST_ALL_PREFIXES(WebUIToolbarWebViewSplitTabsBrowserTest,
                           CheckSplitTabsButtonSourceType);
  FRIEND_TEST_ALL_PREFIXES(WebUIToolbarRightClickContextMenuTest,
                           RightClickShowsContextMenu);
  FRIEND_TEST_ALL_PREFIXES(WebUIToolbarWebViewHomeButtonBrowserTest,
                           LongPressHomeButton);
  FRIEND_TEST_ALL_PREFIXES(WebUIToolbarWebViewHomeButtonBrowserTest,
                           PressAndDragDownHomeButton);
  FRIEND_TEST_ALL_PREFIXES(WebUIToolbarButtonPressAndDragTest,
                           PressAndDragDown);
  FRIEND_TEST_ALL_PREFIXES(WebUIAppMenuBrowserTest, AppMenuState);
  FRIEND_TEST_ALL_PREFIXES(WebUIToolbarWebViewHomeButtonBrowserTest,
                           DropFileOnHomeButtonAndUndo);
  FRIEND_TEST_ALL_PREFIXES(WebUIToolbarWebViewPixelBrowserTest,
                           BackForwardButtonsModifierClick);
  FRIEND_TEST_ALL_PREFIXES(WebUIToolbarSurfaceSyncBrowserTest,
                           SetsDeadlineOnInit);
  FRIEND_TEST_ALL_PREFIXES(WebUIHomeControlInteractiveUiTest,
                           LongPressHomeButton);
  FRIEND_TEST_ALL_PREFIXES(HomeButtonUiTest, ShowMenu);
  friend class WebUIHomeControlTestBase;
  friend class WebUIToolbarWebViewTestBase;
  friend class WebUIToolbarWebViewBrowserTest;
  friend class WebUIToolbarWebViewInteractiveUiTest;

  // Tracks the hold lifecycle for `HoldPageInitializationForTesting()` in
  // progression order: `kNotHeld` -> `kAwaitingPageInit` (when the hold is
  // placed) -> `kPageInitHeld` (once `OnPageInitialized()` arrives; reverts to
  // `kAwaitingPageInit` on navigation or crash). Releasing the hold returns to
  // `kNotHeld`, and `DestroyWebContents()` transitions any state to
  // `kDestroyed`.
  enum class PageInitHoldState {
    // Normal operation; `OnPageInitialized()` runs immediately.
    kNotHeld,

    // `HoldPageInitializationForTesting()` was called; waiting for
    // `OnPageInitialized()` on the current page.
    kAwaitingPageInit,

    // `OnPageInitialized()` arrived while held and is deferred until release.
    kPageInitHeld,

    // Terminal state after `DestroyWebContents()`; initialization cannot run.
    kDestroyed,
  };

  // WebUIToolbarControlDelegate:
  BrowserWindowInterface* GetBrowser() override;
  chrome::BrowserCommandController* GetCommandController() override;
  views::View* GetView() override;
  views::View* GetInternalWebView() override;
  content::WebContents* GetWebContents() override;
  void AnnounceAlert(const std::u16string& announcement) override;
  webui_toolbar::IconTable& GetIconTable() override;
  void OnPreferredSizeChanged() override;
  void OnReloadControlStateChanged(
      toolbar_ui_api::mojom::ReloadControlStatePtr state) override;
  void OnSplitTabsControlStateChanged(
      toolbar_ui_api::mojom::SplitTabsControlStatePtr state) override;
  void OnBackForwardStateChanged() override;
  void OnHomeControlStateChanged(
      toolbar_ui_api::mojom::HomeControlStatePtr state) override;
  void OnPerformanceInterventionControlStateChanged(
      toolbar_ui_api::mojom::PerformanceInterventionControlStatePtr state)
      override;
  void OnAppMenuControlStateChanged(
      toolbar_ui_api::mojom::AppMenuControlStatePtr state) override;
  void OnOverflowButtonControlStateChanged(
      toolbar_ui_api::mojom::OverflowButtonControlStatePtr state) override;
  void OnBatterySaverControlStateChanged(
      toolbar_ui_api::mojom::BatterySaverControlStatePtr state) override;
  void OnOmniboxViewStateChanged(
      toolbar_ui_api::mojom::OmniboxViewStatePtr state) override;
  void OnLocationBarFlagsChanged(
      toolbar_ui_api::mojom::LocationBarFlagsPtr state) override;
  void OnSelectedKeywordChanged(
      toolbar_ui_api::mojom::SelectedKeywordStatePtr state) override;
  void OnLhsChipsStateChanged(
      toolbar_ui_api::mojom::LhsChipsStatePtr state) override;
  void OnPinnedToolbarActionsStateChanged(
      std::vector<toolbar_ui_api::mojom::PinnedToolbarActionStatePtr> state)
      override;
  void OnExtensionsStateChanged(
      std::vector<extensions_bar::mojom::ExtensionActionInfoPtr> state)
      override;
  void OnContentSettingChanged(
      std::vector<toolbar_ui_api::mojom::ContentSettingImageStatePtr> state)
      override;
  void OnPageActionChanged(
      std::vector<toolbar_ui_api::mojom::PageActionStatePtr> state) override;
  const toolbar_ui_api::mojom::ToolbarState& GetState() const override;
  void OnAvatarControlStateChanged(
      toolbar_ui_api::mojom::AvatarControlStatePtr state) override;
  void OnMediaControlStateChanged(
      toolbar_ui_api::mojom::MediaControlStatePtr state) override;
  void OnGlicButtonStateChanged(
      toolbar_ui_api::mojom::GlicButtonStatePtr state) override;
  void OnGlicActorTaskIconStateChanged(
      toolbar_ui_api::mojom::GlicActorTaskIconStatePtr state) override;
  void OnFocusRequested(
      toolbar_ui_api::mojom::FocusRequestTarget target) override;
  void OnPaneFocusRequested(
      views::AccessiblePaneView* pane,
      toolbar_ui_api::mojom::FocusRequestTarget target) override;
  void FocusOut(bool reverse) override;
  std::optional<GURL> ConsumeDroppedUrl(
      const gfx::PointF& drop_position) override;

  toolbar_ui_api::mojom::ToolbarStatePtr GetToolbarState();

  void OnKeyboardNavigableMaybeChanged();
  void OnPaneHasFocusChanged(bool);

  // Reloads the WebUI toolbar to recover from crashes or unresponsiveness.
  void RecoverFromRendererCrashOrUnresponsiveness();

  // Tracks the initialization stages.
  enum class InitializationState {
    // Created but initialization not yet started.
    kUninitialized,

    // Initialization started but not yet complete.
    kPending,

    // WebUI is ready and controls are initialized.
    kInitialized,
  };

  void SetInitializationState(InitializationState new_state);
  void ResetInitializationForNewDocument();

  // Applies the specified surface synchronization deadline in frames to both
  // the toolbar and the active main content's RenderWidgetHostView.
  void SetSurfaceSyncDeadline(std::optional<uint32_t> deadline_in_frames);

  // Resolves the initial deadline from features and applies it if enabled and
  // first visually non-empty paint has not yet completed.
  void ApplyInitialSurfaceSyncDeadline();

  // Keeps the toolbar renderer visible until its first visually non-empty paint
  // completes, if enabled by feature params. Called from AddedToWidget() once
  // attached to a widget and before BrowserView::Show().
  void MaybeKeepPageVisibleUntilFirstPaint();

  // WebUIToolbarControlDelegate:
  WebUIToolbarUI* GetWebUIToolbarUI() const override;

  void OnTouchUiChanged();
  // Updates `controls_appear_inactive` in the toolbar state when the widget's
  // paint-as-active state changes.
  void OnPaintAsActiveChanged();
  void PostPushToolbarState();
  void MaybeInitializePageDependentControls();
  void PushToolbarState();
  // Initializes `WebUIToolbarUI` once both `is_toolbar_initialized_` and
  // `is_webui_navigation_finished_` are true.
  void MaybeInitWebUI();
  toolbar_ui_api::mojom::BackForwardControlStatePtr GetBackForwardState() const;

  // Which buttons have overflowed, and the size of the location bar, if
  // applicable. Allows ComputeLayout() to be const, and usable both for
  // computing putative sizes during layout, and updating which buttons have
  // overflowed when the View is actually resized.
  //
  // Note that if `is_webui_toolbar_fully_enabled_` is true, the logic to
  // calculate `is_*_overflowed` values is not accurate, and what has overflowed
  // should only computed in Javascript.
  //
  // TODO(crbug.com/538175276): When `is_webui_toolbar_fully_enabled_` is true,
  // perform all layout in Javascript, and don't even populate this structure.
  struct ButtonOverflowInfo {
    bool is_forward_button_overflowed = false;
    bool is_home_button_overflowed = false;

    int location_bar_width = 0;
  };

  // Computes the layout of elements displayed in the toolbar such that they fit
  // in the available width, if possible. If `width` is 0, returns the min size,
  // if it's unbounded, returns the size needed to everything. Returns the
  // actual size <= the passed in `available_width` that `this` can usefully
  // use.
  //
  // If `button_overflow_info` is non-null, writes which buttons should be
  // overflowed to it.
  //
  // `force_location_bar` forces the location bar to be at least its preferred
  // width, if enabled.
  //
  // If `is_webui_toolbar_fully_enabled_` is true and `available_width` is
  // bounded, elements that Javascript may overflow (split tabs, avatar,
  // forward, and home buttons, pinned toolbar actions, and extension actions)
  // may not be included in the computed size, but the overflow button is.
  // Note that the location bar will consume any remaining `available_width`
  // and hence the returned size will always be >= `available_width`.
  gfx::Size ComputeLayout(views::SizeBound available_width,
                          ButtonOverflowInfo* button_overflow_info = nullptr,
                          bool force_location_bar = false) const;

  // Uses ComputeLayout() to figure out which buttons should be moved to the
  // overflow menu, given current dimensions, and informs those buttons that
  // they should not be on the overflow menu. Should be called on bounds
  // changes, and when a button is pinned/unpinned or its desired visibility
  // state changes for any other reason.
  void UpdateButtonOverflowState();

  // The FlexRule callback used to create a FlexSpecification that computes the
  // size to use given the provided bounds. This returns what the actual size
  // would be given `bounds`, but does not change internal state or hide any
  // overflowed buttons, since this does not indicate an actual change in the
  // size of the toolbar. Due to that, it neither reads nor writes the overflow
  // state of any buttons, though it does rely on calculating how many buttons
  // would be hidden if the provided bounds were all the available space.
  //
  // `force_location_bar` forces the location bar to be at least its preferred
  // width, if enabled.
  gfx::Size FlexLayoutRule(bool force_location_bar,
                           const views::View*,
                           const views::SizeBounds& bounds);

  // The RuleEnabledPredicate used for the higher-priority rule (lower order) in
  // the multi-order FlexSpecification. Returns true to enable the rule, false
  // if the lower-priority rule should be used instead, given `bounds`.
  bool RuleEnabledPredicate(int current_flex_order,
                            const views::SizeBounds& bounds);

  // Converts bounding rectangle coordinates in CSS pixels relative to the
  // viewport origin into absolute screen rectangle coordinates in DIPs.
  gfx::Rect ConvertBoundsFromCssPixelsToScreenCoords(
      const gfx::RectF& bounds_in_css_pixels) const;

  // Records `target` as the pending focus request and focuses `web_view_`,
  // with `pane->SetPaneFocus()` if `pane` is non-null.
  void RequestFocusForTarget(views::AccessiblePaneView* pane,
                             toolbar_ui_api::mojom::FocusRequestTarget target);

  // Returns whether `pending_focus_request_` is ready to be handed to the WebUI
  // once any pending `PushToolbarState()` completes.
  bool IsPendingFocusRequestReady() const;

  // Hands `pending_focus_request_` to the WebUI if the page is initialized,
  // the WebView holds views focus, and no `PushToolbarState()` is pending. If
  // the page is initialized but focus is elsewhere and not set to come back to
  // the WebView on its own, the request is stale and dropped. Otherwise it is
  // left pending.
  void MaybeFlushPendingFocusRequest();

  // Releases a hold from `HoldPageInitializationForTesting()` and runs any
  // deferred `OnPageInitialized()` call.
  void ReleaseHeldPageInitializationForTesting();

  // Whether all controls are being managed by WebUI.
  const bool is_webui_toolbar_fully_enabled_ =
      features::IsWebUIToolbarFullyEnabled();

  // The most recent ToolbarState, consisting of the state of all
  // controls managed by the toolbar. This may or may not have been sent to
  // `web_ui`. If this state has not yet been sent, then there must be a pending
  // PushToolbarState() call.
  toolbar_ui_api::mojom::ToolbarState last_queued_state_;

  InitializationState initialization_state_ =
      InitializationState::kUninitialized;

  // The WebView displaying the toolbar. Initialized during construction, and
  // not modified afterwards. Cannot be null.
  raw_ptr<WebUIToolbarInternalWebView> web_view_;

  // The area of the WebUI, in `web_view_`'s coordinates, declared draggable via
  // the `app-region` CSS property. Only collected while the vertical tab strip
  // is shown, and reset when it's hidden or the renderer goes away.
  std::optional<SkRegion> draggable_region_;

  const raw_ptr<BrowserWindowInterface> browser_;
  const raw_ptr<chrome::BrowserCommandController> controller_;

  // Used to handle clicks from the overflow menu, through the
  // ToolbarUIServiceDelegate interface. Once the overflow menus are converted
  // to use WebUI themselves, this should no longer be needed.
  std::unique_ptr<browser_controls_api::BrowserControlsAdapterImpl>
      browser_controls_adapter_;

  // Navigates the current tab to URLs and text dropped on the toolbar.
  std::unique_ptr<webui_toolbar::WebUIToolbarDropNavigator> drop_navigator_;

  webui_toolbar::IconTable icon_table_;

  // Classes that manage individual controls. They are responsible for informing
  // `this` when the state of the control changes. Though most are statically
  // declared here, they should not be active unless their Init() method is called
  // which is only done if their corresponding feature flag is enabled.
  WebUIReloadControl reload_control_;
  WebUISplitTabsControl split_tabs_control_;
  WebUIHomeControl home_control_;
  WebUIPerformanceInterventionControl performance_intervention_control_;
  WebUIAppMenuControl app_menu_control_;
  WebUIBatterySaverControl battery_saver_control_;
  WebUIAvatarToolbarButton avatar_control_;
  WebUIMediaToolbarButton media_control_;
  WebUIGlicControl glic_control_;
  WebUIGlicActorTaskIconControl glic_actor_task_icon_control_;
  // This is null if WebUILocationBar is off, or the window is in one of the
  // modes (e.g. popup) that don't use it yet.
  std::unique_ptr<WebUILocationBar> location_bar_;
  WebUIToolbarExtensionsContainerWrapper extensions_container_;
  WebUIBackForwardControl back_control_;
  WebUIBackForwardControl forward_control_;
  WebUIPinnedToolbarActions pinned_toolbar_actions_;
  WebUIOverflowButton overflow_button_;

  raw_ptr<const base::TickClock> clock_;
  base::OnceClosure did_first_non_empty_paint_callback_;
  // Seeded from CompletedFirstVisuallyNonEmptyPaint() on WebContents adoption
  // and set by DidFirstVisuallyNonEmptyPaint().
  bool has_finished_first_non_empty_paint_ = false;
  // Keeps the toolbar renderer visible until first visually non-empty paint
  // completes, so native window occlusion cannot stop it from submitting its
  // first frame while InitialWebUISurfaceSync is waiting. Released in
  // DidFirstVisuallyNonEmptyPaint() (and safely invalidated if the owned
  // WebContents is destroyed earlier).
  base::ScopedClosureRunner keep_page_visible_;

  // How many times the toolbar WebUI has crashed. Cleared after 10s has passed
  // without a crash.
  uint32_t crash_count_ = 0;

  base::TimeTicks last_crash_time_;

  // When the currently pending state push (if any) was first posted by
  // PostPushToolbarState(). Used to bound how long repeated state updates can
  // keep deferring the push. Only meaningful while a push is pending.
  base::TimeTicks pending_state_push_start_time_;

  base::CallbackListSubscription touch_ui_subscription_;
  base::CallbackListSubscription paint_as_active_subscription_;

  // True if the window is maximized or fullscreen.
  bool window_is_maximized_or_fullscreen_ = false;

  // Tracks if synchronous sub-controls have been initialized once.
  bool sub_controls_initialized_ = false;

  // True once the WebUI page navigation has finished and committed.
  bool is_webui_navigation_finished_ = false;

  // True once the owner has called `ToolbarInitialized()`, i.e. all
  // dependencies needed by `WebUIToolbarUI::Init()` are ready.
  bool is_toolbar_initialized_ = false;

  std::unique_ptr<content::ScopedAccessibilityMode> scoped_accessibility_mode_;

  // Focus request not yet delivered to the WebUI, because the page is not
  // initialized yet, the WebView does not hold views focus yet (e.g. the widget
  // is inactive and focus is only stored until activation), or a state push is
  // still pending. See `MaybeFlushPendingFocusRequest()` and
  // `OnWillChangeFocus()`.
  std::optional<toolbar_ui_api::mojom::FocusRequestTarget>
      pending_focus_request_;
  bool in_focus_request_ = false;

  // True while `EnsureWidgetActive()` is activating the browser widget prior to
  // opening a menu.
  bool activating_for_menu_ = false;

  // Tracks whether `HoldPageInitializationForTesting()` is holding
  // `OnPageInitialized()` and whether a call arrived while held.
  PageInitHoldState page_init_hold_for_testing_ = PageInitHoldState::kNotHeld;

  base::ScopedObservation<views::FocusManager, views::FocusChangeListener>
      focus_manager_observation_{this};
  raw_ptr<views::AccessiblePaneView> pane_ = nullptr;
  base::CallbackListSubscription pane_subscription_;

  base::WeakPtrFactory<DependencyProvider> weak_factory_{this};

  // This WeakPtrFactory is used to keep tabs on pending state pushes, and then
  // used to cancel them if the state is later updated again before we post a
  // later PushToolbarState().
  base::WeakPtrFactory<WebUIToolbarWebView> state_push_weak_ptr_factory_{this};

  base::WeakPtrFactory<WebUIToolbarWebView> weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_UI_VIEWS_TOOLBAR_WEBUI_TOOLBAR_WEB_VIEW_H_
