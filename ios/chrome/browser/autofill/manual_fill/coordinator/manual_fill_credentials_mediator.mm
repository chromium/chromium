// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/autofill/manual_fill/coordinator/manual_fill_credentials_mediator.h"

#import <string_view>
#import <utility>
#import <vector>

#import "base/base64.h"
#import "base/cancelable_callback.h"
#import "base/feature_list.h"
#import "base/i18n/message_formatter.h"
#import "base/memory/raw_ptr.h"
#import "base/metrics/histogram_functions.h"
#import "base/metrics/user_metrics.h"
#import "base/strings/strcat.h"
#import "base/strings/sys_string_conversions.h"
#import "components/autofill/ios/browser/autofill_java_script_feature.h"
#import "components/autofill/ios/browser/autofill_util.h"
#import "components/autofill/ios/form_util/form_activity_observer_bridge.h"
#import "components/autofill/ios/form_util/form_activity_params.h"
#import "components/password_manager/core/browser/form_fetcher_impl.h"
#import "components/password_manager/core/browser/password_manager_client.h"
#import "components/password_manager/core/browser/password_manager_util.h"
#import "components/password_manager/core/browser/password_store/password_form_converters.h"
#import "components/password_manager/core/browser/password_string.h"
#import "components/password_manager/core/browser/password_ui_utils.h"
#import "components/password_manager/core/browser/ui/credential_ui_entry.h"
#import "components/password_manager/core/browser/ui/saved_passwords_presenter.h"
#import "components/sync/base/data_type.h"
#import "components/sync/service/sync_service.h"
#import "components/webauthn/core/browser/passkey_model.h"
#import "components/webauthn/ios/features.h"
#import "components/webauthn/ios/ios_webauthn_credentials_delegate.h"
#import "components/webauthn/ios/ios_webauthn_credentials_delegate_factory.h"
#import "ios/chrome/browser/autofill/manual_fill/coordinator/form_fetcher_consumer_bridge.h"
#import "ios/chrome/browser/autofill/manual_fill/model/manual_fill_credential+PasswordForm.h"
#import "ios/chrome/browser/autofill/manual_fill/model/manual_fill_credential.h"
#import "ios/chrome/browser/autofill/manual_fill/public/manual_fill_constants.h"
#import "ios/chrome/browser/autofill/manual_fill/public/manual_fill_content_injector.h"
#import "ios/chrome/browser/autofill/manual_fill/ui/manual_fill_action_cell.h"
#import "ios/chrome/browser/autofill/manual_fill/ui/manual_fill_password_cell.h"
#import "ios/chrome/browser/autofill/manual_fill/ui/password_consumer.h"
#import "ios/chrome/browser/autofill/manual_fill/ui/password_list_navigator.h"
#import "ios/chrome/browser/autofill/model/features.h"
#import "ios/chrome/browser/favicon/model/favicon_loader.h"
#import "ios/chrome/browser/menu/ui_bundled/browser_action_factory.h"
#import "ios/chrome/browser/net/model/crurl.h"
#import "ios/chrome/browser/passwords/model/password_counter_delegate_bridge.h"
#import "ios/chrome/browser/passwords/model/password_tab_helper.h"
#import "ios/chrome/browser/passwords/model/saved_passwords_presenter_observer.h"
#import "ios/chrome/browser/shared/ui/list_model/list_model.h"
#import "ios/chrome/browser/shared/ui/table_view/table_view_model.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/common/credential_provider/passkey_model_observer_bridge.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/web/public/js_messaging/web_frame.h"
#import "ios/web/public/js_messaging/web_frames_manager.h"
#import "ios/web/public/web_state_observer_bridge.h"
#import "ui/base/l10n/l10n_util_mac.h"
#import "ui/gfx/favicon_size.h"
#import "url/gurl.h"
#import "url/origin.h"

using password_manager::CredentialUIEntry;
using password_manager::PasswordForm;
using password_manager::PasswordString;
using url::Origin;

namespace {

// Struct used to store ManualFillCredential with their corresponding
// PasswordForm.
struct ManualFillCredentialAndPasswordForm {
  ManualFillCredential* manual_fill_credential;
  PasswordForm password_form;
};

// Returns the `credentials` that match the `search_text`.
std::vector<ManualFillCredentialAndPasswordForm> GetFilteredCredentials(
    const std::vector<ManualFillCredentialAndPasswordForm>& credentials,
    const NSString* search_text) {
  // This method shouldn't be reached if `search_text` is empty.
  CHECK(search_text.length);

  std::vector<ManualFillCredentialAndPasswordForm> filtered_credentials;
  NSPredicate* predicate = [NSPredicate
      predicateWithFormat:@"host CONTAINS[cd] %@ OR username CONTAINS[cd] %@",
                          search_text, search_text];
  std::ranges::copy_if(
      credentials, std::back_inserter(filtered_credentials),
      [&predicate](const ManualFillCredentialAndPasswordForm& credential) {
        return [predicate evaluateWithObject:credential.manual_fill_credential];
      });
  return filtered_credentials;
}

// Logs the relevant metrics for a tap on the "Autofill form" button.
void LogAutofillFormButtonTappedMetrics(bool from_all_passwords_context,
                                        bool is_backup_credential,
                                        NSInteger cell_index) {
  if (from_all_passwords_context) {
    base::RecordAction(
        is_backup_credential
            ? base::UserMetricsAction(
                  "ManualFallback_AllPasswords_SuggestionAccepted_Backup")
            : base::UserMetricsAction(
                  "ManualFallback_AllPasswords_SuggestionAccepted"));
  } else {
    base::RecordAction(
        is_backup_credential
            ? base::UserMetricsAction(
                  "ManualFallback_Password_SuggestionAccepted_Backup")
            : base::UserMetricsAction(
                  "ManualFallback_Password_SuggestionAccepted"));
  }

  std::string_view histogram_suffix =
      from_all_passwords_context ? ".AllPasswords" : "";
  std::string histogram = base::StrCat(
      {"Autofill.UserAcceptedSuggestionAtIndex.Password.ManualFallback",
       histogram_suffix});
  base::UmaHistogramSparse(histogram, cell_index);
}

}  // namespace

@interface ManualFillCredentialsMediator () <CRWWebStateObserver,
                                             FormActivityObserver,
                                             FormFetcherConsumer,
                                             PasswordCounterObserver,
                                             SavedPasswordsPresenterObserver,
                                             PasskeyModelObserverDelegate>

// YES if credentials were fetched at least once.
@property(nonatomic, assign) BOOL credentialsWereFetched;

// YES if the active field is obfuscated.
@property(nonatomic, assign) BOOL activeFieldIsObfuscated;

@end

@implementation ManualFillCredentialsMediator {
  // Bridge to observe the web state from Objective-C.
  std::unique_ptr<web::WebStateObserverBridge> _webStateObserverBridge;

  // Bridge to observe form activity in `_webState`.
  std::unique_ptr<autofill::FormActivityObserverBridge>
      _formActivityObserverBridge;

  // Security origin and ID of the target web frame that credentials are
  // fetched for and injected into.
  Origin _origin;
  std::string _frameID;

  // Service which gives us a view on users' saved passwords. Only set this
  // property if there's a need to fetch all of the user's saved passwords.
  raw_ptr<password_manager::SavedPasswordsPresenter> _savedPasswordsPresenter;

  // Bridge to observe changes in saved passwords. This variable will only be
  // initialized if the `_savedPasswordsPresenter` variable is set.
  std::unique_ptr<SavedPasswordsPresenterObserverBridge>
      _savedPasswordsPresenterObserver;

  // Bridge to observe the number of passwords in the password stores.
  std::unique_ptr<PasswordCounterDelegateBridge> _passwordCounter;

  // Service that fetches passwords for the current domain. This variable is
  // lazily initialized the first time passwords associated with the current
  // origin are requested (see `fetchPasswordsForOrigin`).
  std::unique_ptr<password_manager::FormFetcher> _formFetcher;

  // Bridge to get notified when the passwords associated with the current site
  // have been fetched by the `_formFetcher`.
  std::unique_ptr<FormFetcherConsumerBridge> _formFetcherConsumer;

  // A cache of the saved credentials to present.
  std::vector<ManualFillCredentialAndPasswordForm> _credentials;

  // Whether or not the user has passwords saved in the password stores.
  BOOL _hasSavedPasswords;

  // Indicates whether to show the autofill button for the items.
  BOOL _showAutofillFormButton;

  // Bridge to observe passkey model changes.
  std::unique_ptr<PasskeyModelObserverBridge> _passkeyModelObserver;

  // Provides access to passkeys stored in user's account.
  raw_ptr<webauthn::PasskeyModel> _passkeyModel;

  // The WebAuthn credentials delegate of the target frame. Null if conditional
  // passkey login is disabled or the target frame is invalid or unavailable.
  base::WeakPtr<password_manager::WebAuthnCredentialsDelegate>
      _webAuthnDelegate;

  // Pending callback registered with `_webAuthnDelegate` for passkeys readiness
  // notifications. Cancelled whenever the target frame changes or disconnects.
  base::CancelableOnceClosure _passkeysReadyCallback;

  // Whether passkeys were included in the last credentials update presented to
  // the consumer.
  BOOL _hasPresentedPasskeys;

  // The favicon loader used in TableViewFaviconDataSource.
  raw_ptr<FaviconLoader> _faviconLoader;

  // The relevant active web state.
  raw_ptr<web::WebState> _webState;

  // Sync service.
  raw_ptr<syncer::SyncService> _syncService;
}

- (instancetype)initWithFaviconLoader:(FaviconLoader*)faviconLoader
                             webState:(web::WebState*)webState
                          syncService:(syncer::SyncService*)syncService
                               origin:(Origin)origin
                              frameID:(std::string)frameID
             invokedOnObfuscatedField:(BOOL)invokedOnObfuscatedField
                 profilePasswordStore:
                     (scoped_refptr<password_manager::PasswordStoreInterface>)
                         profilePasswordStore
                 accountPasswordStore:
                     (scoped_refptr<password_manager::PasswordStoreInterface>)
                         accountPasswordStore
                         passkeyModel:(webauthn::PasskeyModel*)passkeyModel
               showAutofillFormButton:(BOOL)showAutofillFormButton {
  self = [super init];
  if (self) {
    _credentials = {};
    _faviconLoader = faviconLoader;
    _webState = webState;
    _syncService = syncService;
    _origin = std::move(origin);
    _frameID = std::move(frameID);
    _activeFieldIsObfuscated = invokedOnObfuscatedField;
    _webStateObserverBridge =
        std::make_unique<web::WebStateObserverBridge>(self);
    _webState->AddObserver(_webStateObserverBridge.get());
    _formActivityObserverBridge =
        std::make_unique<autofill::FormActivityObserverBridge>(_webState, self);
    _showAutofillFormButton = showAutofillFormButton;

    // A valid `profilePasswordStore` is needed to observe PasswordCounter.
    if (profilePasswordStore) {
      _passwordCounter = std::make_unique<PasswordCounterDelegateBridge>(
          self, profilePasswordStore.get(), accountPasswordStore.get());
    }

    if (IsConditionalPasskeyLoginEnabled()) {
      _passkeyModel = passkeyModel;
      if (_passkeyModel) {
        _passkeyModelObserver =
            std::make_unique<PasskeyModelObserverBridge>(self, _passkeyModel);
      }
    }
  }
  return self;
}

- (void)dealloc {
  [self disconnect];
}

- (void)disconnect {
  _passkeysReadyCallback.Cancel();
  [self removePasskeyModelObserver];
  if (_webState) {
    [self webStateDestroyed:_webState];
  }
  if (_savedPasswordsPresenter) {
    _savedPasswordsPresenter->RemoveObserver(
        _savedPasswordsPresenterObserver.get());
    _savedPasswordsPresenterObserver.reset();
    _savedPasswordsPresenter = nullptr;
  }
  if (_passwordCounter) {
    _passwordCounter.reset();
  }
  if (_formFetcher) {
    _formFetcher->RemoveConsumer(_formFetcherConsumer.get());
    _formFetcherConsumer.reset();
    _formFetcher = nullptr;
  }
  _faviconLoader = nullptr;
  _syncService = nullptr;
}

- (void)fetchPasswordsForOrigin {
  if (![self hasValidTargetFrame]) {
    [self clearCredentialsAndPostDataToConsumer];
    return;
  }

  if (!_formFetcher) {
    std::unique_ptr<password_manager::FormFetcher> formFetcher =
        [self createFormFetcher];
    if (!formFetcher) {
      [self clearCredentialsAndPostDataToConsumer];
      return;
    }
    [self setFormFetcher:std::move(formFetcher)];
  }

  _webAuthnDelegate = [self webAuthnDelegateForTargetFrame];

  _formFetcher->Fetch();

  [self subscribeToPasskeysReadyIfNeeded];
}

- (void)fetchAllPasswords {
  CHECK(_savedPasswordsPresenter);

  std::vector<CredentialUIEntry> savedCredentials =
      _savedPasswordsPresenter->GetSavedCredentials();
  std::vector<PasswordForm> passwordForms =
      [self passwordFormsFromCredentials:savedCredentials];
  _credentials = [self
      createManualFillCredentialsFromPasswordForms:std::move(passwordForms)];
  self.credentialsWereFetched = YES;
  [self postDataToConsumer];
}

#pragma mark - UISearchResultsUpdating

- (void)updateSearchResultsForSearchController:
    (UISearchController*)searchController {
  NSString* searchText = searchController.searchBar.text;
  if (!searchText.length) {
    NSArray<ManualFillCredentialItem*>* credentialItems =
        [self createItemsForCredentials:_credentials
                             startIndex:0
                             totalCount:_credentials.size()];
    [self.consumer presentCredentials:credentialItems];
    return;
  }

  std::vector<ManualFillCredentialAndPasswordForm> filteredCredentials =
      GetFilteredCredentials(_credentials, searchText);
  NSArray<ManualFillCredentialItem*>* credentialItems =
      [self createItemsForCredentials:filteredCredentials
                           startIndex:0
                           totalCount:filteredCredentials.size()];
  [self.consumer presentCredentials:credentialItems];
}

#pragma mark - Private

- (void)postDataToConsumer {
  // To avoid duplicating the metric tracking how many passwords are sent to the
  // consumer, only post credentials if at least the first fetch is done. Or
  // else there will be spam metrics with 0 passwords everytime the screen is
  // open.
  if (self.credentialsWereFetched) {
    [self postCredentialsToConsumer];
    [self postActionsToConsumer];
    [self.navigator passwordsFetched];
  }
}

// Clears cached credentials and fetcher state, marks credentials as fetched,
// and posts the empty state to the consumer.
- (void)clearCredentialsAndPostDataToConsumer {
  _passkeysReadyCallback.Cancel();
  _credentials.clear();
  _webAuthnDelegate = nullptr;
  _hasPresentedPasskeys = NO;
  [self setFormFetcher:nullptr];
  self.credentialsWereFetched = YES;
  [self postDataToConsumer];
}

// Posts the credentials to the consumer. If filtered is `YES` it only post the
// ones associated with the active web state.
- (void)postCredentialsToConsumer {
  if (!self.consumer) {
    return;
  }

  size_t passkeyCount = 0;
  const std::vector<password_manager::PasskeyCredential>* availablePasskeys =
      nullptr;

  if (_webAuthnDelegate) {
    base::expected<const std::vector<password_manager::PasskeyCredential>*,
                   password_manager::WebAuthnCredentialsDelegate::
                       PasskeysUnavailableReason>
        passkeys_result = _webAuthnDelegate->GetPasskeys();
    if (passkeys_result.has_value()) {
      availablePasskeys = *passkeys_result;
      passkeyCount = availablePasskeys->size();
    }
  }

  size_t totalCount = passkeyCount + _credentials.size();
  NSMutableArray<ManualFillCredentialItem*>* items =
      [[NSMutableArray alloc] initWithCapacity:totalCount];

  if (availablePasskeys) {
    const std::vector<password_manager::PasskeyCredential>& passkeys =
        *availablePasskeys;
    for (size_t i = 0; i < passkeyCount; i++) {
      const password_manager::PasskeyCredential& passkey = passkeys[i];

      NSString* rpId = base::SysUTF8ToNSString(passkey.rp_id());
      NSString* displayName = base::SysUTF8ToNSString(passkey.display_name());
      NSString* passkeyCredentialId =
          base::SysUTF8ToNSString(base::Base64Encode(passkey.credential_id()));
      ManualFillCredential* passkeyCredential = [[ManualFillCredential alloc]
             initWithUsername:base::SysUTF8ToNSString(passkey.username())
                  displayName:displayName
                     siteName:rpId
                         host:rpId
                          URL:_origin.GetURL()
          passkeyCredentialId:passkeyCredentialId];

      NSString* cellIndexAccessibilityLabel = base::SysUTF16ToNSString(
          base::i18n::MessageFormatter::FormatWithNamedArgs(
              l10n_util::GetStringUTF16(
                  IDS_IOS_MANUAL_FALLBACK_PASSWORD_CELL_INDEX),
              "count", base::checked_cast<int>(totalCount), "position",
              base::checked_cast<int>(i + 1)));

      ManualFillCredentialItem* item = [[ManualFillCredentialItem alloc]
                   initWithCredential:passkeyCredential
                              mutator:self
                          menuActions:@[]
                            cellIndex:i
          cellIndexAccessibilityLabel:cellIndexAccessibilityLabel
               showAutofillFormButton:_showAutofillFormButton
                       credentialType:ManualFillCredentialType::kPasskey];
      [items addObject:item];
    }
  }

  NSArray<ManualFillCredentialItem*>* credentialItems =
      [self createItemsForCredentials:_credentials
                           startIndex:passkeyCount
                           totalCount:totalCount];
  [items addObjectsFromArray:credentialItems];

  _hasPresentedPasskeys = passkeyCount > 0;
  [self.consumer presentCredentials:items];
}

// Creates a table view model with the passed credentials.
- (NSArray<ManualFillCredentialItem*>*)
    createItemsForCredentials:
        (const std::vector<ManualFillCredentialAndPasswordForm>&)credentials
                   startIndex:(size_t)startIndex
                   totalCount:(size_t)totalCount {
  size_t credentialCount = credentials.size();
  NSMutableArray* items =
      [[NSMutableArray alloc] initWithCapacity:credentialCount];
  for (size_t i = 0; i < credentialCount; i++) {
    ManualFillCredential* manualFillCredential =
        credentials[i].manual_fill_credential;

    NSArray<UIAction*>* menuActions =
        !manualFillCredential.isBackupCredential
            ? @[ [self createMenuEditActionForPassword:credentials[i]
                                                           .password_form] ]
            : @[];

    NSString* cellIndexAccessibilityLabel = base::SysUTF16ToNSString(
        base::i18n::MessageFormatter::FormatWithNamedArgs(
            l10n_util::GetStringUTF16(
                IDS_IOS_MANUAL_FALLBACK_PASSWORD_CELL_INDEX),
            "count", base::checked_cast<int>(totalCount), "position",
            base::checked_cast<int>(startIndex + i + 1)));

    ManualFillCredentialItem* item = [[ManualFillCredentialItem alloc]
                 initWithCredential:manualFillCredential
                            mutator:self
                        menuActions:menuActions
                          cellIndex:startIndex + i
        cellIndexAccessibilityLabel:cellIndexAccessibilityLabel
             showAutofillFormButton:_showAutofillFormButton
                     credentialType:ManualFillCredentialType::kPassword];
    [items addObject:item];
  }
  return items;
}

- (void)postActionsToConsumer {
  if (!self.consumer) {
    return;
  }
  if (self.isActionSectionEnabled) {
    NSMutableArray<ManualFillActionItem*>* actions =
        [[NSMutableArray alloc] init];
    __weak __typeof(self) weakSelf = self;

    if ([self hasValidTargetFrame]) {
      PasswordTabHelper* tabHelper =
          _webState ? PasswordTabHelper::FromWebState(_webState) : nullptr;
      password_manager::PasswordManagerClient* passwordManagerClient =
          tabHelper ? tabHelper->GetPasswordManagerClient() : nullptr;
      if (_syncService &&
          _syncService->GetActiveDataTypes().Has(syncer::PASSWORDS) &&
          passwordManagerClient &&
          passwordManagerClient->IsSavingAndFillingEnabled(_origin) &&
          _activeFieldIsObfuscated) {
        NSString* suggestPasswordTitleString = l10n_util::GetNSString(
            IDS_IOS_MANUAL_FALLBACK_SUGGEST_STRONG_PASSWORD_WITH_DOTS);
        ManualFillActionItem* suggestPasswordItem =
            [[ManualFillActionItem alloc]
                initWithTitle:suggestPasswordTitleString
                       action:^{
                         base::RecordAction(base::UserMetricsAction(
                             "ManualFallback_Password_OpenSuggestPassword"));
                         [weakSelf.navigator openPasswordSuggestion];
                       }];
        suggestPasswordItem.accessibilityIdentifier =
            manual_fill::kSuggestPasswordAccessibilityIdentifier;
        [actions addObject:suggestPasswordItem];
      }

      if (_hasSavedPasswords) {
        NSString* otherPasswordsTitleString = l10n_util::GetNSString(
            IDS_IOS_MANUAL_FALLBACK_SELECT_PASSWORD_WITH_DOTS);
        ManualFillActionItem* otherPasswordsItem = [[ManualFillActionItem alloc]
            initWithTitle:otherPasswordsTitleString
                   action:^{
                     base::RecordAction(base::UserMetricsAction(
                         "ManualFallback_Password_OpenOtherPassword"));
                     [weakSelf.navigator openAllPasswordsList];
                   }];
        otherPasswordsItem.accessibilityIdentifier =
            manual_fill::kOtherPasswordsAccessibilityIdentifier;
        [actions addObject:otherPasswordsItem];
      }
    }

    // "Manage Passwords..." is available in both configurations.
    NSString* managePasswordsTitle =
        l10n_util::GetNSString(IDS_IOS_MANUAL_FALLBACK_MANAGE_PASSWORDS);
    ManualFillActionItem* managePasswordsItem = [[ManualFillActionItem alloc]
        initWithTitle:managePasswordsTitle
               action:^{
                 base::RecordAction(base::UserMetricsAction(
                     "ManualFallback_Password_OpenManagePassword"));
                 [weakSelf.navigator openPasswordManager];
               }];
    managePasswordsItem.accessibilityIdentifier =
        manual_fill::kManagePasswordsAccessibilityIdentifier;
    [actions addObject:managePasswordsItem];

    NSString* manageSettingsTitle =
        l10n_util::GetNSString(IDS_IOS_MANUAL_FALLBACK_MANAGE_SETTINGS);
    ManualFillActionItem* manageSettingsItem = [[ManualFillActionItem alloc]
        initWithTitle:manageSettingsTitle
               action:^{
                 base::RecordAction(base::UserMetricsAction(
                     "ManualFallback_Password_OpenManageSettings"));
                 [weakSelf.navigator openPasswordSettings];
               }];
    manageSettingsItem.accessibilityIdentifier =
        manual_fill::kManageSettingsAccessibilityIdentifier;

    [actions addObject:manageSettingsItem];

    [self.consumer presentActions:actions];
  }
}

// Fetches all Password Forms related to the given list of saved credentials.
- (std::vector<PasswordForm>)passwordFormsFromCredentials:
    (const std::vector<password_manager::CredentialUIEntry>&)credentials {
  std::vector<PasswordForm> passwordforms;
  passwordforms.reserve(credentials.size());

  for (const auto& credential : credentials) {
    std::vector<PasswordForm> correspondingPasswordForms =
        password_manager::ToPasswordForms(
            _savedPasswordsPresenter->GetCorrespondingStoredCredentials(
                credential));
    passwordforms.insert(passwordforms.end(),
                         correspondingPasswordForms.begin(),
                         correspondingPasswordForms.end());
  }
  return passwordforms;
}

// Creates manual fill credentials from a list of password forms, and returns
// every credential paired with the password form it was created from.
- (std::vector<ManualFillCredentialAndPasswordForm>)
    createManualFillCredentialsFromPasswordForms:
        (std::vector<PasswordForm>)passwordForms {
  std::vector<ManualFillCredentialAndPasswordForm> credentials;
  for (const auto& passwordForm : passwordForms) {
    ManualFillCredential* manualFillCredential =
        [[ManualFillCredential alloc] initWithPasswordForm:passwordForm
                                                  isBackup:NO];

    // Create an additional ManualFillCredential for the backup password if
    // existing.
    std::optional<std::u16string> backupPassword =
        passwordForm.GetPasswordBackup();
    if (backupPassword) {
      PasswordForm tempPasswordForm = passwordForm;
      tempPasswordForm.password_value =
          PasswordString(std::move(backupPassword.value()));
      ManualFillCredential* backupManualFillCredential =
          [[ManualFillCredential alloc] initWithPasswordForm:tempPasswordForm
                                                    isBackup:YES];

      credentials.push_back({manualFillCredential, passwordForm});
      credentials.push_back(
          {backupManualFillCredential, std::move(passwordForm)});
    } else {
      credentials.push_back({manualFillCredential, std::move(passwordForm)});
    }
  }

  return credentials;
}

// Creates and configures a form fetcher.
- (std::unique_ptr<password_manager::FormFetcherImpl>)createFormFetcher {
  CHECK(_webState);

  const GURL URL = _origin.GetURL();
  password_manager::PasswordFormDigest formDigest(
      password_manager::PasswordForm::Scheme::kHtml,
      password_manager_util::GetSignonRealm(URL), URL);

  PasswordTabHelper* tabHelper = PasswordTabHelper::FromWebState(_webState);
  if (!tabHelper) {
    return nullptr;
  }

  password_manager::PasswordManagerClient* passwordManagerClient =
      tabHelper->GetPasswordManagerClient();

  std::unique_ptr<password_manager::FormFetcherImpl> formFetcher =
      std::make_unique<password_manager::FormFetcherImpl>(
          formDigest, passwordManagerClient,
          /*should_migrate_http_passwords=*/false);
  formFetcher->set_filter_grouped_credentials(false);

  return formFetcher;
}

// Creates a UIAction to edit a password from a UIMenu.
- (UIAction*)createMenuEditActionForPassword:(PasswordForm)password {
  MenuScenarioHistogram menuScenario =
      [self isFromAllPasswordsContext]
          ? kMenuScenarioHistogramAutofillManualFallbackAllPasswordsEntry
          : kMenuScenarioHistogramAutofillManualFallbackPasswordEntry;
  ActionFactory* actionFactory =
      [[ActionFactory alloc] initWithScenario:menuScenario];

  __weak __typeof(self) weakSelf = self;
  UIAction* editAction = [actionFactory actionToEditWithBlock:^{
    [weakSelf openPasswordDetailsInEditMode:CredentialUIEntry(password)];
  }];

  return editAction;
}

// Requests the appropriate delegate to open the details of the given credential
// in edit mode.
- (void)openPasswordDetailsInEditMode:(CredentialUIEntry)credential {
  BOOL fromAllPasswordContext = [self isFromAllPasswordsContext];
  if (fromAllPasswordContext) {
    base::RecordAction(base::UserMetricsAction(
        "ManualFallback_OtherPasswords_OverflowMenu_Edit"));
    [self.delegate manualFillCredentialsMediator:self
         didTriggerOpenPasswordDetailsInEditMode:credential];
  } else {
    base::RecordAction(
        base::UserMetricsAction("ManualFallback_Password_OverflowMenu_Edit"));
    [self.navigator openPasswordDetailsInEditModeForCredential:credential];
  }
}

- (BOOL)isFromAllPasswordsContext {
  return !self.isActionSectionEnabled;
}

// Returns whether the target frame can receive credentials: `_origin` must not
// be opaque and `_frameID` must not be empty.
- (BOOL)hasValidTargetFrame {
  return !_origin.opaque() && !_frameID.empty();
}

// Returns the WebAuthn credentials delegate of the target frame, or null if
// conditional passkey login is disabled or no frame with `_frameID` and
// `_origin` exists.
- (base::WeakPtr<password_manager::WebAuthnCredentialsDelegate>)
    webAuthnDelegateForTargetFrame {
  if (!IsConditionalPasskeyLoginEnabled() || !_webState ||
      ![self hasValidTargetFrame]) {
    return nullptr;
  }

  web::WebFramesManager* framesManager =
      autofill::AutofillJavaScriptFeature::GetInstance()->GetWebFramesManager(
          _webState);
  web::WebFrame* frame =
      framesManager ? framesManager->GetFrameWithId(_frameID) : nullptr;
  if (!frame || !frame->GetSecurityOrigin().IsSameOriginWith(_origin)) {
    return nullptr;
  }

  return webauthn::IOSWebAuthnCredentialsDelegateFactory::GetFactory(_webState)
      ->GetDelegateForFrameId(_frameID)
      ->AsWeakPtr();
}

// Cancels any pending passkeys-ready notification and subscribes to the
// current `_webAuthnDelegate` if its passkeys are not yet ready.
- (void)subscribeToPasskeysReadyIfNeeded {
  _passkeysReadyCallback.Cancel();
  if (!_webAuthnDelegate || _webAuthnDelegate->GetPasskeys().has_value()) {
    return;
  }
  __weak __typeof(self) weakSelf = self;
  _passkeysReadyCallback.Reset(base::BindOnce(^{
    [weakSelf postDataToConsumer];
  }));
  _webAuthnDelegate->RequestNotificationWhenPasskeysReady(
      _passkeysReadyCallback.callback());
}

// Returns YES if credentials held by this mediator can be injected into the
// currently active web frame.
- (BOOL)canInjectCredentialsForActiveFrame {
  id<ManualFillContentInjector> contentInjector = self.contentInjector;
  if (![self hasValidTargetFrame] || !contentInjector) {
    return NO;
  }

  const Origin activeOrigin = [contentInjector activeWebFrameOrigin];
  const std::string activeFrameID = [contentInjector activeWebFrameID];
  if (!activeOrigin.IsSameOriginWith(_origin) || activeFrameID != _frameID) {
    return NO;
  }

  // All Passwords is not origin-fetched, so `credentialsWereFetched` only gates
  // site-scoped credentials.
  return [self isFromAllPasswordsContext] || self.credentialsWereFetched;
}

- (void)removePasskeyModelObserver {
  if (_passkeyModelObserver) {
    _passkeyModelObserver.reset();
    _passkeyModel = nullptr;
  }
}

#pragma mark - Setters

- (void)setConsumer:(id<ManualFillPasswordConsumer>)consumer {
  if (consumer == _consumer) {
    return;
  }
  _consumer = consumer;
  _hasPresentedPasskeys = NO;
  [self postDataToConsumer];
}

- (void)setSavedPasswordsPresenter:
    (password_manager::SavedPasswordsPresenter*)savedPasswordsPresenter {
  if (_savedPasswordsPresenter == savedPasswordsPresenter) {
    return;
  }

  _savedPasswordsPresenter = savedPasswordsPresenter;
  _savedPasswordsPresenterObserver =
      std::make_unique<SavedPasswordsPresenterObserverBridge>(
          self, _savedPasswordsPresenter);
}

// Sets `_formFetcher` and its consumer `_formFetcherConsumer`.
- (void)setFormFetcher:
    (std::unique_ptr<password_manager::FormFetcher>)formFetcher {
  if (_formFetcher && _formFetcherConsumer) {
    _formFetcher->RemoveConsumer(_formFetcherConsumer.get());
  }
  _formFetcherConsumer.reset();
  _formFetcher = std::move(formFetcher);
  if (_formFetcher) {
    _formFetcherConsumer =
        std::make_unique<FormFetcherConsumerBridge>(self, _formFetcher.get());
  }
}

// Returns the shown origin for `credential` if it is a grouped match requiring
// confirmation, or `nil` otherwise.
- (NSString*)groupedPasswordOriginForCredential:
    (ManualFillCredential*)credential {
  for (const auto& entry : _credentials) {
    if (entry.manual_fill_credential == credential) {
      if (entry.password_form.match_type.has_value() &&
          password_manager_util::GetMatchType(entry.password_form) ==
              password_manager_util::GetLoginMatchType::kGrouped &&
          base::FeatureList::IsEnabled(
              kIOSManualFillGroupedPasswordConfirmation)) {
        return base::SysUTF8ToNSString(password_manager::GetShownOrigin(
            CredentialUIEntry(entry.password_form)));
      }
      return nil;
    }
  }
  return nil;
}

#pragma mark - ManualFillPasswordCellMutator

- (void)didTapUsernameChipForCredential:(ManualFillCredential*)credential {
  CHECK(credential);
  if (![self canInjectCredentialsForActiveFrame]) {
    if ([self isFromAllPasswordsContext]) {
      [self.delegate manualFillCredentialsMediatorWantsToBeDismissed:self];
    }
    return;
  }
  id<ManualFillContentInjector> contentInjector = self.contentInjector;
  BOOL fromAllPasswordsContext = [self isFromAllPasswordsContext];
  base::RecordAction(
      base::UserMetricsAction("ManualFallback_Password_SelectUsername"));
  [self.delegate manualFillCredentialsMediatorWillInjectContent:self];
  [contentInjector userDidPickContent:credential.username
                        passwordField:NO
                        requiresHTTPS:NO
                      jumpToNextField:YES
                    requiresSameFrame:fromAllPasswordsContext];
}

- (void)didTapPasswordChipForCredential:(ManualFillCredential*)credential {
  CHECK(credential);
  if (![self canInjectCredentialsForActiveFrame]) {
    if ([self isFromAllPasswordsContext]) {
      [self.delegate manualFillCredentialsMediatorWantsToBeDismissed:self];
    }
    return;
  }
  id<ManualFillContentInjector> contentInjector = self.contentInjector;
  if (![contentInjector canUserInjectInPasswordField:YES requiresHTTPS:YES]) {
    return;
  }
  BOOL fromAllPasswordsContext = [self isFromAllPasswordsContext];
  const Origin targetOrigin = _origin;
  const std::string targetFrameID = _frameID;
  __weak id<ManualFillContentInjector> weakInjector = contentInjector;
  ProceduralBlock fillPassword = ^{
    id<ManualFillContentInjector> strongInjector = weakInjector;
    if (!strongInjector) {
      return;
    }
    if (![strongInjector activeWebFrameOrigin].IsSameOriginWith(targetOrigin) ||
        [strongInjector activeWebFrameID] != targetFrameID) {
      return;
    }
    base::RecordAction(base::UserMetricsAction(
        credential.isBackupCredential
            ? "ManualFallback_Password_SelectBackupPassword"
            : "ManualFallback_Password_SelectPassword"));
    [strongInjector userDidPickContent:credential.password
                         passwordField:YES
                         requiresHTTPS:YES
                       jumpToNextField:YES
                     requiresSameFrame:fromAllPasswordsContext];
  };
  if (NSString* passwordOrigin =
          [self groupedPasswordOriginForCredential:credential]) {
    [self.navigator showGroupedPasswordConfirmationForOrigin:passwordOrigin
                                                  completion:fillPassword];
    return;
  }
  [self.delegate manualFillCredentialsMediatorWillInjectContent:self];
  fillPassword();
}

- (void)didTapAutofillFormButtonForCredential:(ManualFillCredential*)credential
                                    cellIndex:(NSInteger)cellIndex {
  CHECK(credential);
  CHECK_GE(cellIndex, 0);
  if (![self canInjectCredentialsForActiveFrame]) {
    if ([self isFromAllPasswordsContext]) {
      [self.delegate manualFillCredentialsMediatorWantsToBeDismissed:self];
    }
    return;
  }
  id<ManualFillContentInjector> contentInjector = self.contentInjector;
  NSString* passwordOrigin =
      [self groupedPasswordOriginForCredential:credential];
  // Don't prompt if injection isn't allowed. Non-grouped or flag-disabled fills
  // fall through and are checked during form autofill.
  if (passwordOrigin && ![contentInjector canUserInjectInPasswordField:NO
                                                         requiresHTTPS:YES]) {
    return;
  }
  BOOL fromAllPasswordsContext = [self isFromAllPasswordsContext];
  const Origin targetOrigin = _origin;
  const std::string targetFrameID = _frameID;
  __weak id<ManualFillContentInjector> weakInjector = contentInjector;
  ProceduralBlock autofillForm = ^{
    id<ManualFillContentInjector> strongInjector = weakInjector;
    if (!strongInjector) {
      return;
    }
    if (![strongInjector activeWebFrameOrigin].IsSameOriginWith(targetOrigin) ||
        [strongInjector activeWebFrameID] != targetFrameID) {
      return;
    }
    LogAutofillFormButtonTappedMetrics(
        fromAllPasswordsContext, credential.isBackupCredential, cellIndex);
    [strongInjector autofillFormWithCredential:credential
                                  shouldReauth:!fromAllPasswordsContext
                             requiresSameFrame:fromAllPasswordsContext];
  };
  if (passwordOrigin) {
    [self.navigator showGroupedPasswordConfirmationForOrigin:passwordOrigin
                                                  completion:autofillForm];
    return;
  }
  [self.delegate manualFillCredentialsMediatorWillInjectContent:self];
  autofillForm();
}

#pragma mark - TableViewFaviconDataSource

- (void)faviconForPageURL:(CrURL*)URL
               completion:(void (^)(FaviconAttributes* attributes,
                                    bool cached))completion {
  DCHECK(completion);
  if (!_faviconLoader) {
    return;
  }
  _faviconLoader->FaviconForPageUrlOrHost(URL.gurl, gfx::kFaviconSize,
                                          completion);
}

#pragma mark - FormActivityObserver

- (void)webState:(web::WebState*)webState
    didRegisterFormActivity:(const autofill::FormActivityParams&)params
                    inFrame:(web::WebFrame*)frame {
  DCHECK_EQ(_webState, webState);
  CHECK(frame);

  // Ignore untrusted synthetic focus events so page scripts cannot alter which
  // frame's credentials are displayed.
  if (params.type != autofill::FormActivityParams::ActivityType::kFocus ||
      !params.has_user_gesture) {
    return;
  }

  // All Passwords stays pinned to the frame confirmed by the user.
  if ([self isFromAllPasswordsContext]) {
    return;
  }

  const Origin frameOrigin = frame->GetSecurityOrigin();
  const std::string frameID = frame->GetFrameId();
  const BOOL isFieldObfuscated =
      params.field_type == autofill::FormActivityParams::FieldType::kObfuscated;
  const BOOL originChanged =
      frameOrigin.opaque()
          ? !_origin.opaque()
          : (!frameOrigin.IsSameOriginWith(_origin) || _frameID.empty());
  if (originChanged) {
    _origin = frameOrigin;
    _frameID = frameID;
    _activeFieldIsObfuscated = isFieldObfuscated;
    _credentials.clear();
    self.credentialsWereFetched = NO;
    [self setFormFetcher:nullptr];
    [self fetchPasswordsForOrigin];
    if (!self.credentialsWereFetched) {
      _hasPresentedPasskeys = NO;
      [self.consumer clearCredentials];
      [self postActionsToConsumer];
    }
    return;
  }

  // Passwords are fetched per origin, so focusing another same-origin frame
  // only retargets `_frameID` and its passkey delegate.
  if (_frameID != frameID) {
    const BOOL hadPasskeys = _hasPresentedPasskeys;
    _frameID = frameID;
    _webAuthnDelegate = [self webAuthnDelegateForTargetFrame];
    const BOOL hasPasskeys = _webAuthnDelegate &&
                             _webAuthnDelegate->GetPasskeys().has_value() &&
                             !_webAuthnDelegate->GetPasskeys().value()->empty();
    if (self.credentialsWereFetched && (hadPasskeys || hasPasskeys)) {
      [self postCredentialsToConsumer];
    }
    [self subscribeToPasskeysReadyIfNeeded];
  }

  if (_activeFieldIsObfuscated != isFieldObfuscated) {
    _activeFieldIsObfuscated = isFieldObfuscated;
    [self postActionsToConsumer];
  }
}

#pragma mark - CRWWebStateObserver

- (void)webStateDestroyed:(web::WebState*)webState {
  DCHECK_EQ(_webState, webState);
  if (_webState) {
    if (_webStateObserverBridge) {
      _webState->RemoveObserver(_webStateObserverBridge.get());
    }
    _webState = nullptr;
  }
  [self removePasskeyModelObserver];
  _webStateObserverBridge.reset();
  _formActivityObserverBridge.reset();
}

#pragma mark - SavedPasswordsPresenterBridge

- (void)savedPasswordsDidChange {
  [self fetchAllPasswords];
}

#pragma mark - PasswordCounterObserver

- (void)passwordCounterChanged:(size_t)totalPasswords {
  if (_hasSavedPasswords == (totalPasswords > 0)) {
    return;
  }

  _hasSavedPasswords = totalPasswords;
  [self postActionsToConsumer];
}

#pragma mark - FormFetcherConsumer

- (void)fetchDidComplete {
  // Fetch the passwords.
  std::vector<PasswordForm> passwordFormVector;
  for (const auto& cred : _formFetcher->GetBestMatches()) {
    passwordFormVector.push_back(password_manager::ToPasswordForm(cred));
  }
  _credentials = [self
      createManualFillCredentialsFromPasswordForms:std::move(
                                                       passwordFormVector)];

  // Pass the credentials to the consumer.
  self.credentialsWereFetched = YES;
  [self postDataToConsumer];
}

#pragma mark - PasskeyModelObserverDelegate

- (void)passkeyModelDidChange {
  // TODO(crbug.com/511161545): Determine if we need to refresh all data or just
  // credentials.
}

- (void)passkeyModelIsReady:(webauthn::PasskeyModel*)passkeyModel {
  // TODO(crbug.com/511161545): Determine if we need to refresh all data or just
  // credentials.
}

- (void)passKeyModelShuttingDown:(webauthn::PasskeyModel*)passkeyModel {
  [self removePasskeyModelObserver];
}

@end
