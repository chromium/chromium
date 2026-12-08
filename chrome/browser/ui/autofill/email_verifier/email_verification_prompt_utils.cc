// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/autofill/email_verifier/email_verification_prompt_utils.h"

#include <string>
#include <utility>
#include <vector>

#include "base/check_op.h"
#include "components/strings/grit/components_strings.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/gfx/range/range.h"

namespace autofill {

EmailVerificationPromptBody FormatEmailVerificationPromptBody(
    const std::u16string& issuer,
    const std::u16string& email) {
  const std::u16string link_text = l10n_util::GetStringUTF16(
      IDS_AUTOFILL_EMAIL_VERIFIER_PROMPT_SETTINGS_LINK);
  std::vector<size_t> offsets;
  std::u16string text =
      l10n_util::GetStringFUTF16(IDS_AUTOFILL_EMAIL_VERIFIER_PROMPT_BODY,
                                 {issuer, email, link_text}, &offsets);
  CHECK_EQ(offsets.size(), 3u);
  return {std::move(text),
          gfx::Range(offsets[2], offsets[2] + link_text.length())};
}

}  // namespace autofill
