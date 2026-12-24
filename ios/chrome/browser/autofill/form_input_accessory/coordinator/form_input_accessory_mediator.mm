// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/autofill/form_input_accessory/coordinator/form_input_accessory_mediator.h"

#import <optional>
#import <string>

#import "base/apple/foundation_util.h"
#import "base/check.h"
#import "base/check_op.h"
#import "base/containers/fixed_flat_set.h"
#import "base/containers/flat_map.h"
#import "base/feature_list.h"
#import "base/functional/bind.h"
#import "base/ios/block_types.h"
#import "base/ios/ios_util.h"
#import "base/location.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "base/metrics/histogram_functions.h"
#import "base/not_fatal_until.h"
#import "base/notreached.h"
#import "base/numerics/safe_conversions.h"
#import "base/strings/string_util.h"
#import "base/strings/sys_string_conversions.h"
#import "base/task/sequenced_task_runner.h"
#import "base/time/time.h"
#import "base/unguessable_token.h"
#import "components/autofill/core/browser/data_manager/addresses/address_data_manager.h"
#import "components/autofill/core/browser/data_manager/payments/payments_data_manager.h"
#import "components/autofill/core/browser/data_manager/personal_data_manager.h"
#import "components/autofill/core/browser/data_model/addresses/autofill_profile.h"
#import "components/autofill/core/browser/data_model/payments/credit_card.h"
#import "components/autofill/core/browser/filling/filling_product.h"
#import "components/autofill/core/browser/metrics/autofill_metrics.h"
#import "components/autofill/core/browser/suggestions/suggestion_hiding_reason.h"
#import "components/autofill/core/common/unique_ids.h"
#import "components/autofill/ios/browser/autofill_agent.h"
#import "components/autofill/ios/browser/autofill_suggestion_controller_ios.h"
#import "components/autofill/ios/browser/autofill_suggestion_controller_observer_bridge.h"
#import "components/autofill/ios/browser/autofill_util.h"
#import "components/autofill/ios/browser/form_suggestion.h"
#import "components/autofill/ios/browser/form_suggestion_conversion.h"
#import "components/autofill/ios/browser/form_suggestion_provider.h"
#import "components/autofill/ios/browser/personal_data_manager_observer_bridge.h"
#import "components/autofill/ios/common/features.h"
#import "components/autofill/ios/form_util/form_activity_observer_bridge.h"
#import "components/autofill/ios/form_util/form_activity_params.h"
#import "components/feature_engagement/public/tracker.h"
#import "components/omnibox/browser/omnibox_pref_names.h"
#import "components/password_manager/core/browser/password_form.h"
#import "components/password_manager/core/browser/password_string.h"
#import "components/password_manager/core/browser/ui/credential_ui_entry.h"
#import "components/password_manager/ios/password_suggestion_helper.h"
#import "components/password_manager/ios/shared_password_controller.h"
#import "components/prefs/pref_service.h"
#import "components/webauthn/ios/ios_webauthn_credentials_delegate.h"
#import "components/webauthn/ios/ios_webauthn_credentials_delegate_factory.h"
#import "components/webauthn/ios/passkey_suggestion_utils.h"
#import "ios/chrome/app/tests_hook.h"
#import "ios/chrome/browser/autofill/form_input_accessory/coordinator/form_input_accessory_mediator_handler.h"
#import "ios/chrome/browser/autofill/form_input_accessory/coordinator/form_suggestion_early_tap_guard.h"
#import "ios/chrome/browser/autofill/form_input_accessory/public/form_input_accessory_chromium_text_data.h"
#import "ios/chrome/browser/autofill/form_input_accessory/ui/form_input_accessory_consumer.h"
#import "ios/chrome/browser/autofill/form_input_accessory/ui/form_suggestion_view.h"
#import "ios/chrome/browser/autofill/model/autofill_tab_helper.h"
#import "ios/chrome/browser/autofill/model/bottom_sheet/autofill_bottom_sheet_observer_bridge.h"
#import "ios/chrome/browser/autofill/model/bottom_sheet/autofill_bottom_sheet_tab_helper.h"
#import "ios/chrome/browser/autofill/model/features.h"
#import "ios/chrome/browser/autofill/model/form_input_accessory_view_handler.h"
#import "ios/chrome/browser/autofill/model/form_input_suggestions_provider.h"
#import "ios/chrome/browser/autofill/model/form_suggestion_default_icons.h"
#import "ios/chrome/browser/autofill/model/form_suggestion_tab_helper.h"
#import "ios/chrome/browser/autofill/ui_bundled/chrome_autofill_client_ios.h"
#import "ios/chrome/browser/default_browser/model/default_browser_interest_signals.h"
#import "ios/chrome/browser/passwords/model/password_counter_delegate_bridge.h"
#import "ios/chrome/browser/passwords/model/password_tab_helper.h"
#import "ios/chrome/browser/shared/coordinator/chrome_coordinator/chrome_coordinator.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/prefs/pref_backed_boolean.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list_observer_bridge.h"
#import "ios/chrome/browser/shared/public/commands/security_alert_commands.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/common/credential_provider/net_util.h"
#import "ios/chrome/common/ui/elements/form_input_accessory_view.h"
#import "ios/chrome/common/ui/reauthentication/reauthentication_event.h"
#import "ios/chrome/common/ui/reauthentication/reauthentication_protocol.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/web/common/url_scheme_util.h"
#import "ios/web/public/js_messaging/web_frame.h"
#import "ios/web/public/navigation/navigation_context.h"
#import "ios/web/public/web_state.h"
#import "ios/web/public/web_state_observer_bridge.h"
#import "ui/base/device_form_factor.h"
#import "ui/base/l10n/l10n_util_mac.h"
#import "url/gurl.h"

using ActivityType = autofill::FormActivityParams::ActivityType;
using autofill::AutofillSuggestionControllerIOS;
using autofill::Suggestion;
using autofill::SuggestionType;
using base::UmaHistogramEnumeration;

namespace {

// Identifies the form field that last received a valid focus or typing event.
struct FocusedField {
  std::string frame_id;
  autofill::FieldRendererId field_renderer_id;
};

// Returns whether the input field type triggers the keyboard to open. If the
// field type isn't recognized, it returns the provided default value.
bool InputTriggersKeyboard(autofill::FormActivityParams::FieldType field_type,
                           bool default_value) {
  if (field_type == autofill::FormActivityParams::FieldType::kContentEditable) {
    return base::FeatureList::IsEnabled(kAutofillSupportContentEditableIos);
  }
  static const auto triggers_keyboard =
      base::MakeFixedFlatSet<autofill::FormActivityParams::FieldType>({
          autofill::FormActivityParams::FieldType::kEmail,
          autofill::FormActivityParams::FieldType::kNumber,
          autofill::FormActivityParams::FieldType::kObfuscated,
          autofill::FormActivityParams::FieldType::kSearch,
          autofill::FormActivityParams::FieldType::kTel,
          autofill::FormActivityParams::FieldType::kText,
          autofill::FormActivityParams::FieldType::kUrl,
          autofill::FormActivityParams::FieldType::kWeek,
      });
  static const auto no_keyboard =
      base::MakeFixedFlatSet<autofill::FormActivityParams::FieldType>({
          autofill::FormActivityParams::FieldType::kButton,
          autofill::FormActivityParams::FieldType::kCheckbox,
          autofill::FormActivityParams::FieldType::kColor,
          autofill::FormActivityParams::FieldType::kDate,
          autofill::FormActivityParams::FieldType::kDateTimeLocal,
          autofill::FormActivityParams::FieldType::kFile,
          autofill::FormActivityParams::FieldType::kHidden,
          autofill::FormActivityParams::FieldType::kImage,
          autofill::FormActivityParams::FieldType::kMonth,
          autofill::FormActivityParams::FieldType::kRadio,
          autofill::FormActivityParams::FieldType::kRange,
          autofill::FormActivityParams::FieldType::kReset,
          autofill::FormActivityParams::FieldType::kSubmit,
          autofill::FormActivityParams::FieldType::kTime,
      });

  if (triggers_keyboard.contains(field_type)) {
    return true;
  }

  if (no_keyboard.contains(field_type)) {
    return false;
  }

  return default_value;
}

// Returns true if refreshing suggestions is allowed.
bool IsSuggestionRefreshAllowed() {
  // Do not allow suggestion refresh in the background when throttling is
  // enabled.
  return base::FeatureList::IsEnabled(
             kThrottleFormInputAccessorySuggestionRefresh)
             ? UIApplication.sharedApplication.applicationState !=
                   UIApplicationStateBackground
             : true;
}

// Returns true if keyboard accessory state and form activity event handling
// are scoped to the active focused field.
bool IsScopeFormActivityToFocusedFieldEnabled() {
  return base::FeatureList::IsEnabled(
      kAutofillScopeFormActivityToFocusedFieldIos);
}

// Delay before posting the VoiceOver acceptance announcement so standard
// VoiceOver utterances aren't interrupted.
constexpr base::TimeDelta kA11yAnnouncementQueueDelay = base::Seconds(1);

// Returns true if `controller` is showing suggestions for the field of
// `params`.
bool IsShowingSuggestionsForField(
    const AutofillSuggestionControllerIOS& controller,
    const autofill::FormActivityParams& params) {
  if (!controller.is_showing()) {
    return false;
  }
  std::optional<base::UnguessableToken> frame_token =
      autofill::DeserializeJavaScriptFrameId(params.frame_id);
  return frame_token &&
         controller.field_id() ==
             autofill::FieldGlobalId(autofill::LocalFrameToken(*frame_token),
                                     params.field_renderer_id);
}

// Returns the active protection window duration, using the test hook override
// when configured.
base::TimeDelta EffectiveIgnoreEarlyTapsDuration() {
  return tests_hook::GetOverrideIgnoreEarlyTapsOnSuggestionsDuration().value_or(
      kIgnoreEarlyTapsOnSuggestionsDuration);
}

// Returns true if `params` and `frame_id` / `field_id` identify the same field
// (case-insensitive on JavaScript frame tokens).
bool IsSameField(const autofill::FormActivityParams& params,
                 const std::string& frame_id,
                 autofill::FieldRendererId field_id) {
  if (field_id.is_null() || frame_id.empty()) {
    return false;
  }
  return params.field_renderer_id == field_id &&
         base::EqualsCaseInsensitiveASCII(params.frame_id, frame_id);
}

// Returns true if `product` is backed by `PersonalDataManager`.
bool IsPersonalDataManagerProduct(autofill::FillingProduct product) {
  switch (product) {
    case autofill::FillingProduct::kAddress:
    case autofill::FillingProduct::kCreditCard:
    case autofill::FillingProduct::kIban:
    case autofill::FillingProduct::kMerchantPromoCode:
      return true;
    case autofill::FillingProduct::kNone:
    case autofill::FillingProduct::kAutocomplete:
    case autofill::FillingProduct::kPassword:
    case autofill::FillingProduct::kCompose:
    case autofill::FillingProduct::kAutofillAi:
    case autofill::FillingProduct::kLoyaltyCard:
    case autofill::FillingProduct::kIdentityCredential:
    case autofill::FillingProduct::kDataList:
    case autofill::FillingProduct::kOneTimePassword:
    case autofill::FillingProduct::kPasskey:
      return false;
  }
  NOTREACHED();
}

// Cached pulled password suggestions for the last seen field (Stage 1 only).
struct CachedPasswordSuggestions {
  NSArray<FormSuggestion*>* suggestions = nil;
  __weak id<FormInputSuggestionsProvider> provider = nil;
  std::string frame_id;
  autofill::FieldRendererId field_id;
};

}  // namespace

@interface FormInputAccessoryMediator () <AutofillBottomSheetObserving,
                                          AutofillSuggestionControllerObserving,
                                          BooleanObserver,
                                          CRWWebStateObserver,
                                          FormActivityObserver,
                                          FormInputAccessoryViewDelegate,
                                          PasswordCounterObserver,
                                          PersonalDataManagerObserver,
                                          WebStateListObserving>

// The main consumer for this mediator.
@property(nonatomic, weak) id<FormInputAccessoryConsumer> consumer;

// The handler for this object.
@property(nonatomic, weak) id<FormInputAccessoryMediatorHandler> handler;

// The object that manages the currently-shown custom accessory view.
@property(nonatomic, weak) id<FormInputSuggestionsProvider> currentProvider;

// The form input handler. This is in charge of form navigation.
@property(nonatomic, strong)
    FormInputAccessoryViewHandler* formNavigationHandler;

// The object that provides suggestions while filling forms.
@property(nonatomic, weak) id<FormInputSuggestionsProvider> provider;

// YES if the latest form activity was made in a form that supports the
// accessory.
@property(nonatomic, assign) BOOL validActivityForAccessoryView;

// Reauthentication Module used for re-authentication.
@property(nonatomic, strong) id<ReauthenticationProtocol>
    reauthenticationModule;

// Used to present alerts.
@property(nonatomic, weak) id<SecurityAlertCommands> securityAlertHandler;

@end

@implementation FormInputAccessoryMediator {
  // The WebStateList this instance is observing in order to update the
  // active WebState.
  raw_ptr<WebStateList> _webStateList;

  // Personal data manager to be observed.
  raw_ptr<autofill::PersonalDataManager> _personalDataManager;

  // C++ to ObjC bridge for PersonalDataManagerObserver.
  std::unique_ptr<autofill::PersonalDataManagerObserverBridge>
      _personalDataManagerObserver;

  // Bridge to observe the web state list from Objective-C.
  std::unique_ptr<WebStateListObserverBridge> _webStateListObserver;

  // Bridge to observe the web state from Objective-C.
  std::unique_ptr<web::WebStateObserverBridge> _webStateObserverBridge;

  // The observer for number of passwords in the stores.
  std::unique_ptr<PasswordCounterDelegateBridge> _passwordCounter;

  // Bridge to observe form activity in `_webState`.
  std::unique_ptr<autofill::FormActivityObserverBridge>
      _formActivityObserverBridge;

  // Bridge for the AutofillBottomSheetObserver.
  std::unique_ptr<autofill::AutofillBottomSheetObserverBridge>
      _autofillBottomSheetObserverBridge;

  // Whether suggestions have previously been shown.
  BOOL _suggestionsHaveBeenShown;

  // The last seen valid params of a form before retrieving suggestions. Or
  // empty if `_hasLastSeenParams` is NO.
  autofill::FormActivityParams _lastSeenParams;

  // If YES `_lastSeenParams` is valid.
  BOOL _hasLastSeenParams;

  // The form field that last received a valid focus or typing event, or
  // `std::nullopt` when no field is focused.
  std::optional<FocusedField> _focusedField;

  // True if the field of `_lastSeenParams` was blurred.
  BOOL _lastSeenFieldBlurred;

  // True if a payments or scan-card bottom sheet is being presented for
  // `_lastSeenParams`, so the first deferred `kBlur` emitted by
  // `bottom_sheet.ts` is ignored.
  BOOL _hasPendingBottomSheetBlur;

  // True if a programmatic refocus already inherited
  // `_lastSeenParams.has_user_gesture`, preventing consecutive gestureless
  // refocuses from chaining.
  BOOL _consumedRefocusUserGestureOverride;

  // Pref tracking if bottom omnibox is enabled.
  PrefBackedBoolean* _bottomOmniboxEnabled;

  // Whether the keyboard height change notifications are enabled.
  BOOL _keyboardHeightChangeNotificationsEnabled;

  // True while `reloadInputViews` runs on the first responder to guard against
  // synchronous recursive `UIKeyboardWillShowNotification` re-renders.
  BOOL _reloadingInputViews;

  // The current FormSuggestionProvider that matches the current suggestions.
  // Set to nil if there are no current suggestions.
  __weak id<FormSuggestionProvider> _currentSuggestionProvider;

  // Whether the mediator has been disconnected.
  BOOL _isDisconnected;
  // The WebState this instance is observing. Can be null.
  raw_ptr<web::WebState> _webState;

  // Feature engagement tracker for notifying promo events.
  raw_ptr<feature_engagement::Tracker> _engagementTracker;

  // ID of the latest query to get suggestions. Using a uint to handle overflow
  // which will realistically never happen, but just in case.
  uint _latestQueryId;

  // Bridge observing the `AutofillSuggestionControllerIOS` of `_webState`.
  // Only set when the BAM suggestion flow is enabled.
  std::unique_ptr<autofill::AutofillSuggestionControllerObserverBridge>
      _suggestionControllerObserverBridge;

  // Pulled password suggestions cached for the last seen field.
  std::optional<CachedPasswordSuggestions> _cachedPasswordSuggestions;

  // Session ID for which shown side effects (Default Browser FET signal and
  // suggestion IPH) already ran, avoiding duplicates on re-render.
  std::optional<autofill::AutofillClient::SuggestionUiSessionId>
      _lastNotifiedSuggestionUiSessionId;

  // Guard ignoring early taps right after suggestions appear or change.
  // TODO(crbug.com/580920448): Delegate to `AutofillSuggestionControllerIOS`
  // once it owns keyboard accessory suggestions, and remove this guard once
  // legacy providers are retired.
  std::optional<FormSuggestionEarlyTapGuard> _earlyTapGuard;

  // Touch-down timestamps keyed by suggestion index so completion metrics and
  // guard checks measure physical touch-down without exposing time to views.
  base::flat_map<NSInteger, base::TimeTicks> _touchBeganTimesByIndex;

  // Optional test override for `UIAccessibilityPostNotification`.
  void (^_accessibilityNotificationPoster)(UIAccessibilityNotifications, id);
}

- (instancetype)
          initWithConsumer:(id<FormInputAccessoryConsumer>)consumer
                   handler:(id<FormInputAccessoryMediatorHandler>)handler
              webStateList:(WebStateList*)webStateList
       personalDataManager:(autofill::PersonalDataManager*)personalDataManager
      profilePasswordStore:
          (scoped_refptr<password_manager::PasswordStoreInterface>)
              profilePasswordStore
      accountPasswordStore:
          (scoped_refptr<password_manager::PasswordStoreInterface>)
              accountPasswordStore
      securityAlertHandler:(id<SecurityAlertCommands>)securityAlertHandler
    reauthenticationModule:(id<ReauthenticationProtocol>)reauthenticationModule
         engagementTracker:(feature_engagement::Tracker*)engagementTracker {
  self = [super init];
  if (self) {
    if (IsFormInputAccessoryIgnoreEarlyTapsEnabled()) {
      _earlyTapGuard.emplace(EffectiveIgnoreEarlyTapsDuration());
    }
    _consumer = consumer;
    _consumer.navigationDelegate = self;
    _handler = handler;
    if (webStateList) {
      _webStateList = webStateList;
      _webStateListObserver =
          std::make_unique<WebStateListObserverBridge>(self);
      _webStateList->AddObserver(_webStateListObserver.get());
      web::WebState* webState = webStateList->GetActiveWebState();
      if (webState) {
        _webState = webState;
        FormSuggestionTabHelper* tabHelper =
            FormSuggestionTabHelper::FromWebState(webState);
        if (tabHelper) {
          _provider = tabHelper->GetAccessoryViewProvider();
        }
        _formActivityObserverBridge =
            std::make_unique<autofill::FormActivityObserverBridge>(_webState,
                                                                   self);
        _autofillBottomSheetObserverBridge =
            std::make_unique<autofill::AutofillBottomSheetObserverBridge>(
                self, AutofillBottomSheetTabHelper::FromWebState(webState));
        _webStateObserverBridge =
            std::make_unique<web::WebStateObserverBridge>(self);
        webState->AddObserver(_webStateObserverBridge.get());
        [self observeSuggestionController];
      }
    }
    _formNavigationHandler = [[FormInputAccessoryViewHandler alloc] init];
    _formNavigationHandler.webState = _webState;

    NSNotificationCenter* defaultCenter = [NSNotificationCenter defaultCenter];
    [defaultCenter addObserver:self
                      selector:@selector(keyboardWillShow:)
                          name:UIKeyboardWillShowNotification
                        object:nil];
    [defaultCenter addObserver:self
                      selector:@selector(keyboardWillChangeFrame:)
                          name:UIKeyboardWillChangeFrameNotification
                        object:nil];
    [defaultCenter addObserver:self
                      selector:@selector(textInputModeDidChange:)
                          name:UITextInputCurrentInputModeDidChangeNotification
                        object:nil];

    // In BVC unit tests the password store doesn't exist. Skip creating the
    // counter.
    // TODO:(crbug.com/878388) Remove this workaround.
    if (profilePasswordStore) {
      _passwordCounter = std::make_unique<PasswordCounterDelegateBridge>(
          self, profilePasswordStore.get(), accountPasswordStore.get());
    }
    if (personalDataManager) {
      _personalDataManager = personalDataManager;
      _personalDataManagerObserver =
          std::make_unique<autofill::PersonalDataManagerObserverBridge>(
              _personalDataManager, self);

      // TODO:(crbug.com/845472) Add earl grey test to verify the credit card
      // button is hidden when local cards are saved and then
      // kAutofillCreditCardEnabled is changed to disabled.
      consumer.creditCardButtonHidden =
          personalDataManager->payments_data_manager().GetCreditCards().empty();

      consumer.addressButtonHidden = personalDataManager->address_data_manager()
                                         .GetProfilesToSuggest()
                                         .empty();
    } else {
      consumer.creditCardButtonHidden = YES;
      consumer.addressButtonHidden = YES;
    }
    _reauthenticationModule = reauthenticationModule;
    _securityAlertHandler = securityAlertHandler;

    // Prevent a flicker from happening by starting with valid activity. This
    // will get updated as soon as a form is interacted.
    _validActivityForAccessoryView = YES;

    _latestQueryId = 0;

    _engagementTracker = engagementTracker;

    self.suggestionsEnabled = YES;

    if (IsBottomOmniboxAvailable()) {
      _bottomOmniboxEnabled = [[PrefBackedBoolean alloc]
          initWithPrefService:GetApplicationContext()->GetLocalState()
                     prefName:omnibox::kIsOmniboxInBottomPosition];
      [_bottomOmniboxEnabled setObserver:self];
      // Initialize to the current value.
      [self booleanDidChange:_bottomOmniboxEnabled];
    }

    _currentSuggestionProvider = nil;
  }
  return self;
}

- (void)dealloc {
  // TODO(crbug.com/40272467)
  DUMP_WILL_BE_CHECK(!_formActivityObserverBridge.get());
  DUMP_WILL_BE_CHECK(!_autofillBottomSheetObserverBridge.get());
  DUMP_WILL_BE_CHECK(!_personalDataManager);
  DUMP_WILL_BE_CHECK(!_webState);
  DUMP_WILL_BE_CHECK(!_webStateList);
}

- (void)disconnect {
  _isDisconnected = YES;
  _suggestionControllerObserverBridge.reset();
  [self clearEarlyTapState];
  if (_earlyTapGuard.has_value()) {
    _earlyTapGuard->SetSurfaceVisible(false);
  }
  _formActivityObserverBridge.reset();
  _autofillBottomSheetObserverBridge.reset();
  _personalDataManagerObserver = nullptr;
  _personalDataManager = nullptr;
  _engagementTracker = nullptr;
  self.formNavigationHandler.webState = nullptr;
  if (_webState) {
    _webState->RemoveObserver(_webStateObserverBridge.get());
    _webStateObserverBridge.reset();
    _webState = nullptr;
  }
  if (_webStateList) {
    _webStateList->RemoveObserver(_webStateListObserver.get());
    _webStateListObserver.reset();
    _webStateList = nullptr;
  }
  self.provider = nil;
  [_bottomOmniboxEnabled stop];
  [_bottomOmniboxEnabled setObserver:nil];
  _bottomOmniboxEnabled = nil;
}

- (void)detachFromWebState {
  [self reset];
  self.formNavigationHandler.webState = nullptr;
  _suggestionControllerObserverBridge.reset();
  if (_webState) {
    _webState->RemoveObserver(_webStateObserverBridge.get());
    _webStateObserverBridge.reset();
    _webState = nullptr;
    _formActivityObserverBridge.reset();
    _autofillBottomSheetObserverBridge.reset();
  }
  self.provider = nil;
}

- (BOOL)lastFocusedFieldWasObfuscated {
  return _lastSeenParams.field_type ==
         autofill::FormActivityParams::FieldType::kObfuscated;
}

- (autofill::FillingProduct)currentProviderMainFillingProduct {
  return _currentSuggestionProvider.mainFillingProduct;
}

- (void)reloadFirstResponderInputViews {
  if (!_webState || !_webState->IsVisible()) {
    return;
  }

  if (base::FeatureList::IsEnabled(
          kFormInputAccessorySkipInputViewReloadInBackground) &&
      UIApplication.sharedApplication.applicationState !=
          UIApplicationStateActive) {
    return;
  }

  // Ensure the object is valid and still in a window.
  UIView* responder = GetFirstResponderView();
  if (!responder || !responder.window ||
      (_reloadingInputViews && IsAutofillBAMSuggestionFlowEnabled())) {
    return;
  }
  _reloadingInputViews = YES;
  [responder reloadInputViews];
  _reloadingInputViews = NO;
}

- (void)resetSuggestions {
  _suggestionsHaveBeenShown = NO;
  [self clearEarlyTapState];
  [self.consumer showAccessorySuggestions:@[]];
  [self updateSuggestionsIfNeeded];
}

#pragma mark - KeyboardNotification

- (void)keyboardWillShow:(NSNotification*)notification {
  _keyboardHeightChangeNotificationsEnabled = YES;

  // Skip re-rendering when the notification is posted by this mediator's own
  // `reloadInputViews` call under the BAM suggestion flow.
  if (_reloadingInputViews && IsAutofillBAMSuggestionFlowEnabled()) {
    return;
  }
  [self updateSuggestionsIfNeeded];
}

- (void)keyboardWillChangeFrame:(NSNotification*)notification {
  if (!_keyboardHeightChangeNotificationsEnabled) {
    return;
  }

  CGRect oldKeyboardRect =
      [notification.userInfo[UIKeyboardFrameBeginUserInfoKey] CGRectValue];
  CGRect newKeyboardRect =
      [notification.userInfo[UIKeyboardFrameEndUserInfoKey] CGRectValue];

  // We're only interested in quick height only changes.
  if (oldKeyboardRect.origin.x != newKeyboardRect.origin.x ||
      oldKeyboardRect.size.width != newKeyboardRect.size.width) {
    return;
  }

  [self.consumer keyboardHeightChanged:newKeyboardRect.size.height
                             oldHeight:oldKeyboardRect.size.height];
}

- (void)textInputModeDidChange:(NSNotification*)notification {
  // Disable height change notifications when they are caused by the keyboard
  // language or layout changing. They will get re-enabled in the next
  // "keyboardWillShow:" call above.
  _keyboardHeightChangeNotificationsEnabled = NO;
}

#pragma mark - AutofillBottomSheetObserving

- (void)willShowPaymentsBottomSheetWithParams:
    (const autofill::FormActivityParams&)params {
  [self clearSuggestionState];
  [self.consumer showAccessorySuggestions:@[]];
  if (params.frame_id.empty()) {
    self.validActivityForAccessoryView = NO;
    [self clearFocusedField];
    return;
  }
  // Update params in this mediator because -keyboardWillShow will be called
  // before the bottom sheet is being notified to show and that will call
  // -retrieveSuggestionsForForm with the last seen params. Depending on what
  // the current page is auto focused on, it could be the incorrect params and
  // we need to update it.
  [self updateFocusedFieldAndLastSeenParams:params frameID:params.frame_id];
  _hasPendingBottomSheetBlur = YES;
  if (!self.validActivityForAccessoryView &&
      IsAutofillBAMSuggestionFlowEnabled()) {
    self.validActivityForAccessoryView = YES;
  }
  [self updateSuggestionsIfNeeded];
}

#pragma mark - FormActivityObserver

- (void)webState:(web::WebState*)webState
    didRegisterFormActivity:(const autofill::FormActivityParams&)params
                    inFrame:(web::WebFrame*)frame {
  DCHECK_EQ(_webState, webState);

  const BOOL isBAMFlowEnabled = IsAutofillBAMSuggestionFlowEnabled();
  if (params.type == ActivityType::kBlur) {
    if (isBAMFlowEnabled && !params.input_missing) {
      [self handleBlurFormActivity:params];
    }
    return;
  }
  const BOOL scopeToFocusedField = IsScopeFormActivityToFocusedFieldEnabled();
  BOOL canSetFocusedField = NO;
  if (scopeToFocusedField) {
    // Only focus and typing (`input`, `keyup`) events are processed when
    // scoping is enabled. Ignore all other events (`form_changed`, `change`,
    // `unknown`) before mutating any state so unrelated events cannot
    // invalidate the accessory view or overwrite the target frame ID.
    const BOOL isFocusEvent = params.type == ActivityType::kFocus;
    const BOOL isTypingEvent = params.type == ActivityType::kInput ||
                               params.type == ActivityType::kKeyUp;
    if ((!isFocusEvent && !isTypingEvent) ||
        (isTypingEvent && params.input_missing)) {
      return;
    }

    using Outcome = autofill::FormInputAccessoryActivityOutcome;
    const Outcome outcome = [self evaluateFormActivityWithParams:params
                                                         inFrame:frame];
    UmaHistogramEnumeration(
        autofill::kFormInputAccessoryActivityOutcomeHistogram, outcome);
    switch (outcome) {
      case Outcome::kAcceptedFocus:
      case Outcome::kAcceptedTypingUpdatedFocus:
        canSetFocusedField = YES;
        break;
      case Outcome::kAcceptedTypingMatchedField:
        break;
      case Outcome::kUntrustedFocus:
      case Outcome::kTypingWithNullFieldId:
      case Outcome::kTypingWithoutFocusedField:
      case Outcome::kTypingForOtherFieldInFocusedFrame:
      case Outcome::kTypingFromOtherFrame:
        return;
    }
  } else if (params.type == ActivityType::kFormChanged) {
    // Ignore form_changed events to prevent gestureless form changes from
    // invalidating the accessory view or overwriting the active keyboard
    // accessory's target web frame ID.
    return;
  }

  BOOL hadValidActivity = self.validActivityForAccessoryView;
  self.validActivityForAccessoryView = NO;

  // Return early if `params` is not complete.
  if (params.input_missing) {
    return;
  }

  // Return early if the URL can't be verified.
  std::optional<GURL> pageURL = webState->GetLastCommittedURLIfTrusted();
  if (!pageURL) {
    [self reset];
    return;
  }

  // Return early, pause and reset if the url is not HTML.
  if (!web::UrlHasWebScheme(*pageURL) || !webState->ContentIsHTML()) {
    [self reset];
    return;
  }

  // Return early and reset if frame is missing or has an empty ID.
  if (!frame || frame->GetFrameId().empty()) {
    [self reset];
    return;
  }

  BOOL isDefaultViewEnabled =
      ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_PHONE;
  BOOL isSelectOne =
      params.field_type == autofill::FormActivityParams::FieldType::kSelectOne;
  BOOL isContentEditable =
      params.field_type ==
      autofill::FormActivityParams::FieldType::kContentEditable;
  self.consumer.contentEditable = isContentEditable;

  // Return early and reset if element is a picker.
  if (isSelectOne && !isDefaultViewEnabled) {
    [self reset];
    return;
  }

  self.validActivityForAccessoryView = YES;
  if (!scopeToFocusedField) {
    [self.formNavigationHandler
        setLastFocusFormActivityWebFrameID:base::SysUTF8ToNSString(
                                               frame->GetFrameId())];
  }

  if (isSelectOne && isDefaultViewEnabled) {
    if (scopeToFocusedField) {
      if (canSetFocusedField) {
        [self setFocusedFieldWithParams:params frameID:frame->GetFrameId()];
      }
      [self clearSuggestionState];
    } else {
      _suggestionsHaveBeenShown = NO;
      [self clearEarlyTapState];
    }
    [self.consumer showNavigationButtons];
    return;
  }

  // Skip retrieving suggestions for change events.
  if (!scopeToFocusedField && params.type == ActivityType::kChange) {
    return;
  }

  // Check if we need to reload input views after using an input which did not
  // require the keyboard accessory to show up, or if the accessory view was
  // previously inactive. Err on the side of calling `reloadInputViews` if the
  // input field types are unrecognized.
  // Under BAM, reload on `kFocus` for keyboard inputs (chip updates on `kInput`
  // update the attached accessory via `showAccessorySuggestions:`).
  const BOOL shouldReload =
      isBAMFlowEnabled
          ? (params.type == ActivityType::kFocus &&
             InputTriggersKeyboard(params.field_type, /*default_value=*/true))
          : ((!hadValidActivity ||
              !InputTriggersKeyboard(_lastSeenParams.field_type,
                                     /*default_value=*/false)) &&
             InputTriggersKeyboard(params.field_type, /*default_value=*/true));
  const BOOL overrideUserGesture =
      [self shouldOverrideUserGestureForFocusParams:params];
  std::optional<autofill::FormActivityParams> overriddenParams;
  if (overrideUserGesture) {
    // Preserve `has_user_gesture` on `_lastSeenParams` across one programmatic
    // refocus so subsequent refreshes keep user-gesture context without
    // chaining further gestureless refocuses.
    overriddenParams = params;
    overriddenParams->has_user_gesture = true;
  }
  const autofill::FormActivityParams& effectiveParams =
      overriddenParams ? *overriddenParams : params;
  // Update `_focusedField` and `_lastSeenParams` before reloading input views
  // because `-reloadFirstResponderInputViews` can synchronously post
  // `UIKeyboardWillShowNotification` (which reads `_lastSeenParams` and issues
  // a suggestion query) or trigger a reset, navigation, or re-entrant activity
  // that invalidates the accessory view. Bail out if re-entrancy changed the
  // active WebState, cleared params, invalidated the accessory view, or already
  // started/invalidated a suggestion query.
  if (canSetFocusedField) {
    [self updateFocusedFieldAndLastSeenParams:effectiveParams
                                      frameID:frame->GetFrameId()];
  } else {
    [self updateLastSeenParams:effectiveParams];
  }
  if (overrideUserGesture) {
    _consumedRefocusUserGestureOverride = YES;
  }
  if (shouldReload) {
    const uint queryIDBeforeReload = _latestQueryId;
    [self reloadFirstResponderInputViews];
    if (_webState != webState || !_hasLastSeenParams ||
        !self.validActivityForAccessoryView ||
        _latestQueryId != queryIDBeforeReload) {
      return;
    }
  }
  if (isBAMFlowEnabled) {
    [self renderAccessory];
  }
  [self retrieveSuggestionsForForm:effectiveParams webState:webState];
}

#pragma mark - FormInputAccessoryViewDelegate

- (void)formInputAccessoryViewDidTapNextButton:(FormInputAccessoryView*)sender {
  [self.formNavigationHandler selectNextElementWithButtonPress];
}

- (void)formInputAccessoryViewDidTapPreviousButton:
    (FormInputAccessoryView*)sender {
  [self.formNavigationHandler selectPreviousElementWithButtonPress];
}

- (void)formInputAccessoryViewDidTapCloseButton:
    (FormInputAccessoryView*)sender {
  [self.formNavigationHandler closeKeyboardWithButtonPress];
}

- (void)formInputAccessoryViewDidTapManualFillButton:
    (FormInputAccessoryView*)sender {
  [self.consumer manualFillButtonPressed:sender.manualFillButton];
}

- (void)formInputAccessoryViewDidTapPasswordManualFillButton:
    (FormInputAccessoryView*)sender {
  [self.consumer
      passwordManualFillButtonPressed:sender.passwordManualFillButton];
}

- (void)formInputAccessoryViewDidTapCreditCardManualFillButton:
    (FormInputAccessoryView*)sender {
  [self.consumer
      creditCardManualFillButtonPressed:sender.creditCardManualFillButton];
}

- (void)formInputAccessoryViewDidTapAddressManualFillButton:
    (FormInputAccessoryView*)sender {
  [self.consumer addressManualFillButtonPressed:sender.addressManualFillButton];
}

- (FormInputAccessoryViewTextData*)textDataforFormInputAccessoryView:
    (FormInputAccessoryView*)sender {
  return ChromiumAccessoryViewTextData();
}

- (void)fromInputAccessoryViewDidTapOmniboxTypingShield:
    (FormInputAccessoryView*)sender {
  [self.formNavigationHandler closeKeyboardWithOmniboxTypingShield];
}

#pragma mark - AutofillSuggestionControllerObserving

- (void)suggestionControllerDidChange:
    (AutofillSuggestionControllerIOS*)controller {
  if (_lastSeenFieldBlurred && _hasLastSeenParams && controller &&
      IsShowingSuggestionsForField(*controller, _lastSeenParams)) {
    autofill::ChromeAutofillClientIOS* client = [self chromeAutofillClient];
    if (client && controller == &client->suggestion_controller()) {
      client->HideSuggestions(autofill::SuggestionHidingReason::kEndEditing,
                              /*product=*/std::nullopt);
      return;
    }
  }
  [self renderAccessory];
}

#pragma mark - CRWWebStateObserver

- (void)webStateWasShown:(web::WebState*)webState {
  DCHECK_EQ(_webState, webState);
  [self updateSuggestionsIfNeeded];
}

- (void)webStateWasHidden:(web::WebState*)webState {
  DCHECK_EQ(_webState, webState);
  [self reset];
}

- (void)webState:(web::WebState*)webState
    didFinishNavigation:(web::NavigationContext*)navigation {
  DCHECK_EQ(_webState, webState);

  // The keyboard accessory shouldn't be reset if the finished navigation did
  // not commit or happened within the same document. If reset, the keyboard
  // accessory suggestions can suddenly disappear if a form field is still
  // focused. See crbug.com/339851686.
  if (!navigation->HasCommitted() || navigation->IsSameDocument()) {
    return;
  }
  [self reset];
}

- (void)webStateDestroyed:(web::WebState*)webState {
  DCHECK_EQ(_webState, webState);
  [self detachFromWebState];
}

#pragma mark - WebStateListObserving

- (void)didChangeWebStateList:(WebStateList*)webStateList
                       change:(const WebStateListChange&)change
                       status:(const WebStateListStatus&)status {
  if (status.active_web_state_change()) {
    [self reset];
    [self updateWithNewWebState:status.new_active_web_state];
  }
}

#pragma mark - Public

- (void)setSuggestionsEnabled:(BOOL)enabled {
  // Disable height change notifications when they are caused by the keyboard
  // getting reset. They will get re-enabled in the next "keyboardWillShow:"
  // call above.
  _keyboardHeightChangeNotificationsEnabled = NO;

  const BOOL enabledBeforeUpdate = _suggestionsEnabled;
  _suggestionsEnabled = enabled;
  const BOOL didDisableSuggestions = enabledBeforeUpdate && !enabled;
  const BOOL didEnableSuggestions = !enabledBeforeUpdate && enabled;
  if (!enabled) {
    if (didDisableSuggestions && IsAutofillBAMSuggestionFlowEnabled()) {
      if (autofill::ChromeAutofillClientIOS* client =
              [self chromeAutofillClient]) {
        client->suggestion_controller().OnSurfaceHidden();
      }
    }
    return;
  }
  if (didEnableSuggestions || !_suggestionsHaveBeenShown ||
      !base::FeatureList::IsEnabled(
          kThrottleFormInputAccessorySuggestionRefresh)) {
    // Only update suggestions if the suggestions went from disabled to
    // enabled, or if suggestions have not yet been shown.
    [self updateSuggestionsIfNeeded];
  }
}

- (BOOL)isInputAccessoryViewActive {
  // Return early if there is no WebState.
  if (!_webState) {
    return NO;
  }

  // Return early if the URL can't be verified.
  std::optional<GURL> pageURL = _webState->GetLastCommittedURLIfTrusted();
  if (!pageURL) {
    return NO;
  }

  // Return early if the url is not HTML.
  if (!web::UrlHasWebScheme(*pageURL) || !_webState->ContentIsHTML()) {
    return NO;
  }

  return self.validActivityForAccessoryView;
}

#pragma mark - Setters

- (void)setCurrentProvider:(id<FormInputSuggestionsProvider>)currentProvider {
  if (_currentProvider == currentProvider) {
    return;
  }
  [_currentProvider inputAccessoryViewControllerDidReset];
  _currentProvider = currentProvider;
  _currentProvider.formInputNavigator = self.formNavigationHandler;
}

#pragma mark - Private

- (void)updateSuggestionsIfNeeded {
  if (!_webState || !_webState->IsVisible()) {
    return;
  }
  // Re-render cached/pushed suggestions on UI events; fall through to pull
  // passwords if none exist yet for `_lastSeenParams`.
  if (IsAutofillBAMSuggestionFlowEnabled()) {
    [self renderAccessory];
    if ([self hasPasswordSuggestionsForLastSeenField] ||
        [self hasPushedSuggestionsForLastSeenField]) {
      return;
    }
  }
  if (_hasLastSeenParams && _webState &&
      !(IsAutofillBAMSuggestionFlowEnabled() && _lastSeenFieldBlurred) &&
      IsSuggestionRefreshAllowed()) {
    [self retrieveSuggestionsForForm:_lastSeenParams webState:_webState];
  }
}

// Updates the accessory mediator with the passed web state, its JS suggestion
// manager and the registered provider. If nullptr is passed it will instead
// clear those properties in the mediator.
- (void)updateWithNewWebState:(web::WebState*)webState {
  [self detachFromWebState];
  if (webState) {
    _webState = webState;
    _webStateObserverBridge =
        std::make_unique<web::WebStateObserverBridge>(self);
    webState->AddObserver(_webStateObserverBridge.get());
    _formActivityObserverBridge =
        std::make_unique<autofill::FormActivityObserverBridge>(webState, self);
    _autofillBottomSheetObserverBridge =
        std::make_unique<autofill::AutofillBottomSheetObserverBridge>(
            self, AutofillBottomSheetTabHelper::FromWebState(webState));

    FormSuggestionTabHelper* tabHelper =
        FormSuggestionTabHelper::FromWebState(webState);
    if (tabHelper) {
      self.provider = tabHelper->GetAccessoryViewProvider();
    }
    _formNavigationHandler.webState = webState;
    [self observeSuggestionController];
  } else {
    _webState = nullptr;
    self.provider = nil;
    self.consumer.contentEditable = NO;
  }
}

// Resets the current provider, the consumer view and the navigation handler. As
// well as reenables suggestions.
- (void)reset {
  [self clearSuggestionState];
  [self clearFocusedField];
  self.consumer.contentEditable = NO;
  [self.consumer showAccessorySuggestions:@[]];

  [self.handler resetFormInputView];

  self.suggestionsEnabled = YES;
}

// Asynchronously queries the providers for an accessory view. Sends it to
// the consumer if found.
- (void)retrieveSuggestionsForForm:(const autofill::FormActivityParams&)params
                          webState:(web::WebState*)webState {
  DCHECK_EQ(webState, _webState);
  DCHECK(_hasLastSeenParams);
  [self checkFocusedFieldMatchesLastSeenParams];

  __weak id<FormInputSuggestionsProvider> weakProvider = self.provider;
  __weak __typeof(self) weakSelf = self;

  // Get the query ID for this query.
  uint queryID = ++_latestQueryId;

  [weakProvider
      retrieveSuggestionsForForm:params
                        webState:_webState
        accessoryViewUpdateBlock:^(NSArray<FormSuggestion*>* suggestions,
                                   id<FormInputSuggestionsProvider> provider) {
          [weakSelf onSuggestionsRetrieved:suggestions
                                  provider:provider
                                   queryID:queryID];
        }];
}

// Handles retrieved suggestions for the given `queryID`.
- (void)onSuggestionsRetrieved:(NSArray<FormSuggestion*>*)suggestions
                      provider:(id<FormInputSuggestionsProvider>)provider
                       queryID:(uint)queryID {
  // Ignore suggestions if the results aren't from the latest query
  // which provides the most relevant suggestions to fit the current
  // context (i.e. for the field being focused).
  if (queryID != _latestQueryId) {
    return;
  }

  // No suggestions found, return and don't update suggestions in view
  // model.
  if (!suggestions) {
    return;
  }

  if (IsAutofillBAMSuggestionFlowEnabled()) {
    [self onPulledSuggestionsRetrieved:suggestions provider:provider];
    return;
  }

  [self updateWithProvider:provider suggestions:suggestions];
}

// Cache pulled password suggestions and re-render; ignore other pulled
// results because `BrowserAutofillManager` pushes them directly.
- (void)onPulledSuggestionsRetrieved:(NSArray<FormSuggestion*>*)suggestions
                            provider:
                                (id<FormInputSuggestionsProvider>)provider {
  const BOOL hadCachedPasswords = _cachedPasswordSuggestions.has_value();
  if (_lastSeenFieldBlurred) {
    _cachedPasswordSuggestions.reset();
    if (hadCachedPasswords) {
      [self renderAccessory];
    }
    return;
  }
  FormSuggestion* firstSuggestion = suggestions.firstObject;
  SuggestionProviderType providerType = firstSuggestion.provider.type;
  if (firstSuggestion && providerType == SuggestionProviderTypePassword) {
    const std::optional<autofill::FormActivityParams> firstSuggestionParams =
        firstSuggestion.params;
    const autofill::FormActivityParams& passwordParams =
        firstSuggestionParams ? *firstSuggestionParams : _lastSeenParams;
    _cachedPasswordSuggestions.emplace();
    _cachedPasswordSuggestions->suggestions = suggestions;
    _cachedPasswordSuggestions->provider = provider;
    _cachedPasswordSuggestions->frame_id = passwordParams.frame_id;
    _cachedPasswordSuggestions->field_id = passwordParams.field_renderer_id;
  } else {
    _cachedPasswordSuggestions.reset();
  }
  if (hadCachedPasswords || _cachedPasswordSuggestions.has_value()) {
    [self renderAccessory];
  }
}

// Returns true if the pulled password suggestions are for the last seen field.
- (BOOL)hasPasswordSuggestionsForLastSeenField {
  return _hasLastSeenParams && !_lastSeenFieldBlurred &&
         _cachedPasswordSuggestions.has_value() &&
         _cachedPasswordSuggestions->suggestions.count > 0 &&
         _cachedPasswordSuggestions->provider &&
         IsSameField(_lastSeenParams, _cachedPasswordSuggestions->frame_id,
                     _cachedPasswordSuggestions->field_id);
}

// Returns true if the suggestion controller is showing pushed suggestions for
// the last seen field.
- (BOOL)hasPushedSuggestionsForLastSeenField {
  autofill::ChromeAutofillClientIOS* client = [self chromeAutofillClient];
  return client && _hasLastSeenParams && !_lastSeenFieldBlurred &&
         IsShowingSuggestionsForField(client->suggestion_controller(),
                                      _lastSeenParams);
}

// Returns the `ChromeAutofillClientIOS` of `_webState`, or null.
- (autofill::ChromeAutofillClientIOS*)chromeAutofillClient {
  if (!_webState) {
    return nullptr;
  }
  AutofillTabHelper* autofillTabHelper =
      AutofillTabHelper::FromWebState(_webState);
  return autofillTabHelper ? autofillTabHelper->chrome_autofill_client()
                           : nullptr;
}

// Starts observing the suggestion controller of `_webState`, replacing any
// previous observation.
- (void)observeSuggestionController {
  _suggestionControllerObserverBridge.reset();
  autofill::ChromeAutofillClientIOS* client = [self chromeAutofillClient];
  if (!client || !IsAutofillBAMSuggestionFlowEnabled()) {
    return;
  }
  _suggestionControllerObserverBridge =
      std::make_unique<autofill::AutofillSuggestionControllerObserverBridge>(
          self, &client->suggestion_controller());
}

// Renders pulled password or pushed controller suggestions to the consumer;
// never mutates controller data (cleared only via `HideSuggestions`).
- (void)renderAccessory {
  if (!_webState || !_webState->IsVisible() ||
      !self.validActivityForAccessoryView || !_hasLastSeenParams) {
    return;
  }

  if ([self hasPasswordSuggestionsForLastSeenField]) {
    [self updateWithProvider:_cachedPasswordSuggestions->provider
                 suggestions:_cachedPasswordSuggestions->suggestions];
    return;
  }

  autofill::ChromeAutofillClientIOS* client = [self chromeAutofillClient];
  AutofillSuggestionControllerIOS* controller =
      client ? &client->suggestion_controller() : nullptr;
  const bool hasPushedSuggestions = [self hasPushedSuggestionsForLastSeenField];
  autofill::FillingProduct mainFillingProduct =
      hasPushedSuggestions ? controller->GetMainFillingProduct()
                           : autofill::FillingProduct::kNone;

  if (!self.suggestionsEnabled) {
    [self.formInputInteractionDelegate
        focusDidChangeWithFillingProduct:mainFillingProduct];
    return;
  }

  NSArray<FormSuggestion*>* suggestions =
      hasPushedSuggestions ? [self pushedSuggestionsFromController:*controller]
                           : @[];
  if (suggestions.count == 0) {
    mainFillingProduct = autofill::FillingProduct::kNone;
  }
  // Keep `currentProvider` bound so suggestions the controller cannot accept
  // fall back to it.
  self.currentProvider = self.provider;
  _currentSuggestionProvider = suggestions.firstObject.provider;

  self.consumer.mainFillingProduct = mainFillingProduct;
  // Clear `currentFieldId` when empty so `FormInputAccessoryViewController`
  // does not record `lastAnnouncedFieldId` before pushed suggestions arrive.
  self.consumer.currentFieldId = suggestions.count > 0
                                     ? _lastSeenParams.field_renderer_id
                                     : autofill::FieldRendererId();
  [self updateEarlyTapGuardWithSuggestions:suggestions];
  [self.consumer showAccessorySuggestions:suggestions];
  if (suggestions.count > 0) {
    std::optional<autofill::AutofillClient::SuggestionUiSessionId> sessionId =
        controller->GetUiSessionId();
    // Notify the controller on actual render so the tapjacking timer starts
    // only once suggestions become visible (not while `suggestionsEnabled` is
    // NO).
    if (sessionId) {
      controller->NotifyShown(*sessionId);
    }
    [self notifyPushedSuggestionsShown:suggestions sessionId:sessionId];
  }
}

// Converts `controller`'s suggestions for display, applying default icons,
// provider, and params so selection, IPH, and metrics keep working.
- (NSArray<FormSuggestion*>*)pushedSuggestionsFromController:
    (const AutofillSuggestionControllerIOS&)controller {
  NSArray<FormSuggestion*>* convertedSuggestions =
      autofill::FormSuggestionsFromAutofillSuggestions(
          controller.suggestions(), controller.GetDelegate(),
          controller.form_id(), controller.field_id());
  id<FormSuggestionProvider> autofillProvider =
      AutofillTabHelper::FromWebState(_webState)->GetSuggestionProvider();
  const std::optional<autofill::AutofillClient::SuggestionUiSessionId>
      sessionId = controller.GetUiSessionId();
  NSMutableArray<FormSuggestion*>* suggestions =
      [NSMutableArray arrayWithCapacity:convertedSuggestions.count];
  for (FormSuggestion* suggestion in CopyFormSuggestionsWithDefaultIcons(
           convertedSuggestions, _webState)) {
    FormSuggestionMetadata metadata = suggestion.metadata;
    metadata.ui_session_id = sessionId;
    FormSuggestion* suggestionWithSessionId = [FormSuggestion copy:suggestion
                                                      withMetadata:metadata];
    [suggestions addObject:[FormSuggestion copy:suggestionWithSessionId
                                   andSetParams:_lastSeenParams
                                       provider:autofillProvider]];
  }
  return suggestions;
}

// Runs the "Autofill suggestions shown" side effects once per suggestion UI
// session `sessionId`.
- (void)
    notifyPushedSuggestionsShown:(NSArray<FormSuggestion*>*)suggestions
                       sessionId:
                           (std::optional<
                               autofill::AutofillClient::SuggestionUiSessionId>)
                               sessionId {
  FormSuggestion* firstSuggestion = suggestions.firstObject;
  if (!firstSuggestion || !sessionId ||
      sessionId == _lastNotifiedSuggestionUiSessionId) {
    return;
  }
  _lastNotifiedSuggestionUiSessionId = sessionId;
  [self notifyAutofillSuggestionsShownForSuggestion:firstSuggestion];
}

// Notifies the engagement tracker and triggers any IPH attached to
// `suggestion`.
- (void)notifyAutofillSuggestionsShownForSuggestion:
    (FormSuggestion*)suggestion {
  default_browser::NotifyAutofillSuggestionsShown(_engagementTracker);
  if (suggestion.featureForIPH != SuggestionFeatureForIPH::kUnknown) {
    [self.handler
        showAutofillSuggestionIPHIfNeededFor:suggestion.featureForIPH];
  }
}

// Closes the keyboard when `targetWebState` is still the active, visible,
// live WebState for this mediator.
- (void)closeKeyboardIfActiveForWebState:(web::WebState*)targetWebState {
  if (!_isDisconnected && targetWebState &&
      !targetWebState->IsBeingDestroyed() && _webState == targetWebState &&
      _webState->IsVisible()) {
    [self.formNavigationHandler closeKeyboardWithoutButtonPress];
  }
}

// Accepts `formSuggestion` via the suggestion controller if pushed; returns
// `YES` if handled (accepted or dropped as stale), `NO` to fall back.
- (BOOL)acceptPushedSuggestion:(FormSuggestion*)formSuggestion
                    completion:(ProceduralBlock)completion {
  const FormSuggestionMetadata metadata = formSuggestion.metadata;
  if (!metadata.popup_suggestion_index || !metadata.ui_session_id ||
      formSuggestion.provider.type == SuggestionProviderTypePassword ||
      autofill::GetFillingProductFromSuggestionType(formSuggestion.type) ==
          autofill::FillingProduct::kPassword ||
      !IsAutofillBAMSuggestionFlowEnabled()) {
    return NO;
  }
  autofill::ChromeAutofillClientIOS* client = [self chromeAutofillClient];
  if (!_hasLastSeenParams || !client ||
      client->suggestion_controller().GetUiSessionId() !=
          metadata.ui_session_id ||
      !IsShowingSuggestionsForField(client->suggestion_controller(),
                                    _lastSeenParams)) {
    if (completion) {
      completion();
    }
    return YES;
  }
  const int suggestionIndex =
      base::checked_cast<int>(*metadata.popup_suggestion_index);
  if (!client->suggestion_controller().CanAcceptSuggestion(suggestionIndex)) {
    if (completion) {
      completion();
    }
    return YES;
  }
  AutofillTabHelper* autofillTabHelper =
      AutofillTabHelper::FromWebState(_webState);
  CHECK(autofillTabHelper);
  AutofillAgent* autofillAgent = base::apple::ObjCCastStrict<AutofillAgent>(
      autofillTabHelper->GetSuggestionProvider());
  base::WeakPtr<web::WebState> targetWebState = _webState->GetWeakPtr();
  if (autofillAgent) {
    __weak __typeof(self) weakSelf = self;
    [autofillAgent setPendingSuggestionHandledCompletion:^{
      [weakSelf closeKeyboardIfActiveForWebState:targetWebState.get()];
      if (completion) {
        completion();
      }
    }];
  }
  const bool accepted = client->suggestion_controller().AcceptSuggestion(
      suggestionIndex,
      autofill::AutofillMetrics::SuggestionAcceptedMethod::kTap);
  CHECK(accepted);
  if (formSuggestion.featureForIPH != SuggestionFeatureForIPH::kUnknown) {
    [self.handler
        notifyAutofillSuggestionWithIPHSelectedFor:formSuggestion
                                                       .featureForIPH];
  }
  [UIDevice.currentDevice playInputClick];
  NSString* announcement = [formSuggestion.acceptanceA11yAnnouncement copy];
  if (announcement.length > 0) {
    void (^poster)(UIAccessibilityNotifications, id) =
        [_accessibilityNotificationPoster copy];
    base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, base::BindOnce(^{
          NSAttributedString* message = [[NSAttributedString alloc]
              initWithString:announcement
                  attributes:@{
                    UIAccessibilitySpeechAttributeQueueAnnouncement : @YES
                  }];
          if (poster) {
            poster(UIAccessibilityAnnouncementNotification, message);
          } else {
            UIAccessibilityPostNotification(
                UIAccessibilityAnnouncementNotification, message);
          }
        }),
        kA11yAnnouncementQueueDelay);
  }
  if (!autofillAgent) {
    // Close keyboard and run `completion` directly when no `AutofillAgent`
    // owns JS fill completion.
    [self closeKeyboardIfActiveForWebState:targetWebState.get()];
    if (completion) {
      completion();
    }
  }
  return YES;
}

// Posts the passed `suggestions` to the consumer.
- (void)updateWithProvider:(id<FormInputSuggestionsProvider>)provider
               suggestions:(NSArray<FormSuggestion*>*)suggestions {
  FormSuggestion* firstSuggestion = suggestions.firstObject;

  // Defaults to autofill::FillingProduct::kNone if there are no suggestions
  // available.
  autofill::FillingProduct mainFillingProduct =
      firstSuggestion.provider.mainFillingProduct;

  if (!self.suggestionsEnabled) {
    if (self.formInputInteractionDelegate) {
      [self.formInputInteractionDelegate
          focusDidChangeWithFillingProduct:mainFillingProduct];
    }
    return;
  }

  // If suggestions are enabled, update `currentProvider`.
  self.currentProvider = provider;
  // Use the first suggestion to represent all suggestions since they are all
  // tied to the same provider.
  _currentSuggestionProvider = firstSuggestion.provider;

  // Post it to the consumer.
  self.consumer.mainFillingProduct = mainFillingProduct;
  self.consumer.currentFieldId = _lastSeenParams.field_renderer_id;
  _suggestionsHaveBeenShown = suggestions.count > 0;
  [self updateEarlyTapGuardWithSuggestions:suggestions];
  [self.consumer showAccessorySuggestions:suggestions];
  if (firstSuggestion &&
      firstSuggestion.provider.type == SuggestionProviderTypeAutofill) {
    [self notifyAutofillSuggestionsShownForSuggestion:firstSuggestion];
  }
}

// Logs information about what type of suggestion the user selected.
- (void)logReauthenticationEvent:(ReauthenticationEvent)reauthenticationEvent
                   forSuggestion:(FormSuggestion*)suggestion {
  if (suggestion.provider.type == SuggestionProviderTypePassword) {
    UmaHistogramEnumeration("IOS.Reauth.Password.Autofill",
                            reauthenticationEvent);
  }
}

// Handles the selection of a suggestion. `index` indicates the position of the
// suggestion among the available suggestions.
- (void)handleSuggestion:(FormSuggestion*)formSuggestion
                 atIndex:(NSInteger)index
              completion:(ProceduralBlock)completion {
  if ([self acceptPushedSuggestion:formSuggestion completion:completion]) {
    return;
  }
  if (formSuggestion.provider.type == SuggestionProviderTypePassword) {
    default_browser::NotifyPasswordAutofillSuggestionUsed(_engagementTracker);
  } else if (formSuggestion.featureForIPH !=
             SuggestionFeatureForIPH::kUnknown) {
    [self.handler
        notifyAutofillSuggestionWithIPHSelectedFor:formSuggestion
                                                       .featureForIPH];
  }
  [self.currentProvider didSelectSuggestion:formSuggestion
                                    atIndex:index
                                 completion:completion];
}

// Evaluates whether a focus or typing (`input`, `keyup`) form activity in
// `frame` should be accepted or dropped when form-activity scoping is enabled.
- (autofill::FormInputAccessoryActivityOutcome)
    evaluateFormActivityWithParams:(const autofill::FormActivityParams&)params
                           inFrame:(web::WebFrame*)frame {
  using Outcome = autofill::FormInputAccessoryActivityOutcome;

  // Ignore synthetic (untrusted) focus events dispatched via script (e.g.
  // `dispatchEvent(new Event('focus'))`). User focus as well as legitimate
  // programmatic focus (`autofocus` and `element.focus()`) dispatch trusted
  // events (`has_user_gesture == true`).
  if (params.type == ActivityType::kFocus) {
    return (params.has_user_gesture ||
            [self shouldOverrideUserGestureForFocusParams:params])
               ? Outcome::kAcceptedFocus
               : Outcome::kUntrustedFocus;
  }

  CHECK(params.type == ActivityType::kInput ||
        params.type == ActivityType::kKeyUp);
  if (params.field_renderer_id.is_null()) {
    return Outcome::kTypingWithNullFieldId;
  }

  if (!_focusedField.has_value()) {
    if (params.has_user_gesture && frame &&
        (params.type == ActivityType::kKeyUp || frame->IsMainFrame())) {
      return Outcome::kAcceptedTypingUpdatedFocus;
    }
    return Outcome::kTypingWithoutFocusedField;
  }

  if (!frame || !base::EqualsCaseInsensitiveASCII(frame->GetFrameId(),
                                                  _focusedField->frame_id)) {
    return Outcome::kTypingFromOtherFrame;
  }

  if (params.field_renderer_id == _focusedField->field_renderer_id) {
    return Outcome::kAcceptedTypingMatchedField;
  }

  return params.has_user_gesture ? Outcome::kAcceptedTypingUpdatedFocus
                                 : Outcome::kTypingForOtherFieldInFocusedFrame;
}

// Updates `_focusedField` and the navigation handler's target frame ID.
- (void)setFocusedFieldWithParams:(const autofill::FormActivityParams&)params
                          frameID:(const std::string&)frameID {
  CHECK(!frameID.empty());
  const std::string normalizedFrameID = base::ToLowerASCII(frameID);
  _focusedField = FocusedField{
      .frame_id = normalizedFrameID,
      .field_renderer_id = params.field_renderer_id,
  };
  [self.formNavigationHandler
      setLastFocusFormActivityWebFrameID:base::SysUTF8ToNSString(
                                             normalizedFrameID)];
}

// Clears `_focusedField` and the navigation handler's target frame ID.
- (void)clearFocusedField {
  _focusedField.reset();
  [self.formNavigationHandler setLastFocusFormActivityWebFrameID:nil];
}

// Returns true if `params` is a one-shot programmatic refocus of the same
// previously user-gestured field under the BAM suggestion flow.
- (BOOL)shouldOverrideUserGestureForFocusParams:
    (const autofill::FormActivityParams&)params {
  return IsAutofillBAMSuggestionFlowEnabled() && !_lastSeenFieldBlurred &&
         !_consumedRefocusUserGestureOverride && !params.input_missing &&
         params.type == ActivityType::kFocus && !params.has_user_gesture &&
         _hasLastSeenParams && _lastSeenParams.has_user_gesture &&
         IsSameField(_lastSeenParams, params.frame_id,
                     params.field_renderer_id);
}

// Ignores the deferred synthetic blur emitted when presenting a payments bottom
// sheet, or blurs while suggestions are suppressed; otherwise hides pushed and
// cached password suggestions and invalidates in-flight pull queries.
- (void)handleBlurFormActivity:(const autofill::FormActivityParams&)params {
  const bool isLastSeenField =
      _hasLastSeenParams &&
      IsSameField(_lastSeenParams, params.frame_id, params.field_renderer_id);
  if (isLastSeenField && _hasPendingBottomSheetBlur) {
    _hasPendingBottomSheetBlur = NO;
    return;
  }
  if (!self.suggestionsEnabled) {
    return;
  }
  BOOL hadCachedPasswords = NO;
  if (isLastSeenField) {
    ++_latestQueryId;
    hadCachedPasswords = [self hasPasswordSuggestionsForLastSeenField];
    _lastSeenFieldBlurred = YES;
    _cachedPasswordSuggestions.reset();
  }
  BOOL didHidePushed = NO;
  autofill::ChromeAutofillClientIOS* client = [self chromeAutofillClient];
  if (client &&
      IsShowingSuggestionsForField(client->suggestion_controller(), params)) {
    didHidePushed = YES;
    client->HideSuggestions(autofill::SuggestionHidingReason::kEndEditing,
                            /*product=*/std::nullopt);
  }
  if (hadCachedPasswords && !didHidePushed) {
    [self renderAccessory];
  }
}

// Invalidates in-flight suggestion queries and clears cached suggestion and
// provider state without modifying `_focusedField` or navigation UI.
- (void)clearSuggestionState {
  ++_latestQueryId;
  _lastSeenParams = autofill::FormActivityParams();
  _hasLastSeenParams = NO;
  _lastSeenFieldBlurred = NO;
  _hasPendingBottomSheetBlur = NO;
  _consumedRefocusUserGestureOverride = NO;
  _suggestionsHaveBeenShown = NO;
  [self clearEarlyTapState];
  self.currentProvider = nil;
  _currentSuggestionProvider = nil;
  _cachedPasswordSuggestions.reset();
}

// Updates `_focusedField` and `_lastSeenParams` together so they stay aligned
// across synchronous re-entrancy, then verifies the invariant.
- (void)updateFocusedFieldAndLastSeenParams:
            (const autofill::FormActivityParams&)params
                                    frameID:(const std::string&)frameID {
  [self setFocusedFieldWithParams:params frameID:frameID];
  [self updateLastSeenParams:params];
}

// Updates `_lastSeenParams` and verifies that `_focusedField` stays aligned
// with it.
- (void)updateLastSeenParams:(const autofill::FormActivityParams&)params {
  _lastSeenParams = params;
  _hasLastSeenParams = YES;
  _lastSeenFieldBlurred = NO;
  _hasPendingBottomSheetBlur = NO;
  _consumedRefocusUserGestureOverride = NO;
  [self checkFocusedFieldMatchesLastSeenParams];
}

// Verifies that `_focusedField` matches the field location in
// `_lastSeenParams` when form-activity scoping is enabled.
- (void)checkFocusedFieldMatchesLastSeenParams {
  if (!IsScopeFormActivityToFocusedFieldEnabled()) {
    return;
  }
  CHECK(_focusedField.has_value(), base::NotFatalUntil::M164);
  if (!_focusedField.has_value()) {
    return;
  }
  CHECK_EQ(_focusedField->field_renderer_id, _lastSeenParams.field_renderer_id,
           base::NotFatalUntil::M164);
  CHECK(_lastSeenParams.frame_id.empty() ||
            base::EqualsCaseInsensitiveASCII(_focusedField->frame_id,
                                             _lastSeenParams.frame_id),
        base::NotFatalUntil::M164);
}

#pragma mark - Boolean Observer

- (void)booleanDidChange:(id<ObservableBoolean>)observableBoolean {
  if (observableBoolean == _bottomOmniboxEnabled) {
    [self.consumer newOmniboxPositionIsBottom:_bottomOmniboxEnabled.value];
  }
}

#pragma mark - FormInputAccessoryMutator

- (void)suggestionsVisibilityDidChange:(BOOL)visible {
  if (_isDisconnected || !_earlyTapGuard.has_value()) {
    return;
  }
  _earlyTapGuard->SetSurfaceVisible(visible);
  if (!visible) {
    _touchBeganTimesByIndex.clear();
  }
}

- (BOOL)shouldIgnoreTapOnSuggestionAtIndex:(NSInteger)index {
  if (_isDisconnected) {
    return YES;
  }
  if (!_earlyTapGuard.has_value()) {
    return NO;
  }
  const base::TimeTicks now = base::TimeTicks::Now();
  _touchBeganTimesByIndex[index] = now;
  return _earlyTapGuard->ShouldIgnoreTap(now);
}

- (BOOL)shouldIgnoreCompletedTapOnSuggestionAtIndex:(NSInteger)index
                              wasIgnoredAtTouchDown:
                                  (BOOL)wasIgnoredAtTouchDown {
  if (_isDisconnected) {
    return YES;
  }
  if (!_earlyTapGuard.has_value()) {
    return NO;
  }
  const std::optional<base::TimeTicks> touchBeganTime =
      [self consumeTouchBeganTimeForIndex:index];
  // Re-evaluate as defense in depth so a touch that began before a mid-touch
  // visibility toggle (which clears `_touchBeganTimesByIndex` and restarts the
  // window) fails closed instead of accepting on release.
  const bool ignored =
      wasIgnoredAtTouchDown || _earlyTapGuard->ShouldIgnoreTap(touchBeganTime);
  _earlyTapGuard->RecordCompletedTap(ignored, touchBeganTime);
  return ignored;
}

#pragma mark - FormSuggestionClient

- (void)didSelectSuggestion:(FormSuggestion*)formSuggestion
                    atIndex:(NSInteger)index
                 completion:(ProceduralBlock)completion {
  if (_isDisconnected) {
    return;
  }
  // Ensure the params attached to the suggestion are the same as the ones held
  // by this mediator to keep the status quo, as this mediator is the source of
  // truth when it is used instead of directly using the suggestions provider
  // for accepting the suggestions.
  formSuggestion = [FormSuggestion copy:formSuggestion
                           andSetParams:_lastSeenParams
                               provider:formSuggestion.provider];

  // Close the popover view.
  [self.handler dismissPopover];

  [self logReauthenticationEvent:ReauthenticationEvent::kAttempt
                   forSuggestion:formSuggestion];

  if (!formSuggestion.requiresReauth) {
    [self logReauthenticationEvent:ReauthenticationEvent::kSuccess
                     forSuggestion:formSuggestion];
    [self handleSuggestion:formSuggestion atIndex:index completion:completion];
    return;
  }
  if ([self.reauthenticationModule canAttemptReauth]) {
    NSString* reason = l10n_util::GetNSString(IDS_IOS_AUTOFILL_REAUTH_REASON);
    BOOL canReusePreviousAuth =
        [self canReusePreviousAuthForSuggestion:formSuggestion];

    __weak __typeof(self) weakSelf = self;
    auto completionHandler = ^(ReauthenticationResult result) {
      [weakSelf handleReauthenticationResult:result
                               forSuggestion:formSuggestion
                                     atIndex:index
                                  completion:completion];
    };

    [self.reauthenticationModule
        attemptReauthWithLocalizedReason:reason
                    canReusePreviousAuth:canReusePreviousAuth
                                 handler:completionHandler];
  } else {
    [self logReauthenticationEvent:ReauthenticationEvent::kMissingPasscode
                     forSuggestion:formSuggestion];
    [self handleSuggestion:formSuggestion atIndex:index completion:completion];
  }
}

- (void)didSelectSuggestion:(FormSuggestion*)formSuggestion
                    atIndex:(NSInteger)index
                     params:(const autofill::FormActivityParams&)params
                 completion:(ProceduralBlock)completion {
  if (_isDisconnected) {
    return;
  }
  CHECK_EQ(_lastSeenParams, params);
  [self didSelectSuggestion:formSuggestion atIndex:index completion:completion];
}

- (NSString*)usernameForSuggestion:(FormSuggestion*)suggestion {
  if (suggestion.type != autofill::SuggestionType::kWebauthnCredential) {
    return nil;
  }
  webauthn::IOSWebAuthnCredentialsDelegate* delegate =
      [self webAuthnCredentialsDelegate];
  if (!delegate) {
    return nil;
  }
  auto passkeys = delegate->GetPasskeys();
  if (!passkeys.has_value()) {
    return nil;
  }
  return webauthn::GetPasskeyUsernameForSuggestion(suggestion,
                                                   *passkeys.value());
}

- (BOOL)shouldShowRPId:(NSString*)rpId {
  if (!_webState) {
    return NO;
  }
  NSString* pageHost =
      base::SysUTF8ToNSString(_webState->GetLastCommittedURL().host());
  return rpId.length && pageHost.length &&
         !credential_provider::SecureHostsMatch(pageHost, rpId);
}

- (void)openEditForSuggestion:(FormSuggestion*)suggestion {
  switch (suggestion.type) {
    case SuggestionType::kPasswordEntry:
    case SuggestionType::kBackupPasswordEntry:
      [self openPasswordEditForSuggestion:suggestion];
      break;
    case SuggestionType::kCreditCardEntry:
    case SuggestionType::kVirtualCreditCardEntry:
      [self openCreditCardEditForSuggestion:suggestion];
      break;
    case SuggestionType::kAddressEntry:
      [self openAddressEditForSuggestion:suggestion];
      break;
    default:
      break;
  }
}

#pragma mark - PasswordCounterObserver

- (void)passwordCounterChanged:(size_t)totalPasswords {
  self.consumer.passwordButtonHidden = !totalPasswords;
}

#pragma mark - PersonalDataManagerObserver

- (void)onPersonalDataChanged {
  DCHECK(_personalDataManager);

  self.consumer.creditCardButtonHidden =
      _personalDataManager->payments_data_manager().GetCreditCards().empty();

  self.consumer.addressButtonHidden =
      _personalDataManager->address_data_manager()
          .GetProfilesToSuggest()
          .empty();

  if (IsAutofillBAMSuggestionFlowEnabled()) {
    // Evict stale `PersonalDataManager`-backed suggestions with `kStaleData`;
    // leave other products untouched.
    autofill::ChromeAutofillClientIOS* client = [self chromeAutofillClient];
    if (client && client->suggestion_controller().is_showing() &&
        IsPersonalDataManagerProduct(
            client->suggestion_controller().GetMainFillingProduct())) {
      client->HideSuggestions(autofill::SuggestionHidingReason::kStaleData,
                              /*product=*/std::nullopt);
    }
    if (_hasLastSeenParams && !_lastSeenFieldBlurred &&
        self.suggestionsEnabled) {
      [self updateSuggestionsIfNeeded];
    }
  }
}

#pragma mark - Tests

- (void)injectWebState:(web::WebState*)webState {
  [self detachFromWebState];
  _webState = webState;
  if (!_webState) {
    return;
  }
  _webStateObserverBridge = std::make_unique<web::WebStateObserverBridge>(self);
  _webState->AddObserver(_webStateObserverBridge.get());
  _formActivityObserverBridge =
      std::make_unique<autofill::FormActivityObserverBridge>(_webState, self);
  self.formNavigationHandler.webState = _webState;
  [self observeSuggestionController];
}

- (void)injectProvider:(id<FormInputSuggestionsProvider>)provider {
  self.provider = provider;
}

- (void)injectCurrentProvider:(id<FormInputSuggestionsProvider>)provider {
  self.currentProvider = provider;
}

- (void)injectFormNavigationHandler:
    (FormInputAccessoryViewHandler*)formNavigationHandler {
  self.formNavigationHandler = formNavigationHandler;
}

- (void)injectAccessibilityNotificationPoster:
    (void (^)(UIAccessibilityNotifications, id))poster {
  _accessibilityNotificationPoster = [poster copy];
}

#pragma mark - Private

// Updates `_earlyTapGuard` with `suggestions` about to be sent to the consumer.
- (void)updateEarlyTapGuardWithSuggestions:
    (NSArray<FormSuggestion*>*)suggestions {
  if (!_earlyTapGuard.has_value()) {
    return;
  }
  if (suggestions.count == 0) {
    [self clearEarlyTapState];
    return;
  }
  std::optional<FormSuggestionEarlyTapGuard::TargetField> targetField;
  if (_hasLastSeenParams) {
    targetField = FormSuggestionEarlyTapGuard::TargetField{
        .frame_id = _lastSeenParams.frame_id,
        .form_renderer_id = _lastSeenParams.form_renderer_id,
        .field_renderer_id = _lastSeenParams.field_renderer_id,
    };
  }
  _earlyTapGuard->OnSuggestionsUpdated(std::move(targetField), suggestions);
}

// Clears the displayed suggestions from the early-tap guard and drops any
// pending touch-down timestamps.
- (void)clearEarlyTapState {
  if (_earlyTapGuard.has_value()) {
    _earlyTapGuard->OnSuggestionsUpdated(std::nullopt, @[]);
  }
  _touchBeganTimesByIndex.clear();
}

// Returns and removes the recorded touch-down timestamp for `index`, or
// `std::nullopt` when no touch-down was recorded.
- (std::optional<base::TimeTicks>)consumeTouchBeganTimeForIndex:
    (NSInteger)index {
  auto it = _touchBeganTimesByIndex.find(index);
  if (it == _touchBeganTimesByIndex.end()) {
    return std::nullopt;
  }
  base::TimeTicks touchBeganTime = it->second;
  _touchBeganTimesByIndex.erase(it);
  return touchBeganTime;
}

// Handles the reauthentication result of a selected suggestion.
- (void)handleReauthenticationResult:(ReauthenticationResult)result
                       forSuggestion:(FormSuggestion*)formSuggestion
                             atIndex:(NSInteger)index
                          completion:(ProceduralBlock)completion {
  if (result != ReauthenticationResult::kFailure) {
    [self logReauthenticationEvent:ReauthenticationEvent::kSuccess
                     forSuggestion:formSuggestion];
    if (result == ReauthenticationResult::kSuccess &&
        formSuggestion.type == autofill::SuggestionType::kWebauthnCredential) {
      [self markPasskeyAsUserVerifiedForSuggestion:formSuggestion];
    }
    [self handleSuggestion:formSuggestion atIndex:index completion:completion];
  } else {
    [self logReauthenticationEvent:ReauthenticationEvent::kFailure
                     forSuggestion:formSuggestion];
    if (completion) {
      completion();
    }
  }
}

// Marks the passkey suggestion as user verified in the credentials delegate.
- (void)markPasskeyAsUserVerifiedForSuggestion:(FormSuggestion*)suggestion {
  webauthn::IOSWebAuthnCredentialsDelegate* delegate =
      [self webAuthnCredentialsDelegate];
  if (delegate) {
    delegate->MarkPasskeyAsUserVerified(
        webauthn::GetPasskeySuggestionEncodedCredentialId(suggestion));
  }
}

// Returns whether the previous authentication can be reused for the given
// suggestion.
- (BOOL)canReusePreviousAuthForSuggestion:(FormSuggestion*)suggestion {
  if (suggestion.type != autofill::SuggestionType::kWebauthnCredential) {
    return YES;
  }
  webauthn::IOSWebAuthnCredentialsDelegate* delegate =
      [self webAuthnCredentialsDelegate];
  return delegate && delegate->CanReusePreviousSigninAuth();
}

// Returns the WebAuthn credentials delegate for the active frame.
- (webauthn::IOSWebAuthnCredentialsDelegate*)webAuthnCredentialsDelegate {
  if (!_webState) {
    return nullptr;
  }
  return webauthn::IOSWebAuthnCredentialsDelegateFactory::GetFactory(_webState)
      ->GetDelegateForFrameId(_lastSeenParams.frame_id);
}

- (void)openCreditCardEditForSuggestion:(FormSuggestion*)suggestion {
  const autofill::CreditCard* card = nullptr;
  const autofill::Suggestion::Payload& payload = suggestion.payload;
  if (const Suggestion::Guid* guid = std::get_if<Suggestion::Guid>(&payload)) {
    card = _personalDataManager->payments_data_manager().GetCreditCardByGUID(
        guid->value());
  } else if (const Suggestion::PaymentsPayload* payments_payload =
                 std::get_if<Suggestion::PaymentsPayload>(&payload)) {
    card = _personalDataManager->payments_data_manager().GetCreditCardByGUID(
        payments_payload->guid.value());
  } else if (const Suggestion::InstrumentId* instrument_id =
                 std::get_if<Suggestion::InstrumentId>(&payload)) {
    card = _personalDataManager->payments_data_manager()
               .GetCreditCardByInstrumentId(
                   static_cast<int64_t>(instrument_id->value()));
  }

  if (card) {
    [self.handler openCreditCardDetails:*card inEditMode:YES];
  }
}

- (void)openPasswordEditForSuggestion:(FormSuggestion*)suggestion {
  if (!_webState) {
    return;
  }
  PasswordTabHelper* password_tab_helper =
      PasswordTabHelper::FromWebState(_webState);
  if (!password_tab_helper) {
    return;
  }

  GURL page_url = _webState->GetLastCommittedURL();
  SharedPasswordController* password_controller =
      password_tab_helper->GetSharedPasswordController();

  password_manager::PasswordForm form;
  form.url = page_url;

  const autofill::Suggestion::Payload& payload = suggestion.payload;
  if (const Suggestion::PasswordSuggestionDetails* details =
          std::get_if<Suggestion::PasswordSuggestionDetails>(&payload)) {
    form.username_value = details->username;
    form.password_value = details->password;
    form.signon_realm = details->signon_realm.value_or(
        password_manager::GetSignonRealm(page_url));
  } else {
    form.username_value = base::SysNSStringToUTF16(suggestion.value);

    // Try to retrieve the actual saved password and origin from suggestion
    // helper cache.
    if (password_controller && !_lastSeenParams.frame_id.empty()) {
      password_manager::FillDataRetrievalResult fill_data_result =
          [password_controller
              passwordFillDataForUsername:suggestion.value
                       isBackupCredential:suggestion.type ==
                                          SuggestionType::kBackupPasswordEntry
                               forFrameId:_lastSeenParams.frame_id];
      if (fill_data_result.has_value()) {
        // TODO(crbug.com/513276101): Explicit construction of std::u16string
        // R-Value to be removed once FillDataRetrievalResult converted to use
        // PasswordString
        form.password_value = password_manager::PasswordString(
            std::u16string(fill_data_result.value()->password_value));
        std::string raw_realm = !fill_data_result.value()->realm.empty()
                                    ? fill_data_result.value()->realm
                                    : fill_data_result.value()->origin.spec();
        form.signon_realm = password_manager::GetSignonRealm(GURL(raw_realm));
      }
    }

    if (form.signon_realm.empty()) {
      form.signon_realm =
          suggestion.displayDescription.length > 0
              ? base::SysNSStringToUTF8(suggestion.displayDescription)
              : password_manager::GetSignonRealm(page_url);
    }
  }

  password_manager::CredentialUIEntry credential(form);
  if (!credential.username.empty() ||
      !credential.GetFirstSignonRealm().empty()) {
    [self.handler openPasswordDetailsInEditMode:credential];
  }
}

- (void)openAddressEditForSuggestion:(FormSuggestion*)suggestion {
  const autofill::Suggestion::Payload& payload = suggestion.payload;
  if (const Suggestion::AutofillProfilePayload* profile_payload =
          std::get_if<Suggestion::AutofillProfilePayload>(&payload)) {
    if (const autofill::AutofillProfile* profile =
            _personalDataManager->address_data_manager().GetProfileByGUID(
                profile_payload->guid.value())) {
      [self.handler openAddressDetailsInEditModeForSuggestion:*profile];
    }
  }
}

@end
