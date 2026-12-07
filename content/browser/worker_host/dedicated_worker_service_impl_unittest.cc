// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/worker_host/dedicated_worker_service_impl.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/command_line.h"
#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/strcat.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "components/services/storage/privileged/cpp/bucket_client_info.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/site_instance_impl.h"
#include "content/browser/storage_partition_impl.h"
#include "content/browser/worker_host/dedicated_worker_host.h"
#include "content/browser/worker_host/dedicated_worker_host_factory_impl.h"
#include "content/common/content_navigation_policy.h"
#include "content/public/browser/back_forward_cache.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_utils.h"
#include "content/test/render_document_feature.h"
#include "content/test/test_render_view_host.h"
#include "content/test/test_web_contents.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "net/base/isolation_info.h"
#include "net/storage_access_api/status.h"
#include "services/network/public/cpp/constants.h"
#include "services/network/public/mojom/client_security_state.mojom.h"
#include "services/network/public/mojom/cross_origin_embedder_policy.mojom.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/common/tokens/tokens_mojom_traits.h"
#include "third_party/blink/public/common/web_preferences/web_preferences.h"
#include "third_party/blink/public/mojom/blob/blob_url_store.mojom.h"
#include "third_party/blink/public/mojom/loader/fetch_client_settings_object.mojom.h"
#include "third_party/blink/public/mojom/service_worker/controller_service_worker.mojom.h"
#include "third_party/blink/public/mojom/service_worker/service_worker_container.mojom.h"
#include "third_party/blink/public/mojom/websockets/websocket_connector.mojom.h"
#include "third_party/blink/public/mojom/worker/dedicated_worker_host_factory.mojom.h"
#include "third_party/blink/public/mojom/worker/worker_main_script_load_params.mojom.h"
#include "url/origin.h"
#include "url/url_util.h"

namespace content {

// Mocks a dedicated worker living in a renderer process.
class MockDedicatedWorker
    : public blink::mojom::DedicatedWorkerHostFactoryClient {
 public:
  MockDedicatedWorker(
      ChildProcessId worker_process_id,
      GlobalRenderFrameHostId render_frame_host_id,
      const url::Origin& origin,
      network::mojom::ClientSecurityStatePtr creator_client_security_state =
          network::mojom::ClientSecurityState::New())
      : MockDedicatedWorker(worker_process_id,
                            render_frame_host_id,
                            DedicatedWorkerCreator(render_frame_host_id),
                            origin,
                            std::move(creator_client_security_state)) {}

  MockDedicatedWorker(
      ChildProcessId worker_process_id,
      GlobalRenderFrameHostId ancestor_render_frame_host_id,
      DedicatedWorkerCreator creator,
      const url::Origin& origin,
      network::mojom::ClientSecurityStatePtr creator_client_security_state =
          network::mojom::ClientSecurityState::New()) {
    // The COEP reporter is replaced by a placeholder connection. Reports are
    // ignored.
    auto* ancestor_rfh =
        RenderFrameHostImpl::FromID(ancestor_render_frame_host_id);
    auto coep_reporter = std::make_unique<CrossOriginEmbedderPolicyReporter>(
        ancestor_rfh->GetStoragePartition()->GetWeakPtr(), GURL(), std::nullopt,
        std::nullopt, base::UnguessableToken::Create(),
        net::NetworkAnonymizationKey());

    DedicatedWorkerHostFactoryImpl::Create(
        *ancestor_rfh, factory_.BindNewPipeAndPassReceiver(), worker_process_id,
        creator, ancestor_rfh->GetWeakDocumentPtr(),
        blink::StorageKey::CreateFirstParty(origin),
        net::IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
        std::move(creator_client_security_state), PolicyContainerPolicies(),
        coep_reporter->GetWeakPtr(), network::GetTestNetworkRestrictionsId());

    auto fetch_client_settings_object =
        blink::mojom::FetchClientSettingsObject::New();
    fetch_client_settings_object->policy_container_policies =
        blink::mojom::PolicyContainerPolicies::New();

    factory_->CreateWorkerHostAndStartScriptLoad(
        blink::DedicatedWorkerToken(),
        /*script_url=*/origin.GetURL().Resolve("worker.js"),
        network::mojom::CredentialsMode::kSameOrigin,
        std::move(fetch_client_settings_object),
        mojo::PendingRemote<blink::mojom::BlobURLToken>(),
        receiver_.BindNewPipeAndPassRemote());
  }

  ~MockDedicatedWorker() override = default;

  // Non-copyable.
  MockDedicatedWorker(const MockDedicatedWorker& other) = delete;

  // blink::mojom::DedicatedWorkerHostFactoryClient:
  void OnWorkerHostCreated(
      mojo::PendingRemote<blink::mojom::BrowserInterfaceBroker>
          browser_interface_broker,
      mojo::PendingRemote<blink::mojom::DedicatedWorkerHost>,
      const url::Origin&) override {
    browser_interface_broker_.Bind(std::move(browser_interface_broker));
  }

  void OnScriptLoadStarted(
      blink::mojom::ServiceWorkerContainerInfoForClientPtr
          service_worker_container_info,
      blink::mojom::WorkerMainScriptLoadParamsPtr main_script_load_params,
      std::unique_ptr<blink::PendingURLLoaderFactoryBundle>
          pending_subresource_loader_factory_bundle,
      mojo::PendingReceiver<blink::mojom::SubresourceLoaderUpdater>
          subresource_loader_updater,
      blink::mojom::ControllerServiceWorkerInfoPtr controller_info,
      mojo::PendingRemote<blink::mojom::BackForwardCacheControllerHost>
          back_forward_cache_controller_host,
      blink::mojom::PolicyContainerPtr policy_container,
      mojo::PendingReceiver<blink::mojom::ReportingObserver>
          coep_reporting_observer,
      mojo::PendingReceiver<blink::mojom::ReportingObserver>
          dip_reporting_observer) override {}
  void FlushForTesting() { receiver_.FlushForTesting(); }

  void OnScriptLoadStartFailed() override {}

  mojo::Remote<blink::mojom::BrowserInterfaceBroker>&
  browser_interface_broker() {
    return browser_interface_broker_;
  }

 private:
  mojo::Receiver<blink::mojom::DedicatedWorkerHostFactoryClient> receiver_{
      this};

  // Allows creating the dedicated worker host.
  mojo::Remote<blink::mojom::DedicatedWorkerHostFactory> factory_;

  mojo::Remote<blink::mojom::BrowserInterfaceBroker> browser_interface_broker_;
  mojo::Remote<blink::mojom::DedicatedWorkerHost> remote_host_;
};

class DedicatedWorkerServiceImplTest
    : public RenderViewHostImplTestHarness {
 public:
  DedicatedWorkerServiceImplTest() = default;
  ~DedicatedWorkerServiceImplTest() override = default;

  // Non-copyable.
  DedicatedWorkerServiceImplTest(const DedicatedWorkerServiceImplTest& other) =
      delete;
  DedicatedWorkerServiceImplTest& operator=(
      const DedicatedWorkerServiceImplTest& other) = delete;

  void SetUp() override {
    RenderViewHostImplTestHarness::SetUp();
    browser_context_ = std::make_unique<TestBrowserContext>();
  }

  void TearDown() override {
    browser_context_ = nullptr;
    RenderViewHostImplTestHarness::TearDown();
  }

  std::unique_ptr<TestWebContents> CreateWebContents(const GURL& url) {
    std::unique_ptr<TestWebContents> web_contents(TestWebContents::Create(
        browser_context_.get(),
        SiteInstanceImpl::Create(browser_context_.get())));
    web_contents->NavigateAndCommit(url);
    return web_contents;
  }

  DedicatedWorkerService* GetDedicatedWorkerService() const {
    return browser_context_->GetDefaultStoragePartition()
        ->GetDedicatedWorkerService();
  }

  DedicatedWorkerServiceImpl* GetDedicatedWorkerServiceImpl() const {
    return static_cast<DedicatedWorkerServiceImpl*>(
        browser_context_->GetDefaultStoragePartition()
            ->GetDedicatedWorkerService());
  }

  void DidStartScriptLoad(DedicatedWorkerHost* host,
                          const GURL& final_response_url,
                          network::mojom::URLResponseHeadPtr response_head) {
    auto main_script_load_params =
        blink::mojom::WorkerMainScriptLoadParams::New();
    if (!response_head) {
      response_head = network::mojom::URLResponseHead::New();
    }
    if (!response_head->parsed_headers) {
      response_head->parsed_headers = network::mojom::ParsedHeaders::New();
    }
    main_script_load_params->response_head = std::move(response_head);
    mojo::ScopedDataPipeProducerHandle producer_handle;
    mojo::ScopedDataPipeConsumerHandle consumer_handle;
    ASSERT_EQ(MOJO_RESULT_OK,
              mojo::CreateDataPipe(nullptr, producer_handle, consumer_handle));
    main_script_load_params->response_body = std::move(consumer_handle);
    auto subresource_loader_factories =
        std::make_unique<blink::PendingURLLoaderFactoryBundle>();

    host->DidStartScriptLoad(
        WorkerScriptFetcherResult(std::move(subresource_loader_factories),
                                  std::move(main_script_load_params),
                                  PolicyContainerPolicies(),
                                  final_response_url));
  }

  void SetScriptLoadStarted(DedicatedWorkerHost* host) {
    host->script_load_started_ = true;
  }

  void SimulateScriptLoadStartFailed(DedicatedWorkerHost* host) {
    host->DidStartScriptLoad(std::nullopt);
  }

  struct WorkerAndHost {
    std::unique_ptr<TestWebContents> web_contents;
    std::unique_ptr<MockDedicatedWorker> worker;
    raw_ptr<DedicatedWorkerHost> host = nullptr;
  };

  WorkerAndHost CreateWorkerAndHost(
      const GURL& url = GURL("https://example.com/"),
      network::mojom::ClientSecurityStatePtr creator_client_security_state =
          network::mojom::ClientSecurityState::New());

  template <typename Interface>
  void ExpectPreScriptLoadBadMessage(MockDedicatedWorker* worker) {
    mojo::test::BadMessageObserver bad_message_observer;
    mojo::Remote<Interface> remote;
    worker->browser_interface_broker()->GetInterface(
        remote.BindNewPipeAndPassReceiver());
    EXPECT_EQ(
        base::StrCat({Interface::Name_, " called before script load started"}),
        bad_message_observer.WaitForBadMessage());
  }

 private:
  std::unique_ptr<TestBrowserContext> browser_context_;
};

class TestDedicatedWorkerServiceObserver
    : public DedicatedWorkerService::Observer {
 public:
  struct DedicatedWorkerInfo {
    ChildProcessId worker_process_id;
    url::Origin origin;
    DedicatedWorkerCreator creator;

    bool operator==(const DedicatedWorkerInfo& other) const {
      return std::tie(worker_process_id, origin, creator) ==
             std::tie(other.worker_process_id, other.origin, other.creator);
    }
  };

  TestDedicatedWorkerServiceObserver() = default;
  ~TestDedicatedWorkerServiceObserver() override = default;

  // Non-copyable.
  TestDedicatedWorkerServiceObserver(
      const TestDedicatedWorkerServiceObserver& other) = delete;

  // DedicatedWorkerService::Observer:
  void OnWorkerCreated(const blink::DedicatedWorkerToken& token,
                       ChildProcessId worker_process_id,
                       const url::Origin& security_origin,
                       DedicatedWorkerCreator creator) override {
    bool inserted =
        dedicated_worker_infos_
            .emplace(token, DedicatedWorkerInfo{worker_process_id,
                                                security_origin, creator})
            .second;
    DCHECK(inserted);

    if (on_worker_event_callback_)
      std::move(on_worker_event_callback_).Run();
  }
  void OnBeforeWorkerDestroyed(const blink::DedicatedWorkerToken& token,
                               DedicatedWorkerCreator creator) override {
    size_t removed = dedicated_worker_infos_.erase(token);
    DCHECK_EQ(removed, 1u);

    if (on_worker_event_callback_)
      std::move(on_worker_event_callback_).Run();
  }
  void OnFinalResponseURLDetermined(const blink::DedicatedWorkerToken& token,
                                    const GURL& url) override {}

  void RunUntilWorkerEvent() {
    base::RunLoop run_loop;
    on_worker_event_callback_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  const base::flat_map<blink::DedicatedWorkerToken, DedicatedWorkerInfo>&
  dedicated_worker_infos() const {
    return dedicated_worker_infos_;
  }

 private:
  // Used to wait until one of OnWorkerStarted() or OnBeforeWorkerTerminated()
  // is called.
  base::OnceClosure on_worker_event_callback_;

  base::flat_map<blink::DedicatedWorkerToken, DedicatedWorkerInfo>
      dedicated_worker_infos_;
};

DedicatedWorkerServiceImplTest::WorkerAndHost
DedicatedWorkerServiceImplTest::CreateWorkerAndHost(
    const GURL& url,
    network::mojom::ClientSecurityStatePtr creator_client_security_state) {
  TestDedicatedWorkerServiceObserver observer;
  base::ScopedObservation<DedicatedWorkerService,
                          DedicatedWorkerService::Observer>
      scoped_observation(&observer);
  scoped_observation.Observe(GetDedicatedWorkerService());

  WorkerAndHost result;
  result.web_contents = CreateWebContents(url);
  TestRenderFrameHost* render_frame_host =
      result.web_contents->GetPrimaryMainFrame();
  result.worker = std::make_unique<MockDedicatedWorker>(
      render_frame_host->GetProcess()->GetID(),
      render_frame_host->GetGlobalId(), url::Origin::Create(url),
      std::move(creator_client_security_state));
  observer.RunUntilWorkerEvent();
  EXPECT_EQ(observer.dedicated_worker_infos().size(), 1u);
  const blink::DedicatedWorkerToken token =
      observer.dedicated_worker_infos().begin()->first;
  result.host =
      GetDedicatedWorkerServiceImpl()->GetDedicatedWorkerHostFromToken(token);
  EXPECT_TRUE(result.host);
  result.worker->FlushForTesting();
  return result;
}

TEST_F(DedicatedWorkerServiceImplTest, DedicatedWorkerServiceObserver) {
  // Set up the observer.
  TestDedicatedWorkerServiceObserver observer;
  base::ScopedObservation<DedicatedWorkerService,
                          DedicatedWorkerService::Observer>
      scoped_observation(&observer);
  scoped_observation.Observe(GetDedicatedWorkerService());

  const GURL kUrl("http://example.com/");
  std::unique_ptr<TestWebContents> web_contents = CreateWebContents(kUrl);
  TestRenderFrameHost* render_frame_host = web_contents->GetPrimaryMainFrame();

  // At first, there is no live dedicated worker.
  EXPECT_TRUE(observer.dedicated_worker_infos().empty());

  // Create the dedicated worker.
  const DedicatedWorkerCreator creator(render_frame_host->GetGlobalId());
  const ChildProcessId render_process_host_id =
      render_frame_host->GetProcess()->GetID();
  const auto origin = url::Origin::Create(kUrl);
  auto mock_dedicated_worker = std::make_unique<MockDedicatedWorker>(
      render_process_host_id, render_frame_host->GetGlobalId(), origin);
  observer.RunUntilWorkerEvent();

  // The service sent a OnWorkerStarted() notification.
  {
    ASSERT_EQ(observer.dedicated_worker_infos().size(), 1u);
    const auto& dedicated_worker_info =
        observer.dedicated_worker_infos().begin()->second;
    EXPECT_EQ(dedicated_worker_info.worker_process_id, render_process_host_id);
    EXPECT_EQ(dedicated_worker_info.creator, creator);
    EXPECT_EQ(dedicated_worker_info.origin, origin);
  }

  // Test EnumerateDedicatedWorkers().
  {
    TestDedicatedWorkerServiceObserver enumeration_observer;
    EXPECT_TRUE(enumeration_observer.dedicated_worker_infos().empty());

    GetDedicatedWorkerService()->EnumerateDedicatedWorkers(
        &enumeration_observer);

    ASSERT_EQ(enumeration_observer.dedicated_worker_infos().size(), 1u);
    const auto& dedicated_worker_info =
        enumeration_observer.dedicated_worker_infos().begin()->second;
    EXPECT_EQ(dedicated_worker_info.worker_process_id, render_process_host_id);
    EXPECT_EQ(dedicated_worker_info.creator, creator);
    EXPECT_EQ(dedicated_worker_info.origin, origin);
  }

  // Delete the dedicated worker.
  mock_dedicated_worker = nullptr;
  observer.RunUntilWorkerEvent();

  // The service sent a OnBeforeWorkerTerminated() notification.
  EXPECT_TRUE(observer.dedicated_worker_infos().empty());
}

TEST_F(DedicatedWorkerServiceImplTest, FileUrlSupportInheritance) {
  TestDedicatedWorkerServiceObserver observer;
  base::ScopedObservation<DedicatedWorkerService,
                          DedicatedWorkerService::Observer>
      scoped_observation(&observer);
  scoped_observation.Observe(GetDedicatedWorkerService());

  const GURL kFileUrl("file:///path/to/page.html");
  const auto origin = url::Origin::Create(kFileUrl);
  std::unique_ptr<TestWebContents> web_contents = CreateWebContents(kFileUrl);
  TestRenderFrameHost* rfh = web_contents->GetPrimaryMainFrame();

  // 1. Without switch or web preferences, file_url_support should be false.
  {
    auto mock_worker = std::make_unique<MockDedicatedWorker>(
        rfh->GetProcess()->GetID(), rfh->GetGlobalId(), origin);
    observer.RunUntilWorkerEvent();

    ASSERT_EQ(observer.dedicated_worker_infos().size(), 1u);
    blink::DedicatedWorkerToken token =
        observer.dedicated_worker_infos().begin()->first;
    DedicatedWorkerHost* host =
        GetDedicatedWorkerServiceImpl()->GetDedicatedWorkerHostFromToken(token);
    ASSERT_TRUE(host);
    EXPECT_FALSE(host->file_url_support());

    mock_worker = nullptr;
    observer.RunUntilWorkerEvent();
    EXPECT_TRUE(observer.dedicated_worker_infos().empty());
  }

  // 2. With WebPreferences::allow_file_access_from_file_urls, file_url_support
  // should be true.
  {
    blink::web_pref::WebPreferences prefs =
        web_contents->GetOrCreateWebPreferences();
    prefs.allow_file_access_from_file_urls = true;
    web_contents->SetWebPreferences(prefs);

    auto mock_worker = std::make_unique<MockDedicatedWorker>(
        rfh->GetProcess()->GetID(), rfh->GetGlobalId(), origin);
    observer.RunUntilWorkerEvent();

    ASSERT_EQ(observer.dedicated_worker_infos().size(), 1u);
    blink::DedicatedWorkerToken token =
        observer.dedicated_worker_infos().begin()->first;
    DedicatedWorkerHost* host =
        GetDedicatedWorkerServiceImpl()->GetDedicatedWorkerHostFromToken(token);
    ASSERT_TRUE(host);
    EXPECT_TRUE(host->file_url_support());

    mock_worker = nullptr;
    observer.RunUntilWorkerEvent();
    EXPECT_TRUE(observer.dedicated_worker_infos().empty());

    prefs.allow_file_access_from_file_urls = false;
    web_contents->SetWebPreferences(prefs);
  }

  // 3. With WebPreferences::allow_universal_access_from_file_urls,
  // file_url_support should be true.
  {
    blink::web_pref::WebPreferences prefs =
        web_contents->GetOrCreateWebPreferences();
    prefs.allow_universal_access_from_file_urls = true;
    web_contents->SetWebPreferences(prefs);

    auto mock_worker = std::make_unique<MockDedicatedWorker>(
        rfh->GetProcess()->GetID(), rfh->GetGlobalId(), origin);
    observer.RunUntilWorkerEvent();

    ASSERT_EQ(observer.dedicated_worker_infos().size(), 1u);
    blink::DedicatedWorkerToken token =
        observer.dedicated_worker_infos().begin()->first;
    DedicatedWorkerHost* host =
        GetDedicatedWorkerServiceImpl()->GetDedicatedWorkerHostFromToken(token);
    ASSERT_TRUE(host);
    EXPECT_TRUE(host->file_url_support());

    mock_worker = nullptr;
    observer.RunUntilWorkerEvent();
    EXPECT_TRUE(observer.dedicated_worker_infos().empty());

    prefs.allow_universal_access_from_file_urls = false;
    web_contents->SetWebPreferences(prefs);
  }

  // 4. With switches::kAllowFileAccessFromFiles, file_url_support should be
  // true.
  {
    base::test::ScopedCommandLine scoped_command_line;
    scoped_command_line.GetProcessCommandLine()->AppendSwitch(
        switches::kAllowFileAccessFromFiles);

    auto mock_worker = std::make_unique<MockDedicatedWorker>(
        rfh->GetProcess()->GetID(), rfh->GetGlobalId(), origin);
    observer.RunUntilWorkerEvent();

    ASSERT_EQ(observer.dedicated_worker_infos().size(), 1u);
    blink::DedicatedWorkerToken token =
        observer.dedicated_worker_infos().begin()->first;
    DedicatedWorkerHost* host =
        GetDedicatedWorkerServiceImpl()->GetDedicatedWorkerHostFromToken(token);
    ASSERT_TRUE(host);
    EXPECT_TRUE(host->file_url_support());

    mock_worker = nullptr;
    observer.RunUntilWorkerEvent();
    EXPECT_TRUE(observer.dedicated_worker_infos().empty());
  }
}

class DedicatedWorkerHostNavigationTest
    : public DedicatedWorkerServiceImplTest {
 public:
  DedicatedWorkerHostNavigationTest() {
    // Allow same-site navigations to reuse the RenderFrameHost so that the
    // ancestor frame id can resolve to a different document.
    InitAndEnableRenderDocumentFeature(
        &feature_list_,
        GetRenderDocumentLevelName(RenderDocumentLevel::kCrashedFrame));
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(DedicatedWorkerHostNavigationTest,
       AncestorLookupAfterSameSiteNavigation) {
  TestDedicatedWorkerServiceObserver observer;
  base::ScopedObservation<DedicatedWorkerService,
                          DedicatedWorkerService::Observer>
      scoped_observation(&observer);
  scoped_observation.Observe(GetDedicatedWorkerService());

  const GURL kUrlA("http://example.com/a.html");
  std::unique_ptr<TestWebContents> web_contents = CreateWebContents(kUrlA);
  RenderFrameHostImpl* render_frame_host = web_contents->GetPrimaryMainFrame();
  const blink::DocumentToken creator_document_token =
      render_frame_host->GetDocumentToken();

  // Create a dedicated worker for the current document.
  auto mock_dedicated_worker = std::make_unique<MockDedicatedWorker>(
      render_frame_host->GetProcess()->GetID(),
      render_frame_host->GetGlobalId(), url::Origin::Create(kUrlA));
  observer.RunUntilWorkerEvent();
  ASSERT_EQ(observer.dedicated_worker_infos().size(), 1u);
  const blink::DedicatedWorkerToken worker_token =
      observer.dedicated_worker_infos().begin()->first;
  DedicatedWorkerHost* host =
      static_cast<DedicatedWorkerServiceImpl*>(GetDedicatedWorkerService())
          ->GetDedicatedWorkerHostFromToken(worker_token);
  ASSERT_TRUE(host);
  EXPECT_EQ(host->GetAncestorRenderFrameHost(), render_frame_host);
  EXPECT_EQ(host->GetBucketClientInfo().document_token, creator_document_token);

  // Commit a same-site navigation that reuses the RenderFrameHost so that it
  // hosts a different document.
  DisableProactiveBrowsingInstanceSwapFor(render_frame_host);
  const GURL kUrlB("http://example.com/b.html");
  NavigationSimulator::NavigateAndCommitFromDocument(kUrlB, render_frame_host);
  ASSERT_EQ(web_contents->GetPrimaryMainFrame(), render_frame_host);
  ASSERT_NE(render_frame_host->GetDocumentToken(), creator_document_token);
  ASSERT_TRUE(
      static_cast<DedicatedWorkerServiceImpl*>(GetDedicatedWorkerService())
          ->GetDedicatedWorkerHostFromToken(worker_token));

  // The worker host must not resolve its ancestor to the document that
  // replaced its creator.
  EXPECT_FALSE(host->GetAncestorRenderFrameHost());
  EXPECT_NE(host->GetBucketClientInfo().document_token,
            render_frame_host->GetDocumentToken());

  mock_dedicated_worker = nullptr;
  observer.RunUntilWorkerEvent();
}

class DedicatedWorkerHostFactoryImplTest
    : public RenderViewHostImplTestHarness {
 public:
  void SetUp() override { RenderViewHostImplTestHarness::SetUp(); }
};

TEST_F(DedicatedWorkerHostFactoryImplTest,
       FactoryResetOnCrossDocumentNavigation) {
  // Disable back/forward cache so the previous document is destroyed on
  // navigation rather than being preserved.
  web_contents()->GetController().GetBackForwardCache().DisableForTesting(
      BackForwardCache::TEST_REQUIRES_NO_CACHING);

  const GURL kUrlA("http://a.example.com/");
  const GURL kUrlB("http://b.example.com/");

  NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(), kUrlA);

  mojo::Remote<blink::mojom::DedicatedWorkerHostFactory> factory;
  static_cast<RenderFrameHostImpl*>(web_contents()->GetPrimaryMainFrame())
      ->CreateDedicatedWorkerHostFactory(factory.BindNewPipeAndPassReceiver());
  factory.FlushForTesting();
  ASSERT_TRUE(factory.is_connected());

  NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(), kUrlB);
  factory.FlushForTesting();
  EXPECT_FALSE(factory.is_connected());
}

TEST_F(DedicatedWorkerHostFactoryImplTest, CrossOriginScriptOriginCheck) {
  url::ScopedSchemeRegistryForTests scoped_registry;
  url::AddStandardScheme("isolated-app", url::SCHEME_WITH_HOST);
  url::AddStandardScheme("chrome-extension", url::SCHEME_WITH_HOST);

  const GURL kIwaAppA(
      "isolated-app://"
      "aerugqztij5biu7uk3mi3no76snn7762675v7vsyof772itbv7id2yyd");
  const url::Origin kIwaOriginA = url::Origin::Create(kIwaAppA);
  const GURL kIwaAppB(
      "isolated-app://"
      "berugqztij5biu7uk3mi3no76snn7762675v7vsyof772itbv7id2yyd");

  const GURL kExtAppA(
      "chrome-extension://"
      "aerugqztij5biu7uk3mi3no76snn7762675v7vsyof772itbv7id2yyd");
  const url::Origin kExtOriginA = url::Origin::Create(kExtAppA);

  NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(), kIwaAppA);
  RenderFrameHost* creator_rfh = web_contents()->GetPrimaryMainFrame();

  auto create_factory =
      [&](mojo::Remote<blink::mojom::DedicatedWorkerHostFactory>& factory,
          const url::Origin& creator_origin) {
        auto coep_reporter =
            std::make_unique<CrossOriginEmbedderPolicyReporter>(
                static_cast<StoragePartitionImpl*>(
                    creator_rfh->GetStoragePartition())
                    ->GetWeakPtr(),
                GURL(), std::nullopt, std::nullopt,
                base::UnguessableToken::Create(),
                net::NetworkAnonymizationKey());

        DedicatedWorkerHostFactoryImpl::Create(
            *creator_rfh, factory.BindNewPipeAndPassReceiver(),
            creator_rfh->GetProcess()->GetID(),
            static_cast<RenderFrameHostImpl*>(creator_rfh)->GetGlobalId(),
            static_cast<RenderFrameHostImpl*>(creator_rfh)
                ->GetWeakDocumentPtr(),
            blink::StorageKey::CreateFirstParty(creator_origin),
            net::IsolationInfo::CreateTransient(std::nullopt),
            network::mojom::ClientSecurityState::New(),
            PolicyContainerPolicies(), coep_reporter->GetWeakPtr(),
            network::GetTestNetworkRestrictionsId());
      };

  auto start_script_load =
      [](mojo::Remote<blink::mojom::DedicatedWorkerHostFactory>& factory,
         const GURL& script_url) {
        auto fetch_client_settings_object =
            blink::mojom::FetchClientSettingsObject::New();
        fetch_client_settings_object->policy_container_policies =
            blink::mojom::PolicyContainerPolicies::New();

        mojo::PendingRemote<blink::mojom::DedicatedWorkerHostFactoryClient>
            client_remote;
        std::ignore = client_remote.InitWithNewPipeAndPassReceiver();

        factory->CreateWorkerHostAndStartScriptLoad(
            blink::DedicatedWorkerToken(), script_url,
            network::mojom::CredentialsMode::kSameOrigin,
            std::move(fetch_client_settings_object),
            mojo::PendingRemote<blink::mojom::BlobURLToken>(),
            std::move(client_remote));
      };

  // Flag OFF: Cross-origin script URL should NOT cause a bad message.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(
        features::kEnforceDedicatedWorkerSameOriginCheck);

    mojo::Remote<blink::mojom::DedicatedWorkerHostFactory> factory;
    create_factory(factory, kIwaOriginA);

    mojo::test::BadMessageObserver bad_message_observer;
    start_script_load(factory, kIwaAppB);
    factory.FlushForTesting();

    EXPECT_FALSE(bad_message_observer.got_bad_message());
  }

  // Flag ON: Cross-origin script URL for IWA should cause a bad message.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(
        features::kEnforceDedicatedWorkerSameOriginCheck);

    mojo::Remote<blink::mojom::DedicatedWorkerHostFactory> factory;
    create_factory(factory, kIwaOriginA);

    mojo::test::BadMessageObserver bad_message_observer;
    start_script_load(factory, kIwaAppB);
    factory.FlushForTesting();

    EXPECT_EQ("DWH_INVALID_SCRIPT_URL_ORIGIN",
              bad_message_observer.WaitForBadMessage());
  }

  // Flag ON: Cross-origin script URL for Extensions should cause a bad message.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(
        features::kEnforceDedicatedWorkerSameOriginCheck);

    mojo::Remote<blink::mojom::DedicatedWorkerHostFactory> factory;
    create_factory(factory, kExtOriginA);

    mojo::test::BadMessageObserver bad_message_observer;
    // Cross-origin load (even to https) should be blocked for extensions now.
    start_script_load(factory, GURL("https://example.com/worker.js"));
    factory.FlushForTesting();

    EXPECT_EQ("DWH_INVALID_SCRIPT_URL_ORIGIN",
              bad_message_observer.WaitForBadMessage());
  }

  // Flag ON: Same-origin script URL should NOT cause a bad message.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(
        features::kEnforceDedicatedWorkerSameOriginCheck);

    mojo::Remote<blink::mojom::DedicatedWorkerHostFactory> factory;
    create_factory(factory, kIwaOriginA);

    mojo::test::BadMessageObserver bad_message_observer;
    start_script_load(factory, kIwaAppA);
    factory.FlushForTesting();

    EXPECT_FALSE(bad_message_observer.got_bad_message());
  }

  // Flag ON: Data URL script should NOT cause a bad message (exceptions are
  // allowed).
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(
        features::kEnforceDedicatedWorkerSameOriginCheck);

    mojo::Remote<blink::mojom::DedicatedWorkerHostFactory> factory;
    create_factory(factory, kIwaOriginA);

    mojo::test::BadMessageObserver bad_message_observer;
    start_script_load(factory, GURL("data:text/javascript,console.log('hi')"));
    factory.FlushForTesting();

    EXPECT_FALSE(bad_message_observer.got_bad_message());
  }

  // Flag ON: Opaque origin creator should NOT be blocked for same-site-ish
  // URLs, to avoid breaking sandboxed iframes etc. (unless it's an IWA/Ext).
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(
        features::kEnforceDedicatedWorkerSameOriginCheck);

    const GURL kOpaqueUrl("data:text/html,<html></html>");
    const url::Origin kOpaqueOrigin = url::Origin::Create(kOpaqueUrl);
    EXPECT_TRUE(kOpaqueOrigin.opaque());

    NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                      kOpaqueUrl);
    RenderFrameHost* opaque_rfh = web_contents()->GetPrimaryMainFrame();

    auto create_opaque_factory =
        [&](mojo::Remote<blink::mojom::DedicatedWorkerHostFactory>& factory) {
          auto coep_reporter =
              std::make_unique<CrossOriginEmbedderPolicyReporter>(
                  static_cast<StoragePartitionImpl*>(
                      opaque_rfh->GetStoragePartition())
                      ->GetWeakPtr(),
                  GURL(), std::nullopt, std::nullopt,
                  base::UnguessableToken::Create(),
                  net::NetworkAnonymizationKey());

          DedicatedWorkerHostFactoryImpl::Create(
              *opaque_rfh, factory.BindNewPipeAndPassReceiver(),
              opaque_rfh->GetProcess()->GetID(),
              static_cast<RenderFrameHostImpl*>(opaque_rfh)->GetGlobalId(),
              static_cast<RenderFrameHostImpl*>(opaque_rfh)
                  ->GetWeakDocumentPtr(),
              blink::StorageKey::CreateFirstParty(kOpaqueOrigin),
              net::IsolationInfo::CreateTransient(std::nullopt),
              network::mojom::ClientSecurityState::New(),
              PolicyContainerPolicies(), coep_reporter->GetWeakPtr(),
              /*network_restrictions_id=*/
              network::GetTestNetworkRestrictionsId());
        };

    mojo::Remote<blink::mojom::DedicatedWorkerHostFactory> factory;
    create_opaque_factory(factory);

    mojo::test::BadMessageObserver bad_message_observer;
    // Attempt to load a script that would normally be same-origin to the
    // precursor (https://example.com). This should be allowed because
    // neither side is an IWA or Extension.
    start_script_load(factory, GURL("https://example.com/worker.js"));
    factory.FlushForTesting();

    EXPECT_FALSE(bad_message_observer.got_bad_message());
  }
}

TEST_F(DedicatedWorkerServiceImplTest,
       StorageAccessApiStatusInheritedFromAncestorFrame) {
  TestDedicatedWorkerServiceObserver observer;
  base::ScopedObservation<DedicatedWorkerService,
                          DedicatedWorkerService::Observer>
      scoped_observation(&observer);
  scoped_observation.Observe(GetDedicatedWorkerService());

  const GURL kUrl("https://example.com/");
  std::unique_ptr<TestWebContents> web_contents = CreateWebContents(kUrl);
  TestRenderFrameHost* render_frame_host = web_contents->GetPrimaryMainFrame();

  const ChildProcessId render_process_host_id =
      render_frame_host->GetProcess()->GetID();
  const auto origin = url::Origin::Create(kUrl);

  // 1. Worker created when frame does not have storage access.
  auto worker1 = std::make_unique<MockDedicatedWorker>(
      render_process_host_id, render_frame_host->GetGlobalId(), origin);
  observer.RunUntilWorkerEvent();
  ASSERT_EQ(observer.dedicated_worker_infos().size(), 1u);
  const blink::DedicatedWorkerToken token1 =
      observer.dedicated_worker_infos().begin()->first;
  DedicatedWorkerHost* host1 =
      GetDedicatedWorkerServiceImpl()->GetDedicatedWorkerHostFromToken(token1);
  ASSERT_TRUE(host1);
  EXPECT_EQ(host1->storage_access_api_status(),
            net::StorageAccessApiStatus::kNone);

  // 2. Grant storage access to the ancestor frame.
  render_frame_host->SetStorageAccessApiStatus(
      net::StorageAccessApiStatus::kAccessViaAPI);
  ASSERT_EQ(render_frame_host->GetStorageAccessApiStatus(),
            net::StorageAccessApiStatus::kAccessViaAPI);

  // 3. Worker created after frame was granted storage access.
  auto worker2 = std::make_unique<MockDedicatedWorker>(
      render_process_host_id, render_frame_host->GetGlobalId(), origin);
  observer.RunUntilWorkerEvent();
  ASSERT_EQ(observer.dedicated_worker_infos().size(), 2u);
  blink::DedicatedWorkerToken token2;
  for (const auto& [token, info] : observer.dedicated_worker_infos()) {
    if (token != token1) {
      token2 = token;
      break;
    }
  }
  DedicatedWorkerHost* host2 =
      GetDedicatedWorkerServiceImpl()->GetDedicatedWorkerHostFromToken(token2);
  ASSERT_TRUE(host2);
  EXPECT_EQ(host2->storage_access_api_status(),
            net::StorageAccessApiStatus::kAccessViaAPI);
}

// Tests that DedicatedWorkerHost::CreateBlobUrlStoreProvider successfully binds
// the BlobURLStore receiver when the worker has a standard non-opaque origin.
TEST_F(DedicatedWorkerServiceImplTest, CreateBlobUrlStoreProvider) {
  TestDedicatedWorkerServiceObserver observer;
  base::ScopedObservation<DedicatedWorkerService,
                          DedicatedWorkerService::Observer>
      scoped_observation(&observer);
  scoped_observation.Observe(GetDedicatedWorkerService());

  const GURL kUrl("http://example.com/");
  std::unique_ptr<TestWebContents> web_contents = CreateWebContents(kUrl);
  TestRenderFrameHost* render_frame_host = web_contents->GetPrimaryMainFrame();
  const ChildProcessId render_process_host_id =
      render_frame_host->GetProcess()->GetID();
  const auto origin = url::Origin::Create(kUrl);
  auto mock_dedicated_worker = std::make_unique<MockDedicatedWorker>(
      render_process_host_id, render_frame_host->GetGlobalId(), origin);
  observer.RunUntilWorkerEvent();
  EXPECT_EQ(observer.dedicated_worker_infos().size(), 1u);
  if (observer.dedicated_worker_infos().empty()) {
    return;
  }
  const blink::DedicatedWorkerToken worker_token =
      observer.dedicated_worker_infos().begin()->first;
  DedicatedWorkerHost* host =
      static_cast<DedicatedWorkerServiceImpl*>(GetDedicatedWorkerService())
          ->GetDedicatedWorkerHostFromToken(worker_token);
  EXPECT_TRUE(host);
  if (!host) {
    return;
  }

  // Verify that the worker host can create a BlobURLStore provider.
  mojo::Remote<blink::mojom::BlobURLStore> remote;
  host->CreateBlobUrlStoreProvider(remote.BindNewPipeAndPassReceiver());
  EXPECT_TRUE(remote.is_bound());
}

// Tests that DedicatedWorkerHost::CreateBlobUrlStoreProvider successfully binds
// the BlobURLStore receiver when the worker has an opaque origin (e.g. data:
// URL workers).
TEST_F(DedicatedWorkerServiceImplTest, CreateBlobUrlStoreProviderOpaqueOrigin) {
  TestDedicatedWorkerServiceObserver observer;
  base::ScopedObservation<DedicatedWorkerService,
                          DedicatedWorkerService::Observer>
      scoped_observation(&observer);
  scoped_observation.Observe(GetDedicatedWorkerService());

  const GURL kUrl("http://example.com/");
  std::unique_ptr<TestWebContents> web_contents = CreateWebContents(kUrl);
  TestRenderFrameHost* render_frame_host = web_contents->GetPrimaryMainFrame();
  const ChildProcessId render_process_host_id =
      render_frame_host->GetProcess()->GetID();
  const auto origin = url::Origin();
  auto mock_dedicated_worker = std::make_unique<MockDedicatedWorker>(
      render_process_host_id, render_frame_host->GetGlobalId(), origin);
  observer.RunUntilWorkerEvent();
  EXPECT_EQ(observer.dedicated_worker_infos().size(), 1u);
  if (observer.dedicated_worker_infos().empty()) {
    return;
  }
  const blink::DedicatedWorkerToken worker_token =
      observer.dedicated_worker_infos().begin()->first;
  DedicatedWorkerHost* host =
      static_cast<DedicatedWorkerServiceImpl*>(GetDedicatedWorkerService())
          ->GetDedicatedWorkerHostFromToken(worker_token);
  EXPECT_TRUE(host);
  if (!host) {
    return;
  }

  // Verify that the worker host with an opaque origin can create a
  // BlobURLStore provider.
  mojo::Remote<blink::mojom::BlobURLStore> remote;
  host->CreateBlobUrlStoreProvider(remote.BindNewPipeAndPassReceiver());
  EXPECT_TRUE(remote.is_bound());
}
TEST_F(DedicatedWorkerServiceImplTest, BindersRejectedBeforeScriptLoad) {
  WorkerAndHost state = CreateWorkerAndHost();
  ASSERT_TRUE(state.worker->browser_interface_broker().is_bound());
  ExpectPreScriptLoadBadMessage<blink::mojom::WebSocketConnector>(
      state.worker.get());
}

TEST_F(DedicatedWorkerServiceImplTest, BindersAllowedAfterScriptLoad) {
  WorkerAndHost state = CreateWorkerAndHost();
  ASSERT_TRUE(state.host);

  SetScriptLoadStarted(state.host);

  mojo::Remote<blink::mojom::BlobURLStore> blob_url_store;
  state.worker->browser_interface_broker()->GetInterface(
      blob_url_store.BindNewPipeAndPassReceiver());
  state.worker->browser_interface_broker().FlushForTesting();
  blob_url_store.FlushForTesting();
  EXPECT_TRUE(blob_url_store.is_connected());
}

TEST_F(DedicatedWorkerServiceImplTest,
       BindersRejectedAfterScriptLoadStartFailed) {
  WorkerAndHost state = CreateWorkerAndHost();
  ASSERT_TRUE(state.host);

  SimulateScriptLoadStartFailed(state.host);
  state.worker->FlushForTesting();

  EXPECT_TRUE(state.worker->browser_interface_broker().is_connected());
  ExpectPreScriptLoadBadMessage<blink::mojom::WebSocketConnector>(
      state.worker.get());
}

TEST_F(DedicatedWorkerServiceImplTest, BindersRejectedAfterCoepCheckFailure) {
  auto creator_security_state = network::mojom::ClientSecurityState::New();
  creator_security_state->cross_origin_embedder_policy.value =
      network::mojom::CrossOriginEmbedderPolicyValue::kRequireCorp;

  WorkerAndHost state = CreateWorkerAndHost(GURL("https://example.com/"),
                                            std::move(creator_security_state));
  ASSERT_TRUE(state.host);

  // Worker response has COEP: kNone while creator has kRequireCorp, so
  // CheckCOEP() fails after `policy_container_host_` is populated and invokes
  // ScriptLoadStartFailed().
  DidStartScriptLoad(state.host, GURL("https://example.com/worker.js"),
                     /*response_head=*/nullptr);
  state.worker->FlushForTesting();

  EXPECT_TRUE(state.worker->browser_interface_broker().is_connected());
  ExpectPreScriptLoadBadMessage<blink::mojom::WebSocketConnector>(
      state.worker.get());
}

TEST_F(DedicatedWorkerServiceImplTest,
       BindersKillswitchAllowsOtherBindersButEnforcesNestedFactory) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kVerifyScriptLoadStartedForDedicatedWorkerBinders);

  WorkerAndHost state = CreateWorkerAndHost();
  ASSERT_TRUE(state.worker->browser_interface_broker().is_bound());

  // Non-factory binders are permitted when the killswitch is disabled.
  mojo::Remote<blink::mojom::BlobURLStore> blob_url_store;
  state.worker->browser_interface_broker()->GetInterface(
      blob_url_store.BindNewPipeAndPassReceiver());
  state.worker->browser_interface_broker().FlushForTesting();
  blob_url_store.FlushForTesting();
  EXPECT_TRUE(blob_url_store.is_connected());

  // DedicatedWorkerHostFactory remains enforced even with the killswitch off.
  ExpectPreScriptLoadBadMessage<blink::mojom::DedicatedWorkerHostFactory>(
      state.worker.get());
}

}  // namespace content
