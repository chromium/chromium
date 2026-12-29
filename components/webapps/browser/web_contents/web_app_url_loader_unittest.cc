// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/webapps/browser/web_contents/web_app_url_loader.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/process/kill.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/navigation_throttle.h"
#include "content/public/browser/navigation_throttle_registry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/common/url_constants.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/web_contents_tester.h"
#include "net/base/net_errors.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/chrome_debug_urls.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

namespace webapps {
namespace {
using base::Bucket;
using base::BucketsAre;
using ::testing::Contains;
using ::testing::IsEmpty;
using ::testing::Not;

// Forwards all tasks to the real main-thread runner while recording delays
// posted synchronously while recording is active, avoiding both unrelated
// `BrowserTaskEnvironment` queue noise and `TestMockTimeTaskRunner` teardown
// ordering issues. Relies on `SequencedTaskRunner::PostCancelableDelayedTask`
// defaulting to `PostDelayedTask()` so `base::OneShotTimer` delays are
// captured.
class DelayRecordingTaskRunner : public base::SingleThreadTaskRunner {
 public:
  explicit DelayRecordingTaskRunner(
      scoped_refptr<base::SingleThreadTaskRunner> delegate,
      bool propagate_override = false)
      : delegate_(std::move(delegate)),
        propagate_override_(propagate_override) {}

  // base::SingleThreadTaskRunner:
  bool PostDelayedTask(const base::Location& from_here,
                       base::OnceClosure task,
                       base::TimeDelta delay) override {
    return delegate_->PostDelayedTask(
        from_here, RecordAndMaybeWrapTask(std::move(task), delay), delay);
  }

  bool PostNonNestableDelayedTask(const base::Location& from_here,
                                  base::OnceClosure task,
                                  base::TimeDelta delay) override {
    return delegate_->PostNonNestableDelayedTask(
        from_here, RecordAndMaybeWrapTask(std::move(task), delay), delay);
  }

  bool RunsTasksInCurrentSequence() const override {
    return delegate_->RunsTasksInCurrentSequence();
  }

  void StopRecording() { recording_ = false; }

  const std::vector<base::TimeDelta>& posted_delays() const {
    return posted_delays_;
  }

 private:
  ~DelayRecordingTaskRunner() override = default;

  base::OnceClosure RecordAndMaybeWrapTask(base::OnceClosure task,
                                           base::TimeDelta delay) {
    if (RunsTasksInCurrentSequence() && recording_) {
      posted_delays_.push_back(delay);
      if (propagate_override_ && delay.is_zero()) {
        return base::BindOnce(
            [](scoped_refptr<DelayRecordingTaskRunner> runner,
               base::OnceClosure inner_task) {
              std::optional<
                  base::SingleThreadTaskRunner::CurrentHandleOverrideForTesting>
                  override;
              if (runner->recording_) {
                override.emplace(std::move(runner));
              }
              std::move(inner_task).Run();
            },
            base::WrapRefCounted(this), std::move(task));
      }
    }
    return task;
  }

  scoped_refptr<base::SingleThreadTaskRunner> delegate_;
  const bool propagate_override_;
  bool recording_ = true;
  std::vector<base::TimeDelta> posted_delays_;
};

class WebAppUrlLoaderTest : public content::RenderViewHostTestHarness {
 public:
  WebAppUrlLoaderTest()
      : content::RenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  void SetUp() override {
    content::RenderViewHostTestHarness::SetUp();
    loader_ = std::make_unique<WebAppUrlLoader>();
  }

  void TearDown() override {
    loader_.reset();
    content::RenderViewHostTestHarness::TearDown();
  }

  content::WebContentsTester& web_contents_tester() {
    // RenderViewHostTestHarness always contains TestWebContents. See comments
    // in web_contents_tester.h.
    content::WebContentsTester* web_contents_tester =
        content::WebContentsTester::For(web_contents());
    DCHECK(web_contents_tester);
    return *web_contents_tester;
  }

  WebAppUrlLoader& loader() {
    DCHECK(loader_);
    return *loader_;
  }

  WebAppUrlLoader::Result LoadUrl(
      const GURL& desired,
      const GURL& actual,
      std::optional<int> error_code = std::nullopt) {
    base::test::TestFuture<WebAppUrlLoader::Result> result;
    loader().LoadUrl(desired, web_contents(),
                     WebAppUrlLoader::UrlComparison::kExact,
                     result.GetCallback());
    web_contents_tester().CommitPendingNavigation();
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindLambdaForTesting([&]() {
          auto simulator = content::NavigationSimulator::CreateFromPending(
              web_contents()->GetController());
          if (actual != desired) {
            simulator->Redirect(actual);
          }
          if (error_code) {
            simulator->SetKeepLoading(true);
            simulator->Commit();
            web_contents_tester().TestDidFailLoadWithError(actual,
                                                           error_code.value());
          } else {
            simulator->Commit();
          }
        }));
    return result.Get();
  }

  void FlushTaskRunner() {
    base::test::TestFuture<void> flushed;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, flushed.GetCallback());
    EXPECT_TRUE(flushed.Wait());
  }

  void CommitPrepareForLoadAndWaitForPendingTarget() {
    web_contents_tester().CommitPendingNavigation();
    FlushTaskRunner();
    ASSERT_NE(nullptr, web_contents()->GetController().GetPendingEntry());
  }

  void ExpectLoadUrlFailsImmediatelyWithoutTimeout(
      content::NavigationController::LoadURLParams params,
      bool already_prepared = false) {
    {
      base::test::TestFuture<WebAppUrlLoader::Result> prepare_future;
      loader().PrepareForLoad(web_contents(), prepare_future.GetCallback());
      if (already_prepared) {
        EXPECT_EQ(nullptr, web_contents()->GetController().GetPendingEntry());
      } else {
        ASSERT_NE(nullptr, web_contents()->GetController().GetPendingEntry());
        web_contents_tester().CommitPendingNavigation();
      }
      ASSERT_EQ(WebAppUrlLoader::Result::kUrlLoaded, prepare_future.Get());
    }

    base::HistogramTester histogram_tester;
    auto recording_runner = base::MakeRefCounted<DelayRecordingTaskRunner>(
        base::SingleThreadTaskRunner::GetCurrentDefault(),
        /*propagate_override=*/true);
    base::test::TestFuture<WebAppUrlLoader::Result> load_future;
    {
      base::SingleThreadTaskRunner::CurrentHandleOverrideForTesting override(
          recording_runner);
      loader().LoadUrl(std::move(params), web_contents(),
                       WebAppUrlLoader::UrlComparison::kExact,
                       load_future.GetCallback());
    }
    EXPECT_EQ(WebAppUrlLoader::Result::kFailedUnknownReason, load_future.Get());
    recording_runner->StopRecording();

    // Expect at least two zero-delay tasks (`RunPrepareForLoadNoOp()` and
    // `LoaderTask::PostResultTask()`) so the check proves the override stayed
    // active through `LoadUrlInternal()`, and no 30-second timeout timer.
    EXPECT_GE(std::ranges::count(recording_runner->posted_delays(),
                                 base::TimeDelta()),
              2);
    EXPECT_THAT(
        recording_runner->posted_delays(),
        Not(Contains(WebAppUrlLoader::kSecondsToWaitForWebContentsLoad)));
    task_environment()->FastForwardBy(
        WebAppUrlLoader::kSecondsToWaitForWebContentsLoad);
    EXPECT_THAT(
        histogram_tester.GetAllSamples("Webapp.WebAppUrlLoaderResult"),
        BucketsAre(Bucket(WebAppUrlLoader::Result::kFailedUnknownReason, 1)));
  }

 private:
  std::unique_ptr<WebAppUrlLoader> loader_;
};

TEST_F(WebAppUrlLoaderTest, Url1Redirected_ThenUrl2Loaded) {
  const GURL url1{"https://example.com"};
  const GURL url2{"https://example.org"};

  EXPECT_EQ(WebAppUrlLoader::Result::kRedirectedUrlLoaded,
            LoadUrl(/*desired=*/url1, /*actual=*/url2));

  EXPECT_EQ(WebAppUrlLoader::Result::kUrlLoaded,
            LoadUrl(/*desired=*/url2, /*actual=*/url2));
}

TEST_F(WebAppUrlLoaderTest, Url1DidFailLoad_ThenUrl2Loaded) {
  const GURL url1{"https://example.com"};
  const GURL url2{"https://example.org"};

  EXPECT_EQ(WebAppUrlLoader::Result::kFailedUnknownReason,
            LoadUrl(/*desired=*/url1, /*actual=*/url1,
                    /*error_code=*/net::ERR_FAILED));

  EXPECT_EQ(WebAppUrlLoader::Result::kUrlLoaded,
            LoadUrl(/*desired=*/url2, /*actual=*/url2));
}

TEST_F(WebAppUrlLoaderTest, PrepareForLoad_ExcessiveDidFinishLoad) {
  const GURL url1{"https://example.com"};
  const GURL url2{"https://example.org"};

  // Expect successful navigation to url1.
  EXPECT_EQ(WebAppUrlLoader::Result::kUrlLoaded,
            LoadUrl(/*desired=*/url1, /*actual=*/url1));

  base::test::TestFuture<WebAppUrlLoader::Result> result;
  loader().LoadUrl(url2, web_contents(), WebAppUrlLoader::UrlComparison::kExact,
                   result.GetCallback());
  // Simulate an excessive DidFinishLoad for url1 caused by active javascript
  // while in PrepareForLoad state. PrepareForLoad() acts as a barrier here:
  // it's flushing all url1-related noisy events so url2 loading will start
  // clean later.
  web_contents_tester().TestDidFinishLoad(url1);
  web_contents_tester().CommitPendingNavigation();
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        web_contents_tester().CommitPendingNavigation();
      }));
  ASSERT_TRUE(result.Wait());

  // Expect successful navigation to url2.
  EXPECT_EQ(WebAppUrlLoader::Result::kUrlLoaded, result.Get());
}

TEST_F(WebAppUrlLoaderTest, PrepareForLoad_ExcessiveDidFailLoad) {
  const GURL url1{"https://example.com"};
  const GURL url2{"https://example.org"};

  // Expect successful navigation to url1.
  EXPECT_EQ(WebAppUrlLoader::Result::kUrlLoaded,
            LoadUrl(/*desired=*/url1, /*actual=*/url1));

  base::test::TestFuture<WebAppUrlLoader::Result> result;
  loader().LoadUrl(url2, web_contents(), WebAppUrlLoader::UrlComparison::kExact,
                   result.GetCallback());
  // Simulate an excessive DidFailLoad for url1 caused by active javascript
  // while in PrepareForLoad state. PrepareForLoad() acts as a barrier here:
  // it's flushing all url1-related noisy events so url2 loading will start
  // clean later.
  web_contents_tester().TestDidFailLoadWithError(url1, /*error_code=*/1);
  web_contents_tester().CommitPendingNavigation();
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        web_contents_tester().CommitPendingNavigation();
      }));
  ASSERT_TRUE(result.Wait());

  // Expect successful navigation to url2.
  EXPECT_EQ(WebAppUrlLoader::Result::kUrlLoaded, result.Get());
}

TEST_F(WebAppUrlLoaderTest,
       DidFinishLoadBeforeNavigationCommits_DoesNotSucceed) {
  const GURL url1{"https://example.com"};
  const GURL url2{"https://example.org"};

  EXPECT_EQ(WebAppUrlLoader::Result::kUrlLoaded,
            LoadUrl(/*desired=*/url1, /*actual=*/url1));

  base::test::TestFuture<WebAppUrlLoader::Result> result;
  loader().LoadUrl(url2, web_contents(), WebAppUrlLoader::UrlComparison::kExact,
                   result.GetCallback());

  // Spoofed DidFinishLoad for about:blank and url2 before PrepareForLoad
  // actually commits about:blank must be ignored.
  web_contents_tester().TestDidFinishLoad(GURL{url::kAboutBlankURL});
  web_contents_tester().TestDidFinishLoad(url2);
  FlushTaskRunner();
  EXPECT_FALSE(result.IsReady());

  // Commit about:blank to complete PrepareForLoad and start LoadUrlInternal.
  CommitPrepareForLoadAndWaitForPendingTarget();

  // Spoofed DidFinishLoad for url2 while navigation to url2 is still pending
  // (has not committed) must be ignored while url1/about:blank is committed.
  web_contents_tester().TestDidFinishLoad(url2);
  web_contents_tester().TestDidFinishLoad(url1);
  FlushTaskRunner();
  EXPECT_FALSE(result.IsReady());

  // Once the real navigation to url2 commits, the load succeeds.
  web_contents_tester().CommitPendingNavigation();
  EXPECT_EQ(WebAppUrlLoader::Result::kUrlLoaded, result.Get());
}

TEST_F(WebAppUrlLoaderTest, NavigationAbortedWithoutCommit_Fails) {
  const GURL url1{"https://example.com"};
  const GURL url2{"https://example.org"};

  EXPECT_EQ(WebAppUrlLoader::Result::kUrlLoaded,
            LoadUrl(/*desired=*/url1, /*actual=*/url1));

  base::test::TestFuture<WebAppUrlLoader::Result> result;
  loader().LoadUrl(url2, web_contents(), WebAppUrlLoader::UrlComparison::kExact,
                   result.GetCallback());
  CommitPrepareForLoadAndWaitForPendingTarget();

  // Abort the pending navigation to url2 without committing, then fire
  // DidFinishLoad for the old page and for url2.
  auto simulator = content::NavigationSimulator::CreateFromPending(
      web_contents()->GetController());
  simulator->AbortCommit();
  web_contents_tester().TestDidFinishLoad(GURL{url::kAboutBlankURL});
  web_contents_tester().TestDidFinishLoad(url1);
  web_contents_tester().TestDidFinishLoad(url2);

  EXPECT_EQ(WebAppUrlLoader::Result::kFailedUnknownReason, result.Get());
}

TEST_F(WebAppUrlLoaderTest,
       DidFinishLoadAfterDocumentChangedUrl_ReturnsRedirected) {
  const GURL url1{"https://example.com/app"};
  const GURL url2{"https://example.com/other"};

  base::test::TestFuture<WebAppUrlLoader::Result> result;
  loader().LoadUrl(url1, web_contents(), WebAppUrlLoader::UrlComparison::kExact,
                   result.GetCallback());
  CommitPrepareForLoadAndWaitForPendingTarget();

  // Commit url1 while keeping the document loading, then perform a
  // renderer-initiated same-document navigation (`history.pushState`) to url2
  // before DidFinishLoad fires.
  auto simulator = content::NavigationSimulator::CreateFromPending(
      web_contents()->GetController());
  simulator->SetKeepLoading(true);
  simulator->Commit();

  content::NavigationSimulator::CreateRendererInitiated(url2, main_rfh())
      ->CommitSameDocument();
  web_contents_tester().TestDidFinishLoad(url1);

  EXPECT_EQ(WebAppUrlLoader::Result::kRedirectedUrlLoaded, result.Get());
}

TEST_F(WebAppUrlLoaderTest, LoadUrlTimeout_FailsOnceWithTookTooLong) {
  base::HistogramTester histogram_tester;
  const GURL url{"https://example.com"};

  base::test::TestFuture<WebAppUrlLoader::Result> result;
  loader().LoadUrl(url, web_contents(), WebAppUrlLoader::UrlComparison::kExact,
                   result.GetCallback());
  CommitPrepareForLoadAndWaitForPendingTarget();

  // Leave `url` pending and fast-forward past the load timeout. `Stop()`
  // synchronously aborts the pending navigation, which must not double-post
  // after `OnLoadUrlTimeout` already posted `kFailedPageTookTooLong`.
  task_environment()->FastForwardBy(
      WebAppUrlLoader::kSecondsToWaitForWebContentsLoad);

  EXPECT_EQ(WebAppUrlLoader::Result::kFailedPageTookTooLong, result.Get());
  EXPECT_THAT(
      histogram_tester.GetAllSamples("Webapp.WebAppUrlLoaderResult"),
      BucketsAre(Bucket(WebAppUrlLoader::Result::kFailedPageTookTooLong, 1)));
}

TEST_F(WebAppUrlLoaderTest, OverlappingLoadUrlTasksOnSameWebContents_Succeeds) {
  const GURL url1{"https://example.com"};
  const GURL url2{"https://example.org"};

  // Start a first `LoadUrl` call that commits `url1` but stays loading
  // (`SetKeepLoading(true)`) so its `LoaderTask` remains alive on
  // `web_contents()`.
  base::test::TestFuture<WebAppUrlLoader::Result> result1;
  loader().LoadUrl(url1, web_contents(), WebAppUrlLoader::UrlComparison::kExact,
                   result1.GetCallback());
  CommitPrepareForLoadAndWaitForPendingTarget();
  {
    auto simulator1 = content::NavigationSimulator::CreateFromPending(
        web_contents()->GetController());
    simulator1->SetKeepLoading(true);
    simulator1->Commit();
  }
  EXPECT_FALSE(result1.IsReady());

  // Start a second `LoadUrl` call on the same `web_contents()` from a separate
  // `WebAppUrlLoader` while the first `WebAppUrlLoaderTask` is still alive. Its
  // `PrepareForLoad(about:blank)` and `url2` navigations must not be hijacked
  // by the older task or stall waiting for `kSecondsToWaitForWebContentsLoad`.
  WebAppUrlLoader second_loader;
  base::test::TestFuture<WebAppUrlLoader::Result> result2;
  second_loader.LoadUrl(url2, web_contents(),
                        WebAppUrlLoader::UrlComparison::kExact,
                        result2.GetCallback());
  CommitPrepareForLoadAndWaitForPendingTarget();
  web_contents_tester().CommitPendingNavigation();

  EXPECT_EQ(WebAppUrlLoader::Result::kUrlLoaded, result2.Get());
}

TEST_F(WebAppUrlLoaderTest, RecordsHistogram) {
  base::HistogramTester histogram_tester;

  const GURL url1{"https://example.com"};
  const GURL url2{"https://example.org"};
  EXPECT_EQ(WebAppUrlLoader::Result::kUrlLoaded,
            LoadUrl(/*desired=*/url1, /*actual=*/url1));
  EXPECT_THAT(histogram_tester.GetAllSamples("Webapp.WebAppUrlLoaderResult"),
              BucketsAre(Bucket(WebAppUrlLoader::Result::kUrlLoaded, 1)));
  EXPECT_EQ(WebAppUrlLoader::Result::kFailedUnknownReason,
            LoadUrl(/*desired=*/url2, /*actual=*/url2,
                    /*error_code=*/net::ERR_FAILED));
  EXPECT_THAT(
      histogram_tester.GetAllSamples("Webapp.WebAppUrlLoaderResult"),
      BucketsAre(Bucket(WebAppUrlLoader::Result::kUrlLoaded, 1),
                 Bucket(WebAppUrlLoader::Result::kFailedUnknownReason, 1)));
}

TEST_F(WebAppUrlLoaderTest, RecordsPrepareForLoadHistogram) {
  base::HistogramTester histogram_tester;
  base::test::TestFuture<WebAppUrlLoader::Result> future;
  loader().PrepareForLoad(web_contents(), future.GetCallback());
  web_contents_tester().CommitPendingNavigation();
  EXPECT_EQ(WebAppUrlLoader::Result::kUrlLoaded, future.Get());
  EXPECT_THAT(histogram_tester.GetAllSamples(
                  "Webapp.WebAppUrlLoaderPrepareForLoadResult"),
              BucketsAre(Bucket(WebAppUrlLoader::Result::kUrlLoaded, 1)));
}

TEST_F(WebAppUrlLoaderTest, PrepareForLoad_SkipsReloadOnlyAfterValidReset) {
  base::HistogramTester histogram_tester;
  const GURL url{"https://example.com"};
  EXPECT_EQ(WebAppUrlLoader::Result::kUrlLoaded,
            LoadUrl(/*desired=*/url, /*actual=*/url));
  EXPECT_THAT(histogram_tester.GetAllSamples(
                  "Webapp.WebAppUrlLoaderPrepareForLoadResult"),
              BucketsAre(Bucket(WebAppUrlLoader::Result::kUrlLoaded, 1)));

  scoped_refptr<content::SiteInstance> initial_site_instance =
      main_rfh()->GetSiteInstance();

  // PrepareForLoad on a non-about:blank page resets to opaque about:blank in a
  // new browsing instance.
  base::test::TestFuture<WebAppUrlLoader::Result> future1;
  loader().PrepareForLoad(web_contents(), future1.GetCallback());
  ASSERT_NE(nullptr, web_contents()->GetController().GetPendingEntry());
  web_contents_tester().CommitPendingNavigation();
  EXPECT_EQ(WebAppUrlLoader::Result::kUrlLoaded, future1.Get());
  EXPECT_TRUE(main_rfh()->GetLastCommittedOrigin().opaque());
  EXPECT_FALSE(initial_site_instance->IsRelatedSiteInstance(
      main_rfh()->GetSiteInstance()));
  EXPECT_THAT(histogram_tester.GetAllSamples(
                  "Webapp.WebAppUrlLoaderPrepareForLoadResult"),
              BucketsAre(Bucket(WebAppUrlLoader::Result::kUrlLoaded, 2)));

  // Calling PrepareForLoad again while on a clean PrepareForLoad-committed
  // about:blank with no pending navigation skips the reload.
  base::test::TestFuture<WebAppUrlLoader::Result> future2;
  loader().PrepareForLoad(web_contents(), future2.GetCallback());
  EXPECT_EQ(nullptr, web_contents()->GetController().GetPendingEntry());
  EXPECT_EQ(WebAppUrlLoader::Result::kUrlLoaded, future2.Get());
  EXPECT_THAT(histogram_tester.GetAllSamples(
                  "Webapp.WebAppUrlLoaderPrepareForLoadResult"),
              BucketsAre(Bucket(WebAppUrlLoader::Result::kUrlLoaded, 2)));

  // An inherited non-opaque about:blank document (e.g. renderer-initiated from
  // example.com) must not skip PrepareForLoad.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             url);
  content::NavigationSimulator::CreateRendererInitiated(
      GURL(url::kAboutBlankURL), main_rfh())
      ->Commit();
  ASSERT_EQ(GURL(url::kAboutBlankURL), web_contents()->GetLastCommittedURL());
  ASSERT_FALSE(main_rfh()->GetLastCommittedOrigin().opaque());

  base::test::TestFuture<WebAppUrlLoader::Result> future3;
  loader().PrepareForLoad(web_contents(), future3.GetCallback());
  ASSERT_NE(nullptr, web_contents()->GetController().GetPendingEntry());
  web_contents_tester().CommitPendingNavigation();
  EXPECT_EQ(WebAppUrlLoader::Result::kUrlLoaded, future3.Get());
  EXPECT_TRUE(main_rfh()->GetLastCommittedOrigin().opaque());
  EXPECT_THAT(histogram_tester.GetAllSamples(
                  "Webapp.WebAppUrlLoaderPrepareForLoadResult"),
              BucketsAre(Bucket(WebAppUrlLoader::Result::kUrlLoaded, 3)));
}

class ThrottleForwardingContentBrowserClient
    : public content::ContentBrowserClient {
 public:
  void CreateThrottlesForNavigation(
      content::NavigationThrottleRegistry& registry) override {
    WebAppUrlLoader::MaybeCreateAndAddNavigationThrottle(registry);
  }

  void CreateThrottlesForCommitWithoutUrlLoader(
      content::NavigationThrottleRegistry& registry) override {
    WebAppUrlLoader::MaybeCreateAndAddNavigationThrottle(registry);
  }
};

TEST_F(WebAppUrlLoaderTest,
       PrepareForLoad_RejectsRendererInitiatedAboutBlankDuringReset) {
  ThrottleForwardingContentBrowserClient browser_client;
  content::ScopedContentBrowserClientSetting scoped_client(&browser_client);
  WebAppUrlLoader::EnablePersistentNavigationPolicy(web_contents());

  const GURL url{"https://example.com"};
  EXPECT_EQ(WebAppUrlLoader::Result::kUrlLoaded,
            LoadUrl(/*desired=*/url, /*actual=*/url));

  base::test::TestFuture<WebAppUrlLoader::Result> prepare_future;
  loader().PrepareForLoad(web_contents(), prepare_future.GetCallback());

  // Commit the browser-initiated about:blank while keeping it loading so the
  // LoaderTask for PrepareForLoad remains active waiting for DidFinishLoad.
  {
    auto sim = content::NavigationSimulator::CreateFromPending(
        web_contents()->GetController());
    sim->SetKeepLoading(true);
    sim->Commit();
  }
  EXPECT_FALSE(prepare_future.IsReady());

  // A renderer-initiated about:blank navigation during PrepareForLoad receives
  // handle data and is canceled by the throttle without setting
  // redirect_blocked, so PrepareForLoad ignores it and completes.
  auto renderer_sim = content::NavigationSimulator::CreateRendererInitiated(
      GURL(url::kAboutBlankURL), main_rfh());
  renderer_sim->Commit();
  EXPECT_EQ(content::NavigationThrottle::CANCEL_AND_IGNORE,
            renderer_sim->GetLastThrottleCheckResult().action());
  EXPECT_FALSE(prepare_future.IsReady());

  web_contents_tester().TestDidFinishLoad(GURL(url::kAboutBlankURL));
  EXPECT_EQ(WebAppUrlLoader::Result::kUrlLoaded, prepare_future.Get());
}

TEST_F(WebAppUrlLoaderTest,
       PrepareForLoad_ThrottlesRendererInitiatedAboutBlankWithoutPolicy) {
  ThrottleForwardingContentBrowserClient browser_client;
  content::ScopedContentBrowserClientSetting scoped_client(&browser_client);

  const GURL url{"https://example.com"};
  EXPECT_EQ(WebAppUrlLoader::Result::kUrlLoaded,
            LoadUrl(/*desired=*/url, /*actual=*/url));

  base::test::TestFuture<WebAppUrlLoader::Result> prepare_future;
  loader().PrepareForLoad(web_contents(), prepare_future.GetCallback());

  {
    auto sim = content::NavigationSimulator::CreateFromPending(
        web_contents()->GetController());
    sim->SetKeepLoading(true);
    sim->Commit();
  }
  EXPECT_FALSE(prepare_future.IsReady());

  auto renderer_sim = content::NavigationSimulator::CreateRendererInitiated(
      GURL(url::kAboutBlankURL), main_rfh());
  renderer_sim->Commit();
  EXPECT_EQ(content::NavigationThrottle::CANCEL_AND_IGNORE,
            renderer_sim->GetLastThrottleCheckResult().action());
  EXPECT_FALSE(prepare_future.IsReady());

  web_contents_tester().TestDidFinishLoad(GURL(url::kAboutBlankURL));
  EXPECT_EQ(WebAppUrlLoader::Result::kUrlLoaded, prepare_future.Get());
}

TEST_F(WebAppUrlLoaderTest,
       PrepareForLoad_FailsWhenNavigationCommitsAfterPrepareBeforeCallback) {
  base::test::TestFuture<WebAppUrlLoader::Result> prepare_future;
  loader().PrepareForLoad(web_contents(), prepare_future.GetCallback());

  // Commit PrepareForLoad's about:blank completely so the cleanup callback is
  // queued with Result::kUrlLoaded.
  {
    auto prepare_sim = content::NavigationSimulator::CreateFromPending(
        web_contents()->GetController());
    ASSERT_TRUE(prepare_sim);
    prepare_sim->Commit();
  }
  EXPECT_FALSE(prepare_future.IsReady());

  // Commit a second opaque about:blank before the queued callback runs so the
  // URL/origin stay about:blank/opaque and kRedirectedUrlLoaded can only come
  // from the committed prepare page no longer matching the primary page.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL(url::kAboutBlankURL));
  EXPECT_EQ(GURL(url::kAboutBlankURL), web_contents()->GetLastCommittedURL());
  EXPECT_TRUE(main_rfh()->GetLastCommittedOrigin().opaque());
  EXPECT_EQ(WebAppUrlLoader::Result::kRedirectedUrlLoaded,
            prepare_future.Get());
}

TEST_F(WebAppUrlLoaderTest,
       PrepareForLoad_NoOpFailsWhenNavigationCommitsBeforeCallback) {
  {
    base::test::TestFuture<WebAppUrlLoader::Result> initial_prepare;
    loader().PrepareForLoad(web_contents(), initial_prepare.GetCallback());
    web_contents_tester().CommitPendingNavigation();
    ASSERT_EQ(WebAppUrlLoader::Result::kUrlLoaded, initial_prepare.Get());
  }

  base::HistogramTester histogram_tester;
  base::test::TestFuture<WebAppUrlLoader::Result> no_op_prepare;
  loader().PrepareForLoad(web_contents(), no_op_prepare.GetCallback());
  EXPECT_EQ(nullptr, web_contents()->GetController().GetPendingEntry());
  EXPECT_FALSE(no_op_prepare.IsReady());

  // Commit a new opaque about:blank before the posted no-op callback runs.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL(url::kAboutBlankURL));
  EXPECT_EQ(WebAppUrlLoader::Result::kRedirectedUrlLoaded, no_op_prepare.Get());
  EXPECT_THAT(histogram_tester.GetAllSamples(
                  "Webapp.WebAppUrlLoaderPrepareForLoadResult"),
              IsEmpty());
}

TEST_F(WebAppUrlLoaderTest,
       PrepareForLoad_NoOpFailsWhenWebContentsDestroyedBeforeCallback) {
  {
    base::test::TestFuture<WebAppUrlLoader::Result> initial_prepare;
    loader().PrepareForLoad(web_contents(), initial_prepare.GetCallback());
    web_contents_tester().CommitPendingNavigation();
    ASSERT_EQ(WebAppUrlLoader::Result::kUrlLoaded, initial_prepare.Get());
  }

  base::HistogramTester histogram_tester;
  base::test::TestFuture<WebAppUrlLoader::Result> no_op_prepare;
  loader().PrepareForLoad(web_contents(), no_op_prepare.GetCallback());
  EXPECT_EQ(nullptr, web_contents()->GetController().GetPendingEntry());
  EXPECT_FALSE(no_op_prepare.IsReady());

  DeleteContents();
  EXPECT_EQ(WebAppUrlLoader::Result::kFailedWebContentsDestroyed,
            no_op_prepare.Get());
  EXPECT_THAT(histogram_tester.GetAllSamples(
                  "Webapp.WebAppUrlLoaderPrepareForLoadResult"),
              IsEmpty());
}

TEST_F(WebAppUrlLoaderTest, LoadUrl_ShortCircuitsOnPrepareForLoadFailure) {
  class TargetUrlObserver : public content::WebContentsObserver {
   public:
    TargetUrlObserver(content::WebContents* web_contents, const GURL& target)
        : content::WebContentsObserver(web_contents), target_(target) {}

    void DidStartNavigation(
        content::NavigationHandle* navigation_handle) override {
      if (navigation_handle->GetURL() == target_) {
        saw_target_navigation_ = true;
      }
    }

    bool saw_target_navigation() const { return saw_target_navigation_; }

   private:
    const GURL target_;
    bool saw_target_navigation_ = false;
  };

  base::HistogramTester histogram_tester;
  const GURL url{"https://example.com"};
  TargetUrlObserver observer(web_contents(), url);

  base::test::TestFuture<WebAppUrlLoader::Result> result;
  loader().LoadUrl(url, web_contents(), WebAppUrlLoader::UrlComparison::kExact,
                   result.GetCallback());

  // Commit `about:blank` while keeping it loading so `TestRenderFrameHost`'s
  // unbound `NavigationClient` does not abort the pending commit before the
  // load timeout fires.
  {
    auto sim = content::NavigationSimulator::CreateFromPending(
        web_contents()->GetController());
    ASSERT_TRUE(sim);
    sim->SetKeepLoading(true);
    sim->Commit();
  }

  // Fast-forward so `PrepareForLoad()` times out before finishing
  // `about:blank`.
  task_environment()->FastForwardBy(
      WebAppUrlLoader::kSecondsToWaitForWebContentsLoad);

  EXPECT_EQ(WebAppUrlLoader::Result::kFailedPageTookTooLong, result.Get());
  EXPECT_FALSE(observer.saw_target_navigation());
  EXPECT_THAT(
      histogram_tester.GetAllSamples(
          "Webapp.WebAppUrlLoaderPrepareForLoadResult"),
      BucketsAre(Bucket(WebAppUrlLoader::Result::kFailedPageTookTooLong, 1)));
  EXPECT_THAT(
      histogram_tester.GetAllSamples("Webapp.WebAppUrlLoaderResult"),
      BucketsAre(Bucket(WebAppUrlLoader::Result::kFailedPageTookTooLong, 1)));
}

TEST_F(WebAppUrlLoaderTest,
       LoadUrlInternal_BrowserInitiatedDoesNotSetInitiatorOrigin) {
  class InitiatorOriginObserver : public content::WebContentsObserver {
   public:
    InitiatorOriginObserver(content::WebContents* web_contents,
                            const GURL& target_url)
        : content::WebContentsObserver(web_contents), target_url_(target_url) {}

    void DidStartNavigation(
        content::NavigationHandle* navigation_handle) override {
      if (navigation_handle->IsInPrimaryMainFrame() &&
          navigation_handle->GetURL() == target_url_) {
        saw_target_navigation_ = true;
        initiator_origin_ = navigation_handle->GetInitiatorOrigin();
      }
    }

    bool saw_target_navigation() const { return saw_target_navigation_; }
    const std::optional<url::Origin>& initiator_origin() const {
      return initiator_origin_;
    }

   private:
    const GURL target_url_;
    bool saw_target_navigation_ = false;
    std::optional<url::Origin> initiator_origin_;
  };

  const GURL url{"https://example.com"};
  InitiatorOriginObserver observer(web_contents(), url);

  base::test::TestFuture<WebAppUrlLoader::Result> result;
  loader().LoadUrl(url, web_contents(), WebAppUrlLoader::UrlComparison::kExact,
                   result.GetCallback());
  CommitPrepareForLoadAndWaitForPendingTarget();

  EXPECT_TRUE(observer.saw_target_navigation());
  EXPECT_FALSE(observer.initiator_origin().has_value());

  web_contents_tester().CommitPendingNavigation();
  EXPECT_EQ(WebAppUrlLoader::Result::kUrlLoaded, result.Get());
}

TEST_F(WebAppUrlLoaderTest, RecordsHistogramOnWebContentsDestroyed) {
  base::HistogramTester histogram_tester;
  const GURL url{"https://example.com"};
  base::test::TestFuture<WebAppUrlLoader::Result> result;
  loader().LoadUrl(url, web_contents(), WebAppUrlLoader::UrlComparison::kExact,
                   result.GetCallback());
  DeleteContents();
  EXPECT_EQ(WebAppUrlLoader::Result::kFailedWebContentsDestroyed, result.Get());
  EXPECT_THAT(histogram_tester.GetAllSamples("Webapp.WebAppUrlLoaderResult"),
              BucketsAre(Bucket(
                  WebAppUrlLoader::Result::kFailedWebContentsDestroyed, 1)));
}

TEST_F(WebAppUrlLoaderTest,
       PrepareForLoad_AbortedWithoutCommit_FailsImmediately) {
  base::HistogramTester histogram_tester;
  const GURL url{"https://example.com"};
  EXPECT_EQ(WebAppUrlLoader::Result::kUrlLoaded,
            LoadUrl(/*desired=*/url, /*actual=*/url));

  base::test::TestFuture<WebAppUrlLoader::Result> prepare_future;
  loader().PrepareForLoad(web_contents(), prepare_future.GetCallback());
  auto simulator = content::NavigationSimulator::CreateFromPending(
      web_contents()->GetController());
  ASSERT_TRUE(simulator);
  simulator->AbortCommit();

  EXPECT_EQ(WebAppUrlLoader::Result::kFailedUnknownReason,
            prepare_future.Get());
  EXPECT_THAT(
      histogram_tester.GetAllSamples(
          "Webapp.WebAppUrlLoaderPrepareForLoadResult"),
      BucketsAre(Bucket(WebAppUrlLoader::Result::kUrlLoaded, 1),
                 Bucket(WebAppUrlLoader::Result::kFailedUnknownReason, 1)));
}

TEST_F(WebAppUrlLoaderTest,
       CreateBackgroundWebContents_FirstPrepareForLoadReusesSiteInstance) {
  std::unique_ptr<content::WebContents> bg_contents =
      WebAppUrlLoader::CreateBackgroundWebContents(browser_context());
  EXPECT_TRUE(
      WebAppUrlLoader::HasPersistentNavigationPolicy(bg_contents.get()));
  scoped_refptr<content::SiteInstance> initial_site_instance =
      bg_contents->GetPrimaryMainFrame()->GetSiteInstance();

  base::test::TestFuture<WebAppUrlLoader::Result> future;
  loader().PrepareForLoad(bg_contents.get(), future.GetCallback());
  auto simulator = content::NavigationSimulator::CreateFromPending(
      bg_contents->GetController());
  ASSERT_TRUE(simulator);
  simulator->Commit();

  EXPECT_EQ(WebAppUrlLoader::Result::kUrlLoaded, future.Get());
  EXPECT_EQ(GURL(url::kAboutBlankURL), bg_contents->GetLastCommittedURL());
  EXPECT_TRUE(
      bg_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin().opaque());
  EXPECT_EQ(initial_site_instance,
            bg_contents->GetPrimaryMainFrame()->GetSiteInstance());
}

TEST_F(WebAppUrlLoaderTest,
       CreateBackgroundWebContents_SwapsBrowsingInstanceAfterNavigation) {
  std::unique_ptr<content::WebContents> bg_contents =
      WebAppUrlLoader::CreateBackgroundWebContents(browser_context());
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      bg_contents.get(), GURL("https://example.com"));
  scoped_refptr<content::SiteInstance> nav_site_instance =
      bg_contents->GetPrimaryMainFrame()->GetSiteInstance();

  base::test::TestFuture<WebAppUrlLoader::Result> future;
  loader().PrepareForLoad(bg_contents.get(), future.GetCallback());
  auto simulator = content::NavigationSimulator::CreateFromPending(
      bg_contents->GetController());
  ASSERT_TRUE(simulator);
  simulator->Commit();

  EXPECT_EQ(WebAppUrlLoader::Result::kUrlLoaded, future.Get());
  EXPECT_FALSE(nav_site_instance->IsRelatedSiteInstance(
      bg_contents->GetPrimaryMainFrame()->GetSiteInstance()));
}

TEST_F(WebAppUrlLoaderTest,
       CreateBackgroundWebContents_FreshMarkerIsOneShotAfterAbort) {
  std::unique_ptr<content::WebContents> bg_contents =
      WebAppUrlLoader::CreateBackgroundWebContents(browser_context());
  scoped_refptr<content::SiteInstance> initial_site_instance =
      bg_contents->GetPrimaryMainFrame()->GetSiteInstance();

  // First `PrepareForLoad()` consumes the fresh initial-page marker and reuses
  // the initial `SiteInstance`. If that navigation aborts before commit, the
  // marker must remain consumed so the next `PrepareForLoad()` swaps
  // `BrowsingInstance`.
  base::test::TestFuture<WebAppUrlLoader::Result> future1;
  loader().PrepareForLoad(bg_contents.get(), future1.GetCallback());
  auto sim1 = content::NavigationSimulator::CreateFromPending(
      bg_contents->GetController());
  ASSERT_TRUE(sim1);
  sim1->AbortCommit();
  EXPECT_EQ(WebAppUrlLoader::Result::kFailedUnknownReason, future1.Get());

  base::test::TestFuture<WebAppUrlLoader::Result> future2;
  loader().PrepareForLoad(bg_contents.get(), future2.GetCallback());
  auto sim2 = content::NavigationSimulator::CreateFromPending(
      bg_contents->GetController());
  ASSERT_TRUE(sim2);
  sim2->Commit();
  EXPECT_EQ(WebAppUrlLoader::Result::kUrlLoaded, future2.Get());
  EXPECT_FALSE(initial_site_instance->IsRelatedSiteInstance(
      bg_contents->GetPrimaryMainFrame()->GetSiteInstance()));
}

TEST_F(WebAppUrlLoaderTest,
       PrepareForLoad_UnmarkedWebContentsAlwaysSwapsBrowsingInstance) {
  scoped_refptr<content::SiteInstance> initial_site_instance =
      main_rfh()->GetSiteInstance();

  base::test::TestFuture<WebAppUrlLoader::Result> future;
  loader().PrepareForLoad(web_contents(), future.GetCallback());
  web_contents_tester().CommitPendingNavigation();

  EXPECT_EQ(WebAppUrlLoader::Result::kUrlLoaded, future.Get());
  EXPECT_TRUE(main_rfh()->GetLastCommittedOrigin().opaque());
  EXPECT_FALSE(initial_site_instance->IsRelatedSiteInstance(
      main_rfh()->GetSiteInstance()));
}

TEST_F(WebAppUrlLoaderTest,
       CreateBackgroundWebContents_SwapsBrowsingInstanceWhenDelegateAttached) {
  class TestWebContentsDelegate : public content::WebContentsDelegate {
   public:
    ~TestWebContentsDelegate() override = default;
  };
  TestWebContentsDelegate delegate;
  std::unique_ptr<content::WebContents> bg_contents =
      WebAppUrlLoader::CreateBackgroundWebContents(browser_context());
  scoped_refptr<content::SiteInstance> initial_site_instance =
      bg_contents->GetPrimaryMainFrame()->GetSiteInstance();
  // `MaybeCreateAndAddNavigationThrottle()` is intentionally not registered
  // here (otherwise `HasPersistentNavigationPolicy()` would CHECK-fail), so
  // this verifies the fail-closed `!GetDelegate()` check in
  // `ConsumeFreshInitialPage()`.
  bg_contents->SetDelegate(&delegate);

  base::test::TestFuture<WebAppUrlLoader::Result> future;
  loader().PrepareForLoad(bg_contents.get(), future.GetCallback());
  auto simulator = content::NavigationSimulator::CreateFromPending(
      bg_contents->GetController());
  ASSERT_TRUE(simulator);
  simulator->Commit();

  EXPECT_EQ(WebAppUrlLoader::Result::kUrlLoaded, future.Get());
  EXPECT_FALSE(initial_site_instance->IsRelatedSiteInstance(
      bg_contents->GetPrimaryMainFrame()->GetSiteInstance()));

  bg_contents->SetDelegate(nullptr);
}

TEST_F(WebAppUrlLoaderTest,
       CreateBackgroundWebContents_SwapsBrowsingInstanceAfterProcessExit) {
  std::unique_ptr<content::WebContents> bg_contents =
      WebAppUrlLoader::CreateBackgroundWebContents(browser_context());
  scoped_refptr<content::SiteInstance> initial_site_instance =
      bg_contents->GetPrimaryMainFrame()->GetSiteInstance();

  content::RenderFrameHost* initial_rfh = bg_contents->GetPrimaryMainFrame();
  content::RenderFrameHostTester::For(initial_rfh)
      ->InitializeRenderFrameIfNeeded();
  ASSERT_TRUE(initial_rfh->IsRenderFrameLive());

  auto* process =
      static_cast<content::MockRenderProcessHost*>(initial_rfh->GetProcess());
  process->SimulateRenderProcessExit(
      base::TERMINATION_STATUS_NORMAL_TERMINATION, /*exit_code=*/0);
  ASSERT_FALSE(initial_rfh->IsRenderFrameLive());
  ASSERT_FALSE(bg_contents->IsCrashed());
  ASSERT_EQ(base::TERMINATION_STATUS_NORMAL_TERMINATION,
            bg_contents->GetCrashedStatus());

  base::test::TestFuture<WebAppUrlLoader::Result> future;
  loader().PrepareForLoad(bg_contents.get(), future.GetCallback());
  auto simulator = content::NavigationSimulator::CreateFromPending(
      bg_contents->GetController());
  ASSERT_TRUE(simulator);
  simulator->Commit();

  EXPECT_EQ(WebAppUrlLoader::Result::kUrlLoaded, future.Get());
  EXPECT_FALSE(initial_site_instance->IsRelatedSiteInstance(
      bg_contents->GetPrimaryMainFrame()->GetSiteInstance()));
}

TEST_F(
    WebAppUrlLoaderTest,
    CreateBackgroundWebContents_SwapsBrowsingInstanceWhenSharingSiteInstance) {
  std::unique_ptr<content::WebContents> bg_contents =
      WebAppUrlLoader::CreateBackgroundWebContents(browser_context());
  scoped_refptr<content::SiteInstance> initial_site_instance =
      bg_contents->GetPrimaryMainFrame()->GetSiteInstance();

  std::unique_ptr<content::WebContents> related_contents =
      content::WebContents::Create(content::WebContents::CreateParams(
          browser_context(), initial_site_instance));
  ASSERT_FALSE(bg_contents->HasOpener());
  ASSERT_EQ(2u, initial_site_instance->GetRelatedActiveContentsCount());

  base::test::TestFuture<WebAppUrlLoader::Result> future;
  loader().PrepareForLoad(bg_contents.get(), future.GetCallback());
  auto simulator = content::NavigationSimulator::CreateFromPending(
      bg_contents->GetController());
  ASSERT_TRUE(simulator);
  simulator->Commit();

  EXPECT_EQ(WebAppUrlLoader::Result::kUrlLoaded, future.Get());
  EXPECT_FALSE(initial_site_instance->IsRelatedSiteInstance(
      bg_contents->GetPrimaryMainFrame()->GetSiteInstance()));
}

class CancelingNavigationThrottle : public content::NavigationThrottle {
 public:
  explicit CancelingNavigationThrottle(
      content::NavigationThrottleRegistry& registry)
      : content::NavigationThrottle(registry) {}
  ~CancelingNavigationThrottle() override = default;

  ThrottleCheckResult WillStartRequest() override { return CANCEL_AND_IGNORE; }

  ThrottleCheckResult WillCommitWithoutUrlLoader() override {
    return CANCEL_AND_IGNORE;
  }

  const char* GetNameForLogging() override {
    return "CancelingNavigationThrottle";
  }
};

class CancelingContentBrowserClient : public content::ContentBrowserClient {
 public:
  void CreateThrottlesForNavigation(
      content::NavigationThrottleRegistry& registry) override {
    registry.AddThrottle(
        std::make_unique<CancelingNavigationThrottle>(registry));
  }

  void CreateThrottlesForCommitWithoutUrlLoader(
      content::NavigationThrottleRegistry& registry) override {
    registry.AddThrottle(
        std::make_unique<CancelingNavigationThrottle>(registry));
  }
};

TEST_F(WebAppUrlLoaderTest,
       PrepareForLoad_SynchronousThrottleCancelFailsWithoutTimeout) {
  CancelingContentBrowserClient browser_client;
  content::ScopedContentBrowserClientSetting scoped_client(&browser_client);
  base::HistogramTester histogram_tester;

  auto recording_runner = base::MakeRefCounted<DelayRecordingTaskRunner>(
      base::SingleThreadTaskRunner::GetCurrentDefault());
  base::test::TestFuture<WebAppUrlLoader::Result> prepare_future;
  {
    base::SingleThreadTaskRunner::CurrentHandleOverrideForTesting override(
        recording_runner);
    loader().PrepareForLoad(web_contents(), prepare_future.GetCallback());
  }
  recording_runner->StopRecording();

  // Verify `LoaderTask::LoadUrl()` did not start its 30-second timeout timer
  // before `prepare_future.Get()` runs and destroys `LoaderTask`, and assert an
  // immediate task was captured so the check cannot pass vacuously.
  EXPECT_FALSE(prepare_future.IsReady());
  EXPECT_THAT(recording_runner->posted_delays(), Contains(base::TimeDelta()));
  EXPECT_THAT(recording_runner->posted_delays(),
              Not(Contains(WebAppUrlLoader::kSecondsToWaitForWebContentsLoad)));

  EXPECT_EQ(WebAppUrlLoader::Result::kFailedUnknownReason,
            prepare_future.Get());
  task_environment()->FastForwardBy(
      WebAppUrlLoader::kSecondsToWaitForWebContentsLoad);
  EXPECT_THAT(
      histogram_tester.GetAllSamples(
          "Webapp.WebAppUrlLoaderPrepareForLoadResult"),
      BucketsAre(Bucket(WebAppUrlLoader::Result::kFailedUnknownReason, 1)));
}

TEST_F(WebAppUrlLoaderTest, LoadUrl_InvalidUrlFailsImmediatelyWithoutTimeout) {
  ExpectLoadUrlFailsImmediatelyWithoutTimeout(
      content::NavigationController::LoadURLParams(GURL("http://")));
}

TEST_F(WebAppUrlLoaderTest,
       LoadUrl_OversizedUrlFailsImmediatelyWithoutTimeout) {
  ExpectLoadUrlFailsImmediatelyWithoutTimeout(
      content::NavigationController::LoadURLParams(
          GURL("https://example.com/" + std::string(url::kMaxURLChars, 'a'))));
}

TEST_F(WebAppUrlLoaderTest,
       LoadUrl_BlockedRendererDebugUrlFailsImmediatelyWithoutTimeout) {
  content::NavigationController::LoadURLParams load_params(
      GURL("javascript:void(0)"));
  load_params.is_renderer_initiated = true;
  load_params.initiator_origin = url::Origin();
  ExpectLoadUrlFailsImmediatelyWithoutTimeout(std::move(load_params));
}

TEST_F(WebAppUrlLoaderTest,
       LoadUrl_RendererDebugUrlHandledFailsAndClearsPreparedPage) {
  ExpectLoadUrlFailsImmediatelyWithoutTimeout(
      content::NavigationController::LoadURLParams(GURL("javascript:void(0)")));
  EXPECT_EQ(nullptr, web_contents()->GetController().GetPendingEntry());

  // `kRendererDebugUrlHandled` must have cleared `WebAppUrlLoaderPreparedPage`
  // so the next `PrepareForLoad()` performs a fresh `about:blank` reset
  // instead of taking the no-op fast path.
  base::test::TestFuture<WebAppUrlLoader::Result> prepare_future;
  loader().PrepareForLoad(web_contents(), prepare_future.GetCallback());
  auto simulator = content::NavigationSimulator::CreateFromPending(
      web_contents()->GetController());
  ASSERT_NE(nullptr, simulator);
  simulator->Commit();
  EXPECT_EQ(WebAppUrlLoader::Result::kUrlLoaded, prepare_future.Get());
}

TEST_F(WebAppUrlLoaderTest,
       LoadUrl_NonJavascriptRendererDebugUrlDiscardsPendingEntry) {
  ExpectLoadUrlFailsImmediatelyWithoutTimeout(
      content::NavigationController::LoadURLParams(
          GURL(blink::kChromeUIDumpURL)));
  // Confirm the main frame stayed live so `HandleRendererDebugURL()` did not
  // take its dead-frame early-discard path; clearing the pending entry must
  // come from `LoaderTask`.
  ASSERT_TRUE(main_rfh()->IsRenderFrameLive());
  EXPECT_EQ(nullptr, web_contents()->GetController().GetPendingEntry());
}

TEST_F(WebAppUrlLoaderTest,
       PrepareForLoad_SynchronousDestructionDuringLoadUrl) {
  // Registers an inner observer during `DidStartNavigation()` so it appears
  // after `LoaderTask` in `WebContents`'s observer list and its
  // `DidFinishNavigation()` runs after `LoaderTask` has posted its result task.
  class InnerFlushObserver : public content::WebContentsObserver {
   public:
    InnerFlushObserver(content::WebContents* web_contents,
                       base::OnceClosure on_did_finish)
        : content::WebContentsObserver(web_contents),
          on_did_finish_(std::move(on_did_finish)) {}

    void DidFinishNavigation(
        content::NavigationHandle* navigation_handle) override {
      Observe(nullptr);
      std::move(on_did_finish_).Run();
    }

   private:
    base::OnceClosure on_did_finish_;
  };

  class OuterRegistrationObserver : public content::WebContentsObserver {
   public:
    OuterRegistrationObserver(content::WebContents* web_contents,
                              base::OnceClosure on_did_finish)
        : content::WebContentsObserver(web_contents),
          on_did_finish_(std::move(on_did_finish)) {}

    void DidStartNavigation(
        content::NavigationHandle* navigation_handle) override {
      if (!inner_observer_) {
        inner_observer_ = std::make_unique<InnerFlushObserver>(
            web_contents(), std::move(on_did_finish_));
      }
    }

   private:
    base::OnceClosure on_did_finish_;
    std::unique_ptr<InnerFlushObserver> inner_observer_;
  };

  CancelingContentBrowserClient browser_client;
  content::ScopedContentBrowserClientSetting scoped_client(&browser_client);
  base::RunLoop nested_run_loop(base::RunLoop::Type::kNestableTasksAllowed);
  OuterRegistrationObserver observer(
      web_contents(),
      base::BindLambdaForTesting([&]() { nested_run_loop.Run(); }));

  base::test::TestFuture<WebAppUrlLoader::Result> prepare_future;
  loader().PrepareForLoad(web_contents(), prepare_future.GetCallback().Then(
                                              nested_run_loop.QuitClosure()));
  ASSERT_TRUE(prepare_future.IsReady());
  EXPECT_EQ(WebAppUrlLoader::Result::kFailedUnknownReason,
            prepare_future.Get());
}

TEST_F(WebAppUrlLoaderTest, NoHistogramOnLoaderDestruction) {
  base::HistogramTester histogram_tester;
  const GURL url{"https://example.com"};
  auto loader = std::make_unique<WebAppUrlLoader>();
  bool callback_called = false;
  auto callback = base::BindLambdaForTesting(
      [&](WebAppUrlLoader::Result) { callback_called = true; });
  loader->LoadUrl(url, web_contents(), WebAppUrlLoader::UrlComparison::kExact,
                  std::move(callback));
  // Destroy the loader. No metrics should be recorded.
  loader.reset();
  // Simulate the load finishing. The callback should still not be called
  // because the loader is gone.
  web_contents_tester().TestDidFinishLoad(url);
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(callback_called);
  EXPECT_THAT(histogram_tester.GetAllSamples("Webapp.WebAppUrlLoaderResult"),
              IsEmpty());
  EXPECT_THAT(histogram_tester.GetAllSamples(
                  "Webapp.WebAppUrlLoaderPrepareForLoadResult"),
              IsEmpty());
}

TEST_F(WebAppUrlLoaderTest, LoaderDestructionCancelsActiveTask) {
  // Part 1: Destroying `WebAppUrlLoader` while a load is active stops its timer
  // immediately so `Stop()` is not called on `web_contents()` and no result
  // histogram is emitted.
  {
    base::HistogramTester histogram_tester;
    const GURL url{"https://example.com"};
    auto local_loader = std::make_unique<WebAppUrlLoader>();
    bool callback_called = false;
    local_loader->LoadUrl(
        url, web_contents(), WebAppUrlLoader::UrlComparison::kExact,
        base::BindLambdaForTesting(
            [&](WebAppUrlLoader::Result) { callback_called = true; }));
    CommitPrepareForLoadAndWaitForPendingTarget();
    {
      auto simulator = content::NavigationSimulator::CreateFromPending(
          web_contents()->GetController());
      ASSERT_TRUE(simulator);
      simulator->SetKeepLoading(true);
      simulator->Commit();
    }
    ASSERT_TRUE(web_contents()->IsLoading());

    local_loader.reset();
    task_environment()->FastForwardBy(
        WebAppUrlLoader::kSecondsToWaitForWebContentsLoad);
    FlushTaskRunner();

    EXPECT_TRUE(web_contents()->IsLoading());
    EXPECT_FALSE(callback_called);
    EXPECT_THAT(histogram_tester.GetAllSamples("Webapp.WebAppUrlLoaderResult"),
                IsEmpty());
  }

  // Part 2: With persistent navigation policy enabled, a navigation handle
  // whose `WebAppUrlLoaderTask` was destroyed mid-navigation is canceled by
  // `WebAppUrlLoaderNavigationThrottle` even on an in-scope redirect.
  {
    ThrottleForwardingContentBrowserClient browser_client;
    content::ScopedContentBrowserClientSetting scoped_client(&browser_client);
    std::unique_ptr<content::WebContents> bg_contents =
        WebAppUrlLoader::CreateBackgroundWebContents(browser_context());
    ASSERT_TRUE(
        WebAppUrlLoader::HasPersistentNavigationPolicy(bg_contents.get()));

    auto local_loader = std::make_unique<WebAppUrlLoader>();
    bool callback_called = false;
    local_loader->LoadUrl(
        GURL("https://example.com/start"), bg_contents.get(),
        WebAppUrlLoader::UrlComparison::kSameOrigin,
        base::BindLambdaForTesting(
            [&](WebAppUrlLoader::Result) { callback_called = true; }));
    {
      auto prepare_sim = content::NavigationSimulator::CreateFromPending(
          bg_contents->GetController());
      ASSERT_TRUE(prepare_sim);
      prepare_sim->Commit();
    }
    FlushTaskRunner();
    ASSERT_NE(nullptr, bg_contents->GetController().GetPendingEntry());

    local_loader.reset();

    auto simulator = content::NavigationSimulator::CreateFromPending(
        bg_contents->GetController());
    ASSERT_TRUE(simulator);
    simulator->Redirect(GURL("https://example.com/redirected"));
    EXPECT_EQ(content::NavigationThrottle::CANCEL_AND_IGNORE,
              simulator->GetLastThrottleCheckResult().action());
    EXPECT_EQ(GURL(url::kAboutBlankURL), bg_contents->GetLastCommittedURL());
    EXPECT_FALSE(callback_called);
  }
}

TEST_F(WebAppUrlLoaderTest, OverlappingLoadCancelsPriorTaskOnSameWebContents) {
  // Part 1: Overlapping a second `LoadUrl()` on the same `web_contents()`
  // cancels the first task immediately so its timeout never fires `Stop()` on
  // the second load and its callback never runs.
  {
    base::HistogramTester histogram_tester;
    const GURL url1{"https://example.com/1"};
    const GURL url2{"https://example.com/2"};

    bool callback1_called = false;
    loader().LoadUrl(url1, web_contents(),
                     WebAppUrlLoader::UrlComparison::kExact,
                     base::BindLambdaForTesting([&](WebAppUrlLoader::Result) {
                       callback1_called = true;
                     }));
    CommitPrepareForLoadAndWaitForPendingTarget();
    {
      auto simulator1 = content::NavigationSimulator::CreateFromPending(
          web_contents()->GetController());
      ASSERT_TRUE(simulator1);
      simulator1->SetKeepLoading(true);
      simulator1->Commit();
    }

    // Advance 20s so task 1 only has 10s remaining before timeout.
    task_environment()->FastForwardBy(base::Seconds(20));

    base::test::TestFuture<WebAppUrlLoader::Result> result2;
    loader().LoadUrl(url2, web_contents(),
                     WebAppUrlLoader::UrlComparison::kExact,
                     result2.GetCallback());
    CommitPrepareForLoadAndWaitForPendingTarget();
    {
      auto simulator2 = content::NavigationSimulator::CreateFromPending(
          web_contents()->GetController());
      ASSERT_TRUE(simulator2);
      simulator2->SetKeepLoading(true);
      simulator2->Commit();
    }

    // Advance 15s (35s since task 1 started, 15s since task 2 started). Task 1
    // must not stop task 2's load.
    task_environment()->FastForwardBy(base::Seconds(15));
    EXPECT_TRUE(web_contents()->IsLoading());
    EXPECT_FALSE(callback1_called);
    EXPECT_FALSE(result2.IsReady());

    web_contents_tester().TestDidFinishLoad(url2);
    EXPECT_EQ(WebAppUrlLoader::Result::kUrlLoaded, result2.Get());
    EXPECT_FALSE(callback1_called);
    EXPECT_THAT(histogram_tester.GetAllSamples("Webapp.WebAppUrlLoaderResult"),
                BucketsAre(Bucket(WebAppUrlLoader::Result::kUrlLoaded, 1)));
  }

  // Part 2: A prior task whose result task was already queued before
  // preemption does not invoke its callback or record a duplicate histogram.
  {
    const GURL url3{"https://example.com/3"};
    bool callback3_called = false;
    loader().LoadUrl(url3, web_contents(),
                     WebAppUrlLoader::UrlComparison::kExact,
                     base::BindLambdaForTesting([&](WebAppUrlLoader::Result) {
                       callback3_called = true;
                     }));
    CommitPrepareForLoadAndWaitForPendingTarget();

    // Commit `url3` cleanly so `DidFinishLoad` calls `PostResultTask()`
    // (which runs `Observe(nullptr)` and queues `CompleteOperation`), then
    // snapshot histograms before preempting with `PrepareForLoad()`.
    base::HistogramTester histogram_tester;
    web_contents_tester().CommitPendingNavigation();
    EXPECT_FALSE(callback3_called);

    base::test::TestFuture<WebAppUrlLoader::Result> prepare_future;
    loader().PrepareForLoad(web_contents(), prepare_future.GetCallback());
    web_contents_tester().CommitPendingNavigation();
    EXPECT_EQ(WebAppUrlLoader::Result::kUrlLoaded, prepare_future.Get());
    EXPECT_FALSE(callback3_called);
    EXPECT_THAT(histogram_tester.GetAllSamples("Webapp.WebAppUrlLoaderResult"),
                IsEmpty());
  }
}

TEST_F(WebAppUrlLoaderTest,
       OverlappingLoadUrlOnCleanPreparedPage_CancelsEarlierNoOpPrepare) {
  {
    base::test::TestFuture<WebAppUrlLoader::Result> prepare_future;
    loader().PrepareForLoad(web_contents(), prepare_future.GetCallback());
    web_contents_tester().CommitPendingNavigation();
    ASSERT_EQ(WebAppUrlLoader::Result::kUrlLoaded, prepare_future.Get());
  }

  base::HistogramTester histogram_tester;
  const GURL url1{"https://example.com/1"};
  const GURL url2{"https://example.com/2"};

  base::test::TestFuture<WebAppUrlLoader::Result> future1;
  base::test::TestFuture<WebAppUrlLoader::Result> future2;
  loader().LoadUrl(url1, web_contents(), WebAppUrlLoader::UrlComparison::kExact,
                   future1.GetCallback());
  loader().LoadUrl(url2, web_contents(), WebAppUrlLoader::UrlComparison::kExact,
                   future2.GetCallback());

  FlushTaskRunner();
  ASSERT_NE(nullptr, web_contents()->GetController().GetPendingEntry());
  EXPECT_EQ(url2, web_contents()->GetController().GetPendingEntry()->GetURL());
  EXPECT_FALSE(future1.IsReady());

  web_contents_tester().CommitPendingNavigation();
  EXPECT_EQ(WebAppUrlLoader::Result::kUrlLoaded, future2.Get());
  EXPECT_FALSE(future1.IsReady());
  EXPECT_THAT(histogram_tester.GetAllSamples("Webapp.WebAppUrlLoaderResult"),
              BucketsAre(Bucket(WebAppUrlLoader::Result::kUrlLoaded, 1)));
}

TEST_F(
    WebAppUrlLoaderTest,
    LoaderDestructionBlocksDirectResponseAndFailRequestUnderPersistentPolicy) {
  ThrottleForwardingContentBrowserClient browser_client;
  content::ScopedContentBrowserClientSetting scoped_client(&browser_client);
  std::unique_ptr<content::WebContents> bg_contents =
      WebAppUrlLoader::CreateBackgroundWebContents(browser_context());
  ASSERT_TRUE(
      WebAppUrlLoader::HasPersistentNavigationPolicy(bg_contents.get()));

  // (a) A non-redirecting 200 OK Commit() after loader destruction is canceled
  // by WillProcessResponse().
  {
    auto local_loader = std::make_unique<WebAppUrlLoader>();
    bool callback_called = false;
    local_loader->LoadUrl(
        GURL("https://example.com/ok"), bg_contents.get(),
        WebAppUrlLoader::UrlComparison::kExact,
        base::BindLambdaForTesting(
            [&](WebAppUrlLoader::Result) { callback_called = true; }));
    {
      auto prepare_sim = content::NavigationSimulator::CreateFromPending(
          bg_contents->GetController());
      ASSERT_TRUE(prepare_sim);
      prepare_sim->Commit();
    }
    FlushTaskRunner();
    ASSERT_NE(nullptr, bg_contents->GetController().GetPendingEntry());

    local_loader.reset();

    auto simulator = content::NavigationSimulator::CreateFromPending(
        bg_contents->GetController());
    ASSERT_TRUE(simulator);
    simulator->Commit();
    EXPECT_EQ(content::NavigationThrottle::CANCEL_AND_IGNORE,
              simulator->GetLastThrottleCheckResult().action());
    EXPECT_EQ(GURL(url::kAboutBlankURL), bg_contents->GetLastCommittedURL());
    EXPECT_FALSE(callback_called);
  }

  // (b) A network failure after loader destruction is canceled by
  // WillFailRequest().
  {
    auto local_loader = std::make_unique<WebAppUrlLoader>();
    bool callback_called = false;
    local_loader->LoadUrl(
        GURL("https://example.com/err"), bg_contents.get(),
        WebAppUrlLoader::UrlComparison::kExact,
        base::BindLambdaForTesting(
            [&](WebAppUrlLoader::Result) { callback_called = true; }));
    FlushTaskRunner();
    ASSERT_NE(nullptr, bg_contents->GetController().GetPendingEntry());

    local_loader.reset();

    auto simulator = content::NavigationSimulator::CreateFromPending(
        bg_contents->GetController());
    ASSERT_TRUE(simulator);
    simulator->Fail(net::ERR_CONNECTION_RESET);
    EXPECT_EQ(content::NavigationThrottle::CANCEL_AND_IGNORE,
              simulator->GetLastThrottleCheckResult().action());
    EXPECT_EQ(GURL(url::kAboutBlankURL), bg_contents->GetLastCommittedURL());
    EXPECT_FALSE(callback_called);
  }
}

TEST_F(WebAppUrlLoaderTest,
       CancelOperation_CallbackDestructorDestroyingWebContentsDoesNotCrash) {
  std::unique_ptr<content::WebContents> bg_contents =
      WebAppUrlLoader::CreateBackgroundWebContents(browser_context());
  bool first_callback_called = false;
  base::ScopedClosureRunner destroy_contents(
      base::BindLambdaForTesting([&]() { bg_contents.reset(); }));
  loader().PrepareForLoad(
      bg_contents.get(),
      base::BindOnce([](base::ScopedClosureRunner, bool* called,
                        WebAppUrlLoader::Result) { *called = true; },
                     std::move(destroy_contents), &first_callback_called));
  ASSERT_NE(nullptr, bg_contents->GetController().GetPendingEntry());

  // Starting a second `PrepareForLoad()` cancels the first task, whose callback
  // destructor destroys `bg_contents`. `~WebAppUrlLoaderTask()` must stop
  // observing before destroying `callback_`, and the second `PrepareForLoad()`
  // must detect destruction via its `WeakPtr`.
  base::test::TestFuture<WebAppUrlLoader::Result> future2;
  loader().PrepareForLoad(bg_contents.get(), future2.GetCallback());

  EXPECT_EQ(nullptr, bg_contents.get());
  EXPECT_FALSE(first_callback_called);
  EXPECT_EQ(WebAppUrlLoader::Result::kFailedWebContentsDestroyed,
            future2.Get());
}

TEST_F(WebAppUrlLoaderTest,
       CancelOperation_CallbackDestructorReenteringPrepareForLoadDoesNotCrash) {
  // Keep the first two `about:blank` resets paused in
  // `WillCommitWithoutUrlLoader()` so `LoadURLWithParams()` cancels each prior
  // `NavigationRequest` instead of leaving an uncommitted `READY_TO_COMMIT`
  // request that causes `TestWebContents` navigation queueing to stall the
  // third reset.
  class DeferringThrottle : public content::NavigationThrottle {
   public:
    DeferringThrottle(content::NavigationThrottleRegistry& registry,
                      int& defers_remaining)
        : content::NavigationThrottle(registry),
          defers_remaining_(defers_remaining) {}
    ~DeferringThrottle() override = default;

    ThrottleCheckResult WillCommitWithoutUrlLoader() override {
      if (*defers_remaining_ > 0) {
        --(*defers_remaining_);
        return DEFER;
      }
      return PROCEED;
    }

    const char* GetNameForLogging() override { return "DeferringThrottle"; }

   private:
    const raw_ref<int> defers_remaining_;
  };

  class DeferringContentBrowserClient : public content::ContentBrowserClient {
   public:
    explicit DeferringContentBrowserClient(int defers_remaining)
        : defers_remaining_(defers_remaining) {}

    void CreateThrottlesForCommitWithoutUrlLoader(
        content::NavigationThrottleRegistry& registry) override {
      registry.AddThrottle(
          std::make_unique<DeferringThrottle>(registry, defers_remaining_));
    }

    int defers_remaining() const { return defers_remaining_; }

   private:
    int defers_remaining_;
  };

  DeferringContentBrowserClient browser_client(/*defers_remaining=*/2);
  content::ScopedContentBrowserClientSetting scoped_client(&browser_client);

  base::test::TestFuture<WebAppUrlLoader::Result> reentrant_future;
  base::ScopedClosureRunner reenter_prepare(base::BindLambdaForTesting([&]() {
    loader().PrepareForLoad(web_contents(), reentrant_future.GetCallback());
  }));
  bool first_callback_called = false;
  loader().PrepareForLoad(
      web_contents(),
      base::BindOnce([](base::ScopedClosureRunner, bool* called,
                        WebAppUrlLoader::Result) { *called = true; },
                     std::move(reenter_prepare), &first_callback_called));
  ASSERT_NE(nullptr, web_contents()->GetController().GetPendingEntry());

  base::test::TestFuture<WebAppUrlLoader::Result> outer_future;
  loader().PrepareForLoad(web_contents(), outer_future.GetCallback());
  EXPECT_EQ(0, browser_client.defers_remaining());
  web_contents_tester().CommitPendingNavigation();

  EXPECT_FALSE(first_callback_called);
  EXPECT_FALSE(reentrant_future.IsReady());
  EXPECT_EQ(WebAppUrlLoader::Result::kUrlLoaded, outer_future.Get());
}

TEST_F(WebAppUrlLoaderTest,
       ConcurrentOperationsOnDistinctWebContentsDoNotCancelEachOther) {
  base::test::TestFuture<WebAppUrlLoader::Result> future1;
  loader().PrepareForLoad(web_contents(), future1.GetCallback());

  std::unique_ptr<content::WebContents> bg_contents =
      WebAppUrlLoader::CreateBackgroundWebContents(browser_context());
  base::test::TestFuture<WebAppUrlLoader::Result> future2;
  loader().PrepareForLoad(bg_contents.get(), future2.GetCallback());

  web_contents_tester().CommitPendingNavigation();
  auto bg_sim = content::NavigationSimulator::CreateFromPending(
      bg_contents->GetController());
  ASSERT_TRUE(bg_sim);
  bg_sim->Commit();

  EXPECT_EQ(WebAppUrlLoader::Result::kUrlLoaded, future1.Get());
  EXPECT_EQ(WebAppUrlLoader::Result::kUrlLoaded, future2.Get());
}

TEST_F(WebAppUrlLoaderTest,
       LoadUrl_DisallowedUrlsFailImmediatelyWithoutTimeout) {
  bool already_prepared = false;
  for (const GURL& url :
       {GURL("filesystem:https://example.com/temporary/doc.html"),
        GURL("blob:https://example.com/1234"), GURL(),
        GURL("file:///tmp/page.html"), GURL("data:text/html,hello"),
        GURL("view-source:filesystem:https://example.com/temporary/doc.html"),
        GURL("view-source:blob:https://example.com/1234")}) {
    SCOPED_TRACE(url.possibly_invalid_spec());
    ExpectLoadUrlFailsImmediatelyWithoutTimeout(
        content::NavigationController::LoadURLParams(url),
        /*already_prepared=*/already_prepared);
    already_prepared = true;
    EXPECT_EQ(nullptr, web_contents()->GetController().GetPendingEntry());
  }
}

TEST_F(WebAppUrlLoaderTest,
       LoadUrl_RejectedUrlFailsWithDestroyedWhenWebContentsDestroyed) {
  class DestroyingPrepareWebAppUrlLoader : public WebAppUrlLoader {
   public:
    explicit DestroyingPrepareWebAppUrlLoader(base::OnceClosure on_prepare)
        : on_prepare_(std::move(on_prepare)) {}

    void PrepareForLoad(content::WebContents* web_contents,
                        ResultCallback complete) override {
      std::move(on_prepare_).Run();
      std::move(complete).Run(Result::kUrlLoaded);
    }

   private:
    base::OnceClosure on_prepare_;
  };

  base::HistogramTester histogram_tester;
  DestroyingPrepareWebAppUrlLoader custom_loader(
      base::BindLambdaForTesting([this]() { DeleteContents(); }));
  base::test::TestFuture<WebAppUrlLoader::Result> result;
  custom_loader.LoadUrl(
      GURL("filesystem:https://example.com/temporary/doc.html"), web_contents(),
      WebAppUrlLoader::UrlComparison::kExact, result.GetCallback());
  EXPECT_EQ(WebAppUrlLoader::Result::kFailedWebContentsDestroyed, result.Get());
  EXPECT_THAT(histogram_tester.GetAllSamples("Webapp.WebAppUrlLoaderResult"),
              BucketsAre(Bucket(
                  WebAppUrlLoader::Result::kFailedWebContentsDestroyed, 1)));
}

}  // namespace
}  // namespace webapps
