// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/ui/views/frame/browser_native_widget_mac.h"

#import <Foundation/Foundation.h>

#include <array>

#import "base/apple/foundation_util.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/i18n/rtl.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/user_metrics.h"
#include "base/metrics/user_metrics_action.h"
#include "base/notimplemented.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/app_controller_mac.h"
#include "chrome/browser/apps/app_shim/app_shim_host_mac.h"
#include "chrome/browser/apps/app_shim/app_shim_manager_mac.h"
#include "chrome/browser/global_keyboard_shortcuts_mac.h"
#include "chrome/browser/media/router/media_router_feature.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/actions/chrome_action_properties.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_command_controller.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#import "chrome/browser/ui/cocoa/browser_window_command_handler.h"
#import "chrome/browser/ui/cocoa/chrome_command_dispatcher_delegate.h"
#import "chrome/browser/ui/cocoa/touchbar/browser_window_touch_bar_controller.h"
#include "chrome/browser/ui/immersive/immersive_mode_controller.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/lens/lens_overlay_entry_point_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/tabs/split_tab_metrics.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_metrics.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state_controller.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/frame/browser_frame_view.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/browser_widget.h"
#include "chrome/browser/ui/views/frame/glass_frame_service.h"
#include "chrome/browser/ui/views/web_apps/frame_toolbar/web_app_frame_toolbar_utils.h"
#include "chrome/browser/ui/web_applications/app_browser_controller.h"
#include "chrome/common/pref_names.h"
#include "chrome/grit/generated_resources.h"
#include "components/bookmarks/common/bookmark_pref_names.h"
#include "components/input/native_web_keyboard_event.h"
#include "components/lens/lens_features.h"
#include "components/omnibox/browser/omnibox_prefs.h"
#import "components/omnibox/common/omnibox_feature_configs.h"
#import "components/remote_cocoa/app_shim/native_widget_mac_nswindow.h"
#import "components/remote_cocoa/app_shim/native_widget_ns_window_bridge.h"
#import "components/remote_cocoa/app_shim/window_touch_bar_delegate.h"
#include "components/remote_cocoa/common/application.mojom.h"
#include "components/remote_cocoa/common/native_widget_ns_window.mojom.h"
#include "components/remote_cocoa/common/native_widget_ns_window_host.mojom.h"
#include "components/viz/common/frame_timing_details.h"
#include "components/web_distiller/content/browser/distillable_page_utils.h"
#include "components/web_distiller/core/url_utils.h"
#include "components/web_modal/web_contents_modal_dialog_host.h"
#include "ui/accessibility/platform/ax_platform_node.h"
#include "ui/actions/actions.h"
#include "ui/base/accelerators/global_accelerator_listener/global_accelerator_listener.h"
#import "ui/base/cocoa/window_size_constants.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/mojom/window_show_state.mojom.h"
#include "ui/base/ui_base_features.h"
#include "ui/compositor/compositor.h"
#import "ui/events/cocoa/cocoa_event_utils.h"
#include "ui/gfx/color_utils.h"
#include "ui/native_theme/native_theme.h"
#import "ui/views/cocoa/native_widget_mac_ns_window_host.h"
#include "ui/views/controls/menu/menu_controller.h"

namespace {

AppShimHost* GetHostForBrowser(BrowserView* browser_view) {
  auto* const shim_manager = apps::AppShimManager::Get();
  if (!browser_view || !shim_manager) {
    return nullptr;
  }
  return shim_manager->GetHostForRemoteCocoaBrowser(browser_view->browser());
}

bool UsesRemoteCocoaApplicationHost(BrowserWindowInterface* browser) {
  auto* const shim_manager = apps::AppShimManager::Get();
  return shim_manager && shim_manager->BrowserUsesRemoteCocoa(browser);
}

bool ShouldHandleKeyboardEvent(const input::NativeWebKeyboardEvent& event) {
  // |event.skip_if_unhandled| is true when it shouldn't be handled by the
  // browser if it was ignored by the renderer. See http://crbug.com/41018016.
  if (event.skip_if_unhandled) {
    return false;
  }

  // Ignore synthesized keyboard events. See http://crbug.com/41007517.
  if (event.GetType() == input::NativeWebKeyboardEvent::Type::kChar) {
    return false;
  }

  // Do not fire shortcuts on key up, and only forward shortcuts if we have an
  // underlying os event.
  return event.os_event && event.os_event.Get().type == NSEventTypeKeyDown;
}

double GetGlassFrameTintOpacity(bool is_dark_mode,
                                bool is_vertical_tabs,
                                bool are_multiple_profiles_open) {
  // Default opacities mapped by [is_vertical_tabs][is_dark_mode]:
  // Values updated after discussion with UX.
  static constexpr std::array<std::array<double, 2>, 2> kDefaultOpacities = {{
      {0.55, 0.80},  // Horizontal: light, dark
      {0.65, 0.80},  // Vertical: light, dark
  }};

  double opacity = kDefaultOpacities[is_vertical_tabs][is_dark_mode];
  if (@available(macOS 27, *)) {
    // Temporarily compensate for macOS 27's slightly clearer default Liquid
    // Glass until dynamic tint observation lands (https://crrev.com/c/8936625).
    const double macos_27_opacity_increase = is_dark_mode ? 0.05 : 0.10;
    opacity += macos_27_opacity_increase;
  }
  if (are_multiple_profiles_open) {
    const double multiple_open_profiles_opacity_increase = 0.05;
    opacity += multiple_open_profiles_opacity_increase;
  }
  return std::clamp(opacity, 0.0, 1.0);
}

bool IsCommandTriggeredFromMacMenu(NSInteger parent_menu_tag, int command_id) {
  NSEvent* current_event = [NSApp currentEvent];
  const bool is_mouse_click =
      current_event && (current_event.type == NSEventTypeLeftMouseUp ||
                        current_event.type == NSEventTypeLeftMouseDown);

  NSMenuItem* parent_item = [[NSApp mainMenu] itemWithTag:parent_menu_tag];
  NSMenuItem* command_item = [[parent_item submenu] itemWithTag:command_id];
  const bool is_menu_item_focused =
      command_item && [command_item isHighlighted];

  return is_mouse_click || is_menu_item_focused;
}

// Returns the corner padding used to extend the glass frame region past the
// vertical tab strip corners to ensure the toolbar and window material corner
// radii meet at the tangent point without visual gaps or overlap.
int GetGlassCornerPadding() {
  return GetLayoutConstant(LayoutConstant::kToolbarCornerRadius) * 2;
}

}  // namespace

// NSGlassEffectView intercepts hit testing even when added below the
// WebContents NSViews. Returning nil here lets clicks pass through to the
// sibling subviews that are supposed to receive them.
API_AVAILABLE(macos(26.0))
@interface GlassFrameBackgroundView : NSGlassEffectView
@end

@implementation GlassFrameBackgroundView
- (NSView*)hitTest:(NSPoint)point {
  return nil;
}
@end

@interface OpaqueFrameBackgroundView : NSView
@end

@implementation OpaqueFrameBackgroundView
- (NSView*)hitTest:(NSPoint)point {
  return nil;
}
- (BOOL)isOpaque {
  return YES;
}
@end

// Bridge Obj-C class for WindowTouchBarDelegate and
// BrowserWindowTouchBarController.
@interface BrowserWindowTouchBarViewsDelegate
    : NSObject <WindowTouchBarDelegate>

- (instancetype)initWithBrowser:(BrowserWindowInterface*)browser
                         window:(NSWindow*)window NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;

- (BrowserWindowTouchBarController*)touchBarController;

@end

@implementation BrowserWindowTouchBarViewsDelegate {
  raw_ptr<BrowserWindowInterface> _browser;
  NSWindow* __weak _window;
  BrowserWindowTouchBarController* __strong _touchBarController;
}

- (instancetype)initWithBrowser:(BrowserWindowInterface*)browser
                         window:(NSWindow*)window {
  if ((self = [super init])) {
    _browser = browser;
    _window = window;
  }

  return self;
}

- (BrowserWindowTouchBarController*)touchBarController {
  return _touchBarController;
}

- (NSTouchBar*)makeTouchBar {
  if (!_touchBarController) {
    _touchBarController =
        [[BrowserWindowTouchBarController alloc] initWithBrowser:_browser
                                                          window:_window];
  }
  return [_touchBarController makeTouchBar];
}

@end

BrowserNativeWidgetMac::BrowserNativeWidgetMac(BrowserWidget* browser_widget,
                                               BrowserView* browser_view)
    : views::NativeWidgetMac(browser_widget), browser_view_(browser_view) {
  CHECK(browser_widget);
  CHECK(browser_view);
  if (GetRemoteCocoaApplicationHost()) {
    // Only add observer on PWA.
    chrome::AddCommandObserver(browser_view_->browser(), IDC_BACK, this);
    chrome::AddCommandObserver(browser_view_->browser(), IDC_FORWARD, this);
  }

  if (features::IsGlassFrameEnabled()) {
    if (auto* vertical_tab_strip_state_controller =
            tabs::VerticalTabStripStateController::From(
                browser_view_->browser())) {
      vertical_tab_subscription_ =
          vertical_tab_strip_state_controller->RegisterOnModeChanged(
              base::BindRepeating(
                  &BrowserNativeWidgetMac::OnVerticalTabStripModeChanged,
                  base::Unretained(this)));
      vertical_tab_collapse_subscription_ =
          vertical_tab_strip_state_controller->RegisterOnCollapseChanged(
              base::BindRepeating(
                  &BrowserNativeWidgetMac::OnVerticalTabStripCollapseChanged,
                  base::Unretained(this)));
      vertical_tab_resizing_subscription_ =
          vertical_tab_strip_state_controller->RegisterOnResizingChanged(
              base::BindRepeating(
                  &BrowserNativeWidgetMac::OnVerticalTabStripResizingChanged,
                  base::Unretained(this)));
    }
  }
}

BrowserNativeWidgetMac::~BrowserNativeWidgetMac() = default;

BrowserWindowTouchBarController* BrowserNativeWidgetMac::GetTouchBarController()
    const {
  return [touch_bar_delegate_ touchBarController];
}

////////////////////////////////////////////////////////////////////////////////
// BrowserNativeWidgetMac, views::NativeWidgetMac implementation:

int32_t BrowserNativeWidgetMac::SheetOffsetY() {
  if (!browser_view_) {
    return 0;
  }

  // ModalDialogHost::GetDialogPosition() is relative to the host view. In
  // practice, this ends up being the widget's content view.
  web_modal::WebContentsModalDialogHost* dialog_host =
      browser_view_->GetWebContentsModalDialogHost();
  return dialog_host->GetDialogPosition(gfx::Size()).y();
}

void BrowserNativeWidgetMac::GetWindowFrameTitlebarHeight(
    bool* override_titlebar_height,
    float* titlebar_height) {
  if (browser_view_ && browser_view_->browser_widget() &&
      browser_view_->browser_widget()->GetFrameView()) {
    *override_titlebar_height = true;
    const auto top_element_info = browser_view_->GetFrameElementInfo();

    *titlebar_height =
        std::max(top_element_info.tabstrip_preferred_height,
                 top_element_info.toolbar_minimum_height) +
        browser_view_->browser_widget()->GetFrameView()->GetTopInset(true);
    if (!browser_view_->ShouldDrawTabStrip()) {
      *titlebar_height += kWebAppMenuMargin * 2;
    }
  } else {
    *override_titlebar_height = false;
    *titlebar_height = 0;
  }
}

std::optional<int> BrowserNativeWidgetMac::GetGlassFrameHeight() const {
  // If vertical tabs are being drawn, the glass effect view is not restricted
  // vertically to top chrome (it spans full height).
  if (!browser_view_ || browser_view_->ShouldDrawVerticalTabStrip()) {
    return std::nullopt;
  }

  // Account for top window frame insets (e.g. native titlebar or caption area).
  int height = 0;
  if (browser_view_->browser_widget() &&
      browser_view_->browser_widget()->GetFrameView()) {
    height = browser_view_->browser_widget()->GetFrameView()->GetTopInset(true);
  }
  // The glass frame area covers the tab strip and toolbar plus a slight
  // overlap into the web contents so the corner radii meet at the tangent point
  // without visual overlap. It expands past the tabstrip to include the toolbar
  // to prevent glass frame artifacts when one of the dimensions is too small.
  const auto top_element_info = browser_view_->GetFrameElementInfo();
  height += top_element_info.top_area_height();
  height += top_element_info.toolbar_preferred_height;
  return height;
}

std::optional<int> BrowserNativeWidgetMac::GetGlassFrameWidth() const {
  // If vertical tabs are not being drawn (e.g. horizontal tab strip mode,
  // popup/app windows, or window too narrow to render vertical tabs), the glass
  // effect view spans the full window width without horizontal restriction.
  if (!browser_view_ || !browser_view_->ShouldDrawVerticalTabStrip()) {
    return std::nullopt;
  }

  const int corner_padding = GetGlassCornerPadding();
  const int max_width =
      tabs::kVerticalTabStripUncollapsedMaxWidth + corner_padding;

  auto* const controller =
      tabs::VerticalTabStripStateController::From(browser_view_->browser());
  CHECK(controller);

  // While actively dragging either the window live resize handle or the
  // vertical tab strip resize handle, expand the glass view to cover the
  // maximum possible vertical tab strip width to avoid continuous resizing on
  // every mouse movement.
  if (is_window_live_resizing_ || controller->IsResizing()) {
    return max_width;
  }

  const int width =
      (controller->IsCollapsed() ? tabs::kVerticalTabStripCollapsedWidth
                                 : controller->GetUncollapsedWidth()) +
      corner_padding;
  return std::min(width, max_width);
}

void BrowserNativeWidgetMac::OnFocusWindowToolbar() {
  if (browser_view_) {
    chrome::ExecuteCommand(browser_view_->browser(), IDC_FOCUS_TOOLBAR);
  }
}

void BrowserNativeWidgetMac::OnWindowFullscreenTransitionStart() {
  if (browser_view_) {
    browser_view_->FullscreenStateChanging();
  }
}

void BrowserNativeWidgetMac::OnWindowFullscreenTransitionComplete() {
  if (browser_view_) {
    browser_view_->FullscreenStateChanged();
  }
}

void BrowserNativeWidgetMac::OnWindowWillStartLiveResize() {
  NativeWidgetMac::OnWindowWillStartLiveResize();
  is_window_live_resizing_ = true;
  UpdateBackgroundGeometry();
}

void BrowserNativeWidgetMac::OnWindowDidEndLiveResize() {
  NativeWidgetMac::OnWindowDidEndLiveResize();
  is_window_live_resizing_ = false;
  UpdateBackgroundGeometry();
}

void BrowserNativeWidgetMac::OnWidgetDestroyed(views::Widget* widget) {
  widget->RemoveObserver(this);
  CHECK(browser_view_);
  if (UsesRemoteCocoaApplicationHost(browser_view_->browser())) {
    chrome::RemoveCommandObserver(browser_view_->browser(), IDC_BACK, this);
    chrome::RemoveCommandObserver(browser_view_->browser(), IDC_FORWARD, this);
  }
  touch_bar_delegate_ = nullptr;
  if (glass_background_view_) {
    [glass_background_view_ removeFromSuperview];
    glass_background_view_ = nil;
  }
  if (tint_view_) {
    [tint_view_ removeFromSuperview];
    tint_view_ = nil;
  }
  if (opaque_background_view_) {
    [opaque_background_view_ removeFromSuperview];
    opaque_background_view_ = nil;
  }
  browser_view_ = nullptr;
  last_theme_color_.reset();
  last_is_vertical_tabs_.reset();
  has_multiple_profiles_open_ = false;
  last_is_glass_eligible_ = false;
  glass_eligibility_subscription_ = {};
  multiple_open_profiles_subscription_ = {};
  NativeWidgetMac::OnWidgetDestroyed(widget);
}

void BrowserNativeWidgetMac::ValidateUserInterfaceItem(
    int32_t tag,
    remote_cocoa::mojom::ValidateUserInterfaceItemResult* result) {
  BrowserWindowInterface* const browser =
      browser_view_ ? browser_view_->browser() : nullptr;
  if (!browser || !chrome::SupportsCommand(browser, tag)) {
    result->enable = false;
    return;
  }

  // Generate return value (enabled state).
  result->enable = chrome::IsCommandEnabled(browser, tag);
  switch (tag) {
    case IDC_CLOSE_TAB:
      // Disable "close tab" if the receiving window is not tabbed.
      // We simply check whether the item has a keyboard shortcut set here;
      // app_controller_mac.mm actually determines whether the item should
      // be enabled.
      result->disable_if_has_no_key_equivalent = true;
      break;
    case IDC_FULLSCREEN: {
      result->new_title.emplace(l10n_util::GetStringUTF16(
          browser->GetWindow()->IsFullscreen() ? IDS_EXIT_FULLSCREEN_MAC
                                               : IDS_ENTER_FULLSCREEN_MAC));
      break;
    }
    case IDC_SHOW_AS_TAB: {
      // Hide this menu option if the window is tabbed or is the devtools
      // window.
      result->new_hidden_state =
          browser->GetType() == BrowserWindowInterface::Type::TYPE_NORMAL ||
          browser->GetType() == BrowserWindowInterface::Type::TYPE_DEVTOOLS;
      break;
    }
    case IDC_ROUTE_MEDIA: {
      // Hide this menu option if Media Router is disabled.
      result->new_hidden_state =
          !media_router::MediaRouterEnabled(browser->GetProfile());
      break;
    }
    case IDC_BACK:
    case IDC_BOOKMARK_ALL_TABS:
    case IDC_BOOKMARK_THIS_TAB:
    case IDC_CREATE_NEW_TAB_GROUP:
    case IDC_DUPLICATE_TAB:
    case IDC_DUPLICATE_TARGET_TAB:
    case IDC_FOCUS_LOCATION:
    case IDC_FORWARD:
    case IDC_GROUP_TARGET_TAB:
    case IDC_HOME:
    case IDC_MANAGE_EXTENSIONS:
    case IDC_MOVE_TAB_TO_NEW_WINDOW:
    case IDC_MUTE_TARGET_SITE:
    case IDC_NAME_WINDOW:
    case IDC_NEW_TAB_TO_RIGHT:
    case IDC_NEW_TAB:
    case IDC_OPEN_FILE:
    case IDC_PIN_TARGET_TAB:
    case IDC_PRINT:
    case IDC_RELOAD:
    case IDC_SAVE_PAGE:
    case IDC_SELECT_NEXT_TAB:
    case IDC_SELECT_PREVIOUS_TAB:
    case IDC_CYCLE_TO_NEXT_TAB:
    case IDC_CYCLE_TO_PREV_TAB:
    case IDC_SHOW_BOOKMARK_MANAGER:
    case IDC_SHOW_DOWNLOADS:
    case IDC_STOP:
    case IDC_TAB_SEARCH:
    case IDC_WINDOW_CLOSE_OTHER_TABS:
    case IDC_WINDOW_CLOSE_TABS_TO_RIGHT:
    case IDC_WINDOW_GROUP_TAB:
    case IDC_WINDOW_MUTE_SITE:
    case IDC_WINDOW_PIN_TAB: {
      // In the case where there is a modal dialog active (either app or
      // window), disable commands that would either try to put up their own
      // dialog or otherwise be confusing to invoke.
      result->enable &= ![AppController.sharedController keyWindowIsModal];
      break;
    }
    default:
      break;
  }

  // If the item is toggleable, find its toggle state and
  // try to update it.  This is a little awkward, but the alternative is
  // to check after a commandDispatch, which seems worse.
  // On Windows this logic happens in bookmark_bar_view.cc. This simply updates
  // the menu item; it does not display the bookmark bar itself.
  result->set_toggle_state = true;
  switch (tag) {
    default:
      result->set_toggle_state = false;
      break;
    case IDC_SHOW_BOOKMARK_BAR: {
      PrefService* prefs = browser->GetProfile()->GetPrefs();
      result->new_toggle_state =
          prefs->GetBoolean(bookmarks::prefs::kShowBookmarkBar);
      break;
    }
    case IDC_TOGGLE_FULLSCREEN_TOOLBAR: {
      web_app::AppBrowserController* app_controller =
          web_app::AppBrowserController::From(browser);
      if (app_controller) {
        result->new_toggle_state =
            app_controller->AlwaysShowToolbarInFullscreen();
      } else {
        PrefService* prefs = browser->GetProfile()->GetPrefs();
        result->new_toggle_state =
            prefs->GetBoolean(prefs::kShowFullscreenToolbar);
      }
      break;
    }
    case IDC_SHOW_FULL_URLS: {
      PrefService* prefs = browser->GetProfile()->GetPrefs();
      result->new_toggle_state =
          prefs->GetBoolean(omnibox::kPreventUrlElisionsInOmnibox);
      // Disable this menu option if the show full URLs pref is managed.
      result->enable =
          !prefs->FindPreference(omnibox::kPreventUrlElisionsInOmnibox)
               ->IsManaged();
      break;
    }
    case IDC_SHOW_GOOGLE_LENS_SHORTCUT: {
      PrefService* prefs = browser->GetProfile()->GetPrefs();
      result->new_toggle_state =
          prefs->GetBoolean(omnibox::kShowGoogleLensShortcut);
      // Disable this menu option if the LensOverlay feature is not enabled.
      result->enable =
          lens::features::IsOmniboxEntryPointEnabled() &&
          lens::LensOverlayEntryPointController::From(browser)->IsEnabled();
      break;
    }
    case IDC_SHOW_AI_MODE_OMNIBOX_BUTTON: {
      PrefService* prefs = browser->GetProfile()->GetPrefs();
      result->new_toggle_state =
          prefs->GetBoolean(omnibox::kShowAiModeOmniboxButton);
      // Disable this menu option if the AI Mode feature is not enabled.
      result->enable =
          omnibox::ShouldShowAimContextMenuOption(browser->GetProfile());
      break;
    }
    case IDC_SHOW_SEARCH_TOOLS: {
      PrefService* prefs = browser->GetProfile()->GetPrefs();
      result->new_toggle_state = prefs->GetBoolean(omnibox::kShowSearchTools);
      // Disable this menu option if the toolbelt feature is not enabled.
      result->enable = omnibox_feature_configs::Toolbelt::Get().enabled;
      break;
    }
    case IDC_TOGGLE_VERTICAL_TABS: {
      // TODO(crbug.com/475222200): When in immersive, swapping between tab
      // strip types create duplicate tab strips. Until that is resolved,
      // disable the ability to swap between tab strips while in immersive.
      if (auto* immersive_mode_controller =
              ImmersiveModeController::From(browser)) {
        result->set_hidden_state = true;
        result->new_hidden_state = immersive_mode_controller->IsEnabled();
      }
      if (auto* vertical_tab_strip_state_controller =
              tabs::VerticalTabStripStateController::From(browser)) {
        result->new_toggle_state =
            vertical_tab_strip_state_controller->ShouldDisplayVerticalTabs();
      }
      break;
    }
    case IDC_TOGGLE_VERTICAL_TABS_COLLAPSE: {
      if (auto* vertical_tab_strip_state_controller =
              tabs::VerticalTabStripStateController::From(browser)) {
        result->set_hidden_state = true;
        result->new_hidden_state =
            !vertical_tab_strip_state_controller->ShouldDisplayVerticalTabs();
        result->new_toggle_state =
            vertical_tab_strip_state_controller->GetCollapseState() !=
            tabs::VerticalTabStripCollapseState::kExpanded;
      }
      break;
    }
    case IDC_TOGGLE_JAVASCRIPT_APPLE_EVENTS: {
      PrefService* prefs = browser->GetProfile()->GetPrefs();
      result->new_toggle_state =
          prefs->GetBoolean(prefs::kAllowJavascriptAppleEvents);
      break;
    }
    case IDC_WINDOW_MUTE_SITE: {
      TabStripModel* model = browser->tab_strip_model();
      // Menu items may be validated during browser startup, before the
      // TabStripModel has been populated. Short-circuit to false in that case.
      result->new_toggle_state =
          !model->empty() && model->GetActiveTab() &&
          !model->WillContextMenuMuteSites(model->GetActiveTab()->GetHandle());
      break;
    }
    case IDC_WINDOW_PIN_TAB: {
      TabStripModel* model = browser->tab_strip_model();
      result->new_toggle_state =
          !model->empty() && model->GetActiveTab() &&
          !model->WillContextMenuPin(model->GetActiveTab()->GetHandle());
      break;
    }
    case IDC_WINDOW_GROUP_TAB: {
      TabStripModel* model = browser->tab_strip_model();
      result->new_toggle_state =
          !model->empty() && model->GetActiveTab() &&
          !model->WillContextMenuGroup(model->GetActiveTab()->GetHandle());
      break;
    }
    case IDC_GROUP_TARGET_TAB: {
      TabStripModel* model = browser->tab_strip_model();
      std::optional<int> index = chrome::GetKeyboardFocusedTabIndex(browser);
      result->new_toggle_state =
          index.has_value() &&
          !model->WillContextMenuGroup(
              model->GetTabAtIndex(index.value())->GetHandle());
      break;
    }
  }
}

bool BrowserNativeWidgetMac::WillExecuteCommand(
    int32_t command,
    ui::mojom::WindowOpenDisposition window_open_disposition,
    bool is_before_first_responder) {
  if (!browser_view_) {
    return false;
  }

  BrowserWindowInterface* const browser = browser_view_->browser();

  if (is_before_first_responder) {
    // The specification for this private extensions API is incredibly vague.
    // For now, we avoid triggering chrome commands prior to giving the
    // firstResponder a chance to handle the event.
    if (ui::GlobalAcceleratorListener::GetInstance() &&
        ui::GlobalAcceleratorListener::GetInstance()
            ->IsShortcutHandlingSuspended()) {
      return false;
    }

    // If a command is reserved, then we also have it bypass the main menu.
    // This is based on the rough approximation that reserved commands are
    // also the ones that we want to be quickly repeatable.
    // https://crbug.com/41385540.
    // The function IsReservedCommandOrKey does not examine its event argument
    // on macOS.
    input::NativeWebKeyboardEvent dummy_event(
        blink::WebInputEvent::Type::kKeyDown, 0, base::TimeTicks());
    if (!chrome::BrowserCommandController::From(browser)
             ->IsReservedCommandOrKey(command, dummy_event)) {
      return false;
    }
  }

  return true;
}

bool BrowserNativeWidgetMac::ExecuteCommand(
    int32_t command,
    ui::mojom::WindowOpenDisposition window_open_disposition,
    bool is_before_first_responder) {
  if (!WillExecuteCommand(command, window_open_disposition,
                          is_before_first_responder)) {
    return false;
  }

  // MenuController skips its own accelerator cancellation while a menu
  // Textfield has focus so editing and system shortcuts keep the menu open.
  if (views::MenuController* const menu_controller =
          views::MenuController::GetForOwnerWidget(GetWidget())) {
    menu_controller->Cancel(views::MenuController::ExitType::kAll);
  }

  BrowserWindowInterface* browser = browser_view_->browser();

  if (command == IDC_TOGGLE_VERTICAL_TABS) {
    if (auto* controller =
            tabs::VerticalTabStripStateController::From(browser)) {
      const bool is_vertical = !controller->ShouldDisplayVerticalTabs();
      tabs::RecordVerticalTabStripModeChanged(
          is_vertical, tabs::VerticalTabStripEntryPoint::kMacViewMenu);
    }
  } else if (command == IDC_TOGGLE_VERTICAL_TABS_COLLAPSE) {
    if (auto* controller =
            tabs::VerticalTabStripStateController::From(browser)) {
      const bool is_view_menu = IsCommandTriggeredFromMacMenu(
          IDC_VIEW_MENU, IDC_TOGGLE_VERTICAL_TABS_COLLAPSE);

      if (is_view_menu) {
        if (controller->IsCollapsed()) {
          base::RecordAction(base::UserMetricsAction(
              "VerticalTabs_TabStrip_ViewMenuToggleUncollapsed"));
        } else {
          base::RecordAction(base::UserMetricsAction(
              "VerticalTabs_TabStrip_ViewMenuToggleCollapsed"));
        }
      } else {
        if (controller->IsCollapsed()) {
          base::RecordAction(base::UserMetricsAction(
              "VerticalTabs_TabStrip_KeyboardShortcutToggleUncollapsed"));
        } else {
          base::RecordAction(base::UserMetricsAction(
              "VerticalTabs_TabStrip_KeyboardShortcutToggleCollapsed"));
        }
      }
    }
  } else if (command == IDC_NEW_SPLIT_TAB) {
    const bool is_tab_menu =
        IsCommandTriggeredFromMacMenu(IDC_TAB_MENU, IDC_NEW_SPLIT_TAB);

    split_tabs::SplitTabCreatedSource source =
        is_tab_menu ? split_tabs::SplitTabCreatedSource::kMacMenuBar
                    : split_tabs::SplitTabCreatedSource::kKeyboardShortcut;

    if (!browser->tab_strip_model()->GetActiveTab()->IsSplit()) {
      chrome::NewSplitTab(browser, split_tabs::SplitTabLayout::kSideBySide,
                          source);
      return true;
    }
  }

  base::TimeTicks event_time;
  if (redispatched_event_time_.has_value()) {
    event_time = *redispatched_event_time_;
  } else if (!GetNSWindowHost()->application_host()) {
    // Out-of-process PWA app shims skip `[NSApp currentEvent]` because their
    // input originated in the shim process, not the browser process.
    event_time = ui::EventTimeFromNSEvent([NSApp currentEvent]);
  }

  if (!event_time.is_null()) {
    chrome::ExecuteCommandWithDispositionAndContext(
        browser, command, window_open_disposition,
        actions::ActionInvocationContext::Builder()
            .SetProperty(chrome::kActionInvocationEventTimeKey, event_time)
            .Build());
  } else {
    chrome::ExecuteCommandWithDisposition(browser, command,
                                          window_open_disposition);
  }
  return true;
}

void BrowserNativeWidgetMac::PopulateCreateWindowParams(
    const views::Widget::InitParams& widget_params,
    remote_cocoa::mojom::CreateWindowParams* params) {
  params->style_mask = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                       NSWindowStyleMaskMiniaturizable |
                       NSWindowStyleMaskResizable;
  CHECK(browser_view_);
  if (browser_view_->GetIsFloatingType()) {
    // Picture in Picture and floating windows, even if they are part of a web
    // app, draw their own title bar and decorations.  Note that
    // `GetIsWebAppType()` might also be true here, so it's important that this
    // check is first.
    params->window_class = remote_cocoa::mojom::WindowClass::kFrameless;
    params->style_mask = NSWindowStyleMaskFullSizeContentView |
                         NSWindowStyleMaskTitled | NSWindowStyleMaskResizable;
    params->window_title_hidden = true;
  } else if (browser_view_->GetIsNormalType() ||
             browser_view_->GetIsWebAppType()) {
    params->window_class = remote_cocoa::mojom::WindowClass::kBrowser;
    params->style_mask |= NSWindowStyleMaskFullSizeContentView;

    // Ensure tabstrip/profile button are visible.
    params->titlebar_appears_transparent = true;

    // Hosted apps draw their own window title.
    if (browser_view_->GetIsWebAppType()) {
      params->window_title_hidden = true;
    }
  } else {
    params->window_class = remote_cocoa::mojom::WindowClass::kDefault;
  }
  params->animation_enabled = true;
}

void BrowserNativeWidgetMac::CreateInProcessNSWindow(
    const remote_cocoa::mojom::CreateWindowParams* params) {
  CHECK(browser_view_);
  NativeWidgetMac::CreateInProcessNSWindow(params);
  NativeWidgetMacNSWindow* ns_window =
      GetNSWindowHost()->GetInProcessNSWindow();
  touch_bar_delegate_ = [[BrowserWindowTouchBarViewsDelegate alloc]
      initWithBrowser:browser_view_->browser()
               window:ns_window];
  [ns_window setWindowTouchBarDelegate:touch_bar_delegate_];
}

remote_cocoa::ApplicationHost*
BrowserNativeWidgetMac::GetRemoteCocoaApplicationHost() {
  if (auto* host = GetHostForBrowser(browser_view_)) {
    return host->GetRemoteCocoaApplicationHost();
  }
  return nullptr;
}

void BrowserNativeWidgetMac::OnWindowInitialized() {
  if (auto* bridge = GetInProcessNSWindowBridge()) {
    bridge->SetCommandDispatcher([[ChromeCommandDispatcherDelegate alloc] init],
                                 [[BrowserWindowCommandHandler alloc] init]);
  } else {
    if (auto* host = GetHostForBrowser(browser_view_)) {
      host->GetAppShim()->CreateCommandDispatcherForWidget(
          GetNSWindowHost()->bridged_native_widget_id());
    }
  }
}

void BrowserNativeWidgetMac::OnWidgetInitDone() {
  NativeWidgetMac::OnWidgetInitDone();
  if (!GetWidget()->HasObserver(this)) {
    GetWidget()->AddObserver(this);
  }
  paint_as_active_subscription_ =
      GetWidget()->RegisterPaintAsActiveChangedCallback(
          base::BindRepeating(&BrowserNativeWidgetMac::UpdateBackgroundColor,
                              base::Unretained(this)));
  // GlassFrameService is only available if glass frame is enabled.
  if (auto* const glass_frame_service = GlassFrameService::GetInstance()) {
    glass_eligibility_subscription_ =
        glass_frame_service->RegisterGlassFrameEligibilityChangedCallback(
            browser_view_->browser(),
            base::BindRepeating(&BrowserNativeWidgetMac::UpdateGlassEligibility,
                                base::Unretained(this)));
    multiple_open_profiles_subscription_ =
        glass_frame_service->RegisterMultipleOpenProfilesChangedCallback(
            base::BindRepeating(&BrowserNativeWidgetMac::UpdateBackgroundColor,
                                base::Unretained(this)));
    if (glass_frame_service->IsBrowserWindowEligible(
            browser_view_->browser())) {
      UpdateGlassEligibility(true);
    }
  }

  // The location bar takes focus inside Widget::Show(), and with an input
  // method such as Japanese, AppKit then activates that input method for the
  // window, which blocks the main thread before the first frame. Hold the
  // activation back until the first frame is on screen.
  //
  // This runs at widget init because the compositor exists by now and focus
  // comes later, in Show(). Only in-process windows are deferred: the setter
  // is not part of the remote_cocoa mojo interface, so windows hosted in an
  // app shim keep today's behavior.
  if (base::FeatureList::IsEnabled(
          features::kMacDeferInputContextUntilFirstPaint)) {
    auto* const bridge = GetInProcessNSWindowBridge();
    auto* const compositor = GetWidget()->GetCompositor();
    if (bridge && compositor) {
      bridge->SetDeferInputContextActivation(true);
      compositor->RequestSuccessfulPresentationTimeForNextFrame(
          base::BindOnce(&BrowserNativeWidgetMac::OnFirstFramePresented,
                         input_context_weak_ptr_factory_.GetWeakPtr()));
    }
  }
}

void BrowserNativeWidgetMac::OnFirstFramePresented(
    const viz::FrameTimingDetails& frame_timing_details) {
  // Presentation feedback can arrive inside the compositor's begin-frame
  // handling, and ending the deferral runs the input method activation
  // synchronously. Post it, so the activation does not hold back the frame
  // being produced, and does not run inside the compositor's callback loop.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&BrowserNativeWidgetMac::EndInputContextDeferral,
                     input_context_weak_ptr_factory_.GetWeakPtr()));
}

void BrowserNativeWidgetMac::EndInputContextDeferral() {
  if (auto* const bridge = GetInProcessNSWindowBridge()) {
    bridge->SetDeferInputContextActivation(false);
  }
}

void BrowserNativeWidgetMac::OnWidgetThemeChanged(views::Widget* widget) {
  NativeWidgetMac::OnWidgetThemeChanged(widget);
  UpdateBackgroundColor();
}

void BrowserNativeWidgetMac::OnWindowDestroying(
    gfx::NativeWindow native_window) {
  weak_ptr_factory_.InvalidateWeakPtrs();
  // Drop a pending end of the input-context deferral, so it does not run on a
  // closing window.
  input_context_weak_ptr_factory_.InvalidateWeakPtrs();
  // Clear delegates set in CreateInProcessNSWindow() to prevent objects with a
  // reference to |window| attempting to validate commands by looking for a
  // Browser*.
  NativeWidgetMacNSWindow* ns_window =
      base::apple::ObjCCastStrict<NativeWidgetMacNSWindow>(
          native_window.GetNativeNSWindow());
  [ns_window setWindowTouchBarDelegate:nil];
}

void BrowserNativeWidgetMac::OnWidgetActivationChanged(views::Widget* widget,
                                                       bool active) {
  last_theme_color_.reset();
  UpdateBackgroundColor();
}

void BrowserNativeWidgetMac::EnabledStateChangedForCommand(int id,
                                                           bool enabled) {
  switch (id) {
    case IDC_BACK:
      GetNSWindowHost()->CanGoBack(enabled);
      break;
    case IDC_FORWARD:
      GetNSWindowHost()->CanGoForward(enabled);
      break;
    default:
      NOTREACHED();
  }
}

////////////////////////////////////////////////////////////////////////////////
// BrowserNativeWidgetMac, BrowserNativeWidget implementation:

views::Widget::InitParams BrowserNativeWidgetMac::GetWidgetParams(
    views::Widget::InitParams::Ownership ownership) {
  views::Widget::InitParams params(ownership);
  params.native_widget = this;
  return params;
}

bool BrowserNativeWidgetMac::UseCustomFrame() const {
  return browser_view_ && browser_view_->GetIsFloatingType();
}

bool BrowserNativeWidgetMac::UsesNativeSystemMenu() const {
  return false;
}

bool BrowserNativeWidgetMac::ShouldSaveWindowPlacement() const {
  return true;
}

void BrowserNativeWidgetMac::GetWindowPlacement(
    gfx::Rect* bounds,
    ui::mojom::WindowShowState* show_state) const {
  return NativeWidgetMac::GetWindowPlacement(bounds, show_state);
}

content::KeyboardEventProcessingResult
BrowserNativeWidgetMac::PreHandleKeyboardEvent(
    const input::NativeWebKeyboardEvent& event) {
  // On macOS, all keyEquivalents that use modifier keys are handled by
  // -[CommandDispatcher performKeyEquivalent:]. If this logic is being hit,
  // it means that the event was not handled, so we must return either
  // NOT_HANDLED or NOT_HANDLED_IS_SHORTCUT.
  NSEvent* ns_event = event.os_event.Get();
  if (EventUsesPerformKeyEquivalent(ns_event)) {
    int command_id = CommandForKeyEvent(ns_event).chrome_command;
    if (command_id == -1) {
      command_id = DelayedWebContentsCommandForKeyEvent(ns_event);
    }
    if (command_id != -1) {
      return content::KeyboardEventProcessingResult::NOT_HANDLED_IS_SHORTCUT;
    }
  }

  return content::KeyboardEventProcessingResult::NOT_HANDLED;
}

bool BrowserNativeWidgetMac::HandleKeyboardEvent(
    const input::NativeWebKeyboardEvent& event) {
  if (!ShouldHandleKeyboardEvent(event)) {
    return false;
  }

  // Redispatch the event. If it's a keyEquivalent:, this gives
  // CommandDispatcher the opportunity to finish passing the event to consumers.
  // Guard restoration with a WeakPtr because RedispatchKeyEvent() can
  // synchronously close and destroy `this`.
  const std::optional<base::TimeTicks> previous_event_time =
      redispatched_event_time_;
  redispatched_event_time_ = ui::EventTimeFromNSEvent(event.os_event.Get());
  const base::WeakPtr<BrowserNativeWidgetMac> weak_this =
      redispatch_weak_ptr_factory_.GetWeakPtr();
  const bool handled =
      GetNSWindowHost()->RedispatchKeyEvent(event.os_event.Get());
  if (weak_this) {
    redispatched_event_time_ = previous_event_time;
  }
  return handled;
}

bool BrowserNativeWidgetMac::ShouldRestorePreviousBrowserWidgetState() const {
  return true;
}

bool BrowserNativeWidgetMac::ShouldUseInitialVisibleOnAllWorkspaces() const {
  return true;
}

void BrowserNativeWidgetMac::AnnounceTextInInProcessWindow(
    const std::u16string& text) {
  NSAccessibilityPriorityLevel priority = NSAccessibilityPriorityHigh;
  NSDictionary* notification_info = @{
    NSAccessibilityAnnouncementKey : base::SysUTF16ToNSString(text),
    NSAccessibilityPriorityKey : @(priority)
  };

  NSWindow* ns_window = GetNSWindowHost()->GetInProcessNSWindow();
  if (ns_window) {
    NSAccessibilityPostNotificationWithUserInfo(
        ns_window, NSAccessibilityAnnouncementRequestedNotification,
        notification_info);
  }
}

void BrowserNativeWidgetMac::OnVerticalTabStripModeChanged(
    tabs::VerticalTabStripStateController* controller) {
  last_theme_color_.reset();
  UpdateBackgroundGeometry();
  UpdateBackgroundColor();
}

void BrowserNativeWidgetMac::OnVerticalTabStripCollapseChanged(
    tabs::VerticalTabStripCollapseState state) {
  UpdateBackgroundGeometry();
}

void BrowserNativeWidgetMac::OnVerticalTabStripResizingChanged(
    bool is_resizing) {
  UpdateBackgroundGeometry();
}

void BrowserNativeWidgetMac::RemoveGlassBackground(
    const viz::FrameTimingDetails& frame_timing_details) {
  if (last_is_glass_eligible_) {
    return;
  }

  if (!GetNSWindowHost()) {
    return;
  }

  NSWindow* const ns_window = GetNSWindowHost()->GetInProcessNSWindow();
  if (!ns_window) {
    return;
  }

  GetNSWindowHost()->SetLayerAndCompositorOpaque(true);
  [ns_window setBackgroundColor:[NSColor windowBackgroundColor]];
  [ns_window setOpaque:YES];
  if (glass_background_view_) {
    [glass_background_view_ removeFromSuperview];
    glass_background_view_ = nil;
  }
  if (tint_view_) {
    [tint_view_ removeFromSuperview];
    tint_view_ = nil;
  }
  if (opaque_background_view_) {
    [opaque_background_view_ removeFromSuperview];
    opaque_background_view_ = nil;
  }
  last_theme_color_.reset();
  last_is_vertical_tabs_.reset();
  has_multiple_profiles_open_ = false;
}

bool BrowserNativeWidgetMac::IsGlassEligible() const {
  if (auto* const glass_frame_service = GlassFrameService::GetInstance()) {
    if (auto* const browser = browser_view_->browser()) {
      return glass_frame_service->IsBrowserWindowEligible(browser);
    }
  }
  return false;
}

void BrowserNativeWidgetMac::UpdateGlassEligibility(bool is_glass_eligible) {
  if (!GetNSWindowHost()) {
    return;
  }

  NSWindow* const ns_window = GetNSWindowHost()->GetInProcessNSWindow();
  if (!ns_window) {
    return;
  }

  CHECK_NE(last_is_glass_eligible_, is_glass_eligible);

  last_is_glass_eligible_ = is_glass_eligible;
  weak_ptr_factory_.InvalidateWeakPtrs();

  if (!is_glass_eligible) {
    // While waiting for the opaque frame to present, update the underlying view
    // background to the inactive theme color.
    UpdateBackgroundColor();

    // Defer tearing down the glass views and switching the window/compositor
    // to opaque until the compositor presents the newly-painted opaque frame.
    // This avoids a white flash during the transition.
    auto* const compositor = GetWidget()->GetCompositor();
    CHECK(compositor);
    compositor->RequestSuccessfulPresentationTimeForNextFrame(
        base::BindOnce(&BrowserNativeWidgetMac::RemoveGlassBackground,
                       weak_ptr_factory_.GetWeakPtr()));
    return;
  }

  if (@available(macOS 26.0, *)) {
    GetNSWindowHost()->SetLayerAndCompositorOpaque(false);
    [ns_window setOpaque:NO];

    // A completely transparent background ([NSColor clearColor]) causes AppKit
    // to continuously invalidate the window surface, resulting in high CPU
    // and energy usage. Using an almost-transparent color (alpha 0.001) avoids
    // this performance issue while remaining visually indistinguishable.
    [ns_window setBackgroundColor:[[NSColor windowBackgroundColor]
                                      colorWithAlphaComponent:0.001]];

    if (!glass_background_view_) {
      NSView* const content_view = [ns_window contentView];

      NSGlassEffectView* const glass_view =
          [[GlassFrameBackgroundView alloc] initWithFrame:content_view.bounds];
      glass_view.wantsLayer = YES;
      glass_view.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
      glass_view.style = NSGlassEffectViewStyleRegular;

      glass_view.tintColor = [NSColor clearColor];

      NSView* tint_view = [[NSView alloc] initWithFrame:glass_view.bounds];
      tint_view.wantsLayer = YES;
      tint_view.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;

      tint_view_ = tint_view;
      [glass_view addSubview:tint_view_];

      glass_background_view_ = glass_view;
      [content_view addSubview:glass_background_view_
                    positioned:NSWindowBelow
                    relativeTo:nil];

      NSView* opaque_view =
          [[OpaqueFrameBackgroundView alloc] initWithFrame:content_view.bounds];
      opaque_view.identifier =
          remote_cocoa::kOpaqueFrameBackgroundViewIdentifier;
      opaque_view.wantsLayer = YES;
      opaque_view.layer.opaque = YES;
      opaque_background_view_ = opaque_view;
      [content_view addSubview:opaque_background_view_
                    positioned:NSWindowBelow
                    relativeTo:glass_background_view_];
    }

    UpdateBackgroundGeometry();
    UpdateBackgroundColor();
  }
}

void BrowserNativeWidgetMac::UpdateBackgroundGeometry() {
  if (!glass_background_view_ || !GetNSWindowHost()) {
    return;
  }

  NSWindow* const ns_window = GetNSWindowHost()->GetInProcessNSWindow();
  if (!ns_window) {
    return;
  }

  NSView* const content_view = [ns_window contentView];

  const int content_width = static_cast<int>(content_view.bounds.size.width);
  const int content_height = static_cast<int>(content_view.bounds.size.height);

  const std::optional<int> target_width = GetGlassFrameWidth();
  const std::optional<int> target_height = GetGlassFrameHeight();

  int glass_x = 0;
  int glass_y = 0;
  int glass_width = content_width;
  int glass_height = content_height;
  NSAutoresizingMaskOptions mask = 0;

  if (!target_width.has_value()) {
    mask |= NSViewWidthSizable;
  } else {
    glass_width = *target_width;
    glass_x = base::i18n::IsRTL() ? (content_width - glass_width) : 0;
    mask |= base::i18n::IsRTL() ? NSViewMinXMargin : NSViewMaxXMargin;
  }

  if (!target_height.has_value()) {
    mask |= NSViewHeightSizable;
  } else {
    glass_height = *target_height;
    glass_y = content_height - glass_height;
    mask |= NSViewMinYMargin;
  }

  const NSRect glass_frame =
      NSMakeRect(glass_x, glass_y, glass_width, glass_height);

  glass_background_view_.frame = glass_frame;
  glass_background_view_.autoresizingMask = mask;
  if (tint_view_) {
    tint_view_.frame = glass_background_view_.bounds;
  }

  if (opaque_background_view_) {
    int opaque_x = 0;
    int opaque_y = 0;
    int opaque_width = content_width;
    int opaque_height = content_height;
    NSAutoresizingMaskOptions opaque_mask = 0;

    // Compute the bounds for the opaque view which is basically covers
    // the remaining portion of the window that isn't occupied by glass.
    // Unlike glass view, opaque view must resize in both directions.
    if (target_width.has_value()) {
      opaque_width = std::max(0, content_width - glass_width);
      opaque_x = base::i18n::IsRTL() ? 0 : glass_width;
      opaque_mask = NSViewWidthSizable | NSViewHeightSizable;
    }

    if (target_height.has_value()) {
      opaque_height = std::max(0, content_height - glass_height);
      opaque_y = 0;
      opaque_mask = NSViewWidthSizable | NSViewHeightSizable;
    }

    opaque_background_view_.frame =
        NSMakeRect(opaque_x, opaque_y, opaque_width, opaque_height);
    opaque_background_view_.autoresizingMask = opaque_mask;
  }
}

void BrowserNativeWidgetMac::UpdateBackgroundColor() {
  if (!tint_view_ || !browser_view_) {
    return;
  }

  const bool is_active = GetWidget()->ShouldPaintAsActive();
  const SkColor theme_color = browser_view_->GetColorProvider()->GetColor(
      is_active ? ui::kColorFrameActive : ui::kColorFrameInactive);

  const bool is_vertical_tabs = browser_view_->ShouldDrawVerticalTabStrip();

  auto* const glass_frame_service = GlassFrameService::GetInstance();
  const bool are_multiple_profiles_open =
      glass_frame_service && glass_frame_service->HasMultipleOpenProfiles();

  // Avoid updating the background view if the theme colors, tab strip
  // orientation, and multiple open profiles state haven't changed.
  if (last_theme_color_ == theme_color &&
      last_is_vertical_tabs_ == is_vertical_tabs &&
      has_multiple_profiles_open_ == are_multiple_profiles_open) {
    return;
  }

  last_theme_color_ = theme_color;
  last_is_vertical_tabs_ = is_vertical_tabs;
  has_multiple_profiles_open_ = are_multiple_profiles_open;

  const double tint_opacity =
      GetGlassFrameTintOpacity(color_utils::IsDark(theme_color),
                               is_vertical_tabs, has_multiple_profiles_open_);

  const CGFloat r = SkColorGetR(theme_color) / 255.0;
  const CGFloat g = SkColorGetG(theme_color) / 255.0;
  const CGFloat b = SkColorGetB(theme_color) / 255.0;

  tint_view_.layer.backgroundColor =
      [NSColor colorWithSRGBRed:r green:g blue:b alpha:tint_opacity].CGColor;

  if (opaque_background_view_) {
    opaque_background_view_.layer.backgroundColor =
        [NSColor colorWithSRGBRed:r green:g blue:b alpha:1.0].CGColor;
  }
}
