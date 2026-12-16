// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/common/email_verification_params.h"

#include <string>
#include <utility>

namespace autofill {

EmailVerificationParams::EmailVerificationParams() = default;

EmailVerificationParams::EmailVerificationParams(std::string nonce)
    : nonce(std::move(nonce)) {}

EmailVerificationParams::EmailVerificationParams(
    const EmailVerificationParams&) = default;

EmailVerificationParams& EmailVerificationParams::operator=(
    const EmailVerificationParams&) = default;

EmailVerificationParams::EmailVerificationParams(
    EmailVerificationParams&&) noexcept = default;

EmailVerificationParams& EmailVerificationParams::operator=(
    EmailVerificationParams&&) noexcept = default;

EmailVerificationParams::~EmailVerificationParams() = default;

}  // namespace autofill
