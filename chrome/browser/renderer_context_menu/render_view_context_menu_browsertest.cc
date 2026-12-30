// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/renderer_context_menu/render_view_context_menu.h"

#include <algorithm>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "base/base64.h"
#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/rtl.h"
#include "base/i18n/test/scoped_rtl_for_testing.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/statistics_recorder.h"
#include "base/notreached.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/bind_post_task.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/repeating_test_future.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/threading/thread_restrictions.h"
#include "base/time/time.h"
#include "base/values.h"
#include "base/version_info/version_info.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/context_hub/context_hub_service.h"
#include "chrome/browser/context_hub/context_hub_service_factory.h"
#include "chrome/browser/context_hub/features.h"
#include "chrome/browser/context_hub/memory_bank/memory_bank.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_panel_controller.h"
#include "chrome/browser/contextual_tasks/search_journey_tracker.h"
#include "chrome/browser/contextual_tasks/search_journey_tracker_factory.h"
#include "chrome/browser/devtools/devtools_availability_checker.h"
#include "chrome/browser/download/download_stats.h"
#include "chrome/browser/download/download_test_file_activity_observer.h"
#include "chrome/browser/enterprise/data_controls/desktop_data_controls_dialog_test_helper.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/provider_features.h"
#include "chrome/browser/lens/region_search/lens_region_search_controller.h"
#include "chrome/browser/pdf/pdf_extension_test_base.h"
#include "chrome/browser/pdf/pdf_extension_test_util.h"
#include "chrome/browser/pdf/test_mime_handler_stream_manager.h"
#include "chrome/browser/policy/developer_tools_policy_handler.h"
#include "chrome/browser/policy/profile_policy_connector.h"
#include "chrome/browser/preloading/scoped_prewarm_feature_list.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_impl.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_window.h"
#include "chrome/browser/renderer_context_menu/render_view_context_menu_browsertest_util.h"
#include "chrome/browser/renderer_context_menu/render_view_context_menu_test_util.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/send_tab_to_self/send_tab_to_self_util.h"
#include "chrome/browser/sessions/session_restore.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/signin_util.h"
#include "chrome/browser/supervised_user/supervised_user_service_factory.h"
#include "chrome/browser/supervised_user/supervised_user_test_util.h"
#include "chrome/browser/sync/send_tab_to_self_sync_service_factory.h"
#include "chrome/browser/ui/browser_command_controller.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_web_contents_delegate/browser_web_contents_delegate.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_manager.h"
#include "chrome/browser/ui/initial_webui/initial_webui_metrics_service.h"
#include "chrome/browser/ui/initial_webui/initial_webui_utils.h"
#include "chrome/browser/ui/initial_webui/initial_webui_window_metrics_manager.h"
#include "chrome/browser/ui/read_anything/read_anything_entry_point_controller.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/startup/startup_types.h"
#include "chrome/browser/ui/tabs/features.h"
#include "chrome/browser/ui/tabs/split_tab_metrics.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/toasts/toast_controller.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/web_applications/test/web_app_browsertest_util.h"
#include "chrome/browser/ui/webui/context_hub/context_hub.mojom-features.h"
#include "chrome/browser/web_applications/os_integration/os_integration_manager.h"
#include "chrome/browser/web_applications/test/os_integration_test_override_impl.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/browser/web_applications/web_app_command_scheduler.h"
#include "chrome/browser/web_applications/web_app_install_info.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/browser/web_applications/web_app_registrar.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_render_frame.mojom.h"
#include "chrome/common/pref_names.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/chrome_test_path_utils.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/mixin_based_in_process_browser_test.h"
#include "chrome/test/base/search_test_utils.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/supervised_user/embedded_test_server_setup_mixin.h"
#include "chrome/test/supervised_user/supervision_mixin.h"
#include "components/compose/buildflags.h"
#include "components/contextual_tasks/public/features.h"
#include "components/enterprise/data_controls/core/browser/features.h"
#include "components/enterprise/data_controls/core/browser/rule.h"
#include "components/enterprise/data_controls/core/browser/test_utils.h"
#include "components/lens/buildflags.h"
#include "components/lens/lens_features.h"
#include "components/lens/lens_metadata.mojom.h"
#include "components/lens/lens_overlay_permission_utils.h"
#include "components/lens/lens_testing_utils.h"
#include "components/lens/lens_url_utils.h"
#include "components/omnibox/browser/aim_eligibility_service_features.h"
#include "components/omnibox/browser/location_bar_model.h"
#include "components/pdf/browser/pdf_frame_util.h"
#include "components/policy/core/browser/url_list/url_list_policy_pref_names.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/policy/core/common/policy_service.h"
#include "components/prefs/pref_service.h"
#include "components/search_engines/search_engines_pref_names.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_service.h"
#include "components/send_tab_to_self/entry_point_display_reason.h"
#include "components/send_tab_to_self/features.h"
#include "components/send_tab_to_self/stub_send_tab_to_self_sync_service.h"
#include "components/services/app_service/public/cpp/app_launch_params.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/supervised_user/core/browser/supervised_user_service.h"
#include "components/supervised_user/core/common/pref_names.h"
#include "components/supervised_user/test_support/kids_management_api_server_mock.h"
#include "components/tabs/public/split_tab_data.h"
#include "components/webapps/browser/installable/installable_metrics.h"
#include "components/webapps/browser/uninstall_result_code.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/context_menu_params.h"
#include "content/public/browser/download_manager.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_view_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/download_test_observer.h"
#include "content/public/test/hit_test_region_observer.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_utils.h"
#include "extensions/buildflags/buildflags.h"
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "extensions/common/extension.h"
#include "extensions/test/test_extension_dir.h"
#endif
#include "media/base/media_switches.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "net/base/load_flags.h"
#include "net/base/net_errors.h"
#include "net/dns/mock_host_resolver.h"
#include "net/http/http_util.h"
#include "net/test/embedded_test_server/controllable_http_response.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "pdf/buildflags.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/service_manager/public/cpp/interface_provider.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_provider.h"
#include "third_party/blink/public/common/context_menu_data/context_menu_data.h"
#include "third_party/blink/public/common/context_menu_data/edit_flags.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/page_state/page_state.h"
#include "third_party/blink/public/common/page_state/page_state_serialization.h"
#include "third_party/blink/public/common/switches.h"
#include "third_party/blink/public/mojom/context_menu/context_menu.mojom.h"
#include "third_party/blink/public/mojom/frame/frame.mojom.h"
#include "third_party/blink/public/mojom/loader/resource_load_info.mojom.h"
#include "third_party/libwebp/src/src/webp/decode.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/emoji/emoji_panel_helper.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/menu_model.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/scoped_time.h"
#include "ui/base/ui_base_types.h"
#include "ui/gfx/codec/jpeg_codec.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/point_conversions.h"
#include "ui/gfx/geometry/point_f.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/tab_contents/chrome_web_contents_menu_helper.h"
#include "chrome/browser/ui/views/context_hub/memory_banks_palette_bubble_controller.h"
#include "chrome/browser/ui/views/context_hub/save_to_memory_bank_bubble_controller.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_webui_profile.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_webui_user_profile.h"
#endif

#if BUILDFLAG(ENABLE_COMPOSE)
#include "chrome/browser/compose/mock_chrome_compose_client.h"
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/public/cpp/clipboard_history_controller.h"
#include "ash/wm/window_pin_util.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/test_simple_task_runner.h"
#include "chrome/browser/ash/boca/on_task/on_task_locked_controller.h"
#include "chrome/browser/ui/chromeos/locked_state/locked_state_controller.h"
#include "chromeos/ui/clipboard_history/clipboard_history_types.h"
#include "ui/aura/window.h"
#include "ui/base/clipboard/clipboard_buffer.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/events/test/event_generator.h"
#include "ui/strings/grit/ui_strings.h"
#include "ui/views/controls/menu/menu_controller.h"
#include "ui/views/controls/menu/menu_item_view.h"
#endif

#if defined(USE_AURA)
#include "content/public/test/context_menu_interceptor.h"
#include "mojo/public/cpp/bindings/associated_receiver.h"
#include "ui/aura/window.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/test/test_clipboard.h"
#endif

#if BUILDFLAG(ENABLE_LENS_DESKTOP_GOOGLE_BRANDED_FEATURES)
#include "chrome/browser/ui/lens/lens_overlay_controller.h"
#include "components/lens/lens_overlay_permission_utils.h"
#include "ui/events/test/event_generator.h"
#include "ui/views/widget/any_widget_observer.h"
#include "ui/views/widget/widget.h"
#endif

using content::WebContents;
using web_app::WebAppProvider;
using webapps::AppId;

using ::testing::_;
using ::testing::Return;
using ::testing::TestWithParam;

namespace {

constexpr int kMaxOpenLinkInProfileItems = 100;
constexpr int IDC_OPEN_LINK_IN_PROFILE_LAST =
    IDC_OPEN_LINK_IN_PROFILE_FIRST + kMaxOpenLinkInProfileItems - 1;

const char kAppUrl1[] = "https://www.google.com/";
const char kAppUrl2[] = "https://docs.google.com/";

class AllowPreCommitInputFlagMixin : public InProcessBrowserTestMixin {
 public:
  AllowPreCommitInputFlagMixin() = delete;
  explicit AllowPreCommitInputFlagMixin(InProcessBrowserTestMixinHost& host)
      : InProcessBrowserTestMixin(&host) {}
  AllowPreCommitInputFlagMixin(const AllowPreCommitInputFlagMixin&) = delete;
  AllowPreCommitInputFlagMixin& operator=(const AllowPreCommitInputFlagMixin&) =
      delete;
  ~AllowPreCommitInputFlagMixin() override = default;

  void SetUpCommandLine(base::CommandLine* command_line) override {
    // Tests in this suite make use of documents with no significant
    // rendered content, and such documents do not accept input for 500ms
    // unless we allow it.
    command_line->AppendSwitch(blink::switches::kAllowPreCommitInput);
  }
};

class ContextMenuBrowserTestBase : public MixinBasedInProcessBrowserTest {
 protected:
  ContextMenuBrowserTestBase() {
    scoped_feature_list_.InitWithFeatures(
        {media::kContextMenuSearchForVideoFrame}, {});
  }

  std::unique_ptr<TestRenderViewContextMenu> CreateContextMenuMediaTypeNone(
      const GURL& unfiltered_url,
      const GURL& url) {
    return CreateContextMenu(unfiltered_url, url, std::u16string(),
                             blink::mojom::ContextMenuDataMediaType::kNone,
                             ui::mojom::MenuSourceType::kNone);
  }

  std::unique_ptr<TestRenderViewContextMenu>
  CreateContextMenuMediaTypeNoneInWebContents(WebContents* web_contents,
                                              const GURL& unfiltered_url,
                                              const GURL& url) {
    return CreateContextMenuInWebContents(
        web_contents, unfiltered_url, url, std::u16string(),
        blink::mojom::ContextMenuDataMediaType::kNone,
        ui::mojom::MenuSourceType::kNone);
  }

  std::unique_ptr<TestRenderViewContextMenu> CreateContextMenuMediaTypeImage(
      const GURL& url) {
    return CreateContextMenu(GURL(), url, std::u16string(),
                             blink::mojom::ContextMenuDataMediaType::kImage,
                             ui::mojom::MenuSourceType::kNone);
  }

  std::unique_ptr<TestRenderViewContextMenu>
  CreateContextMenuForTextInWebContents(const std::u16string& selection_text) {
    WebContents* web_contents =
        browser()->GetTabStripModel()->GetActiveWebContents();
    content::ContextMenuParams params;
    params.media_type = blink::mojom::ContextMenuDataMediaType::kNone;
    params.selection_text = selection_text;
    params.page_url = web_contents->GetVisibleURL();
    params.source_type = ui::mojom::MenuSourceType::kNone;
#if BUILDFLAG(IS_MAC)
    params.writing_direction_default = 0;
    params.writing_direction_left_to_right = 0;
    params.writing_direction_right_to_left = 0;
#endif
    auto menu = std::make_unique<TestRenderViewContextMenu>(
        *web_contents->GetPrimaryMainFrame(), params);
    menu->Init();
    return menu;
  }

  std::unique_ptr<TestRenderViewContextMenu> CreateContextMenu(
      const GURL& unfiltered_url,
      const GURL& url,
      const std::u16string& link_text,
      blink::mojom::ContextMenuDataMediaType media_type,
      ui::mojom::MenuSourceType source_type) {
    return CreateContextMenuInWebContents(
        browser()->GetTabStripModel()->GetActiveWebContents(), unfiltered_url,
        url, link_text, media_type, source_type);
  }

  std::unique_ptr<TestRenderViewContextMenu> CreateContextMenuFromParams(
      const content::ContextMenuParams& params) {
    auto menu = std::make_unique<TestRenderViewContextMenu>(
        *browser()
             ->GetTabStripModel()
             ->GetActiveWebContents()
             ->GetPrimaryMainFrame(),
        params);
    menu->Init();
    return menu;
  }

  std::unique_ptr<TestRenderViewContextMenu> CreateContextMenuInWebContents(
      WebContents* web_contents,
      const GURL& unfiltered_url,
      const GURL& url,
      const std::u16string& link_text,
      blink::mojom::ContextMenuDataMediaType media_type,
      ui::mojom::MenuSourceType source_type) {
    content::ContextMenuParams params;
    params.media_type = media_type;
    params.unfiltered_link_url = unfiltered_url;
    params.link_url = url;
    params.src_url = url;
    params.link_text = link_text;
    params.page_url = web_contents->GetVisibleURL();
    params.source_type = source_type;

    const bool is_image_media_type =
        (media_type == blink::mojom::ContextMenuDataMediaType::kImage);
    params.has_image_contents = is_image_media_type;
#if BUILDFLAG(IS_MAC)
    params.writing_direction_default = 0;
    params.writing_direction_left_to_right = 0;
    params.writing_direction_right_to_left = 0;
#endif
    auto menu = std::make_unique<TestRenderViewContextMenu>(
        *web_contents->GetPrimaryMainFrame(), params);
    menu->Init();
    return menu;
  }

  // Does not work on ChromeOS Ash where there's only one profile.
  Profile* CreateSecondaryProfile(int profile_num) {
    base::ScopedAllowBlockingForTesting allow_blocking;
    ProfileManager* profile_manager = g_browser_process->profile_manager();
    base::FilePath profile_path = profile_manager->user_data_dir();
    profile_path = profile_path.AppendASCII(
        base::StringPrintf("New Profile %d", profile_num));
    return profile_manager->GetProfile(profile_path);
  }

  AppId InstallTestWebApp(const GURL& start_url,
                          web_app::mojom::UserDisplayMode display_mode =
                              web_app::mojom::UserDisplayMode::kStandalone) {
    auto web_app_info =
        web_app::WebAppInstallInfo::CreateWithStartUrlForTesting(start_url);
    web_app_info->scope = start_url;
    web_app_info->title = u"Test app 🐐";
    web_app_info->description = u"Test description 🐐";
    web_app_info->user_display_mode = display_mode;

    return web_app::test::InstallWebApp(browser()->GetProfile(),
                                        std::move(web_app_info));
  }

  BrowserWindowInterface* OpenTestWebApp(const AppId& app_id) {
    return web_app::LaunchWebAppBrowser(browser()->GetProfile(), app_id);
  }

  void OpenImagePageAndContextMenu(std::string image_path) {
    ASSERT_TRUE(embedded_test_server()->Start());
    GURL image_url(embedded_test_server()->GetURL(image_path));
    GURL page("data:text/html,<img src='" + image_url.spec() + "'>");
    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), page));

    // Open and close a context menu.
    ContextMenuWaiter waiter;
    content::WebContents* tab =
        browser()->GetTabStripModel()->GetActiveWebContents();
    content::SimulateMouseClickAt(tab, 0, blink::WebMouseEvent::Button::kRight,
                                  gfx::Point(15, 15));
    waiter.WaitForMenuOpenAndClose();
  }

  void RequestImageAndVerifyResponse(
      gfx::Size request_size,
      chrome::mojom::ImageFormat request_image_format,
      gfx::Size expected_original_size,
      gfx::Size expected_size,
      std::string expected_mime_type) {
    mojo::AssociatedRemote<chrome::mojom::ChromeRenderFrame>
        chrome_render_frame;
    browser()
        ->GetTabStripModel()
        ->GetActiveWebContents()
        ->GetPrimaryMainFrame()
        ->GetRemoteAssociatedInterfaces()
        ->GetInterface(&chrome_render_frame);

    auto callback =
        [](std::vector<uint8_t>* response_image_data,
           gfx::Size* response_original_size,
           gfx::Size* response_downscaled_size, std::string* response_mime_type,
           std::vector<lens::mojom::LatencyLogPtr>* response_log_data,
           base::OnceClosure quit, const std::vector<uint8_t>& image_data,
           const gfx::Size& original_size, const gfx::Size& downscaled_size,
           const std::string& mime_type,
           std::vector<lens::mojom::LatencyLogPtr> log_data) {
          *response_image_data = image_data;
          *response_original_size = original_size;
          *response_downscaled_size = downscaled_size;
          *response_mime_type = mime_type;
          *response_log_data = std::move(log_data);
          std::move(quit).Run();
        };

    base::RunLoop run_loop;
    std::vector<uint8_t> response_image_data;
    gfx::Size response_original_size;
    gfx::Size response_downscaled_size;
    std::string response_mime_type;
    std::vector<lens::mojom::LatencyLogPtr> response_log_data;
    chrome_render_frame->RequestImageForContextNode(
        0, request_size, request_image_format, chrome::mojom::kDefaultQuality,
        base::BindOnce(callback, &response_image_data, &response_original_size,
                       &response_downscaled_size, &response_mime_type,
                       &response_log_data, run_loop.QuitClosure()));
    run_loop.Run();

    ASSERT_EQ(expected_original_size.width(), response_original_size.width());
    ASSERT_EQ(expected_original_size.height(), response_original_size.height());
    ASSERT_EQ(expected_size.width(), response_downscaled_size.width());
    ASSERT_EQ(expected_size.height(), response_downscaled_size.height());
    ASSERT_EQ(expected_mime_type, response_mime_type);

    SkBitmap decoded_bitmap;
    if (response_mime_type == "image/png") {
      decoded_bitmap = gfx::PNGCodec::Decode(response_image_data);
      ASSERT_FALSE(decoded_bitmap.isNull());
      ASSERT_EQ(expected_size.width(), decoded_bitmap.width());
      ASSERT_EQ(expected_size.height(), decoded_bitmap.height());
    } else if (response_mime_type == "image/jpeg") {
      decoded_bitmap = gfx::JPEGCodec::Decode(response_image_data);
      ASSERT_FALSE(decoded_bitmap.isNull());
      ASSERT_EQ(expected_size.width(), decoded_bitmap.width());
      ASSERT_EQ(expected_size.height(), decoded_bitmap.height());
    } else if (response_mime_type == "image/webp") {
      int width;
      int height;
      EXPECT_TRUE(WebPGetInfo(&response_image_data.front(),
                              response_image_data.size(), &width, &height));
      ASSERT_EQ(expected_size.width(), width);
      ASSERT_EQ(expected_size.height(), height);
    }
  }

 private:
  web_app::OsIntegrationTestOverrideBlockingRegistration faked_os_integration_;
  base::test::ScopedFeatureList scoped_feature_list_;
  AllowPreCommitInputFlagMixin allow_pre_commit_input_flag_mixin_{mixin_host_};
};

class ContextMenuBrowserTest : public ContextMenuBrowserTestBase {
 protected:
  ContextMenuBrowserTest() {
    scoped_feature_list_.InitWithFeatures(
        {features::kGlic, media::kContextMenuSearchForVideoFrame}, {});
  }

 private:
  // TODO(https://crbug.com/423465927): Explore a better approach to make the
  // existing tests run with the prewarm feature enabled.
  test::ScopedPrewarmFeatureList prewarm_feature_list_{
      test::ScopedPrewarmFeatureList::PrewarmState::kDisabled};
  base::test::ScopedFeatureList scoped_feature_list_;
};

class ContextMenuBrowserTestMenuSimplification
    : public ContextMenuBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  ContextMenuBrowserTestMenuSimplification() {
    if (GetParam()) {
      feature_list_.InitAndEnableFeature(features::kMenuSimplification);
    } else {
      feature_list_.InitAndDisableFeature(features::kMenuSimplification);
    }
  }

 protected:
  bool IsItemPresent(TestRenderViewContextMenu* menu, int command_id) {
    return menu->GetMenuModelAndItemIndex(command_id).has_value();
  }

  bool IsItemChecked(TestRenderViewContextMenu* menu, int command_id) {
    if (command_id == IDC_CONTENT_CONTEXT_PICTUREINPICTURE && GetParam()) {
      return menu->IsCommandIdChecked(command_id);
    }
    auto model_and_index = menu->GetMenuModelAndItemIndex(command_id);
    return model_and_index.has_value() &&
           model_and_index->first->IsItemCheckedAt(model_and_index->second);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

class PdfPluginContextMenuBrowserTest : public PDFExtensionTestBase {
 public:
  PdfPluginContextMenuBrowserTest() = default;

  PdfPluginContextMenuBrowserTest(const PdfPluginContextMenuBrowserTest&) =
      delete;
  PdfPluginContextMenuBrowserTest& operator=(
      const PdfPluginContextMenuBrowserTest&) = delete;

  ~PdfPluginContextMenuBrowserTest() override = default;

 protected:
  struct PdfInfo {
    // The selected text in the PDF when context menu is created.
    std::u16string selection_text;

    // Whether the PDF has copy permission.
    bool can_copy;
  };

  // Creates a context menu with the given `info`:
  std::unique_ptr<TestRenderViewContextMenu> SetupAndCreateMenuWithPdfInfo(
      const PdfInfo& info) {
    // Load a pdf page.
    GURL page_url = chrome_test_utils::GetTestUrl(
        base::FilePath(FILE_PATH_LITERAL("pdf")),
        base::FilePath(FILE_PATH_LITERAL("test.pdf")));
    EXPECT_TRUE(LoadPdf(page_url));

    WebContents* web_contents = GetActiveWebContents();

    extension_frame_ =
        pdf_extension_test_util::GetOnlyPdfExtensionHost(web_contents);
    if (!extension_frame_) {
      ADD_FAILURE() << "Failed to get PDF extension frame.";
      return nullptr;
    }
    EXPECT_NE(extension_frame_, web_contents->GetPrimaryMainFrame());

    // The target frame for the context menu should be the PDF plugin frame.
    content::RenderFrameHost* target_frame =
        pdf_extension_test_util::GetOnlyPdfPluginFrame(web_contents);
    if (!target_frame) {
      ADD_FAILURE() << "Failed to get PDF plugin frame.";
      return nullptr;
    }

    content::ContextMenuParams params;
    params.page_url = page_url;
    params.frame_url = target_frame->GetLastCommittedURL();
    params.media_type = blink::mojom::ContextMenuDataMediaType::kPlugin;
    params.media_flags |= blink::ContextMenuData::kMediaCanRotate;
    params.selection_text = info.selection_text;
    // Mimic how `edit_flag` is set in ContextMenuController::ShowContextMenu().
    if (info.can_copy) {
      params.edit_flags |= blink::ContextMenuDataEditFlags::kCanCopy;
    }

    auto menu =
        std::make_unique<TestRenderViewContextMenu>(*target_frame, params);
    menu->Init();
    return menu;
  }

  std::unique_ptr<TestRenderViewContextMenu> SetupAndCreateMenu() {
    return SetupAndCreateMenuWithPdfInfo(
        {/*selection_text=*/u"", /*can_copy=*/true});
  }

  // Helper function for testing context menu of a pdf plugin inside a web page.
  void TestContextMenuOfPdfInsideWebPage(
      const base::FilePath::CharType* file_name) {
    // Load a page with pdf file inside.
    GURL page_url = chrome_test_utils::GetTestUrl(
        base::FilePath(FILE_PATH_LITERAL("pdf")), base::FilePath(file_name));
    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), page_url));

    WebContents* web_contents = GetActiveWebContents();

    ASSERT_TRUE(content::ExecJs(web_contents,
                                "var l = document.getElementById('link1');"
                                "l.click();"));

    // Wait for the pdf content frame to be created and get the pdf extension
    // frame.
    ASSERT_TRUE(GetTestMimeHandlerStreamManager(web_contents)
                    ->WaitUntilPdfLoadedInFirstChild());
    content::RenderFrameHost* frame =
        pdf_extension_test_util::GetOnlyPdfExtensionHost(web_contents);

    ASSERT_TRUE(frame);
    ASSERT_NE(web_contents->GetPrimaryMainFrame(), frame);

    content::ContextMenuParams params;
    params.page_url = page_url;
    params.frame_url = frame->GetLastCommittedURL();
    params.media_type = blink::mojom::ContextMenuDataMediaType::kPlugin;
    TestRenderViewContextMenu menu(*frame, params);
    menu.Init();

    // The full page related items such as 'reload' should not be displayed.
    ASSERT_FALSE(menu.IsItemPresent(IDC_RELOAD));
  }

  // Helper method for testing rotation items in the context menu.
  void TestRotate(std::unique_ptr<TestRenderViewContextMenu> menu,
                  content::RenderFrameHost* target_rfh) {
    auto cb = [](base::OnceClosure quit_loop,
                 content::RenderFrameHost* expected_rfh,
                 blink::mojom::PluginActionType expected_action_type,
                 content::RenderFrameHost* rfh,
                 blink::mojom::PluginActionType action_type) {
      EXPECT_EQ(expected_rfh, rfh);
      EXPECT_EQ(expected_action_type, action_type);
      std::move(quit_loop).Run();
    };

    {
      // Rotate clockwise.
      base::RunLoop run_loop;
      menu->RegisterExecutePluginActionCallbackForTesting(
          base::BindOnce(cb, run_loop.QuitClosure(), target_rfh,
                         blink::mojom::PluginActionType::kRotate90Clockwise));
      menu->ExecuteCommand(IDC_CONTENT_CONTEXT_ROTATECW, 0);
      run_loop.Run();
    }

    {
      // Rotate counterclockwise.
      base::RunLoop run_loop;
      menu->RegisterExecutePluginActionCallbackForTesting(base::BindOnce(
          cb, run_loop.QuitClosure(), target_rfh,
          blink::mojom::PluginActionType::kRotate90Counterclockwise));
      menu->ExecuteCommand(IDC_CONTENT_CONTEXT_ROTATECCW, 0);
      run_loop.Run();
    }
  }

  content::RenderFrameHost* extension_frame() { return extension_frame_; }

 private:
  raw_ptr<content::RenderFrameHost, AcrossTasksDanglingUntriaged>
      extension_frame_ = nullptr;
};

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest,
                       NonExtensionMenuItemsAlwaysVisible) {
  std::unique_ptr<TestRenderViewContextMenu> menu1 =
      CreateContextMenuMediaTypeNone(GURL("http://www.google.com/"),
                                     GURL("http://www.google.com/"));

  EXPECT_TRUE(menu1->IsCommandIdVisible(IDC_CONTENT_CONTEXT_OPENLINKNEWTAB));
  EXPECT_TRUE(menu1->IsCommandIdVisible(IDC_CONTENT_CONTEXT_OPENLINKNEWWINDOW));
  EXPECT_TRUE(menu1->IsCommandIdVisible(IDC_CONTENT_CONTEXT_COPYLINKLOCATION));
  EXPECT_TRUE(menu1->IsCommandIdVisible(IDC_CONTENT_CONTEXT_OPENLINKINPROFILE));

  std::unique_ptr<TestRenderViewContextMenu> menu2 =
      CreateContextMenuMediaTypeNone(GURL("chrome://history"), GURL());

  EXPECT_TRUE(menu2->IsCommandIdVisible(IDC_CONTENT_CONTEXT_OPENLINKNEWTAB));
  EXPECT_TRUE(menu2->IsCommandIdVisible(IDC_CONTENT_CONTEXT_OPENLINKNEWWINDOW));
  EXPECT_TRUE(menu2->IsCommandIdVisible(IDC_CONTENT_CONTEXT_COPYLINKLOCATION));
  EXPECT_TRUE(menu2->IsCommandIdVisible(IDC_CONTENT_CONTEXT_OPENLINKINPROFILE));

  std::unique_ptr<TestRenderViewContextMenu> menu3 = CreateContextMenu(
      GURL("http://www.google.com/"), GURL("http://www.google.com/"), u"",
      blink::mojom::ContextMenuDataMediaType::kNone,
      ui::mojom::MenuSourceType::kTouch);

  EXPECT_TRUE(menu3->IsCommandIdVisible(IDC_CONTENT_CONTEXT_COPYLINKTEXT));
}

class GlicContextMenuMetricsBrowserTest : public ContextMenuBrowserTestBase {
 protected:
  GlicContextMenuMetricsBrowserTest() {
    scoped_feature_list_.InitWithFeatures(
        {
            features::kGlic,
            features::kGlicContextMenu,
        },
        {});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicContextMenuMetricsBrowserTest,
                       GlicContextMenuMetrics) {
  glic::GlicEnabling::ScopedBypassEnablementChecksForTesting scoped_glic_bypass;

  base::HistogramTester histogram_tester;

  // 1. Test Page level menu (Ignored)
  {
    std::unique_ptr<TestRenderViewContextMenu> menu_page =
        CreateContextMenuMediaTypeNone(GURL(), GURL());
    menu_page->OnMenuWillShow(
        const_cast<ui::SimpleMenuModel*>(&menu_page->menu_model()));
    menu_page->MenuClosed(
        const_cast<ui::SimpleMenuModel*>(&menu_page->menu_model()));
  }
  histogram_tester.ExpectUniqueSample("Glic.WebContentsContextMenu.Page", 0, 1);

  // 2. Test Text selection without link (Ignored)
  {
    std::unique_ptr<TestRenderViewContextMenu> menu_text =
        CreateContextMenuForTextInWebContents(u"some text");
    menu_text->OnMenuWillShow(
        const_cast<ui::SimpleMenuModel*>(&menu_text->menu_model()));
    menu_text->MenuClosed(
        const_cast<ui::SimpleMenuModel*>(&menu_text->menu_model()));
  }
  histogram_tester.ExpectUniqueSample(
      "Glic.WebContentsContextMenu.TextSelection", 0, 1);

  // 3. Test Text selection with link (Ignored)
  {
    content::ContextMenuParams params;
    params.media_type = blink::mojom::ContextMenuDataMediaType::kNone;
    params.selection_text = u"some text";
    params.link_url = GURL("http://example.com/");
    params.unfiltered_link_url = GURL("http://example.com/");
    params.page_url = GURL("http://www.google.com/");

    std::unique_ptr<TestRenderViewContextMenu> menu_link =
        CreateContextMenuFromParams(params);
    menu_link->OnMenuWillShow(
        const_cast<ui::SimpleMenuModel*>(&menu_link->menu_model()));
    menu_link->MenuClosed(
        const_cast<ui::SimpleMenuModel*>(&menu_link->menu_model()));
  }
  histogram_tester.ExpectUniqueSample(
      "Glic.WebContentsContextMenu.TextSelectionWithLink", 0, 1);

  // 4. Test Executed metric (Should NOT log ShownAndIgnored)
  {
    std::unique_ptr<TestRenderViewContextMenu> menu_page2 =
        CreateContextMenuMediaTypeNone(GURL(), GURL());
    menu_page2->OnMenuWillShow(
        const_cast<ui::SimpleMenuModel*>(&menu_page2->menu_model()));
    menu_page2->ExecuteCommand(IDC_CONTENT_CONTEXT_GLIC, 0);
    menu_page2->SetGlicItemExecutedForTesting(true);
    menu_page2->MenuClosed(
        const_cast<ui::SimpleMenuModel*>(&menu_page2->menu_model()));
  }
  // Expect kExecuted (1) in the Page histogram.
  histogram_tester.ExpectBucketCount("Glic.WebContentsContextMenu.Page", 1, 1);
  // Expect kShownAndIgnored (0) to still be 1 (from case 1, not incremented by
  // case 4).
  histogram_tester.ExpectBucketCount("Glic.WebContentsContextMenu.Page", 0, 1);
}

// Regression tests for crbug.com/556213889: the context menu is not dismissed
// when the underlying tab navigates, so ExecGlic() must not ship a selection
// snapshotted from a document that is no longer the tab's primary page.
class GlicContextMenuStaleDocumentBrowserTest
    : public ContextMenuBrowserTestBase {
 protected:
  GlicContextMenuStaleDocumentBrowserTest() {
    scoped_feature_list_.InitWithFeatures(
        {
            features::kGlic,
            features::kGlicContextMenu,
        },
        {});
  }

  static constexpr char kTextSelectionHistogram[] =
      "Glic.WebContentsContextMenu.TextSelection";

  void SummonMenuNavigateAndActivateGlic(const std::u16string& selection_text,
                                         const GURL& navigate_to) {
    std::unique_ptr<TestRenderViewContextMenu> menu =
        CreateContextMenuForTextInWebContents(selection_text);
    menu->OnMenuWillShow(const_cast<ui::SimpleMenuModel*>(&menu->menu_model()));

    if (!navigate_to.is_empty()) {
      ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), navigate_to));
    }

    menu->ExecuteCommand(IDC_CONTENT_CONTEXT_GLIC, 0);
    menu->MenuClosed(const_cast<ui::SimpleMenuModel*>(&menu->menu_model()));
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicContextMenuStaleDocumentBrowserTest,
                       SelectionNotSentAfterNavigationWithDocumentCached) {
  glic::GlicEnabling::ScopedBypassEnablementChecksForTesting scoped_glic_bypass;
  ASSERT_TRUE(embedded_test_server()->Start());
  base::HistogramTester histogram_tester;

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("a.test", "/title1.html")));

  ASSERT_NO_FATAL_FAILURE(SummonMenuNavigateAndActivateGlic(
      u"secret selection from page A",
      embedded_test_server()->GetURL("b.test", "/title2.html")));

  histogram_tester.ExpectUniqueSample(kTextSelectionHistogram, 0, 1);
}

IN_PROC_BROWSER_TEST_F(GlicContextMenuStaleDocumentBrowserTest,
                       SelectionNotSentAfterNavigationWithDocumentDestroyed) {
  glic::GlicEnabling::ScopedBypassEnablementChecksForTesting scoped_glic_bypass;
  ASSERT_TRUE(embedded_test_server()->Start());
  base::HistogramTester histogram_tester;

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("a.test", "/title1.html")));

  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  content::RenderFrameHostWrapper source_frame(
      web_contents->GetPrimaryMainFrame());

  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuForTextInWebContents(u"secret selection from page A");
  menu->OnMenuWillShow(const_cast<ui::SimpleMenuModel*>(&menu->menu_model()));

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("b.test", "/title2.html")));

  web_contents->GetController().GetBackForwardCache().Flush();
  ASSERT_TRUE(source_frame.WaitUntilRenderFrameDeleted());

  menu->ExecuteCommand(IDC_CONTENT_CONTEXT_GLIC, 0);
  menu->MenuClosed(const_cast<ui::SimpleMenuModel*>(&menu->menu_model()));

  histogram_tester.ExpectUniqueSample(kTextSelectionHistogram, 0, 1);
}

IN_PROC_BROWSER_TEST_F(GlicContextMenuStaleDocumentBrowserTest,
                       SelectionSentWhenDocumentUnchanged) {
  glic::GlicEnabling::ScopedBypassEnablementChecksForTesting scoped_glic_bypass;
  ASSERT_TRUE(embedded_test_server()->Start());
  base::HistogramTester histogram_tester;

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("a.test", "/title1.html")));

  ASSERT_NO_FATAL_FAILURE(
      SummonMenuNavigateAndActivateGlic(u"selection", GURL()));

  histogram_tester.ExpectUniqueSample(kTextSelectionHistogram, 1, 1);
}

// Loads a page with a cross-site subframe, for tests of which frame an editing
// command from the context menu lands in.
class ContextMenuCommandTargetBrowserTestBase
    : public ContextMenuBrowserTestBase {
 protected:
  // The id of the iframe that holds the cross-site subframe.
  static constexpr char kSubframeId[] = "child-0";

  // Loads an a.com page with a cross-site subframe, and gives the page focus.
  void SetUpOnMainThread() override {
    ContextMenuBrowserTestBase::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    embedded_test_server()->ServeFilesFromSourceDirectory("content/test/data");
    ASSERT_TRUE(embedded_test_server()->Start());

    ASSERT_TRUE(ui_test_utils::NavigateToURL(
        browser(), embedded_test_server()->GetURL(
                       "a.com", "/cross_site_iframe_factory.html?a(b)")));
    ASSERT_TRUE(subframe());
    // Editing commands require the page's view to have keyboard focus.
    web_contents()->Focus();
#if !BUILDFLAG(IS_MAC)
    ASSERT_TRUE(main_frame()->GetView()->HasFocus());
#endif
    main_frame()->GetRenderWidgetHost()->Focus();
    // A renderer focuses the main frame if its page gains focus with no frame
    // focused. Wait for that so it can't undo the test's focus changes.
    main_frame()->ForEachRenderFrameHost([](content::RenderFrameHost* frame) {
      ASSERT_TRUE(
          content::ExecJs(frame, "", content::EXECUTE_SCRIPT_NO_USER_GESTURE));
    });
  }

  WebContents* web_contents() {
    return browser()->GetTabStripModel()->GetActiveWebContents();
  }

  content::RenderFrameHost* main_frame() {
    return web_contents()->GetPrimaryMainFrame();
  }

  content::RenderFrameHost* subframe() {
    return content::ChildFrameAt(main_frame(), 0);
  }

  // Adds a viewport-filling textarea to `frame`.
  void AddTextarea(content::RenderFrameHost* frame) {
    ASSERT_TRUE(content::ExecJs(frame, R"(
      window.textarea = document.createElement('textarea');
      textarea.style.cssText = 'position:fixed;inset:0;width:100%;height:100%';
      document.body.appendChild(textarea);
    )",
                                content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  }

  // Also focuses the textarea, which makes `frame` the focused frame.
  void AddFocusedTextarea(content::RenderFrameHost* frame) {
    ASSERT_NO_FATAL_FAILURE(AddTextarea(frame));
    ASSERT_TRUE(content::ExecJs(frame, "textarea.focus();",
                                content::EXECUTE_SCRIPT_NO_USER_GESTURE));
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return web_contents()->GetFocusedFrame() == frame; }));
  }

  // Creates the menu that a right click on `frame`'s textarea would open.
  std::unique_ptr<TestRenderViewContextMenu> CreateMenuForTextarea(
      content::RenderFrameHost* frame) {
    content::ContextMenuParams params;
    params.is_editable = true;
    params.edit_flags = blink::ContextMenuDataEditFlags::kCanPaste;
    auto menu = std::make_unique<TestRenderViewContextMenu>(*frame, params);
    menu->Init();
    return menu;
  }

  // Returns the text in `frame`'s textarea once the frame's widget has handled
  // its input, which includes paste commands.
  content::EvalJsResult GetPastedText(content::RenderFrameHost* frame) {
    content::RunUntilInputProcessed(frame->GetRenderWidgetHost());
    return content::EvalJs(frame, "textarea.value",
                           content::EXECUTE_SCRIPT_NO_USER_GESTURE);
  }
};

// The context menu must drop its paste commands unless the document it was
// opened on is still the focused frame. Parameterized on the paste command.
class ContextMenuPasteTargetBrowserTest
    : public ContextMenuCommandTargetBrowserTestBase,
      public testing::WithParamInterface<int> {
 protected:
  static constexpr char kClipboardText[] = "text copied from another app";

  void SetUpOnMainThread() override {
    ContextMenuCommandTargetBrowserTestBase::SetUpOnMainThread();
    clipboard_.emplace();
    clipboard_->SetText(kClipboardText);
  }

  void TearDownOnMainThread() override {
    clipboard_.reset();
    ContextMenuCommandTargetBrowserTestBase::TearDownOnMainThread();
  }

  int command_id() const { return GetParam(); }

  // Executes the paste command on `menu` and expects it to be dropped.
  void ExecuteAndExpectDropped(TestRenderViewContextMenu& menu) {
    ASSERT_FALSE(web_contents()->HasRecentInteraction());
    menu.ExecuteCommand(command_id(), /*event_flags=*/0);
    // WebContents::Paste() records an interaction that allows clipboard reads.
    EXPECT_FALSE(web_contents()->HasRecentInteraction());
  }

  // Right-clicks `point`, in main frame widget coordinates, and executes the
  // paste command on the menu that opens.
  void RightClickAndPaste(const gfx::PointF& point) {
    ContextMenuWaiter menu_waiter(command_id());
    content::SimulateMouseClickAt(web_contents(), /*modifiers=*/0,
                                  blink::WebMouseEvent::Button::kRight,
                                  gfx::ToFlooredPoint(point));
    menu_waiter.WaitForMenuOpenAndClose();
    EXPECT_THAT(menu_waiter.GetCapturedEnabledCommandIds(),
                testing::Contains(command_id()));
  }

 private:
  std::optional<content::BrowserTestClipboardScope> clipboard_;
};

INSTANTIATE_TEST_SUITE_P(
    All,
    ContextMenuPasteTargetBrowserTest,
    testing::Values(IDC_CONTENT_CONTEXT_PASTE,
                    IDC_CONTENT_CONTEXT_PASTE_AND_MATCH_STYLE),
    [](const testing::TestParamInfo<int>& info) -> std::string {
      return info.param == IDC_CONTENT_CONTEXT_PASTE ? "Paste"
                                                     : "PasteAndMatchStyle";
    });

IN_PROC_BROWSER_TEST_P(ContextMenuPasteTargetBrowserTest,
                       DroppedWhenParentTakesFocusFromCrossSiteSubframe) {
  ASSERT_NO_FATAL_FAILURE(AddFocusedTextarea(subframe()));
  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateMenuForTextarea(subframe());

  ASSERT_NO_FATAL_FAILURE(AddFocusedTextarea(main_frame()));

  ASSERT_NO_FATAL_FAILURE(ExecuteAndExpectDropped(*menu));
  EXPECT_EQ("", GetPastedText(main_frame()));
  EXPECT_EQ("", GetPastedText(subframe()));
}

// RenderFrameHost::IsFocused() is still true for the main frame here.
IN_PROC_BROWSER_TEST_P(ContextMenuPasteTargetBrowserTest,
                       DroppedWhenCrossSiteSubframeTakesFocusFromMainFrame) {
  ASSERT_NO_FATAL_FAILURE(AddFocusedTextarea(main_frame()));
  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateMenuForTextarea(main_frame());

  ASSERT_NO_FATAL_FAILURE(AddFocusedTextarea(subframe()));

  ASSERT_NO_FATAL_FAILURE(ExecuteAndExpectDropped(*menu));
  EXPECT_EQ("", GetPastedText(main_frame()));
  EXPECT_EQ("", GetPastedText(subframe()));
}

// The new document is in the same frame, which is still focused.
IN_PROC_BROWSER_TEST_P(ContextMenuPasteTargetBrowserTest,
                       DroppedWhenSourceSubframeNavigates) {
  ASSERT_NO_FATAL_FAILURE(AddFocusedTextarea(subframe()));
  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateMenuForTextarea(subframe());

  ASSERT_TRUE(content::NavigateIframeToURL(
      web_contents(), kSubframeId,
      embedded_test_server()->GetURL("c.com", "/title1.html")));
  ASSERT_NO_FATAL_FAILURE(AddFocusedTextarea(subframe()));

  ASSERT_NO_FATAL_FAILURE(ExecuteAndExpectDropped(*menu));
  EXPECT_EQ("", GetPastedText(subframe()));
}

IN_PROC_BROWSER_TEST_P(ContextMenuPasteTargetBrowserTest,
                       DroppedWhenSourceSubframeRemoved) {
  ASSERT_NO_FATAL_FAILURE(AddFocusedTextarea(subframe()));
  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateMenuForTextarea(subframe());

  content::RenderFrameDeletedObserver deleted_observer(subframe());
  ASSERT_TRUE(content::ExecJs(main_frame(),
                              "document.querySelector('iframe').remove();",
                              content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  ASSERT_TRUE(deleted_observer.WaitUntilDeleted());
  ASSERT_NO_FATAL_FAILURE(AddFocusedTextarea(main_frame()));

  ASSERT_NO_FATAL_FAILURE(ExecuteAndExpectDropped(*menu));
  EXPECT_EQ("", GetPastedText(main_frame()));
}

#if !BUILDFLAG(IS_MAC)
// The source frame is still the focused frame within the WebContents when
// keyboard focus moves to the omnibox, but its view no longer has focus.
IN_PROC_BROWSER_TEST_P(ContextMenuPasteTargetBrowserTest,
                       DroppedWhenFocusMovesToLocationBar) {
  ASSERT_NO_FATAL_FAILURE(AddFocusedTextarea(main_frame()));
  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateMenuForTextarea(main_frame());

  chrome::FocusLocationBar(browser());
  ASSERT_FALSE(main_frame()->GetView()->HasFocus());
  ASSERT_EQ(main_frame(), web_contents()->GetFocusedFrame());

  ASSERT_NO_FATAL_FAILURE(ExecuteAndExpectDropped(*menu));
  EXPECT_EQ("", GetPastedText(main_frame()));
}

// A cross-site subframe's view reports its root view's focus, which it loses
// when keyboard focus moves to the omnibox.
IN_PROC_BROWSER_TEST_P(
    ContextMenuPasteTargetBrowserTest,
    DroppedWhenFocusMovesToLocationBarFromCrossSiteSubframe) {
  ASSERT_NO_FATAL_FAILURE(AddFocusedTextarea(subframe()));
  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateMenuForTextarea(subframe());
  ASSERT_TRUE(subframe()->GetView()->HasFocus());

  chrome::FocusLocationBar(browser());
  ASSERT_FALSE(subframe()->GetView()->HasFocus());
  ASSERT_EQ(subframe(), web_contents()->GetFocusedFrame());

  ASSERT_NO_FATAL_FAILURE(ExecuteAndExpectDropped(*menu));
  EXPECT_EQ("", GetPastedText(subframe()));
}
#endif  // !BUILDFLAG(IS_MAC)

// A right click focuses the clicked frame before the menu opens.
IN_PROC_BROWSER_TEST_P(ContextMenuPasteTargetBrowserTest,
                       PastesAfterRightClickInMainFrame) {
  ASSERT_NO_FATAL_FAILURE(AddFocusedTextarea(subframe()));
  ASSERT_NO_FATAL_FAILURE(AddTextarea(main_frame()));

  // The main frame's textarea covers the subframe.
  RightClickAndPaste(gfx::PointF(5, 5));

  EXPECT_EQ(kClipboardText, GetPastedText(main_frame()));
}

IN_PROC_BROWSER_TEST_P(ContextMenuPasteTargetBrowserTest,
                       PastesAfterRightClickInCrossSiteSubframe) {
  ASSERT_NO_FATAL_FAILURE(AddTextarea(subframe()));
  content::WaitForHitTestData(subframe());

  // The textarea fills the subframe, so the center of the iframe is over it.
  RightClickAndPaste(
      content::GetCenterCoordinatesOfElementWithId(main_frame(), kSubframeId));

  EXPECT_EQ(kClipboardText, GetPastedText(subframe()));
}

// Editing commands and "Reload frame" must only act on the frame the context
// menu was opened on.
class ContextMenuEditCommandTargetBrowserTest
    : public ContextMenuCommandTargetBrowserTestBase {
 protected:
  static constexpr char kClipboardText[] = "text copied from another app";
  static constexpr char kMainFrameText[] = "text in the main frame";
  static constexpr char kSubframeText[] = "text in the subframe";

  // Keeps Cut and Copy away from the system clipboard.
  void SetUpOnMainThread() override {
    ContextMenuCommandTargetBrowserTestBase::SetUpOnMainThread();
    clipboard_.emplace();
    clipboard_->SetText(kClipboardText);
  }

  void TearDownOnMainThread() override {
    clipboard_.reset();
    ContextMenuCommandTargetBrowserTestBase::TearDownOnMainThread();
  }

  std::string GetClipboardText() {
    std::string text;
    clipboard_->GetText(&text);
    return text;
  }

  // Waits for `text` to reach the clipboard.
  [[nodiscard]] bool WaitForClipboardText(std::string_view text) {
    return base::test::RunUntil([&] { return GetClipboardText() == text; });
  }

  // Returns the text selected in `frame` once it has handled pending input.
  content::EvalJsResult GetSelectedText(content::RenderFrameHost* frame) {
    content::RunUntilInputProcessed(frame->GetRenderWidgetHost());
    return content::EvalJs(frame, "getSelection().toString()",
                           content::EXECUTE_SCRIPT_NO_USER_GESTURE);
  }

  // Adds selected text that fills `frame`.
  void AddSelectedText(content::RenderFrameHost* frame, std::string_view text) {
    ASSERT_TRUE(content::ExecJs(frame,
                                content::JsReplace(R"(
      {
        const div = document.createElement('div');
        div.textContent = $1;
        div.style.cssText = 'position:fixed;inset:0';
        document.body.appendChild(div);
        getSelection().selectAllChildren(div);
      }
    )",
                                                   text),
                                content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  }

  // Creates the menu for a misspelled word in `frame`.
  std::unique_ptr<TestRenderViewContextMenu> CreateMenuForMisspelledWord(
      content::RenderFrameHost* frame) {
    content::ContextMenuParams params;
    params.is_editable = true;
    params.misspelled_word = u"teh";
    params.dictionary_suggestions = {u"the"};
    auto menu = std::make_unique<TestRenderViewContextMenu>(*frame, params);
    menu->Init();
    return menu;
  }

  // Right-clicks `point` and executes `command_id` on the menu that opens.
  // Returns the frame that was focused when the command was executed.
  content::RenderFrameHost* RightClickAndExecute(const gfx::Point& point,
                                                 int command_id) {
    content::RenderFrameHost* focused_frame = nullptr;
    ContextMenuWaiter menu_waiter(command_id, base::BindLambdaForTesting([&] {
                                    focused_frame =
                                        web_contents()->GetFocusedFrame();
                                  }));
    content::SimulateMouseClickAt(web_contents(), /*modifiers=*/0,
                                  blink::WebMouseEvent::Button::kRight, point);
    menu_waiter.WaitForMenuOpenAndClose();
    EXPECT_THAT(menu_waiter.GetCapturedEnabledCommandIds(),
                testing::Contains(command_id));
    return focused_frame;
  }

 private:
  std::optional<content::BrowserTestClipboardScope> clipboard_;
};

// A page can focus a cross-site subframe from its contextmenu event. Select
// All and Copy from that menu must not reach the subframe.
IN_PROC_BROWSER_TEST_F(
    ContextMenuEditCommandTargetBrowserTest,
    SelectAllAndCopyDroppedWhenContextMenuEventFocusesCrossSiteSubframe) {
  ASSERT_TRUE(content::ExecJs(
      subframe(),
      content::JsReplace("document.body.innerText = $1;", kSubframeText),
      content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  // The editor covers the subframe. Its text and selection enable Select All
  // and Copy.
  ASSERT_TRUE(content::ExecJs(main_frame(), R"(
      const editor = document.createElement('div');
      editor.contentEditable = 'true';
      editor.textContent = 'text in the main frame';
      editor.style.cssText = 'position:fixed;inset:0';
      document.body.appendChild(editor);
      editor.addEventListener('contextmenu', () => {
        getSelection().selectAllChildren(editor);
        document.querySelector('iframe').contentWindow.focus();
      });
    )",
                              content::EXECUTE_SCRIPT_NO_USER_GESTURE));

  base::UserActionTester user_actions;
  ASSERT_EQ(subframe(), RightClickAndExecute(gfx::Point(5, 5),
                                             IDC_CONTENT_CONTEXT_SELECTALL));
  EXPECT_EQ(0, user_actions.GetActionCount("SelectAll"));
  EXPECT_EQ("", GetSelectedText(subframe()));

  // Lets a Copy that reaches the subframe change the clipboard.
  ASSERT_TRUE(content::ExecJs(
      subframe(), "getSelection().selectAllChildren(document.body);",
      content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  ASSERT_EQ(kSubframeText, GetSelectedText(subframe()));

  ASSERT_EQ(subframe(),
            RightClickAndExecute(gfx::Point(5, 5), IDC_CONTENT_CONTEXT_COPY));
  EXPECT_EQ(0, user_actions.GetActionCount("Copy"));
  // Flushes the subframe's input before the clipboard is read.
  EXPECT_EQ(kSubframeText, GetSelectedText(subframe()));
  EXPECT_EQ(kClipboardText, GetClipboardText());
}

// A right click focuses the clicked frame, so Copy is sent.
IN_PROC_BROWSER_TEST_F(ContextMenuEditCommandTargetBrowserTest,
                       CopiesSelectionAfterRightClickInMainFrame) {
  ASSERT_NO_FATAL_FAILURE(AddFocusedTextarea(subframe()));
  ASSERT_NO_FATAL_FAILURE(AddSelectedText(main_frame(), kMainFrameText));

  // The main frame's text covers the subframe.
  EXPECT_EQ(main_frame(),
            RightClickAndExecute(gfx::Point(5, 5), IDC_CONTENT_CONTEXT_COPY));
  EXPECT_TRUE(WaitForClipboardText(kMainFrameText));
}

IN_PROC_BROWSER_TEST_F(ContextMenuEditCommandTargetBrowserTest,
                       CopiesSelectionAfterRightClickInCrossSiteSubframe) {
  ASSERT_NO_FATAL_FAILURE(AddSelectedText(subframe(), kSubframeText));
  content::WaitForHitTestData(subframe());
  ASSERT_NE(subframe(), web_contents()->GetFocusedFrame());

  // The text fills the subframe, so the center of the iframe is over it.
  EXPECT_EQ(
      subframe(),
      RightClickAndExecute(
          gfx::ToFlooredPoint(content::GetCenterCoordinatesOfElementWithId(
              main_frame(), kSubframeId)),
          IDC_CONTENT_CONTEXT_COPY));
  EXPECT_TRUE(WaitForClipboardText(kSubframeText));
}

// "Reload frame" reloads the menu's frame, not the focused one.
IN_PROC_BROWSER_TEST_F(ContextMenuEditCommandTargetBrowserTest,
                       ReloadFrameReloadsSourceSubframeWhenParentTakesFocus) {
  ASSERT_NO_FATAL_FAILURE(AddFocusedTextarea(subframe()));
  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateMenuForTextarea(subframe());

  ASSERT_NO_FATAL_FAILURE(AddFocusedTextarea(main_frame()));

  content::TestNavigationObserver reload_observer(web_contents());
  menu->ExecuteCommand(IDC_CONTENT_CONTEXT_RELOADFRAME, /*event_flags=*/0);
  reload_observer.Wait();
  // A reload removes the frame's textarea.
  EXPECT_EQ(true, content::EvalJs(main_frame(), "!!window.textarea",
                                  content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  EXPECT_EQ(false, content::EvalJs(subframe(), "!!window.textarea",
                                   content::EXECUTE_SCRIPT_NO_USER_GESTURE));
}

// The frame's new document is not the one the menu was opened on.
IN_PROC_BROWSER_TEST_F(ContextMenuEditCommandTargetBrowserTest,
                       ReloadFrameDroppedWhenSourceSubframeNavigates) {
  ASSERT_NO_FATAL_FAILURE(AddFocusedTextarea(subframe()));
  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateMenuForTextarea(subframe());

  ASSERT_TRUE(content::NavigateIframeToURL(
      web_contents(), kSubframeId,
      embedded_test_server()->GetURL("c.com", "/title1.html")));
  ASSERT_NO_FATAL_FAILURE(AddFocusedTextarea(subframe()));

  ASSERT_FALSE(web_contents()->IsLoading());
  menu->ExecuteCommand(IDC_CONTENT_CONTEXT_RELOADFRAME, /*event_flags=*/0);
  // A reload would have started a navigation.
  EXPECT_FALSE(web_contents()->IsLoading());
}

// A password is suggested for whichever frame is focused.
IN_PROC_BROWSER_TEST_F(ContextMenuEditCommandTargetBrowserTest,
                       SuggestPasswordDroppedWhenCrossSiteSubframeTakesFocus) {
  ASSERT_NO_FATAL_FAILURE(AddFocusedTextarea(main_frame()));
  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateMenuForTextarea(main_frame());

  ASSERT_NO_FATAL_FAILURE(AddFocusedTextarea(subframe()));

  base::HistogramTester histograms;
  menu->ExecuteCommand(
      IDC_CONTENT_CONTEXT_AUTOFILL_FALLBACK_PASSWORDS_SUGGEST_PASSWORD,
      /*event_flags=*/0);
  menu->ExecuteCommand(IDC_CONTENT_CONTEXT_GENERATEPASSWORD, /*event_flags=*/0);
  // Recorded when a password is requested.
  histograms.ExpectTotalCount("PasswordGeneration.Event", 0);
}

IN_PROC_BROWSER_TEST_F(ContextMenuEditCommandTargetBrowserTest,
                       SuggestPasswordSentToFocusedCrossSiteSubframe) {
  ASSERT_NO_FATAL_FAILURE(AddFocusedTextarea(subframe()));
  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateMenuForTextarea(subframe());

  base::HistogramTester histograms;
  menu->ExecuteCommand(
      IDC_CONTENT_CONTEXT_AUTOFILL_FALLBACK_PASSWORDS_SUGGEST_PASSWORD,
      /*event_flags=*/0);
  menu->ExecuteCommand(IDC_CONTENT_CONTEXT_GENERATEPASSWORD, /*event_flags=*/0);
  histograms.ExpectTotalCount("PasswordGeneration.Event", 2);
}

// Parameterized on the editing command. Executing a command doesn't require
// the menu to show it, so every test uses the menu for a misspelled word.
class ContextMenuEditCommandTargetParamBrowserTest
    : public ContextMenuEditCommandTargetBrowserTest,
      public testing::WithParamInterface<int> {
 protected:
  int command_id() const { return GetParam(); }
};

INSTANTIATE_TEST_SUITE_P(All,
                         ContextMenuEditCommandTargetParamBrowserTest,
                         testing::Values(IDC_CONTENT_CONTEXT_UNDO,
                                         IDC_CONTENT_CONTEXT_REDO,
                                         IDC_CONTENT_CONTEXT_CUT,
                                         IDC_CONTENT_CONTEXT_COPY,
                                         IDC_CONTENT_CONTEXT_DELETE,
                                         IDC_CONTENT_CONTEXT_SELECTALL,
                                         IDC_SPELLCHECK_SUGGESTION_0),
                         [](const testing::TestParamInfo<int>& info)
                             -> std::string {
                           switch (info.param) {
                             case IDC_CONTENT_CONTEXT_UNDO:
                               return "Undo";
                             case IDC_CONTENT_CONTEXT_REDO:
                               return "Redo";
                             case IDC_CONTENT_CONTEXT_CUT:
                               return "Cut";
                             case IDC_CONTENT_CONTEXT_COPY:
                               return "Copy";
                             case IDC_CONTENT_CONTEXT_DELETE:
                               return "Delete";
                             case IDC_CONTENT_CONTEXT_SELECTALL:
                               return "SelectAll";
                             case IDC_SPELLCHECK_SUGGESTION_0:
                               return "SpellingSuggestion";
                           }
                           NOTREACHED();
                         });

IN_PROC_BROWSER_TEST_P(ContextMenuEditCommandTargetParamBrowserTest,
                       DroppedWhenCrossSiteSubframeTakesFocusFromMainFrame) {
  ASSERT_NO_FATAL_FAILURE(AddFocusedTextarea(main_frame()));
  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateMenuForMisspelledWord(main_frame());

  ASSERT_NO_FATAL_FAILURE(AddFocusedTextarea(subframe()));

  ASSERT_FALSE(web_contents()->HasRecentInteraction());
  menu->ExecuteCommand(command_id(), /*event_flags=*/0);
  // WebContents records an interaction for each editing command it sends.
  EXPECT_FALSE(web_contents()->HasRecentInteraction());
}

IN_PROC_BROWSER_TEST_P(ContextMenuEditCommandTargetParamBrowserTest,
                       SentToFocusedCrossSiteSubframe) {
  ASSERT_NO_FATAL_FAILURE(AddFocusedTextarea(subframe()));
  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateMenuForMisspelledWord(subframe());

  ASSERT_FALSE(web_contents()->HasRecentInteraction());
  menu->ExecuteCommand(command_id(), /*event_flags=*/0);
  EXPECT_TRUE(web_contents()->HasRecentInteraction());
}

#if !BUILDFLAG(IS_MAC)
// The source frame is still the focused frame within the WebContents when
// keyboard focus moves to the omnibox, but its view no longer has focus.
IN_PROC_BROWSER_TEST_P(ContextMenuEditCommandTargetParamBrowserTest,
                       DroppedWhenFocusMovesToLocationBar) {
  ASSERT_NO_FATAL_FAILURE(AddFocusedTextarea(main_frame()));
  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateMenuForMisspelledWord(main_frame());

  chrome::FocusLocationBar(browser());
  ASSERT_FALSE(main_frame()->GetView()->HasFocus());
  ASSERT_EQ(main_frame(), web_contents()->GetFocusedFrame());

  ASSERT_FALSE(web_contents()->HasRecentInteraction());
  menu->ExecuteCommand(command_id(), /*event_flags=*/0);
  EXPECT_FALSE(web_contents()->HasRecentInteraction());
}
#endif  // !BUILDFLAG(IS_MAC)

#if BUILDFLAG(IS_CHROMEOS)
// On ChromeOS the context menu can also paste an item from clipboard history,
// either from its "Paste from clipboard" submenu or from the standalone
// clipboard history menu that the submenu can open. Ash delivers these pastes
// from a posted task, so they must be dropped unless the document the menu was
// opened on is still the focused frame when the paste is delivered.
class ContextMenuClipboardHistoryPasteTargetBrowserTest
    : public ContextMenuCommandTargetBrowserTestBase {
 protected:
  static constexpr std::string_view kClipboardText =
      "text copied from another app";

  // Adds `kClipboardText` to clipboard history.
  void SetUpOnMainThread() override {
    ContextMenuCommandTargetBrowserTestBase::SetUpOnMainThread();
    ui::ScopedClipboardWriter(ui::ClipboardBuffer::kCopyPaste)
        .WriteText(base::ASCIIToUTF16(kClipboardText));
    ASSERT_TRUE(base::test::RunUntil([] {
      return ash::ClipboardHistoryController::Get()->HasAvailableHistoryItems();
    }));
    // Ash pastes only into the active window.
    ASSERT_TRUE(browser()->GetWindow()->IsActive());
  }

  // Returns the "Paste from clipboard" submenu of `menu`, or null if it is
  // missing or disabled.
  ui::MenuModel* GetClipboardHistorySubmenu(TestRenderViewContextMenu& menu) {
    std::optional<std::pair<ui::MenuModel*, size_t>> model_and_index =
        menu.GetMenuModelAndItemIndex(IDC_CONTENT_PASTE_FROM_CLIPBOARD);
    if (!model_and_index) {
      return nullptr;
    }
    auto [model, index] = *model_and_index;
    return model->IsEnabledAt(index) ? model->GetSubmenuModelAt(index)
                                     : nullptr;
  }

  // Chooses the clipboard history item in `menu`'s submenu.
  void ChooseItemInSubmenu(TestRenderViewContextMenu& menu) {
    ui::MenuModel* submenu = GetClipboardHistorySubmenu(menu);
    ASSERT_TRUE(submenu);
    // The submenu lists one item per clipboard history item, then "Show
    // clipboard history".
    ASSERT_EQ(2u, submenu->GetItemCount());
    submenu->ActivatedAt(0);
  }

  // Chooses "Show clipboard history" in `menu`'s submenu, which opens Ash's
  // standalone clipboard history menu.
  void ShowStandaloneMenu(TestRenderViewContextMenu& menu) {
    ui::MenuModel* submenu = GetClipboardHistorySubmenu(menu);
    ASSERT_TRUE(submenu);
    ASSERT_EQ(2u, submenu->GetItemCount());
    ASSERT_EQ(IDS_APP_SHOW_CLIPBOARD_HISTORY, submenu->GetCommandIdAt(1));
    submenu->ActivatedAt(1);
    ASSERT_TRUE(views::MenuController::GetActiveInstance());
  }

  // Chooses the clipboard history item in the standalone menu with the Enter
  // key, once the menu has selected it.
  void ChooseItemInStandaloneMenu() {
    ASSERT_TRUE(base::test::RunUntil([] {
      views::MenuController* controller =
          views::MenuController::GetActiveInstance();
      // The menu selects its first item right after it shows.
      return controller && controller->GetSelectedMenuItem() &&
             controller->GetSelectedMenuItem()->GetParentMenuItem();
    }));
    ui::test::EventGenerator(
        browser()->GetWindow()->GetNativeWindow()->GetRootWindow())
        .PressAndReleaseKey(ui::VKEY_RETURN);
  }

  // Runs the task that Ash posts to deliver the paste of a chosen item.
  void RunPasteTask(const base::HistogramTester& histograms) {
    // Ash records the chosen item before it posts the task.
    histograms.ExpectTotalCount(
        "Ash.ClipboardHistory.ContextMenu.MenuOptionSelected", 1);
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  void ExpectDropped(const base::HistogramTester& histograms) {
    // Ash records the paste source only for a paste that it delivers.
    histograms.ExpectTotalCount("Ash.ClipboardHistory.PasteSource", 0);
    // WebContents::Paste() records an interaction that allows clipboard reads.
    EXPECT_FALSE(web_contents()->HasRecentInteraction());
    EXPECT_EQ("", GetPastedText(main_frame()));
    EXPECT_EQ("", GetPastedText(subframe()));
  }

  // Expects the paste in `frame`'s textarea, and in no other textarea.
  void ExpectPastedInto(content::RenderFrameHost* frame,
                        const base::HistogramTester& histograms,
                        chromeos::clipboard_history::ShowSource paste_source) {
    histograms.ExpectUniqueSample("Ash.ClipboardHistory.PasteSource",
                                  paste_source, 1);
    EXPECT_EQ(frame == main_frame() ? kClipboardText : "",
              GetPastedText(main_frame()));
    EXPECT_EQ(frame == subframe() ? kClipboardText : "",
              GetPastedText(subframe()));
  }
};

IN_PROC_BROWSER_TEST_F(ContextMenuClipboardHistoryPasteTargetBrowserTest,
                       SubmenuPasteDroppedWhenParentTakesFocusFromSubframe) {
  ASSERT_NO_FATAL_FAILURE(AddFocusedTextarea(subframe()));
  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateMenuForTextarea(subframe());

  ASSERT_NO_FATAL_FAILURE(AddFocusedTextarea(main_frame()));

  base::HistogramTester histograms;
  ASSERT_NO_FATAL_FAILURE(ChooseItemInSubmenu(*menu));
  RunPasteTask(histograms);
  ExpectDropped(histograms);
}

// Ash delivers the paste from a task that it posts after the item is chosen.
// Focus that moves in between must not receive the paste.
IN_PROC_BROWSER_TEST_F(ContextMenuClipboardHistoryPasteTargetBrowserTest,
                       SubmenuPasteDroppedWhenParentTakesFocusBeforeDelivery) {
  ASSERT_NO_FATAL_FAILURE(AddFocusedTextarea(subframe()));
  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateMenuForTextarea(subframe());

  base::HistogramTester histograms;
  // Holds the task that Ash posts to deliver the paste.
  auto delivery_task_runner =
      base::MakeRefCounted<base::TestSimpleTaskRunner>();
  {
    base::SingleThreadTaskRunner::CurrentHandleOverrideForTesting
        task_runner_override(delivery_task_runner);
    ASSERT_NO_FATAL_FAILURE(ChooseItemInSubmenu(*menu));
  }
  ASSERT_TRUE(delivery_task_runner->HasPendingTask());

  ASSERT_NO_FATAL_FAILURE(AddFocusedTextarea(main_frame()));

  delivery_task_runner->RunPendingTasks();
  ExpectDropped(histograms);
}

// Ash pastes into whichever view has focus, so focus that leaves the
// WebContents before delivery must not receive the paste, even though the
// source frame is still the focused frame within the WebContents.
IN_PROC_BROWSER_TEST_F(ContextMenuClipboardHistoryPasteTargetBrowserTest,
                       SubmenuPasteDroppedWhenFocusLeavesWebContents) {
  ASSERT_NO_FATAL_FAILURE(AddFocusedTextarea(main_frame()));
  ASSERT_NO_FATAL_FAILURE(AddTextarea(subframe()));
  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateMenuForTextarea(main_frame());

  base::HistogramTester histograms;
  // Holds the task that Ash posts to deliver the paste.
  auto delivery_task_runner =
      base::MakeRefCounted<base::TestSimpleTaskRunner>();
  {
    base::SingleThreadTaskRunner::CurrentHandleOverrideForTesting
        task_runner_override(delivery_task_runner);
    ASSERT_NO_FATAL_FAILURE(ChooseItemInSubmenu(*menu));
  }
  ASSERT_TRUE(delivery_task_runner->HasPendingTask());

  chrome::FocusLocationBar(browser());
  ASSERT_FALSE(main_frame()->GetView()->HasFocus());
  ASSERT_EQ(main_frame(), web_contents()->GetFocusedFrame());

  delivery_task_runner->RunPendingTasks();
  ExpectDropped(histograms);
}

IN_PROC_BROWSER_TEST_F(ContextMenuClipboardHistoryPasteTargetBrowserTest,
                       SubmenuPastesIntoFocusedSubframe) {
  ASSERT_NO_FATAL_FAILURE(AddFocusedTextarea(subframe()));
  ASSERT_NO_FATAL_FAILURE(AddTextarea(main_frame()));
  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateMenuForTextarea(subframe());

  base::HistogramTester histograms;
  ASSERT_NO_FATAL_FAILURE(ChooseItemInSubmenu(*menu));
  RunPasteTask(histograms);
  ExpectPastedInto(
      subframe(), histograms,
      chromeos::clipboard_history::ShowSource::kRenderViewContextSubmenu);
}

// The standalone menu doesn't open from a cross-site subframe, whose
// RenderFrameHost has no native view to anchor it to. But a cross-site subframe
// can take focus while the menu is open on the main frame.
IN_PROC_BROWSER_TEST_F(ContextMenuClipboardHistoryPasteTargetBrowserTest,
                       StandaloneMenuPasteDroppedWhenSubframeTakesFocus) {
  ASSERT_NO_FATAL_FAILURE(AddFocusedTextarea(main_frame()));
  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateMenuForTextarea(main_frame());
  ASSERT_NO_FATAL_FAILURE(ShowStandaloneMenu(*menu));

  ASSERT_NO_FATAL_FAILURE(AddFocusedTextarea(subframe()));
  // The standalone menu stays open when the page moves focus.
  ASSERT_TRUE(views::MenuController::GetActiveInstance());

  base::HistogramTester histograms;
  ASSERT_NO_FATAL_FAILURE(ChooseItemInStandaloneMenu());
  RunPasteTask(histograms);
  ExpectDropped(histograms);
}

IN_PROC_BROWSER_TEST_F(ContextMenuClipboardHistoryPasteTargetBrowserTest,
                       StandaloneMenuPastesIntoFocusedMainFrame) {
  ASSERT_NO_FATAL_FAILURE(AddFocusedTextarea(main_frame()));
  ASSERT_NO_FATAL_FAILURE(AddTextarea(subframe()));
  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateMenuForTextarea(main_frame());
  ASSERT_NO_FATAL_FAILURE(ShowStandaloneMenu(*menu));

  base::HistogramTester histograms;
  ASSERT_NO_FATAL_FAILURE(ChooseItemInStandaloneMenu());
  RunPasteTask(histograms);
  ExpectPastedInto(
      main_frame(), histograms,
      chromeos::clipboard_history::ShowSource::kRenderViewContextMenu);
}
#endif  // BUILDFLAG(IS_CHROMEOS)

// TODO(crbug.com/455524503): De-flake and re-enable on ChromeOS.
#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_SaveLinkAsEntryIsDisabledForBlockedUrls \
  DISABLED_SaveLinkAsEntryIsDisabledForBlockedUrls
#else
#define MAYBE_SaveLinkAsEntryIsDisabledForBlockedUrls \
  SaveLinkAsEntryIsDisabledForBlockedUrls
#endif
// Verifies "Save link as" is not enabled for links blocked via policy.
IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest,
                       MAYBE_SaveLinkAsEntryIsDisabledForBlockedUrls) {
  base::ListValue list;
  list.Append("google.com");
  browser()->GetProfile()->GetPrefs()->SetList(
      policy::policy_prefs::kUrlBlocklist, std::move(list));
  base::RunLoop run_loop;
  browser()
      ->GetProfile()
      ->GetProfilePolicyConnector()
      ->policy_service()
      ->RefreshPolicies(run_loop.QuitClosure(),
                        policy::PolicyFetchReason::kTest);
  run_loop.Run();

  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuMediaTypeNone(GURL("http://www.google.com/"),
                                     GURL("http://www.google.com/"));

  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_SAVELINKAS));
  EXPECT_FALSE(menu->IsCommandIdEnabled(IDC_CONTENT_CONTEXT_SAVELINKAS));
}

// Verifies "Save as" is not enabled for links blocked via policy.
IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest,
                       SaveAsEntryIsDisabledForBlockedUrls) {
  ASSERT_TRUE(embedded_test_server()->Start());

  auto initial_url = embedded_test_server()->GetURL("/empty.html");
  browser()->GetProfile()->GetPrefs()->SetList(
      policy::policy_prefs::kUrlBlocklist,
      base::ListValue().Append(initial_url.spec()));
  base::RunLoop().RunUntilIdle();

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), initial_url));
  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuMediaTypeNoneInWebContents(
          browser()->GetTabStripModel()->GetActiveWebContents(), GURL(),
          initial_url);

  ASSERT_TRUE(menu->IsItemPresent(IDC_SAVE_PAGE));
  EXPECT_FALSE(menu->IsCommandIdEnabled(IDC_SAVE_PAGE));
}

// Verifies "Save as" is enabled for links that are not blocked via policy.
IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest,
                       SaveAsEntryIsNotDisabledForNonBlockedUrls) {
  ASSERT_TRUE(embedded_test_server()->Start());

  auto initial_url = embedded_test_server()->GetURL("/empty.html");
  browser()->GetProfile()->GetPrefs()->SetList(
      policy::policy_prefs::kUrlBlocklist,
      base::ListValue().Append("google.com"));
  base::RunLoop().RunUntilIdle();

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), initial_url));

  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuMediaTypeNoneInWebContents(
          browser()->GetTabStripModel()->GetActiveWebContents(), GURL(),
          initial_url);

  ASSERT_TRUE(menu->IsItemPresent(IDC_SAVE_PAGE));
  EXPECT_TRUE(menu->IsCommandIdEnabled(IDC_SAVE_PAGE));
}

// TODO(crbug.com/455524503): De-flake and re-enable on ChromeOS.
#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_SaveImageAsEntryIsDisabledForBlockedUrls \
  DISABLED_SaveImageAsEntryIsDisabledForBlockedUrls
#else
#define MAYBE_SaveImageAsEntryIsDisabledForBlockedUrls \
  SaveImageAsEntryIsDisabledForBlockedUrls
#endif
// Verifies "Save image as" is not enabled for links blocked via policy.
IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest,
                       MAYBE_SaveImageAsEntryIsDisabledForBlockedUrls) {
  base::ListValue list;
  list.Append("url.com");
  browser()->GetProfile()->GetPrefs()->SetList(
      policy::policy_prefs::kUrlBlocklist, std::move(list));
  base::RunLoop run_loop;
  browser()
      ->GetProfile()
      ->GetProfilePolicyConnector()
      ->policy_service()
      ->RefreshPolicies(run_loop.QuitClosure(),
                        policy::PolicyFetchReason::kTest);
  run_loop.Run();

  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuMediaTypeImage(GURL("http://url.com/image.png"));

  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_SAVEIMAGEAS));
  EXPECT_FALSE(menu->IsCommandIdEnabled(IDC_CONTENT_CONTEXT_SAVEIMAGEAS));
}

// Verifies "Save video as" is not enabled for links blocked via policy.
IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest,
                       SaveVideoAsEntryIsDisabledForBlockedUrls) {
  base::ListValue list;
  list.Append("example.com");
  browser()->GetProfile()->GetPrefs()->SetList(
      policy::policy_prefs::kUrlBlocklist, std::move(list));
  base::RunLoop().RunUntilIdle();

  std::unique_ptr<TestRenderViewContextMenu> menu = CreateContextMenu(
      GURL("http://example.com/"), GURL("http://example.com/foo.mp4"), u"",
      blink::mojom::ContextMenuDataMediaType::kVideo,
      ui::mojom::MenuSourceType::kMouse);

  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_SAVEAVAS));
  EXPECT_FALSE(menu->IsCommandIdEnabled(IDC_CONTENT_CONTEXT_SAVEAVAS));
}

class ContextMenuForSupervisedUsersBrowserTest
    : public ContextMenuBrowserTestBase {
 protected:
  supervised_user::SupervisedUserService* GetSupervisedUserService() {
    return supervised_user::SupervisedUserServiceFactory::GetForProfile(
        browser()->GetProfile());
  }

  supervised_user::KidsManagementApiServerMock& kids_management_api_mock() {
    return supervision_mixin_.api_mock_setup_mixin().api_mock();
  }

  download::DownloadItem* SaveLinkAsAndWait(const GURL& link_url) {
    DownloadTestFileActivityObserver file_activity(browser()->GetProfile());
    file_activity.EnableFileChooser(true);

    std::unique_ptr<TestRenderViewContextMenu> menu =
        CreateContextMenuMediaTypeNone(link_url, link_url);
    EXPECT_TRUE(menu->IsCommandIdEnabled(IDC_CONTENT_CONTEXT_SAVELINKAS));

    content::DownloadManager* download_manager =
        browser()->GetProfile()->GetDownloadManager();
    content::DownloadTestObserverTerminal observer(
        download_manager, /*wait_count=*/1,
        content::DownloadTestObserver::ON_DANGEROUS_DOWNLOAD_ACCEPT);
    menu->ExecuteCommand(IDC_CONTENT_CONTEXT_SAVELINKAS, /*event_flags=*/0);
    observer.WaitForFinished();

    std::vector<raw_ptr<download::DownloadItem, DanglingUntriaged>> items;
    download_manager->GetAllDownloads(&items);
    CHECK_EQ(1u, items.size());
    return items[0];
  }

 private:
  // Supervision mixin hooks kids management api (including ClassifyUrl) onto
  // given embedded test server. This server is run in separate process and is
  // responding to all requests as configured in this mixin.
  // MUST be declared after scoped_feature_list_ due to Init/dtor order.
  supervised_user::SupervisionMixin supervision_mixin_{
      mixin_host_,
      this,
      embedded_test_server(),
      {
          .sign_in_mode =
              supervised_user::SupervisionMixin::SignInMode::kSupervised,
          .embedded_test_server_options =
              {.resolver_rules_map_host_list =
                   "allowed.test, allowed2.test, blocked.test"},
      }};
};

IN_PROC_BROWSER_TEST_F(ContextMenuForSupervisedUsersBrowserTest,
                       SaveLinkAsEntryIsDisabledForUrlsNotAccessibleForChild) {
  supervised_user_test_util::SetManualFilterForHost(
      browser()->GetProfile(), "www.google.com", /*allowlist=*/false);

  base::RunLoop().RunUntilIdle();

  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuMediaTypeNone(GURL("http://www.google.com/"),
                                     GURL("http://www.google.com/"));

  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_SAVELINKAS));
  EXPECT_FALSE(menu->IsCommandIdEnabled(IDC_CONTENT_CONTEXT_SAVELINKAS));
}

IN_PROC_BROWSER_TEST_F(
    ContextMenuForSupervisedUsersBrowserTest,
    SaveLinkAsEntryIsDisabledForUrlsBlockedByAsyncCheckerForChild) {
  ContextMenuWaiter menu_observer;

  kids_management_api_mock().RestrictSubsequentClassifyUrl();
  EXPECT_CALL(kids_management_api_mock().classify_url_mock(), ClassifyUrl)
      .Times(1);
  base::RunLoop().RunUntilIdle();

  ASSERT_TRUE(embedded_test_server()->Started());
  GURL url(embedded_test_server()->GetURL("/download-anchor-same-origin.html"));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  // Open a context menu.
  blink::WebMouseEvent mouse_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_event.button = blink::WebMouseEvent::Button::kRight;
  mouse_event.SetPositionInWidget(15, 15);
  content::WebContents* tab =
      browser()->GetTabStripModel()->GetActiveWebContents();
  tab->GetPrimaryMainFrame()
      ->GetRenderViewHost()
      ->GetWidget()
      ->ForwardMouseEvent(mouse_event);
  mouse_event.SetType(blink::WebInputEvent::Type::kMouseUp);
  tab->GetPrimaryMainFrame()
      ->GetRenderViewHost()
      ->GetWidget()
      ->ForwardMouseEvent(mouse_event);

  // Wait for context menu to be visible.
  menu_observer.WaitForMenuOpenAndClose();

  ASSERT_EQ(u"", menu_observer.params().suggested_filename);
}

IN_PROC_BROWSER_TEST_F(
    ContextMenuForSupervisedUsersBrowserTest,
    SaveLinkAsEntryIsEnabledForUrlsAllowedByAsyncCheckerForChild) {
  ContextMenuWaiter menu_observer;

  kids_management_api_mock().AllowSubsequentClassifyUrl();
  EXPECT_CALL(kids_management_api_mock().classify_url_mock(), ClassifyUrl)
      .Times(1);

  base::RunLoop().RunUntilIdle();

  ASSERT_TRUE(embedded_test_server()->Started());
  GURL url(embedded_test_server()->GetURL("/download-anchor-same-origin.html"));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  // Open a context menu.
  blink::WebMouseEvent mouse_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_event.button = blink::WebMouseEvent::Button::kRight;
  mouse_event.SetPositionInWidget(15, 15);
  content::WebContents* tab =
      browser()->GetTabStripModel()->GetActiveWebContents();
  tab->GetPrimaryMainFrame()
      ->GetRenderViewHost()
      ->GetWidget()
      ->ForwardMouseEvent(mouse_event);
  mouse_event.SetType(blink::WebInputEvent::Type::kMouseUp);
  tab->GetPrimaryMainFrame()
      ->GetRenderViewHost()
      ->GetWidget()
      ->ForwardMouseEvent(mouse_event);

  // Wait for context menu to be visible.
  menu_observer.WaitForMenuOpenAndClose();

  ASSERT_EQ(u"test_filename.png", menu_observer.params().suggested_filename);
}

IN_PROC_BROWSER_TEST_F(ContextMenuForSupervisedUsersBrowserTest,
                       SaveLinkAsIsBlockedWhenRedirectedToBlockedHostForChild) {
  supervised_user_test_util::SetManualFilterForHost(
      browser()->GetProfile(), "allowed.test", /*allowlist=*/true);
  supervised_user_test_util::SetManualFilterForHost(
      browser()->GetProfile(), "blocked.test", /*allowlist=*/false);

  GURL blocked_url =
      embedded_test_server()->GetURL("blocked.test", "/cors-ok.txt");
  GURL link_url = embedded_test_server()->GetURL(
      "allowed.test", "/server-redirect-302?" + blocked_url.spec());

  base::HistogramTester histogram_tester;
  download::DownloadItem* item = SaveLinkAsAndWait(link_url);
  EXPECT_EQ(blocked_url, item->GetURL());
  EXPECT_EQ(download::DownloadItem::CANCELLED, item->GetState());
  histogram_tester.ExpectBucketCount(
      "Download.CancelReason", DownloadCancelReason::kSupervisedUserBlocked, 1);
}

IN_PROC_BROWSER_TEST_F(ContextMenuForSupervisedUsersBrowserTest,
                       SaveLinkAsFollowsRedirectToAllowedHostForChild) {
  supervised_user_test_util::SetManualFilterForHost(
      browser()->GetProfile(), "allowed.test", /*allowlist=*/true);
  supervised_user_test_util::SetManualFilterForHost(
      browser()->GetProfile(), "allowed2.test", /*allowlist=*/true);

  GURL redirect_target =
      embedded_test_server()->GetURL("allowed2.test", "/cors-ok.txt");
  GURL link_url = embedded_test_server()->GetURL(
      "allowed.test", "/server-redirect-302?" + redirect_target.spec());

  base::HistogramTester histogram_tester;
  download::DownloadItem* item = SaveLinkAsAndWait(link_url);
  EXPECT_EQ(redirect_target, item->GetURL());
  EXPECT_EQ(download::DownloadItem::COMPLETE, item->GetState());
  histogram_tester.ExpectBucketCount(
      "Download.CancelReason", DownloadCancelReason::kSupervisedUserBlocked, 0);
}

#if BUILDFLAG(IS_CHROMEOS)
// TODO(crbug.com/438540029): Rename this test suite to "TrustedPinned" to
// disambiguate between LockedFullscreen (which is for extension API) and OnTask
// locked (which is for class tools).
class ContextMenuForLockedFullscreenBrowserTest
    : public ContextMenuBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  ContextMenuForLockedFullscreenBrowserTest() {
    scoped_feature_list_.InitWithFeatureState(
        features::kUseUnifiedLockedStateController,
        is_unified_locked_state_controller_enabled_);
  }

 protected:
  const bool is_unified_locked_state_controller_enabled_ = GetParam();

  void LockForExtension() {
    if (is_unified_locked_state_controller_enabled_) {
      auto* controller = chromeos::LockedStateController::From(browser());
      ASSERT_TRUE(controller);
      controller->Lock(chromeos::LockedState::kExtensionLocked);
    } else {
      ash::boca::OnTaskLockedController::From(browser())
          ->set_locked_for_on_task(false);
      ash::PinWindow(browser()->GetWindow()->GetNativeWindow(),
                     /*trusted=*/true);
    }
  }

  void LockForOnTask() {
    if (is_unified_locked_state_controller_enabled_) {
      auto* controller = chromeos::LockedStateController::From(browser());
      ASSERT_TRUE(controller);
      controller->Lock(chromeos::LockedState::kOnTaskLocked);
    } else {
      ash::boca::OnTaskLockedController::From(browser())
          ->set_locked_for_on_task(true);
      ash::PinWindow(browser()->GetWindow()->GetNativeWindow(),
                     /*trusted=*/true);
    }
  }

  void SetLockedForOnTaskWithoutPin() {
    if (is_unified_locked_state_controller_enabled_) {
      auto* controller = chromeos::LockedStateController::From(browser());
      ASSERT_TRUE(controller);
      controller->Lock(chromeos::LockedState::kOnTaskPrepared);
    } else {
      ash::boca::OnTaskLockedController::From(browser())
          ->set_locked_for_on_task(true);
    }
  }

  void LockForOnTaskPaused() {
    if (is_unified_locked_state_controller_enabled_) {
      auto* controller = chromeos::LockedStateController::From(browser());
      ASSERT_TRUE(controller);
      controller->Lock(chromeos::LockedState::kOnTaskLockedPaused);
    } else {
      // Legacy has no explicit paused state; paused is OnTask locked with tab
      // switching disabled.
      LockForOnTask();
      chrome::BrowserCommandController::From(browser())
          ->SetTabSwitchCommandsEnabled(false);
    }
  }

  void SetUpOnMainThread() override {
    ContextMenuBrowserTest::SetUpOnMainThread();

    // Set up browser for testing / validating page navigation command states.
    OpenUrlWithDisposition(GURL("chrome://new-tab-page/"),
                           ui::mojom::WindowOpenDisposition::kCurrentTab);
    OpenUrlWithDisposition(GURL("chrome://version/"),
                           ui::mojom::WindowOpenDisposition::kCurrentTab);
    OpenUrlWithDisposition(GURL("about:blank"),
                           ui::mojom::WindowOpenDisposition::kCurrentTab);

    // Go back by one page to ensure the forward command is also available for
    // testing purposes.
    content::TestNavigationObserver navigation_observer(
        browser()->GetTabStripModel()->GetActiveWebContents());
    chrome::GoBack(browser(), ui::mojom::WindowOpenDisposition::kCurrentTab);
    navigation_observer.Wait();
    ASSERT_TRUE(chrome::CanGoBack(browser()));
    ASSERT_TRUE(chrome::CanGoForward(browser()));
  }

 private:
  void OpenUrlWithDisposition(GURL url,
                              ui::mojom::WindowOpenDisposition disposition) {
    ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
        browser(), url, disposition,
        ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  }

  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_P(ContextMenuForLockedFullscreenBrowserTest,
                       ItemsAreDisabledWhenPinnedAndNotLockedForOnTask) {
  const GURL kTestUrl("http://www.google.com/");
  const std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuMediaTypeImage(/*url=*/kTestUrl);

  // Verify commands are enabled initially.
  static constexpr int kCommandsToTest[] = {
      // Navigation commands.
      IDC_BACK, IDC_FORWARD, IDC_RELOAD,
      // Content contextual commands.
      IDC_CONTENT_CONTEXT_OPENLINKNEWTAB, IDC_CONTENT_CONTEXT_COPYIMAGE,
      IDC_CONTENT_CONTEXT_COPYIMAGELOCATION, IDC_CONTENT_CONTEXT_INSPECTELEMENT,
      IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW,
      // Other commands (we only test a subset).
      IDC_VIEW_SOURCE};
  for (int command_id : kCommandsToTest) {
    EXPECT_TRUE(menu->IsCommandIdEnabled(command_id))
        << "Command " << command_id
        << " failed to meet enabled state expectation";
  }

  // Set locked fullscreen state.
  LockForExtension();

  // Verify aforementioned commands are disabled in locked fullscreen.
  for (int command_id : kCommandsToTest) {
    EXPECT_FALSE(menu->IsCommandIdEnabled(command_id))
        << "Command " << command_id
        << " failed to meet disabled state expectation in locked fullscreen";
  }
}

IN_PROC_BROWSER_TEST_P(ContextMenuForLockedFullscreenBrowserTest,
                       CriticalItemsAreEnabledWhenPinnedAndLockedForOnTask) {
  const GURL kTestUrl("http://www.google.com/");
  const std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuMediaTypeImage(/*url=*/kTestUrl);

  // Verify commands are enabled initially.
  static constexpr int kCommandsToTest[] = {
      // Navigation commands.
      IDC_BACK, IDC_FORWARD, IDC_RELOAD,
      // Content contextual commands.
      IDC_CONTENT_CONTEXT_OPENLINKNEWTAB, IDC_CONTENT_CONTEXT_COPYIMAGE,
      IDC_CONTENT_CONTEXT_COPYIMAGELOCATION, IDC_CONTENT_CONTEXT_INSPECTELEMENT,
      IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW,
      // Other commands (we only test a subset).
      IDC_VIEW_SOURCE};
  for (int command_id : kCommandsToTest) {
    EXPECT_TRUE(menu->IsCommandIdEnabled(command_id))
        << "Command " << command_id
        << " failed to meet enabled state expectation";
  }

  // Lock instance for OnTask.
  LockForOnTask();

  // Verify page navigation commands and some contextual content commands remain
  // enabled.
  static constexpr int kCommandsEnabledInLockedFullscreen[] = {
      IDC_BACK, IDC_FORWARD, IDC_RELOAD, IDC_CONTENT_CONTEXT_COPYIMAGE,
      IDC_CONTENT_CONTEXT_COPYIMAGELOCATION};
  for (int command_id : kCommandsEnabledInLockedFullscreen) {
    EXPECT_TRUE(menu->IsCommandIdEnabled(command_id))
        << "Command " << command_id
        << " failed to meet enabled state expectation in locked fullscreen";
  }

  // Verify other commands are disabled.
  static constexpr int kCommandsDisabledInLockedFullscreen[] = {
      IDC_VIEW_SOURCE, IDC_CONTENT_CONTEXT_OPENLINKNEWTAB,
      IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW,
      IDC_CONTENT_CONTEXT_INSPECTELEMENT};
  for (int command_id : kCommandsDisabledInLockedFullscreen) {
    EXPECT_FALSE(menu->IsCommandIdEnabled(command_id))
        << "Command " << command_id
        << " failed to meet disabled state expectation in locked fullscreen";
  }
}

IN_PROC_BROWSER_TEST_P(ContextMenuForLockedFullscreenBrowserTest,
                       CriticalItemsAreEnabledWhenLockedForOnTask) {
  const GURL kTestUrl("http://www.google.com/");
  const std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuMediaTypeImage(/*url=*/kTestUrl);

  // Verify commands are enabled initially.
  static constexpr int kCommandsToTest[] = {
      // Navigation commands.
      IDC_BACK, IDC_FORWARD, IDC_RELOAD,
      // Content contextual commands.
      IDC_CONTENT_CONTEXT_OPENLINKNEWTAB, IDC_CONTENT_CONTEXT_COPYIMAGE,
      IDC_CONTENT_CONTEXT_COPYIMAGELOCATION, IDC_CONTENT_CONTEXT_INSPECTELEMENT,
      IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW,
      // Other commands (we only test a subset).
      IDC_VIEW_SOURCE};
  for (int command_id : kCommandsToTest) {
    EXPECT_TRUE(menu->IsCommandIdEnabled(command_id))
        << "Command " << command_id
        << " failed to meet enabled state expectation";
  }

  // Lock instance for OnTask.
  SetLockedForOnTaskWithoutPin();

  // Verify page navigation commands and some contextual content commands remain
  // enabled.
  static constexpr int kCommandsEnabledForOnTask[] = {
      IDC_BACK, IDC_FORWARD, IDC_RELOAD, IDC_CONTENT_CONTEXT_COPYIMAGE,
      IDC_CONTENT_CONTEXT_COPYIMAGELOCATION};
  for (int command_id : kCommandsEnabledForOnTask) {
    EXPECT_TRUE(menu->IsCommandIdEnabled(command_id))
        << "Command " << command_id
        << " failed to meet enabled state expectation when locked for OnTask";
  }

  // Verify other commands are disabled.
  static constexpr int kCommandsDisabledForOnTask[] = {
      IDC_VIEW_SOURCE, IDC_CONTENT_CONTEXT_OPENLINKNEWTAB,
      IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW,
      IDC_CONTENT_CONTEXT_INSPECTELEMENT};
  for (int command_id : kCommandsDisabledForOnTask) {
    EXPECT_FALSE(menu->IsCommandIdEnabled(command_id))
        << "Command " << command_id
        << " failed to meet disabled state expectation when locked for OnTask";
  }
}

IN_PROC_BROWSER_TEST_P(ContextMenuForLockedFullscreenBrowserTest,
                       CriticalItemsAreEnabledWhenLockedForOnTaskPaused) {
  const GURL kTestUrl("http://www.google.com/");
  const std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuMediaTypeImage(/*url=*/kTestUrl);

  // Verify commands are enabled initially.
  static constexpr int kCommandsToTest[] = {
      // Navigation commands.
      IDC_BACK, IDC_FORWARD, IDC_RELOAD,
      // Content contextual commands.
      IDC_CONTENT_CONTEXT_OPENLINKNEWTAB, IDC_CONTENT_CONTEXT_COPYIMAGE,
      IDC_CONTENT_CONTEXT_COPYIMAGELOCATION, IDC_CONTENT_CONTEXT_INSPECTELEMENT,
      IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW,
      // Other commands (we only test a subset).
      IDC_VIEW_SOURCE};
  for (int command_id : kCommandsToTest) {
    EXPECT_TRUE(menu->IsCommandIdEnabled(command_id))
        << "Command " << command_id
        << " failed to meet enabled state expectation";
  }

  LockForOnTaskPaused();

  static constexpr int kCommandsEnabledForOnTask[] = {
      IDC_BACK, IDC_FORWARD, IDC_RELOAD, IDC_CONTENT_CONTEXT_COPYIMAGE,
      IDC_CONTENT_CONTEXT_COPYIMAGELOCATION};
  for (int command_id : kCommandsEnabledForOnTask) {
    EXPECT_TRUE(menu->IsCommandIdEnabled(command_id))
        << "Command " << command_id
        << " failed to meet enabled state expectation when locked for OnTask "
           "Paused";
  }

  static constexpr int kCommandsDisabledForOnTask[] = {
      IDC_VIEW_SOURCE, IDC_CONTENT_CONTEXT_OPENLINKNEWTAB,
      IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW,
      IDC_CONTENT_CONTEXT_INSPECTELEMENT};
  for (int command_id : kCommandsDisabledForOnTask) {
    EXPECT_FALSE(menu->IsCommandIdEnabled(command_id))
        << "Command " << command_id
        << " failed to meet disabled state expectation when locked for OnTask "
           "Paused";
  }
}

INSTANTIATE_TEST_SUITE_P(All,
                         ContextMenuForLockedFullscreenBrowserTest,
                         testing::Bool());

#endif  // BUILDFLAG(IS_CHROMEOS)

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest, OpenEntryPresentForNormalURLs) {
  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuMediaTypeNone(GURL("http://www.google.com/"),
                                     GURL("http://www.google.com/"));

  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKNEWTAB));
  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKNEWWINDOW));
  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_COPYLINKLOCATION));
  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW));
  ASSERT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKBOOKMARKAPP));
  ASSERT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKINPROFILE));
  ASSERT_FALSE(menu->IsItemInRangePresent(IDC_OPEN_LINK_IN_PROFILE_FIRST,
                                          IDC_OPEN_LINK_IN_PROFILE_LAST));
}

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest,
                       OpenInAppPresentForURLsInScopeOfWebApp) {
  InstallTestWebApp(GURL(kAppUrl1));

  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuMediaTypeNone(GURL(kAppUrl1), GURL(kAppUrl1));

  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKNEWTAB));
  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKNEWWINDOW));
  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKBOOKMARKAPP));
  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_COPYLINKLOCATION));
  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW));
  ASSERT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKINPROFILE));
  ASSERT_FALSE(menu->IsItemInRangePresent(IDC_OPEN_LINK_IN_PROFILE_FIRST,
                                          IDC_OPEN_LINK_IN_PROFILE_LAST));
}

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest,
                       OpenInAppAbsentForURLsInScopeOfNonWindowedWebApp) {
  InstallTestWebApp(GURL(kAppUrl1), web_app::mojom::UserDisplayMode::kBrowser);

  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuMediaTypeNone(GURL(kAppUrl1), GURL(kAppUrl1));

  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKNEWTAB));
  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKNEWWINDOW));
  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW));
  ASSERT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKBOOKMARKAPP));
  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_COPYLINKLOCATION));
  ASSERT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKINPROFILE));
  ASSERT_FALSE(menu->IsItemInRangePresent(IDC_OPEN_LINK_IN_PROFILE_FIRST,
                                          IDC_OPEN_LINK_IN_PROFILE_LAST));
}

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest,
                       OpenEntryInAppAbsentForURLsOutOfScopeOfWebApp) {
  InstallTestWebApp(GURL(kAppUrl1));

  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuMediaTypeNone(GURL("http://www.example.com/"),
                                     GURL("http://www.example.com/"));

  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKNEWTAB));
  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKNEWWINDOW));
  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW));
  ASSERT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKBOOKMARKAPP));
  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_COPYLINKLOCATION));
  ASSERT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKINPROFILE));
  ASSERT_FALSE(menu->IsItemInRangePresent(IDC_OPEN_LINK_IN_PROFILE_FIRST,
                                          IDC_OPEN_LINK_IN_PROFILE_LAST));
}

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest,
                       OpenInAppAbsentForURLsInNonLocallyInstalledApp) {
  const AppId app_id = InstallTestWebApp(GURL(kAppUrl1));

  {
    WebAppProvider* const provider =
        WebAppProvider::GetForTest(browser()->GetProfile());
    base::RunLoop run_loop;

    ASSERT_TRUE(provider->registrar_unsafe().CanUserUninstallWebApp(app_id));
    provider->scheduler().RemoveUserUninstallableManagements(
        app_id, webapps::WebappUninstallSource::kAppMenu,
        base::BindLambdaForTesting([&](webapps::UninstallResultCode code) {
          EXPECT_EQ(code, webapps::UninstallResultCode::kAppRemoved);
          run_loop.Quit();
        }));

    run_loop.Run();
  }

  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuMediaTypeNone(GURL(kAppUrl1), GURL(kAppUrl1));

  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKNEWTAB));
  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKNEWWINDOW));
  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_COPYLINKLOCATION));
  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW));
  ASSERT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKBOOKMARKAPP));
  ASSERT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKINPROFILE));
  ASSERT_FALSE(menu->IsItemInRangePresent(IDC_OPEN_LINK_IN_PROFILE_FIRST,
                                          IDC_OPEN_LINK_IN_PROFILE_LAST));
}

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest,
                       InAppOpenEntryPresentForRegularURLs) {
  const AppId app_id = InstallTestWebApp(GURL(kAppUrl1));
  BrowserWindowInterface* app_window = OpenTestWebApp(app_id);

  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuMediaTypeNoneInWebContents(
          app_window->GetTabStripModel()->GetActiveWebContents(),
          GURL("http://www.example.com"), GURL("http://www.example.com"));

  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKNEWTAB));
  ASSERT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKNEWWINDOW));
  ASSERT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW));
  ASSERT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKBOOKMARKAPP));
  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_COPYLINKLOCATION));
  ASSERT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKINPROFILE));
  ASSERT_FALSE(menu->IsItemInRangePresent(IDC_OPEN_LINK_IN_PROFILE_FIRST,
                                          IDC_OPEN_LINK_IN_PROFILE_LAST));
}

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest, OpenInAppAbsentForIncognito) {
  InstallTestWebApp(GURL(kAppUrl1));
  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();

  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuMediaTypeNoneInWebContents(
          incognito_browser->GetTabStripModel()->GetActiveWebContents(),
          GURL(kAppUrl1), GURL(kAppUrl1));

  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKNEWTAB));
  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKNEWWINDOW));
  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW));
  ASSERT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKBOOKMARKAPP));
  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_COPYLINKLOCATION));
  ASSERT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKINPROFILE));
  ASSERT_FALSE(menu->IsItemInRangePresent(IDC_OPEN_LINK_IN_PROFILE_FIRST,
                                          IDC_OPEN_LINK_IN_PROFILE_LAST));
}

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest,
                       InAppOpenEntryPresentForSameAppURLs) {
  const AppId app_id = InstallTestWebApp(GURL(kAppUrl1));
  BrowserWindowInterface* app_window = OpenTestWebApp(app_id);

  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuMediaTypeNoneInWebContents(
          app_window->GetTabStripModel()->GetActiveWebContents(),
          GURL(kAppUrl1), GURL(kAppUrl1));

  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKNEWTAB));
  ASSERT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKNEWWINDOW));
  ASSERT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW));
  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKBOOKMARKAPP));
  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_COPYLINKLOCATION));
  ASSERT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKINPROFILE));
  ASSERT_FALSE(menu->IsItemInRangePresent(IDC_OPEN_LINK_IN_PROFILE_FIRST,
                                          IDC_OPEN_LINK_IN_PROFILE_LAST));
}

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest,
                       InAppOpenEntryPresentForOtherAppURLs) {
  const AppId app_id = InstallTestWebApp(GURL(kAppUrl1));
  InstallTestWebApp(GURL(kAppUrl2));

  BrowserWindowInterface* app_window = OpenTestWebApp(app_id);

  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuMediaTypeNoneInWebContents(
          app_window->GetTabStripModel()->GetActiveWebContents(),
          GURL(kAppUrl2), GURL(kAppUrl2));

  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKNEWTAB));
  ASSERT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKNEWWINDOW));
  ASSERT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW));
  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKBOOKMARKAPP));
  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_COPYLINKLOCATION));
  ASSERT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKINPROFILE));
  ASSERT_FALSE(menu->IsItemInRangePresent(IDC_OPEN_LINK_IN_PROFILE_FIRST,
                                          IDC_OPEN_LINK_IN_PROFILE_LAST));
}

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest, OpenEntryAbsentForFilteredURLs) {
  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuMediaTypeNone(GURL("chrome://history"), GURL());

  ASSERT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKNEWTAB));
  ASSERT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKNEWWINDOW));
  ASSERT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW));
  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_COPYLINKLOCATION));
  ASSERT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKINPROFILE));
  ASSERT_FALSE(menu->IsItemInRangePresent(IDC_OPEN_LINK_IN_PROFILE_FIRST,
                                          IDC_OPEN_LINK_IN_PROFILE_LAST));
}

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest, ContextMenuForCanvas) {
  content::ContextMenuParams params;
  params.media_type = blink::mojom::ContextMenuDataMediaType::kCanvas;

  auto menu = CreateContextMenuFromParams(params);

  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_SAVEIMAGEAS));
  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_COPYIMAGE));
}

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest,
                       ContextMenuForEmojiPanel_Editable) {
  content::ContextMenuParams params;
  params.is_editable = true;

  auto menu = CreateContextMenuFromParams(params);

  EXPECT_EQ(ui::IsEmojiPanelSupported(),
            menu->IsItemPresent(IDC_CONTENT_CONTEXT_EMOJI));
}

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest,
                       ContextMenuForEmojiPanel_NonEditable) {
  content::ContextMenuParams params;
  params.is_editable = false;

  auto menu = CreateContextMenuFromParams(params);

  // Emoji context menu item should never be present on a non-editable field.
  EXPECT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_EMOJI));
}

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest, ShowsToastOnLinkCopied) {
  auto menu = CreateContextMenuMediaTypeNone(GURL("http://www.google.com/"),
                                             GURL("http://www.google.com/"));
  menu->ExecuteCommand(IDC_CONTENT_CONTEXT_COPYLINKLOCATION,
                       /*event_flags=*/0);
  EXPECT_TRUE(ToastController::From(browser())->IsShowingToast());
}

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest, ShowsToastOnImageCopied) {
  content::ContextMenuParams params;
  params.media_type = blink::mojom::ContextMenuDataMediaType::kCanvas;

  auto menu = CreateContextMenuFromParams(params);
  menu->ExecuteCommand(IDC_CONTENT_CONTEXT_COPYIMAGE, /*event_flags=*/0);
  EXPECT_TRUE(ToastController::From(browser())->IsShowingToast());
}

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest, ShowsToastOnVideoFrameCopied) {
  content::ContextMenuParams params;
  params.media_type = blink::mojom::ContextMenuDataMediaType::kCanvas;

  auto menu = CreateContextMenuFromParams(params);
  menu->ExecuteCommand(IDC_CONTENT_CONTEXT_COPYVIDEOFRAME, /*event_flags=*/0);
  EXPECT_TRUE(ToastController::From(browser())->IsShowingToast());
}

class DataControlsContextMenuBrowserTest : public ContextMenuBrowserTest {
 public:
  DataControlsContextMenuBrowserTest() {
    scoped_feature_list_.InitAndEnableFeature(
        data_controls::kDataControlsSearchWith);
  }

  std::unique_ptr<TestRenderViewContextMenu> SetUpReadingModeAndCreateMenu(
      const std::string& data_controls_rule) {
    EXPECT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL("about:blank")));

    TemplateURLService* model =
        TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
    EXPECT_NE(model, nullptr);
    search_test_utils::WaitForTemplateURLServiceToLoad(model);

    data_controls::SetDataControls(browser()->GetProfile()->GetPrefs(),
                                   {data_controls_rule});

    read_anything::ReadAnythingEntryPointController::ShowUI(
        browser(), ReadAnythingOpenTrigger::kAppMenu,
        read_anything::ReadAnythingEntryPointController::Presentation::
            kSidePanel);
    auto* const side_panel_ui = SidePanelUI::From(browser());
    EXPECT_TRUE(side_panel_ui);
    auto* const web_contents =
        side_panel_ui->GetWebContentsForTest(SidePanelEntryId::kReadAnything);
    EXPECT_TRUE(web_contents);

    content::ContextMenuParams params;
    params.media_type = blink::mojom::ContextMenuDataMediaType::kNone;
    params.selection_text = u"Google";
    params.page_url = web_contents->GetVisibleURL();
    params.source_type = ui::mojom::MenuSourceType::kMouse;
    params.properties[prefs::kDefaultSearchProviderContextMenuAccessAllowed] =
        "";

    auto menu = std::make_unique<TestRenderViewContextMenu>(
        *web_contents->GetPrimaryMainFrame(), params);
    menu->SetBrowser(browser());
    menu->Init();

    return menu;
  }

  std::unique_ptr<TestRenderViewContextMenu> SetUpVideoAndCreateMenu(
      const std::string& data_controls_rule) {
    EXPECT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL("about:blank")));

    TemplateURLService* model =
        TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
    EXPECT_NE(model, nullptr);
    search_test_utils::WaitForTemplateURLServiceToLoad(model);

    TemplateURLData data;
    data.SetShortName(u"TestSearch");
    data.SetKeyword(u"test.com");
    data.SetURL("http://www.test.com/search?q={searchTerms}");
    data.image_url = "http://www.test.com/searchbyimage/upload";
    data.new_tab_url = "https://www.test.com/newtab";
    TemplateURL* template_url = model->Add(std::make_unique<TemplateURL>(data));
    model->SetUserSelectedDefaultSearchProvider(template_url);

    data_controls::SetDataControls(browser()->GetProfile()->GetPrefs(),
                                   {data_controls_rule});

    content::ContextMenuParams params;
    params.media_type = blink::mojom::ContextMenuDataMediaType::kVideo;
    params.media_flags = blink::ContextMenuData::kMediaHasReadableVideoFrame;
    params.src_url = GURL("https://www.example.com/video.mp4");
    params.page_url = GURL("https://www.example.com/");

    auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
    auto menu = std::make_unique<TestRenderViewContextMenu>(
        *web_contents->GetPrimaryMainFrame(), params);
    menu->SetBrowser(browser());
    menu->Init();
    return menu;
  }

  std::unique_ptr<TestRenderViewContextMenu> SetUpImageAndCreateMenu(
      const std::string& data_controls_rule) {
    EXPECT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL("about:blank")));

    data_controls::SetDataControls(browser()->GetProfile()->GetPrefs(),
                                   {data_controls_rule});

    content::ContextMenuParams params;
    params.media_type = blink::mojom::ContextMenuDataMediaType::kImage;
    params.src_url = GURL("https://www.example.com/image.png");
    params.page_url = GURL("https://www.example.com/");

    auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
    auto menu = std::make_unique<TestRenderViewContextMenu>(
        *web_contents->GetPrimaryMainFrame(), params);
    menu->SetBrowser(browser());
    menu->Init();
    return menu;
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(DataControlsContextMenuBrowserTest,
                       DataControlsSearchWith_ReadingModeBlock) {
  auto menu = SetUpReadingModeAndCreateMenu(R"({
      "name": "block",
      "rule_id": "987",
      "sources": {"urls": ["*"]},
      "restrictions": [{"class": "CLIPBOARD", "level": "BLOCK"}]
  })");

  EXPECT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_SEARCHWEBFOR));
}

IN_PROC_BROWSER_TEST_F(DataControlsContextMenuBrowserTest,
                       DataControlsSearchWith_ReadingModeWarn) {
  base::HistogramTester histogram_tester;
  auto menu = SetUpReadingModeAndCreateMenu(R"({
      "name": "warn",
      "rule_id": "987",
      "sources": {"urls": ["*"]},
      "restrictions": [{"class": "CLIPBOARD", "level": "WARN"}]
  })");

  EXPECT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_SEARCHWEBFOR));

  data_controls::DesktopDataControlsDialogTestHelper helper(
      data_controls::DataControlsDialog::Type::kClipboardActionWarn);

  menu->ExecuteCommand(IDC_CONTENT_CONTEXT_SEARCHWEBFOR, /*event_flags=*/0);

  helper.WaitForDialogToInitialize();
  helper.CloseDialogWithoutBypass();
  helper.WaitForDialogToClose();

  histogram_tester.ExpectUniqueSample(
      "Enterprise.DataControls.SearchWith.Verdict",
      data_controls::Rule::Level::kWarn, 1);
}

IN_PROC_BROWSER_TEST_F(DataControlsContextMenuBrowserTest,
                       DataControlsSearchWith_VideoBlock) {
  auto menu = SetUpVideoAndCreateMenu(R"({
                                   "name": "block_rule",
                                   "rule_id": "123",
                                   "sources": {
                                     "urls": ["*"]
                                   },
                                   "restrictions": [
                                     {"class": "CLIPBOARD", "level": "BLOCK"}
                                   ]
                                 })");

  // Search items should be hidden by clipboard policy.
  EXPECT_FALSE(
      menu->IsItemPresent(IDC_CONTENT_CONTEXT_SEARCHLENSFORVIDEOFRAME));
  EXPECT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_SEARCHWEBFORVIDEOFRAME));
}

class DataControlsContextMenuMenuSimplificationBrowserTest
    : public DataControlsContextMenuBrowserTest,
      public ::testing::WithParamInterface<bool> {
 public:
  DataControlsContextMenuMenuSimplificationBrowserTest() {
    if (GetParam()) {
      menu_simplification_feature_list_.InitAndEnableFeature(
          features::kMenuSimplification);
    } else {
      menu_simplification_feature_list_.InitAndDisableFeature(
          features::kMenuSimplification);
    }
  }

 private:
  base::test::ScopedFeatureList menu_simplification_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         DataControlsContextMenuMenuSimplificationBrowserTest,
                         ::testing::Bool());

IN_PROC_BROWSER_TEST_P(DataControlsContextMenuMenuSimplificationBrowserTest,
                       DataControlsSearchWith_VideoWarn) {
  auto menu = SetUpVideoAndCreateMenu(R"({
                                   "name": "warn_rule",
                                   "rule_id": "123",
                                   "sources": {
                                     "urls": ["*"]
                                   },
                                   "restrictions": [
                                     {"class": "CLIPBOARD", "level": "WARN"}
                                   ]
                                 })");

  // Only the web search item should be visible because it's a non-Google
  // provider and it's only a warning.
  EXPECT_TRUE(
      menu->GetMenuModelAndItemIndex(IDC_CONTENT_CONTEXT_SEARCHWEBFORVIDEOFRAME)
          .has_value());
  EXPECT_FALSE(menu->GetMenuModelAndItemIndex(
                       IDC_CONTENT_CONTEXT_SEARCHLENSFORVIDEOFRAME)
                   .has_value());

  data_controls::DesktopDataControlsDialogTestHelper helper(
      data_controls::DataControlsDialog::Type::kClipboardActionWarn);

  menu->ExecuteCommand(IDC_CONTENT_CONTEXT_SEARCHWEBFORVIDEOFRAME,
                       /*event_flags=*/0);

  helper.WaitForDialogToInitialize();
  helper.CloseDialogWithoutBypass();
  helper.WaitForDialogToClose();
}

IN_PROC_BROWSER_TEST_F(DataControlsContextMenuBrowserTest,
                       DataControlsCopy_VideoBlocked) {
  auto menu = SetUpVideoAndCreateMenu(R"({
                                   "name": "block_rule",
                                   "rule_id": "123",
                                   "sources": {
                                     "urls": ["*"]
                                   },
                                   "restrictions": [
                                     {"class": "CLIPBOARD", "level": "BLOCK"}
                                   ]
                                 })");

  menu->ExecuteCommand(IDC_CONTENT_CONTEXT_COPYVIDEOFRAME, /*event_flags=*/0);

  // The toast should NOT be showing.
  EXPECT_FALSE(ToastController::From(browser())->IsShowingToast());
}

IN_PROC_BROWSER_TEST_F(DataControlsContextMenuBrowserTest,
                       DataControlsCopy_VideoWarn) {
  auto menu = SetUpVideoAndCreateMenu(R"({
                                   "name": "warn_rule",
                                   "rule_id": "123",
                                   "sources": {
                                     "urls": ["*"]
                                   },
                                   "restrictions": [
                                     {"class": "CLIPBOARD", "level": "WARN"}
                                   ]
                                 })");

  menu->ExecuteCommand(IDC_CONTENT_CONTEXT_COPYVIDEOFRAME, /*event_flags=*/0);

  // The toast should NOT show.
  EXPECT_FALSE(ToastController::From(browser())->IsShowingToast());
}

IN_PROC_BROWSER_TEST_F(DataControlsContextMenuBrowserTest,
                       DataControlsCopy_ImageBlocked) {
  auto menu = SetUpImageAndCreateMenu(R"({
                                   "name": "block_rule",
                                   "rule_id": "123",
                                   "sources": {
                                     "urls": ["*"]
                                   },
                                   "restrictions": [
                                     {"class": "CLIPBOARD", "level": "BLOCK"}
                                   ]
                                 })");

  menu->ExecuteCommand(IDC_CONTENT_CONTEXT_COPYIMAGE, /*event_flags=*/0);

  // The toast should NOT be showing.
  EXPECT_FALSE(ToastController::From(browser())->IsShowingToast());
}

IN_PROC_BROWSER_TEST_F(DataControlsContextMenuBrowserTest,
                       DataControlsCopy_ImageWarn) {
  auto menu = SetUpImageAndCreateMenu(R"({
                                   "name": "warn_rule",
                                   "rule_id": "123",
                                   "sources": {
                                     "urls": ["*"]
                                   },
                                   "restrictions": [
                                     {"class": "CLIPBOARD", "level": "WARN"}
                                   ]
                                 })");

  menu->ExecuteCommand(IDC_CONTENT_CONTEXT_COPYIMAGE, /*event_flags=*/0);

  // The toast should NOT show.
  EXPECT_FALSE(ToastController::From(browser())->IsShowingToast());
}

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest,
                       ShowToastOnSidePanelContextMenus) {
  read_anything::ReadAnythingEntryPointController::ShowUI(
      browser(), ReadAnythingOpenTrigger::kAppMenu,
      read_anything::ReadAnythingEntryPointController::Presentation::
          kSidePanel);
  auto* const side_panel_ui = SidePanelUI::From(browser());
  ASSERT_TRUE(side_panel_ui);
  auto* const web_contents =
      side_panel_ui->GetWebContentsForTest(SidePanelEntryId::kReadAnything);
  ASSERT_TRUE(web_contents);

  auto menu = CreateContextMenuInWebContents(
      web_contents, GURL("http://www.google.com/"),
      GURL("http://www.google.com/"), u"Google",
      blink::mojom::ContextMenuDataMediaType::kCanvas,
      ui::mojom::MenuSourceType::kMouse);
  menu->ExecuteCommand(IDC_CONTENT_CONTEXT_COPYIMAGE, /*event_flags=*/0);
  EXPECT_TRUE(ToastController::From(browser())->IsShowingToast());
}

#if BUILDFLAG(IS_CHROMEOS)
// Executing the emoji panel item with no associated browser should not crash.
IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest,
                       ContextMenuForEmojiPanel_NullBrowserCrash) {
  ui::SetShowEmojiKeyboardCallback(base::BindLambdaForTesting(
      [](ui::EmojiPickerCategory unused, ui::EmojiPickerFocusBehavior,
         const std::string&) { ui::ShowTabletModeEmojiPanel(); }));
  std::unique_ptr<content::WebContents> detached_web_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(browser()->GetProfile()));
  TestRenderViewContextMenu menu(*detached_web_contents->GetPrimaryMainFrame(),
                                 {});
  menu.Init();
  menu.ExecuteCommand(IDC_CONTENT_CONTEXT_EMOJI, 0);
}
#else
// Executing the emoji panel item with no associated browser should not crash.
IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest,
                       ContextMenuForEmojiPanel_NullBrowserCrash) {
  std::unique_ptr<content::WebContents> detached_web_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(browser()->GetProfile()));
  TestRenderViewContextMenu menu(*detached_web_contents->GetPrimaryMainFrame(),
                                 {});
  menu.Init();
  menu.ExecuteCommand(IDC_CONTENT_CONTEXT_EMOJI, 0);
}
#endif  // BUILDFLAG(IS_CHROMEOS)

// Only Chrome OS supports emoji panel callbacks.
#if BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest,
                       ContextMenuForEmojiPanel_NoCallback) {
  // Reset the emoji callback.
  ui::SetShowEmojiKeyboardCallback(
      base::RepeatingCallback<void(ui::EmojiPickerCategory,
                                   ui::EmojiPickerFocusBehavior,
                                   const std::string&)>());

  content::ContextMenuParams params;
  params.is_editable = true;

  auto menu = CreateContextMenuFromParams(params);

  // If there's no callback, the emoji context menu should not be present.
  EXPECT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_EMOJI));
}
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(ENABLE_COMPOSE)
struct ContextMenuForComposeTestCase {
  std::string test_name;
  bool is_editable;
  std::optional<blink::mojom::FormControlType> form_control_type;
  uint64_t form_renderer_id;
  uint64_t field_renderer_id;
  bool should_trigger_compose_context_menu;
  bool expected;
};

class ContextMenuForComposeBrowserTest
    : public ContextMenuBrowserTestBase,
      public ::testing::WithParamInterface<ContextMenuForComposeTestCase> {};

IN_PROC_BROWSER_TEST_P(ContextMenuForComposeBrowserTest,
                       TestComposeItemPresent) {
  const ContextMenuForComposeTestCase& test_case = GetParam();

  content::ContextMenuParams params;
  params.is_editable = test_case.is_editable;
  MockChromeComposeClient compose_client(
      browser()->GetTabStripModel()->GetActiveWebContents());
  ON_CALL(compose_client, ShouldTriggerContextMenu(_, _))
      .WillByDefault(Return(test_case.should_trigger_compose_context_menu));

  auto menu =
      std::make_unique<TestRenderViewContextMenu>(*browser()
                                                       ->GetTabStripModel()
                                                       ->GetActiveWebContents()
                                                       ->GetPrimaryMainFrame(),
                                                  params);
  menu->SetChromeComposeClient(&compose_client);
  menu->Init();

  ASSERT_EQ(menu->IsItemPresent(IDC_CONTEXT_COMPOSE), test_case.expected);
}

INSTANTIATE_TEST_SUITE_P(
    ContextMenuBrowserTests,
    ContextMenuForComposeBrowserTest,
    ::testing::ValuesIn<ContextMenuForComposeTestCase>({
        {.test_name = "Enabled",
         .is_editable = true,
         .should_trigger_compose_context_menu = true,
         .expected = true},
        {.test_name = "NotEditable",
         .is_editable = false,
         .should_trigger_compose_context_menu = true,
         .expected = false},
        {.test_name = "ShouldNotOffer",
         .is_editable = true,
         .should_trigger_compose_context_menu = false,
         .expected = false},
    }),
    [](const testing::TestParamInfo<
        ContextMenuForComposeBrowserTest::ParamType>& info) {
      return info.param.test_name;
    });
#endif  // BUILDFLAG(ENABLE_COMPOSE)

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest, CopyLinkTextMouse) {
  std::unique_ptr<TestRenderViewContextMenu> menu = CreateContextMenu(
      GURL("http://www.google.com/"), GURL("http://www.google.com/"), u"Google",
      blink::mojom::ContextMenuDataMediaType::kNone,
      ui::mojom::MenuSourceType::kMouse);

  ASSERT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_COPYLINKTEXT));
}

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest, CopyLinkTextTouchNoText) {
  std::unique_ptr<TestRenderViewContextMenu> menu = CreateContextMenu(
      GURL("http://www.google.com/"), GURL("http://www.google.com/"), u"",
      blink::mojom::ContextMenuDataMediaType::kNone,
      ui::mojom::MenuSourceType::kTouch);

  ASSERT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_COPYLINKTEXT));
}

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest, CopyLinkTextTouchTextOnly) {
  std::unique_ptr<TestRenderViewContextMenu> menu = CreateContextMenu(
      GURL("http://www.google.com/"), GURL("http://www.google.com/"), u"Google",
      blink::mojom::ContextMenuDataMediaType::kNone,
      ui::mojom::MenuSourceType::kTouch);

  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_COPYLINKTEXT));
}

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest, CopyLinkTextTouchTextImage) {
  std::unique_ptr<TestRenderViewContextMenu> menu = CreateContextMenu(
      GURL("http://www.google.com/"), GURL("http://www.google.com/"), u"Google",
      blink::mojom::ContextMenuDataMediaType::kImage,
      ui::mojom::MenuSourceType::kTouch);

  ASSERT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_COPYLINKTEXT));
}

// Opens a link in a new tab via a "real" context menu.
IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest, RealMenu) {
  ContextMenuNotificationObserver menu_observer(
      IDC_CONTENT_CONTEXT_OPENLINKNEWTAB);
  ui_test_utils::AllBrowserTabAddedWaiter add_tab;

  // Go to a page with a link
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL("data:text/html,<a href='about:blank'>link</a>")));

  // Open a context menu.
  blink::WebMouseEvent mouse_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_event.button = blink::WebMouseEvent::Button::kRight;
  mouse_event.SetPositionInWidget(15, 15);
  content::WebContents* tab =
      browser()->GetTabStripModel()->GetActiveWebContents();
  gfx::Rect offset = tab->GetContainerBounds();
  mouse_event.SetPositionInScreen(15 + offset.x(), 15 + offset.y());
  mouse_event.click_count = 1;
  tab->GetPrimaryMainFrame()
      ->GetRenderViewHost()
      ->GetWidget()
      ->ForwardMouseEvent(mouse_event);
  mouse_event.SetType(blink::WebInputEvent::Type::kMouseUp);
  tab->GetPrimaryMainFrame()
      ->GetRenderViewHost()
      ->GetWidget()
      ->ForwardMouseEvent(mouse_event);

  // The menu_observer will select "Open in new tab", wait for the new tab to
  // be added.
  tab = add_tab.Wait();
  EXPECT_TRUE(content::WaitForLoadStop(tab));

  // Verify that it's the correct tab.
  EXPECT_EQ(GURL("about:blank"), tab->GetLastCommittedURL());
}

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest,
                       OpenNewTabInChromeFromWebAppWithAnOpenBrowser) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL title1(embedded_test_server()->GetURL("/title1.html"));
  GURL title2(embedded_test_server()->GetURL("/title2.html"));

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), title1));
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();

  EXPECT_EQ(tab_strip_model->count(), 1);

  const AppId app_id = InstallTestWebApp(
      GURL(kAppUrl1), web_app::mojom::UserDisplayMode::kTabbed);

  EXPECT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(), 1u);
  BrowserWindowInterface* app_browser = OpenTestWebApp(app_id);
  EXPECT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(), 2u);

  TabStripModel* app_tab_strip_model = app_browser->GetTabStripModel();
  EXPECT_EQ(app_tab_strip_model->count(), 1);

  // Set up menu with link URL.
  content::ContextMenuParams params;
  params.link_url = title2;
  params.page_url = title1;

  // Select "Open Link in New Tab" and wait for the new tab to be added.
  TestRenderViewContextMenu menu(*app_browser->GetTabStripModel()
                                      ->GetActiveWebContents()
                                      ->GetPrimaryMainFrame(),
                                 params);
  menu.Init();

  ui_test_utils::AllBrowserTabAddedWaiter add_tab;
  menu.ExecuteCommand(IDC_CONTENT_CONTEXT_OPENLINKNEWTAB, 0);
  content::WebContents* tab = add_tab.Wait();
  EXPECT_TRUE(content::WaitForLoadStop(tab));

  EXPECT_EQ(title2, tab->GetLastCommittedURL());
  EXPECT_EQ(tab_strip_model->count(), 2);
  EXPECT_EQ(app_tab_strip_model->count(), 1);
  EXPECT_TRUE(GlobalBrowserCollection::GetInstance()
                  ->FindBrowserWithTab(tab)
                  ->GetType() == BrowserWindowInterface::TYPE_NORMAL);
}

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest,
                       OpenNewTabInChromeFromWebAppWithoutAnOpenBrowser) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL title1(embedded_test_server()->GetURL("/title1.html"));

  const AppId app_id = InstallTestWebApp(
      GURL(kAppUrl1), web_app::mojom::UserDisplayMode::kTabbed);
  BrowserWindowInterface* app_browser = OpenTestWebApp(app_id);

  browser()->GetTabStripModel()->CloseWebContentsAt(/*index=*/0,
                                                    TabCloseTypes::CLOSE_NONE);
  CloseBrowserSynchronously(browser());
  EXPECT_FALSE(web_app::IsBrowserOpen(browser()));
  EXPECT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(), 1u);

  TabStripModel* app_tab_strip_model = app_browser->GetTabStripModel();
  EXPECT_EQ(app_tab_strip_model->count(), 1);

  // Set up menu with link URL.
  content::ContextMenuParams params;
  params.link_url = title1;
  params.page_url =
      app_browser->GetTabStripModel()->GetActiveWebContents()->GetVisibleURL();

  // Select "Open Link in New Tab" and wait for the new tab to be added.
  TestRenderViewContextMenu menu(*app_browser->GetTabStripModel()
                                      ->GetActiveWebContents()
                                      ->GetPrimaryMainFrame(),
                                 params);
  menu.Init();

  ui_test_utils::AllBrowserTabAddedWaiter add_tab;
  menu.ExecuteCommand(IDC_CONTENT_CONTEXT_OPENLINKNEWTAB, 0);
  content::WebContents* tab = add_tab.Wait();
  EXPECT_TRUE(content::WaitForLoadStop(tab));

  EXPECT_EQ(title1, tab->GetLastCommittedURL());
  EXPECT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(), 2u);
  EXPECT_TRUE(GlobalBrowserCollection::GetInstance()
                  ->FindBrowserWithTab(tab)
                  ->GetType() == BrowserWindowInterface::TYPE_NORMAL);

  TabStripModel* tab_strip_model = GlobalBrowserCollection::GetInstance()
                                       ->FindBrowserWithTab(tab)
                                       ->GetTabStripModel();
  EXPECT_EQ(app_tab_strip_model->count(), 1);
  EXPECT_EQ(tab_strip_model->count(), 1);
}

// Verify that "Open Link in New Tab" doesn't crash for about:blank.
// This is a regression test for https://crbug.com/40176721.
IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest, OpenAboutBlankInNewTab) {
  ui_test_utils::AllBrowserTabAddedWaiter add_tab;

  ASSERT_TRUE(embedded_test_server()->Start());
  GURL page(embedded_test_server()->GetURL("/title1.html"));

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), page));

  // Set up menu with link URL.
  content::ContextMenuParams params;
  params.link_url = GURL("about:blank");
  params.page_url = page;

  // Select "Open Link in New Tab" and wait for the new tab to be added.
  auto menu = CreateContextMenuFromParams(params);
  menu->ExecuteCommand(IDC_CONTENT_CONTEXT_OPENLINKNEWTAB, 0);

  content::WebContents* tab = add_tab.Wait();
  EXPECT_TRUE(content::WaitForLoadStop(tab));

  // Verify that it's the correct tab.
  EXPECT_EQ(GURL("about:blank"), tab->GetLastCommittedURL());
}

// Verify that "Open Link in New Tab" doesn't crash for data: URLs.
// This is a regression test for https://crbug.com/40176721.
IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest, OpenDataURLInNewTab) {
  ui_test_utils::AllBrowserTabAddedWaiter add_tab;

  ASSERT_TRUE(embedded_test_server()->Start());
  GURL page(embedded_test_server()->GetURL("/title1.html"));

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), page));

  // Set up menu with link URL.
  content::ContextMenuParams params;
  params.link_url = GURL("data:text/html,hello");
  params.page_url = page;

  // Select "Open Link in New Tab" and wait for the new tab to be added.
  auto menu = CreateContextMenuFromParams(params);
  menu->ExecuteCommand(IDC_CONTENT_CONTEXT_OPENLINKNEWTAB, 0);

  content::WebContents* tab = add_tab.Wait();
  EXPECT_TRUE(content::WaitForLoadStop(tab));

  // Main frame navigations to data: URLs are blocked, so we don't check the
  // final URL of the new tab.
}

// Verify that "Open Link in New Tab" doesn't send URL fragment as referrer.
IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest, OpenInNewTabReferrer) {
  ui_test_utils::AllBrowserTabAddedWaiter add_tab;

  ASSERT_TRUE(embedded_test_server()->Start());
  GURL echoheader(embedded_test_server()->GetURL("/echoheader?Referer"));

  // Go to a |page| with a link to echoheader URL.
  GURL page("data:text/html,<a href='" + echoheader.spec() + "'>link</a>");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), page));

  // Set up referrer URL with fragment.
  const GURL kReferrerWithFragment("http://foo.com/test#fragment");
  static constexpr char kCorrectReferrer[] = "http://foo.com/";

  // Set up menu with link URL.
  content::ContextMenuParams params;
  params.page_url = kReferrerWithFragment;
  params.frame_url = params.page_url;
  params.link_url = echoheader;

  // Select "Open Link in New Tab" and wait for the new tab to be added.
  auto menu = CreateContextMenuFromParams(params);
  menu->ExecuteCommand(IDC_CONTENT_CONTEXT_OPENLINKNEWTAB, 0);

  content::WebContents* tab = add_tab.Wait();
  EXPECT_TRUE(content::WaitForLoadStop(tab));

  // Verify that it's the correct tab.
  ASSERT_EQ(echoheader, tab->GetLastCommittedURL());
  // Verify that the text on the page matches |kCorrectReferrer|.
  ASSERT_EQ(kCorrectReferrer,
            content::EvalJs(tab, "window.document.body.textContent;"));

  // Verify that the referrer on the page matches |kCorrectReferrer|.
  ASSERT_EQ(kCorrectReferrer,
            content::EvalJs(tab, "window.document.referrer;"));
}

// Verify that "Open Link in Incognito Window " doesn't send referrer URL.
IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest, OpenIncognitoNoneReferrer) {
  ui_test_utils::AllBrowserTabAddedWaiter add_tab;

  ASSERT_TRUE(embedded_test_server()->Start());
  GURL echoheader(embedded_test_server()->GetURL("/echoheader?Referer"));

  // Go to a |page| with a link to echoheader URL.
  GURL page("data:text/html,<a href='" + echoheader.spec() + "'>link</a>");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), page));

  // Set up referrer URL with fragment.
  const GURL kReferrerWithFragment("http://foo.com/test#fragment");

  // Set up menu with link URL.
  content::ContextMenuParams params;
  params.page_url = kReferrerWithFragment;
  params.link_url = echoheader;

  // Select "Open Link in Incognito Window" and wait for window to be added.
  auto menu = CreateContextMenuFromParams(params);
  menu->ExecuteCommand(IDC_CONTENT_CONTEXT_OPENLINKOFFTHERECORD, 0);

  content::WebContents* tab = add_tab.Wait();
  EXPECT_TRUE(content::WaitForLoadStop(tab));

  // Verify that it's the correct tab.
  ASSERT_EQ(echoheader, tab->GetLastCommittedURL());
  // Verify that the text on the page is "None".
  ASSERT_EQ("None", content::EvalJs(tab, "window.document.body.textContent;"));

  // Verify that the referrer on the page is "".
  ASSERT_EQ("", content::EvalJs(tab, "window.document.referrer;"));
}

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest,
                       OpenLinkInNewWindowRecordsFromTriggerMetric) {
  constexpr char kFromTrigger[] =
      "InitialWebUI.NewWindow.Navigation.WithExistingWindow."
      "BrowserWindow.FirstPaint.FromTrigger3";
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL target_url = embedded_test_server()->GetURL("/title1.html");
  GURL page("data:text/html,<a href='" + target_url.spec() + "'>link</a>");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), page));

  base::HistogramTester histogram_tester;
  base::StatisticsRecorder::HistogramWaiter waiter(kFromTrigger);
  InitialWebUIMetricsService::SkipStartupForTesting();

  content::ContextMenuParams params;
  params.page_url = page;
  params.link_url = target_url;
  auto menu = CreateContextMenuFromParams(params);

  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  const base::TimeTicks trigger_time =
      base::TimeTicks::Now() - base::Milliseconds(25);
  {
    ui::ScopedTime scoped_event_time(ui::kInputEventTime, trigger_time);
    menu->ExecuteCommand(IDC_CONTENT_CONTEXT_OPENLINKNEWWINDOW, 0);
  }

  BrowserWindowInterface* new_browser = browser_created_observer.Wait();
  ASSERT_TRUE(new_browser);
  auto* manager = InitialWebUIWindowMetricsManager::From(new_browser);
  ASSERT_TRUE(manager);
  EXPECT_EQ(initial_webui::NewWindowCreationSource::kNavigation,
            manager->GetCreationSourceForTesting());
  EXPECT_EQ(trigger_time, manager->GetTriggerTimeForTesting());

  waiter.Wait();
  const auto samples = histogram_tester.GetAllSamples(kFromTrigger);
  ASSERT_EQ(1u, samples.size());
  EXPECT_EQ(1, samples[0].count);
  EXPECT_GE(samples[0].min, 25);
}

// Check filename on clicking "Save Link As" via a "real" context menu.
IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest, SuggestedFileName) {
  // Register observer.
  ContextMenuWaiter menu_observer;

  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url(embedded_test_server()->GetURL("/download-anchor-same-origin.html"));

  // Go to a page with a link having download attribute.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  // Open a context menu.
  blink::WebMouseEvent mouse_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_event.button = blink::WebMouseEvent::Button::kRight;
  mouse_event.SetPositionInWidget(15, 15);
  content::WebContents* tab =
      browser()->GetTabStripModel()->GetActiveWebContents();
  tab->GetPrimaryMainFrame()
      ->GetRenderViewHost()
      ->GetWidget()
      ->ForwardMouseEvent(mouse_event);
  mouse_event.SetType(blink::WebInputEvent::Type::kMouseUp);
  tab->GetPrimaryMainFrame()
      ->GetRenderViewHost()
      ->GetWidget()
      ->ForwardMouseEvent(mouse_event);

  // Wait for context menu to be visible.
  menu_observer.WaitForMenuOpenAndClose();

  // Compare filename.
  ASSERT_EQ(u"test_filename.png", menu_observer.params().suggested_filename);
}

// Check which commands are present after opening the context menu for the main
// frame.  This is a regression test for https://crbug.com/40132018.
IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest,
                       MenuContentsVerification_MainFrame) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url(embedded_test_server()->GetURL("/iframe.html"));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  // Open a context menu.
  ContextMenuWaiter menu_observer;
  blink::WebMouseEvent mouse_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_event.button = blink::WebMouseEvent::Button::kRight;
  mouse_event.SetPositionInWidget(2, 2);  // This is over the main frame.
  content::WebContents* tab =
      browser()->GetTabStripModel()->GetActiveWebContents();
  tab->GetPrimaryMainFrame()
      ->GetRenderViewHost()
      ->GetWidget()
      ->ForwardMouseEvent(mouse_event);
  mouse_event.SetType(blink::WebInputEvent::Type::kMouseUp);
  tab->GetPrimaryMainFrame()
      ->GetRenderViewHost()
      ->GetWidget()
      ->ForwardMouseEvent(mouse_event);

  // Wait for context menu to be visible.
  menu_observer.WaitForMenuOpenAndClose();

  // Verify that the expected context menu items are present.
  //
  // Note that the assertion below doesn't use exact matching via
  // testing::ElementsAre, because some platforms may include unexpected extra
  // elements (e.g. an extra separator and IDC=100 has been observed on some Mac
  // bots).
  EXPECT_THAT(menu_observer.GetCapturedCommandIds(),
              testing::IsSupersetOf({IDC_BACK, IDC_FORWARD, IDC_RELOAD,
                                     IDC_SAVE_PAGE, IDC_VIEW_SOURCE,
                                     IDC_CONTENT_CONTEXT_INSPECTELEMENT}));
  EXPECT_THAT(
      menu_observer.GetCapturedCommandIds(),
      testing::Not(testing::Contains(IDC_CONTENT_CONTEXT_VIEWFRAMESOURCE)));
  EXPECT_THAT(menu_observer.GetCapturedCommandIds(),
              testing::Not(testing::Contains(IDC_CONTENT_CONTEXT_RELOADFRAME)));
}

// Check which commands are present after opening the context menu for a
// subframe.
IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest,
                       MenuContentsVerification_Subframe) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url(embedded_test_server()->GetURL("/iframe.html"));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
  content::WebContents* tab =
      browser()->GetTabStripModel()->GetActiveWebContents();

  // Make sure the subframe doesn't contain any text, because the context menu
  // may behave differently when opened over text selection.  See also
  // https://crbug.com/40133938.
  {
    content::TestNavigationObserver nav_observer(tab, 1);
    const char kScript[] = R"(
        var frame = document.getElementsByTagName('iframe')[0];
        frame.src = 'data:text/html;charset=utf-8,%3Cbody%3E%3C%2Fbody%3E';
    )";
    ASSERT_TRUE(content::ExecJs(tab, kScript));
    nav_observer.Wait();
  }

  // Open a context menu.
  ContextMenuWaiter menu_observer;
  blink::WebMouseEvent mouse_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_event.button = blink::WebMouseEvent::Button::kRight;
  mouse_event.SetPositionInWidget(25, 25);  // This is over the subframe.
  tab->GetPrimaryMainFrame()
      ->GetRenderViewHost()
      ->GetWidget()
      ->ForwardMouseEvent(mouse_event);
  mouse_event.SetType(blink::WebInputEvent::Type::kMouseUp);
  tab->GetPrimaryMainFrame()
      ->GetRenderViewHost()
      ->GetWidget()
      ->ForwardMouseEvent(mouse_event);

  // Wait for context menu to be visible.
  menu_observer.WaitForMenuOpenAndClose();

  // Verify that the expected context menu items are present.
  //
  // Note that the assertion below doesn't use exact matching via
  // testing::ElementsAre, because some platforms may include unexpected extra
  // elements (e.g. an extra separator and IDC=100 has been observed on some Mac
  // bots).
  EXPECT_THAT(
      menu_observer.GetCapturedCommandIds(),
      testing::IsSupersetOf({IDC_BACK, IDC_FORWARD, IDC_RELOAD, IDC_VIEW_SOURCE,
                             IDC_SAVE_PAGE, IDC_CONTENT_CONTEXT_VIEWFRAMESOURCE,
                             IDC_CONTENT_CONTEXT_RELOADFRAME,
                             IDC_CONTENT_CONTEXT_INSPECTELEMENT}));
}

#if !BUILDFLAG(IS_MAC)
// Check whether correct non-located context menu shows up for image element
// with height more than visual viewport bounds.
IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest,
                       NonLocatedContextMenuOnLargeImageElement) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL image_url(
      "data:text/html,<html><img src=\"http://example.test/cat.jpg\" "
      "width=\"200\" height=\"10000\" tabindex=\"-1\" /></html>");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), image_url));

  // Open and close a context menu.
  ContextMenuWaiter menu_observer;
  content::WebContents* tab =
      browser()->GetTabStripModel()->GetActiveWebContents();

  // Focus on the image element with height more than visual viewport bounds
  // and center of element falls outside viewport area.
  content::SimulateMouseClickAt(tab, /*modifier=*/0,
                                blink::WebMouseEvent::Button::kLeft,
                                gfx::Point(15, 15));

  // Simulate non-located context menu on image element with Shift + F10.
  content::SimulateKeyPress(tab, ui::DomKey::F10, ui::DomCode::F10,
                            ui::VKEY_F10, /*control=*/false, /*shift=*/true,
                            /*alt=*/false, /*command=*/false);
  menu_observer.WaitForMenuOpenAndClose();

  // Verify that the expected context menu items are present.
  //
  // Note that the assertion below doesn't use exact matching via
  // testing::ElementsAre, because some platforms may include unexpected extra
  // elements (e.g. an extra separator and IDC=100 has been observed on some Mac
  // bots).
  EXPECT_THAT(menu_observer.GetCapturedCommandIds(),
              testing::IsSupersetOf({IDC_CONTENT_CONTEXT_OPENIMAGENEWTAB,
                                     IDC_CONTENT_CONTEXT_COPYIMAGE,
                                     IDC_CONTENT_CONTEXT_COPYIMAGELOCATION,
                                     IDC_CONTENT_CONTEXT_SAVEIMAGEAS}));
}

// Check whether correct non-located context menu shows up for anchor element
// inside an editable element.
IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest,
                       NonLocatedContextMenuOnAnchorElement) {
  const char kDataURIPrefix[] = "data:text/html;charset=utf-8,";
  const char kAnchorHtml[] =
      "<div contenteditable='true'>Some text and "
      "<a href='https://test.com' id='anchor1'>link</a></div> ";
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL(std::string(kDataURIPrefix) + kAnchorHtml)));

  // Open and close a context menu.
  ContextMenuWaiter menu_observer;
  content::WebContents* tab =
      browser()->GetTabStripModel()->GetActiveWebContents();
  int x = content::EvalJs(tab,
                          "var bounds = document.getElementById('anchor1')"
                          ".getBoundingClientRect();"
                          "Math.floor(bounds.left + bounds.width / 2);")
              .ExtractInt();
  int y = content::EvalJs(tab,
                          "var bounds = document.getElementById('anchor1')"
                          ".getBoundingClientRect();"
                          "Math.floor(bounds.top + bounds.height / 2);")
              .ExtractInt();

  // Focus in the middle of an anchor element.
  content::SimulateMouseClickAt(tab, /*modifiers=*/0,
                                blink::WebMouseEvent::Button::kLeft,
                                gfx::Point(x, y));

  // Simulate non-located context menu on anchor element with Shift + F10.
  content::SimulateKeyPress(tab, ui::DomKey::F10, ui::DomCode::F10,
                            ui::VKEY_F10, /*control=*/false, /*shift=*/true,
                            /*alt=*/false, /*command=*/false);
  menu_observer.WaitForMenuOpenAndClose();

  // Verify that the expected context menu items are present.
  EXPECT_THAT(menu_observer.GetCapturedCommandIds(),
              testing::IsSupersetOf({IDC_CONTENT_CONTEXT_OPENLINKNEWTAB,
                                     IDC_CONTENT_CONTEXT_OPENLINKNEWWINDOW}));
}
#endif

// Check filename on clicking "Save Link As" is ignored for cross origin.
IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest, SuggestedFileNameCrossOrigin) {
  // Register observer.
  ContextMenuWaiter menu_observer;

  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url(
      embedded_test_server()->GetURL("/download-anchor-cross-origin.html"));

  // Go to a page with a link having download attribute.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  // Open a context menu.
  blink::WebMouseEvent mouse_event(
      blink::WebInputEvent::Type::kMouseDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  mouse_event.button = blink::WebMouseEvent::Button::kRight;
  mouse_event.SetPositionInWidget(15, 15);
  content::WebContents* tab =
      browser()->GetTabStripModel()->GetActiveWebContents();
  tab->GetPrimaryMainFrame()
      ->GetRenderViewHost()
      ->GetWidget()
      ->ForwardMouseEvent(mouse_event);
  mouse_event.SetType(blink::WebInputEvent::Type::kMouseUp);
  tab->GetPrimaryMainFrame()
      ->GetRenderViewHost()
      ->GetWidget()
      ->ForwardMouseEvent(mouse_event);

  // Wait for context menu to be visible.
  menu_observer.WaitForMenuOpenAndClose();

  // Compare filename.
  std::u16string suggested_filename = menu_observer.params().suggested_filename;
  ASSERT_TRUE(suggested_filename.empty());
}

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest, OpenImageInNewTab) {
  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuMediaTypeImage(GURL("http://url.com/image.png"));
  ASSERT_FALSE(
      menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPEN_ORIGINAL_IMAGE_NEW_TAB));
  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENIMAGENEWTAB));
}

// Functionality is not present on ChromeOS.
#if !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest, OpenLinkInProfileEntryPresent) {
  {
    std::unique_ptr<TestRenderViewContextMenu> menu(
        CreateContextMenuMediaTypeNone(GURL("http://www.google.com/"),
                                       GURL("http://www.google.com/")));

    ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKNEWTAB));
    ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKNEWWINDOW));
    ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW));
    ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_COPYLINKLOCATION));
    // With only one profile exists, we don't add any items to the context menu
    // for opening links in other profiles.
    ASSERT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKINPROFILE));
    ASSERT_FALSE(menu->IsItemInRangePresent(IDC_OPEN_LINK_IN_PROFILE_FIRST,
                                            IDC_OPEN_LINK_IN_PROFILE_LAST));
  }

  // Create one additional profile, but do not yet open windows in it. This
  // profile is not yet active.
  Profile* profile = CreateSecondaryProfile(1);
  const ProfileAttributesEntry* entry =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(profile->GetPath());
  ASSERT_FALSE(ProfileMetrics::IsProfileActive(entry));

  {
    std::unique_ptr<TestRenderViewContextMenu> menu(
        CreateContextMenuMediaTypeNone(GURL("http://www.google.com/"),
                                       GURL("http://www.google.com/")));

    ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKNEWTAB));
    ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKNEWWINDOW));
    ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW));
    ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_COPYLINKLOCATION));
    // With the second profile not yet open and thus not active, an inline entry
    // to open the link with the secondary profile is not displayed.
    ASSERT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKINPROFILE));
    ASSERT_FALSE(menu->IsItemPresent(IDC_OPEN_LINK_IN_PROFILE_FIRST));
  }

  // Open new window for the additional profile. This profile becomes active.
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  profiles::FindOrCreateNewWindowForProfile(
      profile, chrome::startup::IsProcessStartup::kNo,
      chrome::startup::IsFirstRun::kNo, false);

  // ProfileManager will switch active profile upon observing
  // BrowserListObserver::OnBrowserSetLastActive(). Wait until the event
  // is observed if the active profile has not switched to `profile` yet.
  bool wait_for_set_last_active_observed =
      ProfileManager::GetLastUsedProfileIfLoaded() != profile;
  ui_test_utils::WaitForBrowserSetLastActive(browser_created_observer.Wait(),
                                             wait_for_set_last_active_observed);

  // On Lacros SessionStartupPref::ShouldRestoreLastSession() returns true for
  // the new profile. The session is then restored before the browser is shown
  // and the profile set to active. If the session is restoring, then wait for
  // it to finish so the profile can be active.
  if (SessionRestore::IsRestoring(profile)) {
    base::test::RepeatingTestFuture<Profile*, int> future;
    auto subscription =
        SessionRestore::RegisterOnSessionRestoredCallback(future.GetCallback());
    ASSERT_TRUE(future.Wait()) << "Could not restore the session";
  }
  ASSERT_TRUE(ProfileMetrics::IsProfileActive(entry));

  {
    std::unique_ptr<TestRenderViewContextMenu> menu(
        CreateContextMenuMediaTypeNone(GURL("http://www.google.com/"),
                                       GURL("http://www.google.com/")));

    ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKNEWTAB));
    ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKNEWWINDOW));
    ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW));
    ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_COPYLINKLOCATION));
    // With the second profile open, an inline entry to open the link with the
    // secondary profile is displayed.
    ASSERT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKINPROFILE));
    ASSERT_TRUE(menu->IsItemPresent(IDC_OPEN_LINK_IN_PROFILE_FIRST));
  }

  // Close all windows for the additional profile. The profile is still active.
  profiles::CloseProfileWindows(profile);

  {
    std::unique_ptr<TestRenderViewContextMenu> menu(
        CreateContextMenuMediaTypeNone(GURL("http://www.google.com/"),
                                       GURL("http://www.google.com/")));

    ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKNEWTAB));
    ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKNEWWINDOW));
    ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW));
    ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_COPYLINKLOCATION));
    // With the second profile closed but active, an inline entry to open the
    // link with the secondary profile is displayed.
    ASSERT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKINPROFILE));
    ASSERT_TRUE(menu->IsItemPresent(IDC_OPEN_LINK_IN_PROFILE_FIRST));
  }

  CreateSecondaryProfile(2);

  {
    std::unique_ptr<TestRenderViewContextMenu> menu(
        CreateContextMenuMediaTypeNone(GURL("http://www.google.com/"),
                                       GURL("http://www.google.com/")));

    ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKNEWTAB));
    ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKNEWWINDOW));
    ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW));
    ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_COPYLINKLOCATION));
    // With at least two secondary profiles, they are displayed in a submenu.
    std::optional<std::pair<ui::MenuModel*, size_t>> model_and_index =
        menu->GetMenuModelAndItemIndex(IDC_OPEN_LINK_IN_PROFILE_FIRST);
    ASSERT_TRUE(model_and_index);
    ui::MenuModel* model = model_and_index->first;
    ASSERT_EQ(2u, model->GetItemCount());
    ASSERT_FALSE(menu->IsItemInRangePresent(IDC_OPEN_LINK_IN_PROFILE_FIRST,
                                            IDC_OPEN_LINK_IN_PROFILE_LAST));
  }
}

// Flaky on Linux. https://crbug.com/40916369.
#if BUILDFLAG(IS_LINUX)
#define MAYBE_OpenLinkInProfile DISABLED_OpenLinkInProfile
#else
#define MAYBE_OpenLinkInProfile OpenLinkInProfile
#endif
IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest, MAYBE_OpenLinkInProfile) {
  signin_util::ScopedForceSigninSetterForTesting force_signin_setter(true);
  // Create |num_profiles| extra profiles for testing.
  const int num_profiles = 8;
  // The following are the profile numbers that are omitted and need signin.
  // These profiles are not added to the menu. Omitted profiles refers to
  // supervised profiles in the process of creation.
  std::vector<int> profiles_omit;
  profiles_omit.push_back(4);

  std::vector<int> profiles_signin_required;
  profiles_signin_required.push_back(1);
  profiles_signin_required.push_back(3);
  profiles_signin_required.push_back(6);

  // Avoid showing What's New.
  PrefService* pref_service = g_browser_process->local_state();
  pref_service->SetInteger(prefs::kLastWhatsNewVersion,
                           version_info::GetMajorVersionNumberAsInt());

  // Create the profiles.
  ProfileAttributesStorage& storage =
      g_browser_process->profile_manager()->GetProfileAttributesStorage();
  std::vector<Profile*> profiles_in_menu;
  for (int i = 0; i < num_profiles; ++i) {
    Profile* profile = CreateSecondaryProfile(i);
    ProfileAttributesEntry* entry =
        storage.GetProfileAttributesWithPath(profile->GetPath());
    ASSERT_NE(entry, nullptr);
    entry->LockForceSigninProfile(false);
    // Open a browser window for the profile if and only if the profile is not
    // omitted nor needing signin.
    if (std::binary_search(profiles_omit.begin(), profiles_omit.end(), i)) {
      entry->SetIsEphemeral(true);
      entry->SetIsOmitted(true);
    } else if (std::binary_search(profiles_signin_required.begin(),
                                  profiles_signin_required.end(), i)) {
      entry->LockForceSigninProfile(true);
    } else {
      // In order for the profile to be counted as active, it needs to have a
      // created browser window. The profile isn't marked active until the
      // browser is actually open, which we need.
      ui_test_utils::BrowserCreatedObserver browser_created_observer;
      profiles::FindOrCreateNewWindowForProfile(
          profile, chrome::startup::IsProcessStartup::kNo,
          chrome::startup::IsFirstRun::kNo, false);
      browser_created_observer.Wait();
      profiles_in_menu.push_back(profile);
    }
  }

  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url(embedded_test_server()->GetURL("/"));

  std::unique_ptr<TestRenderViewContextMenu> menu(
      CreateContextMenuMediaTypeNone(url, url));

  // Verify that the size of the menu is correct.
  std::optional<std::pair<ui::MenuModel*, size_t>> model_and_index =
      menu->GetMenuModelAndItemIndex(IDC_OPEN_LINK_IN_PROFILE_FIRST);
  ASSERT_TRUE(model_and_index);
  ui::MenuModel* model = model_and_index->first;
  ASSERT_EQ(profiles_in_menu.size(), model->GetItemCount());

  // Open the menu items. They should match their corresponding profiles in
  // |profiles_in_menu|.
  for (Profile* profile : profiles_in_menu) {
    ui_test_utils::AllBrowserTabAddedWaiter add_tab;
    int command_id = menu->GetCommandIDByProfilePath(profile->GetPath());
    ASSERT_NE(-1, command_id);
    menu->ExecuteCommand(command_id, 0);

    content::WebContents* tab = add_tab.Wait();
    content::WaitForLoadStop(tab);

    // Verify that it's the correct tab and profile.
    EXPECT_EQ(url, tab->GetLastCommittedURL());
    EXPECT_EQ(profile, Profile::FromBrowserContext(tab->GetBrowserContext()));
  }
}

// Verify that "Open Link as <profile>" doesn't send referrer URL.
IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest, OpenProfileNoneReferrer) {
  signin_util::ScopedForceSigninSetterForTesting force_signin_setter(true);

  // Create the profile.
  ProfileAttributesStorage& storage =
      g_browser_process->profile_manager()->GetProfileAttributesStorage();
  Profile* profile = CreateSecondaryProfile(1);
  ProfileAttributesEntry* entry =
      storage.GetProfileAttributesWithPath(profile->GetPath());
  ASSERT_NE(entry, nullptr);
  entry->LockForceSigninProfile(false);
  profiles::FindOrCreateNewWindowForProfile(
      profile, chrome::startup::IsProcessStartup::kNo,
      chrome::startup::IsFirstRun::kNo, false);

  ASSERT_TRUE(embedded_test_server()->Start());

  GURL echoheader(embedded_test_server()->GetURL("/echoheader?Referer"));
  // Go to a |page| with a link to echoheader URL.
  GURL page("data:text/html,<a href='" + echoheader.spec() + "'>link</a>");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), page));

  // Set up referrer URL.
  const GURL kReferrer("http://foo.com/test");
  content::ContextMenuParams params;
  params.page_url = kReferrer;
  params.link_url = echoheader;
  params.unfiltered_link_url = echoheader;
  params.link_url = echoheader;
  params.src_url = echoheader;

  auto menu = CreateContextMenuFromParams(params);

  // Verify that the Open in Profile option is shown.
  std::optional<std::pair<ui::MenuModel*, size_t>> model_and_index =
      menu->GetMenuModelAndItemIndex(IDC_OPEN_LINK_IN_PROFILE_FIRST);
  ASSERT_TRUE(model_and_index);

  ui_test_utils::AllBrowserTabAddedWaiter add_tab;
  int command_id = menu->GetCommandIDByProfilePath(profile->GetPath());
  ASSERT_NE(-1, command_id);
  menu->ExecuteCommand(command_id, 0);

  content::WebContents* tab = add_tab.Wait();
  content::WaitForLoadStop(tab);

  // Verify that it's the correct tab and profile.
  EXPECT_EQ(profile, Profile::FromBrowserContext(tab->GetBrowserContext()));
  ASSERT_EQ(echoheader, tab->GetLastCommittedURL());

  // Verify that the header text echoed on the page doesn't reveal `kReferrer`.
  ASSERT_EQ("None", content::EvalJs(tab, "window.document.body.textContent;"));

  // Verify that the javascript referrer is empty.
  ASSERT_EQ("", content::EvalJs(tab, "window.document.referrer;"));
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(ENABLE_LENS_DESKTOP_GOOGLE_BRANDED_FEATURES)
// The Lens Overlay is a new Lens feature that replaces those used in
// LensBrowserBaseTest. However, enterprise users can turn off the Lens Overlay
// feature, so this test suite is needed in addition to LensBrowserBaseTest.
class LensBrowserBaseTest : public InProcessBrowserTest {
 protected:
  void SetUp() override {
    ASSERT_TRUE(embedded_test_server()->Start());
    feature_list_.InitAndDisableFeature(lens::features::kLensOverlay);
    InProcessBrowserTest::SetUp();
  }
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    CreateAndSetEventGenerator();
  }

  // Sets the event generator to the current Browser window
  void CreateAndSetEventGenerator() {
    gfx::NativeWindow window = browser()->GetWindow()->GetNativeWindow();
#if defined(USE_AURA)
    // When using aura, we need to get the root window in order to send events
    // properly.
    window = window->GetRootWindow();
#endif
    event_generator_ = std::make_unique<ui::test::EventGenerator>(window);
    // This is needed to send the mouse event to the correct window on Mac. A
    // no-op on other platforms.
    event_generator_->set_target(ui::test::EventGenerator::Target::APPLICATION);
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    // Tests in this suite make use of documents with no significant
    // rendered content, and such documents do not accept input for 500ms
    // unless we allow it.
    command_line->AppendSwitch(blink::switches::kAllowPreCommitInput);
  }

  void SetupAndLoadPage(const std::string& page_path) {
    // Load a simple initial page.
    ASSERT_TRUE(ui_test_utils::NavigateToURL(
        browser(), GURL(embedded_test_server()->GetURL(page_path))));
  }

  void AttemptLensRegionSearch() {
    // |menu_observer_| will cause the search lens for image menu item to be
    // clicked. Sets a callback to simulate dragging a region on the screen once
    // the region search UI has been set up.
    menu_observer_ = std::make_unique<ContextMenuNotificationObserver>(
        IDC_CONTENT_CONTEXT_LENS_REGION_SEARCH, ui::EF_MOUSE_BUTTON,
        base::BindOnce(&LensBrowserBaseTest::SimulateDragAndVerifyOverlayUI,
                       base::Unretained(this)));
    RightClickToOpenContextMenu();
  }

  // This attempts region search on the menu item designated for non-Google
  // DSEs with mouse button event flags.
  void AttemptNonGoogleRegionSearch() {
    // |menu_observer_| will cause the search lens for image menu item to be
    // clicked.
    menu_observer_ = std::make_unique<ContextMenuNotificationObserver>(
        IDC_CONTENT_CONTEXT_WEB_REGION_SEARCH, ui::EF_MOUSE_BUTTON,
        base::BindOnce(&LensBrowserBaseTest::SimulateDragAndVerifyOverlayUI,
                       base::Unretained(this)));
    RightClickToOpenContextMenu();
  }

  GURL GetLensURL() {
    return GURL(std::string(lens::kHomepageURLForLens) + "upload");
  }

  GURL GetNonGoogleRegionSearchURL() {
    static const char kImageSearchURL[] = "/imagesearch";
    return embedded_test_server()->GetURL(kImageSearchURL);
  }

  void RightClickToOpenContextMenu() {
    content::WebContents* tab =
        browser()->GetTabStripModel()->GetActiveWebContents();
    content::SimulateMouseClick(tab, 0, blink::WebMouseEvent::Button::kRight);
  }

  // Simulates a valid drag for Lens region search. Must be called after the UI
  // is set up or else the event will not be properly received by the feature.
  void SimulateDrag() {
    content::WebContents* tab =
        browser()->GetTabStripModel()->GetActiveWebContents();
    gfx::Point center = tab->GetContainerBounds().CenterPoint();
    event_generator_->MoveMouseTo(center);
    event_generator_->DragMouseBy(100, 100);
  }

  void SimulateDragAndVerifyOverlayUI(RenderViewContextMenu* menu) {
    // Verify Lens Region Search Controller was created after using the menu
    // item.
    lens::LensRegionSearchController* const controller =
        lens::LensRegionSearchController::From(browser());
    ASSERT_NE(controller, nullptr);
    ASSERT_TRUE(menu->lens_region_search_controller_started_for_testing());
    ASSERT_TRUE(controller->IsOverlayUIVisibleForTesting());
    SimulateDrag();
    // The UI should be closed after the drag.
    ASSERT_FALSE(controller->IsOverlayUIVisibleForTesting());
  }

  // Asserts that the Lens region search controller overlay UI was not visible.
  void AssertOverlayUIHidden(RenderViewContextMenu* menu) {
    // Verify Lens Region Search Controller was created after using the menu
    // item.
    lens::LensRegionSearchController* const controller =
        lens::LensRegionSearchController::From(browser());
    ASSERT_NE(controller, nullptr);
    ASSERT_TRUE(menu->lens_region_search_controller_started_for_testing());
    ASSERT_FALSE(controller->IsOverlayUIVisibleForTesting());
  }

  void VerifyLensUrl(std::string content, std::string expected_content) {
    // Match strings up to the query.
    std::size_t query_start_pos = content.find("?");
    // Match the query parameters, without the value of start_time.
    EXPECT_THAT(content,
                testing::MatchesRegex(
                    expected_content.substr(0, query_start_pos) +
                    ".*ep=crs&re=dcsp&s=4&st=\\d+&lm=.+&sideimagesearch=1"));
  }

  // Ensures the last request seen by |web_contents| contained encoded image
  // data
  void ExpectThatRequestContainsImageData(content::WebContents* web_contents) {
    auto* last_entry = web_contents->GetController().GetLastCommittedEntry();
    EXPECT_TRUE(last_entry);
    EXPECT_TRUE(last_entry->GetHasPostData());

    std::string post_data = last_entry->GetPageState().ToEncodedData();
    std::string image_bytes = lens::GetImageBytesFromEncodedPostData(post_data);
    EXPECT_FALSE(image_bytes.empty());
  }

  // Sets up a custom test default search engine in order to test image search
  // and region search for non-Google DSEs.
  void SetupNonGoogleSearchEngine() {
    static const char16_t kShortName[] = u"test";
    static const char kRegionSearchPostParams[] =
        "thumb={google:imageThumbnail}";

    TemplateURLService* model =
        TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
    ASSERT_NE(model, nullptr);
    search_test_utils::WaitForTemplateURLServiceToLoad(model);
    ASSERT_TRUE(model->loaded());

    TemplateURLData data;
    data.SetShortName(kShortName);
    data.SetKeyword(data.short_name());
    data.SetURL(GetNonGoogleRegionSearchURL().spec());
    data.image_url = GetNonGoogleRegionSearchURL().spec();
    data.image_url_post_params = kRegionSearchPostParams;

    TemplateURL* template_url = model->Add(std::make_unique<TemplateURL>(data));
    ASSERT_TRUE(template_url);
    model->SetUserSelectedDefaultSearchProvider(template_url);
  }

  void TearDownInProcessBrowserTestFixture() override {
    menu_observer_.reset();
    event_generator_.reset();
  }

 protected:
  base::test::ScopedFeatureList feature_list_;

  void OpenImagePageAndContextMenuForLensImageSearch(
      std::string image_path,
      int event_flags,
      ContextMenuNotificationObserver::MenuShownCallback callback) {
    GURL image_url(embedded_test_server()->GetURL(image_path));
    GURL page("data:text/html,<img src='" + image_url.spec() + "'>");
    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), page));

    menu_observer_ = std::make_unique<ContextMenuNotificationObserver>(
        IDC_CONTENT_CONTEXT_SEARCHLENSFORIMAGE, event_flags,
        std::move(callback));
    content::WebContents* tab =
        browser()->GetTabStripModel()->GetActiveWebContents();
    content::SimulateMouseClickAt(tab, 0, blink::WebMouseEvent::Button::kRight,
                                  gfx::Point(15, 15));
  }

  std::unique_ptr<ui::test::EventGenerator> event_generator_;
  std::unique_ptr<ContextMenuNotificationObserver> menu_observer_;
};

IN_PROC_BROWSER_TEST_F(LensBrowserBaseTest, LensRegionSearch) {
  SetupAndLoadPage("/empty.html");

  // The browser should open a draggable UI for a region search. The result
  // should open in a new tab.
  ui_test_utils::AllBrowserTabAddedWaiter add_tab;

  // Perform the region search.
  AttemptLensRegionSearch();

  // Get the result URL in the new tab and verify.
  content::WebContents* new_tab = add_tab.Wait();
  content::WaitForLoadStop(new_tab);

  std::string new_tab_content = new_tab->GetLastCommittedURL().GetContent();
  std::string expected_content = GetLensURL().GetContent();

  // Match strings up to the query.
  std::size_t query_start_pos = new_tab_content.find("?");
  // Match the query parameters, without the value of start_time.
  EXPECT_THAT(new_tab_content, testing::MatchesRegex(
                                   expected_content.substr(0, query_start_pos) +
                                   ".*ep=crs&re=df&s=4&st=\\d+&lm=.+"));
  ExpectThatRequestContainsImageData(new_tab);
}

IN_PROC_BROWSER_TEST_F(LensBrowserBaseTest, LensRegionSearchNonGoogleDSE) {
  SetupNonGoogleSearchEngine();
  SetupAndLoadPage("/empty.html");

  // The browser should open a draggable UI for a region search. The result
  // should open in a new tab.
  ui_test_utils::AllBrowserTabAddedWaiter add_tab;

  // Perform the region search.
  AttemptNonGoogleRegionSearch();

  // Get the result URL in the new tab and verify.
  content::WebContents* new_tab = add_tab.Wait();
  content::WaitForLoadStop(new_tab);

  std::string new_tab_content = new_tab->GetLastCommittedURL().GetContent();
  std::string expected_content = GetNonGoogleRegionSearchURL().GetContent();

  // Match strings up to the query.
  EXPECT_THAT(new_tab_content, expected_content);
  ExpectThatRequestContainsImageData(new_tab);
}

// Regression test verifying that `ExecRegionSearch()` does not use-after-free
// `this` if showing the region search instructions bubble synchronously
// destroys the context menu (e.g., via an activation change closing its tab).
IN_PROC_BROWSER_TEST_F(LensBrowserBaseTest,
                       LensRegionSearchMenuDestroyedDuringStart) {
  SetupAndLoadPage("/empty.html");
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();

  auto menu = TestRenderViewContextMenu::Create(
      web_contents, web_contents->GetLastCommittedURL());

  bool menu_destroyed = false;
  views::AnyWidgetObserver observer(views::test::AnyWidgetTestPasskey{});
  observer.set_shown_callback(
      base::BindLambdaForTesting([&](views::Widget* widget) {
        if (widget->GetName() == "LensRegionSearchInstructionsView" && menu) {
          menu.reset();
          menu_destroyed = true;
        }
      }));

  menu->ExecuteCommand(IDC_CONTENT_CONTEXT_LENS_REGION_SEARCH,
                       ui::EF_MOUSE_BUTTON);

  EXPECT_TRUE(menu_destroyed);
  EXPECT_EQ(menu, nullptr);
  lens::LensRegionSearchController::From(browser())->Close();
}

// Regression test verifying that neither `ExecRegionSearch()` nor
// `LensRegionSearchController::StartCaptureInternal()` dereferences freed or
// reset state if showing the instructions bubble synchronously destroys the
// context menu and closes the active tab.
IN_PROC_BROWSER_TEST_F(LensBrowserBaseTest,
                       LensRegionSearchActiveTabClosedDuringBubbleShow) {
  SetupAndLoadPage("/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), embedded_test_server()->GetURL("/empty.html"),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  base::WeakPtr<content::WebContents> weak_contents =
      web_contents->GetWeakPtr();

  auto menu = TestRenderViewContextMenu::Create(
      web_contents, web_contents->GetLastCommittedURL());

  bool tab_closed = false;
  views::AnyWidgetObserver observer(views::test::AnyWidgetTestPasskey{});
  observer.set_shown_callback(
      base::BindLambdaForTesting([&](views::Widget* widget) {
        if (widget->GetName() == "LensRegionSearchInstructionsView" && menu) {
          menu.reset();
          browser()->GetTabStripModel()->CloseWebContentsAt(
              browser()->GetTabStripModel()->active_index(),
              TabCloseTypes::CLOSE_NONE);
          tab_closed = true;
        }
      }));

  menu->ExecuteCommand(IDC_CONTENT_CONTEXT_LENS_REGION_SEARCH,
                       ui::EF_MOUSE_BUTTON);

  EXPECT_TRUE(tab_closed);
  EXPECT_EQ(menu, nullptr);
  EXPECT_FALSE(weak_contents);
  EXPECT_EQ(browser()->GetTabStripModel()->count(), 1);
  EXPECT_FALSE(lens::LensRegionSearchController::From(browser())
                   ->IsCaptureModeActiveForTesting());
}

IN_PROC_BROWSER_TEST_F(LensBrowserBaseTest, LensImageSearch) {
  // The browser should open a draggable UI for a region search. The result
  // should open in a new tab.
  ui_test_utils::AllBrowserTabAddedWaiter add_tab;

  OpenImagePageAndContextMenuForLensImageSearch(
      "/google/logo.gif", ui::EF_MOUSE_BUTTON,
      // Callback that will be called after the context menu item is clicked.
      base::NullCallback());

  // Get the result URL in the new tab and verify.
  content::WebContents* new_tab = add_tab.Wait();
  content::WaitForLoadStop(new_tab);

  std::string new_tab_content = new_tab->GetLastCommittedURL().GetContent();
  std::string expected_content = GetLensURL().GetContent();

  // Match strings up to the query.
  std::size_t query_start_pos = new_tab_content.find("?");
  // Match the query parameters, without the value of start_time.
  EXPECT_THAT(new_tab_content, testing::MatchesRegex(
                                   expected_content.substr(0, query_start_pos) +
                                   ".*ep=ccm&re=df&s=4&st=\\d+&lm=.+"));
  ExpectThatRequestContainsImageData(new_tab);
}

class LensOverlayBrowserTest : public LensBrowserBaseTest {
 protected:
  void SetUp() override {
    feature_list_.InitWithFeatures(
        {lens::features::kLensOverlay,
         lens::features::kLensOverlayTextSelectionContextMenuEntrypoint},
        {lens::features::kLensOverlayKeyboardSelection});

    // This does not use LensBrowserBaseTest::SetUp because that
    // function does its own conflicting initialization of a FeatureList.
    InProcessBrowserTest::SetUp();
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();

    // Permits sharing the page screenshot and content by default.
    PrefService* prefs = browser()->GetProfile()->GetPrefs();
    prefs->SetBoolean(lens::prefs::kLensSharingPageScreenshotEnabled, true);
    prefs->SetBoolean(lens::prefs::kLensSharingPageContentEnabled, true);
  }

  void TearDownOnMainThread() override {
    InProcessBrowserTest::TearDownOnMainThread();

    // Disallow sharing the page screenshot by default.
    PrefService* prefs = browser()->GetProfile()->GetPrefs();
    prefs->SetBoolean(lens::prefs::kLensSharingPageScreenshotEnabled, false);
  }

  void OpenContextMenuAndSelectRegionSearchEntrypoint(
      int event_flags,
      ContextMenuNotificationObserver::MenuShownCallback callback) {
    // `menu_observer_` will cause the search lens for image menu item to be
    // clicked.
    menu_observer_ = std::make_unique<ContextMenuNotificationObserver>(
        IDC_CONTENT_CONTEXT_LENS_REGION_SEARCH, event_flags,
        std::move(callback));
    RightClickToOpenContextMenu();
  }

  void OpenContextMenuAndSelectSelectAll(
      int event_flags,
      ContextMenuNotificationObserver::MenuShownCallback callback) {
    // `menu_observer_` will cause the select all menu item to be clicked.
    menu_observer_ = std::make_unique<ContextMenuNotificationObserver>(
        IDC_CONTENT_CONTEXT_SELECTALL, event_flags, std::move(callback));
    RightClickToOpenContextMenu();
  }

  void OpenContextMenuAndSelectSearchWebFor(
      int event_flags,
      ContextMenuNotificationObserver::MenuShownCallback callback) {
    // `menu_observer_` will cause the search web for text menu item to be
    // clicked.
    menu_observer_ = std::make_unique<ContextMenuNotificationObserver>(
        IDC_CONTENT_CONTEXT_SEARCHWEBFOR, event_flags, std::move(callback));
    RightClickToOpenContextMenu();
  }

  // Loads a page with rendered content so that the simulated right click
  // opens a context menu. On some builders, right clicking the initial empty
  // tab never opens the menu and the region search tests time out.
  void LoadPageForContextMenu() {
    ASSERT_TRUE(
        ui_test_utils::NavigateToURL(browser(), GURL("data:text/html,text")));
  }
};

IN_PROC_BROWSER_TEST_F(LensOverlayBrowserTest,
                       RegionSearchContextMenuOpensLensOverlay) {
  ASSERT_NO_FATAL_FAILURE(LoadPageForContextMenu());

  // State should start in off.
  auto* controller = LensOverlayController::From(
      browser()->GetTabStripModel()->GetActiveTab());
  ASSERT_EQ(controller->state(), LensOverlayController::State::kOff);

  OpenContextMenuAndSelectRegionSearchEntrypoint(ui::EF_MOUSE_BUTTON,
                                                 base::NullCallback());

  // Clicking the region search entrypoint should eventually result in overlay
  // state.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return controller->state() == LensOverlayController::State::kOverlay;
  }));
}

IN_PROC_BROWSER_TEST_F(LensOverlayBrowserTest,
                       SearchForTextContextMenuOpensLensOverlay) {
  GURL page("data:text/html,text");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), page));

  // State should start in off.
  auto* controller = LensOverlayController::From(
      browser()->GetTabStripModel()->GetActiveTab());
  ASSERT_EQ(controller->state(), LensOverlayController::State::kOff);

  OpenContextMenuAndSelectSelectAll(
      ui::EF_MOUSE_BUTTON,
      // Callback that will be called after the context menu item is clicked.
      base::BindLambdaForTesting([&](RenderViewContextMenu* menu) {
        OpenContextMenuAndSelectSearchWebFor(ui::EF_MOUSE_BUTTON,
                                             base::NullCallback());
      }));

  auto* panel_controller =
      contextual_tasks::ContextualTasksPanelController::From(browser());
  ASSERT_TRUE(panel_controller);

  // Wait for the side panel to load.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return panel_controller->GetActiveWebContents() != nullptr; }));
  EXPECT_TRUE(
      content::WaitForLoadStop(panel_controller->GetActiveWebContents()));
  ASSERT_EQ(controller->state(), LensOverlayController::State::kOff);
}

IN_PROC_BROWSER_TEST_F(LensOverlayBrowserTest,
                       RegionSearchContextMenuDoesNotOpenRegionSearch) {
  ASSERT_NO_FATAL_FAILURE(LoadPageForContextMenu());

  bool run = false;
  OpenContextMenuAndSelectRegionSearchEntrypoint(
      ui::EF_MOUSE_BUTTON,
      // Callback that will be called after the context menu item is clicked.
      base::BindLambdaForTesting([&](RenderViewContextMenu* menu) {
        // Verify the normal region search flow does not activate
        ASSERT_FALSE(menu->lens_region_search_controller_started_for_testing());
        run = true;
      }));

  // Verify the callback above finished running before finishing the test.
  ASSERT_TRUE(base::test::RunUntil([&]() { return run == true; }));
}

IN_PROC_BROWSER_TEST_F(LensOverlayBrowserTest,
                       RegionSearchContextMenuOpensRegionSearchForKeyboard) {
  ASSERT_NO_FATAL_FAILURE(LoadPageForContextMenu());

  bool run = false;
  // EF_NONE event_type will be treated as a keyboard press.
  OpenContextMenuAndSelectRegionSearchEntrypoint(
      ui::EF_NONE,
      // Callback that will be called after the context menu item is clicked.
      base::BindLambdaForTesting([&](RenderViewContextMenu* menu) {
        // Verify the normal region search flow activates.
        ASSERT_TRUE(menu->lens_region_search_controller_started_for_testing());
        run = true;
      }));

  // Verify the callback above finished running before finishing the test.
  ASSERT_TRUE(base::test::RunUntil([&]() { return run == true; }));
}

IN_PROC_BROWSER_TEST_F(LensOverlayBrowserTest,
                       ImageSearchContextMenuDoesNotOpenImageSearch) {
  bool run = false;
  int starting_tab_index = browser()->GetTabStripModel()->active_index();
  OpenImagePageAndContextMenuForLensImageSearch(
      "/google/logo.gif", ui::EF_MOUSE_BUTTON,
      // Callback that will be called after the context menu item is clicked.
      base::BindLambdaForTesting([&](RenderViewContextMenu* menu) {
        // Verify the normal image search flow does not activate.
        ASSERT_FALSE(menu->lens_region_search_controller_started_for_testing());
        run = true;
      }));

  // Verify the callback above finished running before finishing the test.
  ASSERT_TRUE(base::test::RunUntil([&]() { return run == true; }));
  // Verify that the tab has not been changed.
  ASSERT_EQ(browser()->GetTabStripModel()->active_index(), starting_tab_index);
}

// https://crbug.com/40064516
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_WIN)
#define MAYBE_ImageSearchContextMenuOpensImageSearchForKeyboard \
  DISABLED_ImageSearchContextMenuOpensImageSearchForKeyboard
#else
#define MAYBE_ImageSearchContextMenuOpensImageSearchForKeyboard \
  ImageSearchContextMenuOpensImageSearchForKeyboard
#endif
IN_PROC_BROWSER_TEST_F(
    LensOverlayBrowserTest,
    MAYBE_ImageSearchContextMenuOpensImageSearchForKeyboard) {
  bool run = false;
  int starting_tab_index = browser()->GetTabStripModel()->active_index();
  // EF_NONE event_type will be treated as a keyboard press.
  OpenImagePageAndContextMenuForLensImageSearch(
      "/google/logo.gif", ui::EF_NONE,
      // Callback that will be called after the context menu item is clicked.
      base::BindLambdaForTesting(
          [&](RenderViewContextMenu* menu) { run = true; }));

  // Verify the callback above finished running before finishing the test.
  ASSERT_TRUE(base::test::RunUntil([&]() { return run == true; }));
  // Verify that a new tab opens with Lens results.
  ASSERT_NE(browser()->GetTabStripModel()->active_index(), starting_tab_index);
}

#endif  // BUILDFLAG(ENABLE_LENS_DESKTOP_GOOGLE_BRANDED_FEATURES)

#if BUILDFLAG(ENABLE_PDF)
using PdfExtensionContextMenuBrowserTest = PDFExtensionTestBase;

IN_PROC_BROWSER_TEST_F(PdfExtensionContextMenuBrowserTest, DeveloperItems) {
  GURL page_url = chrome_test_utils::GetTestUrl(
      base::FilePath(FILE_PATH_LITERAL("pdf")),
      base::FilePath(FILE_PATH_LITERAL("test.pdf")));
  content::RenderFrameHost* pdf_extension = LoadPdfGetExtensionHost(page_url);
  ASSERT_TRUE(pdf_extension);

  content::ContextMenuParams params;
  params.page_url = page_url;
  params.frame_url = pdf_extension->GetLastCommittedURL();
  params.is_subframe = true;
  TestRenderViewContextMenu menu(*pdf_extension, params);
  menu.Init();

  EXPECT_TRUE(menu.IsItemPresent(IDC_VIEW_SOURCE));
  EXPECT_TRUE(menu.IsItemPresent(IDC_CONTENT_CONTEXT_VIEWFRAMESOURCE));
  EXPECT_FALSE(menu.IsItemPresent(IDC_CONTENT_CONTEXT_RELOADFRAME));
  EXPECT_TRUE(menu.IsItemPresent(IDC_CONTENT_CONTEXT_INSPECTELEMENT));

  EXPECT_FALSE(menu.IsCommandIdEnabled(IDC_VIEW_SOURCE));
  EXPECT_FALSE(menu.IsCommandIdEnabled(IDC_CONTENT_CONTEXT_VIEWFRAMESOURCE));
  EXPECT_TRUE(menu.IsCommandIdEnabled(IDC_CONTENT_CONTEXT_INSPECTELEMENT));
}

class DevToolsPolicyContextMenuBrowserTest : public ContextMenuBrowserTestBase {
 public:
  DevToolsPolicyContextMenuBrowserTest() = default;

  void SetDevToolsAvailability(
      policy::DeveloperToolsAvailability availability) {
    browser()->GetProfile()->GetPrefs()->SetInteger(
        prefs::kDevToolsAvailability, static_cast<int>(availability));
  }
};

IN_PROC_BROWSER_TEST_F(DevToolsPolicyContextMenuBrowserTest, DevToolsBlocked) {
  SetDevToolsAvailability(policy::DeveloperToolsAvailability::kDisallowed);

  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/empty.html")));

  std::unique_ptr<TestRenderViewContextMenu> menu = CreateContextMenu(
      GURL(), GURL(), u"", blink::mojom::ContextMenuDataMediaType::kNone,
      ui::mojom::MenuSourceType::kTouch);
  ASSERT_TRUE(menu);

  // Inspect should be present and enabled (to show the dialog).
  EXPECT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_INSPECTELEMENT));
  EXPECT_TRUE(menu->IsCommandIdEnabled(IDC_CONTENT_CONTEXT_INSPECTELEMENT));

  // View Source should be present and enabled (to show the dialog).
  EXPECT_TRUE(menu->IsItemPresent(IDC_VIEW_SOURCE));
  EXPECT_TRUE(menu->IsCommandIdEnabled(IDC_VIEW_SOURCE));
}

IN_PROC_BROWSER_TEST_F(DevToolsPolicyContextMenuBrowserTest, DevToolsAllowed) {
  SetDevToolsAvailability(policy::DeveloperToolsAvailability::kAllowed);

  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/empty.html")));

  std::unique_ptr<TestRenderViewContextMenu> menu = CreateContextMenu(
      GURL(), GURL(), u"", blink::mojom::ContextMenuDataMediaType::kNone,
      ui::mojom::MenuSourceType::kTouch);
  ASSERT_TRUE(menu);

  // Inspect should be enabled.
  EXPECT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_INSPECTELEMENT));
  EXPECT_TRUE(menu->IsCommandIdEnabled(IDC_CONTENT_CONTEXT_INSPECTELEMENT));

  // View Source should be enabled.
  EXPECT_TRUE(menu->IsItemPresent(IDC_VIEW_SOURCE));
  EXPECT_TRUE(menu->IsCommandIdEnabled(IDC_VIEW_SOURCE));
}

// Executing View Source while DevTools are blocked for the page shows the
// policy dialog on the page's tab and records the check that blocked.
IN_PROC_BROWSER_TEST_F(DevToolsPolicyContextMenuBrowserTest,
                       ViewSourceRecordsBlockReason) {
  SetDevToolsAvailability(policy::DeveloperToolsAvailability::kDisallowed);

  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/empty.html")));
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();

  std::unique_ptr<TestRenderViewContextMenu> menu = CreateContextMenu(
      GURL(), GURL(), u"", blink::mojom::ContextMenuDataMediaType::kNone,
      ui::mojom::MenuSourceType::kTouch);
  ASSERT_TRUE(menu);

  base::HistogramTester histogram_tester;
  menu->ExecuteCommand(IDC_VIEW_SOURCE, 0);

  // The page's own tab is blocked, so no view-source tab is opened.
  EXPECT_EQ(web_contents,
            browser()->GetTabStripModel()->GetActiveWebContents());
  histogram_tester.ExpectUniqueSample("DevTools.BlockedByPolicy.Reason",
                                      DevToolsBlockReason::kPolicyDisallowed,
                                      1);
}

IN_PROC_BROWSER_TEST_F(PdfPluginContextMenuBrowserTest,
                       FullPagePdfHasPageItems) {
  std::unique_ptr<TestRenderViewContextMenu> menu = SetupAndCreateMenu();
  ASSERT_TRUE(menu);

  // The full page related items such as 'reload' should be there.
  ASSERT_TRUE(menu->IsItemPresent(IDC_RELOAD));
}

IN_PROC_BROWSER_TEST_F(PdfPluginContextMenuBrowserTest,
                       FullPagePdfFullscreenItems) {
  std::unique_ptr<TestRenderViewContextMenu> menu = SetupAndCreateMenu();
  ASSERT_TRUE(menu);

  // Test that the 'Rotate' items exist and are enabled.
  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_ROTATECW));
  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_ROTATECCW));
  ASSERT_TRUE(menu->IsCommandIdEnabled(IDC_CONTENT_CONTEXT_ROTATECW));
  ASSERT_TRUE(menu->IsCommandIdEnabled(IDC_CONTENT_CONTEXT_ROTATECCW));

  // Set to tab fullscreen, and test that 'Rotate' items are disabled.
  FullscreenController* fullscreen_controller =
      ExclusiveAccessManager::From(browser())->fullscreen_controller();
  fullscreen_controller->set_is_tab_fullscreen_for_testing(true);

  ASSERT_FALSE(menu->IsCommandIdEnabled(IDC_CONTENT_CONTEXT_ROTATECW));
  ASSERT_FALSE(menu->IsCommandIdEnabled(IDC_CONTENT_CONTEXT_ROTATECCW));
}

IN_PROC_BROWSER_TEST_F(PdfPluginContextMenuBrowserTest, CopyWithoutText) {
  std::unique_ptr<TestRenderViewContextMenu> menu = SetupAndCreateMenu();
  ASSERT_TRUE(menu);

  // Test that 'Copy' doesn't exist.
  ASSERT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_COPY));
}

IN_PROC_BROWSER_TEST_F(PdfPluginContextMenuBrowserTest, CopyText) {
  std::unique_ptr<TestRenderViewContextMenu> menu =
      SetupAndCreateMenuWithPdfInfo(
          {/*selection_text=*/u"text", /*can_copy=*/true});
  ASSERT_TRUE(menu);

  // Test that 'Copy' exists and it is enabled.
  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_COPY));
  ASSERT_TRUE(menu->IsCommandIdEnabled(IDC_CONTENT_CONTEXT_COPY));
}

IN_PROC_BROWSER_TEST_F(PdfPluginContextMenuBrowserTest,
                       CopyTextWithRestriction) {
  std::unique_ptr<TestRenderViewContextMenu> menu =
      SetupAndCreateMenuWithPdfInfo(
          {/*selection_text=*/u"text", /*can_copy=*/false});
  ASSERT_TRUE(menu);

  // Test that 'Copy' exists and it is disabled.
  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_COPY));
  ASSERT_FALSE(menu->IsCommandIdEnabled(IDC_CONTENT_CONTEXT_COPY));
}

IN_PROC_BROWSER_TEST_F(PdfPluginContextMenuBrowserTest,
                       IframedPdfHasNoPageItems) {
  // Create the manager first, since the following HTML page doesn't wait for
  // the PDF navigation to complete.
  CreateTestMimeHandlerStreamManager(
      browser()->GetTabStripModel()->GetActiveWebContents());

  TestContextMenuOfPdfInsideWebPage(FILE_PATH_LITERAL("test-iframe-pdf.html"));
}

IN_PROC_BROWSER_TEST_F(PdfPluginContextMenuBrowserTest, RotateInFullPagePdf) {
  std::unique_ptr<TestRenderViewContextMenu> menu = SetupAndCreateMenu();
  ASSERT_TRUE(menu);
  content::RenderFrameHost* target_rfh =
      pdf_frame_util::FindPdfChildFrame(extension_frame());

  TestRotate(std::move(menu), target_rfh);
}

IN_PROC_BROWSER_TEST_F(PdfPluginContextMenuBrowserTest, RotateInEmbeddedPdf) {
  // Load a page with a PDF file inside.
  const GURL page_url = embedded_test_server()->GetURL("/pdf/test-iframe.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), page_url));

  WebContents* web_contents = GetActiveWebContents();

  // Wait for the PDF content frame to be created.
  ASSERT_TRUE(GetTestMimeHandlerStreamManager(web_contents)
                  ->WaitUntilPdfLoadedInFirstChild());

  // Get the PDF content frame.
  content::RenderFrameHost* content_frame =
      pdf_extension_test_util::GetOnlyPdfPluginFrame(web_contents);
  ASSERT_TRUE(content_frame);

  // Create a context menu in the PDF content frame.
  content::ContextMenuParams params;
  params.page_url = page_url;
  params.frame_url = content_frame->GetLastCommittedURL();
  params.media_type = blink::mojom::ContextMenuDataMediaType::kPlugin;
  auto menu =
      std::make_unique<TestRenderViewContextMenu>(*content_frame, params);
  menu->Init();

  ASSERT_TRUE(menu);
  content::RenderFrameHost* target_rfh = menu->GetRenderFrameHost();

  TestRotate(std::move(menu), target_rfh);
}

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
namespace {

void WriteExtensionWithPdfAndScopedResource(
    extensions::TestExtensionDir& dir,
    const base::FilePath& test_resources_dir) {
  dir.WriteManifest(R"({
    "name": "PDF Context Menu Isolation Test",
    "version": "1.0",
    "manifest_version": 3,
    "web_accessible_resources": [
      {
        "resources": ["test.pdf"],
        "matches": ["<all_urls>"]
      },
      {
        "resources": ["scoped.txt"],
        "extension_ids": ["*"]
      }
    ]
  })");
  dir.WriteFile(FILE_PATH_LITERAL("scoped.txt"), "ext-only");
  base::ScopedAllowBlockingForTesting allow_blocking;
  std::string pdf_contents;
  ASSERT_TRUE(base::ReadFileToString(
      test_resources_dir.AppendASCII("pdf").AppendASCII("test.pdf"),
      &pdf_contents));
  dir.WriteFile(FILE_PATH_LITERAL("test.pdf"), pdf_contents);
}

}  // namespace

IN_PROC_BROWSER_TEST_F(
    PdfPluginContextMenuBrowserTest,
    ExtensionPdfOpenLinkInExistingSplitTabBlocksPrivateResource) {
  extensions::TestExtensionDir dir;
  WriteExtensionWithPdfAndScopedResource(dir, GetTestResourcesParentDir());

  const extensions::Extension* extension = LoadExtension(dir.UnpackedPath());
  ASSERT_TRUE(extension);

  ASSERT_TRUE(LoadPdf(extension->GetResourceURL("test.pdf")));
  WebContents* pdf_contents = GetActiveWebContents();
  content::RenderFrameHost* content_frame =
      pdf_extension_test_util::GetOnlyPdfPluginFrame(pdf_contents);
  ASSERT_TRUE(content_frame);
  ASSERT_TRUE(content_frame->GetProcess()->IsPdf());

  const GURL partner_url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), partner_url,
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  TabStripModel* const tab_strip_model = browser()->GetTabStripModel();
  ASSERT_EQ(2, tab_strip_model->count());
  tab_strip_model->ActivateTabAt(0);
  tab_strip_model->AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  WebContents* partner_contents = tab_strip_model->GetWebContentsAt(1);
  ASSERT_EQ(partner_url, partner_contents->GetLastCommittedURL());

  const GURL target_url = extension->GetResourceURL("scoped.txt");
  content::ContextMenuParams params;
  params.page_url = pdf_contents->GetLastCommittedURL();
  params.frame_url = content_frame->GetLastCommittedURL();
  params.frame_origin = content_frame->GetLastCommittedOrigin();
  params.link_url = target_url;
  params.unfiltered_link_url = target_url;
  params.media_type = blink::mojom::ContextMenuDataMediaType::kPlugin;
  TestRenderViewContextMenu menu(*content_frame, params);
  menu.Init();

  content::TestNavigationObserver nav_observer(partner_contents);
  menu.ExecuteCommand(IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW, 0);
  nav_observer.Wait();

  EXPECT_FALSE(nav_observer.last_navigation_succeeded());
  EXPECT_EQ(net::ERR_BLOCKED_BY_CLIENT, nav_observer.last_net_error_code());
}

IN_PROC_BROWSER_TEST_F(
    PdfPluginContextMenuBrowserTest,
    ExtensionPdfIframeRemovedWhileMenuOpenBlocksPrivateResource) {
  extensions::TestExtensionDir dir;
  WriteExtensionWithPdfAndScopedResource(dir, GetTestResourcesParentDir());

  const extensions::Extension* extension = LoadExtension(dir.UnpackedPath());
  ASSERT_TRUE(extension);

  net::test_server::EmbeddedTestServer host_server;
  host_server.RegisterRequestHandler(base::BindLambdaForTesting(
      [&](const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        response->set_code(net::HTTP_OK);
        response->set_content_type("text/html");
        response->set_content(base::StringPrintf(
            "<!doctype html><html><body><iframe "
            "src='%s'></iframe></body></html>",
            extension->GetResourceURL("test.pdf").spec().c_str()));
        return response;
      }));
  ASSERT_TRUE(host_server.Start());

  WebContents* web_contents = GetActiveWebContents();
  CreateTestMimeHandlerStreamManager(web_contents);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(),
                                           host_server.GetURL("/host.html")));
  ASSERT_TRUE(GetTestMimeHandlerStreamManager(web_contents)
                  ->WaitUntilPdfLoadedInFirstChild());

  content::RenderFrameHost* content_frame =
      pdf_extension_test_util::GetOnlyPdfPluginFrame(web_contents);
  ASSERT_TRUE(content_frame);
  ASSERT_TRUE(content_frame->GetProcess()->IsPdf());
  ASSERT_EQ(extension->origin().GetTupleOrPrecursorTupleIfOpaque(),
            content_frame->GetLastCommittedOrigin()
                .GetTupleOrPrecursorTupleIfOpaque());
  scoped_refptr<content::SiteInstance> pdf_site_instance =
      content_frame->GetSiteInstance();

  const GURL partner_url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), partner_url,
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  TabStripModel* const tab_strip_model = browser()->GetTabStripModel();
  ASSERT_EQ(2, tab_strip_model->count());
  tab_strip_model->ActivateTabAt(0);
  tab_strip_model->AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  WebContents* partner_contents = tab_strip_model->GetWebContentsAt(1);
  ASSERT_EQ(partner_url, partner_contents->GetLastCommittedURL());

  const GURL target_url = extension->GetResourceURL("scoped.txt");
  content::ContextMenuParams params;
  params.page_url = web_contents->GetLastCommittedURL();
  params.frame_url = content_frame->GetLastCommittedURL();
  params.frame_origin = content_frame->GetLastCommittedOrigin();
  params.link_url = target_url;
  params.unfiltered_link_url = target_url;
  params.is_subframe = true;
  params.media_type = blink::mojom::ContextMenuDataMediaType::kPlugin;
  TestRenderViewContextMenu menu(*content_frame, params);
  menu.Init();

  content::RenderProcessHostWatcher pdf_process_exit(
      content_frame->GetProcess(),
      content::RenderProcessHostWatcher::WATCH_FOR_HOST_DESTRUCTION);
  ASSERT_TRUE(content::ExecJs(web_contents,
                              "document.querySelector('iframe').remove();"));
  pdf_process_exit.Wait();
  EXPECT_FALSE(pdf_site_instance->HasProcess());

  content::TestNavigationObserver nav_observer(partner_contents);
  menu.ExecuteCommand(IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW, 0);
  nav_observer.Wait();

  EXPECT_EQ(target_url, nav_observer.last_navigation_url());
  EXPECT_FALSE(nav_observer.last_navigation_succeeded());
  EXPECT_EQ(net::ERR_BLOCKED_BY_CLIENT, nav_observer.last_net_error_code());
}
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

#endif  // BUILDFLAG(ENABLE_PDF)

class LoadImageRequestObserver : public content::WebContentsObserver {
 public:
  LoadImageRequestObserver(content::WebContents* web_contents,
                           const std::string& path)
      : content::WebContentsObserver(web_contents), path_(path) {}

  void ResourceLoadComplete(
      content::RenderFrameHost* render_frame_host,
      const content::GlobalRequestID& request_id,
      const GURL& original_url,
      const blink::mojom::ResourceLoadInfo& resource_load_info) override {
    if (original_url.GetPath() == path_) {
      ASSERT_TRUE(resource_load_info.raw_body_bytes.is_positive());
      ASSERT_EQ(resource_load_info.mime_type, "image/png");
      run_loop_.Quit();
    }
  }

  void WaitForRequest() { run_loop_.Run(); }

 private:
  std::string path_;
  base::RunLoop run_loop_;
};

class LoadImageBrowserTest : public InProcessBrowserTest {
 protected:
  void SetupAndLoadImagePage(const std::string& page_path,
                             const std::string& image_path) {
    image_path_ = image_path;

    embedded_test_server()->RegisterRequestHandler(base::BindRepeating(
        &LoadImageBrowserTest::HandleRequest, base::Unretained(this)));
    ASSERT_TRUE(embedded_test_server()->Start());

    // Go to a page with an image in it
    GURL page_url(embedded_test_server()->GetURL(page_path));
    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), page_url));
  }

  // Some platforms are flaky due to slower loading interacting with deferred
  // commits.
  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitch(blink::switches::kAllowPreCommitInput);
  }

  void AttemptLoadImage() {
    WebContents* web_contents =
        browser()->GetTabStripModel()->GetActiveWebContents();

    LoadImageRequestObserver request_observer(web_contents, image_path_);

    // Simulate right click and invoke load image command.
    ContextMenuWaiter menu_observer(IDC_CONTENT_CONTEXT_LOAD_IMAGE);
    content::SimulateMouseClickAt(web_contents, 0,
                                  blink::WebMouseEvent::Button::kRight,
                                  gfx::Point(15, 15));
    menu_observer.WaitForMenuOpenAndClose();

    ASSERT_EQ(menu_observer.params().media_type,
              blink::mojom::ContextMenuDataMediaType::kImage);
    ASSERT_EQ(menu_observer.params().src_url.GetPath(), image_path_);
    ASSERT_FALSE(menu_observer.params().has_image_contents);

    request_observer.WaitForRequest();
  }

 private:
  // Returns Not Found on first request for image, pass on to
  // default handler on second, third, etc.
  std::unique_ptr<net::test_server::HttpResponse> HandleRequest(
      const net::test_server::HttpRequest& request) {
    if (request.relative_url != image_path_) {
      return nullptr;
    }

    ++request_attempts_;
    if (request_attempts_ > 1) {
      return nullptr;
    }

    std::unique_ptr<net::test_server::BasicHttpResponse> not_found_response =
        std::make_unique<net::test_server::BasicHttpResponse>();
    not_found_response->set_code(net::HTTP_NOT_FOUND);
    return not_found_response;
  }

  std::string image_path_;
  size_t request_attempts_ = 0u;
};

IN_PROC_BROWSER_TEST_F(LoadImageBrowserTest, LoadImage) {
  SetupAndLoadImagePage("/load_image/image.html", "/load_image/image.png");
  AttemptLoadImage();
}

IN_PROC_BROWSER_TEST_F(LoadImageBrowserTest, LoadImageWithMap) {
  SetupAndLoadImagePage("/load_image/image_with_map.html",
                        "/load_image/image.png");
  AttemptLoadImage();
}

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest, ContextMenuForVideo) {
  std::unique_ptr<TestRenderViewContextMenu> menu = CreateContextMenu(
      GURL("http://www.example.com/"), GURL("http://www.example.com/foo.mp4"),
      u"", blink::mojom::ContextMenuDataMediaType::kVideo,
      ui::mojom::MenuSourceType::kMouse);
  EXPECT_TRUE(menu->IsCommandIdEnabled(IDC_CONTENT_CONTEXT_COPYAVLOCATION));
}

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest,
                       ContextMenuForVideoWithBlobLink) {
  std::unique_ptr<TestRenderViewContextMenu> menu = CreateContextMenu(
      GURL("http://www.example.com/"),
      GURL("blob:http://example.com/00000000-0000-0000-0000-000000000000"), u"",
      blink::mojom::ContextMenuDataMediaType::kVideo,
      ui::mojom::MenuSourceType::kMouse);
  EXPECT_FALSE(menu->IsCommandIdEnabled(IDC_CONTENT_CONTEXT_COPYAVLOCATION));
}

IN_PROC_BROWSER_TEST_P(ContextMenuBrowserTestMenuSimplification,
                       ContextMenuForVideoWithReadableFrame) {
  content::ContextMenuParams params;
  params.media_type = blink::mojom::ContextMenuDataMediaType::kVideo;
  params.media_flags |= blink::ContextMenuData::kMediaHasReadableVideoFrame;

  auto menu = CreateContextMenuFromParams(params);

  EXPECT_TRUE(IsItemPresent(menu.get(), IDC_CONTENT_CONTEXT_SAVEVIDEOFRAMEAS));
  EXPECT_TRUE(menu->IsCommandIdEnabled(IDC_CONTENT_CONTEXT_SAVEVIDEOFRAMEAS));
  EXPECT_TRUE(IsItemPresent(menu.get(), IDC_CONTENT_CONTEXT_COPYVIDEOFRAME));
  EXPECT_TRUE(menu->IsCommandIdEnabled(IDC_CONTENT_CONTEXT_COPYVIDEOFRAME));
  EXPECT_TRUE(
      IsItemPresent(menu.get(), IDC_CONTENT_CONTEXT_SEARCHLENSFORVIDEOFRAME));
  EXPECT_TRUE(
      menu->IsCommandIdEnabled(IDC_CONTENT_CONTEXT_SEARCHLENSFORVIDEOFRAME));
}

IN_PROC_BROWSER_TEST_P(ContextMenuBrowserTestMenuSimplification,
                       ContextMenuForVideoWithoutReadableFrame) {
  content::ContextMenuParams params;
  params.media_type = blink::mojom::ContextMenuDataMediaType::kVideo;

  auto menu = CreateContextMenuFromParams(params);

  EXPECT_TRUE(IsItemPresent(menu.get(), IDC_CONTENT_CONTEXT_SAVEVIDEOFRAMEAS));
  EXPECT_FALSE(menu->IsCommandIdEnabled(IDC_CONTENT_CONTEXT_SAVEVIDEOFRAMEAS));
  EXPECT_TRUE(IsItemPresent(menu.get(), IDC_CONTENT_CONTEXT_COPYVIDEOFRAME));
  EXPECT_FALSE(menu->IsCommandIdEnabled(IDC_CONTENT_CONTEXT_COPYVIDEOFRAME));
  EXPECT_TRUE(
      IsItemPresent(menu.get(), IDC_CONTENT_CONTEXT_SEARCHLENSFORVIDEOFRAME));
  EXPECT_FALSE(
      menu->IsCommandIdEnabled(IDC_CONTENT_CONTEXT_SEARCHLENSFORVIDEOFRAME));
}

IN_PROC_BROWSER_TEST_P(ContextMenuBrowserTestMenuSimplification,
                       ContextMenuForEncryptedVideo) {
  content::ContextMenuParams params;
  params.media_type = blink::mojom::ContextMenuDataMediaType::kVideo;
  params.media_flags |= blink::ContextMenuData::kMediaEncrypted;

  auto menu = CreateContextMenuFromParams(params);

  EXPECT_TRUE(IsItemPresent(menu.get(), IDC_CONTENT_CONTEXT_COPYVIDEOFRAME));
  EXPECT_FALSE(menu->IsCommandIdEnabled(IDC_CONTENT_CONTEXT_COPYVIDEOFRAME));
}

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest,
                       ContextMenuForVideoNotInPictureInPicture) {
  content::ContextMenuParams params;
  params.media_type = blink::mojom::ContextMenuDataMediaType::kVideo;
  params.media_flags |= blink::ContextMenuData::kMediaCanPictureInPicture;

  auto menu = CreateContextMenuFromParams(params);

  EXPECT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_PICTUREINPICTURE));
  EXPECT_FALSE(menu->IsItemChecked(IDC_CONTENT_CONTEXT_PICTUREINPICTURE));
}

IN_PROC_BROWSER_TEST_P(ContextMenuBrowserTestMenuSimplification,
                       ContextMenuForVideoInPictureInPicture) {
  content::ContextMenuParams params;
  params.media_type = blink::mojom::ContextMenuDataMediaType::kVideo;
  params.media_flags |= blink::ContextMenuData::kMediaCanPictureInPicture;
  params.media_flags |= blink::ContextMenuData::kMediaPictureInPicture;

  auto menu = CreateContextMenuFromParams(params);

  EXPECT_TRUE(IsItemPresent(menu.get(), IDC_CONTENT_CONTEXT_PICTUREINPICTURE));
  EXPECT_TRUE(IsItemChecked(menu.get(), IDC_CONTENT_CONTEXT_PICTUREINPICTURE));
}

IN_PROC_BROWSER_TEST_P(ContextMenuBrowserTestMenuSimplification,
                       OpenInReadingMode) {
  // Open in reading mode is an option when non-editable text is selected.
  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuForTextInWebContents(u"selection text");
  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPEN_IN_READING_MODE));

  // Open in reading mode is an option for editables menus when menu
  // simplification is disabled.
  content::ContextMenuParams params;
  params.is_editable = true;
  menu =
      std::make_unique<TestRenderViewContextMenu>(*browser()
                                                       ->GetTabStripModel()
                                                       ->GetActiveWebContents()
                                                       ->GetPrimaryMainFrame(),
                                                  params);
  menu->Init();
  if (GetParam()) {
    ASSERT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPEN_IN_READING_MODE));
  } else {
    ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPEN_IN_READING_MODE));
  }
  // Open in reading mode is NOT an option for links.
  menu = CreateContextMenuMediaTypeNone(GURL("http://www.google.com/"),
                                        GURL("http://www.google.com/"));
  ASSERT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPEN_IN_READING_MODE));

  // Open in reading mode is NOT an option for <image>.
  menu = CreateContextMenuMediaTypeImage(GURL("http://url.com/image.png"));
  ASSERT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPEN_IN_READING_MODE));

  // Open in reading mode is NOT an option for <video>.
  menu = CreateContextMenu(GURL("http://www.example.com/"),
                           GURL("http://www.example.com/foo.mp4"), u"",
                           blink::mojom::ContextMenuDataMediaType::kVideo,
                           ui::mojom::MenuSourceType::kMouse);
  ASSERT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPEN_IN_READING_MODE));

  // Open in reading mode is NOT an option for <canvas>.
  params = content::ContextMenuParams();
  params.media_type = blink::mojom::ContextMenuDataMediaType::kCanvas;
  menu = CreateContextMenuFromParams(params);
  ASSERT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPEN_IN_READING_MODE));
}

// This test checks that we don't crash when creating a context menu for a
// WebContents with no Browser.
IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest, BrowserlessWebContentsCrash) {
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(browser()->GetProfile()));
  CreateContextMenuInWebContents(web_contents.get(),
                                 GURL("http://www.google.com/"),
                                 GURL("http://www.google.com/"), u"Google",
                                 blink::mojom::ContextMenuDataMediaType::kNone,
                                 ui::mojom::MenuSourceType::kMouse);
}

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest, GifImageShare) {
  OpenImagePageAndContextMenu("/google/logo.gif");
  RequestImageAndVerifyResponse(
      gfx::Size(2048, 2048), chrome::mojom::ImageFormat::ORIGINAL,
      gfx::Size(276, 110), gfx::Size(276, 110), "image/gif");
}

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest, GifImageDownscaleToJpeg) {
  OpenImagePageAndContextMenu("/google/logo.gif");
  RequestImageAndVerifyResponse(
      gfx::Size(100, 100), chrome::mojom::ImageFormat::ORIGINAL,
      gfx::Size(276, 110), gfx::Size(100, /* 100 / 480 * 320 =  */ 39),
      "image/jpeg");
}

// TODO(crbug.com/40273673): Enable the test.
#if BUILDFLAG(IS_MAC)
#define MAYBE_RequestPngForGifImage DISABLED_RequestPngForGifImage
#else
#define MAYBE_RequestPngForGifImage RequestPngForGifImage
#endif
IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest, MAYBE_RequestPngForGifImage) {
  OpenImagePageAndContextMenu("/google/logo.gif");
  RequestImageAndVerifyResponse(
      gfx::Size(2048, 2048), chrome::mojom::ImageFormat::PNG,
      gfx::Size(276, 110), gfx::Size(276, 110), "image/png");
}

// TODO(crbug.com/40273673): Enable the test.
#if BUILDFLAG(IS_MAC)
#define MAYBE_PngImageDownscaleToPng DISABLED_PngImageDownscaleToPng
#else
#define MAYBE_PngImageDownscaleToPng PngImageDownscaleToPng
#endif
IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest, MAYBE_PngImageDownscaleToPng) {
  OpenImagePageAndContextMenu("/image_search/valid.png");
  RequestImageAndVerifyResponse(
      gfx::Size(100, 100), chrome::mojom::ImageFormat::PNG, gfx::Size(200, 100),
      gfx::Size(100, 50), "image/png");
}

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest, PngImageOriginalDownscaleToPng) {
  OpenImagePageAndContextMenu("/image_search/valid.png");
  RequestImageAndVerifyResponse(
      gfx::Size(100, 100), chrome::mojom::ImageFormat::ORIGINAL,
      gfx::Size(200, 100), gfx::Size(100, 50), "image/png");
}

// TODO(crbug.com/40273673): Enable the test.
#if BUILDFLAG(IS_MAC)
#define MAYBE_JpgImageDownscaleToJpg DISABLED_JpgImageDownscaleToJpg
#else
#define MAYBE_JpgImageDownscaleToJpg JpgImageDownscaleToJpg
#endif
IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest, MAYBE_JpgImageDownscaleToJpg) {
  OpenImagePageAndContextMenu("/android/watch.jpg");
  RequestImageAndVerifyResponse(
      gfx::Size(100, 100), chrome::mojom::ImageFormat::ORIGINAL,
      gfx::Size(480, 320), gfx::Size(100, /* 100 / 480 * 320 =  */ 66),
      "image/jpeg");
}

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest, JpgImageDownscaleToWebp) {
  OpenImagePageAndContextMenu("/android/watch.jpg");
  RequestImageAndVerifyResponse(
      gfx::Size(100, 100), chrome::mojom::ImageFormat::WEBP,
      gfx::Size(480, 320), gfx::Size(100, /* 100 / 480 * 320 =  */ 66),
      "image/webp");
}

// TODO(crbug.com/40273673): Enable the test.
#if BUILDFLAG(IS_MAC)
#define MAYBE_PngImageDownscaleToWebp DISABLED_PngImageDownscaleToWebp
#else
#define MAYBE_PngImageDownscaleToWebp PngImageDownscaleToWebp
#endif
IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest, MAYBE_PngImageDownscaleToWebp) {
  OpenImagePageAndContextMenu("/image_search/valid.png");
  RequestImageAndVerifyResponse(
      gfx::Size(100, 100), chrome::mojom::ImageFormat::WEBP,
      gfx::Size(200, 100), gfx::Size(100, 50), "image/webp");
}

// TODO(crbug.com/40273673): Enable the test.
#if BUILDFLAG(IS_MAC)
#define MAYBE_GifImageDownscaleToWebp DISABLED_GifImageDownscaleToWebp
#else
#define MAYBE_GifImageDownscaleToWebp GifImageDownscaleToWebp
#endif
IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest, MAYBE_GifImageDownscaleToWebp) {
  OpenImagePageAndContextMenu("/google/logo.gif");
  RequestImageAndVerifyResponse(
      gfx::Size(100, 100), chrome::mojom::ImageFormat::WEBP,
      gfx::Size(276, 110), gfx::Size(100, /* 100 / 275 * 110 =  */ 39),
      "image/webp");
}

// TODO(crbug.com/40273673): Enable the test.
#if BUILDFLAG(IS_MAC)
#define MAYBE_WebpImageDownscaleToWebp DISABLED_WebpImageDownscaleToWebp
#else
#define MAYBE_WebpImageDownscaleToWebp WebpImageDownscaleToWebp
#endif
IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest, MAYBE_WebpImageDownscaleToWebp) {
  OpenImagePageAndContextMenu("/banners/webp-icon.webp");
  RequestImageAndVerifyResponse(
      gfx::Size(100, 100), chrome::mojom::ImageFormat::WEBP,
      gfx::Size(192, 192), gfx::Size(100, 100), "image/webp");
}

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest,
                       CopyLinkToTextDisabledWithScrollToTextPolicyDisabled) {
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      prefs::kScrollToTextFragmentEnabled, false);

  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuForTextInWebContents(u"selection text");

  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_COPY));
  EXPECT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_COPYLINKTOTEXT));
}

// Ensure that the context menu can tolerate changes to session history that
// happen between menu initialization and command execution.
IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest, BackAfterBackEntryRemoved) {
  ASSERT_TRUE(embedded_test_server()->Start());

  WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  content::NavigationController& controller = web_contents->GetController();

  GURL url(embedded_test_server()->GetURL("/title1.html"));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  // At the time the context menu is created, it is possible to navigate back,
  // so the back menu item is enabled. While the context menu is open, we
  // navigate back to the first entry. This will make it so that there is no
  // back entry to navigate to when clicking the back menu item.
  base::OnceClosure nav_to_first_entry = base::BindLambdaForTesting([&]() {
    content::TestNavigationObserver back_nav_observer(web_contents);
    EXPECT_TRUE(controller.CanGoBack());
    controller.GoBack();
    back_nav_observer.Wait();
    EXPECT_FALSE(controller.CanGoBack());
  });

  ContextMenuWaiter menu_observer(IDC_BACK, std::move(nav_to_first_entry));
  content::SimulateMouseClickAt(web_contents, 0,
                                blink::WebMouseEvent::Button::kRight,
                                gfx::Point(15, 15));
  menu_observer.WaitForMenuOpenAndClose();
}

#if defined(USE_AURA)
// Proves that, after opening a RenderViewContextMenu on a page,
// the page can switch the active tab while the menu remains open.
// This detaches the originating tab's Aura window from the browser window
// before a menu command runs. We also verify in this case, that
// WebContentsViewAura::GetTopLevelNativeWindow() still resolves to the
// browser window.
IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest,
                       GetTopLevelNativeWindowWhenTabDetachedBehindMenu) {
  ASSERT_TRUE(embedded_test_server()->Start());
  WebContents* tab1_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title1.html")));
  gfx::NativeWindow browser_window = browser()->GetWindow()->GetNativeWindow();
  ASSERT_TRUE(browser_window->Contains(tab1_contents->GetNativeView()));

  base::OnceClosure switch_tabs = base::BindLambdaForTesting([&]() {
    EXPECT_TRUE(content::ExecJs(tab1_contents, "window.open('about:blank');"));
    ASSERT_EQ(browser()->GetTabStripModel()->count(), 2);
    // After opening a new page, the web contents is no longer
    // parented to the browser window.
    EXPECT_FALSE(browser_window->Contains(tab1_contents->GetNativeView()));
    EXPECT_EQ(tab1_contents->GetNativeView()->GetToplevelWindow(),
              tab1_contents->GetNativeView());
    EXPECT_EQ(tab1_contents->GetTopLevelNativeWindow(), browser_window);
  });

  ContextMenuWaiter menu_observer(IDC_RELOAD, std::move(switch_tabs));
  content::SimulateMouseClickAt(tab1_contents, 0,
                                blink::WebMouseEvent::Button::kRight,
                                gfx::Point(15, 15));
  menu_observer.WaitForMenuOpenAndClose();
}
#endif  // defined(USE_AURA)

class SubframeContextMenuBrowserTest : public ContextMenuBrowserTest {
 public:
  void RunSubframeInitiatorTestForCommand(int command_id) {
    // If a frame on example.com opens a subframe with a different opaque
    // origin, the subframe origin should be passed through to a context menu on
    // that initiator, so:
    // 1. A request back to example.com from the subframe should be cross-origin
    //    (which is what this test checks), and
    // 2. The context menu on the subframe should have the initiator as an
    // opaque
    //    origin whose precursor origin is example.com (not tested here)
    using BasicHttpResponse = net::test_server::BasicHttpResponse;
    using HttpRequest = net::test_server::HttpRequest;
    using HttpResponse = net::test_server::HttpResponse;
    HttpRequest::HeaderMap logged_headers;

    base::RunLoop danger_request_wait_loop;
    embedded_test_server()->RegisterRequestHandler(base::BindLambdaForTesting(
        [&](const HttpRequest& req) -> std::unique_ptr<HttpResponse> {
          if (req.relative_url == "/danger") {
            logged_headers = req.headers;
            danger_request_wait_loop.Quit();
            return nullptr;
          } else if (req.relative_url == "/main") {
            auto response = std::make_unique<BasicHttpResponse>();
            response->set_code(net::HTTP_OK);
            response->set_content_type("text/html");
            response->set_content(BuildCrossOriginChildFrameHTML(
                embedded_test_server()->GetURL("/danger")));
            return response;
          } else {
            return nullptr;
          }
        }));

    auto handle = embedded_test_server()->StartAndReturnHandle();
    ASSERT_TRUE(handle);

    WebContents* web_contents =
        browser()->GetTabStripModel()->GetActiveWebContents();
    GURL url(embedded_test_server()->GetURL("/main"));
    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

    content::RenderFrameHost* main_frame =
        ConvertToRenderFrameHost(web_contents);
    content::RenderFrameHost* child_frame = ChildFrameAt(main_frame, 0);

    EXPECT_FALSE(main_frame->GetLastCommittedOrigin().IsSameOriginWith(
        child_frame->GetLastCommittedOrigin()));

    ContextMenuWaiter menu_observer(command_id);
    content::SimulateMouseClickAt(web_contents, 0,
                                  blink::WebMouseEvent::Button::kRight,
                                  gfx::Point(15, 15));
    menu_observer.WaitForMenuOpenAndClose();

    // Wait for the request to "/danger" to be issued by the context menu click
    // and handled by the EmbeddedTestServer, which logs the request headers as
    // a side effect. Since that request is issued by a click on a link in a
    // cross-origin iframe but is back to the same origin as "/main" was served
    // from, it should be marked as cross-origin.
    danger_request_wait_loop.Run();
    EXPECT_EQ(logged_headers.at("sec-fetch-site"), "cross-site");
  }

 private:
  // Given a URL, produces an HTML document which contains a cross-origin child
  // iframe which contains a link to that URL. Both the cross-origin child
  // iframe and the link inside that iframe fill the entire size of the parent
  // frame so they are easy to target with clicks.
  std::string BuildCrossOriginChildFrameHTML(const GURL& link) {
    constexpr char kMainFrameSource[] = R"(
      <html>
        <!-- This document looks like:
          -
          - outer frame (origin localhost:whatever)
          -   inner frame (opaque origin, base origin localhost:whatever)
          -     link to "/danger"
          -
          - where the inner frame fills 100% of the outer frame, and the link
          - fills 100% of the inner frame.
          -->
        <head>
          <title>subframe opaque origin propagation test</title>
          <style>
            /* have the iframe fill the entire parent frame with no margin, to
             * make it easier to hit with click events. */
            body { margin: 0; }
            iframe { display: block; height: 100%; width: 100%; border: 0; }
          </style>
        </head>
        <body>
        </body>
        <script>
          const frame = document.createElement("iframe");
          // construct a subframe containing a link which fills 100% of the
          // viewport, to make it easier to hit with a generated click in the
          // test.
          frame.src = "data:text/html;base64,$1";
          document.body.appendChild(frame);
        </script>
      </html>
  )";

    constexpr char kCrossOriginChildFrameSource[] = R"(
    <html>
      <head>
        <style>
          html { height: 100%; width: 100%; }
          body { height: 100%; width: 100%; }
          a { display: block; height: 100%; width: 100%; }
        </style>
      </head>
      <body>
        <a href="$1">danger!</a>
      </body>
    </html>
  )";

    std::string encoded_payload =
        base::Base64Encode(base::ReplaceStringPlaceholders(
            kCrossOriginChildFrameSource, {link.spec()}, nullptr));
    return base::ReplaceStringPlaceholders(kMainFrameSource, {encoded_payload},
                                           nullptr);
  }
};

IN_PROC_BROWSER_TEST_F(SubframeContextMenuBrowserTest,
                       SubframeNewTabInitiator) {
  RunSubframeInitiatorTestForCommand(IDC_CONTENT_CONTEXT_OPENLINKNEWTAB);
}

IN_PROC_BROWSER_TEST_F(SubframeContextMenuBrowserTest,
                       SubframeNewSplitInitiator) {
  RunSubframeInitiatorTestForCommand(IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW);
}

IN_PROC_BROWSER_TEST_F(SubframeContextMenuBrowserTest,
                       SubframeExistingSplitInitiator) {
  chrome::NewSplitTab(browser(), split_tabs::SplitTabLayout::kSideBySide,
                      split_tabs::SplitTabCreatedSource::kLinkContextMenu);
  browser()->GetTabStripModel()->ActivateTabAt(0);
  RunSubframeInitiatorTestForCommand(IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW);
}

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest, OpenNonStandardLink) {
  std::unique_ptr<TestRenderViewContextMenu> menu1 =
      CreateContextMenuMediaTypeNone(
          /*unfiltered_url=*/GURL("mailto:me@google.com"),
          /*url=*/GURL("mailto:me@google.com"));

  EXPECT_TRUE(menu1->IsItemEnabled(IDC_CONTENT_CONTEXT_OPENLINKNEWTAB));
  EXPECT_TRUE(menu1->IsItemEnabled(IDC_CONTENT_CONTEXT_OPENLINKNEWWINDOW));
  ASSERT_FALSE(menu1->IsItemEnabled(IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW));
  EXPECT_TRUE(menu1->IsItemEnabled(IDC_CONTENT_CONTEXT_OPENLINKOFFTHERECORD));
}

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest,
                       OpenInNewTabOrWindowInvisibleForIWALinks) {
  std::unique_ptr<TestRenderViewContextMenu> menu1 =
      CreateContextMenuMediaTypeNone(
          /*unfiltered_url=*/GURL(
              "isolated-app://"
              "anayaszofsyqapbofoli7ljxoxkp32qkothweire2o6t7xy6taz6oaacai/"),
          /*url=*/GURL(""));

  EXPECT_FALSE(menu1->IsItemEnabled(IDC_CONTENT_CONTEXT_OPENLINKNEWTAB));
  EXPECT_FALSE(menu1->IsItemEnabled(IDC_CONTENT_CONTEXT_OPENLINKNEWWINDOW));
  ASSERT_FALSE(menu1->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW));
  EXPECT_FALSE(menu1->IsItemEnabled(IDC_CONTENT_CONTEXT_OPENLINKOFFTHERECORD));
}

class SendTabToSelfContextMenuBrowserTest : public ContextMenuBrowserTest {
 public:
  SendTabToSelfContextMenuBrowserTest() {
    feature_list_.InitAndEnableFeature(
        send_tab_to_self::kSendTabToSelfEnhancedDesktopUIv2);
  }

  void SetUpInProcessBrowserTestFixture() override {
    ContextMenuBrowserTest::SetUpInProcessBrowserTestFixture();
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(
                base::BindRepeating(&SendTabToSelfContextMenuBrowserTest::
                                        OnWillCreateBrowserContextServices,
                                    base::Unretained(this)));
  }

  void OnWillCreateBrowserContextServices(content::BrowserContext* context) {
    SendTabToSelfSyncServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
          auto service = std::make_unique<
              send_tab_to_self::StubSendTabToSelfSyncService>();
          service->SetEntryPointDisplayReason(
              send_tab_to_self::EntryPointDisplayReason::kOfferFeature);
          return service;
        }));
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  base::CallbackListSubscription create_services_subscription_;
};

// Tests that the Send Tab to Self context menu item is appended for standard
// HTTP/HTTPS pages and links in a full browser test environment when
// `kSendTabToSelfEnhancedDesktopUIv2` is enabled.
IN_PROC_BROWSER_TEST_F(SendTabToSelfContextMenuBrowserTest,
                       SendTabToSelfPageAndLinkPresence) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL test_url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), test_url));

  std::unique_ptr<TestRenderViewContextMenu> page_menu =
      CreateContextMenuMediaTypeNone(GURL(), GURL());
  EXPECT_TRUE(page_menu->IsItemPresent(IDC_SEND_TAB_TO_SELF));

  const GURL link_url = embedded_test_server()->GetURL("/link");
  std::unique_ptr<TestRenderViewContextMenu> link_menu =
      CreateContextMenuMediaTypeNone(link_url, link_url);
  EXPECT_TRUE(link_menu->IsItemPresent(IDC_SEND_TAB_TO_SELF));
}

class SendTabToSelfContextMenuLinkDisabledBrowserTest
    : public ContextMenuBrowserTest {
 public:
  SendTabToSelfContextMenuLinkDisabledBrowserTest() {
    feature_list_.InitAndDisableFeature(
        send_tab_to_self::kSendTabToSelfEnhancedDesktopUIv2);
  }

  void SetUpInProcessBrowserTestFixture() override {
    ContextMenuBrowserTest::SetUpInProcessBrowserTestFixture();
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(base::BindRepeating(
                &SendTabToSelfContextMenuLinkDisabledBrowserTest::
                    OnWillCreateBrowserContextServices,
                base::Unretained(this)));
  }

  void OnWillCreateBrowserContextServices(content::BrowserContext* context) {
    SendTabToSelfSyncServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
          auto service = std::make_unique<
              send_tab_to_self::StubSendTabToSelfSyncService>();
          service->SetEntryPointDisplayReason(
              send_tab_to_self::EntryPointDisplayReason::kOfferFeature);
          return service;
        }));
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  base::CallbackListSubscription create_services_subscription_;
};

// Tests that the Send Tab to Self context menu item is NOT shown when right
// clicking on hyperlinks if `kSendTabToSelfEnhancedDesktopUIv2` is disabled.
IN_PROC_BROWSER_TEST_F(SendTabToSelfContextMenuLinkDisabledBrowserTest,
                       LinkMenuDisabledWhenV2Disabled) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL test_url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), test_url));

  std::unique_ptr<TestRenderViewContextMenu> page_menu =
      CreateContextMenuMediaTypeNone(GURL(), GURL());
  EXPECT_TRUE(page_menu->IsItemPresent(IDC_SEND_TAB_TO_SELF));

  const GURL link_url = embedded_test_server()->GetURL("/link");
  std::unique_ptr<TestRenderViewContextMenu> link_menu =
      CreateContextMenuMediaTypeNone(link_url, link_url);
  EXPECT_FALSE(link_menu->IsItemPresent(IDC_SEND_TAB_TO_SELF));
}

class SendTabToSelfNoTargetDeviceBrowserTest : public ContextMenuBrowserTest {
 public:
  SendTabToSelfNoTargetDeviceBrowserTest() {
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
    feature_list_.InitWithFeatures(
        /*enabled_features=*/{send_tab_to_self::
                                  kSendTabToSelfEnhancedDesktopUIv2},
        /*disabled_features=*/{
            switches::kCrossDeviceSigninFromDesktopFollowup});
#else
    feature_list_.InitAndEnableFeature(
        send_tab_to_self::kSendTabToSelfEnhancedDesktopUIv2);
#endif
  }

  void SetUpInProcessBrowserTestFixture() override {
    ContextMenuBrowserTest::SetUpInProcessBrowserTestFixture();
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(
                base::BindRepeating(&SendTabToSelfNoTargetDeviceBrowserTest::
                                        OnWillCreateBrowserContextServices,
                                    base::Unretained(this)));
  }

  void OnWillCreateBrowserContextServices(content::BrowserContext* context) {
    SendTabToSelfSyncServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
          auto service = std::make_unique<
              send_tab_to_self::StubSendTabToSelfSyncService>();
          service->SetEntryPointDisplayReason(
              send_tab_to_self::EntryPointDisplayReason::kInformNoTargetDevice);
          return service;
        }));
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  base::CallbackListSubscription create_services_subscription_;
};

// Tests that when there are no target devices available
// (`kInformNoTargetDevice`), the Send Tab to Self context menu item is appended
// as a regular command item (promo flow) rather than as a submenu containing
// target devices.
IN_PROC_BROWSER_TEST_F(SendTabToSelfNoTargetDeviceBrowserTest,
                       AppendedAsCommandWhenNoDevices) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL test_url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), test_url));

  std::unique_ptr<TestRenderViewContextMenu> page_menu =
      CreateContextMenuMediaTypeNone(GURL(), GURL());
  ASSERT_TRUE(page_menu->IsItemPresent(IDC_SEND_TAB_TO_SELF));
  std::optional<size_t> index =
      page_menu->menu_model().GetIndexOfCommandId(IDC_SEND_TAB_TO_SELF);
  ASSERT_TRUE(index.has_value());
  EXPECT_EQ(ui::MenuModel::TYPE_COMMAND,
            page_menu->menu_model().GetTypeAt(index.value()));
}

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest, DoNotShowSplitTabInWebApp) {
  const GURL test_url("http://www.example.com/");
  const AppId app_id = InstallTestWebApp(GURL(kAppUrl1));
  BrowserWindowInterface* const app_window = OpenTestWebApp(app_id);
  ASSERT_NE(app_window->GetType(), BrowserWindowInterface::Type::TYPE_NORMAL);

  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuMediaTypeNoneInWebContents(
          app_window->GetTabStripModel()->GetActiveWebContents(), test_url,
          test_url);

  EXPECT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW));
}

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest, OpenLinkInNewSplitTab) {
  const GURL test_url("http://www.example.com/");
  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuMediaTypeNone(test_url, test_url);

  EXPECT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW));

  TabStripModel* const tab_strip_model = browser()->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 1);
  menu->ExecuteCommand(IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW, 0);
  ASSERT_EQ(tab_strip_model->count(), 2);
  EXPECT_EQ(tab_strip_model->active_index(), 1);
  EXPECT_TRUE(tab_strip_model->GetActiveTab()->IsSplit());
  EXPECT_TRUE(tab_strip_model->GetTabAtIndex(0)->IsSplit());
}

// Regression test for crbug.com/511304744: crash in AddToSplitImpl when
// OpenURL() returns nullptr (e.g., popup blocked, delegate unavailable).
IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest,
                       OpenLinkInSplitViewHandlesNullOpenURL) {
  // A delegate that makes OpenURL() return nullptr, simulating a failed
  // navigation (popup blocked, prerender abort, etc.).
  class NullOpenURLDelegate : public content::WebContentsDelegate {
   public:
    content::WebContents* OpenURLFromTab(
        content::WebContents* source,
        const content::OpenURLParams& params,
        base::OnceCallback<void(content::NavigationHandle&)> callback)
        override {
      return nullptr;
    }
  };

  const GURL test_url("http://www.example.com/");
  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuMediaTypeNone(test_url, test_url);

  TabStripModel* const tab_strip_model = browser()->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 1);

  // Swap delegate so OpenURL returns nullptr.
  content::WebContents* web_contents = tab_strip_model->GetActiveWebContents();
  NullOpenURLDelegate null_delegate;
  web_contents->SetDelegate(&null_delegate);

  // Without the fix, this crashes with null deref in AddToSplitImpl.
  menu->ExecuteCommand(IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW, 0);

  // Restore the original delegate before teardown.
  web_contents->SetDelegate(BrowserWebContentsDelegate::From(browser()));

  // No new tab was created, no split was formed.
  EXPECT_EQ(tab_strip_model->count(), 1);
  EXPECT_FALSE(tab_strip_model->GetActiveTab()->IsSplit());
}

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest, OpenLinkInNewPinnedSplitTab) {
  const GURL test_url("http://www.example.com/");
  const GURL wrong_url("http://www.example.com/wrong");
  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuMediaTypeNone(test_url, test_url);

  EXPECT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW));

  TabStripModel* const tab_strip_model = browser()->GetTabStripModel();
  tab_strip_model->SetTabPinned(0, true);
  tab_strip_model->delegate()->AddTabAt(wrong_url, 1, false, std::nullopt);
  tab_strip_model->SetTabPinned(1, true);
  tab_strip_model->delegate()->AddTabAt(wrong_url, 2, false, std::nullopt);
  tab_strip_model->SetTabPinned(2, true);
  ASSERT_EQ(tab_strip_model->count(), 3);
  menu->ExecuteCommand(IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW, 0);
  ASSERT_EQ(tab_strip_model->count(), 4);
  EXPECT_EQ(test_url,
            tab_strip_model->GetTabAtIndex(1)->GetContents()->GetURL());
  EXPECT_EQ(tab_strip_model->active_index(), 1);
  EXPECT_TRUE(tab_strip_model->GetActiveTab()->IsSplit());
  EXPECT_EQ(tab_strip_model->GetActiveTab()->GetSplit(),
            tab_strip_model->GetTabAtIndex(0)->GetSplit());
}

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest, OpenLinkInExistingSplitTab) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL test_url = embedded_test_server()->GetURL("/empty.html");
  TabStripModel* const tab_strip_model = browser()->GetTabStripModel();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), test_url));
  chrome::NewSplitTab(browser(), split_tabs::SplitTabLayout::kSideBySide,
                      split_tabs::SplitTabCreatedSource::kLinkContextMenu);
  tab_strip_model->ActivateTabAt(0);
  ASSERT_NE(tab_strip_model->GetWebContentsAt(1)->GetURL(), test_url);

  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuMediaTypeNone(test_url, test_url);

  EXPECT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW));
  std::optional<std::pair<ui::MenuModel*, size_t>> model_and_index =
      menu->GetMenuModelAndItemIndex(IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW);
  ASSERT_TRUE(model_and_index);
  ui::MenuModel* model = model_and_index->first;
  size_t index = model_and_index->second;

  EXPECT_EQ(model->GetLabelAt(index),
            l10n_util::GetStringUTF16(IDS_CONTENT_CONTEXT_OPENLINKRIGHTVIEW));
  menu->ExecuteCommand(IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW, 0);
  ASSERT_EQ(tab_strip_model->count(), 2);
  EXPECT_TRUE(tab_strip_model->GetTabAtIndex(0)->IsSplit());
  EXPECT_TRUE(content::WaitForLoadStop(tab_strip_model->GetWebContentsAt(1)));
  EXPECT_EQ(tab_strip_model->GetWebContentsAt(1)->GetURL(), test_url);
}

// Regression test for crbug.com/596489066: opening a link in an already-split
// partner tab must not expose the pending URL before commit and must preserve
// source frame attribution.
IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest,
                       OpenLinkInExistingSplitTabDoesNotSpoofPendingURL) {
  net::test_server::ControllableHttpResponse hung_response(
      embedded_test_server(), "/hung");
  ASSERT_TRUE(embedded_test_server()->Start());

  const GURL source_url =
      embedded_test_server()->GetURL("127.0.0.1", "/title1.html");
  const GURL partner_url =
      embedded_test_server()->GetURL("127.0.0.1", "/title2.html");
  const GURL target_url = embedded_test_server()->GetURL("localhost", "/hung");

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), source_url));
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), partner_url,
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));

  TabStripModel* const tab_strip_model = browser()->GetTabStripModel();
  ASSERT_EQ(2, tab_strip_model->count());
  tab_strip_model->ActivateTabAt(0);
  tab_strip_model->AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  WebContents* source_contents = tab_strip_model->GetWebContentsAt(0);
  WebContents* partner_contents = tab_strip_model->GetWebContentsAt(1);
  ASSERT_EQ(partner_url, partner_contents->GetLastCommittedURL());

  class SplitNavigationObserver : public content::WebContentsObserver {
   public:
    explicit SplitNavigationObserver(content::WebContents* web_contents)
        : content::WebContentsObserver(web_contents) {}

    void DidStartNavigation(content::NavigationHandle* handle) override {
      is_renderer_initiated = handle->IsRendererInitiated();
      has_user_gesture = handle->HasUserGesture();
      started_from_context_menu = handle->WasStartedFromContextMenu();
      initiator_origin = handle->GetInitiatorOrigin();
      source_site_instance = handle->GetSourceSiteInstance();
      initiator_frame_token = handle->GetInitiatorFrameToken();
      initiator_process_id = handle->GetInitiatorProcessId();
    }

    std::optional<bool> is_renderer_initiated;
    std::optional<bool> has_user_gesture;
    std::optional<bool> started_from_context_menu;
    std::optional<url::Origin> initiator_origin;
    raw_ptr<content::SiteInstance> source_site_instance = nullptr;
    std::optional<blink::LocalFrameToken> initiator_frame_token;
    content::ChildProcessId initiator_process_id;
  };
  SplitNavigationObserver nav_observer(partner_contents);

  content::RenderFrameHost* source_rfh = source_contents->GetPrimaryMainFrame();
  content::ContextMenuParams params;
  params.media_type = blink::mojom::ContextMenuDataMediaType::kNone;
  params.link_url = target_url;
  params.unfiltered_link_url = target_url;
  params.page_url = source_url;
  params.frame_url = source_url;
  params.frame_origin = source_rfh->GetLastCommittedOrigin();
  TestRenderViewContextMenu menu(*source_rfh, params);
  menu.Init();

  menu.ExecuteCommand(IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW, 0);
  hung_response.WaitForRequest();

  content::NavigationEntry* pending_entry =
      partner_contents->GetController().GetPendingEntry();
  ASSERT_TRUE(pending_entry);
  EXPECT_EQ(target_url, pending_entry->GetURL());

  // The existing partner tab is not an unmodified blank tab, so its visible
  // URL and the omnibox must keep showing `partner_url` until commit.
  EXPECT_EQ(partner_url, partner_contents->GetVisibleURL());
  tab_strip_model->ActivateTabAt(1);
  EXPECT_EQ(partner_url, LocationBarModel::From(browser())->GetURL());

  EXPECT_EQ(true, nav_observer.is_renderer_initiated);
  EXPECT_EQ(true, nav_observer.has_user_gesture);
  EXPECT_EQ(true, nav_observer.started_from_context_menu);
  EXPECT_EQ(source_rfh->GetLastCommittedOrigin(),
            nav_observer.initiator_origin);
  EXPECT_EQ(source_rfh->GetSiteInstance(), nav_observer.source_site_instance);
  EXPECT_EQ(source_rfh->GetFrameToken(), nav_observer.initiator_frame_token);
  EXPECT_EQ(source_rfh->GetProcess()->GetID(),
            nav_observer.initiator_process_id);

  hung_response.Send(
      "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\n\r\n<p>loaded</p>");
  hung_response.Done();
  ASSERT_TRUE(content::WaitForLoadStop(partner_contents));

  EXPECT_EQ(target_url, partner_contents->GetVisibleURL());
  EXPECT_EQ(target_url, LocationBarModel::From(browser())->GetURL());
}

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest, OpenLinkInExistingSplitTabRTL) {
  base::i18n::ScopedRTLForTesting scoped_rtl(true);

  const GURL test_url("http://www.example.com/");
  TabStripModel* const tab_strip_model = browser()->GetTabStripModel();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), test_url));
  chrome::NewSplitTab(browser(), split_tabs::SplitTabLayout::kSideBySide,
                      split_tabs::SplitTabCreatedSource::kLinkContextMenu);
  tab_strip_model->ActivateTabAt(0);
  ASSERT_NE(tab_strip_model->GetWebContentsAt(1)->GetURL(), test_url);

  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuMediaTypeNone(test_url, test_url);

  std::optional<std::pair<ui::MenuModel*, size_t>> model_and_index =
      menu->GetMenuModelAndItemIndex(IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW);
  ASSERT_TRUE(model_and_index);
  ui::MenuModel* model = model_and_index->first;
  size_t index = model_and_index->second;
  EXPECT_EQ(model->GetLabelAt(index),
            l10n_util::GetStringUTF16(IDS_CONTENT_CONTEXT_OPENLINKLEFTVIEW));
}

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest,
                       OpenLinkInExistingSplitTabBottom) {
  const GURL test_url("http://www.example.com/");
  TabStripModel* const tab_strip_model = browser()->GetTabStripModel();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), test_url));
  chrome::NewSplitTab(browser(), split_tabs::SplitTabLayout::kStacked,
                      split_tabs::SplitTabCreatedSource::kLinkContextMenu);
  tab_strip_model->ActivateTabAt(0);
  ASSERT_NE(tab_strip_model->GetWebContentsAt(1)->GetURL(), test_url);

  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuMediaTypeNone(test_url, test_url);

  std::optional<std::pair<ui::MenuModel*, size_t>> model_and_index =
      menu->GetMenuModelAndItemIndex(IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW);
  ASSERT_TRUE(model_and_index);
  ui::MenuModel* model = model_and_index->first;
  size_t index = model_and_index->second;
  EXPECT_EQ(model->GetLabelAt(index),
            l10n_util::GetStringUTF16(IDS_CONTENT_CONTEXT_OPENLINKBOTTOMVIEW));
}

IN_PROC_BROWSER_TEST_F(ContextMenuBrowserTest, OpenLinkInExistingSplitTabTop) {
  const GURL test_url("http://www.example.com/");
  TabStripModel* const tab_strip_model = browser()->GetTabStripModel();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), test_url));
  chrome::NewSplitTab(browser(), split_tabs::SplitTabLayout::kStacked,
                      split_tabs::SplitTabCreatedSource::kLinkContextMenu);
  tab_strip_model->ActivateTabAt(1);
  ASSERT_NE(tab_strip_model->GetWebContentsAt(1)->GetURL(), test_url);

  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuMediaTypeNone(test_url, test_url);

  std::optional<std::pair<ui::MenuModel*, size_t>> model_and_index =
      menu->GetMenuModelAndItemIndex(IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW);
  ASSERT_TRUE(model_and_index);
  ui::MenuModel* model = model_and_index->first;
  size_t index = model_and_index->second;
  EXPECT_EQ(model->GetLabelAt(index),
            l10n_util::GetStringUTF16(IDS_CONTENT_CONTEXT_OPENLINKTOPVIEW));
}

INSTANTIATE_TEST_SUITE_P(All,
                         ContextMenuBrowserTestMenuSimplification,
                         testing::Bool());

// Waits for a memory bank entry to be added to a ContextHubService.
class MemoryBankEntryAddedWaiter
    : public context_hub::ContextHubService::Observer {
 public:
  explicit MemoryBankEntryAddedWaiter(context_hub::ContextHubService* service) {
    observation_.Observe(service);
  }

  // Blocks until an entry is added and returns it.
  context_hub::MemoryBankEntry Wait() { return future_.Take(); }

  // context_hub::ContextHubService::Observer:
  void OnMemoryBankEntryAdded(
      const context_hub::MemoryBankEntry& entry) override {
    future_.SetValue(entry);
  }

 private:
  base::test::TestFuture<context_hub::MemoryBankEntry> future_;
  base::ScopedObservation<context_hub::ContextHubService,
                          context_hub::ContextHubService::Observer>
      observation_{this};
};

class MemoryBanksContextMenuBrowserTest
    : public ContextMenuBrowserTestMenuSimplification {
 protected:
  MemoryBanksContextMenuBrowserTest() {
    memory_banks_feature_list_.InitWithFeatures(
        {context_hub::features::kContextHub,
         context_hub::features::kMemoryBanks,
         browser::context_hub::mojom::kMemoryBanksSearchPalette},
        {});
  }

 private:
  base::test::ScopedFeatureList memory_banks_feature_list_;
};

IN_PROC_BROWSER_TEST_P(MemoryBanksContextMenuBrowserTest,
                       SaveToMemoryBanksSelectedText) {
  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuForTextInWebContents(u"Save me to memory banks!");

  // Verify that the command is in the menu.
  EXPECT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_SAVE_TO_MEMORY_BANKS));

  auto* service =
      ContextHubServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(service);

  menu->ExecuteCommand(IDC_CONTENT_CONTEXT_SAVE_TO_MEMORY_BANKS, 0);

  // Verify pending entry is set.
  std::optional<context_hub::MemoryBankEntry> pending =
      service->GetPendingMemoryBankEntry();
  ASSERT_TRUE(pending.has_value());
  EXPECT_EQ(context_hub::MemoryBankType::kTextSelection, pending->type);
  EXPECT_EQ("Save me to memory banks!", pending->selected_text.value_or(""));

  // Save the pending entry with tags.
  EXPECT_TRUE(service->SavePendingMemoryBankEntry(
      /*tags=*/{"test_tag", "selection"}));

  // Verify it was saved asynchronously.
  base::RunLoop run_loop;
  service->GetAllEntries(base::BindLambdaForTesting(
      [&](std::vector<context_hub::MemoryBankEntry> entries) {
        ASSERT_EQ(1u, entries.size());
        EXPECT_EQ(context_hub::MemoryBankType::kTextSelection, entries[0].type);
        EXPECT_EQ("Save me to memory banks!",
                  entries[0].selected_text.value_or(""));
        EXPECT_THAT(entries[0].tags,
                    testing::ElementsAre("test_tag", "selection"));
        run_loop.Quit();
      }));
  run_loop.Run();

#if !BUILDFLAG(IS_ANDROID)
  if (auto* controller = SaveToMemoryBankBubbleController::FromWebContents(
          browser()->tab_strip_model()->GetActiveWebContents())) {
    controller->CloseBubble();
  }
#endif
}

IN_PROC_BROWSER_TEST_P(MemoryBanksContextMenuBrowserTest,
                       SaveToMemoryBanksPage) {
  GURL url(
      "data:text/html,<html><head><title>Memory Bank Test Title</title></head>"
      "<body><p>Hello World this page has enough words for extraction</p>"
      "</body></html>");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuMediaTypeNone(url, url);
  auto* service =
      ContextHubServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(service);

  menu->ExecuteCommand(IDC_CONTENT_CONTEXT_SAVE_TO_MEMORY_BANKS, 0);

  std::optional<context_hub::MemoryBankEntry> pending =
      service->GetPendingMemoryBankEntry();
  ASSERT_TRUE(pending.has_value());
  EXPECT_EQ(context_hub::MemoryBankType::kTab, pending->type);
  EXPECT_EQ(url, pending->url);
  EXPECT_EQ("Memory Bank Test Title", pending->tab_title);
  EXPECT_FALSE(pending->selected_text.has_value());

  MemoryBankEntryAddedWaiter waiter(service);
  EXPECT_TRUE(
      service->SavePendingMemoryBankEntry(/*tags=*/{"page_tag", "research"}));

  // The entry is saved asynchronously after page content is extracted.
  context_hub::MemoryBankEntry saved = waiter.Wait();
  EXPECT_EQ(context_hub::MemoryBankType::kTab, saved.type);
  EXPECT_EQ(url, saved.url);
  EXPECT_EQ("Memory Bank Test Title", saved.tab_title);
  ASSERT_TRUE(saved.selected_text.has_value());
  EXPECT_THAT(*saved.selected_text,
              testing::HasSubstr(
                  "Hello World this page has enough words for extraction"));
  EXPECT_THAT(saved.tags, testing::ElementsAre("page_tag", "research"));

  base::test::TestFuture<std::vector<context_hub::MemoryBankEntry>>
      entries_future;
  service->GetAllEntries(entries_future.GetCallback());
  EXPECT_EQ(1u, entries_future.Get().size());

#if !BUILDFLAG(IS_ANDROID)
  if (auto* controller = SaveToMemoryBankBubbleController::FromWebContents(
          browser()->tab_strip_model()->GetActiveWebContents())) {
    controller->CloseBubble();
  }
#endif
}

IN_PROC_BROWSER_TEST_P(MemoryBanksContextMenuBrowserTest,
                       SaveToMemoryBanksImage) {
  GURL page_url("data:text/html,Hello%20World");
  GURL image_url("http://foo.com/image.png");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), page_url));

  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuMediaTypeImage(image_url);
  EXPECT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_SAVE_TO_MEMORY_BANKS));

  context_hub::ContextHubService* service =
      ContextHubServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(service);

  menu->ExecuteCommand(IDC_CONTENT_CONTEXT_SAVE_TO_MEMORY_BANKS, 0);

  std::string expected_title = base::UTF16ToUTF8(
      browser()->tab_strip_model()->GetActiveWebContents()->GetTitle());
  std::optional<context_hub::MemoryBankEntry> pending =
      service->GetPendingMemoryBankEntry();
  ASSERT_TRUE(pending.has_value());
  EXPECT_EQ(context_hub::MemoryBankType::kImage, pending->type);
  EXPECT_EQ(page_url, pending->url);
  EXPECT_EQ(expected_title, pending->tab_title);
  EXPECT_FALSE(pending->selected_text.has_value());
  EXPECT_EQ(image_url, pending->image_url);
  EXPECT_TRUE(service->SavePendingMemoryBankEntry(/*tags=*/{"image_tag"}));

  base::test::TestFuture<std::vector<context_hub::MemoryBankEntry>>
      entries_future;
  service->GetAllEntries(entries_future.GetCallback());
  std::vector<context_hub::MemoryBankEntry> entries = entries_future.Take();
  ASSERT_EQ(1u, entries.size());
  EXPECT_EQ(context_hub::MemoryBankType::kImage, entries[0].type);
  EXPECT_EQ(page_url, entries[0].url);
  EXPECT_EQ(expected_title, entries[0].tab_title);
  EXPECT_FALSE(entries[0].selected_text.has_value());
  EXPECT_EQ(image_url, entries[0].image_url);
  EXPECT_THAT(entries[0].tags, testing::ElementsAre("image_tag"));

#if !BUILDFLAG(IS_ANDROID)
  if (auto* controller = SaveToMemoryBankBubbleController::FromWebContents(
          browser()->tab_strip_model()->GetActiveWebContents())) {
    controller->CloseBubble();
  }
#endif
}

IN_PROC_BROWSER_TEST_P(
    MemoryBanksContextMenuBrowserTest,
    SaveToMemoryBanksUnloadedImageWithoutSelectionHidesMenuItem) {
  GURL page_url("data:text/html,Hello%20World");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), page_url));

  content::ContextMenuParams params;
  params.media_type = blink::mojom::ContextMenuDataMediaType::kImage;
  params.src_url = GURL("http://foo.com/broken.png");
  params.has_image_contents = false;
  params.page_url = page_url;

  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuFromParams(params);
  EXPECT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_SAVE_TO_MEMORY_BANKS));
}

IN_PROC_BROWSER_TEST_P(
    MemoryBanksContextMenuBrowserTest,
    SaveToMemoryBanksNonHttpImageWithoutSelectionHidesMenuItem) {
  GURL page_url("data:text/html,Hello%20World");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), page_url));

  content::ContextMenuParams params;
  params.media_type = blink::mojom::ContextMenuDataMediaType::kImage;
  params.src_url = GURL("data:image/png;base64,iVBORw0KGgo=");
  params.has_image_contents = true;
  params.page_url = page_url;

  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuFromParams(params);
  EXPECT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_SAVE_TO_MEMORY_BANKS));
}

IN_PROC_BROWSER_TEST_P(
    MemoryBanksContextMenuBrowserTest,
    SaveToMemoryBanksUnloadedImageWithSelectionSavesSelectedText) {
  GURL page_url("data:text/html,Hello%20World");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), page_url));

  content::ContextMenuParams params;
  params.media_type = blink::mojom::ContextMenuDataMediaType::kImage;
  params.src_url = GURL("http://foo.com/broken.png");
  params.has_image_contents = false;
  params.selection_text = u"Selected text on broken image";
  params.page_url = page_url;

  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuFromParams(params);
  EXPECT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_SAVE_TO_MEMORY_BANKS));

  auto* service =
      ContextHubServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(service);

  menu->ExecuteCommand(IDC_CONTENT_CONTEXT_SAVE_TO_MEMORY_BANKS, 0);

  std::optional<context_hub::MemoryBankEntry> pending =
      service->GetPendingMemoryBankEntry();
  ASSERT_TRUE(pending.has_value());
  EXPECT_EQ(context_hub::MemoryBankType::kTextSelection, pending->type);
  EXPECT_EQ("Selected text on broken image", pending->selected_text);
  EXPECT_FALSE(pending->image_url.has_value());

#if !BUILDFLAG(IS_ANDROID)
  if (auto* controller = SaveToMemoryBankBubbleController::FromWebContents(
          browser()->tab_strip_model()->GetActiveWebContents())) {
    controller->CloseBubble();
  }
#endif
}

IN_PROC_BROWSER_TEST_P(MemoryBanksContextMenuBrowserTest,
                       SaveToMemoryBanksImageWithSelectionDoesNotDuplicate) {
  GURL page_url("data:text/html,Hello%20World");
  GURL image_url("http://foo.com/image.png");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), page_url));

  content::ContextMenuParams params;
  params.media_type = blink::mojom::ContextMenuDataMediaType::kImage;
  params.src_url = image_url;
  params.has_image_contents = true;
  params.selection_text = u"Selected text with image";
  params.page_url = page_url;

  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuFromParams(params);

  int count = 0;
  const ui::SimpleMenuModel& model = menu->menu_model();
  for (size_t i = 0; i < model.GetItemCount(); ++i) {
    if (model.GetCommandIdAt(i) == IDC_CONTENT_CONTEXT_SAVE_TO_MEMORY_BANKS) {
      count++;
    }
  }
  EXPECT_EQ(1, count);

  context_hub::ContextHubService* service =
      ContextHubServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(service);

  menu->ExecuteCommand(IDC_CONTENT_CONTEXT_SAVE_TO_MEMORY_BANKS, 0);

  std::optional<context_hub::MemoryBankEntry> pending =
      service->GetPendingMemoryBankEntry();
  ASSERT_TRUE(pending.has_value());
  EXPECT_EQ(context_hub::MemoryBankType::kImage, pending->type);
  EXPECT_FALSE(pending->selected_text.has_value());
  EXPECT_EQ(image_url, pending->image_url);

#if !BUILDFLAG(IS_ANDROID)
  if (auto* controller = SaveToMemoryBankBubbleController::FromWebContents(
          browser()->tab_strip_model()->GetActiveWebContents())) {
    controller->CloseBubble();
  }
#endif
}

#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_P(MemoryBanksContextMenuBrowserTest,
                       BrowseMemoryBanksShownAndExecutesWhenEnabled) {
  GURL page_url("data:text/html,Hello%20World");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), page_url));

  content::ContextMenuParams params;
  params.page_url = page_url;
  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuFromParams(params);

  EXPECT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_BROWSE_MEMORY_BANKS));
  EXPECT_TRUE(
      menu->IsCommandIdEnabled(IDC_CONTENT_CONTEXT_BROWSE_MEMORY_BANKS));

  menu->ExecuteCommand(IDC_CONTENT_CONTEXT_BROWSE_MEMORY_BANKS, 0);

  auto* controller = MemoryBanksPaletteBubbleController::FromWebContents(
      browser()->tab_strip_model()->GetActiveWebContents());
  ASSERT_TRUE(controller);
  controller->CloseBubble();
}

class MemoryBanksSearchPaletteDisabledContextMenuBrowserTest
    : public MemoryBanksContextMenuBrowserTest {
 protected:
  MemoryBanksSearchPaletteDisabledContextMenuBrowserTest() {
    disabled_feature_list_.InitAndDisableFeature(
        browser::context_hub::mojom::kMemoryBanksSearchPalette);
  }

 private:
  base::test::ScopedFeatureList disabled_feature_list_;
};

IN_PROC_BROWSER_TEST_P(MemoryBanksSearchPaletteDisabledContextMenuBrowserTest,
                       BrowseMemoryBanksHiddenWhenSearchPaletteDisabled) {
  GURL page_url("data:text/html,Hello%20World");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), page_url));

  content::ContextMenuParams params;
  params.page_url = page_url;
  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuFromParams(params);

  EXPECT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_SAVE_TO_MEMORY_BANKS));
  EXPECT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_BROWSE_MEMORY_BANKS));
}

INSTANTIATE_TEST_SUITE_P(All,
                         MemoryBanksSearchPaletteDisabledContextMenuBrowserTest,
                         testing::Bool());
#endif  // !BUILDFLAG(IS_ANDROID)

INSTANTIATE_TEST_SUITE_P(All,
                         MemoryBanksContextMenuBrowserTest,
                         testing::Bool());

class ContextualTasksContextMenuBrowserTest : public ContextMenuBrowserTest {
 public:
  ContextualTasksContextMenuBrowserTest() {
    feature_list_.InitWithFeatures(
        {lens::features::kLensOverlay},
        {contextual_tasks::kContextualTasksUpdatedEntryPoints});
  }

 protected:
  void SetUpOnMainThread() override {
    ContextMenuBrowserTest::SetUpOnMainThread();
    search_test_utils::WaitForTemplateURLServiceToLoad(
        TemplateURLServiceFactory::GetForProfile(browser()->GetProfile()));
    PrefService* prefs = browser()->GetProfile()->GetPrefs();
    prefs->SetBoolean(lens::prefs::kLensSharingPageScreenshotEnabled, true);
    prefs->SetBoolean(lens::prefs::kLensSharingPageContentEnabled, true);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(ContextualTasksContextMenuBrowserTest,
                       AskGoogleItemHiddenByDefault) {
  GURL url("data:text/html,Hello%20World");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuMediaTypeNone(GURL(), GURL());
  EXPECT_FALSE(
      menu->IsItemPresent(IDC_CONTENT_CONTEXT_ASK_GOOGLE_ABOUT_THIS_PAGE));
}

class ContextualTasksContextMenuAskGoogleBrowserTest
    : public ContextMenuBrowserTest {
 public:
  ContextualTasksContextMenuAskGoogleBrowserTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{lens::features::kLensOverlay, {}},
         {contextual_tasks::kContextualTasksUpdatedEntryPoints,
          {{"ContextualTasksContextMenuShowAskGoogle", "true"},
           {"ContextualTasksContextMenuSubmenu", "false"},
           {"ContextualTasksContextMenuRouteAskGoogleToOmnibox", "false"}}}},
        {omnibox::kAimServerEligibilityEnabled});
  }

 protected:
  void SetUpOnMainThread() override {
    ContextMenuBrowserTest::SetUpOnMainThread();
    search_test_utils::WaitForTemplateURLServiceToLoad(
        TemplateURLServiceFactory::GetForProfile(browser()->GetProfile()));
    PrefService* prefs = browser()->GetProfile()->GetPrefs();
    prefs->SetBoolean(lens::prefs::kLensSharingPageScreenshotEnabled, true);
    prefs->SetBoolean(lens::prefs::kLensSharingPageContentEnabled, true);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(ContextualTasksContextMenuAskGoogleBrowserTest,
                       AskGoogleItemShownWhenFeatureEnabled) {
  GURL url("data:text/html,Hello%20World");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuMediaTypeNone(GURL(), GURL());
  EXPECT_TRUE(
      menu->IsItemPresent(IDC_CONTENT_CONTEXT_ASK_GOOGLE_ABOUT_THIS_PAGE));
  EXPECT_TRUE(
      menu->IsCommandIdEnabled(IDC_CONTENT_CONTEXT_ASK_GOOGLE_ABOUT_THIS_PAGE));
  EXPECT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_LENS_REGION_SEARCH));
  EXPECT_FALSE(
      menu->IsItemPresent(IDC_CONTENT_CONTEXT_CONTEXTUAL_TASKS_SUBMENU));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksContextMenuAskGoogleBrowserTest,
                       HistogramRecordedOnAskGoogleClick) {
  base::HistogramTester histogram_tester;

  GURL url("data:text/html,Hello%20World");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuMediaTypeNone(GURL(), GURL());
  EXPECT_TRUE(
      menu->IsItemPresent(IDC_CONTENT_CONTEXT_ASK_GOOGLE_ABOUT_THIS_PAGE));

  menu->ExecuteCommand(IDC_CONTENT_CONTEXT_ASK_GOOGLE_ABOUT_THIS_PAGE, 0);

  histogram_tester.ExpectBucketCount("RenderViewContextMenu.Used", 170, 1);
  histogram_tester.ExpectBucketCount("ContextMenu.SelectedOptionDesktop.Other",
                                     35, 1);
}

class ContextualTasksContextMenuSubmenuBrowserTest
    : public ContextMenuBrowserTest {
 public:
  ContextualTasksContextMenuSubmenuBrowserTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{lens::features::kLensOverlay, {}},
         {contextual_tasks::kContextualTasksUpdatedEntryPoints,
          {{"ContextualTasksContextMenuShowAskGoogle", "true"},
           {"ContextualTasksContextMenuSubmenu", "true"},
           {"ContextualTasksContextMenuRouteAskGoogleToOmnibox", "false"}}}},
        {omnibox::kAimServerEligibilityEnabled});
  }

 protected:
  void SetUpOnMainThread() override {
    ContextMenuBrowserTest::SetUpOnMainThread();
    search_test_utils::WaitForTemplateURLServiceToLoad(
        TemplateURLServiceFactory::GetForProfile(browser()->GetProfile()));
    PrefService* prefs = browser()->GetProfile()->GetPrefs();
    prefs->SetBoolean(lens::prefs::kLensSharingPageScreenshotEnabled, true);
    prefs->SetBoolean(lens::prefs::kLensSharingPageContentEnabled, true);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(ContextualTasksContextMenuSubmenuBrowserTest,
                       SubmenuShownWhenSubmenuFeatureEnabled) {
  GURL url("data:text/html,Hello%20World");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateContextMenuMediaTypeNone(GURL(), GURL());
  EXPECT_TRUE(
      menu->IsItemPresent(IDC_CONTENT_CONTEXT_CONTEXTUAL_TASKS_SUBMENU));
  EXPECT_TRUE(
      menu->IsCommandIdEnabled(IDC_CONTENT_CONTEXT_CONTEXTUAL_TASKS_SUBMENU));
  EXPECT_FALSE(
      menu->IsItemPresent(IDC_CONTENT_CONTEXT_ASK_GOOGLE_ABOUT_THIS_PAGE));
  EXPECT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_LENS_REGION_SEARCH));
  auto ask_google_item = menu->GetMenuModelAndItemIndex(
      IDC_CONTENT_CONTEXT_ASK_GOOGLE_ABOUT_THIS_PAGE);
  ASSERT_TRUE(ask_google_item.has_value());
  EXPECT_TRUE(
      menu->GetMenuModelAndItemIndex(IDC_CONTENT_CONTEXT_LENS_REGION_SEARCH)
          .has_value());
  auto submenu_item = menu->GetMenuModelAndItemIndex(
      IDC_CONTENT_CONTEXT_CONTEXTUAL_TASKS_SUBMENU);
  ASSERT_TRUE(submenu_item.has_value());
  EXPECT_FALSE(submenu_item->first->GetIconAt(submenu_item->second).IsEmpty());
  EXPECT_EQ(submenu_item->first->GetIconAt(submenu_item->second),
            ask_google_item->first->GetIconAt(ask_google_item->second));
}

class ABASearchJourneysContextMenuBrowserTest : public ContextMenuBrowserTest {
 public:
  ABASearchJourneysContextMenuBrowserTest() {
    feature_list_.InitWithFeatures(
        /*enabled_features=*/{contextual_tasks::kABASearchJourneys,
                              data_controls::kDataControlsSearchWith},
        /*disabled_features=*/{
            lens::features::kLensOverlayTextSelectionContextMenuEntrypoint});
  }

 protected:
  void SetUpOnMainThread() override {
    ContextMenuBrowserTest::SetUpOnMainThread();
    search_test_utils::WaitForTemplateURLServiceToLoad(
        TemplateURLServiceFactory::GetForProfile(browser()->GetProfile()));
  }

  std::unique_ptr<TestRenderViewContextMenu> CreateSearchWebForMenu(
      content::WebContents* web_contents,
      const std::u16string& selection_text) {
    content::ContextMenuParams params;
    params.media_type = blink::mojom::ContextMenuDataMediaType::kNone;
    params.selection_text = selection_text;
    params.page_url = web_contents->GetVisibleURL();
    params.source_type = ui::mojom::MenuSourceType::kMouse;
    params.properties[prefs::kDefaultSearchProviderContextMenuAccessAllowed] =
        "";
#if BUILDFLAG(IS_MAC)
    params.writing_direction_default = 0;
    params.writing_direction_left_to_right = 0;
    params.writing_direction_right_to_left = 0;
#endif
    auto menu = std::make_unique<TestRenderViewContextMenu>(
        *web_contents->GetPrimaryMainFrame(), params);
    menu->SetBrowser(browser());
    menu->Init();
    return menu;
  }

  contextual_tasks::SearchJourneyTracker* tracker() {
    return contextual_tasks::SearchJourneyTrackerFactory::GetForProfile(
        browser()->GetProfile());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Verifies that executing "Search Google for…" records the selected text in
// `SearchJourneyTracker` with the source tab's SessionID and committed
// NavigationEntry ID, and that `NormalizeForJourneyMatchForTesting` produces
// the same hash as the committed SRP's `q` parameter even when the selection
// contains `AutocompleteInput::kInvalidChars`.
IN_PROC_BROWSER_TEST_F(ABASearchJourneysContextMenuBrowserTest,
                       SearchWebForRecordsCopyMatchingCommittedSrpQuery) {
  // Only HTTPS pages can be the source tab of a journey.
  ASSERT_TRUE(embedded_https_test_server().Start());
  const GURL source_url = embedded_https_test_server().GetURL("/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), source_url));

  content::WebContents* source_web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  const SessionID source_tab_id =
      sessions::SessionTabHelper::IdForTab(source_web_contents);
  ASSERT_TRUE(source_tab_id.is_valid());
  content::NavigationEntry* source_entry =
      source_web_contents->GetController().GetLastCommittedEntry();
  ASSERT_TRUE(source_entry);
  const int source_nav_entry_id = source_entry->GetUniqueID();

  ASSERT_TRUE(tracker());
  EXPECT_EQ(0u, tracker()->GetRingBufferSizeForTesting());

  // Include leading/trailing whitespace, mixed case, and characters from
  // `AutocompleteInput::kInvalidChars` (\n, \t, \u2028) that
  // `AppendSearchProvider()` trims and replaces before constructing the search
  // URL.
  const std::u16string kRawSelection =
      u"  How to Bake\nSourdough\tBread\u2028Recipe  ";
  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateSearchWebForMenu(source_web_contents, kRawSelection);
  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_SEARCHWEBFOR));

  ui_test_utils::AllBrowserTabAddedWaiter add_tab;
  menu->ExecuteCommand(IDC_CONTENT_CONTEXT_SEARCHWEBFOR, /*event_flags=*/0);
  content::WebContents* search_web_contents = add_tab.Wait();
  ASSERT_TRUE(search_web_contents);

  EXPECT_EQ(1u, tracker()->GetRingBufferSizeForTesting());

  const SessionID search_tab_id =
      sessions::SessionTabHelper::IdForTab(search_web_contents);
  ASSERT_TRUE(search_tab_id.is_valid());
  ASSERT_NE(source_tab_id, search_tab_id);

  // Extract the search terms from the SRP URL opened by the context menu and
  // verify that its normalized hash agrees with the recorded selection and
  // labels the journey as a context-menu search rather than a copy match.
  TemplateURLService* template_url_service =
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(template_url_service);
  const TemplateURL* default_provider =
      template_url_service->GetDefaultSearchProvider();
  ASSERT_TRUE(default_provider);

  std::u16string extracted_search_terms;
  ASSERT_TRUE(default_provider->ExtractSearchTermsFromURL(
      search_web_contents->GetVisibleURL(),
      template_url_service->search_terms_data(), &extracted_search_terms));
  EXPECT_EQ(
      tracker()->NormalizeForJourneyMatchForTesting(kRawSelection),
      tracker()->NormalizeForJourneyMatchForTesting(extracted_search_terms));

  // Check before `OnSearchNavigationCommitted()` consumes the record: the
  // selection isn't a copy, so an omnibox search for it doesn't get the
  // copy-match parameter.
  const GURL search_url = search_web_contents->GetVisibleURL();
  EXPECT_EQ(tracker()->MaybeAppendCopyMatchParam(search_url), search_url);

  tracker()->OnSearchNavigationCommitted(search_tab_id, extracted_search_terms);
  EXPECT_EQ(0u, tracker()->GetRingBufferSizeForTesting());
  const auto& journeys = tracker()->GetActiveJourneysForTesting();
  auto it = journeys.find(source_tab_id);
  ASSERT_NE(it, journeys.end());
  EXPECT_EQ(source_nav_entry_id, it->second.source_nav_entry_id);
  EXPECT_EQ(search_tab_id, it->second.search_tab_id);
  EXPECT_EQ(it->second.copy_match_type,
            contextual_tasks::SearchJourneyCopyMatchType::kNone);
  EXPECT_TRUE(it->second.is_context_menu_search);
}

// Verifies that if Enterprise Data Controls cancels the context-menu search,
// `SearchJourneyTracker` does not record the selection.
IN_PROC_BROWSER_TEST_F(ABASearchJourneysContextMenuBrowserTest,
                       SearchWebForBlockedByDataControlsDoesNotRecordCopy) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL source_url = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), source_url));

  data_controls::SetDataControls(browser()->GetProfile()->GetPrefs(), {R"({
      "name": "warn",
      "rule_id": "987",
      "sources": {"urls": ["*"]},
      "restrictions": [{"class": "CLIPBOARD", "level": "WARN"}]
  })"});

  content::WebContents* source_web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  std::unique_ptr<TestRenderViewContextMenu> menu =
      CreateSearchWebForMenu(source_web_contents, u"confidential search query");
  ASSERT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_SEARCHWEBFOR));

  data_controls::DesktopDataControlsDialogTestHelper helper(
      data_controls::DataControlsDialog::Type::kClipboardActionWarn);
  menu->ExecuteCommand(IDC_CONTENT_CONTEXT_SEARCHWEBFOR, /*event_flags=*/0);
  helper.WaitForDialogToInitialize();
  helper.CloseDialogWithoutBypass();
  helper.WaitForDialogToClose();

  ASSERT_TRUE(tracker());
  EXPECT_EQ(0u, tracker()->GetRingBufferSizeForTesting());
}

#if !BUILDFLAG(IS_ANDROID)
class ContextMenuTopChromeWebUIBrowserTest : public InProcessBrowserTest {
 private:
  base::test::ScopedFeatureList feature_list_{
      features::kTopChromeWebUISharedRenderer};
};

// With kTopChromeWebUISharedRenderer, a Top Chrome WebUI can be in
// TopChromeWebUIProfile, which is shared by the windows of all profiles and has
// no prefs or services for the context menu. The menu uses those of the user
// profile of the WebUI instead.
IN_PROC_BROWSER_TEST_F(ContextMenuTopChromeWebUIBrowserTest,
                       UsesUserProfileForEditableField) {
  Profile* user_profile = browser()->GetProfile();
  user_profile->GetPrefs()->SetBoolean(
      prefs::kDefaultSearchProviderContextMenuAccessAllowed, true);
  Profile* top_chrome_webui_profile = webui::GetTopChromeWebUIProfile();
  ASSERT_TRUE(top_chrome_webui_profile);
  std::unique_ptr<WebContents> web_contents =
      WebContents::Create(WebContents::CreateParams(top_chrome_webui_profile));
  webui::SetUserProfile(web_contents.get(), user_profile);

  content::ContextMenuParams params;
  params.is_editable = true;
  params =
      AddContextMenuParamsPropertiesFromPreferences(web_contents.get(), params);
  EXPECT_EQ(1u, params.properties.count(
                    prefs::kDefaultSearchProviderContextMenuAccessAllowed));

  TestRenderViewContextMenu menu(*web_contents->GetPrimaryMainFrame(), params);
  menu.Init();
  EXPECT_EQ(user_profile, menu.GetBrowserContext());
  EXPECT_TRUE(menu.IsItemPresent(IDC_CONTENT_CONTEXT_PASTE));
}
#endif  // !BUILDFLAG(IS_ANDROID)

#if defined(USE_AURA)
// Thread-unsafe: must only be used on the UI thread where the clipboard is
// installed; `const` overrides mutate `mutable` callback fields without
// synchronization.
class DelayedMenuClipboard : public ui::TestClipboard {
 public:
  explicit DelayedMenuClipboard(base::OnceClosure on_read_types)
      : on_read_types_(std::move(on_read_types)) {}

  // ui::TestClipboard:
  void ReadAvailableTypes(
      ui::ClipboardBuffer buffer,
      const std::optional<ui::DataTransferEndpoint>& data_dst,
      ReadAvailableTypesCallback callback) const override {
    types_callbacks.push_back(std::move(callback));
    if (on_read_types_) {
      std::move(on_read_types_).Run();
    }
  }

  void GetAllAvailableFormats(
      ui::ClipboardBuffer buffer,
      const std::optional<ui::DataTransferEndpoint>& data_dst,
      base::OnceCallback<void(base::flat_set<ui::ClipboardFormatType>)>
          callback) const override {
    formats_callbacks.push_back(std::move(callback));
  }

  mutable base::OnceClosure on_read_types_;
  mutable std::vector<ReadAvailableTypesCallback> types_callbacks;
  mutable std::vector<
      base::OnceCallback<void(base::flat_set<ui::ClipboardFormatType>)>>
      formats_callbacks;
};

class RecordingContextMenuClient : public blink::mojom::ContextMenuClient {
 public:
  mojo::PendingAssociatedRemote<blink::mojom::ContextMenuClient> Bind() {
    return receiver_.BindNewEndpointAndPassDedicatedRemote();
  }

  void FlushForTesting() { receiver_.FlushForTesting(); }
  const std::vector<uint32_t>& custom_actions() const {
    return custom_actions_;
  }
  const std::vector<GURL>& closed_links() const { return closed_links_; }

  // blink::mojom::ContextMenuClient:
  void CustomContextMenuAction(uint32_t action) override {
    custom_actions_.push_back(action);
  }
  void ContextMenuClosed(const GURL& link_followed) override {
    closed_links_.push_back(link_followed);
  }

 private:
  mojo::AssociatedReceiver<blink::mojom::ContextMenuClient> receiver_{this};
  std::vector<uint32_t> custom_actions_;
  std::vector<GURL> closed_links_;
};

class CrossSiteContextMenuBrowserTest : public ContextMenuBrowserTest {
 protected:
  // ContextMenuBrowserTest:
  void SetUpOnMainThread() override {
    ContextMenuBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
  }
};

// Regression test for crbug.com/586512178: a cross-site subframe's
// ShowContextMenu IPC during an async menu build must not hijack the main
// frame's ContextMenuClosed callback (which carries `link_followed`).
IN_PROC_BROWSER_TEST_F(
    CrossSiteContextMenuBrowserTest,
    ContextMenuClosedScopedToOriginatingFrameDuringAsyncBuild) {
  base::test::TestFuture<void> ping_received;
  auto notify_ping =
      base::BindPostTaskToCurrentDefault(ping_received.GetCallback());

  embedded_test_server()->RegisterRequestHandler(base::BindLambdaForTesting(
      [&](const net::test_server::HttpRequest& req)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        response->set_code(net::HTTP_OK);
        if (req.relative_url == "/ping") {
          if (notify_ping) {
            std::move(notify_ping).Run();
          }
          return response;
        }
        response->set_content_type("text/html");
        if (req.relative_url == "/target?id=42" ||
            req.relative_url == "/subframe.html") {
          response->set_content("<!doctype html><p>sample_data</p>");
          return response;
        }
        if (req.relative_url == "/main.html") {
          response->set_content(base::ReplaceStringPlaceholders(
              R"(<!doctype html>
                 <style>
                   html, body { margin: 0; padding: 0; }
                   #editor, #target_link {
                     display: block; width: 200px; height: 80px;
                   }
                 </style>
                 <div id="editor" contenteditable="true">
                   <a id="target_link" href="/target?id=42" ping="/ping">
                     Open
                   </a>
                 </div>
                 <iframe src="$1"></iframe>)",
              {embedded_test_server()
                   ->GetURL("b.com", "/subframe.html")
                   .spec()},
              nullptr));
          return response;
        }
        return nullptr;
      }));

  auto server_handle = embedded_test_server()->StartAndReturnHandle();
  ASSERT_TRUE(server_handle);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("a.com", "/main.html")));

  WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  content::RenderFrameHost* main_rfh = web_contents->GetPrimaryMainFrame();
  content::RenderFrameHost* child_rfh = content::ChildFrameAt(main_rfh, 0);
  ASSERT_TRUE(child_rfh);
  ASSERT_NE(main_rfh->GetProcess(), child_rfh->GetProcess());
  ASSERT_TRUE(
      content::ExecJs(main_rfh, "document.getElementById('editor').focus();"));

  base::RunLoop read_types_loop;
  auto delayed_clipboard =
      std::make_unique<DelayedMenuClipboard>(read_types_loop.QuitClosure());
  DelayedMenuClipboard* clipboard_ptr = delayed_clipboard.get();
  std::unique_ptr<ui::Clipboard> previous_clipboard =
      ui::Clipboard::TakeForCurrentThread();
  ui::Clipboard::SetClipboardForCurrentThread(std::move(delayed_clipboard));
  base::ScopedClosureRunner restore_clipboard(base::BindLambdaForTesting([&] {
    ui::Clipboard::DestroyClipboardForCurrentThread();
    if (previous_clipboard) {
      ui::Clipboard::SetClipboardForCurrentThread(
          std::move(previous_clipboard));
    }
  }));

  ContextMenuWaiter menu_observer(IDC_CONTENT_CONTEXT_OPENLINKNEWTAB);
  ui_test_utils::AllBrowserTabAddedWaiter add_tab;

  content::SimulateMouseClickAt(web_contents, 0,
                                blink::WebMouseEvent::Button::kRight,
                                gfx::Point(20, 20));
  read_types_loop.Run();
  ASSERT_EQ(1u, clipboard_ptr->types_callbacks.size());

  // While the main frame's menu build awaits clipboard reads, send a forged
  // touch ShowContextMenu IPC from the cross-site subframe.
  RecordingContextMenuClient subframe_client;
  blink::UntrustworthyContextMenuParams child_params;
  child_params.source_type = ui::mojom::MenuSourceType::kLongPress;
  child_params.selection_text = u"sample_data";
  {
    content::ContextMenuInterceptor child_interceptor(child_rfh);
    child_interceptor.GetForwardingInterface()->ShowContextMenu(
        subframe_client.Bind(), child_params);
  }

  std::move(clipboard_ptr->types_callbacks[0]).Run({u"text/plain"});
  ASSERT_EQ(1u, clipboard_ptr->formats_callbacks.size());
  std::move(clipboard_ptr->formats_callbacks[0])
      .Run({ui::ClipboardFormatType::PlainTextType()});

  menu_observer.WaitForMenuOpenAndClose();
  WebContents* new_tab = add_tab.Wait();
  EXPECT_TRUE(content::WaitForLoadStop(new_tab));
  EXPECT_EQ(embedded_test_server()->GetURL("a.com", "/target?id=42"),
            new_tab->GetLastCommittedURL());

  EXPECT_TRUE(ping_received.Wait());
  subframe_client.FlushForTesting();
  EXPECT_TRUE(subframe_client.custom_actions().empty());
  EXPECT_TRUE(subframe_client.closed_links().empty());
}
#endif  // defined(USE_AURA)

}  // namespace
