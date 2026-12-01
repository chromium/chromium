// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/policy/model/configuration_policy_handler_list_factory.h"

#import <array>

#import "base/check.h"
#import "base/functional/bind.h"
#import "components/autofill/core/browser/policy/autofill_gen_ai_settings_policy_handler.h"
#import "components/autofill/core/common/autofill_prefs.h"
#import "components/bookmarks/common/bookmark_pref_names.h"
#import "components/bookmarks/managed/managed_bookmarks_policy_handler.h"
#import "components/browsing_data/core/pref_names.h"
#import "components/collaboration/public/pref_names.h"
#import "components/commerce/core/pref_names.h"
#import "components/component_updater/pref_names.h"
#import "components/content_settings/core/common/pref_names.h"
#import "components/contextual_search/pref_names.h"
#import "components/contextual_search/search_content_sharing_policy_handler.h"
#import "components/enterprise/browser/controller/chrome_browser_cloud_management_controller.h"
#import "components/enterprise/browser/data_region/data_region_policy_handler.h"
#import "components/enterprise/browser/reporting/cloud_profile_reporting_policy_handler.h"
#import "components/enterprise/browser/reporting/cloud_reporting_frequency_policy_handler.h"
#import "components/enterprise/browser/reporting/cloud_reporting_policy_handler.h"
#import "components/enterprise/browser/reporting/common_pref_names.h"
#import "components/enterprise/client_certificates/core/prefs.h"
#import "components/enterprise/connectors/core/connectors_prefs.h"
#import "components/enterprise/connectors/core/enterprise_connectors_policy_handler.h"
#import "components/enterprise/data_controls/core/browser/data_controls_policy_handler.h"
#import "components/enterprise/data_controls/core/browser/prefs.h"
#import "components/enterprise/device_trust/prefs.h"
#import "components/enterprise/idle/idle_timeout_policy_handler.h"
#import "components/enterprise/isolated_mode/prefs.h"
#import "components/enterprise/net/core/proxy_provisioning_domains_policy_handler.h"
#import "components/enterprise/watermarking/watermark_style_policy_handler.h"
#import "components/history/core/common/pref_names.h"
#import "components/lens/lens_overlay_permission_utils.h"
#import "components/metrics/metrics_pref_names.h"
#import "components/omnibox/browser/omnibox_prefs.h"
#import "components/optimization_guide/core/feature_registry/feature_registration.h"
#import "components/password_manager/core/common/password_manager_pref_names.h"
#import "components/policy/core/browser/boolean_disabling_policy_handler.h"
#import "components/policy/core/browser/configuration_policy_handler.h"
#import "components/policy/core/browser/configuration_policy_handler_list.h"
#import "components/policy/core/browser/configuration_policy_handler_parameters.h"
#import "components/policy/core/browser/gen_ai_default_settings_policy_handler.h"
#import "components/policy/core/browser/url_list/incognito_mode_policy_handler.h"
#import "components/policy/core/browser/url_list/url_allowlist_policy_handler.h"
#import "components/policy/core/browser/url_list/url_blocklist_policy_handler.h"
#import "components/policy/core/browser/url_list/url_list_policy_pref_names.h"
#import "components/policy/core/browser/url_list/url_scheme_list_policy_handler.h"
#import "components/policy/core/common/policy_pref_names.h"
#import "components/policy/policy_constants.h"
#import "components/proxy_config/proxy_config_pref_names.h"
#import "components/safe_browsing/core/common/safe_browsing_policy_handler.h"
#import "components/safe_browsing/core/common/safe_browsing_prefs.h"
#import "components/search_engines/enterprise/default_search_policy_handler.h"
#import "components/security_interstitials/core/https_only_mode_policy_handler.h"
#import "components/security_interstitials/core/pref_names.h"
#import "components/signin/public/base/signin_pref_names.h"
#import "components/sync/service/sync_policy_handler.h"
#import "components/themes/theme_color_policy_handler.h"
#import "components/translate/core/browser/translate_pref_names.h"
#import "components/unified_consent/pref_names.h"
#import "components/variations/pref_names.h"
#import "components/variations/service/variations_service.h"
#import "ios/chrome/browser/policy/model/browser_signin_policy_handler.h"
#import "ios/chrome/browser/policy/model/developer_tools_policy_handler.h"
#import "ios/chrome/browser/policy/model/gemini_spark_settings_policy_handler.h"
#import "ios/chrome/browser/policy/model/network_prediction_policy_handler.h"
#import "ios/chrome/browser/policy/model/new_tab_page_location_policy_handler.h"
#import "ios/chrome/browser/policy/model/restrict_accounts_policy_handler.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"

using policy::AutofillGenAiSettingsPolicyHandler;
using policy::GenAiDefaultSettingsPolicyHandler;
using policy::PolicyToPreferenceMapEntry;
using policy::SimplePolicyHandler;

namespace {

// List of policy types to preference names. This is used for simple policies
// that directly map to a single preference.
// clang-format off
constexpr auto kSimplePolicyMap = std::to_array<PolicyToPreferenceMapEntry>({
  { policy::key::kAllowChromeDataInBackups,
    prefs::kAllowChromeDataInBackups,
    base::Value::Type::BOOLEAN },
  { policy::key::kAllowDeletingBrowserHistory,
    prefs::kAllowDeletingBrowserHistory,
    base::Value::Type::BOOLEAN },
  { policy::key::kAllowDinosaurEasterEgg,
    prefs::kAllowDinosaurEasterEgg,
    base::Value::Type::BOOLEAN },
  { policy::key::kAppStoreRatingEnabled,
    prefs::kAppStoreRatingPolicyEnabled,
    base::Value::Type::BOOLEAN },
  { policy::key::kComponentUpdatesEnabled,
    prefs::kComponentUpdatesEnabled,
    base::Value::Type::BOOLEAN },
  { policy::key::kChromeVariations,
    variations::prefs::kVariationsRestrictionsByPolicy,
    base::Value::Type::INTEGER },
  { policy::key::kVariationsRestrictParameter,
    variations::prefs::kVariationsRestrictParameter,
    base::Value::Type::STRING },
  { policy::key::kCredentialProviderPromoEnabled,
    prefs::kIosCredentialProviderPromoPolicyEnabled,
    base::Value::Type::BOOLEAN },
  { policy::key::kDisableSafeBrowsingProceedAnyway,
    prefs::kSafeBrowsingProceedAnywayDisabled,
    base::Value::Type::BOOLEAN },
  { policy::key::kDisableScreenshots,
    policy::policy_prefs::kDisableScreenshots,
    base::Value::Type::BOOLEAN },
  { policy::key::kEditBookmarksEnabled,
    bookmarks::prefs::kEditBookmarksEnabled,
    base::Value::Type::BOOLEAN },
  { policy::key::kPasswordManagerEnabled,
    password_manager::prefs::kCredentialsEnableService,
    base::Value::Type::BOOLEAN },
  { policy::key::kPasswordManagerPasskeysEnabled,
    password_manager::prefs::kCredentialsEnablePasskeys,
    base::Value::Type::BOOLEAN },
  { policy::key::kPasswordSharingEnabled,
    password_manager::prefs::kPasswordSharingEnabled,
    base::Value::Type::BOOLEAN },
  { policy::key::kDefaultPopupsSetting,
    prefs::kManagedDefaultPopupsSetting,
    base::Value::Type::INTEGER },
  { policy::key::kDeletingUndecryptablePasswordsEnabled,
    password_manager::prefs::kDeletingUndecryptablePasswordsEnabled,
    base::Value::Type::BOOLEAN },
  { policy::key::kNTPContentSuggestionsEnabled,
    prefs::kNTPContentSuggestionsEnabled,
    base::Value::Type::BOOLEAN },
  { policy::key::kMetricsReportingEnabled,
    metrics::prefs::kMetricsReportingEnabled,
    base::Value::Type::BOOLEAN },
  { policy::key::kPolicyRefreshRate,
    policy::policy_prefs::kUserPolicyRefreshRate,
    base::Value::Type::INTEGER },
  { policy::key::kPolicyTestPageEnabled,
    policy::policy_prefs::kPolicyTestPageEnabled,
    base::Value::Type::BOOLEAN},
  { policy::key::kPopupsAllowedForUrls,
    prefs::kManagedPopupsAllowedForUrls,
    base::Value::Type::LIST },
  { policy::key::kPopupsBlockedForUrls,
    prefs::kManagedPopupsBlockedForUrls,
    base::Value::Type::LIST },
  { policy::key::kPrintingEnabled,
    prefs::kPrintingEnabled,
    base::Value::Type::BOOLEAN },
  { policy::key::kSafeBrowsingAllowlistDomains,
    prefs::kSafeBrowsingAllowlistDomains,
    base::Value::Type::LIST },
  { policy::key::kSafeBrowsingEnabled,
    prefs::kSafeBrowsingEnabled,
    base::Value::Type::BOOLEAN },
  { policy::key::kSafeBrowsingProxiedRealTimeChecksAllowed,
    prefs::kHashPrefixRealTimeChecksAllowedByPolicy,
    base::Value::Type::BOOLEAN },
  { policy::key::kSavingBrowserHistoryDisabled,
    prefs::kSavingBrowserHistoryDisabled,
    base::Value::Type::BOOLEAN },
  { policy::key::kSearchSuggestEnabled,
    prefs::kSearchSuggestEnabled,
    base::Value::Type::BOOLEAN },
  { policy::key::kTranslateEnabled,
    translate::prefs::kOfferTranslateEnabled,
    base::Value::Type::BOOLEAN },
  { policy::key::kShoppingListEnabled,
    commerce::kShoppingListEnabledPrefName,
    base::Value::Type::BOOLEAN},
  { policy::key::kContextMenuPhotoSharingSettings,
    prefs::kIosSaveToPhotosContextMenuPolicySettings,
    base::Value::Type::INTEGER },
  { policy::key::kInsecureFormsWarningsEnabled,
    prefs::kInsecureFormWarningsEnabled,
    base::Value::Type::BOOLEAN },
  { policy::key::kLookalikeWarningAllowlistDomains,
    prefs::kLookalikeWarningAllowlistDomains,
    base::Value::Type::LIST },
  { policy::key::kDownloadManagerSaveToDriveSettings,
    prefs::kIosSaveToDriveDownloadManagerPolicySettings,
    base::Value::Type::INTEGER },
  { policy::key::kTabCompareSettings,
    optimization_guide::prefs::kProductSpecificationsEnterprisePolicyAllowed,
    base::Value::Type::INTEGER},
  { policy::key::kAutofillPredictionSettings,
    optimization_guide::prefs::kAutofillPredictionImprovementsEnterprisePolicyAllowed,
    base::Value::Type::INTEGER },
  { policy::key::kDownloadRestrictions,
    policy::policy_prefs::kDownloadRestrictions,
    base::Value::Type::INTEGER },
  { policy::key::kFilePickerChooseFromDriveSettings,
    prefs::kIosChooseFromDriveFilePickerPolicySettings,
    base::Value::Type::INTEGER },
  { policy::key::kProfileSeparationDataMigrationSettings,
    prefs::kProfileSeparationDataMigrationSettings,
    base::Value::Type::INTEGER },
  { policy::key::kProvisionalNotificationsAllowed,
    prefs::kProvisionalNotificationsAllowedByPolicy,
    base::Value::Type::BOOLEAN },
  { policy::key::kAIModeSettings,
    omnibox::kAIModeSettings,
    base::Value::Type::INTEGER },
  { policy::key::kThirdPartyAiChatSettings,
    omnibox::kThirdPartyAiChatSettings,
    base::Value::Type::INTEGER },
  { policy::key::kGeminiSettings,
    prefs::kGeminiEnabledByPolicy,
    base::Value::Type::INTEGER },
  { policy::key::kGeminiActOnWebSettings,
    prefs::kGeminiActOnWebSettings,
    base::Value::Type::INTEGER },
  { policy::key::kGenAiDefaultSettings,
    prefs::kGenAiEnabledByPolicy,
    base::Value::Type::INTEGER },
  { policy::key::kChromeSuggestionsSettings,
    optimization_guide::prefs::kChromeSuggestionsSettings,
    base::Value::Type::INTEGER },
  { policy::key::kNTPCustomBackgroundEnabled,
    prefs::kNTPCustomBackgroundEnabledByPolicy,
    base::Value::Type::BOOLEAN },
  { policy::key::kProvisionManagedClientCertificateForUser,
    client_certificates::prefs::kProvisionManagedClientCertificateForUserPrefs,
    base::Value::Type::INTEGER },
  { policy::key::kProvisionManagedClientCertificateForBrowser,
    client_certificates::prefs::kProvisionManagedClientCertificateForBrowserPrefs,
    base::Value::Type::INTEGER },
  { policy::key::kIsolatedModeSettings,
    enterprise_isolated_mode::kEnterpriseIsolatedModeSettings,
    base::Value::Type::INTEGER },
  { policy::key::kEnableProxyOverrideRulesForAllUsers,
    proxy_config::prefs::kEnableProxyOverrideRulesForAllUsers,
    base::Value::Type::INTEGER },
  { policy::key::kSafeSitesFilterBehavior,
    policy::policy_prefs::kSafeSitesFilterBehavior,
    base::Value::Type::INTEGER },
});
// clang-format on

void PopulatePolicyHandlerParameters(
    policy::PolicyHandlerParameters* parameters) {}

}  // namespace

std::unique_ptr<policy::ConfigurationPolicyHandlerList> BuildPolicyHandlerList(
    bool are_future_policies_allowed_by_default,
    const policy::Schema& chrome_schema) {
  std::unique_ptr<policy::ConfigurationPolicyHandlerList> handlers =
      std::make_unique<policy::ConfigurationPolicyHandlerList>(
          base::BindRepeating(&PopulatePolicyHandlerParameters),
          base::BindRepeating(&policy::GetChromePolicyDetails),
          are_future_policies_allowed_by_default,
          policy::ChromeBrowserCloudManagementController::IsEnabled());

  for (const PolicyToPreferenceMapEntry& entry : kSimplePolicyMap) {
    handlers->AddHandler(std::make_unique<SimplePolicyHandler>(
        entry.policy_name, entry.preference_path, entry.value_type));
  }

  handlers->AddHandler(std::make_unique<policy::BooleanDisablingPolicyHandler>(
      policy::key::kAllowDeletingBrowserHistory,
      browsing_data::prefs::kDeleteBrowsingHistory));
  handlers->AddHandler(std::make_unique<policy::BooleanDisablingPolicyHandler>(
      policy::key::kAutofillAddressEnabled,
      autofill::prefs::kAutofillProfileEnabled));
  handlers->AddHandler(std::make_unique<policy::BooleanDisablingPolicyHandler>(
      policy::key::kAutofillCreditCardEnabled,
      autofill::prefs::kAutofillCreditCardEnabled));
  handlers->AddHandler(
      std::make_unique<policy::BrowserSigninPolicyHandler>(chrome_schema));
  handlers->AddHandler(std::make_unique<DeveloperToolsPolicyHandler>());
  handlers->AddHandler(
      std::make_unique<policy::RestrictAccountsPolicyHandler>(chrome_schema));
  handlers->AddHandler(std::make_unique<policy::DefaultSearchPolicyHandler>());
  handlers->AddHandler(
      std::make_unique<safe_browsing::SafeBrowsingPolicyHandler>());
  handlers->AddHandler(
      std::make_unique<bookmarks::ManagedBookmarksPolicyHandler>(
          chrome_schema));
  handlers->AddHandler(std::make_unique<syncer::SyncPolicyHandler>());
  handlers->AddHandler(
      std::make_unique<enterprise_reporting::CloudReportingPolicyHandler>());
  handlers->AddHandler(
      std::make_unique<
          enterprise_reporting::CloudReportingFrequencyPolicyHandler>());
  handlers->AddHandler(
      std::make_unique<
          enterprise_reporting::CloudProfileReportingPolicyHandler>());
  handlers->AddHandler(
      std::make_unique<policy::NewTabPageLocationPolicyHandler>());
  handlers->AddHandler(std::make_unique<policy::URLAllowlistPolicyHandler>(
      policy::key::kURLAllowlist));
  handlers->AddHandler(std::make_unique<policy::URLBlocklistPolicyHandler>(
      policy::key::kURLBlocklist));

  handlers->AddHandler(
      std::make_unique<policy::SimpleSchemaValidatingPolicyHandler>(
          policy::key::kWebAnnotations, prefs::kWebAnnotationsPolicy,
          chrome_schema, policy::SchemaOnErrorStrategy::SCHEMA_ALLOW_UNKNOWN,
          policy::SimpleSchemaValidatingPolicyHandler::RECOMMENDED_PROHIBITED,
          policy::SimpleSchemaValidatingPolicyHandler::MANDATORY_ALLOWED));

  handlers->AddHandler(
      std::make_unique<policy::SimpleSchemaValidatingPolicyHandler>(
          policy::key::kAutofillSettings,
          autofill::prefs::kAutofillTypesBlocked, chrome_schema,
          policy::SchemaOnErrorStrategy::
              SCHEMA_ALLOW_UNKNOWN_AND_INVALID_LIST_ENTRY,
          policy::SimpleSchemaValidatingPolicyHandler::RECOMMENDED_PROHIBITED,
          policy::SimpleSchemaValidatingPolicyHandler::MANDATORY_ALLOWED));

  handlers->AddHandler(std::make_unique<policy::CloudUserOnlyPolicyChecker>(
      std::make_unique<policy::SimpleSchemaValidatingPolicyHandler>(
          policy::key::kManagedClientCertificateForUserConfig,
          client_certificates::prefs::
              kManagedClientCertificateForUserConfigPrefs,
          chrome_schema, policy::SchemaOnErrorStrategy::SCHEMA_ALLOW_UNKNOWN,
          policy::SimpleSchemaValidatingPolicyHandler::RECOMMENDED_PROHIBITED,
          policy::SimpleSchemaValidatingPolicyHandler::MANDATORY_ALLOWED)));

  handlers->AddHandler(
      std::make_unique<policy::SimpleSchemaValidatingPolicyHandler>(
          policy::key::kManagedClientCertificateForBrowserConfig,
          client_certificates::prefs::
              kManagedClientCertificateForBrowserConfigPrefs,
          chrome_schema, policy::SchemaOnErrorStrategy::SCHEMA_ALLOW_UNKNOWN,
          policy::SimpleSchemaValidatingPolicyHandler::RECOMMENDED_PROHIBITED,
          policy::SimpleSchemaValidatingPolicyHandler::MANDATORY_ALLOWED));

  handlers->AddHandler(std::make_unique<policy::SimpleDeprecatingPolicyHandler>(
      std::make_unique<policy::SimplePolicyHandler>(
          policy::key::kUrlKeyedAnonymizedDataCollectionEnabled,
          unified_consent::prefs::kUrlKeyedAnonymizedDataCollectionEnabled,
          base::Value::Type::BOOLEAN),
      std::make_unique<policy::BooleanDisablingPolicyHandler>(
          policy::key::kUrlKeyedMetricsAllowed,
          unified_consent::prefs::kUrlKeyedAnonymizedDataCollectionEnabled)));
  // Do not change order of `IdleTimeoutActionsPolicyHandler` and
  // `IdleTimeoutActionsPolicyHandler`.
  handlers->AddHandler(
      std::make_unique<enterprise_idle::IdleTimeoutActionsPolicyHandler>(
          chrome_schema));
  handlers->AddHandler(
      std::make_unique<enterprise_idle::IdleTimeoutPolicyHandler>());

  std::vector<GenAiDefaultSettingsPolicyHandler::GenAiPolicyDetails>
      gen_ai_default_policies;
  gen_ai_default_policies.emplace_back(
      policy::key::kLensOverlaySettings, lens::prefs::kLensOverlaySettings,
      policy::key::kSearchContentSharingSettings,
      GenAiDefaultSettingsPolicyHandler::PolicyValueToPrefMap(
          {{0, 0}, {1, 0}, {2, 1}}));
  gen_ai_default_policies.emplace_back(
      policy::key::kAIModeSettings, omnibox::kAIModeSettings,
      GenAiDefaultSettingsPolicyHandler::PolicyValueToPrefMap(
          {{0, 0}, {1, 0}, {2, 1}}));
  gen_ai_default_policies.emplace_back(
      policy::key::kThirdPartyAiChatSettings,
      omnibox::kThirdPartyAiChatSettings,
      GenAiDefaultSettingsPolicyHandler::PolicyValueToPrefMap(
          {{0, 0}, {1, 0}, {2, 1}}));
  gen_ai_default_policies.emplace_back(
      policy::key::kGeminiSettings, prefs::kGeminiEnabledByPolicy,
      GenAiDefaultSettingsPolicyHandler::PolicyValueToPrefMap(
          {{0, 0}, {1, 0}, {2, 1}}));
  // Default value for SearchContentSharingSettings is 0 if
  // GenAiDefaultSettings value is 0 or 1, or 1 if the latter is 2.
  gen_ai_default_policies.emplace_back(
      policy::key::kSearchContentSharingSettings,
      contextual_search::kSearchContentSharingSettings,
      GenAiDefaultSettingsPolicyHandler::PolicyValueToPrefMap(
          {{0, 0}, {1, 0}, {2, 1}}));
  gen_ai_default_policies.emplace_back(
      policy::key::kAutofillGenAiSettings,
      optimization_guide::prefs::kFindAndFillWithGeminiSettings);
  gen_ai_default_policies.emplace_back(
      policy::key::kAutofillPredictionSettings,
      optimization_guide::prefs::
          kAutofillPredictionImprovementsEnterprisePolicyAllowed,
      policy::key::kAutofillGenAiSettings,
      GenAiDefaultSettingsPolicyHandler::PolicyValueToPrefMap());
  handlers->AddHandler(std::make_unique<GenAiDefaultSettingsPolicyHandler>(
      gen_ai_default_policies));
  handlers->AddHandler(std::make_unique<AutofillGenAiSettingsPolicyHandler>(
      std::make_unique<GenAiDefaultSettingsPolicyHandler>(
          std::move(gen_ai_default_policies))));

  handlers->AddHandler(std::make_unique<policy::SimpleDeprecatingPolicyHandler>(
      std::make_unique<SimplePolicyHandler>(policy::key::kLensOverlaySettings,
                                            lens::prefs::kLensOverlaySettings,
                                            base::Value::Type::INTEGER),
      std::make_unique<contextual_search::SearchContentSharingPolicyHandler>(
          lens::prefs::kLensOverlaySettings,
          /* convert_policy_value_to_enabled_boolean= */ false)));

  handlers->AddHandler(std::make_unique<policy::SimpleDeprecatingPolicyHandler>(
      std::make_unique<SimplePolicyHandler>(
          policy::key::kLensCameraAssistedSearchEnabled,
          prefs::kLensCameraAssistedSearchPolicyAllowed,
          base::Value::Type::BOOLEAN),
      std::make_unique<contextual_search::SearchContentSharingPolicyHandler>(
          prefs::kLensCameraAssistedSearchPolicyAllowed,
          /* convert_policy_value_to_enabled_boolean= */ true)));

  handlers->AddHandler(std::make_unique<policy::CloudUserOnlyPolicyChecker>(
      std::make_unique<SimplePolicyHandler>(
          policy::key::kTabGroupSharingSettings,
          collaboration::prefs::kSharedTabGroupsManagedAccountSetting,
          base::Value::Type::INTEGER)));

  handlers->AddHandler(std::make_unique<policy::CloudUserOnlyPolicyChecker>(
      std::make_unique<SimplePolicyHandler>(
          policy::key::kUserSecurityAuthenticatedReporting,
          enterprise_reporting::kUserSecurityAuthenticatedReporting,
          base::Value::Type::BOOLEAN)));

  handlers->AddHandler(std::make_unique<policy::CloudUserOnlyPolicyChecker>(
      std::make_unique<SimplePolicyHandler>(
          policy::key::kUserSecuritySignalsReporting,
          enterprise_reporting::kUserSecuritySignalsReporting,
          base::Value::Type::BOOLEAN)));

  handlers->AddHandler(std::make_unique<ThemeColorPolicyHandler>());

  handlers->AddHandler(
      std::make_unique<WatermarkStylePolicyHandler>(chrome_schema));

  handlers->AddHandler(
      std::make_unique<
          enterprise_connectors::EnterpriseConnectorsPolicyHandler>(
          policy::key::kUserContextAwareAccessSignalsAllowlist,
          enterprise_connectors::kUserContextAwareAccessSignalsAllowlistPref,
          chrome_schema));

  handlers->AddHandler(
      std::make_unique<
          enterprise_connectors::EnterpriseConnectorsPolicyHandler>(
          policy::key::kBrowserContextAwareAccessSignalsAllowlist,
          enterprise_connectors::kBrowserContextAwareAccessSignalsAllowlistPref,
          chrome_schema));

  handlers->AddHandler(
      std::make_unique<
          enterprise_connectors::EnterpriseConnectorsPolicyHandler>(
          policy::key::kEnterpriseRealTimeUrlCheckMode,
          enterprise_connectors::kEnterpriseRealTimeUrlCheckMode,
          enterprise_connectors::kEnterpriseRealTimeUrlCheckScope,
          chrome_schema));

  handlers->AddHandler(
      std::make_unique<
          enterprise_connectors::EnterpriseConnectorsPolicyHandler>(
          policy::key::kOnBulkDataEntryEnterpriseConnector,
          enterprise_connectors::kOnBulkDataEntryPref,
          enterprise_connectors::kOnBulkDataEntryScopePref, chrome_schema));

  handlers->AddHandler(
      std::make_unique<
          enterprise_connectors::EnterpriseConnectorsPolicyHandler>(
          policy::key::kOnFileDownloadedEnterpriseConnector,
          enterprise_connectors::kOnFileDownloadedPref,
          enterprise_connectors::kOnFileDownloadedScopePref, chrome_schema));

  handlers->AddHandler(
      std::make_unique<
          enterprise_connectors::EnterpriseConnectorsPolicyHandler>(
          policy::key::kOnSecurityEventEnterpriseConnector,
          enterprise_connectors::kOnSecurityEventPref,
          enterprise_connectors::kOnSecurityEventScopePref, chrome_schema));

  handlers->AddHandler(
      std::make_unique<enterprise_net::ProxyProvisioningDomainsPolicyHandler>(
          chrome_schema));

  handlers->AddHandler(std::make_unique<policy::DataRegionPolicyHandler>(
      policy::key::kChromeDataRegionSetting, prefs::kChromeDataRegionSetting));

  handlers->AddHandler(
      std::make_unique<data_controls::DataControlsPolicyHandler>(
          policy::key::kDataControlsRules,
          data_controls::kDataControlsRulesPref, chrome_schema));

  handlers->AddHandler(
      std::make_unique<policy::SimpleJsonStringSchemaValidatingPolicyHandler>(
          policy::key::kAutoSelectCertificateForUrls,
          prefs::kManagedAutoSelectCertificateForUrls,
          chrome_schema.GetValidationSchema(),
          policy::SimpleSchemaValidatingPolicyHandler::RECOMMENDED_ALLOWED,
          policy::SimpleSchemaValidatingPolicyHandler::MANDATORY_ALLOWED));

  handlers->AddHandler(std::make_unique<policy::IncognitoModePolicyHandler>());

  handlers->AddHandler(std::make_unique<policy::CloudUserOnlyPolicyChecker>(
      std::make_unique<policy::URLSchemeListPolicyHandler>(
          policy::key::kSaasUsageReportingDomainUrlsForProfiles,
          enterprise_reporting::kSaasUsageDomainUrlsForProfile)));

  handlers->AddHandler(std::make_unique<policy::URLSchemeListPolicyHandler>(
      policy::key::kSaasUsageReportingDomainUrlsForBrowsers,
      enterprise_reporting::kSaasUsageDomainUrlsForBrowser));

  handlers->AddHandler(std::make_unique<policy::URLSchemeListPolicyHandler>(
      policy::key::kGeminiActOnWebAllowedForURLs,
      prefs::kGeminiActOnWebAllowedForURLs));

  handlers->AddHandler(std::make_unique<policy::URLSchemeListPolicyHandler>(
      policy::key::kGeminiActOnWebBlockedForURLs,
      prefs::kGeminiActOnWebBlockedForURLs));

  handlers->AddHandler(std::make_unique<GeminiSparkSettingsPolicyHandler>());

  handlers->AddHandler(std::make_unique<NetworkPredictionPolicyHandler>());

  return handlers;
}
