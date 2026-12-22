// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_FRAME_BROWSER_VIEW_H_
#define CHROME_BROWSER_UI_VIEWS_FRAME_BROWSER_VIEW_H_

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/callback_list.h"
#include "base/containers/enum_set.h"
#include "base/gtest_prod_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "build/build_config.h"
#include "chrome/browser/ui/bookmarks/bookmark_bar.h"
#include "chrome/browser/ui/bookmarks/bookmark_bar_controller.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/download_close_type.h"
#include "chrome/browser/ui/global_error/global_error_observer.h"
#include "chrome/browser/ui/immersive/immersive_mode_controller.h"
#include "chrome/browser/ui/tabs/organizer/organizer_panel_controller.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state_controller.h"
#include "chrome/browser/ui/translate/partial_translate_bubble_model.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/browser/ui/views/frame/browser_widget.h"
#include "chrome/browser/ui/views/frame/contents_container_view.h"
#include "chrome/browser/ui/views/frame/layout/browser_view_layout_params.h"
#include "chrome/browser/ui/views/frame/shadow_overlay_view.h"
#include "chrome/browser/ui/views/frame/tab_strip_region_view.h"
#include "chrome/browser/ui/views/frame/vertical_tab_strip_background_blur_backdrop.h"
#include "chrome/browser/ui/views/tabs/tab.h"
#include "chrome/browser/ui/webui/tab_search/tab_search.mojom.h"
#include "chrome/common/buildflags.h"
#include "components/apps/link_capturing/intent_picker_info.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "components/infobars/core/infobar_container.h"
#include "components/user_education/common/feature_promo/feature_promo_handle.h"
#include "components/viz/common/frame_timing_details.h"
#include "content/public/browser/desktop_capture_pip_utils.h"
#include "content/public/browser/page_user_data.h"
#include "content/public/browser/permission_controller.h"
#include "content/public/browser/permission_result.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "third_party/blink/public/common/permissions/permission_utils.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/identifier/typed_identifier.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/mojom/window_open_disposition.mojom-forward.h"
#include "ui/base/mojom/window_show_state.mojom-forward.h"
#include "ui/base/pointer/touch_ui_controller.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/webview/unhandled_keyboard_event_handler.h"
#include "ui/views/interaction/view_subregion_anchor.h"
#include "ui/views/widget/widget_delegate.h"
#include "ui/views/widget/widget_observer.h"
#include "ui/views/window/client_view.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ui/compositor/compositor_metrics_tracker.h"
#endif

// NOTE: For more information about the objects and files in this directory,
// view: http://dev.chromium.org/developers/design-documents/browser-window

class AccessibilityFocusHighlight;
class BookmarkBarController;
class BookmarkBarView;
class BrowserWindowInterface;
class BrowserViewLayout;
class ContentsContainerView;
class ContentsWebView;
class CustomFloatingCorner;
struct DropData;
class GlobalErrorService;
class InfoBarContainerView;
class LocationBarView;
class MultiContentsView;
class OrganizerTrayView;
class ScrimView;
class SidePanel;
class SidePanelAnimationContentView;
class TabDragTarget;
class TabSearchBubbleHost;
class TabStrip;
class TabStripRegionView;
class ToolbarButtonProvider;
class ToolbarView;
class TopContainerView;
class TopControlsSlideController;
class TopControlsSlideControllerTest;
class VerticalTabStripRegionView;
class WebAppFrameToolbarView;

namespace agents {
class AgentToolbarButtonsContainer;
}  // namespace agents

namespace gfx {
class AnimationRunner;
}  // namespace gfx

namespace tabs {
class TabInterface;
class VerticalTabStripStateController;
}  // namespace tabs

namespace ui {
class NativeTheme;
}  // namespace ui

namespace version_info {
enum class Channel;
}

namespace views {
class LabelButton;
class NativeViewHost;
class WebView;
}  // namespace views

///////////////////////////////////////////////////////////////////////////////
// BrowserView
//
//  A ClientView subclass that provides the contents of a browser window,
//  including the TabStrip, toolbars, download shelves, the content area etc.
//
class BrowserView : public BrowserWindow,
                    public TabStripModelObserver,
                    public ui::AcceleratorProvider,
                    public views::WidgetDelegate,
                    public views::WidgetObserver,
                    public content::WebContentsObserver,
                    public views::ClientView,
                    public infobars::InfoBarContainer::Delegate,
                    public ImmersiveModeController::Observer,
                    public GlobalErrorObserver,
                    public views::FocusChangeListener,
                    public BookmarkBarController::Delegate {
  METADATA_HEADER(BrowserView, views::ClientView)

 public:
  // The name of a key to store on the window handle so that other code can
  // locate this object using just the handle.
  static constexpr char kBrowserViewKey[] = "__BROWSER_VIEW__";

  explicit BrowserView(BrowserWindowInterface* browser);
  BrowserView(const BrowserView&) = delete;
  BrowserView& operator=(const BrowserView&) = delete;
  ~BrowserView() override;

  void SetBrowserWidget(std::unique_ptr<BrowserWidget> widget);
  BrowserWidget* browser_widget() const { return browser_widget_.get(); }

  // Returns a pointer to the BrowserView* interface implementation (an
  // instance of this object, typically) for a given native window, or null if
  // there is no such association.
  //
  // Don't use this unless you only have a NativeWindow. In nearly all
  // situations plumb through browser and use it.
  static BrowserView* GetBrowserViewForNativeWindow(gfx::NativeWindow window);

  // Returns the BrowserView used for the specified Browser.
  static BrowserView* GetBrowserViewForBrowser(
      const BrowserWindowInterface* browser);

  // After calling RevealTopContainerIfNeeded(), there is normally a delay
  // before the tabstrip is hidden. Tests can use this function to disable that
  // delay (and hide immediately).
  static void SetDisableRevealerDelayForTesting(bool disable);

  bool IsLoadingAnimationRunning() const;

  // Returns a BrowserWindowInterface instance of this view.
  BrowserWindowInterface* browser() { return browser_; }
  const BrowserWindowInterface* browser() const { return browser_; }

  Profile* GetProfile() const;

  const TopControlsSlideController* top_controls_slide_controller() const {
    return top_controls_slide_controller_.get();
  }

  // Returns the constraining bounding box that should be used to lay out the
  // FindBar within. This is _not_ the size of the find bar, just the bounding
  // box it should be laid out within. The coordinate system of the returned
  // rect is in the coordinate system of the frame, since the FindBar is a child
  // window.
  gfx::Rect GetFindBarBoundingBox() const;

  // Returns information about elements that want to render in the top window
  // frame area.
  ClientFrameElementInfo GetFrameElementInfo() const;

  // Returns the preferred size of the Web App Frame Toolbar. Used for example
  // to determine the height of the title bar.
  // Returns an empty size if this browser is not for a web app.
  gfx::Size GetWebAppFrameToolbarPreferredSize() const;

  // Adds provided |content| as a child of BrowserView so that layout can be
  // handled by BrowserViewLayout. Used when opening the side panel using
  // SidePanelUI::ShowFrom which animates the side panel content from provided
  // bounds.
  SidePanelAnimationContentView* SetSidePanelAnimationContent(
      std::unique_ptr<SidePanelAnimationContentView> content);
  // Returns side panel content if it is currently parented to the BrowserView.
  SidePanelAnimationContentView* GetSidePanelAnimationContent();

  // Returns all the ContentsContainerViews that belong to this browser.
  std::vector<raw_ptr<ContentsContainerView>> GetContentsContainerViews();

  // Returns the ContentsContainerView for the active tab.
  ContentsContainerView* GetActiveContentsContainerView();

  // Returns the ContentsContainerView that corresponds to `web_contents`.
  // Returns nullptr if there isn't a corresponding ContentsContainerView.
  ContentsContainerView* GetContentsContainerViewFor(
      content::WebContents* web_contents);

  // Container for the tabstrip, toolbar, etc.
  TopContainerView* top_container() { return top_container_; }

  std::optional<int> theme_background_y_offset() const {
    return theme_background_y_offset_;
  }
  void set_theme_background_y_offset(std::optional<int> offset) {
    theme_background_y_offset_ = offset;
  }

#if BUILDFLAG(IS_MAC)
  views::Widget* overlay_widget() { return overlay_widget_.get(); }
  const views::Widget* overlay_widget() const { return overlay_widget_.get(); }

  views::View* overlay_view() { return overlay_view_tracker_.view(); }
  const views::View* overlay_view() const {
    return overlay_view_tracker_.view();
  }

  views::Widget* tab_overlay_widget() { return tab_overlay_widget_.get(); }
  const views::Widget* tab_overlay_widget() const {
    return tab_overlay_widget_.get();
  }

  views::View* tab_overlay_view() { return tab_overlay_view_.get(); }
  const views::View* tab_overlay_view() const {
    return tab_overlay_view_.get();
  }
#endif

  // Reparents the horizontal tab strip back to BrowserView at its original
  // Z-order position.
  void ReparentTabStripToBrowserView();

  // Container for multiple contents container views.
  views::View* contents_container();

  views::View* main_shadow_overlay() { return main_shadow_overlay_; }

  SidePanel* side_panel() { return side_panel_; }

  MultiContentsView* multi_contents_view() { return multi_contents_view_; }

  // Returns either the Horizontal or Vertical TabStrip.
  TabStripRegionView* tab_strip_view() const;

  // Test only function. When the VerticalTabs feature is enabled,
  // `vertical_tab_strip_container_` will have a value for normal tabbed
  // browsers even if it is not the active TabStrip. Prefer to use
  // VerticalTabsBrowserTestMixin or VerticalTabsInteractiveTestMixin to be
  // automatically placed into VerticalTabs mode.
  VerticalTabStripRegionView* vertical_tab_strip_region_view_for_testing()
      const {
    return vertical_tab_strip_region_view_.get();
  }

  // Accessor for the horizontal TabStripRegionView.
  TabStripRegionView* horizontal_tab_strip_region_view_for_testing() const {
    return horizontal_tab_strip_region_view_.get();
  }

  // Accessor for the TabStrip.
  TabStrip* horizontal_tab_strip_for_testing();

  // Returns the agent buttons container hosted in the horizontal tab strip, or
  // nullptr if none exists.
  agents::AgentToolbarButtonsContainer*
  GetTabStripAgentToolbarButtonsContainer();

  // Accessor for the Toolbar.
  const ToolbarView* toolbar() const { return toolbar_; }
  ToolbarView* toolbar() { return toolbar_; }

  // Bookmark bar may be null, for example for pop-ups.
  BookmarkBarView* bookmark_bar() { return bookmark_bar_view_; }

  // Returns the do-nothing view which controls the z-order of the find bar
  // widget relative to views which paint into layers and views which have an
  // associated NativeView. The presence / visibility of this view is not
  // indicative of the visibility of the find bar widget or even whether
  // FindBarController is initialized.
  View* find_bar_host_view() { return find_bar_host_view_; }

  // Accessor for the InfobarContainer.
  InfoBarContainerView* infobar_container() { return infobar_container_; }

  // Accessors for the contents WebView.
  // Will return the single active contents view. If side by side is enabled,
  // it may make more sense to use GetAllVisibleContentsWebViews() depending on
  // the use case.
  ContentsWebView* contents_web_view_for_testing();

  ScrimView* window_scrim_view() { return window_scrim_view_; }

  base::WeakPtr<BrowserView> GetAsWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

  views::LabelButton* GetGlicButton();
  bool IsGlicButtonVisible();

  // Accessor for the BrowserView's TabSearchBubbleHost instance.
  TabSearchBubbleHost* GetTabSearchBubbleHost();

  // Setter for the BrowserView's TabSearchBubbleHost instance.
  void UpdateTabSearchBubbleHost();

  // Returns true if the top UI are visible on screen.
  bool GetTabStripVisible() const;

  // Returns true if the top UI should be drawn.
  // On macOS, it is possible that the top UI is drawn but hidden.
  bool ShouldDrawTabStrip() const;

  // Returns whether a vertical tabstrip should be shown.
  bool ShouldDrawVerticalTabStrip() const;

  // Returns whether the webapp frame toolbar should be drawn.
  bool ShouldDrawWebAppFrameToolbar() const;

  // Returns whether or not strokes should be drawn around and under the tabs.
  bool ShouldDrawTabStrokes() const;

  // Returns whether the vertical tabstrip is collapsed.
  bool IsVerticalTabStripCollapsed() const;

  // Returns true if the profile associated with this Browser window is
  // incognito.
  bool GetIncognito() const;

  // Returns true if the profile associated with this Browser window is in
  // enterprise isolated mode.
  bool GetEnterpriseIsolatedMode() const;

  // Returns true if the profile associated with this Browser window is
  // a guest session.
  bool GetGuestSession() const;

  // Returns true if the profile associated with this Browser window is
  // not incognito or a guest session.
  bool GetRegularOrGuestSession() const;

  // Provides the containing frame with the accelerator for the specified
  // command id. This can be used to provide menu item shortcut hints etc.
  // Returns true if an accelerator was found for the specified |cmd_id|, false
  // otherwise.
  bool GetAccelerator(int cmd_id, ui::Accelerator* accelerator) const;

  // Returns true if the specificed |accelerator| is registered with this view.
  bool IsAcceleratorRegistered(const ui::Accelerator& accelerator);

  // Returns the active WebContents.
  content::WebContents* GetActiveWebContents();

  // Returns true if the Browser object associated with this BrowserView
  // supports tabs, such as all normal browsers, and tabbed apps like terminal.
  bool GetSupportsTabStrip() const;

  // Returns true if the Browser object associated with this BrowserView is a
  // normal window (i.e. a browser window, not an app or popup).
  bool GetIsNormalType() const;

  // Returns true if the Browser object associated with this BrowserView is a
  // for an installed web app.
  bool GetIsWebAppType() const;

  // Returns true if the Browser object associated with this BrowserView is a
  // floating window (e.g. Document Picture-in-Picture or always-on-top popup).
  bool GetIsFloatingType() const;

  // Returns true if the Browser object associated with this BrowserView is for
  // a Document Picture-in-Picture window.
  bool GetIsPictureInPictureType() const;

  // Returns the document picture in picture options from |browser_|'s
  // CreateParams.
  std::optional<blink::mojom::PictureInPictureWindowOptions>
  GetDocumentPictureInPictureOptions() const;

  // Returns true if the top browser controls (a.k.a. top-chrome UIs) are
  // allowed to slide up and down with the gesture scrolls on the current tab's
  // page.
  bool GetTopControlsSlideBehaviorEnabled() const;

  // Returns the current shown ratio of the top browser controls.
  float GetTopControlsSlideBehaviorShownRatio() const;

  // Returns the widget for anchoring bubbles and dialogs.
  // This returns BrowserWidget except on fullscreen macOS where the toolbar is
  // hosted in an OverlayWidget.
  views::Widget* GetWidgetForAnchoring();

  // Returns true if the view has been initialized.
  bool initialized() const { return initialized_; }

  // Restores the focused view. This is also used to set the initial focus
  // when a new browser window is created.
  void RestoreFocus();

  // Called during the widget's fullscreen state changes without going through
  // FullscreenController. This method does any processing which was skipped.
  void FullscreenStateChanging();

  // Called after the widget's fullscreen state is changed without going through
  // FullscreenController. This method does any processing which was skipped.
  void FullscreenStateChanged();

  // Moves the top container into the overlay view if immersive fullscreen is
  // enabled and the immersive mode controller wants it there, and back into
  // the browser view otherwise. See
  // ImmersiveModeController::ShouldMoveTopContainerToOverlayView().
  void UpdateTopContainerParentForImmersive();

  // TODO(tluk): Replace this accessor with `ToolbarButtonProvider::From()`.
  ToolbarButtonProvider* toolbar_button_provider();

  // Callback for listening for link-opening-from-gesture events (i.e. only
  // those resulting from direct user action).
  using OnLinkOpeningFromGestureCallback =
      base::RepeatingCallback<void(ui::mojom::WindowOpenDisposition)>;
  using OnLinkOpeningFromGestureCallbackList =
      base::RepeatingCallbackList<OnLinkOpeningFromGestureCallback::RunType>;

  // Listens to the "link opened from gesture" event. Callback will be called
  // when a link is opened from user interaction in the same browser window, but
  // before the tabstrip is actually modified. Useful for doing certain types
  // of animations (e.g. "flying link" animation in tablet mode).
  base::CallbackListSubscription AddOnLinkOpeningFromGestureCallback(
      OnLinkOpeningFromGestureCallback callback);

  // Updates the state that determines if this app window should be in unframed
  // display mode.
  void UpdateUnframedModeEnabled();

  // Returns true when an app's effective display mode is
  // window-controls-overlay.
  bool AppUsesWindowControlsOverlay() const;

  // Returns true when an app's effective display mode is tabbed.
  bool AppUsesTabbed() const;

  // Returns true when an app's effective display mode is unframed.
  bool AppUsesUnframedMode() const;

  // Returns whether any of the features enabling draggable regions is enabled.
  bool AreDraggableRegionsEnabled() const;

  // Returns true when the window controls overlay should be displayed instead
  // of a full titlebar. This is only supported for desktop web apps.
  bool IsWindowControlsOverlayEnabled() const;

  // Enable or disable the window controls overlay and notify the browser frame
  // view of the update.
  void ToggleWindowControlsOverlayEnabled(base::OnceClosure done);

  bool WidgetOwnedByAnchorContainsPoint(
      const gfx::Point& point_in_browser_view_coords);

  bool unframed_mode_enabled_for_testing() const {
    return unframed_mode_enabled_;
  }

  bool window_management_permission_granted_for_testing() const {
    return window_management_permission_granted_;
  }

  bool is_layout_deferred_for_testing() const {
    return layout_deferred_while_invisible_;
  }

  bool is_startup_layout_deferring_for_testing() const {
    return startup_layout_state_ == StartupLayoutState::kDeferring;
  }

  bool is_startup_layout_disabled_for_testing() const {
    return startup_layout_state_ == StartupLayoutState::kDisabled;
  }

  void UpdateWebAppStatusIconsVisiblity();

  // Getter for the `window.setResizable(bool)` state.
  std::optional<bool> GetWebApiWindowResizable() const;
  void SetResizableFromWebApi(std::optional<bool> resizable);

  // Returns true if the browser is currently showing tabs in a split view.
  bool IsInSplitView() const;

  // Convenience method for fetching the element context for the window.
  ui::ElementContext GetElementContext();

  // BrowserWindow:
  void Show() override;
  void ShowInactive() override;
  void Hide() override;
  bool IsVisible() const override;
  void SetBounds(const gfx::Rect& bounds) override;
  void Close() override;
  void Activate() override;
  void Deactivate() override;
  bool IsActive() const override;
  void FlashFrame(bool flash) override;
  ui::ZOrderLevel GetZOrderLevel() const override;
  void SetZOrderLevel(ui::ZOrderLevel order) override;
  gfx::NativeWindow GetNativeWindow() const override;
  bool IsOnCurrentWorkspace() const override;
  bool IsVisibleOnScreen() const override;
  void SetTopControlsShownRatio(content::WebContents* web_contents,
                                float ratio) override;
  bool DoBrowserControlsShrinkRendererSize(
      const content::WebContents* contents) const override;
  ui::NativeTheme* GetNativeTheme() override;
  const ui::ThemeProvider* GetThemeProvider() const override;
  const ui::ColorProvider* GetColorProvider() const override;
  int GetTopControlsHeight() const override;
  void SetTopControlsGestureScrollInProgress(bool in_progress) override;
  std::vector<StatusBubble*> GetStatusBubbles() override;
  void UpdateTitleBar() override;
  void UpdateLoadingAnimations(bool is_visible) override;
  void OnActiveTabChanged(content::WebContents* old_contents,
                          content::WebContents* new_contents,
                          int index,
                          int reason) override;
  void OnTabDetached(content::WebContents* contents, bool was_active) override;
  gfx::Rect GetRestoredBounds() const override;
  ui::mojom::WindowShowState GetRestoredState() const override;
  gfx::Rect GetBounds() const override;
  gfx::Size GetContentsSize() const override;
  void SetContentsSize(const gfx::Size& size) override;
  bool IsMaximized() const override;
  bool IsMinimized() const override;
  void Maximize() override;
  void Minimize() override;
  void Restore() override;
  bool GetCanResize() override;
  ui::mojom::WindowShowState GetWindowShowState() const override;
  bool IsFullscreen() const override;
  autofill::AutofillBubbleHandler* GetAutofillBubbleHandler() override;
  LocationBar* GetLocationBar() const override;
  ui::AcceleratorProvider* GetAcceleratorProvider() override;
  PinnedToolbarActions* GetPinnedToolbarActions() override;
  void SetFocusToLocationBar(bool is_user_initiated) override;
  void UpdateReloadStopState(bool is_loading, bool force) override;
  void UpdateToolbar(content::WebContents* contents) override;
  bool UpdateToolbarSecurityState() override;
  void UpdateCustomTabBarVisibility(bool visible, bool animate) override;
  void ResetToolbarTabState(content::WebContents* contents) override;
  void FocusToolbar() override;
  void ToolbarSizeChanged(bool is_animating) override;
  void TabDraggingStatusChanged(bool is_dragging) override;
  void LinkOpeningFromGesture(
      ui::mojom::WindowOpenDisposition disposition) override;
  void FocusAppMenu() override;
  bool IsTabStripEditable() const override;
  bool IsTabStripCloseable() const override;
  void DisableTabStripEditingForTesting() override;
  bool IsToolbarVisible() const override;
  bool IsToolbarShowing() const override;
  bool IsLocationBarVisible() const override;
  bool IsUnframedModeEnabled() const override;
  void ShowChromeLabs() override;
  BrowserView* AsBrowserView() override;
  void ShowUpdateChromeDialog() override;
  void ShowIntentPickerBubble(
      std::vector<apps::IntentPickerAppInfo> app_info,
      bool show_stay_in_chrome,
      bool show_remember_selection,
      apps::IntentPickerBubbleType bubble_type,
      const std::optional<url::Origin>& initiating_origin,
      IntentPickerResponse callback) override;
  void ShowBookmarkBubble(const GURL& url, bool already_bookmarked) override;
#if BUILDFLAG(IS_CHROMEOS)
  void ToggleMultitaskMenu() override;
#endif  // BUILDFLAG(IS_CHROMEOS)
  ShowTranslateBubbleResult ShowTranslateBubble(
      content::WebContents* contents,
      translate::TranslateStep step,
      const std::string& source_language,
      const std::string& target_language,
      translate::TranslateErrors error_type,
      bool is_user_gesture) override;

  DownloadBubbleUIController* GetDownloadBubbleUIController() override;
  void ConfirmBrowserCloseWithPendingDownloads(
      int download_count,
      DownloadCloseType dialog_type,
      base::OnceCallback<void(bool)> callback) override;
  void ShowAppMenu() override;
  content::KeyboardEventProcessingResult PreHandleKeyboardEvent(
      const input::NativeWebKeyboardEvent& event) override;
  void PreHandleDragUpdate(const content::DropData& drop_data,
                           const gfx::PointF& point) override;
  void PreHandleDragExit() override;
  void HandleDragEnded() override;
  bool HandleKeyboardEvent(const input::NativeWebKeyboardEvent& event) override;
  std::unique_ptr<FindBar> CreateFindBar() override;
  web_modal::WebContentsModalDialogHost* GetWebContentsModalDialogHost()
      override;
  web_modal::WebContentsModalDialogHost* GetWebContentsModalDialogHostFor(
      content::WebContents* web_contents) override;
  void ShowAvatarBubbleFromAvatarButton(bool is_source_accelerator) override;
  void ShowHatsDialog(
      const std::string& site_id,
      const std::optional<std::string>& hats_histogram_name,
      const std::optional<uint64_t> hats_survey_ukm_id,
      base::OnceClosure success_callback,
      base::OnceClosure failure_callback,
      const SurveyBitsData& product_specific_bits_data,
      const SurveyStringData& product_specific_string_data) override;
  std::string GetWorkspace() const override;
  bool IsVisibleOnAllWorkspaces() const override;

  void ShowEmojiPanel() override;
  void ShowCaretBrowsingDialog() override;

  std::unique_ptr<content::EyeDropper> OpenEyeDropper(
      content::RenderFrameHost* frame,
      content::EyeDropperListener* listener) override;

  BookmarkBarView* GetBookmarkBarView() const;
  LocationBarView* GetLocationBarView() const;

  void ShowIncognitoClearBrowsingDataDialog() override;

  void ShowIncognitoHistoryDisclaimerDialog() override;

  // TabStripModelObserver:
  void OnTabStripModelChanged(
      TabStripModel* tab_strip_model,
      const TabStripModelChange& change,
      const TabStripSelectionChange& selection) override;
  void OnTabBlockedStateChanged(tabs::TabHandle tab) override;
  void OnSplitTabChanged(const SplitTabChange& change) override;
  void TabStripEmpty() override;
  void WillCloseAllTabs(TabStripModel* tab_strip_model) override;
  void CloseAllTabsStopped(TabStripModel* tab_strip_model,
                           CloseAllStoppedReason reason) override;

  // ui::AcceleratorProvider:
  bool GetAcceleratorForCommandId(int command_id,
                                  ui::Accelerator* accelerator) const override;

  // views::WidgetDelegate:
  bool CanResize() const override;
  bool CanFullscreen() const override;
  bool CanMaximize() const override;
  bool CanActivate() const override;
  std::u16string GetWindowTitle() const override;
  std::u16string GetAccessibleWindowTitle() const override;
  views::View* GetInitiallyFocusedView() override;
  bool ShouldShowWindowTitle() const override;
  bool ShouldShowWindowIcon() const override;
  ui::ImageModel GetWindowAppIcon() override;
  ui::ImageModel GetWindowIcon() override;
  bool ExecuteWindowsCommand(int command_id) override;
  std::string GetWindowName() const override;
  bool ShouldSaveWindowPlacement() const override;
  void SaveWindowPlacement(const gfx::Rect& bounds,
                           ui::mojom::WindowShowState show_state) override;
  bool GetSavedWindowPlacement(
      const views::Widget* widget,
      gfx::Rect* bounds,
      ui::mojom::WindowShowState* show_state) const override;
  views::View* GetContentsView() override;
  views::ClientView* CreateClientView(views::Widget* widget) override;
  std::unique_ptr<views::View> CreateOverlayView() override;
#if BUILDFLAG(IS_MAC)
  views::View* CreateMacOverlayView();
#endif
  void OnWindowBeginUserBoundsChange() override;
  void OnWindowEndUserBoundsChange() override;
  void OnWidgetMove() override;
  views::Widget* GetWidget() override;
  const views::Widget* GetWidget() const override;
  void GetAccessiblePanes(std::vector<View*>* panes) override;
  bool ShouldDescendIntoChildForEventHandling(
      gfx::NativeView child,
      const gfx::Point& location) override;
  bool RotatePaneFocusFromView(views::View* focused_view,
                               bool forward,
                               bool enable_wrapping) override;

  // views::WidgetObserver:
  void OnWidgetDestroying(views::Widget* widget) override;
  void OnWidgetActivationChanged(views::Widget* widget, bool active) override;
  void OnWidgetBoundsChanged(views::Widget* widget,
                             const gfx::Rect& new_bounds) override;
  void OnWidgetVisibilityChanged(views::Widget* widget, bool visible) override;
  void OnWidgetShowStateChanged(views::Widget* widget) override;
  void OnWidgetWindowModalVisibilityChanged(views::Widget* widget,
                                            bool visible) override;

  // content::WebContentsObserver:
  void TitleWasSet(content::NavigationEntry* entry) override;
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;
  void DidStopLoading() override;

  // views::ClientView:
  views::CloseRequestResult OnWindowCloseRequested() override;
  int NonClientHitTest(const gfx::Point& point) override;
  gfx::Size GetMinimumSize() const override;
#if BUILDFLAG(IS_LINUX)
  void UpdateWindowRoundedCorners(
      const gfx::RoundedCornersF& window_radii) override;
#endif

  // infobars::InfoBarContainer::Delegate:
  void InfoBarContainerStateChanged(bool is_animating) override;

  // views::View:
  void Layout(PassKey) override;
  void OnGestureEvent(ui::GestureEvent* event) override;
  void ViewHierarchyChanged(
      const views::ViewHierarchyChangedDetails& details) override;
  void AddedToWidget() override;
  void RemovedFromWidget() override;
  void PaintChildren(const views::PaintInfo& paint_info) override;
  void OnThemeChanged() override;
  bool GetDropFormats(int* formats,
                      std::set<ui::ClipboardFormatType>* format_types) override;
  bool AreDropTypesRequired() override;
  bool CanDrop(const ui::OSExchangeData& data) override;
  void OnDragEntered(const ui::DropTargetEvent& event) override;
  View* GetViewByElementId(ui::ElementIdentifier element_id) override;
  const View* GetViewByElementId(
      ui::ElementIdentifier element_id) const override;

  // ui::AcceleratorTarget:
  bool AcceleratorPressed(const ui::Accelerator& accelerator) override;

  // GlobalErrorObserver:
  void OnGlobalErrorsChanged() override;

  // ImmersiveModeController::Observer:
  void OnImmersiveRevealStarted() override;
  void OnImmersiveFullscreenEntered() override;
  void OnImmersiveFullscreenExited() override;
  void OnImmersiveModeControllerDestroyed() override;

  // views::FocusChangeListener
  void OnWillChangeFocus(View* focused_before, View* focused_now) override;
  void OnDidChangeFocus(View* focused_before, View* focused_now) override;

  // BookmarkBarController::Delegate:
  void OnBookmarkBarStateChanged(
      BookmarkBar::AnimateChangeType change_type) override;
  void OnFocusBookmarksToolbar() override;

  // Testing interface:
  BrowserViewLayout* GetBrowserViewLayoutForTesting() {
    return GetBrowserViewLayout();
  }

  // Returns all the NativeViewHosts attached to this BrowserView which should
  // be transformed as part of the TopControlsSlide behavior with touch scroll
  // gestures. These NativeViewHosts include the one hosting the active tab's\
  // WebContents, and the one hosting the webui tabstrip contents (if the
  // feature is enabled).
  std::vector<views::NativeViewHost*> GetNativeViewHostsForTopControlsSlide();

  void CreateTabSearchBubble() override;
  void CloseTabSearchBubble() override;

  bool IsBookmarkBarVisible() const;
  bool IsBookmarkBarAnimating() const;

#if !BUILDFLAG(IS_CHROMEOS)
  AccessibilityFocusHighlight* GetAccessibilityFocusHighlightForTesting() {
    return accessibility_focus_highlight_.get();
  }
#endif

  views::WebView* GetActiveContentsWebView();

  // Returns the list of tab content's web views that is visible.
  // It returns > 1 elements when there is a split view that is active.
  std::vector<ContentsWebView*> GetAllVisibleContentsWebViews();

  bool is_window_controls_overlay_available() const {
    return is_window_controls_overlay_available_;
  }

  void SetLoadingAnimationStateChangeClosureForTesting(
      base::OnceClosure closure);

  WebAppFrameToolbarView* web_app_frame_toolbar_for_testing() {
    return web_app_frame_toolbar();
  }

  // This value is used in a common calculation in FrameView
  // subclasses. This must be added to the origin of the first painted pixel of
  // FrameView to get the correct offset. See
  // ThemedBackground::PaintThemeCustomImage for details.
  gfx::Point GetThemeOffsetFromBrowserView() const;

#if BUILDFLAG(ENTERPRISE_SCREENSHOT_PROTECTION)
  void ApplyScreenshotSettings(bool allow);
#endif

  // Clipboard commands.
  void Cut();
  void Copy();
  void Paste();

  // Returns a `TabDragHandler`, if any available, to handle a tab drag.
  TabDragTarget* GetTabDragTarget(const gfx::Point& point_in_screen);

#if BUILDFLAG(IS_CHROMEOS)
  // This is used only for SWA/PWA scenario. Not used when
  // features::kUseUnifiedLockedStateController is enabled.
  // TODO(crbug.com/438540029): Remove this when the migration to
  // LockedStateController is completed.
  void OnLockedForOnTaskUpdated(bool locked_for_on_task);

  bool IsLockedFullscreen() const;
#endif

 protected:
  // BrowserWindow:
  void DeleteBrowserWindow() final;

 private:
  friend class BrowserViewExclusiveAccessContext;

  // Do not friend BrowserViewLayout. Use the BrowserViewLayoutDelegate
  // interface to keep these two classes decoupled and testable.
  friend class BrowserViewLayoutDelegateImpl;
  friend class BrowserViewLayoutDelegateImplOld;
  friend class BrowserViewLayoutDelegateImplBrowsertest;
  friend class TopControlsSlideControllerTest;
  FRIEND_TEST_ALL_PREFIXES(BrowserViewTest, BrowserView);
  FRIEND_TEST_ALL_PREFIXES(BrowserViewTest, AccessibleWindowTitle);
  FRIEND_TEST_ALL_PREFIXES(BrowserViewTest, FullscreenControlHostLeakOnMac);
  FRIEND_TEST_ALL_PREFIXES(PermissionChipUnitTest, AccessibleName);

  // Modes that require reparenting of views. For example, tab strip and web app
  // views must be reparented to top_container in certain modes. This state is
  // track which combination of states the browser is in so we only reparent in
  // the appropriate situations.
  enum class TabStripAndWebAppViewsReparentedState {
    kImmersiveMode = 0,
    kMinValue = kImmersiveMode,
    kTouchMode = 1,
    kMaxValue = kTouchMode,
  };

  // Sets or clears the flags to force showing bookmark bar.
  void SetForceShowBookmarkBarFlag(BookmarkBarController::ForceShowFlag flag);
  void ClearForceShowBookmarkBarFlag(BookmarkBarController::ForceShowFlag flag);

  // Returns the state of the bookmark bar.
  BookmarkBar::State bookmark_bar_state() const;

  // Display the current active split view as a series of multiple side-by-side
  // web contents.
  void ShowSplitView(bool focus_active_view);

  // Display only the current active tab's web contents, hiding any previous
  // side-by-side display.
  void HideSplitView();

  // Update the index of the active split based on the active tab's web
  // contents.
  void UpdateActiveTabInSplitView();

  // True if an activation from `old_contents` to `new_contents` happens between
  // tabs that are already in a split-view configuration.
  bool IsTabChangeInSplitView(content::WebContents* old_contents,
                              content::WebContents* new_contents);

  // Returns true if split view should be displayed for `tab`. `tab` may be
  // null, in which case `false` is returned.
  bool ShouldShowSplitView(const tabs::TabInterface* tab) const;

  // Returns true if the browser is in ChromeOS extension locked fullscreen
  // mode, excluding OnTask sessions (always `false` on non-ChromeOS platforms).
  bool IsExtensionLockedFullscreen() const;

  void UpdateTabModalDialogHost();

  // Updates stored focus for web contents that is being activated.
  void MaybeUpdateStoredFocusForWebContents(content::WebContents*);

  // Shared implementation by cut, copy and paste.
  void CutCopyPaste(int command_id);

  // If the browser is in immersive full screen mode, it will reveal the
  // top container for a short duration. The top container will have the toolbar
  // and possibly the tab strip (only in horizontal mode). This is useful for
  // shortcuts that perform tab navigations and need to give users a visual clue
  // as to what tabs are affected.
  void RevealTopContainerIfNeeded();

  void OnVerticalTabStripModeChanged(
      tabs::VerticalTabStripStateController* controller);

  // Callback for the loading animation(s) associated with this view.
  void LoadingAnimationTimerCallback();
  void LoadingAnimationCallback(base::TimeTicks timestamp);

#if BUILDFLAG(IS_WIN)
  // Creates the JumpList.
  void CreateJumpList();
#endif

  // Returns the frame view.
  BrowserFrameView* GetFrameView();
  const BrowserFrameView* GetFrameView() const;

  // Returns the BrowserViewLayout.
  BrowserViewLayout* GetBrowserViewLayout() const;

  // Prepare to show the Bookmark Bar for the specified WebContents.
  // Returns true if the Bookmark Bar can be shown (i.e. it's supported for this
  // Browser type) and there should be a subsequent re-layout to show it.
  // |contents| can be null.
  bool MaybeShowBookmarkBar(content::WebContents* contents);

  // Prepare to show an Info Bar for the specified WebContents. Returns
  // true if there is an Info Bar to show and one is supported for this Browser
  // type, and there should be a subsequent re-layout to show it.
  // |contents| can be null.
  bool MaybeShowInfoBar(content::WebContents* contents);

  // Prepare and update the split view for the specified WebContents. Returns
  // true if split view is updated and needs a layout.
  bool MaybeUpdateSplitView(content::WebContents* contents);

  // Prepare and update devtools for the specified WebContents or any devtools
  // in a split with the specified WebContents. Returns true if devtools is
  // updated and needs a layout.
  bool MaybeUpdateDevtools(content::WebContents* contents);

  // Updates various optional child Views, e.g. Bookmarks Bar, Info Bar
  // in response to a change notification from the specified
  // |contents|. |contents| can be null. In this case, all optional UI will be
  // removed.
  void UpdateUIForContents(content::WebContents* contents,
                           bool should_layout_immediately = true);

  // Updates fast resize value for all the visible content views.
  void UpdateFastResizeForContentViews(bool fast_resize);

  // Returns the y coordinate of the client area.
  int GetClientAreaTop();

  // Invoked to prepare the transition of fullscreen state.
  // If features::kAsyncFullscreenWindowState is disabled, this is invoked
  // synchronously when requesting platform window state changes.
  // If features::kAsyncFullscreenWindowState is enabled, this is invoked
  // asynchronously when the platform window state change is observed.
  // TODO(crbug.com/40276379): Deprecate the synchronous codepath.
  void PrepareFullscreen(bool fullscreen);

  // Invoked to update the necessary things when our fullscreen state changes
  // to |fullscreen|. On Windows this is invoked immediately when we toggle the
  // full screen node_data. On Linux changing the fullscreen node_data is async,
  // so we
  // ask the window to change its fullscreen node_data, then when we get
  // notification that it succeeded this method is invoked.
  // If the Window Placement experiment is enabled, fullscreen may be requested
  // on a particular display. In that case, |display_id| is the display's id;
  // otherwise, display::kInvalidDisplayId indicates no display is specified.
  void ProcessFullscreen(bool fullscreen, int64_t display_id);

  // Request the underlying platform to make the window fullscreen.
  void RequestFullscreen(bool fullscreen, int64_t display_id);

  void SynchronizeRenderWidgetHostVisualPropertiesForMainFrame();
  void NotifyWidgetSizeConstraintsChanged();

  // Copy the accelerator table from the app resources into something we can
  // use.
  void LoadAccelerators();

  // Retrieves the command id for the specified Windows app command.
  int GetCommandIDForAppCommandID(int app_command_id) const;

  // Possibly records a user metrics action corresponding to the passed-in
  // accelerator.  Only implemented for Chrome OS, where we're interested in
  // learning about how frequently the top-row keys are used.
  void UpdateAcceleratorMetrics(const ui::Accelerator& accelerator,
                                int command_id);

  // Shows the next app-modal dialog box, if there is one to be shown, or moves
  // an existing showing one to the front.
  void ActivateAppModalDialog() const;

  // Retrieves the chrome command id associated with |accelerator|. The function
  // returns false if |accelerator| is unknown. Otherwise |command_id| will be
  // set to the chrome command id defined in //chrome/app/chrome_command_ids.h.
  bool FindCommandIdForAccelerator(const ui::Accelerator& accelerator,
                                   int* command_id) const;

  // Called by GetAccessibleWindowTitle, split out to make it testable.
  std::u16string GetAccessibleWindowTitleForChannelAndProfile(
      version_info::Channel,
      Profile* profile) const;

  // Reparents |top_container_| to |overlay_view_|, unless the immersive mode
  // controller keeps it in the browser view. See
  // ImmersiveModeController::ShouldMoveTopContainerToOverlayView().
  void ReparentTopContainerToOverlayViewIfNeeded();

  // Reparents |top_container_| back to the browser view.
  void ReparentTopContainerToBrowserView();

  // In certain situations, such as immersive mode and touch ui mode on
  // ChromeOS, the tab strip and PWA views must be parented to the top container
  // in order for layout and animations to work properly.
  void ReparentTabStripAndWebAppViewsToTopContainer(
      TabStripAndWebAppViewsReparentedState mode);

  // Reparent the tab strip and PWA views back to browser_view at the same index
  // in the tree as they was before leaving browser_view.
  void ReparentTabStripAndWebAppViewsToBrowserView(
      TabStripAndWebAppViewsReparentedState mode);

  // Ensures that the correct focus order is set for child views, regardless of
  // the actual child order.
  void EnsureFocusOrder();

  // Returns true when the window icon of this browser window can change based
  // on the context. GetWindowIcon() method should return the same image if
  // this returns false.
  bool CanChangeWindowIcon() const;

  // Notifies that window bounds changed to extensions if needed.
  void TryNotifyWindowBoundsChanged(const gfx::Rect& widget_bounds);

  // Called when ui::TouchUiController changes the current touch mode.
  void TouchModeChanged();

  // Attempts to show in-product help for the reading list as moved into the
  // side panel. Should be called when the IPH backend is initialized or
  // whenever the touch mode changes.
  void MaybeShowReadingListInSidePanelIPH();

  void UpdateWindowControlsOverlayEnabled();
  void RefreshWindowControlsOverlayAfterFullscreenTransition();

  // Called each time the browser window is shown.
  void OnWindowDidShow();

  // Updates the Window Controls Overlay availability in this window.
  void UpdateWindowControlsOverlayAvailable();

  // Updates the variable keeping track of the Window Management permission,
  // which together with `unframed_mode_enabled_` controls whether the title bar
  // is shown or not.
  void UpdateWindowManagementPermission(content::PermissionResult result);

  // Notifies the native widget that the frame insets changed if
  // `IsUnframedModeEnabled()` no longer equals `was_unframed_mode_enabled`.
  void MaybeNotifyUnframedModeChanged(bool was_unframed_mode_enabled);

  // Sets the callback which is called when the status of the Window Management
  // permission changes.
  void SetWindowManagementPermissionSubscriptionForUnframedMode(
      content::WebContents* web_contents);

  WebAppFrameToolbarView* web_app_frame_toolbar();
  const WebAppFrameToolbarView* web_app_frame_toolbar() const;

  void PaintAsActiveChanged();
  void TreeActiveChanged();
  void FrameColorsChanged();

  // Called by BrowserWindowThemeObserver when the theme changes.
  void UserChangedTheme(BrowserThemeChangeType theme_change_type);

  // Called by BrowserWindowZoomObserver when zoom changes on the active tab.
  void ZoomChangedForActiveTab(bool can_show_bubble);

  void UpdateAccessibleNameForAllTabs();
  void UpdateAccessibleNameForTabAt(int index);

  void UpdateAccessibleNameForRootView();
  void UpdateAccessibleURLForRootView(const GURL& url);

  // |allowed_without_policy| represents whether or not the browser is allowed
  // to enter fullscreen, irrespective of policy. This is is necessary to
  // prevent policy from incorrectly allowing the browser to enter fullscreen
  // when it should not be able to.
  void UpdateFullscreenAllowedFromPolicy(bool allowed_without_policy);

  // Called when the a viz frame that contains the first paint of this browser
  // view is successfully painted onto the screen for the first time.
  // `frame_timing_details` contains the paint timing information of the frame.
  void OnFirstPresentation(const viz::FrameTimingDetails& frame_timing_details);

  // The BrowserWidget that owns this view.
  std::unique_ptr<BrowserWidget> browser_widget_;

  // The owning BrowserWindowInterface object. `browser_` will outlive this.
  const raw_ptr<BrowserWindowInterface> browser_;

  base::CallbackListSubscription chip_visibility_subscription_;

  // BrowserView layout (LTR one is pictured here).
  // --------------------------------------------------------------------------
  // | Tabs (tab_strip_region_view_) (no immersive)                           |
  // |------------------------------------------------------------------------|
  // | Web App toolbar and title (web_app_frame_toolbar_)(no immersive)       |
  // |------------------------------------------------------------------------|
  // | TopContainerView (top_container)                                       |
  // |  -------------------------------------------------------------------|  |
  // |  | Tabs (tab_strip_region_view)(immersive)                          |  |
  // |  |------------------------------------------------------------------|  |
  // |  | Web app toolbar and title (web_app_frame_toolbar_)(immersive)    |  |
  // |  |------------------------------------------------------------------|  |
  // |  | Navigation buttons, address bar, menu (toolbar_)                 |  |
  // |  |------------------------------------------------------------------|  |
  // |  | Bookmarks (bookmark_bar_view_)                                   |  |
  // |  -------------------------------------------------------------------|  |
  // |------------------------------------------------------------------------|
  // | All infobars (infobar_container_)                                      |
  // |------------------------------------------------------------------------|
  // |------------------------------------------------------------------------|
  // | MultiContentsView (multi_contents_view_)                               |
  // |  |------------------------------------------------------------------|  |
  // |  | ContentsContainerView (web contents, devtools, overlay, borders) |  |
  // |  |------------------------------------------------------------------|  |
  // |  | ContentsContainerView (web contents, devtools, overlay, borders) |  |
  // |  -------------------------------------------------------------------|  |
  // |------------------------------------------------------------------------|
  // |------------------------------------------------------------------------|
  // | SidePanel (side_panel_)                                                |
  // |------------------------------------------------------------------------|

  // The view that draws the background the main_container and
  // side_panel are displayed on.
  raw_ptr<views::View> main_background_region_ = nullptr;

  // The view that contains the primary UI (Toolbar, BookmarksBar, InfoBar,
  // WebContents, and Side panel).
  raw_ptr<ShadowOverlayView> main_shadow_overlay_ = nullptr;

  // The view that manages the tab strip, toolbar, and sometimes the bookmark
  // bar. Stacked top in the view hiearachy so it can be used to slide out
  // the top views in immersive fullscreen.
  // Note: The TabStrip and Web App toolbar are only added to TopContainer while
  // in immersive fullscreen mode. In all other cases, they live directly in
  // BrowserView.
  raw_ptr<TopContainerView> top_container_ = nullptr;
  // The insertion index of the top container in the BrowserView view tree.
  // This is used to correctly reparent the top container when exiting
  // fullscreen mode. See BrowserView::ReparentTopContainerToBrowserView.
  std::optional<size_t> top_container_insertion_index_;

  // Optional offset applied to background painted by ThemedBackground w.r.t to
  // the browswe_view. (See `ThemedBackground::PaintThemeAlignedImage()` for
  // details)
  std::optional<int> theme_background_y_offset_;

  // Menu button and page status icons. Only used by web-app windows.
  raw_ptr<WebAppFrameToolbarView> web_app_frame_toolbar_ = nullptr;

  // Normally the BrowserFrameView is responsible for rendering the title of a
  // window when appropriate. However for web applications the title needs to be
  // more integrated with other UI components part of BrowserView, so have a
  // title Label for them here.
  raw_ptr<views::Label> web_app_window_title_ = nullptr;

  // The view that contains the tabstrip, new tab button, and grab handle space.
  raw_ptr<TabStripRegionView> horizontal_tab_strip_region_view_ = nullptr;

  // The insertion index of the HorizontalTabStripRegionView in the BrowserView
  // view tree. This is used to correctly reparent the tabstrip when exiting
  // fullscreen mode. See BrowserView::ReparentTopContainerToBrowserView.
  std::optional<size_t> horizontal_tab_strip_region_insertion_index_;
  // The Toolbar containing the navigation buttons, menus and the address bar.
  raw_ptr<ToolbarView> toolbar_ = nullptr;

  // The OverlayView for the widget, which is used to host `top_container_`
  // during immersive reveal.
  // On Aura, this view is owned by the browser frame. On mac, this view is
  // owned by `overlay_widget_`.
  views::ViewTracker overlay_view_tracker_;

#if BUILDFLAG(IS_MAC)
  // Used when calling CreateMacOverlayView(). This widget owns `overlay_view_`.
  // Its content NSView will be reparented to a NSToolbarFullScreenWindow
  // during fullscreen.
  std::unique_ptr<views::Widget> overlay_widget_;

  // Also used when calling CreateMacOverlayView(). This widget will host the
  // tabstrip contents. Its content NSView will be reparented to a separate
  // section of the NSToolbarFullScreenWindow allowing for the tabs to live in
  // the Titlebar.
  std::unique_ptr<views::Widget> tab_overlay_widget_;

  // The hosting view of HorizontalTabStripRegionView during immersive
  // fullscreen.
  raw_ptr<views::View> tab_overlay_view_ = nullptr;

#endif

  // The Bookmark Bar View for this window. Lazily created. May be null for
  // non-tabbed browsers like popups. May not be visible.
  std::unique_ptr<BookmarkBarView> detached_bookmark_bar_view_;
  raw_ptr<BookmarkBarView> bookmark_bar_view_ = nullptr;

  std::unique_ptr<TabSearchBubbleHost> tab_search_bubble_host_;

  // Separator between top container and contents.
  // Note: when `SideBySide` feature is disabled, this separator is also
  // used when not in `TopContainerOverlayView. Once the feature is fully
  // rolled out, we can rely on `MultiContentsView` to manage the contents
  // separator when not overlaid (i.e. no immersive fullscreen).
  raw_ptr<views::View> top_container_separator_ = nullptr;

  // The do-nothing view which controls the z-order of the find bar widget
  // relative to views which paint into layers and views with an associated
  // NativeView.
  raw_ptr<View> find_bar_host_view_ = nullptr;

  // The InfoBarContainerView that contains InfoBars for the current tab.
  raw_ptr<InfoBarContainerView> infobar_container_ = nullptr;

  // The view that contains all visible WebContents.
  raw_ptr<MultiContentsView> multi_contents_view_ = nullptr;

  // The view responsible for housing the contents of the vertical tab strip.
  raw_ptr<VerticalTabStripRegionView> vertical_tab_strip_region_view_ = nullptr;
  raw_ptr<VerticalTabStripBackgroundBlurBackdrop>
      vertical_tab_strip_background_blur_backdrop_ = nullptr;

  // Outward-projecting corners of the vertical tab strip.
  raw_ptr<CustomFloatingCorner> vertical_tab_strip_top_corner_ = nullptr;
  raw_ptr<CustomFloatingCorner> vertical_tab_strip_bottom_corner_ = nullptr;

  // The view responsible for housing the contents of the organizer panel.
  raw_ptr<OrganizerTrayView> organizer_tray_ = nullptr;

  // Side panel that extends to the height of the page content or toolbar,
  // aligned to the left or the right side of the browser window depending on
  // the kSidePanelHorizontalAlignment pref's value. Conceptually this member
  // should exist if and only if the side_panel_coordinator is created.
  raw_ptr<SidePanel> side_panel_ = nullptr;

  // The handler responsible for showing autofill bubbles.
  std::unique_ptr<autofill::AutofillBubbleHandler> autofill_bubble_handler_;

  // The scrim view that covers the browser window when a window-modal dialog is
  // showing.
  // This is currently not used on macOS where the platform draws a native
  // scrim for window modals (NSWindow sheet).
  raw_ptr<ScrimView> window_scrim_view_ = nullptr;
  raw_ptr<ScrimView> side_panel_content_transition_scrim_view_ = nullptr;

  // Anchor point for help bubbles and other dialogs that want to reliably
  // anchor outside the content area of the window.
  std::unique_ptr<views::ViewSubregionAnchor> dialog_anchor_;

  // Anchor point for popup dialogs that must be able to appear in content-
  // fullscreen and can anchor inside the content area of the window if
  // necessary (such as the translate bubble).
  std::unique_ptr<views::ViewSubregionAnchor> fallback_popup_anchor_;

  // A mapping between accelerators and command IDs.
  std::map<ui::Accelerator, int> accelerator_table_;

  // True if we have already been initialized.
  bool initialized_ = false;

  // True if layout should be suppressed (used during teardown).
  bool suppress_layout_for_teardown_ = false;

  // State machine for deferring layouts during browser startup.
  enum class StartupLayoutState {
    // Initial state for normal windows, before the very first layout pass has
    // completed. Layout is allowed so the window gets initial bounds.
    kInitial,
    // The first layout pass has completed, but the window is still invisible.
    // Subsequent layout requests will be deferred to avoid redundant passes
    // (unless the window size changes or web contents bounds are still
    // pending).
    kDeferring,
    // Layout deferral is disabled for the rest of the browser session. This is
    // set at initialization for non-normal window types (which do not use the
    // WebUI toolbar), or once a window has been shown at least once to avoid
    // active-use jank.
    kDisabled,
  };
  StartupLayoutState startup_layout_state_ = StartupLayoutState::kInitial;

  // Set to true if a layout request was skipped while the window was invisible.
  bool layout_deferred_while_invisible_ = false;

  // The size of this view during the last completed layout pass. Used by
  // kDeferLayoutDuringBrowserStartup to ensure that window resize operations
  // while invisible still execute layout to update child view bounds.
  gfx::Size last_laid_out_size_;

  // True if (as of the last time it was checked) the frame type is native.
  bool using_native_frame_ = true;

  // True when in ProcessFullscreen(). The flag is used to avoid reentrance and
  // to ignore requests to layout while in ProcessFullscreen() to reduce
  // jankiness.
  bool in_process_fullscreen_ = false;

  // The runner used for displaying tab-loading animations.
  std::unique_ptr<gfx::AnimationRunner> loading_animation_;

  // The timer used to update frames for tab-loading animations.
  base::RepeatingTimer loading_animation_timer_;

  // Closure invoked when the state of the loading animation changes.
  base::OnceClosure loading_animation_state_change_closure_;

  // Start timestamp for all throbbers. Set when the loading animation
  // starts and used for all consecutive tabs (while any are loading) to keep
  // throbbers in sync.
  base::TimeTicks loading_animation_start_;

  views::UnhandledKeyboardEventHandler unhandled_keyboard_event_handler_;

  // Whether OnWidgetActivationChanged should RestoreFocus. If this is set and
  // is true, OnWidgetActivationChanged will call RestoreFocus. This is set
  // to true when not set in Show() so that RestoreFocus on activation only
  // happens for very first Show() calls.
  std::optional<bool> restore_focus_on_activation_;

  // This is non-null on Chrome OS only.
  std::unique_ptr<TopControlsSlideController> top_controls_slide_controller_;

  // Used to allow a single layout operation once the top controls slide
  // behavior starts. This needed since sliding the top controls and the page
  // contents is done using layer transform. A layout operation while sliding is
  // in progress might break the view, and will make sliding feel janky.
  // A single layout is needed right before sliding begins. (See
  // TopControlsSlideControllerChromeOS::OnBeginSliding()).
  bool did_first_layout_while_top_controls_are_sliding_ = false;

  base::CallbackListSubscription subscription_ =
      ui::TouchUiController::Get()->RegisterCallback(
          base::BindRepeating(&BrowserView::TouchModeChanged,
                              base::Unretained(this)));

#if BUILDFLAG(IS_LINUX)
  // Captures the browser window's pre-fullscreen placement and origin display
  // so cross-screen fullscreen transitions can restore the window onto its
  // original display even if display origins shift while in fullscreen.
  struct PreFullscreenState {
    gfx::Rect bounds;
    int64_t display_id;
    gfx::Rect display_bounds;
    bool was_maximized = false;
    bool restore_on_exit = false;
  };
  std::optional<PreFullscreenState> pre_fullscreen_state_;
#endif

  base::ScopedObservation<views::FocusManager, views::FocusChangeListener>
      focus_manager_observation_{this};

  base::ScopedObservation<views::Widget, views::WidgetObserver>
      widget_observation_{this};

  base::ScopedObservation<GlobalErrorService, GlobalErrorObserver>
      global_error_observation_{this};

  bool interactive_resize_in_progress_ = false;

  // The last bounds we notified about in TryNotifyWindowBoundsChanged().
  gfx::Rect last_widget_bounds_;

#if !BUILDFLAG(IS_CHROMEOS)
  std::unique_ptr<AccessibilityFocusHighlight> accessibility_focus_highlight_;
#endif

  OnLinkOpeningFromGestureCallbackList link_opened_from_gesture_callbacks_;

#if BUILDFLAG(IS_CHROMEOS)
  // |loading_animation_tracker_| is used to measure animation smoothness for
  // tab loading animation.
  std::optional<ui::ThroughputTracker> loading_animation_tracker_;
#endif

  bool window_controls_overlay_enabled_ = false;
  bool is_window_controls_overlay_available_ = false;
  bool unframed_mode_enabled_ = false;
  bool window_management_permission_granted_ = false;

  // True if the browser window has been shown at least once.
  bool window_has_shown_ = false;

  bool document_pip_create_result_recorded_ = false;

#if BUILDFLAG(IS_WIN)
  class PipExclusionObserverImpl;
  std::unique_ptr<PipExclusionObserverImpl> pip_exclusion_observer_;
#endif
  std::unique_ptr<content::PermissionController::PermissionSubscription>
      window_management_subscription_;

  std::optional<bool> resizable_from_web_api_;

  base::CallbackListSubscription paint_as_active_subscription_;
  base::CallbackListSubscription tree_active_subscription_;

  PrefChangeRegistrar registrar_;

  base::CallbackListSubscription vertical_tab_subscription_;

  std::unique_ptr<tabs::VerticalTabStripStateController::ScopedEnableStateLock>
      vertical_tabs_enable_state_lock_;

#if BUILDFLAG(IS_CHROMEOS)
  base::CallbackListSubscription on_locked_task_subscription_;
#endif

  base::CallbackListSubscription theme_changed_subscription_;

  base::CallbackListSubscription zoom_changed_subscription_;

  // Bitmask of current combination of reparenting states, e.g. immersive and
  // ChromeOS tablet modes.
  base::EnumSet<TabStripAndWebAppViewsReparentedState>
      tab_strip_web_apps_reparented_state_;

  mutable base::WeakPtrFactory<BrowserView> weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_UI_VIEWS_FRAME_BROWSER_VIEW_H_
