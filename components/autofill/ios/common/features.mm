// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "components/autofill/ios/common/features.h"

// Keep the alphabetical order.

// LINT.IfChange(autofill_allow_default_prevented_submission)
BASE_FEATURE(kAutofillAllowDefaultPreventedSubmission,
             base::FEATURE_ENABLED_BY_DEFAULT);
// LINT.ThenChange(/components/autofill/ios/form_util/resources/autofill_form_features.ts:autofill_allow_default_prevented_submission)

BASE_FEATURE(kAutofillClearLastInteractedFormInAllFramesIos,
             base::FEATURE_ENABLED_BY_DEFAULT);

// LINT.IfChange(autofill_count_form_submission_in_renderer)
BASE_FEATURE(kAutofillCountFormSubmissionInRenderer,
             base::FEATURE_ENABLED_BY_DEFAULT);
// LINT.ThenChange(//components/autofill/ios/form_util/resources/autofill_form_features.ts:autofill_count_form_submission_in_renderer)

// LINT.IfChange(autofill_dedupe_form_submission)
BASE_FEATURE(kAutofillDedupeFormSubmission, base::FEATURE_ENABLED_BY_DEFAULT);
// LINT.ThenChange(/components/autofill/ios/form_util/resources/autofill_form_features.ts:autofill_dedupe_form_submission)

// LINT.IfChange(autofill_email_verification)
BASE_FEATURE(kAutofillEmailVerification, base::FEATURE_DISABLED_BY_DEFAULT);
// LINT.ThenChange(/components/autofill/ios/form_util/resources/autofill_form_features.ts:autofill_email_verification)

BASE_FEATURE(kAutofillFixXhrForXframe, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kAutofillExtractFullUrlOnIOs, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kAutofillFormSubmissionEventsInCaptureMode,
             base::FEATURE_ENABLED_BY_DEFAULT);

// LINT.IfChange(autofill_ignore_tab_index_for_focusability_ios)
BASE_FEATURE(kAutofillIgnoreTabIndexForFocusabilityIos,
             base::FEATURE_ENABLED_BY_DEFAULT);
// LINT.ThenChange(//components/autofill/ios/form_util/resources/autofill_form_features.ts:autofill_ignore_tab_index_for_focusability_ios)

BASE_FEATURE(kAutofillPaymentsSheetDetachInvalidatedListenersIos,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kAutofillPaymentsSheetStateless,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kAutofillProcessFramesWhileLoadingIos,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kAutofillRejectFormSubmissionsWithoutUserGesture,
             base::FEATURE_DISABLED_BY_DEFAULT);

// LINT.IfChange(autofill_report_form_submission_errors)
BASE_FEATURE(kAutofillReportFormSubmissionErrors,
             base::FEATURE_DISABLED_BY_DEFAULT);
// LINT.ThenChange(/components/autofill/ios/form_util/resources/autofill_form_features.ts:autofill_report_form_submission_errors)

// LINT.IfChange(autofill_report_hidden_forms_ios)
BASE_FEATURE(kAutofillReportHiddenFormsIos, base::FEATURE_ENABLED_BY_DEFAULT);
// LINT.ThenChange(//components/autofill/ios/form_util/resources/autofill_form_features.ts:autofill_report_hidden_forms_ios)

// LINT.IfChange(autofill_scope_form_activity_to_focused_field_ios)
BASE_FEATURE(kAutofillScopeFormActivityToFocusedFieldIos,
             base::FEATURE_ENABLED_BY_DEFAULT);
// LINT.ThenChange(//components/autofill/ios/form_util/resources/autofill_form_features.ts:autofill_scope_form_activity_to_focused_field_ios)

BASE_FEATURE(kAutofillStickyInfobarIos, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kAutofillSubmissionDetectionFormSnapshotIos,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kAutofillSubmissionDetectionHiddenFormsIos,
             base::FEATURE_DISABLED_BY_DEFAULT);

// LINT.IfChange(autofill_submission_detection_iframes_ios)
BASE_FEATURE(kAutofillSubmissionDetectionIframesIos,
             base::FEATURE_DISABLED_BY_DEFAULT);
// LINT.ThenChange(//components/autofill/ios/form_util/resources/autofill_form_features.ts:autofill_submission_detection_iframes_ios)

BASE_FEATURE(kAutofillSubmissionDetectionNavigationIos,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kAutofillSuggestionPipelineIOS, base::FEATURE_DISABLED_BY_DEFAULT);

constexpr base::FeatureParam<AutofillSuggestionPipelineStage>::Option
    kAutofillSuggestionPipelineStageOptions[] = {
        {AutofillSuggestionPipelineStage::kLegacy, "0"},
        {AutofillSuggestionPipelineStage::kBAMAutofill, "1"},
        {AutofillSuggestionPipelineStage::kPAMPasswords, "2"}};

BASE_FEATURE_ENUM_PARAM(AutofillSuggestionPipelineStage,
                        kAutofillSuggestionPipelineStageParam,
                        &kAutofillSuggestionPipelineIOS,
                        kAutofillSuggestionPipelineStageParamName,
                        AutofillSuggestionPipelineStage::kLegacy,
                        &kAutofillSuggestionPipelineStageOptions);

// LINT.IfChange(autofill_support_content_editable_ios)
BASE_FEATURE(kAutofillSupportContentEditableIos,
             base::FEATURE_DISABLED_BY_DEFAULT);
// LINT.ThenChange(//components/autofill/ios/form_util/resources/autofill_form_features.ts:autofill_support_content_editable_ios)

// The Wallet private passes integration is only launched outside these
// countries.
// LINT.IfChange(WalletUnsupportedCountries)
#define WALLET_UNSUPPORTED_COUNTRIES                                          \
  "ao", "at", "au", "be", "bg", "br", "ca", "ch", "cy", "cz", "de", "dk",     \
      "dz", "ee", "es", "fi", "fr", "gb", "gr", "hr", "hu", "id", "ie", "in", \
      "is", "it", "jp", "kr", "li", "lt", "lu", "lv", "md", "mk", "ml", "mt", \
      "nl", "no", "om", "pl", "pt", "ro", "se", "si", "sk", "th"
// LINT.ThenChange(
//     //components/autofill/core/common/autofill_features.cc:WalletUnsupportedCountries,
//     //components/sync/base/features.cc:WalletUnsupportedCountries
// )
// LINT.IfChange(autofill_support_date_input)
BASE_FEATURE_WITH_COUNTRY_RESTRICTIONS(kAutofillSupportDateInput,
                                       base::FEATURE_DISABLED_FOR_COUNTRIES,
                                       WALLET_UNSUPPORTED_COUNTRIES);
// LINT.ThenChange(//components/autofill/ios/form_util/resources/autofill_form_features.ts:autofill_support_date_input)
#undef WALLET_UNSUPPORTED_COUNTRIES

BASE_FEATURE(kAutofillThrottleDocumentFormScanIos,
             base::FEATURE_ENABLED_BY_DEFAULT);
// Minimal period of time between the document form scanning batches.
extern const base::FeatureParam<int> kAutofillDocumentFormScanPeriodMs = {
    &kAutofillThrottleDocumentFormScanIos,
    /*name=*/"period-ms", /*default_value=*/250};

BASE_FEATURE(kAutofillThrottleDocumentFormScanForceFirstScanIos,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kAutofillThrottleFilteredDocumentFormScanIos,
             base::FEATURE_DISABLED_BY_DEFAULT);
// Minimal period of time between the filtered document form scanning batches.
extern const base::FeatureParam<int> kAutofillFilteredDocumentFormScanPeriodMs =
    {&kAutofillThrottleFilteredDocumentFormScanIos,
     /*name=*/"period-ms", /*default_value=*/250};

BASE_FEATURE(kAutofillUseInputEventManager, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kAutofillUseMainFrameSecurityOriginIos,
             base::FEATURE_ENABLED_BY_DEFAULT);
