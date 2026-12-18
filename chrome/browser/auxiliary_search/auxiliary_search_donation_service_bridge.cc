// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/auxiliary_search/auxiliary_search_donation_service_bridge.h"

#include <jni.h>

#include <optional>
#include <utility>
#include <vector>

#include "base/android/jni_android.h"
#include "base/functional/bind.h"
#include "chrome/browser/auxiliary_search/auxiliary_search_donation_service.h"
#include "chrome/browser/auxiliary_search/jni_headers/AuxiliarySearchDonationServiceBridge_shared_jni.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "third_party/jni_zero/jni_zero.h"

// `ToJniTrait` specialization declarations:
#include "base/android/jni_string.h"  // IWYU pragma: keep

namespace jni_zero {

// Declared before `AuxiliarySearchDonationServiceBridge_jni.h`, which
// instantiates it, and defined after it because the implementation calls
// `AuxiliarySearchDonationServiceBridgeJni::createHistoryDocument()`.
template <>
struct ToJniTrait<JWebPage, AuxiliarySearchDonationService::HistoryData> {
  static ScopedJavaLocalRef<JWebPage> Convert(
      JNIEnv* env,
      const AuxiliarySearchDonationService::HistoryData& data);
};

}  // namespace jni_zero

// Must come after headers that provide symbols used by @JniType.
#include "chrome/browser/auxiliary_search/jni_headers/AuxiliarySearchDonationServiceBridge_jni.h"

namespace jni_zero {

ScopedJavaLocalRef<JWebPage>
ToJniTrait<JWebPage, AuxiliarySearchDonationService::HistoryData>::Convert(
    JNIEnv* env,
    const AuxiliarySearchDonationService::HistoryData& data) {
  return AuxiliarySearchDonationServiceBridgeJni::createHistoryDocument(
      env, data.url_key, data.url.spec(), data.title,
      data.last_visited.InMillisecondsSinceUnixEpoch());
}

}  // namespace jni_zero

// static
bool AuxiliarySearchDonationServiceBridge::IsBrowsingDataDonationSupported() {
  return AuxiliarySearchDonationServiceBridgeJni::
      isBrowsingDataDonationSupported(base::android::AttachCurrentThread());
}

AuxiliarySearchDonationServiceBridge::AuxiliarySearchDonationServiceBridge(
    bool is_browsing_data_donation_enabled)
    : bridge_(AuxiliarySearchDonationServiceBridgeJni::New(
          base::android::AttachCurrentThread(),
          is_browsing_data_donation_enabled)) {}
AuxiliarySearchDonationServiceBridge::~AuxiliarySearchDonationServiceBridge() {
  if (bridge_) {
    bridge_->close(base::android::AttachCurrentThread());
  }
}

void AuxiliarySearchDonationServiceBridge::DonateHistoryEntries(
    std::vector<AuxiliarySearchDonationService::HistoryData> entries,
    CoreAccountInfo account_info) {
  // As of writing, `jni_zero` generated functions take in arguments as
  // `const&`, so the following `std::move` is a no-op.
  // If `jni_zero` ever changes its behaviour to allow passing in arguments by
  // move, this will automatically take advantage of that.
  bridge_->donateHistory(
      base::android::AttachCurrentThread(), std::move(entries),
      account_info.IsEmpty() ? std::nullopt
                             : std::make_optional(std::move(account_info)));
}

void AuxiliarySearchDonationServiceBridge::SetBrowsingDataDonationEnabled(
    bool is_browsing_data_donation_enabled) {
  bridge_->setSchema(base::android::AttachCurrentThread(),
                     is_browsing_data_donation_enabled);
}
