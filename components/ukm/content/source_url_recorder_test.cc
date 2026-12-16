// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/ukm/content/source_url_recorder.h"

#include <cstddef>
#include <set>
#include <vector>

#include "base/strings/stringprintf.h"
#include "base/test/scoped_feature_list.h"
#include "components/ukm/test_ukm_recorder.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "net/url_request/url_request.h"
#include "services/metrics/public/cpp/ukm_recorder.h"
#include "services/metrics/public/cpp/ukm_source.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/metrics_proto/ukm/source.pb.h"
#include "url/gurl.h"

using content::NavigationSimulator;

namespace {

// A TestAutoSetUkmRecorder that records which sources were marked for deletion.
class DeletionTrackingUkmRecorder : public ukm::TestAutoSetUkmRecorder {
 public:
  void MarkSourceForDeletion(ukm::SourceId source_id) override {
    marked_for_deletion_.insert(source_id);
    ukm::TestAutoSetUkmRecorder::MarkSourceForDeletion(source_id);
  }

  bool IsMarkedForDeletion(ukm::SourceId source_id) const {
    return marked_for_deletion_.contains(source_id);
  }

 private:
  std::set<ukm::SourceId> marked_for_deletion_;
};

}  // namespace

class SourceUrlRecorderWebContentsObserverTest
    : public content::RenderViewHostTestHarness {
 public:
  void SetUp() override {
    content::RenderViewHostTestHarness::SetUp();
    ukm::InitializeSourceUrlRecorderForWebContents(web_contents());
  }

  GURL GetAssociatedURLForWebContentsDocument() {
    const ukm::UkmSource* src = test_ukm_recorder_.GetSourceForSourceId(
        web_contents()->GetPrimaryMainFrame()->GetPageUkmSourceId());
    return src ? src->url() : GURL();
  }

  // Returns the id of the NAVIGATION_ID source recorded for `url`, or
  // kInvalidSourceId if there is none.
  ukm::SourceId GetNavigationSourceIdForUrl(const GURL& url) {
    for (const auto& [source_id, source] : test_ukm_recorder_.GetSources()) {
      if (ukm::GetSourceIdType(source_id) ==
              ukm::SourceIdObj::Type::NAVIGATION_ID &&
          source->url() == url) {
        return source_id;
      }
    }
    return ukm::kInvalidSourceId;
  }

 protected:
  DeletionTrackingUkmRecorder test_ukm_recorder_;
};

TEST_F(SourceUrlRecorderWebContentsObserverTest, Basic) {
  GURL url("https://www.example.com/");
  NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(), url);

  const auto& sources = test_ukm_recorder_.GetSources();
  // Expect two sources, one for navigation, one for document.
  EXPECT_EQ(2ul, sources.size());
  for (const auto& kv : sources) {
    EXPECT_EQ(url, kv.second->url());
    EXPECT_EQ(1u, kv.second->urls().size());
  }
}

TEST_F(SourceUrlRecorderWebContentsObserverTest, InitialUrl) {
  GURL initial_url("https://www.a.com/");
  GURL final_url("https://www.b.com/");
  auto simulator =
      NavigationSimulator::CreateRendererInitiated(initial_url, main_rfh());
  simulator->Start();
  simulator->Redirect(final_url);
  simulator->Commit();

  EXPECT_EQ(final_url, GetAssociatedURLForWebContentsDocument());

  const auto& sources = test_ukm_recorder_.GetSources();

  // Expect two sources, one each for navigation and document (redirect URLs
  // are recorded on the navigation source rather than a separate REDIRECT_ID
  // source).
  EXPECT_EQ(2ul, sources.size());
  size_t navigation_type_source_count = 0;
  size_t document_type_source_count = 0;
  for (const auto& kv : sources) {
    if (ukm::GetSourceIdType(kv.first) ==
        ukm::SourceIdObj::Type::NAVIGATION_ID) {
      // The navigation source has both URLs.
      EXPECT_THAT(kv.second->urls(),
                  testing::ElementsAre(initial_url, final_url));
      navigation_type_source_count++;
    }
    if (ukm::GetSourceIdType(kv.first) == ukm::SourceIdObj::Type::DEFAULT) {
      // The document source has the final URL which is one set on the
      // committed document.
      EXPECT_THAT(kv.second->urls(), testing::ElementsAre(final_url));
      document_type_source_count++;
    }
  }
  EXPECT_EQ(1u, navigation_type_source_count);
  EXPECT_EQ(1u, document_type_source_count);
}

TEST_F(SourceUrlRecorderWebContentsObserverTest, FullRedirectChain) {
  GURL initial_url("https://www.a.com/");
  GURL intermediate_url1("https://www.intermediate1.com/");
  GURL intermediate_url2("https://www.intermediate2.com/");
  GURL final_url("https://www.b.com/");

  auto simulator =
      NavigationSimulator::CreateRendererInitiated(initial_url, main_rfh());
  simulator->Start();
  simulator->Redirect(intermediate_url1);
  simulator->Redirect(intermediate_url2);
  simulator->Redirect(final_url);
  simulator->Commit();

  EXPECT_EQ(final_url, GetAssociatedURLForWebContentsDocument());

  const auto& sources = test_ukm_recorder_.GetSources();
  size_t navigation_type_source_count = 0;
  for (const auto& kv : sources) {
    if (ukm::GetSourceIdType(kv.first) ==
        ukm::SourceIdObj::Type::NAVIGATION_ID) {
      EXPECT_THAT(kv.second->urls(),
                  testing::ElementsAre(initial_url, intermediate_url1,
                                       intermediate_url2, final_url));
      navigation_type_source_count++;
    }
  }
  EXPECT_EQ(1u, navigation_type_source_count);
}

TEST_F(SourceUrlRecorderWebContentsObserverTest,
       MaxRedirectsPreservesFinalUrl) {
  std::vector<GURL> expected_urls;
  expected_urls.reserve(net::URLRequest::kMaxRedirects + 1);
  expected_urls.emplace_back("https://www.hop0.com/");

  auto simulator = NavigationSimulator::CreateRendererInitiated(
      expected_urls.front(), main_rfh());
  simulator->Start();
  for (int hop = 1; hop <= net::URLRequest::kMaxRedirects; ++hop) {
    GURL redirect_url(base::StringPrintf("https://www.hop%d.com/", hop));
    expected_urls.push_back(redirect_url);
    simulator->Redirect(redirect_url);
  }
  simulator->Commit();

  const GURL& final_url = expected_urls.back();
  EXPECT_EQ(final_url, GetAssociatedURLForWebContentsDocument());

  size_t navigation_type_source_count = 0;
  for (const auto& [source_id, source] : test_ukm_recorder_.GetSources()) {
    if (ukm::GetSourceIdType(source_id) ==
        ukm::SourceIdObj::Type::NAVIGATION_ID) {
      EXPECT_EQ(expected_urls, source->urls());
      EXPECT_EQ(final_url, source->url());
      navigation_type_source_count++;
    }
  }
  EXPECT_EQ(1u, navigation_type_source_count);
}

TEST_F(SourceUrlRecorderWebContentsObserverTest,
       RedirectChainExceedingCapPreservesFinalUrl) {
  constexpr size_t kExpectedCap = net::URLRequest::kMaxRedirects + 1;

  // Test chains exceeding the cap by 1 and 2 URLs (22 and 23 URLs, e.g. from
  // redispatched navigations carrying prior redirects).
  for (int total_redirects : {net::URLRequest::kMaxRedirects + 1,
                              net::URLRequest::kMaxRedirects + 2}) {
    SCOPED_TRACE(total_redirects);

    std::vector<GURL> all_urls;
    all_urls.reserve(total_redirects + 1);
    all_urls.emplace_back("https://www.hop0.com/");

    auto simulator = NavigationSimulator::CreateRendererInitiated(
        all_urls.front(), main_rfh());
    simulator->Start();
    const ukm::SourceId nav_source_id = ukm::ConvertToSourceId(
        simulator->GetNavigationHandle()->GetNavigationId(),
        ukm::SourceIdType::NAVIGATION_ID);
    for (int hop = 1; hop <= total_redirects; ++hop) {
      GURL redirect_url(base::StringPrintf("https://www.hop%d.com/", hop));
      all_urls.push_back(redirect_url);
      simulator->Redirect(redirect_url);
    }
    simulator->Commit();

    const GURL& final_url = all_urls.back();
    EXPECT_EQ(final_url, GetAssociatedURLForWebContentsDocument());

    std::vector<GURL> expected_urls(all_urls.begin(),
                                    all_urls.begin() + (kExpectedCap - 1));
    expected_urls.push_back(final_url);

    const ukm::UkmSource* nav_source =
        test_ukm_recorder_.GetSourceForSourceId(nav_source_id);
    ASSERT_NE(nullptr, nav_source);
    EXPECT_EQ(expected_urls, nav_source->urls());
    EXPECT_EQ(kExpectedCap, nav_source->urls().size());
    EXPECT_EQ(final_url, nav_source->url());
  }
}

TEST_F(SourceUrlRecorderWebContentsObserverTest, IgnoreUrlInSubframe) {
  GURL main_frame_url("https://www.example.com/");
  GURL sub_frame_url("https://www.example.com/iframe.html");
  NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                    main_frame_url);
  NavigationSimulator::NavigateAndCommitFromDocument(
      sub_frame_url,
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("subframe"));

  const auto& sources = test_ukm_recorder_.GetSources();

  // Expect two sources created, one for navigation and one for document, both
  // should have the URL of the main frame.
  EXPECT_EQ(2ul, sources.size());
  for (const auto& kv : sources) {
    EXPECT_EQ(main_frame_url, kv.second->url());
    EXPECT_EQ(1u, kv.second->urls().size());
  }

  EXPECT_EQ(main_frame_url, GetAssociatedURLForWebContentsDocument());
}

TEST_F(SourceUrlRecorderWebContentsObserverTest, SameDocumentNavigation) {
  GURL url1("https://www.example.com/1");
  GURL url2("https://www.example.com/2");
  GURL same_document_url1("https://www.example.com/#samedocument1");
  GURL same_document_url2("https://www.example.com/#samedocument2");
  NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(), url1);
  NavigationSimulator::CreateRendererInitiated(same_document_url1, main_rfh())
      ->CommitSameDocument();
  NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(), url2);
  NavigationSimulator::CreateRendererInitiated(same_document_url2, main_rfh())
      ->CommitSameDocument();

  EXPECT_EQ(same_document_url2, web_contents()->GetLastCommittedURL());

  // Serialize each source so we can verify expectations below.
  ukm::Source full_nav_source1, full_nav_source2, same_doc_source1,
      same_doc_source2;

  // We expect 6 sources to be created, 4 of which are from the 4 committed
  // navigations, and 2 of which are from the 2 created Document instance.
  EXPECT_EQ(6ul, test_ukm_recorder_.GetSources().size());

  for (auto& kv : test_ukm_recorder_.GetSources()) {
    // Populate protos from the navigation sources.
    if (ukm::GetSourceIdType(kv.first) != ukm::SourceIdObj::Type::NAVIGATION_ID)
      continue;

    if (kv.second->url() == url1) {
      kv.second->PopulateProto(&full_nav_source1);
    } else if (kv.second->url() == url2) {
      kv.second->PopulateProto(&full_nav_source2);
    } else if (kv.second->url() == same_document_url1) {
      kv.second->PopulateProto(&same_doc_source1);
    } else if (kv.second->url() == same_document_url2) {
      kv.second->PopulateProto(&same_doc_source2);
    } else {
      FAIL() << "Encountered unexpected source.";
    }
  }

  // The first navigation was a non-same-document navigation to url1. As such,
  // it shouldn't have any previous source ids.
  EXPECT_EQ(url1, full_nav_source1.urls(0).url());
  EXPECT_TRUE(full_nav_source1.has_id());
  EXPECT_FALSE(full_nav_source1.is_same_document_navigation());
  EXPECT_FALSE(full_nav_source1.has_previous_source_id());
  EXPECT_FALSE(full_nav_source1.has_previous_same_document_source_id());
  EXPECT_TRUE(full_nav_source1.has_navigation_time_msec());

  // The second navigation was a same-document navigation to
  // same_document_url1. It should have a previous_source_id that points to
  // url1's source, but no previous_same_document_source_id.
  EXPECT_EQ(same_document_url1, same_doc_source1.urls(0).url());
  EXPECT_TRUE(same_doc_source1.has_id());
  EXPECT_TRUE(same_doc_source1.is_same_document_navigation());
  EXPECT_EQ(full_nav_source1.id(), same_doc_source1.previous_source_id());
  EXPECT_FALSE(same_doc_source1.has_previous_same_document_source_id());
  EXPECT_TRUE(same_doc_source1.has_navigation_time_msec());

  // The third navigation was a non-same-document navigation to url2. It should
  // have a previous_source_id pointing to the source for url1, and a
  // previous_same_document_source_id pointing to the source for
  // same_document_url1.
  EXPECT_EQ(url2, full_nav_source2.urls(0).url());
  EXPECT_TRUE(full_nav_source2.has_id());
  EXPECT_FALSE(full_nav_source2.is_same_document_navigation());
  EXPECT_EQ(full_nav_source1.id(), full_nav_source2.previous_source_id());
  EXPECT_EQ(same_doc_source1.id(),
            full_nav_source2.previous_same_document_source_id());
  EXPECT_TRUE(full_nav_source2.has_navigation_time_msec());

  // The fourth navigation was a same-document navigation to
  // same_document_url2. It should have a previous_source_id pointing to the
  // source for url2, and no previous_same_document_source_id.
  EXPECT_EQ(same_document_url2, same_doc_source2.urls(0).url());
  EXPECT_TRUE(same_doc_source2.has_id());
  EXPECT_TRUE(same_doc_source2.is_same_document_navigation());
  EXPECT_EQ(full_nav_source2.id(), same_doc_source2.previous_source_id());
  EXPECT_FALSE(same_doc_source2.has_previous_same_document_source_id());
  EXPECT_TRUE(same_doc_source2.has_navigation_time_msec());

  EXPECT_EQ(url2, GetAssociatedURLForWebContentsDocument());

  // The recorded time of each navigation should increase monotonically.
  EXPECT_LE(full_nav_source1.navigation_time_msec(),
            same_doc_source1.navigation_time_msec());
  EXPECT_LE(same_doc_source1.navigation_time_msec(),
            full_nav_source2.navigation_time_msec());
  EXPECT_LE(full_nav_source2.navigation_time_msec(),
            same_doc_source2.navigation_time_msec());
}

TEST_F(SourceUrlRecorderWebContentsObserverTest,
       WebContentsDestroyedMarksFullNavigationSource) {
  GURL url("https://www.example.com/");
  NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(), url);
  const ukm::SourceId full_nav_source_id = GetNavigationSourceIdForUrl(url);
  ASSERT_NE(ukm::kInvalidSourceId, full_nav_source_id);
  EXPECT_FALSE(test_ukm_recorder_.IsMarkedForDeletion(full_nav_source_id));

  DeleteContents();

  EXPECT_TRUE(test_ukm_recorder_.IsMarkedForDeletion(full_nav_source_id));
}

// Regression test for crbug.com/592201795: after a same-document navigation,
// closing the tab must also mark the source of the full navigation, not only
// the source of the same-document navigation.
TEST_F(SourceUrlRecorderWebContentsObserverTest,
       WebContentsDestroyedAfterSameDocumentMarksAllSources) {
  GURL url("https://www.example.com/");
  GURL same_document_url1("https://www.example.com/#samedocument1");
  GURL same_document_url2("https://www.example.com/#samedocument2");
  NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(), url);
  NavigationSimulator::CreateRendererInitiated(same_document_url1, main_rfh())
      ->CommitSameDocument();
  NavigationSimulator::CreateRendererInitiated(same_document_url2, main_rfh())
      ->CommitSameDocument();

  const ukm::SourceId full_nav_source_id = GetNavigationSourceIdForUrl(url);
  const ukm::SourceId same_doc_source_id1 =
      GetNavigationSourceIdForUrl(same_document_url1);
  const ukm::SourceId same_doc_source_id2 =
      GetNavigationSourceIdForUrl(same_document_url2);
  ASSERT_NE(ukm::kInvalidSourceId, full_nav_source_id);
  ASSERT_NE(ukm::kInvalidSourceId, same_doc_source_id1);
  ASSERT_NE(ukm::kInvalidSourceId, same_doc_source_id2);
  // The first same-document source was superseded by the second, while the
  // full navigation source and latest same-document source remain alive while
  // the tab may still record events for them.
  EXPECT_TRUE(test_ukm_recorder_.IsMarkedForDeletion(same_doc_source_id1));
  EXPECT_FALSE(test_ukm_recorder_.IsMarkedForDeletion(full_nav_source_id));
  EXPECT_FALSE(test_ukm_recorder_.IsMarkedForDeletion(same_doc_source_id2));

  DeleteContents();

  EXPECT_TRUE(test_ukm_recorder_.IsMarkedForDeletion(full_nav_source_id));
  EXPECT_TRUE(test_ukm_recorder_.IsMarkedForDeletion(same_doc_source_id2));
}

// Regression test for crbug.com/592201795: the source of a navigation that
// does not commit must be marked for deletion, otherwise it is kept and
// re-reported indefinitely.
TEST_F(SourceUrlRecorderWebContentsObserverTest,
       UncommittedNavigationSourceMarkedForDeletion) {
  GURL committed_url("https://www.example.com/");
  GURL aborted_url("https://www.aborted.com/");
  GURL failed_aborted_url("https://www.failed-aborted.com/");
  NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                    committed_url);

  auto renderer_aborted =
      NavigationSimulator::CreateRendererInitiated(aborted_url, main_rfh());
  renderer_aborted->Start();
  renderer_aborted->AbortFromRenderer();

  auto failed_aborted = NavigationSimulator::CreateBrowserInitiated(
      failed_aborted_url, web_contents());
  failed_aborted->Start();
  failed_aborted->Fail(net::ERR_ABORTED);

  const ukm::SourceId committed_source_id =
      GetNavigationSourceIdForUrl(committed_url);
  const ukm::SourceId aborted_source_id =
      GetNavigationSourceIdForUrl(aborted_url);
  const ukm::SourceId failed_aborted_source_id =
      GetNavigationSourceIdForUrl(failed_aborted_url);
  ASSERT_NE(ukm::kInvalidSourceId, committed_source_id);
  ASSERT_NE(ukm::kInvalidSourceId, aborted_source_id);
  ASSERT_NE(ukm::kInvalidSourceId, failed_aborted_source_id);

  EXPECT_TRUE(test_ukm_recorder_.IsMarkedForDeletion(aborted_source_id));
  EXPECT_TRUE(test_ukm_recorder_.IsMarkedForDeletion(failed_aborted_source_id));
  // The committed page is still current, so its source must be kept.
  EXPECT_FALSE(test_ukm_recorder_.IsMarkedForDeletion(committed_source_id));
  EXPECT_EQ(committed_url, GetAssociatedURLForWebContentsDocument());
}

TEST_F(SourceUrlRecorderWebContentsObserverTest, NavigationMetadata) {
  GURL url1("https://www.example.com/1");
  GURL same_origin_url1("https://www.example.com/same_origin");
  GURL url2("https://test.example.com/2");
  GURL cross_origin_url2("https://test1.example.com/cross_origin");
  GURL error_url("chrome://error");
  NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(), url1);
  NavigationSimulator::CreateRendererInitiated(same_origin_url1, main_rfh())
      ->Commit();
  NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(), url2);
  NavigationSimulator::CreateRendererInitiated(cross_origin_url2, main_rfh())
      ->Commit();
  NavigationSimulator::NavigateAndFailFromBrowser(web_contents(), error_url,
                                                  net::ERR_FAILED);

  EXPECT_EQ(error_url, web_contents()->GetLastCommittedURL());

  // Serialize each source so we can verify expectations below.
  ukm::Source full_nav_source1;
  ukm::Source full_nav_source2;
  ukm::Source same_origin_source1;
  ukm::Source cross_origin_source2;
  ukm::Source error_page_source;

  for (auto& kv : test_ukm_recorder_.GetSources()) {
    // Populate protos from the navigation sources.
    if (ukm::GetSourceIdType(kv.first) != ukm::SourceIdObj::Type::NAVIGATION_ID)
      continue;

    if (kv.second->url() == url1) {
      kv.second->PopulateProto(&full_nav_source1);
    } else if (kv.second->url() == url2) {
      kv.second->PopulateProto(&full_nav_source2);
    } else if (kv.second->url() == same_origin_url1) {
      kv.second->PopulateProto(&same_origin_source1);
    } else if (kv.second->url() == cross_origin_url2) {
      kv.second->PopulateProto(&cross_origin_source2);
    } else if (kv.second->url() == error_url) {
      kv.second->PopulateProto(&error_page_source);
    } else {
      FAIL() << "Encountered unexpected source.";
    }
  }

  // The first navigation was a browser initiated navigation to url1.
  EXPECT_EQ(url1, full_nav_source1.urls(0).url());
  EXPECT_TRUE(full_nav_source1.has_id());
  EXPECT_FALSE(full_nav_source1.navigation_metadata().is_renderer_initiated());
  EXPECT_EQ(full_nav_source1.navigation_metadata().same_origin_status(),
            ukm::CROSS_ORIGIN);
  EXPECT_FALSE(full_nav_source1.navigation_metadata().is_error_page());

  // The second navigation was a same-origin renderer-initiated navigation to
  // same_origin_url1.
  EXPECT_EQ(same_origin_url1, same_origin_source1.urls(0).url());
  EXPECT_TRUE(same_origin_source1.has_id());
  EXPECT_TRUE(
      same_origin_source1.navigation_metadata().is_renderer_initiated());
  EXPECT_EQ(same_origin_source1.navigation_metadata().same_origin_status(),
            ukm::SAME_ORIGIN);
  EXPECT_FALSE(same_origin_source1.navigation_metadata().is_error_page());

  // The third navigation was a browser initiated navigation to url2.
  EXPECT_EQ(url2, full_nav_source2.urls(0).url());
  EXPECT_TRUE(full_nav_source2.has_id());
  EXPECT_FALSE(full_nav_source2.navigation_metadata().is_renderer_initiated());
  EXPECT_EQ(full_nav_source2.navigation_metadata().same_origin_status(),
            ukm::CROSS_ORIGIN);
  EXPECT_FALSE(full_nav_source2.navigation_metadata().is_error_page());

  // The fourth navigation was a cross-origin renderer-initiated navigation to
  // url2.
  EXPECT_EQ(cross_origin_url2, cross_origin_source2.urls(0).url());
  EXPECT_TRUE(cross_origin_source2.has_id());
  EXPECT_TRUE(
      cross_origin_source2.navigation_metadata().is_renderer_initiated());
  EXPECT_EQ(cross_origin_source2.navigation_metadata().same_origin_status(),
            ukm::CROSS_ORIGIN);
  EXPECT_FALSE(cross_origin_source2.navigation_metadata().is_error_page());

  // The fifth navigation was an error page. Make sure it's is_error_page flag
  // is set.
  EXPECT_EQ(error_url, error_page_source.urls(0).url());
  EXPECT_TRUE(error_page_source.has_id());
  EXPECT_FALSE(error_page_source.navigation_metadata().is_renderer_initiated());
  EXPECT_EQ(error_page_source.navigation_metadata().same_origin_status(),
            ukm::SAME_ORIGIN_STATUS_UNSET);
  EXPECT_TRUE(error_page_source.navigation_metadata().is_error_page());
}
