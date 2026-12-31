// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/common/extensions/api/omnibox.h"

#include <stddef.h>

#include <utility>

#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/extensions/api/omnibox/omnibox_api.h"
#include "extensions/buildflags/buildflags.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "testing/platform_test.h"

#if !BUILDFLAG(IS_ANDROID)
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/with_feature_override.h"
#include "base/time/time.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/extensions/api/agent/agent_info.h"
#include "chrome/test/base/testing_profile.h"
#include "components/omnibox/browser/featured_agent_frecency.h"
#include "components/omnibox/browser/omnibox_pref_names.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/prefs/pref_service.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "content/public/test/browser_task_environment.h"
#include "extensions/browser/extension_icon_manager.h"
#include "extensions/browser/extension_prefs.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/unloaded_extension_reason.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_builder.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/mojom/manifest.mojom-shared.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/favicon_size.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/image/image_unittest_util.h"
#endif

static_assert(BUILDFLAG(ENABLE_EXTENSIONS_CORE));

namespace extensions {

namespace omnibox = api::omnibox;
namespace SendSuggestions = omnibox::SendSuggestions;
namespace SetDefaultSuggestion = omnibox::SetDefaultSuggestion;

namespace {

const int kNone = ACMatchClassification::NONE;
const int kUrl = ACMatchClassification::URL;
const int kMatch = ACMatchClassification::MATCH;
const int kDim = ACMatchClassification::DIM;

void CompareClassification(const ACMatchClassifications& expected,
                           const ACMatchClassifications& actual) {
  EXPECT_EQ(expected.size(), actual.size());
  for (size_t i = 0; i < expected.size() && i < actual.size(); ++i) {
    EXPECT_EQ(expected[i].offset, actual[i].offset) << "Index:" << i;
    EXPECT_EQ(expected[i].style, actual[i].style) << "Index:" << i;
  }
}

}  // namespace

// Test output key: n = character with no styling, d = dim, m = match, u = url
// u = 1, m = 2, d = 4. u+d = 5, etc.

//   0123456789
//    mmmm
// +       ddd
// = nmmmmndddn
TEST(ExtensionOmniboxTest, DescriptionStylesSimple) {
  base::ListValue list =
      base::ListValue().Append(42).Append(base::ListValue().Append(
          base::DictValue()
              .Set("content", "content")
              .Set("description", "description")
              .Set("descriptionStyles", base::ListValue()
                                            .Append(base::DictValue()
                                                        .Set("type", "match")
                                                        .Set("offset", 1)
                                                        .Set("length", 4))
                                            .Append(base::DictValue()
                                                        .Set("type", "dim")
                                                        .Set("offset", 6)
                                                        .Set("length", 3)))));

  ACMatchClassifications styles_expected;
  styles_expected.push_back(ACMatchClassification(0, kNone));
  styles_expected.push_back(ACMatchClassification(1, kMatch));
  styles_expected.push_back(ACMatchClassification(5, kNone));
  styles_expected.push_back(ACMatchClassification(6, kDim));
  styles_expected.push_back(ACMatchClassification(9, kNone));

  std::optional<SendSuggestions::Params> params =
      SendSuggestions::Params::Create(list);
  EXPECT_TRUE(params);
  ASSERT_FALSE(params->suggest_results.empty());
  CompareClassification(
      styles_expected,
      StyleTypesToACMatchClassifications(
          &params->suggest_results[0].description_styles.value(),
          params->suggest_results[0].description));

  // Same input, but swap the order. Ensure it still works.
  base::ListValue swap_list =
      base::ListValue().Append(42).Append(base::ListValue().Append(
          base::DictValue()
              .Set("content", "content")
              .Set("description", "description")
              .Set("descriptionStyles", base::ListValue()
                                            .Append(base::DictValue()
                                                        .Set("type", "dim")
                                                        .Set("offset", 6)
                                                        .Set("length", 3))
                                            .Append(base::DictValue()
                                                        .Set("type", "match")
                                                        .Set("offset", 1)
                                                        .Set("length", 4)))));

  std::optional<SendSuggestions::Params> swapped_params =
      SendSuggestions::Params::Create(swap_list);
  EXPECT_TRUE(swapped_params);
  ASSERT_FALSE(swapped_params->suggest_results.empty());
  CompareClassification(
      styles_expected,
      StyleTypesToACMatchClassifications(
          &swapped_params->suggest_results[0].description_styles.value(),
          swapped_params->suggest_results[0].description));
}

//   0123456789
//   uuuuu
// +          dd
// +          mm
// + mmmm
// +  dd
// = 3773unnnn66
TEST(ExtensionOmniboxTest, DescriptionStylesCombine) {
  base::ListValue list =
      base::ListValue().Append(42).Append(base::ListValue().Append(
          base::DictValue()
              .Set("content", "content")
              .Set("description", "description")
              .Set("descriptionStyles", base::ListValue()
                                            .Append(base::DictValue()
                                                        .Set("type", "url")
                                                        .Set("offset", 0)
                                                        .Set("length", 5))
                                            .Append(base::DictValue()
                                                        .Set("type", "dim")
                                                        .Set("offset", 9)
                                                        .Set("length", 2))
                                            .Append(base::DictValue()
                                                        .Set("type", "match")
                                                        .Set("offset", 9)
                                                        .Set("length", 2))
                                            .Append(base::DictValue()
                                                        .Set("type", "match")
                                                        .Set("offset", 0)
                                                        .Set("length", 4))
                                            .Append(base::DictValue()
                                                        .Set("type", "dim")
                                                        .Set("offset", 1)
                                                        .Set("length", 2)))));

  ACMatchClassifications styles_expected;
  styles_expected.push_back(ACMatchClassification(0, kUrl | kMatch));
  styles_expected.push_back(ACMatchClassification(1, kUrl | kMatch | kDim));
  styles_expected.push_back(ACMatchClassification(3, kUrl | kMatch));
  styles_expected.push_back(ACMatchClassification(4, kUrl));
  styles_expected.push_back(ACMatchClassification(5, kNone));
  styles_expected.push_back(ACMatchClassification(9, kMatch | kDim));

  std::optional<SendSuggestions::Params> params =
      SendSuggestions::Params::Create(list);
  EXPECT_TRUE(params);
  ASSERT_FALSE(params->suggest_results.empty());
  CompareClassification(
      styles_expected,
      StyleTypesToACMatchClassifications(
          &params->suggest_results[0].description_styles.value(),
          params->suggest_results[0].description));

  // Try moving the "dim/match" style pair at offset 9. Output should be the
  // same.
  base::ListValue moved_list =
      base::ListValue().Append(42).Append(base::ListValue().Append(
          base::DictValue()
              .Set("content", "content")
              .Set("description", "description")
              .Set("descriptionStyles", base::ListValue()
                                            .Append(base::DictValue()
                                                        .Set("type", "url")
                                                        .Set("offset", 0)
                                                        .Set("length", 5))
                                            .Append(base::DictValue()
                                                        .Set("type", "match")
                                                        .Set("offset", 0)
                                                        .Set("length", 4))
                                            .Append(base::DictValue()
                                                        .Set("type", "dim")
                                                        .Set("offset", 9)
                                                        .Set("length", 2))
                                            .Append(base::DictValue()
                                                        .Set("type", "match")
                                                        .Set("offset", 9)
                                                        .Set("length", 2))
                                            .Append(base::DictValue()
                                                        .Set("type", "dim")
                                                        .Set("offset", 1)
                                                        .Set("length", 2)))));

  std::optional<SendSuggestions::Params> moved_params =
      SendSuggestions::Params::Create(moved_list);
  EXPECT_TRUE(moved_params);
  ASSERT_FALSE(moved_params->suggest_results.empty());
  CompareClassification(
      styles_expected,
      StyleTypesToACMatchClassifications(
          &moved_params->suggest_results[0].description_styles.value(),
          moved_params->suggest_results[0].description));
}

//   0123456789
//   uuuuu
// + mmmmm
// + mmm
// +   ddd
// + ddd
// = 77777nnnnn
TEST(ExtensionOmniboxTest, DescriptionStylesCombine2) {
  base::ListValue list =
      base::ListValue().Append(42).Append(base::ListValue().Append(
          base::DictValue()
              .Set("content", "content")
              .Set("description", "description")
              .Set("descriptionStyles", base::ListValue()
                                            .Append(base::DictValue()
                                                        .Set("type", "url")
                                                        .Set("offset", 0)
                                                        .Set("length", 5))
                                            .Append(base::DictValue()
                                                        .Set("type", "match")
                                                        .Set("offset", 0)
                                                        .Set("length", 5))
                                            .Append(base::DictValue()
                                                        .Set("type", "match")
                                                        .Set("offset", 0)
                                                        .Set("length", 3))
                                            .Append(base::DictValue()
                                                        .Set("type", "dim")
                                                        .Set("offset", 2)
                                                        .Set("length", 3))
                                            .Append(base::DictValue()
                                                        .Set("type", "dim")
                                                        .Set("offset", 0)
                                                        .Set("length", 3)))));

  ACMatchClassifications styles_expected;
  styles_expected.push_back(ACMatchClassification(0, kUrl | kMatch | kDim));
  styles_expected.push_back(ACMatchClassification(5, kNone));

  std::optional<SendSuggestions::Params> params =
      SendSuggestions::Params::Create(list);
  EXPECT_TRUE(params);
  ASSERT_FALSE(params->suggest_results.empty());
  CompareClassification(
      styles_expected,
      StyleTypesToACMatchClassifications(
          &params->suggest_results[0].description_styles.value(),
          params->suggest_results[0].description));
}

//   0123456789
//   uuuuu
// + mmmmm
// + mmm
// +   ddd
// + ddd
// = 77777nnnnn
TEST(ExtensionOmniboxTest, DefaultSuggestResult) {
  // Default suggestions should not have a content parameter.
  base::ListValue list = base::ListValue().Append(
      base::DictValue()
          .Set("description", "description")
          .Set("descriptionStyles", base::ListValue()
                                        .Append(base::DictValue()
                                                    .Set("type", "url")
                                                    .Set("offset", 0)
                                                    .Set("length", 5))
                                        .Append(base::DictValue()
                                                    .Set("type", "match")
                                                    .Set("offset", 0)
                                                    .Set("length", 5))
                                        .Append(base::DictValue()
                                                    .Set("type", "match")
                                                    .Set("offset", 0)
                                                    .Set("length", 3))
                                        .Append(base::DictValue()
                                                    .Set("type", "dim")
                                                    .Set("offset", 2)
                                                    .Set("length", 3))
                                        .Append(base::DictValue()
                                                    .Set("type", "dim")
                                                    .Set("offset", 0)
                                                    .Set("length", 3))));

  std::optional<SetDefaultSuggestion::Params> params =
      SetDefaultSuggestion::Params::Create(list);
  EXPECT_TRUE(params);
}

// OmniboxAPI skips full-color agent extension icons on Android because Android
// Omnibox UI does not yet support "@" keyword mode for featured agent
// extensions.
#if !BUILDFLAG(IS_ANDROID)
class OmniboxApiIconTest : public base::test::WithFeatureOverride,
                           public testing::Test,
                           public ExtensionIconManager::Observer {
 public:
  OmniboxApiIconTest() : base::test::WithFeatureOverride(features::kAgents) {}

  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());

    SkBitmap bitmap;
    bitmap.allocN32Pixels(gfx::kFaviconSize, gfx::kFaviconSize);
    bitmap.eraseColor(SK_ColorRED);
    std::optional<std::vector<uint8_t>> png_bytes =
        gfx::PNGCodec::EncodeBGRASkBitmap(bitmap,
                                          /*discard_transparency=*/false);
    ASSERT_TRUE(png_bytes.has_value());
    ASSERT_TRUE(base::WriteFile(temp_dir_.GetPath().AppendASCII("icon.png"),
                                *png_bytes));

    OmniboxAPI::Get(&profile_)->SetIconManagerObserverForTesting(this);
  }

  void TearDown() override {
    OmniboxAPI::Get(&profile_)->SetIconManagerObserverForTesting(nullptr);
  }

  void OnImageLoaded(const ExtensionId& extension_id) override {
    if (extension_id == waiting_extension_id_ && quit_closure_) {
      std::move(quit_closure_).Run();
    }
  }

  scoped_refptr<const Extension> LoadOmniboxExtension(
      const std::string& name,
      const std::string& keyword,
      bool is_agent) {
    ExtensionBuilder builder(name);
    builder.SetManifestVersion(3)
        .SetLocation(mojom::ManifestLocation::kUnpacked)
        .SetPath(temp_dir_.GetPath())
        .SetManifestKey("omnibox", base::DictValue().Set("keyword", keyword))
        .SetManifestKey("icons", base::DictValue().Set("16", "icon.png"));
    if (is_agent) {
      builder.SetManifestKey("agent", base::DictValue());
    }
    scoped_refptr<const Extension> extension = builder.Build();
    EXPECT_EQ(is_agent, AgentInfo::IsAgent(*extension));

    base::RunLoop run_loop;
    waiting_extension_id_ = extension->id();
    quit_closure_ = run_loop.QuitClosure();

    ExtensionRegistry* registry = ExtensionRegistry::Get(&profile_);
    registry->AddEnabled(extension);
    registry->TriggerOnLoaded(extension.get());
    run_loop.Run();

    waiting_extension_id_.clear();
    return extension;
  }

 protected:
  base::test::ScopedFeatureList api_agent_feature_list_{
      extensions_features::kApiAgent};
  content::BrowserTaskEnvironment task_environment_;
  TestingProfile profile_;
  base::ScopedTempDir temp_dir_;
  ExtensionId waiting_extension_id_;
  base::OnceClosure quit_closure_;
};

TEST_P(OmniboxApiIconTest, AgentExtensionIconColor) {
  scoped_refptr<const Extension> agent_ext =
      LoadOmniboxExtension("Agent Ext", "agent", /*is_agent=*/true);
  scoped_refptr<const Extension> regular_ext =
      LoadOmniboxExtension("Regular Ext", "regular", /*is_agent=*/false);

  OmniboxAPI* omnibox_api = OmniboxAPI::Get(&profile_);
  gfx::Image default_icon = omnibox_api->GetOmniboxIcon("unknown_extension_id");

  // Agent extension retains full color (solid red) when `features::kAgents` is
  // enabled, and is desaturated to monochrome otherwise.
  gfx::Image agent_icon = omnibox_api->GetOmniboxIcon(agent_ext->id());
  ASSERT_FALSE(agent_icon.IsEmpty());
  SkColor agent_pixel = agent_icon.AsBitmap().getColor(0, 0);
  if (IsParamFeatureEnabled()) {
    EXPECT_EQ(SK_ColorRED, agent_pixel);
  } else {
    EXPECT_NE(SK_ColorRED, agent_pixel);
    EXPECT_EQ(SK_AlphaOPAQUE, SkColorGetA(agent_pixel));
    EXPECT_EQ(SkColorGetR(agent_pixel), SkColorGetG(agent_pixel));
    EXPECT_EQ(SkColorGetG(agent_pixel), SkColorGetB(agent_pixel));
  }

  // Regular omnibox extension is always desaturated to monochrome (R == G ==
  // B).
  gfx::Image regular_icon = omnibox_api->GetOmniboxIcon(regular_ext->id());
  ASSERT_FALSE(regular_icon.IsEmpty());
  EXPECT_FALSE(gfx::test::AreImagesEqual(regular_icon, default_icon));
  SkColor regular_pixel = regular_icon.AsBitmap().getColor(0, 0);
  EXPECT_NE(SK_ColorRED, regular_pixel);
  EXPECT_EQ(SK_AlphaOPAQUE, SkColorGetA(regular_pixel));
  EXPECT_EQ(SkColorGetR(regular_pixel), SkColorGetG(regular_pixel));
  EXPECT_EQ(SkColorGetG(regular_pixel), SkColorGetB(regular_pixel));

  // Unloading the agent extension clears its cached icon and falls back to the
  // default icon.
  ExtensionRegistry* registry = ExtensionRegistry::Get(&profile_);
  registry->RemoveEnabled(agent_ext->id());
  registry->TriggerOnUnloaded(agent_ext.get(),
                              UnloadedExtensionReason::UNINSTALL);
  gfx::Image unloaded_icon = omnibox_api->GetOmniboxIcon(agent_ext->id());
  ASSERT_FALSE(unloaded_icon.IsEmpty());
  EXPECT_FALSE(gfx::test::AreImagesEqual(agent_icon, unloaded_icon));
  EXPECT_TRUE(gfx::test::AreImagesEqual(unloaded_icon, default_icon));
}

INSTANTIATE_FEATURE_OVERRIDE_TEST_SUITE(OmniboxApiIconTest);

// Verifies unloading an extension keeps its stored featured agent usage, while
// deleting its ExtensionPrefs (on uninstall or garbage collection) clears the
// entry even when the ranking feature is disabled.
TEST(ExtensionOmniboxTest, UninstallRemovesFeaturedAgentUsage) {
  base::test::ScopedFeatureList features;
  features.InitAndDisableFeature(::omnibox::kFeaturedAgentFrecencyRanking);
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  ASSERT_TRUE(OmniboxAPI::Get(&profile));
  ExtensionRegistry* registry = ExtensionRegistry::Get(&profile);
  PrefService* prefs = profile.GetPrefs();

  // Include "omnibox" to exercise the keyword branch of OnExtensionUnloaded(),
  // and omit "agent" (and skip registering) to verify cleanup keys only on ID.
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("Omnibox Ext")
          .SetManifestVersion(3)
          .SetID(std::string(32, 'a'))
          .SetManifestKey("omnibox", base::DictValue().Set("keyword", "alpha"))
          .Build();

  constexpr base::Time kT0 =
      base::Time::FromSecondsSinceUnixEpoch(1'700'000'000);
  TemplateURLData data;
  data.SetShortName(u"Agent");
  data.SetKeyword(u"@alpha");
  data.SetURL("chrome-extension://" + extension->id() + "/?q={searchTerms}");
  const TemplateURL turl(data, TemplateURL::OMNIBOX_API_EXTENSION,
                         extension->id(), kT0,
                         /*wants_to_be_default_engine=*/false,
                         /*is_agent_extension=*/true);
  ::omnibox::RecordFeaturedAgentUsageForTesting(*prefs, turl, kT0);

  // Unloading (disable, update, crash, shutdown) preserves the stored score.
  for (UnloadedExtensionReason reason :
       {UnloadedExtensionReason::DISABLE, UnloadedExtensionReason::UPDATE,
        UnloadedExtensionReason::TERMINATE,
        UnloadedExtensionReason::PROFILE_SHUTDOWN}) {
    registry->TriggerOnUnloaded(extension.get(), reason);
    EXPECT_DOUBLE_EQ(
        ::omnibox::GetFeaturedAgentFrecencyScore(*prefs, turl, kT0), 1.0);
  }

  // ExtensionPrefs::OnExtensionUninstalled() fires OnExtensionPrefsDeleted()
  // for both normal uninstalls and garbage-collected unpacked extensions.
  ExtensionPrefs::Get(&profile)->OnExtensionUninstalled(
      extension->id(), mojom::ManifestLocation::kUnpacked,
      /*external_uninstall=*/false);
  EXPECT_FALSE(prefs->GetDict(::omnibox::kFeaturedAgentUsage)
                   .contains("extension:" + extension->id()));
  EXPECT_DOUBLE_EQ(::omnibox::GetFeaturedAgentFrecencyScore(*prefs, turl, kT0),
                   0.0);
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace extensions
