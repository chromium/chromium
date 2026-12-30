// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"

#include <stddef.h>

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "chrome/browser/contextual_search/contextual_search_service_factory.h"
#include "chrome/browser/ui/omnibox/chrome_omnibox_client.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_state_manager.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_view.h"
#include "chrome/browser/ui/omnibox/omnibox_view.h"
#include "chrome/browser/ui/omnibox/test_omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/test_omnibox_popup_view.h"
#include "chrome/browser/ui/omnibox/test_omnibox_view.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/testing_profile.h"
#include "components/contextual_search/contextual_search_metrics_recorder.h"
#include "components/contextual_search/mock_contextual_search_service.h"
#include "components/contextual_search/mock_contextual_search_session_handle.h"
#include "components/contextual_tasks/public/features.h"
#include "components/contextual_tasks/public/mock_contextual_tasks_service.h"
#include "components/contextual_tasks/public/query_contextualizer.h"
#include "components/omnibox/browser/actions/omnibox_action.h"
#include "components/omnibox/browser/actions/tab_switch_action.h"
#include "components/omnibox/browser/autocomplete_controller.h"
#include "components/omnibox/browser/autocomplete_enums.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "components/omnibox/browser/fake_autocomplete_controller.h"
#include "components/omnibox/browser/fake_autocomplete_provider_client.h"
#include "components/omnibox/browser/omnibox_event_global_tracker.h"
#include "components/omnibox/browser/omnibox_log.h"
#include "components/omnibox/browser/omnibox_prefs.h"
#include "components/omnibox/browser/omnibox_triggered_feature_service.h"
#include "components/omnibox/browser/open_tab_provider.h"
#include "components/omnibox/browser/search_provider.h"
#include "components/omnibox/browser/test_location_bar_model.h"
#include "components/omnibox/browser/test_omnibox_client.h"
#include "components/omnibox/browser/test_scheme_classifier.h"
#include "components/omnibox/browser/unscoped_extension_provider.h"
#include "components/omnibox/common/composebox_features.h"
#include "components/omnibox/common/omnibox_feature_configs.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/omnibox/common/omnibox_focus_state.h"
#include "components/search_engines/template_url_service.h"
#include "components/search_engines/template_url_starter_pack_data.h"
#include "components/sessions/core/session_id.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "components/url_formatter/url_fixer.h"
#include "components/web_distiller/core/url_constants.h"
#include "components/web_distiller/core/url_utils.h"
#include "content/public/test/browser_task_environment.h"
#include "extensions/buildflags/buildflags.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/metrics_proto/omnibox_event.pb.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/image/image_unittest_util.h"

#if BUILDFLAG(ENABLE_EXTENSIONS)
#include "extensions/common/extension_features.h"  // nogncheck
#endif

using metrics::OmniboxEventProto;
using Selection = OmniboxPopupSelection;
using testing::_;
using testing::DoAll;
using testing::Return;
using testing::SaveArg;

namespace ui {
struct AXNodeData;
}

namespace {

void OpenUrlFromEditBox(OmniboxController* controller,
                        TestOmniboxEditModel* model,
                        const std::u16string url_text,
                        bool is_autocompleted) {
  AutocompleteMatch match(
      controller->autocomplete_controller()->search_provider(), 0, false,
      omnibox::AutocompleteMatchType::kOpenTab);
  match.destination_url = GURL(url_text);
  match.allowed_to_be_default_match = true;
  if (is_autocompleted) {
    match.inline_autocompletion = url_text;
  } else {
    model->SetUserText(url_text);
  }
  model->OnSetFocus(false);
  model->OpenMatchForTesting(match,
                             ui::mojom::WindowOpenDisposition::kCurrentTab,
                             GURL(), std::u16string(), 0);
}

class FakeQueryContextualizerDelegate
    : public contextual_tasks::QueryContextualizer::Delegate {
 public:
  GURL GetTabUrl(contextual_tasks::QueryContextualizer::TabId id) override {
    return GURL();
  }
  SessionID GetTabSessionId(
      contextual_tasks::QueryContextualizer::TabId id) override {
    return SessionID::InvalidValue();
  }
  void GetPageContext(
      contextual_tasks::QueryContextualizer::TabId id,
      base::OnceCallback<void(std::unique_ptr<lens::ContextualInputData>)>
          callback) override {
    std::move(callback).Run(nullptr);
  }
  bool IsTabValid(contextual_tasks::QueryContextualizer::TabId id) override {
    return false;
  }
  std::optional<lens::ImageEncodingOptions>
  GetTabViewportEncodingOptionsForQueryContextualizer() override {
    return std::nullopt;
  }

  contextual_search::ContextualSearchSessionHandle*
  GetOrCreateSessionHandleForQueryContextualizer() override {
    return nullptr;
  }
  void GetRelevantTabsForQuery(
      const std::string& query_text,
      const std::vector<GURL>& attached_context_urls,
      base::OnceCallback<void(
          std::vector<contextual_tasks::QueryContextualizer::TabId>)> callback)
      override {
    std::move(callback).Run({});
  }
};

using TaskIdType = std::optional<base::Uuid>;
using TabIdList = std::vector<contextual_tasks::QueryContextualizer::TabId>;
using IneligibleCallback =
    contextual_tasks::QueryContextualizer::PageContextIneligibleCallback;
using ProcessedCallback =
    contextual_tasks::QueryContextualizer::TabProcessedCallback;
using ContCallback =
    contextual_tasks::QueryContextualizer::ContextualizedCallback;

class MockQueryContextualizer : public contextual_tasks::QueryContextualizer {
 public:
  MockQueryContextualizer(
      contextual_tasks::ContextualTasksService* service,
      contextual_tasks::QueryContextualizer::Delegate* delegate)
      : QueryContextualizer(service, delegate) {}
  ~MockQueryContextualizer() override = default;

  void Contextualize(contextual_tasks::QueryContextualizer::ContextualizeParams
                         params) override {
    std::vector<contextual_tasks::QueryContextualizer::TabId> force_tabs =
        params.auto_suggested_chip_tabs;
    if (force_tabs.empty()) {
      force_tabs = params.tabs_for_contextual_searchbox_first_turn;
    }
    MockContextualize(params.task_id, params.query_text,
                      params.tabs_to_recontextualize, force_tabs);
    std::move(params.complete_callback).Run(nullptr);
  }

  MOCK_METHOD(void,
              MockContextualize,
              (const TaskIdType& task_id,
               const std::string& query_text,
               const TabIdList& tabs_to_recontextualize,
               const TabIdList& tabs_to_force_contextualize),
              ());
};

}  // namespace

class OmniboxEditModelTest : public testing::Test {
 public:
  OmniboxEditModelTest() {
    // Create the controller and the view and wire them together.
    auto client = std::make_unique<TestOmniboxClient>();
    auto* client_ptr = client.get();
    controller_ = std::make_unique<OmniboxController>(std::move(client));
    controller_->SetEditModelForTesting(std::make_unique<TestOmniboxEditModel>(
        controller_.get(), pref_service()));
    view_ = std::make_unique<TestOmniboxView>(controller_.get());

    EXPECT_CALL(*client_ptr, GetPrefs()).WillRepeatedly(Return(pref_service()));
  }

  void SetUp() override {
    omnibox::RegisterProfilePrefs(
        static_cast<sync_preferences::TestingPrefServiceSyncable*>(
            pref_service())
            ->registry());
    omnibox::RegisterProfilePrefs(
        static_cast<sync_preferences::TestingPrefServiceSyncable*>(
            classifier_pref_service())
            ->registry());
  }

  PrefService* pref_service() {
    return controller()
        ->autocomplete_controller()
        ->autocomplete_provider_client()
        ->GetPrefs();
  }
  PrefService* classifier_pref_service() {
    return client()
        ->autocomplete_classifier()
        ->autocomplete_controller()
        ->autocomplete_provider_client()
        ->GetPrefs();
  }
  TestOmniboxView* view() { return view_.get(); }
  TestLocationBarModel* location_bar_model() {
    return client()->location_bar_model();
  }
  TestOmniboxEditModel* model() {
    return static_cast<TestOmniboxEditModel*>(controller_->edit_model());
  }
  OmniboxController* controller() { return controller_.get(); }
  TestOmniboxClient* client() {
    return static_cast<TestOmniboxClient*>(controller()->client());
  }

 protected:
  base::test::TaskEnvironment task_environment_;
  std::unique_ptr<OmniboxController> controller_;
  std::unique_ptr<TestOmniboxView> view_;
};

// Verifies that `OmniboxEditModel` properly updates inline autocomplete text
// in the attached view during typing, reverting, and accepting temporary text.
// Ensures that `inline_autocompletion()` reflects the expected suggestions.
TEST_F(OmniboxEditModelTest, InlineAutocompleteText) {
  // Test if the model updates the inline autocomplete text in the view.
  EXPECT_EQ(std::u16string(), view()->inline_autocompletion());
  model()->SetUserText(u"he");
  model()->OnPopupDataChanged(std::u16string(),
                              /*is_temporary_text=*/false, u"llo",
                              std::u16string(), std::u16string(),
                              KeywordState::kNone, std::u16string(), {});
  EXPECT_EQ(u"hello", view()->GetText());
  EXPECT_EQ(u"llo", view()->inline_autocompletion());

  std::u16string text_before = u"he";
  std::u16string text_after = u"hel";
  OmniboxView::StateChanges state_changes{
      &text_before, &text_after, {3, 3}, false, true, false, false};
  model()->OnAfterPossibleChange(state_changes, true);
  EXPECT_EQ(std::u16string(), view()->inline_autocompletion());
  model()->OnPopupDataChanged(std::u16string(),
                              /*is_temporary_text=*/false, u"lo",
                              std::u16string(), std::u16string(),
                              KeywordState::kNone, std::u16string(), {});
  EXPECT_EQ(u"hello", view()->GetText());
  EXPECT_EQ(u"lo", view()->inline_autocompletion());

  model()->Revert();
  EXPECT_EQ(std::u16string(), view()->GetText());
  EXPECT_EQ(std::u16string(), view()->inline_autocompletion());

  model()->SetUserText(u"he");
  model()->OnPopupDataChanged(std::u16string(),
                              /*is_temporary_text=*/false, u"llo",
                              std::u16string(), std::u16string(),
                              KeywordState::kNone, std::u16string(), {});
  EXPECT_EQ(u"hello", view()->GetText());
  EXPECT_EQ(u"llo", view()->inline_autocompletion());

  model()->AcceptTemporaryTextAsUserText();
  EXPECT_EQ(u"hello", view()->GetText());
  EXPECT_EQ(std::u16string(), view()->inline_autocompletion());
}

// Verifies that `AcceptAdditionalText()` does nothing unless the default match
// is shown as additional text without inline autocompletion, with the caret at
// the end and nothing selected.
TEST_F(OmniboxEditModelTest, AcceptAdditionalTextDoesNothing) {
  model()->OnSetFocus(false);
  view()->SetUserText(u"123");
  AutocompleteMatch match;
  match.fill_into_edit = u"abc.com/123";

  // No additional text.
  model()->OnPopupDataChanged(std::u16string(), /*is_temporary_text=*/false,
                              std::u16string(), std::u16string(),
                              std::u16string(), KeywordState::kNone,
                              std::u16string(), match);
  EXPECT_FALSE(model()->AcceptAdditionalText());
  EXPECT_EQ(u"123", view()->GetText());
  EXPECT_EQ(u"123", model()->user_text());

  // Additional text, but the caret isn't at the end.
  match.additional_text = u"abc.com/123";
  model()->OnPopupDataChanged(std::u16string(), /*is_temporary_text=*/false,
                              std::u16string(), std::u16string(),
                              std::u16string(), KeywordState::kNone,
                              match.additional_text, match);
  view()->SetSelectionBounds(gfx::Range(1));
  EXPECT_FALSE(model()->AcceptAdditionalText());
  EXPECT_EQ(u"123", view()->GetText());
  EXPECT_EQ(u"123", model()->user_text());

  // Additional text, but text is selected.
  view()->SetSelectionBounds(gfx::Range(0, 3));
  EXPECT_FALSE(model()->AcceptAdditionalText());
  EXPECT_EQ(u"123", view()->GetText());
  EXPECT_EQ(u"123", model()->user_text());
  view()->SetSelectionBounds(gfx::Range(3));

  // Additional text with inline autocompletion, e.g. when the input is a prefix
  // of the match's title: '123[ 456] - abc.com/123'. The inline
  // autocompletion can be accepted instead.
  match.inline_autocompletion = u" 456";
  model()->OnPopupDataChanged(std::u16string(), /*is_temporary_text=*/false,
                              match.inline_autocompletion, std::u16string(),
                              std::u16string(), KeywordState::kNone,
                              match.additional_text, match);
  ASSERT_EQ(u"123 456", view()->GetText());
  EXPECT_FALSE(model()->AcceptAdditionalText());
  EXPECT_EQ(u"123 456", view()->GetText());
  EXPECT_EQ(u"123", model()->user_text());

  // Temporary text, e.g. when the user arrows to a match with additional text.
  match.inline_autocompletion.clear();
  model()->OnPopupDataChanged(match.fill_into_edit, /*is_temporary_text=*/true,
                              std::u16string(), std::u16string(),
                              std::u16string(), KeywordState::kNone,
                              std::u16string(), match);
  ASSERT_TRUE(model()->has_temporary_text());
  EXPECT_FALSE(model()->AcceptAdditionalText());
  EXPECT_EQ(u"123", model()->user_text());
}

// Verifies that `AcceptInlineAutocompletionAsUserText()` appends the inline
// autocompletion to the user text, and does nothing without one.
TEST_F(OmniboxEditModelTest, AcceptInlineAutocompletionAsUserText) {
  model()->SetUserText(u"he");
  model()->AcceptInlineAutocompletionAsUserText();
  EXPECT_EQ(u"he", model()->user_text());

  model()->OnPopupDataChanged(std::u16string(),
                              /*is_temporary_text=*/false, u"llo",
                              std::u16string(), std::u16string(),
                              KeywordState::kNone, std::u16string(), {});
  EXPECT_EQ(u"he", model()->user_text());
  EXPECT_EQ(u"llo", view()->inline_autocompletion());

  model()->AcceptInlineAutocompletionAsUserText();
  EXPECT_EQ(u"hello", model()->user_text());
  EXPECT_TRUE(model()->user_input_in_progress());
  EXPECT_EQ(u"hello", view()->GetText());
  EXPECT_EQ(std::u16string(), view()->inline_autocompletion());

  // The autocompletion was accepted, so accepting again changes nothing.
  model()->AcceptInlineAutocompletionAsUserText();
  EXPECT_EQ(u"hello", model()->user_text());
}

// Verifies that `ClearPopupSelection()` drops the inline autocompletion, e.g.
// when the Full WebUI omnibox selects the "+" button, so that blurring doesn't
// accept it as the user's draft.
TEST_F(OmniboxEditModelTest, ClearPopupSelectionClearsInlineAutocompletion) {
  model()->SetUserText(u"he");
  model()->OnPopupDataChanged(std::u16string(),
                              /*is_temporary_text=*/false, u"llo",
                              std::u16string(), std::u16string(),
                              KeywordState::kNone, std::u16string(), {});
  ASSERT_EQ(u"hello", view()->GetText());

  model()->ClearPopupSelection();
  EXPECT_EQ(u"he", view()->GetText());
  EXPECT_EQ(std::u16string(), view()->inline_autocompletion());
  EXPECT_EQ(OmniboxPopupSelection::kNoMatch, model()->GetPopupSelection().line);

  model()->AcceptInlineAutocompletionAsUserText();
  EXPECT_EQ(u"he", model()->user_text());
}

// Verifies that `ClearPopupSelection()` keeps keyword mode.
TEST_F(OmniboxEditModelTest, ClearPopupSelectionKeepsKeywordMode) {
  model()->SetUserText(u"he");
  model()->OnPopupDataChanged(std::u16string(),
                              /*is_temporary_text=*/false, u"llo", u"keyword",
                              std::u16string(), KeywordState::kKeyword,
                              std::u16string(), {});
  ASSERT_TRUE(model()->is_keyword_selected());

  model()->ClearPopupSelection();
  EXPECT_TRUE(model()->is_keyword_selected());
  EXPECT_EQ(u"keyword", model()->keyword());
  EXPECT_EQ(std::u16string(), view()->inline_autocompletion());
}

TEST_F(OmniboxEditModelTest, RespectUnelisionInZeroSuggest) {
  location_bar_model()->set_url(GURL("https://www.example.com/"));
  location_bar_model()->set_url_for_display(u"example.com");

  EXPECT_TRUE(model()->ResetDisplayTexts());
  model()->Revert();

  // Set up view with unelided text.
  EXPECT_EQ(u"example.com", view()->GetText());
  EXPECT_TRUE(model()->Unelide());
  EXPECT_EQ(u"https://www.example.com/", view()->GetText());
  EXPECT_FALSE(model()->user_input_in_progress());
  EXPECT_TRUE(view()->IsSelectAll());

  // Test that we don't clobber the unelided text with inline autocomplete text.
  EXPECT_EQ(std::u16string(), view()->inline_autocompletion());
  model()->StartZeroSuggestRequest();
  model()->OnPopupDataChanged(std::u16string(), /*is_temporary_text=*/false,
                              std::u16string(), std::u16string(),
                              std::u16string(), KeywordState::kNone,
                              std::u16string(), {});
  EXPECT_EQ(u"https://www.example.com/", view()->GetText());
  EXPECT_FALSE(model()->user_input_in_progress());
  EXPECT_TRUE(view()->IsSelectAll());
}

TEST_F(OmniboxEditModelTest, RevertZeroSuggestTemporaryText) {
  location_bar_model()->set_url(GURL("https://www.example.com/"));
  location_bar_model()->set_url_for_display(u"https://www.example.com/");

  EXPECT_TRUE(model()->ResetDisplayTexts());
  model()->Revert();

  // Simulate getting ZeroSuggestions and arrowing to a different match.
  view()->SelectAll(true);
  model()->StartZeroSuggestRequest();
  model()->OnPopupDataChanged(u"fake_temporary_text",
                              /*is_temporary_text=*/true, std::u16string(),
                              std::u16string(), std::u16string(),
                              KeywordState::kNone, std::u16string(), {});

  // Test that reverting brings back the original input text.
  EXPECT_TRUE(model()->OnEscapeKeyPressed());
  EXPECT_EQ(u"https://www.example.com/", view()->GetText());
  EXPECT_FALSE(model()->user_input_in_progress());
  EXPECT_TRUE(view()->IsSelectAll());
  // Starting ZeroSuggest from a focused omnibox should set focus type to
  // `INTERACTION_FOCUS`.
  EXPECT_EQ(metrics::OmniboxFocusType::INTERACTION_FOCUS,
            controller()->autocomplete_controller()->input().focus_type());
}

TEST_F(OmniboxEditModelTest, RevertUneditedText) {
  location_bar_model()->set_url(GURL("https://www.example.com/"));
  location_bar_model()->set_url_for_display(u"example.com");
  EXPECT_TRUE(model()->ResetDisplayTexts());
  model()->Revert();

  // Unelided permanent text without user input reverts back to display text.
  model()->Unelide();
  EXPECT_EQ(u"https://www.example.com/", view()->GetText());
  model()->RevertUneditedText();
  EXPECT_EQ(u"example.com", view()->GetText());
  EXPECT_FALSE(model()->user_input_in_progress());

  // Temporary text without user input (e.g. previewing a zero-prefix
  // suggestion) reverts back to permanent display text even when user_text()
  // matches GetPermanentDisplayText().
  location_bar_model()->set_url(GURL("chrome://newtab/"));
  location_bar_model()->set_url_for_display(u"");
  EXPECT_TRUE(model()->ResetDisplayTexts());
  model()->Revert();
  model()->OnPopupDataChanged(u"temporary zps text",
                              /*is_temporary_text=*/true, std::u16string(),
                              std::u16string(), std::u16string(),
                              KeywordState::kNone, std::u16string(), {});
  EXPECT_TRUE(model()->has_temporary_text());
  EXPECT_EQ(u"temporary zps text", view()->GetText());
  model()->RevertUneditedText();
  EXPECT_FALSE(model()->has_temporary_text());
  EXPECT_EQ(u"", view()->GetText());

  location_bar_model()->set_url(GURL("https://www.example.com/"));
  location_bar_model()->set_url_for_display(u"example.com");
  EXPECT_TRUE(model()->ResetDisplayTexts());
  model()->Revert();

  // User text matching the permanent display text or full URL reverts.
  model()->SetUserText(u"example.com");
  EXPECT_TRUE(model()->user_input_in_progress());
  model()->RevertUneditedText();
  EXPECT_FALSE(model()->user_input_in_progress());

  model()->SetUserText(u"https://www.example.com/");
  EXPECT_TRUE(model()->user_input_in_progress());
  model()->RevertUneditedText();
  EXPECT_FALSE(model()->user_input_in_progress());

  // Edited drafts and keyword mode stay untouched.
  model()->SetUserText(u"draft");
  model()->RevertUneditedText();
  EXPECT_TRUE(model()->user_input_in_progress());
  EXPECT_EQ(u"draft", model()->user_text());

  model()->SetUserText(u"");
  model()->EnterKeywordModeForDefaultSearchProvider(
      OmniboxEventProto::KEYBOARD_SHORTCUT);
  ASSERT_TRUE(model()->is_keyword_selected());
  model()->RevertUneditedText();
  EXPECT_TRUE(model()->is_keyword_selected());
}

TEST_F(OmniboxEditModelTest, FullWebUISuppressesZeroSuggestRequest) {
  view()->set_is_full_webui_omnibox(true);
  location_bar_model()->set_url(GURL("https://www.example.com/"));
  location_bar_model()->set_url_for_display(u"https://www.example.com/");
  EXPECT_TRUE(model()->ResetDisplayTexts());
  model()->Revert();

  model()->StartZeroSuggestRequest();
  // In Full WebUI mode, native `StartZeroSuggestRequest` early-returns
  // so WebUI can exclusively manage autocomplete queries. When
  // `StartZeroSuggestRequest()` early-returns, `controller_->StartAutocomplete(
  // input_)` is never called, so
  // `autocomplete_controller()->input().focus_type()` remains
  // `INTERACTION_DEFAULT`.
  EXPECT_EQ(metrics::OmniboxFocusType::INTERACTION_DEFAULT,
            controller()->autocomplete_controller()->input().focus_type());
}

// This verifies the fix for a bug where calling OpenMatch() with a valid
// alternate nav URL would fail a DCHECK if the input began with "http://".
// The failure was due to erroneously trying to strip the scheme from the
// resulting fill_into_edit.  Alternate nav matches are never shown, so there's
// no need to ever try and strip this scheme.
TEST_F(OmniboxEditModelTest, AlternateNavHasHTTP) {
  AutocompleteMatch match(
      controller()->autocomplete_controller()->search_provider(), 0, false,
      omnibox::AutocompleteMatchType::kSearchWhatYouTyped);
  // |match.destination_url| has to be set to ensure that OnAutocompleteAccept
  // is called and |alternate_nav_match| is populated.
  match.destination_url = GURL("https://foo/");
  const GURL alternate_nav_url("http://abcd/");

  AutocompleteMatch alternate_nav_match;
  EXPECT_CALL(*client(), OnAutocompleteAccept(_, _, _, _, _, _, _, _, _, _, _))
      .WillOnce(SaveArg<10>(&alternate_nav_match));

  model()->OnSetFocus(false);  // Avoids DCHECK in OpenMatch().
  model()->SetUserText(u"http://abcd");
  model()->OpenMatchForTesting(match,
                               ui::mojom::WindowOpenDisposition::kCurrentTab,
                               alternate_nav_url, std::u16string(), 0);
  EXPECT_TRUE(
      AutocompleteInput::HasHTTPScheme(alternate_nav_match.fill_into_edit));

  EXPECT_CALL(*client(), OnAutocompleteAccept(_, _, _, _, _, _, _, _, _, _, _))
      .WillOnce(SaveArg<10>(&alternate_nav_match));

  model()->SetUserText(u"abcd");
  model()->OpenMatchForTesting(match,
                               ui::mojom::WindowOpenDisposition::kCurrentTab,
                               alternate_nav_url, std::u16string(), 0);
  EXPECT_TRUE(
      AutocompleteInput::HasHTTPScheme(alternate_nav_match.fill_into_edit));
}

TEST_F(OmniboxEditModelTest, CurrentMatch) {
  // Test the HTTP case.
  {
    location_bar_model()->set_url(GURL("http://www.example.com/"));
    location_bar_model()->set_url_for_display(u"example.com");
    model()->ResetDisplayTexts();
    model()->Revert();

    EXPECT_EQ(u"example.com", view()->GetText());

    AutocompleteMatch match = model()->CurrentMatch();
    EXPECT_EQ(omnibox::AutocompleteMatchType::kUrlWhatYouTyped, match.type);
    EXPECT_TRUE(model()->CurrentTextIsURL());
    EXPECT_EQ("http://www.example.com/", match.destination_url.spec());
  }

  // Test that generating a match from an elided HTTPS URL doesn't drop the
  // secure scheme.
  {
    location_bar_model()->set_url(GURL("https://www.google.com/"));
    location_bar_model()->set_url_for_display(u"google.com");
    model()->ResetDisplayTexts();
    model()->Revert();

    EXPECT_EQ(u"google.com", view()->GetText());

    AutocompleteMatch match = model()->CurrentMatch();
    EXPECT_EQ(omnibox::AutocompleteMatchType::kUrlWhatYouTyped, match.type);
    EXPECT_TRUE(model()->CurrentTextIsURL());

    // Additionally verify we aren't accidentally dropping the HTTPS scheme.
    EXPECT_EQ("https://www.google.com/", match.destination_url.spec());
  }
}

// Classifying empty text never yields a match, so the `AutocompleteClassifier`
// should not be requested for it. This keeps the classifier from being created
// while the browser window is being created.
TEST_F(OmniboxEditModelTest, CurrentMatchForEmptyTextSkipsClassifier) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kLazyKeyedServiceInstantiation);

  location_bar_model()->set_url(GURL());
  location_bar_model()->set_url_for_display(std::u16string());
  model()->ResetDisplayTexts();
  model()->Revert();
  ASSERT_EQ(std::u16string(), view()->GetText());

  const int classifier_count = client()->get_autocomplete_classifier_count();
  GURL alternate_nav_url("https://example.com/");
  AutocompleteMatch match =
      model()->CurrentMatchAndAlternateNavUrl(&alternate_nav_url);
  EXPECT_FALSE(match.destination_url.is_valid());
  EXPECT_FALSE(alternate_nav_url.is_valid());
  EXPECT_EQ(classifier_count, client()->get_autocomplete_classifier_count());
}

TEST_F(OmniboxEditModelTest, CurrentMatchForEmptyTextUsesClassifierByDefault) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kLazyKeyedServiceInstantiation);

  location_bar_model()->set_url(GURL());
  location_bar_model()->set_url_for_display(std::u16string());
  model()->ResetDisplayTexts();
  model()->Revert();
  ASSERT_EQ(std::u16string(), view()->GetText());

  const int classifier_count = client()->get_autocomplete_classifier_count();
  AutocompleteMatch match = model()->CurrentMatch();
  EXPECT_FALSE(match.destination_url.is_valid());
  EXPECT_EQ(classifier_count + 1,
            client()->get_autocomplete_classifier_count());
}

TEST_F(OmniboxEditModelTest, DisplayText) {
  location_bar_model()->set_url(GURL("https://www.example.com/"));
  location_bar_model()->set_url_for_display(u"example.com");

  EXPECT_TRUE(model()->ResetDisplayTexts());
  model()->Revert();

  EXPECT_TRUE(model()->CurrentTextIsURL());

  // Verify we can unelide and show the full URL properly.
  EXPECT_EQ(u"example.com", model()->GetPermanentDisplayText());
  EXPECT_EQ(u"example.com", view()->GetText());
  EXPECT_TRUE(model()->Unelide());
  EXPECT_FALSE(model()->user_input_in_progress());
  EXPECT_TRUE(view()->IsSelectAll());

  EXPECT_EQ(u"https://www.example.com/", view()->GetText());
  EXPECT_TRUE(model()->CurrentTextIsURL());

  // We should still show the current page's icon until the URL is modified.
  EXPECT_TRUE(model()->ShouldShowCurrentPageIcon());
  view()->SetUserText(u"something else");
  EXPECT_FALSE(model()->ShouldShowCurrentPageIcon());
}

TEST_F(OmniboxEditModelTest, UnelideDoesNothingWhenUserActionInProgress) {
  // Preamble to set the omnibox to a state similar to if the user navigated to
  // https://www.example.com and the omnibox is showing the elided URL.
  location_bar_model()->set_url(GURL("https://www.example.com/"));
  location_bar_model()->set_url_for_display(u"example.com");
  EXPECT_TRUE(model()->ResetDisplayTexts());
  model()->Revert();
  EXPECT_EQ(model()->GetPermanentDisplayText(), u"example.com");
  EXPECT_EQ(view()->GetText(), u"example.com");

  // Set `has_temporary_text_` to true to simulate user match selection.
  model()->has_temporary_text_ = true;
  EXPECT_FALSE(model()->user_input_in_progress_);

  // Verify `Unelide()` does nothing.
  EXPECT_FALSE(model()->Unelide());
  EXPECT_EQ(view()->GetText(), u"example.com");

  // Set `user_input_in_progress_` to true to simulate user input.
  model()->has_temporary_text_ = false;
  model()->user_input_in_progress_ = true;

  // Verify `Unelide()` does nothing.
  EXPECT_FALSE(model()->Unelide());
  EXPECT_EQ(view()->GetText(), u"example.com");

  // Clear both states and verify `Unelide()` unelides.
  model()->user_input_in_progress_ = false;
  EXPECT_TRUE(model()->Unelide());
  EXPECT_EQ(view()->GetText(), u"https://www.example.com/");
}

TEST_F(OmniboxEditModelTest, UnelideDoesNothingWhenFullURLAlreadyShown) {
  location_bar_model()->set_url(GURL("https://www.example.com/"));
  location_bar_model()->set_url_for_display(u"https://www.example.com/");

  EXPECT_TRUE(model()->ResetDisplayTexts());
  model()->Revert();

  EXPECT_EQ(u"https://www.example.com/", model()->GetPermanentDisplayText());
  EXPECT_TRUE(model()->CurrentTextIsURL());

  // Verify `Unelide()` does nothing.
  EXPECT_FALSE(model()->Unelide());
  EXPECT_EQ(u"https://www.example.com/", view()->GetText());
  EXPECT_FALSE(model()->user_input_in_progress());
  EXPECT_FALSE(view()->IsSelectAll());
  EXPECT_TRUE(model()->CurrentTextIsURL());
  EXPECT_TRUE(model()->ShouldShowCurrentPageIcon());
}

TEST_F(OmniboxEditModelTest, RestoreInvisibleFocusOnlyForVisibleState) {
  // The Omnibox starts out focused. Save that state.
  model()->OnSetFocus(false);
  ASSERT_TRUE(model()->has_focus());
  scoped_refptr<OmniboxEditModel::State> state =
      model()->GetStateForTabSwitch();
  ASSERT_EQ(OMNIBOX_FOCUS_VISIBLE, state->focus_state);

  // Remove focus from the Omnibox and confirm it no longer has focus.
  model()->OnKillFocus();
  ASSERT_FALSE(model()->has_focus());

  // Restoring the old saved state should not clobber the model's focus state.
  model()->RestoreState(state);
  EXPECT_FALSE(model()->has_focus());
}

TEST_F(OmniboxEditModelTest, RestoreInvisibleFocusOnlyForInvisibleState) {
  // The Omnibox starts out invisibly focused. Save that state.
  model()->OnSetFocus(false);
  model()->SetCaretVisibility(false);
  ASSERT_TRUE(model()->has_focus());
  scoped_refptr<OmniboxEditModel::State> state =
      model()->GetStateForTabSwitch();
  ASSERT_EQ(OMNIBOX_FOCUS_INVISIBLE, state->focus_state);

  // Remove focus from the Omnibox and confirm it no longer has focus.
  model()->OnKillFocus();
  ASSERT_FALSE(model()->has_focus());

  // Restoring the old saved state should clobber the model's focus state.
  model()->RestoreState(state);
  EXPECT_TRUE(model()->has_focus());
}

// Regression test for crbug.com/592737697: observer notifications during
// `RestoreState()` (e.g. `OnInputInProgress(true)` from `SetUserText()`) may
// re-entrantly replace or destroy the caller's saved `State`.
TEST_F(OmniboxEditModelTest, RestoreStateDoesNotUafWhenObserverFreesState) {
  // Use strings long enough to avoid small-string optimization so freeing
  // `state` actually frees the backing heap buffers.
  const std::u16string kUserText =
      u"https://example.test/long_user_text_exceeding_sso_buffer";
  const std::u16string kKeyword = u"long_keyword_exceeding_sso_buffer";
  const std::u16string kPlaceholder = u"long_placeholder_exceeding_sso_buffer";

  auto state = base::MakeRefCounted<OmniboxEditModel::State>(
      /*user_input_in_progress=*/true, kUserText, kKeyword, kPlaceholder,
      KeywordState::kKeyword, OmniboxEventProto::TAB, OMNIBOX_FOCUS_VISIBLE,
      AutocompleteInput());

  bool observer_freed_state = false;
  EXPECT_CALL(*client(), OnInputInProgress(true)).WillOnce([&]() {
    state.reset();
    observer_freed_state = true;
  });

  model()->RestoreState(state);

  EXPECT_TRUE(observer_freed_state);
  EXPECT_TRUE(model()->user_input_in_progress());
  EXPECT_EQ(kUserText, model()->user_text());
  EXPECT_EQ(kUserText, view()->GetText());
  EXPECT_EQ(kKeyword, model()->keyword());
  EXPECT_EQ(kPlaceholder, model()->keyword_placeholder());
  EXPECT_EQ(KeywordState::kKeyword, model()->keyword_state());
}

// Verifies that `OmniboxView::SetUserText()` and
// `OmniboxEditModel::SetUserText()` remain safe if an observer notified by
// `SetInputInProgress(true)` frees the caller's `text` string.
TEST_F(OmniboxEditModelTest, SetUserTextDoesNotUafWhenObserverFreesText) {
  const std::u16string kExpectedText =
      u"https://example.test/long_user_text_exceeding_sso_buffer";
  auto text = std::make_unique<std::u16string>(kExpectedText);

  bool observer_freed_text = false;
  EXPECT_CALL(*client(), OnInputInProgress(true)).WillOnce([&]() {
    text.reset();
    observer_freed_text = true;
  });

  view()->SetUserText(*text, /*update_popup=*/false);

  EXPECT_TRUE(observer_freed_text);
  EXPECT_TRUE(model()->user_input_in_progress());
  EXPECT_EQ(kExpectedText, model()->user_text());
  EXPECT_EQ(kExpectedText, view()->GetText());
}

// Verifies that `OmniboxView::SetUserText()` does not overwrite the reverted
// permanent display text with an empty string if an observer notified during
// `SetUserText()` calls `RevertAll()`.
TEST_F(OmniboxEditModelTest,
       SetUserTextPreservesRevertedTextWhenObserverReverts) {
  const std::u16string kPermanentUrl = u"https://example.test/permanent";
  location_bar_model()->set_url(GURL(kPermanentUrl));
  location_bar_model()->set_url_for_display(kPermanentUrl);
  model()->ResetDisplayTexts();
  view()->RevertAll();
  ASSERT_EQ(kPermanentUrl, view()->GetText());

  bool observer_reverted = false;
  EXPECT_CALL(*client(), OnInputInProgress(false));
  EXPECT_CALL(*client(), OnInputInProgress(true)).WillOnce([&]() {
    view()->RevertAll();
    observer_reverted = true;
  });

  view()->SetUserText(u"user input", /*update_popup=*/false);

  EXPECT_TRUE(observer_reverted);
  EXPECT_FALSE(model()->user_input_in_progress());
  EXPECT_TRUE(model()->user_text().empty());
  EXPECT_EQ(kPermanentUrl, view()->GetText());
}

// Tests ConsumeCtrlKey() consumes ctrl key when down, but does not affect ctrl
// state otherwise.
TEST_F(OmniboxEditModelTest, ConsumeCtrlKey) {
  model()->control_key_state_ = TestOmniboxEditModel::ControlKeyState::kUp;
  model()->ConsumeCtrlKey();
  EXPECT_EQ(model()->control_key_state_,
            TestOmniboxEditModel::ControlKeyState::kUp);
  model()->control_key_state_ = TestOmniboxEditModel::ControlKeyState::kDown;
  model()->ConsumeCtrlKey();
  EXPECT_EQ(model()->control_key_state_,
            TestOmniboxEditModel::ControlKeyState::kDownAndConsumed);
  model()->ConsumeCtrlKey();
  EXPECT_EQ(model()->control_key_state_,
            TestOmniboxEditModel::ControlKeyState::kDownAndConsumed);
}

// Tests ctrl_key_state_ is set consumed if the ctrl key is down on focus.
TEST_F(OmniboxEditModelTest, ConsumeCtrlKeyOnRequestFocus) {
  model()->control_key_state_ = TestOmniboxEditModel::ControlKeyState::kDown;
  model()->OnSetFocus(false);
  EXPECT_EQ(model()->control_key_state_,
            TestOmniboxEditModel::ControlKeyState::kUp);
  model()->OnSetFocus(true);
  EXPECT_EQ(model()->control_key_state_,
            TestOmniboxEditModel::ControlKeyState::kDownAndConsumed);
}

// Tests the ctrl key is consumed on a ctrl-action (e.g. ctrl-c to copy)
TEST_F(OmniboxEditModelTest, ConsumeCtrlKeyOnCtrlAction) {
  model()->control_key_state_ = TestOmniboxEditModel::ControlKeyState::kDown;
  OmniboxView::StateChanges state_changes{nullptr, nullptr, {},   false,
                                          false,   false,   false};
  model()->OnAfterPossibleChange(state_changes, false);
  EXPECT_EQ(model()->control_key_state_,
            TestOmniboxEditModel::ControlKeyState::kDownAndConsumed);
}

TEST_F(OmniboxEditModelTest, KeywordModePreservesInlineAutocompleteText) {
  // Set the edit model into an inline autocompletion state.
  view()->SetUserText(u"user");
  view()->OnInlineAutocompleteTextMaybeChanged(u"user", u" text");

  // Entering keyword search mode should preserve the full display text as the
  // user text, and select all.
  model()->EnterKeywordModeForDefaultSearchProvider(
      OmniboxEventProto::KEYBOARD_SHORTCUT);
  EXPECT_EQ(u"user text", model()->user_text());
  EXPECT_EQ(u"user text", view()->GetText());
  EXPECT_TRUE(view()->IsSelectAll());

  // Deleting the user text (exiting keyword) mode should clear everything.
  view()->SetUserText(std::u16string());
  {
    EXPECT_TRUE(view()->GetText().empty());
    EXPECT_TRUE(model()->user_text().empty());
    gfx::Range selection = view()->GetSelectionBounds();
    EXPECT_EQ(0U, selection.start());
    EXPECT_EQ(0U, selection.end());
  }
}

TEST_F(OmniboxEditModelTest, KeywordModePreservesTemporaryText) {
  // Set the edit model into a temporary text state.
  view()->SetUserText(u"user text");
  GURL destination_url("http://example.com");

  // OnPopupDataChanged() is called when the user focuses a suggestion.
  model()->OnPopupDataChanged(u"match text",
                              /*is_temporary_text=*/true, std::u16string(),
                              std::u16string(), std::u16string(),
                              KeywordState::kNone, std::u16string(), {});

  // Entering keyword search mode should preserve temporary text as the user
  // text, and select all.
  model()->EnterKeywordModeForDefaultSearchProvider(
      OmniboxEventProto::KEYBOARD_SHORTCUT);
  EXPECT_EQ(u"match text", model()->user_text());
  EXPECT_EQ(u"match text", view()->GetText());
  EXPECT_TRUE(view()->IsSelectAll());
}

TEST_F(OmniboxEditModelTest, CtrlEnterNavigatesToDesiredTLD) {
  // Set the edit model into an inline autocomplete state.
  view()->SetUserText(u"foo");
  model()->StartAutocomplete(false);
  view()->OnInlineAutocompleteTextMaybeChanged(u"foo", u"bar");

  model()->OnControlKeyChanged(true);
  model()->OpenCurrentSelection();
  scoped_refptr<OmniboxEditModel::State> state =
      model()->GetStateForTabSwitch();
  EXPECT_EQ(GURL("http://www.foo.com/"),
            state->autocomplete_input.canonicalized_url());
}

TEST_F(OmniboxEditModelTest, CtrlEnterNavigatesToDesiredTLDTemporaryText) {
  // But if it's the temporary text, the View text should be used.
  view()->SetUserText(u"foo");
  model()->StartAutocomplete(false);
  model()->OnPopupDataChanged(u"foobar",
                              /*is_temporary_text=*/true, std::u16string(),
                              std::u16string(), std::u16string(),
                              KeywordState::kNone, std::u16string(), {});

  model()->OnControlKeyChanged(true);
  model()->OpenCurrentSelection();
  scoped_refptr<OmniboxEditModel::State> state =
      model()->GetStateForTabSwitch();
  EXPECT_EQ(GURL("http://www.foobar.com/"),
            state->autocomplete_input.canonicalized_url());
}

// Verifies that Ctrl+Enter on a selected match strips a javascript: scheme
// from its text if the scheme isn't the match's URL, e.g. of a search
// suggestion, so that the text can't run as a URL in the current page.
TEST_F(OmniboxEditModelTest,
       CtrlEnterStripsJavascriptSchemeOfNonUrlTemporaryText) {
  view()->SetUserText(u"jav");
  model()->StartAutocomplete(false);
  AutocompleteMatch match;
  match.type = omnibox::AutocompleteMatchType::kSearchSuggest;
  match.destination_url = GURL("https://example.com/search?q=javascript");
  match.fill_into_edit = u"javascript:foo";
  model()->OnPopupDataChanged(match.fill_into_edit, /*is_temporary_text=*/true,
                              std::u16string(), std::u16string(),
                              std::u16string(), KeywordState::kNone,
                              std::u16string(), match);

  model()->OnControlKeyChanged(true);
  model()->OpenCurrentSelection();
  scoped_refptr<OmniboxEditModel::State> state =
      model()->GetStateForTabSwitch();
  EXPECT_EQ(GURL("http://www.foo.com/"),
            state->autocomplete_input.canonicalized_url());
}

// Verifies that Ctrl+Enter on a selected match whose URL is its javascript:
// text, e.g. a bookmarklet, keeps the scheme.
TEST_F(OmniboxEditModelTest, CtrlEnterKeepsJavascriptUrlOfTemporaryText) {
  view()->SetUserText(u"bookmarklet");
  model()->StartAutocomplete(false);
  AutocompleteMatch match;
  match.destination_url = GURL("javascript:foo");
  match.fill_into_edit = u"javascript:foo";
  model()->OnPopupDataChanged(match.fill_into_edit, /*is_temporary_text=*/true,
                              std::u16string(), std::u16string(),
                              std::u16string(), KeywordState::kNone,
                              std::u16string(), match);

  model()->OnControlKeyChanged(true);
  model()->OpenCurrentSelection();
  scoped_refptr<OmniboxEditModel::State> state =
      model()->GetStateForTabSwitch();
  EXPECT_EQ(GURL("javascript:foo"),
            state->autocomplete_input.canonicalized_url());
}

TEST_F(OmniboxEditModelTest,
       CtrlEnterNavigatesToDesiredTLDSteadyStateElisions) {
  location_bar_model()->set_url(GURL("https://www.example.com/"));
  location_bar_model()->set_url_for_display(u"example.com");

  EXPECT_TRUE(model()->ResetDisplayTexts());
  model()->Revert();

  model()->OnControlKeyChanged(true);
  model()->OpenCurrentSelection();
  scoped_refptr<OmniboxEditModel::State> state =
      model()->GetStateForTabSwitch();
  EXPECT_EQ(GURL("https://www.example.com/"),
            state->autocomplete_input.canonicalized_url());
}

TEST_F(OmniboxEditModelTest, CtrlEnterSelectionNavigatesToDesiredTLDNoMatch) {
  view()->SetUserText(u"google");
  model()->StartAutocomplete(false);

  TestOmniboxClient* client =
      static_cast<TestOmniboxClient*>(controller_->client());
  EXPECT_CALL(*client, OnAutocompleteAccept(
                           GURL("http://www.google.com/"), _,
                           ui::mojom::WindowOpenDisposition::kCurrentTab, _, _,
                           _, _, _, _, _, _))
      .Times(1);

  // When selection state is kCtrlEnter and line is kNoMatch (e.g. popup closed
  // after typing and pressing Ctrl+Enter in WebUI), verify navigation to .com.
  model()->OpenSelection(
      OmniboxPopupSelection(OmniboxPopupSelection::kNoMatch,
                            OmniboxPopupSelection::LineState::kCtrlEnter));
}

TEST_F(OmniboxEditModelTest, SpaceInMiddleWithoutKeywordSelectionDoesNotCrash) {
  // Populate the TemplateURLService with a keyword search engine.
  TemplateURLData data;
  data.SetShortName(u"bing");
  data.SetKeyword(u"bing.com");
  data.SetURL("https://bing.com?q={searchTerms}");
  data.is_active = TemplateURLData::ActiveStatus::kTrue;
  TemplateURL* turl = controller()->client()->GetTemplateURLService()->Add(
      std::make_unique<TemplateURL>(data));
  ASSERT_TRUE(turl);

  // Inserting a space after '/' in "bing.com/something" should not be accepted
  // as a keyword because "bing.com/" is a URL path component, not the keyword
  // "bing.com".
  EXPECT_FALSE(model()->ShouldAcceptKeywordAfterInsertingSpaceInMiddle(
      u"bing.com/something", u"bing.com/ something", 10));
  // In contrast, inserting a space after the exact keyword "bing.com" should be
  // accepted.
  EXPECT_TRUE(model()->ShouldAcceptKeywordAfterInsertingSpaceInMiddle(
      u"bing.comsomething", u"bing.com something", 9));

  // Inserting a space after '/' in "bing.com/something" creates "bing.com/
  // something".
  std::u16string old_text = u"bing.com/something";
  std::u16string new_text = u"bing.com/ something";
  OmniboxView::StateChanges state_changes{&old_text,
                                          &new_text,
                                          gfx::Range(10, 10),
                                          /*selection_differs=*/true,
                                          /*text_differs=*/true,
                                          /*keyword_differs=*/false,
                                          /*just_deleted_text=*/false};

  model()->OnAfterPossibleChange(state_changes,
                                 /*allow_keyword_ui_change=*/true);
  EXPECT_FALSE(model()->is_keyword_selected());

  // Backspacing the space should also not crash.
  OmniboxView::StateChanges backspace_changes{&new_text,
                                              &old_text,
                                              gfx::Range(9, 9),
                                              /*selection_differs=*/true,
                                              /*text_differs=*/true,
                                              /*keyword_differs=*/false,
                                              /*just_deleted_text=*/true};

  model()->OnAfterPossibleChange(backspace_changes,
                                 /*allow_keyword_ui_change=*/true);
  EXPECT_FALSE(model()->is_keyword_selected());
}

TEST_F(OmniboxEditModelTest, StartAutocompleteWithoutViewDoesNotCrash) {
  // Disconnect the view to simulate headless / WebUI searchbox usage.
  controller_->SetView(nullptr);
  ASSERT_EQ(model()->view(), nullptr);

  model()->SetUserText(u"search query");
  EXPECT_NO_FATAL_FAILURE(
      model()->StartAutocomplete(/*prevent_inline_autocomplete=*/false));
  EXPECT_EQ(model()->GetInputForTesting().text(), u"search query");
  EXPECT_EQ(model()->GetInputForTesting().cursor_position(), 12u);

  // Also test in keyword mode without a view.
  TemplateURLData data;
  data.SetShortName(u"custom");
  data.SetKeyword(u"@custom");
  data.SetURL("https://custom.com?q={searchTerms}");
  TemplateURL* turl = controller()->client()->GetTemplateURLService()->Add(
      std::make_unique<TemplateURL>(data));
  ASSERT_TRUE(turl);

  model()->SetUserText(u"hello");
  model()->SetKeywordInfo(KeywordState::kKeyword, u"@custom", u"",
                          OmniboxEventProto::TAB);
  EXPECT_NO_FATAL_FAILURE(
      model()->StartAutocomplete(/*prevent_inline_autocomplete=*/true));
  EXPECT_EQ(model()->GetInputForTesting().text(), u"@custom hello");
  EXPECT_EQ(model()->GetInputForTesting().cursor_position(), 13u);
}

///////////////////////////////////////////////////////////////////////////////
// Popup-related tests

class OmniboxEditModelPopupTest : public ::testing::Test {
 public:
  class TestObserver : public OmniboxEditModel::Observer {
   public:
    MOCK_METHOD(void,
                OnSelectionChanged,
                (OmniboxPopupSelection, OmniboxPopupSelection),
                (override));
    MOCK_METHOD(void, OnMatchIconUpdated, (size_t), (override));
    MOCK_METHOD(void, OnContentsChanged, (), (override));
    MOCK_METHOD(void, OnCharTyped, (base::TimeTicks), (override));
  };

  OmniboxEditModelPopupTest() {
#if BUILDFLAG(ENABLE_EXTENSIONS)
    // `kExperimentalOmniboxLabs` feature flag has to be enabled
    // before the test client initialization for the `UnscopedExtensionProvider`
    // to be initialized. The provider is needed for
    // `GetIconForExtensionWithImageURL` test.
    feature_list_.InitAndEnableFeature(
        extensions_features::kExperimentalOmniboxLabs);
#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

    // Create the controller and the view and wire them together.
    auto client = std::make_unique<TestOmniboxClient>();
    auto* client_ptr = client.get();
    controller_ = std::make_unique<OmniboxController>(std::move(client));
    controller_->SetEditModelForTesting(std::make_unique<TestOmniboxEditModel>(
        controller_.get(), pref_service()));
    view_ = std::make_unique<TestOmniboxView>(controller_.get());

    EXPECT_CALL(*client_ptr, GetPrefs()).WillRepeatedly(Return(pref_service()));

    model()->set_popup_view(&popup_view_);
    controller_->popup_state_manager()->SetPopupState(
        OmniboxPopupState::kClassic);
  }

  void SetUp() override {
    omnibox::RegisterProfilePrefs(
        static_cast<sync_preferences::TestingPrefServiceSyncable*>(
            pref_service())
            ->registry());
    omnibox::RegisterProfilePrefs(
        static_cast<sync_preferences::TestingPrefServiceSyncable*>(
            classifier_pref_service())
            ->registry());
  }

  PrefService* pref_service() {
    return controller()
        ->autocomplete_controller()
        ->autocomplete_provider_client()
        ->GetPrefs();
  }
  PrefService* classifier_pref_service() {
    return client()
        ->autocomplete_classifier()
        ->autocomplete_controller()
        ->autocomplete_provider_client()
        ->GetPrefs();
  }
  OmniboxTriggeredFeatureService* triggered_feature_service() {
    return &triggered_feature_service_;
  }
  TestOmniboxEditModel* model() {
    return static_cast<TestOmniboxEditModel*>(controller_->edit_model());
  }
  OmniboxController* controller() { return controller_.get(); }
  TestOmniboxClient* client() {
    return static_cast<TestOmniboxClient*>(controller()->client());
  }
  AutocompleteInput& AutocompleteControllerInput() {
    return controller()->autocomplete_controller()->input_;
  }
  AutocompleteResult& AutocompleteControllerPublishedResult() {
    return controller()->autocomplete_controller()->published_result_;
  }

 protected:
  base::test::ScopedFeatureList feature_list_;
  base::test::TaskEnvironment task_environment_;
  std::unique_ptr<OmniboxController> controller_;
  std::unique_ptr<TestOmniboxView> view_;
  TestOmniboxPopupView popup_view_;
  OmniboxTriggeredFeatureService triggered_feature_service_;
};

TEST_F(OmniboxEditModelPopupTest, RichSuggestionImageNotifiesObservers) {
  class RichImageObserver : public TestObserver {
   public:
    MOCK_METHOD(void, OnMatchRichImageUpdated, (size_t), (override));
  };

  TestObserver legacy_observer;
  RichImageObserver rich_image_observer;
  model()->AddObserver(&legacy_observer);
  model()->AddObserver(&rich_image_observer);

  SkBitmap bitmap;
  bitmap.allocN32Pixels(16, 16);
  bitmap.eraseColor(SK_ColorRED);

  EXPECT_CALL(legacy_observer, OnContentsChanged()).Times(1);
  EXPECT_CALL(rich_image_observer, OnContentsChanged()).Times(0);
  EXPECT_CALL(rich_image_observer, OnMatchRichImageUpdated(1))
      .WillOnce([&](size_t index) {
        const SkBitmap* cached_bitmap =
            model()->GetPopupRichSuggestionBitmap(index);
        ASSERT_TRUE(cached_bitmap);
        EXPECT_EQ(SK_ColorRED, cached_bitmap->getColor(0, 0));
      });
  model()->SetPopupRichSuggestionBitmap(1, bitmap);

  model()->RemoveObserver(&rich_image_observer);
  model()->RemoveObserver(&legacy_observer);
}

// This verifies that the new treatment of the user's selected match in
// |SetSelectedLine()| with removed
// |AutocompleteResult::Selection::empty()| is correct in the face of various
// replacement versions of |empty()|.
TEST_F(OmniboxEditModelPopupTest, SetSelectedLine) {
  ACMatches matches;
  for (size_t i = 0; i < 2; ++i) {
    AutocompleteMatch match(nullptr, 1000, false,
                            omnibox::AutocompleteMatchType::kUrlWhatYouTyped);
    match.keyword = u"match";
    match.allowed_to_be_default_match = true;
    matches.push_back(match);
  }
  auto* result = &AutocompleteControllerPublishedResult();
  AutocompleteInput input(u"match", metrics::OmniboxEventProto::NTP,
                          TestSchemeClassifier());
  result->AppendMatches(matches);
  result->SortAndCull(input, /*template_url_service=*/nullptr,
                      triggered_feature_service(), /*is_lens_active=*/false,
                      /*can_show_contextual_suggestions=*/false,
                      /*mia_enabled=*/false, /*is_incognito=*/false);
  model()->OnPopupResultChanged();
  EXPECT_TRUE(model()->IsPopupSelectionOnInitialLine());
  model()->SetPopupSelection(Selection(0), true, false);
  EXPECT_TRUE(model()->IsPopupSelectionOnInitialLine());
  model()->SetPopupSelection(Selection(0), false, false);
  EXPECT_TRUE(model()->IsPopupSelectionOnInitialLine());
}

TEST_F(OmniboxEditModelPopupTest,
       GetPopupAccessibilityLabelForCurrentSelection_KeywordMode) {
  // Populate the TemplateURLService with starter pack entries.
  std::vector<std::unique_ptr<TemplateURLData>> turls =
      template_url_starter_pack_data::GetStarterPackEngines();
  for (auto& starter_turl : turls) {
    controller()->client()->GetTemplateURLService()->Add(
        std::make_unique<TemplateURL>(std::move(*starter_turl)));
  }

  // Populate the TemplateURLService with site search entries.
  TemplateURLData featured_data;
  featured_data.SetShortName(u"SiteSearch");
  featured_data.SetKeyword(u"@sitesearch");
  featured_data.SetURL("https://sitesearch.com");
  TemplateURL* turl = controller()->client()->GetTemplateURLService()->Add(
      std::make_unique<TemplateURL>(featured_data));
  ASSERT_TRUE(turl);

  TemplateURLData nonfeatured_data;
  nonfeatured_data.SetShortName(u"SiteSearch");
  nonfeatured_data.SetKeyword(u"sitesearch");
  nonfeatured_data.SetURL("https://sitesearch.com");
  TemplateURL* nonfeatured_turl =
      controller()->client()->GetTemplateURLService()->Add(
          std::make_unique<TemplateURL>(nonfeatured_data));
  ASSERT_TRUE(nonfeatured_turl);

  // Create matches
  AutocompleteMatch gemini_match(nullptr, 0, false,
                                 omnibox::AutocompleteMatchType::kStarterPack);
  gemini_match.keyword = u"@gemini";
  gemini_match.associated_keyword = u"@gemini";

  AutocompleteMatch sitesearch_featured_match(
      nullptr, 0, false,
      omnibox::AutocompleteMatchType::kFeaturedEnterpriseSearch);
  sitesearch_featured_match.keyword = u"@sitesearch";
  sitesearch_featured_match.associated_keyword = u"@sitesearch";

  AutocompleteMatch sitesearch_nonfeatured_match(
      nullptr, 0, false, omnibox::AutocompleteMatchType::kSearchWhatYouTyped);
  sitesearch_nonfeatured_match.keyword = u"google.com";
  sitesearch_nonfeatured_match.associated_keyword = u"sitesearch";

  // Create a result with matches.
  ACMatches matches;
  matches.push_back(gemini_match);
  matches.push_back(sitesearch_featured_match);
  matches.push_back(sitesearch_nonfeatured_match);
  AutocompleteResult* result = &AutocompleteControllerPublishedResult();
  result->AppendMatches(matches);

  // Test cases.
  struct {
    int line;
    std::u16string input_text;
    std::u16string expected_label;
  } test_cases[] = {
      {0, u"@gemini", u"@gemini, Ask Gemini"},
      {1, u"@sitesearch", u"@sitesearch, Search SiteSearch"},
      {2, u"sitesearch", u"Search SiteSearch"},
  };

  int label_prefix_length = 0;
  for (const auto& test_case : test_cases) {
    model()->SetPopupSelection(OmniboxPopupSelection(
        test_case.line, OmniboxPopupSelection::LineState::kKeywordMode));
    std::u16string label =
        model()->GetPopupAccessibilityLabelForCurrentSelection(
            test_case.input_text, true, &label_prefix_length);
    EXPECT_EQ(test_case.expected_label, label);
  }
}

TEST_F(OmniboxEditModelPopupTest,
       GetPopupAccessibilityLabelForCurrentSelection_NullResultMessage) {
  ACMatches matches;
  AutocompleteMatch match(nullptr, 1000, false,
                          omnibox::AutocompleteMatchType::kNullResultMessage);
  match.contents = u"Disclaimer Text";
  matches.push_back(match);

  auto* result = &AutocompleteControllerPublishedResult();
  result->AppendMatches(matches);

  model()->SetPopupSelection(OmniboxPopupSelection(0));

  int label_prefix_length = 0;
  std::u16string label = model()->GetPopupAccessibilityLabelForCurrentSelection(
      u"user input", true, &label_prefix_length);

  // The label should contain the match contents "Disclaimer Text"
  // rather than the user input "user input".
  EXPECT_NE(label.find(u"Disclaimer Text"), std::u16string::npos);
  EXPECT_EQ(label.find(u"user input"), std::u16string::npos);
}

TEST_F(OmniboxEditModelPopupTest, SetSelectedLineWithNoDefaultMatches) {
  // Creates a set of matches with NO matches allowed to be default.
  ACMatches matches;
  for (size_t i = 0; i < 2; ++i) {
    AutocompleteMatch match(nullptr, 1000, false,
                            omnibox::AutocompleteMatchType::kUrlWhatYouTyped);
    match.keyword = u"match";
    matches.push_back(match);
  }
  auto* result = &AutocompleteControllerPublishedResult();
  AutocompleteInput input(u"match", metrics::OmniboxEventProto::NTP,
                          TestSchemeClassifier());
  result->AppendMatches(matches);
  result->SortAndCull(input, /*template_url_service=*/nullptr,
                      triggered_feature_service(), /*is_lens_active=*/false,
                      /*can_show_contextual_suggestions=*/false,
                      /*mia_enabled=*/false, /*is_incognito=*/false);

  model()->OnPopupResultChanged();
  EXPECT_EQ(Selection::kNoMatch, model()->GetPopupSelection().line);
  EXPECT_TRUE(model()->IsPopupSelectionOnInitialLine());

  model()->SetPopupSelection(Selection(0), false, false);
  EXPECT_EQ(0U, model()->GetPopupSelection().line);
  EXPECT_FALSE(model()->IsPopupSelectionOnInitialLine());

  model()->SetPopupSelection(Selection(1), false, false);
  EXPECT_EQ(1U, model()->GetPopupSelection().line);
  EXPECT_FALSE(model()->IsPopupSelectionOnInitialLine());

  model()->ResetPopupToInitialState();
  EXPECT_EQ(Selection::kNoMatch, model()->GetPopupSelection().line);
  EXPECT_TRUE(model()->IsPopupSelectionOnInitialLine());
}

TEST_F(OmniboxEditModelPopupTest, PopupPositionChanging) {
  ACMatches matches;
  for (size_t i = 0; i < 3; ++i) {
    AutocompleteMatch match(nullptr, 1000, false,
                            omnibox::AutocompleteMatchType::kUrlWhatYouTyped);
    match.keyword = u"match";
    match.allowed_to_be_default_match = true;
    matches.push_back(match);
  }
  auto* result = &AutocompleteControllerPublishedResult();
  AutocompleteInput input(u"match", metrics::OmniboxEventProto::NTP,
                          TestSchemeClassifier());
  result->AppendMatches(matches);
  result->SortAndCull(input, /*template_url_service=*/nullptr,
                      triggered_feature_service(), /*is_lens_active=*/false,
                      /*can_show_contextual_suggestions=*/false,
                      /*mia_enabled=*/false, /*is_incognito=*/false);
  model()->OnPopupResultChanged();
  EXPECT_EQ(0u, model()->GetPopupSelection().line);
  // Test moving and wrapping down.
  for (size_t n : {1, 2, 0}) {
    model()->OnUpOrDownPressed(true, false);
    EXPECT_EQ(n, model()->GetPopupSelection().line);
  }
  // And down.
  for (size_t n : {2, 1, 0}) {
    model()->OnUpOrDownPressed(false, false);
    EXPECT_EQ(n, model()->GetPopupSelection().line);
  }
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(OmniboxEditModelPopupTest, PopupStepSelection) {
  ACMatches matches;
  for (size_t i = 0; i < 6; ++i) {
    AutocompleteMatch match(nullptr, 1000, false,
                            omnibox::AutocompleteMatchType::kUrlWhatYouTyped);
    match.keyword = u"match";
    match.allowed_to_be_default_match = true;
    matches.push_back(match);
  }
  // Make the thumbs up/down selection available on match index 1.
  matches[1].type = omnibox::AutocompleteMatchType::kHistoryEmbeddings;
  // Make match index 1 deletable to verify we can step to that.
  matches[1].deletable = true;
  // Make match index 2 only have an associated keyword to verify we can step
  // backwards into keyword search mode if keyword search button is enabled.
  matches[2].associated_keyword = u"keyword";
  // Make match index 3 have an associated keyword, tab match, and deletable to
  // verify keyword mode doesn't override tab match and remove suggestion
  // buttons (as it does with button row disabled)
  matches[3].associated_keyword = u"keyword";
  matches[3].has_tab_match = true;
  matches[3].deletable = true;
  // Make match index 4 have a suggestion_group_id to test header behavior.
  const auto kNewGroupId = omnibox::GROUP_PREVIOUS_SEARCH_RELATED;
  matches[4].suggestion_group_id = kNewGroupId;
  // Make match index 5 have a suggestion_group_id but no header text.
  matches[5].suggestion_group_id = omnibox::GROUP_HISTORY_CLUSTER;

  auto* result = &AutocompleteControllerPublishedResult();
  result->AppendMatches(matches);

  omnibox::GroupConfigMap suggestion_groups_map;
  suggestion_groups_map[kNewGroupId].set_header_text("header");
  suggestion_groups_map[omnibox::GROUP_HISTORY_CLUSTER].set_header_text("");

  // Do not set the original_group_id on purpose to test that default visibility
  // can be safely queried via OmniboxController::IsSuggestionGroupHidden().
  result->MergeSuggestionGroupsMap(suggestion_groups_map);

  AutocompleteInput input(u"match", metrics::OmniboxEventProto::NTP,
                          TestSchemeClassifier());
  result->SortAndCull(input, /*template_url_service=*/nullptr,
                      triggered_feature_service(), /*is_lens_active=*/false,
                      /*can_show_contextual_suggestions=*/false,
                      /*mia_enabled=*/false, /*is_incognito=*/false);
  model()->OnPopupResultChanged();
  EXPECT_EQ(0u, model()->GetPopupSelection().line);

  // Step by lines forward.
  for (size_t n : {1, 2, 3, 4, 5, 0}) {
    model()->OnUpOrDownPressed(true, false);
    EXPECT_EQ(n, model()->GetPopupSelection().line);
  }
  // Step by lines backward.
  for (size_t n : {5, 4, 3, 2, 1, 0}) {
    model()->OnUpOrDownPressed(false, false);
    EXPECT_EQ(n, model()->GetPopupSelection().line);
  }

  // Step by states forward.
  for (auto selection : {
           Selection(1, Selection::LineState::kNormal),
           Selection(1, Selection::LineState::kFocusedButtonThumbsUp),
           Selection(1, Selection::LineState::kFocusedButtonThumbsDown),
           Selection(1, Selection::LineState::kFocusedButtonRemoveSuggestion),
           Selection(2, Selection::LineState::kNormal),
           Selection(2, Selection::LineState::kKeywordMode),
           Selection(3, Selection::LineState::kNormal),
           Selection(3, Selection::LineState::kKeywordMode),
           Selection(3, Selection::LineState::kFocusedButtonRemoveSuggestion),
           Selection(4, Selection::LineState::kNormal),
           Selection(5, Selection::LineState::kNormal),
           Selection(0, Selection::LineState::kNormal),
       }) {
    model()->OnTabPressed(false);
    EXPECT_EQ(selection, model()->GetPopupSelection());
  }
  // Step by states backward. Unlike prior to suggestion button row, there is
  // no difference in behavior for KEYWORD mode moving forward or backward.
  for (auto selection : {
           Selection(5, Selection::LineState::kNormal),
           Selection(4, Selection::LineState::kNormal),
           Selection(3, Selection::LineState::kFocusedButtonRemoveSuggestion),
           Selection(3, Selection::LineState::kKeywordMode),
           Selection(3, Selection::LineState::kNormal),
           Selection(2, Selection::LineState::kKeywordMode),
           Selection(2, Selection::LineState::kNormal),
           Selection(1, Selection::LineState::kFocusedButtonRemoveSuggestion),
           Selection(1, Selection::LineState::kFocusedButtonThumbsDown),
           Selection(1, Selection::LineState::kFocusedButtonThumbsUp),
           Selection(1, Selection::LineState::kNormal),
           Selection(0, Selection::LineState::kNormal),
           Selection(5, Selection::LineState::kNormal),
           Selection(4, Selection::LineState::kNormal),
           Selection(3, Selection::LineState::kFocusedButtonRemoveSuggestion),
       }) {
    model()->OnTabPressed(true);
    EXPECT_EQ(selection, model()->GetPopupSelection());
  }

  // Try the `kAllLines` step behavior.
  model()->OnUpOrDownPressed(false, true);
  EXPECT_EQ(Selection(0, Selection::LineState::kNormal),
            model()->GetPopupSelection());
  model()->OnUpOrDownPressed(true, true);
  EXPECT_EQ(Selection(5, Selection::LineState::kNormal),
            model()->GetPopupSelection());
}

// Tests stepping (via Tab) into keyword mode when user text contains query
// text (e.g. "bing.com q"). Verifies that autocomplete is not rerun, popup
// matches are preserved, and stepping out (Shift+Tab / Tab) restores text.
TEST_F(OmniboxEditModelPopupTest, PopupStepSelectionWithKeywordAndQuery) {
  TemplateURLData data;
  data.SetShortName(u"bing");
  data.SetKeyword(u"bing.com");
  data.SetURL("https://bing.com?q={searchTerms}");
  data.is_active = TemplateURLData::ActiveStatus::kTrue;
  TemplateURL* turl = controller()->client()->GetTemplateURLService()->Add(
      std::make_unique<TemplateURL>(data));
  ASSERT_TRUE(turl);

  ACMatches matches;
  AutocompleteMatch match0(nullptr, 1000, false,
                           omnibox::AutocompleteMatchType::kSearchWhatYouTyped);
  match0.allowed_to_be_default_match = true;
  match0.fill_into_edit = u"bing.com q";
  match0.associated_keyword = u"bing.com";
  matches.push_back(match0);

  AutocompleteMatch match1(nullptr, 900, false,
                           omnibox::AutocompleteMatchType::kSearchSuggest);
  match1.fill_into_edit = u"bing.com query 2";
  matches.push_back(match1);

  auto* result = &AutocompleteControllerPublishedResult();
  result->AppendMatches(matches);
  AutocompleteInput input(u"bing.com q", metrics::OmniboxEventProto::NTP,
                          TestSchemeClassifier());
  AutocompleteControllerInput() = input;
  result->SortAndCull(input, /*template_url_service=*/nullptr,
                      triggered_feature_service(), /*is_lens_active=*/false,
                      /*can_show_contextual_suggestions=*/false,
                      /*mia_enabled=*/false, /*is_incognito=*/false);
  model()->OnPopupResultChanged();

  view_->SetUserText(u"bing.com q");
  model()->OnPopupDataChanged(std::u16string(), /*is_temporary_text=*/false,
                              std::u16string(), u"bing.com", std::u16string(),
                              KeywordState::kHint, std::u16string(), match0);
  EXPECT_EQ(Selection(0, Selection::LineState::kNormal),
            model()->GetPopupSelection());
  EXPECT_TRUE(model()->is_keyword_hint());
  EXPECT_EQ(u"bing.com q", view_->GetText());

  // Tab focuses the keyword chip and enters keyword mode without rerunning
  // autocomplete or replacing the popup matches.
  model()->OnTabPressed(false);
  EXPECT_EQ(Selection(0, Selection::LineState::kKeywordMode),
            model()->GetPopupSelection());
  EXPECT_TRUE(model()->is_keyword_selected());
  EXPECT_EQ(u"q", view_->GetText());
  EXPECT_EQ(u"q", model()->user_text());
  EXPECT_EQ(2u, result->size());

  // Shift+Tab exits keyword mode and restores the original input text.
  model()->OnTabPressed(true);
  EXPECT_EQ(Selection(0, Selection::LineState::kNormal),
            model()->GetPopupSelection());
  EXPECT_TRUE(model()->is_keyword_hint());
  EXPECT_FALSE(model()->is_keyword_selected());
  EXPECT_EQ(u"bing.com q", view_->GetText());
  EXPECT_EQ(u"bing.com q", model()->user_text());

  // Tab again enters keyword mode, and another Tab advances to the next match
  // and exits keyword mode.
  model()->OnTabPressed(false);
  EXPECT_EQ(Selection(0, Selection::LineState::kKeywordMode),
            model()->GetPopupSelection());
  EXPECT_TRUE(model()->is_keyword_selected());

  model()->OnTabPressed(false);
  EXPECT_EQ(Selection(1, Selection::LineState::kNormal),
            model()->GetPopupSelection());
  EXPECT_FALSE(model()->is_keyword_selected());
  EXPECT_EQ(u"bing.com query 2", view_->GetText());
}

// Tests stepping (via Tab) into keyword mode without query text (e.g. "bing").
// Verifies that stepping in enters keyword mode with empty text, and stepping
// out (Shift+Tab / Tab) restores text and user_text.
TEST_F(OmniboxEditModelPopupTest, PopupStepSelectionWithKeywordWithoutQuery) {
  TemplateURLData data;
  data.SetShortName(u"bing");
  data.SetKeyword(u"bing.com");
  data.SetURL("https://bing.com?q={searchTerms}");
  data.is_active = TemplateURLData::ActiveStatus::kTrue;
  TemplateURL* turl = controller()->client()->GetTemplateURLService()->Add(
      std::make_unique<TemplateURL>(data));
  ASSERT_TRUE(turl);

  ACMatches matches;
  AutocompleteMatch match0(nullptr, 1000, false,
                           omnibox::AutocompleteMatchType::kSearchWhatYouTyped);
  match0.allowed_to_be_default_match = true;
  match0.fill_into_edit = u"bing.com";
  match0.associated_keyword = u"bing.com";
  matches.push_back(match0);

  AutocompleteMatch match1(nullptr, 900, false,
                           omnibox::AutocompleteMatchType::kSearchSuggest);
  match1.fill_into_edit = u"bing.com query 2";
  matches.push_back(match1);

  auto* result = &AutocompleteControllerPublishedResult();
  result->AppendMatches(matches);
  AutocompleteInput input(u"bing", metrics::OmniboxEventProto::NTP,
                          TestSchemeClassifier());
  AutocompleteControllerInput() = input;
  result->SortAndCull(input, /*template_url_service=*/nullptr,
                      triggered_feature_service(), /*is_lens_active=*/false,
                      /*can_show_contextual_suggestions=*/false,
                      /*mia_enabled=*/false, /*is_incognito=*/false);
  model()->OnPopupResultChanged();

  view_->SetUserText(u"bing");
  model()->OnPopupDataChanged(std::u16string(), /*is_temporary_text=*/false,
                              std::u16string(), u"bing.com", std::u16string(),
                              KeywordState::kHint, std::u16string(), match0);
  EXPECT_EQ(Selection(0, Selection::LineState::kNormal),
            model()->GetPopupSelection());
  EXPECT_TRUE(model()->is_keyword_hint());
  EXPECT_EQ(u"bing", view_->GetText());

  // Tab focuses the keyword chip and enters keyword mode without query text.
  model()->OnTabPressed(false);
  EXPECT_EQ(Selection(0, Selection::LineState::kKeywordMode),
            model()->GetPopupSelection());
  EXPECT_TRUE(model()->is_keyword_selected());
  EXPECT_EQ(std::u16string(), view_->GetText());
  EXPECT_EQ(std::u16string(), model()->user_text());
  EXPECT_EQ(2u, result->size());

  // Shift+Tab exits keyword mode and restores the original input text.
  model()->OnTabPressed(true);
  EXPECT_EQ(Selection(0, Selection::LineState::kNormal),
            model()->GetPopupSelection());
  EXPECT_TRUE(model()->is_keyword_hint());
  EXPECT_FALSE(model()->is_keyword_selected());
  EXPECT_EQ(u"bing.com", view_->GetText());
  EXPECT_EQ(u"bing", model()->user_text());

  // Tab again enters keyword mode, and another Tab advances to the next match
  // and exits keyword mode.
  model()->OnTabPressed(false);
  EXPECT_EQ(Selection(0, Selection::LineState::kKeywordMode),
            model()->GetPopupSelection());
  EXPECT_TRUE(model()->is_keyword_selected());

  model()->OnTabPressed(false);
  EXPECT_EQ(Selection(1, Selection::LineState::kNormal),
            model()->GetPopupSelection());
  EXPECT_FALSE(model()->is_keyword_selected());
  EXPECT_EQ(u"bing.com query 2", view_->GetText());
}

// Opening the keyword chip selection after tabbing into keyword mode with text
// after the keyword searches the keyword for that text, without inline
// autocompletion, since the popup still shows the pre-keyword-mode matches.
TEST_F(OmniboxEditModelPopupTest, OpenKeywordChipSelectionWithQuery) {
  TemplateURLData data;
  data.SetShortName(u"bing");
  data.SetKeyword(u"bing.com");
  data.SetURL("https://bing.com/?q={searchTerms}");
  data.is_active = TemplateURLData::ActiveStatus::kTrue;
  for (TemplateURLService* service :
       {controller()->client()->GetTemplateURLService(),
        client()
            ->autocomplete_classifier()
            ->autocomplete_controller()
            ->autocomplete_provider_client()
            ->GetTemplateURLService()}) {
    if (!service->GetTemplateURLForKeyword(u"bing.com")) {
      ASSERT_TRUE(service->Add(std::make_unique<TemplateURL>(data)));
    }
  }

  AutocompleteMatch match(
      controller()->autocomplete_controller()->search_provider(), 1000, false,
      omnibox::AutocompleteMatchType::kSearchWhatYouTyped);
  match.allowed_to_be_default_match = true;
  match.fill_into_edit = u"bing.com q";
  match.associated_keyword = u"bing.com";
  match.destination_url = GURL("https://google.com/search?q=bing.com+q");
  auto* result = &AutocompleteControllerPublishedResult();
  result->AppendMatches({match});
  AutocompleteControllerInput() = AutocompleteInput(
      u"bing.com q", metrics::OmniboxEventProto::NTP, TestSchemeClassifier());
  model()->OnPopupResultChanged();

  model()->OnSetFocus(false);
  view_->SetUserText(u"bing.com q");
  model()->OnPopupDataChanged(std::u16string(), /*is_temporary_text=*/false,
                              std::u16string(), u"bing.com", std::u16string(),
                              KeywordState::kHint, std::u16string(), match);
  model()->OnTabPressed(false);
  ASSERT_EQ(Selection(0, Selection::LineState::kKeywordMode),
            model()->GetPopupSelection());
  ASSERT_TRUE(model()->is_keyword_selected());

  EXPECT_CALL(*client(), OnAutocompleteAccept(
                             GURL("https://bing.com/?q=q"), _,
                             ui::mojom::WindowOpenDisposition::kCurrentTab, _,
                             _, _, _, _, _, _, _))
      .Times(1);
  model()->OpenSelection(Selection(0, Selection::LineState::kKeywordMode));
}
#endif  // !BUILDFLAG(IS_ANDROID)

// Actions are not part of the selection stepping in Android at all.
#if !BUILDFLAG(IS_ANDROID)
TEST_F(OmniboxEditModelPopupTest, PopupStepSelectionWithActions) {
  omnibox_feature_configs::ScopedConfigForTesting<
      omnibox_feature_configs::Toolbelt>
      scoped_config;
  scoped_config.Get().enabled = true;

  ACMatches matches;
  for (size_t i = 0; i < 4; ++i) {
    AutocompleteMatch match(nullptr, 1000, false,
                            omnibox::AutocompleteMatchType::kUrlWhatYouTyped);
    match.keyword = u"match";
    match.allowed_to_be_default_match = true;
    matches.push_back(match);
  }

  // The toolbelt match has three normal actions.
  AutocompleteMatch toolbelt_match(
      nullptr, 1000, false, omnibox::AutocompleteMatchType::kNullResultMessage);
  toolbelt_match.actions.push_back(base::MakeRefCounted<OmniboxAction>(
      OmniboxAction::LabelStrings(u"", u"", u"", u"foo"), GURL()));
  toolbelt_match.actions.push_back(base::MakeRefCounted<OmniboxAction>(
      OmniboxAction::LabelStrings(u"", u"", u"", u"bar"), GURL()));
  toolbelt_match.actions.push_back(base::MakeRefCounted<OmniboxAction>(
      OmniboxAction::LabelStrings(u"", u"", u"", u"spam"), GURL()));
  matches.push_back(toolbelt_match);

  // The second match has a normal action.
  matches[1].actions.push_back(base::MakeRefCounted<OmniboxAction>(
      OmniboxAction::LabelStrings(), GURL()));
  // The fourth match has an action that takes over the match.
  matches[3].takeover_action = base::MakeRefCounted<OmniboxAction>(
      OmniboxAction::LabelStrings(), GURL());

  auto* result = &AutocompleteControllerPublishedResult();
  result->AppendMatches(matches);

  AutocompleteInput input(u"match", metrics::OmniboxEventProto::NTP,
                          TestSchemeClassifier());
  result->SortAndCull(input, /*template_url_service=*/nullptr,
                      triggered_feature_service(), /*is_lens_active=*/false,
                      /*can_show_contextual_suggestions=*/false,
                      /*mia_enabled=*/false, /*is_incognito=*/false);
  model()->OnPopupResultChanged();
  EXPECT_EQ(0u, model()->GetPopupSelection().line);

  // Step by lines forward.
  for (size_t n : {1, 2, 3, 0}) {
    model()->OnUpOrDownPressed(true, false);
    EXPECT_EQ(n, model()->GetPopupSelection().line);
  }
  // Step by lines backward.
  for (size_t n : {3, 2, 1, 0}) {
    model()->OnUpOrDownPressed(false, false);
    EXPECT_EQ(n, model()->GetPopupSelection().line);
  }

  std::vector<std::u16string> expected_labels = {u"foo", u"bar", u"spam"};
  auto test_a11y_label = [&](size_t action_index, std::u16string a11y_label) {
    DCHECK(action_index < expected_labels.size());
    EXPECT_EQ(expected_labels[action_index], a11y_label);
  };

  // Step by states forward.
  for (auto selection : {
           Selection(1, Selection::LineState::kNormal),
           Selection(1, Selection::LineState::kFocusedButtonAction),
           Selection(2, Selection::LineState::kNormal),
           Selection(3, Selection::LineState::kNormal),
           Selection(4, Selection::LineState::kFocusedButtonAction,
                     /*action_index=*/0),
           Selection(4, Selection::LineState::kFocusedButtonAction,
                     /*action_index=*/1),
           Selection(4, Selection::LineState::kFocusedButtonAction,
                     /*action_index=*/2),
           Selection(0, Selection::LineState::kNormal),
       }) {
    model()->OnTabPressed(false);
    auto popup_selection = model()->GetPopupSelection();
    EXPECT_EQ(selection, popup_selection);
    if (matches[popup_selection.line].IsToolbelt()) {
      test_a11y_label(popup_selection.action_index,
                      model()->GetPopupAccessibilityLabelForCurrentSelection(
                          u"", false, nullptr));
    }
  }
  // Step by states backward.
  for (auto selection : {
           Selection(4, Selection::LineState::kFocusedButtonAction,
                     /*action_index=*/2),
           Selection(4, Selection::LineState::kFocusedButtonAction,
                     /*action_index=*/1),
           Selection(4, Selection::LineState::kFocusedButtonAction,
                     /*action_index=*/0),
           Selection(3, Selection::LineState::kNormal),
           Selection(2, Selection::LineState::kNormal),
           Selection(1, Selection::LineState::kFocusedButtonAction),
           Selection(1, Selection::LineState::kNormal),
           Selection(0, Selection::LineState::kNormal),
       }) {
    model()->OnTabPressed(true);
    auto popup_selection = model()->GetPopupSelection();
    EXPECT_EQ(selection, popup_selection);
    if (matches[popup_selection.line].IsToolbelt()) {
      test_a11y_label(popup_selection.action_index,
                      model()->GetPopupAccessibilityLabelForCurrentSelection(
                          u"", false, nullptr));
    }
  }

  // Try the `kAllLines` step behavior.
  model()->OnUpOrDownPressed(false, true);
  EXPECT_EQ(Selection(0, Selection::LineState::kNormal),
            model()->GetPopupSelection());
  model()->OnUpOrDownPressed(true, true);
  EXPECT_EQ(Selection(3, Selection::LineState::kNormal),
            model()->GetPopupSelection());
}
#endif

TEST_F(OmniboxEditModelPopupTest, PopupInlineAutocompleteAndTemporaryText) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(omnibox::kGroupingFrameworkForNonZPS);
  // Create a set of three matches "a|1" (inline autocompleted), "a2", "a3".
  // The third match has a suggestion group ID.
  ACMatches matches;
  for (size_t i = 0; i < 3; ++i) {
    AutocompleteMatch match(nullptr, 1000, false,
                            omnibox::AutocompleteMatchType::kSearchSuggest);
    match.allowed_to_be_default_match = true;
    matches.push_back(match);
  }

  matches[0].fill_into_edit = u"a1";
  matches[0].inline_autocompletion = u"1";
  matches[1].fill_into_edit = u"a2";
  matches[2].fill_into_edit = u"a3";
  const auto kNewGroupId = omnibox::GROUP_PREVIOUS_SEARCH_RELATED;
  matches[2].suggestion_group_id = kNewGroupId;

  auto* result = &AutocompleteControllerPublishedResult();
  result->AppendMatches(matches);

  omnibox::GroupConfigMap suggestion_groups_map;
  suggestion_groups_map[kNewGroupId].set_header_text("header");
  // Do not set the original_group_id on purpose to test that default visibility
  // can be safely queried via AutocompleteResult::IsSuggestionGroupHidden().
  result->MergeSuggestionGroupsMap(suggestion_groups_map);

  AutocompleteInput input(u"a", metrics::OmniboxEventProto::NTP,
                          TestSchemeClassifier());
  result->SortAndCull(input, /*template_url_service=*/nullptr,
                      triggered_feature_service(), /*is_lens_active=*/false,
                      /*can_show_contextual_suggestions=*/false,
                      /*mia_enabled=*/false, /*is_incognito=*/false);
  model()->OnPopupResultChanged();

  // Simulate OmniboxController updating the popup, then check initial state.
  model()->OnPopupDataChanged(std::u16string(),
                              /*is_temporary_text=*/false, u"1",
                              std::u16string(), std::u16string(),
                              KeywordState::kNone, std::u16string(), {});
  EXPECT_EQ(Selection(0, Selection::LineState::kNormal),
            model()->GetPopupSelection());
  EXPECT_EQ(u"1", model()->text());
  EXPECT_FALSE(model()->is_temporary_text());

  // Tab down to second match.
  model()->OnTabPressed(false);
  EXPECT_EQ(Selection(1, Selection::LineState::kNormal),
            model()->GetPopupSelection());
  EXPECT_EQ(u"a2", model()->text());
  EXPECT_TRUE(model()->is_temporary_text());

  // Now tab down to the third match, and expect that we update the temporary
  // text to the third match.
  model()->OnTabPressed(false);
  EXPECT_EQ(Selection(2, Selection::LineState::kNormal),
            model()->GetPopupSelection());
  EXPECT_EQ(u"a3", model()->text());
  EXPECT_TRUE(model()->is_temporary_text());

  // Now tab backwards to the second match, expect we update the temporary text
  // to the second match.
  model()->OnTabPressed(true);
  EXPECT_EQ(Selection(1, Selection::LineState::kNormal),
            model()->GetPopupSelection());
  EXPECT_EQ(u"a2", model()->text());
  EXPECT_TRUE(model()->is_temporary_text());
}

// Verifies that `AcceptAdditionalText()` replaces the text with the default
// match's `fill_into_edit` when it's shown as additional text without inline
// autocompletion, e.g. '123 - abc.com/123', without rerunning autocomplete or
// changing the popup.
TEST_F(OmniboxEditModelPopupTest, AcceptAdditionalText) {
  model()->OnSetFocus(false);
  view_->SetUserText(u"123");
  model()->StartAutocomplete(false);
  controller()->autocomplete_controller()->Stop(
      AutocompleteStopReason::kInteraction);

  AutocompleteMatch match(
      controller()->autocomplete_controller()->search_provider(), 1000, false,
      omnibox::AutocompleteMatchType::kHistoryUrl);
  match.destination_url = GURL("https://abc.com/123");
  match.fill_into_edit = u"abc.com/123";
  match.additional_text = u"abc.com/123";
  match.allowed_to_be_default_match = true;
  AutocompleteMatch other_match(
      controller()->autocomplete_controller()->search_provider(), 900, false,
      omnibox::AutocompleteMatchType::kHistoryUrl);
  other_match.destination_url = GURL("https://123.com/");
  other_match.fill_into_edit = u"123.com";
  AutocompleteResult* result = &AutocompleteControllerPublishedResult();
  result->Reset();
  result->AppendMatches({match, other_match});
  model()->OnPopupResultChanged();
  model()->OnPopupDataChanged(std::u16string(), /*is_temporary_text=*/false,
                              std::u16string(), u"abc.com", std::u16string(),
                              KeywordState::kHint, match.additional_text,
                              match);
  ASSERT_EQ(u"123", view_->GetText());
  ASSERT_TRUE(controller()->IsPopupOpen());
  ASSERT_EQ(Selection(0), model()->GetPopupSelection());

  EXPECT_TRUE(model()->AcceptAdditionalText());
  EXPECT_EQ(u"abc.com/123", view_->GetText());
  EXPECT_EQ(gfx::Range(11), view_->GetSelectionBounds());
  EXPECT_EQ(u"abc.com/123", model()->user_text());
  EXPECT_TRUE(model()->user_input_in_progress());
  EXPECT_FALSE(model()->has_temporary_text());

  // Autocomplete isn't rerun, so the popup, its selection, and the keyword
  // hint don't change.
  EXPECT_EQ(u"123", AutocompleteControllerInput().text());
  EXPECT_EQ(u"123", model()->GetInputForTesting().text());
  EXPECT_TRUE(controller()->IsPopupOpen());
  ASSERT_EQ(2u, result->size());
  EXPECT_EQ(match.destination_url, result->match_at(0)->destination_url);
  EXPECT_EQ(other_match.destination_url, result->match_at(1)->destination_url);
  EXPECT_EQ(Selection(0), model()->GetPopupSelection());
  EXPECT_TRUE(model()->is_keyword_hint());
  EXPECT_EQ(u"abc.com", model()->keyword());

  // Enter opens the default match.
  EXPECT_CALL(*client(), OnAutocompleteAccept(
                             match.destination_url, _,
                             ui::mojom::WindowOpenDisposition::kCurrentTab, _,
                             _, _, _, _, _, _, _))
      .Times(1);
  model()->OpenCurrentSelection();
}

// Verifies that after `SetUserTextKeepingMatches()`, arrowing to another match
// and reverting (e.g. via Escape) does not reapply the cached default match's
// stale `inline_autocompletion` or `additional_text` to the new user text,
// without mutating the cached `AutocompleteResult`.
TEST_F(OmniboxEditModelPopupTest,
       SetUserTextKeepingMatchesSuppressesDefaultMatchAutocompletion) {
  model()->OnSetFocus(false);
  view_->SetUserText(u"123");
  model()->StartAutocomplete(false);
  controller()->autocomplete_controller()->Stop(
      AutocompleteStopReason::kInteraction);

  AutocompleteMatch match(
      controller()->autocomplete_controller()->search_provider(), 1000, false,
      omnibox::AutocompleteMatchType::kHistoryUrl);
  match.destination_url = GURL("https://abc.com/123");
  match.fill_into_edit = u"abc.com/123";
  match.inline_autocompletion = u" title";
  match.additional_text = u"abc.com/123";
  match.allowed_to_be_default_match = true;
  AutocompleteMatch other_match(
      controller()->autocomplete_controller()->search_provider(), 900, false,
      omnibox::AutocompleteMatchType::kHistoryUrl);
  other_match.destination_url = GURL("https://123.com/");
  other_match.fill_into_edit = u"123.com";
  AutocompleteResult* result = &AutocompleteControllerPublishedResult();
  result->Reset();
  result->AppendMatches({match, other_match});
  model()->OnPopupResultChanged();
  model()->OnPopupDataChanged(std::u16string(), /*is_temporary_text=*/false,
                              match.inline_autocompletion, std::u16string(),
                              std::u16string(), KeywordState::kNone,
                              match.additional_text, match);

  model()->SetUserTextKeepingMatches(u"abc.com/123");
  view_->SetWindowTextAndCaretPos(u"abc.com/123", 11, /*update_popup=*/false,
                                  /*notify_text_changed=*/false);
  EXPECT_EQ(u" title", result->match_at(0)->inline_autocompletion);
  EXPECT_EQ(u"abc.com/123", result->match_at(0)->additional_text);
  EXPECT_FALSE(model()->AcceptAdditionalText());

  // Arrow down to match 1, then Escape back to match 0.
  model()->SetPopupSelection(Selection(1));
  ASSERT_TRUE(model()->has_temporary_text());
  model()->RevertTemporaryTextAndPopup();
  EXPECT_FALSE(model()->has_temporary_text());
  EXPECT_EQ(Selection(0), model()->GetPopupSelection());
  EXPECT_EQ(u"abc.com/123", view_->GetText());
  EXPECT_TRUE(view_->inline_autocompletion().empty());
  EXPECT_EQ(u"abc.com/123", model()->GetStateForTabSwitch()->user_text);

  // Blurring (which accepts any active inline autocompletion) keeps just the
  // accepted text.
  model()->AcceptInlineAutocompletionAsUserText();
  EXPECT_EQ(u"abc.com/123", model()->user_text());

  // Result updates without a new query (e.g. deleting a suggestion, even the
  // default match) keep autocompletion suppressed.
  model()->OnPopupResultChanged();
  model()->SetPopupSelection(Selection(1));
  model()->RevertTemporaryTextAndPopup();
  EXPECT_EQ(u"abc.com/123", view_->GetText());
  EXPECT_TRUE(view_->inline_autocompletion().empty());
  model()->OnCurrentMatchChanged();
  EXPECT_EQ(u"abc.com/123", view_->GetText());
  EXPECT_TRUE(view_->inline_autocompletion().empty());

  // Starting a new query resets suppression so reverting to match 0 reapplies
  // the new query's inline autocompletion.
  model()->StartAutocomplete(false);
  controller()->autocomplete_controller()->Stop(
      AutocompleteStopReason::kInteraction);
  result->Reset();
  result->AppendMatches({match, other_match});
  model()->OnPopupResultChanged();
  model()->SetPopupSelection(Selection(1));
  model()->RevertTemporaryTextAndPopup();
  EXPECT_EQ(u" title", view_->inline_autocompletion());
}

// Makes sure focus resets to the default match when results changes.
TEST_F(OmniboxEditModelPopupTest, ResetFocusOnResultChange) {
  ACMatches matches;
  AutocompleteMatch match(nullptr, 1000, false,
                          omnibox::AutocompleteMatchType::kUrlWhatYouTyped);
  match.contents = u"match1.com";
  match.destination_url = GURL("http://match1.com");
  match.allowed_to_be_default_match = true;
  match.has_tab_match = true;
  matches.push_back(match);

  auto* result = &AutocompleteControllerPublishedResult();
  AutocompleteInput input(u"match", metrics::OmniboxEventProto::NTP,
                          TestSchemeClassifier());
  result->AppendMatches(matches);
  result->SortAndCull(input, /*template_url_service=*/nullptr,
                      triggered_feature_service(), /*is_lens_active=*/false,
                      /*can_show_contextual_suggestions=*/false,
                      /*mia_enabled=*/false, /*is_incognito=*/false);
  // Default match should be focused initially.
  model()->OnPopupResultChanged();
  EXPECT_EQ(model()->GetPopupSelection(),
            OmniboxPopupSelection(0u, Selection::LineState::kNormal));
  model()->SetPopupSelection(Selection(0), true, false);
  EXPECT_EQ(model()->GetPopupSelection(),
            OmniboxPopupSelection(0u, Selection::LineState::kNormal));

  // Focus the button.
  model()->SetPopupSelection(
      Selection(0, Selection::LineState::kFocusedButtonAction));
  EXPECT_EQ(
      model()->GetPopupSelection(),
      OmniboxPopupSelection(0u, Selection::LineState::kFocusedButtonAction));

  // Adding a match at end. Expect focus to reset.
  matches[0].relevance = 999;
  // Give it a different name so not deduped.
  matches[0].contents = u"match2.com";
  matches[0].destination_url = GURL("http://match2.com");
  result->AppendMatches(matches);
  result->SortAndCull(input, /*template_url_service=*/nullptr,
                      triggered_feature_service(), /*is_lens_active=*/false,
                      /*can_show_contextual_suggestions=*/false,
                      /*mia_enabled=*/false, /*is_incognito=*/false);
  model()->OnPopupResultChanged();
  EXPECT_EQ(model()->GetPopupSelection(),
            OmniboxPopupSelection(0u, Selection::LineState::kNormal));

  // Focus the 2nd match.
  model()->SetPopupSelection(Selection(1));
  EXPECT_EQ(model()->GetPopupSelection(),
            OmniboxPopupSelection(1u, Selection::LineState::kNormal));

  // Focus the button.
  model()->SetPopupSelection(
      Selection(model()->GetPopupSelection().line,
                Selection::LineState::kFocusedButtonAction));
  EXPECT_EQ(
      model()->GetPopupSelection(),
      OmniboxPopupSelection(1u, Selection::LineState::kFocusedButtonAction));

  // Adding a match at end. Expect focus to reset.
  matches[0].relevance = 999;
  matches[0].contents = u"match3.com";
  matches[0].destination_url = GURL("http://match3.com");
  result->AppendMatches(matches);
  result->SortAndCull(input, /*template_url_service=*/nullptr,
                      triggered_feature_service(), /*is_lens_active=*/false,
                      /*can_show_contextual_suggestions=*/false,
                      /*mia_enabled=*/false, /*is_incognito=*/false);
  model()->OnPopupResultChanged();
  EXPECT_EQ(model()->GetPopupSelection(),
            OmniboxPopupSelection(0u, Selection::LineState::kNormal));
}

// Android handles actions and metrics differently from other platforms.
#if !BUILDFLAG(IS_ANDROID)
TEST_F(OmniboxEditModelPopupTest, OpenActionSelectionLogsOmniboxEvent) {
  base::HistogramTester histogram_tester;
  ACMatches matches;
  for (size_t i = 0; i < 4; ++i) {
    AutocompleteMatch match(nullptr, 1000, false,
                            omnibox::AutocompleteMatchType::kUrlWhatYouTyped);
    match.keyword = u"match";
    match.allowed_to_be_default_match = true;
    matches.push_back(match);
  }
  const GURL url = GURL("http://kong-foo.com");
  matches[1].destination_url = url;
  matches[1].provider =
      controller()->autocomplete_controller()->search_provider();
  matches[1].actions.push_back(base::MakeRefCounted<TabSwitchAction>(url));
  AutocompleteResult* result = &AutocompleteControllerPublishedResult();
  result->AppendMatches(matches);
  AutocompleteInput input(u"match", metrics::OmniboxEventProto::NTP,
                          TestSchemeClassifier());
  result->SortAndCull(input, /*template_url_service=*/nullptr,
                      triggered_feature_service(), /*is_lens_active=*/false,
                      /*can_show_contextual_suggestions=*/false,
                      /*mia_enabled=*/false, /*is_incognito=*/false);
  model()->OnPopupResultChanged();
  model()->OpenSelection(OmniboxPopupSelection(
      1, OmniboxPopupSelection::LineState::kFocusedButtonAction));
  EXPECT_EQ(client()->last_log_disposition(),
            ui::mojom::WindowOpenDisposition::kSwitchToTab);
  histogram_tester.ExpectUniqueSample("Omnibox.EventCount", 1, 1);
}
#endif

// Ctrl+Enter on a popup line, as the WebUI omnibox sends it, opens the
// generated .com URL. As with Ctrl+Enter in the Views omnibox, the log should
// hold only that URL, not the popup's matches.
TEST_F(OmniboxEditModelPopupTest, CtrlEnterOnPopupLineLogsGeneratedUrlMatch) {
  view_->SetUserText(u"google");
  model()->StartAutocomplete(false);
  controller()->autocomplete_controller()->Stop(
      AutocompleteStopReason::kInteraction);

  // Show a search suggestion on line 0 of the open popup.
  AutocompleteMatch search_match(
      controller()->autocomplete_controller()->search_provider(), 1000, false,
      omnibox::AutocompleteMatchType::kSearchWhatYouTyped);
  search_match.destination_url = GURL("https://www.google.com/search?q=google");
  search_match.allowed_to_be_default_match = true;
  AutocompleteResult* result = &AutocompleteControllerPublishedResult();
  result->Reset();
  result->AppendMatches({search_match});
  model()->OnPopupResultChanged();

  std::vector<GURL> logged_urls;
  std::optional<OmniboxPopupSelection> logged_selection;
  base::CallbackListSubscription subscription =
      OmniboxEventGlobalTracker::GetInstance()->RegisterCallback(
          base::BindLambdaForTesting([&](OmniboxLog* log) {
            logged_selection = log->selection;
            for (const AutocompleteMatch& match : *log->result) {
              logged_urls.push_back(match.destination_url);
            }
          }));

  EXPECT_CALL(*client(), OnAutocompleteAccept(
                             GURL("http://www.google.com/"), _,
                             ui::mojom::WindowOpenDisposition::kCurrentTab, _,
                             _, _, _, _, _, _, _))
      .Times(1);
  model()->OpenSelection(
      OmniboxPopupSelection(0, OmniboxPopupSelection::LineState::kCtrlEnter));

  EXPECT_THAT(logged_urls,
              testing::ElementsAre(GURL("http://www.google.com/")));
  EXPECT_EQ(OmniboxPopupSelection(0), logged_selection);
}

// When no .com URL can be generated, Ctrl+Enter opens the selected popup match,
// and the log keeps the popup's matches and selection.
TEST_F(OmniboxEditModelPopupTest, CtrlEnterWithoutDotComUrlLogsPopupMatches) {
  view_->SetUserText(u"foo bar");
  model()->StartAutocomplete(false);
  controller()->autocomplete_controller()->Stop(
      AutocompleteStopReason::kInteraction);

  const GURL search_url("https://www.google.com/search?q=foo+bar");
  AutocompleteMatch search_match(
      controller()->autocomplete_controller()->search_provider(), 1000, false,
      omnibox::AutocompleteMatchType::kSearchWhatYouTyped);
  search_match.destination_url = search_url;
  search_match.allowed_to_be_default_match = true;
  AutocompleteResult* result = &AutocompleteControllerPublishedResult();
  result->Reset();
  result->AppendMatches({search_match});
  model()->OnPopupResultChanged();

  std::vector<GURL> logged_urls;
  std::optional<OmniboxPopupSelection> logged_selection;
  base::CallbackListSubscription subscription =
      OmniboxEventGlobalTracker::GetInstance()->RegisterCallback(
          base::BindLambdaForTesting([&](OmniboxLog* log) {
            logged_selection = log->selection;
            for (const AutocompleteMatch& match : *log->result) {
              logged_urls.push_back(match.destination_url);
            }
          }));

  const OmniboxPopupSelection selection(
      0, OmniboxPopupSelection::LineState::kCtrlEnter);
  EXPECT_CALL(*client(),
              OnAutocompleteAccept(
                  search_url, _, ui::mojom::WindowOpenDisposition::kCurrentTab,
                  _, _, _, _, _, _, _, _))
      .Times(1);
  model()->OpenSelection(selection);

  EXPECT_THAT(logged_urls, testing::ElementsAre(search_url));
  EXPECT_EQ(selection, logged_selection);
}

TEST_F(OmniboxEditModelPopupTest, OpenThumbsDownSelectionShowsFeedback) {
  // Set the input on the controller.
  AutocompleteControllerInput() = AutocompleteInput(
      u"a", metrics::OmniboxEventProto::NTP, TestSchemeClassifier());

  // Set the matches on the controller.
  ACMatches matches;
  {
    AutocompleteMatch match(nullptr, 1000, false,
                            omnibox::AutocompleteMatchType::kSearchSuggest);
    match.allowed_to_be_default_match = true;
    match.fill_into_edit = u"a1";
    match.inline_autocompletion = u"1";
    matches.push_back(match);
  }
  {
    AutocompleteMatch match(nullptr, 999, false,
                            omnibox::AutocompleteMatchType::kHistoryEmbeddings);
    match.fill_into_edit = u"a2";
    match.destination_url = GURL("https://foo/");
    matches.push_back(match);
  }
  auto* result = &AutocompleteControllerPublishedResult();
  result->AppendMatches(matches);
  result->SortAndCull(AutocompleteControllerInput(),
                      /*template_url_service=*/nullptr,
                      triggered_feature_service(), /*is_lens_active=*/false,
                      /*can_show_contextual_suggestions=*/false,
                      /*mia_enabled=*/false, /*is_incognito=*/false);

  // Inform the model of the controller result set changes.
  model()->OnPopupResultChanged();

  // Simulate OmniboxController updating the popup, then check initial state.
  model()->OnPopupDataChanged(std::u16string(),
                              /*is_temporary_text=*/false, u"a1",
                              std::u16string(), std::u16string(),
                              KeywordState::kNone, std::u16string(), {});
  EXPECT_EQ(Selection(0, Selection::LineState::kNormal),
            model()->GetPopupSelection());
  EXPECT_EQ(u"a1", model()->text());
  EXPECT_FALSE(model()->is_temporary_text());

  // Tab down to second match.
  model()->OnTabPressed(false);
  EXPECT_EQ(Selection(1, Selection::LineState::kNormal),
            model()->GetPopupSelection());
  EXPECT_EQ(u"a2", model()->text());
  EXPECT_TRUE(model()->is_temporary_text());

  // Tab to focus the thumbs up button.
  model()->OnTabPressed(false);
  EXPECT_EQ(Selection(1, Selection::LineState::kFocusedButtonThumbsUp),
            model()->GetPopupSelection());
  EXPECT_EQ(u"a2", model()->text());
  EXPECT_TRUE(model()->is_temporary_text());

  EXPECT_EQ(FeedbackType::kNone, result->match_at(1)->feedback_type);

  // Simulate pressing the thumbs up button.
  model()->OpenSelection(OmniboxPopupSelection(
      1, OmniboxPopupSelection::LineState::kFocusedButtonThumbsUp));
  EXPECT_EQ(FeedbackType::kThumbsUp, result->match_at(1)->feedback_type);

  // Tab to focus the thumbs down button.
  model()->OnTabPressed(false);
  EXPECT_EQ(Selection(1, Selection::LineState::kFocusedButtonThumbsDown),
            model()->GetPopupSelection());
  EXPECT_EQ(u"a2", model()->text());
  EXPECT_TRUE(model()->is_temporary_text());

  // Verify feedback form is requested only once.
  std::u16string input_text;
  GURL destination_url;
  EXPECT_CALL(*client(), ShowFeedbackPage(_, _))
      .Times(1)
      .WillOnce(DoAll(SaveArg<0>(&input_text), SaveArg<1>(&destination_url)));

  // Simulate pressing the thumbs down button.
  model()->OpenSelection(OmniboxPopupSelection(
      1, OmniboxPopupSelection::LineState::kFocusedButtonThumbsDown));
  EXPECT_EQ(FeedbackType::kThumbsDown, result->match_at(1)->feedback_type);
  EXPECT_EQ(u"a", input_text);
  EXPECT_EQ("https://foo/", destination_url.spec());

  // Simulate pressing the thumbs down button.
  model()->OpenSelection(OmniboxPopupSelection(
      1, OmniboxPopupSelection::LineState::kFocusedButtonThumbsDown));
  EXPECT_EQ(FeedbackType::kNone, result->match_at(1)->feedback_type);
}

#if !BUILDFLAG(IS_ANDROID)
// Tests the `GetMatchIcon()` method, verifying that a page favicon is used for
// `URL_WHAT_YOU_TYPED` matches.
TEST_F(OmniboxEditModelPopupTest,
       GetMatchIconForUrlWhatYouTypedUsesPageFavicon) {
  const GURL kUrl("https://foo.com");

  GURL page_url;
  EXPECT_CALL(*client(), GetFaviconForPageUrl(_, _))
      .WillOnce(DoAll(SaveArg<0>(&page_url), Return(gfx::Image())));
  EXPECT_CALL(*client(), GetFaviconForKeywordSearchProvider(_, _)).Times(0);

  AutocompleteMatch match;
  match.type = omnibox::AutocompleteMatchType::kUrlWhatYouTyped;
  match.destination_url = kUrl;

  gfx::Image image = model()->GetMatchIcon(match, 0);
  EXPECT_EQ(page_url, kUrl);
}

// Tests the `GetMatchIcon()` method, verifying that a keyword favicon is used
// for `FEATURED_ENTERPRISE_SEARCH` matches with `kSiteSearch` policy origin.
TEST_F(OmniboxEditModelPopupTest,
       GetMatchIconForFeaturedEnterpriseSiteSearchUsesKeywordFavicon) {
  SkBitmap bitmap;
  bitmap.allocN32Pixels(16, 16);
  bitmap.eraseColor(SK_ColorRED);
  gfx::Image expected_image =
      gfx::Image(gfx::ImageSkia::CreateFrom1xBitmap(bitmap));

  EXPECT_CALL(*client(), GetFaviconForPageUrl(_, _)).Times(0);
  EXPECT_CALL(*client(), GetFaviconForKeywordSearchProvider(_, _))
      .WillOnce(Return(expected_image));

  TemplateURLData data;
  data.SetKeyword(u"sitesearch");
  data.SetURL("https://sitesearch.com");
  data.featured_by_policy = true;
  data.policy_origin = TemplateURLData::PolicyOrigin::kSiteSearch;
  TemplateURL* turl = controller()->client()->GetTemplateURLService()->Add(
      std::make_unique<TemplateURL>(data));
  ASSERT_TRUE(turl);

  AutocompleteMatch match;
  match.type = omnibox::AutocompleteMatchType::kFeaturedEnterpriseSearch;
  match.destination_url = GURL("https://sitesearch.com");
  match.keyword = u"sitesearch";
  match.associated_keyword = u"sitesearch";

  gfx::Image image = model()->GetMatchIcon(match, 0);
  gfx::test::CheckColors(bitmap.getColor(0, 0),
                         image.ToSkBitmap()->getColor(0, 0));
}

// Tests the `GetMatchIcon()` method, verifying that no favicon is used for
// `FEATURED_ENTERPRISE_SEARCH` matches with `kSearchAggregator` policy origin.
TEST_F(OmniboxEditModelPopupTest,
       GetMatchIconForFeaturedEnterpriseSearchAggregator) {
  SkBitmap bitmap;
  bitmap.allocN32Pixels(16, 16);
  bitmap.eraseColor(SK_ColorRED);

  EXPECT_CALL(*client(), GetFaviconForPageUrl(_, _)).Times(0);
  EXPECT_CALL(*client(), GetFaviconForKeywordSearchProvider(_, _)).Times(0);

  TemplateURLData data;
  data.SetKeyword(u"searchaggregator");
  data.SetURL("https://searchaggregator.com");
  data.featured_by_policy = true;
  data.policy_origin = TemplateURLData::PolicyOrigin::kSearchAggregator;
  TemplateURL* turl = controller()->client()->GetTemplateURLService()->Add(
      std::make_unique<TemplateURL>(data));
  ASSERT_TRUE(turl);

  // Creates a set of matches.
  ACMatches matches;
  AutocompleteMatch search_aggregator_match(
      nullptr, 1350, false,
      omnibox::AutocompleteMatchType::kFeaturedEnterpriseSearch);
  search_aggregator_match.keyword = u"searchaggregator";
  search_aggregator_match.associated_keyword = u"searchaggregator";
  search_aggregator_match.icon_url = GURL("https://aggregator.com/icon.png");
  matches.push_back(search_aggregator_match);
  AutocompleteMatch url_match(nullptr, 1000, false,
                              omnibox::AutocompleteMatchType::kUrlWhatYouTyped);
  url_match.keyword = u"match";
  matches.push_back(url_match);
  AutocompleteResult* result = &AutocompleteControllerPublishedResult();
  result->AppendMatches(matches);

  // Sets the icon bitmap for search aggregator match.
  model()->SetIconBitmap(GURL("https://aggregator.com/icon.png"), bitmap);

  gfx::Image image = model()->GetMatchIcon(search_aggregator_match, 0);
  gfx::test::CheckColors(bitmap.getColor(0, 0),
                         image.ToSkBitmap()->getColor(0, 0));
}

// Tests the `GetMatchIcon()` method, verifying that the icon served by a URL,
// if one is supplied with a content suggestion, is returned.
TEST_F(OmniboxEditModelPopupTest,
       GetMatchIconForFeaturedEnterpriseSearchAggregatorContentSuggestion) {
  SkBitmap bitmap;
  bitmap.allocN32Pixels(16, 16);
  bitmap.eraseColor(SK_ColorBLUE);

  // Creates a set of matches.
  ACMatches matches;
  AutocompleteMatch content_match(nullptr, 1000, false,
                                  omnibox::AutocompleteMatchType::kNavsuggest);
  content_match.icon_url = GURL("https://example.com/icon.png");
  matches.push_back(content_match);
  AutocompleteResult* result = &AutocompleteControllerPublishedResult();
  result->AppendMatches(matches);

  // Sets the icon bitmap for content match.
  model()->SetIconBitmap(GURL("https://example.com/icon.png"), bitmap);

  gfx::Image image = model()->GetMatchIcon(content_match, 0);
  gfx::test::CheckColors(bitmap.getColor(0, 0),
                         image.ToSkBitmap()->getColor(0, 0));
}

TEST_F(OmniboxEditModelPopupTest, GetMatchIconForGeminiStarterPack) {
  TemplateURLService* turl_service =
      controller()->client()->GetTemplateURLService();
  for (auto& data : template_url_starter_pack_data::GetStarterPackEngines()) {
    turl_service->Add(std::make_unique<TemplateURL>(std::move(*data)));
  }

  EXPECT_CALL(*client(), GetFaviconForPageUrl(_, _)).Times(0);
  EXPECT_CALL(*client(), GetFaviconForKeywordSearchProvider(_, _)).Times(0);

  auto make_starter_pack_match = [](const std::u16string& keyword) {
    AutocompleteMatch match(nullptr, 1460, false,
                            omnibox::AutocompleteMatchType::kStarterPack);
    match.keyword = keyword;
    match.associated_keyword = keyword;
    return match;
  };
  const AutocompleteMatch gemini_match = make_starter_pack_match(u"@gemini");
  const AutocompleteMatch aimode_match = make_starter_pack_match(u"@aimode");

  {
    base::test::ScopedFeatureList both_enabled;
    both_enabled.InitWithFeatures(
        {features::kAgents, omnibox::kFeaturedAgentExtensionSearch}, {});
    gfx::Image helper_icon = OmniboxEditModel::GetGeminiStarterPackIcon();
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
    ASSERT_FALSE(helper_icon.IsEmpty());
    EXPECT_EQ(helper_icon.Size(), gfx::Size(128, 128));
    for (bool dark_mode : {false, true}) {
      SCOPED_TRACE(dark_mode);
      EXPECT_TRUE(gfx::test::AreImagesEqual(
          model()->GetMatchIcon(gemini_match, 0, dark_mode), helper_icon));
    }
#else
    EXPECT_TRUE(helper_icon.IsEmpty());
    // TestOmniboxClient returns a 16x16 bitmap for vector icon fallbacks.
    EXPECT_EQ(model()->GetMatchIcon(gemini_match, 0).Size(), gfx::Size(16, 16));
#endif
    EXPECT_EQ(model()->GetMatchIcon(aimode_match, 0).Size(), gfx::Size(16, 16));
  }

  {
    base::test::ScopedFeatureList omnibox_flag_disabled;
    omnibox_flag_disabled.InitWithFeatures(
        {features::kAgents}, {omnibox::kFeaturedAgentExtensionSearch});
    EXPECT_TRUE(OmniboxEditModel::GetGeminiStarterPackIcon().IsEmpty());
    EXPECT_EQ(model()->GetMatchIcon(gemini_match, 0).Size(), gfx::Size(16, 16));
  }

  {
    base::test::ScopedFeatureList agents_flag_disabled;
    agents_flag_disabled.InitWithFeatures(
        {omnibox::kFeaturedAgentExtensionSearch}, {features::kAgents});
    EXPECT_TRUE(OmniboxEditModel::GetGeminiStarterPackIcon().IsEmpty());
    EXPECT_EQ(model()->GetMatchIcon(gemini_match, 0).Size(), gfx::Size(16, 16));
  }
}
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(ENABLE_EXTENSIONS)
// Tests the `GetMatchIcon()` method, verifying that the extension's icon is
// returned when no url is specified for the match.
TEST_F(OmniboxEditModelPopupTest, GetIconForExtensionWithNoImageURL) {
  SkBitmap bitmap;
  bitmap.allocN32Pixels(16, 16);
  bitmap.eraseColor(SK_ColorRED);
  gfx::Image expected_image =
      gfx::Image(gfx::ImageSkia::CreateFrom1xBitmap(bitmap));

  TemplateURLData data;
  data.SetShortName(u"extension_name");
  data.SetKeyword(u"api");
  data.SetURL("https://extension.com");
  TemplateURL* turl = controller()->client()->GetTemplateURLService()->Add(
      std::make_unique<TemplateURL>(data, TemplateURL::OMNIBOX_API_EXTENSION,
                                    "extension_id", base::Time::Now(), false,
                                    /*is_agent_extension=*/false));
  ASSERT_TRUE(turl);

  EXPECT_CALL(*client(), GetExtensionIcon(_)).WillOnce(Return(expected_image));

  AutocompleteMatch match(
      controller()->autocomplete_controller()->unscoped_extension_provider(), 0,
      false, omnibox::AutocompleteMatchType::kSearchOtherEngine);
  match.keyword = u"api";

  gfx::Image image = model()->GetMatchIcon(match, 0);
  gfx::test::CheckColors(bitmap.getColor(0, 0),
                         image.ToSkBitmap()->getColor(0, 0));
}

// Tests the `GetMatchIcon()` method, verifying that the favicon url from the
// extension match is returned. This simulates the case  when the suggestion
// from an extension has a `faviconUrl` set.
TEST_F(OmniboxEditModelPopupTest, GetIconForExtensionWithImageURL) {
  SkBitmap bitmap;
  bitmap.allocN32Pixels(16, 16);
  bitmap.eraseColor(SK_ColorRED);
  gfx::Image expected_image =
      gfx::Image(gfx::ImageSkia::CreateFrom1xBitmap(bitmap));

  TemplateURLData data;
  data.SetShortName(u"extension_name");
  data.SetKeyword(u"api");
  data.SetURL("https://extension.com");
  TemplateURL* turl = controller()->client()->GetTemplateURLService()->Add(
      std::make_unique<TemplateURL>(data, TemplateURL::OMNIBOX_API_EXTENSION,
                                    "extension_id", base::Time::Now(), false,
                                    /*is_agent_extension=*/false));
  ASSERT_TRUE(turl);

  EXPECT_CALL(*client(), GetExtensionIcon(_)).Times(0);

  AutocompleteMatch match(
      controller()->autocomplete_controller()->unscoped_extension_provider(), 0,
      false, omnibox::AutocompleteMatchType::kSearchOtherEngine);
  match.keyword = u"api";
  match.image_url = GURL("https://www.google-icon.com");
  match.provider =
      controller()->autocomplete_controller()->unscoped_extension_provider();

  // Creates a set of matches.
  ACMatches matches;
  matches.push_back(match);
  AutocompleteResult* result = &AutocompleteControllerPublishedResult();
  result->AppendMatches(matches);

  // Sets the popup rich suggestion bitmap for the extension match.
  model()->SetPopupRichSuggestionBitmap(0, bitmap);

  gfx::Image image = model()->GetMatchIcon(match, 0);
  gfx::test::CheckColors(bitmap.getColor(0, 0),
                         image.ToSkBitmap()->getColor(0, 0));
}
#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

TEST_F(OmniboxEditModelTest, OmniboxEscapeHistogram) {
  // Escape should incrementally revert temporary text, close the popup, clear
  // input, and blur the omnibox.
  AutocompleteMatch match;
  match.type = omnibox::AutocompleteMatchType::kNavsuggest;
  match.destination_url = GURL("https://google.com");
  model()->SetCurrentMatchForTest(match);

  view()->SetUserText(u"user text");
  model()->OnSetFocus(false);
  model()->SetInputInProgress(true);
  controller()->popup_state_manager()->SetPopupState(
      OmniboxPopupState::kClassic);
  model()->OnPopupDataChanged(/*temporary_text=*/u"fake_temporary_text",
                              /*is_temporary_text=*/true, std::u16string(),
                              std::u16string(), std::u16string(),
                              KeywordState::kNone, std::u16string(), {});

  EXPECT_TRUE(model()->has_temporary_text_);
  EXPECT_TRUE(controller()->IsPopupOpen());
  EXPECT_EQ(view()->GetText(), u"fake_temporary_text");
  EXPECT_TRUE(model()->user_input_in_progress());
  EXPECT_TRUE(model()->has_focus());

  {
    // Revert temporary text.
    base::HistogramTester histogram_tester;
    EXPECT_TRUE(model()->OnEscapeKeyPressed());
    histogram_tester.ExpectUniqueSample("Omnibox.Escape", 1, 1);
    EXPECT_FALSE(model()->has_temporary_text_);
    EXPECT_TRUE(controller()->IsPopupOpen());
    EXPECT_EQ(view()->GetText(), u"");
    EXPECT_TRUE(model()->user_input_in_progress());
    EXPECT_TRUE(model()->has_focus());
  }

  {
    // Close the popup.
    base::HistogramTester histogram_tester;
    EXPECT_TRUE(model()->OnEscapeKeyPressed());
    histogram_tester.ExpectUniqueSample("Omnibox.Escape", 2, 1);
    controller()->popup_state_manager()->SetPopupState(
        OmniboxPopupState::kNone);
    EXPECT_FALSE(model()->has_temporary_text_);
    EXPECT_FALSE(controller()->IsPopupOpen());
    EXPECT_EQ(view()->GetText(), u"");
    EXPECT_TRUE(model()->user_input_in_progress());
    EXPECT_TRUE(model()->has_focus());
  }

  {
    // Clear user input.
    base::HistogramTester histogram_tester;
    EXPECT_TRUE(model()->OnEscapeKeyPressed());
    histogram_tester.ExpectUniqueSample("Omnibox.Escape", 3, 1);
    EXPECT_FALSE(model()->has_temporary_text_);
    EXPECT_FALSE(controller()->IsPopupOpen());
    EXPECT_EQ(view()->GetText(), u"");
    EXPECT_FALSE(model()->user_input_in_progress());
    EXPECT_TRUE(model()->has_focus());
  }

  {
    // Blur the omnibox.
    base::HistogramTester histogram_tester;
    EXPECT_TRUE(model()->OnEscapeKeyPressed());
    histogram_tester.ExpectUniqueSample("Omnibox.Escape", 5, 1);
    model()->OnKillFocus();  // `TestOmniboxEditModel` stubs the client which
                             // handles blurring the omnibox.
    EXPECT_FALSE(model()->has_temporary_text_);
    EXPECT_FALSE(controller()->IsPopupOpen());
    EXPECT_EQ(view()->GetText(), u"");
    EXPECT_FALSE(model()->user_input_in_progress());
    EXPECT_FALSE(model()->has_focus());
  }
}

TEST_F(OmniboxEditModelTest, IPv4AddressPartsCount) {
  base::HistogramTester histogram_tester;
  constexpr char kIPv4AddressPartsCountHistogramName[] =
      "Omnibox.IPv4AddressPartsCount";
  // Hostnames shall not be recorded.
  OpenUrlFromEditBox(controller(), model(), u"http://example.com", false);
  histogram_tester.ExpectTotalCount(kIPv4AddressPartsCountHistogramName, 0);

  // Autocompleted navigations shall not be recorded.
  OpenUrlFromEditBox(controller(), model(), u"http://127.0.0.1", true);
  histogram_tester.ExpectTotalCount(kIPv4AddressPartsCountHistogramName, 0);

  // Test IPv4 parts are correctly counted.
  OpenUrlFromEditBox(controller(), model(), u"http://127.0.0.1", false);
  OpenUrlFromEditBox(controller(), model(), u"http://127.1/test.html", false);
  OpenUrlFromEditBox(controller(), model(), u"http://127.0.1", false);
  EXPECT_THAT(
      histogram_tester.GetAllSamples(kIPv4AddressPartsCountHistogramName),
      testing::ElementsAre(base::Bucket(2, 1), base::Bucket(3, 1),
                           base::Bucket(4, 1)));
}

#if !BUILDFLAG(IS_ANDROID)
// The keyword mode feature is only available on Desktop. Do not test on mobile.
TEST_F(OmniboxEditModelTest, OpenTabMatch) {
  // When the match comes from the Open Tab Provider while in keyword mode,
  // the disposition should be set to SWITCH_TO_TAB.
  AutocompleteMatch match(
      controller()->autocomplete_controller()->open_tab_provider(), 0, false,
      omnibox::AutocompleteMatchType::kOpenTab);
  match.destination_url = GURL("https://foo/");
  match.from_keyword = true;

  ui::mojom::WindowOpenDisposition disposition;
  EXPECT_CALL(*client(), OnAutocompleteAccept(_, _, _, _, _, _, _, _, _, _, _))
      .WillOnce(SaveArg<2>(&disposition));

  model()->OnSetFocus(false);  // Avoids DCHECK in OpenMatch().
  model()->SetUserText(u"http://abcd");
  model()->OpenMatchForTesting(match,
                               ui::mojom::WindowOpenDisposition::kCurrentTab,
                               GURL(), std::u16string(), 0);
  EXPECT_EQ(disposition, ui::mojom::WindowOpenDisposition::kSwitchToTab);

  EXPECT_CALL(*client(), OnAutocompleteAccept(_, _, _, _, _, _, _, _, _, _, _))
      .WillOnce(SaveArg<2>(&disposition));

  // Suggestions not from the Open Tab Provider or not from keyword mode should
  // not change the disposition.
  match.from_keyword = false;
  model()->OpenMatchForTesting(match,
                               ui::mojom::WindowOpenDisposition::kCurrentTab,
                               GURL(), std::u16string(), 0);
  EXPECT_EQ(disposition, ui::mojom::WindowOpenDisposition::kCurrentTab);

  EXPECT_CALL(*client(), OnAutocompleteAccept(_, _, _, _, _, _, _, _, _, _, _))
      .WillOnce(SaveArg<2>(&disposition));

  match.provider = controller()->autocomplete_controller()->search_provider();
  match.type = omnibox::AutocompleteMatchType::kSearchWhatYouTyped;
  match.from_keyword = true;
  model()->OpenMatchForTesting(match,
                               ui::mojom::WindowOpenDisposition::kCurrentTab,
                               GURL(), std::u16string(), 0);
  EXPECT_EQ(disposition, ui::mojom::WindowOpenDisposition::kCurrentTab);
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(OmniboxEditModelTest, OpenAiModeTriggersContextualize) {
  // Create a new model so it initializes QueryContextualizer. We inject our
  // mock contextualizer using the setter to verify interactions.
  auto mock_service =
      std::make_unique<contextual_tasks::MockContextualTasksService>();
  auto fake_delegate = std::make_unique<FakeQueryContextualizerDelegate>();
  auto mock_contextualizer = std::make_unique<MockQueryContextualizer>(
      mock_service.get(), fake_delegate.get());

  auto* mock_ptr = mock_contextualizer.get();
  model()->SetQueryContextualizerForTesting(std::move(mock_contextualizer));

  AutocompleteMatch match;
  match.type = omnibox::AutocompleteMatchType::kSearchSuggest;
  match.contents = u"test query";
  model()->SetCurrentMatchForTest(match);

  EXPECT_CALL(*mock_ptr, MockContextualize(_, "test query", _, _)).Times(1);

  model()->OpenAiMode(OmniboxEditModel::AimActivation::kClickOrGesture);

  // Reset the mock contextualizer so it is destroyed before the local
  // mock_service and fake_delegate it points to.
  model()->SetQueryContextualizerForTesting(nullptr);
}

TEST_F(OmniboxEditModelTest, OpenAiModeTriggersContextualizeWithoutService) {
  // Inject our mock contextualizer with a null service.
  auto fake_delegate = std::make_unique<FakeQueryContextualizerDelegate>();
  auto mock_contextualizer =
      std::make_unique<MockQueryContextualizer>(nullptr, fake_delegate.get());

  auto* mock_ptr = mock_contextualizer.get();
  model()->SetQueryContextualizerForTesting(std::move(mock_contextualizer));

  AutocompleteMatch match;
  match.type = omnibox::AutocompleteMatchType::kSearchSuggest;
  match.contents = u"test query";
  model()->SetCurrentMatchForTest(match);

  EXPECT_CALL(*mock_ptr, MockContextualize(_, "test query", _, _)).Times(1);

  model()->OpenAiMode(OmniboxEditModel::AimActivation::kClickOrGesture);

  // Reset the mock contextualizer so it is destroyed before the local
  // fake_delegate it points to.
  model()->SetQueryContextualizerForTesting(nullptr);
}

// Tests `GetPopupRichSuggestionBitmap()` method, verifying that no bitmap is
// fetched when there is no match with an `associated_keyword`.
TEST_F(OmniboxEditModelPopupTest,
       GetPopupRichSuggestionBitmapForMatchWithoutAssociatedKeyword) {
  // Setup match with no bitmap.
  ACMatches matches;
  AutocompleteMatch match_without_associated_keyword(
      nullptr, 1000, false, omnibox::AutocompleteMatchType::kUrlWhatYouTyped);
  match_without_associated_keyword.keyword =
      u"match_without_associated_keyword";
  matches.push_back(match_without_associated_keyword);
  auto* result = &AutocompleteControllerPublishedResult();
  result->AppendMatches(matches);

  const SkBitmap* actual_bitmap =
      model()->GetPopupRichSuggestionBitmapForKeyword(
          u"match_without_associated_keyword");
  EXPECT_FALSE(actual_bitmap);
}

// Tests `GetPopupRichSuggestionBitmap()` method, verifying that the correct
// bitmap is fetched when there is a match with an `associated_keyword`.
TEST_F(OmniboxEditModelPopupTest,
       GetPopupRichSuggestionBitmapForMatchWithAssociatedKeyword) {
  SkBitmap expected_bitmap;
  expected_bitmap.allocN32Pixels(16, 16);
  expected_bitmap.eraseColor(SK_ColorRED);

  // Setup matches and add to result.
  ACMatches matches;
  AutocompleteMatch match_without_bitmap(
      nullptr, 1000, false, omnibox::AutocompleteMatchType::kUrlWhatYouTyped);
  match_without_bitmap.keyword = u"match_without_bitmap";
  match_without_bitmap.associated_keyword = u"match_without_bitmap";
  matches.push_back(match_without_bitmap);
  AutocompleteMatch match_with_bitmap(
      nullptr, 1000, false, omnibox::AutocompleteMatchType::kUrlWhatYouTyped);
  match_with_bitmap.keyword = u"match_with_bitmap";
  match_with_bitmap.associated_keyword = u"match_with_bitmap";
  matches.push_back(match_with_bitmap);
  auto* result = &AutocompleteControllerPublishedResult();
  result->AppendMatches(matches);

  // Store bitmap for 'match_with_bitmap' match.
  model()->rich_suggestion_bitmaps_.insert({1, expected_bitmap});

  const SkBitmap* match_without_bitmap_bitmap =
      model()->GetPopupRichSuggestionBitmapForKeyword(u"match_without_bitmap");
  EXPECT_FALSE(match_without_bitmap_bitmap);

  const SkBitmap* match_with_bitmap_bitmap =
      model()->GetPopupRichSuggestionBitmapForKeyword(u"match_with_bitmap");
  ASSERT_TRUE(match_with_bitmap_bitmap);
  gfx::test::CheckColors(expected_bitmap.getColor(0, 0),
                         match_with_bitmap_bitmap->getColor(0, 0));
}

TEST_F(OmniboxEditModelPopupTest,
       MaybeGetPopupAccessibilityLabelForIPHSuggestion) {
  ACMatches matches;
  // Match 0: regular search match.
  matches.push_back(AutocompleteMatch(
      nullptr, 1000, false, omnibox::AutocompleteMatchType::kSearchSuggest));
  // Match 1: regular IPH tip.
  AutocompleteMatch regular_iph(
      nullptr, 900, false, omnibox::AutocompleteMatchType::kNullResultMessage);
  regular_iph.iph_type = IphType::kGemini;
  regular_iph.contents = u"Chrome Tip";
  matches.push_back(regular_iph);
  // Match 2: regular search match.
  matches.push_back(AutocompleteMatch(
      nullptr, 800, false, omnibox::AutocompleteMatchType::kSearchSuggest));
  // Match 3: IPH with link.
  AutocompleteMatch disclaimer_iph(
      nullptr, 700, false, omnibox::AutocompleteMatchType::kNullResultMessage);
  disclaimer_iph.iph_type = IphType::kGemini;
  disclaimer_iph.iph_link_url = GURL("chrome://settings");
  disclaimer_iph.contents = u"Disclaimer Text";
  matches.push_back(disclaimer_iph);
  // Match 4: regular search match.
  matches.push_back(AutocompleteMatch(
      nullptr, 600, false, omnibox::AutocompleteMatchType::kSearchSuggest));
  // Match 5: Second IPH with link.
  AutocompleteMatch settings_promo_iph(
      nullptr, 500, false, omnibox::AutocompleteMatchType::kNullResultMessage);
  settings_promo_iph.iph_type = IphType::kHistoryScopePromo;
  settings_promo_iph.iph_link_url = GURL("chrome://settings");
  settings_promo_iph.contents = u"Settings Promo Text";
  matches.push_back(settings_promo_iph);

  auto* result = &AutocompleteControllerPublishedResult();
  result->AppendMatches(matches);

  // When selection is on match 0 (preceding regular IPH tip), it should append
  // the IPH accessibility label.
  model()->SetPopupSelection(OmniboxPopupSelection(0));
  EXPECT_FALSE(
      model()->MaybeGetPopupAccessibilityLabelForIPHSuggestion().empty());

  // When selection is on match 2 (preceding IPH disclaimer), it should return
  // empty string so the disclaimer is not appended.
  model()->SetPopupSelection(OmniboxPopupSelection(2));
  EXPECT_TRUE(
      model()->MaybeGetPopupAccessibilityLabelForIPHSuggestion().empty());

  // When selection is on match 4 (preceding IPH settings promo), it should
  // return empty string so the promo is not appended.
  model()->SetPopupSelection(OmniboxPopupSelection(4));
  EXPECT_TRUE(
      model()->MaybeGetPopupAccessibilityLabelForIPHSuggestion().empty());
}

TEST_F(OmniboxEditModelPopupTest, AimPopupDisabled) {
  base::HistogramTester histogram_tester;

  EXPECT_CALL(*client(), IsAimPopupEnabled()).WillRepeatedly(Return(false));
  EXPECT_CALL(*client(), OpenUrl(_, _)).Times(1);

  model()->OpenAiMode(OmniboxEditModel::AimActivation::kKeyboard);

  histogram_tester.ExpectBucketCount(
      "Omnibox.AimEntrypoint.Activated.ViaKeyboard", true, 1);
  histogram_tester.ExpectBucketCount(
      "Omnibox.AimEntrypoint.Activated.UserTextPresent", false, 1);
}

TEST_F(OmniboxEditModelPopupTest, AimPopupEnabledNavigationFallback) {
  base::HistogramTester histogram_tester;

  EXPECT_CALL(*client(), IsAimPopupEnabled()).WillRepeatedly(Return(true));
  EXPECT_CALL(*client(), OpenUrl(_, _)).Times(1);

  model()->SetUserText(u"query");  // User input in progress.

  model()->OpenAiMode(OmniboxEditModel::AimActivation::kKeyboard);

  histogram_tester.ExpectBucketCount(
      "Omnibox.AimEntrypoint.Activated.ViaKeyboard", true, 1);
  histogram_tester.ExpectBucketCount(
      "Omnibox.AimEntrypoint.Activated.UserTextPresent", true, 1);
}

TEST_F(OmniboxEditModelPopupTest, AimPopupEnabledPopupOpened) {
  base::HistogramTester histogram_tester;

  EXPECT_CALL(*client(), IsAimPopupEnabled()).WillRepeatedly(Return(true));
  EXPECT_CALL(*client(), OpenUrl(_, _)).Times(0);

  model()->OpenAiMode(OmniboxEditModel::AimActivation::kContextMenu);

  EXPECT_EQ(OmniboxPopupState::kAim,
            controller()->popup_state_manager()->popup_state());

  histogram_tester.ExpectBucketCount(
      "Omnibox.AimEntrypoint.Activated.ViaKeyboard", false, 1);
  histogram_tester.ExpectBucketCount(
      "Omnibox.AimEntrypoint.Activated.UserTextPresent", false, 1);
}

// The AI Mode button opens the compose box in AI Mode; the "+" menu doesn't,
// even right after the button.
TEST_F(OmniboxEditModelPopupTest, AiModeButtonEntersAimMode) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {omnibox::kDynamicAimFulfillment, omnibox::kDynamicAimFulfillmentOmnibox},
      {});
  EXPECT_CALL(*client(), IsAimPopupEnabled()).WillRepeatedly(Return(true));

  model()->OpenAiMode(OmniboxEditModel::AimActivation::kClickOrGesture);
  EXPECT_TRUE(model()->enter_aim_mode());

  model()->OpenAiMode(OmniboxEditModel::AimActivation::kContextMenu);
  EXPECT_FALSE(model()->enter_aim_mode());
}

TEST_F(OmniboxEditModelPopupTest,
       AiModeButtonWithoutDynamicAimFulfillmentDoesNotEnterAimMode) {
  EXPECT_CALL(*client(), IsAimPopupEnabled()).WillRepeatedly(Return(true));

  model()->OpenAiMode(OmniboxEditModel::AimActivation::kClickOrGesture);
  EXPECT_FALSE(model()->enter_aim_mode());
}

TEST_F(OmniboxEditModelPopupTest, RecordAiModeMetrics_ThirdParty) {
  auto* service = client()->GetAiModeButtonService();
  EXPECT_CALL(*client(), IsAimPopupEnabled()).WillRepeatedly(Return(true));
  EXPECT_CALL(*client(), OpenUrl(_, _)).WillRepeatedly(Return());

  // Test google config.
  {
    AiModeButtonUiConfig google_config(
        SearchEngineType::SEARCH_ENGINE_GOOGLE, u"AI Mode", u"Google",
        /*favicon_url=*/"", /*navigation_url=*/"",
        /*navigation_url_empty=*/"");
    service->current_ui_config_ = google_config;

    base::HistogramTester histogram_tester;
    model()->RecordAiModeMetrics(u"",
                                 OmniboxEditModel::AimActivation::kKeyboard);

    // Verify base metrics are recorded.
    histogram_tester.ExpectBucketCount(
        "Omnibox.AimEntrypoint.Activated.ViaKeyboard", true, 1);
    histogram_tester.ExpectBucketCount(
        "Omnibox.AimEntrypoint.Activated.UserTextPresent", false, 1);
    histogram_tester.ExpectBucketCount("Omnibox.AimEntrypoint.Shown", false, 1);
    histogram_tester.ExpectBucketCount(
        "Omnibox.AimEntrypoint.Shown.ByPageContext.OTHER", false, 1);

    // Verify Google sliced metrics are recorded.
    histogram_tester.ExpectBucketCount(
        "Omnibox.AimEntrypoint.Activated.ViaKeyboard.google", true, 1);
    histogram_tester.ExpectBucketCount(
        "Omnibox.AimEntrypoint.Activated.UserTextPresent.google", false, 1);
    histogram_tester.ExpectBucketCount("Omnibox.AimEntrypoint.Shown.google",
                                       false, 1);
    histogram_tester.ExpectBucketCount(
        "Omnibox.AimEntrypoint.Shown.ByPageContext.OTHER.google", false, 1);

    // Verify 3P sliced metrics are NOT recorded.
    histogram_tester.ExpectTotalCount(
        "Omnibox.AimEntrypoint.Activated.ViaKeyboard.3p", 0);
    histogram_tester.ExpectTotalCount(
        "Omnibox.AimEntrypoint.Activated.UserTextPresent.3p", 0);
    histogram_tester.ExpectTotalCount("Omnibox.AimEntrypoint.Shown.3p", 0);
    histogram_tester.ExpectTotalCount(
        "Omnibox.AimEntrypoint.Shown.ByPageContext.OTHER.3p", 0);
  }

  // Test 3P config.
  {
    AiModeButtonUiConfig third_party_config(
        SearchEngineType::SEARCH_ENGINE_YAHOO, u"Yahoo AI", u"Yahoo",
        /*favicon_url=*/"", /*navigation_url=*/"",
        /*navigation_url_empty=*/"");
    service->current_ui_config_ = third_party_config;

    base::HistogramTester histogram_tester;
    model()->RecordAiModeMetrics(u"",
                                 OmniboxEditModel::AimActivation::kKeyboard);

    // Verify base metrics are recorded.
    histogram_tester.ExpectBucketCount(
        "Omnibox.AimEntrypoint.Activated.ViaKeyboard", true, 1);
    histogram_tester.ExpectBucketCount(
        "Omnibox.AimEntrypoint.Activated.UserTextPresent", false, 1);
    histogram_tester.ExpectBucketCount("Omnibox.AimEntrypoint.Shown", false, 1);
    histogram_tester.ExpectBucketCount(
        "Omnibox.AimEntrypoint.Shown.ByPageContext.OTHER", false, 1);

    // Verify Google sliced metrics are recorded.
    histogram_tester.ExpectBucketCount(
        "Omnibox.AimEntrypoint.Activated.ViaKeyboard.3p", true, 1);
    histogram_tester.ExpectBucketCount(
        "Omnibox.AimEntrypoint.Activated.UserTextPresent.3p", false, 1);
    histogram_tester.ExpectBucketCount("Omnibox.AimEntrypoint.Shown.3p", false,
                                       1);
    histogram_tester.ExpectBucketCount(
        "Omnibox.AimEntrypoint.Shown.ByPageContext.OTHER.3p", false, 1);

    // Verify 3P sliced metrics are NOT recorded.
    histogram_tester.ExpectTotalCount(
        "Omnibox.AimEntrypoint.Activated.ViaKeyboard.google", 0);
    histogram_tester.ExpectTotalCount(
        "Omnibox.AimEntrypoint.Activated.UserTextPresent.google", 0);
    histogram_tester.ExpectTotalCount("Omnibox.AimEntrypoint.Shown.google", 0);
    histogram_tester.ExpectTotalCount(
        "Omnibox.AimEntrypoint.Shown.ByPageContext.OTHER.google", 0);
  }
}

TEST_F(OmniboxEditModelPopupTest, AimPopupEnabled_ForcedNavigationDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(omnibox::kAiModeEntryPointAlwaysNavigates);

  EXPECT_CALL(*client(), IsAimPopupEnabled()).WillRepeatedly(Return(true));
  EXPECT_CALL(*client(), OpenUrl(_, _)).Times(0);

  controller()->popup_state_manager()->SetPopupState(OmniboxPopupState::kNone);
  model()->OpenAiMode(OmniboxEditModel::AimActivation::kContextMenu);

  EXPECT_EQ(OmniboxPopupState::kAim,
            controller()->popup_state_manager()->popup_state());

  controller()->popup_state_manager()->SetPopupState(OmniboxPopupState::kNone);
  model()->OpenAiMode(OmniboxEditModel::AimActivation::kKeyboard);

  EXPECT_EQ(OmniboxPopupState::kAim,
            controller()->popup_state_manager()->popup_state());
}

TEST_F(OmniboxEditModelPopupTest, AimPopupEnabled_ForcedNavigationEnabled) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(omnibox::kAiModeEntryPointAlwaysNavigates);
  controller()->popup_state_manager()->SetPopupState(OmniboxPopupState::kNone);

  EXPECT_CALL(*client(), IsAimPopupEnabled()).WillRepeatedly(Return(true));
  EXPECT_CALL(*client(), OpenUrl(_, _)).Times(1);

  model()->SetUserText(u"query");
  model()->OpenAiMode(OmniboxEditModel::AimActivation::kKeyboard);

  EXPECT_EQ(OmniboxPopupState::kNone,
            controller()->popup_state_manager()->popup_state());

  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualSearch.UserAction.SubmitQueryV2.WithoutContext."
                "Omnibox"),
            1);
  histogram_tester.ExpectUniqueSample(
      "ContextualSearch.UserAction.SubmitQueryV2.Omnibox",
      contextual_search::ContextualSearchContextState::kWithoutContext, 1);

  testing::Mock::VerifyAndClearExpectations(client());
  EXPECT_CALL(*client(), IsAimPopupEnabled()).WillRepeatedly(Return(true));
  EXPECT_CALL(*client(), OpenUrl(_, _)).Times(0);

  model()->OpenAiMode(OmniboxEditModel::AimActivation::kContextMenu);

  EXPECT_EQ(OmniboxPopupState::kAim,
            controller()->popup_state_manager()->popup_state());
}

TEST_F(OmniboxEditModelPopupTest, AiModeButtonClickNtpOmnibox) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  client()->location_bar_model()->set_page_classification(
      metrics::OmniboxEventProto::INSTANT_NTP_WITH_OMNIBOX_AS_STARTING_FOCUS);

  EXPECT_CALL(*client(), IsAimPopupEnabled()).WillRepeatedly(Return(true));
  EXPECT_CALL(*client(), OpenUrl(_, _)).Times(0);

  model()->OpenAiMode(OmniboxEditModel::AimActivation::kClickOrGesture);

  EXPECT_EQ(OmniboxPopupState::kAim,
            controller()->popup_state_manager()->popup_state());

  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualSearch.AiModeButtonClick.NtpOmnibox"),
            1);
  histogram_tester.ExpectUniqueSample(
      "ContextualSearch.AiModeButtonClick.NtpOmnibox", true, 1);

  model()->OpenAiMode(OmniboxEditModel::AimActivation::kContextMenu);

  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualSearch.AiModeButtonClick.NtpOmnibox"),
            1);
  histogram_tester.ExpectUniqueSample(
      "ContextualSearch.AiModeButtonClick.NtpOmnibox", true, 1);
}

TEST_F(OmniboxEditModelPopupTest, AiModeButtonClickSrpOmnibox) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  client()->location_bar_model()->set_page_classification(
      metrics::OmniboxEventProto::
          SEARCH_RESULT_PAGE_NO_SEARCH_TERM_REPLACEMENT);

  EXPECT_CALL(*client(), IsAimPopupEnabled()).WillRepeatedly(Return(true));
  EXPECT_CALL(*client(), OpenUrl(_, _)).Times(0);

  model()->OpenAiMode(OmniboxEditModel::AimActivation::kKeyboard);

  EXPECT_EQ(OmniboxPopupState::kAim,
            controller()->popup_state_manager()->popup_state());

  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualSearch.AiModeButtonClick.SrpOmnibox"),
            1);
  histogram_tester.ExpectUniqueSample(
      "ContextualSearch.AiModeButtonClick.SrpOmnibox", true, 1);

  model()->OpenAiMode(OmniboxEditModel::AimActivation::kContextMenu);

  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualSearch.AiModeButtonClick.SrpOmnibox"),
            1);
  histogram_tester.ExpectUniqueSample(
      "ContextualSearch.AiModeButtonClick.SrpOmnibox", true, 1);
}

TEST_F(OmniboxEditModelPopupTest, AiModeButtonClickWebOmnibox) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  client()->location_bar_model()->set_page_classification(
      metrics::OmniboxEventProto::OTHER);

  EXPECT_CALL(*client(), IsAimPopupEnabled()).WillRepeatedly(Return(true));
  EXPECT_CALL(*client(), OpenUrl(_, _)).Times(0);

  model()->OpenAiMode(OmniboxEditModel::AimActivation::kKeyboard);

  EXPECT_EQ(OmniboxPopupState::kAim,
            controller()->popup_state_manager()->popup_state());

  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualSearch.AiModeButtonClick.WebOmnibox"),
            1);
  histogram_tester.ExpectUniqueSample(
      "ContextualSearch.AiModeButtonClick.WebOmnibox", true, 1);

  model()->OpenAiMode(OmniboxEditModel::AimActivation::kContextMenu);

  EXPECT_EQ(user_action_tester.GetActionCount(
                "ContextualSearch.AiModeButtonClick.WebOmnibox"),
            1);
  histogram_tester.ExpectUniqueSample(
      "ContextualSearch.AiModeButtonClick.WebOmnibox", true, 1);
}

// Test observer that clears results when OnContentsChanged is called,
// simulating how popup views can invalidate results when closing.
// This reproduces the crash in https://crbug.com/462736555.
class ResultClearingObserver : public OmniboxEditModel::Observer {
 public:
  explicit ResultClearingObserver(AutocompleteResult* result)
      : result_(result) {}

  void OnSelectionChanged(OmniboxPopupSelection,
                          OmniboxPopupSelection) override {}
  void OnMatchIconUpdated(size_t) override {}
  void OnContentsChanged() override {
    // Simulate what can happen when popup closes - clear results.
    // This invalidates any references to matches in the result.
    result_->Reset();
  }
  void OnCharTyped(base::TimeTicks timestamp) override {}

 private:
  raw_ptr<AutocompleteResult> result_;
};

// Regression test for https://crbug.com/462736555.
// Verifies that OnCurrentMatchChanged() does not crash when an observer
// clears the autocomplete results during the OnContentsChanged notification.
TEST_F(OmniboxEditModelPopupTest,
       OnCurrentMatchChangedDoesNotCrashWhenObserverClearsResults) {
  // Set up a match with additional_info (the field that triggers the crash).
  ACMatches matches;
  AutocompleteMatch match(nullptr, 1000, false,
                          omnibox::AutocompleteMatchType::kUrlWhatYouTyped);
  match.allowed_to_be_default_match = true;
  match.additional_info["key"] = "value";
  matches.push_back(match);

  auto* result = &AutocompleteControllerPublishedResult();
  AutocompleteInput input(u"test", metrics::OmniboxEventProto::NTP,
                          TestSchemeClassifier());
  result->AppendMatches(matches);
  result->SortAndCull(input, /*template_url_service=*/nullptr,
                      triggered_feature_service(), /*is_lens_active=*/false,
                      /*can_show_contextual_suggestions=*/false,
                      /*mia_enabled=*/false, /*is_incognito=*/false);

  // Add observer that clears results when notified.
  ResultClearingObserver observer(result);
  model()->AddObserver(&observer);

  // This should NOT crash even though the observer clears results.
  // Before the fix, this would crash with a use-after-free when copying
  // match.additional_info after OnPopupResultChanged() invalidated the match.
  model()->OnCurrentMatchChanged();

  model()->RemoveObserver(&observer);
}

// Verifies that `OnCurrentMatchChanged()` handles shrinking result sets
// correctly by resetting the popup selection *before* accessing the new
// matches. This prevents out-of-bounds access when the previous selection index
// is invalid for the new (smaller) result set. See https://crbug.com/468047546
// for more details.
TEST_F(OmniboxEditModelPopupTest,
       OnCurrentMatchChangedResetsSelectionBeforeAccessingMatches) {
  // 1. Start with 2 matches.
  ACMatches matches;
  AutocompleteMatch match1(nullptr, 1000, false,
                           omnibox::AutocompleteMatchType::kUrlWhatYouTyped);
  match1.allowed_to_be_default_match = true;
  matches.push_back(match1);
  AutocompleteMatch match2(nullptr, 500, false,
                           omnibox::AutocompleteMatchType::kSearchSuggest);
  matches.push_back(match2);

  auto* result = &AutocompleteControllerPublishedResult();
  AutocompleteInput input(u"test", metrics::OmniboxEventProto::NTP,
                          TestSchemeClassifier());
  result->AppendMatches(matches);
  result->SortAndCull(input, /*template_url_service=*/nullptr,
                      triggered_feature_service(), /*is_lens_active=*/false,
                      /*can_show_contextual_suggestions=*/false,
                      /*mia_enabled=*/false, /*is_incognito=*/false);

  // Ensure user input is in progress so OnChanged calls CurrentMatch() ->
  // GetInfoForCurrentText().
  model()->SetUserText(u"test");
  ASSERT_TRUE(model()->user_input_in_progress());

  // 2. Select the second match (index 1).
  model()->SetPopupSelection(
      OmniboxPopupSelection(1, OmniboxPopupSelection::LineState::kNormal));
  ASSERT_EQ(1u, model()->GetPopupSelection().line);

  // 3. Update the result set to have only 1 match.
  ACMatches new_matches;
  new_matches.push_back(match1);
  result->Reset();
  result->AppendMatches(new_matches);
  result->SortAndCull(input, /*template_url_service=*/nullptr,
                      triggered_feature_service(), /*is_lens_active=*/false,
                      /*can_show_contextual_suggestions=*/false,
                      /*mia_enabled=*/false, /*is_incognito=*/false);

  // 4. Call OnCurrentMatchChanged.
  // If the selection isn't reset first, this will try to access index 1 on a
  // size 1 result, causing a crash.
  model()->OnCurrentMatchChanged();

  // 5. Verify selection was reset to 0.
  EXPECT_EQ(0u, model()->GetPopupSelection().line);
}

TEST_F(OmniboxEditModelPopupTest, OpenFeaturedSearchMatch) {
  // Populate the TemplateURLService with starter pack entries.
  std::vector<std::unique_ptr<TemplateURLData>> turls =
      template_url_starter_pack_data::GetStarterPackEngines();
  for (auto& starter_turl : turls) {
    controller()->client()->GetTemplateURLService()->Add(
        std::make_unique<TemplateURL>(std::move(*starter_turl)));
  }

  // Create a featured search match.
  AutocompleteMatch match(nullptr, 1000, false,
                          omnibox::AutocompleteMatchType::kStarterPack);
  match.keyword = u"@bookmarks";
  match.associated_keyword = u"@bookmarks";
  match.destination_url = GURL("chrome://bookmarks");

  ACMatches matches;
  matches.push_back(match);
  AutocompleteResult* result = &AutocompleteControllerPublishedResult();
  result->AppendMatches(matches);

  model()->OnPopupResultChanged();

  // Selecting the match with NORMAL state should enter keyword mode.
  model()->OpenSelection(
      OmniboxPopupSelection(0, OmniboxPopupSelection::LineState::kNormal));

  EXPECT_TRUE(model()->is_keyword_selected());
  EXPECT_EQ(u"@bookmarks", model()->keyword());
  EXPECT_FALSE(model()->is_keyword_hint());
}

TEST_F(OmniboxEditModelTest, NavigateToThirdPartyAiMode) {
  // Setup testing config.
  AiModeButtonUiConfig test_config(
      SearchEngineType::SEARCH_ENGINE_YAHOO, u"Yahoo AI", u"Yahoo",
      "https://url.com/favicon.ico", "https://url.com/search?p={searchTerms}",
      "https://url-empty.com");
  client()->GetAiModeButtonService()->current_ui_config_ = test_config;

  // Test with query.
  EXPECT_CALL(*client(), OpenUrl(GURL("https://url.com/search?p=query"),
                                 ui::mojom::WindowOpenDisposition::kCurrentTab))
      .Times(1);
  model()->NavigateToThirdPartyAiMode(u"query");

  // Test without query.
  EXPECT_CALL(*client(), OpenUrl(GURL("https://url-empty.com"),
                                 ui::mojom::WindowOpenDisposition::kCurrentTab))
      .Times(1);
  model()->NavigateToThirdPartyAiMode(u"");
}

class OmniboxEditModelContextualSearchTest : public testing::Test {
 public:
  OmniboxEditModelContextualSearchTest() = default;
  ~OmniboxEditModelContextualSearchTest() override = default;

  void SetUp() override {
    testing::Test::SetUp();
    profile_ = std::make_unique<TestingProfile>();

    // Create the ChromeOmniboxClient.
    auto omnibox_client = std::make_unique<ChromeOmniboxClient>(
        /*location_bar=*/nullptr, /*browser=*/nullptr, profile_.get());

    // Create the OmniboxController.
    controller_ =
        std::make_unique<OmniboxController>(std::move(omnibox_client));

    // Create the TestOmniboxEditModel.
    auto edit_model = std::make_unique<TestOmniboxEditModel>(
        controller_.get(), profile_->GetPrefs());
    model_ = edit_model.get();
    controller_->SetEditModelForTesting(std::move(edit_model));
  }

  void TearDown() override {
    model_ = nullptr;
    controller_.reset();
    profile_.reset();
    testing::Test::TearDown();
  }

  TestingProfile* profile() { return profile_.get(); }
  TestOmniboxEditModel* model() { return model_; }
  OmniboxController* controller() { return controller_.get(); }

 private:
  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<OmniboxController> controller_;
  raw_ptr<TestOmniboxEditModel> model_ = nullptr;
};

TEST_F(OmniboxEditModelContextualSearchTest,
       NavigateToAiModeWithSessionCreatesSearchUrl) {
  auto session_handle =
      std::make_unique<contextual_search::MockContextualSearchSessionHandle>();
  EXPECT_CALL(*session_handle, CreateSearchUrl(_, _)).Times(1);

  model()
      ->NavigateToAiModeWithContextualizerOnContextualizationCompleteForTesting(
          u"test query", ui::mojom::WindowOpenDisposition::kCurrentTab,
          session_handle->AsWeakPtr());
}

TEST_F(OmniboxEditModelContextualSearchTest,
       NavigateToAiModeWithNullSessionCreatesSessionHandleAndSearchUrl) {
  // Set the testing factory for ContextualSearchService.
  ContextualSearchServiceFactory::GetInstance()->SetTestingFactory(
      profile(), base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
        return std::make_unique<contextual_search::MockContextualSearchService>(
            /*identity_manager=*/nullptr,
            /*url_loader_factory=*/nullptr,
            /*template_url_service=*/nullptr,
            /*variations_client=*/nullptr, version_info::Channel::UNKNOWN,
            /*locale=*/"");
      }));

  auto* contextual_search_service =
      static_cast<contextual_search::MockContextualSearchService*>(
          ContextualSearchServiceFactory::GetForProfile(profile()));
  ASSERT_TRUE(contextual_search_service);

  auto session_handle =
      std::make_unique<contextual_search::MockContextualSearchSessionHandle>();
  auto* session_handle_ptr = session_handle.get();
  EXPECT_CALL(*session_handle_ptr, CreateSearchUrl(_, _)).Times(1);

  // When CreateSession is called, return our mock session handle.
  EXPECT_CALL(*contextual_search_service, CreateSession(_, _, _))
      .WillOnce(
          [&](std::unique_ptr<
                  contextual_search::ContextualSearchContextController::
                      ConfigParams> config_params,
              contextual_search::ContextualSearchSource source,
              std::optional<lens::LensOverlayInvocationSource>
                  invocation_source) { return std::move(session_handle); });

  // Call the complete callback with nullptr (as if no session handle exists
  // yet).
  model()
      ->NavigateToAiModeWithContextualizerOnContextualizationCompleteForTesting(
          u"test query", ui::mojom::WindowOpenDisposition::kCurrentTab,
          nullptr);
}

// Lazily creating the omnibox's session must start it, so that submissions
// are not logged as `QuerySubmittedWithoutSessionStart`. Repeated calls reuse
// the same session and must not start it again.
TEST_F(OmniboxEditModelContextualSearchTest,
       GetOrCreateContextualSearchSessionHandleStartsSessionOnce) {
  ContextualSearchServiceFactory::GetInstance()->SetTestingFactory(
      profile(), base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
        return std::make_unique<contextual_search::MockContextualSearchService>(
            /*identity_manager=*/nullptr,
            /*url_loader_factory=*/nullptr,
            /*template_url_service=*/nullptr,
            /*variations_client=*/nullptr, version_info::Channel::UNKNOWN,
            /*locale=*/"");
      }));

  auto* contextual_search_service =
      static_cast<contextual_search::MockContextualSearchService*>(
          ContextualSearchServiceFactory::GetForProfile(profile()));
  ASSERT_TRUE(contextual_search_service);

  auto session_handle =
      std::make_unique<contextual_search::MockContextualSearchSessionHandle>();
  auto* session_handle_ptr = session_handle.get();
  EXPECT_CALL(*session_handle_ptr, NotifySessionStarted()).Times(1);

  EXPECT_CALL(*contextual_search_service, CreateSession(_, _, _))
      .WillOnce([&](std::unique_ptr<
                        contextual_search::ContextualSearchContextController::
                            ConfigParams> config_params,
                    contextual_search::ContextualSearchSource source,
                    std::optional<lens::LensOverlayInvocationSource>
                        invocation_source) {
        EXPECT_EQ(source, contextual_search::ContextualSearchSource::kOmnibox);
        return std::move(session_handle);
      });

  auto* first_handle =
      model()->GetOrCreateContextualSearchSessionHandleForTesting(profile());
  EXPECT_EQ(first_handle, session_handle_ptr);

  // A second call must return the same session without starting it again.
  EXPECT_EQ(
      model()->GetOrCreateContextualSearchSessionHandleForTesting(profile()),
      session_handle_ptr);
}

TEST_F(OmniboxEditModelTest, OpenComposeboxForAskG) {
  EXPECT_NE(controller()->popup_state_manager()->popup_state(),
            OmniboxPopupState::kAim);

  model()->OpenComposeboxForAskG();

  EXPECT_EQ(controller()->popup_state_manager()->popup_state(),
            OmniboxPopupState::kAim);
}

TEST_F(OmniboxEditModelTest, OpenMatchWithActionPreservesPopupState) {
  class TestAimAction : public OmniboxAction {
   public:
    TestAimAction()
        : OmniboxAction(OmniboxAction::LabelStrings(), GURL()) {}
    void Execute(ExecutionContext& context) const override {
      context.client_->OpenComposeboxForAskG();
    }

   protected:
    ~TestAimAction() override = default;
  };

  AutocompleteMatch match(
      controller()->autocomplete_controller()->search_provider(), 1000, false,
      omnibox::AutocompleteMatchType::kSearchSuggest);
  match.takeover_action = base::MakeRefCounted<TestAimAction>();

  EXPECT_NE(controller()->popup_state_manager()->popup_state(),
            OmniboxPopupState::kAim);

  model()->OnSetFocus(false);
  model()->OpenMatchForTesting(match,
                               ui::mojom::WindowOpenDisposition::kCurrentTab,
                               GURL(), std::u16string(),
                               /*index=*/0, base::TimeTicks::Now());

  EXPECT_EQ(controller()->popup_state_manager()->popup_state(),
            OmniboxPopupState::kAim);
}

TEST_F(OmniboxEditModelPopupTest, OnSpacePressed_FeaturedAgentExtension) {
  base::test::ScopedFeatureList features(
      omnibox::kFeaturedAgentExtensionSearch);
  auto* provider_client = static_cast<FakeAutocompleteProviderClient*>(
      controller()->autocomplete_controller()->autocomplete_provider_client());
  provider_client->set_enabled_agent_extensions({"ext_plain", "ext_at"});
  auto register_extensions = [](TemplateURLService* turl_service) {
    turl_service->Load();
    const base::Time install_time = base::Time::FromSecondsSinceUnixEpoch(100);
    turl_service->RegisterExtensionControlledTURL(
        "ext_plain", "My Agent", "myagent",
        "chrome-extension://ext_plain/?q={searchTerms}", install_time,
        /*unscoped_mode_allowed=*/false, /*is_agent_extension=*/true);
    turl_service->RegisterExtensionControlledTURL(
        "ext_at", "At Agent", "@atagent",
        "chrome-extension://ext_at/?q={searchTerms}", install_time,
        /*unscoped_mode_allowed=*/false, /*is_agent_extension=*/true);
  };
  // `TestOmniboxClient` and `FakeAutocompleteProviderClient` hold distinct
  // `TemplateURLService` instances in this fixture.
  register_extensions(client()->GetTemplateURLService());
  register_extensions(provider_client->GetTemplateURLService());

  auto type_and_start = [&](const std::u16string& text) {
    view_->SetWindowTextAndCaretPos(text, text.length(), /*update_popup=*/false,
                                    /*notify_text_changed=*/false);
    model()->SetUserText(text);
    model()->StartAutocomplete(/*prevent_inline_autocomplete=*/false);
  };

  // Partial prefix should not trigger keyword mode on Space.
  type_and_start(u"@my");
  EXPECT_FALSE(model()->OnSpacePressed());
  EXPECT_FALSE(model()->is_keyword_selected());

  // Exact '@'-scoped plain keyword (case-insensitive) enters keyword mode for
  // the '@'-prefixed companion keyword on Space, and ClearKeyword() restores
  // the '@' prefix (both State 3 Space and State 4 Tab).
  type_and_start(u"@MYAGENT");
  EXPECT_TRUE(model()->OnSpacePressed());
  EXPECT_TRUE(model()->is_keyword_selected());
  EXPECT_EQ(model()->keyword(), u"@myagent");
  model()->ClearKeyword();
  EXPECT_FALSE(model()->is_keyword_selected());
  EXPECT_EQ(view_->GetText(), u"@myagent ");

  auto find_featured_line = [&](const std::u16string& fill) {
    const AutocompleteResult& result =
        controller()->autocomplete_controller()->result();
    for (size_t i = 0; i < result.size(); ++i) {
      if (AutocompleteMatch::IsFeaturedSearchType(result.match_at(i).type) &&
          result.match_at(i).fill_into_edit == fill) {
        return i;
      }
    }
    return OmniboxPopupSelection::kNoMatch;
  };

  type_and_start(u"@myagent");
  const size_t myagent_line = find_featured_line(u"@myagent");
  ASSERT_NE(myagent_line, OmniboxPopupSelection::kNoMatch);
  model()->OpenSelection(OmniboxPopupSelection(myagent_line));
  EXPECT_TRUE(model()->is_keyword_selected());
  EXPECT_EQ(model()->keyword(), u"@myagent");
  model()->ClearKeyword();
  EXPECT_FALSE(model()->is_keyword_selected());
  EXPECT_EQ(view_->GetText(), u"@myagent");

  // Exact '@'-prefixed keyword enters keyword mode when enabled, and rejects
  // activation if agent eligibility is revoked or extension is unloaded before
  // Space or OpenSelection.
  type_and_start(u"@atagent");
  EXPECT_TRUE(model()->OnSpacePressed());
  EXPECT_TRUE(model()->is_keyword_selected());
  EXPECT_EQ(model()->keyword(), u"@atagent");
  model()->ClearKeyword();
  EXPECT_EQ(view_->GetText(), u"@atagent ");

  type_and_start(u"@atagent");
  provider_client->set_enabled_agent_extensions({});
  EXPECT_FALSE(model()->OnSpacePressed());
  EXPECT_FALSE(model()->is_keyword_selected());

  // OpenSelection() on a stale featured agent extension row must not enter
  // keyword mode or leave popup_selection_ in kKeywordMode after revocation.
  const size_t atagent_line = find_featured_line(u"@atagent");
  ASSERT_NE(atagent_line, OmniboxPopupSelection::kNoMatch);
  model()->OpenSelection(OmniboxPopupSelection(atagent_line));
  EXPECT_FALSE(model()->is_keyword_selected());
  EXPECT_NE(model()->GetPopupSelection().state,
            OmniboxPopupSelection::LineState::kKeywordMode);

  // Unloading the extension completely before OpenSelection() must also bail
  // cleanly without crashing on DCHECK(!keyword_.empty()).
  client()->GetTemplateURLService()->RemoveExtensionControlledTURL(
      "ext_at", TemplateURL::OMNIBOX_API_EXTENSION);
  provider_client->GetTemplateURLService()->RemoveExtensionControlledTURL(
      "ext_at", TemplateURL::OMNIBOX_API_EXTENSION);
  model()->OpenSelection(OmniboxPopupSelection(atagent_line));
  EXPECT_FALSE(model()->is_keyword_selected());
  EXPECT_NE(model()->GetPopupSelection().state,
            OmniboxPopupSelection::LineState::kKeywordMode);
}
