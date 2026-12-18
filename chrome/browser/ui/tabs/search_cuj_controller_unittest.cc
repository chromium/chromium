// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/search_cuj_controller.h"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "chrome/browser/metrics/critical_user_journeys/features.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/web_contents_tester.h"
#include "net/base/net_errors.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_test_util.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/interaction/safe_castable.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
#include "url/gurl.h"

namespace {

using EntryPoint = SearchCujController::EntryPoint;
using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::Return;
using ::testing::ReturnRef;

constexpr char kSrpUrl[] = "https://search.example/search?q=cats";
constexpr char kSecondSrpUrl[] = "https://search.example/search?q=dogs";
constexpr char kAiModeUdmUrl[] = "https://search.example/search?q=cats&udm=50";
constexpr char kAiModeNemUrl[] = "https://search.example/search?q=cats&nem=143";
constexpr char kNonSrpUrl[] = "https://other.example/page";

class TestBrowserElements : public BrowserElements {
 public:
  DECLARE_SAFE_CAST_TARGET()
  TestBrowserElements(BrowserWindowInterface& browser, ui::ElementContext ctx)
      : BrowserElements(browser), ctx_(ctx) {}
  ui::ElementContext GetContext() override { return ctx_; }

 private:
  const ui::ElementContext ctx_;
};
DEFINE_SAFE_CAST_TARGET(TestBrowserElements)

class SearchCujControllerTest : public ChromeRenderViewHostTestHarness {
 public:
  SearchCujControllerTest()
      : ChromeRenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    TemplateURLServiceFactory::GetInstance()->SetTestingFactoryAndUse(
        profile(),
        base::BindRepeating(&TemplateURLServiceFactory::BuildInstanceFor));
    auto* service = TemplateURLServiceFactory::GetForProfile(profile());
    service->Load();
    TemplateURLData data;
    data.SetURL("https://search.example/search?q={searchTerms}");
    service->SetUserSelectedDefaultSearchProvider(
        service->Add(std::make_unique<TemplateURL>(data)));

    model_ = std::make_unique<TabStripModel>(&delegate_, profile());
    delegate_.SetBrowserWindowInterface(&browser_);
    ON_CALL(browser_, GetTabStripModel()).WillByDefault(Return(model_.get()));
    ON_CALL(browser_, GetUnownedUserDataHost())
        .WillByDefault(ReturnRef(user_data_host_));
    ON_CALL(browser_, GetProfile()).WillByDefault(Return(profile()));
    ON_CALL(browser_, GetType())
        .WillByDefault(Return(BrowserWindowInterface::Type::TYPE_NORMAL));
    elements_.emplace(browser_, ctx_);
    browser_view_.emplace(kBrowserViewElementId, ctx_);
    browser_view_->Show();

    for (auto event : {kSearchInitiatedFromOmniboxEventId,
                       kSearchInitiatedFromNtpSearchboxEventId,
                       kSearchResultsLoadedEventId}) {
      subscriptions_.push_back(
          ui::ElementTracker::GetElementTracker()->AddCustomEventCallback(
              event, ctx_,
              base::BindLambdaForTesting([this, event](ui::TrackedElement*) {
                events_.push_back(event);
                if (on_event_) {
                  on_event_.Run(event);
                }
              })));
    }
  }

  void TearDown() override {
    subscriptions_.clear();
    browser_view_.reset();
    elements_.reset();
    model_->CloseAllTabs();
    delegate_.SetBrowserWindowInterface(nullptr);
    model_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

 protected:
  tabs::TabInterface* AddTab() {
    auto wc =
        content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
    content::WebContentsTester::For(wc.get())->NavigateAndCommit(
        GURL("https://initial.example/"));
    auto* raw = wc.get();
    model_->AppendWebContents(std::move(wc), /*foreground=*/true);
    return model_->GetTabForWebContents(raw);
  }

  void CloseTab(tabs::TabInterface* tab) {
    model_->CloseWebContentsAt(model_->GetIndexOfTab(tab),
                               TabCloseTypes::CLOSE_USER_GESTURE);
  }

  auto StartSearch(content::WebContents* wc,
                   const char* url,
                   EntryPoint entry = EntryPoint::kOmnibox,
                   bool auto_advance = true) {
    auto nav =
        content::NavigationSimulator::CreateBrowserInitiated(GURL(url), wc);
    nav->SetAutoAdvance(auto_advance);
    nav->Start();
    SearchCujController::MaybeStartSearch(entry, nav->GetNavigationHandle());
    return nav;
  }

  void Advance(int seconds) {
    task_environment()->FastForwardBy(base::Seconds(seconds));
  }
  auto TakeEvents() { return std::exchange(events_, {}); }

  const ui::ElementContext ctx_ =
      ui::ElementContext::CreateFakeContextForTesting(1);
  ui::UnownedUserDataHost user_data_host_;
  testing::NiceMock<MockBrowserWindowInterface> browser_;
  TestTabStripModelDelegate delegate_;
  std::unique_ptr<TabStripModel> model_;
  std::optional<TestBrowserElements> elements_;
  std::optional<ui::test::TestElement> browser_view_;
  std::vector<ui::CustomElementEventType> events_;
  base::RepeatingCallback<void(ui::CustomElementEventType)> on_event_;
  std::vector<base::CallbackListSubscription> subscriptions_;
  const tabs::TabModel::PreventFeatureInitializationForTesting prevent_;
};

TEST_F(SearchCujControllerTest, HappyPathAndZeroDelayOverride) {
  auto* wc = AddTab()->GetContents();
  StartSearch(wc, kSrpUrl)->Commit();
  Advance(4);
  EXPECT_THAT(TakeEvents(), ElementsAre(kSearchInitiatedFromOmniboxEventId));
  Advance(1);
  EXPECT_THAT(TakeEvents(), ElementsAre(kSearchResultsLoadedEventId));
  EXPECT_FALSE(SearchCujController::FromWebContents(wc));

  base::test::ScopedFeatureList features;
  features.InitAndEnableFeatureWithParameters(
      metrics::kSearchJourney,
      {{metrics::kSearchJourneyPostLoadDelay.name, "0s"}});
  StartSearch(wc, kSecondSrpUrl, EntryPoint::kNtpSearchbox)->Commit();
  Advance(0);
  EXPECT_THAT(TakeEvents(), ElementsAre(kSearchInitiatedFromNtpSearchboxEventId,
                                        kSearchResultsLoadedEventId));
}

TEST_F(SearchCujControllerTest, DeferredOnLoadAndDidFailLoad) {
  base::test::ScopedFeatureList features;
  features.InitAndEnableFeatureWithParameters(
      metrics::kSearchJourney,
      {{metrics::kSearchJourneyPostLoadDelay.name, "0s"}});
  auto* wc = AddTab()->GetContents();
  auto commit_keep_loading = [](content::NavigationSimulator& nav) {
    nav.ReadyToCommit();
    nav.SetKeepLoading(true);
    nav.Commit();
  };

  // Pre-commit DidFailLoad does not cancel; deferred onload completes.
  auto nav = StartSearch(wc, kSrpUrl, EntryPoint::kOmnibox, false);
  content::WebContentsTester::For(wc)->TestDidFailLoadWithError(
      GURL("https://initial.example/"), net::ERR_ABORTED);
  commit_keep_loading(*nav);
  EXPECT_THAT(TakeEvents(), ElementsAre(kSearchInitiatedFromOmniboxEventId));
  nav->StopLoading();
  Advance(0);
  EXPECT_THAT(TakeEvents(), ElementsAre(kSearchResultsLoadedEventId));

  // Post-commit primary-main-frame DidFailLoad cancels before onload.
  auto fail = StartSearch(wc, kSecondSrpUrl, EntryPoint::kNtpSearchbox, false);
  commit_keep_loading(*fail);
  content::WebContentsTester::For(wc)->TestDidFailLoadWithError(
      GURL(kSecondSrpUrl), net::ERR_ABORTED);
  EXPECT_FALSE(SearchCujController::FromWebContents(wc));
  fail->StopLoading();
  Advance(10);
  EXPECT_THAT(TakeEvents(),
              ElementsAre(kSearchInitiatedFromNtpSearchboxEventId));
}

TEST_F(SearchCujControllerTest, ExclusionsRedirectsAndCancellations) {
  using Disp = ui::mojom::WindowOpenDisposition;
  for (Disp d : {Disp::kCurrentTab, Disp::kNewForegroundTab, Disp::kNewWindow,
                 Disp::kNewSplitView}) {
    EXPECT_TRUE(SearchCujController::IsForegroundDisposition(d));
  }
  for (Disp d :
       {Disp::kNewBackgroundTab, Disp::kOffTheRecord, Disp::kNewPopup}) {
    EXPECT_FALSE(SearchCujController::IsForegroundDisposition(d));
  }

  auto* wc = AddTab()->GetContents();
  SearchCujController::MaybeStartSearch(EntryPoint::kOmnibox, nullptr);
  for (const char* url : {kAiModeUdmUrl, kAiModeNemUrl, kNonSrpUrl}) {
    StartSearch(wc, url)->Commit();
  }
  Advance(10);
  EXPECT_THAT(TakeEvents(), IsEmpty());

  // Redirects away from SRP, error pages, and navigating away cancel tracking.
  for (const char* redirect : {kNonSrpUrl, kAiModeUdmUrl}) {
    auto nav = StartSearch(wc, kSrpUrl);
    nav->Redirect(GURL(redirect));
    nav->Commit();
    Advance(10);
    EXPECT_THAT(TakeEvents(), ElementsAre(kSearchInitiatedFromOmniboxEventId));
  }
  auto err = StartSearch(wc, kSrpUrl);
  err->Fail(net::ERR_CONNECTION_REFUSED);
  err->CommitErrorPage();
  Advance(10);
  EXPECT_THAT(TakeEvents(), ElementsAre(kSearchInitiatedFromOmniboxEventId));

  StartSearch(wc, kSrpUrl)->Commit();
  Advance(2);
  content::WebContentsTester::For(wc)->NavigateAndCommit(GURL(kNonSrpUrl));
  Advance(10);
  EXPECT_THAT(TakeEvents(), ElementsAre(kSearchInitiatedFromOmniboxEventId));
}

TEST_F(SearchCujControllerTest, PreemptionTabCloseAndReentrantDestruction) {
  auto* wc = AddTab()->GetContents();
  StartSearch(wc, kSrpUrl)->Commit();
  Advance(3);
  StartSearch(wc, kSecondSrpUrl, EntryPoint::kNtpSearchbox)->Commit();
  Advance(3);
  EXPECT_THAT(TakeEvents(),
              ElementsAre(kSearchInitiatedFromOmniboxEventId,
                          kSearchInitiatedFromNtpSearchboxEventId));
  Advance(2);
  EXPECT_THAT(TakeEvents(), ElementsAre(kSearchResultsLoadedEventId));

  auto* closing = AddTab();
  StartSearch(closing->GetContents(), kSrpUrl)->Commit();
  Advance(2);
  CloseTab(closing);
  Advance(10);
  EXPECT_THAT(TakeEvents(), ElementsAre(kSearchInitiatedFromOmniboxEventId));

  for (auto close_on :
       {kSearchInitiatedFromOmniboxEventId, kSearchResultsLoadedEventId}) {
    auto* tab = AddTab();
    on_event_ = base::BindLambdaForTesting([&](ui::CustomElementEventType e) {
      if (e == close_on) {
        CloseTab(tab);
      }
    });
    auto nav = StartSearch(tab->GetContents(), kSrpUrl);
    if (close_on == kSearchResultsLoadedEventId) {
      nav->Commit();
      Advance(5);
      EXPECT_THAT(TakeEvents(), ElementsAre(kSearchInitiatedFromOmniboxEventId,
                                            kSearchResultsLoadedEventId));
    } else {
      EXPECT_THAT(TakeEvents(),
                  ElementsAre(kSearchInitiatedFromOmniboxEventId));
    }
    on_event_.Reset();
  }
}

}  // namespace
