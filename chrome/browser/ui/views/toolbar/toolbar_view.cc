// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/toolbar/toolbar_view.h"

#include <algorithm>
#include <memory>
#include <utility>

#include "base/command_line.h"
#include "base/containers/fixed_flat_map.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/i18n/number_formatting.h"
#include "base/i18n/rtl.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/user_metrics.h"
#include "base/metrics/user_metrics_action.h"
#include "base/notimplemented.h"
#include "base/strings/utf_string_conversions.h"
#include "base/trace_event/trace_event.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/actor/ui/actor_ui_metrics.h"
#include "chrome/browser/agents/agent_prefs.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/command_updater.h"
#include "chrome/browser/glic/browser_ui/activity_list_bubble/glic_activity_list_bubble.h"
#include "chrome/browser/glic/browser_ui/activity_list_bubble/glic_activity_list_bubble_controller.h"
#include "chrome/browser/glic/browser_ui/glic_actor_nudge_controller.h"
#include "chrome/browser/glic/browser_ui/glic_nudge_controller.h"
#include "chrome/browser/glic/browser_ui/glic_split_button_controller.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_feature.h"
#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/public/service/glic_instance_coordinator.h"
#include "chrome/browser/glic/public/service/legacy_glic_activity_manager.h"
#include "chrome/browser/media/router/media_router_feature.h"
#include "chrome/browser/performance_manager/public/user_tuning/user_tuning_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profiles_state.h"
#include "chrome/browser/themes/theme_properties.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/ai_overlay_dialog/ai_overlay_dialog_controller.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_command_controller.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_content_setting_bubble_model_delegate.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/global_error/global_error.h"
#include "chrome/browser/ui/global_error/global_error_service.h"
#include "chrome/browser/ui/global_error/global_error_service_factory.h"
#include "chrome/browser/ui/intent_picker_tab_helper.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/omnibox/omnibox_view.h"
#include "chrome/browser/ui/page_action/page_action_properties_provider.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_prefs.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state_controller.h"
#include "chrome/browser/ui/toolbar/app_menu_model.h"
#include "chrome/browser/ui/toolbar/chrome_labs/chrome_labs_prefs.h"
#include "chrome/browser/ui/toolbar/chrome_labs/chrome_labs_utils.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/view_ids.h"
#include "chrome/browser/ui/views/agents/agent_toolbar_buttons_container.h"
#include "chrome/browser/ui/views/bookmarks/bookmark_bubble_view.h"
#include "chrome/browser/ui/views/contextual_tasks/contextual_tasks_close_tab_button.h"
#include "chrome/browser/ui/views/extensions/extension_popup.h"
#include "chrome/browser/ui/views/extensions/extensions_container_views.h"
#include "chrome/browser/ui/views/extensions/extensions_toolbar_button.h"
#include "chrome/browser/ui/views/extensions/extensions_toolbar_coordinator.h"
#include "chrome/browser/ui/views/extensions/extensions_toolbar_desktop.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/custom_corners_background.h"
#include "chrome/browser/ui/views/frame/top_container_view.h"
#include "chrome/browser/ui/views/global_media_controls/media_toolbar_button.h"
#include "chrome/browser/ui/views/global_media_controls/media_toolbar_button_contextual_menu.h"
#include "chrome/browser/ui/views/global_media_controls/media_toolbar_button_view.h"
#include "chrome/browser/ui/views/intent_picker_bubble_view.h"
#include "chrome/browser/ui/views/location_bar/webui_location_bar.h"
#include "chrome/browser/ui/views/page_action/page_action_container_view.h"
#include "chrome/browser/ui/views/page_action/page_action_view.h"
#include "chrome/browser/ui/views/page_action/page_action_view_interface.h"
#include "chrome/browser/ui/views/performance_controls/battery_saver_button.h"
#include "chrome/browser/ui/views/performance_controls/performance_intervention_button.h"
#include "chrome/browser/ui/views/profiles/avatar_toolbar_button.h"
#include "chrome/browser/ui/views/side_panel/side_panel.h"
#include "chrome/browser/ui/views/tabs/glic/glic_and_actor_buttons_container.h"
#include "chrome/browser/ui/views/tabs/tab_strip.h"
#include "chrome/browser/ui/views/tabs/tab_strip_controller.h"
#include "chrome/browser/ui/views/toolbar/app_menu.h"
#include "chrome/browser/ui/views/toolbar/app_menu_control.h"
#include "chrome/browser/ui/views/toolbar/avatar_toolbar_button_interface.h"
#include "chrome/browser/ui/views/toolbar/back_forward_button.h"
#include "chrome/browser/ui/views/toolbar/browser_app_menu_button.h"
#include "chrome/browser/ui/views/toolbar/chrome_labs/chrome_labs_coordinator.h"
#include "chrome/browser/ui/views/toolbar/home_button.h"
#include "chrome/browser/ui/views/toolbar/overflow_menu.h"
#include "chrome/browser/ui/views/toolbar/pinned_toolbar_actions_container.h"
#include "chrome/browser/ui/views/toolbar/reload_button.h"
#include "chrome/browser/ui/views/toolbar/split_tabs_button.h"
#include "chrome/browser/ui/views/toolbar/toolbar_button.h"
#include "chrome/browser/ui/views/toolbar/toolbar_controller.h"
#include "chrome/browser/ui/views/toolbar/toolbar_divider.h"
#include "chrome/browser/ui/views/toolbar/toolbar_glic_actor_task_icon.h"
#include "chrome/browser/ui/views/toolbar/toolbar_glic_button.h"
#include "chrome/browser/ui/views/toolbar/toolbar_icon_container_view.h"
#include "chrome/browser/ui/views/toolbar/webui_back_forward_control.h"
#include "chrome/browser/ui/views/toolbar/webui_toolbar_web_view.h"
#include "chrome/browser/ui/views/zoom/zoom_view_controller.h"
#include "chrome/browser/ui/web_applications/app_browser_controller.h"
#include "chrome/browser/ui/window_feature_controller/window_feature_controller.h"
#include "chrome/browser/web_applications/link_capturing_features.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/grit/theme_resources.h"
#include "components/autofill/core/common/autofill_payments_features.h"
#include "components/contextual_tasks/public/features.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/omnibox/browser/location_bar_model.h"
#include "components/prefs/pref_service.h"
#include "components/safe_browsing/core/common/features.h"
#include "components/send_tab_to_self/features.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/strings/grit/components_strings.h"
#include "content/public/browser/render_view_host.h"
#include "content/public/browser/web_contents.h"
#include "third_party/skia/include/core/SkPath.h"
#include "third_party/skia/include/core/SkPathBuilder.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/actions/actions.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/theme_provider.h"
#include "ui/base/ui_base_features.h"
#include "ui/base/window_open_disposition_utils.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/compositor/layer.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/image/canvas_image_source.h"
#include "ui/gfx/paint_vector_icon.h"
#include "ui/gfx/scoped_canvas.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/actions/action_view_controller.h"
#include "ui/views/background.h"
#include "ui/views/cascading_property.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/separator.h"
#include "ui/views/layout/fill_layout.h"
#include "ui/views/layout/flex_layout.h"
#include "ui/views/layout/flex_layout_view.h"
#include "ui/views/layout/proposed_layout.h"
#include "ui/views/mouse_watcher.h"
#include "ui/views/mouse_watcher_view_host.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/tooltip_manager.h"
#include "ui/views/widget/widget.h"

#if defined(USE_AURA)
#include <array>

#include "ui/aura/window_occlusion_tracker.h"
#endif

using base::UserMetricsAction;
using content::WebContents;

DEFINE_UI_CLASS_PROPERTY_TYPE(ActionItemEngagedIndicatorStyle)
DEFINE_UI_CLASS_PROPERTY_KEY(bool, kActionItemUnderlineIndicatorKey, false)
DEFINE_UI_CLASS_PROPERTY_KEY(ActionItemEngagedIndicatorStyle,
                             kActionItemEngagedIndicatorStyleKey,
                             ActionItemEngagedIndicatorStyle::kUnderline)

namespace {

// Gets the display mode for a given browser.
ToolbarView::DisplayMode GetDisplayMode(BrowserWindowInterface* browser) {
  // Checked in this order because even tabbed PWAs use the CUSTOM_TAB
  // display mode.
  if (web_app::AppBrowserController::IsWebApp(browser)) {
    return ToolbarView::DisplayMode::kCustomTab;
  }

  if (WindowFeatureController::From(browser)->SupportsWindowFeature(
          WindowFeatureController::WindowFeature::kFeatureTabStrip)) {
    return ToolbarView::DisplayMode::kNormal;
  }

  return ToolbarView::DisplayMode::kLocation;
}

auto& GetViewCommandMap() {
  static constexpr auto kViewCommandMap = base::MakeFixedFlatMap<int, int>(
      {{VIEW_ID_BACK_BUTTON, IDC_BACK},
       {VIEW_ID_FORWARD_BUTTON, IDC_FORWARD},
       {VIEW_ID_HOME_BUTTON, IDC_HOME},
       {VIEW_ID_RELOAD_BUTTON, IDC_RELOAD},
       {VIEW_ID_AVATAR_BUTTON, IDC_SHOW_AVATAR_MENU}});
  return kViewCommandMap;
}

constexpr int kBrowserAppMenuRefreshCollapsedMargin = 2;
constexpr int kInsideBorderAroundGlicButtons = 2;
constexpr int kGlicButtonMargin = 5;

// Returns whether `point` should be treated as part of the caption area in
// `view`. Recursively traverses into icon containers to correctly handle
// padding between buttons.
bool IsPositionInWindowCaptionForView(const views::View* view,
                                      const gfx::Point& point) {
  for (const views::View* child : view->children()) {
    if (!child->GetVisible() || !child->bounds().Contains(point)) {
      continue;
    }
    // Recurse into known icon container types to check their children.
    if (views::IsViewClass<ToolbarIconContainerView>(child) ||
        views::IsViewClass<agents::AgentToolbarButtonsContainer>(child) ||
        views::IsViewClass<page_actions::PageActionContainerView>(child)) {
      const gfx::Point point_in_child =
          views::View::ConvertPointToTarget(view, child, point);
      return IsPositionInWindowCaptionForView(child, point_in_child);
    }
    // The WebUI toolbar hosts its controls in a single WebView, so ask it
    // whether the point falls between its controls rather than on one.
    if (const auto* webui_toolbar =
            views::AsViewClass<WebUIToolbarWebView>(child)) {
      return webui_toolbar->IsPositionInWindowCaption(
          views::View::ConvertPointToTarget(view, child, point));
    }
    // Separators and dividers are non-interactive and should be treated
    // as caption area.
    if (views::IsViewClass<views::Separator>(child) ||
        views::IsViewClass<ToolbarDivider>(child)) {
      return true;
    }
    // The point hit an interactive control (button, location bar, etc.).
    return false;
  }
  // The point is not in any child's bounds — it's in empty space between
  // children, padding, or above/below a child. In VTS mode the toolbar is
  // at the very top of the window, so all non-interactive areas should be
  // draggable regardless of vertical position.
  return true;
}

void SetRefreshMargins(views::View* button, bool expanded) {
  button->SetProperty(
      views::kMarginsKey,
      gfx::Insets::VH(
          0, expanded ? GetLayoutConstant(
                            LayoutConstant::kToolbarButtonRefreshExpandedMargin)
                      : kBrowserAppMenuRefreshCollapsedMargin));
}

bool IsGlicLeftOfProfile() {
  return features::kGlicToolbarButtonLocationParam.Get() ==
             features::GlicToolbarButtonLocation::kLeftOfProfileChip ||
         features::kGlicToolbarButtonLocationParam.Get() ==
             features::GlicToolbarButtonLocation::
                 kLeftOfProfileChipWithBackground;
}

// Returns the edge of the agent buttons closest to the center of the window,
// where the agent notification center button sits.
agents::AgentToolbarButtonsContainer::NotificationCenterButtonEdge
GetNotificationCenterButtonEdge(agents::prefs::EntryPointPosition position) {
  switch (position) {
    case agents::prefs::EntryPointPosition::kLeftOfOmnibox:
      return agents::AgentToolbarButtonsContainer::
          NotificationCenterButtonEdge::kTrailing;
    case agents::prefs::EntryPointPosition::kRightOfOmnibox:
    case agents::prefs::EntryPointPosition::kTabStrip:
      return agents::AgentToolbarButtonsContainer::
          NotificationCenterButtonEdge::kLeading;
  }
}

}  // namespace

////////////////////////////////////////////////////////////////////////////////
// ToolbarView, public:

DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(ToolbarView, kToolbarElementId);

ToolbarView::ToolbarView(BrowserWindowInterface* browser,
                         BrowserView* browser_view)
    : AnimationDelegateViews(this),
      browser_(browser),
      browser_view_(browser_view),
      app_menu_icon_controller_(browser->GetProfile(), this),
      display_mode_(GetDisplayMode(browser)) {
  // WebApp type-browsers set their own ToolbarButtonProvider.
  if (!web_app::AppBrowserController::IsWebApp(browser)) {
    scoped_unowned_user_data_.emplace(browser_->GetUnownedUserDataHost(),
                                      *this);
  }

  SetID(VIEW_ID_TOOLBAR);
  SetProperty(views::kElementIdentifierKey, kToolbarElementId);

  GetViewAccessibility().SetRole(ax::mojom::Role::kToolbar);

  if (display_mode_ == DisplayMode::kNormal) {
    for (const auto& view_and_command : GetViewCommandMap()) {
      chrome::AddCommandObserver(browser_, view_and_command.second, this);
    }
  }
  views::SetCascadingColorProviderColor(this, views::kCascadingBackgroundColor,
                                        kColorToolbar);

  mouse_watcher_ = std::make_unique<views::MouseWatcher>(
      std::make_unique<views::MouseWatcherViewHost>(this, gfx::Insets()), this);
}

ToolbarView::~ToolbarView() {
  if (glic_split_button_controller_) {
    glic_split_button_controller_->SetVerticalTabsDelegate(nullptr);
  }

  if (display_mode_ != DisplayMode::kNormal) {
    return;
  }

  if (overflow_button_) {
    overflow_button_->set_toolbar_controller(nullptr);
  }

  for (const auto& view_and_command : GetViewCommandMap()) {
    chrome::RemoveCommandObserver(browser_, view_and_command.second, this);
  }
}

// Forwards the early teardown request to the WebUI toolbar web view to stop
// renderer script execution before IPC disconnection.
void ToolbarView::DestroyWebUIToolbarWebContents() {
  if (toolbar_webview_) {
    toolbar_webview_->DestroyWebContents();
  }
}

void ToolbarView::Init() {
#if defined(USE_AURA)
  // Avoid generating too many occlusion tracking calculation events before this
  // function returns. The occlusion status will be computed only once once this
  // function returns.
  // See crbug.com/40171404#comment3
  aura::WindowOcclusionTracker::ScopedPause pause_occlusion;
#endif

  std::unique_ptr<LocationBarView> location_bar_view;
  std::unique_ptr<WebUILocationBar> webui_location_bar;
  if (features::IsWebUILocationBarEnabled() &&
      /* TODO(http://crbug.com/470042732): Figure out where we fit in other
       * modes. When doing this, we have to be careful of floating DevTools ---
       * that secretly has a hidden toolbar in location mode.*/
      display_mode_ == DisplayMode::kNormal) {
    webui_location_bar = std::make_unique<WebUILocationBar>(browser_, this);
  } else {
    location_bar_view = std::make_unique<LocationBarView>(
        browser_, browser_->GetProfile(),
        chrome::BrowserCommandController::From(browser_), this,
        display_mode_ != DisplayMode::kNormal);
  }

  // Make sure the toolbar shows by default.
  size_animation_.Reset(1);

  if (display_mode_ != DisplayMode::kNormal) {
    CHECK(location_bar_view)
        << "Alternate location bar impls need to handle this.";
    location_bar_view_ = AddChildView(std::move(location_bar_view));
    location_bar_ = location_bar_view_;
    location_bar_view_->Init();
  }

  if (display_mode_ == DisplayMode::kNormal) {
    SetBackground(std::make_unique<CustomCornersBackground>(
        *this, *browser_view_,
        /*primary_color=*/CustomCornersBackground::ToolbarTheme(),
        /*corner_color=*/CustomCornersBackground::FrameTheme()));
  } else if (display_mode_ == DisplayMode::kCustomTab) {
    custom_tab_bar_ =
        AddChildView(std::make_unique<CustomTabBarView>(browser_view_, this));
    SetLayoutManager(std::make_unique<views::FillLayout>());
    initialized_ = true;
    return;
  } else if (display_mode_ == DisplayMode::kLocation) {
    // Add the pinned toolbar actions container so that downloads can be shown
    // in popups.
    pinned_toolbar_actions_container_ = AddChildView(
        std::make_unique<PinnedToolbarActionsContainer>(browser_view_, this));
    pinned_toolbar_actions_ = pinned_toolbar_actions_container_;
    SetBackground(views::CreateSolidBackground(kColorLocationBarBackground));
    SetLayoutManager(std::make_unique<views::FlexLayout>())
        ->SetOrientation(views::LayoutOrientation::kHorizontal)
        .SetCrossAxisAlignment(views::LayoutAlignment::kCenter)
        .SetDefault(views::kFlexBehaviorKey,
                    views::FlexSpecification(
                        views::LayoutOrientation::kHorizontal,
                        views::MinimumFlexSizeRule::kPreferredSnapToZero))
        .SetFlexAllocationOrder(views::FlexAllocationOrder::kReverse);
    if (location_bar_view_) {
      location_bar_view_->SetProperty(
          views::kFlexBehaviorKey,
          views::FlexSpecification(views::LayoutOrientation::kHorizontal,
                                   views::MinimumFlexSizeRule::kScaleToZero,
                                   views::MaximumFlexSizeRule::kUnbounded));
    }
    initialized_ = true;
    return;
  }

  const auto callback = [](BrowserWindowInterface* browser, int command,
                           const ui::Event& event) {
    chrome::ExecuteCommandWithDisposition(
        browser, command, ui::DispositionFromEventFlags(event.flags()));
  };

  PrefService* const prefs = browser_->GetProfile()->GetPrefs();

  std::unique_ptr<ExtensionsToolbarDesktop> extensions_container;
  std::unique_ptr<ToolbarDivider> toolbar_divider;

  // Do not create the extensions or browser actions container if it is a guest
  // profile (only regular and incognito profiles host extensions).
  if (!browser_->GetProfile()->IsGuestSession() &&
      !features::IsWebUIExtensionsContainerEnabled()) {
    extensions_container = std::make_unique<ExtensionsToolbarDesktop>(browser_);

    toolbar_divider = std::make_unique<ToolbarDivider>();
  }

  std::unique_ptr<MediaToolbarButtonView> media_button;
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  if (!features::IsWebUIMediaButtonEnabled()) {
    media_button = std::make_unique<MediaToolbarButtonView>(
        browser_view_, std::make_unique<MediaToolbarButtonContextualMenu>(
                           browser_->GetProfile()));
  }
#endif

  // Always add children in order from left to right, for accessibility.
  if (!features::IsWebUIBackForwardButtonEnabled()) {
    back_ = AddChildView(std::make_unique<BackForwardButton>(
        BackForwardButton::Direction::kBack,
        base::BindRepeating(callback, browser_, IDC_BACK), browser_));
    forward_ = AddChildView(std::make_unique<BackForwardButton>(
        BackForwardButton::Direction::kForward,
        base::BindRepeating(callback, browser_, IDC_FORWARD), browser_));
  }

  if (features::IsWebUIToolbarEnabled()) {
    toolbar_webview_ = AddChildView(std::make_unique<WebUIToolbarWebView>(
        browser_, chrome::BrowserCommandController::From(browser_),
        std::move(webui_location_bar), /*pane=*/this));
  }

  if (!features::IsWebUIReloadButtonEnabled()) {
    reload_ = AddChildView(std::make_unique<ReloadButton>(browser_));
  }

  if (!features::IsWebUIHomeButtonEnabled()) {
    home_ = AddChildView(std::make_unique<HomeButton>(
        browser_, base::BindRepeating(callback, browser_, IDC_HOME)));
  }

  if (!features::IsWebUISplitTabsButtonEnabled()) {
    split_tabs_ =
        AddChildView(std::make_unique<SplitTabsToolbarButton>(browser_));
  }

  if (location_bar_view) {
    location_bar_view_ = AddChildView(std::move(location_bar_view));
    location_bar_ = location_bar_view_;
  } else {
    location_bar_ = toolbar_webview_->GetLocationBar();
  }

  auto maybe_add_agent_buttons = [&]() {
    // Agent entry points sit immediately left of the Glic button when placed
    // to the right of the omnibox (or immediately left of the Views location
    // bar when configured via `agents::prefs::kAgentsEntryPointPosition`). The
    // service is null for profiles that don't support agents.
    // TODO(erikchen): Support the WebUI location bar.
    if (location_bar_view_) {
      if (agents::AgentService* agent_service =
              agents::AgentServiceFactory::GetForProfile(
                  browser_->GetProfile())) {
        agent_buttons_container_ =
            AddChildView(std::make_unique<agents::AgentToolbarButtonsContainer>(
                browser_, *agent_service));
      }
    }
  };

  if (features::IsWebUIGlicButtonEnabled() && toolbar_webview_ &&
      glic::GlicEnabling::IsProfileEligible(browser_view_->GetProfile()) &&
      base::FeatureList::IsEnabled(features::kGlicActorUi) &&
      features::kGlicActorUiTaskIcon.Get()) {
    glic_secondary_button_ = toolbar_webview_->GetGlicActorTaskIconControl();
  }

  const bool is_glic_left_of_profile = IsGlicLeftOfProfile();
  if (!is_glic_left_of_profile) {
    maybe_add_agent_buttons();
  }
  if (glic::GlicEnabling::IsProfileEligible(browser_view_->GetProfile()) &&
      !is_glic_left_of_profile) {
    if (features::IsWebUIGlicButtonEnabled() && toolbar_webview_) {
      glic_button_ = toolbar_webview_->GetGlicControl();
    } else {
      InitGlicContainer();

      glic_button_view_ = AddChildView(CreateGlicButton());
      glic_button_ = glic_button_view_;
      std::unique_ptr<ToolbarDivider> glic_button_divider =
          std::make_unique<ToolbarDivider>();
      glic_button_divider_ = AddChildView(std::move(glic_button_divider));
      glic_button_divider_->SetProperty(
          views::kMarginsKey,
          gfx::Insets::VH(
              0, GetLayoutConstant(LayoutConstant::kToolbarDividerSpacing)));
    }
  }

  if (extensions_container) {
    extensions_container_ = AddChildView(std::move(extensions_container));
    extensions_toolbar_coordinator_ =
        std::make_unique<ExtensionsToolbarCoordinator>(extensions_container_);
  }

  if (toolbar_divider) {
    toolbar_divider_ = AddChildView(std::move(toolbar_divider));
  }

  if (!features::IsWebUIPinnedToolbarActionsEnabled()) {
    pinned_toolbar_actions_container_ = AddChildView(
        std::make_unique<PinnedToolbarActionsContainer>(browser_view_, this));
    pinned_toolbar_actions_ = pinned_toolbar_actions_container_;
  } else {
    pinned_toolbar_actions_ = toolbar_webview_->GetPinnedToolbarActions();
  }

  if (IsChromeLabsEnabled()) {
    UpdateChromeLabsNewBadgePrefs(browser_->GetProfile());

    const bool should_show_chrome_labs_ui =
        ShouldShowChromeLabsUI(browser_->GetProfile());
    if (should_show_chrome_labs_ui) {
      show_chrome_labs_button_.Init(
          chrome_labs_prefs::kBrowserLabsEnabledEnterprisePolicy, prefs,
          base::BindRepeating(&ToolbarView::OnChromeLabsPrefChanged,
                              base::Unretained(this)));
      CHECK(!features::IsWebUIPinnedToolbarActionsEnabled())
          << "WebUIPinnedToolbarActions does not support ChromeLabs.";
      // Set the visibility for the button based on initial enterprise policy
      // value. Only call OnChromeLabsPrefChanged if there is a change from
      // the initial value.
      pinned_toolbar_actions_container_->GetActionItemFor(kActionShowChromeLabs)
          ->SetVisible(show_chrome_labs_button_.GetValue() &&
                       should_show_chrome_labs_ui);
    }
  }

  // Only show the Battery Saver button when it is not controlled by the OS. On
  // ChromeOS the battery icon in the shelf shows the same information.
  if (!performance_manager::user_tuning::IsBatterySaverModeManagedByOS() &&
      !features::IsWebUIBatterySaverButtonEnabled()) {
    battery_saver_button_ =
        AddChildView(std::make_unique<BatterySaverButton>(browser_));
  }

  if (!features::IsWebUIPerformanceInterventionButtonEnabled()) {
    performance_intervention_button_ =
        AddChildView(std::make_unique<PerformanceInterventionButton>(browser_));
  }

  if (features::IsWebUIMediaButtonEnabled()) {
    media_button_ = toolbar_webview_->GetMediaToolbarButton();
  } else if (media_button) {
    media_button_ = AddChildView(std::move(media_button));
  }

  if (glic::GlicEnabling::IsProfileEligible(browser_view_->GetProfile())) {
    if (ttc::AiOverlayDialogController::IsEnabledForProfile(
            browser_view_->GetProfile()) &&
        ttc::AiOverlayDialogController::From(browser_)) {
      actions::ActionItem* action_item =
          actions::ActionManager::Get().FindAction(
              kActionShowAiOverlayDialog,
              BrowserActions::From(browser_)->root_action_item());
      if (action_item) {
        action_item->SetVisible(true);
        action_item->SetEnabled(true);
        PinnedToolbarActionsModel::Get(browser_->GetProfile())
            ->UpdatePinnedState(kActionShowAiOverlayDialog, true);
      }
    }
  }

  if (is_glic_left_of_profile) {
    maybe_add_agent_buttons();
  }
  if (is_glic_left_of_profile &&
      glic::GlicEnabling::IsProfileEligible(browser_view_->GetProfile())) {
    if (features::IsWebUIGlicButtonEnabled() && toolbar_webview_) {
      glic_button_ = toolbar_webview_->GetGlicControl();
    } else {
      InitGlicContainer();

      glic_button_view_ = AddChildView(CreateGlicButton());
      glic_button_ = glic_button_view_;
      // The left margin is needed to ensure proper spacing before the
      // separator. The right margin is needed for spacing between the glic and
      // actor icons. The space between glic and profile should also be 5 but
      // that is handled by the profile margins.
      glic_button_view_->SetProperty(
          views::kMarginsKey, gfx::Insets()
                                  .set_left(kGlicButtonMargin)
                                  .set_right(kInsideBorderAroundGlicButtons));
    }
    UpdateGlicButtonVisibility();
  }

  if (!features::IsWebUIAvatarButtonEnabled()) {
    avatar_ = AddChildView(std::make_unique<AvatarToolbarButton>(browser_));
    bool show_avatar_toolbar_button =
        AvatarToolbarButtonInterface::CanShowForProfile(browser_->GetProfile());
    avatar_->SetVisible(show_avatar_toolbar_button);
  }

  // Only manage the overflow button when there are at least some views
  // controls. If there aren't any, the WebUIToolbarWebView will handle all
  // layout and overflow itself, in Javascript.
  if (!features::IsWebUIToolbarFullyEnabled()) {
    overflow_button_ = AddChildView(std::make_unique<OverflowButton>());
    overflow_button_->SetVisible(false);
  }

  // WebUI app menu button handles these internally, so no need to set these
  // properties here, and the control is added as part of the WebUI toolbar.
  if (!features::IsWebUIAppMenuButtonEnabled()) {
    auto app_menu_button = std::make_unique<BrowserAppMenuButton>(this);
    app_menu_button->SetFlipCanvasOnPaintForRTLUI(true);
    app_menu_button->GetViewAccessibility().SetName(
        l10n_util::GetStringUTF16(IDS_ACCNAME_APP));
    app_menu_button->SetTooltipText(
        l10n_util::GetStringUTF16(IDS_APPMENU_TOOLTIP));
    app_menu_button->SetID(VIEW_ID_APP_MENU);
    app_menu_button_ = AddChildView(std::move(app_menu_button));
  }

  if (base::FeatureList::IsEnabled(contextual_tasks::kContextualTasks) &&
      contextual_tasks::GetExpandButtonOption() ==
          contextual_tasks::ExpandButtonOption::kToolbarCloseButton) {
    AddChildView(std::make_unique<ContextualTasksCloseTabButton>(browser_));
  }

  LoadImages();

  // Set the button icon based on the system state. Do this after
  // |app_menu_button_| has been added as a bubble may be shown that needs
  // the widget (widget found by way of app_menu_button_->GetWidget()).
  app_menu_icon_controller_.UpdateDelegate();

  if (location_bar_view_) {
    location_bar_view_->Init();
  } else {
    toolbar_webview_->GetLocationBar()->Init(toolbar_webview_.get());
  }

  show_forward_button_.Init(
      prefs::kShowForwardButton, prefs,
      base::BindRepeating(&ToolbarView::OnShowForwardButtonChanged,
                          base::Unretained(this)));

  SetForwardButtonVisibility(show_forward_button_.GetValue());

  show_home_button_.Init(
      prefs::kShowHomeButton, prefs,
      base::BindRepeating(&ToolbarView::OnShowHomeButtonChanged,
                          base::Unretained(this)));

  if (home_) {
    home_->SetVisible(show_home_button_.GetValue());
  }

  auto* vertical_tab_strip_state_controller =
      tabs::VerticalTabStripStateController::From(browser_view_->browser());
  if (vertical_tab_strip_state_controller) {
    vertical_tab_subscription_ =
        vertical_tab_strip_state_controller->RegisterOnModeChanged(
            base::BindRepeating(&ToolbarView::OnVerticalTabStripModeChanged,
                                base::Unretained(this)));
    should_display_vertical_tabs_ =
        vertical_tab_strip_state_controller->ShouldDisplayVerticalTabs();
  }
  // The toolbar is only part of the window caption while the vertical tab strip
  // is shown, so the WebUI toolbar only needs its draggable regions then.
  if (toolbar_webview_) {
    toolbar_webview_->SetDraggableRegionsEnabled(should_display_vertical_tabs_);
  }
  if (glic::GlicEnabling::IsProfileEligible(browser_view_->GetProfile())) {
    UpdateGlicButtonVisibility();
  }
  if (agents::AgentServiceFactory::GetForProfile(browser_->GetProfile())) {
    agent_entry_point_position_.Init(
        agents::prefs::kAgentsEntryPointPosition, prefs,
        base::BindRepeating(&ToolbarView::UpdateAgentButtonsVisibility,
                            base::Unretained(this)));
  }
  UpdateAgentButtonsVisibility();

  InitLayout();

  for (auto* button : std::array<views::Button*, 5>{back_, forward_, reload_,
                                                    home_, avatar_}) {
    if (button) {
      button->set_tag(GetViewCommandMap().at(button->GetID()));
    }
  }

  if (auto* glic_split_button_controller =
          glic::GlicSplitButtonController::From(browser_)) {
    glic_split_button_controller_ = glic_split_button_controller->GetWeakPtr();
    glic_split_button_controller_->SetVerticalTabsDelegate(this);
  }

  // Notify the WebUI toolbar view last, once every toolbar component it
  // depends on (e.g. the location bar) has finished initializing.
  if (toolbar_webview_) {
    toolbar_webview_->ToolbarInitialized();
  }

  initialized_ = true;
}

void ToolbarView::InitGlicContainer() {
  if ((base::FeatureList::IsEnabled(features::kGlicActorUi) &&
       features::kGlicActorUiTaskIcon.Get()) ||
      glic::GetGlicProviderSpec(browser_->GetProfile())
          .SupportsFeature(glic::GlicFeature::kActivityHub)) {
    glic_actor_button_container_ =
        AddChildView(CreateGlicActorButtonContainer());
    glic_secondary_button_view_ =
        glic_actor_button_container_->AddChildView(CreateGlicSecondaryButton());
    glic_secondary_button_ = glic_secondary_button_view_;
    glic_actor_button_container_->SetVisible(false);
    glic_secondary_button_->SetVisible(false);
  }
}

void ToolbarView::OnVerticalTabStripModeChanged(
    tabs::VerticalTabStripStateController* controller) {
  should_display_vertical_tabs_ = controller->ShouldDisplayVerticalTabs();
  if (toolbar_webview_) {
    toolbar_webview_->SetDraggableRegionsEnabled(should_display_vertical_tabs_);
  }
  UpdateGlicButtonVisibility();
  UpdateGlicSecondaryButtonVisibility();
  UpdateAgentButtonsVisibility();
  // Invalidate the layout cache so responsive buttons (forward, home, split,
  // etc) re-evaluate their visibility against the final toolbar width, clearing
  // out any zeroed out state from intermediate layout passes.
  InvalidateLayout();
}

std::unique_ptr<GlicAndActorButtonsContainer>
ToolbarView::CreateGlicActorButtonContainer() {
  auto glic_actor_button_container =
      std::make_unique<GlicAndActorButtonsContainer>();

  // Should be hidden until a task starts.
  glic_actor_button_container->SetVisible(false);

  return glic_actor_button_container;
}

std::unique_ptr<glic::ToolbarGlicActorTaskIcon>
ToolbarView::CreateGlicSecondaryButton() {
  std::unique_ptr<glic::ToolbarGlicActorTaskIcon> glic_secondary_button =
      std::make_unique<glic::ToolbarGlicActorTaskIcon>(
          browser_view_->browser(),
          base::BindRepeating(&ToolbarView::OnGlicSecondaryButtonClicked,
                              base::Unretained(this)));

  // Add a MenuButtonController in order to keep the secondary button pressed
  // while the bubble is visible.
  glic_secondary_button->SetButtonController(
      std::make_unique<views::MenuButtonController>(
          glic_secondary_button.get(),
          base::BindRepeating(&ToolbarView::OnGlicSecondaryButtonClicked,
                              base::Unretained(this)),
          std::make_unique<views::Button::DefaultButtonControllerDelegate>(
              glic_secondary_button.get())));

  glic_secondary_button->SetProperty(views::kCrossAxisAlignmentKey,
                                     views::LayoutAlignment::kCenter);

  glic_secondary_button->SetProperty(
      views::kFlexBehaviorKey,
      views::FlexSpecification(
          views::LayoutOrientation::kHorizontal,
          views::MinimumFlexSizeRule::kPreferredSnapToMinimum,
          views::MaximumFlexSizeRule::kPreferred));

  return glic_secondary_button;
}

void ToolbarView::OnGlicSecondaryButtonClicked() {
  if (glic::GetGlicProviderSpec(browser_->GetProfile())
          .SupportsFeature(glic::GlicFeature::kActivityHub)) {
    if (glic_split_button_controller_) {
      glic_split_button_controller_->OnSecondaryButtonClicked();
    }
    return;
  }

  Profile* const profile = browser_view_->GetProfile();
  auto* activity_manager = glic::LegacyGlicActivityManager::Get(profile);
  if (!activity_manager) {
    return;
  }

  auto* controller =
      glic::GlicActivityListBubbleController::From(browser_view_->browser());
  // Only show the bubble if the button is not currently pressed. Clicking on
  // the pressed button should dismiss the nudge.
  if (!glic_secondary_button_view_->GetIsPressed() && controller) {
    controller->ShowBubble();
  }

  auto current_task_nudge_state =
      activity_manager->GetCurrentActorTaskNudgeState();
  actor::ui::LogGlobalTaskIndicatorClick(current_task_nudge_state);
}

std::unique_ptr<glic::ToolbarGlicButton> ToolbarView::CreateGlicButton() {
  glic::GlicKeyedService* service =
      glic::GlicKeyedService::Get(browser_view_->GetProfile());
  std::u16string tooltip_text = l10n_util::GetStringUTF16(
      service->instance_coordinator().IsAnyPanelShowing()
          ? IDS_GLIC_TAB_STRIP_BUTTON_TOOLTIP_CLOSE
          : IDS_GLIC_TAB_STRIP_BUTTON_TOOLTIP);
  std::unique_ptr<glic::ToolbarGlicButton> glic_button =
      std::make_unique<glic::ToolbarGlicButton>(
          browser_view_->browser(),
          base::BindRepeating(&ToolbarView::OnGlicButtonAnimationEnded,
                              base::Unretained(this)),
          tooltip_text,
          base::BindRepeating(&ToolbarView::OnGlicButtonClicked,
                              base::Unretained(this)));

  glic_button->SetProperty(views::kCrossAxisAlignmentKey,
                           views::LayoutAlignment::kCenter);

  return glic_button;
}

void ToolbarView::OnGlicButtonClicked() {
  CHECK(glic_button_view_);
  glic::GlicSplitButtonController::From(browser_view_->browser())
      ->OnGlicButtonClicked();

  ExecuteHideToolbarNudge(GlicNudgeTarget::kGlicButton);
  // Reset state manually since there wont be a mouse up event as the
  // animation moves the button out of the way.
  glic_button_view_->SetState(views::Button::ButtonState::STATE_NORMAL);
}

void ToolbarView::OnGlicButtonDismissed() {
  CHECK(glic_button_view_);
  CHECK(glic_split_button_controller_);
  glic::GlicNudgeController* nudge_controller =
      glic_split_button_controller_->nudge_controller();
  CHECK(nudge_controller);
  nudge_controller->OnNudgeActivity(glic::GlicNudgeActivity::kNudgeDismissed);

  // Force hide the button when pressed, bypassing locked expansion mode.
  ExecuteHideToolbarNudge(GlicNudgeTarget::kGlicButton);
}

void ToolbarView::OnGlicButtonAnimationEnded() {
  // TODO(crbug.com/484389669): ToolbarGlicButton animations
  return;
}

void ToolbarView::ShowToolbarNudge(GlicNudgeTarget target) {
  if (IsMouseHovered()) {
    SetLockedExpansionMode(ExpansionMode::kWillShow, target);
    return;
  }
  if (locked_expansion_mode_ == ExpansionMode::kNone) {
    ExecuteShowToolbarNudge(target);
  }
}

void ToolbarView::HideToolbarNudge(GlicNudgeTarget target) {
  if (this->IsMouseHovered()) {
    SetLockedExpansionMode(ExpansionMode::kWillHide, target);
    return;
  }
  if (locked_expansion_mode_ == ExpansionMode::kNone) {
    ExecuteHideToolbarNudge(target);
  }
}

bool ToolbarView::GetIsShowingGlicNudge() {
  return glic_button_ && glic_button_->GetIsShowingNudge();
}

bool ToolbarView::GetIsShowingGlicSecondaryNudge() {
  return glic_secondary_button_ && glic_secondary_button_->GetIsShowingNudge();
}

void ToolbarView::OnTriggerGlicNudgeUI(glic::NudgeParams params) {
  if (GetIsShowingGlicSecondaryNudge()) {
    return;
  }

  if (!glic_button_) {
    return;
  }
  if (!params.label.empty()) {
    glic_button_->SetNudgeLabel(std::move(params.label));
    ShowToolbarNudge(GlicNudgeTarget::kGlicButton);
  }
}

void ToolbarView::OnHideGlicNudgeUI() {
  if (glic_button_) {
    HideToolbarNudge(GlicNudgeTarget::kGlicButton);
  }
}

void ToolbarView::SetGlicSecondaryNudgeLabel(
    const std::u16string& nudge_label) {
  if (glic_secondary_button_) {
    glic_secondary_button_->ShowNudgeLabel(nudge_label);
  }
}

void ToolbarView::TriggerGlicSecondaryNudge(const std::u16string& nudge_label) {
  if (!glic_button_ || !glic_secondary_button_) {
    return;
  }
  if (GetIsShowingGlicNudge()) {
    // If the glic button is showing, start the hide animation in parallel to
    // the show secondary nudge animation.
    HideToolbarNudge(GlicNudgeTarget::kGlicButton);
    OnGlicButtonAnimationEnded();
  }
  ShowGlicSecondaryNudge(nudge_label);
}

void ToolbarView::ShowGlicSecondaryNudge(const std::u16string nudge_label) {
  if (!glic_button_ || !glic_secondary_button_) {
    return;
  }
  if (glic_button_view_) {
    // Start animation for minimizing the glic button.
    glic_button_view_->Collapse();
  }
  ShowGlicSecondaryButton();
  glic_secondary_button_->ShowNudgeLabel(nudge_label);
  ShowToolbarNudge(GlicNudgeTarget::kActorTaskIcon);
}

void ToolbarView::ShowGlicSecondaryButton() {
  if (!glic_button_ || !glic_secondary_button_) {
    return;
  }
  // If the nudge is showing (ex: previous state was CheckTasks), hide the
  // nudge.
  if (glic_secondary_button_->GetIsShowingNudge()) {
    HideToolbarNudge(GlicNudgeTarget::kActorTaskIcon);
    return;
  }
  if (glic_button_view_) {
    CHECK(glic_actor_button_container_);
    glic_button_view_ =
        glic_actor_button_container_->InsertGlicButton(glic_button_view_.get());
    glic_button_ = glic_button_view_;
  }
  SetGlicSecondaryButtonShowState(true);
  if (glic::GlicEnabling::ShouldShowGlicButton(browser_->GetProfile())) {
    SetGlicShowState(true);
  } else {
    UpdateGlicButtonVisibility();
  }
  if (glic_button_view_ &&
      !glic::GetGlicProviderSpec(browser_->GetProfile())
           .SupportsFeature(glic::GlicFeature::kActivityHub)) {
    glic_button_view_->Collapse();
  }
  glic_button_->SetIsSplit(true);
  UpdateGlicActorButtonContainerBorders();

  if (glic_secondary_button_view_ &&
      glic_secondary_button_view_->GetAnimationMode() ==
          glic::AnimationMode::kEntry) {
    // TODO(crbug.com/484389669): Create animation session to being animation of
    // nudge.
    glic_secondary_button_view_->SetAnimationMode(glic::AnimationMode::kNudge);
    glic_secondary_button_view_->SetWidthFactor(1.0);
  }
}

void ToolbarView::HideGlicSecondaryButton() {
  if (!glic_secondary_button_) {
    return;
  }

  // If no task is showing the icon, do nothing. The icon can be hidden while
  // `should_show_glic_secondary_button_` is true, e.g. with horizontal tabs
  // while the tab strip shows the Glic button.
  if (!should_show_glic_secondary_button_ &&
      !glic_secondary_button_->GetIsShowingNudge()) {
    return;
  }
  glic_secondary_button_->SetIsShowingNudge(false);

  // TODO(crbug.com/484389669): Toolbar glic actor animations
  if (glic_secondary_button_view_ &&
      glic_secondary_button_view_->GetAnimationMode() ==
          glic::AnimationMode::kNudge) {
    // TODO(crbug.com/484389669): Create animation session to being animation of
    // nudge.
    glic_secondary_button_view_->SetAnimationMode(glic::AnimationMode::kEntry);
    glic_secondary_button_view_->SetWidthFactor(0.0);
  }

  FinalizeHideGlicSecondaryButton();
}

void ToolbarView::SetGlicSecondaryButtonPressedState(bool pressed) {
  if (glic_secondary_button_) {
    glic_secondary_button_->SetPressedState(pressed);
  }
}

void ToolbarView::UpdateGlicSplitButtonUi(
    const glic::GlicSplitButtonUiState& state) {
  // TODO(crbug.com/585185281): Route this through
  // `ToolbarGlicActorTaskIconInterface` so the WebUI toolbar supports Activity
  // Hub.
  if (glic_secondary_button_view_) {
    glic_secondary_button_view_->UpdateSplitButtonUi(state, *this);
  }
}

void ToolbarView::ShowActivityListBubble() {
  if (!glic_secondary_button_) {
    return;
  }
  if (activity_list_bubble_) {
    // The closed bubble is kept until another one replaces it. It reports its
    // widget's destruction if the actor task icon drops the anchor request.
    activity_list_bubble_->Close();
  }
  glic_secondary_button_->GetBubbleAnchorAsync(base::BindOnce(
      &ToolbarView::ShowActivityListBubbleAt,
      activity_list_bubble_anchor_weak_ptr_factory_.GetWeakPtr()));
}

void ToolbarView::ShowActivityListBubbleAt(views::BubbleAnchor anchor) {
  if (auto* controller =
          glic::GlicActivityListBubbleController::From(browser_)) {
    activity_list_bubble_ = std::make_unique<glic::GlicActivityListBubble>(
        controller->CreateRowViewModels(),
        base::BindRepeating(
            &glic::GlicActivityListBubbleController::OnBubbleDestroyed,
            controller->GetWeakPtr()));
    activity_list_bubble_->Show(anchor);
    // All rows may be skipped, in which case the bubble is not shown.
    if (activity_list_bubble_->IsShowing()) {
      controller->OnBubbleShown();
    }
  }
}

void ToolbarView::UpdateActivityListBubble() {
  if (!glic_secondary_button_ || !IsActivityListBubbleShowing()) {
    return;
  }
  if (!glic_secondary_button_->CanShowActivityListBubble()) {
    CloseActivityListBubble();
    return;
  }
  if (auto* controller =
          glic::GlicActivityListBubbleController::From(browser_)) {
    activity_list_bubble_->UpdateRows(controller->CreateRowViewModels());
  }
}

void ToolbarView::CloseActivityListBubble() {
  // Drops a request that is still waiting for its anchor, so the bubble does
  // not open after it was closed.
  activity_list_bubble_anchor_weak_ptr_factory_.InvalidateWeakPtrs();
  if (activity_list_bubble_) {
    activity_list_bubble_->Close();
  }
}

bool ToolbarView::IsActivityListBubbleShowing() {
  return activity_list_bubble_ && activity_list_bubble_->IsShowing();
}

void ToolbarView::FinalizeHideGlicSecondaryButton() {
  if (!glic_button_ || !glic_secondary_button_) {
    return;
  }
  // Reset Nudge State
  if (glic_secondary_button_->GetIsShowingNudge()) {
    // TODO(crbug.com/484389669): Glic actor nudge animation
    glic_secondary_button_->SetIsShowingNudge(false);
  }
  // Hides the icon and keeps UpdateGlicSecondaryButtonVisibility() from showing
  // it again when the tab strip orientation changes.
  SetGlicSecondaryButtonShowState(false);
  glic_secondary_button_->SetTaskIconToDefault();

  if (glic_button_view_) {
    CHECK(glic_actor_button_container_);
    if (glic_button_view_->parent() != this) {
      size_t insertion_index = 0;
      if (glic_button_divider_) {
        insertion_index = GetIndexOf(glic_button_divider_.get()).value();
      } else if (avatar_) {
        insertion_index = GetIndexOf(avatar_.get()).value();
      } else {
        CHECK(overflow_button_);
        insertion_index = GetIndexOf(overflow_button_.get()).value();
      }
      glic_button_view_ =
          AddChildViewAt(glic_button_view_.get(), insertion_index);
      glic_button_ = glic_button_view_;
    }
    glic_actor_button_container_->SetVisible(false);
    glic_button_view_->Expand();
  }
  glic_button_->SetIsSplit(false);
  if (glic_secondary_button_view_) {
    // Reset the animation mode for the next time the icon is shown.
    glic_secondary_button_view_->SetAnimationMode(glic::AnimationMode::kEntry);
  }
  UpdateGlicActorButtonContainerBorders();
}

void ToolbarView::UpdateGlicActorButtonContainerBorders() {
  if (!glic_button_view_) {
    return;
  }

  // Force a background repaint.
  if (glic_secondary_button_view_) {
    glic_secondary_button_view_->RefreshBackground();
  }
  glic_button_view_->RefreshBackground();
}

void ToolbarView::ExecuteShowToolbarNudge(GlicNudgeTarget target) {
  // TODO(crbug.com/): Fix cases where we can't show modal ui during animation
  // session.
  switch (target) {
    case GlicNudgeTarget::kGlicButton:
      glic_button_->SetIsShowingNudge(true);
      if (glic_button_view_) {
        // Reset the margins.
        glic_button_view_->SetProperty(views::kMarginsKey, gfx::Insets());
      }
      return;
    case GlicNudgeTarget::kActorTaskIcon:
      glic_secondary_button_->SetIsShowingNudge(true);
      if (glic_secondary_button_view_) {
        // Reset the margins.
        glic_secondary_button_view_->SetProperty(views::kMarginsKey,
                                                 gfx::Insets());
      }
      return;
  }
}

void ToolbarView::ExecuteHideToolbarNudge(GlicNudgeTarget target) {
  switch (target) {
    case GlicNudgeTarget::kGlicButton:
      if (!glic_button_->IsVisible()) {
        return;
      }
      // Since the glic button is still visible in its hidden state we need to
      // have a special case to query if it's in its Hide state.
      if (glic_button_view_ && glic_button_view_->GetWidthFactor() == 0.0) {
        return;
      }
      glic_button_->SetIsShowingNudge(false);
      return;
    case GlicNudgeTarget::kActorTaskIcon:
      if (!glic_secondary_button_->IsVisible()) {
        return;
      }
      glic_secondary_button_->SetIsShowingNudge(false);
      // TODO(crbug.com/585185281): Support Activity Hub in the WebUI toolbar.
      if (glic_button_view_ &&
          glic::GetGlicProviderSpec(browser_->GetProfile())
              .SupportsFeature(glic::GlicFeature::kActivityHub)) {
        glic_button_view_->Expand();
      }
      return;
  }
}

void ToolbarView::UpdateGlicSecondaryButtonVisibility() {
  if (!glic_secondary_button_) {
    return;
  }

  bool is_glic_secondary_visible =
      should_show_glic_secondary_button_ &&
      (should_display_vertical_tabs_ ||
       base::FeatureList::IsEnabled(
           features::kGlicHorizontalTabToolbarButton) ||
       base::FeatureList::IsEnabled(
           features::kGlicHorizontalTabToolbarButtonWhitespace));

  glic_secondary_button_->SetVisible(is_glic_secondary_visible);
  if (glic_button_) {
    bool is_glic_left_of_profile =
        base::FeatureList::IsEnabled(features::kGlicToolbarButtonLocation) &&
        features::kGlicToolbarButtonLocationParam.Get() ==
            features::GlicToolbarButtonLocation::kLeftOfProfileChip;
    glic_button_->UpdateStyle(is_glic_left_of_profile &&
                              !is_glic_secondary_visible);
  }
}

void ToolbarView::UpdateGlicButtonVisibility() {
  if (!glic_button_) {
    return;
  }

  bool is_glic_visible =
      should_show_glic_button_ &&
      (should_display_vertical_tabs_ ||
       base::FeatureList::IsEnabled(
           features::kGlicHorizontalTabToolbarButton) ||
       base::FeatureList::IsEnabled(
           features::kGlicHorizontalTabToolbarButtonWhitespace));

  glic_button_->SetVisible(is_glic_visible);
  if (glic_button_divider_) {
    glic_button_divider_->SetVisible(is_glic_visible);
  }

  if (glic_actor_button_container_) {
    // glic_actor_button_container_ should only be visible when glic_button_ is
    // visible and the secondary button is shown.
    glic_actor_button_container_->SetVisible(
        is_glic_visible && should_show_glic_secondary_button_);
  } else if (glic_secondary_button_) {
    // The WebUI toolbar has no container, so the actor task icon is told
    // directly whether it can show.
    CHECK(toolbar_webview_);
    toolbar_webview_->GetGlicActorTaskIconControl()->SetCanShow(
        is_glic_visible);
  }
  bool is_glic_left_of_profile =
      base::FeatureList::IsEnabled(features::kGlicToolbarButtonLocation) &&
      features::kGlicToolbarButtonLocationParam.Get() ==
          features::GlicToolbarButtonLocation::kLeftOfProfileChip;
  bool is_secondary_button_visible =
      glic_secondary_button_ && glic_secondary_button_->IsVisible();
  glic_button_->UpdateStyle(is_glic_left_of_profile && !is_secondary_button_visible);
}

void ToolbarView::UpdateAgentButtonsVisibility() {
  const bool show_in_tabstrip = ShouldShowAgentsInTabStrip();
  auto* tabstrip_container =
      browser_view_->GetTabStripAgentToolbarButtonsContainer();
  if (!agent_buttons_container_) {
    if (tabstrip_container) {
      tabstrip_container->SetCanShow(show_in_tabstrip);
      if (!show_in_tabstrip) {
        tabstrip_container->SetActiveSidePanelExtensionId(std::nullopt);
      }
    }
    return;
  }

  if (tabstrip_container) {
    auto* from_container =
        show_in_tabstrip ? agent_buttons_container_.get() : tabstrip_container;
    auto* to_container =
        show_in_tabstrip ? tabstrip_container : agent_buttons_container_.get();
    if (const auto& active_id =
            from_container->GetActiveSidePanelExtensionId()) {
      to_container->SetActiveSidePanelExtensionId(active_id);
      from_container->SetActiveSidePanelExtensionId(std::nullopt);
    }
    tabstrip_container->SetCanShow(show_in_tabstrip);
  }
  agent_buttons_container_->SetCanShow(!show_in_tabstrip);
  const agents::prefs::EntryPointPosition position =
      agents::prefs::GetEntryPointPosition(browser_->GetProfile()->GetPrefs());
  agent_buttons_container_->SetNotificationCenterButtonEdge(
      GetNotificationCenterButtonEdge(position));

  if (!show_in_tabstrip && location_bar_view_) {
    const bool left_of_omnibox =
        position == agents::prefs::EntryPointPosition::kLeftOfOmnibox;
    agent_buttons_container_->SetFlyoutArrow(
        left_of_omnibox ? views::BubbleBorder::TOP_LEFT
                        : views::BubbleBorder::TOP_RIGHT);
    const std::optional<size_t> current_index =
        GetIndexOf(agent_buttons_container_);
    if (current_index.has_value()) {
      std::optional<size_t> target_index;
      views::View* anchor = nullptr;
      if (left_of_omnibox) {
        anchor = location_bar_view_;
      } else if (glic_actor_button_container_) {
        anchor = glic_actor_button_container_;
      } else if (glic_button_view_) {
        anchor = glic_button_view_;
      } else if (IsGlicLeftOfProfile()) {
        if (avatar_) {
          anchor = avatar_;
        } else if (overflow_button_) {
          anchor = overflow_button_;
        } else if (app_menu_button_) {
          anchor = app_menu_button_;
        }
      }
      if (anchor) {
        if (const std::optional<size_t> anchor_index = GetIndexOf(anchor)) {
          target_index = *current_index < *anchor_index ? *anchor_index - 1
                                                        : *anchor_index;
        }
      } else if (const std::optional<size_t> location_index =
                     GetIndexOf(location_bar_view_)) {
        target_index = *current_index < *location_index ? *location_index
                                                        : *location_index + 1;
      }
      if (target_index.has_value() && *current_index != *target_index) {
        agent_buttons_container_->CloseFlyout();
        ReorderChildView(agent_buttons_container_, *target_index);
      }
    }
  }
}

bool ToolbarView::ShouldShowAgentsInTabStrip() const {
  if (should_display_vertical_tabs_) {
    return false;
  }
  return browser_view_->GetTabStripAgentToolbarButtonsContainer() != nullptr &&
         agents::prefs::GetEntryPointPosition(
             browser_->GetProfile()->GetPrefs()) ==
             agents::prefs::EntryPointPosition::kTabStrip;
}

void ToolbarView::SetGlicSecondaryButtonShowState(bool show) {
  should_show_glic_secondary_button_ = show;
  UpdateGlicSecondaryButtonVisibility();
}

void ToolbarView::SetGlicShowState(bool show) {
  should_show_glic_button_ = show;
  UpdateGlicButtonVisibility();
}

bool ToolbarView::CanPlayGlicWayfindingCue() const {
  // Only the Views button has the cue.
  return glic_button_view_ != nullptr;
}

void ToolbarView::SetHoldingGlicWayfindingOpenLook(bool hold) {
  if (glic_button_view_) {
    glic_button_view_->SetHoldingWayfindingOpenLook(hold);
  }
}

void ToolbarView::PlayGlicWayfindingCue() {
  if (CanPlayGlicWayfindingCue()) {
    glic_button_view_->PlayWayfindingCue();
  }
}

void ToolbarView::SetGlicPanelIsOpen(bool open) {
  if (!glic_button_) {
    return;
  }

  glic_button_->SetGlicPanelIsOpen(open);
}

void ToolbarView::MouseMovedOutOfHost() {
  SetLockedExpansionMode(ExpansionMode::kNone, /*target=*/std::nullopt);
}

void ToolbarView::SetLockedExpansionMode(
    ExpansionMode mode,
    std::optional<GlicNudgeTarget> target) {
  if (mode == ExpansionMode::kNone) {
    if (locked_expansion_mode_ == ExpansionMode::kWillShow) {
      ExecuteShowToolbarNudge(locked_expansion_target_.value());
    } else if (locked_expansion_mode_ == ExpansionMode::kWillHide) {
      ExecuteHideToolbarNudge(locked_expansion_target_.value());
    }
    locked_expansion_target_.reset();
  } else {
    locked_expansion_target_ = target;
    mouse_watcher_->Start(GetWidget()->GetNativeWindow());
  }
  locked_expansion_mode_ = mode;
}

void ToolbarView::AnimationEnded(const gfx::Animation* animation) {
  if (animation->GetCurrentValue() == 0) {
    SetToolbarVisibility(false);
  }
  BrowserWindow::FromBrowser(browser())->ToolbarSizeChanged(
      /*is_animating=*/false);
}

void ToolbarView::AnimationProgressed(const gfx::Animation* animation) {
  BrowserWindow::FromBrowser(browser())->ToolbarSizeChanged(
      /*is_animating=*/true);
}

void ToolbarView::Update(WebContents* tab) {
  if (location_bar_) {
    location_bar_->Update(tab);
  }

  if (custom_tab_bar_) {
    custom_tab_bar_->UpdateContents();
  }

  if (extensions_container_) {
    extensions_container_->UpdateAllIcons();
  }

  if (pinned_toolbar_actions_container_) {
    pinned_toolbar_actions_container_->UpdateAllIcons();
  }

  if (ReloadControl* reload_control = GetReloadButton(); reload_control) {
    reload_control->SetDevToolsStatus(
        chrome::IsDebuggerAttachedToCurrentTab(browser_));
  }
}

bool ToolbarView::UpdateSecurityState() {
  if ((location_bar_ && location_bar_->HasSecurityStateChanged()) ||
      (custom_tab_bar_ && custom_tab_bar_->HasSecurityStateChanged())) {
    Update(nullptr);
    return true;
  }

  return false;
}

void ToolbarView::SetToolbarVisibility(bool visible) {
  SetVisible(visible);
  views::View* bar = display_mode_ == DisplayMode::kCustomTab
                         ? static_cast<views::View*>(custom_tab_bar_)
                         : static_cast<views::View*>(location_bar_view_);
  CHECK(bar) << "Alternate location bar impls need to handle this.";
  bar->SetVisible(visible);
}

void ToolbarView::UpdateCustomTabBarVisibility(bool visible, bool animate) {
  CHECK_EQ(display_mode_, DisplayMode::kCustomTab, base::NotFatalUntil::M162);

  if (!animate) {
    size_animation_.Reset(visible ? 1.0 : 0.0);
    SetToolbarVisibility(visible);
    BrowserWindow::FromBrowser(browser())->ToolbarSizeChanged(
        /*is_animating=*/false);
    return;
  }

  if (visible) {
    SetToolbarVisibility(true);
    size_animation_.Show();
  } else {
    size_animation_.Hide();
  }
}

void ToolbarView::ResetTabState(WebContents* tab) {
  if (location_bar_) {
    location_bar_->ResetTabState(tab);
  }
}

void ToolbarView::SetPaneFocusAndFocusAppMenu() {
  AppMenuControl* app_menu_control = GetAppMenuControl();
  if (app_menu_control) {
    app_menu_control->Focus(GetAsAccessiblePaneView());
  }
}

bool ToolbarView::GetAppMenuFocused() const {
  const AppMenuControl* app_menu_control = GetAppMenuControl();
  return app_menu_control && app_menu_control->HasFocus();
}

void ToolbarView::ShowIntentPickerBubble(
    std::vector<apps::IntentPickerAppInfo> app_info,
    bool show_stay_in_chrome,
    bool show_remember_selection,
    apps::IntentPickerBubbleType bubble_type,
    const std::optional<url::Origin>& initiating_origin,
    IntentPickerResponse callback) {
  std::optional<ui::ElementIdentifier> higlighted_element;
  if (GetPageActionViewInterface(kActionShowIntentPicker)) {
    higlighted_element = kIntentPickerPageActionElementId;
  } else {
    return;
  }

  IntentPickerBubbleView::ShowBubble(
      GetBubbleAnchor(std::nullopt), higlighted_element, bubble_type,
      GetWebContents(), std::move(app_info), show_stay_in_chrome,
      show_remember_selection, initiating_origin, std::move(callback));
}

void ToolbarView::ShowBookmarkBubble(const GURL& url, bool already_bookmarked) {
  BookmarkBubbleView::ShowBubble(GetBubbleAnchor(std::nullopt),
                                 GetWebContents(), browser_, url,
                                 already_bookmarked);
}

bool ToolbarView::IsPositionInWindowCaption(
    const gfx::Point& test_point) const {
  return IsPositionInWindowCaptionForView(this, test_point);
}

void ToolbarView::RecordHitTestMetrics(bool is_caption_area) {
  const bool is_mouse_down = GetWidget() && GetWidget()->IsMouseButtonDown();

  if (!is_mouse_down) {
    was_mouse_down_ = false;
  } else if (!was_mouse_down_) {
    was_mouse_down_ = true;
    if (browser_view_->ShouldDrawVerticalTabStrip()) {
      if (is_caption_area) {
        base::RecordAction(
            base::UserMetricsAction("VerticalTabs.Toolbar.CaptionAreaPressed"));
      } else {
        base::RecordAction(base::UserMetricsAction(
            "VerticalTabs.Toolbar.InteractiveAreaPressed"));
      }
    }
  }
}

views::Button* ToolbarView::GetChromeLabsButton() const {
  ChromeLabsCoordinator* coordinator = ChromeLabsCoordinator::From(browser_);
  return coordinator ? coordinator->GetChromeLabsButton() : nullptr;
}

ExtensionsToolbarButton* ToolbarView::GetExtensionsButton() const {
  return extensions_container_ ? extensions_container_->GetExtensionsButton()
                               : nullptr;
}

views::LabelButton* ToolbarView::GetGlicButton() {
  return glic_button_view_;
}

////////////////////////////////////////////////////////////////////////////////
// ToolbarView, LocationBarView::Delegate implementation:

WebContents* ToolbarView::GetWebContents() {
  return browser_->GetTabStripModel()->GetActiveWebContents();
}

LocationBarModel* ToolbarView::GetLocationBarModel() {
  return LocationBarModel::From(browser_.get());
}

const LocationBarModel* ToolbarView::GetLocationBarModel() const {
  return LocationBarModel::From(browser_.get());
}

ContentSettingBubbleModelDelegate*
ToolbarView::GetContentSettingBubbleModelDelegate() {
  return BrowserContentSettingBubbleModelDelegate::From(browser_);
}

////////////////////////////////////////////////////////////////////////////////
// ToolbarView, CommandObserver implementation:

void ToolbarView::EnabledStateChangedForCommand(int id, bool enabled) {
  CHECK(display_mode_ == DisplayMode::kNormal, base::NotFatalUntil::M162);

  if ((id == IDC_BACK || id == IDC_FORWARD) &&
      features::IsWebUIBackForwardButtonEnabled()) {
    if (toolbar_webview_) {
      toolbar_webview_->SetBackForwardEnabled(id, enabled);
    }
    return;
  }

  const std::array<views::Button*, 5> kButtons{back_, forward_, reload_, home_,
                                               avatar_};
  auto it = std::ranges::find_if(
      kButtons, [id](views::Button* b) { return b && b->tag() == id; });
  if (it != kButtons.end()) {
    (*it)->SetEnabled(enabled);
  }
}

////////////////////////////////////////////////////////////////////////////////
// ToolbarView, ui::AcceleratorProvider implementation:

bool ToolbarView::GetAcceleratorForCommandId(
    int command_id,
    ui::Accelerator* accelerator) const {
  return GetWidget()->GetAccelerator(command_id, accelerator);
}

////////////////////////////////////////////////////////////////////////////////
// ToolbarView, views::View overrides:

gfx::Size ToolbarView::CalculatePreferredSize(
    const views::SizeBounds& available_size) const {
  gfx::Size size;
  switch (display_mode_) {
    case DisplayMode::kCustomTab:
      size = custom_tab_bar_->GetPreferredSize();
      break;
    case DisplayMode::kLocation:
      size = location_bar_->PreferredSize();
      break;
    case DisplayMode::kNormal:
      size = AccessiblePaneView::CalculatePreferredSize(available_size);
      // Because there are odd cases where something causes one of the views in
      // the toolbar to report an unreasonable height (see crbug.com/41471763),
      // we cap the height at the size of known child views (location bar and
      // back button) plus margins.
      // TODO(crbug.com/40663413): Figure out why the height reports incorrectly
      // on some installations.
      if (layout_manager_ && location_bar_->IsVisible()) {
        const int max_height = std::max(location_bar_->PreferredSize().height(),
                                        GetBackForwardButtonSize().height()) +
                               layout_manager_->interior_margin().height();
        size.SetToMin({size.width(), max_height});
      }
  }
  size.set_height(size.height() * size_animation_.GetCurrentValue());
  return size;
}

gfx::Size ToolbarView::GetMinimumSize() const {
  gfx::Size size;
  switch (display_mode_) {
    case DisplayMode::kCustomTab:
      size = custom_tab_bar_->GetMinimumSize();
      break;
    case DisplayMode::kLocation:
      size = location_bar_->MinimumSize();
      break;
    case DisplayMode::kNormal:
      size = AccessiblePaneView::GetMinimumSize();
      // Because there are odd cases where something causes one of the views in
      // the toolbar to report an unreasonable height (see crbug.com/41471763),
      // we cap the height at the size of known child views (location bar and
      // back button) plus margins.
      // TODO(crbug.com/40663413): Figure out why the height reports incorrectly
      // on some installations.
      if (layout_manager_ && location_bar_->IsVisible()) {
        const int max_height =
            std::max(location_bar_->MinimumSize().height(),
                     GetBackForwardButtonSize(/*minimum_size=*/true).height()) +
            layout_manager_->interior_margin().height();
        size.SetToMin({size.width(), max_height});
      }
      // Overflow button must be part of minimum size calculation.
      if (overflow_button_ &&
          browser_->GetType() == BrowserWindowInterface::Type::TYPE_NORMAL &&
          !overflow_button_->GetVisible()) {
        const int default_margin =
            GetLayoutConstant(LayoutConstant::kToolbarIconDefaultMargin);
        size.Enlarge(
            default_margin + overflow_button_->GetMinimumSize().width(), 0);
      }
  }
  size.set_height(size.height() * size_animation_.GetCurrentValue());
  return size;
}

void ToolbarView::Layout(PassKey) {
  // If we have not been initialized yet just do nothing.
  if (!initialized_) {
    return;
  }

  if (display_mode_ == DisplayMode::kCustomTab) {
    custom_tab_bar_->SetBounds(0, 0, width(),
                               custom_tab_bar_->GetPreferredSize().height());
    CHECK(location_bar_view_)
        << "Alternate location bar impls need to handle this.";
    location_bar_view_->SetVisible(false);
    return;
  }

  if (display_mode_ == DisplayMode::kNormal) {
    LayoutCommon();
  }

  if (toolbar_controller_) {
    // Need to determine whether the overflow button should be visible, and only
    // update it if the visibility changes.
    const bool was_overflow_button_visible =
        toolbar_controller_->overflow_button()->GetVisible();
    const bool show_overflow_button =
        toolbar_controller_->ShouldShowOverflowButton(size());
    if (was_overflow_button_visible != show_overflow_button) {
      views::ManualLayoutUtil(layout_manager_)
          .SetViewHidden(toolbar_controller_->overflow_button(),
                         !show_overflow_button);
      base::RecordAction(base::UserMetricsAction(
          show_overflow_button ? "ResponsiveToolbar.OverflowButtonShown"
                               : "ResponsiveToolbar.OverflowButtonHidden"));
    }
  }

  // Call super implementation to ensure layout manager and child layouts
  // happen.
  LayoutSuperclass<AccessiblePaneView>(this);
}

void ToolbarView::OnThemeChanged() {
  views::AccessiblePaneView::OnThemeChanged();
  if (!initialized_) {
    return;
  }

  if (display_mode_ == DisplayMode::kNormal) {
    LoadImages();
  }

  SchedulePaint();
}

bool ToolbarView::AcceleratorPressed(const ui::Accelerator& accelerator) {
  const views::View* focused_view = focus_manager()->GetFocusedView();
  if (focused_view && (focused_view->GetID() == VIEW_ID_OMNIBOX)) {
    return false;  // Let the omnibox handle all accelerator events.
  }
  return AccessiblePaneView::AcceleratorPressed(accelerator);
}

void ToolbarView::ChildPreferredSizeChanged(views::View* child) {
  InvalidateLayout();
  if (size() != GetPreferredSize()) {
    PreferredSizeChanged();
  }
}

void ToolbarView::ChildVisibilityChanged(views::View* child) {
  if (child == home_) {
    if (!home_->GetVisible() && show_home_button_.GetValue()) {
      base::UmaHistogramBoolean("Toolbar.Overflow.HomeButton", true);
    }
  }
}

////////////////////////////////////////////////////////////////////////////////
// ToolbarView, private:

// Override this so that when the user presses F6 to rotate toolbar panes,
// the location bar gets focus, not the first control in the toolbar - and
// also so that it selects all content in the location bar.
views::View* ToolbarView::GetDefaultFocusableChild() {
  return location_bar_view_;
}

void ToolbarView::RequestFocus() {
  AccessiblePaneView::RequestFocus();

  // The above call will focus a non-WebUI location bar, after checking our
  // GetDefaultFocusableChild(), but for WebUI one we may need to ask it to
  // adjust the DOM focus.
  if (toolbar_webview_) {
    toolbar_webview_->AdjustForPaneFocus();
  }
}

void ToolbarView::InitLayout() {
  const int default_margin =
      GetLayoutConstant(LayoutConstant::kToolbarIconDefaultMargin);
  const int location_bar_margin =
      GetLayoutConstant(LayoutConstant::kLocationBarMargin);

  // Shift previously flex-able elements' order by `kOrderOffset`.
  // This will cause them to be the first ones to drop out or shrink to minimum.
  // Order 1 - kOrderOffset will be assigned to new flex-able elements.
  constexpr int kOrderOffset = 1000;
  // Give the location bar the highest priority as it will first shrink down to
  // its soft minimum but won't hit its hard minimum until all other items have
  // dropped out.
  constexpr int kLocationBarFlexOrder = 1;
  constexpr int kToolbarActionsFlexOrder = kOrderOffset + 2;
  constexpr int kExtensionsFlexOrder = kOrderOffset + 3;
  constexpr int kAgentButtonsFlexOrder = kOrderOffset + 4;

  const views::FlexSpecification location_bar_flex_rule =
      views::FlexSpecification(views::LayoutOrientation::kHorizontal,
                               views::MinimumFlexSizeRule::kScaleToMinimum,
                               views::MaximumFlexSizeRule::kUnbounded)
          .WithOrder(kLocationBarFlexOrder);

  layout_manager_ = SetLayoutManager(std::make_unique<views::FlexLayout>());

  layout_manager_->SetOrientation(views::LayoutOrientation::kHorizontal)
      .SetCrossAxisAlignment(views::LayoutAlignment::kCenter)
      .SetCollapseMargins(true)
      .SetDefault(views::kMarginsKey, gfx::Insets::VH(0, default_margin));

  // If the Views location bar is in use, set its properties here.
  if (location_bar_view_) {
    location_bar_view_->SetProperty(views::kFlexBehaviorKey,
                                    location_bar_flex_rule);
    location_bar_view_->SetProperty(views::kMarginsKey,
                                    gfx::Insets::VH(0, location_bar_margin));
  }

  if (extensions_container_) {
    const views::FlexSpecification extensions_flex_rule =
        views::FlexSpecification(
            extensions_container_->GetAnimatingLayoutManager()
                ->GetDefaultFlexRule())
            .WithOrder(kExtensionsFlexOrder);

    extensions_container_->SetProperty(views::kFlexBehaviorKey,
                                       extensions_flex_rule);
  }

  if (agent_buttons_container_) {
    // The agent buttons are shown at their preferred size or not at all, and
    // drop out before the other flexible toolbar items.
    agent_buttons_container_->SetProperty(
        views::kFlexBehaviorKey,
        views::FlexSpecification(
            views::LayoutOrientation::kHorizontal,
            views::MinimumFlexSizeRule::kPreferredSnapToZero,
            views::MaximumFlexSizeRule::kPreferred)
            .WithOrder(kAgentButtonsFlexOrder));
  }

  if (pinned_toolbar_actions_container_) {
    pinned_toolbar_actions_container_->SetProperty(
        views::kFlexBehaviorKey,
        views::FlexSpecification(
            pinned_toolbar_actions_container_->GetAnimatingLayoutManager()
                ->GetDefaultFlexRule())
            .WithOrder(kToolbarActionsFlexOrder));
  }

  if (toolbar_divider_) {
    toolbar_divider_->SetProperty(
        views::kMarginsKey,
        gfx::Insets::VH(
            0, GetLayoutConstant(LayoutConstant::kToolbarDividerSpacing)));
  }

  if (glic_button_view_) {
    glic_button_view_->SetProperty(
        views::kFlexBehaviorKey,
        views::FlexSpecification(
            views::LayoutOrientation::kHorizontal,
            views::MinimumFlexSizeRule::kPreferredSnapToMinimum,
            views::MaximumFlexSizeRule::kPreferred));
  }

  if (app_menu_button_) {
    app_menu_button_->SetProperty(
        views::kFlexBehaviorKey,
        views::FlexSpecification(views::LayoutOrientation::kHorizontal,
                                 views::MinimumFlexSizeRule::kScaleToMinimum,
                                 views::MaximumFlexSizeRule::kPreferred));
  }

  if (avatar_) {
    // Flex order for the profile avatar button is determined by the
    // `toolbar_controller`.
    avatar_->SetProperty(
        views::kFlexBehaviorKey,
        views::FlexSpecification(
            views::LayoutOrientation::kHorizontal,
            views::MinimumFlexSizeRule::kScaleToMinimumSnapToZero,
            views::MaximumFlexSizeRule::kPreferred));
  }

  if (features::IsWebUIToolbarEnabled() && toolbar_webview_) {
    // Strip default C++ outer margins from `toolbar_webview_` since WebUI CSS
    // handles internal toolbar spacing.
    toolbar_webview_->SetProperty(views::kMarginsKey, gfx::Insets());
  }

  // If there are any non-WebUI controls, needs to set up the ToolbarController
  // to handle overflow. Otherwise, the toolbar controller is not needed.
  if (!features::IsWebUIToolbarFullyEnabled()) {
    // Order 1 is reserved for the location bar.
    constexpr int kToolbarFlexOrderStart = 2;

    // TODO(crbug.com/40929989): Ignore containers till issue addressed.
    toolbar_controller_ = std::make_unique<ToolbarController>(
        OverflowMenu::GetDefaultResponsiveElements(browser_),
        ToolbarController::GetDefaultOverflowOrder(), kToolbarFlexOrderStart,
        this, toolbar_webview_.get(), overflow_button_, pinned_toolbar_actions_,
        PinnedToolbarActionsModel::Get(browser_view_->GetProfile()));
    overflow_button_->set_toolbar_controller(toolbar_controller_.get());
  }

  if (toolbar_webview_) {
    if (toolbar_controller_) {
      toolbar_webview_->SetProperty(
          views::kFlexBehaviorKey,
          toolbar_webview_->GetFlexSpecification(
              toolbar_controller_->webui_toolbar_button_flex_order(),
              kLocationBarFlexOrder));
    } else {
      // If `toolbar_controller_` is nullptr, then the WebUI toolbar is managing
      // all controls, so don't need to worry about integrating with
      // ToolbarController's overflow logic, so instead use a more basic
      // resizing rule. Eventually we'll be the only View in this case, anyways,
      // and may want to get rid of the FlexLayout entirely.
      toolbar_webview_->SetProperty(
          views::kFlexBehaviorKey,
          views::FlexSpecification(views::LayoutOrientation::kHorizontal,
                                   views::MinimumFlexSizeRule::kScaleToMinimum,
                                   views::MaximumFlexSizeRule::kUnbounded));
    }
  }

  LayoutCommon();
}

void ToolbarView::LayoutCommon() {
  CHECK(display_mode_ == DisplayMode::kNormal, base::NotFatalUntil::M162);

  gfx::Insets interior_margin =
      GetLayoutInsets(LayoutInset::TOOLBAR_INTERIOR_MARGIN);

  if (app_menu_button_) {
    const bool expanded = app_menu_button_->IsLabelPresentAndVisible();
    if (expanded) {
      // The interior margin in an expanded state should be more than in a
      // collapsed state.
      interior_margin.set_right(interior_margin.right() + 1);
    }
    SetRefreshMargins(app_menu_button_, expanded);
  }

  // The margins of the `avatar_` uses the same constants as the
  // `app_menu_button_`.
  if (avatar_) {
    SetRefreshMargins(avatar_, avatar_->IsLabelPresentAndVisible());
  }

  // Record the leading interior margin before it is zeroed out for the WebUI
  // toolbar below. It is used further down to extend the Back button's hit
  // target to the window edge for Fitts' law.
  const int leading_interior_margin = interior_margin.left();

  const bool is_rtl = base::i18n::IsRTL();

  // Zero out leading or trailing interior margins for WebUI toolbar so that
  // `toolbar_webview_` spans the full width of the container edge-to-edge.
  // WebUI handles standard toolbar indentation internally via CSS.
  // Note: Because `gfx::Insets` operate in physical screen coordinates, we
  // check `base::i18n::IsRTL()` to invert which physical edge corresponds to
  // the leading Back/Forward button versus the trailing App Menu button.
  // TODO(crbug.com/538651978): Once the entire toolbar migrates to 100%
  // WebUI, simplify these individual feature checks to a single global check.
  if (features::IsWebUIBackForwardButtonEnabled()) {
    if (is_rtl) {
      interior_margin.set_right(0);
    } else {
      interior_margin.set_left(0);
    }
  }
  if (features::IsWebUIAppMenuButtonEnabled()) {
    if (is_rtl) {
      interior_margin.set_left(0);
    } else {
      interior_margin.set_right(0);
    }
  }
  // Let `toolbar_webview_` span the vertical interior margins, so outset focus
  // rings and similar aren't clipped. Native children keep the margins.
  if (toolbar_webview_) {
    toolbar_webview_->SetProperty(
        views::kInternalPaddingKey,
        gfx::Insets::TLBR(interior_margin.top(), 0, interior_margin.bottom(),
                          0));
  }
  layout_manager_->SetInteriorMargin(interior_margin);

  // Extend buttons to the window edge if we're either in a maximized or
  // fullscreen window. This makes the buttons easier to hit, see Fitts' law.
  // Note on layout synchronization: In Chromium UI Views, window maximize,
  // restore, or fullscreen transitions automatically invalidate container
  // geometry and invoke `ToolbarView::Layout()`. This layout pass guarantees
  // `SetIsMaximizedOrFullscreen` remains reliably synchronized with window
  // bounds without requiring supplemental widget observation hooks.
  const bool is_maximized_or_fullscreen =
      browser_->GetWindow() && (browser_->GetWindow()->IsMaximized() ||
                                browser_->GetWindow()->IsFullscreen());

  const int margin = is_maximized_or_fullscreen ? leading_interior_margin : 0;

  if (features::IsWebUIBackForwardButtonEnabled()) {
    if (toolbar_webview_) {
      // `SetIsMaximizedOrFullscreen` signals the WebUI back/forward buttons
      // whether to apply Fitts' law edge padding. If there is no leading
      // interior margin there is nothing to extend into, so the padding is
      // suppressed even if the window itself is maximized or fullscreen.
      const bool should_apply_webui_fitts_law = margin > 0;
      toolbar_webview_->SetIsMaximizedOrFullscreen(
          should_apply_webui_fitts_law);
    }
  } else {
    if (back_) {
      back_->SetLeadingMargin(margin);
    }
  }

  GetAppMenuControl()->SetIsMaximizedOrFullscreen(is_maximized_or_fullscreen);

  if (toolbar_divider_ && extensions_container_) {
    views::ManualLayoutUtil(layout_manager_)
        .SetViewHidden(toolbar_divider_, !extensions_container_->GetVisible());
  }
  // Cast button visibility is controlled externally.
}

// AppMenuIconController::Delegate:
void ToolbarView::UpdateTypeAndSeverity(
    AppMenuIconController::TypeAndSeverity type_and_severity) {
  AppMenuControl* app_menu_control = GetAppMenuControl();
  if (app_menu_control) {
    app_menu_control->SetTypeAndSeverity(type_and_severity);
  }
  auto* action_item = actions::ActionManager::Get().FindAction(
      kActionUpgradeDialog, BrowserActions::From(browser_)->root_action_item());
  CHECK(action_item);
  action_item->SetVisible(
      type_and_severity.type ==
      AppMenuIconController::IconType::kUpgradeNotification);
  action_item->SetText(AppMenuModel::GetUpgradeDialogTitleText());

  auto* global_error_action_item = actions::ActionManager::Get().FindAction(
      kActionGlobalError, BrowserActions::From(browser_)->root_action_item());
  CHECK(global_error_action_item);
  if (GlobalError* error =
          GlobalErrorServiceFactory::GetForProfile(browser_->GetProfile())
              ->GetHighestSeverityGlobalErrorWithAppMenuItem()) {
    global_error_action_item->SetVisible(true);
    global_error_action_item->SetText(error->MenuItemLabel());
    global_error_action_item->SetImage(error->MenuItemIcon());
  } else {
    global_error_action_item->SetVisible(false);
  }
}

ExtensionsContainerViews* ToolbarView::GetExtensionsContainerViews() {
  if (features::IsWebUIExtensionsContainerEnabled() && toolbar_webview_) {
    return toolbar_webview_->extensions_container_views();
  }
  return extensions_container_;
}

PinnedToolbarActions* ToolbarView::GetPinnedToolbarActions() {
  return pinned_toolbar_actions_;
}

agents::AgentButtonsContainerInterface*
ToolbarView::GetAgentToolbarButtonsContainer() {
  if (ShouldShowAgentsInTabStrip()) {
    return browser_view_->GetTabStripAgentToolbarButtonsContainer();
  }
  return agent_buttons_container_;
}

gfx::Size ToolbarView::GetToolbarButtonSize() const {
  // Since DisplayMode::kLocation is for a slimline toolbar showing only compact
  // location bar used for popups, toolbar buttons (ie downloads) must be
  // smaller to accommodate the smaller size.
  const int size =
      display_mode_ == DisplayMode::kLocation
          ? location_bar_->PreferredSize().height()
          : GetLayoutConstant(LayoutConstant::kToolbarButtonHeight);
  return gfx::Size(size, size);
}

views::BubbleAnchor ToolbarView::GetDefaultExtensionDialogAnchor() {
  ExtensionsContainerViews* extensions_container =
      GetExtensionsContainerViews();
  if (extensions_container && extensions_container->IsVisible()) {
    return extensions_container->GetExtensionsButtonAnchor();
  }
  auto* control = GetAppMenuControl();
  return control ? control->GetAnchor() : views::BubbleAnchor();
}

page_actions::PageActionViewInterface* ToolbarView::GetPageActionViewInterface(
    actions::ActionId action_id) {
  if (toolbar_webview_ && toolbar_webview_->GetLocationBar()) {
    return toolbar_webview_->GetLocationBar()->GetPageActionViewInterface(
        action_id);
  }
  if (!location_bar_view_ || !location_bar_view_->page_action_container()) {
    return nullptr;
  }
  page_actions::PageActionPropertiesProvider provider;
  if (!provider.Contains(action_id)) {
    return nullptr;
  }
  // TODO(crbug.com/584076024): Rename `GetPageActionViewInterface` (e.g. to
  // `GetOrCreatePageActionViewInterface`) to reflect on-demand view creation
  // and migrate visibility-only callers to a non-materializing query.
  return location_bar_view_->page_action_container()->EnsurePageActionView(
      action_id);
}

AppMenuControl* ToolbarView::GetAppMenuControl() {
  if (features::IsWebUIAppMenuButtonEnabled() && toolbar_webview_) {
    return toolbar_webview_->GetAppMenuControl();
  }
  return app_menu_button_;
}

const AppMenuControl* ToolbarView::GetAppMenuControl() const {
  if (features::IsWebUIAppMenuButtonEnabled() && toolbar_webview_) {
    return toolbar_webview_->GetAppMenuControl();
  }
  return app_menu_button_;
}

gfx::Rect ToolbarView::GetFindBarBoundingBox(int contents_bottom) {
  if (!WindowFeatureController::From(browser_)->SupportsWindowFeature(
          WindowFeatureController::WindowFeature::kFeatureLocationBar)) {
    return gfx::Rect();
  }

  CHECK(location_bar_);

  if (!location_bar_->IsDrawn()) {
    return gfx::Rect();
  }

  gfx::Rect bounds = views::View::ConvertRectFromScreen(
      GetWidget()->GetRootView(), location_bar_->BoundsInScreen());
  return gfx::Rect(bounds.x(), bounds.bottom(), bounds.width(),
                   contents_bottom - bounds.bottom());
}

void ToolbarView::FocusToolbar() {
  if (GetVisible() && toolbar_webview_) {
    if (views::View* first = GetFirstFocusableChild();
        first && toolbar_webview_->Contains(first)) {
      toolbar_webview_->FocusFirstFocusable();
      return;
    }
  }
  SetPaneFocus(/*initial_focus=*/nullptr);
}

views::AccessiblePaneView* ToolbarView::GetAsAccessiblePaneView() {
  return this;
}

views::BubbleAnchor ToolbarView::GetBubbleAnchor(
    std::optional<actions::ActionId> action_id) {
  // If a pinned toolbar actions button exists for the action_id, return that.
  if (pinned_toolbar_actions_ && action_id.has_value() &&
      pinned_toolbar_actions_->IsActionPinnedOrPoppedOut(action_id.value())) {
    return pinned_toolbar_actions_->GetBubbleAnchor(action_id.value());
  }

  // Otherwise attempt to use the location bar.
  auto anchor = location_bar_view_
                    ? views::BubbleAnchor(location_bar_view_)
                    : views::BubbleAnchor(location_bar_->GetAnchorOrNull());
  bool anchor_not_drawn;
  if (views::View* view = anchor.GetIfView()) {
    anchor_not_drawn = !view->IsDrawn();
  } else {
    anchor_not_drawn =
        (features::IsWebUILocationBarEnabled() ||
         features::IsWebUIPinnedToolbarActionsEnabled()) &&
        (anchor.IsNull() || (toolbar_webview_ && !toolbar_webview_->IsDrawn()));
  }
  // In app windows the location bar view may exist but not be drawn. Avoid
  // anchoring bubbles to a non-drawn view (e.g. on Ozone/Wayland) and always
  // return a valid view anchor by falling back to the contents view.
  if (anchor_not_drawn && browser_view_) {
    auto* top_container = browser_view_->top_container();
    CHECK(top_container);
    return views::BubbleAnchor(top_container);
  }
  return anchor;
}

views::BubbleAnchor ToolbarView::GetPageActionBubbleAnchor(
    actions::ActionId action_id) {
  page_actions::PageActionViewInterface* view =
      GetPageActionViewInterface(action_id);
  if (view) {
    return view->GetBubbleAnchor();
  }
  return views::BubbleAnchor();
}

void ToolbarView::ZoomChangedForActiveTab(bool can_show_bubble) {
  auto* zoom_view_controller =
      zoom::ZoomViewController::From(browser_->GetActiveTabInterface());
  CHECK(zoom_view_controller);
  zoom_view_controller->UpdatePageActionIconAndBubbleVisibility(
      /*prefer_to_show_bubble=*/can_show_bubble, /*from_user_gesture=*/false);
}

AvatarToolbarButtonInterface* ToolbarView::GetAvatarToolbarButtonInterface() {
  if (features::IsWebUIAvatarButtonEnabled()) {
    return toolbar_webview_
               ? toolbar_webview_->GetAvatarToolbarButtonInterface()
               : nullptr;
  }
  return avatar_;
}

ToolbarButton* ToolbarView::GetBackButton() {
  return back_;
}

ReloadControl* ToolbarView::GetReloadButton() {
  if (features::IsWebUIReloadButtonEnabled()) {
    if (toolbar_webview_) {
      return toolbar_webview_->GetReloadControl();
    } else {
      return nullptr;
    }
  }
  return reload_;
}

WebUIToolbarWebView* ToolbarView::GetWebUIToolbarViewForTesting() {
  return toolbar_webview_;
}

std::optional<BrowserRootView::DropIndex> ToolbarView::GetDropIndex(
    const ui::DropTargetEvent& event) {
  return BrowserRootView::DropIndex{
      .index = browser_->GetTabStripModel()->active_index(),
      .relative_to_index =
          BrowserRootView::DropIndex::RelativeToIndex::kReplaceIndex};
}

BrowserRootView::DropTarget* ToolbarView::GetDropTarget(
    gfx::Point loc_in_local_coords) {
  return HitTestPoint(loc_in_local_coords) ? this : nullptr;
}

views::View* ToolbarView::GetViewForDrop() {
  return this;
}

void ToolbarView::OnChromeLabsPrefChanged() {
  actions::ActionItem* chrome_labs_action =
      pinned_toolbar_actions_container_->GetActionItemFor(
          kActionShowChromeLabs);
  chrome_labs_action->SetVisible(
      show_chrome_labs_button_.GetValue() &&
      ShouldShowChromeLabsUI(browser_->GetProfile()));
  GetViewAccessibility().AnnounceText(l10n_util::GetStringUTF16(
      chrome_labs_action->GetVisible()
          ? IDS_ACCESSIBLE_TEXT_CHROMELABS_BUTTON_ADDED_BY_ENTERPRISE_POLICY
          : IDS_ACCESSIBLE_TEXT_CHROMELABS_BUTTON_REMOVED_BY_ENTERPRISE_POLICY));
}

void ToolbarView::LoadImages() {
  CHECK_EQ(display_mode_, DisplayMode::kNormal, base::NotFatalUntil::M162);

  if (extensions_container_) {
    extensions_container_->UpdateAllIcons();
  }
}

void ToolbarView::OnShowForwardButtonChanged() {
  SetForwardButtonVisibility(show_forward_button_.GetValue());
  InvalidateLayout();
}

void ToolbarView::OnShowHomeButtonChanged() {
  if (home_) {
    home_->SetVisible(show_home_button_.GetValue());
  }
}

void ToolbarView::OnTouchUiChanged() {
  if (display_mode_ == DisplayMode::kNormal) {
    // Update the internal margins for touch layout.
    // TODO(dfried): I think we can do better than this by making the touch UI
    // code cleaner.
    const int default_margin =
        GetLayoutConstant(LayoutConstant::kToolbarElementPadding);
    const int location_bar_margin =
        GetLayoutConstant(LayoutConstant::kLocationBarMargin);
    layout_manager_->SetDefault(views::kMarginsKey,
                                gfx::Insets::VH(0, default_margin));
    if (location_bar_view_) {
      location_bar_view_->SetProperty(views::kMarginsKey,
                                      gfx::Insets::VH(0, location_bar_margin));
    }

    LoadImages();
    PreferredSizeChanged();
  }
}

void ToolbarView::SetForwardButtonVisibility(bool visible) {
  if (features::IsWebUIBackForwardButtonEnabled()) {
    toolbar_webview_->SetForwardVisible(visible);
  } else {
    forward_->SetVisible(visible);
  }
}

gfx::Size ToolbarView::GetBackForwardButtonSize(bool minimum_size) const {
  if (back_) {
    return minimum_size ? back_->GetMinimumSize() : back_->GetPreferredSize();
  }
  const int size = GetLayoutConstant(LayoutConstant::kToolbarButtonHeight);
  return gfx::Size(size, size);
}

BEGIN_METADATA(ToolbarView)
ADD_READONLY_PROPERTY_METADATA(bool, AppMenuFocused)
END_METADATA
