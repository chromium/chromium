// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_CORE_BROWSER_DATA_MODEL_ADDRESSES_EMAIL_INFO_H_
#define COMPONENTS_AUTOFILL_CORE_BROWSER_DATA_MODEL_ADDRESSES_EMAIL_INFO_H_

#include <string>
#include <string_view>

#include "components/autofill/core/browser/data_model/form_group.h"
#include "components/autofill/core/browser/field_types.h"

namespace base::i18n {
class LanguageTag;
}  // namespace base::i18n

namespace autofill {

enum class VerificationStatus;

class EmailInfo : public FormGroup {
 public:
  // See `AutofillProfile::kDatabaseStoredTypes` for a documentation of the
  // purpose of this constant.
  static constexpr FieldTypeSet kDatabaseStoredTypes{EMAIL_ADDRESS};
  EmailInfo();
  EmailInfo(const EmailInfo& info);
  EmailInfo(EmailInfo&& info) noexcept;
  EmailInfo& operator=(const EmailInfo& info);
  EmailInfo& operator=(EmailInfo&& info) noexcept;
  ~EmailInfo() override;

  bool operator==(const EmailInfo& other) const;

  // FormGroup:
  std::u16string GetInfo(
      FieldType type,
      const base::i18n::LanguageTag& app_locale) const override;
  std::u16string GetRawInfo(FieldType type) const override;
  void SetRawInfoWithVerificationStatus(FieldType type,
                                        std::u16string_view value,
                                        VerificationStatus status) override;
  bool SetInfoWithVerificationStatus(FieldType type,
                                     std::u16string_view value,
                                     const base::i18n::LanguageTag& app_locale,
                                     const VerificationStatus status) override;
  VerificationStatus GetVerificationStatus(FieldType type) const override;

 private:
  // FormGroup:
  FieldTypeSet GetSupportedTypes() const override;
  bool IsSettableType(FieldType type) const override;

  std::u16string email_;
};

}  // namespace autofill

#endif  // COMPONENTS_AUTOFILL_CORE_BROWSER_DATA_MODEL_ADDRESSES_EMAIL_INFO_H_
