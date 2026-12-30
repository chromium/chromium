// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/autocomplete/chrome_autocomplete_provider_client.h"

#include <stddef.h>

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/functional/callback_helpers.h"
#include "base/strings/cstring_view.h"
#include "base/strings/utf_string_conversions.h"
#include "build/build_config.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/autocomplete/autocomplete_classifier_factory.h"
#include "chrome/browser/autocomplete/autocomplete_scoring_model_service_factory.h"
#include "chrome/browser/autocomplete/document_suggestions_service_factory.h"
#include "chrome/browser/autocomplete/in_memory_url_index_factory.h"
#include "chrome/browser/autocomplete/on_device_tail_model_service_factory.h"
#include "chrome/browser/autocomplete/provider_state_service_factory.h"
#include "chrome/browser/autocomplete/remote_suggestions_service_factory.h"
#include "chrome/browser/autocomplete/shortcuts_backend_factory.h"
#include "chrome/browser/autocomplete/zero_suggest_cache_service_factory.h"
#include "chrome/browser/bitmap_fetcher/bitmap_fetcher_service.h"
#include "chrome/browser/bitmap_fetcher/bitmap_fetcher_service_factory.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_panel_controller.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/history/top_sites_factory.h"
#include "chrome/browser/history_clusters/history_clusters_service_factory.h"
#include "chrome/browser/omnibox/geolocation_header_service_factory.h"
#include "chrome/browser/prefs/incognito_mode_prefs.h"
#include "chrome/browser/preloading/prefetch/search_prefetch/search_prefetch_service.h"
#include "chrome/browser/preloading/prefetch/search_prefetch/search_prefetch_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_key.h"
#include "chrome/browser/search/search.h"
#include "chrome/browser/search_engines/ai_mode_button_service_factory.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/sessions/tab_restore_service_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/session_sync_service_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/tab_group_sync/tab_group_sync_service_factory.h"
#include "chrome/browser/translate/chrome_translate_client.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/lens/lens_overlay_entry_point_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_pedal_implementations.h"
#include "chrome/browser/ui/omnibox/omnibox_tab_helper.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/url_constants.h"
#include "chrome/common/webui_url_constants.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/contextual_search/contextual_search_service.h"
#include "components/contextual_tasks/public/features.h"
#include "components/history/core/browser/history_service.h"
#include "components/history/core/browser/top_sites.h"
#include "components/history/core/common/pref_names.h"
#include "components/history_clusters/core/features.h"
#include "components/language/core/browser/pref_names.h"
#include "components/lens/lens_features.h"
#include "components/omnibox/browser/actions/omnibox_pedal_provider.h"
#include "components/omnibox/browser/aim_eligibility_service.h"
#include "components/omnibox/browser/autocomplete_classifier.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "components/omnibox/browser/autocomplete_scoring_model_service.h"
#include "components/omnibox/browser/lens_suggest_inputs_utils.h"
#include "components/omnibox/browser/omnibox_field_trial.h"
#include "components/omnibox/browser/omnibox_triggered_feature_service.h"
#include "components/omnibox/browser/on_device_tail_model_service.h"
#include "components/omnibox/browser/shortcuts_backend.h"
#include "components/omnibox/browser/tab_matcher.h"
#include "components/omnibox/common/omnibox_feature_configs.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/optimization_guide/core/feature_registry/feature_registration.h"
#include "components/prefs/pref_service.h"
#include "components/saved_tab_groups/public/tab_group_sync_service.h"
#include "components/search_engines/ai_mode_button_service.h"
#include "components/signin/public/identity_manager/accounts_in_cookie_jar_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/sync/service/sync_service.h"
#include "components/sync_sessions/session_sync_service.h"
#include "components/tabs/public/tab_interface.h"
#include "components/translate/core/browser/translate_manager.h"
#include "components/unified_consent/url_keyed_data_collection_consent_helper.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/permission_controller_delegate.h"
#include "content/public/browser/service_worker_context.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_user_data.h"
#include "extensions/buildflags/buildflags.h"
#include "net/base/url_util.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/mojom/permissions/permission_status.mojom.h"
#include "ui/webui/buildflags.h"
#include "url/origin.h"

#if BUILDFLAG(ENABLE_WEBUI_NTP)
#include "chrome/browser/ui/webui/new_tab_page/action_chips/action_chips_eligibility.h"
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/app_list/search/essential_search/essential_search_manager.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/browser_process_platform_part.h"
#endif

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "chrome/browser/autocomplete/keyword_extensions_delegate_impl.h"
#include "chrome/browser/autocomplete/unscoped_extension_provider_delegate_impl.h"
#include "extensions/common/extension_features.h"
#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/extensions/api/omnibox/omnibox_api.h"
#include "chrome/common/extensions/api/agent/agent_info.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/common/extension.h"
#endif
#endif

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/contextual_tasks/android/contextual_tasks_bridge.h"
#include "chrome/browser/contextual_tasks/android/contextual_tasks_omnibox_query_helper.h"
#include "chrome/browser/lens/jni_headers/LensSupportStatusHelper_jni.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/base/device_form_factor.h"
#else  // BUILDFLAG(IS_ANDROID)
#include "chrome/browser/contextual_tasks/contextual_tasks_utils.h"
#include "chrome/browser/lifetime/application_lifetime_desktop.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"  // nogncheck crbug.com/40147906
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"  // nogncheck crbug.com/40147906
#include "chrome/browser/ui/lens/lens_search_controller.h"
#include "chrome/browser/ui/lens/lens_searchbox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/tabs/public/tab_features.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/side_panel/history_clusters/history_clusters_side_panel_coordinator.h"
#include "chrome/browser/upgrade_detector/upgrade_detector.h"
#include "components/lens/lens_overlay_invocation_source.h"
#endif  // BUILDFLAG(IS_ANDROID)

namespace {

content::WebContents* GetWebContents(
    const ChromeAutocompleteProviderClient::WebContentsGetter&
        web_contents_getter) {
  return web_contents_getter ? web_contents_getter.Run() : nullptr;
}

#if !BUILDFLAG(IS_ANDROID)
// This list should be kept in sync with chrome/common/webui_url_constants.h.
// Only include useful sub-pages, confirmation alerts are not useful.
constexpr auto kChromeSettingsSubPages = std::to_array<base::cstring_view>({
    chrome::kAutofillSubPage,
    chrome::kClearBrowserDataSubPage,
    chrome::kContactInfoSubPage,
    chrome::kContentSettingsSubPage,
    chrome::kLanguageOptionsSubPage,
    chrome::kPasswordManagerSubPage,
    chrome::kPaymentsSubPage,
    chrome::kResetProfileSettingsSubPage,
    chrome::kSearchEnginesSubPage,
    chrome::kSecuritySubPage,
    chrome::kSyncSetupSubPage,
#if !BUILDFLAG(IS_CHROMEOS)
    chrome::kImportDataSubPage,
    chrome::kManageProfileSubPage,
    chrome::kPeopleSubPage,
#endif  // !BUILDFLAG(IS_CHROMEOS)
});

LensSearchController* GetLensSearchController(
    content::WebContents* web_contents) {
  return web_contents ? LensSearchController::FromTabWebContents(web_contents)
                      : nullptr;
}

lens::LensSearchboxController* GetLensSearchboxController(
    content::WebContents* web_contents) {
  if (auto* lens_search_controller = GetLensSearchController(web_contents)) {
    return lens_search_controller->lens_searchbox_controller();
  }
  return nullptr;
}
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID)
// Returns whether `profile` and `web_contents` can use mobile contextual
// suggestions, which are fulfilled in AI Mode within the omnibox.
bool SupportsMobileContextualSuggestions(Profile* profile,
                                         content::WebContents* web_contents) {
  const ui::DeviceFormFactor form_factor = ui::GetDeviceFormFactor();
  if (form_factor != ui::DEVICE_FORM_FACTOR_PHONE &&
      form_factor != ui::DEVICE_FORM_FACTOR_TABLET &&
      form_factor != ui::DEVICE_FORM_FACTOR_FOLDABLE) {
    return false;
  }
  if (!base::FeatureList::IsEnabled(omnibox::kOmniboxMultimodalInput)) {
    return false;
  }
  if (profile->IsOffTheRecord() ||
      !search::DefaultSearchProviderIsGoogle(profile)) {
    return false;
  }
  if (!contextual_search::ContextualSearchService::IsContextSharingEnabled(
          profile->GetPrefs())) {
    return false;
  }
  AimEligibilityService* aim_service =
      AimEligibilityServiceFactory::GetForProfile(profile);
  if (!aim_service || !aim_service->IsAimEligible() ||
      !aim_service->IsFuseboxEligible()) {
    return false;
  }
  if (!web_contents ||
      !web_contents->GetLastCommittedURL().SchemeIsHTTPOrHTTPS()) {
    return false;
  }
  return true;
}
#endif  // BUILDFLAG(IS_ANDROID)

// Whether the given contextual search `feature` is enabled.
bool IsContextualSearchFeatureEnabled(
    const base::Feature& feature,
    AimEligibilityService* aim_eligibility_service) {
  // If not CSB eligible, return false.
  if (!aim_eligibility_service || !aim_eligibility_service->IsCsbEligible()) {
    return false;
  }

  return base::FeatureList::IsEnabled(feature);
}

}  // namespace

ChromeAutocompleteProviderClient::ChromeAutocompleteProviderClient(
    Profile* profile)
    : ChromeAutocompleteProviderClient(profile, base::NullCallback()) {}

ChromeAutocompleteProviderClient::ChromeAutocompleteProviderClient(
    Profile* profile,
    WebContentsGetter web_contents_getter)
    : profile_(profile),
      web_contents_getter_(std::move(web_contents_getter)),
      scheme_classifier_(profile),
      url_consent_helper_(
          unified_consent::UrlKeyedDataCollectionConsentHelper::
              NewAnonymizedDataCollectionConsentHelper(profile_->GetPrefs())),
      personalized_url_consent_helper_(
          unified_consent::UrlKeyedDataCollectionConsentHelper::
              NewPersonalizedDataCollectionConsentHelper(
                  SyncServiceFactory::GetForProfile(profile_))),
#if BUILDFLAG(IS_ANDROID)
      tab_matcher_(GetTemplateURLService(), profile_, web_contents_getter_),
#else
      tab_matcher_(GetTemplateURLService(), profile_),
#endif
      storage_partition_(nullptr),
      omnibox_triggered_feature_service_(
          std::make_unique<OmniboxTriggeredFeatureService>()) {
  OmniboxPedalProfileType profile_type = OmniboxPedalProfileType::kRegular;
  if (profile_->IsGuestSession()) {
    profile_type = OmniboxPedalProfileType::kGuest;
  } else if (profile_->IsPrimaryOTRProfileWithRegularParent()) {
    profile_type = OmniboxPedalProfileType::kOtrWithRegularParent;
  }

  const OmniboxPedalOtrType otr_type =
      IncognitoModePrefs::GetIncognitoModeType(profile_) ==
              IncognitoModePrefs::IncognitoModeType::kEnterprise
          ? OmniboxPedalOtrType::kIsolated
          : OmniboxPedalOtrType::kIncognito;

  pedal_provider_ = std::make_unique<OmniboxPedalProvider>(
      *this,
      GetPedalImplementations(profile_type, otr_type, /*testing=*/false));
}

ChromeAutocompleteProviderClient::~ChromeAutocompleteProviderClient() = default;

scoped_refptr<network::SharedURLLoaderFactory>
ChromeAutocompleteProviderClient::GetURLLoaderFactory() {
  return profile_->GetDefaultStoragePartition()
      ->GetURLLoaderFactoryForBrowserProcess();
}

PrefService* ChromeAutocompleteProviderClient::GetPrefs() const {
  return profile_->GetPrefs();
}

PrefService* ChromeAutocompleteProviderClient::GetLocalState() {
  return g_browser_process->local_state();
}

std::string ChromeAutocompleteProviderClient::GetApplicationLocale() const {
  return g_browser_process->GetApplicationLocale();
}

const AutocompleteSchemeClassifier&
ChromeAutocompleteProviderClient::GetSchemeClassifier() const {
  return scheme_classifier_;
}

AutocompleteClassifier*
ChromeAutocompleteProviderClient::GetAutocompleteClassifier() {
  return AutocompleteClassifierFactory::GetForProfile(profile_);
}

history::HistoryService* ChromeAutocompleteProviderClient::GetHistoryService() {
  return HistoryServiceFactory::GetForProfile(
      profile_, ServiceAccessType::EXPLICIT_ACCESS);
}

history_clusters::HistoryClustersService*
ChromeAutocompleteProviderClient::GetHistoryClustersService() {
  return HistoryClustersServiceFactory::GetForBrowserContext(profile_);
}

scoped_refptr<history::TopSites>
ChromeAutocompleteProviderClient::GetTopSites() {
  return TopSitesFactory::GetForProfile(profile_);
}

bookmarks::BookmarkModel* ChromeAutocompleteProviderClient::GetBookmarkModel() {
  return BookmarkModelFactory::GetForBrowserContext(profile_);
}

history::URLDatabase* ChromeAutocompleteProviderClient::GetInMemoryDatabase() {
  history::HistoryService* history_service = GetHistoryService();

  // This method is called in unit test contexts where the HistoryService isn't
  // loaded.
  return history_service ? history_service->InMemoryDatabase() : nullptr;
}

InMemoryURLIndex* ChromeAutocompleteProviderClient::GetInMemoryURLIndex() {
  return InMemoryURLIndexFactory::GetForProfile(profile_);
}

TemplateURLService* ChromeAutocompleteProviderClient::GetTemplateURLService() {
  return TemplateURLServiceFactory::GetForProfile(profile_);
}

const TemplateURLService*
ChromeAutocompleteProviderClient::GetTemplateURLService() const {
  return TemplateURLServiceFactory::GetForProfile(profile_);
}

GeolocationHeaderService*
ChromeAutocompleteProviderClient::GetGeolocationHeaderService() const {
  return GeolocationHeaderServiceFactory::GetForProfile(profile_);
}

void ChromeAutocompleteProviderClient::ResetGeolocationPermissionToAsk(
    const GURL& url) const {
  if (auto* delegate = profile_->GetPermissionControllerDelegate()) {
    delegate->ResetPermission(blink::PermissionType::GEOLOCATION, url, url);
  }
}

DocumentSuggestionsService*
ChromeAutocompleteProviderClient::GetDocumentSuggestionsService() const {
  return DocumentSuggestionsServiceFactory::GetForProfile(
      profile_, /*create_if_necessary=*/true);
}

RemoteSuggestionsService*
ChromeAutocompleteProviderClient::GetRemoteSuggestionsService(
    bool create_if_necessary) const {
  return RemoteSuggestionsServiceFactory::GetForProfile(profile_,
                                                        create_if_necessary);
}

ZeroSuggestCacheService*
ChromeAutocompleteProviderClient::GetZeroSuggestCacheService() {
  return ZeroSuggestCacheServiceFactory::GetForProfile(profile_);
}

const ZeroSuggestCacheService*
ChromeAutocompleteProviderClient::GetZeroSuggestCacheService() const {
  return ZeroSuggestCacheServiceFactory::GetForProfile(profile_);
}

OmniboxPedalProvider* ChromeAutocompleteProviderClient::GetPedalProvider()
    const {
  // This may be null for systems that don't have Pedals (Android, e.g.).
  return pedal_provider_.get();
}

scoped_refptr<ShortcutsBackend>
ChromeAutocompleteProviderClient::GetShortcutsBackend() {
  return ShortcutsBackendFactory::GetForProfile(profile_);
}

scoped_refptr<ShortcutsBackend>
ChromeAutocompleteProviderClient::GetShortcutsBackendIfExists() {
  return ShortcutsBackendFactory::GetForProfileIfExists(profile_);
}

std::unique_ptr<KeywordExtensionsDelegate>
ChromeAutocompleteProviderClient::GetKeywordExtensionsDelegate(
    KeywordProvider* keyword_provider) {
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  return std::make_unique<KeywordExtensionsDelegateImpl>(profile_,
                                                         keyword_provider);
#else
  return nullptr;
#endif
}

bool ChromeAutocompleteProviderClient::IsFeaturedAgentSearchEnabled() const {
  // Android Omnibox UI does not yet support keyword mode for featured agent
  // extensions, and AgentService is only available for regular profiles.
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE) && !BUILDFLAG(IS_ANDROID)
  return extensions::IsEligibleAgentProfile(profile_) &&
         base::FeatureList::IsEnabled(features::kAgents) &&
         base::FeatureList::IsEnabled(omnibox::kFeaturedAgentExtensionSearch);
#else
  return false;
#endif
}

bool ChromeAutocompleteProviderClient::IsAgentExtensionEnabled(
    const std::string& extension_id) const {
  // Android Omnibox UI does not yet support keyword mode for featured agent
  // extensions, and AgentService is only available for regular profiles when
  // features::kAgents is enabled.
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE) && !BUILDFLAG(IS_ANDROID)
  if (!extensions::IsEligibleAgentProfile(profile_) ||
      !base::FeatureList::IsEnabled(features::kAgents)) {
    return false;
  }
  const extensions::ExtensionRegistry* registry =
      extensions::ExtensionRegistry::Get(profile_);
  if (!registry) {
    return false;
  }
  const extensions::Extension* extension =
      registry->enabled_extensions().GetByID(extension_id);
  return extension && extensions::AgentInfo::IsAgent(*extension);
#else
  return false;
#endif
}

std::unique_ptr<UnscopedExtensionProviderDelegate>
ChromeAutocompleteProviderClient::GetUnscopedExtensionProviderDelegate(
    UnscopedExtensionProvider* provider) {
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  CHECK(base::FeatureList::IsEnabled(
      extensions_features::kExperimentalOmniboxLabs));
  return std::make_unique<UnscopedExtensionProviderDelegateImpl>(profile_,
                                                                 provider);
#else
  return nullptr;
#endif
}

std::string ChromeAutocompleteProviderClient::GetAcceptLanguages() const {
  return profile_->GetPrefs()->GetString(language::prefs::kAcceptLanguages);
}

std::string
ChromeAutocompleteProviderClient::GetEmbedderRepresentationOfAboutScheme()
    const {
  return content::kChromeUIScheme;
}

std::vector<std::u16string> ChromeAutocompleteProviderClient::GetBuiltinURLs() {
  std::vector<std::u16string> builtins;
  const base::span<const base::cstring_view> url_hosts =
      chrome::ChromeURLHosts();
#if BUILDFLAG(IS_ANDROID)
  builtins.reserve(url_hosts.size());
#else
  builtins.reserve(url_hosts.size() + kChromeSettingsSubPages.size());
#endif

  for (base::cstring_view chrome_builtin_host : url_hosts) {
    builtins.push_back(base::ASCIIToUTF16(chrome_builtin_host));
  }
  std::ranges::sort(builtins);

#if !BUILDFLAG(IS_ANDROID)
  std::u16string settings(chrome::kChromeUISettingsHost16);
  settings += u"/";
  for (base::cstring_view chrome_settings_sub_page : kChromeSettingsSubPages) {
    builtins.push_back(settings + base::ASCIIToUTF16(chrome_settings_sub_page));
  }
#endif

  return builtins;
}

std::vector<std::u16string>
ChromeAutocompleteProviderClient::GetBuiltinsToProvideAsUserTypes() {
  std::vector<std::u16string> builtins_to_provide;
  builtins_to_provide.push_back(chrome::kChromeUIChromeURLsURL16);
  builtins_to_provide.push_back(chrome::kChromeUIFlagsURL16);
#if !BUILDFLAG(IS_ANDROID)
  builtins_to_provide.push_back(chrome::kChromeUISettingsURL16);
#endif
  builtins_to_provide.push_back(chrome::kChromeUIVersionURL16);
  return builtins_to_provide;
}

component_updater::ComponentUpdateService*
ChromeAutocompleteProviderClient::GetComponentUpdateService() {
  return g_browser_process->component_updater();
}

OmniboxTriggeredFeatureService*
ChromeAutocompleteProviderClient::GetOmniboxTriggeredFeatureService() const {
  return omnibox_triggered_feature_service_.get();
}

signin::IdentityManager* ChromeAutocompleteProviderClient::GetIdentityManager()
    const {
  return IdentityManagerFactory::GetForProfile(profile_);
}

AutocompleteScoringModelService*
ChromeAutocompleteProviderClient::GetAutocompleteScoringModelService() const {
  return AutocompleteScoringModelServiceFactory::GetForProfile(profile_);
}

OnDeviceTailModelService*
ChromeAutocompleteProviderClient::GetOnDeviceTailModelService() const {
  return OnDeviceTailModelServiceFactory::GetForProfile(profile_);
}

ProviderStateService*
ChromeAutocompleteProviderClient::GetProviderStateService() const {
  return ProviderStateServiceFactory::GetForProfile(profile_);
}

tab_groups::TabGroupSyncService*
ChromeAutocompleteProviderClient::GetTabGroupSyncService() const {
  return tab_groups::TabGroupSyncServiceFactory::GetForProfile(profile_);
}

sync_sessions::SessionSyncService*
ChromeAutocompleteProviderClient::GetSessionSyncService() const {
  return SessionSyncServiceFactory::GetForProfile(profile_);
}

sessions::TabRestoreService*
ChromeAutocompleteProviderClient::GetTabRestoreService() const {
  return TabRestoreServiceFactory::GetForProfile(profile_);
}

AimEligibilityService*
ChromeAutocompleteProviderClient::GetAimEligibilityService() const {
  return AimEligibilityServiceFactory::GetForProfile(profile_);
}

AiModeButtonService* ChromeAutocompleteProviderClient::GetAiModeButtonService()
    const {
  return AiModeButtonServiceFactory::GetForProfile(profile_);
}

bool ChromeAutocompleteProviderClient::IsOffTheRecord() const {
  return profile_->IsOffTheRecord();
}

bool ChromeAutocompleteProviderClient::IsPrimaryOTRProfileWithRegularParent()
    const {
  return profile_->IsPrimaryOTRProfileWithRegularParent();
}

bool ChromeAutocompleteProviderClient::IsIncognitoProfile() const {
  return profile_->IsIncognitoProfile();
}

bool ChromeAutocompleteProviderClient::IsGuestSession() const {
  return profile_->IsGuestSession();
}

bool ChromeAutocompleteProviderClient::SearchSuggestEnabled() const {
#if BUILDFLAG(IS_CHROMEOS)
  return profile_->GetPrefs()->GetBoolean(prefs::kSearchSuggestEnabled) &&
         (!g_browser_process->platform_part() ||
          !g_browser_process->platform_part()->essential_search_manager() ||
          !g_browser_process->platform_part()
               ->essential_search_manager()
               ->ShouldDisableSearchSuggest());
#else
  return profile_->GetPrefs()->GetBoolean(prefs::kSearchSuggestEnabled);
#endif
}

bool ChromeAutocompleteProviderClient::AllowDeletingBrowserHistory() const {
  return profile_->GetPrefs()->GetBoolean(prefs::kAllowDeletingBrowserHistory);
}

bool ChromeAutocompleteProviderClient::IsUrlDataCollectionActive() const {
  return url_consent_helper_->IsEnabled();
}

bool ChromeAutocompleteProviderClient::IsPersonalizedUrlDataCollectionActive()
    const {
  return personalized_url_consent_helper_->IsEnabled();
}

bool ChromeAutocompleteProviderClient::IsAuthenticated() const {
  const auto* identity_manager =
      IdentityManagerFactory::GetForProfile(profile_);
  return identity_manager && !identity_manager->GetAccountsInCookieJar()
                                  .GetPotentiallyInvalidSignedInAccounts()
                                  .empty();
}

std::string ChromeAutocompleteProviderClient::ProfileUserName() const {
  return profile_->GetProfileUserName();
}

void ChromeAutocompleteProviderClient::Classify(
    const std::u16string& text,
    bool in_keyword_mode,
    bool allow_exact_keyword_match,
    metrics::OmniboxEventProto::PageClassification page_classification,
    AutocompleteMatch* match,
    GURL* alternate_nav_url) {
  AutocompleteClassifier* classifier = GetAutocompleteClassifier();
  CHECK(classifier, base::NotFatalUntil::M161);
  classifier->Classify(text, in_keyword_mode, allow_exact_keyword_match,
                       page_classification, match, alternate_nav_url);
}

void ChromeAutocompleteProviderClient::DeleteMatchingURLsForKeywordFromHistory(
    history::KeywordID keyword_id,
    const std::u16string& term) {
  if (auto* history_service = GetHistoryService()) {
    history_service->DeleteMatchingURLsForKeyword(keyword_id, term);
  }
}

void ChromeAutocompleteProviderClient::PrefetchImage(const GURL& url) {
  // Note: Android uses different image fetching mechanism to avoid
  // penalty of copying byte buffers from C++ to Java.
#if !BUILDFLAG(IS_ANDROID)
  BitmapFetcherService* bitmap_fetcher_service =
      BitmapFetcherServiceFactory::GetForBrowserContext(profile_);
  bitmap_fetcher_service->Prefetch(url);
#endif  // !BUILDFLAG(IS_ANDROID)
}

void ChromeAutocompleteProviderClient::StartServiceWorker(
    const GURL& destination_url) {
  if (!SearchSuggestEnabled()) {
    return;
  }

  if (profile_->IsOffTheRecord()) {
    return;
  }

  content::StoragePartition* partition = storage_partition_;
  if (!partition) {
    partition = profile_->GetDefaultStoragePartition();
  }
  if (!partition) {
    return;
  }

  content::ServiceWorkerContext* context = partition->GetServiceWorkerContext();
  if (!context) {
    return;
  }

  context->StartServiceWorkerForNavigationHint(
      destination_url,
      blink::StorageKey::CreateFirstParty(url::Origin::Create(destination_url)),
      base::DoNothing());
}

const TabMatcher& ChromeAutocompleteProviderClient::GetTabMatcher() const {
  return tab_matcher_;
}

bool ChromeAutocompleteProviderClient::IsIncognitoModeAvailable() const {
  return IncognitoModePrefs::IsIncognitoAllowed(profile_);
}

bool ChromeAutocompleteProviderClient::IsLensEnabled() const {
#if BUILDFLAG(IS_ANDROID)
  if (base::FeatureList::IsEnabled(lens::features::kLensOverlayAndroid)) {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    return LensSupportStatusHelperJni::isLensSearchSupported(
        env, profile_->GetJavaObject(),
        profile_->IsPrimaryOTRProfileWithRegularParent());
  }

#else
  if (auto* lens_search_controller =
          GetLensSearchController(GetWebContents(web_contents_getter_))) {
    // Guaranteed to exist if lens_search_controller is not null.
    return lens::LensOverlayEntryPointController::From(
               lens_search_controller->GetTabInterface()
                   ->GetBrowserWindowInterface())
        ->IsEnabled();
  }
#endif  // BUILDFLAG(IS_ANDROID)

  return false;
}

bool ChromeAutocompleteProviderClient::AreLensEntrypointsVisible() const {
#if BUILDFLAG(IS_ANDROID)
  return IsLensEnabled();
#else
  if (auto* lens_search_controller =
          GetLensSearchController(GetWebContents(web_contents_getter_))) {
    // Guaranteed to exist if lens_search_controller is  not null.
    return lens::LensOverlayEntryPointController::From(
               lens_search_controller->GetTabInterface()
                   ->GetBrowserWindowInterface())
        ->AreVisible();
  }
  return false;
#endif  // BUILDFLAG(IS_ANDROID)
}

bool ChromeAutocompleteProviderClient::CanOpenCoBrowsePanelWithoutLens() const {
#if BUILDFLAG(IS_ANDROID)
  // TODO(crbug.com/593174189): Rename this method to reflect non-panel AI Mode
  // fulfillment on mobile.
  if (omnibox_feature_configs::MobileContextualSuggestions::Get()
              .AskShortcutLimit() > 0 &&
      SupportsMobileContextualSuggestions(
          profile_, GetWebContents(web_contents_getter_))) {
    return true;
  }
  // On Desktop Android the "Ask Google about this page" action opens the
  // Contextual Tasks side panel, so it does not depend on Lens.
  return web_contents_getter_ &&
         contextual_tasks::kContextualTasksEntryPointsOmnibox.Get() &&
         contextual_tasks::ContextualTasksBridge::
             ShouldShowAskGoogleEntryPoints(web_contents_getter_.Run());
#else
  return false;
#endif  // BUILDFLAG(IS_ANDROID)
}

bool ChromeAutocompleteProviderClient::
    CanFulfillContextualSuggestionsWithoutLens() const {
#if BUILDFLAG(IS_ANDROID)
  if (omnibox_feature_configs::MobileContextualSuggestions::Get()
              .EffectiveContextualSuggestionsLimit() > 0 &&
      SupportsMobileContextualSuggestions(
          profile_, GetWebContents(web_contents_getter_))) {
    return true;
  }
  return web_contents_getter_ &&
         contextual_tasks::ContextualTasksOmniboxQueryHelper::IsEligible(
             web_contents_getter_.Run());
#else
  return false;
#endif  // BUILDFLAG(IS_ANDROID)
}

std::optional<bool> ChromeAutocompleteProviderClient::IsPagePaywalled() const {
#if !BUILDFLAG(IS_ANDROID)
  if (auto* web_contents = GetWebContents(web_contents_getter_)) {
    if (auto* tab_helper = OmniboxTabHelper::FromWebContents(web_contents)) {
      return tab_helper->IsPagePaywalled();
    }
  }
#endif  // !BUILDFLAG(IS_ANDROID)
  return false;
}

bool ChromeAutocompleteProviderClient::ShouldSendContextualUrlSuggestParam()
    const {
  return IsContextualSearchFeatureEnabled(
      omnibox_feature_configs::ContextualSearch::kSendContextualUrlSuggestParam,
      GetAimEligibilityService());
}

bool ChromeAutocompleteProviderClient::ShouldSendPageTitleSuggestParam() const {
  return IsContextualSearchFeatureEnabled(
      omnibox_feature_configs::ContextualSearch::kSendPageTitleSuggestParam,
      GetAimEligibilityService());
}

bool ChromeAutocompleteProviderClient::IsAskGShowChipEnabled() const {
#if !BUILDFLAG(IS_ANDROID)
  return IsOmniboxNextAimPopupEnabled() && omnibox::kAskGShowChip.Get();
#else
  return false;
#endif  // !BUILDFLAG(IS_ANDROID)
}

bool ChromeAutocompleteProviderClient::IsOmniboxNextAimPopupEnabled() const {
#if !BUILDFLAG(IS_ANDROID)
  return omnibox::IsAimPopupEnabled(profile_);
#else
  return false;
#endif  // !BUILDFLAG(IS_ANDROID)
}

bool ChromeAutocompleteProviderClient::IsGeminiStarterPackEnabled() const {
  return AutocompleteProviderClient::IsGeminiStarterPackEnabled() &&
         profile_->GetPrefs()->GetInteger(
             optimization_guide::prefs::kGeminiSettings) == 0;
}

base::CallbackListSubscription
ChromeAutocompleteProviderClient::GetLensSuggestInputsWhenReady(
    LensOverlaySuggestInputsCallback callback) const {
#if !BUILDFLAG(IS_ANDROID)
  if (auto* lens_searchbox_controller =
          GetLensSearchboxController(GetWebContents(web_contents_getter_))) {
    return lens_searchbox_controller->GetLensSuggestInputsWhenReady(
        std::move(callback));
  }
#endif  // !BUILDFLAG(IS_ANDROID)
  std::move(callback).Run(std::nullopt);
  return {};
}

base::WeakPtr<AutocompleteProviderClient>
ChromeAutocompleteProviderClient::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

bool ChromeAutocompleteProviderClient::IsWebUiNtpEnabledForDesktopAndroid()
    const {
  return search::IsWebUiNtpEnabledForDesktopAndroid();
}

void ChromeAutocompleteProviderClient::NewIncognitoWindow() {
#if !BUILDFLAG(IS_ANDROID)
  chrome::NewIncognitoWindow(profile_);
#endif  // !BUILDFLAG(IS_ANDROID)
}

void ChromeAutocompleteProviderClient::OpenIncognitoClearBrowsingDataDialog() {
#if !BUILDFLAG(IS_ANDROID)
  if (BrowserWindowInterface* const bwi =
          GetLastActiveBrowserWindowInterfaceWithAnyProfile()) {
    chrome::ShowIncognitoClearBrowsingDataDialog(bwi);
  }
#endif  // !BUILDFLAG(IS_ANDROID)
}

void ChromeAutocompleteProviderClient::CloseIncognitoWindows() {
#if !BUILDFLAG(IS_ANDROID)
  if (profile_->IsPrimaryOTRProfileWithRegularParent()) {
    chrome::CloseAllBrowsersWithIncognitoProfile(profile_);
  }
#endif  // !BUILDFLAG(IS_ANDROID)
}

bool ChromeAutocompleteProviderClient::OpenJourneys(const std::string& query) {
#if !BUILDFLAG(IS_ANDROID)
  BrowserWindowInterface* const bwi =
      GetLastActiveBrowserWindowInterfaceWithAnyProfile();
  if (!bwi) {
    return false;
  }

  auto* const history_clusters_side_panel_coordinator =
      HistoryClustersSidePanelCoordinator::From(bwi);
  if (history_clusters_side_panel_coordinator &&
      history_clusters_side_panel_coordinator->Show(query)) {
    return true;
  }

#endif  // !BUILDFLAG(IS_ANDROID)

  return false;
}

bool ChromeAutocompleteProviderClient::ShouldOpenCoBrowsePanel() const {
#if !BUILDFLAG(IS_ANDROID)
  // The CoBrowse side panel depends on sharing the current tab, so don't open
  // it when tab sharing isn't supported.
  if (!omnibox::AreContextualTasksEligible(profile_) ||
      !contextual_tasks::IsTabSharingEligible(profile_)) {
    return false;
  }

  return omnibox::kAskGCoBrowse.Get() ||
         omnibox::kAskGCoBrowseWithVisualSelection.Get();
#else
  return ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_DESKTOP &&
         CanOpenCoBrowsePanelWithoutLens();
#endif
}

void ChromeAutocompleteProviderClient::OpenCoBrowsePanel() {
#if !BUILDFLAG(IS_ANDROID)
  content::WebContents* web_contents = GetWebContents(web_contents_getter_);
  auto* tab = web_contents
                  ? tabs::TabInterface::MaybeGetFromContents(web_contents)
                  : nullptr;
  if (auto* lens_controller = LensSearchController::From(tab)) {
    const bool open_lens_overlay =
        omnibox::kAskGCoBrowseWithVisualSelection.Get();
    lens_controller->StartZeroStateSessionInSidePanel(
        omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_COBROWSE_OMNIBOX_ACTION,
        lens::LensOverlayInvocationSource::kOmniboxPageAction,
        LensSearchController::ZeroStateSidePanelOptions{
            .open_lens_overlay = open_lens_overlay,
            .upload_active_tab_context_immediately = !open_lens_overlay,
        });

    // Focus the side panel so that focus is not left on the omnibox.
    BrowserWindowInterface* bwi =
        tab ? tab->GetBrowserWindowInterface() : nullptr;
    if (auto* controller =
            contextual_tasks::ContextualTasksPanelController::From(bwi)) {
      if (auto* side_panel_contents = controller->GetActiveWebContents()) {
        side_panel_contents->Focus();
      }
    }
  }
#endif
}

void ChromeAutocompleteProviderClient::OpenLensOverlay(
    bool show,
    lens::LensOverlayInvocationSource invocation_source) {
#if !BUILDFLAG(IS_ANDROID)
  if (auto* lens_search_controller =
          GetLensSearchController(GetWebContents(web_contents_getter_))) {
    if (show) {
      // Force showing the contextual search box in the Lens Overlay, unless
      // kAskGLensChipRoute is enabled.
      bool show_csb = !omnibox::kAskGLensChipRoute.Get();
      lens_search_controller->OpenLensOverlay(invocation_source, show_csb);
    } else {
      // TODO(crbug.com/402497756): For prototyping, reusing the existing
      // omnibox entry point. However, for production, create a new invocation
      // source for this new entry point.
      lens_search_controller->StartContextualization(
          lens::LensOverlayInvocationSource::kOmnibox);
    }
  }
#endif  // !BUILDFLAG(IS_ANDROID)
}

void ChromeAutocompleteProviderClient::IssueContextualSearchRequest(
    const GURL& destination_url,
    omnibox::AutocompleteMatchType match_type,
    bool is_zero_prefix_suggestion) {
#if !BUILDFLAG(IS_ANDROID)
  if (auto* web_contents = GetWebContents(web_contents_getter_)) {
    web_contents->Focus();
    if (auto* lens_search_controller = GetLensSearchController(web_contents)) {
      bool grant_session_permission =
          base::FeatureList::IsEnabled(
              omnibox::kWebUIOmniboxAskGAboutThisPage) &&
          omnibox::kAskGBypassPrivacyNotice.Get();
      lens_search_controller->IssueContextualSearchRequest(
          lens::LensOverlayInvocationSource::kOmniboxContextualSuggestion,
          destination_url, match_type, is_zero_prefix_suggestion,
          grant_session_permission);
    }
  }
#endif  // !BUILDFLAG(IS_ANDROID)
}

void ChromeAutocompleteProviderClient::PromptPageTranslation() {
#if !BUILDFLAG(IS_ANDROID)
  BrowserWindowInterface* const bwi =
      GetLastActiveBrowserWindowInterfaceWithAnyProfile();
  content::WebContents* contents = nullptr;
  if (bwi) {
    contents = bwi->GetTabStripModel()->GetActiveWebContents();
  }
  if (contents) {
    ChromeTranslateClient* translate_client =
        ChromeTranslateClient::FromWebContents(contents);
    if (translate_client) {
      CHECK_NE(nullptr, translate_client->GetTranslateManager(),
               base::NotFatalUntil::M161);
      translate_client->GetTranslateManager()->ShowTranslateUI(
          /*auto_translate=*/true, /*triggered_from_menu=*/true);
    }
  }
#endif  // !BUILDFLAG(IS_ANDROID)
}

bool ChromeAutocompleteProviderClient::ShouldOpenComposeboxForAskG() const {
#if !BUILDFLAG(IS_ANDROID)
  if (!omnibox::AreContextualTasksEligible(profile_)) {
    return false;
  }

  return omnibox::IsAimPopupFeatureEnabled() && omnibox::kAskGComposeBox.Get();
#else
  return false;
#endif
}

// This is implemented in OmniboxEditModelActionClient.
void ChromeAutocompleteProviderClient::OpenComposeboxForAskG() {}

std::optional<AutocompleteProviderClient::ActionChipsPrefetchParams>
ChromeAutocompleteProviderClient::GetActionChipsPrefetchParams() const {
#if !BUILDFLAG(ENABLE_WEBUI_NTP)
  return std::nullopt;
#else
  content::WebContents* web_contents = nullptr;
#if !BUILDFLAG(IS_ANDROID)
  web_contents = GetWebContents(web_contents_getter_);
#endif  // !BUILDFLAG(IS_ANDROID)

  return action_chips::GetActionChipsPrefetchParams(profile_, this,
                                                    web_contents);
#endif  // !BUILDFLAG(ENABLE_WEBUI_NTP)
}
