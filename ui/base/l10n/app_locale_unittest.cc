// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/base/l10n/app_locale.h"

#include <string>
#include <vector>

#include "base/functional/bind.h"
#include "base/i18n/icubridge/default_icu_locale.h"
#include "base/i18n/language_tag.h"
#include "base/i18n/number_formatting.h"
#include "base/test/bind.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/test/scoped_application_locale.h"

namespace ui_l10n {
namespace {

using ::base::i18n::GetKnownLanguageTag;
using ::base::i18n::LanguageTag;
using ::testing::ElementsAre;

// Tests that once the application locale has been initialized (on the first
// call to any function in app_locale.h), the default ICU locale matches it.
TEST(AppLocaleTest, InitialLocaleIsSyncedToIcuLocale) {
  const LanguageTag app_locale = GetApplicationLocale();
  EXPECT_EQ(base::i18n::GetDefaultIcuLocale(), app_locale);
}

// Tests that setting the application locale also updates the default ICU
// locale, and that restoring the application locale restores it too.
TEST(AppLocaleTest, SetApplicationLocaleUpdatesIcuLocale) {
  const LanguageTag original_locale = GetApplicationLocale();

  {
    ui::test::ScopedApplicationLocale scoped_locale(GetKnownLanguageTag("fr"));
    EXPECT_EQ(GetApplicationLocale(), GetKnownLanguageTag("fr"));
    EXPECT_EQ(base::i18n::GetDefaultIcuLocale(), GetKnownLanguageTag("fr"));
  }

  EXPECT_EQ(GetApplicationLocale(), original_locale);
  EXPECT_EQ(base::i18n::GetDefaultIcuLocale(), original_locale);
}

// Tests that observers are notified of a new application locale only after
// the default ICU locale has been updated to it.
TEST(AppLocaleTest, ObserversSeeUpdatedIcuLocale) {
  std::vector<LanguageTag> icu_locales_on_update;
  base::CallbackListSubscription subscription =
      RegisterOnAppLocaleUpdatedCallback(base::BindRepeating(
          [](std::vector<LanguageTag>* icu_locales, const LanguageTag&) {
            icu_locales->push_back(base::i18n::GetDefaultIcuLocale());
          },
          &icu_locales_on_update));

  ui::test::ScopedApplicationLocale scoped_locale(GetKnownLanguageTag("ja"));

  EXPECT_THAT(icu_locales_on_update, ElementsAre(GetKnownLanguageTag("ja")));
}

// Tests that `ui::test::ScopedApplicationLocale` temporarily modifies the
// application locale and restores the previous one upon destruction,
// including when nested.
TEST(AppLocaleTest, ScopedApplicationLocaleSetsAndRestores) {
  const LanguageTag original_locale = GetApplicationLocale();

  {
    ui::test::ScopedApplicationLocale scoped_locale(GetKnownLanguageTag("fr"));
    EXPECT_EQ(GetApplicationLocale(), GetKnownLanguageTag("fr"));

    {
      ui::test::ScopedApplicationLocale inner_locale(GetKnownLanguageTag("ja"));
      EXPECT_EQ(GetApplicationLocale(), GetKnownLanguageTag("ja"));
    }

    EXPECT_EQ(GetApplicationLocale(), GetKnownLanguageTag("fr"));
  }

  EXPECT_EQ(GetApplicationLocale(), original_locale);
}

// Tests that registered callbacks are run with the new locale whenever the
// application locale changes, and are no longer run once the subscription is
// destroyed.
TEST(AppLocaleTest, OnAppLocaleUpdatedCallback) {
  const LanguageTag original_locale = GetApplicationLocale();
  std::vector<LanguageTag> updates;

  {
    base::CallbackListSubscription subscription =
        RegisterOnAppLocaleUpdatedCallback(base::BindLambdaForTesting(
            [&](const LanguageTag& locale) { updates.push_back(locale); }));

    {
      ui::test::ScopedApplicationLocale scoped_locale(
          GetKnownLanguageTag("de"));
      EXPECT_THAT(updates, ElementsAre(GetKnownLanguageTag("de")));
    }

    // Restoring the previous locale also notifies.
    EXPECT_THAT(updates,
                ElementsAre(GetKnownLanguageTag("de"), original_locale));
  }

  // The subscription is gone, so further changes are not observed.
  {
    ui::test::ScopedApplicationLocale scoped_locale(GetKnownLanguageTag("es"));
  }
  EXPECT_EQ(updates.size(), 2u);
}

// Tests that callbacks see a consistent state, i.e. the ICU default locale and
// the `base` number formatters match the application locale they are notified
// of, both when it is changed and when it is restored.
TEST(AppLocaleTest, CallbacksSeeConsistentState) {
  ui::test::ScopedApplicationLocale outer_locale(GetKnownLanguageTag("en-US"));
  std::vector<LanguageTag> app_locales;
  std::vector<LanguageTag> icu_locales;
  std::vector<std::u16string> formatted_numbers;
  base::CallbackListSubscription subscription =
      RegisterOnAppLocaleUpdatedCallback(
          base::BindLambdaForTesting([&](const LanguageTag&) {
            app_locales.push_back(GetApplicationLocale());
            icu_locales.push_back(base::i18n::GetDefaultIcuLocale());
            formatted_numbers.push_back(base::FormatNumber(1234));
          }));

  {
    ui::test::ScopedApplicationLocale inner_locale(GetKnownLanguageTag("de"));
  }

  EXPECT_THAT(app_locales, ElementsAre(GetKnownLanguageTag("de"),
                                       GetKnownLanguageTag("en-US")));
  EXPECT_THAT(icu_locales, ElementsAre(GetKnownLanguageTag("de"),
                                       GetKnownLanguageTag("en-US")));
  EXPECT_THAT(formatted_numbers, ElementsAre(u"1.234", u"1,234"));
}

}  // namespace
}  // namespace ui_l10n
