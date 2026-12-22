// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/omnibox/browser/searchbox_utils.h"

#include <memory>
#include <vector>

#include "base/memory/scoped_refptr.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/omnibox/browser/actions/contextual_search_action.h"
#include "components/omnibox/browser/actions/omnibox_action.h"
#include "components/omnibox/browser/actions/omnibox_action_concepts.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "components/omnibox/browser/autocomplete_match_type.h"
#include "components/omnibox/browser/fake_autocomplete_controller.h"
#include "components/omnibox/browser/fake_autocomplete_provider_client.h"
#include "components/omnibox/browser/mock_autocomplete_provider_client.h"
#include "components/omnibox/browser/omnibox_popup_selection.h"
#include "components/omnibox/browser/test_omnibox_client.h"
#if !BUILDFLAG(IS_IOS)
#include "components/omnibox/browser/vector_icons.h"
#endif  // !BUILDFLAG(IS_IOS)
#include "components/omnibox/common/omnibox_features.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_service.h"
#include "components/search_engines/template_url_starter_pack_data.h"
#include "components/strings/grit/components_strings.h"
#include "components/vector_icons/vector_icons.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/ui_base_features.h"
#include "ui/gfx/vector_icon_types.h"
#include "url/gurl.h"

using ::testing::_;
using ::testing::Return;

namespace searchbox {

class SearchboxUtilsTest : public testing::Test {
 protected:
  SearchboxUtilsTest() : autocomplete_controller_(&task_environment_) {}

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  FakeAutocompleteController autocomplete_controller_;
  TestOmniboxClient client_;
};

class MockOmniboxAction : public OmniboxAction {
 public:
  explicit MockOmniboxAction(GURL url)
      : OmniboxAction(OmniboxAction::LabelStrings(), url) {}
  OmniboxActionId ActionId() const override { return OmniboxActionId::PEDAL; }
  MOCK_METHOD(void, Execute, (ExecutionContext & context), (const, override));

 private:
  ~MockOmniboxAction() override = default;
};

TEST_F(SearchboxUtilsTest, OpenMatchNormal) {
  AutocompleteMatch match(nullptr, 1000, false,
                          omnibox::AutocompleteMatchType::kUrlWhatYouTyped);
  match.destination_url = GURL("https://example.com");

  autocomplete_controller_.internal_result_.AppendMatches({match});

  // Set timestamps to satisfy DCHECK:
  // first_modification_timestamp <= last_time_default_match_changed_
  base::TimeTicks now = base::TimeTicks::Now();
  autocomplete_controller_.last_time_default_match_changed_ =
      now - base::Seconds(1);
  InteractionMetricsTracker metrics_tracker;
  metrics_tracker.set_last_omnibox_focus(now - base::Seconds(3));
  metrics_tracker.set_time_user_first_modified_omnibox(now - base::Seconds(2));
  metrics_tracker.set_match_selection_timestamp(now);

  EXPECT_CALL(client_, OnAutocompleteAccept(
                           GURL("https://example.com"), _,
                           ui::mojom::WindowOpenDisposition::kCurrentTab, _, _,
                           _, _, _, _, _, _))
      .Times(1);

  OpenMatch(&autocomplete_controller_, &client_,
            MakeAutocompleteSnapshot(&autocomplete_controller_),
            OmniboxPopupSelection(0), match,
            ui::mojom::WindowOpenDisposition::kCurrentTab, metrics_tracker,
            metrics::OmniboxEventProto::INVALID, u"");
}

TEST_F(SearchboxUtilsTest, OpenMatchWithAction) {
  AutocompleteMatch match(nullptr, 1000, false,
                          omnibox::AutocompleteMatchType::kSearchSuggest);
  match.destination_url = GURL("https://example.com");
  scoped_refptr<MockOmniboxAction> action =
      base::MakeRefCounted<MockOmniboxAction>(GURL("chrome://settings"));
  match.actions.push_back(action);

  autocomplete_controller_.internal_result_.AppendMatches({match});

  // Set timestamps to satisfy DCHECK:
  // first_modification_timestamp <= last_time_default_match_changed_
  base::TimeTicks now = base::TimeTicks::Now();
  autocomplete_controller_.last_time_default_match_changed_ =
      now - base::Seconds(1);
  InteractionMetricsTracker metrics_tracker;
  metrics_tracker.set_last_omnibox_focus(now - base::Seconds(3));
  metrics_tracker.set_time_user_first_modified_omnibox(now - base::Seconds(2));
  metrics_tracker.set_match_selection_timestamp(now);

  EXPECT_CALL(client_, OnAutocompleteAccept(_, _, _, _, _, _, _, _, _, _, _))
      .Times(0);
  EXPECT_CALL(*action, Execute(_)).Times(1);

  OmniboxPopupSelection selection(
      0, OmniboxPopupSelection::LineState::kFocusedButtonAction, 0);

  OpenMatch(&autocomplete_controller_, &client_,
            MakeAutocompleteSnapshot(&autocomplete_controller_), selection,
            match, ui::mojom::WindowOpenDisposition::kCurrentTab,
            metrics_tracker, metrics::OmniboxEventProto::INVALID, u"");
}

TEST_F(SearchboxUtilsTest, ComputeOpenDispositionFromModifiers) {
  struct TestCase {
    bool shift;
    bool control;
    bool alt;
    bool command;
    ui::mojom::WindowOpenDisposition expected_disposition;
    int expected_metric_value;
  } test_cases[] = {
      // {shift, control, alt, command, expected_disposition,
      // expected_metric_value}
      {false, false, false, false,
       ui::mojom::WindowOpenDisposition::kCurrentTab, 0},
      {false, true, false, false, ui::mojom::WindowOpenDisposition::kCurrentTab,
       1},
      {false, false, true, false,
       ui::mojom::WindowOpenDisposition::kNewForegroundTab, 2},
      {false, true, true, false,
       ui::mojom::WindowOpenDisposition::kNewForegroundTab, 3},
      {true, false, false, true,
       ui::mojom::WindowOpenDisposition::kNewForegroundTab, 4},
      {true, true, false, true,
       ui::mojom::WindowOpenDisposition::kNewForegroundTab, 5},
      {true, false, true, false,
       ui::mojom::WindowOpenDisposition::kNewBackgroundTab, 6},
      {true, true, true, false,
       ui::mojom::WindowOpenDisposition::kNewBackgroundTab, 7},
      {false, false, false, true,
       ui::mojom::WindowOpenDisposition::kNewBackgroundTab, 8},
      {false, true, false, true,
       ui::mojom::WindowOpenDisposition::kNewBackgroundTab, 9},
      {true, false, false, false, ui::mojom::WindowOpenDisposition::kNewWindow,
       10},
      {true, true, false, false, ui::mojom::WindowOpenDisposition::kNewWindow,
       11},
  };

  for (const auto& test_case : test_cases) {
    base::HistogramTester histogram_tester;
    ui::mojom::WindowOpenDisposition disposition =
        ComputeOpenDispositionFromModifiersAndLogToUma(
            test_case.shift, test_case.control, test_case.alt,
            test_case.command);

    EXPECT_EQ(disposition, test_case.expected_disposition);
    histogram_tester.ExpectUniqueSample(
        "Omnibox.OpenMatchWithKeyboardModifiers",
        test_case.expected_metric_value, 1);
  }
}

TEST_F(SearchboxUtilsTest, ClassifyStringUrl) {
  AutocompleteMatch match;
  GURL alternate_nav_url;
  ClassifyString(&client_, u"https://example.com", /*in_keyword_mode=*/false,
                 /*allow_exact_keyword_match=*/true, &match,
                 &alternate_nav_url);
  EXPECT_TRUE(match.destination_url.is_valid());
  EXPECT_EQ(omnibox::AutocompleteMatchType::kUrlWhatYouTyped, match.type);
  EXPECT_EQ(GURL("https://example.com/"), match.destination_url);
}

TEST_F(SearchboxUtilsTest, ClassifyStringSearchQuery) {
  AutocompleteMatch match;
  GURL alternate_nav_url;
  ClassifyString(&client_, u"test search query", /*in_keyword_mode=*/false,
                 /*allow_exact_keyword_match=*/true, &match,
                 &alternate_nav_url);
  EXPECT_TRUE(match.destination_url.is_valid());
  EXPECT_TRUE(AutocompleteMatch::IsSearchType(match.type));
  EXPECT_EQ(omnibox::AutocompleteMatchType::kSearchWhatYouTyped, match.type);
}

TEST_F(SearchboxUtilsTest, CanPasteAndGo) {
  EXPECT_TRUE(CanPasteAndGo(&client_, u"https://example.com"));
  EXPECT_FALSE(CanPasteAndGo(&client_, u""));
}

TEST_F(SearchboxUtilsTest, FocusChanged) {
  base::HistogramTester histogram_tester;
  InteractionMetricsTracker tracker;

  EXPECT_TRUE(tracker.last_omnibox_focus().is_null());
  EXPECT_FALSE(tracker.focus_resulted_in_navigation());
  EXPECT_TRUE(tracker.match_selection_timestamp().is_null());

  base::TimeTicks now = base::TimeTicks::Now();
  tracker.set_match_selection_timestamp(now);
  EXPECT_EQ(tracker.match_selection_timestamp(), now);

  tracker.FocusChanged(true);
  EXPECT_FALSE(tracker.last_omnibox_focus().is_null());
  EXPECT_FALSE(tracker.focus_resulted_in_navigation());

  tracker.set_focus_resulted_in_navigation(true);
  EXPECT_TRUE(tracker.focus_resulted_in_navigation());

  tracker.FocusChanged(false);
  EXPECT_TRUE(tracker.last_omnibox_focus().is_null());
  histogram_tester.ExpectUniqueSample(
      "Omnibox.FocusResultedInNavigation",
      FocusResultedInNavigationType::kNavigationNoAttachments, 1);
}

TEST_F(SearchboxUtilsTest, DestructorFlushesNavigationMetric) {
  // Flush on destruction when a navigation occurred without a blur event.
  {
    base::HistogramTester histogram_tester;
    {
      InteractionMetricsTracker tracker;
      tracker.FocusChanged(true);
      tracker.set_focus_resulted_in_navigation(true);
    }
    histogram_tester.ExpectUniqueSample(
        "Omnibox.FocusResultedInNavigation",
        FocusResultedInNavigationType::kNavigationNoAttachments, 1);
  }

  // Do not double-log when `FocusChanged(false)` already ran before teardown.
  {
    base::HistogramTester histogram_tester;
    {
      InteractionMetricsTracker tracker;
      tracker.FocusChanged(true);
      tracker.set_focus_resulted_in_navigation(true);
      tracker.FocusChanged(false);
    }
    histogram_tester.ExpectUniqueSample(
        "Omnibox.FocusResultedInNavigation",
        FocusResultedInNavigationType::kNavigationNoAttachments, 1);
  }

  // Do not log on teardown if focus did not result in a navigation.
  {
    base::HistogramTester histogram_tester;
    {
      InteractionMetricsTracker tracker;
      tracker.FocusChanged(true);
    }
    histogram_tester.ExpectTotalCount("Omnibox.FocusResultedInNavigation", 0);
  }
}

TEST_F(SearchboxUtilsTest, GenerateDotComMatch) {
  AutocompleteInput original_input(u"example", 7,
                                   metrics::OmniboxEventProto::NTP,
                                   client_.GetSchemeClassifier());
  original_input.set_prevent_inline_autocomplete(true);
  original_input.set_allow_exact_keyword_match(true);

  AutocompleteInput generated_input;
  AutocompleteMatch match = GenerateDotComMatch(
      &client_, &autocomplete_controller_, original_input, u"example",
      /*selected_match=*/nullptr, &generated_input);

  EXPECT_EQ(u"example", generated_input.text());
  EXPECT_TRUE(generated_input.prevent_inline_autocomplete());
  EXPECT_TRUE(generated_input.allow_exact_keyword_match());

  EXPECT_EQ(omnibox::AutocompleteMatchType::kUrlWhatYouTyped, match.type);
  EXPECT_TRUE(match.destination_url.is_valid());
  EXPECT_EQ(GURL("http://www.example.com/"), match.destination_url);
}

TEST_F(SearchboxUtilsTest, GenerateDotComMatchStripsUntypedJavascriptScheme) {
  AutocompleteInput original_input(u"jav", 3, metrics::OmniboxEventProto::NTP,
                                   client_.GetSchemeClassifier());
  AutocompleteMatch suggestion;
  suggestion.type = omnibox::AutocompleteMatchType::kSearchSuggest;
  suggestion.destination_url = GURL("https://example.com/search?q=javascript");
  suggestion.fill_into_edit = u"javascript:foo";

  AutocompleteInput generated_input;
  AutocompleteMatch match = GenerateDotComMatch(
      &client_, &autocomplete_controller_, original_input,
      suggestion.fill_into_edit, &suggestion, &generated_input);

  EXPECT_EQ(u"foo", generated_input.text());
  EXPECT_EQ(GURL("http://www.foo.com/"), match.destination_url);
}

TEST_F(SearchboxUtilsTest,
       GenerateDotComMatchResetsCursorPositionWhenStrippingJavascriptScheme) {
  AutocompleteInput original_input(u"javascript", 10,
                                   metrics::OmniboxEventProto::NTP,
                                   client_.GetSchemeClassifier());
  AutocompleteMatch suggestion;
  suggestion.type = omnibox::AutocompleteMatchType::kSearchSuggest;
  suggestion.destination_url = GURL("https://example.com/search?q=javascript");
  suggestion.fill_into_edit = u"javascript:foo";

  AutocompleteInput generated_input;
  AutocompleteMatch match = GenerateDotComMatch(
      &client_, &autocomplete_controller_, original_input,
      suggestion.fill_into_edit, &suggestion, &generated_input);

  EXPECT_EQ(u"foo", generated_input.text());
  EXPECT_EQ(std::u16string::npos, generated_input.cursor_position());
  EXPECT_EQ(GURL("http://www.foo.com/"), match.destination_url);
}

TEST_F(SearchboxUtilsTest, GenerateDotComMatchKeepsBookmarkletJavascriptUrl) {
  AutocompleteInput original_input(u"bookmarklet", 11,
                                   metrics::OmniboxEventProto::NTP,
                                   client_.GetSchemeClassifier());
  AutocompleteMatch bookmarklet;
  bookmarklet.destination_url = GURL("javascript:foo");
  bookmarklet.fill_into_edit = u"javascript:foo";

  AutocompleteInput generated_input;
  AutocompleteMatch match = GenerateDotComMatch(
      &client_, &autocomplete_controller_, original_input,
      bookmarklet.fill_into_edit, &bookmarklet, &generated_input);

  EXPECT_EQ(u"javascript:foo", generated_input.text());
  EXPECT_EQ(GURL("javascript:foo"), match.destination_url);
}

TEST_F(SearchboxUtilsTest, GenerateDotComMatchKeepsTypedJavascriptScheme) {
  AutocompleteInput original_input(u"javascript:foo", 14,
                                   metrics::OmniboxEventProto::NTP,
                                   client_.GetSchemeClassifier());

  AutocompleteInput generated_input;
  AutocompleteMatch match = GenerateDotComMatch(
      &client_, &autocomplete_controller_, original_input, u"javascript:foo",
      /*selected_match=*/nullptr, &generated_input);

  EXPECT_EQ(u"javascript:foo", generated_input.text());
  EXPECT_EQ(GURL("javascript:foo"), match.destination_url);
}

TEST_F(SearchboxUtilsTest, GetKeywordLabelNames) {
  TemplateURLService* turl_service = client_.GetTemplateURLService();
  TemplateURLData data;
  data.SetShortName(u"example");
  data.SetKeyword(u"example");
  data.SetURL("https://example.com/search?q={searchTerms}");
  turl_service->Add(std::make_unique<TemplateURL>(data));

  KeywordLabelNames names = GetKeywordLabelNames(u"example", turl_service);
  EXPECT_EQ(u"example", names.short_name);
  EXPECT_FALSE(names.full_name.empty());

  KeywordLabelNames empty_names = GetKeywordLabelNames(u"example", nullptr);
  EXPECT_TRUE(empty_names.short_name.empty());
  EXPECT_TRUE(empty_names.full_name.empty());
}

#if !BUILDFLAG(IS_IOS)
TEST_F(SearchboxUtilsTest, GetKeywordVectorIcon) {
  TemplateURLData gemini_data;
  gemini_data.starter_pack_id =
      static_cast<int>(template_url_starter_pack_data::StarterPackId::kGemini);
  TemplateURL gemini_turl(gemini_data);
  EXPECT_EQ(omnibox::kSparkIcon.name, GetKeywordVectorIcon(gemini_turl).name);

  TemplateURLData aimode_data;
  aimode_data.starter_pack_id =
      static_cast<int>(template_url_starter_pack_data::StarterPackId::kAiMode);
  TemplateURL aimode_turl(aimode_data);

  TemplateURLData bookmarks_data;
  bookmarks_data.starter_pack_id = static_cast<int>(
      template_url_starter_pack_data::StarterPackId::kBookmarks);
  TemplateURL bookmarks_turl(bookmarks_data);

  TemplateURLData history_data;
  history_data.starter_pack_id =
      static_cast<int>(template_url_starter_pack_data::StarterPackId::kHistory);
  TemplateURL history_turl(history_data);

  TemplateURLData tabs_data;
  tabs_data.starter_pack_id =
      static_cast<int>(template_url_starter_pack_data::StarterPackId::kTabs);
  TemplateURL tabs_turl(tabs_data);

  TemplateURLData regular_data;
  regular_data.SetShortName(u"example");
  regular_data.SetKeyword(u"example");
  TemplateURL regular_turl(regular_data);

  // When rounded icons are enabled:
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(features::kRoundedIcons);
    EXPECT_EQ(omnibox::kSearchSparkIcon.name,
              GetKeywordVectorIcon(aimode_turl).name);
    EXPECT_EQ(omnibox::kStarFilledIcon.name,
              GetKeywordVectorIcon(bookmarks_turl).name);
    EXPECT_EQ(vector_icons::kHistoryIcon.name,
              GetKeywordVectorIcon(history_turl).name);
    EXPECT_EQ(omnibox::kChromeProductIcon.name,
              GetKeywordVectorIcon(tabs_turl).name);
    EXPECT_EQ(vector_icons::kSearchIcon.name,
              GetKeywordVectorIcon(regular_turl).name);
  }

  // When rounded icons are disabled:
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(features::kRoundedIcons);
    EXPECT_EQ(omnibox::kSearchSparkOldIcon.name,
              GetKeywordVectorIcon(aimode_turl).name);
    EXPECT_EQ(omnibox::kStarActiveChromeRefreshOldIcon.name,
              GetKeywordVectorIcon(bookmarks_turl).name);
    EXPECT_EQ(vector_icons::kHistoryChromeRefreshOldIcon.name,
              GetKeywordVectorIcon(history_turl).name);
    EXPECT_EQ(omnibox::kProductChromeRefreshOldIcon.name,
              GetKeywordVectorIcon(tabs_turl).name);
    EXPECT_EQ(vector_icons::kSearchChromeRefreshOldIcon.name,
              GetKeywordVectorIcon(regular_turl).name);
  }
}
#endif  // !BUILDFLAG(IS_IOS)

TEST_F(SearchboxUtilsTest,
       GetAccessibilityLabelForSelection_SidePanelDescription) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kWebUIOmniboxAskGAboutThisPage,
      {{"Omnibox_AskGSuggestionSidePanelDescription", "true"}});
  MockAutocompleteProviderClient provider_client;

  AutocompleteMatch entrypoint_match(nullptr, 1000, false,
                                     omnibox::AutocompleteMatchType::kPedal);
  entrypoint_match.takeover_action =
      base::MakeRefCounted<ContextualSearchOpenLensAction>();
  AutocompleteMatch contextual_match(
      nullptr, 1000, false, omnibox::AutocompleteMatchType::kSearchSuggest);
  contextual_match.subtypes.insert(
      omnibox::SuggestSubtype::SUBTYPE_CONTEXTUAL_SEARCH);
  contextual_match.description = u"Opens in side panel";
  AutocompleteResult result;
  result.AppendMatches({entrypoint_match, contextual_match});

  auto get_label = [&](size_t line) {
    return GetAccessibilityLabelForSelection(
        result, OmniboxPopupSelection(line), /*header_text=*/u"",
        /*match_text=*/u"foo", /*include_positional_info=*/false,
        /*template_url_service=*/nullptr, &provider_client);
  };
  const std::u16string entrypoint_label =
      l10n_util::GetStringUTF16(IDS_ACC_CONTEXTUAL_SEARCH_OPEN_LENS_ACTION);

  // Not narrated when the AskG action won't open the side panel.
  EXPECT_EQ(get_label(0), entrypoint_label);
  EXPECT_EQ(get_label(1), u"foo search suggestion");

  ON_CALL(provider_client, ShouldOpenCoBrowsePanel())
      .WillByDefault(Return(true));
  EXPECT_EQ(get_label(0),
            l10n_util::GetStringFUTF16(
                IDS_ACC_CONTEXTUAL_SEARCH_OPENS_IN_SIDE_PANEL_SUFFIX,
                entrypoint_label));
  EXPECT_EQ(get_label(1),
            l10n_util::GetStringFUTF16(
                IDS_ACC_CONTEXTUAL_SEARCH_OPENS_IN_SIDE_PANEL_SUFFIX,
                u"foo search suggestion"));
}

TEST_F(SearchboxUtilsTest,
       GetAccessibilityLabelForSelection_FeaturedKeywordMode) {
  FakeAutocompleteProviderClient provider_client;
  TemplateURLService* turl_service = provider_client.GetTemplateURLService();
  turl_service->Load();
  turl_service->RegisterExtensionControlledTURL(
      "ext_agent", "My Agent", "myagent",
      "chrome-extension://ext_agent/?q={searchTerms}",
      base::Time::FromSecondsSinceUnixEpoch(100),
      /*unscoped_mode_allowed=*/false);

  AutocompleteMatch match(
      nullptr, 1465, false,
      omnibox::AutocompleteMatchType::kFeaturedEnterpriseSearch);
  match.keyword = u"myagent";
  match.associated_keyword = u"myagent";
  match.fill_into_edit = u"@myagent";
  AutocompleteResult result;
  result.AppendMatches({match});

  const std::u16string expected_with_at = l10n_util::GetStringFUTF16(
      IDS_ACC_KEYWORD_MODE_WITH_SHORTCUT, u"@myagent", u"My Agent");
  EXPECT_EQ(
      GetAccessibilityLabelForSelection(
          result,
          OmniboxPopupSelection(0,
                                OmniboxPopupSelection::LineState::kKeywordMode),
          /*header_text=*/u"", /*match_text=*/u"",
          /*include_positional_info=*/false, turl_service, &provider_client),
      expected_with_at);

  // Falls back to `match.keyword` when `fill_into_edit` is empty.
  match.fill_into_edit.clear();
  AutocompleteResult fallback_result;
  fallback_result.AppendMatches({match});
  const std::u16string expected_fallback = l10n_util::GetStringFUTF16(
      IDS_ACC_KEYWORD_MODE_WITH_SHORTCUT, u"myagent", u"My Agent");
  EXPECT_EQ(
      GetAccessibilityLabelForSelection(
          fallback_result,
          OmniboxPopupSelection(0,
                                OmniboxPopupSelection::LineState::kKeywordMode),
          /*header_text=*/u"", /*match_text=*/u"",
          /*include_positional_info=*/false, turl_service, &provider_client),
      expected_fallback);
}

}  // namespace searchbox
