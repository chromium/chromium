// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/language/core/common/language_experiments.h"

#include <string>

#include "base/metrics/field_trial_params.h"

namespace language {
// Features:
BASE_FEATURE(kDetailedLanguageSettings, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kCctAutoTranslate,
             "CCTAutoTranslate",
             base::FEATURE_ENABLED_BY_DEFAULT);
// Whether any first party app is allowed to make a Chrome Custom Tab
// automatically translate the page.
BASE_FEATURE_PARAM(bool,
                   kCctAutoTranslateAllowAllFirstParties,
                   &kCctAutoTranslate,
                   "allow_all_first_parties",
                   false);
// A pipe ("|") separated list of the package names of the apps that are allowed
// to make a Chrome Custom Tab automatically translate the page. Defaults to the
// package name of the Android Google Search App.
BASE_FEATURE_PARAM(std::string,
                   kCctAutoTranslatePackageNamesAllowlist,
                   &kCctAutoTranslate,
                   "package_names_allowlist",
                   "com.google.android.googlequicksearchbox");

BASE_FEATURE(kDisableGeoLanguageModel, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kGmsCoreUlp, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kGrammaticalGenderLocalization, base::FEATURE_DISABLED_BY_DEFAULT);

}  // namespace language
