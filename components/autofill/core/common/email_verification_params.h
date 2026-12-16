// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_CORE_COMMON_EMAIL_VERIFICATION_PARAMS_H_
#define COMPONENTS_AUTOFILL_CORE_COMMON_EMAIL_VERIFICATION_PARAMS_H_

#include <string>

namespace autofill {

// Parameters extracted from a form's `<input
// autocomplete="email-verification-token">` element for the Email Verification
// Protocol (EVP).
struct EmailVerificationParams {
  EmailVerificationParams();
  explicit EmailVerificationParams(std::string nonce);
  EmailVerificationParams(const EmailVerificationParams&);
  EmailVerificationParams& operator=(const EmailVerificationParams&);
  EmailVerificationParams(EmailVerificationParams&&) noexcept;
  EmailVerificationParams& operator=(EmailVerificationParams&&) noexcept;
  ~EmailVerificationParams();

  friend bool operator==(const EmailVerificationParams&,
                         const EmailVerificationParams&) = default;

  // Cryptographic nonce from the token input field's internal nonce value.
  std::string nonce;
};

}  // namespace autofill

#endif  // COMPONENTS_AUTOFILL_CORE_COMMON_EMAIL_VERIFICATION_PARAMS_H_
