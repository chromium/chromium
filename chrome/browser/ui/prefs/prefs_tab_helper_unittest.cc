// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/prefs/prefs_tab_helper.h"

#include <string>

#include "base/memory/raw_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/common/pref_names.h"
#include "chrome/grit/platform_locale_settings.h"
#include "components/pref_registry/pref_registry_syncable.h"
#include "components/prefs/pref_store.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/resource/resource_bundle.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/test/scoped_feature_list.h"
#endif

namespace {

constexpr char16_t kCommaSeparatedStandardFont[] =
    u",Noto Sans JP,Noto Sans CJK JP";

class ScopedStandardFontOverride {
 public:
  explicit ScopedStandardFontOverride(const std::u16string& override_value)
      : bundle_(ui::ResourceBundle::GetSharedInstance()),
        original_value_(bundle_->GetLocalizedString(IDS_STANDARD_FONT_FAMILY)) {
    bundle_->OverrideLocaleStringResource(IDS_STANDARD_FONT_FAMILY,
                                          override_value);
  }

  ScopedStandardFontOverride(const ScopedStandardFontOverride&) = delete;
  ScopedStandardFontOverride& operator=(const ScopedStandardFontOverride&) =
      delete;

  ~ScopedStandardFontOverride() {
    bundle_->OverrideLocaleStringResource(IDS_STANDARD_FONT_FAMILY,
                                          original_value_);
  }

 private:
  const raw_ref<ui::ResourceBundle> bundle_;
  const std::u16string original_value_;
};

std::string RegisterAndGetDefaultStandardFont() {
  auto registry = base::MakeRefCounted<user_prefs::PrefRegistrySyncable>();
  PrefsTabHelper::RegisterProfilePrefs(registry.get(), "ja");
  const base::Value* value = nullptr;
  EXPECT_TRUE(
      registry->defaults()->GetValue(prefs::kWebKitStandardFontFamily, &value));
  return value && value->is_string() ? value->GetString() : std::string();
}

}  // namespace

#if BUILDFLAG(IS_ANDROID)
// Verifies that when `kDeferCommonFontPrefResolutionOnAndroid` is enabled,
// `PrefsTabHelper::RegisterProfilePrefs` leaves the comma-separated
// `USCRIPT_COMMON` default list unresolved so startup skips system font
// scanning.
TEST(PrefsTabHelperUnitTest,
     CommonScriptFontListDeferredWhenAndroidFeatureEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kDeferCommonFontPrefResolutionOnAndroid);
  ScopedStandardFontOverride font_override(kCommaSeparatedStandardFont);

  const std::string deferred_font = RegisterAndGetDefaultStandardFont();

  EXPECT_EQ(",Noto Sans JP,Noto Sans CJK JP", deferred_font);
}

// Verifies that when `kDeferCommonFontPrefResolutionOnAndroid` is disabled,
// `PrefsTabHelper::RegisterProfilePrefs` resolves the comma-separated
// `USCRIPT_COMMON` default list to a single font name so rollback restores
// eager resolution.
TEST(PrefsTabHelperUnitTest,
     CommonScriptFontListResolvedWhenAndroidFeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kDeferCommonFontPrefResolutionOnAndroid);
  ScopedStandardFontOverride font_override(kCommaSeparatedStandardFont);

  const std::string resolved_font = RegisterAndGetDefaultStandardFont();

  ASSERT_FALSE(resolved_font.empty());
  EXPECT_FALSE(resolved_font.starts_with(','));
}
#else
// Verifies that `PrefsTabHelper::RegisterProfilePrefs` resolves a
// comma-separated `USCRIPT_COMMON` default font list on non-Android platforms
// where `kDeferCommonFontPrefResolutionOnAndroid` does not apply.
TEST(PrefsTabHelperUnitTest, CommonScriptFontListResolvedByDefault) {
  ScopedStandardFontOverride font_override(kCommaSeparatedStandardFont);

  const std::string resolved_font = RegisterAndGetDefaultStandardFont();

  ASSERT_FALSE(resolved_font.empty());
  EXPECT_FALSE(resolved_font.starts_with(','));
}
#endif  // BUILDFLAG(IS_ANDROID)
