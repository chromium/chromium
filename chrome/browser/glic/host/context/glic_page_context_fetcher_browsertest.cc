// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/context/glic_page_context_fetcher.h"

#include "base/scoped_observation.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/types/expected.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/common/chrome_features.h"
#include "components/actor/core/aggregated_journal.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/page_content_annotations/content/page_context_fetcher.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace glic {
namespace {

class PageContextJournalObserver : public actor::AggregatedJournal::Observer {
 public:
  void WillAddJournalEntry(
      const actor::AggregatedJournal::Entry& entry) override {
    if (entry.data) {
      if (entry.data->event == "GlicFetchPageContext") {
        saw_fetch_page_context_ = true;
      } else if (entry.data->event == "GrabAPC") {
        saw_grab_apc_ = true;
      }
    }
    if (entry.annotated_page_content.has_value()) {
      saw_annotated_page_content_ = true;
    }
  }

  bool saw_fetch_page_context() const { return saw_fetch_page_context_; }
  bool saw_grab_apc() const { return saw_grab_apc_; }
  bool saw_annotated_page_content() const {
    return saw_annotated_page_content_;
  }

 private:
  bool saw_fetch_page_context_ = false;
  bool saw_grab_apc_ = false;
  bool saw_annotated_page_content_ = false;
};

class GlicPageContextFetcherBrowserTest : public GlicBrowserTest {
 public:
  GlicPageContextFetcherBrowserTest() {
    feature_list_.InitAndEnableFeature(features::kGlicActor);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Regression test for b/598604220. Verifies that `glic::FetchPageContext()`
// logs the `GlicFetchPageContext` event, progress-listener `GrabAPC` event, and
// annotated page content to the actor journal across desktop and Android.
IN_PROC_BROWSER_TEST_F(GlicPageContextFetcherBrowserTest,
                       LogsFetchPageContextToActorJournal) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(content::NavigateToURL(tab->GetContents(), GetSimpleTestUrl()));

  actor::ActorKeyedService* actor_service =
      actor::ActorKeyedService::Get(GetProfile());
  ASSERT_TRUE(actor_service);

  PageContextJournalObserver observer;
  base::ScopedObservation<actor::AggregatedJournal,
                          actor::AggregatedJournal::Observer>
      journal_observation(&observer);
  journal_observation.Observe(&actor_service->GetJournal());

  auto options = mojom::TabContextOptions::New();
  options->annotated_page_content = true;

  base::test::TestFuture<
      base::expected<mojom::GetContextResultPtr,
                     page_content_annotations::FetchPageContextErrorDetails>>
      future;
  FetchPageContext(tab, *options, future.GetCallback(),
                   /*progress_listener=*/nullptr,
                   /*is_screenshot_annotated=*/false,
                   UrlChangePolicy::kAllowSameDocument);

  auto result = future.Take();
  ASSERT_TRUE(result.has_value());
  ASSERT_TRUE(result.value()->is_tab_context());
  EXPECT_TRUE(result.value()->get_tab_context()->annotated_page_data);
  EXPECT_TRUE(observer.saw_fetch_page_context());
  EXPECT_TRUE(observer.saw_grab_apc());
  EXPECT_TRUE(observer.saw_annotated_page_content());
}

}  // namespace
}  // namespace glic
