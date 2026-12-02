// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/i18n/icubridge/normalizer.h"

#include <memory>
#include <string>
#include <string_view>

#include "base/check.h"
#include "base/no_destructor.h"
#include "base/notreached.h"
#include "base/strings/utf_string_conversions.h"
#include "third_party/rust/chromium_crates_io/vendor/icu_capi-v2/bindings/cpp/icu4x/ComposingNormalizer.hpp"
#include "third_party/rust/chromium_crates_io/vendor/icu_capi-v2/bindings/cpp/icu4x/DecomposingNormalizer.d.hpp"
#include "third_party/rust/chromium_crates_io/vendor/icu_capi-v2/bindings/cpp/icu4x/DecomposingNormalizer.hpp"

namespace base::i18n {

namespace {

// ICU4X Cached Normalizers
const icu4x::ComposingNormalizer* GetIcu4xNfcNormalizer() {
  static const base::NoDestructor<std::unique_ptr<icu4x::ComposingNormalizer>>
      normalizer(icu4x::ComposingNormalizer::create_nfc());
  return normalizer->get();
}

const icu4x::ComposingNormalizer* GetIcu4xNfkcNormalizer() {
  static const base::NoDestructor<std::unique_ptr<icu4x::ComposingNormalizer>>
      normalizer(icu4x::ComposingNormalizer::create_nfkc());
  return normalizer->get();
}

const icu4x::DecomposingNormalizer* GetIcu4xNfdNormalizer() {
  static const base::NoDestructor<std::unique_ptr<icu4x::DecomposingNormalizer>>
      normalizer(icu4x::DecomposingNormalizer::create_nfd());
  return normalizer->get();
}

template <typename Icu4xNormalizerT>
std::string NormalizeUtf8(const Icu4xNormalizerT* normalizer,
                          std::string_view utf8_input) {
  CHECK(normalizer) << "Normalizer must not be null.";
  return normalizer->normalize(utf8_input);
}

template <typename Icu4xNormalizerT>
bool IsNormalizedUtf16(const Icu4xNormalizerT* normalizer,
                       std::u16string_view input) {
  CHECK(normalizer) << "Normalizer must not be null.";
  return normalizer->is_normalized16(input);
}

// Concrete hidden normalizer implementation
class Icu4xNormalizer : public IcuBridge::Normalizer {
 public:
  Icu4xNormalizer() = default;
  ~Icu4xNormalizer() override = default;

  std::u16string Normalize(NormalizationForm normalization_form,
                           std::u16string_view input) const override {
    std::string utf8_input = base::UTF16ToUTF8(input);
    std::string utf8_normalized;

    switch (normalization_form) {
      case NormalizationForm::NFC:
        utf8_normalized = NormalizeUtf8(GetIcu4xNfcNormalizer(), utf8_input);
        break;
      case NormalizationForm::NFKC: {
        utf8_normalized = NormalizeUtf8(GetIcu4xNfkcNormalizer(), utf8_input);
        break;
      }
      case NormalizationForm::NFD: {
        utf8_normalized = NormalizeUtf8(GetIcu4xNfdNormalizer(), utf8_input);
        break;
      }
    }

    return base::UTF8ToUTF16(utf8_normalized);
  }

  bool IsNormalized(NormalizationForm normalization_form,
                    std::u16string_view input) const override {
    switch (normalization_form) {
      case NormalizationForm::NFC:
        return IsNormalizedUtf16(GetIcu4xNfcNormalizer(), input);
      case NormalizationForm::NFKC:
        return IsNormalizedUtf16(GetIcu4xNfkcNormalizer(), input);
      case NormalizationForm::NFD:
        return IsNormalizedUtf16(GetIcu4xNfdNormalizer(), input);
    }
    NOTREACHED();
  }
};

}  // namespace

// Factory function exposing the normalizer to IcuBridge
std::unique_ptr<IcuBridge::Normalizer> CreateIcu4xNormalizer(
    base::PassKey<IcuBridge> pass_key) {
  return std::make_unique<Icu4xNormalizer>();
}

}  // namespace base::i18n
