// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/input_method/component_extension_ime_manager_delegate_impl.h"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "ash/constants/ash_features.h"
#include "base/check.h"
#include "base/check_deref.h"
#include "base/json/json_reader.h"
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "build/branding_buildflags.h"
#include "chrome/browser/ash/settings/scoped_testing_cros_settings.h"
#include "chrome/browser/ash/settings/stub_cros_settings_provider.h"
#include "chromeos/ash/components/settings/cros_settings_names.h"
#include "extensions/common/manifest_constants.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/ime/ash/component_extension_ime_manager.h"
#include "ui/base/ime/ash/extension_ime_util.h"

namespace ash::input_method {
namespace {

namespace keys = extensions::manifest_keys;

template <typename T>
constexpr T IfBranded(T branded, T unbranded) {
  if constexpr (BUILDFLAG(GOOGLE_CHROME_BRANDING)) {
    return branded;
  }
  return unbranded;
}

ComponentExtensionIME LoadComponentExtension(std::string_view id) {
  const std::vector<ComponentExtensionIME> imes =
      ComponentExtensionIMEManagerDelegateImpl().ListIME();
  const auto ime = std::ranges::find(imes, id, &ComponentExtensionIME::id);
  CHECK(ime != imes.end());
  return *ime;
}

std::optional<ComponentExtensionEngine> LookupEngine(
    const ComponentExtensionIME& ime,
    std::string_view engine_id) {
  const auto it = std::ranges::find(ime.engines, engine_id,
                                    &ComponentExtensionEngine::engine_id);
  return it != ime.engines.end() ? std::make_optional(*it) : std::nullopt;
}

std::optional<base::DictValue> LookupManifestComponent(
    const ComponentExtensionIME& ime,
    std::string_view engine_id) {
  const std::optional<base::DictValue> manifest = base::JSONReader::ReadDict(
      ime.manifest, base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  const base::ListValue* components =
      CHECK_DEREF(manifest).FindList(keys::kInputComponents);

  for (const base::Value& value : CHECK_DEREF(components)) {
    if (const auto* dict = value.GetIfDict();
        dict && dict->FindStr(keys::kId) == engine_id) {
      return dict->Clone();
    }
  }
  return std::nullopt;
}

std::string LookupEngineLayout(const ComponentExtensionIME& ime,
                               std::string_view engine_id) {
  return CHECK_DEREF(LookupEngine(ime, engine_id)).layout;
}

base::ListValue LookupManifestLayout(const ComponentExtensionIME& ime,
                                     std::string_view engine_id) {
  const std::optional<base::DictValue> component =
      LookupManifestComponent(ime, engine_id);
  return CHECK_DEREF(CHECK_DEREF(component).FindList(keys::kLayouts)).Clone();
}

class ComponentExtensionIMEManagerDelegateImplTest : public testing::Test {
 protected:
  ScopedTestingCrosSettings settings_;
};

TEST_F(ComponentExtensionIMEManagerDelegateImplTest,
       ThaiTisLayoutFlagDisabled) {
  base::test::ScopedFeatureList features;
  features.InitAndDisableFeature(
      features::kUseDirectXkbLayoutForThaiTisInputMethod);

  const ComponentExtensionIME ime =
      LoadComponentExtension(IfBranded(extension_ime_util::kXkbExtensionId,
                                       extension_ime_util::kM17nExtensionId));

  EXPECT_EQ(LookupEngineLayout(ime, "vkd_th_tis"), "us");
  EXPECT_EQ(LookupManifestLayout(ime, "vkd_th_tis"),
            base::ListValue().Append("us"));
}

TEST_F(ComponentExtensionIMEManagerDelegateImplTest, ThaiTisLayoutFlagEnabled) {
  base::test::ScopedFeatureList features(
      features::kUseDirectXkbLayoutForThaiTisInputMethod);

  const ComponentExtensionIME ime =
      LoadComponentExtension(IfBranded(extension_ime_util::kXkbExtensionId,
                                       extension_ime_util::kM17nExtensionId));

  // TODO(b/587215253): Override manifest layout to "th" as well.
  EXPECT_EQ(LookupEngineLayout(ime, "vkd_th_tis"), IfBranded("th", "us"));
  EXPECT_EQ(LookupManifestLayout(ime, "vkd_th_tis"),
            base::ListValue().Append("us"));
}

TEST_F(ComponentExtensionIMEManagerDelegateImplTest,
       ThaiKedmaneeLayoutFlagDisabled) {
  base::test::ScopedFeatureList features;
  features.InitAndDisableFeature(
      features::kUseDirectXkbLayoutForThaiKedmaneeInputMethod);

  const ComponentExtensionIME ime =
      LoadComponentExtension(IfBranded(extension_ime_util::kXkbExtensionId,
                                       extension_ime_util::kM17nExtensionId));

  constexpr std::string_view kExpectedLayout =
      IfBranded("us(noop-altgr)", "us");
  EXPECT_EQ(LookupEngineLayout(ime, "vkd_th"), kExpectedLayout);
  EXPECT_EQ(LookupManifestLayout(ime, "vkd_th"),
            base::ListValue().Append(kExpectedLayout));
}

TEST_F(ComponentExtensionIMEManagerDelegateImplTest,
       ThaiKedmaneeLayoutFlagEnabled) {
  base::test::ScopedFeatureList features(
      features::kUseDirectXkbLayoutForThaiKedmaneeInputMethod);

  const ComponentExtensionIME ime =
      LoadComponentExtension(IfBranded(extension_ime_util::kXkbExtensionId,
                                       extension_ime_util::kM17nExtensionId));

  // TODO(b/587215253): Override manifest layout to "th(kedmanee)" as well.
  EXPECT_EQ(LookupEngineLayout(ime, "vkd_th"), IfBranded("th(kedmanee)", "us"));
  EXPECT_EQ(LookupManifestLayout(ime, "vkd_th"),
            base::ListValue().Append(IfBranded("us(noop-altgr)", "us")));
}

TEST_F(ComponentExtensionIMEManagerDelegateImplTest, HindiInscriptDisabled) {
  base::test::ScopedFeatureList features;
  features.InitAndDisableFeature(features::kHindiInscriptLayout);

  const ComponentExtensionIME ime =
      LoadComponentExtension(IfBranded(extension_ime_util::kXkbExtensionId,
                                       extension_ime_util::kM17nExtensionId));

  // TODO(b/587215253): Remove disabled entry from manifest as well.
  EXPECT_FALSE(LookupEngine(ime, "vkd_hi_inscript").has_value());
  EXPECT_EQ(LookupManifestComponent(ime, "vkd_hi_inscript").has_value(),
            IfBranded(true, false));
}

TEST_F(ComponentExtensionIMEManagerDelegateImplTest,
       HindiInscriptEnabledByFlag) {
  base::test::ScopedFeatureList features(features::kHindiInscriptLayout);

  const ComponentExtensionIME ime =
      LoadComponentExtension(IfBranded(extension_ime_util::kXkbExtensionId,
                                       extension_ime_util::kM17nExtensionId));

  EXPECT_EQ(LookupEngine(ime, "vkd_hi_inscript").has_value(),
            IfBranded(true, false));
  EXPECT_EQ(LookupManifestComponent(ime, "vkd_hi_inscript").has_value(),
            IfBranded(true, false));
}

TEST_F(ComponentExtensionIMEManagerDelegateImplTest,
       HindiInscriptEnabledByPolicy) {
  base::test::ScopedFeatureList features;
  features.InitAndDisableFeature(features::kHindiInscriptLayout);
  settings_.device_settings()->SetBoolean(kDeviceHindiInscriptLayoutEnabled,
                                          true);

  const ComponentExtensionIME ime =
      LoadComponentExtension(IfBranded(extension_ime_util::kXkbExtensionId,
                                       extension_ime_util::kM17nExtensionId));

  EXPECT_EQ(LookupEngine(ime, "vkd_hi_inscript").has_value(),
            IfBranded(true, false));
  EXPECT_EQ(LookupManifestComponent(ime, "vkd_hi_inscript").has_value(),
            IfBranded(true, false));
}

}  // namespace
}  // namespace ash::input_method
