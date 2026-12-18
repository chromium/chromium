// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/web_distiller/content/browser/web_distiller_viewer_source.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted_memory.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "components/web_distiller/content/browser/distiller_javascript_service_impl.h"
#include "components/web_distiller/content/browser/distiller_javascript_utils.h"
#include "components/web_distiller/content/common/mojom/distiller_javascript_service.mojom.h"
#include "components/web_distiller/core/distilled_page_prefs.h"
#include "components/web_distiller/core/distiller.h"
#include "components/web_distiller/core/distiller_page.h"
#include "components/web_distiller/core/proto/distilled_article.pb.h"
#include "components/web_distiller/core/proto/distilled_page.pb.h"
#include "components/web_distiller/core/url_constants.h"
#include "components/web_distiller/core/url_utils.h"
#include "components/web_distiller/core/viewer.h"
#include "components/web_distiller/core/web_distiller_service.h"
#include "content/public/browser/child_process_security_policy.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/reload_type.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/common/isolated_world_ids.h"
#include "content/public/common/url_constants.h"
#include "content/public/test/fake_local_frame.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_content_browser_client.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_utils.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "net/base/net_errors.h"
#include "services/network/public/mojom/content_security_policy.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/size.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace web_distiller {

namespace {

constexpr char16_t kFlushBarrierScript[] = u"__flush_barrier__";

// Returns `GURL("chrome-distiller://uuid/path")`.
GURL GetURL(std::string_view path) {
  return GURL(base::StrCat(
      {kWebDistillerScheme, url::kStandardSchemeSeparator, "uuid/", path}));
}

class RecordingLocalFrame : public content::FakeLocalFrame {
 public:
  RecordingLocalFrame() = default;
  ~RecordingLocalFrame() override = default;

  void Bind(content::RenderFrameHost* rfh) {
    bound_rfh_id_ = rfh->GetGlobalId();
    content::RenderFrameHostTester::For(rfh)->InitializeRenderFrameIfNeeded();
    content::RenderFrameHostTester::For(rfh)->ResetLocalFrame();
    Init(rfh->GetRemoteAssociatedInterfaces());
  }

  void Flush() {
    content::RenderFrameHost* rfh =
        content::RenderFrameHost::FromID(bound_rfh_id_);
    if (!rfh || !rfh->IsRenderFrameLive()) {
      return;
    }
    base::test::TestFuture<base::Value> barrier;
    rfh->ExecuteJavaScriptInIsolatedWorld(
        kFlushBarrierScript, barrier.GetCallback(),
        content::ISOLATED_WORLD_ID_CONTENT_END);
    ASSERT_TRUE(barrier.Wait());
  }

  void JavaScriptExecuteRequestInIsolatedWorld(
      const std::u16string& javascript,
      bool wants_result,
      int32_t world_id,
      JavaScriptExecuteRequestInIsolatedWorldCallback callback) override {
    if (javascript != kFlushBarrierScript) {
      scripts_.push_back(base::UTF16ToUTF8(javascript));
    }
    if (callback) {
      std::move(callback).Run(base::Value());
    }
  }

  bool HasScriptContaining(std::string_view needle) const {
    return std::ranges::any_of(scripts_, [needle](const std::string& script) {
      return script.find(needle) != std::string::npos;
    });
  }

 private:
  content::GlobalRenderFrameHostId bound_rfh_id_;
  std::vector<std::string> scripts_;
};

class TestDistiller : public Distiller {
 public:
  TestDistiller() = default;
  ~TestDistiller() override = default;

  void DistillPage(const GURL& url,
                   std::unique_ptr<DistillerPage> distiller_page,
                   DistillationFinishedCallback finished_cb) override {
    url_ = url;
    distiller_page_ = std::move(distiller_page);
    finished_cb_ = std::move(finished_cb);
  }

  void CompleteWithHtml(const std::string& title, const std::string& html) {
    ASSERT_TRUE(finished_cb_);
    auto article = std::make_unique<DistilledArticleProto>();
    article->set_title(title);
    DistilledPageProto* page = article->add_pages();
    page->set_url(url_.spec());
    page->set_html(html);
    std::move(finished_cb_)
        .Run(std::move(article), DistillationParseResult::kSuccess);
  }

  base::WeakPtr<TestDistiller> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  GURL url_;
  std::unique_ptr<DistillerPage> distiller_page_;
  DistillationFinishedCallback finished_cb_;
  base::WeakPtrFactory<TestDistiller> weak_ptr_factory_{this};
};

class CountingDistillerFactory : public DistillerFactory {
 public:
  CountingDistillerFactory() = default;
  ~CountingDistillerFactory() override = default;

  std::unique_ptr<Distiller> CreateDistiller() override {
    ++created_count_;
    auto distiller = std::make_unique<TestDistiller>();
    last_distiller_ = distiller->GetWeakPtr();
    return distiller;
  }

  int created_count() const { return created_count_; }
  TestDistiller* last_distiller() const { return last_distiller_.get(); }

 private:
  int created_count_ = 0;
  base::WeakPtr<TestDistiller> last_distiller_;
};

class StubDistillerPage : public DistillerPage {
 public:
  StubDistillerPage() = default;
  ~StubDistillerPage() override = default;

 protected:
  void DistillPageImpl(const GURL& url, const std::string& script) override {}
};

class StubDistillerPageFactory : public DistillerPageFactory {
 public:
  StubDistillerPageFactory() = default;
  ~StubDistillerPageFactory() override = default;

  std::unique_ptr<DistillerPage> CreateDistillerPage(
      const gfx::Size& render_view_size) const override {
    return std::make_unique<StubDistillerPage>();
  }

  std::unique_ptr<DistillerPage> CreateDistillerPageWithHandle(
      std::unique_ptr<SourcePageHandle> handle) const override {
    return std::make_unique<StubDistillerPage>();
  }
};

}  // namespace

class WebDistillerViewerSourceTest : public content::RenderViewHostTestHarness {
 protected:
  void SetUp() override {
    content::RenderViewHostTestHarness::SetUp();
    if (!DistillerJavaScriptWorldIdIsSet()) {
      SetDistillerJavaScriptWorldId(content::ISOLATED_WORLD_ID_CONTENT_END);
    }
    pref_service_ =
        std::make_unique<sync_preferences::TestingPrefServiceSyncable>();
    DistilledPagePrefs::RegisterProfilePrefs(pref_service_->registry());

    auto distiller_factory = std::make_unique<CountingDistillerFactory>();
    distiller_factory_ = distiller_factory.get();
    service_ = std::make_unique<WebDistillerService>(
        std::move(distiller_factory),
        std::make_unique<StubDistillerPageFactory>(),
        std::make_unique<DistilledPagePrefs>(pref_service_.get()),
        /*distiller_ui_handle=*/nullptr);
    source_ = std::make_unique<WebDistillerViewerSource>(service_.get());
  }

  void TearDown() override {
    source_.reset();
    DeleteContents();
    // Drain two sequential FIFO barriers so `DeleteSoon` tasks (`TaskTracker`,
    // `Distiller`) finish before `service_` is destroyed.
    DrainPendingTasks();
    DrainPendingTasks();
    distiller_factory_ = nullptr;
    service_.reset();
    pref_service_.reset();
    content::RenderViewHostTestHarness::TearDown();
  }

  void DrainPendingTasks() {
    base::RunLoop loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, loop.QuitClosure());
    loop.Run();
  }

  scoped_refptr<base::RefCountedMemory> RequestData(const GURL& url) {
    base::test::TestFuture<scoped_refptr<base::RefCountedMemory>> data_future;
    source_->StartDataRequest(
        url,
        base::BindRepeating(&WebDistillerViewerSourceTest::web_contents,
                            base::Unretained(this)),
        data_future.GetCallback());
    return data_future.Get();
  }

  void CommitViewerNavigation(content::NavigationSimulator* sim,
                              const GURL& viewer_url,
                              RecordingLocalFrame& frame) {
    ASSERT_NE(nullptr, RequestData(viewer_url));
    sim->ReadyToCommit();
    frame.Bind(sim->GetFinalRenderFrameHost());
    sim->Commit();
    frame.Flush();
  }

  std::unique_ptr<sync_preferences::TestingPrefServiceSyncable> pref_service_;
  std::unique_ptr<WebDistillerService> service_;
  std::unique_ptr<WebDistillerViewerSource> source_;
  raw_ptr<CountingDistillerFactory> distiller_factory_ = nullptr;
};

TEST_F(WebDistillerViewerSourceTest, TestMimeType) {
  WebDistillerViewerSource source(/*web_distiller_service=*/nullptr);
  EXPECT_EQ("text/css", source.GetMimeType(GetURL(kViewerCssPath)));
  EXPECT_EQ("text/html", source.GetMimeType(GetURL("anythingelse")));
}

// Tests that the viewer CSP defaults to 'none' and only opens the directives
// distilled articles need.
TEST_F(WebDistillerViewerSourceTest, ContentSecurityPolicy) {
  using network::mojom::CSPDirectiveName;
  WebDistillerViewerSource source(/*web_distiller_service=*/nullptr);
  EXPECT_EQ("default-src 'none';",
            source.GetContentSecurityPolicy(CSPDirectiveName::DefaultSrc));
  EXPECT_EQ("img-src 'self' data: http: https:;",
            source.GetContentSecurityPolicy(CSPDirectiveName::ImgSrc));
  EXPECT_EQ("media-src http: https:;",
            source.GetContentSecurityPolicy(CSPDirectiveName::MediaSrc));
  EXPECT_EQ("font-src https://fonts.gstatic.com;",
            source.GetContentSecurityPolicy(CSPDirectiveName::FontSrc));
  EXPECT_EQ("form-action 'none';",
            source.GetContentSecurityPolicy(CSPDirectiveName::FormAction));
  EXPECT_EQ("base-uri 'none';",
            source.GetContentSecurityPolicy(CSPDirectiveName::BaseURI));
  EXPECT_EQ("style-src 'self' https://fonts.googleapis.com;",
            source.GetContentSecurityPolicy(CSPDirectiveName::StyleSrc));
  EXPECT_EQ("child-src 'none';",
            source.GetContentSecurityPolicy(CSPDirectiveName::ChildSrc));
  EXPECT_EQ(
      "frame-src https://www.youtube.com https://youtube.com "
      "https://www.youtube-nocookie.com;",
      source.GetContentSecurityPolicy(CSPDirectiveName::FrameSrc));
  EXPECT_EQ("fenced-frame-src 'none';",
            source.GetContentSecurityPolicy(CSPDirectiveName::FencedFrameSrc));
  // worker-src is left empty so that it falls back to child-src 'none'.
  EXPECT_EQ("", source.GetContentSecurityPolicy(CSPDirectiveName::WorkerSrc));
  // connect-src is left empty so that it inherits default-src 'none'.
  EXPECT_EQ("", source.GetContentSecurityPolicy(CSPDirectiveName::ConnectSrc));
  EXPECT_EQ("", source.GetContentSecurityPolicy(
                    CSPDirectiveName::RequireTrustedTypesFor));
  EXPECT_EQ("",
            source.GetContentSecurityPolicy(CSPDirectiveName::TrustedTypes));
  // object-src and script-src are inherited from content::URLDataSource.
  // script-src is what blocks script in untrusted distilled markup, so both
  // are pinned exactly.
  EXPECT_EQ("object-src 'none';",
            source.GetContentSecurityPolicy(CSPDirectiveName::ObjectSrc));
  EXPECT_EQ("script-src chrome://resources 'self';",
            source.GetContentSecurityPolicy(CSPDirectiveName::ScriptSrc));
}

// Tests that `kViewerSaveFontScalingPath` requests persist the font scaling
// preference and complete with an empty response rather than falling through
// into the main document request path.
TEST_F(WebDistillerViewerSourceTest,
       TestSaveFontScalingCompletesWithoutViewerCreation) {
  sync_preferences::TestingPrefServiceSyncable pref_service;
  DistilledPagePrefs::RegisterProfilePrefs(pref_service.registry());
  WebDistillerService service(
      /*distiller_factory=*/nullptr,
      /*distiller_page_factory=*/nullptr,
      std::make_unique<DistilledPagePrefs>(&pref_service),
      /*distiller_ui_handle=*/nullptr);
  WebDistillerViewerSource source(&service);

  base::test::TestFuture<scoped_refptr<base::RefCountedMemory>> data_future;
  source.StartDataRequest(
      GetURL(base::StrCat({kViewerSaveFontScalingPath, "1.5"})),
      base::BindRepeating(&WebDistillerViewerSourceTest::web_contents,
                          base::Unretained(this)),
      data_future.GetCallback());

  EXPECT_EQ(nullptr, data_future.Get());
  EXPECT_FLOAT_EQ(1.5f, service.GetDistilledPagePrefs()->GetFontScaling());

  // Minimum supported scale (50% / 0.5f) is accepted.
  base::test::TestFuture<scoped_refptr<base::RefCountedMemory>> min_future;
  source.StartDataRequest(
      GetURL(base::StrCat({kViewerSaveFontScalingPath, "0.5"})),
      base::BindRepeating(&WebDistillerViewerSourceTest::web_contents,
                          base::Unretained(this)),
      min_future.GetCallback());
  EXPECT_EQ(nullptr, min_future.Get());
  EXPECT_FLOAT_EQ(0.5f, service.GetDistilledPagePrefs()->GetFontScaling());

  // Maximum supported scale (300% / 3.0f) is accepted.
  base::test::TestFuture<scoped_refptr<base::RefCountedMemory>> max_future;
  source.StartDataRequest(
      GetURL(base::StrCat({kViewerSaveFontScalingPath, "3.0"})),
      base::BindRepeating(&WebDistillerViewerSourceTest::web_contents,
                          base::Unretained(this)),
      max_future.GetCallback());
  EXPECT_EQ(nullptr, max_future.Get());
  EXPECT_FLOAT_EQ(3.0f, service.GetDistilledPagePrefs()->GetFontScaling());

  // Out-of-bounds, negative, malformed, and non-finite values are ignored.
  for (std::string_view invalid : {"", "abc", "-1.0", "0.4", "0.499", "3.001",
                                   "3.1", "NaN", "inf", "-inf"}) {
    base::test::TestFuture<scoped_refptr<base::RefCountedMemory>>
        invalid_future;
    source.StartDataRequest(
        GetURL(base::StrCat({kViewerSaveFontScalingPath, invalid})),
        base::BindRepeating(&WebDistillerViewerSourceTest::web_contents,
                            base::Unretained(this)),
        invalid_future.GetCallback());
    EXPECT_EQ(nullptr, invalid_future.Get());
    EXPECT_FLOAT_EQ(3.0f, service.GetDistilledPagePrefs()->GetFontScaling());
  }
}

TEST_F(WebDistillerViewerSourceTest,
       DistillerJavaScriptServiceStoresPrefsAndDisconnectsOnNavigation) {
  sync_preferences::TestingPrefServiceSyncable pref_service;
  DistilledPagePrefs::RegisterProfilePrefs(pref_service.registry());
  WebDistillerService service(
      /*distiller_factory=*/nullptr,
      /*distiller_page_factory=*/nullptr,
      std::make_unique<DistilledPagePrefs>(&pref_service),
      /*distiller_ui_handle=*/nullptr);

  NavigateAndCommit(GetURL("article"));

  mojo::Remote<mojom::DistillerJavaScriptService> remote;
  CreateDistillerJavaScriptService(*main_rfh(), service.GetWeakPtr(),
                                   remote.BindNewPipeAndPassReceiver());

  remote->HandleStoreFontScalingPref(kMinFontScale);
  remote.FlushForTesting();
  EXPECT_FLOAT_EQ(0.5f, service.GetDistilledPagePrefs()->GetFontScaling());

  remote->HandleStoreThemePref(mojom::Theme::kSepia);
  remote->HandleStoreFontFamilyPref(mojom::FontFamily::kMonospace);
  remote->HandleStoreFontScalingPref(2.5f);
  remote.FlushForTesting();

  EXPECT_TRUE(remote.is_connected());
  EXPECT_EQ(mojom::Theme::kSepia, service.GetDistilledPagePrefs()->GetTheme());
  EXPECT_EQ(mojom::FontFamily::kMonospace,
            service.GetDistilledPagePrefs()->GetFontFamily());
  EXPECT_FLOAT_EQ(2.5f, service.GetDistilledPagePrefs()->GetFontScaling());

  // Cross-document navigation out of the distilled page should destroy the
  // document-scoped service and ignore subsequent messages.
  NavigateAndCommit(GURL("https://www.example.com/"));
  remote->HandleStoreThemePref(mojom::Theme::kDark);
  remote.FlushForTesting();

  EXPECT_FALSE(remote.is_connected());
  EXPECT_EQ(mojom::Theme::kSepia, service.GetDistilledPagePrefs()->GetTheme());
}

TEST_F(WebDistillerViewerSourceTest,
       DistillerJavaScriptServiceRejectsOutOfBoundsFontScale) {
  sync_preferences::TestingPrefServiceSyncable pref_service;
  DistilledPagePrefs::RegisterProfilePrefs(pref_service.registry());
  WebDistillerService service(
      /*distiller_factory=*/nullptr,
      /*distiller_page_factory=*/nullptr,
      std::make_unique<DistilledPagePrefs>(&pref_service),
      /*distiller_ui_handle=*/nullptr);

  NavigateAndCommit(GetURL("article"));

  for (float invalid_scale : {-1.0f, 0.4f, std::nextafter(kMinFontScale, 0.0f),
                              std::nextafter(kMaxFontScale, INFINITY),
                              kMaxFontScale + 0.1f, NAN, INFINITY, -INFINITY}) {
    mojo::test::BadMessageObserver bad_message_observer;
    mojo::Remote<mojom::DistillerJavaScriptService> remote;
    CreateDistillerJavaScriptService(*main_rfh(), service.GetWeakPtr(),
                                     remote.BindNewPipeAndPassReceiver());
    remote->HandleStoreFontScalingPref(invalid_scale);
    EXPECT_EQ("Invalid font scale", bad_message_observer.WaitForBadMessage());
    remote.FlushForTesting();
    EXPECT_FALSE(remote.is_connected());
    EXPECT_FLOAT_EQ(1.0f, service.GetDistilledPagePrefs()->GetFontScaling());
  }
}

TEST_F(WebDistillerViewerSourceTest,
       AbortedNavigationDoesNotDistillOrInjectIntoRetainedDocument) {
  const GURL article_url("https://example.com/article");
  const GURL viewer_url = url_utils::GetDistillerViewUrlFromUrl(
      kWebDistillerScheme, article_url, "Article");

  auto blank_sim = content::NavigationSimulator::CreateBrowserInitiated(
      GURL(url::kAboutBlankURL), web_contents());
  blank_sim->SetKeepLoading(/*keep_loading=*/true);
  blank_sim->ReadyToCommit();
  RecordingLocalFrame blank_frame;
  blank_frame.Bind(blank_sim->GetFinalRenderFrameHost());
  blank_sim->Commit();

  auto viewer_sim = content::NavigationSimulator::CreateBrowserInitiated(
      viewer_url, web_contents());
  viewer_sim->Start();
  ASSERT_NE(nullptr, RequestData(viewer_url));
  viewer_sim->Fail(net::ERR_ABORTED);

  if (TestDistiller* distiller = distiller_factory_->last_distiller()) {
    distiller->CompleteWithHtml("Article Title", "<p>DISTILLED_BODY</p>");
    DrainPendingTasks();
  }

  blank_sim->StopLoading();
  blank_frame.Flush();

  EXPECT_EQ(0, distiller_factory_->created_count());
  EXPECT_FALSE(service_->HasTaskTrackerForTesting(article_url));
  EXPECT_FALSE(blank_frame.HasScriptContaining("DISTILLED_BODY"));
  EXPECT_FALSE(blank_frame.HasScriptContaining("addToPage"));
}

TEST_F(WebDistillerViewerSourceTest, CommittedViewerReceivesDistilledArticle) {
  const GURL article_url("https://example.com/article");
  const GURL viewer_url = url_utils::GetDistillerViewUrlFromUrl(
      kWebDistillerScheme, article_url, "Article");

  auto viewer_sim = content::NavigationSimulator::CreateBrowserInitiated(
      viewer_url, web_contents());
  viewer_sim->Start();
  RecordingLocalFrame viewer_frame;
  CommitViewerNavigation(viewer_sim.get(), viewer_url, viewer_frame);
  ASSERT_EQ(1, distiller_factory_->created_count());

  distiller_factory_->last_distiller()->CompleteWithHtml(
      "Article Title", "<p>DISTILLED_BODY</p>");
  viewer_frame.Flush();

  EXPECT_TRUE(viewer_frame.HasScriptContaining("DISTILLED_BODY"));
}

TEST_F(WebDistillerViewerSourceTest, NavigatingAwayCancelsDistillation) {
  const GURL article_url("https://example.com/article");
  const GURL viewer_url = url_utils::GetDistillerViewUrlFromUrl(
      kWebDistillerScheme, article_url, "Article");

  auto viewer_sim = content::NavigationSimulator::CreateBrowserInitiated(
      viewer_url, web_contents());
  viewer_sim->Start();
  RecordingLocalFrame viewer_frame;
  CommitViewerNavigation(viewer_sim.get(), viewer_url, viewer_frame);
  ASSERT_TRUE(service_->HasTaskTrackerForTesting(article_url));

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://example.com/other"));
  DrainPendingTasks();

  EXPECT_FALSE(service_->HasTaskTrackerForTesting(article_url));
}

TEST_F(WebDistillerViewerSourceTest,
       CrossOriginRendererInitiatedCommitAndBrowserReloadAreBlocked) {
  const GURL first_url("https://a.example/article");
  const GURL first_viewer_url = url_utils::GetDistillerViewUrlFromUrl(
      kWebDistillerScheme, first_url, "First");
  const GURL second_url("https://b.example/article");
  const GURL second_viewer_url = url_utils::GetDistillerViewUrlFromUrl(
      kWebDistillerScheme, second_url, "Second");

  auto first_sim = content::NavigationSimulator::CreateBrowserInitiated(
      first_viewer_url, web_contents());
  first_sim->Start();
  RecordingLocalFrame first_frame;
  CommitViewerNavigation(first_sim.get(), first_viewer_url, first_frame);
  ASSERT_EQ(1, distiller_factory_->created_count());

  content::ChildProcessSecurityPolicy::GetInstance()->GrantRequestScheme(
      main_rfh()->GetProcess()->GetDeprecatedID(), kWebDistillerScheme);
  auto second_sim = content::NavigationSimulator::CreateRendererInitiated(
      second_viewer_url, main_rfh());
  second_sim->Start();
  RecordingLocalFrame second_frame;
  CommitViewerNavigation(second_sim.get(), second_viewer_url, second_frame);
  DrainPendingTasks();

  EXPECT_EQ(1, distiller_factory_->created_count());
  EXPECT_FALSE(service_->HasTaskTrackerForTesting(second_url));
  EXPECT_TRUE(second_frame.HasScriptContaining(viewer::GetErrorPageJs()));

  // Browser reload of a cross-origin renderer-created NavigationEntry keeps
  // the original `initiator_origin` and must still not start distillation.
  controller().Reload(content::ReloadType::NORMAL, /*check_for_repost=*/false);
  auto reload_sim =
      content::NavigationSimulator::CreateFromPending(controller());
  RecordingLocalFrame reload_frame;
  CommitViewerNavigation(reload_sim.get(), second_viewer_url, reload_frame);

  EXPECT_EQ(1, distiller_factory_->created_count());
  EXPECT_FALSE(service_->HasTaskTrackerForTesting(second_url));
  EXPECT_TRUE(reload_frame.HasScriptContaining(viewer::GetErrorPageJs()));

  // JS `history.back()` to the browser-created `first_viewer_url` entry
  // (`initiator_origin == nullopt`, `IsHistory() == true`) must still succeed.
  auto back_sim = content::NavigationSimulator::CreateHistoryNavigation(
      /*offset=*/-1, web_contents(), /*is_renderer_initiated=*/true);
  back_sim->Start();
  RecordingLocalFrame back_frame;
  CommitViewerNavigation(back_sim.get(), first_viewer_url, back_frame);

  EXPECT_TRUE(service_->HasTaskTrackerForTesting(first_url));
  EXPECT_FALSE(back_frame.HasScriptContaining(viewer::GetErrorPageJs()));
}

TEST_F(WebDistillerViewerSourceTest, ViewSourceDoesNotStartDistillation) {
  // ChromeContentBrowserClient::GetAdditionalViewSourceSchemes allows
  // `view-source:chrome-distiller://...`; mirror that here.
  class ViewSourceBrowserClient : public content::TestContentBrowserClient {
   public:
    void GetAdditionalViewSourceSchemes(
        std::vector<std::string>* additional_schemes) override {
      additional_schemes->push_back(kWebDistillerScheme);
    }
  };
  ViewSourceBrowserClient client;
  content::ScopedContentBrowserClientSetting setting(&client);

  const GURL article_url("https://example.com/article");
  const GURL viewer_url = url_utils::GetDistillerViewUrlFromUrl(
      kWebDistillerScheme, article_url, "Article");
  const GURL view_source_url(
      base::StrCat({content::kViewSourceScheme, ":", viewer_url.spec()}));

  auto sim = content::NavigationSimulator::CreateBrowserInitiated(
      view_source_url, web_contents());
  sim->Start();
  RecordingLocalFrame frame;
  CommitViewerNavigation(sim.get(), viewer_url, frame);
  DrainPendingTasks();

  EXPECT_EQ(0, distiller_factory_->created_count());
  EXPECT_FALSE(service_->HasTaskTrackerForTesting(article_url));
  EXPECT_FALSE(frame.HasScriptContaining(viewer::GetErrorPageJs()));
}

TEST_F(WebDistillerViewerSourceTest,
       PrefChangesApplyWhileCommittedAndStopAfterNavigation) {
  const GURL article_url("https://example.com/article");
  const GURL viewer_url = url_utils::GetDistillerViewUrlFromUrl(
      kWebDistillerScheme, article_url, "Article");

  auto viewer_sim = content::NavigationSimulator::CreateBrowserInitiated(
      viewer_url, web_contents());
  viewer_sim->Start();
  RecordingLocalFrame viewer_frame;
  CommitViewerNavigation(viewer_sim.get(), viewer_url, viewer_frame);

  service_->GetDistilledPagePrefs()->SetUserPrefTheme(mojom::Theme::kDark);
  viewer_frame.Flush();
  EXPECT_TRUE(viewer_frame.HasScriptContaining(
      viewer::GetDistilledPageThemeJs(mojom::Theme::kDark)));

  auto other_sim = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://example.com/other"), web_contents());
  other_sim->ReadyToCommit();
  RecordingLocalFrame other_frame;
  other_frame.Bind(other_sim->GetFinalRenderFrameHost());
  other_sim->Commit();
  DrainPendingTasks();

  service_->GetDistilledPagePrefs()->SetUserPrefTheme(mojom::Theme::kSepia);
  viewer_frame.Flush();
  other_frame.Flush();
  EXPECT_FALSE(viewer_frame.HasScriptContaining(
      viewer::GetDistilledPageThemeJs(mojom::Theme::kSepia)));
  EXPECT_FALSE(other_frame.HasScriptContaining(
      viewer::GetDistilledPageThemeJs(mojom::Theme::kSepia)));
}

}  // namespace web_distiller
