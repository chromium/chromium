// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/payments/content/android/ui/currency_formatter_android.h"

#include <stdint.h>

#include <memory>
#include <string>

#include "base/android/jni_string.h"
#include "base/i18n/language_tag.h"
#include "base/i18n/tag_converters.h"
#include "components/payments/core/currency_formatter.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/payments/content/android/ui/jni_headers/CurrencyFormatter_jni.h"

namespace payments {

CurrencyFormatterAndroid::CurrencyFormatterAndroid(
    const std::string& currency_code,
    const std::string& locale_name) {
  currency_formatter_ = std::make_unique<CurrencyFormatter>(
      currency_code, base::i18n::GetLanguageTagFromString(locale_name)
                         .value_or(base::i18n::GetKnownLanguageTag("und")));
}

CurrencyFormatterAndroid::~CurrencyFormatterAndroid() = default;

void CurrencyFormatterAndroid::Destroy() {
  delete this;
}

void CurrencyFormatterAndroid::SetMaxFractionalDigits(
    int32_t jmax_fractional_digits) {
  currency_formatter_->SetMaxFractionalDigits(jmax_fractional_digits);
}

std::u16string CurrencyFormatterAndroid::Format(const std::string& amount) {
  return currency_formatter_->Format(amount);
}

std::string CurrencyFormatterAndroid::GetFormattedCurrencyCode() {
  return currency_formatter_->formatted_currency_code();
}

static int64_t JNI_CurrencyFormatter_InitCurrencyFormatterAndroid(
    const std::string& currency_code,
    const std::string& locale_name) {
  CurrencyFormatterAndroid* currency_formatter_android =
      new CurrencyFormatterAndroid(currency_code, locale_name);
  return reinterpret_cast<intptr_t>(currency_formatter_android);
}

}  // namespace payments

DEFINE_JNI(CurrencyFormatter)
