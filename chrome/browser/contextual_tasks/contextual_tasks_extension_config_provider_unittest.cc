// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/contextual_tasks_extension_config_provider.h"

#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/language_tag.h"
#include "base/i18n/test/scoped_icu_locale.h"
#include "base/values.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "components/variations/scoped_variations_ids_provider.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/template_expressions.h"

namespace contextual_tasks {
namespace {

using testing::Contains;
using testing::IsEmpty;
using testing::Not;
using testing::Optional;
using testing::Pair;

class ContextualTasksExtensionConfigProviderTest : public testing::Test {
 protected:
  base::ScopedClosureRunner SetLocaleForTest(
      const std::string& app_locale,
      const base::i18n::LanguageTag& icu_locale) {
    std::string original_app_locale =
        TestingBrowserProcess::GetGlobal()->GetApplicationLocale();
    TestingBrowserProcess::GetGlobal()->SetApplicationLocale(app_locale);
    auto scoped_icu_locale =
        std::make_unique<base::i18n::ScopedDefaultIcuLocale>(icu_locale);
    return base::ScopedClosureRunner(base::BindOnce(
        [](std::string locale,
           std::unique_ptr<base::i18n::ScopedDefaultIcuLocale> /*icu_locale*/) {
          TestingBrowserProcess::GetGlobal()->SetApplicationLocale(locale);
        },
        std::move(original_app_locale), std::move(scoped_icu_locale)));
  }

  content::BrowserTaskEnvironment task_environment_;
  variations::test::ScopedVariationsIdsProvider scoped_variations_ids_provider_{
      variations::VariationsIdsProvider::Mode::kUseSignedInState};
  TestingProfile profile_;
};

TEST_F(ContextualTasksExtensionConfigProviderTest,
       GetLoadTimeDataIncludesLtrDefaults) {
  auto reset_locale =
      SetLocaleForTest("en-US", base::i18n::GetKnownLanguageTag("en-US"));

  ContextualTasksExtensionConfigProvider provider;
  base::DictValue dict = provider.GetLoadTimeData(profile_);

  EXPECT_THAT(dict.FindStr("language"), Optional(std::string_view("en")));
  EXPECT_THAT(dict.FindStr("textdirection"), Optional(std::string_view("ltr")));
  EXPECT_THAT(dict.FindStr("fontfamily"), Optional(Not(IsEmpty())));
  EXPECT_THAT(dict.FindStr("fontsize"), Optional(Not(IsEmpty())));

  const ui::TemplateReplacements* replacements =
      provider.GetTemplateReplacements(profile_);
  ASSERT_NE(replacements, nullptr);
  EXPECT_THAT(*replacements, Contains(Pair("language", "en")));
  EXPECT_THAT(*replacements, Contains(Pair("textdirection", "ltr")));
}

TEST_F(ContextualTasksExtensionConfigProviderTest,
       GetLoadTimeDataSetsRtlForArabicLocale) {
  auto reset_locale =
      SetLocaleForTest("ar", base::i18n::GetKnownLanguageTag("ar"));

  ContextualTasksExtensionConfigProvider provider;
  base::DictValue dict = provider.GetLoadTimeData(profile_);

  EXPECT_THAT(dict.FindStr("language"), Optional(std::string_view("ar")));
  EXPECT_THAT(dict.FindStr("textdirection"), Optional(std::string_view("rtl")));

  const ui::TemplateReplacements* replacements =
      provider.GetTemplateReplacements(profile_);
  ASSERT_NE(replacements, nullptr);
  EXPECT_THAT(*replacements, Contains(Pair("language", "ar")));
  EXPECT_THAT(*replacements, Contains(Pair("textdirection", "rtl")));
}

}  // namespace
}  // namespace contextual_tasks
