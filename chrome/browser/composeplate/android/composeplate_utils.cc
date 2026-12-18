// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#include "chrome/browser/profiles/profile.h"
#include "components/contextual_search/contextual_search_service.h"
#include "components/omnibox/browser/aim_eligibility_service.h"
#include "components/omnibox/browser/omnibox_prefs.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/composeplate/android/jni_headers/ComposeplateUtils_jni.h"

// static
static bool JNI_ComposeplateUtils_IsAimEntrypointEligible(JNIEnv* env,
                                                          Profile* profile) {
  CHECK(profile, base::NotFatalUntil::M161);
  AimEligibilityService* aim_service =
      AimEligibilityServiceFactory::GetForProfile(profile);
  return aim_service != nullptr && aim_service->IsAimEligible();
}

// static
static bool JNI_ComposeplateUtils_IsEnabledByPolicy(JNIEnv* env,
                                                    Profile* profile) {
  CHECK(profile, base::NotFatalUntil::M161);
  // TODO(crbug.com/469142288): this should only disable sharing; for now the
  // resolution is that in M144 we disable all of the fusebox.
  return contextual_search::ContextualSearchService::IsContextSharingEnabled(
      profile->GetPrefs());
}

DEFINE_JNI(ComposeplateUtils)
