// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/loader/document_loader.h"

#include <string_view>
#include <utility>

#include "base/auto_reset.h"
#include "base/containers/span.h"
#include "base/memory/raw_ptr.h"
#include "base/rand_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/unguessable_token.h"
#include "gin/public/gin_embedders.h"
#include "net/base/features.h"
#include "net/storage_access_api/status.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/navigation/commit_url.h"
#include "third_party/blink/public/platform/platform.h"
#include "third_party/blink/public/platform/web_encoding_data.h"
#include "third_party/blink/public/platform/web_navigation_body_loader.h"
#include "third_party/blink/public/platform/web_policy_container.h"
#include "third_party/blink/public/platform/web_security_origin.h"
#include "third_party/blink/public/platform/web_string.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/node.h"
#include "third_party/blink/renderer/core/dom/visited_link_state.h"
#include "third_party/blink/renderer/core/frame/frame_test_helpers.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/web_local_frame_impl.h"
#include "third_party/blink/renderer/core/html/html_iframe_element.h"
#include "third_party/blink/renderer/core/html/html_object_element.h"
#include "third_party/blink/renderer/core/inspector/console_message.h"
#include "third_party/blink/renderer/core/loader/frame_loader.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/page/scoped_page_pauser.h"
#include "third_party/blink/renderer/core/testing/fake_local_frame_host.h"
#include "third_party/blink/renderer/core/testing/mock_policy_container_host.h"
#include "third_party/blink/renderer/core/testing/scoped_fake_plugin_registry.h"
#include "third_party/blink/renderer/core/testing/sim/sim_compositor.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_response.h"
#include "third_party/blink/renderer/platform/loader/fetch/url_loader/url_loader_client.h"
#include "third_party/blink/renderer/platform/loader/static_data_navigation_body_loader.h"
#include "third_party/blink/renderer/platform/network/blink_schemeful_site.h"
#include "third_party/blink/renderer/platform/scheduler/public/page_scheduler.h"
#include "third_party/blink/renderer/platform/storage/blink_storage_key.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/testing_platform_support.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/url_loader_mock_factory.h"
#include "third_party/blink/renderer/platform/testing/url_test_helpers.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/wtf/casting.h"
#include "third_party/blink/renderer/platform/wtf/deque.h"

namespace blink {
namespace {

// Forwards calls from BodyDataReceived() to DecodedBodyDataReceived().
class DecodedBodyLoader : public StaticDataNavigationBodyLoader {
 public:
  void StartLoadingBody(Client* client) override {
    client_ = std::make_unique<DecodedDataPassthroughClient>(client);
    StaticDataNavigationBodyLoader::StartLoadingBody(client_.get());
  }

 private:
  class DecodedDataPassthroughClient : public WebNavigationBodyLoader::Client {
   public:
    explicit DecodedDataPassthroughClient(Client* client) : client_(client) {}

    void BodyDataReceived(base::span<const char> data) override {
      client_->DecodedBodyDataReceived(
          String(base::as_bytes(data)).ToAsciiUpper(),
          WebEncodingData{.encoding = "utf-8"}, base::SpanOrSize(data));
    }

    void DecodedBodyDataReceived(
        const WebString& data,
        const WebEncodingData& encoding_data,
        base::SpanOrSize<const char> encoded_data) override {
      client_->DecodedBodyDataReceived(data, encoding_data, encoded_data);
    }

    void BodyLoadingFinished(base::TimeTicks completion_time,
                             int64_t total_encoded_data_length,
                             int64_t total_encoded_body_length,
                             int64_t total_decoded_body_length,
                             const std::optional<WebURLError>& error) override {
      client_->BodyLoadingFinished(completion_time, total_encoded_data_length,
                                   total_encoded_body_length,
                                   total_decoded_body_length, error);
    }

   private:
    raw_ptr<Client, DanglingUntriaged> client_;
  };

  std::unique_ptr<DecodedDataPassthroughClient> client_;
};

class BodyLoaderTestDelegate : public URLLoaderTestDelegate {
 public:
  explicit BodyLoaderTestDelegate(
      std::unique_ptr<StaticDataNavigationBodyLoader> body_loader)
      : body_loader_(std::move(body_loader)),
        body_loader_raw_(body_loader_.get()) {}

  // URLLoaderTestDelegate overrides:
  bool FillNavigationParamsResponse(WebNavigationParams* params) override {
    params->response = WebURLResponse(params->url);
    params->response.SetMimeType("text/html");
    params->response.SetHttpStatusCode(200);
    params->body_loader = std::move(body_loader_);
    return true;
  }

  void Write(std::string_view data) {
    body_loader_raw_->Write(base::span(data));
  }

  void Finish() { body_loader_raw_->Finish(); }

 private:
  std::unique_ptr<StaticDataNavigationBodyLoader> body_loader_;
  raw_ptr<StaticDataNavigationBodyLoader, DanglingUntriaged> body_loader_raw_;
};

// This struct contains the three elements of the :visited links
// triple-parititon key for storage and comparison in this test.
struct TestVisitedLink {
  GURL link_url;
  net::SchemefulSite top_level_site;
  url::Origin frame_origin;

  friend bool operator<(const TestVisitedLink& lhs,
                        const TestVisitedLink& rhs) {
    return std::tie(lhs.link_url, lhs.frame_origin, lhs.top_level_site) <
           std::tie(rhs.link_url, rhs.frame_origin, rhs.top_level_site);
  }
};

// To test (1) the abiltity to obtain and store the per-origin salt used in
// partitioning visited links and (2) the ability of VisitedLinkState to query
// for partitioned visited links using those salts, we need to override the
// Platform::Current() used in this test. Our platform will obtain and store the
// per-origin salt values locally in `salts_` and mock out calls to the
// partitioned hashtable stored in VisitedLinkReader via
// `partitioned_hashtable_`.
class VisitedLinkPlatform : public TestingPlatformSupport {
 public:
  // An override which stores our per-origin salts locally.
  void AddOrUpdateVisitedLinkSalt(const url::Origin& origin,
                                  uint64_t salt) override {
    salts_[origin] = salt;
  }

  // An override which returns the mock-fingerprint associated with the provided
  // unpartitioned link. In our mock code, we convert to an origin for ease of
  // comparison in a limited test environment, but in the production code,
  // comparison is still made via URL. If an entry is not found in the
  // mock-hashtable, 0, or the null fingerprint is returned.
  uint64_t VisitedLinkHash(std::string_view canonical_url) override {
    // Then we check whether our mock-hashtable has an entry for the provided
    // visited link.
    const url::Origin origin = url::Origin::Create(GURL(canonical_url));
    auto it = unpartitioned_hashtable_.find(origin);
    if (it != unpartitioned_hashtable_.end()) {
      return it->second;
    }
    // We do not have a corresponding entry in mock_hashtable_.
    return 0;
  }

  // An override which returns the mock-fingerprint associated with the provided
  // partitioned visited link. If an entry is not found in the mock-hashtable,
  // 0, the null fingerprint value is returned.
  uint64_t PartitionedVisitedLinkFingerprint(
      std::string_view canonical_link_url,
      const net::SchemefulSite& top_level_site,
      const WebSecurityOrigin& frame_origin) override {
    // First we mock a salt check, as VisitedLinkReader will return the null
    // fingerprint if we have not obtained a corresponding per-origin salt.
    if (!GetVisitedLinkSaltForOrigin(frame_origin).has_value()) {
      return 0;
    }

    // Then we check whether our mock-hashtable has an entry for the provided
    // visited link.
    const TestVisitedLink link = {GURL(canonical_link_url), top_level_site,
                                  url::Origin(frame_origin)};
    auto it = partitioned_hashtable_.find(link);
    if (it != partitioned_hashtable_.end()) {
      return it->second;
    }
    // We do not have a corresponding entry in mock_hashtable_.
    return 0;
  }

  // Override which returns true as long as a non-null fingerprint is provided.
  bool IsLinkVisited(uint64_t link_hash) override { return link_hash != 0; }

  // Test cases can query whether we obtained a salt for a specific origin.
  std::optional<uint64_t> GetVisitedLinkSaltForOrigin(
      const url::Origin& origin) {
    auto it = salts_.find(origin);
    if (it != salts_.end()) {
      return it->second;
    }
    // We do not have a corresponding salt for this origin.
    return std::nullopt;
  }

  void AddPartitionedVisitedLinkToMockHashtable(const KURL& link_url,
                                                const KURL& top_level_url,
                                                const KURL& frame_url) {
    uint64_t mock_fingerprint = base::RandUint64();
    // Zero represents the null fingerprint in our production code, and when we
    // actually generate hashed fingerprints, producing a 0 is not possible.
    // However, in the mocked environment, we could generate a random 0, so we
    // should re-generate the random fingerprint if that occurs.
    while (mock_fingerprint == 0) {
      mock_fingerprint = base::RandUint64();
    }
    const TestVisitedLink link = {GURL(link_url),
                                  net::SchemefulSite(GURL(top_level_url)),
                                  url::Origin::Create(GURL(frame_url))};
    partitioned_hashtable_.insert({link, mock_fingerprint});
  }

  void AddUnpartitionedVisitedLinkToMockHashtable(const KURL& url) {
    uint64_t mock_fingerprint = base::RandUint64();
    // Zero represents the null fingerprint in our production code, and when we
    // actually generate hashed fingerprints, producing a 0 is not possible.
    // However, in the mocked environment, we could generate a random 0, so we
    // should re-generate the random fingerprint if that occurs.
    while (mock_fingerprint == 0) {
      mock_fingerprint = base::RandUint64();
    }
    unpartitioned_hashtable_.insert(
        {url::Origin::Create(GURL(url)), mock_fingerprint});
  }

 private:
  std::map<url::Origin, uint64_t> salts_;
  std::map<TestVisitedLink, uint64_t> partitioned_hashtable_;
  std::map<url::Origin, uint64_t> unpartitioned_hashtable_;
};

enum TestMode {
  kUnpartitionedStorageAndLinks,
  kUnpartitionedStorageParttionedWithSelfLinks,
  kPartitionedStorageUnpartitionedLinks,
  kPartitionedStorageAndLinksWithSelfLinks
};

class DocumentLoaderTest : public testing::Test,
                           public ::testing::WithParamInterface<TestMode> {
 protected:
  void SetUp() override {
    switch (GetParam()) {
      case TestMode::kUnpartitionedStorageAndLinks:
        scoped_feature_list_.InitWithFeatures(
            {}, {net::features::kThirdPartyStoragePartitioning,
                 blink::features::kPartitionVisitedLinkDatabaseWithSelfLinks});
        break;
      case TestMode::kUnpartitionedStorageParttionedWithSelfLinks:
        scoped_feature_list_.InitWithFeatures(
            {blink::features::kPartitionVisitedLinkDatabaseWithSelfLinks},
            {net::features::kThirdPartyStoragePartitioning});
        break;
      case TestMode::kPartitionedStorageUnpartitionedLinks:
        scoped_feature_list_.InitWithFeatures(
            {net::features::kThirdPartyStoragePartitioning},
            {blink::features::kPartitionVisitedLinkDatabaseWithSelfLinks});
        break;
      case TestMode::kPartitionedStorageAndLinksWithSelfLinks:
        scoped_feature_list_.InitWithFeatures(
            {net::features::kThirdPartyStoragePartitioning,
             blink::features::kPartitionVisitedLinkDatabaseWithSelfLinks},
            {});
        break;
    }

    web_view_helper_.Initialize();
    url_test_helpers::RegisterMockedURLLoad(
        url_test_helpers::ToKURL("http://example.com/foo.html"),
        test::CoreTestDataPath("foo.html"));
    url_test_helpers::RegisterMockedURLLoad(
        url_test_helpers::ToKURL("http://user:@example.com/foo.html"),
        test::CoreTestDataPath("foo.html"));
    url_test_helpers::RegisterMockedURLLoad(
        url_test_helpers::ToKURL("http://:pass@example.com/foo.html"),
        test::CoreTestDataPath("foo.html"));
    url_test_helpers::RegisterMockedURLLoad(
        url_test_helpers::ToKURL("http://user:pass@example.com/foo.html"),
        test::CoreTestDataPath("foo.html"));
    url_test_helpers::RegisterMockedURLLoad(
        url_test_helpers::ToKURL("https://example.com/foo.html"),
        test::CoreTestDataPath("foo.html"));
    url_test_helpers::RegisterMockedURLLoad(
        url_test_helpers::ToKURL("https://example.com:8000/foo.html"),
        test::CoreTestDataPath("foo.html"));
    url_test_helpers::RegisterMockedURLLoad(
        url_test_helpers::ToKURL("http://192.168.1.1/foo.html"),
        test::CoreTestDataPath("foo.html"), WebString("text/html"),
        URLLoaderMockFactory::GetSingletonInstance(),
        network::mojom::IPAddressSpace::kLocal);
    url_test_helpers::RegisterMockedURLLoad(
        url_test_helpers::ToKURL("https://192.168.1.1/foo.html"),
        test::CoreTestDataPath("foo.html"), WebString("text/html"),
        URLLoaderMockFactory::GetSingletonInstance(),
        network::mojom::IPAddressSpace::kLocal);
    url_test_helpers::RegisterMockedURLLoad(
        url_test_helpers::ToKURL("http://somethinglocal/foo.html"),
        test::CoreTestDataPath("foo.html"), WebString("text/html"),
        URLLoaderMockFactory::GetSingletonInstance(),
        network::mojom::IPAddressSpace::kLoopback);
  }

  void TearDown() override {
    url_test_helpers::UnregisterAllURLsAndClearMemoryCache();
  }

  bool are_visited_links_partitioned() {
    return GetParam() == kUnpartitionedStorageParttionedWithSelfLinks ||
           (GetParam() == kPartitionedStorageAndLinksWithSelfLinks);
  }

  class ScopedLoaderDelegate {
   public:
    explicit ScopedLoaderDelegate(URLLoaderTestDelegate* delegate) {
      url_test_helpers::SetLoaderDelegate(delegate);
    }
    ~ScopedLoaderDelegate() { url_test_helpers::SetLoaderDelegate(nullptr); }
  };

  WebLocalFrameImpl* MainFrame() { return web_view_helper_.LocalMainFrame(); }

  ScopedTestingPlatformSupport<VisitedLinkPlatform> platform_;
  test::TaskEnvironment task_environment_;
  frame_test_helpers::WebViewHelper web_view_helper_;
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(
    DocumentLoaderTest,
    DocumentLoaderTest,
    testing::Values(TestMode::kUnpartitionedStorageAndLinks,
                    TestMode::kUnpartitionedStorageParttionedWithSelfLinks,
                    TestMode::kPartitionedStorageUnpartitionedLinks,
                    TestMode::kPartitionedStorageAndLinksWithSelfLinks));

TEST_P(DocumentLoaderTest, isCommittedButEmpty) {
  WebViewImpl* web_view_impl =
      web_view_helper_.InitializeAndLoad("about:blank");
  EXPECT_TRUE(To<LocalFrame>(web_view_impl->GetPage()->MainFrame())
                  ->Loader()
                  .GetDocumentLoader()
                  ->IsCommittedButEmpty());
}

class DocumentLoaderSimTest : public SimTest {
 protected:
  void InstallReenterHelper(WebLocalFrameImpl& frame) {
    v8::Isolate* isolate = frame.GetAgentGroupScheduler()->Isolate();
    v8::HandleScope handle_scope(isolate);
    v8::Local<v8::Context> context = frame.MainWorldScriptContext();
    v8::Context::Scope context_scope(context);
    v8::MicrotasksScope microtasks_scope(
        isolate, context->GetMicrotaskQueue(),
        v8::MicrotasksScope::kDoNotRunMicrotasks);

    v8::Local<v8::External> external_this = v8::External::New(
        isolate, this, gin::kExternalPointerTypeTagDefaultTag);

    context->Global()
        ->Set(context,
              v8::String::NewFromUtf8(isolate, "reenter").ToLocalChecked(),
              v8::Function::New(context, &DocumentLoaderSimTest::ReenterThunk,
                                external_this)
                  .ToLocalChecked())
        .ToChecked();
  }

  raw_ptr<SimRequest, DanglingUntriaged> main_resource_for_reenter_ = nullptr;
  int reenter_call_count_ = 0;

 private:
  static void ReenterThunk(const v8::FunctionCallbackInfo<v8::Value>& info) {
    v8::Local<v8::External> external_that = info.Data().As<v8::External>();
    DocumentLoaderSimTest* that = static_cast<DocumentLoaderSimTest*>(
        external_that->Value(gin::kExternalPointerTypeTagDefaultTag));
    that->Reenter();
  }

  void Reenter() {
    ++reenter_call_count_;
    LocalFrame* frame = GetDocument().GetFrame();
    DocumentLoader* loader = frame->Loader().GetDocumentLoader();

    EXPECT_TRUE(loader->IsInCommitDataForTesting());

    // Operations like print preview or a devtools debugger breakpoint
    // instantiate a `ScopedPagePauser` to prevent loading and other work from
    // making forward progress inside a nested loop.
    ScopedPagePauser pauser(frame->DomWindow()->GetIsolate());

    if (main_resource_for_reenter_) {
      main_resource_for_reenter_->Write("<div id='reentered'></div>");

      // The reentered chunk should be buffered, not processed yet.
      EXPECT_FALSE(
          frame->GetDocument()->getElementById(AtomicString("reentered")));
    }

    // If any writes to the main resource were queued above, destroying the
    // ScopedPagePauser will undefer loading–which will immediately flush any
    // pending received data to DocumentLoader while DocumentLoader is still
    // in the `CommitData()` call.
  }
};

// Standard case: each chunk arrives and is processed immediately in its own
// top-level commit call.
TEST_F(DocumentLoaderSimTest, ProcessDataBuffer_Streaming) {
  SimRequest main_resource("https://example.com", "text/html");
  LoadURL("https://example.com");

  main_resource.Write("<html><body><div id='a'></div>");
  EXPECT_TRUE(GetElementById("a"));

  main_resource.Write("<div id='b'></div>");
  EXPECT_TRUE(GetElementById("b"));

  main_resource.Write("</body></html>");
  main_resource.Finish();
}

// Test the case where multiple chunks arrive while the parser is blocked.
// They should be accumulated and then processed in a single 'drain' iteration.
TEST_F(DocumentLoaderSimTest, ProcessDataBuffer_Buffered) {
  SimRequest main_resource("https://example.com", "text/html");
  LoadURL("https://example.com");

  // BlockParser() ensures chunks are accumulated in DocumentLoader's buffer.
  GetDocument().Loader()->BlockParser();

  main_resource.Write("<html><body><div id='a'></div>");
  main_resource.Write("<div id='b'></div>");
  main_resource.Finish();

  // Chunks should be buffered, not processed yet.
  EXPECT_FALSE(GetElementById("a"));
  EXPECT_FALSE(GetElementById("b"));

  GetDocument().Loader()->ResumeParser();

  // All chunks should have been processed now.
  EXPECT_TRUE(GetElementById("a"));
  EXPECT_TRUE(GetElementById("b"));
}

// Test reentrancy into DocumentLoader during the initial `CommitData()` call.
TEST_F(DocumentLoaderSimTest, ProcessDataBuffer_ReentrancyFromInitialCommit) {
  SimRequest main_resource("https://example.com", "text/html");
  base::AutoReset<raw_ptr<SimRequest, DanglingUntriaged>> main_resource_reset(
      &main_resource_for_reenter_, &main_resource);
  LoadURL("https://example.com");

  InstallReenterHelper(MainFrame());

  main_resource.Write("<html><body><script>reenter();</script>");
  EXPECT_EQ(1, reenter_call_count_);

  main_resource.Finish();

  EXPECT_TRUE(GetElementById("reentered"));
}

// Test reentrancy into DocumentLoader from a `CommitData()` call while draining
// buffered data.
TEST_F(DocumentLoaderSimTest, ProcessDataBuffer_ReentrancyDuringIteration) {
  SimRequest main_resource("https://example.com", "text/html");
  base::AutoReset<raw_ptr<SimRequest, DanglingUntriaged>> main_resource_reset(
      &main_resource_for_reenter_, &main_resource);
  LoadURL("https://example.com");

  // `BlockParser()` ensures DocumentLoader buffers data, which is necessary to
  // trigger reentrancy in a `CommitData()` call while draining buffered data:
  // this is somewhat of an edge case, but can happen if an OOPIF local root
  // hasn't received its size yet.
  //
  // This is different from "normal" parser-blocking for scripts or stylesheets,
  // which buffer inside `HTMLDocumentParser`.
  GetDocument().Loader()->BlockParser();

  InstallReenterHelper(MainFrame());

  main_resource.Write("<html><body><script>reenter();</script>");
  // Queue a second distinct chunk; if reentrancy in `DocumentLoader` is not
  // correctly handled, this will trigger iterator invalidation DCHECKs (and
  // potentially ASan failures if the Vector's backing store is resized).
  main_resource.Write("<div id='chunk2'></div>");
  // Since `DocumentLoader` is buffering, the chunks written above should not
  // have been parsed yet.
  EXPECT_EQ(0, reenter_call_count_);

  GetDocument().Loader()->ResumeParser();
  EXPECT_EQ(1, reenter_call_count_);
  main_resource.Finish();

  EXPECT_TRUE(GetElementById("chunk2"));
  EXPECT_TRUE(GetElementById("reentered"));
}

TEST_F(DocumentLoaderSimTest, DocumentOpenUpdatesUrl) {
  SimRequest main_resource("https://example.com", "text/html");
  LoadURL("https://example.com");
  main_resource.Write("<iframe src='javascript:42;'></iframe>");

  auto* child_frame = To<WebLocalFrameImpl>(MainFrame().FirstChild());
  auto* child_document = child_frame->GetFrame()->GetDocument();
  EXPECT_TRUE(child_document->HasPendingJavaScriptUrlsForTest());

  main_resource.Write(
      "<script>"
      "window[0].document.open();"
      "window[0].document.write('hello');"
      "window[0].document.close();"
      "</script>");

  main_resource.Finish();

  // document.open() should have cancelled the pending JavaScript URLs.
  EXPECT_FALSE(child_document->HasPendingJavaScriptUrlsForTest());

  // Per https://whatwg.org/C/dynamic-markup-insertion.html#document-open-steps,
  // the URL associated with the Document should match the URL of the entry
  // Document.
  EXPECT_EQ(KURL("https://example.com"), child_document->Url());
  // Similarly, the URL of the DocumentLoader should also match.
  EXPECT_EQ(KURL("https://example.com"), child_document->Loader()->Url());
}

TEST_F(DocumentLoaderSimTest, ObjectElementStaticDataHttpUrl) {
  SimRequest main_resource("https://example.com", "text/html");
  LoadURL("https://example.com");
  main_resource.Write("<object id='target' data='about:blank'></object>");
  Compositor().BeginFrame();
  test::RunPendingTasks();

  main_resource.Complete(
      "<script>"
      "const doc = document.getElementById('target').contentDocument;"
      "doc.open();"
      "doc.close();"
      "</script>");

  auto* object_frame = To<WebLocalFrameImpl>(MainFrame().FirstChild());
  ASSERT_TRUE(object_frame);
  LocalFrame* child = object_frame->GetFrame();
  ASSERT_TRUE(IsA<HTMLObjectElement>(child->Owner()));
  ASSERT_EQ(KURL("https://example.com"), child->GetDocument()->Url());
  ASSERT_EQ(
      0, child->Loader().GetDocumentLoader()->GetResponse().HttpStatusCode());

  child->LoadJavaScriptURL(url_test_helpers::ToKURL("javascript:'<p>ok</p>'"));
  Element* body = child->GetDocument()->body();
  ASSERT_TRUE(body);
  EXPECT_EQ("ok", body->textContent());
}

// A same-origin commit from an initial empty document keeps the window, so
// the value must be set on a kept window too.
TEST_F(DocumentLoaderSimTest, CanUseDeviceBoundSessionJsApiOnReusedWindow) {
  SimRequest main_resource("https://example.com", "text/html");
  SimRequest child_resource("https://example.com/child.html", "text/html");
  LoadURL("https://example.com");
  main_resource.Complete("<iframe src='child.html'></iframe>");

  LocalFrame* child =
      To<WebLocalFrameImpl>(MainFrame().FirstChild())->GetFrame();
  ASSERT_TRUE(child->GetDocument()->IsInitialEmptyDocument());
  LocalDOMWindow* initial_window = child->DomWindow();

  const KURL url("https://example.com/child.html");
  std::unique_ptr<WebNavigationParams> params =
      WebNavigationParams::CreateWithEmptyHTMLForTesting(url);
  params->storage_key =
      BlinkStorageKey::CreateFirstParty(SecurityOrigin::Create(url));
  // A commit that keeps the window expects a policy container, which the
  // browser always sends.
  MockPolicyContainerHost mock_policy_container_host;
  params->policy_container = std::make_unique<WebPolicyContainer>(
      WebPolicyContainerPolicies(),
      mock_policy_container_host.BindNewEndpointAndPassDedicatedRemote());
  params->can_use_device_bound_session_js_api = true;
  child->Loader().CommitNavigation(std::move(params), nullptr);

  EXPECT_EQ(initial_window, child->DomWindow());
  EXPECT_TRUE(child->DomWindow()->CanUseDeviceBoundSessionJsApi());

  // The iframe's own navigation to child.html is still queued. Let it commit
  // and finish, so that `child_resource` is not pending at teardown.
  test::RunPendingTasks();
  child_resource.Complete("");
}

// When a same-origin navigation from an initial empty document reuses the
// LocalDOMWindow, any StorageAccessApiStatus from the previous document must be
// cleared if the new document does not load with storage access.
TEST_F(DocumentLoaderSimTest, StorageAccessApiStatusClearedOnReusedWindow) {
  SimRequest main_resource("https://example.com", "text/html");
  SimRequest child_resource("https://example.com/child.html", "text/html");
  LoadURL("https://example.com");
  main_resource.Complete("<iframe src='child.html'></iframe>");

  LocalFrame* child =
      To<WebLocalFrameImpl>(MainFrame().FirstChild())->GetFrame();
  ASSERT_TRUE(child->GetDocument()->IsInitialEmptyDocument());
  LocalDOMWindow* initial_window = child->DomWindow();
  initial_window->SetStorageAccessApiStatus(
      net::StorageAccessApiStatus::kAccessViaAPI);

  const KURL url("https://example.com/child.html");
  std::unique_ptr<WebNavigationParams> params =
      WebNavigationParams::CreateWithEmptyHTMLForTesting(url);
  params->storage_key =
      BlinkStorageKey::CreateFirstParty(SecurityOrigin::Create(url));
  MockPolicyContainerHost mock_policy_container_host;
  params->policy_container = std::make_unique<WebPolicyContainer>(
      WebPolicyContainerPolicies(),
      mock_policy_container_host.BindNewEndpointAndPassDedicatedRemote());
  params->load_with_storage_access = net::StorageAccessApiStatus::kNone;
  child->Loader().CommitNavigation(std::move(params), nullptr);

  EXPECT_EQ(initial_window, child->DomWindow());
  EXPECT_EQ(child->DomWindow()->GetStorageAccessApiStatus(),
            net::StorageAccessApiStatus::kNone);

  test::RunPendingTasks();
  child_resource.Complete("");
}

// Conversely, a same-origin commit from an initial empty document that reuses
// the LocalDOMWindow must apply `load_with_storage_access` to the kept window.
TEST_F(DocumentLoaderSimTest, StorageAccessApiStatusSetOnReusedWindow) {
  SimRequest main_resource("https://example.com", "text/html");
  SimRequest child_resource("https://example.com/child.html", "text/html");
  LoadURL("https://example.com");
  main_resource.Complete("<iframe src='child.html'></iframe>");

  LocalFrame* child =
      To<WebLocalFrameImpl>(MainFrame().FirstChild())->GetFrame();
  ASSERT_TRUE(child->GetDocument()->IsInitialEmptyDocument());
  LocalDOMWindow* initial_window = child->DomWindow();

  const KURL url("https://example.com/child.html");
  std::unique_ptr<WebNavigationParams> params =
      WebNavigationParams::CreateWithEmptyHTMLForTesting(url);
  params->storage_key =
      BlinkStorageKey::CreateFirstParty(SecurityOrigin::Create(url));
  MockPolicyContainerHost mock_policy_container_host;
  params->policy_container = std::make_unique<WebPolicyContainer>(
      WebPolicyContainerPolicies(),
      mock_policy_container_host.BindNewEndpointAndPassDedicatedRemote());
  params->load_with_storage_access = net::StorageAccessApiStatus::kAccessViaAPI;
  child->Loader().CommitNavigation(std::move(params), nullptr);

  EXPECT_EQ(initial_window, child->DomWindow());
  EXPECT_EQ(child->DomWindow()->GetStorageAccessApiStatus(),
            net::StorageAccessApiStatus::kAccessViaAPI);

  test::RunPendingTasks();
  child_resource.Complete("");
}

TEST_F(DocumentLoaderSimTest, FramePolicyIntegrityOnNavigationCommit) {
  SimRequest main_resource("https://example.com", "text/html");
  SimRequest iframe_resource("https://example.com/foo.html", "text/html");
  LoadURL("https://example.com");

  main_resource.Write(R"(
    <iframe id='frame1'></iframe>
    <script>
      const iframe = document.getElementById('frame1');
      iframe.src = 'https://example.com/foo.html'; // navigation triggered
      iframe.allow = "payment 'none'"; // should not take effect until the
                                       // next navigation on iframe
    </script>
  )");

  main_resource.Finish();
  iframe_resource.Finish();

  auto* child_frame = To<WebLocalFrameImpl>(MainFrame().FirstChild());
  auto* child_window = child_frame->GetFrame()->DomWindow();

  EXPECT_TRUE(child_window->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kPayment));
}

TEST_P(DocumentLoaderTest, CommitsDeferredOnSameOriginNavigation) {
  const KURL& requestor_url =
      KURL(NullUrl(), "https://www.example.com/foo.html");
  WebViewImpl* web_view_impl =
      web_view_helper_.InitializeAndLoad("https://example.com/foo.html");

  const KURL& same_origin_url =
      KURL(NullUrl(), "https://www.example.com/bar.html");
  std::unique_ptr<WebNavigationParams> params =
      WebNavigationParams::CreateWithEmptyHTMLForTesting(same_origin_url);
  params->requestor_origin = WebSecurityOrigin::Create(WebURL(requestor_url));
  LocalFrame* local_frame =
      To<LocalFrame>(web_view_impl->GetPage()->MainFrame());
  local_frame->Loader().CommitNavigation(std::move(params), nullptr);

  EXPECT_TRUE(local_frame->GetDocument()->DeferredCompositorCommitIsAllowed());
}

TEST_P(DocumentLoaderTest, CommitsDeferredOnDifferentOriginNavigation) {
  const KURL& requestor_url =
      KURL(NullUrl(), "https://www.example.com/foo.html");
  WebViewImpl* web_view_impl =
      web_view_helper_.InitializeAndLoad("https://example.com/foo.html");

  const KURL& other_origin_url =
      KURL(NullUrl(), "https://www.another.com/bar.html");
  std::unique_ptr<WebNavigationParams> params =
      WebNavigationParams::CreateWithEmptyHTMLForTesting(other_origin_url);
  params->requestor_origin = WebSecurityOrigin::Create(WebURL(requestor_url));
  LocalFrame* local_frame =
      To<LocalFrame>(web_view_impl->GetPage()->MainFrame());
  local_frame->Loader().CommitNavigation(std::move(params), nullptr);

  EXPECT_TRUE(local_frame->GetDocument()->DeferredCompositorCommitIsAllowed());
}

TEST_P(DocumentLoaderTest, CommitsDeferredOnDifferentPortNavigation) {
  const KURL& requestor_url =
      KURL(NullUrl(), "https://www.example.com:8000/foo.html");
  WebViewImpl* web_view_impl =
      web_view_helper_.InitializeAndLoad("https://example.com:8000/foo.html");

  const KURL& different_port_url =
      KURL(NullUrl(), "https://www.example.com:8080/bar.html");
  std::unique_ptr<WebNavigationParams> params =
      WebNavigationParams::CreateWithEmptyHTMLForTesting(different_port_url);
  params->requestor_origin = WebSecurityOrigin::Create(WebURL(requestor_url));
  LocalFrame* local_frame =
      To<LocalFrame>(web_view_impl->GetPage()->MainFrame());
  local_frame->Loader().CommitNavigation(std::move(params), nullptr);

  EXPECT_TRUE(local_frame->GetDocument()->DeferredCompositorCommitIsAllowed());
}

TEST_P(DocumentLoaderTest, CommitsNotDeferredOnDataURLNavigation) {
  const KURL& requestor_url =
      KURL(NullUrl(), "https://www.example.com/foo.html");
  WebViewImpl* web_view_impl =
      web_view_helper_.InitializeAndLoad("https://example.com/foo.html");

  const KURL& data_url = KURL(NullUrl(), "data:,Hello%2C%20World!");
  std::unique_ptr<WebNavigationParams> params =
      WebNavigationParams::CreateWithEmptyHTMLForTesting(data_url);
  params->requestor_origin = WebSecurityOrigin::Create(WebURL(requestor_url));
  LocalFrame* local_frame =
      To<LocalFrame>(web_view_impl->GetPage()->MainFrame());
  local_frame->Loader().CommitNavigation(std::move(params), nullptr);

  EXPECT_FALSE(local_frame->GetDocument()->DeferredCompositorCommitIsAllowed());
}

TEST_P(DocumentLoaderTest, NavigationToAboutBlank) {
  const KURL& requestor_url =
      KURL(NullUrl(), "https://subdomain.example.com/foo.html");
  WebViewImpl* web_view_impl =
      web_view_helper_.InitializeAndLoad("https://example.com/foo.html");

  const KURL& about_blank_url = KURL(NullUrl(), "about:blank");
  std::unique_ptr<WebNavigationParams> params =
      std::make_unique<WebNavigationParams>();
  params->url = about_blank_url;
  params->requestor_origin = WebSecurityOrigin::Create(WebURL(requestor_url));
  LocalFrame* local_frame =
      To<LocalFrame>(web_view_impl->GetPage()->MainFrame());
  params->storage_key = local_frame->DomWindow()->GetStorageKey();
  local_frame->Loader().CommitNavigation(std::move(params), nullptr);

  EXPECT_EQ(
      BlinkStorageKey::CreateFirstParty(SecurityOrigin::Create(requestor_url)),
      local_frame->DomWindow()->GetStorageKey());
}

TEST_P(DocumentLoaderTest, SameOriginNavigation) {
  const KURL& requestor_url =
      KURL(NullUrl(), "https://www.example.com/foo.html");
  WebViewImpl* web_view_impl =
      web_view_helper_.InitializeAndLoad("https://example.com/foo.html");

  const KURL& same_origin_url =
      KURL(NullUrl(), "https://www.example.com/bar.html");
  std::unique_ptr<WebNavigationParams> params =
      WebNavigationParams::CreateWithEmptyHTMLForTesting(same_origin_url);
  params->requestor_origin = WebSecurityOrigin::Create(WebURL(requestor_url));
  params->storage_key = BlinkStorageKey::CreateFirstParty(
      SecurityOrigin::Create(same_origin_url));
  LocalFrame* local_frame =
      To<LocalFrame>(web_view_impl->GetPage()->MainFrame());
  local_frame->Loader().CommitNavigation(std::move(params), nullptr);

  EXPECT_EQ(BlinkStorageKey::CreateFirstParty(
                SecurityOrigin::Create(same_origin_url)),
            local_frame->DomWindow()->GetStorageKey());

  EXPECT_EQ(local_frame->DomWindow()->GetStorageAccessApiStatus(),
            net::StorageAccessApiStatus::kNone);

  EXPECT_TRUE(local_frame->Loader()
                  .GetDocumentLoader()
                  ->LastNavigationHadTrustedInitiator());
}

TEST_P(DocumentLoaderTest, SameOriginNavigation_WithStorageAccess) {
  const KURL& requestor_url =
      KURL(NullUrl(), "https://www.example.com/foo.html");
  WebViewImpl* web_view_impl =
      web_view_helper_.InitializeAndLoad("https://example.com/foo.html");

  const KURL& same_origin_url =
      KURL(NullUrl(), "https://www.example.com/bar.html");
  std::unique_ptr<WebNavigationParams> params =
      WebNavigationParams::CreateWithEmptyHTMLForTesting(same_origin_url);
  params->requestor_origin = WebSecurityOrigin::Create(WebURL(requestor_url));
  params->load_with_storage_access = net::StorageAccessApiStatus::kAccessViaAPI;
  LocalFrame* local_frame =
      To<LocalFrame>(web_view_impl->GetPage()->MainFrame());
  local_frame->Loader().CommitNavigation(std::move(params), nullptr);

  EXPECT_EQ(local_frame->DomWindow()->GetStorageAccessApiStatus(),
            net::StorageAccessApiStatus::kAccessViaAPI);

  EXPECT_TRUE(local_frame->Loader()
                  .GetDocumentLoader()
                  ->LastNavigationHadTrustedInitiator());
}

TEST_P(DocumentLoaderTest,
       SameOriginNavigation_WithStorageAccess_BlockedByPermissionsPolicy) {
  const KURL requestor_url(NullUrl(), "https://www.example.com/foo.html");
  const KURL same_origin_url(NullUrl(), "https://www.example.com/bar.html");
  std::unique_ptr<WebNavigationParams> params =
      WebNavigationParams::CreateWithEmptyHTMLForTesting(same_origin_url);
  params->requestor_origin = WebSecurityOrigin::Create(WebURL(requestor_url));
  params->load_with_storage_access = net::StorageAccessApiStatus::kAccessViaAPI;
  params->response.SetHttpHeaderField(WebString::FromUtf8("Permissions-Policy"),
                                      WebString::FromUtf8("storage-access=()"));
  LocalFrame* local_frame = MainFrame()->GetFrame();
  local_frame->Loader().CommitNavigation(std::move(params), nullptr);

  EXPECT_EQ(local_frame->DomWindow()->GetStorageAccessApiStatus(),
            net::StorageAccessApiStatus::kNone);

  // Discarding the frame clones the document via
  // `CreateWebNavigationParamsToCloneDocument`, which must also preserve the
  // clamped `kNone` status.
  local_frame->Discard();
  EXPECT_EQ(local_frame->DomWindow()->GetStorageAccessApiStatus(),
            net::StorageAccessApiStatus::kNone);
}

TEST_P(DocumentLoaderTest, CanUseDeviceBoundSessionJsApiFromCommitParams) {
  WebViewImpl* web_view_impl =
      web_view_helper_.InitializeAndLoad("https://example.com/foo.html");
  LocalFrame* local_frame =
      To<LocalFrame>(web_view_impl->GetPage()->MainFrame());
  EXPECT_FALSE(local_frame->DomWindow()->CanUseDeviceBoundSessionJsApi());

  const KURL url(NullUrl(), "https://example.com/bar.html");
  std::unique_ptr<WebNavigationParams> params =
      WebNavigationParams::CreateWithEmptyHTMLForTesting(url);
  params->can_use_device_bound_session_js_api = true;
  local_frame->Loader().CommitNavigation(std::move(params), nullptr);
  EXPECT_TRUE(local_frame->DomWindow()->CanUseDeviceBoundSessionJsApi());

  // Each new document gets its own value.
  local_frame->Loader().CommitNavigation(
      WebNavigationParams::CreateWithEmptyHTMLForTesting(url), nullptr);
  EXPECT_FALSE(local_frame->DomWindow()->CanUseDeviceBoundSessionJsApi());
}

TEST_P(DocumentLoaderTest, CrossOriginNavigation) {
  const KURL& requestor_url =
      KURL(NullUrl(), "https://www.example.com/foo.html");
  WebViewImpl* web_view_impl =
      web_view_helper_.InitializeAndLoad("https://example.com/foo.html");

  const KURL& other_origin_url =
      KURL(NullUrl(), "https://www.another.com/bar.html");
  std::unique_ptr<WebNavigationParams> params =
      WebNavigationParams::CreateWithEmptyHTMLForTesting(other_origin_url);
  params->requestor_origin = WebSecurityOrigin::Create(WebURL(requestor_url));
  params->storage_key = BlinkStorageKey::CreateFirstParty(
      SecurityOrigin::Create(other_origin_url));
  LocalFrame* local_frame =
      To<LocalFrame>(web_view_impl->GetPage()->MainFrame());
  local_frame->Loader().CommitNavigation(std::move(params), nullptr);

  EXPECT_EQ(BlinkStorageKey::CreateFirstParty(
                SecurityOrigin::Create(other_origin_url)),
            local_frame->DomWindow()->GetStorageKey());

  EXPECT_FALSE(local_frame->Loader()
                   .GetDocumentLoader()
                   ->LastNavigationHadTrustedInitiator());
}

TEST_P(DocumentLoaderTest, StorageKeyFromNavigationParams) {
  const KURL& requestor_url =
      KURL(NullUrl(), "https://www.example.com/foo.html");
  WebViewImpl* web_view_impl =
      web_view_helper_.InitializeAndLoad("https://example.com/foo.html");

  const KURL& other_origin_url =
      KURL(NullUrl(), "https://www.another.com/bar.html");
  std::unique_ptr<WebNavigationParams> params =
      WebNavigationParams::CreateWithEmptyHTMLForTesting(other_origin_url);
  params->requestor_origin = WebSecurityOrigin::Create(WebURL(requestor_url));

  url::Origin origin;
  auto nonce = base::UnguessableToken::Create();
  StorageKey storage_key_to_commit = StorageKey::CreateWithNonce(origin, nonce);
  params->storage_key = storage_key_to_commit;

  LocalFrame* local_frame =
      To<LocalFrame>(web_view_impl->GetPage()->MainFrame());
  local_frame->Loader().CommitNavigation(std::move(params), nullptr);

  EXPECT_EQ(
      BlinkStorageKey::CreateWithNonce(SecurityOrigin::Create(other_origin_url),
                                       storage_key_to_commit.nonce().value()),
      local_frame->DomWindow()->GetStorageKey());
}

TEST_P(DocumentLoaderTest, StorageKeyCrossSiteFromNavigationParams) {
  const KURL& requestor_url =
      KURL(NullUrl(), "https://www.example.com/foo.html");
  WebViewImpl* web_view_impl =
      web_view_helper_.InitializeAndLoad("https://example.com/foo.html");

  const KURL& other_origin_url =
      KURL(NullUrl(), "https://www.another.com/bar.html");
  std::unique_ptr<WebNavigationParams> params =
      WebNavigationParams::CreateWithEmptyHTMLForTesting(other_origin_url);
  params->requestor_origin = WebSecurityOrigin::Create(WebURL(requestor_url));

  net::SchemefulSite top_level_site =
      net::SchemefulSite(url::Origin::Create(GURL("https://foo.com")));
  StorageKey storage_key_to_commit =
      StorageKey::Create(url::Origin::Create(GURL(other_origin_url)),
                         top_level_site, mojom::AncestorChainBit::kCrossSite);
  params->storage_key = storage_key_to_commit;

  LocalFrame* local_frame =
      To<LocalFrame>(web_view_impl->GetPage()->MainFrame());
  local_frame->Loader().CommitNavigation(std::move(params), nullptr);

  EXPECT_EQ(BlinkStorageKey::Create(SecurityOrigin::Create(other_origin_url),
                                    BlinkSchemefulSite(top_level_site),
                                    mojom::AncestorChainBit::kCrossSite),
            local_frame->DomWindow()->GetStorageKey());
}

// Tests that committing a Javascript URL keeps the storage key's nonce of the
// previous document, ensuring that
// `DocumentLoader::CreateWebNavigationParamsToCloneDocument` works correctly
// w.r.t. storage key.
TEST_P(DocumentLoaderTest, JavascriptURLKeepsStorageKeyNonce) {
  WebViewImpl* web_view_impl = web_view_helper_.Initialize();

  BlinkStorageKey storage_key = BlinkStorageKey::CreateWithNonce(
      SecurityOrigin::CreateUniqueOpaque(), base::UnguessableToken::Create());

  LocalFrame* frame = To<LocalFrame>(web_view_impl->GetPage()->MainFrame());
  frame->DomWindow()->SetStorageKey(storage_key);

  frame->LoadJavaScriptURL(
      url_test_helpers::ToKURL("javascript:'<p>hello world</p>'"));

  EXPECT_EQ(storage_key.GetNonce(),
            frame->DomWindow()->GetStorageKey().GetNonce());
}

// Tests that discarding the frame keeps the storage key's nonce of the previous
// document, ensuring that
// `DocumentLoader::CreateWebNavigationParamsToCloneDocument` works correctly
// w.r.t. storage key.
TEST_P(DocumentLoaderTest, DiscardingFrameKeepsStorageKeyNonce) {
  WebViewImpl* web_view_impl = web_view_helper_.Initialize();

  BlinkStorageKey storage_key = BlinkStorageKey::CreateWithNonce(
      SecurityOrigin::CreateUniqueOpaque(), base::UnguessableToken::Create());

  LocalFrame* frame = To<LocalFrame>(web_view_impl->GetPage()->MainFrame());
  frame->DomWindow()->SetStorageKey(storage_key);

  frame->Discard();

  EXPECT_EQ(storage_key.GetNonce(),
            frame->DomWindow()->GetStorageKey().GetNonce());
}

TEST_P(DocumentLoaderTest, PublicSecureNotCounted) {
  // Checking to make sure secure pages served in the public address space
  // aren't counted for WebFeature::kMainFrameNonSecurePrivateAddressSpace
  WebViewImpl* web_view_impl =
      web_view_helper_.InitializeAndLoad("https://example.com/foo.html");
  Document* document =
      To<LocalFrame>(web_view_impl->GetPage()->MainFrame())->GetDocument();
  EXPECT_FALSE(document->IsUseCounted(
      WebFeature::kMainFrameNonSecurePrivateAddressSpace));
}

TEST_P(DocumentLoaderTest, PublicNonSecureNotCounted) {
  // Checking to make sure non-secure pages served in the public address space
  // aren't counted for WebFeature::kMainFrameNonSecurePrivateAddressSpace
  WebViewImpl* web_view_impl =
      web_view_helper_.InitializeAndLoad("http://example.com/foo.html");
  Document* document =
      To<LocalFrame>(web_view_impl->GetPage()->MainFrame())->GetDocument();
  EXPECT_FALSE(document->IsUseCounted(
      WebFeature::kMainFrameNonSecurePrivateAddressSpace));
}

TEST_P(DocumentLoaderTest, LocalSecureNotCounted) {
  // Checking to make sure secure pages served in the local address space
  // aren't counted for WebFeature::kMainFrameNonSecurePrivateAddressSpace
  WebViewImpl* web_view_impl =
      web_view_helper_.InitializeAndLoad("https://192.168.1.1/foo.html");
  Document* document =
      To<LocalFrame>(web_view_impl->GetPage()->MainFrame())->GetDocument();
  EXPECT_FALSE(document->IsUseCounted(
      WebFeature::kMainFrameNonSecurePrivateAddressSpace));
}

TEST_P(DocumentLoaderTest, LocalNonSecureIsCounted) {
  // Checking to make sure non-secure pages served in the local address space
  // are counted for WebFeature::kMainFrameNonSecurePrivateAddressSpace
  WebViewImpl* web_view_impl =
      web_view_helper_.InitializeAndLoad("http://192.168.1.1/foo.html");
  Document* document =
      To<LocalFrame>(web_view_impl->GetPage()->MainFrame())->GetDocument();
  EXPECT_TRUE(document->IsUseCounted(
      WebFeature::kMainFrameNonSecurePrivateAddressSpace));
}

TEST_P(DocumentLoaderTest, LoopbackNonSecureIsCounted) {
  // Checking to make sure non-secure pages served in the loopback address space
  // are counted for WebFeature::kMainFrameNonSecurePrivateAddressSpace
  WebViewImpl* web_view_impl =
      web_view_helper_.InitializeAndLoad("http://somethinglocal/foo.html");
  Document* document =
      To<LocalFrame>(web_view_impl->GetPage()->MainFrame())->GetDocument();
  EXPECT_TRUE(document->IsUseCounted(
      WebFeature::kMainFrameNonSecurePrivateAddressSpace));
}

TEST_F(DocumentLoaderSimTest, LocalNonSecureChildFrameNotCounted) {
  // Checking to make sure non-secure iframes served in the local address
  // space are not counted for
  // WebFeature::kMainFrameNonSecurePrivateAddressSpace
  SimRequest main_resource("http://example.com", "text/html");
  SimRequest iframe_resource("http://192.168.1.1/foo.html", "text/html");
  LoadURL("http://example.com");

  main_resource.Write(R"(
    <iframe id='frame1'></iframe>
    <script>
      const iframe = document.getElementById('frame1');
      iframe.src = 'http://192.168.1.1/foo.html'; // navigation triggered
    </script>
  )");

  main_resource.Finish();
  iframe_resource.Finish();

  auto* child_frame = To<WebLocalFrameImpl>(MainFrame().FirstChild());
  auto* child_document = child_frame->GetFrame()->GetDocument();

  EXPECT_FALSE(child_document->IsUseCounted(
      WebFeature::kMainFrameNonSecurePrivateAddressSpace));
}

TEST_P(DocumentLoaderTest, DecodedBodyData) {
  BodyLoaderTestDelegate delegate(std::make_unique<DecodedBodyLoader>());

  ScopedLoaderDelegate loader_delegate(&delegate);
  frame_test_helpers::LoadFrameDontWait(
      MainFrame(), url_test_helpers::ToKURL("https://example.com/foo.html"));

  delegate.Write("<html>");
  delegate.Write("<body>fo");
  delegate.Write("o</body>");
  delegate.Write("</html>");
  delegate.Finish();

  frame_test_helpers::PumpPendingRequestsForFrameToLoad(MainFrame());

  // DecodedBodyLoader uppercases all data.
  EXPECT_EQ(MainFrame()->GetDocument().Body().TextContent(), "FOO");
}

TEST_P(DocumentLoaderTest, DecodedBodyDataWithBlockedParser) {
  BodyLoaderTestDelegate delegate(std::make_unique<DecodedBodyLoader>());

  ScopedLoaderDelegate loader_delegate(&delegate);
  frame_test_helpers::LoadFrameDontWait(
      MainFrame(), url_test_helpers::ToKURL("https://example.com/foo.html"));

  delegate.Write("<html>");
  // Blocking the parser tests whether we buffer decoded data correctly.
  MainFrame()->GetDocumentLoader()->BlockParser();
  delegate.Write("<body>fo");
  delegate.Write("o</body>");
  MainFrame()->GetDocumentLoader()->ResumeParser();
  delegate.Write("</html>");
  delegate.Finish();

  frame_test_helpers::PumpPendingRequestsForFrameToLoad(MainFrame());

  // DecodedBodyLoader uppercases all data.
  EXPECT_EQ(MainFrame()->GetDocument().Body().TextContent(), "FOO");
}

// Commits `html` as `main_frame`'s document, optionally marking the response
// plugin-intercepted as the browser does for responses claimed by a MIME
// handler, and returns the committed document's body.
Element* CommitHTMLForTest(WebLocalFrameImpl* main_frame,
                           std::string_view html,
                           bool intercepted_by_plugin) {
  std::unique_ptr<WebNavigationParams> params =
      WebNavigationParams::CreateWithHTMLStringForTesting(
          base::span(html),
          url_test_helpers::ToKURL("https://example.com/foo.html"));
  params->response.SetInterceptedByPlugin(intercepted_by_plugin);
  LocalFrame* local_frame = main_frame->GetFrame();
  local_frame->Loader().CommitNavigation(std::move(params), nullptr);
  frame_test_helpers::PumpPendingRequestsForFrameToLoad(main_frame);
  return local_frame->GetDocument()->body();
}

// A document whose <meta> CSP forbids all inline style and whose body
// carries an inline width. Whether the width applies discriminates the
// plugin-intercepted inline-style exemption.
constexpr char kInlineStylePageWithStrictCSP[] =
    "<html><head><meta http-equiv=\"Content-Security-Policy\" "
    "content=\"style-src 'none'\"></head>"
    "<body style=\"width:100px\"></body></html>";

// A plugin-intercepted response commits a browser-generated document whose
// inline styles must be exempt from the CSP delivered with the intercepted
// resource.
TEST_P(DocumentLoaderTest, InterceptedByPluginAllowsInlineStyleUnderCSP) {
  Element* body = CommitHTMLForTest(MainFrame(), kInlineStylePageWithStrictCSP,
                                    /*intercepted_by_plugin=*/true);
  ASSERT_TRUE(body);
  EXPECT_EQ(100, body->OffsetWidth());
}

// Control for InterceptedByPluginAllowsInlineStyleUnderCSP: without the
// plugin-intercepted bit, the same CSP must block the inline style. Guards
// the test above from passing vacuously if the <meta> CSP were not applied.
TEST_P(DocumentLoaderTest, CSPBlocksInlineStyleWithoutPluginInterception) {
  Element* body = CommitHTMLForTest(MainFrame(), kInlineStylePageWithStrictCSP,
                                    /*intercepted_by_plugin=*/false);
  ASSERT_TRUE(body);
  EXPECT_EQ(0, body->OffsetWidth());
}

// The exemption covers inline style only: a script-src policy on the same
// plugin-intercepted document must still block inline script.
TEST_P(DocumentLoaderTest, InterceptedByPluginKeepsScriptSrcEnforced) {
  // Prove inline script executes in this harness, so the block below is
  // CSP's doing rather than script being disabled.
  Element* body = CommitHTMLForTest(
      MainFrame(), "<body><script>document.title = 'ran';</script></body>",
      /*intercepted_by_plugin=*/true);
  ASSERT_TRUE(body);
  ASSERT_EQ("ran", MainFrame()->GetFrame()->GetDocument()->title());

  body = CommitHTMLForTest(
      MainFrame(),
      "<html><head><meta http-equiv=\"Content-Security-Policy\" "
      "content=\"script-src 'none'\"></head>"
      "<body><script>document.title = 'ran';</script></body></html>",
      /*intercepted_by_plugin=*/true);
  ASSERT_TRUE(body);
  EXPECT_NE("ran", MainFrame()->GetFrame()->GetDocument()->title());
}

TEST_P(DocumentLoaderTest, EmbeddedCredentialsNavigation) {
  struct TestCase {
    const char* url;
    const bool useCounted;
  } test_cases[] = {{"http://example.com/foo.html", false},
                    {"http://user:@example.com/foo.html", true},
                    {"http://:pass@example.com/foo.html", true},
                    {"http://user:pass@example.com/foo.html", true}};
  for (const auto& test_case : test_cases) {
    WebViewImpl* web_view_impl =
        web_view_helper_.InitializeAndLoad(test_case.url);
    Document* document =
        To<LocalFrame>(web_view_impl->GetPage()->MainFrame())->GetDocument();
    EXPECT_EQ(test_case.useCounted,
              document->IsUseCounted(
                  WebFeature::kTopLevelDocumentWithEmbeddedCredentials));
  }
}

TEST_P(DocumentLoaderTest, VisitedLinkSalt) {
  // Generate the constants.
  const uint64_t kSalt = base::RandUint64();
  const KURL& kUrl = KURL(NullUrl(), "https://www.example.com/foo.html");

  // Load a blank slate.
  WebViewImpl* web_view_impl =
      web_view_helper_.InitializeAndLoad("about:blank");

  // Create params for the URL we will navigate to next.
  std::unique_ptr<WebNavigationParams> params =
      WebNavigationParams::CreateWithEmptyHTMLForTesting(kUrl);
  params->visited_link_salt = kSalt;

  // Perform the navigation and provide an empty vector for visited link state.
  LocalFrame* local_frame =
      To<LocalFrame>(web_view_impl->GetPage()->MainFrame());
  local_frame->Loader().CommitNavigation(std::move(params), nullptr);

  // Check if the platform was notified of our salt.
  std::optional<uint64_t> result_salt =
      platform_->GetVisitedLinkSaltForOrigin(url::Origin::Create(GURL(kUrl)));
  ASSERT_EQ(result_salt.has_value(), are_visited_links_partitioned());
  if (result_salt.has_value()) {
    EXPECT_EQ(result_salt.value(), kSalt);
  }
}

TEST_P(DocumentLoaderTest, PartitionedVisitedLinksMainFrame) {
  // Generate the constants.
  const uint64_t kSalt = base::RandUint64();
  const KURL kUrl("https://www.example.com/foo.html");
  const KURL kCrossSiteUrl("https://www.foo.com/bar.html");

  // Mock a previous navigation to the kCrossSiteUrl via kUrl.
  platform_->AddUnpartitionedVisitedLinkToMockHashtable(kCrossSiteUrl);
  platform_->AddPartitionedVisitedLinkToMockHashtable(kCrossSiteUrl, kUrl,
                                                      kUrl);

  // Load a blank slate.
  const WebViewImpl* web_view_impl =
      web_view_helper_.InitializeAndLoad("about:blank");

  // Create params for the URL we will navigate to next.
  std::unique_ptr<WebNavigationParams> params =
      WebNavigationParams::CreateWithEmptyHTMLForTesting(kUrl);
  params->visited_link_salt = kSalt;

  // Perform the navigation and provide an empty vector for visited link state.
  const LocalFrame* local_frame =
      To<LocalFrame>(web_view_impl->GetPage()->MainFrame());
  local_frame->Loader().CommitNavigation(std::move(params), nullptr);

  // Obtain the Document we just navigated to.
  Document* document =
      To<LocalFrame>(web_view_impl->GetPage()->MainFrame())->GetDocument();
  // Prepare a mock Link Element to check if we have visited.
  Element* visited_link = document->CreateRawElement(html_names::kATag);
  visited_link->setAttribute(html_names::kHrefAttr, kCrossSiteUrl.GetString());

  // Check if our mock Link Element would be styled as visited.
  EInsideLink result =
      document->GetVisitedLinkState().DetermineLinkState(*visited_link);
  EXPECT_EQ(result, EInsideLink::kInsideVisitedLink);

  // Prepare a mock Link Element that we haven't visited.
  Element* unvisited_link = document->CreateRawElement(html_names::kATag);
  unvisited_link->setAttribute(html_names::kHrefAttr,
                               AtomicString("https://bar.com"));

  // Check if our mock Link Element would not be styled as visited.
  result = document->GetVisitedLinkState().DetermineLinkState(*unvisited_link);
  EXPECT_NE(result, EInsideLink::kInsideVisitedLink);
}

class RecordingDidOpenLocalFrameHost : public FakeLocalFrameHost {
 public:
  void DidOpenDocumentInputStream(const KURL& url) override {
    urls_.push_back(url);
  }

  const Vector<KURL>& urls() const { return urls_; }

 private:
  Vector<KURL> urls_;
};

TEST(DocumentLoaderDidOpenInputStreamTest, FiltersCommitUrl) {
  test::TaskEnvironment task_environment;
  frame_test_helpers::TestWebFrameClient web_frame_client;
  RecordingDidOpenLocalFrameHost local_frame_host;
  local_frame_host.Init(
      web_frame_client.GetRemoteNavigationAssociatedInterfaces());

  frame_test_helpers::WebViewHelper web_view_helper;
  WebViewImpl* web_view = web_view_helper.Initialize(&web_frame_client);
  DocumentLoader* loader = To<LocalFrame>(web_view->GetPage()->MainFrame())
                               ->Loader()
                               .GetDocumentLoader();

  base::HistogramTester histogram_tester;

  const KURL valid_url("https://example.com/opened.html");
  loader->DidOpenDocumentInputStream(valid_url);
  EXPECT_EQ(loader->Url(), valid_url);

  const KURL bad_about_url("about:mumble");
  loader->DidOpenDocumentInputStream(bad_about_url);
  EXPECT_EQ(loader->Url(), bad_about_url);

  local_frame_host.FlushForTesting();
  ASSERT_EQ(local_frame_host.urls().size(), 2u);
  EXPECT_EQ(local_frame_host.urls()[0], valid_url);
  EXPECT_EQ(local_frame_host.urls()[1], KURL(kBlockedURL));

  histogram_tester.ExpectUniqueSample("Navigation.Renderer.BlockedForFilterURL",
                                      RendererBlockedURLReason::kBadAboutURL,
                                      1);
}

class RecordingDidCommitDocumentReplacementLocalFrameHost
    : public FakeLocalFrameHost {
 public:
  void DidCommitDocumentReplacement() override { ++count_; }

  int count() const { return count_; }

 private:
  int count_ = 0;
};

class RecordingDidCommitDocumentReplacementWebFrameClient
    : public frame_test_helpers::TestWebFrameClient {
 public:
  void DidCommitDocumentReplacementNavigation(WebDocumentLoader*) override {
    ++count_;
  }

  int count() const { return count_; }

 private:
  int count_ = 0;
};

TEST(DocumentLoaderDidCommitDocumentReplacementTest,
     NotifiesLocalFrameHostAndClient) {
  test::TaskEnvironment task_environment;
  RecordingDidCommitDocumentReplacementWebFrameClient web_frame_client;
  RecordingDidCommitDocumentReplacementLocalFrameHost local_frame_host;
  local_frame_host.Init(
      web_frame_client.GetRemoteNavigationAssociatedInterfaces());

  frame_test_helpers::WebViewHelper web_view_helper;
  WebViewImpl* web_view = web_view_helper.Initialize(&web_frame_client);
  LocalFrame* local_frame = To<LocalFrame>(web_view->GetPage()->MainFrame());

  // Regular commit should not trigger DidCommitDocumentReplacement.
  const KURL url("https://example.com/index.html");
  auto regular_params = WebNavigationParams::CreateWithHTMLStringForTesting(
      base::span_from_cstring("<p>hello</p>"), url);
  local_frame->Loader().CommitNavigation(std::move(regular_params), nullptr);
  local_frame_host.FlushForTesting();
  EXPECT_EQ(local_frame_host.count(), 0);
  EXPECT_EQ(web_frame_client.count(), 0);

  // Document replacement commit (e.g. javascript: URL) should notify both
  // LocalFrameHost and WebLocalFrameClient.
  auto replacement_params = local_frame->Loader()
                                .GetDocumentLoader()
                                ->CreateWebNavigationParamsToCloneDocument();
  WebNavigationParams::FillStaticResponse(
      replacement_params.get(), "text/html", "UTF-8",
      base::span_from_cstring("<p>replaced</p>"));
  replacement_params->frame_load_type = WebFrameLoadType::kReplaceCurrentItem;
  local_frame->Loader().CommitNavigation(std::move(replacement_params), nullptr,
                                         CommitReason::kJavascriptUrl);
  local_frame_host.FlushForTesting();
  EXPECT_EQ(local_frame_host.count(), 1);
  EXPECT_EQ(web_frame_client.count(), 1);
}

TEST_F(DocumentLoaderSimTest, TrustworthySecureContextRootStopsAncestorWalk) {
  ScopedDataUrlSubframeSecureContextForTest data_url_secure(true);

  SimRequest top_request("http://insecure.example/top.html", "text/html");
  SimRequest mid_request("https://root.example/mid.html", "text/html");

  LoadURL("http://insecure.example/top.html");
  top_request.Complete(
      R"HTML(<iframe id="mid" src="https://root.example/mid.html"></iframe>)HTML");
  mid_request.Complete("<body></body>");
  test::RunPendingTasks();

  LocalFrame* mid_frame = To<LocalFrame>(MainFrame().GetFrame()->FirstChild());
  ASSERT_NE(mid_frame, nullptr);
  ASSERT_TRUE(
      mid_frame->DomWindow()->GetSecurityOrigin()->IsPotentiallyTrustworthy());
  mid_frame->DomWindow()->GetSecurityContext().SetIsSecureContextRoot(true);

  mid_frame->GetDocument()->body()->SetInnerHTMLWithoutTrustedTypes(
      R"HTML(<iframe id="leaf"></iframe>)HTML");
  LocalFrame* leaf_frame = To<LocalFrame>(mid_frame->FirstChild());
  ASSERT_NE(leaf_frame, nullptr);

  auto commit_leaf = [&](const KURL& url) {
    auto params = WebNavigationParams::CreateWithEmptyHTMLForTesting(url);
    MockPolicyContainerHost mock_policy_container_host;
    params->policy_container = std::make_unique<blink::WebPolicyContainer>(
        blink::WebPolicyContainerPolicies(),
        mock_policy_container_host.BindNewEndpointAndPassDedicatedRemote());
    params->initiator_state_token = InitiatorStateToken();
    leaf_frame->Loader().CommitNavigation(std::move(params),
                                          /*extra_data=*/nullptr);
    test::RunPendingTasks();
  };

  commit_leaf(KURL("https://leaf.example/leaf.html"));
  EXPECT_TRUE(leaf_frame->DomWindow()->IsSecureContext());

  commit_leaf(KURL("data:text/html,hello"));
  ASSERT_TRUE(leaf_frame->DomWindow()->GetSecurityOrigin()->IsOpaque());
  EXPECT_TRUE(
      leaf_frame->DomWindow()->GetSecurityOrigin()->IsPotentiallyTrustworthy());
  EXPECT_TRUE(leaf_frame->DomWindow()->IsSecureContext());
}

// Verifies that unfreezing a frozen page while it is paused (e.g., inside a
// ScopedPagePauser nested loop) keeps navigation body loading deferred until
// the page is unpaused. Uses a unit test because page freezing and
// ScopedPagePauser are internal Blink lifecycle states not exposed to WPT.
TEST_F(DocumentLoaderSimTest, ResumeFrozenPageWhilePausedKeepsBodyDeferred) {
  SimRequest main_resource("https://example.com", "text/html");
  LoadURL("https://example.com");

  main_resource.Write("<html><body><div id='before'></div>");
  EXPECT_TRUE(GetElementById("before"));

  LocalFrame* frame = GetDocument().GetFrame();
  Page* page = frame->GetPage();
  page->GetPageScheduler()->SetPageVisible(false);
  page->GetPageScheduler()->SetPageFrozen(true);

  {
    ScopedPagePauser pauser(frame->DomWindow()->GetIsolate());
    main_resource.Write("<div id='during'></div>");
    main_resource.Finish();

    // Unfreezing while still paused must not resume body loading.
    page->GetPageScheduler()->SetPageFrozen(false);
    EXPECT_FALSE(GetElementById("during"));
    EXPECT_FALSE(GetDocument().IsLoadCompleted());
  }

  EXPECT_TRUE(GetElementById("during"));
  EXPECT_TRUE(GetDocument().IsLoadCompleted());
}

TEST_F(DocumentLoaderSimTest, RestoreFromBackForwardCacheWhilePaused) {
  ScopedBackForwardCacheForTest enable_bfcache(true);
  SimRequest main_resource("https://example.com", "text/html");
  LoadURL("https://example.com");
  main_resource.Complete("<body></body>");

  LocalFrame* frame = GetDocument().GetFrame();
  auto* scheduler = frame->GetPage()->GetPageScheduler();
  scheduler->SetPageVisible(false);
  scheduler->SetPageBackForwardCached(true);
  scheduler->SetPageFrozen(true);
  frame->HookBackForwardCacheEviction();
  EXPECT_EQ(LoaderFreezeMode::kBufferIncoming, frame->GetLoaderFreezeMode());

  {
    ScopedPagePauser pauser(frame->DomWindow()->GetIsolate());
    frame->RemoveBackForwardCacheEviction();
    scheduler->SetPageFrozen(false);
    // WebViewImpl clears the scheduler's BFCache flag after resuming the page.
    EXPECT_EQ(LoaderFreezeMode::kStrict, frame->GetLoaderFreezeMode());
    scheduler->SetPageBackForwardCached(false);
  }
  EXPECT_EQ(LoaderFreezeMode::kNone, frame->GetLoaderFreezeMode());
}

}  // namespace
}  // namespace blink
