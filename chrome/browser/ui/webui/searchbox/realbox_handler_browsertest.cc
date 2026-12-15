// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/searchbox/realbox_handler.h"

#include <gtest/gtest.h>

#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/contextual_tasks/search_journey_tracker.h"
#include "chrome/browser/contextual_tasks/search_journey_tracker_factory.h"
#include "chrome/browser/metrics/critical_user_journeys/features.h"
#include "chrome/browser/page_load_metrics/chrome_navigation_initiator.h"
#include "chrome/browser/preloading/chrome_preloading.h"
#include "chrome/browser/preloading/prefetch/search_prefetch/field_trial_settings.h"
#include "chrome/browser/preloading/prefetch/search_prefetch/search_prefetch_browser_test_base.h"
#include "chrome/browser/preloading/prefetch/search_prefetch/search_prefetch_service.h"
#include "chrome/browser/preloading/prefetch/search_prefetch/search_prefetch_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/omnibox/omnibox_pedal_implementations.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/searchbox_handler.h"
#include "chrome/browser/ui/webui/searchbox/searchbox_test_utils.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/search_test_utils.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/contextual_search/contextual_search_types.h"
#include "components/contextual_tasks/public/features.h"
#include "components/omnibox/browser/actions/omnibox_action.h"
#include "components/omnibox/browser/actions/omnibox_pedal.h"
#include "components/omnibox/browser/actions/tab_switch_action.h"
#include "components/omnibox/browser/autocomplete_controller.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "components/omnibox/browser/autocomplete_match_type.h"
#include "components/omnibox/browser/mock_autocomplete_provider_client.h"
#include "components/omnibox/browser/omnibox_metrics_provider.h"
#include "components/omnibox/browser/search_provider.h"
#include "components/omnibox/browser/vector_icons.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/omnibox/composebox/composebox_query.mojom.h"
#include "components/search_engines/search_engines_switches.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_service.h"
#include "components/search_engines/template_url_starter_pack_data.h"
#include "components/sessions/core/session_id.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/prerender_test_util.h"
#include "content/public/test/test_navigation_observer.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/base/url_util.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/metrics_proto/omnibox_focus_type.pb.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/ui_base_features.h"
#include "ui/gfx/vector_icon_types.h"
#include "url/gurl.h"

// A sink instance that allows Realbox to make IPC without failing DCHECK.
class RealboxSearchBrowserTestPage : public searchbox::mojom::Page {
 public:
  // searchbox::mojom::Page
  void AutocompleteResultChanged(
      searchbox::mojom::AutocompleteResultPtr result) override {}
  void UpdateSelection(
      searchbox::mojom::OmniboxPopupSelectionPtr old_selection,
      searchbox::mojom::OmniboxPopupSelectionPtr selection) override {}
  void SetInputText(const std::string& input_text) override {}
  void SetKeywordSpaceTriggeringEnabled(bool enabled) override {}
  void SetAvailableKeywordModels(
      std::vector<searchbox::mojom::InputKeywordModelPtr> models,
      const std::string& default_search_provider_keyword) override {}
  void SetThumbnail(const std::string& thumbnail_url,
                    bool is_deletable) override {}
  void OnContextualInputStatusChanged(
      const base::UnguessableToken& token,
      contextual_search::ContextUploadStatus status,
      std::optional<contextual_search::ContextUploadErrorType> error_type)
      override {}
  void OnInputStateChanged(const omnibox::InputState& input_state) override {}
  void OnTabStripChanged() override {}
  void AddFileContext(
      const base::UnguessableToken& token,
      searchbox::mojom::SelectedFileInfoPtr file_info) override {}
  void UpdateAutoSuggestedTabContext(
      searchbox::mojom::TabInfoPtr tab_info,
      const std::optional<std::string>& invocation_source) override {}
  void OnPermissionPromptChanged(bool is_showing,
                                 const gfx::Size& prompt_size) override {}
  void OnSpeechAudioLevelChanged(float level) override {}
  void SetFreState(searchbox::mojom::FreStatePtr state) override {}
  MOCK_METHOD(void, UpdateContentSharingPolicy, (bool enabled), (override));
  MOCK_METHOD(void, UpdateLensSearchEligibility, (bool eligible), (override));
  MOCK_METHOD(void, UpdateAimPopupEligibility, (bool eligible), (override));
#if !BUILDFLAG(IS_ANDROID)
  MOCK_METHOD(void, UpdateSmartTabSharingActive, (bool active), (override));
#endif
  MOCK_METHOD(void,
              SetRestoredTabIds,
              (const std::vector<int32_t>& ids),
              (override));
  MOCK_METHOD(void,
              SetAimThreadRestoredTabs,
              (std::vector<searchbox::mojom::TabInfoPtr> tabs),
              (override));
  MOCK_METHOD(void,
              StepSelection,
              (searchbox::mojom::SelectionDirection,
               searchbox::mojom::SelectionStep),
              (override));
  MOCK_METHOD(void,
              OpenCurrentSelection,
              (ui::mojom::WindowOpenDisposition),
              (override));
  MOCK_METHOD(void, SetAimButtonVisible, (bool visible), (override));
  MOCK_METHOD(
      void,
      SetAimButtonConfig,
      (const std::string&, const std::string&, const std::string&, const GURL&),
      (override));
  MOCK_METHOD(void, OnScreenshotMenuClosed, (), (override));
  void UpdateProfileInfo(const GURL& avatar_url,
                         const std::string& name,
                         const std::string& email) override {}
  void SetSearchEngineInfo(
      searchbox::mojom::SearchEngineInfoPtr info) override {}

  mojo::PendingRemote<searchbox::mojom::Page> GetRemotePage() {
    return receiver_.BindNewPipeAndPassRemote();
  }

 private:
  mojo::Receiver<searchbox::mojom::Page> receiver_{this};
};

namespace {

// Exposes protected `SearchboxHandler` members for testing.
class RealboxHandlerPublic : public RealboxHandler {
 public:
  using RealboxHandler::RealboxHandler;
  using SearchboxHandler::autocomplete_controller_observation_;
  using SearchboxHandler::client;
  using SearchboxHandler::omnibox_controller;
  using SearchboxHandler::SetAutocompleteControllerForTesting;
};

}  // namespace

class RealboxSearchPreloadBrowserTest : public SearchPrefetchBaseBrowserTest {
 public:
  RealboxSearchPreloadBrowserTest()
      : prerender_helper_(base::BindRepeating(
            &RealboxSearchPreloadBrowserTest::GetWebContents,
            base::Unretained(this))) {
    std::vector<base::test::FeatureRefAndParams> enabled_features{
        {kSearchPrefetchServicePrefetching,
         {{"max_attempts_per_caching_duration", "3"},
          {"cache_size", "1"},
          {"device_memory_threshold_MB", "0"}}}};
    scoped_feature_list_.InitWithFeaturesAndParameters(enabled_features, {});
  }

  // Starts prefetch and then prerender. Returns a pair of prefetch URL and
  // prerender URL.
  std::pair<GURL, GURL> StartPrefetchAndPrerender() {
    mojo::Remote<searchbox::mojom::PageHandler> remote_page_handler;
    RealboxSearchBrowserTestPage page;
    RealboxHandler realbox_handler = RealboxHandler(
        remote_page_handler.BindNewPipeAndPassReceiver(), page.GetRemotePage(),
        browser()->GetProfile(), GetWebContents(),
        base::BindLambdaForTesting(
            []() -> contextual_search::ContextualSearchSessionHandle* {
              return nullptr;
            }));
    content::test::PrerenderHostRegistryObserver registry_observer(
        *GetWebContents());

    std::string input_query = "prerender";
    std::string search_terms = "prerender";
    AddNewSuggestionRule(input_query, {search_terms}, /*prefetch_index=*/0,
                         /*prerender_index=*/0);
    auto [search_url, prefetch] = GetSearchPrefetchAndNonPrefetch(search_terms);
    // Fake a WebUI input.
    remote_page_handler->QueryAutocomplete(
        0, /*tab_id=*/std::nullopt, base::ASCIIToUTF16(input_query),
        /*prevent_inline_autocomplete=*/false, 0,
        omnibox::SuggestInventory::SUGGEST_INVENTORY_DEFAULT,
        /*is_on_focus=*/false, /*keyword=*/"",
        searchbox::mojom::InputMethod::kKeyboard);
    remote_page_handler.FlushForTesting();

    // Prefetch should be triggered.
    WaitUntilStatusChangesTo(GetCanonicalSearchURL(search_url),
                             SearchPrefetchStatus::kComplete);
    const GURL prefetch_url =
        GetRealPrefetchUrlForTesting(GetCanonicalSearchURL(search_url));

    // Prerender should also be triggered.
    const GURL prerender_url = [&registry_observer]() {
      base::flat_set<GURL> triggered_urls =
          registry_observer.GetTriggeredUrls();
      if (triggered_urls.size() == 1) {
        // Prerender has already been triggered.
        return *triggered_urls.begin();
      }
      // Prerender hasn't been triggered yet. Wait until it's triggered.
      EXPECT_TRUE(triggered_urls.empty());
      return registry_observer.WaitForNextTrigger();
    }();

    return std::make_pair(prefetch_url, prerender_url);
  }

  // TODO(crbug.com/40285326): This fails with the field trial testing config.
  void SetUpCommandLine(base::CommandLine* command_line) override {
    SearchPrefetchBaseBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitch("disable-field-trial-config");
  }

 protected:
  content::test::PrerenderTestHelper& prerender_helper() {
    return prerender_helper_;
  }

 private:
  content::test::PrerenderTestHelper prerender_helper_;
  base::test::ScopedFeatureList scoped_feature_list_;
};

class RealboxSearchPreloadWithSearchStatsBrowserTest
    : public RealboxSearchPreloadBrowserTest {
 public:
  RealboxSearchPreloadWithSearchStatsBrowserTest() {
    scoped_feature_list_.InitAndDisableFeature(
        switches::kRemoveSearchboxStatsParamFromPrefetchRequests);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

class RealboxSearchPreloadWithoutSearchStatsBrowserTest
    : public RealboxSearchPreloadBrowserTest {
 public:
  RealboxSearchPreloadWithoutSearchStatsBrowserTest() {
    scoped_feature_list_.InitAndEnableFeature(
        switches::kRemoveSearchboxStatsParamFromPrefetchRequests);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Tests the realbox input can trigger prerender and prefetch, and those request
// URLs have appropriate parameters.
IN_PROC_BROWSER_TEST_F(RealboxSearchPreloadWithSearchStatsBrowserTest,
                       SearchPreloadSuccess) {
  auto [prefetch_url, prerender_url] = StartPrefetchAndPrerender();

  // Verify the prefetch and prerender URLs.
  // Only the prefetch URL should have the "pf=cs".
  EXPECT_TRUE(prefetch_url.GetQuery().contains("pf=cs&"));
  EXPECT_FALSE(prerender_url.GetQuery().contains("pf=cs&"));
  EXPECT_TRUE(prefetch_url.GetQuery().contains("gs_lcrp="));
  EXPECT_TRUE(prerender_url.GetQuery().contains("gs_lcrp="));

  // The prefetch should match the prerender.
  EXPECT_TRUE(IsSearchDestinationMatch(GetCanonicalSearchURL(prefetch_url),
                                       browser()->GetProfile(), prerender_url));
}

// Verifies Realbox search prerender activation records `NewTabPageRealbox`.
//
// `PrerenderManager::StartPrerenderSearchResult()` attaches
// `kOmniboxDefaultSearchEngine` to the initial prerender navigation, while
// `RealboxOmniboxClient::OnAutocompleteAccept()` attaches `kNewTabPageRealbox`
// to the activation navigation. Page load metrics observers read the initiator
// from the activation `NavigationHandle`.
//
// Scenario:
//
// - Trigger search prefetch and prerender from the Realbox and wait for
//   prerender load completion.
// - Activate the prerendered page via
//   `RealboxOmniboxClient::OnAutocompleteAccept()`.
// - Navigate away so page load metrics are flushed.
// - Verify `Navigation.InitiatorType.All` and
//   `PreloadServingMetrics.UsedInstantLoad.InitiatedByNewTabPageRealbox.ToAll`
//   record the activation under `NewTabPageRealbox` rather than
//   `OmniboxDefaultSearchEngine` or `Other`.
IN_PROC_BROWSER_TEST_F(
    RealboxSearchPreloadWithSearchStatsBrowserTest,
    SearchPrerenderActivationAttachesNewTabPageRealboxInitiator) {
  auto [prefetch_url, prerender_url] = StartPrefetchAndPrerender();
  prerender_helper().WaitForPrerenderLoadCompletion(prerender_url);

  base::HistogramTester histogram_tester;
  content::test::PrerenderHostObserver prerender_observer(*GetWebContents(),
                                                          prerender_url);
  {
    mojo::Remote<searchbox::mojom::PageHandler> remote_page_handler;
    testing::NiceMock<MockSearchboxPage> page;
    RealboxHandlerPublic realbox_handler(
        remote_page_handler.BindNewPipeAndPassReceiver(),
        page.BindAndGetRemote(), browser()->GetProfile(), GetWebContents(),
        base::BindLambdaForTesting(
            []() -> contextual_search::ContextualSearchSessionHandle* {
              return nullptr;
            }));
    realbox_handler.client()->OnAutocompleteAccept(
        prerender_url,
        /*post_content=*/nullptr, ui::mojom::WindowOpenDisposition::kCurrentTab,
        ui::PageTransitionFromInt(ui::PAGE_TRANSITION_GENERATED |
                                  ui::PAGE_TRANSITION_FROM_ADDRESS_BAR),
        omnibox::AutocompleteMatchType::kSearchSuggest, base::TimeTicks::Now(),
        /*destination_url_entered_without_scheme=*/false,
        /*destination_url_entered_with_http_scheme=*/false, u"prerender",
        AutocompleteMatch(), AutocompleteMatch());
    prerender_observer.WaitForActivation();
  }
  EXPECT_TRUE(prerender_observer.was_activated());

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL("about:blank")));

  histogram_tester.ExpectUniqueSample(
      "Navigation.InitiatorType.All",
      chrome_navigation_initiator::kNewTabPageRealbox.id(), 1);
  histogram_tester.ExpectUniqueSample(
      "PreloadServingMetrics.UsedInstantLoad."
      "InitiatedByNewTabPageRealbox.ToAll",
      /*UsedInstantLoadUma::kPrerender=*/2, 1);
  histogram_tester.ExpectTotalCount(
      "PreloadServingMetrics.UsedInstantLoad."
      "InitiatedByOmniboxDefaultSearchEngine.ToAll",
      0);
  histogram_tester.ExpectTotalCount(
      "PreloadServingMetrics.UsedInstantLoad.InitiatedByOther.ToAll", 0);
}

IN_PROC_BROWSER_TEST_F(RealboxSearchPreloadWithoutSearchStatsBrowserTest,
                       SearchPreloadSuccess) {
  auto [prefetch_url, prerender_url] = StartPrefetchAndPrerender();

  // Verify the prefetch and prerender URLs.
  // Only the prefetch URL should have the "pf=cs".
  EXPECT_TRUE(prefetch_url.GetQuery().contains("pf=cs&"));
  EXPECT_FALSE(prerender_url.GetQuery().contains("pf=cs&"));
  // The prefetch URL should not have the "gs_lcrp" if
  // switches::kRemoveSearchboxStatsParamFromPrefetchRequests is true, while the
  // prerender URL should always have that.
  EXPECT_FALSE(prefetch_url.GetQuery().contains("gs_lcrp="));
  EXPECT_TRUE(prerender_url.GetQuery().contains("gs_lcrp="));

  // The prefetch should match the prerender.
  EXPECT_TRUE(IsSearchDestinationMatch(GetCanonicalSearchURL(prefetch_url),
                                       browser()->GetProfile(), prerender_url));
}

class RealboxHandlerTest : public InProcessBrowserTest,
                           public testing::WithParamInterface<bool> {
 public:
  RealboxHandlerTest() {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features*/ {omnibox::internal::kWebUIOmniboxPopup,
                              omnibox::internal::kWebUIOmniboxAimPopup},
        /*disabled_features*/ {});
  }

  RealboxHandlerTest(const RealboxHandlerTest&) = delete;
  RealboxHandlerTest& operator=(const RealboxHandlerTest&) = delete;
  ~RealboxHandlerTest() override = default;

 protected:
  testing::NiceMock<MockSearchboxPage> page_;
  std::unique_ptr<RealboxHandlerPublic> handler_;

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    handler_ = std::make_unique<RealboxHandlerPublic>(
        mojo::PendingReceiver<searchbox::mojom::PageHandler>(),
        page_.BindAndGetRemote(), browser()->GetProfile(),
        /*web_contents=*/browser()->GetTabStripModel()->GetActiveWebContents(),
        base::BindLambdaForTesting(
            []() -> contextual_search::ContextualSearchSessionHandle* {
              return nullptr;
            }));
  }

  void TearDownOnMainThread() override { handler_.reset(); }

  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(RealboxHandlerTest, RealboxUpdatesEditModelInput) {
  // Stop observing the AutocompleteController instance which will be destroyed.
  handler_->autocomplete_controller_observation_.Reset();

  TemplateURLService* template_url_service =
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
  auto client = std::make_unique<MockAutocompleteProviderClient>();
  client->set_template_url_service(template_url_service);
  // Set a mock AutocompleteController.
  auto autocomplete_controller =
      std::make_unique<testing::NiceMock<MockAutocompleteController>>(
          std::move(client), AutocompleteClassifier::DefaultOmniboxProviders());
  raw_ptr<testing::NiceMock<MockAutocompleteController>>
      autocomplete_controller_ = autocomplete_controller.get();
  handler_->omnibox_controller()->SetAutocompleteControllerForTesting(
      std::move(autocomplete_controller));
  // Set a mock OmniboxEditModel.
  auto omnibox_edit_model =
      std::make_unique<testing::NiceMock<MockOmniboxEditModel>>(
          handler_->omnibox_controller());
  raw_ptr<testing::NiceMock<MockOmniboxEditModel>> omnibox_edit_model_ =
      omnibox_edit_model.get();
  handler_->omnibox_controller()->SetEditModelForTesting(
      std::move(omnibox_edit_model));

  ACMatches matches;
  for (size_t i = 0; i < 4; ++i) {
    AutocompleteMatch match(nullptr, 1000, false,
                            omnibox::AutocompleteMatchType::kUrlWhatYouTyped);
    match.keyword = u"match";
    match.allowed_to_be_default_match = true;
    matches.push_back(match);
  }
  const GURL url = GURL("http://kong-foo.com");
  matches[2].destination_url = url;
  matches[2].provider = handler_->omnibox_controller()
                            ->autocomplete_controller()
                            ->search_provider();
  AutocompleteResult* result = &handler_->omnibox_controller()
                                    ->autocomplete_controller()
                                    ->published_result_;
  result->AppendMatches(matches);

  AutocompleteInput input;
  EXPECT_CALL(*autocomplete_controller_, Start(_))
      .Times(2)
      .WillRepeatedly(SaveArg<0>(&input));

  handler_->QueryAutocomplete(
      0, /*tab_id=*/std::nullopt, u"", /*prevent_inline_autocomplete=*/false, 0,
      omnibox::SuggestInventory::SUGGEST_INVENTORY_DEFAULT,
      /*is_on_focus=*/true, /*keyword=*/"",
      searchbox::mojom::InputMethod::kKeyboard);

  EXPECT_EQ(input.focus_type(), metrics::OmniboxFocusType::INTERACTION_FOCUS);

  auto modifiers = searchbox::mojom::ActionModifiers::New();
  handler_->OpenAutocompleteMatch(
      autocomplete_controller_->result().sequence_id(), 2, url,
      /*are_matches_showing=*/true, /*mouse_button=*/1, std::move(modifiers),
      /*via_keyboard=*/false);

  // Assert that the input gets correctly updated for the realbox.
  EXPECT_TRUE(omnibox_edit_model_->GetInputForTesting().IsZeroSuggest());
  EXPECT_EQ(u"", omnibox_edit_model_->GetInputForTesting().text());

  handler_->QueryAutocomplete(
      0, /*tab_id=*/std::nullopt, u"match",
      /*prevent_inline_autocomplete=*/false, 0,
      omnibox::SuggestInventory::SUGGEST_INVENTORY_DEFAULT,
      /*is_on_focus=*/false, /*keyword=*/"",
      searchbox::mojom::InputMethod::kKeyboard);

  // Assert that the input text gets correctly updated for the realbox.
  EXPECT_EQ(u"match", omnibox_edit_model_->GetInputForTesting().text());

  testing::Mock::VerifyAndClearExpectations(omnibox_edit_model_);
  testing::Mock::VerifyAndClearExpectations(autocomplete_controller_);
}

// Verifies that accepting an autocomplete match in the NTP Realbox attaches
// `chrome_navigation_initiator::kNewTabPageRealbox` to the navigation.
//
// Scenario:
//
// - Navigate the active tab via `RealboxOmniboxClient::OnAutocompleteAccept()`.
// - Navigate away so page load metrics are flushed.
// - Verify `Navigation.InitiatorType.All` and
//   `PreloadServingMetrics.UsedInstantLoad.InitiatedByNewTabPageRealbox.ToAll`
//   record the navigation.
IN_PROC_BROWSER_TEST_F(RealboxHandlerTest,
                       OnAutocompleteAcceptAttachesNewTabPageRealboxInitiator) {
  ASSERT_TRUE(embedded_test_server()->Start());
  base::HistogramTester histogram_tester;

  content::WebContents* contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  const GURL destination_url = embedded_test_server()->GetURL("/title1.html");
  content::TestNavigationObserver observer(contents);
  handler_->client()->OnAutocompleteAccept(
      destination_url,
      /*post_content=*/nullptr, ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui::PAGE_TRANSITION_GENERATED,
      omnibox::AutocompleteMatchType::kSearchWhatYouTyped,
      base::TimeTicks::Now(),
      /*destination_url_entered_without_scheme=*/false,
      /*destination_url_entered_with_http_scheme=*/false, u"test query",
      AutocompleteMatch(), AutocompleteMatch());
  observer.Wait();

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title2.html")));

  histogram_tester.ExpectBucketCount(
      "Navigation.InitiatorType.All",
      chrome_navigation_initiator::kNewTabPageRealbox.id(), 1);
  histogram_tester.ExpectTotalCount(
      "PreloadServingMetrics.UsedInstantLoad."
      "InitiatedByNewTabPageRealbox.ToAll",
      1);
}

// Verifies accepting a URL match in Realbox attaches `kNewTabPageRealbox`.
//
// Scenario:
//
// - Navigate the active tab to a URL match (`ui::PAGE_TRANSITION_TYPED`,
//   `kUrlWhatYouTyped`) via `RealboxOmniboxClient::OnAutocompleteAccept()`.
// - Navigate away so page load metrics are flushed.
// - Verify `Navigation.InitiatorType.All` and
//   `PreloadServingMetrics.UsedInstantLoad.InitiatedByNewTabPageRealbox.ToAll`
//   record the navigation.
IN_PROC_BROWSER_TEST_F(
    RealboxHandlerTest,
    OnAutocompleteAcceptUrlMatchAttachesNewTabPageRealboxInitiator) {
  ASSERT_TRUE(embedded_test_server()->Start());
  base::HistogramTester histogram_tester;

  content::WebContents* contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  const GURL destination_url = embedded_test_server()->GetURL("/title1.html");
  content::TestNavigationObserver observer(contents);
  handler_->client()->OnAutocompleteAccept(
      destination_url,
      /*post_content=*/nullptr, ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui::PageTransitionFromInt(ui::PAGE_TRANSITION_TYPED |
                                ui::PAGE_TRANSITION_FROM_ADDRESS_BAR),
      omnibox::AutocompleteMatchType::kUrlWhatYouTyped, base::TimeTicks::Now(),
      /*destination_url_entered_without_scheme=*/true,
      /*destination_url_entered_with_http_scheme=*/false, u"example.com",
      AutocompleteMatch(), AutocompleteMatch());
  observer.Wait();

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL("about:blank")));

  histogram_tester.ExpectUniqueSample(
      "Navigation.InitiatorType.All",
      chrome_navigation_initiator::kNewTabPageRealbox.id(), 1);
  histogram_tester.ExpectTotalCount(
      "PreloadServingMetrics.UsedInstantLoad."
      "InitiatedByNewTabPageRealbox.ToAll",
      1);
  histogram_tester.ExpectTotalCount(
      "PreloadServingMetrics.UsedInstantLoad.InitiatedByOther.ToAll", 0);
}

// Verifies that navigating via `RealboxOmniboxClient::OpenUrl()` attaches
// `chrome_navigation_initiator::kNewTabPageRealbox` to the navigation.
//
// Scenario:
//
// - Navigate the active tab via `RealboxOmniboxClient::OpenUrl()`.
// - Navigate away so page load metrics are flushed.
// - Verify `Navigation.InitiatorType.All` and
//   `PreloadServingMetrics.UsedInstantLoad.InitiatedByNewTabPageRealbox.ToAll`
//   record the navigation.
IN_PROC_BROWSER_TEST_F(RealboxHandlerTest,
                       OpenUrlAttachesNewTabPageRealboxInitiator) {
  ASSERT_TRUE(embedded_test_server()->Start());
  base::HistogramTester histogram_tester;

  content::WebContents* contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  const GURL destination_url = embedded_test_server()->GetURL("/title1.html");
  content::TestNavigationObserver observer(contents);
  handler_->client()->OpenUrl(destination_url,
                              ui::mojom::WindowOpenDisposition::kCurrentTab);
  observer.Wait();

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title2.html")));

  histogram_tester.ExpectBucketCount(
      "Navigation.InitiatorType.All",
      chrome_navigation_initiator::kNewTabPageRealbox.id(), 1);
  histogram_tester.ExpectTotalCount(
      "PreloadServingMetrics.UsedInstantLoad."
      "InitiatedByNewTabPageRealbox.ToAll",
      1);
}

INSTANTIATE_TEST_SUITE_P(All, RealboxHandlerTest, testing::Bool());

// Tests that all Omnibox Pedal vector icons map to an equivalent SVG for use in
// the NTP Realbox.
IN_PROC_BROWSER_TEST_P(RealboxHandlerTest, PedalVectorIcons) {
  std::unordered_map<OmniboxPedalId, scoped_refptr<OmniboxPedal>> pedals =
      GetPedalImplementations(OmniboxPedalProfileType::kOtrWithRegularParent,
                              OmniboxPedalOtrType::kIncognito,
                              /*testing=*/true);
  for (auto const& it : pedals) {
    const scoped_refptr<OmniboxPedal> pedal = it.second;
    const gfx::VectorIcon& vector_icon = pedal->GetVectorIcon();
    const std::string& svg_name =
        handler_->AutocompleteIconToResourceName(vector_icon);
    EXPECT_FALSE(svg_name.empty());
  }
}

// Tests that all Omnibox Action vector icons map to an equivalent SVG for use
// in the NTP Realbox.
IN_PROC_BROWSER_TEST_P(RealboxHandlerTest, ActionVectorIcons) {
  std::vector<scoped_refptr<OmniboxAction>> actions = {
      base::MakeRefCounted<TabSwitchAction>(GURL("test")),
  };
  for (auto const& action : actions) {
    const gfx::VectorIcon& vector_icon = action->GetVectorIcon();
    const std::string& svg_name =
        handler_->AutocompleteIconToResourceName(vector_icon);
    EXPECT_FALSE(svg_name.empty());
  }
}

// Tests that all Omnibox match vector icons map to an equivalent SVG for use in
// the NTP Realbox.
IN_PROC_BROWSER_TEST_P(RealboxHandlerTest, MatchVectorIcons) {
  for (int type =
           static_cast<int>(omnibox::AutocompleteMatchType::kUrlWhatYouTyped);
       type <= static_cast<int>(omnibox::AutocompleteMatchType::kMaxValue);
       type++) {
    AutocompleteMatch match;
    match.type = static_cast<omnibox::AutocompleteMatchType>(type);
    if (match.type == omnibox::AutocompleteMatchType::kStarterPack) {
      // All STARTER_PACK suggestions should have non-empty vector icons.
      for (int starter_pack_id = static_cast<int>(
               template_url_starter_pack_data::StarterPackId::kBookmarks);
           starter_pack_id !=
           static_cast<int>(template_url_starter_pack_data::StarterPackId::
                                kMaxStarterPackId);
           starter_pack_id++) {
        TemplateURLData turl_data;
        turl_data.starter_pack_id = starter_pack_id;
        TemplateURL turl(turl_data);
        const gfx::VectorIcon& vector_icon =
            match.GetVectorIcon(/*is_bookmark=*/false, &turl);
        const std::string& svg_name =
            handler_->AutocompleteIconToResourceName(vector_icon);
        EXPECT_FALSE(svg_name.empty());
      }
    } else {
      const bool is_bookmark = RealboxHandlerTest::GetParam();
      const gfx::VectorIcon& vector_icon = match.GetVectorIcon(is_bookmark);
      const std::string& svg_name =
          handler_->AutocompleteIconToResourceName(vector_icon);
      if (vector_icon.is_empty()) {
        // An empty resource name is effectively a blank icon.
        EXPECT_TRUE(svg_name.empty());
      } else if (is_bookmark) {
        EXPECT_EQ(
            features::IsWebUIRoundedIconsEnabled()
                ? "//resources/cr_components/searchbox/icons/bookmark_cr23.svg"
                : "//resources/cr_components/searchbox/icons/"
                  "bookmark_cr23_old.svg",
            svg_name);
      } else {
        EXPECT_FALSE(svg_name.empty());
      }
    }
  }
}

class RealboxHandlerAbaSearchJourneysTest : public RealboxHandlerTest {
 private:
  base::test::ScopedFeatureList aba_feature_list_{
      contextual_tasks::kABASearchJourneys};
};

// Tests that a realbox search for text the user copied tells Search that the
// query matches a copy.
IN_PROC_BROWSER_TEST_F(RealboxHandlerAbaSearchJourneysTest,
                       SearchForCopiedTextAddsCopyMatchParam) {
  Profile* profile = browser()->GetProfile();
  TemplateURLService* template_url_service =
      TemplateURLServiceFactory::GetForProfile(profile);
  search_test_utils::WaitForTemplateURLServiceToLoad(template_url_service);
  contextual_tasks::SearchJourneyTrackerFactory::GetForProfile(profile)
      ->OnCopyRecorded(SessionID::NewUnique(), /*source_nav_entry_id=*/1,
                       u"how do tides work");

  content::WebContents* contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  content::TestNavigationObserver observer(contents);
  handler_->client()->OnAutocompleteAccept(
      template_url_service->GenerateSearchURLForDefaultSearchProvider(
          u"how do tides work"),
      /*post_content=*/nullptr, ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui::PAGE_TRANSITION_GENERATED,
      omnibox::AutocompleteMatchType::kSearchWhatYouTyped,
      base::TimeTicks::Now(),
      /*destination_url_entered_without_scheme=*/false,
      /*destination_url_entered_with_http_scheme=*/false, u"how do tides work",
      AutocompleteMatch(), AutocompleteMatch());
  observer.Wait();

  std::string copy_match;
  EXPECT_TRUE(net::GetValueForKeyInQuery(observer.last_navigation_url(),
                                         "ictfc", &copy_match));
  EXPECT_EQ(copy_match, "1");
}

class RealboxHandlerSearchCujTest : public RealboxHandlerTest {
 public:
  RealboxHandlerSearchCujTest() {
    search_cuj_features_.InitAndEnableFeatureWithParameters(
        metrics::kSearchJourney,
        {{metrics::kSearchJourneyPostLoadDelay.name, "0s"}});
  }

 private:
  base::test::ScopedFeatureList search_cuj_features_;
};

IN_PROC_BROWSER_TEST_F(RealboxHandlerSearchCujTest,
                       SearchCujEventsForRealboxSearch) {
  ASSERT_TRUE(embedded_test_server()->Start());

  Profile* profile = browser()->GetProfile();
  TemplateURLService* template_url_service =
      TemplateURLServiceFactory::GetForProfile(profile);
  search_test_utils::WaitForTemplateURLServiceToLoad(template_url_service);

  TemplateURLData data;
  data.SetShortName(u"local");
  data.SetKeyword(u"local");
  data.SetURL(
      embedded_test_server()->GetURL("/title1.html?q={searchTerms}").spec());
  TemplateURL* template_url =
      template_url_service->Add(std::make_unique<TemplateURL>(data));
  template_url_service->SetUserSelectedDefaultSearchProvider(template_url);

  int start_count = 0;
  int loaded_count = 0;
  base::RunLoop loaded_run_loop;
  auto start_sub = ui::ElementTracker::GetElementTracker()
                       ->AddCustomEventInAnyContextCallback(
                           kSearchInitiatedFromNtpSearchboxEventId,
                           base::BindLambdaForTesting(
                               [&](ui::TrackedElement*) { ++start_count; }));
  auto loaded_sub =
      ui::ElementTracker::GetElementTracker()
          ->AddCustomEventInAnyContextCallback(
              kSearchResultsLoadedEventId,
              base::BindLambdaForTesting([&](ui::TrackedElement*) {
                ++loaded_count;
                loaded_run_loop.Quit();
              }));

  content::WebContents* contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  auto accept = [&](const GURL& url, omnibox::AutocompleteMatchType type) {
    content::TestNavigationObserver observer(contents);
    handler_->client()->OnAutocompleteAccept(
        url, /*post_content=*/nullptr,
        ui::mojom::WindowOpenDisposition::kCurrentTab,
        ui::PAGE_TRANSITION_GENERATED, type, base::TimeTicks::Now(),
        /*destination_url_entered_without_scheme=*/false,
        /*destination_url_entered_with_http_scheme=*/false, u"cats",
        AutocompleteMatch(), AutocompleteMatch());
    observer.Wait();
  };

  const GURL srp_url =
      template_url_service->GenerateSearchURLForDefaultSearchProvider(u"cats");
  const GURL aim_url = net::AppendQueryParameter(srp_url, "udm", "50");
  const GURL url_match = embedded_test_server()->GetURL("/title2.html");

  // URL match and AI Mode URL do not emit Search journey events.
  accept(url_match, omnibox::AutocompleteMatchType::kUrlWhatYouTyped);
  accept(aim_url, omnibox::AutocompleteMatchType::kSearchWhatYouTyped);
  EXPECT_EQ(start_count, 0);
  EXPECT_EQ(loaded_count, 0);

  // Classic DSE SRP search emits NTP searchbox entry and loaded completion.
  accept(srp_url, omnibox::AutocompleteMatchType::kSearchWhatYouTyped);
  if (loaded_count == 0) {
    loaded_run_loop.Run();
  }
  EXPECT_EQ(start_count, 1);
  EXPECT_EQ(loaded_count, 1);
}
