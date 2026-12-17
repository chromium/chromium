// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/search_engines/search_engine_choice/search_engine_choice_service.h"

#include <algorithm>
#include <memory>
#include <string_view>
#include <vector>

#include "base/check_deref.h"
#include "base/command_line.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/feature_list.h"
#include "base/functional/callback_helpers.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/test/bind.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/version.h"
#include "build/build_config.h"
#include "components/country_codes/country_codes.h"
#include "components/metrics/metrics_pref_names.h"
#include "components/policy/core/common/mock_policy_service.h"
#include "components/policy/core/common/policy_namespace.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/policy_constants.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/testing_pref_service.h"
#include "components/regional_capabilities/program_settings.h"
#include "components/regional_capabilities/regional_capabilities_metrics.h"
#include "components/regional_capabilities/regional_capabilities_service.h"
#include "components/regional_capabilities/regional_capabilities_switches.h"
#include "components/regional_capabilities/regional_capabilities_test_utils.h"
#include "components/search_engines/choice_made_location.h"
#include "components/search_engines/default_search_manager.h"
#include "components/search_engines/search_engine_choice/buildflags.h"
#include "components/search_engines/search_engine_choice/choice_completion_metadata_store.h"
#include "components/search_engines/search_engine_choice/search_engine_choice_metrics_service_accessor.h"
#include "components/search_engines/search_engine_choice/search_engine_choice_service_test_base.h"
#include "components/search_engines/search_engine_choice/search_engine_choice_switches.h"
#include "components/search_engines/search_engine_choice/search_engine_choice_utils.h"
#include "components/search_engines/search_engine_type.h"
#include "components/search_engines/search_engines_pref_names.h"
#include "components/search_engines/search_engines_switches.h"
#include "components/search_engines/search_engines_test_environment.h"
#include "components/search_engines/search_engines_test_util.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_data_util.h"
#include "components/search_engines/template_url_prepopulate_data.h"
#include "components/search_engines/template_url_prepopulate_data_resolver.h"
#include "components/search_engines/template_url_service.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "components/version_info/version_info.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/search_engines_data/resources/definitions/prepopulated_engines.h"

using ::country_codes::CountryId;
using ::regional_capabilities::CheckHistogramExpectation;
using ::regional_capabilities::ExpectHistogramBucket;
using ::regional_capabilities::ExpectHistogramNever;
using ::regional_capabilities::FunnelStage;
using ::regional_capabilities::HistogramExpectation;
using ::regional_capabilities::SearchEngineChoiceScreenConditions;
using ::search_engines::RepromptResult;
using ::search_engines::SearchEngineChoiceWipeReason;
using ::testing::NiceMock;

namespace search_engines {
namespace {

const CountryId kBelgiumCountryId = CountryId("BE");
constexpr CountryId kJapanCountryId = CountryId("JP");

// Mirrors the Taiyaki program attributes needed by cross-platform tests, since
// `GetSettingsForProgram(Program::kTaiyaki)` is restricted to iOS and Android.
constexpr regional_capabilities::ProgramSettings kTaiyakiSettings{
    .program = regional_capabilities::Program::kTaiyaki,
    .selection_from_settings_counts_as_choice_screen_choice = false,
    .choice_screen_eligibility_config =
        regional_capabilities::ChoiceScreenEligibilityConfig{
            .should_preserve_imported_choice = true,
        },
};

#if BUILDFLAG(CHOICE_SCREEN_IN_CHROME)
constexpr CountryId kUnitedKingdomCountryId("GB");
#endif

// Checks for the given histogram name and the Profile1 variant.
template <typename T>
void ExpectHistogramsSampleCount(const base::HistogramTester& histogram_tester,
                                 const std::string& base_histogram_name,
                                 T sample,
                                 int expected_count,
                                 const base::Location& location = FROM_HERE) {
  histogram_tester.ExpectUniqueSample(base_histogram_name, sample,
                                      expected_count, location);

  std::string profile1_name = base::StrCat({base_histogram_name, ".Profile1"});
  histogram_tester.ExpectUniqueSample(profile1_name, sample, expected_count,
                                      location);
}

}  // namespace

class SearchEngineChoiceServiceTest : public SearchEngineChoiceServiceTestBase {
 protected:
  void SetUp() override {
    SearchEngineChoiceServiceTestBase::SetUp();
    // TODO(crbug.com/570916277): use better plumbing than empty data.
    // Empty (default) value for this pref is equivalent to a situation where
    // the prefs were just reset by anti-tampering mechanisms. Any value
    // (including empty) is valid, untampered state.
    pref_service()->SetDict(
        DefaultSearchManager::kDefaultSearchProviderDataPrefName,
        base::DictValue());
  }
};

#if !BUILDFLAG(IS_IOS) && !BUILDFLAG(IS_ANDROID)
TEST_F(SearchEngineChoiceServiceTest, GuestSessionDsePropagation) {
  InitService({.force_reset = true,
               .is_profile_eligible_for_dse_guest_propagation = true});

  EXPECT_FALSE(local_state().HasPrefPath(
      prefs::kDefaultSearchProviderGuestModePrepopulatedId));
  EXPECT_FALSE(search_engine_choice_service()
                   .GetSavedSearchEngineBetweenGuestSessions()
                   .has_value());

  constexpr int prepopulated_id = 1;
  search_engine_choice_service().SetSavedSearchEngineBetweenGuestSessions(
      prepopulated_id);
  EXPECT_EQ(local_state().GetInt64(
                prefs::kDefaultSearchProviderGuestModePrepopulatedId),
            prepopulated_id);
  EXPECT_EQ(
      search_engine_choice_service().GetSavedSearchEngineBetweenGuestSessions(),
      prepopulated_id);

  // The guest DSE is not propagated to services that are not guest profiles.
  InitService({.force_reset = true,
               .is_profile_eligible_for_dse_guest_propagation = false});
  EXPECT_FALSE(search_engine_choice_service()
                   .GetSavedSearchEngineBetweenGuestSessions()
                   .has_value());

  // A new guest service propagates the DSE.
  InitService({.force_reset = true,
               .is_profile_eligible_for_dse_guest_propagation = true});
  EXPECT_EQ(
      search_engine_choice_service().GetSavedSearchEngineBetweenGuestSessions(),
      prepopulated_id);
}

TEST_F(SearchEngineChoiceServiceTest,
       UpdatesDefaultSearchEngineManagerForGuestMode) {
  InitService({.force_reset = true,
               .is_profile_eligible_for_dse_guest_propagation = true});

  DefaultSearchManager manager(pref_service(), &search_engine_choice_service(),
                               prepopulate_data_resolver(),
                               base::NullCallback());
  DefaultSearchManager::Source source;
  EXPECT_EQ(manager.GetDefaultSearchEngine(&source)->prepopulate_id, 1);
  EXPECT_EQ(source, DefaultSearchManager::Source::FROM_FALLBACK);

  // Test the changes in the SearchEngineChoiceService propagate to the DSE
  // manager.
  search_engine_choice_service().SetSavedSearchEngineBetweenGuestSessions(2);
  EXPECT_EQ(manager.GetDefaultSearchEngine(&source)->prepopulate_id, 2);
  EXPECT_EQ(source, DefaultSearchManager::Source::FROM_FALLBACK);
}
#endif

TEST_F(SearchEngineChoiceServiceTest, PreserveImportedChoice) {
  base::CommandLine::ForCurrentProcess()->RemoveSwitch(
      switches::kSearchEngineChoiceCountry);

#if !BUILDFLAG(IS_IOS)
  base::test::ScopedFeatureList scoped_feature_list{
      switches::kInvalidateSearchEngineChoiceOnDeviceRestoreDetection};
#endif

  InitServiceArgs args = {
      .force_reset = true,
      .choice_predates_restore = true,
  };

  {
    // 1. Get environment to set up DSE pref.
    GetOrInitEnvironment(args);

    // Set default search provider (sets DSE pref)
    std::unique_ptr<TemplateURLData> data =
        TemplateURLDataFromPrepopulatedEngine(
            TemplateURLPrepopulateData::google);
    auto template_url = std::make_unique<TemplateURL>(*data);
    template_url_service().SetUserSelectedDefaultSearchProvider(
        template_url.get(), ChoiceMadeLocation::kChoiceScreen);

    ResetServices();
  }

  // 2. Recreate environment. Services are lazy again.
  GetOrInitEnvironment(args);

  // 3. Setup custom ProgramSettings to preserve imported choice.
  // This must be done before search_engine_choice_service() is created.
  regional_capabilities::ProgramSettings custom_settings{
      .program = regional_capabilities::Program::kWaffle,
      .choice_screen_eligibility_config =
          regional_capabilities::ChoiceScreenEligibilityConfig{
              .should_preserve_imported_choice = true,  // PRESERVE!
          },
  };
  regional_capabilities_service().SetCacheForTesting(
      country_codes::CountryId("BE"), custom_settings);

  // 4. Set pre-existing choice metadata (predates restore)
  // We overwrite the metadata set by SetUserSelectedDefaultSearchProvider in
  // step 1.
  ChoiceCompletionMetadataStore(*pref_service())
      .SetMetadata({base::Time::Now() - base::Days(1), base::Version("1.0.0.0"),
                    regional_capabilities::SerializeProgram(
                        regional_capabilities::Program::kWaffle)});

  // 5. Initialize choice service (runs Init()).
  search_engine_choice_service();

  // 6. Verify that the pre-restore choice is preserved as imported under the
  // custom settings.
  EXPECT_EQ(
      search_engine_choice_service().EvaluateSearchProviderChoiceForTesting(
          template_url_service()),
      SearchEngineChoiceService::ChoiceStatus::kValidAndImported);
  SearchEngineChoiceScreenConditions expected_condition =
#if !BUILDFLAG(CHOICE_SCREEN_IN_CHROME)
      SearchEngineChoiceScreenConditions::kUnsupportedBrowserType;
#else
      SearchEngineChoiceScreenConditions::kAlreadyCompletedImported;
#endif

  EXPECT_EQ(search_engine_choice_service().GetStaticChoiceScreenConditions(
                policy_service(), template_url_service()),
            expected_condition);

  EXPECT_EQ(
      search_engine_choice_service().GetDynamicChoiceScreenConditions(
          template_url_service(), {.allow_unknown_current_location = false}),
      expected_condition);
}

class SearchEngineChoiceServiceImportedChoiceTest
    : public SearchEngineChoiceServiceTest {
 protected:
  ChoiceCompletionMetadata InitWithImportedChoice(
      CountryId country_id,
      const regional_capabilities::ProgramSettings& active_settings,
      regional_capabilities::Program stored_program) {
    base::CommandLine::ForCurrentProcess()->RemoveSwitch(
        switches::kSearchEngineChoiceCountry);
    GetOrInitEnvironment(
        {.force_reset = true, .choice_predates_restore = true});
    regional_capabilities_service().SetCacheForTesting(country_id,
                                                       active_settings);
    const ChoiceCompletionMetadata metadata{
        .timestamp = base::Time::FromSecondsSinceUnixEpoch(1000),
        .version = base::Version("1.0.0.0"),
        .serialized_program =
            regional_capabilities::SerializeProgram(stored_program),
    };
    ChoiceCompletionMetadataStore(*pref_service()).SetMetadata(metadata);
    return metadata;
  }

 private:
#if !BUILDFLAG(IS_IOS)
  base::test::ScopedFeatureList scoped_feature_list_{
      switches::kInvalidateSearchEngineChoiceOnDeviceRestoreDetection};
#endif
};

TEST_F(SearchEngineChoiceServiceImportedChoiceTest,
       RecordChoiceMade_PreservesImportedChoiceWhenConfigured) {
  const ChoiceCompletionMetadata initial_metadata =
      InitWithImportedChoice(kJapanCountryId, kTaiyakiSettings,
                             regional_capabilities::Program::kTaiyaki);
  ASSERT_EQ(
      search_engine_choice_service().EvaluateSearchProviderChoiceForTesting(
          template_url_service()),
      SearchEngineChoiceService::ChoiceStatus::kValidAndImported);

  search_engine_choice_service().RecordChoiceMade(
      ChoiceMadeLocation::kSearchEngineSettings, &template_url_service());

  ChoiceCompletionMetadataOrError stored_metadata =
      ChoiceCompletionMetadataStore(*pref_service()).GetLatestMetadata();
  ASSERT_TRUE(stored_metadata.has_value());
  EXPECT_EQ(stored_metadata->timestamp, initial_metadata.timestamp);
  EXPECT_EQ(stored_metadata->version, initial_metadata.version);
  EXPECT_EQ(stored_metadata->serialized_program,
            initial_metadata.serialized_program);
  histogram_tester_.ExpectTotalCount(kSearchEngineChoiceWipeReasonHistogram, 0);
}

TEST_F(SearchEngineChoiceServiceImportedChoiceTest,
       RecordChoiceMade_WipesImportedChoiceFromOtherProgram) {
  base::test::ScopedFeatureList disable_remember_completions;
  disable_remember_completions.InitAndDisableFeature(
      switches::kRememberChoiceCompletionsInOtherRegions);

  InitWithImportedChoice(kJapanCountryId, kTaiyakiSettings,
                         regional_capabilities::Program::kWaffle);
  ASSERT_EQ(
      search_engine_choice_service().EvaluateSearchProviderChoiceForTesting(
          template_url_service()),
      SearchEngineChoiceService::ChoiceStatus::kNotMade);

  base::HistogramTester scoped_histogram_tester;
  search_engine_choice_service().RecordChoiceMade(
      ChoiceMadeLocation::kSearchEngineSettings, &template_url_service());

  scoped_histogram_tester.ExpectUniqueSample(
      kSearchEngineChoiceWipeReasonHistogram,
      SearchEngineChoiceWipeReason::kProgramChanged, 1);
  scoped_histogram_tester.ExpectUniqueSample(
      "RegionalCapabilities.Debug.ProgramSpecificExclusion",
      regional_capabilities::ProgramSpecificExclusion::
          kNotRecordingChoiceFromSettings,
      1);
  EXPECT_EQ(ChoiceCompletionMetadataStore(*pref_service()).GetLatestMetadata(),
            base::unexpected(ChoiceCompletionMetadata::ParseError::kAbsent));
}

TEST_F(SearchEngineChoiceServiceImportedChoiceTest,
       RecordChoiceMade_WipesImportedChoiceWhenNotPreserved) {
  const ChoiceCompletionMetadata initial_metadata =
      InitWithImportedChoice(kBelgiumCountryId,
                             regional_capabilities::GetSettingsForProgram(
                                 regional_capabilities::Program::kWaffle),
                             regional_capabilities::Program::kWaffle);
  ASSERT_EQ(
      search_engine_choice_service().EvaluateSearchProviderChoiceForTesting(
          template_url_service()),
      SearchEngineChoiceService::ChoiceStatus::kFromRestoredDevice);

  search_engine_choice_service().RecordChoiceMade(
      ChoiceMadeLocation::kSearchEngineSettings, &template_url_service());

  histogram_tester_.ExpectUniqueSample(
      kSearchEngineChoiceWipeReasonHistogram,
      SearchEngineChoiceWipeReason::kChoiceRemadeAfterImport, 1);
  ChoiceCompletionMetadataOrError stored_metadata =
      ChoiceCompletionMetadataStore(*pref_service()).GetLatestMetadata();
  ASSERT_TRUE(stored_metadata.has_value());
  EXPECT_GT(stored_metadata->timestamp, initial_metadata.timestamp);
  EXPECT_EQ(stored_metadata->version, version_info::GetVersion());
  EXPECT_EQ(stored_metadata->serialized_program,
            initial_metadata.serialized_program);
}

TEST_F(SearchEngineChoiceServiceTest, RecordChoiceMade) {
  base::CommandLine::ForCurrentProcess()->RemoveSwitch(
      switches::kSearchEngineChoiceCountry);
  // Test that the choice is not recorded for countries outside the EEA region.
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      switches::kSearchEngineChoiceCountry, "US");

  const TemplateURL* default_search_engine =
      template_url_service().GetDefaultSearchProvider();
  EXPECT_EQ(default_search_engine->prepopulate_id(),
            TemplateURLPrepopulateData::google.id);

  search_engine_choice_service().RecordChoiceMade(
      search_engines::ChoiceMadeLocation::kSearchSettings,
      &template_url_service());

  ExpectHistogramsSampleCount(
      histogram_tester_,
      search_engines::kSearchEngineChoiceScreenDefaultSearchEngineTypeHistogram,
      SearchEngineType::SEARCH_ENGINE_GOOGLE, 0);
  ExpectHistogramsSampleCount(
      histogram_tester_,
      search_engines::
          kSearchEngineChoiceScreenDefaultSearchEngineType2Histogram,
      SearchEngineType::SEARCH_ENGINE_GOOGLE, 0);
  EXPECT_FALSE(pref_service()->HasPrefPath(
      prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp));
  EXPECT_FALSE(pref_service()->HasPrefPath(
      prefs::kDefaultSearchProviderChoiceScreenCompletionVersion));

  // Revert to an EEA region country.
  base::CommandLine::ForCurrentProcess()->RemoveSwitch(
      switches::kSearchEngineChoiceCountry);
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      switches::kSearchEngineChoiceCountry, kBelgiumCountryId.CountryCode());

  // Test that the choice is recorded if it wasn't previously done.
  search_engine_choice_service().RecordChoiceMade(
      search_engines::ChoiceMadeLocation::kSearchSettings,
      &template_url_service());
  ExpectHistogramsSampleCount(
      histogram_tester_,
      search_engines::kSearchEngineChoiceScreenDefaultSearchEngineTypeHistogram,
      SearchEngineType::SEARCH_ENGINE_GOOGLE, 1);
  ExpectHistogramsSampleCount(
      histogram_tester_,
      search_engines::
          kSearchEngineChoiceScreenDefaultSearchEngineType2Histogram,
      SearchEngineType::SEARCH_ENGINE_GOOGLE, 0);  // Not recorded for settings

  EXPECT_NEAR(pref_service()->GetInt64(
                  prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp),
              base::Time::Now().ToDeltaSinceWindowsEpoch().InSeconds(),
              /*abs_error=*/2);
  EXPECT_EQ(pref_service()->GetString(
                prefs::kDefaultSearchProviderChoiceScreenCompletionVersion),
            version_info::GetVersionNumber());
}

TEST_F(SearchEngineChoiceServiceTest, RecordChoiceMade_NotOverwritten) {
  // Ensure we are in a Waffle country.
  base::CommandLine::ForCurrentProcess()->RemoveSwitch(
      switches::kSearchEngineChoiceCountry);
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      switches::kSearchEngineChoiceCountry, kBelgiumCountryId.CountryCode());

  // Write some choice record.
  search_engine_choice_service().RecordChoiceMade(
      search_engines::ChoiceMadeLocation::kChoiceScreen,
      &template_url_service());

  ASSERT_TRUE(pref_service()->HasPrefPath(
      prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp));
  ASSERT_EQ(pref_service()->GetString(
                prefs::kDefaultSearchProviderChoiceScreenCompletionVersion),
            version_info::GetVersionNumber());
  ASSERT_EQ(pref_service()->GetInteger(
                prefs::kDefaultSearchProviderChoiceScreenCompletionProgram),
            regional_capabilities::SerializeProgram(
                regional_capabilities::Program::kWaffle));

  // Set the pref to 5 so that we can know if it gets modified.
  const int kModifiedTimestamp = 5;
  pref_service()->SetInt64(
      prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp,
      kModifiedTimestamp);

  // Instantiate a second tester to record specifically the metrics from the
  // next call.
  base::HistogramTester scoped_histogram_tester;

  // Test that the choice is not recorded if it was previously done.
  search_engine_choice_service().RecordChoiceMade(
      search_engines::ChoiceMadeLocation::kSearchSettings,
      &template_url_service());

  EXPECT_EQ(pref_service()->GetInt64(
                prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp),
            kModifiedTimestamp);
  ExpectHistogramsSampleCount(
      scoped_histogram_tester,
      search_engines::kSearchEngineChoiceScreenDefaultSearchEngineTypeHistogram,
      SearchEngineType::SEARCH_ENGINE_GOOGLE, 0);
  ExpectHistogramsSampleCount(
      scoped_histogram_tester,
      search_engines::
          kSearchEngineChoiceScreenDefaultSearchEngineType2Histogram,
      SearchEngineType::SEARCH_ENGINE_GOOGLE, 0);
  scoped_histogram_tester.ExpectTotalCount(
      kSearchEngineChoiceWipeReasonHistogram, 0);
}

TEST_F(SearchEngineChoiceServiceTest,
       RecordChoiceMade_DeviceChoiceImport_Initial) {
  base::CommandLine::ForCurrentProcess()->RemoveSwitch(
      switches::kSearchEngineChoiceCountry);
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      switches::kSearchEngineChoiceCountry, kBelgiumCountryId.CountryCode());

  // Test that the choice is recorded for DeviceChoiceImport on initial run.
  search_engine_choice_service().RecordChoiceMade(
      search_engines::ChoiceMadeLocation::kDeviceChoiceImport,
      &template_url_service());

  ExpectHistogramsSampleCount(
      histogram_tester_,
      search_engines::kSearchEngineChoiceScreenDefaultSearchEngineTypeHistogram,
      SearchEngineType::SEARCH_ENGINE_GOOGLE, 1);
  // Recorded for DeviceChoiceImport based on alignment
  ExpectHistogramsSampleCount(
      histogram_tester_,
      search_engines::
          kSearchEngineChoiceScreenDefaultSearchEngineType2Histogram,
      SearchEngineType::SEARCH_ENGINE_GOOGLE, 1);

  EXPECT_NEAR(pref_service()->GetInt64(
                  prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp),
              base::Time::Now().ToDeltaSinceWindowsEpoch().InSeconds(),
              /*abs_error=*/2);
  EXPECT_EQ(pref_service()->GetString(
                prefs::kDefaultSearchProviderChoiceScreenCompletionVersion),
            version_info::GetVersionNumber());
}

TEST_F(SearchEngineChoiceServiceTest,
       RecordChoiceMade_DeviceChoiceImport_Redundant) {
  base::CommandLine::ForCurrentProcess()->RemoveSwitch(
      switches::kSearchEngineChoiceCountry);
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      switches::kSearchEngineChoiceCountry, kBelgiumCountryId.CountryCode());

  // Write initial choice record.
  search_engine_choice_service().RecordChoiceMade(
      search_engines::ChoiceMadeLocation::kDeviceChoiceImport,
      &template_url_service());

  ASSERT_TRUE(pref_service()->HasPrefPath(
      prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp));

  const int kModifiedTimestamp = 5;
  pref_service()->SetInt64(
      prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp,
      kModifiedTimestamp);

  base::HistogramTester scoped_histogram_tester;

  // Test that redundant DeviceChoiceImport calls are dropped safely (no crash)
  // and do not overwrite prefs or log duplicate metrics.
  search_engine_choice_service().RecordChoiceMade(
      search_engines::ChoiceMadeLocation::kDeviceChoiceImport,
      &template_url_service());

  EXPECT_EQ(pref_service()->GetInt64(
                prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp),
            kModifiedTimestamp);
  ExpectHistogramsSampleCount(
      scoped_histogram_tester,
      search_engines::kSearchEngineChoiceScreenDefaultSearchEngineTypeHistogram,
      SearchEngineType::SEARCH_ENGINE_GOOGLE, 0);
  ExpectHistogramsSampleCount(
      scoped_histogram_tester,
      search_engines::
          kSearchEngineChoiceScreenDefaultSearchEngineType2Histogram,
      SearchEngineType::SEARCH_ENGINE_GOOGLE, 0);
}

// Regression test for https://crbug.com/515743795.
TEST_F(SearchEngineChoiceServiceTest,
       RecordChoiceMade_OverwrittenForProgramChange) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      switches::kRememberChoiceCompletionsInOtherRegions);

  // Ensure we are in a Waffle country.
  base::CommandLine::ForCurrentProcess()->RemoveSwitch(
      switches::kSearchEngineChoiceCountry);
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      switches::kSearchEngineChoiceCountry, kBelgiumCountryId.CountryCode());

  // Write some choice record.
  search_engine_choice_service().RecordChoiceMade(
      search_engines::ChoiceMadeLocation::kChoiceScreen,
      &template_url_service());

  ASSERT_TRUE(pref_service()->HasPrefPath(
      prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp));
  ASSERT_EQ(pref_service()->GetString(
                prefs::kDefaultSearchProviderChoiceScreenCompletionVersion),
            version_info::GetVersionNumber());
  ASSERT_EQ(pref_service()->GetInteger(
                prefs::kDefaultSearchProviderChoiceScreenCompletionProgram),
            regional_capabilities::SerializeProgram(
                regional_capabilities::Program::kWaffle));

  // Set the pref to 5 so that we can know if it gets modified.
  const int kModifiedTimestamp = 5;
  pref_service()->SetInt64(
      prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp,
      kModifiedTimestamp);

  // Tweak the program, which could allow re-making the choice.
  pref_service()->SetInteger(
      prefs::kDefaultSearchProviderChoiceScreenCompletionProgram,
      regional_capabilities::SerializeProgram(
          regional_capabilities::Program::kTaiyaki));

  // Instantiate a second tester to record specifically the metrics from the
  // next call.
  base::HistogramTester scoped_histogram_tester;

  // Test that the new choice is recorded.
  search_engine_choice_service().RecordChoiceMade(
      search_engines::ChoiceMadeLocation::kSearchSettings,
      &template_url_service());
  EXPECT_NE(pref_service()->GetInt64(
                prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp),
            kModifiedTimestamp);
  EXPECT_EQ(pref_service()->GetInteger(
                prefs::kDefaultSearchProviderChoiceScreenCompletionProgram),
            regional_capabilities::SerializeProgram(
                regional_capabilities::Program::kWaffle));

  ExpectHistogramsSampleCount(
      scoped_histogram_tester,
      search_engines::kSearchEngineChoiceScreenDefaultSearchEngineTypeHistogram,
      SearchEngineType::SEARCH_ENGINE_GOOGLE, 1);
  ExpectHistogramsSampleCount(
      scoped_histogram_tester,
      search_engines::
          kSearchEngineChoiceScreenDefaultSearchEngineType2Histogram,
      SearchEngineType::SEARCH_ENGINE_GOOGLE, 0);  // Not recorded for settings
  scoped_histogram_tester.ExpectUniqueSample(
      kSearchEngineChoiceWipeReasonHistogram,
      SearchEngineChoiceWipeReason::kProgramChanged, 1);
}

TEST_F(SearchEngineChoiceServiceTest, RecordChoiceMade_ByLocation_Waffle) {
  // Configure to an EEA region country.
  base::CommandLine::ForCurrentProcess()->RemoveSwitch(
      switches::kSearchEngineChoiceCountry);
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      switches::kSearchEngineChoiceCountry, kBelgiumCountryId.CountryCode());
  EXPECT_EQ(template_url_service().GetDefaultSearchProvider()->prepopulate_id(),
            TemplateURLPrepopulateData::google.id);

  auto locations = {ChoiceMadeLocation::kChoiceScreen,
                    ChoiceMadeLocation::kSearchSettings,
                    ChoiceMadeLocation::kSearchEngineSettings,
                    ChoiceMadeLocation::kSearchSettingsMoreEngines};
  int expected_v1_records = 0;
  int expected_v2_records = 0;
  for (const ChoiceMadeLocation& choice_location : locations) {
    switch (choice_location) {
      case ChoiceMadeLocation::kChoiceScreen:
      case ChoiceMadeLocation::kDeviceChoiceImport:
        // For the choice screen, the choice should be recorded in the both
        // histograms.
        expected_v1_records += 1;
        expected_v2_records += 1;
        break;

      case ChoiceMadeLocation::kSearchSettings:
      case ChoiceMadeLocation::kSearchEngineSettings:
      case ChoiceMadeLocation::kSearchSettingsMoreEngines:
        // For other locations, the choice should be recorded only in the legacy
        // histogram.
        expected_v1_records += 1;
        break;
      case ChoiceMadeLocation::kOther:
        NOTREACHED();  // Not an allowed value for `RecordChoiceMade()`.
    }

    search_engine_choice_service().RecordChoiceMade(choice_location,
                                                    &template_url_service());
    histogram_tester_.ExpectBucketCount(
        search_engines::kSearchEngineChoiceMadeLocationHistogram,
        choice_location, 1);
    histogram_tester_.ExpectBucketCount(
        base::StrCat({search_engines::kSearchEngineChoiceMadeLocationHistogram,
                      ".Profile1"}),
        choice_location, 1);
    ExpectHistogramsSampleCount(
        histogram_tester_,
        search_engines::
            kSearchEngineChoiceScreenDefaultSearchEngineTypeHistogram,
        SearchEngineType::SEARCH_ENGINE_GOOGLE, expected_v1_records);
    ExpectHistogramsSampleCount(
        histogram_tester_,
        search_engines::
            kSearchEngineChoiceScreenDefaultSearchEngineType2Histogram,
        SearchEngineType::SEARCH_ENGINE_GOOGLE, expected_v2_records);
    WipeSearchEngineChoicePrefs(*pref_service(),
                                SearchEngineChoiceWipeReason::kCommandLineFlag);
  }
  histogram_tester_.ExpectTotalCount(
      search_engines::kSearchEngineChoiceMadeLocationHistogram,
      locations.size());
  histogram_tester_.ExpectTotalCount(
      base::StrCat({search_engines::kSearchEngineChoiceMadeLocationHistogram,
                    ".Profile1"}),
      locations.size());
}

#if BUILDFLAG(IS_IOS) || BUILDFLAG(IS_ANDROID)
TEST_F(SearchEngineChoiceServiceTest, RecordChoiceMade_ByLocation_Taiyaki) {
  if (!regional_capabilities::IsClientCompatibleWithProgram(
          regional_capabilities::Program::kTaiyaki)) {
    GTEST_SKIP();
  }

  base::CommandLine::ForCurrentProcess()->RemoveSwitch(
      switches::kSearchEngineChoiceCountry);
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      switches::kSearchEngineChoiceCountry, switches::kTaiyakiProgramOverride);
  EXPECT_EQ(template_url_service().GetDefaultSearchProvider()->prepopulate_id(),
            TemplateURLPrepopulateData::google.id);

  auto locations = {ChoiceMadeLocation::kChoiceScreen,
                    ChoiceMadeLocation::kSearchSettings,
                    ChoiceMadeLocation::kSearchEngineSettings,
                    ChoiceMadeLocation::kSearchSettingsMoreEngines};
  for (const ChoiceMadeLocation& choice_location : locations) {
    base::HistogramTester scoped_histogram_tester;
    int expected_v1_records = 0;
    int expected_v2_records = 0;
    bool expect_choice_prefs_presence = false;
    switch (choice_location) {
      case ChoiceMadeLocation::kChoiceScreen:
      case ChoiceMadeLocation::kDeviceChoiceImport:
        // For the choice screen, the choice should be recorded in the both
        // histograms.
        expected_v1_records = 1;
        expected_v2_records = 1;
        expect_choice_prefs_presence = true;
        break;

      case ChoiceMadeLocation::kSearchSettings:
      case ChoiceMadeLocation::kSearchEngineSettings:
      case ChoiceMadeLocation::kSearchSettingsMoreEngines:
        // For other locations, the choice should not be recorded.
        break;
      case ChoiceMadeLocation::kOther:
        NOTREACHED();  // Not an allowed value for `RecordChoiceMade()`.
    }

    search_engine_choice_service().RecordChoiceMade(choice_location,
                                                    &template_url_service());
    scoped_histogram_tester.ExpectUniqueSample(
        search_engines::kSearchEngineChoiceMadeLocationHistogram,
        choice_location, 1);
    scoped_histogram_tester.ExpectBucketCount(
        search_engines::
            kSearchEngineChoiceScreenDefaultSearchEngineTypeHistogram,
        SearchEngineType::SEARCH_ENGINE_GOOGLE, expected_v1_records);
    scoped_histogram_tester.ExpectBucketCount(
        search_engines::
            kSearchEngineChoiceScreenDefaultSearchEngineType2Histogram,
        SearchEngineType::SEARCH_ENGINE_GOOGLE, expected_v2_records);

    EXPECT_EQ(
        expect_choice_prefs_presence,
        pref_service()->HasPrefPath(
            prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp));

    WipeSearchEngineChoicePrefs(*pref_service(),
                                SearchEngineChoiceWipeReason::kCommandLineFlag);
  }
}
#endif

TEST_F(SearchEngineChoiceServiceTest, RecordChoiceMade_DistributionCustom) {
  // A distribution custom search engine will have a `prepopulate_id` > 1000.
  const int kDistributionCustomSearchEnginePrepopulateId = 1001;
  TemplateURLData template_url_data;
  template_url_data.prepopulate_id =
      kDistributionCustomSearchEnginePrepopulateId;
  template_url_data.SetURL("https://www.example.com/?q={searchTerms}");
  template_url_service().SetUserSelectedDefaultSearchProvider(
      template_url_service().Add(
          std::make_unique<TemplateURL>(template_url_data)));

  // Revert to an EEA region country.
  base::CommandLine::ForCurrentProcess()->RemoveSwitch(
      switches::kSearchEngineChoiceCountry);
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      switches::kSearchEngineChoiceCountry, kBelgiumCountryId.CountryCode());

  // Test that the choice is recorded if it wasn't previously done.
  search_engine_choice_service().RecordChoiceMade(
      search_engines::ChoiceMadeLocation::kChoiceScreen,
      &template_url_service());
  ExpectHistogramsSampleCount(
      histogram_tester_,
      search_engines::kSearchEngineChoiceScreenDefaultSearchEngineTypeHistogram,
      SearchEngineType::SEARCH_ENGINE_OTHER, 1);
  ExpectHistogramsSampleCount(
      histogram_tester_,
      search_engines::
          kSearchEngineChoiceScreenDefaultSearchEngineType2Histogram,
      SearchEngineType::SEARCH_ENGINE_OTHER, 1);

  EXPECT_NEAR(pref_service()->GetInt64(
                  prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp),
              base::Time::Now().ToDeltaSinceWindowsEpoch().InSeconds(),
              /*abs_error=*/2);
  EXPECT_EQ(pref_service()->GetString(
                prefs::kDefaultSearchProviderChoiceScreenCompletionVersion),
            version_info::GetVersionNumber());
}

TEST_F(SearchEngineChoiceServiceTest, RecordChoiceMade_RemovedPrepopulated) {
  // We don't have a prepopulated search engine with ID 20, but at some point
  // in the past, we did. So some profiles might still have it.
  const int kRemovedSearchEnginePrepopulateId = 20;
  TemplateURLData template_url_data;
  template_url_data.prepopulate_id = kRemovedSearchEnginePrepopulateId;
  template_url_data.SetURL("https://www.example.com/?q={searchTerms}");
  template_url_service().SetUserSelectedDefaultSearchProvider(
      template_url_service().Add(
          std::make_unique<TemplateURL>(template_url_data)));

  // Revert to an EEA region country.
  base::CommandLine::ForCurrentProcess()->RemoveSwitch(
      switches::kSearchEngineChoiceCountry);
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      switches::kSearchEngineChoiceCountry, kBelgiumCountryId.CountryCode());

  // Test that the choice is recorded if it wasn't previously done.
  search_engine_choice_service().RecordChoiceMade(
      search_engines::ChoiceMadeLocation::kChoiceScreen,
      &template_url_service());
  ExpectHistogramsSampleCount(
      histogram_tester_,
      search_engines::kSearchEngineChoiceScreenDefaultSearchEngineTypeHistogram,
      SearchEngineType::SEARCH_ENGINE_OTHER, 1);
  ExpectHistogramsSampleCount(
      histogram_tester_,
      search_engines::
          kSearchEngineChoiceScreenDefaultSearchEngineType2Histogram,
      SearchEngineType::SEARCH_ENGINE_OTHER, 1);

  EXPECT_NEAR(pref_service()->GetInt64(
                  prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp),
              base::Time::Now().ToDeltaSinceWindowsEpoch().InSeconds(),
              /*abs_error=*/2);
  EXPECT_EQ(pref_service()->GetString(
                prefs::kDefaultSearchProviderChoiceScreenCompletionVersion),
            version_info::GetVersionNumber());
}

#if BUILDFLAG(CHOICE_SCREEN_IN_CHROME)
// TODO(https://crbug.com/465088221): The code covered in these tests is
// irrelevant on Android. Investigate some better way to not include it in the
// build, maybe by splitting the service across platforms?
class SearchEngineChoiceServiceDisplayStateRecordTest
    : public SearchEngineChoiceServiceTest {
 public:
  void SetUp() override {
    SearchEngineChoiceServiceTest::SetUp();
    base::CommandLine::ForCurrentProcess()->RemoveSwitch(
        switches::kSearchEngineChoiceCountry);
  }

  // Based on the max observed list at the moment the test was written. If the
  // max ever exceeds this, consider some dynamic way to set it based on the
  // actual data.
  static constexpr size_t kMaxRegionalListSize = 8u;

  static constexpr CountryId kUsaCountryId = CountryId("US");

  static TemplateURL::OwnedTemplateURLVector
  OwnedTemplateURLVectorFromPrepopulatedEngines(
      const std::vector<
          raw_ptr<const TemplateURLPrepopulateData::PrepopulatedEngine>>&
          engines) {
    TemplateURL::OwnedTemplateURLVector result;
    for (const auto& engine : engines) {
      result.push_back(std::make_unique<TemplateURL>(
          *TemplateURLDataFromPrepopulatedEngine(*engine)));
    }
    return result;
  }

  struct DisplayStateRecordExpectations {
    HistogramExpectation country_mismatch;
    HistogramExpectation selected_index;
    HistogramExpectation display_state_status;
    std::vector<HistogramExpectation> impression_at_index;
  };

  void CheckExpectations(base::HistogramTester& histogram_tester,
                         DisplayStateRecordExpectations expectations,
                         const base::Location& location = FROM_HERE) {
    CheckHistogramExpectation(
        histogram_tester,
        kSearchEngineChoiceScreenShowedEngineAtCountryMismatchHistogram,
        expectations.country_mismatch, location);

    CheckHistogramExpectation(
        histogram_tester, kSearchEngineChoiceScreenSelectedEngineIndexHistogram,
        expectations.selected_index, location);

    CheckHistogramExpectation(
        histogram_tester,
        "Search.ChoicePrefsCheck.PendingChoiceScreenDisplayStateStatus",
        expectations.display_state_status, location);

    ASSERT_LE(expectations.impression_at_index.size(), kMaxRegionalListSize);
    for (size_t i = 0; i < kMaxRegionalListSize; ++i) {
      std::string region_histogram_base_name = base::StringPrintf(
          kSearchEngineChoiceScreenShowedEngineAtHistogramPattern, i);

      if (i < expectations.impression_at_index.size()) {
        CheckHistogramExpectation(histogram_tester, region_histogram_base_name,
                                  expectations.impression_at_index[i],
                                  location);
        CheckHistogramExpectation(
            histogram_tester,
            base::StrCat({region_histogram_base_name, ".Profile1"}),
            expectations.impression_at_index[i], location);
      } else {
        // No expectation passed, let's assume it should not be recorded.
        CheckHistogramExpectation(histogram_tester, region_histogram_base_name,
                                  ExpectHistogramNever(), location);
        CheckHistogramExpectation(
            histogram_tester,
            base::StrCat({region_histogram_base_name, ".Profile1"}),
            ExpectHistogramNever(), location);
      }
    }
  }
};

TEST_F(SearchEngineChoiceServiceDisplayStateRecordTest, Record) {
  InitService({.variation_country_id = kBelgiumCountryId,
               .client_country_id = kBelgiumCountryId,
               .force_reset = true});
  ChoiceScreenData choice_screen_data(
      OwnedTemplateURLVectorFromPrepopulatedEngines(
          {&TemplateURLPrepopulateData::google,
           &TemplateURLPrepopulateData::bing,
           &TemplateURLPrepopulateData::yahoo}),
      /*current_default_to_highlight=*/nullptr, kBelgiumCountryId,
      SearchTermsData());
  ChoiceScreenDisplayState display_state = choice_screen_data.display_state();
  display_state.selected_engine_index = 2;

  base::HistogramTester histogram_tester;
  search_engine_choice_service().MaybeRecordChoiceScreenDisplayState(
      display_state);

  CheckExpectations(
      histogram_tester,
      {.country_mismatch = ExpectHistogramBucket(false),
       .selected_index = ExpectHistogramBucket(2),
       .display_state_status = ExpectHistogramNever(),
       .impression_at_index = {ExpectHistogramBucket(SEARCH_ENGINE_GOOGLE),
                               ExpectHistogramBucket(SEARCH_ENGINE_BING),
                               ExpectHistogramBucket(SEARCH_ENGINE_YAHOO)}});

  // We logged the display state, so we don't need to cache it.
  EXPECT_FALSE(pref_service()->HasPrefPath(
      prefs::kDefaultSearchProviderPendingChoiceScreenDisplayState));
}

#if BUILDFLAG(IS_IOS)
TEST_F(SearchEngineChoiceServiceDisplayStateRecordTest, Record_Taiyaki) {
  if (!regional_capabilities::IsClientCompatibleWithProgram(
          regional_capabilities::Program::kTaiyaki)) {
    GTEST_SKIP();
  }

  InitService({.variation_country_id = kJapanCountryId,
               .client_country_id = kJapanCountryId,
               .force_reset = true});
  ChoiceScreenData choice_screen_data(
      OwnedTemplateURLVectorFromPrepopulatedEngines(
          {&TemplateURLPrepopulateData::google,
           &TemplateURLPrepopulateData::bing,
           &TemplateURLPrepopulateData::yahoo}),
      /*current_default_to_highlight=*/nullptr, kJapanCountryId,
      SearchTermsData());
  ChoiceScreenDisplayState display_state = choice_screen_data.display_state();
  display_state.selected_engine_index = 2;

  base::HistogramTester histogram_tester;
  search_engine_choice_service().MaybeRecordChoiceScreenDisplayState(
      display_state);

  CheckExpectations(
      histogram_tester,
      {.country_mismatch = ExpectHistogramBucket(false),
       .selected_index = ExpectHistogramBucket(2),
       .display_state_status = ExpectHistogramNever(),
       .impression_at_index = {ExpectHistogramBucket(SEARCH_ENGINE_GOOGLE),
                               ExpectHistogramBucket(SEARCH_ENGINE_BING),
                               ExpectHistogramBucket(SEARCH_ENGINE_YAHOO)}});

  // We logged the display state, so we don't need to cache it.
  EXPECT_FALSE(pref_service()->HasPrefPath(
      prefs::kDefaultSearchProviderPendingChoiceScreenDisplayState));
}
#endif  // BUILDFLAG(IS_IOS)

TEST_F(SearchEngineChoiceServiceDisplayStateRecordTest,
       RecordNoop_UnsupportedCountry) {
  std::vector<raw_ptr<const TemplateURLPrepopulateData::PrepopulatedEngine>>
      engines = {&TemplateURLPrepopulateData::google,
                 &TemplateURLPrepopulateData::bing,
                 &TemplateURLPrepopulateData::yahoo};
  base::HistogramTester histogram_tester;

  {
    // Unknown country.
    InitService({.force_reset = true});
    ChoiceScreenData choice_screen_data(
        OwnedTemplateURLVectorFromPrepopulatedEngines(engines),
        /*current_default_to_highlight=*/nullptr, CountryId(),
        SearchTermsData());
    ChoiceScreenDisplayState display_state = choice_screen_data.display_state();
    display_state.selected_engine_index = 0;

    search_engine_choice_service().MaybeRecordChoiceScreenDisplayState(
        display_state);
  }

  CheckExpectations(histogram_tester,
                    {.country_mismatch = ExpectHistogramNever(),
                     .selected_index = ExpectHistogramNever(),
                     .display_state_status = ExpectHistogramNever(),
                     .impression_at_index = {}});

  // The choice is coming from a non-eea country and won't be logged, don't
  // cache it.
  EXPECT_FALSE(pref_service()->HasPrefPath(
      prefs::kDefaultSearchProviderPendingChoiceScreenDisplayState));

  {
    // Non-EEA variations country.
    InitService({.variation_country_id = kUsaCountryId, .force_reset = true});
    ChoiceScreenData choice_screen_data(
        OwnedTemplateURLVectorFromPrepopulatedEngines(engines),
        /*current_default_to_highlight=*/nullptr, kUsaCountryId,
        SearchTermsData());
    ChoiceScreenDisplayState display_state = choice_screen_data.display_state();
    display_state.selected_engine_index = 0;
    search_engine_choice_service().MaybeRecordChoiceScreenDisplayState(
        display_state);
  }

  CheckExpectations(histogram_tester,
                    {.country_mismatch = ExpectHistogramNever(),
                     .selected_index = ExpectHistogramNever(),
                     .display_state_status = ExpectHistogramNever(),
                     .impression_at_index = {}});

  // The choice is coming from a non-eea country and won't be logged, don't
  // cache it.
  EXPECT_FALSE(pref_service()->HasPrefPath(
      prefs::kDefaultSearchProviderPendingChoiceScreenDisplayState));
}

TEST_F(SearchEngineChoiceServiceDisplayStateRecordTest,
       RecordPostponed_VariationsCountryMismatch) {
  base::HistogramTester histogram_tester;

  // Mismatch between the variations and choice screen data country.
  InitService({.variation_country_id = country_codes::CountryId("DE"),
               .client_country_id = kBelgiumCountryId,
               .force_reset = true});
  ChoiceScreenData choice_screen_data(
      OwnedTemplateURLVectorFromPrepopulatedEngines(
          {&TemplateURLPrepopulateData::google,
           &TemplateURLPrepopulateData::bing,
           &TemplateURLPrepopulateData::yahoo}),
      /*current_default_to_highlight=*/nullptr, kBelgiumCountryId,
      SearchTermsData());
  ChoiceScreenDisplayState display_state = choice_screen_data.display_state();
  display_state.selected_engine_index = 0;
  search_engine_choice_service().MaybeRecordChoiceScreenDisplayState(
      display_state);

  CheckExpectations(histogram_tester,
                    {.country_mismatch = ExpectHistogramBucket(true),
                     .selected_index = ExpectHistogramBucket(0),
                     .display_state_status = ExpectHistogramNever(),
                     .impression_at_index = {}});

  // The choice screen state should be cached for a next chance later.
  ASSERT_TRUE(pref_service()->HasPrefPath(
      prefs::kDefaultSearchProviderPendingChoiceScreenDisplayState));

  auto stored_display_state =
      ChoiceScreenDisplayState::FromDict(pref_service()->GetDict(
          prefs::kDefaultSearchProviderPendingChoiceScreenDisplayState));
  EXPECT_EQ(stored_display_state->search_engines, display_state.search_engines);
  EXPECT_EQ(stored_display_state->country_id, display_state.country_id);
  EXPECT_EQ(stored_display_state->selected_engine_index,
            display_state.selected_engine_index);
}

class SearchEngineChoiceServiceDisplayStateProgramMismatchTest
    : public SearchEngineChoiceServiceDisplayStateRecordTest,
      public testing::WithParamInterface<bool> {
 protected:
  bool IsRememberChoiceCompletionsEnabled() const { return GetParam(); }
};

// Regression test for https://crbug.com/513536289
TEST_P(SearchEngineChoiceServiceDisplayStateProgramMismatchTest,
       RecordPostponed_ProgramMismatch) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatureState(
      switches::kRememberChoiceCompletionsInOtherRegions,
      IsRememberChoiceCompletionsEnabled());

  // 1. Simulate a choice made in Waffle region, with country mismatch.
  {
    base::HistogramTester scope_1_histogram_tester;

    InitService({.variation_country_id = kJapanCountryId,
                 .client_country_id = kBelgiumCountryId,
                 .force_reset = true});

    // Make a choice. We use Google to ensure it's a known engine for the second
    // step.
    auto choice_screen_data = template_url_service().GetChoiceScreenData();
    auto google_iter =
        std::ranges::find_if(choice_screen_data->search_engines(),
                             [](const std::unique_ptr<TemplateURL>& turl) {
                               return turl->prepopulate_id() ==
                                      TemplateURLPrepopulateData::google.id;
                             });

    // Sets all the right prefs to track the choice.
    template_url_service().SetUserSelectedDefaultSearchProvider(
        google_iter->get(), ChoiceMadeLocation::kChoiceScreen);

    // Attempt to record display metrics
    auto display_state = choice_screen_data->display_state();
    display_state.selected_engine_index = std::distance(
        choice_screen_data->search_engines().begin(), google_iter);
    search_engine_choice_service().MaybeRecordChoiceScreenDisplayState(
        display_state);

    // The metrics should be cached due to the variations country mismatch.
    ASSERT_TRUE(pref_service()->HasPrefPath(
        prefs::kDefaultSearchProviderPendingChoiceScreenDisplayState));
    scope_1_histogram_tester.ExpectUniqueSample(
        "Search.ChoiceScreenShowedEngineAt.CountryMismatch", true, 1);
  }

  // 2. Simulate the next session attempting a choice in a different region.
  {
    // Use `GetOrInitEnvironment` to not trigger the creation of
    // `search_engine_choice_service` yet.
    GetOrInitEnvironment({.variation_country_id = kJapanCountryId,
                          .client_country_id = kJapanCountryId,
                          .force_reset = true});
    const CountryId bespoke_program_countries[] = {kJapanCountryId};
    auto bespoke_settings = regional_capabilities::GetSettingsForProgram(
        regional_capabilities::Program::kWaffle);
    bespoke_settings.program = regional_capabilities::Program::kTaiyaki;
    bespoke_settings.associated_countries = bespoke_program_countries;
    regional_capabilities_service().SetCacheForTesting(bespoke_settings);

    // Now initialize the service. Standalone call to make histogram testing
    // clearer.
    search_engine_choice_service();

    base::HistogramTester scope_2_histogram_tester;

    ASSERT_EQ(search_engine_choice_service().GetStaticChoiceScreenConditions(
                  policy_service(), template_url_service()),
              SearchEngineChoiceScreenConditions::kEligible);

    scope_2_histogram_tester.ExpectUniqueSample(
        "RegionalCapabilities.Debug.ProgramSpecificExclusion",
        regional_capabilities::ProgramSpecificExclusion::
            kNotPreservingChoiceFromOtherProgram,
        1);

    // Re-do a choice (doesn't matter which here).
    auto choice_screen_data = template_url_service().GetChoiceScreenData();
    TemplateURL* first_engine =
        choice_screen_data->search_engines().front().get();

    // Sets all the right prefs to track the choice.
    template_url_service().SetUserSelectedDefaultSearchProvider(
        first_engine, ChoiceMadeLocation::kChoiceScreen);

    // Attempt to record display metrics.
    auto display_state = choice_screen_data->display_state();
    display_state.selected_engine_index = 0;
    search_engine_choice_service().MaybeRecordChoiceScreenDisplayState(
        display_state);

    // The display state cache should be cleared since there is no country
    // mismatch.
    EXPECT_FALSE(pref_service()->HasPrefPath(
        prefs::kDefaultSearchProviderPendingChoiceScreenDisplayState));

    CheckExpectations(scope_2_histogram_tester,
                      {.country_mismatch = ExpectHistogramBucket(false),
                       .selected_index = ExpectHistogramBucket(0),
                       .display_state_status = ExpectHistogramNever(),
                       .impression_at_index = base::ToVector(
                           display_state.search_engines, [](const int& type) {
                             return ExpectHistogramBucket(type);
                           })});
    if (IsRememberChoiceCompletionsEnabled()) {
      scope_2_histogram_tester.ExpectTotalCount(
          kSearchEngineChoiceWipeReasonHistogram, 0);
    } else {
      scope_2_histogram_tester.ExpectUniqueSample(
          kSearchEngineChoiceWipeReasonHistogram,
          SearchEngineChoiceWipeReason::kProgramChanged, 1);
    }
  }
}

INSTANTIATE_TEST_SUITE_P(
    ,
    SearchEngineChoiceServiceDisplayStateProgramMismatchTest,
    testing::Bool(),
    [](const testing::TestParamInfo<bool>& info) {
      return info.param ? "RememberCompletionsEnabled"
                        : "RememberCompletionsDisabled";
    });

TEST_F(SearchEngineChoiceServiceDisplayStateRecordTest, RecordFromCache) {
  ChoiceScreenDisplayState display_state(
      /*search_engines=*/{SEARCH_ENGINE_GOOGLE, SEARCH_ENGINE_BING,
                          SEARCH_ENGINE_YAHOO},
      /*country_id=*/kBelgiumCountryId,
      /*is_current_default_search_presented=*/false,
      /*includes_non_regional_set_engine=*/false,
      /*selected_engine_index=*/0);
  pref_service()->SetDict(
      prefs::kDefaultSearchProviderPendingChoiceScreenDisplayState,
      display_state.ToDict());
  search_engines::MarkSearchEngineChoiceCompletedForTesting(*pref_service());

  base::HistogramTester histogram_tester;
  InitService({.variation_country_id = kBelgiumCountryId,
               .client_country_id = kBelgiumCountryId,
               .force_reset = true});

  CheckExpectations(
      histogram_tester,
      {.country_mismatch = ExpectHistogramNever(),
       .selected_index = ExpectHistogramNever(),
       .display_state_status = ExpectHistogramBucket(2 /* kUploaded */),
       .impression_at_index = {ExpectHistogramBucket(SEARCH_ENGINE_GOOGLE),
                               ExpectHistogramBucket(SEARCH_ENGINE_BING),
                               ExpectHistogramBucket(SEARCH_ENGINE_YAHOO)}});

  // The choice screen state should now be cleared.
  EXPECT_FALSE(pref_service()->HasPrefPath(
      prefs::kDefaultSearchProviderPendingChoiceScreenDisplayState));
}

TEST_F(SearchEngineChoiceServiceDisplayStateRecordTest,
       RecordFromCacheSkipped_ProfileCountryMismatch) {
  ChoiceScreenDisplayState display_state(
      /*search_engines=*/{SEARCH_ENGINE_GOOGLE, SEARCH_ENGINE_BING,
                          SEARCH_ENGINE_YAHOO},
      /*country_id=*/kBelgiumCountryId,
      /*is_current_default_search_presented=*/false,
      /*includes_non_regional_set_engine=*/false,
      /*selected_engine_index=*/0);
  pref_service()->SetDict(
      prefs::kDefaultSearchProviderPendingChoiceScreenDisplayState,
      display_state.ToDict());
  search_engines::MarkSearchEngineChoiceCompletedForTesting(*pref_service());

  base::HistogramTester histogram_tester;
  InitService({.variation_country_id = kBelgiumCountryId,
               .client_country_id = kUsaCountryId,
               .force_reset = true});

  CheckExpectations(
      histogram_tester,
      {.country_mismatch = ExpectHistogramNever(),
       .selected_index = ExpectHistogramNever(),
       .display_state_status = ExpectHistogramBucket(3 /* kStayPending */),
       .impression_at_index = {}});

  // The choice screen state should still be pending.
  EXPECT_TRUE(pref_service()->HasPrefPath(
      prefs::kDefaultSearchProviderPendingChoiceScreenDisplayState));
}

TEST_F(SearchEngineChoiceServiceDisplayStateRecordTest,
       RecordFromCache_ProfileRegionMatch) {
  ChoiceScreenDisplayState display_state(
      /*search_engines=*/{SEARCH_ENGINE_GOOGLE, SEARCH_ENGINE_BING,
                          SEARCH_ENGINE_YAHOO},
      /*country_id=*/kBelgiumCountryId,
      /*is_current_default_search_presented=*/false,
      /*includes_non_regional_set_engine=*/false,
      /*selected_engine_index=*/0);
  pref_service()->SetDict(
      prefs::kDefaultSearchProviderPendingChoiceScreenDisplayState,
      display_state.ToDict());
  search_engines::MarkSearchEngineChoiceCompletedForTesting(*pref_service());

  base::HistogramTester histogram_tester;
  InitService({.variation_country_id = kBelgiumCountryId,
               .client_country_id = CountryId("FR"),
               .force_reset = true});

  CheckExpectations(
      histogram_tester,
      {.country_mismatch = ExpectHistogramNever(),
       .selected_index = ExpectHistogramNever(),
       .display_state_status = ExpectHistogramBucket(2 /* kUploaded */),
       .impression_at_index = {ExpectHistogramBucket(SEARCH_ENGINE_GOOGLE),
                               ExpectHistogramBucket(SEARCH_ENGINE_BING),
                               ExpectHistogramBucket(SEARCH_ENGINE_YAHOO)}});

  // The choice screen state should now be cleared.
  EXPECT_FALSE(pref_service()->HasPrefPath(
      prefs::kDefaultSearchProviderPendingChoiceScreenDisplayState));
}

TEST_F(SearchEngineChoiceServiceDisplayStateRecordTest,
       RecordFromCacheSkipped_VariationsCountryMismatch) {
  ChoiceScreenDisplayState display_state(
      /*search_engines=*/{SEARCH_ENGINE_GOOGLE, SEARCH_ENGINE_BING,
                          SEARCH_ENGINE_YAHOO},
      /*country_id=*/kBelgiumCountryId,
      /*is_current_default_search_presented=*/false,
      /*includes_non_regional_set_engine=*/false,
      /*selected_engine_index=*/0);
  pref_service()->SetDict(
      prefs::kDefaultSearchProviderPendingChoiceScreenDisplayState,
      display_state.ToDict());
  search_engines::MarkSearchEngineChoiceCompletedForTesting(*pref_service());

  base::HistogramTester histogram_tester;
  InitService({.variation_country_id = kUsaCountryId,
               .client_country_id = kBelgiumCountryId,
               .force_reset = true});

  CheckExpectations(
      histogram_tester,
      {.country_mismatch = ExpectHistogramNever(),
       .selected_index = ExpectHistogramNever(),
       .display_state_status = ExpectHistogramBucket(3 /* kStayPending */),
       .impression_at_index = {}});

  // The choice screen state should stay around.
  EXPECT_TRUE(pref_service()->HasPrefPath(
      prefs::kDefaultSearchProviderPendingChoiceScreenDisplayState));
}

TEST_F(SearchEngineChoiceServiceDisplayStateRecordTest,
       RecordFromCacheCancelled_MissingChoiceCompletedPref) {
  ChoiceScreenDisplayState display_state(
      /*search_engines=*/{SEARCH_ENGINE_GOOGLE, SEARCH_ENGINE_BING,
                          SEARCH_ENGINE_YAHOO},
      /*country_id=*/kBelgiumCountryId,
      /*is_current_default_search_presented=*/false,
      /*includes_non_regional_set_engine=*/false,
      /*selected_engine_index=*/0);
  pref_service()->SetDict(
      prefs::kDefaultSearchProviderPendingChoiceScreenDisplayState,
      display_state.ToDict());

  base::HistogramTester histogram_tester;
  InitService({.force_reset = true});

  CheckExpectations(
      histogram_tester,
      {.country_mismatch = ExpectHistogramNever(),
       .selected_index = ExpectHistogramNever(),
       .display_state_status = ExpectHistogramBucket(1 /* kTimedOut */),
       .impression_at_index = {}});

  // Choice not marked done, so the service also clears the pending state.
  EXPECT_FALSE(pref_service()->HasPrefPath(
      prefs::kDefaultSearchProviderPendingChoiceScreenDisplayState));
}

TEST_F(SearchEngineChoiceServiceDisplayStateRecordTest,
       RecordFromCacheCancelled_TimedOut) {
  ChoiceScreenDisplayState display_state(
      /*search_engines=*/{SEARCH_ENGINE_GOOGLE, SEARCH_ENGINE_BING,
                          SEARCH_ENGINE_YAHOO},
      /*country_id=*/kBelgiumCountryId,
      /*is_current_default_search_presented=*/false,
      /*includes_non_regional_set_engine=*/false,
      /*selected_engine_index=*/0);
  pref_service()->SetDict(
      prefs::kDefaultSearchProviderPendingChoiceScreenDisplayState,
      display_state.ToDict());

  auto metadata = CreateChoiceCompletionMetadataWithProgram(
      regional_capabilities::SerializeProgram(
          regional_capabilities::Program::kWaffle));
  metadata.timestamp = base::Time::Now() - base::Days(28);
  search_engines::MarkSearchEngineChoiceCompletedForTesting(*pref_service(),
                                                            metadata);

  base::HistogramTester histogram_tester;
  InitService({.force_reset = true});

  CheckExpectations(
      histogram_tester,
      {.country_mismatch = ExpectHistogramNever(),
       .selected_index = ExpectHistogramNever(),
       .display_state_status = ExpectHistogramBucket(1 /* kTimedOut */),
       .impression_at_index = {}});

  // Pending state timed out, so the service also clears it.
  EXPECT_FALSE(pref_service()->HasPrefPath(
      prefs::kDefaultSearchProviderPendingChoiceScreenDisplayState));
}

TEST_F(SearchEngineChoiceServiceDisplayStateRecordTest,
       RecordFromCacheCancelled_ParseError) {
  ChoiceScreenDisplayState display_state(
      /*search_engines=*/{SEARCH_ENGINE_GOOGLE, SEARCH_ENGINE_BING,
                          SEARCH_ENGINE_YAHOO},
      /*country_id=*/CountryId(),  // <= Causes the error
      /*is_current_default_search_presented=*/false,
      /*includes_non_regional_set_engine=*/false,
      /*selected_engine_index=*/0);
  pref_service()->SetDict(
      prefs::kDefaultSearchProviderPendingChoiceScreenDisplayState,
      display_state.ToDict());

  search_engines::MarkSearchEngineChoiceCompletedForTesting(*pref_service());

  base::HistogramTester histogram_tester;
  InitService({.force_reset = true});

  CheckExpectations(
      histogram_tester,
      {.country_mismatch = ExpectHistogramNever(),
       .selected_index = ExpectHistogramNever(),
       .display_state_status = ExpectHistogramBucket(0 /* kParseError */),
       .impression_at_index = {}});

  // Pending state is invalid, so the service also clears it.
  EXPECT_FALSE(pref_service()->HasPrefPath(
      prefs::kDefaultSearchProviderPendingChoiceScreenDisplayState));
}

TEST_F(SearchEngineChoiceServiceDisplayStateRecordTest,
       RecordFromCacheCancelled_UmaDisabled) {
  // Disable UMA reporting.
  local_state().SetBoolean(metrics::prefs::kMetricsReportingEnabled, false);

  ChoiceScreenDisplayState display_state(
      /*search_engines=*/{SEARCH_ENGINE_GOOGLE, SEARCH_ENGINE_BING,
                          SEARCH_ENGINE_YAHOO},
      /*country_id=*/kBelgiumCountryId,
      /*is_current_default_search_presented=*/false,
      /*includes_non_regional_set_engine=*/false,
      /*selected_engine_index=*/0);
  pref_service()->SetDict(
      prefs::kDefaultSearchProviderPendingChoiceScreenDisplayState,
      display_state.ToDict());
  EXPECT_TRUE(pref_service()->HasPrefPath(
      prefs::kDefaultSearchProviderPendingChoiceScreenDisplayState));

  InitService({.variation_country_id = kBelgiumCountryId,
               .client_country_id = kBelgiumCountryId,
               .force_reset = true});
  EXPECT_FALSE(pref_service()->HasPrefPath(
      prefs::kDefaultSearchProviderPendingChoiceScreenDisplayState));

  CheckExpectations(histogram_tester_,
                    {.country_mismatch = ExpectHistogramNever(),
                     .selected_index = ExpectHistogramNever(),
                     .display_state_status = ExpectHistogramNever(),
                     .impression_at_index = {}});
}
#endif  // BUILDFLAG(CHOICE_SCREEN_IN_CHROME)

// Tests if choice screen completion date is not recorded if last choice date is
// unknown.
TEST_F(SearchEngineChoiceServiceTest, IgnoresChoiceScreenCompletionDateRecord) {
  base::HistogramTester histogram_tester;
  search_engine_choice_service();
  histogram_tester.ExpectTotalCount(
      kSearchEngineChoiceCompletedOnMonthHistogram, 0);
  histogram_tester.ExpectTotalCount(
      base::StrCat({kSearchEngineChoiceCompletedOnMonthHistogram, ".Profile1"}),
      0);
}

// Tests if choice screen completion date is recorded.
TEST_F(SearchEngineChoiceServiceTest,
       RecordsChoiceScreenCompletionDateHistogram) {
  base::HistogramTester histogram_tester;

  // April 18, 2025, 13:30 Europe/Warsaw. What is specific about this timestamp
  // (in windows epoch seconds) is that in every known timezone,
  // this was April 2025.
  int64_t windows_epoch_timestamp = 13388103000;

  pref_service()->SetString(
      prefs::kDefaultSearchProviderChoiceScreenCompletionVersion, "1.0.0.0");
  pref_service()->SetInt64(
      prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp,
      windows_epoch_timestamp);

  search_engine_choice_service();
  histogram_tester.ExpectUniqueSample(
      kSearchEngineChoiceCompletedOnMonthHistogram, 202504, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({kSearchEngineChoiceCompletedOnMonthHistogram, ".Profile1"}),
      202504, 1);
}

// Tests if choice screen completion date is recorded.
TEST_F(SearchEngineChoiceServiceTest,
       RecordsChoiceScreenCompletionDateBefore2022Histogram) {
  base::HistogramTester histogram_tester;

  // July 1993. What is specific about this timestamp (in windows epoch seconds)
  // is that it is before 2022.
  int64_t windows_epoch_timestamp = 12388103000;

  pref_service()->SetString(
      prefs::kDefaultSearchProviderChoiceScreenCompletionVersion, "1.0.0.0");
  pref_service()->SetInt64(
      prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp,
      windows_epoch_timestamp);

  search_engine_choice_service();
  histogram_tester.ExpectUniqueSample(
      kSearchEngineChoiceCompletedOnMonthHistogram, 100001, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({kSearchEngineChoiceCompletedOnMonthHistogram, ".Profile1"}),
      100001, 1);
}

// Tests if choice screen completion date is recorded.
TEST_F(SearchEngineChoiceServiceTest,
       RecordsChoiceScreenCompletionDateAfter2050Histogram) {
  base::HistogramTester histogram_tester;

  // December 2056. What is specific about this timestamp (in windows epoch
  // seconds) is that it is after 2050.
  int64_t windows_epoch_timestamp = 14388103000;

  pref_service()->SetString(
      prefs::kDefaultSearchProviderChoiceScreenCompletionVersion, "1.0.0.0");
  pref_service()->SetInt64(
      prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp,
      windows_epoch_timestamp);

  search_engine_choice_service();
  histogram_tester.ExpectUniqueSample(
      kSearchEngineChoiceCompletedOnMonthHistogram, 300001, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({kSearchEngineChoiceCompletedOnMonthHistogram, ".Profile1"}),
      300001, 1);
}

// Test that the user is not reprompted if the reprompt parameter is not a valid
// JSON string.
TEST_F(SearchEngineChoiceServiceTest, NoRepromptForSyntaxError) {
  // Set the reprompt parameters with invalid syntax.
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      switches::kSearchEngineChoiceTriggerReprompt,
      {{switches::kSearchEngineChoiceTriggerRepromptParams.name, "Foo"}});
  ASSERT_EQ("Foo", switches::kSearchEngineChoiceTriggerRepromptParams.Get());

  // Initialize the preference with some previous choice.
  int64_t kPreviousTimestamp = 1;
  pref_service()->SetInt64(
      prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp,
      kPreviousTimestamp);
  pref_service()->SetString(
      prefs::kDefaultSearchProviderChoiceScreenCompletionVersion, "1.0.0.0");

  // Trigger the creation of the service, which should check for the reprompt.
  search_engine_choice_service();

  // The user should not be reprompted.
  EXPECT_EQ(kPreviousTimestamp,
            pref_service()->GetInt64(
                prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp));
  histogram_tester_.ExpectTotalCount(
      search_engines::kSearchEngineChoiceWipeReasonHistogram, 0);
  histogram_tester_.ExpectTotalCount(
      search_engines::kSearchEngineChoiceRepromptSpecificCountryHistogram, 0);
  histogram_tester_.ExpectTotalCount(
      search_engines::kSearchEngineChoiceRepromptWildcardHistogram, 0);
  histogram_tester_.ExpectUniqueSample(
      search_engines::kSearchEngineChoiceRepromptHistogram,
      RepromptResult::kInvalidDictionary, 1);
}

// Test that the user is not reprompted when no persisted metadata indicates any
// choice-related activity took place.
TEST_F(SearchEngineChoiceServiceTest, NoOpWhenNoChoiceMetadataPresent) {
  ASSERT_EQ(switches::kSearchEngineChoiceNoRepromptString,
            switches::kSearchEngineChoiceTriggerRepromptParams.Get());

  // Trigger the creation of the service, which should check for the reprompt.
  search_engine_choice_service();

  // The user should not be reprompted, no associated histogram recorded.
  histogram_tester_.ExpectTotalCount(
      search_engines::kSearchEngineChoiceWipeReasonHistogram, 0);
  histogram_tester_.ExpectTotalCount(
      search_engines::kSearchEngineChoiceRepromptSpecificCountryHistogram, 0);
  histogram_tester_.ExpectTotalCount(
      search_engines::kSearchEngineChoiceRepromptWildcardHistogram, 0);
  histogram_tester_.ExpectTotalCount(
      search_engines::kSearchEngineChoiceRepromptHistogram, 0);
  histogram_tester_.ExpectTotalCount(
      search_engines::kSearchEngineChoiceRepromptHistogram, 0);
}

// Test that the user is not reprompted by default.
TEST_F(SearchEngineChoiceServiceTest, NoRepromptByDefault) {
  ASSERT_EQ(switches::kSearchEngineChoiceNoRepromptString,
            switches::kSearchEngineChoiceTriggerRepromptParams.Get());

  // Initialize the preference with some previous choice.
  int64_t kPreviousTimestamp = 1;
  pref_service()->SetInt64(
      prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp,
      kPreviousTimestamp);
  pref_service()->SetString(
      prefs::kDefaultSearchProviderChoiceScreenCompletionVersion, "1.0.0.0");

  // Trigger the creation of the service, which should check for the reprompt.
  search_engine_choice_service();

  // The user should not be reprompted.
  EXPECT_EQ(kPreviousTimestamp,
            pref_service()->GetInt64(
                prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp));
  histogram_tester_.ExpectTotalCount(
      search_engines::kSearchEngineChoiceWipeReasonHistogram, 0);
  histogram_tester_.ExpectTotalCount(
      search_engines::kSearchEngineChoiceRepromptSpecificCountryHistogram, 0);
  histogram_tester_.ExpectTotalCount(
      search_engines::kSearchEngineChoiceRepromptWildcardHistogram, 0);
  histogram_tester_.ExpectUniqueSample(
      search_engines::kSearchEngineChoiceRepromptHistogram,
      RepromptResult::kNoReprompt, 1);
  histogram_tester_.ExpectBucketCount(
      search_engines::kSearchEngineChoiceRepromptHistogram,
      RepromptResult::kInvalidDictionary, 0);
}

// The user is reprompted if the version preference is missing.
TEST_F(SearchEngineChoiceServiceTest, RepromptForMissingChoiceVersion) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      switches::kSearchEngineChoiceTriggerReprompt,
      {{switches::kSearchEngineChoiceTriggerRepromptParams.name, "{}"}});
  ASSERT_EQ("{}", switches::kSearchEngineChoiceTriggerRepromptParams.Get());

  // Initialize the timestamp, but not the version.
  int64_t kPreviousTimestamp = 1;
  pref_service()->SetInt64(
      prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp,
      kPreviousTimestamp);

  // Trigger the creation of the service, which should check for the reprompt.
  search_engine_choice_service();

  // The user should be reprompted.
  EXPECT_FALSE(pref_service()->HasPrefPath(
      prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp));
  EXPECT_FALSE(pref_service()->HasPrefPath(
      prefs::kDefaultSearchProviderChoiceScreenCompletionVersion));
  histogram_tester_.ExpectUniqueSample(
      search_engines::kSearchEngineChoiceWipeReasonHistogram,
      SearchEngineChoiceWipeReason::kMissingMetadataVersion, 1);
  histogram_tester_.ExpectTotalCount(
      search_engines::kSearchEngineChoiceRepromptSpecificCountryHistogram, 0);
  histogram_tester_.ExpectTotalCount(
      search_engines::kSearchEngineChoiceRepromptWildcardHistogram, 0);
  histogram_tester_.ExpectTotalCount(
      search_engines::kSearchEngineChoiceRepromptHistogram, 0);
}

// The user is reprompted if the timestamp preference is missing.
TEST_F(SearchEngineChoiceServiceTest, RepromptForMissingTimestamp) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      switches::kSearchEngineChoiceTriggerReprompt,
      {{switches::kSearchEngineChoiceTriggerRepromptParams.name, "{}"}});
  ASSERT_EQ("{}", switches::kSearchEngineChoiceTriggerRepromptParams.Get());

  // Initialize the version, but not the timestamp.
  pref_service()->SetString(
      prefs::kDefaultSearchProviderChoiceScreenCompletionVersion, "1.0.0.0");

  // Trigger the creation of the service, which should check for the reprompt.
  search_engine_choice_service();

  // The user should be reprompted.
  EXPECT_FALSE(pref_service()->HasPrefPath(
      prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp));
  EXPECT_FALSE(pref_service()->HasPrefPath(
      prefs::kDefaultSearchProviderChoiceScreenCompletionVersion));
  histogram_tester_.ExpectUniqueSample(
      search_engines::kSearchEngineChoiceWipeReasonHistogram,
      SearchEngineChoiceWipeReason::kInvalidMetadata, 1);
  histogram_tester_.ExpectTotalCount(
      search_engines::kSearchEngineChoiceRepromptSpecificCountryHistogram, 0);
  histogram_tester_.ExpectTotalCount(
      search_engines::kSearchEngineChoiceRepromptWildcardHistogram, 0);
  histogram_tester_.ExpectTotalCount(
      search_engines::kSearchEngineChoiceRepromptHistogram, 0);
}

class SearchEngineChoiceServiceChoiceScreenDataTest
    : public SearchEngineChoiceServiceTest {
 public:
  void SetUp() override {
    SearchEngineChoiceServiceTest::SetUp();
    base::CommandLine::ForCurrentProcess()->RemoveSwitch(
        switches::kSearchEngineChoiceCountry);
  }

  void OverrideProgramAndSetHighlightSettingTo(bool enabled) {
    test_program_settings_.choice_screen_eligibility_config
        ->highlight_current_default = enabled;
    regional_capabilities_service().SetCacheForTesting(CountryId("FR"),
                                                       test_program_settings_);
  }

  void SetDefaultSearchProvider(
      const TemplateURLPrepopulateData::PrepopulatedEngine& engine) {
    std::unique_ptr<TemplateURLData> data =
        TemplateURLDataFromPrepopulatedEngine(engine);
    auto template_url = std::make_unique<TemplateURL>(*data);
    template_url_service().SetUserSelectedDefaultSearchProvider(
        template_url.get());
  }

 private:
  // Cached in the instance because as we override the program settings by
  // reference, the reference would otherwise become invalid. We initialize it
  // from a copy of the Waffle settings.
  regional_capabilities::ProgramSettings test_program_settings_ =
      regional_capabilities::GetSettingsForProgram(
          regional_capabilities::Program::kWaffle);
};

TEST_F(SearchEngineChoiceServiceChoiceScreenDataTest, DseHighlight) {
  base::test::ScopedFeatureList scoped_feature_list{
      switches::kCurrentDseHighlightOnChoiceScreenSupport};

  OverrideProgramAndSetHighlightSettingTo(true);

  auto& test_dse = TemplateURLPrepopulateData::google;
  SetDefaultSearchProvider(test_dse);

  // Calling `SearchEngineChoiceService::GetChoiceScreenData()` through the
  // associated method from `template_url_service` which sets up the right
  // arguments.
  auto choice_screen_data = template_url_service().GetChoiceScreenData();

  // The current default to highlight should be available, and point to an entry
  // in the list owned by the `choice_screen_data`.
  EXPECT_EQ(
      choice_screen_data->current_default_to_highlight()->prepopulate_id(),
      test_dse.id);
  bool found_current_dse = false;
  for (const auto& engine : choice_screen_data->search_engines()) {
    if (engine->prepopulate_id() == test_dse.id) {
      EXPECT_EQ(engine.get(),
                choice_screen_data->current_default_to_highlight());
      found_current_dse = true;
      break;
    }
  }
  ASSERT_TRUE(found_current_dse);
  EXPECT_TRUE(
      choice_screen_data->display_state().is_current_default_search_presented);
  EXPECT_FALSE(
      choice_screen_data->display_state().includes_non_regional_set_engine);
  histogram_tester_.ExpectUniqueSample(
      "RegionalCapabilities.Debug.DefaultHighlightingResult", true, 1);
}

TEST_F(SearchEngineChoiceServiceChoiceScreenDataTest, DseHighlight_NotOffered) {
  base::test::ScopedFeatureList scoped_feature_list{
      switches::kCurrentDseHighlightOnChoiceScreenSupport};

  OverrideProgramAndSetHighlightSettingTo(true);

  // Naver is a prepopulated engine, but it is not available in the default set.
  auto& test_dse = TemplateURLPrepopulateData::naver;
  SetDefaultSearchProvider(test_dse);

  auto choice_screen_data = template_url_service().GetChoiceScreenData();

  EXPECT_EQ(choice_screen_data->current_default_to_highlight(), nullptr);
  EXPECT_FALSE(
      choice_screen_data->display_state().is_current_default_search_presented);
  histogram_tester_.ExpectUniqueSample(
      "RegionalCapabilities.Debug.DefaultHighlightingResult", false, 1);
}

TEST_F(SearchEngineChoiceServiceChoiceScreenDataTest,
       DseHighlight_FeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      switches::kCurrentDseHighlightOnChoiceScreenSupport);
  OverrideProgramAndSetHighlightSettingTo(true);

  auto& test_dse = TemplateURLPrepopulateData::google;
  SetDefaultSearchProvider(test_dse);

  // Calling `SearchEngineChoiceService::GetChoiceScreenData()` through the
  // associated method from `template_url_service` which sets up the right
  // arguments.
  auto choice_screen_data = template_url_service().GetChoiceScreenData();

  // No engine should be provided for highlighting.
  EXPECT_EQ(choice_screen_data->current_default_to_highlight(), nullptr);
  EXPECT_FALSE(
      choice_screen_data->display_state().is_current_default_search_presented);
  EXPECT_FALSE(
      choice_screen_data->display_state().includes_non_regional_set_engine);
}

TEST_F(SearchEngineChoiceServiceChoiceScreenDataTest,
       DseHighlight_DisabledInProgram) {
  base::test::ScopedFeatureList scoped_feature_list{
      switches::kCurrentDseHighlightOnChoiceScreenSupport};
  OverrideProgramAndSetHighlightSettingTo(false);

  auto& test_dse = TemplateURLPrepopulateData::google;
  SetDefaultSearchProvider(test_dse);

  // Calling `SearchEngineChoiceService::GetChoiceScreenData()` through the
  // associated method from `template_url_service` which sets up the right
  // arguments.
  auto choice_screen_data = template_url_service().GetChoiceScreenData();

  // No engine should be provided for highlighting.
  EXPECT_EQ(choice_screen_data->current_default_to_highlight(), nullptr);
  EXPECT_FALSE(
      choice_screen_data->display_state().is_current_default_search_presented);
  EXPECT_FALSE(
      choice_screen_data->display_state().includes_non_regional_set_engine);
}

TEST_F(SearchEngineChoiceServiceChoiceScreenDataTest,
       DseHighlight_OffRegionDefault) {
  base::test::ScopedFeatureList scoped_feature_list{
      switches::kCurrentDseHighlightOnChoiceScreenSupport};
  OverrideProgramAndSetHighlightSettingTo(true);

  auto& test_dse = TemplateURLPrepopulateData::naver;
  SetDefaultSearchProvider(test_dse);

  // Calling `SearchEngineChoiceService::GetChoiceScreenData()` through the
  // associated method from `template_url_service` which sets up the right
  // arguments.
  auto choice_screen_data = template_url_service().GetChoiceScreenData();

  // No engine should be provided for highlighting.
  EXPECT_EQ(choice_screen_data->current_default_to_highlight(), nullptr);
  EXPECT_FALSE(
      choice_screen_data->display_state().is_current_default_search_presented);
  EXPECT_FALSE(
      choice_screen_data->display_state().includes_non_regional_set_engine);
}

TEST_F(SearchEngineChoiceServiceTest, WipeOnMissingDSE) {
  {
    // Set up services and make some DSE choice.
    std::unique_ptr<TemplateURLData> data =
        TemplateURLDataFromPrepopulatedEngine(
            TemplateURLPrepopulateData::google);
    auto template_url = std::make_unique<TemplateURL>(*data);
    template_url_service().SetUserSelectedDefaultSearchProvider(
        template_url.get(), ChoiceMadeLocation::kChoiceScreen);

    // Check that choice prefs are present.
    EXPECT_TRUE(pref_service()->HasPrefPath(
        prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp));
    EXPECT_TRUE(pref_service()->HasPrefPath(
        prefs::kDefaultSearchProviderChoiceScreenCompletionVersion));
    EXPECT_TRUE(pref_service()->HasPrefPath(
        DefaultSearchManager::kDefaultSearchProviderDataPrefName));

    ResetServices();
  }

  // Remove the DSE pref.
  pref_service()->ClearPref(
      DefaultSearchManager::kDefaultSearchProviderDataPrefName);

  // Instantiating the service should wipe the choice prefs.
  search_engine_choice_service();

  EXPECT_FALSE(pref_service()->HasPrefPath(
      prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp));
  EXPECT_FALSE(pref_service()->HasPrefPath(
      prefs::kDefaultSearchProviderChoiceScreenCompletionVersion));
  histogram_tester_.ExpectUniqueSample(
      search_engines::kSearchEngineChoiceWipeReasonHistogram,
      SearchEngineChoiceWipeReason::kMissingDefaultSearchEngine, 1);
}

struct DeviceRestoreTestParam {
  std::string test_suffix;
  bool restore_detected_in_current_session;
  bool choice_predates_restore;
  bool is_feature_enabled = true;
  bool expect_choice_invalidated;
};

class SearchEngineChoiceServiceDeviceRestoreTest
    : public SearchEngineChoiceServiceTest,
      public testing::WithParamInterface<DeviceRestoreTestParam> {
 public:
  SearchEngineChoiceServiceDeviceRestoreTest() {
#if !BUILDFLAG(IS_IOS)
    if (GetParam().is_feature_enabled) {
      scoped_feature_list_.InitAndEnableFeature(
          switches::kInvalidateSearchEngineChoiceOnDeviceRestoreDetection);
    } else {
      scoped_feature_list_.InitAndDisableFeature(
          switches::kInvalidateSearchEngineChoiceOnDeviceRestoreDetection);
    }
#endif  // !BUILDFLAG(IS_IOS)
  }

  static std::string GetTestSuffix(
      const testing::TestParamInfo<DeviceRestoreTestParam>& info) {
    return info.param.test_suffix;
  }

 private:
#if !BUILDFLAG(IS_IOS)
  base::test::ScopedFeatureList scoped_feature_list_;
#endif  // !BUILDFLAG(IS_IOS)
};

INSTANTIATE_TEST_SUITE_P(
    ,
    SearchEngineChoiceServiceDeviceRestoreTest,
    ::testing::ValuesIn({
        DeviceRestoreTestParam{.test_suffix = "RestoreInCurrentSession",
                               .restore_detected_in_current_session = true,
                               .choice_predates_restore = true,
                               .is_feature_enabled = true,
                               .expect_choice_invalidated = true},
        DeviceRestoreTestParam{.test_suffix = "RestoreInPreviousSession",
                               .restore_detected_in_current_session = false,
                               .choice_predates_restore = true,
                               .is_feature_enabled = true,
                               .expect_choice_invalidated = true},
        DeviceRestoreTestParam{.test_suffix = "ChoicePostdatesRestore",
                               .restore_detected_in_current_session = true,
                               .choice_predates_restore = false,
                               .is_feature_enabled = true,
                               .expect_choice_invalidated = false},
#if !BUILDFLAG(IS_IOS)
        DeviceRestoreTestParam{.test_suffix = "FeatureDisabled",
                               .restore_detected_in_current_session = true,
                               .choice_predates_restore = true,
                               .is_feature_enabled = false,
                               .expect_choice_invalidated = false},
#endif  // !BUILDFLAG(IS_IOS)
    }),
    &SearchEngineChoiceServiceDeviceRestoreTest::GetTestSuffix);

TEST_P(SearchEngineChoiceServiceDeviceRestoreTest, RepromptOnRestoreDetection) {
  ASSERT_EQ(switches::kSearchEngineChoiceNoRepromptString,
            switches::kSearchEngineChoiceTriggerRepromptParams.Get());

  ChoiceCompletionMetadataStore(*pref_service())
      .SetMetadata({base::Time::Now(), base::Version("1.0.0.0"),
                    regional_capabilities::SerializeProgram(
                        regional_capabilities::Program::kWaffle)});
  ASSERT_TRUE(pref_service()->HasPrefPath(
      prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp));

  // Trigger the creation of the service, which should check for the reprompt.
  InitService({
      .force_reset = true,
      .restore_detected_in_current_session =
          GetParam().restore_detected_in_current_session,
      .choice_predates_restore = GetParam().choice_predates_restore,
  });

  auto static_eligibility =
      search_engine_choice_service().GetStaticChoiceScreenConditions(
          policy_service(), template_url_service());
  search_engine_choice_service().RecordProfileLoadEligibility(
      static_eligibility);
#if BUILDFLAG(IS_IOS)
  search_engine_choice_service().RecordLegacyStaticEligibility(
      static_eligibility);
#endif  // BUILDFLAG(IS_IOS)

  search_engine_choice_service().RecordTriggeringEligibility(
      search_engine_choice_service().GetDynamicChoiceScreenConditions(
          template_url_service(), {.allow_unknown_current_location = false}));

  EXPECT_TRUE(pref_service()->HasPrefPath(
      prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp));
  histogram_tester_.ExpectBucketCount(
      search_engines::kSearchEngineChoiceRepromptHistogram,
      RepromptResult::kNoReprompt, 1);
  histogram_tester_.ExpectTotalCount(
      search_engines::kSearchEngineChoiceWipeReasonHistogram, 0);

  EXPECT_EQ(
      search_engine_choice_service().EvaluateSearchProviderChoiceForTesting(
          template_url_service()),
      GetParam().expect_choice_invalidated
          ? SearchEngineChoiceService::ChoiceStatus::kFromRestoredDevice
          : SearchEngineChoiceService::ChoiceStatus::kValid);

  SearchEngineChoiceScreenConditions expected_eligibility_condition =
#if !BUILDFLAG(CHOICE_SCREEN_IN_CHROME)
      SearchEngineChoiceScreenConditions::kUnsupportedBrowserType;
#else
      GetParam().expect_choice_invalidated
          ? SearchEngineChoiceScreenConditions::kEligibleForRestore
          : SearchEngineChoiceScreenConditions::kAlreadyCompleted;
#endif
  ExpectHistogramsSampleCount(
      histogram_tester_,
      search_engines::kSearchEngineChoiceScreenProfileInitConditionsHistogram,
      expected_eligibility_condition, 1);
  histogram_tester_.ExpectUniqueSample(
      "RegionalCapabilities.FunnelStage.Eligibility",
      expected_eligibility_condition, 1);
  histogram_tester_.ExpectUniqueSample(
      "RegionalCapabilities.FunnelStage.Eligibility.Profile1",
      expected_eligibility_condition, 1);
  if (GetParam().restore_detected_in_current_session &&
      GetParam().is_feature_enabled) {
    histogram_tester_.ExpectUniqueSample(
        search_engines::kChoiceScreenProfileInitConditionsPostRestoreHistogram,
        expected_eligibility_condition, 1);
  } else {
    histogram_tester_.ExpectTotalCount(
        search_engines::kChoiceScreenProfileInitConditionsPostRestoreHistogram,
        0);
  }
  ExpectHistogramsSampleCount(
      histogram_tester_,
      search_engines::kSearchEngineChoiceScreenNavigationConditionsHistogram,
      expected_eligibility_condition, 1);
  histogram_tester_.ExpectUniqueSample(
      "RegionalCapabilities.FunnelStage.Triggering",
      expected_eligibility_condition, 1);
  histogram_tester_.ExpectUniqueSample(
      "RegionalCapabilities.FunnelStage.Triggering.Profile1",
      expected_eligibility_condition, 1);
  if (GetParam().restore_detected_in_current_session &&
      GetParam().is_feature_enabled) {
    histogram_tester_.ExpectUniqueSample(
        search_engines::kChoiceScreenNavigationConditionsPostRestoreHistogram,
        expected_eligibility_condition, 1);
  } else {
    histogram_tester_.ExpectTotalCount(
        search_engines::kChoiceScreenNavigationConditionsPostRestoreHistogram,
        0);
  }
  histogram_tester_.ExpectTotalCount(
      search_engines::kSearchEngineChoiceRepromptSpecificCountryHistogram, 0);
  histogram_tester_.ExpectTotalCount(
      search_engines::kSearchEngineChoiceRepromptWildcardHistogram, 0);
  histogram_tester_.ExpectBucketCount(
      search_engines::kSearchEngineChoiceRepromptHistogram,
      RepromptResult::kInvalidDictionary, 0);
}

TEST_F(SearchEngineChoiceServiceTest,
       NoRepromptWhenCompletionIsForOtherProgram) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      switches::kSearchEngineChoiceTriggerReprompt,
      {{switches::kSearchEngineChoiceTriggerRepromptParams.name,
        R"({"BE":"1.0.0.1"})"}});
  ASSERT_EQ(R"({"BE":"1.0.0.1"})",
            switches::kSearchEngineChoiceTriggerRepromptParams.Get());

  const int taiyaki_program = regional_capabilities::SerializeProgram(
      regional_capabilities::Program::kTaiyaki);
  ChoiceCompletionMetadataStore(*pref_service())
      .SetMetadata(
          {base::Time::Now(), base::Version("1.0.0.0"), taiyaki_program});

  InitService({.variation_country_id = kBelgiumCountryId,
               .client_country_id = kBelgiumCountryId,
               .force_reset = true});

  EXPECT_TRUE(pref_service()->HasPrefPath(
      prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp));
  EXPECT_EQ(pref_service()->GetInteger(
                prefs::kDefaultSearchProviderChoiceScreenCompletionProgram),
            taiyaki_program);
  histogram_tester_.ExpectTotalCount(kSearchEngineChoiceWipeReasonHistogram, 0);
  histogram_tester_.ExpectTotalCount(kSearchEngineChoiceRepromptHistogram, 0);
}

#if BUILDFLAG(CHOICE_SCREEN_IN_CHROME)
TEST_F(SearchEngineChoiceServiceTest,
       RestoredOtherProgramChoiceIsDetectedAsFromRestoredDevice) {
  base::CommandLine::ForCurrentProcess()->RemoveSwitch(
      switches::kSearchEngineChoiceCountry);
#if !BUILDFLAG(IS_IOS)
  base::test::ScopedFeatureList scoped_feature_list{
      switches::kInvalidateSearchEngineChoiceOnDeviceRestoreDetection};
#endif

  // Select a non-Google DSE: Waffle preserves those, so `kFromRestoredDevice`
  // below proves `kOutdated` was collected from the other program's record.
  {
    GetOrInitEnvironment({.variation_country_id = kBelgiumCountryId,
                          .client_country_id = kBelgiumCountryId,
                          .force_reset = true});
    template_url_service().SetUserSelectedDefaultSearchProviderByPrepopulateId(
        TemplateURLPrepopulateData::bing.id);
    ASSERT_EQ(
        template_url_service().GetDefaultSearchProvider()->prepopulate_id(),
        TemplateURLPrepopulateData::bing.id);
    ResetServices();
  }

  GetOrInitEnvironment({.variation_country_id = kBelgiumCountryId,
                        .client_country_id = kBelgiumCountryId,
                        .force_reset = true,
                        .restore_detected_in_current_session = true,
                        .choice_predates_restore = true});
  ChoiceCompletionMetadataStore(*pref_service())
      .SetMetadata({base::Time::Now() - base::Days(1), base::Version("1.0.0.0"),
                    regional_capabilities::SerializeProgram(
                        regional_capabilities::Program::kTaiyaki)});
  // Initialize the choice service (runs `Init()`).
  search_engine_choice_service();

  EXPECT_EQ(
      search_engine_choice_service().EvaluateSearchProviderChoiceForTesting(
          template_url_service()),
      SearchEngineChoiceService::ChoiceStatus::kFromRestoredDevice);
  EXPECT_EQ(search_engine_choice_service().GetStaticChoiceScreenConditions(
                policy_service(), template_url_service()),
            SearchEngineChoiceScreenConditions::kEligibleForRestore);
}

namespace {

regional_capabilities::ProgramSettings CreateSconeChoiceScreenSettings() {
  regional_capabilities::ProgramSettings settings =
      regional_capabilities::GetSettingsForProgram(
          regional_capabilities::Program::kWaffle);
  settings.program = regional_capabilities::Program::kScone;
  settings.associated_countries = base::span_from_ref(kUnitedKingdomCountryId);
  return settings;
}

base::Time TruncateToWholeSeconds(base::Time time) {
  return base::Time::FromDeltaSinceWindowsEpoch(
      base::Seconds(time.ToDeltaSinceWindowsEpoch().InSeconds()));
}

testing::Matcher<const ChoiceCompletionMetadata&> MatchesMetadata(
    const ChoiceCompletionMetadata& expected) {
  return testing::AllOf(
      testing::Field(&ChoiceCompletionMetadata::serialized_program,
                     expected.serialized_program),
      testing::Field(&ChoiceCompletionMetadata::version, expected.version),
      testing::Field(&ChoiceCompletionMetadata::timestamp, expected.timestamp));
}

}  // namespace

class SearchEngineChoiceServiceRememberCompletionsTest
    : public SearchEngineChoiceServiceTest {
 protected:
  void SetUp() override {
    scoped_feature_list_.InitWithFeatures(
        {
            switches::kRememberChoiceCompletionsInOtherRegions,
#if !BUILDFLAG(IS_IOS)
            switches::kInvalidateSearchEngineChoiceOnDeviceRestoreDetection,
#endif
        },
        {});
    SearchEngineChoiceServiceTest::SetUp();
    base::CommandLine::ForCurrentProcess()->RemoveSwitch(
        switches::kSearchEngineChoiceCountry);
  }

  void TearDown() override {
    // Destroy services before `scone_settings_` so
    // `RegionalCapabilitiesService` does not hold dangling references.
    ResetServices();
    SearchEngineChoiceServiceTest::TearDown();
  }

  void InitServiceForUnitedKingdom() {
    GetOrInitEnvironment({.variation_country_id = kUnitedKingdomCountryId,
                          .client_country_id = kUnitedKingdomCountryId,
                          .force_reset = true});
    regional_capabilities_service().SetCacheForTesting(scone_settings_);
    search_engine_choice_service();
  }

  void InitServiceForTaiyaki() {
    GetOrInitEnvironment({.variation_country_id = kJapanCountryId,
                          .client_country_id = kJapanCountryId,
                          .force_reset = true});
    regional_capabilities_service().SetCacheForTesting(kJapanCountryId,
                                                       kTaiyakiSettings);
    search_engine_choice_service();
  }

  void SetRestoreDetectionTime(base::Time restore_detection_time) {
    static_cast<FakeSearchEngineChoiceServiceClient&>(
        search_engine_choice_service().GetClientForTesting())
        .set_restore_detection_time(restore_detection_time);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  const regional_capabilities::ProgramSettings scone_settings_ =
      CreateSconeChoiceScreenSettings();
};

TEST_F(SearchEngineChoiceServiceRememberCompletionsTest,
       RememberChoiceCompletionsAcrossRegions) {
  const int waffle_program = regional_capabilities::SerializeProgram(
      regional_capabilities::Program::kWaffle);

  // 1. Complete choice in EEA (`Program::kWaffle`) picking Google, then
  // backdate its timestamp so we can verify settings changes do not rewrite it.
  InitService({.variation_country_id = kBelgiumCountryId,
               .client_country_id = kBelgiumCountryId,
               .force_reset = true});
  template_url_service().SetUserSelectedDefaultSearchProviderByPrepopulateId(
      TemplateURLPrepopulateData::google.id, ChoiceMadeLocation::kChoiceScreen);
  ASSERT_EQ(template_url_service().GetDefaultSearchProvider()->prepopulate_id(),
            TemplateURLPrepopulateData::google.id);
  ASSERT_EQ(search_engine_choice_service().GetStaticChoiceScreenConditions(
                policy_service(), template_url_service()),
            SearchEngineChoiceScreenConditions::kAlreadyCompleted);

  ChoiceCompletionMetadataStore store(*pref_service());
  ASSERT_OK_AND_ASSIGN(ChoiceCompletionMetadata backdated_waffle,
                       store.GetMetadataForProgram(waffle_program));
  backdated_waffle.timestamp =
      TruncateToWholeSeconds(base::Time::Now() - base::Days(1));
  store.SetMetadata(backdated_waffle);

  // 2. Move to UK (`Program::kScone`): no Scone completion exists yet, so
  // prompt again and record Bing without wiping Waffle.
  InitServiceForUnitedKingdom();
  EXPECT_EQ(search_engine_choice_service().GetStaticChoiceScreenConditions(
                policy_service(), template_url_service()),
            SearchEngineChoiceScreenConditions::kEligible);
  template_url_service().SetUserSelectedDefaultSearchProviderByPrepopulateId(
      TemplateURLPrepopulateData::bing.id, ChoiceMadeLocation::kChoiceScreen);
  EXPECT_EQ(search_engine_choice_service().GetStaticChoiceScreenConditions(
                policy_service(), template_url_service()),
            SearchEngineChoiceScreenConditions::kAlreadyCompleted);

  // 3. Return to EEA (`Program::kWaffle`): remembered completion prevents
  // re-prompting and leaves Bing (from UK) as the DSE.
  InitService({.variation_country_id = kBelgiumCountryId,
               .client_country_id = kBelgiumCountryId,
               .force_reset = true});
  EXPECT_EQ(search_engine_choice_service().GetStaticChoiceScreenConditions(
                policy_service(), template_url_service()),
            SearchEngineChoiceScreenConditions::kAlreadyCompleted);
  EXPECT_EQ(template_url_service().GetDefaultSearchProvider()->prepopulate_id(),
            TemplateURLPrepopulateData::bing.id);

  // 4. A subsequent settings change in EEA keeps the existing Waffle record
  // untouched rather than re-recording completion metadata or telemetry.
  base::HistogramTester settings_histogram_tester;
  template_url_service().SetUserSelectedDefaultSearchProviderByPrepopulateId(
      TemplateURLPrepopulateData::google.id,
      ChoiceMadeLocation::kSearchSettings);
  settings_histogram_tester.ExpectTotalCount(
      kSearchEngineChoiceScreenDefaultSearchEngineTypeHistogram, 0);
  EXPECT_THAT(store.GetMetadataForProgram(waffle_program),
              base::test::ValueIs(MatchesMetadata(backdated_waffle)));
  histogram_tester_.ExpectTotalCount(kSearchEngineChoiceWipeReasonHistogram, 0);
}

TEST_F(SearchEngineChoiceServiceRememberCompletionsTest,
       RenewImportedActiveProgramPreservesPostRestoreSibling) {
  const base::Time restore_time =
      TruncateToWholeSeconds(base::Time::Now() - base::Hours(2));
  const ChoiceCompletionMetadata old_waffle{
      .timestamp = restore_time - base::Hours(1),
      .version = base::Version("1.0.0.0"),
      .serialized_program = regional_capabilities::SerializeProgram(
          regional_capabilities::Program::kWaffle),
  };
  const ChoiceCompletionMetadata post_restore_scone{
      .timestamp = restore_time + base::Hours(1),
      .version = base::Version("2.0.0.0"),
      .serialized_program = regional_capabilities::SerializeProgram(
          regional_capabilities::Program::kScone),
  };
  ChoiceCompletionMetadataStore store(*pref_service());
  store.SetMetadata(old_waffle);
  store.SetMetadata(post_restore_scone);

  ChoiceScreenDisplayState be_display_state(
      {SEARCH_ENGINE_GOOGLE, SEARCH_ENGINE_BING}, kBelgiumCountryId,
      /*is_current_default_search_presented=*/false,
      /*includes_non_regional_set_engine=*/false,
      /*selected_engine_index=*/0);
  pref_service()->SetDict(
      prefs::kDefaultSearchProviderPendingChoiceScreenDisplayState,
      be_display_state.ToDict());
#if BUILDFLAG(IS_IOS)
  pref_service()->SetInteger(
      prefs::kDefaultSearchProviderChoiceScreenSkippedCount, 3);
#endif

  // Mismatched variations country keeps the display state pending through
  // `Init()`.
  InitService({.variation_country_id = CountryId("FR"),
               .client_country_id = kBelgiumCountryId,
               .force_reset = true});
  SetRestoreDetectionTime(restore_time);
  ASSERT_EQ(search_engine_choice_service().GetStaticChoiceScreenConditions(
                policy_service(), template_url_service()),
            SearchEngineChoiceScreenConditions::kEligibleForRestore);
  ASSERT_TRUE(pref_service()->HasPrefPath(
      prefs::kDefaultSearchProviderPendingChoiceScreenDisplayState));

  template_url_service().SetUserSelectedDefaultSearchProviderByPrepopulateId(
      TemplateURLPrepopulateData::google.id, ChoiceMadeLocation::kChoiceScreen);

  EXPECT_FALSE(pref_service()->HasPrefPath(
      prefs::kDefaultSearchProviderPendingChoiceScreenDisplayState));
#if BUILDFLAG(IS_IOS)
  EXPECT_FALSE(pref_service()->HasPrefPath(
      prefs::kDefaultSearchProviderChoiceScreenSkippedCount));
#endif
  // Recording the new display state does not trip the same-region re-entry
  // check.
  search_engine_choice_service().MaybeRecordChoiceScreenDisplayState(
      be_display_state);
  histogram_tester_.ExpectUniqueSample(
      kSearchEngineChoiceWipeReasonHistogram,
      SearchEngineChoiceWipeReason::kChoiceRemadeAfterImport, 1);
  EXPECT_THAT(store.GetMetadataForProgram(old_waffle.serialized_program),
              base::test::ValueIs(testing::AllOf(
                  testing::Field(&ChoiceCompletionMetadata::version,
                                 version_info::GetVersion()),
                  testing::Field(&ChoiceCompletionMetadata::timestamp,
                                 testing::Gt(old_waffle.timestamp)))));
  EXPECT_THAT(
      store.GetMetadataForProgram(post_restore_scone.serialized_program),
      base::test::ValueIs(MatchesMetadata(post_restore_scone)));
}

TEST_F(SearchEngineChoiceServiceRememberCompletionsTest,
       SettingsChangeInPreservedImportedProgramLeavesRecordsIntact) {
  const base::Time restore_time =
      TruncateToWholeSeconds(base::Time::Now() - base::Hours(2));
  const ChoiceCompletionMetadata old_waffle{
      .timestamp = restore_time - base::Hours(1),
      .version = base::Version("1.0.0.0"),
      .serialized_program = regional_capabilities::SerializeProgram(
          regional_capabilities::Program::kWaffle),
  };
  const ChoiceCompletionMetadata old_taiyaki{
      .timestamp = restore_time - base::Hours(1),
      .version = base::Version("1.0.0.0"),
      .serialized_program = regional_capabilities::SerializeProgram(
          regional_capabilities::Program::kTaiyaki),
  };
  ChoiceCompletionMetadataStore store(*pref_service());
  store.SetMetadata(old_waffle);
  store.SetMetadata(old_taiyaki);

  InitServiceForTaiyaki();
  SetRestoreDetectionTime(restore_time);
  ASSERT_EQ(search_engine_choice_service().GetStaticChoiceScreenConditions(
                policy_service(), template_url_service()),
            SearchEngineChoiceScreenConditions::kAlreadyCompletedImported);

  template_url_service().SetUserSelectedDefaultSearchProviderByPrepopulateId(
      TemplateURLPrepopulateData::bing.id, ChoiceMadeLocation::kSearchSettings);

  histogram_tester_.ExpectTotalCount(kSearchEngineChoiceWipeReasonHistogram, 0);
  // Proves the record was kept via `should_preserve_imported_choice` rather
  // than skipped by the settings exclusion.
  histogram_tester_.ExpectBucketCount(
      "RegionalCapabilities.Debug.ProgramSpecificExclusion",
      regional_capabilities::ProgramSpecificExclusion::
          kNotRecordingChoiceFromSettings,
      0);
  EXPECT_THAT(store.GetMetadataForProgram(old_taiyaki.serialized_program),
              base::test::ValueIs(MatchesMetadata(old_taiyaki)));
  EXPECT_THAT(store.GetMetadataForProgram(old_waffle.serialized_program),
              base::test::ValueIs(MatchesMetadata(old_waffle)));
}

TEST_F(SearchEngineChoiceServiceRememberCompletionsTest,
       CompletingOtherProgramPreservesImportedRecord) {
  const base::Time restore_time =
      TruncateToWholeSeconds(base::Time::Now() - base::Hours(2));
  const ChoiceCompletionMetadata old_waffle{
      .timestamp = restore_time - base::Hours(1),
      .version = base::Version("1.0.0.0"),
      .serialized_program = regional_capabilities::SerializeProgram(
          regional_capabilities::Program::kWaffle),
  };
  ChoiceCompletionMetadataStore store(*pref_service());
  store.SetMetadata(old_waffle);

  InitServiceForUnitedKingdom();
  SetRestoreDetectionTime(restore_time);
  ASSERT_EQ(search_engine_choice_service().GetStaticChoiceScreenConditions(
                policy_service(), template_url_service()),
            SearchEngineChoiceScreenConditions::kEligibleForRestore);

  template_url_service().SetUserSelectedDefaultSearchProviderByPrepopulateId(
      TemplateURLPrepopulateData::google.id, ChoiceMadeLocation::kChoiceScreen);

  histogram_tester_.ExpectTotalCount(kSearchEngineChoiceWipeReasonHistogram, 0);
  EXPECT_THAT(store.GetMetadataForProgram(old_waffle.serialized_program),
              base::test::ValueIs(MatchesMetadata(old_waffle)));
  EXPECT_THAT(
      store.GetMetadataForProgram(regional_capabilities::SerializeProgram(
          regional_capabilities::Program::kScone)),
      base::test::ValueIs(
          testing::AllOf(testing::Field(&ChoiceCompletionMetadata::version,
                                        version_info::GetVersion()),
                         testing::Field(&ChoiceCompletionMetadata::timestamp,
                                        testing::Gt(old_waffle.timestamp)))));
}
#endif  // BUILDFLAG(CHOICE_SCREEN_IN_CHROME)

struct RepromptTestParam {
  // Whether the user should be reprompted or not.
  std::optional<SearchEngineChoiceWipeReason> wipe_reason;
  // Internal results of the reprompt computation.
  std::optional<RepromptResult> wildcard_result;
  std::optional<RepromptResult> country_result;
  // Version of the choice.
  const std::string_view choice_version;
  // The reprompt params, as sent by the server.  Use `CURRENT_VERSION` for the
  // current Chrome version, and `FUTURE_VERSION` for a future version.
  const char* param_dict;
};

class SearchEngineChoiceUtilsParamTest
    : public SearchEngineChoiceServiceTest,
      public testing::WithParamInterface<RepromptTestParam> {};

TEST_P(SearchEngineChoiceUtilsParamTest, Reprompt) {
  // Set the reprompt parameters.
  std::string param_dict = base::CollapseWhitespaceASCII(
      GetParam().param_dict, /*trim_sequences_with_line_breaks=*/true);
  base::ReplaceFirstSubstringAfterOffset(&param_dict, /*start_offset=*/0,
                                         "CURRENT_VERSION",
                                         version_info::GetVersionNumber());
  base::Version future_version(
      {version_info::GetMajorVersionNumberAsInt() + 5u, 2, 3, 4});
  ASSERT_TRUE(future_version.IsValid());
  base::ReplaceFirstSubstringAfterOffset(&param_dict, /*start_offset=*/0,
                                         "FUTURE_VERSION",
                                         future_version.GetString());

  std::string feature_param_value = param_dict.empty() ? "{}" : param_dict;

  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      switches::kSearchEngineChoiceTriggerReprompt,
      {{switches::kSearchEngineChoiceTriggerRepromptParams.name,
        feature_param_value}});
  ASSERT_EQ(feature_param_value,
            switches::kSearchEngineChoiceTriggerRepromptParams.Get());

  // Initialize the preference with some previous choice.
  int64_t kPreviousTimestamp = 1;
  pref_service()->SetInt64(
      prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp,
      kPreviousTimestamp);
  std::string_view choice_version = GetParam().choice_version;
  if (choice_version == "CURRENT_VERSION") {
    choice_version = version_info::GetVersionNumber();
  }
  pref_service()->SetString(
      prefs::kDefaultSearchProviderChoiceScreenCompletionVersion,
      choice_version);

  // Trigger the creation of the service, which should check for the reprompt.
  search_engine_choice_service();

  if (GetParam().wipe_reason) {
    // User is reprompted, prefs were wiped.
    EXPECT_FALSE(pref_service()->HasPrefPath(
        prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp));
    EXPECT_FALSE(pref_service()->HasPrefPath(
        prefs::kDefaultSearchProviderChoiceScreenCompletionVersion));
    histogram_tester_.ExpectUniqueSample(
        search_engines::kSearchEngineChoiceWipeReasonHistogram,
        *GetParam().wipe_reason, 1);
  } else {
    // User is not reprompted, prefs were not wiped.
    EXPECT_EQ(
        kPreviousTimestamp,
        pref_service()->GetInt64(
            prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp));
    EXPECT_EQ(choice_version,
              pref_service()->GetString(
                  prefs::kDefaultSearchProviderChoiceScreenCompletionVersion));
    histogram_tester_.ExpectTotalCount(
        search_engines::kSearchEngineChoiceWipeReasonHistogram, 0);
  }

  int total_reprompt_record_count = 0;
  if (GetParam().wildcard_result) {
    ++total_reprompt_record_count;
    histogram_tester_.ExpectUniqueSample(
        search_engines::kSearchEngineChoiceRepromptWildcardHistogram,
        *GetParam().wildcard_result, 1);
    EXPECT_GE(histogram_tester_.GetBucketCount(
                  search_engines::kSearchEngineChoiceRepromptHistogram,
                  *GetParam().wildcard_result),
              1);
  } else {
    histogram_tester_.ExpectTotalCount(
        search_engines::kSearchEngineChoiceRepromptWildcardHistogram, 0);
  }
  if (GetParam().country_result) {
    ++total_reprompt_record_count;
    histogram_tester_.ExpectUniqueSample(
        search_engines::kSearchEngineChoiceRepromptSpecificCountryHistogram,
        *GetParam().country_result, 1);
    EXPECT_GE(histogram_tester_.GetBucketCount(
                  search_engines::kSearchEngineChoiceRepromptHistogram,
                  *GetParam().country_result),
              1);
  } else {
    histogram_tester_.ExpectTotalCount(
        search_engines::kSearchEngineChoiceRepromptSpecificCountryHistogram, 0);
  }
  histogram_tester_.ExpectTotalCount(
      search_engines::kSearchEngineChoiceRepromptHistogram,
      total_reprompt_record_count);
}

constexpr RepromptTestParam kRepromptTestParams[] = {
    // Reprompt all countries with the wildcard.
    {SearchEngineChoiceWipeReason::kFinchBasedReprompt,
     RepromptResult::kReprompt, RepromptResult::kNoDictionaryKey, "1.0.0.0",
     R"( {"*":"1.0.0.1"} )"},
    // Reprompt works with all version components.
    {SearchEngineChoiceWipeReason::kFinchBasedReprompt,
     RepromptResult::kReprompt, RepromptResult::kNoDictionaryKey, "1.0.0.100",
     R"( {"*":"1.0.1.0"} )"},
    {SearchEngineChoiceWipeReason::kFinchBasedReprompt,
     RepromptResult::kReprompt, RepromptResult::kNoDictionaryKey, "1.0.200.0",
     R"( {"*":"1.1.0.0"} )"},
    {SearchEngineChoiceWipeReason::kFinchBasedReprompt,
     RepromptResult::kReprompt, RepromptResult::kNoDictionaryKey, "1.300.0.0",
     R"( {"*":"2.0.0.0"} )"},
    {SearchEngineChoiceWipeReason::kFinchBasedReprompt,
     RepromptResult::kReprompt, RepromptResult::kNoDictionaryKey, "10.10.1.1",
     R"( {"*":"30.45.678.9100"} )"},
    // Reprompt a specific country.
    {SearchEngineChoiceWipeReason::kFinchBasedReprompt, std::nullopt,
     RepromptResult::kReprompt, "1.0.0.0", R"( {"BE":"1.0.0.1"} )"},
    // Reprompt for params inclusive of current version
    {SearchEngineChoiceWipeReason::kFinchBasedReprompt, std::nullopt,
     RepromptResult::kReprompt, "1.0.0.0", R"( {"BE":"CURRENT_VERSION"} )"},
    // Reprompt when the choice version is malformed.
    {SearchEngineChoiceWipeReason::kInvalidMetadataVersion, std::nullopt,
     std::nullopt, "Blah", ""},
    // Reprompt when both the country and the wild card are specified, as long
    // as one of them qualifies.
    {SearchEngineChoiceWipeReason::kFinchBasedReprompt, std::nullopt,
     RepromptResult::kReprompt, "1.0.0.0",
     R"( {"*":"1.0.0.1","BE":"1.0.0.1"} )"},
    {SearchEngineChoiceWipeReason::kFinchBasedReprompt, std::nullopt,
     RepromptResult::kReprompt, "1.0.0.0",
     R"( {"*":"FUTURE_VERSION","BE":"1.0.0.1"} )"},
    // Still works with irrelevant parameters for other countries.
    {SearchEngineChoiceWipeReason::kFinchBasedReprompt, std::nullopt,
     RepromptResult::kReprompt, "1.0.0.0",
     R"(
       {
         "FR":"FUTURE_VERSION",
         "INVALID_COUNTRY":"INVALID_VERSION",
         "US":"FUTURE_VERSION",
         "BE":"1.0.0.1"
       } )"},

    // Don't reprompt when the choice was made in the current version.
    {std::nullopt, RepromptResult::kRecentChoice,
     RepromptResult::kNoDictionaryKey, "CURRENT_VERSION",
     "{\"*\":\"CURRENT_VERSION\"}"},
    // Don't reprompt when the choice was recent enough.
    {std::nullopt, RepromptResult::kRecentChoice,
     RepromptResult::kNoDictionaryKey, "2.0.0.0", R"( {"*":"1.0.0.1"} )"},
    // Don't reprompt for another country.
    {std::nullopt, RepromptResult::kNoDictionaryKey,
     RepromptResult::kNoDictionaryKey, "1.0.0.0", R"( {"FR":"1.0.0.1"} )"},
    {std::nullopt, RepromptResult::kNoDictionaryKey,
     RepromptResult::kNoDictionaryKey, "1.0.0.0", R"( {"US":"1.0.0.1"} )"},
    {std::nullopt, RepromptResult::kNoDictionaryKey,
     RepromptResult::kNoDictionaryKey, "1.0.0.0", R"( {"XX":"1.0.0.1"} )"},
    {std::nullopt, RepromptResult::kNoDictionaryKey,
     RepromptResult::kNoDictionaryKey, "1.0.0.0",
     R"( {"INVALID_COUNTRY":"1.0.0.1"} )"},
    {std::nullopt, std::nullopt, RepromptResult::kChromeTooOld, "1.0.0.0",
     R"( {"FR":"1.0.0.1","BE":"FUTURE_VERSION"} )"},
    // Don't reprompt for future versions.
    {std::nullopt, RepromptResult::kChromeTooOld,
     RepromptResult::kNoDictionaryKey, "1.0.0.0",
     R"( {"*":"FUTURE_VERSION"} )"},
    // Wildcard is overridden by specific country.
    {std::nullopt, std::nullopt, RepromptResult::kChromeTooOld, "1.0.0.0",
     R"( {"*":"1.0.0.1","BE":"FUTURE_VERSION"} )"},
    // Combination of right version for wrong country and wrong version for
    // right country.
    {std::nullopt, std::nullopt, RepromptResult::kChromeTooOld, "2.0.0.0",
     R"(
       {
          "*":"1.1.0.0",
          "BE":"FUTURE_VERSION",
          "FR":"2.0.0.1"
        } )"},
    // Empty dictionary.
    {std::nullopt, RepromptResult::kNoDictionaryKey,
     RepromptResult::kNoDictionaryKey, "1.0.0.0", "{}"},
    // Empty parameter.
    {std::nullopt, RepromptResult::kNoDictionaryKey,
     RepromptResult::kNoDictionaryKey, "1.0.0.0", ""},
    // Wrong number of components.
    {std::nullopt, RepromptResult::kInvalidVersion,
     RepromptResult::kNoDictionaryKey, "1.0.0.0", R"( {"*":"2.0"} )"},
    // Wildcard in version.
    {std::nullopt, RepromptResult::kInvalidVersion,
     RepromptResult::kNoDictionaryKey, "1.0.0.0", R"( {"*":"2.0.0.*"} )"},
};

INSTANTIATE_TEST_SUITE_P(,
                         SearchEngineChoiceUtilsParamTest,
                         ::testing::ValuesIn(kRepromptTestParams));

struct FunnelTestParam {
  std::string test_suffix;
  SearchEngineChoiceScreenConditions condition;
  HistogramExpectation expected_if_static;
  HistogramExpectation expected_if_dynamic;
};

class SearchEngineChoiceServiceFunnelTest
    : public SearchEngineChoiceServiceTest,
      public testing::WithParamInterface<FunnelTestParam> {
 public:
  static std::string GetTestSuffix(
      const testing::TestParamInfo<FunnelTestParam>& info) {
    return info.param.test_suffix;
  }
};

TEST_P(SearchEngineChoiceServiceFunnelTest, RecordsFunnelStage) {
  InitService({.force_reset = true});

  {
    base::HistogramTester scoped_histogram_tester;
    search_engine_choice_service().RecordProfileLoadEligibility(
        GetParam().condition);
    CheckHistogramExpectation(scoped_histogram_tester,
                              "RegionalCapabilities.FunnelStage.Reported",
                              GetParam().expected_if_static);
    CheckHistogramExpectation(
        scoped_histogram_tester,
        "RegionalCapabilities.FunnelStage.Reported.Profile1",
        GetParam().expected_if_static);
  }

  {
    base::HistogramTester scoped_histogram_tester;
    search_engine_choice_service().RecordTriggeringEligibility(
        GetParam().condition);
    CheckHistogramExpectation(scoped_histogram_tester,
                              "RegionalCapabilities.FunnelStage.Reported",
                              GetParam().expected_if_dynamic);
    CheckHistogramExpectation(
        scoped_histogram_tester,
        "RegionalCapabilities.FunnelStage.Reported.Profile1",
        GetParam().expected_if_dynamic);
  }
}

INSTANTIATE_TEST_SUITE_P(
    ,
    SearchEngineChoiceServiceFunnelTest,
    testing::ValuesIn<FunnelTestParam>({
        {.test_suffix = "NotInRegionalScope",
         .condition = SearchEngineChoiceScreenConditions::kNotInRegionalScope,
         .expected_if_static =
             ExpectHistogramUnique(FunnelStage::kNotInRegionalScope),
         .expected_if_dynamic =
             ExpectHistogramUnique(FunnelStage::kNotInRegionalScope)},

        {.test_suffix = "AlreadyCompleted",
         .condition = SearchEngineChoiceScreenConditions::kAlreadyCompleted,
         .expected_if_static =
             ExpectHistogramUnique(FunnelStage::kAlreadyCompleted),
         .expected_if_dynamic =
             ExpectHistogramUnique(FunnelStage::kAlreadyCompleted)},

        {.test_suffix = "AlreadyCompletedImported",
         .condition =
             SearchEngineChoiceScreenConditions::kAlreadyCompletedImported,
         .expected_if_static =
             ExpectHistogramUnique(FunnelStage::kAlreadyCompleted),
         .expected_if_dynamic =
             ExpectHistogramUnique(FunnelStage::kAlreadyCompleted)},

        {.test_suffix = "Eligible",
         .condition = SearchEngineChoiceScreenConditions::kEligible,
         .expected_if_static = ExpectHistogramNever(),
         .expected_if_dynamic = ExpectHistogramUnique(FunnelStage::kEligible)},

        {.test_suffix = "HasCustomSearchEngine",
         .condition =
             SearchEngineChoiceScreenConditions::kHasCustomSearchEngine,
         .expected_if_static = ExpectHistogramUnique(FunnelStage::kNotEligible),
         .expected_if_dynamic =
             ExpectHistogramUnique(FunnelStage::kNotEligible)},
        {.test_suffix = "ControlledByPolicy",
         .condition = SearchEngineChoiceScreenConditions::kControlledByPolicy,
         .expected_if_static = ExpectHistogramUnique(FunnelStage::kNotEligible),
         .expected_if_dynamic =
             ExpectHistogramUnique(FunnelStage::kNotEligible)},
        {.test_suffix = "ExtensionControlled",
         .condition = SearchEngineChoiceScreenConditions::kExtensionControlled,
         .expected_if_static = ExpectHistogramUnique(FunnelStage::kNotEligible),
         .expected_if_dynamic =
             ExpectHistogramUnique(FunnelStage::kNotEligible)},
        {.test_suffix = "UnsupportedBrowserType",
         .condition =
             SearchEngineChoiceScreenConditions::kUnsupportedBrowserType,
         .expected_if_static = ExpectHistogramUnique(FunnelStage::kNotEligible),
         .expected_if_dynamic =
             ExpectHistogramUnique(FunnelStage::kNotEligible)},
        {.test_suffix = "FeatureSuppressed",
         .condition = SearchEngineChoiceScreenConditions::kFeatureSuppressed,
         .expected_if_static = ExpectHistogramUnique(FunnelStage::kNotEligible),
         .expected_if_dynamic =
             ExpectHistogramUnique(FunnelStage::kNotEligible)},
        {.test_suffix = "SuppressedByOtherDialog",
         .condition =
             SearchEngineChoiceScreenConditions::kSuppressedByOtherDialog,
         .expected_if_static = ExpectHistogramUnique(FunnelStage::kNotEligible),
         .expected_if_dynamic =
             ExpectHistogramUnique(FunnelStage::kNotEligible)},
        {.test_suffix = "BrowserWindowTooSmall",
         .condition =
             SearchEngineChoiceScreenConditions::kBrowserWindowTooSmall,
         .expected_if_static = ExpectHistogramUnique(FunnelStage::kNotEligible),
         .expected_if_dynamic =
             ExpectHistogramUnique(FunnelStage::kNotEligible)},
        {.test_suffix = "HasDistributionCustomSearchEngine",
         .condition = SearchEngineChoiceScreenConditions::
             kHasDistributionCustomSearchEngine,
         .expected_if_static = ExpectHistogramUnique(FunnelStage::kNotEligible),
         .expected_if_dynamic =
             ExpectHistogramUnique(FunnelStage::kNotEligible)},
        {.test_suffix = "HasRemovedPrepopulatedSearchEngine",
         .condition = SearchEngineChoiceScreenConditions::
             kHasRemovedPrepopulatedSearchEngine,
         .expected_if_static = ExpectHistogramUnique(FunnelStage::kNotEligible),
         .expected_if_dynamic =
             ExpectHistogramUnique(FunnelStage::kNotEligible)},
        {.test_suffix = "HasNonGoogleSearchEngine",
         .condition =
             SearchEngineChoiceScreenConditions::kHasNonGoogleSearchEngine,
         .expected_if_static = ExpectHistogramUnique(FunnelStage::kNotEligible),
         .expected_if_dynamic =
             ExpectHistogramUnique(FunnelStage::kNotEligible)},
        {.test_suffix = "AppStartedByExternalIntent",
         .condition =
             SearchEngineChoiceScreenConditions::kAppStartedByExternalIntent,
         .expected_if_static = ExpectHistogramUnique(FunnelStage::kNotEligible),
         .expected_if_dynamic =
             ExpectHistogramUnique(FunnelStage::kNotEligible)},
        {.test_suffix = "AlreadyBeingShown",
         .condition = SearchEngineChoiceScreenConditions::kAlreadyBeingShown,
         .expected_if_static = ExpectHistogramUnique(FunnelStage::kNotEligible),
         .expected_if_dynamic =
             ExpectHistogramUnique(FunnelStage::kNotEligible)},
        {.test_suffix = "UsingPersistedGuestSessionChoice",
         .condition = SearchEngineChoiceScreenConditions::
             kUsingPersistedGuestSessionChoice,
         .expected_if_static = ExpectHistogramUnique(FunnelStage::kNotEligible),
         .expected_if_dynamic =
             ExpectHistogramUnique(FunnelStage::kNotEligible)},
    }),
    &SearchEngineChoiceServiceFunnelTest::GetTestSuffix);

}  // namespace search_engines
