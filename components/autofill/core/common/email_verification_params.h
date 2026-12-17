// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_CORE_COMMON_EMAIL_VERIFICATION_PARAMS_H_
#define COMPONENTS_AUTOFILL_CORE_COMMON_EMAIL_VERIFICATION_PARAMS_H_

#include <optional>
#include <string>
#include <vector>

namespace autofill {

// Parameters collected from the renderer for the Email Verification Protocol
// (EVP), including the token field's nonce and the document's accepted signing
// algorithms.
struct EmailVerificationParams {
  EmailVerificationParams();
  explicit EmailVerificationParams(
      std::string nonce,
      std::optional<std::vector<std::string>> accepted_algs = std::nullopt);
  EmailVerificationParams(const EmailVerificationParams&);
  EmailVerificationParams& operator=(const EmailVerificationParams&);
  EmailVerificationParams(EmailVerificationParams&&) noexcept;
  EmailVerificationParams& operator=(EmailVerificationParams&&) noexcept;
  ~EmailVerificationParams();

  friend bool operator==(const EmailVerificationParams&,
                         const EmailVerificationParams&) = default;

  // Cryptographic nonce from the token input field's internal nonce value.
  std::string nonce;

  // Signing algorithms accepted by the relying party (parsed from the
  // document's `<meta http-equiv="Email-Verification-Accepted-Alg-Values">`
  // tag), or std::nullopt if no matching `<meta>` tag is present. An empty
  // vector means a matching `<meta>` tag was present with no valid tokens.
  std::optional<std::vector<std::string>> accepted_algs;
};

}  // namespace autofill

#endif  // COMPONENTS_AUTOFILL_CORE_COMMON_EMAIL_VERIFICATION_PARAMS_H_
