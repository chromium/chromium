// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_CORE_BROWSER_DATA_MODEL_VALUABLES_ANDROID_LOYALTY_CARD_ANDROID_H_
#define COMPONENTS_AUTOFILL_CORE_BROWSER_DATA_MODEL_VALUABLES_ANDROID_LOYALTY_CARD_ANDROID_H_

#include <stdint.h>

#include "base/component_export.h"
#include "components/autofill/core/browser/data_model/valuables/loyalty_card.h"
#include "components/autofill/core/browser/data_model/valuables/valuable_types.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/android/gurl_android.h"
#include "url/gurl.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/autofill/android/main_autofill_jni_headers/LoyaltyCard_jni.h"

namespace jni_zero {

template <>
struct FromJniTrait<autofill::LoyaltyCard, JLoyaltyCard> {
  static autofill::LoyaltyCard Convert(JNIEnv* env,
                                       JavaRef<JLoyaltyCard> j_object) {
    autofill::ValuableId loyalty_card_id =
        autofill::ValuableId(j_object->getLoyaltyCardId(env));
    std::string merchant_name = j_object->getMerchantName(env);
    std::string program_name = j_object->getProgramName(env);
    GURL program_logo = j_object->getProgramLogo(env);
    std::string loyalty_card_number = j_object->getLoyaltyCardNumber(env);
    std::vector<GURL> merchant_domains = j_object->getMerchantDomains(env);
    base::Time use_date =
        base::Time::FromMillisecondsSinceUnixEpoch(j_object->getUseDate(env));
    int64_t use_count = j_object->getUseCount(env);
    return autofill::LoyaltyCard(
        std::move(loyalty_card_id), std::move(merchant_name),
        std::move(program_name), std::move(program_logo),
        std::move(loyalty_card_number), std::move(merchant_domains), use_date,
        use_count);
  }
};

template <>
struct ToJniTrait<JLoyaltyCard, autofill::LoyaltyCard> {
  static ScopedJavaLocalRef<JLoyaltyCard> Convert(
      JNIEnv* env,
      const autofill::LoyaltyCard& loyalty_card) {
    return LoyaltyCardJni::New(
        env, *loyalty_card.id(), loyalty_card.merchant_name(),
        loyalty_card.program_name(), loyalty_card.program_logo(),
        loyalty_card.loyalty_card_number(), loyalty_card.merchant_domains(),
        loyalty_card.use_date().InMillisecondsSinceUnixEpoch(),
        loyalty_card.use_count());
  }
};

}  // namespace jni_zero

#endif  // COMPONENTS_AUTOFILL_CORE_BROWSER_DATA_MODEL_VALUABLES_ANDROID_LOYALTY_CARD_ANDROID_H_
