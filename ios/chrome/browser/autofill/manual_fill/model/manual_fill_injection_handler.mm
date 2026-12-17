// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/autofill/manual_fill/model/manual_fill_injection_handler.h"

#import <memory>
#import <optional>
#import <string>
#import <utility>
#import <vector>

#import "base/apple/foundation_util.h"
#import "base/debug/crash_logging.h"
#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "base/json/string_escape.h"
#import "base/memory/weak_ptr.h"
#import "base/metrics/histogram_functions.h"
#import "base/not_fatal_until.h"
#import "base/strings/sys_string_conversions.h"
#import "base/values.h"
#import "components/autofill/core/browser/suggestions/suggestion_type.h"
#import "components/autofill/core/common/unique_ids.h"
#import "components/autofill/ios/browser/autofill_java_script_feature.h"
#import "components/autofill/ios/browser/autofill_util.h"
#import "components/autofill/ios/browser/form_suggestion_provider.h"
#import "components/autofill/ios/form_util/form_activity_observer_bridge.h"
#import "components/autofill/ios/form_util/form_activity_params.h"
#import "components/password_manager/ios/account_select_fill_data.h"
#import "components/password_manager/ios/ios_password_manager_driver_factory.h"
#import "components/password_manager/ios/shared_password_controller.h"
#import "components/webauthn/ios/ios_webauthn_credentials_delegate.h"
#import "components/webauthn/ios/ios_webauthn_credentials_delegate_factory.h"
#import "ios/chrome/browser/autofill/manual_fill/model/form_observer_helper.h"
#import "ios/chrome/browser/autofill/manual_fill/model/manual_fill_credential.h"
#import "ios/chrome/browser/autofill/model/form_input_accessory_view_handler.h"
#import "ios/chrome/browser/autofill/model/form_suggestion_client.h"
#import "ios/chrome/browser/autofill/model/manual_fill_virtual_card_cache.h"
#import "ios/chrome/browser/level_up/model/level_up_service.h"
#import "ios/chrome/browser/level_up/model/level_up_service_factory.h"
#import "ios/chrome/browser/passwords/model/password_tab_helper.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/security_alert_commands.h"
#import "ios/chrome/common/ui/reauthentication/reauthentication_event.h"
#import "ios/chrome/common/ui/reauthentication/reauthentication_protocol.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/web/public/js_messaging/web_frame.h"
#import "ios/web/public/js_messaging/web_frames_manager.h"
#import "ios/web/public/web_state.h"
#import "ui/base/l10n/l10n_util_mac.h"
#import "url/gurl.h"
#import "url/origin.h"

using base::UmaHistogramEnumeration;
using password_manager::FillData;
using url::Origin;

namespace {

// Delay before queueing an utterance. It is required to ensure that standard
// announcements have already started and thus won't be interrupted.
constexpr base::TimeDelta kA11yAnnouncementQueueDelay = base::Seconds(1);

// Context capturing the focused web state, frame, origin, and field/form IDs
// for asynchronous injection actions.
struct InjectionTargetContext {
  base::WeakPtr<web::WebState> web_state;
  std::string frame_id;
  Origin frame_origin;
  autofill::FieldRendererId field_id;
  autofill::FormRendererId form_id;
};

// Returns true if the `suggestion` is supported by the injection handler.
bool IsSupportedSuggestion(FormSuggestion* suggestion) {
  autofill::SuggestionType type = suggestion.type;
  return type == autofill::SuggestionType::kAddressEntry ||
         type == autofill::SuggestionType::kVirtualCreditCardEntry ||
         type == autofill::SuggestionType::kCreditCardEntry;
}

// Increments LevelUp password autofilled stat for the given web state.
void RecordPasswordAutofilledStat(web::WebState* webState) {
  if (!webState) {
    return;
  }
  ProfileIOS* profile =
      ProfileIOS::FromBrowserState(webState->GetBrowserState());
  LevelUpService* levelUpService =
      LevelUpServiceFactory::GetForProfile(profile);
  if (levelUpService) {
    levelUpService->IncrementStatValue(
        LevelUpTaskStatType::kPasswordsAutofilled);
  }
}

}  // namespace

bool IsWebStateAndOriginSecure(const web::WebState* web_state,
                               const url::Origin& origin) {
  return web_state && !web_state->IsBeingDestroyed() &&
         autofill::IsContextSecureForWebState(web_state) && !origin.opaque() &&
         GURL::SchemeIsCryptographic(origin.scheme());
}

@interface ManualFillInjectionHandler () <FormActivityObserver>

// The object in charge of listening to form events and reporting back.
@property(nonatomic, strong) FormObserverHelper* formHelper;

// Interface for `reauthenticationModule`, handling mostly the case when no
// hardware for authentication is available.
@property(nonatomic, strong) id<ReauthenticationProtocol>
    reauthenticationModule;

// YES if the last focused element is secure within its web frame. To be secure
// means the web is HTTPS and the URL is trusted.
@property(nonatomic, assign, getter=isLastFocusedElementSecure)
    BOOL lastFocusedElementSecure;

// YES if the last focused element is a password field.
@property(nonatomic, assign, getter=isLastFocusedElementPasswordField)
    BOOL lastFocusedElementPasswordField;

// The last seen frame ID with focus activity.
@property(nonatomic, assign) std::string lastFocusedElementFrameIdentifier;

// Used to present alerts.
@property(nonatomic, weak) id<SecurityAlertCommands> securityAlertHandler;

// Used to entirely fill the current form with a suggestion.
@property(nonatomic, weak) id<FormSuggestionClient> formSuggestionClient;

@end

@implementation ManualFillInjectionHandler {
  // Holds the FormActivityParams from the last focus. Can be nullopt if there
  // wasn't any focus done.
  std::optional<autofill::FormActivityParams> _lastFocusedElementParams;

  // Injected getter that returns the Autofill FormSuggestionProvider for a
  // given `webState`. This is there to solve a dependency cycle between model/
  // and ui_bundled/.
  AutofillProviderGetter _autofillProviderGetter;

  // The WebStateList with the relevant active web state for the injection.
  base::WeakPtr<WebStateList> _webStateList;

  // The frame that was focused when the user opened manual fill.
  std::string _recordedFrameID;

  // The security origin of the last user-focused frame.
  Origin _lastFocusedElementOrigin;

  // The web state in which the last user-gesture focus occurred.
  base::WeakPtr<web::WebState> _lastFocusedWebState;
}

- (instancetype)
      initWithWebStateList:(WebStateList*)webStateList
      securityAlertHandler:(id<SecurityAlertCommands>)securityAlertHandler
    reauthenticationModule:(id<ReauthenticationProtocol>)reauthenticationModule
      formSuggestionClient:(id<FormSuggestionClient>)formSuggestionClient
    autofillProviderGetter:(AutofillProviderGetter)autofillProviderGetter {
  self = [super init];
  if (self) {
    _webStateList = webStateList->AsWeakPtr();
    _securityAlertHandler = securityAlertHandler;
    _formHelper =
        [[FormObserverHelper alloc] initWithWebStateList:webStateList];
    _formHelper.delegate = self;
    _reauthenticationModule = reauthenticationModule;
    _formSuggestionClient = formSuggestionClient;
    _autofillProviderGetter = autofillProviderGetter;
  }
  return self;
}

- (void)recordFocusedFrame {
  _recordedFrameID = self.lastFocusedElementFrameIdentifier;
}

- (BOOL)isFocusInRecordedFrame {
  return !_recordedFrameID.empty() &&
         _recordedFrameID == self.lastFocusedElementFrameIdentifier;
}

#pragma mark - Properties

- (std::optional<AutofillTargetContext>)currentTargetContext {
  std::string frameID = self.lastFocusedElementFrameIdentifier;
  if (!_lastFocusedElementParams.has_value() || frameID.empty()) {
    return std::nullopt;
  }
  return AutofillTargetContext{
      .frame_id = std::move(frameID),
      .field_id = _lastFocusedElementParams->field_renderer_id,
      .form_id = _lastFocusedElementParams->form_renderer_id};
}

#pragma mark - ManualFillContentInjector

- (BOOL)canUserInjectInPasswordField:(BOOL)passwordField
                       requiresHTTPS:(BOOL)requiresHTTPS {
  if (passwordField && ![self isLastFocusedElementPasswordField]) {
    NSString* alertBody = l10n_util::GetNSString(
        IDS_IOS_MANUAL_FALLBACK_NOT_SECURE_PASSWORD_BODY);
    [self.securityAlertHandler presentSecurityWarningAlertWithText:alertBody];
    return NO;
  }
  if (requiresHTTPS && ![self isLastFocusedElementSecure]) {
    NSString* alertBody =
        l10n_util::GetNSString(IDS_IOS_MANUAL_FALLBACK_NOT_SECURE_GENERIC_BODY);
    [self.securityAlertHandler presentSecurityWarningAlertWithText:alertBody];
    return NO;
  }
  return YES;
}

- (void)userDidPickContent:(NSString*)content
             passwordField:(BOOL)passwordField
             requiresHTTPS:(BOOL)requiresHTTPS
           jumpToNextField:(BOOL)jumpToNextField
         requiresSameFrame:(BOOL)requiresSameFrame {
  if (requiresSameFrame && ![self isFocusInRecordedFrame]) {
    return;
  }
  if (passwordField) {
    UmaHistogramEnumeration("IOS.Reauth.Password.ManualFallback",
                            ReauthenticationEvent::kAttempt);
  }

  if ([self canUserInjectInPasswordField:passwordField
                           requiresHTTPS:requiresHTTPS]) {
    // Store the current context to make sure it isn't modified during the
    // reauthentication process.
    std::optional<InjectionTargetContext> targetContext =
        [self currentInjectionTargetContext];
    if (!targetContext) {
      return;
    }
    const InjectionTargetContext context = std::move(*targetContext);
    if (!passwordField) {
      [self fillLastSelectedFieldWithString:content
                                    context:context
                            jumpToNextField:jumpToNextField];
      return;
    }

    if ([self.reauthenticationModule canAttemptReauth]) {
      NSString* reason = l10n_util::GetNSString(IDS_IOS_AUTOFILL_REAUTH_REASON);
      __weak __typeof(self) weakSelf = self;
      auto completionHandler = ^(ReauthenticationResult result) {
        if (result != ReauthenticationResult::kFailure) {
          UmaHistogramEnumeration("IOS.Reauth.Password.ManualFallback",
                                  ReauthenticationEvent::kSuccess);
          [weakSelf fillLastSelectedFieldWithString:content
                                            context:context
                                    jumpToNextField:jumpToNextField];
        } else {
          UmaHistogramEnumeration("IOS.Reauth.Password.ManualFallback",
                                  ReauthenticationEvent::kFailure);
        }
      };

      [self.reauthenticationModule
          attemptReauthWithLocalizedReason:reason
                      canReusePreviousAuth:YES
                                   handler:completionHandler];
    } else {
      UmaHistogramEnumeration("IOS.Reauth.Password.ManualFallback",
                              ReauthenticationEvent::kMissingPasscode);
      [self fillLastSelectedFieldWithString:content
                                    context:context
                            jumpToNextField:jumpToNextField];
    }
  }
}

- (void)autofillFormWithCredential:(ManualFillCredential*)credential
                      shouldReauth:(BOOL)shouldReauth
                 requiresSameFrame:(BOOL)requiresSameFrame {
  if ((requiresSameFrame && ![self isFocusInRecordedFrame]) ||
      ![self canUserInjectInPasswordField:NO requiresHTTPS:YES]) {
    return;
  }

  // Store the context to make sure it isn't modified during the reauth process.
  std::optional<InjectionTargetContext> targetContext =
      [self currentInjectionTargetContext];
  if (!targetContext) {
    return;
  }
  const InjectionTargetContext context = std::move(*targetContext);

  __weak __typeof(self) weakSelf = self;
  auto actionBlock = ^(BOOL wasReauthenticated) {
    if (credential.passkeyCredentialId.length > 0) {
      [weakSelf selectPasskeyWithCredential:credential
                                    context:context
                           markUserVerified:wasReauthenticated];
    } else {
      [weakSelf fillFormWithPasswordCredential:credential context:context];
    }
  };

  if (shouldReauth && [self.reauthenticationModule canAttemptReauth]) {
    NSString* reason = l10n_util::GetNSString(IDS_IOS_AUTOFILL_REAUTH_REASON);
    auto completionHandler = ^(ReauthenticationResult result) {
      if (result != ReauthenticationResult::kFailure) {
        actionBlock(result == ReauthenticationResult::kSuccess);
      }
    };

    [self.reauthenticationModule
        attemptReauthWithLocalizedReason:reason
                    canReusePreviousAuth:
                        [self canReusePreviousAuthForFrameID:context.frame_id]
                                 handler:completionHandler];
  } else {
    actionBlock(NO);
  }
}

- (void)autofillFormWithSuggestion:(FormSuggestion*)formSuggestion
                           atIndex:(NSInteger)index {
  // It is really odd to not have params here as getting a suggestion for the
  // manual fallback should correlate with a form activity.
  CHECK(_lastFocusedElementParams);
  if (![self isFocusInRecordedFrame]) {
    return;
  }

  // Do not pass the params yet as the client will wrap its own params around
  // the suggestion. This is to keep the status quo of how params are handled
  // when doing a manual fill.
  FormSuggestion* decoratedSuggestion =
      [FormSuggestion copy:formSuggestion
              andSetParams:std::nullopt
                  provider:[self providerForSuggestion:formSuggestion]];
  [self.formSuggestionClient didSelectSuggestion:decoratedSuggestion
                                         atIndex:index
                                      completion:nil];
}

- (BOOL)isActiveFormAPasswordForm {
  if (!_webStateList) {
    return NO;
  }
  web::WebState* activeWebState = _webStateList->GetActiveWebState();
  if (!activeWebState) {
    return NO;
  }

  PasswordTabHelper* tabHelper =
      PasswordTabHelper::FromWebState(activeWebState);
  if (!tabHelper) {
    return NO;
  }

  const password_manager::PasswordForm* observedForm =
      [self currentPasswordFormFromWebState:activeWebState tabHelper:tabHelper];

  return observedForm != nullptr;
}

- (url::Origin)activeWebFrameOrigin {
  web::WebFrame* frame = [self activeWebFrame];
  return frame ? frame->GetSecurityOrigin() : url::Origin();
}

- (std::string)activeWebFrameID {
  web::WebFrame* frame = [self activeWebFrame];
  return frame ? frame->GetFrameId() : std::string();
}

#pragma mark - FormActivityObserver

- (void)webState:(web::WebState*)webState
    didRegisterFormActivity:(const autofill::FormActivityParams&)params
                    inFrame:(web::WebFrame*)frame {
  // Ignore non-user triggered events so page JS can't control which fields
  // receive data.
  if (params.type != autofill::FormActivityParams::ActivityType::kFocus ||
      !params.has_user_gesture) {
    return;
  }
  _lastFocusedElementParams = params;
  self.lastFocusedElementSecure =
      autofill::IsContextSecureForWebState(webState);
  self.lastFocusedElementPasswordField =
      params.field_type == autofill::FormActivityParams::FieldType::kObfuscated;
  DCHECK(frame);
  self.lastFocusedElementFrameIdentifier = frame->GetFrameId();
  _lastFocusedElementOrigin = frame->GetSecurityOrigin();
  _lastFocusedWebState = webState ? webState->GetWeakPtr() : nullptr;
  if (!GURL::SchemeIsCryptographic(_lastFocusedElementOrigin.scheme())) {
    self.lastFocusedElementSecure = NO;
  }
}

#pragma mark - Private

// Returns the currently focused web frame in the active web state if it still
// belongs to the focused web state and retains `_lastFocusedElementOrigin`.
- (web::WebFrame*)activeWebFrame {
  if (!_webStateList) {
    return nullptr;
  }
  web::WebState* activeWebState = _webStateList->GetActiveWebState();
  if (!activeWebState || activeWebState != _lastFocusedWebState.get()) {
    return nullptr;
  }
  web::WebFrame* frame =
      [self activeWebFrameFromWebState:activeWebState
                               frameId:self.lastFocusedElementFrameIdentifier];
  if (!frame ||
      !frame->GetSecurityOrigin().IsSameOriginWith(_lastFocusedElementOrigin)) {
    return nullptr;
  }
  return frame;
}

// Captures the target web state, frame, origin, and field/form IDs for the
// currently focused frame, or returns `std::nullopt` if no valid focused frame
// is active.
- (std::optional<InjectionTargetContext>)currentInjectionTargetContext {
  web::WebFrame* frame = [self activeWebFrame];
  if (!frame) {
    return std::nullopt;
  }
  web::WebState* activeWebState = _webStateList->GetActiveWebState();
  return InjectionTargetContext{
      .web_state = activeWebState->GetWeakPtr(),
      .frame_id = frame->GetFrameId(),
      .frame_origin = frame->GetSecurityOrigin(),
      .field_id = [self lastFocusedElementUniqueID],
      .form_id = [self lastFocusedElementFormIdentifier]};
}

// Returns the web frame with `frameId` associated with the given `webState`.
- (web::WebFrame*)activeWebFrameFromWebState:(web::WebState*)webState
                                     frameId:(const std::string&)frameId {
  if (!webState || webState->IsBeingDestroyed()) {
    return nullptr;
  }
  autofill::AutofillJavaScriptFeature* feature =
      autofill::AutofillJavaScriptFeature::GetInstance();
  web::WebFramesManager* framesManager = feature->GetWebFramesManager(webState);
  return framesManager ? framesManager->GetFrameWithId(frameId) : nullptr;
}

// Returns the web frame matching `context` if it still belongs to the same
// `WebState` and retains the same security origin as when `context` was
// captured.
- (web::WebFrame*)activeWebFrameFromWebState:(web::WebState*)webState
                                     context:(const InjectionTargetContext&)
                                                 context {
  if (!webState || !context.web_state || webState != context.web_state.get()) {
    return nullptr;
  }
  web::WebFrame* frame = [self activeWebFrameFromWebState:webState
                                                  frameId:context.frame_id];
  if (!frame ||
      !frame->GetSecurityOrigin().IsSameOriginWith(context.frame_origin)) {
    return nullptr;
  }
  return frame;
}

// Injects the passed `string` to the active field and optionally jumps to the
// next field.
- (void)fillLastSelectedFieldWithString:(NSString*)string
                                context:(const InjectionTargetContext&)context
                        jumpToNextField:(BOOL)jumpToNextField {
  if (!_webStateList) {
    return;
  }
  web::WebState* activeWebState = _webStateList->GetActiveWebState();
  if (!activeWebState) {
    return;
  }

  web::WebFrame* activeWebFrame =
      [self activeWebFrameFromWebState:activeWebState context:context];
  if (!activeWebFrame) {
    return;
  }

  RecordPasswordAutofilledStat(activeWebState);

  base::DictValue data;
  data.Set("renderer_id", static_cast<int>(context.field_id.value()));
  data.Set("value", base::SysNSStringToUTF16(string));
  data.Set("should_insert_at_cursor", false);
  __weak __typeof(self) weakSelf = self;
  NSString* frameID = base::SysUTF8ToNSString(context.frame_id);
  autofill::AutofillJavaScriptFeature::GetInstance()->FillActiveFormField(
      activeWebFrame, std::move(data), base::BindOnce(^(BOOL success) {
        if (jumpToNextField) {
          [weakSelf jumpToNextFieldWithFrameId:frameID];
        }
      }));
}

// Attempts to jump to the next field in the current form.
- (void)jumpToNextFieldWithFrameId:(NSString*)frameId {
  FormInputAccessoryViewHandler* handler =
      [[FormInputAccessoryViewHandler alloc] init];
  if (!_webStateList) {
    return;
  }
  handler.webState = _webStateList->GetActiveWebState();
  [handler setLastFocusFormActivityWebFrameID:frameId];
  [handler selectNextElementWithoutButtonPress];
}

// Fills the current form with the given `credential`. Only works if the current
// form is a password form, otherwise it's a no-op.
- (void)fillFormWithPasswordCredential:(ManualFillCredential*)credential
                               context:(const InjectionTargetContext&)context {
  if (!_webStateList) {
    return;
  }
  web::WebState* activeWebState = _webStateList->GetActiveWebState();
  if (!activeWebState) {
    return;
  }

  PasswordTabHelper* tabHelper =
      PasswordTabHelper::FromWebState(activeWebState);
  if (!tabHelper) {
    return;
  }

  const password_manager::PasswordForm* observedForm =
      [self currentPasswordFormFromWebState:activeWebState
                                  tabHelper:tabHelper
                                    context:context];
  if (!observedForm) {
    return;
  }

  FillData fillData = [self makeFillDataForCredential:credential
                                          currentForm:*observedForm
                                              context:context];
  SharedPasswordController* sharedPasswordController =
      tabHelper->GetSharedPasswordController();
  [self fillFormWithFillData:fillData
                    webState:activeWebState
                  formHelper:sharedPasswordController.formHelper
                     context:context];
}

// Returns the observed parsed password form to which the last focused field
// belongs. Might return `nil` if the PasswordManager doesn't observe any parsed
// form.
- (const password_manager::PasswordForm*)
    currentPasswordFormFromWebState:(web::WebState*)webState
                          tabHelper:(PasswordTabHelper*)tabHelper {
  std::optional<InjectionTargetContext> context =
      [self currentInjectionTargetContext];
  if (!context) {
    return nullptr;
  }
  return [self currentPasswordFormFromWebState:webState
                                     tabHelper:tabHelper
                                       context:*context];
}

- (const password_manager::PasswordForm*)
    currentPasswordFormFromWebState:(web::WebState*)webState
                          tabHelper:(PasswordTabHelper*)tabHelper
                            context:(const InjectionTargetContext&)context {
  password_manager::PasswordManager* passwordManager =
      tabHelper->GetPasswordManager();
  CHECK(passwordManager);

  web::WebFrame* frame = [self activeWebFrameFromWebState:webState
                                                  context:context];
  if (!frame) {
    return nil;
  }

  password_manager::PasswordManagerDriver* driver =
      IOSPasswordManagerDriverFactory::FromWebStateAndWebFrame(webState, frame);
  if (!driver) {
    return nullptr;
  }

  return passwordManager->GetParsedObservedForm(driver, context.field_id);
}

// Creates and returns FillData for the given `credential`.
- (FillData)makeFillDataForCredential:(ManualFillCredential*)credential
                          currentForm:
                              (const password_manager::PasswordForm&)currentForm
                              context:(const InjectionTargetContext&)context {
  FillData fillData;
  fillData.origin = credential.URL;
  fillData.form_id = context.form_id;
  fillData.username_element_id = currentForm.username_element_renderer_id;
  fillData.username_value = base::SysNSStringToUTF16(credential.username);
  fillData.password_element_id = currentForm.password_element_renderer_id;
  fillData.password_value = base::SysNSStringToUTF16(credential.password);

  return fillData;
}

// Uses `fillData` to fill a password form.
- (void)fillFormWithFillData:(FillData)fillData
                    webState:(web::WebState*)webState
                  formHelper:(PasswordFormHelper*)formHelper
                     context:(const InjectionTargetContext&)context {
  web::WebFrame* activeWebFrame = [self activeWebFrameFromWebState:webState
                                                           context:context];
  if (!activeWebFrame) {
    return;
  }

  __weak __typeof(self) weakSelf = self;
  base::WeakPtr<web::WebState> weakWebState = webState->GetWeakPtr();
  [formHelper fillPasswordFormWithFillData:fillData
                                   inFrame:activeWebFrame
                          triggeredOnField:context.field_id
                         triggerSubmission:NO
                         completionHandler:^(BOOL success) {
                           if (success && weakWebState &&
                               !weakWebState->IsBeingDestroyed()) {
                             RecordPasswordAutofilledStat(weakWebState.get());
                             [weakSelf announceFormWasFilled];
                           }
                         }];
}

// Announces by VoiceOver that the form was filled.
- (void)announceFormWasFilled {
  if (!UIAccessibilityIsVoiceOverRunning()) {
    return;
  }

  // The announcement is done asynchronously with a certain delay to make sure
  // it is not interrupted by (almost) immediate standard announcements.
  dispatch_after(
      dispatch_time(DISPATCH_TIME_NOW,
                    kA11yAnnouncementQueueDelay.InNanoseconds()),
      dispatch_get_main_queue(), ^{
        // Use the queue flag to preserve standard announcements, they are
        // conveyed first and then announce this message. This is a tradeoff as
        // there is no control over the standard utterances (they are
        // interrupting) and it is not desirable to interrupt them. Hence
        // acceptance announcement is done after standard ones (which takes
        // seconds).
        NSAttributedString* message = [[NSAttributedString alloc]
            initWithString:l10n_util::GetNSString(
                               IDS_AUTOFILL_A11Y_ANNOUNCE_FILLED_FORM)
                attributes:@{
                  UIAccessibilitySpeechAttributeQueueAnnouncement : @YES
                }];
        UIAccessibilityPostNotification(UIAccessibilityAnnouncementNotification,
                                        message);
      });
}

// Returns the renderer ID of the last focused field. Returns the default
// renderer ID if there are no params.
- (autofill::FieldRendererId)lastFocusedElementUniqueID {
  return _lastFocusedElementParams.value_or(autofill::FormActivityParams())
      .field_renderer_id;
}

// Returns the renderer ID of the last focused form. Returns the default
// renderer ID if there are no params.
- (autofill::FormRendererId)lastFocusedElementFormIdentifier {
  return _lastFocusedElementParams.value_or(autofill::FormActivityParams())
      .form_renderer_id;
}

// Returns the provider that matches the type of `suggestion`. Returns nil if
// no provider can be determined.
- (id<FormSuggestionProvider>)providerForSuggestion:
    (FormSuggestion*)suggestion {
  if (IsSupportedSuggestion(suggestion)) {
    if (!_webStateList) {
      return nil;
    }
    return _autofillProviderGetter.Run(_webStateList->GetActiveWebState());
  }

  // The manual fill injector should not use Suggestion objects for any other
  // types, even password types.
  SCOPED_CRASH_KEY_NUMBER("ManualFillInjection", "suggestion_type",
                          static_cast<int>(suggestion.type));
  NOTREACHED();

  return nil;
}

// Selects the passkey associated with the credential.
- (void)selectPasskeyWithCredential:(ManualFillCredential*)credential
                            context:(const InjectionTargetContext&)context
                   markUserVerified:(BOOL)markUserVerified {
  web::WebState* activeWebState =
      _webStateList ? _webStateList->GetActiveWebState() : nullptr;
  if (!activeWebState || ![self activeWebFrameFromWebState:activeWebState
                                                   context:context]) {
    return;
  }

  webauthn::IOSWebAuthnCredentialsDelegate* delegate =
      [self webAuthnCredentialsDelegateForFrameID:context.frame_id];
  if (!delegate) {
    return;
  }

  std::string credentialIdString =
      base::SysNSStringToUTF8(credential.passkeyCredentialId);

  if (markUserVerified) {
    delegate->MarkPasskeyAsUserVerified(credentialIdString);
  }
  delegate->SelectPasskey(credentialIdString, base::DoNothing());
}

// Returns whether the previous authentication can be reused for the given
// frame ID.
- (BOOL)canReusePreviousAuthForFrameID:(const std::string&)frameID {
  webauthn::IOSWebAuthnCredentialsDelegate* delegate =
      [self webAuthnCredentialsDelegateForFrameID:frameID];
  return delegate && delegate->CanReusePreviousSigninAuth();
}

// Returns the WebAuthn credentials delegate for the given frame ID.
- (webauthn::IOSWebAuthnCredentialsDelegate*)
    webAuthnCredentialsDelegateForFrameID:(const std::string&)frameID {
  web::WebState* activeWebState =
      _webStateList ? _webStateList->GetActiveWebState() : nullptr;
  if (!activeWebState || activeWebState->IsBeingDestroyed()) {
    return nullptr;
  }

  webauthn::IOSWebAuthnCredentialsDelegateFactory* factory =
      webauthn::IOSWebAuthnCredentialsDelegateFactory::FromWebState(
          activeWebState);
  return factory ? factory->GetDelegateForFrameId(frameID) : nullptr;
}

@end
