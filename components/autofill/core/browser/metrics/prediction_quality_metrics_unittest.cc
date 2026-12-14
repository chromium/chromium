// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/metrics/prediction_quality_metrics.h"

#include <ranges>
#include <string>

#include "base/base64.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "components/autofill/core/browser/autofill_field.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/browser/form_parsing/autofill_parsing_util.h"
#include "components/autofill/core/browser/form_structure_test_api.h"
#include "components/autofill/core/browser/heuristic_source.h"
#include "components/autofill/core/browser/metrics/autofill_metrics_test_base.h"
#include "components/autofill/core/browser/test_utils/autofill_form_test_util.h"
#include "components/autofill/core/browser/test_utils/autofill_test_util.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/autofill_test_util.h"
#include "components/autofill/core/common/form_data_test_api.h"
#include "components/autofill/core/common/html_field_types.h"
#include "components/autofill/core/common/mojom/autofill_types.mojom-shared.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace autofill::autofill_metrics {

// This is defined in the prediction_quality_metrics.cc implementation file.
int GetFieldTypeGroupPredictionQualityMetric(FieldType field_type,
                                             FieldTypeQualityMetric metric);

namespace {

using ::autofill::test::CreateTestFormField;
using ::base::Bucket;
using ::base::BucketsAre;
using ::testing::ElementsAre;
using ::testing::Values;
using ::testing::WithParamInterface;

class PredictionQualityMetricsTest : public AutofillMetricsBaseTest,
                                     public testing::Test {
 public:
  using AutofillMetricsBaseTest::AutofillMetricsBaseTest;
  ~PredictionQualityMetricsTest() override = default;

  void SetUp() override { SetUpHelper(); }
  void TearDown() override { TearDownHelper(); }
};

// Test that we behave sanely when the cached form differs from the submitted
// one.
TEST_F(PredictionQualityMetricsTest, SaneMetricsWithCacheMismatch) {
  base::test::ScopedFeatureList scoped_feature_list;
  base::FieldTrialParams model_predictions_feature_params;
  model_predictions_feature_params["model_active"] = "false";
  scoped_feature_list.InitWithFeaturesAndParameters(
      {
          // Enable the model, but not as the active heuristic source.
          {features::kAutofillModelPredictions,
           {model_predictions_feature_params}},
      },
      {});

  FormData form = CreateForm(
      {CreateTestFormField("Both match", "match", "Elvis Aaron Presley",
                           FormControlType::kInputText),
       CreateTestFormField("Both mismatch", "mismatch", "buddy@gmail.com",
                           FormControlType::kInputText),
       CreateTestFormField("Only heuristics match", "mixed", "Memphis",
                           FormControlType::kInputText),
       CreateTestFormField("Unknown", "unknown", "garbage",
                           FormControlType::kInputText)});
  test_api(form).field(0).set_is_autofilled_according_to_renderer(true);

  std::vector<FieldType> heuristic_types = {NAME_FULL, PHONE_HOME_NUMBER,
                                            ADDRESS_HOME_CITY, UNKNOWN_TYPE};
  std::vector<FieldType> server_types = {NAME_FULL, PHONE_HOME_NUMBER,
                                         PHONE_HOME_NUMBER, UNKNOWN_TYPE};

  std::unique_ptr<FormStructure> form_structure =
      std::make_unique<FormStructure>(test::WithoutValues(form));

  for (auto [field, heuristic_type, server_type] : std::views::zip(
           form_structure->fields(), heuristic_types, server_types)) {
    field->set_heuristic_type(GetActiveHeuristicSource(), heuristic_type);
    field->set_server_predictions({test::CreateFieldPrediction(server_type)});
  }
  test_api(autofill_manager()).AddSeenFormStructure(std::move(form_structure));

  // Add a field and re-arrange the remaining form fields before submitting. The
  // five submitted fields are filled with
  // - EMPTY_TYPE (Tennessee) - While this is an ADDRESS_HOME_STATE in theory,
  //     this field is added at runtime. As the value "Tennessee" is seen
  //     for the first time when the form is submitted, the field's initial
  //     value equates the current value. Therefore, the field is considered as
  //     not-typed and therefore empty. Also no ML heuristics are executed on
  //     the field because it just appears at form submission time.
  // - ADDRESS_HOME_CITY (Memphis)
  // - EMAIL_ADDRESS (buddy@gmail.com)
  // - garbage
  // - NAME_FULL (Elvis Aaron Presley)
  std::vector<FormFieldData> cached_fields = form.fields();
  form.set_fields({CreateTestFormField("New field", "new field", "Tennessee",
                                       FormControlType::kInputText),
                   cached_fields[2], cached_fields[1], cached_fields[3],
                   cached_fields[0]});
  std::vector<FieldType> actual_types = {NAME_FULL, EMAIL_ADDRESS,
                                         ADDRESS_HOME_CITY, UNKNOWN_TYPE};

  base::HistogramTester histogram_tester;
  SubmitForm(form);

  std::vector<std::string> sources = {"Heuristic", "Server", "Overall"};

  for (const std::string& source : sources) {
    SCOPED_TRACE(testing::Message() << source);
    using enum FieldTypeQualityMetric;

    EXPECT_THAT(
        histogram_tester.GetAllSamples(
            "Autofill.FieldPredictionQuality.Aggregate." + source),
        BucketsAre(
            Bucket(TRUE_NEGATIVE_UNKNOWN, 1), Bucket(TRUE_NEGATIVE_EMPTY, 1),
            Bucket(TRUE_POSITIVE, source == "Heuristic" ? 2 : 1),
            Bucket(FALSE_NEGATIVE_MISMATCH, source == "Heuristic" ? 1 : 2)));

    auto b = [](FieldType type, FieldTypeQualityMetric metric,
                size_t count = 1) {
      return Bucket(GetFieldTypeGroupPredictionQualityMetric(type, metric),
                    count);
    };
    EXPECT_THAT(histogram_tester.GetAllSamples(
                    "Autofill.FieldPredictionQuality.ByFieldType." + source),
                BucketsAre(b(ADDRESS_HOME_CITY, source == "Heuristic"
                                                    ? TRUE_POSITIVE
                                                    : FALSE_NEGATIVE_MISMATCH),
                           b(PHONE_HOME_NUMBER, FALSE_POSITIVE_MISMATCH,
                             source != "Heuristic" ? 2 : 1),
                           b(EMAIL_ADDRESS, FALSE_NEGATIVE_MISMATCH),
                           b(NAME_FULL, TRUE_POSITIVE)));

    std::vector<FieldType>& predicted_types = [&]() -> std::vector<FieldType>& {
      if (source == "Heuristic") {
        return heuristic_types;
      } else if (source == "Server") {
        return server_types;
      } else if (source == "Overall") {
        return server_types;
      }
      NOTREACHED();
    }();
    EXPECT_THAT(
        histogram_tester.GetAllSamples("Autofill.FieldPrediction." + source),
        BucketsAre(source == "Server"
                       ? Bucket((NO_SERVER_DATA << 16) | EMPTY_TYPE, 1)
                       : Bucket((UNKNOWN_TYPE << 16) | EMPTY_TYPE, 1),
                   Bucket((predicted_types[0] << 16) | actual_types[0], 1),
                   Bucket((predicted_types[1] << 16) | actual_types[1], 1),
                   Bucket((predicted_types[2] << 16) | actual_types[2], 1),
                   Bucket((predicted_types[3] << 16) | actual_types[3], 1)));
  }
}

TEST_F(PredictionQualityMetricsTest,
       LogHeuristicPredictionQualityMetrics_PerLabelSource) {
  constexpr std::string_view kMetricName =
      "Autofill.FieldPredictionQuality.Aggregate.Heuristic.PTag";

  AutofillField field;
  field.set_label_source(FormFieldData::LabelSource::kPTag);
  field.set_heuristic_type(GetActiveHeuristicSource(), NAME_FULL);

  // Actual type matches.
  {
    field.set_possible_types({NAME_FULL});
    base::HistogramTester histogram_tester;
    LogHeuristicPredictionQualityPerLabelSourceMetric(field);
    histogram_tester.ExpectUniqueSample(kMetricName, true, 1);
  }
  // Actual type doesn't match.
  {
    field.set_possible_types({NAME_FIRST});
    base::HistogramTester histogram_tester;
    LogHeuristicPredictionQualityPerLabelSourceMetric(field);
    histogram_tester.ExpectUniqueSample(kMetricName, false, 1);
  }
  // Unknown type -> metric not logged.
  {
    field.set_possible_types({UNKNOWN_TYPE});
    base::HistogramTester histogram_tester;
    LogHeuristicPredictionQualityPerLabelSourceMetric(field);
    histogram_tester.ExpectTotalCount(kMetricName, 0);
  }
}

TEST_F(PredictionQualityMetricsTest, LogLocalHeuristicMatchedAttribute) {
  base::HistogramTester histogram_tester;
  LogLocalHeuristicMatchedAttribute({});  // None
  LogLocalHeuristicMatchedAttribute(
      {MatchAttribute::kLabel, MatchAttribute::kName});  // Ambiguous
  LogLocalHeuristicMatchedAttribute({MatchAttribute::kLabel});
  LogLocalHeuristicMatchedAttribute({MatchAttribute::kName});
  EXPECT_THAT(histogram_tester.GetAllSamples(
                  "Autofill.LocalHeuristics.MatchedAttribute"),
              BucketsAre(Bucket(0 /* None */, 1), Bucket(1 /* Ambiguous */, 1),
                         Bucket(2 /* Label */, 1), Bucket(3 /* Name */, 1)));
}

struct PredictionOverlapMetricTestInput {
  FieldType server_predictions;
  FieldType heuristics_predictions;
  HtmlFieldType autocomplete_predictions;
  FieldPredictionOverlapSourcesSuperset expected_overlap;
};

class PredictionOverlapMetricTest
    : public PredictionQualityMetricsTest,
      public WithParamInterface<PredictionOverlapMetricTestInput> {};

TEST_P(PredictionOverlapMetricTest, LogFieldPredictionOverlapMetrics) {
  PredictionOverlapMetricTestInput input = GetParam();

  AutofillField field;
  field.set_possible_types({NAME_FIRST});
  field.set_server_predictions(
      {test::CreateFieldPrediction(input.server_predictions)});
  field.set_heuristic_type(GetActiveHeuristicSource(),
                           input.heuristics_predictions);
  field.SetHtmlType(input.autocomplete_predictions, HtmlFieldMode::kNone);

  base::HistogramTester histogram_tester;
  LogFieldPredictionOverlapMetrics(field);

  histogram_tester.ExpectUniqueSample(
      "Autofill.FieldPredictionOverlap.AutocompleteAttributePresent.Overall."
      "AllTypes",
      input.expected_overlap, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.FieldPredictionOverlap.AutocompleteAttributePresent.Overall."
      "NAME_FIRST",
      input.expected_overlap, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.FieldPredictionOverlap.AutocompleteAttributeAggregate.Overall."
      "AllTypes",
      input.expected_overlap, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.FieldPredictionOverlap.AutocompleteAttributeAggregate.Overall."
      "NAME_FIRST",
      input.expected_overlap, 1);
}

INSTANTIATE_TEST_SUITE_P(
    OverlapBucketsTest,
    PredictionOverlapMetricTest,
    testing::Values(
        PredictionOverlapMetricTestInput{
            NAME_FIRST, NAME_FIRST, HtmlFieldType::kGivenName,
            FieldPredictionOverlapSourcesSuperset::
                kServerHeuristicsAutocompleteCorrect},
        PredictionOverlapMetricTestInput{
            NAME_FIRST, NAME_FIRST, HtmlFieldType::kCountryName,
            FieldPredictionOverlapSourcesSuperset::kServerHeuristicsCorrect},
        PredictionOverlapMetricTestInput{
            NAME_FIRST, ADDRESS_HOME_STATE, HtmlFieldType::kGivenName,
            FieldPredictionOverlapSourcesSuperset::kServerAutocompleteCorrect},
        PredictionOverlapMetricTestInput{ADDRESS_HOME_STATE, NAME_FIRST,
                                         HtmlFieldType::kGivenName,
                                         FieldPredictionOverlapSourcesSuperset::
                                             kHeuristicsAutocompleteCorrect},
        PredictionOverlapMetricTestInput{
            ADDRESS_HOME_STATE, ADDRESS_HOME_STATE, HtmlFieldType::kGivenName,
            FieldPredictionOverlapSourcesSuperset::kAutocompleteCorrect},
        PredictionOverlapMetricTestInput{
            ADDRESS_HOME_STATE, NAME_FIRST, HtmlFieldType::kCountryName,
            FieldPredictionOverlapSourcesSuperset::kHeuristicsCorrect},
        PredictionOverlapMetricTestInput{
            NAME_FIRST, ADDRESS_HOME_STATE, HtmlFieldType::kCountryName,
            FieldPredictionOverlapSourcesSuperset::kServerCorrect},
        PredictionOverlapMetricTestInput{
            ADDRESS_HOME_STATE, ADDRESS_HOME_STATE, HtmlFieldType::kCountryName,
            FieldPredictionOverlapSourcesSuperset::kNoneCorrect}));

TEST_F(PredictionQualityMetricsTest,
       LogFieldPredictionOverlapMetrics_IllegalValuesIgnored) {
  base::HistogramTester histogram_tester;

  AutofillField field_1;
  field_1.set_possible_types({NAME_FIRST, ADDRESS_HOME_STATE});
  field_1.set_server_predictions(
      {test::CreateFieldPrediction(ADDRESS_HOME_STATE)});
  field_1.set_heuristic_type(GetActiveHeuristicSource(), ADDRESS_HOME_STATE);
  LogFieldPredictionOverlapMetrics(field_1);

  AutofillField field_2;
  field_2.set_possible_types({EMPTY_TYPE});
  field_2.set_server_predictions(
      {test::CreateFieldPrediction(ADDRESS_HOME_STATE)});
  field_2.set_heuristic_type(GetActiveHeuristicSource(), ADDRESS_HOME_STATE);
  LogFieldPredictionOverlapMetrics(field_2);

  AutofillField field_3;
  field_3.set_possible_types({UNKNOWN_TYPE});
  field_3.set_server_predictions(
      {test::CreateFieldPrediction(ADDRESS_HOME_STATE)});
  field_3.set_heuristic_type(GetActiveHeuristicSource(), ADDRESS_HOME_STATE);
  LogFieldPredictionOverlapMetrics(field_3);

  histogram_tester.ExpectTotalCount(
      "Autofill.FieldPredictionOverlap.AutocompleteAttributeAggregate.Overall."
      "AllTypes",
      0);
}

TEST_F(PredictionQualityMetricsTest,
       LogFieldPredictionOverlapMetrics_AutocompleteAttributeAbsent) {
  base::HistogramTester histogram_tester;

  AutofillField field;
  field.set_possible_types({NAME_FIRST});
  field.set_server_predictions(
      {test::CreateFieldPrediction(ADDRESS_HOME_STATE)});
  field.set_heuristic_type(GetActiveHeuristicSource(), ADDRESS_HOME_STATE);
  LogFieldPredictionOverlapMetrics(field);

  histogram_tester.ExpectTotalCount(
      "Autofill.FieldPredictionOverlap.AutocompleteAttributePresent.Overall."
      "AllTypes",
      0);
  histogram_tester.ExpectTotalCount(
      "Autofill.FieldPredictionOverlap.AutocompleteAttributeAggregate.Overall."
      "AllTypes",
      1);
  histogram_tester.ExpectTotalCount(
      "Autofill.FieldPredictionOverlap.AutocompleteAttributeAbsent.Overall."
      "AllTypes",
      1);
}

TEST_F(PredictionQualityMetricsTest,
       LogFieldPredictionOverlapMetrics_ActiveSourcesEmitted_Heuristics) {
  base::HistogramTester histogram_tester;

  AutofillField field;
  field.set_possible_types({NAME_FIRST});
  field.set_server_predictions({test::CreateFieldPrediction(NO_SERVER_DATA)});
  field.set_heuristic_type(GetActiveHeuristicSource(), NAME_FIRST);
  LogFieldPredictionOverlapMetrics(field);

  histogram_tester.ExpectTotalCount(
      "Autofill.FieldPredictionOverlap.AutocompleteAttributeAbsent."
      "HeuristicsActive.AllTypes",
      1);
  histogram_tester.ExpectTotalCount(
      "Autofill.FieldPredictionOverlap.AutocompleteAttributeAbsent."
      "HeuristicsActive.NAME_FIRST",
      1);
}

TEST_F(
    PredictionQualityMetricsTest,
    LogFieldPredictionOverlapMetrics_ActiveSourcesEmitted_ServerCrowdsourcing) {
  base::HistogramTester histogram_tester;

  AutofillField field;
  field.set_possible_types({NAME_FIRST});
  field.set_server_predictions({test::CreateFieldPrediction(NAME_FIRST)});
  field.set_heuristic_type(GetActiveHeuristicSource(), UNKNOWN_TYPE);
  LogFieldPredictionOverlapMetrics(field);

  histogram_tester.ExpectTotalCount(
      "Autofill.FieldPredictionOverlap.AutocompleteAttributeAbsent."
      "ServerCrowdsourcingActive.AllTypes",
      1);
  histogram_tester.ExpectTotalCount(
      "Autofill.FieldPredictionOverlap.AutocompleteAttributeAbsent."
      "ServerCrowdsourcingActive.NAME_FIRST",
      1);
}

TEST_F(PredictionQualityMetricsTest,
       LogFieldPredictionOverlapMetrics_ActiveSourcesEmitted_ServerOverride) {
  base::HistogramTester histogram_tester;

  AutofillField field;
  field.set_possible_types({NAME_FIRST});
  field.set_server_predictions(
      {test::CreateFieldPrediction(NAME_FIRST, /*is_override=*/true)});
  field.set_heuristic_type(GetActiveHeuristicSource(), UNKNOWN_TYPE);
  LogFieldPredictionOverlapMetrics(field);

  histogram_tester.ExpectTotalCount(
      "Autofill.FieldPredictionOverlap.AutocompleteAttributeAbsent."
      "ServerOverrideActive.AllTypes",
      1);
  histogram_tester.ExpectTotalCount(
      "Autofill.FieldPredictionOverlap.AutocompleteAttributeAbsent."
      "ServerOverrideActive.NAME_FIRST",
      1);
}

TEST_F(PredictionQualityMetricsTest,
       LogFieldPredictionOverlapMetrics_ActiveSourcesEmitted_Autocomplete) {
  base::HistogramTester histogram_tester;

  AutofillField field;
  field.set_possible_types({NAME_FIRST});
  field.set_server_predictions({test::CreateFieldPrediction(NO_SERVER_DATA)});
  field.set_heuristic_type(GetActiveHeuristicSource(), UNKNOWN_TYPE);
  field.SetHtmlType(HtmlFieldType::kGivenName, HtmlFieldMode::kNone);
  LogFieldPredictionOverlapMetrics(field);

  histogram_tester.ExpectTotalCount(
      "Autofill.FieldPredictionOverlap.AutocompleteAttributePresent."
      "AutocompleteAttributeActive.AllTypes",
      1);
  histogram_tester.ExpectTotalCount(
      "Autofill.FieldPredictionOverlap.AutocompleteAttributePresent."
      "AutocompleteAttributeActive.NAME_FIRST",
      1);
}

TEST_F(PredictionQualityMetricsTest,
       LogFieldPredictionOverlapMetrics_ActiveSourcesEmitted_Rationalization) {
  base::HistogramTester histogram_tester;

  AutofillField field;
  field.set_possible_types({NAME_FIRST});
  field.SetTypeTo(AutofillType(NAME_FIRST),
                  AutofillPredictionSource::kRationalization);
  LogFieldPredictionOverlapMetrics(field);

  histogram_tester.ExpectTotalCount(
      "Autofill.FieldPredictionOverlap.AutocompleteAttributeAbsent."
      "RationalizationActive.AllTypes",
      1);
  histogram_tester.ExpectTotalCount(
      "Autofill.FieldPredictionOverlap.AutocompleteAttributeAbsent."
      "RationalizationActive.NAME_FIRST",
      1);
}

TEST_F(PredictionQualityMetricsTest,
       LogFieldPredictionOverlapMetrics_ActiveSourcesEmitted_NoPrediction) {
  base::HistogramTester histogram_tester;

  AutofillField field;
  field.set_possible_types({NAME_FIRST});
  LogFieldPredictionOverlapMetrics(field);

  histogram_tester.ExpectTotalCount(
      "Autofill.FieldPredictionOverlap.AutocompleteAttributeAbsent."
      "NoPredictionExists.AllTypes",
      1);
  histogram_tester.ExpectTotalCount(
      "Autofill.FieldPredictionOverlap.AutocompleteAttributeAbsent."
      "NoPredictionExists.NAME_FIRST",
      1);
}

TEST_F(PredictionQualityMetricsTest, FieldTypeAtSubmission) {
  GetAndAddSeenForm(
      {.fields = {
           {.role = NAME_FULL,
            .server_type = NO_SERVER_DATA,
            .autocomplete_attribute = "name"},
           {.role = EMAIL_ADDRESS, .server_type = EMAIL_ADDRESS},
           {.role = PHONE_HOME_CITY_AND_NUMBER, .server_type = NO_SERVER_DATA},
           {.role = PHONE_HOME_CITY_AND_NUMBER, .server_type = NO_SERVER_DATA},
           {.role = UNKNOWN_TYPE, .server_type = NO_SERVER_DATA}}});
  ASSERT_EQ(test_api(autofill_manager()).form_structures().size(), 1u);

  FormGlobalId form_id =
      test_api(autofill_manager()).form_structures().front()->global_id();
  FormStructure& form =
      *test_api(autofill_manager()).FindCachedFormById(form_id);

  form.field(2)->SetTypeTo(AutofillType(PHONE_HOME_COUNTRY_CODE),
                           AutofillPredictionSource::kRationalization);

  ASSERT_EQ(form.field(0)->Type().GetAddressType(), NAME_FULL);
  ASSERT_EQ(form.field(0)->PredictionSource(),
            AutofillPredictionSource::kAutocomplete);
  ASSERT_EQ(form.field(1)->Type().GetAddressType(), EMAIL_ADDRESS);
  ASSERT_EQ(form.field(1)->PredictionSource(),
            AutofillPredictionSource::kServerCrowdsourcing);
  ASSERT_EQ(form.field(2)->Type().GetAddressType(), PHONE_HOME_COUNTRY_CODE);
  ASSERT_EQ(form.field(2)->PredictionSource(),
            AutofillPredictionSource::kRationalization);
  ASSERT_EQ(form.field(3)->Type().GetAddressType(), PHONE_HOME_CITY_AND_NUMBER);
  ASSERT_EQ(form.field(3)->PredictionSource(),
            AutofillPredictionSource::kHeuristics);
  ASSERT_THAT(form.field(4)->Type().GetTypes(), ElementsAre(UNKNOWN_TYPE));
  ASSERT_FALSE(form.field(4)->PredictionSource().has_value());

  base::HistogramTester histogram_tester;
  SubmitForm(form.ToFormData());

  EXPECT_THAT(histogram_tester.GetAllSamples(
                  "Autofill.FieldTypeAtSubmission.HeuristicType"),
              BucketsAre(Bucket(NAME_FULL, 1), Bucket(EMAIL_ADDRESS, 1),
                         Bucket(PHONE_HOME_CITY_AND_NUMBER, 2)));

  EXPECT_THAT(histogram_tester.GetAllSamples(
                  "Autofill.FieldTypeAtSubmission.ServerType"),
              BucketsAre(Bucket(EMAIL_ADDRESS, 1)));

  EXPECT_THAT(
      histogram_tester.GetAllSamples("Autofill.FieldTypeAtSubmission.HtmlType"),
      BucketsAre(Bucket(NAME_FULL, 1)));

  EXPECT_THAT(histogram_tester.GetAllSamples(
                  "Autofill.FieldTypeAtSubmission.OverallType"),
              BucketsAre(Bucket(NAME_FULL, 1), Bucket(EMAIL_ADDRESS, 1),
                         Bucket(PHONE_HOME_COUNTRY_CODE, 1),
                         Bucket(PHONE_HOME_CITY_AND_NUMBER, 1)));

  EXPECT_THAT(
      histogram_tester.GetAllSamples(
          "Autofill.FieldTypeAtSubmission.PreferredSource.Aggregate"),
      BucketsAre(Bucket(AutofillPredictionSource::kAutocomplete, 1),
                 Bucket(AutofillPredictionSource::kServerCrowdsourcing, 1),
                 Bucket(AutofillPredictionSource::kRationalization, 1),
                 Bucket(AutofillPredictionSource::kHeuristics, 1)));

  auto get_bucket = [](FieldType type, AutofillPredictionSource source) {
    return type << 4 | std::to_underlying(source);
  };

  EXPECT_THAT(
      histogram_tester.GetAllSamples("Autofill.FieldTypeAtSubmission."
                                     "PreferredSource.ByFieldType"),
      BucketsAre(
          Bucket(get_bucket(NAME_FULL, AutofillPredictionSource::kAutocomplete),
                 1),
          Bucket(get_bucket(EMAIL_ADDRESS,
                            AutofillPredictionSource::kServerCrowdsourcing),
                 1),
          Bucket(get_bucket(PHONE_HOME_COUNTRY_CODE,
                            AutofillPredictionSource::kRationalization),
                 1),
          Bucket(get_bucket(PHONE_HOME_CITY_AND_NUMBER,
                            AutofillPredictionSource::kHeuristics),
                 1)));

  // Verify the new `Autofill.FieldType.AtSubmission.*` histograms include
  // trivial types (`NO_SERVER_DATA`, `UNKNOWN_TYPE`, `EMPTY_TYPE`).
  EXPECT_THAT(histogram_tester.GetAllSamples(
                  "Autofill.FieldType.AtSubmission.Heuristic"),
              BucketsAre(Bucket(UNKNOWN_TYPE, 1), Bucket(NAME_FULL, 1),
                         Bucket(EMAIL_ADDRESS, 1),
                         Bucket(PHONE_HOME_CITY_AND_NUMBER, 2)));
  EXPECT_THAT(
      histogram_tester.GetAllSamples("Autofill.FieldType.AtSubmission.Server"),
      BucketsAre(Bucket(NO_SERVER_DATA, 4), Bucket(EMAIL_ADDRESS, 1)));
  EXPECT_THAT(
      histogram_tester.GetAllSamples("Autofill.FieldType.AtSubmission.Html"),
      BucketsAre(Bucket(UNKNOWN_TYPE, 4), Bucket(NAME_FULL, 1)));
  EXPECT_THAT(
      histogram_tester.GetAllSamples("Autofill.FieldType.AtSubmission.Overall"),
      BucketsAre(Bucket(UNKNOWN_TYPE, 1), Bucket(NAME_FULL, 1),
                 Bucket(EMAIL_ADDRESS, 1), Bucket(PHONE_HOME_COUNTRY_CODE, 1),
                 Bucket(PHONE_HOME_CITY_AND_NUMBER, 1)));
  EXPECT_THAT(
      histogram_tester.GetAllSamples("Autofill.FieldType.AtSubmission.Voted"),
      BucketsAre(Bucket(EMPTY_TYPE, 5)));
}

TEST_F(PredictionQualityMetricsTest,
       FieldTypeAtParsing_FormLoadAndDynamicReparse) {
  FormData form = test::GetFormData(
      {.fields = {{.label = u"Full Name",
                   .name = u"name",
                   .autocomplete_attribute = "name"},
                  {.label = u"Address", .name = u"address"},
                  {.label = u"Email", .name = u"email"},
                  {.label = u"Unclassified", .name = u"foo"}}});
  form.set_version(FormVersion(1));
  autofill_driver().set_frame_token(form.host_frame());

  base::HistogramTester histogram_tester;
  SeeForm(form);

  // Initial local parse logs to both `AtFormLoad` and `AtParsing`, not
  // `AtDynamicReparse`.
  EXPECT_THAT(
      histogram_tester.GetAllSamples("Autofill.FieldType.AtFormLoad.Heuristic"),
      BucketsAre(Bucket(UNKNOWN_TYPE, 1), Bucket(NAME_FULL, 1),
                 Bucket(EMAIL_ADDRESS, 1), Bucket(ADDRESS_HOME_LINE1, 1)));
  EXPECT_THAT(
      histogram_tester.GetAllSamples("Autofill.FieldType.AtParsing.Heuristic"),
      BucketsAre(Bucket(UNKNOWN_TYPE, 1), Bucket(NAME_FULL, 1),
                 Bucket(EMAIL_ADDRESS, 1), Bucket(ADDRESS_HOME_LINE1, 1)));
  EXPECT_THAT(
      histogram_tester.GetAllSamples("Autofill.FieldType.AtFormLoad.Html"),
      BucketsAre(Bucket(UNKNOWN_TYPE, 3), Bucket(NAME_FULL, 1)));
  EXPECT_THAT(
      histogram_tester.GetAllSamples("Autofill.FieldType.AtParsing.Html"),
      BucketsAre(Bucket(UNKNOWN_TYPE, 3), Bucket(NAME_FULL, 1)));
  EXPECT_TRUE(
      histogram_tester
          .GetAllSamples("Autofill.FieldType.AtDynamicReparse.Heuristic")
          .empty());
  EXPECT_TRUE(
      histogram_tester.GetAllSamples("Autofill.FieldType.AtDynamicReparse.Html")
          .empty());

  // Deliver initial server predictions.
  const FormStructure* cached_form =
      test_api(autofill_manager()).FindCachedFormById(form.global_id());
  ASSERT_TRUE(cached_form);
  AutofillQueryResponse response;
  auto* form_suggestion = response.add_form_suggestions();
  test::AddFieldPredictionToForm(form.fields()[0], NAME_FULL, form_suggestion);
  test::AddFieldPredictionToForm(form.fields()[1], ADDRESS_HOME_LINE1,
                                 form_suggestion);
  test::AddFieldPredictionToForm(form.fields()[2], EMAIL_ADDRESS,
                                 form_suggestion);
  test::AddFieldPredictionToForm(form.fields()[3], NO_SERVER_DATA,
                                 form_suggestion);
  std::string serialized_response;
  ASSERT_TRUE(response.SerializeToString(&serialized_response));
  std::string encoded_response = base::Base64Encode(serialized_response);
  const std::vector<FormSignature> initial_signatures =
      test::GetEncodedSignatures(*cached_form);

  test_api(autofill_manager())
      .OnLoadedServerPredictions(encoded_response, initial_signatures, {form});

  EXPECT_THAT(
      histogram_tester.GetAllSamples("Autofill.FieldType.AtFormLoad.Server"),
      BucketsAre(Bucket(NO_SERVER_DATA, 1), Bucket(NAME_FULL, 1),
                 Bucket(EMAIL_ADDRESS, 1), Bucket(ADDRESS_HOME_LINE1, 1)));
  EXPECT_THAT(
      histogram_tester.GetAllSamples("Autofill.FieldType.AtParsing.Server"),
      BucketsAre(Bucket(NO_SERVER_DATA, 1), Bucket(NAME_FULL, 1),
                 Bucket(EMAIL_ADDRESS, 1), Bucket(ADDRESS_HOME_LINE1, 1)));
  EXPECT_TRUE(histogram_tester
                  .GetAllSamples("Autofill.FieldType.AtDynamicReparse.Server")
                  .empty());

  // A repeated server response with an unchanged FormSignature must not re-log.
  test_api(autofill_manager())
      .OnLoadedServerPredictions(encoded_response, initial_signatures, {form});
  EXPECT_THAT(
      histogram_tester.GetAllSamples("Autofill.FieldType.AtParsing.Server"),
      BucketsAre(Bucket(NO_SERVER_DATA, 1), Bucket(NAME_FULL, 1),
                 Bucket(EMAIL_ADDRESS, 1), Bucket(ADDRESS_HOME_LINE1, 1)));

  // Dynamically mutate the form by adding a field (changing FormSignature).
  const FormData initial_form = form;
  std::vector<FormFieldData> mutated_fields = form.fields();
  mutated_fields.push_back(
      CreateTestFormField("City", "city", "", FormControlType::kInputText));
  form.set_fields(std::move(mutated_fields));
  form.set_version(FormVersion(form.version().value() + 1));

  SeeForm(form);

  // `AtFormLoad` stays unchanged; `AtDynamicReparse` and `AtParsing` record the
  // 5 fields of the mutated form.
  EXPECT_THAT(
      histogram_tester.GetAllSamples("Autofill.FieldType.AtFormLoad.Heuristic"),
      BucketsAre(Bucket(UNKNOWN_TYPE, 1), Bucket(NAME_FULL, 1),
                 Bucket(EMAIL_ADDRESS, 1), Bucket(ADDRESS_HOME_LINE1, 1)));
  EXPECT_THAT(
      histogram_tester.GetAllSamples(
          "Autofill.FieldType.AtDynamicReparse.Heuristic"),
      BucketsAre(Bucket(UNKNOWN_TYPE, 1), Bucket(NAME_FULL, 1),
                 Bucket(EMAIL_ADDRESS, 1), Bucket(ADDRESS_HOME_LINE1, 1),
                 Bucket(ADDRESS_HOME_CITY, 1)));
  EXPECT_THAT(
      histogram_tester.GetAllSamples("Autofill.FieldType.AtParsing.Heuristic"),
      BucketsAre(Bucket(UNKNOWN_TYPE, 2), Bucket(NAME_FULL, 2),
                 Bucket(EMAIL_ADDRESS, 2), Bucket(ADDRESS_HOME_LINE1, 2),
                 Bucket(ADDRESS_HOME_CITY, 1)));
  EXPECT_THAT(histogram_tester.GetAllSamples(
                  "Autofill.FieldType.AtDynamicReparse.Html"),
              BucketsAre(Bucket(UNKNOWN_TYPE, 4), Bucket(NAME_FULL, 1)));

  // Deliver server predictions for the mutated signature.
  cached_form =
      test_api(autofill_manager()).FindCachedFormById(form.global_id());
  ASSERT_TRUE(cached_form);
  AutofillQueryResponse mutated_response;
  auto* mutated_suggestion = mutated_response.add_form_suggestions();
  test::AddFieldPredictionToForm(form.fields()[0], NAME_FULL,
                                 mutated_suggestion);
  test::AddFieldPredictionToForm(form.fields()[1], ADDRESS_HOME_LINE1,
                                 mutated_suggestion);
  test::AddFieldPredictionToForm(form.fields()[2], EMAIL_ADDRESS,
                                 mutated_suggestion);
  test::AddFieldPredictionToForm(form.fields()[3], NO_SERVER_DATA,
                                 mutated_suggestion);
  test::AddFieldPredictionToForm(form.fields()[4], ADDRESS_HOME_CITY,
                                 mutated_suggestion);
  ASSERT_TRUE(mutated_response.SerializeToString(&serialized_response));
  std::string mutated_encoded_response =
      base::Base64Encode(serialized_response);

  test_api(autofill_manager())
      .OnLoadedServerPredictions(mutated_encoded_response,
                                 test::GetEncodedSignatures(*cached_form),
                                 {form});

  EXPECT_THAT(
      histogram_tester.GetAllSamples("Autofill.FieldType.AtFormLoad.Server"),
      BucketsAre(Bucket(NO_SERVER_DATA, 1), Bucket(NAME_FULL, 1),
                 Bucket(EMAIL_ADDRESS, 1), Bucket(ADDRESS_HOME_LINE1, 1)));
  EXPECT_THAT(
      histogram_tester.GetAllSamples(
          "Autofill.FieldType.AtDynamicReparse.Server"),
      BucketsAre(Bucket(NO_SERVER_DATA, 1), Bucket(NAME_FULL, 1),
                 Bucket(EMAIL_ADDRESS, 1), Bucket(ADDRESS_HOME_LINE1, 1),
                 Bucket(ADDRESS_HOME_CITY, 1)));
  EXPECT_THAT(
      histogram_tester.GetAllSamples("Autofill.FieldType.AtParsing.Server"),
      BucketsAre(Bucket(NO_SERVER_DATA, 2), Bucket(NAME_FULL, 2),
                 Bucket(EMAIL_ADDRESS, 2), Bucket(ADDRESS_HOME_LINE1, 2),
                 Bucket(ADDRESS_HOME_CITY, 1)));

  // A stale server response (older FormVersion) must not emit metrics.
  test_api(autofill_manager())
      .OnLoadedServerPredictions(encoded_response, initial_signatures,
                                 {initial_form});
  EXPECT_THAT(
      histogram_tester.GetAllSamples("Autofill.FieldType.AtParsing.Server"),
      BucketsAre(Bucket(NO_SERVER_DATA, 2), Bucket(NAME_FULL, 2),
                 Bucket(EMAIL_ADDRESS, 2), Bucket(ADDRESS_HOME_LINE1, 2),
                 Bucket(ADDRESS_HOME_CITY, 1)));
}

TEST_F(PredictionQualityMetricsTest,
       FieldTypeAtParsing_ServerBeforeLocalHeuristics) {
  FormData form =
      test::GetFormData({.fields = {{.label = u"Full Name",
                                     .name = u"name",
                                     .autocomplete_attribute = "name"},
                                    {.label = u"Address", .name = u"address"},
                                    {.label = u"Email", .name = u"email"}}});
  form.set_version(FormVersion(1));
  autofill_driver().set_frame_token(form.host_frame());

  AutofillQueryResponse response;
  auto* form_suggestion = response.add_form_suggestions();
  test::AddFieldPredictionToForm(form.fields()[0], NAME_FULL, form_suggestion);
  test::AddFieldPredictionToForm(form.fields()[1], ADDRESS_HOME_LINE1,
                                 form_suggestion);
  test::AddFieldPredictionToForm(form.fields()[2], EMAIL_ADDRESS,
                                 form_suggestion);
  std::string serialized_response;
  ASSERT_TRUE(response.SerializeToString(&serialized_response));

  base::HistogramTester histogram_tester;
  // Server response arrives first and populates the cache before local parsing.
  test_api(autofill_manager())
      .OnLoadedServerPredictions(base::Base64Encode(serialized_response),
                                 {CalculateFormSignature(form)}, {form});
  SeeForm(form);

  // Both Server and Heuristic/Html record under `AtFormLoad` (and not
  // `AtDynamicReparse`).
  EXPECT_THAT(
      histogram_tester.GetAllSamples("Autofill.FieldType.AtFormLoad.Server"),
      BucketsAre(Bucket(NAME_FULL, 1), Bucket(EMAIL_ADDRESS, 1),
                 Bucket(ADDRESS_HOME_LINE1, 1)));
  EXPECT_THAT(
      histogram_tester.GetAllSamples("Autofill.FieldType.AtFormLoad.Heuristic"),
      BucketsAre(Bucket(NAME_FULL, 1), Bucket(EMAIL_ADDRESS, 1),
                 Bucket(ADDRESS_HOME_LINE1, 1)));
  EXPECT_TRUE(histogram_tester
                  .GetAllSamples("Autofill.FieldType.AtDynamicReparse.Server")
                  .empty());
  EXPECT_TRUE(
      histogram_tester
          .GetAllSamples("Autofill.FieldType.AtDynamicReparse.Heuristic")
          .empty());
}

TEST_F(PredictionQualityMetricsTest, FieldTypeAtSuggestion_FocusOnly) {
  FormData form = GetAndAddSeenForm(
      {.fields = {{.role = NAME_FULL,
                   .server_type = NO_SERVER_DATA,
                   .autocomplete_attribute = "name"},
                  {.role = UNKNOWN_TYPE, .server_type = EMAIL_ADDRESS}}});

  base::HistogramTester histogram_tester;

  // Non-focus trigger source (`kTextFieldValueChanged`) should not log.
  autofill_manager().OnAskForValuesToFill(
      form, form.fields()[0].global_id(), gfx::Rect(),
      AutofillSuggestionTriggerSource::kTextFieldValueChanged, std::nullopt,
      AutofillManagerTestApi::pass_key());

  EXPECT_TRUE(
      histogram_tester.GetAllSamples("Autofill.FieldType.AtSuggestion.Overall")
          .empty());

  // Focus trigger source (`kFormControlElementClicked`) logs for the focused
  // field only.
  autofill_manager().OnAskForValuesToFill(
      form, form.fields()[0].global_id(), gfx::Rect(),
      AutofillSuggestionTriggerSource::kFormControlElementClicked, std::nullopt,
      AutofillManagerTestApi::pass_key());
  autofill_manager().OnAskForValuesToFill(
      form, form.fields()[1].global_id(), gfx::Rect(),
      AutofillSuggestionTriggerSource::kFormControlElementClicked, std::nullopt,
      AutofillManagerTestApi::pass_key());

  EXPECT_THAT(histogram_tester.GetAllSamples(
                  "Autofill.FieldType.AtSuggestion.Heuristic"),
              BucketsAre(Bucket(UNKNOWN_TYPE, 1), Bucket(NAME_FULL, 1)));
  EXPECT_THAT(
      histogram_tester.GetAllSamples("Autofill.FieldType.AtSuggestion.Server"),
      BucketsAre(Bucket(NO_SERVER_DATA, 1), Bucket(EMAIL_ADDRESS, 1)));
  EXPECT_THAT(
      histogram_tester.GetAllSamples("Autofill.FieldType.AtSuggestion.Html"),
      BucketsAre(Bucket(UNKNOWN_TYPE, 1), Bucket(NAME_FULL, 1)));
  EXPECT_THAT(
      histogram_tester.GetAllSamples("Autofill.FieldType.AtSuggestion.Overall"),
      BucketsAre(Bucket(NAME_FULL, 1), Bucket(EMAIL_ADDRESS, 1)));
}

TEST_F(PredictionQualityMetricsTest, FieldTypeAtSuggestion_UnionOverallType) {
  FormData form =
      GetAndAddSeenForm({.fields = {{.role = ADDRESS_HOME_LINE1,
                                     .server_type = NO_SERVER_DATA}}});
  FormStructure* form_structure =
      test_api(autofill_manager()).FindCachedFormById(form.global_id());
  ASSERT_TRUE(form_structure);
  form_structure->field(0)->SetTypeTo(
      AutofillType({ADDRESS_HOME_LINE1, PASSPORT_NUMBER}),
      AutofillPredictionSource::kServerCrowdsourcing);

  base::HistogramTester histogram_tester;
  autofill_manager().OnAskForValuesToFill(
      form, form.fields()[0].global_id(), gfx::Rect(),
      AutofillSuggestionTriggerSource::kFormControlElementClicked, std::nullopt,
      AutofillManagerTestApi::pass_key());

  EXPECT_THAT(
      histogram_tester.GetAllSamples("Autofill.FieldType.AtSuggestion.Overall"),
      BucketsAre(Bucket(ADDRESS_HOME_LINE1, 1), Bucket(PASSPORT_NUMBER, 1)));
}

TEST_F(PredictionQualityMetricsTest,
       FieldTypeAtParsing_DelayedServerResponseIgnoresAddedFields) {
  FormData initial_form =
      test::GetFormData({.fields = {{.label = u"Full Name", .name = u"name"},
                                    {.label = u"Address", .name = u"address"},
                                    {.label = u"Email", .name = u"email"}}});
  initial_form.set_version(FormVersion(1));
  autofill_driver().set_frame_token(initial_form.host_frame());

  SeeForm(initial_form);

  // Dynamically add a 4th field before the v1 server response arrives.
  FormData mutated_form = initial_form;
  std::vector<FormFieldData> mutated_fields = mutated_form.fields();
  mutated_fields.push_back(
      CreateTestFormField("City", "city", "", FormControlType::kInputText));
  mutated_form.set_fields(std::move(mutated_fields));
  mutated_form.set_version(FormVersion(2));
  SeeForm(mutated_form);

  AutofillQueryResponse response;
  auto* form_suggestion = response.add_form_suggestions();
  test::AddFieldPredictionToForm(initial_form.fields()[0], NAME_FULL,
                                 form_suggestion);
  test::AddFieldPredictionToForm(initial_form.fields()[1], ADDRESS_HOME_LINE1,
                                 form_suggestion);
  test::AddFieldPredictionToForm(initial_form.fields()[2], EMAIL_ADDRESS,
                                 form_suggestion);
  std::string serialized_response;
  ASSERT_TRUE(response.SerializeToString(&serialized_response));

  base::HistogramTester histogram_tester;
  // v1 server response arrives after the cache was updated to v2 (4 fields).
  // Only the 3 fields queried in v1 should be logged (no NO_SERVER_DATA for
  // the unqueried 4th field).
  test_api(autofill_manager())
      .OnLoadedServerPredictions(base::Base64Encode(serialized_response),
                                 {CalculateFormSignature(initial_form)},
                                 {initial_form});

  EXPECT_THAT(
      histogram_tester.GetAllSamples("Autofill.FieldType.AtFormLoad.Server"),
      BucketsAre(Bucket(NAME_FULL, 1), Bucket(EMAIL_ADDRESS, 1),
                 Bucket(ADDRESS_HOME_LINE1, 1)));
  EXPECT_THAT(
      histogram_tester.GetAllSamples("Autofill.FieldType.AtParsing.Server"),
      BucketsAre(Bucket(NAME_FULL, 1), Bucket(EMAIL_ADDRESS, 1),
                 Bucket(ADDRESS_HOME_LINE1, 1)));
}

TEST_F(PredictionQualityMetricsTest,
       FieldTypeAtParsing_NoMatchingFieldsStillAdvancesState) {
  FormData initial_form =
      test::GetFormData({.fields = {{.label = u"Full Name", .name = u"name"},
                                    {.label = u"Address", .name = u"address"},
                                    {.label = u"Email", .name = u"email"}}});
  initial_form.set_version(FormVersion(1));
  autofill_driver().set_frame_token(initial_form.host_frame());

  SeeForm(initial_form);

  // Replace every field with new FieldRendererIds and add a 4th field
  // (changing FormSignature) before the v1 server response arrives.
  FormData replaced_form = initial_form;
  std::vector<FormFieldData> replaced_fields = replaced_form.fields();
  for (FormFieldData& field : replaced_fields) {
    field.set_renderer_id(test::MakeFieldRendererId());
  }
  replaced_fields.push_back(
      CreateTestFormField("City", "city", "", FormControlType::kInputText));
  replaced_form.set_fields(std::move(replaced_fields));
  replaced_form.set_version(FormVersion(2));
  SeeForm(replaced_form);

  AutofillQueryResponse initial_response;
  auto* initial_suggestion = initial_response.add_form_suggestions();
  test::AddFieldPredictionToForm(initial_form.fields()[0], NAME_FULL,
                                 initial_suggestion);
  test::AddFieldPredictionToForm(initial_form.fields()[1], ADDRESS_HOME_LINE1,
                                 initial_suggestion);
  test::AddFieldPredictionToForm(initial_form.fields()[2], EMAIL_ADDRESS,
                                 initial_suggestion);
  std::string serialized_initial_response;
  ASSERT_TRUE(initial_response.SerializeToString(&serialized_initial_response));

  base::HistogramTester histogram_tester;
  // v1 server response has no fields matching the cached v2 form, so it logs
  // nothing but still advances state so v2 is not misclassified as AtFormLoad.
  test_api(autofill_manager())
      .OnLoadedServerPredictions(
          base::Base64Encode(serialized_initial_response),
          {CalculateFormSignature(initial_form)}, {initial_form});
  EXPECT_TRUE(
      histogram_tester.GetAllSamples("Autofill.FieldType.AtFormLoad.Server")
          .empty());
  EXPECT_TRUE(
      histogram_tester.GetAllSamples("Autofill.FieldType.AtParsing.Server")
          .empty());

  AutofillQueryResponse replaced_response;
  auto* replaced_suggestion = replaced_response.add_form_suggestions();
  test::AddFieldPredictionToForm(replaced_form.fields()[0], NAME_FULL,
                                 replaced_suggestion);
  test::AddFieldPredictionToForm(replaced_form.fields()[1], ADDRESS_HOME_LINE1,
                                 replaced_suggestion);
  test::AddFieldPredictionToForm(replaced_form.fields()[2], EMAIL_ADDRESS,
                                 replaced_suggestion);
  test::AddFieldPredictionToForm(replaced_form.fields()[3], ADDRESS_HOME_CITY,
                                 replaced_suggestion);
  std::string serialized_replaced_response;
  ASSERT_TRUE(
      replaced_response.SerializeToString(&serialized_replaced_response));

  // v2's server response logs under `AtDynamicReparse` (not `AtFormLoad`).
  test_api(autofill_manager())
      .OnLoadedServerPredictions(
          base::Base64Encode(serialized_replaced_response),
          {CalculateFormSignature(replaced_form)}, {replaced_form});
  EXPECT_TRUE(
      histogram_tester.GetAllSamples("Autofill.FieldType.AtFormLoad.Server")
          .empty());
  EXPECT_THAT(
      histogram_tester.GetAllSamples(
          "Autofill.FieldType.AtDynamicReparse.Server"),
      BucketsAre(Bucket(NAME_FULL, 1), Bucket(EMAIL_ADDRESS, 1),
                 Bucket(ADDRESS_HOME_LINE1, 1), Bucket(ADDRESS_HOME_CITY, 1)));
}

AutofillField CreateAutofillFieldForLowQualityLabelTest(
    FormFieldData::LabelSource label_source =
        FormFieldData::LabelSource::kLabelTag) {
  AutofillField field;
  field.set_label(u"Label");
  field.set_placeholder(u"placeholder");
  field.set_label_source(label_source);
  field.set_regex_match_info(MatchInfo{
      .matched_attribute = MatchInfo::MatchAttribute::kLowQualityLabel});
  return field;
}

// Validates that no metrics are reported when `regex_match_info` is missing.
TEST_F(PredictionQualityMetricsTest,
       PredictionQualityForLowQualityLabels_MissingMatchInfo) {
  base::HistogramTester histogram_tester;
  AutofillField field = CreateAutofillFieldForLowQualityLabelTest();
  field.set_regex_match_info(std::nullopt);

  LogHeuristicPredictionQualityForLowQualityLabels(
      field, /*was_prediction_correct=*/true);

  EXPECT_EQ(histogram_tester.GetTotalSum(), 0);
}

// Validates that no metrics are reported when the field label is empty.
TEST_F(PredictionQualityMetricsTest,
       PredictionQualityForLowQualityLabels_EmptyLabel) {
  base::HistogramTester histogram_tester;
  AutofillField field = CreateAutofillFieldForLowQualityLabelTest();
  field.set_label(u"");

  LogHeuristicPredictionQualityForLowQualityLabels(
      field, /*was_prediction_correct=*/true);

  EXPECT_EQ(histogram_tester.GetTotalSum(), 0);
}

// Validates that no metrics are reported when the field placeholder is empty.
TEST_F(PredictionQualityMetricsTest,
       PredictionQualityForLowQualityLabels_EmptyPlaceholder) {
  base::HistogramTester histogram_tester;
  AutofillField field = CreateAutofillFieldForLowQualityLabelTest();
  field.set_placeholder(u"");

  LogHeuristicPredictionQualityForLowQualityLabels(
      field, /*was_prediction_correct=*/true);

  EXPECT_EQ(histogram_tester.GetTotalSum(), 0);
}

// Validates that no metrics are reported when `matched_attribute` is not
// `kLowQualityLabel`.
TEST_F(PredictionQualityMetricsTest,
       PredictionQualityForLowQualityLabels_HighQualityMatchAttribute) {
  base::HistogramTester histogram_tester;
  AutofillField field = CreateAutofillFieldForLowQualityLabelTest();
  field.set_regex_match_info(MatchInfo{
      .matched_attribute = MatchInfo::MatchAttribute::kHighQualityLabel});

  LogHeuristicPredictionQualityForLowQualityLabels(
      field, /*was_prediction_correct=*/true);

  EXPECT_EQ(histogram_tester.GetTotalSum(), 0);
}

// Validates that `PlaceholderMatchWithHighQualityLabelPresent` metric is
// reported correctly for a field with a high quality label and placeholder
// match.
TEST_F(PredictionQualityMetricsTest,
       PredictionQualityForLowQualityLabels_PlaceholderMatch) {
  base::HistogramTester histogram_tester;
  AutofillField field = CreateAutofillFieldForLowQualityLabelTest();

  LogHeuristicPredictionQualityForLowQualityLabels(
      field, /*was_prediction_correct=*/true);

  histogram_tester.ExpectUniqueSample(
      "Autofill.FieldPredictionQuality.Aggregate.Heuristic."
      "PlaceholderMatchWithHighQualityLabelPresent",
      true, 1);
  histogram_tester.ExpectTotalCount(
      "Autofill.FieldPredictionQuality.Aggregate.Heuristic."
      "LowQualityLabelMatchWithPlaceholderPresent",
      0);
}

// Validates that `LowQualityLabelMatchWithPlaceholderPresent` metric is
// reported correctly for a field with placeholder and low quality label match.
TEST_F(PredictionQualityMetricsTest,
       PredictionQualityForLowQualityLabels_LabelMatch) {
  base::HistogramTester histogram_tester;
  AutofillField field = CreateAutofillFieldForLowQualityLabelTest(
      FormFieldData::LabelSource::kAriaLabel);

  LogHeuristicPredictionQualityForLowQualityLabels(
      field, /*was_prediction_correct=*/true);

  histogram_tester.ExpectTotalCount(
      "Autofill.FieldPredictionQuality.Aggregate.Heuristic."
      "PlaceholderMatchWithHighQualityLabelPresent",
      0);
  histogram_tester.ExpectUniqueSample(
      "Autofill.FieldPredictionQuality.Aggregate.Heuristic."
      "LowQualityLabelMatchWithPlaceholderPresent",
      true, 1);
}

// Validates that metrics for low quality label matches are reported
// for each field in the form upon form submission with correct
// parameters.
TEST_F(PredictionQualityMetricsTest,
       PredictionQualityForLowQualityLabels_LoggingTriggeredForEachField) {
  base::HistogramTester histogram_tester;
  FormData form = GetAndAddSeenForm(
      {.fields = {{.role = NAME_FIRST,
                   .label = u"First Name",
                   .value = u"Elvis",
                   .placeholder = u"placeholder",
                   .label_source = FormFieldData::LabelSource::kLabelTag},
                  {.role = NAME_LAST,
                   .label = u"Last Name",
                   .value = u"Presley",
                   .placeholder = u"placeholder",
                   .label_source = FormFieldData::LabelSource::kAriaLabel}}});
  FormStructure* form_structure =
      test_api(autofill_manager()).FindCachedFormById(form.global_id());
  ASSERT_TRUE(form_structure);
  for (const std::unique_ptr<AutofillField>& field : form_structure->fields()) {
    field->set_regex_match_info(MatchInfo{
        .matched_attribute = MatchInfo::MatchAttribute::kLowQualityLabel});
  }

  SubmitForm(form);

  histogram_tester.ExpectUniqueSample(
      "Autofill.FieldPredictionQuality.Aggregate.Heuristic."
      "PlaceholderMatchWithHighQualityLabelPresent",
      true, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.FieldPredictionQuality.Aggregate.Heuristic."
      "LowQualityLabelMatchWithPlaceholderPresent",
      true, 1);
}

}  // namespace

}  // namespace autofill::autofill_metrics
