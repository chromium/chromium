// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/variations/experiment_overlay.h"

#include <stddef.h>

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "base/base64url.h"
#include "base/feature_list.h"
#include "base/json/json_writer.h"
#include "base/test/fuzztest_support.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/values_test_util.h"
#include "components/variations/variations_features.h"
#include "components/variations/variations_test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/fuzztest/src/fuzztest/fuzztest.h"

namespace variations {
namespace {

BASE_FEATURE(kExperimentOverlayUnexposedTestFeatureA,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kExperimentOverlayUnexposedTestFeatureB,
             base::FEATURE_ENABLED_BY_DEFAULT);

constexpr char kTestStudyName[] = "AIFuseboxIOSModelPicker";
constexpr char kTestGroupName[] = "Enabled_Arm2";
constexpr char kTestSource[] = "finch_gcl";
constexpr char kTestFeatureName[] = "OverlayTestFeature";
constexpr char kParamModelTier[] = "model_tier";
constexpr char kParamValuePro[] = "pro";
constexpr char kParamMaxItems[] = "max_items";
constexpr char kParamValueFour[] = "4";
constexpr char kTestVariationId[] = "3391024";
constexpr char kTestTriggerVariationId[] = "t3391025";
constexpr char kConflictFeatureName[] = "ConflictFeature";
constexpr char kConflictingFlagName[] = "some-flag-name";
constexpr char kCompetingFeatureStudyName[] = "CompetingOmniboxStudy";
constexpr uint32_t kTestLayerId = 42;
constexpr uint32_t kPinnedMemberId = 1;

// Returns the smallest valid overlay payload dictionary.
base::DictValue CreateMinimalPayloadDict() {
  base::DictValue dict;
  dict.Set(ExperimentOverlayConfig::kKeyVersion,
           ExperimentOverlayConfig::kCurrentPayloadVersion);
  dict.Set(ExperimentOverlayConfig::kKeyStudyName, kTestStudyName);
  dict.Set(ExperimentOverlayConfig::kKeyGroupName, kTestGroupName);
  return dict;
}

base::ListValue CreateStringList(const std::vector<std::string>& values) {
  base::ListValue list;
  for (const std::string& value : values) {
    list.Append(value);
  }
  return list;
}

// Encodes a raw JSON string into an unpadded Base64URL token.
std::string EncodeWireJsonPayload(std::string_view raw_json) {
  return base::Base64UrlEncode(raw_json,
                               base::Base64UrlEncodePolicy::OMIT_PADDING);
}

class ExperimentOverlayTest : public ::testing::Test {
 protected:
  ExperimentOverlayTest() {
    scoped_feature_list_.InitWithEmptyFeatureAndFieldTrialLists();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Tests that encoding and decoding round-trip a full configuration.
TEST_F(ExperimentOverlayTest, EncodeAndDecodePayloadRoundTrip) {
  ExperimentOverlayConfig config;
  config.source = kTestSource;
  config.study_name = kTestStudyName;
  config.group_name = kTestGroupName;
  config.enable_features = {kExperimentOverlayUnexposedTestFeatureA.name};
  config.disable_features = {kExperimentOverlayUnexposedTestFeatureB.name};
  config.params[kParamModelTier] = kParamValuePro;
  config.params[kParamMaxItems] = kParamValueFour;
  config.variation_ids = {kTestVariationId, kTestTriggerVariationId};
  config.layer = ExperimentOverlayConfig::LayerMemberSpec{
      .layer_id = kTestLayerId,
      .layer_member_id = kPinnedMemberId,
  };

  std::optional<std::string> encoded =
      EncodeExperimentOverlayPayloadForTesting(config);
  ASSERT_TRUE(encoded.has_value());
  EXPECT_FALSE(encoded->empty());

  std::optional<ExperimentOverlayConfig> decoded =
      DecodeExperimentOverlayPayload(*encoded);
  ASSERT_TRUE(decoded.has_value());
  EXPECT_EQ(*decoded, config);
}

// Tests that canonical wire JSON matches the test encoder and decodes
// whether padded or unpadded.
TEST_F(ExperimentOverlayTest, DecodesCanonicalWireJsonPayload) {
  base::DictValue wire;
  wire.Set("v", 1);
  wire.Set("src", kTestSource);
  wire.Set("s", kTestStudyName);
  wire.Set("g", kTestGroupName);
  wire.Set("ef",
           CreateStringList({kTestFeatureName,
                             kExperimentOverlayUnexposedTestFeatureA.name}));
  wire.Set("df", CreateStringList({kConflictFeatureName}));
  wire.Set("p", base::DictValue().Set(kParamModelTier, kParamValuePro));
  wire.Set("vid",
           CreateStringList({kTestVariationId, kTestTriggerVariationId}));
  wire.Set("l", base::DictValue()
                    .Set("id", static_cast<int>(kTestLayerId))
                    .Set("m", static_cast<int>(kPinnedMemberId)));

  ExperimentOverlayConfig expected;
  expected.source = kTestSource;
  expected.study_name = kTestStudyName;
  expected.group_name = kTestGroupName;
  expected.enable_features = {kTestFeatureName,
                              kExperimentOverlayUnexposedTestFeatureA.name};
  expected.disable_features = {kConflictFeatureName};
  expected.params[kParamModelTier] = kParamValuePro;
  expected.variation_ids = {kTestVariationId, kTestTriggerVariationId};
  expected.layer = ExperimentOverlayConfig::LayerMemberSpec{
      .layer_id = kTestLayerId,
      .layer_member_id = kPinnedMemberId,
  };

  std::optional<std::string> raw_json = base::WriteJson(wire);
  ASSERT_TRUE(raw_json.has_value());
  const std::string unpadded = EncodeWireJsonPayload(*raw_json);
  const std::string padded = base::Base64UrlEncode(
      *raw_json, base::Base64UrlEncodePolicy::INCLUDE_PADDING);
  ASSERT_NE(padded, unpadded);
  ASSERT_TRUE(padded.ends_with("="));

  EXPECT_EQ(EncodeExperimentOverlayPayloadForTesting(expected), unpadded);
  EXPECT_EQ(DecodeExperimentOverlayPayload(unpadded), expected);
  EXPECT_EQ(DecodeExperimentOverlayPayload(padded), expected);
}

// Tests that URL-safe Base64 characters decode while standard ones fail.
TEST_F(ExperimentOverlayTest, DecodesUrlSafeAlphabetAndRejectsStandardBase64) {
  ExperimentOverlayConfig config;
  config.source = ExperimentOverlayConfig::kDefaultSource;
  config.study_name = kTestStudyName;
  config.group_name = kTestGroupName;
  config.params[kParamModelTier] = ">>>???";

  std::optional<std::string> encoded =
      EncodeExperimentOverlayPayloadForTesting(config);
  ASSERT_TRUE(encoded.has_value());
  ASSERT_NE(encoded->find('-'), std::string::npos);
  ASSERT_NE(encoded->find('_'), std::string::npos);
  EXPECT_EQ(DecodeExperimentOverlayPayload(*encoded), config);

  std::string with_plus = *encoded;
  std::ranges::replace(with_plus, '-', '+');
  EXPECT_FALSE(DecodeExperimentOverlayPayload(with_plus).has_value());

  std::string with_slash = *encoded;
  std::ranges::replace(with_slash, '_', '/');
  EXPECT_FALSE(DecodeExperimentOverlayPayload(with_slash).has_value());
}

// Tests that decoding rejects malformed Base64URL, non-UTF-8, invalid
// JSON, and schema-invalid payloads.
TEST_F(ExperimentOverlayTest, RejectsMalformedEncodedPayloads) {
  EXPECT_FALSE(DecodeExperimentOverlayPayload("").has_value());
  EXPECT_FALSE(DecodeExperimentOverlayPayload("A").has_value());

  // Rejects spurious padding on an already-aligned payload.
  const std::string aligned_unpadded =
      EncodeWireJsonPayload(R"({"v":1,"s":"St","g":"G"})");
  ASSERT_EQ(aligned_unpadded.size() % 4, 0u);
  EXPECT_FALSE(
      DecodeExperimentOverlayPayload(aligned_unpadded + "=").has_value());

  // Rejects percent-encoded padding (`%3D`) and tokens containing newlines.
  constexpr std::string_view kValidMinimalJson = R"({"v":1,"s":"S","g":"G"})";
  const std::string unpadded_minimal = EncodeWireJsonPayload(kValidMinimalJson);
  const std::string padded_minimal = base::Base64UrlEncode(
      kValidMinimalJson, base::Base64UrlEncodePolicy::INCLUDE_PADDING);
  ASSERT_TRUE(padded_minimal.ends_with("="));
  ASSERT_FALSE(padded_minimal.ends_with("=="));
  ASSERT_TRUE(DecodeExperimentOverlayPayload(padded_minimal).has_value());
  const std::string percent_encoded_padding =
      padded_minimal.substr(0, padded_minimal.size() - 1) + "%3D";
  EXPECT_FALSE(
      DecodeExperimentOverlayPayload(percent_encoded_padding).has_value());
  EXPECT_FALSE(DecodeExperimentOverlayPayload(unpadded_minimal.substr(0, 4) +
                                              "\n" + unpadded_minimal.substr(4))
                   .has_value());

  EXPECT_FALSE(
      DecodeExperimentOverlayPayload("not-valid-base64!@#").has_value());

  const std::string invalid_utf8_json =
      std::string(R"({"v":1,"s":"S","g":"G","p":{"k":")") + "\xFF\xFE" +
      R"("}})";
  EXPECT_FALSE(
      DecodeExperimentOverlayPayload(EncodeWireJsonPayload(invalid_utf8_json))
          .has_value());
  EXPECT_FALSE(DecodeExperimentOverlayPayload(
                   EncodeWireJsonPayload(
                       R"({"v":1,"s":"S","g":"G","p":{"k":"\uD800"}})"))
                   .has_value());

  EXPECT_FALSE(DecodeExperimentOverlayPayload(EncodeWireJsonPayload("not json"))
                   .has_value());
  EXPECT_FALSE(
      DecodeExperimentOverlayPayload(EncodeWireJsonPayload("[1]")).has_value());
  EXPECT_FALSE(
      DecodeExperimentOverlayPayload(EncodeWireJsonPayload("{}")).has_value());
  EXPECT_FALSE(DecodeExperimentOverlayPayload(
                   EncodeWireJsonPayload(R"({"v":2,"s":"S","g":"G"})"))
                   .has_value());
  EXPECT_FALSE(DecodeExperimentOverlayPayload(
                   EncodeWireJsonPayload(R"({"v":1,"s":"S","g":"G","x":NaN})"))
                   .has_value());
  EXPECT_FALSE(DecodeExperimentOverlayPayload(
                   EncodeWireJsonPayload(R"({"v":1,"s":"S","g":"G"}junk)"))
                   .has_value());
}

// Tests that decoding accepts payloads at the size limit and rejects
// valid payloads exceeding it.
TEST_F(ExperimentOverlayTest, EnforcesEncodedPayloadSizeLimit) {
  static_assert(ExperimentOverlayConfig::kMaxEncodedPayloadBytes % 4 == 0);
  constexpr size_t kMaxRawJsonBytes =
      (ExperimentOverlayConfig::kMaxEncodedPayloadBytes / 4) * 3;

  ExperimentOverlayConfig at_limit_config;
  at_limit_config.source = ExperimentOverlayConfig::kDefaultSource;
  at_limit_config.study_name = kTestStudyName;
  at_limit_config.group_name = kTestGroupName;
  at_limit_config.params[kParamModelTier] = "";

  std::optional<std::string> base_json =
      base::WriteJson(at_limit_config.ToDict());
  ASSERT_TRUE(base_json.has_value());
  ASSERT_LT(base_json->size(), kMaxRawJsonBytes);
  at_limit_config.params[kParamModelTier] =
      std::string(kMaxRawJsonBytes - base_json->size(), 'x');

  std::optional<std::string> at_limit =
      EncodeExperimentOverlayPayloadForTesting(at_limit_config);
  ASSERT_TRUE(at_limit.has_value());
  ASSERT_EQ(at_limit->size(), ExperimentOverlayConfig::kMaxEncodedPayloadBytes);
  EXPECT_EQ(DecodeExperimentOverlayPayload(*at_limit), at_limit_config);

  ExperimentOverlayConfig over_limit_config = at_limit_config;
  over_limit_config.params[kParamModelTier].push_back('x');
  std::optional<std::string> over_limit =
      EncodeExperimentOverlayPayloadForTesting(over_limit_config);
  ASSERT_TRUE(over_limit.has_value());
  ASSERT_GT(over_limit->size(),
            ExperimentOverlayConfig::kMaxEncodedPayloadBytes);
  EXPECT_FALSE(DecodeExperimentOverlayPayload(*over_limit).has_value());
}

// Full wire payload pinned independently of the `kKey*` constants so key
// renames or swaps break this test before they break external producers.
constexpr char kFullWirePayload[] = R"({
  "v": 1, "src": "finch_gcl", "s": "AIFuseboxIOSModelPicker",
  "g": "Enabled_Arm2", "ef": ["FeatureA"], "df": ["FeatureB"],
  "p": {"max_items": "4"}, "vid": ["3391024", "t3391025"],
  "l": {"id": 42, "m": 1}
})";

// Tests that `FromDict()` and `ToDict()` match a literal full wire payload.
TEST_F(ExperimentOverlayTest, FromDictAndToDictMatchFullWirePayload) {
  std::optional<ExperimentOverlayConfig> config =
      ExperimentOverlayConfig::FromDict(
          base::test::ParseJsonDict(kFullWirePayload));
  ASSERT_TRUE(config.has_value());
  EXPECT_EQ(config->source, "finch_gcl");
  EXPECT_EQ(config->study_name, "AIFuseboxIOSModelPicker");
  EXPECT_EQ(config->group_name, "Enabled_Arm2");
  EXPECT_THAT(config->enable_features, testing::ElementsAre("FeatureA"));
  EXPECT_THAT(config->disable_features, testing::ElementsAre("FeatureB"));
  EXPECT_THAT(config->params,
              testing::ElementsAre(testing::Pair("max_items", "4")));
  EXPECT_THAT(config->variation_ids,
              testing::ElementsAre("3391024", "t3391025"));
  ASSERT_TRUE(config->layer.has_value());
  EXPECT_EQ(config->layer->layer_id, 42u);
  EXPECT_EQ(config->layer->layer_member_id, 1u);
  EXPECT_THAT(config->ToDict(), base::test::IsJson(kFullWirePayload));
}

// Tests that a minimal literal payload defaults `src` and that `ToDict()`
// omits empty optional fields.
TEST_F(ExperimentOverlayTest, FromDictAndToDictMatchMinimalWirePayload) {
  std::optional<ExperimentOverlayConfig> config =
      ExperimentOverlayConfig::FromDict(
          base::test::ParseJsonDict(R"({"v": 1, "s": "Study", "g": "Group"})"));
  ASSERT_TRUE(config.has_value());
  EXPECT_EQ(config->source, ExperimentOverlayConfig::kDefaultSource);
  EXPECT_THAT(config->ToDict(),
              base::test::IsJson(
                  R"({"v": 1, "src": "json", "s": "Study", "g": "Group"})"));
}

// Tests that `GetAllReferencedFeatures()` returns the sorted union of the
// enabled and disabled feature lists.
TEST_F(ExperimentOverlayTest, GetAllReferencedFeaturesReturnsUnion) {
  ExperimentOverlayConfig config;
  EXPECT_TRUE(config.GetAllReferencedFeatures().empty());

  config.enable_features = {"FeatureB", "FeatureA"};
  config.disable_features = {"FeatureC"};
  EXPECT_THAT(config.GetAllReferencedFeatures(),
              testing::ElementsAre("FeatureA", "FeatureB", "FeatureC"));
}

// Tests that a payload without a version is rejected.
TEST_F(ExperimentOverlayTest, FromDictRejectsMissingVersion) {
  base::DictValue dict = CreateMinimalPayloadDict();
  dict.Remove(ExperimentOverlayConfig::kKeyVersion);
  EXPECT_FALSE(ExperimentOverlayConfig::FromDict(dict).has_value());
}

// Tests that a payload with an unsupported version is rejected.
TEST_F(ExperimentOverlayTest, FromDictRejectsUnsupportedVersion) {
  base::DictValue dict = CreateMinimalPayloadDict();
  dict.Set(ExperimentOverlayConfig::kKeyVersion,
           ExperimentOverlayConfig::kCurrentPayloadVersion + 1);
  EXPECT_FALSE(ExperimentOverlayConfig::FromDict(dict).has_value());
}

class ExperimentOverlayWrongTypeTest
    : public testing::TestWithParam<const char*> {};

// Tests that an optional field with a non-matching JSON type is rejected.
TEST_P(ExperimentOverlayWrongTypeTest, FromDictRejectsWrongType) {
  base::DictValue dict = CreateMinimalPayloadDict();
  dict.Set(GetParam(), 123);
  EXPECT_FALSE(ExperimentOverlayConfig::FromDict(dict).has_value());
}

INSTANTIATE_TEST_SUITE_P(All,
                         ExperimentOverlayWrongTypeTest,
                         testing::Values("src", "ef", "df", "p", "vid", "l"));

// Describes whether `name` is accepted in the payload field `key`.
struct NameTestCase {
  const char* test_name;
  const char* key;
  const char* name;
  bool accepted;
};

class ExperimentOverlayNameTest : public testing::TestWithParam<NameTestCase> {
};

// Tests study and group name validation in `FromDict()`.
TEST_P(ExperimentOverlayNameTest, FromDictValidatesName) {
  base::DictValue dict = CreateMinimalPayloadDict();
  dict.Set(GetParam().key, GetParam().name);
  EXPECT_EQ(ExperimentOverlayConfig::FromDict(dict).has_value(),
            GetParam().accepted);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    ExperimentOverlayNameTest,
    testing::Values(NameTestCase{"StudyEmpty", "s", "", false},
                    NameTestCase{"StudySlash", "s", "Study/Name", false},
                    NameTestCase{"StudyComma", "s", "Study,Name", false},
                    NameTestCase{"StudyLessThan", "s", "Study<Name", false},
                    NameTestCase{"StudyAsterisk", "s", "Study*Name", false},
                    NameTestCase{"StudyControl", "s", "Study\x01Name", false},
                    NameTestCase{"StudyTab", "s", "Study\tName", false},
                    NameTestCase{"StudyDel", "s", "Study\x7FName", false},
                    NameTestCase{"StudyUtf8", "s", "Study\xC3\xA9Name", false},
                    NameTestCase{"StudyPeriodAndColon", "s", "Study.Name:V2",
                                 true},
                    NameTestCase{"GroupEmpty", "g", "", false},
                    NameTestCase{"GroupSlash", "g", "Group/Name", false},
                    NameTestCase{"GroupLessThan", "g", "Group<Name", false},
                    NameTestCase{"GroupAsterisk", "g", "Group*Name", false},
                    NameTestCase{"GroupControl", "g", "Group\x01Name", false},
                    NameTestCase{"GroupTab", "g", "Group\tName", false},
                    NameTestCase{"GroupDel", "g", "Group\x7FName", false},
                    NameTestCase{"GroupUtf8", "g", "Group\xC3\xA9Name", false},
                    NameTestCase{"GroupListSeparators", "g",
                                 "Enabled,max_queue_time:75ms,_V4.1", true}),
    [](const testing::TestParamInfo<NameTestCase>& info) {
      return info.param.test_name;
    });

// Describes whether `name` is accepted in either feature list.
struct FeatureNameTestCase {
  const char* test_name;
  const char* name;
  bool accepted;
};

class ExperimentOverlayFeatureNameTest
    : public testing::TestWithParam<FeatureNameTestCase> {};

// Tests feature name validation in both feature lists in `FromDict()`.
TEST_P(ExperimentOverlayFeatureNameTest, FromDictValidatesFeatureName) {
  for (const char* list_key : {"ef", "df"}) {
    SCOPED_TRACE(list_key);
    base::DictValue dict = CreateMinimalPayloadDict();
    dict.Set(list_key, CreateStringList({GetParam().name}));
    EXPECT_EQ(ExperimentOverlayConfig::FromDict(dict).has_value(),
              GetParam().accepted);
  }
}

INSTANTIATE_TEST_SUITE_P(
    All,
    ExperimentOverlayFeatureNameTest,
    testing::Values(
        FeatureNameTestCase{"Empty", "", false},
        FeatureNameTestCase{"Slash", "Feature/X", false},
        FeatureNameTestCase{"Comma", "Feature,X", false},
        FeatureNameTestCase{"LessThan", "Feature<X", false},
        FeatureNameTestCase{"Asterisk", "Feature*X", false},
        FeatureNameTestCase{"Control", "Feature\x01X", false},
        FeatureNameTestCase{"Tab", "Feature\tX", false},
        FeatureNameTestCase{"Del", "Feature\x7FX", false},
        FeatureNameTestCase{"Utf8", "Feature\xC3\xA9X", false},
        FeatureNameTestCase{"OptInFlag", "EnableExperimentOverlay", false},
        FeatureNameTestCase{"KillSwitch", "ExperimentOverlayKillSwitch", false},
        FeatureNameTestCase{"PeriodAndColon", "Feature.Name:V2", true}),
    [](const testing::TestParamInfo<FeatureNameTestCase>& info) {
      return info.param.test_name;
    });

// Tests that duplicate entries within a feature list are rejected.
TEST_F(ExperimentOverlayTest, FromDictRejectsDuplicateFeature) {
  for (const char* list_key : {ExperimentOverlayConfig::kKeyEnableFeatures,
                               ExperimentOverlayConfig::kKeyDisableFeatures}) {
    SCOPED_TRACE(list_key);
    base::DictValue dict = CreateMinimalPayloadDict();
    dict.Set(list_key, CreateStringList({kTestFeatureName, kConflictFeatureName,
                                         kTestFeatureName}));
    EXPECT_FALSE(ExperimentOverlayConfig::FromDict(dict).has_value());
  }
}

// Tests that a feature present in both feature lists is rejected.
TEST_F(ExperimentOverlayTest, FromDictRejectsFeatureInBothLists) {
  base::DictValue dict = CreateMinimalPayloadDict();
  dict.Set(ExperimentOverlayConfig::kKeyEnableFeatures,
           CreateStringList({kConflictFeatureName}));
  dict.Set(ExperimentOverlayConfig::kKeyDisableFeatures,
           CreateStringList({kConflictFeatureName}));
  EXPECT_FALSE(ExperimentOverlayConfig::FromDict(dict).has_value());
}

// Tests that an empty parameter key is rejected.
TEST_F(ExperimentOverlayTest, FromDictRejectsEmptyParamKey) {
  base::DictValue dict = CreateMinimalPayloadDict();
  base::DictValue params;
  params.Set("", kParamValuePro);
  dict.Set(ExperimentOverlayConfig::kKeyParams, std::move(params));
  EXPECT_FALSE(ExperimentOverlayConfig::FromDict(dict).has_value());
}

// Describes a list of variation IDs that `FromDict()` must reject.
struct InvalidVariationIdsTestCase {
  const char* test_name;
  std::vector<std::string> variation_ids;
};

class ExperimentOverlayInvalidVariationIdsTest
    : public testing::TestWithParam<InvalidVariationIdsTestCase> {};

// Tests that non-numeric, non-positive, or duplicate variation IDs fail.
TEST_P(ExperimentOverlayInvalidVariationIdsTest, FromDictRejects) {
  base::DictValue dict = CreateMinimalPayloadDict();
  dict.Set(ExperimentOverlayConfig::kKeyVariationIds,
           CreateStringList(GetParam().variation_ids));
  EXPECT_FALSE(ExperimentOverlayConfig::FromDict(dict).has_value());
}

INSTANTIATE_TEST_SUITE_P(
    All,
    ExperimentOverlayInvalidVariationIdsTest,
    testing::Values(
        InvalidVariationIdsTestCase{"NonNumeric", {"abc"}},
        InvalidVariationIdsTestCase{"Zero", {"0"}},
        InvalidVariationIdsTestCase{"Negative", {"-42"}},
        InvalidVariationIdsTestCase{"TriggerOnly", {"t"}},
        InvalidVariationIdsTestCase{"TriggerZero", {"t0"}},
        InvalidVariationIdsTestCase{"PlusSign", {"+3391024"}},
        InvalidVariationIdsTestCase{"TriggerPlusSign", {"t+3391024"}},
        InvalidVariationIdsTestCase{"Duplicate", {"3391024", "3391024"}},
        InvalidVariationIdsTestCase{"DuplicateAcrossTrigger",
                                    {"3391024", "t3391024"}}),
    [](const testing::TestParamInfo<InvalidVariationIdsTestCase>& info) {
      return info.param.test_name;
    });

class ExperimentOverlayInvalidLayerTest
    : public testing::TestWithParam<std::pair<int, int>> {};

// Tests that a layer without positive layer and member IDs is rejected.
TEST_P(ExperimentOverlayInvalidLayerTest, FromDictRejects) {
  base::DictValue dict = CreateMinimalPayloadDict();
  base::DictValue layer;
  layer.Set(ExperimentOverlayConfig::kKeyLayerId, GetParam().first);
  layer.Set(ExperimentOverlayConfig::kKeyLayerMemberId, GetParam().second);
  dict.Set(ExperimentOverlayConfig::kKeyLayer, std::move(layer));
  EXPECT_FALSE(ExperimentOverlayConfig::FromDict(dict).has_value());
}

INSTANTIATE_TEST_SUITE_P(All,
                         ExperimentOverlayInvalidLayerTest,
                         testing::Values(std::pair(0, 1),
                                         std::pair(1, 0),
                                         std::pair(-1, 1),
                                         std::pair(1, -1)));

// Tests that every `ExperimentOverlayConflict::Type` round-trips through its
// string form and through `ToDict`/`FromDict`.
TEST_F(ExperimentOverlayTest, ConflictTypesRoundTrip) {
  for (ExperimentOverlayConflict::Type type : {
           ExperimentOverlayConflict::Type::kChromeFlags,
           ExperimentOverlayConflict::Type::kSeedSameStudy,
           ExperimentOverlayConflict::Type::kSeedFeatureOverlap,
           ExperimentOverlayConflict::Type::kSeedLayerConflict,
       }) {
    const std::string_view type_string =
        ExperimentOverlayConflict::TypeToString(type);
    SCOPED_TRACE(type_string);
    EXPECT_EQ(ExperimentOverlayConflict::TypeFromString(type_string), type);

    const ExperimentOverlayConflict conflict(
        type, kConflictFeatureName, ExperimentOverlayConflict::kStateEnabled);
    EXPECT_EQ(ExperimentOverlayConflict::FromDict(conflict.ToDict()), conflict);
  }
  EXPECT_FALSE(
      ExperimentOverlayConflict::TypeFromString("unknown_type").has_value());
}

// Tests that `ExperimentOverlayConflict` dictionary serialization matches
// literal JSON with and without `detail`, and accepts explicit empty `detail`.
TEST_F(ExperimentOverlayTest, ConflictDictSerializationMatchesLiteralJson) {
  const ExperimentOverlayConflict with_detail(
      ExperimentOverlayConflict::Type::kChromeFlags, kConflictingFlagName,
      ExperimentOverlayConflict::kStateEnabled);
  constexpr char kConflictWithDetailJson[] = R"({
    "type": "chrome_flags",
    "name": "some-flag-name",
    "detail": "Enabled"
  })";
  EXPECT_THAT(with_detail.ToDict(),
              base::test::IsJson(kConflictWithDetailJson));
  EXPECT_THAT(ExperimentOverlayConflict::FromDict(
                  base::test::ParseJsonDict(kConflictWithDetailJson)),
              testing::Optional(with_detail));

  const ExperimentOverlayConflict without_detail(
      ExperimentOverlayConflict::Type::kSeedSameStudy,
      kCompetingFeatureStudyName, "");
  constexpr char kConflictWithoutDetailJson[] = R"({
    "type": "seed_same_study",
    "name": "CompetingOmniboxStudy"
  })";
  EXPECT_THAT(without_detail.ToDict(),
              base::test::IsJson(kConflictWithoutDetailJson));
  EXPECT_THAT(ExperimentOverlayConflict::FromDict(
                  base::test::ParseJsonDict(kConflictWithoutDetailJson)),
              testing::Optional(without_detail));
  EXPECT_THAT(ExperimentOverlayConflict::FromDict(base::test::ParseJsonDict(
                  R"({
                    "type": "seed_same_study",
                    "name": "CompetingOmniboxStudy",
                    "detail": ""
                  })")),
              testing::Optional(without_detail));
}

struct InvalidConflictDictTestCase {
  const char* test_name;
  const char* json;
};

class ExperimentOverlayInvalidConflictDictTest
    : public testing::TestWithParam<InvalidConflictDictTestCase> {};

// Tests that `ExperimentOverlayConflict::FromDict()` rejects missing, empty,
// unknown, or wrong-typed fields.
TEST_P(ExperimentOverlayInvalidConflictDictTest, ReturnsNullopt) {
  EXPECT_FALSE(ExperimentOverlayConflict::FromDict(
                   base::test::ParseJsonDict(GetParam().json))
                   .has_value());
}

INSTANTIATE_TEST_SUITE_P(
    All,
    ExperimentOverlayInvalidConflictDictTest,
    testing::Values(
        InvalidConflictDictTestCase{"MissingType", R"({"name": "Flag"})"},
        InvalidConflictDictTestCase{"WrongTypeForType",
                                    R"({"type": 123, "name": "Flag"})"},
        InvalidConflictDictTestCase{
            "UnknownType", R"({"type": "unknown_type", "name": "Flag"})"},
        InvalidConflictDictTestCase{"MissingName",
                                    R"({"type": "chrome_flags"})"},
        InvalidConflictDictTestCase{"EmptyName",
                                    R"({"type": "chrome_flags", "name": ""})"},
        InvalidConflictDictTestCase{"WrongTypeForName",
                                    R"({"type": "chrome_flags", "name": 42})"},
        InvalidConflictDictTestCase{
            "NullDetail",
            R"({"type": "chrome_flags", "name": "Flag", "detail": null})"},
        InvalidConflictDictTestCase{
            "WrongTypeForDetail",
            R"({"type": "chrome_flags", "name": "Flag", "detail": 123})"},
        InvalidConflictDictTestCase{
            "ListDetail",
            R"({"type": "chrome_flags", "name": "Flag", "detail": []})"}),
    [](const testing::TestParamInfo<InvalidConflictDictTestCase>& info) {
      return info.param.test_name;
    });

// Tests that variation ID parsing accepts ASCII digits after an optional 't'.
TEST_F(ExperimentOverlayTest, ParseVariationIdAcceptsDigits) {
  EXPECT_EQ(ParseExperimentOverlayVariationId("3391024"), 3391024);
  EXPECT_EQ(ParseExperimentOverlayVariationId("t3391024"), 3391024);
}

class ExperimentOverlayInvalidVariationIdParseTest
    : public testing::TestWithParam<const char*> {};

// Tests that variation ID parsing rejects anything but positive ASCII digits.
TEST_P(ExperimentOverlayInvalidVariationIdParseTest, ReturnsNullopt) {
  EXPECT_FALSE(ParseExperimentOverlayVariationId(GetParam()).has_value());
}

INSTANTIATE_TEST_SUITE_P(All,
                         ExperimentOverlayInvalidVariationIdParseTest,
                         testing::Values("",
                                         "t",
                                         "0",
                                         "t0",
                                         "-5",
                                         "+5",
                                         "t+5",
                                         " 5",
                                         "5 ",
                                         "5a",
                                         "tt5",
                                         "99999999999"));

// Tests that channel gating allows only Canary, Dev, and unbranded builds.
TEST_F(ExperimentOverlayTest, ChannelGating) {
  EXPECT_TRUE(IsExperimentOverlayAllowed(version_info::Channel::UNKNOWN));
  EXPECT_TRUE(IsExperimentOverlayAllowed(version_info::Channel::CANARY));
  EXPECT_TRUE(IsExperimentOverlayAllowed(version_info::Channel::DEV));
  EXPECT_FALSE(IsExperimentOverlayAllowed(version_info::Channel::BETA));
  EXPECT_FALSE(IsExperimentOverlayAllowed(version_info::Channel::STABLE));
}

// Tests that feature gating requires user opt-in and no active kill switch.
TEST_F(ExperimentOverlayTest, FeatureGating) {
  EXPECT_FALSE(IsExperimentOverlayFeatureEnabled());

  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitWithFeatures(
        /*enabled_features=*/{kEnableExperimentOverlay},
        /*disabled_features=*/{});
    EXPECT_TRUE(IsExperimentOverlayFeatureEnabled());
  }

  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitWithFeatures(
        /*enabled_features=*/{kEnableExperimentOverlay,
                              kExperimentOverlayKillSwitch},
        /*disabled_features=*/{});
    EXPECT_FALSE(IsExperimentOverlayFeatureEnabled());
  }
}

std::vector<std::tuple<std::string>> DecodePayloadSeeds() {
  return {
      {EncodeWireJsonPayload(kFullWirePayload)},
      {base::Base64UrlEncode(kFullWirePayload,
                             base::Base64UrlEncodePolicy::INCLUDE_PADDING)},
      {EncodeWireJsonPayload(R"({"v":1,"s":"S","g":"G"})")},
  };
}

std::vector<std::tuple<base::DictValue>> FromDictSeeds() {
  std::vector<std::tuple<base::DictValue>> seeds;
  seeds.emplace_back(CreateMinimalPayloadDict());
  seeds.emplace_back(base::test::ParseJsonDict(kFullWirePayload));
  return seeds;
}

std::vector<std::tuple<base::DictValue>> ConflictFromDictSeeds() {
  std::vector<std::tuple<base::DictValue>> seeds;
  seeds.emplace_back(
      ExperimentOverlayConflict(ExperimentOverlayConflict::Type::kChromeFlags,
                                kConflictingFlagName,
                                ExperimentOverlayConflict::kStateEnabled)
          .ToDict());
  seeds.emplace_back(
      ExperimentOverlayConflict(ExperimentOverlayConflict::Type::kSeedSameStudy,
                                kCompetingFeatureStudyName, "")
          .ToDict());
  return seeds;
}

void VerifyValidOverlayConfigInvariants(const ExperimentOverlayConfig& config) {
  EXPECT_EQ(ExperimentOverlayConfig::FromDict(config.ToDict()), config);
  EXPECT_EQ(config.GetAllReferencedFeatures().size(),
            config.enable_features.size() + config.disable_features.size());
}

void ConflictFromDictDoesNotCrash(const base::DictValue& dict) {
  std::optional<ExperimentOverlayConflict> conflict =
      ExperimentOverlayConflict::FromDict(dict);
  if (conflict.has_value()) {
    EXPECT_FALSE(conflict->conflicting_name.empty());
    EXPECT_EQ(ExperimentOverlayConflict::FromDict(conflict->ToDict()),
              *conflict);
  }
}

FUZZ_TEST(ExperimentOverlayFuzzTest, ConflictFromDictDoesNotCrash)
    .WithDomains(fuzztest::Arbitrary<base::DictValue>())
    .WithSeeds(ConflictFromDictSeeds);

void DecodePayloadDoesNotCrash(std::string_view encoded_payload) {
  std::optional<ExperimentOverlayConfig> config =
      DecodeExperimentOverlayPayload(encoded_payload);
  if (config.has_value()) {
    VerifyValidOverlayConfigInvariants(*config);
  }
}

FUZZ_TEST(ExperimentOverlayFuzzTest, DecodePayloadDoesNotCrash)
    .WithDomains(fuzztest::String())
    .WithSeeds(DecodePayloadSeeds);

void FromDictDoesNotCrash(const base::DictValue& dict) {
  std::optional<ExperimentOverlayConfig> config =
      ExperimentOverlayConfig::FromDict(dict);
  if (config.has_value()) {
    VerifyValidOverlayConfigInvariants(*config);
  }
}

FUZZ_TEST(ExperimentOverlayFuzzTest, FromDictDoesNotCrash)
    .WithDomains(fuzztest::Arbitrary<base::DictValue>())
    .WithSeeds(FromDictSeeds);

}  // namespace
}  // namespace variations
