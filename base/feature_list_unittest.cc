// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/feature_list.h"

#include <stddef.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <limits>
#include <memory>
#include <optional>
#include <ostream>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/feature_buildflags.h"
#include "base/feature_list_internal.h"
#include "base/feature_visitor.h"
#include "base/format_macros.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/function_ref.h"
#include "base/memory/read_only_shared_memory_region.h"
#include "base/metrics/field_trial.h"
#include "base/metrics/field_trial_param_associator.h"
#include "base/metrics/field_trial_params.h"
#include "base/metrics/metrics_hashes.h"
#include "base/metrics/persistent_memory_allocator.h"
#include "base/metrics/runtime_field_trial_overrides.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/test/bind.h"
#include "base/test/gtest_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_entropy_provider.h"
#include "base/test/scoped_feature_list.h"
#include "base/threading/simple_thread.h"
#include "base/types/pass_key.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

// A fake version of RuntimeMutableFeaturesHandlerBase, to generate PassKeys for
// testing purposes.  The real RuntimeMutableFeaturesHandlerBase class is not
// defined in `components/`. We're creating a surrogate of it here so that we
// can generate PassKeys for testing, without violating dependency layering.
namespace metrics {
class RuntimeMutableFeaturesHandlerBase {
 public:
  using PassKey = base::PassKey<RuntimeMutableFeaturesHandlerBase>;
  static PassKey CreatePassKeyForTesting() { return PassKey(); }
};
}  // namespace metrics

// Surrogate for `variations::ChildProcessFieldTrialSyncer` to generate PassKeys
// in `base_unittests` without violating layering.
namespace variations {
class ChildProcessFieldTrialSyncer {
 public:
  using PassKey = base::PassKey<ChildProcessFieldTrialSyncer>;
  static PassKey CreatePassKeyForTesting() { return PassKey(); }
};
}  // namespace variations

namespace base {

namespace {

using ::base::internal::RuntimeMutabilityResult;
using ::testing::ElementsAre;

#if defined(__clang__)
// Compile-time guard rejecting `mutable` subobjects so Feature descriptors stay
// in read-only memory (`.rdata` / RELRO / `__DATA_CONST`). C++ has no type
// trait for `mutable`, so we trigger a Clang section-type conflict against a
// pinned read-only section. Store runtime-mutable state behind `tagged_state`
// instead.
#if defined(_MSC_VER)
#pragma section(".rdata$feature_ro_check", read)
#define FEATURE_RO_CHECK_SECTION \
  __attribute__((section(".rdata$feature_ro_check")))
#elif defined(__ELF__)
#define FEATURE_RO_CHECK_SECTION \
  __attribute__((section(".data.rel.ro.cr_feature_ro_check")))
#elif defined(__APPLE__)
#define FEATURE_RO_CHECK_SECTION \
  __attribute__((section("__DATA_CONST,__const")))
#endif

#if defined(FEATURE_RO_CHECK_SECTION)
#if !defined(_MSC_VER)
// Clang infers `FEATURE_RO_CHECK_SECTION` as read-only from this first symbol,
// so any writable probe below fails with a section-type conflict. It holds a
// self-pointer to match `Feature`'s pointer fields (RELRO / `__DATA_CONST`).
[[maybe_unused]] FEATURE_RO_CHECK_SECTION constinit const void* const
    kFeatureReadOnlyAnchor = &kFeatureReadOnlyAnchor;
#endif
[[maybe_unused]] FEATURE_RO_CHECK_SECTION constinit const Feature
    kFeatureReadOnlyProbe{"", nullptr,
                          internal::FeatureMacroHandshake::kSecret};
[[maybe_unused]]
FEATURE_RO_CHECK_SECTION constinit const FeatureWithCountryRestriction
    kCountryFeatureReadOnlyProbe{"",
                                 nullptr,
                                 {},
                                 internal::FeatureMacroHandshake::kSecret};
#undef FEATURE_RO_CHECK_SECTION
#endif
#endif  // defined(__clang__)

constexpr char kFeatureOnByDefaultName[] = "OnByDefault";
BASE_FEATURE(kFeatureOnByDefault,
             kFeatureOnByDefaultName,
             FEATURE_ENABLED_BY_DEFAULT);

constexpr char kFeatureOffByDefaultName[] = "OffByDefault";
BASE_FEATURE(kFeatureOffByDefault,
             kFeatureOffByDefaultName,
             FEATURE_DISABLED_BY_DEFAULT);

// For testing the 2-argument BASE_FEATURE macro.
BASE_FEATURE(kFeature2ArgsOn, FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kFeature2ArgsOff, FEATURE_DISABLED_BY_DEFAULT);

// For testing the 4-argument BASE_FEATURE_PARAM macro.
BASE_FEATURE_PARAM(int, kParamShortFormInt, &kFeature2ArgsOn, 42);
// For testing the 5-argument BASE_FEATURE_PARAM macro (original form).
BASE_FEATURE_PARAM(bool,
                   kParamLongFormBool,
                   &kFeature2ArgsOn,
                   "CustomParamName",
                   true);

// For testing the 5-argument BASE_FEATURE_ENUM_PARAM macro.
enum class TestEnum { kFirst, kSecond };
constexpr FeatureParam<TestEnum>::Option kTestEnumOptions[] = {
    {TestEnum::kFirst, "first"},
    {TestEnum::kSecond, "second"}};
BASE_FEATURE_ENUM_PARAM(TestEnum,
                        kEnumParamShortForm,
                        &kFeature2ArgsOn,
                        TestEnum::kFirst,
                        &kTestEnumOptions);
// For testing the 6-argument BASE_FEATURE_ENUM_PARAM macro (original form).
BASE_FEATURE_ENUM_PARAM(TestEnum,
                        kEnumParamLongForm,
                        &kFeature2ArgsOn,
                        "CustomEnumParamName",
                        TestEnum::kSecond,
                        &kTestEnumOptions);

// Features for the HistogramLogging test.
BASE_FEATURE(kEarlyFeature, FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kLateFeature, FEATURE_DISABLED_BY_DEFAULT);

// Features for testing runtime mutable features.
BASE_RUNTIME_MUTABLE_FEATURE(kRuntimeMutableFeature3Args,
                             "RuntimeMutableFeature3ArgsCustomName",
                             FEATURE_ENABLED_BY_DEFAULT);

BASE_RUNTIME_MUTABLE_FEATURE(kRuntimeMutableFeature,
                             FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(int,
                   kRuntimeMutableFeatureParam,
                   &kRuntimeMutableFeature,
                   12345);

BASE_FEATURE_ENUM_PARAM(TestEnum,
                        kRuntimeMutableFeatureEnumParam,
                        &kRuntimeMutableFeature,
                        TestEnum::kFirst,
                        &kTestEnumOptions);

// For testing features with country restrictions.
BASE_FEATURE_WITH_COUNTRY_RESTRICTIONS(kCountryEnabledEuropeFeature,
                                       FEATURE_ENABLED_FOR_COUNTRIES,
                                       "de",
                                       "gb");
BASE_FEATURE_WITH_COUNTRY_RESTRICTIONS(kCountryDisabledNorthAmericaFeature,
                                       FEATURE_DISABLED_FOR_COUNTRIES,
                                       "us",
                                       "ca",
                                       "mx");
BASE_FEATURE_WITH_COUNTRY_RESTRICTIONS(kCountryEnabledAsiaFeature,
                                       FEATURE_ENABLED_FOR_COUNTRIES,
                                       "jp",
                                       "kr",
                                       "cn",
                                       "in");

constexpr std::string_view kRuntimeMutabilityResult =
    "Variations.RuntimeMutability.Result";

constexpr std::string_view kRuntimeMutabilityErrorFeatureName =
    "Variations.RuntimeMutability.Error.FeatureName";

template <FeatureState default_state>
const Feature& GetFeatureFromTemplate() {
  static BASE_FEATURE(kFeatureFromTemplate, default_state);
  return kFeatureFromTemplate;
}

std::string SortFeatureListString(const std::string& feature_list) {
  std::vector<std::string_view> features =
      FeatureList::SplitFeatureListString(feature_list);
  std::ranges::sort(features);
  return JoinString(features, ",");
}

}  // namespace

// A feature outside the anonymous namespace.
BASE_FEATURE(kFeatureOutsideAnonymousNamespace, FEATURE_DISABLED_BY_DEFAULT);

class FeatureListTest : public testing::Test {
 public:
  FeatureListTest() {
    // Provide an empty FeatureList to each test by default.
    scoped_feature_list_.InitWithFeatureList(std::make_unique<FeatureList>());
    FeatureList::ClearFeatureCachedValueForTesting(kRuntimeMutableFeature);
    FeatureList::ClearFeatureCachedValueForTesting(kRuntimeMutableFeature3Args);
  }
  FeatureListTest(const FeatureListTest&) = delete;
  FeatureListTest& operator=(const FeatureListTest&) = delete;
  ~FeatureListTest() override = default;

  HistogramTester histogram_tester;

  static base::PassKey<FeatureListTest> pass_key() { return {}; }

  // If any of these static asserts fail, that means the layout of the
  // `base::Feature` struct has been modified, and thus the Rust equivalent in
  // `base/feature.rs` (the `base::Feature` struct) must be updated to match.
  // LINT.IfChange(FeatureStruct)
  static_assert(sizeof(Feature) == 2 * sizeof(void*));
  static_assert(alignof(Feature) == alignof(void*));
  static_assert(offsetof(Feature, name) == 0);
  static_assert(offsetof(Feature, tagged_state) == sizeof(void*));
  // LINT.ThenChange(feature.rs:FeatureStruct)

  // Rust's `AtomicU32` in base/feature.rs relies on this layout, since C++
  // accesses it as an `internal::FeatureStateStorage`.
  static_assert(sizeof(internal::FeatureStateStorage) == sizeof(uint32_t));
  static_assert(alignof(internal::FeatureStateStorage) == alignof(uint32_t));

  Feature::FeatureStateCache GetFeatureStateForTesting(const Feature& feature) {
    return internal::GetFeatureStateCache(feature.tagged_state)
        .load(std::memory_order_relaxed);
  }

  // Only for comparing addresses. Use `GetFeatureStateForTesting()` to read the
  // state.
  const void* GetFeatureStateStorageForTesting(const Feature& feature) {
    return internal::GetFeatureStateWord(feature.tagged_state);
  }

 private:
  test::ScopedFeatureList scoped_feature_list_;
};

TEST_F(FeatureListTest, DefaultStates) {
  EXPECT_TRUE(FeatureList::IsEnabled(kFeatureOnByDefault));
  EXPECT_FALSE(FeatureList::IsEnabled(kFeatureOffByDefault));
  EXPECT_EQ(FEATURE_ENABLED_BY_DEFAULT, kFeatureOnByDefault.GetDefaultState());
  EXPECT_EQ(FEATURE_DISABLED_BY_DEFAULT,
            kFeatureOffByDefault.GetDefaultState());
}

TEST_F(FeatureListTest, DefaultStatesFromConstants) {
  constexpr FeatureState kDefaultState = FEATURE_ENABLED_BY_DEFAULT;
  static BASE_FEATURE(kFeatureFromConstant, kDefaultState);
  static BASE_RUNTIME_MUTABLE_FEATURE(kMutableFeatureFromConstant,
                                      kDefaultState);
  EXPECT_EQ(kDefaultState, kFeatureFromConstant.GetDefaultState());
  EXPECT_EQ(kDefaultState, kMutableFeatureFromConstant.GetDefaultState());

  constexpr FeatureState kCountryDefaultState = FEATURE_ENABLED_FOR_COUNTRIES;
  static BASE_FEATURE_WITH_COUNTRY_RESTRICTIONS(kCountryFeatureFromConstant,
                                                kCountryDefaultState, "de");
  EXPECT_EQ(kCountryDefaultState,
            kCountryFeatureFromConstant.GetDefaultState());
}

TEST_F(FeatureListTest, FeaturesHaveDistinctStateStorage) {
  // Features with the same default state and mutability have the same initial
  // state, but each must still get its own storage.
  EXPECT_NE(GetFeatureStateStorageForTesting(kFeatureOffByDefault),
            GetFeatureStateStorageForTesting(kFeature2ArgsOff));

  static BASE_FEATURE(kLocalFeatureA, FEATURE_DISABLED_BY_DEFAULT);
  static BASE_FEATURE(kLocalFeatureB, FEATURE_DISABLED_BY_DEFAULT);
  EXPECT_NE(GetFeatureStateStorageForTesting(kLocalFeatureA),
            GetFeatureStateStorageForTesting(kLocalFeatureB));
  EXPECT_NE(GetFeatureStateStorageForTesting(kLocalFeatureA),
            GetFeatureStateStorageForTesting(kFeatureOffByDefault));
}

TEST_F(FeatureListTest, FeatureStateIsZeroInitialized) {
  // The default state lives in the pointer to the state storage, so that the
  // storage of features that are not runtime mutable starts out as zero (and
  // can be placed in .bss).
  static BASE_FEATURE(kLocalFeatureOn, FEATURE_ENABLED_BY_DEFAULT);
  static BASE_FEATURE(kLocalFeatureOff, FEATURE_DISABLED_BY_DEFAULT);
  static BASE_FEATURE_WITH_COUNTRY_RESTRICTIONS(
      kLocalCountryFeature, FEATURE_DISABLED_FOR_COUNTRIES, "de");
  static BASE_RUNTIME_MUTABLE_FEATURE(kLocalMutableFeature,
                                      FEATURE_ENABLED_BY_DEFAULT);
  EXPECT_EQ(0u, GetFeatureStateForTesting(kLocalFeatureOn));
  EXPECT_EQ(0u, GetFeatureStateForTesting(kLocalFeatureOff));
  EXPECT_EQ(0u, GetFeatureStateForTesting(kLocalCountryFeature));
  EXPECT_EQ(
      static_cast<Feature::FeatureStateCache>(internal::kRuntimeMutabilityMask),
      GetFeatureStateForTesting(kLocalMutableFeature));

  EXPECT_EQ(FEATURE_ENABLED_BY_DEFAULT, kLocalFeatureOn.GetDefaultState());
  EXPECT_EQ(FEATURE_DISABLED_BY_DEFAULT, kLocalFeatureOff.GetDefaultState());
  EXPECT_EQ(FEATURE_DISABLED_FOR_COUNTRIES,
            kLocalCountryFeature.GetDefaultState());
  EXPECT_EQ(FEATURE_ENABLED_BY_DEFAULT, kLocalMutableFeature.GetDefaultState());

  // Masking off the tag must yield an aligned pointer to the storage.
  EXPECT_EQ(0u, reinterpret_cast<uintptr_t>(
                    GetFeatureStateStorageForTesting(kLocalCountryFeature)) %
                    alignof(uint32_t));
}

TEST_F(FeatureListTest, DefaultStatesFromTemplates) {
  EXPECT_EQ(
      FEATURE_ENABLED_BY_DEFAULT,
      GetFeatureFromTemplate<FEATURE_ENABLED_BY_DEFAULT>().GetDefaultState());
  EXPECT_EQ(
      FEATURE_DISABLED_BY_DEFAULT,
      GetFeatureFromTemplate<FEATURE_DISABLED_BY_DEFAULT>().GetDefaultState());
}

TEST_F(FeatureListTest, ClearCachedValuePreservesFeatureMetadata) {
  // The cache word also holds the runtime-mutability flag. Check that cache
  // resets leave it, and the default state, untouched.
  EXPECT_TRUE(FeatureList::IsEnabled(kFeatureOnByDefault));
  FeatureList::ClearFeatureCachedValueForTesting(kFeatureOnByDefault);
  EXPECT_EQ(FEATURE_ENABLED_BY_DEFAULT, kFeatureOnByDefault.GetDefaultState());
  EXPECT_FALSE(kFeatureOnByDefault.IsRuntimeMutable());

  FeatureList::ClearFeatureCachedValueForTesting(kCountryEnabledEuropeFeature);
  EXPECT_EQ(FEATURE_ENABLED_FOR_COUNTRIES,
            kCountryEnabledEuropeFeature.GetDefaultState());

  FeatureList::ClearFeatureCachedValueForTesting(kRuntimeMutableFeature);
  EXPECT_TRUE(kRuntimeMutableFeature.IsRuntimeMutable());
  EXPECT_EQ(FEATURE_ENABLED_BY_DEFAULT,
            kRuntimeMutableFeature.GetDefaultState());
}

TEST_F(FeatureListTest, CacheStoresResolvedAndExplicitState) {
  FeatureList::ClearFeatureCachedValueForTesting(kFeatureOnByDefault);
  EXPECT_TRUE(FeatureList::IsEnabled(kFeatureOnByDefault));
  Feature::FeatureStateCache cached_value =
      GetFeatureStateForTesting(kFeatureOnByDefault);
  EXPECT_TRUE(cached_value & internal::kCachedResolvedEnabledMask);
  EXPECT_FALSE(cached_value & internal::kCachedExplicitOverrideMask);
  EXPECT_FALSE(
      FeatureList::GetStateIfOverridden(kFeatureOnByDefault).has_value());

  FeatureList::ClearFeatureCachedValueForTesting(kFeatureOffByDefault);
  EXPECT_FALSE(FeatureList::IsEnabled(kFeatureOffByDefault));
  cached_value = GetFeatureStateForTesting(kFeatureOffByDefault);
  EXPECT_FALSE(cached_value & internal::kCachedResolvedEnabledMask);
  EXPECT_FALSE(cached_value & internal::kCachedExplicitOverrideMask);
  EXPECT_FALSE(
      FeatureList::GetStateIfOverridden(kFeatureOffByDefault).has_value());

  test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{kFeatureOffByDefault},
      /*disabled_features=*/{kFeatureOnByDefault});

  EXPECT_TRUE(FeatureList::IsEnabled(kFeatureOffByDefault));
  cached_value = GetFeatureStateForTesting(kFeatureOffByDefault);
  EXPECT_TRUE(cached_value & internal::kCachedResolvedEnabledMask);
  EXPECT_TRUE(cached_value & internal::kCachedExplicitOverrideMask);
  const auto off_by_default_state =
      FeatureList::GetStateIfOverridden(kFeatureOffByDefault);
  ASSERT_TRUE(off_by_default_state.has_value());
  EXPECT_TRUE(*off_by_default_state);
  EXPECT_EQ(FEATURE_DISABLED_BY_DEFAULT,
            kFeatureOffByDefault.GetDefaultState());

  EXPECT_FALSE(FeatureList::IsEnabled(kFeatureOnByDefault));
  cached_value = GetFeatureStateForTesting(kFeatureOnByDefault);
  EXPECT_FALSE(cached_value & internal::kCachedResolvedEnabledMask);
  EXPECT_TRUE(cached_value & internal::kCachedExplicitOverrideMask);
  const auto on_by_default_state =
      FeatureList::GetStateIfOverridden(kFeatureOnByDefault);
  ASSERT_TRUE(on_by_default_state.has_value());
  EXPECT_FALSE(*on_by_default_state);
  EXPECT_EQ(FEATURE_ENABLED_BY_DEFAULT, kFeatureOnByDefault.GetDefaultState());
}

TEST(FeatureListCachingContextTest, SkipsZeroOnWraparound) {
  constexpr uint16_t kMaxContext = std::numeric_limits<uint16_t>::max();
  uint16_t next_context = kMaxContext - 1;

  EXPECT_EQ(internal::NextCachingContext(next_context), kMaxContext - 1);
  EXPECT_EQ(internal::NextCachingContext(next_context), kMaxContext);
  EXPECT_EQ(internal::NextCachingContext(next_context), 1);
  EXPECT_EQ(internal::NextCachingContext(next_context), 2);
  EXPECT_EQ(next_context, 3);
}

// Testing the 2-argument BASE_FEATURE macro.
TEST_F(FeatureListTest, TwoArgMacro) {
  EXPECT_TRUE(FeatureList::IsEnabled(kFeature2ArgsOn));
  EXPECT_FALSE(FeatureList::IsEnabled(kFeature2ArgsOff));
  EXPECT_STREQ("Feature2ArgsOn", kFeature2ArgsOn.name);
  EXPECT_STREQ("Feature2ArgsOff", kFeature2ArgsOff.name);
}

TEST_F(FeatureListTest, CountryRestrictedFeatures) {
  EXPECT_EQ(FEATURE_ENABLED_FOR_COUNTRIES,
            kCountryEnabledEuropeFeature.GetDefaultState());
  EXPECT_THAT(kCountryEnabledEuropeFeature.countries, ElementsAre("de", "gb"));

  EXPECT_EQ(FEATURE_DISABLED_FOR_COUNTRIES,
            kCountryDisabledNorthAmericaFeature.GetDefaultState());
  EXPECT_THAT(kCountryDisabledNorthAmericaFeature.countries,
              ElementsAre("us", "ca", "mx"));

  EXPECT_EQ(FEATURE_ENABLED_FOR_COUNTRIES,
            kCountryEnabledAsiaFeature.GetDefaultState());
  EXPECT_THAT(kCountryEnabledAsiaFeature.countries,
              ElementsAre("jp", "kr", "cn", "in"));
}

struct CountryRestrictionTestCase {
  std::string_view country;
  bool expected_europe;         // kCountryEnabledEuropeFeature
  bool expected_north_america;  // kCountryDisabledNorthAmericaFeature
  bool expected_asia;           // kCountryEnabledAsiaFeature
};

class FeatureListCountryRestrictionTest
    : public FeatureListTest,
      public testing::WithParamInterface<CountryRestrictionTestCase> {};

TEST_P(FeatureListCountryRestrictionTest, Evaluation) {
  const CountryRestrictionTestCase& test_case = GetParam();

  auto feature_list = std::make_unique<FeatureList>();
  feature_list->SetVariationCountry(test_case.country);
  test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeatureList(std::move(feature_list));

  EXPECT_EQ(test_case.expected_europe,
            FeatureList::IsEnabled(kCountryEnabledEuropeFeature));
  EXPECT_EQ(test_case.expected_north_america,
            FeatureList::IsEnabled(kCountryDisabledNorthAmericaFeature));
  EXPECT_EQ(test_case.expected_asia,
            FeatureList::IsEnabled(kCountryEnabledAsiaFeature));
}

INSTANTIATE_TEST_SUITE_P(
    FeatureListCountryRestrictionTests,
    FeatureListCountryRestrictionTest,
    testing::Values(CountryRestrictionTestCase{"", false, true, false},
                    CountryRestrictionTestCase{"de", true, true, false},
                    CountryRestrictionTestCase{"DE", true, true, false},
                    CountryRestrictionTestCase{"gb", true, true, false},
                    CountryRestrictionTestCase{"us", false, false, false},
                    CountryRestrictionTestCase{"ca", false, false, false},
                    CountryRestrictionTestCase{"mx", false, false, false},
                    CountryRestrictionTestCase{"jp", false, true, true},
                    CountryRestrictionTestCase{"kr", false, true, true},
                    CountryRestrictionTestCase{"cn", false, true, true},
                    CountryRestrictionTestCase{"in", false, true, true},
                    CountryRestrictionTestCase{"fr", false, true, false}),
    [](const testing::TestParamInfo<CountryRestrictionTestCase>& info) {
      return info.param.country.empty() ? "EmptyCountry"
                                        : std::string(info.param.country);
    });

// Testing the 4-argument BASE_FEATURE_PARAM macro (auto-derived name).
TEST_F(FeatureListTest, FourArgFeatureParamMacro) {
  EXPECT_STREQ("ParamShortFormInt", kParamShortFormInt.name);
  EXPECT_EQ(42, kParamShortFormInt.default_value);
}

// Testing the 5-argument BASE_FEATURE_PARAM macro (explicit name).
TEST_F(FeatureListTest, FiveArgFeatureParamMacro) {
  EXPECT_STREQ("CustomParamName", kParamLongFormBool.name);
  EXPECT_EQ(true, kParamLongFormBool.default_value);
}

// Testing the 5-argument BASE_FEATURE_ENUM_PARAM macro (auto-derived name).
TEST_F(FeatureListTest, FiveArgFeatureEnumParamMacro) {
  EXPECT_STREQ("EnumParamShortForm", kEnumParamShortForm.name);
  EXPECT_EQ(TestEnum::kFirst, kEnumParamShortForm.default_value);
}

// Testing the 6-argument BASE_FEATURE_ENUM_PARAM macro (explicit name).
TEST_F(FeatureListTest, SixArgFeatureEnumParamMacro) {
  EXPECT_STREQ("CustomEnumParamName", kEnumParamLongForm.name);
  EXPECT_EQ(TestEnum::kSecond, kEnumParamLongForm.default_value);
}

TEST_F(FeatureListTest, OutsideAnonymousNamespace) {
  EXPECT_FALSE(FeatureList::IsEnabled(kFeatureOutsideAnonymousNamespace));
  EXPECT_STREQ("FeatureOutsideAnonymousNamespace",
               kFeatureOutsideAnonymousNamespace.name);
}

TEST_F(FeatureListTest, InitFromCommandLine) {
  struct TestCases {
    const char* enable_features;
    const char* disable_features;
    bool expected_feature_on_state;
    bool expected_feature_off_state;
  };
  auto test_cases = std::to_array<TestCases>({
      {"", "", true, false},
      {"OffByDefault", "", true, true},
      {"OffByDefault", "OnByDefault", false, true},
      {"OnByDefault,OffByDefault", "", true, true},
      {"", "OnByDefault,OffByDefault", false, false},
      // In the case an entry is both, disable takes precedence.
      {"OnByDefault", "OnByDefault,OffByDefault", false, false},
  });

  for (size_t i = 0; i < std::size(test_cases); ++i) {
    const auto& test_case = test_cases[i];
    SCOPED_TRACE(base::StringPrintf("Test[%" PRIuS "]: [%s] [%s]", i,
                                    test_case.enable_features,
                                    test_case.disable_features));

    auto feature_list = std::make_unique<FeatureList>();
    feature_list->InitFromCommandLine(test_case.enable_features,
                                      test_case.disable_features);
    test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitWithFeatureList(std::move(feature_list));

    EXPECT_EQ(test_case.expected_feature_on_state,
              FeatureList::IsEnabled(kFeatureOnByDefault))
        << i;
    EXPECT_EQ(test_case.expected_feature_off_state,
              FeatureList::IsEnabled(kFeatureOffByDefault))
        << i;

    // Reading the state of each feature again will pull it from their
    // respective caches instead of performing the full lookup, which should
    // yield the same result.
    EXPECT_EQ(test_case.expected_feature_on_state,
              FeatureList::IsEnabled(kFeatureOnByDefault))
        << i;
    EXPECT_EQ(test_case.expected_feature_off_state,
              FeatureList::IsEnabled(kFeatureOffByDefault))
        << i;
  }
}

TEST_F(FeatureListTest, InitFromCommandLineWithFeatureParams) {
  struct {
    const std::string enable_features;
    const std::string expected_field_trial_created;
    const std::map<std::string, std::string> expected_feature_params;
  } test_cases[] = {
      {"Feature:x/100/y/test", "StudyFeature", {{"x", "100"}, {"y", "test"}}},
      {"Feature<Trial1:x/200/y/123", "Trial1", {{"x", "200"}, {"y", "123"}}},
      {"Feature<Trial2.Group2:x/test/y/uma/z/ukm",
       "Trial2",
       {{"x", "test"}, {"y", "uma"}, {"z", "ukm"}}},
  };

  // Clear global state so that repeated runs of this test don't flake.
  // When https://crrev.com/c/3694674 is submitted, we should be able to remove
  // this.
  base::FieldTrialParamAssociator::GetInstance()->ClearAllParamsForTesting();

  static BASE_FEATURE(kFeature, FEATURE_DISABLED_BY_DEFAULT);
  for (const auto& test_case : test_cases) {
    SCOPED_TRACE(test_case.enable_features);

    auto feature_list = std::make_unique<FeatureList>();
    feature_list->InitFromCommandLine(test_case.enable_features, "");
    test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitWithFeatureList(std::move(feature_list));

    EXPECT_TRUE(FeatureList::IsEnabled(kFeature));
    EXPECT_TRUE(
        FieldTrialList::IsTrialActive(test_case.expected_field_trial_created));
    FieldTrial* trial =
        FieldTrialList::Find(test_case.expected_field_trial_created);
    ASSERT_TRUE(trial);
    EXPECT_EQ(FieldTrial::OverrideType::kCommandLine, trial->override_type());
    std::map<std::string, std::string> actual_params;
    EXPECT_TRUE(GetFieldTrialParamsByFeature(kFeature, &actual_params));
    EXPECT_EQ(test_case.expected_feature_params, actual_params);
  }
}

TEST_F(FeatureListTest, CheckFeatureIdentity) {
  // Tests that CheckFeatureIdentity() correctly detects when two different
  // structs with the same feature name are passed to it.

  test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatureList(std::make_unique<FeatureList>());
  FeatureList* feature_list = FeatureList::GetInstance();

  // Call it twice for each feature at the top of the file, since the first call
  // makes it remember the entry and the second call will verify it.
  EXPECT_TRUE(feature_list->CheckFeatureIdentity(kFeatureOnByDefault));
  EXPECT_TRUE(feature_list->CheckFeatureIdentity(kFeatureOnByDefault));
  EXPECT_TRUE(feature_list->CheckFeatureIdentity(kFeatureOffByDefault));
  EXPECT_TRUE(feature_list->CheckFeatureIdentity(kFeatureOffByDefault));

  // Now, call it with a distinct struct for |kFeatureOnByDefaultName|, which
  // should return false.
  static BASE_FEATURE(kFeatureOnByDefault2, kFeatureOnByDefaultName,
                      FEATURE_ENABLED_BY_DEFAULT);
  EXPECT_FALSE(feature_list->CheckFeatureIdentity(kFeatureOnByDefault2));
}

TEST_F(FeatureListTest, FieldTrialOverrides) {
  struct TestCases {
    FeatureList::OverrideState trial1_state;
    FeatureList::OverrideState trial2_state;
  };
  auto test_cases = std::to_array<TestCases>({
      {FeatureList::OVERRIDE_DISABLE_FEATURE,
       FeatureList::OVERRIDE_DISABLE_FEATURE},
      {FeatureList::OVERRIDE_DISABLE_FEATURE,
       FeatureList::OVERRIDE_ENABLE_FEATURE},
      {FeatureList::OVERRIDE_ENABLE_FEATURE,
       FeatureList::OVERRIDE_DISABLE_FEATURE},
      {FeatureList::OVERRIDE_ENABLE_FEATURE,
       FeatureList::OVERRIDE_ENABLE_FEATURE},
  });

  FieldTrial::ActiveGroup active_group;
  for (size_t i = 0; i < std::size(test_cases); ++i) {
    const auto& test_case = test_cases[i];
    SCOPED_TRACE(base::StringPrintf("Test[%" PRIuS "]", i));

    test::ScopedFeatureList outer_scope;
    outer_scope.InitWithEmptyFeatureAndFieldTrialLists();

    auto feature_list = std::make_unique<FeatureList>();

    FieldTrial* trial1 = FieldTrialList::CreateFieldTrial("TrialExample1", "A");
    FieldTrial* trial2 = FieldTrialList::CreateFieldTrial("TrialExample2", "B");
    feature_list->RegisterFieldTrialOverride(kFeatureOnByDefaultName,
                                             test_case.trial1_state, trial1);
    feature_list->RegisterFieldTrialOverride(kFeatureOffByDefaultName,
                                             test_case.trial2_state, trial2);
    test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitWithFeatureList(std::move(feature_list));

    // Initially, neither trial should be active.
    EXPECT_FALSE(FieldTrialList::IsTrialActive(trial1->trial_name()));
    EXPECT_FALSE(FieldTrialList::IsTrialActive(trial2->trial_name()));

    const bool expected_enabled_1 =
        (test_case.trial1_state == FeatureList::OVERRIDE_ENABLE_FEATURE);
    EXPECT_EQ(expected_enabled_1, FeatureList::IsEnabled(kFeatureOnByDefault));
    // The above should have activated |trial1|.
    EXPECT_TRUE(FieldTrialList::IsTrialActive(trial1->trial_name()));
    EXPECT_FALSE(FieldTrialList::IsTrialActive(trial2->trial_name()));

    const bool expected_enabled_2 =
        (test_case.trial2_state == FeatureList::OVERRIDE_ENABLE_FEATURE);
    EXPECT_EQ(expected_enabled_2, FeatureList::IsEnabled(kFeatureOffByDefault));
    // The above should have activated |trial2|.
    EXPECT_TRUE(FieldTrialList::IsTrialActive(trial1->trial_name()));
    EXPECT_TRUE(FieldTrialList::IsTrialActive(trial2->trial_name()));
  }
}

TEST_F(FeatureListTest, FieldTrialAssociateUseDefault) {
  auto feature_list = std::make_unique<FeatureList>();

  FieldTrial* trial1 = FieldTrialList::CreateFieldTrial("TrialExample1", "A");
  FieldTrial* trial2 = FieldTrialList::CreateFieldTrial("TrialExample2", "B");
  feature_list->RegisterFieldTrialOverride(
      kFeatureOnByDefaultName, FeatureList::OVERRIDE_USE_DEFAULT, trial1);
  feature_list->RegisterFieldTrialOverride(
      kFeatureOffByDefaultName, FeatureList::OVERRIDE_USE_DEFAULT, trial2);
  test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  // Initially, neither trial should be active.
  EXPECT_FALSE(FieldTrialList::IsTrialActive(trial1->trial_name()));
  EXPECT_FALSE(FieldTrialList::IsTrialActive(trial2->trial_name()));

  // Check the feature enabled state is its default.
  EXPECT_TRUE(FeatureList::IsEnabled(kFeatureOnByDefault));
  // The above should have activated |trial1|.
  EXPECT_TRUE(FieldTrialList::IsTrialActive(trial1->trial_name()));
  EXPECT_FALSE(FieldTrialList::IsTrialActive(trial2->trial_name()));

  // Check the feature enabled state is its default.
  EXPECT_FALSE(FeatureList::IsEnabled(kFeatureOffByDefault));
  // The above should have activated |trial2|.
  EXPECT_TRUE(FieldTrialList::IsTrialActive(trial1->trial_name()));
  EXPECT_TRUE(FieldTrialList::IsTrialActive(trial2->trial_name()));
}

TEST_F(FeatureListTest, CommandLineEnableTakesPrecedenceOverFieldTrial) {
  auto feature_list = std::make_unique<FeatureList>();

  // The feature is explicitly enabled on the command-line.
  feature_list->InitFromCommandLine(kFeatureOffByDefaultName, "");

  // But the FieldTrial would set the feature to disabled.
  FieldTrial* trial = FieldTrialList::CreateFieldTrial("TrialExample2", "A");
  feature_list->RegisterFieldTrialOverride(
      kFeatureOffByDefaultName, FeatureList::OVERRIDE_DISABLE_FEATURE, trial);
  test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  EXPECT_FALSE(FieldTrialList::IsTrialActive(trial->trial_name()));
  // Command-line should take precedence.
  EXPECT_TRUE(FeatureList::IsEnabled(kFeatureOffByDefault));
  // Since the feature is on due to the command-line, and not as a result of the
  // field trial, the field trial should not be activated (since the Associate*
  // API wasn't used.)
  EXPECT_FALSE(FieldTrialList::IsTrialActive(trial->trial_name()));
}

TEST_F(FeatureListTest, CommandLineDisableTakesPrecedenceOverFieldTrial) {
  auto feature_list = std::make_unique<FeatureList>();

  // The feature is explicitly disabled on the command-line.
  feature_list->InitFromCommandLine("", kFeatureOffByDefaultName);

  // But the FieldTrial would set the feature to enabled.
  FieldTrial* trial = FieldTrialList::CreateFieldTrial("TrialExample2", "A");
  feature_list->RegisterFieldTrialOverride(
      kFeatureOffByDefaultName, FeatureList::OVERRIDE_ENABLE_FEATURE, trial);
  test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  EXPECT_FALSE(FieldTrialList::IsTrialActive(trial->trial_name()));
  // Command-line should take precedence.
  EXPECT_FALSE(FeatureList::IsEnabled(kFeatureOffByDefault));
  // Since the feature is on due to the command-line, and not as a result of the
  // field trial, the field trial should not be activated (since the Associate*
  // API wasn't used.)
  EXPECT_FALSE(FieldTrialList::IsTrialActive(trial->trial_name()));
}

TEST_F(FeatureListTest, IsFeatureOverriddenFromFieldTrial) {
  auto feature_list = std::make_unique<FeatureList>();

  // No features are overridden from the field trails yet.
  EXPECT_FALSE(feature_list->IsFeatureOverridden(kFeatureOnByDefaultName));
  EXPECT_FALSE(feature_list->IsFeatureOverridden(kFeatureOffByDefaultName));

  // Now, register field trials to override `kFeatureOnByDefaultName` state and
  // keeping `kFeatureOffByDefault` as the default. Check that both are
  // considered overridden.
  feature_list->RegisterFieldTrialOverride(
      kFeatureOffByDefaultName, FeatureList::OVERRIDE_USE_DEFAULT,
      FieldTrialList::CreateFieldTrial("Trial1", "A"));
  feature_list->RegisterFieldTrialOverride(
      kFeatureOnByDefaultName, FeatureList::OVERRIDE_DISABLE_FEATURE,
      FieldTrialList::CreateFieldTrial("Trial2", "A"));
  EXPECT_TRUE(feature_list->IsFeatureOverridden(kFeatureOnByDefaultName));
  EXPECT_TRUE(feature_list->IsFeatureOverridden(kFeatureOffByDefaultName));

  test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));
  // Check the expected feature states for good measure.
  EXPECT_FALSE(FeatureList::IsEnabled(kFeatureOffByDefault));
  EXPECT_FALSE(FeatureList::IsEnabled(kFeatureOnByDefault));
}

TEST_F(FeatureListTest, IsFeatureOverriddenFromCommandLine) {
  auto feature_list = std::make_unique<FeatureList>();

  // No features are overridden from the command line yet
  EXPECT_FALSE(feature_list->IsFeatureOverridden(kFeatureOnByDefaultName));
  EXPECT_FALSE(feature_list->IsFeatureOverriddenFromCommandLine(
      kFeatureOnByDefaultName));
  EXPECT_FALSE(feature_list->IsFeatureOverridden(kFeatureOffByDefaultName));
  EXPECT_FALSE(feature_list->IsFeatureOverriddenFromCommandLine(
      kFeatureOffByDefaultName));
  EXPECT_FALSE(feature_list->IsFeatureOverriddenFromCommandLine(
      kFeatureOnByDefaultName, FeatureList::OVERRIDE_DISABLE_FEATURE));
  EXPECT_FALSE(feature_list->IsFeatureOverriddenFromCommandLine(
      kFeatureOnByDefaultName, FeatureList::OVERRIDE_ENABLE_FEATURE));
  EXPECT_FALSE(feature_list->IsFeatureOverriddenFromCommandLine(
      kFeatureOffByDefaultName, FeatureList::OVERRIDE_DISABLE_FEATURE));
  EXPECT_FALSE(feature_list->IsFeatureOverriddenFromCommandLine(
      kFeatureOffByDefaultName, FeatureList::OVERRIDE_ENABLE_FEATURE));

  // Now, enable |kFeatureOffByDefaultName| via the command-line.
  feature_list->InitFromCommandLine(kFeatureOffByDefaultName, "");

  // It should now be overridden for the enabled group.
  EXPECT_TRUE(feature_list->IsFeatureOverridden(kFeatureOffByDefaultName));
  EXPECT_TRUE(feature_list->IsFeatureOverriddenFromCommandLine(
      kFeatureOffByDefaultName));
  EXPECT_FALSE(feature_list->IsFeatureOverriddenFromCommandLine(
      kFeatureOffByDefaultName, FeatureList::OVERRIDE_DISABLE_FEATURE));
  EXPECT_TRUE(feature_list->IsFeatureOverriddenFromCommandLine(
      kFeatureOffByDefaultName, FeatureList::OVERRIDE_ENABLE_FEATURE));

  // Register a field trial to associate with the feature and ensure that the
  // results are still the same.
  feature_list->AssociateReportingFieldTrial(
      kFeatureOffByDefaultName, FeatureList::OVERRIDE_ENABLE_FEATURE,
      FieldTrialList::CreateFieldTrial("Trial1", "A"));
  EXPECT_TRUE(feature_list->IsFeatureOverridden(kFeatureOffByDefaultName));
  EXPECT_TRUE(feature_list->IsFeatureOverriddenFromCommandLine(
      kFeatureOffByDefaultName));
  EXPECT_FALSE(feature_list->IsFeatureOverriddenFromCommandLine(
      kFeatureOffByDefaultName, FeatureList::OVERRIDE_DISABLE_FEATURE));
  EXPECT_TRUE(feature_list->IsFeatureOverriddenFromCommandLine(
      kFeatureOffByDefaultName, FeatureList::OVERRIDE_ENABLE_FEATURE));

  // Now, register a field trial to override |kFeatureOnByDefaultName| state
  // and check that the function still returns false for that feature.
  feature_list->RegisterFieldTrialOverride(
      kFeatureOnByDefaultName, FeatureList::OVERRIDE_DISABLE_FEATURE,
      FieldTrialList::CreateFieldTrial("Trial2", "A"));
  EXPECT_TRUE(feature_list->IsFeatureOverridden(kFeatureOnByDefaultName));
  EXPECT_FALSE(feature_list->IsFeatureOverriddenFromCommandLine(
      kFeatureOnByDefaultName));
  EXPECT_FALSE(feature_list->IsFeatureOverriddenFromCommandLine(
      kFeatureOnByDefaultName, FeatureList::OVERRIDE_DISABLE_FEATURE));
  EXPECT_FALSE(feature_list->IsFeatureOverriddenFromCommandLine(
      kFeatureOnByDefaultName, FeatureList::OVERRIDE_ENABLE_FEATURE));
  test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  // Check the expected feature states for good measure.
  EXPECT_TRUE(FeatureList::IsEnabled(kFeatureOffByDefault));
  EXPECT_FALSE(FeatureList::IsEnabled(kFeatureOnByDefault));
}

TEST_F(FeatureListTest, AssociateReportingFieldTrial) {
  struct TestCases {
    const char* enable_features;
    const char* disable_features;
    bool expected_enable_trial_created;
    bool expected_disable_trial_created;
  };
  auto test_cases = std::to_array<TestCases>({
      // If no enable/disable flags are specified, no trials should be created.
      {"", "", false, false},
      // Enabling the feature should result in the enable trial created.
      {kFeatureOffByDefaultName, "", true, false},
      // Disabling the feature should result in the disable trial created.
      {"", kFeatureOffByDefaultName, false, true},
  });

  const char kTrialName[] = "ForcingTrial";
  const char kForcedOnGroupName[] = "ForcedOn";
  const char kForcedOffGroupName[] = "ForcedOff";

  for (size_t i = 0; i < std::size(test_cases); ++i) {
    const auto& test_case = test_cases[i];
    SCOPED_TRACE(base::StringPrintf("Test[%" PRIuS "]: [%s] [%s]", i,
                                    test_case.enable_features,
                                    test_case.disable_features));

    test::ScopedFeatureList outer_scope;
    outer_scope.InitWithEmptyFeatureAndFieldTrialLists();

    auto feature_list = std::make_unique<FeatureList>();
    feature_list->InitFromCommandLine(test_case.enable_features,
                                      test_case.disable_features);

    FieldTrial* enable_trial = nullptr;
    if (feature_list->IsFeatureOverriddenFromCommandLine(
            kFeatureOffByDefaultName, FeatureList::OVERRIDE_ENABLE_FEATURE)) {
      enable_trial = base::FieldTrialList::CreateFieldTrial(kTrialName,
                                                            kForcedOnGroupName);
      feature_list->AssociateReportingFieldTrial(
          kFeatureOffByDefaultName, FeatureList::OVERRIDE_ENABLE_FEATURE,
          enable_trial);
    }
    FieldTrial* disable_trial = nullptr;
    if (feature_list->IsFeatureOverriddenFromCommandLine(
            kFeatureOffByDefaultName, FeatureList::OVERRIDE_DISABLE_FEATURE)) {
      disable_trial = base::FieldTrialList::CreateFieldTrial(
          kTrialName, kForcedOffGroupName);
      feature_list->AssociateReportingFieldTrial(
          kFeatureOffByDefaultName, FeatureList::OVERRIDE_DISABLE_FEATURE,
          disable_trial);
    }
    EXPECT_EQ(test_case.expected_enable_trial_created, enable_trial != nullptr);
    EXPECT_EQ(test_case.expected_disable_trial_created,
              disable_trial != nullptr);
    test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitWithFeatureList(std::move(feature_list));

    EXPECT_FALSE(FieldTrialList::IsTrialActive(kTrialName));
    if (disable_trial) {
      EXPECT_FALSE(FeatureList::IsEnabled(kFeatureOffByDefault));
      EXPECT_TRUE(FieldTrialList::IsTrialActive(kTrialName));
      EXPECT_EQ(kForcedOffGroupName, disable_trial->group_name());
    } else if (enable_trial) {
      EXPECT_TRUE(FeatureList::IsEnabled(kFeatureOffByDefault));
      EXPECT_TRUE(FieldTrialList::IsTrialActive(kTrialName));
      EXPECT_EQ(kForcedOnGroupName, enable_trial->group_name());
    }
  }
}

TEST_F(FeatureListTest, RegisterExtraFeatureOverrides_ReplaceUseDefault) {
  auto feature_list = std::make_unique<FeatureList>();

  FieldTrial* trial1 = FieldTrialList::CreateFieldTrial("Trial1", "Group");
  feature_list->RegisterFieldTrialOverride(
      kFeatureOnByDefaultName, FeatureList::OVERRIDE_USE_DEFAULT, trial1);

  FieldTrial* trial2 = FieldTrialList::CreateFieldTrial("Trial2", "Group");
  feature_list->RegisterFieldTrialOverride(
      kFeatureOffByDefaultName, FeatureList::OVERRIDE_USE_DEFAULT, trial2);

  std::vector<FeatureList::FeatureOverrideInfo> overrides;
  overrides.emplace_back(std::cref(kFeatureOnByDefault),
                         FeatureList::OverrideState::OVERRIDE_DISABLE_FEATURE);
  overrides.emplace_back(std::cref(kFeatureOffByDefault),
                         FeatureList::OverrideState::OVERRIDE_ENABLE_FEATURE);
  feature_list->RegisterExtraFeatureOverrides(
      std::move(overrides), /*replace_use_default_overrides=*/true);
  test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  // OVERRIDE_USE_DEFAULT entries should be overridden by AwFeatureOverrides.
  // Before querying the feature, the trials shouldn't be active, but should
  // be activated after querying.

  EXPECT_FALSE(base::FieldTrialList::IsTrialActive("Trial1"));
  EXPECT_FALSE(FeatureList::IsEnabled(kFeatureOnByDefault));
  EXPECT_TRUE(base::FieldTrialList::IsTrialActive("Trial1"));

  EXPECT_FALSE(base::FieldTrialList::IsTrialActive("Trial2"));
  EXPECT_TRUE(FeatureList::IsEnabled(kFeatureOffByDefault));
  EXPECT_TRUE(base::FieldTrialList::IsTrialActive("Trial2"));
}

TEST_F(FeatureListTest, RegisterExtraFeatureOverrides) {
  auto feature_list = std::make_unique<FeatureList>();
  std::vector<FeatureList::FeatureOverrideInfo> overrides;
  overrides.emplace_back(std::cref(kFeatureOnByDefault),
                         FeatureList::OverrideState::OVERRIDE_DISABLE_FEATURE);
  overrides.emplace_back(std::cref(kFeatureOffByDefault),
                         FeatureList::OverrideState::OVERRIDE_ENABLE_FEATURE);
  feature_list->RegisterExtraFeatureOverrides(std::move(overrides));
  test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  EXPECT_FALSE(FeatureList::IsEnabled(kFeatureOnByDefault));
  EXPECT_TRUE(FeatureList::IsEnabled(kFeatureOffByDefault));
}

TEST_F(FeatureListTest, InitFromCommandLineThenRegisterExtraOverrides) {
  auto feature_list = std::make_unique<FeatureList>();
  feature_list->InitFromCommandLine(kFeatureOnByDefaultName,
                                    kFeatureOffByDefaultName);
  std::vector<FeatureList::FeatureOverrideInfo> overrides;
  overrides.emplace_back(std::cref(kFeatureOnByDefault),
                         FeatureList::OverrideState::OVERRIDE_DISABLE_FEATURE);
  overrides.emplace_back(std::cref(kFeatureOffByDefault),
                         FeatureList::OverrideState::OVERRIDE_ENABLE_FEATURE);
  feature_list->RegisterExtraFeatureOverrides(std::move(overrides));
  test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  // The InitFromCommandLine supersedes the RegisterExtraFeatureOverrides
  // because it was called first.
  EXPECT_TRUE(FeatureList::IsEnabled(kFeatureOnByDefault));
  EXPECT_FALSE(FeatureList::IsEnabled(kFeatureOffByDefault));

  std::string enable_features;
  std::string disable_features;
  FeatureList::GetInstance()->GetFeatureOverrides(&enable_features,
                                                  &disable_features);
  EXPECT_EQ(kFeatureOnByDefaultName, SortFeatureListString(enable_features));
  EXPECT_EQ(kFeatureOffByDefaultName, SortFeatureListString(disable_features));
}

TEST_F(FeatureListTest, GetFeatureOverrides) {
  auto feature_list = std::make_unique<FeatureList>();
  feature_list->InitFromCommandLine("A,X", "D");

  static BASE_FEATURE(feature_b, "B", FEATURE_ENABLED_BY_DEFAULT);
  static BASE_FEATURE(feature_c, "C", FEATURE_DISABLED_BY_DEFAULT);
  std::vector<FeatureList::FeatureOverrideInfo> overrides;
  overrides.emplace_back(std::cref(feature_b),
                         FeatureList::OverrideState::OVERRIDE_DISABLE_FEATURE);
  overrides.emplace_back(std::cref(feature_c),
                         FeatureList::OverrideState::OVERRIDE_ENABLE_FEATURE);
  feature_list->RegisterExtraFeatureOverrides(std::move(overrides));

  FieldTrial* trial = FieldTrialList::CreateFieldTrial("Trial", "Group");
  feature_list->RegisterFieldTrialOverride(
      kFeatureOffByDefaultName, FeatureList::OVERRIDE_ENABLE_FEATURE, trial);

  test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  std::string enable_features;
  std::string disable_features;
  FeatureList::GetInstance()->GetFeatureOverrides(&enable_features,
                                                  &disable_features);
  EXPECT_EQ("A,C,OffByDefault<Trial,X", SortFeatureListString(enable_features));
  EXPECT_EQ("B,D", SortFeatureListString(disable_features));

  FeatureList::GetInstance()->GetCommandLineFeatureOverrides(&enable_features,
                                                             &disable_features);
  EXPECT_EQ("A,C,X", SortFeatureListString(enable_features));
  EXPECT_EQ("B,D", SortFeatureListString(disable_features));
}

TEST_F(FeatureListTest, GetFeatureOverrides_UseDefault) {
  auto feature_list = std::make_unique<FeatureList>();
  feature_list->InitFromCommandLine("A,X", "D");

  FieldTrial* trial = FieldTrialList::CreateFieldTrial("Trial", "Group");
  feature_list->RegisterFieldTrialOverride(
      kFeatureOffByDefaultName, FeatureList::OVERRIDE_USE_DEFAULT, trial);

  test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  std::string enable_features;
  std::string disable_features;
  FeatureList::GetInstance()->GetFeatureOverrides(&enable_features,
                                                  &disable_features);
  EXPECT_EQ("*OffByDefault<Trial,A,X", SortFeatureListString(enable_features));
  EXPECT_EQ("D", SortFeatureListString(disable_features));
}

TEST_F(FeatureListTest, GetFieldTrial) {
  FieldTrial* trial = FieldTrialList::CreateFieldTrial("Trial", "Group");
  auto feature_list = std::make_unique<FeatureList>();
  feature_list->RegisterFieldTrialOverride(
      kFeatureOnByDefaultName, FeatureList::OVERRIDE_USE_DEFAULT, trial);
  test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  EXPECT_EQ(trial, FeatureList::GetFieldTrial(kFeatureOnByDefault));
  EXPECT_EQ(nullptr, FeatureList::GetFieldTrial(kFeatureOffByDefault));
}

TEST_F(FeatureListTest, InitFromCommandLine_WithFieldTrials) {
  FieldTrialList::CreateFieldTrial("Trial", "Group");
  auto feature_list = std::make_unique<FeatureList>();
  feature_list->InitFromCommandLine("A,OffByDefault<Trial,X", "D");
  test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  EXPECT_FALSE(FieldTrialList::IsTrialActive("Trial"));
  EXPECT_TRUE(FeatureList::IsEnabled(kFeatureOffByDefault));
  EXPECT_TRUE(FieldTrialList::IsTrialActive("Trial"));
}

TEST_F(FeatureListTest, InitFromCommandLine_UseDefault) {
  FieldTrialList::CreateFieldTrial("T1", "Group");
  FieldTrialList::CreateFieldTrial("T2", "Group");
  auto feature_list = std::make_unique<FeatureList>();
  feature_list->InitFromCommandLine("A,*OffByDefault<T1,*OnByDefault<T2,X",
                                    "D");
  test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  EXPECT_FALSE(FieldTrialList::IsTrialActive("T1"));
  EXPECT_FALSE(FeatureList::IsEnabled(kFeatureOffByDefault));
  EXPECT_TRUE(FieldTrialList::IsTrialActive("T1"));

  EXPECT_FALSE(FieldTrialList::IsTrialActive("T2"));
  EXPECT_TRUE(FeatureList::IsEnabled(kFeatureOnByDefault));
  EXPECT_TRUE(FieldTrialList::IsTrialActive("T2"));
}

TEST_F(FeatureListTest, InitInstance) {
  auto feature_list = std::make_unique<base::FeatureList>();
  test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  EXPECT_TRUE(FeatureList::IsEnabled(kFeatureOnByDefault));
  EXPECT_FALSE(FeatureList::IsEnabled(kFeatureOffByDefault));

  // Initialize from command line if we haven't yet.
  FeatureList::InitInstance("", kFeatureOnByDefaultName);
  EXPECT_FALSE(FeatureList::IsEnabled(kFeatureOnByDefault));
  EXPECT_FALSE(FeatureList::IsEnabled(kFeatureOffByDefault));

  // Do not initialize from commandline if we have already.
  FeatureList::InitInstance(kFeatureOffByDefaultName, "");
  EXPECT_FALSE(FeatureList::IsEnabled(kFeatureOnByDefault));
  EXPECT_FALSE(FeatureList::IsEnabled(kFeatureOffByDefault));
}

TEST_F(FeatureListTest, UninitializedInstance_IsEnabledReturnsFalse) {
  std::unique_ptr<FeatureList> original_feature_list =
      FeatureList::ClearInstanceForTesting();

  // This test case simulates the calling pattern found in code which does not
  // explicitly initialize the features list.
  // All IsEnabled() calls should return the default value in this scenario.
  EXPECT_EQ(nullptr, FeatureList::GetInstance());
  EXPECT_TRUE(FeatureList::IsEnabled(kFeatureOnByDefault));
  EXPECT_EQ(nullptr, FeatureList::GetInstance());
  EXPECT_FALSE(FeatureList::IsEnabled(kFeatureOffByDefault));

  if (original_feature_list) {
    FeatureList::RestoreInstanceForTesting(std::move(original_feature_list));
  }
}

TEST_F(FeatureListTest, StoreAndRetrieveFeaturesFromSharedMemory) {
  auto feature_list = std::make_unique<base::FeatureList>();

  // Create some overrides.
  feature_list->RegisterOverride(kFeatureOffByDefaultName,
                                 FeatureList::OVERRIDE_ENABLE_FEATURE, nullptr);
  feature_list->RegisterOverride(
      kFeatureOnByDefaultName, FeatureList::OVERRIDE_DISABLE_FEATURE, nullptr);
  feature_list->FinalizeInitialization();

  // Create an allocator and store the overrides.
  base::MappedReadOnlyRegion shm =
      base::ReadOnlySharedMemoryRegion::Create(4 << 10);
  WritableSharedPersistentMemoryAllocator allocator(std::move(shm.mapping), 1,
                                                    "");
  feature_list->AddFeaturesToAllocator(&allocator);

  auto feature_list2 = std::make_unique<base::FeatureList>();

  // Check that the new feature list is empty.
  EXPECT_FALSE(feature_list2->IsFeatureOverriddenFromCommandLine(
      kFeatureOffByDefaultName, FeatureList::OVERRIDE_ENABLE_FEATURE));
  EXPECT_FALSE(feature_list2->IsFeatureOverriddenFromCommandLine(
      kFeatureOnByDefaultName, FeatureList::OVERRIDE_DISABLE_FEATURE));

  feature_list2->InitFromSharedMemory(&allocator);
  // Check that the new feature list now has 2 overrides.
  EXPECT_TRUE(feature_list2->IsFeatureOverriddenFromCommandLine(
      kFeatureOffByDefaultName, FeatureList::OVERRIDE_ENABLE_FEATURE));
  EXPECT_TRUE(feature_list2->IsFeatureOverriddenFromCommandLine(
      kFeatureOnByDefaultName, FeatureList::OVERRIDE_DISABLE_FEATURE));
}

TEST_F(FeatureListTest, StoreAndRetrieveAssociatedFeaturesFromSharedMemory) {
  auto feature_list = std::make_unique<base::FeatureList>();

  // Create some overrides.
  FieldTrial* trial1 = FieldTrialList::CreateFieldTrial("TrialExample1", "A");
  FieldTrial* trial2 = FieldTrialList::CreateFieldTrial("TrialExample2", "B");
  feature_list->RegisterFieldTrialOverride(
      kFeatureOnByDefaultName, FeatureList::OVERRIDE_USE_DEFAULT, trial1);
  feature_list->RegisterFieldTrialOverride(
      kFeatureOffByDefaultName, FeatureList::OVERRIDE_USE_DEFAULT, trial2);
  feature_list->FinalizeInitialization();

  // Create an allocator and store the overrides.
  base::MappedReadOnlyRegion shm =
      base::ReadOnlySharedMemoryRegion::Create(4 << 10);
  WritableSharedPersistentMemoryAllocator allocator(std::move(shm.mapping), 1,
                                                    "");
  feature_list->AddFeaturesToAllocator(&allocator);

  auto feature_list2 = std::make_unique<base::FeatureList>();
  feature_list2->InitFromSharedMemory(&allocator);
  feature_list2->FinalizeInitialization();

  // Check that the field trials are still associated.
  FieldTrial* associated_trial1 =
      feature_list2->GetAssociatedFieldTrial(kFeatureOnByDefault);
  FieldTrial* associated_trial2 =
      feature_list2->GetAssociatedFieldTrial(kFeatureOffByDefault);
  EXPECT_EQ(associated_trial1, trial1);
  EXPECT_EQ(associated_trial2, trial2);
}

TEST_F(FeatureListTest, StoreAndRetrieveVariationCountryFromSharedMemory) {
  auto round_trip = [](FeatureList& source) {
    source.FinalizeInitialization();
    base::MappedReadOnlyRegion shm =
        base::ReadOnlySharedMemoryRegion::Create(4 << 10);
    WritableSharedPersistentMemoryAllocator allocator(std::move(shm.mapping), 1,
                                                      "");
    source.AddFeaturesToAllocator(&allocator);

    auto restored = std::make_unique<base::FeatureList>();
    restored->InitFromSharedMemory(&allocator);
    restored->FinalizeInitialization();
    return restored;
  };

  auto check_country = [&](std::string_view country,
                           bool expected_north_america_disabled_feature,
                           bool expected_europe_enabled_feature) {
    SCOPED_TRACE(country.empty() ? "empty" : std::string(country));
    auto source = std::make_unique<base::FeatureList>();
    if (!country.empty()) {
      source->SetVariationCountry(country);
    }
    auto restored = round_trip(*source);
    EXPECT_EQ(source->IsFeatureEnabled(kCountryDisabledNorthAmericaFeature),
              restored->IsFeatureEnabled(kCountryDisabledNorthAmericaFeature));
    EXPECT_EQ(source->IsFeatureEnabled(kCountryEnabledEuropeFeature),
              restored->IsFeatureEnabled(kCountryEnabledEuropeFeature));
    EXPECT_EQ(expected_north_america_disabled_feature,
              restored->IsFeatureEnabled(kCountryDisabledNorthAmericaFeature));
    EXPECT_EQ(expected_europe_enabled_feature,
              restored->IsFeatureEnabled(kCountryEnabledEuropeFeature));
  };

  // Country codes (including uppercase normalization) and empty country
  // round-trip cleanly even with zero overrides.
  check_country("us", /*expected_north_america_disabled_feature=*/false,
                /*expected_europe_enabled_feature=*/false);
  check_country("DE", /*expected_north_america_disabled_feature=*/true,
                /*expected_europe_enabled_feature=*/true);
  check_country("", /*expected_north_america_disabled_feature=*/true,
                /*expected_europe_enabled_feature=*/false);

  // Explicit overrides and `OVERRIDE_USE_DEFAULT` field trials interact
  // properly with the restored variation country.
  {
    SCOPED_TRACE("overrides_us");
    test::ScopedFeatureList scoped_lists;
    scoped_lists.InitWithEmptyFeatureAndFieldTrialLists();

    FieldTrial* trial_us =
        FieldTrialList::CreateFieldTrial("CountryTrialUS", "GroupA");
    auto source = std::make_unique<base::FeatureList>();
    source->SetVariationCountry("us");
    source->RegisterOverride(kCountryEnabledEuropeFeature.name,
                             FeatureList::OVERRIDE_ENABLE_FEATURE, nullptr);
    source->RegisterFieldTrialOverride(kCountryDisabledNorthAmericaFeature.name,
                                       FeatureList::OVERRIDE_USE_DEFAULT,
                                       trial_us);

    auto restored = round_trip(*source);
    EXPECT_TRUE(restored->IsFeatureEnabled(kCountryEnabledEuropeFeature));
    EXPECT_FALSE(
        restored->IsFeatureEnabled(kCountryDisabledNorthAmericaFeature));
    EXPECT_EQ(trial_us, restored->GetAssociatedFieldTrial(
                            kCountryDisabledNorthAmericaFeature));
  }

  {
    SCOPED_TRACE("overrides_de");
    test::ScopedFeatureList scoped_lists;
    scoped_lists.InitWithEmptyFeatureAndFieldTrialLists();

    FieldTrial* trial_de =
        FieldTrialList::CreateFieldTrial("CountryTrialDE", "GroupA");
    auto source = std::make_unique<base::FeatureList>();
    source->SetVariationCountry("de");
    source->RegisterOverride(kCountryDisabledNorthAmericaFeature.name,
                             FeatureList::OVERRIDE_DISABLE_FEATURE, nullptr);
    source->RegisterFieldTrialOverride(kCountryEnabledEuropeFeature.name,
                                       FeatureList::OVERRIDE_USE_DEFAULT,
                                       trial_de);

    auto restored = round_trip(*source);
    EXPECT_FALSE(
        restored->IsFeatureEnabled(kCountryDisabledNorthAmericaFeature));
    EXPECT_TRUE(restored->IsFeatureEnabled(kCountryEnabledEuropeFeature));
    EXPECT_EQ(trial_de,
              restored->GetAssociatedFieldTrial(kCountryEnabledEuropeFeature));
  }

  // Oversized country string (> `kMaxCountryLength`) is skipped without
  // truncation and evaluates identically to parent while overrides propagate.
  {
    SCOPED_TRACE("oversized");
    auto source = std::make_unique<base::FeatureList>();
    source->SetVariationCountry("oversized_country");
    source->RegisterOverride(kCountryEnabledAsiaFeature.name,
                             FeatureList::OVERRIDE_ENABLE_FEATURE, nullptr);

    auto restored = round_trip(*source);
    EXPECT_TRUE(
        restored->IsFeatureEnabled(kCountryDisabledNorthAmericaFeature));
    EXPECT_FALSE(restored->IsFeatureEnabled(kCountryEnabledEuropeFeature));
    EXPECT_TRUE(restored->IsFeatureEnabled(kCountryEnabledAsiaFeature));
  }
}

#if defined(GTEST_HAS_DEATH_TEST)
TEST_F(FeatureListTest,
       InitFromSharedMemory_DuplicateVariationCountry_DeathTest) {
  test::ScopedFeatureList scoped_feature_list;
  {
    auto source = std::make_unique<base::FeatureList>();
    source->SetVariationCountry("us");
    scoped_feature_list.InitWithFeatureList(std::move(source));
  }

  base::MappedReadOnlyRegion shm =
      base::ReadOnlySharedMemoryRegion::Create(4 << 10);
  WritableSharedPersistentMemoryAllocator allocator(std::move(shm.mapping), 1,
                                                    "");
  FeatureList::GetInstance()->AddFeaturesToAllocator(&allocator);
  FeatureList::GetInstance()->AddFeaturesToAllocator(&allocator);

  EXPECT_DEATH_IF_SUPPORTED(
      {
        FeatureList restored;
        restored.InitFromSharedMemory(&allocator);
      },
      "");
}
#endif  // defined(GTEST_HAS_DEATH_TEST)

TEST_F(FeatureListTest, SetEarlyAccessInstance_AllowList) {
  test::ScopedFeatureList clear_feature_list;
  clear_feature_list.InitWithNullFeatureAndFieldTrialLists();

  auto early_access_feature_list = std::make_unique<FeatureList>();
  early_access_feature_list->InitFromCommandLine("OffByDefault", "OnByDefault");
  FeatureList::SetEarlyAccessInstance(std::move(early_access_feature_list),
                                      {"DcheckIsFatal", "OnByDefault"});
  EXPECT_FALSE(FeatureList::IsEnabled(kFeatureOnByDefault));
  EXPECT_FALSE(FeatureList::IsEnabled(kFeatureOffByDefault));
  EXPECT_EQ(&kFeatureOffByDefault,
            FeatureList::GetEarlyAccessedFeatureForTesting());
  FeatureList::ResetEarlyFeatureAccessTrackerForTesting();
}

TEST_F(FeatureListTest, SetEarlyAccessInstance_ReplaceByRealList) {
  test::ScopedFeatureList clear_feature_list;
  clear_feature_list.InitWithNullFeatureAndFieldTrialLists();

  auto early_access_feature_list = std::make_unique<FeatureList>();
  early_access_feature_list->InitFromCommandLine("OffByDefault", "OnByDefault");
  FeatureList::SetEarlyAccessInstance(
      std::move(early_access_feature_list),
      {"DcheckIsFatal", "OffByDefault", "OnByDefault"});
  EXPECT_FALSE(FeatureList::IsEnabled(kFeatureOnByDefault));
  EXPECT_TRUE(FeatureList::IsEnabled(kFeatureOffByDefault));

  auto feature_list = std::make_unique<FeatureList>();
  feature_list->InitFromCommandLine("", "");
  FeatureList::SetInstance(std::move(feature_list));
  EXPECT_TRUE(FeatureList::IsEnabled(kFeatureOnByDefault));
  EXPECT_FALSE(FeatureList::IsEnabled(kFeatureOffByDefault));
}

TEST_F(FeatureListTest, ParseFeatureString_WithIllegalFeatures) {
  // Normal feature format: Feature<Trial.Group:param=value.
  // Leading or trailing separators ('<', '.', ':') make the string invalid.
  const std::string enable_features = ":Feature,.Feature";
  for (const auto& enable_feature :
       FeatureList::SplitFeatureListString(enable_features)) {
    std::string feature_name;
    std::string study;
    std::string group;
    std::string feature_params;
    FeatureList::ParseEnableFeatureString(enable_feature, &feature_name, &study,
                                          &group, &feature_params);
  }
}

#if defined(GTEST_HAS_DEATH_TEST)
using FeatureListDeathTest = FeatureListTest;
#endif

#if BUILDFLAG(ENABLE_BANNED_BASE_FEATURE_PREFIX) && \
    defined(GTEST_HAS_DEATH_TEST)
TEST_F(FeatureListDeathTest, DiesWithBadFeatureName) {
  // TODO(dcheng): Add a nocompile version of this test. In general, people
  // should not be constructing features at runtime anyway but just in case...
  internal::FeatureStateStorage state{
      internal::MakeFeatureStateCacheInitialValue(
          /*is_runtime_mutable=*/false)};
  EXPECT_DEATH(
      Feature(
          StrCat({BUILDFLAG(BANNED_BASE_FEATURE_PREFIX), "MyFeature"}).c_str(),
          internal::TagFeatureStateStorage<FEATURE_DISABLED_BY_DEFAULT>(state),
          internal::FeatureMacroHandshake::kSecret),
      StrCat({"Invalid feature name ", BUILDFLAG(BANNED_BASE_FEATURE_PREFIX),
              "MyFeature"}));
}

TEST_F(FeatureListDeathTest, DiesWithBadMutableFeatureName) {
  // TODO(dcheng): Add a nocompile version of this test. In general, people
  // should not be constructing features at runtime anyway but just in case...
  internal::FeatureStateStorage state{
      internal::MakeFeatureStateCacheInitialValue(/*is_runtime_mutable=*/true)};
  EXPECT_DEATH(
      Feature(
          StrCat({BUILDFLAG(BANNED_BASE_FEATURE_PREFIX), "MyFeature"}).c_str(),
          internal::TagFeatureStateStorage<FEATURE_DISABLED_BY_DEFAULT>(state),
          internal::FeatureMacroHandshake::kSecret),
      StrCat({"Invalid feature name ", BUILDFLAG(BANNED_BASE_FEATURE_PREFIX),
              "MyFeature"}));
}
#endif  // BUILDFLAG(ENABLE_BANNED_BASE_FEATURE_PREFIX) &&
        // defined(GTEST_HAS_DEATH_TEST)

TEST(FeatureListAccessorTest, DefaultStates) {
  test::ScopedFeatureList scoped_feature_list;
  auto feature_list = std::make_unique<FeatureList>();
  auto feature_list_accessor = feature_list->ConstructAccessor();
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  EXPECT_EQ(feature_list_accessor->GetOverrideStateByFeatureName(
                kFeatureOnByDefault.name),
            FeatureList::OVERRIDE_USE_DEFAULT);
  EXPECT_EQ(feature_list_accessor->GetOverrideStateByFeatureName(
                kFeatureOffByDefault.name),
            FeatureList::OVERRIDE_USE_DEFAULT);
}

TEST(FeatureListAccessorTest, InitFromCommandLine) {
  struct TestCases {
    const char* enable_features;
    const char* disable_features;
    FeatureList::OverrideState expected_feature_on_state;
    FeatureList::OverrideState expected_feature_off_state;
  };
  auto test_cases = std::to_array<TestCases>({
      {"", "", FeatureList::OVERRIDE_USE_DEFAULT,
       FeatureList::OVERRIDE_USE_DEFAULT},
      {"OffByDefault", "", FeatureList::OVERRIDE_USE_DEFAULT,
       FeatureList::OVERRIDE_ENABLE_FEATURE},
      {"OffByDefault", "OnByDefault", FeatureList::OVERRIDE_DISABLE_FEATURE,
       FeatureList::OVERRIDE_ENABLE_FEATURE},
      {"OnByDefault,OffByDefault", "", FeatureList::OVERRIDE_ENABLE_FEATURE,
       FeatureList::OVERRIDE_ENABLE_FEATURE},
      {"", "OnByDefault,OffByDefault", FeatureList::OVERRIDE_DISABLE_FEATURE,
       FeatureList::OVERRIDE_DISABLE_FEATURE},
      // In the case an entry is both, disable takes precedence.
      {"OnByDefault", "OnByDefault,OffByDefault",
       FeatureList::OVERRIDE_DISABLE_FEATURE,
       FeatureList::OVERRIDE_DISABLE_FEATURE},
  });

  for (size_t i = 0; i < std::size(test_cases); ++i) {
    const auto& test_case = test_cases[i];
    SCOPED_TRACE(base::StringPrintf("Test[%" PRIuS "]: [%s] [%s]", i,
                                    test_case.enable_features,
                                    test_case.disable_features));

    test::ScopedFeatureList scoped_feature_list;
    auto feature_list = std::make_unique<FeatureList>();
    auto feature_list_accessor = feature_list->ConstructAccessor();
    feature_list->InitFromCommandLine(test_case.enable_features,
                                      test_case.disable_features);
    scoped_feature_list.InitWithFeatureList(std::move(feature_list));

    EXPECT_EQ(test_case.expected_feature_on_state,
              feature_list_accessor->GetOverrideStateByFeatureName(
                  kFeatureOnByDefault.name))
        << i;
    EXPECT_EQ(test_case.expected_feature_off_state,
              feature_list_accessor->GetOverrideStateByFeatureName(
                  kFeatureOffByDefault.name))
        << i;
  }
}

TEST(FeatureListAccessorTest, InitFromCommandLineWithFeatureParams) {
  struct TestCases {
    const std::string enable_features;
    const std::map<std::string, std::string> expected_feature_params;
  };
  auto test_cases = std::to_array<TestCases>({
      {"Feature:x/100/y/test", {{"x", "100"}, {"y", "test"}}},
      {"Feature<Trial:asdf/ghjkl/y/123", {{"asdf", "ghjkl"}, {"y", "123"}}},
  });

  // Clear global state so that repeated runs of this test don't flake.
  // When https://crrev.com/c/3694674 is submitted, we should be able to remove
  // this.
  base::FieldTrialParamAssociator::GetInstance()->ClearAllParamsForTesting();

  for (size_t i = 0; i < std::size(test_cases); ++i) {
    const auto& test_case = test_cases[i];
    SCOPED_TRACE(test_case.enable_features);

    test::ScopedFeatureList scoped_feature_list;
    auto feature_list = std::make_unique<FeatureList>();
    auto feature_list_accessor = feature_list->ConstructAccessor();
    feature_list->InitFromCommandLine(test_case.enable_features, "");
    scoped_feature_list.InitWithFeatureList(std::move(feature_list));

    EXPECT_EQ(FeatureList::OVERRIDE_ENABLE_FEATURE,
              feature_list_accessor->GetOverrideStateByFeatureName("Feature"))
        << i;
    std::map<std::string, std::string> actual_params;
    EXPECT_TRUE(feature_list_accessor->GetParamsByFeatureName("Feature",
                                                              &actual_params))
        << i;
    EXPECT_EQ(test_case.expected_feature_params, actual_params) << i;
  }
}

// Test only class to verify correctness of
// FeatureList::VisitFeaturesAndParams().
class TestFeatureVisitor : public FeatureVisitor {
 public:
  TestFeatureVisitor() = default;

  TestFeatureVisitor(const TestFeatureVisitor&) = delete;
  TestFeatureVisitor& operator=(const TestFeatureVisitor&) = delete;

  ~TestFeatureVisitor() override = default;

  struct VisitedFeatureState {
    auto operator<=>(const VisitedFeatureState&) const = default;

    std::string feature_name;
    const base::FeatureList::OverrideState override_state;
    base::FieldTrialParams params;
    std::string trial_name;
    std::string group_name;
  };

  void Visit(const std::string& feature_name,
             FeatureList::OverrideState override_state,
             const FieldTrialParams& params,
             const std::string& trial_name,
             const std::string& group_name) override {
    feature_state_.insert(TestFeatureVisitor::VisitedFeatureState{
        feature_name, override_state, params, trial_name, group_name});
  }

  const std::multiset<TestFeatureVisitor::VisitedFeatureState>&
  feature_state() {
    return feature_state_;
  }

 private:
  std::multiset<VisitedFeatureState> feature_state_;
};

// Makes test output human readable.
std::ostream& operator<<(std::ostream& out,
                         const TestFeatureVisitor::VisitedFeatureState& state) {
  out << ".feature_name='" << state.feature_name
      << "', .override_state=" << state.override_state << ", .params={";

  for (const auto& param : state.params) {
    out << param.first << "=" << param.second << ", ";
  }

  out << "}, .trial_name='" << state.trial_name << "', .group_name='"
      << state.group_name << "'";
  return out;
}

TEST(TestFeatureVisitor, FeatureWithNoFieldTrial) {
  base::test::ScopedFeatureList outer_scope;
  outer_scope.InitWithEmptyFeatureAndFieldTrialLists();

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(/*enabled_features=*/{kFeatureOffByDefault},
                                /*disabled_features=*/{kFeatureOnByDefault});

  TestFeatureVisitor visitor;
  base::FeatureList::VisitFeaturesAndParams(visitor);
  std::multiset<TestFeatureVisitor::VisitedFeatureState> actual_feature_state =
      visitor.feature_state();

  std::multiset<TestFeatureVisitor::VisitedFeatureState>
      expected_feature_state = {
          {"OnByDefault", FeatureList::OverrideState::OVERRIDE_DISABLE_FEATURE,
           FieldTrialParams{}, "", ""},
          {"OffByDefault", FeatureList::OverrideState::OVERRIDE_ENABLE_FEATURE,
           FieldTrialParams{}, "", ""},
      };

  EXPECT_EQ(actual_feature_state, expected_feature_state);
}

TEST(TestFeatureVisitor, FeatureOverrideUseDefault) {
  base::test::ScopedFeatureList outer_scope;
  outer_scope.InitWithEmptyFeatureAndFieldTrialLists();

  auto feature_list = std::make_unique<base::FeatureList>();
  base::FieldTrial* trial =
      base::FieldTrialList::CreateFieldTrial("TrialExample", "A");
  feature_list->RegisterFieldTrialOverride(
      "TestFeature", base::FeatureList::OVERRIDE_USE_DEFAULT, trial);

  base::test::ScopedFeatureList initialized_feature_list;
  initialized_feature_list.InitWithFeatureList(std::move(feature_list));

  TestFeatureVisitor visitor;
  base::FeatureList::VisitFeaturesAndParams(visitor);
  std::multiset<TestFeatureVisitor::VisitedFeatureState> actual_feature_state =
      visitor.feature_state();

  std::multiset<TestFeatureVisitor::VisitedFeatureState>
      expected_feature_state = {
          {"TestFeature", FeatureList::OverrideState::OVERRIDE_USE_DEFAULT,
           FieldTrialParams{}, "TrialExample", "A"}};

  EXPECT_EQ(actual_feature_state, expected_feature_state);
}

TEST(TestFeatureVisitor, FeatureHasParams) {
  base::test::ScopedFeatureList outer_scope;
  outer_scope.InitWithEmptyFeatureAndFieldTrialLists();

  base::test::ScopedFeatureList initialized_feature_list;

  initialized_feature_list.InitFromCommandLine(
      /*enable_features=*/"TestFeature<foo.bar:k1/v1/k2/v2",
      /*disable_features=*/"");

  const std::multiset<TestFeatureVisitor::VisitedFeatureState>
      expected_feature_state = {
          {"TestFeature", FeatureList::OverrideState::OVERRIDE_ENABLE_FEATURE,
           FieldTrialParams{{"k1", "v1"}, {"k2", "v2"}}, "foo", "bar"},
      };

  {  // Check cached params.
    TestFeatureVisitor visitor;
    base::FeatureList::VisitFeaturesAndParams(visitor);
    std::multiset<TestFeatureVisitor::VisitedFeatureState>
        actual_feature_state = visitor.feature_state();

    EXPECT_EQ(actual_feature_state, expected_feature_state);
  }

  {  // Check that we fetch params from shared memory.
    FieldTrialList::InstantiateFieldTrialAllocatorIfNeeded();
    FieldTrialParamAssociator::GetInstance()->ClearAllCachedParamsForTesting();

    TestFeatureVisitor visitor;
    base::FeatureList::VisitFeaturesAndParams(visitor);
    std::multiset<TestFeatureVisitor::VisitedFeatureState>
        actual_feature_state = visitor.feature_state();

    EXPECT_EQ(actual_feature_state, expected_feature_state);
  }
}

TEST(TestFeatureVisitor, FeatureWithPrefix) {
  base::test::ScopedFeatureList outer_scope;
  outer_scope.InitWithEmptyFeatureAndFieldTrialLists();

  base::test::ScopedFeatureList initialized_feature_list;

  initialized_feature_list.InitFromCommandLine(
      /*enable_features=*/
      "AFeature,AnotherFeature,TestFeature,TestFeature2,PrefixedFeature,"
      "PrefixedFeature2",
      /*disable_features=*/"");

  TestFeatureVisitor visitor;
  base::FeatureList::VisitFeaturesAndParams(visitor, "Prefixed");
  std::multiset<TestFeatureVisitor::VisitedFeatureState> actual_feature_state =
      visitor.feature_state();

  std::multiset<TestFeatureVisitor::VisitedFeatureState>
      expected_feature_state = {
          {"PrefixedFeature",
           FeatureList::OverrideState::OVERRIDE_ENABLE_FEATURE,
           FieldTrialParams{}, "", ""},
          {"PrefixedFeature2",
           FeatureList::OverrideState::OVERRIDE_ENABLE_FEATURE,
           FieldTrialParams{}, "", ""},
      };

  EXPECT_EQ(actual_feature_state, expected_feature_state);
}

TEST_F(FeatureListTest, HistogramLogging) {
  FeatureList::ClearInstanceForTesting();
  FeatureList::ResetEarlyFeatureAccessTrackerForTesting();
  FeatureList::ClearFeatureCachedValueForTesting(kEarlyFeature);
  FeatureList::ClearFeatureCachedValueForTesting(kLateFeature);

  FeatureList::IsEnabled(kEarlyFeature);
  histogram_tester.ExpectUniqueSample("Variations.FeatureAccess",
                                      HashFieldTrialName("EarlyFeature"), 1);
  histogram_tester.ExpectUniqueSample("Variations.FeatureAccessEarly",
                                      HashFieldTrialName("EarlyFeature"), 1);

  // Access again, should not log again.
  FeatureList::IsEnabled(kEarlyFeature);
  histogram_tester.ExpectUniqueSample("Variations.FeatureAccess",
                                      HashFieldTrialName("EarlyFeature"), 1);
  histogram_tester.ExpectUniqueSample("Variations.FeatureAccessEarly",
                                      HashFieldTrialName("EarlyFeature"), 1);

  // Initialize FeatureList.
  // We need to reset the tracker before setting the instance, otherwise
  // SetInstance will CHECK that no feature was accessed early.
  FeatureList::ResetEarlyFeatureAccessTrackerForTesting();
  auto feature_list = std::make_unique<FeatureList>();
  feature_list->InitFromCommandLine("", "");
  FeatureList::SetInstance(std::move(feature_list));

  // Access a new feature after initialization.
  FeatureList::IsEnabled(kLateFeature);

  histogram_tester.ExpectBucketCount("Variations.FeatureAccess",
                                     HashFieldTrialName("LateFeature"), 1);
  histogram_tester.ExpectTotalCount("Variations.FeatureAccessEarly", 1);

  // Access again, should not log again.
  FeatureList::IsEnabled(kLateFeature);
  histogram_tester.ExpectBucketCount("Variations.FeatureAccess",
                                     HashFieldTrialName("LateFeature"), 1);

  // Access the early feature again. Should not log again.
  FeatureList::IsEnabled(kEarlyFeature);
  histogram_tester.ExpectBucketCount("Variations.FeatureAccess",
                                     HashFieldTrialName("EarlyFeature"), 1);
}

TEST_F(FeatureListTest, RuntimeMutableFeatureDefine) {
  // Validate the 2-argument version of the macro.
  auto feature_list = std::make_unique<FeatureList>();
  EXPECT_TRUE(kRuntimeMutableFeature.IsRuntimeMutable());
  EXPECT_FALSE(feature_list->IsRuntimeMutabilityEnabledForTesting(
      kRuntimeMutableFeature));
  EXPECT_STREQ("RuntimeMutableFeature", kRuntimeMutableFeature.name);

  // Validate the 3-argument version of the macro.
  EXPECT_TRUE(kRuntimeMutableFeature3Args.IsRuntimeMutable());
  EXPECT_FALSE(feature_list->IsRuntimeMutabilityEnabledForTesting(
      kRuntimeMutableFeature3Args));
  EXPECT_STREQ("RuntimeMutableFeature3ArgsCustomName",
               kRuntimeMutableFeature3Args.name);
}

namespace {

// Data structure to hold the arguments passed to the callback.
struct RuntimeMutabilityCallbackData {
  std::string feature_name;
  std::string trial_name;
  std::string group_name;
  bool old_is_enabled = false;
  bool new_is_enabled = false;
  bool feature_enabled = false;
};

// Callback function to verify that the callback is invoked with the correct
// arguments and to record the arguments in the RuntimeMutabilityCallbackData
// struct.
void RuntimeMutabilityCallback(
    int* calls,
    RuntimeMutabilityCallbackData* data,
    std::reference_wrapper<const base::Feature> feature,
    std::string_view trial,
    std::string_view group,
    bool old_is_enabled,
    bool new_is_enabled) {
  (*calls)++;
  data->feature_name = feature.get().name;
  data->trial_name = std::string(trial);
  data->group_name = std::string(group);
  data->old_is_enabled = old_is_enabled;
  data->new_is_enabled = new_is_enabled;
  data->feature_enabled = FeatureList::IsEnabled(feature);
}

}  // namespace

TEST_F(FeatureListTest, EnableRuntimeMutability) {
  auto feature_list = std::make_unique<FeatureList>();

  EXPECT_FALSE(feature_list->IsRuntimeMutabilityEnabledForTesting(
      kRuntimeMutableFeature));

  int pre_callback_calls = 0;
  RuntimeMutabilityCallbackData pre_callback_data;
  int post_callback_calls = 0;
  RuntimeMutabilityCallbackData post_callback_data;
  feature_list->EnableRuntimeMutability(
      kRuntimeMutableFeature,
      base::BindRepeating(RuntimeMutabilityCallback,
                          base::Unretained(&pre_callback_calls),
                          base::Unretained(&pre_callback_data)),
      base::BindRepeating(RuntimeMutabilityCallback,
                          base::Unretained(&post_callback_calls),
                          base::Unretained(&post_callback_data)));

  test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  EXPECT_TRUE(FeatureList::GetInstance() &&
              FeatureList::GetInstance()->IsRuntimeMutabilityEnabledForTesting(
                  kRuntimeMutableFeature));

  EXPECT_EQ(0, pre_callback_calls);
  EXPECT_EQ(0, post_callback_calls);
}

TEST_F(FeatureListTest, EnableRuntimeMutability_PostMutationOnly) {
  int post_callback_calls = 0;
  RuntimeMutabilityCallbackData post_callback_data;

  // The destruction order is important here. FeatureList holds raw_ptr
  // references to the RuntimeFieldTrialInfo object(s). Declaring these
  // unique_ptrs before ScopedFeatureList ensures they are destructed *after*
  // the FeatureList singleton is torn down, preventing DanglingPtr crash in
  // unittests.
  std::unique_ptr<base::RuntimeFieldTrialInfo> override_info;
  test::ScopedFeatureList scoped_feature_list;
  {
    auto feature_list = std::make_unique<FeatureList>();
    feature_list->EnableRuntimeMutability(
        kRuntimeMutableFeature,
        base::BindRepeating(RuntimeMutabilityCallback,
                            base::Unretained(&post_callback_calls),
                            base::Unretained(&post_callback_data)));

    scoped_feature_list.InitWithFeatureList(std::move(feature_list));
  }

  EXPECT_TRUE(FeatureList::IsEnabled(kRuntimeMutableFeature));

  override_info = std::make_unique<base::RuntimeFieldTrialInfo>(
      "TrialA", "GroupA", base::FieldTrialParams(), nullptr);
  auto update =
      FeatureList::GetInstance()
          ->PrepareRuntimeMutableFeatureStateUpdateForTesting(
              pass_key(), override_info.get(), kRuntimeMutableFeature.name,
              FeatureList::OVERRIDE_DISABLE_FEATURE);
  ASSERT_TRUE(update.has_value());
  update->RunPreMutationCallback();
  update->UpdateState();
  update->RunPostMutationCallback();

  EXPECT_EQ(1, post_callback_calls);
  EXPECT_EQ(kRuntimeMutableFeature.name, post_callback_data.feature_name);
  EXPECT_EQ("TrialA", post_callback_data.trial_name);
  EXPECT_EQ("GroupA", post_callback_data.group_name);
  EXPECT_TRUE(post_callback_data.old_is_enabled);
  EXPECT_FALSE(post_callback_data.new_is_enabled);
  EXPECT_FALSE(post_callback_data.feature_enabled);
  EXPECT_FALSE(FeatureList::IsEnabled(kRuntimeMutableFeature));
}

TEST_F(FeatureListTest, RuntimeMutability_CommandLineOverridePrecedence) {
  auto feature_list = std::make_unique<FeatureList>();
  feature_list->InitFromCommandLine(kRuntimeMutableFeature.name, "");
  FeatureList* raw_list_ptr = feature_list.get();

  int pre_callback_calls = 0;
  RuntimeMutabilityCallbackData pre_callback_data;
  int post_callback_calls = 0;
  RuntimeMutabilityCallbackData post_callback_data;
  raw_list_ptr->EnableRuntimeMutability(
      kRuntimeMutableFeature,
      base::BindRepeating(RuntimeMutabilityCallback,
                          base::Unretained(&pre_callback_calls),
                          base::Unretained(&pre_callback_data)),
      base::BindRepeating(RuntimeMutabilityCallback,
                          base::Unretained(&post_callback_calls),
                          base::Unretained(&post_callback_data)));

  // The destruction order is important here. FeatureList holds raw_ptr
  // references to the RuntimeFieldTrialInfo object(s). Declaring these
  // unique_ptrs before ScopedFeatureList ensures they are destructed *after*
  // the FeatureList singleton is torn down, preventing DanglingPtr crash in
  // unittests.
  std::unique_ptr<base::RuntimeFieldTrialInfo> override_info;
  test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  // Pre-conditions: It is enabled via command line.
  EXPECT_TRUE(FeatureList::IsEnabled(kRuntimeMutableFeature));

  // Updating the state dynamically should have no effect on command line
  // overridden features.
  override_info = std::make_unique<base::RuntimeFieldTrialInfo>(
      "TrialX", "GroupX", base::FieldTrialParams(), nullptr);
  auto update = raw_list_ptr->PrepareRuntimeMutableFeatureStateUpdateForTesting(
      pass_key(), override_info.get(), kRuntimeMutableFeature.name,
      FeatureList::OVERRIDE_DISABLE_FEATURE);
  EXPECT_FALSE(update.has_value());

  // Verify that the state is unchanged and the callbacks are not invoked.
  EXPECT_EQ(0, pre_callback_calls);
  EXPECT_EQ(0, post_callback_calls);
  EXPECT_TRUE(FeatureList::IsEnabled(kRuntimeMutableFeature));

  histogram_tester.ExpectUniqueSample(
      kRuntimeMutabilityResult,
      RuntimeMutabilityResult::kFailure_CommandLineOverride, 1);
  histogram_tester.ExpectUniqueSample(
      kRuntimeMutabilityErrorFeatureName,
      static_cast<int>(base::HashFieldTrialName(kRuntimeMutableFeature.name)),
      1);
}

TEST_F(FeatureListTest,
       RuntimeMutability_PrepareRuntimeMutableFeatureStateUpdate) {
  int pre_callback_calls = 0;
  RuntimeMutabilityCallbackData pre_callback_data;
  int post_callback_calls = 0;
  RuntimeMutabilityCallbackData post_callback_data;

  // The destruction order is important here. FeatureList holds raw_ptr
  // references to the RuntimeFieldTrialInfo object(s). Declaring these
  // unique_ptrs before ScopedFeatureList ensures they are destructed *after*
  // the FeatureList singleton is torn down, preventing DanglingPtr crash in
  // unittests.
  std::unique_ptr<base::RuntimeFieldTrialInfo> override_info;
  std::unique_ptr<base::RuntimeFieldTrialInfo> reenable_override_info;
  std::unique_ptr<base::RuntimeFieldTrialInfo> default_override_info;
  test::ScopedFeatureList scoped_feature_list;
  {
    auto feature_list = std::make_unique<FeatureList>();
    feature_list->EnableRuntimeMutability(
        kRuntimeMutableFeature,
        base::BindRepeating(RuntimeMutabilityCallback,
                            base::Unretained(&pre_callback_calls),
                            base::Unretained(&pre_callback_data)),
        base::BindRepeating(RuntimeMutabilityCallback,
                            base::Unretained(&post_callback_calls),
                            base::Unretained(&post_callback_data)));

    scoped_feature_list.InitWithFeatureList(std::move(feature_list));
  }
  // By default, it should be enabled (default state).
  EXPECT_TRUE(FeatureList::IsEnabled(kRuntimeMutableFeature));

  // Now update the state to disabled.
  override_info = std::make_unique<base::RuntimeFieldTrialInfo>(
      "TrialA", "GroupA", base::FieldTrialParams(), nullptr);
  auto update =
      FeatureList::GetInstance()
          ->PrepareRuntimeMutableFeatureStateUpdateForTesting(
              pass_key(), override_info.get(), kRuntimeMutableFeature.name,
              FeatureList::OVERRIDE_DISABLE_FEATURE);
  ASSERT_TRUE(update.has_value());

  EXPECT_EQ(0, pre_callback_calls);
  update->RunPreMutationCallback();
  EXPECT_EQ(1, pre_callback_calls);
  EXPECT_EQ(kRuntimeMutableFeature.name, pre_callback_data.feature_name);
  EXPECT_EQ("TrialA", pre_callback_data.trial_name);
  EXPECT_EQ("GroupA", pre_callback_data.group_name);
  EXPECT_TRUE(pre_callback_data.old_is_enabled);
  EXPECT_FALSE(pre_callback_data.new_is_enabled);
  // During pre-mutation callback, the feature is still in its old state
  // (enabled).
  EXPECT_TRUE(pre_callback_data.feature_enabled);

  EXPECT_EQ(0, post_callback_calls);
  update->UpdateState();
  EXPECT_EQ(0, post_callback_calls);

  update->RunPostMutationCallback();
  EXPECT_EQ(1, post_callback_calls);
  EXPECT_EQ(kRuntimeMutableFeature.name, post_callback_data.feature_name);
  EXPECT_EQ("TrialA", post_callback_data.trial_name);
  EXPECT_EQ("GroupA", post_callback_data.group_name);
  EXPECT_TRUE(post_callback_data.old_is_enabled);
  EXPECT_FALSE(post_callback_data.new_is_enabled);
  // During post-mutation callback, the feature is in its new state (disabled).
  EXPECT_FALSE(post_callback_data.feature_enabled);

  // Verify that the dynamic check bypasses cache and reflects the updated
  // state!
  EXPECT_FALSE(FeatureList::IsEnabled(kRuntimeMutableFeature));

  // Updating the state to re-enable should succeed.
  reenable_override_info = std::make_unique<base::RuntimeFieldTrialInfo>(
      "TrialB", "GroupB", base::FieldTrialParams(), nullptr);
  auto reenable_update =
      FeatureList::GetInstance()
          ->PrepareRuntimeMutableFeatureStateUpdateForTesting(
              pass_key(), reenable_override_info.get(),
              kRuntimeMutableFeature.name,
              FeatureList::OVERRIDE_ENABLE_FEATURE);
  ASSERT_TRUE(reenable_update.has_value());
  reenable_update->RunPreMutationCallback();
  reenable_update->UpdateState();
  reenable_update->RunPostMutationCallback();
  EXPECT_FALSE(post_callback_data.old_is_enabled);
  EXPECT_TRUE(post_callback_data.new_is_enabled);

  // Both override disabling and re-enabling should be logged as successes.
  histogram_tester.ExpectBucketCount(kRuntimeMutabilityResult,
                                     RuntimeMutabilityResult::kSuccess, 2);

  EXPECT_EQ(2, pre_callback_calls);
  EXPECT_EQ(2, post_callback_calls);
  EXPECT_TRUE(FeatureList::IsEnabled(kRuntimeMutableFeature));

  // Disable again and then update with OVERRIDE_USE_DEFAULT, which should use
  // the feature's default state (enabled) and activate the override upon query.
  auto disable_again_update =
      FeatureList::GetInstance()
          ->PrepareRuntimeMutableFeatureStateUpdateForTesting(
              pass_key(), override_info.get(), kRuntimeMutableFeature.name,
              FeatureList::OVERRIDE_DISABLE_FEATURE);
  ASSERT_TRUE(disable_again_update.has_value());
  disable_again_update->RunPreMutationCallback();
  disable_again_update->UpdateState();
  disable_again_update->RunPostMutationCallback();
  EXPECT_FALSE(FeatureList::IsEnabled(kRuntimeMutableFeature));

  default_override_info = std::make_unique<base::RuntimeFieldTrialInfo>(
      "TrialC", "Default", base::FieldTrialParams(), nullptr);
  auto default_update =
      FeatureList::GetInstance()
          ->PrepareRuntimeMutableFeatureStateUpdateForTesting(
              pass_key(), default_override_info.get(),
              kRuntimeMutableFeature.name, FeatureList::OVERRIDE_USE_DEFAULT);
  ASSERT_TRUE(default_update.has_value());
  default_update->RunPreMutationCallback();
  EXPECT_EQ(4, pre_callback_calls);
  EXPECT_EQ("TrialC", pre_callback_data.trial_name);
  EXPECT_EQ("Default", pre_callback_data.group_name);
  // OVERRIDE_USE_DEFAULT resolves to the feature's default state (enabled).
  EXPECT_FALSE(pre_callback_data.old_is_enabled);
  EXPECT_TRUE(pre_callback_data.new_is_enabled);
  EXPECT_FALSE(pre_callback_data.feature_enabled);

  default_update->UpdateState();
  default_update->RunPostMutationCallback();
  EXPECT_EQ(4, post_callback_calls);
  EXPECT_EQ("TrialC", post_callback_data.trial_name);
  EXPECT_EQ("Default", post_callback_data.group_name);
  EXPECT_FALSE(post_callback_data.old_is_enabled);
  EXPECT_TRUE(post_callback_data.new_is_enabled);
  EXPECT_TRUE(post_callback_data.feature_enabled);

  EXPECT_TRUE(FeatureList::IsEnabled(kRuntimeMutableFeature));
  EXPECT_TRUE(default_override_info->is_active());
  histogram_tester.ExpectBucketCount(kRuntimeMutabilityResult,
                                     RuntimeMutabilityResult::kSuccess, 4);
}

// Verifies that computing the old/new enabled states passed to the
// runtime-mutation callbacks does not activate the field trial that currently
// controls the feature.
TEST_F(FeatureListTest, RuntimeMutability_CallbackStatesDoNotActivateTrial) {
  int pre_callback_calls = 0;
  RuntimeMutabilityCallbackData pre_callback_data;
  int post_callback_calls = 0;
  RuntimeMutabilityCallbackData post_callback_data;
  auto record = [](int* calls, RuntimeMutabilityCallbackData* data,
                   std::reference_wrapper<const base::Feature> feature,
                   std::string_view trial, std::string_view group,
                   bool old_is_enabled, bool new_is_enabled) {
    // Unlike `RuntimeMutabilityCallback()`, don't query the feature's state,
    // since that would activate the trial.
    (*calls)++;
    data->old_is_enabled = old_is_enabled;
    data->new_is_enabled = new_is_enabled;
  };

  // The destruction order is important here. See the comment in
  // `EnableRuntimeMutability_PostMutationOnly`.
  std::unique_ptr<base::RuntimeFieldTrialInfo> override_info;
  test::ScopedFeatureList scoped_feature_list;
  FieldTrial* trial = FieldTrialList::CreateFieldTrial("StaticTrial", "Group");
  {
    auto feature_list = std::make_unique<FeatureList>();
    feature_list->EnableRuntimeMutability(
        kRuntimeMutableFeature,
        base::BindRepeating(record, base::Unretained(&pre_callback_calls),
                            base::Unretained(&pre_callback_data)),
        base::BindRepeating(record, base::Unretained(&post_callback_calls),
                            base::Unretained(&post_callback_data)));
    // kRuntimeMutableFeature is ENABLED_BY_DEFAULT, but disabled by a static
    // trial that has not been activated yet.
    feature_list->RegisterFieldTrialOverride(
        kRuntimeMutableFeature.name, FeatureList::OVERRIDE_DISABLE_FEATURE,
        trial);
    scoped_feature_list.InitWithFeatureList(std::move(feature_list));
  }
  ASSERT_FALSE(FieldTrialList::IsTrialActive("StaticTrial"));

  override_info = std::make_unique<base::RuntimeFieldTrialInfo>(
      "TrialA", "GroupA", base::FieldTrialParams(), nullptr);
  auto update =
      FeatureList::GetInstance()
          ->PrepareRuntimeMutableFeatureStateUpdateForTesting(
              pass_key(), override_info.get(), kRuntimeMutableFeature.name,
              FeatureList::OVERRIDE_ENABLE_FEATURE);
  ASSERT_TRUE(update.has_value());
  update->RunPreMutationCallback();
  update->UpdateState();
  update->RunPostMutationCallback();

  EXPECT_EQ(1, pre_callback_calls);
  EXPECT_FALSE(pre_callback_data.old_is_enabled);
  EXPECT_TRUE(pre_callback_data.new_is_enabled);
  EXPECT_EQ(1, post_callback_calls);
  EXPECT_FALSE(post_callback_data.old_is_enabled);
  EXPECT_TRUE(post_callback_data.new_is_enabled);
  EXPECT_FALSE(FieldTrialList::IsTrialActive("StaticTrial"));
}

#if defined(GTEST_HAS_DEATH_TEST)
TEST_F(FeatureListTest, RuntimeMutability_EnableRuntimeMutability_AfterInit) {
  auto feature_list = std::make_unique<FeatureList>();
  auto* feature_list_ptr = feature_list.get();
  ASSERT_TRUE(kRuntimeMutableFeature.IsRuntimeMutable());
  ASSERT_FALSE(feature_list_ptr->IsRuntimeMutabilityEnabledForTesting(
      kRuntimeMutableFeature));

  test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  // Attempting to enable runtime mutability after feature list initialization
  // will fail with a CHECK.
  EXPECT_DEATH(
      feature_list_ptr->EnableRuntimeMutability(kRuntimeMutableFeature,
                                                /*pre_mutation_callback=*/{},
                                                /*post_mutation_callback=*/{}),
      "");  // CHECK messages are stripped from release builds.
}
#endif  // defined(GTEST_HAS_DEATH_TEST)

#if defined(GTEST_HAS_DEATH_TEST)
TEST_F(FeatureListTest,
       RuntimeMutability_EnableRuntimeMutability_MultipleCalls) {
  auto feature_list = std::make_unique<FeatureList>();
  ASSERT_TRUE(kRuntimeMutableFeature.IsRuntimeMutable());
  ASSERT_FALSE(feature_list->IsRuntimeMutabilityEnabledForTesting(
      kRuntimeMutableFeature));

  // Enable runtime mutability for the feature.
  feature_list->EnableRuntimeMutability(kRuntimeMutableFeature,
                                        /*pre_mutation_callback=*/{},
                                        /*post_mutation_callback=*/{});
  ASSERT_TRUE(feature_list->IsRuntimeMutabilityEnabledForTesting(
      kRuntimeMutableFeature));

  // CHECK will fire if we attempt to enable runtime mutability more than once.
  EXPECT_DEATH(
      feature_list->EnableRuntimeMutability(kRuntimeMutableFeature,
                                            /*pre_mutation_callback=*/{},
                                            /*post_mutation_callback=*/{}),
      "");  // CHECK messages are stripped from release builds.
}
#endif  // defined(GTEST_HAS_DEATH_TEST)

TEST_F(FeatureListTest, RuntimeMutability_EarlyAccess) {
  test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithNullFeatureAndFieldTrialLists();

  ASSERT_TRUE(kRuntimeMutableFeature.IsRuntimeMutable());
  ASSERT_FALSE(kRuntimeMutableFeature.WasAccessedEarlyForTesting());

  // Accessing the feature before a FeatureList is initialized returns its
  // default state and records early access without crashing.
  EXPECT_TRUE(FeatureList::IsEnabled(kRuntimeMutableFeature));
  EXPECT_TRUE(kRuntimeMutableFeature.WasAccessedEarlyForTesting());
  EXPECT_EQ(&kRuntimeMutableFeature,
            FeatureList::GetEarlyAccessedFeatureForTesting());
}

TEST_F(FeatureListTest, RuntimeMutability_DisallowedByEarlyAccessInstance) {
  test::ScopedFeatureList clear_feature_list;
  clear_feature_list.InitWithNullFeatureAndFieldTrialLists();

  ASSERT_TRUE(kRuntimeMutableFeature.IsRuntimeMutable());
  ASSERT_FALSE(kRuntimeMutableFeature.WasAccessedEarlyForTesting());

  auto early_access_feature_list = std::make_unique<FeatureList>();
  early_access_feature_list->InitFromCommandLine("OnByDefault",
                                                 kRuntimeMutableFeature.name);
  FeatureList::SetEarlyAccessInstance(std::move(early_access_feature_list),
                                      {"DcheckIsFatal", "OnByDefault"});

  // Accessing a runtime-mutable feature not on the early-access allowlist
  // returns its default state and default param value, and records early access
  // without crashing.
  EXPECT_TRUE(FeatureList::IsEnabled(kRuntimeMutableFeature));
  EXPECT_TRUE(kRuntimeMutableFeature.WasAccessedEarlyForTesting());
  EXPECT_EQ(&kRuntimeMutableFeature,
            FeatureList::GetEarlyAccessedFeatureForTesting());
  EXPECT_EQ(12345, kRuntimeMutableFeatureParam.Get());

  FeatureList::ResetEarlyFeatureAccessTrackerForTesting();
}

TEST_F(FeatureListTest,
       RuntimeMutability_EnableRuntimeMutability_AfterEarlyAccess) {
  std::unique_ptr<base::RuntimeFieldTrialInfo> override_info;
  test::ScopedFeatureList scoped_feature_list;
  {
    test::ScopedFeatureList null_feature_list;
    null_feature_list.InitWithNullFeatureAndFieldTrialLists();

    ASSERT_TRUE(kRuntimeMutableFeature.IsRuntimeMutable());
    ASSERT_FALSE(kRuntimeMutableFeature.WasAccessedEarlyForTesting());

    // Query the feature early before a FeatureList is registered.
    EXPECT_TRUE(FeatureList::IsEnabled(kRuntimeMutableFeature));
    EXPECT_TRUE(kRuntimeMutableFeature.WasAccessedEarlyForTesting());
  }

  auto feature_list = std::make_unique<FeatureList>();
  ASSERT_FALSE(feature_list->IsRuntimeMutabilityEnabledForTesting(
      kRuntimeMutableFeature));

  // Enabling runtime mutability after an early access succeeds.
  feature_list->EnableRuntimeMutability(kRuntimeMutableFeature,
                                        /*pre_mutation_callback=*/{},
                                        /*post_mutation_callback=*/{});
  EXPECT_TRUE(feature_list->IsRuntimeMutabilityEnabledForTesting(
      kRuntimeMutableFeature));

  // Note: `ScopedFeatureList::InitWithFeatureList()` resets
  // `EarlyFeatureAccessTracker` via `ClearInstanceForTesting()` before calling
  // `SetInstance()`.
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));
  EXPECT_TRUE(FeatureList::IsEnabled(kRuntimeMutableFeature));

  // Subsequent runtime state updates take effect as expected.
  override_info = std::make_unique<base::RuntimeFieldTrialInfo>(
      "TrialA", "GroupA", base::FieldTrialParams(), nullptr);
  auto update =
      FeatureList::GetInstance()
          ->PrepareRuntimeMutableFeatureStateUpdateForTesting(
              pass_key(), override_info.get(), kRuntimeMutableFeature.name,
              FeatureList::OVERRIDE_DISABLE_FEATURE);
  ASSERT_TRUE(update.has_value());
  update->RunPreMutationCallback();
  update->UpdateState();
  update->RunPostMutationCallback();
  EXPECT_FALSE(FeatureList::IsEnabled(kRuntimeMutableFeature));
}

#if defined(GTEST_HAS_DEATH_TEST)
TEST_F(FeatureListTest,
       RuntimeMutability_IsEnabledWithoutEnableRuntimeMutability) {
  auto feature_list = std::make_unique<FeatureList>();
  ASSERT_TRUE(kRuntimeMutableFeature.IsRuntimeMutable());
  ASSERT_FALSE(feature_list->IsRuntimeMutabilityEnabledForTesting(
      kRuntimeMutableFeature));

  test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  // Querying a runtime-mutable feature after FeatureList initialization
  // without having called EnableRuntimeMutability() fails with a CHECK.
  EXPECT_DEATH(FeatureList::IsEnabled(kRuntimeMutableFeature),
               "");  // CHECK messages are stripped from release builds.
}
#endif  // defined(GTEST_HAS_DEATH_TEST)

TEST_F(FeatureListTest, RuntimeMutability_FeatureParamBypassCache) {
  constexpr char kTrialName[] = "TrialName";
  constexpr char kGroupName[] = "GroupName";

  // The destruction order is important here. FeatureList holds raw_ptr
  // references to the RuntimeFieldTrialInfo object(s). Declaring these
  // unique_ptrs before ScopedFeatureList ensures they are destructed *after*
  // the FeatureList singleton is torn down, preventing DanglingPtr crash in
  // unittests.
  std::unique_ptr<base::RuntimeFieldTrialInfo> override_info;
  std::unique_ptr<base::RuntimeFieldTrialInfo> reenable_override_info;
  test::ScopedFeatureList scoped_feature_list;
  int callback_calls = 0;
  RuntimeMutabilityCallbackData callback_data;

  // The feature list is initialized within this scope.
  {
    auto feature_list = std::make_unique<FeatureList>();

    // Create a field trial that override-enables a feature and sets a
    // non-default feature param value.
    MockEntropyProvider entropy_provider;
    scoped_refptr<base::FieldTrial> trial(
        base::FieldTrialList::FactoryGetFieldTrial(
            kTrialName, 100, kGroupName, entropy_provider,
            /*randomization_seed=*/0, /*is_low_anonymity=*/false));
    trial->SetForced();
    ASSERT_TRUE(base::AssociateFieldTrialParams(
        kTrialName, kGroupName,
        FieldTrialParams{
            {kRuntimeMutableFeatureParam.name, "99999"},
            {kRuntimeMutableFeatureEnumParam.name, "second"},
        }));
    feature_list->RegisterFieldTrialOverride(
        kRuntimeMutableFeature.name, FeatureList::OVERRIDE_ENABLE_FEATURE,
        trial.get());
    trial->Activate();

    // Enable runtime mutability for the feature.
    feature_list->EnableRuntimeMutability(
        kRuntimeMutableFeature,
        /*pre_mutation_callback=*/{},
        /*post_mutation_callback=*/
        base::BindRepeating(RuntimeMutabilityCallback,
                            base::Unretained(&callback_calls),
                            base::Unretained(&callback_data)));

    // Finalize the feature list.
    scoped_feature_list.InitWithFeatureList(std::move(feature_list));
  }

  // The overridden enabled state and overridden param should be reflected.
  EXPECT_TRUE(FeatureList::IsEnabled(kRuntimeMutableFeature));
  EXPECT_EQ(99999, kRuntimeMutableFeatureParam.Get());
  EXPECT_EQ(TestEnum::kSecond, kRuntimeMutableFeatureEnumParam.Get());
  // Update parameters/configuration.
  override_info = std::make_unique<base::RuntimeFieldTrialInfo>(
      kTrialName, kGroupName, base::FieldTrialParams(), nullptr);
  auto update =
      base::FeatureList::GetInstance()
          ->PrepareRuntimeMutableFeatureStateUpdateForTesting(
              pass_key(), override_info.get(), kRuntimeMutableFeature.name,
              FeatureList::OVERRIDE_DISABLE_FEATURE);
  ASSERT_TRUE(update.has_value());
  update->RunPreMutationCallback();
  update->UpdateState();
  update->RunPostMutationCallback();

  // The runtime overridden state (disabled) and default param value should be
  // reflected.
  EXPECT_FALSE(FeatureList::IsEnabled(kRuntimeMutableFeature));
  EXPECT_EQ(12345, kRuntimeMutableFeatureParam.Get());
  EXPECT_EQ(TestEnum::kFirst, kRuntimeMutableFeatureEnumParam.Get());

  // Re-enable the feature with new runtime param values and verify both int and
  // enum FeatureParam::Get() reflect the runtime override params.
  reenable_override_info = std::make_unique<base::RuntimeFieldTrialInfo>(
      kTrialName, "ReenabledGroup",
      FieldTrialParams{
          {kRuntimeMutableFeatureParam.name, "54321"},
          {kRuntimeMutableFeatureEnumParam.name, "second"},
      },
      nullptr);
  auto reenable_update =
      base::FeatureList::GetInstance()
          ->PrepareRuntimeMutableFeatureStateUpdateForTesting(
              pass_key(), reenable_override_info.get(),
              kRuntimeMutableFeature.name,
              FeatureList::OVERRIDE_ENABLE_FEATURE);
  ASSERT_TRUE(reenable_update.has_value());
  reenable_update->RunPreMutationCallback();
  reenable_update->UpdateState();
  reenable_update->RunPostMutationCallback();

  EXPECT_TRUE(FeatureList::IsEnabled(kRuntimeMutableFeature));
  EXPECT_EQ(54321, kRuntimeMutableFeatureParam.Get());
  EXPECT_EQ(TestEnum::kSecond, kRuntimeMutableFeatureEnumParam.Get());

  // The runtime mutability interactions should be logged.
  histogram_tester.ExpectUniqueSample(kRuntimeMutabilityResult,
                                      RuntimeMutabilityResult::kSuccess, 2);
  histogram_tester.ExpectTotalCount(kRuntimeMutabilityErrorFeatureName, 0);
}

TEST_F(FeatureListTest, RuntimeMutability_GetRuntimeMutableFeatureState) {
  int callback_calls = 0;
  RuntimeMutabilityCallbackData callback_data;

  // The destruction order is important here. FeatureList holds raw_ptr
  // references to the RuntimeFieldTrialInfo object(s). Declaring these
  // unique_ptrs before ScopedFeatureList ensures they are destructed *after*
  // the FeatureList singleton is torn down, preventing DanglingPtr crash in
  // unittests.
  std::unique_ptr<base::RuntimeFieldTrialInfo> override_info;
  test::ScopedFeatureList scoped_feature_list;
  {
    auto feature_list = std::make_unique<FeatureList>();
    feature_list->EnableRuntimeMutability(
        kRuntimeMutableFeature,
        /*pre_mutation_callback=*/{},
        /*post_mutation_callback=*/
        base::BindRepeating(RuntimeMutabilityCallback,
                            base::Unretained(&callback_calls),
                            base::Unretained(&callback_data)));

    scoped_feature_list.InitWithFeatureList(std::move(feature_list));
  }

  const auto* const feature_list = FeatureList::GetInstance();
  const auto& states = feature_list->GetRuntimeMutableFeatureState(
      metrics::RuntimeMutableFeaturesHandlerBase::CreatePassKeyForTesting());

  // Verify that the feature is in the map and has default state.
  auto it = states.find(kRuntimeMutableFeature.name);
  ASSERT_NE(it, states.end());
  EXPECT_EQ(&kRuntimeMutableFeature, &it->second.feature.get());
  EXPECT_EQ(std::nullopt, it->second.override_state);
  EXPECT_TRUE(it->second.override_info == nullptr);
  // Now update the state.
  override_info = std::make_unique<base::RuntimeFieldTrialInfo>(
      "TrialA", "GroupA", base::FieldTrialParams(), nullptr);
  auto update =
      FeatureList::GetInstance()
          ->PrepareRuntimeMutableFeatureStateUpdateForTesting(
              pass_key(), override_info.get(), kRuntimeMutableFeature.name,
              FeatureList::OVERRIDE_DISABLE_FEATURE);
  ASSERT_TRUE(update.has_value());
  update->RunPreMutationCallback();
  update->UpdateState();
  update->RunPostMutationCallback();

  // Verify that the map reflects the updated state.
  const auto& states2 = feature_list->GetRuntimeMutableFeatureState(
      metrics::RuntimeMutableFeaturesHandlerBase::CreatePassKeyForTesting());
  it = states2.find(kRuntimeMutableFeature.name);
  ASSERT_NE(it, states2.end());
  EXPECT_EQ(FeatureList::OVERRIDE_DISABLE_FEATURE, it->second.override_state);
  EXPECT_EQ("TrialA", it->second.override_info->trial_name());
}

TEST_F(FeatureListTest, RuntimeMutability_GetOverrideStateWithoutActivation) {
  auto feature_list = std::make_unique<FeatureList>();
  feature_list->EnableRuntimeMutability(kRuntimeMutableFeature,
                                        /*pre_mutation_callback=*/{},
                                        /*post_mutation_callback=*/{});

  FieldTrial* trial =
      FieldTrialList::CreateFieldTrial("TestStudy", "TestGroup");
  ASSERT_TRUE(trial);

  feature_list->RegisterFieldTrialOverride(
      kRuntimeMutableFeature.name, FeatureList::OVERRIDE_ENABLE_FEATURE, trial);

  test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  const auto* const active_feature_list = FeatureList::GetInstance();

  // The trial should NOT be active yet.
  EXPECT_FALSE(FieldTrialList::IsTrialActive(trial->trial_name()));

  // Query the override state using the PassKey overload (non-activating).
  FeatureList::OverrideState override_state =
      active_feature_list->GetOverrideStateWithoutActivation(
          kRuntimeMutableFeature, metrics::RuntimeMutableFeaturesHandlerBase::
                                      CreatePassKeyForTesting());

  EXPECT_EQ(FeatureList::OVERRIDE_ENABLE_FEATURE, override_state);
  // The trial MUST STILL NOT be active!
  EXPECT_FALSE(FieldTrialList::IsTrialActive(trial->trial_name()));

  // Query the state normally (activating).
  bool enabled = FeatureList::IsEnabled(kRuntimeMutableFeature);
  EXPECT_TRUE(enabled);

  // The trial MUST NOW be active!
  EXPECT_TRUE(FieldTrialList::IsTrialActive(trial->trial_name()));
}

TEST_F(FeatureListTest, RuntimeMutability_ActivateRuntimeOverrideOnQuery) {
  // The destruction order is important here. FeatureList holds raw_ptr
  // references to the RuntimeFieldTrialInfo object(s). Declaring these
  // unique_ptrs before ScopedFeatureList ensures they are destructed *after*
  // the FeatureList singleton is torn down, preventing DanglingPtr crash in
  // unittests.
  std::unique_ptr<base::RuntimeFieldTrialInfo> override_info;
  test::ScopedFeatureList scoped_feature_list;
  {
    auto feature_list = std::make_unique<FeatureList>();
    feature_list->EnableRuntimeMutability(
        kRuntimeMutableFeature,
        /*pre_mutation_callback=*/
        base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback(),
        /*post_mutation_callback=*/
        base::FeatureList::OnRuntimeMutableFeatureStateChangedCallback());

    scoped_feature_list.InitWithFeatureList(std::move(feature_list));
  }

  // Apply an inactive runtime override.
  override_info = std::make_unique<base::RuntimeFieldTrialInfo>(
      "TrialA", "GroupA", base::FieldTrialParams(),
      /*overridden_trial=*/nullptr);
  auto update =
      FeatureList::GetInstance()
          ->PrepareRuntimeMutableFeatureStateUpdateForTesting(
              pass_key(), override_info.get(), kRuntimeMutableFeature.name,
              FeatureList::OVERRIDE_DISABLE_FEATURE);
  ASSERT_TRUE(update.has_value());
  update->RunPreMutationCallback();
  update->UpdateState();
  update->RunPostMutationCallback();

  // The runtime override should initially be inactive.
  EXPECT_FALSE(override_info->is_active());

  // Querying without activation should not activate the override.
  FeatureList::OverrideState override_state =
      FeatureList::GetInstance()->GetOverrideStateWithoutActivation(
          kRuntimeMutableFeature, metrics::RuntimeMutableFeaturesHandlerBase::
                                      CreatePassKeyForTesting());
  EXPECT_EQ(FeatureList::OVERRIDE_DISABLE_FEATURE, override_state);
  EXPECT_FALSE(override_info->is_active());

  // Querying with activation (IsEnabled) should activate the override!
  EXPECT_FALSE(FeatureList::IsEnabled(kRuntimeMutableFeature));
  EXPECT_TRUE(override_info->is_active());
}

TEST_F(FeatureListTest,
       RuntimeMutability_GetControllingTrialInfoByFeatureName) {
  int callback_calls = 0;
  RuntimeMutabilityCallbackData callback_data;

  // The destruction order is important here. FeatureList holds raw_ptr
  // references to the RuntimeFieldTrialInfo object(s). Declaring these
  // unique_ptrs before ScopedFeatureList ensures they are destructed *after*
  // the FeatureList singleton is torn down, preventing DanglingPtr crash in
  // unittests.
  std::unique_ptr<base::RuntimeFieldTrialInfo> override_info1;
  std::unique_ptr<base::RuntimeFieldTrialInfo> override_info2;
  test::ScopedFeatureList scoped_feature_list;
  {
    auto feature_list = std::make_unique<FeatureList>();

    FieldTrial* trial =
        FieldTrialList::CreateFieldTrial("StaticStudy", "StaticGroup");
    ASSERT_TRUE(trial);
    feature_list->RegisterFieldTrialOverride(
        "StaticFeature", FeatureList::OVERRIDE_ENABLE_FEATURE, trial);

    FieldTrial* runtime_mutable_static_trial = FieldTrialList::CreateFieldTrial(
        "StaticStudyForRuntimeMutable", "StaticGroup");
    ASSERT_TRUE(runtime_mutable_static_trial);
    feature_list->RegisterFieldTrialOverride(
        kRuntimeMutableFeature3Args.name, FeatureList::OVERRIDE_ENABLE_FEATURE,
        runtime_mutable_static_trial);

    feature_list->EnableRuntimeMutability(
        kRuntimeMutableFeature,
        /*pre_mutation_callback=*/{},
        /*post_mutation_callback=*/
        base::BindRepeating(RuntimeMutabilityCallback,
                            base::Unretained(&callback_calls),
                            base::Unretained(&callback_data)));

    feature_list->EnableRuntimeMutability(
        kRuntimeMutableFeature3Args,
        /*pre_mutation_callback=*/{},
        /*post_mutation_callback=*/
        base::BindRepeating(RuntimeMutabilityCallback,
                            base::Unretained(&callback_calls),
                            base::Unretained(&callback_data)));

    scoped_feature_list.InitWithFeatureList(std::move(feature_list));
  }

  const auto* const feature_list = FeatureList::GetInstance();

  // For a feature with no field trial associated, trial_name should be empty
  // and is_runtime_override should be false.
  auto info = feature_list->GetControllingTrialInfoByFeatureName(
      kFeatureOnByDefault.name);
  EXPECT_TRUE(info.trial_name.empty());
  EXPECT_FALSE(info.is_runtime_override);

  // For a feature with a static field trial associated, trial_name should match
  // the static trial and is_runtime_override should be false.
  info = feature_list->GetControllingTrialInfoByFeatureName("StaticFeature");
  EXPECT_EQ("StaticStudy", info.trial_name);
  EXPECT_FALSE(info.is_runtime_override);

  // For a runtime mutable feature with no static trial associated, before any
  // runtime override is applied, trial_name should be empty and
  // is_runtime_override should be false.
  info = feature_list->GetControllingTrialInfoByFeatureName(
      kRuntimeMutableFeature.name);
  EXPECT_TRUE(info.trial_name.empty());
  EXPECT_FALSE(info.is_runtime_override);

  // For a runtime mutable feature with a static field trial associated, before
  // any runtime override is applied, trial_name should match the static trial
  // and is_runtime_override should be false.
  info = feature_list->GetControllingTrialInfoByFeatureName(
      kRuntimeMutableFeature3Args.name);
  EXPECT_EQ("StaticStudyForRuntimeMutable", info.trial_name);
  EXPECT_FALSE(info.is_runtime_override);

  // Apply runtime overrides to both features.
  override_info1 = std::make_unique<base::RuntimeFieldTrialInfo>(
      "RuntimeStudy1", "RuntimeGroup", base::FieldTrialParams(), nullptr);
  auto update1 =
      FeatureList::GetInstance()
          ->PrepareRuntimeMutableFeatureStateUpdateForTesting(
              pass_key(), override_info1.get(), kRuntimeMutableFeature.name,
              FeatureList::OVERRIDE_DISABLE_FEATURE);
  ASSERT_TRUE(update1.has_value());
  update1->RunPreMutationCallback();
  update1->UpdateState();
  update1->RunPostMutationCallback();
  override_info2 = std::make_unique<base::RuntimeFieldTrialInfo>(
      "RuntimeStudy2", "RuntimeGroup", base::FieldTrialParams(), nullptr);
  auto update2 = FeatureList::GetInstance()
                     ->PrepareRuntimeMutableFeatureStateUpdateForTesting(
                         pass_key(), override_info2.get(),
                         kRuntimeMutableFeature3Args.name,
                         FeatureList::OVERRIDE_DISABLE_FEATURE);
  ASSERT_TRUE(update2.has_value());
  update2->RunPreMutationCallback();
  update2->UpdateState();
  update2->RunPostMutationCallback();

  // Now GetControllingTrialInfoByFeatureName should return the runtime trial
  // name and indicate that it is a runtime override for both features.
  info = feature_list->GetControllingTrialInfoByFeatureName(
      kRuntimeMutableFeature.name);
  EXPECT_EQ("RuntimeStudy1", info.trial_name);
  EXPECT_TRUE(info.is_runtime_override);

  info = feature_list->GetControllingTrialInfoByFeatureName(
      kRuntimeMutableFeature3Args.name);
  EXPECT_EQ("RuntimeStudy2", info.trial_name);
  EXPECT_TRUE(info.is_runtime_override);
}

TEST_F(FeatureListTest, GetFeaturesAssociatedWithTrial) {
  auto feature_list = std::make_unique<FeatureList>();

  // Register some regular features with field trials.
  FieldTrial* trial_a = FieldTrialList::CreateFieldTrial("TrialA", "GroupA");
  ASSERT_TRUE(trial_a);
  feature_list->RegisterFieldTrialOverride(
      "Feature1", FeatureList::OVERRIDE_ENABLE_FEATURE, trial_a);
  feature_list->RegisterFieldTrialOverride(
      "Feature2", FeatureList::OVERRIDE_DISABLE_FEATURE, trial_a);

  // Enable runtime mutability for multiple features (registered out of
  // alphabetical order so multi-element `sorted_unique` construction is
  // exercised on the runtime-override path).
  feature_list->EnableRuntimeMutability(kRuntimeMutableFeature3Args,
                                        /*pre_mutation_callback=*/{},
                                        /*post_mutation_callback=*/{});
  feature_list->EnableRuntimeMutability(kRuntimeMutableFeature,
                                        /*pre_mutation_callback=*/{},
                                        /*post_mutation_callback=*/{});

  // The destruction order is important here. FeatureList holds raw_ptr
  // references to the RuntimeFieldTrialInfo object(s). Declaring these
  // unique_ptrs before ScopedFeatureList ensures they are destructed *after*
  // the FeatureList singleton is torn down, preventing DanglingPtr crash in
  // unittests.
  std::unique_ptr<base::RuntimeFieldTrialInfo> override_info_b;
  test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  const auto* active_feature_list = FeatureList::GetInstance();

  // Test regular field trials.
  base::flat_set<std::string> features_a =
      active_feature_list->GetFeaturesAssociatedWithTrial(
          FeatureList::ControllingTrialInfo{.trial_name = "TrialA",
                                            .is_runtime_override = false});
  EXPECT_EQ(2u, features_a.size());
  EXPECT_TRUE(features_a.contains("Feature1"));
  EXPECT_TRUE(features_a.contains("Feature2"));

  // Check returns empty for runtime query when they are regular trials.
  EXPECT_TRUE(
      active_feature_list
          ->GetFeaturesAssociatedWithTrial(FeatureList::ControllingTrialInfo{
              .trial_name = "TrialA", .is_runtime_override = true})
          .empty());
  // Update both runtime features to trial 'TrialB'.
  override_info_b = std::make_unique<base::RuntimeFieldTrialInfo>(
      "TrialB", "GroupB", base::FieldTrialParams(), nullptr);
  for (const char* feature_name :
       {kRuntimeMutableFeature3Args.name, kRuntimeMutableFeature.name}) {
    auto update_b = FeatureList::GetInstance()
                        ->PrepareRuntimeMutableFeatureStateUpdateForTesting(
                            pass_key(), override_info_b.get(), feature_name,
                            FeatureList::OVERRIDE_DISABLE_FEATURE);
    ASSERT_TRUE(update_b.has_value());
    update_b->RunPreMutationCallback();
    update_b->UpdateState();
    update_b->RunPostMutationCallback();
  }

  // Test runtime field trial overrides.
  base::flat_set<std::string> features_b =
      active_feature_list->GetFeaturesAssociatedWithTrial(
          FeatureList::ControllingTrialInfo{.trial_name = "TrialB",
                                            .is_runtime_override = true});
  EXPECT_EQ(2u, features_b.size());
  EXPECT_TRUE(features_b.contains(kRuntimeMutableFeature.name));
  EXPECT_TRUE(features_b.contains(kRuntimeMutableFeature3Args.name));

  // Check returns empty for regular query when they are runtime trials.
  EXPECT_TRUE(
      active_feature_list
          ->GetFeaturesAssociatedWithTrial(FeatureList::ControllingTrialInfo{
              .trial_name = "TrialB", .is_runtime_override = false})
          .empty());
}

TEST_F(FeatureListTest, GetFeaturesAssociatedWithTrial_MultipleTrials) {
  auto feature_list = std::make_unique<FeatureList>();

  FieldTrial* trial_a = FieldTrialList::CreateFieldTrial("TrialA", "GroupA");
  FieldTrial* trial_b = FieldTrialList::CreateFieldTrial("TrialB", "GroupB");
  feature_list->RegisterFieldTrialOverride(
      "Feature1", FeatureList::OVERRIDE_ENABLE_FEATURE, trial_a);
  feature_list->RegisterFieldTrialOverride(
      "Feature2", FeatureList::OVERRIDE_DISABLE_FEATURE, trial_b);
  feature_list->RegisterFieldTrialOverride(
      "Feature3", FeatureList::OVERRIDE_ENABLE_FEATURE, trial_a);
  // An override with no associated trial.
  feature_list->InitFromCommandLine("Feature4", "");

  test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));
  const auto* active_feature_list = FeatureList::GetInstance();

  EXPECT_EQ(base::flat_set<std::string>({"Feature1", "Feature3"}),
            active_feature_list->GetFeaturesAssociatedWithTrial(
                FeatureList::ControllingTrialInfo{.trial_name = "TrialA"}));
  EXPECT_EQ(base::flat_set<std::string>({"Feature2"}),
            active_feature_list->GetFeaturesAssociatedWithTrial(
                FeatureList::ControllingTrialInfo{.trial_name = "TrialB"}));

  // Repeated lookups return the same results.
  EXPECT_EQ(base::flat_set<std::string>({"Feature1", "Feature3"}),
            active_feature_list->GetFeaturesAssociatedWithTrial(
                FeatureList::ControllingTrialInfo{.trial_name = "TrialA"}));

  // Features without an associated trial are never returned, and unknown or
  // empty trial names return nothing.
  EXPECT_TRUE(
      active_feature_list
          ->GetFeaturesAssociatedWithTrial(
              FeatureList::ControllingTrialInfo{.trial_name = "Unknown"})
          .empty());
  EXPECT_TRUE(active_feature_list
                  ->GetFeaturesAssociatedWithTrial(
                      FeatureList::ControllingTrialInfo{.trial_name = ""})
                  .empty());
}

// Trials associated for reporting purposes are attached to an override entry
// that already exists, so this verifies that the association is still picked
// up by the index built at initialization time.
TEST_F(FeatureListTest, GetFeaturesAssociatedWithTrial_ReportingFieldTrial) {
  auto feature_list = std::make_unique<FeatureList>();
  feature_list->InitFromCommandLine(kFeatureOffByDefaultName, "");

  FieldTrial* trial =
      FieldTrialList::CreateFieldTrial("ReportingTrial", "Group");
  feature_list->AssociateReportingFieldTrial(
      kFeatureOffByDefaultName, FeatureList::OVERRIDE_ENABLE_FEATURE, trial);

  test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  EXPECT_EQ(
      base::flat_set<std::string>({kFeatureOffByDefaultName}),
      FeatureList::GetInstance()->GetFeaturesAssociatedWithTrial(
          FeatureList::ControllingTrialInfo{.trial_name = "ReportingTrial"}));
}

// Replacing an OVERRIDE_USE_DEFAULT entry rewrites its associated trial, so
// this verifies that the index reflects the final association.
TEST_F(FeatureListTest, GetFeaturesAssociatedWithTrial_ReplaceUseDefault) {
  auto feature_list = std::make_unique<FeatureList>();

  FieldTrial* trial1 = FieldTrialList::CreateFieldTrial("Trial1", "Group");
  feature_list->RegisterFieldTrialOverride(
      kFeatureOnByDefaultName, FeatureList::OVERRIDE_USE_DEFAULT, trial1);

  std::vector<FeatureList::FeatureOverrideInfo> overrides;
  overrides.emplace_back(std::cref(kFeatureOnByDefault),
                         FeatureList::OverrideState::OVERRIDE_DISABLE_FEATURE);
  feature_list->RegisterExtraFeatureOverrides(
      std::move(overrides), /*replace_use_default_overrides=*/true);

  test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  // The replacement passed a null trial, so the existing trial is kept.
  EXPECT_EQ(base::flat_set<std::string>({kFeatureOnByDefaultName}),
            FeatureList::GetInstance()->GetFeaturesAssociatedWithTrial(
                FeatureList::ControllingTrialInfo{.trial_name = "Trial1"}));
}

TEST_F(FeatureListTest,
       RegisterExtraFeatureOverrides_ReplaceUseDefaultWithNullTrial) {
  auto feature_list = std::make_unique<FeatureList>();

  // Register an OVERRIDE_USE_DEFAULT entry without an associated FieldTrial.
  feature_list->InitFromCommandLine("*FeatureOnByDefault", "");

  std::vector<FeatureList::FeatureOverrideInfo> overrides;
  overrides.emplace_back(std::cref(kFeatureOnByDefault),
                         FeatureList::OverrideState::OVERRIDE_DISABLE_FEATURE);
  feature_list->RegisterExtraFeatureOverrides(
      std::move(overrides), /*replace_use_default_overrides=*/true);

  test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  EXPECT_FALSE(FeatureList::IsEnabled(kFeatureOnByDefault));
  EXPECT_EQ(nullptr, FeatureList::GetFieldTrial(kFeatureOnByDefault));
}

TEST_F(FeatureListTest, RuntimeMutableFeatureUpdate_MoveSemantics) {
  int pre_calls = 0;
  RuntimeMutabilityCallbackData pre_data;
  int post_calls = 0;
  RuntimeMutabilityCallbackData post_data;

  // The destruction order is important here. FeatureList holds raw_ptr
  // references to the RuntimeFieldTrialInfo object(s). Declaring these
  // unique_ptrs before ScopedFeatureList ensures they are destructed *after*
  // the FeatureList singleton is torn down, preventing DanglingPtr crash in
  // unittests.
  std::unique_ptr<base::RuntimeFieldTrialInfo> override_info;
  std::unique_ptr<base::RuntimeFieldTrialInfo> dest_override_info;
  test::ScopedFeatureList scoped_feature_list;
  {
    auto feature_list = std::make_unique<FeatureList>();
    feature_list->EnableRuntimeMutability(
        kRuntimeMutableFeature,
        base::BindRepeating(RuntimeMutabilityCallback,
                            base::Unretained(&pre_calls),
                            base::Unretained(&pre_data)),
        base::BindRepeating(RuntimeMutabilityCallback,
                            base::Unretained(&post_calls),
                            base::Unretained(&post_data)));
    scoped_feature_list.InitWithFeatureList(std::move(feature_list));
  }

  // Prepare an initial update and leave it unexecuted.
  override_info = std::make_unique<base::RuntimeFieldTrialInfo>(
      "TrialA", "GroupA", base::FieldTrialParams(), nullptr);
  auto update =
      FeatureList::GetInstance()
          ->PrepareRuntimeMutableFeatureStateUpdateForTesting(
              pass_key(), override_info.get(), kRuntimeMutableFeature.name,
              FeatureList::OVERRIDE_DISABLE_FEATURE);
  ASSERT_TRUE(update.has_value());

  // Test move construction.
  FeatureList::RuntimeMutableFeatureUpdate moved_update(std::move(*update));

  // Prepare a second update and execute it to completion so it is in a valid
  // state (kPostMutationRun) to be overwritten by move assignment.
  dest_override_info = std::make_unique<base::RuntimeFieldTrialInfo>(
      "TrialB", "GroupB", base::FieldTrialParams(), nullptr);
  auto update_dest =
      FeatureList::GetInstance()
          ->PrepareRuntimeMutableFeatureStateUpdateForTesting(
              pass_key(), dest_override_info.get(), kRuntimeMutableFeature.name,
              FeatureList::OVERRIDE_DISABLE_FEATURE);
  ASSERT_TRUE(update_dest.has_value());
  update_dest->RunPreMutationCallback();
  update_dest->UpdateState();
  update_dest->RunPostMutationCallback();
  EXPECT_EQ(1, pre_calls);
  EXPECT_EQ(1, post_calls);

  // Test move assignment.
  *update_dest = std::move(moved_update);

  update_dest->RunPreMutationCallback();
  EXPECT_EQ(2, pre_calls);

  update_dest->UpdateState();
  EXPECT_FALSE(FeatureList::IsEnabled(kRuntimeMutableFeature));

  update_dest->RunPostMutationCallback();
  EXPECT_EQ(2, post_calls);
}

TEST_F(FeatureListTest,
       RuntimeMutableFeatureUpdate_DestructionInInitialState_Succeeds) {
  // The destruction order is important here. FeatureList holds raw_ptr
  // references to the RuntimeFieldTrialInfo object(s). Declaring these
  // unique_ptrs before ScopedFeatureList ensures they are destructed *after*
  // the FeatureList singleton is torn down, preventing DanglingPtr crash in
  // unittests.
  std::unique_ptr<base::RuntimeFieldTrialInfo> override_info;
  test::ScopedFeatureList scoped_feature_list;
  {
    auto feature_list = std::make_unique<FeatureList>();
    feature_list->EnableRuntimeMutability(kRuntimeMutableFeature,
                                          /*pre_mutation_callback=*/{},
                                          /*post_mutation_callback=*/{});
    scoped_feature_list.InitWithFeatureList(std::move(feature_list));
  }

  // Destroying the update object in initial state without running any phases
  {
    override_info = std::make_unique<base::RuntimeFieldTrialInfo>(
        "TrialA", "GroupA", base::FieldTrialParams(), nullptr);
    auto update =
        FeatureList::GetInstance()
            ->PrepareRuntimeMutableFeatureStateUpdateForTesting(
                pass_key(), override_info.get(), kRuntimeMutableFeature.name,
                FeatureList::OVERRIDE_DISABLE_FEATURE);
    ASSERT_TRUE(update.has_value());
  }
}

#if defined(GTEST_HAS_DEATH_TEST)
TEST_F(FeatureListTest,
       RuntimeMutableFeatureUpdate_UpdateStateBeforePreMutation_DeathTest) {
  // The destruction order is important here. FeatureList holds raw_ptr
  // references to the RuntimeFieldTrialInfo object(s). Declaring these
  // unique_ptrs before ScopedFeatureList ensures they are destructed *after*
  // the FeatureList singleton is torn down, preventing DanglingPtr crash in
  // unittests.
  std::unique_ptr<base::RuntimeFieldTrialInfo> override_info;
  test::ScopedFeatureList scoped_feature_list;
  {
    auto feature_list = std::make_unique<FeatureList>();
    feature_list->EnableRuntimeMutability(kRuntimeMutableFeature,
                                          /*pre_mutation_callback=*/{},
                                          /*post_mutation_callback=*/{});
    scoped_feature_list.InitWithFeatureList(std::move(feature_list));
  }

  // Calling UpdateState() without RunPreMutationCallback() should CHECK fail.
  EXPECT_DEATH_IF_SUPPORTED(
      {
        override_info = std::make_unique<base::RuntimeFieldTrialInfo>(
            "TrialA", "GroupA", base::FieldTrialParams(), nullptr);
        auto update = FeatureList::GetInstance()
                          ->PrepareRuntimeMutableFeatureStateUpdateForTesting(
                              pass_key(), override_info.get(),
                              kRuntimeMutableFeature.name,
                              FeatureList::OVERRIDE_DISABLE_FEATURE);
        ASSERT_TRUE(update.has_value());
        update->UpdateState();
      },
      "");
}
#endif  // defined(GTEST_HAS_DEATH_TEST)

#if defined(GTEST_HAS_DEATH_TEST)
TEST_F(FeatureListTest,
       RuntimeMutableFeatureUpdate_PostMutationBeforeUpdateState_DeathTest) {
  // The destruction order is important here. FeatureList holds raw_ptr
  // references to the RuntimeFieldTrialInfo object(s). Declaring these
  // unique_ptrs before ScopedFeatureList ensures they are destructed *after*
  // the FeatureList singleton is torn down, preventing DanglingPtr crash in
  // unittests.
  std::unique_ptr<base::RuntimeFieldTrialInfo> override_info;
  test::ScopedFeatureList scoped_feature_list;
  {
    auto feature_list = std::make_unique<FeatureList>();
    feature_list->EnableRuntimeMutability(kRuntimeMutableFeature,
                                          /*pre_mutation_callback=*/{},
                                          /*post_mutation_callback=*/{});
    scoped_feature_list.InitWithFeatureList(std::move(feature_list));
  }

  // Calling RunPostMutationCallback() without UpdateState() should CHECK fail.
  EXPECT_DEATH_IF_SUPPORTED(
      {
        override_info = std::make_unique<base::RuntimeFieldTrialInfo>(
            "TrialA", "GroupA", base::FieldTrialParams(), nullptr);
        auto update = FeatureList::GetInstance()
                          ->PrepareRuntimeMutableFeatureStateUpdateForTesting(
                              pass_key(), override_info.get(),
                              kRuntimeMutableFeature.name,
                              FeatureList::OVERRIDE_DISABLE_FEATURE);
        ASSERT_TRUE(update.has_value());
        update->RunPreMutationCallback();
        update->RunPostMutationCallback();
      },
      "");
}
#endif  // defined(GTEST_HAS_DEATH_TEST)

#if defined(GTEST_HAS_DEATH_TEST)
TEST_F(FeatureListTest,
       RuntimeMutableFeatureUpdate_IncompleteExecution_DeathTest) {
  // The destruction order is important here. FeatureList holds raw_ptr
  // references to the RuntimeFieldTrialInfo object(s). Declaring these
  // unique_ptrs before ScopedFeatureList ensures they are destructed *after*
  // the FeatureList singleton is torn down, preventing DanglingPtr crash in
  // unittests.
  std::unique_ptr<base::RuntimeFieldTrialInfo> override_info;
  test::ScopedFeatureList scoped_feature_list;
  {
    auto feature_list = std::make_unique<FeatureList>();
    feature_list->EnableRuntimeMutability(kRuntimeMutableFeature,
                                          /*pre_mutation_callback=*/{},
                                          /*post_mutation_callback=*/{});
    scoped_feature_list.InitWithFeatureList(std::move(feature_list));
  }

  // Destroying the update object after starting the sequence without completing
  // it should CHECK fail in the destructor.
  EXPECT_DEATH_IF_SUPPORTED(
      {
        override_info = std::make_unique<base::RuntimeFieldTrialInfo>(
            "TrialA", "GroupA", base::FieldTrialParams(), nullptr);
        auto update = FeatureList::GetInstance()
                          ->PrepareRuntimeMutableFeatureStateUpdateForTesting(
                              pass_key(), override_info.get(),
                              kRuntimeMutableFeature.name,
                              FeatureList::OVERRIDE_DISABLE_FEATURE);
        ASSERT_TRUE(update.has_value());
        update->RunPreMutationCallback();
      },
      "");
}

TEST_F(FeatureListDeathTest, RuntimeMutableOffSequenceAccessCheckFails) {
  class RunCallbackThread final : public SimpleThread {
   public:
    explicit RunCallbackThread(OnceClosure callback)
        : SimpleThread("RunCallbackThread"), callback_(std::move(callback)) {}

   private:
    void Run() override { std::move(callback_).Run(); }
    OnceClosure callback_;
  };
  auto run_on_background_thread = [](OnceClosure callback) {
    RunCallbackThread thread(std::move(callback));
    thread.Start();
    thread.Join();
  };

  auto override_info = std::make_unique<base::RuntimeFieldTrialInfo>(
      "TrialA", "GroupA", base::FieldTrialParams(), nullptr);
  test::ScopedFeatureList scoped_feature_list;
  {
    auto feature_list = std::make_unique<FeatureList>();
    feature_list->EnableRuntimeMutability(kRuntimeMutableFeature,
                                          /*pre_mutation_callback=*/{},
                                          /*post_mutation_callback=*/{});
    scoped_feature_list.InitWithFeatureList(std::move(feature_list));
  }

  // Querying a runtime-mutable feature off the main sequence must CHECK fail
  // even in release builds.
  EXPECT_CHECK_DEATH_WITH(
      {
        run_on_background_thread(BindLambdaForTesting(
            [] { (void)FeatureList::IsEnabled(kRuntimeMutableFeature); }));
      },
      "CalledOnValidSequence");

  // Preparing or applying a runtime-mutable update off the main sequence must
  // CHECK fail across all update stages.
  EXPECT_CHECK_DEATH_WITH(
      {
        run_on_background_thread(BindLambdaForTesting([&] {
          (void)FeatureList::GetInstance()
              ->PrepareRuntimeMutableFeatureStateUpdateForTesting(
                  pass_key(), override_info.get(), kRuntimeMutableFeature.name,
                  FeatureList::OVERRIDE_DISABLE_FEATURE);
        }));
      },
      "CalledOnValidSequence");

  EXPECT_CHECK_DEATH_WITH(
      {
        std::optional<FeatureList::RuntimeMutableFeatureUpdate> update =
            FeatureList::GetInstance()
                ->PrepareRuntimeMutableFeatureStateUpdateForTesting(
                    pass_key(), override_info.get(),
                    kRuntimeMutableFeature.name,
                    FeatureList::OVERRIDE_DISABLE_FEATURE);
        ASSERT_TRUE(update.has_value());
        run_on_background_thread(
            BindLambdaForTesting([&] { update->RunPreMutationCallback(); }));
        // Complete remaining stages so `~RuntimeMutableFeatureUpdate()` does
        // not mask a missing sequence CHECK on builds without CHECK streams.
        update->UpdateState();
        update->RunPostMutationCallback();
      },
      "CalledOnValidSequence");

  EXPECT_CHECK_DEATH_WITH(
      {
        std::optional<FeatureList::RuntimeMutableFeatureUpdate> update =
            FeatureList::GetInstance()
                ->PrepareRuntimeMutableFeatureStateUpdateForTesting(
                    pass_key(), override_info.get(),
                    kRuntimeMutableFeature.name,
                    FeatureList::OVERRIDE_DISABLE_FEATURE);
        ASSERT_TRUE(update.has_value());
        update->RunPreMutationCallback();
        run_on_background_thread(
            BindLambdaForTesting([&] { update->UpdateState(); }));
        // Complete remaining stage so `~RuntimeMutableFeatureUpdate()` does not
        // mask a missing sequence CHECK on builds without CHECK streams.
        update->RunPostMutationCallback();
      },
      "CalledOnValidSequence");

  EXPECT_CHECK_DEATH_WITH(
      {
        std::optional<FeatureList::RuntimeMutableFeatureUpdate> update =
            FeatureList::GetInstance()
                ->PrepareRuntimeMutableFeatureStateUpdateForTesting(
                    pass_key(), override_info.get(),
                    kRuntimeMutableFeature.name,
                    FeatureList::OVERRIDE_DISABLE_FEATURE);
        ASSERT_TRUE(update.has_value());
        update->RunPreMutationCallback();
        update->UpdateState();
        run_on_background_thread(
            BindLambdaForTesting([&] { update->RunPostMutationCallback(); }));
      },
      "CalledOnValidSequence");

  // Querying runtime-mutable metadata off the main sequence must CHECK fail.
  EXPECT_CHECK_DEATH_WITH(
      {
        run_on_background_thread(BindLambdaForTesting([] {
          (void)FeatureList::GetInstance()
              ->GetAssociatedRuntimeFieldTrialOverrideInfoByFeatureName(
                  kRuntimeMutableFeature.name);
        }));
      },
      "CalledOnValidSequence");
}
#endif  // defined(GTEST_HAS_DEATH_TEST)

TEST_F(FeatureListTest, ForEachRuntimeMutableFeatureOverrideAndTestHelper) {
  auto override_info = std::make_unique<base::RuntimeFieldTrialInfo>(
      "TrialIter", "GroupIter", base::FieldTrialParams(), nullptr);
  test::ScopedFeatureList scoped_feature_list;
  {
    auto feature_list = std::make_unique<FeatureList>();
    feature_list->EnableRuntimeMutability(kRuntimeMutableFeature,
                                          /*pre_mutation_callback=*/{},
                                          /*post_mutation_callback=*/{});
    scoped_feature_list.InitWithFeatureList(std::move(feature_list));
  }

  int visited = 0;
  FeatureList::GetInstance()->ForEachRuntimeMutableFeatureOverride(
      [&](std::string_view, const RuntimeFieldTrialInfo&,
          FeatureList::OverrideState) { ++visited; });
  EXPECT_EQ(0, visited);

  test::ScopedFeatureList::UpdateRuntimeMutableFeatureStateForTesting(
      override_info.get(), kRuntimeMutableFeature.name,
      FeatureList::OVERRIDE_DISABLE_FEATURE);

  std::string seen_feature;
  std::string seen_trial;
  FeatureList::OverrideState seen_state = FeatureList::OVERRIDE_USE_DEFAULT;
  FeatureList::GetInstance()->ForEachRuntimeMutableFeatureOverride(
      [&](std::string_view feature_name, const RuntimeFieldTrialInfo& info,
          FeatureList::OverrideState state) {
        ++visited;
        seen_feature = std::string(feature_name);
        seen_trial = info.trial_name();
        seen_state = state;
      });
  EXPECT_EQ(1, visited);
  EXPECT_EQ(kRuntimeMutableFeature.name, seen_feature);
  EXPECT_EQ("TrialIter", seen_trial);
  EXPECT_EQ(FeatureList::OVERRIDE_DISABLE_FEATURE, seen_state);
}

TEST_F(FeatureListTest,
       PrepareRuntimeMutableFeatureStateUpdate_ChildProcessOverload) {
  auto override_info_1 = std::make_unique<base::RuntimeFieldTrialInfo>(
      "ChildTrial1", "Group1", base::FieldTrialParams(), nullptr);
  auto override_info_2 = std::make_unique<base::RuntimeFieldTrialInfo>(
      "ChildTrial2", "Group2", base::FieldTrialParams(), nullptr);

  int pre_callbacks = 0;
  int post_callbacks = 0;
  test::ScopedFeatureList scoped_feature_list;
  {
    auto feature_list = std::make_unique<FeatureList>();
    feature_list->InitFromCommandLine(kFeatureOffByDefaultName, "");
    feature_list->EnableRuntimeMutability(
        kRuntimeMutableFeature,
        base::BindRepeating(
            [](int* count, std::reference_wrapper<const Feature> /*feature*/,
               std::string_view /*trial_name*/, std::string_view /*group_name*/,
               bool /*old_is_enabled*/,
               bool /*new_is_enabled*/) { ++(*count); },
            base::Unretained(&pre_callbacks)),
        base::BindRepeating(
            [](int* count, std::reference_wrapper<const Feature> /*feature*/,
               std::string_view /*trial_name*/, std::string_view /*group_name*/,
               bool /*old_is_enabled*/,
               bool /*new_is_enabled*/) { ++(*count); },
            base::Unretained(&post_callbacks)));
    scoped_feature_list.InitWithFeatureList(std::move(feature_list));
  }

  HistogramTester histogram_tester;
  auto pass_key = []() {
    return variations::ChildProcessFieldTrialSyncer::CreatePassKeyForTesting();
  };

  // Failure paths (unregistered feature and command-line overridden feature)
  // return std::nullopt without recording browser-only histograms.
  EXPECT_FALSE(FeatureList::GetInstance()
                   ->PrepareRuntimeMutableFeatureStateUpdate(
                       pass_key(), override_info_1.get(), "UnknownFeature",
                       FeatureList::OVERRIDE_DISABLE_FEATURE,
                       /*run_callbacks=*/true)
                   .has_value());
  EXPECT_FALSE(FeatureList::GetInstance()
                   ->PrepareRuntimeMutableFeatureStateUpdate(
                       pass_key(), override_info_1.get(),
                       kFeatureOffByDefaultName,
                       FeatureList::OVERRIDE_DISABLE_FEATURE,
                       /*run_callbacks=*/true)
                   .has_value());

  // `run_callbacks = false` updates feature state while suppressing callbacks
  // and skipping browser-only histograms.
  auto startup_update =
      FeatureList::GetInstance()->PrepareRuntimeMutableFeatureStateUpdate(
          pass_key(), override_info_1.get(), kRuntimeMutableFeature.name,
          FeatureList::OVERRIDE_DISABLE_FEATURE, /*run_callbacks=*/false);
  ASSERT_TRUE(startup_update.has_value());
  startup_update->RunPreMutationCallback();
  startup_update->UpdateState();
  startup_update->RunPostMutationCallback();
  EXPECT_FALSE(FeatureList::IsEnabled(kRuntimeMutableFeature));
  EXPECT_EQ(pre_callbacks, 0);
  EXPECT_EQ(post_callbacks, 0);

  // `skip_if_unchanged = true` returns std::nullopt when both `override_info`
  // and `override_state` are unchanged.
  EXPECT_FALSE(FeatureList::GetInstance()
                   ->PrepareRuntimeMutableFeatureStateUpdate(
                       pass_key(), override_info_1.get(),
                       kRuntimeMutableFeature.name,
                       FeatureList::OVERRIDE_DISABLE_FEATURE,
                       /*run_callbacks=*/true)
                   .has_value());

  // Changing `override_info` or `override_state` prepares an update and runs
  // callbacks when `run_callbacks = true`, still without recording histograms.
  auto state_update =
      FeatureList::GetInstance()->PrepareRuntimeMutableFeatureStateUpdate(
          pass_key(), override_info_1.get(), kRuntimeMutableFeature.name,
          FeatureList::OVERRIDE_ENABLE_FEATURE, /*run_callbacks=*/true);
  ASSERT_TRUE(state_update.has_value());
  state_update->RunPreMutationCallback();
  state_update->UpdateState();
  state_update->RunPostMutationCallback();
  EXPECT_TRUE(FeatureList::IsEnabled(kRuntimeMutableFeature));
  EXPECT_EQ(pre_callbacks, 1);
  EXPECT_EQ(post_callbacks, 1);

  auto info_update =
      FeatureList::GetInstance()->PrepareRuntimeMutableFeatureStateUpdate(
          pass_key(), override_info_2.get(), kRuntimeMutableFeature.name,
          FeatureList::OVERRIDE_ENABLE_FEATURE, /*run_callbacks=*/true);
  ASSERT_TRUE(info_update.has_value());
  info_update->RunPreMutationCallback();
  info_update->UpdateState();
  info_update->RunPostMutationCallback();
  EXPECT_EQ(pre_callbacks, 2);
  EXPECT_EQ(post_callbacks, 2);

  histogram_tester.ExpectTotalCount("Variations.RuntimeMutability.Result", 0);
  histogram_tester.ExpectTotalCount(
      "Variations.RuntimeMutability.Error.FeatureName", 0);
}

}  // namespace base
