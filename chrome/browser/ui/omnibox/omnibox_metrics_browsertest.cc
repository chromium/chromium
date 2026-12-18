// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>

#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/autocomplete/chrome_autocomplete_scheme_classifier.h"
#include "chrome/browser/metrics/critical_user_journeys/features.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/omnibox_view.h"
#include "chrome/browser/ui/search/omnibox_utils.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/search_test_utils.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/omnibox/browser/autocomplete_controller.h"
#include "components/omnibox/browser/autocomplete_input.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "components/omnibox/browser/autocomplete_result.h"
#include "components/search_engines/search_engine_type.h"
#include "components/search_engines/template_url_service.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "third_party/metrics_proto/omnibox_event.pb.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"

using metrics::OmniboxEventProto;
using ui_test_utils::WaitForAutocompleteDone;

class OmniboxMetricsTest : public InProcessBrowserTest {
 public:
  OmniboxMetricsTest() = default;
  ~OmniboxMetricsTest() override = default;

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();

    // The omnibox suggestion results depend on the TemplateURLService being
    // loaded. Make sure it is loaded so that the autocomplete results are
    // consistent.
    search_test_utils::WaitForTemplateURLServiceToLoad(
        TemplateURLServiceFactory::GetForProfile(browser()->GetProfile()));

    // Prevent the stop timer from killing the hints fetch early, which might
    // cause test flakiness due to timeout.
    controller()->config_.stop_timer_duration = base::Seconds(30);
  }

 protected:
  AutocompleteController* controller() {
    return BrowserWindow::FromBrowser(browser())
        ->GetLocationBar()
        ->GetOmniboxController()
        ->autocomplete_controller();
  }

  OmniboxEditModel* model() {
    return BrowserWindow::FromBrowser(browser())
        ->GetLocationBar()
        ->GetOmniboxController()
        ->edit_model();
  }
};

IN_PROC_BROWSER_TEST_F(OmniboxMetricsTest, LogSearchEngineUsed) {
  AutocompleteInput input(
      u"z", metrics::OmniboxEventProto::NTP,
      ChromeAutocompleteSchemeClassifier(browser()->GetProfile()));
  controller()->Start(input);
  WaitForAutocompleteDone(browser());
  EXPECT_TRUE(controller()->done());

  const AutocompleteResult& result = controller()->result();
  ASSERT_FALSE(result.empty());
  const AutocompleteMatch& match = result.match_at(0);
  EXPECT_EQ(u"google.com", match.keyword);
  EXPECT_EQ(u"z", match.fill_into_edit);
  EXPECT_EQ(omnibox::AutocompleteMatchType::kSearchWhatYouTyped,
            result.match_at(0).type);

  base::HistogramTester histogram_tester;
  model()->SetPopupSelection(OmniboxPopupSelection(0));
  model()->OpenCurrentSelection(base::TimeTicks(),
                                ui::mojom::WindowOpenDisposition::kCurrentTab);
  WaitForAutocompleteDone(browser());
  EXPECT_TRUE(controller()->done());

  histogram_tester.ExpectUniqueSample("Omnibox.SearchEngineType",
                                      SEARCH_ENGINE_GOOGLE, 1);
  histogram_tester.ExpectUniqueSample(
      "Omnibox.SearchEngineType.Fallback.DefaultSearchProvider",
      SEARCH_ENGINE_GOOGLE, 1);
}

IN_PROC_BROWSER_TEST_F(OmniboxMetricsTest, LogSearchEngineUsed_PostNavigation) {
  ASSERT_TRUE(embedded_test_server()->Start());

  TemplateURLService* template_url_service =
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
  TemplateURLData data;
  data.SetShortName(u"custom");
  data.SetKeyword(u"custom");
  data.SetURL(
      embedded_test_server()
          ->GetURL(
              "/server-redirect?https://www.google.com/search?q={searchTerms}")
          .spec());
  TemplateURL* template_url =
      template_url_service->Add(std::make_unique<TemplateURL>(data));
  template_url_service->SetUserSelectedDefaultSearchProvider(template_url);

  AutocompleteInput input(
      u"z", metrics::OmniboxEventProto::NTP,
      ChromeAutocompleteSchemeClassifier(browser()->GetProfile()));
  controller()->Start(input);
  WaitForAutocompleteDone(browser());
  EXPECT_TRUE(controller()->done());

  base::HistogramTester histogram_tester;
  model()->SetPopupSelection(OmniboxPopupSelection(0));
  model()->OpenCurrentSelection(base::TimeTicks(),
                                ui::mojom::WindowOpenDisposition::kCurrentTab);

  content::WaitForLoadStop(
      browser()->GetTabStripModel()->GetActiveWebContents());

  histogram_tester.ExpectUniqueSample("Omnibox.SearchEngineType",
                                      SEARCH_ENGINE_OTHER, 1);
  histogram_tester.ExpectUniqueSample("Omnibox.SearchEngineType.PostNavigation",
                                      SEARCH_ENGINE_GOOGLE, 1);
}

IN_PROC_BROWSER_TEST_F(OmniboxMetricsTest,
                       PickUpCujEventsForHistoryAndBookmarkMatches) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url = embedded_test_server()->GetURL("/title1.html");
  OmniboxClient* client = BrowserWindow::FromBrowser(browser())
                              ->GetLocationBar()
                              ->GetOmniboxController()
                              ->client();
  ASSERT_NE(client, nullptr);

  int enter_count = 0;
  auto enter_sub = ui::ElementTracker::GetElementTracker()
                       ->AddCustomEventInAnyContextCallback(
                           kPickUpEnteredViaOmniboxHistoryEventId,
                           base::BindLambdaForTesting(
                               [&](ui::TrackedElement*) { ++enter_count; }));

  auto accept = [&](omnibox::AutocompleteMatchType type,
                    ui::mojom::WindowOpenDisposition disposition) {
    AutocompleteMatch match;
    match.type = type;
    match.destination_url = url;
    client->OnAutocompleteAccept(
        url, nullptr, disposition,
        ui::PageTransitionFromInt(ui::PAGE_TRANSITION_TYPED |
                                  ui::PAGE_TRANSITION_FROM_ADDRESS_BAR),
        type, base::TimeTicks::Now(), false, false, u"example", match,
        AutocompleteMatch());
  };

  for (auto excluded : {omnibox::AutocompleteMatchType::kSearchWhatYouTyped,
                        omnibox::AutocompleteMatchType::kSearchHistory,
                        omnibox::AutocompleteMatchType::kSearchSuggest,
                        omnibox::AutocompleteMatchType::kUrlWhatYouTyped,
                        omnibox::AutocompleteMatchType::kHistoryCluster}) {
    accept(excluded, ui::mojom::WindowOpenDisposition::kCurrentTab);
  }
  EXPECT_EQ(enter_count, 0);

  accept(omnibox::AutocompleteMatchType::kBookmarkTitle,
         ui::mojom::WindowOpenDisposition::kNewForegroundTab);
  accept(omnibox::AutocompleteMatchType::kHistoryUrl,
         ui::mojom::WindowOpenDisposition::kCurrentTab);
  EXPECT_EQ(enter_count, 2);
}

class OmniboxMetricsSearchCujTest : public OmniboxMetricsTest {
 public:
  OmniboxMetricsSearchCujTest() {
    features_.InitAndEnableFeatureWithParameters(
        metrics::kSearchJourney,
        {{metrics::kSearchJourneyPostLoadDelay.name, "0s"}});
  }

 private:
  base::test::ScopedFeatureList features_;
};

IN_PROC_BROWSER_TEST_F(OmniboxMetricsSearchCujTest,
                       SearchCujEventsForOmniboxSearch) {
  ASSERT_TRUE(embedded_test_server()->Start());

  TemplateURLService* template_url_service =
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
  TemplateURLData data;
  data.SetShortName(u"local");
  data.SetKeyword(u"local");
  data.SetURL(
      embedded_test_server()->GetURL("/title1.html?q={searchTerms}").spec());
  TemplateURL* template_url =
      template_url_service->Add(std::make_unique<TemplateURL>(data));
  template_url_service->SetUserSelectedDefaultSearchProvider(template_url);

  OmniboxClient* client = BrowserWindow::FromBrowser(browser())
                              ->GetLocationBar()
                              ->GetOmniboxController()
                              ->client();
  ASSERT_NE(client, nullptr);

  int start_count = 0;
  int loaded_count = 0;
  base::RunLoop loaded_run_loop;
  auto start_sub = ui::ElementTracker::GetElementTracker()
                       ->AddCustomEventInAnyContextCallback(
                           kSearchInitiatedFromOmniboxEventId,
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

  auto accept = [&](const GURL& url, omnibox::AutocompleteMatchType type,
                    ui::mojom::WindowOpenDisposition disposition) {
    AutocompleteMatch match;
    match.type = type;
    match.destination_url = url;
    client->OnAutocompleteAccept(
        url, nullptr, disposition,
        ui::PageTransitionFromInt(ui::PAGE_TRANSITION_GENERATED |
                                  ui::PAGE_TRANSITION_FROM_ADDRESS_BAR),
        type, base::TimeTicks::Now(), false, false, u"cats", match,
        AutocompleteMatch());
  };

  const GURL srp_url =
      template_url_service->GenerateSearchURLForDefaultSearchProvider(u"cats");
  const GURL non_srp_url = embedded_test_server()->GetURL("/title2.html");

  // Non-search match and background tab disposition do not emit events.
  accept(non_srp_url, omnibox::AutocompleteMatchType::kUrlWhatYouTyped,
         ui::mojom::WindowOpenDisposition::kCurrentTab);
  content::WaitForLoadStop(
      browser()->GetTabStripModel()->GetActiveWebContents());
  accept(srp_url, omnibox::AutocompleteMatchType::kSearchWhatYouTyped,
         ui::mojom::WindowOpenDisposition::kNewBackgroundTab);
  EXPECT_EQ(start_count, 0);
  EXPECT_EQ(loaded_count, 0);

  // Foreground classic DSE search emits entry and loaded completion events.
  accept(srp_url, omnibox::AutocompleteMatchType::kSearchWhatYouTyped,
         ui::mojom::WindowOpenDisposition::kCurrentTab);
  loaded_run_loop.Run();
  EXPECT_EQ(start_count, 1);
  EXPECT_EQ(loaded_count, 1);
}
