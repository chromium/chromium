// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_AUTOFILL_UI_BUNDLED_CHROME_AUTOFILL_CLIENT_IOS_H_
#define IOS_CHROME_BROWSER_AUTOFILL_UI_BUNDLED_CHROME_AUTOFILL_CLIENT_IOS_H_

#import <memory>
#import <optional>
#import <string>
#import <vector>

#import "base/callback_list.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "base/scoped_observation.h"
#import "components/autofill/core/browser/country_type.h"
#import "components/autofill/core/browser/crowdsourcing/autofill_crowdsourcing_manager.h"
#import "components/autofill/core/browser/crowdsourcing/votes_uploader.h"
#import "components/autofill/core/browser/data_manager/personal_data_manager.h"
#import "components/autofill/core/browser/data_manager/valuables/valuables_data_manager.h"
#import "components/autofill/core/browser/foundations/autofill_client.h"
#import "components/autofill/core/browser/integrators/autofill_ai/autofill_ai_manager.h"
#import "components/autofill/core/browser/integrators/password_form_classification.h"
#import "components/autofill/core/browser/integrators/personal_context/personal_context_notice_tracker.h"
#import "components/autofill/core/browser/metrics/form_interactions_ukm_logger.h"
#import "components/autofill/core/browser/payments/card_unmask_delegate.h"
#import "components/autofill/core/browser/single_field_fillers/autocomplete/autocomplete_history_manager.h"
#import "components/autofill/core/browser/studies/autofill_ablation_study.h"
#import "components/autofill/core/browser/ui/payments/card_unmask_prompt_options.h"
#import "components/autofill/core/browser/webdata/autofill_webdata_service.h"
#import "components/autofill/ios/browser/autofill_agent.h"
#import "components/autofill/ios/browser/autofill_client_ios.h"
#import "components/autofill/ios/browser/autofill_client_ios_bridge.h"
#import "components/autofill/ios/browser/autofill_suggestion_controller_ios.h"
#import "components/infobars/core/infobar_manager.h"
#import "components/prefs/pref_service.h"
#import "components/strike_database/strike_database.h"
#import "components/sync/service/sync_service.h"
#import "ios/chrome/browser/autofill/model/credit_card/autofill_save_card_infobar_delegate_ios.h"
#import "ios/chrome/browser/autofill/ui_bundled/ios_chrome_payments_autofill_client.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_wrapper.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/web/public/web_state_observer.h"

struct AmbientAutofillVerificationParams;
@protocol AutofillCommands;
@protocol FormInputAccessoryCommands;
class IOSDeviceAuthAvailabilityChecker;
class IOSDeviceAuthenticator;
@class UIViewController;

namespace actor {
enum class ActorControlState;
}  // namespace actor

namespace affiliations {
class AffiliationService;
}

namespace gfx {
class RectF;
}  // namespace gfx

namespace personal_context {
enum class PersonalContextEligibilityState;
class PersonalContextEligibilityService;
class PersonalContextFirstRunService;
}  // namespace personal_context

namespace subscription_eligibility {
class SubscriptionEligibilityService;
}  // namespace subscription_eligibility

namespace web {
class NavigationContext;
class WebState;
}  // namespace web

namespace autofill {

class AutofillAiSaveEntityInfoBarDelegateIOS;
class AutofillSuggestionDelegate;
class LogRouter;
class AutofillAiPersonalContextAccessManager;
class PersonalContextEntityMetadataManager;

enum class SuggestionType;

// Chrome iOS implementation of AutofillClient.
//
// Satisfies the AutofillClientIOS contract for the following reason.
// ChromeAutofillClientIOS is owned by web::WebStateUserData, so
// - first ~WebStateImpl() notifies web::WebStateObserver::WebStateDestroyed()
// - then ~WebStateImpl() invalidates weak_ptr(), and
// - then ~SupportsUserData() destroys WebStateUserData and thus
//   ChromeAutofillClientIOS.
class ChromeAutofillClientIOS : public AutofillClientIOS,
                                public infobars::InfoBarManager::Observer,
                                public web::WebStateObserver {
 public:
  ChromeAutofillClientIOS(
      ProfileIOS* profile,
      web::WebState* web_state,
      infobars::InfoBarManager* infobar_manager,
      id<AutofillClientIOSBridge, AutofillDriverIOSBridge> bridge);

  ChromeAutofillClientIOS(const ChromeAutofillClientIOS&) = delete;
  ChromeAutofillClientIOS& operator=(const ChromeAutofillClientIOS&) = delete;

  ~ChromeAutofillClientIOS() override;

  // Sets a weak reference to the view controller used to present UI.
  void SetBaseViewController(UIViewController* base_view_controller);
  UIViewController* base_view_controller() { return base_view_controller_; }

  // Sets the Autofill commands handler, dismissing any pending or active
  // attribution verification session on the previous handler.
  void set_commands_handler(id<AutofillCommands> commands_handler);
  id<AutofillCommands> commands_handler() const { return commands_handler_; }

  void set_form_input_accessory_commands_handler(
      id<FormInputAccessoryCommands> form_input_accessory_commands_handler) {
    form_input_accessory_commands_handler_ =
        form_input_accessory_commands_handler;
  }
  id<FormInputAccessoryCommands> form_input_accessory_commands_handler() const {
    return form_input_accessory_commands_handler_;
  }

  // Returns the suggestion controller managing the Autofill suggestions UI
  // lifecycle.
  AutofillSuggestionControllerIOS& suggestion_controller() {
    return suggestion_controller_;
  }
  const AutofillSuggestionControllerIOS& suggestion_controller() const {
    return suggestion_controller_;
  }

  // AutofillClient:
  base::WeakPtr<AutofillClient> GetWeakPtr() override;
  const base::i18n::LanguageTag& GetAppLocale() const override;
  version_info::Channel GetChannel() const override;
  bool IsOffTheRecord() const override;
  scoped_refptr<network::SharedURLLoaderFactory> GetURLLoaderFactory() override;
  AutofillCrowdsourcingManager& GetCrowdsourcingManager() override;
  VotesUploader& GetVotesUploader() override;
  PersonalDataManager& GetPersonalDataManager() override;
  ValuablesDataManager* GetValuablesDataManager() override;
  EntityDataManager* GetEntityDataManager() override;
  PersonalContextEntityMetadataManager*
  GetPersonalContextEntityMetadataManager() override;
  WalletPassAccessManager* GetWalletPassAccessManager() override;
  FieldClassificationModelHandler* GetAutofillFieldClassificationModelHandler()
      override;
  FieldClassificationModelHandler*
  GetPasswordManagerFieldClassificationModelHandler() override;
  SingleFieldFillRouter& GetSingleFieldFillRouter() override;
  personal_context::PersonalContextFirstRunService*
  GetPersonalContextFirstRunService() override;
  PersonalContextNoticeTracker* GetPersonalContextNoticeTracker() override;
  AutocompleteHistoryManager* GetAutocompleteHistoryManager() override;
  void GetAiPageContent(GetAiPageContentCallback callback) override;
  AutofillAiManager* GetAutofillAiManager() override;
  AutofillAiPersonalContextAccessManager*
  GetAutofillAiPersonalContextAccessManager() override;
  AutofillAiModelCache* GetAutofillAiModelCache() override;
  AutofillAiModelExecutor* GetAutofillAiModelExecutor() override;
  consent_auditor::ConsentAuditor* GetConsentAuditor() final;
  optimization_guide::RemoteModelExecutor* GetRemoteModelExecutor() override;
  personal_context::PersonalContextEligibilityState
  GetPersonalContextEligibilityState() const override;
  personal_context::PersonalContextEligibilityService*
  GetPersonalContextEligibilityService() const override;
  PrefService* GetPrefs() override;
  const PrefService* GetPrefs() const override;
  syncer::SyncService* GetSyncService() override;
  signin::IdentityManager* GetIdentityManager() override;
  const signin::IdentityManager* GetIdentityManager() const override;
  metrics::ProfileMetricsService* GetProfileMetricsService() override;
  affiliations::AffiliationService* GetAffiliationService() override;
  const GoogleGroupsManager* GetGoogleGroupsManager() const override;
  FormDataImporter* GetFormDataImporter() override;
  payments::IOSChromePaymentsAutofillClient* GetPaymentsAutofillClient()
      override;
  strike_database::StrikeDatabase* GetStrikeDatabase() final;
  ukm::UkmRecorder* GetUkmRecorder() override;
  AddressNormalizer* GetAddressNormalizer() override;
  const GURL& GetLastCommittedPrimaryMainFrameURL() const override;
  security_state::SecurityLevel GetSecurityLevelForUmaHistograms() override;
  const translate::LanguageState* GetLanguageState() override;
  translate::TranslateDriver* GetTranslateDriver() override;
  GeoIpCountryCode GetVariationConfigCountryCode() const override;
  const subscription_eligibility::SubscriptionEligibilityService*
  GetSubscriptionEligibilityService() const override;
  void ShowAutofillSettings(SuggestionType suggestion_type) override;
  void ConfirmSaveAddressProfile(
      const AutofillProfile& profile,
      const AutofillProfile* original_profile,
      AutofillClient::SaveAddressBubbleType save_address_bubble_type,
      AddressProfileSavePromptCallback callback) override;
  void UpdateAutofillDataListValues(
      const LocalFrameToken& frame_token,
      base::span<const SelectOption> datalist) override;
  std::optional<SuggestionUiSessionId>
  GetSessionIdForCurrentAutofillSuggestions() const override;
  base::span<const Suggestion> GetAutofillSuggestions() const override;
  SuggestionUiSessionId ShowAutofillSuggestions(
      const PopupOpenArgs& open_args,
      base::WeakPtr<AutofillSuggestionDelegate> delegate) override;
  void UpdateAutofillSuggestions(
      const std::vector<Suggestion>& suggestions,
      FillingProduct main_filling_product,
      AutofillSuggestionTriggerSource trigger_source,
      AutofillSuggestionsIgnoreFocusLoss ignore_focus_loss) override;
  void HideSuggestions(SuggestionHidingReason reason,
                       std::optional<FillingProduct> product) override;
  bool IsAutofillEnabled() const override;
  bool IsAutofillProfileEnabled() const override;
  bool IsAutofillTypeBlockedByPolicy(
      const GURL& url,
      AutofillPolicyDataCategory category) const override;
  bool IsWalletPublicPassStorageEnabled() const override;
  bool IsAutocompleteEnabled() const override;
  bool IsPasswordManagerEnabled() const override;
  bool UsesPlatformAutofill() const override;
  bool IsContextSecure() const override;
  LogManager* GetCurrentLogManager() override;
  autofill_metrics::FormInteractionsUkmLogger& GetFormInteractionsUkmLogger()
      override;
  const AutofillAblationStudy& GetAblationStudy() const override;
  bool IsLastQueriedField(FieldGlobalId field_id) override;
  bool IsTabInActorMode() const override;
  bool ShouldFormatForLargeKeyboardAccessory() const override;
  // Returns a pointer to a DeviceAuthenticator. Might be nullptr if the given
  // platform is not supported.
  std::unique_ptr<device_reauth::DeviceAuthenticator> GetDeviceAuthenticator(
      std::string histogram) const override;
  std::unique_ptr<device_reauth::DeviceAuthAvailabilityChecker>
  GetDeviceAuthAvailabilityChecker() const override;
  PasswordFormClassification ClassifyAsPasswordForm(
      AutofillManager& manager,
      FormGlobalId form_id,
      FieldGlobalId field_id) const override;
  void ShowEntityImportBubble(
      EntityInstance new_entity,
      std::optional<EntityInstance> old_entity,
      bool save_is_synchronous,
      LegalMessageLines public_passes_notice,
      EntityImportPromptResultCallback prompt_result_callback) override;
  void CloseEntityImportBubble() override;
  void ShowAutofillAiLocalSaveNotification() override;
  void ShowAutofillAiSaveToWalletFailureNotification() override;
  void ShowAutofillAiFetchEntityFailureNotification() override;
  void ShowAutofillAiPreFetchFailureNotification() override;
  void ShowAutofillAiPrivateInferenceNotice() override;
  void ShowAutofillAiAttributionVerification(
      const EntityInstance& entity,
      const GURL& source_url,
      const gfx::RectF& field_bounds,
      AutofillAiVerificationDecisionCallback decision_cb) override;

  // web::WebStateObserver:
  void DidFinishNavigation(web::WebState* web_state,
                           web::NavigationContext* navigation_context) override;
  void WebStateDestroyed(web::WebState* web_state) override;

  // Searches infobars managed by the infobar_manager_ for infobar of the type
  // AutofillSaveCardInfoBarDelegateIOS and returns it if found else returns a
  // nullptr.
  virtual AutofillSaveCardInfoBarDelegateIOS*
  GetAutofillSaveCardInfoBarDelegateIOS();

  // Removes the save card infobar if it exists.
  virtual void RemoveAutofillSaveCardInfoBar();

  void ConsiderAsSecureForTesting() { consider_as_secure_for_testing_ = true; }

 private:
  // infobars::InfoBarManager::Observer:
  void OnManagerWillBeDestroyed(infobars::InfoBarManager* manager) override;

  // Returns the account email of the signed-in user, or nullopt if there is no
  // signed-in user.
  std::optional<std::u16string> GetUserEmail();

  // Searches for Autofill AI save entity infobar and returns its delegate.
  AutofillAiSaveEntityInfoBarDelegateIOS*
  GetAutofillAiSaveEntityInfoBarDelegateIOS();

  // Returns an `IOSDeviceAuthAvailabilityChecker` for the profile.
  std::unique_ptr<IOSDeviceAuthAvailabilityChecker>
  GetIOSDeviceAuthAvailabilityChecker() const;

  // Returns an `IOSDeviceAuthenticator` for the profile.
  std::unique_ptr<IOSDeviceAuthenticator> GetIOSDeviceAuthenticator(
      std::string histogram) const;

  // Shows the detailed save/update UI for Autofill AI entities.
  void ShowAutofillAiSaveUpdateUI();

  // Presents the pending Ambient Autofill verification request if preconditions
  // still hold; otherwise resolves its callback as dismissed. No-op when no
  // request is pending.
  void PresentPendingAttributionVerification();

  // Cancels any posted-but-not-yet-presented verification request, resolving
  // its callback as dismissed.
  void CancelPendingAttributionVerification();

  // Returns true when the WebState is visible and a commands handler is
  // attached.
  bool CanPresentAttributionVerification() const;

  // Cancels any pending verification request and dismisses any active
  // verification UI initiated by this client.
  void DismissAttributionVerification();

  // Cancels any pending verification request and dismisses any active
  // verification UI on `handler`.
  void DismissAttributionVerificationOnHandler(id<AutofillCommands> handler);

  // Clears `attribution_verification_active_` when the active verification
  // callback is invoked or dropped.
  void ResetAttributionVerificationActive();

  // Invoked when the actor control state for the associated WebState changes.
  void OnActorTaskStateChange(actor::ActorControlState previous_state,
                              actor::ActorControlState new_state);

  raw_ptr<PrefService> pref_service_;
  raw_ptr<syncer::SyncService> sync_service_;
  std::unique_ptr<AutofillCrowdsourcingManager> crowdsourcing_manager_;
  VotesUploader votes_uploader_{this};
  raw_ptr<PersonalDataManager> personal_data_manager_;
  raw_ptr<AutocompleteHistoryManager> autocomplete_history_manager_;
  raw_ptr<ProfileIOS> profile_;
  __weak id<AutofillClientIOSBridge> bridge_;
  raw_ptr<signin::IdentityManager> identity_manager_;
  std::unique_ptr<FormDataImporter> form_data_importer_;
  scoped_refptr<AutofillWebDataService> autofill_web_data_service_;
  // Manager for infobars in the associated `WebState`; cleared in
  // `OnManagerWillBeDestroyed()` when `InfoBarManagerImpl` self-deletes.
  raw_ptr<infobars::InfoBarManager> infobar_manager_;
  // Observation used to clear `infobar_manager_` on destruction.
  base::ScopedObservation<infobars::InfoBarManager,
                          infobars::InfoBarManager::Observer>
      infobar_manager_observation_{this};
  const raw_ptr<LogRouter> log_router_;
  std::unique_ptr<LogManager> log_manager_;
  autofill_metrics::FormInteractionsUkmLogger form_interactions_ukm_logger_{
      this};
  const AutofillAblationStudy ablation_study_;
  std::unique_ptr<AutofillAiManager> autofill_ai_manager_;
  PageContextWrapper* page_context_wrapper_;

  // Order matters for this initialization. This initialization must happen
  // after all of the members passed into the constructor of
  // `payments_autofill_client_` are initialized, other than `this`.
  payments::IOSChromePaymentsAutofillClient payments_autofill_client_{
      this, web_state(), infobar_manager_, pref_service_};
  SingleFieldFillRouter single_field_fill_router_{
      autocomplete_history_manager_, payments_autofill_client_.GetIbanManager(),
      payments_autofill_client_.GetMerchantPromoCodeManager()};

  // Per-tab tracker recording Personal Context notice impressions in
  // `pref_service_`.
  PersonalContextNoticeTracker personal_context_notice_tracker_{pref_service_};

  // A weak reference to the view controller used to present UI.
  __weak UIViewController* base_view_controller_;

  __weak id<AutofillCommands> commands_handler_;

  __weak id<FormInputAccessoryCommands> form_input_accessory_commands_handler_;

  // Controller managing the Autofill suggestions UI lifecycle and tapjacking
  // protection when the BAM suggestion flow is enabled.
  AutofillSuggestionControllerIOS suggestion_controller_;

  // Holds a weak reference to the delegate driving the active suggestions
  // popup.
  base::WeakPtr<AutofillSuggestionDelegate> active_suggestion_delegate_;

  // Generates the IDs of suggestion UI sessions. The IDs only need to be
  // unique within this client, as they are only compared against
  // `current_session_id_`.
  SuggestionUiSessionId::Generator session_id_generator_;

  // Session ID and suggestions currently displayed.
  std::optional<SuggestionUiSessionId> current_session_id_;
  std::vector<Suggestion> current_suggestions_;

  // The form and field the active popup was opened for. Retained because
  // suggestion updates don't carry `PopupOpenArgs`, yet the bridge needs
  // these IDs to route suggestion acceptance back to the triggering field.
  FormGlobalId current_form_id_;
  FieldGlobalId current_field_id_;

  // If this is true, we consider the form to be secure.
  // Only use this for testing purposes!
  bool consider_as_secure_for_testing_ = false;

  // Subscription that tracks changes in the tab's actor control state.
  base::CallbackListSubscription actor_control_state_subscription_;

  // Observation of the associated `web::WebState` used to dismiss Ambient
  // Autofill verification UI on committed cross-document navigations or tab
  // destruction.
  base::ScopedObservation<web::WebState, web::WebStateObserver>
      web_state_observation_{this};

  // Pending Ambient Autofill verification params deferred to the next task on
  // the UI sequence to unwind the synchronous autofill suggestion-acceptance
  // call stack before dispatching a modal presentation command.
  std::unique_ptr<AmbientAutofillVerificationParams>
      pending_attribution_verification_params_;

  // Whether an Ambient Autofill verification UI initiated by this client is
  // currently active.
  bool attribution_verification_active_ = false;

  // Weak pointer factory invalidated whenever an Ambient Autofill verification
  // session is cancelled, dismissed, or replaced, turning stale deferred
  // presentation tasks and stale cleanup callbacks into no-ops.
  base::WeakPtrFactory<ChromeAutofillClientIOS>
      attribution_verification_weak_factory_{this};

  base::WeakPtrFactory<ChromeAutofillClientIOS> weak_ptr_factory_{this};
};

}  // namespace autofill

#endif  // IOS_CHROME_BROWSER_AUTOFILL_UI_BUNDLED_CHROME_AUTOFILL_CLIENT_IOS_H_
