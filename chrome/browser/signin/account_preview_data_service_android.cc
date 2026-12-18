// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/signin/account_preview_data_service_android.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "base/android/callback_android.h"
#include "base/android/jni_android.h"
#include "base/android/jni_string.h"
#include "base/android/scoped_java_ref.h"
#include "base/containers/to_vector.h"
#include "base/functional/callback.h"
#include "base/time/time.h"
#include "components/signin/core/browser/account_preview_data_service.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/sync/base/data_type.h"
#include "google_apis/gaia/gaia_id.h"
#include "third_party/jni_zero/default_conversions.h"

// Must come after type headers used by JNI generated code.
#include "chrome/browser/signin/services/android/jni_headers/AccountPreviewDataService_jni.h"
#include "chrome/browser/signin/services/android/jni_headers/AccountPreviewPreference_jni.h"

namespace jni_zero {

ScopedJavaLocalRef<JAccountPreviewDataService>
ToJniTrait<JAccountPreviewDataService, signin::AccountPreviewDataService*>::
    Convert(JNIEnv* env, signin::AccountPreviewDataService* service) {
  if (!service) {
    return nullptr;
  }
  return signin::Java_AccountPreviewDataService_Constructor(
      env, reinterpret_cast<intptr_t>(service));
}

template <>
struct ToJniTrait<JAccountPreviewPreference,
                  signin::AccountPreviewDataService::AccountPreviewPreference> {
  static ScopedJavaLocalRef<JAccountPreviewPreference> Convert(
      JNIEnv* env,
      const signin::AccountPreviewDataService::AccountPreviewPreference&
          preference) {
    // TODO(crbug.com/530144650): Add `signin::SyncDataQuartile` support.
    std::vector<syncer::DataType> data_types =
        base::ToVector(preference.preferred_data_types,
                       &signin::PreferredDataTypeInfo::data_type);

    return AccountPreviewPreferenceJni::New(
        env, preference.gaia_id, data_types,
        preference.other_device_info.form_factor);
  }
};

}  // namespace jni_zero

namespace signin {

using AccountPreviewPreferenceCallback = base::OnceCallback<void(
    std::optional<AccountPreviewDataService::AccountPreviewPreference>)>;

static void JNI_AccountPreviewDataService_GetPreferredAccountForSigninAsync(
    int64_t account_preview_data_service_ptr,
    AccountPreviewPreferenceCallback&& callback,
    int64_t timeout_ms) {
  reinterpret_cast<AccountPreviewDataService*>(account_preview_data_service_ptr)
      ->GetPreferredAccountForSigninAsync(std::move(callback),
                                          base::Milliseconds(timeout_ms));
}

static int64_t
JNI_AccountPreviewDataService_GetPreferredAccountFREFetchTimeoutMs() {
  return switches::kAccountPreviewPreferredAccountFREFetchTimeout.Get()
      .InMilliseconds();
}

}  // namespace signin

DEFINE_JNI(AccountPreviewDataService)
