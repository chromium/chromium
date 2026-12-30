// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/toolbar/webui_toolbar_web_view.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/base64.h"
#include "base/command_line.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_reader.h"
#include "base/numerics/safe_conversions.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/strings/to_string.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/simple_test_tick_clock.h"
#include "base/test/test_future.h"
#include "base/test/test_timeouts.h"
#include "base/test/values_test_util.h"
#include "base/threading/thread_restrictions.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/chained_back_navigation_tracker.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/extensions/chrome_test_extension_loader.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_avatar_icon_util.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/translate/chrome_translate_client.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_command_controller.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_web_contents_delegate/browser_web_contents_delegate.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/desktop_browser_window_capabilities.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/extensions/extensions_container.h"
#include "chrome/browser/ui/global_error/global_error.h"
#include "chrome/browser/ui/global_error/global_error_service.h"
#include "chrome/browser/ui/global_error/global_error_service_factory.h"
#include "chrome/browser/ui/initial_webui/initial_webui_manager.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_view.h"
#include "chrome/browser/ui/page_action/action_ids.h"
#include "chrome/browser/ui/page_action/page_action_controller.h"
#include "chrome/browser/ui/side_panel/side_panel_entry.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/tabs/split_tab_metrics.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state_controller.h"
#include "chrome/browser/ui/test/test_browser_dialog.h"
#include "chrome/browser/ui/toolbar/pinned_toolbar/pinned_toolbar_actions_ids.h"
#include "chrome/browser/ui/toolbar/pinned_toolbar/pinned_toolbar_actions_model.h"
#include "chrome/browser/ui/toolbar/toolbar_action_view_model.h"
#include "chrome/browser/ui/toolbar/toolbar_actions_model.h"
#include "chrome/browser/ui/toolbar_controller_util.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/extensions/extension_popup.h"
#include "chrome/browser/ui/views/extensions/extensions_menu_coordinator.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/layout/browser_view_layout.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/frame/top_container_view.h"
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"
#include "chrome/browser/ui/views/location_bar/webui_location_bar.h"
#include "chrome/browser/ui/views/page_action/anchored_message_view.h"
#include "chrome/browser/ui/views/page_action/test_support/page_action_test_accessor.h"
#include "chrome/browser/ui/views/page_action/webui_page_action_control.h"
#include "chrome/browser/ui/views/page_info/page_info_bubble_view_base.h"
#include "chrome/browser/ui/views/performance_controls/battery_saver_bubble_view.h"
#include "chrome/browser/ui/views/profiles/profile_menu_coordinator.h"
#include "chrome/browser/ui/views/toolbar/avatar_toolbar_button_interface.h"
#include "chrome/browser/ui/views/toolbar/home_button.h"
#include "chrome/browser/ui/views/toolbar/reload_button.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/ui/views/toolbar/webui_avatar_toolbar_button.h"
#include "chrome/browser/ui/views/toolbar/webui_battery_saver_control.h"
#include "chrome/browser/ui/views/toolbar/webui_home_control_test_base.h"
#include "chrome/browser/ui/views/toolbar/webui_pinned_toolbar_actions.h"
#include "chrome/browser/ui/views/toolbar/webui_reload_control.h"
#include "chrome/browser/ui/views/toolbar/webui_test_utils.h"
#include "chrome/browser/ui/views/toolbar/webui_toolbar_web_view_test_base.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/browser/ui/webui/webui_toolbar/utils/toolbar_button_utils.h"
#include "chrome/browser/ui/webui/webui_toolbar/webui_toolbar_extensions_container.h"
#include "chrome/browser/ui/webui/webui_toolbar/webui_toolbar_test_utils.h"
#include "chrome/browser/ui/webui/webui_toolbar/webui_toolbar_ui.h"
#include "chrome/browser/upgrade_detector/upgrade_detector.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/permissions/permission_request_manager_test_api.h"
#include "components/browser_apis/browser_controls/browser_controls_api.mojom.h"
#include "components/browser_apis/ui_controllers/toolbar/toolbar_ui_api_data_model.mojom.h"
#include "components/content_settings/browser/page_specific_content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/contextual_tasks/public/features.h"
#include "components/metrics/content/subprocess_metrics_provider.h"
#include "components/performance_manager/public/user_tuning/prefs.h"
#include "components/permissions/test/permission_request_observer.h"
#include "components/policy/core/browser/browser_policy_connector.h"
#include "components/policy/core/common/mock_configuration_policy_provider.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/policy_constants.h"
#include "components/prefs/pref_service.h"
#include "components/search_engines/template_url_service.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/strings/grit/components_strings.h"
#include "components/subscription_eligibility/subscription_eligibility_prefs.h"
#include "components/tabs/public/tab_interface.h"
#include "components/translate/core/browser/translate_step.h"
#include "components/translate/core/common/translate_errors.h"
#include "components/vector_icons/vector_icons.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "components/zoom/zoom_controller.h"
#include "content/public/browser/ax_inspect_factory.h"
#include "content/public/browser/frame_eviction_opt_out_client.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/javascript_dialog_manager.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_observer.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/scoped_accessibility_mode.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_ui_controller_factory.h"
#include "content/public/common/color_parser.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "content/public/common/drop_data.h"
#include "content/public/common/url_constants.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/navigation_handle_observer.h"
#include "content/public/test/scoped_accessibility_mode_override.h"
#include "content/public/test/scoped_web_ui_controller_factory_registration.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_utils.h"
#include "extensions/browser/disable_reason.h"
#include "extensions/browser/extension_registrar.h"
#include "extensions/browser/permissions/scripting_permissions_modifier.h"
#include "extensions/browser/permissions_manager.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_features.h"
#include "extensions/test/extension_test_message_listener.h"
#include "extensions/test/permissions_manager_waiter.h"
#include "net/base/filename_util.h"
#include "net/dns/mock_host_resolver.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "third_party/blink/public/common/page/drag_operation.h"
#include "third_party/blink/public/common/page/page_zoom.h"
#include "third_party/blink/public/common/web_preferences/web_preferences.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/accessibility/platform/ax_platform_node_delegate.h"
#include "ui/accessibility/platform/inspect/ax_event_recorder.h"
#include "ui/actions/actions.h"
#include "ui/base/interaction/element_test_util.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/dialog_model.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/pointer/touch_ui_controller.h"
#include "ui/base/ui_base_features.h"
#include "ui/base/ui_base_switches.h"
#include "ui/color/color_mixer.h"
#include "ui/color/color_provider.h"
#include "ui/color/color_provider_key.h"
#include "ui/color/color_provider_manager.h"
#include "ui/color/color_recipe.h"
#include "ui/compositor/compositor.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect_conversions.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/native_theme/mock_os_settings_provider.h"
#include "ui/native_theme/native_theme.h"
#include "ui/snapshot/snapshot.h"
#include "ui/views/accessibility/ax_update_notifier.h"
#include "ui/views/accessibility/ax_update_observer.h"
#include "ui/views/animation/widget_fade_animator.h"
#include "ui/views/bubble/bubble_anchor.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/bubble/bubble_dialog_model_host.h"
#include "ui/views/bubble/bubble_frame_view.h"
#include "ui/views/controls/menu/menu_config.h"
#include "ui/views/controls/menu/menu_controller.h"
#include "ui/views/controls/menu/menu_item_view.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/controls/menu/menu_runner_handler.h"
#include "ui/views/controls/styled_label.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/layout/flex_layout.h"
#include "ui/views/layout/flex_layout_types.h"
#include "ui/views/mouse_constants.h"
#include "ui/views/style/platform_style.h"
#include "ui/views/test/menu_runner_test_api.h"
#include "ui/views/test/view_skia_gold_pixel_diff.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/any_widget_observer.h"
#include "ui/views/widget/widget.h"
#include "ui/webui/tracked_element/tracked_element_handler.h"
#include "ui/webui/tracked_element/tracked_element_handler_document_singleton.h"
#include "ui/webui/tracked_element/tracked_element_web_ui.h"
#include "url/origin.h"
#include "url/url_constants.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_pref_names.h"
#include "chrome/browser/performance_manager/public/user_tuning/battery_saver_mode_manager.h"
#include "chrome/browser/performance_manager/public/user_tuning/user_tuning_utils.h"
#endif

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#include "chrome/browser/ui/views/profiles/profile_menu_view.h"
#endif

#if BUILDFLAG(IS_MAC)
#include "chrome/browser/renderer_host/chrome_render_widget_host_view_mac_delegate_options.h"
#endif  // BUILDFLAG(IS_MAC)

namespace {
constexpr int kNumMaxRecoveryTime = 2;
constexpr base::TimeDelta kRecoveryResetInterval = base::Seconds(10);
constexpr base::TimeDelta kRecoveryRetryInterval = base::Seconds(20);

#if !BUILDFLAG(IS_CHROMEOS)
std::string GetAppMenuPropertyJS(const std::string& property) {
  return base::StrCat({GetButtonAppJS(kAppMenuButtonSelector), property});
}

SkBitmap DecodeToolbarIconBitmap(WebUIToolbarControlDelegate& delegate,
                                 const toolbar_ui_api::IconHandle& handle) {
  std::vector<toolbar_ui_api::mojom::IconUpdatePtr> icon_updates =
      delegate.GetIconTable().GetFullState();
  auto icon_it =
      std::ranges::find(icon_updates, handle.HandleId().value(),
                        &toolbar_ui_api::mojom::IconUpdate::handle_id);
  if (icon_it == icon_updates.end() ||
      !(*icon_it)->icon_url_or_name.has_value()) {
    return SkBitmap();
  }
  constexpr std::string_view kPngPrefix = "data:image/png;base64,";
  if (!base::StartsWith(*(*icon_it)->icon_url_or_name, kPngPrefix)) {
    return SkBitmap();
  }
  std::optional<std::vector<uint8_t>> png_bytes =
      base::Base64Decode(std::string_view(*(*icon_it)->icon_url_or_name)
                             .substr(kPngPrefix.size()));
  if (!png_bytes.has_value()) {
    return SkBitmap();
  }
  return gfx::PNGCodec::Decode(*png_bytes);
}
#endif

std::string GetValueForCSSProperty(const std::string& element_js,
                                   const std::string& property) {
  return base::StringPrintf(
      "window.getComputedStyle(%s).getPropertyValue('%s')", element_js.c_str(),
      property.c_str());
}

std::string GetValueForToolbarAppCSSProperty(const std::string& property) {
  return GetValueForCSSProperty("document.querySelector('toolbar-app')",
                                property);
}

bool WaitForButtonEnabled(content::WebContents* web_contents,
                          const std::string& selector) {
  return base::test::RunUntil([&]() {
    return content::EvalJs(web_contents,
                           base::StrCat({GetButtonIconJS(selector),
                                         "?.disabled === false"}))
        .ExtractBool();
  });
}

void AssertToolbarSyncState(content::WebContents* web_contents,
                            bool expected_initialized_sync,
                            bool expected_snapshot_back_enabled,
                            bool expected_back_enabled) {
  EXPECT_EQ(
      expected_initialized_sync,
      content::EvalJs(web_contents,
                      "document.querySelector('toolbar-app')?."
                      "initialBootSnapshotForTesting.initializedSync === true")
          .ExtractBool());
  EXPECT_EQ(expected_snapshot_back_enabled,
            content::EvalJs(
                web_contents,
                "document.querySelector('toolbar-app')?."
                "initialBootSnapshotForTesting.backButtonEnabled === true")
                .ExtractBool());
  EXPECT_EQ(
      expected_back_enabled,
      content::EvalJs(web_contents,
                      "document.querySelector('toolbar-app')?.shadowRoot?."
                      "querySelector('#back')?.state?.enabled === true")
          .ExtractBool());
}

// Dispatches a pointerup or pointerdown event based on `event`name`.
std::string DispatchPointerEventImpl(
    const std::string& event_name,
    const std::string& el_js,
    const std::string& pointer_type = "mouse",
    const std::string& opts = "detail: 1, button: 0") {
  return base::StringPrintf(
      "(() => { const target = %s; "
      "%s"
      "%s"
      "target.dispatchEvent(new PointerEvent('%s', {bubbles: true, cancelable: "
      "true, view: window, pointerType: '%s', clientX: x, clientY: y, %s})); "
      "})();",
      el_js.c_str(), kGetCoordinatesJS,
      AddMockPointerCaptureFunctions("target").c_str(), event_name.c_str(),
      pointer_type.c_str(), opts.c_str());
}

std::string DispatchPointerEvent(
    const std::string& event_name,
    const std::string& selector,
    const std::string& pointer_type = "mouse",
    const std::string& opts = "detail: 1, button: 0") {
  return DispatchPointerEventImpl(event_name, GetButtonIconJS(selector),
                                  pointer_type, opts);
}

// Simulates a full physical left-click sequence (press, release, click) on an
// element. This mirrors exactly how a native browser synthesizes DOM events for
// hardware mouse interactions. Using this prevents internal WebUI state
// machines (like drag captures, ripples, or gesture detectors) from getting
// silently deadlocked.
std::string DispatchLeftClickSequenceImpl(
    const std::string& el_js,
    const std::string& pointer_type = "mouse") {
  return base::StrCat(
      {DispatchPointerEventImpl("pointerdown", el_js, pointer_type),
       DispatchPointerEventImpl("pointerup", el_js, pointer_type),
       DispatchPointerEventImpl("click", el_js, pointer_type)});
}

std::string GetContentSettingIcon(
    toolbar_ui_api::mojom::ContentSettingImageType type) {
  return base::StringPrintf(R"(
    ((type) => {
      const app = document.querySelector('toolbar-app');
      const locationBar = app.shadowRoot.querySelector('#location-bar');
      const contentSettings = locationBar.shadowRoot
                              .querySelector('#contentSettings');
      const icon = Array.from(contentSettings.shadowRoot
                      .querySelectorAll('content-setting-icon'))
                  .find(el => el.state && el.state.type === type);
      if (!icon) {
        console.log('icon of type ' + type + ' not found');
      }
      return icon;
    })(%d)
  )",
                            static_cast<int>(type));
}

class TestMenuRunnerHandler : public views::MenuRunnerHandler {
 public:
  explicit TestMenuRunnerHandler(
      base::RepeatingCallback<void(const gfx::Rect&)> callback)
      : callback_(std::move(callback)) {}
  ~TestMenuRunnerHandler() override = default;

  void RunMenuAt(views::Widget* parent,
                 views::MenuButtonController* button_controller,
                 const gfx::Rect& bounds,
                 views::MenuAnchorPosition anchor,
                 ui::mojom::MenuSourceType source_type,
                 int32_t types) override {
    callback_.Run(bounds);
  }

 private:
  base::RepeatingCallback<void(const gfx::Rect&)> callback_;
};

}  // namespace

class WebUIToolbarWebViewPixelBrowserTest : public WebUIToolbarWebViewTestBase {
 public:
  WebUIToolbarWebViewPixelBrowserTest()
      : WebUIToolbarWebViewTestBase(
            /*enabled=*/
            // All features for Webium Production should be included here.
            {features::kInitialWebUI, features::kWebUIReloadButton,
             features::kWebUISplitTabsButton, features::kWebUIBackForwardButton,
             features::kWebUIHomeButton, features::kWebUIPinnedToolbarActions,
             features::kWebUILocationBar, features::kWebUIExtensionsContainer,
             features::kSkipIPCChannelPausingForNonGuests,
             features::kWebUIInProcessResourceLoadingV2,
             features::kWebUIBatterySaverButton},
            /*disabled=*/{}) {
  }

  void SetUp() override {
    EnablePixelOutput();
    InProcessBrowserTest::SetUp();
  }

  void SetUpOnMainThread() override {
    WebUIToolbarWebViewTestBase::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    ASSERT_TRUE(embedded_test_server()->Start());
  }

  SkColor GetCenterPixelColor(views::WebView* web_view, const gfx::Rect& rect) {
    // Wait for the WebView to finish composition.
    content::WaitForCopyableViewInWebContents(web_view->GetWebContents());

    SkBitmap image;
    base::RunLoop run_loop;
    web_view->GetWebContents()->GetRenderWidgetHostView()->CopyFromSurface(
        rect, gfx::Size(), base::TimeDelta(),
        base::BindLambdaForTesting(
            [&](const content::CopyFromSurfaceResult& result) {
              ASSERT_TRUE(result.has_value());
              image = result->bitmap;
              base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
                  FROM_HERE, run_loop.QuitClosure());
            }));
    run_loop.Run();

    return image.getColor(image.width() / 2, image.height() / 2);
  }
};

IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewPixelBrowserTest, Accessibility) {
  content::ScopedAccessibilityModeOverride mode_override(ui::kAXModeComplete);
  ui::TrackedElement* element = nullptr;
  WebUIToolbarWebView* webui_toolbar_view = nullptr;
  views::WebView* web_view = nullptr;
  ASSERT_NO_FATAL_FAILURE(SetUpWebUI(kWebUIToolbarElementIdentifier, &element,
                                     &webui_toolbar_view, &web_view,
                                     browser()));

  content::FindAccessibilityNodeCriteria find_criteria;

  // Verify appropriate accessibility properties for back button.
  content::WaitForAccessibilityTreeToContainNodeWithName(
      web_view->GetWebContents(), "Back");
  find_criteria.name = "Back";
  ui::AXPlatformNodeDelegate* back_node =
      content::FindAccessibilityNode(web_view->GetWebContents(), find_criteria);
  ASSERT_TRUE(back_node);
  const ui::AXNodeData& back = back_node->GetData();
  EXPECT_EQ(ax::mojom::Role::kButton, back.role);
  EXPECT_EQ("Back", back.GetStringAttribute(ax::mojom::StringAttribute::kName));
  EXPECT_EQ("Press to go back, context menu to see history",
            back.GetStringAttribute(ax::mojom::StringAttribute::kDescription));

  // Verify appropriate accessibility properties for forward button.
  content::WaitForAccessibilityTreeToContainNodeWithName(
      web_view->GetWebContents(), "Forward");
  find_criteria.name = "Forward";
  ui::AXPlatformNodeDelegate* forward_node =
      content::FindAccessibilityNode(web_view->GetWebContents(), find_criteria);
  ASSERT_TRUE(forward_node);
  const ui::AXNodeData& forward = forward_node->GetData();
  EXPECT_EQ(ax::mojom::Role::kButton, forward.role);
  EXPECT_EQ("Forward",
            forward.GetStringAttribute(ax::mojom::StringAttribute::kName));
  EXPECT_EQ(
      "Press to go forward, context menu to see history",
      forward.GetStringAttribute(ax::mojom::StringAttribute::kDescription));

  // Verify appropriate accessibility properties for reload button.
  content::WaitForAccessibilityTreeToContainNodeWithName(
      web_view->GetWebContents(), "Reload");
  find_criteria.name = "Reload";
  ui::AXPlatformNodeDelegate* reload_node =
      content::FindAccessibilityNode(web_view->GetWebContents(), find_criteria);
  ASSERT_TRUE(reload_node);
  const ui::AXNodeData& reload = reload_node->GetData();
  EXPECT_EQ(ax::mojom::Role::kButton, reload.role);
  EXPECT_EQ(true, reload.IsClickable());
  EXPECT_EQ("Reload",
            reload.GetStringAttribute(ax::mojom::StringAttribute::kName));
  EXPECT_EQ("Reload this page", reload.GetStringAttribute(
                                    ax::mojom::StringAttribute::kDescription));
  EXPECT_EQ(static_cast<int>(ax::mojom::HasPopup::kFalse),
            reload.GetIntAttribute(ax::mojom::IntAttribute::kHasPopup));

  auto check_reload_a11y = [&](ax::mojom::HasPopup expected_has_popup,
                               const std::string& expected_description) {
    content::WaitForAccessibilityTreeToChange(web_view->GetWebContents());
    content::WaitForAccessibilityTreeToContainNodeWithName(
        web_view->GetWebContents(), "Reload");
    EXPECT_TRUE(base::test::RunUntil([&]() {
      ui::AXPlatformNodeDelegate* node = content::FindAccessibilityNode(
          web_view->GetWebContents(), find_criteria);
      return node &&
             node->GetData().GetIntAttribute(
                 ax::mojom::IntAttribute::kHasPopup) ==
                 static_cast<int>(expected_has_popup) &&
             node->GetData().GetStringAttribute(
                 ax::mojom::StringAttribute::kDescription) ==
                 expected_description;
    }));
  };

  // Verify enabling devtools is reflected in HasPopup attribute.
  webui_toolbar_view->GetReloadControl()->SetDevToolsStatus(true);
  check_reload_a11y(ax::mojom::HasPopup::kMenu,
                    "Reload this page, hold to see more options");

  // Verify that setting mode to kStop is reflected in HasPopup attribute.
  webui_toolbar_view->GetReloadControl()->ChangeMode(ReloadControl::Mode::kStop,
                                                     true);
  check_reload_a11y(ax::mojom::HasPopup::kFalse, "Stop loading this page");

  // Verify it works when returning to kReload mode.
  webui_toolbar_view->GetReloadControl()->ChangeMode(
      ReloadControl::Mode::kReload, true);
  check_reload_a11y(ax::mojom::HasPopup::kMenu,
                    "Reload this page, hold to see more options");

  // Verify appropriate accessibility properties for home button.
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kShowHomeButton, true);
  content::WaitForAccessibilityTreeToContainNodeWithName(
      web_view->GetWebContents(), "Home");
  find_criteria.name = "Home";
  ui::AXPlatformNodeDelegate* home_node =
      content::FindAccessibilityNode(web_view->GetWebContents(), find_criteria);
  ASSERT_TRUE(home_node);
  const ui::AXNodeData& home = home_node->GetData();
  EXPECT_EQ(ax::mojom::Role::kButton, home.role);
  EXPECT_EQ("Home", home.GetStringAttribute(ax::mojom::StringAttribute::kName));
  EXPECT_EQ("Open the home page",
            home.GetStringAttribute(ax::mojom::StringAttribute::kDescription));

  // Verify appropriate accessibility properties for content settings icons.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("foo.test", "/title1.html")));

  // Trigger content blocked.
  content::WebContents* active_web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  Profile* profile =
      Profile::FromBrowserContext(active_web_contents->GetBrowserContext());
  HostContentSettingsMapFactory::GetForProfile(profile)
      ->SetDefaultContentSetting(ContentSettingsType::COOKIES,
                                 CONTENT_SETTING_BLOCK);
  auto* settings = content_settings::PageSpecificContentSettings::GetForFrame(
      active_web_contents->GetPrimaryMainFrame());
  ASSERT_TRUE(settings);
  settings->OnContentBlocked(ContentSettingsType::COOKIES);
  webui_toolbar_view->GetLocationBar()->UpdateContentSettingsIcons();

  std::string cookies_blocked_name =
      l10n_util::GetStringUTF8(IDS_BLOCKED_ON_DEVICE_SITE_DATA_MESSAGE);
  content::WaitForAccessibilityTreeToContainNodeWithName(
      web_view->GetWebContents(), cookies_blocked_name);
  find_criteria.name = cookies_blocked_name;
  find_criteria.role = ax::mojom::Role::kButton;
  ui::AXPlatformNodeDelegate* cookies_node =
      content::FindAccessibilityNode(web_view->GetWebContents(), find_criteria);
  ASSERT_TRUE(cookies_node);
  EXPECT_EQ(ax::mojom::Role::kButton, cookies_node->GetData().role);
}

// TODO(crbug.com/539404715): Deflake and re-enable.
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewPixelBrowserTest,
                       DISABLED_CheckReloadButtonColor) {
  ui::TrackedElement* element = nullptr;
  WebUIToolbarWebView* webui_toolbar_view = nullptr;
  views::WebView* web_view = nullptr;
  ASSERT_NO_FATAL_FAILURE(SetUpWebUI(kReloadButtonElementId, &element,
                                     &webui_toolbar_view, &web_view,
                                     browser()));

  WebUIReloadControl* reload_control =
      static_cast<WebUIReloadControl*>(webui_toolbar_view->GetReloadControl());
  // Make sure reload icon is showing, which has a hole in the middle whose
  // pixel we'll check to see what the background color is.
  ASSERT_EQ(reload_control->mode_, ReloadControl::Mode::kReload);

  gfx::Rect control_rect = element->GetScreenBounds();
  gfx::Rect view_rect = webui_toolbar_view->GetBoundsInScreen();
  // Wait for the back and forward buttons to finish laying out, which should
  // push the reload button over by at least two buttons width.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    control_rect = element->GetScreenBounds();
    return (control_rect.x() - view_rect.x()) >
           2 * GetLayoutConstant(LayoutConstant::kToolbarButtonHeight);
  }));

  control_rect.Offset(-view_rect.OffsetFromOrigin());

  // Verify reload button background is transparent when not highlighted.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return GetCenterPixelColor(web_view, control_rect) == SK_ColorTRANSPARENT;
  }));

  // Show reload button context menu.
  webui_toolbar_view->GetReloadControl()->SetDevToolsStatus(true);
  webui_toolbar_view->HandleContextMenu(
      toolbar_ui_api::mojom::ContextMenuType::kReload, gfx::RectF(control_rect),
      ui::mojom::MenuSourceType::kMouse, /*show_menu_token=*/std::nullopt);

  // Verify reload button state updates.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(web_view->GetWebContents(),
                           base::StrCat({GetButtonAppJS(kReloadButtonSelector),
                                         ".state.isContextMenuVisible"}))
        .ExtractBool();
  }));

  // Verify reload button is now highlighted.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return GetCenterPixelColor(web_view, control_rect) != SK_ColorTRANSPARENT;
  }));

  // Close reload button context menu.
  reload_control->menu_runner_->Cancel();

  // Verify reload button background returns to transparent.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return GetCenterPixelColor(web_view, control_rect) == SK_ColorTRANSPARENT;
  }));
}

// TODO(crbug.com/539404715): Deflake and re-enable.
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewPixelBrowserTest,
                       DISABLED_CheckBackButtonColor) {
  ui::TrackedElement* element = nullptr;
  WebUIToolbarWebView* webui_toolbar_view = nullptr;
  views::WebView* web_view = nullptr;
  ASSERT_NO_FATAL_FAILURE(SetUpWebUI(kToolbarBackButtonElementId, &element,
                                     &webui_toolbar_view, &web_view,
                                     browser()));

  gfx::Rect control_rect = element->GetScreenBounds();
  gfx::Rect view_rect = webui_toolbar_view->GetBoundsInScreen();

  // Wait for the back button to finish laying out.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    control_rect = element->GetScreenBounds();
    return control_rect.width() >=
           GetLayoutConstant(LayoutConstant::kToolbarButtonHeight);
  }));

  control_rect.Offset(-view_rect.OffsetFromOrigin());

  // Sample a point in the background area (offset past the 6px leading margin).
  gfx::Rect background_probe_rect(control_rect.x() + 12, control_rect.y() + 5,
                                  1, 1);

  // Verify back button background is transparent when not highlighted.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return GetCenterPixelColor(web_view, background_probe_rect) ==
           SK_ColorTRANSPARENT;
  }));

  // Show back button context menu.
  webui_toolbar_view->HandleContextMenu(
      toolbar_ui_api::mojom::ContextMenuType::kBack, gfx::RectF(control_rect),
      ui::mojom::MenuSourceType::kMouse, /*show_menu_token=*/std::nullopt);

  // Verify back button state updates.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(web_view->GetWebContents(),
                           base::StrCat({GetButtonAppJS(kBackSelector),
                                         ".state.isContextMenuVisible"}))
        .ExtractBool();
  }));

  // Verify back button is now highlighted.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return GetCenterPixelColor(web_view, background_probe_rect) !=
           SK_ColorTRANSPARENT;
  }));

  // Close back button context menu.
  webui_toolbar_view->back_control_.menu_runner_->Cancel();

  // Verify back button background returns to transparent.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return GetCenterPixelColor(web_view, background_probe_rect) ==
           SK_ColorTRANSPARENT;
  }));
}

// TODO(crbug.com/539404715): Deflake and re-enable.
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewPixelBrowserTest,
                       DISABLED_CheckForwardButtonColor) {
  ui::TrackedElement* element = nullptr;
  WebUIToolbarWebView* webui_toolbar_view = nullptr;
  views::WebView* web_view = nullptr;
  ASSERT_NO_FATAL_FAILURE(SetUpWebUI(kToolbarForwardButtonElementId, &element,
                                     &webui_toolbar_view, &web_view,
                                     browser()));

  gfx::Rect control_rect = element->GetScreenBounds();
  gfx::Rect view_rect = webui_toolbar_view->GetBoundsInScreen();

  // Wait for the back button to finish laying out, which should
  // push the forward button over by at least one button width.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    control_rect = element->GetScreenBounds();
    return (control_rect.x() - view_rect.x()) >=
           GetLayoutConstant(LayoutConstant::kToolbarButtonHeight);
  }));

  control_rect.Offset(-view_rect.OffsetFromOrigin());

  // Sample a point in the background area (e.g. 5,5 from top-left).
  gfx::Rect background_probe_rect(control_rect.x() + 5, control_rect.y() + 5, 1,
                                  1);

  // Verify forward button background is transparent when not highlighted.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return GetCenterPixelColor(web_view, background_probe_rect) ==
           SK_ColorTRANSPARENT;
  }));

  // Show forward button context menu.
  webui_toolbar_view->HandleContextMenu(
      toolbar_ui_api::mojom::ContextMenuType::kForward,
      gfx::RectF(control_rect), ui::mojom::MenuSourceType::kMouse,
      /*show_menu_token=*/std::nullopt);

  // Verify forward button state updates.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(web_view->GetWebContents(),
                           base::StrCat({GetButtonAppJS(kForwardSelector),
                                         ".state.isContextMenuVisible"}))
        .ExtractBool();
  }));

  // Verify forward button is now highlighted.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return GetCenterPixelColor(web_view, background_probe_rect) !=
           SK_ColorTRANSPARENT;
  }));

  // Close forward button context menu.
  webui_toolbar_view->forward_control_.menu_runner_->Cancel();

  // Verify forward button background returns to transparent.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return GetCenterPixelColor(web_view, background_probe_rect) ==
           SK_ColorTRANSPARENT;
  }));
}

// TODO(crbug.com/539404715): Deflake and re-enable.
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewPixelBrowserTest,
                       DISABLED_CheckHomeButtonColor) {
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kShowHomeButton, true);

  ui::TrackedElement* element = nullptr;
  WebUIToolbarWebView* webui_toolbar_view = nullptr;
  views::WebView* web_view = nullptr;
  ASSERT_NO_FATAL_FAILURE(SetUpWebUI(kToolbarHomeButtonElementId, &element,
                                     &webui_toolbar_view, &web_view,
                                     browser()));

  WebUIHomeControl* home_control = &webui_toolbar_view->home_control_;

  gfx::Rect control_rect = element->GetScreenBounds();
  gfx::Rect view_rect = webui_toolbar_view->GetBoundsInScreen();
  // Wait for the back, forward, and reload to finish laying out, which should
  // push the home button over by at least three buttons width.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    control_rect = element->GetScreenBounds();
    return (control_rect.x() - view_rect.x()) >
           3 * GetLayoutConstant(LayoutConstant::kToolbarButtonHeight);
  }));

  control_rect.Offset(-view_rect.OffsetFromOrigin());

  // Sample a point in the background area (e.g. 5,5 from top-left).
  gfx::Rect background_probe_rect(control_rect.x() + 5, control_rect.y() + 5, 1,
                                  1);

  // Verify initial state is transparent.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return GetCenterPixelColor(web_view, background_probe_rect) ==
           SK_ColorTRANSPARENT;
  }));

  // Show context menu.
  webui_toolbar_view->HandleContextMenu(
      toolbar_ui_api::mojom::ContextMenuType::kHome, gfx::RectF(control_rect),
      ui::mojom::MenuSourceType::kMouse, /*show_menu_token=*/std::nullopt);

  // Verify background is highlighted (NOT transparent).
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return GetCenterPixelColor(web_view, background_probe_rect) !=
           SK_ColorTRANSPARENT;
  }));

  // Close context menu.
  home_control->menu_runner_->Cancel();

  // Verify home button background returns to transparent.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return GetCenterPixelColor(web_view, background_probe_rect) ==
           SK_ColorTRANSPARENT;
  }));
}

// TODO(crbug.com/539404715): Deflake and re-enable.
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewPixelBrowserTest,
                       DISABLED_CheckSplitTabsButtonColor) {
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kPinSplitTabButton,
                                                  true);

  ui::TrackedElement* element = nullptr;
  WebUIToolbarWebView* webui_toolbar_view = nullptr;
  views::WebView* web_view = nullptr;
  ASSERT_NO_FATAL_FAILURE(SetUpWebUI(kToolbarSplitTabsToolbarButtonElementId,
                                     &element, &webui_toolbar_view, &web_view,
                                     browser()));

  WebUISplitTabsControl* split_tabs_control =
      &webui_toolbar_view->split_tabs_control_;

  gfx::Rect control_rect = element->GetScreenBounds();
  gfx::Rect view_rect = webui_toolbar_view->GetBoundsInScreen();
  // Wait for the back, forward, and reload buttons to finish laying out, which
  // should push the split tabs button over by at least three buttons width.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    control_rect = element->GetScreenBounds();
    return (control_rect.x() - view_rect.x()) >
           3 * GetLayoutConstant(LayoutConstant::kToolbarButtonHeight);
  }));

  control_rect.Offset(-view_rect.OffsetFromOrigin());

  // Sample a point in the background area (e.g. 5,5 from top-left).
  gfx::Rect background_probe_rect(control_rect.x() + 5, control_rect.y() + 5, 1,
                                  1);

  // Verify initial state is transparent.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return GetCenterPixelColor(web_view, background_probe_rect) ==
           SK_ColorTRANSPARENT;
  }));

  // Show context menu.
  webui_toolbar_view->HandleContextMenu(
      toolbar_ui_api::mojom::ContextMenuType::kSplitTabsContext,
      gfx::RectF(control_rect), ui::mojom::MenuSourceType::kMouse,
      /*show_menu_token=*/std::nullopt);

  // Verify split tabs button state updates.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(web_view->GetWebContents(),
                           base::StrCat({GetButtonAppJS(kSplitTabsSelector),
                                         ".state.isContextMenuVisible"}))
        .ExtractBool();
  }));

  // Verify background is highlighted (NOT transparent).
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return GetCenterPixelColor(web_view, background_probe_rect) !=
           SK_ColorTRANSPARENT;
  }));

  // Close context menu.
  split_tabs_control->menu_runner_->Cancel();

  // Verify split tabs button background returns to transparent.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return GetCenterPixelColor(web_view, background_probe_rect) ==
           SK_ColorTRANSPARENT;
  }));
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewPixelBrowserTest,
                       BackForwardButtonsVisibility) {
  content::ScopedAccessibilityModeOverride mode_override(ui::kAXModeComplete);
  ui::TrackedElement* element = nullptr;
  WebUIToolbarWebView* webui_toolbar_view = nullptr;
  views::WebView* web_view = nullptr;
  ASSERT_NO_FATAL_FAILURE(SetUpWebUI(kWebUIToolbarElementIdentifier, &element,
                                     &webui_toolbar_view, &web_view,
                                     browser()));

  // Check initial state: Buttons should be visible but disabled.
  EXPECT_TRUE(WaitForButtonVisible(web_view->GetWebContents(), kBackSelector));
  EXPECT_EQ("true",
            content::EvalJs(web_view->GetWebContents(),
                            base::StrCat({GetButtonIconJS(kBackSelector),
                                          "?.disabled ? 'true' : 'false'"})));

  EXPECT_TRUE(
      WaitForButtonVisible(web_view->GetWebContents(), kForwardSelector));
  EXPECT_EQ("true",
            content::EvalJs(web_view->GetWebContents(),
                            base::StrCat({GetButtonIconJS(kForwardSelector),
                                          "?.disabled ? 'true' : 'false'"})));

  // Navigate to enable back button.
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL("chrome://version")));

  content::WaitForAccessibilityTreeToContainNodeWithName(
      web_view->GetWebContents(), "Back");

  EXPECT_TRUE(WaitForButtonVisible(web_view->GetWebContents(), kBackSelector));
  EXPECT_EQ("false",
            content::EvalJs(web_view->GetWebContents(),
                            base::StrCat({GetButtonIconJS(kBackSelector),
                                          "?.disabled ? 'true' : 'false'"})));

  // Forward button should be visible but disabled initially (no forward
  // history).
  EXPECT_TRUE(
      WaitForButtonVisible(web_view->GetWebContents(), kForwardSelector));
  EXPECT_EQ("true",
            content::EvalJs(web_view->GetWebContents(),
                            base::StrCat({GetButtonIconJS(kForwardSelector),
                                          "?.disabled ? 'true' : 'false'"})));

  // Go back to enable forward button.
  chrome::GoBack(browser(), ui::mojom::WindowOpenDisposition::kCurrentTab);

  content::WaitForAccessibilityTreeToContainNodeWithName(
      web_view->GetWebContents(), "Forward");

  // Check that forward is enabled and back is disabled.
  EXPECT_TRUE(
      WaitForButtonVisible(web_view->GetWebContents(), kForwardSelector));
  EXPECT_EQ("false",
            content::EvalJs(web_view->GetWebContents(),
                            base::StrCat({GetButtonIconJS(kForwardSelector),
                                          "?.disabled ? 'true' : 'false'"})));

  EXPECT_TRUE(WaitForButtonVisible(web_view->GetWebContents(), kBackSelector));
  EXPECT_EQ("true",
            content::EvalJs(web_view->GetWebContents(),
                            base::StrCat({GetButtonIconJS(kBackSelector),
                                          "?.disabled ? 'true' : 'false'"})));
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewPixelBrowserTest,
                       BackForwardButtonsNavigation) {
  ui::TrackedElement* element = nullptr;
  WebUIToolbarWebView* webui_toolbar_view = nullptr;
  views::WebView* web_view = nullptr;
  ASSERT_NO_FATAL_FAILURE(SetUpWebUI(kWebUIToolbarElementIdentifier, &element,
                                     &webui_toolbar_view, &web_view,
                                     browser()));
  PinButton(browser(), web_view, prefs::kShowForwardButton);

  const struct {
    const char* name;
    std::string back_script;
    std::string forward_script;
  } test_cases[] = {
      {"Mouse Click", DispatchPointerDownAndUp(kBackSelector),
       DispatchPointerDownAndUp(kForwardSelector)},
      {"Keyboard Click",
       DispatchEventScript(kBackSelector, "MouseEvent", "click", "detail: 0"),
       DispatchEventScript(kForwardSelector, "MouseEvent", "click",
                           "detail: 0")}};

  for (const auto& test_case : test_cases) {
    SCOPED_TRACE(test_case.name);
    // Create navigation history.
    GURL url1("chrome://version/");
    GURL url2("chrome://flags/");
    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url1));
    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url2));

    // Wait for the back button to be enabled.
    ASSERT_TRUE(
        WaitForButtonEnabled(web_view->GetWebContents(), kBackSelector));

    // Click Back.
    {
      content::TestNavigationObserver nav_observer(
          browser()->GetTabStripModel()->GetActiveWebContents());
      EXPECT_TRUE(
          content::ExecJs(web_view->GetWebContents(), test_case.back_script));
      nav_observer.Wait();
      EXPECT_EQ(url1, browser()
                          ->GetTabStripModel()
                          ->GetActiveWebContents()
                          ->GetLastCommittedURL());
    }

    // Wait for the forward button to be enabled.
    ASSERT_TRUE(
        WaitForButtonEnabled(web_view->GetWebContents(), kForwardSelector));

    // Click Forward.
    {
      content::TestNavigationObserver nav_observer(
          browser()->GetTabStripModel()->GetActiveWebContents());
      EXPECT_TRUE(content::ExecJs(web_view->GetWebContents(),
                                  test_case.forward_script));
      nav_observer.Wait();
      EXPECT_EQ(url2, browser()
                          ->GetTabStripModel()
                          ->GetActiveWebContents()
                          ->GetLastCommittedURL());
    }
  }
}

IN_PROC_BROWSER_TEST_F(
    WebUIToolbarWebViewPixelBrowserTest,
    BackForwardButtonsRecordUserActionsAndChainedNavigation) {
  ui::TrackedElement* element = nullptr;
  WebUIToolbarWebView* webui_toolbar_view = nullptr;
  views::WebView* web_view = nullptr;
  ASSERT_NO_FATAL_FAILURE(SetUpWebUI(kWebUIToolbarElementIdentifier, &element,
                                     &webui_toolbar_view, &web_view,
                                     browser()));
  PinButton(browser(), web_view, prefs::kShowForwardButton);

  const GURL url1 = embedded_test_server()->GetURL("/title1.html");
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url1));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url2));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url1));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url2));

  ChainedBackNavigationTracker* tracker =
      ChainedBackNavigationTracker::From(browser()->GetActiveTabInterface());
  ASSERT_TRUE(tracker);
  base::UserActionTester user_action_tester;
  EXPECT_FALSE(tracker->IsBackButtonChainedBackNavigationRecentlyPerformed());

  auto click_and_wait = [&](const std::string& selector,
                            const std::string& script,
                            const GURL& expected_url) {
    ASSERT_TRUE(WaitForButtonEnabled(web_view->GetWebContents(), selector));
    content::TestNavigationObserver nav_observer(
        browser()->GetTabStripModel()->GetActiveWebContents());
    EXPECT_TRUE(content::ExecJs(web_view->GetWebContents(), script));
    nav_observer.Wait();
    EXPECT_EQ(expected_url, browser()
                                ->GetTabStripModel()
                                ->GetActiveWebContents()
                                ->GetLastCommittedURL());
  };

  // Two Back clicks record Toolbar_BackButton_Clicked twice, but are below the
  // chained navigation threshold (3).
  click_and_wait(kBackSelector, DispatchPointerDownAndUp(kBackSelector), url1);
  click_and_wait(kBackSelector, DispatchPointerDownAndUp(kBackSelector), url2);
  EXPECT_EQ(2, user_action_tester.GetActionCount("Toolbar_BackButton_Clicked"));
  EXPECT_FALSE(tracker->IsBackButtonChainedBackNavigationRecentlyPerformed());

  // Forward does not record Toolbar_BackButton_Clicked, and completes the
  // 3-navigation chain for ChainedBackNavigationTracker.
  click_and_wait(kForwardSelector, DispatchPointerDownAndUp(kForwardSelector),
                 url1);
  EXPECT_EQ(2, user_action_tester.GetActionCount("Toolbar_BackButton_Clicked"));
  EXPECT_TRUE(tracker->IsBackButtonChainedBackNavigationRecentlyPerformed());
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewPixelBrowserTest,
                       BackForwardButtonsModifierClick) {
  ui::TrackedElement* element = nullptr;
  WebUIToolbarWebView* webui_toolbar_view = nullptr;
  views::WebView* web_view = nullptr;
  ASSERT_NO_FATAL_FAILURE(SetUpWebUI(kWebUIToolbarElementIdentifier, &element,
                                     &webui_toolbar_view, &web_view,
                                     browser()));
  PinButton(browser(), web_view, prefs::kShowForwardButton);

  // Create navigation history.
  GURL url1("chrome://version/");
  GURL url2("chrome://flags/");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url1));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url2));

  // Wait for the back button to be enabled.
  ASSERT_TRUE(WaitForButtonEnabled(web_view->GetWebContents(), kBackSelector));

  int initial_tab_count = browser()->GetTabStripModel()->count();

#if BUILDFLAG(IS_MAC)
  // Ctrl+Click Back button.
  // On Mac, Ctrl+Click opens a context menu and does not navigate.
  EXPECT_TRUE(content::ExecJs(
      web_view->GetWebContents(),
      DispatchPointerDownAndUp(kBackSelector, "mouse",
                               "detail: 1, button: 0, ctrlKey: true")));
  // DispatchPointerDownAndUp only sends pointerdown and pointerup.
  // Explicitly dispatch the contextmenu event to accurately simulate real-world
  // browser behavior on Mac, where a real Ctrl+LeftClick natively triggers both
  // pointerdown and contextmenu events.
  EXPECT_TRUE(content::ExecJs(
      web_view->GetWebContents(),
      DispatchPointerEvent("contextmenu", kBackSelector, "mouse",
                           "detail: 1, button: 0, ctrlKey: true")));

  auto* back_control = &webui_toolbar_view->back_control_;
  ASSERT_TRUE(back_control->menu_runner_);
  EXPECT_TRUE(back_control->menu_runner_->IsRunning());
  back_control->menu_runner_->Cancel();

  // Verify no new tab was opened.
  EXPECT_EQ(initial_tab_count, browser()->GetTabStripModel()->count());
  // Verify we didn't navigate away.
  EXPECT_EQ(url2, browser()
                      ->GetTabStripModel()
                      ->GetActiveWebContents()
                      ->GetLastCommittedURL());
#else
  // Ctrl+Click Back button (New Tab).
  content::TestNavigationObserver nav_observer(nullptr);
  nav_observer.StartWatchingNewWebContents();

  EXPECT_TRUE(content::ExecJs(
      web_view->GetWebContents(),
      DispatchPointerDownAndUp(kBackSelector, "mouse",
                               "detail: 1, button: 0, ctrlKey: true")));

  nav_observer.Wait();

  // Verify new tab was opened.
  EXPECT_EQ(initial_tab_count + 1, browser()->GetTabStripModel()->count());
  EXPECT_EQ(url1, nav_observer.last_navigation_url());

  // Switch back to the first tab.
  browser()->GetTabStripModel()->ActivateTabAt(0);
#endif  // BUILDFLAG(IS_MAC)

  // Navigate back to enable the forward button.
  {
    content::TestNavigationObserver back_nav_observer(
        browser()->GetTabStripModel()->GetActiveWebContents());
    chrome::GoBack(browser(), ui::mojom::WindowOpenDisposition::kCurrentTab);
    back_nav_observer.Wait();
  }

  // Wait for the forward button to be enabled.
  ASSERT_TRUE(
      WaitForButtonEnabled(web_view->GetWebContents(), kForwardSelector));

  // Shift+Click Forward button (New Window).
  ui_test_utils::BrowserCreatedObserver new_browser_observer;

  EXPECT_TRUE(content::ExecJs(
      web_view->GetWebContents(),
      DispatchPointerDownAndUp(kForwardSelector, "mouse",
                               "detail: 1, button: 0, shiftKey: true")));

  BrowserWindowInterface* new_browser = new_browser_observer.Wait();
  ASSERT_TRUE(new_browser);

  // Wait for the navigation in the new browser's active tab.
  content::WebContents* new_tab =
      new_browser->GetTabStripModel()->GetActiveWebContents();
  content::TestNavigationObserver observer(new_tab);
  if (new_tab->GetLastCommittedURL() != url2) {
    observer.WaitForNavigationFinished();
  }

  // Verify navigation happened in a new window/web contents.
  EXPECT_EQ(url2, new_tab->GetLastCommittedURL());
}

// Simulate pressing pointer down on the home button, up on the reload button.
// Either button, if clicked, triggers a navigation, but neither button should
// treat this as a click. Since this test moves the pointer horizontally and
// does so instantly, it should not trigger the long press logic.
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewPixelBrowserTest,
                       PointerDownOnOneUpOnAnother) {
  WebUIToolbarWebView* webui_toolbar_view = SetUpAndPinHomeButton(browser());
  views::WebView* web_view = webui_toolbar_view->GetWebViewForTesting();

  // Release the pointer over the button.
  NavigationCounter nav_observer(
      browser()->GetTabStripModel()->GetActiveWebContents());
  std::string script = base::StringPrintf(
      R"((() => {
          const home = %s;
          const home_button = %s;
          const home_rect = home_button.getBoundingClientRect();
          const home_x = home_rect.left + home_rect.width / 2;
          const home_y = home_rect.top + home_rect.height / 2;
          // The home button is where the down event occurs, so should be the
          // one with the usual mock pointer functions.
          %s

          const reload_button = %s;
          const reload_rect = reload_button.getBoundingClientRect();
          const reload_x = reload_rect.left + reload_rect.width / 2;
          const reload_y = reload_rect.top + reload_rect.height / 2;

          // Detect attempts to show a context menu, so can fail on them.
          // Fail if the method does not exist.
          if (!home.browserProxy_.toolbarUIHandler.showContextMenu) {
            throw "showContextMenu function missing";
          }
          home.unexpectedContextMenu = false;
          // This does catch any button trying to show a context menu, but that
          // should be fine. Can't replace onLongPress_(), because that is
          // bound and passed to the PressHandler.
          home.browserProxy_.toolbarUIHandler.showContextMenu = () => {
            home.unexpectedContextMenu = true;
          };

          // Down on the home button.
          home_button.dispatchEvent(new PointerEvent('pointerdown',
              {bubbles: true, cancelable: true, view: window,
                pointerType: 'mouse', detail: 1, button: 0,
                clientX: home_x, clientY: home_y}));

          // Move to the edge of the home button, and then to the center of the
          // reload button. Since the home button has capture, it will receive
          // all mouse events.
          home_button.dispatchEvent(new PointerEvent('pointermove',
              {bubbles: true, cancelable: true, view: window,
                pointerType: 'mouse',
                clientX: home_x + home_rect.width / 2 - 1, clientY: home_y}));
          home_button.dispatchEvent(new PointerEvent('pointermove',
              {bubbles: true, cancelable: true, view: window,
                pointerType: 'mouse',
                clientX: reload_x, clientY: reload_y}));

          // Up on the reload button, though event should be received by the
          // home button.
          home_button.dispatchEvent(new PointerEvent('pointerup',
              {bubbles: true, cancelable: true, view: window,
                pointerType: 'mouse', detail: 1, button: 0,
                clientX: reload_x, clientY: reload_y}));
      })();)",
      GetButtonAppJS(kHomeSelector), GetButtonIconJS(kHomeSelector),
      AddMockPointerCaptureFunctions("home_button").c_str(),
      GetButtonIconJS(kReloadButtonSelector));
  EXPECT_TRUE(content::ExecJs(web_view->GetWebContents(), script));

  // Wait two seconds before making sure nothing happened. Two seconds is 4
  // times the long press timeout, so its long enough that if the long press
  // timer were going to be triggered, it likely would be before the timeout
  // passes.
  base::RunLoop delay_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, delay_loop.QuitClosure(), base::Seconds(2));
  delay_loop.Run();

  nav_observer.WaitForNoNavigations();
  // Check for unexpected attempt to show context menu. Easier to check in
  // Javascript than to set up a C++ observer.
  EXPECT_EQ(content::EvalJs(web_view->GetWebContents(),
                            base::StringPrintf(
                                R"((() => {
                                  const home = %s;
                                  return home.unexpectedContextMenu;
                                })();)",
                                GetButtonAppJS(kHomeSelector))),
            false);
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewPixelBrowserTest,
                       CheckBatterySaverButtonShowHide) {
  if (!IsBatterySaverButtonSupported()) {
    GTEST_SKIP()
        << "The battery saver button is not supported on this platform.";
  }

  content::ScopedAccessibilityModeOverride mode_override(ui::kAXModeComplete);
  ui::TrackedElement* element = nullptr;
  WebUIToolbarWebView* webui_toolbar_view = nullptr;
  views::WebView* web_view = nullptr;
  ASSERT_NO_FATAL_FAILURE(SetUpWebUI(kWebUIToolbarElementIdentifier, &element,
                                     &webui_toolbar_view, &web_view,
                                     browser()));

  content::WebContents* webui_web_contents = web_view->GetWebContents();

  // 1. Verify initially hidden.
  EXPECT_FALSE(webui_toolbar_view->battery_saver_control_.IsVisible());
  EXPECT_FALSE(IsButtonVisible(webui_web_contents, kBatterySaverSelector));

  // 2. Enable Battery Saver.
  EnableBatterySaverButton(webui_web_contents);

  // 3. Verify it has become visible. EnableBatterySaverButton() already has
  // some checks for this, but this test also checks with the control directly.
  EXPECT_TRUE(webui_toolbar_view->battery_saver_control_.IsVisible());

  // Verify appropriate accessibility properties for battery saver button. Like
  // native, there's no description, since it would repeat the name.
  std::string expected_bsm_name =
      l10n_util::GetStringUTF8(IDS_BATTERY_SAVER_BUTTON_ACCNAME);
  content::WaitForAccessibilityTreeToContainNodeWithName(webui_web_contents,
                                                         expected_bsm_name);
  content::FindAccessibilityNodeCriteria find_criteria;
  find_criteria.name = expected_bsm_name;
  EXPECT_TRUE(base::test::RunUntil([&]() {
    ui::AXPlatformNodeDelegate* node =
        content::FindAccessibilityNode(webui_web_contents, find_criteria);
    return node && node->GetData().role == ax::mojom::Role::kButton &&
           node->GetData().GetStringAttribute(
               ax::mojom::StringAttribute::kName) == expected_bsm_name &&
           node->GetData()
               .GetStringAttribute(ax::mojom::StringAttribute::kDescription)
               .empty();
  }));

  // Now we can get the tracked element for the BSM button.
  ui::TrackedElement* bsm_element =
      BrowserElements::From(browser())->GetElement(
          kToolbarBatterySaverButtonElementId);
  ASSERT_TRUE(bsm_element);

  // 4. Show battery saver button bubble (context menu).
  views::NamedWidgetShownWaiter waiter(views::test::AnyWidgetTestPasskey{},
                                       BatterySaverBubbleView::kViewClassName);

  EXPECT_TRUE(content::ExecJs(
      webui_web_contents,
      base::StringPrintf("%s.click();",
                         GetButtonIconJS(kBatterySaverSelector).c_str())));

  views::Widget* bubble_widget = waiter.WaitIfNeededAndGet();
  ASSERT_TRUE(bubble_widget);

  // 5. Close bubble.
  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
  bubble_widget->Close();
  destroyed_waiter.Wait();

  // 6. Disable Battery Saver and verify it becomes hidden again.
  g_browser_process->local_state()->SetInteger(
      performance_manager::user_tuning::prefs::kBatterySaverModeState,
      static_cast<int>(performance_manager::user_tuning::prefs::
                           BatterySaverModeState::kDisabled));

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return !webui_toolbar_view->battery_saver_control_.IsVisible();
  }));
  EXPECT_TRUE(WaitForButtonHidden(webui_web_contents, kBatterySaverSelector));
}

#if BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewPixelBrowserTest,
                       BatterySaverButtonHiddenWhenManagedByOS) {
  ASSERT_TRUE(
      performance_manager::user_tuning::IsBatterySaverModeManagedByOS());

  ui::TrackedElement* element = nullptr;
  WebUIToolbarWebView* webui_toolbar_view = nullptr;
  views::WebView* web_view = nullptr;
  ASSERT_NO_FATAL_FAILURE(SetUpWebUI(kWebUIToolbarElementIdentifier, &element,
                                     &webui_toolbar_view, &web_view,
                                     browser()));

  // Enable OS-managed battery saver and wait for `BatterySaverModeManager` to
  // observe it.
  g_browser_process->local_state()->SetBoolean(ash::prefs::kPowerBatterySaver,
                                               /*value=*/true);
  ASSERT_TRUE(base::test::RunUntil([]() {
    return performance_manager::user_tuning::BatterySaverModeManager::
        GetInstance()
            ->IsBatterySaverActive();
  }));

  // Neither Views nor WebUI should show a toolbar battery saver button when
  // battery saver is managed by the OS.
  EXPECT_EQ(nullptr, GetToolbarView()->battery_saver_button());
  WebUIBatterySaverControl& battery_saver_control =
      webui_toolbar_view->battery_saver_control_for_testing();
  EXPECT_FALSE(battery_saver_control.IsVisible());
  EXPECT_FALSE(battery_saver_control.CreateState()->should_be_shown);
  EXPECT_EQ(nullptr, BrowserElements::From(browser())->GetElement(
                         kToolbarBatterySaverButtonElementId));
  EXPECT_EQ(false,
            content::EvalJs(
                web_view->GetWebContents(),
                content::JsReplace(
                    "!!document.querySelector('toolbar-app')?.shadowRoot?."
                    "querySelector($1)",
                    kBatterySaverSelector)));
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewPixelBrowserTest,
                       BatterySaverShowBubbleDoesNothingWhenManagedByOS) {
  ASSERT_TRUE(
      performance_manager::user_tuning::IsBatterySaverModeManagedByOS());

  ui::TrackedElement* element = nullptr;
  WebUIToolbarWebView* webui_toolbar_view = nullptr;
  views::WebView* web_view = nullptr;
  ASSERT_NO_FATAL_FAILURE(SetUpWebUI(kWebUIToolbarElementIdentifier, &element,
                                     &webui_toolbar_view, &web_view,
                                     browser()));

  // Attach `kToolbarBatterySaverButtonElementId` to a visible view so
  // `ShowBubble()` would reach `BatterySaverBubbleView::CreateBubble()` if the
  // OS-managed guard were missing.
  web_view->SetProperty(views::kElementIdentifierKey,
                        kToolbarBatterySaverButtonElementId);
  ASSERT_NE(nullptr, BrowserElements::From(browser())->GetElement(
                         kToolbarBatterySaverButtonElementId));

  WebUIBatterySaverControl& battery_saver_control =
      webui_toolbar_view->battery_saver_control_for_testing();
  battery_saver_control.ShowBubble();
  EXPECT_EQ(nullptr, battery_saver_control.bubble_for_testing());
}
#endif  // BUILDFLAG(IS_CHROMEOS)

class WebUIToolbarWebViewStabilityTest : public InProcessBrowserTest {
 public:
  WebUIToolbarWebViewStabilityTest() {
    // All features for Webium Production should be included here.
    feature_list_.InitWithFeaturesAndParameters(
        {{features::kInitialWebUI, {}},
         {features::kWebUIReloadButton,
          {
              {"WebUIReloadButtonMaxCrashRecoveryTimes",
               base::ToString(kNumMaxRecoveryTime)},
              {"WebUIReloadButtonCrashRecoverResetInterval",
               base::NumberToString(kRecoveryResetInterval.InSeconds()) + "s"},
              {"WebUIReloadButtonRestartUnresponsive", "true"},
              {"WebUIReloadButtonCrashRecoverRetryInterval",
               base::NumberToString(kRecoveryRetryInterval.InSeconds()) + "s"},
          }},
         {features::kSkipIPCChannelPausingForNonGuests, {}},
         {features::kWebUIInProcessResourceLoadingV2, {}}},
        {});
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    // Force the color mode to light to avoid flakiness.
    ThemeServiceFactory::GetForProfile(browser()->GetProfile())
        ->SetBrowserColorScheme(ThemeService::BrowserColorScheme::kLight);
  }

  WebUIToolbarWebView* GetWebUIToolbarWebView() {
    WebUIToolbarWebView* webui_toolbar_view = nullptr;
    if (!base::test::RunUntil([&]() {
          BrowserView* browser_view =
              BrowserView::GetBrowserViewForBrowser(browser());
          if (!browser_view) {
            return false;
          }
          ToolbarView* toolbar = browser_view->toolbar();
          if (!toolbar) {
            return false;
          }
          ToolbarButtonProvider* provider = toolbar;
          webui_toolbar_view = provider->GetWebUIToolbarViewForTesting();
          return webui_toolbar_view != nullptr;
        })) {
      return nullptr;
    }
    return webui_toolbar_view;
  }

  content::WebContents* GetWebContents(WebUIToolbarWebView* view) {
    return view->GetWebViewForTesting()
               ? view->GetWebViewForTesting()->GetWebContents()
               : nullptr;
  }

 protected:
  void KillRendererUntilReachingLimit(WebUIToolbarWebView* toolbar_view,
                                      content::WebContents* web_contents) {
    // Recover `kNumMaxRecoveryTime` times to hit the limit.
    for (int i = 0; i < kNumMaxRecoveryTime; ++i) {
      content::TestNavigationObserver navigation_observer(web_contents);
      content::NavigationHandleObserver navigation_handle_observer(
          web_contents, GURL(chrome::kChromeUIWebUIToolbarURL));
      content::RenderProcessHostWatcher crash_observer(
          web_contents,
          content::RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
      web_contents->GetPrimaryMainFrame()->GetProcess()->Shutdown(
          /*exit_code=*/1);
      crash_observer.Wait();
      ASSERT_TRUE(web_contents->IsCrashed());
      navigation_observer.Wait();
      ASSERT_TRUE(navigation_observer.last_navigation_succeeded());
      ASSERT_EQ(navigation_observer.last_navigation_url(),
                GURL(chrome::kChromeUIWebUIToolbarURL));
      ASSERT_TRUE(navigation_handle_observer.has_committed());
      ASSERT_FALSE(navigation_handle_observer.is_renderer_initiated());
      ASSERT_EQ(navigation_handle_observer.reload_type(),
                content::ReloadType::NORMAL);

      // The `WebContents` should be reused and not crashed.
      ASSERT_EQ(GetWebContents(toolbar_view), web_contents);
      ASSERT_FALSE(web_contents->IsCrashed());
      ASSERT_EQ(web_contents->GetLastCommittedURL(),
                GURL(chrome::kChromeUIWebUIToolbarURL));
    }
  }

  void KillRendererUntilExceedingLimit(WebUIToolbarWebView* toolbar_view,
                                       content::WebContents* web_contents) {
    KillRendererUntilReachingLimit(toolbar_view, web_contents);

    // Wait for the last crash, there will be no recover.
    content::RenderProcessHostWatcher crash_observer(
        web_contents,
        content::RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
    web_contents->GetPrimaryMainFrame()->GetProcess()->Shutdown(1);
    crash_observer.Wait();

    // Verify that the WebContents should remain the same and be crashed.
    // We post a task and wait for it to run to ensure any potential recovery
    // task (which would have been posted before this) has had a chance to run.
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();

    ASSERT_EQ(GetWebContents(toolbar_view), web_contents);
    ASSERT_TRUE(web_contents->IsCrashed());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewStabilityTest,
                       ShutdownBrowserBeforeInit) {
  base::SimpleTestTickClock clock;
  WebUIToolbarWebView* toolbar_view = GetWebUIToolbarWebView();
  base::ScopedClosureRunner reset_clock =
      toolbar_view->SetTickClockForTesting(&clock);

  auto* web_contents = GetWebContents(toolbar_view);
  content::TestNavigationObserver observer(web_contents);
  // Sets the browser window interface on the web content to simulate a
  // browser shutdown.
  webui::SetBrowserWindowInterface(web_contents, nullptr);

  // Force a reload of the web content by killing it.
  KillRendererUntilExceedingLimit(toolbar_view, web_contents);
  clock.Advance(base::Seconds(1) + kRecoveryRetryInterval);

  observer.WaitForNavigationFinished();
  // Succeeded, but not really. Browser should be shutting down at this point
  // so we just have to make sure it doesn't crash.
  ASSERT_TRUE(observer.last_navigation_succeeded());
}

#if BUILDFLAG(IS_MAC)
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewStabilityTest,
                       SetsMacDelegateOptions) {
  WebUIToolbarWebView* toolbar_view = GetWebUIToolbarWebView();
  ASSERT_TRUE(toolbar_view);
  ChromeRenderWidgetHostViewMacDelegateOptions expected =
      ChromeRenderWidgetHostViewMacDelegateOptions::BrowserUIDefaults();
  expected.refuse_becoming_key_view = true;
  EXPECT_EQ(expected, ChromeRenderWidgetHostViewMacDelegateOptions::Get(
                          GetWebContents(toolbar_view)));
}
#endif  // BUILDFLAG(IS_MAC)

class WebUIToolbarWebViewStabilityAboutBlankTest
    : public WebUIToolbarWebViewStabilityTest,
      public testing::WithParamInterface<bool> {
 public:
  WebUIToolbarWebViewStabilityAboutBlankTest() {
    if (AllowAboutBlank()) {
      param_feature_list_.InitAndEnableFeature(features::kDebugTopChromeWebUI);
    } else {
      param_feature_list_.InitAndDisableFeature(features::kDebugTopChromeWebUI);
    }
  }

 protected:
  bool AllowAboutBlank() { return GetParam(); }

 private:
  base::test::ScopedFeatureList param_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         WebUIToolbarWebViewStabilityAboutBlankTest,
                         testing::Bool());

// Make sure we can navigate to about:blank if and only if debugging is enabled.
IN_PROC_BROWSER_TEST_P(WebUIToolbarWebViewStabilityAboutBlankTest,
                       NavigateToAboutBlank) {
  WebUIToolbarWebView* toolbar_view = GetWebUIToolbarWebView();
  ASSERT_TRUE(toolbar_view);
  content::WebContents* web_contents = GetWebContents(toolbar_view);
  ASSERT_TRUE(web_contents);

  content::TestNavigationObserver observer(web_contents);
  // Navigate to about:blank
  web_contents->GetController().LoadURL(
      GURL("about:blank"), content::Referrer(), ui::PAGE_TRANSITION_TYPED,
      std::string());
  observer.Wait();

  EXPECT_EQ(observer.last_navigation_succeeded(), AllowAboutBlank());
  if (AllowAboutBlank()) {
    EXPECT_EQ(web_contents->GetLastCommittedURL(), GURL("about:blank"));
  } else {
    EXPECT_NE(web_contents->GetLastCommittedURL(), GURL("about:blank"));
  }
}

class SyncNavigationObserver : public content::WebContentsObserver {
 public:
  SyncNavigationObserver(content::WebContents* web_contents, const GURL& url)
      : content::WebContentsObserver(web_contents), url_(url) {}

  void ReadyToCommitNavigation(
      content::NavigationHandle* navigation_handle) override {
    if (navigation_handle->GetURL() == url_) {
      waiter_helper_.OnEvent();
      rfh_ = navigation_handle->GetRenderFrameHost();
    }
  }

  content::RenderFrameHost* WaitForReadyToCommit() {
    if (waiter_helper_.Wait()) {
      content::RenderFrameHost* rfh = rfh_;
      rfh_ = nullptr;
      return rfh;
    } else {
      return nullptr;
    }
  }

 private:
  GURL url_;
  content::WaiterHelper waiter_helper_;
  raw_ptr<content::RenderFrameHost> rfh_;
};

class WebUIToolbarWebViewRaceTest : public InProcessBrowserTest {
 public:
  WebUIToolbarWebViewRaceTest() {
    feature_list_.InitWithFeatures(
        {features::kInitialWebUI, features::kWebUIReloadButton,
         features::kWebUIInProcessResourceLoadingV2,
         features::kSkipIPCChannelPausingForNonGuests},
        {});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Regression test for crbug.com/478033216. Tests that an attempt to bind to
// `TrackedElementHandler` while the window is being closed does not cause a
// crash.
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewRaceTest,
                       BindInterfaceAfterCloseRace) {
  // 1. Setup: Create a new browser window.
  BrowserWindowInterface* new_browser = CreateBrowser(browser()->GetProfile());
  ui_test_utils::WaitForBrowserSetLastActive(new_browser);

  WebUIToolbarWebView* toolbar_view = ::GetWebUIToolbarWebView(new_browser);
  ASSERT_TRUE(toolbar_view);
  content::WebContents* webui_contents =
      toolbar_view->GetWebViewForTesting()->GetWebContents();
  ASSERT_TRUE(webui_contents);

  // Wait for the initial toolbar navigation to finish committing so
  // `WebUIToolbarUI::Init()` has registered `TrackedElementHandlerConfig` on
  // `webui_contents`.
  ASSERT_TRUE(content::WaitForLoadStop(webui_contents));

  GURL toolbar_url(chrome::kChromeUIWebUIToolbarURL);

  // Use our custom observer which captures the RFH of the pending navigation.
  SyncNavigationObserver observer(webui_contents, toolbar_url);

  // This will leave us post-commit and waiting for the renderer to ack.
  webui_contents->GetController().Reload(content::ReloadType::NORMAL,
                                         /*check_for_repost=*/false);

  // Because this is a synchronous navigation, it will already have reached
  // ReadyToCommit which gives us access to the pending RFH. There is no real
  // wait here and the `RunLoop` never runs again, ensuring that the real bind
  // coming from the renderer does not arrive before our bind below.
  content::RenderFrameHostWrapper rfh(observer.WaitForReadyToCommit());
  ASSERT_TRUE(rfh);

  // Initiate browser closure. This synchronously calls
  // Browser::OnWindowClosing() which nulls the BrowserWindowInterface reference
  // and posts SynchronouslyDestroyBrowser.
  ui_test_utils::BrowserDestroyedObserver destroyed_observer(new_browser);
  new_browser->GetWindow()->Close();

  // Ensure that the reference has become null already.
  ASSERT_FALSE(webui::GetBrowserWindowInterface(webui_contents));

  // Bind the interface manually. This will happen before the renderer has a
  // chance to do so. This mimics the Mojo request from the renderer arriving
  // after the BWI is nulled but BEFORE the browser is destroyed.
  mojo::PendingRemote<tracked_element::mojom::TrackedElementHandler> remote;
  auto handler =
      ui::TrackedElementHandlerDocumentSingleton::GetOrCreate(rfh.get());
  ASSERT_TRUE(handler);
  handler->BindInterface(remote.InitWithNewPipeAndPassReceiver());

  // 4. Wait for the browser to close. This will run the message loop,
  // processing the destruction task.
  destroyed_observer.Wait();
}

class WebUIToolbarLifecycleBrowserTest : public InProcessBrowserTest {
 public:
  WebUIToolbarLifecycleBrowserTest() = default;
  ~WebUIToolbarLifecycleBrowserTest() override = default;

 protected:
  void SetUpFeatureList(
      bool prewarm,
      std::optional<bool> prewarm_pre_navigate = std::nullopt) {
    std::vector<base::test::FeatureRefAndParams> enabled_features;
    std::vector<base::test::FeatureRef> disabled_features;

    // Base features
    enabled_features.push_back(
        {features::kWebUIInProcessResourceLoadingV2, {}});
    enabled_features.push_back(
        {features::kSkipIPCChannelPausingForNonGuests, {}});

    enabled_features.push_back({features::kInitialWebUI, {}});
    enabled_features.push_back({features::kWebUIAvatarButton, {}});
    enabled_features.push_back({features::kWebUIBackForwardButton, {}});
    enabled_features.push_back(
        {features::kWebUIReloadButton,
         {{"WebUIReloadButtonPrewarmWebUI", prewarm ? "true" : "false"},
          {"WebUIReloadButtonPrewarmWebUIPreNavigate",
           prewarm_pre_navigate.value_or(prewarm) ? "true" : "false"}}});

    // Disable standard PreloadTopChromeWebUI for the default window to prevent
    // startup crashes.
    disabled_features.push_back(features::kPreloadTopChromeWebUI);

    feature_list_.InitWithFeaturesAndParameters(enabled_features,
                                                disabled_features);
  }

  void WaitForButtonControlsAndVerify(WebUIToolbarWebView* webui_toolbar) {
    ASSERT_TRUE(base::test::RunUntil([&]() {
      if (features::IsWebUIReloadButtonEnabled()) {
        auto* reload_button =
            static_cast<WebUIReloadControl*>(webui_toolbar->GetReloadControl());
        if (!reload_button || !reload_button->is_initialized()) {
          return false;
        }
        // Make sure that the button is available with ElementTracker API.
        if (!ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
                kReloadButtonElementId)) {
          return false;
        }
      }
      if (features::IsWebUIAvatarButtonEnabled()) {
        auto* avatar_button = static_cast<WebUIAvatarToolbarButton*>(
            webui_toolbar->GetAvatarToolbarButtonInterface());
        if (!avatar_button || !avatar_button->is_initialized()) {
          return false;
        }
        // Make sure that the button is available with ElementTracker API...
        // ... if we're on a platform that's showing it.
        if (AvatarToolbarButtonInterface::CanShowForProfile(
                browser()->GetProfile())) {
          if (!ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
                  kToolbarAvatarButtonElementId)) {
            return false;
          }
        }
      }
      return true;
    }));

    auto* avatar_control = static_cast<WebUIAvatarToolbarButton*>(
        webui_toolbar->GetAvatarToolbarButtonInterface());
    EXPECT_TRUE(avatar_control->is_initialized());
  }

  class TestBrowserElements : public BrowserElements {
   public:
    explicit TestBrowserElements(BrowserWindowInterface& browser,
                                 ui::ElementContext context)
        : BrowserElements(browser), context_(context) {}
    ui::ElementContext GetContext() override { return context_; }
    const char* GetSafeCastableClassName() const override {
      return "TestBrowserElements";
    }
    bool CheckImplementationHierarchy(
        SafeCastTargetIdentifier id) const override {
      return false;
    }

   private:
    ui::ElementContext context_;
  };

  struct LifecycleTestSetup {
    explicit LifecycleTestSetup(BrowserWindowInterface* browser) {
      profile = browser->GetProfile();
      EXPECT_CALL(mock_browser, GetProfile())
          .WillRepeatedly(testing::Return(profile));
      EXPECT_CALL(testing::Const(mock_browser), GetProfile())
          .WillRepeatedly(testing::Return(profile));
      EXPECT_CALL(mock_browser, GetUnownedUserDataHost())
          .WillRepeatedly(testing::ReturnRef(user_data_host));
      EXPECT_CALL(mock_browser, GetFeatures())
          .WillRepeatedly(testing::ReturnRef(browser->GetFeatures()));

      browser_elements = std::make_unique<TestBrowserElements>(
          mock_browser, BrowserElements::From(browser)->GetContext());
    }

    raw_ptr<Profile> profile;
    testing::NiceMock<MockBrowserWindowInterface> mock_browser;
    ui::UnownedUserDataHost user_data_host;
    std::unique_ptr<TestBrowserElements> browser_elements;
  };

  // Creates a standalone `WebUIToolbarWebView` and signals that its WebUI
  // dependencies are ready, as `ToolbarView::Init()` does in production.
  std::unique_ptr<WebUIToolbarWebView> CreateInitializedToolbarView(
      LifecycleTestSetup& setup) {
    auto toolbar_view = std::make_unique<WebUIToolbarWebView>(
        &setup.mock_browser, chrome::BrowserCommandController::From(browser()),
        /*location_bar=*/nullptr, /*pane=*/nullptr);
    toolbar_view->ToolbarInitialized();
    return toolbar_view;
  }

 protected:
  base::test::ScopedFeatureList feature_list_;
};

// A controller subclass engineered specifically to verify synchronous-only
// state propagation on startup.
//
// By overriding `BindInterface()` for `ToolbarUIService` and event forwarders
// across `OnToolbarStateChanged()` to drop connections and block
// broadcasts, this class isolates the TypeScript renderer in
// `ToolbarAppElement` entirely from asynchronous Mojo updates. Any successful
// DOM state verification performed under this controller factory guarantees
// that initial rendering relied strictly on synchronously delivered
// startup data via `loadTimeData` or `SetWebUIProperty` without requiring
// asynchronous IPC roundtrips or post-hoc message loop recovery.
class SyncOnlyWebUIToolbarUI : public WebUIToolbarUI {
 public:
  explicit SyncOnlyWebUIToolbarUI(content::WebUI* web_ui)
      : WebUIToolbarUI(web_ui) {}
  ~SyncOnlyWebUIToolbarUI() override = default;

  // Severs the initial Mojo interface binding upon request. Leaving the
  // `receiver` param unbound guarantees that `ToolbarUIService` cannot
  // establish direct remote channels or dispatch asynchronous initial state
  // updates to the TypeScript frontend.
  void BindInterface(
      mojo::PendingReceiver<toolbar_ui_api::mojom::ToolbarUIService> receiver)
      override {
    // Intentionally left empty to drop receiver and quarantine asynchronous
    // state broadcasts.
  }

  // Blocks C++ event forwarding to prevent secondary broadcasts from altering
  // test evaluation states.
  void OnToolbarStateChanged(
      const toolbar_ui_api::mojom::ToolbarState& state) override {
    // Block C++ forwarding updates.
  }
};

// Factory responsible for instantiating `SyncOnlyWebUIToolbarUI` when tests
// navigate to `chrome://webui-toolbar.top-chrome/`, enabling strict
// verification of synchronous startup data transport.
class SyncOnlyWebUIToolbarControllerFactory
    : public content::WebUIControllerFactory {
 public:
  SyncOnlyWebUIToolbarControllerFactory() = default;
  ~SyncOnlyWebUIToolbarControllerFactory() override = default;

  // Instantiates `SyncOnlyWebUIToolbarUI` exclusively for WebUI toolbar
  // destinations.
  std::unique_ptr<content::WebUIController> CreateWebUIControllerForURL(
      content::WebUI* web_ui,
      const GURL& url) override {
    if (url.SchemeIs(content::kChromeUIScheme) &&
        url.host() == chrome::kChromeUIWebUIToolbarHost) {
      return std::make_unique<SyncOnlyWebUIToolbarUI>(web_ui);
    }
    return nullptr;
  }

  content::WebUI::TypeID GetWebUIType(content::BrowserContext* browser_context,
                                      const GURL& url) override {
    if (url.SchemeIs(content::kChromeUIScheme) &&
        url.host() == chrome::kChromeUIWebUIToolbarHost) {
      return reinterpret_cast<content::WebUI::TypeID>(1);
    }
    return content::WebUI::kNoWebUI;
  }

  bool UseWebUIForURL(content::BrowserContext* browser_context,
                      const GURL& url) override {
    return url.SchemeIs(content::kChromeUIScheme) &&
           url.host() == chrome::kChromeUIWebUIToolbarHost;
  }
};

class WebUIToolbarPrewarmSandboxBrowserTest
    : public WebUIToolbarLifecycleBrowserTest {
 public:
  WebUIToolbarPrewarmSandboxBrowserTest() {
    SetUpFeatureList(/*prewarm=*/true);
  }
};

IN_PROC_BROWSER_TEST_F(WebUIToolbarPrewarmSandboxBrowserTest,
                       SandboxInitialization) {
  LifecycleTestSetup setup(browser());

  content::TestNavigationObserver observer(
      (GURL(chrome::kChromeUIWebUIToolbarURL)));
  observer.StartWatchingNewWebContents();

  // Trigger prewarming.
  auto manager = std::make_unique<InitialWebUIManager>(&setup.mock_browser);

  // Wait for the prewarmed WebContents to finish navigation in the background.
  observer.Wait();

  content::WebContents* background_contents =
      manager->GetToolbarContentsForTesting();
  ASSERT_TRUE(background_contents);

  // Assert against immutable point-of-initialization boot snapshot to confirm
  // fallback defaults.
  AssertToolbarSyncState(background_contents,
                         /*expected_initialized_sync=*/true,
                         /*expected_snapshot_back_enabled=*/false,
                         /*expected_back_enabled=*/false);
}

// Verifies that a toolbar prewarmed before its window exists takes the home
// button and touch layout from the profile pref and the touch mode.
IN_PROC_BROWSER_TEST_F(WebUIToolbarPrewarmSandboxBrowserTest,
                       InitialStateReadsHomeButtonPrefAndTouchUi) {
  // Both default to false, the values prewarming used to hardcode.
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kShowHomeButton, true);
  ui::TouchUiController::TouchUiScoperForTesting touch_ui(true);
  LifecycleTestSetup setup(browser());

  content::TestNavigationObserver observer(
      (GURL(chrome::kChromeUIWebUIToolbarURL)));
  observer.StartWatchingNewWebContents();
  auto manager = std::make_unique<InitialWebUIManager>(&setup.mock_browser);
  observer.Wait();

  content::WebContents* contents = manager->GetToolbarContentsForTesting();
  ASSERT_TRUE(contents);
  std::optional<base::DictValue> dict = base::JSONReader::ReadDict(
      content::EvalJs(contents, "chrome.getVariableValue('initialState')")
          .ExtractString(),
      base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  ASSERT_TRUE(dict.has_value());
  EXPECT_THAT(dict->FindBool("isFallbackPrewarming"), testing::Optional(true));
  EXPECT_THAT(dict->FindBool("homeButtonShouldBeShown"),
              testing::Optional(true));
  EXPECT_THAT(dict->FindBool("touchUi"), testing::Optional(true));
  // No window has sent state yet, so this comes from the initial state.
  EXPECT_EQ(true,
            content::EvalJs(contents,
                            "document.querySelector('toolbar-app').shadowRoot."
                            "querySelector('#reload').touchUi"));
}

// Waits for a navigation to `target_url` and records whether it was an Initial
// WebUI navigation.
class InitialWebUINavigationObserver : public content::TestNavigationObserver {
 public:
  explicit InitialWebUINavigationObserver(const GURL& target_url)
      : TestNavigationObserver(target_url) {}
  InitialWebUINavigationObserver(content::WebContents* web_contents,
                                 const GURL& target_url)
      : TestNavigationObserver(target_url) {
    RegisterAsObserver(web_contents);
  }

  std::optional<bool> is_initial_webui_navigation() const {
    return is_initial_webui_navigation_;
  }

 protected:
  void NavigationOfInterestDidFinish(
      content::NavigationHandle* navigation_handle) override {
    is_initial_webui_navigation_ =
        navigation_handle->IsInitialWebUINavigation();
  }

 private:
  std::optional<bool> is_initial_webui_navigation_;
};

class WebUIToolbarLifecyclePrewarmedBrowserTest
    : public WebUIToolbarLifecycleBrowserTest {
 public:
  WebUIToolbarLifecyclePrewarmedBrowserTest() {
    SetUpFeatureList(/*prewarm=*/true);
  }
};

class WebUIToolbarLifecycleRendererOnlyPrewarmedBrowserTest
    : public WebUIToolbarLifecycleBrowserTest {
 public:
  WebUIToolbarLifecycleRendererOnlyPrewarmedBrowserTest() {
    SetUpFeatureList(/*prewarm=*/true, /*prewarm_pre_navigate=*/false);
  }

  void SetUpOnMainThread() override {
    WebUIToolbarLifecycleBrowserTest::SetUpOnMainThread();
    factory_registration_ =
        std::make_unique<content::ScopedWebUIControllerFactoryRegistration>(
            &factory_);
  }

 private:
  SyncOnlyWebUIToolbarControllerFactory factory_;
  std::unique_ptr<content::ScopedWebUIControllerFactoryRegistration>
      factory_registration_;
};

class WebUIToolbarLifecycleNonPrewarmedBrowserTest
    : public WebUIToolbarLifecycleBrowserTest {
 public:
  WebUIToolbarLifecycleNonPrewarmedBrowserTest() {
    SetUpFeatureList(/*prewarm=*/false);
  }
};

IN_PROC_BROWSER_TEST_F(WebUIToolbarLifecyclePrewarmedBrowserTest,
                       EarlyLoadRace) {
  LifecycleTestSetup setup(browser());

  content::TestNavigationObserver observer(
      (GURL(chrome::kChromeUIWebUIToolbarURL)));
  observer.StartWatchingNewWebContents();

  auto manager = std::make_unique<InitialWebUIManager>(&setup.mock_browser);
  observer.Wait();

  auto toolbar_view = CreateInitializedToolbarView(setup);

  auto widget = std::make_unique<views::Widget>();
  views::Widget::InitParams widget_params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_WINDOW);
  widget_params.context = browser()->GetWindow()->GetNativeWindow();
  widget_params.bounds = gfx::Rect(0, 0, 100, 100);
  widget->Init(std::move(widget_params));

  WebUIToolbarWebView* webui_toolbar = toolbar_view.get();

  widget->GetContentsView()->AddChildView(std::move(toolbar_view));

  WaitForButtonControlsAndVerify(webui_toolbar);

  widget->CloseNow();
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarLifecyclePrewarmedBrowserTest,
                       StandardLoad) {
  LifecycleTestSetup setup(browser());

  InitialWebUINavigationObserver observer(
      (GURL(chrome::kChromeUIWebUIToolbarURL)));
  observer.StartWatchingNewWebContents();

  auto manager = std::make_unique<InitialWebUIManager>(&setup.mock_browser);

  auto toolbar_view = CreateInitializedToolbarView(setup);

  auto widget = std::make_unique<views::Widget>();
  views::Widget::InitParams widget_params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_WINDOW);
  widget_params.context = browser()->GetWindow()->GetNativeWindow();
  widget_params.bounds = gfx::Rect(0, 0, 100, 100);
  widget->Init(std::move(widget_params));

  WebUIToolbarWebView* webui_toolbar = toolbar_view.get();

  widget->GetContentsView()->AddChildView(std::move(toolbar_view));

  observer.Wait();
  EXPECT_EQ(true, observer.is_initial_webui_navigation());

  WaitForButtonControlsAndVerify(webui_toolbar);

  widget->CloseNow();
}

// Verifies that upon adopting a prewarmed background `WebContents` across
// `AddChildView()` into a live window containing active history where
// `can_go_back` is true, `ToolbarUIService` cleanly updates controls from
// sandbox fallback defaults of false right to correct active window values of
// true.
IN_PROC_BROWSER_TEST_F(WebUIToolbarLifecyclePrewarmedBrowserTest,
                       SynchronousInitialization) {
  LifecycleTestSetup setup(browser());

  content::TestNavigationObserver observer(
      (GURL(chrome::kChromeUIWebUIToolbarURL)));
  observer.StartWatchingNewWebContents();

  // Trigger prewarming.
  auto manager = std::make_unique<InitialWebUIManager>(&setup.mock_browser);

  // Wait for the prewarmed WebContents to finish navigation in the background.
  observer.Wait();

  // Prior to attaching the prewarmed WebContents, set up the browser
  // profile/window with active history, so `can_go_back` == true.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL("chrome://about")));
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL("chrome://version")));

  // Create the view and set the back button state to enabled.
  auto toolbar_view = CreateInitializedToolbarView(setup);
  toolbar_view->SetBackForwardEnabled(IDC_BACK, true);

  auto widget = std::make_unique<views::Widget>();
  views::Widget::InitParams widget_params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_WINDOW);
  widget_params.context = browser()->GetWindow()->GetNativeWindow();
  widget_params.bounds = gfx::Rect(0, 0, 100, 100);
  widget->Init(std::move(widget_params));

  WebUIToolbarWebView* webui_toolbar = toolbar_view.get();
  widget->GetContentsView()->AddChildView(std::move(toolbar_view));

  // Verify that it loads successfully without crashing.
  WaitForButtonControlsAndVerify(webui_toolbar);

  content::WebContents* toolbar_contents =
      webui_toolbar->GetWebViewForTesting()->GetWebContents();

  // Assert against the point-of-initialization snapshot and live DOM after
  // adoption.
  AssertToolbarSyncState(toolbar_contents,
                         /*expected_initialized_sync=*/true,
                         /*expected_snapshot_back_enabled=*/false,
                         /*expected_back_enabled=*/true);

  widget->CloseNow();
}

// Verifies that in renderer-only prewarming, view construction across
// `WebUIToolbarWebView` initiates navigation and synchronously populates active
// window controls strictly via startup transport under severed Mojo conditions.
IN_PROC_BROWSER_TEST_F(WebUIToolbarLifecycleRendererOnlyPrewarmedBrowserTest,
                       SynchronousInitialization) {
  LifecycleTestSetup setup(browser());
  auto manager = std::make_unique<InitialWebUIManager>(&setup.mock_browser);

  // Accumulate history across Tab 0 prior to view construction.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL("chrome://about")));
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL("chrome://version")));

  auto toolbar_view = CreateInitializedToolbarView(setup);
  toolbar_view->SetBackForwardEnabled(IDC_BACK, true);

  auto widget = std::make_unique<views::Widget>();
  views::Widget::InitParams widget_params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_WINDOW);
  widget_params.context = browser()->GetWindow()->GetNativeWindow();
  widget_params.bounds = gfx::Rect(0, 0, 100, 100);
  widget->Init(std::move(widget_params));

  WebUIToolbarWebView* webui_toolbar = toolbar_view.get();
  widget->GetContentsView()->AddChildView(std::move(toolbar_view));

  WaitForButtonControlsAndVerify(webui_toolbar);
  content::WebContents* toolbar_contents =
      webui_toolbar->GetWebViewForTesting()->GetWebContents();

  // Under `SyncOnlyWebUIToolbarUI` quarantine, passing snapshot back button
  // checks guarantees 100% synchronous delivery upon boot.
  AssertToolbarSyncState(toolbar_contents,
                         /*expected_initialized_sync=*/true,
                         /*expected_snapshot_back_enabled=*/true,
                         /*expected_back_enabled=*/true);

  widget->CloseNow();
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarLifecycleNonPrewarmedBrowserTest,
                       DynamicLoad) {
  LifecycleTestSetup setup(browser());

  auto manager = std::make_unique<InitialWebUIManager>(&setup.mock_browser);

  auto toolbar_view = CreateInitializedToolbarView(setup);

  auto widget = std::make_unique<views::Widget>();
  views::Widget::InitParams widget_params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_WINDOW);
  widget_params.context = browser()->GetWindow()->GetNativeWindow();
  widget_params.bounds = gfx::Rect(0, 0, 100, 100);
  widget->Init(std::move(widget_params));

  WebUIToolbarWebView* webui_toolbar = toolbar_view.get();

  InitialWebUINavigationObserver non_prewarm_observer(
      webui_toolbar->web_contents(), GURL(chrome::kChromeUIWebUIToolbarURL));

  widget->GetContentsView()->AddChildView(std::move(toolbar_view));

  non_prewarm_observer.Wait();
  EXPECT_EQ(true, non_prewarm_observer.is_initial_webui_navigation());

  WaitForButtonControlsAndVerify(webui_toolbar);

  widget->CloseNow();
}

class WebUIToolbarLifecyclePrewarmedDeferredBrowserTest
    : public WebUIToolbarLifecycleBrowserTest {
 public:
  WebUIToolbarLifecyclePrewarmedDeferredBrowserTest() = default;
  ~WebUIToolbarLifecyclePrewarmedDeferredBrowserTest() override = default;

 protected:
  void SetUp() override {
    std::vector<base::test::FeatureRefAndParams> enabled_features;
    std::vector<base::test::FeatureRef> disabled_features;

    // Base features
    enabled_features.push_back(
        {features::kWebUIInProcessResourceLoadingV2, {}});
    enabled_features.push_back(
        {features::kSkipIPCChannelPausingForNonGuests, {}});

    enabled_features.push_back({features::kInitialWebUI, {}});
    enabled_features.push_back({features::kWebUIAvatarButton, {}});
    enabled_features.push_back(
        {features::kWebUIReloadButton,
         {{"WebUIReloadButtonPrewarmWebUI", "true"},
          {"WebUIReloadButtonPrewarmWebUIPreNavigate", "false"}}});

    // Disable standard PreloadTopChromeWebUI for the default window to prevent
    // startup crashes.
    disabled_features.push_back(features::kPreloadTopChromeWebUI);

    feature_list_.InitWithFeaturesAndParameters(enabled_features,
                                                disabled_features);
    WebUIToolbarLifecycleBrowserTest::SetUp();
  }
};

IN_PROC_BROWSER_TEST_F(WebUIToolbarLifecyclePrewarmedDeferredBrowserTest,
                       DeferredLoad) {
  LifecycleTestSetup setup(browser());

  // Set up navigation observer for the toolbar WebUI.
  content::TestNavigationObserver observer(
      (GURL(chrome::kChromeUIWebUIToolbarURL)));
  observer.StartWatchingNewWebContents();

  // Create the InitialWebUIManager.
  auto manager = std::make_unique<InitialWebUIManager>(&setup.mock_browser);

  // Verify that the prewarmed WebContents exists but has NOT started
  // navigation.
  content::WebContents* prewarmed_contents =
      manager->GetToolbarContentsForTesting();
  ASSERT_TRUE(prewarmed_contents);
  EXPECT_FALSE(prewarmed_contents->IsLoading());
  content::NavigationEntry* entry =
      prewarmed_contents->GetController().GetLastCommittedEntry();
  ASSERT_TRUE(entry);
  EXPECT_TRUE(entry->IsInitialEntry());
  EXPECT_EQ(entry->GetURL(), GURL());

  // Construct the WebUIToolbarWebView. It should consume the prewarmed
  // contents.
  auto toolbar_view = CreateInitializedToolbarView(setup);
  auto* webview_ptr = toolbar_view.get();

  // Add it to a widget. This should trigger the deferred navigation.
  auto widget = std::make_unique<views::Widget>();
  views::Widget::InitParams widget_params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_WINDOW);
  widget_params.context = browser()->GetWindow()->GetNativeWindow();
  widget_params.bounds = gfx::Rect(0, 0, 100, 100);
  widget->Init(std::move(widget_params));
  widget->GetContentsView()->AddChildView(std::move(toolbar_view));

  auto* web_ui = webview_ptr->GetWebUIToolbarUIForTesting();
  ASSERT_TRUE(web_ui);
  EXPECT_FALSE(web_ui->is_initialized());

  // Wait for the deferred navigation to complete.
  observer.Wait();
  EXPECT_TRUE(observer.last_navigation_succeeded());

  widget->CloseNow();
}

// Verify that the crash is recovered by reloading the page until it hits the
// limit set in `WebUIReloadButtonMaxCrashRecoveryTimes`, after that it will
// remain crashed.
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewStabilityTest,
                       CrashRecovery_CrashLimit) {
  WebUIToolbarWebView* toolbar_view = GetWebUIToolbarWebView();
  ASSERT_TRUE(toolbar_view);

  auto* web_contents = GetWebContents(toolbar_view);
  ASSERT_TRUE(web_contents);

  KillRendererUntilExceedingLimit(toolbar_view, web_contents);
}

// Verify that the crash is recovered after the retry interval even after it
// hits the limit set in `WebUIReloadButtonMaxCrashRecoveryTimes`.
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewStabilityTest,
                       CrashRecovery_CrashRetry) {
  base::SimpleTestTickClock clock_;
  WebUIToolbarWebView* toolbar_view = GetWebUIToolbarWebView();
  ASSERT_TRUE(toolbar_view);
  base::ScopedClosureRunner reset_clock =
      toolbar_view->SetTickClockForTesting(&clock_);

  auto* web_contents = GetWebContents(toolbar_view);
  ASSERT_TRUE(web_contents);

  KillRendererUntilExceedingLimit(toolbar_view, web_contents);

  // Verify that the renderer is recovered after `kRecoveryRetryInterval` when
  // the recover limit is reached.
  clock_.Advance(base::Seconds(1) + kRecoveryRetryInterval);
  {
    content::TestNavigationObserver navigation_observer(web_contents);
    content::NavigationHandleObserver navigation_handle_observer(
        web_contents, GURL(chrome::kChromeUIWebUIToolbarURL));

    ASSERT_TRUE(web_contents->IsCrashed());
    navigation_observer.Wait();
    ASSERT_TRUE(navigation_observer.last_navigation_succeeded());
    ASSERT_EQ(navigation_observer.last_navigation_url(),
              GURL(chrome::kChromeUIWebUIToolbarURL));
    ASSERT_TRUE(navigation_handle_observer.has_committed());
    ASSERT_FALSE(navigation_handle_observer.is_renderer_initiated());
    ASSERT_EQ(navigation_handle_observer.reload_type(),
              content::ReloadType::NORMAL);

    // The `WebContents` should be reused and not crashed.
    ASSERT_EQ(GetWebContents(toolbar_view), web_contents);
    ASSERT_FALSE(web_contents->IsCrashed());
    ASSERT_EQ(web_contents->GetLastCommittedURL(),
              GURL(chrome::kChromeUIWebUIToolbarURL));
  }
}

// Verify that the crash recovery count resets if the interval between crashes
// exceeds the `WebUIReloadButtonCrashRecoverResetInterval`.
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewStabilityTest,
                       CrashRecovery_ResetInterval) {
  base::SimpleTestTickClock clock_;
  WebUIToolbarWebView* toolbar_view = GetWebUIToolbarWebView();
  ASSERT_TRUE(toolbar_view);
  base::ScopedClosureRunner reset_clock =
      toolbar_view->SetTickClockForTesting(&clock_);

  auto* web_contents = GetWebContents(toolbar_view);
  ASSERT_TRUE(web_contents);

  KillRendererUntilReachingLimit(toolbar_view, web_contents);

  clock_.Advance(base::Seconds(1) + kRecoveryResetInterval);

  // A next crash should now be recovered because the interval has passed and
  // the crash count should have been reset.
  {
    content::TestNavigationObserver navigation_observer(web_contents);
    content::RenderProcessHostWatcher crash_observer(
        web_contents,
        content::RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
    web_contents->GetPrimaryMainFrame()->GetProcess()->Shutdown(
        /*exit_code=*/1);
    crash_observer.Wait();
    ASSERT_TRUE(web_contents->IsCrashed());
    navigation_observer.Wait();
    ASSERT_TRUE(navigation_observer.last_navigation_succeeded());
    ASSERT_EQ(navigation_observer.last_navigation_url(),
              GURL(chrome::kChromeUIWebUIToolbarURL));
  }

  // The `WebContents` should be recovered and not crashed.
  ASSERT_EQ(GetWebContents(toolbar_view), web_contents);
  ASSERT_FALSE(web_contents->IsCrashed());
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewStabilityTest,
                       RestartOnUnresponsive) {
  WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView();
  ASSERT_TRUE(webui_toolbar_view);
  content::WebContents* web_contents = GetWebContents(webui_toolbar_view);
  ASSERT_TRUE(web_contents);

  // Wait for the WebView to finish composition and load.
  content::WaitForCopyableViewInWebContents(web_contents);
  content::RenderWidgetHostView* view = web_contents->GetRenderWidgetHostView();
  content::RenderWidgetHost* rwh = view->GetRenderWidgetHost();
  content::RenderProcessHost* rph = rwh->GetProcess();

  // Watch for process exit.
  content::RenderProcessHostWatcher crash_observer(
      rph, content::RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);

  // Watch for reload.
  content::TestNavigationObserver nav_observer(web_contents);

  // Trigger unresponsiveness.
  web_contents->GetDelegate()->RendererUnresponsive(web_contents, rwh,
                                                    base::DoNothing());

  // Wait for crash.
  crash_observer.Wait();

  // Wait for reload.
  nav_observer.Wait();

  EXPECT_TRUE(nav_observer.last_navigation_succeeded());
  EXPECT_FALSE(web_contents->IsCrashed());
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewStabilityTest,
                       CrashDuringBrowserClose) {
  WebUIToolbarWebView* toolbar_view = GetWebUIToolbarWebView();
  ASSERT_TRUE(toolbar_view);
  content::WebContents* web_contents = GetWebContents(toolbar_view);
  ASSERT_TRUE(web_contents);

  // Add a beforeunload handler to the active tab to pause the close process.
  ASSERT_TRUE(
      content::ExecJs(browser()->GetTabStripModel()->GetActiveWebContents(),
                      "window.addEventListener('beforeunload', "
                      "function(event) { event.returnValue = 'Foo'; });"));
  content::PrepContentsForBeforeUnloadTest(
      browser()->GetTabStripModel()->GetActiveWebContents());

  // Close the window. This should trigger the beforeunload dialog and set the
  // browser into the "attempting to close" state.
  browser()->GetWindow()->Close();

  // Verify the browser is attempting to close.
  EXPECT_TRUE(browser()->capabilities()->IsAttemptingToCloseBrowser());

  // Watch for reload.
  content::NavigationHandleObserver nav_observer(
      web_contents, GURL(chrome::kChromeUIWebUIToolbarURL));

  // Crash the WebUI renderer.
  content::RenderProcessHost* process =
      web_contents->GetPrimaryMainFrame()->GetProcess();
  content::RenderProcessHostWatcher crash_observer(
      process, content::RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
  process->Shutdown(1);
  crash_observer.Wait();

  // Run the loop to ensure any posted recovery tasks would have started.
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();

  // Verify that the WebContents is still crashed and no reload happened.
  EXPECT_TRUE(web_contents->IsCrashed());
  EXPECT_FALSE(nav_observer.has_committed());

  // Cleanup: Accept the beforeunload dialog to allow the browser to close.
  ui_test_utils::WaitForAppModalDialog();
  content::WebContents* active_web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  content::JavaScriptDialogManager* dialog_manager =
      BrowserWebContentsDelegate::From(browser())->GetJavaScriptDialogManager(
          active_web_contents);
  ui_test_utils::BrowserDestroyedObserver observer(browser());
  dialog_manager->HandleJavaScriptDialog(active_web_contents, /*accept=*/true,
                                         /*prompt_override=*/nullptr);
  observer.Wait();
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewStabilityTest,
                       NoRedundantNavigationOnReparenting) {
  // 1. Setup: Create the view.
  auto webui_toolbar_view = std::make_unique<WebUIToolbarWebView>(
      browser(), chrome::BrowserCommandController::From(browser()),
      /*location_bar=*/nullptr, /*pane=*/nullptr);

  content::WebContents* web_contents =
      webui_toolbar_view->GetWebViewForTesting()->GetWebContents();
  NavigationCounter nav_observer(web_contents);

  // Helper to create a test widget.
  auto create_widget = [&]() {
    auto widget = std::make_unique<views::Widget>();
    views::Widget::InitParams params(
        views::Widget::InitParams::CLIENT_OWNS_WIDGET,
        views::Widget::InitParams::TYPE_WINDOW);
    params.context = browser()->GetWindow()->GetNativeWindow();
    params.bounds = gfx::Rect(0, 0, 100, 100);
    widget->Init(std::move(params));
    return widget;
  };

  // 2. Initial Add: Triggers kUninitialized -> kPending.
  auto widget1 = create_widget();
  WebUIToolbarWebView* view_ptr =
      widget1->GetContentsView()->AddChildView(std::move(webui_toolbar_view));
  EXPECT_EQ(nav_observer.navigation_count(), 1u);
  EXPECT_TRUE(view_ptr->IsPendingForTesting());

  // 3. Simulate reparenting: Move to widget2 while in kPending state.
  // RemoveChildViewT returns a unique_ptr to safely move the view.
  auto moved_view = widget1->GetContentsView()->RemoveChildViewT(view_ptr);

  auto widget2 = create_widget();
  widget2->GetContentsView()->AddChildView(std::move(moved_view));

  // 4. Verification: The navigation count must still be 1.
  EXPECT_EQ(nav_observer.navigation_count(), 1u);

  widget2->CloseNow();
  widget1->CloseNow();
}

// Regression test for crbug.com/599073043: same-document navigations and
// navigation start keep the live document initialized, while committing a
// cross-document reload resets to `kPending` so the new document's
// `OnPageInitialized()` does not hit a duplicate CHECK.
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewStabilityTest,
                       ReloadResetsInitializationStateOnCommit) {
  WebUIToolbarWebView* toolbar_view = GetWebUIToolbarWebView();
  ASSERT_TRUE(toolbar_view);
  content::WebContents* web_contents = GetWebContents(toolbar_view);
  ASSERT_TRUE(web_contents);

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !toolbar_view->IsPendingForTesting(); }));
  WebUIToolbarUI* initial_ui = toolbar_view->GetWebUIToolbarUIForTesting();
  ASSERT_TRUE(initial_ui);

  // A same-document navigation must leave initialization state unchanged.
  content::TestNavigationObserver same_doc_nav(web_contents);
  web_contents->GetController().LoadURL(
      GURL(std::string(chrome::kChromeUIWebUIToolbarURL) + "#fragment"),
      content::Referrer(), ui::PAGE_TRANSITION_AUTO_TOPLEVEL, std::string());
  same_doc_nav.WaitForNavigationFinished();
  EXPECT_TRUE(same_doc_nav.last_navigation_succeeded());
  EXPECT_EQ(toolbar_view->GetWebUIToolbarUIForTesting(), initial_ui);
  EXPECT_FALSE(toolbar_view->IsPendingForTesting());

  // Cross-document reload must not reset at navigation start, and must reset on
  // commit so the reloaded document re-initializes cleanly.
  content::TestNavigationObserver nav_observer(web_contents);
  web_contents->GetController().Reload(content::ReloadType::NORMAL, false);
  EXPECT_FALSE(toolbar_view->IsPendingForTesting());
  nav_observer.WaitForNavigationFinished();
  EXPECT_TRUE(nav_observer.last_navigation_succeeded());
  EXPECT_TRUE(toolbar_view->IsPendingForTesting());
  EXPECT_NE(toolbar_view->GetWebUIToolbarUIForTesting(), initial_ui);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !toolbar_view->IsPendingForTesting(); }));
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewStabilityTest,
                       CrashRecoveryResetsInitializationState) {
  WebUIToolbarWebView* toolbar_view = GetWebUIToolbarWebView();
  ASSERT_TRUE(toolbar_view);
  content::WebContents* web_contents = GetWebContents(toolbar_view);
  ASSERT_TRUE(web_contents);

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !toolbar_view->IsPendingForTesting(); }));

  content::TestNavigationObserver navigation_observer(web_contents);
  content::RenderProcessHostWatcher crash_observer(
      web_contents, content::RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
  web_contents->GetPrimaryMainFrame()->GetProcess()->Shutdown(/*exit_code=*/1);
  crash_observer.Wait();

  EXPECT_TRUE(toolbar_view->IsPendingForTesting());

  navigation_observer.Wait();
  ASSERT_TRUE(navigation_observer.last_navigation_succeeded());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !toolbar_view->IsPendingForTesting(); }));
}

class WebUIToolbarWebViewBrowserTest : public WebUIToolbarWebViewTestBase {
 public:
  using WebUIToolbarWebViewTestBase::WebUIToolbarWebViewTestBase;

  // Sets the window width, forces a layout, and waits for toolbar-app
  // Javascript object to be sized to match the toolbar width. Returns false on
  // failure. Note that setting the width is best-effort. The underlying APIs
  // may limit the size range the width will actually be set so. If this
  // happens, the method will succeed, but the window may not actually end up
  // exactly the requested width.
  //
  // In addition to resizing the window, this method is useful to test that the
  // HTML app toolbar is resized as expected when window size changes.
  [[nodiscard]] bool SetWindowWidth(int width) {
    // Size window.
    gfx::Rect bounds = browser()->GetWindow()->GetBounds();
    bounds.set_width(width);
    browser()->GetWindow()->SetBounds(bounds);

    // Force layout, so can get toolbar width, which is less than window width.
    views::test::RunScheduledLayout(
        BrowserView::GetBrowserViewForBrowser(browser()));

    // Wait until toolbar-app element has been sized appropriately.
    return base::test::RunUntil([&]() {
      return content::EvalJs(GetWebUIWebContents(),
                             content::JsReplace(R"(
          (async () => {
            // Wait for an animation frame. This yields control to control,
            // allowing the next layout to occur. Without this, it's possible
            // to starve the Javascript thread on the Javascript code coverage
            // bots, resulting on the layout that triggers the ResizeObserver
            // never occurring, and the RunUntil() in this method timing out.
            await new Promise(resolve => requestAnimationFrame(resolve));
            const app = document.querySelector('toolbar-app');
            return (app && Math.round(app.getBoundingClientRect().width) == $1);
          })();)",
                                                GetToolbarView()->width()))
          .ExtractBool();
    });
  }
};

class WebUIAppMenuBrowserTest : public WebUIToolbarWebViewBrowserTest {
 public:
  WebUIAppMenuBrowserTest()
      : WebUIToolbarWebViewBrowserTest(
            {features::kInitialWebUI, features::kWebUIReloadButton,
             features::kWebUISplitTabsButton, features::kWebUIHomeButton,
             features::kWebUIExtensionsContainer,
             features::kSkipIPCChannelPausingForNonGuests,
             features::kWebUIInProcessResourceLoadingV2,
             features::kWebUIAppMenuButton},
            {}) {}
};

// Basic test for the WebUI App Menu state.
IN_PROC_BROWSER_TEST_F(WebUIAppMenuBrowserTest, AppMenuState) {
  WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView(browser());
  ASSERT_TRUE(webui_toolbar_view);
  const auto& state = webui_toolbar_view->GetState().app_menu_control_state;
  ASSERT_TRUE(state);
  EXPECT_EQ(state->severity, toolbar_ui_api::mojom::AppMenuSeverity::kNone);
  EXPECT_FALSE(state->accessibility_text.empty());
  EXPECT_FALSE(state->tooltip.empty());
}

// Test that accessibility text matches label text when severity is not none,
// aligning with native Views behavior.
IN_PROC_BROWSER_TEST_F(WebUIAppMenuBrowserTest, AppMenuStateWithSeverity) {
  WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView(browser());
  ASSERT_TRUE(webui_toolbar_view);
  webui_toolbar_view->GetAppMenuControl()->SetTypeAndSeverity(
      {AppMenuIconController::IconType::kGlobalError,
       AppMenuIconController::Severity::kLow});
  const auto state = webui_toolbar_view->GetAppMenuControl()->GetState();
  ASSERT_TRUE(state);
  EXPECT_EQ(state->severity, toolbar_ui_api::mojom::AppMenuSeverity::kLow);
  ASSERT_TRUE(state->label_text.has_value());
  EXPECT_EQ(state->accessibility_text, *state->label_text);
}

// Verifies the bidirectional state synchronization between the WebUI app menu
// button and the native menu controller via Mojo. This ensures the WebUI button
// correctly reflects whether the native menu is currently open or closed.
//
// TODO(crbug.com/539483663): Deflake and re-enable.
IN_PROC_BROWSER_TEST_F(WebUIAppMenuBrowserTest,
                       DISABLED_CheckAppMenuShowingStateSync) {
  ui::TrackedElement* element = nullptr;
  WebUIToolbarWebView* webui_toolbar_view = nullptr;
  views::WebView* web_view = nullptr;
  ASSERT_NO_FATAL_FAILURE(SetUpWebUI(kToolbarAppMenuButtonElementId, &element,
                                     &webui_toolbar_view, &web_view,
                                     browser()));

  content::WebContents* web_contents = web_view->GetWebContents();

  // Initially NOT showing.
  EXPECT_EQ("false", content::EvalJs(
                         web_contents,
                         base::StrCat({GetButtonIconJS(kAppMenuButtonSelector),
                                       "?.hasAttribute('is-menu-open') ? "
                                       "'true' : 'false'"})));

  // Trigger the menu.
  EXPECT_TRUE(content::ExecJs(
      web_contents,
      DispatchPointerEvent("pointerdown", kAppMenuButtonSelector)));

  // Wait for Mojo to signal 'showing'.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(
               web_contents,
               base::StrCat({GetButtonIconJS(kAppMenuButtonSelector),
                             "?.hasAttribute('is-menu-open')"}))
        .ExtractBool();
  }));

  // Close the menu.
  webui_toolbar_view->GetAppMenuControl()->CloseMenu();

  // Wait for Mojo to signal 'not showing'.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return !content::EvalJs(
                web_contents,
                base::StrCat({GetButtonIconJS(kAppMenuButtonSelector),
                              "?.hasAttribute('is-menu-open')"}))
                .ExtractBool();
  }));
}

IN_PROC_BROWSER_TEST_F(WebUIAppMenuBrowserTest, CheckAppMenuFocusSync) {
  ui::TrackedElement* element = nullptr;
  WebUIToolbarWebView* webui_toolbar_view = nullptr;
  views::WebView* web_view = nullptr;
  ASSERT_NO_FATAL_FAILURE(SetUpWebUI(kToolbarAppMenuButtonElementId, &element,
                                     &webui_toolbar_view, &web_view,
                                     browser()));
  ASSERT_TRUE(webui_toolbar_view);
  ASSERT_TRUE(web_view);

  content::WebContents* web_contents = web_view->GetWebContents();
  AppMenuControl* app_menu_control = webui_toolbar_view->GetAppMenuControl();
  ASSERT_TRUE(app_menu_control);

  // 1. Initial state: not focused.
  EXPECT_FALSE(app_menu_control->HasFocus());

  // 2. Test C++ -> WebUI focus propagation.
  app_menu_control->Focus(
      BrowserView::GetBrowserViewForBrowser(browser())->toolbar());

  // Wait for the WebUI button to gain focus.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    // JavaScript to check if the deeply nested button element inside the WebUI
    // components has focus.
    static constexpr char kCheckFocusScript[] = R"(
      (() => {
        let activeEl = document.activeElement;
        if (activeEl?.tagName !== 'TOOLBAR-APP') return false;
        activeEl = activeEl.shadowRoot?.activeElement;
        if (activeEl?.tagName !== 'APP-MENU-BUTTON') return false;
        activeEl = activeEl.shadowRoot?.activeElement;
        if (activeEl?.tagName !== 'TOOLBAR-CHIP-BUTTON') return false;
        activeEl = activeEl.shadowRoot?.activeElement;
        return activeEl?.tagName === 'BUTTON';
      })()
    )";
    return content::EvalJs(web_contents, kCheckFocusScript).ExtractBool();
  }));

  // Wait for C++ to receive the focus change.
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return app_menu_control->HasFocus(); }));

  // 3. Test WebUI -> C++ blur propagation.
  // Blur the deep active element.
  // JavaScript to find the deeply nested active element within the WebUI
  // components and blur it.
  static constexpr char kBlurScript[] = R"(
    (() => {
      let activeEl = document.activeElement;
      while (activeEl?.shadowRoot?.activeElement) {
        activeEl = activeEl.shadowRoot.activeElement;
      }
      if (activeEl) {
        activeEl.blur();
        return true;
      }
      return false;
    })()
  )";
  EXPECT_TRUE(content::EvalJs(web_contents, kBlurScript).ExtractBool());

  // Wait for C++ to receive the blur change.
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return !app_menu_control->HasFocus(); }));

  // 4. Test C++ WebView blur immediately clears AppMenu focus state and ignores
  // stale focus-in notifications while blurred.
  app_menu_control->Focus(
      BrowserView::GetBrowserViewForBrowser(browser())->toolbar());
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return app_menu_control->HasFocus(); }));

  web_view->GetFocusManager()->ClearFocus();
  EXPECT_FALSE(web_view->HasFocus());
  EXPECT_FALSE(app_menu_control->HasFocus());

  webui_toolbar_view->OnAppMenuFocusChanged(true);
  EXPECT_FALSE(app_menu_control->HasFocus());
}

// The command behind Alt+F and Alt+E shows the app menu as opened from the
// keyboard, like the Views `AppMenuButton`.
IN_PROC_BROWSER_TEST_F(WebUIAppMenuBrowserTest,
                       ShowAppMenuCommandShowsMnemonics) {
  if (!views::MenuConfig::instance().use_mnemonics) {
    GTEST_SKIP() << "Mnemonics are not enabled on this platform";
  }

  ui::TrackedElement* element = nullptr;
  WebUIToolbarWebView* webui_toolbar_view = nullptr;
  views::WebView* web_view = nullptr;
  ASSERT_NO_FATAL_FAILURE(SetUpWebUI(kToolbarAppMenuButtonElementId, &element,
                                     &webui_toolbar_view, &web_view,
                                     browser()));
  ASSERT_TRUE(webui_toolbar_view);
  AppMenuControl* app_menu_control = webui_toolbar_view->GetAppMenuControl();
  ASSERT_TRUE(app_menu_control);

  ASSERT_TRUE(chrome::ExecuteCommand(browser(), IDC_SHOW_APP_MENU));
  ASSERT_TRUE(app_menu_control->IsMenuShowing());
  views::MenuItemView* root_menu_item =
      app_menu_control->GetRootMenuItemViewForTesting();
  ASSERT_TRUE(root_menu_item);
  EXPECT_TRUE(root_menu_item->ShouldShowMnemonics());

  views::MenuController* menu_controller = root_menu_item->GetMenuController();
  ASSERT_TRUE(menu_controller);
  views::MenuItemView* selected = menu_controller->GetSelectedMenuItem();
  ASSERT_TRUE(selected);
  if (views::PlatformStyle::kAutoSelectFirstMenuItemFromKeyboard) {
    // A menu opened from the keyboard selects its first item.
    EXPECT_EQ(selected->GetParentMenuItem(), root_menu_item);
  } else {
    EXPECT_EQ(selected, root_menu_item);
  }

  app_menu_control->CloseMenu();
}

// WebUIAppMenuButtonStateTest is disabled on ChromeOS because update and global
// error badging on the app menu icon is not supported on that platform (they
// are instead handled by the system tray).
#if !BUILDFLAG(IS_CHROMEOS)
class MockGlobalError : public GlobalError {
 public:
  explicit MockGlobalError(GlobalError::Severity severity)
      : severity_(severity) {}
  Severity GetSeverity() override { return severity_; }
  bool HasMenuItem() override { return true; }
  int MenuItemCommandID() override { return 12345; }
  std::u16string MenuItemLabel() override { return u"Mock Error"; }
  void ExecuteMenuItem(BrowserWindowInterface* browser) override {}
  bool HasBubbleView() override { return false; }
  bool HasShownBubbleView() override { return false; }
  void ShowBubbleView(BrowserWindowInterface* browser) override {}
  GlobalErrorBubbleViewBase* GetBubbleView() override { return nullptr; }

 private:
  GlobalError::Severity severity_;
};

struct AppMenuStateTestParam {
  const char* test_name;
  AppMenuIconController::IconType type;
  AppMenuIconController::Severity severity;
  int expected_tooltip_id;
};

// Parameterized test suite to verify the visual and data parity of the WebUI
// app menu button across various system states (e.g., pending updates, global
// errors).
class WebUIAppMenuButtonStateTest
    : public WebUIAppMenuBrowserTest,
      public testing::WithParamInterface<AppMenuStateTestParam> {};

// Verifies that the WebUI app menu button correctly reflects the system state
// by triggering official notification pathways (UpgradeDetector and
// GlobalErrorService). It checks both the underlying Mojo state and the final
// HTML/CSS representation in the WebUI.
IN_PROC_BROWSER_TEST_P(WebUIAppMenuButtonStateTest, VerifyState) {
  const auto& param = GetParam();
  ui::TrackedElement* element = nullptr;
  WebUIToolbarWebView* webui_toolbar_view = nullptr;
  views::WebView* web_view = nullptr;
  ASSERT_NO_FATAL_FAILURE(SetUpWebUI(kToolbarAppMenuButtonElementId, &element,
                                     &webui_toolbar_view, &web_view,
                                     browser()));

  content::WebContents* web_contents = web_view->GetWebContents();

  // Simulate the state using official notification paths.
  if (param.type == AppMenuIconController::IconType::kUpgradeNotification) {
    UpgradeDetector::GetInstance()->set_upgrade_notification_stage_for_testing(
        static_cast<UpgradeDetector::UpgradeNotificationAnnoyanceLevel>(
            param.severity));
    UpgradeDetector::GetInstance()->NotifyUpgradeForTesting();
  } else if (param.type == AppMenuIconController::IconType::kGlobalError) {
    GlobalError::Severity severity = GlobalError::SEVERITY_LOW;
    switch (param.severity) {
      case AppMenuIconController::Severity::kMedium:
        severity = GlobalError::SEVERITY_MEDIUM;
        break;
      case AppMenuIconController::Severity::kHigh:
        severity = GlobalError::SEVERITY_HIGH;
        break;
      default:
        break;
    }
    auto error = std::make_unique<MockGlobalError>(severity);
    GlobalErrorServiceFactory::GetForProfile(browser()->GetProfile())
        ->AddGlobalError(std::move(error));
  }

  // Wait for the WebUI to update and verify.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    // Check state property directly.
    if (content::EvalJs(web_contents, GetAppMenuPropertyJS(".state.iconType"))
            .ExtractInt() != static_cast<int>(param.type)) {
      return false;
    }
    if (content::EvalJs(web_contents, GetAppMenuPropertyJS(".state.severity"))
            .ExtractInt() != static_cast<int>(param.severity)) {
      return false;
    }

    // Check label text in state.
    std::u16string expected_label =
        AppMenuIconController::GetIconLabel(param.type, param.severity);
    std::string actual_label =
        content::EvalJs(web_contents,
                        GetAppMenuPropertyJS(".state.labelText || ''"))
            .ExtractString();
    if (base::UTF8ToUTF16(actual_label) != expected_label) {
      return false;
    }

    // Also verify some UI elements to be sure.
    const std::string icon_button_js = GetButtonIconJS(kAppMenuButtonSelector);
    std::string expected_tooltip =
        l10n_util::GetStringUTF8(param.expected_tooltip_id);
    std::string actual_tooltip =
        content::EvalJs(web_contents,
                        base::StrCat({icon_button_js,
                                      "?.shadowRoot?.querySelector('button')?."
                                      "getAttribute('title') || ",
                                      icon_button_js, "?.title || ''"}))
            .ExtractString();
    if (actual_tooltip != expected_tooltip) {
      return false;
    }

    // Check severity class on the internal icon button.
    bool expect_has_severity =
        param.severity != AppMenuIconController::Severity::kNone;
    if (content::EvalJs(
            web_contents,
            base::StringPrintf("%s.classList.contains('has-severity')",
                               icon_button_js.c_str()))
            .ExtractBool() != expect_has_severity) {
      return false;
    }

    // Check accessibility text (aria-label) on the internal icon button.
    // Since app-menu-button uses toolbar-chip-button, the actual aria-label is
    // on the inner button inside its shadow DOM to avoid redundant attributes
    // on the host.
    std::u16string expected_aria_label =
        expected_label.empty()
            ? AppMenuIconController::GetIconAccessibleName(param.type)
            : expected_label;
    std::string actual_aria_label =
        content::EvalJs(web_contents,
                        base::StrCat({icon_button_js,
                                      "?.shadowRoot?.querySelector('button')?."
                                      "getAttribute('aria-label') || ''"}))
            .ExtractString();
    if (base::UTF8ToUTF16(actual_aria_label) != expected_aria_label) {
      return false;
    }

    // Check if the label span is rendered correctly.
    std::string span_js =
        GetAppMenuPropertyJS("?.shadowRoot?.querySelector('span')");
    if (expected_label.empty()) {
      if (content::EvalJs(web_contents, base::StrCat({span_js, " !== null"}))
              .ExtractBool()) {
        return false;
      }
    } else {
      std::string actual_span_text =
          content::EvalJs(web_contents,
                          base::StrCat({span_js, "?.innerText || ''"}))
              .ExtractString();
      if (base::UTF8ToUTF16(actual_span_text) != expected_label) {
        return false;
      }
    }

    return true;
  }));
}

INSTANTIATE_TEST_SUITE_P(
    All,
    WebUIAppMenuButtonStateTest,
    testing::Values(
        AppMenuStateTestParam{
            .test_name = "Normal",
            .type = AppMenuIconController::IconType::kNone,
            .severity = AppMenuIconController::Severity::kNone,
            .expected_tooltip_id = IDS_APPMENU_TOOLTIP},
        AppMenuStateTestParam{
            .test_name = "UpgradeLow",
            .type = AppMenuIconController::IconType::kUpgradeNotification,
            .severity = AppMenuIconController::Severity::kLow,
            .expected_tooltip_id = IDS_APPMENU_TOOLTIP_UPDATE_AVAILABLE},
        AppMenuStateTestParam{
            .test_name = "UpgradeMedium",
            .type = AppMenuIconController::IconType::kUpgradeNotification,
            .severity = AppMenuIconController::Severity::kMedium,
            .expected_tooltip_id = IDS_APPMENU_TOOLTIP_UPDATE_AVAILABLE},
        AppMenuStateTestParam{
            .test_name = "UpgradeHigh",
            .type = AppMenuIconController::IconType::kUpgradeNotification,
            .severity = AppMenuIconController::Severity::kHigh,
            .expected_tooltip_id = IDS_APPMENU_TOOLTIP_UPDATE_AVAILABLE},
        AppMenuStateTestParam{
            .test_name = "GlobalErrorLow",
            .type = AppMenuIconController::IconType::kGlobalError,
            .severity = AppMenuIconController::Severity::kLow,
            .expected_tooltip_id = IDS_APPMENU_TOOLTIP_ALERT},
        AppMenuStateTestParam{
            .test_name = "GlobalErrorHigh",
            .type = AppMenuIconController::IconType::kGlobalError,
            .severity = AppMenuIconController::Severity::kHigh,
            .expected_tooltip_id = IDS_APPMENU_TOOLTIP_ALERT}),
    [](const testing::TestParamInfo<AppMenuStateTestParam>& info) {
      return info.param.test_name;
    });
#endif  // !BUILDFLAG(IS_CHROMEOS)

IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewBrowserTest,
                       AvatarButtonNotInitializedWhenDisabled) {
  ASSERT_FALSE(features::IsWebUIAvatarButtonEnabled());

  WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView(browser());
  ASSERT_TRUE(webui_toolbar_view);

  auto* avatar_button = static_cast<WebUIAvatarToolbarButton*>(
      webui_toolbar_view->GetAvatarToolbarButtonInterface());
  ASSERT_TRUE(avatar_button);
  EXPECT_FALSE(avatar_button->is_initialized());
  EXPECT_FALSE(avatar_button->IsReadyForIPH());
}

// Verifies that repeated calls to PostPushToolbarState() coalesce state pushes,
// but cannot defer a push for more than 100ms.
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewBrowserTest,
                       StatePushNotDeferredMoreThan100ms) {
  WebUIToolbarWebView* toolbar = GetWebUIToolbarWebView(browser());
  ASSERT_TRUE(toolbar);

  auto is_push_pending = [toolbar] {
    return toolbar->state_push_weak_ptr_factory_.HasWeakPtrs();
  };

  // Start with no pending push.
  toolbar->FlushPendingToolbarState();
  ASSERT_FALSE(is_push_pending());

  base::SimpleTestTickClock clock;
  clock.Advance(base::Seconds(1));
  base::ScopedClosureRunner reset_clock =
      toolbar->SetTickClockForTesting(&clock);

  // Calls PostPushToolbarState(), then runs all tasks that were queued before
  // the call, including any previously posted push. Afterwards,
  // verifies the posted push is still pending, i.e. it replaced a previously
  // posted push with a newly posted one (i.e. deferred the prior push), rather
  // than leaving the previously posted push to run.
  auto post_push_and_flush_prior_tasks = [&] {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    toolbar->PostPushToolbarState();
    // Verify the push is posted rather than performed synchronously.
    EXPECT_TRUE(is_push_pending());
    run_loop.Run();
  };

  // Changes the queued state, so that a subsequent push of it can be detected
  // by waiting for the WebUI to receive it. Returns the new value of
  // `layout_constants_version`.
  auto change_queued_state = [toolbar] {
    return ++toolbar->last_queued_state_.layout_constants_version;
  };

  // Records the `layout_constants_version` of every state pushed to the WebUI,
  // in the order received. Pushes are delivered in order over a single pipe, so
  // once the WebUI has received a push, it has received every earlier push.
  ASSERT_TRUE(content::ExecJs(GetWebUIWebContents(), R"(
      window.pushedLayoutConstantsVersions = [];
      document.querySelector('toolbar-app').browserProxy_.callbackRouter
          .onToolbarStateChanged.addListener((icons, state) => {
            window.pushedLayoutConstantsVersions.push(
                state.layoutConstantsVersion);
          });)"));
  // Waits for the WebUI to receive a pushed state with the given
  // `layout_constants_version`.
  auto wait_for_pushed_state = [&](int32_t layout_constants_version) {
    return base::test::RunUntil([&] {
      return content::EvalJs(
                 GetWebUIWebContents(),
                 content::JsReplace(
                     "window.pushedLayoutConstantsVersions.includes($1)",
                     layout_constants_version))
          .ExtractBool();
    });
  };
  // Returns the `layout_constants_version`s of the states pushed to the WebUI
  // with a `layout_constants_version` of at least `first_version`, in the order
  // received.
  auto get_pushed_versions_since = [&](int32_t first_version) {
    return content::EvalJs(
               GetWebUIWebContents(),
               content::JsReplace(
                   "window.pushedLayoutConstantsVersions.filter(v => v >= $1)",
                   first_version))
        .ExtractList()
        .Clone();
  };

  // The first call after an idle period posts a push rather than pushing
  // immediately.
  int32_t first_version = change_queued_state();
  toolbar->PostPushToolbarState();
  EXPECT_TRUE(is_push_pending());

  // Calls within 100ms of the push first being deferred keep deferring it: the
  // previously posted push doesn't run, and a push remains pending. Each call
  // follows a state change, so that any state actually pushed during the
  // deferral can be detected below.
  change_queued_state();
  post_push_and_flush_prior_tasks();
  EXPECT_TRUE(is_push_pending());
  clock.Advance(base::Milliseconds(50));
  change_queued_state();
  post_push_and_flush_prior_tasks();
  EXPECT_TRUE(is_push_pending());
  clock.Advance(base::Milliseconds(49));
  change_queued_state();
  post_push_and_flush_prior_tasks();
  EXPECT_TRUE(is_push_pending());

  // Once the push has been deferred for 100ms, later calls no longer defer it,
  // so the previously posted push runs, and the WebUI receives the state.
  clock.Advance(base::Milliseconds(1));
  int32_t layout_constants_version = change_queued_state();
  post_push_and_flush_prior_tasks();
  EXPECT_FALSE(is_push_pending());
  EXPECT_TRUE(wait_for_pushed_state(layout_constants_version));
  // None of the states queued during the deferral were pushed; only the latest
  // state was pushed, once.
  EXPECT_EQ(base::ListValue().Append(layout_constants_version),
            get_pushed_versions_since(first_version));

  // A subsequent call starts a new deferral window.
  first_version = change_queued_state();
  toolbar->PostPushToolbarState();
  EXPECT_TRUE(is_push_pending());
  clock.Advance(base::Milliseconds(99));
  change_queued_state();
  post_push_and_flush_prior_tasks();
  EXPECT_TRUE(is_push_pending());
  clock.Advance(base::Milliseconds(1));
  layout_constants_version = change_queued_state();
  post_push_and_flush_prior_tasks();
  EXPECT_FALSE(is_push_pending());
  EXPECT_TRUE(wait_for_pushed_state(layout_constants_version));
  EXPECT_EQ(base::ListValue().Append(layout_constants_version),
            get_pushed_versions_since(first_version));

  // A deferred push is delivered asynchronously.
  layout_constants_version = change_queued_state();
  toolbar->PostPushToolbarState();
  EXPECT_TRUE(is_push_pending());
  EXPECT_TRUE(base::test::RunUntil([&] { return !is_push_pending(); }));
  EXPECT_TRUE(wait_for_pushed_state(layout_constants_version));
}

class WebUIAvatarButtonBrowserTest : public WebUIToolbarWebViewBrowserTest {
 public:
  WebUIAvatarButtonBrowserTest()
      : WebUIAvatarButtonBrowserTest(
            {features::kInitialWebUI, features::kWebUIAvatarButton},
            {}) {}

 protected:
  WebUIAvatarButtonBrowserTest(
      const std::vector<base::test::FeatureRef>& enabled_features,
      const std::vector<base::test::FeatureRef>& disabled_features)
      : WebUIToolbarWebViewBrowserTest(enabled_features, disabled_features) {}
};

IN_PROC_BROWSER_TEST_F(WebUIAvatarButtonBrowserTest, AvatarButtonState) {
  WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView(browser());
  ASSERT_TRUE(webui_toolbar_view);

  auto* avatar_button = static_cast<WebUIAvatarToolbarButton*>(
      webui_toolbar_view->GetAvatarToolbarButtonInterface());
  ASSERT_TRUE(avatar_button);

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return avatar_button->is_initialized(); }));

  WebUIToolbarControlDelegate* delegate = webui_toolbar_view;
  const auto& state = delegate->GetState().avatar_control_state;
  ASSERT_TRUE(state);

  EXPECT_EQ(state->state,
            toolbar_ui_api::mojom::AvatarToolbarButtonState::kNormal);
  EXPECT_TRUE(state->text.empty());

  EXPECT_FALSE(state->icon.is_null());

  auto icon_updates = delegate->GetIconTable().GetFullState();
  EXPECT_THAT(icon_updates, testing::Contains(MatchesBitmapIconUpdate(
                                state->icon.HandleId().value())));
}

IN_PROC_BROWSER_TEST_F(WebUIAvatarButtonBrowserTest, AvatarButtonIPHPromo) {
  WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView(browser());
  ASSERT_TRUE(webui_toolbar_view);

  auto* avatar_button = static_cast<WebUIAvatarToolbarButton*>(
      webui_toolbar_view->GetAvatarToolbarButtonInterface());
  ASSERT_TRUE(avatar_button);

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return avatar_button->is_initialized(); }));

  WebUIToolbarControlDelegate* delegate = webui_toolbar_view;

  EXPECT_EQ(delegate->GetState().avatar_control_state->state,
            toolbar_ui_api::mojom::AvatarToolbarButtonState::kNormal);
  EXPECT_TRUE(delegate->GetState().avatar_control_state->text.empty());

  // Trigger IPH promo when in `kNormal` state; the greeting should not be
  // shown.
  avatar_button->NotifyIPHPromoChanged(true);
  EXPECT_TRUE(avatar_button->IsShowingIPHPromo());
  EXPECT_EQ(delegate->GetState().avatar_control_state->state,
            toolbar_ui_api::mojom::AvatarToolbarButtonState::kNormal);
  EXPECT_TRUE(delegate->GetState().avatar_control_state->text.empty());

  // Trigger IPH promo hide.
  avatar_button->NotifyIPHPromoChanged(false);
  EXPECT_FALSE(avatar_button->IsShowingIPHPromo());
  EXPECT_EQ(delegate->GetState().avatar_control_state->state,
            toolbar_ui_api::mojom::AvatarToolbarButtonState::kNormal);
  EXPECT_TRUE(delegate->GetState().avatar_control_state->text.empty());
}

#if !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(WebUIAvatarButtonBrowserTest,
                       ForcedColorsPlaceholderHoveredIcon) {
  WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView(browser());
  ASSERT_TRUE(webui_toolbar_view);

  auto* avatar_button = static_cast<WebUIAvatarToolbarButton*>(
      webui_toolbar_view->GetAvatarToolbarButtonInterface());
  ASSERT_TRUE(avatar_button);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return avatar_button->is_initialized(); }));

  WebUIToolbarControlDelegate* delegate = webui_toolbar_view;
  EXPECT_TRUE(
      delegate->GetState().avatar_control_state->hovered_icon.is_null());

  static constexpr SkColor kExpectedHoveredColor = SK_ColorYELLOW;
  ui::ColorProviderManager::Get().AppendColorProviderInitializer(
      base::BindRepeating([](ui::ColorProvider* provider,
                             const ui::ColorProviderKey& key) {
        if (key.forced_colors != ui::ColorProviderKey::ForcedColors::kNone) {
          ui::ColorMixer& mixer = provider->AddMixer();
          mixer[kColorToolbarButtonIconHovered] = {kExpectedHoveredColor};
        }
      }));

  ui::MockOsSettingsProvider os_settings_provider;
  os_settings_provider.SetForcedColorsActive(true);
  os_settings_provider.SetPreferredContrast(
      ui::NativeTheme::PreferredContrast::kMore);

  const auto& state = delegate->GetState().avatar_control_state;
  ASSERT_FALSE(state->hovered_icon.is_null());
  EXPECT_NE(state->hovered_icon, state->icon);

  // Decode the rasterized hovered icon PNG and verify opaque pixels use
  // `kColorToolbarButtonIconHovered`.
  SkBitmap bitmap = DecodeToolbarIconBitmap(*delegate, state->hovered_icon);
  ASSERT_FALSE(bitmap.drawsNothing());
  bool found_opaque_hovered_pixel = false;
  for (int y = 0; y < bitmap.height(); ++y) {
    for (int x = 0; x < bitmap.width(); ++x) {
      const SkColor pixel = bitmap.getColor(x, y);
      if (SkColorGetA(pixel) == SK_AlphaOPAQUE) {
        EXPECT_EQ(pixel, kExpectedHoveredColor);
        found_opaque_hovered_pixel = true;
      }
    }
  }
  EXPECT_TRUE(found_opaque_hovered_pixel);

  webui_toolbar_view->FlushPendingToolbarState();
  content::WebContents* web_contents =
      webui_toolbar_view->GetWebViewForTesting()->GetWebContents();
  ASSERT_TRUE(web_contents);

  auto is_hovered_icon_displayed = [&]() {
    return content::EvalJs(web_contents, R"((async () => {
      const app = document.querySelector('toolbar-app');
      if (!app) return false;
      await app.updateComplete;
      const avatar = app.shadowRoot?.querySelector('avatar-button');
      if (!avatar) return false;
      await avatar.updateComplete;
      const icon = avatar.shadowRoot?.querySelector('#icon');
      const hovered = avatar.shadowRoot?.querySelector('#hovered-icon');
      if (!icon || !hovered) return false;
      return getComputedStyle(icon).display === 'none' &&
             getComputedStyle(hovered).display !== 'none';
    })())")
        .ExtractBool();
  };

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(web_contents, R"((async () => {
      const app = document.querySelector('toolbar-app');
      const avatar = app?.shadowRoot?.querySelector('avatar-button');
      return !!avatar?.shadowRoot?.querySelector('#hovered-icon');
    })())")
        .ExtractBool();
  }));
  EXPECT_FALSE(is_hovered_icon_displayed());

  // Locate the center of <avatar-button> in WebContents coordinates and verify
  // real mouse hover (:hover) swaps to #hovered-icon.
  const base::Value center = content::EvalJs(web_contents, R"((() => {
    const avatar = document.querySelector('toolbar-app')
        .shadowRoot.querySelector('avatar-button');
    const rect = avatar.getBoundingClientRect();
    return {x: Math.round(rect.left + rect.width / 2),
            y: Math.round(rect.top + rect.height / 2)};
  })())")
                                 .TakeValue();
  const gfx::Point avatar_point(center.GetDict().FindInt("x").value(),
                                center.GetDict().FindInt("y").value());

  content::SimulateMouseEvent(
      web_contents, blink::WebInputEvent::Type::kMouseMove, avatar_point);
  EXPECT_TRUE(base::test::RunUntil(is_hovered_icon_displayed));

  content::SimulateMouseEvent(web_contents,
                              blink::WebInputEvent::Type::kMouseLeave,
                              gfx::Point(-10, -10));
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return !is_hovered_icon_displayed(); }));

  // Turning forced-colors mode off clears `hovered_icon`.
  os_settings_provider.SetForcedColorsActive(false);
  EXPECT_TRUE(
      delegate->GetState().avatar_control_state->hovered_icon.is_null());

  // Re-enabling forced-colors restores `hovered_icon`, and selecting a
  // non-placeholder modern avatar clears `hovered_icon` again.
  os_settings_provider.SetForcedColorsActive(true);
  EXPECT_FALSE(
      delegate->GetState().avatar_control_state->hovered_icon.is_null());
  profiles::SetDefaultProfileAvatarIndex(
      browser()->GetProfile(), profiles::GetModernAvatarIconStartIndex());
  EXPECT_TRUE(
      delegate->GetState().avatar_control_state->hovered_icon.is_null());
}

class WebUIAvatarButtonGradientRingBrowserTest
    : public WebUIAvatarButtonBrowserTest {
 public:
  WebUIAvatarButtonGradientRingBrowserTest()
      : WebUIAvatarButtonBrowserTest(
            {features::kInitialWebUI, features::kWebUIAvatarButton,
             switches::kEnableAiSubscriptionAvatarRing},
            {}) {}
};

IN_PROC_BROWSER_TEST_F(WebUIAvatarButtonGradientRingBrowserTest,
                       ForcedColorsPlaceholderHoveredIconIncludesRing) {
  WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView(browser());
  ASSERT_TRUE(webui_toolbar_view);

  auto* avatar_button = static_cast<WebUIAvatarToolbarButton*>(
      webui_toolbar_view->GetAvatarToolbarButtonInterface());
  ASSERT_TRUE(avatar_button);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return avatar_button->is_initialized(); }));

  browser()->GetProfile()->GetPrefs()->SetInteger(
      subscription_eligibility::prefs::kAiSubscriptionTier, 1);

  ui::MockOsSettingsProvider os_settings_provider;
  os_settings_provider.SetForcedColorsActive(true);
  os_settings_provider.SetPreferredContrast(
      ui::NativeTheme::PreferredContrast::kMore);

  WebUIToolbarControlDelegate* delegate = webui_toolbar_view;
  const auto& state = delegate->GetState().avatar_control_state;
  ASSERT_TRUE(state);
  EXPECT_TRUE(state->has_linear_gradient_ring);
  ASSERT_FALSE(state->hovered_icon.is_null());

  const int icon_size =
      GetLayoutConstant(LayoutConstant::kToolbarButtonIconSize);
  SkBitmap normal_bitmap = DecodeToolbarIconBitmap(*delegate, state->icon);
  SkBitmap hovered_bitmap =
      DecodeToolbarIconBitmap(*delegate, state->hovered_icon);
  ASSERT_FALSE(normal_bitmap.drawsNothing());
  ASSERT_FALSE(hovered_bitmap.drawsNothing());
  EXPECT_EQ(hovered_bitmap.dimensions(), normal_bitmap.dimensions());
  EXPECT_GT(hovered_bitmap.width(), icon_size);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

struct ButtonVisibilityToggleTestParam {
  const char* test_name;
  const char* button_pref;
  const char* button_selector;
};

class WebUIToolbarWebViewButtonVisibilityTest
    : public WebUIToolbarWebViewBrowserTest,
      public testing::WithParamInterface<ButtonVisibilityToggleTestParam> {};

IN_PROC_BROWSER_TEST_P(WebUIToolbarWebViewButtonVisibilityTest,
                       TogglesVisibility) {
  const auto& param = GetParam();

  WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView(browser());
  ASSERT_TRUE(webui_toolbar_view);
  views::WebView* web_view = webui_toolbar_view->GetWebViewForTesting();
  ASSERT_TRUE(web_view);

  // Verify the button is initially not visible.
  EXPECT_FALSE(
      IsButtonVisible(web_view->GetWebContents(), param.button_selector));

  // Pin the button and wait for it to become visible.
  PinButton(browser(), web_view, param.button_pref);
  EXPECT_TRUE(
      WaitForButtonVisible(web_view->GetWebContents(), param.button_selector));

  // Disable the button via pref and wait for it to become hidden.
  browser()->GetProfile()->GetPrefs()->SetBoolean(param.button_pref, false);
  EXPECT_TRUE(
      WaitForButtonHidden(web_view->GetWebContents(), param.button_selector));
}

INSTANTIATE_TEST_SUITE_P(
    All,
    WebUIToolbarWebViewButtonVisibilityTest,
    testing::Values(
        ButtonVisibilityToggleTestParam{
            .test_name = "SplitTabsButton",
            .button_pref = prefs::kPinSplitTabButton,
            .button_selector = kSplitTabsSelector},
        ButtonVisibilityToggleTestParam{
            .test_name = "HomeButton",
            .button_pref = prefs::kShowHomeButton,
            .button_selector = kHomeSelector}),
    [](const testing::TestParamInfo<ButtonVisibilityToggleTestParam>& info) {
      // Use the custom test name for clarity in test results.
      return info.param.test_name;
    });

IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewBrowserTest,
                       VerifyDynamicTouchModeUpdate) {
  WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView(browser());
  views::WebView* web_view = webui_toolbar_view->GetWebViewForTesting();
  content::WebContents* web_contents = web_view->GetWebContents();

  PinButton(browser(), web_view, prefs::kPinSplitTabButton);
  ASSERT_TRUE(WaitForButtonVisible(web_contents, kReloadButtonSelector));
  ASSERT_TRUE(WaitForButtonVisible(web_contents, kSplitTabsSelector));

  // Initial state: Standard (Touch disabled).
  EXPECT_EQ("34px",
            content::EvalJs(web_contents, GetValueForToolbarAppCSSProperty(
                                              "--toolbar-button-height"))
                .ExtractString());
  EXPECT_EQ("20px",
            content::EvalJs(web_contents, GetValueForToolbarAppCSSProperty(
                                              "--toolbar-button-icon-size"))
                .ExtractString());
  EXPECT_EQ("2px",
            content::EvalJs(web_contents, GetValueForToolbarAppCSSProperty(
                                              "--toolbar-icon-default-margin"))
                .ExtractString());
  EXPECT_EQ("1px", content::EvalJs(web_contents,
                                   GetValueForCSSProperty(
                                       GetButtonAppJS(kSplitTabsSelector),
                                       "--split-tabs-indicator-spacing"))
                       .ExtractString());
  std::string get_indicator_bottom_js = base::StringPrintf(
      "window.getComputedStyle("
      "%s.shadowRoot.querySelector('.status-indicator')).bottom",
      GetButtonAppJS(kSplitTabsSelector).c_str());
  EXPECT_EQ(
      "4px",
      content::EvalJs(web_contents, get_indicator_bottom_js).ExtractString());

  // Enable Touch UI.
  {
    ui::TouchUiController::TouchUiScoperForTesting touch_ui_scoper(true);

    // Wait for the WebUI to update CSS variables.
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return content::EvalJs(web_contents, GetValueForToolbarAppCSSProperty(
                                               "--toolbar-button-height"))
                 .ExtractString() == "48px";
    }));

    EXPECT_EQ("24px",
              content::EvalJs(web_contents, GetValueForToolbarAppCSSProperty(
                                                "--toolbar-button-icon-size"))
                  .ExtractString());
    EXPECT_EQ("0px", content::EvalJs(web_contents,
                                     GetValueForToolbarAppCSSProperty(
                                         "--toolbar-icon-default-margin"))
                         .ExtractString());
    EXPECT_EQ(
        "9px",
        content::EvalJs(web_contents, get_indicator_bottom_js).ExtractString());
  }

  // Verify revert to Standard.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(web_contents, GetValueForToolbarAppCSSProperty(
                                             "--toolbar-button-height"))
               .ExtractString() == "34px";
  }));
  EXPECT_EQ("2px",
            content::EvalJs(web_contents, GetValueForToolbarAppCSSProperty(
                                              "--toolbar-icon-default-margin"))
                .ExtractString());
  EXPECT_EQ(
      "4px",
      content::EvalJs(web_contents, get_indicator_bottom_js).ExtractString());
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewBrowserTest,
                       DISABLED_ParseFinishedToFirstUpdateMetrics) {
  base::HistogramTester histogram_tester;

  // Open a new one to capture the initial metric if it was already recorded.
  BrowserWindowInterface* new_browser = CreateBrowser(browser()->GetProfile());
  ui_test_utils::WaitForBrowserSetLastActive(new_browser);
  WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView(new_browser);
  ASSERT_TRUE(webui_toolbar_view);

  content::FetchHistogramsFromChildProcesses();
  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();

  histogram_tester.ExpectTotalCount(
      "InitialWebUI.Toolbar.ParseFinishedToFirstUpdate", 1);
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewBrowserTest, ContextMenuPositionE2E) {
  // Setup the WebUI and wait for it to render.
  WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView(browser());
  ASSERT_TRUE(webui_toolbar_view);
  views::WebView* web_view = webui_toolbar_view->GetWebViewForTesting();
  content::WebContents* web_contents = web_view->GetWebContents();

  EXPECT_TRUE(WaitForButtonVisible(web_contents, kReloadButtonSelector));

  // Enable the context menu (requires devtools to be open).
  WebUIReloadControl* reload_control =
      static_cast<WebUIReloadControl*>(webui_toolbar_view->GetReloadControl());
  reload_control->SetDevToolsStatus(true);

  // Intercept the C++ MenuRunner to capture the bounds it receives.
  // We use a RunLoop because the Mojo IPC from the WebUI is asynchronous.
  gfx::Rect captured_bounds;
  base::RunLoop run_loop;
  auto handler = std::make_unique<TestMenuRunnerHandler>(
      base::BindLambdaForTesting([&](const gfx::Rect& bounds) {
        captured_bounds = bounds;
        run_loop.Quit();
      }));

  views::test::MenuRunnerTestAPI(reload_control->menu_runner_.get())
      .SetMenuRunnerHandler(std::move(handler));

  // Ask JavaScript for the real bounding rect of the button.
  content::EvalJsResult result = content::EvalJs(
      web_contents, base::StrCat({GetButtonAppJS(kReloadButtonSelector),
                                  ".getBoundingClientRect().toJSON()"}));
  ASSERT_TRUE(result.is_ok());
  const base::DictValue& css_bounds = result.ExtractDict();

  std::optional<double> left = css_bounds.FindDouble("left");
  std::optional<double> top = css_bounds.FindDouble("top");
  std::optional<double> width = css_bounds.FindDouble("width");
  std::optional<double> height = css_bounds.FindDouble("height");

  ASSERT_TRUE(left.has_value()) << "left missing";
  ASSERT_TRUE(top.has_value()) << "top missing";
  ASSERT_TRUE(width.has_value()) << "width missing";
  ASSERT_TRUE(height.has_value()) << "height missing";

  // Calculate what the C++ screen coordinates should be.
  double page_zoom_scale = blink::ZoomLevelToZoomFactor(
      zoom::ZoomController::GetZoomLevelForWebContents(web_contents));
  gfx::Rect expected_screen_bounds = gfx::ToEnclosingRect(gfx::ScaleRect(
      gfx::RectF(*left, *top, *width, *height), page_zoom_scale));
  expected_screen_bounds.Offset(
      webui_toolbar_view->GetBoundsInScreen().origin().OffsetFromOrigin());

  // Trigger the context menu via a real DOM Right-Click event.
  EXPECT_TRUE(content::ExecJs(
      web_contents,
      base::StringPrintf(
          "%s?.dispatchEvent(new MouseEvent('contextmenu', "
          "{bubbles: true, cancelable: true, view: window, button: 2}));",
          GetButtonIconJS(kReloadButtonSelector).c_str())));

  // Wait for the Mojo IPC to reach C++ and trigger the menu runner.
  run_loop.Run();

  EXPECT_EQ(captured_bounds, expected_screen_bounds);
}

class WebUIToolbarMouseBackForwardButtonsBrowserTest
    : public WebUIToolbarWebViewBrowserTest {
 public:
  WebUIToolbarMouseBackForwardButtonsBrowserTest() {
    back_forward_feature_list_.InitAndEnableFeature(
        features::kWebUIBackForwardButton);
  }

 protected:
  // Returns the center of the toolbar-app element matching `selector`, in the
  // coordinates of `web_contents`' widget.
  gfx::Point GetButtonCenter(content::WebContents* web_contents,
                             const std::string& selector) {
    content::EvalJsResult result = content::EvalJs(
        web_contents, base::StrCat({GetButtonAppJS(selector),
                                    ".getBoundingClientRect().toJSON()"}));
    EXPECT_TRUE(result.is_ok());
    if (!result.is_ok()) {
      return gfx::Point();
    }
    const base::DictValue& rect = result.ExtractDict();
    const double zoom = blink::ZoomLevelToZoomFactor(
        zoom::ZoomController::GetZoomLevelForWebContents(web_contents));
    return gfx::Point(
        base::ClampFloor(
            (*rect.FindDouble("left") + *rect.FindDouble("width") / 2) * zoom),
        base::ClampFloor(
            (*rect.FindDouble("top") + *rect.FindDouble("height") / 2) * zoom));
  }

 private:
  base::test::ScopedFeatureList back_forward_feature_list_;
};

// Toolbar buttons don't act on the back/forward mouse buttons (e.g. the reload
// button reloading, or the back button navigating back when the forward mouse
// button is pressed). This matches Views toolbar buttons, which only respond to
// left and middle clicks. On Windows, as with the Views toolbar, they instead
// navigate the active tab in the mouse button's direction.
IN_PROC_BROWSER_TEST_F(WebUIToolbarMouseBackForwardButtonsBrowserTest,
                       MouseBackForwardButtons) {
  ASSERT_TRUE(embedded_test_server()->Start());
  content::WebContents* const tab =
      browser()->tab_strip_model()->GetActiveWebContents();
  const GURL url1 = embedded_test_server()->GetURL("/title1.html");
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  const GURL url3 = embedded_test_server()->GetURL("/title3.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url1));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url2));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url3));
  // Go back to `url2`, so that both back and forward navigations are possible.
  tab->GetController().GoBack();
  ASSERT_TRUE(content::WaitForLoadStop(tab));
  ASSERT_EQ(url2, tab->GetLastCommittedURL());

  content::WebContents* const webui = GetWebUIWebContents();
  ASSERT_TRUE(webui);
  ASSERT_TRUE(WaitForButtonVisible(webui, kReloadButtonSelector));
  ASSERT_TRUE(WaitForButtonVisible(webui, kBackSelector));
  ASSERT_TRUE(WaitForButtonVisible(webui, kForwardSelector));

  // Clicks `button` over the toolbar element matching `selector`.
  auto click = [&](const std::string& selector,
                   blink::WebMouseEvent::Button button) {
    content::SimulateMouseClickAt(webui, 0, button,
                                  GetButtonCenter(webui, selector));
  };

  // Forward mouse button over the back button.
  click(kBackSelector, blink::WebMouseEvent::Button::kForward);
#if BUILDFLAG(IS_WIN)
  ASSERT_TRUE(content::WaitForLoadStop(tab));
  EXPECT_EQ(url3, tab->GetLastCommittedURL());
#else
  EXPECT_FALSE(tab->IsLoading());
  EXPECT_EQ(url2, tab->GetLastCommittedURL());
#endif

  // Back mouse button over the reload button.
  click(kReloadButtonSelector, blink::WebMouseEvent::Button::kBack);
#if BUILDFLAG(IS_WIN)
  ASSERT_TRUE(content::WaitForLoadStop(tab));
#else
  EXPECT_FALSE(tab->IsLoading());
#endif
  EXPECT_EQ(url2, tab->GetLastCommittedURL());

  // Back mouse button over the forward button.
  click(kForwardSelector, blink::WebMouseEvent::Button::kBack);
#if BUILDFLAG(IS_WIN)
  ASSERT_TRUE(content::WaitForLoadStop(tab));
  EXPECT_EQ(url1, tab->GetLastCommittedURL());
#else
  EXPECT_FALSE(tab->IsLoading());
  EXPECT_EQ(url2, tab->GetLastCommittedURL());
#endif
}

// Verifies that, when the vertical tab strip is shown, the space between WebUI
// toolbar controls is treated as window caption (so it supports window dragging
// and the system context menu), while the controls themselves are not.
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewBrowserTest,
                       IsPositionInWindowCaptionInVerticalTabStrip) {
  tabs::VerticalTabStripStateController::From(browser())
      ->SetVerticalTabsEnabled(true);
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  views::test::RunScheduledLayout(browser_view);

  WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView(browser());
  ASSERT_TRUE(webui_toolbar_view);
  views::WebView* web_view = webui_toolbar_view->GetWebViewForTesting();
  content::WebContents* web_contents = web_view->GetWebContents();

  // Show the split tabs button, so that it sits right after the reload button.
  PinButton(browser(), web_view, prefs::kPinSplitTabButton);
  ASSERT_TRUE(WaitForButtonVisible(web_contents, kReloadButtonSelector));
  ASSERT_TRUE(WaitForButtonVisible(web_contents, kSplitTabsSelector));

  content::EvalJsResult result = content::EvalJs(
      web_contents,
      base::StrCat(
          {"(() => { const r = ", GetButtonAppJS(kReloadButtonSelector),
           ".getBoundingClientRect(); const s = ",
           GetButtonAppJS(kSplitTabsSelector),
           ".getBoundingClientRect(); return [r.left, r.top, r.right, "
           "r.bottom, s.left]; })()"}));
  ASSERT_TRUE(result.is_ok());
  const base::ListValue& rects = result.ExtractList();
  ASSERT_EQ(5u, rects.size());
  const double reload_left = rects[0].GetDouble();
  const double reload_top = rects[1].GetDouble();
  const double reload_right = rects[2].GetDouble();
  const double reload_bottom = rects[3].GetDouble();
  const double split_tabs_left = rects[4].GetDouble();
  ASSERT_GT(split_tabs_left, reload_right);

  // Convert from CSS pixels to DIPs in the WebView's coordinates.
  const double zoom = blink::ZoomLevelToZoomFactor(
      zoom::ZoomController::GetZoomLevelForWebContents(web_contents));
  const int center_y =
      base::ClampFloor((reload_top + reload_bottom) / 2 * zoom);
  const gfx::Point reload_center(
      base::ClampFloor((reload_left + reload_right) / 2 * zoom), center_y);
  // Controls are excluded from the draggable region by their enclosed integer
  // bounds, so the middle of the gap between the buttons is always draggable.
  const gfx::Point gap(
      base::ClampFloor((reload_right + split_tabs_left) / 2 * zoom), center_y);

  // Query through the top container, which is what BrowserView consults for
  // the toolbar when the vertical tab strip is shown.
  TopContainerView* top_container = browser_view->top_container();
  auto in_top_container = [&](const gfx::Point& point_in_web_view) {
    return views::View::ConvertPointToTarget(web_view, top_container,
                                             point_in_web_view);
  };

  // The draggable region is reported by the renderer asynchronously.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return top_container->IsPositionInWindowCaption(in_top_container(gap));
  }));
  EXPECT_FALSE(top_container->IsPositionInWindowCaption(
      in_top_container(reload_center)));

  // The WebUI toolbar spans the toolbar's vertical interior margins, so the
  // strips above and below the controls are part of the draggable region too.
  ASSERT_GT(reload_top * zoom, 1);
  ASSERT_LT(reload_bottom * zoom, web_view->height() - 1);
  EXPECT_TRUE(top_container->IsPositionInWindowCaption(
      in_top_container(gfx::Point(reload_center.x(), 0))));
  EXPECT_TRUE(top_container->IsPositionInWindowCaption(
      in_top_container(gfx::Point(reload_center.x(), web_view->height() - 1))));
}

class WebUIToolbarLocationBarBrowserTest
    : public WebUIToolbarWebViewBrowserTest {
 public:
  WebUIToolbarLocationBarBrowserTest()
      : WebUIToolbarWebViewBrowserTest(
            {features::kInitialWebUI, features::kWebUIReloadButton,
             features::kWebUISplitTabsButton, features::kWebUIBackForwardButton,
             features::kWebUIHomeButton, features::kWebUIExtensionsContainer,
             features::kWebUILocationBar,
             features::kSkipIPCChannelPausingForNonGuests,
             features::kWebUIInProcessResourceLoadingV2},
            {}) {
    ToolbarControllerUtil::SetPreventOverflowForTesting(false);
  }
};

IN_PROC_BROWSER_TEST_F(WebUIToolbarLocationBarBrowserTest,
                       FlexSpecificationBoundaryLocationBarPriority) {
  WebUIToolbarWebView* webui_toolbar = GetWebUIToolbarWebView(browser());
  ASSERT_TRUE(webui_toolbar);

  // Unpin hideable buttons to measure baseline preferred size of non-hideable
  // controls + preferred location bar.
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kShowForwardButton,
                                                  false);
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kShowHomeButton,
                                                  false);

  // Preferred width with neither of the overflowable buttons.
  const int no_buttons_width =
      webui_toolbar->CalculatePreferredSize(views::SizeBounds()).width();

  PinButton(browser(), webui_toolbar->GetWebViewForTesting(),
            prefs::kShowForwardButton);
  PinButton(browser(), webui_toolbar->GetWebViewForTesting(),
            prefs::kShowHomeButton);

  const views::FlexSpecification* spec_ptr =
      webui_toolbar->GetProperty(views::kFlexBehaviorKey);
  ASSERT_TRUE(spec_ptr);
  views::FlexSpecification spec = *spec_ptr;

  // Get the location bar and navigation buttons' priorities. The former is the
  // higher priority (lower order), and should be used when there's not enough
  // space for a fully expanded location bar, and the latter should have a lower
  // priority, and should be used when there's plenty of space for the location
  // bar.
  const int location_bar_order =
      spec.GetRuleAndOrderForBounds(views::SizeBounds(0, 50)).second;
  const int navigation_buttons_order =
      spec.GetRuleAndOrderForBounds(views::SizeBounds(10000, 50)).second;
  EXPECT_LT(location_bar_order, navigation_buttons_order);

  auto* flex_layout = static_cast<views::FlexLayout*>(
      webui_toolbar->parent()->GetLayoutManager());
  ASSERT_TRUE(flex_layout);

  // Use CalculateMainAxisSpaceAvailableToView() to calculate combined width of
  // the Views toolbar controls, when assuming higher order buttons get their
  // min size, and lower order buttons get their preferred size.
  const int kBigWidth = 10000;
  const int other_controls_width =
      kBigWidth -
      flex_layout->CalculateMainAxisSpaceAvailableToView(
          webui_toolbar, location_bar_order, views::SizeBounds(kBigWidth, 50));
  // The width of the entire toolbar at which we expect the order of the WebUI
  // toolbar view to be decreased.
  const int toolbar_threshold_width = no_buttons_width + other_controls_width;

  // At `toolbar_threshold_width`, location bar gets preferred size, so use
  // higher order (lower priority).
  EXPECT_EQ(spec.GetRuleAndOrderForBounds(
                    views::SizeBounds(toolbar_threshold_width, 50))
                .second,
            navigation_buttons_order);

  // At `toolbar_threshold_width` - 1, location bar would be shorter than its
  // preferred size at higher order, so use lower order (higher priority). The
  // location bar may or may not get its preferred width at that order,
  // depending on intermediate buttons.
  EXPECT_EQ(spec.GetRuleAndOrderForBounds(
                    views::SizeBounds(toolbar_threshold_width - 1, 50))
                .second,
            location_bar_order);
}

class WebUIReloadButtonBrowserTest : public InProcessBrowserTest {
 public:
  WebUIReloadButtonBrowserTest() {
    feature_list_.InitWithFeatures(
        {features::kInitialWebUI, features::kWebUIReloadButton,
         features::kWebUIToolbarFrameEvictionOptOut},
        {});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(WebUIReloadButtonBrowserTest, ClickReloadButton) {
  WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView(browser());
  views::WebView* web_view = webui_toolbar_view->GetWebViewForTesting();
  content::WebContents* webui_contents = web_view->GetWebContents();

  EXPECT_TRUE(WaitForButtonVisible(webui_contents, kReloadButtonSelector));

  // Override matches(':hover') to always return false for the reload button.
  // This prevents hover protection from triggering if the mouse cursor
  // happens to be over the button during test runs.
  EXPECT_TRUE(content::ExecJs(
      webui_contents,
      base::StringPrintf(
          "(() => {"
          "  const btn = %s;"
          "  if (btn) {"
          "    btn.matches = (selector) => {"
          "      if (selector === ':hover') return false;"
          "      return Element.prototype.matches.call(btn, selector);"
          "    };"
          "  }"
          "})();",
          GetButtonAppJS(kReloadButtonSelector).c_str())));

  const struct {
    const char* name;
    std::string script;
  } test_cases[] = {
      {"Mouse Click", DispatchPointerDownAndUp(kReloadButtonSelector)},
      {"Keyboard Click",
       DispatchEventScript(kReloadButtonSelector, "MouseEvent", "click",
                           "detail: 0")}};

  for (const auto& test_case : test_cases) {
    SCOPED_TRACE(test_case.name);
    const std::string& script = test_case.script;
    // Navigate to a known good URL before reloading to ensure a clean state
    ASSERT_TRUE(
        ui_test_utils::NavigateToURL(browser(), GURL("chrome://version/")));

    // Wait for the reload button to transition to "Reload" state and be
    // enabled. This is necessary because NavigateToURL returns when C++
    // navigation finishes, but the WebUI might still be processing the state
    // update asynchronously.
    EXPECT_TRUE(base::test::RunUntil([&]() {
      return content::EvalJs(
                 webui_contents,
                 base::StrCat({GetButtonAppJS(kReloadButtonSelector),
                               ".showStopIcon === false && ",
                               GetButtonAppJS(kReloadButtonSelector),
                               ".disabled === false"}))
          .ExtractBool();
    }));

    // Create a navigation observer on the active tab.
    content::WebContents* active_contents =
        browser()->GetTabStripModel()->GetActiveWebContents();
    content::TestNavigationObserver nav_observer(active_contents);

    EXPECT_TRUE(content::ExecJs(webui_contents, script));

    nav_observer.Wait();
    // If the navigation happened, it means the reload button was activated.
  }
}

IN_PROC_BROWSER_TEST_F(WebUIReloadButtonBrowserTest, FrameCacheUsage) {
  WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView(browser());
  views::WebView* web_view = webui_toolbar_view->GetWebViewForTesting();
  content::WebContents* webui_contents = web_view->GetWebContents();

  EXPECT_TRUE(WaitForButtonVisible(webui_contents, kReloadButtonSelector));

  // Capture the baseline frame counts.
  const size_t baseline_unlocked = content::GetUnlockedCompositorFrameCount();
  const size_t baseline_locked = content::GetLockedCompositorFrameCount();

  // Hide the WebUI toolbar's WebContents (e.g. simulating window minimize /
  // hide).
  webui_contents->WasHidden();

  // The WebUI toolbar opted out of frame eviction and is unregistered from
  // FrameEvictionManager, so frame counts are unaffected.
  EXPECT_EQ(baseline_unlocked, content::GetUnlockedCompositorFrameCount());
  EXPECT_EQ(baseline_locked, content::GetLockedCompositorFrameCount());

  webui_contents->WasShown();
  EXPECT_EQ(baseline_unlocked, content::GetUnlockedCompositorFrameCount());
  EXPECT_EQ(baseline_locked, content::GetLockedCompositorFrameCount());
}

// TODO(crbug.com/548333350): Flaky on Mac.
#if BUILDFLAG(IS_MAC)
#define MAYBE_EndToEndTabSwitchMitigation DISABLED_EndToEndTabSwitchMitigation
#else
#define MAYBE_EndToEndTabSwitchMitigation EndToEndTabSwitchMitigation
#endif
IN_PROC_BROWSER_TEST_F(WebUIReloadButtonBrowserTest,
                       MAYBE_EndToEndTabSwitchMitigation) {
  // Set max saved frames to 2 (1 for the active tab + 1 for 1 background tab).
  content::SetMaxUnlockedCompositorFramesForTesting(2);

  WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView(browser());
  ASSERT_TRUE(webui_toolbar_view);
  views::WebView* web_view = webui_toolbar_view->GetWebViewForTesting();
  content::WebContents* webui_contents = web_view->GetWebContents();
  ASSERT_TRUE(webui_contents);
  EXPECT_TRUE(WaitForButtonVisible(webui_contents, kReloadButtonSelector));

  const size_t baseline_unlocked = content::GetUnlockedCompositorFrameCount();
  const size_t baseline_locked = content::GetLockedCompositorFrameCount();
  EXPECT_EQ(baseline_unlocked, 0u);

  // Add tab 1 and wait for it to render a frame.
  ASSERT_TRUE(AddTabAtIndexToBrowser(browser(), 1, GURL("chrome://version/"),
                                     ui::PAGE_TRANSITION_TYPED));
  content::WebContents* tab1 =
      browser()->GetTabStripModel()->GetWebContentsAt(1);
  ASSERT_TRUE(tab1);
  content::RenderFrameSubmissionObserver frame_observer1(tab1);
  if (frame_observer1.render_frame_count() == 0) {
    frame_observer1.WaitForAnyFrameSubmission();
  }

  // Background tab 1 by activating tab 0.
  browser()->GetTabStripModel()->ActivateTabAt(0);
  EXPECT_EQ(content::GetUnlockedCompositorFrameCount(), baseline_unlocked + 1);
  EXPECT_EQ(content::GetLockedCompositorFrameCount(), baseline_locked);
  EXPECT_TRUE(tab1->GetRenderWidgetHostView()->HasSavedCompositorFrame());

  // Hide the WebUI toolbar: because the WebUI toolbar opted out of frame
  // eviction, it does NOT register in FrameEvictionManager and does NOT
  // evict tab 1's saved frame even though max saved frames is 2.
  webui_contents->WasHidden();
  EXPECT_EQ(content::GetUnlockedCompositorFrameCount(), baseline_unlocked + 1);
  EXPECT_EQ(content::GetLockedCompositorFrameCount(), baseline_locked);
  EXPECT_TRUE(tab1->GetRenderWidgetHostView()->HasSavedCompositorFrame());

  // Showing webui_contents again does not change frame counts.
  webui_contents->WasShown();
  EXPECT_EQ(content::GetUnlockedCompositorFrameCount(), baseline_unlocked + 1);
  EXPECT_EQ(content::GetLockedCompositorFrameCount(), baseline_locked);
  EXPECT_TRUE(tab1->GetRenderWidgetHostView()->HasSavedCompositorFrame());
}

IN_PROC_BROWSER_TEST_F(WebUIReloadButtonBrowserTest, NoCrashOnCommandUpdate) {
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  ToolbarView* toolbar = browser_view->toolbar();

  // Verify that the native reload button is not present.
  EXPECT_EQ(toolbar->reload_button(), nullptr);

  // Trigger a command update that would affect the reload button if it were
  // there. This calls EnabledStateChangedForCommand under the hood.
  bool enabled =
      chrome::BrowserCommandController::From(browser())->IsCommandEnabled(
          IDC_RELOAD);
  chrome::BrowserCommandController::From(browser())->UpdateCommandEnabled(
      IDC_RELOAD, !enabled);

  // Trigger a command update for something else in the list (e.g. Back)
  // to ensure iteration happens.
  enabled = chrome::BrowserCommandController::From(browser())->IsCommandEnabled(
      IDC_BACK);
  chrome::BrowserCommandController::From(browser())->UpdateCommandEnabled(
      IDC_BACK, !enabled);

  // Verify no crash.
}

class WebUIToolbarWebViewSplitTabsBrowserTest : public InProcessBrowserTest {
 public:
  WebUIToolbarWebViewSplitTabsBrowserTest() {
    feature_list_.InitWithFeatures(
        {features::kInitialWebUI, features::kWebUISplitTabsButton,
         features::kSkipIPCChannelPausingForNonGuests,
         features::kWebUIInProcessResourceLoadingV2, features::kRoundedIcons},
        {});
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    ThemeServiceFactory::GetForProfile(browser()->GetProfile())
        ->SetBrowserColorScheme(ThemeService::BrowserColorScheme::kLight);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewSplitTabsBrowserTest,
                       CheckSplitTabsButtonSourceType) {
  WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView(browser());
  views::WebView* web_view = webui_toolbar_view->GetWebViewForTesting();

  WebUISplitTabsControl* split_tabs_control =
      &webui_toolbar_view->split_tabs_control_;

  // Create split [A, B].
  chrome::NewSplitTab(browser(), split_tabs::SplitTabLayout::kSideBySide,
                      split_tabs::SplitTabCreatedSource::kToolbarButton);
  auto* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_strip_model->GetActiveTab()->IsSplit(); }));

  // Wait for the button to know it is in split state.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(
               web_view->GetWebContents(),
               base::StrCat({GetButtonAppJS(kSplitTabsSelector),
                             "?.state?.isCurrentTabSplit === true"}))
        .ExtractBool();
  }));

  // Don't suppress subsequent test clicks immediately after cancelling the
  // previous iteration's menu.
  ASSERT_TRUE(
      SetWebUIToolbarClickSuppressionThreshold(browser(), base::TimeDelta()));

  const struct {
    const char* name;
    std::string script;
    ui::mojom::MenuSourceType expected_source;
  } kTestCases[] = {
      {"Keyboard Click",
       DispatchEventScript(kSplitTabsSelector, "MouseEvent", "click",
                           "detail: 0"),
       ui::mojom::MenuSourceType::kKeyboard},
      {"Mouse Click", DispatchPointerDownAndUp(kSplitTabsSelector),
       ui::mojom::MenuSourceType::kMouse},
      {"Touch Click", DispatchPointerDownAndUp(kSplitTabsSelector, "touch"),
       ui::mojom::MenuSourceType::kTouch},
      {"Pen Click", DispatchPointerDownAndUp(kSplitTabsSelector, "pen"),
       ui::mojom::MenuSourceType::kTouch},
      // Blink dispatches `contextmenu` as a PointerEvent with detail 0; a
      // keyboard-triggered one has no button (-1).
      {"Keyboard Context Menu",
       DispatchEventScript(kSplitTabsSelector, "PointerEvent", "contextmenu",
                           "pointerType: 'mouse', button: -1, detail: 0"),
       ui::mojom::MenuSourceType::kKeyboard},
      {"Mouse Context Menu",
       DispatchEventScript(kSplitTabsSelector, "PointerEvent", "contextmenu",
                           "pointerType: 'mouse', button: 2, detail: 0"),
       ui::mojom::MenuSourceType::kMouse},
      {"Touch Context Menu",
       DispatchEventScript(kSplitTabsSelector, "PointerEvent", "contextmenu",
                           "pointerType: 'touch'"),
       ui::mojom::MenuSourceType::kTouch},
      {"Pen Context Menu",
       DispatchEventScript(kSplitTabsSelector, "PointerEvent", "contextmenu",
                           "pointerType: 'pen'"),
       ui::mojom::MenuSourceType::kTouch},
  };

  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(test_case.name);
    EXPECT_TRUE(content::ExecJs(web_view->GetWebContents(), test_case.script));
    EXPECT_TRUE(base::test::RunUntil([&]() {
      return split_tabs_control->last_source_type_for_testing_ !=
             ui::mojom::MenuSourceType::kNone;
    }));
    EXPECT_EQ(test_case.expected_source,
              split_tabs_control->last_source_type_for_testing_);
    split_tabs_control->menu_runner_->Cancel();
    // Wait for the WebUI button to observe the menu closing so HighlightTracker
    // does not suppress the next iteration's click.
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return content::EvalJs(
                 web_view->GetWebContents(),
                 base::StrCat({"(async () => {"
                               "  const btn = ",
                               GetButtonAppJS(kSplitTabsSelector),
                               ";"
                               "  await btn?.updateComplete;"
                               "  return btn?.state?.isActionMenuVisible === "
                               "false && "
                               "         btn?.state?.isContextMenuVisible === "
                               "false;"
                               "})()"}))
          .ExtractBool();
    }));
    // Reset last_source_type_for_testing_ to kNone to ensure the next
    // iteration correctly checks for a new value instead of preserving
    // the old one.
    split_tabs_control->last_source_type_for_testing_ =
        ui::mojom::MenuSourceType::kNone;
  }
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewSplitTabsBrowserTest,
                       ClickSplitTabsButton) {
  WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView(browser());
  views::WebView* web_view = webui_toolbar_view->GetWebViewForTesting();
  PinButton(browser(), web_view, prefs::kPinSplitTabButton);
  EXPECT_TRUE(
      WaitForButtonVisible(web_view->GetWebContents(), kSplitTabsSelector));

  auto* tab_strip_model = browser()->GetTabStripModel();

  const struct {
    const char* name;
    std::string script;
    std::string cleanup_script;
  } test_cases[] = {
      {"Mouse Click", DispatchPointerEvent("pointerdown", kSplitTabsSelector),
       DispatchPointerEvent("pointerup", kSplitTabsSelector)},
      {"Keyboard Click",
       DispatchEventScript(kSplitTabsSelector, "MouseEvent", "click",
                           "detail: 0"),
       ""}};

  for (const auto& test_case : test_cases) {
    SCOPED_TRACE(test_case.name);
    // Ensure NOT in split view initially by opening a new tab.
    ui_test_utils::NavigateToURLWithDisposition(
        browser(), GURL("chrome://version/"),
        ui::mojom::WindowOpenDisposition::kNewForegroundTab,
        ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
    EXPECT_FALSE(tab_strip_model->GetActiveTab()->IsSplit());

    EXPECT_TRUE(content::ExecJs(web_view->GetWebContents(), test_case.script));

    // Verify entered split view. This might take a moment, so need to wait.
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return tab_strip_model->GetActiveTab()->IsSplit(); }));

    if (!test_case.cleanup_script.empty()) {
      // Dispatch cleanup script to complete the interaction cleanly.
      EXPECT_TRUE(content::ExecJs(web_view->GetWebContents(),
                                  test_case.cleanup_script));
    }
  }
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewSplitTabsBrowserTest,
                       SplitTabsButtonAriaHasPopup) {
  WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView(browser());
  views::WebView* web_view = webui_toolbar_view->GetWebViewForTesting();
  content::WebContents* web_contents = web_view->GetWebContents();

  PinButton(browser(), web_view, prefs::kPinSplitTabButton);
  ASSERT_TRUE(WaitForButtonVisible(web_contents, kSplitTabsSelector));

  // Initially NOT split. aria-haspopup should be 'false'.
  const std::string kGetAriaHasPopup =
      base::StrCat({GetButtonIconJS(kSplitTabsSelector),
                    "?.shadowRoot?.querySelector('#button')"
                    "?.getAttribute('aria-haspopup') || 'false'"});
  EXPECT_EQ("false", content::EvalJs(web_contents, kGetAriaHasPopup));
  EXPECT_TRUE(content::ExecJs(web_contents,
                              DispatchPointerDownAndUp(kSplitTabsSelector)));

  auto* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_strip_model->GetActiveTab()->IsSplit(); }));

  // Now split. aria-haspopup should be 'true'.
  // The state update is async from the browser back to the WebUI.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(web_contents, kGetAriaHasPopup).ExtractString() ==
           "true";
  }));
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewSplitTabsBrowserTest,
                       ClickSplitTabsButtonWhileSplit) {
  WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView(browser());
  views::WebView* web_view = webui_toolbar_view->GetWebViewForTesting();
  PinButton(browser(), web_view, prefs::kPinSplitTabButton);
  EXPECT_TRUE(
      WaitForButtonVisible(web_view->GetWebContents(), kSplitTabsSelector));

  // Create a split tab group manually to simulate being in split mode.
  chrome::NewSplitTab(browser(), split_tabs::SplitTabLayout::kSideBySide,
                      split_tabs::SplitTabCreatedSource::kToolbarButton);
  auto* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_strip_model->GetActiveTab()->IsSplit(); }));

  // Click the button while in split mode using ONLY pointerdown.
  EXPECT_TRUE(
      content::ExecJs(web_view->GetWebContents(),
                      DispatchPointerEvent("pointerdown", kSplitTabsSelector)));

  // Verify no crash by ensuring we can cleanly dispatch the pointerup.
  EXPECT_TRUE(
      content::ExecJs(web_view->GetWebContents(),
                      DispatchPointerEvent("pointerup", kSplitTabsSelector)));
}

// TODO(crbug.com/524808223): Re-enable this test.
#if BUILDFLAG(IS_WIN)
#define MAYBE_VerifySplitTabLocations DISABLED_VerifySplitTabLocations
#else
#define MAYBE_VerifySplitTabLocations VerifySplitTabLocations
#endif
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewSplitTabsBrowserTest,
                       MAYBE_VerifySplitTabLocations) {
  WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView(browser());
  views::WebView* web_view = webui_toolbar_view->GetWebViewForTesting();
  PinButton(browser(), web_view, prefs::kPinSplitTabButton);
  EXPECT_TRUE(
      WaitForButtonVisible(web_view->GetWebContents(), kSplitTabsSelector));

  // Create split [A, B]. A is active.
  chrome::NewSplitTab(browser(), split_tabs::SplitTabLayout::kSideBySide,
                      split_tabs::SplitTabCreatedSource::kToolbarButton);
  auto* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_strip_model->GetActiveTab()->IsSplit(); }));

  // Verify icon is 'split-scene-right' (kEnd) because new tab is active and on
  // the right.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(web_view->GetWebContents(),
                           base::StrCat({GetButtonIconJS(kSplitTabsSelector),
                                         "?.querySelector('cr-icon')?.icon || "
                                         "''"}))
               .ExtractString() == "webui-toolbar:split_scene_right";
  }));

  // Activate the other tab (Left/Start).
  int other_index = tab_strip_model->active_index() == 0 ? 1 : 0;
  tab_strip_model->ActivateTabAt(other_index);

  // Verify icon is 'split-scene-left' (kStart).
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(web_view->GetWebContents(),
                           base::StrCat({GetButtonIconJS(kSplitTabsSelector),
                                         "?.querySelector('cr-icon')?.icon || "
                                         "''"}))
               .ExtractString() == "webui-toolbar:split_scene_left";
  }));
}

class WebUIToolbarWebViewTouchBrowserTest
    : public WebUIToolbarWebViewSplitTabsBrowserTest {
 public:
  WebUIToolbarWebViewTouchBrowserTest() = default;

  void SetUpCommandLine(base::CommandLine* command_line) override {
    WebUIToolbarWebViewSplitTabsBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitchASCII(switches::kTopChromeTouchUi,
                                    switches::kTopChromeTouchUiEnabled);
  }
};

IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewTouchBrowserTest, VerifyLayout) {
  WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView(browser());
  views::WebView* web_view = webui_toolbar_view->GetWebViewForTesting();
  content::WebContents* web_contents = web_view->GetWebContents();

  PinButton(browser(), web_view, prefs::kPinSplitTabButton);
  ASSERT_TRUE(
      WaitForButtonVisible(web_view->GetWebContents(), kSplitTabsSelector));

  // Verify CSS variables set by app.ts based on loadTimeData.
  // Toolbar button height should be 48px in touch mode (vs 34px).
  EXPECT_EQ("48px",
            content::EvalJs(web_contents, GetValueForToolbarAppCSSProperty(
                                              "--toolbar-button-height"))
                .ExtractString());

  // Toolbar icon size should be 24px in touch mode (vs 20px).
  EXPECT_EQ("24px",
            content::EvalJs(web_contents, GetValueForToolbarAppCSSProperty(
                                              "--toolbar-button-icon-size"))
                .ExtractString());

  // Spacing should be 1px.
  EXPECT_EQ("1px", content::EvalJs(web_contents,
                                   GetValueForCSSProperty(
                                       GetButtonAppJS(kSplitTabsSelector),
                                       "--split-tabs-indicator-spacing"))
                       .ExtractString());

  // Verify computed style for indicator bottom margin.
  // Formula: (48 - 24) / 2 - 1 - 2 = 9px.
  std::string get_indicator_bottom_js = base::StringPrintf(
      "window.getComputedStyle("
      "%s.shadowRoot.querySelector('.status-indicator')).bottom",
      GetButtonAppJS(kSplitTabsSelector).c_str());
  EXPECT_EQ(
      "9px",
      content::EvalJs(web_contents, get_indicator_bottom_js).ExtractString());
}

// Drops data on an empty area of the WebUI toolbar through
// `WebUIToolbarDropSimulator`.
class WebUIToolbarDropBrowserTest : public WebUIToolbarWebViewBrowserTest {
 public:
  WebUIToolbarDropBrowserTest()
      : WebUIToolbarWebViewBrowserTest(
            {features::kInitialWebUI, features::kWebUIBackForwardButton,
             features::kWebUIReloadButton},
            {}) {}

  using DragOrigin = WebUIToolbarDropSimulator::DragOrigin;

  void TearDownOnMainThread() override {
    navigation_counter_.reset();
    navigation_observer_.reset();
    drop_simulator_.reset();
    toolbar_web_contents_ = nullptr;
    WebUIToolbarWebViewBrowserTest::TearDownOnMainThread();
  }

 protected:
  content::WebContents* active_web_contents() {
    return browser()->GetTabStripModel()->GetActiveWebContents();
  }
  content::WebContents* toolbar_web_contents() { return toolbar_web_contents_; }

  // Loads a page that never navigates on its own, and finds a point on the
  // toolbar that is not covered by any control. Must be called before any
  // Simulate*Drop()/Expect*() call.
  void SetUpToolbarDropTest() {
    ASSERT_TRUE(
        ui_test_utils::NavigateToURL(browser(), GURL(url::kAboutBlankURL)));

    ui::TrackedElement* element = nullptr;
    WebUIToolbarWebView* webui_toolbar_view = nullptr;
    views::WebView* web_view = nullptr;
    ASSERT_NO_FATAL_FAILURE(SetUpWebUI(kWebUIToolbarElementIdentifier, &element,
                                       &webui_toolbar_view, &web_view,
                                       browser()));
    toolbar_web_contents_ = web_view->GetWebContents();
    content::WaitForCopyableViewInWebContents(toolbar_web_contents_);

    // Hit-test the toolbar for a point that resolves to the toolbar-app itself,
    // i.e. the empty space between controls. Drops there are handled by the
    // toolbar-app rather than by a specific control.
    gfx::PointF drop_point;
    ASSERT_TRUE(base::test::RunUntil([&]() {
      const std::string probe = content::EvalJs(toolbar_web_contents_, R"(
        (() => {
          const app = document.querySelector('toolbar-app');
          if (!app) {
            return '';
          }
          const rect = app.getBoundingClientRect();
          const y = Math.floor(rect.top + rect.height / 2);
          let start = -1;
          for (let x = Math.ceil(rect.left); x < rect.right; ++x) {
            const hit = document.elementFromPoint(x, y) === app &&
                app.shadowRoot.elementFromPoint(x, y) === app;
            if (hit && start < 0) {
              start = x;
            } else if (!hit && start >= 0) {
              return `${Math.floor((start + x - 1) / 2)},${y}`;
            }
          }
          return '';
        })();)")
                                    .ExtractString();
      std::vector<std::string> coords = base::SplitString(
          probe, ",", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
      int x = 0;
      int y = 0;
      if (coords.size() != 2 || !base::StringToInt(coords[0], &x) ||
          !base::StringToInt(coords[1], &y)) {
        return false;
      }
      drop_point = gfx::PointF(x, y);
      return true;
    }));
    drop_simulator_ = std::make_unique<WebUIToolbarDropSimulator>(
        GetWebUIToolbar(), toolbar_web_contents_);
    drop_simulator_->set_drop_point(drop_point);

    initial_tab_url_ = active_web_contents()->GetLastCommittedURL();
    navigation_counter_ =
        std::make_unique<NavigationCounter>(active_web_contents());
    navigation_observer_ = std::make_unique<content::TestNavigationObserver>(
        active_web_contents());
  }

  // Drops on the empty toolbar area. See `WebUIToolbarDropSimulator` for the
  // kinds of drop data.
  void SimulateLinkDrop(const std::string& url, DragOrigin origin) {
    drop_simulator_->SimulateLinkDrop(url, origin);
  }
  bool SimulateTextDrop(const std::string& text, DragOrigin origin) {
    return drop_simulator_->SimulateTextDrop(text, origin);
  }
  void SimulateLinkWithTextDrop(const std::string& url, DragOrigin origin) {
    drop_simulator_->SimulateLinkWithTextDrop(url, origin);
  }
  bool SimulateFileDrop(const base::FilePath& path,
                        DragOrigin origin,
                        bool drag_exited_before_drop = false) {
    return drop_simulator_->SimulateFileDrop(path, origin,
                                             drag_exited_before_drop);
  }
  bool PerformDrop(const content::DropData& drop_data,
                   bool drag_exited_before_drop) {
    return drop_simulator_->PerformDrop(drop_data, drag_exited_before_drop);
  }

  // The active tab navigated to `expected`.
  void ExpectNavigatedTo(const GURL& expected) {
    content::WebContents* active_contents = active_web_contents();
    EXPECT_TRUE(base::test::RunUntil(
        [&]() { return active_contents->GetLastCommittedURL() == expected; }));
  }

  // The active tab navigated to the default search engine's results page for
  // `query`.
  void ExpectSearchedFor(const std::string& query) {
    content::WebContents* active_contents = active_web_contents();
    const std::string search_host =
        TemplateURLServiceFactory::GetForProfile(browser()->GetProfile())
            ->GetDefaultSearchProviderOrigin()
            .host();
    EXPECT_TRUE(base::test::RunUntil([&]() {
      const GURL& url = active_contents->GetLastCommittedURL();
      return url.SchemeIs(url::kHttpsScheme) && url.host() == search_host &&
             url.path() == "/search";
    }));

    // Search terms are substituted into the query component, where
    // TemplateURLRef encodes spaces as '+'.
    std::string expected_query;
    base::ReplaceChars(query, " ", "+", &expected_query);
    EXPECT_NE(std::string_view::npos,
              active_contents->GetLastCommittedURL().query().find(
                  "q=" + expected_query));
  }

  // Nothing happened at all: no navigation, including no redirect to
  // about:blank#blocked.
  void ExpectDropIgnored() {
    navigation_counter_->WaitForNoNavigations();
    EXPECT_EQ(initial_tab_url_, active_web_contents()->GetLastCommittedURL());
  }

  // Waits for the navigation triggered by the drop and returns its initiator.
  std::optional<url::Origin> WaitForDropNavigationInitiator() {
    navigation_observer_->Wait();
    return navigation_observer_->last_initiator_origin();
  }

 private:
  raw_ptr<content::WebContents> toolbar_web_contents_ = nullptr;
  std::unique_ptr<WebUIToolbarDropSimulator> drop_simulator_;
  GURL initial_tab_url_;
  std::unique_ptr<NavigationCounter> navigation_counter_;
  std::unique_ptr<content::TestNavigationObserver> navigation_observer_;
};

IN_PROC_BROWSER_TEST_F(WebUIToolbarDropBrowserTest, DropPlainText_FromWebPage) {
  ASSERT_NO_FATAL_FAILURE(SetUpToolbarDropTest());
  SimulateTextDrop("hello world", DragOrigin::kWebPage);

  ExpectSearchedFor("hello world");
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarDropBrowserTest, DropPlainText_FromOs) {
  ASSERT_NO_FATAL_FAILURE(SetUpToolbarDropTest());
  SimulateTextDrop("hello world", DragOrigin::kOs);

  ExpectSearchedFor("hello world");
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarDropBrowserTest, DropUrlText_FromWebPage) {
  ASSERT_NO_FATAL_FAILURE(SetUpToolbarDropTest());
  const GURL url("https://www.example.test/");
  SimulateTextDrop(url.spec(), DragOrigin::kWebPage);

  ExpectNavigatedTo(url);
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarDropBrowserTest, DropUrlLink_FromWebPage) {
  ASSERT_NO_FATAL_FAILURE(SetUpToolbarDropTest());
  const GURL url("https://www.example.test/");
  SimulateLinkDrop(url.spec(), DragOrigin::kWebPage);

  ExpectNavigatedTo(url);
}

// Dragging a real link produces both `text/uri-list` and `text/plain` holding
// the same URL. The link must win, so it is navigated to rather than searched
// for.
IN_PROC_BROWSER_TEST_F(WebUIToolbarDropBrowserTest,
                       DropUrlLinkWithTextFallback_FromWebPage) {
  ASSERT_NO_FATAL_FAILURE(SetUpToolbarDropTest());
  const GURL link("https://www.example.test/");
  SimulateLinkWithTextDrop(link.spec(), DragOrigin::kWebPage);

  ExpectNavigatedTo(link);
}

// A link longer than the URLs that may be sent over Mojo, e.g. a large data:
// URL, is read by the browser from the drag, rather than getting the toolbar
// renderer killed for a bad Mojo message. A web page may not open a data: URL
// this way, so the drop is ignored.
IN_PROC_BROWSER_TEST_F(WebUIToolbarDropBrowserTest, DropLargeLink_FromWebPage) {
  ASSERT_NO_FATAL_FAILURE(SetUpToolbarDropTest());
  content::RenderFrameHostWrapper rfh(
      toolbar_web_contents()->GetPrimaryMainFrame());
  content::RenderProcessHostBadMojoMessageWaiter kill_waiter(rfh->GetProcess());

  SimulateLinkDrop("data:text/plain," + std::string(url::kMaxURLChars, 'a'),
                   DragOrigin::kWebPage);

  ExpectDropIgnored();
  EXPECT_TRUE(!rfh.IsDestroyed() && rfh->IsRenderFrameLive())
      << *kill_waiter.Wait();
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarDropBrowserTest, DropUrlText_FromOs) {
  ASSERT_NO_FATAL_FAILURE(SetUpToolbarDropTest());
  const GURL url("https://www.example.test/");
  SimulateTextDrop(url.spec(), DragOrigin::kOs);

  ExpectNavigatedTo(url);
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarDropBrowserTest, DropFile_FromOs) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  const base::FilePath file_path = temp_dir.GetPath().AppendASCII("test.html");
  ASSERT_TRUE(base::WriteFile(file_path, "<html><body>test</body></html>"));
  ASSERT_NO_FATAL_FAILURE(SetUpToolbarDropTest());
  SimulateFileDrop(file_path, DragOrigin::kOs);

#if BUILDFLAG(IS_CHROMEOS)
  // ChromeOS cannot tell an OS-local drag from a renderer drag, so it treats
  // every drag as renderer-originated (b/256022714). The dragged file path is
  // then never cached, leaving the drop with nothing to act on.
  ExpectDropIgnored();
#else
  ExpectNavigatedTo(net::FilePathToFileURL(file_path));
#endif
}

// A web page must not be able to open a local file by dragging it onto the
// toolbar. The renderer never sees files from a web page drag, so the toolbar
// refuses the drag outright.
IN_PROC_BROWSER_TEST_F(WebUIToolbarDropBrowserTest, DropFile_FromWebPage) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  const base::FilePath file_path =
      temp_dir.GetPath().AppendASCII("secret.html");
  ASSERT_TRUE(base::WriteFile(file_path, "<html><body>secret</body></html>"));
  ASSERT_NO_FATAL_FAILURE(SetUpToolbarDropTest());
  EXPECT_FALSE(SimulateFileDrop(file_path, DragOrigin::kWebPage));

  ExpectDropIgnored();
}

// Leaving the toolbar clears the dragged file cached by the drag update, so a
// drop that lands afterwards has nothing to open.
IN_PROC_BROWSER_TEST_F(WebUIToolbarDropBrowserTest,
                       DropFile_FromOs_IgnoredAfterDragExit) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  const base::FilePath file_path = temp_dir.GetPath().AppendASCII("test.html");
  ASSERT_TRUE(base::WriteFile(file_path, "<html><body>test</body></html>"));
  ASSERT_NO_FATAL_FAILURE(SetUpToolbarDropTest());
  ASSERT_TRUE(SimulateFileDrop(file_path, DragOrigin::kOs,
                               /*drag_exited_before_drop=*/true));

  ExpectDropIgnored();
}

// Like DropFile_FromOs_IgnoredAfterDragExit, leaving the toolbar clears the
// URL recorded by the drag update, so a link drop that lands afterwards has
// nothing to open.
IN_PROC_BROWSER_TEST_F(WebUIToolbarDropBrowserTest,
                       DropUrlLink_FromOs_IgnoredAfterDragExit) {
  ASSERT_NO_FATAL_FAILURE(SetUpToolbarDropTest());
  content::DropData drop_data;
  drop_data.url_infos.emplace_back(GURL("https://www.example.test/"),
                                   std::u16string());
  ASSERT_TRUE(PerformDrop(drop_data, /*drag_exited_before_drop=*/true));

  ExpectDropIgnored();
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarDropBrowserTest, DropFilePath_FromWebPage) {
  ASSERT_NO_FATAL_FAILURE(SetUpToolbarDropTest());
  SimulateTextDrop("file:///tmp/secret.html", DragOrigin::kWebPage);

  ExpectDropIgnored();
}

// A web page cannot point the browser at a local file through `text/plain`
// (see DropFilePath_FromWebPage), but it can through a link. This asymmetry
// replicates the native Views behavior and is deliberate.
IN_PROC_BROWSER_TEST_F(WebUIToolbarDropBrowserTest, DropFileLink_FromWebPage) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  const base::FilePath file_path = temp_dir.GetPath().AppendASCII("test.html");
  ASSERT_TRUE(base::WriteFile(file_path, "<html><body>test</body></html>"));
  const GURL file_url = net::FilePathToFileURL(file_path);
  ASSERT_NO_FATAL_FAILURE(SetUpToolbarDropTest());
  SimulateLinkDrop(file_url.spec(), DragOrigin::kWebPage);

  ExpectNavigatedTo(file_url);
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarDropBrowserTest, DropFilePath_FromOs) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  const base::FilePath file_path = temp_dir.GetPath().AppendASCII("test.html");
  ASSERT_TRUE(base::WriteFile(file_path, "<html><body>test</body></html>"));
  const GURL file_url = net::FilePathToFileURL(file_path);
  ASSERT_NO_FATAL_FAILURE(SetUpToolbarDropTest());

  // ChromeOS synthesizes the `file:` URL, and `file:` is allowed even though
  // every ChromeOS drag is treated as renderer-originated (b/256022714).
  SimulateTextDrop(file_url.spec(), DragOrigin::kOs);

  ExpectNavigatedTo(file_url);
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarDropBrowserTest,
                       DropJavaScriptText_FromWebPage) {
  ASSERT_NO_FATAL_FAILURE(SetUpToolbarDropTest());
  ASSERT_EQ("", content::EvalJs(active_web_contents(), "document.title"));
  SimulateTextDrop("javascript:void(document.title='PWNED')",
                   DragOrigin::kWebPage);

  ExpectDropIgnored();
  EXPECT_EQ("", content::EvalJs(active_web_contents(), "document.title"));
}

// A nested pseudo-scheme must not survive a second round of unwrapping.
IN_PROC_BROWSER_TEST_F(WebUIToolbarDropBrowserTest,
                       DropNestedJavaScriptText_FromWebPage) {
  ASSERT_NO_FATAL_FAILURE(SetUpToolbarDropTest());
  ASSERT_EQ("", content::EvalJs(active_web_contents(), "document.title"));
  SimulateTextDrop("javascript:javascript:void(document.title='PWNED')",
                   DragOrigin::kWebPage);

  ExpectDropIgnored();
  EXPECT_EQ("", content::EvalJs(active_web_contents(), "document.title"));
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarDropBrowserTest,
                       DropJavaScriptLink_FromWebPage) {
  ASSERT_NO_FATAL_FAILURE(SetUpToolbarDropTest());
  ASSERT_EQ("", content::EvalJs(active_web_contents(), "document.title"));
  SimulateLinkDrop("javascript:void(document.title='PWNED')",
                   DragOrigin::kWebPage);

  ExpectDropIgnored();
  EXPECT_EQ("", content::EvalJs(active_web_contents(), "document.title"));
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarDropBrowserTest,
                       DropNestedJavaScriptLink_FromWebPage) {
  ASSERT_NO_FATAL_FAILURE(SetUpToolbarDropTest());
  ASSERT_EQ("", content::EvalJs(active_web_contents(), "document.title"));
  SimulateLinkDrop("javascript:javascript:void(document.title='PWNED')",
                   DragOrigin::kWebPage);

  ExpectDropIgnored();
  EXPECT_EQ("", content::EvalJs(active_web_contents(), "document.title"));
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarDropBrowserTest, DropJavaScriptText_FromOs) {
  ASSERT_NO_FATAL_FAILURE(SetUpToolbarDropTest());
  ASSERT_EQ("", content::EvalJs(active_web_contents(), "document.title"));
  SimulateTextDrop("javascript:void(document.title='PWNED')", DragOrigin::kOs);

  ExpectDropIgnored();
  EXPECT_EQ("", content::EvalJs(active_web_contents(), "document.title"));
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarDropBrowserTest,
                       DropPrivilegedUrlText_FromWebPage) {
  ASSERT_NO_FATAL_FAILURE(SetUpToolbarDropTest());
  SimulateTextDrop("chrome://version/", DragOrigin::kWebPage);

  ExpectDropIgnored();
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarDropBrowserTest,
                       DropPrivilegedUrlLink_FromWebPage) {
  ASSERT_NO_FATAL_FAILURE(SetUpToolbarDropTest());
  SimulateLinkDrop("chrome://version/", DragOrigin::kWebPage);

  ExpectDropIgnored();
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarDropBrowserTest,
                       DropPrivilegedUrlText_FromOs) {
  ASSERT_NO_FATAL_FAILURE(SetUpToolbarDropTest());
  const GURL url("chrome://version/");
  SimulateTextDrop(url.spec(), DragOrigin::kOs);

#if BUILDFLAG(IS_CHROMEOS)
  // ChromeOS cannot tell an OS-local drag from a renderer drag, so it treats
  // every drag as renderer-originated (b/256022714), which rejects privileged
  // schemes whether or not a URL was synthesized.
  ExpectDropIgnored();
#else
  ExpectNavigatedTo(url);
#endif
}

// A link dropped from a web page must keep the page as the navigation
// initiator, as native Views does, so the navigation is not treated as
// user-typed (b/563340726).
IN_PROC_BROWSER_TEST_F(WebUIToolbarDropBrowserTest,
                       DropUrlLink_FromWebPage_HasOpaqueInitiator) {
  ASSERT_NO_FATAL_FAILURE(SetUpToolbarDropTest());
  const GURL url("https://www.example.test/");
  SimulateLinkDrop(url.spec(), DragOrigin::kWebPage);

  const std::optional<url::Origin> initiator = WaitForDropNavigationInitiator();
  EXPECT_EQ(url, active_web_contents()->GetLastCommittedURL());
  ASSERT_TRUE(initiator.has_value());
  EXPECT_TRUE(initiator->opaque());
}

// Same as DropUrlLink_FromWebPage_HasOpaqueInitiator, for text that is resolved
// into a search (b/563340726).
IN_PROC_BROWSER_TEST_F(WebUIToolbarDropBrowserTest,
                       DropPlainText_FromWebPage_HasOpaqueInitiator) {
  ASSERT_NO_FATAL_FAILURE(SetUpToolbarDropTest());
  SimulateTextDrop("hello world", DragOrigin::kWebPage);

  const std::optional<url::Origin> initiator = WaitForDropNavigationInitiator();
  ASSERT_TRUE(initiator.has_value());
  EXPECT_TRUE(initiator->opaque());
}

// A drop from outside the browser is a user action, so it has no initiator.
IN_PROC_BROWSER_TEST_F(WebUIToolbarDropBrowserTest,
                       DropUrlText_FromOs_HasNoInitiator) {
  ASSERT_NO_FATAL_FAILURE(SetUpToolbarDropTest());
  const GURL url("https://www.example.test/");
  SimulateTextDrop(url.spec(), DragOrigin::kOs);

  const std::optional<url::Origin> initiator = WaitForDropNavigationInitiator();
  EXPECT_EQ(url, active_web_contents()->GetLastCommittedURL());
#if BUILDFLAG(IS_CHROMEOS)
  // ChromeOS treats every drag as renderer-originated (b/256022714).
  ASSERT_TRUE(initiator.has_value());
  EXPECT_TRUE(initiator->opaque());
#else
  EXPECT_FALSE(initiator.has_value());
#endif
}

namespace {

// JavaScript to retrieve the extensions button tooltip from the WebUI toolbar.
constexpr char kGetExtensionsButtonTooltipScript[] = R"(
(() => {
  const app = document.querySelector('toolbar-app');
  if (!app) return null;
  const extensionsContainer = app.shadowRoot.querySelector('#extensions');
  if (!extensionsContainer) return null;
  // Verify that the divider separating extensions from the rest of the toolbar
  // is present.
  const divider =
      extensionsContainer.shadowRoot.querySelector('toolbar-divider');
  if (!divider) return null;
  const extensionElements = extensionsContainer.shadowRoot
      .querySelectorAll('webui-toolbar-extension');
  const button = Array.from(extensionElements).find(
      el => !!el.state.id.extensionsMenuButton);
  if (!button) return null;
  return button.state.tooltip;
})();
)";

}  // namespace

IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewBrowserTest, LoadExtension) {
  ASSERT_TRUE(embedded_test_server()->Start());

  GURL allowed_url =
      embedded_test_server()->GetURL("allowed.com", "/title1.html");
  GURL default_url =
      embedded_test_server()->GetURL("default.com", "/title1.html");

  // Start at allowed site.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), allowed_url));

  ui::TrackedElement* element = nullptr;
  WebUIToolbarWebView* webui_toolbar_view = nullptr;
  views::WebView* web_view = nullptr;
  ASSERT_NO_FATAL_FAILURE(SetUpWebUI(kWebUIToolbarElementIdentifier, &element,
                                     &webui_toolbar_view, &web_view,
                                     browser()));
  content::WebContents* web_contents = web_view->GetWebContents();

  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  scoped_refptr<const extensions::Extension> extension =
      LoadAndPinExtension(temp_dir, /*has_background_script=*/false);
  ASSERT_TRUE(extension);

  auto wait_for_extensions_button_tooltip =
      [&](std::string_view expected_tooltip) {
        return base::test::RunUntil([&]() {
          return content::EvalJs(web_contents,
                                 kGetExtensionsButtonTooltipScript) ==
                 expected_tooltip;
        });
      };

  // Verify extensions button (puzzle piece) is present and has "has access"
  // tooltip. Also verify divider is present.
  EXPECT_TRUE(
      wait_for_extensions_button_tooltip("Extensions allowed on this site"));

  // Navigate to default.com (extension has no host permissions for it).
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), default_url));

  // Verify extensions button tooltip changes to "Extensions" (kDefault).
  EXPECT_TRUE(wait_for_extensions_button_tooltip("Extensions"));

  // Navigate to chrome://version (restricted site).
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL("chrome://version")));

  // Verify extensions button tooltip changes to "Extensions not allowed on this
  // site" (kAllExtensionsBlocked).
  EXPECT_TRUE(wait_for_extensions_button_tooltip(
      "Extensions not allowed on this site"));

  // Navigate to chrome://newtab (NTP).
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(),
                                           GURL(chrome::kChromeUINewTabURL)));

  // Verify extensions button tooltip changes to "Extensions not allowed on this
  // site" (kAllExtensionsBlocked).
  EXPECT_TRUE(wait_for_extensions_button_tooltip(
      "Extensions not allowed on this site"));

  // Navigate to default.com where extensions are allowed, but no extension has
  // host permissions for it.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), default_url));

  // Verify extensions button tooltip changes from "Extensions not allowed on
  // this site" to "Extensions" (kDefault).
  EXPECT_TRUE(wait_for_extensions_button_tooltip("Extensions"));

  // Navigate back to allowed.com.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), allowed_url));

  // Verify extensions button tooltip changes back to "Extensions allowed on
  // this site" (kAnyExtensionHasAccess).
  EXPECT_TRUE(
      wait_for_extensions_button_tooltip("Extensions allowed on this site"));
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewBrowserTest, ExtensionAnchoring) {
  ASSERT_TRUE(embedded_test_server()->Start());

  GURL allowed_url =
      embedded_test_server()->GetURL("allowed.com", "/title1.html");

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), allowed_url));

  ui::TrackedElement* element = nullptr;
  WebUIToolbarWebView* webui_toolbar_view = nullptr;
  views::WebView* web_view = nullptr;
  ASSERT_NO_FATAL_FAILURE(SetUpWebUI(kWebUIToolbarElementIdentifier, &element,
                                     &webui_toolbar_view, &web_view,
                                     browser()));
  content::WebContents* web_contents = web_view->GetWebContents();

  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  scoped_refptr<const extensions::Extension> extension = LoadAndPinExtension(
      temp_dir, /*has_background_script=*/false, /*has_popup=*/true);
  ASSERT_TRUE(extension);

  std::string extension_id = extension->id();

  auto* container = static_cast<WebUIToolbarExtensionsContainer*>(
      ExtensionsContainer::From(*browser()));
  ASSERT_TRUE(container);

  // Verify that appropriate anchors become available.
  EXPECT_TRUE(container->GetExtensionAnchor(extension_id));
  EXPECT_TRUE(container->GetExtensionAnchor(""));

  // Verify anchors can be found programmatically.
  ui::TrackedElement* ext_anchor = container->GetExtensionAnchor(extension_id);
  ASSERT_NE(ext_anchor, nullptr);
  EXPECT_EQ(ext_anchor->identifier(), kToolbarActionViewElementId);
  EXPECT_EQ(ext_anchor->GetSecondaryIdentifier(), "ext:" + extension_id);

  ui::TrackedElement* puzzle_anchor = container->GetExtensionAnchor("");
  ASSERT_NE(puzzle_anchor, nullptr);
  EXPECT_EQ(puzzle_anchor->identifier(), kExtensionsMenuButtonElementId);
  EXPECT_EQ(puzzle_anchor->GetSecondaryIdentifier(), "ext:");

  // 1. Left click on extension icon (opens popup).
  {
    LeftClickExtensionButton(web_contents, extension_id);

    EXPECT_TRUE(base::test::RunUntil([&]() {
      return ExtensionPopup::last_popup_for_testing() != nullptr &&
             ExtensionPopup::last_popup_for_testing()->GetWidget()->IsVisible();
    }));
    views::BubbleDialogDelegate* popup_bubble =
        ExtensionPopup::last_popup_for_testing();
    ASSERT_TRUE(popup_bubble);
    EXPECT_TRUE(popup_bubble->IsSameAnchor(
        views::BubbleAnchor(container->GetExtensionAnchor(extension_id))));
    EXPECT_EQ(popup_bubble->GetAnchorRect(),
              container->GetExtensionAnchor(extension_id)->GetScreenBounds());

    // Hide active popup before proceeding.
    container->HideActivePopup();
    EXPECT_TRUE(base::test::RunUntil(
        [&]() { return ExtensionPopup::last_popup_for_testing() == nullptr; }));
  }

  // 2. Right click on extension icon (opens context menu).
  {
    EXPECT_FALSE(container->context_menu_);
    RightClickExtensionButton(web_contents, extension_id);

    EXPECT_TRUE(base::test::RunUntil(
        [&]() { return container->context_menu_ != nullptr; }));

    // Close context menu.
    container->OnContextMenuClosedFromToolbar();
  }

  // 3. Left click on extensions icon (puzzle piece, opens menu).
  {
    auto* coordinator = container->extensions_menu_coordinator_.get();
    ASSERT_TRUE(coordinator);
    EXPECT_FALSE(coordinator->IsShowing());

    LeftClickExtensionButton(web_contents, "");

    EXPECT_TRUE(
        base::test::RunUntil([&]() { return coordinator->IsShowing(); }));
    views::Widget* menu_widget = coordinator->GetExtensionsMenuWidget();
    ASSERT_TRUE(menu_widget);
    views::BubbleDialogDelegate* menu_bubble =
        menu_widget->widget_delegate()->AsBubbleDialogDelegate();
    ASSERT_TRUE(menu_bubble);
    EXPECT_TRUE(menu_bubble->IsSameAnchor(
        views::BubbleAnchor(container->GetExtensionsMenuButtonAnchor())));
    EXPECT_EQ(menu_bubble->GetAnchorRect(),
              container->GetExtensionsMenuButtonAnchor()->GetScreenBounds());

    // Toggle menu off.
    LeftClickExtensionButton(web_contents, "");

    EXPECT_TRUE(
        base::test::RunUntil([&]() { return !coordinator->IsShowing(); }));
  }
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewBrowserTest, RequestAccessButton) {
  ASSERT_TRUE(embedded_test_server()->Start());

  GURL allowed_url =
      embedded_test_server()->GetURL("allowed.com", "/title1.html");

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), allowed_url));

  ui::TrackedElement* element = nullptr;
  WebUIToolbarWebView* webui_toolbar_view = nullptr;
  views::WebView* web_view = nullptr;
  ASSERT_NO_FATAL_FAILURE(SetUpWebUI(kWebUIToolbarElementIdentifier, &element,
                                     &webui_toolbar_view, &web_view,
                                     browser()));
  content::WebContents* web_contents = web_view->GetWebContents();

  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  scoped_refptr<const extensions::Extension> extension = LoadAndPinExtension(
      temp_dir, /*has_background_script=*/false, /*has_popup=*/true);
  ASSERT_TRUE(extension);

  extensions::PermissionsManagerWaiter permissions_waiter(
      extensions::PermissionsManager::Get(browser()->GetProfile()));
  extensions::ScriptingPermissionsModifier(browser()->GetProfile(), extension)
      .SetWithholdHostPermissions(true);
  permissions_waiter.WaitForExtensionPermissionsUpdate();

  auto* container = static_cast<WebUIToolbarExtensionsContainer*>(
      ExtensionsContainer::From(*browser()));
  ASSERT_TRUE(container);

  // Request access button should not be visible yet.
  EXPECT_FALSE(
      container->GetExtensionAnchor(kExtensionsRequestAccessButtonActionId));

  // Add host access request for the extension on the active tab.
  content::WebContents* active_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  int tab_id = extensions::ExtensionTabUtil::GetTabId(active_contents);
  extensions::PermissionsManager::Get(browser()->GetProfile())
      ->AddHostAccessRequest(active_contents, tab_id, *extension);

  // Verify request access button becomes visible and anchorable.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return container->GetExtensionAnchor(
               kExtensionsRequestAccessButtonActionId) != nullptr;
  }));

  ui::TrackedElement* req_anchor =
      container->GetExtensionAnchor(kExtensionsRequestAccessButtonActionId);
  ASSERT_NE(req_anchor, nullptr);
  EXPECT_EQ(req_anchor->identifier(), kExtensionsRequestAccessButtonElementId);

  ASSERT_TRUE(container->request_access_button_);
  EXPECT_EQ(container->request_access_button_->flat_edge,
            extensions_bar::mojom::FlatEdge::kEnd);
  EXPECT_EQ(
      container->request_access_button_->text,
      l10n_util::GetStringFUTF16Int(IDS_EXTENSIONS_REQUEST_ACCESS_BUTTON, 1));

  // Pressing the button with a stale sequence number, as would happen if the
  // button's state changed while the press was in flight, does nothing.
  container->ExecuteUserAction(
      extensions_bar::mojom::ExtensionActionId::NewRequestAccessButton(
          container->request_access_sequence_number_ - 1));
  EXPECT_FALSE(container->IsRequestAccessButtonShowingConfirmation());

  // Pressing the button right after it was shown, changed or moved, as would
  // happen if a click was aimed at whatever occupied its spot a moment ago,
  // does nothing.
  container->request_access_input_protector_.MaybeUpdateViewProtectedTimeStamp(
      /*force=*/true);
  container->ExecuteUserAction(
      extensions_bar::mojom::ExtensionActionId::NewRequestAccessButton(
          container->request_access_sequence_number_));
  EXPECT_FALSE(container->IsRequestAccessButtonShowingConfirmation());

  // Clear the protection so that the following click isn't dropped for having
  // been made too soon after the button appeared.
  container->request_access_input_protector_.ResetForTesting();

  // Click on request access button in WebUI.
  LeftClickExtensionButton(web_contents,
                           kExtensionsRequestAccessButtonActionId);

  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return container->IsRequestAccessButtonShowingConfirmation(); }));
  EXPECT_EQ(container->request_access_button_->text,
            l10n_util::GetStringUTF16(
                IDS_EXTENSIONS_REQUEST_ACCESS_BUTTON_DISMISSED_TEXT));

  // Collapse confirmation.
  container->CollapseConfirmation();
  EXPECT_FALSE(container->IsRequestAccessButtonShowingConfirmation());
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewBrowserTest, ShowWidgetForExtension) {
  ASSERT_TRUE(embedded_test_server()->Start());

  GURL allowed_url =
      embedded_test_server()->GetURL("allowed.com", "/title1.html");

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), allowed_url));

  ui::TrackedElement* element = nullptr;
  WebUIToolbarWebView* webui_toolbar_view = nullptr;
  views::WebView* web_view = nullptr;
  ASSERT_NO_FATAL_FAILURE(SetUpWebUI(kWebUIToolbarElementIdentifier, &element,
                                     &webui_toolbar_view, &web_view,
                                     browser()));

  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  // Load a test extension, but do NOT pin it.
  scoped_refptr<const extensions::Extension> extension = LoadExtension(
      temp_dir, /*has_background_script=*/false, /*has_popup=*/true);
  ASSERT_TRUE(extension);
  std::string extension_id = extension->id();

  auto* container = static_cast<WebUIToolbarExtensionsContainer*>(
      ExtensionsContainer::From(*browser()));
  ASSERT_TRUE(container);

  // Since it's not pinned, it should not be visible.
  EXPECT_FALSE(container->IsActionVisibleOnToolbar(extension_id));

  // Create a dummy widget to show.
  std::unique_ptr<ui::DialogModel> dialog_model =
      ui::DialogModel::Builder()
          .SetTitle(u"Title")
          .DisableCloseOnDeactivate()
          .Build();
  views::View* default_anchor = BrowserView::GetBrowserViewForBrowser(browser())
                                    ->GetWidget()
                                    ->GetRootView();
  auto bubble = std::make_unique<views::BubbleDialogModelHost>(
      std::move(dialog_model), default_anchor, views::BubbleBorder::TOP_RIGHT);
  std::unique_ptr<views::Widget> widget =
      views::BubbleDialogDelegate::CreateBubble(bubble.release());

  // Show widget for extension.
  container->ShowWidgetForExtension(widget.get(), extension_id);

  // It should force visibility.
  EXPECT_TRUE(container->IsActionVisibleOnToolbar(extension_id));

  auto iter = std::ranges::find(
      container->anchored_widgets_, extension_id,
      &WebUIToolbarExtensionsContainer::AnchoredWidget::extension_id);
  ASSERT_NE(iter, container->anchored_widgets_.end());
  views::Widget* const bubble_widget = iter->widget.get();
  ASSERT_TRUE(bubble_widget);
  EXPECT_EQ(widget.get(), bubble_widget);
  views::test::WidgetVisibleWaiter(bubble_widget).Wait();

  views::BubbleDialogDelegate* bubble_delegate =
      bubble_widget->widget_delegate()->AsBubbleDialogDelegate();
  ASSERT_TRUE(bubble_delegate);

  ui::TrackedElement* expected_anchor =
      container->GetExtensionAnchor(extension_id);
  ASSERT_TRUE(expected_anchor);
  EXPECT_TRUE(
      bubble_delegate->IsSameAnchor(views::BubbleAnchor(expected_anchor)));

  EXPECT_TRUE(container->IsActionVisibleOnToolbar(extension_id));

  // Close the widget.
  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
  bubble_widget->CloseWithReason(
      views::Widget::ClosedReason::kCloseButtonClicked);
  destroyed_waiter.Wait();

  // It should not be visible anymore.
  EXPECT_FALSE(container->IsActionVisibleOnToolbar(extension_id));
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewBrowserTest,
                       ShowWidgetForExtension_NoAction) {
  ASSERT_TRUE(embedded_test_server()->Start());

  GURL allowed_url =
      embedded_test_server()->GetURL("allowed.com", "/title1.html");

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), allowed_url));

  ui::TrackedElement* element = nullptr;
  WebUIToolbarWebView* webui_toolbar_view = nullptr;
  views::WebView* web_view = nullptr;
  ASSERT_NO_FATAL_FAILURE(SetUpWebUI(kWebUIToolbarElementIdentifier, &element,
                                     &webui_toolbar_view, &web_view,
                                     browser()));

  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir enabled_temp_dir;
  ASSERT_TRUE(enabled_temp_dir.CreateUniqueTempDir());
  base::ScopedTempDir disabled_temp_dir;
  ASSERT_TRUE(disabled_temp_dir.CreateUniqueTempDir());

  // Load an enabled extension so the extensions menu button (puzzle piece) is
  // shown on the toolbar.
  scoped_refptr<const extensions::Extension> enabled_extension = LoadExtension(
      enabled_temp_dir, /*has_background_script=*/false, /*has_popup=*/true);
  ASSERT_TRUE(enabled_extension);

  // Load a second unpinned extension and disable it so it has no toolbar
  // action.
  scoped_refptr<const extensions::Extension> disabled_extension = LoadExtension(
      disabled_temp_dir, /*has_background_script=*/false, /*has_popup=*/true);
  ASSERT_TRUE(disabled_extension);
  const std::string disabled_extension_id = disabled_extension->id();
  extensions::ExtensionRegistrar::Get(browser()->GetProfile())
      ->DisableExtension(disabled_extension_id,
                         {extensions::disable_reason::DISABLE_USER_ACTION});

  auto* container = static_cast<WebUIToolbarExtensionsContainer*>(
      ExtensionsContainer::From(*browser()));
  ASSERT_TRUE(container);
  EXPECT_FALSE(container->GetActionForId(disabled_extension_id));
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return container->GetExtensionAnchor("") != nullptr; }));

  // Create a dummy widget to show.
  std::unique_ptr<ui::DialogModel> dialog_model =
      ui::DialogModel::Builder()
          .SetTitle(u"Title")
          .DisableCloseOnDeactivate()
          .Build();
  views::View* default_anchor = BrowserView::GetBrowserViewForBrowser(browser())
                                    ->GetWidget()
                                    ->GetRootView();
  auto bubble = std::make_unique<views::BubbleDialogModelHost>(
      std::move(dialog_model), default_anchor, views::BubbleBorder::TOP_RIGHT);
  std::unique_ptr<views::Widget> widget =
      views::BubbleDialogDelegate::CreateBubble(bubble.release());

  // Show widget for the disabled extension. It should fall back to anchoring
  // to the extensions menu button (puzzle piece) rather than crashing.
  container->ShowWidgetForExtension(widget.get(), disabled_extension_id);

  auto iter = std::ranges::find(
      container->anchored_widgets_, disabled_extension_id,
      &WebUIToolbarExtensionsContainer::AnchoredWidget::extension_id);
  ASSERT_NE(iter, container->anchored_widgets_.end());
  views::Widget* const bubble_widget = iter->widget.get();
  ASSERT_EQ(widget.get(), bubble_widget);
  views::test::WidgetVisibleWaiter(bubble_widget).Wait();

  views::BubbleDialogDelegate* bubble_delegate =
      bubble_widget->widget_delegate()->AsBubbleDialogDelegate();
  ASSERT_TRUE(bubble_delegate);

  ui::TrackedElement* expected_anchor = container->GetExtensionAnchor("");
  ASSERT_TRUE(expected_anchor);
  EXPECT_EQ(expected_anchor->identifier(), kExtensionsMenuButtonElementId);
  EXPECT_TRUE(
      bubble_delegate->IsSameAnchor(views::BubbleAnchor(expected_anchor)));

  // Close the widget and verify cleanup.
  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
  bubble_widget->CloseWithReason(
      views::Widget::ClosedReason::kCloseButtonClicked);
  destroyed_waiter.Wait();
  EXPECT_TRUE(container->anchored_widgets_.empty());
}

// Tests that the callback passed to PopOutAction() isn't run until the popped
// out extension's button is shown, and that showing another extension's button
// doesn't cause it to run early.
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewBrowserTest,
                       PopOutActionWaitsForPoppedOutActionAnchor) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  // Load an extension, but don't pin it, so its button isn't shown.
  scoped_refptr<const extensions::Extension> extension =
      LoadExtension(temp_dir);
  ASSERT_TRUE(extension);
  const std::string extension_id = extension->id();

  auto* container = static_cast<WebUIToolbarExtensionsContainer*>(
      ExtensionsContainer::From(*browser()));
  ASSERT_TRUE(container);
  ASSERT_FALSE(container->GetExtensionAnchor(extension_id));

  base::test::TestFuture<void> future;
  // This results in a message being sent to the WebUI renderer to make the
  // button visible.
  container->PopOutAction(
      extension_id, base::BindLambdaForTesting([&]() {
        EXPECT_TRUE(container->GetExtensionAnchor(extension_id));
        future.SetValue();
      }));
  // The button is shown asynchronously by the renderer, so the callback
  // shouldn't have been run yet.
  EXPECT_FALSE(future.IsReady());

  // Showing another extension's button should not run the callback, since the
  // popped out extension's button still hasn't been shown. All extension
  // buttons share an ElementIdentifier, so this does wake up the logic waiting
  // for the popped out extension's button, which should then resume waiting.
  {
    ui::test::TestElement other_element(
        kToolbarActionViewElementId,
        BrowserElements::From(browser())->GetContext(),
        WebUIToolbarExtensionsContainer::GetSecondaryElementId("other"));
    other_element.Show();
    EXPECT_FALSE(future.IsReady());
  }

  // The callback should be run once the WebUI renderer has drawn the
  // extension's button, and the browser has been informed it's being shown.
  EXPECT_TRUE(future.Wait());

  container->UndoPopOut();
}

// Tests that the callback passed to PopOutAction() is run synchronously if the
// extension's button is already shown.
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewBrowserTest,
                       PopOutActionAnchorAlreadyShown) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  // Pinning the extension shows its button.
  scoped_refptr<const extensions::Extension> extension =
      LoadAndPinExtension(temp_dir);
  ASSERT_TRUE(extension);
  const std::string extension_id = extension->id();

  auto* container = static_cast<WebUIToolbarExtensionsContainer*>(
      ExtensionsContainer::From(*browser()));
  ASSERT_TRUE(container);
  ASSERT_TRUE(container->GetExtensionAnchor(extension_id));
  // PopOutAction() also waits for the extensions menu button, so it must be
  // shown for the callback to be run synchronously.
  ASSERT_TRUE(container->GetExtensionAnchor(""));

  base::test::TestFuture<void> future;
  container->PopOutAction(extension_id, future.GetCallback());
  EXPECT_TRUE(future.IsReady());

  container->UndoPopOut();
}

// Tests that the callback passed to PopOutAction() doesn't wait for other
// extensions' buttons to be shown.
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewBrowserTest,
                       PopOutActionDoesNotWaitForOtherActions) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir1;
  base::ScopedTempDir temp_dir2;
  ASSERT_TRUE(temp_dir1.CreateUniqueTempDir());
  ASSERT_TRUE(temp_dir2.CreateUniqueTempDir());
  scoped_refptr<const extensions::Extension> extension1 =
      LoadAndPinExtension(temp_dir1);
  ASSERT_TRUE(extension1);
  scoped_refptr<const extensions::Extension> extension2 =
      LoadExtension(temp_dir2);
  ASSERT_TRUE(extension2);

  auto* container = static_cast<WebUIToolbarExtensionsContainer*>(
      ExtensionsContainer::From(*browser()));
  ASSERT_TRUE(container);
  ASSERT_TRUE(container->GetExtensionAnchor(extension1->id()));

  // Pin the second extension. Its button is shown asynchronously by the
  // renderer, so it won't have been registered yet.
  ToolbarActionsModel::Get(browser()->GetProfile())
      ->SetActionVisibility(extension2->id(), true);
  ASSERT_FALSE(container->GetExtensionAnchor(extension2->id()));

  // Popping out the first extension, whose button is already shown, should
  // run the callback synchronously.
  base::test::TestFuture<void> future;
  container->PopOutAction(extension1->id(), future.GetCallback());
  EXPECT_TRUE(future.IsReady());

  container->UndoPopOut();
}

// Tests that a pending PopOutAction() callback is run if the pop out is undone
// before the extension's button is shown, and that a subsequent pop out works.
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewBrowserTest,
                       PopOutActionCancelledByUndoPopOut) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  scoped_refptr<const extensions::Extension> extension =
      LoadExtension(temp_dir);
  ASSERT_TRUE(extension);
  const std::string extension_id = extension->id();

  auto* container = static_cast<WebUIToolbarExtensionsContainer*>(
      ExtensionsContainer::From(*browser()));
  ASSERT_TRUE(container);
  ASSERT_FALSE(container->GetExtensionAnchor(extension_id));

  base::test::TestFuture<void> first_future;
  container->PopOutAction(extension_id, first_future.GetCallback());
  EXPECT_FALSE(first_future.IsReady());
  // Undoing the pop out should synchronously run the pending callback.
  container->UndoPopOut();
  EXPECT_TRUE(first_future.IsReady());

  // Popping out the extension again should work.
  base::test::TestFuture<void> second_future;
  container->PopOutAction(extension_id, second_future.GetCallback());
  EXPECT_FALSE(second_future.IsReady());
  EXPECT_TRUE(second_future.Wait());

  container->UndoPopOut();
}

// Tests that a pending PopOutAction() callback is run if the popped out
// extension is removed before its button is shown, and that a subsequent pop
// out of another extension works.
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewBrowserTest,
                       PopOutActionCancelledByExtensionRemoval) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir1;
  base::ScopedTempDir temp_dir2;
  ASSERT_TRUE(temp_dir1.CreateUniqueTempDir());
  ASSERT_TRUE(temp_dir2.CreateUniqueTempDir());
  scoped_refptr<const extensions::Extension> extension1 =
      LoadExtension(temp_dir1);
  ASSERT_TRUE(extension1);
  scoped_refptr<const extensions::Extension> extension2 =
      LoadExtension(temp_dir2);
  ASSERT_TRUE(extension2);
  const std::string extension_id1 = extension1->id();
  const std::string extension_id2 = extension2->id();

  auto* container = static_cast<WebUIToolbarExtensionsContainer*>(
      ExtensionsContainer::From(*browser()));
  ASSERT_TRUE(container);
  ASSERT_FALSE(container->GetExtensionAnchor(extension_id1));

  base::test::TestFuture<void> first_future;
  container->PopOutAction(extension_id1, first_future.GetCallback());
  EXPECT_FALSE(first_future.IsReady());

  // Disabling the extension removes its action, which should cancel the pop
  // out and synchronously run the pending callback.
  extensions::ExtensionRegistrar::Get(browser()->GetProfile())
      ->DisableExtension(extension_id1,
                         {extensions::disable_reason::DISABLE_USER_ACTION});
  EXPECT_FALSE(container->GetPoppedOutActionId());
  EXPECT_TRUE(first_future.IsReady());

  // Popping out another extension should work.
  base::test::TestFuture<void> second_future;
  container->PopOutAction(extension_id2, second_future.GetCallback());
  EXPECT_FALSE(second_future.IsReady());
  EXPECT_TRUE(second_future.Wait());

  container->UndoPopOut();
}

// Tests that closing the browser while a `PopOutAction()` callback is pending
// runs the callback, even if destroying it undoes the pop out. This is what
// happens when the callback owns an `ExtensionViewHost`, whose destruction
// results in `UndoPopOut()` being called.
// Regression test for https://crbug.com/586203809.
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewBrowserTest,
                       PopOutActionPendingWhenBrowserClosed) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  scoped_refptr<const extensions::Extension> extension =
      LoadExtension(temp_dir);
  ASSERT_TRUE(extension);
  const std::string extension_id = extension->id();

  auto* container = static_cast<WebUIToolbarExtensionsContainer*>(
      ExtensionsContainer::From(*browser()));
  ASSERT_TRUE(container);
  ASSERT_FALSE(container->GetExtensionAnchor(extension_id));

  bool ran = false;
  container->PopOutAction(
      extension_id,
      base::BindOnce(
          [](bool* ran, std::unique_ptr<base::ScopedClosureRunner>) {
            *ran = true;
          },
          &ran,
          std::make_unique<base::ScopedClosureRunner>(base::BindOnce(
              [](WebUIToolbarExtensionsContainer* container) {
                if (container->GetPoppedOutActionId()) {
                  container->UndoPopOut();
                }
              },
              container))));
  EXPECT_FALSE(ran);

  CloseBrowserSynchronously(browser());
  EXPECT_TRUE(ran);
}

// Tests that closing a window while an extension's popup, opened by an API
// call, is waiting for its button to be shown tells the caller that no popup
// was shown. This is what `chrome.action.openPopup()` relies on to respond.
// Regression test for https://crbug.com/586203809.
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewBrowserTest,
                       PopupForAPIPendingWhenWindowClosed) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  // Don't pin the extension, so its button isn't shown and the popup has to
  // wait for it.
  scoped_refptr<const extensions::Extension> extension = LoadExtension(
      temp_dir, /*has_background_script=*/false, /*has_popup=*/true);
  ASSERT_TRUE(extension);
  const std::string extension_id = extension->id();

  // Use a second window, so closing it doesn't shut down the browser.
  BrowserWindowInterface* second_browser =
      CreateBrowser(browser()->GetProfile());
  ASSERT_TRUE(second_browser);
  WaitForInitialWebUIToolbar(second_browser);

  auto* container = static_cast<WebUIToolbarExtensionsContainer*>(
      ExtensionsContainer::From(*second_browser));
  ASSERT_TRUE(container);
  ASSERT_FALSE(container->GetExtensionAnchor(extension_id));
  ToolbarActionViewModel* action = container->GetActionForId(extension_id);
  ASSERT_TRUE(action);

  base::test::TestFuture<extensions::ExtensionHost*> popup_future;
  action->TriggerPopupForAPI(popup_future.GetCallback());
  ASSERT_EQ(container->GetPoppedOutActionId(), extension_id);
  ASSERT_FALSE(popup_future.IsReady());

  CloseBrowserSynchronously(second_browser);
  ASSERT_TRUE(popup_future.IsReady());
  EXPECT_EQ(popup_future.Get(), nullptr);
}

// Tests that closing the browser while an extension's popup is waiting for its
// button to be shown doesn't crash. Destroying the pending popup's
// `ExtensionViewHost` undoes the pop out.
// Regression test for https://crbug.com/586203809.
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewBrowserTest,
                       PopupPendingWhenBrowserClosed) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  // Don't pin the extension, so its button isn't shown and the popup has to
  // wait for it.
  scoped_refptr<const extensions::Extension> extension = LoadExtension(
      temp_dir, /*has_background_script=*/false, /*has_popup=*/true);
  ASSERT_TRUE(extension);
  const std::string extension_id = extension->id();

  auto* container = static_cast<WebUIToolbarExtensionsContainer*>(
      ExtensionsContainer::From(*browser()));
  ASSERT_TRUE(container);
  ASSERT_FALSE(container->GetExtensionAnchor(extension_id));

  container->ExecuteUserAction(
      extensions_bar::mojom::ExtensionActionId::NewExtensionId(extension_id));
  EXPECT_EQ(container->GetPoppedOutActionId(), extension_id);

  CloseBrowserSynchronously(browser());
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewBrowserTest,
                       MoveExtensionAction_InvalidInputs) {
  ASSERT_TRUE(embedded_test_server()->Start());

  GURL allowed_url =
      embedded_test_server()->GetURL("allowed.com", "/title1.html");

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), allowed_url));

  ui::TrackedElement* element = nullptr;
  WebUIToolbarWebView* webui_toolbar_view = nullptr;
  views::WebView* web_view = nullptr;
  ASSERT_NO_FATAL_FAILURE(SetUpWebUI(kWebUIToolbarElementIdentifier, &element,
                                     &webui_toolbar_view, &web_view,
                                     browser()));
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  // Load and pin two extensions.
  scoped_refptr<const extensions::Extension> ext1 =
      LoadAndPinExtension(temp_dir);
  ASSERT_TRUE(ext1);
  base::ScopedTempDir temp_dir2;
  ASSERT_TRUE(temp_dir2.CreateUniqueTempDir());
  scoped_refptr<const extensions::Extension> ext2 =
      LoadAndPinExtension(temp_dir2);
  ASSERT_TRUE(ext2);

  auto* container = static_cast<WebUIToolbarExtensionsContainer*>(
      ExtensionsContainer::From(*browser()));
  ASSERT_TRUE(container);

  auto* model = ToolbarActionsModel::Get(browser()->GetProfile());

  // Verify they are both pinned.
  ASSERT_TRUE(model->IsActionPinned(ext1->id()));
  ASSERT_TRUE(model->IsActionPinned(ext2->id()));

  std::vector<std::string> pinned_ids = model->pinned_action_ids();
  ASSERT_EQ(2u, pinned_ids.size());
  std::string first_id = pinned_ids[0];
  std::string second_id = pinned_ids[1];

  // Test 1: Move with invalid extension ID (should do nothing, not crash).
  container->MoveExtensionAction("invalid_id", 0);
  EXPECT_EQ(pinned_ids, model->pinned_action_ids());

  // Test 2: Move with out of bounds target index (negative).
  container->MoveExtensionAction(first_id, -1);
  EXPECT_EQ(pinned_ids, model->pinned_action_ids());

  // Test 3: Move with out of bounds target index (too large).
  container->MoveExtensionAction(first_id, 2);
  EXPECT_EQ(pinned_ids, model->pinned_action_ids());

  // Test 4: MoveBy with invalid extension ID (should do nothing, not crash).
  container->MoveExtensionActionBy("invalid_id", 1);
  EXPECT_EQ(pinned_ids, model->pinned_action_ids());

  // Test 5: MoveBy with overflow/underflow delta.
  container->MoveExtensionActionBy(second_id, std::numeric_limits<int>::max());
  EXPECT_EQ(pinned_ids, model->pinned_action_ids());

  container->MoveExtensionActionBy(first_id, std::numeric_limits<int>::min());
  EXPECT_EQ(pinned_ids, model->pinned_action_ids());

  // Test 6: MoveBy out of bounds (but not overflow).
  container->MoveExtensionActionBy(first_id, -5);
  EXPECT_EQ(pinned_ids, model->pinned_action_ids());

  container->MoveExtensionActionBy(first_id, 5);
  EXPECT_EQ(pinned_ids, model->pinned_action_ids());

  // Test 7: Valid move should still work.
  container->MoveExtensionAction(first_id, 1);
  std::vector<std::string> expected_order = {second_id, first_id};
  EXPECT_EQ(expected_order, model->pinned_action_ids());

  // Test 8: Valid MoveBy should work.
  container->MoveExtensionActionBy(second_id, 1);
  std::vector<std::string> expected_order2 = {first_id, second_id};
  EXPECT_EQ(expected_order2, model->pinned_action_ids());
}

// Pinned extensions are reorderable in regular windows, while popped-out
// extensions and the extensions menu button aren't.
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewBrowserTest,
                       ExtensionReorderableStateInRegularWindow) {
  ui::TrackedElement* element = nullptr;
  WebUIToolbarWebView* webui_toolbar_view = nullptr;
  views::WebView* web_view = nullptr;
  ASSERT_NO_FATAL_FAILURE(SetUpWebUI(kWebUIToolbarElementIdentifier, &element,
                                     &webui_toolbar_view, &web_view,
                                     browser()));
  base::ScopedAllowBlockingForTesting allow_blocking;

  base::ScopedTempDir pinned_dir;
  ASSERT_TRUE(pinned_dir.CreateUniqueTempDir());
  scoped_refptr<const extensions::Extension> pinned_ext =
      LoadAndPinExtension(pinned_dir);
  ASSERT_TRUE(pinned_ext);

  base::ScopedTempDir unpinned_dir;
  ASSERT_TRUE(unpinned_dir.CreateUniqueTempDir());
  scoped_refptr<const extensions::Extension> unpinned_ext =
      LoadExtension(unpinned_dir);
  ASSERT_TRUE(unpinned_ext);
  auto* model = ToolbarActionsModel::Get(browser()->GetProfile());
  if (model->IsActionPinned(unpinned_ext->id())) {
    model->SetActionVisibility(unpinned_ext->id(), false);
  }
  ASSERT_FALSE(model->IsActionPinned(unpinned_ext->id()));

  auto* container = static_cast<WebUIToolbarExtensionsContainer*>(
      ExtensionsContainer::From(*browser()));
  ASSERT_TRUE(container);
  container->PopOutAction(unpinned_ext->id(), base::DoNothing());
  ASSERT_EQ(container->GetPoppedOutActionId(), unpinned_ext->id());

  bool found_pinned = false;
  bool found_unpinned = false;
  bool found_menu_button = false;
  const WebUIToolbarControlDelegate* delegate = webui_toolbar_view;
  for (const auto& state : delegate->GetState().extensions_state) {
    if (state->id->is_extensions_menu_button()) {
      found_menu_button = true;
      EXPECT_FALSE(state->reorderable);
    } else if (state->id->is_extension_id()) {
      const std::string& id = state->id->get_extension_id();
      if (id == pinned_ext->id()) {
        found_pinned = true;
        EXPECT_TRUE(state->reorderable);
      } else if (id == unpinned_ext->id()) {
        found_unpinned = true;
        EXPECT_FALSE(state->reorderable);
      }
    }
  }
  EXPECT_TRUE(found_pinned);
  EXPECT_TRUE(found_unpinned);
  EXPECT_TRUE(found_menu_button);

  // Reorder requests for popped-out extensions are ignored.
  const std::vector<std::string> expected_pinned = model->pinned_action_ids();
  webui_toolbar_view->MoveExtensionAction(unpinned_ext->id(), 0);
  EXPECT_EQ(expected_pinned, model->pinned_action_ids());
  webui_toolbar_view->MoveExtensionActionBy(unpinned_ext->id(), -1);
  EXPECT_EQ(expected_pinned, model->pinned_action_ids());

  container->UndoPopOut();
}

class WebUIToolbarWebViewPolicyBrowserTest
    : public WebUIToolbarWebViewBrowserTest {
 public:
  void SetUpInProcessBrowserTestFixture() override {
    WebUIToolbarWebViewBrowserTest::SetUpInProcessBrowserTestFixture();
    policy_provider_.SetDefaultReturns(
        /*is_initialization_complete_return=*/true,
        /*is_first_policy_load_complete_return=*/true);
    policy::BrowserPolicyConnector::SetPolicyProviderForTesting(
        &policy_provider_);
  }

 protected:
  testing::NiceMock<policy::MockConfigurationPolicyProvider> policy_provider_;
};

// Force-pinned extensions stay in `pinned_action_ids_`, but are not
// reorderable.
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewPolicyBrowserTest,
                       ForcePinnedExtensionNotReorderable) {
  ui::TrackedElement* element = nullptr;
  WebUIToolbarWebView* webui_toolbar_view = nullptr;
  views::WebView* web_view = nullptr;
  ASSERT_NO_FATAL_FAILURE(SetUpWebUI(kWebUIToolbarElementIdentifier, &element,
                                     &webui_toolbar_view, &web_view,
                                     browser()));
  base::ScopedAllowBlockingForTesting allow_blocking;

  base::ScopedTempDir pinned_dir;
  ASSERT_TRUE(pinned_dir.CreateUniqueTempDir());
  scoped_refptr<const extensions::Extension> pinned_ext =
      LoadAndPinExtension(pinned_dir);
  ASSERT_TRUE(pinned_ext);

  base::ScopedTempDir force_pinned_dir;
  ASSERT_TRUE(force_pinned_dir.CreateUniqueTempDir());
  scoped_refptr<const extensions::Extension> force_pinned_ext =
      LoadExtension(force_pinned_dir);
  ASSERT_TRUE(force_pinned_ext);

  base::DictValue settings;
  settings.Set(force_pinned_ext->id(),
               base::DictValue().Set("toolbar_pin", "force_pinned"));
  policy::PolicyMap policy_map;
  policy_map.Set(policy::key::kExtensionSettings,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
                 policy::POLICY_SOURCE_CLOUD, base::Value(std::move(settings)),
                 /*external_data_fetcher=*/nullptr);
  policy_provider_.UpdateChromePolicy(policy_map);

  auto* model = ToolbarActionsModel::Get(browser()->GetProfile());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return model->IsActionForcePinned(force_pinned_ext->id()) &&
           model->IsActionPinned(force_pinned_ext->id());
  }));

  bool found_pinned = false;
  bool found_force_pinned = false;
  const WebUIToolbarControlDelegate* delegate = webui_toolbar_view;
  for (const auto& state : delegate->GetState().extensions_state) {
    if (state->id->is_extension_id()) {
      const std::string& id = state->id->get_extension_id();
      if (id == pinned_ext->id()) {
        found_pinned = true;
        EXPECT_TRUE(state->reorderable);
      } else if (id == force_pinned_ext->id()) {
        found_force_pinned = true;
        EXPECT_FALSE(state->reorderable);
      }
    }
  }
  EXPECT_TRUE(found_pinned);
  EXPECT_TRUE(found_force_pinned);

  // Reorder requests for force-pinned extensions are ignored.
  const std::vector<std::string> expected_pinned = model->pinned_action_ids();
  ASSERT_EQ(2u, expected_pinned.size());
  const int32_t target_index =
      expected_pinned[0] == force_pinned_ext->id() ? 1 : 0;
  const int32_t delta = target_index == 1 ? 1 : -1;
  webui_toolbar_view->MoveExtensionAction(force_pinned_ext->id(), target_index);
  EXPECT_EQ(expected_pinned, model->pinned_action_ids());
  webui_toolbar_view->MoveExtensionActionBy(force_pinned_ext->id(), delta);
  EXPECT_EQ(expected_pinned, model->pinned_action_ids());
}

// Incognito windows share the original profile's pinned extensions order. Like
// the Views toolbar, they must not reorder pinned extensions, by drag and drop
// or with the keyboard.
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewBrowserTest,
                       DoesNotReorderExtensionsFromIncognito) {
  ui::TrackedElement* element = nullptr;
  WebUIToolbarWebView* webui_toolbar_view = nullptr;
  views::WebView* web_view = nullptr;
  ASSERT_NO_FATAL_FAILURE(SetUpWebUI(kWebUIToolbarElementIdentifier, &element,
                                     &webui_toolbar_view, &web_view,
                                     browser()));
  base::ScopedAllowBlockingForTesting allow_blocking;

  auto load_incognito_pinned_extension = [&](base::ScopedTempDir& temp_dir)
      -> scoped_refptr<const extensions::Extension> {
    EXPECT_TRUE(temp_dir.CreateUniqueTempDir());
    EXPECT_TRUE(base::WriteFile(temp_dir.GetPath().AppendASCII("manifest.json"),
                                R"({
      "name": "Test Extension",
      "version": "1.0",
      "manifest_version": 3,
      "action": {}
    })"));
    extensions::ChromeTestExtensionLoader loader(browser()->GetProfile());
    loader.set_allow_incognito_access(true);
    scoped_refptr<const extensions::Extension> ext =
        loader.LoadExtension(temp_dir.GetPath());
    EXPECT_TRUE(ext);
    if (ext) {
      auto* model = ToolbarActionsModel::Get(browser()->GetProfile());
      if (!model->IsActionPinned(ext->id())) {
        model->SetActionVisibility(ext->id(), true);
      }
    }
    return ext;
  };

  base::ScopedTempDir temp_dir1;
  scoped_refptr<const extensions::Extension> ext1 =
      load_incognito_pinned_extension(temp_dir1);
  ASSERT_TRUE(ext1);

  base::ScopedTempDir temp_dir2;
  scoped_refptr<const extensions::Extension> ext2 =
      load_incognito_pinned_extension(temp_dir2);
  ASSERT_TRUE(ext2);

  auto* model = ToolbarActionsModel::Get(browser()->GetProfile());
  ASSERT_TRUE(model->IsActionPinned(ext1->id()));
  ASSERT_TRUE(model->IsActionPinned(ext2->id()));

  const std::vector<std::string> expected_pinned = model->pinned_action_ids();
  ASSERT_EQ(2u, expected_pinned.size());
  const std::string first_id = expected_pinned[0];
  const std::string second_id = expected_pinned[1];

  BrowserWindowInterface* incognito_browser =
      CreateIncognitoBrowser(browser()->GetProfile());
  ASSERT_TRUE(incognito_browser);
  WebUIToolbarWebView* incognito_toolbar =
      GetWebUIToolbarWebView(incognito_browser);
  ASSERT_TRUE(incognito_toolbar);

  // Both extensions and the extensions menu button are displayed, and the
  // renderer is told that none of them is reorderable.
  const WebUIToolbarControlDelegate* incognito_delegate = incognito_toolbar;
  const auto& states = incognito_delegate->GetState().extensions_state;
  ASSERT_EQ(3u, states.size());
  EXPECT_TRUE(states[0]->id->is_extension_id());
  EXPECT_EQ(first_id, states[0]->id->get_extension_id());
  EXPECT_TRUE(states[1]->id->is_extension_id());
  EXPECT_EQ(second_id, states[1]->id->get_extension_id());
  EXPECT_TRUE(states[2]->id->is_extensions_menu_button());
  for (const auto& state : states) {
    EXPECT_FALSE(state->reorderable);
  }

  // Reorder requests from the renderer are ignored.
  incognito_toolbar->MoveExtensionAction(second_id, 0);
  EXPECT_EQ(expected_pinned, model->pinned_action_ids());

  incognito_toolbar->MoveExtensionActionBy(first_id, 1);
  EXPECT_EQ(expected_pinned, model->pinned_action_ids());

  incognito_toolbar->MoveExtensionActionBy(second_id, -1);
  EXPECT_EQ(expected_pinned, model->pinned_action_ids());

  // The same requests from the regular window still reorder the extensions.
  webui_toolbar_view->MoveExtensionActionBy(second_id, -1);
  const std::vector<std::string> expected_reordered = {second_id, first_id};
  EXPECT_EQ(expected_reordered, model->pinned_action_ids());
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewBrowserTest,
                       CanDragEnterVerification) {
  ui::TrackedElement* element = nullptr;
  WebUIToolbarWebView* webui_toolbar_view = nullptr;
  views::WebView* web_view = nullptr;
  ASSERT_NO_FATAL_FAILURE(SetUpWebUI(kWebUIToolbarElementIdentifier, &element,
                                     &webui_toolbar_view, &web_view,
                                     browser()));
  content::WebContents* web_contents = web_view->GetWebContents();
  content::WebContentsDelegate* delegate = web_contents->GetDelegate();
  ASSERT_NE(nullptr, delegate);

  // Webpage-initiated file:// text drop.
  {
    content::DropData drop_data;
    drop_data.did_originate_from_renderer = true;
    drop_data.text = u"file:///etc/passwd";
    EXPECT_TRUE(delegate->CanDragEnter(web_contents, drop_data,
                                       blink::kDragOperationCopy));
  }

  // Webpage-initiated file:// link drop.
  {
    content::DropData drop_data;
    drop_data.did_originate_from_renderer = true;
    ui::ClipboardUrlInfo url_info(GURL("file:///tmp/test.html"),
                                  std::u16string());
    drop_data.url_infos.push_back(url_info);
    EXPECT_TRUE(delegate->CanDragEnter(web_contents, drop_data,
                                       blink::kDragOperationCopy));
  }

  // Local-initiated file:// text drop.
  {
    content::DropData drop_data;
    drop_data.did_originate_from_renderer = false;
    drop_data.text = u"file:///etc/passwd";
    EXPECT_TRUE(delegate->CanDragEnter(web_contents, drop_data,
                                       blink::kDragOperationCopy));
  }

  // Webpage-initiated chrome:// link drop.
  {
    content::DropData drop_data;
    drop_data.did_originate_from_renderer = true;
    ui::ClipboardUrlInfo url_info(GURL("chrome://accessibility"),
                                  std::u16string());
    drop_data.url_infos.push_back(url_info);
    EXPECT_TRUE(delegate->CanDragEnter(web_contents, drop_data,
                                       blink::kDragOperationCopy));
  }

  // Webpage-initiated chrome:// text drop.
  {
    content::DropData drop_data;
    drop_data.did_originate_from_renderer = true;
    drop_data.text = u"chrome://accessibility";
    EXPECT_TRUE(delegate->CanDragEnter(web_contents, drop_data,
                                       blink::kDragOperationCopy));
  }

  // Local-initiated chrome:// text drop.
  {
    content::DropData drop_data;
    drop_data.did_originate_from_renderer = false;
    drop_data.text = u"chrome://accessibility";
    EXPECT_TRUE(delegate->CanDragEnter(web_contents, drop_data,
                                       blink::kDragOperationCopy));
  }

  // Webpage-initiated javascript: link drop.
  {
    content::DropData drop_data;
    drop_data.did_originate_from_renderer = true;
    ui::ClipboardUrlInfo url_info(GURL("javascript:alert(1)"),
                                  std::u16string());
    drop_data.url_infos.push_back(url_info);
    EXPECT_TRUE(delegate->CanDragEnter(web_contents, drop_data,
                                       blink::kDragOperationCopy));
  }

  // Webpage-initiated javascript: text drop.
  {
    content::DropData drop_data;
    drop_data.did_originate_from_renderer = true;
    drop_data.text = u"javascript:alert(1)";
    EXPECT_TRUE(delegate->CanDragEnter(web_contents, drop_data,
                                       blink::kDragOperationCopy));
  }

  // Local-initiated javascript: text drop.
  {
    content::DropData drop_data;
    drop_data.did_originate_from_renderer = false;
    drop_data.text = u"javascript:alert(1)";
    EXPECT_TRUE(delegate->CanDragEnter(web_contents, drop_data,
                                       blink::kDragOperationCopy));
  }
}

// Drops data on the WebUI omnibox through `WebUIToolbarDropSimulator`, and
// checks the result against the native Views omnibox behavior.
class WebUIOmniboxDropBrowserTest : public WebUIToolbarWebViewBrowserTest {
 public:
  WebUIOmniboxDropBrowserTest()
      : WebUIToolbarWebViewBrowserTest(
            {features::kInitialWebUI, features::kWebUILocationBar,
             features::kSkipIPCChannelPausingForNonGuests,
             features::kWebUIInProcessResourceLoadingV2},
            {}) {}

  using DragOrigin = WebUIToolbarDropSimulator::DragOrigin;

  enum class InitialState {
    // The omnibox shows no text, as on the New Tab page.
    kEmpty,
    // The omnibox shows the URL of the current page.
    kWithText,
  };

  void TearDownOnMainThread() override {
    navigation_counter_.reset();
    drop_simulator_.reset();
    omnibox_controller_ = nullptr;
    omnibox_view_ = nullptr;
    toolbar_web_contents_ = nullptr;
    WebUIToolbarWebViewBrowserTest::TearDownOnMainThread();
  }

 protected:
  // JavaScript expression selecting the omnibox element in the toolbar.
  static constexpr char kOmniboxJs[] =
      "document.querySelector('toolbar-app').shadowRoot"
      ".querySelector('#location-bar').shadowRoot"
      ".querySelector('#omnibox')";

  content::WebContents* active_web_contents() {
    return browser()->GetTabStripModel()->GetActiveWebContents();
  }
  content::WebContents* toolbar_web_contents() { return toolbar_web_contents_; }
  OmniboxView* omnibox_view() { return omnibox_view_; }

  // Loads a page that leaves the omnibox in `initial_state`, waits for the
  // omnibox WebUI to show the same text as the browser side, and aims drops at
  // the center of the omnibox. Must be called before any
  // Simulate*Drop()/Expect*() call.
  void SetUpOmniboxDropTest(InitialState initial_state) {
    ui::TrackedElement* element = nullptr;
    WebUIToolbarWebView* webui_toolbar_view = nullptr;
    views::WebView* web_view = nullptr;
    ASSERT_NO_FATAL_FAILURE(SetUpWebUI(kWebUIToolbarElementIdentifier, &element,
                                       &webui_toolbar_view, &web_view,
                                       browser()));
    toolbar_web_contents_ = web_view->GetWebContents();
    content::WaitForCopyableViewInWebContents(toolbar_web_contents_);

    omnibox_view_ = webui_toolbar_view->GetLocationBar()->GetOmniboxView();
    ASSERT_TRUE(omnibox_view_);
    omnibox_controller_ =
        webui_toolbar_view->GetLocationBar()->GetOmniboxController();
    ASSERT_TRUE(omnibox_controller_);

    // The omnibox WebUI receives its text asynchronously from the browser, and
    // its input is empty until then. The test starts on about:blank, so wait
    // for the WebUI to show it first, so that the text it shows after the
    // navigation below can only come from the browser.
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return GetRendererOmniboxText() == url::kAboutBlankURL; }));

    if (initial_state == InitialState::kWithText) {
      ASSERT_TRUE(embedded_test_server()->Start());
      ASSERT_TRUE(ui_test_utils::NavigateToURL(
          browser(), embedded_test_server()->GetURL("/title1.html")));
    } else {
      ASSERT_TRUE(ui_test_utils::NavigateToURL(
          browser(), GURL(chrome::kChromeUINewTabURL)));
    }

    ASSERT_TRUE(base::test::RunUntil([&]() {
      const std::u16string text = omnibox_view_->GetText();
      if (text.empty() != (initial_state == InitialState::kEmpty)) {
        return false;
      }
      return GetRendererOmniboxText() == base::UTF16ToUTF8(text);
    }));
    initial_omnibox_text_ = base::UTF16ToUTF8(omnibox_view_->GetText());

    int x = 0;
    int y = 0;
    ASSERT_TRUE(base::test::RunUntil([&]() {
      const content::EvalJsResult rect = EvalOmniboxJs(R"(
        const r = omnibox.getBoundingClientRect();
        return [Math.round(r.left + r.width / 2),
                Math.round(r.top + r.height / 2), r.width, r.height];
      )");
      const base::ListValue& list = rect.ExtractList();
      if (list.size() != 4 || list[2].GetDouble() <= 0 ||
          list[3].GetDouble() <= 0) {
        return false;
      }
      x = list[0].GetInt();
      y = list[1].GetInt();
      return true;
    }));

    drop_simulator_ = std::make_unique<WebUIToolbarDropSimulator>(
        GetWebUIToolbar(), toolbar_web_contents_);
    drop_simulator_->set_drop_point(gfx::PointF(x, y));

    initial_tab_url_ = active_web_contents()->GetLastCommittedURL();
    navigation_counter_ =
        std::make_unique<NavigationCounter>(active_web_contents());
  }

  // Drops on the center of the omnibox. See `WebUIToolbarDropSimulator` for
  // the kinds of drop data.
  bool SimulateTextDrop(const std::string& text, DragOrigin origin) {
    return drop_simulator_->SimulateTextDrop(text, origin);
  }
  void SimulateLinkWithTextDrop(const std::string& url, DragOrigin origin) {
    drop_simulator_->SimulateLinkWithTextDrop(url, origin);
  }
  void SimulateFileDrop(const base::FilePath& path, DragOrigin origin) {
    EXPECT_TRUE(drop_simulator_->SimulateFileDrop(path, origin));
  }
  // Drop of `drop_data` as it reaches the toolbar.
  void SimulateDrop(const content::DropData& drop_data) {
    EXPECT_TRUE(drop_simulator_->PerformDrop(drop_data));
  }

  // Both the browser side and the omnibox WebUI show `expected`.
  void ExpectOmniboxText(const std::string& expected) {
    EXPECT_TRUE(base::test::RunUntil([&]() {
      return base::UTF16ToUTF8(omnibox_view_->GetText()) == expected &&
             GetRendererOmniboxText() == expected;
    }));
    EXPECT_EQ(expected, base::UTF16ToUTF8(omnibox_view_->GetText()));
    EXPECT_EQ(expected, GetRendererOmniboxText());
  }

  // Both the browser side and the omnibox WebUI select all the text.
  void ExpectAllSelected() {
    EXPECT_TRUE(omnibox_view_->IsSelectAll());
    EXPECT_TRUE(base::test::RunUntil([&]() {
      return EvalOmniboxJs("return omnibox.isAllSelected();").ExtractBool();
    }));
  }

  // The omnibox popup is not showing suggestions. The Full WebUI omnibox's
  // popup stays open while the omnibox has focus, even without suggestions.
  void ExpectPopupClosed() {
    EXPECT_FALSE(omnibox_controller_->IsPopupShowingSuggestions());
  }

  // The active tab did not navigate.
  void ExpectNoNavigation() {
    navigation_counter_->WaitForNoNavigations();
    EXPECT_EQ(initial_tab_url_, active_web_contents()->GetLastCommittedURL());
  }

  // The drop replaced the omnibox text with `expected` and selected it,
  // without opening the popup or navigating, like the native omnibox.
  void ExpectDroppedInto(const std::string& expected) {
    ExpectOmniboxText(expected);
    ExpectNoNavigation();
    ExpectPopupClosed();
    ExpectAllSelected();
  }

  // Nothing happened at all: the omnibox text is unchanged, the popup did not
  // open and the active tab did not navigate.
  void ExpectDropIgnored() {
    ExpectNoNavigation();
    ExpectOmniboxText(initial_omnibox_text_);
    ExpectPopupClosed();
  }

 private:
  // Runs `body` in the toolbar WebUI with `omnibox` bound to the omnibox
  // element, and returns the value it returns.
  content::EvalJsResult EvalOmniboxJs(std::string_view body) {
    return content::EvalJs(toolbar_web_contents_,
                           base::StrCat({"(() => { const omnibox = ",
                                         kOmniboxJs, ";", body, "})()"}));
  }

  // Returns the text in the omnibox WebUI input.
  std::string GetRendererOmniboxText() {
    return EvalOmniboxJs("return omnibox?.$.textInput.getInputValue() ?? '';")
        .ExtractString();
  }

  raw_ptr<content::WebContents> toolbar_web_contents_ = nullptr;
  raw_ptr<OmniboxView> omnibox_view_ = nullptr;
  raw_ptr<OmniboxController> omnibox_controller_ = nullptr;
  std::unique_ptr<WebUIToolbarDropSimulator> drop_simulator_;
  std::string initial_omnibox_text_;
  GURL initial_tab_url_;
  std::unique_ptr<NavigationCounter> navigation_counter_;
};

IN_PROC_BROWSER_TEST_F(WebUIOmniboxDropBrowserTest,
                       DropPlainText_EmptyOmnibox_FromWebPage) {
  ASSERT_NO_FATAL_FAILURE(SetUpOmniboxDropTest(InitialState::kEmpty));
  SimulateTextDrop("hello world", DragOrigin::kWebPage);

  ExpectDroppedInto("hello world");
}

IN_PROC_BROWSER_TEST_F(WebUIOmniboxDropBrowserTest,
                       DropPlainText_OmniboxWithText_FromWebPage) {
  ASSERT_NO_FATAL_FAILURE(SetUpOmniboxDropTest(InitialState::kWithText));
  SimulateTextDrop("hello world", DragOrigin::kWebPage);

  ExpectDroppedInto("hello world");
}

IN_PROC_BROWSER_TEST_F(WebUIOmniboxDropBrowserTest, DropPlainText_FromOs) {
  ASSERT_NO_FATAL_FAILURE(SetUpOmniboxDropTest(InitialState::kEmpty));
  SimulateTextDrop("hello world", DragOrigin::kOs);

  ExpectDroppedInto("hello world");
}

// The URL is dropped without a trailing slash, so that the omnibox text tells
// whether it went through URL canonicalization. Platforms that synthesize
// `text/uri-list` from URL-like plain text (e.g. Wayland) show the canonical
// URL, like the native omnibox. Otherwise (e.g. X11) the text is shown as is.
IN_PROC_BROWSER_TEST_F(WebUIOmniboxDropBrowserTest, DropUrlText_FromWebPage) {
  ASSERT_NO_FATAL_FAILURE(SetUpOmniboxDropTest(InitialState::kEmpty));

  if (SimulateTextDrop("https://www.example.test", DragOrigin::kWebPage)) {
    ExpectDroppedInto("https://www.example.test/");
  } else {
    ExpectDroppedInto("https://www.example.test");
  }
}

// A link longer than the URLs that may be sent over Mojo, e.g. a large data:
// URL, is dropped into the omnibox, rather than getting the toolbar renderer
// killed for a bad Mojo message.
IN_PROC_BROWSER_TEST_F(WebUIOmniboxDropBrowserTest, DropLargeLink_FromWebPage) {
  ASSERT_NO_FATAL_FAILURE(SetUpOmniboxDropTest(InitialState::kEmpty));
  const std::string large_url =
      "data:text/plain," + std::string(url::kMaxURLChars, 'a');
  content::DropData drop_data;
  drop_data.did_originate_from_renderer = true;
  drop_data.url_infos.emplace_back(GURL(large_url), std::u16string());

  content::RenderFrameHostWrapper rfh(
      toolbar_web_contents()->GetPrimaryMainFrame());
  content::RenderProcessHostBadMojoMessageWaiter kill_waiter(rfh->GetProcess());

  SimulateDrop(drop_data);

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return rfh.IsDestroyed() || !rfh->IsRenderFrameLive() ||
           base::UTF16ToUTF8(omnibox_view()->GetText()) == large_url;
  }));
  EXPECT_TRUE(!rfh.IsDestroyed() && rfh->IsRenderFrameLive())
      << *kill_waiter.Wait();
  EXPECT_EQ(large_url, base::UTF16ToUTF8(omnibox_view()->GetText()));
}

// See DropUrlText_FromWebPage for why the URL has no trailing slash.
IN_PROC_BROWSER_TEST_F(WebUIOmniboxDropBrowserTest, DropUrlText_FromOs) {
  ASSERT_NO_FATAL_FAILURE(SetUpOmniboxDropTest(InitialState::kEmpty));

  if (SimulateTextDrop("https://www.example.test", DragOrigin::kOs)) {
    ExpectDroppedInto("https://www.example.test/");
  } else {
    ExpectDroppedInto("https://www.example.test");
  }
}

// Dragging a real link produces both `text/uri-list` and `text/plain` holding
// the same URL.
IN_PROC_BROWSER_TEST_F(WebUIOmniboxDropBrowserTest, DropUrlLink_FromWebPage) {
  ASSERT_NO_FATAL_FAILURE(SetUpOmniboxDropTest(InitialState::kWithText));
  SimulateLinkWithTextDrop("https://www.example.test/", DragOrigin::kWebPage);

  ExpectDroppedInto("https://www.example.test/");
}

IN_PROC_BROWSER_TEST_F(WebUIOmniboxDropBrowserTest, DropFile_FromOs) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  const base::FilePath file_path = temp_dir.GetPath().AppendASCII("test.html");
  ASSERT_TRUE(base::WriteFile(file_path, "<html><body>test</body></html>"));
  ASSERT_NO_FATAL_FAILURE(SetUpOmniboxDropTest(InitialState::kWithText));
  SimulateFileDrop(file_path, DragOrigin::kOs);

#if BUILDFLAG(IS_CHROMEOS)
  // ChromeOS cannot tell an OS-local drag from a renderer drag, so it treats
  // every drag as renderer-originated (b/256022714). The dragged file path is
  // then never cached, leaving the drop with nothing to act on.
  ExpectDropIgnored();
#else
  ExpectDroppedInto(net::FilePathToFileURL(file_path).spec());
#endif
}

// Unlike a dropped file, a dropped `file:` URL is shown in the omnibox whatever
// the drag origin, like the native omnibox. The URL is already canonical, so
// it reads the same whether or not a URL was synthesized from the text.
IN_PROC_BROWSER_TEST_F(WebUIOmniboxDropBrowserTest,
                       DropFilePathText_FromWebPage) {
  ASSERT_NO_FATAL_FAILURE(SetUpOmniboxDropTest(InitialState::kEmpty));
  SimulateTextDrop("file:///tmp/test.html", DragOrigin::kWebPage);

  ExpectDroppedInto("file:///tmp/test.html");
}

IN_PROC_BROWSER_TEST_F(WebUIOmniboxDropBrowserTest, DropFilePathText_FromOs) {
  ASSERT_NO_FATAL_FAILURE(SetUpOmniboxDropTest(InitialState::kEmpty));
  SimulateTextDrop("file:///tmp/test.html", DragOrigin::kOs);

  ExpectDroppedInto("file:///tmp/test.html");
}

IN_PROC_BROWSER_TEST_F(WebUIOmniboxDropBrowserTest, DropFileLink_FromWebPage) {
  ASSERT_NO_FATAL_FAILURE(SetUpOmniboxDropTest(InitialState::kEmpty));
  SimulateLinkWithTextDrop("file:///tmp/test.html", DragOrigin::kWebPage);

  ExpectDroppedInto("file:///tmp/test.html");
}

// Like the native omnibox, the `javascript:` scheme is stripped from the
// dropped URL. The drag source lets `javascript:` links through (see
// `RenderWidgetHostImpl::StartDragging`), but the toolbar renderer only sees
// about:blank#blocked in their place, so the browser uses the URL it captured
// when the drag entered the toolbar. Like a real link drag, the drop also
// carries the URL as `text/plain`.
IN_PROC_BROWSER_TEST_F(WebUIOmniboxDropBrowserTest,
                       DropJavaScriptLink_FromWebPage) {
  ASSERT_NO_FATAL_FAILURE(SetUpOmniboxDropTest(InitialState::kWithText));
  SimulateLinkWithTextDrop("javascript:alert(1)", DragOrigin::kWebPage);

  ExpectDroppedInto("alert(1)");
}

IN_PROC_BROWSER_TEST_F(WebUIOmniboxDropBrowserTest,
                       DropJavaScriptText_FromWebPage) {
  ASSERT_NO_FATAL_FAILURE(SetUpOmniboxDropTest(InitialState::kEmpty));
  SimulateTextDrop("javascript:alert(1)", DragOrigin::kWebPage);

  ExpectDroppedInto("alert(1)");
}

IN_PROC_BROWSER_TEST_F(WebUIOmniboxDropBrowserTest, DropJavaScriptText_FromOs) {
  ASSERT_NO_FATAL_FAILURE(SetUpOmniboxDropTest(InitialState::kEmpty));
  SimulateTextDrop("javascript:alert(1)", DragOrigin::kOs);

  ExpectDroppedInto("alert(1)");
}

// Plain text from a web page is never synthesized into a non-HTTP(S) URL, so
// the text is shown as is.
IN_PROC_BROWSER_TEST_F(WebUIOmniboxDropBrowserTest,
                       DropChromeUrlText_FromWebPage) {
  ASSERT_NO_FATAL_FAILURE(SetUpOmniboxDropTest(InitialState::kEmpty));
  SimulateTextDrop("chrome://settings", DragOrigin::kWebPage);

  ExpectDroppedInto("chrome://settings");
}

// A web page process may not request chrome:// URLs, so the drag source
// rewrites the link to about:blank#blocked (see
// `RenderWidgetHostImpl::StartDragging`), while `text/plain` keeps the
// original URL. Like the native omnibox, the link wins.
IN_PROC_BROWSER_TEST_F(WebUIOmniboxDropBrowserTest,
                       DropChromeUrlLink_FromWebPage) {
  ASSERT_NO_FATAL_FAILURE(SetUpOmniboxDropTest(InitialState::kEmpty));
  content::DropData drop_data;
  drop_data.did_originate_from_renderer = true;
  drop_data.url_infos.emplace_back(GURL(content::kBlockedURL),
                                   std::u16string());
  drop_data.text = u"chrome://settings";
  SimulateDrop(drop_data);

  ExpectDroppedInto(content::kBlockedURL);
}

// See DropUrlText_FromWebPage for why the omnibox text depends on whether a URL
// was synthesized.
IN_PROC_BROWSER_TEST_F(WebUIOmniboxDropBrowserTest, DropChromeUrlText_FromOs) {
  ASSERT_NO_FATAL_FAILURE(SetUpOmniboxDropTest(InitialState::kEmpty));

  if (SimulateTextDrop("chrome://settings", DragOrigin::kOs)) {
    ExpectDroppedInto("chrome://settings/");
  } else {
    ExpectDroppedInto("chrome://settings");
  }
}

class WebUIPageActionBrowserTest : public WebUIToolbarWebViewBrowserTest {
 public:
  WebUIPageActionBrowserTest()
      : WebUIToolbarWebViewBrowserTest(
            {features::kInitialWebUI, features::kWebUILocationBar,
             features::kSkipIPCChannelPausingForNonGuests,
             features::kWebUIInProcessResourceLoadingV2},
            {}) {}

 protected:
  static constexpr char kQueryPageActionIconsJs[] = R"(
      const app = document.querySelector('toolbar-app');
      if (app?.updateComplete) {
        await app.updateComplete;
      }
      const locationBar = app?.shadowRoot?.querySelector('location-bar');
      if (locationBar?.updateComplete) {
        await locationBar.updateComplete;
      }
      const pageActions =
          locationBar?.shadowRoot?.querySelector('page-action-icons');
      if (pageActions?.updateComplete) {
        await pageActions.updateComplete;
      }
      const icons = Array.from(
          pageActions?.shadowRoot?.querySelectorAll('page-action-icon') || []);
  )";

  void SetUpPageActionTest() {
    ui::TrackedElement* element = nullptr;
    WebUIToolbarWebView* toolbar_webview = nullptr;
    views::WebView* web_view = nullptr;
    ASSERT_NO_FATAL_FAILURE(SetUpWebUI(kWebUIToolbarElementIdentifier, &element,
                                       &toolbar_webview, &web_view, browser()));
    ASSERT_TRUE(toolbar_webview);
    ASSERT_TRUE(web_view);
    web_view_ = web_view;

    const ui::ColorProvider* color_provider =
        BrowserView::GetBrowserViewForBrowser(browser())->GetColorProvider();
    ASSERT_TRUE(color_provider);
    action_icon_color_ = color_provider->GetColor(kColorOmniboxActionIcon);
    tonal_bg_color_ =
        color_provider->GetColor(kColorOmniboxIconBackgroundTonal);
    tonal_fg_color_ =
        color_provider->GetColor(kColorOmniboxIconForegroundTonal);

    auto* web_contents = browser()->tab_strip_model()->GetActiveWebContents();
    webui_location_bar_ = toolbar_webview->GetLocationBar();
    ASSERT_TRUE(webui_location_bar_);
    webui_location_bar_->Update(web_contents);

    tabs::TabInterface* tab =
        tabs::TabInterface::MaybeGetFromContents(web_contents);
    ASSERT_TRUE(tab);
    controller_ = page_actions::PageActionController::From(tab);
    ASSERT_TRUE(controller_);
  }

  void TearDownOnMainThread() override {
    controller_ = nullptr;
    webui_location_bar_ = nullptr;
    web_view_ = nullptr;
    WebUIToolbarWebViewBrowserTest::TearDownOnMainThread();
  }

  void EnableAction(actions::ActionId action_id) {
    auto* action_item = actions::ActionManager::Get().FindAction(
        action_id, BrowserActions::From(browser())->root_action_item());
    ASSERT_TRUE(action_item);
    action_item->SetEnabled(true);
  }

  std::optional<SkColor> GetRenderedPageActionIconColor(
      actions::ActionId action_id) {
    if (!web_view_ || !web_view_->GetWebContents()) {
      return std::nullopt;
    }
    const int mojom_id = std::to_underlying(
        webui_toolbar::ActionIdToMojomPageActionId(action_id));
    const std::string script = content::JsReplace(
        std::string("(async () => {") + kQueryPageActionIconsJs +
            R"(
          const icon = icons.find(el => el.state?.pageActionId === $1);
          if (icon?.updateComplete) {
            await icon.updateComplete;
          }
          const iconFromTable =
              icon?.shadowRoot?.querySelector('icon-from-table#icon');
          if (iconFromTable?.updateComplete) {
            await iconFromTable.updateComplete;
          }
          const container =
              iconFromTable?.shadowRoot?.querySelector('#container');
          return container ? getComputedStyle(container).color : '';
        })())",
        mojom_id);
    const content::EvalJsResult result =
        content::EvalJs(web_view_->GetWebContents(), script);
    if (!result.is_ok() || !result.is_string()) {
      return std::nullopt;
    }
    SkColor color;
    if (!content::ParseCssColorString(result.ExtractString(), &color)) {
      return std::nullopt;
    }
    return color;
  }

  std::vector<actions::ActionId> GetRenderedPageActionOrder() {
    if (!web_view_ || !web_view_->GetWebContents()) {
      return {};
    }
    const std::string script = std::string("(async () => {") +
                               kQueryPageActionIconsJs +
                               R"(
      return icons.map(el => el.state?.pageActionId ?? null);
    })())";
    const content::EvalJsResult result =
        content::EvalJs(web_view_->GetWebContents(), script);
    if (!result.is_ok() || !result.is_list()) {
      return {};
    }
    std::vector<actions::ActionId> order;
    for (const base::Value& val : result.ExtractList()) {
      if (!val.is_int()) {
        return {};
      }
      const auto mojom_id =
          static_cast<toolbar_ui_api::mojom::PageActionId>(val.GetInt());
      if (!toolbar_ui_api::mojom::IsKnownEnumValue(mojom_id)) {
        return {};
      }
      order.push_back(webui_toolbar::MojomPageActionIdToActionId(mojom_id));
    }
    return order;
  }

  void ExpectRenderedPageActionOrder(actions::ActionId first,
                                     actions::ActionId second) {
    std::vector<actions::ActionId> order = GetRenderedPageActionOrder();
    ASSERT_GE(order.size(), 2u);
    EXPECT_EQ(first, order[0]);
    EXPECT_EQ(second, order[1]);
  }

  raw_ptr<views::WebView> web_view_ = nullptr;
  raw_ptr<WebUILocationBar> webui_location_bar_ = nullptr;
  raw_ptr<page_actions::PageActionController> controller_ = nullptr;
  SkColor action_icon_color_ = SK_ColorTRANSPARENT;
  SkColor tonal_bg_color_ = SK_ColorTRANSPARENT;
  SkColor tonal_fg_color_ = SK_ColorTRANSPARENT;
};

IN_PROC_BROWSER_TEST_F(WebUIPageActionBrowserTest,
                       AnchoredMessageShowsAndCloses) {
  gfx::ScopedAnimationDurationScaleMode non_zero(
      gfx::ScopedAnimationDurationScaleMode::NON_ZERO_DURATION);
  auto rich_animation_mode = gfx::AnimationTestApi::SetRichAnimationRenderMode(
      gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);

  ASSERT_NO_FATAL_FAILURE(SetUpPageActionTest());

  actions::ActionId target_action_id = kActionShowTranslate;
  ASSERT_NO_FATAL_FAILURE(EnableAction(target_action_id));
  controller_->Show(target_action_id);

  auto& control = webui_location_bar_->page_action_control();
  page_actions::PageActionTestAccessor accessor(browser(), target_action_id);

  // Wait for the icon-only button to render in WebUI and verify transparent
  // background and surrounding action icon color before the anchored message is
  // shown.
  ASSERT_TRUE(
      WaitForTrackedElementVisible(kTranslatePageActionElementId, browser()));
  EXPECT_EQ(SK_ColorTRANSPARENT, accessor.GetBackgroundColor());
  EXPECT_EQ(action_icon_color_,
            GetRenderedPageActionIconColor(target_action_id));

  controller_->SetAnchoredMessageText(target_action_id, u"Test Message");
  controller_->ShowAnchoredMessage(target_action_id,
                                   page_actions::AnchoredMessageConfig{});

  ASSERT_TRUE(base::test::RunUntil([&]() -> bool {
    return control.IsAnchoredMessageShowing(target_action_id) &&
           accessor.GetBackgroundColor() == tonal_bg_color_ &&
           accessor.GetForegroundColor() == tonal_fg_color_;
  }));

  auto* bubble = control.GetAnchoredMessageForTesting(target_action_id);
  ASSERT_TRUE(bubble);
  ASSERT_TRUE(bubble->GetAnchor().GetIfElement());
  EXPECT_EQ(bubble->GetAnchor().GetIfElement()->identifier(),
            kTranslatePageActionElementId);
  EXPECT_FALSE(bubble->GetBubbleFrameView()->layer());
  EXPECT_TRUE(bubble->GetWidget()->IsVisible());
  views::WidgetFadeAnimator* fade_animator =
      bubble->fade_animator_for_testing();
  ASSERT_TRUE(fade_animator);
  EXPECT_EQ(tonal_fg_color_, GetRenderedPageActionIconColor(target_action_id));
  EXPECT_FALSE(accessor.ShouldShowSuggestionChip());
  EXPECT_TRUE(accessor.IsAtMinimumSize());
  EXPECT_TRUE(accessor.IsIconCentered());

  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble->GetWidget());
  controller_->HideAnchoredMessage(target_action_id);

  EXPECT_FALSE(control.IsAnchoredMessageShowing(target_action_id));
  ASSERT_EQ(control.GetAnchoredMessageForTesting(target_action_id), bubble);
  EXPECT_TRUE(bubble->is_closing());
  EXPECT_FALSE(bubble->GetWidget()->IsClosed());
  EXPECT_TRUE(fade_animator->IsFadingOut());

  gfx::AnimationContainerTestApi(fade_animator->container())
      .IncrementTime(base::Milliseconds(150));
  destroyed_waiter.Wait();
  EXPECT_EQ(control.GetAnchoredMessageForTesting(target_action_id), nullptr);

  ASSERT_TRUE(base::test::RunUntil([&]() -> bool {
    return accessor.GetBackgroundColor() == SK_ColorTRANSPARENT;
  }));
  EXPECT_EQ(action_icon_color_,
            GetRenderedPageActionIconColor(target_action_id));
}

IN_PROC_BROWSER_TEST_F(WebUIPageActionBrowserTest,
                       AnchoredMessageDirectWidgetCloseRevertsStylingAndOrder) {
  ASSERT_NO_FATAL_FAILURE(SetUpPageActionTest());
  ASSERT_NO_FATAL_FAILURE(EnableAction(kActionShowMemorySaverChip));
  ASSERT_NO_FATAL_FAILURE(EnableAction(kActionShowTranslate));

  // Show `kActionShowMemorySaverChip` as a suggestion chip and
  // `kActionShowTranslate` as an icon so `kActionShowMemorySaverChip` initially
  // leads at index 0. Use `kSecurityTrustAndPermissions` so
  // `PriorityChipSelector` keeps the suggestion chip visible alongside the
  // `kUserInteraction` anchored message below.
  controller_->OverrideText(kActionShowMemorySaverChip, u"Memory Saver");
  controller_->Show(kActionShowMemorySaverChip);
  controller_->ShowSuggestionChip(
      kActionShowMemorySaverChip,
      {.priority = page_actions::PageActionPriorityCategory::
           kSecurityTrustAndPermissions});
  controller_->Show(kActionShowTranslate);

  auto& control = webui_location_bar_->page_action_control();
  page_actions::PageActionTestAccessor memory_saver_accessor(
      browser(), kActionShowMemorySaverChip);
  page_actions::PageActionTestAccessor translate_accessor(browser(),
                                                          kActionShowTranslate);

  ASSERT_TRUE(
      WaitForTrackedElementVisible(kTranslatePageActionElementId, browser()));
  EXPECT_TRUE(memory_saver_accessor.ShouldShowSuggestionChip());
  EXPECT_EQ(0u, memory_saver_accessor.GetIndex());
  EXPECT_EQ(1u, translate_accessor.GetIndex());
  ExpectRenderedPageActionOrder(kActionShowMemorySaverChip,
                                kActionShowTranslate);
  EXPECT_EQ(SK_ColorTRANSPARENT, translate_accessor.GetBackgroundColor());

  // Showing an anchored message on `kActionShowTranslate` promotes it ahead of
  // the `kActionShowMemorySaverChip` chip and applies tonal pill colors while
  // keeping it at icon-only minimum size.
  controller_->SetAnchoredMessageText(kActionShowTranslate, u"Translate Page?");
  controller_->ShowAnchoredMessage(
      kActionShowTranslate,
      page_actions::AnchoredMessageConfig(
          page_actions::PageActionPriorityCategory::kUserInteraction));

  ASSERT_TRUE(base::test::RunUntil([&]() -> bool {
    return control.IsAnchoredMessageShowing(kActionShowTranslate) &&
           translate_accessor.GetBackgroundColor() == tonal_bg_color_ &&
           translate_accessor.GetForegroundColor() == tonal_fg_color_;
  }));
  EXPECT_EQ(tonal_fg_color_,
            GetRenderedPageActionIconColor(kActionShowTranslate));
  EXPECT_EQ(0u, translate_accessor.GetIndex());
  EXPECT_EQ(1u, memory_saver_accessor.GetIndex());
  ExpectRenderedPageActionOrder(kActionShowTranslate,
                                kActionShowMemorySaverChip);
  EXPECT_TRUE(memory_saver_accessor.ShouldShowSuggestionChip());
  EXPECT_FALSE(translate_accessor.ShouldShowSuggestionChip());
  EXPECT_TRUE(translate_accessor.IsAtMinimumSize());
  EXPECT_TRUE(translate_accessor.IsIconCentered());

  // Close the bubble widget directly (simulating Escape / focus loss) and
  // verify that `OnAnchoredMessageWidgetClose()` notifies WebUI to revert tonal
  // colors and restore page action ordering.
  auto* bubble = control.GetAnchoredMessageForTesting(kActionShowTranslate);
  ASSERT_TRUE(bubble);
  ASSERT_TRUE(bubble->GetWidget());
  bubble->GetWidget()->CloseWithReason(
      views::Widget::ClosedReason::kEscKeyPressed);

  ASSERT_TRUE(base::test::RunUntil([&]() -> bool {
    return !control.IsAnchoredMessageShowing(kActionShowTranslate) &&
           translate_accessor.GetBackgroundColor() == SK_ColorTRANSPARENT;
  }));
  EXPECT_EQ(action_icon_color_,
            GetRenderedPageActionIconColor(kActionShowTranslate));
  EXPECT_TRUE(memory_saver_accessor.ShouldShowSuggestionChip());
  EXPECT_EQ(0u, memory_saver_accessor.GetIndex());
  EXPECT_EQ(1u, translate_accessor.GetIndex());
  ExpectRenderedPageActionOrder(kActionShowMemorySaverChip,
                                kActionShowTranslate);
}

class WebUIToolbarAlreadyExistsForTheSameProfileOnInitTest
    : public WebUIToolbarWebViewBrowserTest {
 public:
  void SetUpInProcessBrowserTestFixture() override {
    WebUIToolbarWebViewBrowserTest::SetUpInProcessBrowserTestFixture();
    histogram_tester_ = std::make_unique<base::HistogramTester>();
  }

 protected:
  std::unique_ptr<base::HistogramTester> histogram_tester_;
};

IN_PROC_BROWSER_TEST_F(WebUIToolbarAlreadyExistsForTheSameProfileOnInitTest,
                       FirstProcessRecordsFalse) {
  content::FetchHistogramsFromChildProcesses();
  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();

  histogram_tester_->ExpectUniqueSample(
      "InitialWebUI.Toolbar.ProcessAlreadyExistsForTheSameProfileOnCreation",
      false, 1);
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarAlreadyExistsForTheSameProfileOnInitTest,
                       SharesProcessWithDifferentTopChromeWebUI) {
  // Destroy the first window's Toolbar process by destroying its WebContents.
  WebUIToolbarWebView* webui_toolbar_view = ::GetWebUIToolbarWebView(browser());
  ASSERT_TRUE(webui_toolbar_view);
  webui_toolbar_view->GetWebViewForTesting()->SetOwnedWebContents(nullptr);

  // Launch a different Top Chrome WebUI process (e.g. Tab Search) by opening a
  // new tab and navigating it to Tab Search.
  GURL tab_search_url("chrome://tab-search.top-chrome/");
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), tab_search_url,
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  content::WebContents* tab_search_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();

  // Create a second browser window, which creates a toolbar for that window.
  base::HistogramTester histograms;
  BrowserWindowInterface* second_browser =
      CreateBrowser(browser()->GetProfile());
  ASSERT_TRUE(second_browser);
  WaitForInitialWebUIToolbar(second_browser);

  // The toolbar shares the Tab Search process.
  EXPECT_EQ(
      GetWebUIWebContents(second_browser)->GetPrimaryMainFrame()->GetProcess(),
      tab_search_contents->GetPrimaryMainFrame()->GetProcess());

  content::FetchHistogramsFromChildProcesses();
  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();

  // No process is created for the toolbar, so nothing is recorded.
  histograms.ExpectTotalCount(
      "InitialWebUI.Toolbar.ProcessAlreadyExistsForTheSameProfileOnCreation",
      0);
}

class WebUIToolbarWebViewContentSettingsBrowserTest
    : public WebUIToolbarWebViewBrowserTest {
 public:
  WebUIToolbarWebViewContentSettingsBrowserTest()
      : WebUIToolbarWebViewBrowserTest(
            {features::kInitialWebUI, features::kWebUIReloadButton,
             features::kWebUILocationBar,
             features::kSkipIPCChannelPausingForNonGuests,
             features::kWebUIInProcessResourceLoadingV2},
            {}) {}

  void SetUpOnMainThread() override {
    WebUIToolbarWebViewBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    ASSERT_TRUE(embedded_test_server()->Start());
  }

 protected:
  void TriggerContentBlocked(content::WebContents* web_contents,
                             ContentSettingsType type) {
    Profile* profile =
        Profile::FromBrowserContext(web_contents->GetBrowserContext());
    HostContentSettingsMapFactory::GetForProfile(profile)
        ->SetDefaultContentSetting(type, CONTENT_SETTING_BLOCK);

    auto* settings = content_settings::PageSpecificContentSettings::GetForFrame(
        web_contents->GetPrimaryMainFrame());
    ASSERT_TRUE(settings);
    settings->OnContentBlocked(type);

    WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView(browser());
    webui_toolbar_view->GetLocationBar()->UpdateContentSettingsIcons();
  }

  bool IsIconVisible(content::WebContents* web_contents,
                     toolbar_ui_api::mojom::ContentSettingImageType type) {
    return content::EvalJs(web_contents,
                           base::StringPrintf(R"(
      (() => {
        const icon = %s;
        return !!icon && icon.checkVisibility();
      })()
    )",
                                              GetContentSettingIcon(type)))
        .ExtractBool();
  }

  GURL GetTestURL() {
    return embedded_test_server()->GetURL("foo.test", "/title1.html");
  }
};

IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewContentSettingsBrowserTest,
                       IconVisibilityAndState) {
  WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView(browser());
  ASSERT_TRUE(webui_toolbar_view);
  ASSERT_TRUE(webui_toolbar_view->GetLocationBar());
  views::WebView* web_ui_view = webui_toolbar_view->GetWebViewForTesting();
  content::WebContents* web_ui_contents = web_ui_view->GetWebContents();
  ASSERT_TRUE(web_ui_contents);

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GetTestURL()));
  content::WebContents* active_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();

  // Block images.
  TriggerContentBlocked(active_contents, ContentSettingsType::IMAGES);

  // Verify icon appears in WebUI.
  auto type = toolbar_ui_api::mojom::ContentSettingImageType::kImages;
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return IsIconVisible(web_ui_contents, type); }));

  // Verify tooltip and ARIA label.
  std::string expected_tooltip =
      l10n_util::GetStringUTF8(IDS_BLOCKED_IMAGES_MESSAGE);
  EXPECT_EQ(expected_tooltip,
            content::EvalJs(web_ui_contents, base::StringPrintf(
                                                 R"(
    %s.shadowRoot.querySelector('toolbar-chip-button').tooltip
  )",
                                                 GetContentSettingIcon(type))));
  EXPECT_EQ(expected_tooltip,
            content::EvalJs(web_ui_contents, base::StringPrintf(
                                                 R"(
    %s.shadowRoot.querySelector('toolbar-chip-button').ariaLabel
  )",
                                                 GetContentSettingIcon(type))));
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewContentSettingsBrowserTest,
                       ExplanatoryTextAndAnimation) {
  WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView(browser());
  ASSERT_TRUE(webui_toolbar_view);
  ASSERT_TRUE(webui_toolbar_view->GetLocationBar());
  views::WebView* web_ui_view = webui_toolbar_view->GetWebViewForTesting();
  content::WebContents* web_ui_contents = web_ui_view->GetWebContents();

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GetTestURL()));
  content::WebContents* active_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();

  // Block ads, which has explanatory text.
  TriggerContentBlocked(active_contents, ContentSettingsType::ADS);

  auto type = toolbar_ui_api::mojom::ContentSettingImageType::kAds;
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return IsIconVisible(web_ui_contents, type); }));

  // Verify state property has correct explanatory text.
  std::string expected_text =
      l10n_util::GetStringUTF8(IDS_BLOCKED_ADS_PROMPT_TITLE);

  ASSERT_TRUE(base::test::RunUntil([&web_ui_contents, &expected_text, type] {
    return content::EvalJs(web_ui_contents,
                           base::StringPrintf(R"(
    (() => {
      const icon = %s;
      return !!icon && icon.state.explanatoryString === '%s';
    })()
  )",
                                              GetContentSettingIcon(type),
                                              expected_text.c_str()))
        .ExtractBool();
  }));
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewContentSettingsBrowserTest,
                       MultipleIcons) {
  WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView(browser());
  ASSERT_TRUE(webui_toolbar_view);
  ASSERT_TRUE(webui_toolbar_view->GetLocationBar());
  views::WebView* web_ui_view = webui_toolbar_view->GetWebViewForTesting();
  content::WebContents* web_ui_contents = web_ui_view->GetWebContents();

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GetTestURL()));
  content::WebContents* active_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();

  TriggerContentBlocked(active_contents, ContentSettingsType::COOKIES);
  TriggerContentBlocked(active_contents, ContentSettingsType::GEOLOCATION);

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return IsIconVisible(
               web_ui_contents,
               toolbar_ui_api::mojom::ContentSettingImageType::kCookies) &&
           IsIconVisible(
               web_ui_contents,
               toolbar_ui_api::mojom::ContentSettingImageType::kGeolocation);
  }));
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewContentSettingsBrowserTest,
                       ContentSettingIconSuppressionE2E) {
  WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView(browser());
  ASSERT_TRUE(webui_toolbar_view);
  views::WebView* web_ui_view = webui_toolbar_view->GetWebViewForTesting();
  content::WebContents* web_ui_contents = web_ui_view->GetWebContents();

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GetTestURL()));
  content::WebContents* active_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();

  TriggerContentBlocked(active_contents, ContentSettingsType::COOKIES);

  auto type = toolbar_ui_api::mojom::ContentSettingImageType::kCookies;
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return IsIconVisible(web_ui_contents, type); }));

  std::string get_icon_js =
      base::StringPrintf(R"((%s)?.shadowRoot.querySelector('#chip'))",
                         GetContentSettingIcon(type).c_str());

  views::NamedWidgetShownWaiter widget_waiter(
      views::test::AnyWidgetTestPasskey{}, "ContentSettingBubbleContents");

  // First click: opens the Bubble.
  EXPECT_TRUE(content::ExecJs(web_ui_contents,
                              DispatchLeftClickSequenceImpl(get_icon_js)));

  views::Widget* bubble_widget = widget_waiter.WaitIfNeededAndGet();
  EXPECT_TRUE(bubble_widget);
  EXPECT_TRUE(bubble_widget->IsVisible());

  auto* location_bar = webui_toolbar_view->GetLocationBar();
  ASSERT_TRUE(location_bar);
  location_bar->content_setting_image_control()
      .SetSuppressionThresholdForTesting(base::Seconds(30));

  // Second click (simulating clicking to close)
  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
  bubble_widget->CloseWithReason(views::Widget::ClosedReason::kLostFocus);
  destroyed_waiter.Wait();

  EXPECT_TRUE(content::ExecJs(web_ui_contents,
                              DispatchLeftClickSequenceImpl(get_icon_js)));

  base::RunLoop run_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, run_loop.QuitClosure(), base::Milliseconds(50));
  run_loop.Run();

  // The Bubble should NOT have reopened!
  EXPECT_FALSE(location_bar->content_setting_image_control().IsBubbleShowing());
}

namespace {

class RwhVisibilityObserver : public content::RenderWidgetHostObserver {
 public:
  explicit RwhVisibilityObserver(content::RenderWidgetHost* rwh) {
    observation_.Observe(rwh);
  }
  void RenderWidgetHostVisibilityChanged(content::RenderWidgetHost*,
                                         bool became_visible) override {
    events_.push_back(became_visible);
  }
  void RenderWidgetHostDestroyed(content::RenderWidgetHost*) override {
    observation_.Reset();
  }
  const std::vector<bool>& events() const { return events_; }

 private:
  std::vector<bool> events_;
  base::ScopedObservation<content::RenderWidgetHost,
                          content::RenderWidgetHostObserver>
      observation_{this};
};

template <typename ViewT>
std::pair<std::unique_ptr<views::Widget>, ViewT*> ShowInStandaloneWidget(
    BrowserWindowInterface* browser,
    std::unique_ptr<ViewT> view) {
  auto widget = std::make_unique<views::Widget>();
  views::Widget::InitParams params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_WINDOW);
  params.context = browser->GetWindow()->GetNativeWindow();
  params.bounds = gfx::Rect(0, 0, 400, 50);
  widget->Init(std::move(params));
  ViewT* view_ptr = widget->GetContentsView()->AddChildView(std::move(view));
  view_ptr->SetBounds(0, 0, 400, 50);
  widget->Show();
  return {std::move(widget), view_ptr};
}

std::unique_ptr<WebUIToolbarWebView> CreateStandaloneToolbar(
    BrowserWindowInterface* target_browser,
    BrowserWindowInterface* command_browser = nullptr) {
  return std::make_unique<WebUIToolbarWebView>(
      target_browser,
      chrome::BrowserCommandController::From(command_browser ? command_browser
                                                             : target_browser),
      /*location_bar=*/nullptr, /*pane=*/nullptr);
}

uint32_t ExpectedSurfaceSyncDeadline() {
  return base::checked_cast<uint32_t>(
      blink::features::kInitialWebUISurfaceSyncDeadlineInFrames.Get());
}

void ExpectKeepVisibleLock(WebUIToolbarWebView* view,
                           content::WebContents* web_contents,
                           bool expect_locked) {
  base::CommandLine::ForCurrentProcess()->RemoveSwitch(
      switches::kDisableBackgroundingOccludedWindowsForTesting);
  web_contents->UpdateWebContentsVisibility(content::Visibility::VISIBLE);
  // On macOS, attaching the child WebView to the unshown NSWindow marks
  // `web_contents` VISIBLE before AddedToWidget() calls LoadInitialURL() and
  // creates the RenderWidgetHostView, so UpdateWebContentsVisibility(VISIBLE)
  // above returns early and leaves the new view hidden. Call WasShown() so the
  // view is showing before simulating occlusion.
  ASSERT_TRUE(web_contents->GetRenderWidgetHostView());
  if (!web_contents->GetRenderWidgetHostView()->IsShowing()) {
    web_contents->WasShown();
  }
  ASSERT_TRUE(web_contents->GetRenderWidgetHostView()->IsShowing());

  RwhVisibilityObserver observer(
      web_contents->GetPrimaryMainFrame()->GetRenderWidgetHost());
  web_contents->UpdateWebContentsVisibility(content::Visibility::OCCLUDED);
  EXPECT_EQ(content::Visibility::OCCLUDED, web_contents->GetVisibility());
  if (expect_locked) {
    EXPECT_TRUE(observer.events().empty());
    view->DidFirstVisuallyNonEmptyPaint();
    EXPECT_EQ(content::Visibility::OCCLUDED, web_contents->GetVisibility());
  }
  EXPECT_THAT(observer.events(), testing::ElementsAre(false));
}

}  // namespace

class WebUIToolbarSurfaceSyncBrowserTest
    : public WebUIToolbarWebViewBrowserTest {
 public:
  WebUIToolbarSurfaceSyncBrowserTest()
      : WebUIToolbarWebViewBrowserTest(
            {features::kInitialWebUI, features::kWebUIReloadButton,
             features::kWebUISplitTabsButton, features::kWebUIHomeButton,
             features::kSkipIPCChannelPausingForNonGuests,
             features::kWebUIInProcessResourceLoadingV2,
             blink::features::kInitialWebUISurfaceSync},
            {}) {}
};

// Verifies that when `blink::features::kInitialWebUISurfaceSync` is enabled,
// initializing the WebUI toolbar overrides the surface synchronization
// deadlines of both the toolbar's native view and the active tab's main web
// contents view to ensure initial UI elements sync without dropping frames.
// Also verifies that these overrides automatically clear after the initial
// paint completes.
IN_PROC_BROWSER_TEST_F(WebUIToolbarSurfaceSyncBrowserTest, SetsDeadlineOnInit) {
  WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView(browser());
  ASSERT_TRUE(webui_toolbar_view);
  views::WebView* web_view = webui_toolbar_view->GetWebViewForTesting();
  ASSERT_TRUE(web_view);
  content::WebContents* web_ui_contents = web_view->GetWebContents();
  ASSERT_TRUE(web_ui_contents);

  content::RenderWidgetHostView* toolbar_rwhv =
      web_ui_contents->GetRenderWidgetHostView();
  ASSERT_TRUE(toolbar_rwhv);

  content::WebContents* active_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(active_contents);
  content::RenderWidgetHostView* main_rwhv =
      active_contents->GetRenderWidgetHostView();
  ASSERT_TRUE(main_rwhv);

  uint32_t expected_deadline = static_cast<uint32_t>(
      blink::features::kInitialWebUISurfaceSyncDeadlineInFrames.Get());

  // Simulate application of specified deadline upon toolbar initialization
  // when active web contents are fully attached.
  webui_toolbar_view->SetSurfaceSyncDeadline(expected_deadline);

  EXPECT_EQ(toolbar_rwhv->GetForceSpecifiedDeadlineForTesting(),
            std::make_optional(expected_deadline));
  EXPECT_EQ(main_rwhv->GetForceSpecifiedDeadlineForTesting(),
            std::make_optional(expected_deadline));

  // Verify that deadlines reset to std::nullopt after the initial paint
  // completion callback fires.
  webui_toolbar_view->DidFirstVisuallyNonEmptyPaint();

  EXPECT_EQ(toolbar_rwhv->GetForceSpecifiedDeadlineForTesting(), std::nullopt);
  EXPECT_EQ(main_rwhv->GetForceSpecifiedDeadlineForTesting(), std::nullopt);
}

class WebUIToolbarKeepPageVisibleBrowserTest
    : public WebUIToolbarWebViewBrowserTest,
      public testing::WithParamInterface<bool> {
 protected:
  WebUIToolbarKeepPageVisibleBrowserTest()
      : WebUIToolbarWebViewBrowserTest(
            {features::kInitialWebUI, features::kWebUISplitTabsButton,
             features::kWebUIHomeButton,
             features::kSkipIPCChannelPausingForNonGuests,
             features::kWebUIInProcessResourceLoadingV2,
             blink::features::kInitialWebUISurfaceSync},
            {}) {
    keep_visible_feature_list_.InitAndEnableFeatureWithParameters(
        features::kWebUIReloadButton,
        {{"WebUIReloadButtonKeepVisibleUntilPaint",
          GetParam() ? "true" : "false"}});
  }

 private:
  base::test::ScopedFeatureList keep_visible_feature_list_;
};

IN_PROC_BROWSER_TEST_P(WebUIToolbarKeepPageVisibleBrowserTest,
                       PreCommitOcclusion) {
  const bool keep_visible = GetParam();
  ASSERT_EQ(keep_visible,
            features::kWebUIReloadButtonKeepVisibleUntilPaint.Get());

  auto webui_toolbar_view = CreateStandaloneToolbar(browser());
  content::WebContents* web_contents =
      webui_toolbar_view->GetWebViewForTesting()->GetWebContents();
  ASSERT_TRUE(web_contents);

  auto [widget, view_ptr] =
      ShowInStandaloneWidget(browser(), std::move(webui_toolbar_view));
  ASSERT_TRUE(web_contents->GetLastCommittedURL().is_empty());
  ASSERT_FALSE(web_contents->CompletedFirstVisuallyNonEmptyPaint());

  ASSERT_NO_FATAL_FAILURE(
      ExpectKeepVisibleLock(view_ptr, web_contents, keep_visible));

  view_ptr->DestroyWebContents();
  widget->CloseNow();
}

INSTANTIATE_TEST_SUITE_P(All,
                         WebUIToolbarKeepPageVisibleBrowserTest,
                         testing::Bool());

class WebUIToolbarPrewarmedSurfaceSyncBrowserTest
    : public WebUIToolbarLifecycleBrowserTest {
 protected:
  WebUIToolbarPrewarmedSurfaceSyncBrowserTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{features::kWebUIInProcessResourceLoadingV2, {}},
         {features::kSkipIPCChannelPausingForNonGuests, {}},
         {features::kInitialWebUI, {}},
         {blink::features::kInitialWebUISurfaceSync, {}},
         {features::kWebUIReloadButton,
          {{"WebUIReloadButtonPrewarmWebUI", "true"},
           {"WebUIReloadButtonPrewarmWebUIPreNavigate", "true"},
           {"WebUIReloadButtonKeepVisibleUntilPaint", "true"}}}},
        {features::kPreloadTopChromeWebUI});
  }
};

// Verifies that re-adding a toolbar view to a widget while still kPending but
// after DidFirstVisuallyNonEmptyPaint() does not re-install the SurfaceSync
// deadline or KeepPageVisible() lock.
IN_PROC_BROWSER_TEST_F(
    WebUIToolbarPrewarmedSurfaceSyncBrowserTest,
    AddedToWidgetAfterFirstPaintSkipsDeadlineAndKeepVisible) {
  auto toolbar = CreateStandaloneToolbar(browser());
  auto init_hold = toolbar->HoldPageInitializationForTesting();
  content::WebContents* web_contents =
      toolbar->GetWebViewForTesting()->GetWebContents();
  ASSERT_TRUE(web_contents);

  auto [widget1, view_ptr] =
      ShowInStandaloneWidget(browser(), std::move(toolbar));
  content::RenderWidgetHostView* toolbar_rwhv =
      web_contents->GetRenderWidgetHostView();
  content::RenderWidgetHostView* main_rwhv = browser()
                                                 ->GetTabStripModel()
                                                 ->GetActiveWebContents()
                                                 ->GetRenderWidgetHostView();
  ASSERT_TRUE(toolbar_rwhv);
  ASSERT_TRUE(main_rwhv);

  const uint32_t expected_deadline = ExpectedSurfaceSyncDeadline();
  EXPECT_EQ(toolbar_rwhv->GetForceSpecifiedDeadlineForTesting(),
            expected_deadline);
  EXPECT_EQ(main_rwhv->GetForceSpecifiedDeadlineForTesting(),
            expected_deadline);

  view_ptr->DidFirstVisuallyNonEmptyPaint();
  EXPECT_EQ(toolbar_rwhv->GetForceSpecifiedDeadlineForTesting(), std::nullopt);
  EXPECT_EQ(main_rwhv->GetForceSpecifiedDeadlineForTesting(), std::nullopt);
  ASSERT_TRUE(view_ptr->IsPendingForTesting());

  auto [widget2, readded_view] = ShowInStandaloneWidget(
      browser(), widget1->GetContentsView()->RemoveChildViewT(view_ptr));
  EXPECT_EQ(web_contents->GetRenderWidgetHostView()
                ->GetForceSpecifiedDeadlineForTesting(),
            std::nullopt);
  EXPECT_EQ(main_rwhv->GetForceSpecifiedDeadlineForTesting(), std::nullopt);
  ASSERT_NO_FATAL_FAILURE(ExpectKeepVisibleLock(readded_view, web_contents,
                                                /*expect_locked=*/false));

  readded_view->DestroyWebContents();
  widget2->CloseNow();
  widget1->CloseNow();
}

class WebUIToolbarAdoptedPrewarmSurfaceSyncBrowserTest
    : public WebUIToolbarPrewarmedSurfaceSyncBrowserTest,
      public testing::WithParamInterface<bool> {};

// Verifies that adopting a preloaded WebContents installs and clears the
// SurfaceSync deadline and KeepPageVisible() lock when unpainted, and skips
// both when first visually non-empty paint already completed.
IN_PROC_BROWSER_TEST_P(WebUIToolbarAdoptedPrewarmSurfaceSyncBrowserTest,
                       DeadlineAndKeepVisible) {
  const bool already_painted = GetParam();
  LifecycleTestSetup setup(browser());
  auto manager = std::make_unique<InitialWebUIManager>(&setup.mock_browser);
  content::WebContents* prewarmed = manager->GetToolbarContentsForTesting();
  ASSERT_TRUE(prewarmed);

  if (already_painted && !prewarmed->CompletedFirstVisuallyNonEmptyPaint()) {
    auto host_web_view =
        std::make_unique<views::WebView>(browser()->GetProfile());
    host_web_view->SetWebContents(prewarmed);
    auto [host_widget, host_web_view_ptr] =
        ShowInStandaloneWidget(browser(), std::move(host_web_view));
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return prewarmed->CompletedFirstVisuallyNonEmptyPaint(); }));
    host_web_view_ptr->SetWebContents(nullptr);
    host_widget->CloseNow();
  }
  ASSERT_EQ(prewarmed->CompletedFirstVisuallyNonEmptyPaint(), already_painted);

  auto toolbar = CreateStandaloneToolbar(&setup.mock_browser, browser());
  ASSERT_EQ(toolbar->GetWebViewForTesting()->GetWebContents(), prewarmed);
  ASSERT_TRUE(toolbar->IsPendingForTesting());

  bool callback_ran = false;
  toolbar->SetDidFirstNonEmptyPaintCallbackForTesting(
      base::BindLambdaForTesting([&]() { callback_ran = true; }));
  EXPECT_EQ(callback_ran, already_painted);

  auto [widget, view_ptr] =
      ShowInStandaloneWidget(browser(), std::move(toolbar));
  content::RenderWidgetHostView* rwhv = prewarmed->GetRenderWidgetHostView();
  ASSERT_TRUE(rwhv);
  EXPECT_EQ(rwhv->GetForceSpecifiedDeadlineForTesting(),
            already_painted
                ? std::nullopt
                : std::make_optional(ExpectedSurfaceSyncDeadline()));

  ASSERT_NO_FATAL_FAILURE(ExpectKeepVisibleLock(
      view_ptr, prewarmed, /*expect_locked=*/!already_painted));
  EXPECT_EQ(prewarmed->GetRenderWidgetHostView()
                ->GetForceSpecifiedDeadlineForTesting(),
            std::nullopt);
  EXPECT_TRUE(callback_ran);

  view_ptr->DestroyWebContents();
  widget->CloseNow();
}

INSTANTIATE_TEST_SUITE_P(All,
                         WebUIToolbarAdoptedPrewarmSurfaceSyncBrowserTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "AlreadyPainted" : "Unpainted";
                         });

class WebUIToolbarWebViewPermissionBrowserTest
    : public WebUIToolbarWebViewBrowserTest,
      public testing::WithParamInterface<permissions::RequestType> {
 protected:
  WebUIToolbarWebViewPermissionBrowserTest()
      : WebUIToolbarWebViewBrowserTest(
            {features::kInitialWebUI, features::kWebUILocationBar},
            {}) {}
};

IN_PROC_BROWSER_TEST_P(WebUIToolbarWebViewPermissionBrowserTest,
                       PermissionChipE2E) {
  WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView(browser());
  ASSERT_TRUE(webui_toolbar_view);
  views::WebView* web_view = webui_toolbar_view->GetWebViewForTesting();
  content::WebContents* web_contents = web_view->GetWebContents();

  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/empty.html")));

  test::PermissionRequestManagerTestApi test_api(browser());
  permissions::PermissionRequestObserver observer(
      browser()->GetTabStripModel()->GetActiveWebContents());

  EXPECT_NE(nullptr, test_api.manager());
  test_api.AddSimpleRequest(browser()
                                ->GetTabStripModel()
                                ->GetActiveWebContents()
                                ->GetPrimaryMainFrame(),
                            GetParam());

  observer.Wait();

  std::string get_chip_js =
      "document.querySelector('toolbar-app')?.shadowRoot?"
      ".querySelector('location-bar')?.shadowRoot?"
      ".querySelector('permission-dashboard')?.shadowRoot?"
      ".querySelector('#request-chip')?.shadowRoot?"
      ".querySelector('#chip')";

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(web_contents,
                           base::StrCat({get_chip_js, "?.offsetWidth > 0"}))
        .ExtractBool();
  }));

  auto* location_bar = webui_toolbar_view->GetLocationBar();
  ASSERT_TRUE(location_bar);

  // Once the chip finishes its expand animation, it will automatically trigger
  // the bubble to open. We do not need to manually click the chip.
  views::Widget* bubble_widget = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&]() {
    auto* chip_controller = location_bar->GetChipController();
    if (!chip_controller) {
      return false;
    }
    bubble_widget = chip_controller->GetBubbleWidget();
    return bubble_widget && bubble_widget->IsVisible();
  }));

  ASSERT_TRUE(location_bar->GetPermissionDashboardController());
  location_bar->GetPermissionDashboardController()
      ->SetSuppressionThresholdForTesting(base::Seconds(1));

  // Test the suppression logic: simulating the OS closing the bubble due to
  // focus loss, followed immediately by the async Mojo IPCs arriving from the
  // WebUI click that caused the focus loss.
  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
  bubble_widget->CloseWithReason(views::Widget::ClosedReason::kLostFocus);
  destroyed_waiter.Wait();

  EXPECT_TRUE(content::ExecJs(web_contents,
                              DispatchLeftClickSequenceImpl(get_chip_js)));

  base::RunLoop run_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, run_loop.QuitClosure(), base::Milliseconds(50));
  run_loop.Run();

  // The Permission Prompt Bubble should NOT have reopened!
  EXPECT_FALSE(test_api.manager()->IsRequestInProgress());
}

// TODO(crbug.com/532463469): Flaky on ChromeOS.
#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_LocationIconSuppressionE2E DISABLED_LocationIconSuppressionE2E
#else
#define MAYBE_LocationIconSuppressionE2E LocationIconSuppressionE2E
#endif
IN_PROC_BROWSER_TEST_F(WebUIToolbarWebViewPermissionBrowserTest,
                       MAYBE_LocationIconSuppressionE2E) {
  WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView(browser());
  ASSERT_TRUE(webui_toolbar_view);
  views::WebView* web_view = webui_toolbar_view->GetWebViewForTesting();
  content::WebContents* web_contents = web_view->GetWebContents();

  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/empty.html")));

  std::string get_icon_js =
      "document.querySelector('toolbar-app')?.shadowRoot?"
      ".querySelector('location-bar')?.shadowRoot?"
      ".querySelector('location-icon')?.shadowRoot?"
      ".querySelector('#button')";

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(web_contents,
                           base::StrCat({get_icon_js, " !== null && ",
                                         get_icon_js, ".offsetHeight > 0"}))
        .ExtractBool();
  }));

  views::NamedWidgetShownWaiter widget_waiter(
      views::test::AnyWidgetTestPasskey{}, "PageInfoBubbleView");

  // First click: opens the Page Info Bubble.
  EXPECT_TRUE(content::ExecJs(web_contents,
                              DispatchLeftClickSequenceImpl(get_icon_js)));

  views::Widget* bubble_widget = widget_waiter.WaitIfNeededAndGet();
  EXPECT_TRUE(bubble_widget);
  EXPECT_TRUE(bubble_widget->IsVisible());

  auto* location_bar = webui_toolbar_view->GetLocationBar();
  ASSERT_TRUE(location_bar);
  location_bar->SetSuppressionThresholdForTesting(base::Seconds(30));

  // Second click (simulating clicking to close): the pointerdown should trigger
  // OnLhsChipMousePressed which sets suppress_lhs_chip_clicked_, and then
  // the bubble closes natively due to focus loss. Since JS events don't
  // natively trigger blur, we explicitly close the bubble.
  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
  bubble_widget->CloseWithReason(views::Widget::ClosedReason::kLostFocus);
  destroyed_waiter.Wait();

  EXPECT_TRUE(content::ExecJs(web_contents,
                              DispatchLeftClickSequenceImpl(get_icon_js)));

  base::RunLoop run_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, run_loop.QuitClosure(), base::Milliseconds(50));
  run_loop.Run();

  // The Page Info Bubble should NOT have reopened!
  EXPECT_FALSE(PageInfoBubbleViewBase::IsShowing(web_contents));
}

INSTANTIATE_TEST_SUITE_P(
    All,
    WebUIToolbarWebViewPermissionBrowserTest,
    testing::Values(permissions::RequestType::kGeolocation,
                    permissions::RequestType::kCameraStream,
                    permissions::RequestType::kMicStream));

// Test fixture evaluating true cold startup and mid-session reload state
// delivery across non-prewarmed WebUI Toolbar sessions for bug 530370659.
//
// By registering `SyncOnlyWebUIToolbarControllerFactory`, all tests within this
// fixture operate under strict asynchronous Mojo quarantine where
// `ToolbarUIService` is severed via `BindInterface()`. This ensures that
// verified initial boot snapshots inside `initialBootSnapshotForTesting` and
// live DOM properties originated strictly via synchronous startup transport
// across `loadTimeData` or `SetWebUIProperty` without requiring asynchronous
// message loop recovery.
class WebUIToolbarSynchronousStartupBrowserTest
    : public WebUIToolbarWebViewBrowserTest {
 public:
  WebUIToolbarSynchronousStartupBrowserTest()
      : WebUIToolbarWebViewBrowserTest(
            {features::kInitialWebUI, features::kWebUIReloadButton,
             features::kWebUIBackForwardButton,
             features::kWebUIInProcessResourceLoadingV2,
             blink::features::kInitialWebUISurfaceSync,
             features::kSkipIPCChannelPausingForNonGuests},
            {}) {}

  void SetUpOnMainThread() override {
    WebUIToolbarWebViewBrowserTest::SetUpOnMainThread();
    factory_registration_ =
        std::make_unique<content::ScopedWebUIControllerFactoryRegistration>(
            &factory_);
  }

 private:
  SyncOnlyWebUIToolbarControllerFactory factory_;
  std::unique_ptr<content::ScopedWebUIControllerFactoryRegistration>
      factory_registration_;
};

// Verifies that when a cold browser window (`BrowserView`) initializes over a
// tab containing existing navigation history where `can_go_back` is `true`, the
// WebUI toolbar populates accurately and synchronously on initial paint without
// any manual reloads.
//
// Because `SyncOnlyWebUIToolbarControllerFactory` severs asynchronous Mojo
// connections across `BindInterface()`, asserting `#back.state.enabled` equals
// `true` directly upon cold window display confirms that the initial window
// dependencies accurately hydrated synchronous startup data during early
// `BrowserView::Init()` sequences.
// TODO(crbug.com/540971327): Test is flaky on Linux and ChromeOS.
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
#define MAYBE_ColdWindowLaunch DISABLED_ColdWindowLaunch
#else
#define MAYBE_ColdWindowLaunch ColdWindowLaunch
#endif
IN_PROC_BROWSER_TEST_F(WebUIToolbarSynchronousStartupBrowserTest,
                       MAYBE_ColdWindowLaunch) {
  // Set up active multi-tab profile/session.
  // Tab 0 has history.
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL("chrome://version")));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL("chrome://about")));

  // Tab 1 is just another tab to make it a multi-tab session.
  chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);

  // Move Tab 0 (with history) to a new browser window.
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  chrome::MoveTabsToNewWindow(browser(), {0});
  BrowserWindowInterface* new_browser = browser_created_observer.Wait();
  ASSERT_TRUE(new_browser);

  // Set up WebUI on the new window and get views.
  ui::TrackedElement* element = nullptr;
  WebUIToolbarWebView* webui_toolbar_view = nullptr;
  views::WebView* web_view = nullptr;
  ASSERT_NO_FATAL_FAILURE(SetUpWebUI(kWebUIToolbarElementIdentifier, &element,
                                     &webui_toolbar_view, &web_view,
                                     new_browser));
  content::WebContents* toolbar_contents = web_view->GetWebContents();
  ASSERT_TRUE(toolbar_contents);

  // Verify initialized state immediately on first render.
  bool is_initialized =
      content::EvalJs(
          toolbar_contents,
          "document.querySelector('toolbar-app')?.isInitialized_ === true")
          .ExtractBool();
  EXPECT_TRUE(is_initialized);

  AssertToolbarSyncState(toolbar_contents,
                         /*expected_initialized_sync=*/true,
                         /*expected_snapshot_back_enabled=*/true,
                         /*expected_back_enabled=*/true);
}

// Verifies that triggering a mid-session reload across `Reload()` or recovering
// from a crashed renderer process re-evaluates active window state and
// synchronously delivers updated controls data across the re-spawned WebUI
// toolbar render frame.
//
// Because asynchronous Mojo pipelines across `ToolbarUIService` are severed by
// `SyncOnlyWebUIToolbarControllerFactory`, this test proves that
// `WebUIRenderFrameCreated()` correctly queries current window states upon
// reload and immediately hydrates synchronous startup properties right upon
// view boot.
IN_PROC_BROWSER_TEST_F(WebUIToolbarSynchronousStartupBrowserTest,
                       MidSessionReloadRestoresState) {
  // Set up WebUI and get views.
  ui::TrackedElement* element = nullptr;
  WebUIToolbarWebView* webui_toolbar_view = nullptr;
  views::WebView* web_view = nullptr;
  ASSERT_NO_FATAL_FAILURE(SetUpWebUI(kWebUIToolbarElementIdentifier, &element,
                                     &webui_toolbar_view, &web_view,
                                     browser()));
  content::WebContents* toolbar_contents = web_view->GetWebContents();
  ASSERT_TRUE(toolbar_contents);

  // Navigate main browser to create back history.
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL("chrome://version")));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL("chrome://about")));

  // Reload WebUI toolbar to trigger sync startup with new state.
  content::TestNavigationObserver reload_observer(toolbar_contents);
  toolbar_contents->GetController().Reload(content::ReloadType::NORMAL,
                                           /*check_for_repost=*/true);
  reload_observer.Wait();

  // Verify initialized state.
  bool is_initialized =
      content::EvalJs(
          toolbar_contents,
          "document.querySelector('toolbar-app')?.isInitialized_ === true")
          .ExtractBool();
  EXPECT_TRUE(is_initialized);

  AssertToolbarSyncState(toolbar_contents,
                         /*expected_initialized_sync=*/true,
                         /*expected_snapshot_back_enabled=*/true,
                         /*expected_back_enabled=*/true);
}

// Verifies that `chrome.getVariableValue('initialState')` contains
// frame-specific initial state including `initialWebUISurfaceSyncEnabled` in
// real renderer execution.
IN_PROC_BROWSER_TEST_F(WebUIToolbarSynchronousStartupBrowserTest,
                       VerifyFeatureFlagAndInitialStateContract) {
  ui::TrackedElement* element = nullptr;
  WebUIToolbarWebView* webui_toolbar_view = nullptr;
  views::WebView* web_view = nullptr;
  ASSERT_NO_FATAL_FAILURE(SetUpWebUI(kWebUIToolbarElementIdentifier, &element,
                                     &webui_toolbar_view, &web_view,
                                     browser()));
  content::WebContents* toolbar_contents = web_view->GetWebContents();
  ASSERT_TRUE(toolbar_contents);

  std::string initial_state_json =
      content::EvalJs(toolbar_contents,
                      "chrome.getVariableValue('initialState')")
          .ExtractString();
  EXPECT_FALSE(initial_state_json.empty());

  std::optional<base::DictValue> dict = base::JSONReader::ReadDict(
      initial_state_json, base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  ASSERT_TRUE(dict.has_value());

  EXPECT_TRUE(dict->contains("initialWebUISurfaceSyncEnabled"));
  EXPECT_TRUE(dict->contains("isNavigationLoading"));
  EXPECT_TRUE(dict->contains("reloadCanShowMenu"));
  EXPECT_TRUE(dict->contains("backButtonEnabled"));
  EXPECT_TRUE(dict->contains("forwardButtonEnabled"));
  EXPECT_TRUE(dict->contains("homeButtonShouldBeShown"));
  EXPECT_TRUE(dict->contains("batterySaverButtonVisible"));
  EXPECT_TRUE(dict->contains("layoutConstantsVersion"));
  EXPECT_TRUE(dict->contains("touchUi"));
  EXPECT_TRUE(dict->contains("isFallbackPrewarming"));
  EXPECT_TRUE(dict->contains("isProfileEligibleForGlic"));
  EXPECT_TRUE(dict->contains("canShowAvatarForProfile"));
}

// Test fixture that enables all WebUI toolbar controls.
class WebUIToolbarFullyEnabledBrowserTest
    : public WebUIToolbarWebViewBrowserTest {
 public:
  WebUIToolbarFullyEnabledBrowserTest()
      : WebUIToolbarWebViewBrowserTest(
            {
                features::kInitialWebUI,
                features::kWebUIToolbar,
                features::kSkipIPCChannelPausingForNonGuests,
                features::kWebUIInProcessResourceLoadingV2,
            },
            {}) {
  }

  // Waits until all the controls identified by `selectors` are visible. Also
  // verifies that the location-bar is visible and doesn't have the flex-grow
  // property. Returns false on failure.
  [[nodiscard]] bool WaitUntilResponsiveControlsAreVisible(
      const std::vector<std::string_view>& selectors) {
    base::ListValue selector_list;
    for (const auto& selector : selectors) {
      selector_list.Append(selector);
    }
    std::string check_visibility_script = content::JsReplace(
        R"(
          (() => {
            const app = document.querySelector('toolbar-app');
            if (!app || app.getBoundingClientRect().width <= 0) {
              return false;
            }

            // Location bar should be created, and should not have the flexGrow
            // style when all toolbar elements are enabled.
            const locationBar = app.shadowRoot?.querySelector('#location-bar');
            if (!locationBar ||
                window.getComputedStyle(locationBar).flexGrow !== '0') {
              return false;
            }

            for (const selector of $1) {
              const button = app.shadowRoot?.querySelector(selector);
              if (!button || !button.checkVisibility()) {
                return false;
              }
            }

            return true;
          })();
        )",
        std::move(selector_list));

    return base::test::RunUntil([&]() {
      return content::EvalJs(GetWebUIWebContents(), check_visibility_script)
          .ExtractBool();
    });
  }

  void InstallErrorListener() {
    ASSERT_TRUE(content::ExecJs(GetWebUIWebContents(), R"(
      window.__caughtJsErrors = [];
      window.addEventListener('error', (e) => {
        window.__caughtJsErrors.push(e.message || 'unknown error');
      });
    )"));
  }

  void AssertNoJsErrors() {
    EXPECT_EQ(content::EvalJs(GetWebUIWebContents(),
                              "JSON.stringify(window.__caughtJsErrors)")
                  .ExtractString(),
              "[]");
  }

  // Sizing information about an individual ResponsiveControl, along with its
  // id.
  struct ResponsiveControlInfo {
    std::string id;

    int min_width;
    int preferred_width;

    // This is the delta in the width of the entire toolbar between when the
    // control is at preferred width vs min width. It's not `preferred_width -
    // min_width` because of the `min_width` is 0 (i.e., hidden), margins and
    // padding may also be removed.
    int effective_width_delta;
  };

  // Information about all ResponsiveControls that may currently be shown.
  // Excludes controls whose `shouldBeShown()` method currently returns false.
  struct AllResponsiveControlsInfo {
    // The current width of the location bar, beyond its preferred width. This
    // information is often needed because this is the available width that can
    // be consumed before controls start shrinking below their preferred width.
    int location_bar_extra_width;

    // The width of the overflow button when displayed.
    int overflow_button_width;

    std::vector<ResponsiveControlInfo> controls;
  };

  // Retrieves the AllResponsiveControlsInfo, which includes sizes of all
  // responsive controls that should be shown. Forces a layout in case there's a
  // pending layout in flight (to, e.g., size a non-responsive control, like a
  // recently added spacer). Also retrieves the current size of the location bar
  // beyond the preferred size. May only be called when the location bar is
  // currently at least its preferred size. That requirement is solely because
  // of how `location_bar_extra_width` is typically used in tests.
  //
  // Takes `all_controls_info` as an argument so that it can be used with
  // ASSERT_NO_FATAL_FAILURE(), and use ASSERT calls inline. Asserts on error,
  // and leaves `all_controls_info` unchanged. Uses browser() if
  // `browser_instance` is null.
  void MeasureResponsiveControls(
      AllResponsiveControlsInfo& all_controls_info,
      BrowserWindowInterface* browser_instance = nullptr) {
    static constexpr char kMeasureScript[] = R"(
      (() => {
        const app = document.querySelector('toolbar-app');

        // Have to do a layout here to make sure there's been a layout after
        // sizing the spacer. In most cases, we want to make sure changing the
        // spacer size correctly triggers a layout, but since function exists
        // solely to gather sizing information, simplest to manually make sure
        // a fresh layout has been done.
        app.layoutResponsiveControls();

        const controls = app.getResponsiveControls();

        const controlInfos = [];
        let locationBarExtraWidth = 0;

        for (const control of controls) {
          // Only measure sizes of visible controls.
          if (!control.shouldBeShown()) {
            continue;
          }

          const id = control.id;
          const currentWidth = control.getBoundingClientRect().width;

          control.setToPreferredWidth();
          const preferredWidth = control.getBoundingClientRect().width;
          const appSizeAtPreferredWidth = app.getBoundingClientRect().width;

          if (id === 'location-bar') {
            if (currentWidth < preferredWidth) {
              throw 'Location bar less than preferred width';
            }
            locationBarExtraWidth = Math.round(currentWidth - preferredWidth);
          } else {
            if (Math.abs(currentWidth - preferredWidth) >= 1) {
              throw 'Control not at preferred width: ' + control.id;
            }
          }

          control.setToMinWidth();
          const minWidth = control.getBoundingClientRect().width;
          const appSizeAtMinWidth = app.getBoundingClientRect().width;

          controlInfos.push({
            id: id,
            preferredWidth: Math.round(preferredWidth),
            minWidth: Math.round(minWidth),
            effectiveWidthDelta: Math.round(
              appSizeAtPreferredWidth - appSizeAtMinWidth),
          });
        }

        const overflowButton = app.shadowRoot.querySelector('#overflow');
        overflowButton.toggleAttribute('hidden', false);
        const overflowButtonWidth =
            Math.round(overflowButton.getBoundingClientRect().width);

        // Revert control size changes made while measuring widths.
        app.layoutResponsiveControls();

        return {
          locationBarExtraWidth: locationBarExtraWidth,
          overflowButtonWidth: overflowButtonWidth,
          controls: controlInfos,
        };
      })();
    )";

    content::EvalJsResult eval_result =
        content::EvalJs(GetWebUIWebContents(browser_instance), kMeasureScript);
    ASSERT_TRUE(eval_result.is_ok());
    ASSERT_TRUE(eval_result.is_dict());
    const base::DictValue& measure_dict = eval_result.ExtractDict();

    std::optional<int> location_bar_extra_width =
        measure_dict.FindInt("locationBarExtraWidth");
    ASSERT_TRUE(location_bar_extra_width);
    std::optional<int> overflow_button_width =
        measure_dict.FindInt("overflowButtonWidth");
    ASSERT_TRUE(overflow_button_width);
    const base::ListValue* controls_list = measure_dict.FindList("controls");
    ASSERT_TRUE(controls_list);

    std::vector<ResponsiveControlInfo> control_infos;
    for (const base::Value& control_value : *controls_list) {
      ASSERT_TRUE(control_value.is_dict());
      const base::DictValue& control_dict = control_value.GetDict();

      const std::string* id = control_dict.FindString("id");
      ASSERT_TRUE(id);
      std::optional<int> min_width = control_dict.FindInt("minWidth");
      ASSERT_TRUE(min_width);
      std::optional<int> preferred_width =
          control_dict.FindInt("preferredWidth");
      ASSERT_TRUE(preferred_width);
      std::optional<int> effective_width_delta =
          control_dict.FindInt("effectiveWidthDelta");
      ASSERT_TRUE(effective_width_delta);

      control_infos.push_back({
          .id = *id,
          .min_width = *min_width,
          .preferred_width = *preferred_width,
          .effective_width_delta = *effective_width_delta,
      });
    }

    all_controls_info = {
        .location_bar_extra_width = *location_bar_extra_width,
        .overflow_button_width = *overflow_button_width,
        .controls = std::move(control_infos),
    };
  }

  // Checks that the controls in `all_controls_info` are in `expected_order`,
  // which must be ordered from highest to lowest priority. `expected_order`
  // should contain all controls in `all_controls_info`.
  void CheckResponsiveControlOrder(
      AllResponsiveControlsInfo& all_controls_info,
      const std::vector<std::string>& expected_order) {
    std::vector<std::string> actual_order;
    for (const ResponsiveControlInfo& info : all_controls_info.controls) {
      actual_order.push_back(info.id);
    }
    EXPECT_EQ(base::JoinString(actual_order, ","),
              base::JoinString(expected_order, ","));
  }

  // Returns a dictionary mapping control id to actual width for all
  // ResponsiveControls whose shouldBeShown() method currently returns true.
  // Also includes the overflow button, if not hidden. Uses browser() if
  // `browser_instance` is null.
  base::DictValue GetControlSizes(
      BrowserWindowInterface* browser_instance = nullptr) {
    static constexpr char kCheckScript[] = R"(
      (async () => {
        // Wait for an animation frame. This yields control to control, allowing
        // the next layout to occur. Without this, it's possible to starve the
        // Javascript thread on the Javascript code coverage bots, resulting on
        // the layout that triggers the ResizeObserver never occurring, and the
        // RunUntil() in this method timing out.
        await new Promise(resolve => requestAnimationFrame(resolve));
        const app = document.querySelector('toolbar-app');
        const controls = app.getResponsiveControls();
        const actual_widths = {};

        for (const control of controls) {
          if (!control.shouldBeShown()) {
            continue;
          }
          const width = Math.round(control.getBoundingClientRect().width);
          const id = control.id;
          actual_widths[id] = width;
        }

        const overflowButton = app.shadowRoot.querySelector('#overflow');
        if (overflowButton && !overflowButton.hasAttribute('hidden')) {
          actual_widths[overflowButton.id] =
              Math.round(overflowButton.getBoundingClientRect().width);
        }
        return actual_widths;
      })();
    )";

    content::EvalJsResult actual_widths =
        content::EvalJs(GetWebUIWebContents(browser_instance), kCheckScript);
    EXPECT_TRUE(actual_widths.is_ok());
    EXPECT_TRUE(actual_widths.is_dict());
    if (!actual_widths.is_dict()) {
      return base::DictValue();
    }
    return actual_widths.ExtractDict().Clone();
  }

  // Takes a dictionary mapping control id to expected width, and waits until
  // the listed controls, and only those controls, shouldBeShown() and have the
  // provided expected widths.
  void CheckControlSizes(const base::DictValue& expected_widths) {
    EXPECT_TRUE(base::test::RunUntil(
        [&]() { return GetControlSizes() == expected_widths; }));
  }

  // Helper function for testing toolbar control shrinking as available space
  // decreases. Takes the `expected_order` of responsive controls from highest
  // to lowest priority.
  //
  // Measures controls, checks their priority order, and then incrementally
  // grows a spacer to shrink controls in reverse priority order down to their
  // minimum sizes.
  //
  // Note: This helper assumes that the two lowest priority controls (other than
  // the location bar) are the same size as the overflow button, so expanding
  // the spacer so that when the lowest priority button overflows, the overflow
  // button won't fit, so showing it causes the second lowest priority button to
  // also overflow, freeing up exactly the amount of space the overflow button
  // takes.
  void TestShrinkingResponsiveControls(
      const std::vector<std::string>& expected_order) {
    // Create spacer so that any padding it will add is taken into account by
    // the MeasureResponsiveControls() call.
    int spacer_width = 0;
    ASSERT_EQ(SetSpacerWidth(spacer_width), true);

    AllResponsiveControlsInfo all_controls_info;
    ASSERT_NO_FATAL_FAILURE(MeasureResponsiveControls(all_controls_info));

    CheckResponsiveControlOrder(all_controls_info, expected_order);

    // Start by increasing spacer width by locationBarExtraWidth so that all
    // controls, including location bar, are at their preferred size.
    base::DictValue expected_sizes;
    for (const ResponsiveControlInfo& info : all_controls_info.controls) {
      expected_sizes.Set(info.id, info.preferred_width);
    }
    spacer_width += all_controls_info.location_bar_extra_width;
    ASSERT_EQ(SetSpacerWidth(spacer_width), true);
    CheckControlSizes(expected_sizes);

    // Walk through each control in low-to-high priority order, increasing the
    // size of the spacer to exactly hide/shrink the control, checking the
    // resulting sizes are as expected.
    bool overflow_button_shown = false;
    for (int i = all_controls_info.controls.size() - 1; i >= 0; --i) {
      const ResponsiveControlInfo& control = all_controls_info.controls[i];
      spacer_width += control.effective_width_delta;
      ASSERT_EQ(SetSpacerWidth(spacer_width), true);

      expected_sizes.Set(control.id, control.min_width);
      // When the first button overflows, showing the overflow button (which is
      // the same size as a standard button) causes the next lowest priority
      // button to also overflow.
      if (control.id != "location-bar" && !overflow_button_shown) {
        overflow_button_shown = true;
        --i;
        expected_sizes.Set(all_controls_info.controls[i].id,
                           all_controls_info.controls[i].min_width);
        expected_sizes.Set("overflow", all_controls_info.overflow_button_width);
      }
      CheckControlSizes(expected_sizes);
    }
  }
};

// Verifies that, like native ToolbarIconContainerView, the space between an
// action and the divider in the extensions container is treated as window
// caption when the vertical tab strip is shown, while the action itself is not.
// Uses the extensions menu button, which is never moved to the overflow menu,
// so this doesn't depend on the window width.
IN_PROC_BROWSER_TEST_F(WebUIToolbarFullyEnabledBrowserTest,
                       IsPositionInWindowCaptionInExtensionsContainer) {
  WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView(browser());
  ASSERT_TRUE(webui_toolbar_view);
  views::WebView* web_view = webui_toolbar_view->GetWebViewForTesting();
  content::WebContents* web_contents = web_view->GetWebContents();

  // The extensions menu button is shown once there's an extension.
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  ASSERT_TRUE(LoadAndPinExtension(temp_dir));

  // Draggable regions are only collected while the vertical tab strip is shown.
  tabs::VerticalTabStripStateController::From(browser())
      ->SetVerticalTabsEnabled(true);
  // Showing the vertical tab strip moves the toolbar next to the caption
  // buttons, which changes its width and shifts the extensions container.
  views::test::RunScheduledLayout(
      BrowserView::GetBrowserViewForBrowser(browser()));

  // Returns the width of toolbar-app, the bounds of the extensions menu button,
  // and the edges of the gap between the button and the divider. Until both
  // are shown and done animating, returns a string describing what is missing
  // instead.
  static constexpr char kGetMenuButtonAndGapScript[] = R"(
    (async () => {
      // Wait for an animation frame, so that running this script repeatedly
      // doesn't starve the renderer of the frames that lay out the toolbar and
      // report its draggable region.
      await new Promise(resolve => requestAnimationFrame(resolve));
      const app = document.querySelector('toolbar-app');
      const container = app?.shadowRoot?.querySelector('#extensions');
      if (!container) return 'no extensions container';
      if (container.shadowRoot.getAnimations().length) return 'animating';
      const menu = Array.from(
          container.shadowRoot.querySelectorAll('webui-toolbar-extension'))
          .find(el => !!el.state?.id?.extensionsMenuButton);
      const button = menu?.shadowRoot?.querySelector('toolbar-chip-button');
      if (!button) return 'no extensions menu button';
      const divider = container.shadowRoot.querySelector('toolbar-divider');
      if (!divider) return 'no divider';
      const m = button.getBoundingClientRect();
      const d = divider.getBoundingClientRect();
      if (m.width === 0 || d.width === 0) return 'menu button or divider empty';
      const gap = m.right <= d.left ? [m.right, d.left] : [d.right, m.left];
      if (gap[1] <= gap[0]) return 'no gap between menu button and divider';
      return [app.getBoundingClientRect().width, m.left, m.top, m.right,
              m.bottom, gap[0], gap[1]];
    })())";

  // Convert from CSS pixels to DIPs in the WebView's coordinates.
  const double zoom = blink::ZoomLevelToZoomFactor(
      zoom::ZoomController::GetZoomLevelForWebContents(web_contents));

  ToolbarView* toolbar = GetToolbarView();
  auto in_toolbar = [&](const gfx::Point& point_in_web_view) {
    return views::View::ConvertPointToTarget(web_view, toolbar,
                                             point_in_web_view);
  };

  // The bounds come from the renderer's current layout, which script forces
  // synchronously, while the draggable region is reported asynchronously after
  // a later frame. So the region can lag behind the bounds, e.g. while the
  // toolbar is still being resized or the extensions container is updating.
  // Re-read the bounds on every attempt and wait until the region matches.
  std::optional<gfx::Point> menu_center;
  std::optional<gfx::Point> gap;
  std::string last_state;
  const bool region_matches_bounds = base::test::RunUntil([&]() {
    content::EvalJsResult result =
        content::EvalJs(web_contents, kGetMenuButtonAndGapScript);
    if (result.is_string()) {
      last_state = result.ExtractString();
      return false;
    }
    if (!result.is_list()) {
      last_state = "unexpected script result";
      return false;
    }
    const base::ListValue& values = result.ExtractList();
    CHECK_EQ(7u, values.size());
    const double app_width = values[0].GetDouble();
    const double menu_left = values[1].GetDouble();
    const double menu_top = values[2].GetDouble();
    const double menu_right = values[3].GetDouble();
    const double menu_bottom = values[4].GetDouble();
    const double gap_start = values[5].GetDouble();
    const double gap_end = values[6].GetDouble();

    // toolbar-app is laid out to fill the WebView in an animation frame after
    // the WebView's new size reaches the renderer. Until then, the bounds don't
    // reflect the final layout.
    if (std::abs(app_width * zoom - web_view->width()) > 1) {
      last_state = base::StringPrintf("toolbar-app width %.2f, WebView %d",
                                      app_width * zoom, web_view->width());
      return false;
    }

    const int center_y = base::ClampFloor((menu_top + menu_bottom) / 2 * zoom);
    menu_center.emplace(base::ClampFloor((menu_left + menu_right) / 2 * zoom),
                        center_y);
    // Controls are excluded from the draggable region by their enclosed
    // integer bounds, so the middle of the gap is always draggable.
    gap.emplace(base::ClampFloor((gap_start + gap_end) / 2 * zoom), center_y);

    // ToolbarView treats any point outside the WebUI toolbar as window caption,
    // so make sure both points are within the WebView.
    const gfx::Rect web_view_bounds = web_view->GetLocalBounds();
    if (!web_view_bounds.Contains(*gap) ||
        !web_view_bounds.Contains(*menu_center)) {
      last_state = "points outside the WebView";
      return false;
    }

    last_state = "draggable region doesn't match the bounds";
    return toolbar->IsPositionInWindowCaption(in_toolbar(*gap)) &&
           !toolbar->IsPositionInWindowCaption(in_toolbar(*menu_center));
  });
  EXPECT_TRUE(region_matches_bounds) << last_state;

  // On timeout, report which of the expectations didn't hold.
  ASSERT_TRUE(menu_center.has_value()) << last_state;
  ASSERT_TRUE(gap.has_value()) << last_state;
  EXPECT_TRUE(toolbar->IsPositionInWindowCaption(in_toolbar(*gap)));
  EXPECT_FALSE(toolbar->IsPositionInWindowCaption(in_toolbar(*menu_center)));
}

// When all currently supported WebUI controls are enabled, check that Views
// controls are not instantiated.
IN_PROC_BROWSER_TEST_F(WebUIToolbarFullyEnabledBrowserTest, CheckViews) {
  ToolbarView* toolbar_view = GetToolbarView();
  EXPECT_FALSE(toolbar_view->forward_button());
  EXPECT_FALSE(toolbar_view->home_button());
  EXPECT_FALSE(toolbar_view->reload_button());
  EXPECT_FALSE(toolbar_view->location_bar_view());
  EXPECT_FALSE(toolbar_view->custom_tab_bar());
  EXPECT_FALSE(toolbar_view->battery_saver_button());
  EXPECT_FALSE(toolbar_view->avatar_toolbar_button());

  // The ToolbarController is not a view, but manages the Views overflow button.
  // Overflow and layout should be handled entirely in Javascript when all WebUI
  // controls are enabled, so the controller should also be nullptr.
  EXPECT_FALSE(toolbar_view->toolbar_controller());
}

// Tests that the overflowable navigation buttons on the left are shrunk below
// preferred size / are hidden in the expected order. Works by adding a spacer
// to the toolbar, and resizing it so each control no longer fits, in priority
// order. Resizes to exactly make each control overflow, so location bar is
// always its preferred size (or its minimum size), and no extra space is
// available to try to locate to lower priority controls that are already at
// their minimum size.
IN_PROC_BROWSER_TEST_F(WebUIToolbarFullyEnabledBrowserTest,
                       ResponsiveNavigationControlsShrinkToolbar) {
  // Pin home and split tab buttons to ensure they are displayed initially.
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kShowHomeButton, true);
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kPinSplitTabButton,
                                                  true);

  // Wait for home, forward, split tabs, and avatar buttons to be visible.
  ASSERT_TRUE(WaitUntilResponsiveControlsAreVisible({
#if !BUILDFLAG(IS_CHROMEOS)
      // ChromeOS should not show the avatar button.
      kAvatarSelector,
#endif
      kSplitTabsSelector, kForwardSelector, kHomeSelector}));
  // Check that TrackedElements reach a consistent state.
  EXPECT_TRUE(WaitForTrackedElements(
      /*visible=*/{kToolbarBackButtonElementId, kToolbarForwardButtonElementId,
                   kToolbarHomeButtonElementId,
                   kToolbarSplitTabsToolbarButtonElementId},
      /*hidden=*/{kToolbarOverflowButtonElementId}));

  TestShrinkingResponsiveControls(
      {"location-bar",
#if !BUILDFLAG(IS_CHROMEOS)
       // ChromeOS should not show the avatar button.
       "avatar",
#endif
       "split-tabs", "forward", "home"});

  // Check that TrackedElements reach a consistent state.
  EXPECT_TRUE(WaitForTrackedElements(
      /*visible=*/{kToolbarBackButtonElementId,
                   kToolbarOverflowButtonElementId},
      /*hidden=*/{kToolbarForwardButtonElementId, kToolbarHomeButtonElementId,
                  kToolbarSplitTabsToolbarButtonElementId}));
}

// Tests expanding responsive navigation controls in priority order (from
// location bar down to lowest priority button) as available toolbar space
// increases.
//
// Starts with a spacer large enough that all controls are at their minimum
// size, then repeatedly shrinks the spacer by `effective_width_delta + 4` on
// each step, and verifies that each control is the expected size. Each
// iteration, the next highest priority control should be its preferred size,
// and the location bar should be 4 additional pixels beyond its size the
// previous iteration.
//
// The 4 extra pixels are to make sure that any extra space is allocated to the
// location bar. "4" was chosen because several multiples of it are still
// smaller than the icon size, so it won't result in any control reaching its
// preferred size preumaturely, and because it's more interesting than "1".
IN_PROC_BROWSER_TEST_F(WebUIToolbarFullyEnabledBrowserTest,
                       ResponsiveNavigationControlsGrowToolbar) {
  // Pin home and split tab buttons to ensure they are displayed initially.
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kShowHomeButton, true);
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kPinSplitTabButton,
                                                  true);

  // Wait for home, forward, split tabs, and avatar buttons to be visible.
  ASSERT_TRUE(WaitUntilResponsiveControlsAreVisible({
#if !BUILDFLAG(IS_CHROMEOS)
      kAvatarSelector,
#endif
      kSplitTabsSelector, kForwardSelector, kHomeSelector}));

  // Create spacer so that any padding it will add is taken into account by
  // the MeasureResponsiveControls() call.
  int spacer_width = 0;
  ASSERT_EQ(SetSpacerWidth(spacer_width), true);

  AllResponsiveControlsInfo all_controls_info;
  ASSERT_NO_FATAL_FAILURE(MeasureResponsiveControls(all_controls_info));

  CheckResponsiveControlOrder(all_controls_info,
                              {"location-bar",
#if !BUILDFLAG(IS_CHROMEOS)
                               // ChromeOS should not show the avatar button.
                               "avatar",
#endif
                               "split-tabs", "forward", "home"});

  // Calculate spacer width needed to force all controls to their minimum size.
  // Skip adding the home button's delta since showing the overflow button takes
  // up space, which we assume is the same effective width as the home button,
  // so adding deltas for all other buttons should be sufficient to overflow the
  // home button, as well as shrink all those controls to their minimum sizes.
  spacer_width += all_controls_info.location_bar_extra_width;
  base::DictValue expected_sizes;
  for (const ResponsiveControlInfo& info : all_controls_info.controls) {
    if (info.id != "home") {
      spacer_width += info.effective_width_delta;
    }
    expected_sizes.Set(info.id, info.min_width);
  }
  // The overflow button should be shown.
  expected_sizes.Set("overflow", all_controls_info.overflow_button_width);
  ASSERT_EQ(SetSpacerWidth(spacer_width), true);
  CheckControlSizes(expected_sizes);
  // Check that TrackedElements reach a consistent state.
  EXPECT_TRUE(WaitForTrackedElements(
      /*visible=*/{kToolbarBackButtonElementId,
                   kToolbarOverflowButtonElementId},
      /*hidden=*/{kToolbarForwardButtonElementId, kToolbarHomeButtonElementId,
                  kToolbarSplitTabsToolbarButtonElementId}));

  // From highest to lowest priority order, for each control, shrink the spacer
  // by the control's preferred size, plus 4px, and then check the size of all
  // controls. Those extra 4 pixels should go to the location bar.
  int expected_additional_location_bar_length = 0;
  const ResponsiveControlInfo& location_bar_info =
      all_controls_info.controls[0];
  for (size_t i = 0; i < all_controls_info.controls.size(); ++i) {
    SCOPED_TRACE(i);
    const ResponsiveControlInfo& control_info = all_controls_info.controls[i];
    spacer_width -= (control_info.effective_width_delta + 4);
    expected_additional_location_bar_length += 4;
    ASSERT_EQ(SetSpacerWidth(spacer_width), true);

    // If this is the first control, it's the location bar, and its size is set
    // below, taking `expected_additional_location_bar_length` into account.
    if (i != 0) {
      expected_sizes.Set(control_info.id, control_info.preferred_width);
    }
    // If this is the second to last control, the last control will replace the
    // overflow button, so update `expected_sizes` accordingly, expect the
    // overflow button to be hidden, and increment `i` to skip over the last
    // loop iteration.
    if (i == all_controls_info.controls.size() - 2) {
      ++i;
      expected_sizes.Set(all_controls_info.controls[i].id,
                         all_controls_info.controls[i].preferred_width);
      expected_sizes.Remove("overflow");
    }
    // Update location bar, taking into account
    // `expected_additional_location_bar_length`.
    expected_sizes.Set(location_bar_info.id,
                       location_bar_info.preferred_width +
                           expected_additional_location_bar_length);
    CheckControlSizes(expected_sizes);
  }

  // Check that TrackedElements reach a consistent state.
  EXPECT_TRUE(WaitForTrackedElements(
      /*visible=*/{kToolbarBackButtonElementId, kToolbarForwardButtonElementId,
                   kToolbarHomeButtonElementId,
                   kToolbarSplitTabsToolbarButtonElementId},
      /*hidden=*/{kToolbarOverflowButtonElementId}));
}

// Tests that pinning a new button via preferences triggers a layout update that
// overflows the lowest priority visible button when space is limited, and then
// unpins the control and checks that the earlier state is restored.
//
// Starts with home and forward buttons pinned, and sizes the spacer so that
// both forward and home buttons are at their preferred size, but no extra space
// is available. Then pins the split-tabs button via prefs. Since the split-tabs
// button has higher priority than home, split-tabs button is shown at its
// preferred size while home is hidden.
IN_PROC_BROWSER_TEST_F(WebUIToolbarFullyEnabledBrowserTest,
                       ResponsiveNavigationControlsPinUnpinControl) {
  // Pin home button. Forward button is pinned by default. Avatar is always
  // visible.
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kShowHomeButton, true);

  // Wait for expected buttons to be visible.
  ASSERT_TRUE(WaitUntilResponsiveControlsAreVisible({
#if !BUILDFLAG(IS_CHROMEOS)
      // ChromeOS should not show the avatar button.
      kAvatarSelector,
#endif
      kForwardSelector, kHomeSelector}));

  // Create spacer so that any padding it adds is taken into account by
  // the MeasureResponsiveControls() call.
  int spacer_width = 0;
  ASSERT_EQ(SetSpacerWidth(spacer_width), true);

  AllResponsiveControlsInfo all_controls_info;
  ASSERT_NO_FATAL_FAILURE(MeasureResponsiveControls(all_controls_info));

  CheckResponsiveControlOrder(
      all_controls_info,
      // Check that TrackedElements reach a consistent state.
      {"location-bar",
#if !BUILDFLAG(IS_CHROMEOS)
       // ChromeOS should not show the avatar button.
       "avatar",
#endif
       "forward", "home"});
  // Check that TrackedElements reach a consistent state. Don't include the
  // Avatar button, to avoid more ChromeOS-specific #ifs.
  EXPECT_TRUE(WaitForTrackedElements(
      /*visible=*/{kToolbarBackButtonElementId, kToolbarForwardButtonElementId,
                   kToolbarHomeButtonElementId},
      /*hidden=*/{kToolbarSplitTabsToolbarButtonElementId,
                  kToolbarOverflowButtonElementId}));

  // Size spacer so that all currently enabled controls are at their preferred
  // size, but no extra space is available.
  spacer_width += all_controls_info.location_bar_extra_width;
  ASSERT_EQ(SetSpacerWidth(spacer_width), true);
  base::DictValue expected_sizes;
  for (const auto& control_info : all_controls_info.controls) {
    expected_sizes.Set(control_info.id, control_info.preferred_width);
  }
  CheckControlSizes(expected_sizes);
  // Check that TrackedElements reach a consistent state.
  EXPECT_TRUE(WaitForTrackedElements(
      /*visible=*/{kToolbarBackButtonElementId, kToolbarForwardButtonElementId,
                   kToolbarHomeButtonElementId},
      /*hidden=*/{kToolbarSplitTabsToolbarButtonElementId,
                  kToolbarOverflowButtonElementId}));

  // Pin the split-tabs button in prefs. Since the split-tabs button has higher
  // priority than the home button, showing the split-tabs button causes the
  // home button to overflow, which shows the overflow button, causing the
  // forward button to overflow as well.
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kPinSplitTabButton,
                                                  true);
  base::DictValue expected_sizes2 = expected_sizes.Clone();
  // This assumes all buttons are the same size - it uses the preferred size of
  // the last button, the home button, for the split-tabs button.
  expected_sizes2.Set("split-tabs",
                      all_controls_info.controls.back().preferred_width);
  expected_sizes2.Set("overflow", all_controls_info.overflow_button_width);
  expected_sizes2.Set("forward", 0);
  expected_sizes2.Set("home", 0);
  CheckControlSizes(expected_sizes2);
  // Check that TrackedElements reach a consistent state.
  EXPECT_TRUE(WaitForTrackedElements(
      /*visible=*/{kToolbarBackButtonElementId,
                   kToolbarSplitTabsToolbarButtonElementId,
                   kToolbarOverflowButtonElementId},
      /*hidden=*/{kToolbarHomeButtonElementId,
                  kToolbarForwardButtonElementId}));

  // Unpin split-tabs button, returning it to its original state. This should
  // restore us to the state before we enabled the button.
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kPinSplitTabButton,
                                                  false);
  CheckControlSizes(expected_sizes);
  // Check that TrackedElements reach a consistent state.
  EXPECT_TRUE(WaitForTrackedElements(
      /*visible=*/{kToolbarBackButtonElementId, kToolbarForwardButtonElementId,
                   kToolbarHomeButtonElementId},
      /*hidden=*/{kToolbarSplitTabsToolbarButtonElementId,
                  kToolbarOverflowButtonElementId}));
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarFullyEnabledBrowserTest,
                       OverflowButtonRecordsUserAction) {
  const int spacer_width = browser()->GetWindow()->GetBounds().width();
  ASSERT_EQ(SetSpacerWidth(spacer_width), true);
  ASSERT_TRUE(WaitForTrackedElements({kToolbarOverflowButtonElementId}, {}));

  base::UserActionTester user_action_tester;
  ASSERT_TRUE(content::ExecJs(GetWebUIWebContents(),
                              DispatchPointerDownAndUp("#overflow")));
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return user_action_tester.GetActionCount(
               "ResponsiveToolbar.OverflowButtonActivated") == 1;
  }));
}

// Tests that changing pin state of buttons triggers a full priority-based
// layout update even when the overall width needed by enabled buttons remains
// the same.
//
// Starts with split-tabs and forward buttons enabled (home disabled), and sizes
// the spacer so that only split-tabs fits and forward is overflowed. Then
// disables split-tabs and enables home in prefs right in a row, which should
// trigger a single state change notification. Rather than naively switch from
// displaying the split-tabs button for the home button, we must run the
// layoutResponsiveControls(), which should show the forward button while making
// home overflow, due to the forward button having a higher priority..
//
// This test is disabled because we need to be able to show the overflow button
// with one high priority pinnable control shown, and another one not pinned.
// That requires 1 pinnable buttons of lower priority of the pinned button, 1
// overflowable button of priority between those two buttons, and then a fourth
// button of lower priority than the others to be overflowed. The last is needed
// since the overflow button takes up space, so showing it generally requires we
// overflow two buttons. Currently, the split-tabs button is the highest
// priority pinned button, and there are only 2 total supported overflowable
// buttons of lower priority.
//
// TODO(crbug.com/491791965): Once we support overflowing more buttons of
// priority lower than the split-tabs buttons, like the action buttons or media
// button, re-enable this test, using those buttons.
IN_PROC_BROWSER_TEST_F(WebUIToolbarFullyEnabledBrowserTest,
                       DISABLED_ResponsiveNavigationControlsVisibilitySwap) {
  // Enable split-tabs button. Forward button is enabled by default. Leave home
  // disabled.
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kPinSplitTabButton,
                                                  true);
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kShowHomeButton,
                                                  false);

  // Wait for split-tabs and forward buttons to be visible.
  ASSERT_TRUE(WaitUntilResponsiveControlsAreVisible(
      {kSplitTabsSelector, kForwardSelector}));

  // Create spacer so that any padding it adds is taken into account by
  // the MeasureResponsiveControls() call.
  int spacer_width = 0;
  ASSERT_EQ(SetSpacerWidth(spacer_width), true);

  AllResponsiveControlsInfo all_controls_info;
  ASSERT_NO_FATAL_FAILURE(MeasureResponsiveControls(all_controls_info));

  CheckResponsiveControlOrder(all_controls_info,
                              {"location-bar", "split-tabs", "forward"});

  // Size spacer so that split-tabs button (at index 1) and location bar (at
  // index 0) are shown at preferred size, but forward button (at index 2)
  // overflows (is hidden).
  spacer_width += all_controls_info.location_bar_extra_width;
  spacer_width += all_controls_info.controls[2].effective_width_delta;
  ASSERT_EQ(SetSpacerWidth(spacer_width), true);

  base::DictValue expected_sizes;
  // location-bar
  expected_sizes.Set(all_controls_info.controls[0].id,
                     all_controls_info.controls[0].preferred_width);
  // split-tabs
  expected_sizes.Set(all_controls_info.controls[1].id,
                     all_controls_info.controls[1].preferred_width);
  // forward
  expected_sizes.Set(all_controls_info.controls[2].id,
                     all_controls_info.controls[2].min_width);
  CheckControlSizes(expected_sizes);

  // Disable split-tabs button and enable home button. Rather than displaying
  // home, the higher priority forward button should be shown and home should be
  // hidden.
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kPinSplitTabButton,
                                                  false);
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kShowHomeButton, true);

  base::DictValue expected_sizes_after;
  // location-bar
  expected_sizes_after.Set(all_controls_info.controls[0].id,
                           all_controls_info.controls[0].preferred_width);
  // forward
  expected_sizes_after.Set(all_controls_info.controls[2].id,
                           all_controls_info.controls[2].preferred_width);
  // home
  expected_sizes_after.Set("home", 0);
  CheckControlSizes(expected_sizes_after);
}

// Tests element overflow with the battery saver and media buttons enabled (and
// the home button). Incrementally increases the size of a spacer element,
// checking overflow order as available space on the toolbar decreases.
//
// The battery saver and media buttons aren't supported on all platforms, so
// they are only included in the expectations when actually available.
IN_PROC_BROWSER_TEST_F(WebUIToolbarFullyEnabledBrowserTest,
                       BatterySaverAndMediaButtonShrinkToolbar) {
  // Check whether the battery saver and media buttons are supported at runtime,
  // rather than hardcoding the list of supported platforms, so that this test
  // will automatically start covering them if enabled elsewhere.
  const bool has_battery_saver_button = IsBatterySaverButtonSupported();
  const bool has_media_button = IsMediaButtonSupported();

  // Enable the home button and, if supported, the battery saver and media
  // buttons.
  if (has_battery_saver_button) {
    EnableBatterySaverButton();
  }
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kShowHomeButton, true);
  if (has_media_button) {
    ShowMediaButton();
  }

  // Wait for the forward, home, and supported optional buttons to be visible.
  std::vector<std::string_view> expected_selectors = {kForwardSelector,
                                                      kHomeSelector};
  if (has_battery_saver_button) {
    expected_selectors.push_back(kBatterySaverSelector);
  }
  if (has_media_button) {
    expected_selectors.push_back(kMediaSelector);
  }
  ASSERT_TRUE(WaitUntilResponsiveControlsAreVisible(expected_selectors));

  // The buttons that are expected to overflow once the toolbar is shrunk.
  std::vector<ui::ElementIdentifier> overflowable_elements = {
      kToolbarForwardButtonElementId, kToolbarHomeButtonElementId};
  if (has_battery_saver_button) {
    overflowable_elements.push_back(kToolbarBatterySaverButtonElementId);
  }
  if (has_media_button) {
    overflowable_elements.push_back(kToolbarMediaButtonElementId);
  }

  // Check that TrackedElements reach a consistent state. All the overflowable
  // buttons should be visible.
  EXPECT_TRUE(
      WaitForTrackedElements(/*visible=*/overflowable_elements,
                             /*hidden=*/{kToolbarOverflowButtonElementId}));

  // The ResponsiveControls expected to be visible, from highest to lowest
  // priority.
  std::vector<std::string> expected_order = {"location-bar",
#if !BUILDFLAG(IS_CHROMEOS)
                                             // ChromeOS should not show the
                                             // avatar button.
                                             "avatar",
#endif
                                             "forward", "home"};
  if (has_battery_saver_button) {
    expected_order.push_back("battery-saver");
  }
  if (has_media_button) {
    // The media button has a lower priority than the battery saver button, so
    // appears last, if expected to appear.
    expected_order.push_back("media");
  }
  TestShrinkingResponsiveControls(expected_order);

  // Check that TrackedElements reach a consistent state. The elements we check
  // should have flipped from their initial state.
  EXPECT_TRUE(WaitForTrackedElements(
      /*visible=*/{kToolbarOverflowButtonElementId},
      /*hidden=*/overflowable_elements));
}

// This test makes sure the toolbar-app element is correctly resized in response
// to resizing the browser window. It does not test the specifics of how the
// individual elements are laid out, however, apart from making sure nothing
// exceeds its preferred size except the location bar.
IN_PROC_BROWSER_TEST_F(WebUIToolbarFullyEnabledBrowserTest,
                       ResizingWindowResizesToolbar) {
  // Wait until the expected response controls (e.g. forward button) are
  // visible, to ensure that the renderer has received its initial state.
  ASSERT_TRUE(WaitUntilResponsiveControlsAreVisible({kForwardSelector}));

  InstallErrorListener();

  // Make window wide enough that all controls should fit. This automatically
  // checks that the toolbar-app element is sized appropriately.
  ASSERT_TRUE(SetWindowWidth(1200));

  AllResponsiveControlsInfo all_controls_info;
  ASSERT_NO_FATAL_FAILURE(MeasureResponsiveControls(all_controls_info));

  // Check that no control other than the location bar ends up with a width
  // greater than its preferred width.
  base::DictValue actual_widths = GetControlSizes();
  for (const ResponsiveControlInfo& info : all_controls_info.controls) {
    std::optional<int> actual_width = actual_widths.FindInt(info.id);
    ASSERT_TRUE(actual_width.has_value()) << "Missing control: " << info.id;
    if (info.id == "location-bar") {
      // The window size should be large enough that the location bar is larger
      // than its preferred width.
      EXPECT_GT(*actual_width, info.preferred_width)
          << "for control " << info.id;
    } else {
      // Everything else should be sized to its preferred width, due so much
      // space being available.
      EXPECT_EQ(*actual_width, info.preferred_width)
          << "for control " << info.id;
    }
  }

  // Resize twice more, shrinking once and growing once, making sure the
  // toolbar-app element is sized accordingly.
  ASSERT_TRUE(SetWindowWidth(800));
  ASSERT_TRUE(SetWindowWidth(1200));

  AssertNoJsErrors();
}

// Check that the toolbar is laid out again before it's visibly redrawn. To
// check this, the test installs a ResizeObserver on the toolbar-app and makes
// sure it's never called with a size other than the window size. Since
// ResizeObservers are invoked just before redraw, this should detect if there's
// a redraw before the controls have been resized appropriately.
IN_PROC_BROWSER_TEST_F(WebUIToolbarFullyEnabledBrowserTest,
                       ToolbarAlwaysLaidoutBeforeDraw) {
  int expected_width = GetWebUIToolbar()->bounds().width();

  // Wait until the toolbar-app's width matches that of the WebUIToolbarWebView,
  // signalling that toolbar has been initialized.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(GetWebUIWebContents(),
                           content::JsReplace(R"(
          (() => {
            const app = document.querySelector('toolbar-app');
            return app && app.getBoundingClientRect().width === $1;
          })()
        )",
                                              expected_width))
        .ExtractBool();
  }));

  // Add a ResizeObserver for toolbar-app that appends to a global string if
  // it's ever notified of an unexpected width.
  ASSERT_TRUE(content::ExecJs(GetWebUIWebContents(),
                              content::JsReplace(R"(
        window.__toolbarResizeObservations = '';
        (() => {
          const app = document.querySelector('toolbar-app');
          const observer = new ResizeObserver((entries) => {
            for (const entry of entries) {
              let toolbarWidth = app.getBoundingClientRect().width;
              if (toolbarWidth === $1 &&
                  window.__toolbarResizeObservations === '') {
                continue;
              }
              window.__toolbarResizeObservations +=
                  `${toolbarWidth},${window.innerWidth},$1\n`;
            }
          });
          observer.observe(app);
        })();
      )",
                                                 expected_width)));

  // Enable the home button and wait for it to be displayed.
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kShowHomeButton, true);
  ASSERT_TRUE(WaitUntilResponsiveControlsAreVisible({kHomeSelector}));

  // Enable the bookmarks side panel button and wait for it to be displayed.
  auto* model = PinnedToolbarActionsModel::Get(browser()->GetProfile());
  model->UpdatePinnedState(kActionSidePanelShowBookmarks, true);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(GetWebUIWebContents(), R"(
          (() => {
            const app = document.querySelector('toolbar-app');
            const pinnedContainer =
                app?.shadowRoot?.querySelector('#pinnedToolbarActions');
            if (!pinnedContainer || !pinnedContainer.checkVisibility()) {
              return false;
            }
            const actionButton =
                pinnedContainer.shadowRoot?.querySelector(
                    'pinned-toolbar-action');
            return actionButton && actionButton.checkVisibility();
          })()
        )")
        .ExtractBool();
  }));

  // Call into JS and wait two animation frames for any ResizeObserver callbacks
  // to run, and return the observations string to C++. Have to wait two
  // animation frames because ResizeObservers are only notified after the
  // animation frame callback, so there may be a pending ResizeObserver call if
  // we wait for only one animation frame.
  std::string observations = content::EvalJs(GetWebUIWebContents(), R"(
        new Promise((resolve) => {
          requestAnimationFrame(() => {
            requestAnimationFrame(() => {
              resolve(window.__toolbarResizeObservations);
            });
          });
        })
      )")
                                 .ExtractString();

  EXPECT_EQ(observations, "");
}

// Test with 4 pinned actions are enabled. Adds a spacer and increases its size
// incrementally, verifying the actions are hidden in the expected order. First,
// the leftmost should be hidden together, since the overflow icon is exactly as
// large as a pinned action icon, a single icon cannot be hidden. Then the
// middle control is hidden. And finally, the last control and the divider are
// hidden together.
IN_PROC_BROWSER_TEST_F(WebUIToolbarFullyEnabledBrowserTest,
                       ResponsivePinnedToolbarActionsShrinkToolbar) {
  // Enable 4 pinned action buttons.
  auto* model = PinnedToolbarActionsModel::Get(browser()->GetProfile());
  model->UpdatePinnedState(kActionShowDownloads, true);
  model->UpdatePinnedState(kActionSidePanelShowBookmarks, true);
  model->UpdatePinnedState(kActionSidePanelShowHistoryCluster, true);
  model->UpdatePinnedState(kActionSidePanelShowReadingList, true);

  InstallErrorListener();

  // Helper lambda that returns a comma-separated string of ordered element IDs
  // in #pinnedToolbarActions, prefixing hidden ones with '!' and using
  // '<divider>' for dividers.
  auto get_pinned_actions_state = [&]() -> std::string {
    return content::EvalJs(GetWebUIWebContents(), R"(
          (() => {
            const app = document.querySelector('toolbar-app');
            const pinned =
                app?.shadowRoot?.querySelector('#pinnedToolbarActions');
            if (!pinned) {
              return '';
            }
            return pinned.getActions().map(el => {
              let name = el.isDivider ? '<divider>' : el.getItemId();
              if (!el.checkVisibility()) {
                name = '!' + name;
              }
              return name;
            }).join(',');
          })()
        )")
        .ExtractString();
  };

  // Wait until all 5 pinned actions (4 action buttons + 1 divider at the end)
  // exist and are visible.
  std::vector<std::string> pinned_actions;
  ASSERT_TRUE(base::test::RunUntil([&]() {
    std::string pinned_actions_string = get_pinned_actions_state();
    pinned_actions =
        base::SplitString(pinned_actions_string, ",", base::TRIM_WHITESPACE,
                          base::SPLIT_WANT_NONEMPTY);
    // Check for 5 pinned actions, none hidden.
    if (pinned_actions.size() != 5u ||
        pinned_actions_string.find('!') != std::string::npos) {
      return false;
    }
    // None of the first 4 actions should be a divider.
    for (int i = 0; i < 4; ++i) {
      if (pinned_actions[i] == "<divider>") {
        return false;
      }
    }
    // The last action should be the divider.
    return "<divider>" == pinned_actions[4];
  }));

  // Used shorter names for the actions in this list. These will be used for
  // checking future return values of get_pinned_actions_state(), while avoiding
  // any dependency on initial order of the action buttons.
  std::string id1 = pinned_actions[0];
  std::string id2 = pinned_actions[1];
  std::string id3 = pinned_actions[2];
  std::string id4 = pinned_actions[3];
  std::string divider = pinned_actions[4];

  // As discussed in test description, this test will go through three sets of
  // hidden action buttons. Construct strings representing those three states.
  std::string no_buttons_hidden =
      base::StrCat({id1, ",", id2, ",", id3, ",", id4, ",", divider});
  std::string two_buttons_hidden =
      base::StrCat({"!", id1, ",!", id2, ",", id3, ",", id4, ",", divider});
  std::string three_buttons_hidden =
      base::StrCat({"!", id1, ",!", id2, ",!", id3, ",", id4, ",", divider});
  std::string all_buttons_hidden =
      base::StrCat({"!", id1, ",!", id2, ",!", id3, ",!", id4, ",!", divider});

  // Create spacer so that any padding it adds is taken into account by
  // the MeasureResponsiveControls() call.
  int spacer_width = 0;
  ASSERT_EQ(SetSpacerWidth(spacer_width), true);

  // Set `expected_sizes` so that every ResponsiveControl is expected to be
  // exactly its preferred width. Also record preferred width of the location
  // bar, which will be useful in sizing the spacer correctly.
  AllResponsiveControlsInfo all_controls_info;
  ASSERT_NO_FATAL_FAILURE(MeasureResponsiveControls(all_controls_info));
  int location_bar_preferred_width = 0;
  base::DictValue expected_sizes;
  for (const ResponsiveControlInfo& info : all_controls_info.controls) {
    expected_sizes.Set(info.id, info.preferred_width);
    if (info.id == "location-bar") {
      location_bar_preferred_width = info.preferred_width;
    }
  }
  ASSERT_NE(location_bar_preferred_width, 0);

  // Size spacer so that all currently enabled controls are at their preferred
  // size, but no extra space is available, so growing it by 1 will shrink the
  // lowest priority control.
  spacer_width += all_controls_info.location_bar_extra_width;
  ASSERT_EQ(SetSpacerWidth(spacer_width), true);
  CheckControlSizes(expected_sizes);
  EXPECT_EQ(get_pinned_actions_state(), no_buttons_hidden);

  // For each set of pinned toolbar actions we expect to be hidden, we add a
  // pixel to the spacer, expecting exactly the new set of actions to be hidden,
  // and no other controls. We then expand the spacer so that all other elements
  // are exactly their preferred size, expecting exactly the same things to be
  // hidden before. We're at the exact point where adding one more pixel to the
  // spacer will result in another toolbar action being hidden, if any are
  // still visible.
  for (const std::string& expected_pinned_actions_state :
       {two_buttons_hidden, three_buttons_hidden, all_buttons_hidden}) {
    // Grow spacer by 1 pixel and wait until the expected actions are hidden.
    spacer_width += 1;
    ASSERT_EQ(SetSpacerWidth(spacer_width), true);
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return get_pinned_actions_state() == expected_pinned_actions_state;
    }));

    // Get the size of the pinned toolbar actions with controls hidden.
    base::DictValue current_sizes = GetControlSizes();
    std::optional<int> current_pinned_actions_width =
        current_sizes.FindInt("pinnedToolbarActions");
    ASSERT_TRUE(current_pinned_actions_width.has_value());

    // All extra space should have been taken up by the location bar. Everything
    // else, other than the toolbar actions, should be at their preferred sizes.
    // Get how much the location bar grew by.
    std::optional<int> current_location_bar_width =
        current_sizes.FindInt("location-bar");
    ASSERT_TRUE(current_location_bar_width.has_value());
    ASSERT_GE(*current_location_bar_width, location_bar_preferred_width);

    // Expand the spacer by how much the location bar grew, which should result
    // in everything being its preferred size again, including the location bar,
    // except for the pinned actions control, which should still have the same
    // actions hidden, and be the same size as before.
    spacer_width += *current_location_bar_width - location_bar_preferred_width;
    ASSERT_EQ(SetSpacerWidth(spacer_width), true);

    // Check that sizes are now as expected. `pinnedToolbarActions` should still
    // be `current_pinned_actions_width`, and the overflow button should be
    // visible. Other ResponsiveControls should all be at their preferred sizes,
    // which should already have been put in `expected_sizes`.
    expected_sizes.Set("pinnedToolbarActions", *current_pinned_actions_width);
    expected_sizes.Set("overflow", all_controls_info.overflow_button_width);
    CheckControlSizes(expected_sizes);
    // Check that only the expected buttons are still hidden.
    EXPECT_EQ(get_pinned_actions_state(), expected_pinned_actions_state);
  }

  AssertNoJsErrors();
}

// Verifies that poppedOut pinned toolbar actions (such as when the Customize
// Chrome side panel is open) remain visible when the toolbar overflows, while
// all other responsive controls overflow into the menu.
IN_PROC_BROWSER_TEST_F(WebUIToolbarFullyEnabledBrowserTest,
                       PoppedOutActionStaysVisibleWhenOverflowed) {
  InstallErrorListener();

  // Show Customize Chrome side panel, which causes its pinned action button to
  // pop out and become visible.
  constexpr toolbar_ui_api::mojom::PinnedToolbarAction kPoppedOutAction =
      toolbar_ui_api::mojom::PinnedToolbarAction::kSidePanelShowCustomizeChrome;
  SidePanelUI::From(browser())->Show(SidePanelEntryId::kCustomizeChrome);

  // Wait until the pinned action button is visible.
  ASSERT_TRUE(WaitForPinnedActionVisible(kPoppedOutAction));

  // Add a spacer as wide as the toolbar window to force all overflowable
  // controls to overflow.
  int spacer_width = GetWebUIToolbar()->bounds().width();
  ASSERT_EQ(SetSpacerWidth(spacer_width), true);

  // Verify that the pinned toolbar actions container and its action button
  // remain visible, while all other responsive controls (other than the
  // location bar) are hidden.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(GetWebUIWebContents(), R"(
          (() => {
            const app = document.querySelector('toolbar-app');
            if (!app) {
              return false;
            }
            const pinnedContainer = app?.$['pinnedToolbarActions'];
            if (!pinnedContainer || !pinnedContainer.checkVisibility()) {
              return false;
            }
            const actionButton = pinnedContainer.shadowRoot?.querySelector(
                'pinned-toolbar-action');
            if (!actionButton || !actionButton.checkVisibility()) {
              return false;
            }
            // Check that all other responsive controls are hidden.
            const otherControls = app.getResponsiveControls().filter(
                el => el.id !== 'location-bar' &&
                      el.id !== 'pinnedToolbarActions');
            return otherControls.every(el => !el.checkVisibility());
          })();
        )")
        .ExtractBool();
  }));

  AssertNoJsErrors();
}

// Tests that once lower-priority controls have overflowed, an avatar button
// with label text shrinks as the available space decreases, rather than
// overflowing, until there's not enough room for even a button without a
// label, at which point it overflows.
IN_PROC_BROWSER_TEST_F(WebUIToolbarFullyEnabledBrowserTest,
                       AvatarButtonWithTextShrinksBeforeOverflowing) {
  // ChromeOS only displays the avatar button for regular profiles in some
  // cases, but always displays it for Incognito profiles.
#if BUILDFLAG(IS_CHROMEOS)
  BrowserWindowInterface* target_browser =
      CreateIncognitoBrowser(browser()->GetProfile());
#else
  BrowserWindowInterface* target_browser = browser();
#endif
  ASSERT_TRUE(target_browser);
  content::WebContents* web_contents = GetWebUIWebContents(target_browser);

  // Wait for the avatar button to be displayed and fully set up.
  ASSERT_TRUE(WaitForTrackedElements({kToolbarAvatarButtonElementId}, {},
                                     target_browser));
  AvatarToolbarButtonInterface* avatar_button =
      GetWebUIToolbar(target_browser)->GetAvatarToolbarButtonInterface();
  ASSERT_TRUE(avatar_button);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() -> bool { return avatar_button->IsReadyForIPH(); }));

  // Give the Avatar button a label.
  base::ScopedClosureRunner reset_explicit_state =
      avatar_button->SetExplicitButtonState(
          u"Avatar button text",
          /*accessibility_label=*/std::nullopt,
          /*explicit_action=*/std::nullopt);

  // Wait for the label to be displayed, and for its width animation to finish,
  // so it's measured at its full width below.
  ASSERT_TRUE(base::test::RunUntil([&]() -> bool {
    return content::EvalJs(web_contents, R"(
        (() => {
          const avatar = document.querySelector('toolbar-app').shadowRoot
              .querySelector('#avatar');
          return avatar.getAttribute('label-mode') === 'text' &&
              avatar.$.text.getAnimations().length === 0;
        })())")
        .ExtractBool();
  }));

  // Create spacer so that any padding it will add is taken into account by
  // the MeasureResponsiveControls() call.
  int spacer_width = 0;
  ASSERT_EQ(SetSpacerWidth(spacer_width, target_browser), true);
  AllResponsiveControlsInfo all_controls_info;
  ASSERT_NO_FATAL_FAILURE(
      MeasureResponsiveControls(all_controls_info, target_browser));
  auto avatar_info = std::ranges::find(all_controls_info.controls, "avatar",
                                       &ResponsiveControlInfo::id);
  ASSERT_NE(avatar_info, all_controls_info.controls.end());

  // Calculate the expected width of the avatar button when it's in collapsed
  // state, and only displaying its icon. This is wider than the button width
  // because additional margins are added for the highlight. To calculate, add
  // the icon size to the margins around the avatar button element, when it has
  // a label, which won't be changed when we hide the label, due to space
  // limitations.
  //
  // This uses `all_controls_info.overflow_button_width`, assuming all buttons
  // are the same width.
  const int collapsed_width = all_controls_info.overflow_button_width +
                              content::EvalJs(web_contents, R"(
          (() => {
            const avatar =
                document.querySelector('toolbar-app').shadowRoot
                    .querySelector('#avatar');
            return Math.round(avatar.getBoundingClientRect().width -
                avatar.$.button.getBoundingClientRect().width);
          })())")
                                  .ExtractInt();

  // Use up all space not needed by the avatar button and higher-priority
  // controls (shrinking the location bar down to its preferred width). Space
  // for one lower-priority button is retained, since overflowing the others
  // shows the overflow button, which takes up as much space as one button.
  spacer_width += all_controls_info.location_bar_extra_width;
  bool skipped_button = false;
  for (auto it = avatar_info + 1; it != all_controls_info.controls.end();
       ++it) {
    if (!skipped_button) {
      skipped_button = true;
      continue;
    }
    spacer_width += it->effective_width_delta;
  }
  ASSERT_TRUE(skipped_button);
  ASSERT_EQ(SetSpacerWidth(spacer_width, target_browser), true);

  // Returns the avatar button's width. The width will be 0 if it has
  // overflowed.
  auto get_avatar_width = [&]() {
    // This is -1 if the avatar button is not found, which should not happen.
    int width = GetControlSizes(target_browser).FindInt("avatar").value_or(-1);
    EXPECT_GE(width, 0);
    return width;
  };

  // The avatar button should be at (roughly) its full width. Depending on
  // rounding, the skipped button may or may not have overflowed yet.
  int full_width = 0;
  ASSERT_TRUE(base::test::RunUntil([&]() {
    full_width = get_avatar_width();
    return full_width >= avatar_info->preferred_width - 1 &&
           full_width <= avatar_info->preferred_width;
  }));

  // Removing a pixel of space should shrink the avatar button, rather than
  // overflowing it. All lower priority buttons should remain overflowed.
  ASSERT_EQ(SetSpacerWidth(++spacer_width, target_browser), true);
  EXPECT_TRUE(WaitForTrackedElements({kToolbarOverflowButtonElementId}, {},
                                     target_browser));
  EXPECT_TRUE(base::test::RunUntil([&]() {
    int width = get_avatar_width();
    return width < full_width && width > collapsed_width;
  }));

  // Shrink the avatar button to roughly its collapsed size. The positions of
  // these transitions are only known to within a pixel or so, due to rounding,
  // so leave a pixel of slack. -2 is needed for a single pixel of slack, since
  // we already added 1 to the spacer width since calculating `full_width`.
  spacer_width += full_width - collapsed_width - 2;
  ASSERT_EQ(SetSpacerWidth(spacer_width, target_browser), true);
  EXPECT_TRUE(base::test::RunUntil([&]() {
    int width = get_avatar_width();
    return width >= collapsed_width && width <= collapsed_width + 2;
  }));

  // With even less space, the avatar button should overflow.
  spacer_width += 2;
  ASSERT_EQ(SetSpacerWidth(spacer_width, target_browser), true);
  EXPECT_TRUE(base::test::RunUntil([&]() { return get_avatar_width() == 0; }));
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarFullyEnabledBrowserTest,
                       AvatarRunWhenVisible) {
#if BUILDFLAG(IS_CHROMEOS)
  BrowserWindowInterface* target_browser =
      CreateIncognitoBrowser(browser()->GetProfile());
#else
  BrowserWindowInterface* target_browser = browser();
#endif
  InstallErrorListener();

  ui::TrackedElement* initial_element = WaitForTrackedElementVisible(
      kToolbarAvatarButtonElementId, target_browser);
  ASSERT_TRUE(initial_element);

  AvatarToolbarButtonInterface* avatar =
      GetWebUIToolbar(target_browser)->GetAvatarToolbarButtonInterface();
  ASSERT_TRUE(avatar);

  // When already visible, RunWhenVisible invokes its callback synchronously
  // with the TrackedElement anchor, and `keep_visible` prevents overflow.
  bool visible_called = false;
  base::ScopedClosureRunner visible_keep_token;
  avatar->RunWhenVisible(base::BindLambdaForTesting(
      [&](views::BubbleAnchor anchor, base::ScopedClosureRunner keep_visible) {
        visible_called = true;
        EXPECT_EQ(anchor.GetIfElement(), initial_element);
        EXPECT_FALSE(anchor.GetAnchorRect().IsEmpty());
        EXPECT_EQ(anchor.GetAnchorRect(), initial_element->GetScreenBounds());
        visible_keep_token = std::move(keep_visible);
      }));

  EXPECT_TRUE(visible_called);
  EXPECT_TRUE(visible_keep_token);

  // Force toolbar overflow while `visible_keep_token` is held; forward button
  // overflows while avatar stays visible.
  const int spacer_width = target_browser->GetWindow()->GetBounds().width();
  ASSERT_EQ(SetSpacerWidth(spacer_width, target_browser), true);
  ASSERT_TRUE(WaitForTrackedElements(
      /*visible=*/{kToolbarOverflowButtonElementId,
                   kToolbarAvatarButtonElementId},
      /*hidden=*/{kToolbarForwardButtonElementId}, target_browser));

  // Releasing `visible_keep_token` allows the avatar button to overflow.
  visible_keep_token.RunAndReset();
  ASSERT_TRUE(WaitForTrackedElements(
      /*visible=*/{kToolbarOverflowButtonElementId},
      /*hidden=*/
      {kToolbarForwardButtonElementId, kToolbarAvatarButtonElementId},
      target_browser));

  // When overflowed, overlapping RunWhenVisible calls pop out the avatar
  // button asynchronously and keep it visible until the last token is released.
  bool overflow_called_1 = false;
  base::ScopedClosureRunner overflow_keep_token_1;
  avatar->RunWhenVisible(base::BindLambdaForTesting(
      [&](views::BubbleAnchor anchor, base::ScopedClosureRunner keep_visible) {
        overflow_called_1 = true;
        ui::TrackedElement* popped_out_element =
            GetTrackedElement(kToolbarAvatarButtonElementId, target_browser);
        EXPECT_TRUE(popped_out_element);
        EXPECT_EQ(anchor.GetIfElement(), popped_out_element);
        EXPECT_FALSE(anchor.GetAnchorRect().IsEmpty());
        EXPECT_EQ(anchor.GetAnchorRect(),
                  popped_out_element->GetScreenBounds());
        overflow_keep_token_1 = std::move(keep_visible);
      }));

  bool overflow_called_2 = false;
  base::ScopedClosureRunner overflow_keep_token_2;
  avatar->RunWhenVisible(base::BindLambdaForTesting(
      [&](views::BubbleAnchor anchor, base::ScopedClosureRunner keep_visible) {
        overflow_called_2 = true;
        ui::TrackedElement* popped_out_element =
            GetTrackedElement(kToolbarAvatarButtonElementId, target_browser);
        EXPECT_TRUE(popped_out_element);
        EXPECT_EQ(anchor.GetIfElement(), popped_out_element);
        EXPECT_FALSE(anchor.GetAnchorRect().IsEmpty());
        EXPECT_EQ(anchor.GetAnchorRect(),
                  popped_out_element->GetScreenBounds());
        overflow_keep_token_2 = std::move(keep_visible);
      }));

  EXPECT_FALSE(overflow_called_1);
  EXPECT_FALSE(overflow_called_2);

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return overflow_called_1 && overflow_called_2; }));

  EXPECT_TRUE(overflow_keep_token_1);
  EXPECT_TRUE(overflow_keep_token_2);

  // Releasing the first token keeps the avatar button visible while the second
  // token is still alive.
  overflow_keep_token_1.RunAndReset();
  ASSERT_TRUE(FlushWebUIToolbarPipes(target_browser));
  EXPECT_EQ(content::EvalJs(GetWebUIToolbar(target_browser)
                                ->GetWebViewForTesting()
                                ->GetWebContents(),
                            R"((async () => {
                        const app = document.querySelector('toolbar-app');
                        await app?.updateComplete;
                        await new Promise(r => requestAnimationFrame(
                            () => requestAnimationFrame(r)));
                        return Boolean(app?.$?.['avatar']?.checkVisibility());
                      })())"),
            true);
  EXPECT_TRUE(WaitForTrackedElements(
      /*visible=*/{kToolbarOverflowButtonElementId,
                   kToolbarAvatarButtonElementId},
      /*hidden=*/{kToolbarForwardButtonElementId}, target_browser));

  // Releasing the second token allows the avatar button to overflow again.
  overflow_keep_token_2.RunAndReset();
  ASSERT_TRUE(WaitForTrackedElements(
      /*visible=*/{kToolbarOverflowButtonElementId},
      /*hidden=*/
      {kToolbarForwardButtonElementId, kToolbarAvatarButtonElementId},
      target_browser));

  // When `!CanShowForProfile` is true (e.g. DevTools OTR profile),
  // RunWhenVisible synchronously returns the fallback ToolbarView anchor and an
  // empty `keep_visible`.
  Profile* devtools_profile = browser()->GetProfile()->GetOffTheRecordProfile(
      Profile::OTRProfileID::CreateUniqueForDevTools(),
      /*create_if_needed=*/true);
  ASSERT_FALSE(
      AvatarToolbarButtonInterface::CanShowForProfile(devtools_profile));
  BrowserWindowInterface* devtools_browser = CreateBrowser(devtools_profile);
  AvatarToolbarButtonInterface* devtools_avatar =
      GetWebUIToolbar(devtools_browser)->GetAvatarToolbarButtonInterface();
  ASSERT_TRUE(devtools_avatar);

  bool fallback_called = false;
  devtools_avatar->RunWhenVisible(base::BindLambdaForTesting(
      [&](views::BubbleAnchor anchor, base::ScopedClosureRunner keep_visible) {
        fallback_called = true;
        ASSERT_EQ(
            anchor.GetIfView(),
            BrowserView::GetBrowserViewForBrowser(devtools_browser)->toolbar());
        EXPECT_TRUE(anchor.GetIfView()->GetVisible());
        EXPECT_FALSE(anchor.GetAnchorRect().IsEmpty());
        EXPECT_FALSE(keep_visible);
      }));
  EXPECT_TRUE(fallback_called);
  CloseBrowserSynchronously(devtools_browser);

  // Destroying the browser while RunWhenVisible is waiting on an overflowed
  // avatar button does not invoke the pending callback.
  BrowserWindowInterface* temp_browser =
      CreateIncognitoBrowser(browser()->GetProfile());
  ASSERT_TRUE(WaitForTrackedElementVisible(kToolbarAvatarButtonElementId,
                                           temp_browser));
  ASSERT_EQ(SetSpacerWidth(temp_browser->GetWindow()->GetBounds().width(),
                           temp_browser),
            true);
  ASSERT_TRUE(
      WaitForTrackedElementHidden(kToolbarAvatarButtonElementId, temp_browser));

  bool destroyed_called = false;
  GetWebUIToolbar(temp_browser)
      ->GetAvatarToolbarButtonInterface()
      ->RunWhenVisible(base::BindLambdaForTesting(
          [&](views::BubbleAnchor /*anchor*/,
              base::ScopedClosureRunner /*keep_visible*/) {
            destroyed_called = true;
          }));
  EXPECT_FALSE(destroyed_called);
  CloseBrowserSynchronously(temp_browser);
  EXPECT_FALSE(destroyed_called);

  AssertNoJsErrors();
}

// Tests that pressing an overflowed avatar button that has an explicit action
// runs the action immediately, without waiting for the button to be shown.
// ChromeOS only shows the avatar button for Incognito and Guest profiles, whose
// button states outrank explicit states, so explicit actions never run there.
#if !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(WebUIToolbarFullyEnabledBrowserTest,
                       AvatarExplicitActionRunsWhileOverflowed) {
  BrowserWindowInterface* target_browser = browser();
  InstallErrorListener();

  ASSERT_TRUE(WaitForTrackedElementVisible(kToolbarAvatarButtonElementId,
                                           target_browser));
  AvatarToolbarButtonInterface* avatar =
      GetWebUIToolbar(target_browser)->GetAvatarToolbarButtonInterface();
  ASSERT_TRUE(avatar);

  int action_count = 0;
  base::ScopedClosureRunner reset_explicit_state =
      avatar->SetExplicitButtonState(
          u"Avatar button text",
          /*accessibility_label=*/std::nullopt,
          base::BindLambdaForTesting(
              [&](bool /*is_source_accelerator*/) { ++action_count; }));

  ASSERT_EQ(SetSpacerWidth(target_browser->GetWindow()->GetBounds().width(),
                           target_browser),
            true);
  ASSERT_TRUE(WaitForTrackedElementHidden(kToolbarAvatarButtonElementId,
                                          target_browser));

  avatar->ButtonPressed(/*is_source_accelerator=*/false);
  EXPECT_EQ(action_count, 1);

  // Explicit actions don't anchor UI to the button, so it stays overflowed.
  ASSERT_TRUE(FlushWebUIToolbarPipes(target_browser));
  EXPECT_FALSE(
      GetTrackedElement(kToolbarAvatarButtonElementId, target_browser));

  AssertNoJsErrors();
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

IN_PROC_BROWSER_TEST_F(WebUIToolbarFullyEnabledBrowserTest,
                       AvatarRunWhenVisibleDuringInitialLoad) {
  InstallErrorListener();

  BrowserWindowInterface* new_browser =
      CreateIncognitoBrowser(browser()->GetProfile());
  AvatarToolbarButtonInterface* avatar =
      GetWebUIToolbar(new_browser)->GetAvatarToolbarButtonInterface();
  ASSERT_TRUE(avatar);

  base::test::TestFuture<views::BubbleAnchor, base::ScopedClosureRunner> future;
  avatar->RunWhenVisible(future.GetCallback());
  ASSERT_TRUE(future.Wait());
  auto [resolved_anchor, keep_visible] = future.Take();

  ui::TrackedElement* element =
      GetTrackedElement(kToolbarAvatarButtonElementId, new_browser);
  ASSERT_TRUE(element);
  EXPECT_EQ(resolved_anchor.GetIfElement(), element);
  EXPECT_FALSE(resolved_anchor.GetAnchorRect().IsEmpty());
  EXPECT_EQ(resolved_anchor.GetAnchorRect(), element->GetScreenBounds());
  EXPECT_TRUE(keep_visible);
  resolved_anchor = views::BubbleAnchor();

  AssertNoJsErrors();
}

// Tests that extensions are hidden when there's not enough room for them, and
// that they have lower priority than pinned toolbar actions. The extensions
// menu button should never be hidden.
IN_PROC_BROWSER_TEST_F(WebUIToolbarFullyEnabledBrowserTest,
                       ResponsiveExtensionsShrinkToolbar) {
  auto* model = PinnedToolbarActionsModel::Get(browser()->GetProfile());
  model->UpdatePinnedState(kActionShowDownloads, true);

  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir1;
  base::ScopedTempDir temp_dir2;
  base::ScopedTempDir temp_dir3;
  ASSERT_TRUE(temp_dir1.CreateUniqueTempDir());
  ASSERT_TRUE(temp_dir2.CreateUniqueTempDir());
  ASSERT_TRUE(temp_dir3.CreateUniqueTempDir());
  scoped_refptr<const extensions::Extension> extension1 =
      LoadAndPinExtension(temp_dir1);
  ASSERT_TRUE(extension1);
  scoped_refptr<const extensions::Extension> extension2 =
      LoadAndPinExtension(temp_dir2);
  ASSERT_TRUE(extension2);
  scoped_refptr<const extensions::Extension> extension3 =
      LoadAndPinExtension(temp_dir3);
  ASSERT_TRUE(extension3);

  InstallErrorListener();

  // Pinned extensions are displayed in the order they were pinned, followed by
  // the extensions menu button and the divider.
  const std::string& id1 = extension1->id();
  const std::string& id2 = extension2->id();
  const std::string& id3 = extension3->id();
  const std::string no_extensions_hidden =
      base::StrCat({id1, ",", id2, ",", id3, ",<menu>,<divider>"});
  const std::string all_extensions_hidden =
      base::StrCat({"!", id1, ",!", id2, ",!", id3, ",<menu>,<divider>"});

  // Wait for the three extensions, the extensions menu button, and the divider
  // to be visible.
  ASSERT_TRUE(WaitForExtensionsState(no_extensions_hidden));

  ASSERT_TRUE(WaitForPinnedActionVisible(
      toolbar_ui_api::mojom::PinnedToolbarAction::kShowDownloads));

  // Create spacer so that any padding it adds is taken into account by
  // the MeasureResponsiveControls() call.
  int spacer_width = 0;
  ASSERT_EQ(SetSpacerWidth(spacer_width), true);
  AllResponsiveControlsInfo all_controls_info;
  ASSERT_NO_FATAL_FAILURE(MeasureResponsiveControls(all_controls_info));

  // Size spacer so that all controls are at their preferred size, but no extra
  // space is available.
  base::DictValue preferred_sizes;
  for (const ResponsiveControlInfo& info : all_controls_info.controls) {
    preferred_sizes.Set(info.id, info.preferred_width);
  }
  spacer_width += all_controls_info.location_bar_extra_width;
  ASSERT_EQ(SetSpacerWidth(spacer_width), true);
  CheckControlSizes(preferred_sizes);
  EXPECT_EQ(GetExtensionsState(), no_extensions_hidden);

  // For each extension, from left to right, grow the spacer by one pixel, which
  // should hide only that extension, since extensions are the lowest priority
  // controls. Since extensions don't add items to the overflow menu, the
  // overflow button should not be shown, and all other controls should remain
  // at their preferred sizes, except the location bar, which takes up the space
  // freed by the hidden extension. Then grow the spacer by how much the
  // location bar grew, so everything other than the extensions container is
  // its preferred size again, and growing the spacer by one more pixel will
  // hide the next extension.
  base::DictValue expected_sizes = preferred_sizes.Clone();
  std::optional<int> preferred_location_bar_width =
      preferred_sizes.FindInt("location-bar");
  ASSERT_TRUE(preferred_location_bar_width);
  for (const std::string& expected_extensions_state :
       {base::StrCat({"!", id1, ",", id2, ",", id3, ",<menu>,<divider>"}),
        base::StrCat({"!", id1, ",!", id2, ",", id3, ",<menu>,<divider>"}),
        all_extensions_hidden}) {
    SCOPED_TRACE(expected_extensions_state);
    spacer_width += 1;
    ASSERT_EQ(SetSpacerWidth(spacer_width), true);
    ASSERT_TRUE(WaitForExtensionsState(expected_extensions_state));

    base::DictValue actual_sizes = GetControlSizes();

    // The extensions container should shrink. This code avoids depending on
    // the exact amount of space hiding an action should shrink it by.
    std::optional<int> previous_extensions_width =
        expected_sizes.FindInt("extensions");
    ASSERT_TRUE(previous_extensions_width);
    std::optional<int> actual_extensions_width =
        actual_sizes.FindInt("extensions");
    ASSERT_TRUE(actual_extensions_width);
    EXPECT_LT(*actual_extensions_width, *previous_extensions_width);
    // Set expected extensions element size to actual size, so we can compare
    // expected and actual sizes.
    expected_sizes.Set("extensions", *actual_extensions_width);

    // The location bar should take up the space freed by the hidden extension,
    // minus the extra pixel taken by the spacer.
    std::optional<int> actual_location_bar_width =
        actual_sizes.FindInt("location-bar");
    ASSERT_TRUE(actual_location_bar_width);
    int location_bar_growth =
        *actual_location_bar_width - *preferred_location_bar_width;
    EXPECT_EQ(location_bar_growth,
              *previous_extensions_width - *actual_extensions_width - 1);
    // Set expected location bar size to actual size, so we can compare
    // expected and actual sizes.
    expected_sizes.Set("location-bar", *actual_location_bar_width);

    // This also checks that the overflow button is not shown.
    EXPECT_EQ(actual_sizes, expected_sizes);

    // Grow the spacer by how much the location bar grew. Everything should be
    // its preferred size again, except the extensions container, which should
    // have the same extensions hidden, and be the same size as before.
    spacer_width += location_bar_growth;
    ASSERT_EQ(SetSpacerWidth(spacer_width), true);
    expected_sizes.Set("location-bar", *preferred_location_bar_width);
    CheckControlSizes(expected_sizes);
    EXPECT_EQ(GetExtensionsState(), expected_extensions_state);
  }

  // Make the spacer as wide as the toolbar, which should overflow everything
  // that can be overflowed. The extensions menu button and the divider after
  // it should remain visible.
  ASSERT_EQ(SetSpacerWidth(GetWebUIToolbar()->bounds().width()), true);
  ASSERT_TRUE(WaitForExtensionsState(all_extensions_hidden));
  EXPECT_TRUE(WaitForPinnedActionHidden(
      toolbar_ui_api::mojom::PinnedToolbarAction::kShowDownloads));

  AssertNoJsErrors();
}

// Tests for WebUIToolbarWebView::GetMinimumSize() when the WebUI toolbar is
// fully enabled, and overflow is handled entirely in Javascript.
class WebUIToolbarMinimumSizeBrowserTest
    : public WebUIToolbarFullyEnabledBrowserTest {
 public:
  // Waits until the toolbar has been initialized, as signalled by the forward
  // button, which is pinned by default, being visible.
  [[nodiscard]] bool WaitForToolbarInitialized() {
    return WaitUntilResponsiveControlsAreVisible({kForwardSelector});
  }

  // Returns the minimum width of the toolbar, as calculated by the Javascript
  // layout code. Works by appending a spacer to the toolbar that's as wide as
  // the window, which forces all ResponsiveControls to their minimum width
  // (hiding all controls that can be overflowed), and showing the overflow
  // button if anything was overflowed. Then measures the width of the
  // toolbar-app, excluding the spacer and the gap before it. Removes the spacer
  // and lays out the toolbar again before returning. Returns -1 on failure.
  int GetJsMinimumWidth() {
    content::EvalJsResult result = content::EvalJs(GetWebUIWebContents(), R"(
          (() => {
            const app = document.querySelector('toolbar-app');
            const spacer = document.createElement('div');
            spacer.style.flexShrink = '0';
            spacer.style.width = window.innerWidth + 'px';
            app.shadowRoot.appendChild(spacer);
            app.layoutResponsiveControls();

            const gap = parseFloat(getComputedStyle(app).columnGap) || 0;
            const minWidth = app.getBoundingClientRect().width -
                spacer.getBoundingClientRect().width - gap;

            spacer.remove();
            app.layoutResponsiveControls();
            return Math.round(minWidth);
          })();
        )");
    if (!result.is_ok() || !result.is_int()) {
      ADD_FAILURE() << "Failed to get JS minimum width: " << result;
      return -1;
    }
    return result.ExtractInt();
  }

  // Returns the preferred width of the toolbar, as calculated by the Javascript
  // layout code. Works by hiding the overflow button and setting all
  // ResponsiveControls that should be shown to their preferred width, and then
  // measuring the width of the toolbar-app. Lays out the toolbar again before
  // returning, to restore the controls to their original sizes. Must not be
  // called while there's a spacer in the toolbar, since it would be included in
  // the result. Returns -1 on failure.
  int GetJsPreferredWidth() {
    content::EvalJsResult result = content::EvalJs(GetWebUIWebContents(), R"(
          (() => {
            const app = document.querySelector('toolbar-app');
            const overflowButton = app.shadowRoot.querySelector('#overflow');
            overflowButton.toggleAttribute('hidden', true);
            for (const control of app.getResponsiveControls()) {
              if (control.shouldBeShown()) {
                control.setToPreferredWidth();
              }
            }
            const preferredWidth = app.clientWidth;

            // Lay out again to restore controls to their original sizes.
            app.layoutResponsiveControls();
            return preferredWidth;
          })();
        )");
    if (!result.is_ok() || !result.is_int()) {
      ADD_FAILURE() << "Failed to get JS preferred width: " << result;
      return -1;
    }
    return result.ExtractInt();
  }

  // Returns the number of non-divider pinned toolbar actions in the
  // #pinnedToolbarActions element, whether visible or not.
  int GetNumPinnedActionsInJs() {
    return content::EvalJs(GetWebUIWebContents(), R"(
          (() => {
            const app = document.querySelector('toolbar-app');
            const pinned =
                app?.shadowRoot?.querySelector('#pinnedToolbarActions');
            if (!pinned) {
              return 0;
            }
            return pinned.getActions().filter(el => !el.isDivider).length;
          })()
        )")
        .ExtractInt();
  }

  // Returns true if the ResponsiveControl matching `selector` exists and its
  // shouldBeShown() method returns true. The control may still be hidden due
  // to overflow.
  bool ShouldControlBeShown(std::string_view selector) {
    return content::EvalJs(GetWebUIWebContents(), content::JsReplace(R"(
          (() => {
            const app = document.querySelector('toolbar-app');
            const control = app?.shadowRoot?.querySelector($1);
            return !!control && control.shouldBeShown();
          })()
        )",
                                                                     selector))
        .ExtractBool();
  }

  // The toolbar actions pinned by PinToolbarActions().
  static constexpr auto kActionsToPin = std::to_array<actions::ActionId>({
      kActionShowDownloads,
      kActionSidePanelShowBookmarks,
      kActionSidePanelShowReadingList,
      kActionSidePanelShowHistoryCluster,
      kActionPrint,
      kActionCopyUrl,
      kActionQrCodeGenerator,
      kActionClearBrowsingData,
      kActionTaskManager,
      kActionDevTools,
  });

  // Pins all toolbar actions in `kActionsToPin`. Does not wait for them to be
  // added to the Javascript toolbar.
  void PinToolbarActions() {
    auto* model = PinnedToolbarActionsModel::Get(browser()->GetProfile());
    for (actions::ActionId action : kActionsToPin) {
      model->UpdatePinnedState(action, true);
    }
  }

  // Returns the number of non-divider pinned toolbar actions in the
  // #pinnedToolbarActions element that are visible (i.e., not hidden due to
  // overflow).
  int GetNumVisiblePinnedActionsInJs() {
    return content::EvalJs(GetWebUIWebContents(), R"(
          (() => {
            const app = document.querySelector('toolbar-app');
            const pinned =
                app?.shadowRoot?.querySelector('#pinnedToolbarActions');
            if (!pinned) {
              return 0;
            }
            return pinned.getActions()
                .filter(el => !el.isDivider && el.checkVisibility())
                .length;
          })()
        )")
        .ExtractInt();
  }

  // Returns the current width of the location bar in the Javascript toolbar,
  // rounded to the nearest integer. Returns -1 on failure.
  int GetJsLocationBarWidth() {
    content::EvalJsResult result = content::EvalJs(GetWebUIWebContents(), R"(
          (() => {
            const app = document.querySelector('toolbar-app');
            const locationBar = app?.shadowRoot?.querySelector('#location-bar');
            if (!locationBar) {
              return -1;
            }
            return Math.round(locationBar.getBoundingClientRect().width);
          })()
        )");
    if (!result.is_ok() || !result.is_int()) {
      ADD_FAILURE() << "Failed to get JS location bar width: " << result;
      return -1;
    }
    return result.ExtractInt();
  }

  // Pins a number of toolbar actions, an extension, the home button
  // and the split tabs button, all of which may be overflowed by the
  // Javascript layout code. Waits until the Javascript toolbar has been updated
  // to include all of them, and until the preferred width of the
  // WebUIToolbarWebView has grown to make room for the new buttons.
  //
  // Blocking must be allowed when this is called, and when
  // `extension_temp_dir` is destroyed.
  void PinOverflowableControls(base::ScopedTempDir& extension_temp_dir) {
    const int initial_preferred_width =
        GetWebUIToolbar()->GetPreferredSize().width();

    // Load and pin the extension. Not using LoadAndPinExtension(), since it
    // waits for the extension's button to be visible, which may not happen if
    // there's not enough room in the toolbar, due to overflow.
    ASSERT_TRUE(extension_temp_dir.CreateUniqueTempDir());
    scoped_refptr<const extensions::Extension> extension =
        LoadExtension(extension_temp_dir);
    ASSERT_TRUE(extension);
    ToolbarActionsModel* toolbar_actions_model =
        ToolbarActionsModel::Get(browser()->GetProfile());
    if (!toolbar_actions_model->IsActionPinned(extension->id())) {
      toolbar_actions_model->SetActionVisibility(extension->id(), true);
    }
    // Wait for the extensions menu button, which is never hidden due to
    // overflow, to be shown, and for the extension's button to either be
    // shown or be hidden due to overflow. Anchors are only registered once
    // buttons finish animating in, so this also waits for any animations that
    // would affect the toolbar's layout to complete.
    auto* extensions_container = static_cast<WebUIToolbarExtensionsContainer*>(
        ExtensionsContainer::From(*browser()));
    ASSERT_TRUE(base::test::RunUntil([&]() {
      if (!extensions_container->GetExtensionAnchor("")) {
        return false;
      }
      if (extensions_container->GetExtensionAnchor(extension->id())) {
        return true;
      }
      std::vector<std::string> actions =
          base::SplitString(GetExtensionsState(), ",", base::TRIM_WHITESPACE,
                            base::SPLIT_WANT_NONEMPTY);
      return std::ranges::contains(actions, "!" + extension->id());
    })) << "Extensions state: "
        << GetExtensionsState();

    browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kShowHomeButton,
                                                    true);
    browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kPinSplitTabButton,
                                                    true);

    PinToolbarActions();

    // Wait for the Javascript toolbar to have all the new controls. Some of
    // them may be overflowed, depending on window size, so don't wait for them
    // to be visible.
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return ShouldControlBeShown(kHomeSelector) &&
             ShouldControlBeShown(kSplitTabsSelector) &&
             // Use >=, since there may also be other pinned toolbar actions,
             // like popped out actions with open side pannels.
             GetNumPinnedActionsInJs() >=
                 static_cast<int>(kActionsToPin.size());
    }));

    // Wait for the C++ side to reflect the new controls. Each of the new
    // buttons (the pinned toolbar actions, the home button, the split tabs
    // button, and the extension) should increase the preferred width by at
    // least a button's width.
    const int min_expected_preferred_width_increase =
        static_cast<int>(kActionsToPin.size() + 3) *
        GetLayoutConstant(LayoutConstant::kToolbarButtonHeight);
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return GetWebUIToolbar()->GetPreferredSize().width() >=
             initial_preferred_width + min_expected_preferred_width_increase;
    })) << "Initial preferred width: "
        << initial_preferred_width << ", current preferred width: "
        << GetWebUIToolbar()->GetPreferredSize().width();
  }
};

// Checks that the minimum width of the WebUI toolbar is less than its preferred
// width, both in the default state, and when a large number of overflowable
// controls are pinned.
IN_PROC_BROWSER_TEST_F(WebUIToolbarMinimumSizeBrowserTest,
                       MinimumWidthLessThanPreferredWidth) {
  ASSERT_TRUE(WaitForToolbarInitialized());

  WebUIToolbarWebView* toolbar = GetWebUIToolbar();
  EXPECT_LT(toolbar->GetMinimumSize().width(),
            toolbar->GetPreferredSize().width());

  // Creating, writing to, and deleting the extensions' temp directories
  // requires blocking. Declared before the ScopedTempDirs so it outlives them.
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir extension_temp_dir;
  ASSERT_NO_FATAL_FAILURE(PinOverflowableControls(extension_temp_dir));
  EXPECT_LT(toolbar->GetMinimumSize().width(),
            toolbar->GetPreferredSize().width());
}

// Checks that the minimum width of the WebUI toolbar is less than the minimum
// width of the main browser contents, so the toolbar doesn't force the window
// to be wider than it otherwise would be. Checks both in the default state, and
// when a large number of overflowable controls are pinned.
IN_PROC_BROWSER_TEST_F(WebUIToolbarMinimumSizeBrowserTest,
                       MinimumWidthLessThanMainBrowserContentsMinimumWidth) {
  ASSERT_TRUE(WaitForToolbarInitialized());

  WebUIToolbarWebView* toolbar = GetWebUIToolbar();
  EXPECT_LT(toolbar->GetMinimumSize().width(),
            BrowserViewLayout::kMainBrowserContentsMinimumWidth);

  // Creating, writing to, and deleting the extensions' temp directories
  // requires blocking. Declared before the ScopedTempDirs so it outlives them.
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir extension_temp_dir;
  ASSERT_NO_FATAL_FAILURE(PinOverflowableControls(extension_temp_dir));
  EXPECT_LT(toolbar->GetMinimumSize().width(),
            BrowserViewLayout::kMainBrowserContentsMinimumWidth);
}

// Sets the browser window to the minimum width of the main browser contents,
// and then shows several controls that Javascript can't overflow, one at a
// time: a popped out pinned toolbar action (by opening a side panel), the
// extensions menu button (by installing an extension), and the avatar button
// (by opening the profile menu, which forces it to be visible). After each
// step, checks that all the controls shown so far are visible, and that the app
// menu button is still entirely inside the window.
IN_PROC_BROWSER_TEST_F(WebUIToolbarMinimumSizeBrowserTest,
                       NonOverflowableControlsFitInNarrowWindow) {
  ASSERT_TRUE(WaitForToolbarInitialized());
  InstallErrorListener();

  ASSERT_TRUE(
      SetWindowWidth(BrowserViewLayout::kMainBrowserContentsMinimumWidth));
  // SetWindowWidth() is best effort, so make sure the toolbar actually ended
  // up no wider than the requested width.
  ASSERT_LE(GetWebUIToolbar()->width(),
            BrowserViewLayout::kMainBrowserContentsMinimumWidth);

  constexpr toolbar_ui_api::mojom::PinnedToolbarAction kPoppedOutAction =
      toolbar_ui_api::mojom::PinnedToolbarAction::kSidePanelShowCustomizeChrome;

  // Returns true if the app menu button is visible and entirely inside the
  // window. Note that the WebUI toolbar allows the app menu to temporarily
  // be outside the window, e.g. during animations. Since it uses a
  // ResizeObserver in that case, which means it does layout only after things
  // have been moved (and also it doesn't use requestAnimationFrame(), so this
  // function may return information about a state that's never actually
  // rendered). To mitigate this, call this function inside RunUntil() loops
  // that wait for the expected state so these ephemeral intermediate cases are
  // ignored.
  auto is_app_menu_in_window = [&]() {
    return content::EvalJs(GetWebUIWebContents(),
                           content::JsReplace(R"(
          (() => {
            const app = document.querySelector('toolbar-app');
            const appMenu = app?.shadowRoot?.querySelector($1);
            if (!appMenu || !appMenu.checkVisibility()) {
              return false;
            }
            const rect = appMenu.getBoundingClientRect();
            return rect.width > 0 && rect.left >= 0 &&
                rect.right <= window.innerWidth;
          })()
        )",
                                              kAppMenuButtonSelector))
        .ExtractBool();
  };

  // Returns true if the extensions menu button (the puzzle piece) is visible.
  auto is_extensions_menu_button_visible = [&]() {
    return content::EvalJs(GetWebUIWebContents(), R"(
          (() => {
            const app = document.querySelector('toolbar-app');
            const extensions = app?.shadowRoot?.querySelector('#extensions');
            const menuButton = extensions?.getActions().find(
                el => !el.isDivider && el.getItemId() === '');
            return !!menuButton && menuButton.checkVisibility();
          })()
        )")
        .ExtractBool();
  };

  // Returns true if the avatar button is visible.
  auto is_avatar_button_visible = [&]() {
    return content::EvalJs(GetWebUIWebContents(),
                           content::JsReplace(R"(
          (() => {
            const app = document.querySelector('toolbar-app');
            const avatar = app?.shadowRoot?.querySelector($1);
            return !!avatar && avatar.checkVisibility();
          })()
        )",
                                              kAvatarSelector))
        .ExtractBool();
  };

  // Waits until the app menu button is inside the window, and all controls
  // that are expected to be visible are. Also checks that showing controls
  // hasn't widened the window.
  auto wait_for_expected_state = [&](bool popped_out_action_visible,
                                     bool extensions_menu_button_visible,
                                     bool avatar_button_visible) {
    const bool reached_expected_state = base::test::RunUntil([&]() {
      return is_app_menu_in_window() &&
             (!popped_out_action_visible ||
              IsPinnedActionVisible(kPoppedOutAction)) &&
             (!extensions_menu_button_visible ||
              is_extensions_menu_button_visible()) &&
             (!avatar_button_visible || is_avatar_button_visible());
    });
    EXPECT_LE(GetWebUIToolbar()->width(),
              BrowserViewLayout::kMainBrowserContentsMinimumWidth);
    return reached_expected_state;
  };

  EXPECT_TRUE(wait_for_expected_state(/*popped_out_action_visible=*/false,
                                      /*extensions_menu_button_visible=*/false,
                                      /*avatar_button_visible=*/false));

  // 1. Open a side panel, which pops out its pinned toolbar action.
  SidePanelUI::From(browser())->Show(SidePanelEntryId::kCustomizeChrome);
  EXPECT_TRUE(wait_for_expected_state(/*popped_out_action_visible=*/true,
                                      /*extensions_menu_button_visible=*/false,
                                      /*avatar_button_visible=*/false));

  // 2. Install an extension (and pin a number of other overflowable controls),
  // which shows the extensions menu button.
  //
  // Creating, writing to, and deleting the extensions' temp directories
  // requires blocking. Declared before the ScopedTempDirs so it outlives them.
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir extension_temp_dir;
  ASSERT_NO_FATAL_FAILURE(PinOverflowableControls(extension_temp_dir));
  EXPECT_TRUE(wait_for_expected_state(/*popped_out_action_visible=*/true,
                                      /*extensions_menu_button_visible=*/true,
                                      /*avatar_button_visible=*/false));

  // 3. Open the profile menu, which forces the avatar button to be visible. The
  // avatar button is not shown for regular ChromeOS profiles, so skip for them.
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  // The profile menu normally closes when it loses activation, which could
  // happen if another test running concurrently steals focus. Once the menu
  // closes, the avatar button would no longer be forced visible, so prevent
  // that. This must be set before the menu is created.
  base::AutoReset<bool> close_on_deactivate_reset(
      &ProfileMenuView::close_on_deactivate_for_testing_, false);
  chrome::ExecuteCommand(browser(), IDC_SHOW_AVATAR_MENU);
  ProfileMenuCoordinator* profile_menu_coordinator =
      ProfileMenuCoordinator::From(browser());
  ASSERT_TRUE(profile_menu_coordinator);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return profile_menu_coordinator->IsShowing(); }));
  EXPECT_TRUE(wait_for_expected_state(/*popped_out_action_visible=*/true,
                                      /*extensions_menu_button_visible=*/true,
                                      /*avatar_button_visible=*/true));
#endif

  AssertNoJsErrors();
}

// Checks that pinning a large number of controls that Javascript can overflow
// (pinned toolbar actions, an extension, the home button, and the split tabs
// button) doesn't increase the minimum width of the WebUI toolbar.
IN_PROC_BROWSER_TEST_F(WebUIToolbarMinimumSizeBrowserTest,
                       PinningOverflowableControlsDoesNotIncreaseMinimumWidth) {
  ASSERT_TRUE(WaitForToolbarInitialized());

  // Install an unpinned extension first. Installing any extension shows the
  // extensions menu button, which is never overflowed, so does increase the
  // minimum width. Pinning extensions, however, should not.
  // Creating, writing to, and deleting the extensions' temp directories
  // requires blocking. Declared before the ScopedTempDirs so it outlives them.
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir unpinned_extension_temp_dir;
  ASSERT_TRUE(unpinned_extension_temp_dir.CreateUniqueTempDir());
  scoped_refptr<const extensions::Extension> unpinned_extension =
      LoadExtension(unpinned_extension_temp_dir);
  ASSERT_TRUE(unpinned_extension);
  // The extension may be pinned by default, so explicitly unpin it.
  ToolbarActionsModel::Get(browser()->GetProfile())
      ->SetActionVisibility(unpinned_extension->id(), false);
  ASSERT_TRUE(WaitForExtensionsState("<menu>,<divider>"));

  WebUIToolbarWebView* toolbar = GetWebUIToolbar();
  const int initial_min_width = toolbar->GetMinimumSize().width();

  base::ScopedTempDir extension_temp_dir;
  ASSERT_NO_FATAL_FAILURE(PinOverflowableControls(extension_temp_dir));

  // When all pinned toolbar actions are overflowed, Javascript still displays
  // the zero-width pinned toolbar actions container, which results in an extra
  // gap between it and the previous control.
  //
  // TODO(crbug.com/538175276): Hide the pinned toolbar actions container in
  // Javascript when all of its actions are overflowed, and remove this.
  const int pinned_toolbar_actions_container_gap =
      GetLayoutConstant(LayoutConstant::kToolbarIconDefaultMargin);
  EXPECT_EQ(toolbar->GetMinimumSize().width(),
            initial_min_width + pinned_toolbar_actions_container_gap);
}

// Checks that the minimum width calculated by C++ is consistent with the
// minimum width the Javascript layout code can actually shrink the toolbar to.
// If the C++ minimum width is too small, the toolbar can be clipped when the
// window is at its minimum width. If it's too large, the window can't be made
// as narrow as it should be. Checks both in the default state, and when a large
// number of overflowable controls are pinned.
IN_PROC_BROWSER_TEST_F(WebUIToolbarMinimumSizeBrowserTest,
                       MinimumWidthMatchesJsMinimumWidth) {
  ASSERT_TRUE(WaitForToolbarInitialized());
  InstallErrorListener();

  // Allow for a small amount of rounding error between the C++ and Javascript
  // calculations.
  constexpr int kMinWidthTolerance = 2;

  WebUIToolbarWebView* toolbar = GetWebUIToolbar();

  // The C++ minimum width of the location bar (WebUILocationBar::MinimumSize())
  // is intentionally larger than the Javascript minimum width
  // (LocationBarElement.LOCATION_BAR_MIN_WIDTH, 120 pixels), so that controls
  // that can't be overflowed can still be shown when the window is at its
  // minimum width. The C++ minimum width of the toolbar is therefore expected
  // to be larger than the Javascript one by the difference, which varies by
  // platform, since the C++ value does.
#if BUILDFLAG(IS_WIN)
  constexpr int kLocationBarMinWidthDifference = 129 - 120;
#elif BUILDFLAG(IS_MAC)
  constexpr int kLocationBarMinWidthDifference = 146 - 120;
#elif BUILDFLAG(IS_LINUX)
  constexpr int kLocationBarMinWidthDifference = 179 - 120;
#elif BUILDFLAG(IS_CHROMEOS)
  constexpr int kLocationBarMinWidthDifference = 142 - 120;
#else
#error "Unsupported platform"
#endif

  int js_min_width = GetJsMinimumWidth();
  ASSERT_GT(js_min_width, 0);
  EXPECT_NEAR(toolbar->GetMinimumSize().width(),
              js_min_width + kLocationBarMinWidthDifference,
              kMinWidthTolerance);

  // Creating, writing to, and deleting the extensions' temp directories
  // requires blocking. Declared before the ScopedTempDirs so it outlives them.
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir extension_temp_dir;
  ASSERT_NO_FATAL_FAILURE(PinOverflowableControls(extension_temp_dir));

  js_min_width = GetJsMinimumWidth();
  ASSERT_GT(js_min_width, 0);
  EXPECT_NEAR(toolbar->GetMinimumSize().width(),
              js_min_width + kLocationBarMinWidthDifference,
              kMinWidthTolerance);

  AssertNoJsErrors();
}

// Checks that the preferred width calculated by C++ exactly matches the
// preferred width calculated by the Javascript layout code, both in the default
// state, and when a large number of overflowable controls are pinned.
IN_PROC_BROWSER_TEST_F(WebUIToolbarMinimumSizeBrowserTest,
                       PreferredWidthMatchesJsPreferredWidth) {
  ASSERT_TRUE(WaitForToolbarInitialized());
  InstallErrorListener();

  WebUIToolbarWebView* toolbar = GetWebUIToolbar();

  const int initial_js_preferred_width = GetJsPreferredWidth();
  ASSERT_GT(initial_js_preferred_width, 0);
  EXPECT_EQ(toolbar->GetPreferredSize().width(), initial_js_preferred_width);

  // Creating, writing to, and deleting the extensions' temp directories
  // requires blocking. Declared before the ScopedTempDirs so it outlives them.
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir extension_temp_dir;
  ASSERT_NO_FATAL_FAILURE(PinOverflowableControls(extension_temp_dir));

  // Pinning all those controls should increase the preferred width, and the
  // C++ and Javascript preferred widths should still match.
  const int js_preferred_width = GetJsPreferredWidth();
  ASSERT_GT(js_preferred_width, 0);
  EXPECT_GT(js_preferred_width, initial_js_preferred_width);
  EXPECT_EQ(toolbar->GetPreferredSize().width(), js_preferred_width);

  AssertNoJsErrors();
}

// Checks that the location bar "defends" its preferred width: When there's not
// enough room for all pinned toolbar actions, they're overflowed rather than
// the location bar shrinking below its preferred width. Sizes the toolbar so
// there's room for everything at its preferred width, plus room for a few more
// buttons, and then pins more toolbar actions than there's room for.
IN_PROC_BROWSER_TEST_F(WebUIToolbarMinimumSizeBrowserTest,
                       LocationBarDefendsPreferredWidth) {
  ASSERT_TRUE(WaitForToolbarInitialized());
  InstallErrorListener();

  // The number of extra buttons to make room for. Must be less than the number
  // of pinned toolbar actions, so they can't all fit.
  constexpr int kNumExtraButtons = 5;
  static_assert(kNumExtraButtons < kActionsToPin.size());

  WebUIToolbarWebView* toolbar = GetWebUIToolbar();
  const int button_width =
      GetLayoutConstant(LayoutConstant::kToolbarButtonHeight) +
      GetLayoutConstant(LayoutConstant::kToolbarIconDefaultMargin);
  const int target_toolbar_width =
      toolbar->GetPreferredSize().width() + kNumExtraButtons * button_width;

  // SetWindowWidth() sets the width of the window, which may be wider than the
  // toolbar, due to the window frame, so take that into account.
  const int window_frame_width =
      browser()->GetWindow()->GetBounds().width() - toolbar->width();
  ASSERT_TRUE(SetWindowWidth(target_toolbar_width + window_frame_width));
  ASSERT_EQ(toolbar->width(), target_toolbar_width);

  // The location bar should be at least its preferred width.
  const int location_bar_preferred_width =
      toolbar->GetLocationBar()->PreferredSize().width();
  EXPECT_GE(GetJsLocationBarWidth(), location_bar_preferred_width);

  // Pin the toolbar actions, and wait until they've all been added to the
  // Javascript toolbar, and some, but not all, of them are visible.
  PinToolbarActions();
  int num_visible_pinned_actions = 0;
  EXPECT_TRUE(base::test::RunUntil([&]() {
    num_visible_pinned_actions = GetNumVisiblePinnedActionsInJs();
    return GetNumPinnedActionsInJs() ==
               static_cast<int>(kActionsToPin.size()) &&
           num_visible_pinned_actions > 0 &&
           num_visible_pinned_actions < static_cast<int>(kActionsToPin.size());
  })) << "Visible pinned actions: "
      << num_visible_pinned_actions;

  // The location bar should still be at least its preferred width, and the
  // toolbar should not have been widened.
  EXPECT_GE(GetJsLocationBarWidth(), location_bar_preferred_width);
  EXPECT_EQ(toolbar->width(), target_toolbar_width);

  AssertNoJsErrors();
}
