// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <UIKit/UIKit.h>

#import <optional>

#import "base/functional/bind.h"
#import "base/location.h"
#import "base/task/sequenced_task_runner.h"
#import "ios/public/provider/chrome/browser/bwg/bwg_gateway_protocol.h"
#import "ios/public/provider/chrome/browser/bwg/gemini_api.h"

@interface FakeBWGGateway : NSObject <BWGGatewayProtocol>
@end

@implementation FakeBWGGateway
@synthesize actuationHandler = _actuationHandler;
@synthesize cameraHandler = _cameraHandler;
@synthesize consentProviderHandler = _consentProviderHandler;
@synthesize customUIHandler = _customUIHandler;
@synthesize pageStateChangeHandler = _pageStateChangeHandler;
@synthesize sessionHandler = _sessionHandler;
@synthesize suggestionHandler = _suggestionHandler;
@synthesize tabPickerHandler = _tabPickerHandler;
@end

namespace ios::provider {

static GeminiStartupConfiguration* g_last_startup_configuration = nil;

void ConfigureWithStartupConfiguration(
    GeminiStartupConfiguration* startup_configuration) {
  g_last_startup_configuration = startup_configuration;
}

GeminiStartupConfiguration* GetLastStartupConfiguration() {
  return g_last_startup_configuration;
}

static GeminiConfiguration* g_last_start_gemini_overlay_configuration = nil;
static GeminiConfiguration* g_last_floaty_view_controller_configuration = nil;

void StartGeminiOverlay(GeminiConfiguration* gemini_configuration) {
  g_last_start_gemini_overlay_configuration = gemini_configuration;
}

GeminiConfiguration* GetLastStartGeminiOverlayConfiguration() {
  return g_last_start_gemini_overlay_configuration;
}

GeminiConfiguration* GetLastFloatyViewControllerConfiguration() {
  return g_last_floaty_view_controller_configuration;
}

id<BWGGatewayProtocol> CreateGeminiGateway() {
  return [[FakeBWGGateway alloc] init];
}

void CheckGeminiEligibility(AuthenticationService* auth_service,
                            GeminiEligibilityCallback completion) {}

static void (^g_navigation_confirmation_callback)(
    AuthenticationService* auth_service,
    NSString* conversation_id,
    const url::Origin& destination_origin,
    GeminiNavigationConfirmationCallback completion) = nil;

void SetNavigationConfirmationCallback(
    void (^callback)(AuthenticationService* auth_service,
                     NSString* conversation_id,
                     const url::Origin& destination_origin,
                     GeminiNavigationConfirmationCallback completion)) {
  g_navigation_confirmation_callback = [callback copy];
}

void ConfirmNavigationToOrigin(
    AuthenticationService* auth_service,
    NSString* conversation_id,
    const url::Origin& destination_origin,
    GeminiNavigationConfirmationCallback completion) {
  if (g_navigation_confirmation_callback) {
    g_navigation_confirmation_callback(auth_service, conversation_id,
                                       destination_origin, completion);
    return;
  }
  if (completion) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(completion, NO));
  }
}

static GeminiViewState g_current_view_state = GeminiViewState::kUnknown;
static GeminiViewMode g_current_mode = GeminiViewMode::kUnknown;
static GeminiPageContextAttachmentState g_current_attachment_state =
    GeminiPageContextAttachmentState::kUnknown;
static std::optional<gemini::EntryPoint>
    g_last_update_prompt_action_entry_point;
static std::optional<gemini::InputType> g_last_update_prompt_action_input_type;
static NSString* g_last_update_prompt_action_prompt = nil;
static BOOL g_last_update_prompt_action_should_auto_submit = NO;

static bool g_mock_feature_mode_disabled_by_quota = false;
static NSDate* g_mock_refill_date = nil;
static bool g_force_refresh_quota_info_called = false;
static int g_update_active_page_context_call_count = 0;
static UIImage* g_last_attached_image = nil;
static std::optional<bool> g_last_should_show_suggestion_chips;
static std::optional<bool> g_last_should_show_input_plate;
static bool g_focus_input_plate_called = false;
static std::optional<bool> g_last_should_show_header;
static std::optional<bool> g_last_block_query_submission_while_loading;
static std::optional<bool>
    g_last_show_page_loading_snackbar_on_opening_invocation;
static bool g_show_account_snackbar_called = false;
static UIView* g_mock_live_voice_captions_view = nil;
static void (^g_stop_gemini_response_callback)(NSString* conversation_id) = nil;

void ResetGemini() {
  g_last_startup_configuration = nil;
  g_current_mode = GeminiViewMode::kUnknown;
  g_current_view_state = GeminiViewState::kUnknown;
  g_current_attachment_state = GeminiPageContextAttachmentState::kUnknown;
  g_last_update_prompt_action_entry_point.reset();
  g_last_update_prompt_action_input_type.reset();
  g_last_update_prompt_action_prompt = nil;
  g_last_update_prompt_action_should_auto_submit = NO;
  g_mock_feature_mode_disabled_by_quota = false;
  g_mock_refill_date = nil;
  g_force_refresh_quota_info_called = false;
  g_update_active_page_context_call_count = 0;
  g_last_attached_image = nil;
  g_last_should_show_suggestion_chips.reset();
  g_last_should_show_input_plate.reset();
  g_focus_input_plate_called = false;
  g_last_should_show_header.reset();
  g_last_block_query_submission_while_loading.reset();
  g_last_show_page_loading_snackbar_on_opening_invocation.reset();
  g_show_account_snackbar_called = false;
  g_mock_live_voice_captions_view = nil;
  g_last_start_gemini_overlay_configuration = nil;
  g_last_floaty_view_controller_configuration = nil;
  g_navigation_confirmation_callback = nil;
  g_stop_gemini_response_callback = nil;
}

void SetStopGeminiResponseCallback(
    void (^callback)(NSString* conversation_id)) {
  g_stop_gemini_response_callback = [callback copy];
}

void StopGeminiResponse(NSString* conversation_id) {
  if (g_stop_gemini_response_callback) {
    g_stop_gemini_response_callback(conversation_id);
  }
}

void UpdatePageAttachmentState(
    GeminiPageContextAttachmentState gemini_attachment_state) {
  g_current_attachment_state = gemini_attachment_state;
}

void UpdateActivePageContext(GeminiPageContext* gemini_page_context,
                             NSArray<GeminiPageContext*>* shared_tabs) {
  g_update_active_page_context_call_count++;
}

int GetUpdateActivePageContextCallCount() {
  return g_update_active_page_context_call_count;
}

NSArray<GeminiSettingsMetadata*>* GetEligibleSettings(
    AuthenticationService* auth_service) {
  return nil;
}

GeminiSettingsAction* ActionForSettingsContext(GeminiSettingsContext context) {
  return nil;
}

void UpdateOverlayOffsetWithOpacity(CGFloat offset, CGFloat opacity) {}

void UpdateDetentHeights(CGFloat collapsed_height, CGFloat extended_height) {}

void UpdateGeminiViewState(GeminiViewState view_state) {
  g_current_view_state = view_state;
}

void UpdateGeminiViewState(GeminiViewState view_state, bool animated) {
  g_current_view_state = view_state;
}

void UpdatePromptAction(gemini::EntryPoint entry_point,
                        NSString* prepopulated_prompt,
                        bool should_auto_submit) {
  g_last_update_prompt_action_entry_point = entry_point;
  g_last_update_prompt_action_prompt = [prepopulated_prompt copy];
  g_last_update_prompt_action_should_auto_submit = should_auto_submit;
}

void UpdatePromptAction(gemini::InputType input_type,
                        NSString* prepopulated_prompt,
                        bool should_auto_submit) {
  g_last_update_prompt_action_input_type = input_type;
  g_last_update_prompt_action_prompt = [prepopulated_prompt copy];
  g_last_update_prompt_action_should_auto_submit = should_auto_submit;
}

std::optional<gemini::EntryPoint> GetLastUpdatePromptActionEntryPoint() {
  return g_last_update_prompt_action_entry_point;
}

std::optional<gemini::InputType> GetLastUpdatePromptActionInputType() {
  return g_last_update_prompt_action_input_type;
}

NSString* GetLastUpdatePromptActionPrompt() {
  return g_last_update_prompt_action_prompt;
}

BOOL GetLastUpdatePromptActionShouldAutoSubmit() {
  return g_last_update_prompt_action_should_auto_submit;
}

GeminiViewState GetCurrentGeminiViewState() {
  return g_current_view_state;
}

void RequestUIChange(GeminiUIElementType ui_element_type) {}

void AttachImage(UIImage* image) {
  g_last_attached_image = image;
}

UIImage* GetLastAttachedImage() {
  return g_last_attached_image;
}

GeminiClientMode GetCurrentClientMode() {
  return GeminiClientMode::kUnknown;
}

GeminiPageContextAttachmentState GetCurrentPageContextAttachmentState() {
  return g_current_attachment_state;
}

void SwitchToMode(GeminiViewMode mode, bool animated) {
  g_current_mode = mode;
}

void SwitchToMode(GeminiViewMode mode,
                  GeminiViewState target_state,
                  bool animated) {
  g_current_mode = mode;
  if (target_state != GeminiViewState::kUnknown) {
    g_current_view_state = target_state;
  }
}

GeminiViewMode GetCurrentMode() {
  return g_current_mode;
}

void SetLiveStopButtonHidden(bool hidden) {}

bool IsLiveStopButtonHidden() {
  return false;
}

void SetLiveCaptionsNumberOfLines(int number_of_lines) {}

int GetLiveCaptionsNumberOfLines() {
  return 0;
}

UIView* GetLiveVoiceCaptionsView() {
  return g_mock_live_voice_captions_view;
}

void SetMockLiveVoiceCaptionsView(UIView* view) {
  g_mock_live_voice_captions_view = view;
}

void SetShouldShowSuggestionChips(bool should_show) {
  g_last_should_show_suggestion_chips = should_show;
}

std::optional<bool> GetLastShouldShowSuggestionChips() {
  return g_last_should_show_suggestion_chips;
}

void SetShouldShowInputPlate(bool should_show) {
  g_last_should_show_input_plate = should_show;
}

std::optional<bool> GetLastShouldShowInputPlate() {
  return g_last_should_show_input_plate;
}

void FocusInputPlate() {
  g_focus_input_plate_called = true;
}

bool WasFocusInputPlateCalled() {
  return g_focus_input_plate_called;
}

void SetShouldShowHeader(bool should_show) {
  g_last_should_show_header = should_show;
}

std::optional<bool> GetLastShouldShowHeader() {
  return g_last_should_show_header;
}

void StartNewGeminiChat() {}

NSArray<GeminiHeaderMenuItem*>* GetEligibleGeminiHeaderMenuItems() {
  return nil;
}

void PerformGeminiHeaderMenuAction(GeminiHeaderMenuIdentifier identifier) {}

void SetBlockQuerySubmissionWhileLoading(bool block_submission) {
  g_last_block_query_submission_while_loading = block_submission;
}

std::optional<bool> GetLastBlockQuerySubmissionWhileLoading() {
  return g_last_block_query_submission_while_loading;
}

void SetShowPageLoadingSnackbarOnOpeningInvocation(bool show_snackbar) {
  g_last_show_page_loading_snackbar_on_opening_invocation = show_snackbar;
}

std::optional<bool> GetLastShowPageLoadingSnackbarOnOpeningInvocation() {
  return g_last_show_page_loading_snackbar_on_opening_invocation;
}

void ShowAccountSnackbar() {
  g_show_account_snackbar_called = true;
}

bool WasShowAccountSnackbarCalled() {
  return g_show_account_snackbar_called;
}

UIViewController* GetFloatyViewControllerWithConfiguration(
    GeminiConfiguration* gemini_configuration) {
  g_last_floaty_view_controller_configuration = gemini_configuration;
  UIViewController* viewController = [[UIViewController alloc] init];
  UITextField* textField = [[UITextField alloc] init];
  textField.accessibilityIdentifier = @"GeminiTestTextField";
  [viewController.view addSubview:textField];
  return viewController;
}

void SetMockFeatureModeDisabledByQuota(bool disabled) {
  g_mock_feature_mode_disabled_by_quota = disabled;
}

void SetMockRefillDateForFeatureMode(NSDate* date) {
  g_mock_refill_date = date;
}

bool IsFeatureModeDisabledByQuota(GeminiFeatureMode feature_mode) {
  return g_mock_feature_mode_disabled_by_quota;
}

NSDate* GetRefillDateForFeatureMode(GeminiFeatureMode feature_mode) {
  return g_mock_refill_date;
}

void ForceRefreshQuotaInfo() {
  g_force_refresh_quota_info_called = true;
}

bool WasForceRefreshQuotaInfoCalled() {
  return g_force_refresh_quota_info_called;
}

void ResetForceRefreshQuotaInfoCalled() {
  g_force_refresh_quota_info_called = false;
}

}  // namespace ios::provider
