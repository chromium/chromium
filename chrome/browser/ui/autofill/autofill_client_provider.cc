// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/autofill/autofill_client_provider.h"

#include "base/check.h"
#include "base/check_deref.h"
#include "base/metrics/histogram_functions.h"
#include "chrome/browser/ui/autofill/chrome_autofill_client.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/autofill_prefs.h"
#include "content/public/browser/web_contents.h"

#if BUILDFLAG(IS_ANDROID)
#include <memory>

#include "base/check_is_test.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/ptr_util.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "chrome/browser/autofill/android/android_autofill_availability_status.h"
#include "components/android_autofill/browser/android_autofill_client.h"
#include "components/prefs/android/pref_service_android.h"
#include "components/prefs/pref_service.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/autofill/android/jni_headers/AutofillClientProviderUtils_jni.h"
#endif  // BUILDFLAG(IS_ANDROID)

namespace autofill {
namespace {

#if BUILDFLAG(IS_ANDROID)
void RecordAvailabilityStatus(AndroidAutofillAvailabilityStatus availability) {
  base::UmaHistogramEnumeration("Autofill.AndroidAutofillAvailabilityStatus",
                                availability);
}

// Counts how often the Chrome pref is reset because an platform autofill
// isn't allowed or doesn't fulfill all preconditions.
void RecordWhetherAndroidPrefResets(PrefService& prefs,
                                    bool uses_platform_autofill) {
  const bool will_reset_pref =
      prefs.GetBoolean(prefs::kAutofillUsingPlatformAutofill) &&
      !uses_platform_autofill;
  base::UmaHistogramBoolean("Autofill.ResetAutofillPrefToChrome",
                            will_reset_pref);
}

// Sets a shared pref that allows external apps to use a ContentResolver to
// figure out whether Chrome is using platform autofill over the default.
void SetSharedPrefForSettingsContentProvider(bool uses_platform_autofill) {
  AutofillClientProviderUtilsJni::setThirdPartyModePref(
      jni_zero::AttachCurrentThread(), uses_platform_autofill);
}

AndroidAutofillAvailabilityStatus GetAndroidAutofillAvailabilityStatus(
    PrefService& prefs) {
  return static_cast<AndroidAutofillAvailabilityStatus>(
      AutofillClientProviderUtilsJni::getAndroidAutofillFrameworkAvailability(
          jni_zero::AttachCurrentThread(), &prefs));
}

// LINT.IfChange(AndroidAutofillFastPathPrefs)
bool CanFastPathSkipPlatformCheck(const PrefService& prefs) {
  return prefs.GetBoolean(prefs::kAutofillThirdPartyPasswordManagersAllowed) &&
         !prefs.GetBoolean(prefs::kAutofillUsingPlatformAutofill) &&
         prefs
             .GetString(
                 prefs::kAutofillThirdPartyPackageUsedForPlatformAutofill)
             .empty();
}
// LINT.ThenChange(//chrome/browser/autofill/android/java/src/org/chromium/chrome/browser/autofill/AutofillClientProviderUtils.java:AndroidAutofillFastPathPrefs)

bool UsesVirtualViewStructureForAutofill(PrefService& prefs,
                                         bool skip_fast_path_for_testing) {
  if (skip_fast_path_for_testing) {
    CHECK_IS_TEST();
  } else if (CanFastPathSkipPlatformCheck(prefs) &&
             base::FeatureList::IsEnabled(
                 features::kAutofillAndroidFastPathSkipPlatformCheck)) {
    // Check local prefs before `IsEnabled` so only fast-path-eligible sessions
    // enroll in the Finch study. Platform autofill cannot be active when both
    // local prefs are off, so query `AutofillManager` off the UI thread solely
    // for UMA parity.
    base::ThreadPool::PostTask(
        FROM_HERE,
        {base::TaskPriority::BEST_EFFORT, base::MayBlock(),
         base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN},
        base::BindOnce([]() {
          RecordAvailabilityStatus(AutofillClientProviderUtilsJni::
                                       getSystemAutofillAvailabilityForUma(
                                           jni_zero::AttachCurrentThread()));
        }));
    return false;
  }
  const AndroidAutofillAvailabilityStatus availability =
      GetAndroidAutofillAvailabilityStatus(prefs);
  RecordAvailabilityStatus(availability);
  return availability == AndroidAutofillAvailabilityStatus::kAvailable;
}
#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace

#if BUILDFLAG(IS_ANDROID)
AutofillClientProvider::AutofillClientProvider(PrefService* prefs)
    : AutofillClientProvider(prefs, /*skip_fast_path_for_testing=*/false) {}
#else
AutofillClientProvider::AutofillClientProvider(PrefService* prefs) {
  CHECK(prefs);
}
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID)
AutofillClientProvider::AutofillClientProvider(PrefService* prefs,
                                               bool skip_fast_path_for_testing)
    : uses_platform_autofill_(
          UsesVirtualViewStructureForAutofill(CHECK_DEREF(prefs),
                                              skip_fast_path_for_testing)) {
  RecordWhetherAndroidPrefResets(*prefs, uses_platform_autofill_);
  // Ensure the pref is reset if platform autofill is restricted.
  prefs->SetBoolean(prefs::kAutofillUsingPlatformAutofill,
                    uses_platform_autofill_);
  if (uses_platform_autofill_) {
    // Update the package of the actively used Autofill Service while platform
    // autofill is used. This allows restoring platform autofill later if it's
    // temporarily unavailable. Calling this for AwG would reset the pref.
    AutofillClientProviderUtilsJni::updatePackageUsedForAutofill(
        jni_zero::AttachCurrentThread(), prefs, uses_platform_autofill_);
  }
  SetSharedPrefForSettingsContentProvider(uses_platform_autofill_);
}

// static
std::unique_ptr<AutofillClientProvider>
AutofillClientProvider::CreateWithoutFastPathForTesting(PrefService* prefs) {
  CHECK_IS_TEST();
  return base::WrapUnique(
      new AutofillClientProvider(prefs, /*skip_fast_path_for_testing=*/true));
}
#endif  // BUILDFLAG(IS_ANDROID)

AutofillClientProvider::~AutofillClientProvider() = default;

void AutofillClientProvider::CreateClientForWebContents(
    content::WebContents* web_contents) {
  if (uses_platform_autofill()) {
#if BUILDFLAG(IS_ANDROID)
    android_autofill::AndroidAutofillClient::CreateForWebContents(web_contents);
#else
    NOTREACHED();
#endif
  } else {
    ChromeAutofillClient::CreateForWebContents(web_contents);
  }
}

}  // namespace autofill

#if BUILDFLAG(IS_ANDROID)
DEFINE_JNI(AutofillClientProviderUtils)
#endif
