// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/chrome_content_browser_client.h"

#include <algorithm>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "base/base_switches.h"
#include "base/byte_size.h"
#include "base/check.h"
#include "base/check_deref.h"
#include "base/check_op.h"
#include "base/command_line.h"
#include "base/containers/fixed_flat_map.h"
#include "base/containers/fixed_flat_set.h"
#include "base/containers/to_vector.h"
#include "base/dcheck_is_on.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/base_i18n_switches.h"
#include "base/i18n/character_encoding.h"
#include "base/i18n/language_tag.h"
#include "base/i18n/tag_converters.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/self_deleting.h"
#include "base/metrics/field_trial_params.h"
#include "base/metrics/histogram_functions.h"
#include "base/no_destructor.h"
#include "base/notimplemented.h"
#include "base/notreached.h"
#include "base/path_service.h"
#include "base/stl_util.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/supports_user_data.h"
#include "base/task/sequenced_task_runner.h"
#include "base/types/expected.h"
#include "base/types/expected_macros.h"
#include "base/types/optional_ref.h"
#include "base/values.h"
#include "build/android_buildflags.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "build/config/chromebox_for_meetings/buildflags.h"  // PLATFORM_CFM
#include "chrome/browser/accessibility/caption_settings_dialog.h"
#include "chrome/browser/accessibility/page_colors_controller.h"
#include "chrome/browser/actor/actor_commit_deferring_condition.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/after_startup_task_utils.h"
#include "chrome/browser/ai/ai_manager.h"
#include "chrome/browser/app_mode/app_mode_utils.h"
#include "chrome/browser/back_forward_cache/back_forward_cache_util.h"
#include "chrome/browser/bad_message.h"
#include "chrome/browser/battery/battery_saver.h"
#include "chrome/browser/bluetooth/chrome_bluetooth_delegate.h"
#include "chrome/browser/bluetooth/chrome_bluetooth_delegate_impl_client.h"
#include "chrome/browser/browser_about_handler.h"
#include "chrome/browser/browser_features.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/browsing_data/chrome_browsing_data_model_delegate.h"
#include "chrome/browser/browsing_data/chrome_browsing_data_remover_constants.h"
#include "chrome/browser/btm/btm_browser_signin_detector.h"
#include "chrome/browser/btm/stateful_bounce_counter.h"
#include "chrome/browser/child_process_host_flags.h"
#include "chrome/browser/chrome_browser_main.h"
#include "chrome/browser/chrome_content_browser_client_binder_policies.h"
#include "chrome/browser/chrome_content_browser_client_navigation_throttles.h"
#include "chrome/browser/chrome_content_browser_client_parts.h"
#include "chrome/browser/content_settings/cookie_settings_factory.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_url_loader_factory_interceptor.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_url_loader_throttle.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_utils.h"
#include "chrome/browser/contextual_tasks/guest_opener_user_data.h"
#include "chrome/browser/custom_handlers/protocol_handler_registry_factory.h"
#include "chrome/browser/data_saver/data_saver.h"
#include "chrome/browser/defaults.h"
#include "chrome/browser/device_api/device_service_impl.h"
#include "chrome/browser/device_api/managed_configuration_service.h"
#include "chrome/browser/devtools/features.h"
#include "chrome/browser/download/chrome_download_manager_delegate.h"
#include "chrome/browser/download/download_prefs.h"
#include "chrome/browser/enterprise/browser_management/management_service_factory.h"
#include "chrome/browser/enterprise/net/proxy_error_utils.h"
#include "chrome/browser/enterprise/network_header_injection/http_header_injection_proxying_url_loader_factory.h"
#include "chrome/browser/enterprise/network_header_injection/http_header_injection_utils.h"
#include "chrome/browser/enterprise/reporting/legacy_tech/legacy_tech_service.h"
#include "chrome/browser/enterprise/util/managed_browser_utils.h"
#include "chrome/browser/external_protocol/external_protocol_handler.h"
#include "chrome/browser/favicon/favicon_utils.h"
#include "chrome/browser/font_family_cache.h"
#include "chrome/browser/glic/host/glic_url_loader_throttle.h"
#include "chrome/browser/glic/host/guest_util.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/public/glic_request_headers.h"
#include "chrome/browser/headless/headless_mode_util.h"
#include "chrome/browser/hid/chrome_hid_delegate.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/interstitials/enterprise_util.h"
#include "chrome/browser/language_detection/language_detection_model_service_factory.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chrome/browser/loader/keep_alive_request_tracker.h"
#include "chrome/browser/media/audio_service_util.h"
#include "chrome/browser/media/autoplay_policy_status_observer.h"
#include "chrome/browser/media/media_engagement_service.h"
#include "chrome/browser/media/prefs/capture_device_ranking.h"
#include "chrome/browser/media/router/media_router_feature.h"
#include "chrome/browser/media/unified_autoplay_config.h"
#include "chrome/browser/media/webrtc/audio_debug_recordings_handler.h"
#include "chrome/browser/media/webrtc/capture_policy_utils.h"
#include "chrome/browser/media/webrtc/chrome_screen_enumerator.h"
#include "chrome/browser/media/webrtc/desktop_capture_devices_util.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "chrome/browser/media/webrtc/media_device_salt_service_factory.h"
#include "chrome/browser/media/webrtc/rtc_diagnostic_logging_utils.h"
#include "chrome/browser/media/webrtc/webrtc_logging_controller.h"
#include "chrome/browser/metrics/chrome_feature_list_creator.h"
#include "chrome/browser/navigation_predictor/anchor_element_preloader.h"
#include "chrome/browser/net/chrome_network_delegate.h"
#include "chrome/browser/net/disk_cache_dir_util.h"
#include "chrome/browser/net/profile_network_context_service.h"
#include "chrome/browser/net/profile_network_context_service_factory.h"
#include "chrome/browser/net/system_network_context_manager.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service_factory.h"
#include "chrome/browser/payments/payment_request_display_manager_factory.h"
#include "chrome/browser/performance_manager/public/chrome_browser_main_extra_parts_performance_manager.h"
#include "chrome/browser/performance_manager/public/chrome_content_browser_client_performance_manager_part.h"
#include "chrome/browser/permissions/system/system_permission_settings.h"
#include "chrome/browser/picture_in_picture/auto_picture_in_picture_tab_helper.h"
#include "chrome/browser/picture_in_picture/picture_in_picture_window_manager.h"
#include "chrome/browser/picture_in_picture/scoped_tuck_picture_in_picture.h"
#include "chrome/browser/picture_in_picture/video_overlay_window.h"
#include "chrome/browser/plugins/plugin_utils.h"
#include "chrome/browser/policy/chrome_policy_blocklist_service_factory.h"
#include "chrome/browser/policy/policy_util.h"
#include "chrome/browser/policy/profile_policy_connector.h"
#include "chrome/browser/predictors/loading_predictor.h"
#include "chrome/browser/predictors/loading_predictor_factory.h"
#include "chrome/browser/preloading/prefetch/no_state_prefetch/chrome_no_state_prefetch_contents_delegate.h"
#include "chrome/browser/preloading/prefetch/no_state_prefetch/no_state_prefetch_manager_factory.h"
#include "chrome/browser/preloading/prefetch/prefetch_service/chrome_prefetch_service_delegate.h"
#include "chrome/browser/preloading/prefetch/search_prefetch/field_trial_settings.h"
#include "chrome/browser/preloading/prefetch/search_prefetch/search_prefetch_url_loader.h"
#include "chrome/browser/preloading/prefetch/search_prefetch/search_prefetch_url_loader_interceptor.h"
#include "chrome/browser/preloading/preloading_features.h"
#include "chrome/browser/preloading/preloading_prefs.h"
#include "chrome/browser/preloading/preloading_utils.h"
#include "chrome/browser/preloading/prerender/prerender_utils.h"
#include "chrome/browser/preloading/prerender/prerender_web_contents_delegate.h"
#include "chrome/browser/preloading/search_preload/search_preload_features.h"
#include "chrome/browser/privacy_sandbox/privacy_sandbox_settings_factory.h"
#include "chrome/browser/private_verification_tokens/private_verification_tokens_service_factory.h"
#include "chrome/browser/private_verification_tokens/private_verification_tokens_url_loader_throttle.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_io_data.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_selections.h"
#include "chrome/browser/profiles/renderer_updater.h"
#include "chrome/browser/profiles/renderer_updater_factory.h"
#include "chrome/browser/pwc/privileged_web_contents.h"
#include "chrome/browser/pwc/pwc_component_policy.h"
#include "chrome/browser/renderer_host/chrome_navigation_ui_data.h"
#include "chrome/browser/renderer_preferences_util.h"
#include "chrome/browser/safe_browsing/url_checker_delegate_impl.h"
#include "chrome/browser/search/search.h"
#include "chrome/browser/sensor/chrome_sensor_delegate.h"
#include "chrome/browser/serial/chrome_serial_delegate.h"
#include "chrome/browser/service_worker/service_worker_prewarm.h"
#include "chrome/browser/service_worker/service_worker_synthetic_response.h"
#include "chrome/browser/sharing/sms/sms_remote_fetcher.h"
#include "chrome/browser/signin/chrome_signin_proxying_url_loader_factory.h"
#include "chrome/browser/signin/chrome_signin_url_loader_throttle.h"
#include "chrome/browser/signin/header_modification_delegate_impl.h"
#include "chrome/browser/site_protection/site_familiarity_process_selection_deferring_condition.h"
#include "chrome/browser/site_protection/site_familiarity_process_selection_user_data.h"
#include "chrome/browser/site_protection/site_familiarity_utils.h"
#include "chrome/browser/site_token_provider/site_token_proxying_url_loader_factory.h"
#include "chrome/browser/site_token_provider/site_token_url_loader_factory.h"
#include "chrome/browser/site_token_provider/site_token_url_loader_header_client.h"
#include "chrome/browser/speech/chrome_speech_recognition_manager_delegate.h"
#include "chrome/browser/speech/on_device_speech_recognition_util.h"
#include "chrome/browser/ssl/chrome_security_blocking_page_factory.h"
#include "chrome/browser/ssl/chrome_security_state_util.h"
#include "chrome/browser/ssl/https_upgrades_interceptor.h"
#include "chrome/browser/ssl/sct_reporting_service.h"
#include "chrome/browser/ssl/ssl_client_certificate_selector.h"
#include "chrome/browser/storage/file_system_backends.h"
#include "chrome/browser/subresource_filter/subresource_filter_navigation_download_policy.h"
#include "chrome/browser/tab_group_sync/tab_group_sync_utils.h"
#include "chrome/browser/tracing/chrome_tracing_delegate.h"
#include "chrome/browser/translate/translate_service.h"
#include "chrome/browser/ui/blocked_content/blocked_window_params.h"
#include "chrome/browser/ui/blocked_content/chrome_popup_navigation_delegate.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/login/http_auth_coordinator.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/prefs/pref_watcher.h"
#include "chrome/browser/ui/select_file_policy/chrome_select_file_policy.h"
#include "chrome/browser/ui/startup/google_chrome_scheme_util.h"
#include "chrome/browser/ui/startup/url_util.h"
#include "chrome/browser/ui/tab_contents/chrome_web_contents_view_delegate.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/webid/chrome_dialog_controller.h"
#include "chrome/browser/ui/webui/chrome_web_ui_controller_factory.h"
#include "chrome/browser/ui/webui/internal_debug_pages_disabled/internal_debug_pages_disabled_ui.h"
#include "chrome/browser/ui/webui/log_web_ui_url.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_webui_user_profile.h"
#include "chrome/browser/ui/webui/webui_url_utils.h"
#include "chrome/browser/universal_web_contents_observers.h"
#include "chrome/browser/usb/chrome_usb_delegate.h"
#include "chrome/browser/vr/vr_tab_helper.h"
#include "chrome/browser/webapps/web_app_offline.h"
#include "chrome/browser/webauthn/chrome_web_authentication_delegate_base.h"
#include "chrome/browser/webauthn/webauthn_pref_names.h"
#include "chrome/common/buildflags.h"
#include "chrome/common/channel_info.h"
#include "chrome/common/chrome_constants.h"
#include "chrome/common/chrome_content_client.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/common/chrome_paths_internal.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/crash_keys.h"
#include "chrome/common/env_vars.h"
#include "chrome/common/google_url_loader_throttle.h"
#include "chrome/common/logging_chrome.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/profiler/main_thread_stack_sampling_profiler.h"
#include "chrome/common/profiler/process_type.h"
#include "chrome/common/profiler/thread_profiler_configuration.h"
#include "chrome/common/renderer_configuration.mojom.h"
#include "chrome/common/request_header_integrity/buildflags.h"
#include "chrome/common/secure_origin_allowlist.h"
#include "chrome/common/url_constants.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/installer/util/google_update_settings.h"
#include "components/actor/core/actor_features.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/autofill_switches.h"
#include "components/blocked_content/popup_blocker.h"
#include "components/captive_portal/core/buildflags.h"
#include "components/content_settings/browser/page_specific_content_settings.h"
#include "components/content_settings/browser/ui/javascript_optimizer_setting.h"
#include "components/content_settings/core/browser/content_settings_utils.h"
#include "components/content_settings/core/browser/cookie_settings.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/content_settings/core/common/cookie_settings_base.h"
#include "components/contextual_tasks/public/features.h"
#include "components/contextual_tasks/public/utils.h"
#include "components/custom_handlers/protocol_handler_registry.h"
#include "components/custom_handlers/protocol_handler_throttle.h"
#include "components/embedder_support/content_settings_utils.h"
#include "components/embedder_support/origin_trials/origin_trials_settings_storage.h"
#include "components/embedder_support/switches.h"
#include "components/embedder_support/user_agent_utils.h"
#include "components/enterprise/browser/reporting/prefs.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "components/enterprise/common/proto/connectors.pb.h"
#include "components/enterprise/content/clipboard_restriction_service.h"
#include "components/enterprise/content/pref_names.h"
#include "components/enterprise/data_controls/content/browser/last_replaced_clipboard_data.h"
#include "components/enterprise/network_header_injection/core/features.h"
#include "components/enterprise/network_header_injection/core/http_header_injection_service.h"
#include "components/error_page/common/error.h"
#include "components/error_page/common/error_page_switches.h"
#include "components/error_page/common/localized_error.h"
#include "components/google/core/common/google_switches.h"
#include "components/google/core/common/google_util.h"
#include "components/guest_view/browser/guest_view_base.h"
#include "components/guest_view/buildflags/buildflags.h"
#include "components/heap_profiling/in_process/heap_profiler_controller.h"
#include "components/keep_alive_registry/keep_alive_types.h"
#include "components/keep_alive_registry/scoped_keep_alive.h"
#include "components/language/core/browser/pref_names.h"
#include "components/language_detection/content/browser/content_language_detection_driver.h"
#include "components/language_detection/content/common/language_detection.mojom.h"
#include "components/lens/buildflags.h"
#include "components/live_caption/caption_util.h"
#include "components/media_device_salt/media_device_salt_service.h"
#include "components/media_router/browser/presentation/controller_presentation_service_delegate_impl.h"
#include "components/media_router/browser/presentation/receiver_presentation_service_delegate_impl.h"
#include "components/media_router/browser/presentation/web_contents_presentation_manager.h"
#include "components/metrics/client_info.h"
#include "components/metrics_services_manager/metrics_services_manager.h"
#include "components/net_log/chrome_net_log.h"
#include "components/network_session_configurator/common/network_switches.h"
#include "components/no_state_prefetch/browser/no_state_prefetch_manager.h"
#include "components/no_state_prefetch/common/no_state_prefetch_final_status.h"
#include "components/no_state_prefetch/common/no_state_prefetch_url_loader_throttle.h"
#include "components/on_device_translation/buildflags/buildflags.h"
#include "components/page_load_metrics/browser/metrics_web_contents_observer.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/password_manager_metrics_util.h"
#include "components/payments/content/payment_request_display_manager.h"
#include "components/payments/content/secure_payment_confirmation_service_factory.h"
#include "components/pdf/common/pdf_util.h"
#include "components/performance_manager/public/graph/frame_node.h"
#include "components/performance_manager/public/performance_manager.h"
#include "components/permissions/content_setting_permission_context_base.h"
#include "components/policy/core/browser/url_list/policy_blocklist_service.h"
#include "components/policy/core/common/features.h"
#include "components/policy/core/common/management/management_service.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/pref_registry/pref_registry_syncable.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/privacy_sandbox/privacy_sandbox_features.h"
#include "components/privacy_sandbox/privacy_sandbox_prefs.h"
#include "components/privacy_sandbox/privacy_sandbox_settings.h"
#include "components/safe_browsing/content/browser/interstitials/ui_manager.h"
#include "components/safe_browsing/content/browser/password_protection/password_protection_commit_deferring_condition.h"
#include "components/safe_browsing/content/browser/url_checker/async_check_tracker.h"
#include "components/safe_browsing/content/browser/url_checker/browser_url_loader_throttle.h"
#include "components/safe_browsing/core/browser/hashprefix_realtime/hash_realtime_service.h"
#include "components/safe_browsing/core/browser/realtime/policy_engine.h"
#include "components/safe_browsing/core/browser/realtime/url_lookup_service.h"
#include "components/safe_browsing/core/browser/referring_app_info/referring_app_info.h"
#include "components/safe_browsing/core/browser/url_checker/url_checker_delegate.h"
#include "components/safe_browsing/core/common/features.h"
#include "components/safe_browsing/core/common/hashprefix_realtime/hash_realtime_utils.h"
#include "components/safe_browsing/core/common/safe_browsing_prefs.h"
#include "components/search_engines/search_engines_switches.h"
#include "components/security_state/core/security_state.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/site_isolation/features.h"
#include "components/site_isolation/pref_names.h"
#include "components/site_isolation/preloaded_isolated_origins.h"
#include "components/site_isolation/site_isolation_policy.h"
#include "components/site_token_provider/features.h"
#include "components/supervised_user/core/common/features.h"
#include "components/sync_tab_context/http_rpc_constants.h"
#include "components/task_manager/task_manager_interface.h"
#include "components/translate/core/common/translate_switches.h"
#include "components/user_prefs/user_prefs.h"
#include "components/variations/variations_associated_data.h"
#include "components/variations/variations_switches.h"
#include "components/version_info/version_info.h"
#include "components/web_distiller/core/url_constants.h"
#include "components/web_distiller/core/web_distiller_switches.h"
#include "components/webapps/browser/web_contents/web_app_url_loader.h"
#include "components/webapps/common/web_app_id.h"
#include "components/webui/chrome_urls/pref_names.h"
#include "content/public/browser/browser_accessibility_state.h"
#include "content/public/browser/browser_child_process_host.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_main_parts.h"
#include "content/public/browser/browser_main_runner.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/browser_url_handler.h"
#include "content/public/browser/certificate_request_result_type.h"
#include "content/public/browser/child_process_data.h"
#include "content/public/browser/child_process_host.h"
#include "content/public/browser/child_process_security_policy.h"
#include "content/public/browser/client_certificate_delegate.h"
#include "content/public/browser/digital_identity_provider.h"
#include "content/public/browser/file_url_loader.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/internal_webui_config.h"
#include "content/public/browser/isolated_web_apps_policy.h"
#include "content/public/browser/legacy_tech_cookie_issue_details.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/network_service_instance.h"
#include "content/public/browser/permission_controller.h"
#include "content/public/browser/permission_descriptor_util.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/security_principal.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/site_isolation_mode.h"
#include "content/public/browser/site_isolation_policy.h"
#include "content/public/browser/sms_fetcher.h"
#include "content/public/browser/tts_controller.h"
#include "content/public/browser/tts_platform.h"
#include "content/public/browser/url_loader_request_interceptor.h"
#include "content/public/browser/weak_document_ptr.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/browser/web_contents_view_delegate.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_controller.h"
#include "content/public/browser/web_ui_url_loader_factory.h"
#include "content/public/browser/webui_config_map.h"
#include "content/public/common/buildflags.h"
#include "content/public/common/child_process_id.h"
#include "content/public/common/content_descriptors.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "content/public/common/url_constants.h"
#include "content/public/common/url_utils.h"
#include "content/public/common/window_container_type.mojom-shared.h"
#include "device/vr/buildflags/buildflags.h"
#include "extensions/browser/browser_frame_context_data.h"
#include "extensions/buildflags/buildflags.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/switches.h"
#include "google_apis/gaia/gaia_urls.h"
#include "google_apis/google_api_keys.h"
#include "gpu/config/gpu_switches.h"
#include "ipc/ipc_channel_proxy.h"
#include "media/base/media_switches.h"
#include "media/media_buildflags.h"
#include "media/mojo/buildflags.h"
#include "media/mojo/mojom/speech_recognizer.mojom.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/base/data_url.h"
#include "net/base/features.h"
#include "net/base/url_util.h"
#include "net/cookies/cookie_setting_override.h"
#include "net/cookies/site_for_cookies.h"
#include "net/ssl/client_cert_store.h"
#include "net/ssl/ssl_cert_request_info.h"
#include "net/ssl/ssl_private_key.h"
#include "pdf/buildflags.h"
#include "printing/buildflags/buildflags.h"
#include "sandbox/policy/features.h"
#include "sandbox/policy/mojom/sandbox.mojom.h"
#include "sandbox/policy/switches.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "services/network/public/cpp/features.h"
#include "services/network/public/cpp/is_potentially_trustworthy.h"
#include "services/network/public/cpp/network_switches.h"
#include "services/network/public/cpp/permissions_policy/permissions_policy_declaration.h"
#include "services/network/public/cpp/permissions_policy/permissions_policy_features.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/self_deleting_url_loader_factory.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/web_sandbox_flags.h"
#include "services/network/public/mojom/fetch_api.mojom.h"
#include "services/network/public/mojom/network_service.mojom.h"
#include "services/network/public/mojom/url_loader_factory.mojom.h"
#include "services/network/public/mojom/web_transport.mojom.h"
#include "services/network/public/mojom/websocket.mojom.h"
#include "services/screen_ai/buildflags/buildflags.h"
#include "storage/browser/file_system/in_memory_file_system_backend.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/loader/url_loader_throttle.h"
#include "third_party/blink/public/common/manifest/manifest.h"
#include "third_party/blink/public/common/mime_util/mime_util.h"
#include "third_party/blink/public/common/navigation/navigation_policy.h"
#include "third_party/blink/public/common/permissions/permission_utils.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/common/switches.h"
#include "third_party/blink/public/mojom/choosers/file_chooser.mojom.h"
#include "third_party/blink/public/mojom/navigation/navigation_params.mojom-forward.h"
#include "third_party/blink/public/mojom/navigation/navigation_params.mojom.h"
#include "third_party/blink/public/mojom/use_counter/metrics/web_feature.mojom.h"
#include "third_party/blink/public/public_buildflags.h"
#include "ui/base/clipboard/clipboard_format_type.h"
#include "ui/base/clipboard/clipboard_metadata.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/base/ui_base_features.h"
#include "ui/color/color_provider.h"
#include "ui/color/color_provider_key.h"
#include "ui/gfx/color_utils.h"
#include "ui/gfx/switches.h"
#include "ui/native_theme/native_theme.h"
#include "ui/webui/buildflags.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/third_party/mozilla/url_parse.h"
#include "url/url_constants.h"

#if BUILDFLAG(IS_WIN)
#include "base/strings/string_tokenizer.h"
#include "base/version.h"
#include "base/win/win_util.h"
#include "base/win/windows_version.h"
#include "chrome/browser/lifetime/application_lifetime_desktop.h"
#include "chrome/browser/performance_manager/public/dll_pre_read_policy_win.h"
#include "chrome/browser/tracing/tracing_features.h"
#include "chrome/browser/tracing/windows_system_tracing_client_win.h"
#include "chrome/common/child_module/child_module_helper.h"
#include "chrome/install_static/install_util.h"
#include "chrome/installer/util/isolation_support.h"
#include "chrome/services/util_win/public/mojom/util_win.mojom.h"
#include "chrome/windows_services/elevated_tracing_service/public/mojom/elevated_tracing_service.mojom.h"
#include "components/app_launch_prefetch/app_launch_prefetch.h"
#if BUILDFLAG(ENABLE_SEPARATE_RENDERER_BINARY)
#include "components/startup_metric_utils/common/preread_experiment_group.h"
#include "components/startup_metric_utils/common/startup_metric_utils.h"
#endif
#include "content/public/browser/tracing_service.h"
#include "sandbox/win/src/sandbox_policy.h"
#elif BUILDFLAG(IS_MAC)
#include "base/apple/foundation_util.h"
#include "chrome/browser/browser_process_platform_part_mac.h"
#include "chrome/browser/enterprise/platform_auth/platform_auth_proxying_url_loader_factory.h"
#include "chrome/common/chrome_version.h"
#include "components/soda/constants.h"
#include "sandbox/mac/sandbox_serializer.h"
#include "sandbox/policy/mac/params.h"
#include "sandbox/policy/mac/sandbox_mac.h"
#elif BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_features.h"
#include "ash/constants/ash_pref_names.h"
#include "ash/constants/ash_switches.h"
#include "ash/public/cpp/tablet_mode.h"
#include "ash/webui/camera_app_ui/url_constants.h"
#include "ash/webui/file_manager/url_constants.h"
#include "ash/webui/help_app_ui/url_constants.h"
#include "ash/webui/media_app_ui/url_constants.h"
#include "ash/webui/print_management/url_constants.h"
#include "ash/webui/recorder_app_ui/url_constants.h"
#include "ash/webui/scanning/url_constants.h"
#include "ash/webui/shortcut_customization_ui/url_constants.h"
#include "chrome/app/chrome_crash_reporter_client.h"
#include "chrome/browser/ash/fileapi/external_file_url_loader_factory.h"
#include "chrome/browser/ash/login/signin_partition_manager.h"
#include "chrome/browser/ash/login/signin_partition_manager_factory.h"
#include "chrome/browser/ash/login/startup_utils.h"
#include "chrome/browser/ash/net/network_health/network_health_manager.h"
#include "chrome/browser/ash/net/system_proxy_manager.h"
#include "chrome/browser/ash/profiles/profile_helper.h"
#include "chrome/browser/ash/system/input_device_settings.h"
#include "chrome/browser/media/chromeos_login_and_lock_media_access_handler.h"
#include "chrome/browser/media/webrtc/multi_capture/multi_capture_data_service.h"
#include "chrome/browser/media/webrtc/multi_capture/multi_capture_data_service_factory.h"
#include "chrome/browser/speech/tts_chromeos.h"
#include "chrome/browser/speech/tts_controller_delegate_chromeos_impl.h"
#include "chrome/browser/ui/ash/system_web_apps/system_web_app_ui_utils.h"
#include "chrome/browser/ui/dialogs/browser_dialogs.h"
#include "chrome/browser/ui/webui/ash/kerberos/kerberos_in_browser_dialog.h"
#include "chrome/common/webui_url_constants.h"
#include "chromeos/ash/components/browser_context_helper/browser_context_types.h"
#include "chromeos/ash/components/http_auth_dialog/http_auth_dialog.h"
#include "chromeos/ash/services/network_health/public/cpp/network_health_helper.h"
#include "components/user_manager/user.h"
#include "components/user_manager/user_manager.h"
#include "services/service_manager/public/mojom/interface_provider_spec.mojom.h"
#elif BUILDFLAG(IS_ANDROID)
#include "base/android/android_info.h"
#include "base/android/apk_info.h"
#include "base/android/application_status_listener.h"
#include "base/feature_list.h"
#include "chrome/browser/android/customtabs/client_data_header_web_contents_observer.h"  // nogncheck crbug.com/40147906
#include "chrome/browser/android/devtools_manager_delegate_android.h"  // nogncheck crbug.com/40147906
#include "chrome/browser/android/ntp/new_tab_page_url_handler.h"  // nogncheck crbug.com/40147906
#include "chrome/browser/android/service_tab_launcher.h"  // nogncheck crbug.com/40147906
#include "chrome/browser/android/tab_android.h"  // nogncheck crbug.com/40147906
#include "chrome/browser/android/tab_web_contents_delegate_android.h"  // nogncheck crbug.com/40147906
#include "chrome/browser/android/web_contents_theme_client.h"  // nogncheck crbug.com/40147906
#include "chrome/browser/chrome_content_browser_client_android.h"  // nogncheck crbug.com/40147906
#include "chrome/browser/digital_credentials/digital_identity_provider_android.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#include "chrome/browser/safe_browsing/android/safe_browsing_referring_app_bridge_android.h"
#include "chrome/browser/ui/android/tab_model/tab_model.h"
#include "chrome/browser/ui/android/tab_model/tab_model_list.h"
#include "chrome/browser/webid/android_native_idp_fetcher.h"
#include "chrome/common/chrome_descriptors_android.h"
#include "components/browser_ui/accessibility/android/font_size_prefs_android.h"
#include "components/crash/content/browser/child_exit_observer_android.h"
#include "components/payments/content/android/payment_handler_window_android.h"
#include "components/viz/common/features.h"
#include "components/web_distiller/core/web_distiller_features.h"
#include "content/public/browser/android/java_interfaces.h"
#include "services/service_manager/public/cpp/interface_provider.h"
#include "ui/base/resource/resource_bundle_android.h"
#include "ui/base/ui_base_paths.h"
#include "ui/display/util/display_util.h"
#endif

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/devtools/chrome_devtools_manager_delegate.h"
#include "chrome/browser/digital_credentials/digital_identity_provider_desktop.h"
#include "chrome/browser/direct_sockets/chrome_direct_sockets_delegate.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/headless/headless_command_processor.h"
#include "chrome/browser/indigo/onboarding/indigo_onboarding_dialog.h"
#include "chrome/browser/loader/features.h"
#include "chrome/browser/loader/fetch_keepalive_process_manager.h"
#include "chrome/browser/metrics/usage_scenario/chrome_responsiveness_calculator_delegate.h"
#include "chrome/browser/new_tab_page/new_tab_page_util.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/chrome_pages.h"
#include "chrome/browser/ui/dialogs/browser_dialogs.h"
#include "chrome/browser/ui/webui/chrome_content_browser_client_webui_part.h"
#include "chrome/browser/ui/webui/util/webui_util_desktop.h"
#include "chrome/browser/web_applications/isolated_web_apps/chrome_content_browser_client_isolated_web_apps_part.h"
#include "chrome/browser/web_applications/isolated_web_apps/isolated_web_app_error_page.h"
#include "chrome/browser/web_applications/isolated_web_apps/isolated_web_app_url_info.h"
#include "chrome/browser/web_applications/locks/app_lock.h"
#include "chrome/browser/web_applications/policy/web_app_policy_manager.h"
#include "chrome/browser/web_applications/proto/web_app_install_state.pb.h"  // nogncheck
#include "chrome/browser/web_applications/web_app.h"
#include "chrome/browser/web_applications/web_app_command_scheduler.h"
#include "chrome/browser/web_applications/web_app_filter.h"
#include "chrome/browser/web_applications/web_app_helpers.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/browser/web_applications/web_app_registrar.h"
#include "chrome/browser/web_applications/web_app_tab_helper.h"
#include "chrome/browser/web_applications/web_app_utils.h"
#include "chrome/browser/webauthn/authenticator_request_scheduler.h"
#include "chrome/browser/webauthn/chrome_authenticator_request_delegate.h"
#include "chrome/browser/webauthn/chrome_web_authentication_delegate.h"
#include "chrome/grit/chrome_unscaled_resources.h"  // nogncheck crbug.com/40147906
#include "components/commerce/core/commerce_feature_list.h"
#include "components/keep_alive_registry/keep_alive_registry.h"
#include "components/password_manager/content/common/web_ui_constants.h"
#include "components/password_manager/core/common/password_manager_features.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_credential_sharing_policy.h"
#include "components/soda/soda_util.h"
#include "components/webapps/isolated_web_apps/url_loading/url_loader_factory.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom.h"
#include "third_party/blink/public/mojom/installedapp/related_application.mojom.h"
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX)
#include "chrome/browser/child_module/child_module_manager.h"
#include "chrome/browser/global_features.h"
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/webui_url_constants.h"
#include "ash/shell.h"
#include "base/debug/leak_annotations.h"
#include "chrome/browser/ash/policy/dlp/dlp_scoped_file_access_delegate.h"
#include "chrome/browser/chromeos/tablet_mode/chrome_content_browser_client_tablet_mode_part.h"
#include "chrome/browser/file_system_access/cloud_identifier/cloud_identifier_util_ash.h"
#include "chrome/browser/media/webrtc/multi_capture/multi_capture_session_controller.h"
#include "chrome/browser/media/webrtc/multi_capture/multi_capture_session_controller_factory.h"
#include "chrome/browser/media/webrtc/multi_capture/multi_capture_usage_indicator_service.h"
#include "chrome/browser/media/webrtc/multi_capture/multi_capture_usage_indicator_service_factory.h"
#include "chrome/browser/policy/system_features_disable_list_policy_handler.h"
#include "chrome/browser/web_applications/chromeos_web_app_experiments.h"
#include "chromeos/ash/components/quickoffice/quickoffice_prefs.h"
#include "chromeos/ash/experiences/extensions/common/telemetry/chromeos_system_extension_info.h"
#include "chromeos/components/kiosk/kiosk_utils.h"
#include "chromeos/constants/chromeos_features.h"
#include "third_party/cros_system_api/switches/chrome_switches.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(ENABLE_SMART_CARD)
#include "chrome/browser/smart_card/chromeos_smart_card_delegate.h"
#endif  // BUILDFLAG(ENABLE_SMART_CARD)

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
#include "components/crash/core/app/crash_switches.h"
#include "components/crash/core/app/crashpad.h"
#endif

#if BUILDFLAG(IS_ANDROID)
#include "base/android/device_info.h"
#include "components/crash/content/browser/crash_handler_host_linux.h"
#include "components/permissions/android/android_permission_util.h"
#include "components/permissions/android/permissions_reprompt_controller_android.h"
#endif

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
#include "components/webapps/isolated_web_apps/scheme.h"
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)
#include "chrome/browser/enterprise/connectors/analysis/network_request_proxying_url_loader_factory.h"
#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)

#if BUILDFLAG(ENABLE_CAPTIVE_PORTAL_DETECTION)
#include "components/captive_portal/content/captive_portal_tab_helper.h"
#include "components/captive_portal/content/captive_portal_url_loader_throttle.h"
#endif

#if BUILDFLAG(ENABLE_DEVTOOLS_FRONTEND)
#include "chrome/browser/devtools/devtools_window.h"
#endif

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "chrome/browser/extensions/chrome_content_browser_client_extensions_part.h"
#include "chrome/browser/extensions/chrome_extension_cookies.h"
#include "chrome/browser/extensions/extension_util.h"
#include "chrome/common/extensions/extension_constants.h"
#include "chrome/common/extensions/glic_tab_picker_features.h"
#include "chrome/common/extensions/webui_origin_access.h"
#include "extensions/browser/api/web_request/web_request_api.h"
#include "extensions/browser/extension_config_map.h"
#include "extensions/browser/extension_config_map_factory.h"
#include "extensions/browser/extension_mojo_binder_registry.h"
#include "extensions/browser/extension_mojo_binder_registry_factory.h"
#include "extensions/browser/extension_protocols.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/extension_util.h"
#include "extensions/browser/extension_web_contents_observer.h"
#include "extensions/browser/process_map.h"
#include "extensions/browser/script_injection_tracker.h"
#include "extensions/common/constants.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_set.h"
#include "extensions/common/manifest.h"
#include "extensions/common/manifest_handlers/background_info.h"
#include "extensions/common/mojom/api_permission_id.mojom.h"
#include "extensions/common/mojom/context_type.mojom.h"
#include "extensions/common/permissions/permissions_data.h"
#include "extensions/common/switches.h"
#include "extensions/common/user_script.h"

#if BUILDFLAG(ENABLE_GUEST_VIEW)
#include "extensions/browser/guest_view/web_view/web_view_guest.h"
#include "extensions/browser/guest_view/web_view/web_view_permission_helper.h"
#include "extensions/browser/guest_view/web_view/web_view_renderer_state.h"
#endif

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/web_applications/app_browser_controller.h"
#include "chrome/browser/web_applications/web_app_utils.h"
#include "extensions/browser/mime_handler/mime_handler_fallback_url_loader_request_interceptor.h"
#endif  // !BUILDFLAG(IS_ANDROID)
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

#if !BUILDFLAG(ENABLE_EXTENSIONS_CORE) && BUILDFLAG(ENABLE_GUEST_VIEW)
// Below are includes for when guest view is enabled, but extensions are *not*.
#include "chrome/browser/android/guest_view/chrome_content_browser_client_guest_view_part.h"
#include "components/guest_view/browser/guest_view_base.h"
#include "components/guest_view/browser/slim_web_view/slim_web_view_url_loader_factory_interceptor.h"  // nogncheck
#endif

#if BUILDFLAG(ENABLE_EXTENSIONS)
#include "chrome/browser/accessibility/animation_policy_prefs.h"
#include "chrome/browser/speech/extension_api/tts_engine_extension_api.h"
#include "extensions/browser/api/web_request/web_request_proxying_webtransport.h"
#if !BUILDFLAG(IS_ANDROID)
#include "extensions/browser/mime_handler/mime_handler_stream_manager.h"
#endif  // !BUILDFLAG(IS_ANDROID)
#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

#if BUILDFLAG(ENABLE_PLUGINS)
#include "chrome/browser/plugins/chrome_content_browser_client_plugins_part.h"
#include "chrome/browser/plugins/plugin_response_interceptor_url_loader_throttle.h"
#endif

#if BUILDFLAG(ENABLE_PDF)
#include "chrome/browser/pdf/chrome_pdf_stream_delegate.h"
#include "components/pdf/browser/pdf_url_loader_request_interceptor.h"
#include "components/pdf/common/constants.h"
#endif  // BUILDFLAG(ENABLE_PDF)

#if BUILDFLAG(ENABLE_MEDIA_REMOTING)
#include "chrome/browser/media/cast_remoting_connector.h"
#include "chrome/browser/media/remoting_bridge.h"
#if BUILDFLAG(ENABLE_MEDIA_REMOTING_REDIRECTION)
#include "chrome/browser/media/redirection_connector.h"
#endif  // BUILDFLAG(ENABLE_MEDIA_REMOTING_REDIRECTION)
#endif  // BUILDFLAG(ENABLE_MEDIA_REMOTING)

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
#include "chrome/browser/enterprise/connectors/connectors_service.h"
#include "chrome/browser/safe_browsing/cloud_content_scanning/deep_scanning_utils.h"
#include "chrome/browser/safe_browsing/db/v5_get_hash_protocol_manager_factory.h"
#include "chrome/browser/safe_browsing/password_protection/chrome_password_protection_service.h"
#include "chrome/browser/safe_browsing/ping_manager/chrome_ping_manager_factory.h"
#include "chrome/browser/safe_browsing/realtime/chrome_enterprise_url_lookup_service_factory.h"
#include "chrome/browser/safe_browsing/realtime/url_lookup_service_factory.h"
#include "chrome/browser/safe_browsing/safe_browsing_service.h"
#include "components/safe_browsing/core/browser/db/v5_get_hash_protocol_manager.h"
#include "components/safe_browsing/core/browser/realtime/chrome_enterprise_url_lookup_service.h"
#endif

#if BUILDFLAG(ENABLE_OFFLINE_PAGES)
#include "chrome/browser/offline_pages/offline_page_tab_helper.h"
#include "chrome/browser/offline_pages/offline_page_url_loader_request_interceptor.h"
#include "chrome/browser/offline_pages/offline_page_url_loader_throttle.h"
#endif

#if BUILDFLAG(ENABLE_ON_DEVICE_TRANSLATION)
#include "chrome/browser/on_device_translation/translation_manager_impl.h"
#include "third_party/blink/public/mojom/on_device_translation/translation_manager.mojom.h"
#endif  // BUILDFLAG(ENABLE_ON_DEVICE_TRANSLATION)

#if BUILDFLAG(FULL_SAFE_BROWSING)
#include "chrome/browser/enterprise/connectors/analysis/content_analysis_delegate.h"
#endif

#if BUILDFLAG(ENABLE_VR)
#include "chrome/browser/vr/chrome_xr_integration_client.h"
#endif

#if BUILDFLAG(USE_MINIKIN_HYPHENATION) && !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/component_updater/hyphenation_component_installer.h"
#endif

#if BUILDFLAG(FULL_SAFE_BROWSING)
#include "components/enterprise/common/files_scan_data.h"
#endif

#if BUILDFLAG(ENABLE_BOUND_SESSION_CREDENTIALS)
#include "chrome/browser/signin/bound_session_credentials/bound_session_cookie_refresh_service.h"
#include "chrome/browser/signin/bound_session_credentials/bound_session_cookie_refresh_service_factory.h"
#include "chrome/browser/signin/bound_session_credentials/bound_session_request_throttled_handler_browser_impl.h"
#include "chrome/common/bound_session_request_throttled_handler.h"
#endif  // BUILDFLAG(ENABLE_BOUND_SESSION_CREDENTIALS)

#if BUILDFLAG(ENTERPRISE_DATA_CONTROLS)
#include "chrome/browser/enterprise/data_protection/data_protection_clipboard_utils.h"
#include "chrome/browser/enterprise/data_protection/paste_allowed_request.h"
#endif  // BUILDFLAG(ENTERPRISE_DATA_CONTROLS)

#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
#include "chrome/browser/enterprise/data_protection/data_protection_file_chooser_utils.h"
#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(OS_LEVEL_GEOLOCATION_PERMISSION_SUPPORTED)
#include "services/device/public/cpp/geolocation/geolocation_system_permission_manager.h"
#endif  // BUILDFLAG(OS_LEVEL_GEOLOCATION_PERMISSION_SUPPORTED)

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/feed/feed_service_factory.h"
#include "chrome/browser/safe_browsing/advanced_protection/advanced_protection_status_manager_android.h"
#include "components/feed/feed_feature_list.h"
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(ENABLE_ON_DEVICE_TRANSLATION)
#include "components/on_device_translation/component_manager.h"
#endif  // BUILDFLAG(ENABLE_ON_DEVICE_TRANSLATION)

#if BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)
#include "chrome/browser/screen_ai/screen_ai_install_state.h"
#include "chrome/browser/text_detection/text_detection_impl.h"
#include "services/shape_detection/public/mojom/textdetection.mojom.h"
#endif  // BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)

#if BUILDFLAG(ENABLE_REQUEST_HEADER_INTEGRITY)
#include "chrome/common/request_header_integrity/request_header_integrity_url_loader_throttle.h"  // nogncheck crbug.com/40147906
#endif

#if BUILDFLAG(ENABLE_WEBUI_NTP)
#include "chrome/browser/search/instant_service.h"
#include "chrome/browser/search/instant_service_factory.h"
#endif

#include "base/win/windows_h_disallowed.h"

using blink::mojom::EffectiveConnectionType;
using blink::web_pref::WebPreferences;
using content::BrowserThread;
using content::BrowserURLHandler;
using content::ChildProcessSecurityPolicy;
using content::RenderFrameHost;
using content::SiteInstance;
using content::WebContents;
using content_settings::JavascriptOptimizerSetting;

#if BUILDFLAG(IS_POSIX)
using content::PosixFileDescriptorInfo;
#endif

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
using extensions::APIPermission;
using extensions::ChromeContentBrowserClientExtensionsPart;
using extensions::Extension;
using extensions::Manifest;
using extensions::mojom::APIPermissionID;
#endif

#if BUILDFLAG(ENABLE_PLUGINS)
using plugins::ChromeContentBrowserClientPluginsPart;
#endif

#if !BUILDFLAG(IS_ANDROID)
using web_app::ChromeContentBrowserClientIsolatedWebAppsPart;
#endif

#if BUILDFLAG(IS_WIN)
namespace features {
// When enabled, renderer processes loading a separate renderer DLL (either via
// `SeparateRendererBinary` or Dynamic Patching) use dedicated Windows App
// Launch PreFetch (ALPF) `/prefetch` buckets instead of sharing buckets with
// `chrome.dll` renderers.
BASE_FEATURE(kSeparateRendererAlpfBucket, base::FEATURE_ENABLED_BY_DEFAULT);
}  // namespace features
#endif

namespace {

const char kAIManagerUserDataKey[] = "ai_manager";

#if BUILDFLAG(IS_MAC)
constexpr char kSecurePaymentConfirmationKeychainAccessGroup[] =
    MAC_TEAM_IDENTIFIER_STRING "." MAC_BUNDLE_IDENTIFIER_STRING
                               ".secure-payment-confirmation";
#endif  // BUILDFLAG(IS_MAC)

// Whether to disable caching of the advanced-protection state in
// ShouldEnableStrictSiteIsolation().
bool g_disable_advanced_protection_caching_for_tests = false;

#if BUILDFLAG(ENABLE_REQUEST_HEADER_INTEGRITY)
// Kill-switch for the request integrity headers support for prefetches
// initiated by `content::PrefetchContainer`.
BASE_FEATURE(kPrefetchRequestIntegrityHeaders,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif

// Returns the profile whose prefs are used to compute WebPreferences for
// `web_contents`, which is its user profile, see webui::GetUserProfile().
// Returns null only for the WebUI toolbar in TopChromeWebUIProfile, which may
// load before its user profile is set, see webui::SetUserProfile(). Any other
// WebContents in TopChromeWebUIProfile must set its user profile before its
// WebPreferences are first computed.
Profile* GetProfileForWebPreferences(content::WebContents* web_contents) {
  Profile* profile = webui::GetUserProfile(web_contents);
  if (!profile) {
    const content::SecurityPrincipal& principal =
        web_contents->GetSiteInstance()->GetSecurityPrincipal();
    CHECK(principal.SchemeIs(content::kChromeUIScheme) &&
          principal.GetHost() == chrome::kChromeUIWebUIToolbarHost);
  }
  return profile;
}

// Cached version of the locale so we can return the locale on the I/O
// thread.
std::string& GetIOThreadApplicationLocale() {
  static base::NoDestructor<std::string> s;
  return *s;
}

// Returns a copy of the given url with its host set to given host and path set
// to given path. Other parts of the url will be the same.
GURL ReplaceURLHostAndPath(const GURL& url,
                           const std::string& host,
                           const std::string& path) {
  GURL::Replacements replacements;
  replacements.SetHostStr(host);
  replacements.SetPathStr(path);
  return url.ReplaceComponents(replacements);
}

bool IsIsolatedWebAppOrigin(const url::Origin& origin) {
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
  return origin.scheme() == webapps::kIsolatedAppScheme;
#else
  return false;
#endif
}

bool IsClipboardFocusExempt(content::RenderFrameHost* main_frame) {
  if (!main_frame) {
    return false;
  }
  const url::Origin& main_frame_origin = main_frame->GetLastCommittedOrigin();
  if (main_frame_origin.scheme() == content::kChromeUIScheme ||
      IsIsolatedWebAppOrigin(main_frame_origin)) {
    return true;
  }
  // chrome-untrusted:// pages and untrusted DevTools frontends (such as
  // remote frontends and popups with untrusted openers) are not exempted:
  // they render untrustworthy content and must not get more clipboard access
  // than a standard web page with the same granted permission (see
  // docs/webui/chrome_untrusted.md), so they fall through to the frame focus
  // requirement.
  if (main_frame_origin.scheme() == content::kChromeDevToolsScheme) {
    content::WebUI* web_ui = main_frame->GetWebUI();
    return web_ui && web_ui->GetController() &&
           web_ui->GetController()->GetTrustPolicy() ==
               content::WebUIController::TrustPolicy::kTrusted;
  }
  return false;
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
bool IsIsolatedWebAppUrl(const GURL& url) {
  return url.SchemeIs(webapps::kIsolatedAppScheme);
}
#endif

// Handles the rewriting of the new tab page URL based on group policy.
bool HandleNewTabPageLocationOverride(
    GURL* url,
    content::BrowserContext* browser_context) {
  if (!search::IsNewTabOrigin(*url)) {
    return false;
  }

  Profile* profile = Profile::FromBrowserContext(browser_context);

  // Don't change the URL when incognito mode.
  if (profile->IsOffTheRecord()) {
    return false;
  }

  std::string ntp_location =
      profile->GetPrefs()->GetString(prefs::kNewTabPageLocationOverride);
  if (ntp_location.empty()) {
    return false;
  }
  url::Component scheme;
  if (!url::ExtractScheme(ntp_location, &scheme)) {
    ntp_location = base::StrCat(
        {url::kHttpsScheme, url::kStandardSchemeSeparator, ntp_location});
  }

  *url = GURL(ntp_location);
  return true;
}

#if !BUILDFLAG(IS_ANDROID)
bool IsFileOrDirectoryPickerWithoutGestureAllowed(
    content::WebContents* contents) {
  if (!contents) {
    return true;
  }

  Profile* profile = Profile::FromBrowserContext(contents->GetBrowserContext());
  if (!profile) {
    return true;
  }

  PrefService* prefs = profile->GetPrefs();
  if (!prefs) {
    return true;
  }

  return !policy::IsOriginInAllowlist(
      contents->GetURL(), prefs,
      prefs::kFileOrDirectoryPickerWithoutGestureAllowedForOrigins);
}
#endif  // !BUILDFLAG(IS_ANDROID)

// Check if autoplay is allowed by policy configuration.
bool IsAutoplayAllowedByPolicy(content::WebContents* contents,
                               PrefService* prefs) {
  if (!contents) {
    return false;
  }

  return policy::IsOriginInAllowlist(contents->GetURL(), prefs,
                                     prefs::kAutoplayAllowlist,
                                     prefs::kAutoplayAllowed);
}

blink::mojom::AutoplayPolicy DetermineWebContentsAutoplayPolicy(
    content::WebContents* web_contents,
    blink::mojom::AutoplayPolicy current_policy) {
  using PolicyStatus = AutoplayPolicyStatusObserver::PolicyStatus;

  Profile* profile = GetProfileForWebPreferences(web_contents);
  if (!profile) {
    return current_policy;
  }
  PrefService* prefs = profile->GetPrefs();

  AutoplayPolicyStatusObserver* observer =
      AutoplayPolicyStatusObserver::GetOrCreateForWebContents(web_contents);

  if (IsAutoplayAllowedByPolicy(web_contents, prefs)) {
    observer->SetPolicyStatus(PolicyStatus::kAllowedByEnterprisePolicy);
    return blink::mojom::AutoplayPolicy::kNoUserGestureRequired;
  }

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
  // If a user requests Read Aloud audio playbaback through the "Listen to this
  // page" entry point in the context menu, page distillation and TTS engine
  // readiness may take longer than the user gesture timeout. Thus, we allow
  // Autoplay when the host is Reading Mode since the user explicitly requested
  // audio playback when clicking the context menu entry point.
  if (web_contents->GetLastCommittedURL().SchemeIs(
          content::kChromeUIUntrustedScheme) &&
      web_contents->GetLastCommittedURL().host() ==
          chrome::kChromeUIUntrustedReadAnythingSidePanelHost) {
    return blink::mojom::AutoplayPolicy::kNoUserGestureRequired;
  }
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
        // BUILDFLAG(IS_CHROMEOS)

  // If we can show a setting to disable autoplay policy and are currently set
  // to `kDocumentUserActivationRequired`, return the user preference.
  if (base::FeatureList::IsEnabled(media::kAutoplayDisableSettings) &&
      current_policy ==
          blink::mojom::AutoplayPolicy::kDocumentUserActivationRequired) {
    if (UnifiedAutoplayConfig::ShouldBlockAutoplay(profile)) {
      observer->SetPolicyStatus(PolicyStatus::kBlockedByUserPreference);
      return blink::mojom::AutoplayPolicy::kDocumentUserActivationRequired;
    } else {
      observer->SetPolicyStatus(PolicyStatus::kAllowedByUserPreference);
      return blink::mojom::AutoplayPolicy::kNoUserGestureRequired;
    }
  }

  // If the domain policy allows autoplay and has delegated that to an iframe,
  // allow autoplay within the iframe. Only allow a nesting of single depth.
  if (web_contents->GetPrimaryMainFrame()->IsFeatureEnabled(
          network::mojom::PermissionsPolicyFeature::kAutoplay) &&
      IsAutoplayAllowedByPolicy(web_contents->GetOuterWebContents(), prefs)) {
    observer->SetPolicyStatus(
        PolicyStatus::kAllowedByDelegatedEnterprisePolicy);
    return blink::mojom::AutoplayPolicy::kNoUserGestureRequired;
  }

  // Allow Autoplay if the user provided mic/cam access. This is for cases such
  // as received-video-call rings occurring before the user interacted with the
  // page. If there is no content_settings, we cannot provide autoplay (e.g.
  // System profile).
  if (const HostContentSettingsMap* const content_settings =
          HostContentSettingsMapFactory::GetForProfile(profile)) {
    const GURL& url = web_contents->GetLastCommittedURL();

    if (content_settings->GetContentSetting(
            url, url, ContentSettingsType::MEDIASTREAM_MIC) ==
            CONTENT_SETTING_ALLOW ||
        content_settings->GetContentSetting(
            url, url, ContentSettingsType::MEDIASTREAM_CAMERA) ==
            CONTENT_SETTING_ALLOW) {
      observer->SetPolicyStatus(PolicyStatus::kAllowedByMicCameraPermission);
      return blink::mojom::AutoplayPolicy::kNoUserGestureRequired;
    }
  }

#if BUILDFLAG(IS_ANDROID)
  // TWAs don't require a user gesture for unmuted autoplay.
  if (base::FeatureList::IsEnabled(features::kAllowUnmutedAutoplayForTWA)) {
    if (auto* delegate = TabAndroid::FromWebContents(web_contents)) {
      if (delegate->IsTrustedWebActivity()) {
        observer->SetPolicyStatus(PolicyStatus::kAllowedByTWA);
        return blink::mojom::AutoplayPolicy::kNoUserGestureRequired;
      }
    }
  }
#endif  // BUILDFLAG(IS_ANDROID)

  if (MediaEngagementService::IsEnabled()) {
    MediaEngagementService* mei_service = MediaEngagementService::Get(profile);
    if (mei_service && mei_service->HasHighEngagement(url::Origin::Create(
                           web_contents->GetLastCommittedURL()))) {
      if (base::FeatureList::IsEnabled(
              media::kMediaEngagementBypassAutoplayPolicies)) {
        observer->SetPolicyStatus(PolicyStatus::kAllowedByMediaEngagement);
      } else {
        observer->SetPolicyStatus(
            PolicyStatus::kWouldBeAllowedByMediaEngagement);
      }
      return current_policy;
    }
  }

  observer->SetPolicyStatus(PolicyStatus::kDefaultPolicyApplied);
  return current_policy;
}

blink::mojom::AutoplayPolicy GetAutoplayPolicyForWebContents(
    WebContents* web_contents) {
  const base::CommandLine& command_line =
      *base::CommandLine::ForCurrentProcess();

  std::string autoplay_policy = media::GetEffectiveAutoplayPolicy(command_line);
  auto result = blink::mojom::AutoplayPolicy::kDocumentUserActivationRequired;

  if (autoplay_policy == switches::autoplay::kNoUserGestureRequiredPolicy) {
    result = blink::mojom::AutoplayPolicy::kNoUserGestureRequired;
  } else if (autoplay_policy ==
             switches::autoplay::kUserGestureRequiredPolicy) {
    result = blink::mojom::AutoplayPolicy::kUserGestureRequired;
  } else if (autoplay_policy ==
             switches::autoplay::kDocumentUserActivationRequiredPolicy) {
    result = blink::mojom::AutoplayPolicy::kDocumentUserActivationRequired;
  } else {
    NOTREACHED();
  }

  return DetermineWebContentsAutoplayPolicy(web_contents, result);
}

#if BUILDFLAG(IS_ANDROID)
int GetCrashSignalFD(const base::CommandLine& command_line) {
  return crashpad::CrashHandlerHost::Get()->GetDeathSignalSocket();
}
#elif BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
int GetCrashSignalFD(const base::CommandLine& command_line) {
  int fd;
  return crash_reporter::GetHandlerSocket(&fd, nullptr) ? fd : -1;
}
#endif  // BUILDFLAG(IS_ANDROID)

void SetApplicationLocaleOnIOThread(const std::string& locale) {
  CHECK_CURRENTLY_ON(BrowserThread::IO, base::NotFatalUntil::M163);
  GetIOThreadApplicationLocale() = locale;
}

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)

// Returns true if there is an extension matching `url` in `render_process_id`
// with `permission`.
//
// GetExtensionOrAppByURL requires a full URL in order to match with a hosted
// app, even though normal extensions just use the host.
bool URLHasExtensionPermission(extensions::ProcessMap* process_map,
                               extensions::ExtensionRegistry* registry,
                               const GURL& url,
                               content::ChildProcessId render_process_id,
                               APIPermissionID permission) {
  // Includes web URLs that are part of an extension's web extent.
  const Extension* extension =
      registry->enabled_extensions().GetExtensionOrAppByURL(url);
  return extension &&
         extension->permissions_data()->HasAPIPermission(permission) &&
         process_map->Contains(extension->id(), render_process_id);
}
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

mojo::PendingRemote<prerender::mojom::NoStatePrefetchCanceler>
GetNoStatePrefetchCanceler(
    base::OnceCallback<content::WebContents*()> wc_getter) {
  mojo::PendingRemote<prerender::mojom::NoStatePrefetchCanceler> canceler;
  prerender::ChromeNoStatePrefetchContentsDelegate::FromWebContents(
      std::move(wc_getter).Run())
      ->AddNoStatePrefetchCancelerReceiver(
          canceler.InitWithNewPipeAndPassReceiver());
  return canceler;
}

#if BUILDFLAG(ENABLE_WEBUI_NTP)
mojo::AssociatedRemote<chrome::mojom::RendererConfiguration>
GetRendererConfiguration(content::RenderProcessHost* render_process_host) {
  IPC::ChannelProxy* channel = render_process_host->GetChannel();
  mojo::AssociatedRemote<chrome::mojom::RendererConfiguration>
      renderer_configuration;
  channel->GetRemoteAssociatedInterface(&renderer_configuration);
  return renderer_configuration;
}
#endif

bool ShouldHonorPolicies() {
  bool management_check_required = false;

#if BUILDFLAG(IS_WIN)
  management_check_required = true;
#elif BUILDFLAG(IS_MAC)
  if (base::FeatureList::GetInstance() &&
      base::FeatureList::IsEnabled(
          policy::features::kUseManagementServiceForSensitivePolicies)) {
    management_check_required = true;
  }
#endif

  if (management_check_required) {
    return policy::ManagementServiceFactory::GetForPlatform()
               ->GetManagementAuthorityTrustworthinessForPolicyLoading() >=
           policy::ManagementAuthorityTrustworthiness::TRUSTED;
  }
  return true;
}

// Used by Enterprise policy. Disable blocking of navigations toward external
// applications from a sandboxed iframe.
// https://chromestatus.com/feature/5680742077038592
const char kDisableSandboxExternalProtocolSwitch[] =
    "disable-sandbox-external-protocols";

// Direct launch schemes (google-chrome:, chromium:) are not supported on
// Android.
#if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || \
    BUILDFLAG(IS_WIN)
// Opens the inner URL of a direct launch scheme URL (e.g. google-chrome:) in
// `web_contents`, if it still exists.
void OpenDirectLaunchUrl(base::WeakPtr<content::WebContents> web_contents,
                         const content::OpenURLParams& params) {
  if (web_contents) {
    web_contents->OpenURL(params, /*navigation_handle_callback=*/{});
  }
}
#endif

void LaunchURL(
    base::WeakPtr<ChromeContentBrowserClient> client,
    const GURL& url,
    content::WebContents::Getter web_contents_getter,
    ui::PageTransition page_transition,
    bool is_primary_main_frame,
    bool is_in_fenced_frame_tree,
    network::mojom::WebSandboxFlags sandbox_flags,
    bool has_user_gesture,
    const std::optional<url::Origin>& initiating_origin,
    content::WeakDocumentPtr initiator_document,
    mojo::PendingRemote<network::mojom::URLLoaderFactory>* out_factory) {
  // If there is no longer a WebContents, the request may have raced with tab
  // closing. Don't fire the external request. (It may have been a prerender.)
  content::WebContents* web_contents = web_contents_getter.Run();
  if (!web_contents) {
    return;
  }

  // Do not launch external requests attached to unswapped no-state prefetchers.
  prerender::NoStatePrefetchContents* no_state_prefetch_contents =
      prerender::ChromeNoStatePrefetchContentsDelegate::FromWebContents(
          web_contents);
  if (no_state_prefetch_contents) {
    no_state_prefetch_contents->Destroy(
        prerender::FINAL_STATUS_UNSUPPORTED_SCHEME);
    return;
  }

  // Do not launch external requests for schemes that have a handler registered.
  custom_handlers::ProtocolHandlerRegistry* protocol_handler_registry =
      ProtocolHandlerRegistryFactory::GetForBrowserContext(
          web_contents->GetBrowserContext());
  if (protocol_handler_registry &&
      protocol_handler_registry->IsHandledProtocol(url.GetScheme())) {
    return;
  }

  // Sandbox flags
  // =============
  //
  // Navigations to external protocol in iframe can be seen as "top-level"
  // navigations somehow, because they cause the user to switch from Chrome's
  // page toward a different application.
  //
  // Internally in Chrome, they are seen as aborted iframe navigation, so the
  // regular sandbox logic do not really apply.
  //
  // This block adds an extra logic, gating external protocol in iframes to have
  // one of:
  // - 'allow-top-navigation'
  // - 'allow-top-navigation-to-custom-protocols'
  // - 'allow-top-navigation-by-user-navigation' + user-activation
  // - 'allow-popups'
  //
  // See https://crbug.com/40053861
  if (!is_primary_main_frame) {
    using SandboxFlags = network::mojom::WebSandboxFlags;
    auto allow = [&](SandboxFlags flag) {
      return (sandbox_flags & flag) == SandboxFlags::kNone;
    };
    bool allowed = (allow(SandboxFlags::kTopNavigationToCustomProtocols)) ||
                   (allow(SandboxFlags::kTopNavigationByUserActivation) &&
                    has_user_gesture);

    if (!allowed) {
      content::RenderFrameHost* rfh = web_contents->GetPrimaryMainFrame();
      if (client) {
        client->LogWebFeatureForCurrentPage(
            rfh, blink::mojom::WebFeature::kExternalProtocolBlockedBySandbox);
      }

      if (!base::CommandLine::ForCurrentProcess()->HasSwitch(
              kDisableSandboxExternalProtocolSwitch)) {
        rfh->AddMessageToConsole(
            blink::mojom::ConsoleMessageLevel::kError,
            "Navigation to external protocol blocked by sandbox, because it "
            "doesn't contain any of: "
            "'allow-top-navigation-to-custom-protocols', "
            "'allow-top-navigation-by-user-activation', "
            "'allow-top-navigation', or "
            "'allow-popups'. See "
            "https://chromestatus.com/feature/5680742077038592 and "
            "https://chromeenterprise.google/policies/"
            "#SandboxExternalProtocolBlocked");
        return;
      }
    }
  }

  bool is_allowlisted = false;
  PolicyBlocklistService* service =
      ChromePolicyBlocklistServiceFactory::GetForProfile(
          Profile::FromBrowserContext(web_contents->GetBrowserContext()));
  if (ShouldHonorPolicies() && service) {
    const policy::URLBlocklist::URLBlocklistState url_state =
        service->GetURLBlocklistState(url);
    is_allowlisted =
        url_state == policy::URLBlocklist::URLBlocklistState::URL_IN_ALLOWLIST;
  }

#if BUILDFLAG(IS_CHROMEOS)
  // Never skip security checks for the intent:// scheme because
  // `ExternalProtocolHandler::LaunchUrlWithoutSecurityCheck` does not handle
  // intent:// URLs correctly (or any URLs that should be opened in ARC).
  // TODO(b/331400224): Fix `LaunchUrlWithoutSecurityCheck` to handle intent://
  // URLs correctly and stop treating them in a special way here.
  if (url.SchemeIs("intent")) {
    is_allowlisted = false;
  }
#endif

  // If the URL is in allowlist, we launch it without asking the user and
  // without any additional security checks. Since the URL is allowlisted,
  // we assume it can be executed.
  if (is_allowlisted) {
    ExternalProtocolHandler::LaunchUrlWithoutSecurityCheck(
        url, web_contents, std::move(initiator_document));
  } else {
    ExternalProtocolHandler::LaunchUrl(
        url, std::move(web_contents_getter), page_transition, has_user_gesture,
        is_in_fenced_frame_tree, initiating_origin,
        std::move(initiator_document)
#if BUILDFLAG(IS_ANDROID)
            ,
        out_factory
#endif
    );
  }
}

void MaybeAppendSecureOriginsAllowlistSwitch(base::CommandLine* cmdline) {
  // |allowlist| combines pref/policy + cmdline switch in the browser process.
  // For renderer and utility (e.g. NetworkService) processes the switch is the
  // only available source, so below the combined (pref/policy + cmdline)
  // allowlist of secure origins is injected into |cmdline| for these other
  // processes.
  std::vector<std::string> allowlist =
      network::SecureOriginAllowlist::GetInstance().GetCurrentAllowlist();
  if (!allowlist.empty()) {
    cmdline->AppendSwitchASCII(
        network::switches::kUnsafelyTreatInsecureOriginAsSecure,
        base::JoinString(allowlist, ","));
  }
}

#if BUILDFLAG(ENABLE_SEPARATE_RENDERER_BINARY) && \
    (BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX))
#if BUILDFLAG(IS_WIN)
bool IsInSeparateRendererPrereadArm() {
  const startup_metric_utils::PrereadExperimentGroup group =
      startup_metric_utils::GetCommon().preread_group();
  return group ==
             startup_metric_utils::PrereadExperimentGroup::kSeparateParallel ||
         group ==
             startup_metric_utils::PrereadExperimentGroup::kSeparateSyncBrowser;
}
#endif  // BUILDFLAG(IS_WIN)

// Returns true if renderer processes should use the separate renderer binary.
// On Windows, `PrereadExperimentGroup` controls default enrollment (baseline
// arms stay on `chrome.dll` unless `SeparateRendererBinary` is overridden on
// the command line, while separate-renderer arms use `chrome_renderer.dll`
// unless disabled via Finch or the command line). Check `preread_group()`
// before `FeatureList::IsEnabled()` so non-separate arms do not activate the
// `kSeparateRendererBinary` field trial.
// TODO(crbug.com/592021137): Pass `--enable-features=SeparateRendererBinary` in
// `tools/pgo/generate_profile.py` when `--separate-renderer-pgo` is enabled so
// Windows PGO runs do not depend on `MachineGuid` cohort bucketing.
bool ShouldUseSeparateRendererBinary() {
#if BUILDFLAG(IS_WIN)
  base::FeatureList* const feature_list = base::FeatureList::GetInstance();
  if (feature_list->IsFeatureOverriddenFromCommandLine(
          features::kSeparateRendererBinary.name)) {
    return feature_list->IsFeatureOverriddenFromCommandLine(
        features::kSeparateRendererBinary.name,
        base::FeatureList::OVERRIDE_ENABLE_FEATURE);
  }
  return IsInSeparateRendererPrereadArm() &&
         base::FeatureList::IsEnabled(features::kSeparateRendererBinary);
#else
  return base::FeatureList::IsEnabled(features::kSeparateRendererBinary);
#endif
}
#endif  // BUILDFLAG(ENABLE_SEPARATE_RENDERER_BINARY) &&
        // (BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX))

#if BUILDFLAG(IS_WIN)
// Selects the renderer module for `process` (recording any staged dynamic
// patch on `ChildModuleManager` once per launch) and appends the switches
// instructing `MainDllLoader` which renderer DLL to load. `process` may be
// null.
void SelectAndAppendRendererModuleSwitches(
    base::CommandLine& command_line,
    content::RenderProcessHost* process,
    [[maybe_unused]] bool launched_from_main_dll_loader) {
  if (process) {
    if (child_module::ChildModuleManager* child_module_manager =
            g_browser_process->GetFeatures()->child_module_manager()) {
      if (base::optional_ref<const child_module::ChildModuleManager::Module>
              module = child_module_manager->SelectModuleForProcess(
                  process->GetID())) {
        command_line.AppendSwitchASCII(switches::kChildModuleVersion,
                                       module->version.GetString());
        // The renderer cannot compute the user path component identifying the
        // directory that holds the patch, so provide it.
        command_line.AppendSwitchPath(
            switches::kChildModuleUserPathComponent,
            child_module::GetUserPathComponentFromRendererBinaryPath(
                module->renderer_binary_path));
        return;
      }
    }
  }
#if BUILDFLAG(ENABLE_SEPARATE_RENDERER_BINARY)
  if (launched_from_main_dll_loader && ShouldUseSeparateRendererBinary()) {
    command_line.AppendSwitch(switches::kSeparateRendererBinary);
  }
#endif
}

bool HasSeparateRendererModuleSwitches(const base::CommandLine& command_line) {
  return command_line.HasSwitch(switches::kChildModuleVersion)
#if BUILDFLAG(ENABLE_SEPARATE_RENDERER_BINARY)
         || command_line.HasSwitch(switches::kSeparateRendererBinary)
#endif
      ;
}

#if !defined(COMPONENT_BUILD) && !defined(ADDRESS_SANITIZER)
// Returns the full path to `module_name` in the current module's directory
// (which is the versioned sub-directory for proper installs, or the executable
// directory for dev builds). The identified file is not guaranteed to exist.
base::FilePath GetModulePath(std::wstring_view module_name) {
  return base::PathService::CheckedGet(base::DIR_MODULE).Append(module_name);
}
#endif  // !defined(COMPONENT_BUILD) && !defined(ADDRESS_SANITIZER)
#endif  // BUILDFLAG(IS_WIN)

void MaybeAddCondition(
    std::unique_ptr<content::CommitDeferringCondition> maybe_condition,
    std::vector<std::unique_ptr<content::CommitDeferringCondition>>*
        conditions) {
  if (maybe_condition) {
    conditions->push_back(std::move(maybe_condition));
  }
}

#if BUILDFLAG(IS_CHROMEOS)
void NotifyMultiCaptureStarted(const std::string& label,
                               content::WebContents* web_contents,
                               const webapps::AppId* app_id,
                               content::BrowserContext* browser_context,
                               base::OnceClosure stop_callback) {
  const url::Origin origin =
      url::Origin::Create(web_contents->GetLastCommittedURL());
  CHECK(app_id);

  CHECK_DEREF(multi_capture::MultiCaptureUsageIndicatorServiceFactory::
                  GetForBrowserContext(browser_context))
      .MultiCaptureStarted(label, *app_id);

  CHECK_DEREF(
      multi_capture::MultiCaptureSessionControllerFactory::GetForBrowserContext(
          browser_context))
      .MultiCaptureStarted(label, std::move(stop_callback));
}

void NotifyMultiCaptureStopped(const std::string& label,
                               content::BrowserContext* browser_context) {
  CHECK_DEREF(multi_capture::MultiCaptureUsageIndicatorServiceFactory::
                  GetForBrowserContext(browser_context))
      .MultiCaptureStopped(label);

  CHECK_DEREF(
      multi_capture::MultiCaptureSessionControllerFactory::GetForBrowserContext(
          browser_context))
      .MultiCaptureStopped(label);
}
#endif  // BUILDFLAG(IS_CHROMEOS)

std::unique_ptr<blocked_content::PopupNavigationDelegate>
CreatePopupNavigationDelegate(NavigateParams params) {
  return std::make_unique<ChromePopupNavigationDelegate>(std::move(params));
}

ChromeContentBrowserClient::PopupNavigationDelegateFactory
    g_popup_navigation_delegate_factory = &CreatePopupNavigationDelegate;

#if BUILDFLAG(ENABLE_DEVTOOLS_FRONTEND) && !BUILDFLAG(CHROME_FOR_TESTING)
bool DetermineIfDevToolsUserForProcessPerSite() {
  bool is_devtools_user = false;
  // Only count uses of DevTools from within the last week.
  constexpr base::TimeDelta kDevToolsUserActivityWindow = base::Days(7);
  auto now = base::Time::Now();
  if (ProfileManager* profile_manager = g_browser_process->profile_manager()) {
    std::vector<Profile*> profiles = profile_manager->GetLoadedProfiles();
    for (auto* profile : profiles) {
      base::Time last_open_time = base::Time::FromDeltaSinceWindowsEpoch(
          base::Milliseconds(profile->GetPrefs()->GetInt64(
              prefs::kDevToolsLastOpenTimestamp)));
      if (now - last_open_time < kDevToolsUserActivityWindow) {
        is_devtools_user = true;
        break;
      }
    }
  }
  base::UmaHistogramBoolean(
      "SiteIsolation.ProcessPerSiteWithMainFrameThreshold.IsDevToolsUser",
      is_devtools_user);
  return is_devtools_user;
}
#endif

net::handles::NetworkHandle GetBoundNetworkFromRenderFrameHost(
    content::RenderFrameHost* frame) {
  auto* web_contents = WebContents::FromRenderFrameHost(frame);
  if (!web_contents) {
    return net::handles::kInvalidNetworkHandle;
  }
  return web_contents->GetTargetNetwork();
}

ProfileSelections GetHumanProfileSelections() {
  return ProfileSelections::Builder()
      .WithRegular(ProfileSelection::kOwnInstance)
      .WithGuest(ProfileSelection::kOffTheRecordOnly)
      .WithSystem(ProfileSelection::kNone)
      .WithAshInternals(ProfileSelection::kNone)
      .Build();
}

bool IsActorActingOnWebContents(WebContents* web_contents) {
  auto* actor_service =
      actor::ActorKeyedService::Get(web_contents->GetBrowserContext());
  if (!actor_service) {
    return false;
  }

  return actor_service->GetActingActorTaskForWebContents(web_contents) !=
         nullptr;
}

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE) && !BUILDFLAG(IS_ANDROID)
bool ShouldGrantWindowManagementPrivilegesToIwaChildWindow(
    WebContents* web_contents,
    const content::SiteInstance& main_frame_site) {
  if (!main_frame_site.GetSecurityPrincipal().SchemeIs(
          webapps::kIsolatedAppScheme)) {
    return false;
  }

  // This is a child window, so check the opener.
  content::RenderFrameHost* opener_frame = web_contents->GetOpener();
  if (!opener_frame) {
    return false;
  }

  return Profile::FromBrowserContext(web_contents->GetBrowserContext())
             ->GetPermissionController()
             ->GetPermissionStatusForCurrentDocument(
                 content::PermissionDescriptorUtil::
                     CreatePermissionDescriptorForPermissionType(
                         blink::PermissionType::WINDOW_MANAGEMENT),
                 opener_frame) == blink::mojom::PermissionStatus::GRANTED;
}

std::optional<GURL> GetIwaCustomManifestUrl(
    content::WebContents* web_contents) {
  if (const auto* app_id = web_app::WebAppTabHelper::GetAppId(web_contents)) {
    Profile* profile =
        Profile::FromBrowserContext(web_contents->GetBrowserContext());
    const auto& registrar =
        web_app::WebAppProvider::GetForWebApps(profile)->registrar_unsafe();
    if (const auto* web_app = registrar.GetAppById(
            *app_id, web_app::WebAppFilter::IsIsolatedApp() |
                         web_app::WebAppFilter::IsIsolatedSubApp())) {
      return web_app->manifest_url();
    }
  }
  return std::nullopt;
}
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE) && !BUILDFLAG(IS_ANDROID)

// Returns whether WebUIs at `site_url` load build-time bundled V8 code caches.
// The code cache opt-in and the V8 flag override policy share this predicate
// because V8 rejects bundled bytecode in a process that allows flag overrides.
bool IsWebUIBundledCodeCacheEnabledForSite(const GURL& site_url) {
  if (!base::FeatureList::IsEnabled(features::kWebUIBundledCodeCache)) {
    return false;
  }
  if (UsesTopChromeWebUIProcess(site_url)) {
    return true;
  }
#if BUILDFLAG(ENABLE_WEBUI_GENERATE_CODE_CACHE) && !BUILDFLAG(IS_ANDROID) && \
    BUILDFLAG(ENABLE_WEBUI_NTP)
  return site_url.SchemeIs(content::kChromeUIScheme) &&
         site_url.host() == chrome::kChromeUINewTabPageHost &&
         base::FeatureList::IsEnabled(
             features::kWebUIBundledCodeCacheForNewTabPage);
#else
  return false;
#endif  // BUILDFLAG(ENABLE_WEBUI_GENERATE_CODE_CACHE) &&
        // !BUILDFLAG(IS_ANDROID) && BUILDFLAG(ENABLE_WEBUI_NTP)
}

}  // namespace

// static
GURL ChromeContentBrowserClient::GetPrewarmUrl() {
  const std::string override_url = features::kPrewarmUrlOverride.Get();
  if (!override_url.empty()) {
    return GURL(override_url);
  }
  static const base::NoDestructor<GURL> kDefaultUrl(
      "https://www.google.com/search/warmup.html");
  return *kDefaultUrl;
}

// static
ChromeContentBrowserClient::PopupNavigationDelegateFactory&
ChromeContentBrowserClient::GetPopupNavigationDelegateFactoryForTesting() {
  return g_popup_navigation_delegate_factory;
}

#if BUILDFLAG(IS_WIN)
ChromeContentBrowserClient::ChromeContentBrowserClient()
    : ChromeContentBrowserClient(/*launched_from_main_dll_loader=*/false) {}

ChromeContentBrowserClient::ChromeContentBrowserClient(
    bool launched_from_main_dll_loader)
    : launched_from_main_dll_loader_(launched_from_main_dll_loader) {
#else
ChromeContentBrowserClient::ChromeContentBrowserClient() {
#endif
#if BUILDFLAG(ENABLE_PLUGINS)
  extra_parts_.push_back(
      std::make_unique<ChromeContentBrowserClientPluginsPart>());
#endif

#if BUILDFLAG(IS_CHROMEOS)
  extra_parts_.push_back(
      std::make_unique<ChromeContentBrowserClientTabletModePart>());
#endif  // BUILDFLAG(IS_CHROMEOS)

#if !BUILDFLAG(IS_ANDROID)
  extra_parts_.push_back(
      std::make_unique<ChromeContentBrowserClientWebUiPart>());
#endif

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  extra_parts_.push_back(
      std::make_unique<ChromeContentBrowserClientExtensionsPart>());
#elif BUILDFLAG(ENABLE_GUEST_VIEW) && BUILDFLAG(IS_ANDROID)
  extra_parts_.push_back(
      std::make_unique<android::ChromeContentBrowserClientGuestViewPart>());
#endif

#if !BUILDFLAG(IS_ANDROID)
  extra_parts_.push_back(
      std::make_unique<ChromeContentBrowserClientIsolatedWebAppsPart>());
#endif

  extra_parts_.push_back(
      std::make_unique<ChromeContentBrowserClientPerformanceManagerPart>());
}

ChromeContentBrowserClient::~ChromeContentBrowserClient() {
  // std::vector<> does not guarantee any specific destruction order, so
  // explicitly destroy elements in the reverse order per header comment.
  while (!extra_parts_.empty()) {
    extra_parts_.pop_back();
  }
}

// static
void ChromeContentBrowserClient::RegisterLocalStatePrefs(
    PrefRegistrySimple* registry) {
  registry->RegisterFilePathPref(prefs::kDiskCacheDir, base::FilePath());
  registry->RegisterIntegerPref(prefs::kDiskCacheSize, 0);
  registry->RegisterStringPref(prefs::kIsolateOrigins, std::string());
  registry->RegisterBooleanPref(prefs::kSitePerProcess, false);
  registry->RegisterBooleanPref(prefs::kTabFreezingEnabled, true);
  registry->RegisterIntegerPref(prefs::kSCTAuditingHashdanceReportCount, 0);
  registry->RegisterBooleanPref(prefs::kDataURLWhitespacePreservationEnabled,
                                true);
  registry->RegisterBooleanPref(prefs::kEnableUnsafeSwiftShader, false);
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_ANDROID)
  registry->RegisterBooleanPref(prefs::kOutOfProcessSystemDnsResolutionEnabled,
                                true);
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_ANDROID)
#if !BUILDFLAG(IS_ANDROID)
  registry->RegisterBooleanPref(prefs::kOriginKeyedProcessesEnabled, false);
#endif  // !BUILDFLAG(IS_ANDROID)
}

// static
void ChromeContentBrowserClient::RegisterProfilePrefs(
    user_prefs::PrefRegistrySyncable* registry) {
  registry->RegisterBooleanPref(prefs::kDisable3DAPIs, false);
  registry->RegisterBooleanPref(prefs::kEnableHyperlinkAuditing, true);
  // Register user prefs for mapping SitePerProcess and IsolateOrigins in
  // user policy in addition to the same named ones in Local State (which are
  // used for mapping the command-line flags).
  registry->RegisterStringPref(prefs::kIsolateOrigins, std::string());
  registry->RegisterBooleanPref(prefs::kSitePerProcess, false);
  registry->RegisterListPref(
      site_isolation::prefs::kUserTriggeredIsolatedOrigins);
  registry->RegisterDictionaryPref(
      site_isolation::prefs::kWebTriggeredIsolatedOrigins);
  registry->RegisterDictionaryPref(
      prefs::kDevToolsBackgroundServicesExpirationDict);
  registry->RegisterBooleanPref(prefs::kSignedHTTPExchangeEnabled, true);
  registry->RegisterBooleanPref(prefs::kAutoplayAllowed, false);
  registry->RegisterListPref(prefs::kAutoplayAllowlist);
#if !BUILDFLAG(IS_ANDROID)
  registry->RegisterListPref(
      prefs::kFileOrDirectoryPickerWithoutGestureAllowedForOrigins);
  registry->RegisterIntegerPref(prefs::kFetchKeepaliveDurationOnShutdown, 0);
  registry->RegisterBooleanPref(
      prefs::kSharedArrayBufferUnrestrictedAccessAllowed, false);
#endif
#if BUILDFLAG(ENABLE_SCREEN_CAPTURE)
  registry->RegisterListPref(
      prefs::kScreenCaptureWithoutGestureAllowedForOrigins);
#endif
  registry->RegisterBooleanPref(prefs::kSandboxExternalProtocolBlocked, true);
  registry->RegisterBooleanPref(prefs::kSSLErrorOverrideAllowed, true);
  registry->RegisterListPref(prefs::kSSLErrorOverrideAllowedForOrigins);
  registry->RegisterBooleanPref(prefs::kCompressionDictionaryTransportEnabled,
                                true);
  registry->RegisterBooleanPref(
      prefs::kSuppressDifferentOriginSubframeJSDialogs, true);
#if BUILDFLAG(IS_ANDROID)
  registry->RegisterBooleanPref(prefs::kWebXRImmersiveArEnabled, true);
#endif
  registry->RegisterBooleanPref(prefs::kPromptOnMultipleMatchingCertificates,
                                false);
  registry->RegisterBooleanPref(prefs::kCorsNonWildcardRequestHeadersSupport,
                                true);
  registry->RegisterBooleanPref(prefs::kIPv6ReachabilityOverrideEnabled, false);
  registry->RegisterDictionaryPref(
      enterprise::content::kCopyPreventionSettings);
  registry->RegisterBooleanPref(prefs::kOriginAgentClusterDefaultEnabled, true);

  registry->RegisterBooleanPref(
      prefs::kStrictMimetypeCheckForWorkerScriptsEnabled, true);
  registry->RegisterBooleanPref(policy::policy_prefs::kFeedbackSurveysEnabled,
                                true);
  registry->RegisterBooleanPref(
      prefs::kAccessControlAllowMethodsInCORSPreflightSpecConformant, true);
  registry->RegisterBooleanPref(prefs::kDataUrlInSvgUseEnabled, false);
  registry->RegisterBooleanPref(prefs::kPartitionedBlobUrlUsage, true);

  registry->RegisterBooleanPref(prefs::kXSLTDeprecationBannerSuppressed, false);

  registry->RegisterBooleanPref(
      policy::policy_prefs::kCSSCustomStateDeprecatedSyntaxEnabled,
      /*default_value=*/false);

  registry->RegisterBooleanPref(
      policy::policy_prefs::
          kAllowBackForwardCacheForCacheControlNoStorePageEnabled,
      true);

  registry->RegisterBooleanPref(
      policy::policy_prefs::kRestrictBackgroundFetchFromServiceWorkerEnabled,
      true);

  registry->RegisterBooleanPref(
      policy::policy_prefs::kForcePermissionPolicyUnloadDefaultEnabled, false);

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  registry->RegisterListPref(prefs::kMandatoryExtensionsForIncognitoNavigation);
#endif

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_ANDROID)
  registry->RegisterBooleanPref(
      policy::policy_prefs::kProtectedContentIdentifiersAllowed, true);
#endif

  registry->RegisterBooleanPref(prefs::kSharedWorkerBlobURLFixEnabled, true);
  registry->RegisterBooleanPref(prefs::kDataUrlInWebWorkerOpaqueOriginEnabled,
                                true);
  registry->RegisterBooleanPref(prefs::kSharedWorkerExtendedLifetimeEnabled,
                                true);
  registry->RegisterBooleanPref(
      policy::policy_prefs::kBackForwardCacheForWebSocketsAllowed, true);
  registry->RegisterBooleanPref(
      prefs::kServiceWorkerToControlSrcdocIframeEnabled, true);
  registry->RegisterBooleanPref(policy::policy_prefs::kBuiltInAIAPIsEnabled,
                                true);
  registry->RegisterBooleanPref(
      prefs::kClearWindowNameForNewBrowsingContextGroup, true);
  registry->RegisterBooleanPref(prefs::kPrefetchWithServiceWorkerEnabled, true);
  registry->RegisterBooleanPref(prefs::kServiceWorkerAutoPreloadEnabled, true);

  registry->RegisterIntegerPref(prefs::kCpuPerformanceTierOverride,
                                prefs::kCpuPerformanceTierOverrideNone);

  for (const auto& entry :
       blink::features::GetEnterprisePolicyFeatureEntries()) {
    registry->RegisterBooleanPref(entry.pref_name, false);
  }
}

// static
void ChromeContentBrowserClient::SetApplicationLocale(
    const std::string& locale) {
  // The common case is that this function is called early in Chrome startup
  // before any threads are created or registered. When there are no threads,
  // we can just set the string without worrying about threadsafety.
  if (!BrowserThread::IsThreadInitialized(BrowserThread::IO)) {
    GetIOThreadApplicationLocale() = locale;
    return;
  }

  // Otherwise we're being called to change the locale. In this case set it on
  // the IO thread.
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M163);

  content::GetIOThreadTaskRunner({})->PostTask(
      FROM_HERE, base::BindOnce(&SetApplicationLocaleOnIOThread, locale));
}

// static
void ChromeContentBrowserClient::DisableAdvancedProtectionCachingForTests() {
  g_disable_advanced_protection_caching_for_tests = true;
}

void ChromeContentBrowserClient::MaybeSetTargetNetwork(
    net::handles::NetworkHandle bound_network,
    network::URLLoaderFactoryBuilder& factory_builder,
    bool is_for_network_service) {
  if (bound_network == net::handles::kInvalidNetworkHandle ||
      !is_for_network_service) {
    return;
  }
  factory_builder.SetTargetNetwork(bound_network);
}

std::unique_ptr<content::BrowserMainParts>
ChromeContentBrowserClient::CreateBrowserMainParts(bool is_integration_test) {
  return ChromeBrowserMainParts::Create(
      is_integration_test, &startup_data_,
      base::BindOnce(&ChromeContentBrowserClient::InitOnUIThread,
                     weak_factory_.GetWeakPtr()));
}

void ChromeContentBrowserClient::PostAfterStartupTask(
    const base::Location& from_here,
    const scoped_refptr<base::SequencedTaskRunner>& task_runner,
    base::OnceClosure task) {
  AfterStartupTaskUtils::PostTask(from_here, task_runner, std::move(task));
}

bool ChromeContentBrowserClient::IsBrowserStartupComplete() {
  return AfterStartupTaskUtils::IsBrowserStartupComplete();
}

void ChromeContentBrowserClient::SetBrowserStartupIsCompleteForTesting() {
  AfterStartupTaskUtils::SetBrowserStartupIsCompleteForTesting();
}

bool ChromeContentBrowserClient::IsShuttingDown() {
  return browser_shutdown::HasShutdownStarted();
}

void ChromeContentBrowserClient::ThreadPoolWillTerminate() {
  sampling_profiler_.reset();
#if BUILDFLAG(IS_WIN)
  windows_system_tracing_launch_subscription_ = {};
  windows_system_tracing_client_.reset();
#endif
}

content::StoragePartitionConfig
ChromeContentBrowserClient::GetStoragePartitionConfigForSite(
    content::BrowserContext* browser_context,
    const GURL& site) {
  // Default to the browser-wide storage partition and override based on |site|
  // below.
  content::StoragePartitionConfig default_storage_partition_config =
      content::StoragePartitionConfig::CreateDefault(browser_context);

  // A non-default storage partition is used in the following situations:
  // - To enforce process isolation between a more-trusted content (Chrome Apps,
  // Extensions, and Isolated Web Apps) and regular web content.
  // - For the <webview> tag, which Chrome Apps, Isolated Web Apps and WebUI use
  // to create temporary storage buckets for loading various kinds of web
  // content.
  //
  // In general, those use cases aren't considered part of the user's normal
  // browsing activity.
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  if (site.SchemeIs(extensions::kExtensionScheme)) {
    // The host in an extension site URL is the extension_id.
    CHECK(site.has_host());
    return extensions::util::GetStoragePartitionConfigForExtensionId(
        site.GetHost(), browser_context);
  }
#endif

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE) && !BUILDFLAG(IS_ANDROID)
  if (content::SiteIsolationPolicy::ShouldUrlUseApplicationIsolationLevel(
          browser_context, site)) {
    CHECK(IsIsolatedWebAppUrl(site));
    ASSIGN_OR_RETURN(const auto iwa_url_info,
                     web_app::IsolatedWebAppUrlInfo::Create(site),
                     [&](const auto&) {
                       LOG(ERROR) << "Invalid isolated-app URL: " << site;
                       return default_storage_partition_config;
                     });

    return iwa_url_info.storage_partition_config(browser_context);
  }
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE) && !BUILDFLAG(IS_ANDROID)

  return default_storage_partition_config;
}

std::unique_ptr<content::WebContentsViewDelegate>
ChromeContentBrowserClient::GetWebContentsViewDelegate(
    content::WebContents* web_contents) {
  return CreateWebContentsViewDelegate(web_contents);
}

bool ChromeContentBrowserClient::AllowGpuLaunchRetryOnIOThread() {
#if BUILDFLAG(IS_ANDROID)
  const base::android::ApplicationState app_state =
      base::android::ApplicationStatusListener::GetState();
  return base::android::APPLICATION_STATE_UNKNOWN == app_state ||
         base::android::APPLICATION_STATE_HAS_RUNNING_ACTIVITIES == app_state ||
         base::android::APPLICATION_STATE_HAS_PAUSED_ACTIVITIES == app_state;
#else
  return true;
#endif
}

void ChromeContentBrowserClient::RenderProcessWillLaunch(
    content::RenderProcessHost* host) {
  Profile* profile = Profile::FromBrowserContext(host->GetBrowserContext());

  WebRtcLoggingController::AttachToRenderProcessHost(host);

  host->SetUserData(
      AudioDebugRecordingsHandler::kAudioDebugRecordingsHandlerKey,
      std::make_unique<base::UserDataAdapter<AudioDebugRecordingsHandler>>(
          base::MakeRefCounted<AudioDebugRecordingsHandler>(profile)));

  // The RendereUpdater might be null for some irregular profiles, e.g. the
  // System Profile.
  if (RendererUpdater* service =
          RendererUpdaterFactory::GetForProfile(profile)) {
    service->InitializeRenderer(host);
  }

  for (auto& part : extra_parts_) {
    part->RenderProcessWillLaunch(host);
  }
}

std::optional<GURL> ChromeContentBrowserClient::GetEffectiveURL(
    content::BrowserContext* browser_context,
    const GURL& url) {
  Profile* profile = Profile::FromBrowserContext(browser_context);
  if (!profile) {
    return std::nullopt;
  }

#if BUILDFLAG(ENABLE_WEBUI_NTP)
  // If the input |url| should be assigned to the Instant renderer, make its
  // effective URL distinct from other URLs on the search provider's domain.
  // This needs to happen even if |url| corresponds to an isolated origin; see
  // https://crbug.com/41339429.
  if (search::ShouldAssignURLToInstantRenderer(url, profile)) {
    return search::GetEffectiveURLForInstant(url, profile);
  }
#endif

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  if (ChromeContentBrowserClientExtensionsPart::AreExtensionsDisabledForProfile(
          profile)) {
    return std::nullopt;
  }

  return ChromeContentBrowserClientExtensionsPart::GetEffectiveURL(profile,
                                                                   url);
#else
  return std::nullopt;
#endif
}

void ChromeContentBrowserClient::OnRendererProcessLockedStateUpdated(
    content::RenderProcessHost* host,
    const GURL& site_url) {
  Profile* profile = Profile::FromBrowserContext(host->GetBrowserContext());

#if BUILDFLAG(ENABLE_WEBUI_NTP)
  // If the feature `kInstantUsesSpareRenderer` is not enabled, we continue
  // relying on the `kInstantProcess` command line switch to handle instant
  // process related logic.
  if (base::FeatureList::IsEnabled(features::kInstantUsesSpareRenderer)) {
    const bool is_instant_process =
        search::ShouldAssignURLToInstantRenderer(site_url, profile);
    if (is_instant_process) {
      // Grant commit scheme access to chrome-search for instant processes.
      // Browser-side enforcement ensures non-instant processes cannot access
      // chrome-search URLs.
      content::ChildProcessSecurityPolicy::GetInstance()->GrantCommitScheme(
          host->GetDeprecatedID(), chrome::kChromeSearchScheme);
    }
    chrome::mojom::StaticParamsPtr params = chrome::mojom::StaticParams::New();
    params->is_instant_process = is_instant_process;
    auto renderer_configuration = GetRendererConfiguration(host);
    renderer_configuration->SetConfigurationOnProcessLockUpdate(
        std::move(params));
  }
#endif

  if (RendererUpdater* service =
          RendererUpdaterFactory::GetForProfile(profile)) {
    service->OnRendererProcessLockedStateUpdated(host);
  }

  for (auto& part : extra_parts_) {
    part->OnRendererProcessLockedStateUpdated(host, site_url);
  }
}

bool ChromeContentBrowserClient::
    ShouldCompareEffectiveURLsForSiteInstanceSelection(
        content::BrowserContext* browser_context,
        content::SiteInstance* candidate_site_instance,
        bool is_outermost_main_frame,
        const GURL& candidate_url,
        const GURL& destination_url) {
  CHECK(browser_context, base::NotFatalUntil::M163);
  CHECK(candidate_site_instance, base::NotFatalUntil::M163);
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  if (ChromeContentBrowserClientExtensionsPart::AreExtensionsDisabledForProfile(
          browser_context)) {
    return true;
  }

  return ChromeContentBrowserClientExtensionsPart::
      ShouldCompareEffectiveURLsForSiteInstanceSelection(
          browser_context, candidate_site_instance, is_outermost_main_frame,
          candidate_url, destination_url);
#else
  return true;
#endif
}

bool ChromeContentBrowserClient::ShouldUseProcessPerSite(
    content::BrowserContext* browser_context,
    const content::SecurityPrincipal& security_principal) {
  Profile* profile = Profile::FromBrowserContext(browser_context);
  if (!profile) {
    return false;
  }

  // NTP should use process-per-site.  This is a performance optimization to
  // reduce process count associated with NTP tabs.
  if (search::IsNewTabSecurityPrincipal(security_principal) ||
      search::IsNewTabPageSecurityPrincipal(security_principal)) {
    return true;
  }

#if BUILDFLAG(ENABLE_WEBUI_NTP)
  if (search::ShouldUseProcessPerSiteForSecurityPrincipal(security_principal,
                                                          profile)) {
    return true;
  }
#endif

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  if (ChromeContentBrowserClientExtensionsPart::ShouldUseProcessPerSite(
          profile, security_principal)) {
    return true;
  }
#endif

  // Non-extension, non-NTP URLs should generally use process-per-site-instance
  // (rather than process-per-site).
  return false;
}

bool ChromeContentBrowserClient::
    ShouldReuseAnyExistingProcessForNewMainFrameSiteInstance(
        content::BrowserContext* browser_context,
        const GURL& site_instance_original_url) {
  return prerender_utils::
      ShouldReuseAnyExistingProcessForNewMainFrameSiteInstance(
          browser_context, site_instance_original_url);
}

bool ChromeContentBrowserClient::ShouldAllowProcessPerSiteForMultipleMainFrames(
    content::BrowserContext* browser_context) {
#if BUILDFLAG(ENABLE_DEVTOOLS_FRONTEND)
#if BUILDFLAG(CHROME_FOR_TESTING)
  static bool is_devtools_user = true;
#else
  static bool is_devtools_user =
      DetermineIfDevToolsUserForProcessPerSite() || headless::IsHeadlessMode();
#endif

  if (is_devtools_user && base::FeatureList::IsEnabled(
                              features::kProcessPerSiteSkipDevtoolsUsers)) {
    return false;
  }
#endif
  // Skip enterprise users.
  if (base::FeatureList::IsEnabled(
          features::kProcessPerSiteSkipEnterpriseUsers)) {
    Profile* profile = Profile::FromBrowserContext(browser_context);
    if (!profile) {
      return false;
    }
    auto* management_service =
        policy::ManagementServiceFactory::GetForProfile(profile);
    if (policy::ManagementServiceFactory::GetForPlatform()->IsManaged() &&
        management_service && management_service->IsManaged()) {
      return false;
    }
  }
  return true;
}

bool ChromeContentBrowserClient::ShouldUseSpareRenderProcessHost(
    content::BrowserContext* browser_context,
    const GURL& site_url,
    std::optional<SpareProcessRefusedByEmbedderReason>& refused_reason) {
  refused_reason = std::nullopt;
  Profile* profile = Profile::FromBrowserContext(browser_context);
  if (!profile) {
    refused_reason = SpareProcessRefusedByEmbedderReason::NoProfile;
    return false;
  }

  // Top Chrome WebUIs run in a dedicated shared WebUI renderer process and
  // should not consume a spare renderer intended for general web browsing.
  if (profile->IsTopChromeWebUIProfile()) {
    refused_reason = SpareProcessRefusedByEmbedderReason::TopFrameChromeWebUI;
    return false;
  }

#if BUILDFLAG(ENABLE_WEBUI_NTP)
  // Instant renderers passed by command line should not use a spare process,
  // because they require passing switches::kInstantProcess to the renderer
  // process when it launches. A spare process is launched earlier, before
  // it is known which navigation will use it, so it lacks this flag. But
  // with the feature kInstantUsesSpareRenderer enabled, the instant process
  // is passed later in ProcessLock status changed, we can pass the flag
  // to spare process.
  if (search::ShouldAssignURLToInstantRenderer(site_url, profile) &&
      !base::FeatureList::IsEnabled(features::kInstantUsesSpareRenderer)) {
    // The NTP page chrome://new-tab-page and chrome://new-tab-page-third-party
    // are using WebUI and will not use instant renderer.
    // The only usecase is chrome-search:// URLs.
    refused_reason =
        SpareProcessRefusedByEmbedderReason::InstantRendererForNewTabPage;
    return false;
  }
#endif

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  if (!ChromeContentBrowserClientExtensionsPart::
          ShouldUseSpareRenderProcessHost(profile, site_url)) {
    refused_reason = SpareProcessRefusedByEmbedderReason::ExtensionProcess;
    return false;
  }
#endif
  return true;
}

bool ChromeContentBrowserClient::CanBrowserContextUseSpareRenderProcessHost(
    content::BrowserContext* browser_context) {
  // Navigations in TopChromeWebUIProfile never use a spare, since
  // ShouldUseSpareRenderProcessHost() refuses it for that profile. Warming up
  // a spare for it would replace the spare of the profile that the user
  // browses with.
  Profile* profile = Profile::FromBrowserContext(browser_context);
  return !profile || !profile->IsTopChromeWebUIProfile();
}

bool ChromeContentBrowserClient::DoesSiteRequireDedicatedProcess(
    content::BrowserContext* browser_context,
    const GURL& effective_site_url) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  if (ChromeContentBrowserClientExtensionsPart::DoesSiteRequireDedicatedProcess(
          browser_context, effective_site_url)) {
    return true;
  }
#endif
  return false;
}

bool ChromeContentBrowserClient::
    ShouldAllowCrossProcessSandboxedFrameForPrecursor(
        content::BrowserContext* browser_context,
        const GURL& precursor,
        const GURL& url) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  if (!ChromeContentBrowserClientExtensionsPart::
          ShouldAllowCrossProcessSandboxedFrameForPrecursor(browser_context,
                                                            precursor, url)) {
    return false;
  }
#endif
  return true;
}

bool ChromeContentBrowserClient::DoesWebUIUrlRequireProcessLock(
    const GURL& url) {
  // Note: This method can be called from multiple threads. It is not safe to
  // assume it runs only on the UI thread.

  // We only allow the most visited tiles on third-party NTPs to not require a
  // process lock. Everything else, including the actual third-party NTP which
  // embeds those tiles, should be locked.  This allows most visited tiles to
  // stay in their parent (i.e., third-party NTP's) process.
  if (url.SchemeIs(chrome::kChromeSearchScheme) &&
      url.host() == chrome::kChromeSearchMostVisitedHost) {
    return false;
  }

  // All other WebUIs must be locked to origin.
  return true;
}

bool ChromeContentBrowserClient::ShouldTreatAsFirstPartyWhenTopLevel(
    const url::Origin& top_frame_origin,
    bool is_embedded_origin_secure) {
  // This is needed to bypass the normal SameSite rules for any chrome:// page
  // embedding a secure origin, regardless of the registrable domains of any
  // intervening frames. For example, this is needed for browser UI to interact
  // with SameSite cookies on accounts.google.com, which is used for displaying
  // a list of available accounts on the NTP (chrome://new-tab-page), etc.
  if (is_embedded_origin_secure &&
      top_frame_origin.scheme() == content::kChromeUIScheme) {
    return true;
  }
  // TODO(crbug.com/483614998): Granting Lens side panel is a temporary
  // exception to use SameSite cookies while it migrates to a <webview>
  // approach. This should not be done for other untrusted WebUI.
#if !BUILDFLAG(IS_ANDROID)
  if (is_embedded_origin_secure &&
      top_frame_origin == url::Origin::Create(GURL(
                              chrome::kChromeUILensUntrustedSidePanelURL))) {
    return true;
  }
#endif

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  return top_frame_origin.scheme() == extensions::kExtensionScheme;
#else
  return false;
#endif
}

bool ChromeContentBrowserClient::
    ShouldIgnoreSameSiteCookieRestrictionsWhenTopLevel(
        const url::Origin& top_frame_origin,
        const GURL& current_url_chain_entry) {
  if (!current_url_chain_entry.SchemeIsCryptographic()) {
    return false;
  }

  if (top_frame_origin.scheme() == content::kChromeUIScheme) {
    return true;
  }

#if !BUILDFLAG(IS_ANDROID)
  // TODO(crbug.com/483614998): Granting Lens side panel is a temporary
  // exception to use SameSite cookies while it migrates to a <webview>
  // approach. This should not be done for other untrusted WebUI.
  if (top_frame_origin == url::Origin::Create(GURL(
                              chrome::kChromeUILensUntrustedSidePanelURL)) &&
      net::SchemefulSite::IsSameSite(current_url_chain_entry,
                                     GURL("https://google.com"))) {
    return true;
  }
#endif

  return false;
}

// TODO(crbug.com/40694933): This is based on SubframeTask::GetTitle()
// implementation. Find a general solution to avoid code duplication.
std::string ChromeContentBrowserClient::GetSiteDisplayNameForCdmProcess(
    content::BrowserContext* browser_context,
    const GURL& site_url) {
  // By default, use the |site_url| spec as the display name.
  std::string name = site_url.spec();

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  // If |site_url| wraps a chrome extension ID, we can display the extension
  // name instead, which is more human-readable.
  if (site_url.SchemeIs(extensions::kExtensionScheme)) {
    const extensions::Extension* extension =
        extensions::ExtensionRegistry::Get(browser_context)
            ->enabled_extensions()
            .GetExtensionOrAppByURL(site_url);
    if (extension) {
      name = extension->name();
    }
  }
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

  return name;
}

void ChromeContentBrowserClient::OverrideURLLoaderFactoryParams(
    content::BrowserContext* browser_context,
    const url::Origin& origin,
    bool is_for_isolated_world,
    bool is_for_service_worker,
    network::mojom::URLLoaderFactoryParams* factory_params) {
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  if (ChromeContentBrowserClientExtensionsPart::AreExtensionsDisabledForProfile(
          browser_context)) {
    return;
  }

  ChromeContentBrowserClientExtensionsPart::OverrideURLLoaderFactoryParams(
      browser_context, origin, is_for_isolated_world, is_for_service_worker,
      factory_params);
#endif
}

// These are treated as WebUI schemes but do not get WebUI bindings. Also,
// view-source is allowed for these schemes.
void ChromeContentBrowserClient::GetAdditionalWebUISchemes(
    std::vector<std::string>* additional_schemes) {
  additional_schemes->emplace_back(chrome::kChromeSearchScheme);
  additional_schemes->emplace_back(web_distiller::kWebDistillerScheme);
  additional_schemes->emplace_back(content::kChromeDevToolsScheme);
}

bool ChromeContentBrowserClient::IsInternalScheme(const GURL& url) {
  if (!url.is_valid()) {
    return false;
  }
  return url.SchemeIs(chrome::kChromeNativeScheme);
}

void ChromeContentBrowserClient::GetAdditionalViewSourceSchemes(
    std::vector<std::string>* additional_schemes) {
  GetAdditionalWebUISchemes(additional_schemes);

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  additional_schemes->push_back(extensions::kExtensionScheme);
#endif
}

network::mojom::IPAddressSpace
ChromeContentBrowserClient::DetermineAddressSpaceFromURL(const GURL& url) {
  if (url.SchemeIs(chrome::kChromeSearchScheme)) {
    return network::mojom::IPAddressSpace::kLoopback;
  }
  if (url.SchemeIs(web_distiller::kWebDistillerScheme)) {
    return network::mojom::IPAddressSpace::kPublic;
  }
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  if (url.SchemeIs(extensions::kExtensionScheme)) {
    return network::mojom::IPAddressSpace::kLoopback;
  }
#endif

  return network::mojom::IPAddressSpace::kUnknown;
}

void ChromeContentBrowserClient::LogWebUIUsage(const GURL& web_ui_url,
                                               content::WebUI* web_ui) {
  webui::LogWebUIUsage(web_ui_url, web_ui);
}

bool ChromeContentBrowserClient::IsWebUIAllowedToMakeNetworkRequests(
    const url::Origin& origin) {
  return ChromeWebUIControllerFactory::IsWebUIAllowedToMakeNetworkRequests(
      origin);
}

bool ChromeContentBrowserClient::ShouldAllowMojoJsBindingsForFrame(
    content::RenderFrameHost& render_frame_host) {
  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(&render_frame_host);
  if (web_contents && glic::IsGlicGuest(web_contents) &&
      !render_frame_host.GetParentOrOuterDocument()) {
    return true;
  }
  // TODO(crbug.com/539909218): Prototype shortcut. Enabling MojoJS for any PWC
  // exposes the entire Mojo interface surface rather than only GeicApi, and the
  // committed origin is not checked against the capability allowlist here.
  // Gating on the outermost main frame is a stopgap while erikchen@ designs a
  // scoped capability binding mechanism in follow-ups. We check
  // `!render_frame_host.GetParentOrOuterDocument()` rather than
  // `IsInPrimaryMainFrame()` because this predicate is consulted from
  // `ReadyToCommitNavigation` before the frame commits, where
  // lifecycle-dependent queries return false.
  if (!render_frame_host.GetParentOrOuterDocument() && web_contents) {
    // An agent's website is not trusted browser UI, so it never gets MojoJS.
    const auto* pwc = pwc::PrivilegedWebContents::FromWebContents(web_contents);
    if (pwc && pwc->component() != pwc::PrivilegedComponent::kAgent) {
      return true;
    }
  }
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  if (extensions::ExtensionId extension_id =
          extensions::util::GetExtensionIdFromFrame(&render_frame_host);
      !extension_id.empty()) {
    content::BrowserContext* browser_context =
        render_frame_host.GetBrowserContext();
    const extensions::Extension* extension =
        extensions::ExtensionRegistry::Get(browser_context)
            ->enabled_extensions()
            .GetByID(extension_id);
    if (!extension) {
      return false;
    }
    const auto* registry =
        extensions::ExtensionMojoBinderRegistryFactory::GetForBrowserContext(
            browser_context);
    return registry && registry->IsMojoJsEnabledForFrame(*extension);
  }
#endif
  return false;
}

bool ChromeContentBrowserClient::IsHandledURL(const GURL& url) {
  return ProfileIOData::IsHandledURL(url);
}

bool ChromeContentBrowserClient::HasCustomSchemeHandler(
    content::BrowserContext* browser_context,
    const std::string& scheme) {
  if (custom_handlers::ProtocolHandlerRegistry* protocol_handler_registry =
          ProtocolHandlerRegistryFactory::GetForBrowserContext(
              browser_context)) {
    return protocol_handler_registry->IsHandledProtocol(scheme);
  }

  return false;
}

bool ChromeContentBrowserClient::HasWebRequestAPIProxy(
    content::BrowserContext* browser_context) {
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  const auto* web_request_api =
      extensions::BrowserContextKeyedAPIFactory<extensions::WebRequestAPI>::Get(
          browser_context);
  if (!web_request_api) {
    return false;
  } else if (base::FeatureList::IsEnabled(
                 features::
                     kOptimizeWebRequestProxyForServiceWorkerAutoPreload)) {
    if (features::
            kOptimizeWebRequestProxyForServiceWorkerAutoPreloadAllowDeclarativeNetRequest
                .Get()) {
      return web_request_api->HasWebRequestExtension();
    }
    return web_request_api->HasWebRequestOrDeclarativeWebRequestExtension();
  } else {
    return web_request_api->MayHaveProxies();
  }
#else
  return false;
#endif
}

bool ChromeContentBrowserClient::CanCommitURL(
    content::RenderProcessHost* process_host,
    const GURL& url) {
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  return ChromeContentBrowserClientExtensionsPart::CanCommitURL(process_host,
                                                                url);
#else
  return true;
#endif
}

void ChromeContentBrowserClient::OverrideNavigationParams(
    std::optional<GURL> source_process_site_url,
    ui::PageTransition* transition,
    bool* is_renderer_initiated,
    content::Referrer* referrer,
    std::optional<url::Origin>* initiator_origin) {
  CHECK(transition, base::NotFatalUntil::M163);
  CHECK(is_renderer_initiated, base::NotFatalUntil::M163);
  CHECK(referrer, base::NotFatalUntil::M163);
  // IsNTPURL only looks at the origin of the parameter, so it is safe to use
  // the effective site URL for the source process.
  if (source_process_site_url &&
      search::IsNTPURL(source_process_site_url.value()) &&
      ui::PageTransitionCoreTypeIs(*transition, ui::PAGE_TRANSITION_LINK)) {
    // Use AUTO_BOOKMARK for clicks on tiles of the new tab page,
    // consistent with native implementations like Android's.
    *transition = ui::PAGE_TRANSITION_AUTO_BOOKMARK;
  }
}

void ChromeContentBrowserClient::CrossProcessSubframeRenderProcessGone(
    content::RenderFrameHost* render_frame_host) {
  if (auto frame_node = performance_manager::PerformanceManager::
          GetFrameNodeForRenderFrameHost(render_frame_host)) {
    frame_node->CrossProcessSubframeRenderProcessGone();
  }
}

bool ChromeContentBrowserClient::ShouldStayInParentProcessForNTP(
    const GURL& url,
    const GURL& parent_site_url) {
  // Allow most visited iframes to stay in the parent process but only if that
  // process is for NTP.
  //
  // TODO(alexmos): Consider further tightening this exception to just the
  // third-party remote NTP in the parent, rather than any NTP.
  //
  // TODO(crbug.com/40447789): place those iframes into OOPIFs and remove this
  // exception. Relaxing site isolation like this is a bad idea and should be
  // avoided.
  //
  // TODO(crbug.com/41261582): clean up the logic for detecting NTP.
  return url.SchemeIs(chrome::kChromeSearchScheme) &&
         url.host() == chrome::kChromeSearchMostVisitedHost &&
         search::IsNTPURL(parent_site_url);
}

bool ChromeContentBrowserClient::IsSuitableHost(
    content::RenderProcessHost* process_host,
    const content::SecurityPrincipal& security_principal) {
  Profile* profile =
      Profile::FromBrowserContext(process_host->GetBrowserContext());
  // This may be nullptr during tests. In that case, just assume any site can
  // share any host.
  if (!profile) {
    return true;
  }

#if BUILDFLAG(ENABLE_WEBUI_NTP)
  // Instant URLs should only be in the instant process and instant process
  // should only have Instant URLs.
  InstantService* instant_service =
      InstantServiceFactory::GetForProfile(profile);
  if (instant_service) {
    bool is_instant_process =
        instant_service->IsInstantProcess(process_host->GetDeprecatedID());
    bool should_be_in_instant_process =
        search::ShouldAssignSecurityPrincipalToInstantRenderer(
            security_principal, profile);
    if (is_instant_process) {
      return should_be_in_instant_process;
    }
    if (should_be_in_instant_process) {
      // If the host is a spare process that was used for instant URLs,
      // `IsInstantProcess` is false as `InstantService::AddInstantProcess`
      // hasn't been called yet. In this case, it's safe to allow the site
      // to be in the spare process.
      bool is_spare_taken =
          (base::FeatureList::IsEnabled(features::kInstantUsesSpareRenderer) &&
           process_host->HostHasNotBeenUsed());
      return is_instant_process || is_spare_taken;
    }
  }
#endif

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  return ChromeContentBrowserClientExtensionsPart::IsSuitableHost(
      profile, process_host, security_principal);
#else
  return true;
#endif
}

bool ChromeContentBrowserClient::MayReuseHost(
    content::RenderProcessHost* process_host) {
  // If there is currently a no-state prefetcher in progress for the host
  // provided, it may not be shared. We require prefetchers to be by themselves
  // in a separate process so that we can monitor their resource usage.
  prerender::NoStatePrefetchManager* no_state_prefetch_manager =
      prerender::NoStatePrefetchManagerFactory::GetForBrowserContext(
          process_host->GetBrowserContext());
  if (no_state_prefetch_manager &&
      !no_state_prefetch_manager->MayReuseProcessHost(process_host)) {
    return false;
  }

  return true;
}

size_t ChromeContentBrowserClient::GetProcessCountToIgnoreForLimit() {
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  return ChromeContentBrowserClientExtensionsPart::
      GetProcessCountToIgnoreForLimit();
#else
  return 0;
#endif
}

bool ChromeContentBrowserClient::
    SupportsBaselinePermissionsPolicyForIsolatedApp() {
  return true;
}

std::vector<blink::mojom::IsolatedAppPermissionPolicyEntryPtr>
ChromeContentBrowserClient::GetBaselinePermissionsPolicyForIsolatedApp(
    content::BrowserContext* browser_context,
    const url::Origin& app_origin) {
#if !BUILDFLAG(IS_ANDROID)
  return ChromeContentBrowserClientIsolatedWebAppsPart::
      GetBaselinePermissionsPolicyForIsolatedWebApp(browser_context,
                                                    app_origin);
#else
  return {};
#endif
}

void ChromeContentBrowserClient::EnsureRequiredHeadersForIsolatedApp(
    content::BrowserContext* browser_context,
    const GURL& url,
    network::mojom::URLResponseHead* response_head,
    const std::optional<content::FrameTreeNodeId>& frame_tree_node) {
#if !BUILDFLAG(IS_ANDROID)
  ChromeContentBrowserClientIsolatedWebAppsPart::
      EnsureRequiredHeadersForIsolatedApp(browser_context, url, response_head,
                                          frame_tree_node);
#endif
}

bool ChromeContentBrowserClient::ShouldEmbeddedFramesTryToReuseExistingProcess(
    content::RenderFrameHost* outermost_main_frame) {
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  return ChromeContentBrowserClientExtensionsPart::
      ShouldEmbeddedFramesTryToReuseExistingProcess(outermost_main_frame);
#else
  return true;
#endif
}

namespace {

class NTPUserData : public base::SupportsUserData::Data {
 public:
  NTPUserData() = default;
  ~NTPUserData() override = default;
};

}  // namespace

void ChromeContentBrowserClient::SiteInstanceGotProcessAndSite(
    SiteInstance* site_instance) {
  CHECK(site_instance->HasProcess());

  Profile* profile =
      Profile::FromBrowserContext(site_instance->GetBrowserContext());
  if (!profile) {
    return;
  }

  if (search::IsNTPSecurityPrincipal(site_instance->GetSecurityPrincipal())) {
    site_instance->GetProcess()->SetUserData(search::kIsNTPProcessKey,
                                             std::make_unique<NTPUserData>());
  }

#if BUILDFLAG(ENABLE_WEBUI_NTP)
  // Remember the ID of the Instant process to signal the renderer process
  // on startup in |AppendExtraCommandLineSwitches| below.
  if (search::ShouldAssignSecurityPrincipalToInstantRenderer(
          site_instance->GetSecurityPrincipal(), profile)) {
    InstantService* instant_service =
        InstantServiceFactory::GetForProfile(profile);
    if (instant_service) {
      instant_service->AddInstantProcess(site_instance->GetProcess());
    }
  }
#endif

  for (auto& part : extra_parts_) {
    part->SiteInstanceGotProcessAndSite(site_instance);
  }
}

bool ChromeContentBrowserClient::ShouldSwapBrowsingInstancesForNavigation(
    SiteInstance* site_instance,
    const GURL& current_effective_url,
    const GURL& destination_effective_url) {
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  return ChromeContentBrowserClientExtensionsPart::
      ShouldSwapBrowsingInstancesForNavigation(
          site_instance, current_effective_url, destination_effective_url);
#else
  return false;
#endif
}

std::vector<url::Origin>
ChromeContentBrowserClient::GetOriginsRequiringDedicatedProcess() {
  std::vector<url::Origin> isolated_origin_list;

  if (DoesGaiaOriginRequireDedicatedProcess()) {
    isolated_origin_list.push_back(GaiaUrls::GetInstance()->gaia_origin());
  }

#if !BUILDFLAG(IS_ANDROID)
  std::ranges::move(
      password_manager::GetRemoteActorOriginsRequiringDedicatedProcess(),
      std::back_inserter(isolated_origin_list));
#endif

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  auto origins_from_extensions = ChromeContentBrowserClientExtensionsPart::
      GetOriginsRequiringDedicatedProcess();
  std::move(std::begin(origins_from_extensions),
            std::end(origins_from_extensions),
            std::back_inserter(isolated_origin_list));
#endif

  // Include additional origins preloaded with specific browser configurations,
  // if any.  For example, this is used on Google Chrome for Android to preload
  // a list of important sites to isolate.
  auto built_in_origins =
      site_isolation::GetBrowserSpecificBuiltInIsolatedOrigins();
  std::move(std::begin(built_in_origins), std::end(built_in_origins),
            std::back_inserter(isolated_origin_list));

  return isolated_origin_list;
}

void ChromeContentBrowserClient::WillComputeSiteForNavigation(
    content::BrowserContext* browser_context,
    const GURL& url) {
  const bool isolate_js_opt = site_isolation::SiteIsolationPolicy::
      IsOriginIsolationForJsOptExceptionsEnabled(browser_context);
  const bool isolate_jitless = site_isolation::SiteIsolationPolicy::
      IsOriginIsolationForJitlessExceptionsEnabled(browser_context);

  if (!isolate_js_opt && !isolate_jitless) {
    return;
  }

  // Only process HTTP(S) URLs. Special URLs like data:, about:blank and others
  // can't really be isolated by the process model on their own.
  if (!url.SchemeIsHTTPOrHTTPS()) {
    return;
  }

  Profile* profile = Profile::FromBrowserContext(browser_context);
  auto* map = HostContentSettingsMapFactory::GetForProfile(profile);
  if (!map) {
    return;
  }

  auto has_setting_exception = [map, &url](ContentSettingsType type) {
    return map->GetDefaultContentSetting(type, nullptr) !=
           map->GetContentSetting(url, url, type);
  };

  // If the JS optimizer or JIT policy for this `url`'s origin differs from the
  // default policy, then the url needs to be put into its own process
  // (otherwise it will have the default setting applied). This lets policy
  // rules be applied to URLs on clients that have partial site isolation (like
  // Android). This also improves policy rules handling on clients where
  // subdomains of a site are not isolated. For example, if a.com has site
  // isolation, but sub.a.com needs a different rule (More information at:
  // crbug.com/377733397). Note that this will cause explicit opt-outs using the
  // Origin-Agent-Cluster header to be ignored. Note that it is safe to do this
  // multiple times for the same origin because AddFutureIsolatedOrigins should
  // drop requests to isolate an origin that is already isolated. Also note
  // that the isolation only takes effect in BrowsingInstances created after
  // this call, so it does not apply to the navigation that triggers it, nor
  // to any other existing BrowsingInstances; those keep sharing a process with
  // the origin's site until a new BrowsingInstance is created.
  if ((isolate_js_opt &&
       has_setting_exception(ContentSettingsType::JAVASCRIPT_OPTIMIZER)) ||
      (isolate_jitless &&
       has_setting_exception(ContentSettingsType::JAVASCRIPT_JIT))) {
    url::Origin origin = url::Origin::Create(url);
    content::ChildProcessSecurityPolicy* policy =
        content::ChildProcessSecurityPolicy::GetInstance();
    // The user added a content setting rule and then navigated, so specify the
    // isolation source as USER_TRIGGERED. This choice doesn't matter much
    // because the origin isolation is only for this session.
    // TODO(crbug.com/410544327): We may create a more specific source in the
    // future to show more clearly on chrome://process-internals the reason for
    // isolating this origin.
    // TODO(crbug.com/417770940): Investigate to see if adding this on JS
    // optimizer rule change would work better.
    policy->AddFutureIsolatedOrigins({origin},
                                     content::ChildProcessSecurityPolicy::
                                         IsolatedOriginSource::USER_TRIGGERED,
                                     browser_context);
  }
}

bool ChromeContentBrowserClient::IsAndroidAdvancedProtectionEnabled() {
#if BUILDFLAG(IS_ANDROID)
  return safe_browsing::AdvancedProtectionStatusManagerAndroid::
      QueryIsUnderAdvancedProtection();
#else
  return false;
#endif
}

bool ChromeContentBrowserClient::ShouldEnableStrictSiteIsolation() {
  if (base::FeatureList::IsEnabled(features::kSitePerProcess)) {
    return true;
  }

#if BUILDFLAG(IS_ANDROID)
  // Minimum memory requirements are checked in ShouldDisableSiteIsolation().
  // See crbug.com/395862563

  if (g_disable_advanced_protection_caching_for_tests) {
    return safe_browsing::AdvancedProtectionStatusManagerAndroid::
        QueryIsUnderAdvancedProtection();
  }
  // Don't change ShouldEnableStrictSiteIsolation() return value at runtime. A
  // restart is needed to update site isolation mode when the Advanced
  // Protection state changes.
  static bool g_in_os_advanced_protection_mode = safe_browsing::
      AdvancedProtectionStatusManagerAndroid::QueryIsUnderAdvancedProtection();
  return g_in_os_advanced_protection_mode;
#else
  return false;
#endif
}

std::optional<bool>
ChromeContentBrowserClient::GetOverrideValueForOriginKeyedProcesses() {
  // Users can override the enterprise policy.
  // Note: This function and
  // SiteIsolationPolicy::AreOriginKeyedProcessesEnabledByDefault() are expected
  // to be the only places features::kOriginKeyedProcessesByDefault is checked
  // outside of tests.
  if (base::FeatureList::GetInstance()->IsFeatureOverriddenFromCommandLine(
          features::kOriginKeyedProcessesByDefault.name)) {
    return base::FeatureList::IsEnabled(
        features::kOriginKeyedProcessesByDefault);
  }

#if !BUILDFLAG(IS_ANDROID)
  // Enterprise overrides take next priority.
  PrefService* local_state = g_browser_process->local_state();
  const PrefService::Preference* pref =
      local_state->FindPreference(prefs::kOriginKeyedProcessesEnabled);
  if (pref && (pref->IsManaged() || pref->IsRecommended())) {
    return pref->GetValue()->GetBool();
  }
#endif  // !BUILDFLAG(IS_ANDROID)

  return std::nullopt;
}

bool ChromeContentBrowserClient::ShouldDisableSiteIsolation(
    content::SiteIsolationMode site_isolation_mode) {
  return site_isolation::SiteIsolationPolicy::
      ShouldDisableSiteIsolationDueToMemoryThreshold(site_isolation_mode);
}

bool ChromeContentBrowserClient::ShouldDisableOriginIsolation() {
  return site_isolation::SiteIsolationPolicy::
      ShouldDisableOriginIsolationDueToMemoryThreshold();
}

std::vector<std::string>
ChromeContentBrowserClient::GetAdditionalSiteIsolationModes(
    content::BrowserContext* browser_context) {
  CHECK(browser_context);
  std::vector<std::string> modes;
  if (site_isolation::SiteIsolationPolicy::IsIsolationForPasswordSitesEnabled(
          *browser_context)) {
    modes.push_back("Password Sites");
  }
  if (site_isolation::SiteIsolationPolicy::IsIsolationForOAuthSitesEnabled(
          *browser_context)) {
    modes.push_back("Logged-in Sites");
  }
  return modes;
}

void ChromeContentBrowserClient::PersistIsolatedOrigin(
    content::BrowserContext* context,
    const url::Origin& origin,
    content::ChildProcessSecurityPolicy::IsolatedOriginSource source) {
  site_isolation::SiteIsolationPolicy::PersistIsolatedOrigin(context, origin,
                                                             source);
}

bool ChromeContentBrowserClient::ShouldUrlUseApplicationIsolationLevel(
    content::BrowserContext* browser_context,
    const GURL& url) {
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE) && !BUILDFLAG(IS_ANDROID)
  if (!content::AreIsolatedWebAppsEnabled(browser_context)) {
    return false;
  }

  // Convert |url| to an origin to resolve blob: URLs.
  auto origin = url::Origin::Create(url);
  if (IsIsolatedWebAppOrigin(origin)) {
    return true;
  }
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE) && !BUILDFLAG(IS_ANDROID)
  return false;
}

bool ChromeContentBrowserClient::ShouldUseTopChromeWebUIProcess(
    const GURL& site_url) {
  return UsesTopChromeWebUIProcess(site_url);
}

bool ChromeContentBrowserClient::IsMultiCaptureAllowed(
    content::RenderFrameHost* render_frame_host) {
#if BUILDFLAG(IS_CHROMEOS)
  return CHECK_DEREF(
             multi_capture::MultiCaptureSessionControllerFactory::
                 GetForBrowserContext(render_frame_host->GetBrowserContext()))
             .IsSessionEligibleForMultiCapture() &&
         CHECK_DEREF(
             multi_capture::MultiCaptureDataServiceFactory::
                 GetForBrowserContext(render_frame_host->GetBrowserContext()))
             .IsMultiCaptureAllowed(
                 render_frame_host->GetLastCommittedOrigin().GetURL());
#else
  return false;
#endif  // BUILDFLAG(IS_CHROMEOS)
}

bool ChromeContentBrowserClient::IsVideoCaptureAllowedWhileScreenLocked(
    const url::Origin& origin) {
#if BUILDFLAG(IS_CHROMEOS)
  return ChromeOSLoginAndLockMediaAccessHandler::IsVideoCaptureAllowedForOrigin(
      origin);
#else
  return false;
#endif
}

content::WebContents*
ChromeContentBrowserClient::GetWebContentsFromWindowIfCaptureHandleAllowed(
    gfx::NativeWindow window) {
  return ::GetWebContentsFromWindowIfCaptureHandleAllowed(window);
}

bool ChromeContentBrowserClient::IsFileAccessAllowed(
    const base::FilePath& path,
    const base::FilePath& absolute_path,
    const base::FilePath& profile_path) {
  return ChromeNetworkDelegate::IsAccessAllowed(path, absolute_path,
                                                profile_path);
}

namespace {

void MaybeAppendBlinkSettingsSwitchForFieldTrial(
    const base::CommandLine& browser_command_line,
    base::CommandLine* command_line) {
  // List of field trials that modify the blink-settings command line flag. No
  // two field trials in the list should specify the same keys, otherwise one
  // field trial may overwrite another. See Source/core/frame/Settings.in in
  // Blink for the list of valid keys.
  static const char* const kBlinkSettingsFieldTrials[] = {
      // Keys: disallowFetchForDocWrittenScriptsInMainFrame
      //       disallowFetchForDocWrittenScriptsInMainFrameOnSlowConnections
      //       disallowFetchForDocWrittenScriptsInMainFrameIfEffectively2G
      "DisallowFetchForDocWrittenScriptsInMainFrame",
  };

  std::vector<std::string> blink_settings;
  for (const char* field_trial_name : kBlinkSettingsFieldTrials) {
    // Each blink-settings field trial should include a forcing_flag group,
    // to make sure that clients that specify the blink-settings flag on the
    // command line are excluded from the experiment groups. To make
    // sure we assign clients that specify this flag to the forcing_flag
    // group, we must call GetFieldTrialParams for each field trial first
    // (for example, before checking HasSwitch() and returning), since
    // GetFieldTrialParams has the side-effect of assigning the client to
    // a field trial group.
    std::map<std::string, std::string> params;
    if (base::GetFieldTrialParams(field_trial_name, &params)) {
      for (const auto& param : params) {
        blink_settings.push_back(base::StringPrintf(
            "%s=%s", param.first.c_str(), param.second.c_str()));
      }
    }
  }

  if (blink_settings.empty()) {
    return;
  }

  if (browser_command_line.HasSwitch(blink::switches::kBlinkSettings) ||
      command_line->HasSwitch(blink::switches::kBlinkSettings)) {
    // The field trials should be configured to force users that specify the
    // blink-settings flag into a group with no params, and we return
    // above if no params were specified, so it's an error if we reach
    // this point.
    LOG(WARNING) << "Received field trial params, "
                    "but blink-settings switch already specified.";
    return;
  }

  command_line->AppendSwitchASCII(blink::switches::kBlinkSettings,
                                  base::JoinString(blink_settings, ","));
}

void AppendExtraCommandLineSwitchesFromPrefs(base::CommandLine* command_line,
                                             PrefService* prefs) {
  PrefService* local_state = g_browser_process->local_state();
  // Currently this pref is only registered if applied via a policy.
  if (prefs->HasPrefPath(prefs::kDisable3DAPIs) &&
      prefs->GetBoolean(prefs::kDisable3DAPIs)) {
    // Turn this policy into a command line switch.
    command_line->AppendSwitch(switches::kDisable3DAPIs);
  }

  if (prefs->GetBoolean(prefs::kPrintPreviewDisabled)) {
    command_line->AppendSwitch(switches::kDisablePrintPreview);
  }

  if (prefs->GetBoolean(prefs::kDataUrlInSvgUseEnabled)) {
    command_line->AppendSwitch(blink::switches::kDataUrlInSvgUseEnabled);
  }

  for (const auto& entry :
       blink::features::GetEnterprisePolicyFeatureEntries()) {
    if (const PrefService::Preference* pref =
            prefs->FindPreference(entry.pref_name);
        pref && pref->IsManaged()) {
      command_line->AppendSwitchASCII(
          entry.switch_name,
          prefs->GetBoolean(entry.pref_name) ? "true" : "false");
    }
  }

  if (prefs
          ->FindPreference(policy::policy_prefs::
                               kRestrictBackgroundFetchFromServiceWorkerEnabled)
          ->IsManaged()) {
    command_line->AppendSwitchASCII(
        blink::switches::kRestrictBackgroundFetchFromServiceWorker,
        prefs->GetBoolean(policy::policy_prefs::
                              kRestrictBackgroundFetchFromServiceWorkerEnabled)
            ? "true"
            : "false");
  }

  if (!prefs->GetBoolean(prefs::kPartitionedBlobUrlUsage)) {
    command_line->AppendSwitch(blink::switches::kDisableBlobUrlPartitioning);
  }

  if (prefs->GetBoolean(
          policy::policy_prefs::kCSSCustomStateDeprecatedSyntaxEnabled)) {
    command_line->AppendSwitch(
        blink::switches::kCSSCustomStateDeprecatedSyntaxEnabled);
  }

  if (prefs->GetBoolean(
          policy::policy_prefs::kForcePermissionPolicyUnloadDefaultEnabled)) {
    command_line->AppendSwitch(
        network::switches::kForcePermissionPolicyUnloadDefaultEnabled);
  }

  if (local_state->GetBoolean(
          policy::policy_prefs::
              kLocalNetworkAccessPermissionsPolicyDefaultEnabled)) {
    command_line->AppendSwitch(
        network::switches::kLocalNetworkAccessPermissionsPolicyDefaultEnabled);
  }

  if (!prefs->GetBoolean(
          policy::policy_prefs::kBackForwardCacheForWebSocketsAllowed)) {
    command_line->AppendSwitch(
        blink::switches::kDisableBackForwardCacheForWebSockets);
  }

#if !BUILDFLAG(IS_ANDROID)
  // Enable SharedArrayBuffer on desktop if allowed by Enterprise Policy.
  // TODO(crbug.com/40155376) Remove when migration to COOP+COEP is
  // complete.
  if (prefs->GetBoolean(prefs::kSharedArrayBufferUnrestrictedAccessAllowed)) {
    command_line->AppendSwitch(
        switches::kSharedArrayBufferUnrestrictedAccessAllowed);
  }
#endif
  if (!prefs->GetBoolean(prefs::kSandboxExternalProtocolBlocked)) {
    command_line->AppendSwitch(kDisableSandboxExternalProtocolSwitch);
  }

  if (prefs->HasPrefPath(prefs::kAllowDinosaurEasterEgg) &&
      !prefs->GetBoolean(prefs::kAllowDinosaurEasterEgg)) {
    command_line->AppendSwitch(error_page::switches::kDisableDinosaurEasterEgg);
  }

  MaybeAppendSecureOriginsAllowlistSwitch(command_line);

  if (prefs->HasPrefPath(prefs::kScrollToTextFragmentEnabled) &&
      !prefs->GetBoolean(prefs::kScrollToTextFragmentEnabled)) {
    command_line->AppendSwitch(switches::kDisableScrollToTextFragment);
  }

  if (!prefs->GetList(enterprise_reporting::kCloudLegacyTechReportAllowlist)
           .empty()) {
    command_line->AppendSwitch(blink::switches::kLegacyTechReportPolicyEnabled);
  }

  // The IntensiveWakeUpThrottling feature is typically managed via a
  // base::Feature, but it has a managed policy override. The override is
  // communicated to blink via a custom command-line flag. See
  // PageSchedulerImpl for the other half of related logic.
  const PrefService::Preference* pref = local_state->FindPreference(
      policy::policy_prefs::kIntensiveWakeUpThrottlingEnabled);
  if (pref && pref->IsManaged()) {
    command_line->AppendSwitchASCII(
        blink::switches::kIntensiveWakeUpThrottlingPolicy,
        pref->GetValue()->GetBool()
            ? blink::switches::kIntensiveWakeUpThrottlingPolicy_ForceEnable
            : blink::switches::kIntensiveWakeUpThrottlingPolicy_ForceDisable);
  }

#if BUILDFLAG(IS_ANDROID)
  // Communicating to content/ for BackForwardCache.
  if (prefs->HasPrefPath(policy::policy_prefs::kBackForwardCacheEnabled) &&
      !prefs->GetBoolean(policy::policy_prefs::kBackForwardCacheEnabled)) {
    command_line->AppendSwitch(switches::kDisableBackForwardCache);
  }
#endif  // BUILDFLAG(IS_ANDROID)

#if !BUILDFLAG(IS_ANDROID)
  // Make the WebAuthenticationRemoteProxiedRequestsAllowed policy enable
  // the experimental WebAuthenticationRemoteDesktopSupport Blink runtime
  // feature.
  if (prefs->GetBoolean(webauthn::pref_names::kRemoteProxiedRequestsAllowed)) {
    command_line->AppendSwitch(switches::kWebAuthRemoteDesktopSupport);
  }
#endif
  // Make the WebAuthenticationRemoteDesktopAllowedOrigins policy enable the
  // experimental WebAuthenticationRemoteDesktopSupport Blink runtime
  // feature.
  if (!prefs->GetList(webauthn::pref_names::kRemoteDesktopAllowedOrigins)
           .empty()) {
    command_line->AppendSwitch(switches::kWebAuthRemoteDesktopSupport);
  }
}

}  // namespace

void ChromeContentBrowserClient::AppendExtraCommandLineSwitches(
    base::CommandLine* command_line,
    int child_process_id) {
  crash_keys::AppendStringAnnotationsCommandLineSwitch(command_line);
#if BUILDFLAG(IS_MAC)
  std::unique_ptr<metrics::ClientInfo> client_info =
      GoogleUpdateSettings::LoadMetricsClientInfo();
  if (client_info) {
    command_line->AppendSwitchASCII(switches::kMetricsClientID,
                                    client_info->client_id);
  }
#elif BUILDFLAG(IS_POSIX)
  if (!base::CommandLine::ForCurrentProcess()->HasSwitch(
          switches::kDisableCrashpadForTesting)) {
#if !BUILDFLAG(IS_ANDROID)
    pid_t pid;
    if (crash_reporter::GetHandlerSocket(nullptr, &pid)) {
      command_line->AppendSwitchASCII(
          crash_reporter::switches::kCrashpadHandlerPid,
          base::NumberToString(pid));
    }
#endif
    std::string switch_value;
    std::unique_ptr<metrics::ClientInfo> client_info =
        GoogleUpdateSettings::LoadMetricsClientInfo();
    if (client_info) {
      switch_value = client_info->client_id;
    }
    switch_value.push_back(',');
    switch_value.append(
        chrome::GetChannelName(chrome::WithExtendedStable(true)));
    command_line->AppendSwitchASCII(switches::kEnableCrashReporter,
                                    switch_value);
  }
#endif

  if (logging::DialogsAreSuppressed()) {
    command_line->AppendSwitch(switches::kNoErrorDialogs);
  }

  std::string process_type =
      command_line->GetSwitchValueASCII(switches::kProcessType);
  const base::CommandLine& browser_command_line =
      *base::CommandLine::ForCurrentProcess();

  static const char* const kCommonSwitchNames[] = {
      embedder_support::kUserAgent,
      switches::kDisableCrashpadForTesting,
      switches::kUserDataDir,  // Make logs go to the right file.
  };
  command_line->CopySwitchesFrom(browser_command_line, kCommonSwitchNames);

  static const char* const kDinosaurEasterEggSwitches[] = {
      error_page::switches::kDisableDinosaurEasterEgg,
      error_page::switches::kEnableDinosaurEasterEggAltGameImages,
  };
  command_line->CopySwitchesFrom(browser_command_line,
                                 kDinosaurEasterEggSwitches);

#if BUILDFLAG(IS_CHROMEOS)
  // On Chrome OS need to pass primary user homedir (in multi-profiles session).
  base::FilePath homedir;
  base::PathService::Get(base::DIR_HOME, &homedir);
  command_line->AppendSwitchASCII(ash::switches::kHomedir, homedir.value());
#endif

  if (process_type == switches::kRendererProcess) {
    content::RenderProcessHost* process =
        content::RenderProcessHost::FromID(child_process_id);
    if (process) {
      for (auto& part : extra_parts_) {
        part->AppendExtraRendererCommandLineSwitches(command_line, *process);
      }
    }

#if BUILDFLAG(IS_CHROMEOS)
    const std::string& login_profile =
        browser_command_line.GetSwitchValueASCII(ash::switches::kLoginProfile);
    if (!login_profile.empty()) {
      command_line->AppendSwitchASCII(ash::switches::kLoginProfile,
                                      login_profile);
    }
#endif

#if BUILDFLAG(IS_WIN)
    SelectAndAppendRendererModuleSwitches(*command_line, process,
                                          launched_from_main_dll_loader_);
#endif

    MaybeCopyDisableWebRtcEncryptionSwitch(command_line, browser_command_line,
                                           chrome::GetChannel());
    if (process) {
      {
        Profile* profile =
            Profile::FromBrowserContext(process->GetBrowserContext());
        // Renderers of the Top Chrome WebUI profile host WebUIs for windows of
        // all profiles, so per-profile state cannot be turned into process-wide
        // switches. Per-profile settings reach these WebUIs via WebPreferences
        // instead.
        if (!profile->IsTopChromeWebUIProfile()) {
          AppendExtraCommandLineSwitchesFromPrefs(command_line,
                                                  profile->GetPrefs());
#if BUILDFLAG(ENABLE_WEBUI_NTP)
          InstantService* instant_service =
              InstantServiceFactory::GetForProfile(profile);
          if (instant_service &&
              instant_service->IsInstantProcess(process->GetDeprecatedID()) &&
              !base::FeatureList::IsEnabled(
                  features::kInstantUsesSpareRenderer)) {
            command_line->AppendSwitch(switches::kInstantProcess);
          }
#endif
        }
      }

      if (process->GetUserData(search::kIsNTPProcessKey)) {
        command_line->AppendSwitch(switches::kNtpProcess);
      }
    }

    MaybeAppendBlinkSettingsSwitchForFieldTrial(browser_command_line,
                                                command_line);

#if BUILDFLAG(IS_ANDROID)
    // If the platform is Android, force the distillability service on, unless
    // browser-side eligibility checks replace it.
    if (!base::FeatureList::IsEnabled(
            web_distiller::kReaderModeEligibilityDecider)) {
      command_line->AppendSwitch(switches::kEnableDistillabilityService);
    }
#endif

    // Please keep this in alphabetical order.
    static const char* const kSwitchNames[] = {
        autofill::switches::kIgnoreAutocompleteOffForAutofill,
        autofill::switches::kShowAutofillSignatures,
#if BUILDFLAG(IS_CHROMEOS)
        ash::switches::kShortMergeSessionTimeoutForTest,  // For tests only.
#endif
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
        extensions::switches::kAllowHTTPBackgroundPage,
        extensions::switches::kAllowLegacyExtensionManifests,
        extensions::switches::
            kAllowWebUITestInComponentExtensions,  // For tests only.
        extensions::switches::kDisableExtensionsHttpThrottling,
        extensions::switches::kEnableExperimentalExtensionApis,
        extensions::switches::kExtensionsOnChromeURLs,
        extensions::switches::kExtensionsOnExtensionURLs,
        extensions::switches::kSetExtensionThrottleTestParams,  // For tests
                                                                // only.
        extensions::switches::kAllowlistedExtensionID,
        extensions::switches::kExtensionTestApiOnWebPages,  // For tests only.
        extensions::switches::
            kExtensionTestApiStandardizedBehavior,  // For tests only.
        extensions::switches::kAppsGalleryURL,
#endif
        switches::kAllowInsecureLocalhost,
        switches::kDisableJavaScriptHarmonyShipping,
        variations::switches::kEnableBenchmarkingApi,
        switches::kEnableBenchmarking,
        switches::kEnableDistillabilityService,
        switches::kEnableNetBenchmarking,
        switches::kExtensionAiDataCollection,
        switches::kExtensionDriverApi,
        switches::kExtensionExperimentalActor,
#if BUILDFLAG(IS_CHROMEOS)
        chromeos::switches::
            kTelemetryExtensionPwaOriginOverrideForTesting,  // For tests only.
        switches::kForceAppMode,
#endif
        switches::kForceUIDirection,
        switches::kIgnoreGooglePortNumbers,
        switches::kJavaScriptHarmony,
        switches::kEnableExperimentalWebAssemblyFeatures,
        embedder_support::kOriginTrialDisabledFeatures,
        embedder_support::kOriginTrialPublicKey,
        switches::kDistillerHeuristics,
        sync_tab_context::kTabContextAllowedOriginSwitch,
        translate::switches::kTranslateSecurityOrigin,
    };

    command_line->CopySwitchesFrom(browser_command_line, kSwitchNames);
  } else if (process_type == switches::kUtilityProcess) {
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
    static const char* const kSwitchNames[] = {
        extensions::switches::kAllowHTTPBackgroundPage,
        extensions::switches::kEnableExperimentalExtensionApis,
        extensions::switches::kExtensionsOnChromeURLs,
        extensions::switches::kAllowlistedExtensionID,
        switches::kExtensionAiDataCollection,
        switches::kExtensionDriverApi,
    };

    command_line->CopySwitchesFrom(browser_command_line, kSwitchNames);
#endif
    MaybeAppendSecureOriginsAllowlistSwitch(command_line);
  } else if (process_type == switches::kZygoteProcess) {
#if BUILDFLAG(IS_CHROMEOS)
    // This is called before feature flags are parsed, so pass them in their raw
    // form.
    static const char* const kMoreCrOSSwitchNames[] = {
        chromeos::switches::kFeatureFlags};
    command_line->CopySwitchesFrom(browser_command_line, kMoreCrOSSwitchNames);
#endif
  } else if (process_type == switches::kGpuProcess) {
    // If --ignore-gpu-blocklist is passed in, don't send in crash reports
    // because GPU is expected to be unreliable.
    if (browser_command_line.HasSwitch(switches::kIgnoreGpuBlocklist) &&
        !command_line->HasSwitch(switches::kDisableBreakpad)) {
      command_line->AppendSwitch(switches::kDisableBreakpad);
    }
  }

#if BUILDFLAG(IS_CHROMEOS)
  if (ChromeCrashReporterClient::ShouldPassCrashLoopBefore(process_type)) {
    static const char* const kSwitchNames[] = {
        crash_reporter::switches::kCrashLoopBefore,
    };
    command_line->CopySwitchesFrom(browser_command_line, kSwitchNames);
  }
#endif

#if BUILDFLAG(IS_WIN)
#if BUILDFLAG(ENABLE_SEPARATE_RENDERER_BINARY)
  const bool suppress_child_preread_during_startup =
      process_type == switches::kRendererProcess &&
      command_line->HasSwitch(switches::kSeparateRendererBinary) &&
      IsInSeparateRendererPrereadArm();
#else
  constexpr bool suppress_child_preread_during_startup = false;
#endif
  if (!performance_manager::ShouldPreReadDllInChild(
          suppress_child_preread_during_startup)) {
    command_line->AppendSwitch(switches::kNoPreReadMainDll);
  }
#endif

  ThreadProfilerConfiguration::Get()->AppendCommandLineSwitchForChildProcess(
      command_line);

  if (process_type != switches::kZygoteProcess) {
    // The switch value depends on the "HeapProfilerCentralControl" feature, and
    // the zygote starts before the FeatureList is available.
    if (const auto* heap_profiler_controller =
            heap_profiling::HeapProfilerController::GetInstance()) {
      heap_profiler_controller->AppendCommandLineSwitchForChildProcess(
          command_line, GetProfilerProcessType(*command_line),
          child_process_id);
    }

    // Enterprise policies may set the local state. `g_browser_process` is only
    // available for non-zygote processes.
    if (!g_browser_process->local_state()->GetBoolean(
            prefs::kDataURLWhitespacePreservationEnabled)) {
      command_line->AppendSwitch(net::kRemoveWhitespaceForDataURLs);
    }
  }

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
  // Opt into a hardened stack canary mitigation if it hasn't already been
  // force-disabled.
  if (!browser_command_line.HasSwitch(switches::kChangeStackGuardOnFork)) {
    command_line->AppendSwitchASCII(switches::kChangeStackGuardOnFork,
                                    switches::kChangeStackGuardOnForkEnabled);
  }
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
}

std::string
ChromeContentBrowserClient::GetApplicationClientGUIDForQuarantineCheck() {
  return std::string(chrome::kApplicationClientIDStringForAVScanning);
}

download::QuarantineConnectionCallback
ChromeContentBrowserClient::GetQuarantineConnectionCallback() {
  return base::BindRepeating(
      &ChromeDownloadManagerDelegate::ConnectToQuarantineService);
}

base::i18n::LanguageTag ChromeContentBrowserClient::GetApplicationLocale() {
  const std::string& locale = BrowserThread::CurrentlyOn(BrowserThread::IO)
                                  ? GetIOThreadApplicationLocale()
                                  : g_browser_process->GetApplicationLocale();
  return base::i18n::GetLanguageTagFromString(locale).value_or(
      ContentBrowserClient::GetApplicationLocale());
}

std::string ChromeContentBrowserClient::GetAcceptLangs(
    content::BrowserContext* context) {
  Profile* profile = Profile::FromBrowserContext(context);
  return profile->GetPrefs()->GetString(language::prefs::kAcceptLanguages);
}

gfx::ImageSkia ChromeContentBrowserClient::GetDefaultFavicon() {
  return favicon::GetDefaultFavicon().AsImageSkia();
}

bool ChromeContentBrowserClient::IsDataSaverEnabled(
    content::BrowserContext* browser_context) {
  if (!browser_context || browser_context->IsOffTheRecord()) {
    return false;
  }

  return data_saver::IsDataSaverEnabled();
}

bool ChromeContentBrowserClient::IsPinchToZoomAllowed(
    content::BrowserContext* context) {
#if BUILDFLAG(IS_CHROMEOS)
  if (IsRunningInAppMode()) {
    return user_prefs::UserPrefs::Get(context)->GetBoolean(
        ash::prefs::kKioskPinchToZoomAllowed);
  }
#endif
  return true;
}

void ChromeContentBrowserClient::UpdateRendererPreferencesForWorker(
    content::BrowserContext* browser_context,
    blink::RendererPreferences* out_prefs) {
  CHECK(browser_context, base::NotFatalUntil::M163);
  CHECK(out_prefs, base::NotFatalUntil::M163);
  Profile* profile = Profile::FromBrowserContext(browser_context);
  // TopChromeWebUIProfile only hosts Top Chrome WebUIs and does not have the
  // user preferences that UpdateFromSystemSettings() depends on.
  if (profile->IsTopChromeWebUIProfile()) {
    return;
  }
  renderer_preferences_util::UpdateFromSystemSettings(out_prefs, profile);
}

content::AllowServiceWorkerResult
ChromeContentBrowserClient::AllowServiceWorker(
    const GURL& scope,
    const net::SiteForCookies& site_for_cookies,
    const std::optional<url::Origin>& top_frame_origin,
    const blink::StorageKey& storage_key,
    const GURL& script_url,
    content::BrowserContext* context) {
  CHECK(context, base::NotFatalUntil::M163);
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M163);
  GURL first_party_url = top_frame_origin ? top_frame_origin->GetURL() : GURL();

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  // Check if this is an extension-related service worker, and, if so, if it's
  // allowed (this can return false if, e.g., the extension is disabled).
  // If it's not allowed, return immediately. We deliberately do *not* report
  // to the PageSpecificContentSettings, since the service worker is blocked
  // because of the extension, rather than because of the user's content
  // settings.
  if (!ChromeContentBrowserClientExtensionsPart::AllowServiceWorker(
          scope, first_party_url, script_url, context)) {
    return content::AllowServiceWorkerResult::No();
  }
#endif

  Profile* profile = Profile::FromBrowserContext(context);
  scoped_refptr<content_settings::CookieSettings> cookie_settings =
      CookieSettingsFactory::GetForProfile(profile);
  return embedder_support::AllowServiceWorker(
      scope, site_for_cookies, top_frame_origin, storage_key,
      cookie_settings.get(),
      HostContentSettingsMapFactory::GetForProfile(profile));
}

bool ChromeContentBrowserClient::MayDeleteServiceWorkerRegistration(
    const GURL& scope,
    content::BrowserContext* browser_context) {
  CHECK(browser_context, base::NotFatalUntil::M163);
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M163);

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  if (!ChromeContentBrowserClientExtensionsPart::
          MayDeleteServiceWorkerRegistration(scope, browser_context)) {
    return false;
  }
#endif

  return true;
}

bool ChromeContentBrowserClient::ShouldTryToUpdateServiceWorkerRegistration(
    const GURL& scope,
    content::BrowserContext* browser_context) {
  CHECK(browser_context, base::NotFatalUntil::M163);
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M163);

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  if (!ChromeContentBrowserClientExtensionsPart::
          ShouldTryToUpdateServiceWorkerRegistration(scope, browser_context)) {
    return false;
  }
#endif

  return true;
}

bool ChromeContentBrowserClient::AllowSharedWorker(
    const GURL& worker_url,
    const net::SiteForCookies& site_for_cookies,
    const std::optional<url::Origin>& top_frame_origin,
    const std::string& name,
    const blink::StorageKey& storage_key,
    const blink::mojom::SharedWorkerSameSiteCookies same_site_cookies,
    content::BrowserContext* context,
    int render_process_id,
    int render_frame_id) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M163);

  // Check if cookies are allowed.
  scoped_refptr<content_settings::CookieSettings> cookie_settings =
      CookieSettingsFactory::GetForProfile(
          Profile::FromBrowserContext(context));
  return embedder_support::AllowSharedWorker(
      worker_url, site_for_cookies, top_frame_origin, name, storage_key,
      same_site_cookies, render_process_id, render_frame_id,
      cookie_settings.get());
}

bool ChromeContentBrowserClient::DoesSchemeAllowCrossOriginSharedWorker(
    const std::string& scheme) {
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  // Extensions are allowed to start cross-origin shared workers.
  if (scheme == extensions::kExtensionScheme) {
    return true;
  }
#endif

  return false;
}

bool ChromeContentBrowserClient::AllowSignedExchange(
    content::BrowserContext* browser_context) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M163);
  Profile* profile = Profile::FromBrowserContext(browser_context);
  return profile->GetPrefs()->GetBoolean(prefs::kSignedHTTPExchangeEnabled);
}

bool ChromeContentBrowserClient::AllowCompressionDictionaryTransport(
    content::BrowserContext* browser_context) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M163);
  Profile* profile = Profile::FromBrowserContext(browser_context);
  return profile->GetPrefs()->GetBoolean(
      prefs::kCompressionDictionaryTransportEnabled);
}

bool ChromeContentBrowserClient::AllowServiceWorkerToControlSrcdocIframe(
    content::BrowserContext* browser_context) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M163);
  Profile* profile = Profile::FromBrowserContext(browser_context);
  return profile->GetPrefs()->GetBoolean(
      prefs::kServiceWorkerToControlSrcdocIframeEnabled);
}

bool ChromeContentBrowserClient::AllowSharedWorkerBlobURLFix(
    content::BrowserContext* browser_context) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M163);
  Profile* profile = Profile::FromBrowserContext(browser_context);
  return profile->GetPrefs()->GetBoolean(prefs::kSharedWorkerBlobURLFixEnabled);
}

bool ChromeContentBrowserClient::IsDataUrlInWebWorkerOpaqueOriginEnabled(
    content::BrowserContext* browser_context) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M163);
  Profile* profile = Profile::FromBrowserContext(browser_context);
  return profile->GetPrefs()->GetBoolean(
      prefs::kDataUrlInWebWorkerOpaqueOriginEnabled);
}

bool ChromeContentBrowserClient::AllowSharedWorkerExtendedLifetime(
    content::BrowserContext* browser_context) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M163);
  Profile* profile = Profile::FromBrowserContext(browser_context);
  return profile->GetPrefs()->GetBoolean(
      prefs::kSharedWorkerExtendedLifetimeEnabled);
}

void ChromeContentBrowserClient::RequestFilesAccess(
    const std::vector<base::FilePath>& files,
    const GURL& destination_url,
    base::OnceCallback<void(file_access::ScopedFileAccess)>
        continuation_callback) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M163);
#if BUILDFLAG(IS_CHROMEOS)
  auto* delegate = policy::DlpScopedFileAccessDelegate::Get();
  if (delegate) {
    delegate->RequestFilesAccess(files, destination_url,
                                 std::move(continuation_callback));
  } else {
    std::move(continuation_callback)
        .Run(file_access::ScopedFileAccess::Allowed());
  }
#else
  std::move(continuation_callback)
      .Run(file_access::ScopedFileAccess::Allowed());
#endif
}

void ChromeContentBrowserClient::RequestPlatformLocalNetworkPermission(
    content::WebContents& web_contents,
    base::OnceCallback<void(bool)> callback) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M163);
#if BUILDFLAG(IS_ANDROID)
  const std::vector<ContentSettingsType> types = {
      ContentSettingsType::LOCAL_NETWORK_ACCESS};

  permissions::PermissionRepromptState reprompt_state =
      permissions::ShouldRepromptUserForPermissions(&web_contents, types);
  base::UmaHistogramEnumeration(
      "Android.LocalNetworkAccess.PermissionRepromptState", reprompt_state);

  static const base::NoDestructor<std::string> histogram_name([] {
    std::string_view sdk_suffix = (base::android::android_info::sdk_int() >= 37)
                                      ? "Sdk37Plus"
                                      : "SdkPre37";
    std::string_view target_sdk_suffix =
        (base::android::apk_info::target_sdk_version() >= 37)
            ? "TargetSdk37Plus"
            : "TargetSdkPre37";
    return base::StrCat({"Android.LocalNetworkAccess.PermissionRepromptState.",
                         sdk_suffix, ".", target_sdk_suffix});
  }());
  base::UmaHistogramEnumeration(*histogram_name, reprompt_state);

  switch (reprompt_state) {
    case permissions::PermissionRepromptState::kNoNeed:
      std::move(callback).Run(/*permission_granted=*/true);
      return;

    case permissions::PermissionRepromptState::kCannotShow:
      std::move(callback).Run(/*permission_granted=*/false);
      return;

    case permissions::PermissionRepromptState::kShow:
      permissions::PermissionsRepromptControllerAndroid::CreateForWebContents(
          &web_contents);
      permissions::PermissionsRepromptControllerAndroid::FromWebContents(
          &web_contents)
          ->RepromptPermissionRequest(types,
                                      ContentSettingsType::LOCAL_NETWORK_ACCESS,
                                      std::move(callback));
      return;
  }
#else
  std::move(callback).Run(/*granted=*/false);
#endif
}

void ChromeContentBrowserClient::AllowWorkerFileSystem(
    const GURL& url,
    content::BrowserContext* browser_context,
    const std::vector<content::GlobalRenderFrameHostId>& render_frames,
    const blink::StorageKey& storage_key,
    base::OnceCallback<void(bool)> callback) {
  // An empty list is passed for render_frames here since we manually notify
  // PageSpecificContentSettings that the file system was accessed below.
  scoped_refptr<content_settings::CookieSettings> cookie_settings =
      CookieSettingsFactory::GetForProfile(
          Profile::FromBrowserContext(browser_context));
  bool allow = embedder_support::AllowWorkerFileSystem(
      url, {}, cookie_settings.get(), storage_key);
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE) && BUILDFLAG(ENABLE_GUEST_VIEW)
  GuestPermissionRequestHelper(url, render_frames, std::move(callback), allow);
#else
  FileSystemAccessed(url, render_frames, std::move(callback), allow);
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE) && BUILDFLAG(ENABLE_GUEST_VIEW)
}

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE) && BUILDFLAG(ENABLE_GUEST_VIEW)
void ChromeContentBrowserClient::GuestPermissionRequestHelper(
    const GURL& url,
    const std::vector<content::GlobalRenderFrameHostId>& render_frames,
    base::OnceCallback<void(bool)> callback,
    bool allow) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M163);
  std::map<content::ChildProcessId, int> process_map;
  bool has_web_view_guest = false;
  // Record access to file system for potential display in UI.
  for (const auto& it : render_frames) {
    if (process_map.find(it.child_id) != process_map.end()) {
      continue;
    }

    process_map.insert(std::pair<content::ChildProcessId, int>(
        it.child_id, it.frame_routing_id));

    // TODO(crbug.com/379869738) Remove GetUnsafeValue.
    if (extensions::WebViewRendererState::GetInstance()->IsGuest(
            it.child_id.GetUnsafeValue())) {
      has_web_view_guest = true;
    }
  }
  if (!has_web_view_guest) {
    FileSystemAccessed(url, render_frames, std::move(callback), allow);
    return;
  }
  CHECK_EQ(1U, process_map.size(), base::NotFatalUntil::M163);
  std::map<content::ChildProcessId, int>::const_iterator it =
      process_map.begin();

  extensions::WebViewPermissionHelper* web_view_permission_helper =
      extensions::WebViewPermissionHelper::FromRenderFrameHostId(
          content::GlobalRenderFrameHostId(it->first, it->second));
  web_view_permission_helper->RequestFileSystemPermission(
      url, allow,
      base::BindOnce(&ChromeContentBrowserClient::FileSystemAccessed,
                     weak_factory_.GetWeakPtr(), url, render_frames,
                     std::move(callback)));
}
#endif

void ChromeContentBrowserClient::FileSystemAccessed(
    const GURL& url,
    const std::vector<content::GlobalRenderFrameHostId>& render_frames,
    base::OnceCallback<void(bool)> callback,
    bool allow) {
  // Record access to file system for potential display in UI.
  for (const auto& it : render_frames) {
    auto* rfh = content::RenderFrameHost::FromID(it);
    if (!rfh) {
      continue;
    }
    content_settings::PageSpecificContentSettings::StorageAccessed(
        content_settings::mojom::ContentSettingsManager::StorageType::
            FILE_SYSTEM,
        it, rfh->GetStorageKey(), !allow);
  }
  std::move(callback).Run(allow);
}

bool ChromeContentBrowserClient::AllowWorkerIndexedDB(
    const GURL& url,
    content::BrowserContext* browser_context,
    const std::vector<content::GlobalRenderFrameHostId>& render_frames,
    const blink::StorageKey& storage_key) {
  scoped_refptr<content_settings::CookieSettings> cookie_settings =
      CookieSettingsFactory::GetForProfile(
          Profile::FromBrowserContext(browser_context));
  return embedder_support::AllowWorkerIndexedDB(
      url, render_frames, cookie_settings.get(), storage_key);
}

bool ChromeContentBrowserClient::AllowWorkerCacheStorage(
    const GURL& url,
    content::BrowserContext* browser_context,
    const std::vector<content::GlobalRenderFrameHostId>& render_frames,
    const blink::StorageKey& storage_key) {
  scoped_refptr<content_settings::CookieSettings> cookie_settings =
      CookieSettingsFactory::GetForProfile(
          Profile::FromBrowserContext(browser_context));
  return embedder_support::AllowWorkerCacheStorage(
      url, render_frames, cookie_settings.get(), storage_key);
}

bool ChromeContentBrowserClient::AllowWorkerWebLocks(
    const GURL& url,
    content::BrowserContext* browser_context,
    const std::vector<content::GlobalRenderFrameHostId>& render_frames,
    const blink::StorageKey& storage_key) {
  scoped_refptr<content_settings::CookieSettings> cookie_settings =
      CookieSettingsFactory::GetForProfile(
          Profile::FromBrowserContext(browser_context));
  return embedder_support::AllowWorkerWebLocks(url, cookie_settings.get(),
                                               storage_key);
}

bool ChromeContentBrowserClient::AllowWorkerWriteToClipboard(
    const url::Origin& origin,
    content::BrowserContext* browser_context) {
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  if (origin.scheme() != extensions::kExtensionScheme) {
    return false;
  }
  return extensions::util::HasClipboardWritePermission(origin.host(),
                                                       browser_context);
#else
  return false;
#endif
}

bool ChromeContentBrowserClient::IsPrivacySandboxReportingDestinationAttested(
    content::BrowserContext* browser_context,
    const url::Origin& destination_origin) {
  Profile* profile = Profile::FromBrowserContext(browser_context);
  auto* privacy_sandbox_settings =
      PrivacySandboxSettingsFactory::GetForProfile(profile);
  CHECK(privacy_sandbox_settings, base::NotFatalUntil::M163);

  return privacy_sandbox_settings->IsEventReportingDestinationAttested(
      destination_origin);
}

bool ChromeContentBrowserClient::IsFullCookieAccessAllowed(
    content::BrowserContext* browser_context,
    content::WebContents* web_contents,
    const GURL& url,
    const blink::StorageKey& storage_key,
    net::CookieSettingOverrides overrides) {
  Profile* profile = Profile::FromBrowserContext(browser_context);
  scoped_refptr<content_settings::CookieSettings> cookie_settings =
      CookieSettingsFactory::GetForProfile(profile);
  if (!cookie_settings) {
    return true;
  }
  return cookie_settings->IsFullCookieAccessAllowed(
      url, storage_key.ToNetSiteForCookies(),
      url::Origin::Create(storage_key.top_level_site().GetURL()), overrides,
      storage_key.ToCookiePartitionKey());
}

bool ChromeContentBrowserClient::IsPrefetchWithServiceWorkerAllowed(
    content::BrowserContext* browser_context) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M163);
  Profile* profile = Profile::FromBrowserContext(browser_context);
  return profile->GetPrefs()->GetBoolean(
      prefs::kPrefetchWithServiceWorkerEnabled);
}

bool ChromeContentBrowserClient::IsServiceWorkerAutoPreloadAllowed(
    content::BrowserContext* browser_context) {
  Profile* profile = Profile::FromBrowserContext(browser_context);
  return profile->GetPrefs()->GetBoolean(
      prefs::kServiceWorkerAutoPreloadEnabled);
}

bool ChromeContentBrowserClient::IsServiceWorkerSyntheticResponseAllowed(
    content::BrowserContext* browser_context,
    const GURL& url) {
  return chrome_service_worker::IsServiceWorkerSyntheticResponseAllowed(
      browser_context, url);
}

bool ChromeContentBrowserClient::AreThirdPartyCookiesGenerallyAllowed(
    content::BrowserContext* browser_context,
    content::WebContents* web_contents) {
  Profile* profile = Profile::FromBrowserContext(browser_context);
  scoped_refptr<content_settings::CookieSettings> cookie_settings =
      CookieSettingsFactory::GetForProfile(profile);
  // If there are no cookie settings to block third-party cookies, they will be
  // allowed by default. Cookie settings should always exist in Chrome, unless
  // navigating through the profile picker.
  if (!cookie_settings) {
    return true;
  }
  return !cookie_settings->ShouldBlockThirdPartyCookies();
}

void ChromeContentBrowserClient::PrewarmServiceWorkerRegistrationForDSE(
    content::BrowserContext* browser_context,
    content::ServiceWorkerContext& service_worker_context) {
  chrome_service_worker::PrewarmServiceWorkerRegistrationForDSE(
      browser_context, service_worker_context);
}

blink::mojom::ScriptInjectionPolicy
ChromeContentBrowserClient::GetScriptInjectionPolicy(
    content::BrowserContext* browser_context,
    const GURL& url) {
  if (!base::FeatureList::IsEnabled(blink::features::kExtensionScriptTagging)) {
    return blink::mojom::ScriptInjectionPolicy::kNone;
  }
  Profile* profile = Profile::FromBrowserContext(browser_context);
  if (!profile || profile->IsSystemProfile()) {
    return blink::mojom::ScriptInjectionPolicy::kNone;
  }
  if (prerender_utils::IsDefaultSearchEngine(profile, url)) {
    return blink::mojom::ScriptInjectionPolicy::kNavigationProtection;
  }
  return blink::mojom::ScriptInjectionPolicy::kNone;
}

bool ChromeContentBrowserClient::CanSendSCTAuditingReport(
    content::BrowserContext* browser_context) {
  return SCTReportingService::CanSendSCTAuditingReport();
}

void ChromeContentBrowserClient::OnNewSCTAuditingReportSent(
    content::BrowserContext* browser_context) {
  SCTReportingService::OnNewSCTAuditingReportSent();
}

scoped_refptr<network::SharedURLLoaderFactory>
ChromeContentBrowserClient::GetSystemSharedURLLoaderFactory() {
  CHECK(BrowserThread::CurrentlyOn(BrowserThread::UI) ||
            !BrowserThread::IsThreadInitialized(BrowserThread::UI),
        base::NotFatalUntil::M163);

  if (!SystemNetworkContextManager::GetInstance()) {
    return nullptr;
  }

  return SystemNetworkContextManager::GetInstance()
      ->GetSharedURLLoaderFactory();
}

network::mojom::NetworkContext*
ChromeContentBrowserClient::GetSystemNetworkContext() {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M163);
  CHECK(g_browser_process->system_network_context_manager(),
        base::NotFatalUntil::M163);
  return g_browser_process->system_network_context_manager()->GetContext();
}

std::string ChromeContentBrowserClient::GetGeolocationApiKey() {
#if BUILDFLAG(IS_CHROMEOS)
  return google_apis::GetCrosChromeGeoAPIKey();
#else
  return google_apis::GetAPIKey();
#endif
}

#if BUILDFLAG(OS_LEVEL_GEOLOCATION_PERMISSION_SUPPORTED)
device::GeolocationSystemPermissionManager*
ChromeContentBrowserClient::GetGeolocationSystemPermissionManager() {
  return device::GeolocationSystemPermissionManager::GetInstance();
}
#endif

#if BUILDFLAG(IS_WIN)
bool ChromeContentBrowserClient::SystemMayPromptForVideoCapture() {
  base::UmaHistogramBoolean(
      "Media.VideoCapture.Win.CameraPermissionCacheInitialized",
      system_permission_settings::HasInitializedPermissionState(
          ContentSettingsType::MEDIASTREAM_CAMERA));
  // CanPrompt() is hard-coded to false for camera permission on Windows. So we
  // check both the allowed and denied states to determine if the system may
  // prompt.
  return !system_permission_settings::IsAllowed(
             ContentSettingsType::MEDIASTREAM_CAMERA) &&
         !system_permission_settings::IsDenied(
             ContentSettingsType::MEDIASTREAM_CAMERA);
}
#endif

#if BUILDFLAG(IS_ANDROID)
bool ChromeContentBrowserClient::ShouldUseGmsCoreGeolocationProvider() {
  // Indicate that Chrome uses the GMS core location provider.
  return true;
}
#endif

content::GeneratedCodeCacheSettings
ChromeContentBrowserClient::GetGeneratedCodeCacheSettings(
    content::BrowserContext* context) {
  base::FilePath cache_path;
  chrome::GetUserCacheDirectory(context->GetPath(), &cache_path);
  // If we pass 0 for size, disk_cache will pick a default size using the
  // heuristics based on available disk size. These are implemented in
  // disk_cache::PreferredCacheSize in net/disk_cache/cache_util.cc.
  int64_t size_in_bytes = 0;
  CHECK(g_browser_process, base::NotFatalUntil::M163);
  PrefService* local_state = g_browser_process->local_state();
  if (local_state) {
    size_in_bytes = local_state->GetInteger(prefs::kDiskCacheSize);
    const base::FilePath disk_cache_dir =
        chrome_browser_net::GetDiskCacheDir(local_state);
    if (!disk_cache_dir.empty()) {
      cache_path = disk_cache_dir.Append(cache_path.BaseName());
    }
  }
  return content::GeneratedCodeCacheSettings(true, size_in_bytes, cache_path);
}

std::string ChromeContentBrowserClient::GetWebUIHostnameForCodeCacheMetrics(
    const GURL& webui_url) const {
#if !BUILDFLAG(IS_ANDROID)
  return webui::GetWebUIHostnameForCodeCacheMetrics(webui_url);
#else
  return ContentBrowserClient::GetWebUIHostnameForCodeCacheMetrics(webui_url);
#endif
}

void ChromeContentBrowserClient::AllowCertificateError(
    content::WebContents* web_contents,
    int cert_error,
    const net::SSLInfo& ssl_info,
    const GURL& request_url,
    bool is_primary_main_frame_request,
    bool strict_enforcement,
    base::OnceCallback<void(content::CertificateRequestResultType)> callback) {
  CHECK(web_contents, base::NotFatalUntil::M163);
  if (!is_primary_main_frame_request) {
    // A sub-resource has a certificate error. The user doesn't really
    // have a context for making the right decision, so block the
    // request hard, without an info bar to allow showing the insecure
    // content.
    if (!callback.is_null()) {
      std::move(callback).Run(content::CERTIFICATE_REQUEST_RESULT_TYPE_DENY);
    }
    return;
  }

  // If the tab is being no-state prefetched, cancel the prefetcher and the
  // request.
  prerender::NoStatePrefetchContents* no_state_prefetch_contents =
      prerender::ChromeNoStatePrefetchContentsDelegate::FromWebContents(
          web_contents);
  if (no_state_prefetch_contents) {
    no_state_prefetch_contents->Destroy(prerender::FINAL_STATUS_SSL_ERROR);
    if (!callback.is_null()) {
      std::move(callback).Run(content::CERTIFICATE_REQUEST_RESULT_TYPE_CANCEL);
    }
    return;
  }

  std::move(callback).Run(content::CERTIFICATE_REQUEST_RESULT_TYPE_DENY);
  return;
}

#if !BUILDFLAG(IS_ANDROID)
bool ChromeContentBrowserClient::ShouldDenyRequestOnCertificateError(
    const GURL main_page_url) {
  // Desktop Reader Mode pages should never load resources with certificate
  // errors. Desktop Reader Mode is more strict about security than Reader Mode
  // on Android: the desktop version has its own security indicator and
  // is not downgraded to a WARNING, whereas Android will show "Not secure"
  // in the omnibox (for low-end devices which show the omnibox on Reader Mode
  // pages).
  return main_page_url.SchemeIs(web_distiller::kWebDistillerScheme);
}
#endif

namespace {

bool ShouldDisableForcedColorsForWebContent(content::WebContents* contents,
                                            const PrefService& prefs,
                                            bool in_forced_colors) {
  if (!contents || !in_forced_colors) {
    return false;
  }

  const base::ListValue& forced_colors_blocklist =
      prefs.GetList(prefs::kPageColorsBlockList);

  if (forced_colors_blocklist.empty()) {
    return false;
  }

  GURL url = contents->GetLastCommittedURL();

  // Forced Colors should be disabled for the current URL if it is in the block
  // list.
  for (auto const& value : forced_colors_blocklist) {
    ContentSettingsPattern pattern =
        ContentSettingsPattern::FromString(value.GetString());

    if (pattern == ContentSettingsPattern::Wildcard() || !pattern.IsValid()) {
      continue;
    }

    if (pattern.Matches(url)) {
      return true;
    }
  }

  return false;
}

blink::mojom::PreferredContrast GetPreferredContrast(const PrefService& prefs) {
  using NC = ui::NativeTheme::PreferredContrast;
  using BC = blink::mojom::PreferredContrast;
  static constexpr auto kContrastMap =
      base::MakeFixedFlatMap<NC, BC>({{NC::kNoPreference, BC::kNoPreference},
                                      {NC::kMore, BC::kMore},
                                      {NC::kLess, BC::kLess},
                                      {NC::kCustom, BC::kCustom}});
  const NC preferred_contrast =
      PageColorsController::GetEffectivePageColors(prefs).preferred_contrast;
  return kContrastMap.at(preferred_contrast);
}

std::tuple<bool, bool> GetForcedColorsForWebContent(WebContents* web_contents,
                                                    const PrefService& prefs) {
  const auto forced_colors =
      PageColorsController::GetEffectivePageColors(prefs).forced_colors;
  const bool in_forced_colors =
      forced_colors != ui::ColorProviderKey::ForcedColors::kNone;
  const bool is_forced_colors_disabled = ShouldDisableForcedColorsForWebContent(
      web_contents, prefs, in_forced_colors);
  return {in_forced_colors && !is_forced_colors_disabled,
          is_forced_colors_disabled};
}

#if !BUILDFLAG(IS_ANDROID)
blink::mojom::PreferredColorScheme ToBlinkPreferredColorScheme(
    ui::NativeTheme::PreferredColorScheme native_theme_scheme) {
  // Web content treats "no preference" as light mode.
  return (native_theme_scheme == ui::NativeTheme::PreferredColorScheme::kDark)
             ? blink::mojom::PreferredColorScheme::kDark
             : blink::mojom::PreferredColorScheme::kLight;
}
#endif  // !BUILDFLAG(IS_ANDROID)

std::tuple<blink::mojom::PreferredColorScheme,
           blink::mojom::PreferredColorScheme>
GetPreferredColorScheme(const WebPreferences& web_prefs,
                        const content::SecurityPrincipal& security_principal,
                        WebContents* web_contents,
                        const Profile& profile) {
  blink::mojom::PreferredColorScheme preferred_color_scheme;
  blink::mojom::PreferredColorScheme preferred_root_scrollbar_color_scheme;
#if BUILDFLAG(IS_ANDROID)
  preferred_color_scheme = web_prefs.preferred_color_scheme;
  preferred_root_scrollbar_color_scheme =
      web_prefs.preferred_root_scrollbar_color_scheme;

  // WebUI pages use ColorProvider tokens (chrome://theme/colors.css), so
  // Blink's `prefers-color-scheme` and form controls must match the
  // WebContents' ColorProvider (`GetColorMode()`). Non-WebUI web pages use the
  // Activity Context's Android night mode (`IsNightModeEnabled()`) instead: in
  // Incognito tabs inside a light-mode Activity, the ColorProvider is forced
  // dark for WebUI while regular websites still see light mode.
  if (security_principal.IsWebUI()) {
    preferred_color_scheme =
        web_contents->GetColorMode() == ui::ColorProviderKey::ColorMode::kDark
            ? blink::mojom::PreferredColorScheme::kDark
            : blink::mojom::PreferredColorScheme::kLight;
    preferred_root_scrollbar_color_scheme = preferred_color_scheme;
  } else if (auto* theme_client =
                 night_mode::WebContentsThemeClient::FromWebContents(
                     web_contents)) {
    preferred_color_scheme = theme_client->IsNightModeEnabled()
                                 ? blink::mojom::PreferredColorScheme::kDark
                                 : blink::mojom::PreferredColorScheme::kLight;
    preferred_root_scrollbar_color_scheme = preferred_color_scheme;
  }
#else  // !BUILDFLAG(IS_ANDROID)
  if (profile.IsEnterpriseIsolatedModeProfile() &&
      !security_principal.IsWebUI()) {
    preferred_color_scheme = blink::mojom::PreferredColorScheme::kLight;
  } else {
    if (profile.IsIncognitoProfile() && !security_principal.IsWebUI() &&
        !security_principal.SchemeIs(content::kChromeErrorScheme)) {
      // Incognito contents follow the device color mode by default.
      // WebUI and error pages follow the incognito theme instead.
      preferred_color_scheme = ToBlinkPreferredColorScheme(
          ui::NativeTheme::GetInstanceForWeb()->preferred_color_scheme());
    } else {
      // WebUI and regular pages follow the browser theme color mode, provided
      // by the color provider.
      preferred_color_scheme = web_contents->GetColorMode() ==
                                       ui::ColorProviderKey::ColorMode::kLight
                                   ? blink::mojom::PreferredColorScheme::kLight
                                   : blink::mojom::PreferredColorScheme::kDark;
    }
    const auto effective_page_colors =
        PageColorsController::GetEffectivePageColors(*profile.GetPrefs());
    if (effective_page_colors.forced_colors !=
        ui::ColorProviderKey::ForcedColors::kNone) {
      preferred_color_scheme = ToBlinkPreferredColorScheme(
          effective_page_colors.preferred_color_scheme);
    }
  }
  // Update the preferred root scrollbar color based on the lightness level of
  // the toolbar's color.
  preferred_root_scrollbar_color_scheme =
      color_utils::IsDark(
          web_contents->GetColorProvider().GetColor(kColorToolbar))
          ? blink::mojom::PreferredColorScheme::kDark
          : blink::mojom::PreferredColorScheme::kLight;
#endif

#if BUILDFLAG(ENABLE_GUEST_VIEW)
  // Guest contents uses the same color scheme as the owner contents.
  content::WebContents* owner_contents =
      guest_view::GuestViewBase::GetTopLevelWebContents(web_contents);
  // If the top-level WebContents is the same as the guest, then
  // `web_contents` is *not* a guest.
  if (owner_contents != web_contents) {
    const auto& preferences = owner_contents->GetOrCreateWebPreferences();
    preferred_color_scheme = preferences.preferred_color_scheme;
    preferred_root_scrollbar_color_scheme =
        preferences.preferred_root_scrollbar_color_scheme;
  }
#endif  // BUILDFLAG(ENABLE_GUEST_VIEW)

  // To prevent a UI flicker when the CS param is enforcing dark mode, force set
  // the blink renderer so the initial load respects the prefers-color-scheme
  // media query.
  // TODO(crbug.com/506209287): Investigate if there is a feature specific place
  // to add this logic to prevent flick on initial render.
  if (web_contents) {
    GURL url = web_contents->GetVisibleURL();
    if (url.SchemeIs(content::kChromeUIScheme) &&
        url.host() == chrome::kChromeUIContextualTasksHost) {
      preferred_color_scheme =
          contextual_tasks::ShouldUseDarkMode(web_contents, url)
              ? blink::mojom::PreferredColorScheme::kDark
              : blink::mojom::PreferredColorScheme::kLight;
    }
  }
  return {preferred_color_scheme, preferred_root_scrollbar_color_scheme};
}

std::optional<SkColor> GetRootScrollbarThemeColor(WebContents* web_contents) {
  bool root_scrollbar_follows_browser_theme = false;
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)
  root_scrollbar_follows_browser_theme = base::FeatureList::IsEnabled(
      blink::features::kRootScrollbarFollowsBrowserTheme);
#endif
  if (!root_scrollbar_follows_browser_theme) {
    return std::nullopt;
  }

#if !BUILDFLAG(IS_ANDROID)
  if (ThemeService* theme_service = ThemeServiceFactory::GetForProfile(
          Profile::FromBrowserContext(web_contents->GetBrowserContext()));
      !theme_service || (theme_service->UsingDefaultTheme() &&
                         !theme_service->GetUserColor().has_value() &&
                         !theme_service->UsingDeviceTheme())) {
    return std::nullopt;
  }
#endif

  color_utils::HSL hsl;
  color_utils::SkColorToHSL(
      web_contents->GetColorProvider().GetColor(kColorToolbar), &hsl);
  // Clamp the lightness of theme colors that are too light or dark and have no
  // contrast against the background. We don't use color_utils contrast
  // functions because they lose saturation.
  hsl.l = std::clamp(hsl.l, 0.3, 0.8);
  return color_utils::HSLToSkColor(hsl, SK_AlphaOPAQUE);
}

// Returns whether the user can be prompted to select a client certificate after
// no certificate got auto-selected.
bool CanPromptWithNonmatchingCertificates(const Profile* profile) {
#if BUILDFLAG(IS_CHROMEOS)
  if (ash::ProfileHelper::IsSigninProfile(profile) ||
      ash::ProfileHelper::IsLockScreenProfile(profile)) {
    // On non-regular profiles (e.g. sign-in profile or lock-screen profile),
    // never show certificate selection to the user. A client certificate is an
    // identifier that can be stable for a long time, so only the administrator
    // is allowed to decide which endpoints should see it.
    // This also returns false for the lock screen app profile which can
    // not use client certificates anyway - to be on the safe side in case
    // support for client certificates is added later.
    return false;
  }
#endif
  return true;
}

// Returns whether the user should be prompted to select a client certificate
// when multiple certificates got auto-selected.
bool ShouldPromptOnMultipleMatchingCertificates(const Profile* profile) {
  const PrefService* const prefs = profile->GetPrefs();
  CHECK(prefs, base::NotFatalUntil::M163);
  const PrefService::Preference* pref =
      prefs->FindPreference(prefs::kPromptOnMultipleMatchingCertificates);
  if (pref && pref->IsManaged() && pref->GetValue()->is_bool()) {
    return pref->GetValue()->GetBool();
  }
  return false;
}

}  // namespace

base::OnceClosure ChromeContentBrowserClient::SelectClientCertificate(
    content::BrowserContext* browser_context,
    content::ChildProcessId process_id,
    content::WebContents* web_contents,
    net::SSLCertRequestInfo* cert_request_info,
    net::ClientCertIdentityList client_certs,
    std::unique_ptr<content::ClientCertificateDelegate> delegate) {
  prerender::NoStatePrefetchContents* no_state_prefetch_contents =
      web_contents
          ? prerender::ChromeNoStatePrefetchContentsDelegate::FromWebContents(
                web_contents)
          : nullptr;
  if (no_state_prefetch_contents) {
    no_state_prefetch_contents->Destroy(
        prerender::FINAL_STATUS_SSL_CLIENT_CERTIFICATE_REQUESTED);
    return base::OnceClosure();
  }

  Profile* profile = Profile::FromBrowserContext(browser_context);
#if BUILDFLAG(IS_CHROMEOS)
  // On the sign-in or lock screen profile, only allow client certs in the
  // context of the sign-in frame.
  // Note that this is explicitly not happening for the lock screen app profile
  // which does not support a gaia / SAML IdP sign-in frame.
  if (ash::ProfileHelper::IsSigninProfile(profile) ||
      ash::ProfileHelper::IsLockScreenProfile(profile)) {
    const char* profile_name = ash::ProfileHelper::IsSigninProfile(profile)
                                   ? "sign-in"
                                   : "lock screen";

    // TODO(b/290262513): See also comment below -- if the continuation should
    // be a cancelation, this check is unnecessary and we can just fall-through
    // without treating signin profiles differently for service workers.
    if (!web_contents) {
      LOG(WARNING) << "Client cert requested in " << profile_name
                   << " profile from service worker. This is not supported.";
      // Return without calling anything on `delegate`. This results in the
      // `delegate` being deleted, which implicitly calls to cancel the request.
      return base::OnceClosure();
    }

    content::StoragePartition* storage_partition =
        profile->GetStoragePartition(web_contents->GetSiteInstance());
    auto* signin_partition_manager =
        ash::login::SigninPartitionManagerFactory::GetForBrowserContext(
            profile);
    if (!signin_partition_manager->IsCurrentSigninStoragePartition(
            storage_partition)) {
      LOG(WARNING) << "Client cert requested in " << profile_name
                   << " profile in wrong context.";
      // Continue without client certificate. We do this to mimic the case of no
      // client certificate being present in the profile's certificate store.
      // TODO(b/290262513): Should this be a cancel? Selecting "no certificate"
      // is a sticky decision.
      delegate->ContinueWithCertificate(nullptr, nullptr);
      return base::OnceClosure();
    }
    VLOG(1) << "Client cert requested in " << profile_name << " profile.";
  }
#endif  // BUILDFLAG(IS_CHROMEOS)

  GURL requesting_url =
      enterprise_util::GetRequestingUrl(cert_request_info->host_and_port);
  DCHECK(requesting_url.is_valid()) << "Invalid URL string: " << requesting_url;

  auto [/*matching_client_certs=*/matching_certificates,
        /*nonmatching_client_certs=*/nonmatching_certificates] =
      enterprise_util::AutoSelectCertificates(profile, requesting_url,
                                              std::move(client_certs));

  if (matching_certificates.size() == 1 ||
      (matching_certificates.size() > 1 &&
       !ShouldPromptOnMultipleMatchingCertificates(profile))) {
    // Always take the first certificate, even if multiple ones matched -
    // there's no other criteria available for tie-breaking, and user prompts
    // aren't enabled.
    std::unique_ptr<net::ClientCertIdentity> auto_selected_identity =
        std::move(matching_certificates[0]);
    // The callback will own |auto_selected_identity| and |delegate|, keeping
    // them alive until after ContinueWithCertificate is called.
    scoped_refptr<net::X509Certificate> cert =
        auto_selected_identity->certificate();
    net::ClientCertIdentity::SelfOwningAcquirePrivateKey(
        std::move(auto_selected_identity),
        base::BindOnce(
            &content::ClientCertificateDelegate::ContinueWithCertificate,
            std::move(delegate), std::move(cert)));
    return base::OnceClosure();
  }

  // At this point, we're going to either a) continue without a valid
  // certificate (if we're not allowed to prompt) or b) show the picker for the
  // user to select a valid cert. b) requires an associated WebContents; we
  // don't want to show a picker with no context. In the case of a), we don't
  // need a WebContents to display a picker. However, we don't always know
  // whether a) or b) will happen on all platforms. In particular, on Android,
  // the process to check for a cert will *also* show the picker. Thus, we
  // typically just early-out here unless we're ready to show a cert picker.
  if (!web_contents) {
    // There's one exception to the above. In the case of extensions, we allow
    // the request to continue without a certificate if there are no client
    // certs. This allows extension service workers to behave in the same way
    // as extension offscreen documents and legacy extension background pages.
    // Those cases would lead to the SSLClientCertificateSelector, which would
    // automatically continue if the associated certificate list was empty.
    // See https://crbug.com/333954429.
    // Note: the !IS_ANDROID here is currently moot, but is important in case
    // this ever changes. On Android, `matching_certificates` and
    // `nonmatching_certificates` are always empty at this stage, even when
    // there are matching certificates available in the OS, so this would
    // result in always proceeding with no certificate for any request from an
    // extension service worker. That decision would be remembered across the
    // entire profile, potentially locking the user out of the origin.
    // For now, allow all extension background requests on desktop android to
    // proceed without a certificate. This is done as a temporary workaround to
    // enable testing.
    // TODO(wenz): This should instead proceed with the selected certificate
    // when there are matching certificates in the OS.
#if BUILDFLAG(ENABLE_EXTENSIONS) && \
    !(BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_DESKTOP_ANDROID))
    if (matching_certificates.empty() && nonmatching_certificates.empty()) {
      extensions::ProcessMap* process_map =
          extensions::ProcessMap::Get(profile);
      if (process_map && process_map->Contains(process_id)) {
        delegate->ContinueWithCertificate(nullptr, nullptr);
        return base::OnceClosure();
      }
    }
#endif

    // Return without calling anything on `delegate`. This results in the
    // `delegate` being deleted, which implicitly calls to cancel the request.
    return base::OnceClosure();
  }

  if (matching_certificates.empty() &&
      !CanPromptWithNonmatchingCertificates(profile)) {
    LOG(WARNING) << "No client cert matched by policy and user selection is "
                    "not allowed.";
    // Continue without client certificate. We do this to mimic the case of no
    // client certificate being present in the profile's certificate store.
    delegate->ContinueWithCertificate(nullptr, nullptr);
    return base::OnceClosure();
  }

  // Note: It can happen that both lists are empty, still the selector needs to
  // be shown - see the comment in SSLClientAuthHandler::DidGetClientCerts()
  // about platforms not having a client cert store.
  net::ClientCertIdentityList client_cert_choices =
      !matching_certificates.empty() ? std::move(matching_certificates)
                                     : std::move(nonmatching_certificates);

  return ShowSSLClientCertificateSelector(web_contents, cert_request_info,
                                          std::move(client_cert_choices),
                                          std::move(delegate));
}

content::MediaObserver* ChromeContentBrowserClient::GetMediaObserver() {
  return MediaCaptureDevicesDispatcher::GetInstance();
}

content::FeatureObserverClient*
ChromeContentBrowserClient::GetFeatureObserverClient() {
  return ChromeBrowserMainExtraPartsPerformanceManager::GetInstance()
      ->GetFeatureObserverClient();
}

// These values are persisted to logs and used for histograms.
enum class PopupBypassType {
  kContentScript = 0,
  kExtensionProcess = 1,
  kPrivilegedWebPage = 2,
  kMaxValue = kPrivilegedWebPage,
};

bool ChromeContentBrowserClient::IsPopupBypassAllowed(
    content::RenderFrameHost* render_frame_host) {
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  content::RenderProcessHost* process = render_frame_host->GetProcess();
  content::BrowserContext* browser_context = process->GetBrowserContext();
  extensions::ProcessMap* process_map =
      extensions::ProcessMap::Get(browser_context);
  if (!process_map) {
    return false;
  }

  // Allow if it is an authorized extension process.
  const extensions::Extension* extension =
      process_map->GetEnabledExtensionByProcessID(process->GetID());
  if (process_map->CanProcessHostContextType(
          extension, *process,
          extensions::mojom::ContextType::kPrivilegedExtension)) {
    base::UmaHistogramEnumeration("Security.PopupBypassAllowedType",
                                  PopupBypassType::kExtensionProcess);
    return true;
  }

  // Allow if it is a privileged web page (e.g., hosted app) in an outermost
  // main frame.
  if (!render_frame_host->GetParentOrOuterDocument() &&
      process_map->CanProcessHostContextType(
          extension, *process,
          extensions::mojom::ContextType::kPrivilegedWebPage)) {
    base::UmaHistogramEnumeration("Security.PopupBypassAllowedType",
                                  PopupBypassType::kPrivilegedWebPage);
    return true;
  }

  // Allow if an extension ran a content script in this process.
  if (!extensions::ScriptInjectionTracker::
           GetExtensionsThatRanContentScriptsInProcess(*process)
               .empty()) {
    base::UmaHistogramEnumeration("Security.PopupBypassAllowedType",
                                  PopupBypassType::kContentScript);
    return true;
  }
#endif
  return false;
}

namespace {
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
bool IsGlicComponentExtensionUnboundedAllowed(
    content::BrowserContext* browser_context) {
  if (!browser_context || browser_context->IsOffTheRecord() ||
      browser_context->ShutdownStarted() ||
      !base::FeatureList::IsEnabled(blink::features::kUnboundedElement) ||
      !extensions::IsGlicTabPickerIframeModeEnabled()) {
    return false;
  }
  // Gate UnboundedElement strictly on static/structural invariants that cannot
  // desync from `ChromeContentRendererClient::IsUnboundedElementAllowed()`
  // mid-session (volatile Glic consent/readiness/account checks are enforced
  // gracefully on the `glicPrivate.tabSharing.*` API boundary so revoking
  // consent never triggers `ReportBadMessage()` in the extension renderer).
  Profile* profile = Profile::FromBrowserContext(browser_context);
  if (!profile || !glic::GetGlicProviderSpec(profile).SupportsFeature(
                      glic::GlicFeature::kGooglePageInvocation)) {
    return false;
  }
  const extensions::ExtensionRegistry* registry =
      extensions::ExtensionRegistry::Get(browser_context);
  const extensions::Extension* extension =
      registry ? registry->enabled_extensions().GetByID(
                     extension_misc::kGlicExtensionId)
               : nullptr;
  return extension &&
         extensions::Manifest::IsComponentLocation(extension->location());
}

bool IsGlicTabPickerUnboundedSubframe(
    content::RenderFrameHost* render_frame_host) {
  if (!render_frame_host || !render_frame_host->IsActive() ||
      !render_frame_host->IsRenderFrameLive() ||
      !render_frame_host->GetParent() ||
      !IsGlicComponentExtensionUnboundedAllowed(
          render_frame_host->GetBrowserContext())) {
    return false;
  }
  content::RenderFrameHost* parent = render_frame_host->GetParent();
  content::RenderFrameHost* outermost =
      render_frame_host->GetOutermostMainFrame();
  if (!parent || parent != render_frame_host->GetParentOrOuterDocument() ||
      parent != outermost || !outermost->IsInPrimaryMainFrame() ||
      !glic::IsGeminiOrigin(outermost->GetLastCommittedOrigin())) {
    return false;
  }
  const GURL& url = render_frame_host->GetLastCommittedURL();
  const url::Origin& origin = render_frame_host->GetLastCommittedOrigin();
  return url.SchemeIs(extensions::kExtensionScheme) &&
         url.host() == extension_misc::kGlicExtensionId &&
         url.path() == "/tab_picker.html" &&
         origin.scheme() == extensions::kExtensionScheme &&
         origin.host() == extension_misc::kGlicExtensionId;
}
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)
}  // namespace

bool ChromeContentBrowserClient::IsUnboundedElementAllowed(
    content::RenderFrameHost* render_frame_host) {
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  if (!render_frame_host) {
    return false;
  }
  const url::Origin& origin = render_frame_host->GetLastCommittedOrigin();
  if (origin.scheme() == extensions::kExtensionScheme) {
    if (origin.host() == extension_misc::kGlicExtensionId) {
      return IsGlicTabPickerUnboundedSubframe(render_frame_host);
    }
    auto* config_map =
        extensions::ExtensionConfigMapFactory::GetForBrowserContext(
            render_frame_host->GetBrowserContext());
    return config_map && config_map->IsUnboundedElementAllowed(origin.host());
  }
#endif
  return false;
}

bool ChromeContentBrowserClient::IsUnboundedElementEscapingAllowed(
    content::RenderFrameHost* subframe,
    content::RenderFrameHost* outermost_main_frame) {
  if (!IsUnboundedElementAllowed(subframe) || !outermost_main_frame) {
    return false;
  }
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  const url::Origin& subframe_origin = subframe->GetLastCommittedOrigin();
  if (subframe_origin.scheme() == extensions::kExtensionScheme &&
      subframe_origin.host() == extension_misc::kGlicExtensionId) {
    return outermost_main_frame == subframe->GetOutermostMainFrame();
  }
#endif
  return google_util::IsGoogleDomainUrl(
      outermost_main_frame->GetLastCommittedOrigin().GetURL(),
      google_util::ALLOW_SUBDOMAIN, google_util::ALLOW_NON_STANDARD_PORTS);
}

bool ChromeContentBrowserClient::IsUnboundedElementAllowedForSubframesOf(
    const url::Origin& origin) {
  // Allowlist of outermost main frames whose subframes may use the Unbounded
  // Element API.
  // TODO(crbug.com/571879162): Remove this temporary allowlist.
  return search::IsNewTabPageOrigin(origin);
}

bool ChromeContentBrowserClient::CanCreateWindow(
    RenderFrameHost* opener,
    const GURL& opener_url,
    const GURL& opener_top_level_frame_url,
    const url::Origin& source_origin,
    content::mojom::WindowContainerType container_type,
    const GURL& target_url,
    const content::Referrer& referrer,
    const std::string& frame_name,
    ui::mojom::WindowOpenDisposition disposition,
    const blink::mojom::WindowFeatures& features,
    bool user_gesture,
    bool opener_suppressed,
    bool* no_javascript_access) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M163);
  CHECK(opener, base::NotFatalUntil::M163);

  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(opener);
  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());
  CHECK(profile, base::NotFatalUntil::M163);
  *no_javascript_access = false;

  // A privileged WebContents (see //chrome's PrivilegedWebContents) must not
  // create related windows: the new window would share an opener relationship
  // (and, for same-site targets, a process) with the privileged page. Deny
  // outright, so window.open() returns null and target=_blank openers get
  // nothing. Any legitimate off-PWC navigation is the feature's own concern.
  if (web_contents->IsPrivileged()) {
    if (auto* privileged =
            pwc::PrivilegedWebContents::FromWebContents(web_contents)) {
      privileged->HandleWindowCreation(opener, target_url, disposition,
                                       features, user_gesture, source_origin);
    }
    return false;
  }

  // Background WebContents governed by WebAppUrlLoader's persistent navigation
  // policy must not open popups or related windows (e.g. via window.open()).
  if (webapps::WebAppUrlLoader::HasPersistentNavigationPolicy(web_contents)) {
    return false;
  }

  // This block gives the Contextual Tasks feature the opportunity to intercept
  // tab creation in the event it doesn't go directly through the feature's
  // navigation throttle. When a new tab/window is created, it is done before
  // the WebContents is created, so if we only let the navigation throttle
  // handle it, we would end up with an empty tab or window.
  contextual_tasks::ContextualTasksUiService* contextual_tasks_ui_service =
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          profile);
  if (contextual_tasks::IsContextualTasksUIEnabled()) {
    content::OpenURLParams url_params =
        content::OpenURLParams::CreateRendererInitiated(
            target_url, disposition,
            ui::PageTransition::PAGE_TRANSITION_AUTO_TOPLEVEL, referrer,
            opener->GetCurrentInitiatorNavigationState());
    const bool verified_user_gesture =
        user_gesture && opener->HasTransientUserActivation();
    url_params.user_gesture = verified_user_gesture;
    content::WebContents* responsible_web_contents =
        web_contents->GetResponsibleWebContents();
    bool is_from_embedded_page =
        web_contents != responsible_web_contents ||
        guest_view::GuestViewBase::FromRenderFrameHost(opener);
    content::SiteInstance* site = opener->GetSiteInstance();
    bool is_same_site_or_from_ui = site && site->IsSameSiteWithURL(target_url);
    if (contextual_tasks_ui_service &&
        contextual_tasks_ui_service->HandleNavigation(
            std::move(url_params), responsible_web_contents,
            is_from_embedded_page,
            /*from_can_create_window=*/true, is_same_site_or_from_ui,
            /*is_mobile_ua=*/false,
            /*initiator_origin=*/opener->GetLastCommittedOrigin(),
            /*initiator_frame_token=*/opener->GetGlobalFrameToken(),
            features)) {
      if (verified_user_gesture) {
        std::ignore = contextual_tasks::ConsumeUserActivation(opener);
      }
      return false;
    }
  }

  // If the opener is trying to create a background window but doesn't have
  // the appropriate permission, fail the attempt.
  if (container_type == content::mojom::WindowContainerType::BACKGROUND) {
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
    auto* process_map = extensions::ProcessMap::Get(profile);
    auto* registry = extensions::ExtensionRegistry::Get(profile);
    if (!URLHasExtensionPermission(process_map, registry, opener_url,
                                   opener->GetProcess()->GetID(),
                                   APIPermissionID::kBackground)) {
      return false;
    }

    // Note: this use of GetExtensionOrAppByURL is safe but imperfect.  It may
    // return a recently installed Extension even if this CanCreateWindow call
    // was made by an old copy of the page in a normal web process.  That's ok,
    // because the permission check above would have caused an early return
    // already. We must use the full URL to find hosted apps, though, and not
    // just the origin.
    const Extension* extension =
        registry->enabled_extensions().GetExtensionOrAppByURL(opener_url);
    if (extension && !extensions::BackgroundInfo::AllowJSAccess(extension)) {
      *no_javascript_access = true;
    }

    return true;
#else
    return false;
#endif
  }

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE) && BUILDFLAG(ENABLE_GUEST_VIEW)
  if (extensions::WebViewRendererState::GetInstance()->IsGuest(
          opener->GetProcess()->GetDeprecatedID())) {
    return true;
  }
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE) && BUILDFLAG(ENABLE_GUEST_VIEW)

#if BUILDFLAG(ENABLE_PLATFORM_APPS)
  if (target_url.SchemeIs(extensions::kExtensionScheme)) {
    // Intentionally duplicating |registry| code from above because we want to
    // reduce calls to retrieve them as this function is a SYNC IPC handler.
    auto* registry = extensions::ExtensionRegistry::Get(profile);
    const Extension* extension =
        registry->enabled_extensions().GetExtensionOrAppByURL(target_url);
    if (extension && extension->is_platform_app()) {
      // window.open() may not be used to load v2 apps in a regular tab.
      return false;
    }
  }
#endif

  CHECK(!prerender::ChromeNoStatePrefetchContentsDelegate::FromWebContents(
            web_contents),
        base::NotFatalUntil::M163);

  // For Automatic Document Picture-in-Picture, the window creation is
  // authorized by the browser rather than a user gesture. If AutoPip
  // preconditions are met, permit the window creation.
  if (disposition == ui::mojom::WindowOpenDisposition::kNewPictureInPicture) {
    auto* auto_pip_tab_helper =
        AutoPictureInPictureTabHelper::FromWebContents(web_contents);
    if (auto_pip_tab_helper &&
        auto_pip_tab_helper->AreAutoPictureInPicturePreconditionsMet()) {
      return true;
    }
  }

  if (disposition == ui::mojom::WindowOpenDisposition::kNewSplitView &&
      !user_gesture) {
    disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  }

  const BlockedWindowParams blocked_params(
      target_url, opener->GetGlobalFrameToken(), source_origin,
      opener->GetSiteInstance(), referrer, frame_name, disposition, features,
      user_gesture, opener_suppressed);
  NavigateParams nav_params =
      blocked_params.CreateNavigateParams(opener->GetProcess(), web_contents);
  return !blocked_content::ConsiderForPopupBlocking(disposition) ||
         blocked_content::MaybeBlockPopup(
             web_contents, &opener_top_level_frame_url,
             (*g_popup_navigation_delegate_factory)(std::move(nav_params)),
             nullptr /*=open_url_params*/, blocked_params.features(),
             HostContentSettingsMapFactory::GetForProfile(profile)) != nullptr;
}

content::SpeechRecognitionManagerDelegate*
ChromeContentBrowserClient::CreateSpeechRecognitionManagerDelegate() {
  return new speech::ChromeSpeechRecognitionManagerDelegate();
}

std::unique_ptr<optimization_guide::ModelBrokerClient>
ChromeContentBrowserClient::CreateModelBrokerClient(
    content::BrowserContext* browser_context) {
  auto* service = OptimizationGuideKeyedServiceFactory::GetForProfile(
      Profile::FromBrowserContext(browser_context));
  return service ? service->CreateModelBrokerClient() : nullptr;
}

media::mojom::AvailabilityStatus
ChromeContentBrowserClient::GetOnDeviceSpeechRecognitionAvailabilityStatus(
    content::BrowserContext* context,
    const std::string& language,
    media::mojom::SpeechRecognitionQuality quality) {
  return speech::GetOnDeviceSpeechRecognitionAvailabilityStatus(
      context, language, quality);
}

#if BUILDFLAG(IS_CHROMEOS)
content::TtsControllerDelegate*
ChromeContentBrowserClient::GetTtsControllerDelegate() {
  return TtsControllerDelegateChromeOSImpl::GetInstance();
}
#endif

std::optional<blink::Manifest>
ChromeContentBrowserClient::MaybeOverrideManifest(
    content::RenderFrameHost* render_frame_host,
    const blink::Manifest& manifest) {
  std::optional<blink::Manifest> cros_overridden;
#if BUILDFLAG(IS_CHROMEOS)
  cros_overridden = web_app::ChromeOsWebAppExperiments::MaybeOverrideManifest(
      render_frame_host, manifest);
#endif
#if !BUILDFLAG(IS_ANDROID)
  Profile* profile =
      Profile::FromBrowserContext(render_frame_host->GetBrowserContext());
  auto* provider = web_app::WebAppProvider::GetForWebApps(profile);
  if (provider) {
    if (std::optional<blink::Manifest> policy_overridden =
            provider->policy_manager().MaybeOverrideManifest(
                render_frame_host,
                cros_overridden ? *cros_overridden : manifest)) {
      return policy_overridden;
    }
  }
#endif
  return cros_overridden;
}

content::TtsPlatform* ChromeContentBrowserClient::GetTtsPlatform() {
#if !BUILDFLAG(IS_ANDROID)
  content::TtsController::GetInstance()->SetTtsEngineDelegate(
      TtsExtensionEngine::GetInstance());
#endif
#if BUILDFLAG(IS_CHROMEOS)
  return TtsPlatformImplChromeOs::GetInstance();
#else
  return nullptr;
#endif
}

void ChromeContentBrowserClient::OverrideWebPreferences(
    WebContents* web_contents,
    content::SiteInstance& main_frame_site,
    WebPreferences* web_prefs) {
  const bool is_initial_webui = web_contents->IsForInitialWebUI();
  if (is_initial_webui) {
    // Initial WebUI uses the browser UI font from text_defaults.css and
    // layout_constants_v0.css rather than user web-content font preferences.
    // Clearing the default generic font maps avoids populating FontFamilyCache
    // during startup prewarming and prevents prewarming or loading unused
    // default web fonts such as "Times New Roman". This does not depend on the
    // user profile, so binding one later does not change fonts.
    web_prefs->standard_font_family_map.clear();
    web_prefs->fixed_font_family_map.clear();
    web_prefs->serif_font_family_map.clear();
    web_prefs->sans_serif_font_family_map.clear();
    web_prefs->cursive_font_family_map.clear();
    web_prefs->fantasy_font_family_map.clear();
    web_prefs->math_font_family_map.clear();
  }

  Profile* profile = GetProfileForWebPreferences(web_contents);
  // A WebContents in TopChromeWebUIProfile keeps the default WebPreferences
  // until its user profile is bound, which recomputes them.
  if (!profile) {
    return;
  }
  PrefService* prefs = profile->GetPrefs();

// Fill font preferences. These are not registered on Android unless we're built
// with extensions (the chrome.fontSettings API can change these).
// - http://crbug.com/40337093, http://crbug.com/41304476.
#if !BUILDFLAG(IS_ANDROID) || BUILDFLAG(ENABLE_DESKTOP_ANDROID_EXTENSIONS)
  // Enabling the FontFamilyCache needs some KeyedService that might not be
  // available for some irregular profiles, like the System Profile.
  if (!is_initial_webui &&
      !AreKeyedServicesDisabledForProfileByDefault(profile)) {
    FontFamilyCache::FillFontFamilyMap(profile,
                                       prefs::kWebKitStandardFontFamilyMap,
                                       &web_prefs->standard_font_family_map);
    FontFamilyCache::FillFontFamilyMap(profile,
                                       prefs::kWebKitFixedFontFamilyMap,
                                       &web_prefs->fixed_font_family_map);
    FontFamilyCache::FillFontFamilyMap(profile,
                                       prefs::kWebKitSerifFontFamilyMap,
                                       &web_prefs->serif_font_family_map);
    FontFamilyCache::FillFontFamilyMap(profile,
                                       prefs::kWebKitSansSerifFontFamilyMap,
                                       &web_prefs->sans_serif_font_family_map);
    FontFamilyCache::FillFontFamilyMap(profile,
                                       prefs::kWebKitCursiveFontFamilyMap,
                                       &web_prefs->cursive_font_family_map);
    FontFamilyCache::FillFontFamilyMap(profile,
                                       prefs::kWebKitFantasyFontFamilyMap,
                                       &web_prefs->fantasy_font_family_map);
    FontFamilyCache::FillFontFamilyMap(profile, prefs::kWebKitMathFontFamilyMap,
                                       &web_prefs->math_font_family_map);
  }

  web_prefs->default_font_size =
      prefs->GetInteger(prefs::kWebKitDefaultFontSize);
  web_prefs->default_fixed_font_size =
      prefs->GetInteger(prefs::kWebKitDefaultFixedFontSize);
  web_prefs->minimum_font_size =
      prefs->GetInteger(prefs::kWebKitMinimumFontSize);
  web_prefs->minimum_logical_font_size =
      prefs->GetInteger(prefs::kWebKitMinimumLogicalFontSize);
#endif

  web_prefs->default_encoding = prefs->GetString(prefs::kDefaultCharset);

  web_prefs->dom_paste_enabled =
      prefs->GetBoolean(prefs::kWebKitDomPasteEnabled);
  web_prefs->javascript_can_access_clipboard =
      prefs->GetBoolean(prefs::kWebKitJavascriptCanAccessClipboard);
  web_prefs->tabs_to_links = prefs->GetBoolean(prefs::kWebkitTabsToLinks);

  if (!prefs->GetBoolean(prefs::kWebKitJavascriptEnabled)) {
    web_prefs->javascript_enabled = false;
  }

  if (!prefs->GetBoolean(prefs::kWebKitWebSecurityEnabled)) {
    web_prefs->web_security_enabled = false;
  }

  if (!prefs->GetBoolean(prefs::kWebKitPluginsEnabled)) {
    web_prefs->plugins_enabled = false;
  }
  web_prefs->loads_images_automatically =
      prefs->GetBoolean(prefs::kWebKitLoadsImagesAutomatically);

  if (prefs->GetBoolean(prefs::kDisable3DAPIs)) {
    web_prefs->webgl1_enabled = false;
    web_prefs->webgl2_enabled = false;
  }

  web_prefs->allow_running_insecure_content =
      prefs->GetBoolean(prefs::kWebKitAllowRunningInsecureContent);
  web_prefs->highlight_ads =
      prefs->GetBoolean(prefs::kSubresourceFilterHighlightAds);
#if BUILDFLAG(IS_ANDROID)
  web_prefs->font_scale_factor = static_cast<float>(
      prefs->GetDouble(browser_ui::prefs::kWebKitFontScaleFactor));
  web_prefs->text_size_contrast_factor =
      prefs->GetInteger(prefs::kAccessibilityTextSizeContrastFactor);
  web_prefs->force_enable_zoom =
      prefs->GetBoolean(prefs::kAccessibilityForceEnableZoom);
  web_prefs->font_weight_adjustment =
      prefs->GetInteger(prefs::kAccessibilityFontWeightAdjustment);
  web_prefs->enable_touchpad_overscroll_history_navigation = prefs->GetBoolean(
      prefs::kAccessibilityTouchpadOverscrollHistoryNavigation);
#endif
  web_prefs->force_dark_mode_enabled =
      prefs->GetBoolean(prefs::kWebKitForceDarkModeEnabled);

#if BUILDFLAG(IS_CHROMEOS)
  web_prefs->always_show_focus =
      prefs->GetBoolean(ash::prefs::kAccessibilityFocusHighlightEnabled);
#else
  web_prefs->always_show_focus =
      prefs->GetBoolean(prefs::kAccessibilityFocusHighlightEnabled);
#endif

#if BUILDFLAG(IS_ANDROID)
  web_prefs->password_echo_enabled_physical =
      prefs->GetBoolean(prefs::kWebKitPasswordEchoEnabledPhysical);
  web_prefs->password_echo_enabled_touch =
      prefs->GetBoolean(prefs::kWebKitPasswordEchoEnabledTouch);
#else
  web_prefs->password_echo_enabled_physical = false;
  web_prefs->password_echo_enabled_touch = false;
#endif

  web_prefs->text_areas_are_resizable =
      prefs->GetBoolean(prefs::kWebKitTextAreasAreResizable);
  web_prefs->hyperlink_auditing_enabled =
      prefs->GetBoolean(prefs::kEnableHyperlinkAuditing);

#if BUILDFLAG(ENABLE_EXTENSIONS)
  std::string image_animation_policy =
      prefs->GetString(prefs::kAnimationPolicy);
  if (image_animation_policy == kAnimationPolicyOnce) {
    web_prefs->animation_policy =
        blink::mojom::ImageAnimationPolicy::kImageAnimationPolicyAnimateOnce;
  } else if (image_animation_policy == kAnimationPolicyNone) {
    web_prefs->animation_policy =
        blink::mojom::ImageAnimationPolicy::kImageAnimationPolicyNoAnimation;
  } else {
    web_prefs->animation_policy =
        blink::mojom::ImageAnimationPolicy::kImageAnimationPolicyAllowed;
  }
#endif

  // Make sure we will set the default_encoding with canonical encoding name.
  web_prefs->default_encoding =
      base::GetCanonicalEncodingNameByAliasName(web_prefs->default_encoding);
  if (web_prefs->default_encoding.empty()) {
    prefs->ClearPref(prefs::kDefaultCharset);
    web_prefs->default_encoding = prefs->GetString(prefs::kDefaultCharset);
  }
  CHECK(!web_prefs->default_encoding.empty(), base::NotFatalUntil::M163);

  if (base::CommandLine::ForCurrentProcess()->HasSwitch(
          switches::kEnablePotentiallyAnnoyingSecurityFeatures)) {
    web_prefs->disable_reading_from_canvas = true;
    web_prefs->strict_mixed_content_checking = true;
  }

  web_prefs->data_saver_enabled = IsDataSaverEnabled(profile);
  web_prefs->battery_saver_enabled = battery::IsBatterySaverEnabled();
  web_prefs->preloading_disabled = prefetch::GetPreloadPagesState(*prefs) ==
                                   prefetch::PreloadPagesState::kNoPreloading;

  if (web_contents) {
#if BUILDFLAG(IS_ANDROID)
    auto* delegate = TabAndroid::FromWebContents(web_contents)
                         ? static_cast<android::TabWebContentsDelegateAndroid*>(
                               web_contents->GetDelegate())
                         : nullptr;
    if (delegate) {
      web_prefs->embedded_media_experience_enabled =
          delegate->ShouldEnableEmbeddedMediaExperience();

      web_prefs->picture_in_picture_enabled =
          delegate->IsPictureInPictureEnabled();

      web_prefs->immersive_video_playback_enabled =
          delegate->IsImmersivePlaybackEnabled();

      web_prefs->modal_context_menu = delegate->IsModalContextMenu();

      web_prefs->dynamic_safe_area_insets_enabled =
          delegate->IsDynamicSafeAreaInsetsEnabled();
    }
    if (auto* theme_client =
            night_mode::WebContentsThemeClient::FromWebContents(web_contents)) {
      web_prefs->force_dark_mode_enabled =
          theme_client->IsForceDarkWebContentEnabled();
    }
#endif  // BUILDFLAG(IS_ANDROID)

    // web_app_scope value is platform specific.
#if BUILDFLAG(IS_ANDROID)
    if (delegate) {
      web_prefs->web_app_scope = delegate->GetManifestScope();
    }
#elif BUILDFLAG(ENABLE_EXTENSIONS_CORE)
    {
      web_prefs->web_app_scope = GURL();
      // Set |web_app_scope| based on the app associated with the app window if
      // any. Note that the app associated with the window never changes, even
      // if the app navigates off scope. This is not a problem because we still
      // want to use the scope of the app associated with the window, not the
      // WebContents.
      BrowserWindowInterface* browser =
          GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(
              web_contents);
      web_app::AppBrowserController* app_controller =
          browser ? web_app::AppBrowserController::From(browser) : nullptr;
      if (app_controller) {
        web_app::WebAppProvider* const web_app_provider =
            web_app::WebAppProvider::GetForLocalAppsUnchecked(profile);
        const webapps::AppId& app_id = app_controller->app_id();
        const web_app::WebAppRegistrar& registrar =
            web_app_provider->registrar_unsafe();
        if (registrar.AppMatches(app_id,
                                 web_app::WebAppFilter::InstalledInChrome())) {
          web_prefs->web_app_scope = registrar.GetAppScope(app_id);
        }

        // IWA with window management permission can close windows and
        // focus windows without user gesture.
        if (app_controller->IsIsolatedWebApp() &&
            profile->GetPermissionController()
                    ->GetPermissionStatusForCurrentDocument(
                        content::PermissionDescriptorUtil::
                            CreatePermissionDescriptorForPermissionType(
                                blink::PermissionType::WINDOW_MANAGEMENT),
                        web_contents->GetPrimaryMainFrame()) ==
                blink::mojom::PermissionStatus::GRANTED) {
          web_prefs->allow_scripts_to_close_windows = true;
          web_prefs->allow_unrestricted_window_focus = true;
        }
#if BUILDFLAG(IS_CHROMEOS)
        auto* system_app = app_controller->system_app();
        if (system_app) {
          web_prefs->allow_scripts_to_close_windows =
              system_app->ShouldAllowScriptsToCloseWindows();
        }
#endif  // BUILDFLAG(IS_CHROMEOS)
      }
    }
#endif

    contextual_tasks::ContextualTasksUiService* ui_service =
        contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
            profile);
    if (ui_service && ui_service->IsTrackedWindow(web_contents)) {
      // This preference must be set here because OverrideWebPreferences is
      // the central place in Chrome to modify WebPreferences for renderers.
      // There is no component-specific hook in
      // chrome/browser/contextual_tasks that allows overriding these
      // preferences directly. We need to allow scripts to close windows for
      // tracked guest windows so that the page that was opened via
      // window.open can close itself if needed (e.g., via window.close()).
      web_prefs->allow_scripts_to_close_windows = true;
    }

    web_prefs->is_initial_profile =
        profile->GetOriginalProfile()->GetBaseName() ==
        ProfileManager::GetInitialProfileDir();

    web_prefs->immersive_mode_enabled = vr::VrTabHelper::IsInVr(web_contents);
  }

  if (base::CommandLine::ForCurrentProcess()->HasSwitch(
          switches::kDisableLazyLoading)
#if !BUILDFLAG(IS_ANDROID)
      || headless::ShouldProcessHeadlessCommands()
#endif
  ) {
    web_prefs->lazy_load_enabled = false;
  } else {
    web_prefs->lazy_load_enabled =
        !web_contents || !web_contents->GetDelegate() ||
        web_contents->GetDelegate()->ShouldAllowLazyLoad();
  }

  if (base::FeatureList::IsEnabled(
          features::kNetworkQualityEstimatorWebHoldback)) {
    std::string effective_connection_type_param =
        base::GetFieldTrialParamValueByFeature(
            features::kNetworkQualityEstimatorWebHoldback,
            "web_effective_connection_type_override");

    std::optional<net::EffectiveConnectionType> effective_connection_type =
        net::GetEffectiveConnectionTypeForName(effective_connection_type_param);
    CHECK(effective_connection_type_param.empty() || effective_connection_type,
          base::NotFatalUntil::M163);
    if (effective_connection_type) {
      CHECK_NE(net::EFFECTIVE_CONNECTION_TYPE_UNKNOWN,
               effective_connection_type.value(), base::NotFatalUntil::M163);
      web_prefs->network_quality_estimator_web_holdback =
          static_cast<EffectiveConnectionType>(
              effective_connection_type.value());
    }
  }

  web_prefs->autoplay_policy = GetAutoplayPolicyForWebContents(web_contents);
#if !BUILDFLAG(IS_ANDROID)
  web_prefs->require_transient_activation_for_get_display_media =
      capture_policy::IsTransientActivationRequiredForGetDisplayMedia(
          web_contents);
  web_prefs->require_transient_activation_for_show_file_or_directory_picker =
      IsFileOrDirectoryPickerWithoutGestureAllowed(web_contents);
#endif  // !BUILDFLAG(IS_ANDROID)

  web_prefs->preferred_contrast = GetPreferredContrast(*prefs);

  std::tie(web_prefs->in_forced_colors, web_prefs->is_forced_colors_disabled) =
      GetForcedColorsForWebContent(web_contents, *prefs);

  std::tie(web_prefs->preferred_color_scheme,
           web_prefs->preferred_root_scrollbar_color_scheme) =
      GetPreferredColorScheme(*web_prefs,
                              main_frame_site.GetSecurityPrincipal(),
                              web_contents, *profile);

  web_prefs->root_scrollbar_theme_color =
      GetRootScrollbarThemeColor(web_contents);

  web_prefs->translate_service_available = TranslateService::IsAvailable(prefs);

  std::optional<ui::CaptionStyle> style =
      captions::GetCaptionStyleFromUserSettings(prefs,
                                                true /* record_metrics */);
  if (style) {
    web_prefs->text_track_background_color = style->background_color;
    web_prefs->text_track_text_color = style->text_color;
    web_prefs->text_track_text_size = style->text_size;
    web_prefs->text_track_text_shadow = style->text_shadow;
    web_prefs->text_track_font_family = style->font_family;
    web_prefs->text_track_font_variant = style->font_variant;
    web_prefs->text_track_window_color = style->window_color;
    web_prefs->text_track_window_radius = style->window_radius;
  }

#if BUILDFLAG(IS_ANDROID)
  // If the pref is not set, the default value (true) will be used:
  web_prefs->webxr_immersive_ar_allowed =
      prefs->GetBoolean(prefs::kWebXRImmersiveArEnabled);
#endif

  web_prefs->touch_drag_drop_enabled =
      base::FeatureList::IsEnabled(features::kTouchDragAndDrop);

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX)
  web_prefs->touch_dragend_context_menu =
      base::FeatureList::IsEnabled(features::kTouchDragAndDrop);
#endif

  for (auto& parts : extra_parts_) {
    parts->OverrideWebPreferences(web_contents, main_frame_site, web_prefs);
  }

  web_prefs->prefers_default_scrollbar_styles =
      prefs->GetBoolean(prefs::kPrefersDefaultScrollbarStyles);

  if (web_contents->GetVisibleURL().SchemeIs(content::kChromeDevToolsScheme) &&
      base::FeatureList::IsEnabled(::features::kDevToolsAiOriginTrialsApis)) {
    web_prefs->ai_ot_apis_enabled = true;
  }

#if !BUILDFLAG(IS_ANDROID)
  web_prefs->is_indigo_onboarding =
      indigo::IndigoOnboardingDialog::IsOnboardingWebContents(web_contents);
#endif

  web_prefs->clipboard_focus_exempt =
      IsClipboardFocusExempt(web_contents->GetPrimaryMainFrame());

  web_prefs->is_xslt_deprecation_banner_suppressed =
      prefs->GetBoolean(prefs::kXSLTDeprecationBannerSuppressed);
}

bool ChromeContentBrowserClientParts::OverrideWebPreferencesAfterNavigation(
    WebContents* web_contents,
    content::SiteInstance& main_frame_site,
    WebPreferences* web_prefs) {
  return false;
}

bool ChromeContentBrowserClient::OverrideWebPreferencesAfterNavigation(
    WebContents* web_contents,
    content::SiteInstance& main_frame_site,
    WebPreferences* web_prefs) {
  Profile* profile = GetProfileForWebPreferences(web_contents);
  // A WebContents in TopChromeWebUIProfile keeps the default WebPreferences
  // until its user profile is bound. The bind recomputes them only through
  // OverrideWebPreferences(), so a value that depends on the user profile must
  // also be computed there.
  if (!profile) {
    return false;
  }
  bool prefs_changed = false;

  const auto autoplay_policy = GetAutoplayPolicyForWebContents(web_contents);
  prefs_changed |= (web_prefs->autoplay_policy != autoplay_policy);
  web_prefs->autoplay_policy = autoplay_policy;

  const bool clipboard_focus_exempt =
      IsClipboardFocusExempt(web_contents->GetPrimaryMainFrame());
  prefs_changed |= web_prefs->clipboard_focus_exempt != clipboard_focus_exempt;
  web_prefs->clipboard_focus_exempt = clipboard_focus_exempt;

#if !BUILDFLAG(IS_ANDROID)
  const bool require_transient_activation_for_get_display_media =
      capture_policy::IsTransientActivationRequiredForGetDisplayMedia(
          web_contents);
  prefs_changed |=
      (web_prefs->require_transient_activation_for_get_display_media !=
       require_transient_activation_for_get_display_media);
  web_prefs->require_transient_activation_for_get_display_media =
      require_transient_activation_for_get_display_media;

  const bool require_transient_activation_for_show_file_or_directory_picker =
      IsFileOrDirectoryPickerWithoutGestureAllowed(web_contents);
  prefs_changed |=
      (web_prefs
           ->require_transient_activation_for_show_file_or_directory_picker !=
       require_transient_activation_for_show_file_or_directory_picker);
  web_prefs->require_transient_activation_for_show_file_or_directory_picker =
      require_transient_activation_for_show_file_or_directory_picker;
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE) && !BUILDFLAG(IS_ANDROID)
  if (!web_prefs->allow_unrestricted_window_focus &&
      ShouldGrantWindowManagementPrivilegesToIwaChildWindow(web_contents,
                                                            main_frame_site)) {
    web_prefs->allow_unrestricted_window_focus = true;
    prefs_changed = true;
  }

  if (std::optional<GURL> manifest_url =
          GetIwaCustomManifestUrl(web_contents)) {
    if (web_prefs->web_app_custom_manifest_url != *manifest_url) {
      web_prefs->web_app_custom_manifest_url = std::move(*manifest_url);
      prefs_changed = true;
    }
  }
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE) && !BUILDFLAG(IS_ANDROID)

  for (auto& parts : extra_parts_) {
    prefs_changed |= parts->OverrideWebPreferencesAfterNavigation(
        web_contents, main_frame_site, web_prefs);
  }

  const auto old_in_forced_colors = web_prefs->in_forced_colors;
  const auto old_is_forced_colors_disabled =
      web_prefs->is_forced_colors_disabled;
  std::tie(web_prefs->in_forced_colors, web_prefs->is_forced_colors_disabled) =
      GetForcedColorsForWebContent(web_contents, *profile->GetPrefs());
  prefs_changed |=
      web_prefs->in_forced_colors != old_in_forced_colors ||
      web_prefs->is_forced_colors_disabled != old_is_forced_colors_disabled;

  const auto old_preferred_color_scheme = web_prefs->preferred_color_scheme;
  const auto old_preferred_root_scrollbar_color_scheme =
      web_prefs->preferred_root_scrollbar_color_scheme;
  std::tie(web_prefs->preferred_color_scheme,
           web_prefs->preferred_root_scrollbar_color_scheme) =
      GetPreferredColorScheme(*web_prefs,
                              main_frame_site.GetSecurityPrincipal(),
                              web_contents, *profile);
  prefs_changed |=
      web_prefs->preferred_color_scheme != old_preferred_color_scheme ||
      web_prefs->preferred_root_scrollbar_color_scheme !=
          old_preferred_root_scrollbar_color_scheme;

#if BUILDFLAG(IS_ANDROID)
  if (auto* theme_client =
          night_mode::WebContentsThemeClient::FromWebContents(web_contents)) {
    bool force_dark_mode_new_state =
        theme_client->IsForceDarkWebContentEnabled();
    prefs_changed |=
        (web_prefs->force_dark_mode_enabled != force_dark_mode_new_state);
    web_prefs->force_dark_mode_enabled = force_dark_mode_new_state;
  }
  if (blink::IsSupportedImageMimeType(web_contents->GetContentsMimeType())) {
    // Ensure images can zoom out and will scale to fit the viewport width.
    prefs_changed |= (web_prefs->default_minimum_page_scale_factor !=
                      WebPreferences::kDefaultMinimumPageScaleFactor);
    web_prefs->default_minimum_page_scale_factor =
        WebPreferences::kDefaultMinimumPageScaleFactor;
    prefs_changed |= (web_prefs->shrinks_viewport_contents_to_fit !=
                      WebPreferences::kShrinksViewportContentsToFit);
    web_prefs->shrinks_viewport_contents_to_fit =
        WebPreferences::kShrinksViewportContentsToFit;
  }
#endif

  return prefs_changed;
}

bool ChromeContentBrowserClient::
    WebPreferencesNeedUpdateForColorRelatedStateChanges(
        WebContents& web_contents,
        const SiteInstance& main_frame_site) const {
  Profile* profile = GetProfileForWebPreferences(&web_contents);
  if (!profile) {
    return false;
  }
  const WebPreferences& prefs = web_contents.GetOrCreateWebPreferences();
  const PrefService& pref_service = *profile->GetPrefs();
  return GetPreferredContrast(pref_service) != prefs.preferred_contrast ||
         GetForcedColorsForWebContent(&web_contents, pref_service) !=
             std::tie(prefs.in_forced_colors,
                      prefs.is_forced_colors_disabled) ||
         GetPreferredColorScheme(prefs, main_frame_site.GetSecurityPrincipal(),
                                 &web_contents, *profile) !=
             std::tie(prefs.preferred_color_scheme,
                      prefs.preferred_root_scrollbar_color_scheme) ||
         GetRootScrollbarThemeColor(&web_contents) !=
             prefs.root_scrollbar_theme_color;
}

ui::ColorProviderKey::ForcedColors
ChromeContentBrowserClient::GetForcedColorsForWebContents(
    WebContents& web_contents) const {
  Profile* profile = GetProfileForWebPreferences(&web_contents);
  if (!profile) {
    return ui::ColorProviderKey::ForcedColors::kNone;
  }
  return PageColorsController::GetEffectivePageColors(*profile->GetPrefs())
      .forced_colors;
}

void ChromeContentBrowserClient::BrowserURLHandlerCreated(
    BrowserURLHandler* handler) {
  // The group policy NTP URL handler must be registered before the other NTP
  // URL handlers below. Also register it before the "parts" handlers, so the
  // NTP policy takes precedence over extensions that override the NTP.
  handler->AddHandlerPair(&HandleNewTabPageLocationOverride,
                          BrowserURLHandler::null_handler());

  for (auto& part : extra_parts_) {
    part->BrowserURLHandlerCreated(handler);
  }

  // Handler to rewrite chrome://about and chrome://sync URLs.
  handler->AddHandlerPair(&HandleChromeAboutAndChromeSyncRewrite,
                          BrowserURLHandler::null_handler());

#if BUILDFLAG(IS_ANDROID)
  // Handler to rewrite chrome://newtab and chrome-native:// URLs on Android.
  handler->AddHandlerPair(&chrome::android::HandleAndroidNativePageURL,
                          &chrome::android::HandleAndroidNativePageURLReverse);
#else   // BUILDFLAG(IS_ANDROID)
  // Handler to rewrite chrome://newtab for InstantExtended.
  handler->AddHandlerPair(&search::HandleNewTabURLRewrite,
                          &search::HandleNewTabURLReverseRewrite);
#endif  // BUILDFLAG(IS_ANDROID)

  // chrome: & friends.
  handler->AddHandlerPair(&ChromeContentBrowserClient::HandleWebUI,
                          &ChromeContentBrowserClient::HandleWebUIReverse);
}

base::FilePath ChromeContentBrowserClient::GetDefaultDownloadDirectory() {
  return DownloadPrefs::GetDefaultDownloadDirectory();
}

std::string ChromeContentBrowserClient::GetDefaultDownloadName() {
  return DownloadPrefs::GetDefaultDownloadName();
}

base::FilePath ChromeContentBrowserClient::GetShaderDiskCacheDirectory() {
  base::FilePath user_data_dir;
  base::PathService::Get(chrome::DIR_USER_DATA, &user_data_dir);
  CHECK(!user_data_dir.empty(), base::NotFatalUntil::M163);
  return user_data_dir.Append(FILE_PATH_LITERAL("ShaderCache"));
}

base::FilePath ChromeContentBrowserClient::GetGrShaderDiskCacheDirectory() {
  base::FilePath user_data_dir;
  base::PathService::Get(chrome::DIR_USER_DATA, &user_data_dir);
  CHECK(!user_data_dir.empty(), base::NotFatalUntil::M163);
  return user_data_dir.Append(FILE_PATH_LITERAL("GrShaderCache"));
}

base::FilePath ChromeContentBrowserClient::GetGraphiteDawnDiskCacheDirectory() {
  base::FilePath user_data_dir;
  base::PathService::Get(chrome::DIR_USER_DATA, &user_data_dir);
  return user_data_dir.Append(FILE_PATH_LITERAL("GraphiteDawnCache"));
}

base::FilePath ChromeContentBrowserClient::GetGPUPersistentCacheDirectory() {
  base::FilePath user_data_dir;
  base::PathService::Get(chrome::DIR_USER_DATA, &user_data_dir);
  CHECK(!user_data_dir.empty(), base::NotFatalUntil::M163);
  return user_data_dir.Append(FILE_PATH_LITERAL("GPUPersistentCache"));
}

base::FilePath ChromeContentBrowserClient::GetNetLogDefaultDirectory() {
  base::FilePath user_data_dir;
  base::PathService::Get(chrome::DIR_USER_DATA, &user_data_dir);
  CHECK(!user_data_dir.empty(), base::NotFatalUntil::M163);
  return user_data_dir;
}

base::FilePath ChromeContentBrowserClient::GetFirstPartySetsDirectory() {
  base::FilePath user_data_dir;
  base::PathService::Get(chrome::DIR_USER_DATA, &user_data_dir);
  CHECK(!user_data_dir.empty(), base::NotFatalUntil::M163);
  return user_data_dir;
}

std::optional<base::FilePath>
ChromeContentBrowserClient::GetLocalTracesDirectory() {
  base::FilePath user_data_dir;
  if (!base::PathService::Get(chrome::DIR_LOCAL_TRACES, &user_data_dir)) {
    return std::nullopt;
  }
  CHECK(!user_data_dir.empty(), base::NotFatalUntil::M163);
  return user_data_dir;
}

std::unique_ptr<ui::SelectFilePolicy>
ChromeContentBrowserClient::CreateSelectFilePolicy(WebContents* web_contents) {
  return std::make_unique<ChromeSelectFilePolicy>(web_contents);
}

void ChromeContentBrowserClient::GetAdditionalAllowedSchemesForFileSystem(
    std::vector<std::string>* additional_allowed_schemes) {
  ContentBrowserClient::GetAdditionalAllowedSchemesForFileSystem(
      additional_allowed_schemes);
  additional_allowed_schemes->push_back(content::kChromeDevToolsScheme);
  additional_allowed_schemes->push_back(content::kChromeUIScheme);
  additional_allowed_schemes->push_back(content::kChromeUIUntrustedScheme);
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
  additional_allowed_schemes->push_back(webapps::kIsolatedAppScheme);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)
  for (auto& extra_part : extra_parts_) {
    extra_part->GetAdditionalAllowedSchemesForFileSystem(
        additional_allowed_schemes);
  }
}

void ChromeContentBrowserClient::GetSchemesBypassingSecureContextCheckAllowlist(
    std::set<std::string>* schemes) {
  *schemes = secure_origin_allowlist::GetSchemesBypassingSecureContextCheck();
}

void ChromeContentBrowserClient::GetURLRequestAutoMountHandlers(
    std::vector<storage::URLRequestAutoMountHandler>* handlers) {
  for (auto& part : extra_parts_) {
    part->GetURLRequestAutoMountHandlers(handlers);
  }
}

void ChromeContentBrowserClient::GetAdditionalFileSystemBackends(
    content::BrowserContext* browser_context,
    const base::FilePath& storage_partition_path,
    std::vector<std::unique_ptr<storage::FileSystemBackend>>*
        additional_backends) {
  // Serves the files that the actor file upload tool stages in
  // storage::InMemoryFileRegistry.
  if (base::FeatureList::IsEnabled(actor::kGlicActorFileUploadTool)) {
    additional_backends->push_back(
        std::make_unique<storage::InMemoryFileSystemBackend>());
  }

  ::GetAdditionalFileSystemBackends(browser_context, storage_partition_path,
                                    additional_backends);
}

#if BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_MAC)
void ChromeContentBrowserClient::GetAdditionalMappedFilesForChildProcess(
    const base::CommandLine& command_line,
    int child_process_id,
    PosixFileDescriptorInfo* mappings) {
#if BUILDFLAG(IS_ANDROID)
  base::MemoryMappedFile::Region region;
  int fd = ui::GetMainAndroidPackFd(&region);
  mappings->ShareWithRegion(kAndroidUIResourcesPakDescriptor, fd, region);

  // For Android: Native resources for DFMs should only be used by the browser
  // process. Their file descriptors and memory mapped file regions are not
  // passed to child processes.

  fd = ui::GetCommonResourcesPackFd(&region);
  mappings->ShareWithRegion(kAndroidChrome100PercentPakDescriptor, fd, region);

  if constexpr (BUILDFLAG(ENABLE_HIDPI)) {
    fd = ui::Get200PercentResourcesPackFd(&region);
    if (fd != -1) {
      mappings->ShareWithRegion(kAndroidChrome200PercentPakDescriptor, fd,
                                region);
    }
  }

  GetMappedLocalePacksForChildProcess(mappings);

  base::FilePath app_data_path;
  base::PathService::Get(base::DIR_ANDROID_APP_DATA, &app_data_path);
  CHECK(!app_data_path.empty(), base::NotFatalUntil::M163);
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
  int crash_signal_fd = GetCrashSignalFD(command_line);
  if (crash_signal_fd >= 0) {
    mappings->Share(kCrashDumpSignal, crash_signal_fd);
  }
#endif  // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)
}
#endif  // BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_MAC)

#if BUILDFLAG(IS_WIN)
std::wstring ChromeContentBrowserClient::GetAppContainerSidForSandboxType(
    sandbox::mojom::Sandbox sandbox_type,
    AppContainerFlags flags) {
  // TODO(wfh): Add support for more process types here. crbug.com/41182255
  switch (sandbox_type) {
    case sandbox::mojom::Sandbox::kRenderer:
      if (flags & AppContainerFlags::kAppContainerFlagDisableAppContainer) {
        return std::wstring();
      }
      return std::wstring(install_static::GetSandboxSidPrefix()) + L"129201922";
    case sandbox::mojom::Sandbox::kUtility:
      return std::wstring();
    case sandbox::mojom::Sandbox::kGpu:
      return std::wstring();
    case sandbox::mojom::Sandbox::kOnDeviceModelExecution:
      return std::wstring();
    case sandbox::mojom::Sandbox::kWebNNModelCompilation:
      return std::wstring();
    case sandbox::mojom::Sandbox::kNoSandbox:
    case sandbox::mojom::Sandbox::kNoSandboxAndElevatedPrivileges:
    case sandbox::mojom::Sandbox::kXrCompositing:
    case sandbox::mojom::Sandbox::kNetwork:
    case sandbox::mojom::Sandbox::kCdm:
#if BUILDFLAG(ENABLE_OOP_PRINTING)
    case sandbox::mojom::Sandbox::kPrintBackend:
#endif
    case sandbox::mojom::Sandbox::kPrintCompositor:
    case sandbox::mojom::Sandbox::kAudio:
    case sandbox::mojom::Sandbox::kScreenAI:
    case sandbox::mojom::Sandbox::kPlatformRuntime:
    case sandbox::mojom::Sandbox::kSpeechRecognition:
    case sandbox::mojom::Sandbox::kPdfConversion:
    case sandbox::mojom::Sandbox::kService:
    case sandbox::mojom::Sandbox::kServiceWithJit:
    case sandbox::mojom::Sandbox::kIconReader:
    case sandbox::mojom::Sandbox::kMediaFoundationCdm:
    case sandbox::mojom::Sandbox::kProxyResolver:
      // Should never reach here.
      NOTREACHED();
  }
}

bool ChromeContentBrowserClient::IsAppContainerDisabled(
    sandbox::mojom::Sandbox sandbox_type) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M163);

  constexpr auto kSandboxPolicyPrefMapping =
      base::MakeFixedFlatMap<sandbox::mojom::Sandbox, std::string_view>({
          {sandbox::mojom::Sandbox::kRenderer,
           prefs::kRendererAppContainerEnabled},
          {sandbox::mojom::Sandbox::kPrintCompositor,
           prefs::kPrintingLPACSandboxEnabled},
      });
  auto iter = kSandboxPolicyPrefMapping.find(sandbox_type);

  if (iter == kSandboxPolicyPrefMapping.end()) {
    return false;
  }

  PrefService* local_state = g_browser_process->local_state();
  const PrefService::Preference* pref =
      local_state->FindPreference(iter->second);
  // App Container is disabled if managed pref is set to false.
  if (pref && pref->IsManaged() && !pref->GetValue()->GetBool()) {
    return true;
  }

  return false;
}

std::wstring
ChromeContentBrowserClient::GetLPACCapabilityNameForNetworkService() {
  // Use a different LPAC capability name for each Chrome channel so network
  // service data between hannels is isolated.
  version_info::Channel channel = chrome::GetChannel();
  switch (channel) {
    case version_info::Channel::CANARY:
      return std::wstring(L"lpacChromeCanaryNetworkSandbox");
    case version_info::Channel::BETA:
      return std::wstring(L"lpacChromeBetaNetworkSandbox");
    case version_info::Channel::DEV:
      return std::wstring(L"lpacChromeDevNetworkSandbox");
    case version_info::Channel::STABLE:
      return std::wstring(L"lpacChromeStableNetworkSandbox");
    case version_info::Channel::UNKNOWN:
      return std::wstring(L"lpacChromeNetworkSandbox");
  }
}

// Note: Only use sparingly to add Chrome specific sandbox functionality here.
// Other code should reside in the content layer. Changes to this function
// should be reviewed by the security team.
bool ChromeContentBrowserClient::PreSpawnChild(
    sandbox::TargetConfig* config,
    sandbox::mojom::Sandbox sandbox_type,
    ChildSpawnFlags flags) {
  CHECK(!config->IsConfigured(), base::NotFatalUntil::M163);
// Does not work under component build because all the component DLLs would need
// to be manually added and maintained. Does not work under ASAN build because
// ASAN has not yet fully initialized its instrumentation by the time the CIG
// intercepts run.
#if !defined(COMPONENT_BUILD) && !defined(ADDRESS_SANITIZER)
  bool enforce_code_integrity = false;

  switch (sandbox_type) {
    case sandbox::mojom::Sandbox::kRenderer:
      enforce_code_integrity = true;
      break;
    case sandbox::mojom::Sandbox::kNetwork:
      enforce_code_integrity = base::FeatureList::IsEnabled(
          sandbox::policy::features::kNetworkServiceCodeIntegrity);
      break;
    case sandbox::mojom::Sandbox::kWebNNModelCompilation:
      // Enable startup CIG so non-MS-signed DLLs cannot be injected into
      // the WebNN compiler process. The ONNX Runtime and execution-provider
      // DLLs that ship with Chrome are Microsoft-signed and load fine
      // under CIG. chrome.dll / chrome_elf.dll are allowed below via
      // AllowExtraDll(). For IHV testing with non-MS-signed EPs (e.g.
      // --webnn-ort-library-path-for-testing), pass
      // --allow-third-party-modules to disable startup CIG.
      enforce_code_integrity =
          !base::CommandLine::ForCurrentProcess()->HasSwitch(
              sandbox::policy::switches::kAllowThirdPartyModules);
      break;
    case sandbox::mojom::Sandbox::kServiceWithJit:
      enforce_code_integrity = true;
      break;
    case sandbox::mojom::Sandbox::kUtility:
    case sandbox::mojom::Sandbox::kGpu:
    case sandbox::mojom::Sandbox::kNoSandbox:
    case sandbox::mojom::Sandbox::kNoSandboxAndElevatedPrivileges:
    case sandbox::mojom::Sandbox::kXrCompositing:
    case sandbox::mojom::Sandbox::kCdm:
#if BUILDFLAG(ENABLE_PRINTING)
    case sandbox::mojom::Sandbox::kPrintBackend:
#endif
    case sandbox::mojom::Sandbox::kPrintCompositor:
    case sandbox::mojom::Sandbox::kScreenAI:
    case sandbox::mojom::Sandbox::kAudio:
    case sandbox::mojom::Sandbox::kOnDeviceModelExecution:
    case sandbox::mojom::Sandbox::kSpeechRecognition:
    case sandbox::mojom::Sandbox::kPdfConversion:
    case sandbox::mojom::Sandbox::kService:
    case sandbox::mojom::Sandbox::kPlatformRuntime:
    case sandbox::mojom::Sandbox::kIconReader:
    case sandbox::mojom::Sandbox::kMediaFoundationCdm:
    case sandbox::mojom::Sandbox::kProxyResolver:
      break;
  }

  if (!enforce_code_integrity) {
    return true;
  }

  // Only enable signing mitigation if launched via `MainDllLoader` (where
  // `chrome.dll` and `chrome_elf.dll` exist as separate DLLs).
  if (!launched_from_main_dll_loader_) {
    return true;
  }

  sandbox::MitigationFlags mitigations = config->GetProcessMitigations();
  mitigations |= sandbox::MITIGATION_FORCE_MS_SIGNED_BINS;
  if (base::FeatureList::IsEnabled(
          sandbox::policy::features::kWinSboxModuleTamperingProtection)) {
    mitigations |= sandbox::MITIGATION_MODULE_TAMPERING_PROTECTION;
  }
  sandbox::ResultCode result = config->SetProcessMitigations(mitigations);
  if (result != sandbox::SBOX_ALL_OK) {
    return false;
  }

  // Allow loading chrome_elf.dll for all process types, and chrome.dll for
  // non-renderer process types (renderer main DLLs are configured via
  // GetRendererSandboxPolicyExtension()).
  result = config->AllowExtraDll(GetModulePath(chrome::kElfDll).value());
  if (result == sandbox::SBOX_ALL_OK &&
      sandbox_type != sandbox::mojom::Sandbox::kRenderer) {
    result = config->AllowExtraDll(
        GetModulePath(chrome::kBrowserResourcesDll).value());
  }
  if (result != sandbox::SBOX_ALL_OK) {
    return false;
  }
#endif  // !defined(COMPONENT_BUILD) && !defined(ADDRESS_SANITIZER)
  return true;
}

std::optional<content::ContentBrowserClient::RendererSandboxPolicyExtension>
ChromeContentBrowserClient::GetRendererSandboxPolicyExtension(
    content::ChildProcessId render_process_id) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
#if defined(COMPONENT_BUILD) || defined(ADDRESS_SANITIZER)
  return std::nullopt;
#else
  if (!launched_from_main_dll_loader_) {
    return std::nullopt;
  }
  if (child_module::ChildModuleManager* child_module_manager =
          g_browser_process->GetFeatures()->child_module_manager()) {
    if (base::optional_ref<const child_module::ChildModuleManager::Module>
            module =
                child_module_manager->GetModuleForProcess(render_process_id)) {
      // TODO(crbug.com/558598893): The configuration for renderers using each
      // distinct child module version is cached by the broker for the lifetime
      // of the browser, and it holds an image section for the patched DLL (see
      // SignedPolicy::GenerateRules()). This prevents the installer from
      // deleting a superseded patch until the browser exits, even after all
      // renderers using it have exited. Consider evicting a patch's
      // configuration from the broker's cache once a newer patch is in use.
      return RendererSandboxPolicyExtension{
          .tag_suffix = module->version.GetString(),
          .extra_dll = module->renderer_binary_path,
      };
    }
  }

#if BUILDFLAG(ENABLE_SEPARATE_RENDERER_BINARY)
  if (ShouldUseSeparateRendererBinary()) {
    return RendererSandboxPolicyExtension{
        .extra_dll = GetModulePath(chrome::kRendererDll),
    };
  }
#endif
  return RendererSandboxPolicyExtension{
      .extra_dll = GetModulePath(chrome::kBrowserResourcesDll),
  };
#endif  // defined(COMPONENT_BUILD) || defined(ADDRESS_SANITIZER)
}

app_launch_prefetch::SubprocessType
ChromeContentBrowserClient::GetRendererSubprocessType(
    const base::CommandLine& command_line) {
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  const bool is_extension =
      command_line.HasSwitch(extensions::switches::kExtensionProcess);
#else
  constexpr bool is_extension = false;
#endif
  using app_launch_prefetch::SubprocessType;
  if (HasSeparateRendererModuleSwitches(command_line) &&
      base::FeatureList::IsEnabled(features::kSeparateRendererAlpfBucket)) {
    return is_extension ? SubprocessType::kExtensionChildModule
                        : SubprocessType::kRendererChildModule;
  }
  return is_extension ? SubprocessType::kExtension : SubprocessType::kRenderer;
}

// Note: Only use sparingly to add Chrome specific sandbox functionality here.
// Other code should reside in the content layer. Changes to this function
// should be reviewed by the security team.
bool ChromeContentBrowserClient::IsUtilityCetCompatible(
    const std::string& utility_sub_type) {
  if (utility_sub_type == chrome::mojom::UtilWin::Name_) {
    return false;
  }
  return true;
}

void ChromeContentBrowserClient::SessionEnding(
    std::optional<DWORD> control_type) {
  chrome::SessionEnding();
}

bool ChromeContentBrowserClient::ShouldEnableAudioProcessHighPriority() {
  return IsAudioProcessHighPriorityEnabled();
}

bool ChromeContentBrowserClient::ShouldRestrictCoreSharingOnRenderer() {
  if (base::win::GetVersion() < base::win::Version::WIN11_24H2) {
    return false;
  }

  if (base::FeatureList::IsEnabled(
          sandbox::policy::features::kWinSboxRestrictCoreSharingOnRenderer)) {
    return true;
  }

  PrefService* local_state = nullptr;
  if (g_browser_process) {
    local_state = g_browser_process->local_state();
  } else {
    local_state = ChromeFeatureListCreator::GetInstance()->local_state();
  }

  const PrefService::Preference* pref =
      local_state->FindPreference(prefs::kRestrictCoreSharingOnRenderer);
  // CPU core sharing is disabled if managed pref is set to false.
  if (pref && pref->IsManaged() && pref->GetValue()->is_bool()) {
    return pref->GetValue()->GetBool();
  }

  return false;
}

std::optional<std::wstring>
ChromeContentBrowserClient::GetWindowsSecurityAttributeName() const {
  return installer::GetIsolationAttributeName();
}
#endif  // BUILDFLAG(IS_WIN)

void ChromeContentBrowserClient::
    RegisterMojoBinderPoliciesForSameOriginPrerendering(
        content::MojoBinderPolicyMap& policy_map) {
  // Changes to `policy_map` should be made in
  // RegisterChromeMojoBinderPoliciesForSameOriginPrerendering() which requires
  // security review.
  RegisterChromeMojoBinderPoliciesForSameOriginPrerendering(policy_map);
}

void ChromeContentBrowserClient::OpenURL(
    content::SiteInstance* site_instance,
    const content::OpenURLParams& params,
    base::OnceCallback<void(content::WebContents*)> callback) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M163);

  content::BrowserContext* browser_context = site_instance->GetBrowserContext();

#if BUILDFLAG(IS_ANDROID)
  ServiceTabLauncher::GetInstance()->LaunchTab(browser_context, params,
                                               std::move(callback));
#else
  NavigateParams nav_params(Profile::FromBrowserContext(browser_context),
                            params.url, params.transition);
  nav_params.FillNavigateParamsFromOpenURLParams(params);

  Navigate(&nav_params);
  std::move(callback).Run(nav_params.navigated_or_inserted_contents);
#endif
}

content::ControllerPresentationServiceDelegate*
ChromeContentBrowserClient::GetControllerPresentationServiceDelegate(
    content::WebContents* web_contents) {
  if (media_router::MediaRouterEnabled(web_contents->GetBrowserContext())) {
    return media_router::ControllerPresentationServiceDelegateImpl::
        GetOrCreateForWebContents(web_contents);
  }
  return nullptr;
}

content::ReceiverPresentationServiceDelegate*
ChromeContentBrowserClient::GetReceiverPresentationServiceDelegate(
    content::WebContents* web_contents) {
  if (media_router::MediaRouterEnabled(web_contents->GetBrowserContext())) {
    // ReceiverPresentationServiceDelegateImpl exists only for WebContents
    // created for offscreen presentations. The WebContents must belong to
    // an incognito profile.
    if (auto* impl = media_router::ReceiverPresentationServiceDelegateImpl::
            FromWebContents(web_contents)) {
      CHECK(web_contents->GetBrowserContext()->IsOffTheRecord(),
            base::NotFatalUntil::M163);
      return impl;
    }
  }
  return nullptr;
}

void ChromeContentBrowserClient::AddPresentationObserver(
    content::PresentationObserver* observer,
    content::WebContents* web_contents) {
  if (media_router::MediaRouterEnabled(web_contents->GetBrowserContext())) {
    media_router::WebContentsPresentationManager::Get(web_contents)
        ->AddObserver(observer);
  }
}

void ChromeContentBrowserClient::RemovePresentationObserver(
    content::PresentationObserver* observer,
    content::WebContents* web_contents) {
  if (media_router::MediaRouterEnabled(web_contents->GetBrowserContext())) {
    media_router::WebContentsPresentationManager::Get(web_contents)
        ->RemoveObserver(observer);
  }
}

void ChromeContentBrowserClient::CreateThrottlesForNavigation(
    content::NavigationThrottleRegistry& registry) {
  CreateAndAddChromeThrottlesForNavigation(registry);
}

void ChromeContentBrowserClient::CreateThrottlesForCommitWithoutUrlLoader(
    content::NavigationThrottleRegistry& registry) {
  CreateAndAddChromeThrottlesForCommitWithoutUrlLoader(registry);
}

std::vector<std::unique_ptr<content::CommitDeferringCondition>>
ChromeContentBrowserClient::CreateCommitDeferringConditionsForNavigation(
    content::NavigationHandle* navigation_handle,
    content::CommitDeferringCondition::NavigationType navigation_type) {
  std::vector<std::unique_ptr<content::CommitDeferringCondition>> conditions;

  // TopChromeWebUIProfile only hosts Top Chrome WebUIs, and does not have the
  // keyed services and prefs that the conditions below depend on.
  if (Profile::FromBrowserContext(
          navigation_handle->GetWebContents()->GetBrowserContext())
          ->IsTopChromeWebUIProfile()) {
    return conditions;
  }

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
  MaybeAddCondition(
      safe_browsing::MaybeCreateCommitDeferringCondition(*navigation_handle),
      &conditions);
#endif

  MaybeAddCondition(actor::ActorCommitDeferringCondition::MaybeCreate(
                        *navigation_handle, navigation_type),
                    &conditions);

  return conditions;
}

std::vector<std::unique_ptr<content::ProcessSelectionDeferringCondition>>
ChromeContentBrowserClient::
    CreateProcessSelectionDeferringConditionsForNavigation(
        content::NavigationHandle& navigation_handle) {
  std::vector<std::unique_ptr<content::ProcessSelectionDeferringCondition>>
      conditions;
  Profile* profile = Profile::FromBrowserContext(
      navigation_handle.GetWebContents()->GetBrowserContext());
  if (site_protection::AreV8OptimizationsDisabledOnUnfamiliarSites(profile)) {
    auto condition = std::unique_ptr<
        content::ProcessSelectionDeferringCondition>(
        new site_protection::SiteFamiliarityProcessSelectionDeferringCondition(
            navigation_handle));
    conditions.push_back(std::move(condition));
  }
  return conditions;
}

std::unique_ptr<content::NavigationUIData>
ChromeContentBrowserClient::GetNavigationUIData(
    content::NavigationHandle* navigation_handle) {
  return std::make_unique<ChromeNavigationUIData>(navigation_handle);
}

std::unique_ptr<media::ScreenEnumerator>
ChromeContentBrowserClient::CreateScreenEnumerator() const {
  return std::make_unique<ChromeScreenEnumerator>();
}

std::unique_ptr<content::DevToolsManagerDelegate>
ChromeContentBrowserClient::CreateDevToolsManagerDelegate() {
#if BUILDFLAG(IS_ANDROID)
  return std::make_unique<DevToolsManagerDelegateAndroid>();
#else
  return std::make_unique<ChromeDevToolsManagerDelegate>();
#endif
}

void ChromeContentBrowserClient::UpdateDevToolsBackgroundServiceExpiration(
    content::BrowserContext* browser_context,
    int service,
    base::Time expiration_time) {
  Profile* profile = Profile::FromBrowserContext(browser_context);
  CHECK(profile, base::NotFatalUntil::M163);

  auto* pref_service = profile->GetPrefs();
  CHECK(pref_service, base::NotFatalUntil::M163);

  ScopedDictPrefUpdate pref_update(
      pref_service, prefs::kDevToolsBackgroundServicesExpirationDict);
  base::DictValue& exp_dict = pref_update.Get();

  // Convert |expiration_time| to minutes since that is the most granular
  // option that returns an int. base::Value does not accept int64.
  int expiration_time_minutes =
      expiration_time.ToDeltaSinceWindowsEpoch().InMinutes();
  exp_dict.Set(base::NumberToString(service), expiration_time_minutes);
}

base::flat_map<int, base::Time>
ChromeContentBrowserClient::GetDevToolsBackgroundServiceExpirations(
    content::BrowserContext* browser_context) {
  Profile* profile = Profile::FromBrowserContext(browser_context);
  CHECK(profile, base::NotFatalUntil::M163);

  auto* pref_service = profile->GetPrefs();
  CHECK(pref_service, base::NotFatalUntil::M163);

  const auto& expiration_dict =
      pref_service->GetDict(prefs::kDevToolsBackgroundServicesExpirationDict);

  base::flat_map<int, base::Time> expiration_times;
  for (auto it : expiration_dict) {
    // key.
    int service = 0;
    bool did_convert = base::StringToInt(it.first, &service);
    CHECK(did_convert, base::NotFatalUntil::M163);

    // value.
    CHECK(it.second.is_int(), base::NotFatalUntil::M163);
    base::TimeDelta delta = base::Minutes(it.second.GetInt());
    base::Time expiration_time = base::Time::FromDeltaSinceWindowsEpoch(delta);

    expiration_times[service] = expiration_time;
  }

  return expiration_times;
}

std::optional<base::TimeDelta>
ChromeContentBrowserClient::GetSpareRendererDelayForSiteURL(
    const GURL& site_url) {
  if (UsesTopChromeWebUIProcess(site_url)) {
    // Experiments have shown that delaying 2s brings the most significant
    // improvements to Top Chrome WebUIs. See crbug.com/41490050.
    return base::Seconds(2);
  }

  return std::nullopt;
}

std::unique_ptr<content::TracingDelegate>
ChromeContentBrowserClient::CreateTracingDelegate() {
  PrefService* local_state = nullptr;
  if (g_browser_process) {
    local_state = g_browser_process->local_state();
  } else {
    local_state = ChromeFeatureListCreator::GetInstance()->local_state();
  }
  return std::make_unique<ChromeTracingDelegate>(CHECK_DEREF(local_state));
}

bool ChromeContentBrowserClient::IsSystemWideTracingEnabled() {
  return ChromeTracingDelegate::IsSystemWideTracingEnabled();
}

void ChromeContentBrowserClient::InitOnUIThread() {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M163);

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
  safe_browsing_service_ = g_browser_process->safe_browsing_service();
#endif

  // Initialize `network_contexts_parent_directory_`,
  // `network_contexts_data_directory_`, and
  // `network_contexts_cache_directory_`.
  std::optional<base::FilePath> data_dir = GetNetworkContextsDataDirectory();
  if (data_dir.has_value()) {
    network_contexts_parent_directory_.push_back(*data_dir);
  }

  std::optional<base::FilePath> cache_dir = GetNetworkContextsCacheDirectory();
  // On some platforms, the cache is a child of the user_data_dir so only
  // return the one path.
  if (cache_dir.has_value() && *cache_dir != network_contexts_data_directory_ &&
      !network_contexts_data_directory_.IsParent(*cache_dir)) {
    network_contexts_parent_directory_.push_back(*cache_dir);
  }

  // If the cache location has been overridden by a switch or policy, record it
  // in `network_contexts_cache_directory_`. Also include it in
  // `network_contexts_parent_directory_` if it is outside `user_data_dir` and
  // `cache_dir`.
  const base::FilePath pref_cache_dir =
      chrome_browser_net::GetDiskCacheDir(g_browser_process->local_state());
  if (!pref_cache_dir.empty()) {
    network_contexts_cache_directory_ = pref_cache_dir;

    const bool is_inside_existing_dirs =
        pref_cache_dir == network_contexts_data_directory_ ||
        network_contexts_data_directory_.IsParent(pref_cache_dir) ||
        (cache_dir.has_value() &&
         (pref_cache_dir == *cache_dir || cache_dir->IsParent(pref_cache_dir)));
    if (!is_inside_existing_dirs) {
      network_contexts_parent_directory_.push_back(pref_cache_dir);
    }
  }
}

void ChromeContentBrowserClient::MaybeCopyDisableWebRtcEncryptionSwitch(
    base::CommandLine* to_command_line,
    const base::CommandLine& from_command_line,
    version_info::Channel channel) {
#if BUILDFLAG(IS_ANDROID)
  const version_info::Channel kMaxDisableEncryptionChannel =
      version_info::Channel::BETA;
#else
  const version_info::Channel kMaxDisableEncryptionChannel =
      version_info::Channel::DEV;
#endif
  if (channel <= kMaxDisableEncryptionChannel) {
    static const char* const kWebRtcDevSwitchNames[] = {
        switches::kDisableWebRtcEncryption,
    };
    to_command_line->CopySwitchesFrom(from_command_line, kWebRtcDevSwitchNames);
  }
}

#if BUILDFLAG(ENABLE_MEDIA_REMOTING)
void ChromeContentBrowserClient::CreateMediaRemoter(
    content::RenderFrameHost* render_frame_host,
    mojo::PendingRemote<media::mojom::RemotingSource> source,
    mojo::PendingReceiver<media::mojom::Remoter> receiver) {
  CHECK(render_frame_host);
  if (!render_frame_host->IsActive()) {
    return;
  }
  auto* const contents =
      content::WebContents::FromRenderFrameHost(render_frame_host);
  if (!contents) {
    return;
  }
  // The remoting paths that can serve this source, in order of preference.
  std::vector<RemotingBridge::Client*> clients;
  if (!render_frame_host->IsNestedWithinFencedFrame()) {
    if (auto* const cast_connector = CastRemotingConnector::Get(contents)) {
      clients.push_back(cast_connector);
    }
  }
#if BUILDFLAG(ENABLE_MEDIA_REMOTING_REDIRECTION)
  // Without the provider there is no route to start redirection, so the
  // connector would never have a session to offer.
  if (media_router::RedirectionMediaRouteProviderEnabled()) {
    clients.push_back(RedirectionConnector::Get());
  }
#endif
  if (clients.empty()) {
    return;
  }
  RemotingBridge::CreateMediaRemoter(clients, std::move(source),
                                     std::move(receiver),
                                     render_frame_host->GetGlobalId());
}
#endif  // BUILDFLAG(ENABLE_MEDIA_REMOTING)

base::FilePath ChromeContentBrowserClient::GetLoggingFileName(
    const base::CommandLine& command_line) {
  return logging::GetLogFileName(command_line);
}

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
std::unique_ptr<blink::URLLoaderThrottle>
ChromeContentBrowserClient::MaybeCreateSafeBrowsingURLLoaderThrottle(
    const network::ResourceRequest& request,
    content::BrowserContext* browser_context,
    const base::RepeatingCallback<content::WebContents*()>& wc_getter,
    content::FrameTreeNodeId frame_tree_node_id,
    std::optional<int64_t> navigation_id,
    Profile* profile) {
  if (safe_browsing::IsURLAllowlistedByPolicy(request.url,
                                              *profile->GetPrefs())) {
    // Don't run checks if it matches the enterprise allowlist.
    return nullptr;
  }
  bool has_valid_dm_token = false;
  auto* connectors_service =
      enterprise_connectors::ConnectorsServiceFactory::GetForBrowserContext(
          browser_context);
  if (connectors_service) {
    base::expected<std::string, enterprise_connectors::ConnectorsServiceBase::
                                    NoDMTokenForRealTimeUrlCheckReason>
        dm_token = connectors_service->GetDMTokenForRealTimeUrlCheck();
    has_valid_dm_token = dm_token.has_value();
    if (dm_token.has_value()) {
      base::UmaHistogramBoolean(
          "SafeBrowsing.RT.EnterpriseRealTimePolicyEnabled.HasDmToken", true);
    } else if (dm_token.error() ==
               enterprise_connectors::ConnectorsServiceBase::
                   NoDMTokenForRealTimeUrlCheckReason::kNoDmToken) {
      base::UmaHistogramBoolean(
          "SafeBrowsing.RT.EnterpriseRealTimePolicyEnabled.HasDmToken", false);
    }
  }
  bool is_enterprise_lookup_enabled =
      safe_browsing::RealTimePolicyEngine::CanPerformEnterpriseFullURLLookup(
          profile->GetPrefs(), has_valid_dm_token, profile->IsOffTheRecord(),
          profile->IsGuestSession(),
          profile->IsEnterpriseIsolatedModeProfile());
  bool is_consumer_lookup_enabled =
      safe_browsing::RealTimePolicyEngine::CanPerformFullURLLookup(
          profile->GetPrefs(), profile->IsOffTheRecord(),
          g_browser_process->variations_service());

  // |url_lookup_service| is used when real time url check is enabled.
  safe_browsing::RealTimeUrlLookupServiceBase* url_lookup_service =
      GetUrlLookupService(browser_context, is_enterprise_lookup_enabled,
                          is_consumer_lookup_enabled);
#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
  safe_browsing::HashRealTimeService* hash_realtime_service =
      safe_browsing_service_
          ? safe_browsing_service_->GetHashRealTimeService(profile)
          : nullptr;
#else
  safe_browsing::HashRealTimeService* hash_realtime_service = nullptr;
#endif
  safe_browsing::hash_realtime_utils::HashRealTimeSelection
      hash_realtime_selection =
          safe_browsing::hash_realtime_utils::DetermineHashRealTimeSelection(
              profile->IsOffTheRecord(), profile->GetPrefs(),
              safe_browsing::hash_realtime_utils::GetCountryCode(
                  g_browser_process->variations_service()),
              /*log_usage_histograms=*/true,
              /*are_background_lookups_allowed=*/true);
  safe_browsing::AsyncCheckTracker* async_check_tracker = GetAsyncCheckTracker(
      wc_getter, is_enterprise_lookup_enabled, is_consumer_lookup_enabled,
      hash_realtime_selection, frame_tree_node_id);

  std::optional<safe_browsing::internal::ReferringAppInfo> referring_app_info =
      std::nullopt;
#if BUILDFLAG(IS_ANDROID)
  if (safe_browsing::IsEnhancedProtectionEnabled(*profile->GetPrefs())) {
    WebContents* web_contents = wc_getter.Run();
    if (web_contents) {
      referring_app_info =
          std::make_optional<safe_browsing::internal::ReferringAppInfo>(
              safe_browsing::GetReferringAppInfo(web_contents,
                                                 /*get_webapk_info=*/true));
    }
  }
#endif
  safe_browsing::V5GetHashProtocolManager* v5_get_hash_protocol_manager =
      safe_browsing::V5GetHashProtocolManagerFactory::GetForProfile(profile);
  return safe_browsing::BrowserURLLoaderThrottle::Create(
      base::BindRepeating(
          &ChromeContentBrowserClient::GetSafeBrowsingUrlCheckerDelegate,
          base::Unretained(this),
          safe_browsing::IsSafeBrowsingEnabled(*profile->GetPrefs()),
          // Should check for enterprise when safe browsing is disabled.
          /*should_check_on_sb_disabled=*/is_enterprise_lookup_enabled,
          safe_browsing::GetURLAllowlistByPolicy(profile->GetPrefs())),
      wc_getter, frame_tree_node_id, navigation_id,
      url_lookup_service ? url_lookup_service->GetWeakPtr() : nullptr,
      hash_realtime_service ? hash_realtime_service->GetWeakPtr() : nullptr,
      hash_realtime_selection,
      async_check_tracker ? async_check_tracker->GetWeakPtr() : nullptr,
      std::move(referring_app_info),
      v5_get_hash_protocol_manager ? v5_get_hash_protocol_manager->GetWeakPtr()
                                   : nullptr,
      profile->IsGuestSession()
          ? "Guest"
          : (profile->IsOffTheRecord() ? "Incognito" : "Regular"));
}
#endif

#if BUILDFLAG(IS_ANDROID)
std::tuple<std::string /*client_data_header*/, bool /*is_custom_tab*/>
GetClientDataHeader(content::FrameTreeNodeId frame_tree_node_id) {
  std::string client_data_header;
  bool is_custom_tab = false;
  if (frame_tree_node_id) {
    auto* web_contents = WebContents::FromFrameTreeNodeId(frame_tree_node_id);
    // Could be null if the FrameTreeNode's RenderFrameHost is shutting down.
    if (web_contents) {
      auto* client_data_header_observer =
          customtabs::ClientDataHeaderWebContentsObserver::FromWebContents(
              web_contents);
      if (client_data_header_observer) {
        client_data_header = client_data_header_observer->header();
      }

      auto* delegate =
          TabAndroid::FromWebContents(web_contents)
              ? static_cast<android::TabWebContentsDelegateAndroid*>(
                    web_contents->GetDelegate())
              : nullptr;
      if (delegate) {
        is_custom_tab = delegate->IsCustomTab();
      }
    }
  }
  return {client_data_header, is_custom_tab};
}
#endif

std::unique_ptr<blink::URLLoaderThrottle> CreateGoogleURLLoaderThrottle(
#if BUILDFLAG(IS_ANDROID)
    const std::string& client_data_header,
#endif
    Profile* profile) {
#if BUILDFLAG(ENABLE_BOUND_SESSION_CREDENTIALS)
  BoundSessionCookieRefreshService* bound_session_cookie_refresh_service =
      BoundSessionCookieRefreshServiceFactory::GetForProfile(profile);
  std::unique_ptr<BoundSessionRequestThrottledHandler>
      bound_session_request_throttled_handler;
  std::vector<chrome::mojom::BoundSessionThrottlerParamsPtr>
      bound_session_throttler_params;

  if (bound_session_cookie_refresh_service) {
    bound_session_request_throttled_handler =
        std::make_unique<BoundSessionRequestThrottledHandlerBrowserImpl>(
            *bound_session_cookie_refresh_service);
    bound_session_throttler_params =
        bound_session_cookie_refresh_service->GetBoundSessionThrottlerParams();
  }
#endif

  chrome::mojom::DynamicParamsPtr dynamic_params =
      chrome::mojom::DynamicParams::New(
#if BUILDFLAG(ENABLE_BOUND_SESSION_CREDENTIALS)
          std::move(bound_session_throttler_params),
#endif
          profile->GetPrefs()->GetBoolean(
              policy::policy_prefs::kForceGoogleSafeSearch),
          profile->GetPrefs()->GetInteger(
              policy::policy_prefs::kForceYouTubeRestrict),
          profile->GetPrefs()->GetString(prefs::kAllowedDomainsForApps)
#if BUILDFLAG(ENABLE_REQUEST_HEADER_INTEGRITY) && !BUILDFLAG(IS_ANDROID)
              ,
          // Only the copy pushed to renderers carries this; the throttle
          // built here reads the block from its own process instead.
          net::HttpRequestHeaders()
#endif
      );
  return std::make_unique<GoogleURLLoaderThrottle>(
#if BUILDFLAG(IS_ANDROID)
      client_data_header,
#endif
#if BUILDFLAG(ENABLE_BOUND_SESSION_CREDENTIALS)
      std::move(bound_session_request_throttled_handler),
#endif
      std::move(dynamic_params));
}

std::vector<std::unique_ptr<blink::URLLoaderThrottle>>
ChromeContentBrowserClient::CreateURLLoaderThrottles(
    const network::ResourceRequest& request,
    content::BrowserContext* browser_context,
    const base::RepeatingCallback<content::WebContents*()>& wc_getter,
    content::NavigationUIData* navigation_ui_data,
    content::FrameTreeNodeId frame_tree_node_id,
    std::optional<int64_t> navigation_id) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M163);

  std::vector<std::unique_ptr<blink::URLLoaderThrottle>> result;

  CHECK(browser_context, base::NotFatalUntil::M163);
  Profile* profile = Profile::FromBrowserContext(browser_context);
  CHECK(profile, base::NotFatalUntil::M163);

  // TopChromeWebUIProfile only hosts Top Chrome WebUIs, and does not have the
  // keyed services and prefs that the throttles below depend on. Its requests
  // never carry the internal X-Chrome-offline header either.
  if (profile->IsTopChromeWebUIProfile()) {
    return result;
  }

#if BUILDFLAG(ENABLE_OFFLINE_PAGES)
  // Strip internal X-Chrome-offline headers before network dispatch or
  // redirect.
  result.push_back(
      std::make_unique<offline_pages::OfflinePageURLLoaderThrottle>());
#endif

  ChromeNavigationUIData* chrome_navigation_ui_data =
      static_cast<ChromeNavigationUIData*>(navigation_ui_data);

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
  if (auto safe_browsing_throttle = MaybeCreateSafeBrowsingURLLoaderThrottle(
          request, browser_context, wc_getter, frame_tree_node_id,
          navigation_id, profile);
      safe_browsing_throttle) {
    result.push_back(std::move(safe_browsing_throttle));
  }
#endif

#if BUILDFLAG(ENABLE_CAPTIVE_PORTAL_DETECTION)
  result.push_back(
      std::make_unique<captive_portal::CaptivePortalURLLoaderThrottle>(
          wc_getter.Run()));
#endif

#if BUILDFLAG(ENABLE_REQUEST_HEADER_INTEGRITY)
  if (request_header_integrity::RequestHeaderIntegrityURLLoaderThrottle::
          IsFeatureEnabled()) {
    result.push_back(
        std::make_unique<request_header_integrity::
                             RequestHeaderIntegrityURLLoaderThrottle>());
  }
#endif

  if (chrome_navigation_ui_data &&
      chrome_navigation_ui_data->is_no_state_prefetching()) {
    result.push_back(
        std::make_unique<prerender::NoStatePrefetchURLLoaderThrottle>(
            GetNoStatePrefetchCanceler(wc_getter)));
  }

#if BUILDFLAG(IS_ANDROID)
  auto [client_data_header, is_custom_tab] =
      GetClientDataHeader(frame_tree_node_id);
#endif

  if (auto google_throttle = CreateGoogleURLLoaderThrottle(
#if BUILDFLAG(IS_ANDROID)
          client_data_header,
#endif
          profile);
      google_throttle) {
    result.push_back(std::move(google_throttle));
  }

  {
    auto* factory =
        ProtocolHandlerRegistryFactory::GetForBrowserContext(browser_context);
    // null in unit tests.
    if (factory) {
      result.push_back(
          std::make_unique<custom_handlers::ProtocolHandlerThrottle>(*factory));
    }
  }

#if BUILDFLAG(ENABLE_PLUGINS)
  // MIME handler interception replaces the response with a document load,
  // so only a navigation request may be intercepted; the navigation ID is
  // present exactly for those. Browser-side preloads and other
  // non-navigation requests pass through untouched.
  if (navigation_id.has_value()) {
    result.push_back(
        std::make_unique<PluginResponseInterceptorURLLoaderThrottle>(
            request.destination, frame_tree_node_id, navigation_id.value()));
  }
#endif

  // On Dice platforms, only attach signin::URLLoaderThrottle to navigation
  // requests: browser-initiated non-navigation requests (e.g. 103 Early Hints
  // preloads) must neither carry the Dice request header nor have their Dice
  // response headers processed.
  bool create_signin_throttle = true;
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  create_signin_throttle =
      navigation_id.has_value() ||
      !base::FeatureList::IsEnabled(
          switches::kSigninURLLoaderThrottleNavigationOnly);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
  if (create_signin_throttle) {
#if BUILDFLAG(IS_ANDROID)
    auto delegate = std::make_unique<signin::HeaderModificationDelegateImpl>(
        profile, /*incognito_enabled=*/!is_custom_tab);
#else
    auto delegate =
        std::make_unique<signin::HeaderModificationDelegateImpl>(profile);
#endif

    auto signin_throttle =
        signin::URLLoaderThrottle::MaybeCreate(std::move(delegate), wc_getter);
    if (signin_throttle) {
      result.push_back(std::move(signin_throttle));
    }
  }

  if (base::FeatureList::IsEnabled(
          net::features::kEnablePrivateVerificationTokens) &&
      request.is_outermost_main_frame) {
    if (auto* pvt_service =
            PrivateVerificationTokensServiceFactory::GetForProfile(profile)) {
      if (auto pvt_throttle =
              PrivateVerificationTokensURLLoaderThrottle::Create(
                  pvt_service, profile->GetWeakPtr())) {
        result.push_back(std::move(pvt_throttle));
      }
    }
  }

  if (auto contextual_tasks_throttle =
          contextual_tasks::ContextualTasksURLLoaderThrottle::MaybeCreate(
              profile, wc_getter)) {
    result.push_back(std::move(contextual_tasks_throttle));
  }

  if (auto glic_throttle = glic::GlicURLLoaderThrottle::MaybeCreate(
          profile, wc_getter, frame_tree_node_id, request)) {
    result.push_back(std::move(glic_throttle));
  }

  return result;
}

std::vector<std::unique_ptr<blink::URLLoaderThrottle>>
ChromeContentBrowserClient::CreateURLLoaderThrottlesForKeepAlive(
    content::BrowserContext* browser_context,
    content::FrameTreeNodeId frame_tree_node_id) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M163);

  std::vector<std::unique_ptr<blink::URLLoaderThrottle>> result;

  CHECK(browser_context, base::NotFatalUntil::M163);
  Profile* profile = Profile::FromBrowserContext(browser_context);
  CHECK(profile, base::NotFatalUntil::M163);

#if BUILDFLAG(IS_ANDROID)
  auto [client_data_header, unused_is_custom_tab] =
      GetClientDataHeader(frame_tree_node_id);
#endif

  if (auto google_throttle = CreateGoogleURLLoaderThrottle(
#if BUILDFLAG(IS_ANDROID)
          client_data_header,
#endif
          profile);
      google_throttle) {
    result.push_back(std::move(google_throttle));
  }

  if (auto contextual_tasks_throttle =
          contextual_tasks::ContextualTasksURLLoaderThrottle::MaybeCreate(
              profile, /*wc_getter=*/{})) {
    result.push_back(std::move(contextual_tasks_throttle));
  }

  return result;
}

mojo::PendingRemote<network::mojom::URLLoaderFactory>
ChromeContentBrowserClient::CreateNonNetworkNavigationURLLoaderFactory(
    const std::string& scheme,
    content::FrameTreeNodeId frame_tree_node_id) {
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE) || BUILDFLAG(IS_CHROMEOS) || \
    !BUILDFLAG(IS_ANDROID)
  content::WebContents* web_contents =
      content::WebContents::FromFrameTreeNodeId(frame_tree_node_id);
  content::BrowserContext* browser_context = web_contents->GetBrowserContext();

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  if (scheme == extensions::kExtensionScheme) {
    if (!ChromeContentBrowserClientExtensionsPart::
            AreExtensionsDisabledForProfile(browser_context)) {
      bool is_guest = false;
#if BUILDFLAG(ENABLE_GUEST_VIEW)
      is_guest =
          !!extensions::WebViewGuest::FromFrameTreeNodeId(frame_tree_node_id);
#endif
      return extensions::CreateExtensionNavigationURLLoaderFactory(
          browser_context, is_guest);
    }

    return {};
  }
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

  Profile* profile = Profile::FromBrowserContext(browser_context);
  // KeyedServices could be disabled based on the profile type, e.g. System
  // Profile doesn't construct services by default.
  if (AreKeyedServicesDisabledForProfileByDefault(profile)) {
    return {};
  }

#if BUILDFLAG(IS_CHROMEOS)
  if (scheme == content::kExternalFileScheme) {
    return ash::ExternalFileURLLoaderFactory::Create(
        profile, content::ChildProcessHost::kInvalidUniqueID);
  }
#endif  // BUILDFLAG(IS_CHROMEOS)
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
  if (scheme == webapps::kIsolatedAppScheme) {
    if (content::AreIsolatedWebAppsEnabled(browser_context) &&
        !browser_context->ShutdownStarted()) {
      return web_app::IsolatedWebAppURLLoaderFactory::CreateForFrame(
          browser_context, /*app_origin=*/std::nullopt, frame_tree_node_id,
          /*enforce_same_origin=*/true);
    }

    return {};
  }
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE) || BUILDFLAG(IS_CHROMEOS) ||
        // !BUILDFLAG(IS_ANDROID)

  return {};
}

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
namespace {
void AddChromeSchemeFactoriesForWorker(
    content::BrowserContext* browser_context,
    const std::optional<url::Origin>& request_initiator,
    ChromeContentBrowserClient::NonNetworkURLLoaderFactoryMap* factories) {
  if (!base::FeatureList::IsEnabled(
          extensions_features::kComponentExtensionAllowWorkerChromeResources)) {
    return;
  }

  if (!request_initiator.has_value()) {
    return;
  }

  extensions::ExtensionRegistry* registry = extensions::ExtensionRegistry::Get(
      Profile::FromBrowserContext(browser_context));
  CHECK(registry, base::NotFatalUntil::M163);
  const extensions::Extension* extension =
      registry->enabled_extensions().GetExtensionOrAppByURL(
          request_initiator->GetURL());

  if (!extension) {
    return;
  }

  // Support for chrome:// scheme if appropriate for workers.
  // The allowed hosts are defined by extensions::GetAllowedWebUIOrigins().
  std::vector<std::string> allowed_webui_hosts =
      extensions::GetAllowedChromeUIHosts(*extension,
                                          extensions::WebUIOriginUse::kWorker);
  if (!allowed_webui_hosts.empty()) {
    factories->emplace(content::kChromeUIScheme,
                       content::CreateWebUIURLLoaderFactoryForWorker(
                           browser_context, content::kChromeUIScheme,
                           std::move(allowed_webui_hosts), *request_initiator));
  }
}
}  // namespace
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

void ChromeContentBrowserClient::
    RegisterNonNetworkWorkerMainResourceURLLoaderFactories(
        content::BrowserContext* browser_context,
        const std::optional<url::Origin>& request_initiator,
        network::mojom::RequestDestination request_destination,
        NonNetworkURLLoaderFactoryMap* factories) {
  CHECK(browser_context, base::NotFatalUntil::M163);
  CHECK(factories, base::NotFatalUntil::M163);

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
  if (content::AreIsolatedWebAppsEnabled(browser_context) &&
      !browser_context->ShutdownStarted()) {
    std::optional<url::Origin> app_origin;
    // The IsolatedWebAppURLLoaderFactory CHECKs that app_origin is an IWA
    // origin if it is set. We only care about enforcing same-origin checks
    // for IWA-to-IWA cross-origin requests (to prevent asset exfiltration),
    // so we only set app_origin if the initiator is an IWA.
    if (request_initiator && IsIsolatedWebAppOrigin(*request_initiator)) {
      app_origin = request_initiator;
    }
    bool enforce_same_origin = false;
    if (request_destination == network::mojom::RequestDestination::kWorker) {
      enforce_same_origin = base::FeatureList::IsEnabled(
          features::kEnforceDedicatedWorkerSameOriginCheck);
    } else if (request_destination ==
               network::mojom::RequestDestination::kSharedWorker) {
      enforce_same_origin = base::FeatureList::IsEnabled(
          features::kEnforceSharedWorkerSameOriginCheck);
    }
    factories->emplace(webapps::kIsolatedAppScheme,
                       web_app::IsolatedWebAppURLLoaderFactory::Create(
                           browser_context, app_origin, enforce_same_origin));
  }
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  CHECK(!ChromeContentBrowserClientExtensionsPart::
            AreExtensionsDisabledForProfile(browser_context),
        base::NotFatalUntil::M163);

  factories->emplace(
      extensions::kExtensionScheme,
      extensions::CreateExtensionWorkerMainResourceURLLoaderFactory(
          browser_context, request_initiator));
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)
}

void ChromeContentBrowserClient::
    RegisterNonNetworkServiceWorkerUpdateURLLoaderFactories(
        content::BrowserContext* browser_context,
        NonNetworkURLLoaderFactoryMap* factories) {
  CHECK(browser_context, base::NotFatalUntil::M163);
  CHECK(factories, base::NotFatalUntil::M163);

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
  if (content::AreIsolatedWebAppsEnabled(browser_context) &&
      !browser_context->ShutdownStarted()) {
    factories->emplace(webapps::kIsolatedAppScheme,
                       web_app::IsolatedWebAppURLLoaderFactory::Create(
                           browser_context, /*app_origin=*/std::nullopt,
                           /*enforce_same_origin=*/true));
  }
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  if (ChromeContentBrowserClientExtensionsPart::AreExtensionsDisabledForProfile(
          browser_context)) {
    return;
  }

  factories->emplace(
      extensions::kExtensionScheme,
      extensions::CreateExtensionServiceWorkerScriptURLLoaderFactory(
          browser_context));
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)
}

namespace {

// The SpecialAccessFileURLLoaderFactory provided to the extension background
// pages.  Checks with the ChildProcessSecurityPolicy to validate the file
// access.
class SpecialAccessFileURLLoaderFactory
    : public network::SelfDeletingURLLoaderFactory {
 public:
  // Returns mojo::PendingRemote to a newly constructed
  // SpecialAccessFileURLLoaderFactory.  The factory is self-owned - it will
  // delete itself once there are no more receivers (including the receiver
  // associated with the returned mojo::PendingRemote and the receivers bound by
  // the Clone method).
  static mojo::PendingRemote<network::mojom::URLLoaderFactory> Create(
      int child_id,
      base::FilePath profile_path) {
    mojo::PendingRemote<network::mojom::URLLoaderFactory> pending_remote;

    // The SpecialAccessFileURLLoaderFactory will delete itself when there are
    // no more receivers - see the
    // network::SelfDeletingURLLoaderFactory::OnDisconnect method.
    base::MakeSelfDeleting<SpecialAccessFileURLLoaderFactory>(
        child_id, std::move(profile_path),
        pending_remote.InitWithNewPipeAndPassReceiver());

    return pending_remote;
  }

  SpecialAccessFileURLLoaderFactory(
      int child_id,
      base::FilePath profile_path,
      mojo::PendingReceiver<network::mojom::URLLoaderFactory> factory_receiver,
      base::SelfDeletingPassKey key)
      : network::SelfDeletingURLLoaderFactory(std::move(factory_receiver), key),
        child_id_(child_id),
        profile_path_(std::move(profile_path)) {}
  SpecialAccessFileURLLoaderFactory(const SpecialAccessFileURLLoaderFactory&) =
      delete;
  SpecialAccessFileURLLoaderFactory& operator=(
      const SpecialAccessFileURLLoaderFactory&) = delete;

 private:
  ~SpecialAccessFileURLLoaderFactory() override = default;

  // network::mojom::URLLoaderFactory:
  void CreateLoaderAndStart(
      mojo::PendingReceiver<network::mojom::URLLoader> loader,
      int32_t request_id,
      uint32_t options,
      const network::ResourceRequest& request,
      mojo::PendingRemote<network::mojom::URLLoaderClient> client,
      const net::MutableNetworkTrafficAnnotationTag& traffic_annotation)
      override {
    if (!content::ChildProcessSecurityPolicy::GetInstance()->CanRequestURL(
            child_id_, request.url)) {
      mojo::Remote<network::mojom::URLLoaderClient>(std::move(client))
          ->OnComplete(
              network::URLLoaderCompletionStatus(net::ERR_ACCESS_DENIED));
      return;
    }
    content::CreateFileURLLoaderBypassingSecurityChecks(
        request, std::move(loader), std::move(client),
        /*observer=*/nullptr,
        /*allow_directory_listing=*/true,
        /*extra_response_headers=*/nullptr, profile_path_);
  }

  int child_id_;
  const base::FilePath profile_path_;
};

// The former host of chrome://omnibox-internals. HandleWebUI() rewrites it to
// the new host so that existing links, bookmarks, and docs keep working.
// TODO(crbug.com/566702581): Remove once the new host is well-known.
constexpr char kLegacyOmniboxInternalsHost[] = "omnibox";

bool IsDisabledInternalWebUI(const GURL& url) {
  if (!content::IsInternalWebUI(url)) {
    return false;
  }

  PrefService* local_state = g_browser_process->local_state();
  CHECK(local_state, base::NotFatalUntil::M163);
  return !local_state->GetBoolean(chrome_urls::kInternalOnlyUisEnabled);
}

#if BUILDFLAG(IS_CHROMEOS)
bool IsSystemFeatureDisabled(policy::SystemFeature system_feature) {
  return policy::SystemFeaturesDisableListPolicyHandler::
      IsSystemFeatureDisabled(system_feature, g_browser_process->local_state());
}

bool IsSystemFeatureURLDisabled(const GURL& url) {
  if (!url.SchemeIs(content::kChromeUIScheme) &&
      !url.SchemeIs(content::kChromeUIUntrustedScheme)) {
    return false;
  }

  // chrome://os-settings/pwa.html shouldn't be replaced to let the settings app
  // installation complete successfully.
  if (url.DomainIs(ash::kChromeUIOSSettingsHost) &&
      url.GetPath() != "/pwa.html") {
    return IsSystemFeatureDisabled(policy::SystemFeature::kOsSettings);
  }

  if (url.DomainIs(chrome::kChromeUISettingsHost)) {
    return IsSystemFeatureDisabled(policy::SystemFeature::kBrowserSettings);
  }

#if BUILDFLAG(CHROME_ROOT_STORE_CERT_MANAGEMENT_UI)
  if (url.DomainIs(chrome::kChromeUICertificateManagerHost)) {
    return IsSystemFeatureDisabled(policy::SystemFeature::kBrowserSettings);
  }
#endif  // BUILDFLAG(CHROME_ROOT_STORE_CERT_MANAGEMENT_UI)

  if (url.DomainIs(ash::kChromeUIUntrustedCroshHost)) {
    return IsSystemFeatureDisabled(policy::SystemFeature::kCrosh);
  }

  if (url.DomainIs(ash::kChromeUIScanningAppHost)) {
    return IsSystemFeatureDisabled(policy::SystemFeature::kScanning);
  }

  if (url.DomainIs(ash::kChromeUICameraAppHost)) {
    return IsSystemFeatureDisabled(policy::SystemFeature::kCamera);
  }

  if (url.DomainIs(ash::kChromeUIHelpAppHost)) {
    return IsSystemFeatureDisabled(policy::SystemFeature::kExplore);
  }

  if (url.DomainIs(ash::kChromeUIMediaAppHost)) {
    return IsSystemFeatureDisabled(policy::SystemFeature::kGallery);
  }

  if (url.DomainIs(ash::kChromeUIUntrustedTerminalHost)) {
    return IsSystemFeatureDisabled(policy::SystemFeature::kTerminal);
  }

  if (url.DomainIs(ash::kChromeUIPrintManagementHost)) {
    return IsSystemFeatureDisabled(policy::SystemFeature::kPrintJobs);
  }

  if (url.DomainIs(ash::kChromeUIShortcutCustomizationAppHost)) {
    return IsSystemFeatureDisabled(policy::SystemFeature::kKeyShortcuts);
  }

  if (url.DomainIs(ash::kChromeUIRecorderAppHost)) {
    return IsSystemFeatureDisabled(policy::SystemFeature::kRecorder);
  }

  return false;
}
#endif
}  // namespace

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
void InitializeFileURLLoaderFactoryForExtension(
    int render_process_id,
    content::BrowserContext* browser_context,
    const extensions::Extension* extension,
    ChromeContentBrowserClient::NonNetworkURLLoaderFactoryMap* factories) {
  // Extensions with the necessary permissions get access to file:// URLs that
  // gets approval from ChildProcessSecurityPolicy. Keep this logic in sync with
  // ExtensionWebContentsObserver::RenderFrameCreated.
  Manifest::Type type = extension->GetType();
  if ((type == Manifest::Type::kExtension ||
       type == Manifest::Type::kLegacyPackagedApp) &&
      extensions::util::AllowFileAccess(extension->id(), browser_context)) {
    factories->emplace(url::kFileScheme,
                       SpecialAccessFileURLLoaderFactory::Create(
                           render_process_id, browser_context->GetPath()));
  }
}

void ChromeContentBrowserClient::AddChromeSchemeFactories(
    int render_process_id,
    content::RenderFrameHost* frame_host,
    content::WebContents* web_contents,
    const extensions::Extension* extension,
    ChromeContentBrowserClient::NonNetworkURLLoaderFactoryMap* factories) {
  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());
#if BUILDFLAG(ENABLE_WEBUI_NTP)
  InstantService* instant_service =
      InstantServiceFactory::GetForProfile(profile);
  // The test below matches when a remote 3P NTP is loaded. The effective
  // URL is chrome-search://remote-ntp. This is to allow the use of the NTP
  // public api and to embed most-visited tiles
  // (chrome-search://most-visited/title.html).
  //
  // InstantService might be null for some irregular profiles, e.g. the System
  // Profile.
  if (instant_service && instant_service->IsInstantProcess(render_process_id)) {
    factories->emplace(chrome::kChromeSearchScheme,
                       content::CreateWebUIURLLoaderFactoryWithoutOriginLock(
                           content::WebUIURLLoaderFactoryPasskey::GetPassKey(),
                           frame_host, chrome::kChromeSearchScheme,
                           /*allowed_hosts=*/base::flat_set<std::string>()));
  }
#endif

  extensions::ExtensionWebContentsObserver* web_observer =
      extensions::ExtensionWebContentsObserver::GetForWebContents(web_contents);

  // There is nothing to do if no ExtensionWebContentsObserver is attached
  // to the |web_contents| or no enabled extension exists.
  if (!web_observer || !extension) {
    return;
  }

  // Support for chrome:// scheme if appropriate.
  // The allowed hosts are defined by extensions::GetAllowedWebUIOrigins().
  std::vector<std::string> allowed_webui_hosts =
      extensions::GetAllowedChromeUIHosts(
          *extension, extensions::WebUIOriginUse::kFrameSubresource);
  if (!allowed_webui_hosts.empty()) {
    factories->emplace(
        content::kChromeUIScheme,
        content::CreateWebUIURLLoaderFactoryWithoutOriginLock(
            content::WebUIURLLoaderFactoryPasskey::GetPassKey(), frame_host,
            content::kChromeUIScheme, std::move(allowed_webui_hosts)));
  }
}
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

void ChromeContentBrowserClient::
    RegisterNonNetworkSubresourceURLLoaderFactories(
        int render_process_id,
        int render_frame_id,
        const std::optional<url::Origin>& request_initiator_origin,
        NonNetworkURLLoaderFactoryMap* factories) {
#if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(ENABLE_EXTENSIONS_CORE) || \
    !BUILDFLAG(IS_ANDROID)
  content::RenderFrameHost* frame_host =
      RenderFrameHost::FromID(render_process_id, render_frame_id);
  WebContents* web_contents = WebContents::FromRenderFrameHost(frame_host);
#endif  // BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(ENABLE_EXTENSIONS_CORE) || \
        // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_CHROMEOS)
  if (web_contents) {
    Profile* profile =
        Profile::FromBrowserContext(web_contents->GetBrowserContext());
    factories->emplace(
        content::kExternalFileScheme,
        ash::ExternalFileURLLoaderFactory::Create(profile, render_process_id));
  }
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
  {
    auto* rph = content::RenderProcessHost::FromID(render_process_id);
    content::BrowserContext* browser_context = rph->GetBrowserContext();
    CHECK(browser_context, base::NotFatalUntil::M163);
    bool is_initiator_iwa = request_initiator_origin.has_value() &&
                            IsIsolatedWebAppOrigin(*request_initiator_origin);
    if (content::AreIsolatedWebAppsEnabled(browser_context) &&
        !browser_context->ShutdownStarted() && is_initiator_iwa) {
      if (frame_host != nullptr) {
        factories->emplace(
            webapps::kIsolatedAppScheme,
            web_app::IsolatedWebAppURLLoaderFactory::CreateForFrame(
                browser_context, request_initiator_origin,
                frame_host->GetFrameTreeNodeId(),
                /*enforce_same_origin=*/true));
      } else {
        factories->emplace(webapps::kIsolatedAppScheme,
                           web_app::IsolatedWebAppURLLoaderFactory::Create(
                               browser_context, request_initiator_origin,
                               /*enforce_same_origin=*/true));
      }
    }
  }
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  content::RenderProcessHost* render_process_host =
      content::RenderProcessHost::FromID(render_process_id);
  content::BrowserContext* browser_context =
      render_process_host->GetBrowserContext();
  if (ChromeContentBrowserClientExtensionsPart::AreExtensionsDisabledForProfile(
          browser_context)) {
    return;
  }

  // Dedicated PDF content processes are unprivileged and do not need
  // chrome-extension://, extension file://, or extension chrome:// subresource
  // factories (their PDF stream is delivered via a subresource override).
  if (!render_process_host->IsPdf()) {
    // TODO(crbug.com/379869738) Remove FromUnsafeValue.
    factories->emplace(
        extensions::kExtensionScheme,
        extensions::CreateExtensionURLLoaderFactory(
            content::ChildProcessId::FromUnsafeValue(render_process_id),
            render_frame_id));

    const extensions::Extension* extension = nullptr;
    if (request_initiator_origin != std::nullopt) {
      extensions::ExtensionRegistry* registry =
          extensions::ExtensionRegistry::Get(
              Profile::FromBrowserContext(browser_context));
      CHECK(registry, base::NotFatalUntil::M163);
      extension = registry->enabled_extensions().GetExtensionOrAppByURL(
          request_initiator_origin->GetURL());
    }

    // For service worker contexts, we only allow file access. The remainder of
    // this code is used to allow extensions to access chrome:-scheme
    // resources, which we are moving away from.
    // TODO(crbug.com/40811448) Factories should not be created for unloaded
    // extensions.
    if (extension) {
      InitializeFileURLLoaderFactoryForExtension(
          render_process_id, browser_context, extension, factories);
    }

    // The chrome:// hosts allowed here and the ChildProcessSecurityPolicy
    // grants in ChromeExtensionWebContentsObserver::SetUpRenderFrameHost are
    // both defined by extensions::GetAllowedWebUIOrigins().
    if (web_contents) {
      AddChromeSchemeFactories(render_process_id, frame_host, web_contents,
                               extension, factories);
    } else {
      AddChromeSchemeFactoriesForWorker(browser_context,
                                        request_initiator_origin, factories);
    }
  }
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

  if (base::FeatureList::IsEnabled(
          site_token_provider::features::kSiteTokenProviderEnabled)) {
    factories->emplace(chrome::kChromeExperimentalSiteTokenProviderScheme,
                       site_token_provider::SiteTokenURLLoaderFactory::Create(
                           render_process_id));
  }
}

void ChromeContentBrowserClient::WillCreateURLLoaderFactory(
    content::BrowserContext* browser_context,
    content::RenderFrameHost* frame,
    int render_process_id,
    URLLoaderFactoryType type,
    const url::Origin& request_initiator,
    const net::IsolationInfo& isolation_info,
    std::optional<int64_t> navigation_id,
    ukm::SourceIdObj ukm_source_id,
    network::URLLoaderFactoryBuilder& factory_builder,
    mojo::PendingRemote<network::mojom::TrustedURLLoaderHeaderClient>*
        header_client,
    bool* bypass_redirect_checks,
    bool* disable_secure_dns,
    network::mojom::URLLoaderFactoryOverridePtr* factory_override,
    scoped_refptr<base::SequencedTaskRunner> navigation_response_task_runner,
    bool is_for_network_service) {
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  auto* web_request_api =
      extensions::BrowserContextKeyedAPIFactory<extensions::WebRequestAPI>::Get(
          browser_context);

  // NOTE: Some unit test environments do not initialize
  // BrowserContextKeyedAPI factories for e.g. WebRequest.
  if (web_request_api) {
    bool use_proxy_for_web_request =
        web_request_api->MaybeProxyURLLoaderFactory(
            browser_context, frame, render_process_id, type,
            std::move(navigation_id), ukm_source_id, factory_builder,
            header_client, navigation_response_task_runner, request_initiator);
    if (bypass_redirect_checks) {
      *bypass_redirect_checks = use_proxy_for_web_request;
    }
  }
#endif

  // Install the HTTP Header Injection proxying factory.
  enterprise_custom_headers::HttpHeaderInjectionProxyingURLLoaderFactory::
      MaybeProxyRequest(browser_context, factory_builder);

  signin::ProxyingURLLoaderFactory::MaybeProxyRequest(
      browser_context, frame, type, is_for_network_service, request_initiator,
      isolation_info, factory_builder);

#if BUILDFLAG(ENABLE_CAPTIVE_PORTAL_DETECTION)
  if (disable_secure_dns) {
    WebContents* web_contents = WebContents::FromRenderFrameHost(frame);
    *disable_secure_dns =
        web_contents &&
        captive_portal::CaptivePortalTabHelper::FromWebContents(web_contents) &&
        captive_portal::CaptivePortalTabHelper::FromWebContents(web_contents)
            ->is_captive_portal_window();
  }
#endif

#if BUILDFLAG(IS_MAC)
  // WARNING: This factory blocks certain requests from going out via the
  // final network bound factory.
  enterprise_auth::ProxyingURLLoaderFactory::MaybeProxyRequest(
      request_initiator, type, browser_context, factory_builder);
#endif

#if BUILDFLAG(ENABLE_GUEST_VIEW)
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  if (contextual_tasks::IsContextualTasksUIEnabled()) {
    contextual_tasks::MaybeInterceptURLLoaderFactory(frame, type,
                                                     factory_builder);
  }
#else   // !BUILDFLAG (ENABLE_EXTENSIONS_CORE)
  guest_view::MaybeInterceptURLLoaderFactoryForSlimWebView(
      frame, factory_builder, header_client);
#endif  // BUILDFLAG (ENABLE_EXTENSIONS_CORE)
#endif  // BUILDFLAG(ENABLE_GUEST_VIEW)

  if (type == URLLoaderFactoryType::kDocumentSubResource) {
    contextual_tasks::ContextualTasksSubresourceProxyingURLLoaderFactory::
        MaybeProxyRequest(browser_context, isolation_info, factory_builder);
  }

  if (is_for_network_service) {
    glic::MaybeProxyURLLoaderFactory(frame, type, request_initiator,
                                     factory_builder);
  }

#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)
  // Install the proxying factory scanning network requests for the
  // "OnNetworkRequestEnterpriseConnector" policy. This is done after proxies
  // that can block or modify requests (e.g. extensions) so that requests are
  // scanned the way they are sent to the network.
  enterprise_connectors::NetworkRequestProxyingURLLoaderFactory::
      MaybeProxyRequest(frame, type, factory_builder);
#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)

  MaybeSetTargetNetwork(GetBoundNetworkFromRenderFrameHost(frame),
                        factory_builder, is_for_network_service);

  // The proxying factory only sets kURLLoadOptionUseHeaderClient on matching
  // requests, so it does nothing without a header client. Site token headers
  // are only injected for top-level document navigations (not subresources or
  // iframes).
  if (header_client && type == URLLoaderFactoryType::kNavigation && frame &&
      !frame->GetParentOrOuterDocument()) {
    site_token_provider::SiteTokenProxyingURLLoaderFactory::MaybeProxyRequest(
        browser_context, factory_builder);
    site_token_provider::SiteTokenURLLoaderHeaderClient::MaybeWrap(
        browser_context, header_client);
  }

  // WARNING: This must be the last wrapper in the chain for
  // TrustedURLLoaderHeaderClient. This ensures that our client is the outermost
  // wrapper of `header_client`, allowing us to apply enterprise headers AFTER
  // any extensions or other handlers have made their modifications,
  // guaranteeing enterprise header injection precedence over extensions.
  enterprise_custom_headers::MaybeWrapTrustedURLLoaderHeaderClient(
      browser_context, header_client);
}

std::vector<std::unique_ptr<content::URLLoaderRequestInterceptor>>
ChromeContentBrowserClient::WillCreateURLLoaderRequestInterceptors(
    content::NavigationUIData* navigation_ui_data,
    content::FrameTreeNodeId frame_tree_node_id,
    int64_t navigation_id,
    bool force_no_https_upgrade,
    scoped_refptr<base::SequencedTaskRunner> navigation_response_task_runner) {
  std::vector<std::unique_ptr<content::URLLoaderRequestInterceptor>>
      interceptors;
#if BUILDFLAG(ENABLE_OFFLINE_PAGES)
  interceptors.push_back(
      std::make_unique<offline_pages::OfflinePageURLLoaderRequestInterceptor>(
          navigation_ui_data, frame_tree_node_id));
#endif

#if BUILDFLAG(ENABLE_PDF)
  {
    std::unique_ptr<content::URLLoaderRequestInterceptor> pdf_interceptor =
        pdf::PdfURLLoaderRequestInterceptor::MaybeCreateInterceptor(
            frame_tree_node_id, std::make_unique<ChromePdfStreamDelegate>());
    if (pdf_interceptor) {
      interceptors.push_back(std::move(pdf_interceptor));
    }
  }
#endif

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE) && !BUILDFLAG(IS_ANDROID)
  interceptors.push_back(
      std::make_unique<extensions::mime_handler::
                           MimeHandlerFallbackURLLoaderRequestInterceptor>(
          frame_tree_node_id, navigation_id));
#endif

  interceptors.push_back(std::make_unique<SearchPrefetchURLLoaderInterceptor>(
      frame_tree_node_id, navigation_id, navigation_response_task_runner));

  if (!force_no_https_upgrade) {
    auto https_upgrades_interceptor =
        HttpsUpgradesInterceptor::MaybeCreateInterceptor(frame_tree_node_id,
                                                         navigation_ui_data);
    if (https_upgrades_interceptor) {
      interceptors.push_back(std::move(https_upgrades_interceptor));
    }
  }

  return interceptors;
}

content::ContentBrowserClient::URLLoaderRequestHandler
ChromeContentBrowserClient::
    CreateURLLoaderHandlerForServiceWorkerInitiatedNavigationRequest(
        content::FrameTreeNodeId frame_tree_node_id,
        const network::ResourceRequest& resource_request,
        int64_t navigation_id,
        scoped_refptr<base::SequencedTaskRunner>
            navigation_response_task_runner) {
  // Note: SearchPrefetchService only applies to omnibox searches, which are not
  // in scope for Connection Allowlist intervention. However, if we ever intend
  // to create a loader in this function on behalf of a specific context, then
  // that loader must respect the Connection Allowlist of that context.
  SearchPrefetchURLLoader::RequestHandler prefetch_handler =
      SearchPrefetchURLLoaderInterceptor::MaybeCreateLoaderForRequest(
          resource_request, frame_tree_node_id, navigation_id);
  if (prefetch_handler) {
    prefetch_handler =
        SearchPrefetchURLLoaderInterceptor::MaybeProxyRequestHandler(
            frame_tree_node_id, navigation_id,
            std::move(navigation_response_task_runner),
            std::move(prefetch_handler));
  }
  return prefetch_handler;
}

bool ChromeContentBrowserClient::WillInterceptWebSocket(
    content::RenderFrameHost* frame,
    content::BrowserContext* browser_context) {
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  if (!frame) {
    return false;
  }
  const auto* web_request_api =
      extensions::BrowserContextKeyedAPIFactory<extensions::WebRequestAPI>::Get(
          frame->GetBrowserContext());

  // NOTE: Some unit test environments do not initialize
  // BrowserContextKeyedAPI factories for e.g. WebRequest.
  if (!web_request_api) {
    return false;
  } else {
    return web_request_api->MayHaveProxiesForFrame(frame);
  }
#else
  return false;
#endif
}

content::ContentBrowserClient::WebSocketOptions
ChromeContentBrowserClient::GetWebSocketOptions(
    content::RenderFrameHost* frame) {
  content::ContentBrowserClient::WebSocketOptions options;
  options.options = network::mojom::kWebSocketOptionNone;

  if (frame) {
    enterprise_custom_headers::MaybeCreateWebSocketHeaderClient(
        frame->GetBrowserContext(), &options.header_client);
  }
  return options;
}

void ChromeContentBrowserClient::CreateWebSocket(
    content::RenderFrameHost* frame,
    WebSocketFactory factory,
    const GURL& url,
    const net::SiteForCookies& site_for_cookies,
    const std::optional<std::string>& user_agent,
    mojo::PendingRemote<network::mojom::WebSocketHandshakeClient>
        handshake_client,
    content::ContentBrowserClient::WebSocketOptions options) {
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  // TODO(crbug.com/40195467): Request w/o a frame also should be proxied.
  if (!frame) {
    return;
  }
  auto* web_request_api =
      extensions::BrowserContextKeyedAPIFactory<extensions::WebRequestAPI>::Get(
          frame->GetBrowserContext());

  CHECK(web_request_api, base::NotFatalUntil::M163);
  web_request_api->ProxyWebSocket(
      frame, std::move(factory), url, site_for_cookies, user_agent,
      std::move(handshake_client), std::move(options.header_client));
#endif
}

void ChromeContentBrowserClient::WillCreateWebTransport(
    int process_id,
    int frame_routing_id,
    const GURL& url,
    const url::Origin& initiator_origin,
    mojo::PendingRemote<network::mojom::WebTransportHandshakeClient>
        handshake_client,
    WillCreateWebTransportCallback callback) {
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M163);
  // TODO(crbug.com/40195467): Add a unit test which calls
  // ChromeContentBrowserClient::WillCreateWebTransport() with invalid process
  // id and routing id.
  auto* render_process_host = content::RenderProcessHost::FromID(process_id);
  if (!render_process_host) {
    std::move(callback).Run(std::move(handshake_client), std::nullopt);
    return;
  }
  content::BrowserContext* browser_context =
      render_process_host->GetBrowserContext();
  auto* web_request_api =
      extensions::BrowserContextKeyedAPIFactory<extensions::WebRequestAPI>::Get(
          browser_context);
  // NOTE: Some unit test environments do not initialize BrowserContextKeyedAPI
  // factories like WebRequestAPI.
  if (!web_request_api) {
    std::move(callback).Run(std::move(handshake_client), std::nullopt);
    return;
  }
  web_request_api->ProxyWebTransport(
      *render_process_host, frame_routing_id, url, initiator_origin,
      std::move(handshake_client), std::move(callback));
#else
  std::move(callback).Run(std::move(handshake_client), std::nullopt);
#endif
}

bool ChromeContentBrowserClient::WillCreateRestrictedCookieManager(
    network::mojom::RestrictedCookieManagerRole role,
    content::BrowserContext* browser_context,
    const url::Origin& origin,
    const net::IsolationInfo& isolation_info,
    bool is_service_worker,
    int process_id,
    int routing_id,
    bool prefer_bound_cookie_context,
    mojo::PendingReceiver<network::mojom::RestrictedCookieManager>* receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M163);
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  if (origin.scheme() == extensions::kExtensionScheme) {
    CHECK_EQ(network::mojom::RestrictedCookieManagerRole::SCRIPT, role,
             base::NotFatalUntil::M163);
    extensions::ChromeExtensionCookies::Get(browser_context)
        ->CreateRestrictedCookieManager(origin, isolation_info,
                                        prefer_bound_cookie_context,
                                        std::move(*receiver));
    return true;
  }
#endif
  return false;
}

void ChromeContentBrowserClient::OnNetworkServiceCreated(
    network::mojom::NetworkService* network_service) {
  PrefService* local_state;
  if (g_browser_process) {
    CHECK(g_browser_process->local_state(), base::NotFatalUntil::M163);
    local_state = g_browser_process->local_state();
  } else {
    CHECK(ChromeFeatureListCreator::GetInstance()->local_state(),
          base::NotFatalUntil::M163);
    local_state = ChromeFeatureListCreator::GetInstance()->local_state();
  }

  SystemNetworkContextManager::OnNetworkServiceCreated(network_service,
                                                       local_state);
}

void ChromeContentBrowserClient::ConfigureNetworkContextParams(
    content::BrowserContext* context,
    bool in_memory,
    const base::FilePath& relative_partition_path,
    network::mojom::NetworkContextParams* network_context_params,
    cert_verifier::mojom::CertVerifierCreationParams*
        cert_verifier_creation_params) {
  ProfileNetworkContextService* service =
      ProfileNetworkContextServiceFactory::GetForContext(context);
  if (service) {
    service->ConfigureNetworkContextParams(in_memory, relative_partition_path,
                                           network_context_params,
                                           cert_verifier_creation_params);
  } else {
    // Set default params.
    network_context_params->user_agent = GetUserAgent();
    network_context_params->accept_language =
        std::string(GetApplicationLocale().tag_string());
  }
}

std::vector<base::FilePath>
ChromeContentBrowserClient::GetNetworkContextsParentDirectory() {
  CHECK(!network_contexts_parent_directory_.empty(), base::NotFatalUntil::M163);
  return network_contexts_parent_directory_;
}

std::optional<base::FilePath>
ChromeContentBrowserClient::GetNetworkContextsDataDirectory() {
  if (network_contexts_data_directory_.empty()) {
    base::PathService::Get(chrome::DIR_USER_DATA,
                           &network_contexts_data_directory_);
    DCHECK(!network_contexts_data_directory_.empty());
  }
  if (network_contexts_data_directory_.empty()) {
    return std::nullopt;
  }
  return network_contexts_data_directory_;
}

std::optional<base::FilePath>
ChromeContentBrowserClient::GetNetworkContextsCacheDirectory() {
  if (network_contexts_cache_directory_.empty()) {
    std::optional<base::FilePath> network_data_dir =
        GetNetworkContextsDataDirectory();
    if (!network_data_dir.has_value()) {
      return std::nullopt;
    }
    chrome::GetUserCacheDirectory(*network_data_dir,
                                  &network_contexts_cache_directory_);
    DCHECK(!network_contexts_cache_directory_.empty());
  }
  if (network_contexts_cache_directory_.empty()) {
    return std::nullopt;
  }
  return network_contexts_cache_directory_;
}

base::DictValue ChromeContentBrowserClient::GetNetLogConstants() {
  return net_log::GetPlatformConstantsForNetLog(
      base::CommandLine::ForCurrentProcess()->GetCommandLineString(),
      chrome::GetChannelName(chrome::WithExtendedStable(true)));
}

bool ChromeContentBrowserClient::AllowRenderingMhtmlOverHttp(
    content::NavigationUIData* navigation_ui_data) {
#if BUILDFLAG(ENABLE_OFFLINE_PAGES)
  // It is OK to load the saved offline copy, in MHTML format.
  const ChromeNavigationUIData* chrome_navigation_ui_data =
      static_cast<const ChromeNavigationUIData*>(navigation_ui_data);
  if (!chrome_navigation_ui_data) {
    return false;
  }
  const offline_pages::OfflinePageNavigationUIData* offline_page_data =
      chrome_navigation_ui_data->GetOfflinePageNavigationUIData();
  return offline_page_data && offline_page_data->is_offline_page();
#else
  return false;
#endif
}

bool ChromeContentBrowserClient::ShouldForceDownloadResource(
    content::BrowserContext* browser_context,
    const GURL& url,
    const std::string& mime_type) {
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE) && BUILDFLAG(IS_CHROMEOS)
  // QuickOffice file interception is deprecated. If QuickOffice would
  // have intercepted this file and this feature is disabled, download
  // it instead.
  if (browser_context) {
    Profile* profile = Profile::FromBrowserContext(browser_context);
    // TopChromeWebUIProfile only hosts Top Chrome WebUIs, which never load
    // Office files, and has no QuickOffice prefs.
    if (profile->IsTopChromeWebUIProfile()) {
      return false;
    }
    bool force_download = profile->GetPrefs()->GetBoolean(
        quickoffice::kQuickOfficeForceFileDownloadEnabled);
    if (force_download) {
      std::string extension_id = PluginUtils::GetExtensionIdForMimeType(
          browser_context, url, mime_type, /*embedded=*/false);

      if (extension_misc::IsQuickOfficeExtension(extension_id)) {
        return true;
      }
    }
  }
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE) && BUILDFLAG(IS_CHROMEOS)
  return false;
}

content::BluetoothDelegate* ChromeContentBrowserClient::GetBluetoothDelegate() {
  if (!bluetooth_delegate_) {
    bluetooth_delegate_ = std::make_unique<ChromeBluetoothDelegate>(
        std::make_unique<ChromeBluetoothDelegateImplClient>());
  }
  return bluetooth_delegate_.get();
}

content::UsbDelegate* ChromeContentBrowserClient::GetUsbDelegate() {
  if (!usb_delegate_) {
    usb_delegate_ = std::make_unique<ChromeUsbDelegate>();
  }
  return usb_delegate_.get();
}

content::SerialDelegate* ChromeContentBrowserClient::GetSerialDelegate() {
  if (!serial_delegate_) {
    serial_delegate_ = std::make_unique<ChromeSerialDelegate>();
  }
  return serial_delegate_.get();
}

bool ChromeContentBrowserClient::IsSecurityLevelAcceptableForWebAuthn(
    content::RenderFrameHost* rfh,
    const url::Origin& caller_origin) {
  const Profile* profile =
      Profile::FromBrowserContext(rfh->GetBrowserContext());
  if (profile->GetPrefs()->GetBoolean(
          webauthn::pref_names::kAllowWithBrokenCerts)) {
    return true;
  }
  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(rfh);
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  // If the top-level frame is an extension page and the WebAuthn caller is in
  // a subframe, validate that all ancestor frames between the caller and the
  // extension frame have secure origins. Chrome unconditionally blocks subframe
  // navigations with certificate errors (see AllowCertificateError), so
  // checking origin schemes is sufficient to determine security.
  content::RenderFrameHost* main_frame = web_contents->GetPrimaryMainFrame();
  if (main_frame->GetLastCommittedOrigin().scheme() ==
      extensions::kExtensionScheme) {
    content::RenderFrameHost* current = rfh;
    while (current) {
      const url::Origin& origin = current->GetLastCommittedOrigin();
      if (origin.scheme() == extensions::kExtensionScheme) {
        return true;
      }
      if (!origin.GetURL().SchemeIsCryptographic() &&
          !net::IsLocalhost(origin.GetURL())) {
        return false;
      }
      current = current->GetParentOrOuterDocument();
    }
  }
#endif
#if !BUILDFLAG(IS_ANDROID)
  // For IWAs, WebAuthn is only enabled together with the remote
  // desktop client override enterprise policy.
  if (IsIsolatedWebAppOrigin(caller_origin)) {
    return true;
  }
#endif  //! BUILDFLAG(IS_ANDROID)
  if (net::IsLocalhost(caller_origin.GetURL())) {
    return true;
  }
  security_state::SecurityLevel security_level =
      chrome_security_state::GetSecurityLevel(web_contents);
  return security_level == security_state::SecurityLevel::SECURE ||
         base::CommandLine::ForCurrentProcess()->HasSwitch(
             switches::kIgnoreCertificateErrors);
}

content::WebAuthenticationDelegate*
ChromeContentBrowserClient::GetWebAuthenticationDelegate() {
  if (!web_authentication_delegate_) {
#if BUILDFLAG(IS_ANDROID)
    // Currently, Android is using only the common methods; therefore, the base
    // class is instantiated here. If you need custom behavior, you need to
    // introduce a class for Android that would inherit behavior from the base
    // class.
    web_authentication_delegate_ =
        std::make_unique<ChromeWebAuthenticationDelegateBase>();
#else
    web_authentication_delegate_ =
        std::make_unique<ChromeWebAuthenticationDelegate>();
#endif  // !BUILDFLAG(IS_ANDROID)
  }
  return web_authentication_delegate_.get();
}

content::HidDelegate* ChromeContentBrowserClient::GetHidDelegate() {
  if (!hid_delegate_) {
    hid_delegate_ = std::make_unique<ChromeHidDelegate>();
  }
  return hid_delegate_.get();
}

#if !BUILDFLAG(IS_ANDROID)
void ChromeContentBrowserClient::CreateDeviceInfoService(
    content::RenderFrameHost* render_frame_host,
    mojo::PendingReceiver<blink::mojom::DeviceAPIService> receiver) {
  CHECK(render_frame_host, base::NotFatalUntil::M163);
  DeviceServiceImpl::Create(render_frame_host, std::move(receiver));
}

void ChromeContentBrowserClient::CreateManagedConfigurationService(
    content::RenderFrameHost* render_frame_host,
    mojo::PendingReceiver<blink::mojom::ManagedConfigurationService> receiver) {
  CHECK(render_frame_host, base::NotFatalUntil::M163);
  ManagedConfigurationServiceImpl::Create(render_frame_host,
                                          std::move(receiver));
}

content::DirectSocketsDelegate*
ChromeContentBrowserClient::GetDirectSocketsDelegate() {
  if (!direct_sockets_delegate_) {
    direct_sockets_delegate_ = std::make_unique<ChromeDirectSocketsDelegate>();
  }
  return direct_sockets_delegate_.get();
}

content::SensorDelegate* ChromeContentBrowserClient::GetSensorDelegate() {
  if (!sensor_delegate_) {
    sensor_delegate_ = std::make_unique<ChromeSensorDelegate>();
  }
  return sensor_delegate_.get();
}

std::unique_ptr<content::AuthenticatorRequestClientDelegate>
ChromeContentBrowserClient::GetWebAuthenticationRequestDelegate(
    content::RenderFrameHost* render_frame_host) {
  return AuthenticatorRequestScheduler::CreateRequestDelegate(
      render_frame_host);
}
#endif

void ChromeContentBrowserClient::CreateSecurePaymentConfirmationService(
    content::RenderFrameHost* render_frame_host,
    mojo::PendingReceiver<payments::mojom::SecurePaymentConfirmationService>
        receiver) {
  std::string spc_keychain_access_group;
#if BUILDFLAG(IS_MAC)
  spc_keychain_access_group = kSecurePaymentConfirmationKeychainAccessGroup;
#endif  // BUILDFLAG(IS_MAC)
  payments::CreateSecurePaymentConfirmationService(
      render_frame_host, std::move(receiver),
      std::move(spc_keychain_access_group));
}

std::unique_ptr<net::ClientCertStore>
ChromeContentBrowserClient::CreateClientCertStore(
    content::BrowserContext* browser_context) {
  return ProfileNetworkContextServiceFactory::GetForContext(browser_context)
      ->CreateClientCertStore();
}

std::unique_ptr<content::LoginDelegate>
ChromeContentBrowserClient::CreateLoginDelegate(
    const net::AuthChallengeInfo& auth_info,
    content::WebContents* web_contents,
    content::BrowserContext* browser_context,
    const content::GlobalRequestID& request_id,
    bool is_request_for_primary_main_frame_navigation,
    bool is_request_for_navigation,
    const GURL& url,
    scoped_refptr<net::HttpResponseHeaders> response_headers,
    bool first_auth_attempt,
    bool do_not_prompt_for_login,
    content::GuestPageHolder* guest,
    content::LoginDelegate::LoginAuthRequiredCallback auth_required_callback) {
#if BUILDFLAG(IS_CHROMEOS)
  // Negotiate challenge is handled via GSSAPI library, which can not receive
  // external credentials. However, on ChromeOS we can suggest the user to
  // create a TGT using their credentials. Note that the credentials are NOT
  // passed to the browser and everything happens on OS level, hence we return
  // nullptr instead of LoginDelegate to fail authentication. (See b/260522530).
  if (auth_info.scheme ==
      net::HttpAuth::SchemeToString(net::HttpAuth::AUTH_SCHEME_NEGOTIATE)) {
    if (!do_not_prompt_for_login) {
      ash::KerberosInBrowserDialog::Show();
    }
    return nullptr;
  }

  auto* system_proxy_manager = ash::SystemProxyManager::Get();
  // For Managed Guest Session and Kiosk devices, the credentials configured
  // via the policy SystemProxySettings may be used for proxy authentication.
  // Note: |system_proxy_manager| may be missing in tests.
  if (system_proxy_manager && system_proxy_manager->CanUsePolicyCredentials(
                                  auth_info, first_auth_attempt)) {
    return system_proxy_manager->CreateLoginDelegate(
        std::move(auth_required_callback));
  }

  if (!do_not_prompt_for_login && ash::HttpAuthDialog::IsEnabled()) {
    return ash::HttpAuthDialog::Create(auth_info, web_contents, url,
                                       std::move(auth_required_callback));
  }
#endif  // BUILDFLAG(IS_CHROMEOS)

  if (!http_auth_coordinator_) {
    http_auth_coordinator_ = CreateHttpAuthCoordinator();
  }
  return http_auth_coordinator_->CreateLoginDelegate(
      web_contents, browser_context, auth_info, request_id,
      is_request_for_primary_main_frame_navigation, is_request_for_navigation,
      url, response_headers, first_auth_attempt, do_not_prompt_for_login, guest,
      std::move(auth_required_callback));
}

bool ChromeContentBrowserClient::HandleExternalProtocol(
    const GURL& url,
    content::WebContents::Getter web_contents_getter,
    content::FrameTreeNodeId frame_tree_node_id,
    content::NavigationUIData* navigation_data,
    bool is_primary_main_frame,
    bool is_in_fenced_frame_tree,
    network::mojom::WebSandboxFlags sandbox_flags,
    ui::PageTransition page_transition,
    bool has_user_gesture,
    const std::optional<url::Origin>& initiating_origin,
    content::RenderFrameHost* initiator_document,
    const net::IsolationInfo& isolation_info,
    mojo::PendingRemote<network::mojom::URLLoaderFactory>* out_factory) {
  CHECK(content::BrowserThread::CurrentlyOn(content::BrowserThread::UI));

  // Direct launch schemes (google-chrome:, chromium:) are not supported on
  // Android.
#if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || \
    BUILDFLAG(IS_WIN)
  // Handle the google-chrome:// scheme (and chromium://).
  // If the scheme is present, we strip it and navigate to the inner URL.
  // This avoids launching a new browser instance via the OS handler.
  //
  // For security, only standard web-safe URLs are allowed (nested filesystem:
  // and blob: schemes are rejected by ValidateLaunchUrlWebSafe). These
  // resolved navigations are treated as renderer-initiated with an opaque
  // origin as a secure fallback when the initiator is missing.
  if (std::optional<GURL> new_url =
          startup::ExtractGoogleChromeSchemeInnerUrl(url)) {
    // Direct launch scheme navigations originating from Chrome's own renderers
    // are blocked in Blink (see TODO(deepakr) in FrameLoader). Receiving an
    // un-blocked direct launch scheme from a renderer document indicates a
    // compromised renderer.
    if (initiator_document) {
      bad_message::ReceivedBadMessage(initiator_document->GetProcess(),
                                      bad_message::CCBC_GOOGLE_CHROME_SCHEME);
      return false;
    }

    if (startup::ValidateLaunchUrlWebSafe(*new_url)) {
      auto* web_contents = web_contents_getter.Run();
      if (web_contents) {
        // Treat OS-initiated direct launch navigations as renderer-initiated
        // to ensure downstream components apply standard security
        // restrictions (such as blocking navigations to privileged chrome://
        // pages).
        content::OpenURLParams params(
            *new_url,
            content::Referrer(web_contents->GetLastCommittedURL(),
                              network::mojom::ReferrerPolicy::kDefault),
            ui::mojom::WindowOpenDisposition::kNewForegroundTab,
            page_transition,
            /*is_renderer_initiated=*/true);
        // Fallback to an opaque origin if the initiating origin is not
        // provided (e.g., for external OS-initiated or browser-initiated
        // launches) to prevent it from being treated as a privileged
        // browser-initiated navigation.
        params.initiator_origin = initiating_origin.value_or(url::Origin());
        // This is called synchronously from within the NavigationURLLoader of
        // the navigation to the direct launch URL. OpenURL may synchronously
        // start a new navigation in the same frame (e.g. if the disposition is
        // rewritten to kCurrentTab), which would destroy the NavigationRequest
        // and its NavigationURLLoader while they are still on the stack.
        // Defer the navigation to avoid this. See https://crbug.com/589323185
        // and https://crbug.com/361600654.
        content::GetUIThreadTaskRunner({})->PostTask(
            FROM_HERE,
            base::BindOnce(&OpenDirectLaunchUrl, web_contents->GetWeakPtr(),
                           std::move(params)));
        return true;
      }
    }
  }
#endif

#if !BUILDFLAG(IS_ANDROID)
  content::WebContents* web_contents = web_contents_getter.Run();
  if (web_contents && IsActorActingOnWebContents(web_contents)) {
    // If actor is active, bail out early to prevent it from launching external
    // applications.
    return false;
  }
#endif  //! BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(ENABLE_EXTENSIONS)
  // External protocols are disabled for guests. An exception is made for the
  // "mailto" protocol, so that pages that utilize it work properly in a
  // WebView.
  ChromeNavigationUIData* chrome_data =
      static_cast<ChromeNavigationUIData*>(navigation_data);
  if ((chrome_data &&
       chrome_data->GetExtensionNavigationUIData()->is_web_view()) &&
      !url.SchemeIs(url::kMailToScheme)) {
    return false;
  }
#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

#if BUILDFLAG(IS_ANDROID)
  // Main frame external protocols are handled by
  // InterceptNavigationResourceThrottle.
  if (is_primary_main_frame) {
    return false;
  }
#endif  // defined(ANDROID)

  auto weak_initiator_document = initiator_document
                                     ? initiator_document->GetWeakDocumentPtr()
                                     : content::WeakDocumentPtr();

  // On Android, populate the `out_factory` param.
  LaunchURL(weak_factory_.GetWeakPtr(), url, std::move(web_contents_getter),
            page_transition, is_primary_main_frame, is_in_fenced_frame_tree,
            sandbox_flags, has_user_gesture, initiating_origin,
            std::move(weak_initiator_document), out_factory);
  return true;
}

std::unique_ptr<content::VideoOverlayWindow>
ChromeContentBrowserClient::CreateWindowForVideoPictureInPicture(
    content::VideoPictureInPictureWindowController* controller) {
  return CreateVideoOverlayWindow(controller);
}

base::ScopedClosureRunner
ChromeContentBrowserClient::MaybeGetScopedPictureInPictureTucker(
    content::WebContents* web_contents) {
#if !BUILDFLAG(IS_ANDROID)
  if (PictureInPictureWindowManager::GetInstance()
          ->ShouldFileDialogTuckPictureInPicture(web_contents)) {
    // Make the `ScopedTuckPictureInPicture` share the same lifecycle as the
    // `ScopedClosureRunner`.
    auto tucker = std::make_unique<ScopedTuckPictureInPicture>();
    return base::ScopedClosureRunner(
        base::DoNothingWithBoundArgs(std::move(tucker)));
  }
#endif
  return base::ScopedClosureRunner();
}

media::PictureInPictureEventsInfo::AutoPipInfo
ChromeContentBrowserClient::GetAutoPipInfo(
    const content::WebContents& web_contents) const {
#if BUILDFLAG(IS_ANDROID)
  return media::PictureInPictureEventsInfo::AutoPipInfo();
#else
  auto* auto_pip_tab_helper =
      AutoPictureInPictureTabHelper::FromWebContents(&web_contents);
  return auto_pip_tab_helper ? auto_pip_tab_helper->GetAutoPipInfo()
                             : media::PictureInPictureEventsInfo::AutoPipInfo();
#endif  // BUILDFLAG(IS_ANDROID)
}

void ChromeContentBrowserClient::RegisterRendererPreferenceWatcher(
    content::BrowserContext* browser_context,
    mojo::PendingRemote<blink::mojom::RendererPreferenceWatcher> watcher) {
  Profile* profile = Profile::FromBrowserContext(browser_context);
  if (PrefWatcher* pref_watcher = PrefWatcher::Get(profile)) {
    pref_watcher->RegisterRendererPreferenceWatcher(std::move(watcher));
  }
}

// Static; handles rewriting Web UI URLs.
bool ChromeContentBrowserClient::HandleWebUI(
    GURL* url,
    content::BrowserContext* browser_context) {
  CHECK(browser_context, base::NotFatalUntil::M163);

  // Rewrite chrome://omnibox to chrome://omnibox-internals, keeping the path,
  // query, and fragment. This must happen before the internal debug pages check
  // below. HandleWebUIReverse() makes the new URL the displayed one.
  if (url->SchemeIs(content::kChromeUIScheme) &&
      url->host() == kLegacyOmniboxInternalsHost) {
    GURL::Replacements replacements;
    replacements.SetHostStr(chrome::kChromeUIOmniboxInternalsHost);
    *url = url->ReplaceComponents(replacements);
  }

  // Rewrite chrome://help to chrome://settings/help.
  if (url->SchemeIs(content::kChromeUIScheme) &&
      url->host() == chrome::kChromeUIHelpHost) {
    *url = ReplaceURLHostAndPath(*url, chrome::kChromeUISettingsHost,
                                 chrome::kChromeUIHelpHost);
  }

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)

  // Rewrite chrome://settings/addresses to chrome://settings/contactInfo.
  if (url->SchemeIs(content::kChromeUIScheme) &&
      url->host() == chrome::kChromeUISettingsHost &&
      (url->path() == chrome::kChromeUIAddressesPath)) {
    GURL::Replacements replacements;
    replacements.SetPathStr(chrome::kChromeUIContactInfoPath);
    *url = url->ReplaceComponents(replacements);
  }

  // Rewrite chrome://settings/searchEngines to chrome://settings/search.
  if (url->SchemeIs(content::kChromeUIScheme) &&
      url->host() == chrome::kChromeUISettingsHost &&
      (url->path() == chrome::kChromeUISearchEngineSettingsPath) &&
      base::FeatureList::IsEnabled(switches::kSearchSettingsUpdate)) {
    GURL::Replacements replacements;
    replacements.SetPathStr(chrome::kChromeUISearchSettingsPath);
    *url = url->ReplaceComponents(replacements);
  }

  if (features::IsSettingsRefresh2026Enabled() &&
      url->SchemeIs(content::kChromeUIScheme) &&
      url->host() == chrome::kChromeUISettingsHost) {
    static constexpr auto kSettingsRedirects =
        base::MakeFixedFlatMap<std::string_view, std::string_view>({
            {chrome::kPeopleSubPage, "/"},
            {chrome::kDefaultBrowserSubPage, "/"},
            {chrome::kOnStartupSubPage, chrome::kGeneralSubPage},
            {chrome::kDownloadsSubPage, chrome::kGeneralSubPage},
            {chrome::kSystemSubPage, chrome::kGeneralSubPage},
            {chrome::kResetSubPage, chrome::kGeneralSubPage},
            {chrome::kFontsSubPage, chrome::kAccessibilityFontSubPage},
        });
    const std::string_view sub_page =
        base::TrimString(url->path(), "/", base::TRIM_ALL);
    const auto it = kSettingsRedirects.find(sub_page);
    if (it != kSettingsRedirects.end()) {
      GURL::Replacements replacements;
      replacements.SetPathStr(it->second);
      *url = url->ReplaceComponents(replacements);
    }
  }
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(CHROME_ROOT_STORE_CERT_MANAGEMENT_UI)
  if (url->SchemeIs(content::kChromeUIScheme) &&
      url->host() == chrome::kChromeUISettingsHost &&
      url->path() == chrome::kChromeUICertificateRedirectPath) {
    *url = GURL(chrome::kChromeUICertificateManagerDialogURL);
  }
#endif  // BUILDFLAG(CHROME_ROOT_STORE_CERT_MANAGEMENT_UI)

  if (IsDisabledInternalWebUI(*url)) {
    GURL::Replacements replacements;
    std::string query("host=" + url->spec());
    replacements.SetQueryStr(query);
    *url = GURL(chrome::kChromeUIInternalDebugPagesDisabledURL)
               .ReplaceComponents(replacements);
  }

#if BUILDFLAG(IS_CHROMEOS)
  // Special case : in ChromeOS in Guest mode bookmarks and history are
  // disabled for security reasons. New tab page explains the reasons, so
  // we redirect user to new tab page.
  if (user_manager::UserManager::Get()->IsLoggedInAsGuest()) {
    if (url->SchemeIs(content::kChromeUIScheme) &&
        (url->DomainIs(chrome::kChromeUIBookmarksHost) ||
         url->DomainIs(chrome::kChromeUIHistoryHost))) {
      // Rewrite with new tab URL
      *url = chrome::ChromeUINewTabURLAsGURL();
    }
  }

  if (IsSystemFeatureURLDisabled(*url)) {
    *url = GURL(ash::kChromeUIAppDisabledURL);
    return true;
  }
#endif

  if (!ChromeWebUIControllerFactory::GetInstance()->UseWebUIForURL(
          browser_context, *url) &&
      !content::WebUIConfigMap::GetInstance().GetConfig(browser_context,
                                                        *url)) {
    return false;
  }

  return true;
}

#if BUILDFLAG(ENABLE_SMART_CARD)
content::SmartCardDelegate* ChromeContentBrowserClient::GetSmartCardDelegate() {
  if (!smart_card_delegate_) {
    smart_card_delegate_ = std::make_unique<ChromeOsSmartCardDelegate>();
  }
  return smart_card_delegate_.get();
}
#endif

bool ChromeContentBrowserClient::ShowPaymentHandlerWindow(
    content::BrowserContext* browser_context,
    const GURL& url,
    const std::optional<gfx::Size>& preferred_web_contents_size,
    base::OnceCallback<void(bool, int, int)> callback) {
#if BUILDFLAG(IS_ANDROID)
  if (base::FeatureList::IsEnabled(
          blink::features::kPaymentHandlerStaticCustomSize)) {
    // Android only uses the height; the sheet is always full width.
    payments::android::ShowPaymentHandlerWindow(
        url,
        preferred_web_contents_size
            ? std::make_optional(preferred_web_contents_size->height())
            : std::nullopt,
        std::move(callback));
    return true;
  }
  // Fall back to opening the window via ServiceTabLauncher.
  return false;
#else
  payments::PaymentRequestDisplayManagerFactory::GetInstance()
      ->GetForBrowserContext(browser_context)
      ->ShowPaymentHandlerWindow(url, preferred_web_contents_size,
                                 std::move(callback));
  return true;
#endif
}

// static
bool ChromeContentBrowserClient::HandleWebUIReverse(
    GURL* url,
    content::BrowserContext* browser_context) {
#if BUILDFLAG(CHROME_ROOT_STORE_CERT_MANAGEMENT_UI)
  // No need to actually reverse-rewrite the URL, but return true to update the
  // displayed URL when rewriting chrome://settings/certificates to
  // chrome://certificate-manager
  if (url->SchemeIs(content::kChromeUIScheme) &&
      url->host() == chrome::kChromeUICertificateManagerHost) {
    return true;
  }
#endif  // BUILDFLAG(CHROME_ROOT_STORE_CERT_MANAGEMENT_UI)

  // No need to actually reverse-rewrite the URL, but return true to update the
  // displayed URL when rewriting chrome://omnibox to
  // chrome://omnibox-internals.
  if (url->SchemeIs(content::kChromeUIScheme) &&
      url->host() == chrome::kChromeUIOmniboxInternalsHost) {
    return true;
  }

  // No need to actually reverse-rewrite the URL, but return true to update the
  // displayed URL when rewriting chrome://help to chrome://settings/help.
  return url->SchemeIs(content::kChromeUIScheme) &&
         url->host() == chrome::kChromeUISettingsHost;
}

void ChromeContentBrowserClient::AddExtraPart(
    std::unique_ptr<ChromeContentBrowserClientParts> part) {
  extra_parts_.push_back(std::move(part));
}

std::unique_ptr<HttpAuthCoordinator>
ChromeContentBrowserClient::CreateHttpAuthCoordinator() {
  return std::make_unique<HttpAuthCoordinator>();
}

scoped_refptr<safe_browsing::UrlCheckerDelegate>
ChromeContentBrowserClient::GetSafeBrowsingUrlCheckerDelegate(
    bool safe_browsing_enabled_for_profile,
    bool should_check_on_sb_disabled,
    const std::vector<std::string>& allowlist_domains) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);

  // Should not bypass safe browsing check if the check is for enterprise
  // lookup.
  if (!safe_browsing_enabled_for_profile && !should_check_on_sb_disabled) {
    return nullptr;
  }

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
  // |safe_browsing_service_| may be unavailable in tests.
  if (safe_browsing_service_ && !safe_browsing_url_checker_delegate_) {
    safe_browsing_url_checker_delegate_ =
        base::MakeRefCounted<safe_browsing::UrlCheckerDelegateImpl>(
            safe_browsing_service_->database_manager(),
            safe_browsing_service_->ui_manager());
  }
#endif

  // Update allowlist domains.
  if (safe_browsing_url_checker_delegate_) {
    safe_browsing_url_checker_delegate_->SetPolicyAllowlistDomains(
        allowlist_domains);
  }

  return safe_browsing_url_checker_delegate_;
}

safe_browsing::RealTimeUrlLookupServiceBase*
ChromeContentBrowserClient::GetUrlLookupService(
    content::BrowserContext* browser_context,
    bool is_enterprise_lookup_enabled,
    bool is_consumer_lookup_enabled) {
#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
  // |safe_browsing_service_| may be unavailable in tests.
  if (!safe_browsing_service_) {
    return nullptr;
  }
  Profile* profile = Profile::FromBrowserContext(browser_context);
  if (is_enterprise_lookup_enabled) {
    return safe_browsing::ChromeEnterpriseRealTimeUrlLookupServiceFactory::
        GetForProfile(profile);
  }
  if (is_consumer_lookup_enabled) {
    return safe_browsing::RealTimeUrlLookupServiceFactory::GetForProfile(
        profile);
  }
#endif
  return nullptr;
}

safe_browsing::AsyncCheckTracker*
ChromeContentBrowserClient::GetAsyncCheckTracker(
    const base::RepeatingCallback<content::WebContents*()>& wc_getter,
    bool is_enterprise_lookup_enabled,
    bool is_consumer_lookup_enabled,
    safe_browsing::hash_realtime_utils::HashRealTimeSelection
        hash_realtime_selection,
    content::FrameTreeNodeId frame_tree_node_id) {
#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
  content::WebContents* contents = wc_getter.Run();
  if (!contents || !safe_browsing_service_ ||
      !safe_browsing_service_->ui_manager()) {
    return nullptr;
  }
  if (is_enterprise_lookup_enabled) {
    // No async checks for enterprise real-time checks. URL filtering rules
    // need to be applied before the navigation is completed.
    return nullptr;
  }
  if (!is_consumer_lookup_enabled &&
      hash_realtime_selection ==
          safe_browsing::hash_realtime_utils::HashRealTimeSelection::kNone) {
    return nullptr;
  }
  if (prerender::ChromeNoStatePrefetchContentsDelegate::FromWebContents(
          contents) ||
      contents->IsPrerenderedFrame(frame_tree_node_id)) {
    return nullptr;
  }
  return safe_browsing::AsyncCheckTracker::GetOrCreateForWebContents(
      contents, safe_browsing_service_->ui_manager().get());
#else
  return nullptr;
#endif
}

void ChromeContentBrowserClient::ReportLegacyTechEvent(
    content::RenderFrameHost* render_frame_host,
    const std::string& type,
    const GURL& url,
    const GURL& frame_url,
    const std::string& filename,
    uint64_t line,
    uint64_t column,
    std::optional<content::LegacyTechCookieIssueDetails> cookie_issue_details) {
  WebContents* web_contents =
      WebContents::FromRenderFrameHost(render_frame_host);
  CHECK(web_contents, base::NotFatalUntil::M163);
  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());
  if (!profile) {
    return;
  }
  enterprise_reporting::LegacyTechService* service =
      enterprise_reporting::LegacyTechServiceFactory::GetForProfile(profile);
  if (!service) {
    return;
  }
  service->ReportEvent(type, url, frame_url, filename, line, column,
                       cookie_issue_details);
}

bool ChromeContentBrowserClient::CanAcceptUntrustedExchangesIfNeeded() {
  // We require --user-data-dir flag too so that no dangerous changes are made
  // in the user's regular profile.
  return base::CommandLine::ForCurrentProcess()->HasSwitch(
      switches::kUserDataDir);
}

void ChromeContentBrowserClient::OnNetworkServiceDataUseUpdate(
    content::GlobalRenderFrameHostId render_frame_host_id,
    int32_t network_traffic_annotation_id_hash,
    base::ByteSize recv_bytes,
    base::ByteSize sent_bytes) {
  task_manager::TaskManagerInterface::UpdateAccumulatedStatsNetworkForRoute(
      render_frame_host_id, recv_bytes, sent_bytes);
}

base::FilePath
ChromeContentBrowserClient::GetSandboxedStorageServiceDataDirectory() {
  if (!g_browser_process || !g_browser_process->profile_manager()) {
    return base::FilePath();
  }
  return g_browser_process->profile_manager()->user_data_dir();
}

bool ChromeContentBrowserClient::ShouldSandboxAudioService() {
  return IsAudioServiceSandboxEnabled();
}

bool ChromeContentBrowserClient::ShouldSandboxNetworkService() {
  return SystemNetworkContextManager::IsNetworkSandboxEnabled();
}

bool ChromeContentBrowserClient::ShouldRunOutOfProcessSystemDnsResolution() {
// This enterprise policy is supported on Android, but the feature will not be
// launched there.
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_ANDROID)
  // This is possibly called before `g_browser_process` is initialized.
  PrefService* local_state;
  if (g_browser_process) {
    local_state = g_browser_process->local_state();
  } else {
    local_state = ChromeFeatureListCreator::GetInstance()->local_state();
  }
  if (local_state && local_state->HasPrefPath(
                         prefs::kOutOfProcessSystemDnsResolutionEnabled)) {
    return local_state->GetBoolean(
        prefs::kOutOfProcessSystemDnsResolutionEnabled);
  }
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_ANDROID)

  return ContentBrowserClient::ShouldRunOutOfProcessSystemDnsResolution();
}

void ChromeContentBrowserClient::LogWebFeatureForCurrentPage(
    content::RenderFrameHost* render_frame_host,
    blink::mojom::WebFeature feature) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M163);
  page_load_metrics::MetricsWebContentsObserver::RecordFeatureUsage(
      render_frame_host, feature);
}

void ChromeContentBrowserClient::LogWebDXFeatureForCurrentPage(
    content::RenderFrameHost* render_frame_host,
    blink::mojom::WebDXFeature feature) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M163);
  page_load_metrics::MetricsWebContentsObserver::RecordFeatureUsage(
      render_frame_host, feature);
}

std::string ChromeContentBrowserClient::GetProduct() {
  return version_info::GetProductNameAndVersionForUserAgent();
}

std::string ChromeContentBrowserClient::GetUserAgent() {
  return embedder_support::GetUserAgent();
}

blink::UserAgentMetadata ChromeContentBrowserClient::GetUserAgentMetadata() {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M163);
  return embedder_support::GetUserAgentMetadata();
}

std::optional<gfx::ImageSkia> ChromeContentBrowserClient::GetProductLogo() {
  // This icon is available on Android, but adds 19KiB to the APK. Since it
  // isn't used on Android we exclude it to avoid bloat.
#if !BUILDFLAG(IS_ANDROID)
  return std::optional<gfx::ImageSkia>(
      *ui::ResourceBundle::GetSharedInstance().GetImageSkiaNamed(
          IDR_PRODUCT_LOGO_256));
#else
  return std::nullopt;
#endif
}

bool ChromeContentBrowserClient::IsBuiltinComponent(
    content::BrowserContext* browser_context,
    const url::Origin& origin) {
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  return ChromeContentBrowserClientExtensionsPart::IsBuiltinComponent(
      browser_context, origin);
#else
  return false;
#endif
}

void ChromeContentBrowserClient::StartRtcDiagnosticLogging(
    content::RenderFrameHost& frame_host,
    const base::Uuid& session_id,
    bool should_upload_on_stop,
    const base::flat_map<std::string, std::string>& metadata,
    base::OnceClosure callback) {
  rtc_diagnostic_logging::StartRtcDiagnosticLogging(
      frame_host, session_id, should_upload_on_stop, metadata,
      std::move(callback));
}

void ChromeContentBrowserClient::FinishRtcDiagnosticLogging(
    content::RenderFrameHost& frame_host,
    const base::flat_map<std::string, std::string>& metadata,
    base::OnceClosure callback) {
  rtc_diagnostic_logging::FinishRtcDiagnosticLogging(frame_host, metadata,
                                                     std::move(callback));
}

void ChromeContentBrowserClient::CancelRtcDiagnosticLogging(
    content::RenderFrameHost& frame_host,
    base::OnceClosure callback) {
  rtc_diagnostic_logging::CancelRtcDiagnosticLogging(frame_host,
                                                     std::move(callback));
}
bool ChromeContentBrowserClient::ShouldBlockRendererDebugURL(
    const GURL& url,
    content::BrowserContext* context,
    content::RenderFrameHost* render_frame_host) {
#if BUILDFLAG(ENABLE_DEVTOOLS_FRONTEND)
  // If devtools access is blocked for the page, debug URLs should also be
  // blocked for the page.
  Profile* profile = Profile::FromBrowserContext(context);
  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(render_frame_host);
  if (!DevToolsWindow::AllowDevToolsFor(profile, web_contents)) {
    return true;
  }
#endif

  // If the debug URL being visited is listed in the URLBlocklist policy it
  // should be blocked.
  PolicyBlocklistService* service =
      ChromePolicyBlocklistServiceFactory::GetForProfile(
          Profile::FromBrowserContext(context));
  using URLBlocklistState = policy::URLBlocklist::URLBlocklistState;
  URLBlocklistState blocklist_state = service->GetURLBlocklistState(url);
  return blocklist_state == URLBlocklistState::URL_IN_BLOCKLIST;
}

#if BUILDFLAG(IS_ANDROID)
content::ContentBrowserClient::WideColorGamutHeuristic
ChromeContentBrowserClient::GetWideColorGamutHeuristic() {
  if (display::HasForceDisplayColorProfile() &&
      display::GetForcedDisplayColorProfile() ==
          gfx::ColorSpace::CreateDisplayP3D65()) {
    return WideColorGamutHeuristic::kUseDisplay;
  }

  return WideColorGamutHeuristic::kNone;
}
#endif

base::flat_set<std::string>
ChromeContentBrowserClient::GetPluginMimeTypesWithExternalHandlers(
    content::BrowserContext* browser_context) {
  base::flat_set<std::string> mime_types;
#if BUILDFLAG(ENABLE_PLUGINS)
  auto map = PluginUtils::GetMimeTypeToExtensionIdMap(browser_context);
  for (const auto& pair : map) {
    mime_types.insert(pair.first);
  }
#endif
#if BUILDFLAG(ENABLE_PDF)
  mime_types.insert(pdf::kInternalPluginMimeType);
#endif
  return mime_types;
}

void ChromeContentBrowserClient::AugmentNavigationDownloadPolicy(
    content::RenderFrameHost* frame_host,
    bool user_gesture,
    blink::NavigationDownloadPolicy* download_policy) {
  subresource_filter::AugmentNavigationDownloadPolicy(frame_host, user_gesture,
                                                      download_policy);
}

void ChromeContentBrowserClient::GetMediaDeviceIDSalt(
    content::RenderFrameHost* rfh,
    const net::SiteForCookies& site_for_cookies,
    const blink::StorageKey& storage_key,
    base::OnceCallback<void(bool, const std::string&)> callback) {
  base::WeakPtr<content::BrowserContext> browser_context =
      rfh->GetBrowserContext()->GetWeakPtr();
  const std::string ephemeral_salt = browser_context->UniqueId();
  if (browser_context->ShutdownStarted()) {
    // Use a per-document ephemeral salt while shutting down.
    std::move(callback).Run(/*are_persistent_device_ids_allowed=*/false,
                            ephemeral_salt);
    return;
  }

  GURL url = rfh->GetLastCommittedURL();
  url::Origin top_frame_origin = rfh->GetMainFrame()->GetLastCommittedOrigin();
  const blink::StorageKey rfh_storage_key = rfh->GetStorageKey();

  // Persistent MediaDevice IDs are allowed iff cookies are allowed. A browser
  // context without cookie settings, e.g. TopChromeWebUIProfile, gets an
  // ephemeral salt.
  scoped_refptr<content_settings::CookieSettings> cookie_settings =
      CookieSettingsFactory::GetForProfile(
          Profile::FromBrowserContext(browser_context.get()));
  bool allowed = cookie_settings && cookie_settings->IsFullCookieAccessAllowed(
                                        url, site_for_cookies, top_frame_origin,
                                        net::CookieSettingOverrides(),
                                        storage_key.ToCookiePartitionKey());
  ChromeBrowsingDataModelDelegate::BrowsingDataAccessed(
      rfh, storage_key,
      ChromeBrowsingDataModelDelegate::StorageType::kMediaDeviceSalt, !allowed);
  // `rfh` (and `storage_key` if it references `rfh`) as well as
  // `browser_context` may have been destroyed (or started shutting down)
  // during `BrowsingDataAccessed()`.
  if (!allowed || !browser_context || browser_context->ShutdownStarted()) {
    // Use a per-document ephemeral salt.
    std::move(callback).Run(/*are_persistent_device_ids_allowed=*/false,
                            ephemeral_salt);
    return;
  }

  media_device_salt::MediaDeviceSaltService* salt_service =
      MediaDeviceSaltServiceFactory::GetForBrowserContext(
          browser_context.get());
  if (!salt_service) {
    // Use a session-scoped ephemeral salt when there is no salt service
    // (e.g. off-the-record profiles).
    std::move(callback).Run(/*are_persistent_device_ids_allowed=*/true,
                            ephemeral_salt);
    return;
  }

  salt_service->GetSalt(rfh_storage_key,
                        base::BindOnce(std::move(callback), allowed));
}

#if !BUILDFLAG(IS_ANDROID)
base::OnceClosure ChromeContentBrowserClient::FetchRemoteSms(
    content::WebContents* web_contents,
    const std::vector<url::Origin>& origin_list,
    base::OnceCallback<void(std::optional<std::vector<url::Origin>>,
                            std::optional<std::string>,
                            std::optional<content::SmsFetchFailureType>)>
        callback) {
  return ::FetchRemoteSms(web_contents, origin_list, std::move(callback));
}
#endif

std::optional<GURL>
ChromeContentBrowserClient::MaybeOverrideSourceURLForClipboardAccess(
    content::RenderFrameHost* render_frame_host,
    const GURL& original_url) {
#if BUILDFLAG(ENTERPRISE_DATA_CONTROLS)
  return enterprise_data_protection::MaybeOverrideSourceURLForClipboardAccess(
      render_frame_host, original_url);
#else
  return std::nullopt;
#endif  // BUILDFLAG(ENTERPRISE_DATA_CONTROLS)
}

content::BrowserContext* ChromeContentBrowserClient::GetUserBrowserContext(
    content::WebContents& web_contents) {
  // When the WebContents of a Top Chrome WebUI is in TopChromeWebUIProfile,
  // which is shared by the windows of all profiles, return its user profile.
  // Otherwise, this is the profile of the WebContents.
  if (Profile* user_profile = webui::GetUserProfile(&web_contents)) {
    return user_profile;
  }
  return web_contents.GetBrowserContext();
}

bool ChromeContentBrowserClient::IsClipboardPasteAllowed(
    content::RenderFrameHost* render_frame_host) {
  CHECK(render_frame_host, base::NotFatalUntil::M163);

  // Standard web pages must hold frame focus to read clipboard data,
  // preventing background tabs and subframes from scraping the clipboard.
  //
  // Trusted WebUI system apps (e.g., ChromeOS Files App), Isolated Web Apps,
  // and trusted local DevTools are exempted because they often invoke clipboard
  // commands via context menus, background UIs, or standalone windows where
  // the page lacks focus (including in automated browser tests).
  //
  // chrome-untrusted:// pages and untrusted DevTools frontends (such as remote
  // frontends and popups with untrusted openers) are not exempted: they render
  // untrustworthy content and must not get more clipboard access than a
  // standard web page with the same granted permission (see
  // docs/webui/chrome_untrusted.md), so they fall through to the frame focus
  // requirement below.
  content::RenderFrameHost* main_frame = render_frame_host->GetMainFrame();
  const bool is_focused_or_is_trusted_origin =
      IsClipboardFocusExempt(main_frame) || render_frame_host->IsFocused();

  // Paste requires either (1) user activation, ...
  if (WebContents::FromRenderFrameHost(render_frame_host)
          ->HasRecentInteraction()) {
    return true;
  }

  // (2) granted web permission, ...
  content::BrowserContext* browser_context =
      render_frame_host->GetBrowserContext();
  content::PermissionController* permission_controller =
      browser_context->GetPermissionController();
  blink::mojom::PermissionStatus status =
      permission_controller->GetPermissionStatusForCurrentDocument(
          content::PermissionDescriptorUtil::
              CreatePermissionDescriptorForPermissionType(
                  blink::PermissionType::CLIPBOARD_READ_WRITE),
          render_frame_host);
  if (status == blink::mojom::PermissionStatus::GRANTED &&
      is_focused_or_is_trusted_origin) {
    return true;
  }

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  // (3) origination directly from a Chrome extension, ...
  Profile* profile = Profile::FromBrowserContext(browser_context);
  CHECK(profile, base::NotFatalUntil::M163);
  auto* registry = extensions::ExtensionRegistry::Get(profile);
  const url::Origin& main_frame_origin = main_frame->GetLastCommittedOrigin();
  if (main_frame_origin.scheme() == extensions::kExtensionScheme) {
    return URLHasExtensionPermission(extensions::ProcessMap::Get(profile),
                                     registry, main_frame_origin.GetURL(),
                                     render_frame_host->GetProcess()->GetID(),
                                     APIPermissionID::kClipboardRead);
  }

  // or (4) origination from a process that at least might be running a
  // content script from an extension with the clipboardRead permission.
  // Note that we currently don't allow clipboard operations based just on user
  // script injections.
  extensions::ExtensionIdSet extension_ids = extensions::
      ScriptInjectionTracker::GetExtensionsThatRanContentScriptsInProcess(
          *render_frame_host->GetProcess());
  for (const auto& extension_id : extension_ids) {
    const Extension* extension =
        registry->enabled_extensions().GetByID(extension_id);
    if (extension && extension->permissions_data()->HasAPIPermission(
                         APIPermissionID::kClipboardRead)) {
      return true;
    }
  }
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

  return false;
}

bool ChromeContentBrowserClient::IsClipboardAllowedForServiceWorker(
    const url::Origin& origin) {
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  return extensions::ChromeContentBrowserClientExtensionsPart::
      IsClipboardAllowedForServiceWorker(origin);
#else
  return false;
#endif
}

#if BUILDFLAG(IS_CHROMEOS)
bool ChromeContentBrowserClient::CanUseFileSystemCustomData(
    const url::Origin& origin) const {
  static const base::NoDestructor<url::Origin> kFileManagerOrigin(
      url::Origin::Create(GURL(ash::file_manager::kChromeUIFileManagerURL)));
  return origin.IsSameOriginWith(*kFileManagerOrigin);
}
#endif

void ChromeContentBrowserClient::IsClipboardPasteAllowedByPolicy(
    const content::ClipboardEndpoint& source,
    const content::ClipboardEndpoint& destination,
    const ui::ClipboardMetadata& metadata,
    ClipboardPasteData clipboard_paste_data,
    IsClipboardPasteAllowedCallback callback) {
  if (destination.web_contents() &&
      glic::IsGlicGuest(destination.web_contents())) {
    glic::LogPasteAttempt(source, metadata);
    if (!glic::IsClipboardPasteAllowed(source, destination, metadata) ||
        glic::MaybeBlockPasteForRestrictedCopy(source, destination, metadata)) {
      std::move(callback).Run(std::nullopt);
      return;
    }
    callback = glic::WrapClipboardPasteAllowedCallback(
        source, destination, metadata, std::move(callback));
  }

#if BUILDFLAG(ENTERPRISE_DATA_CONTROLS)
  enterprise_data_protection::PasteAllowedRequest::StartPasteAllowedRequest(
      source, destination, metadata, std::move(clipboard_paste_data),
      std::move(callback));
#else
  std::move(callback).Run(std::move(clipboard_paste_data));
#endif  // BUILDFLAG(ENTERPRISE_DATA_CONTROLS)
}

void ChromeContentBrowserClient::IsClipboardCopyAllowedByPolicy(
    const content::ClipboardEndpoint& source,
    const ui::ClipboardMetadata& metadata,
    const ClipboardPasteData& data,
    IsClipboardCopyAllowedCallback callback) {
  callback =
      glic::WrapClipboardCopyAllowedCallback(source, data, std::move(callback));

#if BUILDFLAG(ENTERPRISE_DATA_CONTROLS)
  enterprise_data_protection::IsClipboardCopyAllowedByPolicy(
      source, metadata, data, std::move(callback));
#else
  std::u16string replacement_data;
  ClipboardRestrictionService* service =
      ClipboardRestrictionServiceFactory::GetInstance()->GetForBrowserContext(
          source.browser_context());
  GURL url = source.data_transfer_endpoint() &&
                     source.data_transfer_endpoint()->IsUrlType() &&
                     source.data_transfer_endpoint()->GetURL()
                 ? *source.data_transfer_endpoint()->GetURL()
                 : GURL();
  if (service->IsUrlAllowedToCopy(std::move(url), metadata.size.value_or(0),
                                  &replacement_data)) {
    std::move(callback).Run(metadata.format_type, data, std::nullopt);
  } else {
    std::move(callback).Run(metadata.format_type, data,
                            std::move(replacement_data));
  }
#endif  // BUILDFLAG(ENTERPRISE_DATA_CONTROLS) && !BUILDFLAG(IS_ANDROID)
}

bool ChromeContentBrowserClient::IsDragAllowedByPolicy(
    const content::ClipboardEndpoint& source,
    const content::DropData& drop_data) {
#if BUILDFLAG(ENTERPRISE_DATA_CONTROLS)
  return enterprise_data_protection::IsDragAllowedByPolicy(source, drop_data);
#else
  return true;
#endif  // BUILDFLAG(ENTERPRISE_DATA_CONTROLS)
}

void ChromeContentBrowserClient::CheckFileChooserFilesAllowedByPolicy(
    content::RenderFrameHost* render_frame_host,
    std::vector<blink::mojom::FileChooserFileInfoPtr> files,
    blink::mojom::FileChooserParams_Mode mode,
    CheckFileChooserFilesAllowedCallback callback) {
#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
  enterprise_data_protection::CheckFileChooserFilesAllowedByPolicy(
      render_frame_host, std::move(files), mode, std::move(callback));
#else
  std::move(callback).Run(std::move(files));
#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
}

#if BUILDFLAG(ENABLE_VR)
content::XrIntegrationClient*
ChromeContentBrowserClient::GetXrIntegrationClient() {
  if (!xr_integration_client_) {
    xr_integration_client_ = std::make_unique<vr::ChromeXrIntegrationClient>(
        base::PassKey<ChromeContentBrowserClient>());
  }
  return xr_integration_client_.get();
}
#endif  // BUILDFLAG(ENABLE_VR)

bool ChromeContentBrowserClient::
    ShouldInheritCrossOriginEmbedderPolicyImplicitly(const GURL& url) {
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  return url.SchemeIs(extensions::kExtensionScheme);
#else
  return false;
#endif
}

bool ChromeContentBrowserClient::
    ShouldServiceWorkerInheritPolicyContainerFromCreator(const GURL& url) {
  if (url.SchemeIsLocal()) {
    return true;
  }
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  return url.SchemeIs(extensions::kExtensionScheme);
#else
  return false;
#endif
}

bool ChromeContentBrowserClient::
    ShouldServiceWorkerRequireForegroundPriorityDuringStartup(
        const GURL& script_url) {
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  // Extension service workers are frequently started headlessly to service
  // events (e.g. the webRequest/declarativeNetRequest APIs) with no controllee
  // or other foreground signal. Give their render process foreground priority
  // while the worker starts so it does not starve at background priority (which
  // maps to EcoQoS on Windows) and miss its start timeout
  // (crbug.com/484218883).
  return base::FeatureList::IsEnabled(
             features::kServiceWorkerForegroundOnExtensionStartup) &&
         script_url.SchemeIs(extensions::kExtensionScheme);
#else
  return false;
#endif
}

void ChromeContentBrowserClient::
    GrantAdditionalRequestPrivilegesToWorkerProcess(int child_id,
                                                    const GURL& script_url) {
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
  // IWA Service Workers need to be explicitly granted access to their origin
  // because isolated-app: isn't a web-safe scheme that can be accessed by
  // default.
  if (IsIsolatedWebAppUrl(script_url)) {
    ChildProcessSecurityPolicy::GetInstance()->GrantRequestOrigin(
        child_id, url::Origin::Create(script_url));
  }
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  if (base::FeatureList::IsEnabled(
          extensions_features::kComponentExtensionAllowWorkerChromeResources) &&
      script_url.SchemeIs(extensions::kExtensionScheme)) {
    content::RenderProcessHost* process =
        content::RenderProcessHost::FromID(child_id);
    extensions::ExtensionRegistry* registry =
        extensions::ExtensionRegistry::Get(
            Profile::FromBrowserContext(process->GetBrowserContext()));
    const extensions::Extension* extension =
        registry->enabled_extensions().GetExtensionOrAppByURL(script_url);
    if (extension) {
      auto* policy = content::ChildProcessSecurityPolicy::GetInstance();
      for (const url::Origin& origin : extensions::GetAllowedWebUIOrigins(
               *extension, extensions::WebUIOriginUse::kWorker)) {
        policy->GrantRequestOrigin(child_id, origin);
      }
    }
  }
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)
}

content::ContentBrowserClient::LocalNetworkAccessRequestPolicyOverride
ChromeContentBrowserClient::ShouldOverrideLocalNetworkAccessRequestPolicy(
    content::BrowserContext* browser_context,
    const url::Origin& origin) {
#if BUILDFLAG(IS_ANDROID)
  if (base::android::device_info::is_automotive()) {
    return content::ContentBrowserClient::
        LocalNetworkAccessRequestPolicyOverride::kBlockInsteadOfWarn;
  }
#endif

  Profile* profile = Profile::FromBrowserContext(browser_context);

  // The opt-out preference below is only registered for profiles that support
  // enterprise policies. Skip the check for profiles that do not support them.
  if (profile->GetProfilePolicyConnector() &&
      profile->GetPrefs()->GetBoolean(
          prefs::kManagedLocalNetworkAccessRestrictionsTemporaryOptOut)) {
    return content::ContentBrowserClient::
        LocalNetworkAccessRequestPolicyOverride::kWarnInsteadOfBlock;
  }

  return content::ContentBrowserClient::
      LocalNetworkAccessRequestPolicyOverride::kDefault;
}

bool ChromeContentBrowserClient::IsJitDisabledForSite(
    content::BrowserContext* browser_context,
    const GURL& site_url) {
  Profile* profile = Profile::FromBrowserContext(browser_context);
  auto* map = HostContentSettingsMapFactory::GetForProfile(profile);
  // Special case to determine if any policy is set.
  if (map && site_url.is_empty()) {
    return map->GetDefaultContentSetting(ContentSettingsType::JAVASCRIPT_JIT,
                                         nullptr) == CONTENT_SETTING_BLOCK;
  }

  // Only disable JIT for schemes that might actually load web content. This
  // enables JIT for schemes such as chrome:// and chrome-untrusted://.
  auto* policy = ChildProcessSecurityPolicy::GetInstance();
  if (!policy->IsWebSafeScheme(site_url.GetScheme())) {
    return false;
  }

  return (map && map->GetContentSetting(site_url, site_url,
                                        ContentSettingsType::JAVASCRIPT_JIT) ==
                     CONTENT_SETTING_BLOCK);
}

bool ChromeContentBrowserClient::AreV8OptimizationsEnabledForSite(
    content::BrowserContext* browser_context,
    const std::optional<base::SafeRef<content::ProcessSelectionUserData>>&
        process_selection_user_data,
    const GURL& site_url) {
  // Only disable optimizations for schemes that might actually load web
  // content. This check enables v8-optimization for schemes such as chrome://
  // and chrome-untrusted://.
  auto* policy = ChildProcessSecurityPolicy::GetInstance();
  if (!site_url.is_empty() && !policy->IsWebSafeScheme(site_url.GetScheme())) {
    return true;
  }

  Profile* profile = Profile::FromBrowserContext(browser_context);
  auto* map = HostContentSettingsMapFactory::GetForProfile(profile);
  if (!map) {
    return true;
  }

  if (site_url.is_empty()) {
    // An empty `site_url` is provided when creating unlocked
    // processes without site isolation (example: Android). In that case, allow
    // V8 optimizations according to the default content setting. Site
    // familiarity or site-specific settings cannot be considered here, because
    // the process will be shared among many sites.
    return map->GetDefaultContentSetting(
               ContentSettingsType::JAVASCRIPT_OPTIMIZER, nullptr) !=
           CONTENT_SETTING_BLOCK;
  }

  content_settings::SettingInfo content_setting_info;
  ContentSetting site_content_setting = map->GetContentSetting(
      site_url, site_url, ContentSettingsType::JAVASCRIPT_OPTIMIZER,
      &content_setting_info);

  content_settings::ProviderType default_content_setting_provider;
  map->GetDefaultContentSetting(ContentSettingsType::JAVASCRIPT_OPTIMIZER,
                                &default_content_setting_provider);
  auto default_content_setting_source =
      content_settings::GetSettingSourceFromProviderType(
          default_content_setting_provider);

  // `default_javascript_optimizer_setting` is determined based on the user's
  // selection in chrome://settings, whether the site-familiarity-feature is
  // enabled, and enterprise policy. `default_javascript_optimizer_setting`
  // ignores content setting exceptions. "Disable v8 optimizers for unfamiliar
  // sites" cannot be applied via content-setting exceptions or enterprise
  // policy; it can only be enabled globally via
  // `default_javascript_optimizer_setting`.
  JavascriptOptimizerSetting default_javascript_optimizer_setting =
      site_protection::ComputeDefaultJavascriptOptimizerSetting(profile);
  // Invariant guaranteed by ComputeDefaultJavascriptOptimizerSetting().
  CHECK(default_javascript_optimizer_setting !=
            JavascriptOptimizerSetting::kBlockedForUnfamiliarSites ||
        default_content_setting_source ==
            content_settings::SettingSource::kUser);

  if (default_javascript_optimizer_setting !=
          JavascriptOptimizerSetting::kBlockedForUnfamiliarSites ||
      site_protection::IsV8OptimizerBlockingDryRun(profile)) {
    // If site familiarity is turned off or we are in dry-run mode, use content
    // settings to set v8 optimization. Use `site_content_setting` to honor
    // exceptions for specific sites over a default policy that applies to all
    // sites.
    return site_content_setting == CONTENT_SETTING_ALLOW;
  }

  if (content_setting_info.primary_pattern !=
          ContentSettingsPattern::Wildcard() ||
      content_setting_info.secondary_pattern !=
          ContentSettingsPattern::Wildcard()) {
    // There is a site-specific rule. The rule has precedence over
    // kBlockedForUnfamiliarSites.
    return site_content_setting == CONTENT_SETTING_ALLOW;
  }

  // At this point, "block for unfamiliar sites" is turned on, and site-specific
  // exceptions have been handled by the Wildcard() check above, so
  // `site_content_setting` must reflect the default content setting. Enforce
  // that "block for unfamiliar sites" can only be turned on when that default
  // content setting is set to "Allow". If it was set to "Blocked",
  // default_javascript_optimizer_setting would have also been "Blocked" rather
  // than "Blocked for unfamiliar sites".
  CHECK_EQ(site_content_setting, CONTENT_SETTING_ALLOW);

  const site_protection::SiteFamiliarityProcessSelectionUserData*
      site_familiarity_user_data = nullptr;
  if (process_selection_user_data) {
    site_familiarity_user_data =
        site_protection::SiteFamiliarityProcessSelectionUserData::
            FromProcessSelectionUserData(*process_selection_user_data);
  }

  // Lookup site-familiarity previously computed for this navigation by
  // SiteFamiliarityProcessSelectionDeferringCondition.
  // For now, enable v8 optimizations if there is no site_familiarity_user_data.
  // This might be called when creating a SiteInstance and process for a new
  // speculative RenderFrameHost, when the navigation is just starting and site
  // familiarity hasn't been computed yet. When the navigation receives a
  // response, this will be called a second time to determine the final
  // SiteInstance and process, and site familiarity should be available then.
  // TODO(https://issues.chromium.org/452130797): Determine desired behavior
  // for speculative RenderFrameHosts.
  return !site_familiarity_user_data ||
         site_familiarity_user_data->is_site_familiar();
}

bool ChromeContentBrowserClient::DisallowV8FeatureFlagOverridesForSite(
    const GURL& site_url) {
  return IsWebUIBundledCodeCacheEnabledForSite(site_url);
}

ukm::UkmService* ChromeContentBrowserClient::GetUkmService() {
  return g_browser_process->GetMetricsServicesManager()->GetUkmService();
}

blink::mojom::OriginTrialsSettingsPtr
ChromeContentBrowserClient::GetOriginTrialsSettings() {
  return g_browser_process->GetOriginTrialsSettingsStorage()->GetSettings();
}

void ChromeContentBrowserClient::OnKeepaliveRequestStarted(
    content::BrowserContext* context) {
#if !BUILDFLAG(IS_ANDROID)
  DVLOG(1) << "OnKeepaliveRequestStarted: " << num_keepalive_requests_
           << " ==> " << num_keepalive_requests_ + 1;
  ++num_keepalive_requests_;
  CHECK_GT(num_keepalive_requests_, 0u, base::NotFatalUntil::M163);

  // When both features are enabled, FetchKeepAliveProcessManager handles the
  // shutdown keepalive and FetchKeepaliveDurationSecondsOnShutdown policy.
  if (base::FeatureList::IsEnabled(
          blink::features::kKeepAliveInBrowserMigration) &&
      base::FeatureList::IsEnabled(features::kKeepAliveBrowserProcessAlive)) {
    return;
  }

  if (!context) {
    // We somehow failed to associate the request and the BrowserContext. Bail
    // out.
    return;
  }

  const auto now = base::TimeTicks::Now();
  const auto timeout = GetKeepaliveTimerTimeout(context);
  keepalive_deadline_ = std::max(keepalive_deadline_, now + timeout);
  if (keepalive_deadline_ > now && !keepalive_timer_.IsRunning()) {
    if (!KeepAliveRegistry::GetInstance()->IsShuttingDown() &&
        !browser_shutdown::HasShutdownStarted()) {
      DVLOG(1) << "Starting a keepalive timer(" << timeout.InSecondsF()
               << " seconds)";
      keepalive_timer_.Start(
          FROM_HERE, keepalive_deadline_ - now,
          base::BindOnce(
              &ChromeContentBrowserClient::OnKeepaliveTimerFired,
              weak_factory_.GetWeakPtr(),
              std::make_unique<ScopedKeepAlive>(
                  KeepAliveOrigin::BROWSER, KeepAliveRestartOption::DISABLED)));
    } else {
      DVLOG(1) << "Keepalive timer not started as browser is shutting down";
    }
  }
#endif  // !BUILDFLAG(IS_ANDROID)
}

void ChromeContentBrowserClient::OnKeepaliveRequestFinished() {
#if !BUILDFLAG(IS_ANDROID)
  CHECK_GT(num_keepalive_requests_, 0u, base::NotFatalUntil::M163);
  DVLOG(1) << "OnKeepaliveRequestFinished: " << num_keepalive_requests_
           << " ==> " << num_keepalive_requests_ - 1;
  --num_keepalive_requests_;
  if (num_keepalive_requests_ == 0 && keepalive_timer_.IsRunning()) {
    if (content::BrowserThread::IsThreadInitialized(
            content::BrowserThread::UI) &&
        !content::BrowserMainRunner::ExitedMainMessageLoop()) {
      // Defer stopping `keepalive_timer_` (which drops its `ScopedKeepAlive`)
      // while the main loop is running, so `BrowserProcessImpl::Unpin()` cannot
      // synchronously pump a nested run loop inside `~KeepAliveURLLoader()`.
      content::GetUIThreadTaskRunner({})->PostTask(
          FROM_HERE, base::BindOnce(
                         [](base::WeakPtr<ChromeContentBrowserClient> client) {
                           if (client && client->num_keepalive_requests_ == 0) {
                             DVLOG(1) << "Stopping the keepalive timer";
                             client->keepalive_timer_.Stop();
                           }
                         },
                         weak_factory_.GetWeakPtr()));
    } else {
      // Once the main loop has exited (or in tests without a UI thread), a
      // posted UI task will not run, so stop the timer directly.
      DVLOG(1) << "Stopping the keepalive timer";
      keepalive_timer_.Stop();
    }
  }
#endif  // !BUILDFLAG(IS_ANDROID)
}

base::ScopedClosureRunner
ChromeContentBrowserClient::AcquireFetchKeepAliveRequestHold(
    content::BrowserContext& browser_context) {
#if !BUILDFLAG(IS_ANDROID)
  if (!base::FeatureList::IsEnabled(features::kKeepAliveBrowserProcessAlive)) {
    return base::ScopedClosureRunner();
  }
  Profile* profile = Profile::FromBrowserContext(&browser_context);
  if (!profile) {
    return base::ScopedClosureRunner();
  }
  if (!fetch_keepalive_process_manager_) {
    fetch_keepalive_process_manager_ =
        std::make_unique<FetchKeepAliveProcessManager>();
  }
  return fetch_keepalive_process_manager_->AcquireHoldForRequest(*profile);
#else
  return base::ScopedClosureRunner();
#endif  // !BUILDFLAG(IS_ANDROID)
}

void ChromeContentBrowserClient::SuppressXSLTDeprecationBanner(
    content::RenderFrameHost* render_frame_host) {
  Profile* profile =
      Profile::FromBrowserContext(render_frame_host->GetBrowserContext());
  if (!profile) {
    return;
  }
  // Intentionally not scoped to the document's origin: the user asked not to
  // see this banner again anywhere. Changing the pref triggers a WebPreferences
  // update (see PrefWatcher), so already-open renderers pick it up too.
  profile->GetPrefs()->SetBoolean(prefs::kXSLTDeprecationBannerSuppressed,
                                  true);
}

#if BUILDFLAG(IS_MAC)
bool ChromeContentBrowserClient::SetupEmbedderSandboxParameters(
    sandbox::mojom::Sandbox sandbox_type,
    sandbox::SandboxSerializer* serializer) {
  if (sandbox_type == sandbox::mojom::Sandbox::kSpeechRecognition) {
    base::FilePath soda_component_path = speech::GetSodaDirectory();
    CHECK(!soda_component_path.empty());
    CHECK(serializer->SetParameter(sandbox::policy::kParamSodaComponentPath,
                                   soda_component_path.value()));

    base::FilePath soda_language_pack_path =
        speech::GetSodaLanguagePacksDirectory();
    CHECK(!soda_language_pack_path.empty());
    CHECK(serializer->SetParameter(sandbox::policy::kParamSodaLanguagePackPath,
                                   soda_language_pack_path.value()));
    return true;
  }
#if BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)
  if (sandbox_type == sandbox::mojom::Sandbox::kScreenAI) {
    // ScreenAI service needs read access to ScreenAI component binary path to
    // load it.
    base::FilePath screen_ai_binary_path =
        screen_ai::ScreenAIInstallState::GetInstance()
            ->get_component_binary_path();
    if (screen_ai_binary_path.empty()) {
      VLOG(1) << "Screen AI component not found.";
      return false;
    }
    return serializer->SetParameter(
        sandbox::policy::kParamScreenAiComponentPath,
        screen_ai_binary_path.value());
  }
#endif  // BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)
#if BUILDFLAG(ENABLE_ON_DEVICE_TRANSLATION)
  if (sandbox_type == sandbox::mojom::Sandbox::kOnDeviceTranslation) {
    auto translatekit_binary_path =
        on_device_translation::ComponentManager::GetInstance()
            .GetTranslateKitComponentPath();
    if (translatekit_binary_path.empty()) {
      VLOG(1) << "TranslationKit component not found.";
      return false;
    }
    return serializer->SetParameter(
        sandbox::policy::kParamTranslatekitComponentPath,
        translatekit_binary_path.value());
  }
#endif  // BUILDFLAG(ENABLE_ON_DEVICE_TRANSLATION)

  return false;
}

#endif  // BUILDFLAG(IS_MAC)

void ChromeContentBrowserClient::GetHyphenationDictionary(
    base::OnceCallback<void(const base::FilePath&)> callback) {
#if BUILDFLAG(USE_MINIKIN_HYPHENATION) && !BUILDFLAG(IS_ANDROID)
  // Chrome for Testing bundles hyphenation dictionaries however, if the
  // component updater is disabled (which is commonly the case with test
  // automation frameworks), the hyphenation dictionaries directory is never
  // initialized. To work around this, provide the well known hyphenation
  // directory here bypassing the disabled component installer.
#if BUILDFLAG(CHROME_FOR_TESTING)
  if (base::CommandLine::ForCurrentProcess()->HasSwitch(
          switches::kDisableComponentUpdate)) {
    base::FilePath dir;
    if (base::PathService::Get(base::DIR_EXE, &dir)) {
      dir = dir.AppendASCII("hyphen-data");
      std::move(callback).Run(dir);
      return;
    }
  }
#endif  // BUILDFLAG(CHROME_FOR_TESTING)

  component_updater::HyphenationComponentInstallerPolicy::
      GetHyphenationDictionary(std::move(callback));
#endif
}

bool ChromeContentBrowserClient::HasErrorPage(int http_status_code) {
  // Use an internal error page, if we have one for the status code.
  return error_page::LocalizedError::HasStrings(
      error_page::Error::kHttpErrorDomain, http_status_code);
}

std::unique_ptr<content::webid::DialogController>
ChromeContentBrowserClient::CreateIdentityRequestDialogController(
    content::WebContents* web_contents) {
  return std::make_unique<webid::ChromeDialogController>(web_contents);
}

std::unique_ptr<content::DigitalIdentityProvider>
ChromeContentBrowserClient::CreateDigitalIdentityProvider() {
#if BUILDFLAG(IS_ANDROID)
  return std::make_unique<DigitalIdentityProviderAndroid>();
#else
  return std::make_unique<DigitalIdentityProviderDesktop>();
#endif
}

#if BUILDFLAG(IS_ANDROID)
std::unique_ptr<content::NativeIdpFetcher>
ChromeContentBrowserClient::CreateNativeIdpFetcher(
    const url::Origin& idp_origin) {
  return std::make_unique<chrome::AndroidNativeIdpFetcher>(idp_origin);
}
#endif

bool ChromeContentBrowserClient::SuppressDifferentOriginSubframeJSDialogs(
    content::BrowserContext* browser_context) {
  Profile* profile = Profile::FromBrowserContext(browser_context);
  if (!profile->GetPrefs()->GetBoolean(
          prefs::kSuppressDifferentOriginSubframeJSDialogs)) {
    return false;
  }
  return ContentBrowserClient::SuppressDifferentOriginSubframeJSDialogs(
      browser_context);
}

bool ChromeContentBrowserClient::IsFindInPageDisabledForOrigin(
    const url::Origin& origin) {
#if BUILDFLAG(ENABLE_PDF)
  // For PDF viewing with the PPAPI-free PDF Viewer, find-in-page should only
  // display results from the PDF content, and not from the UI.
  return IsPdfExtensionOrigin(origin);
#else
  return false;
#endif
}

std::unique_ptr<content::AnchorElementPreconnectDelegate>
ChromeContentBrowserClient::CreateAnchorElementPreconnectDelegate(
    content::RenderFrameHost& render_frame_host) {
  return std::make_unique<AnchorElementPreloader>(render_frame_host);
}

std::unique_ptr<content::PrefetchServiceDelegate>
ChromeContentBrowserClient::CreatePrefetchServiceDelegate(
    content::BrowserContext* browser_context) {
  // TopChromeWebUIProfile only hosts Top Chrome WebUIs, which do not prefetch,
  // and does not have the prefs that the delegate depends on.
  if (Profile::FromBrowserContext(browser_context)->IsTopChromeWebUIProfile()) {
    return nullptr;
  }
  return std::make_unique<ChromePrefetchServiceDelegate>(browser_context);
}

std::unique_ptr<content::PrerenderWebContentsDelegate>
ChromeContentBrowserClient::CreatePrerenderWebContentsDelegate() {
  return std::make_unique<PrerenderWebContentsDelegateImpl>();
}

void ChromeContentBrowserClient::OnWebContentsCreated(
    content::WebContents* web_contents) {
  // NOTE: Please don't add additional code to this method - attaching universal
  // WebContentsObservers goes through the separate function, to ensure that the
  // (rare) additions of universal helpers are code reviewed by separate OWNERS.
  AttachUniversalWebContentsObservers(web_contents);
}

#if !BUILDFLAG(IS_ANDROID)
// static
base::TimeDelta ChromeContentBrowserClient::GetKeepaliveTimerTimeout(
    content::BrowserContext* context) {
  Profile* profile = Profile::FromBrowserContext(context);
  PrefService* prefs = profile->GetPrefs();
  if (!prefs) {
    return base::TimeDelta();
  }

  const int seconds =
      prefs->GetInteger(prefs::kFetchKeepaliveDurationOnShutdown);
  // The preference is set only be the corresponding enterprise policy, and
  // we have minimum/maximum values on it.
  CHECK_LE(0, seconds, base::NotFatalUntil::M163);
  CHECK_LE(seconds, 5, base::NotFatalUntil::M163);
  return base::Seconds(seconds);
}

void ChromeContentBrowserClient::OnKeepaliveTimerFired(
    std::unique_ptr<ScopedKeepAlive> keep_alive_handle) {
  const auto now = base::TimeTicks::Now();
  const auto then = keepalive_deadline_;
  if (now < then) {
    keepalive_timer_.Start(
        FROM_HERE, then - now,
        base::BindOnce(&ChromeContentBrowserClient::OnKeepaliveTimerFired,
                       weak_factory_.GetWeakPtr(),
                       std::move(keep_alive_handle)));
  }
}
#endif

bool ChromeContentBrowserClient::ShouldPreconnectNavigation(
    content::RenderFrameHost* render_frame_host) {
  content::BrowserContext* browser_context =
      render_frame_host->GetBrowserContext();
  if (prefetch::IsSomePreloadingEnabled(
          *Profile::FromBrowserContext(browser_context)->GetPrefs()) !=
      content::PreloadingEligibility::kEligible) {
    return false;
  }
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  // An extension could be blocking connections for privacy reasons, so skip
  // optimization if an extension may block or redirect the navigation. Check
  // `MayHaveProxiesForFrame` before querying the feature flag to avoid
  // activating the trial on unaffected navigations.
  const auto* web_request_api =
      extensions::BrowserContextKeyedAPIFactory<extensions::WebRequestAPI>::Get(
          browser_context);
  if (!web_request_api) {
    return false;
  }
  if (web_request_api->MayHaveProxiesForFrame(render_frame_host)) {
    return base::FeatureList::IsEnabled(
               features::kOptimizeWebRequestProxyForNavigationPreconnect) &&
           !web_request_api->MayBlockRequestsForFrame(render_frame_host);
  }
#endif
  return true;
}

bool ChromeContentBrowserClient::ShouldDisableOriginAgentClusterDefault(
    content::BrowserContext* browser_context) {
  // The enterprise policy for kOriginAgentClusterDefaultEnabled defaults to
  // true to defer to Chromium's decision. If it is set to false, it should
  // override Chromium's decision and use site-keyed agent clusters by default
  // instead.
  return !Profile::FromBrowserContext(browser_context)
              ->GetPrefs()
              ->GetBoolean(prefs::kOriginAgentClusterDefaultEnabled);
}

content::mojom::AlternativeErrorPageOverrideInfoPtr
ChromeContentBrowserClient::GetAlternativeErrorPageOverrideInfo(
    content::NavigationHandle& navigation_handle,
    content::RenderFrameHost* render_frame_host,
    content::BrowserContext* browser_context,
    int32_t error_code) {
  const GURL& url = navigation_handle.GetURL();
  if (auto enterprise_error_info =
          enterprise_net::GetEnterpriseProxyErrorPageInfo(navigation_handle,
                                                          browser_context)) {
    return enterprise_error_info;
  }

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
  if (navigation_handle.IsInPrimaryMainFrame() &&
      content::AreIsolatedWebAppsEnabled(browser_context) &&
      IsIsolatedWebAppUrl(url)) {
    content::mojom::AlternativeErrorPageOverrideInfoPtr
        alternative_error_page_override_info =
            web_app::MaybeGetIsolatedWebAppErrorPageInfo(
                url, render_frame_host, browser_context, error_code);
    if (alternative_error_page_override_info) {
      alternative_error_page_override_info->alternative_error_page_params.Set(
          error_page::kOverrideErrorPage, base::Value(true));
      return alternative_error_page_override_info;
    }
  }
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)

  if (navigation_handle.IsInPrimaryMainFrame() &&
      error_code == net::ERR_INTERNET_DISCONNECTED) {
    content::mojom::AlternativeErrorPageOverrideInfoPtr
        alternative_error_page_override_info = web_app::GetOfflinePageInfo(
            url, render_frame_host, browser_context);
    if (alternative_error_page_override_info) {
      // Use the alternative error page dictionary to override the error page.
      alternative_error_page_override_info->alternative_error_page_params.Set(
          error_page::kOverrideErrorPage, base::Value(true));
      web_app::TrackOfflinePageVisibility(navigation_handle);
      return alternative_error_page_override_info;
    }
  }

#if BUILDFLAG(IS_CHROMEOS)
  using PortalState = chromeos::network_config::mojom::PortalState;
  auto portal_state = ash::network_health::NetworkHealthManager::GetInstance()
                          ->helper()
                          ->WiFiPortalState();
  if (portal_state != PortalState::kUnknown) {
    auto alternative_error_page_override_info =
        content::mojom::AlternativeErrorPageOverrideInfo::New();
    bool is_portal_state = portal_state == PortalState::kPortal ||
                           portal_state == PortalState::kPortalSuspected;
    // Use the alternative error page dictionary to provide additional
    // suggestions in the default error page.
    alternative_error_page_override_info->alternative_error_page_params.Set(
        error_page::kOverrideErrorPage, base::Value(false));
    alternative_error_page_override_info->alternative_error_page_params.Set(
        error_page::kIsPortalStateKey, base::Value(is_portal_state));
    return alternative_error_page_override_info;
  }
#endif

  return nullptr;
}

bool ChromeContentBrowserClient::ShouldSendOutermostOriginToRenderer(
    const url::Origin& outermost_origin) {
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  // We only want to send the outermost origin if it is an extension scheme.
  // We do not send the outermost origin to every renderer to avoid leaking
  // additional information into the renderer about the embedder. For
  // extensions though this is required for the way content injection API
  // works. We do not want one extension injecting content into the context
  // of another extension.
  return outermost_origin.scheme() == extensions::kExtensionScheme;
#else
  return false;
#endif
}

bool ChromeContentBrowserClient::IsFileSystemURLNavigationAllowed(
    content::BrowserContext* browser_context,
    const GURL& url) {
#if BUILDFLAG(ENABLE_PLATFORM_APPS)
  // filesystem: URLs for Chrome Apps are in the following format:
  // `filesystem:chrome-extension://<extension-id>/...`
  if (!url.SchemeIsFileSystem()) {
    return false;
  }
  // Once converted into an origin, we expect the following:
  // scheme() is chrome-extension: (filesystem: is automatically discarded)
  // host() is the extension-id
  const url::Origin origin = url::Origin::Create(url);
  if (origin.scheme() == extensions::kExtensionScheme) {
    const Extension* extension =
        extensions::ExtensionRegistry::Get(browser_context)
            ->enabled_extensions()
            .GetByID(origin.host());
    CHECK(extension, base::NotFatalUntil::M163);
    return extension->is_platform_app();
  }
#endif  // BUILDFLAG(ENABLE_PLATFORM_APPS)
  return false;
}

#if BUILDFLAG(IS_ANDROID)
bool ChromeContentBrowserClient::IsContentSchemeURLNavigationAllowed(
    const GURL& url) {
  return ::IsContentSchemeURLNavigationAllowed(url);
}
#endif  // BUILDFLAG(IS_ANDROID)

bool ChromeContentBrowserClient::AreIsolatedWebAppsEnabled(
    content::BrowserContext* browser_context) {
#if !BUILDFLAG(IS_ANDROID)
  return ChromeContentBrowserClientIsolatedWebAppsPart::
      AreIsolatedWebAppsEnabled(browser_context);
#else  // BUILDFLAG(IS_ANDROID)
  return false;
#endif
}

bool ChromeContentBrowserClient::AreDeprecatedAutomaticBeaconCredentialsAllowed(
    content::BrowserContext* browser_context,
    const GURL& destination_url,
    const url::Origin& top_frame_origin) {
  // With what is available here, we can create a cookie_partition_key for the
  // given top_frame_origin and we can assume the ancestor chain bit is
  // cross_site since the `IsFullCookieAccessAllowed` call below uses a null
  // `SiteForCookies`, which means that we will always be in a cross site
  // context.
  net::SchemefulSite top_frame_site(top_frame_origin);
  std::optional<net::CookiePartitionKey> cookie_partition_key =
      net::CookiePartitionKey::FromStorageKeyComponents(
          top_frame_site,
          net::CookiePartitionKey::BoolToAncestorChainBit(/*cross_site=*/true),
          /*nonce=*/std::nullopt);

  scoped_refptr<content_settings::CookieSettings> cookie_settings =
      CookieSettingsFactory::GetForProfile(
          Profile::FromBrowserContext(browser_context));
  return cookie_settings->IsFullCookieAccessAllowed(
      destination_url, net::SiteForCookies(), top_frame_origin,
      net::CookieSettingOverrides(), cookie_partition_key);
}

bool ChromeContentBrowserClient::
    IsTransientActivationRequiredForShowFileOrDirectoryPicker(
        content::WebContents* web_contents) {
#if !BUILDFLAG(IS_ANDROID)
  return IsFileOrDirectoryPickerWithoutGestureAllowed(web_contents);
#else   // !BUILDFLAG(IS_ANDROID)
  return true;
#endif  // !BUILDFLAG(IS_ANDROID)
}

base::FilePath ChromeContentBrowserClient::GetChildProcessPath(
    int flags,
    content::ChildProcessId child_process_id) {
  // TODO(crbug.com/558598893): Support launching patched renderer binaries on
  // macOS.
#if BUILDFLAG(IS_LINUX)
  if (flags & content::ChildProcessHost::CHILD_RENDERER) {
    // TODO(crbug.com/552312254): Dedicated zygote for separate renderer
    // binary is not yet supported. Until supported, launching
    // chrome_renderer requires --no-zygote.
    const bool no_zygote =
        base::CommandLine::ForCurrentProcess()->HasSwitch(switches::kNoZygote);
    if (no_zygote) {
      if (child_module::ChildModuleManager* child_module_manager =
              g_browser_process->GetFeatures()->child_module_manager()) {
        if (base::optional_ref<const child_module::ChildModuleManager::Module>
                latest = child_module_manager->SelectModuleForProcess(
                    child_process_id)) {
          // TODO(crbug.com/558598893): If a dynamic patch updates preloaded
          // assets (such as v8_context_snapshot.bin), resolve them from the
          // patched module directory instead of the browser's DIR_ASSETS.
          return latest->renderer_binary_path;
        }
      }
    }
#if BUILDFLAG(ENABLE_SEPARATE_RENDERER_BINARY)
    if (ShouldUseSeparateRendererBinary()) {
      CHECK(no_zygote)
          << "--no-zygote is required when running separate renderer binary";
      base::FilePath child_path;
      if (base::PathService::Get(base::DIR_EXE, &child_path)) {
        return child_path.Append(chrome::kRendererProcessExecutableName);
      }
    }
#endif  // BUILDFLAG(ENABLE_SEPARATE_RENDERER_BINARY)
  }
#endif  // BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_MAC)
  if (flags ==
      std::to_underlying(ChildProcessHostFlags::kChildProcessHelperAlerts)) {
    if (!base::apple::AmIBundled()) {
      return base::FilePath();
    }
    std::string child_base_name = base::StrCat(
        {chrome::kHelperProcessExecutableName, chrome::kMacHelperSuffixAlerts});
    // Parallel to SetUpBundleOverrides(), helper executables reside in the
    // "Helpers" directory within the versioned framework bundle as
    // `<child_base_name>.app/Contents/MacOS/<child_base_name>`.
    return chrome::GetFrameworkBundlePath()
        .Append(FILE_PATH_LITERAL("Helpers"))
        .Append(base::StrCat({child_base_name, FILE_PATH_LITERAL(".app")}))
        .Append(FILE_PATH_LITERAL("Contents"))
        .Append(FILE_PATH_LITERAL("MacOS"))
        .Append(child_base_name);
  }
#endif

  return base::FilePath();
}

bool ChromeContentBrowserClient::ShouldUseFirstPartyStorageKey(
    const url::Origin& origin) {
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  return origin.scheme() == extensions::kExtensionScheme;
#else
  return false;
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)
}

content::RenderFrameHost*
ChromeContentBrowserClient::GetEffectiveTopFrameForPartitioning(
    content::RenderFrameHost* render_frame_host) {
#if BUILDFLAG(ENABLE_EXTENSIONS) && !BUILDFLAG(IS_ANDROID)
  content::RenderFrameHost* parent_host = render_frame_host->GetParent();
  if (!parent_host) {
    return nullptr;
  }
  auto* manager =
      extensions::mime_handler::MimeHandlerStreamManager::FromRenderFrameHost(
          render_frame_host);
  if (!manager) {
    return nullptr;
  }

  // Walks up from `render_frame_host` to the *outermost* MIME handler
  // extension frame, then verifies that frame's wrapper is the topmost
  // main frame of its frame tree (the OOPIF embedding the extension is
  // not itself iframed by a real web ancestor).
  //
  // `GetEffectiveTopFrameForPartitioning()` runs both before commit (while
  // `render_frame_host` still has an uncommitted/initial origin) and after
  // commit (for `BindRestrictedCookieManagerWithOrigin()` and
  // `URLLoaderFactory` params). Match `render_frame_host` itself by
  // FrameTreeNodeId, which is safe because `PdfNavigationThrottle` (via
  // `ChromePdfStreamDelegate::ShouldAllowPdfFrameNavigation()`) blocks
  // non-handler navigations in the extension frame slot, and require strict
  // ancestors to have committed the registered extension origin.
  content::RenderFrameHost* extension_rfh = nullptr;
  if (manager->IsExtensionFrameTreeNodeId(
          parent_host, render_frame_host->GetFrameTreeNodeId())) {
    extension_rfh = render_frame_host;
  }
  for (auto* rfh = parent_host; rfh; rfh = rfh->GetParent()) {
    if (manager->IsExtensionHost(rfh)) {
      extension_rfh = rfh;
    }
  }
  if (!extension_rfh) {
    return nullptr;
  }
  // Only treat the extension as the outermost MHV for full-page MIME
  // handler. For an HTML page that explicitly iframes a PDF, the
  // embedding HTML page IS a real web ancestor; do not hide it. The
  // wrapper must be the topmost main frame of its frame tree (which
  // includes the inner main frame of a `<webview>`); this is what
  // `GetOutermostMainFrame()` returns per its doc comment.
  content::RenderFrameHost* wrapper = extension_rfh->GetParent();
  if (!wrapper || wrapper != wrapper->GetOutermostMainFrame()) {
    return nullptr;
  }
  return extension_rfh;
#else
  return nullptr;
#endif  // BUILDFLAG(ENABLE_EXTENSIONS) && !BUILDFLAG(IS_ANDROID)
}

content::RenderFrameHost*
ChromeContentBrowserClient::GetPostMessageTargetOverride(
    content::RenderFrameHost* target_rfh,
    const std::optional<blink::LocalFrameToken>& source_frame_token,
    const url::Origin& source_origin,
    const std::optional<url::Origin>& target_origin) {
  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(target_rfh);
  if (!web_contents) {
    return nullptr;
  }

  // Don't proceed to looking up the ContextualTasksUiService if the WebContents
  // is not marked as a guest opener. In other words, this post message is
  // unrelated to Contextual Tasks.
  if (!contextual_tasks::GuestOpenerUserData::IsGuestOpener(web_contents)) {
    return nullptr;
  }

  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());
  if (!profile) {
    return nullptr;
  }

  // The ContextualTasks feature manually tracks window opens to be able to
  // route messages back to the appropriate RenderFrameHost. If that feature
  // returns a frame, use that instead.
  contextual_tasks::ContextualTasksUiService* service = contextual_tasks::
      ContextualTasksUiServiceFactory::GetForBrowserContextIfExists(profile);
  if (service) {
    return service->GetGuestForMessage(target_rfh, source_origin);
  }

  return nullptr;
}

bool ChromeContentBrowserClient::IsSecureContextRoot(
    content::RenderFrameHost* parent_frame,
    content::FrameTreeNodeId frame_tree_node_id,
    const GURL& url) {
#if BUILDFLAG(ENABLE_EXTENSIONS) && !BUILDFLAG(IS_ANDROID)
  if (!parent_frame) {
    return false;
  }
  // The boundary only applies to chrome-extension documents.
  if (!url.SchemeIs(extensions::kExtensionScheme)) {
    return false;
  }
  auto* manager =
      extensions::mime_handler::MimeHandlerStreamManager::FromRenderFrameHost(
          parent_frame);
  return manager && manager->IsExtensionFrameTreeNodeIdForUrl(
                        parent_frame, frame_tree_node_id, url);
#else
  return false;
#endif  // BUILDFLAG(ENABLE_EXTENSIONS) && !BUILDFLAG(IS_ANDROID)
}

bool ChromeContentBrowserClient::IsCrossOriginSubframeAllowedToShowFilePicker(
    content::RenderFrameHost* render_frame_host,
    const url::Origin& requesting_origin) {
#if BUILDFLAG(ENABLE_EXTENSIONS) && !BUILDFLAG(IS_ANDROID)
  // Fast path: the PDF viewer extension is always allowed.
#if BUILDFLAG(ENABLE_PDF)
  if (IsPdfExtensionOrigin(requesting_origin)) {
    return true;
  }
#endif  // BUILDFLAG(ENABLE_PDF)

  if (!render_frame_host) {
    return false;
  }

  // Otherwise verify the requesting frame is, or descends from, a MIME
  // handler extension host registered with the stream manager and that
  // the host's origin matches the requesting one.
  auto* manager =
      extensions::mime_handler::MimeHandlerStreamManager::FromRenderFrameHost(
          render_frame_host);
  if (!manager) {
    return false;
  }

  for (auto* rfh = render_frame_host; rfh; rfh = rfh->GetParent()) {
    if (manager->IsExtensionHost(rfh)) {
      return rfh->GetLastCommittedOrigin() == requesting_origin;
    }
  }
#endif  // BUILDFLAG(ENABLE_EXTENSIONS) && !BUILDFLAG(IS_ANDROID)
  return false;
}

std::optional<network::ParsedPermissionsPolicy>
ChromeContentBrowserClient::GetContainerPolicyOverrideForCommit(
    content::NavigationHandle& navigation_handle) {
#if BUILDFLAG(ENABLE_EXTENSIONS) && !BUILDFLAG(IS_ANDROID)
  content::RenderFrameHost* rfh = navigation_handle.GetRenderFrameHost();
  if (!rfh) {
    return std::nullopt;
  }
  // Only the outermost MIME handler extension frame gets the override.
  // An MHV iframed inside a real HTML ancestor (e.g., `<iframe src=foo.pdf>`)
  // keeps the parent-derived `allow` policy: the embedding page is a real
  // web ancestor and its delegation choices stand.
  content::RenderFrameHost* parent_host = rfh->GetParent();
  if (!parent_host || parent_host != parent_host->GetOutermostMainFrame()) {
    return std::nullopt;
  }
  // Only apply the override to the initial commit of the registered handler
  // extension's URL and origin; otherwise a non-handler or subsequent document
  // in this frame could use permissions granted to the embedder.
  auto* manager =
      extensions::mime_handler::MimeHandlerStreamManager::FromRenderFrameHost(
          rfh);
  if (!manager) {
    return std::nullopt;
  }
  content::FrameTreeNodeId frame_tree_node_id = rfh->GetFrameTreeNodeId();
  if (manager->DidExtensionFrameFinishNavigation(parent_host) ||
      !manager->IsExtensionFrameTreeNodeIdForUrl(
          parent_host, frame_tree_node_id, navigation_handle.GetURL())) {
    return std::nullopt;
  }
  std::optional<url::Origin> commit_origin =
      navigation_handle.GetOriginToCommit();
  if (!commit_origin ||
      !manager->IsExtensionFrameTreeNodeIdForUrl(
          parent_host, frame_tree_node_id, commit_origin->GetURL())) {
    return std::nullopt;
  }
  // The MIME handler extension RFH is a cross-origin iframe of the
  // embedder, so `EnableForSelf` features (the schema default for most
  // of the catalog) would be blocked without an explicit `allow`
  // attribute. Scope every feature to `*commit_origin` so the extension
  // document has the same starting set as a top-level extension context
  // and can delegate to its own cross-origin children via `allow="..."`.
  network::ParsedPermissionsPolicy policy;
  for (const auto& [feature, _] :
       network::GetPermissionsPolicyFeatureList(*commit_origin)) {
    network::ParsedPermissionsPolicyDeclaration decl(feature);
    decl.self_if_matches = *commit_origin;
    policy.push_back(std::move(decl));
  }
  return policy;
#else
  return std::nullopt;
#endif  // BUILDFLAG(ENABLE_EXTENSIONS) && !BUILDFLAG(IS_ANDROID)
}

std::unique_ptr<base::ResponsivenessCalculatorDelegate>
ChromeContentBrowserClient::CreateResponsivenessCalculatorDelegate() {
#if !BUILDFLAG(IS_ANDROID)
  return ChromeResponsivenessCalculatorDelegate::Create();
#else
  return nullptr;
#endif
}

// static
bool ChromeContentBrowserClient::DoesGaiaOriginRequireDedicatedProcess() {
#if !BUILDFLAG(IS_ANDROID)
  return true;
#else
  // Sign-in process isolation is not strictly needed on Android, see
  // https://. On Android, it's more optional but it does
  // improve security generally and specifically it allows the exposure of
  // certain optional privileged APIs.

  if (site_isolation::SiteIsolationPolicy::
          ShouldDisableSiteIsolationDueToMemoryThreshold(
              content::SiteIsolationMode::kPartialSiteIsolation)) {
    // Insufficient memory to isolate Gaia's origin.
    return false;
  }

  return true;
#endif  // !BUILDFLAG(IS_ANDROID)
}

void ChromeContentBrowserClient::GetCloudIdentifiers(
    const storage::FileSystemURL& url,
    content::FileSystemAccessPermissionContext::HandleType handle_type,
    GetCloudIdentifiersCallback callback) {
#if BUILDFLAG(IS_CHROMEOS)
  cloud_identifier::GetCloudIdentifier(url, handle_type, std::move(callback));
#else   // BUILDFLAG(IS_CHROMEOS)
  return ContentBrowserClient::GetCloudIdentifiers(url, handle_type,
                                                   std::move(callback));
#endif  // BUILDFLAG(IS_CHROMEOS)
}

bool ChromeContentBrowserClient::
    ShouldAllowBackForwardCacheForCacheControlNoStorePage(
        content::BrowserContext* browser_context) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M163);
#if BUILDFLAG(IS_CHROMEOS)
  // Do not store CCNS page into BFCache in the kiosk session.
  if (chromeos::IsKioskSession()) {
    return false;
  }
#endif

  if (IsRunningInAppMode()) {
    return false;
  }

  const PrefService::Preference* pref =
      Profile::FromBrowserContext(browser_context)
          ->GetPrefs()
          ->FindPreference(
              policy::policy_prefs::
                  kAllowBackForwardCacheForCacheControlNoStorePageEnabled);
  if (pref && pref->IsManaged() && pref->GetValue()->is_bool()) {
    return pref->GetValue()->GetBool();
  }
  // If the pref is not found or not managed, BFCaching CCNS page should be
  // enabled by default.
  return true;
}

bool ChromeContentBrowserClient::IsUrlAllowedForBackForwardCache(
    content::BrowserContext* browser_context,
    const GURL& url) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M163);
  // Match PolicyBlocklistNavigationThrottle, which never checks URLs that don't
  // go through the network stack (e.g. about:blank, about:srcdoc) or blob:
  // URLs.
  if (!content::IsURLHandledByNetworkStack(url) ||
      url.SchemeIs(url::kBlobScheme)) {
    return true;
  }
  Profile* profile = Profile::FromBrowserContext(browser_context);
  PolicyBlocklistService* service =
      ChromePolicyBlocklistServiceFactory::GetForProfile(profile);
  if (!service) {
    return true;
  }
  return service->GetURLBlocklistState(url) !=
         policy::URLBlocklist::URLBlocklistState::URL_IN_BLOCKLIST;
}

bool ChromeContentBrowserClient::IsBlobUrlPartitioningEnabled(
    content::BrowserContext* browser_context) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M163);
  const PrefService::Preference* pref =
      Profile::FromBrowserContext(browser_context)
          ->GetPrefs()
          ->FindPreference(prefs::kPartitionedBlobUrlUsage);

  if (pref && pref->IsManaged() && pref->GetValue()->is_bool()) {
    return pref->GetValue()->GetBool();
  }
  return true;
}

// TODO(crbug.com/40133611): ladan@ - Remove this method and its refrencesonce
// ClearWindowNameForNewBrowsingContextGroup policy is removed.
bool ChromeContentBrowserClient::
    IsClearWindowNameForNewBrowsingContextGroupAllowed(
        content::BrowserContext* browser_context) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M163);
  const PrefService::Preference* pref =
      Profile::FromBrowserContext(browser_context)
          ->GetPrefs()
          ->FindPreference(prefs::kClearWindowNameForNewBrowsingContextGroup);

  if (pref != nullptr && pref->IsManaged() && pref->GetValue()->is_bool()) {
    return pref->GetValue()->GetBool();
  }
  return true;
}

bool ChromeContentBrowserClient::
    UseOutermostMainFrameOrEmbedderForSubCaptureTargets() const {
#if BUILDFLAG(PLATFORM_CFM)
  return true;
#else
  return false;
#endif
}

void ChromeContentBrowserClient::PreferenceRankAudioDeviceInfos(
    content::BrowserContext* browser_context,
    blink::WebMediaDeviceInfoArray& infos) {
  if (!user_prefs::UserPrefs::IsInitialized(browser_context)) {
    return;
  }
  auto* prefs = user_prefs::UserPrefs::Get(browser_context);
  CHECK(prefs);
  media_prefs::PreferenceRankAudioDeviceInfos(*prefs, infos);
}

void ChromeContentBrowserClient::PreferenceRankVideoDeviceInfos(
    content::BrowserContext* browser_context,
    blink::WebMediaDeviceInfoArray& infos) {
  if (!user_prefs::UserPrefs::IsInitialized(browser_context)) {
    return;
  }
  auto* prefs = user_prefs::UserPrefs::Get(browser_context);
  CHECK(prefs);
  media_prefs::PreferenceRankVideoDeviceInfos(*prefs, infos);
}

void ChromeContentBrowserClient::MaybePrewarmHttpDiskCache(
    content::BrowserContext& browser_context,
    const std::optional<url::Origin>& initiator_origin,
    const GURL& navigation_url) {
  Profile* profile = Profile::FromBrowserContext(&browser_context);
  CHECK(profile);

  // `loading_predictor` can be nullptr if the profile `IsOffTheRecord`.
  if (predictors::LoadingPredictor* loading_predictor =
          predictors::LoadingPredictorFactory::GetForProfile(profile)) {
    loading_predictor->MaybePrewarmResources(initiator_origin, navigation_url);
  }
}

#if BUILDFLAG(IS_CHROMEOS)
void ChromeContentBrowserClient::NotifyMultiCaptureStateChanged(
    content::GlobalRenderFrameHostId capturer_rfh_id,
    const std::string& label,
    MultiCaptureChanged state,
    base::OnceClosure stop_callback) {
  switch (state) {
    case MultiCaptureChanged::kStarted: {
      WebContents* web_contents = WebContents::FromRenderFrameHost(
          RenderFrameHost::FromID(capturer_rfh_id));
      NotifyMultiCaptureStarted(
          label, web_contents, web_app::WebAppTabHelper::GetAppId(web_contents),
          web_contents->GetBrowserContext(), std::move(stop_callback));
    } break;
    case MultiCaptureChanged::kStopped:
      NotifyMultiCaptureStopped(
          label,
          // We can't use web contents to get the browser context because by the
          // time we reach here, the web contents may be destroyed already (e.g.
          // if the user just closes the window). This approach is only
          // guaranteed to work well on ChromeOS.
          ash::ProfileHelper::Get()->GetProfileByUser(
              user_manager::UserManager::Get()->GetPrimaryUser()));
      break;
  }
}
#endif  // BUILDFLAG(IS_CHROMEOS)

bool ChromeContentBrowserClient::ShouldEnableBtm(
    content::BrowserContext* browser_context) {
  return ShouldBrowserContextEnableBtm(browser_context);
}

bool ShouldBrowserContextEnableBtm(content::BrowserContext* browser_context) {
  Profile* profile = Profile::FromBrowserContext(browser_context);
  Profile* result = GetHumanProfileSelections().ApplyProfileSelection(profile);
  CHECK(!result || result == profile)
      << "ApplyProfileSelection() returned a different profile";
  return result == profile;
}

void ChromeContentBrowserClient::OnBtmServiceCreated(
    content::BrowserContext* browser_context,
    content::BtmService* btm_service) {
  // Create BtmBrowserSigninDetector.
  CHECK(BtmBrowserSigninDetector::Get(browser_context));
  btm::StatefulBounceCounter::CreateFor(btm_service);
}

static_assert(content::ContentBrowserClient::kDefaultBtmRemoveMask ==
                  (chrome_browsing_data_remover::FILTERABLE_DATA_TYPES &
                   ((content::BrowsingDataRemover::DATA_TYPE_CONTENT_END << 1) -
                    1)),
              "kDefaultBtmRemoveMask must contain all the entries of "
              "FILTERABLE_DATA_TYPES that are known in //content");

uint64_t ChromeContentBrowserClient::GetBtmRemoveMask() {
  return chrome_browsing_data_remover::FILTERABLE_DATA_TYPES;
}

bool ChromeContentBrowserClient::ShouldBtmDeleteInteractionRecords(
    uint64_t remove_mask) {
  return remove_mask & chrome_browsing_data_remover::DATA_TYPE_HISTORY;
}

bool ChromeContentBrowserClient::ShouldSuppressAXLoadComplete(
    RenderFrameHost* rfh) {
  CHECK(rfh);
  WebContents* web_contents = WebContents::FromRenderFrameHost(rfh);

  const GURL& url = web_contents->GetVisibleURL();
  return url == chrome::ChromeUINewTabURLAsGURL() ||
         url == chrome::ChromeUINewTabPageURLAsGURL();
}

void ChromeContentBrowserClient::ShowCaptionSettings(
    content::RenderFrameHost* rfh) {
  CHECK(rfh);
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
  // Windows and Mac caption styles come from the OS settings. Open the native
  // dialog to allow users to change them.
  captions::CaptionSettingsDialog::ShowCaptionSettingsDialog();
#else
  // Other platforms have no native dialog, so navigate to the Chrome
  // caption settings page.
  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(rfh);
  if (!web_contents) {
    return;
  }
  content::OpenURLParams params =
      content::OpenURLParams::CreateBrowserInitiated(
          GURL(captions::GetCaptionSettingsUrl()),
          ui::mojom::WindowOpenDisposition::kNewForegroundTab,
          ui::PAGE_TRANSITION_LINK);
  web_contents->OpenURL(params, /*navigation_handle_callback=*/{});
#endif
}

void ChromeContentBrowserClient::BindAIManager(
    content::BrowserContext* browser_context,
    base::SupportsUserData* context_user_data,
    content::RenderFrameHost* rfh,
    mojo::PendingReceiver<blink::mojom::AIManager> receiver) {
  if (!context_user_data->GetUserData(kAIManagerUserDataKey)) {
    context_user_data->SetUserData(
        kAIManagerUserDataKey,
        std::make_unique<AIManager>(browser_context, rfh));
  }

  AIManager* ai_manager = static_cast<AIManager*>(
      context_user_data->GetUserData(kAIManagerUserDataKey));
  ai_manager->AddReceiver(std::move(receiver));
}

#if BUILDFLAG(ENABLE_ON_DEVICE_TRANSLATION)
void ChromeContentBrowserClient::BindTranslationManager(
    content::RenderProcessHost* host,
    content::BrowserContext* browser_context,
    base::SupportsUserData* context_user_data,
    const url::Origin& origin,
    mojo::PendingReceiver<blink::mojom::TranslationManager> receiver) {
  on_device_translation::TranslationManagerImpl::Bind(
      host, browser_context, context_user_data, origin,
      g_browser_process->component_updater(), std::move(receiver));
}
#endif

namespace {

const char kContentLanguageDetectionDriverUserDataKey[] =
    "ContentLanguageDetectionDriverUserDataKey";

}  // namespace

void ChromeContentBrowserClient::BindLanguageDetectionDriver(
    content::BrowserContext* browser_context,
    base::SupportsUserData* context_user_data,
    mojo::PendingReceiver<
        language_detection::mojom::ContentLanguageDetectionDriver> receiver) {
  if (!context_user_data->GetUserData(
          kContentLanguageDetectionDriverUserDataKey)) {
    context_user_data->SetUserData(
        kContentLanguageDetectionDriverUserDataKey,
        std::make_unique<language_detection::ContentLanguageDetectionDriver>(
            LanguageDetectionModelServiceFactory::GetForProfile(
                Profile::FromBrowserContext(browser_context))));
  }

  auto* language_detection_driver =
      static_cast<language_detection::ContentLanguageDetectionDriver*>(
          context_user_data->GetUserData(
              kContentLanguageDetectionDriverUserDataKey));
  language_detection_driver->AddReceiver(std::move(receiver));
}

#if BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)
void ChromeContentBrowserClient::BindTextDetection(
    content::BrowserContext* browser_context,
    content::ExecutionContextData& context_data,
    mojo::PendingReceiver<shape_detection::mojom::TextDetection> receiver) {
  text_detection::TextDetectionImpl::Create(browser_context, context_data,
                                            std::move(receiver));
}
#endif  // BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)

#if !BUILDFLAG(IS_ANDROID)
void ChromeContentBrowserClient::QueryInstalledWebAppsByManifestId(
    const GURL& frame_url,
    const GURL& manifest_id,
    content::BrowserContext* browser_context,
    base::OnceCallback<void(std::optional<blink::mojom::RelatedApplication>)>
        callback) {
  Profile* profile = Profile::FromBrowserContext(browser_context);

  if (!web_app::AreWebAppsEnabled(profile)) {
    return std::move(callback).Run(std::nullopt);
  }

  web_app::WebAppProvider* const provider =
      web_app::WebAppProvider::GetForLocalAppsUnchecked(profile);

  std::optional<webapps::ManifestId> valid_manifest_id =
      webapps::ManifestId::Create(manifest_id);
  if (!valid_manifest_id.has_value()) {
    return std::move(callback).Run(std::nullopt);
  }

  webapps::AppId app_id =
      web_app::GenerateAppIdFromManifestId(*valid_manifest_id);

  if (app_id.empty()) {
    return std::move(callback).Run(std::nullopt);
  }

  // arg_for_shutdown must be explicitly defined, otherwise
  // ScheduleCallbackWithResult cannot infer the optional type the nullopt
  // is associated with.
  std::optional<blink::mojom::RelatedApplication> arg_for_shutdown =
      std::nullopt;
  web_app::AppLockDescription lock_description(app_id);

  provider->scheduler().ScheduleCallbackWithResult<web_app::AppLock>(
      "QueryInstalledWebAppsByManifestId", std::move(lock_description),
      base::BindOnce(
          [](webapps::AppId app_id, webapps::ManifestId manifest_id,
             GURL frame_url, web_app::AppLock& lock,
             base::DictValue& debug_value)
              -> std::optional<blink::mojom::RelatedApplication> {
            debug_value.Set("input", base::DictValue()
                                         .Set("manifest_id", manifest_id.spec())
                                         .Set("frame_url", frame_url.spec()));

            if (!lock.registrar().AppMatches(
                    app_id, web_app::WebAppFilter::InstalledInChrome())) {
              debug_value.Set("did_find_application", false);
              return std::nullopt;
            }

            if (!lock.registrar().IsUrlInAppScope(frame_url, app_id)) {
              debug_value.Set("did_find_application", false);
              return std::nullopt;
            }

            blink::mojom::RelatedApplication application;
            application.platform = "webapp";
            std::optional<webapps::ManifestId> app_manifest_id =
                lock.registrar().GetAppManifestId(app_id);
            if (!app_manifest_id.has_value()) {
              debug_value.Set("manifest_id", "invalid manifest id");
              return std::nullopt;
            }
            application.id = app_manifest_id->spec();
            // Note: This url is the manifest_url for purely legacy reasons
            // where Android used to implement the unique identifier using the
            // manifest url.
            if (lock.registrar().GetAppManifestUrl(app_id).is_valid()) {
              application.url =
                  lock.registrar().GetAppManifestUrl(app_id).spec();
            }

            debug_value.Set("did_find_application", true);
            debug_value.Set(
                "application",
                base::DictValue()
                    .Set("app_id", application.id.value_or(""))
                    .Set("manifest_url", application.url.value_or("")));
            return application;
          },
          std::move(app_id), *valid_manifest_id, std::move(frame_url)),
      std::move(callback), std::move(arg_for_shutdown));
}
#endif  // !BUILDFLAG(IS_ANDROID)

void ChromeContentBrowserClient::SetSamplingProfiler(
    std::unique_ptr<MainThreadStackSamplingProfiler> sampling_profiler) {
  sampling_profiler_ = std::move(sampling_profiler);
}

void ChromeContentBrowserClient::AddExtraPartForTesting(
    std::unique_ptr<ChromeContentBrowserClientParts> part) {
  AddExtraPart(std::move(part));
}

#if BUILDFLAG(IS_WIN)
void ChromeContentBrowserClient::OnTracingServiceStarted() {
  CHECK(!windows_system_tracing_client_);
  if (base::FeatureList::IsEnabled(kWindowsSystemTracing)) {
    windows_system_tracing_client_ = WindowsSystemTracingClient::GetInstance();
    mojo::PendingRemote<tracing::mojom::TracedProcess> remote;
    windows_system_tracing_client_->GetService().BindTracedProcess(
        remote.InitWithNewPipeAndPassReceiver());
    // The elevated tracing service's PID is only known after the service is
    // started. Add its `TracedProcess` as a client to the `TracingService`
    // immediately if the service has already launched, or register a callback
    // to add it once launch completes.
    auto add_client =
        [](mojo::PendingRemote<tracing::mojom::TracedProcess> remote,
           WindowsSystemTracingClient::LaunchResult result) {
          if (!result.has_value()) {
            return;
          }
          content::GetTracingService().AddClient(
              tracing::mojom::ClientInfo::New(*result, std::move(remote)));
        };
    if (std::optional<WindowsSystemTracingClient::LaunchResult> result =
            windows_system_tracing_client_->GetLaunchResult();
        result.has_value()) {
      add_client(std::move(remote), *result);
    } else {
      windows_system_tracing_launch_subscription_ =
          windows_system_tracing_client_->WaitForLaunch(
              base::BindOnce(add_client, std::move(remote)));
    }
  }
}

void ChromeContentBrowserClient::OnTracingServiceStopped() {
  windows_system_tracing_launch_subscription_ = {};
  windows_system_tracing_client_.reset();
}
#endif  // BUILDFLAG(IS_WIN)

bool ChromeContentBrowserClient::ShouldEnableSubframeZoom() {
#if BUILDFLAG(ENABLE_PDF)
  return true;
#else
  return false;
#endif
}

#if BUILDFLAG(ENABLE_PDF)
std::optional<network::CrossOriginEmbedderPolicy>
ChromeContentBrowserClient::MaybeOverrideLocalURLCrossOriginEmbedderPolicy(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle->IsPdf()) {
    return std::nullopt;
  }

  // `pdf_extension` could be nullptr, possibly due to a race condition where
  // the extension frame is deleted as the PDF content navigation is requested.
  content::RenderFrameHost* pdf_extension = navigation_handle->GetParentFrame();
  if (!pdf_extension) {
    return std::nullopt;
  }

  // TODO(crbug.com/40053796): Local URLs inherit their policy container from
  // the navigation initiator instead of the document creating the navigation
  // request, so local PDF URL navigations in the PDF renderer inherit policies
  // from the PDF extension frame (the parent frame) and might have the
  // incorrect COEP. Until this is fixed, just copy the COEP directly from the
  // PDF embedder.
  content::RenderFrameHost* pdf_embedder = pdf_extension->GetParent();
  CHECK(pdf_embedder);
  return pdf_embedder->GetCrossOriginEmbedderPolicy();
}
#endif  // BUILDFLAG(ENABLE_PDF)

bool ChromeContentBrowserClient::ShouldPrioritizeForBackForwardCache(
    content::BrowserContext* browser_context,
    const GURL& url) {
  return chrome_back_forward_cache::ShouldPrioritizeForBackForwardCache(
      browser_context, url);
}

std::vector<std::unique_ptr<content::KeepAliveRequestTracker>>
ChromeContentBrowserClient::MaybeCreateKeepAliveRequestTracker(
    const network::ResourceRequest& request,
    std::optional<ukm::SourceId> ukm_source_id,
    content::BrowserContext* browser_context,
    content::KeepAliveRequestTracker::IsContextDetachedCallback
        is_context_detached_callback) {
  return ChromeKeepAliveRequestTracker::MaybeCreateTrackers(
      request, ukm_source_id, browser_context,
      std::move(is_context_detached_callback));
}

std::optional<std::vector<std::u16string>>
ChromeContentBrowserClient::GetClipboardTypesIfPolicyApplied(
    const ui::ClipboardSequenceNumberToken& seqno) {
  const data_controls::LastReplacedClipboardData& last_replaced_data =
      data_controls::GetLastReplacedClipboardData();
  if (last_replaced_data.seqno != seqno) {
    return std::nullopt;
  }

  // The data of a copy that is blocked or still being scanned is never restored
  // on paste, so the types reported for it are those of the placeholder left on
  // the OS clipboard.
  switch (last_replaced_data.restriction_level) {
    case data_controls::CopyRestrictionLevel::kNone:
    case data_controls::CopyRestrictionLevel::kKeptInManagedBrowser:
    case data_controls::CopyRestrictionLevel::kKeptInManagedProfile:
      return last_replaced_data.GetAvailableTypes();
    case data_controls::CopyRestrictionLevel::kOngoingScan:
    case data_controls::CopyRestrictionLevel::kBlocked:
      return std::nullopt;
  }
  NOTREACHED();
}

#if !BUILDFLAG(IS_ANDROID)
bool ChromeContentBrowserClient::ShouldDisallowCredentialRequest(
    content::WebContents* web_contents) {
  if (!base::FeatureList::IsEnabled(password_manager::features::kActorLogin)) {
    return false;
  }
  return IsActorActingOnWebContents(web_contents);
}
#endif  // !BUILDFLAG(IS_ANDROID)

bool ChromeContentBrowserClient::IsFileSystemAccessApiFilePickerAllowed(
    WebContents* web_contents) {
#if !BUILDFLAG(IS_ANDROID)
  if (base::FeatureList::IsEnabled(
          actor::kGlicBlockFileSystemAccessApiFilePicker)) {
    return !IsActorActingOnWebContents(web_contents);
  }
#endif
  return true;
}

bool ChromeContentBrowserClient::ShouldSkipBeforeUnloadDialog(
    content::RenderFrameHost* rfh) {
  // Skip beforeunload dialogs on chrome://ukm so that browser-initiated
  // reloads (e.g., when clearing UKM debug data on ChromeOS profile switch)
  // cannot be blocked by a page-registered beforeunload listener.
  const GURL& url = rfh->GetLastCommittedURL();
  if (url.SchemeIs(content::kChromeUIScheme) &&
      url.host() == content::kChromeUIUkmHost) {
    return true;
  }
#if BUILDFLAG(IS_CHROMEOS)
  // chrome://metrics-internals registers a beforeunload warning because leaving
  // discards accumulated logs. Skip it only in multi-user sessions, where
  // `ActiveUserChanged()` reloads the page to clear cross-user data.
  if (url.SchemeIs(content::kChromeUIScheme) &&
      url.host() == chrome::kChromeUIMetricsInternalsHost &&
      user_manager::UserManager::IsInitialized() &&
      user_manager::UserManager::Get()->GetLoggedInUsers().size() > 1) {
    return true;
  }
#endif  // BUILDFLAG(IS_CHROMEOS)
#if !BUILDFLAG(IS_ANDROID)
  auto* web_contents = content::WebContents::FromRenderFrameHost(rfh);
  if (!web_contents) {
    return false;
  }

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  // A viewer whose MIME handler extension unloaded reloads so that the next
  // handler can show the document. Canceling at its beforeunload prompt would
  // only keep a viewer whose extension is gone.
  auto* mime_handler_stream_manager =
      extensions::mime_handler::MimeHandlerStreamManager::FromWebContents(
          web_contents);
  if (mime_handler_stream_manager &&
      mime_handler_stream_manager->IsReloadingForUnloadedHandler(rfh)) {
    return true;
  }
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

  if (!base::FeatureList::IsEnabled(
          actor::kGlicSkipBeforeUnloadDialogAndNavigate)) {
    return false;
  }

  return IsActorActingOnWebContents(web_contents);

#else
  return false;
#endif
}

std::optional<int> ChromeContentBrowserClient::GetCpuPerformanceTierOverride(
    content::BrowserContext* browser_context) {
  if (browser_context) {
    const PrefService* prefs =
        Profile::FromBrowserContext(browser_context)->GetPrefs();
    if (int value = prefs->GetInteger(prefs::kCpuPerformanceTierOverride);
        value != prefs::kCpuPerformanceTierOverrideNone) {
      return value;
    }
  }
  return ContentBrowserClient::GetCpuPerformanceTierOverride(browser_context);
}

void ChromeContentBrowserClient::RecordAssistedLogin(
    content::ContentBrowserClient::AssistedLoginType login_type) {
  using AssistedLoginType = content::ContentBrowserClient::AssistedLoginType;
  using BrowserAssistedLoginType =
      password_manager::metrics_util::BrowserAssistedLoginType;
  BrowserAssistedLoginType pwm_login_type = BrowserAssistedLoginType::kUnknown;
  switch (login_type) {
    case AssistedLoginType::kFedCmPassive:
      pwm_login_type = BrowserAssistedLoginType::kFedCmPassive;
      break;
    case AssistedLoginType::kFedCmActive:
      pwm_login_type = BrowserAssistedLoginType::kFedCmActive;
      break;
    case AssistedLoginType::kPasskeyStoredInGPM:
      pwm_login_type = BrowserAssistedLoginType::kPasskeyStoredInGPM;
      break;
    case AssistedLoginType::kPasskeyStoredInWindowsHello:
      pwm_login_type = BrowserAssistedLoginType::kPasskeyStoredInWindowsHello;
      break;
    case AssistedLoginType::kPasskeyStoredInICloudKeychain:
      pwm_login_type = BrowserAssistedLoginType::kPasskeyStoredInICloudKeychain;
      break;
    case AssistedLoginType::kPasskeyStoredInChromeProfile:
      pwm_login_type = BrowserAssistedLoginType::kPasskeyStoredInChromeProfile;
      break;
    case AssistedLoginType::kPasskeyHybrid:
      pwm_login_type = BrowserAssistedLoginType::kPasskeyHybrid;
      break;
    case AssistedLoginType::kPasskeySecurityKey:
      pwm_login_type = BrowserAssistedLoginType::kPasskeySecurityKey;
      break;
  }
  password_manager::metrics_util::RecordBrowserAssistedLogin(pwm_login_type);
}

std::optional<bool>
ChromeContentBrowserClient::GetOverrideValueForStaticStorageQuota(
    content::BrowserContext* browser_context) {
  Profile* profile = Profile::FromBrowserContext(browser_context);

  if (profile->GetPrefs()->HasPrefPath(prefs::kStaticStorageQuotaEnabled)) {
    return profile->GetPrefs()->GetBoolean(prefs::kStaticStorageQuotaEnabled);
  } else {
    return std::nullopt;
  }
}

std::string ChromeContentBrowserClient::GetDnsTxtResolverUrlPrefix() {
  static constexpr char kGoogleDnsResolverUrl[] =
      "https://dns.google/resolve?type=txt&do=1&name=";
  return kGoogleDnsResolverUrl;
}

bool ChromeContentBrowserClient::ShouldAllowPrefetchRedirection(
    content::BrowserContext& browser_context,
    const GURL& url,
    const std::string& embedder_histogram_suffix) {
  return preloading_utils::ShouldAllowPrefetchRedirection(
      browser_context, url, embedder_histogram_suffix);
}

void ChromeContentBrowserClient::ModifyRequestHeadersForPrefetch(
    const GURL& url,
    std::vector<std::string>& removed_headers,
    net::HttpRequestHeaders& modified_headers,
    net::HttpRequestHeaders& modified_cors_exempt_headers) {
#if BUILDFLAG(ENABLE_REQUEST_HEADER_INTEGRITY)
  if (base::FeatureList::IsEnabled(kPrefetchRequestIntegrityHeaders) &&
      request_header_integrity::RequestHeaderIntegrityURLLoaderThrottle::
          IsFeatureEnabled()) {
    request_header_integrity::RequestHeaderIntegrityURLLoaderThrottle::
        ModifyRequestIntegrityHeadersForPrefetch(url, removed_headers,
                                                 modified_cors_exempt_headers);
  }
#endif
}

void ChromeContentBrowserClient::UpdateCorsExemptHeaderForPrefetch(
    network::mojom::NetworkContextParams* params) {
#if BUILDFLAG(ENABLE_REQUEST_HEADER_INTEGRITY)
  if (base::FeatureList::IsEnabled(kPrefetchRequestIntegrityHeaders) &&
      request_header_integrity::RequestHeaderIntegrityURLLoaderThrottle::
          IsFeatureEnabled()) {
    request_header_integrity::RequestHeaderIntegrityURLLoaderThrottle::
        UpdateCorsExemptHeaders(params);
  }
#endif
  glic::UpdateCorsExemptHeaders(params);
}

bool ChromeContentBrowserClient::IsFullscreenAllowedForUnfocusedWebContents(
    content::WebContents* unfocused_web_contents) {
  guest_view::GuestViewBase* guest =
      guest_view::GuestViewBase::FromWebContents(unfocused_web_contents);
  if (!guest) {
    return false;
  }
  if (guest->IsOwnedByControlledFrameEmbedder()) {
    return guest->embedder_web_contents()->ContainsOrIsFocusedWebContents();
  }
  return false;
}

#if BUILDFLAG(IS_ANDROID)
bool ChromeContentBrowserClient::ShouldAllowSystemUiPopups(
    content::WebContents* web_contents) {
  // Normally system UI prompts (e.g. calendar popup) should always be allowed.
  // However, if the tab or headless surface is actively under actor control,
  // block them.
  return !IsActorActingOnWebContents(web_contents);
}
#endif

bool ChromeContentBrowserClient::IsExemptFromWindowSizeCheck(const GURL& url) {
  if (ContentBrowserClient::IsExemptFromWindowSizeCheck(url)) {
    return true;
  }
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  return url.SchemeIs(extensions::kExtensionScheme);
#else
  return false;
#endif
}

bool ChromeContentBrowserClient::IsNoStatePrefetch(
    content::WebContents* web_contents) {
  return prerender::ChromeNoStatePrefetchContentsDelegate::FromWebContents(
             web_contents) != nullptr;
}
