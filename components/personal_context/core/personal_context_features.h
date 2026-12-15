// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PERSONAL_CONTEXT_CORE_PERSONAL_CONTEXT_FEATURES_H_
#define COMPONENTS_PERSONAL_CONTEXT_CORE_PERSONAL_CONTEXT_FEATURES_H_

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"

namespace personal_context::features {

// Controls whether the Personal Context non-eligibility UMA metric is logged.
BASE_DECLARE_FEATURE_WITH_COUNTRY_RESTRICTIONS(
    kPersonalContextLogNonEligibilityUma);

// Controls whether Personal Context generates/syncs the device HPKE public key
// and handles encrypted payloads.
BASE_DECLARE_FEATURE_WITH_COUNTRY_RESTRICTIONS(
    kPersonalContextHandleEncryptedPayloads);

// Controls whether Personal Context encryption eligibility also requires the
// Autofill settings toggle (`kPersonalContextInAutofillSettingsToggleStatus`)
// to be enabled.
BASE_DECLARE_FEATURE(kPersonalContextRequireSettingsToggleForEncryption);

// Controls whether Driver's license entities are supported in Ambient Autofill.
BASE_DECLARE_FEATURE_WITH_COUNTRY_RESTRICTIONS(
    kAutofillAmbientAutofillDriversLicense);

// Controls whether Passport entities are supported in Ambient Autofill.
BASE_DECLARE_FEATURE_WITH_COUNTRY_RESTRICTIONS(
    kAutofillAmbientAutofillPassport);

// Controls whether OAuth tokens requested for the Context Memory Service
// include read-only Google Workspace scopes (Calendar and Drive).
BASE_DECLARE_FEATURE(kPersonalContextWorkspaceScopes);

}  // namespace personal_context::features

#endif  // COMPONENTS_PERSONAL_CONTEXT_CORE_PERSONAL_CONTEXT_FEATURES_H_
