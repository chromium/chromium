// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "extensions/browser/mime_handler/mime_handler_stream_manager.h"

#include <memory>
#include <vector>

#include "base/command_line.h"
#include "base/memory/weak_ptr.h"
#include "base/test/bind.h"
#include "base/test/gtest_util.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/reload_type.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/url_loader_request_interceptor.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/mock_navigation_handle.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/render_frame_host_test_support.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/web_contents_observer_test_utils.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/extensions_browser_client.h"
#include "extensions/browser/mime_handler/generic_mime_handler_stream_delegate.h"
#include "extensions/browser/mime_handler/mime_handler_body_cache.h"
#include "extensions/browser/mime_handler/mime_handler_fallback_url_loader_request_interceptor.h"
#include "extensions/browser/mime_handler/mime_handler_test_helpers.h"
#include "extensions/browser/mime_handler/mock_mime_handler_stream_delegate.h"
#include "extensions/browser/mime_handler/stream_container.h"
#include "extensions/browser/mime_handler/stream_info.h"
#include "extensions/browser/test_extensions_browser_client.h"
#include "extensions/browser/unloaded_extension_reason.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_builder.h"
#include "extensions/common/extension_features.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/system/data_pipe.h"
#include "mojo/public/cpp/system/data_pipe_drainer.h"
#include "net/base/net_errors.h"
#include "net/http/http_response_headers.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/mojom/url_loader.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "services/network/test/test_url_loader_client.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/loader/transferrable_url_loader.mojom.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

namespace extensions::mime_handler {

namespace {

using ::testing::_;
using ::testing::NiceMock;
using ::testing::Return;
using ::testing::SaveArg;

constexpr char kOriginalUrl1[] = "https://original_url1";
constexpr char kOriginalUrl2[] = "https://original_url2";
constexpr char kOriginalUrl3[] = "https://original_url3";
constexpr char kAuthTokenHeaderName[] = "X-Auth-Token";
constexpr char kAuthTokenHeaderValue[] = "s3cr3t";
constexpr char kContentTypeHeaderName[] = "Content-Type";
constexpr char kContentDispositionHeaderName[] = "Content-Disposition";
constexpr char kAcceptRangesHeaderName[] = "Accept-Ranges";
constexpr char kPdfMimeType[] = "application/pdf";
constexpr char kStreamUrl1[] = "stream://url1";
constexpr char kHandlerUrl1[] = "https://handler_url1";
constexpr char kExtensionId1[] = "extension_id1";

std::unique_ptr<StreamContainer> MakeStreamContainerWithAuthTokenHeader() {
  auto transferrable_loader = blink::mojom::TransferrableURLLoader::New();
  transferrable_loader->url = GURL(kStreamUrl1);
  transferrable_loader->head = network::mojom::URLResponseHead::New();
  transferrable_loader->head->mime_type = kPdfMimeType;
  transferrable_loader->head->headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200 OK")
          .AddHeader(kContentTypeHeaderName, kPdfMimeType)
          .AddHeader(kAuthTokenHeaderName, kAuthTokenHeaderValue)
          .AddHeader(kContentDispositionHeaderName,
                     "inline; filename=\"doc.pdf\"")
          .AddHeader(kAcceptRangesHeaderName, "bytes")
          .Build();
  return std::make_unique<StreamContainer>(
      /*tab_id=*/1, /*embedded=*/false, GURL(kHandlerUrl1), kExtensionId1,
      std::move(transferrable_loader), GURL(kOriginalUrl1));
}

}  // namespace

class MimeHandlerStreamManagerTest : public content::RenderViewHostTestHarness {
 protected:
  void SetUp() override {
    content::RenderViewHostTestHarness::SetUp();
    // A previous test's BrowserContext may have been allocated at the same
    // address; without this, `DependencyManager::AssertContextWasntDestroyed()`
    // can fail when keyed services are created below.
    BrowserContextDependencyManager::GetInstance()->MarkBrowserContextLive(
        browser_context());
    // `MimeHandlerStreamManager` resolves the `ExtensionRegistry` for its
    // BrowserContext, which requires an `ExtensionsBrowserClient`.
    extensions_browser_client_ =
        std::make_unique<TestExtensionsBrowserClient>(browser_context());
    ExtensionsBrowserClient::Set(extensions_browser_client_.get());
  }

  void TearDown() override {
    // Remove the manager (a registry observer) before the registry is
    // destroyed with the rest of the keyed services.
    content::RenderViewHostTestHarness::web_contents()->RemoveUserData(
        MimeHandlerStreamManager::UserDataKey());
    BrowserContextDependencyManager::GetInstance()
        ->DestroyBrowserContextServices(browser_context());
    ExtensionsBrowserClient::Set(nullptr);
    extensions_browser_client_.reset();
    content::RenderViewHostTestHarness::TearDown();
  }

  MimeHandlerStreamManager* mime_handler_stream_manager() {
    return MimeHandlerStreamManager::FromWebContents(
        content::RenderViewHostTestHarness::web_contents());
  }

  // Simulate a navigation and commit on `host`. The last committed URL will be
  // `original_url`.
  content::RenderFrameHost* NavigateAndCommit(content::RenderFrameHost* host,
                                              const GURL& original_url) {
    content::RenderFrameHost* new_host =
        content::NavigationSimulator::NavigateAndCommitFromDocument(
            original_url, host);

    // Create `MimeHandlerStreamManager` if it doesn't exist already. If `host`
    // is the primary main frame, then the previous `MimeHandlerStreamManager`
    // may have been deleted as part of the above navigation.
    MimeHandlerStreamManager::Create(
        content::RenderViewHostTestHarness::web_contents());
    return new_host;
  }

  int64_t GetFallbackNavigationId() {
    return content::NavigationSimulator::CreateFromPending(
               web_contents()->GetController())
        ->GetNavigationHandle()
        ->GetNavigationId();
  }

  [[nodiscard]] content::RenderFrameHost*
  LoadStreamWithFinishedExtensionGetEmbedderHost(
      content::RenderFrameHost* embedder_host,
      std::unique_ptr<StreamContainer> stream) {
    content::RenderFrameHost* committed_host =
        LoadAndClaimStreamGetEmbedderHost(
            embedder_host, std::move(stream),
            std::make_unique<NiceMock<MockMimeHandlerStreamDelegate>>());
    if (!committed_host) {
      return nullptr;
    }
    mime_handler_stream_manager()
        ->GetClaimedStreamInfoForTesting(committed_host)
        ->SetDidExtensionFinishNavigation();
    return committed_host;
  }

  // Loads container 1 with a mock delegate and marks the extension frame
  // finished. With `body_complete` false the body producer stays open, so the
  // cache keeps caching until `CloseBodyProducer()`. Returns null if any setup
  // step fails.
  [[nodiscard]] content::RenderFrameHost*
  LoadStreamWithCachedBodyGetEmbedderHost(
      content::RenderFrameHost* embedder_host,
      bool body_complete,
      bool embedded) {
    mojo::ScopedDataPipeProducerHandle producer;
    mojo::ScopedDataPipeConsumerHandle consumer;
    if (mojo::CreateDataPipe(64u, producer, consumer) != MOJO_RESULT_OK ||
        producer->WriteAllData(base::as_byte_span(
            std::string("cached-body-bytes"))) != MOJO_RESULT_OK) {
      return nullptr;
    }
    if (body_complete) {
      producer.reset();
    } else {
      body_producer_ = std::move(producer);
    }
    scoped_refptr<MimeHandlerBodyCache> cache =
        MimeHandlerBodyCache::Create(std::move(consumer), nullptr);
    if (!cache || (body_complete && !base::test::RunUntil([&] {
                     return cache->is_complete();
                   }))) {
      return nullptr;
    }

    auto stream = GenerateSampleStreamContainer(1, embedded);
    stream->SetBodyCache(std::move(cache));
    return LoadStreamWithFinishedExtensionGetEmbedderHost(embedder_host,
                                                          std::move(stream));
  }

  content::RenderFrameHost* CreateChildRenderFrameHostWithName(
      content::RenderFrameHost* parent_host,
      const std::string& frame_name) {
    auto* parent_host_tester = content::RenderFrameHostTester::For(parent_host);
    parent_host_tester->InitializeRenderFrameIfNeeded();
    return parent_host_tester->AppendChild(frame_name);
  }

  content::RenderFrameHost* CreateChildRenderFrameHost(
      content::RenderFrameHost* parent_host) {
    return CreateChildRenderFrameHostWithName(parent_host, "");
  }

  content::RenderFrameHost* CreateAndNavigateChildWithName(
      content::RenderFrameHost* parent,
      const GURL& url,
      const std::string& frame_name) {
    auto* child = CreateChildRenderFrameHostWithName(parent, frame_name);
    return NavigateAndCommit(child, url);
  }

  content::RenderFrameHost* CreateAndNavigateChild(
      content::RenderFrameHost* parent,
      const GURL& url) {
    return CreateAndNavigateChildWithName(parent, url, "");
  }

  [[nodiscard]] content::RenderFrameHost* LoadStreamGetEmbedderHost(
      content::RenderFrameHost* embedder_host,
      std::unique_ptr<StreamContainer> stream) {
    return LoadAndClaimStreamGetEmbedderHost(
        embedder_host, std::move(stream),
        std::make_unique<NiceMock<MockMimeHandlerStreamDelegate>>());
  }

  [[nodiscard]] content::RenderFrameHost* LoadTopLevelStreamGetEmbedderHost() {
    return LoadStreamGetEmbedderHost(
        main_rfh(), GenerateSampleStreamContainer(/*container_number=*/1,
                                                  /*embedded=*/false));
  }

  // Loads stream `container_number` in a new embedded child of `parent`.
  // Returns the child's committed host, or null if the load failed.
  [[nodiscard]] content::RenderFrameHost* LoadChildStreamGetEmbedderHost(
      content::RenderFrameHost* parent,
      int container_number) {
    return LoadStreamGetEmbedderHost(
        CreateChildRenderFrameHost(parent),
        GenerateSampleStreamContainer(container_number, /*embedded=*/true));
  }

  // Moves `host` to another path of `host`'s current URL without a new
  // document.
  void CommitSameDocumentToOtherPath(content::RenderFrameHost* host) {
    content::NavigationSimulator::CreateRendererInitiated(
        host->GetLastCommittedURL().Resolve("/other.pdf"), host)
        ->CommitSameDocument();
  }

  std::unique_ptr<StreamContainer> MakeStreamForUrl(const GURL& document_url,
                                                    bool embedded) {
    auto transferrable_loader = blink::mojom::TransferrableURLLoader::New();
    transferrable_loader->url = GURL(kStreamUrl1);
    transferrable_loader->head = network::mojom::URLResponseHead::New();
    transferrable_loader->head->mime_type = kPdfMimeType;
    return std::make_unique<StreamContainer>(
        /*tab_id=*/1, embedded, GURL(kHandlerUrl1), kExtensionId1,
        std::move(transferrable_loader), document_url);
  }

  // Records the extension frame on the stream claimed by `embedder_host`.
  void SetExtensionFrame(content::RenderFrameHost* embedder_host,
                         content::RenderFrameHost* extension_host) {
    mime_handler_stream_manager()->SetExtensionFrameTreeNodeIdForTesting(
        embedder_host, extension_host->GetFrameTreeNodeId());
  }

  // Records both frames on the stream claimed by `embedder_host`.
  void SetExtensionAndContentFrames(
      content::RenderFrameHost* embedder_host,
      content::RenderFrameHost* extension_host,
      content::FrameTreeNodeId content_frame_tree_node_id) {
    SetExtensionFrame(embedder_host, extension_host);
    mime_handler_stream_manager()->SetContentFrameTreeNodeIdForTesting(
        embedder_host, content_frame_tree_node_id);
  }

  // Notifies registry observers that an extension with `extension_id` was
  // unloaded with `reason`.
  void TriggerOnExtensionUnloaded(const ExtensionId& extension_id,
                                  UnloadedExtensionReason reason) {
    scoped_refptr<const Extension> extension =
        ExtensionBuilder("handler").SetID(extension_id).Build();
    ExtensionRegistry::Get(browser_context())
        ->TriggerOnUnloaded(extension.get(), reason);
  }

  // Unloads the extension with `extension_id` for `reason` and returns the
  // frames in which the unload started a navigation.
  std::vector<content::FrameTreeNodeId> UnloadAndGetReloadedFrames(
      const ExtensionId& extension_id,
      UnloadedExtensionReason reason) {
    std::vector<content::FrameTreeNodeId> frames;
    content::NavigationStartObserver observer(
        web_contents(),
        base::BindLambdaForTesting([&](content::NavigationHandle* handle) {
          frames.push_back(handle->GetFrameTreeNodeId());
        }));
    TriggerOnExtensionUnloaded(extension_id, reason);
    return frames;
  }

  void CloseBodyProducer() { body_producer_.reset(); }

 private:
  std::unique_ptr<TestExtensionsBrowserClient> extensions_browser_client_;
  mojo::ScopedDataPipeProducerHandle body_producer_;
};

// Verify adding and getting a `StreamContainer`.
TEST_F(MimeHandlerStreamManagerTest, AddAndGetStreamContainer) {
  content::RenderFrameHost* embedder_host =
      NavigateAndCommit(main_rfh(), GURL(kOriginalUrl1));
  content::FrameTreeNodeId frame_tree_node_id =
      embedder_host->GetFrameTreeNodeId();

  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  manager->AddStreamContainer(
      frame_tree_node_id, "internal_id", GenerateSampleStreamContainer(1),
      std::make_unique<NiceMock<MockMimeHandlerStreamDelegate>>(),
      kFakeNavigationId);
  EXPECT_TRUE(manager->ContainsUnclaimedStreamInfo(frame_tree_node_id));
  manager->ClaimStreamInfoForTesting(embedder_host);

  base::WeakPtr<StreamContainer> result =
      manager->GetStreamContainer(embedder_host);

  ASSERT_TRUE(result);
  blink::mojom::TransferrableURLLoaderPtr transferrable_loader =
      result->TakeTransferrableURLLoader();
  EXPECT_EQ(result->tab_id(), 1);
  EXPECT_EQ(result->embedded(), true);
  EXPECT_EQ(result->handler_url(), GURL("https://handler_url1"));
  EXPECT_EQ(result->extension_id(), "extension_id1");
  EXPECT_EQ(transferrable_loader->url, GURL("stream://url1"));
  EXPECT_EQ(transferrable_loader->head->mime_type, "application/pdf");
  EXPECT_EQ(result->original_url(), GURL("https://original_url1"));
  EXPECT_TRUE(mime_handler_stream_manager());
}

TEST_F(MimeHandlerStreamManagerTest, ShouldFilterResponseHeadersForHandler) {
  for (const bool should_filter : {false, true}) {
    SCOPED_TRACE(should_filter);
    content::RenderFrameHost* embedder_host =
        NavigateAndCommit(main_rfh(), GURL(kOriginalUrl1));
    auto delegate = std::make_unique<NiceMock<MockMimeHandlerStreamDelegate>>();
    ON_CALL(*delegate, ShouldFilterResponseHeadersForHandler())
        .WillByDefault(Return(should_filter));

    MimeHandlerStreamManager* manager = mime_handler_stream_manager();
    manager->AddStreamContainer(embedder_host->GetFrameTreeNodeId(),
                                "internal_id", GenerateSampleStreamContainer(1),
                                std::move(delegate), kFakeNavigationId);
    manager->ClaimStreamInfoForTesting(embedder_host);

    EXPECT_EQ(should_filter,
              manager->ShouldFilterResponseHeadersForHandler(embedder_host));
  }
}

// A third-party handler's loader carries only explicitly allowed headers. The
// browser's stored head keeps every header.
TEST_F(MimeHandlerStreamManagerTest, ExtensionFrameGetsFilteredResponseHead) {
  content::RenderFrameHost* embedder_host =
      NavigateAndCommit(main_rfh(), GURL(kOriginalUrl1));
  content::RenderFrameHost* extension_host =
      CreateChildRenderFrameHost(embedder_host);

  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  manager->AddStreamContainer(
      embedder_host->GetFrameTreeNodeId(), "internal_id",
      MakeStreamContainerWithAuthTokenHeader(),
      std::make_unique<GenericMimeHandlerStreamDelegate>(), kFakeNavigationId);
  manager->ClaimStreamInfoForTesting(embedder_host);
  manager->SetExtensionFrameTreeNodeIdForTesting(
      embedder_host, extension_host->GetFrameTreeNodeId());

  NiceMock<content::MockNavigationHandle> navigation_handle(
      GURL("https://handler_url1"), extension_host);
  navigation_handle.set_is_renderer_initiated(false);
  blink::mojom::TransferrableURLLoaderPtr registered_loader;
  EXPECT_CALL(navigation_handle, RegisterSubresourceOverride)
      .WillOnce(
          [&registered_loader](blink::mojom::TransferrableURLLoaderPtr loader) {
            registered_loader = std::move(loader);
          });

  manager->ReadyToCommitNavigation(&navigation_handle);

  ASSERT_TRUE(registered_loader);
  ASSERT_TRUE(registered_loader->head->headers);
  EXPECT_TRUE(
      registered_loader->head->headers->HasHeader(kContentTypeHeaderName));
  EXPECT_TRUE(registered_loader->head->headers->HasHeader(
      kContentDispositionHeaderName));
  EXPECT_TRUE(
      registered_loader->head->headers->HasHeader(kAcceptRangesHeaderName));
  EXPECT_FALSE(
      registered_loader->head->headers->HasHeader(kAuthTokenHeaderName));

  base::WeakPtr<StreamContainer> stream =
      manager->GetStreamContainer(embedder_host);
  ASSERT_TRUE(stream);
  ASSERT_TRUE(stream->response_head()->headers);
  EXPECT_TRUE(
      stream->response_head()->headers->HasHeader(kAuthTokenHeaderName));
}

// The built-in viewer's content frame gets unfiltered headers, so a
// third-party handler's stream must never reach it.
TEST_F(MimeHandlerStreamManagerTest, FilteredStreamNeverReachesContentFrame) {
  content::RenderFrameHost* embedder_host =
      NavigateAndCommit(main_rfh(), GURL(kOriginalUrl1));
  content::RenderFrameHost* extension_host =
      CreateChildRenderFrameHost(embedder_host);
  content::RenderFrameHost* content_host =
      CreateChildRenderFrameHost(extension_host);

  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  manager->AddStreamContainer(
      embedder_host->GetFrameTreeNodeId(), "internal_id",
      MakeStreamContainerWithAuthTokenHeader(),
      std::make_unique<GenericMimeHandlerStreamDelegate>(), kFakeNavigationId);
  manager->ClaimStreamInfoForTesting(embedder_host);

  NiceMock<content::MockNavigationHandle> navigation_handle(GURL(kOriginalUrl1),
                                                            content_host);
  ON_CALL(navigation_handle, IsPdf).WillByDefault(Return(true));

  EXPECT_CHECK_DEATH(manager->ReadyToCommitNavigation(&navigation_handle));
}

// Verify that a failed navigation removes its unclaimed stream without
// removing a replacement stream registered by a newer navigation.
TEST_F(MimeHandlerStreamManagerTest,
       UncommittedNavigationErasesOnlyItsOwnUnclaimedStream) {
  constexpr int kKeepAliveContainerNumber = 1;
  constexpr int kOwnContainerNumber = 2;
  constexpr int kNewerContainerNumber = 3;

  content::RenderFrameHost* embedder_host =
      NavigateAndCommit(main_rfh(), GURL(kOriginalUrl1));
  content::FrameTreeNodeId frame_tree_node_id =
      embedder_host->GetFrameTreeNodeId();

  // Add a stream in another frame to prevent the manager from deleting itself
  // when empty.
  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  const content::FrameTreeNodeId child_frame_tree_node_id =
      CreateChildRenderFrameHost(embedder_host)->GetFrameTreeNodeId();
  manager->AddStreamContainer(
      child_frame_tree_node_id, "internal_id0",
      GenerateSampleStreamContainer(kKeepAliveContainerNumber),
      std::make_unique<NiceMock<MockMimeHandlerStreamDelegate>>(),
      kFakeNavigationId);

  // A failed navigation removes the stream registered for it.
  {
    auto navigation = content::NavigationSimulator::CreateRendererInitiated(
        GURL(kOriginalUrl1), embedder_host);
    navigation->Start();
    manager->AddStreamContainer(
        frame_tree_node_id, "internal_id1",
        GenerateSampleStreamContainer(kOwnContainerNumber),
        std::make_unique<NiceMock<MockMimeHandlerStreamDelegate>>(),
        navigation->GetNavigationHandle()->GetNavigationId());
    ASSERT_EQ(manager->stream_infos_.size(), 2u);
    navigation->Fail(net::ERR_ABORTED);

    ASSERT_TRUE(mime_handler_stream_manager());
    ASSERT_EQ(manager->stream_infos_.size(), 1u);
    EXPECT_FALSE(manager->ContainsUnclaimedStreamInfo(frame_tree_node_id));
    const auto keep_alive_iter = manager->stream_infos_.find(
        {child_frame_tree_node_id, content::GlobalRenderFrameHostId()});
    ASSERT_NE(keep_alive_iter, manager->stream_infos_.end());
    EXPECT_EQ(keep_alive_iter->second->navigation_id(), kFakeNavigationId);
  }

  // A failed navigation does not remove a replacement stream registered for a
  // newer navigation in the same frame.
  {
    auto navigation = content::NavigationSimulator::CreateRendererInitiated(
        GURL(kOriginalUrl1), embedder_host);
    navigation->Start();
    const int64_t navigation_id =
        navigation->GetNavigationHandle()->GetNavigationId();
    const int64_t newer_navigation_id = navigation_id + 1;
    manager->AddStreamContainer(
        frame_tree_node_id, "internal_id1",
        GenerateSampleStreamContainer(kOwnContainerNumber),
        std::make_unique<NiceMock<MockMimeHandlerStreamDelegate>>(),
        navigation_id);
    manager->AddStreamContainer(
        frame_tree_node_id, "internal_id2",
        GenerateSampleStreamContainer(kNewerContainerNumber),
        std::make_unique<NiceMock<MockMimeHandlerStreamDelegate>>(),
        newer_navigation_id);
    ASSERT_EQ(manager->stream_infos_.size(), 2u);
    navigation->Fail(net::ERR_ABORTED);

    ASSERT_TRUE(mime_handler_stream_manager());
    ASSERT_EQ(manager->stream_infos_.size(), 2u);
    const auto unclaimed_iter = manager->stream_infos_.find(
        {frame_tree_node_id, content::GlobalRenderFrameHostId()});
    ASSERT_NE(unclaimed_iter, manager->stream_infos_.end());
    EXPECT_EQ(unclaimed_iter->second->navigation_id(), newer_navigation_id);
  }

  // Failed-navigation cleanup must not touch streams in other frames.
  const auto survivor_iter = manager->stream_infos_.find(
      {child_frame_tree_node_id, content::GlobalRenderFrameHostId()});
  ASSERT_NE(survivor_iter, manager->stream_infos_.end());
  EXPECT_EQ(survivor_iter->second->navigation_id(), kFakeNavigationId);
}

// Only the navigation whose response was intercepted gets the handler as owner.
TEST_F(MimeHandlerStreamManagerTest,
       PendingCommitOriginRequiresMatchingNavigation) {
  base::test::ScopedFeatureList feature_list(
      extensions_features::kRestrictScriptInjectionInMimeHandlerHostDocument);
  content::RenderFrameHost* embedder_host =
      NavigateAndCommit(main_rfh(), GURL(kOriginalUrl1));
  auto delegate = std::make_unique<NiceMock<MockMimeHandlerStreamDelegate>>();
  ON_CALL(*delegate, ShouldReportOwnerForPendingCommit())
      .WillByDefault(Return(true));
  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  manager->AddStreamContainer(embedder_host->GetFrameTreeNodeId(),
                              "internal_id", GenerateSampleStreamContainer(1),
                              std::move(delegate), kFakeNavigationId);
  content::FrameTreeNodeId frame_tree_node_id =
      embedder_host->GetFrameTreeNodeId();
  ASSERT_TRUE(manager->ContainsUnclaimedStreamInfo(frame_tree_node_id));

  EXPECT_EQ(Extension::CreateOriginFromExtensionId(
                GenerateSampleStreamContainer(1)->extension_id()),
            manager->GetHandlerOriginForPendingCommit(frame_tree_node_id,
                                                      kFakeNavigationId));
  EXPECT_EQ(std::nullopt, manager->GetHandlerOriginForPendingCommit(
                              frame_tree_node_id, kFakeNavigationId - 1));
}

TEST_F(MimeHandlerStreamManagerTest,
       PendingCommitOriginRequiresOwnerReportingDelegate) {
  base::test::ScopedFeatureList feature_list(
      extensions_features::kRestrictScriptInjectionInMimeHandlerHostDocument);
  content::RenderFrameHost* embedder_host =
      NavigateAndCommit(main_rfh(), GURL(kOriginalUrl1));
  auto delegate = std::make_unique<NiceMock<MockMimeHandlerStreamDelegate>>();
  ON_CALL(*delegate, ShouldReportOwnerForPendingCommit())
      .WillByDefault(Return(false));
  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  manager->AddStreamContainer(embedder_host->GetFrameTreeNodeId(),
                              "internal_id", GenerateSampleStreamContainer(1),
                              std::move(delegate), kFakeNavigationId);
  content::FrameTreeNodeId frame_tree_node_id =
      embedder_host->GetFrameTreeNodeId();
  ASSERT_TRUE(manager->ContainsUnclaimedStreamInfo(frame_tree_node_id));

  EXPECT_EQ(std::nullopt, manager->GetHandlerOriginForPendingCommit(
                              frame_tree_node_id, kFakeNavigationId));
}

TEST_F(MimeHandlerStreamManagerTest,
       PendingCommitOriginNotAnsweredFromClaimedStream) {
  base::test::ScopedFeatureList feature_list(
      extensions_features::kRestrictScriptInjectionInMimeHandlerHostDocument);
  content::RenderFrameHost* embedder_host =
      NavigateAndCommit(main_rfh(), GURL(kOriginalUrl1));
  auto delegate = std::make_unique<NiceMock<MockMimeHandlerStreamDelegate>>();
  ON_CALL(*delegate, ShouldReportOwnerForPendingCommit())
      .WillByDefault(Return(true));
  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  manager->AddStreamContainer(embedder_host->GetFrameTreeNodeId(),
                              "internal_id", GenerateSampleStreamContainer(1),
                              std::move(delegate), kFakeNavigationId);
  content::FrameTreeNodeId frame_tree_node_id =
      embedder_host->GetFrameTreeNodeId();

  // Unclaimed, the interception answers for its own pending commit.
  ASSERT_TRUE(manager
                  ->GetHandlerOriginForPendingCommit(frame_tree_node_id,
                                                     kFakeNavigationId)
                  .has_value());

  // Claimed, the same node and URL get nothing.
  manager->ClaimStreamInfoForTesting(embedder_host);
  EXPECT_EQ(std::nullopt, manager->GetHandlerOriginForPendingCommit(
                              frame_tree_node_id, kFakeNavigationId));
}

TEST_F(MimeHandlerStreamManagerTest, PendingCommitOriginRequiresFeature) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      extensions_features::kRestrictScriptInjectionInMimeHandlerHostDocument);
  content::RenderFrameHost* embedder_host =
      NavigateAndCommit(main_rfh(), GURL(kOriginalUrl1));
  auto delegate = std::make_unique<NiceMock<MockMimeHandlerStreamDelegate>>();
  ON_CALL(*delegate, ShouldReportOwnerForPendingCommit())
      .WillByDefault(Return(true));
  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  manager->AddStreamContainer(embedder_host->GetFrameTreeNodeId(),
                              "internal_id", GenerateSampleStreamContainer(1),
                              std::move(delegate), kFakeNavigationId);

  EXPECT_EQ(std::nullopt,
            manager->GetHandlerOriginForPendingCommit(
                embedder_host->GetFrameTreeNodeId(), kFakeNavigationId));
}

// Verify adding a `StreamContainer` under the same frame tree node ID replaces
// the original unclaimed `StreamContainer`.
TEST_F(MimeHandlerStreamManagerTest,
       AddStreamContainerSameFrameTreeNodeIdUnclaimed) {
  content::RenderFrameHost* embedder_host =
      NavigateAndCommit(main_rfh(), GURL(kOriginalUrl2));
  content::FrameTreeNodeId frame_tree_node_id =
      embedder_host->GetFrameTreeNodeId();

  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  manager->AddStreamContainer(
      frame_tree_node_id, "internal_id1", GenerateSampleStreamContainer(1),
      std::make_unique<NiceMock<MockMimeHandlerStreamDelegate>>(),
      kFakeNavigationId);
  manager->AddStreamContainer(
      frame_tree_node_id, "internal_id2", GenerateSampleStreamContainer(2),
      std::make_unique<NiceMock<MockMimeHandlerStreamDelegate>>(),
      kFakeNavigationId);
  manager->ClaimStreamInfoForTesting(embedder_host);

  base::WeakPtr<StreamContainer> result =
      manager->GetStreamContainer(main_rfh());

  ASSERT_TRUE(result);
  blink::mojom::TransferrableURLLoaderPtr transferrable_loader =
      result->TakeTransferrableURLLoader();
  EXPECT_EQ(result->tab_id(), 2);
  EXPECT_EQ(result->embedded(), true);
  EXPECT_EQ(result->handler_url(), GURL("https://handler_url2"));
  EXPECT_EQ(result->extension_id(), "extension_id2");
  EXPECT_EQ(transferrable_loader->url, GURL("stream://url2"));
  EXPECT_EQ(transferrable_loader->head->mime_type, "application/pdf");
  EXPECT_EQ(result->original_url(), GURL("https://original_url2"));
  EXPECT_TRUE(mime_handler_stream_manager());
}

// Verify getting a `StreamContainer` with a non-matching URL returns nullptr;
TEST_F(MimeHandlerStreamManagerTest, AddAndGetStreamInvalidURL) {
  content::RenderFrameHost* embedder_host = LoadStreamGetEmbedderHost(
      main_rfh(),
      GenerateSampleStreamContainer(/*container_number=*/1, /*embedded=*/true));
  ASSERT_TRUE(embedder_host);
  CommitSameDocumentToOtherPath(embedder_host);

  EXPECT_FALSE(
      mime_handler_stream_manager()->GetStreamContainer(embedder_host));
  EXPECT_TRUE(mime_handler_stream_manager());
}

// Verify adding multiple `StreamContainer`s for different FrameTreeNodes
// at once.
TEST_F(MimeHandlerStreamManagerTest, AddMultipleStreamContainers) {
  auto* embedder_host = LoadStreamGetEmbedderHost(
      main_rfh(),
      GenerateSampleStreamContainer(/*container_number=*/1, /*embedded=*/true));
  ASSERT_TRUE(embedder_host);
  auto* child_host =
      LoadChildStreamGetEmbedderHost(embedder_host, /*container_number=*/2);
  ASSERT_TRUE(child_host);

  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  base::WeakPtr<StreamContainer> result =
      manager->GetStreamContainer(embedder_host);

  ASSERT_TRUE(result);
  blink::mojom::TransferrableURLLoaderPtr transferrable_loader =
      result->TakeTransferrableURLLoader();
  EXPECT_EQ(result->tab_id(), 1);
  EXPECT_EQ(result->embedded(), true);
  EXPECT_EQ(result->handler_url(), GURL("https://handler_url1"));
  EXPECT_EQ(result->extension_id(), "extension_id1");
  EXPECT_EQ(transferrable_loader->url, GURL("stream://url1"));
  EXPECT_EQ(transferrable_loader->head->mime_type, "application/pdf");
  EXPECT_EQ(result->original_url(), GURL("https://original_url1"));

  result = manager->GetStreamContainer(child_host);

  ASSERT_TRUE(result);
  transferrable_loader = result->TakeTransferrableURLLoader();
  EXPECT_EQ(result->tab_id(), 2);
  EXPECT_EQ(result->embedded(), true);
  EXPECT_EQ(result->handler_url(), GURL("https://handler_url2"));
  EXPECT_EQ(result->extension_id(), "extension_id2");
  EXPECT_EQ(transferrable_loader->url, GURL("stream://url2"));
  EXPECT_EQ(transferrable_loader->head->mime_type, "application/pdf");
  EXPECT_EQ(result->original_url(), GURL("https://original_url2"));
  EXPECT_TRUE(mime_handler_stream_manager());
}

// `MimeHandlerStreamManager::IsExtensionHost()` should correctly identify
// the extension hosts.
TEST_F(MimeHandlerStreamManagerTest, IsExtensionHost) {
  auto* embedder_host =
      LoadChildStreamGetEmbedderHost(main_rfh(), /*container_number=*/1);
  ASSERT_TRUE(embedder_host);

  // During a load, there's an RFH for the extension frame for the initial
  // about:blank navigation. This RFH will always be replaced by
  // `extension_host`.
  auto* about_blank_host = CreateChildRenderFrameHost(embedder_host);
  auto* extension_host = CreateChildRenderFrameHost(embedder_host);
  auto* other_host = CreateChildRenderFrameHost(embedder_host);

  // In a real navigation, `about_blank_host` and `extension_host` would be
  // different RenderFrameHosts in the same FrameTreeNode (sharing the same
  // FrameTreeNodeId). However, the test infrastructure creates them as
  // separate FrameTreeNodes. To simulate the navigation, the stream's
  // extension frame tree node ID is initialized with `about_blank_host`'s
  // FrameTreeNodeId.
  SetExtensionFrame(embedder_host, about_blank_host);
  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  ASSERT_TRUE(manager->GetStreamContainer(embedder_host));

  // `about_blank_host` should be considered an extension host, even if it isn't
  // navigating to the original URL.
  EXPECT_TRUE(manager->IsExtensionHost(about_blank_host));

  // Now, set the extension frame tree node ID to the actual extension frame
  // tree node ID, which will be the same ID as `about_blank_host` in real
  // situations.
  manager->SetExtensionFrameTreeNodeIdForTesting(
      embedder_host, extension_host->GetFrameTreeNodeId());

  EXPECT_TRUE(manager->IsExtensionHost(extension_host));

  // Unrelated hosts shouldn't be considered extension hosts.
  EXPECT_FALSE(manager->IsExtensionHost(other_host));
}

// `MimeHandlerStreamManager::IsExtensionFrameTreeNodeIdForUrl()` additionally
// requires the destination URL to belong to the registered handler extension,
// so a same-FTN navigation to a different extension -- which
// `IsExtensionFrameTreeNodeId()` alone accepts because it keys only on
// `FrameTreeNodeId` -- is rejected.
TEST_F(MimeHandlerStreamManagerTest, IsExtensionFrameTreeNodeIdForUrl) {
  auto* embedder_host =
      LoadChildStreamGetEmbedderHost(main_rfh(), /*container_number=*/1);
  ASSERT_TRUE(embedder_host);

  auto* extension_host = CreateChildRenderFrameHost(embedder_host);

  SetExtensionFrame(embedder_host, extension_host);
  MimeHandlerStreamManager* manager = mime_handler_stream_manager();

  base::WeakPtr<StreamContainer> stream =
      manager->GetStreamContainer(embedder_host);
  ASSERT_TRUE(stream);
  const ExtensionId& handler_id = stream->extension_id();
  const content::FrameTreeNodeId extension_ftn_id =
      extension_host->GetFrameTreeNodeId();

  // The structural check alone accepts the extension host.
  ASSERT_TRUE(
      manager->IsExtensionFrameTreeNodeId(embedder_host, extension_ftn_id));

  // A URL owned by the registered handler extension is accepted.
  EXPECT_TRUE(manager->IsExtensionFrameTreeNodeIdForUrl(
      embedder_host, extension_ftn_id,
      Extension::GetBaseURLFromExtensionId(handler_id)));

  // A same-FTN navigation to a different extension is rejected.
  EXPECT_FALSE(manager->IsExtensionFrameTreeNodeIdForUrl(
      embedder_host, extension_ftn_id,
      Extension::GetBaseURLFromExtensionId(handler_id + "other")));

  // A non-extension destination is rejected.
  EXPECT_FALSE(manager->IsExtensionFrameTreeNodeIdForUrl(
      embedder_host, extension_ftn_id,
      GURL("https://" + handler_id + "/index.html")));
}

// Only the extension host directly under the embedder is a secure-context
// root; a same-origin child nested inside it is not.
TEST_F(MimeHandlerStreamManagerTest, SameOriginChildOfExtensionHostIsNotRoot) {
  auto* embedder_host =
      LoadChildStreamGetEmbedderHost(main_rfh(), /*container_number=*/1);
  ASSERT_TRUE(embedder_host);

  auto* extension_host = CreateChildRenderFrameHost(embedder_host);
  // A same-origin child frame nested inside the extension host (grandchild of
  // the embedder), e.g. an about:blank or another same-extension URL frame.
  auto* same_origin_child = CreateChildRenderFrameHost(extension_host);

  SetExtensionFrame(embedder_host, extension_host);
  MimeHandlerStreamManager* manager = mime_handler_stream_manager();

  base::WeakPtr<StreamContainer> stream =
      manager->GetStreamContainer(embedder_host);
  ASSERT_TRUE(stream);
  const GURL extension_url =
      Extension::GetBaseURLFromExtensionId(stream->extension_id());

  // Precondition: confirm the child is genuinely nested, so the false results
  // below come from the embedder keying, not a null parent.
  ASSERT_EQ(extension_host, same_origin_child->GetParent());

  // The parent (the extension host under the embedder) is a root.
  EXPECT_TRUE(manager->IsExtensionFrameTreeNodeIdForUrl(
      embedder_host, extension_host->GetFrameTreeNodeId(), extension_url));

  // The same-origin child is not -- its parent (the extension host) is not an
  // embedder key.
  EXPECT_FALSE(manager->IsExtensionHost(same_origin_child));
  EXPECT_FALSE(manager->IsExtensionFrameTreeNodeIdForUrl(
      extension_host, same_origin_child->GetFrameTreeNodeId(), extension_url));
}

// `MimeHandlerStreamManager::IsContentHost()` should correctly identify the
// content hosts.
TEST_F(MimeHandlerStreamManagerTest, IsContentHost) {
  auto* embedder_host =
      LoadChildStreamGetEmbedderHost(main_rfh(), /*container_number=*/1);
  ASSERT_TRUE(embedder_host);
  auto* extension_host = CreateChildRenderFrameHost(embedder_host);

  // During a load, there's an RFH for the content frame for the initial
  // stream URL navigation. This RFH will always be replaced by
  // `content_host`.
  auto* stream_url_host = CreateChildRenderFrameHost(extension_host);
  auto* content_host =
      CreateAndNavigateChild(extension_host, GURL(kOriginalUrl1));
  auto* other_host = CreateChildRenderFrameHost(extension_host);

  // In a real navigation, `stream_url_host` and `content_host` would be
  // different RenderFrameHosts in the same FrameTreeNode (sharing the same
  // FrameTreeNodeId). However, the test infrastructure creates them as
  // separate FrameTreeNodes. To simulate the navigation, the stream's content
  // frame tree node ID is set to `stream_url_host`'s FrameTreeNodeId.
  SetExtensionAndContentFrames(embedder_host, extension_host,
                               stream_url_host->GetFrameTreeNodeId());
  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  ASSERT_TRUE(manager->GetStreamContainer(embedder_host));

  // `stream_url_host` should be considered a content host, even if it isn't
  // navigating to the original URL.
  EXPECT_TRUE(manager->IsContentHost(stream_url_host));

  // Now, set the content frame tree node ID to the actual content frame tree
  // node ID, which will be the same as `stream_url_host` in real situations.
  manager->SetContentFrameTreeNodeIdForTesting(
      embedder_host, content_host->GetFrameTreeNodeId());

  EXPECT_TRUE(manager->IsContentHost(content_host));

  // Unrelated hosts shouldn't be considered content hosts.
  EXPECT_FALSE(manager->IsContentHost(other_host));
}

// If multiple `StreamContainer`s exist, then deleting one stream shouldn't
// delete the other stream.
TEST_F(MimeHandlerStreamManagerTest, DeleteWithMultipleStreamContainers) {
  content::RenderFrameHost* embedder_host = LoadStreamGetEmbedderHost(
      main_rfh(),
      GenerateSampleStreamContainer(/*container_number=*/1, /*embedded=*/true));
  ASSERT_TRUE(embedder_host);
  auto* child_host =
      LoadChildStreamGetEmbedderHost(embedder_host, /*container_number=*/2);
  ASSERT_TRUE(child_host);

  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  ASSERT_TRUE(manager->GetStreamContainer(embedder_host));
  ASSERT_TRUE(manager->GetStreamContainer(child_host));

  // `MimeHandlerStreamManager::RenderFrameDeleted()` should cause the stream
  // associated with `child_host` to be deleted.
  manager->RenderFrameDeleted(child_host);

  EXPECT_TRUE(manager->GetStreamContainer(embedder_host));
  EXPECT_FALSE(manager->GetStreamContainer(child_host));
  EXPECT_TRUE(mime_handler_stream_manager());
}

// Verify that unclaimed stream infos can be deleted.
TEST_F(MimeHandlerStreamManagerTest, DeleteUnclaimedStreamInfo) {
  content::RenderFrameHost* unclaimed_embedder_host =
      NavigateAndCommit(main_rfh(), GURL(kOriginalUrl1));
  content::FrameTreeNodeId frame_tree_node_id =
      unclaimed_embedder_host->GetFrameTreeNodeId();

  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  manager->AddStreamContainer(
      frame_tree_node_id, "internal_id", GenerateSampleStreamContainer(1),
      std::make_unique<NiceMock<MockMimeHandlerStreamDelegate>>(),
      kFakeNavigationId);
  EXPECT_FALSE(manager->GetStreamContainer(unclaimed_embedder_host));

  manager->DeleteUnclaimedStreamInfo(frame_tree_node_id);

  // There are no remaining streams, so `MimeHandlerStreamManager` should delete
  // itself.
  EXPECT_FALSE(mime_handler_stream_manager());
}

// If the embedder render frame is deleted, the stream should be deleted.
TEST_F(MimeHandlerStreamManagerTest, RenderFrameDeletedWithClaimedStream) {
  auto* actual_host =
      LoadChildStreamGetEmbedderHost(main_rfh(), /*container_number=*/1);
  ASSERT_TRUE(actual_host);

  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  ASSERT_TRUE(manager->GetStreamContainer(actual_host));

  // Unrelated hosts should be ignored.
  manager->RenderFrameDeleted(main_rfh());
  ASSERT_EQ(manager, mime_handler_stream_manager());

  // `MimeHandlerStreamManager::RenderFrameDeleted()` should cause the stream
  // associated with `actual_host` to be deleted.
  manager->RenderFrameDeleted(actual_host);

  // There are no remaining streams, so `MimeHandlerStreamManager` should delete
  // itself.
  EXPECT_FALSE(mime_handler_stream_manager());
}

TEST_F(MimeHandlerStreamManagerTest, RenderFrameDeletedWithUnclaimedStream) {
  auto* actual_host = CreateAndNavigateChild(main_rfh(), GURL(kOriginalUrl1));

  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  manager->AddStreamContainer(
      actual_host->GetFrameTreeNodeId(), "internal_id",
      GenerateSampleStreamContainer(1),
      std::make_unique<NiceMock<MockMimeHandlerStreamDelegate>>(),
      kFakeNavigationId);

  // The stream hasn't been claimed, so the stream container can't be retrieved.
  ASSERT_FALSE(manager->GetStreamContainer(actual_host));

  // Unrelated hosts should be ignored.
  manager->RenderFrameDeleted(main_rfh());
  ASSERT_EQ(manager, mime_handler_stream_manager());

  // `MimeHandlerStreamManager::RenderFrameDeleted()` should cause the stream
  // associated with `actual_host` to be deleted.
  manager->RenderFrameDeleted(actual_host);

  // There are no remaining streams, so `MimeHandlerStreamManager` should delete
  // itself.
  EXPECT_FALSE(mime_handler_stream_manager());
}

// If the `content::RenderFrameHost` for the stream changes, then the stream
// should be deleted.
TEST_F(MimeHandlerStreamManagerTest, EmbedderRenderFrameHostChanged) {
  content::RenderFrameHost* old_host = LoadStreamGetEmbedderHost(
      main_rfh(),
      GenerateSampleStreamContainer(/*container_number=*/1, /*embedded=*/true));
  ASSERT_TRUE(old_host);
  auto* new_host = CreateChildRenderFrameHost(old_host);

  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  ASSERT_TRUE(manager->GetStreamContainer(old_host));

  // If the first parameter to RenderFrameHostChanged() is null, then it means a
  // subframe is being created and should be ignored.
  manager->RenderFrameHostChanged(nullptr, old_host);
  EXPECT_TRUE(manager->GetStreamContainer(old_host));

  // Unrelated hosts should be ignored.
  manager->RenderFrameHostChanged(new_host, new_host);
  EXPECT_TRUE(manager->GetStreamContainer(old_host));

  // There are no remaining streams, so `MimeHandlerStreamManager` should delete
  // itself.
  manager->RenderFrameHostChanged(old_host, new_host);
  EXPECT_FALSE(mime_handler_stream_manager());
}

// If the extension host changes to a different host, the stream should be
// deleted.
TEST_F(MimeHandlerStreamManagerTest, ExtensionRenderFrameHostChanged) {
  auto* embedder_host =
      LoadChildStreamGetEmbedderHost(main_rfh(), /*container_number=*/1);
  ASSERT_TRUE(embedder_host);

  // During a load, there's an RFH for the extension frame for the initial
  // about:blank navigation. This RFH will always be replaced by
  // `extension_host` and shouldn't trigger stream deletion. Both hosts
  // represent the same frame tree node in real scenarios.
  auto* about_blank_host =
      CreateAndNavigateChild(embedder_host, GURL("about:blank"));
  auto* extension_host = CreateChildRenderFrameHost(embedder_host);
  auto* new_host = CreateChildRenderFrameHost(embedder_host);

  // In a real navigation, `about_blank_host` and `extension_host` would be
  // different RenderFrameHosts in the same FrameTreeNode (sharing the same
  // FrameTreeNodeId). However, the test infrastructure creates them as
  // separate FrameTreeNodes. To simulate the navigation, the stream's
  // extension frame tree node ID is initialized with `about_blank_host`'s
  // FrameTreeNodeId.
  SetExtensionFrame(embedder_host, about_blank_host);
  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  ASSERT_TRUE(manager->GetStreamContainer(embedder_host));

  // Changing `about_blank_host` to `extension_host` shouldn't delete the
  // stream.
  manager->RenderFrameHostChanged(about_blank_host, extension_host);

  ASSERT_TRUE(mime_handler_stream_manager());
  EXPECT_TRUE(manager->GetStreamContainer(embedder_host));

  // Now, set the extension frame tree node ID to the actual extension frame
  // tree node ID, which will be the same ID as `about_blank_host` in real
  // situations.
  manager->SetExtensionFrameTreeNodeIdForTesting(
      embedder_host, extension_host->GetFrameTreeNodeId());

  // Changing the extension host should delete the stream.
  manager->RenderFrameHostChanged(extension_host, new_host);

  // There are no remaining streams, so `MimeHandlerStreamManager` should delete
  // itself.
  EXPECT_FALSE(mime_handler_stream_manager());
}

// If the content host changes to a different host, the stream should be
// deleted.
TEST_F(MimeHandlerStreamManagerTest, ContentRenderFrameHostChanged) {
  auto* embedder_host =
      LoadChildStreamGetEmbedderHost(main_rfh(), /*container_number=*/1);
  ASSERT_TRUE(embedder_host);
  auto* extension_host = CreateChildRenderFrameHost(embedder_host);

  // During a load, there's an RFH for the content frame for the initial
  // stream URL navigation. This RFH will always be replaced by
  // `content_host` and shouldn't trigger stream deletion.
  auto* stream_url_host = CreateChildRenderFrameHost(extension_host);
  auto* content_host =
      CreateAndNavigateChild(extension_host, GURL(kOriginalUrl1));
  auto* new_host = CreateChildRenderFrameHost(extension_host);

  // In a real navigation, `stream_url_host` and `content_host` would be
  // different RenderFrameHosts in the same FrameTreeNode (sharing the same
  // FrameTreeNodeId). However, the test infrastructure creates them as
  // separate FrameTreeNodes. To simulate the navigation, the stream's content
  // frame tree node ID is set to `stream_url_host`'s FrameTreeNodeId.
  SetExtensionAndContentFrames(embedder_host, extension_host,
                               stream_url_host->GetFrameTreeNodeId());
  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  ASSERT_TRUE(manager->GetStreamContainer(embedder_host));

  // Changing `stream_url_host` to `content_host` shouldn't delete the stream.
  manager->RenderFrameHostChanged(stream_url_host, content_host);

  ASSERT_TRUE(mime_handler_stream_manager());
  EXPECT_TRUE(manager->GetStreamContainer(embedder_host));

  // Now, set the content frame tree node ID to the actual content frame tree
  // node ID, which will be the same as `stream_url_host` in real situations.
  manager->SetContentFrameTreeNodeIdForTesting(
      embedder_host, content_host->GetFrameTreeNodeId());

  // Changing the content host should delete the stream.
  manager->RenderFrameHostChanged(content_host, new_host);

  // There are no remaining streams, so `MimeHandlerStreamManager` should delete
  // itself.
  EXPECT_FALSE(mime_handler_stream_manager());
}

TEST_F(MimeHandlerStreamManagerTest,
       ContentRenderFrameHostChangedAllowsFragment) {
  const GURL pdf_url_with_fragment = GURL(kOriginalUrl1).Resolve("#fragment");

  auto* embedder_host =
      LoadChildStreamGetEmbedderHost(main_rfh(), /*container_number=*/1);
  ASSERT_TRUE(embedder_host);
  auto* extension_host = CreateChildRenderFrameHost(embedder_host);
  auto* content_host =
      CreateAndNavigateChild(extension_host, pdf_url_with_fragment);
  auto* new_host = CreateChildRenderFrameHost(extension_host);

  SetExtensionAndContentFrames(embedder_host, extension_host,
                               content_host->GetFrameTreeNodeId());
  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  ASSERT_TRUE(manager->GetStreamContainer(embedder_host));

  // Changing the content host should delete the stream.
  manager->RenderFrameHostChanged(content_host, new_host);

  // There are no remaining streams, so `MimeHandlerStreamManager` should delete
  // itself.
  EXPECT_FALSE(mime_handler_stream_manager());
}

TEST_F(MimeHandlerStreamManagerTest,
       ContentHostChangedCallsValidateContentFrameHost) {
  auto* embedder_host = NavigateAndCommit(main_rfh(), GURL(kOriginalUrl1));
  auto* extension_host = CreateChildRenderFrameHost(embedder_host);
  auto* content_host = CreateChildRenderFrameHost(extension_host);
  auto* new_host = CreateChildRenderFrameHost(extension_host);

  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  auto delegate = std::make_unique<NiceMock<MockMimeHandlerStreamDelegate>>();
  auto* delegate_ptr = delegate.get();
  manager->AddStreamContainer(embedder_host->GetFrameTreeNodeId(),
                              "internal_id", GenerateSampleStreamContainer(1),
                              std::move(delegate), kFakeNavigationId);
  manager->ClaimStreamInfoForTesting(embedder_host);
  manager->SetExtensionFrameTreeNodeIdForTesting(
      embedder_host, extension_host->GetFrameTreeNodeId());
  manager->SetContentFrameTreeNodeIdForTesting(
      embedder_host, content_host->GetFrameTreeNodeId());

  auto* stream_info = manager->GetClaimedStreamInfoForTesting(embedder_host);
  ASSERT_TRUE(stream_info);

  EXPECT_CALL(*delegate_ptr,
              ValidateContentFrameHost(content_host, stream_info));

  // Trigger content host change. The content host has an empty last committed
  // URL, so the stream should NOT be deleted (initial RFH changes are ignored).
  manager->RenderFrameHostChanged(content_host, new_host);

  ASSERT_TRUE(mime_handler_stream_manager());
  EXPECT_TRUE(manager->GetStreamContainer(embedder_host));
}

// If the `content::RenderFrameHost` for the stream is deleted, then the stream
// should be deleted.
TEST_F(MimeHandlerStreamManagerTest, EmbedderFrameDeleted) {
  content::RenderFrameHost* embedder_host = LoadStreamGetEmbedderHost(
      main_rfh(),
      GenerateSampleStreamContainer(/*container_number=*/1, /*embedded=*/true));
  ASSERT_TRUE(embedder_host);
  content::FrameTreeNodeId frame_tree_node_id =
      embedder_host->GetFrameTreeNodeId();

  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  ASSERT_TRUE(manager->GetStreamContainer(embedder_host));

  // There are no remaining streams, so `MimeHandlerStreamManager` should delete
  // itself.
  manager->FrameDeleted(frame_tree_node_id);
  EXPECT_FALSE(mime_handler_stream_manager());
}

// If the extension frame is deleted, the stream should be deleted.
TEST_F(MimeHandlerStreamManagerTest, ExtensionFrameDeleted) {
  auto* embedder_host =
      LoadChildStreamGetEmbedderHost(main_rfh(), /*container_number=*/1);
  ASSERT_TRUE(embedder_host);
  auto* extension_host = CreateChildRenderFrameHost(embedder_host);
  content::FrameTreeNodeId frame_tree_node_id =
      extension_host->GetFrameTreeNodeId();

  SetExtensionFrame(embedder_host, extension_host);
  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  ASSERT_TRUE(manager->GetStreamContainer(embedder_host));

  // Deleting the extension host should cause the stream to be deleted.
  manager->FrameDeleted(frame_tree_node_id);

  // There are no remaining streams, so `MimeHandlerStreamManager` should delete
  // itself.
  EXPECT_FALSE(mime_handler_stream_manager());
}

// If the content frame is deleted, the stream should be deleted.
TEST_F(MimeHandlerStreamManagerTest, ContentFrameDeleted) {
  auto* embedder_host =
      LoadChildStreamGetEmbedderHost(main_rfh(), /*container_number=*/1);
  ASSERT_TRUE(embedder_host);
  auto* extension_host = CreateChildRenderFrameHost(embedder_host);

  auto* content_host = CreateChildRenderFrameHost(extension_host);
  content::FrameTreeNodeId frame_tree_node_id =
      content_host->GetFrameTreeNodeId();

  SetExtensionAndContentFrames(embedder_host, extension_host,
                               content_host->GetFrameTreeNodeId());
  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  ASSERT_TRUE(manager->GetStreamContainer(embedder_host));

  // Deleting the content host should cause the stream to be deleted.
  manager->FrameDeleted(frame_tree_node_id);

  // There are no remaining streams, so `MimeHandlerStreamManager` should delete
  // itself.
  EXPECT_FALSE(mime_handler_stream_manager());
}

// The initial load should claim the stream.
TEST_F(MimeHandlerStreamManagerTest,
       ReadyToCommitNavigationCallsOnStreamClaimed) {
  auto* embedder_host = NavigateAndCommit(main_rfh(), GURL(kOriginalUrl1));
  MimeHandlerStreamManager* manager = mime_handler_stream_manager();

  auto delegate = std::make_unique<NiceMock<MockMimeHandlerStreamDelegate>>();
  auto* delegate_ptr = delegate.get();
  extensions::StreamInfo* captured_stream_info = nullptr;
  EXPECT_CALL(*delegate_ptr, OnStreamClaimed(embedder_host, _))
      .WillOnce(SaveArg<1>(&captured_stream_info));

  NiceMock<content::MockNavigationHandle> navigation_handle;
  navigation_handle.set_render_frame_host(embedder_host);
  manager->AddStreamContainer(embedder_host->GetFrameTreeNodeId(),
                              "internal_id", GenerateSampleStreamContainer(1),
                              std::move(delegate),
                              navigation_handle.GetNavigationId());
  manager->ReadyToCommitNavigation(&navigation_handle);

  auto* stream_info = manager->GetClaimedStreamInfoForTesting(embedder_host);
  ASSERT_TRUE(stream_info);
  EXPECT_EQ(stream_info, captured_stream_info);
  EXPECT_EQ(stream_info->navigation_id(), navigation_handle.GetNavigationId());
}

TEST_F(MimeHandlerStreamManagerTest,
       OnStreamClaimedNotCalledForUnrelatedNavigation) {
  auto* embedder_host = NavigateAndCommit(main_rfh(), GURL(kOriginalUrl1));
  auto* unrelated_host =
      CreateAndNavigateChild(embedder_host, GURL("https://unrelated"));

  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  auto delegate = std::make_unique<NiceMock<MockMimeHandlerStreamDelegate>>();
  auto* delegate_ptr = delegate.get();
  EXPECT_CALL(*delegate_ptr, OnStreamClaimed(_, _)).Times(0);

  NiceMock<content::MockNavigationHandle> navigation_handle;
  navigation_handle.set_render_frame_host(unrelated_host);
  manager->AddStreamContainer(embedder_host->GetFrameTreeNodeId(),
                              "internal_id", GenerateSampleStreamContainer(1),
                              std::move(delegate),
                              navigation_handle.GetNavigationId());
  manager->ReadyToCommitNavigation(&navigation_handle);

  EXPECT_TRUE(manager->ContainsUnclaimedStreamInfo(
      embedder_host->GetFrameTreeNodeId()));
  EXPECT_FALSE(manager->GetClaimedStreamInfoForTesting(embedder_host));
}

// Verify that a navigation cannot claim a stream registered for another
// navigation in the same frame.
TEST_F(MimeHandlerStreamManagerTest,
       ReadyToCommitNavigationDoesNotClaimDifferentNavigationsStream) {
  content::RenderFrameHost* embedder_host =
      NavigateAndCommit(main_rfh(), GURL(kOriginalUrl1));
  content::FrameTreeNodeId frame_tree_node_id =
      embedder_host->GetFrameTreeNodeId();

  auto navigation = content::NavigationSimulator::CreateRendererInitiated(
      GURL(kOriginalUrl1), embedder_host);
  navigation->Start();

  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  auto delegate = std::make_unique<NiceMock<MockMimeHandlerStreamDelegate>>();
  EXPECT_CALL(*delegate, OnStreamClaimed(_, _)).Times(0);

  const int64_t navigation_id =
      navigation->GetNavigationHandle()->GetNavigationId();
  const int64_t other_navigation_id = navigation_id + 1;
  manager->AddStreamContainer(frame_tree_node_id, "internal_id",
                              GenerateSampleStreamContainer(1),
                              std::move(delegate), other_navigation_id);

  navigation->ReadyToCommit();

  EXPECT_FALSE(manager->GetClaimedStreamInfoForTesting(
      navigation->GetNavigationHandle()->GetRenderFrameHost()));

  // The stream remains unclaimed.
  ASSERT_EQ(manager->stream_infos_.size(), 1u);
  const auto unclaimed_iter = manager->stream_infos_.find(
      {frame_tree_node_id, content::GlobalRenderFrameHostId()});
  ASSERT_NE(unclaimed_iter, manager->stream_infos_.end());
  EXPECT_EQ(unclaimed_iter->second->navigation_id(), other_navigation_id);
}

TEST_F(MimeHandlerStreamManagerTest, ReadyToCommitNavigationClaimAndReplace) {
  content::RenderFrameHost* embedder_host =
      NavigateAndCommit(main_rfh(), GURL(kOriginalUrl1));
  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  NiceMock<content::MockNavigationHandle> navigation_handle1;
  navigation_handle1.set_render_frame_host(embedder_host);

  manager->AddStreamContainer(
      embedder_host->GetFrameTreeNodeId(), "internal_id",
      GenerateSampleStreamContainer(1),
      std::make_unique<NiceMock<MockMimeHandlerStreamDelegate>>(),
      navigation_handle1.GetNavigationId());
  EXPECT_FALSE(manager->GetStreamContainer(embedder_host));

  // The initial load should cause the embedder host to claim the stream.
  manager->ReadyToCommitNavigation(&navigation_handle1);
  base::WeakPtr<StreamContainer> original_stream =
      manager->GetStreamContainer(embedder_host);
  EXPECT_TRUE(original_stream);
  EXPECT_TRUE(mime_handler_stream_manager());

  NiceMock<content::MockNavigationHandle> navigation_handle2;
  navigation_handle2.set_render_frame_host(embedder_host);

  // Committing a navigation again shouldn't try to claim a stream again if
  // there isn't a new stream. The stream should remain the same. This can occur
  // if a page contains an embed to a handled URL, and the embed later navigates
  // to another URL.
  manager->ReadyToCommitNavigation(&navigation_handle2);
  base::WeakPtr<StreamContainer> same_stream =
      manager->GetStreamContainer(embedder_host);
  ASSERT_TRUE(original_stream);
  ASSERT_TRUE(same_stream);
  EXPECT_EQ(original_stream.get(), same_stream.get());
  EXPECT_TRUE(mime_handler_stream_manager());

  NiceMock<content::MockNavigationHandle> navigation_handle3;
  navigation_handle3.set_render_frame_host(embedder_host);

  // Re-add a duplicate stream.
  manager->AddStreamContainer(
      embedder_host->GetFrameTreeNodeId(), "internal_id",
      GenerateSampleStreamContainer(1),
      std::make_unique<NiceMock<MockMimeHandlerStreamDelegate>>(),
      navigation_handle3.GetNavigationId());

  // If a new stream exists for the same frame tree node ID, allow claiming the
  // new stream. This can occur if a full page MIME handler refreshes.
  manager->ReadyToCommitNavigation(&navigation_handle3);
  EXPECT_TRUE(manager->GetStreamContainer(embedder_host));
  EXPECT_FALSE(original_stream);
  EXPECT_TRUE(mime_handler_stream_manager());
}

TEST_F(MimeHandlerStreamManagerTest,
       DidFinishNavigationDelegateExtensionFinished) {
  auto* embedder_host = NavigateAndCommit(main_rfh(), GURL(kOriginalUrl1));
  auto* extension_host = CreateChildRenderFrameHost(embedder_host);

  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  auto delegate = std::make_unique<NiceMock<MockMimeHandlerStreamDelegate>>();
  auto* delegate_ptr = delegate.get();
  manager->AddStreamContainer(embedder_host->GetFrameTreeNodeId(),
                              "internal_id", GenerateSampleStreamContainer(1),
                              std::move(delegate), kFakeNavigationId);
  manager->ClaimStreamInfoForTesting(embedder_host);
  manager->SetExtensionFrameTreeNodeIdForTesting(
      embedder_host, extension_host->GetFrameTreeNodeId());

  auto* stream_info = manager->GetClaimedStreamInfoForTesting(embedder_host);
  ASSERT_TRUE(stream_info);

  // A renderer-initiated navigation to the handler URL must be ignored so it
  // cannot mark the extension frame as finished.
  NiceMock<content::MockNavigationHandle> renderer_initiated_handle(
      stream_info->stream()->handler_url(), extension_host);
  renderer_initiated_handle.set_has_committed(true);
  renderer_initiated_handle.set_is_renderer_initiated(true);
  EXPECT_CALL(*delegate_ptr, OnExtensionFrameFinished(_, _)).Times(0);
  manager->DidFinishNavigation(&renderer_initiated_handle);
  EXPECT_FALSE(stream_info->did_extension_finish_navigation());
  testing::Mock::VerifyAndClearExpectations(delegate_ptr);

  NiceMock<content::MockNavigationHandle> navigation_handle(
      stream_info->stream()->handler_url(), extension_host);
  navigation_handle.set_has_committed(true);
  navigation_handle.set_is_renderer_initiated(false);

  EXPECT_CALL(*delegate_ptr,
              OnExtensionFrameFinished(&navigation_handle, stream_info));
  manager->DidFinishNavigation(&navigation_handle);

  // Subsequent navigations to the handler URL after the extension frame has
  // already finished must neither crash nor re-dispatch.
  manager->DidFinishNavigation(&navigation_handle);
}

class MimeHandlerStreamManagerPostMessageTest
    : public MimeHandlerStreamManagerTest,
      public ::testing::WithParamInterface<bool> {};

TEST_P(MimeHandlerStreamManagerPostMessageTest,
       OnPostMessageSetUpFiresWhenDelegateOptsIn) {
  const bool should_set_up_post_message = GetParam();

  auto* embedder_host = NavigateAndCommit(main_rfh(), GURL(kOriginalUrl1));
  auto* extension_host = CreateChildRenderFrameHost(embedder_host);
  auto* content_host = CreateChildRenderFrameHost(extension_host);

  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  auto delegate = std::make_unique<NiceMock<MockMimeHandlerStreamDelegate>>();
  auto* delegate_ptr = delegate.get();
  manager->AddStreamContainer(embedder_host->GetFrameTreeNodeId(),
                              "internal_id", GenerateSampleStreamContainer(1),
                              std::move(delegate), kFakeNavigationId);
  manager->ClaimStreamInfoForTesting(embedder_host);
  manager->SetContentFrameTreeNodeIdForTesting(
      embedder_host, content_host->GetFrameTreeNodeId());

  auto* stream_info = manager->GetClaimedStreamInfoForTesting(embedder_host);
  ASSERT_TRUE(stream_info);

  NiceMock<content::MockNavigationHandle> navigation_handle(
      stream_info->stream()->original_url(), content_host);
  navigation_handle.set_has_committed(true);

  ON_CALL(navigation_handle, IsPdf).WillByDefault(Return(true));
  ON_CALL(*delegate_ptr, ShouldSetUpPostMessage())
      .WillByDefault(Return(should_set_up_post_message));
  EXPECT_CALL(*delegate_ptr, OnPostMessageSetUp(_))
      .Times(should_set_up_post_message ? 1 : 0);

  manager->DidFinishNavigation(&navigation_handle);
}

INSTANTIATE_TEST_SUITE_P(ShouldSetUpPostMessage,
                         MimeHandlerStreamManagerPostMessageTest,
                         ::testing::Bool());

TEST_F(MimeHandlerStreamManagerTest,
       DidFinishNavigationDelegateExtensionFinishedIgnoresNonMatchingUrl) {
  auto* embedder_host = LoadStreamGetEmbedderHost(
      main_rfh(),
      GenerateSampleStreamContainer(/*container_number=*/1, /*embedded=*/true));
  ASSERT_TRUE(embedder_host);
  auto* extension_host = CreateChildRenderFrameHost(embedder_host);

  SetExtensionFrame(embedder_host, extension_host);
  MimeHandlerStreamManager* manager = mime_handler_stream_manager();

  NiceMock<content::MockNavigationHandle> navigation_handle(GURL(kOriginalUrl2),
                                                            extension_host);
  navigation_handle.set_has_committed(true);
  navigation_handle.set_is_renderer_initiated(false);
  manager->DidFinishNavigation(&navigation_handle);

  EXPECT_FALSE(manager->DidExtensionFrameFinishNavigation(embedder_host));
}

// An uncommitted about:blank navigation in a child frame of the embedder host
// aborted when its renderer process exits must not be treated as the
// placeholder extension frame or trigger a navigation to the handler URL
// (which would discard and free the speculative RenderFrameHost while
// RenderFrameHostImpl::RenderProcessGone() is still on the stack).
TEST_F(MimeHandlerStreamManagerTest,
       DidFinishNavigationIgnoresUncommittedAboutBlankChildNavigation) {
  content::IsolateAllSitesForTesting(base::CommandLine::ForCurrentProcess());
  auto* embedder_host = LoadStreamGetEmbedderHost(
      main_rfh(),
      GenerateSampleStreamContainer(/*container_number=*/1, /*embedded=*/true));
  ASSERT_TRUE(embedder_host);
  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  auto* stream_info = manager->GetClaimedStreamInfoForTesting(embedder_host);
  ASSERT_TRUE(stream_info);
  auto* initiator_host =
      CreateAndNavigateChild(embedder_host, GURL(kOriginalUrl2));
  auto* child_host = CreateAndNavigateChildWithName(
      embedder_host, GURL(kOriginalUrl3), stream_info->internal_id());
  ASSERT_NE(embedder_host->GetProcess(), initiator_host->GetProcess());
  ASSERT_NE(initiator_host->GetProcess(), child_host->GetProcess());

  // Start a cross-process about:blank navigation in `child_host` with
  // `initiator_host`'s SiteInstance and origin. Because about:blank does not
  // use a URL loader, LoadURLWithParams() synchronously advances it to
  // ReadyToCommitNavigation() on a speculative RenderFrameHost in
  // `initiator_host`'s process.
  content::NavigationController::LoadURLParams params{
      GURL(url::kAboutBlankURL)};
  params.frame_tree_node_id = child_host->GetFrameTreeNodeId();
  params.source_site_instance = initiator_host->GetSiteInstance();
  params.initiator_origin = initiator_host->GetLastCommittedOrigin();
  params.is_renderer_initiated = true;
  web_contents()->GetController().LoadURLWithParams(params);

  // Simulate `initiator_host`'s renderer process (which hosts `child_host`'s
  // speculative RenderFrameHost) crashing while the about:blank navigation is
  // uncommitted.
  static_cast<content::MockRenderProcessHost*>(initiator_host->GetProcess())
      ->SimulateCrash();

  EXPECT_FALSE(stream_info->DidExtensionStartNavigation());
  EXPECT_FALSE(stream_info->extension_host_frame_tree_node_id());
  EXPECT_FALSE(web_contents()->GetController().GetPendingEntry());
}

// `DidFinishNavigation()` must only bind the extension host to the placeholder
// `<iframe>` whose frame name matches the stream's `internal_id`.
TEST_F(MimeHandlerStreamManagerTest,
       DidFinishNavigationRequiresMatchingPlaceholderIframe) {
  content::RenderFrameHost* embedder_host = LoadStreamGetEmbedderHost(
      main_rfh(),
      GenerateSampleStreamContainer(/*container_number=*/1, /*embedded=*/true));
  ASSERT_TRUE(embedder_host);

  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  auto* stream_info = manager->GetClaimedStreamInfoForTesting(embedder_host);
  ASSERT_TRUE(stream_info);

  // An about:blank child iframe with a non-matching name must be ignored.
  CreateAndNavigateChildWithName(embedder_host, GURL(url::kAboutBlankURL),
                                 "other_name");
  EXPECT_FALSE(stream_info->DidExtensionStartNavigation());
  EXPECT_FALSE(stream_info->extension_host_frame_tree_node_id());

  // The placeholder about:blank iframe whose name matches `internal_id` is
  // registered as the extension host.
  content::RenderFrameHost* matching_child = CreateAndNavigateChildWithName(
      embedder_host, GURL(url::kAboutBlankURL), stream_info->internal_id());
  EXPECT_TRUE(stream_info->DidExtensionStartNavigation());
  EXPECT_EQ(stream_info->extension_host_frame_tree_node_id(),
            matching_child->GetFrameTreeNodeId());
}

// Verify `MimeHandlerStreamManager::PluginCanSave()` defaults to false
// and `MimeHandlerStreamManager::SetPluginCanSave()` updates the value.
TEST_F(MimeHandlerStreamManagerTest, PluginCanSave) {
  auto* embedder_host = NavigateAndCommit(main_rfh(), GURL(kOriginalUrl1));

  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  auto delegate = std::make_unique<NiceMock<MockMimeHandlerStreamDelegate>>();
  bool plugin_can_save = false;
  ON_CALL(*delegate, PluginCanSave).WillByDefault([&]() {
    return plugin_can_save;
  });
  ON_CALL(*delegate, SetPluginCanSave).WillByDefault([&](bool can_save) {
    plugin_can_save = can_save;
  });
  manager->AddStreamContainer(embedder_host->GetFrameTreeNodeId(),
                              "internal_id", GenerateSampleStreamContainer(1),
                              std::move(delegate), kFakeNavigationId);
  manager->ClaimStreamInfoForTesting(embedder_host);
  ASSERT_TRUE(manager->GetStreamContainer(embedder_host));

  // `MimeHandlerStreamManager::PluginCanSave()` defaults to false.
  EXPECT_FALSE(manager->PluginCanSave(embedder_host));

  // Set to true.
  manager->SetPluginCanSave(embedder_host, true);
  EXPECT_TRUE(manager->PluginCanSave(embedder_host));

  // Set back to false.
  manager->SetPluginCanSave(embedder_host, false);
  EXPECT_FALSE(manager->PluginCanSave(embedder_host));
}

// Verify `MimeHandlerStreamManager::PluginCanSave()` returns false for an
// unknown embedder host, and `MimeHandlerStreamManager::SetPluginCanSave()` on
// an unknown host is a no-op.
TEST_F(MimeHandlerStreamManagerTest, PluginCanSaveUnknownHost) {
  auto* embedder_host = NavigateAndCommit(main_rfh(), GURL(kOriginalUrl1));
  auto* other_host = CreateAndNavigateChild(embedder_host, GURL(kOriginalUrl2));

  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  auto delegate = std::make_unique<NiceMock<MockMimeHandlerStreamDelegate>>();
  bool plugin_can_save = false;
  ON_CALL(*delegate, PluginCanSave).WillByDefault([&]() {
    return plugin_can_save;
  });
  ON_CALL(*delegate, SetPluginCanSave).WillByDefault([&](bool can_save) {
    plugin_can_save = can_save;
  });
  manager->AddStreamContainer(embedder_host->GetFrameTreeNodeId(),
                              "internal_id", GenerateSampleStreamContainer(1),
                              std::move(delegate), kFakeNavigationId);
  manager->ClaimStreamInfoForTesting(embedder_host);
  ASSERT_TRUE(manager->GetStreamContainer(embedder_host));

  // Unknown host should return false (no claimed stream info).
  EXPECT_FALSE(manager->PluginCanSave(other_host));

  // `MimeHandlerStreamManager::SetPluginCanSave()` on unknown host is a
  // no-op -- no crash, and the real host is unaffected.
  manager->SetPluginCanSave(other_host, true);
  EXPECT_FALSE(manager->PluginCanSave(other_host));
  EXPECT_FALSE(manager->PluginCanSave(embedder_host));
}

// Verify PluginCanSave / SetPluginCanSave work through the delegate.
TEST_F(MimeHandlerStreamManagerTest, PluginCanSaveViaDelegate) {
  auto* embedder_host = NavigateAndCommit(main_rfh(), GURL(kOriginalUrl1));

  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  auto delegate = std::make_unique<NiceMock<MockMimeHandlerStreamDelegate>>();
  bool plugin_can_save = false;
  ON_CALL(*delegate, PluginCanSave).WillByDefault([&]() {
    return plugin_can_save;
  });
  ON_CALL(*delegate, SetPluginCanSave).WillByDefault([&](bool can_save) {
    plugin_can_save = can_save;
  });
  manager->AddStreamContainer(embedder_host->GetFrameTreeNodeId(),
                              "internal_id", GenerateSampleStreamContainer(1),
                              std::move(delegate), kFakeNavigationId);
  manager->ClaimStreamInfoForTesting(embedder_host);
  ASSERT_TRUE(manager->GetStreamContainer(embedder_host));

  EXPECT_FALSE(manager->PluginCanSave(embedder_host));

  manager->SetPluginCanSave(embedder_host, true);
  EXPECT_TRUE(manager->PluginCanSave(embedder_host));

  manager->SetPluginCanSave(embedder_host, false);
  EXPECT_FALSE(manager->PluginCanSave(embedder_host));
}

// Verify that AddStreamContainer stores the delegate on the stream info.
TEST_F(MimeHandlerStreamManagerTest, AddStreamContainerWithDelegate) {
  auto* embedder_host = NavigateAndCommit(main_rfh(), GURL(kOriginalUrl1));

  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  auto delegate = std::make_unique<NiceMock<MockMimeHandlerStreamDelegate>>();
  auto* delegate_ptr = delegate.get();
  manager->AddStreamContainer(embedder_host->GetFrameTreeNodeId(),
                              "internal_id", GenerateSampleStreamContainer(1),
                              std::move(delegate), kFakeNavigationId);
  manager->ClaimStreamInfoForTesting(embedder_host);

  auto* stream_info = manager->GetClaimedStreamInfoForTesting(embedder_host);
  ASSERT_TRUE(stream_info);
  EXPECT_EQ(stream_info->delegate(), delegate_ptr);
}

// `ReadyToCommitNavigation` dispatches to the delegate's
// `OnExtensionFrameReadyToCommit` hook if and only if the committing
// frame is the claimed stream's extension host. Exercise the gating
// conditions with several navigation commits in one flow.
TEST_F(MimeHandlerStreamManagerTest,
       ExtensionFrameReadyToCommitDispatchesToDelegate) {
  content::RenderFrameHost* embedder_host =
      NavigateAndCommit(main_rfh(), GURL(kOriginalUrl1));
  MimeHandlerStreamManager* manager = mime_handler_stream_manager();

  auto delegate = std::make_unique<NiceMock<MockMimeHandlerStreamDelegate>>();
  auto* delegate_ptr = delegate.get();
  NiceMock<content::MockNavigationHandle> claim_handle;
  claim_handle.set_render_frame_host(embedder_host);
  manager->AddStreamContainer(embedder_host->GetFrameTreeNodeId(),
                              "internal_id", GenerateSampleStreamContainer(1),
                              std::move(delegate),
                              claim_handle.GetNavigationId());

  // The embedder's own commit (top-level, no parent frame) claims the
  // stream and must not dispatch to the extension-frame hook.
  EXPECT_CALL(*delegate_ptr, OnExtensionFrameReadyToCommit(_, _)).Times(0);
  manager->ReadyToCommitNavigation(&claim_handle);
  testing::Mock::VerifyAndClearExpectations(delegate_ptr);

  // Create the extension child frame but do not mark its FrameTreeNodeId
  // on the stream yet -- simulates the transient about:blank commit
  // before `NavigateToExtensionUrl()` runs. `DidExtensionStartNavigation()`
  // returns false, so the dispatch must not fire.
  content::RenderFrameHost* extension_host =
      CreateChildRenderFrameHost(embedder_host);
  EXPECT_CALL(*delegate_ptr, OnExtensionFrameReadyToCommit(_, _)).Times(0);
  NiceMock<content::MockNavigationHandle> about_blank_handle;
  about_blank_handle.set_render_frame_host(extension_host);
  about_blank_handle.set_is_in_primary_main_frame(false);
  manager->ReadyToCommitNavigation(&about_blank_handle);
  testing::Mock::VerifyAndClearExpectations(delegate_ptr);

  // Mark the extension child frame's FrameTreeNodeId on the stream,
  // simulating `NavigateToExtensionUrl()`.
  manager->SetExtensionFrameTreeNodeIdForTesting(
      embedder_host, extension_host->GetFrameTreeNodeId());

  // A sibling iframe under the same embedder has a different
  // FrameTreeNodeId, so its commit must not dispatch.
  content::RenderFrameHost* sibling_host =
      CreateChildRenderFrameHost(embedder_host);
  EXPECT_CALL(*delegate_ptr, OnExtensionFrameReadyToCommit(_, _)).Times(0);
  NiceMock<content::MockNavigationHandle> sibling_handle(GURL(kHandlerUrl1),
                                                         sibling_host);
  sibling_handle.set_is_renderer_initiated(false);
  manager->ReadyToCommitNavigation(&sibling_handle);
  testing::Mock::VerifyAndClearExpectations(delegate_ptr);

  // The extension frame's commit satisfies all gating conditions and
  // must dispatch exactly once.
  EXPECT_CALL(*delegate_ptr, OnExtensionFrameReadyToCommit(_, _));
  NiceMock<content::MockNavigationHandle> extension_handle(GURL(kHandlerUrl1),
                                                           extension_host);
  extension_handle.set_is_renderer_initiated(false);
  manager->ReadyToCommitNavigation(&extension_handle);
}

// `ReadyToCommitNavigation()` must not dispatch
// `OnExtensionFrameReadyToCommit()` for a non-handler URL, an error page, a
// renderer-initiated navigation, or a navigation after the extension frame has
// already finished navigating.
TEST_F(MimeHandlerStreamManagerTest,
       ExtensionFrameReadyToCommitIgnoresInvalidNavigations) {
  content::RenderFrameHost* embedder_host =
      NavigateAndCommit(main_rfh(), GURL(kOriginalUrl1));
  MimeHandlerStreamManager* manager = mime_handler_stream_manager();

  auto delegate = std::make_unique<NiceMock<MockMimeHandlerStreamDelegate>>();
  auto* delegate_ptr = delegate.get();
  manager->AddStreamContainer(embedder_host->GetFrameTreeNodeId(),
                              "internal_id", GenerateSampleStreamContainer(1),
                              std::move(delegate), kFakeNavigationId);
  manager->ClaimStreamInfoForTesting(embedder_host);

  content::RenderFrameHost* extension_host =
      CreateChildRenderFrameHost(embedder_host);
  manager->SetExtensionFrameTreeNodeIdForTesting(
      embedder_host, extension_host->GetFrameTreeNodeId());

  EXPECT_CALL(*delegate_ptr, OnExtensionFrameReadyToCommit(_, _)).Times(0);

  // Wrong URL (e.g. a raced about:blank commit) in the extension frame.
  NiceMock<content::MockNavigationHandle> about_blank_handle(
      GURL(url::kAboutBlankURL), extension_host);
  about_blank_handle.set_is_renderer_initiated(false);
  manager->ReadyToCommitNavigation(&about_blank_handle);

  // Error page commit for the handler URL in the extension frame.
  NiceMock<content::MockNavigationHandle> error_handle(GURL(kHandlerUrl1),
                                                       extension_host);
  error_handle.set_is_renderer_initiated(false);
  error_handle.set_net_error_code(net::ERR_FAILED);
  manager->ReadyToCommitNavigation(&error_handle);

  // Renderer-initiated commit for the handler URL in the extension frame.
  NiceMock<content::MockNavigationHandle> renderer_initiated_handle(
      GURL(kHandlerUrl1), extension_host);
  renderer_initiated_handle.set_is_renderer_initiated(true);
  manager->ReadyToCommitNavigation(&renderer_initiated_handle);

  // Reload of the handler URL after the extension frame already finished.
  auto* stream_info = manager->GetClaimedStreamInfoForTesting(embedder_host);
  ASSERT_TRUE(stream_info);
  stream_info->SetDidExtensionFinishNavigation();
  NiceMock<content::MockNavigationHandle> reload_handle(GURL(kHandlerUrl1),
                                                        extension_host);
  reload_handle.set_is_renderer_initiated(false);
  manager->ReadyToCommitNavigation(&reload_handle);
}

TEST_F(MimeHandlerStreamManagerTest,
       AbortAndFallbackToNativeHandler_MarksEmbedderFrame) {
  const GURL pdf_url(kOriginalUrl1);

  // Satisfy the CHECKs in `AbortAndFallbackToNativeHandler`: the
  // extension frame must have finished navigating, and the content
  // frame must not yet be bound.
  content::RenderFrameHost* embedder_host =
      LoadStreamWithFinishedExtensionGetEmbedderHost(
          main_rfh(), GenerateSampleStreamContainer(1));
  ASSERT_TRUE(embedder_host);
  const content::FrameTreeNodeId embedder_ftn =
      embedder_host->GetFrameTreeNodeId();
  auto* manager = mime_handler_stream_manager();

  EXPECT_FALSE(manager->IsPendingNativeFallback(embedder_ftn, pdf_url));
  manager->AbortAndFallbackToNativeHandler(embedder_host);

  // Peek is non-destructive -- the registration must survive until the
  // navigation completes.
  EXPECT_TRUE(manager->IsPendingNativeFallback(embedder_ftn, pdf_url));
  EXPECT_TRUE(manager->IsPendingNativeFallback(embedder_ftn, pdf_url));

  // A different frame is never marked.
  EXPECT_FALSE(
      manager->IsPendingNativeFallback(content::FrameTreeNodeId(), pdf_url));
}

// A native fallback whose body is still caching when its embedder frame stops
// being active, because the host page navigated away, must not re-navigate
// that frame.
TEST_F(MimeHandlerStreamManagerTest,
       AbortAndFallbackToNativeHandler_IgnoresInactiveFrame) {
  content::IsolateAllSitesForTesting(base::CommandLine::ForCurrentProcess());
  const GURL pdf_url(kOriginalUrl1);
  content::RenderFrameHost* host_page =
      NavigateAndCommit(main_rfh(), GURL(kOriginalUrl2));
  content::RenderFrameHost* embedder_host =
      LoadStreamWithCachedBodyGetEmbedderHost(
          CreateChildRenderFrameHost(host_page),
          /*body_complete=*/false, /*embedded=*/true);
  ASSERT_TRUE(embedder_host);
  const content::FrameTreeNodeId embedder_ftn =
      embedder_host->GetFrameTreeNodeId();
  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  manager->AbortAndFallbackToNativeHandler(embedder_host);
  ASSERT_TRUE(manager->IsPendingNativeFallback(embedder_ftn, pdf_url));

  content::LeaveInPendingDeletionState(embedder_host);
  NavigateAndCommit(host_page, GURL(kOriginalUrl3));
  ASSERT_FALSE(embedder_host->IsActive());
  ASSERT_TRUE(manager->GetStreamContainer(embedder_host));

  CloseBodyProducer();

  // The registration is dropped once the body is ready; nothing navigates.
  ASSERT_TRUE(base::test::RunUntil([&] {
    return !manager->IsPendingNativeFallback(embedder_ftn, pdf_url);
  }));
  EXPECT_FALSE(web_contents()->GetController().GetPendingEntry());
}

TEST_F(MimeHandlerStreamManagerTest,
       AbortAndFallbackToNativeHandler_DidFinishNavigationClearsMark) {
  content::RenderFrameHost* embedder_host =
      LoadStreamWithFinishedExtensionGetEmbedderHost(
          main_rfh(), GenerateSampleStreamContainer(1));
  ASSERT_TRUE(embedder_host);
  const content::FrameTreeNodeId embedder_ftn =
      embedder_host->GetFrameTreeNodeId();
  auto* manager = mime_handler_stream_manager();

  manager->AbortAndFallbackToNativeHandler(embedder_host);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return web_contents()->GetController().GetPendingEntry(); }));
  ASSERT_TRUE(
      manager->IsPendingNativeFallback(embedder_ftn, GURL(kOriginalUrl1)));

  // `DidFinishNavigation` on the embedder FTN clears the registration --
  // committed or errored, the re-fetch is over.
  content::NavigationSimulator::CreateFromPending(
      web_contents()->GetController())
      ->Commit();
  EXPECT_FALSE(mime_handler_stream_manager());
}

TEST_F(MimeHandlerStreamManagerTest,
       AbortAndFallbackToNativeHandler_NoBodyCache_TakeReturnsInvalid) {
  const GURL pdf_url(kOriginalUrl1);

  // Without a body cache attached the FTN registration still exists, but there
  // is nothing to serve, so the interceptor declines and the document is
  // fetched again.
  content::RenderFrameHost* embedder_host =
      LoadStreamWithFinishedExtensionGetEmbedderHost(
          main_rfh(), GenerateSampleStreamContainer(1));
  ASSERT_TRUE(embedder_host);
  const content::FrameTreeNodeId embedder_ftn =
      embedder_host->GetFrameTreeNodeId();
  auto* manager = mime_handler_stream_manager();

  manager->AbortAndFallbackToNativeHandler(embedder_host);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return web_contents()->GetController().GetPendingEntry(); }));
  ASSERT_TRUE(manager->IsPendingNativeFallback(embedder_ftn, pdf_url));
  EXPECT_FALSE(manager
                   ->TakeCachedFallbackBody(embedder_ftn,
                                            GetFallbackNavigationId(), pdf_url)
                   .has_value());
}

TEST_F(MimeHandlerStreamManagerTest,
       AbortAndFallbackToNativeHandler_ReplaysCachedBody) {
  const GURL pdf_url(kOriginalUrl1);

  // Populate a body cache, attach it to the claimed stream, abort.
  // `TakeCachedFallbackBody` must return a valid pipe whose bytes match
  // the original body. A second take must return an invalid handle --
  // the underlying mojo data pipe consumer is single-use.
  mojo::ScopedDataPipeProducerHandle producer;
  mojo::ScopedDataPipeConsumerHandle consumer;
  ASSERT_EQ(MOJO_RESULT_OK, mojo::CreateDataPipe(64u, producer, consumer));
  constexpr char kBody[] = "cached-body-bytes";
  ASSERT_EQ(MOJO_RESULT_OK,
            producer->WriteAllData(base::as_byte_span(std::string(kBody))));

  auto cache = MimeHandlerBodyCache::Create(std::move(consumer), nullptr);
  ASSERT_TRUE(cache);

  content::RenderFrameHost* embedder_host =
      NavigateAndCommit(main_rfh(), pdf_url);
  const content::FrameTreeNodeId embedder_ftn =
      embedder_host->GetFrameTreeNodeId();
  auto stream = GenerateSampleStreamContainer(1);
  stream->SetBodyCache(cache);
  auto* manager = mime_handler_stream_manager();
  manager->AddStreamContainer(
      embedder_ftn, "internal_id", std::move(stream),
      std::make_unique<NiceMock<MockMimeHandlerStreamDelegate>>(),
      kFakeNavigationId);
  manager->ClaimStreamInfoForTesting(embedder_host);
  auto* stream_info = manager->GetClaimedStreamInfoForTesting(embedder_host);
  ASSERT_TRUE(stream_info);
  stream_info->SetDidExtensionFinishNavigation();

  // Wait for bytes to land rather than for the cache to be ready: the
  // registration has to be observable while the body is still buffering.
  manager->AbortAndFallbackToNativeHandler(embedder_host);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return cache->cached_size() == sizeof(kBody) - 1; }));

  // The abort is observable before the body is, so a reload landing here
  // reaches the native handler with nothing yet to replay.
  EXPECT_TRUE(manager->IsPendingNativeFallback(embedder_ftn, pdf_url));

  // The queued request is answered in the same task that completes the cache.
  producer.reset();
  ASSERT_TRUE(base::test::RunUntil([&] { return cache->is_complete(); }));

  std::optional<MimeHandlerStreamManager::CachedFallbackBody> taken =
      manager->TakeCachedFallbackBody(embedder_ftn, GetFallbackNavigationId(),
                                      pdf_url);
  ASSERT_TRUE(taken.has_value());
  ASSERT_TRUE(taken->pipe.is_valid());
  EXPECT_EQ(std::string_view(kBody).size(), taken->decoded_body_size);
  StringDrainerClient client;
  mojo::DataPipeDrainer drainer(&client, std::move(taken->pipe));
  ASSERT_TRUE(base::test::RunUntil([&] { return client.complete(); }));
  EXPECT_EQ(kBody, client.TakeAccumulated());

  // The registration stays in place until
  // `DidFinishNavigation`/`FrameDeleted`, but the body is single-use.
  EXPECT_TRUE(manager->IsPendingNativeFallback(embedder_ftn, pdf_url));
  EXPECT_FALSE(manager
                   ->TakeCachedFallbackBody(embedder_ftn,
                                            GetFallbackNavigationId(), pdf_url)
                   .has_value());
}

TEST_F(MimeHandlerStreamManagerTest,
       AbortAndFallbackToNativeHandler_DuplicateCallWhileCaching) {
  const GURL pdf_url(kOriginalUrl1);

  // Extension script can call the abort API twice before the body finishes
  // caching. The repeat call is ignored, so one complete replay body is
  // buffered and one re-navigation is issued.
  mojo::ScopedDataPipeProducerHandle producer;
  mojo::ScopedDataPipeConsumerHandle consumer;
  ASSERT_EQ(MOJO_RESULT_OK, mojo::CreateDataPipe(64u, producer, consumer));
  constexpr char kBody[] = "cached-body-bytes";
  ASSERT_EQ(MOJO_RESULT_OK,
            producer->WriteAllData(base::as_byte_span(std::string(kBody))));

  auto cache = MimeHandlerBodyCache::Create(std::move(consumer), nullptr);
  ASSERT_TRUE(cache);

  content::RenderFrameHost* embedder_host =
      NavigateAndCommit(main_rfh(), pdf_url);
  const content::FrameTreeNodeId embedder_ftn =
      embedder_host->GetFrameTreeNodeId();
  auto stream = GenerateSampleStreamContainer(1);
  stream->SetBodyCache(cache);
  auto* manager = mime_handler_stream_manager();
  manager->AddStreamContainer(
      embedder_ftn, "internal_id", std::move(stream),
      std::make_unique<NiceMock<MockMimeHandlerStreamDelegate>>(),
      kFakeNavigationId);
  manager->ClaimStreamInfoForTesting(embedder_host);
  auto* stream_info = manager->GetClaimedStreamInfoForTesting(embedder_host);
  ASSERT_TRUE(stream_info);
  stream_info->SetDidExtensionFinishNavigation();

  manager->AbortAndFallbackToNativeHandler(embedder_host);
  manager->AbortAndFallbackToNativeHandler(embedder_host);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return cache->cached_size() == sizeof(kBody) - 1; }));
  EXPECT_TRUE(manager->IsPendingNativeFallback(embedder_ftn, pdf_url));

  producer.reset();
  ASSERT_TRUE(base::test::RunUntil([&] { return cache->is_complete(); }));

  std::optional<MimeHandlerStreamManager::CachedFallbackBody> taken =
      manager->TakeCachedFallbackBody(embedder_ftn, GetFallbackNavigationId(),
                                      pdf_url);
  ASSERT_TRUE(taken.has_value());
  ASSERT_TRUE(taken->pipe.is_valid());
  EXPECT_EQ(std::string_view(kBody).size(), taken->decoded_body_size);
  StringDrainerClient client;
  mojo::DataPipeDrainer drainer(&client, std::move(taken->pipe));
  ASSERT_TRUE(base::test::RunUntil([&] { return client.complete(); }));
  EXPECT_EQ(kBody, client.TakeAccumulated());

  // A body consumed by the re-navigation must stay consumed. Aborting again
  // before that navigation settles must not buffer a replacement.
  manager->AbortAndFallbackToNativeHandler(embedder_host);
  EXPECT_FALSE(manager
                   ->TakeCachedFallbackBody(embedder_ftn,
                                            GetFallbackNavigationId(), pdf_url)
                   .has_value());
}

// Requests queued on one body cache are answered back to back, and answering
// an earlier one can erase the stream a later one was queued for. The fallback
// must then do nothing at all: no navigation, and no registration left behind
// to route the next response for this frame to the native handler.
TEST_F(MimeHandlerStreamManagerTest,
       AbortAndFallbackToNativeHandler_StreamErasedByEarlierQueuedRequest) {
  const GURL pdf_url(kOriginalUrl1);

  mojo::ScopedDataPipeProducerHandle producer;
  mojo::ScopedDataPipeConsumerHandle consumer;
  ASSERT_EQ(MOJO_RESULT_OK, mojo::CreateDataPipe(64u, producer, consumer));
  auto cache = MimeHandlerBodyCache::Create(std::move(consumer), nullptr);
  ASSERT_TRUE(cache);

  content::RenderFrameHost* embedder_host =
      NavigateAndCommit(main_rfh(), pdf_url);
  const content::FrameTreeNodeId embedder_ftn =
      embedder_host->GetFrameTreeNodeId();

  // Add a stream from another extension to prevent the manager from deleting
  // itself once the stream under test is erased.
  ASSERT_TRUE(
      LoadChildStreamGetEmbedderHost(embedder_host, /*container_number=*/2));

  auto stream = GenerateSampleStreamContainer(1);
  stream->SetBodyCache(cache);
  auto* manager = mime_handler_stream_manager();
  manager->AddStreamContainer(
      embedder_ftn, "internal_id", std::move(stream),
      std::make_unique<NiceMock<MockMimeHandlerStreamDelegate>>(),
      kFakeNavigationId);
  manager->ClaimStreamInfoForTesting(embedder_host);
  auto* stream_info = manager->GetClaimedStreamInfoForTesting(embedder_host);
  ASSERT_TRUE(stream_info);
  stream_info->SetDidExtensionFinishNavigation();

  // Requests queued on the same cache run back to back, so an earlier one can
  // erase the stream a later one was queued for.
  cache->CreatePipeAsync(
      base::BindLambdaForTesting([&](mojo::ScopedDataPipeConsumerHandle) {
        TriggerOnExtensionUnloaded("extension_id1",
                                   UnloadedExtensionReason::DISABLE);
      }));
  manager->AbortAndFallbackToNativeHandler(embedder_host);
  ASSERT_TRUE(manager->IsPendingNativeFallback(embedder_ftn, pdf_url));

  // Queued last, so it is only answered if the fallback request ahead of it
  // returned instead of taking the whole run down with it.
  base::test::TestFuture<mojo::ScopedDataPipeConsumerHandle> after_fallback;
  cache->CreatePipeAsync(after_fallback.GetCallback());

  // The stream must hold the only reference to the cache, as it does in
  // production.
  cache.reset();
  producer.reset();
  ASSERT_TRUE(after_fallback.Wait());

  ASSERT_EQ(manager, mime_handler_stream_manager());
  EXPECT_FALSE(manager->GetStreamContainer(embedder_host));

  // A fallback that cannot proceed must undo its registration, or the next
  // response for this frame is routed to the native handler for no reason.
  EXPECT_FALSE(manager->IsPendingNativeFallback(embedder_ftn, pdf_url));
}

TEST_F(MimeHandlerStreamManagerTest,
       AbortAndFallbackToNativeHandler_EmbedderUrlChangedWhileCaching) {
  const GURL pdf_url(kOriginalUrl1);

  // A page can change the embedder's URL without a document change while the
  // body is still buffering. The fallback then targets a document the frame no
  // longer shows, so it must be dropped.
  mojo::ScopedDataPipeProducerHandle producer;
  mojo::ScopedDataPipeConsumerHandle consumer;
  ASSERT_EQ(MOJO_RESULT_OK, mojo::CreateDataPipe(64u, producer, consumer));
  constexpr char kBody[] = "cached-body-bytes";
  ASSERT_EQ(MOJO_RESULT_OK,
            producer->WriteAllData(base::as_byte_span(std::string(kBody))));

  auto cache = MimeHandlerBodyCache::Create(std::move(consumer), nullptr);
  ASSERT_TRUE(cache);

  content::RenderFrameHost* embedder_host =
      NavigateAndCommit(main_rfh(), pdf_url);
  const content::FrameTreeNodeId embedder_ftn =
      embedder_host->GetFrameTreeNodeId();
  auto stream = GenerateSampleStreamContainer(1);
  stream->SetBodyCache(cache);
  auto* manager = mime_handler_stream_manager();
  manager->AddStreamContainer(
      embedder_ftn, "internal_id", std::move(stream),
      std::make_unique<NiceMock<MockMimeHandlerStreamDelegate>>(),
      kFakeNavigationId);
  manager->ClaimStreamInfoForTesting(embedder_host);
  auto* stream_info = manager->GetClaimedStreamInfoForTesting(embedder_host);
  ASSERT_TRUE(stream_info);
  stream_info->SetDidExtensionFinishNavigation();

  manager->AbortAndFallbackToNativeHandler(embedder_host);
  ASSERT_TRUE(manager->IsPendingNativeFallback(embedder_ftn, pdf_url));

  const GURL spoofed_url("https://original_url1/spoofed");
  auto simulator = content::NavigationSimulator::CreateRendererInitiated(
      spoofed_url, embedder_host);
  simulator->CommitSameDocument();
  ASSERT_EQ(spoofed_url, embedder_host->GetLastCommittedURL());

  producer.reset();
  ASSERT_TRUE(base::test::RunUntil([&] { return cache->is_complete(); }));

  EXPECT_FALSE(manager->IsPendingNativeFallback(embedder_ftn, pdf_url));
  EXPECT_FALSE(
      manager->TakeCachedFallbackBody(embedder_ftn, kFakeNavigationId, pdf_url)
          .has_value());
  EXPECT_EQ(spoofed_url, embedder_host->GetLastCommittedURL());
  EXPECT_FALSE(web_contents()->GetController().GetPendingEntry());
}

TEST_F(MimeHandlerStreamManagerTest,
       AbortAndFallbackToNativeHandler_RedirectedResponseUrl) {
  const GURL pdf_url(kOriginalUrl1);
  const GURL other_url(kOriginalUrl2);

  // The fallback re-navigation may be redirected to a different URL. The cached
  // body was buffered for `original_url`, so it must not be replayed under the
  // redirected response URL -- the throttle should fall through to the network
  // body for the new URL instead.
  mojo::ScopedDataPipeProducerHandle producer;
  mojo::ScopedDataPipeConsumerHandle consumer;
  ASSERT_EQ(MOJO_RESULT_OK, mojo::CreateDataPipe(64u, producer, consumer));
  constexpr char kBody[] = "cached-body-bytes";
  ASSERT_EQ(MOJO_RESULT_OK,
            producer->WriteAllData(base::as_byte_span(std::string(kBody))));
  producer.reset();

  auto cache = MimeHandlerBodyCache::Create(std::move(consumer), nullptr);
  ASSERT_TRUE(cache);
  ASSERT_TRUE(base::test::RunUntil([&] { return cache->is_complete(); }));

  content::RenderFrameHost* embedder_host =
      NavigateAndCommit(main_rfh(), pdf_url);
  const content::FrameTreeNodeId embedder_ftn =
      embedder_host->GetFrameTreeNodeId();
  auto stream = GenerateSampleStreamContainer(1);
  stream->SetBodyCache(cache);
  auto* manager = mime_handler_stream_manager();
  manager->AddStreamContainer(
      embedder_ftn, "internal_id", std::move(stream),
      std::make_unique<NiceMock<MockMimeHandlerStreamDelegate>>(),
      kFakeNavigationId);
  manager->ClaimStreamInfoForTesting(embedder_host);
  auto* stream_info = manager->GetClaimedStreamInfoForTesting(embedder_host);
  ASSERT_TRUE(stream_info);
  stream_info->SetDidExtensionFinishNavigation();

  manager->AbortAndFallbackToNativeHandler(embedder_host);

  // Queued behind the fallback request, so it is answered only once that one
  // has run.
  base::test::TestFuture<mojo::ScopedDataPipeConsumerHandle> after_fallback;
  cache->CreatePipeAsync(after_fallback.GetCallback());
  ASSERT_TRUE(after_fallback.Wait());

  // The registration only applies to the URL the body was cached for. A
  // response for a different URL (e.g. after a server redirect) is not
  // eligible.
  EXPECT_FALSE(manager->IsPendingNativeFallback(embedder_ftn, other_url));
  EXPECT_FALSE(manager
                   ->TakeCachedFallbackBody(
                       embedder_ftn, GetFallbackNavigationId(), other_url)
                   .has_value());

  EXPECT_FALSE(manager
                   ->TakeCachedFallbackBody(
                       embedder_ftn, GetFallbackNavigationId() + 1, pdf_url)
                   .has_value());

  // A fragment-only difference is still the same resource.
  const GURL original_url_with_fragment = pdf_url.Resolve("#fragment");
  EXPECT_TRUE(manager->IsPendingNativeFallback(embedder_ftn,
                                               original_url_with_fragment));

  // The cached body remains available for the matching URL.
  ASSERT_TRUE(manager->IsPendingNativeFallback(embedder_ftn, pdf_url));
  std::optional<MimeHandlerStreamManager::CachedFallbackBody> taken =
      manager->TakeCachedFallbackBody(embedder_ftn, GetFallbackNavigationId(),
                                      pdf_url);
  ASSERT_TRUE(taken.has_value());
  ASSERT_TRUE(taken->pipe.is_valid());
  StringDrainerClient client;
  mojo::DataPipeDrainer drainer(&client, std::move(taken->pipe));
  ASSERT_TRUE(base::test::RunUntil([&] { return client.complete(); }));
  EXPECT_EQ(kBody, client.TakeAccumulated());
}

// The replay serves the response the first load recorded, so the head reaches
// the client as it was kept and the completion sizes come from that head and
// the cache rather than from this delivery.
TEST_F(MimeHandlerStreamManagerTest,
       MimeHandlerFallbackURLLoaderRequestInterceptor_ReplaysKeptResponse) {
  const GURL pdf_url(kOriginalUrl1);

  constexpr char kBody[] = "%PDF-cached-bytes";
  constexpr size_t kWireSize = 6701;
  constexpr size_t kTransferSize = 6912;

  mojo::ScopedDataPipeProducerHandle producer;
  mojo::ScopedDataPipeConsumerHandle consumer;
  ASSERT_EQ(MOJO_RESULT_OK, mojo::CreateDataPipe(64u, producer, consumer));
  ASSERT_EQ(MOJO_RESULT_OK,
            producer->WriteAllData(base::as_byte_span(std::string(kBody))));
  producer.reset();

  auto cache = MimeHandlerBodyCache::Create(std::move(consumer), nullptr);
  ASSERT_TRUE(cache);
  ASSERT_TRUE(base::test::RunUntil([&] { return cache->is_complete(); }));

  // Stand-in for the first load's timing, from well before this test runs.
  const base::TimeTicks kOriginalResponseStart =
      base::TimeTicks::Now() - base::Seconds(30);

  auto transferrable_loader = blink::mojom::TransferrableURLLoader::New();
  transferrable_loader->url = GURL(kStreamUrl1);
  transferrable_loader->head = network::mojom::URLResponseHead::New();
  transferrable_loader->head->mime_type = kPdfMimeType;
  transferrable_loader->head->content_length = kWireSize;
  transferrable_loader->head->encoded_data_length = kTransferSize;
  transferrable_loader->head->response_start = kOriginalResponseStart;
  transferrable_loader->head->network_accessed = true;
  auto stream = std::make_unique<StreamContainer>(
      /*tab_id=*/1, /*embedded=*/true, GURL(kHandlerUrl1), kExtensionId1,
      std::move(transferrable_loader), GURL(kOriginalUrl1));
  stream->SetBodyCache(cache);

  content::RenderFrameHost* embedder_host =
      NavigateAndCommit(main_rfh(), pdf_url);
  const content::FrameTreeNodeId embedder_ftn =
      embedder_host->GetFrameTreeNodeId();

  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  ASSERT_TRUE(manager);
  manager->AddStreamContainer(
      embedder_ftn, "internal_id", std::move(stream),
      std::make_unique<NiceMock<MockMimeHandlerStreamDelegate>>(),
      kFakeNavigationId);
  manager->ClaimStreamInfoForTesting(embedder_host);
  extensions::StreamInfo* stream_info =
      manager->GetClaimedStreamInfoForTesting(embedder_host);
  ASSERT_TRUE(stream_info);
  stream_info->SetDidExtensionFinishNavigation();

  manager->AbortAndFallbackToNativeHandler(embedder_host);
  ASSERT_TRUE(manager->IsPendingNativeFallback(embedder_ftn, pdf_url));

  // Queued behind the fallback request, so it is answered only once that one
  // has run.
  base::test::TestFuture<mojo::ScopedDataPipeConsumerHandle> after_fallback;
  cache->CreatePipeAsync(after_fallback.GetCallback());
  ASSERT_TRUE(after_fallback.Wait());

  network::ResourceRequest request;
  request.url = pdf_url;
  request.mode = network::mojom::RequestMode::kNavigate;

  MimeHandlerFallbackURLLoaderRequestInterceptor interceptor(
      embedder_ftn, GetFallbackNavigationId());
  base::test::TestFuture<content::URLLoaderRequestInterceptor::RequestHandler>
      handler_future;
  interceptor.MaybeCreateLoader(request, /*browser_context=*/nullptr,
                                handler_future.GetCallback());
  content::URLLoaderRequestInterceptor::RequestHandler handler =
      handler_future.Take();
  ASSERT_FALSE(handler.is_null());

  network::TestURLLoaderClient test_client;
  mojo::PendingRemote<network::mojom::URLLoader> loader;
  std::move(handler).Run(request, loader.InitWithNewPipeAndPassReceiver(),
                         test_client.CreateRemote());
  test_client.RunUntilComplete();

  EXPECT_EQ(net::OK, test_client.completion_status().error_code);
  EXPECT_EQ(std::string_view(kBody).size(),
            test_client.completion_status().decoded_body_length.InBytes());
  EXPECT_EQ(kWireSize,
            test_client.completion_status().encoded_body_length.InBytes());
  EXPECT_EQ(kTransferSize,
            test_client.completion_status().encoded_data_length.InBytes());

  ASSERT_TRUE(test_client.response_head());
  EXPECT_EQ(kOriginalResponseStart,
            test_client.response_head()->response_start);
  EXPECT_TRUE(test_client.response_head()->network_accessed);

  StringDrainerClient body_client;
  mojo::DataPipeDrainer drainer(&body_client,
                                test_client.response_body_release());
  ASSERT_TRUE(base::test::RunUntil([&] { return body_client.complete(); }));
  EXPECT_EQ(kBody, body_client.TakeAccumulated());
}

// A fallback navigation that did not start should not leave the registration
// behind. Otherwise the next response in this frame would go to the native
// handler.
TEST_F(MimeHandlerStreamManagerTest,
       AbortAndFallbackToNativeHandler_NavigationNotStartedDropsRegistration) {
  const GURL pdf_url(kOriginalUrl1);

  mojo::ScopedDataPipeProducerHandle producer;
  mojo::ScopedDataPipeConsumerHandle consumer;
  ASSERT_EQ(MOJO_RESULT_OK, mojo::CreateDataPipe(64u, producer, consumer));
  ASSERT_EQ(MOJO_RESULT_OK, producer->WriteAllData(base::as_byte_span(
                                std::string("cached-body-bytes"))));
  auto cache = MimeHandlerBodyCache::Create(std::move(consumer), nullptr);
  ASSERT_TRUE(cache);

  content::RenderFrameHost* embedder_host =
      NavigateAndCommit(main_rfh(), pdf_url);
  const content::FrameTreeNodeId embedder_ftn =
      embedder_host->GetFrameTreeNodeId();
  auto stream = GenerateSampleStreamContainer(1);
  stream->SetBodyCache(cache);
  auto* manager = mime_handler_stream_manager();
  manager->AddStreamContainer(
      embedder_ftn, "internal_id", std::move(stream),
      std::make_unique<NiceMock<MockMimeHandlerStreamDelegate>>(),
      kFakeNavigationId);
  manager->ClaimStreamInfoForTesting(embedder_host);
  auto* stream_info = manager->GetClaimedStreamInfoForTesting(embedder_host);
  ASSERT_TRUE(stream_info);
  stream_info->SetDidExtensionFinishNavigation();

  manager->AbortAndFallbackToNativeHandler(embedder_host);

  // The params match the fallback navigation, so content drops the fallback
  // navigation as a duplicate and `LoadURLWithParams()` returns null.
  content::NavigationController::LoadURLParams params(pdf_url);
  params.frame_tree_node_id = embedder_ftn;
  params.transition_type = ui::PAGE_TRANSITION_CLIENT_REDIRECT;
  params.reload_type = content::ReloadType::BYPASSING_CACHE;
  const int64_t ongoing_navigation_id = web_contents()
                                            ->GetController()
                                            .LoadURLWithParams(params)
                                            ->GetNavigationId();

  producer.reset();
  ASSERT_TRUE(base::test::RunUntil([&] { return cache->is_complete(); }));
  ASSERT_EQ(ongoing_navigation_id, GetFallbackNavigationId());

  EXPECT_FALSE(manager->IsPendingNativeFallback(embedder_ftn, pdf_url));
}

TEST_F(MimeHandlerStreamManagerTest,
       AbortAndFallbackToNativeHandler_SameDocumentNavigationKeepsBody) {
  const GURL pdf_url(kOriginalUrl1);
  content::RenderFrameHost* embedder_host =
      LoadStreamWithCachedBodyGetEmbedderHost(
          main_rfh(), /*body_complete=*/true, /*embedded=*/true);
  ASSERT_TRUE(embedder_host);
  auto* manager = mime_handler_stream_manager();

  manager->AbortAndFallbackToNativeHandler(embedder_host);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return web_contents()->GetController().GetPendingEntry(); }));
  const int64_t fallback_navigation_id = GetFallbackNavigationId();

  content::NavigationSimulator::CreateRendererInitiated(
      pdf_url.Resolve("#page=2"), embedder_host)
      ->CommitSameDocument();

  EXPECT_TRUE(manager
                  ->TakeCachedFallbackBody(embedder_host->GetFrameTreeNodeId(),
                                           fallback_navigation_id, pdf_url)
                  .has_value());
}

// The fallback navigation cancels the navigation already running in the
// frame. Finishing the canceled navigation should not clear the registration.
TEST_F(MimeHandlerStreamManagerTest,
       AbortAndFallbackToNativeHandler_CanceledNavigationKeepsRegistration) {
  const GURL pdf_url(kOriginalUrl1);
  content::RenderFrameHost* embedder_host =
      LoadStreamWithCachedBodyGetEmbedderHost(
          main_rfh(), /*body_complete=*/true, /*embedded=*/true);
  ASSERT_TRUE(embedder_host);
  auto* manager = mime_handler_stream_manager();

  auto canceled_navigation =
      content::NavigationSimulator::CreateBrowserInitiated(GURL(kOriginalUrl2),
                                                           web_contents());
  canceled_navigation->Start();

  manager->AbortAndFallbackToNativeHandler(embedder_host);
  ASSERT_TRUE(base::test::RunUntil([&] {
    return web_contents()->GetController().GetPendingEntry()->GetURL() ==
           pdf_url;
  }));

  const content::FrameTreeNodeId embedder_ftn =
      embedder_host->GetFrameTreeNodeId();
  EXPECT_TRUE(manager->IsPendingNativeFallback(embedder_ftn, pdf_url));
  EXPECT_TRUE(manager
                  ->TakeCachedFallbackBody(embedder_ftn,
                                           GetFallbackNavigationId(), pdf_url)
                  .has_value());
}

TEST_F(MimeHandlerStreamManagerTest,
       TakeCachedFallbackBody_Unflagged_ReturnsInvalid) {
  MimeHandlerStreamManager::Create(web_contents());
  auto* manager = mime_handler_stream_manager();
  ASSERT_TRUE(manager);

  EXPECT_FALSE(manager
                   ->TakeCachedFallbackBody(content::FrameTreeNodeId(),
                                            kFakeNavigationId,
                                            GURL(kOriginalUrl1))
                   .has_value());
}

// `MimeHandlerStreamManager::GetTopLevelHandlerExtensionId()` returns nullopt
// when no stream is registered for the WebContents.
TEST_F(MimeHandlerStreamManagerTest,
       GetTopLevelHandlerExtensionIdEmptyWithoutStream) {
  // Create the manager but register no streams.
  MimeHandlerStreamManager::Create(
      content::RenderViewHostTestHarness::web_contents());

  EXPECT_FALSE(mime_handler_stream_manager()
                   ->GetTopLevelHandlerExtensionId()
                   .has_value());
}

// `MimeHandlerStreamManager::GetTopLevelHandlerExtensionId()` returns nullopt
// after the claimed stream has been deleted.
TEST_F(MimeHandlerStreamManagerTest,
       GetTopLevelHandlerExtensionIdEmptyAfterStreamDeleted) {
  ASSERT_TRUE(LoadTopLevelStreamGetEmbedderHost());

  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  EXPECT_THAT(manager->GetTopLevelHandlerExtensionId(),
              testing::Optional(std::string("extension_id1")));

  // Navigating away tears down the claimed stream.
  NavigateAndCommit(main_rfh(), GURL(kOriginalUrl2));

  EXPECT_FALSE(mime_handler_stream_manager()
                   ->GetTopLevelHandlerExtensionId()
                   .has_value());
}

// `MimeHandlerStreamManager::GetTopLevelHandlerExtensionId()` returns nullopt
// when the claimed stream's `original_url()` does not match the primary main
// frame's last committed URL -- the URL-spoof guard.
TEST_F(MimeHandlerStreamManagerTest,
       GetTopLevelHandlerExtensionIdEmptyOnUrlMismatch) {
  content::RenderFrameHost* embedder_host = LoadTopLevelStreamGetEmbedderHost();
  ASSERT_TRUE(embedder_host);
  // The same-document navigation moves the embedder off the stream's URL.
  CommitSameDocumentToOtherPath(embedder_host);

  MimeHandlerStreamManager* manager = mime_handler_stream_manager();

  EXPECT_FALSE(manager->GetTopLevelHandlerExtensionId().has_value());
}

// Unloading the handler extension erases its claimed stream; the manager
// self-deletes once no streams remain. TERMINATE (extension crash) is used
// because any other unload reason reloads the document, and the pending reload
// keeps the manager alive.
TEST_F(MimeHandlerStreamManagerTest, UnloadErasesClaimedStream) {
  ASSERT_TRUE(LoadTopLevelStreamGetEmbedderHost());

  ASSERT_TRUE(mime_handler_stream_manager()
                  ->GetTopLevelHandlerExtensionId()
                  .has_value());

  TriggerOnExtensionUnloaded(kExtensionId1, UnloadedExtensionReason::TERMINATE);

  EXPECT_FALSE(mime_handler_stream_manager());
}

// An unclaimed stream has no embedder frame yet. Disabling its handler should
// erase the stream without a reload, so the manager deletes itself.
TEST_F(MimeHandlerStreamManagerTest, UnloadErasesUnclaimedStream) {
  auto stream_container = GenerateSampleStreamContainer(/*container_number=*/1);
  const ExtensionId extension_id = stream_container->extension_id();
  content::RenderFrameHost* embedder_host =
      NavigateAndCommit(main_rfh(), stream_container->original_url());
  content::FrameTreeNodeId frame_tree_node_id =
      embedder_host->GetFrameTreeNodeId();

  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  manager->AddStreamContainer(
      frame_tree_node_id, "internal_id", std::move(stream_container),
      std::make_unique<NiceMock<MockMimeHandlerStreamDelegate>>(),
      kFakeNavigationId);
  ASSERT_TRUE(manager->ContainsUnclaimedStreamInfo(frame_tree_node_id));

  EXPECT_THAT(UnloadAndGetReloadedFrames(extension_id,
                                         UnloadedExtensionReason::DISABLE),
              testing::IsEmpty());
  EXPECT_FALSE(mime_handler_stream_manager());
}

// With streams from two extensions, unloading one erases only its stream and
// the manager stays alive for the other. TERMINATE (extension crash) is used
// because any other unload reason reloads the document, and the pending reload
// would keep the manager alive.
TEST_F(MimeHandlerStreamManagerTest, UnloadErasesOnlyUnloadedExtensionStream) {
  content::RenderFrameHost* embedder_host = LoadTopLevelStreamGetEmbedderHost();
  ASSERT_TRUE(embedder_host);
  content::RenderFrameHost* child_host =
      LoadChildStreamGetEmbedderHost(embedder_host, /*container_number=*/2);
  ASSERT_TRUE(child_host);

  TriggerOnExtensionUnloaded(kExtensionId1, UnloadedExtensionReason::TERMINATE);

  ASSERT_TRUE(mime_handler_stream_manager());
  EXPECT_FALSE(
      mime_handler_stream_manager()->GetStreamContainer(embedder_host));
  EXPECT_TRUE(mime_handler_stream_manager()->GetStreamContainer(child_host));
}

// Disabling the handler of a top-level stream should reload the document in
// the tab's main frame, so that the next handler can show it. The stream
// should not outlive the handler while the reload keeps the manager alive.
TEST_F(MimeHandlerStreamManagerTest, UnloadReloadsMainFrameOnDisable) {
  content::RenderFrameHost* embedder_host = LoadTopLevelStreamGetEmbedderHost();
  ASSERT_TRUE(embedder_host);

  EXPECT_THAT(UnloadAndGetReloadedFrames(kExtensionId1,
                                         UnloadedExtensionReason::DISABLE),
              testing::ElementsAre(embedder_host->GetFrameTreeNodeId()));
  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  ASSERT_TRUE(manager);
  EXPECT_FALSE(manager->GetStreamContainer(embedder_host));
}

// Uninstalling the handler of a top-level stream should reload the main frame
// as disabling does.
TEST_F(MimeHandlerStreamManagerTest, UnloadReloadsMainFrameOnUninstall) {
  content::RenderFrameHost* embedder_host = LoadTopLevelStreamGetEmbedderHost();
  ASSERT_TRUE(embedder_host);

  EXPECT_THAT(UnloadAndGetReloadedFrames(kExtensionId1,
                                         UnloadedExtensionReason::UNINSTALL),
              testing::ElementsAre(embedder_host->GetFrameTreeNodeId()));
  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  ASSERT_TRUE(manager);
  EXPECT_FALSE(manager->GetStreamContainer(embedder_host));
}

// Updating the handler of a top-level stream should reload the main frame as
// disabling does, so that the new version can show the document.
TEST_F(MimeHandlerStreamManagerTest, UnloadReloadsMainFrameOnUpdate) {
  content::RenderFrameHost* embedder_host = LoadTopLevelStreamGetEmbedderHost();
  ASSERT_TRUE(embedder_host);

  EXPECT_THAT(UnloadAndGetReloadedFrames(kExtensionId1,
                                         UnloadedExtensionReason::UPDATE),
              testing::ElementsAre(embedder_host->GetFrameTreeNodeId()));
  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  ASSERT_TRUE(manager);
  EXPECT_FALSE(manager->GetStreamContainer(embedder_host));
}

// The main frame of a crashed handler is not expected to reload, like other
// pages of a crashed extension.
TEST_F(MimeHandlerStreamManagerTest,
       UnloadDoesNotReloadMainFrameOfCrashedHandler) {
  ASSERT_TRUE(LoadTopLevelStreamGetEmbedderHost());

  EXPECT_THAT(UnloadAndGetReloadedFrames(kExtensionId1,
                                         UnloadedExtensionReason::TERMINATE),
              testing::IsEmpty());
}

// Unloading an extension that does not handle the top-level stream is not
// expected to reload the main frame.
TEST_F(MimeHandlerStreamManagerTest,
       UnloadOfOtherExtensionDoesNotReloadMainFrame) {
  ASSERT_TRUE(LoadTopLevelStreamGetEmbedderHost());

  EXPECT_THAT(UnloadAndGetReloadedFrames("extension_id2",
                                         UnloadedExtensionReason::DISABLE),
              testing::IsEmpty());
}

// Unloading the handler should reload the embedder frame of each of its
// embedded streams, not the host page. The streams should not outlive the
// handler while the reloads keep the manager alive.
TEST_F(MimeHandlerStreamManagerTest,
       UnloadReloadsEmbedderFramesOfEmbeddedStreams) {
  content::RenderFrameHost* host_page =
      NavigateAndCommit(main_rfh(), GURL(kOriginalUrl2));
  content::RenderFrameHost* first_embedder =
      LoadChildStreamGetEmbedderHost(host_page, /*container_number=*/1);
  ASSERT_TRUE(first_embedder);
  content::RenderFrameHost* second_embedder =
      LoadChildStreamGetEmbedderHost(host_page, /*container_number=*/1);
  ASSERT_TRUE(second_embedder);

  content::RenderFrameHost* other_embedder =
      LoadChildStreamGetEmbedderHost(host_page, /*container_number=*/2);
  ASSERT_TRUE(other_embedder);

  ASSERT_TRUE(
      mime_handler_stream_manager()->GetStreamContainer(other_embedder));

  EXPECT_THAT(
      UnloadAndGetReloadedFrames(kExtensionId1,
                                 UnloadedExtensionReason::DISABLE),
      testing::UnorderedElementsAre(first_embedder->GetFrameTreeNodeId(),
                                    second_embedder->GetFrameTreeNodeId()));
  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  ASSERT_TRUE(manager);
  EXPECT_FALSE(manager->GetStreamContainer(first_embedder));
  EXPECT_FALSE(manager->GetStreamContainer(second_embedder));
  EXPECT_TRUE(manager->GetStreamContainer(other_embedder));
}

TEST_F(MimeHandlerStreamManagerTest,
       UnloadKeepsActiveFrameReloadWithPendingCommitStream) {
  content::IsolateAllSitesForTesting(base::CommandLine::ForCurrentProcess());
  content::RenderFrameHost* embedder_host = LoadTopLevelStreamGetEmbedderHost();
  ASSERT_TRUE(embedder_host);
  const content::FrameTreeNodeId embedder_ftn =
      embedder_host->GetFrameTreeNodeId();
  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      GURL(kOriginalUrl2), web_contents());
  navigation->Start();
  auto* handle = navigation->GetNavigationHandle();
  auto* manager = mime_handler_stream_manager();
  manager->AddStreamContainer(
      embedder_ftn, "internal_id",
      MakeStreamForUrl(GURL(kOriginalUrl2), /*embedded=*/false),
      std::make_unique<NiceMock<MockMimeHandlerStreamDelegate>>(),
      handle->GetNavigationId());
  navigation->ReadyToCommit();
  content::RenderFrameHost* pending_host = handle->GetRenderFrameHost();
  ASSERT_NE(embedder_host, pending_host);
  ASSERT_FALSE(pending_host->IsActive());
  ASSERT_EQ(embedder_ftn, pending_host->GetFrameTreeNodeId());
  ASSERT_TRUE(manager->GetClaimedStreamInfoForTesting(pending_host));

  EXPECT_THAT(UnloadAndGetReloadedFrames(kExtensionId1,
                                         UnloadedExtensionReason::DISABLE),
              testing::ElementsAre(embedder_ftn));
  ASSERT_TRUE(mime_handler_stream_manager());
  content::NavigationSimulator::CreateFromPending(
      web_contents()->GetController())
      ->Fail(net::ERR_ABORTED);
  EXPECT_FALSE(mime_handler_stream_manager());
}

// The claimed stream of an embedded handler outlives its host page while the
// page's frames run unload handlers. Unloading the handler then is not
// expected to reload the embedder frame: the page has left.
TEST_F(MimeHandlerStreamManagerTest,
       UnloadDoesNotReloadEmbedderOfLeftHostPage) {
  content::RenderFrameHost* host_page =
      NavigateAndCommit(main_rfh(), GURL(kOriginalUrl2));
  content::RenderFrameHost* embedder_host =
      LoadChildStreamGetEmbedderHost(host_page, /*container_number=*/1);
  ASSERT_TRUE(embedder_host);

  content::LeaveInPendingDeletionState(host_page);
  content::LeaveInPendingDeletionState(embedder_host);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL(kOriginalUrl3));
  ASSERT_FALSE(embedder_host->IsActive());
  ASSERT_TRUE(mime_handler_stream_manager()->GetStreamContainer(embedder_host));

  EXPECT_THAT(UnloadAndGetReloadedFrames(kExtensionId1,
                                         UnloadedExtensionReason::DISABLE),
              testing::IsEmpty());
  EXPECT_FALSE(mime_handler_stream_manager());
}

// The handler of a top-level stream may change the tab's URL fragment, for
// example from `#page=2` to `#page=3`. Unloading the handler should reload the
// document at `#page=3`, so that the next handler opens it where the user was.
TEST_F(MimeHandlerStreamManagerTest,
       UnloadReloadsMainFrameAfterFragmentChange) {
  const GURL pdf_url("https://original_url1#page=2");
  content::RenderFrameHost* embedder_host = LoadStreamGetEmbedderHost(
      main_rfh(), MakeStreamForUrl(pdf_url, /*embedded=*/false));
  ASSERT_TRUE(embedder_host);

  content::NavigationSimulator::CreateRendererInitiated(
      pdf_url.Resolve("#page=3"), embedder_host)
      ->CommitSameDocument();

  std::vector<GURL> reloaded_urls;
  content::NavigationStartObserver observer(
      web_contents(),
      base::BindLambdaForTesting([&](content::NavigationHandle* handle) {
        reloaded_urls.push_back(handle->GetURL());
      }));
  TriggerOnExtensionUnloaded(kExtensionId1, UnloadedExtensionReason::DISABLE);

  EXPECT_THAT(reloaded_urls, testing::ElementsAre(pdf_url.Resolve("#page=3")));
}

// After a page moves the main frame of a top-level stream to another path with
// a same-document navigation, the frame no longer shows the document.
// Unloading the handler is not expected to reload the frame.
TEST_F(MimeHandlerStreamManagerTest,
       UnloadDoesNotReloadMainFrameMovedToOtherPath) {
  content::RenderFrameHost* embedder_host = LoadTopLevelStreamGetEmbedderHost();
  ASSERT_TRUE(embedder_host);
  CommitSameDocumentToOtherPath(embedder_host);

  EXPECT_THAT(UnloadAndGetReloadedFrames(kExtensionId1,
                                         UnloadedExtensionReason::DISABLE),
              testing::IsEmpty());
  EXPECT_FALSE(mime_handler_stream_manager());
}

// A document of the handler extension itself, such as
// `chrome-extension://<id>/file.pdf`, cannot load once the extension is gone.
// Unloading the handler is not expected to reload it.
TEST_F(MimeHandlerStreamManagerTest,
       UnloadDoesNotReloadDocumentOfUnloadedExtension) {
  const GURL document_url("chrome-extension://extension_id1/file.pdf");
  ASSERT_TRUE(LoadStreamGetEmbedderHost(
      main_rfh(), MakeStreamForUrl(document_url, /*embedded=*/false)));

  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  ASSERT_EQ(manager->GetTopLevelHandlerExtensionId(), kExtensionId1);

  EXPECT_THAT(UnloadAndGetReloadedFrames(kExtensionId1,
                                         UnloadedExtensionReason::DISABLE),
              testing::IsEmpty());
}

// A page of the handler extension, such as `chrome-extension://<id>/page.html`,
// may embed a document that the handler shows. Once the extension is gone, the
// page no longer works, so unloading the handler is not expected to reload the
// frame inside it.
TEST_F(MimeHandlerStreamManagerTest,
       UnloadDoesNotReloadFrameInsidePageOfUnloadedExtension) {
  content::RenderFrameHost* extension_page = NavigateAndCommit(
      main_rfh(),
      Extension::GetResourceURL(
          Extension::GetBaseURLFromExtensionId(kExtensionId1), "page.html"));
  ASSERT_TRUE(LoadStreamGetEmbedderHost(
      CreateChildRenderFrameHost(extension_page),
      MakeStreamForUrl(GURL(kOriginalUrl1), /*embedded=*/true)));

  EXPECT_THAT(UnloadAndGetReloadedFrames(kExtensionId1,
                                         UnloadedExtensionReason::DISABLE),
              testing::IsEmpty());
}

// A page of another extension keeps working when the handler unloads, so the
// frame inside it is expected to reload with the next handler.
TEST_F(MimeHandlerStreamManagerTest,
       UnloadReloadsFrameInsidePageOfOtherExtension) {
  content::RenderFrameHost* extension_page = NavigateAndCommit(
      main_rfh(),
      Extension::GetResourceURL(
          Extension::GetBaseURLFromExtensionId("extension_id2"), "page.html"));
  content::RenderFrameHost* embedder_host = LoadStreamGetEmbedderHost(
      CreateChildRenderFrameHost(extension_page),
      MakeStreamForUrl(GURL(kOriginalUrl1), /*embedded=*/true));
  ASSERT_TRUE(embedder_host);

  EXPECT_THAT(UnloadAndGetReloadedFrames(kExtensionId1,
                                         UnloadedExtensionReason::DISABLE),
              testing::ElementsAre(embedder_host->GetFrameTreeNodeId()));
}

// The viewer of the handler extension may embed another document that the same
// handler shows. Only the embedder frame of the outer stream is expected to
// reload, because its reload replaces the embedder frame of the inner stream as
// well.
TEST_F(MimeHandlerStreamManagerTest,
       UnloadReloadsOnlyEmbedderFrameOfOuterStream) {
  content::RenderFrameHost* embedder_host = LoadStreamGetEmbedderHost(
      main_rfh(), MakeStreamForUrl(GURL(kOriginalUrl1), /*embedded=*/false));
  ASSERT_TRUE(embedder_host);

  content::RenderFrameHost* extension_host = CreateAndNavigateChild(
      embedder_host,
      Extension::GetResourceURL(
          Extension::GetBaseURLFromExtensionId(kExtensionId1), "handler.html"));
  ASSERT_TRUE(LoadStreamGetEmbedderHost(
      CreateChildRenderFrameHost(extension_host),
      MakeStreamForUrl(GURL(kOriginalUrl2), /*embedded=*/true)));

  EXPECT_THAT(UnloadAndGetReloadedFrames(kExtensionId1,
                                         UnloadedExtensionReason::DISABLE),
              testing::ElementsAre(embedder_host->GetFrameTreeNodeId()));
}

// After the handler calls AbortAndFallbackToNativeHandler() and the fallback
// navigation has started, unloading the handler is not expected to reload: the
// document should still go to the native handler.
TEST_F(MimeHandlerStreamManagerTest, UnloadKeepsStartedNativeFallback) {
  content::RenderFrameHost* embedder_host =
      LoadStreamWithFinishedExtensionGetEmbedderHost(
          main_rfh(), GenerateSampleStreamContainer(1, /*embedded=*/false));
  ASSERT_TRUE(embedder_host);
  mime_handler_stream_manager()->AbortAndFallbackToNativeHandler(embedder_host);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return web_contents()->GetController().GetPendingEntry(); }));

  EXPECT_THAT(UnloadAndGetReloadedFrames(kExtensionId1,
                                         UnloadedExtensionReason::DISABLE),
              testing::IsEmpty());
  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  ASSERT_TRUE(manager);
  EXPECT_TRUE(manager->IsPendingNativeFallback(
      embedder_host->GetFrameTreeNodeId(), GURL(kOriginalUrl1)));
}

// Unloading the handler while its native fallback waits for the body, before
// the fallback navigation starts, should replace the fallback with a reload
// for the next handler. Without a body cache, the body wait ends at once, and
// the reload should stay after that.
TEST_F(MimeHandlerStreamManagerTest,
       UnloadReplacesNativeFallbackWithoutBodyCache) {
  content::RenderFrameHost* embedder_host =
      LoadStreamWithFinishedExtensionGetEmbedderHost(
          main_rfh(), GenerateSampleStreamContainer(1, /*embedded=*/false));
  ASSERT_TRUE(embedder_host);
  base::test::TestFuture<void> body_ready;
  mime_handler_stream_manager()->SetOnFallbackDataPipeForTesting(
      body_ready.GetCallback());
  mime_handler_stream_manager()->AbortAndFallbackToNativeHandler(embedder_host);
  ASSERT_FALSE(web_contents()->GetController().GetPendingEntry());

  EXPECT_THAT(UnloadAndGetReloadedFrames(kExtensionId1,
                                         UnloadedExtensionReason::DISABLE),
              testing::ElementsAre(embedder_host->GetFrameTreeNodeId()));
  ASSERT_TRUE(body_ready.Wait());

  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  ASSERT_TRUE(manager);
  EXPECT_FALSE(manager->IsPendingNativeFallback(
      embedder_host->GetFrameTreeNodeId(), GURL(kOriginalUrl1)));
  // The reload still owns the frame's registration, so its end deletes the
  // manager.
  content::NavigationSimulator::CreateFromPending(
      web_contents()->GetController())
      ->Commit();
  EXPECT_FALSE(mime_handler_stream_manager());
}

// Same as above, while the body is still loading. The body wait ends when the
// unload erases the stream, and the reload should stay after that.
TEST_F(MimeHandlerStreamManagerTest,
       UnloadReplacesNativeFallbackWaitingForBody) {
  content::RenderFrameHost* embedder_host =
      LoadStreamWithCachedBodyGetEmbedderHost(main_rfh(),
                                              /*body_complete=*/false,
                                              /*embedded=*/false);
  ASSERT_TRUE(embedder_host);
  mime_handler_stream_manager()->AbortAndFallbackToNativeHandler(embedder_host);
  ASSERT_FALSE(web_contents()->GetController().GetPendingEntry());

  EXPECT_THAT(UnloadAndGetReloadedFrames(kExtensionId1,
                                         UnloadedExtensionReason::DISABLE),
              testing::ElementsAre(embedder_host->GetFrameTreeNodeId()));

  MimeHandlerStreamManager* manager = mime_handler_stream_manager();
  ASSERT_TRUE(manager);
  EXPECT_FALSE(manager->IsPendingNativeFallback(
      embedder_host->GetFrameTreeNodeId(), GURL(kOriginalUrl1)));
  // The reload still owns the frame's registration, so its end deletes the
  // manager.
  content::NavigationSimulator::CreateFromPending(
      web_contents()->GetController())
      ->Commit();
  EXPECT_FALSE(mime_handler_stream_manager());
}

// A native fallback that waits for the body of a stream that goes away can no
// longer start. Its registration should go with the stream, so the manager
// deletes itself when nothing else keeps it. A crashed handler's stream is
// erased without a reload.
TEST_F(MimeHandlerStreamManagerTest,
       ErasedStreamDropsNativeFallbackWithoutBodyCache) {
  content::RenderFrameHost* embedder_host =
      LoadStreamWithFinishedExtensionGetEmbedderHost(
          main_rfh(), GenerateSampleStreamContainer(1, /*embedded=*/false));
  ASSERT_TRUE(embedder_host);
  mime_handler_stream_manager()->AbortAndFallbackToNativeHandler(embedder_host);

  TriggerOnExtensionUnloaded(kExtensionId1, UnloadedExtensionReason::TERMINATE);

  EXPECT_FALSE(mime_handler_stream_manager());
}

// Same as above, while the body is still loading.
TEST_F(MimeHandlerStreamManagerTest,
       ErasedStreamDropsNativeFallbackWaitingForBody) {
  content::RenderFrameHost* embedder_host =
      LoadStreamWithCachedBodyGetEmbedderHost(main_rfh(),
                                              /*body_complete=*/false,
                                              /*embedded=*/false);
  ASSERT_TRUE(embedder_host);
  mime_handler_stream_manager()->AbortAndFallbackToNativeHandler(embedder_host);

  TriggerOnExtensionUnloaded(kExtensionId1, UnloadedExtensionReason::TERMINATE);

  EXPECT_FALSE(mime_handler_stream_manager());
}

// The reload for the next handler keeps the manager alive only until the
// reload ends. A reload that commits without a new stream leaves nothing for
// the manager to track.
TEST_F(MimeHandlerStreamManagerTest, UnloadReloadCommitDeletesManager) {
  ASSERT_TRUE(LoadTopLevelStreamGetEmbedderHost());
  TriggerOnExtensionUnloaded(kExtensionId1, UnloadedExtensionReason::DISABLE);
  ASSERT_TRUE(mime_handler_stream_manager());

  content::NavigationSimulator::CreateFromPending(
      web_contents()->GetController())
      ->Commit();

  EXPECT_FALSE(mime_handler_stream_manager());
}

// A reload that fails leaves nothing for the manager to track.
TEST_F(MimeHandlerStreamManagerTest, UnloadReloadAbortDeletesManager) {
  ASSERT_TRUE(LoadTopLevelStreamGetEmbedderHost());
  TriggerOnExtensionUnloaded(kExtensionId1, UnloadedExtensionReason::DISABLE);
  ASSERT_TRUE(mime_handler_stream_manager());

  content::NavigationSimulator::CreateFromPending(
      web_contents()->GetController())
      ->Fail(net::ERR_ABORTED);

  EXPECT_FALSE(mime_handler_stream_manager());
}

// A page with credentials in its URL may embed documents with the same
// credentials, then drop them from its own URL with a same-document
// navigation. The reload of each embedder frame then fails before the
// navigation controller returns, and leaves nothing for the manager to track.
// Unloading the handler is expected to start the reload of every embedder
// frame, then delete the manager.
TEST_F(MimeHandlerStreamManagerTest, UnloadReloadFailingOnStartDeletesManager) {
  const GURL document_url("https://user:pass@original_url1/file.pdf");
  content::RenderFrameHost* host_page = NavigateAndCommit(
      main_rfh(), GURL("https://user:pass@original_url1/page.html"));
  std::vector<content::FrameTreeNodeId> embedder_ftns;
  for (int i = 0; i < 2; ++i) {
    content::RenderFrameHost* embedder_host = LoadStreamGetEmbedderHost(
        CreateChildRenderFrameHost(host_page),
        MakeStreamForUrl(document_url, /*embedded=*/true));
    ASSERT_TRUE(embedder_host);
    embedder_ftns.push_back(embedder_host->GetFrameTreeNodeId());
  }
  content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://original_url1/page.html"), host_page)
      ->CommitSameDocument();

  EXPECT_THAT(
      UnloadAndGetReloadedFrames(kExtensionId1,
                                 UnloadedExtensionReason::DISABLE),
      testing::UnorderedElementsAre(embedder_ftns[0], embedder_ftns[1]));
  EXPECT_FALSE(mime_handler_stream_manager());
}

// A reload that another navigation replaces leaves nothing for the manager to
// track.
TEST_F(MimeHandlerStreamManagerTest,
       UnloadReloadReplacedByOtherNavigationDeletesManager) {
  ASSERT_TRUE(LoadTopLevelStreamGetEmbedderHost());
  TriggerOnExtensionUnloaded(kExtensionId1, UnloadedExtensionReason::DISABLE);
  ASSERT_TRUE(mime_handler_stream_manager());

  content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://other.test/"), web_contents())
      ->Start();

  EXPECT_FALSE(mime_handler_stream_manager());
}

// MimeHandlerStreamManager host privilege status should be correctly revoked
// during a pushState URL path spoofing same-document navigation.
TEST_F(MimeHandlerStreamManagerTest, HostPrivilegeBypassWithPushState) {
  content::RenderFrameHost* embedder_host = LoadStreamGetEmbedderHost(
      main_rfh(),
      GenerateSampleStreamContainer(/*container_number=*/1, /*embedded=*/true));
  ASSERT_TRUE(embedder_host);
  auto* extension_host = CreateChildRenderFrameHost(embedder_host);
  auto* content_host =
      CreateAndNavigateChild(extension_host, GURL(kOriginalUrl1));

  SetExtensionAndContentFrames(embedder_host, extension_host,
                               content_host->GetFrameTreeNodeId());
  MimeHandlerStreamManager* manager = mime_handler_stream_manager();

  content::OverrideLastCommittedOrigin(
      extension_host,
      url::Origin::Create(GURL(
          "chrome-extension://mhjfbmdgcfjbbpaeojofohoefgiehjai/index.html")));

  // Initially, both extension and content frames should have host privileges.
  EXPECT_TRUE(manager->IsExtensionHost(extension_host));
  EXPECT_TRUE(manager->IsContentHost(content_host));

  // Simulate pushState URL spoofing on the embedder host.
  auto simulator = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://original_url1/spoofed"), embedder_host);
  simulator->CommitSameDocument();

  // Spoofed URL path must revoke the privileges.
  EXPECT_FALSE(manager->IsExtensionHost(extension_host));
  EXPECT_FALSE(manager->IsContentHost(content_host));
}

// MimeHandlerStreamManager should continue to identify the extension and
// content frames during same-document fragment/hash navigations on the
// embedder host (e.g., scrolling).
TEST_F(MimeHandlerStreamManagerTest, AllowsFragmentNavigation) {
  content::RenderFrameHost* embedder_host = LoadTopLevelStreamGetEmbedderHost();
  ASSERT_TRUE(embedder_host);
  auto* extension_host = CreateChildRenderFrameHost(embedder_host);
  auto* content_host =
      CreateAndNavigateChild(extension_host, GURL(kOriginalUrl1));

  SetExtensionAndContentFrames(embedder_host, extension_host,
                               content_host->GetFrameTreeNodeId());
  MimeHandlerStreamManager* manager = mime_handler_stream_manager();

  content::OverrideLastCommittedOrigin(
      extension_host,
      url::Origin::Create(GURL(
          "chrome-extension://mhjfbmdgcfjbbpaeojofohoefgiehjai/index.html")));

  EXPECT_TRUE(manager->IsExtensionHost(extension_host));
  EXPECT_TRUE(manager->IsContentHost(content_host));

  // Simulate a fragment/hash navigation on the embedder host (e.g. scrolling
  // updates hash).
  auto simulator = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://original_url1#page=2"), embedder_host);
  simulator->CommitSameDocument();

  EXPECT_TRUE(manager->IsExtensionHost(extension_host));
  EXPECT_TRUE(manager->IsContentHost(content_host));

  EXPECT_TRUE(manager->GetStreamContainer(embedder_host));
  EXPECT_THAT(manager->GetTopLevelHandlerExtensionId(),
              testing::Optional(std::string("extension_id1")));
}

// If the extension host changes to a different host after a pushState URL path
// spoofing same-document navigation on the embedder host, the stream should
// still be deleted.
TEST_F(MimeHandlerStreamManagerTest,
       ExtensionRenderFrameHostChangedAfterPushState) {
  content::RenderFrameHost* embedder_host = LoadStreamGetEmbedderHost(
      main_rfh(),
      GenerateSampleStreamContainer(/*container_number=*/1, /*embedded=*/true));
  ASSERT_TRUE(embedder_host);
  auto* extension_host = CreateChildRenderFrameHost(embedder_host);
  auto* new_host = CreateChildRenderFrameHost(embedder_host);

  SetExtensionFrame(embedder_host, extension_host);
  MimeHandlerStreamManager* manager = mime_handler_stream_manager();

  // Simulate pushState URL spoofing on the embedder host.
  auto simulator = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://original_url1/spoofed"), embedder_host);
  simulator->CommitSameDocument();

  // Changing the extension host should delete the stream, even if the embedder
  // host's URL doesn't match the stream's original URL.
  manager->RenderFrameHostChanged(extension_host, new_host);

  // There are no remaining streams, so `MimeHandlerStreamManager` should delete
  // itself.
  EXPECT_FALSE(mime_handler_stream_manager());
}

// If the content host changes to a different host after a pushState URL path
// spoofing same-document navigation on the embedder host, the stream should
// still be deleted.
TEST_F(MimeHandlerStreamManagerTest,
       ContentRenderFrameHostChangedAfterPushState) {
  content::RenderFrameHost* embedder_host = LoadStreamGetEmbedderHost(
      main_rfh(),
      GenerateSampleStreamContainer(/*container_number=*/1, /*embedded=*/true));
  ASSERT_TRUE(embedder_host);
  auto* extension_host = CreateChildRenderFrameHost(embedder_host);
  auto* content_host =
      CreateAndNavigateChild(extension_host, GURL(kOriginalUrl1));
  auto* new_host = CreateChildRenderFrameHost(extension_host);

  SetExtensionAndContentFrames(embedder_host, extension_host,
                               content_host->GetFrameTreeNodeId());
  MimeHandlerStreamManager* manager = mime_handler_stream_manager();

  // Simulate pushState URL spoofing on the embedder host.
  auto simulator = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://original_url1/spoofed"), embedder_host);
  simulator->CommitSameDocument();

  // Changing the content host should delete the stream, even if the embedder
  // host's URL doesn't match the stream's original URL.
  manager->RenderFrameHostChanged(content_host, new_host);

  // There are no remaining streams, so `MimeHandlerStreamManager` should delete
  // itself.
  EXPECT_FALSE(mime_handler_stream_manager());
}

}  // namespace extensions::mime_handler
