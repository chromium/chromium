// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>

#include "base/android/jni_string.h"
#include "base/base64.h"
#include "base/metrics/field_trial_params.h"
#include "base/metrics/histogram_functions.h"
#include "components/variations/net/variations_command_line.h"
#include "components/variations/variations_ids_provider.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/variations/android/variations_data_jni/VariationsAssociatedData_jni.h"

namespace variations {
namespace android {

static std::string JNI_VariationsAssociatedData_GetVariationParamValue(
    const std::string& trial_name,
    const std::string& param_name) {
  return base::GetFieldTrialParamValue(trial_name, param_name);
}

static std::string JNI_VariationsAssociatedData_GetFeedbackVariations() {
  return VariationsIdsProvider::GetInstance()->GetVariationsString();
}

static std::string JNI_VariationsAssociatedData_GetVariationsState() {
  if (!base::FeatureList::IsEnabled(variations::kFeedbackIncludeVariations)) {
    return std::string();
  }
  std::vector<uint8_t> ciphertext;
  const auto status =
      variations::VariationsCommandLine::GetForCurrentProcess().EncryptToString(
          &ciphertext);
  base::UmaHistogramEnumeration("Variations.VariationsStateEncryptionStatus",
                                status);
  if (status != variations::VariationsStateEncryptionStatus::kSuccess) {
    return std::string();
  }
  return base::Base64Encode(ciphertext);
}

static std::string JNI_VariationsAssociatedData_GetGoogleAppVariations() {
  return VariationsIdsProvider::GetInstance()->GetGoogleAppVariationsString();
}

}  // namespace android
}  // namespace variations

DEFINE_JNI(VariationsAssociatedData)
