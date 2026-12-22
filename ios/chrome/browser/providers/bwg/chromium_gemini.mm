// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "base/functional/bind.h"
#import "base/location.h"
#import "base/task/sequenced_task_runner.h"
#import "ios/public/provider/chrome/browser/bwg/gemini_api.h"

namespace ios::provider {

void ConfigureWithStartupConfiguration(
    GeminiStartupConfiguration* gemini_startup_configuration) {}

void StartGeminiOverlay(GeminiConfiguration* gemini_configuration) {}

id<BWGGatewayProtocol> CreateGeminiGateway() {
  return nil;
}

void CheckGeminiEligibility(AuthenticationService* auth_service,
                            GeminiEligibilityCallback completion) {}

void ConfirmNavigationToOrigin(
    AuthenticationService* auth_service,
    NSString* conversation_id,
    const url::Origin& destination_origin,
    GeminiNavigationConfirmationCallback completion) {
  if (completion) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(completion, NO));
  }
}

void ResetGemini() {}

void StopGeminiResponse(NSString* conversation_id) {}

void UpdatePageAttachmentState(
    GeminiPageContextAttachmentState gemini_attachment_state) {}

void UpdatePromptAction(gemini::EntryPoint entry_point,
                        NSString* prepopulated_prompt,
                        bool should_auto_submit) {}

void UpdatePromptAction(gemini::InputType input_type,
                        NSString* prepopulated_prompt,
                        bool should_auto_submit) {}

void UpdateActivePageContext(GeminiPageContext* gemini_page_context,
                             NSArray<GeminiPageContext*>* shared_tabs) {}

NSArray<GeminiSettingsMetadata*>* GetEligibleSettings(
    AuthenticationService* auth_service) {
  return nil;
}

GeminiSettingsAction* ActionForSettingsContext(GeminiSettingsContext context) {
  return nil;
}

void UpdateOverlayOffsetWithOpacity(CGFloat offset, CGFloat opacity) {}

void UpdateDetentHeights(CGFloat collapsed_height, CGFloat extended_height) {}

void UpdateGeminiViewState(GeminiViewState view_state, bool animated) {}

GeminiViewState GetCurrentGeminiViewState() {
  return GeminiViewState::kUnknown;
}

void RequestUIChange(GeminiUIElementType ui_element_type) {}

void AttachImage(UIImage* image) {}

GeminiClientMode GetCurrentClientMode() {
  return GeminiClientMode::kUnknown;
}

GeminiPageContextAttachmentState GetCurrentPageContextAttachmentState() {
  return GeminiPageContextAttachmentState::kUnknown;
}

void SwitchToMode(GeminiViewMode mode, bool animated) {}

void SwitchToMode(GeminiViewMode mode,
                  GeminiViewState target_state,
                  bool animated) {}

GeminiViewMode GetCurrentMode() {
  return GeminiViewMode::kUnknown;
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
  return nil;
}

void SetShouldShowSuggestionChips(bool should_show) {}

void SetShouldShowInputPlate(bool should_show) {}

void FocusInputPlate() {}

void SetShouldShowHeader(bool should_show) {}

void StartNewGeminiChat() {}

NSArray<GeminiHeaderMenuItem*>* GetEligibleGeminiHeaderMenuItems() {
  return nil;
}

void PerformGeminiHeaderMenuAction(GeminiHeaderMenuIdentifier identifier) {}

void SetBlockQuerySubmissionWhileLoading(bool block_submission) {}

void SetShowPageLoadingSnackbarOnOpeningInvocation(bool show_snackbar) {}

void ShowAccountSnackbar() {}

UIViewController* GetFloatyViewControllerWithConfiguration(
    GeminiConfiguration* gemini_configuration) {
  return nil;
}

bool IsFeatureModeDisabledByQuota(GeminiFeatureMode feature_mode) {
  return false;
}

NSDate* GetRefillDateForFeatureMode(GeminiFeatureMode feature_mode) {
  return nil;
}

void ForceRefreshQuotaInfo() {}

}  // namespace ios::provider
