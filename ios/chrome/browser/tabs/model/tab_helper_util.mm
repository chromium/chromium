// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/tabs/model/tab_helper_util.h"

#import "base/check_deref.h"
#import "base/feature_list.h"
#import "components/breadcrumbs/core/breadcrumbs_status.h"
#import "components/commerce/ios/browser/commerce_tab_helper.h"
#import "components/data_sharing/public/features.h"
#import "components/enterprise/browser/reporting/reporting_features.h"
#import "components/favicon/core/favicon_service.h"
#import "components/favicon/ios/web_favicon_driver.h"
#import "components/history/core/browser/top_sites.h"
#import "components/history/ios/browser/web_state_top_sites_observer.h"
#import "components/keyed_service/core/service_access_type.h"
#import "components/language/ios/browser/ios_language_detection_tab_helper.h"
#import "components/omnibox/common/omnibox_features.h"
#import "components/safe_browsing/core/common/features.h"
#import "components/safe_browsing/ios/browser/safe_browsing_url_allow_list.h"
#import "components/supervised_user/core/common/features.h"
#import "components/ukm/ios/ukm_url_recorder.h"
#import "components/webauthn/ios/features.h"
#import "components/webauthn/ios/passkey_tab_helper.h"
#import "ios/chrome/browser/aim/model/aim_tab_helper.h"
#import "ios/chrome/browser/aim/model/ios_chrome_aim_eligibility_service_factory.h"
#import "ios/chrome/browser/app_launcher/model/app_launcher_abuse_detector.h"
#import "ios/chrome/browser/app_launcher/model/app_launcher_tab_helper.h"
#import "ios/chrome/browser/autofill/model/autofill_tab_helper.h"
#import "ios/chrome/browser/autofill/model/bottom_sheet/autofill_bottom_sheet_tab_helper.h"
#import "ios/chrome/browser/autofill/model/form_suggestion_tab_helper.h"
#import "ios/chrome/browser/browser_content/model/edit_menu_tab_helper.h"
#import "ios/chrome/browser/cobrowse/model/assistant_aim_tab_helper.h"
#import "ios/chrome/browser/cobrowse/model/cobrowse_tab_helper.h"
#import "ios/chrome/browser/collaboration/model/data_sharing_tab_helper.h"
#import "ios/chrome/browser/commerce/model/price_alert_util.h"
#import "ios/chrome/browser/commerce/model/price_notifications/price_notifications_tab_helper.h"
#import "ios/chrome/browser/commerce/model/push_notification/push_notification_feature.h"
#import "ios/chrome/browser/commerce/model/shopping_persisted_data_tab_helper.h"
#import "ios/chrome/browser/commerce/model/shopping_service_factory.h"
#import "ios/chrome/browser/complex_tasks/model/ios_task_tab_helper.h"
#import "ios/chrome/browser/content_settings/model/host_content_settings_map_factory.h"
#import "ios/chrome/browser/contextual_panel/model/contextual_panel_model_service.h"
#import "ios/chrome/browser/contextual_panel/model/contextual_panel_model_service_factory.h"
#import "ios/chrome/browser/contextual_panel/model/contextual_panel_tab_helper.h"
#import "ios/chrome/browser/crash_report/model/breadcrumbs/breadcrumb_manager_tab_helper.h"
#import "ios/chrome/browser/download/model/ar_quick_look_tab_helper.h"
#import "ios/chrome/browser/download/model/document_download_tab_helper.h"
#import "ios/chrome/browser/download/model/download_manager_tab_helper.h"
#import "ios/chrome/browser/download/model/pass_kit_tab_helper.h"
#import "ios/chrome/browser/download/model/safari_download_tab_helper.h"
#import "ios/chrome/browser/download/model/vcard_tab_helper.h"
#import "ios/chrome/browser/drive/model/drive_tab_helper.h"
#import "ios/chrome/browser/enterprise/connectors/device_trust/model/device_trust_challenge_tab_helper.h"
#import "ios/chrome/browser/enterprise/connectors/device_trust/model/device_trust_service_factory_ios.h"
#import "ios/chrome/browser/enterprise/connectors/device_trust/model/device_trust_util.h"
#import "ios/chrome/browser/enterprise/data_controls/model/data_controls_tab_helper.h"
#import "ios/chrome/browser/enterprise/data_protection/model/data_protection_tab_helper.h"
#import "ios/chrome/browser/enterprise/proxy/model/enterprise_proxy_error_service_factory_ios.h"
#import "ios/chrome/browser/enterprise/proxy/model/enterprise_proxy_tab_helper.h"
#import "ios/chrome/browser/enterprise/proxy/model/proxy_service_controller.h"
#import "ios/chrome/browser/enterprise/proxy/model/proxy_service_controller_factory.h"
#import "ios/chrome/browser/favicon/model/favicon_service_factory.h"
#import "ios/chrome/browser/find_in_page/model/find_tab_helper.h"
#import "ios/chrome/browser/history/model/history_service_factory.h"
#import "ios/chrome/browser/history/model/history_tab_helper.h"
#import "ios/chrome/browser/history/model/top_sites_factory.h"
#import "ios/chrome/browser/https_upgrades/model/https_only_mode_upgrade_tab_helper.h"
#import "ios/chrome/browser/https_upgrades/model/https_upgrade_service_factory.h"
#import "ios/chrome/browser/https_upgrades/model/typed_navigation_upgrade_tab_helper.h"
#import "ios/chrome/browser/infobars/model/infobar_badge_tab_helper.h"
#import "ios/chrome/browser/infobars/model/infobar_manager_impl.h"
#import "ios/chrome/browser/infobars/model/overlays/default_infobar_overlay_request_factory.h"
#import "ios/chrome/browser/infobars/model/overlays/infobar_overlay_request_inserter.h"
#import "ios/chrome/browser/infobars/model/overlays/infobar_overlay_tab_helper.h"
#import "ios/chrome/browser/infobars/model/overlays/translate_overlay_tab_helper.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_dialog_dismissal_tab_helper.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_tab_helper.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_tab_helper.h"
#import "ios/chrome/browser/intelligence/contextual_cueing/contextual_cueing_tab_helper.h"
#import "ios/chrome/browser/intelligence/contextual_cueing/features.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/itunes_urls/model/itunes_urls_handler_tab_helper.h"
#import "ios/chrome/browser/lens/model/lens_tab_helper.h"
#import "ios/chrome/browser/lens_overlay/model/lens_overlay_tab_helper.h"
#import "ios/chrome/browser/lens_overlay/public/lens_overlay_availability.h"
#import "ios/chrome/browser/link_to_text/model/link_to_text_tab_helper.h"
#import "ios/chrome/browser/location_bar/badge/model/location_bar_badge_tab_helper.h"
#import "ios/chrome/browser/metrics/model/pageload_foreground_duration_tab_helper.h"
#import "ios/chrome/browser/mini_map/model/mini_map_tab_helper.h"
#import "ios/chrome/browser/ntp/model/new_tab_page_tab_helper.h"
#import "ios/chrome/browser/optimization_guide/model/optimization_guide_service.h"
#import "ios/chrome/browser/optimization_guide/model/optimization_guide_service_factory.h"
#import "ios/chrome/browser/optimization_guide/model/optimization_guide_tab_helper.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request_queue.h"
#import "ios/chrome/browser/overscroll_actions/model/overscroll_actions_tab_helper.h"
#import "ios/chrome/browser/page_info/features/features.h"
#import "ios/chrome/browser/page_info/model/about_this_site_tab_helper.h"
#import "ios/chrome/browser/passwords/model/actor_login/ios_chrome_actor_login_delegate_client.h"
#import "ios/chrome/browser/passwords/model/ios_chrome_account_password_store_factory.h"
#import "ios/chrome/browser/passwords/model/password_controller.h"
#import "ios/chrome/browser/passwords/model/password_tab_helper.h"
#import "ios/chrome/browser/passwords/model/well_known_change_password_tab_helper.h"
#import "ios/chrome/browser/payments/model/web_payments_metrics_recorder.h"
#import "ios/chrome/browser/permissions/model/permissions_tab_helper.h"
#import "ios/chrome/browser/policy/model/reporting/saas_usage/saas_usage_reporting_controller_factory_ios.h"
#import "ios/chrome/browser/policy/model/reporting/saas_usage/saas_usage_tab_helper.h"
#import "ios/chrome/browser/policy_url_blocking/model/policy_url_blocking_tab_helper.h"
#import "ios/chrome/browser/reader_mode/model/reader_mode_tab_helper.h"
#import "ios/chrome/browser/reading_list/model/reading_list_model_factory.h"
#import "ios/chrome/browser/reading_list/model/reading_list_web_state_observer.h"
#import "ios/chrome/browser/safe_browsing/model/safe_browsing_client_factory.h"
#import "ios/chrome/browser/safe_browsing/model/suspicious_site_tab_helper.h"
#import "ios/chrome/browser/safe_browsing/model/tailored_security/tailored_security_service_factory.h"
#import "ios/chrome/browser/safe_browsing/model/tailored_security/tailored_security_tab_helper.h"
#import "ios/chrome/browser/search_engines/model/search_engine_tab_helper.h"
#import "ios/chrome/browser/search_engines/model/template_url_service_factory.h"
#import "ios/chrome/browser/send_tab_to_self/model/send_tab_to_self_tab_helper.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/sharing/model/share_file_download_tab_helper.h"
#import "ios/chrome/browser/snapshots/model/snapshot_source_tab_helper.h"
#import "ios/chrome/browser/snapshots/model/snapshot_tab_helper.h"
#import "ios/chrome/browser/ssl/model/captive_portal_tab_helper.h"
#import "ios/chrome/browser/supervised_user/model/supervised_user_error_container.h"
#import "ios/chrome/browser/supervised_user/model/supervised_user_url_filter_tab_helper.h"
#import "ios/chrome/browser/tabs/model/ios_chrome_synced_tab_delegate.h"
#import "ios/chrome/browser/tabs/model/tab_helper_attacher.h"
#import "ios/chrome/browser/translate/model/chrome_ios_translate_client.h"
#import "ios/chrome/browser/translate/model/translate_pdf_metric_logger.h"
#import "ios/chrome/browser/voice/model/voice_search_navigations_tab_helper.h"
#import "ios/chrome/browser/web/model/annotations/annotations_tab_helper.h"
#import "ios/chrome/browser/web/model/blocked_popup_tab_helper.h"
#import "ios/chrome/browser/web/model/choose_file/choose_file_tab_helper.h"
#import "ios/chrome/browser/web/model/choose_file/last_tap_location_tab_helper.h"
#import "ios/chrome/browser/web/model/features.h"
#import "ios/chrome/browser/web/model/font_size/font_size_tab_helper.h"
#import "ios/chrome/browser/web/model/image_fetch/image_fetch_tab_helper.h"
#import "ios/chrome/browser/web/model/invalid_url_tab_helper.h"
#import "ios/chrome/browser/web/model/load_timing_tab_helper.h"
#import "ios/chrome/browser/web/model/page_placeholder_tab_helper.h"
#import "ios/chrome/browser/web/model/print/print_tab_helper.h"
#import "ios/chrome/browser/web/model/repost_form_tab_helper.h"
#import "ios/chrome/browser/web/model/sad_tab_tab_helper.h"
#import "ios/chrome/browser/web/model/variations_header_redirect_tab_helper.h"
#import "ios/chrome/browser/web/model/web_performance_metrics/web_performance_metrics_tab_helper.h"
#import "ios/chrome/browser/web/model/web_view_proxy/web_view_proxy_tab_helper.h"
#import "ios/chrome/browser/web_distiller/model/distiller_service_factory.h"
#import "ios/chrome/browser/web_selection/model/web_selection_tab_helper.h"
#import "ios/chrome/browser/webauthn/model/ios_chrome_passkey_client.h"
#import "ios/chrome/browser/webauthn/model/ios_passkey_model_factory.h"
#import "ios/chrome/browser/webui/model/net_export_tab_helper.h"
#import "ios/components/security_interstitials/https_only_mode/feature.h"
#import "ios/components/security_interstitials/https_only_mode/https_only_mode_container.h"
#import "ios/components/security_interstitials/ios_blocking_page_tab_helper.h"
#import "ios/components/security_interstitials/lookalikes/lookalike_url_container.h"
#import "ios/components/security_interstitials/lookalikes/lookalike_url_tab_allow_list.h"
#import "ios/components/security_interstitials/lookalikes/lookalike_url_tab_helper.h"
#import "ios/components/security_interstitials/safe_browsing/safe_browsing_client.h"
#import "ios/components/security_interstitials/safe_browsing/safe_browsing_query_manager.h"
#import "ios/components/security_interstitials/safe_browsing/safe_browsing_tab_helper.h"
#import "ios/components/security_interstitials/safe_browsing/safe_browsing_unsafe_resource_container.h"
#import "ios/public/provider/chrome/browser/cobalt/cobalt_api.h"
#import "ios/public/provider/chrome/browser/intelligence/classification_metrics_tab_helper_api.h"
#import "ios/web/common/annotations_utils.h"
#import "ios/web/common/features.h"
#import "ios/web/public/proxy/proxy_configuration_provider.h"
#import "ios/web/public/web_state.h"

void AttachTabHelpers(web::WebState* web_state, TabHelperFilter filter_flags) {
  TabHelperAttacher attacher(web_state, filter_flags);
  ProfileIOS* const profile = attacher.GetProfile();
  ProfileIOS* original_profile = profile->GetOriginalProfile();

  // When adding a new tab helper, please consider whether it should be filtered
  // out when the web_state is presented in the following context:
  // - kPrerender: Tab helpers that are not required or not used for navigation
  // should be filtered out.
  // - kLensOverlay: Tab helpers that are required for Lens UI.
  // - kReaderMode: Tab helpers that are required for Reader Mode UI.
  // - kGeminiWebModal: Tab helpers that are required for a web modal presented
  // over the Gemini surface.
  //
  // When a web state is presented by the BVC, AttachTabHelpers is called to
  // attach all tab helpers. (the method is idempotent, so it is okay to call it
  // multiple times for the same WebState).

  // Created first so that policy deciders attached below cannot hide requests
  // from WebPaymentsMetricsRecorder on a short circuit cancellation.
  attacher.CreateWhen<WebPaymentsMetricsRecorder>(
      attacher.IsForStandardNavigation());

  attacher.Create<OverlayRequestQueue>();
  attacher.Create<VoiceSearchNavigationTabHelper>();
  attacher.Create<InfoBarManagerImpl>();
  attacher.Create<FindTabHelper>();

  bool should_create_history_tab_helper =
      !attacher.IsForReaderMode() && !attacher.IsForGeminiWebModal() &&
      (!attacher.IsForLensOverlay() ||
       base::FeatureList::IsEnabled(kLensOverlayNavigationHistory));
  attacher.CreateWhen<HistoryTabHelper>(should_create_history_tab_helper);
  if (should_create_history_tab_helper && attacher.IsForLensOverlay()) {
    HistoryTabHelper::FromWebState(web_state)->EnableLensURLProcessing();
  }

  attacher.Create<LoadTimingTabHelper>();
  attacher.Create<OverscrollActionsTabHelper>();
  attacher.Create<IOSTaskTabHelper>();

  attacher.CreateWhen<ShoppingPersistedDataTabHelper>(
      attacher.IsForStandardNavigation() &&
      IsPriceAlertsEligibleForWebState(web_state));

  attacher.Create<commerce::CommerceTabHelper>(
      attacher.IsOffTheRecord(),
      commerce::ShoppingServiceFactory::GetForProfile(profile));

  // Since LensTabHelper listens for a custom scheme, it needs to be
  // created before AppLauncherTabHelper, which will filter out
  // unhandled schemes.
  attacher.CreateWhen<LensTabHelper>(attacher.IsNotInTabHelperFilter());
  attacher.CreateWhen<LensOverlayTabHelper>(attacher.IsNotInTabHelperFilter());
  attacher
      .CreateDeferredWhen<AppLauncherTabHelper>(!attacher.IsForLensOverlay() &&
                                                !attacher.IsForPrerender() &&
                                                !attacher.IsForGeminiWebModal())
      .With([&]() { return [[AppLauncherAbuseDetector alloc] init]; },
            [&]() { return attacher.IsOffTheRecord(); });
  attacher
      .CreateDeferredWhen<ReaderModeTabHelper>(
          attacher.IsNotInTabHelperFilter())
      .WithFactory<DistillerServiceFactory>(profile);

  attacher.Create<security_interstitials::IOSBlockingPageTabHelper>();
  attacher.Create<WellKnownChangePasswordTabHelper>();
  attacher.Create<InvalidUrlTabHelper>();

  attacher.CreateWhen<InfobarOverlayRequestInserter>(
      attacher.IsForStandardNavigation(), &DefaultInfobarOverlayRequestFactory);
  attacher.CreateWhen<InfobarOverlayTabHelper>(
      attacher.IsForStandardNavigation());
  attacher.CreateWhen<TranslateOverlayTabHelper>(
      attacher.IsForStandardNavigation());

  attacher.CreateWhen<FontSizeTabHelper>(
      FontSizeTabHelper::IsTextZoomEnabled());
  attacher.CreateWhen<BreadcrumbManagerTabHelper>(
      breadcrumbs::IsEnabled(GetApplicationContext()->GetLocalState()));

  attacher.Create<AnnotationsTabHelper>();
  attacher.Create<SendTabToSelfTabHelper>();

  attacher.Create<ImageFetchTabHelper>();
  attacher.Create<NewTabPageTabHelper>();
  attacher.Create<ShareFileDownloadTabHelper>();
  attacher.Create<OptimizationGuideTabHelper>();

  attacher.Create<favicon::WebFaviconDriver>(
      ios::FaviconServiceFactory::GetForProfile(
          original_profile, ServiceAccessType::IMPLICIT_ACCESS));
  attacher.Create<history::WebStateTopSitesObserver>(
      ios::TopSitesFactory::GetForProfile(original_profile).get());

  // Depends on favicon::WebFaviconDriver, must be created after it.
  attacher.Create<SearchEngineTabHelper>();

  ukm::InitializeSourceUrlRecorderForWebState(web_state);

  // Download tab helpers.
  attacher.Create<DownloadManagerTabHelper>();
  attacher.Create<SafariDownloadTabHelper>();
  attacher.Create<VcardTabHelper>();
  attacher.Create<DocumentDownloadTabHelper>();
  attacher.Create<ARQuickLookTabHelper>();
  attacher.Create<PassKitTabHelper>();
  attacher.Create<DriveTabHelper>();

  attacher.CreateWhen<ITunesUrlsHandlerTabHelper>(
      !attacher.IsForLensOverlay() && !attacher.IsForPrerender() &&
      !attacher.IsForGeminiWebModal());
  attacher.Create<PageloadForegroundDurationTabHelper>();

  attacher.Create<LookalikeUrlTabHelper>();
  attacher.Create<LookalikeUrlTabAllowList>();
  attacher.Create<LookalikeUrlContainer>();

  // TODO(crbug.com/41360476): pre-rendered WebState have lots of unnecessary
  // tab helpers for historical reasons. For the moment, AttachTabHelpers
  // allows to inhibit the creation of some of them.
  attacher.CreateWhen<SadTabTabHelper>(
      !attacher.IsForLensOverlay() && !attacher.IsForPrerender() &&
          !attacher.IsForGeminiWebModal(),
      SadTabTabHelper::kDefaultRepeatFailureInterval);
  attacher.CreateWhen<SnapshotTabHelper>(!attacher.IsForLensOverlay() &&
                                         !attacher.IsForPrerender() &&
                                         !attacher.IsForGeminiWebModal());
  attacher.CreateWhen<SnapshotSourceTabHelper>(!attacher.IsForLensOverlay() &&
                                               !attacher.IsForPrerender() &&
                                               !attacher.IsForGeminiWebModal());
  attacher.CreateWhen<PagePlaceholderTabHelper>(
      !attacher.IsForLensOverlay() && !attacher.IsForPrerender() &&
      !attacher.IsForGeminiWebModal());

  // Must be attached after `SnapshotTabHelper` because `SafeBrowsingTabHelper`
  // instantiates `ClientSideDetectionHostIOS` during construction, which
  // requires `SnapshotTabHelper` to already be attached to `web_state`.
  SafeBrowsingClient* client =
      SafeBrowsingClientFactory::GetForProfile(profile);
  attacher.Create<SafeBrowsingQueryManager>(client);
  attacher.Create<SafeBrowsingTabHelper>(client);
  attacher.Create<SafeBrowsingUrlAllowList>();
  attacher.Create<SafeBrowsingUnsafeResourceContainer>();
  // Must be attached after `SafeBrowsingQueryManager` and
  // `SafeBrowsingTabHelper` so its `SafeBrowsingQueryManager::Observer`
  // callbacks run after `SafeBrowsingTabHelper` updates pending check state.
  attacher.CreateWhen<SuspiciousSiteTabHelper>(
      !attacher.IsOffTheRecord(),
      ios::HostContentSettingsMapFactory::GetForProfile(profile));

  attacher.Create<TailoredSecurityTabHelper>(
      TailoredSecurityServiceFactory::GetForProfile(profile));
  attacher.Create<PolicyUrlBlockingTabHelper>();
  if (attacher.IsForStandardNavigation() &&
      base::FeatureList::IsEnabled(enterprise_reporting::kSaasUsageReporting)) {
    if (auto* controller = enterprise_reporting::
            SaasUsageReportingControllerFactoryIOS::GetForProfile(profile)) {
      attacher.Create<enterprise_reporting::SaasUsageTabHelper>(controller);
    }
  }

  // Supervised user services are not supported for off-the-record.
  attacher.CreateWhen<SupervisedUserURLFilterTabHelper>(
      !attacher.IsOffTheRecord());
  attacher.CreateWhen<SupervisedUserErrorContainer>(!attacher.IsOffTheRecord());

  // Must be attached before `ActorDialogDismissalTabHelper`,
  // `AutofillBottomSheetTabHelper`, and `AutofillTabHelper` so they can
  // observe `ActorTabHelper` upon construction.
  const bool is_actor_tab_helper_enabled =
      IsActorEnabled() && !attacher.IsForPrerender();
  attacher.CreateWhen<ActorTabHelper>(is_actor_tab_helper_enabled);
  attacher.CreateWhen<ActorDialogDismissalTabHelper>(
      is_actor_tab_helper_enabled);
  attacher.CreateWhen<IOSChromeActorLoginDelegateClient>(
      is_actor_tab_helper_enabled);

  attacher.CreateWhen<PasswordTabHelper>(attacher.IsNotInTabHelperFilter());
  attacher.CreateWhen<AutofillBottomSheetTabHelper>(
      attacher.IsNotInTabHelperFilter());
  attacher.CreateWhen<AutofillTabHelper>(attacher.IsNotInTabHelperFilter());

  attacher.CreateWhen<LocationBarBadgeTabHelper>(
      attacher.IsForStandardNavigation() &&
      IsLocationBarBadgeMigrationEnabled());
  attacher.CreateWhen<InfobarBadgeTabHelper>(
      attacher.IsForStandardNavigation());

  // Needs to be created after `InfobarBadgeTabHelper`.
  attacher.CreateWhen<ChromeIOSTranslateClient>(
      attacher.IsNotInTabHelperFilter(),
      InfoBarManagerImpl::FromWebState(web_state));

  attacher
      .CreateDeferredWhen<webauthn::PasskeyTabHelper>(
          attacher.IsForStandardNavigation() &&
          base::FeatureList::IsEnabled(kIOSPasskeyShim))
      .With([&]() { return IOSPasskeyModelFactory::GetForProfile(profile); },
            [&]() {
              return IOSChromeAccountPasswordStoreFactory::GetForProfile(
                  profile, ServiceAccessType::EXPLICIT_ACCESS);
            },
            [&]() {
              return std::make_unique<IOSChromePasskeyClient>(web_state);
            });

  attacher.CreateWhen<LinkToTextTabHelper>(
      base::FeatureList::IsEnabled(kSharedHighlightingIOS));

  attacher.Create<WebSelectionTabHelper>();
  attacher.Create<WebPerformanceMetricsTabHelper>();
  attacher.Create<ReadingListWebStateObserver>(
      ReadingListModelFactory::GetForProfile(profile));
  attacher.Create<PermissionsTabHelper>();
  attacher.Create<RepostFormTabHelper>();
  attacher.Create<HttpsOnlyModeUpgradeTabHelper>(
      profile->GetPrefs(), HttpsUpgradeServiceFactory::GetForProfile(profile));
  attacher.Create<HttpsOnlyModeContainer>();
  // Must be attached after `HttpsOnlyModeUpgradeTabHelper` so HTTPS-Upgrades
  // can intercept HTTPS->HTTP redirects before cleartext hits the wire (its
  // upgraded load omits `extra_headers`). Any remaining ineligible redirects
  // fall through here and have `X-Client-Data` stripped.
  attacher.CreateWhen<VariationsHeaderRedirectTabHelper>(
      IsStripVariationsHeaderOnRedirectEnabled());

  attacher
      .CreateDeferredWhen<TypedNavigationUpgradeTabHelper>(
          !attacher.IsForPrerender() &&
          base::FeatureList::IsEnabled(
              omnibox::kDefaultTypedNavigationsToHttps))
      .WithFactory<HttpsUpgradeServiceFactory>(profile);

  attacher.CreateWhen<PriceNotificationsTabHelper>(
      attacher.IsForStandardNavigation() && !attacher.IsOffTheRecord());

  attacher
      .CreateDeferredWhen<ContextualPanelTabHelper>(
          attacher.IsForStandardNavigation())
      .With([&]() {
        return ContextualPanelModelServiceFactory::GetForProfile(profile)
            ->models();
      });

  auto* optimization_guide_decider =
      OptimizationGuideServiceFactory::GetForProfile(profile);
  attacher.CreateWhen<AboutThisSiteTabHelper>(
      attacher.IsForStandardNavigation() && !attacher.IsOffTheRecord() &&
          IsAboutThisSiteFeatureEnabled() && optimization_guide_decider,
      optimization_guide_decider);

  attacher.CreateWhen<DataSharingTabHelper>(
      !attacher.IsOffTheRecord() && !attacher.IsForPrerender() &&
      data_sharing::features::ShouldInterceptUrlForVersioning());

  attacher.Create<EditMenuTabHelper>();

  attacher.CreateWhen<MiniMapTabHelper>(IsMiniMapUniversalLinkEnabled() &&
                                        attacher.IsNotInTabHelperFilter());

  if (IsAimCobrowseEnabled()) {
    attacher.CreateWhen<CobrowseTabHelper>(
        attacher.IsNotInTabHelperFilter(),
        ios::TemplateURLServiceFactory::GetForProfile(profile));
    attacher
        .CreateDeferredWhen<AssistantAimTabHelper>(attacher.IsForAssistantAim())
        .With(
            [&]() {
              return IOSChromeAimEligibilityServiceFactory::GetForProfile(
                  profile);
            },
            [&]() { return profile->GetPrefs(); });
  }

  attacher.CreateWhen<AimTabHelper>(!attacher.IsForPrerender() &&
                                    !attacher.IsForReaderMode());

  attacher.CreateWhen<GeminiTabHelper>(!attacher.IsOffTheRecord() &&
                                       !attacher.IsForPrerender() &&
                                       IsPageActionMenuEnabled());

  attacher.Create<WebViewProxyTabHelper>();

  attacher.CreateWhen<ChooseFileTabHelper>(attacher.IsNotInTabHelperFilter());
  attacher.CreateWhen<LastTapLocationTabHelper>(
      attacher.IsNotInTabHelperFilter());

  if (!attacher.IsOffTheRecord() && !attacher.IsForPrerender()) {
    if (IsModelBasedPageClassificationEnabled()) {
      ios::provider::AttachClassificationMetricsTabHelper(web_state);
    }
    attacher.CreateWhen<contextual_cueing::ContextualCueingTabHelper>(
        contextual_cueing::IsGeminiContextualSuggestionsCuesEnabled() ||
        contextual_cueing::
            IsGeminiContextualSuggestionsCuesOnDeviceClassifierEnabled());
  }

  attacher.Create<data_controls::DataControlsTabHelper>();
  attacher.Create<CaptivePortalTabHelper>();
  attacher.Create<PrintTabHelper>();
  attacher.Create<BlockedPopupTabHelper>();
  attacher.Create<NetExportTabHelper>();
  attacher.Create<TranslatePDFMetricLogger>();

  // Exclude embedded WebStates used by Lens, Reader mode, Assistant AIM and
  // Gemini. Keep prerender WebStates so navigations are evaluated before
  // promotion to a regular tab.
  attacher.CreateWhen<DataProtectionTabHelper>(
      attacher.IsForStandardNavigation());

  // Exclude embedded WebStates used by Lens, Reader mode, Assistant AIM and
  // Gemini. Keep prerender WebStates because their document can start API
  // discovery before it is promoted to a regular tab.
  attacher
      .CreateDeferredWhen<DeviceTrustChallengeTabHelper>(
          attacher.IsForStandardNavigation() &&
          ShouldRegisterDeviceTrust(profile))
      .WithFactory<DeviceTrustServiceFactoryIOS>(profile);

  // Lets `ProxyServiceController` attribute proxy auth challenges to the
  // pending navigation, and holds startup navigations (including prerendered
  // pages and link previews) while the enterprise proxy startup gate is closed.
  // Records the results of page loads in tabs with the proxy configurations
  // that WebKit has, but not in other WebStates: prerendered pages and link
  // previews can't answer the Secure Gateway proxy auth challenges, and e.g.
  // Reader mode loads its distilled page without the network. A prerendered
  // page or link preview starts recording once it becomes a tab, when this runs
  // again without a filter. `EnterpriseProxyErrorService` only exists while
  // dynamic route fetching is enabled. Excluded in Incognito, where the
  // controller doesn't exist.
  // LINT.IfChange(EnterpriseProxyTabHelperGating)
  if (!attacher.IsOffTheRecord()) {
    if (enterprise_net::EnterpriseProxyErrorService* error_service =
            EnterpriseProxyErrorServiceFactoryIOS::GetForProfile(profile)) {
      ProxyServiceController& controller =
          CHECK_DEREF(ProxyServiceControllerFactory::GetForProfile(profile));
      const web::ProxyConfigurationProvider* proxy_configuration_provider =
          attacher.IsNotInTabHelperFilter()
              ? &web::ProxyConfigurationProvider::FromBrowserState(profile)
              : nullptr;
      attacher.Create<EnterpriseProxyTabHelper>(error_service,
                                                proxy_configuration_provider,
                                                controller.GetStartupGate());
      if (proxy_configuration_provider) {
        // A prerendered page or link preview that became a tab already has its
        // tab helper, created without a provider.
        EnterpriseProxyTabHelper::FromWebState(web_state)
            ->SetProxyConfigurationProvider(proxy_configuration_provider);
      }
    }
  }
  // LINT.ThenChange(//ios/chrome/browser/main/model/browser_agent_util.mm:EnterpriseProxyBrowserAgentGating)

  if (web::features::IsCobaltEnabled()) {
    ios::provider::AttachCobaltTabHelpers(attacher);
  }
}
