// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {CrWebApi, gCrWeb} from '//ios/web/public/js_messaging/resources/gcrweb.js';

/**
 * @fileoverview Contains feature flag state for behavior relating to Autofill
 *     form extraction and filling. Each entry should correspond to a
 *     base::Feature in C++ and a placeholder that is dynamically replaced by
 *     C++ at script injection time.
 */

declare const gCrWebPlaceholderAutofillDisallowMoreHyphenLikeLabels: boolean;
declare const gCrWebPlaceholderAutofillSupportDateInput: boolean;
declare const gCrWebPlaceholderAutofillAllowDefaultPreventedSubmission: boolean;
declare const gCrWebPlaceholderAutofillDedupeFormSubmission: boolean;
declare const gCrWebPlaceholderAutofillEmailVerification: boolean;
declare const gCrWebPlaceholderAutofillReportFormSubmissionErrors: boolean;
declare const gCrWebPlaceholderAutofillCountFormSubmissionInRenderer: boolean;
declare const gCrWebPlaceholderAutofillSupportContentEditable: boolean;
declare const gCrWebPlaceholderAutofillIgnoreTabIndexForFocusability: boolean;
declare const gCrWebPlaceholderAutofillScopeFormActivityToFocusedField: boolean;
declare const gCrWebPlaceholderAutofillReportHiddenForms: boolean;
declare const gCrWebPlaceholderAutofillSubmissionDetectionIframes: boolean;

// LINT.IfChange(autofill_disallow_more_hyphen_like_labels)
/**
 * When true, labels that only contain em dashes, minuses, fullwidth hyphens
 * and other special characters are disallowed.
 */
function isAutofillDisallowMoreHyphenLikeLabelsEnabled(): boolean {
  return gCrWebPlaceholderAutofillDisallowMoreHyphenLikeLabels;
}
// LINT.ThenChange(//components/autofill/core/common/autofill_features.cc:autofill_disallow_more_hyphen_like_labels)

// LINT.IfChange(autofill_support_date_input)
/**
 * If true, support for <input type="date"> fields is enabled.
 */
function isAutofillSupportDateInputEnabled(): boolean {
  return gCrWebPlaceholderAutofillSupportDateInput;
}
// LINT.ThenChange(//components/autofill/ios/common/features.mm:autofill_support_date_input)

// LINT.IfChange(autofill_allow_default_prevented_submission)
/**
 * Allows detecting form submissions that are `defaultPrevented` by the page
 * content.
 */
function isAutofillAllowDefaultPreventedSubmission(): boolean {
  return gCrWebPlaceholderAutofillAllowDefaultPreventedSubmission;
}
// LINT.ThenChange(//components/autofill/ios/common/features.mm:autofill_allow_default_prevented_submission)

// LINT.IfChange(autofill_dedupe_form_submission)
/**
 * Dedupes form submission by only allowing one submission per form.
 */
function isAutofillDedupeFormSubmissionEnabled(): boolean {
  return gCrWebPlaceholderAutofillDedupeFormSubmission;
}
// LINT.ThenChange(//components/autofill/ios/common/features.mm:autofill_dedupe_form_submission)

// LINT.IfChange(autofill_email_verification)
/**
 * Whether or not the Email Verification Protocol is enabled.
 */
function isAutofillEmailVerificationEnabled(): boolean {
  return gCrWebPlaceholderAutofillEmailVerification;
}
// LINT.ThenChange(//components/autofill/ios/common/features.mm:autofill_email_verification)

// LINT.IfChange(autofill_report_form_submission_errors)
/**
 * Reports JS errors that occur upon handling form submission in the renderer.
 */
function isAutofillReportFormSubmissionErrorsEnabled(): boolean {
  return gCrWebPlaceholderAutofillReportFormSubmissionErrors;
}
// LINT.ThenChange(//components/autofill/ios/common/features.mm:autofill_report_form_submission_errors)

// LINT.IfChange(autofill_count_form_submission_in_renderer)
/**
 * Record form submissions events that are detected in the renderer before they
 * are processed.
 */
function isAutofillCountFormSubmissionInRendererEnabled(): boolean {
  return gCrWebPlaceholderAutofillCountFormSubmissionInRenderer;
}
// LINT.ThenChange(//components/autofill/ios/common/features.mm:autofill_count_form_submission_in_renderer)

// LINT.IfChange(autofill_support_content_editable_ios)
/**
 * Whether or not contenteditable support is enabled.
 */
function isAutofillSupportContentEditableEnabled(): boolean {
  return gCrWebPlaceholderAutofillSupportContentEditable;
}
// LINT.ThenChange(//components/autofill/ios/common/features.mm:autofill_support_content_editable_ios)

// LINT.IfChange(autofill_ignore_tab_index_for_focusability_ios)
/**
 * Returns true if a negative `tabindex` no longer makes a field unfocusable for
 * Autofill purposes, which aligns iOS with Blink's Element::IsFocusable().
 */
function isAutofillIgnoreTabIndexForFocusabilityEnabled(): boolean {
  return gCrWebPlaceholderAutofillIgnoreTabIndexForFocusability;
}
// LINT.ThenChange(//components/autofill/ios/common/features.mm:autofill_ignore_tab_index_for_focusability_ios)

// LINT.IfChange(autofill_scope_form_activity_to_focused_field_ios)
/**
 * Returns true if form activity event delivery is scoped to the active focused
 * field.
 */
function isAutofillScopeFormActivityToFocusedFieldEnabled(): boolean {
  return gCrWebPlaceholderAutofillScopeFormActivityToFocusedField;
}
// LINT.ThenChange(//components/autofill/ios/common/features.mm:autofill_scope_form_activity_to_focused_field_ios)

// LINT.IfChange(autofill_report_hidden_forms_ios)
/**
 * Returns true if the typed-in forms and fields that become hidden are reported
 * in `form.removal` messages.
 */
function isAutofillReportHiddenFormsEnabled(): boolean {
  return gCrWebPlaceholderAutofillReportHiddenForms;
}
// LINT.ThenChange(//components/autofill/ios/common/features.mm:autofill_report_hidden_forms_ios)

// LINT.IfChange(autofill_submission_detection_iframes_ios)
/**
 * Returns true if the edits of all text field types and `<select>` elements
 * update the last interacted form, rather than only text and password fields.
 */
function isAutofillSubmissionDetectionIframesEnabled(): boolean {
  return gCrWebPlaceholderAutofillSubmissionDetectionIframes;
}
// LINT.ThenChange(//components/autofill/ios/common/features.mm:autofill_submission_detection_iframes_ios)

// Expose globally via `gCrWeb` under the 'autofill_form_features' API name.
const autofillFormFeatures = new CrWebApi('autofill_form_features');

autofillFormFeatures.addFunction(
    'isAutofillDisallowMoreHyphenLikeLabelsEnabled',
    isAutofillDisallowMoreHyphenLikeLabelsEnabled);
autofillFormFeatures.addFunction(
    'isAutofillSupportDateInputEnabled', isAutofillSupportDateInputEnabled);
autofillFormFeatures.addFunction(
    'isAutofillAllowDefaultPreventedSubmission',
    isAutofillAllowDefaultPreventedSubmission);
autofillFormFeatures.addFunction(
    'isAutofillDedupeFormSubmissionEnabled',
    isAutofillDedupeFormSubmissionEnabled);
autofillFormFeatures.addFunction(
    'isAutofillEmailVerificationEnabled', isAutofillEmailVerificationEnabled);
autofillFormFeatures.addFunction(
    'isAutofillReportFormSubmissionErrorsEnabled',
    isAutofillReportFormSubmissionErrorsEnabled);
autofillFormFeatures.addFunction(
    'isAutofillCountFormSubmissionInRendererEnabled',
    isAutofillCountFormSubmissionInRendererEnabled);
autofillFormFeatures.addFunction(
    'isAutofillSupportContentEditableEnabled',
    isAutofillSupportContentEditableEnabled);
autofillFormFeatures.addFunction(
    'isAutofillIgnoreTabIndexForFocusabilityEnabled',
    isAutofillIgnoreTabIndexForFocusabilityEnabled);
autofillFormFeatures.addFunction(
    'isAutofillScopeFormActivityToFocusedFieldEnabled',
    isAutofillScopeFormActivityToFocusedFieldEnabled);
autofillFormFeatures.addFunction(
    'isAutofillReportHiddenFormsEnabled', isAutofillReportHiddenFormsEnabled);
autofillFormFeatures.addFunction(
    'isAutofillSubmissionDetectionIframesEnabled',
    isAutofillSubmissionDetectionIframesEnabled);

gCrWeb.registerApi(autofillFormFeatures);
