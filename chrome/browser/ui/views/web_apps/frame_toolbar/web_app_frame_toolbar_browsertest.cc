// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/check.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/function_ref.h"
#include "base/i18n/rtl.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/icu_test_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/test/test_timeouts.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/devtools/devtools_contents_resizing_strategy.h"
#include "chrome/browser/download/bubble/download_bubble_ui_controller.h"
#include "chrome/browser/extensions/chrome_test_extension_loader.h"
#include "chrome/browser/extensions/scoped_test_mv2_enabler.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/themes/custom_theme_supplier.h"
#include "chrome/browser/themes/theme_properties.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/content_settings/content_setting_image_model.h"
#include "chrome/browser/ui/download/download_display.h"
#include "chrome/browser/ui/page_action/page_action_icon_type.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/view_ids.h"
#include "chrome/browser/ui/views/extensions/extensions_menu_view.h"
#include "chrome/browser/ui/views/extensions/extensions_toolbar_button.h"
#include "chrome/browser/ui/views/extensions/extensions_toolbar_desktop.h"
#include "chrome/browser/ui/views/frame/app_menu_button.h"
#include "chrome/browser/ui/views/frame/browser_frame_view.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/contents_container_view.h"
#include "chrome/browser/ui/views/frame/layout/browser_view_layout.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/frame/top_container_view.h"
#include "chrome/browser/ui/views/infobars/infobar_view.h"
#include "chrome/browser/ui/views/location_bar/content_setting_image_view.h"
#include "chrome/browser/ui/views/page_action/test_support/page_action_test_accessor.h"
#include "chrome/browser/ui/views/toolbar/pinned_action_test_accessor.h"
#include "chrome/browser/ui/views/toolbar/pinned_toolbar_actions_container.h"
#include "chrome/browser/ui/views/toolbar/toolbar_action_view.h"
#include "chrome/browser/ui/views/web_apps/frame_toolbar/web_app_content_settings_container.h"
#include "chrome/browser/ui/views/web_apps/frame_toolbar/web_app_frame_toolbar_test_helper.h"
#include "chrome/browser/ui/views/web_apps/frame_toolbar/web_app_frame_toolbar_view.h"
#include "chrome/browser/ui/views/web_apps/frame_toolbar/web_app_menu_button.h"
#include "chrome/browser/ui/views/web_apps/frame_toolbar/web_app_navigation_button_container.h"
#include "chrome/browser/ui/views/web_apps/frame_toolbar/web_app_origin_text.h"
#include "chrome/browser/ui/views/web_apps/frame_toolbar/web_app_toolbar_button_container.h"
#include "chrome/browser/ui/views/web_apps/frame_toolbar/window_controls_overlay_toggle_button.h"
#include "chrome/browser/ui/views/web_apps/web_app_integration_test_driver.h"
#include "chrome/browser/ui/web_applications/app_browser_controller.h"
#include "chrome/browser/ui/web_applications/test/isolated_web_app_test_utils.h"
#include "chrome/browser/ui/web_applications/test/web_app_browsertest_util.h"
#include "chrome/browser/ui/web_applications/web_app_browsertest_base.h"
#include "chrome/browser/ui/web_applications/web_app_menu_model.h"
#include "chrome/browser/ui/window_feature_controller/window_feature_controller.h"
#include "chrome/browser/web_applications/isolated_web_apps/isolated_web_app_url_info.h"
#include "chrome/browser/web_applications/isolated_web_apps/test/isolated_web_app_builder.h"
#include "chrome/browser/web_applications/model/display_override.h"
#include "chrome/browser/web_applications/mojom/user_display_mode.mojom.h"
#include "chrome/browser/web_applications/proto/web_app.pb.h"
#include "chrome/browser/web_applications/scope_extension_info.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/browser/web_applications/test/web_app_test_observers.h"
#include "chrome/browser/web_applications/web_app_command_manager.h"
#include "chrome/browser/web_applications/web_app_constants.h"
#include "chrome/browser/web_applications/web_app_filter.h"
#include "chrome/browser/web_applications/web_app_helpers.h"
#include "chrome/browser/web_applications/web_app_install_info.h"
#include "chrome/browser/web_applications/web_app_origin_association_manager.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/browser/web_applications/web_app_registrar.h"
#include "chrome/browser/web_applications/web_app_registry_update.h"
#include "chrome/browser/web_applications/web_app_sync_bridge.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/chrome_test_path_utils.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chromeos/constants/chromeos_features.h"
#include "chromeos/ui/base/chromeos_ui_constants.h"
#include "chromeos/ui/frame/caption_buttons/frame_caption_button_container_view.h"
#include "components/blocked_content/popup_blocker_tab_helper.h"
#include "components/content_settings/browser/page_specific_content_settings.h"
#include "components/infobars/content/content_infobar_manager.h"
#include "components/infobars/core/infobar_delegate.h"
#include "components/input/native_web_keyboard_event.h"
#include "components/permissions/permission_request_manager.h"
#include "components/webapps/browser/installable/installable_metrics.h"
#include "components/webapps/common/web_app_id.h"
#include "components/webapps/services/web_app_origin_association/test/test_web_app_origin_association_fetcher.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_view_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "content/public/common/page_zoom.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/theme_change_waiter.h"
#include "extensions/common/extension.h"
#include "extensions/test/test_extension_dir.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/common/input/web_keyboard_event.h"
#include "third_party/blink/public/common/widget/constants.h"
#include "third_party/blink/public/mojom/manifest/display_mode.mojom.h"
#include "third_party/blink/public/mojom/page/draggable_region.mojom.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkRegion.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/actions/action_id.h"
#include "ui/base/hit_test.h"
#include "ui/base/models/menu_model.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/ozone_buildflags.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/events/test/event_generator.h"
#include "ui/events/types/event_type.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/animation/ink_drop.h"
#include "ui/views/controls/label.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/layout/animating_layout_manager.h"
#include "ui/views/layout/animating_layout_manager_test_util.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/dialog_test.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/test/widget_activation_waiter.h"
#include "ui/views/view.h"
#include "ui/views/view_observer.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/any_widget_observer.h"
#include "ui/views/widget/unique_widget_ptr.h"
#include "ui/views/window/frame_view.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(IS_OZONE)
#include "ui/ozone/public/ozone_platform.h"
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/wm/window_pin_util.h"
#include "chrome/browser/platform_util.h"
#include "chrome/browser/ui/browser_web_contents_delegate/browser_web_contents_delegate.h"
#include "chrome/browser/ui/fullscreen/browser_window_fullscreen_controller.h"
#include "chrome/browser/ui/views/frame/browser_frame_view_chromeos.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_LINUX)
#include "chrome/browser/ui/views/frame/opaque_browser_frame_view_layout.h"
#include "ui/aura/window_tree_host.h"
#include "ui/platform_window/platform_window_delegate.h"
#include "ui/views/widget/desktop_aura/desktop_window_tree_host_platform.h"
#endif

#if BUILDFLAG(IS_MAC)
#include "chrome/browser/apps/app_shim/app_shim_host_mac.h"
#include "chrome/browser/apps/app_shim/app_shim_manager_mac.h"
#include "chrome/services/mac_notifications/public/mojom/mac_notifications.mojom.h"
#include "ui/base/test/scoped_fake_nswindow_fullscreen.h"
#endif

#if defined(USE_AURA)
#include "ui/aura/client/aura_constants.h"
#include "ui/aura/window.h"
#endif

namespace {

gfx::NativeWindow GetWindowForEventGenerator(BrowserWindowInterface* browser) {
#if defined(USE_AURA)
  return browser->GetWindow()->GetNativeWindow()->GetRootWindow();
#else
  return browser->GetWindow()->GetNativeWindow();
#endif
}

extensions::ExtensionId LoadTestPopUpExtension(Profile* profile) {
  extensions::TestExtensionDir test_extension_dir;
  test_extension_dir.WriteManifest(
      R"({
          "name": "Pop up extension",
          "version": "1.0",
          "manifest_version": 2,
          "browser_action": {
            "default_popup": "popup.html"
          }
         })");
  test_extension_dir.WriteFile(FILE_PATH_LITERAL("popup.html"), "");
  scoped_refptr<const extensions::Extension> extension =
      extensions::ChromeTestExtensionLoader(profile).LoadExtension(
          test_extension_dir.UnpackedPath());
  return extension ? extension->id() : extensions::ExtensionId();
}

SkColor GetFrameColor(BrowserWindowInterface* browser) {
  CustomThemeSupplier* theme =
      web_app::AppBrowserController::From(browser)->GetThemeSupplier();
  SkColor result;
  EXPECT_TRUE(theme->GetColor(ThemeProperties::COLOR_FRAME_ACTIVE, &result));
  return result;
}

content::EvalJsResult EvalDisplayStateChange(
    const content::ToRenderFrameHost& execution_target,
    std::string window_method,
    std::string expected_state,
    int execute_script_options = content::EXECUTE_SCRIPT_DEFAULT_OPTIONS) {
  static constexpr char script[] =
      R"(new Promise((resolve, reject) => {
        window.$1().then(() => {
          if (window.matchMedia('(display-state: $2)').matches) {
            resolve('window.$1() succeeded.');
          } else {
            reject('window.$1() resolved, but ' +
            '`display-state: $2` not matched.');
          }
        }).catch((e) => reject('window.$1() rejected: ' + e.message));
      });)";
  return content::EvalJs(
      execution_target,
      base::ReplaceStringPlaceholders(
          script, {std::move(window_method), std::move(expected_state)},
          nullptr),
      execute_script_options);
}

content::EvalJsResult EvalSetResizable(
    const content::ToRenderFrameHost& execution_target,
    bool resizable_passed,
    bool resizable_expected) {
  static constexpr char script[] =
      R"(new Promise((resolve, reject) => {
        window.setResizable($1).then(() => {
          if (window.matchMedia('(resizable: $2)').matches) {
            resolve('window.setResizable($1) succeeded.');
          } else {
            reject('window.setResizable($1) resolved, but ' +
            '`resizable: $2` not matched.');
          }
        }).catch(() => reject('window.setResizable($1) rejected.'));
      });)";
  return content::EvalJs(
      execution_target,
      content::JsReplace(script, resizable_passed, resizable_expected));
}

content::EvalJsResult EvalFullscreenRequest(
    const content::ToRenderFrameHost& execution_target) {
  static constexpr char script[] = R"(
    new Promise((resolve, reject) => {
      window.matchMedia('(display-state: fullscreen)').addEventListener(
        'change', e => {
          if (e.matches) {
            resolve('document.documentElement.requestFullscreen() succeeded.');
          }
        }, { once: true });
      document.documentElement.requestFullscreen();
    });)";
  return content::EvalJs(execution_target, script);
}

}  // namespace

class WebAppFrameToolbarBrowserTest : public web_app::WebAppBrowserTestBase {
 public:
  WebAppFrameToolbarTestHelper* helper() {
    return &web_app_frame_toolbar_helper_;
  }

  bool IsMenuCommandEnabled(int command_id) {
    auto app_menu_model = std::make_unique<WebAppMenuModel>(
        /*provider=*/nullptr, helper()->app_browser());
    app_menu_model->Init();
    ui::MenuModel* model = app_menu_model.get();
    size_t index = 0;
    return app_menu_model->GetModelAndIndexForCommandId(command_id, &model,
                                                        &index) &&
           model->IsEnabledAt(index);
  }


 private:
  WebAppFrameToolbarTestHelper web_app_frame_toolbar_helper_;

  // TODO(https://crbug.com/40804030): Remove this when updated to use MV3.
  extensions::ScopedTestMV2Enabler mv2_enabler_;
};

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest,
                       BlockedPopupIconVisibleInPwaTitlebar) {
  WebAppToolbarButtonContainer::DisableAnimationForTesting(true);
  const GURL app_url("https://test.org");
  helper()->InstallAndLaunchWebApp(browser(), app_url);

  content::WebContents* web_contents =
      helper()->GetBrowserView()->GetActiveWebContents();

  // Execute ungestured window.open call to trigger popup blocker.
  EXPECT_TRUE(content::ExecJs(web_contents, "window.open('about:blank');",
                              content::EXECUTE_SCRIPT_NO_USER_GESTURE));

  auto* popup_blocker =
      blocked_content::PopupBlockerTabHelper::FromWebContents(web_contents);
  ASSERT_TRUE(popup_blocker);
  EXPECT_EQ(1u, popup_blocker->GetBlockedPopupsCount());

  WebAppToolbarButtonContainer* toolbar_right_container =
      helper()->GetWebAppFrameToolbar()->get_right_container_for_testing();
  WebAppContentSettingsContainer* content_settings =
      toolbar_right_container->content_settings_container();
  ASSERT_TRUE(content_settings);
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return content_settings->GetVisible(); }));
  EXPECT_GT(content_settings->width(), 0);

  // The content setting icons should match the height of the other titlebar
  // buttons rather than filling the full titlebar height.
  views::test::RunScheduledLayout(helper()->GetBrowserView());
  const int button_height =
      helper()->GetWebAppFrameToolbar()->GetToolbarButtonSize().height();
  EXPECT_LT(button_height, toolbar_right_container->height());
  EXPECT_EQ(content_settings->height(), button_height);
  for (ContentSettingImageView* view :
       content_settings->get_content_setting_views()) {
    if (view->GetVisible()) {
      EXPECT_EQ(view->height(), button_height);
    }
  }

  const auto& views = content_settings->get_content_setting_views();
  auto it =
      std::ranges::find(views, ContentSettingImageModel::ImageType::kPopups,
                        &ContentSettingImageView::GetType);
  ASSERT_NE(it, views.end());
  EXPECT_TRUE((*it)->GetVisible());
  // Non-notification content setting icons have animation disabled in the PWA
  // titlebar, so the explanatory label should not be shown.
  EXPECT_FALSE((*it)->ShouldShowLabel());
}

#if BUILDFLAG(IS_MAC)
IN_PROC_BROWSER_TEST_F(
    WebAppFrameToolbarBrowserTest,
    NotificationIconLabelAnimationAndAutoOpenBubbleInPwaTitlebar) {
  gfx::ScopedAnimationDurationScaleMode normal_duration_mode(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
  WebAppToolbarButtonContainer::DisableAnimationForTesting(false);

  ASSERT_TRUE(embedded_https_test_server().Started());
  const GURL app_url =
      embedded_https_test_server().GetURL("/web_apps/basic.html");
  const webapps::AppId app_id =
      helper()->InstallAndLaunchWebApp(browser(), app_url);

  content::WebContents* web_contents =
      helper()->GetBrowserView()->GetActiveWebContents();

  WebAppToolbarButtonContainer* toolbar_right_container =
      helper()->GetWebAppFrameToolbar()->get_right_container_for_testing();
  WebAppContentSettingsContainer* content_settings =
      toolbar_right_container->content_settings_container();
  ASSERT_TRUE(content_settings);

  const auto& views = content_settings->get_content_setting_views();
  auto it = std::ranges::find(
      views, ContentSettingImageModel::ImageType::kNotifications,
      &ContentSettingImageView::GetType);
  ASSERT_NE(it, views.end());
  ContentSettingImageView* notification_view = *it;
  EXPECT_FALSE(notification_view->GetVisible());

  // Simulate system-level notification permission being denied and the web app
  // requesting notification permission.
  AppShimHost* app_shim_host =
      apps::AppShimManager::Get()->FindHost(browser()->GetProfile(), app_id);
  ASSERT_TRUE(app_shim_host);
  app_shim_host->SetNotificationPermissionStatusForTesting(
      mac_notifications::mojom::PermissionStatus::kDenied);
  HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
      ->SetContentSettingDefaultScope(app_url, app_url,
                                      ContentSettingsType::NOTIFICATIONS,
                                      CONTENT_SETTING_ALLOW);
  content_settings::PageSpecificContentSettings::GetForFrame(
      web_contents->GetPrimaryMainFrame())
      ->SetNotificationsWasDeniedBecauseOfSystemPermission();
  views::test::RunScheduledLayout(helper()->GetBrowserView());

  // Even during the initial titlebar fade-in delay, showing the notification
  // label and auto-opened bubble ensures the container is immediately visible.
  EXPECT_TRUE(content_settings->GetVisible());
  EXPECT_TRUE(notification_view->GetVisible());
  EXPECT_TRUE(notification_view->ShouldShowLabel());
  EXPECT_NE(notification_view->GetBubbleViewForTesting(), nullptr);
  EXPECT_TRUE(notification_view->is_label_kept_expanded_for_testing());

  // Once the label has finished animating in, it stays expanded while the
  // bubble is open.
  gfx::AnimationTestApi label_animation(
      &notification_view->slide_animation_for_testing());
  base::TimeTicks start_time = base::TimeTicks::Now();
  label_animation.SetStartTime(start_time);
  label_animation.Step(start_time + base::Seconds(5));
  EXPECT_FALSE(notification_view->is_animating_label());
  views::test::RunScheduledLayout(helper()->GetBrowserView());
  EXPECT_TRUE(notification_view->ShouldShowLabel());
  EXPECT_GT(notification_view->width(),
            notification_view->GetMinimumSize().width());
  const int expanded_width = notification_view->width();

  // Close the auto-opened bubble.
  views::Widget* bubble_widget = notification_view->GetBubbleWidget();
  ASSERT_NE(bubble_widget, nullptr);
  bubble_widget->CloseNow();
  EXPECT_EQ(notification_view->GetBubbleViewForTesting(), nullptr);
  EXPECT_FALSE(notification_view->is_label_kept_expanded_for_testing());

  // Closing the bubble animates the label out.
  EXPECT_TRUE(notification_view->is_animating_label());
  start_time = base::TimeTicks::Now();
  label_animation.SetStartTime(start_time);
  label_animation.Step(start_time + base::Seconds(5));
  EXPECT_FALSE(notification_view->is_animating_label());
  views::test::RunScheduledLayout(helper()->GetBrowserView());
  EXPECT_TRUE(notification_view->GetVisible());
  EXPECT_FALSE(notification_view->ShouldShowLabel());
  EXPECT_LT(notification_view->width(), expanded_width);

  // Granting system notification permission hides the icon and resets the
  // label animation.
  app_shim_host->SetNotificationPermissionStatusForTesting(
      mac_notifications::mojom::PermissionStatus::kGranted);
  views::test::RunScheduledLayout(helper()->GetBrowserView());
  EXPECT_FALSE(notification_view->GetVisible());
  EXPECT_FALSE(notification_view->ShouldShowLabel());

  // When notifications are used without requesting permission (e.g. when
  // Chrome-level permission was already granted), implicitly denying system
  // notification permission again re-shows the icon and re-runs the label
  // animation, this time without auto-opening the bubble. Recreate
  // `PageSpecificContentSettings` since it has no method to clear
  // `SetNotificationsWasDeniedBecauseOfSystemPermission()` without navigating.
  content_settings::PageSpecificContentSettings::DeleteForPage(
      web_contents->GetPrimaryPage());
  content_settings::PageSpecificContentSettings::CreateForPage(
      web_contents->GetPrimaryPage(),
      content_settings::PageSpecificContentSettings::GetDelegateForWebContents(
          web_contents));
  content_settings::PageSpecificContentSettings::GetForFrame(
      web_contents->GetPrimaryMainFrame())
      ->OnContentAllowed(ContentSettingsType::NOTIFICATIONS);
  app_shim_host->SetNotificationPermissionStatusForTesting(
      mac_notifications::mojom::PermissionStatus::kNotDetermined);
  app_shim_host->SetNotificationPermissionStatusForTesting(
      mac_notifications::mojom::PermissionStatus::kDenied);
  views::test::RunScheduledLayout(helper()->GetBrowserView());
  EXPECT_TRUE(notification_view->GetVisible());
  EXPECT_TRUE(notification_view->ShouldShowLabel());
  EXPECT_EQ(notification_view->GetBubbleViewForTesting(), nullptr);
  EXPECT_TRUE(notification_view->is_label_kept_expanded_for_testing());

  // The label stays expanded after animating in, even without a bubble.
  start_time = base::TimeTicks::Now();
  label_animation.SetStartTime(start_time);
  label_animation.Step(start_time + base::Seconds(5));
  EXPECT_FALSE(notification_view->is_animating_label());
  EXPECT_TRUE(notification_view->ShouldShowLabel());

  // Opening and closing the bubble collapses the label.
  EXPECT_TRUE(notification_view->ShowBubbleImpl());
  EXPECT_TRUE(notification_view->ShouldShowLabel());
  bubble_widget = notification_view->GetBubbleWidget();
  ASSERT_NE(bubble_widget, nullptr);
  bubble_widget->CloseNow();
  EXPECT_FALSE(notification_view->is_label_kept_expanded_for_testing());
  start_time = base::TimeTicks::Now();
  label_animation.SetStartTime(start_time);
  label_animation.Step(start_time + base::Seconds(5));
  EXPECT_FALSE(notification_view->is_animating_label());
  EXPECT_FALSE(notification_view->ShouldShowLabel());
}
#endif  // BUILDFLAG(IS_MAC)

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest, SpaceConstrained) {
  const GURL app_url("https://test.org");
  helper()->InstallAndLaunchWebApp(browser(), app_url);

  WebAppNavigationButtonContainer* const toolbar_left_container =
      helper()->GetWebAppFrameToolbar()->get_left_container_for_testing();
  EXPECT_EQ(toolbar_left_container->parent(),
            helper()->GetWebAppFrameToolbar());

  views::View* const window_title =
      helper()->GetFrameView()->GetViewByID(VIEW_ID_WINDOW_TITLE);
  EXPECT_TRUE(window_title);
  EXPECT_EQ(window_title->parent(), helper()->GetBrowserView());

  WebAppToolbarButtonContainer* const toolbar_right_container =
      helper()->GetWebAppFrameToolbar()->get_right_container_for_testing();
  EXPECT_EQ(toolbar_right_container->parent(),
            helper()->GetWebAppFrameToolbar());

  std::vector<page_actions::PageActionTestAccessor> page_actions;
  for (actions::ActionId action_id :
       web_app::AppBrowserController::From(helper()->app_browser())
           ->GetTitleBarPageActions()) {
    page_actions.emplace_back(helper()->app_browser(), action_id);
  }
  auto has_visible_page_action = [&page_actions]() {
    return std::ranges::any_of(
        page_actions, &page_actions::PageActionTestAccessor::GetVisible);
  };

  views::View* const menu_button =
      views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
          kToolbarAppMenuButtonElementId,
          views::ElementTrackerViews::GetContextForView(
              helper()->GetBrowserView()));
  EXPECT_EQ(menu_button->parent(), toolbar_right_container);

  // Ensure we initially have abundant space. Set the size from the root view
  // which will get propagated to the frame view.
  helper()->GetRootView()->SetSize(gfx::Size(1000, 1000));

  EXPECT_TRUE(toolbar_left_container->GetVisible());
  const int original_left_container_width = toolbar_left_container->width();
  EXPECT_GT(original_left_container_width, 0);

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX)
  const int original_window_title_width = window_title->width();
  EXPECT_GT(original_window_title_width, 0);
#endif

  // Initially the page action icons are not visible.
  EXPECT_FALSE(has_visible_page_action());
  const int original_menu_button_width = menu_button->width();
  EXPECT_GT(original_menu_button_width, 0);

  // Cause the zoom page action icon to be visible.
  chrome::Zoom(helper()->app_browser(), content::PAGE_ZOOM_IN);

  // The layout should be invalidated, but since we don't have the benefit of
  // the compositor to immediately kick a layout off, we have to do it manually.
  RunScheduledLayouts();

  // The page action icons should now take up width, leaving less space on
  // Windows and Linux for the window title. (On Mac, the window title remains
  // centered - not tested here.)

  EXPECT_TRUE(toolbar_left_container->GetVisible());
  EXPECT_EQ(toolbar_left_container->width(), original_left_container_width);

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX)
  EXPECT_GT(window_title->width(), 0);
  EXPECT_LT(window_title->width(), original_window_title_width);
#endif

  EXPECT_TRUE(has_visible_page_action());
  EXPECT_EQ(menu_button->width(), original_menu_button_width);

  // Resize the WebAppFrameToolbarView just enough to clip out the page action
  // icons (and toolbar contents left of them).
  const int original_toolbar_width = helper()->GetWebAppFrameToolbar()->width();
  const int new_toolbar_width =
      toolbar_right_container->width() -
      toolbar_right_container->page_action_container()->bounds().right();
  const int new_frame_width = helper()->GetFrameView()->width() -
                              original_toolbar_width + new_toolbar_width;

  helper()->GetWebAppFrameToolbar()->SetSize(
      {new_toolbar_width, helper()->GetWebAppFrameToolbar()->height()});
  // Set the size of the desired frame width from the root view.
  helper()->GetRootView()->SetSize(
      {new_frame_width, helper()->GetRootView()->height()});

  // The left container (containing Back and Reload) should be hidden.
  EXPECT_FALSE(toolbar_left_container->GetVisible());

  // The window title should be clipped to 0 width.
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX)
  EXPECT_EQ(window_title->width(), 0);
#endif

  // The page action icons should be hidden while the app menu button retains
  // its full width.
  EXPECT_FALSE(has_visible_page_action());
  EXPECT_EQ(menu_button->width(), original_menu_button_width);
}

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest, ThemeChange) {
  ASSERT_TRUE(embedded_https_test_server().Started());
  const GURL app_url =
      embedded_https_test_server().GetURL("/banners/theme-color.html");
  helper()->InstallAndLaunchWebApp(browser(), app_url);

  content::WebContents* web_contents =
      helper()->app_browser()->GetTabStripModel()->GetActiveWebContents();
  content::AwaitDocumentOnLoadCompleted(web_contents);

#if !BUILDFLAG(IS_LINUX)
  // Avoid dependence on Linux GTK+ Themes appearance setting.

  AppMenuButton* const app_menu_button = views::AsViewClass<AppMenuButton>(
      views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
          kToolbarAppMenuButtonElementId,
          views::ElementTrackerViews::GetContextForView(
              helper()->GetBrowserView())));

  auto get_ink_drop_color = [app_menu_button]() -> SkColor {
    return SkColorSetA(views::InkDrop::Get(app_menu_button)->GetBaseColor(),
                       SK_AlphaOPAQUE);
  };

  const SkColor original_ink_drop_color = get_ink_drop_color();

  // Change the theme-color.
  {
    content::ThemeChangeWaiter theme_change_waiter(web_contents);
    EXPECT_TRUE(content::ExecJs(web_contents,
                                "document.getElementById('theme-color')."
                                "setAttribute('content', '#246')"));
    theme_change_waiter.Wait();

    EXPECT_NE(get_ink_drop_color(), original_ink_drop_color);
  }

  // Change the theme-color back to its original one.
  {
    content::ThemeChangeWaiter theme_change_waiter(web_contents);
    EXPECT_TRUE(content::ExecJs(web_contents,
                                "document.getElementById('theme-color')."
                                "setAttribute('content', '#ace')"));
    theme_change_waiter.Wait();

    EXPECT_EQ(get_ink_drop_color(), original_ink_drop_color);
  }
#endif
}

// Test that there are no buttons in the PinnedToolbarActionsContainer by
// default.
IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest,
                       NoPinnedActionsByDefault) {
  const GURL app_url("https://test.org");
  helper()->InstallAndLaunchWebApp(browser(), app_url);

  int button_count = 0;
  for (views::View* child :
       static_cast<PinnedToolbarActionsContainer*>(
           helper()->GetWebAppFrameToolbar()->GetPinnedToolbarActions())
           ->children()) {
    if (views::Button::AsButton(child)) {
      button_count++;
    }
  }
  EXPECT_EQ(button_count, 0);
}

// Test that a tooltip is shown when hovering over a truncated title.
IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest, TitleHover) {
  const GURL app_url("https://test.org");
  helper()->InstallAndLaunchWebApp(browser(), app_url);

  auto* const window_title = static_cast<views::Label*>(
      helper()->GetFrameView()->GetViewByID(VIEW_ID_WINDOW_TITLE));

  EXPECT_EQ(window_title->parent(), helper()->GetBrowserView());
  window_title->SetText(std::u16string(30, 't'));

  // Ensure we initially have abundant space. Set the size from the root view
  // which will get propagated to the frame view.
  helper()->GetRootView()->SetSize(gfx::Size(1000, 1000));
  EXPECT_GT(window_title->width(), 0);

  // Get the current amount of space available for laying out the title.
  const int original_title_area_width =
      helper()
          ->GetWebAppFrameToolbar()
          ->GetCenterContainerForSize(helper()->GetWebAppFrameToolbar()->size())
          .width();

  // With a narrow window, we have insufficient space for the full title.
  const int narrow_title_width =
      window_title
          ->GetPreferredSize(views::SizeBounds(window_title->width(), {}))
          .width() *
      3 / 4;
  int narrow_width = helper()->GetFrameView()->width() -
                     original_title_area_width + narrow_title_width;
  helper()->GetRootView()->SetSize(gfx::Size(narrow_width, 1000));

  EXPECT_GT(window_title->width(), 0);
  EXPECT_EQ(window_title->GetTooltipHandlerForPoint(gfx::Point(0, 0)),
            window_title);

  gfx::Point origin_in_frame_view = views::View::ConvertPointToTarget(
      window_title->parent(), helper()->GetFrameView(), window_title->origin());
  EXPECT_EQ(
      helper()->GetFrameView()->GetTooltipHandlerForPoint(origin_in_frame_view),
      window_title);
}

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest,
                       MenuButtonAccessibleName) {
  const GURL app_url("https://test.org");
  helper()->InstallAndLaunchWebApp(browser(), app_url);

  views::View* const menu_button =
      views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
          kToolbarAppMenuButtonElementId,
          views::ElementTrackerViews::GetContextForView(
              helper()->GetBrowserView()));

  EXPECT_EQ(menu_button->GetViewAccessibility().GetCachedName(),
            u"Customize and control A minimal-ui app");
  EXPECT_EQ(menu_button->GetRenderedTooltipText(gfx::Point()),
            u"Customize and control A minimal-ui app");
}

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest,
                       MenuButtonIgnoresShowMenuWhenAlreadyShowing) {
  const GURL app_url("https://test.org");
  helper()->InstallAndLaunchWebApp(browser(), app_url);

  WebAppMenuButton* const menu_button = views::AsViewClass<WebAppMenuButton>(
      views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
          kToolbarAppMenuButtonElementId,
          views::ElementTrackerViews::GetContextForView(
              helper()->GetBrowserView())));
  ASSERT_TRUE(menu_button);
  EXPECT_FALSE(menu_button->IsMenuShowing());

  menu_button->ShowMenuWithFlags(views::MenuRunner::NO_FLAGS);
  EXPECT_TRUE(menu_button->IsMenuShowing());
  views::MenuItemView* const initial_root_item =
      menu_button->GetRootMenuItemViewForTesting();
  EXPECT_NE(initial_root_item, nullptr);

  // Calling ShowMenuWithFlags while the menu is already showing must be a no-op
  // and must not recreate the running menu.
  menu_button->ShowMenuWithFlags(views::MenuRunner::NO_FLAGS);
  EXPECT_TRUE(menu_button->IsMenuShowing());
  EXPECT_EQ(menu_button->GetRootMenuItemViewForTesting(), initial_root_item);

  menu_button->CloseMenu();
  EXPECT_FALSE(menu_button->IsMenuShowing());
}

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest, MenuButtonUpdatePending) {
  const GURL app_url("https://test.org");
  webapps::AppId app_id = helper()->InstallAndLaunchWebApp(browser(), app_url);
  WebAppMenuButton* const menu_button = views::AsViewClass<WebAppMenuButton>(
      views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
          kToolbarAppMenuButtonElementId,
          views::ElementTrackerViews::GetContextForView(
              helper()->GetBrowserView())));
  EXPECT_FALSE(menu_button->IsLabelPresentAndVisible());

  // Set that the `update_info` was not ignored by the user.
  {
    web_app::ScopedRegistryUpdate update =
        provider().sync_bridge_unsafe().BeginUpdate();
    web_app::proto::PendingUpdateInfo update_info;
    update_info.set_name("Updated app name");
    update_info.set_was_ignored(false);
    update->UpdateApp(app_id)->SetPendingUpdateInfo(std::move(update_info));
  }

  menu_button->UpdateStateForTesting();
  EXPECT_TRUE(menu_button->IsLabelPresentAndVisible());
  EXPECT_EQ(menu_button->GetViewAccessibility().GetCachedName(),
            u"Customize and control A minimal-ui app. Update is available.");
  EXPECT_EQ(menu_button->GetRenderedTooltipText(gfx::Point()),
            u"Customize and control A minimal-ui app. Update is available.");

  {
    web_app::ScopedRegistryUpdate update =
        provider().sync_bridge_unsafe().BeginUpdate();
    update->UpdateApp(app_id)->SetPendingUpdateInfo(std::nullopt);
  }

  menu_button->UpdateStateForTesting();
  EXPECT_FALSE(menu_button->IsLabelPresentAndVisible());
  EXPECT_EQ(menu_button->GetViewAccessibility().GetCachedName(),
            u"Customize and control A minimal-ui app");
  EXPECT_EQ(menu_button->GetRenderedTooltipText(gfx::Point()),
            u"Customize and control A minimal-ui app");

  // Setting a pending update info with available information but ignored by the
  // user doesn't update the menu button.
  {
    web_app::ScopedRegistryUpdate update =
        provider().sync_bridge_unsafe().BeginUpdate();
    web_app::proto::PendingUpdateInfo update_info;
    update_info.set_name("Updated app name");
    update_info.set_was_ignored(true);
    update->UpdateApp(app_id)->SetPendingUpdateInfo(std::move(update_info));
  }
  menu_button->UpdateStateForTesting();
  EXPECT_FALSE(menu_button->IsLabelPresentAndVisible());
  EXPECT_EQ(menu_button->GetViewAccessibility().GetCachedName(),
            u"Customize and control A minimal-ui app");
  EXPECT_EQ(menu_button->GetRenderedTooltipText(gfx::Point()),
            u"Customize and control A minimal-ui app");
}

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest,
                       MenuButtonMigrationPending) {
  ASSERT_TRUE(embedded_https_test_server().Started());
  const GURL app_url = embedded_https_test_server().GetURL(
      "/web_apps/migration/migrate_from/no_migration_info.html");
  webapps::AppId app_id = web_app::InstallWebAppFromPage(browser(), app_url);
  helper()->LaunchWebAppBrowserAndWait(browser()->GetProfile(), app_id);
  WebAppMenuButton* const menu_button = views::AsViewClass<WebAppMenuButton>(
      views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
          kToolbarAppMenuButtonElementId,
          views::ElementTrackerViews::GetContextForView(
              helper()->GetBrowserView())));
  EXPECT_FALSE(menu_button->IsLabelPresentAndVisible());

  // Set pending migration info by visiting a site with migration info pointing
  // to the installed app.
  EXPECT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_https_test_server().GetURL(
                     "/web_apps/migration/migrate_to/suggest.html")));
  web_app::test::WaitForLoadCompleteAndMaybeManifestSeen(
      *browser()->GetTabStripModel()->GetActiveWebContents());
  provider().command_manager().AwaitAllCommandsCompleteForTesting();

  menu_button->UpdateStateForTesting();
  EXPECT_TRUE(menu_button->IsLabelPresentAndVisible());

  {
    web_app::ScopedRegistryUpdate update =
        provider().sync_bridge_unsafe().BeginUpdate();
    update->UpdateApp(app_id)->SetPendingMigrationInfo(std::nullopt);
  }

  menu_button->UpdateStateForTesting();
  EXPECT_FALSE(menu_button->IsLabelPresentAndVisible());
}

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest,
                       MenuButtonMigrationPending_PolicyApp) {
  ASSERT_TRUE(embedded_https_test_server().Started());
  const GURL app_url = embedded_https_test_server().GetURL(
      "/web_apps/migration/migrate_from/suggest.html");
  webapps::AppId app_id =
      web_app::ForceInstallWebApp(browser()->GetProfile(), app_url).value();
  helper()->LaunchWebAppBrowserAndWait(browser()->GetProfile(), app_id);
  provider().command_manager().AwaitAllCommandsCompleteForTesting();
  WebAppMenuButton* const menu_button = views::AsViewClass<WebAppMenuButton>(
      views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
          kToolbarAppMenuButtonElementId,
          views::ElementTrackerViews::GetContextForView(
              helper()->GetBrowserView())));
  EXPECT_FALSE(menu_button->IsLabelPresentAndVisible());
}

class WebAppFrameToolbarBrowserTest_ElidedExtensionsMenu
    : public WebAppFrameToolbarBrowserTest {
 public:
  WebAppFrameToolbarBrowserTest_ElidedExtensionsMenu() {
    scoped_feature_list_.InitAndEnableFeature(
        features::kDesktopPWAsElidedExtensionsMenu);
  }
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_ElidedExtensionsMenu,
                       Test) {
  helper()->InstallAndLaunchWebApp(browser(), GURL("https://test.org"));

  // There should be no menu entry for opening the Extensions menu prior to
  // installing Extensions.
  EXPECT_FALSE(IsMenuCommandEnabled(WebAppMenuModel::kExtensionsMenuCommandId));

  // Install test Extension.
  LoadTestPopUpExtension(browser()->GetProfile());

  // There should be no visible Extensions icon.
  WebAppToolbarButtonContainer* toolbar_button_container =
      helper()->GetWebAppFrameToolbar()->get_right_container_for_testing();
  EXPECT_FALSE(toolbar_button_container->extensions_container()->GetVisible());

  // There should be a menu entry for opening the Extensions menu.
  EXPECT_TRUE(IsMenuCommandEnabled(WebAppMenuModel::kExtensionsMenuCommandId));

  // Trigger the Extensions menu entry.
  auto app_menu_model = std::make_unique<WebAppMenuModel>(
      /*provider=*/nullptr, helper()->app_browser());
  app_menu_model->Init();
  app_menu_model->ExecuteCommand(WebAppMenuModel::kExtensionsMenuCommandId,
                                 /*event_flags=*/0);

  // Extensions icon and menu should be visible.
  ExtensionsToolbarDesktop* extensions_container =
      toolbar_button_container->extensions_container();
  EXPECT_TRUE(extensions_container->GetVisible());
  EXPECT_TRUE(extensions_container->IsExtensionsMenuShowing());
}

class IsolatedWebAppFrameToolbarBrowserTest
    : public WebAppFrameToolbarBrowserTest {
 private:
  base::test::ScopedFeatureList features_{features::kIsolatedWebApps};
};

IN_PROC_BROWSER_TEST_F(IsolatedWebAppFrameToolbarBrowserTest,
                       NoExtensionsInToolbarOrMenu) {
  // TODO(https://crbug.com/40804030): Remove this when updated to use MV3.
  extensions::ScopedTestMV2Enabler mv2_enabler;

  std::unique_ptr iwa =
      web_app::IsolatedWebAppBuilder(web_app::ManifestBuilder()).BuildBundle();

  auto* profile = browser()->GetProfile();
  web_app::IsolatedWebAppUrlInfo url_info =
      helper()->InstallAndLaunchIsolatedWebApp(profile, iwa.get());

  // There should be no menu entry for opening the Extensions menu regardless of
  // whether there are extensions installed.
  EXPECT_FALSE(IsMenuCommandEnabled(WebAppMenuModel::kExtensionsMenuCommandId));

  // Install test Extension.
  LoadTestPopUpExtension(profile);

  // There should be no visible Extensions icon for IWAs.
  WebAppToolbarButtonContainer* toolbar_button_container =
      helper()->GetWebAppFrameToolbar()->get_right_container_for_testing();
  EXPECT_FALSE(toolbar_button_container->extensions_container()->GetVisible());

  // There should be no menu entry for opening the Extensions menu regardless of
  // whether there are extensions installed.
  EXPECT_FALSE(IsMenuCommandEnabled(WebAppMenuModel::kExtensionsMenuCommandId));
}

class WebAppFrameToolbarBrowserTest_NoElidedExtensionsMenu
    : public WebAppFrameToolbarBrowserTest {
 public:
  WebAppFrameToolbarBrowserTest_NoElidedExtensionsMenu() {
    scoped_feature_list_.InitAndDisableFeature(
        features::kDesktopPWAsElidedExtensionsMenu);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// TODO(crbug.com/405233966): Re-enable this test
#if BUILDFLAG(IS_MAC)
#define MAYBE_Test DISABLED_Test
#else
#define MAYBE_Test Test
#endif
IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_NoElidedExtensionsMenu,
                       MAYBE_Test) {
  helper()->InstallAndLaunchWebApp(browser(), GURL("https://test.org"));

  WebAppToolbarButtonContainer* toolbar_button_container =
      helper()->GetWebAppFrameToolbar()->get_right_container_for_testing();

  // Extensions toolbar should be hidden while there are no Extensions
  // installed.
  EXPECT_FALSE(toolbar_button_container->extensions_container()->GetVisible());

  // Install Extension and wait for Extensions toolbar to appear.
  base::RunLoop run_loop;
  ExtensionsToolbarDesktop::SetOnVisibleCallbackForTesting(
      run_loop.QuitClosure());
  LoadTestPopUpExtension(browser()->GetProfile());
  run_loop.Run();
  EXPECT_TRUE(toolbar_button_container->extensions_container()->GetVisible());

  // There should be no menu entry for opening the Extensions menu.
  EXPECT_FALSE(IsMenuCommandEnabled(WebAppMenuModel::kExtensionsMenuCommandId));
}

class WebAppFrameToolbarBrowserTest_TabbedExtensionsAnimation
    : public WebAppFrameToolbarBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  WebAppFrameToolbarBrowserTest_TabbedExtensionsAnimation() {
    if (IsExtensionsMenuElided()) {
      scoped_feature_list_.InitWithFeatures(
          {blink::features::kDesktopPWAsTabStrip,
           features::kDesktopPWAsElidedExtensionsMenu},
          {});
    } else {
      scoped_feature_list_.InitWithFeatures(
          {blink::features::kDesktopPWAsTabStrip},
          {features::kDesktopPWAsElidedExtensionsMenu});
    }
  }

  bool IsExtensionsMenuElided() const { return GetParam(); }

  void InstallAndLaunchTabbedWebApp() {
    const GURL start_url("https://test.org/");
    auto web_app_info =
        web_app::WebAppInstallInfo::CreateWithStartUrlForTesting(start_url);
    web_app_info->scope = start_url;
    web_app_info->title = u"Tabbed test app";
    web_app_info->display_mode = web_app::DisplayMode::kTabbed;
    web_app_info->user_display_mode = web_app::mojom::UserDisplayMode::kTabbed;
    helper()->InstallAndLaunchCustomWebApp(browser(), std::move(web_app_info),
                                           start_url);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Regression test for https://crbug.com/599039501.
// Verifies that the extensions button finishes animating in and stays visible
// in a tabbed-mode PWA instead of oscillating when animations are enabled.
IN_PROC_BROWSER_TEST_P(WebAppFrameToolbarBrowserTest_TabbedExtensionsAnimation,
                       ExtensionsButtonFinishesAnimating) {
  auto rich_animation = gfx::AnimationTestApi::SetRichAnimationRenderMode(
      gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
  gfx::ScopedAnimationDurationScaleMode normal_duration(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
  WebAppToolbarButtonContainer::DisableAnimationForTesting(true);

  InstallAndLaunchTabbedWebApp();
  BrowserView* browser_view = helper()->GetBrowserView();
  ASSERT_TRUE(browser_view->ShouldDrawTabStrip());
  views::test::RunScheduledLayout(browser_view);

  ExtensionsToolbarDesktop* extensions_container =
      helper()
          ->GetWebAppFrameToolbar()
          ->get_right_container_for_testing()
          ->extensions_container();
  ASSERT_TRUE(extensions_container);

  const extensions::ExtensionId extension_id =
      LoadTestPopUpExtension(browser()->GetProfile());
  ASSERT_FALSE(extension_id.empty());

  if (IsExtensionsMenuElided()) {
    auto app_menu_model = std::make_unique<WebAppMenuModel>(
        /*provider=*/nullptr, helper()->app_browser());
    app_menu_model->Init();
    app_menu_model->ExecuteCommand(WebAppMenuModel::kExtensionsMenuCommandId,
                                   /*event_flags=*/0);
  }

  ASSERT_TRUE(extensions_container->GetVisible());
  views::test::RunScheduledLayout(browser_view);

  views::AnimatingLayoutManager* animating_layout =
      extensions_container->GetAnimatingLayoutManager();
  gfx::AnimationContainerTestApi animation_api(
      animating_layout->GetAnimationContainerForTesting());

  auto step_animation = [&]() {
    // Step well past the 250 ms AnimatingLayoutManager duration; without
    // available-size propagation from BrowserViewAppLayoutImpl, the toolbar
    // shrinks back to the animated width on every frame and loops indefinitely.
    for (int i = 0; i < 12; ++i) {
      animation_api.IncrementTime(base::Milliseconds(50));
      views::test::RunScheduledLayout(browser_view);
    }
  };

  step_animation();
  EXPECT_FALSE(animating_layout->is_animating());
  EXPECT_TRUE(extensions_container->GetExtensionsButton()->GetVisible());
  EXPECT_GT(extensions_container->GetExtensionsButton()->width(), 0);

  // Also verify an active multi-frame expansion when popping out an extension
  // action inside the tabbed titlebar toolbar.
  extensions_container->PopOutAction(extension_id, base::DoNothing());
  EXPECT_TRUE(animating_layout->is_animating());
  step_animation();
  EXPECT_FALSE(animating_layout->is_animating());
  ToolbarActionView* action_view =
      extensions_container->GetViewForId(extension_id);
  ASSERT_TRUE(action_view);
  EXPECT_TRUE(action_view->GetVisible());
  EXPECT_GT(action_view->width(), 0);
}

// Verifies that the toolbar is laid out again when the titlebar space available
// to it changes without resizing the toolbar itself.
IN_PROC_BROWSER_TEST_P(WebAppFrameToolbarBrowserTest_TabbedExtensionsAnimation,
                       RelayoutOnAvailableSizeChange) {
  InstallAndLaunchTabbedWebApp();
  BrowserView* browser_view = helper()->GetBrowserView();
  WebAppFrameToolbarView* toolbar = helper()->GetWebAppFrameToolbar();
  helper()->GetRootView()->SetSize(gfx::Size(800, 600));
  views::test::RunScheduledLayout(browser_view);
  const gfx::Size toolbar_size = toolbar->size();
  const views::SizeBounds narrow_bounds =
      browser_view->GetAvailableSize(toolbar);

  class InvalidationCounter : public views::ViewObserver {
   public:
    void OnViewLayoutInvalidated(views::View*) override { ++count; }
    int count = 0;
  } counter;
  base::ScopedObservation<views::View, views::ViewObserver> observation(
      &counter);
  observation.Observe(toolbar);

  helper()->GetRootView()->SetSize(gfx::Size(1000, 600));
  ASSERT_EQ(toolbar->size(), toolbar_size);
  EXPECT_GT(browser_view->GetAvailableSize(toolbar).width(),
            narrow_bounds.width());
  EXPECT_GT(counter.count, 0);
  EXPECT_FALSE(toolbar->needs_layout());

  // `TopContainerView` forwards the query for a toolbar reparented to it.
  EXPECT_EQ(browser_view->top_container()->GetAvailableSize(toolbar),
            browser_view->GetAvailableSize(toolbar));
}

INSTANTIATE_TEST_SUITE_P(
    All,
    WebAppFrameToolbarBrowserTest_TabbedExtensionsAnimation,
    testing::Bool());

// Unframed mode has not been implemented for win/mac.
#if (BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS))
class UnframedIsolatedWebAppBrowserTest
    : public web_app::IsolatedWebAppBrowserTestHarness {
 public:
  UnframedIsolatedWebAppBrowserTest() = default;

  void InstallAndLaunchIsolatedWebApp(bool uses_unframed) {
    std::unique_ptr<web_app::ScopedBundledIsolatedWebApp> app =
        uses_unframed
            ? web_app::IsolatedWebAppBuilder(
                  web_app::ManifestBuilder()
                      .SetDisplayModeOverride({web_app::DisplayOverride::Create(
                          blink::mojom::DisplayMode::kUnframed)})
                      .AddPermissionsPolicy(
                          network::mojom::PermissionsPolicyFeature::
                              kWindowManagement,
                          true, {})
                      .SetStartUrl("/index.html"))
                  .AddFolderFromDisk("/", "web_apps/unframed_isolated_app")
                  .BuildBundle()
            : web_app::IsolatedWebAppBuilder(web_app::ManifestBuilder())
                  .BuildBundle();

    web_app::IsolatedWebAppUrlInfo url_info = app->InstallChecked(profile());

    browser_ = GetBrowserFromFrame(OpenApp(url_info.app_id()));
    ASSERT_TRUE(browser_);
    // Clear `browser_` before the app browser is destroyed, which happens when
    // InProcessBrowserTest closes all browsers, before this fixture is
    // destroyed.
    browser_did_close_subscription_ =
        browser_->RegisterBrowserDidClose(base::BindRepeating(
            &UnframedIsolatedWebAppBrowserTest::OnBrowserDidClose,
            base::Unretained(this)));

    if (uses_unframed) {
      // In web_apps/unframed_isolated_app/unframed.js the title is set on
      // `window.onload`. This is to make sure that the web contents have loaded
      // before doing any checks and to reduce the flakiness of the tests.
      content::TitleWatcher title_watcher(
          GetBrowserView()->GetActiveWebContents(), kUnframedAppOnloadTitle);
      EXPECT_EQ(title_watcher.WaitAndGetTitle(), kUnframedAppOnloadTitle);
    }
  }

  void GrantWindowManagementPermission() {
    auto* web_contents = GetBrowserView()->GetActiveWebContents();
    WebAppFrameToolbarTestHelper::GrantWindowManagementPermission(web_contents);

    // It takes some time to udate the unframed mode state. The title is
    // updated on a change event hooked to the window.matchMedia() function,
    // which gets triggered when the permission is granted and the unframed
    // mode gets enabled.
    const std::u16string kExpectedMatchMediaTitle = u"match-media-unframed";
    content::TitleWatcher title_watcher(web_contents, kExpectedMatchMediaTitle);
    ASSERT_EQ(title_watcher.WaitAndGetTitle(), kExpectedMatchMediaTitle);
  }

  UnframedIsolatedWebAppBrowserTest(const UnframedIsolatedWebAppBrowserTest&) =
      delete;
  UnframedIsolatedWebAppBrowserTest& operator=(
      const UnframedIsolatedWebAppBrowserTest&) = delete;

 protected:
  // This string must match with the title set in the `window.onload` function
  // in web_apps/unframed_isolated_app/unframed.js.
  const std::u16string kUnframedAppOnloadTitle = u"Unframed";

  BrowserView* GetBrowserView() {
    return browser_ ? BrowserView::GetBrowserViewForBrowser(browser_) : nullptr;
  }

  WebAppFrameToolbarView* web_app_frame_toolbar() {
    return GetBrowserView()->web_app_frame_toolbar_for_testing();
  }

  BrowserFrameView* GetFrameView() {
    return static_cast<BrowserFrameView*>(
        GetBrowserView()->GetWidget()->non_client_view()->frame_view());
  }

  // Opens a new popup window from `browser_` by running
  // `window_open_script` and returns the `BrowserView` of the popup it opened.
  BrowserView* OpenPopup(const std::string& window_open_script) {
    content::ExecuteScriptAsync(GetBrowserView()->GetActiveWebContents(),
                                window_open_script);
    BrowserWindowInterface* popup = ui_test_utils::WaitForBrowserToOpen();
    EXPECT_NE(browser_, popup);
    EXPECT_TRUE(popup);

    BrowserView* popup_browser_view =
        BrowserView::GetBrowserViewForBrowser(popup);
    EXPECT_TRUE(content::WaitForRenderFrameReady(
        popup_browser_view->GetActiveWebContents()->GetPrimaryMainFrame()));

    return popup_browser_view;
  }

  bool IsWindowSizeCorrect(BrowserView* browser_view,
                           gfx::Size& expected_inner_size,
                           gfx::Size& expected_outer_size) {
    auto* web_contents = browser_view->GetActiveWebContents();

    const auto& client_view_size =
        browser_view->browser_widget()->client_view()->size();

    return client_view_size.height() == expected_inner_size.height() &&
           client_view_size.width() == expected_inner_size.width() &&
           EvalJs(web_contents, "window.innerHeight").ExtractInt() ==
               expected_inner_size.height() &&
           EvalJs(web_contents, "window.outerHeight").ExtractInt() ==
               expected_outer_size.height() &&
           EvalJs(web_contents, "window.innerWidth").ExtractInt() ==
               expected_inner_size.width() &&
           EvalJs(web_contents, "window.outerWidth").ExtractInt() ==
               expected_outer_size.width();
  }

  void WaitForWindowSizeCorrectlyUpdated(BrowserView* browser_view,
                                         gfx::Size& expected_inner_size,
                                         gfx::Size& expected_outer_size) {
    auto* web_contents = browser_view->GetActiveWebContents();
    content::WaitForLoadStop(web_contents);

    while (!IsWindowSizeCorrect(browser_view, expected_inner_size,
                                expected_outer_size)) {
      base::RunLoop run_loop;
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
          FROM_HERE, run_loop.QuitClosure(), TestTimeouts::tiny_timeout());
      run_loop.Run();
    }
  }

 private:
  void OnBrowserDidClose(BrowserWindowInterface* browser) {
    EXPECT_EQ(browser, browser_.get());
    browser_ = nullptr;
    browser_did_close_subscription_ = {};
  }

  raw_ptr<BrowserWindowInterface> browser_ = nullptr;
  base::CallbackListSubscription browser_did_close_subscription_;
};

IN_PROC_BROWSER_TEST_F(UnframedIsolatedWebAppBrowserTest,
                       AppUsesUnframedModeAndHasWindowManagementPermission) {
  InstallAndLaunchIsolatedWebApp(/*uses_unframed=*/true);
  EXPECT_TRUE(GetBrowserView()->AppUsesUnframedMode());

  GrantWindowManagementPermission();

  ASSERT_TRUE(
      GetBrowserView()->window_management_permission_granted_for_testing());
  ASSERT_TRUE(GetBrowserView()->IsUnframedModeEnabled());
}

// Regression test for b/321784833.
IN_PROC_BROWSER_TEST_F(UnframedIsolatedWebAppBrowserTest,
                       UnframedModeHidesTitlebarAndWindowingControls) {
  InstallAndLaunchIsolatedWebApp(/*uses_unframed=*/true);
  EXPECT_TRUE(GetBrowserView()->AppUsesUnframedMode());

#if BUILDFLAG(IS_CHROMEOS)
  // `chromeos::FrameCaptionButtonContainerView` is ChromeOS only thing.
  BrowserFrameViewChromeOS* frame_view_cros =
      static_cast<BrowserFrameViewChromeOS*>(GetFrameView());
  EXPECT_TRUE(frame_view_cros->caption_button_container()->GetVisible());
#endif
  EXPECT_TRUE(web_app_frame_toolbar()->GetVisible());

  GrantWindowManagementPermission();

  EXPECT_TRUE(
      GetBrowserView()->window_management_permission_granted_for_testing());
  EXPECT_TRUE(GetBrowserView()->IsUnframedModeEnabled());
  EXPECT_FALSE(web_app_frame_toolbar()->GetVisible());
#if BUILDFLAG(IS_CHROMEOS)
  EXPECT_FALSE(frame_view_cros->caption_button_container()->GetVisible());
#endif
}

IN_PROC_BROWSER_TEST_F(UnframedIsolatedWebAppBrowserTest, DisplayModeMediaCSS) {
  InstallAndLaunchIsolatedWebApp(/*uses_unframed=*/true);
  EXPECT_TRUE(GetBrowserView()->AppUsesUnframedMode());
  auto* web_contents = GetBrowserView()->GetActiveWebContents();

  std::string get_background_color = R"(
    window.getComputedStyle(document.body, null)
      .getPropertyValue('background-color');
  )";
  std::string match_media_standalone =
      "window.matchMedia('(display-mode: standalone)').matches;";
  std::string match_media_unframed =
      "window.matchMedia('(display-mode: unframed)').matches;";
  std::string blue = "rgb(0, 0, 255)";
  std::string red = "rgb(255, 0, 0)";

  // Validate that before granting the permission, the display-mode matches with
  // the default value "standalone" and the default background-color.
  EXPECT_TRUE(EvalJs(web_contents, match_media_standalone).ExtractBool());
  ASSERT_EQ(blue, EvalJs(web_contents, get_background_color));

  GrantWindowManagementPermission();
  ASSERT_TRUE(GetBrowserView()->IsUnframedModeEnabled());

  // Validate that after granting the permission the display-mode matches with
  // "unframed" and updates the background-color accordingly.
  EXPECT_TRUE(EvalJs(web_contents, match_media_unframed).ExtractBool());
  ASSERT_EQ(red, EvalJs(web_contents, get_background_color));
}

IN_PROC_BROWSER_TEST_F(
    UnframedIsolatedWebAppBrowserTest,
    AppUsesUnframedModeAndDoesNotHaveWindowManagementPermission) {
  InstallAndLaunchIsolatedWebApp(/*uses_unframed=*/true);
  EXPECT_TRUE(GetBrowserView()->AppUsesUnframedMode());
  ASSERT_TRUE(GetBrowserView()->unframed_mode_enabled_for_testing());
  ASSERT_FALSE(
      GetBrowserView()->window_management_permission_granted_for_testing());
  ASSERT_FALSE(GetBrowserView()->IsUnframedModeEnabled());
}

IN_PROC_BROWSER_TEST_F(UnframedIsolatedWebAppBrowserTest,
                       AppDoesntUseUnframedMode) {
  InstallAndLaunchIsolatedWebApp(/*uses_unframed=*/false);
  EXPECT_FALSE(GetBrowserView()->AppUsesUnframedMode());
  ASSERT_FALSE(GetBrowserView()->unframed_mode_enabled_for_testing());
  ASSERT_FALSE(
      GetBrowserView()->window_management_permission_granted_for_testing());
  ASSERT_FALSE(GetBrowserView()->IsUnframedModeEnabled());
}

IN_PROC_BROWSER_TEST_F(UnframedIsolatedWebAppBrowserTest,
                       PopupToItselfIsUnframed) {
  InstallAndLaunchIsolatedWebApp(/*uses_unframed=*/true);
  EXPECT_TRUE(GetBrowserView()->AppUsesUnframedMode());
  GrantWindowManagementPermission();
  ASSERT_TRUE(GetBrowserView()->IsUnframedModeEnabled());

  // Popup to itself.
  auto url =
      EvalJs(GetBrowserView()->GetActiveWebContents(), "window.location.href")
          .ExtractString();
  BrowserView* popup_browser_view =
      OpenPopup("window.open('" + url + "', '_blank', 'popup');");
  EXPECT_TRUE(popup_browser_view->IsUnframedModeEnabled());
}

IN_PROC_BROWSER_TEST_F(UnframedIsolatedWebAppBrowserTest,
                       PopupToAnyOtherOriginIsNotUnframed) {
  InstallAndLaunchIsolatedWebApp(/*uses_unframed=*/true);
  EXPECT_TRUE(GetBrowserView()->AppUsesUnframedMode());
  GrantWindowManagementPermission();
  ASSERT_TRUE(GetBrowserView()->IsUnframedModeEnabled());

  // Popup to any other website outside of the same origin.
  BrowserView* popup_browser_view =
      OpenPopup("window.open('https://google.com', '_blank', 'popup');");
  EXPECT_FALSE(popup_browser_view->IsUnframedModeEnabled());
}

IN_PROC_BROWSER_TEST_F(
    UnframedIsolatedWebAppBrowserTest,
    PopupSize_CanSubceedMinimumWindowSize_And_InnerAndOuterSizesAreCorrect) {
  InstallAndLaunchIsolatedWebApp(/*uses_unframed=*/true);
  EXPECT_TRUE(GetBrowserView()->AppUsesUnframedMode());
  GrantWindowManagementPermission();
  ASSERT_TRUE(GetBrowserView()->IsUnframedModeEnabled());

  auto url =
      EvalJs(GetBrowserView()->GetActiveWebContents(), "window.location.href")
          .ExtractString();

  // width and height set should be less than `blink::kMinimumWindowSize` to
  // ensure that for unframed apps, it's possible to subceed the limit.
  const std::string kWindowOpenScript = base::StrCat(
      {"window.open('", url,
       "', '', 'location=0, status=0, scrollbars=0, left=0, top=0, width=",
       base::NumberToString(blink::kMinimumUnframedWindowSize), ", height=",
       base::NumberToString(blink::kMinimumUnframedWindowSize), "');"});
  BrowserView* popup_browser_view = OpenPopup(kWindowOpenScript);

  EXPECT_TRUE(popup_browser_view->IsUnframedModeEnabled());
  auto* popup_web_contents = popup_browser_view->GetActiveWebContents();

  // Make sure the popup is fully ready. The title gets set to Unframed on
  // window.onload event.
  content::TitleWatcher init_title_watcher(popup_web_contents,
                                           kUnframedAppOnloadTitle);
  EXPECT_EQ(init_title_watcher.WaitAndGetTitle(), kUnframedAppOnloadTitle);

  gfx::Size expected_size(blink::kMinimumUnframedWindowSize,
                          blink::kMinimumUnframedWindowSize);

// For ChromeOS the resizable borders are "outside of the window" where as for
// Linux they are "inside of the window".
#if BUILDFLAG(IS_CHROMEOS)
  WaitForWindowSizeCorrectlyUpdated(popup_browser_view, expected_size,
                                    expected_size);
#elif BUILDFLAG(IS_LINUX)
  constexpr int kFrameInsets =
      2 * OpaqueBrowserFrameViewLayout::kFrameBorderThickness;
  // window.open() sets the inner size to match with the given size.
  gfx::Size expected_outer_size(
      blink::kMinimumUnframedWindowSize + kFrameInsets,
      blink::kMinimumUnframedWindowSize + kFrameInsets);
  WaitForWindowSizeCorrectlyUpdated(popup_browser_view, expected_size,
                                    expected_outer_size);
#endif
}

IN_PROC_BROWSER_TEST_F(
    UnframedIsolatedWebAppBrowserTest,
    PopupResize_CanSubceedMinimumWindowSize_And_InnerAndOuterSizesAreCorrect) {
  InstallAndLaunchIsolatedWebApp(/*uses_unframed=*/true);
  EXPECT_TRUE(GetBrowserView()->AppUsesUnframedMode());
  GrantWindowManagementPermission();
  ASSERT_TRUE(GetBrowserView()->IsUnframedModeEnabled());

  auto url =
      EvalJs(GetBrowserView()->GetActiveWebContents(), "window.location.href")
          .ExtractString();

  BrowserView* popup_browser_view =
      OpenPopup("window.open('" + url +
                "', '', 'location=0, status=0, scrollbars=0, "
                "left=0, top=0, width=400, height=300');");

  EXPECT_TRUE(popup_browser_view->IsUnframedModeEnabled());
  auto* popup_web_contents = popup_browser_view->GetActiveWebContents();

  // Make sure the popup is fully ready. The title gets set to Unframed on
  // window.onload event.
  content::TitleWatcher init_title_watcher(popup_web_contents,
                                           kUnframedAppOnloadTitle);
  EXPECT_EQ(init_title_watcher.WaitAndGetTitle(), kUnframedAppOnloadTitle);

  const std::u16string kResizeTitle = u"resized";
  content::TitleWatcher resized_title_watcher(popup_web_contents, kResizeTitle);

  const std::string kOnResizeScript = content::JsReplace(R"(
    document.title = 'beforeevent';
    window.onresize = (e) => {
      document.title = $1;
    }
  )",
                                                         kResizeTitle);

  EXPECT_TRUE(ExecJs(popup_web_contents, kOnResizeScript));

  // width and height set should be less than `blink::kMinimumWindowSize` to
  // ensure that for unframed apps, it's possible to subceed the limit.
  const std::string kResizeToScript = content::JsReplace(
      R"(
    window.resizeTo($1,$1)
  )",
      base::NumberToString(blink::kMinimumUnframedWindowSize));
  EXPECT_TRUE(ExecJs(popup_web_contents, kResizeToScript));
  std::ignore = resized_title_watcher.WaitAndGetTitle();
  EXPECT_EQ(popup_web_contents->GetTitle(), kResizeTitle);

  gfx::Size expected_size(blink::kMinimumUnframedWindowSize,
                          blink::kMinimumUnframedWindowSize);

#if BUILDFLAG(IS_CHROMEOS)
  WaitForWindowSizeCorrectlyUpdated(popup_browser_view, expected_size,
                                    expected_size);
#elif BUILDFLAG(IS_LINUX)
  constexpr int kFrameInsets =
      2 * OpaqueBrowserFrameViewLayout::kFrameBorderThickness;
  // window.resizeTo() sets the outer size to match with the given size.
  gfx::Size expected_inner_size(
      blink::kMinimumUnframedWindowSize - kFrameInsets,
      blink::kMinimumUnframedWindowSize - kFrameInsets);
  WaitForWindowSizeCorrectlyUpdated(popup_browser_view, expected_inner_size,
                                    expected_size);
#endif
}

// Test to ensure that the minimum size for a unframed app is as small as
// possible. To test the fix for b/265935069.
IN_PROC_BROWSER_TEST_F(UnframedIsolatedWebAppBrowserTest, FrameMinimumSize) {
  InstallAndLaunchIsolatedWebApp(/*uses_unframed=*/true);
  EXPECT_TRUE(GetBrowserView()->AppUsesUnframedMode());
  GrantWindowManagementPermission();

  ASSERT_TRUE(GetBrowserView()->unframed_mode_enabled_for_testing());
  ASSERT_TRUE(
      GetBrowserView()->window_management_permission_granted_for_testing());
  ASSERT_TRUE(GetBrowserView()->IsUnframedModeEnabled());

  // The minimum size of a window is smaller for a unframed mode app than for
  // a normal app. The size of the borders is inconsistent (and we don't have
  // access to the exact borders from here) and varies by OS.
#if BUILDFLAG(IS_CHROMEOS)
  EXPECT_LT(GetFrameView()->GetMinimumSize().width(),
            BrowserViewLayout::kMainBrowserContentsMinimumWidth);
#elif BUILDFLAG(IS_LINUX)
  EXPECT_EQ(GetFrameView()->GetMinimumSize(), gfx::Size(1, 1));
#endif
}

#if BUILDFLAG(IS_LINUX)
// Exiting unframed mode changes the client-side decoration insets. The window
// geometry, which excludes them, must keep its size. Regression test for
// crbug.com/40276143.
IN_PROC_BROWSER_TEST_F(UnframedIsolatedWebAppBrowserTest,
                       ExitingUnframedModeKeepsWindowGeometrySize) {
  InstallAndLaunchIsolatedWebApp(/*uses_unframed=*/true);
  GrantWindowManagementPermission();
  ASSERT_TRUE(GetBrowserView()->IsUnframedModeEnabled());

  views::Widget* widget = GetBrowserView()->GetWidget();
  ui::PlatformWindowDelegate* host =
      views::DesktopWindowTreeHostPlatform::GetHostForWidget(
          widget->GetNativeWindow()->GetHost()->GetAcceleratedWidget());
  ASSERT_TRUE(host);
  const auto geometry_size = [&] {
    gfx::Rect bounds = widget->GetWindowBoundsInScreen();
    bounds.Inset(host->CalculateInsetsInDIP(ui::PlatformWindowState::kNormal));
    return bounds.size();
  };
  const gfx::Size unframed_geometry_size = geometry_size();

  // Resetting the permission exits unframed mode.
  auto* web_contents = GetBrowserView()->GetActiveWebContents();
  content::TitleWatcher title_watcher(web_contents, kUnframedAppOnloadTitle);
  const GURL url = web_contents->GetLastCommittedURL();
  HostContentSettingsMapFactory::GetForProfile(profile())
      ->SetContentSettingDefaultScope(url, url,
                                      ContentSettingsType::WINDOW_MANAGEMENT,
                                      CONTENT_SETTING_DEFAULT);
  ASSERT_EQ(title_watcher.WaitAndGetTitle(), kUnframedAppOnloadTitle);
  ASSERT_FALSE(GetBrowserView()->IsUnframedModeEnabled());

  EXPECT_TRUE(base::test::RunUntil([&] {
    return geometry_size() == unframed_geometry_size;
  })) << geometry_size().ToString()
      << " != " << unframed_geometry_size.ToString();
}
#endif  // BUILDFLAG(IS_LINUX)
#endif  // (BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS))

class WebAppFrameToolbarBrowserTest_WindowControlsOverlay
    : public WebAppFrameToolbarBrowserTest {
 public:
  class TestInfoBarDelegate : public infobars::InfoBarDelegate {
   public:
    static infobars::InfoBar* Create(
        infobars::ContentInfoBarManager* infobar_manager) {
      return infobar_manager->AddInfoBar(std::make_unique<InfoBarView>(
          std::make_unique<TestInfoBarDelegate>()));
    }

    TestInfoBarDelegate() = default;
    ~TestInfoBarDelegate() override = default;

    // infobars::InfoBarDelegate:
    infobars::InfoBarDelegate::InfoBarIdentifier GetIdentifier()
        const override {
      return InfoBarDelegate::InfoBarIdentifier::TEST_INFOBAR;
    }
  };

  WebAppFrameToolbarBrowserTest_WindowControlsOverlay() {
    // These tests exercise WCO with the toggle button. The no-toggle
    // feature removes that button entirely and auto-enables WCO, so it must
    // be disabled here. Tests for the no-toggle behavior live in
    // WebAppFrameToolbarBrowserTest_WindowControlsOverlayNoToggle below.
    no_toggle_feature_list_.InitAndDisableFeature(
        features::kDesktopPWAsWindowControlsOverlayWithNoToggle);
  }

  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    embedded_test_server()->ServeFilesFromDirectory(temp_dir_.GetPath());
    ASSERT_TRUE(embedded_test_server()->Start());
    WebAppFrameToolbarBrowserTest::SetUp();
  }

  webapps::AppId InstallAndLaunchWCOWebApp(GURL start_url,
                                           std::u16string app_title) {
    auto web_app_info =
        web_app::WebAppInstallInfo::CreateWithStartUrlForTesting(start_url);
    web_app_info->scope = start_url.GetWithoutFilename();
    web_app_info->title = std::move(app_title);
    web_app_info->display_mode = web_app::DisplayMode::kStandalone;
    web_app_info->user_display_mode =
        web_app::mojom::UserDisplayMode::kStandalone;
    web_app_info->display_override = {web_app::DisplayOverride::Create(
        web_app::DisplayMode::kWindowControlsOverlay)};

    return helper()->InstallAndLaunchCustomWebApp(
        browser(), std::move(web_app_info), start_url);
  }

  webapps::AppId InstallAndLaunchWebApp() {
    EXPECT_TRUE(embedded_https_test_server().Started());
    return InstallAndLaunchWCOWebApp(
        helper()->LoadWindowControlsOverlayTestPageWithDataAndGetURL(
            embedded_test_server(), &temp_dir_),
        u"A window-controls-overlay app");
  }

  webapps::AppId InstallAndLaunchFullyDraggableWebApp() {
    EXPECT_TRUE(embedded_https_test_server().Started());
    return InstallAndLaunchWCOWebApp(
        helper()->LoadWholeAppIsDraggableTestPageWithDataAndGetURL(
            embedded_test_server(), &temp_dir_),
        u"Full page draggable window-controls-overlay app");
  }

  GURL LoadWholeAppIsDraggableTestPageWithDataAndGetURL() {
    return helper()->LoadWholeAppIsDraggableTestPageWithDataAndGetURL(
        embedded_test_server(), &temp_dir_);
  }

  void ToggleWindowControlsOverlayAndWaitHelper(
      content::WebContents* web_contents,
      BrowserView* browser_view) {
    const bool initial_visibility =
        GetWindowControlOverlayVisibility(web_contents);
    helper()->SetupGeometryChangeCallback(web_contents);
    content::TitleWatcher title_watcher(web_contents, u"ongeometrychange");
    base::test::TestFuture<void> future;
    browser_view->ToggleWindowControlsOverlayEnabled(future.GetCallback());
    EXPECT_TRUE(future.Wait());
    std::ignore = title_watcher.WaitAndGetTitle();

    ASSERT_TRUE(base::test::RunUntil([&]() {
      return GetWindowControlOverlayBoundingClientRectFromEvent(web_contents) ==
                 GetWindowControlOverlayBoundingClientRect(web_contents) &&
             GetWindowControlOverlayVisibility(web_contents) !=
                 initial_visibility;
    })) << "Timeout waiting for WCO toggle to settle.";
  }

  // When toggling the WCO app initialized by the helper class.
  void ToggleWindowControlsOverlayAndWait() {
    ToggleWindowControlsOverlayAndWaitHelper(
        helper()->GetBrowserView()->GetActiveWebContents(),
        helper()->GetBrowserView());
  }

  bool GetWindowControlOverlayVisibility(
      content::WebContents* web_contents = nullptr) {
    if (!web_contents) {
      web_contents = helper()->GetBrowserView()->GetActiveWebContents();
    }
    return EvalJs(web_contents,
                  "window.navigator.windowControlsOverlay.visible")
        .ExtractBool();
  }

  bool GetWindowControlOverlayVisibilityFromEvent(
      content::WebContents* web_contents = nullptr) {
    if (!web_contents) {
      web_contents = helper()->GetBrowserView()->GetActiveWebContents();
    }
    auto result = EvalJs(web_contents, "window.overlay_visible_from_event");
    if (!result.is_ok() || !result.is_bool()) {
      ADD_FAILURE() << "Failed to get overlay visibility from event: "
                    << result;
      return false;
    }
    return result.ExtractBool();
  }

  void ShowInfoBarAndWait() {
    auto* web_contents = helper()->GetBrowserView()->GetActiveWebContents();
    helper()->SetupGeometryChangeCallback(web_contents);
    content::TitleWatcher title_watcher(web_contents, u"ongeometrychange");
    TestInfoBarDelegate::Create(
        infobars::ContentInfoBarManager::FromWebContents(
            helper()
                ->app_browser()
                ->GetTabStripModel()
                ->GetActiveWebContents()));
    std::ignore = title_watcher.WaitAndGetTitle();
  }

  gfx::Rect GetWindowControlOverlayBoundingClientRect(
      content::WebContents* web_contents = nullptr) {
    if (!web_contents) {
      web_contents = helper()->GetBrowserView()->GetActiveWebContents();
    }
    const std::string kRectValueList =
        "var rect = "
        "[navigator.windowControlsOverlay.getTitlebarAreaRect().x, "
        "navigator.windowControlsOverlay.getTitlebarAreaRect().y, "
        "navigator.windowControlsOverlay.getTitlebarAreaRect().width, "
        "navigator.windowControlsOverlay.getTitlebarAreaRect().height];";
    return helper()->GetXYWidthHeightRect(web_contents, kRectValueList, "rect");
  }

  std::string GetCSSTitlebarRect() {
    return "var element = document.getElementById('target');"
           "var titlebarAreaX = "
           "    getComputedStyle(element).getPropertyValue('padding-left');"
           "var titlebarAreaXInt = parseInt(titlebarAreaX.split('px')[0]);"
           "var titlebarAreaY = "
           "    getComputedStyle(element).getPropertyValue('padding-top');"
           "var titlebarAreaYInt = parseInt(titlebarAreaY.split('px')[0]);"
           "var titlebarAreaWidthRect = "
           "    getComputedStyle(element).getPropertyValue('padding-right');"
           "var titlebarAreaWidthRectInt = "
           "    parseInt(titlebarAreaWidthRect.split('px')[0]);"
           "var titlebarAreaHeightRect = "
           "    getComputedStyle(element).getPropertyValue('padding-bottom');"
           "var titlebarAreaHeightRectInt = "
           "    parseInt(titlebarAreaHeightRect.split('px')[0]);";
  }

  void ResizeWindowBoundsAndWait(const gfx::Rect& new_bounds) {
    // Changing the width of widget should trigger a "geometrychange" event.
    EXPECT_NE(new_bounds.width(),
              helper()->GetBrowserView()->GetLocalBounds().width());

    auto* web_contents = helper()->GetBrowserView()->GetActiveWebContents();
    const gfx::Rect initial_js_bounds =
        GetWindowControlOverlayBoundingClientRect(web_contents);

    helper()->SetupGeometryChangeCallback(web_contents);
    content::TitleWatcher title_watcher(web_contents, u"ongeometrychange");
    helper()->GetBrowserView()->GetWidget()->SetBounds(new_bounds);
    std::ignore = title_watcher.WaitAndGetTitle();

    ASSERT_TRUE(base::test::RunUntil([&]() {
      const gfx::Rect event_bounds =
          GetWindowControlOverlayBoundingClientRectFromEvent(web_contents);
      const gfx::Rect dom_bounds =
          GetWindowControlOverlayBoundingClientRect(web_contents);
      return event_bounds == dom_bounds && dom_bounds != initial_js_bounds;
    })) << "Event bounds: "
        << GetWindowControlOverlayBoundingClientRectFromEvent(web_contents)
               .ToString()
        << ", DOM bounds: "
        << GetWindowControlOverlayBoundingClientRect(web_contents).ToString();
  }

  gfx::Rect GetWindowControlOverlayBoundingClientRectFromEvent(
      content::WebContents* web_contents = nullptr) {
    if (!web_contents) {
      web_contents = helper()->GetBrowserView()->GetActiveWebContents();
    }
    const std::string kRectValueList =
        "var rect = window.overlay_rect_from_event ? "
        "[window.overlay_rect_from_event.x, "
        "window.overlay_rect_from_event.y, "
        "window.overlay_rect_from_event.width, "
        "window.overlay_rect_from_event.height] : [0, 0, 0, 0];";

    return helper()->GetXYWidthHeightRect(web_contents, kRectValueList, "rect");
  }

 private:
  base::ScopedTempDir temp_dir_;
  base::test::ScopedFeatureList no_toggle_feature_list_;
};

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_WindowControlsOverlay,
                       WindowControlsOverlay) {
  InstallAndLaunchWebApp();

  // Toggle overlay on, and validate JS API reflects the expected
  // values.
  ToggleWindowControlsOverlayAndWait();

  gfx::Rect bounds = GetWindowControlOverlayBoundingClientRect();
  EXPECT_TRUE(GetWindowControlOverlayVisibility());

#if BUILDFLAG(IS_MAC)
  EXPECT_NE(0, bounds.x());
  EXPECT_EQ(0, bounds.y());
#else
  EXPECT_EQ(gfx::Point(), bounds.origin());
#endif
  EXPECT_FALSE(bounds.IsEmpty());

  // Toggle overlay off, and validate JS API reflects the expected
  // values.
  ToggleWindowControlsOverlayAndWait();
  bounds = GetWindowControlOverlayBoundingClientRect();
  EXPECT_FALSE(GetWindowControlOverlayVisibility());
  EXPECT_EQ(gfx::Rect(), bounds);
}

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_WindowControlsOverlay,
                       GeometryChangeEvent) {
  InstallAndLaunchWebApp();
  ToggleWindowControlsOverlayAndWait();

  // Store the initial bounding client rect for comparison later.
  const gfx::Rect initial_js_overlay_bounds =
      GetWindowControlOverlayBoundingClientRect();
  gfx::Rect new_bounds = helper()->GetBrowserView()->GetLocalBounds();
  new_bounds.set_width(new_bounds.width() - 1);
  ResizeWindowBoundsAndWait(new_bounds);

  // Validate both the event payload and JS bounding client rect reflect
  // the new size.
  const gfx::Rect resized_js_overlay_bounds =
      GetWindowControlOverlayBoundingClientRect();
  const gfx::Rect resized_js_overlay_event_bounds =
      GetWindowControlOverlayBoundingClientRectFromEvent();
  EXPECT_GE(EvalJs(helper()->GetBrowserView()->GetActiveWebContents(),
                   "geometrychangeCount")
                .ExtractInt(),
            1);
  EXPECT_TRUE(GetWindowControlOverlayVisibility());
  EXPECT_TRUE(GetWindowControlOverlayVisibilityFromEvent());
  EXPECT_EQ(resized_js_overlay_bounds, resized_js_overlay_event_bounds);
  EXPECT_EQ(initial_js_overlay_bounds.origin(),
            resized_js_overlay_bounds.origin());
  EXPECT_NE(initial_js_overlay_bounds.width(),
            resized_js_overlay_bounds.width());
  EXPECT_EQ(initial_js_overlay_bounds.height(),
            resized_js_overlay_bounds.height());
}

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_WindowControlsOverlay,
                       NoGeometryChangeEventIfOverlayIsOff) {
  InstallAndLaunchWebApp();

  constexpr char kTestScript[] =
      "document.title = 'beforeevent';"
      "navigator.windowControlsOverlay.ongeometrychange = (e) => {"
      "  document.title = 'ongeometrychange';"
      "};"
      "window.onresize = (e) => {"
      "  document.title = 'onresize';"
      "};";

  // Window Controls Overlay is off by default.
  ASSERT_FALSE(helper()->GetBrowserView()->IsWindowControlsOverlayEnabled());

  auto* web_contents = helper()->GetBrowserView()->GetActiveWebContents();
  gfx::Rect new_bounds = helper()->GetBrowserView()->GetLocalBounds();
  new_bounds.set_width(new_bounds.width() + 10);
  content::TitleWatcher title_watcher(web_contents, u"onresize");
  EXPECT_TRUE(ExecJs(web_contents->GetPrimaryMainFrame(), kTestScript));
  helper()->GetBrowserView()->GetWidget()->SetBounds(new_bounds);
  title_watcher.AlsoWaitForTitle(u"ongeometrychange");
  EXPECT_EQ(u"onresize", title_watcher.WaitAndGetTitle());

  // Toggle Window Control Overlay on and then off.
  ToggleWindowControlsOverlayAndWait();
  ToggleWindowControlsOverlayAndWait();

  // Validate event is not fired.
  new_bounds.set_width(new_bounds.width() - 10);
  content::TitleWatcher title_watcher2(web_contents, u"onresize");
  EXPECT_TRUE(ExecJs(web_contents->GetPrimaryMainFrame(), kTestScript));
  helper()->GetBrowserView()->GetWidget()->SetBounds(new_bounds);
  title_watcher2.AlsoWaitForTitle(u"ongeometrychange");
  EXPECT_EQ(u"onresize", title_watcher2.WaitAndGetTitle());
}

// TODO(crbug.com/40827841): Enable for mac/win when flakiness has been fixed.
#if !BUILDFLAG(IS_MAC) && !BUILDFLAG(IS_WIN)
// Test to ensure crbug.com/40822808 won't reproduce.
IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_WindowControlsOverlay,
                       PopupFromWcoAppToItself) {
  InstallAndLaunchWebApp();
  auto* wco_web_contents = helper()->GetBrowserView()->GetActiveWebContents();

  // Popup to itself.
  auto url = EvalJs(wco_web_contents, "window.location.href").ExtractString();
  BrowserView* popup_browser_view =
      helper()->OpenPopup("window.open('" + url + "', '_blank', 'popup');");
  content::WebContents* popup_web_contents =
      popup_browser_view->GetActiveWebContents();
  EXPECT_FALSE(popup_browser_view->IsWindowControlsOverlayEnabled());
  EXPECT_FALSE(EvalJs(popup_web_contents,
                      "window.navigator.windowControlsOverlay.visible")
                   .ExtractBool());

  // When popup is opened (from a WCO app) pointing to itself, the popup also
  // has WCO which can be toggled.
  ToggleWindowControlsOverlayAndWaitHelper(popup_web_contents,
                                           popup_browser_view);
  EXPECT_TRUE(popup_browser_view->IsWindowControlsOverlayEnabled());
  EXPECT_TRUE(EvalJs(popup_web_contents,
                     "window.navigator.windowControlsOverlay.visible")
                  .ExtractBool());
}

// Test to ensure crbug.com/40822812 won't reproduce.
IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_WindowControlsOverlay,
                       PopupFromWcoAppToAnyOtherWebsite) {
  InstallAndLaunchWebApp();
  // The initial WCO state doesn't matter, but to highlight that it's different,
  // the script is run with the WCO initially toggled on.
  ToggleWindowControlsOverlayAndWait();
  EXPECT_TRUE(GetWindowControlOverlayVisibility());

  // Popup to any other website outside of the same origin, and wait
  // for the page to load.
  ui_test_utils::UrlLoadObserver observer(GURL("https://google.com"));
  BrowserView* popup_browser_view = helper()->OpenPopup(
      "window.open('https://google.com', '_blank', 'popup');");
  observer.Wait();

  // When popup is opened pointing to any other site, it will not know whether
  // the popup app uses WCO or not. This test also ensures it does not crash.
  EXPECT_FALSE(popup_browser_view->IsWindowControlsOverlayEnabled());
  EXPECT_FALSE(EvalJs(popup_browser_view->GetActiveWebContents(),
                      "window.navigator.windowControlsOverlay.visible")
                   .ExtractBool());
}
#endif  // !BUILDFLAG(IS_MAC) && !BUILDFLAG(IS_WIN)

// TODO(crbug.com/405233966): Re-enable this test
#if BUILDFLAG(IS_MAC)
#define MAYBE_WindowControlsOverlayRTL DISABLED_WindowControlsOverlayRTL
#else
#define MAYBE_WindowControlsOverlayRTL WindowControlsOverlayRTL
#endif
IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_WindowControlsOverlay,
                       MAYBE_WindowControlsOverlayRTL) {
  base::test::ScopedRestoreICUDefaultLocale test_locale("ar");
  ASSERT_TRUE(base::i18n::IsRTL());

  InstallAndLaunchWebApp();
  ToggleWindowControlsOverlayAndWait();

  const gfx::Rect bounds = GetWindowControlOverlayBoundingClientRect();
  EXPECT_TRUE(GetWindowControlOverlayVisibility());
  EXPECT_NE(0, bounds.x());
  EXPECT_EQ(0, bounds.y());
  EXPECT_FALSE(bounds.IsEmpty());
}

// Test to ensure crbug.com/40858241 won't reproduce. It casts the frame_view to
// the ChromeOS's frame_view to have access to the caption_button_container_ so
// it cannot be run on any other platform.
#if BUILDFLAG(IS_CHROMEOS)
class WebAppFrameToolbarBrowserTest_WindowControlsOverlay_RoundedWindows
    : public WebAppFrameToolbarBrowserTest_WindowControlsOverlay,
      public testing::WithParamInterface<bool> {
 public:
  WebAppFrameToolbarBrowserTest_WindowControlsOverlay_RoundedWindows() {
    if (GetParam()) {
      scoped_feature_list_.InitWithFeatures(
          {chromeos::features::kFeatureManagementRoundedWindows}, {});
    } else {
      scoped_feature_list_.InitWithFeatures(
          {}, {chromeos::features::kFeatureManagementRoundedWindows});
    }
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(
    /* no prefix */,
    WebAppFrameToolbarBrowserTest_WindowControlsOverlay_RoundedWindows,
    ::testing::Bool());

IN_PROC_BROWSER_TEST_P(
    WebAppFrameToolbarBrowserTest_WindowControlsOverlay_RoundedWindows,
    WindowControlsOverlayFrameViewHeight) {
  InstallAndLaunchWebApp();
  ToggleWindowControlsOverlayAndWait();
  EXPECT_TRUE(GetWindowControlOverlayVisibility());

  BrowserFrameViewChromeOS* frame_view_cros =
      static_cast<BrowserFrameViewChromeOS*>(helper()->GetFrameView());

  int frame_view_height = frame_view_cros->GetMinimumSize().height();
  int caption_container_height =
      frame_view_cros->caption_button_container()->size().height();
  int client_view_height = frame_view_cros->browser_widget()
                               ->client_view()
                               ->GetMinimumSize()
                               .height();

  // Frame view minimum height also includes radius of window to ensure correct
  // rounding of window. See b/294588040.
  int bottom_window_radius =
      GetParam() ? chromeos::kRoundedWindowCornerRadius : 0;

  EXPECT_EQ(frame_view_height, caption_container_height + client_view_height +
                                   bottom_window_radius);
}
#endif  // BUILDFLAG(IS_CHROMEOS)

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_WindowControlsOverlay,
                       CSSRectTestLTR) {
  InstallAndLaunchWebApp();
  ToggleWindowControlsOverlayAndWait();

  std::string kCSSTitlebarRect = GetCSSTitlebarRect();
  auto* web_contents = helper()->GetBrowserView()->GetActiveWebContents();
  EXPECT_TRUE(ExecJs(web_contents->GetPrimaryMainFrame(), kCSSTitlebarRect));

  const std::string kRectListString =
      "var rect = [titlebarAreaXInt, titlebarAreaYInt, "
      "titlebarAreaWidthRectInt, "
      "titlebarAreaHeightRectInt];";

  base::ListValue initial_rect_list = helper()->GetXYWidthHeightListValue(
      helper()->GetBrowserView()->GetActiveWebContents(), kRectListString,
      "rect");

  const int initial_x_value = initial_rect_list[0].GetInt();
  const int initial_y_value = initial_rect_list[1].GetInt();
  const int initial_width_value = initial_rect_list[2].GetInt();
  const int initial_height_value = initial_rect_list[3].GetInt();

#if BUILDFLAG(IS_MAC)
  // Window controls are on the opposite side on Mac.
  EXPECT_NE(0, initial_x_value);
#else
  EXPECT_EQ(0, initial_x_value);
#endif
  EXPECT_EQ(0, initial_y_value);
  EXPECT_NE(0, initial_width_value);
  EXPECT_NE(0, initial_height_value);

  // Change bounds so new values get sent.
  gfx::Rect new_bounds = helper()->GetBrowserView()->GetLocalBounds();
  new_bounds.set_width(new_bounds.width() + 20);
  new_bounds.set_height(new_bounds.height() + 20);
  ResizeWindowBoundsAndWait(new_bounds);

  EXPECT_TRUE(ExecJs(web_contents->GetPrimaryMainFrame(), kCSSTitlebarRect));

  base::ListValue updated_rect_list = helper()->GetXYWidthHeightListValue(
      helper()->GetBrowserView()->GetActiveWebContents(), kRectListString,
      "rect");

  // Changing the window dimensions should only change the overlay width. The
  // overlay height should remain the same.
  EXPECT_EQ(initial_x_value, updated_rect_list[0].GetInt());
  EXPECT_EQ(initial_y_value, updated_rect_list[1].GetInt());
  EXPECT_NE(initial_width_value, updated_rect_list[2].GetInt());
  EXPECT_EQ(initial_height_value, updated_rect_list[3].GetInt());
}

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_WindowControlsOverlay,
                       CSSRectTestRTL) {
  base::test::ScopedRestoreICUDefaultLocale test_locale("ar");
  ASSERT_TRUE(base::i18n::IsRTL());
  InstallAndLaunchWebApp();
  ToggleWindowControlsOverlayAndWait();

  std::string kCSSTitlebarRect = GetCSSTitlebarRect();
  auto* web_contents = helper()->GetBrowserView()->GetActiveWebContents();
  EXPECT_TRUE(ExecJs(web_contents->GetPrimaryMainFrame(), kCSSTitlebarRect));

  const std::string kRectListString =
      "var rect = [titlebarAreaXInt, titlebarAreaYInt, "
      "titlebarAreaWidthRectInt, "
      "titlebarAreaHeightRectInt];";

  base::ListValue initial_rect_list = helper()->GetXYWidthHeightListValue(
      helper()->GetBrowserView()->GetActiveWebContents(), kRectListString,
      "rect");

  const int initial_x_value = initial_rect_list[0].GetInt();
  const int initial_y_value = initial_rect_list[1].GetInt();
  const int initial_width_value = initial_rect_list[2].GetInt();
  const int initial_height_value = initial_rect_list[3].GetInt();

  EXPECT_NE(0, initial_x_value);
  EXPECT_EQ(0, initial_y_value);
  EXPECT_NE(0, initial_width_value);
  EXPECT_NE(0, initial_height_value);

  // Change bounds so new values get sent.
  gfx::Rect new_bounds = helper()->GetBrowserView()->GetLocalBounds();
  new_bounds.set_width(new_bounds.width() + 15);
  new_bounds.set_height(new_bounds.height() + 15);
  ResizeWindowBoundsAndWait(new_bounds);

  EXPECT_TRUE(ExecJs(web_contents->GetPrimaryMainFrame(), kCSSTitlebarRect));

  base::ListValue updated_rect_list = helper()->GetXYWidthHeightListValue(
      helper()->GetBrowserView()->GetActiveWebContents(), kRectListString,
      "rect");

  // Changing the window dimensions should only change the overlay width. The
  // overlay height should remain the same.
  EXPECT_EQ(initial_x_value, updated_rect_list[0].GetInt());
  EXPECT_EQ(initial_y_value, updated_rect_list[1].GetInt());
  EXPECT_NE(initial_width_value, updated_rect_list[2].GetInt());
  EXPECT_EQ(initial_height_value, updated_rect_list[3].GetInt());
}

// TODO(crbug.com/40809857): Flaky. Also enable for unframed mode when
// fixed.
IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_WindowControlsOverlay,
                       DISABLED_WindowControlsOverlayDraggableRegions) {
  InstallAndLaunchWebApp();
  ToggleWindowControlsOverlayAndWait();
  helper()->TestDraggableRegions();
}

// Regression test for https://crbug.com/40914522.
IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_WindowControlsOverlay,
                       DraggableRegionsIgnoredForOwnedWidgets) {
  // TODO(https://crbug.com/329235190): In case accelerated widget is used for
  // bubble, the point within browser_view is still draggable and returns
  // `HTCAPTION`.
  if (views::test::IsOzoneBubblesUsingPlatformWidgets()) {
    GTEST_SKIP();
  }

  InstallAndLaunchFullyDraggableWebApp();
  ToggleWindowControlsOverlayAndWait();

  BrowserView* browser_view = helper()->GetBrowserView();
  views::FrameView* frame_view =
      browser_view->GetWidget()->non_client_view()->frame_view();

  // A widget owned by BrowserView is triggered to ensure that a click inside
  // the widget overlaying a draggable region correctly returns `HTCLIENT` and
  // not `HTCAPTION`. The widget ownership varies between platforms so using
  // different widgets based on platform.

#if BUILDFLAG(IS_WIN)
  views::NamedWidgetShownWaiter widget_waiter(
      views::test::AnyWidgetTestPasskey{}, "FindBarHost");
  // Press Ctrl+F to open find bar.
  input::NativeWebKeyboardEvent event(
      blink::WebKeyboardEvent::Type::kRawKeyDown,
      blink::WebInputEvent::kControlKey,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  event.windows_key_code = ui::VKEY_F;
  event.skip_if_unhandled = false;
  browser_view->GetActiveWebContents()
      ->GetPrimaryMainFrame()
      ->GetRenderViewHost()
      ->GetWidget()
      ->ForwardKeyboardEvent(event);
#else
  views::NamedWidgetShownWaiter widget_waiter(
      views::test::AnyWidgetTestPasskey{}, "PermissionPromptBubbleBaseView");
  content::ExecuteScriptAsyncWithoutUserGesture(
      browser_view->GetActiveWebContents(),
      "navigator.geolocation.getCurrentPosition(() => {});");
#endif  // BUILDFLAG(IS_WIN)

  views::Widget* widget = widget_waiter.WaitIfNeededAndGet();
  ASSERT_TRUE(base::test::RunUntil([&]() { return widget->IsVisible(); }));

  // A point inside the widget is not draggable and returns `HTCLIENT` and not
  // e.g. `HTCAPTION`.
  auto widget_in_screen_bounds = widget->GetWindowBoundsInScreen();
  gfx::Point point_in_widget = widget_in_screen_bounds.CenterPoint();
  views::View::ConvertPointToTarget(
      browser_view, browser_view->GetContentsView(), &point_in_widget);
  EXPECT_TRUE(web_app::AppBrowserController::From(browser_view->browser())
                  ->draggable_region()
                  .has_value());
  EXPECT_TRUE(browser_view->ShouldDescendIntoChildForEventHandling(
      browser_view->GetWidget()->GetNativeView(), point_in_widget));
  EXPECT_EQ(frame_view->NonClientHitTest(point_in_widget), HTCLIENT);

  // A point inside a draggable region (but outside the widget) is draggable
  // and returns `HTCAPTION` as expected. This is to make sure having the widget
  // open doesn't interfere with the way the draggable regions work beyond the
  // area of the widget.
  gfx::Point point_below_widget =
      gfx::Point(widget_in_screen_bounds.bottom_center().x(),
                 widget_in_screen_bounds.bottom_center().y() + 5);
  EXPECT_FALSE(browser_view->ShouldDescendIntoChildForEventHandling(
      browser_view->GetWidget()->GetNativeView(), point_below_widget));
  EXPECT_EQ(frame_view->NonClientHitTest(point_below_widget), HTCAPTION);
}

// Similar to DraggableRegionsIgnoredForOwnedWidgets above, but exercises the
// case where the active contents view does not start at the BrowserView
// origin (for example when left insets are created by side-docked DevTools,
// or top insets are created by toolbars, infobars, or the find bar). The
// owned-widget hit test in ShouldDescendIntoChildForEventHandling must use
// BrowserView coordinates so that clicks on owned widgets are still routed into
// them.
IN_PROC_BROWSER_TEST_F(
    WebAppFrameToolbarBrowserTest_WindowControlsOverlay,
    DraggableRegionsIgnoredForOwnedWidgetsWithContentsOffset) {
  if (views::test::IsOzoneBubblesUsingPlatformWidgets()) {
    GTEST_SKIP();
  }
  InstallAndLaunchFullyDraggableWebApp();
  ToggleWindowControlsOverlayAndWait();
  BrowserView* browser_view = helper()->GetBrowserView();
  auto* app_controller =
      web_app::AppBrowserController::From(browser_view->browser());
  ASSERT_TRUE(app_controller->draggable_region().has_value());

  // Ensure the window is large enough to host both an offset contents view and
  // an overlapping owned widget.
  browser_view->GetWidget()->SetBounds(gfx::Rect(0, 0, 800, 600));
  views::test::RunScheduledLayout(browser_view);

  // Give the active contents view a non-zero origin (X and Y offset) within
  // the BrowserView, matching what happens when DevTools is docked on the left
  // and UI elements like toolbars or infobars create top insets.
  constexpr int kContentsTopInset = 150;
  constexpr int kContentsLeftInset = 100;
  const gfx::Size container_size =
      browser_view->GetActiveContentsContainerView()->size();
  ASSERT_GT(container_size.height(), kContentsTopInset);
  ASSERT_GT(container_size.width(), kContentsLeftInset);
  browser_view->GetActiveContentsContainerView()->SetContentsResizingStrategy(
      DevToolsContentsResizingStrategy(
          devtools::DockSide::kLeft,
          gfx::Rect(kContentsLeftInset, kContentsTopInset,
                    container_size.width() - kContentsLeftInset,
                    container_size.height() - kContentsTopInset)));
  views::test::RunScheduledLayout(browser_view);
  gfx::Point contents_origin_in_browser_view;
  views::View::ConvertPointToTarget(browser_view->GetContentsView(),
                                    browser_view,
                                    &contents_origin_in_browser_view);
  ASSERT_GT(contents_origin_in_browser_view.x(), 0);
  ASSERT_GT(contents_origin_in_browser_view.y(), 0);

  // Extend the renderer-supplied draggable region so it covers any point that
  // can map into the (now offset) contents view, ensuring the owned-widget
  // branch of ShouldDescendIntoChildForEventHandling is exercised below.
  std::vector<blink::mojom::DraggableRegionPtr> regions;
  regions.push_back(blink::mojom::DraggableRegion::New(
      gfx::Rect(-5000, -5000, 10000, 10000), /*draggable=*/true));
  app_controller->DraggableRegionsChanged(regions,
                                          browser_view->GetActiveWebContents());

  // Show a child widget owned by the browser widget, positioned just below the
  // top of the BrowserView (above the offset contents view), standing in for a
  // permission prompt or similar bubble.
  views::Widget::InitParams params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_POPUP);
  params.parent = browser_view->GetWidgetForAnchoring()->GetNativeView();
  gfx::Rect widget_in_screen_bounds(0, 5, 200, 100);
  views::View::ConvertRectToScreen(browser_view, &widget_in_screen_bounds);
  params.bounds = widget_in_screen_bounds;
  views::UniqueWidgetPtr owned_widget =
      std::make_unique<views::Widget>(std::move(params));
  owned_widget->Show();
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return owned_widget->IsVisible(); }));
  widget_in_screen_bounds = owned_widget->GetWindowBoundsInScreen();

  // Pick a point near the top-left of the owned widget so that any incorrect
  // vertical or horizontal offset applied during the owned-widget hit test
  // would move the tested point outside the widget bounds.
  const gfx::Point click_in_screen(widget_in_screen_bounds.x() + 5,
                                   widget_in_screen_bounds.y() + 5);
  ASSERT_TRUE(widget_in_screen_bounds.Contains(click_in_screen));
  gfx::Point click_in_browser_view = click_in_screen;
  views::View::ConvertPointFromScreen(browser_view, &click_in_browser_view);
  ASSERT_TRUE(
      browser_view->WidgetOwnedByAnchorContainsPoint(click_in_browser_view));

  // ShouldDescendIntoChildForEventHandling receives the point in the widget
  // root view's coordinate space.
  gfx::Point click_in_root_view = click_in_screen;
  views::View::ConvertPointFromScreen(browser_view->GetWidget()->GetRootView(),
                                      &click_in_root_view);
  EXPECT_TRUE(browser_view->ShouldDescendIntoChildForEventHandling(
      browser_view->GetWidget()->GetNativeView(), click_in_root_view));
}

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_WindowControlsOverlay,
                       ToggleWindowControlsOverlay) {
  InstallAndLaunchWebApp();

  // Make sure the app launches in standalone mode by default.
  EXPECT_FALSE(helper()->GetBrowserView()->IsWindowControlsOverlayEnabled());
  EXPECT_TRUE(helper()->GetBrowserView()->AppUsesWindowControlsOverlay());

  // Toggle WCO on, and verify that the UI updates accordingly.
  ToggleWindowControlsOverlayAndWait();
  EXPECT_TRUE(helper()->GetBrowserView()->IsWindowControlsOverlayEnabled());
  EXPECT_TRUE(helper()->GetBrowserView()->AppUsesWindowControlsOverlay());

  // Toggle WCO off, and verify that the app returns to 'standalone' mode.
  ToggleWindowControlsOverlayAndWait();
  EXPECT_FALSE(helper()->GetBrowserView()->IsWindowControlsOverlayEnabled());
  EXPECT_TRUE(helper()->GetBrowserView()->AppUsesWindowControlsOverlay());
}

// ChromeOS (immersive) and macOS (https://crbug.com/41431787) disable WCO in
// fullscreen.
#if !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_MAC)
IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_WindowControlsOverlay,
                       EnabledAndClickableInFullscreen) {
  InstallAndLaunchWebApp();

  // Toggle WCO on.
  ToggleWindowControlsOverlayAndWait();
  BrowserView* const browser_view = helper()->GetBrowserView();
  EXPECT_TRUE(browser_view->IsWindowControlsOverlayEnabled());

  // Enter fullscreen.
  ui_test_utils::FullscreenWaiter waiter(
      browser_view->browser(),
      {.browser_fullscreen = true, .tab_fullscreen = false});
  chrome::ToggleFullscreenMode(browser_view->browser(),
                               /*user_initiated=*/false);
  waiter.Wait();
  ASSERT_TRUE(browser_view->IsFullscreen());

  // WCO stays enabled in fullscreen.
  EXPECT_TRUE(browser_view->IsWindowControlsOverlayEnabled());

#if BUILDFLAG(IS_WIN)
  // The top-right overlay area must not hit-test as caption, which would
  // swallow clicks meant for app UI (https://crbug.com/518849412).
  gfx::Point top_right(browser_view->width() - 1, 0);
  views::View::ConvertPointToTarget(browser_view, browser_view->parent(),
                                    &top_right);
  EXPECT_NE(browser_view->NonClientHitTest(top_right), HTCAPTION);
#endif  // BUILDFLAG(IS_WIN)

  // Exiting fullscreen keeps WCO enabled.
  ui_test_utils::FullscreenWaiter exit_waiter(
      browser_view->browser(),
      {.browser_fullscreen = false, .tab_fullscreen = false});
  chrome::ToggleFullscreenMode(browser_view->browser(),
                               /*user_initiated=*/false);
  exit_waiter.Wait();
  ASSERT_FALSE(browser_view->IsFullscreen());
  EXPECT_TRUE(browser_view->IsWindowControlsOverlayEnabled());
}
#endif  // !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_MAC)

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_WindowControlsOverlay,
                       OpenInChrome) {
  InstallAndLaunchWebApp();

  // Toggle overlay on, and validate JS API reflects the expected values.
  ToggleWindowControlsOverlayAndWait();

  // Validate non-empty bounds are being sent.
  EXPECT_TRUE(GetWindowControlOverlayVisibility());

  chrome::ExecuteCommand(helper()->GetBrowserView()->browser(),
                         IDC_OPEN_IN_CHROME);

  // Validate bounds are cleared.
  EXPECT_EQ(false, EvalJs(browser()->GetTabStripModel()->GetActiveWebContents(),
                          "window.navigator.windowControlsOverlay.visible"));
}

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_WindowControlsOverlay,
                       HideToggleButtonWhenCCTIsVisible) {
  InstallAndLaunchWebApp();
  EXPECT_TRUE(helper()->GetBrowserView()->AppUsesWindowControlsOverlay());

  WebAppToolbarButtonContainer* toolbar_button_container =
      helper()->GetWebAppFrameToolbar()->get_right_container_for_testing();

  // Start with app in standalone mode.
  EXPECT_FALSE(helper()->GetBrowserView()->IsWindowControlsOverlayEnabled());
  // Ensure the CCT is hidden before running checks.
  helper()->GetBrowserView()->UpdateCustomTabBarVisibility(/*visible*/ false,
                                                           /*animate*/ false);

  // Verify that the WCO toggle button shows when app is in standalone mode.
  EXPECT_TRUE(toolbar_button_container->window_controls_overlay_toggle_button()
                  ->GetVisible());

  // Show CCT and verify the toggle button hides.
  helper()->GetBrowserView()->UpdateCustomTabBarVisibility(/*visible*/ true,
                                                           /*animate*/ false);
  EXPECT_FALSE(toolbar_button_container->window_controls_overlay_toggle_button()
                   ->GetVisible());

  // Hide CCT and enable window controls overlay.
  helper()->GetBrowserView()->UpdateCustomTabBarVisibility(/*visible*/ false,
                                                           /*animate*/ false);
  ToggleWindowControlsOverlayAndWait();

  // Verify that the app entered window controls overlay mode.
  EXPECT_TRUE(helper()->GetBrowserView()->IsWindowControlsOverlayEnabled());

  // Verify that the WCO toggle button shows when app is in WCO mode.
  EXPECT_TRUE(toolbar_button_container->window_controls_overlay_toggle_button()
                  ->GetVisible());

  // Show CCT and verify the toggle button hides.
  helper()->GetBrowserView()->UpdateCustomTabBarVisibility(/*visible*/ true,
                                                           /*animate*/ false);
  EXPECT_FALSE(toolbar_button_container->window_controls_overlay_toggle_button()
                   ->GetVisible());
}

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_WindowControlsOverlay,
                       HideToggleButtonWhenInfoBarIsVisible) {
  InstallAndLaunchWebApp();

  BrowserView* browser_view = helper()->GetBrowserView();
  WebAppToolbarButtonContainer* toolbar_button_container =
      helper()->GetWebAppFrameToolbar()->get_right_container_for_testing();

  // Start with app in Window Controls Overlay (WCO) mode and verify that the
  // toggle button is visible.
  ToggleWindowControlsOverlayAndWait();
  EXPECT_TRUE(browser_view->IsWindowControlsOverlayEnabled());
  EXPECT_TRUE(toolbar_button_container->window_controls_overlay_toggle_button()
                  ->GetVisible());

  // Show InfoBar and verify the toggle button hides.
  ShowInfoBarAndWait();
  EXPECT_FALSE(toolbar_button_container->window_controls_overlay_toggle_button()
                   ->GetVisible());
  EXPECT_FALSE(browser_view->IsWindowControlsOverlayEnabled());
}

// Regression test for https://crbug.com/40784780.
IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_WindowControlsOverlay,
                       OpenWithOverlayEnabled) {
  webapps::AppId app_id = InstallAndLaunchWebApp();
  base::test::TestFuture<void> future;
  auto* app_controller = web_app::AppBrowserController::From(
      helper()->GetBrowserView()->browser());
  app_controller->ToggleWindowControlsOverlayEnabled(future.GetCallback());
  EXPECT_TRUE(future.Wait());
  web_app::LaunchWebAppBrowserAndWait(browser()->GetProfile(), app_id);
  // If there's no crash, the test has passed.
}

// Extensions in  ChromeOS are not in the titlebar.
#if !BUILDFLAG(IS_CHROMEOS)
// Regression test for https://crbug.com/40857235.
IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_WindowControlsOverlay,
                       ExtensionsIconVisibility) {
  webapps::AppId app_id = InstallAndLaunchWebApp();
  ToggleWindowControlsOverlayAndWait();

  // There should be no visible Extensions icon.
  WebAppToolbarButtonContainer* toolbar_button_container =
      helper()->GetWebAppFrameToolbar()->get_right_container_for_testing();
  EXPECT_FALSE(toolbar_button_container->extensions_container()->GetVisible());

  LoadTestPopUpExtension(browser()->GetProfile());

  EXPECT_TRUE(toolbar_button_container->extensions_container()->GetVisible());

  // Shut down the browser with window controls overlay toggled on so for next
  // launch it stays toggled on.
  CloseBrowserSynchronously(helper()->app_browser());

  BrowserWindowInterface* app_browser =
      web_app::LaunchWebAppBrowserAndWait(browser()->GetProfile(), app_id);

  BrowserView* browser_view =
      BrowserView::GetBrowserViewForBrowser(app_browser);
  auto* web_app_frame_toolbar =
      browser_view->web_app_frame_toolbar_for_testing();

  // There should be a visible Extensions icon.
  EXPECT_TRUE(web_app_frame_toolbar->get_right_container_for_testing()
                  ->extensions_container()
                  ->GetVisible());
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

#if !BUILDFLAG(IS_CHROMEOS)
// Test that a download by a web app browser only shows the download UI in that
// app's window.
IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_WindowControlsOverlay,
                       DownloadIconVisibilityForAppDownload) {
  InstallAndLaunchWebApp();
  ToggleWindowControlsOverlayAndWait();

  BrowserWindowInterface* non_app_browser = CreateBrowser(profile());

  // There should be no visible Downloads icon prior to the download, in either
  // the app browser or the non-app browser.
  WebAppToolbarButtonContainer* toolbar_button_container =
      helper()->GetWebAppFrameToolbar()->get_right_container_for_testing();
  EXPECT_EQ(toolbar_button_container->GetDownloadButton(), nullptr);
  EXPECT_FALSE(BrowserWindow::FromBrowser(non_app_browser)
                   ->GetDownloadBubbleUIController()
                   ->GetDownloadDisplayController()
                   ->download_display_for_testing()
                   ->IsShowing());

  // Download a file in the app browser.
  ui_test_utils::DownloadURL(
      helper()->app_browser(),
      chrome_test_utils::GetTestUrl(
          base::FilePath().AppendASCII("downloads"),
          base::FilePath().AppendASCII("a_zip_file.zip")));
  PinnedActionTestAccessor::WaitForAnimation(helper()->app_browser());

  // The download button is visible in the app browser.
  EXPECT_TRUE(toolbar_button_container->GetDownloadButton()->GetVisible());

  // The download button is not visible in the non-app browser.
  EXPECT_FALSE(BrowserWindow::FromBrowser(non_app_browser)
                   ->GetDownloadBubbleUIController()
                   ->GetDownloadDisplayController()
                   ->download_display_for_testing()
                   ->IsShowing());
}

// Test that a download by a regular browser does not show the download UI in an
// app's window.
IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_WindowControlsOverlay,
                       DownloadIconVisibilityForRegularDownload) {
  InstallAndLaunchWebApp();
  ToggleWindowControlsOverlayAndWait();

  BrowserWindowInterface* non_app_browser = CreateBrowser(profile());

  // There should be no visible Downloads icon prior to the download, in either
  // the app browser or the non-app browser.
  WebAppToolbarButtonContainer* toolbar_button_container =
      helper()->GetWebAppFrameToolbar()->get_right_container_for_testing();
  EXPECT_EQ(toolbar_button_container->GetDownloadButton(), nullptr);
  EXPECT_FALSE(BrowserWindow::FromBrowser(non_app_browser)
                   ->GetDownloadBubbleUIController()
                   ->GetDownloadDisplayController()
                   ->download_display_for_testing()
                   ->IsShowing());

  // Download a file in the regular browser.
  ui_test_utils::DownloadURL(
      non_app_browser, chrome_test_utils::GetTestUrl(
                           base::FilePath().AppendASCII("downloads"),
                           base::FilePath().AppendASCII("a_zip_file.zip")));

  // The download button is not visible in the app browser.
  EXPECT_EQ(toolbar_button_container->GetDownloadButton(), nullptr);

  // The download button is visible in the non-app browser.
  EXPECT_TRUE(BrowserWindow::FromBrowser(non_app_browser)
                  ->GetDownloadBubbleUIController()
                  ->GetDownloadDisplayController()
                  ->download_display_for_testing()
                  ->IsShowing());
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_WindowControlsOverlay,
                       DisplayModeMediaCSS) {
  InstallAndLaunchWebApp();
  auto* web_contents = helper()->GetBrowserView()->GetActiveWebContents();

  std::string get_background_color = R"(
    window.getComputedStyle(document.body, null)
      .getPropertyValue('background-color');
  )";
  std::string match_media_standalone =
      "window.matchMedia('(display-mode: standalone)').matches;";
  std::string match_media_wco =
      "window.matchMedia('(display-mode: window-controls-overlay)').matches;";
  std::string blue = "rgb(0, 0, 255)";
  std::string red = "rgb(255, 0, 0)";

  // Initially launches with WCO off. Validate the display-mode matches with the
  // default value "standalone" and the default background-color.
  EXPECT_FALSE(GetWindowControlOverlayVisibility());
  ASSERT_TRUE(EvalJs(web_contents, match_media_standalone).ExtractBool());
  ASSERT_EQ(blue, EvalJs(web_contents, get_background_color));

  // Toggle WCO on, and validate the display-mode matches with
  // "window-controls-overlay" and updates the background-color.
  ToggleWindowControlsOverlayAndWait();
  EXPECT_TRUE(GetWindowControlOverlayVisibility());
  ASSERT_TRUE(EvalJs(web_contents, match_media_wco).ExtractBool());
  ASSERT_EQ(red, EvalJs(web_contents, get_background_color));

  // Toggle WCO back off and ensure it updates to be the same as in the
  // beginning.
  ToggleWindowControlsOverlayAndWait();
  EXPECT_FALSE(GetWindowControlOverlayVisibility());
  ASSERT_TRUE(EvalJs(web_contents, match_media_standalone).ExtractBool());
  ASSERT_EQ(blue, EvalJs(web_contents, get_background_color));
}

// Verifies that draggable and non draggable regions defined by the app-region
// CSS property are collected.
IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_WindowControlsOverlay,
                       DraggableRegionsEnabled) {
  InstallAndLaunchWebApp();
  ToggleWindowControlsOverlayAndWait();

  std::optional<SkRegion> draggable_region =
      web_app::AppBrowserController::From(helper()->app_browser())
          ->draggable_region();

  EXPECT_TRUE(draggable_region.has_value());
  EXPECT_FALSE(draggable_region.value().isEmpty());
}

// Regression test for https://crbug.com/41489813.
IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_WindowControlsOverlay,
                       DragAfterNavigation) {
  InstallAndLaunchWebApp();
  ToggleWindowControlsOverlayAndWait();

  // Navigates to the another draggable page within the app.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      helper()->app_browser(),
      LoadWholeAppIsDraggableTestPageWithDataAndGetURL()));
  content::WaitForLoadStop(helper()->GetBrowserView()->GetActiveWebContents());

  std::optional<SkRegion> draggable_region =
      web_app::AppBrowserController::From(helper()->app_browser())
          ->draggable_region();

  EXPECT_TRUE(draggable_region.has_value());
  EXPECT_FALSE(draggable_region.value().isEmpty());
}

// Test that WCO state persists across multiple app windows and that each
// window maintains independent per-window state.
IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_WindowControlsOverlay,
                       WCOStatePersistsAcrossWindows) {
  // Install and launch the web app, verify WCO is disabled by default.
  webapps::AppId app_id = InstallAndLaunchWebApp();
  web_app::AppBrowserController* app_controller_window1 =
      web_app::AppBrowserController::From(helper()->app_browser());
  EXPECT_FALSE(app_controller_window1->IsWindowControlsOverlayEnabled());

  ToggleWindowControlsOverlayAndWait();
  EXPECT_TRUE(app_controller_window1->IsWindowControlsOverlayEnabled());

  // Launch new window of same app and verify that WCO is enabled at launch
  BrowserView* browser_view_window2 = BrowserView::GetBrowserViewForBrowser(
      web_app::LaunchWebAppBrowserAndWait(browser()->GetProfile(), app_id));
  web_app::AppBrowserController* app_controller_window2 =
      web_app::AppBrowserController::From(browser_view_window2->browser());
  EXPECT_TRUE(app_controller_window2->IsWindowControlsOverlayEnabled());

  // Verify window 1 still has WCO enabled (independent per-window state).
  EXPECT_TRUE(app_controller_window1->IsWindowControlsOverlayEnabled());

  ToggleWindowControlsOverlayAndWaitHelper(
      browser_view_window2->GetActiveWebContents(), browser_view_window2);
  EXPECT_FALSE(app_controller_window2->IsWindowControlsOverlayEnabled());

  // Verify window 1 still has WCO enabled (independent per-window state).
  EXPECT_TRUE(app_controller_window1->IsWindowControlsOverlayEnabled());
}

// Tests for the kDesktopPWAsWindowControlsOverlayWithNoToggle feature. With the
// feature enabled, WCO is auto-enabled at launch for any PWA whose manifest
// declares support and the toggle button is not created.
// Conditions like custom tab bar, infobar, immersive mode, and Mac fullscreen
// still disable WCO while the toggle remains absent.
class WebAppFrameToolbarBrowserTest_WindowControlsOverlayNoToggle
    : public WebAppFrameToolbarBrowserTest_WindowControlsOverlay {
 private:
  base::test::ScopedFeatureList no_toggle_feature_list_{
      features::kDesktopPWAsWindowControlsOverlayWithNoToggle};
};

// Verifies that launching a PWA whose manifest declares WCO support
// auto-enables WCO and does not create the toggle button.
IN_PROC_BROWSER_TEST_F(
    WebAppFrameToolbarBrowserTest_WindowControlsOverlayNoToggle,
    AutoEnabledAtLaunchAndNoToggleButton) {
  InstallAndLaunchWebApp();

  BrowserView* browser_view = helper()->GetBrowserView();
  EXPECT_TRUE(browser_view->AppUsesWindowControlsOverlay());
  EXPECT_TRUE(browser_view->IsWindowControlsOverlayEnabled());

  // The toggle button should not have been created.
  WebAppToolbarButtonContainer* toolbar_button_container =
      helper()->GetWebAppFrameToolbar()->get_right_container_for_testing();
  EXPECT_EQ(nullptr,
            toolbar_button_container->window_controls_overlay_toggle_button());
}

// Verifies WCO is automatically disabled when the custom tab bar (CCT) is
// shown, and re-enabled when CCT is hidden.
IN_PROC_BROWSER_TEST_F(
    WebAppFrameToolbarBrowserTest_WindowControlsOverlayNoToggle,
    WCODisabledWhenCCTIsVisible) {
  InstallAndLaunchWebApp();

  BrowserView* browser_view = helper()->GetBrowserView();
  EXPECT_TRUE(browser_view->IsWindowControlsOverlayEnabled());

  // Show CCT; WCO must be disabled.
  browser_view->UpdateCustomTabBarVisibility(/*visible=*/true,
                                             /*animate=*/false);
  EXPECT_FALSE(browser_view->IsWindowControlsOverlayEnabled());

  // Hide CCT; WCO must be re-enabled automatically.
  browser_view->UpdateCustomTabBarVisibility(/*visible=*/false,
                                             /*animate=*/false);
  EXPECT_TRUE(browser_view->IsWindowControlsOverlayEnabled());

  // The toggle button must still not exist.
  WebAppToolbarButtonContainer* toolbar_button_container =
      helper()->GetWebAppFrameToolbar()->get_right_container_for_testing();
  EXPECT_EQ(nullptr,
            toolbar_button_container->window_controls_overlay_toggle_button());
}

// Verifies WCO is automatically disabled when an infobar is shown.
IN_PROC_BROWSER_TEST_F(
    WebAppFrameToolbarBrowserTest_WindowControlsOverlayNoToggle,
    WCODisabledWhenInfoBarIsVisible) {
  InstallAndLaunchWebApp();

  BrowserView* browser_view = helper()->GetBrowserView();
  EXPECT_TRUE(browser_view->IsWindowControlsOverlayEnabled());

  ShowInfoBarAndWait();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !browser_view->IsWindowControlsOverlayEnabled(); }));

  // The toggle button must still not exist.
  WebAppToolbarButtonContainer* toolbar_button_container =
      helper()->GetWebAppFrameToolbar()->get_right_container_for_testing();
  EXPECT_EQ(nullptr,
            toolbar_button_container->window_controls_overlay_toggle_button());
}

#if BUILDFLAG(IS_MAC)
// On macOS the fullscreen menu/title bar is hosted in a separate NSView that
// slides over the WebContents, making the WCO area unreachable. Verify that
// entering browser fullscreen disables WCO and exiting re-enables it.
IN_PROC_BROWSER_TEST_F(
    WebAppFrameToolbarBrowserTest_WindowControlsOverlayNoToggle,
    WCODisabledInMacFullscreen) {
  ui::test::ScopedFakeNSWindowFullscreen fake_fullscreen;
  InstallAndLaunchWebApp();

  BrowserView* browser_view = helper()->GetBrowserView();
  ASSERT_TRUE(browser_view->IsWindowControlsOverlayEnabled());
  ASSERT_FALSE(browser_view->IsFullscreen());

  ui_test_utils::ToggleFullscreenModeAndWait(helper()->app_browser());
  EXPECT_TRUE(browser_view->IsFullscreen());
  EXPECT_FALSE(browser_view->IsWindowControlsOverlayEnabled());

  ui_test_utils::ToggleFullscreenModeAndWait(helper()->app_browser());
  EXPECT_FALSE(browser_view->IsFullscreen());
  EXPECT_TRUE(browser_view->IsWindowControlsOverlayEnabled());

  // The toggle button must still not exist.
  WebAppToolbarButtonContainer* toolbar_button_container =
      helper()->GetWebAppFrameToolbar()->get_right_container_for_testing();
  EXPECT_EQ(nullptr,
            toolbar_button_container->window_controls_overlay_toggle_button());
}
#endif  // BUILDFLAG(IS_MAC)

// Verifies the windowControlsOverlay JS API reports the expected visibility
// and bounds when WCO is auto-enabled at launch.
IN_PROC_BROWSER_TEST_F(
    WebAppFrameToolbarBrowserTest_WindowControlsOverlayNoToggle,
    WindowControlsOverlay) {
  InstallAndLaunchWebApp();
  ASSERT_TRUE(helper()->GetBrowserView()->IsWindowControlsOverlayEnabled());

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !GetWindowControlOverlayBoundingClientRect().IsEmpty();
  }));

  EXPECT_TRUE(GetWindowControlOverlayVisibility());

  gfx::Rect bounds = GetWindowControlOverlayBoundingClientRect();
#if BUILDFLAG(IS_MAC)
  EXPECT_NE(0, bounds.x());
  EXPECT_EQ(0, bounds.y());
#else
  EXPECT_EQ(gfx::Point(), bounds.origin());
#endif
  EXPECT_FALSE(bounds.IsEmpty());
}

// Verifies the geometrychange event fires and reports correct bounds when
// the window is resized while WCO is auto-enabled.
IN_PROC_BROWSER_TEST_F(
    WebAppFrameToolbarBrowserTest_WindowControlsOverlayNoToggle,
    GeometryChangeEvent) {
  InstallAndLaunchWebApp();
  ASSERT_TRUE(helper()->GetBrowserView()->IsWindowControlsOverlayEnabled());

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !GetWindowControlOverlayBoundingClientRect().IsEmpty();
  }));

  const gfx::Rect initial_js_overlay_bounds =
      GetWindowControlOverlayBoundingClientRect();
  gfx::Rect new_bounds = helper()->GetBrowserView()->GetLocalBounds();
  new_bounds.set_width(new_bounds.width() - 1);
  ResizeWindowBoundsAndWait(new_bounds);

  const gfx::Rect resized_js_overlay_bounds =
      GetWindowControlOverlayBoundingClientRect();
  const gfx::Rect resized_js_overlay_event_bounds =
      GetWindowControlOverlayBoundingClientRectFromEvent();
  EXPECT_GE(EvalJs(helper()->GetBrowserView()->GetActiveWebContents(),
                   "geometrychangeCount")
                .ExtractInt(),
            1);
  EXPECT_TRUE(GetWindowControlOverlayVisibility());
  EXPECT_TRUE(GetWindowControlOverlayVisibilityFromEvent());
  EXPECT_EQ(resized_js_overlay_bounds, resized_js_overlay_event_bounds);
  EXPECT_EQ(initial_js_overlay_bounds.origin(),
            resized_js_overlay_bounds.origin());
  EXPECT_NE(initial_js_overlay_bounds.width(),
            resized_js_overlay_bounds.width());
  EXPECT_EQ(initial_js_overlay_bounds.height(),
            resized_js_overlay_bounds.height());
}

IN_PROC_BROWSER_TEST_F(
    WebAppFrameToolbarBrowserTest_WindowControlsOverlayNoToggle,
    OpenInChrome) {
  InstallAndLaunchWebApp();
  ASSERT_TRUE(helper()->GetBrowserView()->IsWindowControlsOverlayEnabled());

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !GetWindowControlOverlayBoundingClientRect().IsEmpty();
  }));

  ASSERT_TRUE(GetWindowControlOverlayVisibility());

  chrome::ExecuteCommand(helper()->GetBrowserView()->browser(),
                         IDC_OPEN_IN_CHROME);

  // The page now lives in a regular Chrome tab; WCO must not be visible.
  EXPECT_EQ(false, EvalJs(browser()->GetTabStripModel()->GetActiveWebContents(),
                          "window.navigator.windowControlsOverlay.visible"));
}

// Verifies that the media query matches and the corresponding CSS is applied at
// launch. Adapted from
// WebAppFrameToolbarBrowserTest_WindowControlsOverlay.DisplayModeMediaCSS.
IN_PROC_BROWSER_TEST_F(
    WebAppFrameToolbarBrowserTest_WindowControlsOverlayNoToggle,
    DisplayModeMediaCSS) {
  InstallAndLaunchWebApp();
  ASSERT_TRUE(helper()->GetBrowserView()->IsWindowControlsOverlayEnabled());

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !GetWindowControlOverlayBoundingClientRect().IsEmpty();
  }));

  auto* web_contents = helper()->GetBrowserView()->GetActiveWebContents();

  std::string get_background_color = R"(
    window.getComputedStyle(document.body, null)
      .getPropertyValue('background-color');
  )";
  std::string match_media_wco =
      "window.matchMedia('(display-mode: window-controls-overlay)').matches;";
  std::string red = "rgb(255, 0, 0)";

  EXPECT_TRUE(GetWindowControlOverlayVisibility());
  EXPECT_TRUE(EvalJs(web_contents, match_media_wco).ExtractBool());
  EXPECT_EQ(red, EvalJs(web_contents, get_background_color));
}

namespace web_app::integration_tests {
namespace {

class WebAppIntegration_WindowControlsOverlayNoToggle
    : public WebAppIntegrationTest {
 private:
  base::test::ScopedFeatureList no_toggle_feature_list_{
      features::kDesktopPWAsWindowControlsOverlayWithNoToggle};
};

IN_PROC_BROWSER_TEST_F(WebAppIntegration_WindowControlsOverlayNoToggle,
                       WindowControlsOverlayEnabledByDefaultWithoutToggle) {
  helper_.InstallMenuOption(Site::kWco);
  helper_.CheckWindowCreated();
  helper_.CheckWindowControlsOverlayToggle(Site::kWco, IsShown::kNotShown);
  helper_.CheckWindowControlsOverlay(Site::kWco, IsOn::kOn);
}

IN_PROC_BROWSER_TEST_F(WebAppIntegration_WindowControlsOverlayNoToggle,
                       WindowControlsOverlayNotEnabledWithoutWCOManifest) {
  helper_.InstallMenuOption(Site::kStandalone);
  helper_.CheckWindowCreated();
  helper_.CheckWindowControlsOverlayToggle(Site::kStandalone,
                                           IsShown::kNotShown);
  helper_.CheckWindowControlsOverlay(Site::kStandalone, IsOn::kOff);
}

IN_PROC_BROWSER_TEST_F(
    WebAppIntegration_WindowControlsOverlayNoToggle,
    ManifestUpdateDisplayOverrideWindowControlsOverlayNoToggle) {
  helper_.InstallMenuOption(Site::kStandalone);
  helper_.CheckWindowCreated();
  helper_.CheckWindowControlsOverlayToggle(Site::kStandalone,
                                           IsShown::kNotShown);
  helper_.CheckWindowControlsOverlay(Site::kStandalone, IsOn::kOff);
  helper_.ManifestUpdateDisplay(Site::kStandalone, Display::kWco);
  helper_.LaunchFromChromeApps(Site::kStandalone);
  helper_.CheckWindowCreated();
  helper_.CheckWindowControlsOverlayToggle(Site::kStandalone,
                                           IsShown::kNotShown);
  helper_.CheckWindowControlsOverlay(Site::kStandalone, IsOn::kOn);
}

IN_PROC_BROWSER_TEST_F(WebAppIntegration_WindowControlsOverlayNoToggle,
                       WindowControlsOverlayPreservedAcrossLaunchesNoToggle) {
  helper_.InstallMenuOption(Site::kWco);
  helper_.CheckWindowCreated();
  helper_.CheckWindowControlsOverlayToggle(Site::kWco, IsShown::kNotShown);
  helper_.CheckWindowControlsOverlay(Site::kWco, IsOn::kOn);
  helper_.ClosePwa();
  helper_.LaunchFromChromeApps(Site::kWco);
  helper_.CheckWindowControlsOverlayToggle(Site::kWco, IsShown::kNotShown);
  helper_.CheckWindowControlsOverlay(Site::kWco, IsOn::kOn);
}

IN_PROC_BROWSER_TEST_F(
    WebAppIntegration_WindowControlsOverlayNoToggle,
    ManifestUpdateDisplayOverrideRemoveWindowControlsOverlayNoToggle) {
  helper_.InstallMenuOption(Site::kWco);
  helper_.CheckWindowCreated();
  helper_.CheckWindowControlsOverlayToggle(Site::kWco, IsShown::kNotShown);
  helper_.CheckWindowControlsOverlay(Site::kWco, IsOn::kOn);
  helper_.ManifestUpdateDisplay(Site::kWco, Display::kStandalone);
  helper_.LaunchFromChromeApps(Site::kWco);
  helper_.CheckWindowCreated();
  helper_.CheckWindowControlsOverlayToggle(Site::kWco, IsShown::kNotShown);
  helper_.CheckWindowControlsOverlay(Site::kWco, IsOn::kOff);
}

IN_PROC_BROWSER_TEST_F(
    WebAppIntegration_WindowControlsOverlayNoToggle,
    PolicyInstalledWindowControlsOverlayAutoEnabledNoToggle) {
  helper_.InstallPolicyApp(Site::kWco, ShortcutOptions::kNoShortcut,
                           WindowOptions::kWindowed, InstallMode::kWebApp);
  helper_.LaunchFromChromeApps(Site::kWco);
  helper_.CheckWindowCreated();
  helper_.CheckWindowControlsOverlayToggle(Site::kWco, IsShown::kNotShown);
  helper_.CheckWindowControlsOverlay(Site::kWco, IsOn::kOn);
}

}  // namespace
}  // namespace web_app::integration_tests

// Tests for Additional Windowing Controls on web app windows.
// https://chromestatus.com/feature/5201832664629248
// For popup tests see PopupTest_AdditionalWindowingControls
#if !BUILDFLAG(IS_ANDROID)
class WebAppFrameToolbarBrowserTest_AdditionalWindowingControls
    : public WebAppFrameToolbarBrowserTest {
 public:
  WebAppFrameToolbarBrowserTest_AdditionalWindowingControls() {
    scoped_feature_list_.InitWithFeatures(
        {blink::features::kDesktopPWAsAdditionalWindowingControls,
         blink::features::kDesktopPWAsAdditionalWindowingControlsOnMove,
         blink::features::kDesktopPWAsTabStrip},
        {});
  }

  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    embedded_test_server()->ServeFilesFromDirectory(temp_dir_.GetPath());
    ASSERT_TRUE(embedded_test_server()->Start());
    WebAppFrameToolbarBrowserTest::SetUp();
  }

  webapps::AppId InstallAndLaunchWebApp(bool tabbed = false) {
    DCHECK(embedded_https_test_server().Started());

    const GURL start_url = helper()->LoadTestPageWithDataAndGetURL(
        embedded_test_server(), &temp_dir_, "");
    second_page_url_ = helper()->LoadTestPageWithDataAndGetURL(
        embedded_test_server(), &temp_dir_, "");

    auto web_app_info =
        web_app::WebAppInstallInfo::CreateWithStartUrlForTesting(start_url);
    web_app_info->scope = start_url.GetWithoutFilename();
    web_app_info->title = std::move(u"Test app");
    if (tabbed) {
      web_app_info->display_mode = web_app::DisplayMode::kTabbed;
      web_app_info->user_display_mode =
          web_app::mojom::UserDisplayMode::kTabbed;
    } else {
      web_app_info->display_mode = web_app::DisplayMode::kStandalone;
      web_app_info->user_display_mode =
          web_app::mojom::UserDisplayMode::kStandalone;
    }

    return helper()->InstallAndLaunchCustomWebApp(
        browser(), std::move(web_app_info), start_url);
  }

  bool RunUntil(base::FunctionRef<bool()> condition) {
    // TODO(crbug.com/41492531):`base::test::RunUntil` is flaky on Mac.
#if BUILDFLAG(IS_MAC)
    while (!condition()) {
      base::test::TestFuture<void> future;
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
          FROM_HERE, future.GetCallback(), TestTimeouts::tiny_timeout());
      if (!future.Wait()) {
        return false;  // Timed out.
      }
    }
    return true;
#else
    return base::test::RunUntil(condition);
#endif
  }

  bool MatchMediaMatches(content::WebContents* web_contents,
                         std::string match_media_script) {
    return EvalJs(web_contents, match_media_script).ExtractBool();
  }

  void CheckCanResize(bool browser_view_can_resize_expected,
                      std::optional<bool> web_api_can_resize_expected) {
    EXPECT_EQ(helper()->GetBrowserView()->CanResize(),
              browser_view_can_resize_expected);
    EXPECT_EQ(helper()->GetBrowserView()->GetWebApiWindowResizable(),
              web_api_can_resize_expected);

#if defined(USE_AURA)
    EXPECT_EQ(helper()->GetBrowserView()->GetNativeWindow()->GetProperty(
                  aura::client::kResizeBehaviorKey) &
                  aura::client::kResizeBehaviorCanResize,
              browser_view_can_resize_expected);
#endif
  }

  void EnterTabFullscreenThroughWebAPI() {
    auto* web_contents = helper()->GetBrowserView()->GetActiveWebContents();
    web_contents->GetRenderWidgetHostView()->SetHasFocusForTesting(true);
    ui_test_utils::FullscreenWaiter waiter(helper()->app_browser(),
                                           {.tab_fullscreen = true});
    EXPECT_TRUE(
        ExecJs(web_contents, "document.documentElement.requestFullscreen();"));
    waiter.Wait();
  }

  void ExitTabFullscreenThroughWebAPI() {
    ui_test_utils::FullscreenWaiter waiter(helper()->app_browser(),
                                           {.tab_fullscreen = false});
    EXPECT_TRUE(ExecJs(helper()->GetBrowserView()->GetActiveWebContents(),
                       "document.exitFullscreen();"));
    waiter.Wait();
  }

  void ToggleBrowserFullscreen(bool user_initiated) {
    bool was_fullscreen = helper()->GetBrowserView()->IsFullscreen();
    ui_test_utils::FullscreenWaiter waiter(
        helper()->app_browser(),
        {.browser_fullscreen = !was_fullscreen, .tab_fullscreen = false});
    chrome::ToggleFullscreenMode(helper()->app_browser(), user_initiated);
    waiter.Wait();
    EXPECT_EQ(helper()->GetBrowserView()->IsFullscreen(), !was_fullscreen);
  }

  GURL second_page_url() { return second_page_url_; }

 protected:
  void MaximizeAndVerifyHasTitleBar(content::WebContents* web_contents) {
    EXPECT_EQ(EvalDisplayStateChange(web_contents, "maximize", "maximized"),
              "window.maximize() succeeded.");
    EXPECT_TRUE(helper()->GetBrowserView()->IsMaximized());
    EXPECT_FALSE(helper()->GetBrowserView()->IsFullscreen());
    EXPECT_TRUE(
        WindowFeatureController::From(helper()->GetBrowserView()->browser())
            ->SupportsWindowFeature(
                WindowFeatureController::WindowFeature::kFeatureTitleBar));
  }

  void MinimizeAndVerify(content::WebContents* web_contents) {
    EXPECT_EQ(EvalDisplayStateChange(web_contents, "minimize", "minimized"),
              "window.minimize() succeeded.");
    EXPECT_TRUE(helper()->GetBrowserView()->IsMinimized());
  }

  void EnterFullscreenAndVerify(content::WebContents* web_contents) {
    web_contents->GetRenderWidgetHostView()->SetHasFocusForTesting(true);
    EXPECT_EQ(EvalFullscreenRequest(web_contents),
              "document.documentElement.requestFullscreen() succeeded.");
    EXPECT_TRUE(helper()->GetBrowserView()->IsFullscreen());
#if !BUILDFLAG(IS_MAC)
    EXPECT_FALSE(
        WindowFeatureController::From(helper()->GetBrowserView()->browser())
            ->SupportsWindowFeature(
                WindowFeatureController::WindowFeature::kFeatureTitleBar));
#else
    // On Mac the top bar is displayed for web apps even in fullscreen mode
    EXPECT_TRUE(
        WindowFeatureController::From(helper()->GetBrowserView()->browser())
            ->SupportsWindowFeature(
                WindowFeatureController::WindowFeature::kFeatureTitleBar));
#endif
  }

  void RestoreAndVerify(content::WebContents* web_contents,
                        const std::string& expected_js_state) {
    EXPECT_EQ(
        EvalDisplayStateChange(web_contents, "restore", expected_js_state),
        "window.restore() succeeded.");
    EXPECT_TRUE(
        WindowFeatureController::From(helper()->GetBrowserView()->browser())
            ->SupportsWindowFeature(
                WindowFeatureController::WindowFeature::kFeatureTitleBar));
    EXPECT_FALSE(helper()->GetBrowserView()->IsFullscreen());
    EXPECT_EQ(helper()->GetBrowserView()->IsMaximized(),
              expected_js_state == "maximized");
    EXPECT_EQ(helper()->GetBrowserView()->IsMinimized(),
              expected_js_state == "minimized");
  }

  void WaitForWebContentsLoadedAndWidgetActive(
      content::WebContents* web_contents) {
    content::WaitForLoadStop(web_contents);
    views::Widget* widget = helper()->GetBrowserView()->GetWidget();
    // Using WidgetVisibleWaiter here has been observed to be flaky.
    views::test::WaitForWidgetActive(widget, true);
  }

  void SetCanMinimizeAndVerify() {
    helper()->GetBrowserView()->SetCanMinimize(true);
    EXPECT_TRUE(helper()->GetBrowserView()->CanMinimize());
  }

  void SetCanMaximizeAndVerify() {
    helper()->GetBrowserView()->SetCanMaximize(true);
    EXPECT_TRUE(helper()->GetBrowserView()->CanMaximize());
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  base::ScopedTempDir temp_dir_;
  GURL second_page_url_;
};

IN_PROC_BROWSER_TEST_F(
    WebAppFrameToolbarBrowserTest_AdditionalWindowingControls,
    APIRejectedInBrowserMode) {
  InstallAndLaunchWebApp();
  helper()->GrantWindowManagementPermission();

  auto* app_browser = helper()->app_browser();

  // Switch to browser mode
  ui_test_utils::BrowserDestroyedObserver observer(app_browser);
  chrome::ExecuteCommand(app_browser, IDC_OPEN_IN_CHROME);
  observer.Wait();

  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();

  EXPECT_THAT(EvalDisplayStateChange(web_contents, "maximize", "maximized"),
              content::EvalJsResult::ErrorIs(testing::AllOf(
                  testing::HasSubstr("window.maximize() rejected"),
                  testing::HasSubstr("API is only supported in web apps."))));
}

IN_PROC_BROWSER_TEST_F(
    WebAppFrameToolbarBrowserTest_AdditionalWindowingControls,
    WindowSetResizableMatches) {
  InstallAndLaunchWebApp();
  helper()->GrantWindowManagementPermission();

  auto* web_contents = helper()->GetBrowserView()->GetActiveWebContents();

  // This will be the default value.
  helper()->GetBrowserView()->SetCanResize(true);

  // Defaults to `std::nullopt` -> Returns "fallback".
  CheckCanResize(true, std::nullopt);
  // Verify resizable boolean evaluation.
  EXPECT_EQ(content::EvalJs(web_contents,
                            "window.matchMedia('(resizable)').matches;"),
            true);
  EXPECT_EQ(content::EvalJs(web_contents,
                            "window.matchMedia('not (resizable)').matches;"),
            false);

  // Explicitly set to false -> Returns false.
  EXPECT_EQ(EvalSetResizable(web_contents, /*resizable_passed=*/false,
                             /*resizable_expected=*/false),
            "window.setResizable(false) succeeded.");
  CheckCanResize(false, false);
  // Verify resizable boolean evaluation.
  EXPECT_EQ(content::EvalJs(web_contents,
                            "window.matchMedia('(resizable)').matches;"),
            false);
  EXPECT_EQ(content::EvalJs(web_contents,
                            "window.matchMedia('not (resizable)').matches;"),
            true);

  // Explicitly set to true -> Returns true.
  EXPECT_EQ(EvalSetResizable(web_contents, /*resizable_passed=*/true,
                             /*resizable_expected=*/true),
            "window.setResizable(true) succeeded.");
  CheckCanResize(true, true);

  // `window.setResizable()` API can only alter the resizability of
  // `BrowserView` which `can_resize` is true. Otherwise it cannot be overridden
  // by the web API.
  helper()->GetBrowserView()->SetCanResize(false);
  helper()->GetBrowserView()->SetResizableFromWebApi(std::nullopt);
  CheckCanResize(false, std::nullopt);

  EXPECT_EQ(EvalSetResizable(web_contents, /*resizable_passed=*/false,
                             /*resizable_expected=*/false),
            "window.setResizable(false) succeeded.");
  CheckCanResize(false, false);

  // TODO(crbug.com/288265319): implement rejecting the promise if
  // SetCanResize(false) was called and add a test case here.
}

IN_PROC_BROWSER_TEST_F(
    WebAppFrameToolbarBrowserTest_AdditionalWindowingControls,
    NavigatingBetweenTwoPagesWithUnsetResizability) {
  InstallAndLaunchWebApp();
  helper()->GrantWindowManagementPermission();

  auto* web_contents = helper()->GetBrowserView()->GetActiveWebContents();
  content::WaitForLoadStop(web_contents);
  EXPECT_EQ(helper()->GetBrowserView()->GetWebApiWindowResizable(),
            std::nullopt);

  // Navigates to the second page of the app.
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(helper()->app_browser(), second_page_url()));
  content::WaitForLoadStop(web_contents);
  EXPECT_EQ(helper()->GetBrowserView()->GetWebApiWindowResizable(),
            std::nullopt);
}

IN_PROC_BROWSER_TEST_F(
    WebAppFrameToolbarBrowserTest_AdditionalWindowingControls,
    NavigatingBetweenTwoPagesWithNonNullResizability) {
  InstallAndLaunchWebApp();
  helper()->GrantWindowManagementPermission();
  auto* web_contents = helper()->GetBrowserView()->GetActiveWebContents();

  // Sets the resizability false for the main page.
  EXPECT_EQ(EvalSetResizable(web_contents, /*resizable_passed=*/false,
                             /*resizable_expected=*/false),
            "window.setResizable(false) succeeded.");
  CheckCanResize(false, false);

  // Navigates to the second page of the app.
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(helper()->app_browser(), second_page_url()));
  content::WaitForLoadStop(web_contents);
  EXPECT_EQ(helper()->GetBrowserView()->GetWebApiWindowResizable(), false);

  // Sets the resizability true for the second page.
  EXPECT_EQ(EvalSetResizable(web_contents, /*resizable_passed=*/true,
                             /*resizable_expected=*/true),
            "window.setResizable(true) succeeded.");
  CheckCanResize(true, true);

  // Returns back to the main page.
  web_contents->GetController().GoBack();
  content::WaitForLoadStop(web_contents);
  EXPECT_EQ(helper()->GetBrowserView()->GetWebApiWindowResizable(), true);

  // Navigates forward to the already visited second page.
  web_contents->GetController().GoForward();
  content::WaitForLoadStop(web_contents);
  EXPECT_EQ(helper()->GetBrowserView()->GetWebApiWindowResizable(), true);
}

// TODO(crbug.com/362078628): Gardening. This test has been flaky for long.
#if BUILDFLAG(IS_MAC)
#define MAYBE_NavigatingOutsideTheAppScopeAndBack \
  DISABLED_NavigatingOutsideTheAppScopeAndBack
#else
#define MAYBE_NavigatingOutsideTheAppScopeAndBack \
  NavigatingOutsideTheAppScopeAndBack
#endif
IN_PROC_BROWSER_TEST_F(
    WebAppFrameToolbarBrowserTest_AdditionalWindowingControls,
    MAYBE_NavigatingOutsideTheAppScopeAndBack) {
  InstallAndLaunchWebApp();
  helper()->GrantWindowManagementPermission();

  auto* web_contents = helper()->GetBrowserView()->GetActiveWebContents();

  // Sets the resizability true for the app.
  EXPECT_EQ(EvalSetResizable(web_contents, /*resizable_passed=*/false,
                             /*resizable_expected=*/false),
            "window.setResizable(false) succeeded.");
  CheckCanResize(false, false);

  // Navigating to a different URL.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(helper()->app_browser(),
                                           GURL("https://www.google.com/")));
  content::WaitForLoadStop(web_contents);
  EXPECT_EQ(helper()->GetBrowserView()->GetWebApiWindowResizable(), false);

  // Returning to the original URL.
  web_contents->GetController().GoBack();
  content::WaitForLoadStop(web_contents);
  EXPECT_EQ(helper()->GetBrowserView()->GetWebApiWindowResizable(), false);
}

IN_PROC_BROWSER_TEST_F(
    WebAppFrameToolbarBrowserTest_AdditionalWindowingControls,
    SetResizableMultiTabWebApp) {
  InstallAndLaunchWebApp(/*tabbed=*/true);
  helper()->GrantWindowManagementPermission();

  // Add second tab.
  chrome::NewTab(helper()->app_browser(), NewTabTypes::kNoUserAction);
  ASSERT_EQ(helper()->app_browser()->GetTabStripModel()->count(), 2);
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(helper()->app_browser(), second_page_url()));

  // Return to the first tab.
  chrome::SelectNextTab(helper()->app_browser());
  auto* const web_contents_first_tab =
      helper()->GetBrowserView()->GetActiveWebContents();
  content::WaitForLoadStop(web_contents_first_tab);

  // Set the resizability to false in the first tab.
  EXPECT_EQ(EvalSetResizable(web_contents_first_tab, /*resizable_passed=*/false,
                             /*resizable_expected=*/false),
            "window.setResizable(false) succeeded.");
  CheckCanResize(false, false);

  // Switch to the second tab of the app.
  chrome::SelectNextTab(helper()->app_browser());
  auto* const web_contents_second_tab =
      helper()->GetBrowserView()->GetActiveWebContents();
  content::WaitForLoadStop(web_contents_second_tab);
  CheckCanResize(false, false);

  // Set the resizability to true in the second tab.
  EXPECT_EQ(EvalSetResizable(web_contents_second_tab, /*resizable_passed=*/true,
                             /*resizable_expected=*/true),
            "window.setResizable(true) succeeded.");
  CheckCanResize(true, true);

  // Return back to the first tab.
  chrome::SelectNextTab(helper()->app_browser());
  content::WaitForLoadStop(web_contents_first_tab);
  CheckCanResize(true, true);
}

// TODO(https://crbug.com/498907676) This test is flaky on Mac.
// TODO(https://crbug.com/498769559) This test is flaky on Wayland.
#if BUILDFLAG(IS_MAC)
#define MAYBE_MinimizeAndRestoreWindowWithApi \
  DISABLED_MinimizeAndRestoreWindowWithApi
#else
#define MAYBE_MinimizeAndRestoreWindowWithApi MinimizeAndRestoreWindowWithApi
#endif
IN_PROC_BROWSER_TEST_F(
    WebAppFrameToolbarBrowserTest_AdditionalWindowingControls,
    MAYBE_MinimizeAndRestoreWindowWithApi) {
#if BUILDFLAG(IS_OZONE)
  if (::ui::OzonePlatform::RunningOnWaylandForTest()) {
    GTEST_SKIP() << "Flaky on Wayland";
  }
#endif
  InstallAndLaunchWebApp();
  helper()->GrantWindowManagementPermission();
  auto* web_contents = helper()->GetBrowserView()->GetActiveWebContents();

  SetCanMinimizeAndVerify();
  WaitForWebContentsLoadedAndWidgetActive(web_contents);

  MinimizeAndVerify(web_contents);
  // Check if minimizing again succeeds.
  MinimizeAndVerify(web_contents);

  RestoreAndVerify(web_contents, "normal");
  // Check if restoring again succeeds.
  RestoreAndVerify(web_contents, "normal");
}

IN_PROC_BROWSER_TEST_F(
    WebAppFrameToolbarBrowserTest_AdditionalWindowingControls,
    MaximizeAndRestoreWindowWithApi) {
  InstallAndLaunchWebApp();
  helper()->GrantWindowManagementPermission();
  auto* web_contents = helper()->GetBrowserView()->GetActiveWebContents();

  SetCanMaximizeAndVerify();
  WaitForWebContentsLoadedAndWidgetActive(web_contents);

  MaximizeAndVerifyHasTitleBar(web_contents);
  // Check if maximizing again succeeds.
  MaximizeAndVerifyHasTitleBar(web_contents);

  RestoreAndVerify(web_contents, "normal");
  // Check if restoring again succeeds.
  RestoreAndVerify(web_contents, "normal");
}

// TODO(https://crbug.com/458599317) The test doesn't work correctly on Mac.
#if BUILDFLAG(IS_MAC)
#define MAYBE_MaximizeMinimizeAndRestoreWindowWithApi \
  DISABLED_MaximizeMinimizeAndRestoreWindowWithApi
#else
#define MAYBE_MaximizeMinimizeAndRestoreWindowWithApi \
  MaximizeMinimizeAndRestoreWindowWithApi
#endif
IN_PROC_BROWSER_TEST_F(
    WebAppFrameToolbarBrowserTest_AdditionalWindowingControls,
    MAYBE_MaximizeMinimizeAndRestoreWindowWithApi) {
  InstallAndLaunchWebApp();
  helper()->GrantWindowManagementPermission();
  auto* web_contents = helper()->GetBrowserView()->GetActiveWebContents();

  SetCanMinimizeAndVerify();
  WaitForWebContentsLoadedAndWidgetActive(web_contents);

  MaximizeAndVerifyHasTitleBar(web_contents);
  MinimizeAndVerify(web_contents);

  RestoreAndVerify(web_contents, "maximized");
  RestoreAndVerify(web_contents, "normal");
}

// TODO(https://crbug.com/498907676) This test is flaky on Mac.
#if BUILDFLAG(IS_MAC)
#define MAYBE_FullscreenAndRestoreWindowWithApi \
  DISABLED_FullscreenAndRestoreWindowWithApi
#else
#define MAYBE_FullscreenAndRestoreWindowWithApi \
  FullscreenAndRestoreWindowWithApi
#endif
IN_PROC_BROWSER_TEST_F(
    WebAppFrameToolbarBrowserTest_AdditionalWindowingControls,
    MAYBE_FullscreenAndRestoreWindowWithApi) {
  InstallAndLaunchWebApp();
  helper()->GrantWindowManagementPermission();
  auto* web_contents = helper()->GetBrowserView()->GetActiveWebContents();
  WaitForWebContentsLoadedAndWidgetActive(web_contents);
  EnterFullscreenAndVerify(web_contents);
  RestoreAndVerify(web_contents, "normal");
}

// TODO(https://crbug.com/458599317) Maximizing fullscreen window doesn't work
// correctly on Mac
// TODO(https://crbug.com/498769559) This test is flaky on Wayland.
#if BUILDFLAG(IS_MAC)
#define MAYBE_FullscreenMaximizeAndRestoreWindowWithApi \
  DISABLED_FullscreenMaximizeAndRestoreWindowWithApi
#else
#define MAYBE_FullscreenMaximizeAndRestoreWindowWithApi \
  FullscreenMaximizeAndRestoreWindowWithApi
#endif
IN_PROC_BROWSER_TEST_F(
    WebAppFrameToolbarBrowserTest_AdditionalWindowingControls,
    MAYBE_FullscreenMaximizeAndRestoreWindowWithApi) {
#if BUILDFLAG(IS_OZONE)
  if (::ui::OzonePlatform::RunningOnWaylandForTest()) {
    GTEST_SKIP() << "Flaky on Wayland";
  }
#endif
  InstallAndLaunchWebApp();
  helper()->GrantWindowManagementPermission();
  auto* web_contents = helper()->GetBrowserView()->GetActiveWebContents();

  SetCanMaximizeAndVerify();
  content::WaitForLoadStop(web_contents);

  EnterFullscreenAndVerify(web_contents);
  MaximizeAndVerifyHasTitleBar(web_contents);
  RestoreAndVerify(web_contents, "normal");
}

// TODO(https://crbug.com/458599317) The test doesn't work correctly on Mac and
// is flaky on Linux.
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#define MAYBE_MaximizeFullscreenAndRestoreWindowWithApi \
  DISABLED_MaximizeFullscreenAndRestoreWindowWithApi
#else
#define MAYBE_MaximizeFullscreenAndRestoreWindowWithApi \
  MaximizeFullscreenAndRestoreWindowWithApi
#endif
IN_PROC_BROWSER_TEST_F(
    WebAppFrameToolbarBrowserTest_AdditionalWindowingControls,
    MAYBE_MaximizeFullscreenAndRestoreWindowWithApi) {
  InstallAndLaunchWebApp();
  helper()->GrantWindowManagementPermission();
  auto* web_contents = helper()->GetBrowserView()->GetActiveWebContents();

  SetCanMaximizeAndVerify();
  content::WaitForLoadStop(web_contents);

  MaximizeAndVerifyHasTitleBar(web_contents);
  EnterFullscreenAndVerify(web_contents);
  RestoreAndVerify(web_contents, "maximized");
  RestoreAndVerify(web_contents, "normal");
}

// TODO(https://crbug.com/498907676) This test is flaky on Mac.
#if BUILDFLAG(IS_MAC)
#define MAYBE_DisplayStateMediaQueryEventListenersCalled \
  DISABLED_DisplayStateMediaQueryEventListenersCalled
#else
#define MAYBE_DisplayStateMediaQueryEventListenersCalled \
  DisplayStateMediaQueryEventListenersCalled
#endif
IN_PROC_BROWSER_TEST_F(
    WebAppFrameToolbarBrowserTest_AdditionalWindowingControls,
    MAYBE_DisplayStateMediaQueryEventListenersCalled) {
  InstallAndLaunchWebApp();
  auto* web_contents = helper()->GetBrowserView()->GetActiveWebContents();
  auto setup_media_query_event =
      [](const content::ToRenderFrameHost& execution_target,
         std::string target_display_state) {
        constexpr char script[] = R"(
          window.mqPromise = new Promise((resolve, reject) => {
            const mq = window.matchMedia('(display-state: $1)');
            if (mq.matches) {
              reject('display-state: already matches $1');
            } else {
              mq.addEventListener('change', (e) => { resolve(e.matches); });
            }
          });
        )";
        return content::ExecJs(
            execution_target,
            base::ReplaceStringPlaceholders(
                script, {std::move(target_display_state)}, nullptr),
            content::EXECUTE_SCRIPT_NO_RESOLVE_PROMISES);
      };
  EXPECT_TRUE(setup_media_query_event(web_contents, "maximized"));
  helper()->GetBrowserView()->GetWidget()->Maximize();
  EXPECT_TRUE(content::ExecJs(web_contents, "window.mqPromise"));

  EXPECT_TRUE(setup_media_query_event(web_contents, "normal"));
  helper()->GetBrowserView()->GetWidget()->Restore();
  EXPECT_TRUE(content::ExecJs(web_contents, "window.mqPromise"));

  EXPECT_TRUE(setup_media_query_event(web_contents, "fullscreen"));
  ToggleBrowserFullscreen(/*user_initiated=*/false);
  EXPECT_TRUE(content::ExecJs(web_contents, "window.mqPromise"));

  ToggleBrowserFullscreen(/*user_initiated=*/false);

  EXPECT_TRUE(setup_media_query_event(web_contents, "minimized"));
  helper()->GetBrowserView()->GetWidget()->Minimize();
  EXPECT_TRUE(content::ExecJs(web_contents, "window.mqPromise"));
}

IN_PROC_BROWSER_TEST_F(
    WebAppFrameToolbarBrowserTest_AdditionalWindowingControls,
    RejectWithoutUserActivation) {
  InstallAndLaunchWebApp();
  auto* web_contents = helper()->GetBrowserView()->GetActiveWebContents();
  const GURL url = web_contents->GetLastCommittedURL();
  // Grant window-management permission without transient user activation.
  HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
      ->SetContentSettingDefaultScope(url, url,
                                      ContentSettingsType::WINDOW_MANAGEMENT,
                                      CONTENT_SETTING_ALLOW);

  EXPECT_THAT(
      EvalDisplayStateChange(web_contents, "maximize", "maximized",
                             content::EXECUTE_SCRIPT_NO_USER_GESTURE),
      content::EvalJsResult::ErrorIs(testing::AllOf(
          testing::HasSubstr("window.maximize() rejected"),
          testing::HasSubstr("API requires transient user activation."))));
}

IN_PROC_BROWSER_TEST_F(
    WebAppFrameToolbarBrowserTest_AdditionalWindowingControls,
    RejectSimultaneousWindowChanges) {
  InstallAndLaunchWebApp();
  helper()->GrantWindowManagementPermission();
  auto* web_contents = helper()->GetBrowserView()->GetActiveWebContents();

  // Minimize window 2 times simultaneously
  constexpr char script[] =
      R"(new Promise((resolve, reject) => {
        window.minimize();
        window.minimize()
          .then(() => resolve('Second window.minimize() was resolved'))
          .catch(() => reject('Second window.minimize() was rejected.'));
      });)";
  EXPECT_THAT(EvalJs(web_contents, script),
              content::EvalJsResult::ErrorIs(testing::HasSubstr(
                  "Second window.minimize() was rejected.")));
}

// TODO(https://crbug.com/498769559) This test is flaky on Wayland.
#define MAYBE_WindowSetResizableDoNotBlockResizingWebApis \
  WindowSetResizableDoNotBlockResizingWebApis
// windows.setResizable API should block only user-initiated requests
IN_PROC_BROWSER_TEST_F(
    WebAppFrameToolbarBrowserTest_AdditionalWindowingControls,
    MAYBE_WindowSetResizableDoNotBlockResizingWebApis) {
#if BUILDFLAG(IS_OZONE)
  if (::ui::OzonePlatform::RunningOnWaylandForTest()) {
    GTEST_SKIP() << "Flaky on Wayland";
  }
#endif
  InstallAndLaunchWebApp();
  helper()->GrantWindowManagementPermission();

  auto* browser_view = helper()->GetBrowserView();
  auto* web_contents = browser_view->GetActiveWebContents();
  auto* client_view = browser_view->browser_widget()->client_view();

  browser_view->SetCanResize(true);

  // Set the initial window size and position.
  // Accept some error margin - systems can manage border size differently
  EXPECT_TRUE(ExecJs(web_contents, "window.moveTo(0,0);"));
  EXPECT_TRUE(ExecJs(web_contents, "window.resizeTo(800,800);"));
  EXPECT_TRUE(RunUntil([&]() {
    return std::abs(EvalJs(web_contents, "window.outerWidth").ExtractInt() -
                    800) < 20;
  }));
  EXPECT_TRUE(RunUntil([&]() {
    return EvalJs(web_contents, "window.screenX").ExtractInt() < 50;
  }));

  EXPECT_EQ(EvalSetResizable(web_contents, /*resizable_passed=*/false,
                             /*resizable_expected=*/false),
            "window.setResizable(false) succeeded.");
  CheckCanResize(false, false);

  // Checking exact size may be flaky, so just test if was changed
  gfx::Size client_view_size = client_view->size();
  EXPECT_TRUE(ExecJs(web_contents, "window.resizeTo(1000,1000);"));
  EXPECT_TRUE(
      RunUntil([&]() { return client_view_size != client_view->size(); }));

  client_view_size = client_view->size();
  EXPECT_TRUE(ExecJs(web_contents, "window.resizeBy(10,10);"));
  EXPECT_TRUE(
      RunUntil([&]() { return client_view_size != client_view->size(); }));

  // Moving should also be not blocked
  gfx::Point client_view_pos = browser_view->GetBounds().origin();
  EXPECT_TRUE(ExecJs(web_contents, "window.moveTo(100,100);"));
  EXPECT_TRUE(RunUntil(
      [&]() { return client_view_pos != browser_view->GetBounds().origin(); }));

  client_view_pos = browser_view->GetBounds().origin();
  EXPECT_TRUE(ExecJs(web_contents, "window.moveBy(-50,-50);"));
  EXPECT_TRUE(RunUntil(
      [&]() { return client_view_pos != browser_view->GetBounds().origin(); }));

// TODO(crbug.com/38332688): Allow API resizing for MacOS
#if !BUILDFLAG(IS_MAC)
  // Maximize window
  EXPECT_TRUE(ExecJs(web_contents, "window.maximize()"));
  EXPECT_TRUE(
      RunUntil([&]() { return helper()->GetBrowserView()->IsMaximized(); }));
  EXPECT_TRUE(RunUntil([&]() {
    return MatchMediaMatches(
        web_contents,
        "window.matchMedia('(display-state: maximized)').matches");
  }));

  // Restore window
  EXPECT_TRUE(ExecJs(web_contents, "window.restore()"));
  EXPECT_TRUE(
      RunUntil([&]() { return !helper()->GetBrowserView()->IsMaximized(); }));
  EXPECT_TRUE(RunUntil([&]() {
    return MatchMediaMatches(
        web_contents, "window.matchMedia('(display-state: normal)').matches");
  }));
#endif
}

// TODO(https://crbug.com/498769559) This test is flaky on Wayland.
#define MAYBE_WindowSetResizableDoNotBlockFullscreenWebAPI \
  WindowSetResizableDoNotBlockFullscreenWebAPI
IN_PROC_BROWSER_TEST_F(
    WebAppFrameToolbarBrowserTest_AdditionalWindowingControls,
    MAYBE_WindowSetResizableDoNotBlockFullscreenWebAPI) {
#if BUILDFLAG(IS_OZONE)
  if (::ui::OzonePlatform::RunningOnWaylandForTest()) {
    GTEST_SKIP() << "Flaky on Wayland";
  }
#endif
#if BUILDFLAG(IS_MAC)
  ui::test::ScopedFakeNSWindowFullscreen fake_fullscreen;
#endif
  InstallAndLaunchWebApp();
  helper()->GrantWindowManagementPermission();
  auto* browser_view = helper()->GetBrowserView();
  auto* web_contents = browser_view->GetActiveWebContents();

  EXPECT_EQ(EvalSetResizable(web_contents, /*resizable_passed=*/false,
                             /*resizable_expected=*/false),
            "window.setResizable(false) succeeded.");
  EXPECT_FALSE(browser_view->IsFullscreen());

  EnterTabFullscreenThroughWebAPI();
  EXPECT_TRUE(browser_view->IsFullscreen());

  ExitTabFullscreenThroughWebAPI();
  EXPECT_FALSE(browser_view->IsFullscreen());
}

// TODO(https://crbug.com/498907676) This test is flaky on Mac.
// TODO(https://crbug.com/498769559) This test is flaky on Wayland.
#if BUILDFLAG(IS_MAC)
#define MAYBE_WindowSetResizableDoNotBlockExitingFullscreen \
  DISABLED_WindowSetResizableDoNotBlockExitingFullscreen
#else
#define MAYBE_WindowSetResizableDoNotBlockExitingFullscreen \
  WindowSetResizableDoNotBlockExitingFullscreen
#endif
// Ensure user is not trapped in the fullscreen mode
IN_PROC_BROWSER_TEST_F(
    WebAppFrameToolbarBrowserTest_AdditionalWindowingControls,
    MAYBE_WindowSetResizableDoNotBlockExitingFullscreen) {
#if BUILDFLAG(IS_OZONE)
  if (::ui::OzonePlatform::RunningOnWaylandForTest()) {
    GTEST_SKIP() << "Flaky on Wayland";
  }
#endif
  InstallAndLaunchWebApp();
  helper()->GrantWindowManagementPermission();
  auto* browser_view = helper()->GetBrowserView();
  auto* web_contents = browser_view->GetActiveWebContents();
  EXPECT_EQ(EvalSetResizable(web_contents, /*resizable_passed=*/false,
                             /*resizable_expected=*/false),
            "window.setResizable(false) succeeded.");

  // User can escape not user-initiated browser fullscreen
  ToggleBrowserFullscreen(/*user_initiated=*/false);
  EXPECT_TRUE(browser_view->IsFullscreen());
  ToggleBrowserFullscreen(/*user_initiated=*/true);
  EXPECT_FALSE(browser_view->IsFullscreen());

  // User can escape not user-initiated tab fullscreen
  EnterTabFullscreenThroughWebAPI();
  EXPECT_TRUE(browser_view->IsFullscreen());
  ToggleBrowserFullscreen(/*user_initiated=*/true);
  EXPECT_FALSE(browser_view->IsFullscreen());
}

IN_PROC_BROWSER_TEST_F(
    WebAppFrameToolbarBrowserTest_AdditionalWindowingControls,
    WindowSetResizableBlocksUserInitiatedFullscreen) {
  InstallAndLaunchWebApp();
  helper()->GrantWindowManagementPermission();
  auto* browser_view = helper()->GetBrowserView();
  auto* web_contents = browser_view->GetActiveWebContents();

  EXPECT_EQ(EvalSetResizable(web_contents, /*resizable_passed=*/false,
                             /*resizable_expected=*/false),
            "window.setResizable(false) succeeded.");
  EXPECT_FALSE(helper()->GetBrowserView()->IsFullscreen());

  // Test the fullscreen shortcut key.
#if BUILDFLAG(IS_CHROMEOS)
  // On ChromeOS VKEY_ZOOM maps to ash::AcceleratorAction::kToggleFullscreen
  ui::KeyboardCode fullscreen_key = ui::VKEY_ZOOM;
  int fullscreen_modifiers = ui::EF_NONE;
#elif BUILDFLAG(IS_MAC)
  ui::KeyboardCode fullscreen_key = ui::VKEY_F;
  int fullscreen_modifiers = ui::EF_COMMAND_DOWN | ui::EF_CONTROL_DOWN;
#else
  ui::KeyboardCode fullscreen_key = ui::VKEY_F11;
  int fullscreen_modifiers = ui::EF_NONE;
#endif

  ui::test::EventGenerator(GetWindowForEventGenerator(helper()->app_browser()))
      .PressAndReleaseKey(fullscreen_key, fullscreen_modifiers);
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(helper()->GetBrowserView()->IsFullscreen());
}

IN_PROC_BROWSER_TEST_F(
    WebAppFrameToolbarBrowserTest_AdditionalWindowingControls,
    MoveCallFiresMoveEvent) {
  InstallAndLaunchWebApp();
  helper()->GetBrowserView()->SetCanResize(true);
  auto* web_contents = helper()->GetBrowserView()->GetActiveWebContents();

  // Ensure the window is small enough to be moved within the screen boundaries.
  const char resize_script[] =
      R"(new Promise((resolve, reject) => {
        addEventListener('resize', e => resolve('resized'));
        setTimeout(() => reject('The window failed to resize.'), 1000);
        resizeTo(100, 100);
      }); )";
  EXPECT_EQ(content::EvalJs(web_contents, resize_script), "resized");

  const char script_template[] =
      R"(var command = "%s";
      var coordString = (x, y) => `(X: ${x}, Y: ${y})`;
      moveTest = new Promise((resolve, reject) => {
        const coord_before = coordString(screenX, screenY);
        addEventListener('move', e => resolve(`move fired`));
        setTimeout(() => {
          const coord_after = coordString(screenX, screenY);
          reject(`move not fired by ${command}; window position: `
               + `${coord_before} -> ${coord_after}`); }, 1000);
        %s;});
      )";

  for (const char* const move_command : {"moveBy(10,10)", "moveTo(50,50)"}) {
    std::string script =
        base::StringPrintf(script_template, move_command, move_command);

    gfx::Rect bounds_before = helper()->app_browser()->GetWindow()->GetBounds();
    SCOPED_TRACE(testing::Message()
                 << " move-command: " << move_command
                 << " popup-before: " << bounds_before.ToString());
    EXPECT_EQ(content::EvalJs(web_contents, script), "move fired");
    gfx::Rect bounds_after = helper()->app_browser()->GetWindow()->GetBounds();
    EXPECT_NE(bounds_before.ToString(), bounds_after.ToString());
  }
}

#if BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(
    WebAppFrameToolbarBrowserTest_AdditionalWindowingControls,
    LockedFullscreenBlocksWindowingControls) {
  InstallAndLaunchWebApp();
  helper()->GrantWindowManagementPermission();

  auto* app_browser = helper()->app_browser();
  auto* browser_view = helper()->GetBrowserView();
  auto* web_contents = browser_view->GetActiveWebContents();
  auto* delegate = BrowserWebContentsDelegate::From(app_browser);
  aura::Window* native_window = browser_view->GetNativeWindow();

  EXPECT_TRUE(
      delegate->CanUseWindowingControls(web_contents->GetPrimaryMainFrame()));

  ash::PinWindow(native_window, /*trusted=*/true);
  ASSERT_TRUE(platform_util::IsBrowserLockedFullscreen(app_browser));
  EXPECT_TRUE(RunUntil([&]() {
    return MatchMediaMatches(
        web_contents,
        "window.matchMedia('(display-state: fullscreen)').matches");
  }));
  EXPECT_FALSE(
      delegate->CanUseWindowingControls(web_contents->GetPrimaryMainFrame()));

  const gfx::Rect locked_bounds = app_browser->GetWindow()->GetBounds();
  // `window.restore()` and `window.setResizable()` use independent Blink
  // callback slots, so both reach the browser gate; the direct
  // `CanUseWindowingControls()` check above covers the shared gate for
  // `minimize()` and `maximize()`.
  EXPECT_EQ(EvalJs(web_contents,
                   R"(Promise.allSettled([
                  window.restore(),
                  window.setResizable(false),
                ]).then(results =>
                  results.every(
                      r => r.status === 'rejected' &&
                           r.reason.name === 'NotAllowedError'));)"),
            true);
  // `window.resizeTo()` and `window.moveTo()` send associated
  // `LocalMainFrameHost` IPCs on the same channel as `ExecJs`, so returning
  // from `ExecJs` orders after browser-side `SetContentsBounds()` handling.
  EXPECT_TRUE(ExecJs(web_contents, "window.resizeTo(200, 200)"));
  EXPECT_TRUE(ExecJs(web_contents, "window.moveTo(50, 50)"));
  EXPECT_TRUE(platform_util::IsBrowserLockedFullscreen(app_browser));
  EXPECT_TRUE(browser_view->IsFullscreen());
  EXPECT_FALSE(browser_view->IsMinimized());
  EXPECT_EQ(app_browser->GetWindow()->GetBounds(), locked_bounds);
  EXPECT_EQ(browser_view->GetWebApiWindowResizable(), std::nullopt);

  ash::UnpinWindow(native_window);
  ASSERT_FALSE(platform_util::IsBrowserLockedFullscreen(app_browser));
  EXPECT_TRUE(
      delegate->CanUseWindowingControls(web_contents->GetPrimaryMainFrame()));

  // Forced fullscreen (e.g. kiosk mode) also disables windowing controls.
  auto* fullscreen_controller =
      BrowserWindowFullscreenController::From(app_browser);
  ASSERT_TRUE(fullscreen_controller);
  fullscreen_controller->SetForceFullscreen(true);
  EXPECT_FALSE(
      delegate->CanUseWindowingControls(web_contents->GetPrimaryMainFrame()));
  fullscreen_controller->SetForceFullscreen(false);
  EXPECT_TRUE(
      delegate->CanUseWindowingControls(web_contents->GetPrimaryMainFrame()));

  MaximizeAndVerifyHasTitleBar(web_contents);
  EXPECT_EQ(EvalDisplayStateChange(web_contents, "restore", "normal"),
            "window.restore() succeeded.");
}
#endif  // BUILDFLAG(IS_CHROMEOS)

class IsolatedWebAppFrameToolbarBrowserTest_AdditionalWindowingControls
    : public WebAppFrameToolbarBrowserTest {
 public:
  IsolatedWebAppFrameToolbarBrowserTest_AdditionalWindowingControls() {
    scoped_feature_list_.InitWithFeatures(
        {blink::features::kDesktopPWAsAdditionalWindowingControls,
         features::kIsolatedWebApps},
        {});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    IsolatedWebAppFrameToolbarBrowserTest_AdditionalWindowingControls,
    UserActivationNotRequiredForIwa) {
  std::unique_ptr iwa =
      web_app::IsolatedWebAppBuilder(
          web_app::ManifestBuilder().AddPermissionsPolicy(
              network::mojom::PermissionsPolicyFeature::kWindowManagement, true,
              {}))
          .BuildBundle();
  auto* profile = browser()->GetProfile();
  web_app::IsolatedWebAppUrlInfo url_info =
      helper()->InstallAndLaunchIsolatedWebApp(profile, iwa.get());

  auto* web_contents = helper()->GetBrowserView()->GetActiveWebContents();
  const GURL url = web_contents->GetLastCommittedURL();
  // Grant window-management permission without transient user activation.
  HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
      ->SetContentSettingDefaultScope(url, url,
                                      ContentSettingsType::WINDOW_MANAGEMENT,
                                      CONTENT_SETTING_ALLOW);

  EXPECT_THAT(EvalDisplayStateChange(web_contents, "maximize", "maximized",
                                     content::EXECUTE_SCRIPT_NO_USER_GESTURE),
              "window.maximize() succeeded.");
}

#endif  // !BUILDFLAG(IS_ANDROID)

// Helper class to wait for the origin text animation to complete on a web
// app frame toolbar. Robust against being initialized before or during the
// animation.
class OriginTextVisibilityWaiter : public views::ViewObserver {
 public:
  OriginTextVisibilityWaiter(WebAppOriginText* origin_text,
                             const std::u16string& expected_text)
      : origin_text_(origin_text), expected_text_(expected_text) {
    observation_.Observe(origin_text_);
    if (origin_text_->GetLastCompletedAnimationTextForTesting() ==
        expected_text_) {
      observed_text_ = expected_text_;
      state_ = State::kDone;
      future_.SetValue(observed_text_);
    } else if (origin_text_->GetVisible()) {
      observed_text_ = origin_text_->GetLabelTextForTesting();
      state_ = State::kWaitingForDisappear;
    }
  }
  ~OriginTextVisibilityWaiter() override = default;

  // views::ViewObserver:
  void OnViewVisibilityChanged(views::View* view_or_ancestor,
                               views::View* starting_view,
                               bool visible) override {
    if (state_ == State::kWaitingForAppear) {
      if (origin_text_->GetVisible()) {
        observed_text_ = origin_text_->GetLabelTextForTesting();
        state_ = State::kWaitingForDisappear;
      }
    } else if (state_ == State::kWaitingForDisappear) {
      if (!origin_text_->GetVisible()) {
        state_ = State::kDone;
        future_.SetValue(observed_text_);
      }
    }
  }

  void WaitForOriginTextAnimation() {
    EXPECT_TRUE(future_.Wait());
    std::u16string observed_text = future_.Take();
    EXPECT_EQ(observed_text, expected_text_);
  }

 private:
  // Used to denote the various stages the OriginTextVisibilityWaiter can be in,
  // set the value of the observed text accordingly.
  enum class State {
    kWaitingForAppear,
    kWaitingForDisappear,
    kDone,
  };

  const raw_ptr<WebAppOriginText> origin_text_;
  const std::u16string expected_text_;
  State state_ = State::kWaitingForAppear;
  std::u16string observed_text_;
  base::test::TestFuture<std::u16string> future_;
  base::ScopedObservation<views::View, views::ViewObserver> observation_{this};
};

class WebAppFrameToolbarBrowserTest_OriginText
    : public WebAppFrameToolbarBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  static constexpr char in_scope_host_[] = "test.org";
  static constexpr char out_of_scope_host_[] = "test.biz";

  WebAppFrameToolbarBrowserTest_OriginText() {
    WebAppToolbarButtonContainer::DisableAnimationForTesting(false);
  }

  std::u16string GetExpectedOriginText(const std::string& hostname) const {
    return base::StrCat(
        {base::ASCIIToUTF16(hostname), u":",
         base::NumberToString16(embedded_https_test_server().port())});
  }

  void InstallAndLaunchWebApp() {
    webapps::AppId app_id =
        helper()->InstallWebApp(browser()->GetProfile(), app_url());
    content::TestNavigationObserver navigation_observer(app_url());
    navigation_observer.StartWatchingNewWebContents();
    BrowserWindowInterface* app_browser =
        web_app::LaunchWebAppBrowser(browser()->GetProfile(), app_id);
    helper()->SetViewFromAppBrowser(app_browser);

    OriginTextVisibilityWaiter origin_text_waiter(
        helper()->origin_text_view(), GetExpectedOriginText(in_scope_host_));
    navigation_observer.WaitForNavigationFinished();
    origin_text_waiter.WaitForOriginTextAnimation();
  }

  void ExpectLastCommittedUrl(const GURL& url) {
    EXPECT_EQ(url, helper()
                       ->app_browser()
                       ->GetTabStripModel()
                       ->GetActiveWebContents()
                       ->GetLastCommittedURL());
  }

  GURL app_url() {
    return embedded_https_test_server().GetURL(in_scope_host_,
                                               "/web_apps/basic.html");
  }

 private:
  gfx::ScopedAnimationDurationScaleMode scoped_animation_duration_scale_mode_{
      gfx::ScopedAnimationDurationScaleMode::NON_ZERO_DURATION};
};

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_OriginText,
                       InScopeNavigation) {
  ASSERT_TRUE(embedded_https_test_server().Started());
  InstallAndLaunchWebApp();
  // Origin text should not show if navigating to a URL in scope and with the
  // same theme color.
  const GURL nav_url = embedded_https_test_server().GetURL(
      in_scope_host_, "/web_apps/different_start_url.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(helper()->app_browser(), nav_url));
  ui_test_utils::WaitForViewVisibility(helper()->app_browser(),
                                       VIEW_ID_WEB_APP_ORIGIN_TEXT, false);
  EXPECT_FALSE(web_app::AppBrowserController::From(helper()->app_browser())
                   ->ShouldShowCustomTabBar());
  ExpectLastCommittedUrl(nav_url);
}

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_OriginText,
                       AboutBlankPopup) {
  InstallAndLaunchWebApp();
  const GURL about_blank_url("about:blank?popup#fragment");
  BrowserWindowInterface* const popup_browser = OpenPopupAndWait(
      helper()->app_browser(), about_blank_url, gfx::Size(500, 500));
  ASSERT_EQ(popup_browser->GetType(),
            BrowserWindowInterface::Type::TYPE_APP_POPUP);
  content::WebContents* const contents =
      popup_browser->GetTabStripModel()->GetActiveWebContents();
  EXPECT_EQ(about_blank_url, contents->GetLastCommittedURL());
  ASSERT_TRUE(contents->GetPrimaryMainFrame()
                  ->GetLastCommittedOrigin()
                  .IsSameOriginWith(app_url()));
  const web_app::AppBrowserController* const controller =
      web_app::AppBrowserController::From(popup_browser);
  ASSERT_TRUE(controller);
  EXPECT_TRUE(provider()
                  .registrar_unsafe()
                  .GetScopeExtensions(controller->app_id())
                  .empty());
  EXPECT_FALSE(controller->ShouldShowCustomTabBar());
  const std::u16string expected_origin_text =
      GetExpectedOriginText(in_scope_host_);
  EXPECT_EQ(expected_origin_text, controller->GetLaunchFlashText());
  {
    WebAppOriginText* origin_text = views::AsViewClass<WebAppOriginText>(
        BrowserView::GetBrowserViewForBrowser(popup_browser)
            ->GetViewByID(VIEW_ID_WEB_APP_ORIGIN_TEXT));
    ASSERT_TRUE(origin_text);
    OriginTextVisibilityWaiter origin_text_waiter(origin_text,
                                                  expected_origin_text);
    origin_text_waiter.WaitForOriginTextAnimation();
  }
  web_app::CloseAndWait(popup_browser);
}

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_OriginText,
                       AboutBlankPopupAfterHttpToHttpsUpgrade) {
  GURL::Replacements replacements;
  replacements.SetSchemeStr("http");
  const GURL http_app_url =
      url::Origin::Create(app_url()).GetURL().ReplaceComponents(replacements);
  const webapps::AppId app_id =
      helper()->InstallWebApp(browser()->GetProfile(), http_app_url);
  ASSERT_TRUE(provider().registrar_unsafe().GetScopeExtensions(app_id).empty());

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), app_url()));
  helper()->ReparentWebContentsIntoAppBrowserAndWait(
      browser()->GetTabStripModel()->GetActiveWebContents(), app_id);
  BrowserWindowInterface* const app_browser = helper()->app_browser();
  const web_app::AppBrowserController* const app_controller =
      web_app::AppBrowserController::From(app_browser);
  ASSERT_TRUE(app_controller);
  ASSERT_TRUE(app_controller->IsUrlInAppScope(app_url()));
  ASSERT_FALSE(app_controller->ShouldShowCustomTabBar());

  const GURL about_blank_url("about:blank?popup#fragment");
  BrowserWindowInterface* const popup_browser =
      OpenPopupAndWait(app_browser, about_blank_url, gfx::Size(500, 500));
  ASSERT_EQ(popup_browser->GetType(),
            BrowserWindowInterface::Type::TYPE_APP_POPUP);
  content::WebContents* const contents =
      popup_browser->GetTabStripModel()->GetActiveWebContents();
  EXPECT_EQ(about_blank_url, contents->GetLastCommittedURL());
  const url::Origin& origin =
      contents->GetPrimaryMainFrame()->GetLastCommittedOrigin();
  ASSERT_TRUE(origin.IsSameOriginWith(app_url()));
  ASSERT_FALSE(origin.IsSameOriginWith(http_app_url));
  const web_app::AppBrowserController* const popup_controller =
      web_app::AppBrowserController::From(popup_browser);
  ASSERT_TRUE(popup_controller);
  EXPECT_FALSE(popup_controller->ShouldShowCustomTabBar());
  web_app::CloseAndWait(popup_browser);
  web_app::CloseAndWait(app_browser);
}

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_OriginText,
                       OutOfScopeBarShown) {
  ASSERT_TRUE(embedded_https_test_server().Started());
  InstallAndLaunchWebApp();
  // Origin text should not show if out-of-scope bar is shown after navigation.
  const GURL nav_url = embedded_https_test_server().GetURL(
      out_of_scope_host_, "/web_apps/basic.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(helper()->app_browser(), nav_url));
  ui_test_utils::WaitForViewVisibility(helper()->app_browser(),
                                       VIEW_ID_WEB_APP_ORIGIN_TEXT, false);
  EXPECT_TRUE(web_app::AppBrowserController::From(helper()->app_browser())
                  ->ShouldShowCustomTabBar());
  ExpectLastCommittedUrl(nav_url);

  // Origin text should not show if navigating back to the start url.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(helper()->app_browser(), app_url()));
  ui_test_utils::WaitForViewVisibility(helper()->app_browser(),
                                       VIEW_ID_WEB_APP_ORIGIN_TEXT, false);
  EXPECT_FALSE(web_app::AppBrowserController::From(helper()->app_browser())
                   ->ShouldShowCustomTabBar());
  ExpectLastCommittedUrl(app_url());
}

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_OriginText,
                       ThemeColorChange) {
  ASSERT_TRUE(embedded_https_test_server().Started());
  InstallAndLaunchWebApp();
  content::WebContents* web_contents =
      helper()->app_browser()->GetTabStripModel()->GetActiveWebContents();
  content::AwaitDocumentOnLoadCompleted(web_contents);

  // Origin text should appear if theme color changes. This could happen when
  // navigating to a page within scope that has a different theme color.
  OriginTextVisibilityWaiter origin_text_waiter(
      helper()->origin_text_view(), GetExpectedOriginText(in_scope_host_));
  const GURL nav_url = embedded_https_test_server().GetURL(
      in_scope_host_, "/web_apps/basic_with_theme_color.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(helper()->app_browser(), nav_url));
  content::AwaitDocumentOnLoadCompleted(web_contents);
  EXPECT_EQ(GetFrameColor(helper()->app_browser()), SK_ColorYELLOW);
  origin_text_waiter.WaitForOriginTextAnimation();
  EXPECT_FALSE(web_app::AppBrowserController::From(helper()->app_browser())
                   ->ShouldShowCustomTabBar());
  ExpectLastCommittedUrl(nav_url);
}

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_OriginText,
                       OutOfScopeBarWithThemeColorChange) {
  ASSERT_TRUE(embedded_https_test_server().Started());
  InstallAndLaunchWebApp();
  content::WebContents* web_contents =
      helper()->app_browser()->GetTabStripModel()->GetActiveWebContents();
  content::AwaitDocumentOnLoadCompleted(web_contents);

  // Origin text should show if theme color changes even though out-of-scope bar
  // is shown after navigation.
  {
    OriginTextVisibilityWaiter origin_text_waiter(
        helper()->origin_text_view(), GetExpectedOriginText(in_scope_host_));
    const GURL nav_url = embedded_https_test_server().GetURL(
        out_of_scope_host_, "/web_apps/basic_with_theme_color.html");
    ASSERT_TRUE(ui_test_utils::NavigateToURL(helper()->app_browser(), nav_url));
    content::AwaitDocumentOnLoadCompleted(web_contents);
    EXPECT_EQ(GetFrameColor(helper()->app_browser()), SK_ColorYELLOW);

    // Existing behavior: origin text should be created with start URL when the
    // out-of-scope bar is shown. Behavior with scope_extensions: origin text
    // should be created with the URL of the page.
    origin_text_waiter.WaitForOriginTextAnimation();
    EXPECT_TRUE(web_app::AppBrowserController::From(helper()->app_browser())
                    ->ShouldShowCustomTabBar());
    ExpectLastCommittedUrl(nav_url);
  }

  // Origin text should not show if navigating back to the start url.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(helper()->app_browser(), app_url()));
  content::AwaitDocumentOnLoadCompleted(web_contents);
  ui_test_utils::WaitForViewVisibility(helper()->app_browser(),
                                       VIEW_ID_WEB_APP_ORIGIN_TEXT, false);
  EXPECT_FALSE(web_app::AppBrowserController::From(helper()->app_browser())
                   ->ShouldShowCustomTabBar());
  ExpectLastCommittedUrl(app_url());
}

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_OriginText,
                       WebAppOriginTextAccessibleProperties) {
  InstallAndLaunchWebApp();
  auto* origin_text = helper()->origin_text_view();
  ui::AXNodeData data;

  ASSERT_TRUE(origin_text);
  origin_text->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(data.role, ax::mojom::Role::kApplication);
  EXPECT_EQ(data.GetString16Attribute(ax::mojom::StringAttribute::kName),
            origin_text->GetLabelTextForTesting());
  EXPECT_EQ(origin_text->GetViewAccessibility().GetCachedName(),
            origin_text->GetLabelTextForTesting());

  helper()->SetOriginTextLabelForTesting(u"Sample Accessible Text");

  data = ui::AXNodeData();
  origin_text->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(data.GetString16Attribute(ax::mojom::StringAttribute::kName),
            origin_text->GetLabelTextForTesting());
  EXPECT_EQ(origin_text->GetViewAccessibility().GetCachedName(),
            origin_text->GetLabelTextForTesting());
}

class WebAppFrameToolbarBrowserTest_ScopeExtensionsOriginText
    : public WebAppFrameToolbarBrowserTest {
 public:
  static constexpr char in_scope_host_[] = "test.org";
  static constexpr char in_extended_scope_host_[] = "test.com";
  static constexpr char out_of_extended_scope_host_[] = "test.biz";
  static constexpr auto kAboutBlankUrls = std::to_array<std::string_view>({
      "about:blank",
      "about:blank?minHeight=360&minWidth=360",
      "about:blank#popup",
      "about:blank?minHeight=360&minWidth=360#popup",
  });

  std::u16string GetExpectedOriginText(const std::string& hostname) const {
    return base::StrCat(
        {base::ASCIIToUTF16(hostname), u":",
         base::NumberToString16(embedded_https_test_server().port())});
  }

  WebAppFrameToolbarBrowserTest_ScopeExtensionsOriginText() {
    WebAppToolbarButtonContainer::DisableAnimationForTesting(false);
  }
  ~WebAppFrameToolbarBrowserTest_ScopeExtensionsOriginText() override = default;

  void SetUpOnMainThread() override {
    web_app::WebAppProvider* provider =
        web_app::WebAppProvider::GetForTest(browser()->GetProfile());
    web_app::test::WaitUntilWebAppProviderAndSubsystemsReady(provider);

    auto origin_association_fetcher =
        std::make_unique<webapps::TestWebAppOriginAssociationFetcher>();
    test_origin_association_fetcher_ = origin_association_fetcher.get();
    provider->origin_association_manager().SetFetcherForTest(
        std::move(origin_association_fetcher));

    WebAppBrowserTestBase::SetUpOnMainThread();
  }

  void TearDownOnMainThread() override {
    test_origin_association_fetcher_ = nullptr;
    web_app::WebAppBrowserTestBase::TearDownOnMainThread();
  }

  std::string OriginAssociationFileFromAppIdentity(const GURL& app_identity,
                                                   std::string_view scope) {
    constexpr char kOriginAssociationTemplate[] = R"(
    {
      "$1": {
        "scope": "$2"
      }
    })";
    return base::ReplaceStringPlaceholders(
        kOriginAssociationTemplate, {app_identity.spec(), std::string(scope)},
        nullptr);
  }

  void ExpectLastCommittedUrl(const GURL& url) {
    EXPECT_EQ(url, helper()
                       ->app_browser()
                       ->GetTabStripModel()
                       ->GetActiveWebContents()
                       ->GetLastCommittedURL());
  }

  GURL app_url() {
    return embedded_https_test_server().GetURL(
        in_scope_host_,
        "/banners/"
        "manifest_test_page.html?manifest=manifest_scope_extensions.json");
  }

  GURL extension_url() {
    return embedded_https_test_server().GetURL(in_extended_scope_host_,
                                               "/ssl/blank_page.html");
  }

  void InstallAndLaunchWebApp(
      std::optional<std::string_view> association_scope = "/",
      bool has_origin_wildcard = false) {
    if (association_scope) {
      test_origin_association_fetcher_->SetData(
          {{url::Origin::Create(extension_url()),
            OriginAssociationFileFromAppIdentity(app_url(),
                                                 *association_scope)}});
    } else {
      test_origin_association_fetcher_->SetData({});
    }

    auto web_app_info =
        web_app::WebAppInstallInfo::CreateWithStartUrlForTesting(app_url());
    web_app_info->scope = app_url().GetWithoutFilename();
    web_app_info->title = u"scope_extensions test app";
    web_app_info->display_mode = web_app::DisplayMode::kStandalone;
    web_app_info->user_display_mode =
        web_app::mojom::UserDisplayMode::kStandalone;
    auto scope_extension = web_app::ScopeExtensionInfo::CreateForOrigin(
        url::Origin::Create(extension_url()), has_origin_wildcard);
    web_app_info->scope_extensions = {std::move(scope_extension)};

    webapps::AppId app_id = web_app::test::InstallWebApp(
        browser()->GetProfile(), std::move(web_app_info));
    content::TestNavigationObserver navigation_observer(app_url());
    navigation_observer.StartWatchingNewWebContents();
    BrowserWindowInterface* app_browser =
        web_app::LaunchWebAppBrowser(browser()->GetProfile(), app_id);
    helper()->SetViewFromAppBrowser(app_browser);

    OriginTextVisibilityWaiter origin_text_waiter(
        helper()->origin_text_view(), GetExpectedOriginText(in_scope_host_));
    navigation_observer.WaitForNavigationFinished();
    origin_text_waiter.WaitForOriginTextAnimation();
  }

  void CheckAboutBlankPopups(const GURL& opener_url, bool should_show_toolbar) {
    BrowserWindowInterface* const app_browser = helper()->app_browser();
    ASSERT_TRUE(ui_test_utils::NavigateToURL(app_browser, opener_url));
    const gfx::Size size(500, 500);
    for (std::string_view url : kAboutBlankUrls) {
      SCOPED_TRACE(url);
      BrowserWindowInterface* const popup_browser =
          OpenPopupAndWait(app_browser, GURL(url), size);
      ASSERT_EQ(popup_browser->GetType(),
                BrowserWindowInterface::Type::TYPE_APP_POPUP);
      content::WebContents* const contents =
          popup_browser->GetTabStripModel()->GetActiveWebContents();
      ASSERT_TRUE(contents->GetPrimaryMainFrame()
                      ->GetLastCommittedOrigin()
                      .IsSameOriginWith(opener_url));
      web_app::AppBrowserController* const controller =
          web_app::AppBrowserController::From(popup_browser);
      ASSERT_TRUE(controller);
      EXPECT_EQ(should_show_toolbar, controller->ShouldShowCustomTabBar());
      EXPECT_EQ(u"about:blank", controller->GetFormattedUrlOrigin());
      const std::u16string expected_origin_text =
          should_show_toolbar ? u"about:blank"
                              : GetExpectedOriginText(opener_url.GetHost());
      EXPECT_EQ(expected_origin_text, controller->GetLaunchFlashText());
      // Wait for only one of the animations to reduce timeout risk on slow
      // bots. The expected text is still checked for every URL above.
      if (!should_show_toolbar && url == kAboutBlankUrls.front()) {
        WebAppOriginText* origin_text = views::AsViewClass<WebAppOriginText>(
            BrowserView::GetBrowserViewForBrowser(popup_browser)
                ->GetViewByID(VIEW_ID_WEB_APP_ORIGIN_TEXT));
        ASSERT_TRUE(origin_text);
        OriginTextVisibilityWaiter origin_text_waiter(origin_text,
                                                      expected_origin_text);
        origin_text_waiter.WaitForOriginTextAnimation();
      }
#if !BUILDFLAG(IS_LINUX)
      // Match the platform restriction on InScopePWAPopupsHaveCorrectSize.
      // The toolbar decision for an about:blank popup is made from the
      // inherited origin as soon as the window exists, before the requested
      // popup size is applied in OnReceivedInitialURL(), so the content area
      // keeps its requested size whether or not the toolbar is shown.
      controller->UpdateCustomTabBarVisibility(false);
      EXPECT_EQ(size,
                BrowserWindow::FromBrowser(popup_browser)->GetContentsSize());
#endif
      web_app::CloseAndWait(popup_browser);
    }
  }

 private:
  raw_ptr<webapps::TestWebAppOriginAssociationFetcher>
      test_origin_association_fetcher_ = nullptr;

  gfx::ScopedAnimationDurationScaleMode scoped_animation_duration_scale_mode_{
      gfx::ScopedAnimationDurationScaleMode::NON_ZERO_DURATION};
};

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_ScopeExtensionsOriginText,
                       AboutBlankPopupInPrimaryScope) {
  InstallAndLaunchWebApp();
  CheckAboutBlankPopups(app_url(), /*should_show_toolbar=*/false);
}

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_ScopeExtensionsOriginText,
                       AboutBlankPopupInExtendedScope) {
  InstallAndLaunchWebApp();
  ASSERT_TRUE(web_app::AppBrowserController::From(helper()->app_browser())
                  ->IsUrlInAppScope(extension_url()));
  CheckAboutBlankPopups(extension_url(), /*should_show_toolbar=*/false);
}

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_ScopeExtensionsOriginText,
                       AboutBlankPopupOutsideExtendedScope) {
  InstallAndLaunchWebApp();
  const GURL out_of_scope_url = embedded_https_test_server().GetURL(
      out_of_extended_scope_host_, "/ssl/blank_page.html");
  ASSERT_FALSE(web_app::AppBrowserController::From(helper()->app_browser())
                   ->IsUrlInAppScope(out_of_scope_url));
  CheckAboutBlankPopups(out_of_scope_url, /*should_show_toolbar=*/true);
}

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_ScopeExtensionsOriginText,
                       AboutBlankPopupWithUnvalidatedExtension) {
  InstallAndLaunchWebApp(/*association_scope=*/std::nullopt);
  const web_app::AppBrowserController* const controller =
      web_app::AppBrowserController::From(helper()->app_browser());
  ASSERT_TRUE(provider()
                  .registrar_unsafe()
                  .GetValidatedScopeExtensions(controller->app_id())
                  .empty());
  ASSERT_FALSE(controller->IsUrlInAppScope(extension_url()));
  CheckAboutBlankPopups(extension_url(), /*should_show_toolbar=*/true);
}

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_ScopeExtensionsOriginText,
                       AboutBlankPopupWithPathRestrictedExtension) {
  InstallAndLaunchWebApp(/*association_scope=*/"/ssl/");
  const web_app::AppBrowserController* const controller =
      web_app::AppBrowserController::From(helper()->app_browser());
  ASSERT_TRUE(controller->IsUrlInAppScope(extension_url()));
  ASSERT_FALSE(controller->IsUrlInAppScope(
      url::Origin::Create(extension_url()).GetURL()));
  CheckAboutBlankPopups(extension_url(), /*should_show_toolbar=*/true);
}

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_ScopeExtensionsOriginText,
                       AboutBlankPopupInWildcardExtendedScope) {
  InstallAndLaunchWebApp(/*association_scope=*/"/",
                         /*has_origin_wildcard=*/true);
  const GURL subdomain_url = embedded_https_test_server().GetURL(
      "sub.test.com", "/ssl/blank_page.html");
  const GURL lookalike_url = embedded_https_test_server().GetURL(
      "not-test.com", "/ssl/blank_page.html");
  const web_app::AppBrowserController* const controller =
      web_app::AppBrowserController::From(helper()->app_browser());
  ASSERT_TRUE(controller->IsUrlInAppScope(subdomain_url));
  ASSERT_FALSE(controller->IsUrlInAppScope(lookalike_url));
  CheckAboutBlankPopups(subdomain_url, /*should_show_toolbar=*/false);
  CheckAboutBlankPopups(lookalike_url, /*should_show_toolbar=*/true);
}

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_ScopeExtensionsOriginText,
                       AboutBlankPopupWithWildcardAssociationPath) {
  InstallAndLaunchWebApp(/*association_scope=*/"/ssl/",
                         /*has_origin_wildcard=*/true);
  const GURL subdomain_url = embedded_https_test_server().GetURL(
      "sub.test.com", "/ssl/blank_page.html");
  const web_app::AppBrowserController* const controller =
      web_app::AppBrowserController::From(helper()->app_browser());
  // Existing scope matching restricts the exact host's path, but matches
  // wildcard subdomains by origin.
  ASSERT_FALSE(controller->IsUrlInAppScope(
      url::Origin::Create(extension_url()).GetURL()));
  ASSERT_TRUE(
      controller->IsUrlInAppScope(url::Origin::Create(subdomain_url).GetURL()));
  CheckAboutBlankPopups(extension_url(), /*should_show_toolbar=*/true);
  CheckAboutBlankPopups(subdomain_url, /*should_show_toolbar=*/false);
}

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_ScopeExtensionsOriginText,
                       AboutBlankAppWindowInExtendedScope) {
  InstallAndLaunchWebApp();
  BrowserWindowInterface* const app_browser = helper()->app_browser();
  ASSERT_EQ(app_browser->GetType(), BrowserWindowInterface::Type::TYPE_APP);
  content::WebContents* const contents =
      app_browser->GetTabStripModel()->GetActiveWebContents();
  const web_app::AppBrowserController* const controller =
      web_app::AppBrowserController::From(app_browser);
  for (std::string_view url : kAboutBlankUrls) {
    SCOPED_TRACE(url);
    ASSERT_TRUE(ui_test_utils::NavigateToURL(app_browser, extension_url()));
    ASSERT_TRUE(content::NavigateToURLFromRenderer(contents, GURL(url)));
    ASSERT_TRUE(contents->GetPrimaryMainFrame()
                    ->GetLastCommittedOrigin()
                    .IsSameOriginWith(extension_url()));
    EXPECT_TRUE(controller->ShouldShowCustomTabBar());
    EXPECT_EQ(u"about:blank", controller->GetFormattedUrlOrigin());
    EXPECT_EQ(u"about:blank", controller->GetLaunchFlashText());
  }
}

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_ScopeExtensionsOriginText,
                       AboutBlankPopupWithOpaqueOrigin) {
  InstallAndLaunchWebApp();
  const GURL about_blank_url("about:blank?opaque#popup");
  BrowserWindowInterface* const popup_browser = OpenPopupAndWait(
      helper()->app_browser(), GURL("about:blank"), gfx::Size(500, 500));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(popup_browser, about_blank_url));
  content::WebContents* const contents =
      popup_browser->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(
      contents->GetPrimaryMainFrame()->GetLastCommittedOrigin().opaque());
  const web_app::AppBrowserController* const controller =
      web_app::AppBrowserController::From(popup_browser);
  EXPECT_TRUE(controller->ShouldShowCustomTabBar());
  EXPECT_EQ(web_app::AppBrowserController::FormatUrlOrigin(about_blank_url),
            controller->GetFormattedUrlOrigin());
  EXPECT_EQ(u"about:blank", controller->GetLaunchFlashText());
  web_app::CloseAndWait(popup_browser);
}

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_ScopeExtensionsOriginText,
                       AboutBlankPopupAfterOpenerNavigation) {
  InstallAndLaunchWebApp();
  BrowserWindowInterface* const app_browser = helper()->app_browser();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(app_browser, extension_url()));
  BrowserWindowInterface* const popup_browser = OpenPopupAndWait(
      app_browser, GURL("about:blank?popup"), gfx::Size(500, 500));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(app_browser, app_url()));
  content::WebContents* const contents =
      popup_browser->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(contents->GetPrimaryMainFrame()
                  ->GetLastCommittedOrigin()
                  .IsSameOriginWith(extension_url()));
  const web_app::AppBrowserController* const controller =
      web_app::AppBrowserController::From(popup_browser);
  EXPECT_FALSE(controller->ShouldShowCustomTabBar());
  EXPECT_EQ(u"about:blank", controller->GetFormattedUrlOrigin());
  EXPECT_EQ(GetExpectedOriginText(in_extended_scope_host_),
            controller->GetLaunchFlashText());
  web_app::CloseAndWait(popup_browser);
}

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_ScopeExtensionsOriginText,
                       AboutBlankPopupPendingOutOfScopeNavigation) {
  InstallAndLaunchWebApp();
  BrowserWindowInterface* const app_browser = helper()->app_browser();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(app_browser, extension_url()));
  const GURL about_blank_url("about:blank?popup#fragment");
  BrowserWindowInterface* const popup_browser =
      OpenPopupAndWait(app_browser, about_blank_url, gfx::Size(500, 500));
  const web_app::AppBrowserController* const controller =
      web_app::AppBrowserController::From(popup_browser);
  EXPECT_FALSE(controller->ShouldShowCustomTabBar());
  EXPECT_EQ(GetExpectedOriginText(in_extended_scope_host_),
            controller->GetLaunchFlashText());

  content::WebContents* const contents =
      popup_browser->GetTabStripModel()->GetActiveWebContents();
  const GURL out_of_scope_url = embedded_https_test_server().GetURL(
      out_of_extended_scope_host_, "/ssl/blank_page.html");
  content::TestNavigationManager navigation_manager(contents, out_of_scope_url);
  ui_test_utils::NavigateToURLWithDisposition(
      popup_browser, out_of_scope_url,
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_NO_WAIT);
  ASSERT_TRUE(navigation_manager.WaitForRequestStart());
  ASSERT_EQ(about_blank_url, contents->GetLastCommittedURL());
  ASSERT_EQ(out_of_scope_url, contents->GetVisibleURL());
  ASSERT_TRUE(contents->GetPrimaryMainFrame()
                  ->GetLastCommittedOrigin()
                  .IsSameOriginWith(extension_url()));
  EXPECT_TRUE(controller->ShouldShowCustomTabBar());
  EXPECT_EQ(u"about:blank", controller->GetLaunchFlashText());

  ASSERT_TRUE(navigation_manager.WaitForNavigationFinished());
  ASSERT_TRUE(navigation_manager.was_successful());
  EXPECT_TRUE(controller->ShouldShowCustomTabBar());
  EXPECT_EQ(GetExpectedOriginText(out_of_extended_scope_host_),
            controller->GetFormattedUrlOrigin());
  web_app::CloseAndWait(popup_browser);
}

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_ScopeExtensionsOriginText,
                       ExtendedScope) {
  ASSERT_TRUE(embedded_https_test_server().Started());
  InstallAndLaunchWebApp();
  content::WebContents* web_contents =
      helper()->app_browser()->GetTabStripModel()->GetActiveWebContents();
  content::AwaitDocumentOnLoadCompleted(web_contents);
  {
    // Navigate to another origin that is within extended scope. Origin text
    // should show as there is a change in origin.
    OriginTextVisibilityWaiter origin_text_waiter(
        helper()->origin_text_view(),
        GetExpectedOriginText(in_extended_scope_host_));
    ASSERT_TRUE(
        ui_test_utils::NavigateToURL(helper()->app_browser(), extension_url()));
    content::AwaitDocumentOnLoadCompleted(web_contents);
    origin_text_waiter.WaitForOriginTextAnimation();
    EXPECT_FALSE(web_app::AppBrowserController::From(helper()->app_browser())
                     ->ShouldShowCustomTabBar());
    ExpectLastCommittedUrl(extension_url());
  }
  {
    // Origin text should show if navigating back to the start url as there is a
    // change in origin.
    OriginTextVisibilityWaiter origin_text_waiter(
        helper()->origin_text_view(), GetExpectedOriginText(in_scope_host_));
    ASSERT_TRUE(
        ui_test_utils::NavigateToURL(helper()->app_browser(), app_url()));
    content::AwaitDocumentOnLoadCompleted(web_contents);
    origin_text_waiter.WaitForOriginTextAnimation();
    EXPECT_FALSE(web_app::AppBrowserController::From(helper()->app_browser())
                     ->ShouldShowCustomTabBar());
    ExpectLastCommittedUrl(app_url());
  }
}

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_ScopeExtensionsOriginText,
                       ExtendedScopeToOutOfScope) {
  ASSERT_TRUE(embedded_https_test_server().Started());
  InstallAndLaunchWebApp();
  content::WebContents* web_contents =
      helper()->app_browser()->GetTabStripModel()->GetActiveWebContents();
  content::AwaitDocumentOnLoadCompleted(web_contents);
  {
    // Navigate to another origin that is within extended scope.
    OriginTextVisibilityWaiter origin_text_waiter(
        helper()->origin_text_view(),
        GetExpectedOriginText(in_extended_scope_host_));
    ASSERT_TRUE(
        ui_test_utils::NavigateToURL(helper()->app_browser(), extension_url()));
    content::AwaitDocumentOnLoadCompleted(web_contents);
    origin_text_waiter.WaitForOriginTextAnimation();
    EXPECT_FALSE(web_app::AppBrowserController::From(helper()->app_browser())
                     ->ShouldShowCustomTabBar());
    ExpectLastCommittedUrl(extension_url());
  }
  // From extended scope, navigate to another origin out of scope. Origin text
  // should not show because out-of-scope bar is shown.
  const GURL nav_url = embedded_https_test_server().GetURL(
      out_of_extended_scope_host_, "/web_apps/basic.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(helper()->app_browser(), nav_url));
  content::AwaitDocumentOnLoadCompleted(web_contents);
  ui_test_utils::WaitForViewVisibility(helper()->app_browser(),
                                       VIEW_ID_WEB_APP_ORIGIN_TEXT, false);
  EXPECT_TRUE(web_app::AppBrowserController::From(helper()->app_browser())
                  ->ShouldShowCustomTabBar());
  ExpectLastCommittedUrl(nav_url);
}

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarBrowserTest_ScopeExtensionsOriginText,
                       ExtendedScopeThemeColorChange) {
  ASSERT_TRUE(embedded_https_test_server().Started());
  InstallAndLaunchWebApp();
  content::WebContents* web_contents =
      helper()->app_browser()->GetTabStripModel()->GetActiveWebContents();
  content::AwaitDocumentOnLoadCompleted(web_contents);
  {
    // Navigate to another origin that is within extended scope.
    OriginTextVisibilityWaiter origin_text_waiter(
        helper()->origin_text_view(),
        GetExpectedOriginText(in_extended_scope_host_));
    ASSERT_TRUE(
        ui_test_utils::NavigateToURL(helper()->app_browser(), extension_url()));
    content::AwaitDocumentOnLoadCompleted(web_contents);
    origin_text_waiter.WaitForOriginTextAnimation();
    EXPECT_FALSE(web_app::AppBrowserController::From(helper()->app_browser())
                     ->ShouldShowCustomTabBar());
    ExpectLastCommittedUrl(extension_url());
  }
  {
    // From extended scope, navigate to another origin out of scope. Origin text
    // should be shown because theme color changes, even though out-of-scope bar
    // is shown.
    OriginTextVisibilityWaiter origin_text_waiter(
        helper()->origin_text_view(),
        GetExpectedOriginText(out_of_extended_scope_host_));
    const GURL nav_url = embedded_https_test_server().GetURL(
        out_of_extended_scope_host_, "/web_apps/basic_with_theme_color.html");
    ASSERT_TRUE(ui_test_utils::NavigateToURL(helper()->app_browser(), nav_url));
    content::AwaitDocumentOnLoadCompleted(web_contents);
    origin_text_waiter.WaitForOriginTextAnimation();
    EXPECT_EQ(GetFrameColor(helper()->app_browser()), SK_ColorYELLOW);
    EXPECT_TRUE(web_app::AppBrowserController::From(helper()->app_browser())
                    ->ShouldShowCustomTabBar());
    ExpectLastCommittedUrl(nav_url);
  }
}

using WebAppFrameToolbarUninstallButtonTest =
    WebAppFrameToolbarBrowserTest_WindowControlsOverlay;

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarUninstallButtonTest, ButtonExists) {
  const GURL app_url("https://test.org");
  helper()->InstallAndLaunchWebApp(browser(), app_url);

  WebAppToolbarButtonContainer* toolbar_right_container =
      helper()->GetWebAppFrameToolbar()->get_right_container_for_testing();

  // First launch: uninstall button should be visible.
  EXPECT_NE(toolbar_right_container->uninstall_button(), nullptr);
  EXPECT_TRUE(toolbar_right_container->uninstall_button()->GetVisible());
}

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarUninstallButtonTest,
                       NotVisibleOnSecondLaunch) {
  const GURL app_url("https://test.org");
  webapps::AppId app_id = helper()->InstallAndLaunchWebApp(browser(), app_url);

  WebAppToolbarButtonContainer* toolbar_right_container =
      helper()->GetWebAppFrameToolbar()->get_right_container_for_testing();

  // First launch: uninstall button should be visible.
  EXPECT_NE(toolbar_right_container->uninstall_button(), nullptr);
  EXPECT_TRUE(toolbar_right_container->uninstall_button()->GetVisible());

  // Close the app and launch it again.
  BrowserWindowInterface* app_browser = helper()->app_browser();
  ui_test_utils::BrowserDestroyedObserver browser_destroyed_observer(
      app_browser);
  app_browser->GetWindow()->Close();
  browser_destroyed_observer.Wait();

  helper()->LaunchWebAppBrowserAndWait(browser()->GetProfile(), app_id);
  toolbar_right_container =
      helper()->GetWebAppFrameToolbar()->get_right_container_for_testing();

  // Second launch: uninstall button should NOT be present.
  EXPECT_EQ(toolbar_right_container->uninstall_button(), nullptr);
}

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarUninstallButtonTest, AppRemoved) {
  base::HistogramTester histogram_tester;
  const GURL app_url("https://test.org");
  webapps::AppId app_id = helper()->InstallAndLaunchWebApp(browser(), app_url);

  WebAppToolbarButtonContainer* toolbar_right_container =
      helper()->GetWebAppFrameToolbar()->get_right_container_for_testing();

  // First launch: uninstall button should be visible.
  EXPECT_NE(toolbar_right_container->uninstall_button(), nullptr);
  EXPECT_TRUE(toolbar_right_container->uninstall_button()->GetVisible());

  auto uninstall_dialog_waiter =
      std::make_unique<views::NamedWidgetShownWaiter>(
          views::test::AnyWidgetTestPasskey{},
          "WebAppUninstallDialogDelegateView");
  BrowserWindowInterface* app_browser = helper()->app_browser();
  ui_test_utils::BrowserDestroyedObserver browser_destroyed_observer(
      app_browser);

  // Trigger uninstall by clicking the button, waiting for the uninstall dialog
  // to show up, and then accepting that dialog. A successful uninstall should
  // close the browser window.
  views::test::ButtonTestApi test_api(
      toolbar_right_container->uninstall_button());
  test_api.NotifyClick(ui::MouseEvent(
      ui::EventType::kMousePressed, gfx::Point(), gfx::Point(),
      base::TimeTicks(), ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON));
  views::Widget* uninstall_dialog =
      uninstall_dialog_waiter->WaitIfNeededAndGet();
  views::test::AcceptDialog(uninstall_dialog);
  browser_destroyed_observer.Wait();

  // Verify the app has been removed from the web app registry.
  EXPECT_FALSE(
      web_app::WebAppProvider::GetForWebApps(browser()->GetProfile())
          ->registrar_unsafe()
          .AppMatches(app_id,
                      web_app::WebAppFilter::IsAppEligibleForManifestUpdate()));
  EXPECT_THAT(histogram_tester.GetAllSamples("Webapp.Install.UninstallEvent"),
              base::BucketsAre(base::Bucket(
                  webapps::WebappUninstallSource::kToolbarPostInstall, 1)));
}

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarUninstallButtonTest,
                       NotVisibleForPreinstalledApp) {
  const GURL app_url("https://test.org");
  auto web_app_info =
      web_app::WebAppInstallInfo::CreateWithStartUrlForTesting(app_url);
  web_app_info->scope = app_url;
  web_app_info->title = u"preinstalled app";
  webapps::AppId app_id = web_app::test::InstallWebApp(
      browser()->GetProfile(), std::move(web_app_info),
      /*overwrite_existing_manifest_fields=*/false,
      webapps::WebappInstallSource::INTERNAL_DEFAULT);
  helper()->LaunchWebAppBrowserAndWait(browser()->GetProfile(), app_id);

  WebAppToolbarButtonContainer* toolbar_right_container =
      helper()->GetWebAppFrameToolbar()->get_right_container_for_testing();
  EXPECT_EQ(toolbar_right_container->uninstall_button(), nullptr);
}

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarUninstallButtonTest,
                       VisibleOnReparent) {
  const GURL app_url("https://test.org");
  EXPECT_TRUE(ui_test_utils::NavigateToURL(browser(), app_url));

  // Install the app without launching it.
  content::WebContents* contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  auto web_app_info =
      web_app::WebAppInstallInfo::CreateWithStartUrlForTesting(app_url);
  web_app_info->scope = app_url;
  web_app_info->title = u"test app";
  webapps::AppId app_id = web_app::test::InstallWebApp(browser()->GetProfile(),
                                                       std::move(web_app_info));

  // Reparent the web contents into an app window, so that it gets treated as
  // a first launch, and the uninstall button shows up.
  helper()->ReparentWebContentsIntoAppBrowserAndWait(contents, app_id);

  WebAppToolbarButtonContainer* toolbar_right_container =
      helper()->GetWebAppFrameToolbar()->get_right_container_for_testing();
  EXPECT_NE(toolbar_right_container->uninstall_button(), nullptr);
  EXPECT_TRUE(toolbar_right_container->uninstall_button()->GetVisible());
}

IN_PROC_BROWSER_TEST_F(WebAppFrameToolbarUninstallButtonTest,
                       RemovedWhenWindowControlsOverlayToggled) {
  InstallAndLaunchWebApp();

  WebAppToolbarButtonContainer* toolbar_right_container =
      helper()->GetWebAppFrameToolbar()->get_right_container_for_testing();

  // First launch: uninstall button should be visible before WCO mode is
  // enabled.
  EXPECT_NE(toolbar_right_container->uninstall_button(), nullptr);
  EXPECT_TRUE(toolbar_right_container->uninstall_button()->GetVisible());

  // Toggle WCO mode on. Once enabled, the ephemeral uninstall button is
  // removed.
  ToggleWindowControlsOverlayAndWait();
  EXPECT_EQ(toolbar_right_container->uninstall_button(), nullptr);
}
