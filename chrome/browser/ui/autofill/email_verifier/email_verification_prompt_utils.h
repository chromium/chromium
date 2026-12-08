// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_AUTOFILL_EMAIL_VERIFIER_EMAIL_VERIFICATION_PROMPT_UTILS_H_
#define CHROME_BROWSER_UI_AUTOFILL_EMAIL_VERIFIER_EMAIL_VERIFICATION_PROMPT_UTILS_H_

#include <string>

#include "ui/gfx/range/range.h"

namespace autofill {

// Formatted prompt body text and the UTF-16 range of the settings link within
// `text`.
struct EmailVerificationPromptBody {
  std::u16string text;
  gfx::Range link_range;
};

// Formats the shared email verification prompt body string for `issuer` and
// `email` along with the UTF-16 range of the settings link substring.
EmailVerificationPromptBody FormatEmailVerificationPromptBody(
    const std::u16string& issuer,
    const std::u16string& email);

}  // namespace autofill

#endif  // CHROME_BROWSER_UI_AUTOFILL_EMAIL_VERIFIER_EMAIL_VERIFICATION_PROMPT_UTILS_H_
