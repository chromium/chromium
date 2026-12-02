// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/web/model/chrome_web_client.h"

#import <UIKit/UIKit.h>

#import <string_view>

#import "base/apple/bundle_locations.h"
#import "base/check.h"
#import "base/command_line.h"
#import "base/feature_list.h"
#import "base/ios/ns_error_util.h"
#import "base/memory/ref_counted_memory.h"
#import "base/metrics/histogram_functions.h"
#import "base/no_destructor.h"
#import "base/notreached.h"
#import "base/strings/stringprintf.h"
#import "base/strings/sys_string_conversions.h"
#import "components/application_locale_storage/application_locale_storage.h"
#import "components/autofill/ios/browser/autofill_java_script_feature.h"
#import "components/autofill/ios/browser/suggestion_controller_java_script_feature.h"
#import "components/autofill/ios/common/features.h"
#import "components/autofill/ios/form_util/form_handlers_java_script_feature.h"
#import "components/autofill/ios/form_util/programmatic_form_submission_handler_java_script_feature.h"
#import "components/enterprise/connectors/core/features.h"
#import "components/enterprise/connectors/core/reporting_event_router.h"
#import "components/google/core/common/google_util.h"
#import "components/language/ios/browser/language_detection_java_script_feature.h"
#import "components/password_manager/ios/password_manager_java_script_feature.h"
#import "components/prefs/pref_service.h"
#import "components/safe_browsing/core/common/features.h"
#import "components/safe_browsing/core/common/safe_browsing_prefs.h"
#import "components/safe_browsing/core/common/utils.h"
#import "components/search_engines/template_url.h"
#import "components/search_engines/template_url_service.h"
#import "components/strings/grit/components_strings.h"
#import "components/supervised_user/core/browser/supervised_user_error_page.h"
#import "components/supervised_user/core/browser/supervised_user_interstitial.h"
#import "components/sync/base/features.h"
#import "components/translate/ios/browser/translate_java_script_feature.h"
#import "components/version_info/version_info.h"
#import "components/web_distiller/core/url_constants.h"
#import "components/webauthn/ios/features.h"
#import "components/webauthn/ios/passkey_java_script_feature.h"
#import "ios/chrome/browser/autofill/model/bottom_sheet/autofill_bottom_sheet_java_script_feature.h"
#import "ios/chrome/browser/browser_content/model/edit_menu_tab_helper.h"
#import "ios/chrome/browser/cobrowse/model/aim_cobrowse_java_script_feature.h"
#import "ios/chrome/browser/content_settings/model/host_content_settings_map_factory.h"
#import "ios/chrome/browser/enterprise/connectors/device_trust/model/device_trust_java_script_feature.h"
#import "ios/chrome/browser/enterprise/connectors/device_trust/model/device_trust_util.h"
#import "ios/chrome/browser/enterprise/connectors/ios_enterprise_interstitial.h"
#import "ios/chrome/browser/enterprise/connectors/reporting/ios_reporting_event_router_factory.h"
#import "ios/chrome/browser/enterprise/proxy/model/enterprise_proxy_error.h"
#import "ios/chrome/browser/flags/chrome_switches.h"
#import "ios/chrome/browser/https_upgrades/model/https_upgrade_service_factory.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/action_target_java_script_feature.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/attempt_form_filling_tool_java_script_feature.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/click_tool_java_script_feature.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/drag_and_release_tool_java_script_feature.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/page_stability_java_script_feature.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/scroll_tool_java_script_feature.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/select_tool_java_script_feature.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/type_tool_java_script_feature.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/intelligence/page_classification/education_java_script_feature.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_extractor_java_script_feature.h"
#import "ios/chrome/browser/link_to_text/model/link_to_text_java_script_feature.h"
#import "ios/chrome/browser/ntp/model/browser_policy_new_tab_page_rewriter.h"
#import "ios/chrome/browser/ntp/model/new_tab_page_tab_helper.h"
#import "ios/chrome/browser/permissions/model/features.h"
#import "ios/chrome/browser/permissions/model/geolocation_api_usage_java_script_feature.h"
#import "ios/chrome/browser/permissions/model/media_api_usage_java_script_feature.h"
#import "ios/chrome/browser/prerender/model/prerender_tab_helper.h"
#import "ios/chrome/browser/reader_mode/model/reader_mode_java_script_feature.h"
#import "ios/chrome/browser/reader_mode/model/reader_mode_scroll_anchor_java_script_feature.h"
#import "ios/chrome/browser/safe_browsing/model/client_side_detection/client_side_detection_java_script_feature.h"
#import "ios/chrome/browser/safe_browsing/model/password_protection_java_script_feature.h"
#import "ios/chrome/browser/safe_browsing/model/safe_browsing_blocking_page.h"
#import "ios/chrome/browser/search_engines/model/search_engine_java_script_feature.h"
#import "ios/chrome/browser/search_engines/model/search_engine_tab_helper_factory.h"
#import "ios/chrome/browser/search_engines/model/template_url_service_factory.h"
#import "ios/chrome/browser/send_tab_to_self/model/send_tab_to_self_text_fragment_selector_generator.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/url/chrome_url_constants.h"
#import "ios/chrome/browser/shared/model/url/url_util.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/elements/windowed_container_view.h"
#import "ios/chrome/browser/ssl/model/ios_ssl_error_handler.h"
#import "ios/chrome/browser/supervised_user/model/supervised_user_error.h"
#import "ios/chrome/browser/supervised_user/model/supervised_user_error_container.h"
#import "ios/chrome/browser/supervised_user/model/supervised_user_interstitial_java_script_feature.h"
#import "ios/chrome/browser/supervised_user/model/supervised_user_service_factory.h"
#import "ios/chrome/browser/supervised_user/model/supervised_user_url_filter_tab_helper.h"
#import "ios/chrome/browser/sync/model/tab_context_decryption_token_java_script_feature.h"
#import "ios/chrome/browser/unified_consent/model/url_keyed_data_collection_consent_helper_factory_ios.h"
#import "ios/chrome/browser/unified_consent/model/url_keyed_data_collection_consent_helper_ios.h"
#import "ios/chrome/browser/universal_optout/model/eligibility_utils.h"
#import "ios/chrome/browser/universal_optout/model/universal_optout_service_factory.h"
#import "ios/chrome/browser/web/model/browser_about_rewriter.h"
#import "ios/chrome/browser/web/model/choose_file/choose_file_java_script_feature.h"
#import "ios/chrome/browser/web/model/choose_file/choose_file_tab_helper.h"
#import "ios/chrome/browser/web/model/chrome_main_parts.h"
#import "ios/chrome/browser/web/model/dark_mode_detection/dark_mode_detection_java_script_feature.h"
#import "ios/chrome/browser/web/model/enterprise_proxy_error_page_util.h"
#import "ios/chrome/browser/web/model/error_page_util.h"
#import "ios/chrome/browser/web/model/font_size/font_size_java_script_feature.h"
#import "ios/chrome/browser/web/model/image_fetch/image_fetch_java_script_feature.h"
#import "ios/chrome/browser/web/model/java_script_console/java_script_console_feature.h"
#import "ios/chrome/browser/web/model/java_script_console/java_script_console_feature_factory.h"
#import "ios/chrome/browser/web/model/print/print_java_script_feature.h"
#import "ios/chrome/browser/web/model/web_performance_metrics/web_performance_metrics_java_script_feature.h"
#import "ios/chrome/browser/web_extension/model/extension_service.h"
#import "ios/chrome/browser/web_extension/model/extension_service_factory.h"
#import "ios/chrome/browser/web_selection/model/web_selection_java_script_feature.h"
#import "ios/chrome/common/channel_info.h"
#import "ios/chrome/common/crash_report/crash_helper.h"
#import "ios/components/security_interstitials/https_only_mode/feature.h"
#import "ios/components/security_interstitials/https_only_mode/https_only_mode_blocking_page.h"
#import "ios/components/security_interstitials/https_only_mode/https_only_mode_container.h"
#import "ios/components/security_interstitials/https_only_mode/https_only_mode_controller_client.h"
#import "ios/components/security_interstitials/https_only_mode/https_only_mode_error.h"
#import "ios/components/security_interstitials/https_only_mode/https_upgrade_service.h"
#import "ios/components/security_interstitials/ios_blocking_page_tab_helper.h"
#import "ios/components/security_interstitials/ios_security_interstitial_java_script_feature.h"
#import "ios/components/security_interstitials/lookalikes/lookalike_url_blocking_page.h"
#import "ios/components/security_interstitials/lookalikes/lookalike_url_container.h"
#import "ios/components/security_interstitials/lookalikes/lookalike_url_controller_client.h"
#import "ios/components/security_interstitials/lookalikes/lookalike_url_error.h"
#import "ios/components/security_interstitials/safe_browsing/safe_browsing_error.h"
#import "ios/components/security_interstitials/safe_browsing/safe_browsing_unsafe_resource_container.h"
#import "ios/components/ui_util/dynamic_type_util.h"
#import "ios/components/webui/web_ui_url_constants.h"
#import "ios/net/protocol_handler_util.h"
#import "ios/public/provider/chrome/browser/cobalt/cobalt_api.h"
#import "ios/public/provider/chrome/browser/fullscreen/fullscreen_api.h"
#import "ios/public/provider/chrome/browser/url_rewriters/url_rewriters_api.h"
#import "ios/web/common/features.h"
#import "ios/web/common/user_agent.h"
#import "ios/web/public/find_in_page/crw_find_session.h"
#import "ios/web/public/navigation/browser_url_rewriter.h"
#import "ios/web/public/navigation/navigation_item.h"
#import "ios/web/public/navigation/navigation_manager.h"
#import "net/base/net_errors.h"
#import "net/http/http_util.h"
#import "services/metrics/public/cpp/ukm_source_id.h"
#import "ui/base/device_form_factor.h"
#import "ui/base/l10n/l10n_util.h"
#import "ui/base/resource/resource_bundle.h"
#import "url/gurl.h"
#import "url/origin.h"
#import "url/url_constants.h"

namespace {
// The tag describing the product name with a placeholder for the version.
const char kProductTagWithPlaceholder[] = "CriOS/%s";

// Returns the consumer or Enterprise safe browsing error page HTML.
NSString* GetSafeBrowsingErrorPageHTML(web::WebState* web_state,
                                       int64_t navigation_id,
                                       NSInteger error_code) {
  // Fetch the unsafe resource causing this error page from the WebState's
  // container.
  SafeBrowsingUnsafeResourceContainer* container =
      SafeBrowsingUnsafeResourceContainer::FromWebState(web_state);
  const security_interstitials::UnsafeResource* resource =
      container->GetMainFrameUnsafeResource();

  // Construct the blocking page and associate it with the WebState.
  std::unique_ptr<security_interstitials::IOSSecurityInterstitialPage> page;
  switch (static_cast<SafeBrowsingErrorCode>(error_code)) {
    case SafeBrowsingErrorCode::kUnsafeResource: {
      page = SafeBrowsingBlockingPage::Create(*resource);
      break;
    }
    case SafeBrowsingErrorCode::kEnterpriseBlock:
      page =
          enterprise_connectors::IOSEnterpriseInterstitial::CreateBlockingPage(
              *resource);
      break;

    case SafeBrowsingErrorCode::kEnterpriseWarn:
      page =
          enterprise_connectors::IOSEnterpriseInterstitial::CreateWarningPage(
              *resource);
      break;

    default:
      NOTREACHED() << "Unsupported safe browsing error code " << error_code;
  }

  std::string error_page_content = page->GetHtmlContents();
  security_interstitials::IOSBlockingPageTabHelper::FromWebState(web_state)
      ->AssociateBlockingPage(navigation_id, std::move(page));

  return base::SysUTF8ToNSString(error_page_content);
}

// Returns the lookalike error page HTML.
NSString* GetLookalikeUrlErrorPageHtml(web::WebState* web_state,
                                       int64_t navigation_id) {
  // Fetch the lookalike URL info from the WebState's container.
  LookalikeUrlContainer* container =
      LookalikeUrlContainer::FromWebState(web_state);
  std::unique_ptr<LookalikeUrlContainer::LookalikeUrlInfo> lookalike_info =
      container->ReleaseLookalikeUrlInfo();

  // Construct the blocking page and associate it with the WebState.
  std::unique_ptr<security_interstitials::IOSSecurityInterstitialPage> page =
      std::make_unique<LookalikeUrlBlockingPage>(
          web_state, lookalike_info->safe_url, lookalike_info->request_url,
          ukm::ConvertToSourceId(navigation_id,
                                 ukm::SourceIdType::NAVIGATION_ID),
          lookalike_info->match_type,
          std::make_unique<LookalikeUrlControllerClient>(
              web_state, lookalike_info->safe_url, lookalike_info->request_url,
              std::string(GetApplicationContext()
                              ->GetApplicationLocaleStorage()
                              ->GetTag()
                              .tag_string())));
  std::string error_page_content = page->GetHtmlContents();
  security_interstitials::IOSBlockingPageTabHelper::FromWebState(web_state)
      ->AssociateBlockingPage(navigation_id, std::move(page));

  return base::SysUTF8ToNSString(error_page_content);
}

// Returns the HTTPS only mode error page HTML.
NSString* GetHttpsOnlyModeErrorPageHtml(web::WebState* web_state,
                                        int64_t navigation_id) {
  // Fetch the HTTP URL from the container.
  HttpsOnlyModeContainer* container =
      HttpsOnlyModeContainer::FromWebState(web_state);
  ProfileIOS* profile =
      ProfileIOS::FromBrowserState(web_state->GetBrowserState());
  HttpsUpgradeService* service =
      HttpsUpgradeServiceFactory::GetForProfile(profile);

  // Construct the blocking page and associate it with the WebState.
  std::unique_ptr<security_interstitials::IOSSecurityInterstitialPage> page =
      std::make_unique<HttpsOnlyModeBlockingPage>(
          web_state, container->http_url(), service,
          std::make_unique<HttpsOnlyModeControllerClient>(
              web_state, container->http_url(),
              std::string(GetApplicationContext()
                              ->GetApplicationLocaleStorage()
                              ->GetTag()
                              .tag_string())));

  std::string error_page_content = page->GetHtmlContents();
  security_interstitials::IOSBlockingPageTabHelper::FromWebState(web_state)
      ->AssociateBlockingPage(navigation_id, std::move(page));
  return base::SysUTF8ToNSString(error_page_content);
}

// Returns the Supervised User Error Page Interstitial HTML.
NSString* GetSupervisedUserErrorPageHTML(web::WebState* web_state,
                                         int64_t navigation_id,
                                         const GURL& url) {
  // Fetch the supervised user error info from the WebState's container.
  SupervisedUserErrorContainer* container =
      SupervisedUserErrorContainer::FromWebState(web_state);
  CHECK(container);
  std::unique_ptr<SupervisedUserErrorContainer::SupervisedUserErrorInfo>
      error_info = container->ReleaseSupervisedUserErrorInfo();
  CHECK(error_info);

  std::unique_ptr<supervised_user::SupervisedUserInterstitial> interstitial =
      container->CreateSupervisedUserInterstitial(*error_info);
  std::unique_ptr<security_interstitials::IOSSecurityInterstitialPage> page =
      std::make_unique<SupervisedUserInterstitialBlockingPage>(
          std::move(interstitial), /*controller_client=*/nullptr, container,
          web_state);

  ProfileIOS* profile =
      ProfileIOS::FromBrowserState(web_state->GetBrowserState());
  // Evaluated once when the page is built, so a handler attached later only
  // takes effect after a reload.
  const bool is_local_web_approvals_supported =
      container->IsLocalWebApprovalSupported();
  std::string error_page_content =
      supervised_user::SupervisedUserInterstitial::GetHTMLContentsWithApprovals(
          supervised_user::SupervisedUserServiceFactory::GetForProfile(profile),
          std::string(GetApplicationContext()
                          ->GetApplicationLocaleStorage()
                          ->GetTag()
                          .tag_string()),
          {.reason = error_info->filtering_result().reason,
           .already_sent_remote_request =
               container->IsRemoteApprovalPendingForUrl(url),
           .is_main_frame = error_info->is_main_frame(),
           .is_local_web_approvals_supported = is_local_web_approvals_supported,
           .ios_font_size_multiplier =
               ui_util::SystemSuggestedFontSizeMultiplier()});

  security_interstitials::IOSBlockingPageTabHelper::FromWebState(web_state)
      ->AssociateBlockingPage(navigation_id, std::move(page));
  return base::SysUTF8ToNSString(error_page_content);
}

// Returns a string describing the product name and version, of the
// form "productname/version". Used as part of the user agent string.
std::string GetMobileProduct() {
  return base::StringPrintf(kProductTagWithPlaceholder,
                            version_info::GetVersionNumber().data());
}

// Returns a string describing the product name and version, of the
// form "productname/version". Used as part of the user agent string.
// The Desktop UserAgent is only using the major version to reduce the surface
// for fingerprinting. The Mobile one is using the full version for legacy
// reasons.
std::string GetDesktopProduct() {
  return base::StringPrintf(kProductTagWithPlaceholder,
                            version_info::GetMajorVersionNumber().c_str());
}

// Filter javascript: URLs and replace them by about:blank.
bool WillHandleWebBrowserJavascriptURLs(GURL* url, web::BrowserState*) {
  if (url->is_valid() && url->SchemeIs(url::kJavaScriptScheme)) {
    *url = GURL(url::kAboutBlankURL);
    return true;
  }

  return false;
}

}  // namespace

ChromeWebClient::ChromeWebClient() {}

ChromeWebClient::~ChromeWebClient() {}

std::unique_ptr<web::WebMainParts> ChromeWebClient::CreateWebMainParts() {
#if BUILDFLAG(USE_BLINK)
  CHECK(main_parts_);
  return std::move(main_parts_);
#else
  return std::make_unique<IOSChromeMainParts>(
      *base::CommandLine::ForCurrentProcess());
#endif
}

void ChromeWebClient::InitializeFieldTrialAndFeatureList() {
#if BUILDFLAG(USE_BLINK)
  main_parts_ = std::make_unique<IOSChromeMainParts>(
      *base::CommandLine::ForCurrentProcess());
  main_parts_->InitializeFieldTrialAndFeatureList();
#endif
}

void ChromeWebClient::PreWebViewCreation() const {}

void ChromeWebClient::AddAdditionalSchemes(Schemes* schemes) const {
  schemes->standard_schemes.push_back(kChromeUIScheme);
  schemes->secure_schemes.push_back(kChromeUIScheme);
}

std::string ChromeWebClient::GetApplicationLocale() const {
  DCHECK(GetApplicationContext());
  return std::string(GetApplicationContext()
                         ->GetApplicationLocaleStorage()
                         ->GetTag()
                         .tag_string());
}

bool ChromeWebClient::IsAppSpecificURL(const GURL& url) const {
  return url.SchemeIs(kChromeUIScheme);
}

std::string ChromeWebClient::GetUserAgent(web::UserAgentType type) const {
  // The user agent should not be requested for app-specific URLs.
  DCHECK_NE(type, web::UserAgentType::NONE);

  // Using desktop user agent overrides a command-line user agent, so that
  // request desktop site can still work when using an overridden UA.
  base::CommandLine* command_line = base::CommandLine::ForCurrentProcess();
  if (type != web::UserAgentType::DESKTOP &&
      command_line->HasSwitch(switches::kUserAgent)) {
    std::string user_agent =
        command_line->GetSwitchValueASCII(switches::kUserAgent);
    if (net::HttpUtil::IsValidHeaderValue(user_agent)) {
      return user_agent;
    }
    LOG(WARNING) << "Ignored invalid value for flag --" << switches::kUserAgent;
  }

  if (type == web::UserAgentType::DESKTOP) {
    return web::BuildDesktopUserAgent(GetDesktopProduct());
  }
  return web::BuildMobileUserAgent(GetMobileProduct());
}

std::string ChromeWebClient::GetMainThreadName() const {
  return "CrWebMain";
}

std::u16string ChromeWebClient::GetLocalizedString(int message_id) const {
  return l10n_util::GetStringUTF16(message_id);
}

std::string_view ChromeWebClient::GetDataResource(
    int resource_id,
    ui::ResourceScaleFactor scale_factor) const {
  return ui::ResourceBundle::GetSharedInstance().GetRawDataResourceForScale(
      resource_id, scale_factor);
}

scoped_refptr<base::RefCountedMemory> ChromeWebClient::GetDataResourceBytes(
    int resource_id) const {
  return ui::ResourceBundle::GetSharedInstance().LoadDataResourceBytes(
      resource_id);
}

void ChromeWebClient::GetAdditionalWebUISchemes(
    std::vector<std::string>* additional_schemes) {
  additional_schemes->push_back(web_distiller::kWebDistillerScheme);
}

void ChromeWebClient::PostBrowserURLRewriterCreation(
    web::BrowserURLRewriter* rewriter) {
  rewriter->AddURLRewriter(&WillHandleWebBrowserJavascriptURLs);
  rewriter->AddURLRewriter(&WillHandleWebBrowserNewTabPageURLForPolicy);
  rewriter->AddURLRewriter(&WillHandleWebBrowserAboutURL);
  ios::provider::AddURLRewriters(rewriter);
}

std::vector<web::JavaScriptFeature*> ChromeWebClient::GetJavaScriptFeatures(
    web::BrowserState* browser_state) const {
  static base::NoDestructor<PrintJavaScriptFeature> print_feature;
  std::vector<web::JavaScriptFeature*> features;
  features.push_back(PasswordProtectionJavaScriptFeature::GetInstance());
  if (base::FeatureList::IsEnabled(
          safe_browsing::kClientSideDetectionEnabledIos)) {
    features.push_back(ClientSideDetectionJavaScriptFeature::GetInstance());
  }

  ProfileIOS* profile = ProfileIOS::FromBrowserState(browser_state);
  JavaScriptConsoleFeature* java_script_console_feature =
      JavaScriptConsoleFeatureFactory::GetForProfile(profile);
  features.push_back(java_script_console_feature);

  features.push_back(print_feature.get());

  features.push_back(autofill::AutofillJavaScriptFeature::GetInstance());
  features.push_back(autofill::FormHandlersJavaScriptFeature::GetInstance());
  features.push_back(
      autofill::ProgrammaticFormSubmissionHandlerJavaScriptFeature::
          GetInstance());
  features.push_back(
      autofill::SuggestionControllerJavaScriptFeature::GetInstance());
  features.push_back(AutofillBottomSheetJavaScriptFeature::GetInstance());
  features.push_back(FontSizeJavaScriptFeature::GetInstance());
  features.push_back(ImageFetchJavaScriptFeature::GetInstance());
  features.push_back(
      password_manager::PasswordManagerJavaScriptFeature::GetInstance());

  if (base::FeatureList::IsEnabled(kIOSPasskeyShim)) {
    features.push_back(webauthn::PasskeyJavaScriptFeature::GetInstance());
  }

  features.push_back(LinkToTextJavaScriptFeature::GetInstance());
  features.push_back(SendTabToSelfTextFragmentSelectorGenerator::GetInstance());
  features.push_back(WebSelectionJavaScriptFeature::GetInstance());

  SearchEngineJavaScriptFeature::GetInstance()->SetDelegate(
      SearchEngineTabHelperFactory::GetInstance());
  features.push_back(SearchEngineJavaScriptFeature::GetInstance());
  features.push_back(
      security_interstitials::IOSSecurityInterstitialJavaScriptFeature::
          GetInstance());
  features.push_back(
      language::LanguageDetectionJavaScriptFeature::GetInstance());
  features.push_back(translate::TranslateJavaScriptFeature::GetInstance());
  features.push_back(WebPerformanceMetricsJavaScriptFeature::GetInstance());
  features.push_back(ChooseFileJavaScriptFeature::GetInstance());
  features.push_back(EducationJavaScriptFeature::GetInstance());
  features.push_back(PageContextExtractorJavaScriptFeature::GetInstance());
  if (IsIOSDarkModeDetectionEnabled()) {
    features.push_back(DarkModeDetectionJavaScriptFeature::GetInstance());
  }

  if (base::FeatureList::IsEnabled(kActorTools)) {
    features.push_back(actor::ActionTargetJavaScriptFeature::GetInstance());
    features.push_back(
        actor::AttemptFormFillingToolJavaScriptFeature::GetInstance());
    features.push_back(actor::ClickToolJavaScriptFeature::GetInstance());
    features.push_back(
        actor::DragAndReleaseToolJavaScriptFeature::GetInstance());
    features.push_back(actor::ScrollToolJavaScriptFeature::GetInstance());
    features.push_back(actor::SelectToolJavaScriptFeature::GetInstance());
    features.push_back(actor::TypeToolJavaScriptFeature::GetInstance());
  }
  if (IsActorEnabled()) {
    features.push_back(actor::PageStabilityJavaScriptFeature::GetInstance());
  }

  features.push_back(
      SupervisedUserInterstitialJavaScriptFeature::GetInstance());

  features.push_back(ReaderModeJavaScriptFeature::GetInstance());
  features.push_back(ReaderModeScrollAnchorJavaScriptFeature::GetInstance());

  if (base::FeatureList::IsEnabled(
          kJavaScriptPermissionBasedAPIMetricsEnabled)) {
    if (GeolocationAPIUsageJavaScriptFeature::ShouldOverrideAPI()) {
      features.push_back(GeolocationAPIUsageJavaScriptFeature::GetInstance());
    }
    if (MediaAPIUsageJavaScriptFeature::ShouldOverrideAPI()) {
      features.push_back(MediaAPIUsageJavaScriptFeature::GetInstance());
    }
  }
  if (web::features::IsCobaltEnabled()) {
    web::JavaScriptFeature* cobalt_feature =
        ios::provider::GetCobaltJavascriptFeatureForProfile(profile);
    if (cobalt_feature) {
      features.push_back(cobalt_feature);
    }
  }

  // Register the feature regardless of `IsAimCobrowseEligible()`: JavaScript
  // features are configured only once per profile, but eligibility can change
  // during the session (e.g. after sign-in or once the AIM eligibility
  // response arrives). Cobrowse entry points check eligibility before use.
  if (!profile->IsOffTheRecord() && IsAimCobrowseEnabled()) {
    features.push_back(AimCobrowseJavaScriptFeature::GetInstance());
  }

  if (ShouldRegisterDeviceTrust(profile)) {
    features.push_back(DeviceTrustJavaScriptFeature::GetInstance());
  }

  if (base::FeatureList::IsEnabled(syncer::kSyncEncryptedTabContext)) {
    features.push_back(
        TabContextDecryptionTokenJavaScriptFeature::GetInstance());
  }

  return features;
}

void ChromeWebClient::PrepareErrorPage(
    web::WebState* web_state,
    const GURL& url,
    NSError* error,
    bool is_post,
    bool is_off_the_record,
    const std::optional<net::SSLInfo>& ssl_info,
    int64_t navigation_id,
    base::OnceCallback<void(NSString*)> callback) {
  DCHECK(error);
  NSError* final_underlying_error =
      base::ios::GetFinalUnderlyingErrorFromError(error);
  if ([final_underlying_error.domain
          isEqualToString:kSafeBrowsingErrorDomain]) {
    std::move(callback).Run(GetSafeBrowsingErrorPageHTML(
        web_state, navigation_id, final_underlying_error.code));
  } else if ([final_underlying_error.domain
                 isEqualToString:kLookalikeUrlErrorDomain]) {
    // Only kLookalikeUrlErrorCode is supported.
    DCHECK_EQ(kLookalikeUrlErrorCode, final_underlying_error.code);
    std::move(callback).Run(
        GetLookalikeUrlErrorPageHtml(web_state, navigation_id));
  } else if ([final_underlying_error.domain
                 isEqualToString:kSupervisedUserInterstitialErrorDomain]) {
    CHECK_EQ(kSupervisedUserInterstitialErrorCode, final_underlying_error.code);
    std::move(callback).Run(
        GetSupervisedUserErrorPageHTML(web_state, navigation_id, url));
  } else if ([final_underlying_error.domain
                 isEqualToString:kHttpsOnlyModeErrorDomain]) {
    // Only kHttpsOnlyModeErrorCode is supported.
    DCHECK_EQ(kHttpsOnlyModeErrorCode, final_underlying_error.code);
    std::move(callback).Run(
        GetHttpsOnlyModeErrorPageHtml(web_state, navigation_id));
  } else if ([final_underlying_error.domain
                 isEqualToString:kEnterpriseProxyErrorDomain]) {
    std::move(callback).Run(GetEnterpriseProxyErrorPageHtml(
        web_state, url, error, is_post, is_off_the_record, navigation_id));
  } else if (ssl_info.has_value()) {
    IOSSSLErrorHandler::HandleSSLError(
        web_state, net::MapCertStatusToNetError(ssl_info.value().cert_status),
        ssl_info.value(), url, ssl_info.value().is_fatal_cert_error,
        navigation_id, std::move(callback));
  } else {
    std::move(callback).Run(GetErrorPage(url, error, is_post, is_off_the_record,
                                         IsDinoEasterEggEnabled(web_state)));
  }
}

UIView* ChromeWebClient::GetWindowedContainer() {
  if (!windowed_container_) {
    windowed_container_ = [[WindowedContainerView alloc] init];
  }
  return windowed_container_;
}

bool ChromeWebClient::EnableFullscreenAPI() const {
  // Only enable on iPad to match expectations of the iOS web ecosystem.
  return ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_TABLET;
}

bool ChromeWebClient::EnableLongPressUIContextMenu() const {
  return true;
}

bool ChromeWebClient::EnableWebInspector(
    web::BrowserState* browser_state) const {
  if (!web::features::IsWebInspectorSupportEnabled()) {
    return false;
  }

  ProfileIOS* profile = ProfileIOS::FromBrowserState(browser_state);
  return profile->GetPrefs()->GetBoolean(prefs::kWebInspectorEnabled);
}

web::UserAgentType ChromeWebClient::GetDefaultUserAgent(
    web::WebState* web_state,
    const GURL& url) const {
  ProfileIOS* profile =
      ProfileIOS::FromBrowserState(web_state->GetBrowserState());
  HostContentSettingsMap* settings_map =
      ios::HostContentSettingsMapFactory::GetForProfile(profile).get();

  bool use_desktop_agent = ShouldLoadUrlInDesktopMode(url, settings_map);
  return use_desktop_agent ? web::UserAgentType::DESKTOP
                           : web::UserAgentType::MOBILE;
}

void ChromeWebClient::LogDefaultUserAgent(web::WebState* web_state,
                                          const GURL& url) const {
  ProfileIOS* profile =
      ProfileIOS::FromBrowserState(web_state->GetBrowserState());
  HostContentSettingsMap* settings_map =
      ios::HostContentSettingsMapFactory::GetForProfile(profile).get();
  bool use_desktop_agent = ShouldLoadUrlInDesktopMode(url, settings_map);
  base::UmaHistogramBoolean("IOS.PageLoad.DefaultModeMobile",
                            !use_desktop_agent);
}

void ChromeWebClient::CleanupNativeRestoreURLs(web::WebState* web_state) const {
  web::NavigationManager* navigationManager = web_state->GetNavigationManager();
  for (int i = 0; i < web_state->GetNavigationItemCount(); i++) {
    // The WKWebView URL underneath the NTP is about://newtab/, which has no
    // title. When restoring the NTP, be sure to re-add the title below.
    web::NavigationItem* item = navigationManager->GetItemAtIndex(i);
    NewTabPageTabHelper::UpdateItem(item);
  }
}

void ChromeWebClient::WillDisplayMediaCapturePermissionPrompt(
    web::WebState* web_state) const {
  // When a prendered page displays a prompt, cancel the prerender.
  if (auto* tab_helper = PrerenderTabHelper::FromWebState(web_state)) {
    tab_helper->CancelPrerender();
  }
}

bool ChromeWebClient::IsPointingToSameDocument(const GURL& url1,
                                               const GURL& url2) const {
  return url1 == url2;
}

bool ChromeWebClient::IsBrowserLockdownModeEnabled() {
  return GetApplicationContext()->GetLocalState()->GetBoolean(
      prefs::kBrowserLockdownModeEnabled);
}

void ChromeWebClient::SetOSLockdownModeEnabled(bool enabled) {
  GetApplicationContext()->GetLocalState()->SetBoolean(
      prefs::kOSLockdownModeEnabled, enabled);
}

bool ChromeWebClient::IsInsecureFormWarningEnabled(
    web::BrowserState* browser_state) const {
  ProfileIOS* profile = ProfileIOS::FromBrowserState(browser_state);
  if (!profile->GetPrefs()->GetBoolean(prefs::kInsecureFormWarningsEnabled) &&
      profile->GetPrefs()->IsManagedPreference(
          prefs::kInsecureFormWarningsEnabled)) {
    return false;
  }
  return base::FeatureList::IsEnabled(
      security_interstitials::features::kInsecureFormSubmissionInterstitial);
}

void ChromeWebClient::BuildEditMenu(web::WebState* web_state,
                                    id<UIMenuBuilder> builder) const {
  EditMenuTabHelper* tab_helper = EditMenuTabHelper::FromWebState(web_state);
  if (tab_helper) {
    tab_helper->BuildEditMenu(builder);
  }
}

bool ChromeWebClient::CanRunOpenPanel(web::WebState* source) const
    API_AVAILABLE(ios(18.4)) {
  return ChooseFileTabHelper::FromWebState(source) != nullptr;
}

void ChromeWebClient::RunOpenPanel(
    web::WebState* source,
    WKOpenPanelParameters* parameters,
    WKFrameInfo* frame,
    base::OnceCallback<void(NSArray<NSURL*>*)> completion) const
    API_AVAILABLE(ios(18.4)) {
  ChooseFileTabHelper* tab_helper = ChooseFileTabHelper::FromWebState(source);
  CHECK(tab_helper);
  tab_helper->RunOpenPanel(parameters, frame, std::move(completion));
}

web::JSErrorReportLoggingLevel ChromeWebClient::GetJSErrorReportLoggingLevel(
    web::BrowserState* browser_state) const {
  if (!crash_helper::common::UserEnabledUploading()) {
    return web::JSErrorReportLoggingLevel::NONE;
  }

  ProfileIOS* profile = ProfileIOS::FromBrowserState(browser_state);
  UrlKeyedDataCollectionConsentHelperIOS* consent_helper =
      UrlKeyedDataCollectionConsentHelperFactoryIOS::GetForProfile(profile);
  if (consent_helper && consent_helper->IsEnabled()) {
    return web::JSErrorReportLoggingLevel::FULL;
  }

  return web::JSErrorReportLoggingLevel::REPORT_WITHOUT_URL;
}

web::CobaltController* ChromeWebClient::GetCobaltController(
    web::BrowserState* browser_state) const {
  ProfileIOS* profile = ProfileIOS::FromBrowserState(browser_state);
  return ios::provider::GetCobaltController(profile);
}

bool ChromeWebClient::IsSmoothScrollingSupported() const {
  // For the purpose of ChromeWebClient, FullscreenRefactoring can be
  // considered the same as FullscreenSmoothScrolling.
  return IsFullscreenRefactoringEnabled() ||
         ios::provider::IsFullscreenSmoothScrollingSupported();
}

web::UniversalOptOutState ChromeWebClient::GetUniversalOptOutState(
    web::BrowserState* browser_state) const {
  ProfileIOS* profile = ProfileIOS::FromBrowserState(browser_state);
  CHECK(profile);
  return universal_optout::GetUniversalOptOutState(
      profile->GetPrefs(),
      universal_optout::UniversalOptOutServiceFactory::GetForProfile(profile));
}

web::ExtensionController* ChromeWebClient::GetExtensionController(
    web::BrowserState* browser_state) const {
  ProfileIOS* profile = ProfileIOS::FromBrowserState(browser_state);
  ExtensionService* service = ExtensionServiceFactory::GetForProfile(profile);
  return service ? service->GetExtensionController() : nullptr;
}

bool ChromeWebClient::ShouldBlockUniversalLinksForURL(
    web::BrowserState* browser_state,
    const GURL& url) const {
  if (!url.is_valid() || !url.SchemeIsHTTPOrHTTPS() || !browser_state) {
    return false;
  }
  ProfileIOS* profile = ProfileIOS::FromBrowserState(browser_state);
  TemplateURLService* template_url_service =
      ios::TemplateURLServiceFactory::GetForProfile(profile);
  if (!template_url_service) {
    return false;
  }
  const TemplateURL* default_provider =
      template_url_service->GetDefaultSearchProvider();
  if (!default_provider) {
    return false;
  }
  const SearchTermsData& search_terms_data =
      template_url_service->search_terms_data();
  if (default_provider->IsSearchURL(url, search_terms_data)) {
    return true;
  }

  // Match the DSE homepage/root URL while excluding non-search paths on the
  // same origin (e.g., `https://www.google.com/maps/...`) and other
  // subdomains (e.g., `maps.google.com`, `drive.google.com`) so native
  // Universal Links are not blocked for non-search ecosystem apps.
  GURL dse_url = default_provider->GenerateSearchURL(search_terms_data);
  if (url::Origin::Create(url) == url::Origin::Create(dse_url) &&
      (url.path().empty() || url.path() == "/")) {
    return true;
  }

  return false;
}
