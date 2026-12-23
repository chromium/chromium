// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/android/autofill/credit_card_scanner_view_android.h"

#include <jni.h>

#include <memory>

#include "base/android/jni_string.h"
#include "base/memory/ptr_util.h"
#include "chrome/browser/ui/autofill/payments/credit_card_scanner_view_delegate.h"
#include "components/autofill/core/browser/data_model/payments/credit_card.h"
#include "components/autofill/core/browser/field_types.h"
#include "content/public/browser/web_contents.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/view_android.h"
#include "ui/android/window_android.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/android/chrome_jni_headers/CreditCardScannerBridge_jni.h"

namespace autofill {

// static
bool CreditCardScannerView::CanShow() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return CreditCardScannerBridgeJni::create(env, /*nativeScanner=*/nullptr,
                                            /*webContents=*/nullptr)
      ->canScan(env);
}

// static
std::unique_ptr<CreditCardScannerView> CreditCardScannerView::Create(
    const base::WeakPtr<CreditCardScannerViewDelegate>& delegate,
    content::WebContents* web_contents) {
  return base::WrapUnique(
      new CreditCardScannerViewAndroid(delegate, web_contents));
}

CreditCardScannerViewAndroid::CreditCardScannerViewAndroid(
    const base::WeakPtr<CreditCardScannerViewDelegate>& delegate,
    content::WebContents* web_contents)
    : delegate_(delegate),
      java_object_(CreditCardScannerBridgeJni::create(
          jni_zero::AttachCurrentThread(),
          jni_zero::MakeRaw(this),
          web_contents->GetJavaWebContents())) {}

CreditCardScannerViewAndroid::~CreditCardScannerViewAndroid() {
  if (java_object_) {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    java_object_->destroy(env);
  }
}

void CreditCardScannerViewAndroid::ScanCancelled() {
  delegate_->ScanCancelled();
}

void CreditCardScannerViewAndroid::ScanCompleted(
    const std::u16string& card_holder_name,
    const std::u16string& card_number,
    int32_t expiration_month,
    int32_t expiration_year) {
  CreditCard card;
  card.SetNumber(card_number);
  card.SetExpirationMonth(static_cast<int>(expiration_month));
  card.SetExpirationYear(static_cast<int>(expiration_year));

  delegate_->ScanCompleted(card);
}

void CreditCardScannerViewAndroid::Show() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_object_->scan(env);
}

}  // namespace autofill

DEFINE_JNI(CreditCardScannerBridge)
