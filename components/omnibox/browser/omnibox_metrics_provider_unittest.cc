// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/omnibox/browser/omnibox_metrics_provider.h"

#include <memory>
#include <string>

#include "base/memory/scoped_refptr.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "components/omnibox/browser/actions/contextual_search_action.h"
#include "components/omnibox/browser/actions/cross_device_tab_action.h"
#include "components/omnibox/browser/actions/omnibox_action.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "components/omnibox/browser/autocomplete_match_type.h"
#include "components/omnibox/browser/autocomplete_provider.h"
#include "components/omnibox/browser/autocomplete_result.h"
#include "components/omnibox/browser/cross_device_tab_provider.h"
#include "components/omnibox/browser/fake_autocomplete_provider.h"
#include "components/omnibox/browser/match_compare.h"
#include "components/omnibox/browser/omnibox_field_trial.h"
#include "components/omnibox/browser/omnibox_log.h"
#include "components/omnibox/browser/omnibox_popup_selection.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/ukm/test_ukm_recorder.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/metrics_proto/omnibox_event.pb.h"
#include "third_party/metrics_proto/omnibox_scoring_signals.pb.h"
#include "third_party/omnibox_proto/groups.pb.h"
#include "third_party/omnibox_proto/types.pb.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "url/gurl.h"

using ScoringSignals = ::metrics::OmniboxEventProto::Suggestion::ScoringSignals;
using OmniboxScoringSignals = ::metrics::OmniboxScoringSignals;

class OmniboxMetricsProviderTest : public testing::Test {
 public:
  OmniboxMetricsProviderTest() = default;
  ~OmniboxMetricsProviderTest() override = default;

  void SetUp() override {
    autocomplete_provider_ =
        new FakeAutocompleteProvider(AutocompleteProvider::Type::kSearch);
    metrics_provider_ = std::make_unique<OmniboxMetricsProvider>();
  }

  void TearDown() override { metrics_provider_.reset(); }

  OmniboxLog BuildOmniboxLog(const AutocompleteResult& result,
                             size_t selected_index,
                             SessionData session_data) {
    return OmniboxLog(
        /*text=*/u"my text", /*just_deleted_text=*/false,
        /*input_type=*/metrics::OmniboxInputType::URL,
        /*in_keyword_mode=*/false,
        /*entry_method=*/
        metrics::OmniboxEventProto_KeywordModeEntryMethod_INVALID,
        /*is_popup_open=*/false,
        /*selection=*/OmniboxPopupSelection(selected_index),
        /*disposition=*/ui::mojom::WindowOpenDisposition::kCurrentTab,
        /*is_paste_and_go=*/false,
        /*tab_id=*/SessionID::FromSerializedValue(1),
        /*current_page_classification=*/
        metrics::OmniboxEventProto_PageClassification_NTP_REALBOX,
        /*elapsed_time_since_user_first_modified_omnibox=*/base::TimeDelta(),
        /*completed_length=*/0,
        /*elapsed_time_since_last_change_to_default_match=*/base::TimeDelta(),
        /*result=*/result, /*destination_url=*/GURL("https://www.example.com/"),
        /*is_incognito=*/false,
        /*is_zero_suggest=*/false,
        /*session=*/session_data);
  }

  AutocompleteMatch BuildMatch(omnibox::AutocompleteMatchType type) {
    return AutocompleteMatch(autocomplete_provider_.get(), /*relevance=*/0,
                             /*deletable=*/false, type);
  }

  void RecordMetrics(const OmniboxLog& log) {
    metrics_provider_->RecordMetrics(log);
  }

  void RecordContextualSearchPrecisionRecallUsage(const OmniboxLog& log) {
    metrics_provider_->RecordContextualSearchPrecisionRecallUsage(log);
  }

  void RecordAgenticUpdatePrecisionRecallUsage(const OmniboxLog& log) {
    metrics_provider_->RecordAgenticUpdatePrecisionRecallUsage(log);
  }

  void RecordLogAndVerifyScoringSignals(
      const OmniboxLog& log,
      OmniboxScoringSignals& expected_scoring_signals) {
    // Clear the event cache so we start with a clean slate.
    metrics_provider_->omnibox_events_cache.clear_omnibox_event();

    metrics_provider_->RecordOmniboxEvent(log);

    EXPECT_EQ(metrics_provider_->omnibox_events_cache.omnibox_event_size(), 1);
    const metrics::OmniboxEventProto& omnibox_event =
        metrics_provider_->omnibox_events_cache.omnibox_event(0);

    for (int i = 0; i < omnibox_event.suggestion_size(); i++) {
      const metrics::OmniboxEventProto::Suggestion& suggestion =
          omnibox_event.suggestion(i);
      // Scoring signals should not be logged when in incognito/off-the-record
      // mode, regardless of result type.
      if (log.is_incognito) {
        EXPECT_FALSE(suggestion.has_scoring_signals());
        continue;
      }

      // When not in incognito, scoring signals should only be logged for the
      // proper suggestion types. Check that the signals are logged correctly
      // for URL types and Search types, while not being logged for any others.
      if (suggestion.has_result_type()) {
        EXPECT_TRUE(suggestion.has_scoring_signals());

        if (suggestion.result_type() ==
            metrics::
                OmniboxEventProto_Suggestion_ResultType_SEARCH_WHAT_YOU_TYPED) {
          EXPECT_EQ(suggestion.scoring_signals().search_suggest_relevance(),
                    expected_scoring_signals.search_suggest_relevance());
          EXPECT_EQ(suggestion.scoring_signals().is_search_suggest_entity(),
                    expected_scoring_signals.is_search_suggest_entity());
        } else {
          EXPECT_EQ(
              suggestion.scoring_signals()
                  .first_bookmark_title_match_position(),
              expected_scoring_signals.first_bookmark_title_match_position());
          EXPECT_EQ(suggestion.scoring_signals().allowed_to_be_default_match(),
                    expected_scoring_signals.allowed_to_be_default_match());
          EXPECT_EQ(suggestion.scoring_signals().length_of_url(),
                    expected_scoring_signals.length_of_url());
        }
      } else {
        EXPECT_FALSE(suggestion.has_scoring_signals());
      }
    }

    // Clear the event cache.
    metrics_provider_->omnibox_events_cache.clear_omnibox_event();
  }

 protected:
  base::test::TaskEnvironment task_environment_;
  scoped_refptr<FakeAutocompleteProvider> autocomplete_provider_;
  std::unique_ptr<OmniboxMetricsProvider> metrics_provider_;
};

TEST_F(OmniboxMetricsProviderTest, RecordMetrics_SingleURL) {
  {
    base::HistogramTester histogram_tester;
    ukm::TestAutoSetUkmRecorder ukm_recorder;

    AutocompleteResult result;
    result.AppendMatches(
        {BuildMatch(omnibox::AutocompleteMatchType::kUrlWhatYouTyped)});
    SessionData session;
    session.typed_suggestions_shown_in_session = true;
    session.typed_url_suggestions_shown_in_session = true;
    OmniboxLog log = BuildOmniboxLog(result, /*selected_index=*/0,
                                     /*session_data=*/session);
    log.ukm_source_id = ukm::NoURLSourceId();
    RecordMetrics(log);

    // Verify the UMA histograms.
    histogram_tester.ExpectBucketCount(
        "Omnibox.SuggestionUsed.ClientSummarizedResultType",
        ClientSummarizedResultType::kUrl,
        /*expected_count=*/1);

    histogram_tester.ExpectBucketCount(
        "Omnibox.SuggestionShown.ClientSummarizedResultType",
        ClientSummarizedResultType::kUrl, /*expected_count=*/1);
    histogram_tester.ExpectBucketCount(
        "Omnibox.SuggestionShown.ClientSummarizedResultType.ByPageContext.NTP_"
        "REALBOX",
        ClientSummarizedResultType::kUrl, /*expected_count=*/1);

    histogram_tester.ExpectBucketCount(
        "Omnibox.SuggestionShown.TypedSuggest.ClientSummarizedResultType",
        ClientSummarizedResultType::kUrl, /*expected_count=*/1);
    histogram_tester.ExpectBucketCount(
        "Omnibox.SuggestionShown.TypedSuggest.ClientSummarizedResultType."
        "ByPageContext.NTP_REALBOX",
        ClientSummarizedResultType::kUrl, /*expected_count=*/1);

    // Verify the UKM event.
    const char* entry_name = ukm::builders::Omnibox_SuggestionUsed::kEntryName;
    EXPECT_EQ(ukm_recorder.GetEntriesByName(entry_name).size(), 1ul);
    auto* entry = ukm_recorder.GetEntriesByName(entry_name)[0].get();
    ukm_recorder.ExpectEntryMetric(
        entry, ukm::builders::Omnibox_SuggestionUsed::kResultTypeGroupName,
        static_cast<uint64_t>(ClientSummarizedResultType::kUrl));
  }

  {
    base::HistogramTester histogram_tester;
    ukm::TestAutoSetUkmRecorder ukm_recorder;

    AutocompleteResult result;
    result.AppendMatches(
        {BuildMatch(omnibox::AutocompleteMatchType::kUrlWhatYouTyped)});
    SessionData session;
    session.zero_prefix_suggestions_shown_in_session = true;
    session.zero_prefix_url_suggestions_shown_in_session = true;
    OmniboxLog log = BuildOmniboxLog(result, /*selected_index=*/0,
                                     /*session_data=*/session);
    log.text = u"";
    log.ukm_source_id = ukm::NoURLSourceId();
    RecordMetrics(log);

    // Verify the UMA histograms.
    histogram_tester.ExpectBucketCount(
        "Omnibox.SuggestionUsed.ClientSummarizedResultType",
        ClientSummarizedResultType::kUrl,
        /*expected_count=*/1);

    histogram_tester.ExpectBucketCount(
        "Omnibox.SuggestionShown.ClientSummarizedResultType",
        ClientSummarizedResultType::kUrl, /*expected_count=*/1);
    histogram_tester.ExpectBucketCount(
        "Omnibox.SuggestionShown.ClientSummarizedResultType.ByPageContext.NTP_"
        "REALBOX",
        ClientSummarizedResultType::kUrl, /*expected_count=*/1);

    histogram_tester.ExpectBucketCount(
        "Omnibox.SuggestionShown.ZeroSuggest.ClientSummarizedResultType",
        ClientSummarizedResultType::kUrl, /*expected_count=*/1);
    histogram_tester.ExpectBucketCount(
        "Omnibox.SuggestionShown.ZeroSuggest.ClientSummarizedResultType."
        "ByPageContext.NTP_REALBOX",
        ClientSummarizedResultType::kUrl, /*expected_count=*/1);

    // Verify the UKM event.
    const char* entry_name = ukm::builders::Omnibox_SuggestionUsed::kEntryName;
    EXPECT_EQ(ukm_recorder.GetEntriesByName(entry_name).size(), 1ul);
    auto* entry = ukm_recorder.GetEntriesByName(entry_name)[0].get();
    ukm_recorder.ExpectEntryMetric(
        entry, ukm::builders::Omnibox_SuggestionUsed::kResultTypeGroupName,
        static_cast<uint64_t>(ClientSummarizedResultType::kUrl));
  }
}

TEST_F(OmniboxMetricsProviderTest, RecordMetrics_SingleSearch) {
  {
    base::HistogramTester histogram_tester;
    ukm::TestAutoSetUkmRecorder ukm_recorder;

    AutocompleteResult result;
    result.AppendMatches(
        {BuildMatch(omnibox::AutocompleteMatchType::kSearchSuggest)});
    SessionData session;
    session.typed_suggestions_shown_in_session = true;
    session.typed_search_suggestions_shown_in_session = true;
    OmniboxLog log = BuildOmniboxLog(result, /*selected_index=*/0,
                                     /*session_data=*/session);
    log.ukm_source_id = ukm::NoURLSourceId();
    RecordMetrics(log);

    // Verify the UMA histograms.
    histogram_tester.ExpectBucketCount(
        "Omnibox.SuggestionUsed.ClientSummarizedResultType",
        ClientSummarizedResultType::kSearch,
        /*expected_count=*/1);

    histogram_tester.ExpectBucketCount(
        "Omnibox.SuggestionShown.ClientSummarizedResultType",
        ClientSummarizedResultType::kSearch, /*expected_count=*/1);
    histogram_tester.ExpectBucketCount(
        "Omnibox.SuggestionShown.ClientSummarizedResultType.ByPageContext.NTP_"
        "REALBOX",
        ClientSummarizedResultType::kSearch, /*expected_count=*/1);

    histogram_tester.ExpectBucketCount(
        "Omnibox.SuggestionShown.TypedSuggest.ClientSummarizedResultType",
        ClientSummarizedResultType::kSearch, /*expected_count=*/1);
    histogram_tester.ExpectBucketCount(
        "Omnibox.SuggestionShown.TypedSuggest.ClientSummarizedResultType."
        "ByPageContext.NTP_REALBOX",
        ClientSummarizedResultType::kSearch, /*expected_count=*/1);

    // Verify the UKM event.
    const char* entry_name = ukm::builders::Omnibox_SuggestionUsed::kEntryName;
    EXPECT_EQ(ukm_recorder.GetEntriesByName(entry_name).size(), 1ul);
    auto* entry = ukm_recorder.GetEntriesByName(entry_name)[0].get();
    ukm_recorder.ExpectEntryMetric(
        entry, ukm::builders::Omnibox_SuggestionUsed::kResultTypeGroupName,
        static_cast<uint64_t>(ClientSummarizedResultType::kSearch));
  }

  {
    base::HistogramTester histogram_tester;
    ukm::TestAutoSetUkmRecorder ukm_recorder;

    AutocompleteResult result;
    result.AppendMatches(
        {BuildMatch(omnibox::AutocompleteMatchType::kSearchSuggest)});
    SessionData session;
    session.zero_prefix_suggestions_shown_in_session = true;
    session.zero_prefix_search_suggestions_shown_in_session = true;
    OmniboxLog log = BuildOmniboxLog(result, /*selected_index=*/0,
                                     /*session_data=*/session);
    log.ukm_source_id = ukm::NoURLSourceId();
    RecordMetrics(log);

    // Verify the UMA histograms.
    histogram_tester.ExpectBucketCount(
        "Omnibox.SuggestionUsed.ClientSummarizedResultType",
        ClientSummarizedResultType::kSearch,
        /*expected_count=*/1);

    histogram_tester.ExpectBucketCount(
        "Omnibox.SuggestionShown.ClientSummarizedResultType",
        ClientSummarizedResultType::kSearch, /*expected_count=*/1);
    histogram_tester.ExpectBucketCount(
        "Omnibox.SuggestionShown.ClientSummarizedResultType.ByPageContext.NTP_"
        "REALBOX",
        ClientSummarizedResultType::kSearch, /*expected_count=*/1);

    histogram_tester.ExpectBucketCount(
        "Omnibox.SuggestionShown.ZeroSuggest.ClientSummarizedResultType",
        ClientSummarizedResultType::kSearch, /*expected_count=*/1);
    histogram_tester.ExpectBucketCount(
        "Omnibox.SuggestionShown.ZeroSuggest.ClientSummarizedResultType."
        "ByPageContext.NTP_REALBOX",
        ClientSummarizedResultType::kSearch, /*expected_count=*/1);

    // Verify the UKM event.
    const char* entry_name = ukm::builders::Omnibox_SuggestionUsed::kEntryName;
    EXPECT_EQ(ukm_recorder.GetEntriesByName(entry_name).size(), 1ul);
    auto* entry = ukm_recorder.GetEntriesByName(entry_name)[0].get();
    ukm_recorder.ExpectEntryMetric(
        entry, ukm::builders::Omnibox_SuggestionUsed::kResultTypeGroupName,
        static_cast<uint64_t>(ClientSummarizedResultType::kSearch));
  }
}

TEST_F(OmniboxMetricsProviderTest, RecordContextualSearchMetrics) {
  // Contextual search suggestion shown, but not selected.
  {
    base::HistogramTester histogram_tester;
    ukm::TestAutoSetUkmRecorder ukm_recorder;

    AutocompleteMatch match =
        BuildMatch(omnibox::AutocompleteMatchType::kSearchSuggest);
    match.subtypes.insert(omnibox::SUBTYPE_CONTEXTUAL_SEARCH);
    match.takeover_action =
        base::MakeRefCounted<ContextualSearchFulfillmentAction>(
            match.destination_url, match.type, true);

    AutocompleteResult result;
    result.AppendMatches(
        {BuildMatch(omnibox::AutocompleteMatchType::kSearchSuggest), match});

    SessionData session;
    session.contextual_search_suggestions_shown_in_session = true;

    OmniboxLog log = BuildOmniboxLog(result, /*selected_index=*/0,
                                     /*session_data=*/session);
    log.ukm_source_id = ukm::NoURLSourceId();

    RecordContextualSearchPrecisionRecallUsage(log);

    // Verify the UMA histograms.
    histogram_tester.ExpectTotalCount(
        "Omnibox.ContextualSearchSuggestion.Precision", /*expected_count=*/1);
    histogram_tester.ExpectBucketCount(
        "Omnibox.ContextualSearchSuggestion.Precision", false,
        /*expected_count=*/1);

    histogram_tester.ExpectTotalCount(
        "Omnibox.ContextualSearchSuggestion.Recall",
        /*expected_count=*/1);
    histogram_tester.ExpectBucketCount(
        "Omnibox.ContextualSearchSuggestion.Recall", true,
        /*expected_count=*/1);

    histogram_tester.ExpectTotalCount(
        "Omnibox.ContextualSearchSuggestion.Usage",
        /*expected_count=*/1);
    histogram_tester.ExpectBucketCount(
        "Omnibox.ContextualSearchSuggestion.Usage", false,
        /*expected_count=*/1);

    RecordMetrics(log);

    // Verify the UKM event and the full set of metrics.
    const char* entry_name = ukm::builders::Omnibox_SuggestionUsed::kEntryName;
    EXPECT_EQ(ukm_recorder.GetEntriesByName(entry_name).size(), 1ul);
    auto* entry = ukm_recorder.GetEntriesByName(entry_name)[0].get();
    ukm_recorder.ExpectEntryMetric(entry,
                                   ukm::builders::Omnibox_SuggestionUsed::
                                       kZeroPrefixContextualSearchShownName,
                                   true);
    ukm_recorder.ExpectEntryMetric(
        entry,
        ukm::builders::Omnibox_SuggestionUsed::kZeroPrefixLensActionShownName,
        false);
  }

  // Contextual search suggestion shown and selected.
  {
    base::HistogramTester histogram_tester;
    ukm::TestAutoSetUkmRecorder ukm_recorder;

    AutocompleteMatch match =
        BuildMatch(omnibox::AutocompleteMatchType::kSearchSuggest);
    match.subtypes.insert(omnibox::SUBTYPE_CONTEXTUAL_SEARCH);
    match.takeover_action =
        base::MakeRefCounted<ContextualSearchFulfillmentAction>(
            match.destination_url, match.type, true);

    AutocompleteResult result;
    result.AppendMatches(
        {BuildMatch(omnibox::AutocompleteMatchType::kSearchSuggest), match});

    SessionData session;
    session.contextual_search_suggestions_shown_in_session = true;

    OmniboxLog log = BuildOmniboxLog(result, /*selected_index=*/1,
                                     /*session_data=*/session);
    log.ukm_source_id = ukm::NoURLSourceId();

    RecordContextualSearchPrecisionRecallUsage(log);

    // Verify the UMA histograms.
    histogram_tester.ExpectTotalCount(
        "Omnibox.ContextualSearchSuggestion.Precision", /*expected_count=*/1);
    histogram_tester.ExpectBucketCount(
        "Omnibox.ContextualSearchSuggestion.Precision", true,
        /*expected_count=*/1);

    histogram_tester.ExpectTotalCount(
        "Omnibox.ContextualSearchSuggestion.Recall",
        /*expected_count=*/1);
    histogram_tester.ExpectBucketCount(
        "Omnibox.ContextualSearchSuggestion.Recall", true,
        /*expected_count=*/1);

    histogram_tester.ExpectTotalCount(
        "Omnibox.ContextualSearchSuggestion.Usage",
        /*expected_count=*/1);
    histogram_tester.ExpectBucketCount(
        "Omnibox.ContextualSearchSuggestion.Usage", true, /*expected_count=*/1);

    RecordMetrics(log);

    // Verify the UKM event and the full set of metrics.
    const char* entry_name = ukm::builders::Omnibox_SuggestionUsed::kEntryName;
    EXPECT_EQ(ukm_recorder.GetEntriesByName(entry_name).size(), 1ul);
    auto* entry = ukm_recorder.GetEntriesByName(entry_name)[0].get();
    ukm_recorder.ExpectEntryMetric(entry,
                                   ukm::builders::Omnibox_SuggestionUsed::
                                       kZeroPrefixContextualSearchShownName,
                                   true);
    ukm_recorder.ExpectEntryMetric(
        entry,
        ukm::builders::Omnibox_SuggestionUsed::kZeroPrefixLensActionShownName,
        false);
  }

  // Google Lens action shown, but not selected.
  {
    base::HistogramTester histogram_tester;
    ukm::TestAutoSetUkmRecorder ukm_recorder;

    AutocompleteMatch match =
        BuildMatch(omnibox::AutocompleteMatchType::kSearchSuggest);
    match.subtypes.insert(omnibox::SUBTYPE_CONTEXTUAL_SEARCH);
    match.takeover_action =
        base::MakeRefCounted<ContextualSearchOpenLensAction>();

    AutocompleteResult result;
    result.AppendMatches(
        {BuildMatch(omnibox::AutocompleteMatchType::kSearchSuggest), match});

    SessionData session;
    session.lens_action_shown_in_session = true;

    OmniboxLog log = BuildOmniboxLog(result, /*selected_index=*/0,
                                     /*session_data=*/session);
    log.ukm_source_id = ukm::NoURLSourceId();

    RecordContextualSearchPrecisionRecallUsage(log);

    // Verify the UMA histograms.
    histogram_tester.ExpectTotalCount("Omnibox.LensAction.Precision", 1);
    histogram_tester.ExpectBucketCount("Omnibox.LensAction.Precision", false,
                                       /*expected_count=*/1);

    histogram_tester.ExpectTotalCount("Omnibox.LensAction.Recall", 1);
    histogram_tester.ExpectBucketCount("Omnibox.LensAction.Recall", true,
                                       /*expected_count=*/1);

    histogram_tester.ExpectTotalCount("Omnibox.LensAction.Usage", 1);
    histogram_tester.ExpectBucketCount("Omnibox.LensAction.Usage", false,
                                       /*expected_count=*/1);

    RecordMetrics(log);

    // Verify the UKM event and the full set of metrics.
    const char* entry_name = ukm::builders::Omnibox_SuggestionUsed::kEntryName;
    EXPECT_EQ(ukm_recorder.GetEntriesByName(entry_name).size(), 1ul);
    auto* entry = ukm_recorder.GetEntriesByName(entry_name)[0].get();
    ukm_recorder.ExpectEntryMetric(entry,
                                   ukm::builders::Omnibox_SuggestionUsed::
                                       kZeroPrefixContextualSearchShownName,
                                   false);
    ukm_recorder.ExpectEntryMetric(
        entry,
        ukm::builders::Omnibox_SuggestionUsed::kZeroPrefixLensActionShownName,
        true);
  }

  // Google Lens action shown and selected.
  {
    base::HistogramTester histogram_tester;
    ukm::TestAutoSetUkmRecorder ukm_recorder;

    AutocompleteMatch match =
        BuildMatch(omnibox::AutocompleteMatchType::kSearchSuggest);
    match.subtypes.insert(omnibox::SUBTYPE_CONTEXTUAL_SEARCH);
    match.takeover_action =
        base::MakeRefCounted<ContextualSearchOpenLensAction>();

    AutocompleteResult result;
    result.AppendMatches(
        {BuildMatch(omnibox::AutocompleteMatchType::kSearchSuggest), match});

    SessionData session;
    session.lens_action_shown_in_session = true;

    OmniboxLog log = BuildOmniboxLog(result, /*selected_index=*/1,
                                     /*session_data=*/session);
    log.ukm_source_id = ukm::NoURLSourceId();

    RecordContextualSearchPrecisionRecallUsage(log);

    // Verify the UMA histograms.
    histogram_tester.ExpectTotalCount("Omnibox.LensAction.Precision", 1);
    histogram_tester.ExpectBucketCount("Omnibox.LensAction.Precision", true,
                                       /*expected_count=*/1);

    histogram_tester.ExpectTotalCount("Omnibox.LensAction.Recall", 1);
    histogram_tester.ExpectBucketCount("Omnibox.LensAction.Recall", true,
                                       /*expected_count=*/1);

    histogram_tester.ExpectTotalCount("Omnibox.LensAction.Usage", 1);
    histogram_tester.ExpectBucketCount("Omnibox.LensAction.Usage", true,
                                       /*expected_count=*/1);

    RecordMetrics(log);

    // Verify the UKM event and the full set of metrics.
    const char* entry_name = ukm::builders::Omnibox_SuggestionUsed::kEntryName;
    EXPECT_EQ(ukm_recorder.GetEntriesByName(entry_name).size(), 1ul);
    auto* entry = ukm_recorder.GetEntriesByName(entry_name)[0].get();
    ukm_recorder.ExpectEntryMetric(entry,
                                   ukm::builders::Omnibox_SuggestionUsed::
                                       kZeroPrefixContextualSearchShownName,
                                   false);
    ukm_recorder.ExpectEntryMetric(
        entry,
        ukm::builders::Omnibox_SuggestionUsed::kZeroPrefixLensActionShownName,
        true);
  }
}

TEST_F(OmniboxMetricsProviderTest, RecordContextualSearchCtrByPosition) {
  auto make_contextual_match = [&](const std::string& query) {
    AutocompleteMatch match =
        BuildMatch(omnibox::AutocompleteMatchType::kSearchSuggest);
    match.contents = base::UTF8ToUTF16(query);
    match.destination_url = GURL("https://www.google.com/search?q=" + query);
    match.subtypes.insert(omnibox::SUBTYPE_CONTEXTUAL_SEARCH);
    match.suggestion_group_id = omnibox::GROUP_CONTEXTUAL_SEARCH;
    match.takeover_action =
        base::MakeRefCounted<ContextualSearchFulfillmentAction>(
            match.destination_url,
            omnibox::AutocompleteMatchType::kSearchSuggest,
            /*is_zero_prefix_suggestion=*/true);
    return match;
  };

  AutocompleteMatch regular_match =
      BuildMatch(omnibox::AutocompleteMatchType::kSearchSuggest);
  AutocompleteMatch ungrouped_contextual =
      BuildMatch(omnibox::AutocompleteMatchType::kSearchSuggest);
  ungrouped_contextual.subtypes.insert(omnibox::SUBTYPE_CONTEXTUAL_SEARCH);

  AutocompleteResult result;
  result.AppendMatches(
      {regular_match, ungrouped_contextual, make_contextual_match("first"),
       make_contextual_match("second"), make_contextual_match("third"),
       make_contextual_match("fourth")});

  SessionData session;
  session.contextual_search_suggestions_shown_in_session = true;

  // Selecting the 2nd contextual search suggestion (index 3 in result).
  base::HistogramTester histogram_tester;
  OmniboxLog log = BuildOmniboxLog(result, /*selected_index=*/3, session);
  RecordContextualSearchPrecisionRecallUsage(log);

  histogram_tester.ExpectUniqueSample(
      "Omnibox.ContextualSearchSuggestion.Ctr.ByPosition.1", false, 1);
  histogram_tester.ExpectUniqueSample(
      "Omnibox.ContextualSearchSuggestion.Ctr.ByPosition.2", true, 1);
  histogram_tester.ExpectUniqueSample(
      "Omnibox.ContextualSearchSuggestion.Ctr.ByPosition.3", false, 1);
  histogram_tester.ExpectTotalCount(
      "Omnibox.ContextualSearchSuggestion.Ctr.ByPosition.4", 0);
}

TEST_F(OmniboxMetricsProviderTest,
       SetSuggestionsShownInSession_SkipsLensActionInMobileContextualMode) {
  AutocompleteMatch match =
      BuildMatch(omnibox::AutocompleteMatchType::kSearchSuggest);
  match.subtypes.insert(omnibox::SUBTYPE_CONTEXTUAL_SEARCH);
  match.takeover_action =
      base::MakeRefCounted<ContextualSearchOpenLensAction>();

  AutocompleteResult mobile_result;
  mobile_result.AppendMatches({match});
  mobile_result.set_suggestions_shown_in_session(
      /*is_zero_suggest=*/true, match,
      /*is_mobile_contextual_ask_in_ai_mode=*/true);
  EXPECT_FALSE(mobile_result.session().lens_action_shown_in_session);

  // When lens_action_shown_in_session is false, selecting the match must not
  // emit Omnibox.LensAction.Usage = true or Omnibox.LensAction.Precision.
  base::HistogramTester histogram_tester;
  OmniboxLog log = BuildOmniboxLog(mobile_result, /*selected_index=*/0,
                                   mobile_result.session());
  RecordContextualSearchPrecisionRecallUsage(log);
  histogram_tester.ExpectTotalCount("Omnibox.LensAction.Precision", 0);
  histogram_tester.ExpectUniqueSample("Omnibox.LensAction.Recall", false, 1);
  histogram_tester.ExpectUniqueSample("Omnibox.LensAction.Usage", false, 1);

  AutocompleteResult default_result;
  default_result.set_suggestions_shown_in_session(
      /*is_zero_suggest=*/true, match,
      /*is_mobile_contextual_ask_in_ai_mode=*/false);
  EXPECT_TRUE(default_result.session().lens_action_shown_in_session);
}

TEST_F(OmniboxMetricsProviderTest, RecordAgenticUpdateMetrics) {
  AutocompleteMatch agentic_update_match =
      BuildMatch(omnibox::AutocompleteMatchType::kSearchSuggestPersonalized);
  agentic_update_match.subtypes.insert(
      omnibox::SUBTYPE_PERSONAL_UPDATE_AIM_THREAD_EXPLICIT);

  AutocompleteResult result;
  result.AppendMatches(
      {BuildMatch(omnibox::AutocompleteMatchType::kSearchSuggest),
       agentic_update_match});

  // No agentic update suggestion shown in the session.
  {
    base::HistogramTester histogram_tester;

    RecordAgenticUpdatePrecisionRecallUsage(
        BuildOmniboxLog(result, /*selected_index=*/0, SessionData()));

    histogram_tester.ExpectTotalCount(
        "Omnibox.AgenticUpdateSuggestion.Precision", /*expected_count=*/0);
    histogram_tester.ExpectUniqueSample(
        "Omnibox.AgenticUpdateSuggestion.Recall", false,
        /*expected_bucket_count=*/1);
    histogram_tester.ExpectUniqueSample("Omnibox.AgenticUpdateSuggestion.Usage",
                                        false, /*expected_bucket_count=*/1);
  }

  SessionData session;
  session.agentic_update_suggestions_shown_in_session = true;

  // Agentic update suggestion shown, but another suggestion selected.
  {
    base::HistogramTester histogram_tester;

    RecordAgenticUpdatePrecisionRecallUsage(
        BuildOmniboxLog(result, /*selected_index=*/0, session));

    histogram_tester.ExpectUniqueSample(
        "Omnibox.AgenticUpdateSuggestion.Precision", false,
        /*expected_bucket_count=*/1);
    histogram_tester.ExpectUniqueSample(
        "Omnibox.AgenticUpdateSuggestion.Recall", true,
        /*expected_bucket_count=*/1);
    histogram_tester.ExpectUniqueSample("Omnibox.AgenticUpdateSuggestion.Usage",
                                        false, /*expected_bucket_count=*/1);
  }

  // Agentic update suggestion shown and selected.
  {
    base::HistogramTester histogram_tester;

    RecordAgenticUpdatePrecisionRecallUsage(
        BuildOmniboxLog(result, /*selected_index=*/1, session));

    histogram_tester.ExpectUniqueSample(
        "Omnibox.AgenticUpdateSuggestion.Precision", true,
        /*expected_bucket_count=*/1);
    histogram_tester.ExpectUniqueSample(
        "Omnibox.AgenticUpdateSuggestion.Recall", true,
        /*expected_bucket_count=*/1);
    histogram_tester.ExpectUniqueSample("Omnibox.AgenticUpdateSuggestion.Usage",
                                        true, /*expected_bucket_count=*/1);
  }
}

TEST_F(OmniboxMetricsProviderTest, RecordMetrics_MultipleSearch) {
  {
    base::HistogramTester histogram_tester;
    ukm::TestAutoSetUkmRecorder ukm_recorder;

    AutocompleteResult result;
    result.AppendMatches(
        {BuildMatch(omnibox::AutocompleteMatchType::kUrlWhatYouTyped),
         BuildMatch(omnibox::AutocompleteMatchType::kSearchSuggest),
         BuildMatch(omnibox::AutocompleteMatchType::kUrlWhatYouTyped)});
    SessionData session;
    session.typed_suggestions_shown_in_session = true;
    session.typed_search_suggestions_shown_in_session = true;
    session.typed_url_suggestions_shown_in_session = true;
    OmniboxLog log = BuildOmniboxLog(result, /*selected_index=*/1,
                                     /*session_data=*/session);
    log.ukm_source_id = ukm::NoURLSourceId();
    log.elapsed_time_since_user_focused_omnibox = base::Milliseconds(10);
    RecordMetrics(log);

    // Verify the UMA histograms.
    histogram_tester.ExpectBucketCount(
        "Omnibox.SuggestionUsed.ClientSummarizedResultType",
        ClientSummarizedResultType::kSearch,
        /*expected_count=*/1);

    histogram_tester.ExpectBucketCount(
        "Omnibox.SuggestionShown.ClientSummarizedResultType",
        ClientSummarizedResultType::kSearch,
        /*expected_count=*/1);
    histogram_tester.ExpectBucketCount(
        "Omnibox.SuggestionShown.ClientSummarizedResultType.ByPageContext.NTP_"
        "REALBOX",
        ClientSummarizedResultType::kSearch,
        /*expected_count=*/1);
    histogram_tester.ExpectBucketCount(
        "Omnibox.SuggestionShown.TypedSuggest.ClientSummarizedResultType",
        ClientSummarizedResultType::kSearch,
        /*expected_count=*/1);
    histogram_tester.ExpectBucketCount(
        "Omnibox.SuggestionShown.TypedSuggest.ClientSummarizedResultType."
        "ByPageContext.NTP_REALBOX",
        ClientSummarizedResultType::kSearch,
        /*expected_count=*/1);

    histogram_tester.ExpectBucketCount(
        "Omnibox.SuggestionShown.ClientSummarizedResultType",
        ClientSummarizedResultType::kUrl,
        /*expected_count=*/1);
    histogram_tester.ExpectBucketCount(
        "Omnibox.SuggestionShown.ClientSummarizedResultType.ByPageContext.NTP_"
        "REALBOX",
        ClientSummarizedResultType::kUrl,
        /*expected_count=*/1);
    histogram_tester.ExpectBucketCount(
        "Omnibox.SuggestionShown.TypedSuggest.ClientSummarizedResultType",
        ClientSummarizedResultType::kUrl,
        /*expected_count=*/1);
    histogram_tester.ExpectBucketCount(
        "Omnibox.SuggestionShown.TypedSuggest.ClientSummarizedResultType."
        "ByPageContext.NTP_REALBOX",
        ClientSummarizedResultType::kUrl,
        /*expected_count=*/1);

    // Verify the UKM event and the full set of metrics.
    const char* entry_name = ukm::builders::Omnibox_SuggestionUsed::kEntryName;
    EXPECT_EQ(ukm_recorder.GetEntriesByName(entry_name).size(), 1ul);
    auto* entry = ukm_recorder.GetEntriesByName(entry_name)[0].get();
    ukm_recorder.ExpectEntryMetric(
        entry, ukm::builders::Omnibox_SuggestionUsed::kPageClassificationName,
        static_cast<uint64_t>(
            metrics::OmniboxEventProto_PageClassification_NTP_REALBOX));
    ukm_recorder.ExpectEntryMetric(
        entry, ukm::builders::Omnibox_SuggestionUsed::kProviderTypeName,
        static_cast<uint64_t>(metrics::OmniboxEventProto_ProviderType_SEARCH));
    ukm_recorder.ExpectEntryMetric(
        entry, ukm::builders::Omnibox_SuggestionUsed::kResultTypeName,
        static_cast<uint64_t>(
            metrics::OmniboxEventProto_Suggestion::SEARCH_SUGGEST));
    ukm_recorder.ExpectEntryMetric(
        entry, ukm::builders::Omnibox_SuggestionUsed::kResultTypeGroupName,
        static_cast<uint64_t>(ClientSummarizedResultType::kSearch));
    ukm_recorder.ExpectEntryMetric(
        entry, ukm::builders::Omnibox_SuggestionUsed::kSelectedIndexName, 1ul);
    // With exponential bucketing scheme with a standard spacing of 2.0, 10
    // falls into the 8-16 bucket as the boundaries of the buckets increase
    // exponentially, e.g., 1, 2, 4, 8, 16, etc.
    ukm_recorder.ExpectEntryMetric(
        entry, ukm::builders::Omnibox_SuggestionUsed::kTimeSinceLastFocusMsName,
        8ul);
    ukm_recorder.ExpectEntryMetric(
        entry, ukm::builders::Omnibox_SuggestionUsed::kTypedLengthName, 7ul);
    ukm_recorder.ExpectEntryMetric(
        entry, ukm::builders::Omnibox_SuggestionUsed::kTypingDurationMsName,
        0ul);
    ukm_recorder.ExpectEntryMetric(
        entry,
        ukm::builders::Omnibox_SuggestionUsed::kZeroPrefixSearchShownName,
        false);
    ukm_recorder.ExpectEntryMetric(
        entry, ukm::builders::Omnibox_SuggestionUsed::kZeroPrefixUrlShownName,
        false);
    ukm_recorder.ExpectEntryMetric(entry,
                                   ukm::builders::Omnibox_SuggestionUsed::
                                       kZeroPrefixContextualSearchShownName,
                                   false);
    ukm_recorder.ExpectEntryMetric(
        entry,
        ukm::builders::Omnibox_SuggestionUsed::kZeroPrefixLensActionShownName,
        false);
  }
  {
    base::HistogramTester histogram_tester;
    ukm::TestAutoSetUkmRecorder ukm_recorder;

    AutocompleteResult result;
    result.AppendMatches(
        {BuildMatch(omnibox::AutocompleteMatchType::kHistoryUrl),
         BuildMatch(omnibox::AutocompleteMatchType::kSearchSuggest),
         BuildMatch(omnibox::AutocompleteMatchType::kHistoryUrl)});
    SessionData session;
    session.zero_prefix_suggestions_shown_in_session = true;
    session.zero_prefix_search_suggestions_shown_in_session = true;
    session.zero_prefix_url_suggestions_shown_in_session = true;
    OmniboxLog log = BuildOmniboxLog(result, /*selected_index=*/1,
                                     /*session_data=*/session);
    log.text = u"";
    log.ukm_source_id = ukm::NoURLSourceId();
    log.elapsed_time_since_user_focused_omnibox = base::Milliseconds(10);
    RecordMetrics(log);

    // Verify the UMA histograms.
    histogram_tester.ExpectBucketCount(
        "Omnibox.SuggestionUsed.ClientSummarizedResultType",
        ClientSummarizedResultType::kSearch,
        /*expected_count=*/1);

    histogram_tester.ExpectBucketCount(
        "Omnibox.SuggestionShown.ClientSummarizedResultType",
        ClientSummarizedResultType::kSearch,
        /*expected_count=*/1);
    histogram_tester.ExpectBucketCount(
        "Omnibox.SuggestionShown.ClientSummarizedResultType.ByPageContext.NTP_"
        "REALBOX",
        ClientSummarizedResultType::kSearch,
        /*expected_count=*/1);
    histogram_tester.ExpectBucketCount(
        "Omnibox.SuggestionShown.ZeroSuggest.ClientSummarizedResultType",
        ClientSummarizedResultType::kSearch,
        /*expected_count=*/1);
    histogram_tester.ExpectBucketCount(
        "Omnibox.SuggestionShown.ZeroSuggest.ClientSummarizedResultType."
        "ByPageContext.NTP_REALBOX",
        ClientSummarizedResultType::kSearch,
        /*expected_count=*/1);

    histogram_tester.ExpectBucketCount(
        "Omnibox.SuggestionShown.ClientSummarizedResultType",
        ClientSummarizedResultType::kUrl,
        /*expected_count=*/1);
    histogram_tester.ExpectBucketCount(
        "Omnibox.SuggestionShown.ClientSummarizedResultType.ByPageContext.NTP_"
        "REALBOX",
        ClientSummarizedResultType::kUrl,
        /*expected_count=*/1);
    histogram_tester.ExpectBucketCount(
        "Omnibox.SuggestionShown.ZeroSuggest.ClientSummarizedResultType",
        ClientSummarizedResultType::kUrl,
        /*expected_count=*/1);
    histogram_tester.ExpectBucketCount(
        "Omnibox.SuggestionShown.ZeroSuggest.ClientSummarizedResultType."
        "ByPageContext.NTP_REALBOX",
        ClientSummarizedResultType::kUrl,
        /*expected_count=*/1);

    // Verify the UKM event and the full set of metrics.
    const char* entry_name = ukm::builders::Omnibox_SuggestionUsed::kEntryName;
    EXPECT_EQ(ukm_recorder.GetEntriesByName(entry_name).size(), 1ul);
    auto* entry = ukm_recorder.GetEntriesByName(entry_name)[0].get();
    ukm_recorder.ExpectEntryMetric(
        entry, ukm::builders::Omnibox_SuggestionUsed::kPageClassificationName,
        static_cast<uint64_t>(
            metrics::OmniboxEventProto_PageClassification_NTP_REALBOX));
    ukm_recorder.ExpectEntryMetric(
        entry, ukm::builders::Omnibox_SuggestionUsed::kProviderTypeName,
        static_cast<uint64_t>(metrics::OmniboxEventProto_ProviderType_SEARCH));
    ukm_recorder.ExpectEntryMetric(
        entry, ukm::builders::Omnibox_SuggestionUsed::kResultTypeName,
        static_cast<uint64_t>(
            metrics::OmniboxEventProto_Suggestion::SEARCH_SUGGEST));
    ukm_recorder.ExpectEntryMetric(
        entry, ukm::builders::Omnibox_SuggestionUsed::kResultTypeGroupName,
        static_cast<uint64_t>(ClientSummarizedResultType::kSearch));
    ukm_recorder.ExpectEntryMetric(
        entry, ukm::builders::Omnibox_SuggestionUsed::kSelectedIndexName, 1ul);
    // With exponential bucketing scheme with a standard spacing of 2.0, 10
    // falls into the 8-16 bucket as the boundaries of the buckets increase
    // exponentially, e.g., 1, 2, 4, 8, 16, etc.
    ukm_recorder.ExpectEntryMetric(
        entry, ukm::builders::Omnibox_SuggestionUsed::kTimeSinceLastFocusMsName,
        8ul);
    ukm_recorder.ExpectEntryMetric(
        entry, ukm::builders::Omnibox_SuggestionUsed::kTypedLengthName, 0ul);
    ukm_recorder.ExpectEntryMetric(
        entry, ukm::builders::Omnibox_SuggestionUsed::kTypingDurationMsName,
        0ul);
    ukm_recorder.ExpectEntryMetric(
        entry,
        ukm::builders::Omnibox_SuggestionUsed::kZeroPrefixSearchShownName,
        true);
    ukm_recorder.ExpectEntryMetric(
        entry, ukm::builders::Omnibox_SuggestionUsed::kZeroPrefixUrlShownName,
        true);
    ukm_recorder.ExpectEntryMetric(entry,
                                   ukm::builders::Omnibox_SuggestionUsed::
                                       kZeroPrefixContextualSearchShownName,
                                   false);
    ukm_recorder.ExpectEntryMetric(
        entry,
        ukm::builders::Omnibox_SuggestionUsed::kZeroPrefixLensActionShownName,
        false);
  }
}

TEST_F(OmniboxMetricsProviderTest, RecordMetrics_InvalidUkmSourceId) {
  base::HistogramTester histogram_tester;
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  AutocompleteResult result;
  result.AppendMatches(
      {BuildMatch(omnibox::AutocompleteMatchType::kUrlWhatYouTyped)});
  OmniboxLog log =
      BuildOmniboxLog(result, /*selected_index=*/0, /*session_data=*/{});
  RecordMetrics(log);

  // Verify the UMA histogram.
  histogram_tester.ExpectBucketCount(
      "Omnibox.SuggestionUsed.ClientSummarizedResultType",
      ClientSummarizedResultType::kUrl, 1);

  // Verify the UKM event was not logged due to invalid ukm source id.
  EXPECT_EQ(
      ukm_recorder
          .GetEntriesByName(ukm::builders::Omnibox_SuggestionUsed::kEntryName)
          .size(),
      0ul);
}

TEST_F(OmniboxMetricsProviderTest, RecordMetrics_ToolAndModelModes) {
  {
    base::HistogramTester histogram_tester;

    AutocompleteResult result;
    result.AppendMatches(
        {BuildMatch(omnibox::AutocompleteMatchType::kSearchSuggest)});
    OmniboxLog log = BuildOmniboxLog(result, /*selected_index=*/0,
                                     /*session_data=*/{});
    log.ukm_source_id = ukm::NoURLSourceId();

    // Explicitly set the AIM state.
    log.input_state.active_tool = omnibox::TOOL_MODE_IMAGE_GEN;
    log.input_state.active_model = omnibox::MODEL_MODE_GEMINI_PRO;

    RecordMetrics(log);

    // Verify the UMA histograms. (SEARCH_SUGGEST is non-verbatim so precision
    // is true)
    histogram_tester.ExpectBucketCount(
        "Omnibox.NonTrivialSuggestions.Recall.ByToolType.ImageGen", true, 1);
    histogram_tester.ExpectBucketCount(
        "Omnibox.NonTrivialSuggestions.Recall.ByModel.GeminiPro", true, 1);
    histogram_tester.ExpectBucketCount(
        "Omnibox.NonTrivialSuggestions.Recall.ByToolType.ImageGen.ByModel."
        "GeminiPro",
        true, 1);

    histogram_tester.ExpectBucketCount(
        "Omnibox.NonTrivialSuggestions.Precision.ByToolType.ImageGen", true, 1);
    histogram_tester.ExpectBucketCount(
        "Omnibox.NonTrivialSuggestions.Precision.ByModel.GeminiPro", true, 1);
    histogram_tester.ExpectBucketCount(
        "Omnibox.NonTrivialSuggestions.Precision.ByToolType.ImageGen.ByModel."
        "GeminiPro",
        true, 1);
  }

  {
    base::HistogramTester histogram_tester;

    AutocompleteResult result;
    // SEARCH_WHAT_YOU_TYPED is verbatim type.
    result.AppendMatches(
        {BuildMatch(omnibox::AutocompleteMatchType::kSearchWhatYouTyped)});

    OmniboxLog log = BuildOmniboxLog(result, /*selected_index=*/0,
                                     /*session_data=*/{});
    log.ukm_source_id = ukm::NoURLSourceId();

    // Explicitly set the AIM state summary with no non-trivial matches.
    log.input_state.active_tool = omnibox::TOOL_MODE_IMAGE_GEN;
    log.input_state.active_model = omnibox::MODEL_MODE_GEMINI_PRO;

    RecordMetrics(log);

    // Verify the UMA histograms.
    histogram_tester.ExpectBucketCount(
        "Omnibox.NonTrivialSuggestions.Recall.ByToolType.ImageGen", false, 1);
    histogram_tester.ExpectBucketCount(
        "Omnibox.NonTrivialSuggestions.Recall.ByModel.GeminiPro", false, 1);
    histogram_tester.ExpectBucketCount(
        "Omnibox.NonTrivialSuggestions.Recall.ByToolType.ImageGen.ByModel."
        "GeminiPro",
        false, 1);

    // Precision shouldn't be recorded if not shown.
    histogram_tester.ExpectTotalCount(
        "Omnibox.NonTrivialSuggestions.Precision.ByToolType.ImageGen", 0);
    histogram_tester.ExpectTotalCount(
        "Omnibox.NonTrivialSuggestions.Precision.ByModel.GeminiPro", 0);
    histogram_tester.ExpectTotalCount(
        "Omnibox.NonTrivialSuggestions.Precision.ByToolType.ImageGen.ByModel."
        "GeminiPro",
        0);
  }

  {
    base::HistogramTester histogram_tester;

    AutocompleteResult result;
    result.AppendMatches(
        {BuildMatch(omnibox::AutocompleteMatchType::kSearchSuggest)});

    // Here we don't set an input state. It should default to Unspecified.
    OmniboxLog log = BuildOmniboxLog(result, /*selected_index=*/0,
                                     /*session_data=*/{});
    log.ukm_source_id = ukm::NoURLSourceId();
    RecordMetrics(log);

    // Verify the UMA histograms.
    // When Unspecified, we should NOT log the precision/recall metrics anymore.
    histogram_tester.ExpectTotalCount("Omnibox.NonTrivialSuggestions.Recall",
                                      0);
    histogram_tester.ExpectTotalCount(
        "Omnibox.NonTrivialSuggestions.Recall.ByToolType.Unspecified", 0);
    histogram_tester.ExpectTotalCount("Omnibox.NonTrivialSuggestions.Precision",
                                      0);
    histogram_tester.ExpectTotalCount(
        "Omnibox.NonTrivialSuggestions.Precision.ByToolType.Unspecified", 0);
  }

  {
    base::HistogramTester histogram_tester;

    AutocompleteResult result;
    result.AppendMatches(
        {BuildMatch(omnibox::AutocompleteMatchType::kSearchSuggest)});
    OmniboxLog log = BuildOmniboxLog(result, /*selected_index=*/0,
                                     /*session_data=*/{});
    log.ukm_source_id = ukm::NoURLSourceId();

    // Only set the tool mode.
    log.input_state.active_tool = omnibox::TOOL_MODE_IMAGE_GEN;

    RecordMetrics(log);

    // Verify that only the tool metric is logged.
    histogram_tester.ExpectBucketCount(
        "Omnibox.NonTrivialSuggestions.Recall.ByToolType.ImageGen", true, 1);
    histogram_tester.ExpectTotalCount(
        "Omnibox.NonTrivialSuggestions.Recall.ByModel.GeminiPro", 0);
    histogram_tester.ExpectTotalCount(
        "Omnibox.NonTrivialSuggestions.Recall.ByToolType.ImageGen.ByModel."
        "GeminiPro",
        0);

    histogram_tester.ExpectBucketCount(
        "Omnibox.NonTrivialSuggestions.Precision.ByToolType.ImageGen", true, 1);
    histogram_tester.ExpectTotalCount(
        "Omnibox.NonTrivialSuggestions.Precision.ByModel.GeminiPro", 0);
    histogram_tester.ExpectTotalCount(
        "Omnibox.NonTrivialSuggestions.Precision.ByToolType.ImageGen.ByModel."
        "GeminiPro",
        0);
  }

  {
    base::HistogramTester histogram_tester;

    AutocompleteResult result;
    result.AppendMatches(
        {BuildMatch(omnibox::AutocompleteMatchType::kSearchSuggest)});
    OmniboxLog log = BuildOmniboxLog(result, /*selected_index=*/0,
                                     /*session_data=*/{});
    log.ukm_source_id = ukm::NoURLSourceId();

    // Only set the model mode.
    log.input_state.active_model = omnibox::MODEL_MODE_GEMINI_PRO;

    RecordMetrics(log);

    // Verify that only the model metric is logged.
    histogram_tester.ExpectTotalCount(
        "Omnibox.NonTrivialSuggestions.Recall.ByToolType.ImageGen", 0);
    histogram_tester.ExpectBucketCount(
        "Omnibox.NonTrivialSuggestions.Recall.ByModel.GeminiPro", true, 1);
    histogram_tester.ExpectTotalCount(
        "Omnibox.NonTrivialSuggestions.Recall.ByToolType.ImageGen.ByModel."
        "GeminiPro",
        0);

    histogram_tester.ExpectTotalCount(
        "Omnibox.NonTrivialSuggestions.Precision.ByToolType.ImageGen", 0);
    histogram_tester.ExpectBucketCount(
        "Omnibox.NonTrivialSuggestions.Precision.ByModel.GeminiPro", true, 1);
    histogram_tester.ExpectTotalCount(
        "Omnibox.NonTrivialSuggestions.Precision.ByToolType.ImageGen.ByModel."
        "GeminiPro",
        0);
  }
}

TEST_F(OmniboxMetricsProviderTest, RecordMetrics_CrossDeviceTab) {
  class FakeCrossDeviceTabProvider : public CrossDeviceTabProvider {
   public:
    FakeCrossDeviceTabProvider() : CrossDeviceTabProvider(nullptr) {}
    void Start(const AutocompleteInput& input, bool minimal_changes) override {}

   protected:
    ~FakeCrossDeviceTabProvider() override = default;
  };

  scoped_refptr<FakeCrossDeviceTabProvider> cross_device_provider =
      base::MakeRefCounted<FakeCrossDeviceTabProvider>();

  base::Time tab_last_active_time = base::Time::Now() - base::Minutes(2);

  auto BuildCrossDeviceMatch = [&](bool with_action) {
    AutocompleteMatch match(cross_device_provider.get(), /*relevance=*/100,
                            /*deletable=*/false,
                            omnibox::AutocompleteMatchType::kCrossDeviceTab);
    if (with_action) {
      match.actions.push_back(
          base::MakeRefCounted<CrossDeviceTabAction>(tab_last_active_time));
    }
    return match;
  };

  // Case 1: Match is shown and clicked.
  {
    base::HistogramTester histogram_tester;
    AutocompleteResult result;
    result.AppendMatches({BuildCrossDeviceMatch(/*with_action=*/true)});

    SessionData session;
    session.zero_prefix_suggestions_shown_in_session = true;
    session.zero_prefix_url_suggestions_shown_in_session = true;

    OmniboxLog log = BuildOmniboxLog(result, /*selected_index=*/0,
                                     /*session_data=*/session);
    log.selection.state = OmniboxPopupSelection::LineState::kNormal;
    log.elapsed_time_since_user_focused_omnibox = base::Seconds(3);
    log.ukm_source_id = ukm::NoURLSourceId();

    RecordMetrics(log);

    // Verify Time metrics.
    histogram_tester.ExpectUniqueSample(
        "Omnibox.CrossDeviceTab.Match.FocusToOpenTime",
        base::Seconds(3).InMilliseconds(), 1);
    histogram_tester.ExpectUniqueSample("Omnibox.CrossDeviceTab.Match.ClickAge",
                                        base::Minutes(2).InMilliseconds(), 1);
    histogram_tester.ExpectUniqueSample("Omnibox.CrossDeviceTab.Match.ShowAge",
                                        base::Minutes(2).InMilliseconds(), 1);
  }

  // Case 2: Match shown but NOT clicked (another match clicked).
  {
    base::HistogramTester histogram_tester;
    AutocompleteResult result;
    result.AppendMatches(
        {BuildCrossDeviceMatch(/*with_action=*/true),
         BuildMatch(omnibox::AutocompleteMatchType::kUrlWhatYouTyped)});

    SessionData session;
    session.zero_prefix_suggestions_shown_in_session = true;
    session.zero_prefix_url_suggestions_shown_in_session = true;

    // Select the second match (index 1), which is NOT cross device.
    OmniboxLog log = BuildOmniboxLog(result, /*selected_index=*/1,
                                     /*session_data=*/session);
    log.selection.state = OmniboxPopupSelection::LineState::kNormal;
    log.elapsed_time_since_user_focused_omnibox = base::Seconds(3);
    log.ukm_source_id = ukm::NoURLSourceId();

    RecordMetrics(log);

    // Verify NO focus/age metrics for cross device tab (since it wasn't
    // clicked).
    histogram_tester.ExpectTotalCount(
        "Omnibox.CrossDeviceTab.Match.FocusToOpenTime", 0);
    histogram_tester.ExpectTotalCount("Omnibox.CrossDeviceTab.Match.ClickAge",
                                      0);
    histogram_tester.ExpectUniqueSample("Omnibox.CrossDeviceTab.Match.ShowAge",
                                        base::Minutes(2).InMilliseconds(), 1);
  }

  // Case 3: Action clicked.
  {
    base::HistogramTester histogram_tester;
    AutocompleteResult result;
    result.AppendMatches({BuildCrossDeviceMatch(/*with_action=*/true)});

    SessionData session;
    session.zero_prefix_suggestions_shown_in_session = true;
    session.zero_prefix_url_suggestions_shown_in_session = true;

    OmniboxLog log = BuildOmniboxLog(result, /*selected_index=*/0,
                                     /*session_data=*/session);
    // Select the action on match 0.
    log.selection.state =
        OmniboxPopupSelection::LineState::kFocusedButtonAction;
    log.selection.action_index = 0;
    log.elapsed_time_since_user_focused_omnibox = base::Seconds(5);
    log.ukm_source_id = ukm::NoURLSourceId();

    RecordMetrics(log);

    // Verify Action Time metrics.
    histogram_tester.ExpectUniqueSample(
        "Omnibox.CrossDeviceTab.Action.FocusToOpenTime",
        base::Seconds(5).InMilliseconds(), 1);
    histogram_tester.ExpectUniqueSample(
        "Omnibox.CrossDeviceTab.Action.ClickAge",
        base::Minutes(2).InMilliseconds(), 1);
    histogram_tester.ExpectUniqueSample("Omnibox.CrossDeviceTab.Match.ShowAge",
                                        base::Minutes(2).InMilliseconds(), 1);
  }

  // Case 4: Match clicked, with multiple actions (dummy action at index 0,
  // CrossDeviceTabAction at index 1).
  {
    base::HistogramTester histogram_tester;
    AutocompleteResult result;
    // Build match with multiple actions.
    AutocompleteMatch match = BuildCrossDeviceMatch(/*with_action=*/true);
    // Prepend a dummy action.
    match.actions.insert(
        match.actions.begin(),
        base::MakeRefCounted<OmniboxAction>(OmniboxAction::LabelStrings(),
                                            GURL("chrome://settings")));
    result.AppendMatches({match});

    SessionData session;
    session.zero_prefix_suggestions_shown_in_session = true;
    session.zero_prefix_url_suggestions_shown_in_session = true;

    OmniboxLog log = BuildOmniboxLog(result, /*selected_index=*/0,
                                     /*session_data=*/session);
    log.selection.state = OmniboxPopupSelection::LineState::kNormal;
    log.elapsed_time_since_user_focused_omnibox = base::Seconds(3);
    log.ukm_source_id = ukm::NoURLSourceId();

    RecordMetrics(log);

    // Verify Time metrics.
    histogram_tester.ExpectUniqueSample(
        "Omnibox.CrossDeviceTab.Match.FocusToOpenTime",
        base::Seconds(3).InMilliseconds(), 1);
    // ClickAge and ShowAge should still be logged correctly, finding the action
    // at index 1.
    histogram_tester.ExpectUniqueSample("Omnibox.CrossDeviceTab.Match.ClickAge",
                                        base::Minutes(2).InMilliseconds(), 1);
    histogram_tester.ExpectUniqueSample("Omnibox.CrossDeviceTab.Match.ShowAge",
                                        base::Minutes(2).InMilliseconds(), 1);
  }

  // Case 5: Action clicked, with multiple actions (dummy action at index 0,
  // CrossDeviceTabAction at index 1).
  {
    base::HistogramTester histogram_tester;
    AutocompleteResult result;
    AutocompleteMatch match = BuildCrossDeviceMatch(/*with_action=*/true);
    match.actions.insert(
        match.actions.begin(),
        base::MakeRefCounted<OmniboxAction>(OmniboxAction::LabelStrings(),
                                            GURL("chrome://settings")));
    result.AppendMatches({match});

    SessionData session;
    session.zero_prefix_suggestions_shown_in_session = true;
    session.zero_prefix_url_suggestions_shown_in_session = true;

    OmniboxLog log = BuildOmniboxLog(result, /*selected_index=*/0,
                                     /*session_data=*/session);
    // Select the action at index 1 (the CrossDeviceTabAction).
    log.selection.state =
        OmniboxPopupSelection::LineState::kFocusedButtonAction;
    log.selection.action_index = 1;
    log.elapsed_time_since_user_focused_omnibox = base::Seconds(5);
    log.ukm_source_id = ukm::NoURLSourceId();

    RecordMetrics(log);

    // Verify Action Time metrics (should find the action at index 1).
    histogram_tester.ExpectUniqueSample(
        "Omnibox.CrossDeviceTab.Action.FocusToOpenTime",
        base::Seconds(5).InMilliseconds(), 1);
    histogram_tester.ExpectUniqueSample(
        "Omnibox.CrossDeviceTab.Action.ClickAge",
        base::Minutes(2).InMilliseconds(), 1);
    histogram_tester.ExpectUniqueSample("Omnibox.CrossDeviceTab.Match.ShowAge",
                                        base::Minutes(2).InMilliseconds(), 1);
  }
}

// TODO(b/261895038): This test is flaky on android.  Currently scoring signals
// logging is only enabled on desktop, so disable for mobile.
#if !(BUILDFLAG(IS_IOS) || BUILDFLAG(IS_ANDROID))
TEST_F(OmniboxMetricsProviderTest, LogScoringSignals) {
  // Enable feature flag to log scoring signals.
  OmniboxFieldTrial::ScopedMLConfigForTesting scoped_ml_config;
  scoped_ml_config.GetMLConfig().log_url_scoring_signals = true;

  // Populate a set of scoring signals with some test values. This will be used
  // to ensure the scoring signals are being propagated correctly.
  OmniboxScoringSignals expected_url_scoring_signals;
  expected_url_scoring_signals.set_first_bookmark_title_match_position(3);
  expected_url_scoring_signals.set_allowed_to_be_default_match(true);
  expected_url_scoring_signals.set_length_of_url(20);

  OmniboxScoringSignals expected_search_scoring_signals;
  expected_search_scoring_signals.set_search_suggest_relevance(1000);
  expected_search_scoring_signals.set_is_search_suggest_entity(true);

  // Create matches and populate the scoring signals. Signals should only be
  // logged for non-search suggestions.
  ACMatches matches = {
      BuildMatch(omnibox::AutocompleteMatchType::kBookmarkTitle),
      BuildMatch(omnibox::AutocompleteMatchType::kSearchWhatYouTyped)};
  for (auto& match : matches) {
    match.scoring_signals = AutocompleteMatch::IsSearchHistoryType(match.type)
                                ? expected_search_scoring_signals
                                : expected_url_scoring_signals;
  }
  AutocompleteResult result;
  result.AppendMatches(matches);

  // Create the log and call simulate logging.
  OmniboxLog log =
      BuildOmniboxLog(result, /*selected_index=*/1, /*session_data=*/{});
  RecordLogAndVerifyScoringSignals(log, *matches[0].scoring_signals);

  // Now, "turn on" incognito mode, scoring signals should not be logged.
  log.is_incognito = true;
  RecordLogAndVerifyScoringSignals(log, *matches[0].scoring_signals);
}
#endif  // !(BUILDFLAG(IS_IOS) || BUILDFLAG(IS_ANDROID))

// Every result type the client can log needs a summarized type, so that the
// client histograms agree with the server-side summary of the same events.
TEST_F(OmniboxMetricsProviderTest, GetClientSummarizedResultType_MapsAllTypes) {
  using Suggestion = metrics::OmniboxEventProto::Suggestion;
  for (int i = Suggestion::ResultType_MIN; i <= Suggestion::ResultType_MAX;
       ++i) {
    if (!Suggestion::ResultType_IsValid(i) ||
        i == Suggestion::UNKNOWN_RESULT_TYPE) {
      continue;
    }
    const auto type = static_cast<Suggestion::ResultType>(i);
    EXPECT_NE(ClientSummarizedResultType::kUnknown,
              OmniboxMetricsProvider::GetClientSummarizedResultType(type))
        << Suggestion::ResultType_Name(type);
  }

  EXPECT_EQ(ClientSummarizedResultType::kUnknown,
            OmniboxMetricsProvider::GetClientSummarizedResultType(
                Suggestion::UNKNOWN_RESULT_TYPE));
  EXPECT_EQ(ClientSummarizedResultType::kUrl,
            OmniboxMetricsProvider::GetClientSummarizedResultType(
                Suggestion::TAB_GROUP));
  EXPECT_EQ(ClientSummarizedResultType::kOnDevice,
            OmniboxMetricsProvider::GetClientSummarizedResultType(
                Suggestion::NULL_RESULT_MESSAGE));
  EXPECT_EQ(ClientSummarizedResultType::kSearch,
            OmniboxMetricsProvider::GetClientSummarizedResultType(
                Suggestion::FEATURED_AGENT_EXTENSION_SEARCH));
}

TEST_F(OmniboxMetricsProviderTest, RecordOmniboxEvent_FeaturesTriggered) {
  metrics_provider_->OnRecordingEnabled();

  AutocompleteResult result;
  result.AppendMatches(
      {BuildMatch(omnibox::AutocompleteMatchType::kSearchSuggest)});
  OmniboxLog log =
      BuildOmniboxLog(result, /*selected_index=*/0, /*session_data=*/{});
  log.ukm_source_id = ukm::NoURLSourceId();
  log.features_triggered = {
      metrics::OmniboxEventProto_Feature_RICH_AUTOCOMPLETION,
      metrics::OmniboxEventProto_Feature_AIM_PAGE_ACTION_OMNIBOX_ENTRYPOINT};
  log.features_triggered_in_session = {
      metrics::OmniboxEventProto_Feature_RICH_AUTOCOMPLETION,
      metrics::OmniboxEventProto_Feature_REMOTE_SEARCH_FEATURE,
      metrics::OmniboxEventProto_Feature_AIM_PAGE_ACTION_OMNIBOX_ENTRYPOINT};

  OmniboxEventGlobalTracker::GetInstance()->OnURLOpened(&log);

  metrics::ChromeUserMetricsExtension uma_proto;
  metrics_provider_->ProvideCurrentSessionData(&uma_proto);
  ASSERT_EQ(uma_proto.omnibox_event_size(), 1);
  const metrics::OmniboxEventProto& omnibox_event = uma_proto.omnibox_event(0);

  ASSERT_EQ(omnibox_event.feature_triggered_size(), 2);
  EXPECT_EQ(omnibox_event.feature_triggered(0),
            metrics::OmniboxEventProto_Feature_RICH_AUTOCOMPLETION);
  EXPECT_EQ(
      omnibox_event.feature_triggered(1),
      metrics::OmniboxEventProto_Feature_AIM_PAGE_ACTION_OMNIBOX_ENTRYPOINT);

  ASSERT_EQ(omnibox_event.feature_triggered_in_session_size(), 3);
  EXPECT_EQ(omnibox_event.feature_triggered_in_session(0),
            metrics::OmniboxEventProto_Feature_RICH_AUTOCOMPLETION);
  EXPECT_EQ(omnibox_event.feature_triggered_in_session(1),
            metrics::OmniboxEventProto_Feature_REMOTE_SEARCH_FEATURE);
  EXPECT_EQ(
      omnibox_event.feature_triggered_in_session(2),
      metrics::OmniboxEventProto_Feature_AIM_PAGE_ACTION_OMNIBOX_ENTRYPOINT);
}
