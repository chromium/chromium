// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/omnibox/browser/featured_agent_frecency.h"

#include <cmath>
#include <initializer_list>
#include <limits>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>

#include "base/json/values_util.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "base/values.h"
#include "components/omnibox/browser/omnibox_pref_names.h"
#include "components/omnibox/browser/omnibox_prefs.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/prefs/pref_registry.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_starter_pack_data.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace omnibox {
namespace {

using template_url_starter_pack_data::StarterPackId;

constexpr base::Time kT0 = base::Time::FromSecondsSinceUnixEpoch(1'700'000'000);

TemplateURL MakeStarterPack(StarterPackId id, std::u16string_view keyword) {
  TemplateURLData data;
  data.SetShortName(u"Starter");
  data.SetKeyword(keyword);
  data.SetURL("https://example.com/?q={searchTerms}");
  data.starter_pack_id = static_cast<int>(id);
  return TemplateURL(data);
}

TemplateURL MakeExtension(std::string_view id,
                          std::u16string_view keyword,
                          bool is_agent) {
  TemplateURLData data;
  data.SetShortName(u"Agent");
  data.SetKeyword(keyword);
  data.SetURL("chrome-extension://ext/?q={searchTerms}");
  return TemplateURL(data, TemplateURL::OMNIBOX_API_EXTENSION, std::string(id),
                     kT0, /*wants_to_be_default_engine=*/false, is_agent);
}

class FeaturedAgentFrecencyTest : public testing::Test {
 protected:
  FeaturedAgentFrecencyTest() { RegisterProfilePrefs(prefs_.registry()); }

  double Score(const TemplateURL& turl, base::Time now) {
    return GetFeaturedAgentFrecencyScore(prefs_, turl, now);
  }

  base::test::ScopedFeatureList features_{kFeaturedAgentFrecencyRanking};
  sync_preferences::TestingPrefServiceSyncable prefs_;
};

// Verifies non-syncable registration, ignoring ineligible agents without
// dirtying prefs, stable ID keying across duplicate/renamed keywords, and the
// stored per-entry schema.
TEST_F(FeaturedAgentFrecencyTest, NonSyncableSchemaAndStableKeys) {
  EXPECT_EQ(prefs_.registry()->GetRegistrationFlags(kFeaturedAgentUsage),
            PrefRegistry::NO_REGISTRATION_FLAGS);
  // Ineligible starter packs and empty extension IDs do not create the pref.
  const TemplateURL aimode =
      MakeStarterPack(StarterPackId::kAiMode, u"@aimode");
  const TemplateURL empty_ext = MakeExtension("", u"@empty", true);
  EXPECT_DOUBLE_EQ(Score(aimode, kT0), 0.0);
  RecordFeaturedAgentUsageForTesting(prefs_, aimode, kT0);
  RecordFeaturedAgentUsageForTesting(prefs_, empty_ext, kT0);
  EXPECT_FALSE(prefs_.HasPrefPath(kFeaturedAgentUsage));

  const TemplateURL gemini =
      MakeStarterPack(StarterPackId::kGemini, u"@gemini");
  const TemplateURL ext = MakeExtension("ext_a", u"@alpha", true);

  // Duplicate @gemini and renamed agent extensions share one key; bare
  // non-agent extension entries are excluded.
  RecordFeaturedAgentUsageForTesting(prefs_, gemini, kT0);
  RecordFeaturedAgentUsageForTesting(
      prefs_, MakeStarterPack(StarterPackId::kGemini, u"@gemdup"), kT0);
  RecordFeaturedAgentUsageForTesting(prefs_, ext, kT0);
  EXPECT_DOUBLE_EQ(Score(gemini, kT0), 2.0);
  EXPECT_DOUBLE_EQ(Score(MakeExtension("ext_a", u"@renamed", true), kT0), 1.0);
  EXPECT_DOUBLE_EQ(Score(MakeExtension("ext_a", u"alpha", false), kT0), 0.0);

  // Entries store only score and last_used under stable ID keys.
  const base::DictValue& dict = prefs_.GetDict(kFeaturedAgentUsage);
  EXPECT_EQ(dict.size(), 2u);
  const base::DictValue* gemini_entry = dict.FindDict("starter_pack:4");
  const base::DictValue* ext_entry = dict.FindDict("extension:ext_a");
  ASSERT_TRUE(gemini_entry && ext_entry);
  EXPECT_EQ(gemini_entry->size(), 2u);
  EXPECT_EQ(ext_entry->size(), 2u);
  EXPECT_EQ(ext_entry->FindDouble("score"), 1.0);
  EXPECT_EQ(base::ValueToTime(ext_entry->Find("last_used")), kT0);
}

// Verifies continuous exponential half-life decay, backward clock-skew
// clamping on read and write, and `half_life_days` parameter overrides.
TEST_F(FeaturedAgentFrecencyTest, DecayClockSkewAndHalfLifeParam) {
  const TemplateURL ext = MakeExtension("ext_a", u"@alpha", true);
  EXPECT_DOUBLE_EQ(Score(ext, kT0), 0.0);

  RecordFeaturedAgentUsageForTesting(prefs_, ext, kT0);
  EXPECT_DOUBLE_EQ(Score(ext, kT0 - base::Days(3)), 1.0);
  EXPECT_NEAR(Score(ext, kT0 + base::Hours(84)), std::sqrt(0.5), 1e-9);
  EXPECT_DOUBLE_EQ(Score(ext, kT0 + base::Days(7)), 0.5);
  EXPECT_DOUBLE_EQ(Score(ext, kT0 + base::Days(14)), 0.25);
  EXPECT_GT(Score(ext, kT0 + base::Days(120)), 0.0);

  // Subsequent submit adds 1.0 to the decayed score; backward submit clamps.
  RecordFeaturedAgentUsageForTesting(prefs_, ext, kT0 + base::Days(7));
  EXPECT_DOUBLE_EQ(Score(ext, kT0 + base::Days(7)), 1.5);
  RecordFeaturedAgentUsageForTesting(prefs_, ext, kT0 + base::Days(5));
  EXPECT_DOUBLE_EQ(Score(ext, kT0 + base::Days(5)), 2.5);

  // Positive `half_life_days` rescales decay; non-positive disables decay.
  for (const auto& [days, offset, expected] :
       std::initializer_list<std::tuple<const char*, int, double>>{
           {"2", 7, 1.25}, {"0", 30, 2.5}, {"-1", 30, 2.5}}) {
    base::test::ScopedFeatureList param;
    param.InitAndEnableFeatureWithParameters(kFeaturedAgentFrecencyRanking,
                                             {{"half_life_days", days}});
    EXPECT_DOUBLE_EQ(Score(ext, kT0 + base::Days(offset)), expected) << days;
  }
}

// Verifies malformed stored entries score 0.0, integer scores are accepted, and
// incrementing `double::max()` stays finite without overflowing to infinity.
TEST_F(FeaturedAgentFrecencyTest, MalformedEntries) {
  const TemplateURL ext_a = MakeExtension("ext_a", u"@alpha", true);
  auto set_raw = [&](base::Value v) {
    ScopedDictPrefUpdate(&prefs_, kFeaturedAgentUsage)
        ->Set("extension:ext_a", std::move(v));
  };
  auto entry = [](base::Value s, base::Time t) {
    return base::DictValue()
        .Set("score", std::move(s))
        .Set("last_used", base::TimeToValue(t));
  };
  base::ListValue bad;
  bad.Append("not-a-dict");
  bad.Append(entry(base::Value(-2.0), kT0));
  bad.Append(entry(base::Value("bad"), kT0));
  bad.Append(base::DictValue().Set("score", 2.0));
  bad.Append(entry(base::Value(2.0), base::Time()));
  bad.Append(entry(base::Value(2.0), base::Time::Min()));
  bad.Append(entry(base::Value(2.0), base::Time::Max()));
  for (base::Value& v : bad) {
    SCOPED_TRACE(v.DebugString());
    set_raw(std::move(v));
    EXPECT_DOUBLE_EQ(Score(ext_a, kT0), 0.0);
  }

  // JSON-deserialized integer scores are read as doubles via FindDouble().
  set_raw(base::Value(entry(base::Value(3), kT0)));
  EXPECT_DOUBLE_EQ(Score(ext_a, kT0), 3.0);
  // Adding 1.0 to the maximum finite double rounds back to kMax (not infinity).
  const double kMax = std::numeric_limits<double>::max();
  set_raw(base::Value(entry(base::Value(kMax), kT0)));
  RecordFeaturedAgentUsageForTesting(prefs_, ext_a, kT0);
  EXPECT_DOUBLE_EQ(Score(ext_a, kT0), kMax);
}

// Verifies removing an extension's entry avoids dirtying prefs when empty or
// absent and deletes only that extension even when the feature is disabled.
TEST_F(FeaturedAgentFrecencyTest, RemoveExtensionUsage) {
  const TemplateURL ext_a = MakeExtension("ext_a", u"@alpha", true);
  const TemplateURL ext_b = MakeExtension("ext_b", u"@beta", true);
  const TemplateURL gemini =
      MakeStarterPack(StarterPackId::kGemini, u"@gemini");

  RemoveFeaturedAgentExtensionUsage(prefs_, "");
  RemoveFeaturedAgentExtensionUsage(prefs_, "ext_a");
  EXPECT_FALSE(prefs_.HasPrefPath(kFeaturedAgentUsage));

  RecordFeaturedAgentUsageForTesting(prefs_, ext_a, kT0);
  RecordFeaturedAgentUsageForTesting(prefs_, ext_b, kT0);
  RecordFeaturedAgentUsageForTesting(prefs_, gemini, kT0);
  // Removal still runs with the feature disabled and leaves other entries.
  base::test::ScopedFeatureList off;
  off.InitAndDisableFeature(kFeaturedAgentFrecencyRanking);
  RemoveFeaturedAgentExtensionUsage(prefs_, "ext_a");
  EXPECT_FALSE(prefs_.GetDict(kFeaturedAgentUsage).contains("extension:ext_a"));
  EXPECT_DOUBLE_EQ(Score(ext_b, kT0), 1.0);
  EXPECT_DOUBLE_EQ(Score(gemini, kT0), 1.0);
}

}  // namespace
}  // namespace omnibox
