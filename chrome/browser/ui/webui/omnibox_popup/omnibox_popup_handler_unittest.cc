// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_handler.h"

#include <memory>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "chrome/browser/autocomplete/autocomplete_classifier_factory.h"
#include "chrome/browser/autocomplete/chrome_autocomplete_scheme_classifier.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/omnibox/chrome_omnibox_client.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/omnibox/test_omnibox_view.h"
#include "chrome/browser/ui/views/omnibox/test_location_bar.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_ui.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_web_contents_helper.h"
#include "chrome/browser/ui/webui/searchbox/searchbox_test_utils.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_web_ui_controller_test_support.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/omnibox/browser/autocomplete_controller.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "components/omnibox/browser/fake_autocomplete_provider_client.h"
#include "components/omnibox/browser/mock_aim_eligibility_service.h"
#include "components/omnibox/browser/omnibox_popup_selection.h"
#include "components/omnibox/browser/omnibox_pref_names.h"
#include "components/omnibox/browser/omnibox_prefs.h"
#include "components/omnibox/browser/test_location_bar_model.h"
#include "components/omnibox/browser/test_omnibox_client.h"
#include "components/prefs/testing_pref_service.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_service.h"
#include "components/security_state/core/security_state.h"
#include "components/variations/scoped_variations_ids_provider.h"
#include "content/public/test/test_web_ui.h"
#include "mojo/public/cpp/test_support/fake_message_dispatch_context.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "net/cert/cert_status_flags.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/test/test_clipboard.h"
#include "ui/base/interaction/element_test_util.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/models/menu_model.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/range/range.h"
#include "url/gurl.h"

namespace {

class OmniboxPopupHandlerTest : public ChromeRenderViewHostTestHarness {
 public:
  OmniboxPopupHandlerTest() = default;
  ~OmniboxPopupHandlerTest() override = default;

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    ui::TestClipboard::CreateForCurrentThread();
    web_ui_.set_web_contents(web_contents());
    omnibox_popup_ui_ = std::make_unique<OmniboxPopupUI>(&web_ui_);
    handler_ = std::make_unique<OmniboxPopupHandler>(
        mojo::PendingReceiver<omnibox_popup::mojom::PageHandler>(),
        page_.BindAndGetRemote(), web_contents(),
        /*controller=*/nullptr);
    embedder_ = std::make_unique<TestEmbedder>();
    handler_->set_embedder(embedder_->GetWeakPtr());
    page_.FlushForTesting();
  }

  void TearDown() override {
    handler_.reset();
    omnibox_popup_ui_.reset();
    ui::Clipboard::DestroyClipboardForCurrentThread();
    ChromeRenderViewHostTestHarness::TearDown();
  }

 protected:
  variations::test::ScopedVariationsIdsProvider scoped_variations_ids_provider_{
      variations::VariationsIdsProvider::Mode::kUseSignedInState};
  content::TestWebUI web_ui_;
  std::unique_ptr<OmniboxPopupUI> omnibox_popup_ui_;
  testing::NiceMock<MockOmniboxPopupPage> page_;
  std::unique_ptr<TestEmbedder> embedder_;
  std::unique_ptr<OmniboxPopupHandler> handler_;
};

TEST_F(OmniboxPopupHandlerTest, OnShow) {
  EXPECT_CALL(page_, OnShow());
  handler_->OnShow();
  page_.FlushForTesting();
}

TEST_F(OmniboxPopupHandlerTest, SetFocus) {
  EXPECT_CALL(page_, SetFocus(true, false, false, false));
  handler_->SetFocus(true);
  page_.FlushForTesting();
}

TEST_F(OmniboxPopupHandlerTest, SetFocusWithQueryZps) {
  EXPECT_CALL(page_, SetFocus(true, true, false, false));
  handler_->SetFocus(true, /*query_zps=*/true);
  page_.FlushForTesting();
}

TEST_F(OmniboxPopupHandlerTest, SetFocusWithSelectAll) {
  EXPECT_CALL(page_, SetFocus(true, true, true, false));
  handler_->SetFocus(true, /*query_zps=*/true, /*select_all=*/true);
  page_.FlushForTesting();
}

TEST_F(OmniboxPopupHandlerTest, SetFocusWithShowFullUrl) {
  EXPECT_CALL(page_, SetFocus(true, true, true, true));
  handler_->SetFocus(true, /*query_zps=*/true, /*select_all=*/true,
                     /*show_full_url=*/true);
  page_.FlushForTesting();
}

TEST_F(OmniboxPopupHandlerTest, SetFocusWithoutQueryZps) {
  EXPECT_CALL(page_, SetFocus(false, false, false, false));
  handler_->SetFocus(false, /*query_zps=*/false);
  page_.FlushForTesting();
}

TEST_F(OmniboxPopupHandlerTest, ClearPopup) {
  EXPECT_CALL(page_, ClearPopup(testing::_))
      .WillOnce([](omnibox_popup::mojom::Page::ClearPopupCallback callback) {
        std::move(callback).Run();
      });
  base::test::TestFuture<void> future;
  handler_->ClearPopup(future.GetCallback());
  page_.FlushForTesting();
  EXPECT_TRUE(future.Wait());
}

TEST_F(OmniboxPopupHandlerTest, ShowContextMenu) {
  handler_->ShowContextMenu(gfx::Point());
  EXPECT_TRUE(embedder_->context_menu_shown());
}

// Tests `ExecuteContextMenuAction()` under
// `kWebUIOmniboxPopupWebUIContextMenu`.
TEST_F(OmniboxPopupHandlerTest, ExecuteContextMenuActionForwardsToHelper) {
  base::test::ScopedFeatureList feature_list(
      omnibox::kWebUIOmniboxPopupWebUIContextMenu);
  OmniboxPopupWebContentsHelper::CreateForWebContents(web_contents());
  std::vector<omnibox_popup::mojom::ContextMenuActionPtr> actions;
  OmniboxPopupWebContentsHelper::FromWebContents(web_contents())
      ->set_context_menu_action_callback(base::BindLambdaForTesting(
          [&](omnibox_popup::mojom::ContextMenuActionPtr action) {
            actions.push_back(std::move(action));
          }));

  handler_->ExecuteContextMenuAction(
      omnibox_popup::mojom::ContextMenuAction::NewTool(
          omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH));
  handler_->ExecuteContextMenuAction(
      omnibox_popup::mojom::ContextMenuAction::NewModel(
          omnibox::ModelMode::MODEL_MODE_GEMINI_PRO));

  ASSERT_EQ(actions.size(), 2u);
  ASSERT_TRUE(actions[0]->is_tool());
  EXPECT_EQ(actions[0]->get_tool(), omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  ASSERT_TRUE(actions[1]->is_model());
  EXPECT_EQ(actions[1]->get_model(), omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
}

TEST_F(OmniboxPopupHandlerTest, ExecuteContextMenuActionWithoutCallback) {
  base::test::ScopedFeatureList feature_list(
      omnibox::kWebUIOmniboxPopupWebUIContextMenu);
  OmniboxPopupWebContentsHelper::CreateForWebContents(web_contents());
  // Must not crash.
  handler_->ExecuteContextMenuAction(
      omnibox_popup::mojom::ContextMenuAction::NewInputType(
          omnibox::InputType::INPUT_TYPE_LENS_IMAGE));
}

TEST_F(OmniboxPopupHandlerTest,
       ExecuteContextMenuActionRejectedWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      omnibox::kWebUIOmniboxPopupWebUIContextMenu);
  OmniboxPopupWebContentsHelper::CreateForWebContents(web_contents());
  bool called = false;
  OmniboxPopupWebContentsHelper::FromWebContents(web_contents())
      ->set_context_menu_action_callback(base::BindLambdaForTesting(
          [&](omnibox_popup::mojom::ContextMenuActionPtr) { called = true; }));

  mojo::FakeMessageDispatchContext fake_dispatch_context;
  mojo::test::BadMessageObserver bad_message_observer;
  handler_->ExecuteContextMenuAction(
      omnibox_popup::mojom::ContextMenuAction::NewInputType(
          omnibox::InputType::INPUT_TYPE_LENS_IMAGE));

  EXPECT_FALSE(called);
  EXPECT_TRUE(bad_message_observer.got_bad_message());
}

TEST_F(OmniboxPopupHandlerTest, ExecuteContextMenuActionRejectsNegativeKeys) {
  base::test::ScopedFeatureList feature_list(
      omnibox::kWebUIOmniboxPopupWebUIContextMenu);
  OmniboxPopupWebContentsHelper::CreateForWebContents(web_contents());
  bool called = false;
  OmniboxPopupWebContentsHelper::FromWebContents(web_contents())
      ->set_context_menu_action_callback(base::BindLambdaForTesting(
          [&](omnibox_popup::mojom::ContextMenuActionPtr) { called = true; }));

  {
    mojo::FakeMessageDispatchContext fake_dispatch_context;
    mojo::test::BadMessageObserver bad_message_observer;
    handler_->ExecuteContextMenuAction(
        omnibox_popup::mojom::ContextMenuAction::NewTool(-1));
    EXPECT_TRUE(bad_message_observer.got_bad_message());
  }
  {
    mojo::FakeMessageDispatchContext fake_dispatch_context;
    mojo::test::BadMessageObserver bad_message_observer;
    handler_->ExecuteContextMenuAction(
        omnibox_popup::mojom::ContextMenuAction::NewModel(-1));
    EXPECT_TRUE(bad_message_observer.got_bad_message());
  }
  EXPECT_FALSE(called);
}

TEST_F(OmniboxPopupHandlerTest, SetInputState) {
  std::string test_text = "test input";
  gfx::Range test_selection(1, 5);
  std::string full_url = "test.com";
  std::string permanent_display_text = "permanent.com";
  bool show_full_url = true;
  omnibox_popup::mojom::MatchesUpdate matches_update =
      omnibox_popup::mojom::MatchesUpdate::kPreserveMatches;
  EXPECT_CALL(page_, SetInputState(testing::_))
      .WillOnce([&](omnibox_popup::mojom::OmniboxInputStatePtr state) {
        EXPECT_EQ(state->text, test_text);
        EXPECT_EQ(state->selection, test_selection);
        EXPECT_TRUE(state->user_input_in_progress);
        EXPECT_EQ(state->full_url, full_url);
        EXPECT_TRUE(state->is_focused);
        EXPECT_EQ(state->permanent_display_text, permanent_display_text);
        EXPECT_TRUE(state->show_full_url);
        EXPECT_EQ(state->matches_update, matches_update);
        EXPECT_TRUE(state->is_tab_switch);
        EXPECT_TRUE(state->url_emphasis);
        EXPECT_TRUE(state->unelided_url_emphasis);
        EXPECT_TRUE(state->prefers_url_input);
        // The handler has no `OmniboxController` to get the page's URL from.
        EXPECT_TRUE(state->drag_url.is_empty());
      });
  handler_->SetInputState(test_text, test_selection,
                          /*user_input_in_progress=*/true, full_url,
                          /*is_focused=*/true, permanent_display_text,
                          show_full_url, matches_update,
                          /*keyword_model=*/nullptr,
                          /*is_tab_switch=*/true);
  page_.FlushForTesting();
}

TEST_F(OmniboxPopupHandlerTest, OnInputLocaleChanged) {
  EXPECT_CALL(page_, SetPrefersUrlInput(true));
  handler_->OnInputLocaleChanged();
  page_.FlushForTesting();
}

TEST_F(OmniboxPopupHandlerTest, SetScreenOriginSendsOnlyChanges) {
  testing::InSequence sequence;
  EXPECT_CALL(page_, SetScreenOrigin(gfx::Point(0, 0)));
  EXPECT_CALL(page_, SetScreenOrigin(gfx::Point(-100, 20)));
  // An initial (0, 0) origin is still sent, not treated as unset.
  handler_->SetScreenOrigin(gfx::Point(0, 0));
  // The page already has this origin.
  handler_->SetScreenOrigin(gfx::Point(0, 0));
  handler_->SetScreenOrigin(gfx::Point(-100, 20));
  page_.FlushForTesting();
}

// Sends an input state with `latency_journey` and returns the journey that
// the page received with it.
omnibox_popup::mojom::LatencyJourneyPtr SendInputStateWithLatencyJourney(
    OmniboxPopupHandler& handler,
    testing::NiceMock<MockOmniboxPopupPage>& page,
    omnibox_popup::mojom::LatencyJourneyPtr latency_journey) {
  omnibox_popup::mojom::LatencyJourneyPtr received;
  EXPECT_CALL(page, SetInputState(testing::_))
      .WillOnce([&](omnibox_popup::mojom::OmniboxInputStatePtr state) {
        received = std::move(state->latency_journey);
      });
  handler.SetInputState("https://example.com/", gfx::Range(0, 20),
                        /*user_input_in_progress=*/false,
                        "https://example.com/", /*is_focused=*/true,
                        "example.com", /*show_full_url=*/false,
                        omnibox_popup::mojom::MatchesUpdate::kDefault,
                        /*keyword_model=*/nullptr, /*is_tab_switch=*/false,
                        std::move(latency_journey));
  page.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&page);
  return received;
}

TEST_F(OmniboxPopupHandlerTest, SetInputStateSendsLatencyJourney) {
  // Arrange
  const base::TimeTicks start_time = base::TimeTicks::Now();

  // Act
  const omnibox_popup::mojom::LatencyJourneyPtr received =
      SendInputStateWithLatencyJourney(
          *handler_, page_,
          omnibox_popup::mojom::LatencyJourney::New("Test.Histogram",
                                                    start_time));

  // Assert
  ASSERT_TRUE(received);
  EXPECT_EQ(received->histogram_name, "Test.Histogram");
  EXPECT_EQ(received->start_time, start_time);
}

TEST_F(OmniboxPopupHandlerTest, SetInputStateWithoutLatencyJourney) {
  // Act
  const omnibox_popup::mojom::LatencyJourneyPtr received =
      SendInputStateWithLatencyJourney(*handler_, page_, nullptr);

  // Assert
  EXPECT_FALSE(received);
}

TEST_F(OmniboxPopupHandlerTest, SyncsDefaultSearchProvider) {
  EXPECT_CALL(page_,
              SetDefaultSearchProvider(testing::_, testing::_, testing::_));
  handler_->OnTemplateURLServiceChanged();
  page_.FlushForTesting();

  EXPECT_CALL(page_,
              SetDefaultSearchProvider(testing::_, testing::_, testing::_));
  handler_->RequestInputState();
  page_.FlushForTesting();

  EXPECT_CALL(page_,
              SetDefaultSearchProvider(testing::_, testing::_, testing::_));
  handler_->NotifyDefaultSearchProviderChanged();
  page_.FlushForTesting();
}

// The handler is constructed without an `OmniboxController` in this fixture,
// so it observes no `TemplateURLService` and there is no DSE placeholder.
TEST_F(OmniboxPopupHandlerTest,
       SyncsNoPlaceholderWithoutDefaultSearchProvider) {
  EXPECT_CALL(
      page_, SetDefaultSearchProvider(
                 testing::_, omnibox_popup::mojom::PlaceholderType::kNone, ""));
  handler_->NotifyDefaultSearchProviderChanged();
  page_.FlushForTesting();
}

// The handler is constructed without an `OmniboxController` in this fixture,
// so there is no omnibox whose AIM hint could be shown.
TEST_F(OmniboxPopupHandlerTest, RequestsNoAimHintWithoutController) {
  base::test::TestFuture<const std::string&> hint;
  handler_->RequestAimHint(hint.GetCallback());
  EXPECT_EQ("", hint.Get());
}

// Only the full WebUI omnibox gets the AIM hint from the handler, which then
// records an impression of it.
TEST_F(OmniboxPopupHandlerTest, RequestsAimHintOnlyForFullWebUIOmnibox) {
  auto client = std::make_unique<TestOmniboxClient>();
  TestingPrefServiceSimple pref_service;
  omnibox::RegisterProfilePrefs(pref_service.registry());
  EXPECT_CALL(*client, GetPrefs())
      .WillRepeatedly(testing::Return(&pref_service));
  EXPECT_CALL(testing::Const(*client), GetPrefs())
      .WillRepeatedly(testing::Return(&pref_service));
  auto omnibox_controller =
      std::make_unique<OmniboxController>(std::move(client));
  auto test_omnibox_view =
      std::make_unique<TestOmniboxView>(omnibox_controller.get());
  omnibox_controller->edit_model()->set_view(test_omnibox_view.get());
  // Make AIM eligible and focus the omnibox, so that its placeholder is the
  // AIM hint.
  auto* provider_client = static_cast<FakeAutocompleteProviderClient*>(
      omnibox_controller->autocomplete_controller()
          ->autocomplete_provider_client());
  EXPECT_CALL(*provider_client->mock_aim_eligibility_service(), IsAimEligible())
      .WillRepeatedly(testing::Return(true));
  omnibox_controller->edit_model()->OnSetFocus(/*control_down=*/false);
  testing::NiceMock<MockOmniboxPopupPage> local_page;
  handler_ = std::make_unique<OmniboxPopupHandler>(
      mojo::PendingReceiver<omnibox_popup::mojom::PageHandler>(),
      local_page.BindAndGetRemote(), web_contents(), omnibox_controller.get());

  base::test::TestFuture<const std::string&> classic_omnibox_hint;
  handler_->RequestAimHint(classic_omnibox_hint.GetCallback());
  EXPECT_EQ("", classic_omnibox_hint.Get());
  EXPECT_EQ(0, pref_service.GetInteger(omnibox::kAimHintTotalImpressions));

  test_omnibox_view->set_is_full_webui_omnibox(true);
  base::test::TestFuture<const std::string&> hint;
  handler_->RequestAimHint(hint.GetCallback());
  EXPECT_EQ(u"\u21E5 Press tab then enter to ask AI Mode",
            base::UTF8ToUTF16(hint.Get()));
  EXPECT_EQ(1, pref_service.GetInteger(omnibox::kAimHintTotalImpressions));

  // Reset the handler to avoid dangling raw_ptr to the local
  // omnibox_controller.
  handler_.reset();
}

TEST_F(OmniboxPopupHandlerTest, SyncsDefaultSearchProviderPlaceholder) {
  auto omnibox_controller = std::make_unique<OmniboxController>(
      std::make_unique<TestOmniboxClient>());
  const TemplateURL* default_provider = omnibox_controller->client()
                                            ->GetTemplateURLService()
                                            ->GetDefaultSearchProvider();
  ASSERT_TRUE(default_provider);

  // The handler syncs the DSE placeholder type and search engine name on
  // construction. The AIM popup isn't enabled for the test profile, so it's
  // the "Search <search engine> or type a URL" placeholder.
  testing::NiceMock<MockOmniboxPopupPage> local_page;
  EXPECT_CALL(
      local_page,
      SetDefaultSearchProvider(
          testing::_, omnibox_popup::mojom::PlaceholderType::kSearchOrTypeUrl,
          base::UTF16ToUTF8(default_provider->short_name())));
  handler_ = std::make_unique<OmniboxPopupHandler>(
      mojo::PendingReceiver<omnibox_popup::mojom::PageHandler>(),
      local_page.BindAndGetRemote(), web_contents(), omnibox_controller.get());
  local_page.FlushForTesting();

  // Reset the handler to avoid dangling raw_ptr to the local
  // omnibox_controller.
  handler_.reset();
}

TEST_F(OmniboxPopupHandlerTest, OnSelectionChanged) {
  gfx::Range test_selection(1, 5);
  handler_->OnSelectionChanged(test_selection, 0, false);
  EXPECT_EQ(handler_->latest_selection(), test_selection);
}

TEST_F(OmniboxPopupHandlerTest, OnSelectionChangedSequenceGuard) {
  // Fresh handler has sequence number 0. A call with sequence 0 is accepted.
  gfx::Range selection1(1, 5);
  handler_->OnSelectionChanged(selection1, 0, false);
  EXPECT_EQ(handler_->latest_selection(), selection1);

  // `SetInputState increments the sequence number to 1.
  handler_->SetInputState("test", gfx::Range(0, 0),
                          /*user_input_in_progress=*/false, /*full_url=*/"",
                          /*is_focused=*/true, /*permanent_display_text=*/"",
                          /*show_full_url=*/false,
                          omnibox_popup::mojom::MatchesUpdate::kDefault,
                          /*keyword_model=*/nullptr, /*is_tab_switch=*/false);

  // A call with stale sequence number 0 should be discarded.
  gfx::Range selection2(2, 6);
  handler_->OnSelectionChanged(selection2, 0, false);
  EXPECT_EQ(handler_->latest_selection(), gfx::Range(0, 0));

  // A call with active sequence number 1 should be accepted.
  handler_->OnSelectionChanged(selection2, 1, false);
  EXPECT_EQ(handler_->latest_selection(), selection2);
}

TEST_F(OmniboxPopupHandlerTest, OnInputClearedSynchronicity) {
  auto omnibox_controller = std::make_unique<OmniboxController>(
      std::make_unique<TestOmniboxClient>());
  auto test_omnibox_view =
      std::make_unique<TestOmniboxView>(omnibox_controller.get());
  omnibox_controller->edit_model()->set_view(test_omnibox_view.get());

  testing::NiceMock<MockOmniboxPopupPage> local_page;

  // Re-initialize handler_ with the non-null controller
  handler_ = std::make_unique<OmniboxPopupHandler>(
      mojo::PendingReceiver<omnibox_popup::mojom::PageHandler>(),
      local_page.BindAndGetRemote(), web_contents(), omnibox_controller.get());

  // Set some user text to ensure it's not empty initially.
  omnibox_controller->edit_model()->SetUserText(u"some text");
  test_omnibox_view->SetWindowTextAndCaretPos(u"some text", 0, false, false);
  EXPECT_EQ(omnibox_controller->edit_model()->user_text(), u"some text");
  EXPECT_EQ(test_omnibox_view->GetText(), u"some text");

  // Action: Invoke handler_->OnInputCleared(0);
  handler_->OnInputCleared(0);

  // Expected Assertions:
  // Assert that edit_model()->user_text() is empty (u"").
  // Assert that edit_model()->view()->GetText() is empty (u"").
  EXPECT_EQ(omnibox_controller->edit_model()->user_text(), u"");
  EXPECT_EQ(test_omnibox_view->GetText(), u"");

  // Reset the handler to avoid dangling raw_ptr to the local
  // omnibox_controller.
  handler_.reset();
}

TEST_F(OmniboxPopupHandlerTest, OnInputClearedSequenceGuard) {
  auto omnibox_controller = std::make_unique<OmniboxController>(
      std::make_unique<TestOmniboxClient>());
  auto test_omnibox_view =
      std::make_unique<TestOmniboxView>(omnibox_controller.get());
  omnibox_controller->edit_model()->set_view(test_omnibox_view.get());
  testing::NiceMock<MockOmniboxPopupPage> local_page;
  handler_ = std::make_unique<OmniboxPopupHandler>(
      mojo::PendingReceiver<omnibox_popup::mojom::PageHandler>(),
      local_page.BindAndGetRemote(), web_contents(), omnibox_controller.get());

  handler_->SetInputState("test", gfx::Range(0, 0),
                          /*user_input_in_progress=*/false, /*full_url=*/"",
                          /*is_focused=*/true, /*permanent_display_text=*/"",
                          /*show_full_url=*/false,
                          omnibox_popup::mojom::MatchesUpdate::kDefault,
                          /*keyword_model=*/nullptr, /*is_tab_switch=*/false);
  omnibox_controller->edit_model()->SetUserText(u"some text");
  test_omnibox_view->SetWindowTextAndCaretPos(u"some text", 0, false, false);

  handler_->OnInputCleared(/*sequence_number=*/0);
  EXPECT_EQ(omnibox_controller->edit_model()->user_text(), u"some text");
  EXPECT_EQ(test_omnibox_view->GetText(), u"some text");

  handler_->OnInputCleared(/*sequence_number=*/1);
  EXPECT_EQ(omnibox_controller->edit_model()->user_text(), u"");
  EXPECT_EQ(test_omnibox_view->GetText(), u"");

  handler_.reset();
}

// Clearing a typed URL reruns autocomplete on empty text, dropping the stale
// match (even after Escape already stopped autocomplete) so Enter can't open
// it and the AI Mode button can show again.
TEST_F(OmniboxPopupHandlerTest, OnInputClearedDropsTypedMatch) {
  auto omnibox_controller = std::make_unique<OmniboxController>(
      std::make_unique<TestOmniboxClient>());
  auto test_omnibox_view =
      std::make_unique<TestOmniboxView>(omnibox_controller.get());
  OmniboxEditModel* model = omnibox_controller->edit_model();
  model->set_view(test_omnibox_view.get());
  testing::NiceMock<MockOmniboxPopupPage> local_page;
  handler_ = std::make_unique<OmniboxPopupHandler>(
      mojo::PendingReceiver<omnibox_popup::mojom::PageHandler>(),
      local_page.BindAndGetRemote(), web_contents(), omnibox_controller.get());

  test_omnibox_view->SetUserText(u"example.com");
  model->StartAutocomplete(/*prevent_inline_autocomplete=*/false);
  // Simulate closing the dropdown (e.g. pressing Escape) before clearing text.
  omnibox_controller->StopAutocomplete(/*clear_result=*/true);
  ASSERT_TRUE(model->CurrentMatch().destination_url.is_valid());
  ASSERT_FALSE(AutocompleteMatch::IsSearchType(model->CurrentMatch().type));

  handler_->OnInputCleared(/*sequence_number=*/0);

  EXPECT_TRUE(model->user_input_in_progress());
  EXPECT_EQ(std::u16string(), model->user_text());
  EXPECT_EQ(std::u16string(), test_omnibox_view->GetText());
  EXPECT_TRUE(
      omnibox_controller->autocomplete_controller()->input().text().empty());
  const AutocompleteMatch match = model->CurrentMatch();
  EXPECT_FALSE(match.destination_url.is_valid());
  EXPECT_TRUE(AutocompleteMatch::IsSearchType(match.type));

  handler_.reset();
}

// After clearing typed text, Ctrl+Enter doesn't open a ".com" URL built from
// the deleted input, even if `StopAutocomplete()` has not arrived yet.
TEST_F(OmniboxPopupHandlerTest, OnInputClearedPreventsCtrlEnterNavigation) {
  auto client = std::make_unique<TestOmniboxClient>();
  auto* client_ptr = client.get();
  auto omnibox_controller =
      std::make_unique<OmniboxController>(std::move(client));
  auto test_omnibox_view =
      std::make_unique<TestOmniboxView>(omnibox_controller.get());
  OmniboxEditModel* model = omnibox_controller->edit_model();
  model->set_view(test_omnibox_view.get());
  testing::NiceMock<MockOmniboxPopupPage> local_page;
  handler_ = std::make_unique<OmniboxPopupHandler>(
      mojo::PendingReceiver<omnibox_popup::mojom::PageHandler>(),
      local_page.BindAndGetRemote(), web_contents(), omnibox_controller.get());

  test_omnibox_view->SetUserText(u"google");
  model->StartAutocomplete(/*prevent_inline_autocomplete=*/false);

  handler_->OnInputCleared(/*sequence_number=*/0);

  EXPECT_TRUE(omnibox_controller->autocomplete_controller()->result().empty());
  EXPECT_CALL(*client_ptr, OnAutocompleteAccept(
                               testing::_, testing::_, testing::_, testing::_,
                               testing::_, testing::_, testing::_, testing::_,
                               testing::_, testing::_, testing::_))
      .Times(0);
  model->OpenSelection(
      OmniboxPopupSelection(OmniboxPopupSelection::kNoMatch,
                            OmniboxPopupSelection::LineState::kCtrlEnter));

  handler_.reset();
}

// Deleting the permanent text (when user input was not in progress) does not
// rerun non-ZPS autocomplete, preserving the zero-prefix input.
TEST_F(OmniboxPopupHandlerTest, OnInputClearedKeepsZeroSuggestInput) {
  auto omnibox_controller = std::make_unique<OmniboxController>(
      std::make_unique<TestOmniboxClient>());
  auto test_omnibox_view =
      std::make_unique<TestOmniboxView>(omnibox_controller.get());
  OmniboxEditModel* model = omnibox_controller->edit_model();
  model->set_view(test_omnibox_view.get());
  testing::NiceMock<MockOmniboxPopupPage> local_page;
  handler_ = std::make_unique<OmniboxPopupHandler>(
      mojo::PendingReceiver<omnibox_popup::mojom::PageHandler>(),
      local_page.BindAndGetRemote(), web_contents(), omnibox_controller.get());

  AutocompleteInput zps_input(u"example.com", metrics::OmniboxEventProto::OTHER,
                              ChromeAutocompleteSchemeClassifier(profile()));
  zps_input.set_focus_type(metrics::OmniboxFocusType::INTERACTION_FOCUS);
  model->SetAutocompleteInput(zps_input);
  omnibox_controller->StartAutocomplete(zps_input);
  ASSERT_FALSE(model->user_input_in_progress());
  ASSERT_TRUE(
      omnibox_controller->autocomplete_controller()->input().IsZeroSuggest());

  handler_->OnInputCleared(/*sequence_number=*/0);

  EXPECT_TRUE(model->user_input_in_progress());
  EXPECT_EQ(std::u16string(), model->user_text());
  EXPECT_TRUE(
      model->GetStateForTabSwitch()->autocomplete_input.IsZeroSuggest());
  EXPECT_TRUE(
      omnibox_controller->autocomplete_controller()->input().IsZeroSuggest());

  handler_.reset();
}

TEST_F(OmniboxPopupHandlerTest, RevertSequenceGuard) {
  auto omnibox_controller = std::make_unique<OmniboxController>(
      std::make_unique<TestOmniboxClient>());
  auto test_omnibox_view =
      std::make_unique<TestOmniboxView>(omnibox_controller.get());
  omnibox_controller->edit_model()->set_view(test_omnibox_view.get());
  testing::NiceMock<MockOmniboxPopupPage> local_page;
  handler_ = std::make_unique<OmniboxPopupHandler>(
      mojo::PendingReceiver<omnibox_popup::mojom::PageHandler>(),
      local_page.BindAndGetRemote(), web_contents(), omnibox_controller.get());

  handler_->SetInputState("test", gfx::Range(0, 0),
                          /*user_input_in_progress=*/false, /*full_url=*/"",
                          /*is_focused=*/true, /*permanent_display_text=*/"",
                          /*show_full_url=*/false,
                          omnibox_popup::mojom::MatchesUpdate::kDefault,
                          /*keyword_model=*/nullptr, /*is_tab_switch=*/false);
  omnibox_controller->edit_model()->SetUserText(u"draft text");

  handler_->Revert(/*sequence_number=*/0);
  EXPECT_EQ(omnibox_controller->edit_model()->user_text(), u"draft text");

  handler_->Revert(/*sequence_number=*/1);
  EXPECT_FALSE(omnibox_controller->edit_model()->user_input_in_progress());

  handler_.reset();
}

TEST_F(OmniboxPopupHandlerTest, OnPasteSequenceGuard) {
  auto client = std::make_unique<TestOmniboxClient>();
  auto pref_service = std::make_unique<TestingPrefServiceSimple>();
  omnibox::RegisterProfilePrefs(pref_service->registry());
  EXPECT_CALL(*client, GetPrefs())
      .WillRepeatedly(testing::Return(pref_service.get()));
  auto omnibox_controller =
      std::make_unique<OmniboxController>(std::move(client));
  auto test_omnibox_view =
      std::make_unique<TestOmniboxView>(omnibox_controller.get());
  omnibox_controller->edit_model()->set_view(test_omnibox_view.get());
  testing::NiceMock<MockOmniboxPopupPage> local_page;
  handler_ = std::make_unique<OmniboxPopupHandler>(
      mojo::PendingReceiver<omnibox_popup::mojom::PageHandler>(),
      local_page.BindAndGetRemote(), web_contents(), omnibox_controller.get());

  handler_->SetInputState("test", gfx::Range(0, 0),
                          /*user_input_in_progress=*/false, /*full_url=*/"",
                          /*is_focused=*/true, /*permanent_display_text=*/"",
                          /*show_full_url=*/false,
                          omnibox_popup::mojom::MatchesUpdate::kDefault,
                          /*keyword_model=*/nullptr, /*is_tab_switch=*/false);

  // A call with stale sequence number 0 should be discarded.
  handler_->OnPaste("pasted text", gfx::Range(11, 11), /*sequence_number=*/0);
  EXPECT_FALSE(omnibox_controller->edit_model()->user_input_in_progress());
  EXPECT_EQ(omnibox_controller->edit_model()->user_text(), u"");

  handler_.reset();
}

TEST_F(OmniboxPopupHandlerTest, OnPasteUpdatesEditModel) {
  base::HistogramTester histogram_tester;
  auto omnibox_controller = std::make_unique<OmniboxController>(
      std::make_unique<TestOmniboxClient>());
  auto mock_edit_model =
      std::make_unique<testing::NiceMock<MockOmniboxEditModel>>(
          omnibox_controller.get());
  auto* mock_edit_model_ptr = mock_edit_model.get();
  TestOmniboxView test_view(omnibox_controller.get());
  mock_edit_model_ptr->set_view(&test_view);
  omnibox_controller->SetEditModelForTesting(std::move(mock_edit_model));

  testing::NiceMock<MockOmniboxPopupPage> local_page;
  handler_ = std::make_unique<OmniboxPopupHandler>(
      mojo::PendingReceiver<omnibox_popup::mojom::PageHandler>(),
      local_page.BindAndGetRemote(), web_contents(), omnibox_controller.get());

  handler_->SetInputState("test", gfx::Range(0, 0),
                          /*user_input_in_progress=*/false, /*full_url=*/"",
                          /*is_focused=*/true, /*permanent_display_text=*/"",
                          /*show_full_url=*/false,
                          omnibox_popup::mojom::MatchesUpdate::kDefault,
                          /*keyword_model=*/nullptr, /*is_tab_switch=*/false);

  // OnPaste with valid sequence number 1 should:
  // 1. Invoke model->OnPaste() (recording Omnibox.Paste histogram).
  // 2. Invoke model->OnAfterPossibleChange() with appropriate state changes.
  // 3. Invoke model->OnChanged() when something changed.
  EXPECT_CALL(*mock_edit_model_ptr, OnPaste())
      .WillOnce([mock_edit_model_ptr]() {
        mock_edit_model_ptr->OmniboxEditModel::OnPaste();
      });
  EXPECT_CALL(
      *mock_edit_model_ptr,
      OnAfterPossibleChange(
          testing::AllOf(
              testing::Field(&OmniboxView::StateChanges::text_differs, true),
              testing::Field(&OmniboxView::StateChanges::new_selection,
                             gfx::Range(19, 19))),
          /*allow_keyword_ui_change=*/true))
      .WillOnce(testing::Return(true));
  EXPECT_CALL(*mock_edit_model_ptr, OnChanged()).Times(1);

  handler_->OnPaste("https://example.com", gfx::Range(19, 19),
                    /*sequence_number=*/1);
  histogram_tester.ExpectBucketCount("Omnibox.Paste", 1, 1);
  EXPECT_EQ(test_view.GetText(), u"https://example.com");
  EXPECT_EQ(test_view.GetSelectionBounds(), gfx::Range(19, 19));

  mock_edit_model_ptr->set_view(nullptr);
  // Reset the handler to avoid dangling raw_ptr to the local
  // omnibox_controller.
  handler_.reset();
}

TEST_F(OmniboxPopupHandlerTest, OnAcceptAdditionalTextSequenceGuard) {
  auto omnibox_controller = std::make_unique<OmniboxController>(
      std::make_unique<TestOmniboxClient>());
  auto test_omnibox_view =
      std::make_unique<TestOmniboxView>(omnibox_controller.get());
  omnibox_controller->edit_model()->set_view(test_omnibox_view.get());
  testing::NiceMock<MockOmniboxPopupPage> local_page;
  handler_ = std::make_unique<OmniboxPopupHandler>(
      mojo::PendingReceiver<omnibox_popup::mojom::PageHandler>(),
      local_page.BindAndGetRemote(), web_contents(), omnibox_controller.get());

  handler_->SetInputState("123", gfx::Range(3, 3),
                          /*user_input_in_progress=*/true, /*full_url=*/"",
                          /*is_focused=*/true, /*permanent_display_text=*/"",
                          /*show_full_url=*/false,
                          omnibox_popup::mojom::MatchesUpdate::kDefault,
                          /*keyword_model=*/nullptr, /*is_tab_switch=*/false);
  omnibox_controller->edit_model()->SetUserText(u"123");

  // A call with stale sequence number 0 should be discarded.
  handler_->OnAcceptAdditionalText("abc.com/123", /*sequence_number=*/0);
  EXPECT_EQ(omnibox_controller->edit_model()->user_text(), u"123");
  EXPECT_EQ(handler_->latest_selection(), gfx::Range(3, 3));

  handler_.reset();
}

// Accepting the additional text in the WebUI updates the edit model's text, so
// that e.g. switching tabs and back restores the accepted text rather than the
// typed text.
TEST_F(OmniboxPopupHandlerTest, OnAcceptAdditionalTextUpdatesEditModel) {
  auto omnibox_controller = std::make_unique<OmniboxController>(
      std::make_unique<TestOmniboxClient>());
  auto test_omnibox_view =
      std::make_unique<TestOmniboxView>(omnibox_controller.get());
  OmniboxEditModel* model = omnibox_controller->edit_model();
  model->set_view(test_omnibox_view.get());
  testing::NiceMock<MockOmniboxPopupPage> local_page;
  handler_ = std::make_unique<OmniboxPopupHandler>(
      mojo::PendingReceiver<omnibox_popup::mojom::PageHandler>(),
      local_page.BindAndGetRemote(), web_contents(), omnibox_controller.get());

  model->SetUserText(u"123");
  test_omnibox_view->SetWindowTextAndCaretPos(u"123", 3, false, false);

  handler_->OnAcceptAdditionalText("abc.com/123", /*sequence_number=*/0);
  EXPECT_EQ(model->user_text(), u"abc.com/123");
  EXPECT_TRUE(model->user_input_in_progress());
  EXPECT_EQ(test_omnibox_view->GetText(), u"abc.com/123");
  EXPECT_EQ(test_omnibox_view->GetSelectionBounds(), gfx::Range(11, 11));
  EXPECT_EQ(handler_->latest_selection(), gfx::Range(11, 11));

  const scoped_refptr<const OmniboxEditModel::State> state =
      model->GetStateForTabSwitch();
  EXPECT_EQ(state->user_text, u"abc.com/123");
  EXPECT_TRUE(state->user_input_in_progress);

  model->set_view(nullptr);
  handler_.reset();
}

TEST_F(OmniboxPopupHandlerTest, OnCutOrCopySequenceGuard) {
  auto omnibox_controller = std::make_unique<OmniboxController>(
      std::make_unique<TestOmniboxClient>());
  testing::NiceMock<MockOmniboxPopupPage> local_page;
  handler_ = std::make_unique<OmniboxPopupHandler>(
      mojo::PendingReceiver<omnibox_popup::mojom::PageHandler>(),
      local_page.BindAndGetRemote(), web_contents(), omnibox_controller.get());

  handler_->SetInputState("https://example.com/", gfx::Range(0, 0),
                          /*user_input_in_progress=*/false, /*full_url=*/"",
                          /*is_focused=*/true, /*permanent_display_text=*/"",
                          /*show_full_url=*/false,
                          omnibox_popup::mojom::MatchesUpdate::kDefault,
                          /*keyword_model=*/nullptr, /*is_tab_switch=*/false);

  // Stale call (sequence 0) discarded.
  handler_->OnCutOrCopy(/*sequence_number=*/0, /*is_cut=*/false,
                        "https://example.com/",
                        /*selection=*/gfx::Range(0, 20));

  // Active call (sequence 1) accepted.
  handler_->OnCutOrCopy(/*sequence_number=*/1, /*is_cut=*/true,
                        "https://example.com/",
                        /*selection=*/gfx::Range(0, 20));

  handler_.reset();
}

TEST_F(OmniboxPopupHandlerTest, OnCutUpdatesEditModel) {
  auto omnibox_controller = std::make_unique<OmniboxController>(
      std::make_unique<TestOmniboxClient>());
  auto mock_edit_model =
      std::make_unique<testing::NiceMock<MockOmniboxEditModel>>(
          omnibox_controller.get());
  auto* mock_edit_model_ptr = mock_edit_model.get();
  TestOmniboxView test_view(omnibox_controller.get());
  mock_edit_model_ptr->set_view(&test_view);
  omnibox_controller->SetEditModelForTesting(std::move(mock_edit_model));

  testing::NiceMock<MockOmniboxPopupPage> local_page;
  handler_ = std::make_unique<OmniboxPopupHandler>(
      mojo::PendingReceiver<omnibox_popup::mojom::PageHandler>(),
      local_page.BindAndGetRemote(), web_contents(), omnibox_controller.get());

  handler_->SetInputState("https://example.com/", gfx::Range(0, 0),
                          /*user_input_in_progress=*/false, /*full_url=*/"",
                          /*is_focused=*/true, /*permanent_display_text=*/"",
                          /*show_full_url=*/false,
                          omnibox_popup::mojom::MatchesUpdate::kDefault,
                          /*keyword_model=*/nullptr, /*is_tab_switch=*/false);

  // OnCut (is_cut = true) cutting "example" (range 8-15) from
  // "https://example.com/" should pass text_differs = true, just_deleted_text =
  // true, new_selection = (8, 8).
  std::u16string expected_new_text = u"https://.com/";
  EXPECT_CALL(
      *mock_edit_model_ptr,
      OnAfterPossibleChange(
          testing::AllOf(
              testing::Field(&OmniboxView::StateChanges::text_differs, true),
              testing::Field(&OmniboxView::StateChanges::just_deleted_text,
                             true),
              testing::Field(&OmniboxView::StateChanges::new_selection,
                             gfx::Range(8, 8)),
              testing::Field(&OmniboxView::StateChanges::new_text,
                             testing::Pointee(expected_new_text))),
          /*allow_keyword_ui_change=*/true))
      .WillOnce(testing::Return(true));
  EXPECT_CALL(*mock_edit_model_ptr, OnChanged()).Times(1);

  handler_->OnCutOrCopy(/*sequence_number=*/1, /*is_cut=*/true,
                        "https://example.com/",
                        /*selection=*/gfx::Range(8, 15));

  EXPECT_EQ(test_view.GetText(), expected_new_text);
  EXPECT_EQ(test_view.GetSelectionBounds(), gfx::Range(8, 8));

  mock_edit_model_ptr->set_view(nullptr);
  handler_.reset();
}

TEST_F(OmniboxPopupHandlerTest, OnCopyUpdatesEditModel) {
  base::HistogramTester histogram_tester;
  auto omnibox_controller = std::make_unique<OmniboxController>(
      std::make_unique<TestOmniboxClient>());
  auto mock_edit_model =
      std::make_unique<testing::NiceMock<MockOmniboxEditModel>>(
          omnibox_controller.get());
  auto* mock_edit_model_ptr = mock_edit_model.get();
  omnibox_controller->SetEditModelForTesting(std::move(mock_edit_model));

  testing::NiceMock<MockOmniboxPopupPage> local_page;
  handler_ = std::make_unique<OmniboxPopupHandler>(
      mojo::PendingReceiver<omnibox_popup::mojom::PageHandler>(),
      local_page.BindAndGetRemote(), web_contents(), omnibox_controller.get());

  handler_->SetInputState("https://example.com/", gfx::Range(0, 0),
                          /*user_input_in_progress=*/false, /*full_url=*/"",
                          /*is_focused=*/true, /*permanent_display_text=*/"",
                          /*show_full_url=*/false,
                          omnibox_popup::mojom::MatchesUpdate::kDefault,
                          /*keyword_model=*/nullptr, /*is_tab_switch=*/false);

  // Set focus on edit model to record last_omnibox_focus timestamp.
  mock_edit_model_ptr->OnSetFocus(/*control_down=*/false);

  // OnCopy (is_cut = false) select all (range 0-20) should pass text_differs =
  // false, just_deleted_text = false, new_selection = (0, 20), and log cut/copy
  // histogram.
  std::u16string expected_text = u"https://example.com/";
  EXPECT_CALL(
      *mock_edit_model_ptr,
      OnAfterPossibleChange(
          testing::AllOf(
              testing::Field(&OmniboxView::StateChanges::text_differs, false),
              testing::Field(&OmniboxView::StateChanges::just_deleted_text,
                             false),
              testing::Field(&OmniboxView::StateChanges::new_selection,
                             gfx::Range(0, 20)),
              testing::Field(&OmniboxView::StateChanges::new_text,
                             testing::Pointee(expected_text))),
          /*allow_keyword_ui_change=*/true))
      .WillOnce(testing::Return(true));

  handler_->OnCutOrCopy(/*sequence_number=*/1, /*is_cut=*/false,
                        "https://example.com/",
                        /*selection=*/gfx::Range(0, 20));

  histogram_tester.ExpectBucketCount(
      OmniboxEditModel::kCutOrCopyAllTextHistogram, 1, 1);
  histogram_tester.ExpectTotalCount("Omnibox.FocusToCutOrCopyAllTextTime", 1);
  histogram_tester.ExpectTotalCount(
      "Omnibox.FocusToCutOrCopyAllTextTime.ByPageContext.OTHER", 1);
  histogram_tester.ExpectTotalCount(
      "Omnibox.FocusToCutOrCopyAllTextTime.TypedSuggest", 1);
  histogram_tester.ExpectTotalCount(
      "Omnibox.FocusToCutOrCopyAllTextTime.TypedSuggest.ByPageContext.OTHER",
      1);

  handler_.reset();
}

TEST_F(OmniboxPopupHandlerTest, OnCopyZeroSuggestUpdatesEditModel) {
  base::HistogramTester histogram_tester;
  auto omnibox_controller = std::make_unique<OmniboxController>(
      std::make_unique<TestOmniboxClient>());
  auto mock_edit_model =
      std::make_unique<testing::NiceMock<MockOmniboxEditModel>>(
          omnibox_controller.get());
  auto* mock_edit_model_ptr = mock_edit_model.get();
  omnibox_controller->SetEditModelForTesting(std::move(mock_edit_model));

  testing::NiceMock<MockOmniboxPopupPage> local_page;
  handler_ = std::make_unique<OmniboxPopupHandler>(
      mojo::PendingReceiver<omnibox_popup::mojom::PageHandler>(),
      local_page.BindAndGetRemote(), web_contents(), omnibox_controller.get());

  handler_->SetInputState("https://example.com/", gfx::Range(0, 0),
                          /*user_input_in_progress=*/false, /*full_url=*/"",
                          /*is_focused=*/true, /*permanent_display_text=*/"",
                          /*show_full_url=*/false,
                          omnibox_popup::mojom::MatchesUpdate::kQueryZps,
                          /*keyword_model=*/nullptr, /*is_tab_switch=*/false);

  // Set focus on edit model to record last_omnibox_focus timestamp.
  mock_edit_model_ptr->OnSetFocus(/*control_down=*/false);

  // Start ZeroSuggest input on autocomplete controller to make IsZeroSuggest()
  // true.
  AutocompleteInput zero_suggest_input(
      u"", metrics::OmniboxEventProto::NTP,
      ChromeAutocompleteSchemeClassifier(profile()));
  zero_suggest_input.set_focus_type(
      metrics::OmniboxFocusType::INTERACTION_FOCUS);
  omnibox_controller->autocomplete_controller()->Start(zero_suggest_input);

  std::u16string expected_text = u"https://example.com/";
  EXPECT_CALL(
      *mock_edit_model_ptr,
      OnAfterPossibleChange(
          testing::AllOf(
              testing::Field(&OmniboxView::StateChanges::text_differs, false),
              testing::Field(&OmniboxView::StateChanges::just_deleted_text,
                             false),
              testing::Field(&OmniboxView::StateChanges::new_selection,
                             gfx::Range(0, 20)),
              testing::Field(&OmniboxView::StateChanges::new_text,
                             testing::Pointee(expected_text))),
          /*allow_keyword_ui_change=*/true))
      .WillOnce(testing::Return(true));

  handler_->OnCutOrCopy(/*sequence_number=*/1, /*is_cut=*/false,
                        "https://example.com/",
                        /*selection=*/gfx::Range(0, 20));

  histogram_tester.ExpectBucketCount(
      OmniboxEditModel::kCutOrCopyAllTextHistogram, 1, 1);
  histogram_tester.ExpectTotalCount("Omnibox.FocusToCutOrCopyAllTextTime", 1);
  histogram_tester.ExpectTotalCount(
      "Omnibox.FocusToCutOrCopyAllTextTime.ZeroSuggest", 1);
  histogram_tester.ExpectTotalCount(
      "Omnibox.FocusToCutOrCopyAllTextTime.ZeroSuggest.ByPageContext.OTHER", 1);

  handler_.reset();
}

class TestBrowserElementsForPopup : public BrowserElements {
 public:
  DECLARE_SAFE_CAST_TARGET()
  TestBrowserElementsForPopup(BrowserWindowInterface& browser,
                              ui::ElementContext context)
      : BrowserElements(browser), context_(context) {}
  ~TestBrowserElementsForPopup() override = default;

  ui::ElementContext GetContext() override { return context_; }

 private:
  const ui::ElementContext context_;
};

DEFINE_SAFE_CAST_TARGET(TestBrowserElementsForPopup)

TEST_F(OmniboxPopupHandlerTest,
       OnCutOrCopyEmitsUrlCopiedEventOnlyForFullValidUrl) {
  TemplateURLServiceFactory::GetInstance()->SetTestingFactoryAndUse(
      profile(),
      base::BindRepeating(&TemplateURLServiceFactory::BuildInstanceFor));
  AutocompleteClassifierFactory::GetInstance()->SetTestingFactory(
      profile(),
      base::BindRepeating(&AutocompleteClassifierFactory::BuildInstanceFor));

  constexpr ui::ElementContext kTestContext =
      ui::ElementContext::CreateFakeContextForTesting(1);
  ui::UnownedUserDataHost user_data_host;
  testing::NiceMock<MockBrowserWindowInterface> mock_browser;
  ON_CALL(std::as_const(mock_browser), GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(user_data_host));
  ON_CALL(mock_browser, GetProfile()).WillByDefault(testing::Return(profile()));

  TestBrowserElementsForPopup browser_elements(mock_browser, kTestContext);
  ui::test::TestElement browser_view_element(kBrowserViewElementId,
                                             kTestContext);
  browser_view_element.Show();

  TestLocationBarModel location_bar_model;
  location_bar_model.set_url(GURL("https://example.com/path"));
  TestLocationBar location_bar(/*command_updater=*/nullptr,
                               &location_bar_model);
  auto omnibox_controller =
      std::make_unique<OmniboxController>(std::make_unique<ChromeOmniboxClient>(
          &location_bar, &mock_browser, profile()));
  omnibox_controller->edit_model()->ResetDisplayTexts();

  testing::NiceMock<MockOmniboxPopupPage> local_page;
  handler_ = std::make_unique<OmniboxPopupHandler>(
      mojo::PendingReceiver<omnibox_popup::mojom::PageHandler>(),
      local_page.BindAndGetRemote(), web_contents(), omnibox_controller.get());

  handler_->SetInputState("https://example.com/path", gfx::Range(0, 0),
                          /*user_input_in_progress=*/false, /*full_url=*/"",
                          /*is_focused=*/true, /*permanent_display_text=*/"",
                          /*show_full_url=*/false,
                          omnibox_popup::mojom::MatchesUpdate::kDefault,
                          /*keyword_model=*/nullptr, /*is_tab_switch=*/false);

  std::vector<ui::ElementIdentifier> emitted_ids;
  auto subscription =
      ui::ElementTracker::GetElementTracker()
          ->AddCustomEventInAnyContextCallback(
              kOmniboxUrlCopiedEventId,
              base::BindRepeating(
                  [](std::vector<ui::ElementIdentifier>* ids,
                     ui::ElementContext expected_context,
                     ui::TrackedElement* element) {
                    EXPECT_EQ(element->context(), expected_context);
                    ids->push_back(element->identifier());
                  },
                  &emitted_ids, kTestContext));

  // Full copy of the current-tab URL emits on `kBrowserViewElementId`.
  handler_->OnCutOrCopy(/*sequence_number=*/1, /*is_cut=*/false,
                        "https://example.com/path", gfx::Range(0, 24));
  EXPECT_THAT(emitted_ids, testing::ElementsAre(kBrowserViewElementId));

  // Partial selection copy of a valid URL prefix does not emit the event.
  handler_->OnCutOrCopy(/*sequence_number=*/1, /*is_cut=*/false,
                        "https://example.com/path", gfx::Range(0, 20));
  EXPECT_EQ(emitted_ids.size(), 1u);

  // Full copy of a typed search query does not emit the event.
  omnibox_controller->edit_model()->SetUserText(u"how to bake bread");
  handler_->OnCutOrCopy(/*sequence_number=*/1, /*is_cut=*/false,
                        "how to bake bread", gfx::Range(0, 17));
  EXPECT_EQ(emitted_ids.size(), 1u);

  handler_.reset();
}

TEST_F(OmniboxPopupHandlerTest, SetEditHistoryState) {
  EXPECT_FALSE(handler_->can_undo());
  EXPECT_FALSE(handler_->can_redo());

  handler_->SetEditHistoryState(/*can_undo=*/true, /*can_redo=*/false);
  EXPECT_TRUE(handler_->can_undo());
  EXPECT_FALSE(handler_->can_redo());

  handler_->SetEditHistoryState(/*can_undo=*/true, /*can_redo=*/true);
  EXPECT_TRUE(handler_->can_undo());
  EXPECT_TRUE(handler_->can_redo());
}

TEST_F(OmniboxPopupHandlerTest, SetInputStateUrlEmphasisWithNullController) {
  omnibox_popup::mojom::OmniboxInputStatePtr captured_state;
  EXPECT_CALL(page_, SetInputState(testing::_))
      .WillOnce([&](omnibox_popup::mojom::OmniboxInputStatePtr state) {
        captured_state = std::move(state);
      });
  handler_->SetInputState(
      "example.com/path", gfx::Range(0, 0),
      /*user_input_in_progress=*/false, "https://example.com/path",
      /*is_focused=*/true, "example.com/path",
      /*show_full_url=*/false, omnibox_popup::mojom::MatchesUpdate::kDefault,
      /*keyword_model=*/nullptr, /*is_tab_switch=*/false);
  page_.FlushForTesting();
  ASSERT_TRUE(captured_state);
  ASSERT_TRUE(captured_state->url_emphasis);
  EXPECT_FALSE(captured_state->url_emphasis->text_is_url);
  EXPECT_EQ(captured_state->url_emphasis->deemphasis_mode,
            searchbox::mojom::UrlDeemphasisMode::kNothing);
  ASSERT_TRUE(captured_state->unelided_url_emphasis);
  EXPECT_FALSE(captured_state->unelided_url_emphasis->text_is_url);
  EXPECT_EQ(captured_state->unelided_url_emphasis->deemphasis_mode,
            searchbox::mojom::UrlDeemphasisMode::kNothing);
}

TEST_F(OmniboxPopupHandlerTest, SetInputStateUrlEmphasisWithController) {
  auto omnibox_controller = std::make_unique<OmniboxController>(
      std::make_unique<TestOmniboxClient>());
  testing::NiceMock<MockOmniboxPopupPage> local_page;
  auto handler = std::make_unique<OmniboxPopupHandler>(
      mojo::PendingReceiver<omnibox_popup::mojom::PageHandler>(),
      local_page.BindAndGetRemote(), web_contents(), omnibox_controller.get());

  auto set_input_state_and_take = [&](const std::string& text,
                                      const std::string& full_url,
                                      bool user_input_in_progress) {
    omnibox_popup::mojom::OmniboxInputStatePtr captured_state;
    EXPECT_CALL(local_page, SetInputState(testing::_))
        .WillOnce([&](omnibox_popup::mojom::OmniboxInputStatePtr state) {
          captured_state = std::move(state);
        });
    handler->SetInputState(text, gfx::Range(0, 0), user_input_in_progress,
                           full_url,
                           /*is_focused=*/true, text, /*show_full_url=*/false,
                           omnibox_popup::mojom::MatchesUpdate::kDefault,
                           /*keyword_model=*/nullptr,
                           /*is_tab_switch=*/false);
    local_page.FlushForTesting();
    return captured_state;
  };

  {
    // When user input is in progress, search text is not classified as a URL.
    omnibox_controller->edit_model()->SetUserText(u"search query");
    auto state = set_input_state_and_take("search query", "",
                                          /*user_input_in_progress=*/true);
    ASSERT_TRUE(state);
    ASSERT_TRUE(state->url_emphasis);
    EXPECT_FALSE(state->url_emphasis->text_is_url);
    EXPECT_EQ(state->url_emphasis->deemphasis_mode,
              searchbox::mojom::UrlDeemphasisMode::kNothing);
  }

  {
    // Elided and unelided web URLs both compute precomputed URL emphasis in
    // OmniboxInputState.
    omnibox_controller->edit_model()->SetInputInProgress(false);
    auto state = set_input_state_and_take("example.com/path?query=1",
                                          "https://example.com/path?query=1",
                                          /*user_input_in_progress=*/false);
    ASSERT_TRUE(state);
    ASSERT_TRUE(state->url_emphasis);
    EXPECT_TRUE(state->url_emphasis->text_is_url);
    EXPECT_EQ(state->url_emphasis->deemphasis_mode,
              searchbox::mojom::UrlDeemphasisMode::kAllButHost);
    EXPECT_FALSE(state->url_emphasis->scheme_range);
    ASSERT_TRUE(state->url_emphasis->host_range);
    EXPECT_EQ(state->url_emphasis->host_range->start(), 0u);
    EXPECT_EQ(state->url_emphasis->host_range->end(), 11u);

    ASSERT_TRUE(state->unelided_url_emphasis);
    EXPECT_TRUE(state->unelided_url_emphasis->text_is_url);
    EXPECT_EQ(state->unelided_url_emphasis->deemphasis_mode,
              searchbox::mojom::UrlDeemphasisMode::kAllButHost);
    ASSERT_TRUE(state->unelided_url_emphasis->scheme_range);
    EXPECT_EQ(state->unelided_url_emphasis->scheme_range->start(), 0u);
    EXPECT_EQ(state->unelided_url_emphasis->scheme_range->end(), 5u);
    ASSERT_TRUE(state->unelided_url_emphasis->host_range);
    EXPECT_EQ(state->unelided_url_emphasis->host_range->start(), 8u);
    EXPECT_EQ(state->unelided_url_emphasis->host_range->end(), 19u);
  }

  {
    // Data URL deemphasizes all but scheme (ALL_BUT_SCHEME) when not in user
    // input.
    omnibox_controller->edit_model()->SetInputInProgress(false);
    auto state =
        set_input_state_and_take("data:text/html,hello", "data:text/html,hello",
                                 /*user_input_in_progress=*/false);
    ASSERT_TRUE(state);
    ASSERT_TRUE(state->url_emphasis);
    EXPECT_TRUE(state->url_emphasis->text_is_url);
    EXPECT_EQ(state->url_emphasis->deemphasis_mode,
              searchbox::mojom::UrlDeemphasisMode::kAllButScheme);
    ASSERT_TRUE(state->url_emphasis->scheme_range);
    EXPECT_EQ(state->url_emphasis->scheme_range->start(), 0u);
    EXPECT_EQ(state->url_emphasis->scheme_range->end(), 4u);
  }

  {
    // URL with certificate error has scheme strike-through and dangerous
    // styling.
    auto* client =
        static_cast<TestOmniboxClient*>(omnibox_controller->client());
    client->location_bar_model()->set_url(GURL("https://expired.badssl.com/"));
    client->location_bar_model()->set_cert_status(
        net::CERT_STATUS_DATE_INVALID);
    client->location_bar_model()->set_security_level(security_state::DANGEROUS);
    omnibox_controller->edit_model()->SetInputInProgress(false);

    auto state = set_input_state_and_take("https://expired.badssl.com",
                                          "https://expired.badssl.com/",
                                          /*user_input_in_progress=*/false);
    ASSERT_TRUE(state);
    ASSERT_TRUE(state->url_emphasis);
    EXPECT_TRUE(state->url_emphasis->text_is_url);
    EXPECT_EQ(state->url_emphasis->deemphasis_mode,
              searchbox::mojom::UrlDeemphasisMode::kAllButHost);
    ASSERT_TRUE(state->url_emphasis->scheme_range);
    EXPECT_EQ(state->url_emphasis->scheme_range->start(), 0u);
    EXPECT_EQ(state->url_emphasis->scheme_range->end(), 5u);
    EXPECT_TRUE(state->url_emphasis->scheme_strike_through);
    EXPECT_TRUE(state->url_emphasis->scheme_dangerous);

    // Match URL emphasis (include_security_style=false) omits cert security
    // styling even when the current navigation entry has a cert error.
    auto match_emphasis = SearchboxHandler::ComputeUrlEmphasis(
        u"https://expired.badssl.com", /*text_is_url=*/true,
        /*include_security_style=*/false, omnibox_controller->client());
    ASSERT_TRUE(match_emphasis);
    EXPECT_TRUE(match_emphasis->text_is_url);
    EXPECT_EQ(match_emphasis->deemphasis_mode,
              searchbox::mojom::UrlDeemphasisMode::kAllButHost);
    EXPECT_FALSE(match_emphasis->scheme_strike_through);
    EXPECT_FALSE(match_emphasis->scheme_dangerous);
  }
}

TEST_F(OmniboxPopupHandlerTest, SetInputStatePopulatesCurrentMatch) {
  auto omnibox_controller = std::make_unique<OmniboxController>(
      std::make_unique<TestOmniboxClient>());
  testing::NiceMock<MockOmniboxPopupPage> local_page;
  auto handler = std::make_unique<OmniboxPopupHandler>(
      mojo::PendingReceiver<omnibox_popup::mojom::PageHandler>(),
      local_page.BindAndGetRemote(), web_contents(), omnibox_controller.get());

  omnibox_popup::mojom::OmniboxInputStatePtr captured_state;
  EXPECT_CALL(local_page, SetInputState(testing::_))
      .WillOnce([&](omnibox_popup::mojom::OmniboxInputStatePtr state) {
        captured_state = std::move(state);
      });

  omnibox_controller->edit_model()->SetUserText(u"espn.com");
  handler->SetInputState("espn.com", gfx::Range(0, 0),
                         /*user_input_in_progress=*/true,
                         /*full_url=*/"https://google.com/",
                         /*is_focused=*/true,
                         /*permanent_display_text=*/"https://google.com/",
                         /*show_full_url=*/false,
                         omnibox_popup::mojom::MatchesUpdate::kDefault,
                         /*keyword_model=*/nullptr, /*is_tab_switch=*/true);
  local_page.FlushForTesting();

  ASSERT_TRUE(captured_state);
  ASSERT_TRUE(captured_state->current_match);
  EXPECT_FALSE(captured_state->current_match->destination_url.is_empty());
  ASSERT_TRUE(captured_state->current_match->suggest_template);
  ASSERT_TRUE(captured_state->current_match->suggest_template->primary_text);
  EXPECT_FALSE(captured_state->current_match->suggest_template->primary_text
                   ->text.empty());
  EXPECT_FALSE(captured_state->current_match->icon_path.empty());
}

// `OmniboxInputState.drag_url` is the URL of the page, which the texts that
// the omnibox shows for the page can differ from, e.g. they omit "http://".
TEST_F(OmniboxPopupHandlerTest, SetInputStateDragUrl) {
  auto omnibox_controller = std::make_unique<OmniboxController>(
      std::make_unique<TestOmniboxClient>());
  auto* client = static_cast<TestOmniboxClient*>(omnibox_controller->client());
  testing::NiceMock<MockOmniboxPopupPage> local_page;
  auto handler = std::make_unique<OmniboxPopupHandler>(
      mojo::PendingReceiver<omnibox_popup::mojom::PageHandler>(),
      local_page.BindAndGetRemote(), web_contents(), omnibox_controller.get());

  auto set_input_state_and_take_drag_url =
      [&](const std::string& permanent_display_text) {
        GURL drag_url;
        EXPECT_CALL(local_page, SetInputState(testing::_))
            .WillOnce([&](omnibox_popup::mojom::OmniboxInputStatePtr state) {
              drag_url = state->drag_url;
            });
        handler->SetInputState(permanent_display_text, gfx::Range(0, 0),
                               /*user_input_in_progress=*/false,
                               /*full_url=*/permanent_display_text,
                               /*is_focused=*/true, permanent_display_text,
                               /*show_full_url=*/false,
                               omnibox_popup::mojom::MatchesUpdate::kDefault,
                               /*keyword_model=*/nullptr,
                               /*is_tab_switch=*/false);
        local_page.FlushForTesting();
        return drag_url;
      };

  const GURL url("http://www.example.com/path");
  client->location_bar_model()->set_url(url);
  EXPECT_EQ(set_input_state_and_take_drag_url("example.com/path"), url);

  // Without permanent text, e.g. on the New Tab Page, there is no URL to drag.
  EXPECT_TRUE(set_input_state_and_take_drag_url("").is_empty());

  // The browser blocks a URL that the page's process may not request, e.g. a
  // view-source: URL, in a drag from the page, so there is no URL to drag.
  client->location_bar_model()->set_url(
      GURL("view-source:http://www.example.com/path"));
  EXPECT_TRUE(
      set_input_state_and_take_drag_url("view-source:www.example.com/path")
          .is_empty());
}

}  // namespace
