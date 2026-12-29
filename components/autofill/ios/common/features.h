// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_IOS_COMMON_FEATURES_H_
#define COMPONENTS_AUTOFILL_IOS_COMMON_FEATURES_H_

#import "base/feature_list.h"
#import "base/metrics/field_trial_params.h"

// Features that are exclusive to iOS go here in alphabetical order.

// Allows detecting form submissions that are `defaultPrevented` by the page
// content.
BASE_DECLARE_FEATURE(kAutofillAllowDefaultPreventedSubmission);

// Clears the last interacted form of every frame in a submitted form,
// including frames nested in child frames, so that none of these frames
// submits the form again. Acts as a killswitch where the feature is enabled by
// default.
BASE_DECLARE_FEATURE(kAutofillClearLastInteractedFormInAllFramesIos);

// Record form submissions events that are detected in the renderer before they
// are processed. Act as a killswitch where the feature is enabled by default.
BASE_DECLARE_FEATURE(kAutofillCountFormSubmissionInRenderer);

// Dedupes form submission by only allowing one submission per form element.
// This feature is meant to be used when preventDefault()ed submit events are
// allowed (i.e. AutofillAllowDefaultPreventedSubmission enabled) which can
// allow submitting the form multiple times as post-submit navigation can be
// prevented.
BASE_DECLARE_FEATURE(kAutofillDedupeFormSubmission);

// Enables Email Verification Protocol on iOS.
BASE_DECLARE_FEATURE(kAutofillEmailVerification);

// Fix for XHR form submission detection when autofill across iframes is
// enabled.
BASE_DECLARE_FEATURE(kAutofillFixXhrForXframe);

// Extracts the full URL of the frame where the form is found.
BASE_DECLARE_FEATURE(kAutofillExtractFullUrlOnIOs);

// Listen to form submission events in capture mode before the events are
// propagated.
BASE_DECLARE_FEATURE(kAutofillFormSubmissionEventsInCaptureMode);

// Ignores the `tabindex` attribute when determining whether a form field is
// focusable, aligning iOS with Blink's Element::IsFocusable(). A negative
// `tabindex` only removes an element from the sequential focus order; it stays
// programmatically focusable and fillable.
BASE_DECLARE_FEATURE(kAutofillIgnoreTabIndexForFocusabilityIos);

// Detaches the listeners for the payments suggestion bottom sheet when the
// listeners are invalidated (i.e. the field type is no longer a credit card
// field).
BASE_DECLARE_FEATURE(kAutofillPaymentsSheetDetachInvalidatedListenersIos);

// Enables the stateless version of the payments suggestion bottom sheet that
// can directly pick the Autofill suggestions provider instead of intermediating
// via the FormSuggestionController.
BASE_DECLARE_FEATURE(kAutofillPaymentsSheetStateless);

// Scans frames for forms as soon as they become available, instead of waiting
// for the whole page, including subresources, to finish loading.
BASE_DECLARE_FEATURE(kAutofillProcessFramesWhileLoadingIos);

// Rejects form submission events if they lack user gesture.
BASE_DECLARE_FEATURE(kAutofillRejectFormSubmissionsWithoutUserGesture);

// Reports JS errors that occur upon handling form submission in the renderer.
BASE_DECLARE_FEATURE(kAutofillReportFormSubmissionErrors);

// Kill switch for reporting, from JS, the typed-in forms and fields that become
// hidden. `kAutofillSubmissionDetectionHiddenFormsIos` gates submitting them in
// the browser.
BASE_DECLARE_FEATURE(kAutofillReportHiddenFormsIos);

// Scopes keyboard accessory state and form activity event delivery to the
// active focused field. Acts as a kill switch.
BASE_DECLARE_FEATURE(kAutofillScopeFormActivityToFocusedFieldIos);

// Makes the autofill and password infobars sticky on iOS. The sticky infobar
// sticks there until navigating from an explicit user gesture (e.g. reload or
// load a new page from the omnibox). This includes the infobar UI and the
// badge. The badge may remain there after the infobar UI is dismissed from
// timeout but will be dismissed once navigating from an explicit user gesture.
BASE_DECLARE_FEATURE(kAutofillStickyInfobarIos);

// Updates the last interacted form with fields that the page adds later.
BASE_DECLARE_FEATURE(kAutofillSubmissionDetectionFormSnapshotIos);

// Records a submission when the last interacted form becomes hidden.
BASE_DECLARE_FEATURE(kAutofillSubmissionDetectionHiddenFormsIos);

// Records a submission when an iframe with user edits unloads, and tracks
// edits in tel, number, email, search, url and <select> fields.
BASE_DECLARE_FEATURE(kAutofillSubmissionDetectionIframesIos);

// Records a submission when a script navigates the page to a new document, and
// labels the submissions inferred from form removals after same-document
// navigations.
BASE_DECLARE_FEATURE(kAutofillSubmissionDetectionNavigationIos);

// Controls the progressive migration of Autofill and Password suggestion
// pipelines to BrowserAutofillManager and PasswordAutofillManager on iOS.
BASE_DECLARE_FEATURE(kAutofillSuggestionPipelineIOS);

inline constexpr char kAutofillSuggestionPipelineStageParamName[] = "stage";

enum class AutofillSuggestionPipelineStage {
  kLegacy = 0,
  kBAMAutofill = 1,
  kPAMPasswords = 2,
};

BASE_DECLARE_FEATURE_PARAM(AutofillSuggestionPipelineStage,
                           kAutofillSuggestionPipelineStageParam);

// Returns the active `AutofillSuggestionPipelineStage` configured by
// `kAutofillSuggestionPipelineIOS`.
inline AutofillSuggestionPipelineStage GetAutofillSuggestionPipelineStage() {
  if (!base::FeatureList::IsEnabled(kAutofillSuggestionPipelineIOS)) {
    return AutofillSuggestionPipelineStage::kLegacy;
  }
  return kAutofillSuggestionPipelineStageParam.Get();
}

// Enables support for contenteditable elements in Autofill on iOS.
BASE_DECLARE_FEATURE(kAutofillSupportContentEditableIos);

// Enables support for <input type="date"> fields in Autofill.
BASE_DECLARE_FEATURE_WITH_COUNTRY_RESTRICTIONS(kAutofillSupportDateInput);

// Throttles the document form scanning done for taking recurrent snapshots of
// the forms in the renderer by using scheduled batches. This doesn't throttle
// single form fetching (aka filtered form fetching), e.g. getting the latest
// snapshot of a form when handling a form activity, which is usually a more
// user visible operation that requires its own special throttling adjustment.
BASE_DECLARE_FEATURE(kAutofillThrottleDocumentFormScanIos);
extern const base::FeatureParam<int> kAutofillDocumentFormScanPeriodMs;

// Force the first document scan that is triggered when the frame is discovered
// to make the initial form data available as soon as possible to keep the
// status quo with how the initial document scanning was triggered prior to
// batching.
BASE_DECLARE_FEATURE(kAutofillThrottleDocumentFormScanForceFirstScanIos);

// Throttles the filtered document form scanning done for taking a snapshot of
// specific forms on the spot. Throttles with scheduled batches.
BASE_DECLARE_FEATURE(kAutofillThrottleFilteredDocumentFormScanIos);
extern const base::FeatureParam<int> kAutofillFilteredDocumentFormScanPeriodMs;

// Routes Autofill form activity (`focus`, `blur`, `input`, `change`) and user
// gesture verification through `web::InputEventManager` instead of trusting
// renderer `evt.isTrusted` or tab-global `is_user_interacting()`.
BASE_DECLARE_FEATURE(kAutofillUseInputEventManager);

// Uses the main `web::WebFrame`'s `GetSecurityOrigin()` (or an opaque origin
// when no main frame exists) for
// `AutofillClientIOS::GetLastCommittedPrimaryMainFrameOrigin()` instead of
// deriving the origin from the last committed URL. Acts as a kill switch.
BASE_DECLARE_FEATURE(kAutofillUseMainFrameSecurityOriginIos);

// Returns true if Autofill suggestions are routed through
// `BrowserAutofillManager` and `AutofillSuggestionControllerIOS`.
inline bool IsAutofillBAMSuggestionFlowEnabled() {
  return GetAutofillSuggestionPipelineStage() >=
         AutofillSuggestionPipelineStage::kBAMAutofill;
}

// Returns true if password suggestions are routed through
// `PasswordAutofillManager`.
inline bool IsPAMPasswordSuggestionFlowEnabled() {
  return GetAutofillSuggestionPipelineStage() >=
         AutofillSuggestionPipelineStage::kPAMPasswords;
}

#endif  // COMPONENTS_AUTOFILL_IOS_COMMON_FEATURES_H_
