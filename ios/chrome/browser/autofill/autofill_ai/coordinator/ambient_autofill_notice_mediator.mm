// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/autofill/autofill_ai/coordinator/ambient_autofill_notice_mediator.h"

#import <string_view>

#import "base/metrics/histogram_functions.h"
#import "components/autofill/core/browser/integrators/personal_context/personal_context_autofill_util.h"
#import "components/autofill/core/browser/integrators/personal_context/personal_context_notice_tracker.h"
#import "components/autofill/ios/browser/autofill_client_ios.h"
#import "components/autofill/ios/browser/autofill_suggestion_controller_ios.h"
#import "components/prefs/pref_service.h"
#import "ios/chrome/browser/autofill/model/bottom_sheet/autofill_bottom_sheet_tab_helper.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/public/commands/autofill_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/web/public/web_state.h"

namespace {

// The UMA histogram to log Ambient Autofill notice interactions.
constexpr std::string_view kNoticeInteractionsHistogram =
    "PersonalContext.AmbientAutofill.NoticeInteractions";

// Outcomes of interaction with the Ambient autofill notice bottom sheet.
// LINT.IfChange(PopupNoticeInteractions)
enum class PopupNoticeInteractions {
  kShown = 0,
  kAcknowledged = 1,
  kDismissed = 2,
  kLinkButtonClicked = 3,
  kMaxValue = kLinkButtonClicked,
};
// LINT.ThenChange(
//     //tools/metrics/histograms/metadata/personal_context/enums.xml:PopupNoticeInteractions
// )

// Returns the `AutofillClientIOS` for `web_state`, or nullptr if unavailable.
autofill::AutofillClientIOS* GetAutofillClient(web::WebState* web_state) {
  return web_state ? autofill::AutofillClientIOS::FromWebState(web_state)
                   : nullptr;
}

}  // namespace

@implementation AmbientAutofillNoticeMediator {
  // WebState associated with the active tab.
  base::WeakPtr<web::WebState> _webState;
  // Parameters of the form activity that triggered the notice.
  autofill::FormActivityParams _params;
  // Handler for dispatching Autofill commands.
  __weak id<AutofillCommands> _autofillHandler;
  // Handler for dispatching Settings commands.
  __weak id<SettingsCommands> _settingsHandler;
}

- (instancetype)initWithWebState:(base::WeakPtr<web::WebState>)webState
                          params:(const autofill::FormActivityParams&)params
                 autofillHandler:(id<AutofillCommands>)autofillHandler
                 settingsHandler:(id<SettingsCommands>)settingsHandler {
  self = [super init];
  if (self) {
    _webState = webState;
    _params = params;
    _autofillHandler = autofillHandler;
    _settingsHandler = settingsHandler;
  }
  return self;
}

#pragma mark - Public

- (void)recordNoticeShown {
  base::UmaHistogramEnumeration(kNoticeInteractionsHistogram,
                                PopupNoticeInteractions::kShown);
  autofill::AutofillClientIOS* client = GetAutofillClient(_webState.get());
  autofill::PersonalContextNoticeTracker* tracker =
      client ? client->GetPersonalContextNoticeTracker() : nullptr;
  if (!tracker) {
    return;
  }
  tracker->RecordAmbientAutofillNoticeImpression(
      autofill::GenerateSuggestionUiSessionId());
}

- (void)didAcknowledgeNotice {
  base::UmaHistogramEnumeration(kNoticeInteractionsHistogram,
                                PopupNoticeInteractions::kAcknowledged);
  [self markNoticeAcknowledged];
  if (_webState) {
    AutofillBottomSheetTabHelper* tabHelper =
        AutofillBottomSheetTabHelper::FromWebState(_webState.get());
    if (tabHelper) {
      tabHelper->RefocusElementIfNeeded(_params.frame_id);
    }
  }
  [_autofillHandler dismissAmbientAutofillNotice];
}

- (void)didTapSettings {
  base::UmaHistogramEnumeration(kNoticeInteractionsHistogram,
                                PopupNoticeInteractions::kLinkButtonClicked);
  [self markNoticeAcknowledged];
  [_settingsHandler showSuggestionsFromGemini];
}

- (void)didDismissNotice {
  base::UmaHistogramEnumeration(kNoticeInteractionsHistogram,
                                PopupNoticeInteractions::kDismissed);
  [_autofillHandler dismissAmbientAutofillNotice];
}

#pragma mark - Private

// Marks the Ambient Autofill notice as acknowledged in profile preferences.
- (void)markNoticeAcknowledged {
  autofill::AutofillClientIOS* client = GetAutofillClient(_webState.get());
  PrefService* prefs = client ? client->GetPrefs() : nullptr;
  if (!prefs) {
    return;
  }
  autofill::MarkPersonalContextAmbientAutofillNoticeAsAcknowledged(prefs);
  prefs->SetBoolean(prefs::kAmbientAutofillNoticeExplicitlyAcknowledged, true);
}

@end
