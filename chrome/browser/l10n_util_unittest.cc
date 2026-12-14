// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/base/l10n/l10n_util.h"

#include <optional>
#include <string>
#include <vector>

#include "base/i18n/language_tag.h"
#include "base/i18n/language_tag_matcher.h"
#include "base/i18n/tag_converters.h"
#include "base/threading/thread_restrictions.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/chromium_language_matcher.h"

// Tests whether CheckAndResolveLocale returns the same result with and without
// I/O.
TEST(ChromeL10nUtilTest, CheckAndResolveLocaleIO) {
  base::ScopedAllowBlockingForTesting allow_io;
  std::vector<std::string> accept_languages;
  l10n_util::GetAcceptLanguages(&accept_languages);

  for (const std::string& locale : accept_languages) {
    std::optional<base::i18n::LanguageTag> locale_tag =
        base::i18n::GetLanguageTagFromString(locale);
    ASSERT_TRUE(locale_tag);
    std::optional<base::i18n::LanguageTag> matched =
        ui_l10n::GetPlatformLanguageMatcher().Match(*locale_tag);
    const std::optional<std::string> resolved_locale =
        matched.transform([](const base::i18n::LanguageTag& tag) {
          return std::string(tag.tag_string());
        });
    const std::optional<std::string> resolved_locale_with_io =
        l10n_util::CheckAndResolveLocale(locale);

    EXPECT_EQ(resolved_locale, resolved_locale_with_io);
  }
}
