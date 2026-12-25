// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/chrome_content_browser_client.h"

#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <list>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "ash/webui/camera_app_ui/url_constants.h"
#include "base/base_paths.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/files/scoped_file.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/json/values_util.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/field_trial.h"
#include "base/metrics/field_trial_params.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/scoped_environment_variable_override.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/gtest_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/scoped_path_override.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/browsing_data/chrome_browsing_data_remover_delegate.h"
#include "chrome/browser/captive_portal/captive_portal_service_factory.h"
#include "chrome/browser/content_settings/cookie_settings_factory.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/content_settings/page_specific_content_settings_delegate.h"
#include "chrome/browser/devtools/features.h"
#include "chrome/browser/enterprise/net/enterprise_proxy_error_service_factory.h"
#include "chrome/browser/enterprise/net/enterprise_proxy_service_factory.h"
#include "chrome/browser/global_features.h"
#include "chrome/browser/media/prefs/capture_device_ranking.h"
#include "chrome/browser/media/webrtc/media_device_salt_service_factory.h"
#include "chrome/browser/search/search.h"
#include "chrome/browser/shell_integration.h"
#include "chrome/browser/signin/chrome_signin_client_factory.h"
#include "chrome/browser/signin/chrome_signin_client_test_util.h"
#include "chrome/browser/ui/startup/google_chrome_scheme_util.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_webui_profile.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_webui_user_profile.h"
#include "chrome/browser/web_applications/web_app_helpers.h"
#include "chrome/browser/webauthn/webauthn_pref_names.h"
#include "chrome/common/buildflags.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/common/chrome_paths_internal.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/browsing_data/content/browsing_data_helper.h"
#include "components/captive_portal/core/buildflags.h"
#include "components/content_settings/browser/page_specific_content_settings.h"
#include "components/content_settings/core/browser/cookie_settings.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/pref_names.h"
#include "components/enterprise/browser/reporting/prefs.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "components/enterprise/net/core/enterprise_proxy_error_data.h"
#include "components/enterprise/net/core/enterprise_proxy_error_service.h"
#include "components/enterprise/net/core/enterprise_proxy_service.h"
#include "components/enterprise/net/core/features.h"
#include "components/enterprise/net/core/mock_enterprise_proxy_service.h"
#include "components/error_page/common/error_page_switches.h"
#include "components/error_page/common/localized_error.h"
#include "components/file_access/scoped_file_access.h"
#include "components/file_access/test/mock_scoped_file_access_delegate.h"
#include "components/grit/components_resources.h"
#include "components/guest_view/buildflags/buildflags.h"
#include "components/media_device_salt/media_device_salt_service.h"
#include "components/network_session_configurator/common/network_switches.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/policy/core/common/schema.h"
#include "components/policy/policy_constants.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/testing_pref_service.h"
#include "components/privacy_sandbox/privacy_sandbox_features.h"
#include "components/search_engines/search_engines_switches.h"
#include "components/site_isolation/features.h"
#include "components/site_isolation/site_isolation_policy.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "components/variations/scoped_variations_ids_provider.h"
#include "components/variations/variations_associated_data.h"
#include "components/version_info/version_info.h"
#include "components/webui/chrome_urls/pref_names.h"
#include "content/public/browser/browsing_data_filter_builder.h"
#include "content/public/browser/browsing_data_remover.h"
#include "content/public/browser/child_process_security_policy.h"
#include "content/public/browser/commit_deferring_condition.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/frame_tree_node_id.h"
#include "content/public/browser/generated_code_cache_settings.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/prefetch_service_delegate.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/security_principal.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/site_isolation_policy.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/browser/web_ui_controller.h"
#include "content/public/browser/webui_config.h"
#include "content/public/common/alternative_error_page_override_info.mojom.h"
#include "content/public/common/buildflags.h"
#include "content/public/common/child_process_id.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "content/public/common/url_constants.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/mock_navigation_handle.h"
#include "content/public/test/mock_navigation_throttle_registry.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/scoped_web_ui_controller_factory_registration.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_web_contents_factory.h"
#include "content/public/test/test_web_ui.h"
#include "content/public/test/web_contents_tester.h"
#include "crypto/crypto_buildflags.h"
#include "extensions/buildflags/buildflags.h"
#include "google_apis/gaia/gaia_id.h"
#include "media/base/media_switches.h"
#include "media/media_buildflags.h"
#include "net/base/url_util.h"
#include "net/cookies/site_for_cookies.h"
#include "net/log/net_log.h"
#include "net/log/net_log_event_type.h"
#include "net/log/net_log_source_type.h"
#include "net/log/net_log_with_source.h"
#include "net/log/test_net_log.h"
#include "net/ssl/ssl_info.h"
#include "net/test/cert_test_util.h"
#include "net/test/test_data_directory.h"
#include "pdf/buildflags.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/mojom/fetch_api.mojom-shared.h"
#include "services/network/test/test_network_context.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/loader/url_loader_throttle.h"
#include "third_party/blink/public/common/renderer_preferences/renderer_preferences.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/common/switches.h"
#include "third_party/blink/public/common/web_preferences/web_preferences.h"
#include "ui/base/ui_base_features.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

#if BUILDFLAG(IS_WIN)
#include "chrome/browser/permissions/system/mock_platform_handle.h"
#include "chrome/browser/permissions/system/system_permission_settings.h"
#include "components/app_launch_prefetch/app_launch_prefetch.h"
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "extensions/common/switches.h"
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#if BUILDFLAG(ENABLE_SEPARATE_RENDERER_BINARY)
#include "base/auto_reset.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "chrome/browser/performance_manager/public/dll_pre_read_policy_win.h"
#include "components/startup_metric_utils/common/preread_experiment_group.h"
#include "components/startup_metric_utils/common/startup_metric_utils.h"
#endif  // BUILDFLAG(ENABLE_SEPARATE_RENDERER_BINARY)
#endif  // BUILDFLAG(IS_WIN)

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/picture_in_picture/auto_picture_in_picture_tab_helper.h"
#include "chrome/browser/ui/chrome_pages.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/browser/web_applications/test/web_app_test_utils.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/browser/web_applications/web_app_registrar.h"
#include "chrome/browser/web_applications/web_app_utils.h"
#include "components/password_manager/core/common/password_manager_features.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "media/base/picture_in_picture_events_info.h"
#include "third_party/blink/public/mojom/installedapp/related_application.mojom.h"
#include "ui/base/page_transition_types.h"
#else
#include "base/system/sys_info.h"
#endif

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX)
#include "base/files/file_util.h"
#include "base/version.h"
#include "chrome/browser/child_module/child_module_manager.h"
#include "chrome/browser/child_module/child_module_paths.h"
#include "chrome/browser/child_module/features.h"
#include "chrome/common/child_module/child_module_helper.h"
#include "chrome/common/chrome_constants.h"
#include "content/public/browser/child_process_host.h"
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(ENABLE_CAPTIVE_PORTAL_DETECTION)
#include "components/captive_portal/content/captive_portal_tab_helper.h"
#endif

#if BUILDFLAG(ENTERPRISE_DATA_CONTROLS)
#include "chrome/browser/enterprise/data_protection/paste_allowed_request.h"
#include "content/public/browser/clipboard_types.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/clipboard_metadata.h"
#include "ui/base/clipboard/test/test_clipboard.h"
#endif  // BUILDFLAG(ENTERPRISE_DATA_CONTROLS)

#if BUILDFLAG(IS_ANDROID)
#include "base/location.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/android/chrome_window_color_provider_delegate.h"
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/android/tab_web_contents_delegate_android.h"
#include "chrome/browser/android/web_contents_theme_client.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "components/actor/core/actor_surface.h"
#include "ui/android/window_android.h"
#include "ui/color/color_provider_key.h"

#if BUILDFLAG(ENABLE_GUEST_VIEW) && !BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "chrome/browser/android/guest_view/chrome_guest_view_manager_delegate.h"
#include "components/guest_view/browser/slim_web_view/slim_web_view_guest.h"  // nogncheck
#include "components/guest_view/browser/test_guest_view_manager.h"
#endif  // BUILDFLAG(ENABLE_GUEST_VIEW)  && !BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_features.h"
#include "ash/constants/webui_url_constants.h"
#include "ash/webui/help_app_ui/url_constants.h"
#include "ash/webui/media_app_ui/url_constants.h"
#include "ash/webui/print_management/url_constants.h"
#include "ash/webui/recorder_app_ui/url_constants.h"
#include "ash/webui/scanning/url_constants.h"
#include "ash/webui/shortcut_customization_ui/url_constants.h"
#include "chrome/browser/ash/system_web_apps/apps/help_app/help_app_untrusted_ui_config.h"
#include "chrome/browser/ash/system_web_apps/apps/media_app/media_app_guest_ui_config.h"
#include "chrome/browser/ash/system_web_apps/apps/terminal_ui.h"
#include "chrome/browser/ash/system_web_apps/test_support/test_system_web_app_manager.h"
#include "chrome/browser/policy/system_features_disable_list_policy_handler.h"
#include "chromeos/ash/components/browser_context_helper/browser_context_types.h"
#include "chromeos/ash/components/dbus/debug_daemon/debug_daemon_client.h"
#include "chromeos/components/kiosk/kiosk_test_utils.h"
#include "chromeos/components/kiosk/kiosk_utils.h"
#include "components/account_id/account_id.h"
#include "components/metrics/metrics_state_manager.h"
#include "components/metrics/startup_visibility.h"
#include "components/metrics/test/test_enabled_state_provider.h"
#include "components/user_manager/fake_user_manager.h"
#include "components/user_manager/scoped_user_manager.h"
#include "components/variations/service/test_variations_service.h"
#include "google_apis/api_key_cache.h"
#include "google_apis/default_api_keys.h"
#include "google_apis/google_api_keys.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(ENABLE_EXTENSIONS)
#include "chrome/browser/web_applications/web_app.h"
#include "chrome/common/extensions/extension_constants.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "content/public/browser/storage_partition_config.h"
#include "extensions/browser/mime_handler/mime_handler_stream_delegate.h"
#include "extensions/browser/mime_handler/mime_handler_stream_manager.h"
#include "extensions/browser/mime_handler/mime_handler_test_helpers.h"
#include "extensions/browser/mime_handler/stream_container.h"
#include "extensions/browser/mime_handler/stream_info.h"
#include "extensions/common/extension.h"
#include "services/network/public/cpp/permissions_policy/permissions_policy_declaration.h"
#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "base/memory/scoped_refptr.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "content/public/test/test_utils.h"
#include "extensions/browser/api/web_request/web_request_api.h"
#include "extensions/browser/event_router.h"
#include "extensions/browser/event_router_factory.h"
#include "extensions/browser/extension_config_map.h"
#include "extensions/browser/extension_config_map_factory.h"
#include "extensions/browser/extension_prefs.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/process_map.h"
#include "extensions/browser/script_injection_tracker.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_builder.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/mojom/api_permission_id.mojom-shared.h"
#include "extensions/common/mojom/context_type.mojom.h"
#include "extensions/common/permissions/api_permission_set.h"
#include "extensions/common/permissions/manifest_permission_set.h"
#include "extensions/common/permissions/permission_set.h"
#include "extensions/common/permissions/permissions_data.h"
#include "extensions/common/url_pattern_set.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/base/filename_util.h"
#include "net/base/net_errors.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "services/network/public/mojom/url_loader.mojom.h"
#include "services/network/public/mojom/url_loader_factory.mojom.h"
#include "services/network/test/test_url_loader_client.h"
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

#if BUILDFLAG(ENABLE_PDF)
#include "content/public/test/mock_navigation_handle.h"
#endif  // BUILDFLAG(ENABLE_PDF)

#if BUILDFLAG(ENABLE_LIBRARY_CDMS)
#include "mojo/public/cpp/bindings/generic_pending_receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/metrics/public/mojom/ukm_interface.mojom.h"
#endif  // BUILDFLAG(ENABLE_LIBRARY_CDMS)

using ::content::BrowsingDataFilterBuilder;
using ::testing::_;
using ::testing::IsEmpty;
using ::testing::IsFalse;
using ::testing::IsTrue;
using ::testing::Not;
using ::testing::NotNull;

#if BUILDFLAG(ENABLE_PDF)
using ::testing::NiceMock;
using ::testing::Return;
#endif  // BUILDFLAG(ENABLE_PDF)

class ChromeContentBrowserClientTest : public testing::Test {
 public:
#if BUILDFLAG(IS_CHROMEOS)
  ChromeContentBrowserClientTest()
      : test_system_web_app_manager_creator_(base::BindRepeating(
            &ChromeContentBrowserClientTest::CreateSystemWebAppManager,
            base::Unretained(this))) {
    if (!ash::DebugDaemonClient::Get()) {
      ash::DebugDaemonClient::InitializeFake();
      initialized_debug_daemon_client_ = true;
    }
  }
#else
  ChromeContentBrowserClientTest() = default;
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_CHROMEOS)
  ~ChromeContentBrowserClientTest() override {
    if (initialized_debug_daemon_client_) {
      ash::DebugDaemonClient::Shutdown();
    }
  }
#endif

 protected:
#if BUILDFLAG(IS_CHROMEOS)
  std::unique_ptr<KeyedService> CreateSystemWebAppManager(Profile* profile) {
    // Unit tests need SWAs from production. Creates real SystemWebAppManager
    // instead of `TestSystemWebAppManager::BuildDefault()` for
    // `TestingProfile`.
    auto swa_manager = std::make_unique<ash::SystemWebAppManager>(
        TestingBrowserProcess::GetGlobal()
            ->GetFeatures()
            ->application_locale_storage(),
        profile);
    return swa_manager;
  }
  // The custom manager creator should be constructed before `TestingProfile`.
  ash::TestSystemWebAppManagerCreator test_system_web_app_manager_creator_;
  bool initialized_debug_daemon_client_ = false;
#endif  // BUILDFLAG(IS_CHROMEOS)

  TestingProfile* profile() { return &profile_; }

  content::BrowserTaskEnvironment task_environment_;
  TestingProfile profile_;
};

#if BUILDFLAG(IS_WIN)
TEST_F(ChromeContentBrowserClientTest, RecordsCameraPermissionCacheReadiness) {
  using system_permission_settings::SystemPermission;

  testing::StrictMock<system_permission_settings::MockPlatformHandle> handle;
  system_permission_settings::SetInstanceForTesting(&handle);
  base::ScopedClosureRunner reset_handle(base::BindOnce(
      &system_permission_settings::SetInstanceForTesting, nullptr));
  ChromeContentBrowserClient client;

  struct TestCase {
    SystemPermission permission;
    bool cache_initialized;
  };
  const TestCase cases[] = {
      {SystemPermission::kNotDetermined, false},
      {SystemPermission::kNotDetermined, true},
      {SystemPermission::kAllowed, true},
      {SystemPermission::kDenied, true},
  };
  for (const auto& test_case : cases) {
    SCOPED_TRACE(static_cast<int>(test_case.permission));
    SCOPED_TRACE(test_case.cache_initialized);
    base::HistogramTester histograms;
    const bool allowed = test_case.permission == SystemPermission::kAllowed;
    EXPECT_CALL(handle, HasInitializedPermissionState(
                            ContentSettingsType::MEDIASTREAM_CAMERA))
        .WillOnce(testing::Return(test_case.cache_initialized));
    EXPECT_CALL(handle, IsAllowed(ContentSettingsType::MEDIASTREAM_CAMERA))
        .WillOnce(testing::Return(allowed));
    if (!allowed) {
      EXPECT_CALL(handle, IsDenied(ContentSettingsType::MEDIASTREAM_CAMERA))
          .WillOnce(testing::Return(test_case.permission ==
                                    SystemPermission::kDenied));
    }

    EXPECT_EQ(client.SystemMayPromptForVideoCapture(),
              test_case.permission == SystemPermission::kNotDetermined);
    histograms.ExpectUniqueSample(
        "Media.VideoCapture.Win.CameraPermissionCacheInitialized",
        test_case.cache_initialized, 1);
    testing::Mock::VerifyAndClearExpectations(&handle);
  }
}
#endif

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
using ChromeContentBrowserClientIsPopupBypassAllowedTest =
    ChromeRenderViewHostTestHarness;

// Tests that an extension process is allowed to bypass the popup blocker.
TEST_F(ChromeContentBrowserClientIsPopupBypassAllowedTest, ExtensionProcess) {
  ChromeContentBrowserClient client;
  NavigateAndCommit(GURL("https://example.com"));
  EXPECT_FALSE(client.IsPopupBypassAllowed(main_rfh()));

  auto* process_map = extensions::ProcessMap::Get(profile());
  ASSERT_TRUE(process_map);

  scoped_refptr<const extensions::Extension> extension =
      extensions::ExtensionBuilder("Test").Build();
  process_map->Insert(extension->id(), main_rfh()->GetProcess()->GetID());
  extensions::ExtensionRegistry::Get(profile())->AddEnabled(extension);

  EXPECT_TRUE(client.IsPopupBypassAllowed(main_rfh()));
}

// Tests that a privileged hosted app is allowed to bypass the popup blocker.
TEST_F(ChromeContentBrowserClientIsPopupBypassAllowedTest, PrivilegedWebPage) {
  ChromeContentBrowserClient client;
  NavigateAndCommit(GURL("https://example.com"));
  EXPECT_FALSE(client.IsPopupBypassAllowed(main_rfh()));

  scoped_refptr<const extensions::Extension> hosted_app =
      extensions::ExtensionBuilder("Hosted App")
          .SetManifestKey(
              "app", base::DictValue().Set("urls", base::ListValue().Append(
                                                       "http://example.com/")))
          .Build();

  extensions::ExtensionRegistry::Get(profile())->AddEnabled(hosted_app);
  auto* process_map = extensions::ProcessMap::Get(profile());
  process_map->Insert(hosted_app->id(), main_rfh()->GetProcess()->GetID());

  EXPECT_TRUE(client.IsPopupBypassAllowed(main_rfh()));
}

// Tests that a process where an extension ran a content script is allowed to
// bypass the popup blocker.
TEST_F(ChromeContentBrowserClientIsPopupBypassAllowedTest, ContentScript) {
  ChromeContentBrowserClient client;
  NavigateAndCommit(GURL("https://example.com"));
  EXPECT_FALSE(client.IsPopupBypassAllowed(main_rfh()));

  auto* process_map = extensions::ProcessMap::Get(profile());
  ASSERT_TRUE(process_map);

  scoped_refptr<const extensions::Extension> extension =
      extensions::ExtensionBuilder("Test").Build();

  extensions::ScriptInjectionTracker::
      AddExtensionThatRanContentScriptsInProcessForTesting(
          *main_rfh()->GetProcess(), extension->id());

  EXPECT_TRUE(client.IsPopupBypassAllowed(main_rfh()));
}

// Tests that a normal web page is not allowed to bypass the popup blocker.
TEST_F(ChromeContentBrowserClientIsPopupBypassAllowedTest, NormalWebPage) {
  ChromeContentBrowserClient client;
  NavigateAndCommit(GURL("https://example.com"));
  EXPECT_FALSE(client.IsPopupBypassAllowed(main_rfh()));
}

class ChromeContentBrowserClientShouldPreconnectNavigationTest
    : public ChromeRenderViewHostTestHarness {
 public:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    extensions::EventRouterFactory::GetInstance()->SetTestingFactory(
        profile(), base::BindRepeating([](content::BrowserContext* context)
                                           -> std::unique_ptr<KeyedService> {
          return std::make_unique<extensions::EventRouter>(
              context, extensions::ExtensionPrefs::Get(context));
        }));
    extensions::WebRequestAPI::GetFactoryInstance()->SetTestingFactoryAndUse(
        profile(), base::BindRepeating([](content::BrowserContext* context)
                                           -> std::unique_ptr<KeyedService> {
          return std::make_unique<extensions::WebRequestAPI>(context);
        }));
    NavigateAndCommit(GURL("https://example.com"));
  }
  scoped_refptr<const extensions::Extension> LoadExtensionWithPermissions(
      const std::string& name,
      std::initializer_list<std::string> permissions) {
    extensions::ExtensionBuilder builder(name);
    for (const std::string& perm : permissions) {
      builder.AddAPIPermission(perm);
    }
    auto ext = builder.Build();
    extensions::ExtensionRegistry::Get(profile())->AddEnabled(ext);
    extensions::ExtensionRegistry::Get(profile())->TriggerOnLoaded(ext.get());
    return ext;
  }
};

TEST_F(ChromeContentBrowserClientShouldPreconnectNavigationTest,
       PassiveWebRequestAllowsPreconnectWhenEnabled) {
  ChromeContentBrowserClient client;
  ASSERT_TRUE(client.ShouldPreconnectNavigation(main_rfh()));
  LoadExtensionWithPermissions("Passive", {"webRequest"});

  {
    base::test::ScopedFeatureList off;
    off.InitAndDisableFeature(
        features::kOptimizeWebRequestProxyForNavigationPreconnect);
    EXPECT_FALSE(client.ShouldPreconnectNavigation(main_rfh()));
  }

  base::test::ScopedFeatureList on(
      features::kOptimizeWebRequestProxyForNavigationPreconnect);
  EXPECT_TRUE(client.ShouldPreconnectNavigation(main_rfh()));
}

TEST_F(ChromeContentBrowserClientShouldPreconnectNavigationTest,
       BlockingWebRequestAndRuntimePermissionChanges) {
  base::test::ScopedFeatureList on(
      features::kOptimizeWebRequestProxyForNavigationPreconnect);
  ChromeContentBrowserClient client;

  auto ext = LoadExtensionWithPermissions("Passive", {"webRequest"});
  EXPECT_TRUE(client.ShouldPreconnectNavigation(main_rfh()));

  auto set_apis =
      [&](std::initializer_list<extensions::mojom::APIPermissionID> ids) {
        extensions::APIPermissionSet apis;
        for (auto id : ids) {
          apis.insert(id);
        }
        ext->permissions_data()->SetPermissions(
            std::make_unique<extensions::PermissionSet>(
                std::move(apis), extensions::ManifestPermissionSet(),
                extensions::URLPatternSet(), extensions::URLPatternSet()),
            std::make_unique<extensions::PermissionSet>());
      };

  set_apis({extensions::mojom::APIPermissionID::kWebRequest,
            extensions::mojom::APIPermissionID::kWebRequestBlocking});
  EXPECT_FALSE(client.ShouldPreconnectNavigation(main_rfh()));

  set_apis({extensions::mojom::APIPermissionID::kWebRequest});
  EXPECT_TRUE(client.ShouldPreconnectNavigation(main_rfh()));
}

TEST_F(ChromeContentBrowserClientShouldPreconnectNavigationTest,
       ForceProxyDisablesPreconnect) {
  base::test::ScopedFeatureList on(
      features::kOptimizeWebRequestProxyForNavigationPreconnect);
  ChromeContentBrowserClient client;

  {
    base::test::ScopedFeatureList force(
        extensions_features::kForceWebRequestProxyForTest);
    EXPECT_FALSE(client.ShouldPreconnectNavigation(main_rfh()));
  }

  auto* web_request_api =
      extensions::BrowserContextKeyedAPIFactory<extensions::WebRequestAPI>::Get(
          profile());
  ASSERT_TRUE(web_request_api);
  web_request_api->ForceProxyForTesting();
  EXPECT_FALSE(client.ShouldPreconnectNavigation(main_rfh()));
}

TEST_F(ChromeContentBrowserClientShouldPreconnectNavigationTest,
       DeclarativeNetRequestDisablesPreconnect) {
  base::test::ScopedFeatureList on(
      features::kOptimizeWebRequestProxyForNavigationPreconnect);
  ChromeContentBrowserClient client;
  LoadExtensionWithPermissions("DNR", {"declarativeNetRequest"});
  EXPECT_FALSE(client.ShouldPreconnectNavigation(main_rfh()));
}

#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

// Check that chrome-native: URLs do not assign a site for their
// SiteInstances. This works because `kChromeNativeScheme` is registered as an
// empty document scheme in ChromeContentClient.
TEST_F(ChromeContentBrowserClientTest, ShouldAssignSiteForURL) {
  EXPECT_FALSE(content::SiteInstance::ShouldAssignSiteForURL(
      GURL("chrome-native://test")));
  EXPECT_TRUE(content::SiteInstance::ShouldAssignSiteForURL(
      GURL("http://www.google.com")));
  EXPECT_TRUE(content::SiteInstance::ShouldAssignSiteForURL(
      GURL("https://www.google.com")));
}

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_ANDROID)
// The OutOfProcessSystemDnsResolutionEnabled policy->pref mapping is covered
// by components/policy/test/data/pref_mapping/
// OutOfProcessSystemDnsResolutionEnabled.json. This checks the getter uses
// the pref.
TEST_F(ChromeContentBrowserClientTest,
       ShouldRunOutOfProcessSystemDnsResolution) {
  ChromeContentBrowserClient client;
  PrefService* local_state =
      TestingBrowserProcess::GetGlobal()->GetTestingLocalState();

  // Default (pref unset) follows the content client's default.
  content::ContentBrowserClient base_client;
  EXPECT_EQ(base_client.ShouldRunOutOfProcessSystemDnsResolution(),
            client.ShouldRunOutOfProcessSystemDnsResolution());

  local_state->SetBoolean(prefs::kOutOfProcessSystemDnsResolutionEnabled, true);
  EXPECT_TRUE(client.ShouldRunOutOfProcessSystemDnsResolution());

  local_state->SetBoolean(prefs::kOutOfProcessSystemDnsResolutionEnabled,
                          false);
  EXPECT_FALSE(client.ShouldRunOutOfProcessSystemDnsResolution());
}
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_ANDROID)

using ChromeContentBrowserClientTestWithWebContents =
    ChromeRenderViewHostTestHarness;

#if !BUILDFLAG(IS_ANDROID)
// TODO(crbug.com/40447789): Remove the need for
// ShouldStayInParentProcessForNTP()
//    and associated test.
TEST_F(ChromeContentBrowserClientTest, ShouldStayInParentProcessForNTP) {
  ChromeContentBrowserClient client;
  // Remote 3P NTPs effectively have a URL chrome-search://remote-ntp. This
  // is so an iframe with the src of chrome-search://most-visited/title.html can
  // be embedded within the remote NTP.
  scoped_refptr<content::SiteInstance> site_instance =
      content::SiteInstance::CreateForURL(profile(),
                                          GURL("chrome-search://remote-ntp"));
  EXPECT_TRUE(client.ShouldStayInParentProcessForNTP(
      GURL("chrome-search://most-visited/title.html"),
      site_instance->GetSecurityPrincipal().GetDeprecatedSiteURL()));

  // Only the most visited tiles host is allowed to stay in the 3P NTP.
  EXPECT_FALSE(client.ShouldStayInParentProcessForNTP(
      GURL("chrome-search://foo/"),
      site_instance->GetSecurityPrincipal().GetDeprecatedSiteURL()));
  EXPECT_FALSE(client.ShouldStayInParentProcessForNTP(
      GURL("chrome://new-tab-page"),
      site_instance->GetSecurityPrincipal().GetDeprecatedSiteURL()));

  site_instance = content::SiteInstance::CreateForURL(
      profile(), GURL("chrome://new-tab-page"));

  // chrome://new-tab-page is an NTP replacing local-ntp and supports OOPIFs.
  // ShouldStayInParentProcessForNTP() should only return true for NTPs hosted
  // under the chrome-search: scheme.
  EXPECT_FALSE(client.ShouldStayInParentProcessForNTP(
      GURL("chrome://new-tab-page"),
      site_instance->GetSecurityPrincipal().GetDeprecatedSiteURL()));

  // For now, we also allow chrome-search://most-visited to stay in 1P NTP,
  // chrome://new-tab-page.  We should consider tightening this to only allow
  // most-visited tiles to stay in 3P NTP.
  EXPECT_TRUE(client.ShouldStayInParentProcessForNTP(
      GURL("chrome-search://most-visited"),
      site_instance->GetSecurityPrincipal().GetDeprecatedSiteURL()));
}

TEST_F(ChromeContentBrowserClientTest, OverrideNavigationParams) {
  ChromeContentBrowserClient client;
  ui::PageTransition transition;
  bool is_renderer_initiated;
  content::Referrer referrer;
  std::optional<url::Origin> initiator_origin;
  const url::Origin kInitiator =
      url::Origin::Create(GURL("https://www.example.com"));
  const content::Referrer kReferrer(GURL("https://www.example.com/page"),
                                    network::mojom::ReferrerPolicy::kDefault);

  // Link transition from a remote NTP process is rewritten to AUTO_BOOKMARK
  // so the destination contributes to TopSites segments, matching native
  // NTP tile-click behavior. Other fields are intentionally left
  // untouched.
  GURL remote_ntp_url("chrome-search://remote-ntp");
  transition = ui::PAGE_TRANSITION_LINK;
  is_renderer_initiated = true;
  referrer = kReferrer;
  initiator_origin = kInitiator;
  client.OverrideNavigationParams(remote_ntp_url, &transition,
                                  &is_renderer_initiated, &referrer,
                                  &initiator_origin);
  EXPECT_TRUE(ui::PageTransitionCoreTypeIs(ui::PAGE_TRANSITION_AUTO_BOOKMARK,
                                           transition));
  EXPECT_TRUE(is_renderer_initiated);
  EXPECT_EQ(kReferrer.url, referrer.url);
  EXPECT_EQ(kInitiator, initiator_origin);

  // Same for a chrome:// NTP.
  transition = ui::PAGE_TRANSITION_LINK;
  is_renderer_initiated = true;
  referrer = kReferrer;
  initiator_origin = kInitiator;
  client.OverrideNavigationParams(chrome::ChromeUINewTabPageURLAsGURL(),
                                  &transition, &is_renderer_initiated,
                                  &referrer, &initiator_origin);
  EXPECT_TRUE(ui::PageTransitionCoreTypeIs(ui::PAGE_TRANSITION_AUTO_BOOKMARK,
                                           transition));
  EXPECT_TRUE(is_renderer_initiated);
  EXPECT_EQ(kReferrer.url, referrer.url);
  EXPECT_EQ(kInitiator, initiator_origin);

  // No change for transitions that are not PAGE_TRANSITION_LINK.
  transition = ui::PAGE_TRANSITION_TYPED;
  client.OverrideNavigationParams(chrome::ChromeUINewTabPageURLAsGURL(),
                                  &transition, &is_renderer_initiated,
                                  &referrer, &initiator_origin);
  EXPECT_TRUE(
      ui::PageTransitionCoreTypeIs(ui::PAGE_TRANSITION_TYPED, transition));

  // No change for transitions from a non-NTP page.
  GURL example_url("https://www.example.com");
  transition = ui::PAGE_TRANSITION_LINK;
  client.OverrideNavigationParams(example_url, &transition,
                                  &is_renderer_initiated, &referrer,
                                  &initiator_origin);
  EXPECT_TRUE(
      ui::PageTransitionCoreTypeIs(ui::PAGE_TRANSITION_LINK, transition));
}
#endif  // !BUILDFLAG(IS_ANDROID)

// Test that automatic beacon credentials (automatic beacons sent with cookie
// data) are disallowed if the 3PCs are blocked.
TEST_F(ChromeContentBrowserClientTestWithWebContents,
       AutomaticBeaconCredentials) {
  ChromeContentBrowserClient client;

  EXPECT_TRUE(client.AreDeprecatedAutomaticBeaconCredentialsAllowed(
      profile(), GURL("a.test"), url::Origin::Create(GURL("c.test"))));
  profile()->GetPrefs()->SetInteger(
      prefs::kCookieControlsMode,
      static_cast<int>(content_settings::CookieControlsMode::kBlockThirdParty));
  EXPECT_FALSE(client.AreDeprecatedAutomaticBeaconCredentialsAllowed(
      profile(), GURL("a.test"), url::Origin::Create(GURL("c.test"))));
}

TEST_F(ChromeContentBrowserClientTest, AllowWorkerStorageAccess) {
  ChromeContentBrowserClient client;
  const GURL first_party_url("https://a.test/");
  const GURL third_party_url("https://b.test/");
  const blink::StorageKey first_party_key =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(first_party_url));
  const blink::StorageKey partitioned_key = blink::StorageKey::Create(
      url::Origin::Create(third_party_url), net::SchemefulSite(first_party_url),
      blink::mojom::AncestorChainBit::kCrossSite);

  // 1. First-party context should be allowed.
  EXPECT_TRUE(client.AllowWorkerCacheStorage(first_party_url, profile(), {},
                                             first_party_key));
  EXPECT_TRUE(client.AllowWorkerIndexedDB(first_party_url, profile(), {},
                                          first_party_key));

  // 2. Partitioned third-party context with default settings should be allowed.
  EXPECT_TRUE(client.AllowWorkerCacheStorage(third_party_url, profile(), {},
                                             partitioned_key));
  EXPECT_TRUE(client.AllowWorkerIndexedDB(third_party_url, profile(), {},
                                          partitioned_key));

  // 3. Partitioned third-party context with 3P cookies blocked should still be
  // allowed because partitioned storage is allowed by default.
  profile()->GetPrefs()->SetInteger(
      prefs::kCookieControlsMode,
      static_cast<int>(content_settings::CookieControlsMode::kBlockThirdParty));
  EXPECT_TRUE(client.AllowWorkerCacheStorage(third_party_url, profile(), {},
                                             partitioned_key));
  EXPECT_TRUE(client.AllowWorkerIndexedDB(third_party_url, profile(), {},
                                          partitioned_key));

  // 4. If cookies/storage are explicitly blocked for the third-party origin,
  // worker storage access should be blocked.
  CookieSettingsFactory::GetForProfile(profile())->SetCookieSetting(
      third_party_url, CONTENT_SETTING_BLOCK);
  EXPECT_FALSE(client.AllowWorkerCacheStorage(third_party_url, profile(), {},
                                              partitioned_key));
  EXPECT_FALSE(client.AllowWorkerIndexedDB(third_party_url, profile(), {},
                                           partitioned_key));
}

using TestEnterpriseProxyService = enterprise_net::MockEnterpriseProxyService;

TEST_F(ChromeContentBrowserClientTest,
       GetAlternativeErrorPageOverrideInfo_EnterpriseProxyError) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {enterprise_net::kEnableDynamicRouteFetching,
       enterprise_net::kEnterpriseProxyErrorHandling},
      {});

  EnterpriseProxyServiceFactory::GetInstance()->SetTestingFactory(
      profile(), base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
        return std::make_unique<TestEnterpriseProxyService>();
      }));
  EnterpriseProxyErrorServiceFactory::GetInstance()->SetTestingFactory(
      profile(), base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
        Profile* p = Profile::FromBrowserContext(context);
        return std::make_unique<enterprise_net::EnterpriseProxyErrorService>(
            EnterpriseProxyServiceFactory::GetForProfile(p));
      }));

  auto* error_service =
      static_cast<enterprise_net::EnterpriseProxyErrorService*>(
          EnterpriseProxyErrorServiceFactory::GetForProfile(profile()));
  ASSERT_TRUE(error_service);

  ChromeContentBrowserClient client;
  content::MockNavigationHandle navigation_handle(
      GURL("https://target.example.com/test"), /*render_frame_host=*/nullptr);

  // Without disguised error recorded, returns nullptr.
  EXPECT_FALSE(client.GetAlternativeErrorPageOverrideInfo(
      navigation_handle, /*render_frame_host=*/nullptr, profile(),
      net::ERR_PROXY_AUTH_REQUESTED));

  net::RecordingNetLogObserver observer;
  net::NetLogWithSource net_log = net::NetLogWithSource::Make(
      net::NetLog::Get(), net::NetLogSourceType::ENTERPRISE_PROXY_SERVICE);

  // Record disguised error.
  error_service->RecordDisguisedError(
      navigation_handle.GetNavigationId(),
      enterprise_net::EnterpriseProxyErrorData(
          GURL("https://target.example.com/test"),
          GURL("https://proxy.example.com:443"), 403),
      net_log);

  auto saved_entries = observer.GetEntriesWithType(
      net::NetLogEventType::ENTERPRISE_PROXY_DISGUISED_ERROR_SAVED);
  ASSERT_EQ(1u, saved_entries.size());
  EXPECT_EQ(net_log.source().id, saved_entries[0].source.id);
  EXPECT_EQ(base::NumberToString(navigation_handle.GetNavigationId()),
            *saved_entries[0].params.FindString("navigation_id"));
  EXPECT_EQ("https://target.example.com/test",
            *saved_entries[0].params.FindString("destination_url"));
  EXPECT_EQ("https://proxy.example.com/",
            *saved_entries[0].params.FindString("proxy_url"));
  EXPECT_EQ(403, saved_entries[0].params.FindInt("error_code"));

  auto info = client.GetAlternativeErrorPageOverrideInfo(
      navigation_handle, /*render_frame_host=*/nullptr, profile(),
      net::ERR_PROXY_AUTH_REQUESTED);

  ASSERT_TRUE(info);
  EXPECT_EQ(info->resource_id,
            static_cast<uint32_t>(IDR_ENTERPRISE_PROXY_ERROR_PAGE_HTML));
  auto override_param = info->alternative_error_page_params.FindBool(
      error_page::kOverrideErrorPage);
  ASSERT_TRUE(override_param.has_value());
  EXPECT_TRUE(*override_param);

  auto is_enterprise_error =
      info->alternative_error_page_params.FindBool("is_enterprise_proxy_error");
  ASSERT_TRUE(is_enterprise_error.has_value());
  EXPECT_TRUE(*is_enterprise_error);

  const auto* destination_url =
      info->alternative_error_page_params.FindString("destination_url");
  ASSERT_TRUE(destination_url);
  EXPECT_EQ(*destination_url, "https://target.example.com/test");

  const auto* proxy_url =
      info->alternative_error_page_params.FindString("proxy_url");
  ASSERT_TRUE(proxy_url);
  EXPECT_EQ(*proxy_url, "https://proxy.example.com/");

  const auto* error_code =
      info->alternative_error_page_params.FindString("error_code");
  ASSERT_TRUE(error_code);
  EXPECT_EQ(*error_code, "403");
}

TEST_F(
    ChromeContentBrowserClientTest,
    GetAlternativeErrorPageOverrideInfo_EnterpriseProxyError_FeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {enterprise_net::kEnableDynamicRouteFetching},
      {enterprise_net::kEnterpriseProxyErrorHandling});

  EnterpriseProxyServiceFactory::GetInstance()->SetTestingFactory(
      profile(), base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
        return std::make_unique<TestEnterpriseProxyService>();
      }));
  EnterpriseProxyErrorServiceFactory::GetInstance()->SetTestingFactory(
      profile(), base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
        Profile* p = Profile::FromBrowserContext(context);
        return std::make_unique<enterprise_net::EnterpriseProxyErrorService>(
            EnterpriseProxyServiceFactory::GetForProfile(p));
      }));

  auto* error_service =
      static_cast<enterprise_net::EnterpriseProxyErrorService*>(
          EnterpriseProxyErrorServiceFactory::GetForProfile(profile()));
  ASSERT_TRUE(error_service);

  ChromeContentBrowserClient client;
  content::MockNavigationHandle navigation_handle(
      GURL("https://target.example.com/test"), /*render_frame_host=*/nullptr);

  net::RecordingNetLogObserver observer;
  net::NetLogWithSource net_log = net::NetLogWithSource::Make(
      net::NetLog::Get(), net::NetLogSourceType::ENTERPRISE_PROXY_SERVICE);

  error_service->RecordDisguisedError(
      navigation_handle.GetNavigationId(),
      enterprise_net::EnterpriseProxyErrorData(
          GURL("https://target.example.com/test"),
          GURL("https://proxy.example.com:443"), 403),
      net_log);

  auto saved_entries = observer.GetEntriesWithType(
      net::NetLogEventType::ENTERPRISE_PROXY_DISGUISED_ERROR_SAVED);
  ASSERT_EQ(1u, saved_entries.size());
  EXPECT_EQ(net_log.source().id, saved_entries[0].source.id);
  EXPECT_EQ(base::NumberToString(navigation_handle.GetNavigationId()),
            *saved_entries[0].params.FindString("navigation_id"));

  EXPECT_FALSE(client.GetAlternativeErrorPageOverrideInfo(
      navigation_handle, /*render_frame_host=*/nullptr, profile(),
      net::ERR_PROXY_AUTH_REQUESTED));
}

// Desktop Auto-Pip feature only.
#if !BUILDFLAG(IS_ANDROID)

TEST_F(ChromeContentBrowserClientTestWithWebContents,
       GetAutoPipInfo_AutoPipReason) {
  ChromeContentBrowserClient client;

  tabs::MockTabInterface mock_tab;
  tabs::TabLookupFromWebContents::CreateForWebContents(web_contents(),
                                                       &mock_tab);
  AutoPictureInPictureTabHelper tab_helper_instance(mock_tab, web_contents());
  auto* tab_helper =
      AutoPictureInPictureTabHelper::FromWebContents(web_contents());
  ASSERT_NE(nullptr, tab_helper);
  EXPECT_EQ(media::PictureInPictureEventsInfo::AutoPipReason::kUnknown,
            client.GetAutoPipInfo(*web_contents()).auto_pip_reason);

  tab_helper->set_auto_pip_trigger_reason_for_testing(
      media::PictureInPictureEventsInfo::AutoPipReason::kVideoConferencing);
  EXPECT_EQ(
      media::PictureInPictureEventsInfo::AutoPipReason::kVideoConferencing,
      client.GetAutoPipInfo(*web_contents()).auto_pip_reason);

  tab_helper->set_auto_pip_trigger_reason_for_testing(
      media::PictureInPictureEventsInfo::AutoPipReason::kMediaPlayback);
  EXPECT_EQ(media::PictureInPictureEventsInfo::AutoPipReason::kMediaPlayback,
            client.GetAutoPipInfo(*web_contents()).auto_pip_reason);

  tab_helper->set_auto_pip_trigger_reason_for_testing(
      media::PictureInPictureEventsInfo::AutoPipReason::kBrowserInitiated);
  EXPECT_EQ(media::PictureInPictureEventsInfo::AutoPipReason::kBrowserInitiated,
            client.GetAutoPipInfo(*web_contents()).auto_pip_reason);
}

#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_CHROMEOS)

class ChromeContentBrowserClientKioskTest
    : public ChromeRenderViewHostTestHarness {
 public:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    chromeos::SetUpFakeChromeAppKioskSession(
        "test@kiosk-apps.device-local.localhost");
    ASSERT_TRUE(chromeos::IsKioskSession());
  }
};

TEST_F(ChromeContentBrowserClientKioskTest,
       BackForwardCacheIsDisallowedForCacheControlNoStorePageWhenInKioskMode) {
  ChromeContentBrowserClient client;
  ASSERT_FALSE(
      client.ShouldAllowBackForwardCacheForCacheControlNoStorePage(profile()));
}

TEST_F(ChromeContentBrowserClientTest, CanUseFileSystemCustomData) {
  ChromeContentBrowserClient client;
  const url::Origin file_manager_origin =
      url::Origin::Create(GURL("chrome://file-manager/"));
  EXPECT_TRUE(client.CanUseFileSystemCustomData(file_manager_origin));
  EXPECT_TRUE(client.CanUseFileSystemCustomData(
      url::Origin::Create(GURL("chrome://file-manager/main.html"))));

  EXPECT_FALSE(client.CanUseFileSystemCustomData(
      url::Origin::Create(GURL("chrome-untrusted://file-manager/"))));
  EXPECT_FALSE(client.CanUseFileSystemCustomData(
      url::Origin::Create(GURL("chrome://settings/"))));
  EXPECT_FALSE(client.CanUseFileSystemCustomData(
      url::Origin::Create(GURL("https://example.com/"))));
  EXPECT_FALSE(client.CanUseFileSystemCustomData(
      file_manager_origin.DeriveNewOpaqueOrigin()));
  EXPECT_FALSE(client.CanUseFileSystemCustomData(url::Origin()));
}
#endif  // BUILDFLAG(IS_CHROMEOS)

#if !BUILDFLAG(IS_ANDROID)
TEST_F(ChromeContentBrowserClientTestWithWebContents,
       QueryInstalledWebAppsByManifestIdFrameUrlInScope) {
  ChromeContentBrowserClient client;
  web_app::test::AwaitStartWebAppProviderAndSubsystems(profile());

  const GURL app_url("http://foo.com");
  const GURL frame_url("http://foo.com");

  auto app_id =
      web_app::test::InstallDummyWebApp(profile(), "dummyapp", app_url);
  base::test::TestFuture<std::optional<blink::mojom::RelatedApplication>>
      future;

  client.QueryInstalledWebAppsByManifestId(frame_url, app_url, profile(),
                                           future.GetCallback());

  ASSERT_TRUE(future.Wait());
  const auto& result = future.Get();
  EXPECT_TRUE(result.has_value());

  web_app::WebAppProvider* const web_app_provider =
      web_app::WebAppProvider::GetForLocalAppsUnchecked(profile());
  const web_app::WebAppRegistrar& registrar =
      web_app_provider->registrar_unsafe();

  EXPECT_EQ(result->platform, "webapp");
  EXPECT_FALSE(result->url.has_value());
  EXPECT_FALSE(result->version.has_value());
  EXPECT_TRUE(registrar.GetAppManifestId(app_id).has_value());
  EXPECT_EQ(result->id, registrar.GetAppManifestId(app_id)->value());
}

TEST_F(ChromeContentBrowserClientTestWithWebContents,
       QueryInstalledWebAppsByManifestIdFrameUrlOutOfScope) {
  ChromeContentBrowserClient client;
  web_app::test::AwaitStartWebAppProviderAndSubsystems(profile());

  const GURL app_url("http://foo.com");
  const GURL out_of_scope_frame_url("http://foo-out.com");

  web_app::test::InstallDummyWebApp(profile(), "dummyapp", app_url);
  base::test::TestFuture<std::optional<blink::mojom::RelatedApplication>>
      future;

  client.QueryInstalledWebAppsByManifestId(/*frame_url=*/out_of_scope_frame_url,
                                           app_url, profile(),
                                           future.GetCallback());

  ASSERT_TRUE(future.Wait());
  EXPECT_FALSE(future.Get().has_value());
}

TEST_F(ChromeContentBrowserClientTestWithWebContents,
       QueryInstalledWebAppsByManifestIdIncognitoProfileReturnsNullopt) {
  ChromeContentBrowserClient client;

  // Create / fetch an incognito (off-the-record) profile.
  Profile* incognito_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ASSERT_TRUE(incognito_profile->IsOffTheRecord());
  ASSERT_TRUE(!web_app::AreWebAppsEnabled(incognito_profile));

  const GURL app_url("http://foo.com");
  const GURL frame_url("http://foo.com");

  base::test::TestFuture<std::optional<blink::mojom::RelatedApplication>>
      future;
  client.QueryInstalledWebAppsByManifestId(
      frame_url, app_url, incognito_profile, future.GetCallback());

  ASSERT_TRUE(future.Wait());
  EXPECT_FALSE(future.Get().has_value());
}

#endif  // !BUILDFLAG(IS_ANDROID)

// NOTE: Any updates to the expectations in these tests should also be done in
// the browser test WebRtcDisableEncryptionFlagBrowserTest.
class DisableWebRtcEncryptionFlagTest : public testing::Test {
 public:
  DisableWebRtcEncryptionFlagTest()
      : from_command_line_(base::CommandLine::NO_PROGRAM),
        to_command_line_(base::CommandLine::NO_PROGRAM) {}

  DisableWebRtcEncryptionFlagTest(const DisableWebRtcEncryptionFlagTest&) =
      delete;
  DisableWebRtcEncryptionFlagTest& operator=(
      const DisableWebRtcEncryptionFlagTest&) = delete;

 protected:
  void SetUp() override {
    from_command_line_.AppendSwitch(switches::kDisableWebRtcEncryption);
  }

  void MaybeCopyDisableWebRtcEncryptionSwitch(version_info::Channel channel) {
    ChromeContentBrowserClient::MaybeCopyDisableWebRtcEncryptionSwitch(
        &to_command_line_, from_command_line_, channel);
  }

  base::CommandLine from_command_line_;
  base::CommandLine to_command_line_;
};

TEST_F(DisableWebRtcEncryptionFlagTest, UnknownChannel) {
  MaybeCopyDisableWebRtcEncryptionSwitch(version_info::Channel::UNKNOWN);
  EXPECT_TRUE(to_command_line_.HasSwitch(switches::kDisableWebRtcEncryption));
}

TEST_F(DisableWebRtcEncryptionFlagTest, CanaryChannel) {
  MaybeCopyDisableWebRtcEncryptionSwitch(version_info::Channel::CANARY);
  EXPECT_TRUE(to_command_line_.HasSwitch(switches::kDisableWebRtcEncryption));
}

TEST_F(DisableWebRtcEncryptionFlagTest, DevChannel) {
  MaybeCopyDisableWebRtcEncryptionSwitch(version_info::Channel::DEV);
  EXPECT_TRUE(to_command_line_.HasSwitch(switches::kDisableWebRtcEncryption));
}

TEST_F(DisableWebRtcEncryptionFlagTest, BetaChannel) {
  MaybeCopyDisableWebRtcEncryptionSwitch(version_info::Channel::BETA);
#if BUILDFLAG(IS_ANDROID)
  EXPECT_TRUE(to_command_line_.HasSwitch(switches::kDisableWebRtcEncryption));
#else
  EXPECT_FALSE(to_command_line_.HasSwitch(switches::kDisableWebRtcEncryption));
#endif
}

TEST_F(DisableWebRtcEncryptionFlagTest, StableChannel) {
  MaybeCopyDisableWebRtcEncryptionSwitch(version_info::Channel::STABLE);
  EXPECT_FALSE(to_command_line_.HasSwitch(switches::kDisableWebRtcEncryption));
}

class BlinkSettingsFieldTrialTest : public testing::Test {
 public:
  static const char kDisallowFetchFieldTrialName[];
  static const char kFakeGroupName[];

  BlinkSettingsFieldTrialTest()
      : command_line_(base::CommandLine::NO_PROGRAM) {}

  void SetUp() override {
    command_line_.AppendSwitchASCII(switches::kProcessType,
                                    switches::kRendererProcess);
  }

  void TearDown() override { variations::test::ClearAllVariationParams(); }

  void CreateFieldTrial(const char* trial_name, const char* group_name) {
    base::FieldTrialList::CreateFieldTrial(trial_name, group_name);
  }

  void CreateFieldTrialWithParams(const char* trial_name,
                                  const char* group_name,
                                  const char* key1,
                                  const char* value1,
                                  const char* key2,
                                  const char* value2) {
    std::map<std::string, std::string> params;
    params.insert(std::make_pair(key1, value1));
    params.insert(std::make_pair(key2, value2));
    CreateFieldTrial(trial_name, kFakeGroupName);
    base::AssociateFieldTrialParams(trial_name, kFakeGroupName, params);
  }

  void AppendContentBrowserClientSwitches() {
    client_.AppendExtraCommandLineSwitches(&command_line_, kFakeChildProcessId);
  }

  const base::CommandLine& command_line() const { return command_line_; }

  void AppendBlinkSettingsSwitch(const char* value) {
    command_line_.AppendSwitchASCII(blink::switches::kBlinkSettings, value);
  }

 private:
  static const int kFakeChildProcessId = 1;

  ChromeContentBrowserClient client_;
  base::CommandLine command_line_;

  content::BrowserTaskEnvironment task_environment_;
};

const char BlinkSettingsFieldTrialTest::kDisallowFetchFieldTrialName[] =
    "DisallowFetchForDocWrittenScriptsInMainFrame";
const char BlinkSettingsFieldTrialTest::kFakeGroupName[] = "FakeGroup";

TEST_F(BlinkSettingsFieldTrialTest, NoFieldTrial) {
  AppendContentBrowserClientSwitches();
  EXPECT_FALSE(command_line().HasSwitch(blink::switches::kBlinkSettings));
}

TEST_F(BlinkSettingsFieldTrialTest, FieldTrialWithoutParams) {
  CreateFieldTrial(kDisallowFetchFieldTrialName, kFakeGroupName);
  AppendContentBrowserClientSwitches();
  EXPECT_FALSE(command_line().HasSwitch(blink::switches::kBlinkSettings));
}

TEST_F(BlinkSettingsFieldTrialTest, BlinkSettingsSwitchAlreadySpecified) {
  AppendBlinkSettingsSwitch("foo");
  CreateFieldTrialWithParams(kDisallowFetchFieldTrialName, kFakeGroupName,
                             "key1", "value1", "key2", "value2");
  AppendContentBrowserClientSwitches();
  EXPECT_TRUE(command_line().HasSwitch(blink::switches::kBlinkSettings));
  EXPECT_EQ("foo", command_line().GetSwitchValueASCII(
                       blink::switches::kBlinkSettings));
}

TEST_F(BlinkSettingsFieldTrialTest, FieldTrialEnabled) {
  CreateFieldTrialWithParams(kDisallowFetchFieldTrialName, kFakeGroupName,
                             "key1", "value1", "key2", "value2");
  AppendContentBrowserClientSwitches();
  EXPECT_TRUE(command_line().HasSwitch(blink::switches::kBlinkSettings));
  EXPECT_EQ("key1=value1,key2=value2", command_line().GetSwitchValueASCII(
                                           blink::switches::kBlinkSettings));
}

class ChromeContentBrowserClientGetLoggingFileTest : public testing::Test {};

TEST_F(ChromeContentBrowserClientGetLoggingFileTest, GetLoggingFile) {
  base::CommandLine cmd_line(base::CommandLine::NO_PROGRAM);
  ChromeContentBrowserClient client;
  base::FilePath log_file_name;
  EXPECT_FALSE(client.GetLoggingFileName(cmd_line).empty());
}

#if BUILDFLAG(IS_WIN)
TEST_F(ChromeContentBrowserClientGetLoggingFileTest,
       GetLoggingFileFromCommandLine) {
  base::CommandLine cmd_line(base::CommandLine::NO_PROGRAM);
  cmd_line.AppendSwitchASCII(switches::kLogFile, "c:\\path\\test_log.txt");
  ChromeContentBrowserClient client;
  base::FilePath log_file_name;
  EXPECT_EQ(base::FilePath(FILE_PATH_LITERAL("test_log.txt")).value(),
            client.GetLoggingFileName(cmd_line).BaseName().value());
  // Path must be absolute.
  EXPECT_TRUE(client.GetLoggingFileName(cmd_line).IsAbsolute());
}
TEST_F(ChromeContentBrowserClientGetLoggingFileTest,
       GetLoggingFileFromCommandLineFallback) {
  base::CommandLine cmd_line(base::CommandLine::NO_PROGRAM);
  cmd_line.AppendSwitchASCII(switches::kLogFile, "test_log.txt");
  ChromeContentBrowserClient client;
  base::FilePath log_file_name;
  // Windows falls back to the default if an absolute path is not provided.
  EXPECT_EQ(base::FilePath(FILE_PATH_LITERAL("chrome_debug.log")).value(),
            client.GetLoggingFileName(cmd_line).BaseName().value());
  // Path must be absolute.
  EXPECT_TRUE(client.GetLoggingFileName(cmd_line).IsAbsolute());
}
#else
TEST_F(ChromeContentBrowserClientGetLoggingFileTest,
       GetLoggingFileFromCommandLine) {
  base::CommandLine cmd_line(base::CommandLine::NO_PROGRAM);
  cmd_line.AppendSwitchASCII(switches::kLogFile, "test_log.txt");
  ChromeContentBrowserClient client;
  base::FilePath log_file_name;
  EXPECT_EQ(base::FilePath(FILE_PATH_LITERAL("test_log.txt")).value(),
            client.GetLoggingFileName(cmd_line).value());
}
#endif  // BUILDFLAG(IS_WIN)

class TestChromeContentBrowserClient : public ChromeContentBrowserClient {
 public:
  using ChromeContentBrowserClient::HandleWebUI;
  using ChromeContentBrowserClient::HandleWebUIReverse;
};

TEST_F(ChromeContentBrowserClientTest, HandleWebUI) {
  TestChromeContentBrowserClient test_content_browser_client;
  const GURL http_help("http://help/");
  GURL should_not_redirect = http_help;
  test_content_browser_client.HandleWebUI(&should_not_redirect, &profile_);
  EXPECT_EQ(http_help, should_not_redirect);

  const GURL chrome_help(chrome::kChromeUIHelpURL);
  GURL should_redirect = chrome_help;
  test_content_browser_client.HandleWebUI(&should_redirect, &profile_);
  EXPECT_NE(chrome_help, should_redirect);
}

TEST_F(ChromeContentBrowserClientTest, HandleWebUIReverse) {
  TestChromeContentBrowserClient test_content_browser_client;
  GURL http_settings("http://settings/");
  EXPECT_FALSE(test_content_browser_client.HandleWebUIReverse(&http_settings,
                                                              &profile_));
  GURL chrome_settings(chrome::kChromeUISettingsURL);
  EXPECT_TRUE(test_content_browser_client.HandleWebUIReverse(&chrome_settings,
                                                             &profile_));
#if BUILDFLAG(CHROME_ROOT_STORE_CERT_MANAGEMENT_UI)
  GURL chrome_certificate_manager(chrome::kChromeUICertificateManagerDialogURL);
  EXPECT_TRUE(test_content_browser_client.HandleWebUIReverse(
      &chrome_certificate_manager, &profile_));
#endif
}

TEST_F(ChromeContentBrowserClientTest, PreferenceRankAudioDeviceInfos) {
  blink::WebMediaDeviceInfoArray infos{
      {/*device_id=*/"0", /*label=*/"0", /*group_id=*/"0"},
      {/*device_id=*/"1", /*label=*/"1", /*group_id=*/"1"},
  };

  // Initialize the ranking with device 1 being preferred.
  TestingProfile profile_with_prefs;
  media_prefs::UpdateAudioDevicePreferenceRanking(
      *profile_with_prefs.GetPrefs(), infos.begin() + 1, infos);

  TestChromeContentBrowserClient test_content_browser_client;
  blink::WebMediaDeviceInfoArray expected_infos{
      infos.back(),   // device_id=1
      infos.front(),  // device_id=0
  };
  test_content_browser_client.PreferenceRankAudioDeviceInfos(
      &profile_with_prefs, infos);
  EXPECT_EQ(infos, expected_infos);
}

TEST_F(ChromeContentBrowserClientTest, PreferenceRankVideoDeviceInfos) {
  blink::WebMediaDeviceInfoArray infos{
      blink::WebMediaDeviceInfo{
          media::VideoCaptureDeviceDescriptor{/*display_name=*/"0",
                                              /*device_id=*/"0"}},
      blink::WebMediaDeviceInfo{
          media::VideoCaptureDeviceDescriptor{/*display_name=*/"1",
                                              /*device_id=*/"1"}},
  };

  // Initialize the ranking with device 1 being preferred.
  TestingProfile profile_with_prefs;
  media_prefs::UpdateVideoDevicePreferenceRanking(
      *profile_with_prefs.GetPrefs(), infos.begin() + 1, infos);

  TestChromeContentBrowserClient test_content_browser_client;
  blink::WebMediaDeviceInfoArray expected_infos{
      infos.back(),   // device_id=1
      infos.front(),  // device_id=0
  };
  test_content_browser_client.PreferenceRankVideoDeviceInfos(
      &profile_with_prefs, infos);
  EXPECT_EQ(infos, expected_infos);
}

#if BUILDFLAG(CHROME_ROOT_STORE_CERT_MANAGEMENT_UI)

TEST_F(ChromeContentBrowserClientTest, RedirectCertManagerFeatureOn) {
  TestChromeContentBrowserClient test_content_browser_client;
  GURL settings_cert_url(chrome::kChromeUICertificateRedirectURL);
  test_content_browser_client.HandleWebUI(&settings_cert_url, &profile_);
  EXPECT_EQ(GURL(chrome::kChromeUICertificateManagerDialogURL),
            settings_cert_url);
}

#endif  // BUILDFLAG(CHROME_ROOT_STORE_CERT_MANAGEMENT_UI)

using ChromeContentSettingsRedirectTest = ChromeContentBrowserClientTest;

TEST_F(ChromeContentSettingsRedirectTest, RedirectDebugURL) {
  TestChromeContentBrowserClient test_content_browser_client;
  // Disable the internal only uis pref.
  TestingBrowserProcess::GetGlobal()->local_state()->SetBoolean(
      chrome_urls::kInternalOnlyUisEnabled, false);

  // chrome://local-state is an internal debugging page available on all
  // platforms.
  const GURL debug_url(chrome::kChromeUILocalStateURL);
  GURL dest_url = debug_url;
  test_content_browser_client.HandleWebUI(&dest_url, &profile_);
  EXPECT_EQ(chrome::kChromeUIInternalDebugPagesDisabledHost,
            dest_url.GetHost());
  std::string query_param_name("host=");
  EXPECT_EQ(query_param_name + chrome::kChromeUILocalStateURL + "/",
            dest_url.GetQuery());

  // Enable the internal only uis pref.
  TestingBrowserProcess::GetGlobal()->local_state()->SetBoolean(
      chrome_urls::kInternalOnlyUisEnabled, true);
  dest_url = debug_url;
  test_content_browser_client.HandleWebUI(&dest_url, &profile_);
  EXPECT_EQ(debug_url, dest_url);
}

// Verifies that `ShouldSkipBeforeUnloadDialog()` preserves the beforeunload
// warning on `chrome://metrics-internals` except in ChromeOS multi-user
// sessions, while continuing to skip it on `chrome://ukm`.
TEST_F(ChromeContentBrowserClientTest,
       ShouldSkipBeforeUnloadDialogForMetricsInternals) {
  // `chrome://ukm` is an internal-only WebUI.
  TestingBrowserProcess::GetGlobal()->local_state()->SetBoolean(
      chrome_urls::kInternalOnlyUisEnabled, true);
  const GURL metrics_internals_url("chrome://metrics-internals/");
  const GURL structured_url("chrome://metrics-internals/structured");
  // Unregister `MetricsInternalsUIConfig` so `NavigateAndCommit()` does not
  // instantiate `MetricsInternalsUI` against unset metrics/variations services
  // in `TestingBrowserProcess`.
  content::ScopedWebUIConfigRegistration remove_metrics_internals_config(
      metrics_internals_url);
  content::RenderViewHostTestEnabler rvh_enabler;
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
  ChromeContentBrowserClient client;

  auto should_skip = [&](const GURL& url) {
    content::WebContentsTester::For(web_contents.get())->NavigateAndCommit(url);
    EXPECT_EQ(web_contents->GetPrimaryMainFrame()->GetLastCommittedURL(), url);
    return client.ShouldSkipBeforeUnloadDialog(
        web_contents->GetPrimaryMainFrame());
  };

  EXPECT_TRUE(should_skip(GURL("chrome://ukm/")));
  EXPECT_FALSE(should_skip(metrics_internals_url));
  EXPECT_FALSE(should_skip(structured_url));

#if BUILDFLAG(IS_CHROMEOS)
  user_manager::TypedScopedUserManager<user_manager::FakeUserManager>
      fake_user_manager(std::make_unique<user_manager::FakeUserManager>(
          TestingBrowserProcess::GetGlobal()->local_state()));
  const AccountId user1 =
      AccountId::FromUserEmailGaiaId("user1@example.com", GaiaId("1"));
  fake_user_manager->AddGaiaUser(user1, user_manager::UserType::kRegular);
  fake_user_manager->UserLoggedIn(user1, "user1_hash");
  EXPECT_FALSE(should_skip(metrics_internals_url));

  const AccountId user2 =
      AccountId::FromUserEmailGaiaId("user2@example.com", GaiaId("2"));
  fake_user_manager->AddGaiaUser(user2, user_manager::UserType::kRegular);
  fake_user_manager->UserLoggedIn(user2, "user2_hash");
  EXPECT_TRUE(should_skip(metrics_internals_url));
  EXPECT_TRUE(should_skip(structured_url));
#endif  // BUILDFLAG(IS_CHROMEOS)

  EXPECT_FALSE(should_skip(GURL("https://example.com/")));
}

// chrome://omnibox is the former name of chrome://omnibox-internals.
TEST_F(ChromeContentSettingsRedirectTest, RedirectLegacyOmniboxURL) {
  TestChromeContentBrowserClient test_content_browser_client;
  TestingBrowserProcess::GetGlobal()->local_state()->SetBoolean(
      chrome_urls::kInternalOnlyUisEnabled, true);

  GURL dest_url("chrome://omnibox/");
  test_content_browser_client.HandleWebUI(&dest_url, &profile_);
  EXPECT_EQ(GURL(chrome::kChromeUIOmniboxInternalsURL), dest_url);

  // The path, query, and fragment are kept.
  const GURL expected_url("chrome://omnibox-internals/ml?signals=1,2#ref");
  dest_url = GURL("chrome://omnibox/ml?signals=1,2#ref");
  test_content_browser_client.HandleWebUI(&dest_url, &profile_);
  EXPECT_EQ(expected_url, dest_url);

  // The new URL is the one displayed.
  EXPECT_TRUE(
      test_content_browser_client.HandleWebUIReverse(&dest_url, &profile_));
  EXPECT_EQ(expected_url, dest_url);

  // Other omnibox WebUI hosts are not rewritten.
  const GURL omnibox_popup_url("chrome://omnibox-popup.top-chrome/");
  dest_url = omnibox_popup_url;
  test_content_browser_client.HandleWebUI(&dest_url, &profile_);
  EXPECT_EQ(omnibox_popup_url, dest_url);
}

TEST_F(ChromeContentSettingsRedirectTest,
       RedirectLegacyOmniboxURLWithInternalDebugPagesDisabled) {
  TestChromeContentBrowserClient test_content_browser_client;
  TestingBrowserProcess::GetGlobal()->local_state()->SetBoolean(
      chrome_urls::kInternalOnlyUisEnabled, false);

  // The internal debug pages disabled page refers to the new URL.
  GURL dest_url("chrome://omnibox/");
  test_content_browser_client.HandleWebUI(&dest_url, &profile_);
  EXPECT_EQ(chrome::kChromeUIInternalDebugPagesDisabledHost,
            dest_url.GetHost());
  EXPECT_EQ(std::string("host=") + chrome::kChromeUIOmniboxInternalsURL,
            dest_url.GetQuery());
}

#if BUILDFLAG(IS_CHROMEOS)
TEST_F(ChromeContentSettingsRedirectTest, RedirectSettingsURL) {
  TestChromeContentBrowserClient test_content_browser_client;
  const GURL settings_url(chrome::kChromeUISettingsURL);
  GURL dest_url = settings_url;
  test_content_browser_client.HandleWebUI(&dest_url, &profile_);
  EXPECT_EQ(settings_url, dest_url);

  base::ListValue list;
  list.Append(static_cast<int>(policy::SystemFeature::kBrowserSettings));
  TestingBrowserProcess::GetGlobal()->GetTestingLocalState()->SetUserPref(
      policy::policy_prefs::kSystemFeaturesDisableList, std::move(list));

  dest_url = settings_url;
  test_content_browser_client.HandleWebUI(&dest_url, &profile_);
  EXPECT_EQ(GURL(ash::kChromeUIAppDisabledURL), dest_url);
}

TEST_F(ChromeContentSettingsRedirectTest, RedirectExploreURL) {
  TestChromeContentBrowserClient test_content_browser_client;
  const GURL help_url(ash::kChromeUIHelpAppURL);
  GURL dest_url = help_url;
  test_content_browser_client.HandleWebUI(&dest_url, &profile_);
  EXPECT_EQ(help_url, dest_url);

  TestingBrowserProcess::GetGlobal()->GetTestingLocalState()->SetUserPref(
      policy::policy_prefs::kSystemFeaturesDisableList,
      base::ListValue().Append(
          static_cast<int>(policy::SystemFeature::kExplore)));

  dest_url = help_url;
  test_content_browser_client.HandleWebUI(&dest_url, &profile_);
  EXPECT_EQ(GURL(ash::kChromeUIAppDisabledURL), dest_url);
}

TEST_F(ChromeContentSettingsRedirectTest, RedirectGuestExploreURL) {
  content::ScopedWebUIConfigRegistration registration(
      std::make_unique<ash::HelpAppUntrustedUIConfig>(
          TestingBrowserProcess::GetGlobal()
              ->GetFeatures()
              ->application_locale_storage(),
          TestingBrowserProcess::GetGlobal()->variations_service()));

  TestChromeContentBrowserClient test_content_browser_client;
  const GURL help_url(ash::kChromeUIHelpAppUntrustedURL);
  GURL dest_url = help_url;
  test_content_browser_client.HandleWebUI(&dest_url, &profile_);
  EXPECT_EQ(help_url, dest_url);

  TestingBrowserProcess::GetGlobal()->GetTestingLocalState()->SetUserPref(
      policy::policy_prefs::kSystemFeaturesDisableList,
      base::ListValue().Append(
          static_cast<int>(policy::SystemFeature::kExplore)));

  dest_url = help_url;
  test_content_browser_client.HandleWebUI(&dest_url, &profile_);
  EXPECT_EQ(GURL(ash::kChromeUIAppDisabledURL), dest_url);
}

TEST_F(ChromeContentSettingsRedirectTest, RedirectGalleryURL) {
  TestChromeContentBrowserClient test_content_browser_client;
  const GURL gallery_url(ash::kChromeUIMediaAppURL);
  GURL dest_url = gallery_url;
  test_content_browser_client.HandleWebUI(&dest_url, &profile_);
  EXPECT_EQ(gallery_url, dest_url);

  TestingBrowserProcess::GetGlobal()->GetTestingLocalState()->SetUserPref(
      policy::policy_prefs::kSystemFeaturesDisableList,
      base::ListValue().Append(
          static_cast<int>(policy::SystemFeature::kGallery)));

  dest_url = gallery_url;
  test_content_browser_client.HandleWebUI(&dest_url, &profile_);
  EXPECT_EQ(GURL(ash::kChromeUIAppDisabledURL), dest_url);
}

TEST_F(ChromeContentSettingsRedirectTest, RedirectGuestGalleryURL) {
  metrics::TestEnabledStateProvider metrics_enabled_state_provider(
      /*consent=*/false, /*enabled=*/false);
  std::unique_ptr<metrics::MetricsStateManager> metrics_state_manager =
      metrics::MetricsStateManager::Create(
          TestingBrowserProcess::GetGlobal()->local_state(),
          &metrics_enabled_state_provider,
          /*backup_registry_key=*/std::wstring(),
          /*user_data_dir=*/base::FilePath(),
          metrics::StartupVisibility::kUnknown);
  variations::TestVariationsService variations_service(
      TestingBrowserProcess::GetGlobal()->local_state(),
      metrics_state_manager.get());
  content::ScopedWebUIConfigRegistration registration(
      std::make_unique<MediaAppGuestUIConfig>(
          TestingBrowserProcess::GetGlobal()
              ->GetFeatures()
              ->application_locale_storage(),
          &variations_service));
  TestChromeContentBrowserClient test_content_browser_client;
  const GURL gallery_url(ash::kChromeUIMediaAppGuestURL);
  GURL dest_url = gallery_url;
  test_content_browser_client.HandleWebUI(&dest_url, &profile_);
  EXPECT_EQ(gallery_url, dest_url);

  TestingBrowserProcess::GetGlobal()->GetTestingLocalState()->SetUserPref(
      policy::policy_prefs::kSystemFeaturesDisableList,
      base::ListValue().Append(
          static_cast<int>(policy::SystemFeature::kGallery)));

  dest_url = gallery_url;
  test_content_browser_client.HandleWebUI(&dest_url, &profile_);
  EXPECT_EQ(GURL(ash::kChromeUIAppDisabledURL), dest_url);
}

TEST_F(ChromeContentSettingsRedirectTest, RedirectTerminalURL) {
  content::ScopedWebUIConfigRegistration registration(
      std::make_unique<TerminalUIConfig>());
  TestChromeContentBrowserClient test_content_browser_client;

  const GURL terminal_url(ash::kChromeUIUntrustedTerminalURL);
  GURL dest_url = terminal_url;
  test_content_browser_client.HandleWebUI(&dest_url, &profile_);
  EXPECT_EQ(terminal_url, dest_url);

  TestingBrowserProcess::GetGlobal()->GetTestingLocalState()->SetUserPref(
      policy::policy_prefs::kSystemFeaturesDisableList,
      base::ListValue().Append(
          static_cast<int>(policy::SystemFeature::kTerminal)));

  dest_url = terminal_url;
  test_content_browser_client.HandleWebUI(&dest_url, &profile_);
  EXPECT_EQ(GURL(ash::kChromeUIAppDisabledURL), dest_url);
}

TEST_F(ChromeContentSettingsRedirectTest, RedirectPrintJobsURL) {
  TestChromeContentBrowserClient test_content_browser_client;

  const GURL print_jobs_url(ash::kChromeUIPrintManagementAppUrl);
  GURL dest_url = print_jobs_url;
  test_content_browser_client.HandleWebUI(&dest_url, &profile_);
  EXPECT_EQ(print_jobs_url, dest_url);

  TestingBrowserProcess::GetGlobal()->GetTestingLocalState()->SetUserPref(
      policy::policy_prefs::kSystemFeaturesDisableList,
      base::ListValue().Append(
          static_cast<int>(policy::SystemFeature::kPrintJobs)));

  dest_url = print_jobs_url;
  test_content_browser_client.HandleWebUI(&dest_url, &profile_);
  EXPECT_EQ(GURL(ash::kChromeUIAppDisabledURL), dest_url);
}

TEST_F(ChromeContentSettingsRedirectTest, RedirectKeyShortcutsURL) {
  TestChromeContentBrowserClient test_content_browser_client;

  const GURL key_shortcuts_url(ash::kChromeUIShortcutCustomizationAppURL);
  GURL dest_url = key_shortcuts_url;
  test_content_browser_client.HandleWebUI(&dest_url, &profile_);
  EXPECT_EQ(key_shortcuts_url, dest_url);

  TestingBrowserProcess::GetGlobal()->GetTestingLocalState()->SetUserPref(
      policy::policy_prefs::kSystemFeaturesDisableList,
      base::ListValue().Append(
          static_cast<int>(policy::SystemFeature::kKeyShortcuts)));

  dest_url = key_shortcuts_url;
  test_content_browser_client.HandleWebUI(&dest_url, &profile_);
  EXPECT_EQ(GURL(ash::kChromeUIAppDisabledURL), dest_url);
}

TEST_F(ChromeContentSettingsRedirectTest, RedirectOSSettingsURL) {
  TestChromeContentBrowserClient test_content_browser_client;
  const GURL os_settings_url(ash::kChromeUIOSSettingsURL);
  GURL dest_url = os_settings_url;
  test_content_browser_client.HandleWebUI(&dest_url, &profile_);
  EXPECT_EQ(os_settings_url, dest_url);

  base::ListValue list;
  list.Append(static_cast<int>(policy::SystemFeature::kOsSettings));
  TestingBrowserProcess::GetGlobal()->GetTestingLocalState()->SetUserPref(
      policy::policy_prefs::kSystemFeaturesDisableList, std::move(list));

  dest_url = os_settings_url;
  EXPECT_TRUE(test_content_browser_client.HandleWebUI(&dest_url, &profile_));
  EXPECT_EQ(GURL(ash::kChromeUIAppDisabledURL), dest_url);

  GURL os_settings_pwa_url =
      GURL(ash::kChromeUIOSSettingsURL).Resolve("pwa.html");
  dest_url = os_settings_pwa_url;
  test_content_browser_client.HandleWebUI(&dest_url, &profile_);
  EXPECT_EQ(os_settings_pwa_url, dest_url);
}

TEST_F(ChromeContentSettingsRedirectTest, RedirectRecorderURL) {
  TestChromeContentBrowserClient test_content_browser_client;
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(ash::features::kConch);

  const GURL recorder_url(ash::kChromeUIRecorderAppURL);
  GURL dest_url = recorder_url;
  test_content_browser_client.HandleWebUI(&dest_url, &profile_);
  EXPECT_EQ(recorder_url, dest_url);

  TestingBrowserProcess::GetGlobal()->GetTestingLocalState()->SetUserPref(
      policy::policy_prefs::kSystemFeaturesDisableList,
      base::ListValue().Append(
          static_cast<int>(policy::SystemFeature::kRecorder)));

  dest_url = recorder_url;
  test_content_browser_client.HandleWebUI(&dest_url, &profile_);
  EXPECT_EQ(GURL(ash::kChromeUIAppDisabledURL), dest_url);
}

TEST_F(ChromeContentSettingsRedirectTest, RedirectScanningAppURL) {
  TestChromeContentBrowserClient test_content_browser_client;
  const GURL scanning_app_url(ash::kChromeUIScanningAppUrl);
  GURL dest_url = scanning_app_url;
  test_content_browser_client.HandleWebUI(&dest_url, &profile_);
  EXPECT_EQ(scanning_app_url, dest_url);

  base::ListValue list;
  list.Append(static_cast<int>(policy::SystemFeature::kScanning));
  TestingBrowserProcess::GetGlobal()->GetTestingLocalState()->SetUserPref(
      policy::policy_prefs::kSystemFeaturesDisableList, std::move(list));

  dest_url = scanning_app_url;
  test_content_browser_client.HandleWebUI(&dest_url, &profile_);
  EXPECT_EQ(GURL(ash::kChromeUIAppDisabledURL), dest_url);
}

TEST_F(ChromeContentSettingsRedirectTest, RedirectCameraAppURL) {
  // This test needs `SystemWebAppType::CAMERA` (`CameraSystemAppDelegate`)
  // registered in `SystemWebAppManager`.
  TestChromeContentBrowserClient test_content_browser_client;
  const GURL camera_app_url(ash::kChromeUICameraAppMainURL);
  GURL dest_url = camera_app_url;
  test_content_browser_client.HandleWebUI(&dest_url, &profile_);
  EXPECT_EQ(camera_app_url, dest_url);

  base::ListValue list;
  list.Append(static_cast<int>(policy::SystemFeature::kCamera));
  TestingBrowserProcess::GetGlobal()->GetTestingLocalState()->SetUserPref(
      policy::policy_prefs::kSystemFeaturesDisableList, std::move(list));

  dest_url = camera_app_url;
  test_content_browser_client.HandleWebUI(&dest_url, &profile_);
  EXPECT_EQ(GURL(ash::kChromeUIAppDisabledURL), dest_url);
}

TEST_F(ChromeContentSettingsRedirectTest, RedirectHelpURL) {
  TestChromeContentBrowserClient test_content_browser_client;
  const GURL help_url(chrome::kChromeUIHelpURL);
  GURL dest_url = help_url;
  test_content_browser_client.HandleWebUI(&dest_url, &profile_);
  EXPECT_EQ(GURL("chrome://settings/help"), dest_url);

  base::ListValue list;
  list.Append(static_cast<int>(policy::SystemFeature::kBrowserSettings));
  TestingBrowserProcess::GetGlobal()->GetTestingLocalState()->SetUserPref(
      policy::policy_prefs::kSystemFeaturesDisableList, std::move(list));

  dest_url = help_url;
  test_content_browser_client.HandleWebUI(&dest_url, &profile_);
  EXPECT_EQ(GURL(ash::kChromeUIAppDisabledURL), dest_url);
}

#if BUILDFLAG(CHROME_ROOT_STORE_CERT_MANAGEMENT_UI)
TEST_F(ChromeContentSettingsRedirectTest,
       RedirectCertificateManagerURLWhenBrowserSettingsDisabled) {
  TestChromeContentBrowserClient test_content_browser_client;
  const GURL cert_manager_redirect_url("chrome://settings/certificates");
  const GURL cert_manager_url("chrome://certificate-manager");

  GURL dest_url = cert_manager_redirect_url;
  test_content_browser_client.HandleWebUI(&dest_url, &profile_);
  EXPECT_EQ(cert_manager_url, dest_url);

  base::ListValue list;
  list.Append(static_cast<int>(policy::SystemFeature::kBrowserSettings));
  TestingBrowserProcess::GetGlobal()->GetTestingLocalState()->SetUserPref(
      policy::policy_prefs::kSystemFeaturesDisableList, std::move(list));

  dest_url = cert_manager_redirect_url;
  test_content_browser_client.HandleWebUI(&dest_url, &profile_);
  EXPECT_EQ(GURL(ash::kChromeUIAppDisabledURL), dest_url);

  dest_url = cert_manager_url;
  test_content_browser_client.HandleWebUI(&dest_url, &profile_);
  EXPECT_EQ(GURL(ash::kChromeUIAppDisabledURL), dest_url);
}
#endif  // BUILDFLAG(CHROME_ROOT_STORE_CERT_MANAGEMENT_UI)
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)

TEST_F(ChromeContentSettingsRedirectTest, RedirectAddressesURL) {
  TestChromeContentBrowserClient test_content_browser_client;
  const GURL addresses_url("chrome://settings/addresses");
  GURL dest_url = addresses_url;
  test_content_browser_client.HandleWebUI(&dest_url, &profile_);
  EXPECT_EQ(GURL("chrome://settings/contactInfo"), dest_url);
}

TEST_F(ChromeContentSettingsRedirectTest, RedirectSearchSettingsURL) {
  base::test::ScopedFeatureList scoped_feature_list{
      switches::kSearchSettingsUpdate};

  TestChromeContentBrowserClient test_content_browser_client;
  const GURL search_engines_url("chrome://settings/searchEngines");
  GURL dest_url = search_engines_url;
  test_content_browser_client.HandleWebUI(&dest_url, &profile_);
  EXPECT_EQ(GURL("chrome://settings/search"), dest_url);
}

TEST_F(ChromeContentSettingsRedirectTest, RedirectSettingsRefresh2026URLs) {
  TestChromeContentBrowserClient test_content_browser_client;
  struct RedirectTestCase {
    const char* source_url;
    const char* target_url;
  };
  constexpr RedirectTestCase kTestCases[] = {
      {"chrome://settings/people", "chrome://settings/"},
      {"chrome://settings/defaultBrowser", "chrome://settings/"},
      {"chrome://settings/onStartup", "chrome://settings/general"},
      {"chrome://settings/downloads", "chrome://settings/general"},
      {"chrome://settings/system", "chrome://settings/general"},
      {"chrome://settings/reset", "chrome://settings/general"},
      {"chrome://settings/fonts", "chrome://settings/accessibility/font"},
  };

  {
    base::test::ScopedFeatureList disabled_feature_list;
    disabled_feature_list.InitAndDisableFeature(features::kSettingsRefresh2026);
    for (const auto& test_case : kTestCases) {
      GURL dest_url(test_case.source_url);
      test_content_browser_client.HandleWebUI(&dest_url, &profile_);
      EXPECT_EQ(GURL(test_case.source_url), dest_url);
    }
  }

  {
    base::test::ScopedFeatureList enabled_feature_list;
    enabled_feature_list.InitWithFeatures(
        {features::kWebuiRefresh2026, features::kSettingsRefresh2026}, {});
    for (const auto& test_case : kTestCases) {
      GURL dest_url(test_case.source_url);
      test_content_browser_client.HandleWebUI(&dest_url, &profile_);
      EXPECT_EQ(GURL(test_case.target_url), dest_url);
    }
  }
}

#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)

class CaptivePortalCheckNetworkContext final
    : public network::TestNetworkContext {
 public:
  CaptivePortalCheckNetworkContext(content::BrowserContext* browser_context,
                                   bool expected_disable_secure_dns)
      : expected_disable_secure_dns_(expected_disable_secure_dns) {
    browser_context->GetDefaultStoragePartition()->SetNetworkContextForTesting(
        receiver_.BindNewPipeAndPassRemote());
  }

  CaptivePortalCheckNetworkContext(const CaptivePortalCheckNetworkContext&) =
      delete;
  CaptivePortalCheckNetworkContext& operator=(
      const CaptivePortalCheckNetworkContext&) = delete;

  ~CaptivePortalCheckNetworkContext() override = default;

  void CreateURLLoaderFactory(
      mojo::PendingReceiver<network::mojom::URLLoaderFactory> receiver,
      network::mojom::URLLoaderFactoryParamsPtr params) override {
    invoked_url_factory_.SetValue(true);
    CHECK_EQ(expected_disable_secure_dns_, params->disable_secure_dns);
  }

  bool WaitAndGetInvokedURLLoaderFactory() {
    return invoked_url_factory_.Get();
  }

 private:
  base::test::TestFuture<bool> invoked_url_factory_;
  bool expected_disable_secure_dns_ = false;
  mojo::Receiver<network::mojom::NetworkContext> receiver_{this};
};

class CaptivePortalCheckRenderProcessHostFactory
    : public content::MockRenderProcessHostFactory {
 public:
  CaptivePortalCheckRenderProcessHostFactory() = default;

  CaptivePortalCheckRenderProcessHostFactory(
      const CaptivePortalCheckRenderProcessHostFactory&) = delete;
  CaptivePortalCheckRenderProcessHostFactory& operator=(
      const CaptivePortalCheckRenderProcessHostFactory&) = delete;

  void ClearRenderProcessHosts() { processes_.clear(); }

 protected:
  std::unique_ptr<content::MockRenderProcessHost> BuildRenderProcessHost(
      content::BrowserContext* browser_context,
      content::SiteInstance* site_instance) override {
    return std::make_unique<content::MockRenderProcessHost>(
        browser_context,
        content::StoragePartitionConfig::CreateDefault(browser_context),
        false /* is_for_guests_only */);
  }
};

class ChromeContentBrowserClientCaptivePortalBrowserTest
    : public ChromeRenderViewHostTestHarness {
 public:
 protected:
  void SetUp() override {
    SetRenderProcessHostFactory(&cp_rph_factory_);
    ChromeRenderViewHostTestHarness::SetUp();
  }

  void TearDown() override {
    DeleteContents();
    cp_rph_factory_.ClearRenderProcessHosts();
    ChromeRenderViewHostTestHarness::TearDown();
  }

  std::unique_ptr<CaptivePortalCheckNetworkContext> SetupForTracking(
      bool expected_disable_secure_dns) {
    return std::make_unique<CaptivePortalCheckNetworkContext>(
        browser_context(), expected_disable_secure_dns);
  }

  CaptivePortalCheckRenderProcessHostFactory cp_rph_factory_;
};

TEST_F(ChromeContentBrowserClientCaptivePortalBrowserTest,
       NotCaptivePortalWindow) {
  auto network_context =
      SetupForTracking(false /* expected_disable_secure_dns */);
  NavigateAndCommit(GURL("https://www.google.com"), ui::PAGE_TRANSITION_LINK);
  EXPECT_TRUE(network_context->WaitAndGetInvokedURLLoaderFactory());
}

#if BUILDFLAG(ENABLE_CAPTIVE_PORTAL_DETECTION)
TEST_F(ChromeContentBrowserClientCaptivePortalBrowserTest,
       CaptivePortalWindow) {
  auto network_context =
      SetupForTracking(true /* expected_disable_secure_dns */);
  captive_portal::CaptivePortalTabHelper::CreateForWebContents(
      web_contents(), CaptivePortalServiceFactory::GetForProfile(profile()),
      base::NullCallback());
  captive_portal::CaptivePortalTabHelper::FromWebContents(web_contents())
      ->set_window_type(captive_portal::CaptivePortalWindowType::kPopup);
  NavigateAndCommit(GURL("https://www.google.com"), ui::PAGE_TRANSITION_LINK);
  EXPECT_TRUE(network_context->WaitAndGetInvokedURLLoaderFactory());
}
#endif

#if BUILDFLAG(ENABLE_EXTENSIONS)
class ChromeContentBrowserClientStoragePartitionTest
    : public ChromeContentBrowserClientTest {
 public:
  void SetUp() override {
    content::SiteIsolationPolicy::DisableFlagCachingForTesting();
  }

 protected:
  static constexpr char kAppId[] = "appid";
  static constexpr char kHttpsScope[] = "https://example.com";
  static constexpr char kIsolatedAppScope[] =
      "isolated-app://aerugqztij5biqquuk3mfwpsaibuegaqcitgfchwuosuofdjabzqaaic";

  content::StoragePartitionConfig CreateDefaultStoragePartitionConfig() {
    return content::StoragePartitionConfig::CreateDefault(&profile_);
  }
};
// static
constexpr char ChromeContentBrowserClientStoragePartitionTest::kAppId[];
constexpr char ChromeContentBrowserClientStoragePartitionTest::kHttpsScope[];
constexpr char
    ChromeContentBrowserClientStoragePartitionTest::kIsolatedAppScope[];

TEST_F(ChromeContentBrowserClientStoragePartitionTest,
       DefaultPartitionIsUsedForNormalSites) {
  TestChromeContentBrowserClient test_content_browser_client;
  content::StoragePartitionConfig config =
      test_content_browser_client.GetStoragePartitionConfigForSite(
          &profile_, GURL("https://google.com"));

  EXPECT_EQ(CreateDefaultStoragePartitionConfig(), config);
}

TEST_F(ChromeContentBrowserClientStoragePartitionTest,
       DefaultPartitionIsUsedForNonIsolatedPWAs) {
  TestChromeContentBrowserClient test_content_browser_client;
  content::StoragePartitionConfig config =
      test_content_browser_client.GetStoragePartitionConfigForSite(
          &profile_, GURL(kHttpsScope));

  EXPECT_EQ(CreateDefaultStoragePartitionConfig(), config);
  EXPECT_FALSE(
      test_content_browser_client.ShouldUrlUseApplicationIsolationLevel(
          &profile_, GURL(kHttpsScope)));
}

TEST_F(ChromeContentBrowserClientStoragePartitionTest,
       EnableIsolatedLevelForIsolatedAppSchemeWhenIsolatedAppFeatureIsEnabled) {
  TestChromeContentBrowserClient test_content_browser_client;
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(features::kIsolatedWebApps);

  EXPECT_THAT(test_content_browser_client.ShouldUrlUseApplicationIsolationLevel(
                  &profile_, GURL(kIsolatedAppScope)),
              IsTrue());
}

TEST_F(
    ChromeContentBrowserClientStoragePartitionTest,
    DoNotEnableIsolatedLevelForIsolatedAppSchemeWhenIsolatedAppFeatureIsDisabled) {
  TestChromeContentBrowserClient test_content_browser_client;

  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(features::kIsolatedWebApps);

  EXPECT_THAT(test_content_browser_client.ShouldUrlUseApplicationIsolationLevel(
                  &profile_, GURL(kIsolatedAppScope)),
              IsFalse());
}

TEST_F(ChromeContentBrowserClientStoragePartitionTest,
       DoNotEnableIsolatedLevelForNonIsolatedApp) {
  TestChromeContentBrowserClient test_content_browser_client;

  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(features::kIsolatedWebApps);

  EXPECT_THAT(test_content_browser_client.ShouldUrlUseApplicationIsolationLevel(
                  &profile_, GURL(kHttpsScope)),
              IsFalse());
}

TEST_F(ChromeContentBrowserClientStoragePartitionTest,
       DefaultPartitionIsUsedWhenIsolationDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(features::kIsolatedWebApps);

  TestChromeContentBrowserClient test_content_browser_client;
  content::StoragePartitionConfig config =
      test_content_browser_client.GetStoragePartitionConfigForSite(
          &profile_, GURL(kIsolatedAppScope));

  EXPECT_EQ(CreateDefaultStoragePartitionConfig(), config);
  EXPECT_FALSE(
      test_content_browser_client.ShouldUrlUseApplicationIsolationLevel(
          &profile_, GURL(kIsolatedAppScope)));
}

TEST_F(ChromeContentBrowserClientStoragePartitionTest,
       DedicatedPartitionIsUsedForIsolatedApps) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(features::kIsolatedWebApps);

  TestChromeContentBrowserClient test_content_browser_client;
  content::StoragePartitionConfig config =
      test_content_browser_client.GetStoragePartitionConfigForSite(
          &profile_, GURL(kIsolatedAppScope));

  auto expected_config = content::StoragePartitionConfig::Create(
      &profile_, /*partition_domain=*/
      "ih5acGGEiRXrgomjVcGuM1lp4cp+dagupnpwXmiyoV0s=",
      /*partition_name=*/"",
      /*in_memory=*/false);
  EXPECT_EQ(expected_config, config);
  EXPECT_TRUE(test_content_browser_client.ShouldUrlUseApplicationIsolationLevel(
      &profile_, GURL(kIsolatedAppScope)));
}

#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

#if BUILDFLAG(IS_CHROMEOS)
TEST_F(ChromeContentBrowserClientTest, IsolatedWebAppsDisabledOnSignInScreen) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(features::kIsolatedWebApps);

  std::unique_ptr<TestingProfile> sign_in_screen_profile =
      TestingProfile::Builder()
          .SetPath(base::FilePath(ash::kSigninBrowserContextBaseName))
          .Build();

  ChromeContentBrowserClient client;
  EXPECT_TRUE(client.AreIsolatedWebAppsEnabled(&profile_));
  EXPECT_FALSE(client.AreIsolatedWebAppsEnabled(sign_in_screen_profile.get()));
}

TEST_F(ChromeContentBrowserClientTest, RequestFileAccessAllow) {
  file_access::MockScopedFileAccessDelegate scoped_file_access;
  base::test::TestFuture<file_access::ScopedFileAccess> continuation_callback;
  base::FilePath path = base::FilePath(FILE_PATH_LITERAL("/path/to/file"));
  EXPECT_CALL(scoped_file_access,
              RequestFilesAccess(testing::ElementsAre(path), GURL(), _))
      .WillOnce(base::test::RunOnceCallback<2>(
          file_access::ScopedFileAccess::Allowed()));
  ChromeContentBrowserClient client;
  client.RequestFilesAccess({path}, GURL(),
                            continuation_callback.GetCallback());
  EXPECT_TRUE(continuation_callback.Take().is_allowed());
}

TEST_F(ChromeContentBrowserClientTest, RequestFileAccessDeny) {
  file_access::MockScopedFileAccessDelegate scoped_file_access;
  base::test::TestFuture<file_access::ScopedFileAccess> continuation_callback;
  base::FilePath path = base::FilePath(FILE_PATH_LITERAL("/path/to/file"));
  EXPECT_CALL(scoped_file_access,
              RequestFilesAccess(testing::ElementsAre(path), GURL(), _))
      .WillOnce(base::test::RunOnceCallback<2>(
          file_access::ScopedFileAccess::Denied()));
  ChromeContentBrowserClient client;
  client.RequestFilesAccess({path}, GURL(),
                            continuation_callback.GetCallback());
  EXPECT_FALSE(continuation_callback.Take().is_allowed());
}

namespace override_geo_api_keys {

// We start every test by creating a clean environment for the
// preprocessor defines used in define_baked_in_api_keys-inc.cc
#undef GOOGLE_API_KEY
#undef GOOGLE_API_KEY_CROS_SYSTEM_GEO
#undef GOOGLE_API_KEY_CROS_CHROME_GEO

// Set Geolocation-specific keys.
#define GOOGLE_API_KEY "bogus_api_key"
#define GOOGLE_API_KEY_CROS_SYSTEM_GEO "bogus_cros_system_geo_api_key"
#define GOOGLE_API_KEY_CROS_CHROME_GEO "bogus_cros_chrome_geo_api_key"

// This file must be included after the internal files defining official keys.
#include "google_apis/default_api_keys-inc.cc"

}  // namespace override_geo_api_keys

// Test that Chrome-on-ChromeOS uses a separate (ChromeOS-specific) API Key
// for the location requests.
TEST_F(ChromeContentBrowserClientTest, UseCorrectGeoAPIKey) {
  auto default_key_values =
      override_geo_api_keys::GetDefaultApiKeysFromDefinedValues();
  default_key_values.allow_unset_values = true;
  google_apis::ApiKeyCache api_key_cache(default_key_values);
  auto scoped_override =
      google_apis::SetScopedApiKeyCacheForTesting(&api_key_cache);

  ChromeContentBrowserClient client;
  EXPECT_EQ(client.GetGeolocationApiKey(),
            google_apis::GetCrosChromeGeoAPIKey());
}

#endif  // BUILDFLAG(IS_CHROMEOS)

class ChromeContentBrowserClientSwitchTest
    : public ChromeRenderViewHostTestHarness {
 public:
  ChromeContentBrowserClientSwitchTest() = default;

 protected:
  void AppendSwitchInCurrentProcess(std::string_view switch_string) {
    base::CommandLine::ForCurrentProcess()->AppendSwitch(switch_string);
  }

  base::CommandLine FetchCommandLineSwitchesForRendererProcess() {
    base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
    command_line.AppendSwitchASCII(switches::kProcessType,
                                   switches::kRendererProcess);

    client_.AppendExtraCommandLineSwitches(&command_line,
                                           process()->GetDeprecatedID());
    return command_line;
  }

 private:
  ChromeContentBrowserClient client_;
};

TEST_F(ChromeContentBrowserClientSwitchTest, DataUrlInSvgDefault) {
  base::CommandLine result = FetchCommandLineSwitchesForRendererProcess();
  EXPECT_FALSE(result.HasSwitch(blink::switches::kDataUrlInSvgUseEnabled));
}

TEST_F(ChromeContentBrowserClientSwitchTest, DataUrlInSvgDisabled) {
  profile()->GetPrefs()->SetBoolean(prefs::kDataUrlInSvgUseEnabled, false);
  base::CommandLine result = FetchCommandLineSwitchesForRendererProcess();
  EXPECT_FALSE(result.HasSwitch(blink::switches::kDataUrlInSvgUseEnabled));
}

TEST_F(ChromeContentBrowserClientSwitchTest, DataUrlInSvgEnabled) {
  profile()->GetPrefs()->SetBoolean(prefs::kDataUrlInSvgUseEnabled, true);
  base::CommandLine result = FetchCommandLineSwitchesForRendererProcess();
  EXPECT_TRUE(result.HasSwitch(blink::switches::kDataUrlInSvgUseEnabled));
}

TEST_F(ChromeContentBrowserClientSwitchTest, kPartitionedBlobUrlUsageDisabled) {
  profile()->GetPrefs()->SetBoolean(prefs::kPartitionedBlobUrlUsage, false);
  base::CommandLine result = FetchCommandLineSwitchesForRendererProcess();
  EXPECT_TRUE(result.HasSwitch(blink::switches::kDisableBlobUrlPartitioning));
}

TEST_F(ChromeContentBrowserClientSwitchTest, kPartitionedBlobUrlUsageEnabled) {
  profile()->GetPrefs()->SetBoolean(prefs::kPartitionedBlobUrlUsage, true);
  base::CommandLine result = FetchCommandLineSwitchesForRendererProcess();
  EXPECT_FALSE(result.HasSwitch(blink::switches::kDisableBlobUrlPartitioning));
}

TEST_F(ChromeContentBrowserClientSwitchTest, LegacyTechReportDisabled) {
  base::CommandLine result = FetchCommandLineSwitchesForRendererProcess();
  EXPECT_FALSE(
      result.HasSwitch(blink::switches::kLegacyTechReportPolicyEnabled));
}

TEST_F(ChromeContentBrowserClientSwitchTest, LegacyTechReportEnabled) {
  base::ListValue policy;
  policy.Append("www.example.com");
  profile()->GetPrefs()->SetList(
      enterprise_reporting::kCloudLegacyTechReportAllowlist, std::move(policy));
  base::CommandLine result = FetchCommandLineSwitchesForRendererProcess();
  EXPECT_TRUE(
      result.HasSwitch(blink::switches::kLegacyTechReportPolicyEnabled));
}

TEST_F(ChromeContentBrowserClientSwitchTest,
       AllowBackForwardCacheForWebSocketsDefault) {
  base::CommandLine result = FetchCommandLineSwitchesForRendererProcess();
  EXPECT_FALSE(result.HasSwitch(
      blink::switches::kDisableBackForwardCacheForWebSockets));
}

TEST_F(ChromeContentBrowserClientSwitchTest,
       AllowBackForwardCacheForWebSocketsDisabled) {
  profile()->GetPrefs()->SetBoolean(
      policy::policy_prefs::kBackForwardCacheForWebSocketsAllowed, false);
  base::CommandLine result = FetchCommandLineSwitchesForRendererProcess();
  EXPECT_TRUE(result.HasSwitch(
      blink::switches::kDisableBackForwardCacheForWebSockets));
}

TEST_F(ChromeContentBrowserClientSwitchTest,
       AllowBackForwardCacheForWebSocketsEnabled) {
  profile()->GetPrefs()->SetBoolean(
      policy::policy_prefs::kBackForwardCacheForWebSocketsAllowed,
                                     true);
  base::CommandLine result = FetchCommandLineSwitchesForRendererProcess();
  EXPECT_FALSE(result.HasSwitch(
      blink::switches::kDisableBackForwardCacheForWebSockets));
}

TEST_F(ChromeContentBrowserClientSwitchTest,
       EnterprisePolicyRuntimeFeaturesFollowManagedState) {
  const policy::Schema chrome_schema =
      policy::Schema::Wrap(policy::GetChromeSchemaData());
  ASSERT_TRUE(chrome_schema.valid());

  for (const auto& entry :
       blink::features::GetEnterprisePolicyFeatureEntries()) {
    const policy::Schema policy_schema =
        chrome_schema.GetKnownProperty(entry.policy_name);
    if (policy_schema.valid()) {
      EXPECT_EQ(base::Value::Type::BOOLEAN, policy_schema.type())
          << entry.policy_name;
    }

    base::CommandLine default_result =
        FetchCommandLineSwitchesForRendererProcess();
    EXPECT_FALSE(default_result.HasSwitch(entry.switch_name));

    profile()->GetPrefs()->SetBoolean(entry.pref_name, true);
    base::CommandLine unmanaged_result =
        FetchCommandLineSwitchesForRendererProcess();
    EXPECT_FALSE(unmanaged_result.HasSwitch(entry.switch_name));

    profile()->GetTestingPrefService()->SetManagedPref(entry.pref_name,
                                                       base::Value(true));
    base::CommandLine managed_true_result =
        FetchCommandLineSwitchesForRendererProcess();
    EXPECT_EQ("true",
              managed_true_result.GetSwitchValueASCII(entry.switch_name));

    profile()->GetTestingPrefService()->SetManagedPref(entry.pref_name,
                                                       base::Value(false));
    base::CommandLine managed_false_result =
        FetchCommandLineSwitchesForRendererProcess();
    EXPECT_EQ("false",
              managed_false_result.GetSwitchValueASCII(entry.switch_name));

    profile()->GetTestingPrefService()->RemoveManagedPref(entry.pref_name);
  }
}

#if BUILDFLAG(IS_CHROMEOS)
TEST_F(ChromeContentBrowserClientSwitchTest,
       ShouldSetForceAppModeSwitchInRendererProcessIfItIsSetInCurrentProcess) {
  AppendSwitchInCurrentProcess(switches::kForceAppMode);
  base::CommandLine result = FetchCommandLineSwitchesForRendererProcess();
  EXPECT_TRUE(result.HasSwitch(switches::kForceAppMode));
}

TEST_F(
    ChromeContentBrowserClientSwitchTest,
    ShouldNotSetForceAppModeSwitchInRendererProcessIfItIsUnsetInCurrentProcess) {
  // We don't set the `kForceAppMode` flag in the current process.
  base::CommandLine result = FetchCommandLineSwitchesForRendererProcess();
  EXPECT_FALSE(result.HasSwitch(switches::kForceAppMode));
}
#endif  // BUILDFLAG(IS_CHROMEOS)

class DisableWebAuthnWithBrokenCertsTest
    : public ChromeRenderViewHostTestHarness {};

TEST_F(DisableWebAuthnWithBrokenCertsTest, SecurityLevelNotAcceptable) {
  GURL url("https://doofenshmirtz.evil");
  TestChromeContentBrowserClient client;
  auto simulator =
      content::NavigationSimulator::CreateBrowserInitiated(url, web_contents());
  net::SSLInfo ssl_info;
  ssl_info.cert_status = net::CERT_STATUS_DATE_INVALID;
  ssl_info.cert =
      net::ImportCertFromFile(net::GetTestCertsDirectory(), "ok_cert.pem");
  simulator->SetSSLInfo(std::move(ssl_info));
  simulator->Commit();
  EXPECT_FALSE(client.IsSecurityLevelAcceptableForWebAuthn(
      main_rfh(), url::Origin::Create(url)));
}

#if BUILDFLAG(ENABLE_EXTENSIONS)
TEST_F(DisableWebAuthnWithBrokenCertsTest, ExtensionSupported) {
  GURL url("chrome-extension://extensionid");
  TestChromeContentBrowserClient client;
  auto simulator =
      content::NavigationSimulator::CreateBrowserInitiated(url, web_contents());
  net::SSLInfo ssl_info;
  ssl_info.cert_status = net::CERT_STATUS_DATE_INVALID;
  ssl_info.cert =
      net::ImportCertFromFile(net::GetTestCertsDirectory(), "ok_cert.pem");
  simulator->SetSSLInfo(std::move(ssl_info));
  simulator->Commit();
  content::OverrideLastCommittedOrigin(main_rfh(), url::Origin::Create(url));
  EXPECT_TRUE(client.IsSecurityLevelAcceptableForWebAuthn(
      main_rfh(), url::Origin::Create(url)));
}
#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
TEST_F(DisableWebAuthnWithBrokenCertsTest,
       HttpsIframeInsideExtensionSupported) {
  // Navigate main frame to an extension page.
  GURL extension_url("chrome-extension://extensionid/popup.html");
  auto main_simulator = content::NavigationSimulator::CreateBrowserInitiated(
      extension_url, web_contents());
  main_simulator->Commit();
  // Explicitly set the committed origin since the test environment may not
  // register the extension, resulting in an opaque origin.
  content::OverrideLastCommittedOrigin(main_rfh(),
                                       url::Origin::Create(extension_url));

  // Create a child iframe and navigate it to an HTTPS page.
  content::RenderFrameHostTester::For(main_rfh())
      ->InitializeRenderFrameIfNeeded();
  content::RenderFrameHost* child_rfh =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("iframe");
  GURL https_url("https://example.com");
  auto child_simulator = content::NavigationSimulator::CreateRendererInitiated(
      https_url, child_rfh);
  child_simulator->Commit();
  child_rfh = child_simulator->GetFinalRenderFrameHost();

  TestChromeContentBrowserClient client;
  EXPECT_TRUE(client.IsSecurityLevelAcceptableForWebAuthn(
      child_rfh, url::Origin::Create(https_url)));
}

TEST_F(DisableWebAuthnWithBrokenCertsTest, HttpIframeInsideExtensionRejected) {
  // Navigate main frame to an extension page.
  GURL extension_url("chrome-extension://extensionid/popup.html");
  auto main_simulator = content::NavigationSimulator::CreateBrowserInitiated(
      extension_url, web_contents());
  main_simulator->Commit();

  // Create a child iframe and navigate it to an HTTP page.
  content::RenderFrameHostTester::For(main_rfh())
      ->InitializeRenderFrameIfNeeded();
  content::RenderFrameHost* child_rfh =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("iframe");
  GURL http_url("http://example.com");
  auto child_simulator = content::NavigationSimulator::CreateRendererInitiated(
      http_url, child_rfh);
  child_simulator->Commit();
  child_rfh = child_simulator->GetFinalRenderFrameHost();

  // Set extension origin after child navigation to avoid bad IPC.
  content::OverrideLastCommittedOrigin(main_rfh(),
                                       url::Origin::Create(extension_url));

  TestChromeContentBrowserClient client;
  EXPECT_FALSE(client.IsSecurityLevelAcceptableForWebAuthn(
      child_rfh, url::Origin::Create(http_url)));
}

TEST_F(DisableWebAuthnWithBrokenCertsTest,
       NestedHttpsIframesInsideExtensionSupported) {
  // Navigate main frame to an extension page.
  GURL extension_url("chrome-extension://extensionid/popup.html");
  auto main_simulator = content::NavigationSimulator::CreateBrowserInitiated(
      extension_url, web_contents());
  main_simulator->Commit();
  content::OverrideLastCommittedOrigin(main_rfh(),
                                       url::Origin::Create(extension_url));

  // Create first child iframe (HTTPS).
  content::RenderFrameHostTester::For(main_rfh())
      ->InitializeRenderFrameIfNeeded();
  content::RenderFrameHost* first_child =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("outer");
  GURL outer_url("https://outer.example.com");
  auto outer_sim = content::NavigationSimulator::CreateRendererInitiated(
      outer_url, first_child);
  outer_sim->Commit();
  first_child = outer_sim->GetFinalRenderFrameHost();

  // Create nested child iframe (HTTPS) inside the first.
  content::RenderFrameHostTester::For(first_child)
      ->InitializeRenderFrameIfNeeded();
  content::RenderFrameHost* nested_child =
      content::RenderFrameHostTester::For(first_child)->AppendChild("inner");
  GURL inner_url("https://inner.example.com");
  auto inner_sim = content::NavigationSimulator::CreateRendererInitiated(
      inner_url, nested_child);
  inner_sim->Commit();
  nested_child = inner_sim->GetFinalRenderFrameHost();

  TestChromeContentBrowserClient client;
  EXPECT_TRUE(client.IsSecurityLevelAcceptableForWebAuthn(
      nested_child, url::Origin::Create(inner_url)));
}

TEST_F(DisableWebAuthnWithBrokenCertsTest,
       HttpAncestorInsideExtensionRejected) {
  // Navigate main frame to an extension page.
  GURL extension_url("chrome-extension://extensionid/popup.html");
  auto main_simulator = content::NavigationSimulator::CreateBrowserInitiated(
      extension_url, web_contents());
  main_simulator->Commit();

  // Create first child iframe (HTTP - insecure).
  content::RenderFrameHostTester::For(main_rfh())
      ->InitializeRenderFrameIfNeeded();
  content::RenderFrameHost* first_child =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("outer");
  GURL http_url("http://insecure.example.com");
  auto outer_sim = content::NavigationSimulator::CreateRendererInitiated(
      http_url, first_child);
  outer_sim->Commit();
  first_child = outer_sim->GetFinalRenderFrameHost();

  // Create nested child iframe (HTTPS) inside the HTTP frame.
  content::RenderFrameHostTester::For(first_child)
      ->InitializeRenderFrameIfNeeded();
  content::RenderFrameHost* nested_child =
      content::RenderFrameHostTester::For(first_child)->AppendChild("inner");
  GURL https_url("https://secure.example.com");
  auto inner_sim = content::NavigationSimulator::CreateRendererInitiated(
      https_url, nested_child);
  inner_sim->Commit();
  nested_child = inner_sim->GetFinalRenderFrameHost();

  // Set extension origin after all child navigations to avoid bad IPC.
  content::OverrideLastCommittedOrigin(main_rfh(),
                                       url::Origin::Create(extension_url));

  // Even though the caller is HTTPS, the HTTP ancestor makes it insecure.
  TestChromeContentBrowserClient client;
  EXPECT_FALSE(client.IsSecurityLevelAcceptableForWebAuthn(
      nested_child, url::Origin::Create(https_url)));
}

TEST_F(DisableWebAuthnWithBrokenCertsTest,
       LocalhostIframeInsideExtensionSupported) {
  // Navigate main frame to an extension page.
  GURL extension_url("chrome-extension://extensionid/popup.html");
  auto main_simulator = content::NavigationSimulator::CreateBrowserInitiated(
      extension_url, web_contents());
  main_simulator->Commit();
  content::OverrideLastCommittedOrigin(main_rfh(),
                                       url::Origin::Create(extension_url));

  // Create a child iframe and navigate it to localhost.
  content::RenderFrameHostTester::For(main_rfh())
      ->InitializeRenderFrameIfNeeded();
  content::RenderFrameHost* child_rfh =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("iframe");
  GURL localhost_url("http://localhost:8080");
  auto child_simulator = content::NavigationSimulator::CreateRendererInitiated(
      localhost_url, child_rfh);
  child_simulator->Commit();
  child_rfh = child_simulator->GetFinalRenderFrameHost();

  TestChromeContentBrowserClient client;
  EXPECT_TRUE(client.IsSecurityLevelAcceptableForWebAuthn(
      child_rfh, url::Origin::Create(localhost_url)));
}
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

TEST_F(DisableWebAuthnWithBrokenCertsTest, EnterpriseOverride) {
  PrefService* prefs =
      Profile::FromBrowserContext(GetBrowserContext())->GetPrefs();
  prefs->SetBoolean(webauthn::pref_names::kAllowWithBrokenCerts, true);
  GURL url("https://doofenshmirtz.evil");
  TestChromeContentBrowserClient client;
  auto simulator =
      content::NavigationSimulator::CreateBrowserInitiated(url, web_contents());
  net::SSLInfo ssl_info;
  ssl_info.cert_status = net::CERT_STATUS_DATE_INVALID;
  ssl_info.cert =
      net::ImportCertFromFile(net::GetTestCertsDirectory(), "ok_cert.pem");
  simulator->SetSSLInfo(std::move(ssl_info));
  simulator->Commit();
  EXPECT_TRUE(client.IsSecurityLevelAcceptableForWebAuthn(
      main_rfh(), url::Origin::Create(url)));
}

TEST_F(DisableWebAuthnWithBrokenCertsTest, Localhost) {
  GURL url("http://localhost");
  TestChromeContentBrowserClient client;
  auto simulator =
      content::NavigationSimulator::CreateBrowserInitiated(url, web_contents());
  EXPECT_TRUE(client.IsSecurityLevelAcceptableForWebAuthn(
      main_rfh(), url::Origin::Create(url)));
}

TEST_F(DisableWebAuthnWithBrokenCertsTest, SecurityLevelAcceptable) {
  GURL url("https://owca.org");
  TestChromeContentBrowserClient client;
  auto simulator =
      content::NavigationSimulator::CreateBrowserInitiated(url, web_contents());
  net::SSLInfo ssl_info;
  ssl_info.cert_status = 0;  // ok.
  ssl_info.cert =
      net::ImportCertFromFile(net::GetTestCertsDirectory(), "ok_cert.pem");
  simulator->SetSSLInfo(std::move(ssl_info));
  simulator->Commit();
  EXPECT_TRUE(client.IsSecurityLevelAcceptableForWebAuthn(
      main_rfh(), url::Origin::Create(url)));
}

// Regression test for crbug.com/40896115.
TEST_F(DisableWebAuthnWithBrokenCertsTest, IgnoreCertificateErrorsFlag) {
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kIgnoreCertificateErrors);
  GURL url("https://doofenshmirtz.evil");
  TestChromeContentBrowserClient client;
  auto simulator =
      content::NavigationSimulator::CreateBrowserInitiated(url, web_contents());
  net::SSLInfo ssl_info;
  ssl_info.cert_status = net::CERT_STATUS_DATE_INVALID;
  ssl_info.cert =
      net::ImportCertFromFile(net::GetTestCertsDirectory(), "ok_cert.pem");
  simulator->SetSSLInfo(std::move(ssl_info));
  simulator->Commit();
  EXPECT_TRUE(client.IsSecurityLevelAcceptableForWebAuthn(
      main_rfh(), url::Origin::Create(url)));
}

#if BUILDFLAG(IS_CHROMEOS)
class IWAWebAuthnTest : public ChromeRenderViewHostTestHarness {
 protected:
  static constexpr char kTestIsolatedAppOrigin[] =
      "isolated-app://aerugqztij5biqquuk3mfwpsaibuegaqcitgfchwuosuofdjabzqaaic";
};

TEST_F(IWAWebAuthnTest, IWASupported) {
  TestChromeContentBrowserClient client;

  EXPECT_TRUE(client.IsSecurityLevelAcceptableForWebAuthn(
      main_rfh(), url::Origin::Create(GURL(kTestIsolatedAppOrigin))));
}
#endif  // BUILDFLAG(IS_CHROMEOS)

TEST_F(ChromeContentBrowserClientTest, ShouldUseSpareRenderProcessHost) {
  using SpareProcessRefusedByEmbedderReason =
      content::ContentBrowserClient::SpareProcessRefusedByEmbedderReason;
  ChromeContentBrowserClient browser_client;

  std::optional<SpareProcessRefusedByEmbedderReason> refused_reason;
  // Standard web URL
  EXPECT_TRUE(browser_client.ShouldUseSpareRenderProcessHost(
      &profile_, GURL("https://www.example.com"), refused_reason));
  EXPECT_FALSE(refused_reason.has_value());

  // No profile
  EXPECT_FALSE(browser_client.ShouldUseSpareRenderProcessHost(
      nullptr, GURL("https://www.example.com"), refused_reason));
  EXPECT_EQ(SpareProcessRefusedByEmbedderReason::NoProfile, refused_reason);

  {
    webui::ScopedTopChromeWebUIProfileForTesting scoped_profile;
    Profile* top_chrome_webui_profile = webui::GetTopChromeWebUIProfile();
    ASSERT_TRUE(top_chrome_webui_profile);
    ASSERT_TRUE(top_chrome_webui_profile->IsTopChromeWebUIProfile());
    EXPECT_FALSE(browser_client.ShouldUseSpareRenderProcessHost(
        top_chrome_webui_profile, GURL("https://www.example.com"),
        refused_reason));
    EXPECT_EQ(SpareProcessRefusedByEmbedderReason::TopFrameChromeWebUI,
              refused_reason);
  }

#if !BUILDFLAG(IS_ANDROID)
  {
    // Disable kInstantUsesSpareRenderer flag to verify
    // that Chrome-search URLs are not using the spare renderer.
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndDisableFeature(
        features::kInstantUsesSpareRenderer);
    // Chrome-search URL
    EXPECT_FALSE(browser_client.ShouldUseSpareRenderProcessHost(
        &profile_, GURL("chrome-search://test"), refused_reason));
    EXPECT_EQ(SpareProcessRefusedByEmbedderReason::InstantRendererForNewTabPage,
              refused_reason);
  }
  {
    // Enable kInstantUsesSpareRenderer flag to verify
    // that Chrome-search URLs can use the spare renderer.
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndEnableFeature(
        features::kInstantUsesSpareRenderer);
    // Chrome-search URL
    EXPECT_TRUE(browser_client.ShouldUseSpareRenderProcessHost(
        &profile_, GURL("chrome-search://test"), refused_reason));
    EXPECT_FALSE(refused_reason.has_value());
  }
#endif

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  // Extension URL
  EXPECT_FALSE(browser_client.ShouldUseSpareRenderProcessHost(
      &profile_, GURL("chrome-extension://test-extension/"), refused_reason));
  EXPECT_EQ(SpareProcessRefusedByEmbedderReason::ExtensionProcess,
            refused_reason);
#endif
}

TEST_F(ChromeContentBrowserClientTest,
       CanBrowserContextUseSpareRenderProcessHost) {
  ChromeContentBrowserClient browser_client;
  EXPECT_TRUE(
      browser_client.CanBrowserContextUseSpareRenderProcessHost(&profile_));

  webui::ScopedTopChromeWebUIProfileForTesting scoped_profile;
  Profile* top_chrome_webui_profile = webui::GetTopChromeWebUIProfile();
  ASSERT_TRUE(top_chrome_webui_profile);
  EXPECT_FALSE(browser_client.CanBrowserContextUseSpareRenderProcessHost(
      top_chrome_webui_profile));
}

// Tests that WebPreferences of a WebContents in the Top Chrome WebUI profile
// are computed from the user profile set for it.
TEST_F(ChromeContentBrowserClientTest,
       TopChromeWebUIProfileWebPreferencesUseUserProfile) {
  webui::ScopedTopChromeWebUIProfileForTesting scoped_profile;
  Profile* top_chrome_webui_profile = webui::GetTopChromeWebUIProfile();
  ASSERT_TRUE(top_chrome_webui_profile);

  content::TestWebContentsFactory web_contents_factory;
  content::WebContents* web_contents =
      web_contents_factory.CreateWebContents(top_chrome_webui_profile);
  webui::SetUserProfile(web_contents, profile());
  profile()->GetPrefs()->SetBoolean(prefs::kWebKitDomPasteEnabled, true);

  ChromeContentBrowserClient client;
  blink::web_pref::WebPreferences web_prefs;
  client.OverrideWebPreferences(web_contents, *web_contents->GetSiteInstance(),
                                &web_prefs);
  EXPECT_TRUE(web_prefs.dom_paste_enabled);
}

// Tests that `OverrideWebPreferences()` clears generic font family maps based
// on `WebContents::IsForInitialWebUI()`, rather than the `SiteInstance` URL, so
// regular tabs navigated to an initial WebUI URL keep their font maps.
TEST_F(ChromeContentBrowserClientTest,
       InitialWebUIOverrideWebPreferencesClearsFontMaps) {
  base::test::ScopedFeatureList feature_list(features::kInitialWebUI);

  class TestInitialWebUIConfig
      : public content::DefaultWebUIConfig<content::WebUIController> {
   public:
    TestInitialWebUIConfig()
        : DefaultWebUIConfig(content::kChromeUIScheme, "test-initial-webui") {}

    // content::WebUIConfig:
    bool SupportsInProcessResourceLoadingV2() const override { return true; }
    bool IsInitialWebUI() const override { return true; }
  };
  content::ScopedWebUIConfigRegistration registration(
      std::make_unique<TestInitialWebUIConfig>());

  content::RenderViewHostTestEnabler rvh_enabler;
  const GURL initial_webui_url("chrome://test-initial-webui/");
  auto make_populated_prefs = []() {
    blink::web_pref::WebPreferences prefs;
    prefs.standard_font_family_map[blink::web_pref::kCommonScript] = u"Std";
    prefs.fixed_font_family_map[blink::web_pref::kCommonScript] = u"Fixed";
    prefs.serif_font_family_map[blink::web_pref::kCommonScript] = u"Serif";
    prefs.sans_serif_font_family_map[blink::web_pref::kCommonScript] = u"Sans";
    prefs.cursive_font_family_map[blink::web_pref::kCommonScript] = u"Cursive";
    prefs.fantasy_font_family_map[blink::web_pref::kCommonScript] = u"Fantasy";
    prefs.math_font_family_map[blink::web_pref::kCommonScript] = u"Math";
    return prefs;
  };

  ChromeContentBrowserClient client;

#if !BUILDFLAG(IS_ANDROID) || BUILDFLAG(ENABLE_DESKTOP_ANDROID_EXTENSIONS)
  profile()->GetPrefs()->SetString(prefs::kWebKitStandardFontFamily,
                                   "TestStandardFont");
#endif

  // Initial WebUI `WebContents` clears all generic font family maps and skips
  // `FontFamilyCache::FillFontFamilyMap()`.
  content::WebContents::CreateParams initial_params(
      profile(),
      content::SiteInstance::CreateForURL(profile(), initial_webui_url));
  initial_params.is_for_initial_webui = true;
  std::unique_ptr<content::WebContents> initial_contents = base::WrapUnique(
      content::WebContentsTester::CreateTestWebContents(initial_params));
  ASSERT_TRUE(initial_contents->IsForInitialWebUI());

  blink::web_pref::WebPreferences initial_prefs = make_populated_prefs();
  client.OverrideWebPreferences(initial_contents.get(),
                                *initial_contents->GetSiteInstance(),
                                &initial_prefs);
  EXPECT_THAT(initial_prefs.standard_font_family_map, IsEmpty());
  EXPECT_THAT(initial_prefs.fixed_font_family_map, IsEmpty());
  EXPECT_THAT(initial_prefs.serif_font_family_map, IsEmpty());
  EXPECT_THAT(initial_prefs.sans_serif_font_family_map, IsEmpty());
  EXPECT_THAT(initial_prefs.cursive_font_family_map, IsEmpty());
  EXPECT_THAT(initial_prefs.fantasy_font_family_map, IsEmpty());
  EXPECT_THAT(initial_prefs.math_font_family_map, IsEmpty());

  // A regular `WebContents` with an initial WebUI `SiteInstance` keeps its
  // generic font family maps.
  content::WebContents::CreateParams regular_params(
      profile(),
      content::SiteInstance::CreateForURL(profile(), initial_webui_url));
  std::unique_ptr<content::WebContents> regular_contents = base::WrapUnique(
      content::WebContentsTester::CreateTestWebContents(regular_params));
  ASSERT_FALSE(regular_contents->IsForInitialWebUI());

  blink::web_pref::WebPreferences regular_prefs = make_populated_prefs();
  client.OverrideWebPreferences(regular_contents.get(),
                                *regular_contents->GetSiteInstance(),
                                &regular_prefs);
  EXPECT_THAT(regular_prefs.standard_font_family_map, Not(IsEmpty()));
#if !BUILDFLAG(IS_ANDROID) || BUILDFLAG(ENABLE_DESKTOP_ANDROID_EXTENSIONS)
  EXPECT_EQ(
      u"TestStandardFont",
      regular_prefs.standard_font_family_map[blink::web_pref::kCommonScript]);
#endif
  EXPECT_THAT(regular_prefs.fixed_font_family_map, Not(IsEmpty()));
  EXPECT_THAT(regular_prefs.serif_font_family_map, Not(IsEmpty()));
  EXPECT_THAT(regular_prefs.sans_serif_font_family_map, Not(IsEmpty()));
  EXPECT_THAT(regular_prefs.cursive_font_family_map, Not(IsEmpty()));
  EXPECT_THAT(regular_prefs.fantasy_font_family_map, Not(IsEmpty()));
  EXPECT_THAT(regular_prefs.math_font_family_map, Not(IsEmpty()));
}

// ChromeContentBrowserClientWebUiPart, which recomputes font preferences after
// navigation, is not used on Android.
// TODO(crbug.com/588487865): Enable on desktop Android once the part is used
// there.
#if !BUILDFLAG(IS_ANDROID)
// Tests that WebPreferences of a WebContents in the Top Chrome WebUI profile
// are computed from the user profile set for it after a navigation to a non
// WebUI URL.
TEST_F(ChromeContentBrowserClientTest,
       TopChromeWebUIProfileWebPreferencesAfterNavigationUseUserProfile) {
  webui::ScopedTopChromeWebUIProfileForTesting scoped_profile;
  Profile* top_chrome_webui_profile = webui::GetTopChromeWebUIProfile();
  ASSERT_TRUE(top_chrome_webui_profile);

  content::TestWebContentsFactory web_contents_factory;
  content::WebContents* web_contents =
      web_contents_factory.CreateWebContents(top_chrome_webui_profile);
  webui::SetUserProfile(web_contents, profile());
  profile()->GetPrefs()->SetInteger(prefs::kWebKitDefaultFontSize, 22);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents, GURL(url::kAboutBlankURL));

  ChromeContentBrowserClient client;
  blink::web_pref::WebPreferences web_prefs;
  client.OverrideWebPreferencesAfterNavigation(
      web_contents, *web_contents->GetSiteInstance(), &web_prefs);
  EXPECT_EQ(22, web_prefs.default_font_size);
}
#endif  // !BUILDFLAG(IS_ANDROID)

// Tests that the autoplay policy of a WebContents in the Top Chrome WebUI
// profile is computed from the user profile set for it.
TEST_F(ChromeContentBrowserClientTest,
       TopChromeWebUIProfileAutoplayPolicyUsesUserProfile) {
  base::test::ScopedFeatureList scoped_feature_list(
      media::kAutoplayDisableSettings);
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      switches::kAutoplayPolicy,
      switches::autoplay::kDocumentUserActivationRequiredPolicy);
  webui::ScopedTopChromeWebUIProfileForTesting scoped_profile;

  content::TestWebContentsFactory web_contents_factory;
  content::WebContents* web_contents =
      web_contents_factory.CreateWebContents(webui::GetTopChromeWebUIProfile());
  webui::SetUserProfile(web_contents, profile());
  // The user profile allows autoplay without a user gesture.
  profile()->GetPrefs()->SetBoolean(prefs::kBlockAutoplayEnabled, false);

  ChromeContentBrowserClient client;
  blink::web_pref::WebPreferences web_prefs;
  client.OverrideWebPreferences(web_contents, *web_contents->GetSiteInstance(),
                                &web_prefs);
  EXPECT_EQ(blink::mojom::AutoplayPolicy::kNoUserGestureRequired,
            web_prefs.autoplay_policy);
}

// Tests that the user BrowserContext of a WebContents in the Top Chrome WebUI
// profile is the user profile set for it.
TEST_F(ChromeContentBrowserClientTest,
       TopChromeWebUIProfileUserBrowserContext) {
  webui::ScopedTopChromeWebUIProfileForTesting scoped_profile;
  Profile* top_chrome_webui_profile = webui::GetTopChromeWebUIProfile();
  ASSERT_TRUE(top_chrome_webui_profile);

  content::TestWebContentsFactory web_contents_factory;
  content::WebContents* web_contents =
      web_contents_factory.CreateWebContents(top_chrome_webui_profile);
  ChromeContentBrowserClient client;

  // Without a user profile, the BrowserContext of the WebContents is used.
  EXPECT_EQ(top_chrome_webui_profile,
            client.GetUserBrowserContext(*web_contents));

  // With a user profile, the user profile is used.
  webui::SetUserProfile(web_contents, profile());
  EXPECT_EQ(profile(), client.GetUserBrowserContext(*web_contents));

  // A WebContents in another profile uses its own BrowserContext.
  content::WebContents* other_web_contents =
      web_contents_factory.CreateWebContents(profile());
  EXPECT_EQ(profile(), client.GetUserBrowserContext(*other_web_contents));
}

// Tests that Chrome's NavigationThrottles, CommitDeferringConditions,
// URLLoaderThrottles and PrefetchServiceDelegate aren't created for
// TopChromeWebUIProfile, which doesn't have the prefs and keyed services they
// depend on.
TEST_F(ChromeContentBrowserClientTest,
       TopChromeWebUIProfileSkipsChromeNavigationThrottles) {
  webui::ScopedTopChromeWebUIProfileForTesting scoped_profile;
  Profile* top_chrome_webui_profile = webui::GetTopChromeWebUIProfile();
  ASSERT_TRUE(top_chrome_webui_profile);

  content::TestWebContentsFactory web_contents_factory;
  content::WebContents* web_contents =
      web_contents_factory.CreateWebContents(top_chrome_webui_profile);
  ChromeContentBrowserClient client;
  const GURL url("chrome://webui-toolbar/");

  // Navigation throttles.
  content::MockNavigationHandle navigation_handle(
      url, web_contents->GetPrimaryMainFrame());
  content::MockNavigationThrottleRegistry registry(
      &navigation_handle,
      content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
  client.CreateThrottlesForNavigation(registry);
  EXPECT_TRUE(registry.throttles().empty());

  // Commit deferring conditions.
  EXPECT_TRUE(client
                  .CreateCommitDeferringConditionsForNavigation(
                      &navigation_handle,
                      content::CommitDeferringCondition::NavigationType::kOther)
                  .empty());

  // URL loader throttles.
  network::ResourceRequest request;
  request.url = url;
  request.destination = network::mojom::RequestDestination::kDocument;
  EXPECT_TRUE(client
                  .CreateURLLoaderThrottles(
                      request, top_chrome_webui_profile,
                      base::BindRepeating(
                          []() -> content::WebContents* { return nullptr; }),
                      /*navigation_ui_data=*/nullptr,
                      web_contents->GetPrimaryMainFrame()->GetFrameTreeNodeId(),
                      /*navigation_id=*/std::optional<int64_t>(1))
                  .empty());

  // Prefetch service delegate.
  EXPECT_FALSE(client.CreatePrefetchServiceDelegate(top_chrome_webui_profile));
}

// Tests that a response in the Top Chrome WebUI profile, which has no
// QuickOffice prefs on ChromeOS, isn't forced to be downloaded.
TEST_F(ChromeContentBrowserClientTest,
       TopChromeWebUIProfileShouldNotForceDownloadResource) {
  webui::ScopedTopChromeWebUIProfileForTesting scoped_profile;
  ChromeContentBrowserClient client;
  EXPECT_FALSE(client.ShouldForceDownloadResource(
      webui::GetTopChromeWebUIProfile(), GURL("chrome://webui-toolbar/"),
      "text/html"));
}

// Tests that GetMediaDeviceIDSalt() returns an ephemeral salt for
// TopChromeWebUIProfile, which has no cookie settings, instead of crashing.
TEST_F(ChromeContentBrowserClientTest,
       TopChromeWebUIProfileGetsEphemeralMediaDeviceIDSalt) {
  webui::ScopedTopChromeWebUIProfileForTesting scoped_profile;
  Profile* top_chrome_webui_profile = webui::GetTopChromeWebUIProfile();
  ASSERT_TRUE(top_chrome_webui_profile);

  content::TestWebContentsFactory web_contents_factory;
  content::WebContents* web_contents =
      web_contents_factory.CreateWebContents(top_chrome_webui_profile);
  ChromeContentBrowserClient client;
  const GURL url("chrome://omnibox-popup.top-chrome/");
  base::test::TestFuture<bool, const std::string&> future;
  client.GetMediaDeviceIDSalt(
      web_contents->GetPrimaryMainFrame(), net::SiteForCookies::FromUrl(url),
      blink::StorageKey::CreateFirstParty(url::Origin::Create(url)),
      future.GetCallback());
  EXPECT_FALSE(future.Get<0>());
  EXPECT_EQ(top_chrome_webui_profile->UniqueId(), future.Get<1>());
}

// Tests that UpdateRendererPreferencesForWorker() skips updating renderer
// preferences for TopChromeWebUIProfile, which does not have the user
// preferences that UpdateFromSystemSettings() depends on.
TEST_F(ChromeContentBrowserClientTest,
       TopChromeWebUIProfileUpdateRendererPreferencesForWorker) {
  // Enable Do Not Track for the regular user profile.
  profile()->GetPrefs()->SetBoolean(prefs::kEnableDoNotTrack, true);

  webui::ScopedTopChromeWebUIProfileForTesting scoped_profile;
  Profile* top_chrome_webui_profile = webui::GetTopChromeWebUIProfile();
  ASSERT_TRUE(top_chrome_webui_profile);

  ChromeContentBrowserClient client;
  blink::RendererPreferences top_chrome_prefs;
  client.UpdateRendererPreferencesForWorker(top_chrome_webui_profile,
                                            &top_chrome_prefs);
  EXPECT_FALSE(top_chrome_prefs.enable_do_not_track);

  // Test a regular user profile still has its preferences updated.
  blink::RendererPreferences user_prefs;
  client.UpdateRendererPreferencesForWorker(profile(), &user_prefs);
  EXPECT_TRUE(user_prefs.enable_do_not_track);
}

namespace {

class DetachFrameOnSiteDataAccessedObserver
    : public content_settings::PageSpecificContentSettings::SiteDataObserver {
 public:
  DetachFrameOnSiteDataAccessedObserver(
      content::WebContents* web_contents,
      content::RenderFrameHost* frame,
      base::OnceClosure on_detached = base::OnceClosure())
      : SiteDataObserver(web_contents),
        frame_(frame),
        on_detached_(std::move(on_detached)) {}

  void OnSiteDataAccessed(
      const content_settings::AccessDetails& access_details) override {
    if (frame_) {
      content::RenderFrameHost* frame = std::exchange(frame_, nullptr);
      content::RenderFrameHostTester::For(frame)->Detach();
      detached_ = true;
      if (on_detached_) {
        std::move(on_detached_).Run();
      }
    }
  }

  void OnStatefulBounceDetected() override {}

  bool detached() const { return detached_; }

 private:
  raw_ptr<content::RenderFrameHost> frame_;
  base::OnceClosure on_detached_;
  bool detached_ = false;
};

}  // namespace

// Regression test for crbug.com/592700902: GetMediaDeviceIDSalt() must not
// dereference `rfh` (or a `storage_key` referencing `rfh`) after
// BrowsingDataAccessed() notifications, which may synchronously destroy `rfh`.
TEST_F(ChromeContentBrowserClientTest,
       GetMediaDeviceIDSaltSurvivesRfhDestruction) {
  content::TestWebContentsFactory web_contents_factory;
  content::WebContents* web_contents =
      web_contents_factory.CreateWebContents(profile());
  content_settings::PageSpecificContentSettings::CreateForWebContents(
      web_contents,
      std::make_unique<PageSpecificContentSettingsDelegate>(web_contents));

  const GURL url("https://example.com/");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents, url);
  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(web_contents->GetPrimaryMainFrame())
          ->AppendChild("subframe");
  subframe = content::NavigationSimulator::NavigateAndCommitFromDocument(
      url, subframe);
  ASSERT_TRUE(subframe);

  const content::GlobalRenderFrameHostId subframe_id = subframe->GetGlobalId();
  const blink::StorageKey subframe_storage_key = subframe->GetStorageKey();
  DetachFrameOnSiteDataAccessedObserver observer(web_contents, subframe);
  ChromeContentBrowserClient client;
  base::test::TestFuture<bool, const std::string&> future;
  client.GetMediaDeviceIDSalt(subframe, net::SiteForCookies::FromUrl(url),
                              subframe->GetStorageKey(), future.GetCallback());
  EXPECT_TRUE(observer.detached());
  EXPECT_EQ(nullptr, content::RenderFrameHost::FromID(subframe_id));
  EXPECT_TRUE(future.Get<0>());
  EXPECT_FALSE(future.Get<1>().empty());
  EXPECT_NE(profile()->UniqueId(), future.Get<1>());

  // Verify the persistent salt matches what MediaDeviceSaltService returns for
  // the subframe's storage key.
  auto* salt_service =
      MediaDeviceSaltServiceFactory::GetForBrowserContext(profile());
  ASSERT_TRUE(salt_service);
  base::test::TestFuture<const std::string&> expected_salt_future;
  salt_service->GetSalt(subframe_storage_key,
                        expected_salt_future.GetCallback());
  EXPECT_EQ(expected_salt_future.Get(), future.Get<1>());
}

TEST_F(ChromeContentBrowserClientTest,
       GetMediaDeviceIDSaltSurvivesRfhDestructionWhenCookiesBlocked) {
  const GURL url("https://example.com/");
  CookieSettingsFactory::GetForProfile(profile())->SetCookieSetting(
      url, CONTENT_SETTING_BLOCK);

  content::TestWebContentsFactory web_contents_factory;
  content::WebContents* web_contents =
      web_contents_factory.CreateWebContents(profile());
  content_settings::PageSpecificContentSettings::CreateForWebContents(
      web_contents,
      std::make_unique<PageSpecificContentSettingsDelegate>(web_contents));

  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents, url);
  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(web_contents->GetPrimaryMainFrame())
          ->AppendChild("subframe");
  subframe = content::NavigationSimulator::NavigateAndCommitFromDocument(
      url, subframe);
  ASSERT_TRUE(subframe);

  const content::GlobalRenderFrameHostId subframe_id = subframe->GetGlobalId();
  DetachFrameOnSiteDataAccessedObserver observer(web_contents, subframe);
  ChromeContentBrowserClient client;
  base::test::TestFuture<bool, const std::string&> future;
  client.GetMediaDeviceIDSalt(subframe, net::SiteForCookies::FromUrl(url),
                              subframe->GetStorageKey(), future.GetCallback());
  EXPECT_TRUE(observer.detached());
  EXPECT_EQ(nullptr, content::RenderFrameHost::FromID(subframe_id));
  EXPECT_FALSE(future.Get<0>());
  EXPECT_EQ(profile()->UniqueId(), future.Get<1>());
}

TEST_F(ChromeContentBrowserClientTest,
       GetMediaDeviceIDSaltSurvivesRfhDestructionInOtrProfile) {
  Profile* otr_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ASSERT_TRUE(otr_profile);
  ASSERT_EQ(nullptr,
            MediaDeviceSaltServiceFactory::GetForBrowserContext(otr_profile));

  content::TestWebContentsFactory web_contents_factory;
  content::WebContents* web_contents =
      web_contents_factory.CreateWebContents(otr_profile);
  content_settings::PageSpecificContentSettings::CreateForWebContents(
      web_contents,
      std::make_unique<PageSpecificContentSettingsDelegate>(web_contents));

  const GURL url("https://example.com/");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents, url);
  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(web_contents->GetPrimaryMainFrame())
          ->AppendChild("subframe");
  subframe = content::NavigationSimulator::NavigateAndCommitFromDocument(
      url, subframe);
  ASSERT_TRUE(subframe);

  const content::GlobalRenderFrameHostId subframe_id = subframe->GetGlobalId();
  DetachFrameOnSiteDataAccessedObserver observer(web_contents, subframe);
  ChromeContentBrowserClient client;
  base::test::TestFuture<bool, const std::string&> future;
  client.GetMediaDeviceIDSalt(subframe, net::SiteForCookies::FromUrl(url),
                              subframe->GetStorageKey(), future.GetCallback());
  EXPECT_TRUE(observer.detached());
  EXPECT_EQ(nullptr, content::RenderFrameHost::FromID(subframe_id));
  EXPECT_TRUE(future.Get<0>());
  EXPECT_EQ(otr_profile->UniqueId(), future.Get<1>());
}

TEST_F(ChromeContentBrowserClientTest,
       GetMediaDeviceIDSaltSurvivesRfhDestructionWhenShutdownStarts) {
  TestingProfile local_profile;
  content::TestWebContentsFactory web_contents_factory;
  content::WebContents* web_contents =
      web_contents_factory.CreateWebContents(&local_profile);
  content_settings::PageSpecificContentSettings::CreateForWebContents(
      web_contents,
      std::make_unique<PageSpecificContentSettingsDelegate>(web_contents));

  const GURL url("https://example.com/");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents, url);
  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(web_contents->GetPrimaryMainFrame())
          ->AppendChild("subframe");
  subframe = content::NavigationSimulator::NavigateAndCommitFromDocument(
      url, subframe);
  ASSERT_TRUE(subframe);

  const content::GlobalRenderFrameHostId subframe_id = subframe->GetGlobalId();
  DetachFrameOnSiteDataAccessedObserver observer(
      web_contents, subframe,
      base::BindOnce(&content::BrowserContext::NotifyWillBeDestroyed,
                     base::Unretained(&local_profile)));
  ChromeContentBrowserClient client;
  base::test::TestFuture<bool, const std::string&> future;
  client.GetMediaDeviceIDSalt(subframe, net::SiteForCookies::FromUrl(url),
                              subframe->GetStorageKey(), future.GetCallback());
  EXPECT_TRUE(observer.detached());
  EXPECT_EQ(nullptr, content::RenderFrameHost::FromID(subframe_id));
  EXPECT_TRUE(local_profile.ShutdownStarted());
  EXPECT_FALSE(future.Get<0>());
  EXPECT_EQ(local_profile.UniqueId(), future.Get<1>());
}

class WillComputeSiteForNavigationTest : public ChromeContentBrowserClientTest {
 public:
  // Returns true if the origin is among the origins that are isolated; false
  // otherwise.
  bool IsOriginIsolatedByUser(const GURL& url) {
    content::ChildProcessSecurityPolicy* policy =
        content::ChildProcessSecurityPolicy::GetInstance();
    for (const auto& origin :
         policy->GetIsolatedOrigins(content::ChildProcessSecurityPolicy::
                                        IsolatedOriginSource::USER_TRIGGERED,
                                    &profile_)) {
      if (origin.IsSameOriginWith(url)) {
        return true;
      }
    }
    return false;
  }

 protected:
  ChromeContentBrowserClient browser_client_;
};

TEST_F(WillComputeSiteForNavigationTest,
       IsolatesSitesThatHaveAJavaScriptOptimizerException) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {site_isolation::features::kOriginIsolationForJsOptExceptions},
      {features::kOriginKeyedProcessesByDefault});

  if (!site_isolation::SiteIsolationPolicy::
          IsOriginIsolationForJsOptExceptionsEnabled(&profile_)) {
    GTEST_SKIP()
        << "Skipping test since JS Opt origin isolation is not enabled.";
  }

  const GURL url("http://allowed.test");

  auto* map = HostContentSettingsMapFactory::GetForProfile(&profile_);
  map->SetDefaultContentSetting(ContentSettingsType::JAVASCRIPT_OPTIMIZER,
                                ContentSetting::CONTENT_SETTING_BLOCK);
  map->SetContentSettingDefaultScope(url, url,
                                     ContentSettingsType::JAVASCRIPT_OPTIMIZER,
                                     ContentSetting::CONTENT_SETTING_ALLOW);

  browser_client_.WillComputeSiteForNavigation(&profile_, url);
  EXPECT_TRUE(IsOriginIsolatedByUser(url));
}

TEST_F(WillComputeSiteForNavigationTest,
       IsolatesSitesThatHaveAJitlessException) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {}, {features::kOriginKeyedProcessesByDefault,
           features::kStrictOriginIsolation});

  if (!site_isolation::SiteIsolationPolicy::
          IsOriginIsolationForJitlessExceptionsEnabled(&profile_)) {
    GTEST_SKIP()
        << "Skipping test since Jitless origin isolation is not enabled.";
  }

  const GURL url("http://blocked.test");

  auto* map = HostContentSettingsMapFactory::GetForProfile(&profile_);
  map->SetDefaultContentSetting(ContentSettingsType::JAVASCRIPT_JIT,
                                ContentSetting::CONTENT_SETTING_ALLOW);
  map->SetContentSettingDefaultScope(url, url,
                                     ContentSettingsType::JAVASCRIPT_JIT,
                                     ContentSetting::CONTENT_SETTING_BLOCK);

  browser_client_.WillComputeSiteForNavigation(&profile_, url);
  EXPECT_TRUE(IsOriginIsolatedByUser(url));
}

TEST_F(WillComputeSiteForNavigationTest,
       IgnoresSitesThatMatchTheJavaScriptOptimizerSetting) {
  const GURL url("http://blocked.test");

  auto* map = HostContentSettingsMapFactory::GetForProfile(&profile_);
  map->SetDefaultContentSetting(ContentSettingsType::JAVASCRIPT_OPTIMIZER,
                                ContentSetting::CONTENT_SETTING_BLOCK);

  browser_client_.WillComputeSiteForNavigation(&profile_, url);

  EXPECT_FALSE(IsOriginIsolatedByUser(url));
}

TEST_F(WillComputeSiteForNavigationTest,
       OriginIsolationForJsOptExceptionsDisabledDoesNotIsolateOrigin) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      site_isolation::features::kOriginIsolationForJsOptExceptions);

  const GURL url("http://allowed-but-wont-be-isolated.test");

  // Create the exception.
  auto* map = HostContentSettingsMapFactory::GetForProfile(&profile_);
  map->SetDefaultContentSetting(ContentSettingsType::JAVASCRIPT_OPTIMIZER,
                                ContentSetting::CONTENT_SETTING_BLOCK);
  map->SetContentSettingDefaultScope(url, url,
                                     ContentSettingsType::JAVASCRIPT_OPTIMIZER,
                                     ContentSetting::CONTENT_SETTING_ALLOW);

  browser_client_.WillComputeSiteForNavigation(&profile_, url);
  // Check that the URL is not isolated.
  EXPECT_FALSE(IsOriginIsolatedByUser(url));
}

// A site with an explicit JIT rule that agrees with the default is not
// isolated: WillComputeSiteForNavigation() compares the effective setting
// against the default, so such a rule is indistinguishable from no rule.
// TODO(crbug.com/413695645): once the rules can be enumerated, origins named
// explicitly may start being isolated.
TEST_F(WillComputeSiteForNavigationTest,
       IgnoresSitesWhoseJitRuleMatchesTheDefault) {
  const GURL url("http://allowed.test");

  auto* map = HostContentSettingsMapFactory::GetForProfile(&profile_);
  map->SetDefaultContentSetting(ContentSettingsType::JAVASCRIPT_JIT,
                                ContentSetting::CONTENT_SETTING_ALLOW);
  map->SetContentSettingDefaultScope(url, url,
                                     ContentSettingsType::JAVASCRIPT_JIT,
                                     ContentSetting::CONTENT_SETTING_ALLOW);

  browser_client_.WillComputeSiteForNavigation(&profile_, url);

  EXPECT_FALSE(IsOriginIsolatedByUser(url));
}

TEST_F(WillComputeSiteForNavigationTest,
       WhenStrictOriginIsolationIsEnabledDoesNotIsolateUrl) {
  // WillComputeSiteForNavigation should not do any work if
  // StrictOriginIsolation is enabled.
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(features::kStrictOriginIsolation);

  const GURL url("http://allowed-but-wont-be-isolated-by-feature.test");

  // Create the exception.
  auto* map = HostContentSettingsMapFactory::GetForProfile(&profile_);
  map->SetDefaultContentSetting(ContentSettingsType::JAVASCRIPT_OPTIMIZER,
                                ContentSetting::CONTENT_SETTING_BLOCK);
  map->SetContentSettingDefaultScope(url, url,
                                     ContentSettingsType::JAVASCRIPT_OPTIMIZER,
                                     ContentSetting::CONTENT_SETTING_ALLOW);

  browser_client_.WillComputeSiteForNavigation(&profile_, url);
  // Check that the URL is not isolated.
  EXPECT_FALSE(IsOriginIsolatedByUser(url));
}

TEST_F(WillComputeSiteForNavigationTest,
       WhenStrictOriginIsolationIsEnabledDoesNotIsolateUrlForJitless) {
  // WillComputeSiteForNavigation should not do any work if
  // StrictOriginIsolation is enabled.
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(features::kStrictOriginIsolation);

  const GURL url("http://blocked-but-wont-be-isolated-by-feature.test");

  // Create the exception.
  auto* map = HostContentSettingsMapFactory::GetForProfile(&profile_);
  map->SetDefaultContentSetting(ContentSettingsType::JAVASCRIPT_JIT,
                                ContentSetting::CONTENT_SETTING_ALLOW);
  map->SetContentSettingDefaultScope(url, url,
                                     ContentSettingsType::JAVASCRIPT_JIT,
                                     ContentSetting::CONTENT_SETTING_BLOCK);

  browser_client_.WillComputeSiteForNavigation(&profile_, url);
  // Check that the URL is not isolated.
  EXPECT_FALSE(IsOriginIsolatedByUser(url));
}

class IsJitDisabledForSiteTest : public ChromeContentBrowserClientTest {
 protected:
  bool IsJitDisabledForSite(const GURL& site_url) {
    return browser_client_.IsJitDisabledForSite(&profile_, site_url);
  }

  ChromeContentBrowserClient browser_client_;
};

TEST_F(IsJitDisabledForSiteTest, DefaultContentSettingAppliesToWebSafeSchemes) {
  auto* map = HostContentSettingsMapFactory::GetForProfile(&profile_);
  map->SetDefaultContentSetting(ContentSettingsType::JAVASCRIPT_JIT,
                                ContentSetting::CONTENT_SETTING_BLOCK);

  EXPECT_TRUE(IsJitDisabledForSite(GURL()));
  EXPECT_TRUE(IsJitDisabledForSite(GURL("http://example.test")));
  EXPECT_TRUE(IsJitDisabledForSite(GURL("https://example.test")));

  // The default content setting also covers web-safe schemes other than
  // http(s), since those can host web-controlled script as well.
  EXPECT_TRUE(IsJitDisabledForSite(GURL("blob:https://example.test/guid")));
  EXPECT_TRUE(IsJitDisabledForSite(GURL("blob:null/guid")));
  EXPECT_TRUE(IsJitDisabledForSite(GURL("filesystem:http://example.test/f")));
  EXPECT_TRUE(IsJitDisabledForSite(GURL("data:text/html,hello")));

  // Schemes that are not web safe, such as WebUI schemes, are unaffected.
  EXPECT_FALSE(IsJitDisabledForSite(GURL("chrome://settings")));
  EXPECT_FALSE(IsJitDisabledForSite(GURL("chrome-untrusted://foo")));
  EXPECT_FALSE(IsJitDisabledForSite(GURL("file:///tmp/foo.html")));
}

TEST_F(IsJitDisabledForSiteTest, AllowedByDefault) {
  EXPECT_FALSE(IsJitDisabledForSite(GURL()));
  EXPECT_FALSE(IsJitDisabledForSite(GURL("https://example.test")));
  EXPECT_FALSE(IsJitDisabledForSite(GURL("blob:null/guid")));
  EXPECT_FALSE(IsJitDisabledForSite(GURL("chrome://settings")));
}

#if BUILDFLAG(IS_ANDROID)

class ChromeContentBrowserClientPreferredColorSchemeAndroidTest
    : public ChromeRenderViewHostTestHarness,
      public testing::WithParamInterface<bool> {
 public:
  ChromeContentBrowserClientPreferredColorSchemeAndroidTest() = default;

  bool IsDarkMode() const { return GetParam(); }

 protected:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    ResetBrowserColorScheme();
  }

  void TearDown() override {
    ResetBrowserColorScheme();
    ChromeRenderViewHostTestHarness::TearDown();
  }

  void ResetBrowserColorScheme() {
    if (Profile* current_profile = profile()) {
      if (ThemeService* theme_service =
              ThemeServiceFactory::GetForProfile(current_profile)) {
        theme_service->SetBrowserColorScheme(
            ThemeService::BrowserColorScheme::kSystem);
        FlushPostedTasks();
      }
    }
  }

  void FlushPostedTasks() {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  std::unique_ptr<content::WebContents> CreateThemedWebContents(
      Profile* tab_profile,
      ui::WindowAndroid* window,
      bool is_dark_mode) {
    std::unique_ptr<content::WebContents> contents =
        content::WebContentsTester::CreateTestWebContents(tab_profile, nullptr);
    night_mode::WebContentsThemeClient::CreateForWebContents(contents.get());
    night_mode::WebContentsThemeClient::SetIsNightModeEnabledForTesting(
        contents.get(), is_dark_mode);
    ChromeWindowColorProviderDelegate::UpdateWebContentsColorProviderSource(
        contents.get(), window);
    return contents;
  }

  void ExpectPreferredColorScheme(
      content::WebContents* contents,
      content::SiteInstance& site_instance,
      blink::mojom::PreferredColorScheme expected,
      const base::Location& location = base::Location::Current()) {
    SCOPED_TRACE(location.ToString());
    blink::web_pref::WebPreferences prefs;
    client_.OverrideWebPreferences(contents, site_instance, &prefs);
    EXPECT_EQ(expected, prefs.preferred_color_scheme);
    EXPECT_EQ(expected, prefs.preferred_root_scrollbar_color_scheme);
  }

  ChromeContentBrowserClient client_;
};

TEST_P(ChromeContentBrowserClientPreferredColorSchemeAndroidTest,
       RootWebContents) {
  std::unique_ptr<TabAndroid> tab =
      TabAndroid::CreateForTesting(profile(), 1, CreateTestWebContents());
  content::WebContents* web_contents = tab->web_contents();
  tabs::TabLookupFromWebContents::CreateForWebContents(web_contents,
                                                        tab.get());

  bool is_dark_mode = IsDarkMode();
  night_mode::WebContentsThemeClient::SetIsNightModeEnabledForTesting(
      web_contents, is_dark_mode);

  blink::web_pref::WebPreferences web_preferences;
  content::SiteInstance* site_instance = web_contents->GetSiteInstance();
  client_.OverrideWebPreferences(web_contents, *site_instance,
                                 &web_preferences);

  auto expected_color_scheme = is_dark_mode
                                   ? blink::mojom::PreferredColorScheme::kDark
                                   : blink::mojom::PreferredColorScheme::kLight;
  EXPECT_EQ(expected_color_scheme, web_preferences.preferred_color_scheme);
  EXPECT_EQ(expected_color_scheme,
            web_preferences.preferred_root_scrollbar_color_scheme);
}

#if BUILDFLAG(ENABLE_GUEST_VIEW) && !BUILDFLAG(ENABLE_EXTENSIONS_CORE)
TEST_P(ChromeContentBrowserClientPreferredColorSchemeAndroidTest,
       SlimWebViewGuest) {
  if (base::FeatureList::IsEnabled(features::kGuestViewMPArch)) {
    GTEST_SKIP() << "MPArch based guests do not have inner WebContents.";
  }
  guest_view::TestGuestViewManagerFactory factory;
  factory.GetOrCreateTestGuestViewManager(
      profile(), std::make_unique<android::ChromeGuestViewManagerDelegate>());

  // Create Owner WebContents
  std::unique_ptr<TabAndroid> owner_tab =
      TabAndroid::CreateForTesting(profile(), 1, CreateTestWebContents());
  content::WebContents* owner_contents = owner_tab->web_contents();
  tabs::TabLookupFromWebContents::CreateForWebContents(owner_contents,
                                                       owner_tab.get());

  // Set Color Scheme in Owner
  bool is_dark_mode = IsDarkMode();
  night_mode::WebContentsThemeClient::SetIsNightModeEnabledForTesting(
      owner_contents, is_dark_mode);

  // Create Guest WebContents
  std::unique_ptr<content::WebContents> guest_contents =
      CreateTestWebContents();

  // Associate Guest with Owner
  std::unique_ptr<guest_view::GuestViewBase> slim_webview_guest =
      guest_view::SlimWebViewGuest::Create(
          owner_contents->GetPrimaryMainFrame());
  slim_webview_guest->InitWithWebContents(base::DictValue(),
                                          guest_contents.get());

  // Verify Color Scheme
  blink::web_pref::WebPreferences web_preferences;
  content::SiteInstance* site_instance = guest_contents->GetSiteInstance();
  client_.OverrideWebPreferences(guest_contents.get(), *site_instance,
                                 &web_preferences);

  auto expected_color_scheme = is_dark_mode
                                   ? blink::mojom::PreferredColorScheme::kDark
                                   : blink::mojom::PreferredColorScheme::kLight;
  EXPECT_EQ(expected_color_scheme, web_preferences.preferred_color_scheme);
  EXPECT_EQ(expected_color_scheme,
            web_preferences.preferred_root_scrollbar_color_scheme);
}
#endif  // BUILDFLAG(ENABLE_GUEST_VIEW) && !BUILDFLAG(ENABLE_EXTENSIONS_CORE)

TEST_P(ChromeContentBrowserClientPreferredColorSchemeAndroidTest,
       WebUIFollowsWebContentsColorMode) {
  bool is_dark_mode = IsDarkMode();
  auto expected_night_mode_scheme =
      is_dark_mode ? blink::mojom::PreferredColorScheme::kDark
                   : blink::mojom::PreferredColorScheme::kLight;

  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window =
      ui::WindowAndroid::CreateForTesting();
  ChromeWindowColorProviderDelegate::AttachToWindow(
      window->get(), profile(), /*is_incognito_window=*/false, is_dark_mode);

  // 1. Incognito (both primary OTR and Incognito CCT) always uses kDark for
  // WebUI to match its dark ColorProvider, while non-WebUI web pages continue
  // following Android night mode.
  for (Profile* otr_profile : {
           profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true),
           profile()->GetOffTheRecordProfile(
               Profile::OTRProfileID::CreateUniqueForIncognitoCct(),
               /*create_if_needed=*/true),
       }) {
    SCOPED_TRACE(otr_profile->GetOTRProfileID());
    std::unique_ptr<content::WebContents> otr_contents =
        CreateThemedWebContents(otr_profile, window->get(), is_dark_mode);
    EXPECT_EQ(ui::ColorProviderKey::ColorMode::kDark,
              otr_contents->GetColorMode());

    scoped_refptr<content::SiteInstance> webui_site_instance =
        content::SiteInstance::CreateForURL(otr_profile,
                                            GURL(chrome::kChromeUIVersionURL));
    ASSERT_TRUE(webui_site_instance->GetSecurityPrincipal().IsWebUI());
    scoped_refptr<content::SiteInstance> web_site_instance =
        content::SiteInstance::CreateForURL(otr_profile,
                                            GURL("https://example.com"));
    ASSERT_FALSE(web_site_instance->GetSecurityPrincipal().IsWebUI());

    ExpectPreferredColorScheme(otr_contents.get(), *webui_site_instance,
                               blink::mojom::PreferredColorScheme::kDark);
    ExpectPreferredColorScheme(otr_contents.get(), *web_site_instance,
                               expected_night_mode_scheme);
  }

  // 2. Regular profile WebUI follows BrowserColorScheme overrides on the host
  // WindowAndroid, while non-WebUI web pages continue following
  // IsNightModeEnabled().
  std::unique_ptr<content::WebContents> web_contents =
      CreateThemedWebContents(profile(), window->get(), is_dark_mode);

  scoped_refptr<content::SiteInstance> webui_site_instance =
      content::SiteInstance::CreateForURL(profile(),
                                          GURL(chrome::kChromeUIVersionURL));
  ASSERT_TRUE(webui_site_instance->GetSecurityPrincipal().IsWebUI());
  scoped_refptr<content::SiteInstance> web_site_instance =
      content::SiteInstance::CreateForURL(profile(),
                                          GURL("https://example.com"));
  ASSERT_FALSE(web_site_instance->GetSecurityPrincipal().IsWebUI());

  ThemeService* theme_service = ThemeServiceFactory::GetForProfile(profile());
  ASSERT_NE(nullptr, theme_service);

  theme_service->SetBrowserColorScheme(
      ThemeService::BrowserColorScheme::kSystem);
  FlushPostedTasks();
  ExpectPreferredColorScheme(web_contents.get(), *webui_site_instance,
                             expected_night_mode_scheme);

  theme_service->SetBrowserColorScheme(ThemeService::BrowserColorScheme::kDark);
  FlushPostedTasks();
  ExpectPreferredColorScheme(web_contents.get(), *webui_site_instance,
                             blink::mojom::PreferredColorScheme::kDark);
  ExpectPreferredColorScheme(web_contents.get(), *web_site_instance,
                             expected_night_mode_scheme);

  theme_service->SetBrowserColorScheme(
      ThemeService::BrowserColorScheme::kLight);
  FlushPostedTasks();
  ExpectPreferredColorScheme(web_contents.get(), *webui_site_instance,
                             blink::mojom::PreferredColorScheme::kLight);
  ExpectPreferredColorScheme(web_contents.get(), *web_site_instance,
                             expected_night_mode_scheme);

  // 3. Live-update gating: WebPreferencesNeedUpdateForColorRelatedStateChanges
  // detects WebUI scheme changes when ColorProvider switches between light and
  // dark, while ignoring Chrome's BrowserColorScheme for non-WebUI pages.
  blink::web_pref::WebPreferences synced_prefs =
      web_contents->GetOrCreateWebPreferences();
  client_.OverrideWebPreferences(web_contents.get(), *webui_site_instance,
                                 &synced_prefs);
  web_contents->SetWebPreferences(synced_prefs);
  EXPECT_FALSE(client_.WebPreferencesNeedUpdateForColorRelatedStateChanges(
      *web_contents, *webui_site_instance));

  theme_service->SetBrowserColorScheme(ThemeService::BrowserColorScheme::kDark);
  FlushPostedTasks();
  // Re-apply the pre-switch light prefs to verify the gating predicate sees
  // the mismatch against the now-dark ColorProvider.
  web_contents->SetWebPreferences(synced_prefs);
  EXPECT_TRUE(client_.WebPreferencesNeedUpdateForColorRelatedStateChanges(
      *web_contents, *webui_site_instance));

  client_.OverrideWebPreferences(web_contents.get(), *web_site_instance,
                                 &synced_prefs);
  web_contents->SetWebPreferences(synced_prefs);
  EXPECT_FALSE(client_.WebPreferencesNeedUpdateForColorRelatedStateChanges(
      *web_contents, *web_site_instance));
  theme_service->SetBrowserColorScheme(
      ThemeService::BrowserColorScheme::kLight);
  FlushPostedTasks();
  web_contents->SetWebPreferences(synced_prefs);
  EXPECT_FALSE(client_.WebPreferencesNeedUpdateForColorRelatedStateChanges(
      *web_contents, *web_site_instance));
}

INSTANTIATE_TEST_SUITE_P(
    ,
    ChromeContentBrowserClientPreferredColorSchemeAndroidTest,
    testing::Bool(),
    [](const testing::TestParamInfo<bool>& info) {
      return info.param ? "DarkMode" : "LightMode";
    });

namespace {

class ChromeContentBrowserClientSystemUiPopupsAndroidTest
    : public ChromeRenderViewHostTestHarness {
 private:
  base::test::ScopedFeatureList scoped_feature_list_{features::kGlicActor};
};

TEST_F(ChromeContentBrowserClientSystemUiPopupsAndroidTest,
       BlocksPopupsForActiveHeadlessActorSurface) {
  auto* actor_service = actor::ActorKeyedService::Get(profile());
  ASSERT_TRUE(actor_service);
  actor::ScopedHeadlessActorSurface headless =
      actor_service->CreateHeadlessActorSurface();
  content::WebContents* contents =
      headless.actor_surface_handle().Get()->GetWebContents();
  ASSERT_TRUE(contents);

  TestChromeContentBrowserClient client;
  EXPECT_TRUE(client.ShouldAllowSystemUiPopups(contents));

  actor::TaskId task_id = actor_service->CreateTask(
      actor::TestTaskSourceInfo(), actor::NoEnterprisePolicyChecker());
  actor::ActorTask* task = actor_service->GetTask(task_id);
  ASSERT_TRUE(task);
  task->AddActorSurface(headless.actor_surface_handle(),
                        /*stop_task_on_detach=*/true, base::DoNothing());
  EXPECT_FALSE(client.ShouldAllowSystemUiPopups(contents));

  actor_service->StopTask(task_id,
                          actor::ActorTask::StoppedReason::kTaskComplete);
  EXPECT_TRUE(client.ShouldAllowSystemUiPopups(contents));
}

}  // namespace

#endif  // BUILDFLAG(IS_ANDROID)

class ChromeContentBrowserClientAIPrefsTest
    : public ChromeRenderViewHostTestHarness {
 public:
  ChromeContentBrowserClientAIPrefsTest() = default;

 protected:
  void SetUp() override { ChromeRenderViewHostTestHarness::SetUp(); }

  TestingProfile::TestingFactories GetTestingFactories() const override {
    return {TestingProfile::TestingFactory{
        ChromeSigninClientFactory::GetInstance(),
        base::BindRepeating(&BuildChromeSigninClientWithURLLoader,
                            base::Unretained(&test_url_loader_factory_))}};
  }

  void RunOverrideWebPreferences(
      content::WebContents* web_contents,
      blink::web_pref::WebPreferences* web_preferences) {
    content::SiteInstance* site_instance = web_contents->GetSiteInstance();
    client_.OverrideWebPreferences(web_contents, *site_instance,
                                   web_preferences);
  }

  mutable network::TestURLLoaderFactory test_url_loader_factory_;
  ChromeContentBrowserClient client_;
  base::test::ScopedFeatureList feature_list_;
  variations::test::ScopedVariationsIdsProvider scoped_variations_ids_provider_{
      variations::VariationsIdsProvider::Mode::kUseSignedInState};
};

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)
class ChromeContentBrowserClientTouchDragDropTest
    : public ChromeRenderViewHostTestHarness {
 protected:
  ChromeContentBrowserClient client_;
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(ChromeContentBrowserClientTouchDragDropTest,
       TouchDragEndContextMenuFollowsTouchDragDrop) {
  feature_list_.InitAndEnableFeature(features::kTouchDragAndDrop);

  auto web_contents = CreateTestWebContents();
  content::WebContentsTester::For(web_contents.get())
      ->NavigateAndCommit(GURL("https://www.example.com"));

  blink::web_pref::WebPreferences web_preferences;
  client_.OverrideWebPreferences(
      web_contents.get(), *web_contents->GetSiteInstance(), &web_preferences);

  EXPECT_TRUE(web_preferences.touch_drag_drop_enabled);
  EXPECT_TRUE(web_preferences.touch_dragend_context_menu);
}
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)

// Verifies the web preference is enabled in DevTools when
// kDevToolsAiOriginTrialsApis is enabled.
TEST_F(ChromeContentBrowserClientAIPrefsTest, DevToolsScheme_BothFlagsEnabled) {
  feature_list_.InitWithFeatures(
      /*enabled_features=*/{features::kDevToolsAiOriginTrialsApis},
      /*disabled_features=*/{});

  const GURL devtools_url(
      base::StrCat({content::kChromeDevToolsScheme, "://foo"}));
  auto web_contents = CreateTestWebContents();
  content::WebContentsTester::For(web_contents.get())
      ->NavigateAndCommit(devtools_url);

  blink::web_pref::WebPreferences web_preferences;
  RunOverrideWebPreferences(web_contents.get(), &web_preferences);

  EXPECT_TRUE(web_preferences.ai_ot_apis_enabled);
}

// Verifies the web preference is set to false in DevTools when
// kDevToolsAiOriginTrialsApis is disabled.
TEST_F(ChromeContentBrowserClientAIPrefsTest, DevToolsScheme_OTFlagEnabled) {
  feature_list_.InitWithFeatures(
      /*enabled_features=*/{},
      /*disabled_features=*/{features::kDevToolsAiOriginTrialsApis});

  const GURL devtools_url(
      base::StrCat({content::kChromeDevToolsScheme, "://foo"}));
  auto web_contents = CreateTestWebContents();
  content::WebContentsTester::For(web_contents.get())
      ->NavigateAndCommit(devtools_url);

  blink::web_pref::WebPreferences web_preferences;
  RunOverrideWebPreferences(web_contents.get(), &web_preferences);

  EXPECT_FALSE(web_preferences.ai_ot_apis_enabled);
}

// Verifies the web preference is set to false for non-DevTools schemes.
TEST_F(ChromeContentBrowserClientAIPrefsTest, NonDevToolsScheme) {
  feature_list_.InitWithFeatures(
      /*enabled_features=*/{features::kDevToolsAiOriginTrialsApis},
      /*disabled_features=*/{});

  const GURL normal_url("https://www.example.com");
  auto web_contents = CreateTestWebContents();
  content::WebContentsTester::For(web_contents.get())
      ->NavigateAndCommit(normal_url);

  blink::web_pref::WebPreferences web_preferences;

  RunOverrideWebPreferences(web_contents.get(), &web_preferences);

  EXPECT_FALSE(web_preferences.ai_ot_apis_enabled);
}

TEST_F(ChromeContentBrowserClientAIPrefsTest,
       ContextualTasksScheme_CsParamDark) {
  const GURL url("chrome://contextual-tasks?cs=1");
  auto web_contents = CreateTestWebContents();
  content::WebContentsTester::For(web_contents.get())->NavigateAndCommit(url);
  blink::web_pref::WebPreferences web_preferences;
  // Initialize to light mode to verify it changes to dark.
  web_preferences.preferred_color_scheme =
      blink::mojom::PreferredColorScheme::kLight;
  RunOverrideWebPreferences(web_contents.get(), &web_preferences);
  EXPECT_EQ(web_preferences.preferred_color_scheme,
            blink::mojom::PreferredColorScheme::kDark);
}
TEST_F(ChromeContentBrowserClientAIPrefsTest,
       ContextualTasksScheme_CsParamLight) {
  const GURL url("chrome://contextual-tasks?cs=0");
  auto web_contents = CreateTestWebContents();
  content::WebContentsTester::For(web_contents.get())->NavigateAndCommit(url);
  blink::web_pref::WebPreferences web_preferences;
  // Initialize to dark mode to verify it changes to light.
  web_preferences.preferred_color_scheme =
      blink::mojom::PreferredColorScheme::kDark;
  RunOverrideWebPreferences(web_contents.get(), &web_preferences);
  EXPECT_EQ(web_preferences.preferred_color_scheme,
            blink::mojom::PreferredColorScheme::kLight);
}

TEST_F(ChromeContentBrowserClientAIPrefsTest,
       ContextualTasksScheme_NoCsParamUsesProfileDarkMode) {
  const GURL url("chrome://contextual-tasks?task=123");
  Profile* otr_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  std::unique_ptr<content::WebContents> otr_web_contents =
      content::WebContentsTester::CreateTestWebContents(otr_profile, nullptr);
  content::WebContentsTester::For(otr_web_contents.get())
      ->NavigateAndCommit(url);
  blink::web_pref::WebPreferences web_preferences;
  // Initialize to light mode to verify it falls back to the profile's dark
  // mode preference when the URL has no `cs` query parameter.
  web_preferences.preferred_color_scheme =
      blink::mojom::PreferredColorScheme::kLight;
  RunOverrideWebPreferences(otr_web_contents.get(), &web_preferences);
  EXPECT_EQ(web_preferences.preferred_color_scheme,
            blink::mojom::PreferredColorScheme::kDark);
}
#if BUILDFLAG(ENABLE_PDF)
using ChromeContentBrowserClientPdfTest = ChromeRenderViewHostTestHarness;

TEST_F(ChromeContentBrowserClientPdfTest,
       OverrideLocalURLCrossOriginEmbedderPolicy) {
  NiceMock<content::MockNavigationHandle> navigation_handle;
  navigation_handle.set_render_frame_host(main_rfh());
  ON_CALL(navigation_handle, IsPdf).WillByDefault(Return(false));

  TestChromeContentBrowserClient browser_client;
  EXPECT_FALSE(
      browser_client
          .MaybeOverrideLocalURLCrossOriginEmbedderPolicy(&navigation_handle)
          .has_value());

  ON_CALL(navigation_handle, IsPdf).WillByDefault(Return(true));

  // The RFH is missing a parent, i.e. the PDF extension host.
  EXPECT_FALSE(
      browser_client
          .MaybeOverrideLocalURLCrossOriginEmbedderPolicy(&navigation_handle)
          .has_value());

  auto* pdf_embedder_tester = content::RenderFrameHostTester::For(main_rfh());
  pdf_embedder_tester->InitializeRenderFrameIfNeeded();
  content::RenderFrameHost* pdf_extension =
      pdf_embedder_tester->AppendChild("extension host");
  content::RenderFrameHost* pdf_content =
      content::RenderFrameHostTester::For(pdf_extension)
          ->AppendChild("content host");
  navigation_handle.set_render_frame_host(pdf_content);

  EXPECT_TRUE(
      browser_client
          .MaybeOverrideLocalURLCrossOriginEmbedderPolicy(&navigation_handle)
          .has_value());
}
#endif  // BUILDFLAG(ENABLE_PDF)

#if BUILDFLAG(ENABLE_PLUGINS)
using ChromeContentBrowserClientPluginThrottleTest =
    ChromeRenderViewHostTestHarness;

// A request without a navigation ID is not a navigation and must not
// receive the plugin response interceptor.
TEST_F(ChromeContentBrowserClientPluginThrottleTest,
       CreateURLLoaderThrottlesPluginInterceptorRequiresNavigationId) {
  ChromeContentBrowserClient client;

  network::ResourceRequest request;
  request.url = GURL("http://example.com/doc.pdf");
  request.destination = network::mojom::RequestDestination::kDocument;

  auto get_web_contents_cb =
      base::BindRepeating([]() -> content::WebContents* { return nullptr; });
  const content::FrameTreeNodeId frame_tree_node_id;

  std::vector<std::unique_ptr<blink::URLLoaderThrottle>> without_id =
      client.CreateURLLoaderThrottles(
          request, browser_context(), get_web_contents_cb,
          /*navigation_ui_data=*/nullptr, frame_tree_node_id,
          /*navigation_id=*/std::nullopt);
  std::vector<std::unique_ptr<blink::URLLoaderThrottle>> with_id =
      client.CreateURLLoaderThrottles(
          request, browser_context(), get_web_contents_cb,
          /*navigation_ui_data=*/nullptr, frame_tree_node_id,
          /*navigation_id=*/std::optional<int64_t>(123));

  static constexpr const char* kPluginResponseInterceptorThrottleName =
      "PluginResponseInterceptorURLLoaderThrottle";
  auto has_plugin_interceptor =
      [](const std::vector<std::unique_ptr<blink::URLLoaderThrottle>>&
             throttles) {
        return std::ranges::any_of(
            throttles,
            [](const std::unique_ptr<blink::URLLoaderThrottle>& throttle) {
              const char* name = throttle->NameForLoggingWillProcessResponse();
              return name && std::string_view(name) ==
                                 kPluginResponseInterceptorThrottleName;
            });
      };
  EXPECT_FALSE(has_plugin_interceptor(without_id));
  EXPECT_TRUE(has_plugin_interceptor(with_id));
}
#endif  // BUILDFLAG(ENABLE_PLUGINS)

#if BUILDFLAG(ENABLE_EXTENSIONS) && !BUILDFLAG(IS_ANDROID)
class ChromeContentBrowserClientMimeHandlerFilePickerTest
    : public ChromeRenderViewHostTestHarness {
 public:
  ChromeContentBrowserClientMimeHandlerFilePickerTest() = default;
  ~ChromeContentBrowserClientMimeHandlerFilePickerTest() override = default;

 protected:
  static constexpr char kMimeHandlerViewerUrl[] =
      "chrome-extension://extension_id1/viewer.html";

  content::RenderFrameHost* CreateChild(content::RenderFrameHost* parent,
                                        const std::string& name) {
    auto* parent_tester = content::RenderFrameHostTester::For(parent);
    parent_tester->InitializeRenderFrameIfNeeded();
    return parent_tester->AppendChild(name);
  }

  void SetCommittedOrigin(content::RenderFrameHost* host, const GURL& url) {
    content::RenderFrameHostTester::For(host)->InitializeRenderFrameIfNeeded();
    content::OverrideLastCommittedOrigin(host, url::Origin::Create(url));
  }

  content::RenderFrameHost* CreateMimeHandlerExtensionHost(
      content::RenderFrameHost* embedder_host,
      const GURL& extension_url) {
    content::RenderFrameHost* committed_host =
        extensions::mime_handler::LoadAndClaimStreamGetEmbedderHost(
            embedder_host,
            extensions::mime_handler::GenerateSampleStreamContainer(1),
            std::make_unique<extensions::MimeHandlerStreamDelegate>());
    if (!committed_host) {
      return nullptr;
    }

    content::RenderFrameHost* extension_host =
        CreateChild(committed_host, "extension");
    SetCommittedOrigin(extension_host, extension_url);
    auto* manager =
        extensions::mime_handler::MimeHandlerStreamManager::FromWebContents(
            web_contents());
    manager->SetExtensionFrameTreeNodeIdForTesting(
        committed_host, extension_host->GetFrameTreeNodeId());
    return extension_host;
  }
};

// Tests that a full-page MIME handler extension frame is allowed to show a
// file picker.
TEST_F(ChromeContentBrowserClientMimeHandlerFilePickerTest,
       FullPageMimeHandlerExtensionFrameAllowed) {
  content::RenderFrameHost* extension_host =
      CreateMimeHandlerExtensionHost(main_rfh(), GURL(kMimeHandlerViewerUrl));
  ASSERT_TRUE(extension_host);

  ChromeContentBrowserClient client;
  EXPECT_TRUE(client.IsCrossOriginSubframeAllowedToShowFilePicker(
      extension_host, url::Origin::Create(GURL(kMimeHandlerViewerUrl))));
}

// Tests that a MIME handler extension frame embedded under a non-main-frame
// embedder is allowed to show a file picker, even though the partitioning
// helper returns no synthetic top frame for that case.
TEST_F(ChromeContentBrowserClientMimeHandlerFilePickerTest,
       EmbeddedMimeHandlerExtensionFrameAllowed) {
  NavigateAndCommit(GURL("https://embedder.test/page"));
  content::RenderFrameHost* extension_host = CreateMimeHandlerExtensionHost(
      CreateChild(main_rfh(), "embedded-mime-handler"),
      GURL(kMimeHandlerViewerUrl));
  ASSERT_TRUE(extension_host);

  ChromeContentBrowserClient client;
  EXPECT_EQ(nullptr,
            client.GetEffectiveTopFrameForPartitioning(extension_host));
  EXPECT_TRUE(client.IsCrossOriginSubframeAllowedToShowFilePicker(
      extension_host, url::Origin::Create(GURL(kMimeHandlerViewerUrl))));
}

// Tests that a descendant of a MIME handler extension frame, at the same
// extension origin, is allowed to show a file picker.
TEST_F(ChromeContentBrowserClientMimeHandlerFilePickerTest,
       DescendantOfMimeHandlerExtensionFrameAllowed) {
  content::RenderFrameHost* extension_host =
      CreateMimeHandlerExtensionHost(main_rfh(), GURL(kMimeHandlerViewerUrl));
  ASSERT_TRUE(extension_host);
  content::RenderFrameHost* descendant =
      CreateChild(extension_host, "extension-descendant");
  SetCommittedOrigin(descendant,
                     GURL("chrome-extension://extension_id1/inner.html"));

  ChromeContentBrowserClient client;
  EXPECT_TRUE(client.IsCrossOriginSubframeAllowedToShowFilePicker(
      descendant, url::Origin::Create(GURL(kMimeHandlerViewerUrl))));
}

// Tests that an ordinary cross-origin extension subframe (not registered with
// the MIME handler stream manager) is denied a file picker.
TEST_F(ChromeContentBrowserClientMimeHandlerFilePickerTest,
       OrdinaryExtensionFrameDenied) {
  constexpr char kOrdinaryExtensionUrl[] =
      "chrome-extension://bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb/viewer.html";
  NavigateAndCommit(GURL("https://example.test/document"));
  content::RenderFrameHost* extension_host =
      CreateChild(main_rfh(), "ordinary-extension");
  SetCommittedOrigin(extension_host, GURL(kOrdinaryExtensionUrl));

  ChromeContentBrowserClient client;
  EXPECT_FALSE(client.IsCrossOriginSubframeAllowedToShowFilePicker(
      extension_host, url::Origin::Create(GURL(kOrdinaryExtensionUrl))));
}

// Tests that a request whose origin does not match the registered MIME handler
// extension host's committed origin is denied a file picker.
TEST_F(ChromeContentBrowserClientMimeHandlerFilePickerTest,
       MimeHandlerExtensionFrameWithMismatchedOriginDenied) {
  content::RenderFrameHost* extension_host =
      CreateMimeHandlerExtensionHost(main_rfh(), GURL(kMimeHandlerViewerUrl));
  ASSERT_TRUE(extension_host);

  ChromeContentBrowserClient client;
  EXPECT_FALSE(client.IsCrossOriginSubframeAllowedToShowFilePicker(
      extension_host,
      url::Origin::Create(GURL(
          "chrome-extension://bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb/viewer.html"))));
}

// Tests that a non-extension origin on a registered MIME handler extension host
// (e.g., an initial about:blank document inheriting the embedder's web origin)
// is denied a file picker.
TEST_F(ChromeContentBrowserClientMimeHandlerFilePickerTest,
       NonExtensionOriginOnExtensionHostDenied) {
  const GURL embedder_url("https://example.test/document.pdf");
  content::RenderFrameHost* extension_host =
      CreateMimeHandlerExtensionHost(main_rfh(), embedder_url);
  ASSERT_TRUE(extension_host);

  ChromeContentBrowserClient client;
  EXPECT_FALSE(client.IsCrossOriginSubframeAllowedToShowFilePicker(
      extension_host, url::Origin::Create(embedder_url)));
}

// Tests that GetEffectiveTopFrameForPartitioning() matches the extension host
// itself by FrameTreeNodeId before commit, while descendants require a
// committed handler origin.
TEST_F(ChromeContentBrowserClientMimeHandlerFilePickerTest,
       EffectiveTopFrameForPartitioning) {
  const GURL embedder_url("https://example.test/document.pdf");
  content::RenderFrameHost* extension_host =
      CreateMimeHandlerExtensionHost(main_rfh(), embedder_url);
  ASSERT_TRUE(extension_host);

  ChromeContentBrowserClient client;
  EXPECT_EQ(extension_host,
            client.GetEffectiveTopFrameForPartitioning(extension_host));

  content::RenderFrameHost* descendant =
      CreateChild(extension_host, "uncommitted-descendant");
  EXPECT_EQ(nullptr, client.GetEffectiveTopFrameForPartitioning(descendant));

  SetCommittedOrigin(extension_host, GURL(kMimeHandlerViewerUrl));
  EXPECT_EQ(extension_host,
            client.GetEffectiveTopFrameForPartitioning(descendant));
}

// Tests that an unregistered extension origin committed on a MIME handler
// extension host is denied a file picker.
TEST_F(ChromeContentBrowserClientMimeHandlerFilePickerTest,
       WrongExtensionOriginOnExtensionHostDenied) {
  const GURL other_extension_url(
      "chrome-extension://bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb/viewer.html");
  content::RenderFrameHost* extension_host =
      CreateMimeHandlerExtensionHost(main_rfh(), other_extension_url);
  ASSERT_TRUE(extension_host);

  ChromeContentBrowserClient client;
  EXPECT_FALSE(client.IsCrossOriginSubframeAllowedToShowFilePicker(
      extension_host, url::Origin::Create(other_extension_url)));
}

class ChromeContentBrowserClientMimeHandlerContainerPolicyTest
    : public ChromeContentBrowserClientMimeHandlerFilePickerTest {
 protected:
  static std::optional<network::ParsedPermissionsPolicy>
  GetContainerPolicyOverride(ChromeContentBrowserClient& client,
                             content::RenderFrameHost* rfh,
                             const GURL& url,
                             const url::Origin& origin) {
    ::testing::NiceMock<content::MockNavigationHandle> handle(url, rfh);
    ON_CALL(handle, GetOriginToCommit())
        .WillByDefault(::testing::Return(origin));
    return client.GetContainerPolicyOverrideForCommit(handle);
  }
};

// An ordinary top-level iframe without a MimeHandlerStreamManager does not
// crash or receive the override.
TEST_F(ChromeContentBrowserClientMimeHandlerContainerPolicyTest,
       NoStreamManagerReturnsNullopt) {
  const GURL handler_url(kMimeHandlerViewerUrl);
  const url::Origin handler_origin = url::Origin::Create(handler_url);
  ChromeContentBrowserClient client;

  NavigateAndCommit(GURL("https://example.test/page"));
  content::RenderFrameHost* ordinary_iframe =
      CreateChild(main_rfh(), "ordinary");
  EXPECT_EQ(std::nullopt,
            GetContainerPolicyOverride(client, ordinary_iframe, handler_url,
                                       handler_origin));
}

// An embedded (non-outermost-main-frame) MIME handler does not receive the
// override.
TEST_F(ChromeContentBrowserClientMimeHandlerContainerPolicyTest,
       EmbeddedMimeHandlerReturnsNullopt) {
  const GURL handler_url(kMimeHandlerViewerUrl);
  const url::Origin handler_origin = url::Origin::Create(handler_url);
  ChromeContentBrowserClient client;

  content::RenderFrameHost* embedded_extension_host =
      CreateMimeHandlerExtensionHost(
          CreateChild(main_rfh(), "embedded-mime-handler"),
          GURL("https://example.test/document.pdf"));
  ASSERT_TRUE(embedded_extension_host);
  EXPECT_EQ(std::nullopt,
            GetContainerPolicyOverride(client, embedded_extension_host,
                                       handler_url, handler_origin));
}

TEST_F(ChromeContentBrowserClientMimeHandlerContainerPolicyTest,
       RequiresRegisteredExtensionOrigin) {
  const GURL handler_url(kMimeHandlerViewerUrl);
  const url::Origin handler_origin = url::Origin::Create(handler_url);
  ChromeContentBrowserClient client;

  // Create the extension host with an initial non-extension origin to verify
  // pre-commit override handling before the handler origin commits.
  content::RenderFrameHost* extension_host = CreateMimeHandlerExtensionHost(
      main_rfh(), GURL("https://example.test/document.pdf"));
  ASSERT_TRUE(extension_host);

  // Cross-origin `about:blank`, handler-origin `about:blank`, mismatched
  // non-opaque origins, and opaque origins do not receive the override.
  const url::Origin other_origin =
      url::Origin::Create(GURL("https://other.test/"));
  EXPECT_EQ(std::nullopt, GetContainerPolicyOverride(client, extension_host,
                                                     GURL(url::kAboutBlankURL),
                                                     other_origin));
  EXPECT_EQ(std::nullopt, GetContainerPolicyOverride(client, extension_host,
                                                     GURL(url::kAboutBlankURL),
                                                     handler_origin));
  EXPECT_EQ(std::nullopt,
            GetContainerPolicyOverride(client, extension_host, handler_url,
                                       other_origin));
  EXPECT_EQ(std::nullopt,
            GetContainerPolicyOverride(client, extension_host, handler_url,
                                       handler_origin.DeriveNewOpaqueOrigin()));

  // The registered handler origin receives a self-scoped override rather than a
  // wildcard policy.
  std::optional<network::ParsedPermissionsPolicy> policy =
      GetContainerPolicyOverride(client, extension_host, handler_url,
                                 handler_origin);
  ASSERT_TRUE(policy.has_value());
  EXPECT_FALSE(policy->empty());
  for (const network::ParsedPermissionsPolicyDeclaration& decl : *policy) {
    ASSERT_FALSE(decl.matches_all_origins);
    ASSERT_EQ(handler_origin, decl.self_if_matches);
  }

  // Subsequent commits after the extension frame finishes navigating do not
  // receive the override.
  extensions::mime_handler::MimeHandlerStreamManager::FromWebContents(
      web_contents())
      ->GetClaimedStreamInfoForTesting(main_rfh())
      ->SetDidExtensionFinishNavigation();
  EXPECT_EQ(std::nullopt,
            GetContainerPolicyOverride(client, extension_host, handler_url,
                                       handler_origin));
}
#endif  // BUILDFLAG(ENABLE_EXTENSIONS) && !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
using ChromeContentBrowserClientUnboundedElementTest =
    ChromeRenderViewHostTestHarness;

TEST_F(ChromeContentBrowserClientUnboundedElementTest,
       IsUnboundedElementAllowed) {
  ChromeContentBrowserClient client;
  NavigateAndCommit(GURL("https://example.test/page"));
  EXPECT_FALSE(client.IsUnboundedElementAllowed(main_rfh()));

  scoped_refptr<const extensions::Extension> component_extension =
      extensions::ExtensionBuilder("Component Extension")
          .SetLocation(extensions::mojom::ManifestLocation::kComponent)
          .Build();
  extensions::ExtensionRegistry::Get(profile())->AddEnabled(
      component_extension);
  const extensions::ExtensionId kExtensionId = component_extension->id();

  content::RenderFrameHostTester::For(main_rfh())
      ->InitializeRenderFrameIfNeeded();
  content::RenderFrameHost* extension_rfh =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("extension");
  content::RenderFrameHostTester::For(extension_rfh)
      ->InitializeRenderFrameIfNeeded();
  content::OverrideLastCommittedOrigin(
      extension_rfh,
      url::Origin::Create(
          component_extension->ResolveExtensionURL("index.html")));

  EXPECT_FALSE(client.IsUnboundedElementAllowed(extension_rfh));

  class TestUnboundedConfigProvider
      : public extensions::ExtensionConfigProvider {
   public:
    explicit TestUnboundedConfigProvider(extensions::ExtensionId id)
        : extensions::ExtensionConfigProvider(std::move(id)) {}
    bool IsUnboundedElementAllowed() const override { return true; }
  };

  extensions::ExtensionConfigMapFactory::GetOrCreateForBrowserContext(profile())
      ->RegisterConfigProvider(
          std::make_unique<TestUnboundedConfigProvider>(kExtensionId));
  EXPECT_TRUE(client.IsUnboundedElementAllowed(extension_rfh));
  EXPECT_FALSE(
      client.IsUnboundedElementEscapingAllowed(extension_rfh, main_rfh()));

  NavigateAndCommit(GURL("https://www.google.com/search?q=test"));
  content::RenderFrameHostTester::For(main_rfh())
      ->InitializeRenderFrameIfNeeded();
  content::RenderFrameHost* google_extension_rfh =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("extension");
  content::RenderFrameHostTester::For(google_extension_rfh)
      ->InitializeRenderFrameIfNeeded();
  content::OverrideLastCommittedOrigin(
      google_extension_rfh,
      url::Origin::Create(
          component_extension->ResolveExtensionURL("index.html")));
  EXPECT_TRUE(client.IsUnboundedElementEscapingAllowed(google_extension_rfh,
                                                       main_rfh()));
  EXPECT_FALSE(
      client.IsUnboundedElementEscapingAllowed(main_rfh(), main_rfh()));
}
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

#if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || \
    BUILDFLAG(IS_WIN)
class ChromeContentBrowserClientHandleExternalProtocolTest
    : public ChromeRenderViewHostTestHarness {};

class MockWebContentsDelegate : public content::WebContentsDelegate {
 public:
  MOCK_METHOD(content::WebContents*,
              OpenURLFromTab,
              (content::WebContents*,
               const content::OpenURLParams&,
               base::OnceCallback<void(content::NavigationHandle&)>),
              (override));
};

TEST_F(ChromeContentBrowserClientHandleExternalProtocolTest,
       GoogleChromeSchemeFromOSAllowed) {
  ChromeContentBrowserClient client;
  base::test::ScopedFeatureList feature_list{features::kGoogleChromeScheme};

  std::string scheme = shell_integration::GetDirectLaunchUrlScheme();
  if (scheme.empty()) {
    GTEST_SKIP() << "Direct launch scheme not defined.";
  }

  MockWebContentsDelegate delegate;
  web_contents()->SetDelegate(&delegate);

  GURL url(scheme + ":http://example.com");
  mojo::PendingRemote<network::mojom::URLLoaderFactory> out_factory;

  bool opened = false;
  EXPECT_CALL(delegate, OpenURLFromTab)
      .WillOnce(
          [&opened](content::WebContents* source,
                    const content::OpenURLParams& params,
                    base::OnceCallback<void(content::NavigationHandle&)>) {
            EXPECT_EQ(GURL("http://example.com"), params.url);
            EXPECT_TRUE(params.is_renderer_initiated);
            opened = true;
            return nullptr;
          });

  bool handled = client.HandleExternalProtocol(
      url,
      base::BindRepeating(
          &ChromeContentBrowserClientHandleExternalProtocolTest::web_contents,
          base::Unretained(this)),
      content::FrameTreeNodeId(), nullptr, false, false,
      network::mojom::WebSandboxFlags::kNone, ui::PAGE_TRANSITION_LINK, false,
      std::nullopt, /*initiator_document=*/nullptr, net::IsolationInfo(),
      &out_factory);

  EXPECT_TRUE(handled);
  EXPECT_EQ(0, process()->bad_msg_count());

  // The navigation must not be started synchronously, since
  // HandleExternalProtocol is called from within the NavigationURLLoader of the
  // ongoing navigation, and opening the URL may destroy it
  // (https://crbug.com/589323185).
  EXPECT_FALSE(opened);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(opened);
}

// Tests that the deferred navigation is dropped if the WebContents is destroyed
// before it runs.
TEST_F(ChromeContentBrowserClientHandleExternalProtocolTest,
       GoogleChromeSchemeWebContentsDestroyedBeforeOpen) {
  ChromeContentBrowserClient client;
  base::test::ScopedFeatureList feature_list{features::kGoogleChromeScheme};

  std::string scheme = shell_integration::GetDirectLaunchUrlScheme();
  if (scheme.empty()) {
    GTEST_SKIP() << "Direct launch scheme not defined.";
  }

  MockWebContentsDelegate delegate;
  web_contents()->SetDelegate(&delegate);
  EXPECT_CALL(delegate, OpenURLFromTab).Times(0);

  GURL url(scheme + ":http://example.com");
  mojo::PendingRemote<network::mojom::URLLoaderFactory> out_factory;

  bool handled = client.HandleExternalProtocol(
      url,
      base::BindRepeating(
          &ChromeContentBrowserClientHandleExternalProtocolTest::web_contents,
          base::Unretained(this)),
      content::FrameTreeNodeId(), nullptr, false, false,
      network::mojom::WebSandboxFlags::kNone, ui::PAGE_TRANSITION_LINK, false,
      std::nullopt, /*initiator_document=*/nullptr, net::IsolationInfo(),
      &out_factory);
  EXPECT_TRUE(handled);

  DeleteContents();
  base::RunLoop().RunUntilIdle();
}

TEST_F(ChromeContentBrowserClientHandleExternalProtocolTest,
       GoogleChromeSchemeFromRendererBlocked) {
  ChromeContentBrowserClient client;
  base::test::ScopedFeatureList feature_list{features::kGoogleChromeScheme};

  std::string scheme = shell_integration::GetDirectLaunchUrlScheme();
  if (scheme.empty()) {
    GTEST_SKIP() << "Direct launch scheme not defined.";
  }

  GURL url(scheme + ":http://example.com");
  mojo::PendingRemote<network::mojom::URLLoaderFactory> out_factory;

  bool handled = client.HandleExternalProtocol(
      url,
      base::BindRepeating(
          &ChromeContentBrowserClientHandleExternalProtocolTest::web_contents,
          base::Unretained(this)),
      content::FrameTreeNodeId(), nullptr, false, false,
      network::mojom::WebSandboxFlags::kNone, ui::PAGE_TRANSITION_LINK, false,
      std::nullopt, main_rfh(), net::IsolationInfo(), &out_factory);

  EXPECT_FALSE(handled);
  EXPECT_EQ(1, process()->bad_msg_count());
}
#endif

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX)
// TODO(crbug.com/558598893): Build end-to-end browser test infrastructure that
// stages a dynamic patch and launches a real renderer process (including full
// Windows sandbox policy generation and extra DLL loading) to cover dynamic
// patching scenarios end-to-end.
class ChromeContentBrowserClientDynamicPatchTest : public testing::Test {
 public:
  void SetUp() override {
#if BUILDFLAG(IS_LINUX)
    // TODO(crbug.com/552312254): Remove once dedicated zygote for separate
    // renderer binary is supported.
    scoped_command_line_.GetProcessCommandLine()->AppendSwitch(
        switches::kNoZygote);
#endif
    // Set chrome::DIR_CHILD_MODULE_ROOT as the browser does at startup.
    ASSERT_TRUE(child_module::InitializeChildModuleRoot());
    modules_dir_ = base::PathService::CheckedGet(chrome::DIR_CHILD_MODULE_ROOT);
    TestingBrowserProcess::GetGlobal()->GetFeatures()->PreMainMessageLoopRun();
    auto* manager = TestingBrowserProcess::GetGlobal()
                        ->GetFeatures()
                        ->child_module_manager();
    ASSERT_NE(manager, nullptr);
    manager->WaitForInitialScanForTesting();
  }

  void TearDown() override {
    TestingBrowserProcess::GetGlobal()->TearDownGlobalFeaturesForTesting();
  }

  // Writes the directory and manifest sentinel file for `version` under
  // `modules_dir_`.
  void WritePatchFiles(const base::Version& version) {
    base::FilePath version_dir = modules_dir_.AppendASCII(version.GetString());
    EXPECT_TRUE(base::CreateDirectory(version_dir));
    EXPECT_TRUE(
        base::WriteFile(child_module::GetManifestPath(version_dir), ""));
  }

  // Creates a ready child module directory with a manifest sentinel for
  // `version`, re-runs the initial scan so `ChildModuleManager` observes
  // `version` synchronously as the latest available version, and returns the
  // expected renderer binary path.
  base::FilePath StagePatch(const base::Version& version) {
    GlobalFeatures* features =
        TestingBrowserProcess::GetGlobal()->GetFeatures();
    features->PostMainMessageLoopRun();
    WritePatchFiles(version);
    features->PreMainMessageLoopRun();
    child_module::ChildModuleManager* manager =
        features->child_module_manager();
    EXPECT_NE(manager, nullptr);
    if (manager) {
      manager->WaitForInitialScanForTesting();
      EXPECT_TRUE(manager->GetAvailableVersionsForTesting().contains(version));
    }
    return child_module::GetRendererBinaryPath(modules_dir_, version);
  }

  // TODO(crbug.com/558598893): Enable GetChildProcessPath tests on macOS once
  // macOS dynamic patching launcher is implemented.
#if BUILDFLAG(IS_LINUX)
  // Returns the expected renderer binary path when no dynamic patch is staged.
  base::FilePath GetUnpatchedRendererPath() const {
#if BUILDFLAG(ENABLE_SEPARATE_RENDERER_BINARY)
    if (base::FeatureList::IsEnabled(features::kSeparateRendererBinary)) {
      base::FilePath child_path;
      EXPECT_TRUE(base::PathService::Get(base::DIR_EXE, &child_path));
      return child_path.Append(chrome::kRendererProcessExecutableName);
    }
#endif
    return base::FilePath();
  }
#endif  // BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_WIN)
  base::CommandLine BuildChildCommandLineWithExtraSwitches(
      ChromeContentBrowserClient& client,
      content::RenderProcessHost& host,
      std::string_view process_type) {
    base::CommandLine cmd(base::CommandLine::NO_PROGRAM);
    cmd.AppendSwitchASCII(switches::kProcessType, process_type);
    client.AppendExtraCommandLineSwitches(&cmd, host.GetDeprecatedID());
    return cmd;
  }

  void ExpectRendererAndExtensionPrefetchTypes(
      ChromeContentBrowserClient& client,
      const base::CommandLine& renderer_cmd,
      app_launch_prefetch::SubprocessType expected_renderer_type,
      [[maybe_unused]] app_launch_prefetch::SubprocessType
          expected_extension_type) {
    EXPECT_EQ(client.GetRendererSubprocessType(renderer_cmd),
              expected_renderer_type);
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
    base::CommandLine extension_cmd = renderer_cmd;
    extension_cmd.AppendSwitch(extensions::switches::kExtensionProcess);
    EXPECT_EQ(client.GetRendererSubprocessType(extension_cmd),
              expected_extension_type);
#endif
  }

  void ExpectRendererSandboxExtraDll(
      ChromeContentBrowserClient& client,
      content::RenderProcessHost& host,
      [[maybe_unused]] base::FilePath::StringViewType dll_name) {
#if !defined(COMPONENT_BUILD) && !defined(ADDRESS_SANITIZER)
    EXPECT_THAT(
        client.GetRendererSandboxPolicyExtension(host.GetID()),
        ::testing::Optional(
            content::ContentBrowserClient::RendererSandboxPolicyExtension{
                .extra_dll = base::PathService::CheckedGet(base::DIR_MODULE)
                                 .Append(dll_name)}));
#endif
  }
#endif  // BUILDFLAG(IS_WIN)

 protected:
#if BUILDFLAG(IS_WIN)
  base::ScopedPathOverride path_override_{base::DIR_EXE};
#if BUILDFLAG(ENABLE_SEPARATE_RENDERER_BINARY)
  const base::ScopedClosureRunner reset_preread_group_{[] {
    const startup_metric_utils::PrereadExperimentGroup previous =
        startup_metric_utils::GetCommon().preread_group();
    startup_metric_utils::GetCommon().RecordPreReadTime(
        {}, {},
        startup_metric_utils::PrereadExperimentGroup::kSeparateParallel);
    return base::BindOnce(
        [](startup_metric_utils::PrereadExperimentGroup group) {
          startup_metric_utils::GetCommon().RecordPreReadTime({}, {}, group);
        },
        previous);
  }()};
#endif
#endif
  base::ScopedPathOverride user_data_dir_override_{chrome::DIR_USER_DATA};
  base::ScopedPathOverride child_module_root_override_{
      chrome::DIR_CHILD_MODULE_ROOT};
  base::test::ScopedCommandLine scoped_command_line_;
  base::test::ScopedFeatureList scoped_feature_list_{
      child_module::features::kDynamicPatching};
  content::BrowserTaskEnvironment task_environment_;
  TestingProfile profile_;
  // The directory in which the manager looks for patches.
  base::FilePath modules_dir_;
};

// TODO(crbug.com/558598893): Enable GetChildProcessPath tests on macOS once
// macOS dynamic patching launcher is implemented.
#if BUILDFLAG(IS_LINUX)
TEST_F(ChromeContentBrowserClientDynamicPatchTest,
       GetChildProcessPathReturnsPatchedBinary) {
  ChromeContentBrowserClient client;
  content::MockRenderProcessHost host1(&profile_);
  EXPECT_EQ(client.GetChildProcessPath(
                content::ChildProcessHost::CHILD_RENDERER, host1.GetID()),
            GetUnpatchedRendererPath());

  const base::Version kVersion("9999.0.0.1");
  base::FilePath patched_binary = StagePatch(kVersion);
  content::MockRenderProcessHost host2(&profile_);
  EXPECT_EQ(client.GetChildProcessPath(
                content::ChildProcessHost::CHILD_RENDERER, host2.GetID()),
            patched_binary);
  child_module::ChildModuleManager* manager =
      TestingBrowserProcess::GetGlobal()->GetFeatures()->child_module_manager();
  ASSERT_NE(manager, nullptr);
  EXPECT_THAT(
      manager->GetModuleForProcess(host2.GetID()).CopyAsOptional(),
      ::testing::Optional(child_module::ChildModuleManager::Module{
          .version = kVersion, .renderer_binary_path = patched_binary}));

  content::MockRenderProcessHost host3(&profile_);
  EXPECT_EQ(
      client.GetChildProcessPath(content::ChildProcessHost::CHILD_ALLOW_SELF |
                                     content::ChildProcessHost::CHILD_RENDERER,
                                 host3.GetID()),
      patched_binary);
}

TEST_F(ChromeContentBrowserClientDynamicPatchTest,
       GetChildProcessPathIgnoresNonRendererProcess) {
  ChromeContentBrowserClient client;
  StagePatch(base::Version("9999.0.0.1"));

  EXPECT_EQ(client.GetChildProcessPath(content::ChildProcessHost::CHILD_NORMAL,
                                       content::ChildProcessId()),
            base::FilePath());
  EXPECT_EQ(
      client.GetChildProcessPath(content::ChildProcessHost::CHILD_ALLOW_SELF,
                                 content::ChildProcessId()),
      base::FilePath());
}

TEST_F(ChromeContentBrowserClientDynamicPatchTest,
       GetChildProcessPathRequiresNoZygote) {
#if BUILDFLAG(ENABLE_SEPARATE_RENDERER_BINARY)
  base::test::ScopedFeatureList disable_separate_renderer;
  disable_separate_renderer.InitAndDisableFeature(
      features::kSeparateRendererBinary);
#endif
  ChromeContentBrowserClient client;
  content::MockRenderProcessHost host(&profile_);
  StagePatch(base::Version("9999.0.0.1"));
  scoped_command_line_.GetProcessCommandLine()->RemoveSwitch(
      switches::kNoZygote);

  EXPECT_EQ(client.GetChildProcessPath(
                content::ChildProcessHost::CHILD_RENDERER, host.GetID()),
            base::FilePath());
}
#endif  // BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_WIN)
TEST_F(ChromeContentBrowserClientDynamicPatchTest,
       AppendChildModuleVersionSwitch) {
  ChromeContentBrowserClient client;
  content::MockRenderProcessHost process_host(&profile_);
  base::CommandLine cmd = BuildChildCommandLineWithExtraSwitches(
      client, process_host, switches::kRendererProcess);
  EXPECT_FALSE(cmd.HasSwitch(switches::kChildModuleVersion));
  EXPECT_FALSE(cmd.HasSwitch(switches::kChildModuleUserPathComponent));

  const base::FilePath patched_binary = StagePatch(base::Version("9999.0.0.1"));
  base::CommandLine patched_cmd = BuildChildCommandLineWithExtraSwitches(
      client, process_host, switches::kRendererProcess);
  EXPECT_EQ(patched_cmd.GetSwitchValueASCII(switches::kChildModuleVersion),
            "9999.0.0.1");
  // The renderer loads the patched binary that the browser allows it to load.
  EXPECT_EQ(
      child_module::GetRendererBinaryPath(
          child_module::GetModulesDirForUser(patched_cmd.GetSwitchValuePath(
              switches::kChildModuleUserPathComponent)),
          base::Version(
              patched_cmd.GetSwitchValueASCII(switches::kChildModuleVersion))),
      patched_binary);
}

TEST_F(ChromeContentBrowserClientDynamicPatchTest,
       DoNotAppendSwitchForNonRendererProcess) {
  ChromeContentBrowserClient client;
  content::MockRenderProcessHost process_host(&profile_);
  StagePatch(base::Version("9999.0.0.1"));

  base::CommandLine cmd = BuildChildCommandLineWithExtraSwitches(
      client, process_host, switches::kUtilityProcess);
  EXPECT_FALSE(cmd.HasSwitch(switches::kChildModuleVersion));
  EXPECT_FALSE(cmd.HasSwitch(switches::kChildModuleUserPathComponent));
}

TEST_F(ChromeContentBrowserClientDynamicPatchTest,
       GetRendererSandboxPolicyExtension) {
  ChromeContentBrowserClient client(/*launched_from_main_dll_loader=*/true);
  content::MockRenderProcessHost process_host(&profile_);
#if defined(COMPONENT_BUILD) || defined(ADDRESS_SANITIZER)
  EXPECT_EQ(client.GetRendererSandboxPolicyExtension(process_host.GetID()),
            std::nullopt);
#else
#if BUILDFLAG(ENABLE_SEPARATE_RENDERER_BINARY)
  const base::FilePath default_dll =
      base::PathService::CheckedGet(base::DIR_MODULE)
          .Append(chrome::kRendererDll);
#else
  const base::FilePath default_dll =
      base::PathService::CheckedGet(base::DIR_MODULE)
          .Append(chrome::kBrowserResourcesDll);
#endif
  EXPECT_THAT(client.GetRendererSandboxPolicyExtension(process_host.GetID()),
              ::testing::Optional(
                  content::ContentBrowserClient::RendererSandboxPolicyExtension{
                      .extra_dll = default_dll}));

  const base::Version version("9999.0.0.1");
  base::FilePath patched_binary = StagePatch(version);
  BuildChildCommandLineWithExtraSwitches(client, process_host,
                                         switches::kRendererProcess);
  EXPECT_THAT(
      client.GetRendererSandboxPolicyExtension(process_host.GetID()),
      ::testing::Optional(
          content::ContentBrowserClient::RendererSandboxPolicyExtension{
              .tag_suffix = version.GetString(), .extra_dll = patched_binary}));
#endif  // defined(COMPONENT_BUILD) || defined(ADDRESS_SANITIZER)
}

TEST_F(ChromeContentBrowserClientDynamicPatchTest,
       GetRendererSandboxPolicyExtensionReturnsNulloptWithoutMainDllLoader) {
  ChromeContentBrowserClient client;
  content::MockRenderProcessHost process_host(&profile_);
  StagePatch(base::Version("9999.0.0.1"));
  BuildChildCommandLineWithExtraSwitches(client, process_host,
                                         switches::kRendererProcess);
  EXPECT_EQ(client.GetRendererSandboxPolicyExtension(process_host.GetID()),
            std::nullopt);
}

TEST_F(ChromeContentBrowserClientDynamicPatchTest,
       GetRendererSubprocessTypeStagedDynamicPatch) {
  StagePatch(base::Version("9999.0.0.1"));
  ChromeContentBrowserClient client;

  content::MockRenderProcessHost host(&profile_);
  base::CommandLine renderer_cmd = BuildChildCommandLineWithExtraSwitches(
      client, host, switches::kRendererProcess);
  ASSERT_TRUE(renderer_cmd.HasSwitch(switches::kChildModuleVersion));
  ExpectRendererAndExtensionPrefetchTypes(
      client, renderer_cmd,
      app_launch_prefetch::SubprocessType::kRendererChildModule,
      app_launch_prefetch::SubprocessType::kExtensionChildModule);
}

TEST_F(ChromeContentBrowserClientDynamicPatchTest,
       GetRendererSubprocessTypeDynamicPatchAlpfBucketDisabled) {
  base::test::ScopedFeatureList disable_alpf_bucket;
  disable_alpf_bucket.InitAndDisableFeature(
      features::kSeparateRendererAlpfBucket);
  StagePatch(base::Version("9999.0.0.1"));
  ChromeContentBrowserClient client;

  content::MockRenderProcessHost patched_host(&profile_);
  base::CommandLine patched_cmd = BuildChildCommandLineWithExtraSwitches(
      client, patched_host, switches::kRendererProcess);
  ASSERT_TRUE(patched_cmd.HasSwitch(switches::kChildModuleVersion));
  ExpectRendererAndExtensionPrefetchTypes(
      client, patched_cmd, app_launch_prefetch::SubprocessType::kRenderer,
      app_launch_prefetch::SubprocessType::kExtension);
}

TEST_F(ChromeContentBrowserClientDynamicPatchTest,
       GetRendererSubprocessTypeUnpatchedDoesNotActivateTrial) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kSeparateRendererAlpfBucket, {}}},
      {
#if BUILDFLAG(ENABLE_SEPARATE_RENDERER_BINARY)
          features::kSeparateRendererBinary,
#endif
      });
  base::FieldTrial* trial =
      base::FeatureList::GetFieldTrial(features::kSeparateRendererAlpfBucket);
  ASSERT_NE(trial, nullptr);
  ASSERT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  ChromeContentBrowserClient client(/*launched_from_main_dll_loader=*/true);
  content::MockRenderProcessHost unpatched_host(&profile_);
  base::CommandLine unpatched_cmd = BuildChildCommandLineWithExtraSwitches(
      client, unpatched_host, switches::kRendererProcess);
  ASSERT_FALSE(unpatched_cmd.HasSwitch(switches::kChildModuleVersion));
#if BUILDFLAG(ENABLE_SEPARATE_RENDERER_BINARY)
  ASSERT_FALSE(unpatched_cmd.HasSwitch(switches::kSeparateRendererBinary));
#endif
  ExpectRendererAndExtensionPrefetchTypes(
      client, unpatched_cmd, app_launch_prefetch::SubprocessType::kRenderer,
      app_launch_prefetch::SubprocessType::kExtension);
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));
}

#if BUILDFLAG(ENABLE_SEPARATE_RENDERER_BINARY)
TEST_F(ChromeContentBrowserClientDynamicPatchTest,
       GetRendererSubprocessTypeSeparateBinaryEnabled) {
  ChromeContentBrowserClient client(/*launched_from_main_dll_loader=*/true);

  content::MockRenderProcessHost host(&profile_);
  base::CommandLine renderer_cmd = BuildChildCommandLineWithExtraSwitches(
      client, host, switches::kRendererProcess);
  ASSERT_TRUE(renderer_cmd.HasSwitch(switches::kSeparateRendererBinary));
  ExpectRendererAndExtensionPrefetchTypes(
      client, renderer_cmd,
      app_launch_prefetch::SubprocessType::kRendererChildModule,
      app_launch_prefetch::SubprocessType::kExtensionChildModule);
}
#endif  // BUILDFLAG(ENABLE_SEPARATE_RENDERER_BINARY)
#endif  // BUILDFLAG(IS_WIN)

TEST_F(ChromeContentBrowserClientDynamicPatchTest,
       DoesNotQueryOrAppendWhenDisabled) {
  auto* features = TestingBrowserProcess::GetGlobal()->GetFeatures();
  features->PostMainMessageLoopRun();

  scoped_feature_list_.Reset();
  scoped_feature_list_.InitAndDisableFeature(
      child_module::features::kDynamicPatching);

  WritePatchFiles(base::Version("9999.0.0.1"));

  features->PreMainMessageLoopRun();
  EXPECT_EQ(features->child_module_manager(), nullptr);

  // TODO(crbug.com/558598893): Add macOS assertion once macOS dynamic patching
  // launcher is implemented.
#if BUILDFLAG(IS_LINUX)
  ChromeContentBrowserClient client;
  content::MockRenderProcessHost process_host(&profile_);
  EXPECT_EQ(
      client.GetChildProcessPath(content::ChildProcessHost::CHILD_RENDERER,
                                 process_host.GetID()),
      GetUnpatchedRendererPath());
#elif BUILDFLAG(IS_WIN)
  ChromeContentBrowserClient client;
  content::MockRenderProcessHost process_host(&profile_);
  base::CommandLine cmd = BuildChildCommandLineWithExtraSwitches(
      client, process_host, switches::kRendererProcess);
  EXPECT_FALSE(cmd.HasSwitch(switches::kChildModuleVersion));
#endif
}

TEST_F(ChromeContentBrowserClientDynamicPatchTest, DynamicallyToggledByPolicy) {
  ChromeContentBrowserClient client;
  content::MockRenderProcessHost process_host(&profile_);
  base::FilePath patched_binary = StagePatch(base::Version("9999.0.0.1"));
  PrefService* local_state = TestingBrowserProcess::GetGlobal()->local_state();

  local_state->SetBoolean(prefs::kDynamicPatchingEnabled, false);
#if BUILDFLAG(IS_LINUX)
  EXPECT_EQ(
      client.GetChildProcessPath(content::ChildProcessHost::CHILD_RENDERER,
                                 process_host.GetID()),
      GetUnpatchedRendererPath());
#elif BUILDFLAG(IS_WIN)
  base::CommandLine disabled_cmd = BuildChildCommandLineWithExtraSwitches(
      client, process_host, switches::kRendererProcess);
  EXPECT_FALSE(disabled_cmd.HasSwitch(switches::kChildModuleVersion));
#endif

  local_state->SetBoolean(prefs::kDynamicPatchingEnabled, true);
#if BUILDFLAG(IS_LINUX)
  EXPECT_EQ(
      client.GetChildProcessPath(content::ChildProcessHost::CHILD_RENDERER,
                                 process_host.GetID()),
      patched_binary);
#elif BUILDFLAG(IS_WIN)
  base::CommandLine enabled_cmd = BuildChildCommandLineWithExtraSwitches(
      client, process_host, switches::kRendererProcess);
  EXPECT_EQ(enabled_cmd.GetSwitchValueASCII(switches::kChildModuleVersion),
            "9999.0.0.1");
#endif
}

#if BUILDFLAG(ENABLE_SEPARATE_RENDERER_BINARY)
#if BUILDFLAG(IS_LINUX)
TEST_F(ChromeContentBrowserClientDynamicPatchTest,
       SeparateRendererBinaryEnabledByDefault) {
  ChromeContentBrowserClient client;
  content::MockRenderProcessHost host(&profile_);
  EXPECT_EQ(client.GetChildProcessPath(
                content::ChildProcessHost::CHILD_RENDERER, host.GetID()),
            base::PathService::CheckedGet(base::DIR_EXE)
                .Append(chrome::kRendererProcessExecutableName));
}

TEST_F(ChromeContentBrowserClientDynamicPatchTest,
       SeparateRendererBinaryStagedPatchPrecedence) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kSeparateRendererBinary, {});
  base::FieldTrial* trial =
      base::FeatureList::GetFieldTrial(features::kSeparateRendererBinary);
  ASSERT_NE(trial, nullptr);
  ASSERT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  const base::FilePath patched_binary = StagePatch(base::Version("9999.0.0.1"));
  ChromeContentBrowserClient client;
  content::MockRenderProcessHost patched_host(&profile_);
  EXPECT_EQ(
      client.GetChildProcessPath(content::ChildProcessHost::CHILD_RENDERER,
                                 patched_host.GetID()),
      patched_binary);
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  TestingBrowserProcess::GetGlobal()->local_state()->SetBoolean(
      prefs::kDynamicPatchingEnabled, false);
  content::MockRenderProcessHost unpatched_host(&profile_);
  EXPECT_EQ(
      client.GetChildProcessPath(content::ChildProcessHost::CHILD_RENDERER,
                                 unpatched_host.GetID()),
      base::PathService::CheckedGet(base::DIR_EXE)
          .Append(chrome::kRendererProcessExecutableName));
  EXPECT_TRUE(base::FieldTrialList::IsTrialActive(trial->trial_name()));
}

TEST_F(ChromeContentBrowserClientDynamicPatchTest,
       SeparateRendererBinaryDisabledReturnsEmptyPath) {
  base::test::ScopedFeatureList disable_separate_renderer;
  disable_separate_renderer.InitAndDisableFeature(
      features::kSeparateRendererBinary);

  ChromeContentBrowserClient client;
  content::MockRenderProcessHost host(&profile_);
  EXPECT_EQ(client.GetChildProcessPath(
                content::ChildProcessHost::CHILD_RENDERER, host.GetID()),
            base::FilePath());
}
#endif  // BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_WIN)
TEST_F(ChromeContentBrowserClientDynamicPatchTest,
       SeparateRendererBinaryIgnoresNonRendererProcess) {
  ChromeContentBrowserClient client(/*launched_from_main_dll_loader=*/true);
  content::MockRenderProcessHost host(&profile_);

  base::CommandLine utility_cmd = BuildChildCommandLineWithExtraSwitches(
      client, host, switches::kUtilityProcess);
  EXPECT_FALSE(utility_cmd.HasSwitch(switches::kSeparateRendererBinary));
}

TEST_F(ChromeContentBrowserClientDynamicPatchTest,
       SeparateRendererBinarySkippedWithoutMainDllLoader) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kSeparateRendererBinary, {});
  base::FieldTrial* trial =
      base::FeatureList::GetFieldTrial(features::kSeparateRendererBinary);
  ASSERT_NE(trial, nullptr);
  ASSERT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  ChromeContentBrowserClient client;
  content::MockRenderProcessHost host(&profile_);
  base::CommandLine renderer_cmd = BuildChildCommandLineWithExtraSwitches(
      client, host, switches::kRendererProcess);
  EXPECT_FALSE(renderer_cmd.HasSwitch(switches::kSeparateRendererBinary));
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));
}

TEST_F(ChromeContentBrowserClientDynamicPatchTest,
       SeparateRendererBinaryStagedPatchPrecedence) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kSeparateRendererBinary, {});
  base::FieldTrial* trial =
      base::FeatureList::GetFieldTrial(features::kSeparateRendererBinary);
  ASSERT_NE(trial, nullptr);
  ASSERT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  const base::Version version("9999.0.0.1");
  [[maybe_unused]] const base::FilePath patched_binary = StagePatch(version);

  ChromeContentBrowserClient client(/*launched_from_main_dll_loader=*/true);
  content::MockRenderProcessHost patched_host(&profile_);
  base::CommandLine patched_cmd = BuildChildCommandLineWithExtraSwitches(
      client, patched_host, switches::kRendererProcess);
  EXPECT_FALSE(patched_cmd.HasSwitch(switches::kSeparateRendererBinary));
  EXPECT_EQ(patched_cmd.GetSwitchValueASCII(switches::kChildModuleVersion),
            version.GetString());
#if !defined(COMPONENT_BUILD) && !defined(ADDRESS_SANITIZER)
  EXPECT_THAT(
      client.GetRendererSandboxPolicyExtension(patched_host.GetID()),
      ::testing::Optional(
          content::ContentBrowserClient::RendererSandboxPolicyExtension{
              .tag_suffix = version.GetString(), .extra_dll = patched_binary}));
#endif
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  TestingBrowserProcess::GetGlobal()->local_state()->SetBoolean(
      prefs::kDynamicPatchingEnabled, false);
  content::MockRenderProcessHost unpatched_host(&profile_);
  base::CommandLine unpatched_cmd = BuildChildCommandLineWithExtraSwitches(
      client, unpatched_host, switches::kRendererProcess);
  EXPECT_TRUE(unpatched_cmd.HasSwitch(switches::kSeparateRendererBinary));
#if !defined(COMPONENT_BUILD) && !defined(ADDRESS_SANITIZER)
  EXPECT_THAT(
      client.GetRendererSandboxPolicyExtension(unpatched_host.GetID()),
      ::testing::Optional(
          content::ContentBrowserClient::RendererSandboxPolicyExtension{
              .extra_dll = base::PathService::CheckedGet(base::DIR_MODULE)
                               .Append(chrome::kRendererDll)}));
#endif
  EXPECT_TRUE(base::FieldTrialList::IsTrialActive(trial->trial_name()));
}

TEST_F(ChromeContentBrowserClientDynamicPatchTest,
       SeparateRendererBinaryDisabledUsesMainDll) {
  base::test::ScopedFeatureList disable_separate_renderer;
  disable_separate_renderer.InitAndDisableFeature(
      features::kSeparateRendererBinary);

  ChromeContentBrowserClient client(/*launched_from_main_dll_loader=*/true);
  content::MockRenderProcessHost host(&profile_);
  base::CommandLine disabled_cmd = BuildChildCommandLineWithExtraSwitches(
      client, host, switches::kRendererProcess);
  EXPECT_FALSE(disabled_cmd.HasSwitch(switches::kSeparateRendererBinary));

#if !defined(COMPONENT_BUILD) && !defined(ADDRESS_SANITIZER)
  EXPECT_THAT(
      client.GetRendererSandboxPolicyExtension(host.GetID()),
      ::testing::Optional(
          content::ContentBrowserClient::RendererSandboxPolicyExtension{
              .extra_dll = base::PathService::CheckedGet(base::DIR_MODULE)
                               .Append(chrome::kBrowserResourcesDll)}));
#endif
}

TEST_F(ChromeContentBrowserClientDynamicPatchTest,
       SeparateRendererBinaryInSeparateArm) {
  const base::AutoReset<base::TimeTicks> entry_override =
      startup_metric_utils::GetCommon().SetChromeMainEntryTimeForTesting(
          base::TimeTicks::Now());
  const base::ScopedClosureRunner reset_ssd =
      performance_manager::SetChromeDllOnSsdForTesting(/*on_fixed_ssd=*/false);

  ChromeContentBrowserClient client(/*launched_from_main_dll_loader=*/true);
  content::MockRenderProcessHost host(&profile_);
  base::CommandLine cmd = BuildChildCommandLineWithExtraSwitches(
      client, host, switches::kRendererProcess);
  EXPECT_TRUE(cmd.HasSwitch(switches::kSeparateRendererBinary));
  EXPECT_TRUE(cmd.HasSwitch(switches::kNoPreReadMainDll));
  ExpectRendererSandboxExtraDll(client, host, chrome::kRendererDll);
}

TEST_F(ChromeContentBrowserClientDynamicPatchTest,
       SeparateRendererBinaryIgnoredInNonSeparateArm) {
  startup_metric_utils::GetCommon().RecordPreReadTime(
      {}, {}, startup_metric_utils::PrereadExperimentGroup::kSynchronous);
  const base::ScopedClosureRunner reset_ssd =
      performance_manager::SetChromeDllOnSsdForTesting(/*on_fixed_ssd=*/false);

  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kSeparateRendererBinary, {});
  base::FieldTrial* trial =
      base::FeatureList::GetFieldTrial(features::kSeparateRendererBinary);
  ASSERT_NE(trial, nullptr);
  ASSERT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  ChromeContentBrowserClient client(/*launched_from_main_dll_loader=*/true);
  content::MockRenderProcessHost host(&profile_);
  base::CommandLine cmd = BuildChildCommandLineWithExtraSwitches(
      client, host, switches::kRendererProcess);
  EXPECT_FALSE(cmd.HasSwitch(switches::kSeparateRendererBinary));
  EXPECT_FALSE(cmd.HasSwitch(switches::kNoPreReadMainDll));
  ExpectRendererSandboxExtraDll(client, host, chrome::kBrowserResourcesDll);
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));
}

TEST_F(ChromeContentBrowserClientDynamicPatchTest,
       SeparateRendererBinaryCommandLineOverrideEnablesInNonSeparateArm) {
  startup_metric_utils::GetCommon().RecordPreReadTime(
      {}, {}, startup_metric_utils::PrereadExperimentGroup::kSynchronous);
  base::test::ScopedFeatureList enable_from_command_line;
  enable_from_command_line.InitFromCommandLine(
      features::kSeparateRendererBinary.name, /*disable_features=*/"");
  const base::ScopedClosureRunner reset_ssd =
      performance_manager::SetChromeDllOnSsdForTesting(/*on_fixed_ssd=*/false);

  ChromeContentBrowserClient client(/*launched_from_main_dll_loader=*/true);
  content::MockRenderProcessHost host(&profile_);
  base::CommandLine cmd = BuildChildCommandLineWithExtraSwitches(
      client, host, switches::kRendererProcess);
  EXPECT_TRUE(cmd.HasSwitch(switches::kSeparateRendererBinary));
  EXPECT_FALSE(cmd.HasSwitch(switches::kNoPreReadMainDll));
  ExpectRendererSandboxExtraDll(client, host, chrome::kRendererDll);
}
#endif  // BUILDFLAG(IS_WIN)
#endif  // BUILDFLAG(ENABLE_SEPARATE_RENDERER_BINARY)
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX)

class ChromeContentBrowserClientDiskCacheDirTest
    : public ChromeContentBrowserClientTest {
 protected:
  void SetUp() override {
    ChromeContentBrowserClientTest::SetUp();

    ASSERT_TRUE(dedicated_temp_dir_.CreateUniqueTempDir());
    home_override_ = std::make_unique<base::ScopedPathOverride>(base::DIR_HOME);
    ASSERT_TRUE(base::PathService::Get(base::DIR_HOME, &home_dir_));

    const base::FilePath config_dir = home_dir_.AppendASCII(".config");
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
    xdg_config_override_ =
        std::make_unique<base::ScopedEnvironmentVariableOverride>(
            "XDG_CONFIG_HOME", config_dir.value());
#elif BUILDFLAG(IS_MAC)
    app_data_override_ = std::make_unique<base::ScopedPathOverride>(
        base::DIR_APP_DATA, config_dir, /*is_absolute=*/true, /*create=*/true);
#endif
    user_data_dir_ = config_dir.AppendASCII("google-chrome");
    user_data_override_ = std::make_unique<base::ScopedPathOverride>(
        chrome::DIR_USER_DATA, user_data_dir_, /*is_absolute=*/true,
        /*create=*/true);

#if BUILDFLAG(IS_POSIX)
    cache_override_ = std::make_unique<base::ScopedPathOverride>(
        base::DIR_CACHE, home_dir_.AppendASCII(".cache").AppendASCII("sub"),
        /*is_absolute=*/true, /*create=*/true);
#endif

    chrome::GetUserCacheDirectory(user_data_dir_, &cache_dir_);
    ASSERT_NE(cache_dir_, base::FilePath());

    testing_local_state()->RemoveManagedPref(prefs::kDiskCacheDir);
    testing_local_state()->ClearPref(prefs::kDiskCacheDir);
    testing_local_state()->RemoveManagedPref(prefs::kDiskCacheSize);
    testing_local_state()->ClearPref(prefs::kDiskCacheSize);

    default_dirs_ =
        GetNetworkContextsParentDirsForManagedPref(base::FilePath());
    ChromeContentBrowserClient client;
    default_code_cache_path_ =
        client.GetGeneratedCodeCacheSettings(&profile_).path();
  }

  void TearDown() override {
    testing_local_state()->RemoveManagedPref(prefs::kDiskCacheDir);
    testing_local_state()->ClearPref(prefs::kDiskCacheDir);
    testing_local_state()->RemoveManagedPref(prefs::kDiskCacheSize);
    testing_local_state()->ClearPref(prefs::kDiskCacheSize);
    ChromeContentBrowserClientTest::TearDown();
  }

  TestingPrefServiceSimple* testing_local_state() {
    return TestingBrowserProcess::GetGlobal()->GetTestingLocalState();
  }

  // Configures `prefs::kDiskCacheDir` as a managed preference (or removes it
  // when `pref_cache_dir` is empty), initializes a `ChromeContentBrowserClient`
  // on the UI thread, and returns its `GetNetworkContextsParentDirectory()`.
  std::vector<base::FilePath> GetNetworkContextsParentDirsForManagedPref(
      const base::FilePath& pref_cache_dir) {
    testing_local_state()->ClearPref(prefs::kDiskCacheDir);
    if (pref_cache_dir.empty()) {
      testing_local_state()->RemoveManagedPref(prefs::kDiskCacheDir);
    } else {
      testing_local_state()->SetManagedPref(
          prefs::kDiskCacheDir, base::FilePathToValue(pref_cache_dir));
    }
    ChromeContentBrowserClient client;
    client.InitOnUIThread();
    return client.GetNetworkContextsParentDirectory();
  }

  // Initializes a `ChromeContentBrowserClient` on the UI thread and returns its
  // `GetNetworkContextsParentDirectory()` using the current `local_state`.
  std::vector<base::FilePath> GetNetworkContextsParentDirs() {
    ChromeContentBrowserClient client;
    client.InitOnUIThread();
    return client.GetNetworkContextsParentDirectory();
  }

  // Configures `prefs::kDiskCacheDir` as a managed preference (or removes it
  // when `pref_cache_dir` is empty), initializes a `ChromeContentBrowserClient`
  // on the UI thread, and returns its `GetNetworkContextsCacheDirectory()`.
  std::optional<base::FilePath> GetNetworkContextsCacheDirForManagedPref(
      const base::FilePath& pref_cache_dir) {
    testing_local_state()->ClearPref(prefs::kDiskCacheDir);
    if (pref_cache_dir.empty()) {
      testing_local_state()->RemoveManagedPref(prefs::kDiskCacheDir);
    } else {
      testing_local_state()->SetManagedPref(
          prefs::kDiskCacheDir, base::FilePathToValue(pref_cache_dir));
    }
    ChromeContentBrowserClient client;
    client.InitOnUIThread();
    return client.GetNetworkContextsCacheDirectory();
  }

  base::ScopedTempDir dedicated_temp_dir_;
  std::unique_ptr<base::ScopedPathOverride> home_override_;
  base::FilePath home_dir_;
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
  std::unique_ptr<base::ScopedEnvironmentVariableOverride> xdg_config_override_;
#elif BUILDFLAG(IS_MAC)
  std::unique_ptr<base::ScopedPathOverride> app_data_override_;
#endif
  base::FilePath user_data_dir_;
  std::unique_ptr<base::ScopedPathOverride> user_data_override_;
#if BUILDFLAG(IS_POSIX)
  std::unique_ptr<base::ScopedPathOverride> cache_override_;
#endif
  base::FilePath cache_dir_;
  std::vector<base::FilePath> default_dirs_;
  base::FilePath default_code_cache_path_;
};

TEST_F(ChromeContentBrowserClientDiskCacheDirTest,
       GetNetworkContextsParentDirectoryRejectsRelativePath) {
  const base::FilePath relative_dir(FILE_PATH_LITERAL("relative/cache"));
  EXPECT_EQ(GetNetworkContextsParentDirsForManagedPref(relative_dir),
            default_dirs_);
}

TEST_F(ChromeContentBrowserClientDiskCacheDirTest,
       GetNetworkContextsParentDirectoryRejectsParentReferencingPath) {
  const base::FilePath parent_ref_dir =
      home_dir_.AppendASCII("cache")
          .Append(base::FilePath::kParentDirectory)
          .Append(base::FilePath::kParentDirectory);
  EXPECT_EQ(GetNetworkContextsParentDirsForManagedPref(parent_ref_dir),
            default_dirs_);
}

TEST_F(ChromeContentBrowserClientDiskCacheDirTest,
       GetNetworkContextsParentDirectorySkipsUserDataDirAndSubdir) {
  EXPECT_EQ(GetNetworkContextsParentDirsForManagedPref(user_data_dir_),
            default_dirs_);
  EXPECT_EQ(GetNetworkContextsParentDirsForManagedPref(
                user_data_dir_.AppendASCII("SubCache")),
            default_dirs_);
}

TEST_F(ChromeContentBrowserClientDiskCacheDirTest,
       GetNetworkContextsParentDirectorySkipsDefaultCacheDirAndSubdir) {
  EXPECT_EQ(GetNetworkContextsParentDirsForManagedPref(cache_dir_),
            default_dirs_);
  EXPECT_EQ(GetNetworkContextsParentDirsForManagedPref(
                cache_dir_.AppendASCII("SubCache")),
            default_dirs_);
}

TEST_F(ChromeContentBrowserClientDiskCacheDirTest,
       GetNetworkContextsParentDirectoryAcceptsManagedDedicatedDir) {
  using ::testing::Contains;
  const base::FilePath dedicated_cache_dir =
      home_dir_.AppendASCII("my_chrome_cache");
  EXPECT_THAT(GetNetworkContextsParentDirsForManagedPref(
                  dedicated_cache_dir.AsEndingWithSeparator()),
              Contains(dedicated_cache_dir));
  EXPECT_THAT(
      GetNetworkContextsParentDirsForManagedPref(dedicated_temp_dir_.GetPath()),
      Contains(dedicated_temp_dir_.GetPath()));
}

TEST_F(ChromeContentBrowserClientDiskCacheDirTest,
       GetNetworkContextsParentDirectoryRejectsUserControlledPref) {
  const base::FilePath dedicated_cache_dir =
      home_dir_.AppendASCII("my_chrome_cache");
  testing_local_state()->SetFilePath(prefs::kDiskCacheDir, dedicated_cache_dir);
  EXPECT_EQ(GetNetworkContextsParentDirs(), default_dirs_);
}

TEST_F(ChromeContentBrowserClientDiskCacheDirTest,
       GetGeneratedCodeCacheSettingsAcceptsManagedDedicatedDir) {
  const base::FilePath custom_cache_dir =
      home_dir_.AppendASCII("custom_code_cache");
  testing_local_state()->SetManagedPref(
      prefs::kDiskCacheDir, base::FilePathToValue(custom_cache_dir));
  ChromeContentBrowserClient client;
  EXPECT_EQ(client.GetGeneratedCodeCacheSettings(&profile_).path(),
            custom_cache_dir.Append(default_code_cache_path_.BaseName()));
}

TEST_F(ChromeContentBrowserClientDiskCacheDirTest,
       GetGeneratedCodeCacheSettingsRejectsRelativePath) {
  testing_local_state()->SetManagedPref(
      prefs::kDiskCacheDir,
      base::FilePathToValue(base::FilePath(FILE_PATH_LITERAL("relative/dir"))));
  ChromeContentBrowserClient client;
  EXPECT_EQ(client.GetGeneratedCodeCacheSettings(&profile_).path(),
            default_code_cache_path_);
}

TEST_F(ChromeContentBrowserClientDiskCacheDirTest,
       GetGeneratedCodeCacheSettingsRejectsParentReferencingPath) {
  const base::FilePath custom_cache_dir =
      home_dir_.AppendASCII("custom_code_cache");
  testing_local_state()->SetManagedPref(
      prefs::kDiskCacheDir, base::FilePathToValue(custom_cache_dir.Append(
                                base::FilePath::kParentDirectory)));
  ChromeContentBrowserClient client;
  EXPECT_EQ(client.GetGeneratedCodeCacheSettings(&profile_).path(),
            default_code_cache_path_);
}

TEST_F(ChromeContentBrowserClientDiskCacheDirTest,
       GetGeneratedCodeCacheSettingsRejectsUserControlledPref) {
  const base::FilePath custom_cache_dir =
      home_dir_.AppendASCII("custom_code_cache");
  testing_local_state()->SetFilePath(prefs::kDiskCacheDir, custom_cache_dir);
  ChromeContentBrowserClient client;
  EXPECT_EQ(client.GetGeneratedCodeCacheSettings(&profile_).path(),
            default_code_cache_path_);
}

TEST_F(ChromeContentBrowserClientDiskCacheDirTest,
       GetGeneratedCodeCacheSettingsRespectsDiskCacheSizePref) {
  ChromeContentBrowserClient client;
  EXPECT_EQ(client.GetGeneratedCodeCacheSettings(&profile_).size_in_bytes(), 0);

  testing_local_state()->SetManagedPref(prefs::kDiskCacheSize,
                                        base::Value(64 * 1024 * 1024));
  EXPECT_EQ(client.GetGeneratedCodeCacheSettings(&profile_).size_in_bytes(),
            64 * 1024 * 1024);

  testing_local_state()->SetManagedPref(prefs::kDiskCacheSize, base::Value(0));
  EXPECT_EQ(client.GetGeneratedCodeCacheSettings(&profile_).size_in_bytes(), 0);
}

TEST_F(ChromeContentBrowserClientDiskCacheDirTest,
       GetNetworkContextsCacheDirectoryAcceptsSubdirectory) {
  EXPECT_EQ(GetNetworkContextsCacheDirForManagedPref(base::FilePath()),
            cache_dir_);
  const base::FilePath sub_cache = cache_dir_.AppendASCII("SubCache");
  EXPECT_EQ(GetNetworkContextsCacheDirForManagedPref(sub_cache), sub_cache);
  const base::FilePath user_data_sub_cache =
      user_data_dir_.AppendASCII("SubCache");
  EXPECT_EQ(GetNetworkContextsCacheDirForManagedPref(user_data_sub_cache),
            user_data_sub_cache);
}

#if BUILDFLAG(ENABLE_LIBRARY_CDMS)
TEST_F(ChromeContentBrowserClientTestWithWebContents,
       BindMediaServiceReceiverUkmRecorderFactory) {
  ChromeContentBrowserClient client;

  auto is_ukm_factory_bound = [&](content::RenderFrameHost* rfh) {
    mojo::Remote<ukm::mojom::UkmRecorderFactory> factory;
    client.BindMediaServiceReceiver(
        rfh,
        mojo::GenericPendingReceiver(factory.BindNewPipeAndPassReceiver()));
    factory.FlushForTesting();
    return factory.is_connected();
  };

  EXPECT_TRUE(is_ukm_factory_bound(main_rfh()));

  for (Profile* otr_profile : {
           profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true),
           profile()->GetOffTheRecordProfile(
               Profile::OTRProfileID::CreateUniqueForTesting(),
               /*create_if_needed=*/true),
       }) {
    SCOPED_TRACE(otr_profile->GetOTRProfileID());
    auto otr_contents =
        content::WebContentsTester::CreateTestWebContents(otr_profile, nullptr);
    EXPECT_FALSE(is_ukm_factory_bound(otr_contents->GetPrimaryMainFrame()));
  }
}
#endif  // BUILDFLAG(ENABLE_LIBRARY_CDMS)

#if BUILDFLAG(ENTERPRISE_DATA_CONTROLS)
namespace {

class ChromeContentBrowserClientPasteTest
    : public ChromeRenderViewHostTestHarness {
 protected:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    enterprise_data_protection::PasteAllowedRequest::
        CleanupRequestsForTesting();
    ui::TestClipboard::CreateForCurrentThread();
  }

  void TearDown() override {
    enterprise_data_protection::PasteAllowedRequest::
        CleanupRequestsForTesting();
    ui::Clipboard::DestroyClipboardForCurrentThread();
    ChromeRenderViewHostTestHarness::TearDown();
  }
};

TEST_F(ChromeContentBrowserClientPasteTest, UsesPasteAllowedRequest) {
  NavigateAndCommit(GURL("https://example.com"));
  content::ClipboardPasteData paste_data;
  paste_data.text = u"hello";

  ChromeContentBrowserClient client;
  base::test::TestFuture<std::optional<content::ClipboardPasteData>> future;
  client.IsClipboardPasteAllowedByPolicy(
      content::ClipboardEndpoint::ForOutsideChrome(std::nullopt),
      content::CreateClipboardEndpoint(*main_rfh()), ui::ClipboardMetadata(),
      std::move(paste_data), future.GetCallback());

  ASSERT_TRUE(future.Get().has_value());
  EXPECT_EQ(future.Get()->text, u"hello");
  EXPECT_EQ(enterprise_data_protection::PasteAllowedRequest::
                requests_count_for_testing(),
            1u);
}

}  // namespace
#endif  // BUILDFLAG(ENTERPRISE_DATA_CONTROLS)

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
namespace {

class ProfilePathCheckingContentBrowserClient
    : public content::ContentBrowserClient {
 public:
  explicit ProfilePathCheckingContentBrowserClient(
      base::FilePath expected_profile)
      : expected_profile_(std::move(expected_profile)) {}

  bool IsFileAccessAllowed(const base::FilePath& path,
                           const base::FilePath& absolute_path,
                           const base::FilePath& profile_path) override {
    return profile_path == expected_profile_;
  }

 private:
  const base::FilePath expected_profile_;
};

using ChromeContentBrowserClientExtensionFileFactoryTest =
    ChromeRenderViewHostTestHarness;

TEST_F(ChromeContentBrowserClientExtensionFileFactoryTest,
       SpecialAccessFileFactoryPassesProfilePathForDirectoryListing) {
  ASSERT_FALSE(profile()->GetPath().empty());

  scoped_refptr<const extensions::Extension> extension =
      extensions::ExtensionBuilder("Test").Build();
  extensions::ExtensionRegistry::Get(profile())->AddEnabled(extension);
  extensions::ExtensionPrefs::Get(profile())->SetAllowFileAccess(
      extension->id(), true);

  const int process_id = main_rfh()->GetProcess()->GetDeprecatedID();
  content::ChildProcessSecurityPolicy::GetInstance()->GrantRequestScheme(
      process_id, url::kFileScheme);

  ProfilePathCheckingContentBrowserClient checking_client(profile()->GetPath());
  content::ScopedContentBrowserClientSetting browser_client_setting(
      &checking_client);

  ChromeContentBrowserClient client;
  content::ContentBrowserClient::NonNetworkURLLoaderFactoryMap factories;
  client.RegisterNonNetworkSubresourceURLLoaderFactories(
      process_id, main_rfh()->GetRoutingID(), extension->origin(), &factories);
  auto it = factories.find(url::kFileScheme);
  ASSERT_NE(it, factories.end());

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  mojo::Remote<network::mojom::URLLoaderFactory> factory(std::move(it->second));
  network::ResourceRequest request;
  request.url = net::FilePathToFileURL(temp_dir.GetPath());
  mojo::Remote<network::mojom::URLLoader> loader_remote;
  network::TestURLLoaderClient loader_client;
  factory->CreateLoaderAndStart(
      loader_remote.BindNewPipeAndPassReceiver(), /*request_id=*/0,
      network::mojom::kURLLoadOptionNone, request, loader_client.CreateRemote(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));
  loader_client.RunUntilRedirectReceived();
  ASSERT_TRUE(loader_client.has_received_redirect());
  loader_remote->FollowRedirect({}, std::nullopt);
  loader_client.RunUntilComplete();
  EXPECT_EQ(net::OK, loader_client.completion_status().error_code);
}

}  // namespace
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)
