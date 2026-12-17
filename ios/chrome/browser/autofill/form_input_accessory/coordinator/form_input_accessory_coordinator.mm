// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/autofill/form_input_accessory/coordinator/form_input_accessory_coordinator.h"

#import <ranges>
#import <string>
#import <variant>
#import <vector>

#import "base/apple/foundation_util.h"
#import "base/debug/dump_without_crashing.h"
#import "base/feature_list.h"
#import "base/functional/bind.h"
#import "base/ios/ios_util.h"
#import "base/memory/weak_ptr.h"
#import "base/metrics/histogram_functions.h"
#import "base/metrics/histogram_macros.h"
#import "base/metrics/user_metrics.h"
#import "base/metrics/user_metrics_action.h"
#import "base/not_fatal_until.h"
#import "base/strings/sys_string_conversions.h"
#import "base/strings/utf_string_conversions.h"
#import "base/task/sequenced_task_runner.h"
#import "base/time/time.h"
#import "components/autofill/core/browser/data_manager/autofill_ai/personal_context_entity_metadata_manager.h"
#import "components/autofill/core/browser/data_manager/personal_data_manager.h"
#import "components/autofill/core/browser/data_model/autofill_ai/entity_instance.h"
#import "components/autofill/core/browser/integrators/autofill_ai/metrics/personal_context_metrics.h"
#import "components/autofill/core/browser/payments/payments_service_url.h"
#import "components/autofill/core/common/autofill_features.h"
#import "components/autofill/ios/browser/form_suggestion.h"
#import "components/autofill/ios/form_util/form_activity_params.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "components/keyed_service/core/service_access_type.h"
#import "components/password_manager/core/browser/manage_passwords_referrer.h"
#import "components/password_manager/core/browser/password_ui_utils.h"
#import "components/password_manager/core/browser/ui/credential_ui_entry.h"
#import "components/password_manager/core/common/password_manager_features.h"
#import "components/password_manager/ios/password_generation_provider.h"
#import "components/strings/grit/components_strings.h"
#import "ios/chrome/browser/autofill/autofill_ai/ui/autofill_ai_source_item.h"
#import "ios/chrome/browser/autofill/autofill_ai/ui/autofill_ai_sources_util.h"
#import "ios/chrome/browser/autofill/autofill_ai/ui/autofill_ai_sources_view_controller.h"
#import "ios/chrome/browser/autofill/branding/coordinator/branding_coordinator.h"
#import "ios/chrome/browser/autofill/form_input_accessory/coordinator/form_input_accessory_mediator.h"
#import "ios/chrome/browser/autofill/form_input_accessory/coordinator/form_input_accessory_mediator_handler.h"
#import "ios/chrome/browser/autofill/form_input_accessory/public/autofill_suggestion_context_menu_handler.h"
#import "ios/chrome/browser/autofill/form_input_accessory/ui/form_input_accessory_view_controller.h"
#import "ios/chrome/browser/autofill/form_input_accessory/ui/form_input_accessory_view_controller_delegate.h"
#import "ios/chrome/browser/autofill/manual_fill/coordinator/address_coordinator.h"
#import "ios/chrome/browser/autofill/manual_fill/coordinator/card_coordinator.h"
#import "ios/chrome/browser/autofill/manual_fill/coordinator/expanded_manual_fill_coordinator.h"
#import "ios/chrome/browser/autofill/manual_fill/coordinator/manual_fill_all_password_coordinator.h"
#import "ios/chrome/browser/autofill/manual_fill/coordinator/manual_fill_all_password_coordinator_delegate.h"
#import "ios/chrome/browser/autofill/manual_fill/coordinator/manual_fill_password_coordinator.h"
#import "ios/chrome/browser/autofill/manual_fill/model/manual_fill_injection_handler.h"
#import "ios/chrome/browser/autofill/manual_fill/public/manual_fill_constants.h"
#import "ios/chrome/browser/autofill/manual_fill/ui/fallback_view_controller.h"
#import "ios/chrome/browser/autofill/model/autofill_ai_util.h"
#import "ios/chrome/browser/autofill/model/autofill_tab_helper.h"
#import "ios/chrome/browser/autofill/model/bottom_sheet/autofill_bottom_sheet_tab_helper.h"
#import "ios/chrome/browser/autofill/model/features.h"
#import "ios/chrome/browser/autofill/model/ios_autofill_entity_data_manager_factory.h"
#import "ios/chrome/browser/autofill/model/ios_autofill_personal_context_entity_metadata_manager_factory.h"
#import "ios/chrome/browser/autofill/model/personal_data_manager_factory.h"
#import "ios/chrome/browser/autofill/ui_bundled/util/autofill_credit_card_util.h"
#import "ios/chrome/browser/bubble/ui_bundled/bubble_constants.h"
#import "ios/chrome/browser/bubble/ui_bundled/bubble_view_controller_presenter.h"
#import "ios/chrome/browser/device_reauth/model/reauthentication_service.h"
#import "ios/chrome/browser/device_reauth/model/reauthentication_service_factory.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/passwords/model/ios_chrome_account_password_store_factory.h"
#import "ios/chrome/browser/passwords/model/ios_chrome_password_check_manager.h"
#import "ios/chrome/browser/passwords/model/ios_chrome_password_check_manager_factory.h"
#import "ios/chrome/browser/passwords/model/ios_chrome_profile_password_store_factory.h"
#import "ios/chrome/browser/passwords/model/password_tab_helper.h"
#import "ios/chrome/browser/shared/coordinator/alert/alert_coordinator.h"
#import "ios/chrome/browser/shared/coordinator/layout_guide/layout_guide_util.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/url/chrome_url_constants.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/autofill_commands.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/form_input_accessory_commands.h"
#import "ios/chrome/browser/shared/public/commands/open_new_tab_command.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/security_alert_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/public/snackbar/snackbar_message.h"
#import "ios/chrome/browser/shared/public/snackbar/snackbar_message_action.h"
#import "ios/chrome/browser/shared/ui/util/layout_guide_names.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/shared/ui/util/util_swift.h"
#import "ios/chrome/common/ui/reauthentication/reauthentication_protocol.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/web/public/web_state.h"
#import "ui/base/l10n/l10n_util_mac.h"
#import "url/gurl.h"
#import "url/origin.h"

namespace {
// Delay between the time the view is shown, and the time the suggestion label
// is highlighted.
constexpr base::TimeDelta kAutofillSuggestionHighlightDelay = base::Seconds(1);

// Delay between the time the suggestion label is highlighted, and the time the
// autofill suggestion tip is shown.
constexpr base::TimeDelta kAutofillSuggestionTipDelay = base::Seconds(0.5);

// Additional vertical offset for the IPH, so that it doesn't appear below the
// Autofill strip at the top of the keyboard.
const CGFloat kIPHVerticalOffset = -5;

// Return the feature corresponding to the `feature_for_iph` enum.
const base::Feature* FetchIPHFeatureFromEnum(
    SuggestionFeatureForIPH feature_for_iph) {
  switch (feature_for_iph) {
    case SuggestionFeatureForIPH::kAutofillExternalAccountProfile:
      return &feature_engagement::
          kIPHAutofillExternalAccountProfileSuggestionFeature;
    case SuggestionFeatureForIPH::kHomeAndWorkAddressSuggestion:
      return &feature_engagement::kIPHAutofillHomeWorkProfileSuggestionFeature;
    case SuggestionFeatureForIPH::kAccountNameEmailSuggestion:
      return &feature_engagement::kIPHAutofillAccountNameEmailSuggestionFeature;
    case SuggestionFeatureForIPH::kAutofillAmbientAutofillSpiiDisclaimer:
      return &feature_engagement::kIPH_AutofillAmbientAutofillSpiiDisclaimer;
    case SuggestionFeatureForIPH::kUnknown:
      NOTREACHED();
  }
}

// Returns the AutofillSettingsPage corresponding to the given suggestion.
AutofillSettingsPage SuggestionToAutofillSettingsPage(
    FormSuggestion* suggestion,
    ProfileIOS* profile) {
  switch (suggestion.type) {
    case autofill::SuggestionType::kPasswordEntry:
    case autofill::SuggestionType::kBackupPasswordEntry:
      return AutofillSettingsPage::kPasswordManager;
    case autofill::SuggestionType::kCreditCardEntry:
    case autofill::SuggestionType::kVirtualCreditCardEntry:
      return AutofillSettingsPage::kCreditCards;
    case autofill::SuggestionType::kAddressEntry:
      return AutofillSettingsPage::kAddresses;
    case autofill::SuggestionType::kFillAutofillAi: {
      CHECK(profile);
      base::optional_ref<const autofill::EntityInstance> entity =
          autofill::GetEntityInstance(profile, suggestion.payload);
      CHECK(entity.has_value());
      return AutofillSettingsPageForEntityTypeName(entity->type().name());
    }
    default:
      NOTREACHED();
  }
}

// Returns the PersonalContextEntityMetadataManager for `profile`, or nullptr if
// unavailable.
autofill::PersonalContextEntityMetadataManager*
GetPersonalContextEntityMetadataManager(ProfileIOS* profile) {
  return profile ? IOSAutofillPersonalContextEntityMetadataManagerFactory::
                       GetForProfile(profile)
                 : nullptr;
}

// Unsuppresses `entity_id` for `profile`.
void UndoInSessionSuppressedEntity(
    base::WeakPtr<ProfileIOS> profile,
    const autofill::EntityInstance::EntityId& entity_id) {
  autofill::PersonalContextEntityMetadataManager* entityMetadataManager =
      GetPersonalContextEntityMetadataManager(profile.get());
  if (entityMetadataManager) {
    entityMetadataManager->UndoInSessionSuppressedEntity(entity_id);
  }
}

}  // namespace

@interface FormInputAccessoryCoordinator () <
    AddressCoordinatorDelegate,
    AutofillAiSourcesViewControllerDelegate,
    AutofillSuggestionContextMenuHandler,
    CardCoordinatorDelegate,
    ExpandedManualFillCoordinatorDelegate,
    FormInputAccessoryCommands,
    FormInputAccessoryMediatorHandler,
    FormInputAccessoryViewControllerDelegate,
    ManualFillAllPasswordCoordinatorDelegate,
    PasswordCoordinatorDelegate,
    SecurityAlertCommands,
    UIAdaptivePresentationControllerDelegate>

// The object in charge of interacting with the web view. Used to fill the data
// in the forms.
@property(nonatomic, strong) ManualFillInjectionHandler* injectionHandler;

// Active Form Input View Controller.
@property(nonatomic, strong) UIViewController* formInputViewController;

// Bubble view controller presenter for autofill suggestion tip.
@property(nonatomic, strong) BubbleViewControllerPresenter* bubblePresenter;

// UI tap recognizer used to dismiss bubble presenter.
@property(nonatomic, strong)
    UITapGestureRecognizer* formInputAccessoryTapRecognizer;

@end

@implementation FormInputAccessoryCoordinator {
  // Coordinator in charge of the presenting password autofill options as a
  // modal.
  ManualFillAllPasswordCoordinator* _allPasswordCoordinator;

  BrandingCoordinator* _brandingCoordinator;

  // The Mediator for the input accessory view controller.
  FormInputAccessoryMediator* _formInputAccessoryMediator;

  // The View Controller for the input accessory view.
  FormInputAccessoryViewController* _formInputAccessoryViewController;

  // Modal alert.
  AlertCoordinator* _alertCoordinator;

  // Expanded manual fill coordinators, most recently started last. There can
  // be more than one while a dismissed popover finishes animating out.
  NSMutableArray<ExpandedManualFillCoordinator*>*
      _expandedManualFillCoordinators;

  // The navigation controller presenting the Autofill AI sources bottom sheet.
  UINavigationController* _sourcesNavigationController;
}

- (instancetype)initWithBaseViewController:(UIViewController*)viewController
                                   browser:(Browser*)browser {
  self = [super initWithBaseViewController:viewController browser:browser];
  if (self) {
    _expandedManualFillCoordinators = [NSMutableArray array];
    CommandDispatcher* dispatcher = browser->GetCommandDispatcher();
    [dispatcher startDispatchingToTarget:self
                             forProtocol:@protocol(SecurityAlertCommands)];
    [dispatcher startDispatchingToTarget:self
                             forProtocol:@protocol(FormInputAccessoryCommands)];

    _brandingCoordinator =
        [[BrandingCoordinator alloc] initWithBaseViewController:viewController
                                                        browser:browser];
  }
  return self;
}

- (void)start {
  CHECK(self.profile);
  [_brandingCoordinator start];
  _formInputAccessoryViewController = [[FormInputAccessoryViewController alloc]
      initWithFormInputAccessoryViewControllerDelegate:self];
  _formInputAccessoryViewController.isContextMenuEnabled =
      autofill::IsAmbientAutofillEnabled(self.profile);
  _formInputAccessoryViewController.brandingViewController =
      _brandingCoordinator.viewController;

  LayoutGuideCenter* layoutGuideCenter =
      LayoutGuideCenterForBrowser(self.browser);
  _formInputAccessoryViewController.layoutGuideCenter = layoutGuideCenter;

  auto profilePasswordStore =
      IOSChromeProfilePasswordStoreFactory::GetForProfile(
          self.profile, ServiceAccessType::EXPLICIT_ACCESS);
  auto accountPasswordStore =
      IOSChromeAccountPasswordStoreFactory::GetForProfile(
          self.profile, ServiceAccessType::EXPLICIT_ACCESS);
  id<ReauthenticationProtocol> reauthenticationModule =
      ReauthenticationServiceFactory::GetForProfile(self.profile)
          ->GetReauthModule();

  autofill::PersonalDataManager* personalDataManager =
      autofill::PersonalDataManagerFactory::GetForProfile(self.profile);

  __weak id<SecurityAlertCommands> securityAlertHandler = HandlerForProtocol(
      self.browser->GetCommandDispatcher(), SecurityAlertCommands);

  auto autofillProviderGetter = base::BindRepeating(
      [](web::WebState* webState) -> id<FormSuggestionProvider> {
        if (auto* tabHelper = AutofillTabHelper::FromWebState(webState);
            tabHelper) {
          return AutofillTabHelper::FromWebState(webState)
              ->GetSuggestionProvider();
        }
        return nil;
      });

  // Construct `_injectionHandler` before `_formInputAccessoryMediator` so it
  // registers as a `FormActivityObserver` first and updates its focused frame
  // before the accessory mediator reacts to focus changes.
  _injectionHandler = [[ManualFillInjectionHandler alloc]
        initWithWebStateList:self.browser->GetWebStateList()
        securityAlertHandler:securityAlertHandler
      reauthenticationModule:reauthenticationModule
        formSuggestionClient:nil
      autofillProviderGetter:autofillProviderGetter];

  _formInputAccessoryMediator = [[FormInputAccessoryMediator alloc]
            initWithConsumer:_formInputAccessoryViewController
                     handler:self
                webStateList:self.browser->GetWebStateList()
         personalDataManager:personalDataManager
        profilePasswordStore:profilePasswordStore
        accountPasswordStore:accountPasswordStore
        securityAlertHandler:securityAlertHandler
      reauthenticationModule:reauthenticationModule
           engagementTracker:feature_engagement::TrackerFactory::GetForProfile(
                                 self.profile)];
  _formInputAccessoryViewController.formSuggestionClient =
      _formInputAccessoryMediator;
  _formInputAccessoryViewController.mutator = _formInputAccessoryMediator;
  _formInputAccessoryViewController.contextMenuHandler = self;
  _injectionHandler.formSuggestionClient = _formInputAccessoryMediator;
}

- (void)stop {
  [self clearPresentedState];

  // Avoid cleaning up the views after the scene has been disconnected. This
  // seems to cause watchdog kills. See crbug.com/40918951.
  if (SceneState* sceneState = self.browser->GetSceneState();
      sceneState.activationLevel > SceneActivationLevelDisconnected) {
    [self.formInputAccessoryTapRecognizer.view
        removeGestureRecognizer:self.formInputAccessoryTapRecognizer];
    [_formInputAccessoryMediator reloadFirstResponderInputViews];
  }

  _formInputAccessoryViewController = nil;
  _formInputViewController = nil;

  [_formInputAccessoryMediator disconnect];
  _formInputAccessoryMediator = nil;

  [_brandingCoordinator stop];
  _brandingCoordinator = nil;
}

- (void)reset {
  [self stopChildren];
  [self dismissSourcesSheetAnimated:NO];
  [self resetInputViews];
  [_formInputAccessoryMediator reloadFirstResponderInputViews];
}

- (void)resetLoadingStates {
  [_formInputAccessoryViewController resetLoadingStates];
  [_formInputAccessoryMediator resetSuggestions];
}

#pragma mark - Presenting Children

- (void)clearPresentedState {
  [self stopChildren];

  [self stopManualFillAllPasswordCoordinator];

  [self dismissSourcesSheetAnimated:NO];
}

- (void)stopChildren {
  _formInputAccessoryMediator.formInputInteractionDelegate = nil;
  for (ExpandedManualFillCoordinator* coordinator in
           _expandedManualFillCoordinators) {
    [coordinator stop];
  }
  [_expandedManualFillCoordinators removeAllObjects];
  [self dismissAlertCoordinator];
}

// Starts the expanded manual fill coordinator and displays its view controller.
- (void)startManualFillFromButton:(UIButton*)button
                      forDataType:(manual_fill::ManualFillDataType)dataType
         invokedOnObfuscatedField:(BOOL)invokedOnObfuscatedField {
  manual_fill::ManualFillDataType focusedFieldDataType = [ManualFillUtil
      manualFillDataTypeFromFillingProduct:
          [_formInputAccessoryMediator currentProviderMainFillingProduct]];
  ExpandedManualFillCoordinator* expandedManualFillCoordinator =
      [[ExpandedManualFillCoordinator alloc]
          initWithBaseViewController:self.baseViewController
                             browser:self.browser
                         forDataType:dataType
                focusedFieldDataType:focusedFieldDataType];

  expandedManualFillCoordinator.injectionHandler = self.injectionHandler;
  expandedManualFillCoordinator.invokedOnObfuscatedField =
      invokedOnObfuscatedField;
  expandedManualFillCoordinator.delegate = self;
  _formInputAccessoryMediator.formInputInteractionDelegate =
      expandedManualFillCoordinator;
  [expandedManualFillCoordinator start];

  if ([ManualFillUtil shouldUsePopover:_formInputAccessoryViewController]) {
    [expandedManualFillCoordinator presentFromButton:button];
  } else {
    self.formInputViewController = expandedManualFillCoordinator.viewController;
    [_formInputAccessoryMediator reloadFirstResponderInputViews];
  }

  [_expandedManualFillCoordinators addObject:expandedManualFillCoordinator];
}

#pragma mark - FormInputAccessoryMediatorHandler

- (void)resetFormInputView {
  [self reset];
}

- (void)dismissPopover {
  if ([ManualFillUtil shouldUsePopover:_formInputAccessoryViewController]) {
    // Close the popover view.
    [self stopChildren];
  }
}

- (void)notifyAutofillSuggestionWithIPHSelectedFor:
    (SuggestionFeatureForIPH)featureForIPH {
  // The engagement tracker can change during testing (in feature engagement app
  // interface), therefore we retrive it here instead of storing it in the
  // mediator.
  feature_engagement::Tracker* tracker = self.featureEngagementTracker;
  if (tracker) {
    switch (featureForIPH) {
      case SuggestionFeatureForIPH::kAutofillExternalAccountProfile:
        tracker->NotifyEvent(
            "autofill_external_account_profile_suggestion_accepted");
        break;
      case SuggestionFeatureForIPH::kHomeAndWorkAddressSuggestion:
        tracker->NotifyEvent(
            "home_work_address_create_suggestion_feature_used");
        break;
      case SuggestionFeatureForIPH::kAccountNameEmailSuggestion:
        tracker->NotifyEvent(
            "account_name_email_create_suggestion_feature_used");
        break;
      case SuggestionFeatureForIPH::kAutofillAmbientAutofillSpiiDisclaimer:
        tracker->NotifyEvent("autofill_ai_spii_disclaimer_used");
        break;
      case SuggestionFeatureForIPH::kUnknown:
        NOTREACHED();
    }
  }
}

- (void)showAutofillSuggestionIPHIfNeededFor:
    (SuggestionFeatureForIPH)featureForIPH {
  if (self.bubblePresenter) {
    // Already showing a bubble.
    return;
  }

  __weak __typeof(self) weakSelf = self;
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, base::BindOnce(^{
        [weakSelf tryPresentingBubbleFor:featureForIPH];
      }),
      kAutofillSuggestionHighlightDelay);
}

- (void)openPasswordDetailsInEditMode:
    (const password_manager::CredentialUIEntry&)credential {
  [self reset];

  password_manager::CredentialUIEntry resolvedCredential = credential;
  if (resolvedCredential.stored_in.empty()) {
    ProfileIOS* profile = self.profile;
    if (profile) {
      scoped_refptr<IOSChromePasswordCheckManager> checkManager =
          IOSChromePasswordCheckManagerFactory::GetForProfile(profile);
      if (checkManager && checkManager->GetSavedPasswordsPresenter()) {
        std::vector<password_manager::CredentialUIEntry> saved_credentials =
            checkManager->GetSavedPasswordsPresenter()->GetSavedCredentials();
        auto it = std::ranges::find_if(
            saved_credentials,
            [&resolvedCredential](const auto& saved_credential) {
              return saved_credential.username == resolvedCredential.username &&
                     saved_credential.GetFirstSignonRealm() ==
                         resolvedCredential.GetFirstSignonRealm();
            });
        if (it != saved_credentials.end()) {
          resolvedCredential = *it;
        }
      }
    }
  }

  [self dispatchCommandToEditPassword:resolvedCredential];
}

- (void)openCreditCardDetails:(const autofill::CreditCard&)card
                   inEditMode:(BOOL)editMode {
  [self reset];

  // Check if the card should be edited from the Payments web page.
  if (editMode &&
      [AutofillCreditCardUtil shouldEditCardFromPaymentsWebPage:card]) {
    GURL paymentsURL =
        autofill::payments::GetManageInstrumentUrl(card.instrument_id());
    OpenNewTabCommand* command =
        [OpenNewTabCommand commandWithURLFromChrome:paymentsURL];
    id<SceneCommands> sceneHandler =
        HandlerForProtocol(self.browser->GetCommandDispatcher(), SceneCommands);
    [sceneHandler openURLInNewTab:command];

    return;
  }

  CommandDispatcher* dispatcher = self.browser->GetCommandDispatcher();
  id<SettingsCommands> settingsHandler =
      HandlerForProtocol(dispatcher, SettingsCommands);
  [settingsHandler showCreditCardDetails:card inEditMode:editMode];
}

- (void)openAddressDetailsInEditModeForSuggestion:
    (const autofill::AutofillProfile&)address {
  [self openAddressDetailsInEditMode:address offerMigrateToAccount:NO];
}

#pragma mark - FormInputAccessoryViewControllerDelegate

- (void)formInputAccessoryViewController:
            (FormInputAccessoryViewController*)formInputAccessoryViewController
                didPressManualFillButton:(UIButton*)manualFillButton
                             forDataType:
                                 (manual_fill::ManualFillDataType)dataType {
  [self.injectionHandler recordFocusedFrame];
  BOOL invokedOnObfuscatedField =
      [_formInputAccessoryMediator lastFocusedFieldWasObfuscated];

  if (![ManualFillUtil shouldUsePopover:formInputAccessoryViewController]) {
    [self stopChildren];
  }

  [self startManualFillFromButton:manualFillButton
                      forDataType:dataType
         invokedOnObfuscatedField:invokedOnObfuscatedField];
  [self updateKeyboardAccessoryForManualFilling];
}

- (void)formInputAccessoryViewController:
            (FormInputAccessoryViewController*)formInputAccessoryViewController
            didTapFormInputAccessoryView:(UIView*)formInputAccessoryView {
  [self dismissBubble];
}

- (void)formInputAccessoryViewControllerReset:
    (FormInputAccessoryViewController*)formInputAccessoryViewController {
  CHECK_EQ(_formInputAccessoryViewController, formInputAccessoryViewController);
  // If an expanded manual fill view is open when the size class transitions
  // between compact (`_formInputViewController != nil`) and popover
  // (`_formInputViewController == nil`) presentation modes, stop the manual
  // fill coordinator and reload the first responder's input views. Otherwise
  // (e.g., during `viewDidDisappear:`), only reset the input views.
  BOOL isManualFillOpen =
      _formInputAccessoryMediator.formInputInteractionDelegate != nil;
  BOOL isPopoverMode =
      [ManualFillUtil shouldUsePopover:formInputAccessoryViewController];
  if (isManualFillOpen &&
      ((_formInputViewController == nil) != isPopoverMode)) {
    [self reset];
    return;
  }
  [self resetInputViews];
}

- (BOOL)formInputAccessoryViewController:
            (FormInputAccessoryViewController*)formInputAccessoryViewController
               isSuggestionAutofillAsync:(FormSuggestion*)formSuggestion {
  if (!self.profile) {
    return NO;
  }

  if ([_formInputAccessoryMediator currentProviderMainFillingProduct] !=
      autofill::FillingProduct::kAutofillAi) {
    return NO;
  }

  // Filling entities will unconditionally call
  // ChromeAutofillClientIOS::HideAutofillSuggestions once the filling is
  // completed. This process is asynchronous if the payload requires a server
  // fetch (e.g., retrieving a masked entity from Google Wallet).
  autofill::Suggestion::Payload payload = formSuggestion.payload;
  if (const auto* ai_payload =
          std::get_if<autofill::Suggestion::AutofillAiPayload>(&payload)) {
    return ai_payload->requires_server_fetch;
  }

  return NO;
}

- (NSString*)formInputAccessoryViewController:
                 (FormInputAccessoryViewController*)
                     formInputAccessoryViewController
                        usernameForSuggestion:(FormSuggestion*)suggestion {
  return [_formInputAccessoryMediator usernameForSuggestion:suggestion];
}

- (BOOL)formInputAccessoryViewController:
            (FormInputAccessoryViewController*)formInputAccessoryViewController
                          shouldShowRPId:(NSString*)rpId {
  return [_formInputAccessoryMediator shouldShowRPId:rpId];
}

#pragma mark - AutofillSuggestionContextMenuHandler

- (void)openSettingsForSuggestion:(FormSuggestion*)suggestion {
  [self reset];
  [self.navigator openSettingsForPage:SuggestionToAutofillSettingsPage(
                                          suggestion, self.profile)];
}

- (void)openEditForSuggestion:(FormSuggestion*)suggestion {
  [_formInputAccessoryMediator openEditForSuggestion:suggestion];
}

- (void)openSourcesForSuggestion:(FormSuggestion*)suggestion {
  [self dismissSourcesSheetAnimated:NO];

  web::WebState* activeWebState = [self activeWebState];
  if (!activeWebState) {
    base::UmaHistogramBoolean("Autofill.Ai.AttributionSheet.Shown", false);
    return;
  }
  base::optional_ref<const autofill::EntityInstance> entity =
      autofill::GetEntityInstance(
          ProfileIOS::FromBrowserState(activeWebState->GetBrowserState()),
          suggestion.payload);
  if (!entity.has_value() || !EntityHasValidSources(*entity)) {
    base::UmaHistogramBoolean("Autofill.Ai.AttributionSheet.Shown", false);
    return;
  }

  NSArray<AutofillAiSourceGroup*>* groups = ExtractSourcesFromEntity(*entity);
  if (groups.count == 0) {
    base::UmaHistogramBoolean("Autofill.Ai.AttributionSheet.Shown", false);
    return;
  }

  UIViewController* presenter = self.baseViewController;
  while (presenter.presentedViewController) {
    presenter = presenter.presentedViewController;
  }
  if (!presenter) {
    base::UmaHistogramBoolean("Autofill.Ai.AttributionSheet.Shown", false);
    return;
  }

  NSString* subtitle = SourcesHeaderSubtitle(*entity, suggestion.value);
  AutofillAiSourcesViewController* sourcesViewController =
      [[AutofillAiSourcesViewController alloc] initWithSubtitle:subtitle
                                                         groups:groups];
  sourcesViewController.delegate = self;

  _sourcesNavigationController = [[UINavigationController alloc]
      initWithRootViewController:sourcesViewController];
  _sourcesNavigationController.presentationController.delegate = self;
  UISheetPresentationController* sheetPresentationController =
      _sourcesNavigationController.sheetPresentationController;
  if (sheetPresentationController) {
    sheetPresentationController.detents =
        @[ [sourcesViewController preferredHeightDetent] ];
    sheetPresentationController.prefersGrabberVisible = YES;
    sheetPresentationController.prefersEdgeAttachedInCompactHeight = YES;
  }

  [presenter presentViewController:_sourcesNavigationController
                          animated:YES
                        completion:nil];
  base::UmaHistogramBoolean("Autofill.Ai.AttributionSheet.Shown", true);
}

- (void)suppressPersonalContextSuggestion:(FormSuggestion*)suggestion {
  [self showConfirmationDialogToSuppressPersonalContextSuggestion:suggestion];
}

- (BOOL)hasSourcesForSuggestion:(FormSuggestion*)suggestion {
  web::WebState* activeWebState = [self activeWebState];
  if (!activeWebState) {
    return NO;
  }

  base::optional_ref<const autofill::EntityInstance> entity =
      autofill::GetEntityInstance(
          ProfileIOS::FromBrowserState(activeWebState->GetBrowserState()),
          suggestion.payload);
  if (!entity.has_value()) {
    return NO;
  }

  return EntityHasValidSources(*entity);
}

- (BOOL)canSuppressPersonalContextSuggestion:(FormSuggestion*)suggestion {
  if (![self isPersonalContextSuggestion:suggestion]) {
    return NO;
  }
  return base::FeatureList::IsEnabled(
      autofill::features::kAutofillAmbientAutofillSuppression);
}

- (BOOL)isPersonalContextSuggestion:(FormSuggestion*)suggestion {
  web::WebState* activeWebState = [self activeWebState];
  if (!activeWebState) {
    return NO;
  }
  base::optional_ref<const autofill::EntityInstance> entity =
      autofill::GetEntityInstance(
          ProfileIOS::FromBrowserState(activeWebState->GetBrowserState()),
          suggestion.payload);
  return entity.has_value() &&
         entity->record_type() ==
             autofill::EntityInstance::RecordType::kPersonalContext;
}

#pragma mark - AutofillAiSourcesViewControllerDelegate

- (void)sourcesViewController:(AutofillAiSourcesViewController*)viewController
          didSelectSourceItem:(AutofillAiSourceItem*)sourceItem {
  if (!self.browser) {
    return;
  }
  [self dismissSourcesSheetAnimated:YES];
  OpenNewTabCommand* command =
      [OpenNewTabCommand commandWithURLFromChrome:sourceItem.URL];
  id<SceneCommands> sceneHandler =
      HandlerForProtocol(self.browser->GetCommandDispatcher(), SceneCommands);
  [sceneHandler openURLInNewTab:command];
  base::UmaHistogramEnumeration("Autofill.Ai.AttributionSheet.SourceClicked",
                                sourceItem.type);
}

- (void)sourcesViewControllerDidDismiss:
    (AutofillAiSourcesViewController*)viewController {
  [self dismissSourcesSheetAnimated:YES];
}

#pragma mark - UIAdaptivePresentationControllerDelegate

- (void)presentationControllerDidDismiss:
    (UIPresentationController*)presentationController {
  if (presentationController.presentedViewController ==
      _sourcesNavigationController) {
    _sourcesNavigationController = nil;
  }
}

#pragma mark - FallbackCoordinatorDelegate

- (void)fallbackCoordinatorDidDismissPopover:
    (FallbackCoordinator*)fallbackCoordinator {
  [self reset];
}

#pragma mark - PasswordCoordinatorDelegate

- (void)openPasswordManager {
  [self reset];
  [self.navigator openSettingsForPage:AutofillSettingsPage::kPasswordManager];

  UMA_HISTOGRAM_ENUMERATION(
      "PasswordManager.ManagePasswordsReferrer",
      password_manager::ManagePasswordsReferrer::kPasswordsAccessorySheet);
  base::RecordAction(
      base::UserMetricsAction("MobileKeyboardAccessoryOpenPasswordManager"));
}

- (void)openPasswordSettings {
  [self reset];
  [self.navigator openSettingsForPage:AutofillSettingsPage::kPasswordSettings];
}

- (void)openAllPasswordsPicker {
  [self reset];
  [self showConfirmationDialogToUseOtherPassword];
}

- (void)openPasswordSuggestion {
  [self reset];
  if (![self.injectionHandler canUserInjectInPasswordField:YES
                                             requiresHTTPS:NO]) {
    return;
  }

  web::WebState* activeWebState = [self activeWebState];

  id<PasswordGenerationProvider> generationProvider =
      PasswordTabHelper::FromWebState(activeWebState)
          ->GetPasswordGenerationProvider();
  [generationProvider triggerPasswordGeneration];
}

- (void)openPasswordDetailsInEditModeForCredential:
    (password_manager::CredentialUIEntry)credential {
  [self reset];
  [self dispatchCommandToEditPassword:credential];
}

- (void)showGroupedPasswordConfirmationForOrigin:(NSString*)passwordOrigin
                                      completion:(ProceduralBlock)completion {
  [self reset];
  [self showConfirmationDialogForGroupedPasswordOrigin:passwordOrigin
                                            completion:completion];
}

#pragma mark - ManualFillAllPasswordCoordinatorDelegate

- (void)manualFillAllPasswordCoordinatorWantsToBeDismissed:
    (ManualFillAllPasswordCoordinator*)coordinator {
  [self stopManualFillAllPasswordCoordinator];
}

- (void)manualFillAllPasswordCoordinator:
            (ManualFillAllPasswordCoordinator*)coordinator
    didTriggerOpenPasswordDetailsInEditMode:
        (password_manager::CredentialUIEntry)credential {
  [self stopManualFillAllPasswordCoordinator];
  [self dispatchCommandToEditPassword:credential];
}

#pragma mark - CardCoordinatorDelegate

- (void)cardCoordinatorDidTriggerOpenCardSettings:
    (CardCoordinator*)cardCoordinator {
  [self reset];
  [self.navigator openSettingsForPage:AutofillSettingsPage::kCreditCards];
}

- (void)cardCoordinatorDidTriggerOpenAddCreditCard:
    (CardCoordinator*)cardCoordinator {
  [self reset];
  CommandDispatcher* dispatcher = self.browser->GetCommandDispatcher();
  id<AutofillCommands> handler =
      HandlerForProtocol(dispatcher, AutofillCommands);
  [handler showAddCreditCard];
}

- (void)cardCoordinator:(CardCoordinator*)cardCoordinator
    didTriggerOpenCardDetails:(autofill::CreditCard)card
                   inEditMode:(BOOL)editMode {
  [self openCreditCardDetails:card inEditMode:editMode];
}

#pragma mark - AddressCoordinatorDelegate

- (void)openAddressDetailsInEditMode:(autofill::AutofillProfile)address
               offerMigrateToAccount:(BOOL)offerMigrateToAccount {
  [self reset];

  autofill::AutofillProfile::RecordType type = address.record_type();
  id<SceneCommands> sceneHandler =
      HandlerForProtocol(self.browser->GetCommandDispatcher(), SceneCommands);
  if (type == autofill::AutofillProfile::RecordType::kAccountHome) {
    OpenNewTabCommand* command = [OpenNewTabCommand
        commandWithURLFromChrome:GURL(kGoogleMyAccountHomeAddressURL)];
    [sceneHandler openURLInNewTab:command];
    return;
  }

  if (type == autofill::AutofillProfile::RecordType::kAccountWork) {
    OpenNewTabCommand* command = [OpenNewTabCommand
        commandWithURLFromChrome:GURL(kGoogleMyAccountWorkAddressURL)];
    [sceneHandler openURLInNewTab:command];
    return;
  }

  sceneHandler =
      HandlerForProtocol(self.browser->GetCommandDispatcher(), SceneCommands);
  if (address.record_type() ==
      autofill::AutofillProfile::RecordType::kAccountNameEmail) {
    OpenNewTabCommand* command = [OpenNewTabCommand
        commandWithURLFromChrome:GURL(kGoogleAccountNameEmailAddressEditURL)];
    [sceneHandler openURLInNewTab:command];
    return;
  }

  CommandDispatcher* dispatcher = self.browser->GetCommandDispatcher();
  id<SettingsCommands> settingsHandler =
      HandlerForProtocol(dispatcher, SettingsCommands);
  [settingsHandler showAddressDetails:std::move(address)
                           inEditMode:YES
                offerMigrateToAccount:offerMigrateToAccount];
}

- (void)openAddressSettings {
  [self reset];
  [self.navigator openSettingsForPage:AutofillSettingsPage::kAddresses];
}

#pragma mark - ExpandedManualFillCoordinatorDelegate

- (void)stopExpandedManualFillCoordinator:
    (ExpandedManualFillCoordinator*)coordinator {
  [self reset];
}

// Called when the user has taken action to dismiss a popover.
- (void)expandedManualFillCoordinatorDidDismissPopover:
    (ExpandedManualFillCoordinator*)coordinator {
  // If a new coordinator has already been started before the previous popover
  // finished its dismissal animation, only stop and remove the dismissed
  // coordinator rather than resetting the newly started one.
  if (_expandedManualFillCoordinators.lastObject != coordinator) {
    [coordinator stop];
    [_expandedManualFillCoordinators removeObject:coordinator];
    return;
  }
  [self reset];
}

#pragma mark - SecurityAlertCommands

- (void)presentSecurityWarningAlertWithText:(NSString*)body {
  NSString* alertTitle =
      l10n_util::GetNSString(IDS_IOS_MANUAL_FALLBACK_NOT_SECURE_TITLE);
  NSString* defaultActionTitle =
      l10n_util::GetNSString(IDS_IOS_MANUAL_FALLBACK_NOT_SECURE_OK_BUTTON);

  UIAlertController* alert =
      [UIAlertController alertControllerWithTitle:alertTitle
                                          message:body
                                   preferredStyle:UIAlertControllerStyleAlert];
  UIAlertAction* defaultAction =
      [UIAlertAction actionWithTitle:defaultActionTitle
                               style:UIAlertActionStyleDefault
                             handler:nil];
  [alert addAction:defaultAction];
  UIViewController* presenter = self.baseViewController;
  while (presenter.presentedViewController) {
    presenter = presenter.presentedViewController;
  }
  [presenter presentViewController:alert animated:YES completion:nil];
}

#pragma mark - FormInputAccessoryCommands

- (void)resetAutofillSuggestionsLoadingStates {
  [self resetLoadingStates];
}

#pragma mark - CRWResponderInputView

- (UIView*)inputView {
  if (!_formInputViewController) {
    return nil;
  }
  return [ManualFillUtil shouldUsePopover:_formInputAccessoryViewController]
             ? nil
             : _formInputViewController.view;
}

- (UIView*)inputAccessoryView {
  if (_formInputAccessoryMediator.inputAccessoryViewActive) {
    return _formInputAccessoryViewController.view;
  }
  return nil;
}

#pragma mark - Actions

- (void)tapInsideRecognized:(id)sender {
  [self dismissBubble];
}

#pragma mark - Private

// Returns the active web state.
- (web::WebState*)activeWebState {
  web::WebState* webState =
      self.browser->GetWebStateList()->GetActiveWebState();
  CHECK(webState);
  return webState;
}

- (void)stopManualFillAllPasswordCoordinator {
  [_allPasswordCoordinator stop];
  _allPasswordCoordinator.manualFillAllPasswordCoordinatorDelegate = nil;
  _allPasswordCoordinator = nil;
}

- (void)dismissAlertCoordinator {
  [_alertCoordinator stop];
  _alertCoordinator = nil;
}

- (void)dismissSourcesSheetAnimated:(BOOL)animated {
  if (!_sourcesNavigationController) {
    return;
  }
  UINavigationController* sourcesNavigationController =
      _sourcesNavigationController;
  _sourcesNavigationController = nil;
  [sourcesNavigationController dismissViewControllerAnimated:animated
                                                  completion:nil];
}

- (feature_engagement::Tracker*)featureEngagementTracker {
  if (!self.profile) {
    return nullptr;
  }
  feature_engagement::Tracker* tracker =
      feature_engagement::TrackerFactory::GetForProfile(self.profile);
  CHECK(tracker);
  return tracker;
}

// Shows confirmation dialog before removing/suppressing a personal context
// suggestion.
- (void)showConfirmationDialogToSuppressPersonalContextSuggestion:
    (FormSuggestion*)suggestion {
  [self dismissAlertCoordinator];

  NSString* title =
      l10n_util::GetNSString(IDS_IOS_AUTOFILL_AI_REMOVE_CONFIRMATION_TITLE);
  NSString* message =
      l10n_util::GetNSString(IDS_IOS_AUTOFILL_AI_REMOVE_CONFIRMATION_MESSAGE);

  _alertCoordinator = [[AlertCoordinator alloc]
      initWithBaseViewController:self.baseViewController
                         browser:self.browser
                           title:title
                         message:message];

  __weak __typeof__(self) weakSelf = self;

  [_alertCoordinator
      addItemWithTitle:l10n_util::GetNSString(IDS_CANCEL)
                action:^{
                  autofill::LogEntitySuppressionConfirmationDialogResult(
                      /*accepted=*/false);
                  [weakSelf dismissAlertCoordinator];
                }
                 style:UIAlertActionStyleCancel];

  NSString* removeActionTitle =
      l10n_util::GetNSString(IDS_IOS_AUTOFILL_AI_REMOVE_ACTION);
  [_alertCoordinator
      addItemWithTitle:removeActionTitle
                action:^{
                  autofill::LogEntitySuppressionConfirmationDialogResult(
                      /*accepted=*/true);
                  [weakSelf suppressEntityForSuggestion:suggestion];
                  [weakSelf dismissAlertCoordinator];
                }
                 style:UIAlertActionStyleDefault
             preferred:YES
               enabled:YES];

  [_alertCoordinator start];
}

// Suppresses the entity for `suggestion` and refreshes keyboard suggestions.
- (void)suppressEntityForSuggestion:(FormSuggestion*)suggestion {
  autofill::PersonalContextEntityMetadataManager* entityMetadataManager =
      GetPersonalContextEntityMetadataManager(self.profile);
  if (!entityMetadataManager) {
    return;
  }
  base::optional_ref<const autofill::EntityInstance> entity =
      autofill::GetEntityInstance(self.profile, suggestion.payload);
  if (!entity.has_value()) {
    return;
  }
  // Copy the entity because suppressing it evicts it from the
  // `EntityDataManager`, which owns `*entity`.
  const autofill::EntityInstance entityCopy = *entity;
  const bool suppressed = entityMetadataManager->SuppressEntity(entityCopy);
  [self resetSuggestions];
  // Only offer an undo if this call suppressed the entity, like on the other
  // platforms.
  if (suppressed) {
    autofill::LogEntitySuppressedWithSavedEntityPresent(
        entityCopy.type(),
        IOSAutofillEntityDataManagerFactory::GetForProfile(self.profile));
    [self showUndoSnackbarForEntity:entityCopy];
  }
}

// Shows a snackbar allowing the user to undo removing `entity`.
- (void)showUndoSnackbarForEntity:(const autofill::EntityInstance&)entity {
  id<SnackbarCommands> snackbarHandler = HandlerForProtocol(
      self.browser->GetCommandDispatcher(), SnackbarCommands);
  if (!snackbarHandler) {
    return;
  }

  SnackbarMessageAction* action = [[SnackbarMessageAction alloc] init];
  action.title = l10n_util::GetNSString(IDS_IOS_AUTOFILL_AI_REMOVE_UNDO_ACTION);
  __weak __typeof(self) weakSelf = self;
  base::WeakPtr<ProfileIOS> weakProfile =
      self.profile ? self.profile->AsWeakPtr() : nullptr;
  autofill::EntityInstance::EntityId entityId = entity.guid();
  action.handler = ^{
    base::UmaHistogramBoolean(
        "Autofill.Snackbar.AutofillAiSuppressionUndo.ActionClicked", true);
    UndoInSessionSuppressedEntity(weakProfile, entityId);
    [weakSelf resetSuggestions];
  };

  SnackbarMessage* message = [[SnackbarMessage alloc]
      initWithTitle:l10n_util::GetNSString(
                        IDS_IOS_AUTOFILL_AI_REMOVE_SNACKBAR_TITLE)];
  message.action = action;

  [snackbarHandler showSnackbarMessageAfterDismissingKeyboard:message];
  base::UmaHistogramBoolean("Autofill.Snackbar.AutofillAiSuppressionUndo.Shown",
                            true);
}

// Resets suggestions in the form input accessory mediator.
- (void)resetSuggestions {
  [_formInputAccessoryMediator resetSuggestions];
}

// Shows confirmation dialog before opening Other passwords.
- (void)showConfirmationDialogToUseOtherPassword {
  // Snapshot the active frame's origin and ID so Continue can pin All Passwords
  // to the confirmed frame and fail closed on opaque origins.
  ManualFillInjectionHandler* injectionHandler = self.injectionHandler;
  CHECK(injectionHandler);
  const url::Origin activeOrigin = [injectionHandler activeWebFrameOrigin];
  const std::string activeFrameID = [injectionHandler activeWebFrameID];
  if (activeOrigin.opaque() || activeFrameID.empty()) {
    return;
  }

  // TODO(crbug.com/594851242): Display the active frame's origin once aligned
  // with Security Council and UX.
  const GURL& URL = [self activeWebState]->GetLastCommittedURL();
  std::u16string origin = base::UTF8ToUTF16(
      password_manager::GetShownOrigin(url::Origin::Create(URL)));
  if (origin.empty()) {
    return;
  }

  // Pin the recorded frame to the frame being confirmed so All Passwords fills
  // remain allowed even if focus shifted since manual fill opened.
  [injectionHandler recordFocusedFrame];

  NSString* title = l10n_util::GetNSString(
      IDS_IOS_MANUAL_FALLBACK_SELECT_PASSWORD_DIALOG_TITLE);
  NSString* message = l10n_util::GetNSStringF(
      IDS_IOS_MANUAL_FALLBACK_SELECT_PASSWORD_DIALOG_MESSAGE, origin);

  // Stop any previous alert before replacing it.
  [self dismissAlertCoordinator];
  _alertCoordinator = [[AlertCoordinator alloc]
      initWithBaseViewController:self.baseViewController
                         browser:self.browser
                           title:title
                         message:message];

  __weak __typeof__(self) weakSelf = self;

  [_alertCoordinator addItemWithTitle:l10n_util::GetNSString(IDS_CANCEL)
                               action:^{
                                 [weakSelf dismissAlertCoordinator];
                               }
                                style:UIAlertActionStyleCancel];

  NSString* actionTitle =
      l10n_util::GetNSString(IDS_IOS_CONFIRM_USING_OTHER_PASSWORD_CONTINUE);
  [_alertCoordinator
      addItemWithTitle:actionTitle
                action:^{
                  [weakSelf showAllPasswordsForConfirmedOrigin:activeOrigin
                                                       frameID:activeFrameID];
                }
                 style:UIAlertActionStyleDefault];

  [_alertCoordinator start];
}

// Shows confirmation dialog before filling a grouped password saved for
// `passwordOrigin` into the active frame, running `completion` if confirmed.
- (void)showConfirmationDialogForGroupedPasswordOrigin:(NSString*)passwordOrigin
                                            completion:
                                                (ProceduralBlock)completion {
  // Don't prompt if there is no valid active frame or its origin is opaque.
  ManualFillInjectionHandler* injectionHandler = self.injectionHandler;
  if (!injectionHandler) {
    return;
  }
  url::Origin activeOrigin = [injectionHandler activeWebFrameOrigin];
  std::string activeFrameID = [injectionHandler activeWebFrameID];
  if (activeOrigin.opaque() || activeFrameID.empty()) {
    return;
  }
  std::u16string passwordOrigin16 = base::SysNSStringToUTF16(passwordOrigin);
  std::u16string currentOrigin16 =
      base::UTF8ToUTF16(password_manager::GetShownOrigin(activeOrigin));

  NSString* title = l10n_util::GetNSStringF(
      IDS_IOS_MANUAL_FALLBACK_GROUPED_PASSWORD_DIALOG_TITLE, passwordOrigin16);
  NSString* message = l10n_util::GetNSStringF(
      IDS_IOS_MANUAL_FALLBACK_GROUPED_PASSWORD_DIALOG_MESSAGE, passwordOrigin16,
      currentOrigin16);

  [self dismissAlertCoordinator];
  _alertCoordinator = [[AlertCoordinator alloc]
      initWithBaseViewController:self.baseViewController
                         browser:self.browser
                           title:title
                         message:message];

  __weak __typeof__(self) weakSelf = self;
  [_alertCoordinator addItemWithTitle:l10n_util::GetNSString(IDS_CANCEL)
                               action:^{
                                 [weakSelf dismissAlertCoordinator];
                               }
                                style:UIAlertActionStyleCancel];

  NSString* confirmTitle = l10n_util::GetNSString(
      IDS_IOS_MANUAL_FALLBACK_GROUPED_PASSWORD_DIALOG_CONFIRM_BUTTON);
  [_alertCoordinator
      addItemWithTitle:confirmTitle
                action:^{
                  [weakSelf confirmGroupedPasswordFillForOrigin:activeOrigin
                                                        frameID:activeFrameID
                                                     completion:completion];
                }
                 style:UIAlertActionStyleDefault
             preferred:YES
               enabled:YES];

  [_alertCoordinator start];
}

// Dismisses the alert and runs `completion` if focus stayed on
// `(expectedOrigin, expectedFrameID)`.
- (void)confirmGroupedPasswordFillForOrigin:(const url::Origin&)expectedOrigin
                                    frameID:(const std::string&)expectedFrameID
                                 completion:(ProceduralBlock)completion {
  [self dismissAlertCoordinator];
  ManualFillInjectionHandler* injectionHandler = self.injectionHandler;
  if (!injectionHandler ||
      ![injectionHandler activeWebFrameOrigin].IsSameOriginWith(
          expectedOrigin) ||
      [injectionHandler activeWebFrameID] != expectedFrameID) {
    return;
  }
  if (completion) {
    completion();
  }
}

// Dismisses the alert and opens other passwords if the active web frame still
// matches `confirmedOrigin` and `frameID`.
- (void)showAllPasswordsForConfirmedOrigin:(const url::Origin&)confirmedOrigin
                                   frameID:(const std::string&)frameID {
  [self dismissAlertCoordinator];
  ManualFillInjectionHandler* injectionHandler = self.injectionHandler;
  CHECK(injectionHandler);
  if (confirmedOrigin.opaque() || frameID.empty()) {
    return;
  }
  const url::Origin currentOrigin = [injectionHandler activeWebFrameOrigin];
  const std::string currentFrameID = [injectionHandler activeWebFrameID];
  if (!currentOrigin.IsSameOriginWith(confirmedOrigin) ||
      currentFrameID != frameID) {
    return;
  }
  [self reset];
  // The old coordinator could still be alive at this point. Stop it and release
  // it before starting a new one. See crbug.com/40063966.
  [self stopManualFillAllPasswordCoordinator];

  _allPasswordCoordinator = [[ManualFillAllPasswordCoordinator alloc]
      initWithBaseViewController:self.baseViewController
                         browser:self.browser
                injectionHandler:injectionHandler
                 confirmedOrigin:confirmedOrigin
                confirmedFrameID:frameID];
  _allPasswordCoordinator.manualFillAllPasswordCoordinatorDelegate = self;
  [_allPasswordCoordinator start];
}

// Returns a new bubble view controller presenter for password suggestion tip.
- (BubbleViewControllerPresenter*)newBubbleViewControllerPresenterFor:
    (SuggestionFeatureForIPH)featureForIPH {
  NSString* text = nil;
  NSString* voiceOverText = nil;
  switch (featureForIPH) {
    case SuggestionFeatureForIPH::kAutofillExternalAccountProfile:
      text = l10n_util::GetNSString(
          IDS_AUTOFILL_IPH_EXTERNAL_ACCOUNT_PROFILE_SUGGESTION);
      voiceOverText = l10n_util::GetNSString(
          IDS_AUTOFILL_IPH_EXTERNAL_ACCOUNT_PROFILE_SUGGESTION);
      break;
    case SuggestionFeatureForIPH::kHomeAndWorkAddressSuggestion:
      text = l10n_util::GetNSString(
          IDS_AUTOFILL_IPH_HOME_AND_WORK_ACCOUNT_PROFILE_SUGGESTION);
      voiceOverText = l10n_util::GetNSString(
          IDS_AUTOFILL_IPH_HOME_AND_WORK_ACCOUNT_PROFILE_SUGGESTION_SCREENREADER);
      break;
    case SuggestionFeatureForIPH::kAccountNameEmailSuggestion:
      text = l10n_util::GetNSString(
          IDS_AUTOFILL_IPH_ACCOUNT_NAME_EMAIL_SUGGESTION);
      voiceOverText = l10n_util::GetNSString(
          IDS_AUTOFILL_IPH_ACCOUNT_NAME_EMAIL_SUGGESTION_SCREENREADER);
      break;
    case SuggestionFeatureForIPH::kAutofillAmbientAutofillSpiiDisclaimer:
      text = l10n_util::GetNSString(
          IDS_AUTOFILL_IPH_AMBIENT_AUTOFILL_SPII_DISCLAIMER);
      voiceOverText = l10n_util::GetNSString(
          IDS_AUTOFILL_IPH_AMBIENT_AUTOFILL_SPII_DISCLAIMER_SCREENREADER);
      break;
    case SuggestionFeatureForIPH::kUnknown:
      NOTREACHED();
  }

  CHECK(text != nil);
  CHECK(voiceOverText != nil);

  // Prepare the main arguments for the BubbleViewControllerPresenter
  // initializer.
  // Prepare the dismissal callback.
  __weak __typeof(self) weakSelf = self;
  CallbackWithIPHDismissalReasonType dismissalCallback =
      ^(IPHDismissalReasonType IPHDismissalReasonType) {
        [weakSelf IPHDidDismissForFeature:featureForIPH];
      };

  // Create the BubbleViewControllerPresenter.
  BubbleViewControllerPresenter* bubbleViewControllerPresenter =
      [[BubbleViewControllerPresenter alloc]
               initWithText:text
                      title:nil
             arrowDirection:BubbleArrowDirectionDown
                  alignment:BubbleAlignmentTopOrLeading
                 bubbleType:BubbleViewTypeWithClose
            pageControlPage:BubblePageControlPageNone
          dismissalCallback:dismissalCallback];
  bubbleViewControllerPresenter.voiceOverAnnouncement = voiceOverText;
  return bubbleViewControllerPresenter;
}

// Checks if the bubble should be presented and acts on it.
- (void)tryPresentingBubbleFor:(SuggestionFeatureForIPH)featureForIPH {
  UIView* baseView = self.baseViewController.view;
  CGRect anchorFrame = [LayoutGuideCenterForBrowser(self.browser)
      frameOfReferencedViewUnderName:kAutofillFirstSuggestionGuide
                     convertedToView:baseView];
  // The first suggestion is no longer on screen (e.g. it was accepted or the
  // keyboard was dismissed), so there is nothing to anchor the IPH to.
  if (CGRectIsEmpty(anchorFrame)) {
    return;
  }

  BubbleViewControllerPresenter* bubblePresenter =
      [self newBubbleViewControllerPresenterFor:featureForIPH];
  CGPoint anchorPoint =
      CGPointMake(CGRectGetMidX(anchorFrame),
                  CGRectGetMinY(anchorFrame) + kIPHVerticalOffset);

  // Discard if it doesn't fit in the view as it is currently shown.
  if (![bubblePresenter canPresentInView:baseView anchorPoint:anchorPoint]) {
    return;
  }

  // Early return if the engagement tracker won't display the IPH.
  feature_engagement::Tracker* tracker = self.featureEngagementTracker;
  const base::Feature* feature = FetchIPHFeatureFromEnum(featureForIPH);
  if (!tracker || !tracker->ShouldTriggerHelpUI(*feature)) {
    return;
  }

  // Present the bubble after the delay.
  self.bubblePresenter = bubblePresenter;
  __weak __typeof(self) weakSelf = self;
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, base::BindOnce(^{
        [weakSelf presentBubbleAtAnchorPoint:anchorPoint];
      }),
      kAutofillSuggestionTipDelay);
}

- (void)IPHDidDismissForFeature:(SuggestionFeatureForIPH)featureForIPH {
  feature_engagement::Tracker* tracker = self.featureEngagementTracker;
  if (tracker) {
    const base::Feature* feature = FetchIPHFeatureFromEnum(featureForIPH);
    tracker->Dismissed(*feature);
  }
  self.bubblePresenter = nil;
}

// Actually presents the bubble.
- (void)presentBubbleAtAnchorPoint:(CGPoint)anchorPoint {
  [self.bubblePresenter presentInViewController:self.baseViewController
                                    anchorPoint:anchorPoint];
}

- (void)dismissBubble {
  [self.bubblePresenter dismissAnimated:YES];
  self.bubblePresenter = nil;
}

// Resets `formInputAccessoryViewController` and `formInputViewController` to
// their initial state.
- (void)resetInputViews {
  _formInputAccessoryViewController.isContextMenuEnabled =
      autofill::IsAmbientAutofillEnabled(self.profile);
  _formInputAccessoryMediator.suggestionsEnabled = YES;
  [_formInputAccessoryViewController reset];

  _formInputViewController = nil;
}

// Updates the keyboard accessory to the state it should be in when a manual
// fill view is displayed.
- (void)updateKeyboardAccessoryForManualFilling {
  _formInputAccessoryMediator.suggestionsEnabled = NO;
}

// Creates a SettingsCommend handler and uses it to dispatch a command to show
// the details of a password in edit mode.
- (void)dispatchCommandToEditPassword:
    (password_manager::CredentialUIEntry)credential {
  id<SettingsCommands> settingsHandler = HandlerForProtocol(
      self.browser->GetCommandDispatcher(), SettingsCommands);
  [settingsHandler showPasswordDetailsForCredential:credential inEditMode:YES];
}

// Notifies the delegate that the manual filling process for a card has
// completed. This is called after the card is selected and any necessary
// unmasking or authentication has finished. The delegate can use this
// notification to re-present the manual fallback UI if it was temporarily
// dismissed.
- (void)cardCoordinatorDidCompleteManualFill:(CardCoordinator*)cardCoordinator {
  // This is re-triggered automatically only when it is an input view (as
  // opposed to a popover anchored to a button).
  if ([ManualFillUtil shouldUsePopover:_formInputAccessoryViewController]) {
    return;
  }

  // Determine if the field was obfuscated (e.g. password field).
  BOOL invokedOnObfuscatedField =
      [_formInputAccessoryMediator lastFocusedFieldWasObfuscated];

  // Re-start the manual fill for Payment Methods.
  [self
      startManualFillFromButton:nil
                    forDataType:manual_fill::ManualFillDataType::kPaymentMethod
       invokedOnObfuscatedField:invokedOnObfuscatedField];

  // Ensure the keyboard accessory knows we are now in manual filling mode.
  [self updateKeyboardAccessoryForManualFilling];
}

@end
