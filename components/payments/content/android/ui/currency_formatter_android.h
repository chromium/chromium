// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PAYMENTS_CONTENT_ANDROID_UI_CURRENCY_FORMATTER_ANDROID_H_
#define COMPONENTS_PAYMENTS_CONTENT_ANDROID_UI_CURRENCY_FORMATTER_ANDROID_H_

#include <stdint.h>

#include <memory>
#include <string>

namespace payments {

class CurrencyFormatter;

// Forwarding calls to payments::CurrencyFormatter.
class CurrencyFormatterAndroid {
 public:
  CurrencyFormatterAndroid(const std::string& currency_code,
                           const std::string& locale_name);

  CurrencyFormatterAndroid(const CurrencyFormatterAndroid&) = delete;
  CurrencyFormatterAndroid& operator=(const CurrencyFormatterAndroid&) = delete;

  ~CurrencyFormatterAndroid();

  // Message from Java to destroy this object.
  void Destroy();

  // Set the maximum number of fractional digits.
  void SetMaxFractionalDigits(int32_t jnum_fractional_digits);

  // Refer to CurrencyFormatter::Format documentation.
  std::u16string Format(const std::string& amount);

  std::string GetFormattedCurrencyCode();

 private:
  std::unique_ptr<CurrencyFormatter> currency_formatter_;
};

}  // namespace payments

#endif  // COMPONENTS_PAYMENTS_CONTENT_ANDROID_UI_CURRENCY_FORMATTER_ANDROID_H_
