// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <jni.h>
#include <stdint.h>

#include <string>
#include <vector>

#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "chrome/browser/consent_auditor/consent_auditor_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "components/consent_auditor/consent_auditor.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/consent_auditor/android/jni_headers/ConsentAuditorBridge_jni.h"

using jni_zero::JavaRef;

static void JNI_ConsentAuditorBridge_RecordConsent(
    JNIEnv* env,
    Profile* profile,
    const GaiaId& gaia_id,
    int32_t j_feature,
    JavaRef<JArray<int32_t>> j_consent_description,
    int32_t j_consent_confirmation) {
  // TODO(markusheintz): Update the ConsentAuditorBridgeInterface.
  CHECK_EQ(static_cast<consent_auditor::Feature>(j_feature),
           consent_auditor::Feature::CHROME_SYNC, base::NotFatalUntil::M161);

  std::vector<int> consent_description;
  base::android::JavaIntArrayToIntVector(env, j_consent_description,
                                         &consent_description);

  sync_pb::UserConsentTypes::SyncConsent sync_consent;
  sync_consent.set_status(sync_pb::UserConsentTypes::ConsentStatus::
                              UserConsentTypes_ConsentStatus_GIVEN);
  sync_consent.set_confirmation_grd_id(j_consent_confirmation);
  for (int id : consent_description) {
    sync_consent.add_description_grd_ids(id);
  }
  ConsentAuditorFactory::GetForProfile(profile)->RecordSyncConsent(
      gaia_id, sync_consent);
}

DEFINE_JNI(ConsentAuditorBridge)
