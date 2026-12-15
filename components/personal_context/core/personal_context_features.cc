// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/personal_context/core/personal_context_features.h"

#include "base/feature_list.h"

namespace personal_context::features {

BASE_FEATURE_WITH_COUNTRY_RESTRICTIONS(kPersonalContextLogNonEligibilityUma,
                                       base::FEATURE_ENABLED_FOR_COUNTRIES,
                                       "us");

BASE_FEATURE_WITH_COUNTRY_RESTRICTIONS(kPersonalContextHandleEncryptedPayloads,
                                       base::FEATURE_ENABLED_FOR_COUNTRIES,
                                       "us");

BASE_FEATURE(kPersonalContextRequireSettingsToggleForEncryption,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Controls whether Driver's license entities are supported in Ambient Autofill.
BASE_FEATURE_WITH_COUNTRY_RESTRICTIONS(kAutofillAmbientAutofillDriversLicense,
                                       base::FEATURE_ENABLED_FOR_COUNTRIES,
                                       "us");

// Controls whether Passport entities are supported in Ambient Autofill.
BASE_FEATURE_WITH_COUNTRY_RESTRICTIONS(kAutofillAmbientAutofillPassport,
                                       base::FEATURE_ENABLED_FOR_COUNTRIES,
                                       "us");

BASE_FEATURE(kPersonalContextWorkspaceScopes,
             base::FEATURE_DISABLED_BY_DEFAULT);

}  // namespace personal_context::features
