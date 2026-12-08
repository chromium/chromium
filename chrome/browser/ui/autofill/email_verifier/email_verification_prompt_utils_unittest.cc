// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/autofill/email_verifier/email_verification_prompt_utils.h"

#include <string>

#include "components/strings/grit/components_strings.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"

namespace autofill {
namespace {

TEST(EmailVerificationPromptUtilsTest, FormatsBodyAndSettingsLinkRange) {
  const EmailVerificationPromptBody body =
      FormatEmailVerificationPromptBody(u"issuer.com", u"user@example.com");

  const std::u16string link_text = l10n_util::GetStringUTF16(
      IDS_AUTOFILL_EMAIL_VERIFIER_PROMPT_SETTINGS_LINK);
  EXPECT_EQ(body.text, l10n_util::GetStringFUTF16(
                           IDS_AUTOFILL_EMAIL_VERIFIER_PROMPT_BODY,
                           u"issuer.com", u"user@example.com", link_text));
  ASSERT_FALSE(body.link_range.is_empty());
  ASSERT_LE(body.link_range.end(), body.text.size());
  EXPECT_EQ(body.text.substr(body.link_range.start(), body.link_range.length()),
            link_text);
}

}  // namespace
}  // namespace autofill
