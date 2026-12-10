// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/chrome_web_ui_configs.h"

#include "build/android_buildflags.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "chrome/browser/browser_actuator/internals/browser_actuator_internals_ui.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui.h"
#include "chrome/browser/glic/experimental_opt_in/glic_experimental_opt_in_ui.h"
#include "chrome/browser/glic/host/glic_ui_config.h"
#include "chrome/browser/optimization_guide/optimization_guide_internals_ui.h"
#include "chrome/browser/ttc/core/buildflags.h"
#include "chrome/browser/ui/webui/about/about_ui.h"
#include "chrome/browser/ui/webui/accessibility/accessibility_ui.h"
#include "chrome/browser/ui/webui/actor_internals/actor_internals_ui.h"
#include "chrome/browser/ui/webui/autofill_and_password_manager_internals/autofill_internals_ui.h"
#include "chrome/browser/ui/webui/autofill_and_password_manager_internals/password_manager_internals_ui.h"
#include "chrome/browser/ui/webui/bluetooth_internals/bluetooth_internals_ui.h"
#include "chrome/browser/ui/webui/chrome_urls/chrome_urls_ui.h"
#include "chrome/browser/ui/webui/commerce/commerce_internals_ui_config.h"
#include "chrome/browser/ui/webui/components/components_ui.h"
#include "chrome/browser/ui/webui/connectors_internals/connectors_internals_ui.h"
#include "chrome/browser/ui/webui/constrained_web_dialog_ui.h"
#include "chrome/browser/ui/webui/content_settings/content_settings_ui.h"
#include "chrome/browser/ui/webui/context_hub/context_hub_ui.h"
#include "chrome/browser/ui/webui/crashes/crashes_ui.h"
#include "chrome/browser/ui/webui/data_sharing_internals/data_sharing_internals_ui.h"
#include "chrome/browser/ui/webui/device_log/device_log_ui.h"
#include "chrome/browser/ui/webui/download_internals/download_internals_ui.h"
#include "chrome/browser/ui/webui/engagement/site_engagement_ui.h"
#include "chrome/browser/ui/webui/family_link_user_internals/family_link_user_internals_ui.h"
#include "chrome/browser/ui/webui/flags/flags_ui.h"
#include "chrome/browser/ui/webui/gcm_internals_ui.h"
#include "chrome/browser/ui/webui/history_clusters/history_clusters_internals_ui_config.h"
#include "chrome/browser/ui/webui/internal_debug_pages_disabled/internal_debug_pages_disabled_ui.h"
#include "chrome/browser/ui/webui/interstitials/interstitial_ui.h"
#include "chrome/browser/ui/webui/local_state/local_state_ui.h"
#include "chrome/browser/ui/webui/location_internals/location_internals_ui.h"
#include "chrome/browser/ui/webui/management/management_ui.h"
#include "chrome/browser/ui/webui/media/media_engagement_ui.h"
#include "chrome/browser/ui/webui/media/webrtc_logs_ui.h"
#include "chrome/browser/ui/webui/metrics_internals/metrics_internals_ui.h"
#include "chrome/browser/ui/webui/net_export_ui.h"
#include "chrome/browser/ui/webui/net_internals/net_internals_ui.h"
#include "chrome/browser/ui/webui/notebooks_internals/notebooks_internals_ui_config.h"
#include "chrome/browser/ui/webui/ntp_tiles_internals_ui.h"
#include "chrome/browser/ui/webui/omnibox_internals/omnibox_internals_ui.h"
#include "chrome/browser/ui/webui/policy/policy_ui.h"
#include "chrome/browser/ui/webui/predictors/predictors_ui.h"
#include "chrome/browser/ui/webui/regional_capabilities_internals/regional_capabilities_internals_ui.h"
#include "chrome/browser/ui/webui/saved_tab_groups_unsupported/saved_tab_groups_unsupported_ui.h"
#include "chrome/browser/ui/webui/segmentation_internals/segmentation_internals_ui.h"
#include "chrome/browser/ui/webui/signin_internals_ui.h"
#include "chrome/browser/ui/webui/subresource_filter/subresource_filter_internals_ui.h"
#include "chrome/browser/ui/webui/suggest_internals/suggest_internals_ui.h"
#include "chrome/browser/ui/webui/sync_internals/sync_internals_ui.h"
#include "chrome/browser/ui/webui/translate_internals/translate_internals_ui.h"
#include "chrome/browser/ui/webui/usb_internals/usb_internals_ui.h"
#include "chrome/browser/ui/webui/version/version_ui.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "components/on_device_translation/buildflags/buildflags.h"
#include "components/safe_browsing/buildflags.h"
#include "components/security_interstitials/content/connection_help_ui.h"
#include "components/security_interstitials/content/known_interception_disclosure_ui.h"
#include "components/webui/user_actions/user_actions_ui.h"
#include "content/public/browser/webui_config_map.h"
#include "extensions/buildflags/buildflags.h"
#include "printing/buildflags/buildflags.h"
#include "ui/webui/buildflags.h"

#if BUILDFLAG(ENABLE_WEBUI_BOOKMARKS)
#include "chrome/browser/ui/webui/bookmarks/bookmarks_ui.h"
#endif  // BUILDFLAG(ENABLE_WEBUI_BOOKMARKS)

#if BUILDFLAG(ENABLE_WEBUI_HISTORY)
#include "chrome/browser/ui/webui/history/history_ui.h"
#endif  // BUILDFLAG(ENABLE_WEBUI_HISTORY)

#if BUILDFLAG(ENABLE_WEBUI_NTP)
#include "chrome/browser/ui/webui/new_tab_page/new_tab_page_ui.h"
#include "chrome/browser/ui/webui/new_tab_page_third_party/new_tab_page_third_party_ui.h"
#include "chrome/browser/ui/webui/side_panel/customize_chrome/customize_chrome_ui.h"
#endif  // BUILDFLAG(ENABLE_WEBUI_NTP)

#if BUILDFLAG(ENABLE_WEBUI_CERTIFICATE_VIEWER)
#include "chrome/browser/ui/webui/certificate_viewer/certificate_viewer_ui.h"
#endif

#include "chrome/browser/ui/webui/private_ai_internals/private_ai_internals_ui.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/actor/ui/actor_overlay_ui.h"
#include "chrome/browser/contextual_cueing/internals/contextual_cueing_internals_ui.h"
#include "chrome/browser/ui/webui/webui_toolbar/webui_toolbar_ui.h"
#include "chrome/browser/ui/webui_browser/webui_browser_ui.h"
#if !BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ui/webui/app_home/app_home_ui.h"
#endif  // !BUILDFLAG(IS_CHROMEOS)
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
#include "chrome/browser/ui/webui/media_router/cast_feedback_ui.h"
#endif
#include "chrome/browser/ui/webui/access_code_cast/access_code_cast_ui.h"
#include "chrome/browser/ui/webui/agent_permission_prompt/agent_permission_prompt_ui.h"
#include "chrome/browser/ui/webui/agents_flyout/agents_flyout_ui.h"
#include "chrome/browser/ui/webui/app_service_internals/app_service_internals_ui.h"
#include "chrome/browser/ui/webui/autofill_ml_internals/autofill_ml_internals_ui.h"
#include "chrome/browser/ui/webui/color_pipeline_internals/color_pipeline_internals_ui.h"
#include "chrome/browser/ui/webui/commerce/shopping_insights_side_panel_ui.h"
#include "chrome/browser/ui/webui/craft/craft_ui.h"
#include "chrome/browser/ui/webui/critical_actions/critical_actions_ui.h"
#include "chrome/browser/ui/webui/downloads/downloads_ui.h"
#include "chrome/browser/ui/webui/drive_picker_host/drive_picker_host_ui.h"
#include "chrome/browser/ui/webui/feedback/feedback_ui.h"
#include "chrome/browser/ui/webui/infobar_internals/infobar_internals_ui.h"
#include "chrome/browser/ui/webui/inspect/inspect_ui.h"
#if BUILDFLAG(ENABLE_SESSION_SERVICE)
#include "chrome/browser/ui/webui/internals/internals_ui.h"
#include "chrome/browser/ui/webui/tab_strip_internals/tab_strip_internals_ui.h"
#endif  // BUILDFLAG(ENABLE_SESSION_SERVICE)
#include "chrome/browser/ui/webui/indigo_internals/indigo_internals_ui.h"
#include "chrome/browser/ui/webui/iwa_dev/iwa_dev_ui.h"
#include "chrome/browser/ui/webui/media_router/media_router_internals_ui.h"
#include "chrome/browser/ui/webui/multistep_filter_internals/multistep_filter_internals_ui.h"
#if BUILDFLAG(ENABLE_WEBUI_NTP)
#include "chrome/browser/ui/webui/new_tab_footer/new_tab_footer_ui.h"
#include "chrome/browser/ui/webui/ntp/new_tab_ui.h"
#endif  // BUILDFLAG(ENABLE_WEBUI_NTP)
#include "chrome/browser/ui/webui/omnibox_everywhere/omnibox_everywhere_ui.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_ui.h"
#include "chrome/browser/ui/webui/on_device_internals/on_device_internals_ui.h"
#include "chrome/browser/ui/webui/organizer_panel/organizer_panel_ui.h"
#include "chrome/browser/ui/webui/page_action_internals/page_action_internals_ui.h"
#include "chrome/browser/ui/webui/password_manager/password_manager_ui.h"
#include "chrome/browser/ui/webui/profile_internals/profile_internals_ui.h"
#include "chrome/browser/ui/webui/search_engine_choice/search_engine_choice_ui.h"
#include "chrome/browser/ui/webui/settings/settings_ui.h"
#include "chrome/browser/ui/webui/side_panel/actor_task/actor_task_side_panel_ui.h"
#include "chrome/browser/ui/webui/side_panel/bookmarks/bookmarks_side_panel_ui.h"
#include "chrome/browser/ui/webui/side_panel/comments/comments_side_panel_ui.h"
#include "chrome/browser/ui/webui/side_panel/history_clusters/history_clusters_side_panel_ui.h"
#include "chrome/browser/ui/webui/side_panel/reading_list/reading_list_ui.h"
#include "chrome/browser/ui/webui/side_panel/tabs_from_other_devices/tabs_from_other_devices_side_panel_ui.h"
#include "chrome/browser/ui/webui/support_tool/support_tool_ui.h"
#include "chrome/browser/ui/webui/system/system_info_ui.h"
#include "chrome/browser/ui/webui/tab_search/tab_search_ui.h"
#include "chrome/browser/ui/webui/user_education_internals/user_education_internals_ui.h"
#include "chrome/browser/ui/webui/web_app_internals/web_app_internals_ui.h"
#include "chrome/browser/ui/webui/webnn_internals/webnn_internals_ui.h"
#include "chrome/browser/ui/webui/webui_gallery/webui_gallery_ui.h"
#include "chrome/browser/ui/webui/webui_js_error/webui_js_error_ui.h"
#else  // !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/webui/chrome_finds_internals/chrome_finds_internals_ui.h"
#include "chrome/browser/ui/webui/feed_internals/feed_internals_ui.h"
#include "chrome/browser/ui/webui/notifications_internals/notifications_internals_ui.h"
#include "chrome/browser/ui/webui/tabstrip_ntb/tabstrip_ntb_ui.h"
#include "chrome/browser/ui/webui/webapks/webapks_ui.h"
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "chrome/browser/glic/tab_picker/glic_tab_picker_ui.h"
#include "chrome/browser/ui/webui/extensions/extensions_ui.h"
#endif  // !BUILDFLAG(ENABLE_EXTENSIONS_CORE)

#if BUILDFLAG(ENABLE_EXTENSIONS)
#include "chrome/browser/ui/webui/extensions_zero_state_promo/zero_state_promo_ui.h"
#endif  // ENABLE_EXTENSIONS

#if BUILDFLAG(ENABLE_PRINT_PREVIEW)
#include "chrome/browser/ui/webui/print_preview/print_preview_ui.h"
#endif  // BUILDFLAG(ENABLE_PRINT_PREVIEW)

#if BUILDFLAG(IS_CHROMEOS)
#include "base/check_is_test.h"
#include "chrome/browser/ui/webui/ash/config/ash_web_ui_config_manager.h"
#include "chrome/browser/ui/webui/ash/dlp_internals/dlp_internals_ui.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(CHROME_ROOT_STORE_CERT_MANAGEMENT_UI)
#include "chrome/browser/ui/webui/certificate_manager/certificate_manager_ui.h"
#endif  // BUILDFLAG(CHROME_ROOT_STORE_CERT_MANAGEMENT_UI)

#if BUILDFLAG(IS_WIN)
#include "chrome/browser/ui/webui/conflicts/conflicts_ui.h"
#include "chrome/browser/ui/webui/default_browser/visual_guided_setter_ui.h"
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#include "chrome/browser/ui/webui/app_settings/web_app_settings_ui.h"
#include "chrome/browser/ui/webui/browser_switch/browser_switch_ui.h"
#include "chrome/browser/ui/webui/signin/history_sync_optin/history_sync_optin_ui.h"
#include "chrome/browser/ui/webui/updater/updater_ui.h"
#include "chrome/browser/ui/webui/whats_new/whats_new_ui.h"
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || \
    BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/webui/sandbox/sandbox_internals_ui.h"
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) ||
        // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_DESKTOP_ANDROID)
#include "chrome/browser/ui/webui/discards/discards_ui.h"
#endif

#if BUILDFLAG(ENABLE_TTC_DEBUG_TOOLS)
#include "chrome/browser/ttc/debug/ttc_internals_ui.h"
#endif  // BUILDFLAG(ENABLE_TTC_DEBUG_TOOLS)

#if BUILDFLAG(ENABLE_DICE_SUPPORT) || BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ui/webui/signin/batch_upload_ui.h"
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT) || BUILDFLAG(IS_CHROMEOS)
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
#include "chrome/browser/ui/webui/feature_showcase/feature_showcase_ui.h"
#include "chrome/browser/ui/webui/signin/cross_device_signin_qr_bubble_ui.h"
#include "chrome/browser/ui/webui/signin/dice_web_signin_intercept_ui.h"
#include "chrome/browser/ui/webui/signin/signout_confirmation/signout_confirmation_ui.h"
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ui/webui/signin/inline_login_ui.h"
#endif

#if !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/webui/default_browser/default_browser_modal_ui.h"
#include "chrome/browser/ui/webui/intro/intro_ui.h"
#include "chrome/browser/ui/webui/signin/managed_user_profile_notice_ui.h"
#include "chrome/browser/ui/webui/signin/profile_customization_ui.h"
#include "chrome/browser/ui/webui/signin/profile_picker_ui.h"
#include "chrome/browser/ui/webui/signin/signin_email_confirmation_ui.h"
#include "chrome/browser/ui/webui/signin/signin_error_ui.h"
#endif  //  !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(ENABLE_ON_DEVICE_TRANSLATION) && !BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ui/webui/on_device_translation_internals/on_device_translation_internals_ui.h"
#endif  // BUILDFLAG(ENABLE_ON_DEVICE_TRANSLATION) && !BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
#include "chrome/browser/ui/webui/reset_password/reset_password_ui.h"
#include "chrome/browser/ui/webui/safe_browsing/chrome_safe_browsing_ui.h"
#endif

#if BUILDFLAG(ENTERPRISE_WATERMARK)
#include "chrome/browser/ui/webui/watermark/watermark_ui.h"
#endif

#if BUILDFLAG(IS_MAC)
#include "chrome/browser/ui/webui/unexportable_keys_internals/unexportable_keys_internals_ui.h"
#endif  // BUILDFLAG(IS_MAC)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ui/webui/skills/skills_ui.h"
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
        // BUILDFLAG(IS_CHROMEOS)

void RegisterChromeWebUIConfigs() {
  // Don't add calls to `AddWebUIConfig()` for Ash-specific WebUIs here. Add
  // them to `AshWebUIConfigManager::RegisterWebUIConfigs()` in
  // ash_web_ui_config_manager.cc.
#if BUILDFLAG(IS_CHROMEOS)
  if (auto* ash_webui_config_manager =
          ash::AshWebUIConfigManager::GetInstance()) {
    ash_webui_config_manager->RegisterWebUIConfigs();
  } else {
    // AshWebUIConfigManager is created in
    // ChromeBrowserMainPartsAsh::PreProfileInit() and is not instantiated in
    // unit tests by default. Unit tests that require specific WebUIs should
    // register their configs individually in test fixtures.
    CHECK_IS_TEST();
  }
#endif  // BUILDFLAG(IS_CHROMEOS)

  auto& map = content::WebUIConfigMap::GetInstance();
  map.AddWebUIConfig(std::make_unique<AccessibilityUIConfig>());
  map.AddWebUIConfig(std::make_unique<AutofillInternalsUIConfig>());
  map.AddWebUIConfig(std::make_unique<BluetoothInternalsUIConfig>());
  map.AddWebUIConfig(
      std::make_unique<browser_actuator::BrowserActuatorInternalsUIConfig>());
  map.AddWebUIConfig(std::make_unique<chrome_urls::ChromeUrlsUIConfig>());
  map.AddWebUIConfig(std::make_unique<chromeos::DeviceLogUIConfig>());
  map.AddWebUIConfig(std::make_unique<CrashesUIConfig>());
  map.AddWebUIConfig(std::make_unique<commerce::CommerceInternalsUIConfig>());
  map.AddWebUIConfig(std::make_unique<ActorInternalsUIConfig>());
  map.AddWebUIConfig(std::make_unique<ComponentsUIConfig>());
  map.AddWebUIConfig(std::make_unique<ContextHubUIConfig>());
  map.AddWebUIConfig(std::make_unique<ContextualTasksUIConfig>());
  map.AddWebUIConfig(
      std::make_unique<security_interstitials::ConnectionHelpUIConfig>());
  map.AddWebUIConfig(
      std::make_unique<enterprise_connectors::ConnectorsInternalsUIConfig>());
  map.AddWebUIConfig(
      std::make_unique<content_settings_internals::ContentSettingsUIConfig>());
  map.AddWebUIConfig(std::make_unique<ConstrainedWebDialogUIConfig>());
  map.AddWebUIConfig(std::make_unique<CreditsUIConfig>());
  map.AddWebUIConfig(std::make_unique<DataSharingInternalsUIConfig>());
  map.AddWebUIConfig(std::make_unique<DownloadInternalsUIConfig>());
  map.AddWebUIConfig(std::make_unique<FamilyLinkUserInternalsUIConfig>());
  map.AddWebUIConfig(std::make_unique<FlagsUIConfig>());
  map.AddWebUIConfig(std::make_unique<glic::GlicExperimentalOptInUIConfig>());
  map.AddWebUIConfig(std::make_unique<glic::GlicUIConfig>());
  map.AddWebUIConfig(std::make_unique<GCMInternalsUIConfig>());
  map.AddWebUIConfig(
      std::make_unique<
          history_clusters_internals::HistoryClustersInternalsUIConfig>());
  map.AddWebUIConfig(std::make_unique<InternalDebugPagesDisabledUIConfig>());
  map.AddWebUIConfig(std::make_unique<InterstitialUIConfig>());
  map.AddWebUIConfig(std::make_unique<LocalStateUIConfig>());
  map.AddWebUIConfig(std::make_unique<LocationInternalsUIConfig>());
  map.AddWebUIConfig(std::make_unique<ManagementUIConfig>());
  map.AddWebUIConfig(std::make_unique<MediaEngagementUIConfig>());
  map.AddWebUIConfig(std::make_unique<MetricsInternalsUIConfig>());
  map.AddWebUIConfig(std::make_unique<NetExportUIConfig>());
  map.AddWebUIConfig(std::make_unique<NetInternalsUIConfig>());
  map.AddWebUIConfig(std::make_unique<notebooks::NotebooksInternalsUIConfig>());
  map.AddWebUIConfig(std::make_unique<NTPTilesInternalsUIConfig>());
  map.AddWebUIConfig(std::make_unique<OmniboxInternalsUIConfig>());
  map.AddWebUIConfig(std::make_unique<OptimizationGuideInternalsUIConfig>());
  map.AddWebUIConfig(std::make_unique<PasswordManagerInternalsUIConfig>());
  map.AddWebUIConfig(std::make_unique<PolicyUIConfig>());
  map.AddWebUIConfig(std::make_unique<PredictorsUIConfig>());
  map.AddWebUIConfig(
      std::make_unique<private_ai::PrivateAiInternalsUIConfig>());
  map.AddWebUIConfig(
      std::make_unique<
          security_interstitials::KnownInterceptionDisclosureUIConfig>());
  map.AddWebUIConfig(std::make_unique<SavedTabGroupsUnsupportedUIConfig>());
  map.AddWebUIConfig(std::make_unique<SegmentationInternalsUIConfig>());
  map.AddWebUIConfig(std::make_unique<SignInInternalsUIConfig>());
  map.AddWebUIConfig(std::make_unique<
                     subresource_filter::SubresourceFilterInternalsUIConfig>());
  map.AddWebUIConfig(std::make_unique<SiteEngagementUIConfig>());
  map.AddWebUIConfig(std::make_unique<SuggestInternalsUIConfig>());
  map.AddWebUIConfig(std::make_unique<SyncInternalsUIConfig>());
  map.AddWebUIConfig(std::make_unique<TranslateInternalsUIConfig>());
  map.AddWebUIConfig(std::make_unique<UsbInternalsUIConfig>());
  map.AddWebUIConfig(std::make_unique<user_actions_ui::UserActionsUIConfig>());
  map.AddWebUIConfig(std::make_unique<VersionUIConfig>());
  map.AddWebUIConfig(std::make_unique<WebRtcLogsUIConfig>());
  map.AddWebUIConfig(std::make_unique<RegionalCapabilitiesInternalsUIConfig>());
#if BUILDFLAG(ENABLE_WEBUI_NTP)
  map.AddWebUIConfig(std::make_unique<NewTabPageUIConfig>());
  map.AddWebUIConfig(std::make_unique<NewTabPageThirdPartyUIConfig>());
  map.AddWebUIConfig(std::make_unique<CustomizeChromeUIConfig>());
#endif  // BUILDFLAG(ENABLE_WEBUI_NTP)

#if BUILDFLAG(ENABLE_WEBUI_CERTIFICATE_VIEWER)
  map.AddWebUIConfig(std::make_unique<CertificateViewerUIConfig>());
#endif

#if BUILDFLAG(ENABLE_WEBUI_BOOKMARKS)
  map.AddWebUIConfig(std::make_unique<BookmarksUIConfig>());
#endif  // BUILDFLAG(ENABLE_WEBUI_BOOKMARKS)

#if BUILDFLAG(ENABLE_WEBUI_HISTORY)
  map.AddWebUIConfig(std::make_unique<HistoryUIConfig>());
#endif  // BUILDFLAG(ENABLE_WEBUI_HISTORY)

#if BUILDFLAG(IS_ANDROID)
  map.AddWebUIConfig(
      std::make_unique<chrome_finds_internals::ChromeFindsInternalsUIConfig>());
  map.AddWebUIConfig(std::make_unique<FeedInternalsUIConfig>());
  map.AddWebUIConfig(std::make_unique<NotificationsInternalsUIConfig>());
  map.AddWebUIConfig(std::make_unique<tabstrip_ntb::TabStripNtbUIConfig>());
  map.AddWebUIConfig(std::make_unique<WebApksUIConfig>());
#else  // BUILDFLAG(IS_ANDROID)
#if !BUILDFLAG(IS_CHROMEOS)
  map.AddWebUIConfig(std::make_unique<AppHomeUIConfig>());
#endif  // !BUILDFLAG(IS_CHROMEOS)
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  map.AddWebUIConfig(std::make_unique<media_router::CastFeedbackUIConfig>());
#endif  // BUILDFLAG(GOOGLE_CHROME_BRANDING)
  map.AddWebUIConfig(std::make_unique<media_router::AccessCodeCastUIConfig>());
  map.AddWebUIConfig(std::make_unique<actor::ui::ActorOverlayUIConfig>());
  map.AddWebUIConfig(std::make_unique<ActorTaskSidePanelUIConfig>());
  map.AddWebUIConfig(std::make_unique<AgentPermissionPromptUIConfig>());
  map.AddWebUIConfig(std::make_unique<AgentsFlyoutUIConfig>());
  map.AddWebUIConfig(std::make_unique<AppServiceInternalsUIConfig>());
  map.AddWebUIConfig(std::make_unique<AutofillMlInternalsUIConfig>());
  map.AddWebUIConfig(std::make_unique<BookmarksSidePanelUIConfig>());
  map.AddWebUIConfig(std::make_unique<ColorPipelineInternalsUIConfig>());
  map.AddWebUIConfig(std::make_unique<CommentsSidePanelUIConfig>());
  map.AddWebUIConfig(
      std::make_unique<
          contextual_cueing_internals::ContextualCueingInternalsUIConfig>());
  map.AddWebUIConfig(std::make_unique<craft::CraftUIConfig>());
  map.AddWebUIConfig(
      std::make_unique<critical_actions::CriticalActionsInternalsUIConfig>());
  map.AddWebUIConfig(std::make_unique<DownloadsUIConfig>());
  map.AddWebUIConfig(std::make_unique<DrivePickerHostUIConfig>());
  map.AddWebUIConfig(std::make_unique<FeedbackUIConfig>());
  map.AddWebUIConfig(std::make_unique<HistoryClustersSidePanelUIConfig>());
  map.AddWebUIConfig(std::make_unique<InfobarInternalsUIConfig>());
  map.AddWebUIConfig(std::make_unique<InspectUIConfig>());
#if BUILDFLAG(ENABLE_SESSION_SERVICE)
  map.AddWebUIConfig(std::make_unique<InternalsUIConfig>());
  map.AddWebUIConfig(std::make_unique<TabStripInternalsUIConfig>());
#endif  // BUILDFLAG(ENABLE_SESSION_SERVICE)
  map.AddWebUIConfig(std::make_unique<IwaDevUIConfig>());
  map.AddWebUIConfig(
      std::make_unique<media_router::MediaRouterInternalsUIConfig>());
  map.AddWebUIConfig(
      std::make_unique<
          multistep_filter_internals::MultistepFilterInternalsUIConfig>());
#if BUILDFLAG(ENABLE_WEBUI_NTP)
  map.AddWebUIConfig(std::make_unique<NewTabFooterUIConfig>());
#endif  // BUILDFLAG(ENABLE_WEBUI_NTP)
  map.AddWebUIConfig(std::make_unique<NewTabUIConfig>());
  map.AddWebUIConfig(std::make_unique<OmniboxEverywhereUIConfig>());
  map.AddWebUIConfig(std::make_unique<OmniboxPopupUIConfig>());
  map.AddWebUIConfig(std::make_unique<OrganizerPanelUIConfig>());
  map.AddWebUIConfig(
      std::make_unique<on_device_internals::OnDeviceInternalsUIConfig>());
  map.AddWebUIConfig(std::make_unique<PageActionInternalsUIConfig>());
  map.AddWebUIConfig(std::make_unique<PasswordManagerUIConfig>());
  map.AddWebUIConfig(std::make_unique<ProfileInternalsUIConfig>());
  map.AddWebUIConfig(std::make_unique<ReadingListUIConfig>());
  map.AddWebUIConfig(std::make_unique<SearchEngineChoiceUIConfig>());
  map.AddWebUIConfig(std::make_unique<settings::SettingsUIConfig>());
  map.AddWebUIConfig(std::make_unique<ShoppingInsightsSidePanelUIConfig>());
  map.AddWebUIConfig(std::make_unique<SupportToolUIConfig>());
  map.AddWebUIConfig(std::make_unique<SystemInfoUIConfig>());
  map.AddWebUIConfig(std::make_unique<TabSearchUIConfig>());
  map.AddWebUIConfig(std::make_unique<TabsFromOtherDevicesUIConfig>());
  map.AddWebUIConfig(std::make_unique<TermsUIConfig>());
  map.AddWebUIConfig(std::make_unique<UserEducationInternalsUIConfig>());
  map.AddWebUIConfig(std::make_unique<WebAppInternalsUIConfig>());
  map.AddWebUIConfig(std::make_unique<WebNNInternalsUIConfig>());
  map.AddWebUIConfig(std::make_unique<IndigoInternalsUIConfig>());
  map.AddWebUIConfig(std::make_unique<WebUIBrowserUIConfig>());
  map.AddWebUIConfig(std::make_unique<WebuiGalleryUIConfig>());
  map.AddWebUIConfig(std::make_unique<WebUIJsErrorUIConfig>());
  map.AddWebUIConfig(std::make_unique<WebUIToolbarConfig>());
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_OPENBSD)
  map.AddWebUIConfig(std::make_unique<LinuxProxyConfigUI>());
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) ||
        // BUILDFLAG(IS_OPENBSD)

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  map.AddWebUIConfig(std::make_unique<extensions::ExtensionsUIConfig>());
  map.AddWebUIConfig(std::make_unique<glic::GlicTabPickerUIConfig>());
#endif  // !BUILDFLAG(ENABLE_EXTENSIONS_CORE)

#if BUILDFLAG(ENABLE_EXTENSIONS)
  map.AddWebUIConfig(
      std::make_unique<extensions::ZeroStatePromoControllerConfig>());
#endif  // !BUILDFLAG(ENABLE_EXTENSIONS)

#if BUILDFLAG(ENABLE_PRINT_PREVIEW)
  map.AddWebUIConfig(std::make_unique<printing::PrintPreviewUIConfig>());
#endif  // BUILDFLAG(ENABLE_PRINT_PREVIEW)

#if BUILDFLAG(CHROME_ROOT_STORE_CERT_MANAGEMENT_UI)
  map.AddWebUIConfig(std::make_unique<CertificateManagerUIConfig>());
#endif  // BUILDFLAG(CHROME_ROOT_STORE_CERT_MANAGEMENT_UI)

#if BUILDFLAG(IS_CHROMEOS)
  map.AddWebUIConfig(std::make_unique<policy::DlpInternalsUIConfig>());
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_WIN)
  map.AddWebUIConfig(std::make_unique<ConflictsUIConfig>());
  map.AddWebUIConfig(std::make_unique<VisualGuidedSetterUIConfig>());
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  map.AddWebUIConfig(std::make_unique<BrowserSwitchUIConfig>());
  map.AddWebUIConfig(std::make_unique<HistorySyncOptinUIConfig>());
  map.AddWebUIConfig(std::make_unique<WebAppSettingsUIConfig>());
  map.AddWebUIConfig(std::make_unique<WhatsNewUIConfig>());
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(ENABLE_ON_DEVICE_TRANSLATION) && !BUILDFLAG(IS_CHROMEOS)
  map.AddWebUIConfig(std::make_unique<OnDeviceTranslationInternalsUIConfig>());
#endif  // BUILDFLAG(ENABLE_ON_DEVICE_TRANSLATION) && !BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || \
    BUILDFLAG(IS_ANDROID)
  map.AddWebUIConfig(std::make_unique<SandboxInternalsUIConfig>());
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) ||
        // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_DESKTOP_ANDROID)
  map.AddWebUIConfig(std::make_unique<DiscardsUIConfig>());
#endif

#if BUILDFLAG(ENABLE_TTC_DEBUG_TOOLS)
  map.AddWebUIConfig(std::make_unique<ttc::TtcInternalsUIConfig>());
#endif  // BUILDFLAG(ENABLE_TTC_DEBUG_TOOLS)

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX)
  map.AddWebUIConfig(std::make_unique<UpdaterUIConfig>());
#endif  // BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)

#if BUILDFLAG(ENABLE_DICE_SUPPORT) || BUILDFLAG(IS_CHROMEOS)
  map.AddWebUIConfig(std::make_unique<BatchUploadUIConfig>());
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT) || BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  map.AddWebUIConfig(std::make_unique<CrossDeviceSigninQrBubbleUIConfig>());
  map.AddWebUIConfig(std::make_unique<DiceWebSigninInterceptUIConfig>());
  map.AddWebUIConfig(std::make_unique<FeatureShowcaseUIConfig>());
  map.AddWebUIConfig(std::make_unique<SignoutConfirmationUIConfig>());
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)
  map.AddWebUIConfig(std::make_unique<InlineLoginUIConfig>());
#endif

#if !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_ANDROID)
  map.AddWebUIConfig(std::make_unique<DefaultBrowserModalUIConfig>());
  map.AddWebUIConfig(std::make_unique<ManagedUserProfileNoticeUIConfig>());
  map.AddWebUIConfig(std::make_unique<IntroUIConfig>());
  map.AddWebUIConfig(std::make_unique<ProfileCustomizationUIConfig>());
  map.AddWebUIConfig(std::make_unique<ProfilePickerUIConfig>());
  map.AddWebUIConfig(std::make_unique<SigninErrorUIConfig>());
  map.AddWebUIConfig(std::make_unique<SigninEmailConfirmationUIConfig>());
#endif  //  !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
  map.AddWebUIConfig(std::make_unique<ResetPasswordUIConfig>());
  map.AddWebUIConfig(
      std::make_unique<safe_browsing::ChromeSafeBrowsingUIConfig>());
#endif

#if BUILDFLAG(ENTERPRISE_WATERMARK)
  map.AddWebUIConfig(std::make_unique<WatermarkUIConfig>());
#endif

#if BUILDFLAG(IS_MAC)
  map.AddWebUIConfig(std::make_unique<UnexportableKeysInternalsUIConfig>());
#endif  // BUILDFLAG(IS_MAC)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
  map.AddWebUIConfig(std::make_unique<skills::SkillsUIConfig>());
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
        // BUILDFLAG(IS_CHROMEOS)
}
