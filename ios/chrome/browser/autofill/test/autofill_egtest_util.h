// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_AUTOFILL_TEST_AUTOFILL_EGTEST_UTIL_H_
#define IOS_CHROME_BROWSER_AUTOFILL_TEST_AUTOFILL_EGTEST_UTIL_H_

#import <string_view>

struct AppLaunchConfiguration;

namespace autofill {

// Form and field signature overrides for `/passport_form.html` in
// `OverrideFormat::kSpec` format, generated using
// `autofill::CalculateFieldSignatureForField` and
// `autofill::CalculateFormSignature`.
inline constexpr char kPassportOverrideParam[] =
    "4641858130178050027_57480302_169-"
    "4641858130178050027_1260605411_7-"
    "4641858130178050027_2806930637_170-"
    "4641858130178050027_1520818241_172-"
    "4641858130178050027_2813548763_171";

// Configures `config` for an Autofill AI entity test by enabling:
// - `kAutofillAiWithDataSchema`, unless already present in
//   `config.features_enabled` or `config.features_enabled_and_params` (since
//   `ArgumentsFromConfiguration()` does not deduplicate entries, and a bare
//   entry would shadow a parameterized one).
// - `kAutofillAiForceOptIn` and `kAutofillAiAlwaysTriggerServerModel`.
// - `kAutofillOverridePredictions` with
//   `kAutofillOverridePredictionsSpecification` set to `override_param` in
//   `OverrideFormat::kSpec` format (e.g.,
//   `formSignature_fieldSignature_fieldType-...`).
//
// See
// components/autofill/core/browser/crowdsourcing/server_prediction_overrides.h
// for the full override specification format.
//
// Call at most once per `config` (the other entries are not deduplicated),
// with a non-empty `override_param` (enforced via `CHECK`).
void ConfigureAutofillAi(AppLaunchConfiguration& config,
                         std::string_view override_param);

// Gives native keyboard focus to the web element with `element_id` in an
// autofill form.
//
// `TapWebElementWithId()` computes its tap point once, when the action is
// created, from the element rect, the web view zoom scale, and the content
// inset. Right after a page load (in particular when the page has no viewport
// meta tag, like `profile_form.html`) or an autofill keyboard transition,
// `WKWebView` may still be applying its scale and insets, so a single tap can
// miss the input field. This helper therefore scrolls the element into view,
// taps it with a freshly computed point (`TapWebElementUnverified()`), and
// waits for the single-tap gesture to complete until
// `document.activeElement?.id` matches `element_id`.
void FocusWebElementWithId(const char* element_id);

}  // namespace autofill

#endif  // IOS_CHROME_BROWSER_AUTOFILL_TEST_AUTOFILL_EGTEST_UTIL_H_
