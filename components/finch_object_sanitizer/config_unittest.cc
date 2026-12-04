// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/finch_object_sanitizer/config.h"

#include <limits>
#include <string>

#include "base/strings/string_number_conversions.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace finch_object_sanitizer {
namespace {

TEST(FinchObjectSanitizerConfigTest, EmptyStringIsMalformed) {
  EXPECT_FALSE(Config::Create("", "browser").has_value());
}

TEST(FinchObjectSanitizerConfigTest, EmptyJson) {
  auto config = Config::Create("{}", "browser");
  ASSERT_TRUE(config.has_value());
  EXPECT_TRUE(config->empty());
  EXPECT_EQ(config->size(), 0u);
  EXPECT_EQ(config->dropped_entries_count(), 0u);
}

TEST(FinchObjectSanitizerConfigTest, MalformedJson) {
  auto config = Config::Create("{ malformed json ", "browser");
  EXPECT_FALSE(config.has_value());
}

TEST(FinchObjectSanitizerConfigTest, RootNotDict) {
  auto config = Config::Create("[\"not\", \"a\", \"dict\"]", "browser");
  EXPECT_FALSE(config.has_value());
}

TEST(FinchObjectSanitizerConfigTest, StrictMitigationNames) {
  EXPECT_EQ(MitigationFromName("intended_leak"), Mitigation::kIntendedLeak);
  EXPECT_EQ(MitigationFromName("intended-leak"), std::nullopt);
  EXPECT_EQ(MitigationFromName("leak"), std::nullopt);
  EXPECT_EQ(MitigationFromName("retire"), std::nullopt);
  EXPECT_EQ(MitigationFromName("INTENDED_LEAK"), std::nullopt);
  EXPECT_EQ(MitigationFromName(""), std::nullopt);
}

TEST(FinchObjectSanitizerConfigTest, ProcessExactMatch) {
  const char json[] = R"({
    "browser": {"100": "intended_leak"},
    "renderer": {"200": "intended_leak"}
  })";

  auto browser_config = Config::Create(json, "browser");
  ASSERT_TRUE(browser_config.has_value());
  EXPECT_EQ(browser_config->size(), 1u);
  EXPECT_EQ(browser_config->FindMitigation(allocator_shim::AllocToken(100)),
            Mitigation::kIntendedLeak);
  EXPECT_EQ(browser_config->FindMitigation(allocator_shim::AllocToken(200)),
            std::nullopt);

  auto renderer_config = Config::Create(json, "renderer");
  ASSERT_TRUE(renderer_config.has_value());
  EXPECT_EQ(renderer_config->size(), 1u);
  EXPECT_EQ(renderer_config->FindMitigation(allocator_shim::AllocToken(200)),
            Mitigation::kIntendedLeak);
  EXPECT_EQ(renderer_config->FindMitigation(allocator_shim::AllocToken(100)),
            std::nullopt);

  auto gpu_config = Config::Create(json, "gpu-process");
  ASSERT_TRUE(gpu_config.has_value());
  EXPECT_TRUE(gpu_config->empty());
}

TEST(FinchObjectSanitizerConfigTest, GlobalAndProcessMatch) {
  const char json[] = R"({
    "*": {"1": "intended_leak"},
    "utility": {"3": "intended_leak"}
  })";

  auto utility_config = Config::Create(json, "utility");
  ASSERT_TRUE(utility_config.has_value());
  EXPECT_EQ(utility_config->size(), 2u);
  EXPECT_EQ(utility_config->FindMitigation(allocator_shim::AllocToken(1)),
            Mitigation::kIntendedLeak);
  EXPECT_EQ(utility_config->FindMitigation(allocator_shim::AllocToken(3)),
            Mitigation::kIntendedLeak);

  auto renderer_config = Config::Create(json, "renderer");
  ASSERT_TRUE(renderer_config.has_value());
  EXPECT_EQ(renderer_config->size(), 1u);
  EXPECT_EQ(renderer_config->FindMitigation(allocator_shim::AllocToken(1)),
            Mitigation::kIntendedLeak);
  EXPECT_EQ(renderer_config->FindMitigation(allocator_shim::AllocToken(3)),
            std::nullopt);

  // "all" is not treated as a global wildcard.
  const char all_json[] = R"({
    "all": {"10": "intended_leak"}
  })";
  auto all_config = Config::Create(all_json, "gpu-process");
  ASSERT_TRUE(all_config.has_value());
  EXPECT_TRUE(all_config->empty());
}

TEST(FinchObjectSanitizerConfigTest, SpecificityPrecedenceAndUnion) {
  // "*" specifies an invalid mitigation for token 20, but the more specific
  // "renderer" block defines token 20 as "intended_leak". Since "renderer"
  // takes precedence over "*", token 20 is successfully configured with
  // "intended_leak" and the shadowed entry in "*" is not counted as dropped.
  const char json[] = R"({
    "*": {"10": "intended_leak", "20": "invalid_mitigation"},
    "renderer": {"20": "intended_leak", "30": "intended_leak"}
  })";

  auto config = Config::Create(json, "renderer");
  ASSERT_TRUE(config.has_value());
  EXPECT_EQ(config->size(), 3u);
  EXPECT_EQ(config->dropped_entries_count(), 0u);
  EXPECT_EQ(config->FindMitigation(allocator_shim::AllocToken(10)),
            Mitigation::kIntendedLeak);
  EXPECT_EQ(config->FindMitigation(allocator_shim::AllocToken(20)),
            Mitigation::kIntendedLeak);
  EXPECT_EQ(config->FindMitigation(allocator_shim::AllocToken(30)),
            Mitigation::kIntendedLeak);
}

TEST(FinchObjectSanitizerConfigTest, DroppedInvalidEntries) {
  constexpr size_t kMaxToken = std::numeric_limits<size_t>::max();
  const std::string max_token_str = base::NumberToString(kMaxToken);
  const std::string json = R"({
    "browser": {
      "not_a_number": "intended_leak",
      "-1": "intended_leak",
      "+300": "intended_leak",
      "0300": "intended_leak",
      "0": "intended_leak",
      "100": "unknown_mitigation_foo",
      "101": "leak",
      "200": 12345,
      "300": "intended_leak",
      ")" + max_token_str + R"(": "intended_leak",
      "18446744073709551616": "intended_leak"
    }
  })";

  auto config = Config::Create(json, "browser");
  ASSERT_TRUE(config.has_value());
  EXPECT_EQ(config->size(), 2u);
  EXPECT_EQ(config->dropped_entries_count(), 9u);
  EXPECT_EQ(config->FindMitigation(allocator_shim::AllocToken(300)),
            Mitigation::kIntendedLeak);
  EXPECT_EQ(config->FindMitigation(allocator_shim::AllocToken(kMaxToken)),
            Mitigation::kIntendedLeak);
}

TEST(FinchObjectSanitizerConfigTest, UtilitySubtypeAndWildcardMatching) {
  const char json[] = R"({
    "*": {"1": "intended_leak", "2": "invalid_mitigation"},
    "utility*": {"2": "intended_leak", "3": "invalid_mitigation"},
    "utility": {"3": "intended_leak", "4": "invalid_mitigation"},
    "utility.*": {"4": "intended_leak", "5": "invalid_mitigation"},
    "utility.network*": {"5": "intended_leak", "6": "invalid_mitigation"},
    "utility.network.mojom.NetworkService": {"6": "intended_leak"}
  })";

  auto net_config =
      Config::Create(json, "utility.network.mojom.NetworkService");
  ASSERT_TRUE(net_config.has_value());
  EXPECT_EQ(net_config->size(), 6u);
  EXPECT_EQ(net_config->dropped_entries_count(), 0u);
  for (size_t token : {1u, 2u, 3u, 4u, 5u, 6u}) {
    EXPECT_EQ(net_config->FindMitigation(allocator_shim::AllocToken(token)),
              Mitigation::kIntendedLeak);
  }

  // "utility.*" matches "utility.audio..." (with prefix "utility.") but does
  // not match bare "utility".
  auto audio_config = Config::Create(json, "utility.audio.mojom.AudioService");
  ASSERT_TRUE(audio_config.has_value());
  EXPECT_EQ(audio_config->size(), 4u);
  for (size_t token : {1u, 2u, 3u, 4u}) {
    EXPECT_EQ(audio_config->FindMitigation(allocator_shim::AllocToken(token)),
              Mitigation::kIntendedLeak);
  }
  EXPECT_EQ(audio_config->FindMitigation(allocator_shim::AllocToken(5)),
            std::nullopt);
  EXPECT_EQ(audio_config->FindMitigation(allocator_shim::AllocToken(6)),
            std::nullopt);

  auto bare_utility = Config::Create(json, "utility");
  ASSERT_TRUE(bare_utility.has_value());
  EXPECT_EQ(bare_utility->size(), 3u);
  EXPECT_EQ(bare_utility->FindMitigation(allocator_shim::AllocToken(4)),
            std::nullopt);
}

TEST(FinchObjectSanitizerConfigTest,
     HigherPrecedenceInvalidFallsThroughToLowerPrecedence) {
  const char json[] = R"({
    "*": {"20": "intended_leak"},
    "renderer": {"20": "future_mitigation"}
  })";

  auto config = Config::Create(json, "renderer");
  ASSERT_TRUE(config.has_value());
  EXPECT_EQ(config->size(), 1u);
  EXPECT_EQ(config->dropped_entries_count(), 1u);
  EXPECT_EQ(config->FindMitigation(allocator_shim::AllocToken(20)),
            Mitigation::kIntendedLeak);
}

TEST(FinchObjectSanitizerConfigTest, MalformedWildcardsDoNotMatch) {
  const char json[] = R"({
    "ren*derer": {"1": "intended_leak"},
    "*renderer": {"2": "intended_leak"},
    "**": {"3": "intended_leak"},
    "renderer**": {"4": "intended_leak"}
  })";

  auto config = Config::Create(json, "renderer");
  ASSERT_TRUE(config.has_value());
  EXPECT_TRUE(config->empty());
  EXPECT_EQ(config->dropped_entries_count(), 4u);
}

TEST(FinchObjectSanitizerConfigTest, NonDictProcessBlocksCountedAsDropped) {
  const char json[] = R"({
    "browser": "not_a_dict",
    "renderer": ["also", "not", "a", "dict"],
    "*": {"42": "intended_leak"}
  })";

  auto config = Config::Create(json, "browser");
  ASSERT_TRUE(config.has_value());
  EXPECT_EQ(config->size(), 1u);
  EXPECT_EQ(config->dropped_entries_count(), 2u);
  EXPECT_EQ(config->FindMitigation(allocator_shim::AllocToken(42)),
            Mitigation::kIntendedLeak);
}

}  // namespace
}  // namespace finch_object_sanitizer
