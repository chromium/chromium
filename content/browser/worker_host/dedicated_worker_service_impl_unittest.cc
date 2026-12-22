// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/worker_host/dedicated_worker_service_impl.h"

#include <memory>
#include <optional>
#include <tuple>
#include <utility>

#include "base/command_line.h"
#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/strcat.h"
#include "base/test/run_until.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "components/services/storage/privileged/cpp/bucket_client_info.h"
#include "content/browser/devtools/render_frame_devtools_agent_host.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/security/cpsp/child_process_security_policy_impl.h"
#include "content/browser/site_instance_impl.h"
#include "content/browser/storage_partition_impl.h"
#include "content/browser/worker_host/dedicated_worker_host.h"
#include "content/browser/worker_host/dedicated_worker_host_factory_impl.h"
#include "content/browser/worker_host/worker_script_fetcher.h"
#include "content/common/content_navigation_policy.h"
#include "content/common/features.h"
#include "content/public/browser/back_forward_cache.h"
#include "content/public/browser/devtools_agent_host.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_utils.h"
#include "content/test/render_document_feature.h"
#include "content/test/test_render_view_host.h"
#include "content/test/test_web_contents.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/generic_pending_receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/system/message_pipe.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "net/base/isolation_info.h"
#include "net/storage_access_api/status.h"
#include "services/metrics/public/mojom/ukm_interface.mojom.h"
#include "services/network/public/cpp/constants.h"
#include "services/network/public/cpp/permissions_policy/permissions_policy_declaration.h"
#include "services/network/public/mojom/client_security_state.mojom.h"
#include "services/network/public/mojom/cross_origin_embedder_policy.mojom.h"
#include "services/network/public/mojom/parsed_headers.mojom.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/common/tokens/tokens_mojom_traits.h"
#include "third_party/blink/public/common/web_preferences/web_preferences.h"
#include "third_party/blink/public/mojom/background_sync/background_sync.mojom.h"
#include "third_party/blink/public/mojom/blob/blob_url_store.mojom.h"
#include "third_party/blink/public/mojom/browser_interface_broker.mojom.h"
#include "third_party/blink/public/mojom/loader/fetch_client_settings_object.mojom.h"
#include "third_party/blink/public/mojom/locks/lock_manager.mojom.h"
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
          network::mojom::ClientSecurityState::New(),
      std::optional<GURL> script_url_override = std::nullopt,
      const network::ParsedPermissionsPolicy& allow_parameter = {})
      : MockDedicatedWorker(worker_process_id,
                            render_frame_host_id,
                            DedicatedWorkerCreator(render_frame_host_id),
                            origin,
                            std::move(creator_client_security_state),
                            std::move(script_url_override),
                            allow_parameter) {}

  MockDedicatedWorker(ChildProcessId worker_process_id,
                      GlobalRenderFrameHostId render_frame_host_id,
                      const url::Origin& origin,
                      std::optional<GURL> script_url_override)
      : MockDedicatedWorker(worker_process_id,
                            render_frame_host_id,
                            DedicatedWorkerCreator(render_frame_host_id),
                            origin,
                            network::mojom::ClientSecurityState::New(),
                            std::move(script_url_override)) {}

  MockDedicatedWorker(
      ChildProcessId worker_process_id,
      GlobalRenderFrameHostId ancestor_render_frame_host_id,
      DedicatedWorkerCreator creator,
      const url::Origin& origin,
      network::mojom::ClientSecurityStatePtr creator_client_security_state =
          network::mojom::ClientSecurityState::New(),
      std::optional<GURL> script_url_override = std::nullopt,
      const network::ParsedPermissionsPolicy& allow_parameter = {},
      const blink::DedicatedWorkerToken& token =
          blink::DedicatedWorkerToken()) {
    // The COEP reporter is replaced by a placeholder connection. Reports are
    // ignored.
    auto* ancestor_rfh =
        RenderFrameHostImpl::FromID(ancestor_render_frame_host_id);
    coep_reporter_ = std::make_unique<CrossOriginEmbedderPolicyReporter>(
        ancestor_rfh->GetStoragePartition()->GetWeakPtr(), GURL(), std::nullopt,
        std::nullopt, base::UnguessableToken::Create(),
        net::NetworkAnonymizationKey());

    DedicatedWorkerHostFactoryImpl::Create(
        *ancestor_rfh, factory_.BindNewPipeAndPassReceiver(), worker_process_id,
        creator, ancestor_rfh->GetWeakDocumentPtr(),
        blink::StorageKey::CreateFirstParty(origin),
        origin.opaque()
            ? net::IsolationInfo::CreateTransient(/*nonce=*/std::nullopt)
            : net::IsolationInfo::CreateForInternalRequest(origin),
        std::move(creator_client_security_state), PolicyContainerPolicies(),
        coep_reporter_->GetWeakPtr(), network::GetTestNetworkRestrictionsId());

    auto fetch_client_settings_object =
        blink::mojom::FetchClientSettingsObject::New();
    fetch_client_settings_object->policy_container_policies =
        blink::mojom::PolicyContainerPolicies::New();

    const GURL script_url =
        script_url_override.value_or(origin.GetURL().Resolve("worker.js"));
    mojo::PendingRemote<blink::mojom::BlobURLToken> blob_url_token;
    if (script_url.SchemeIsBlob()) {
      std::ignore = blob_url_token.InitWithNewPipeAndPassReceiver();
    }

    factory_->CreateWorkerHostAndStartScriptLoad(
        token, script_url, network::mojom::CredentialsMode::kSameOrigin,
        std::move(fetch_client_settings_object), std::move(blob_url_token),
        receiver_.BindNewPipeAndPassRemote(), allow_parameter);
  }

  MockDedicatedWorker(
      mojo::Remote<blink::mojom::DedicatedWorkerHostFactory> factory,
      const url::Origin& origin,
      std::optional<GURL> script_url_override = std::nullopt,
      const network::ParsedPermissionsPolicy& allow_parameter = {})
      : factory_(std::move(factory)) {
    auto fetch_client_settings_object =
        blink::mojom::FetchClientSettingsObject::New();
    fetch_client_settings_object->policy_container_policies =
        blink::mojom::PolicyContainerPolicies::New();

    const GURL script_url =
        script_url_override.value_or(origin.GetURL().Resolve("worker.js"));
    mojo::PendingRemote<blink::mojom::BlobURLToken> blob_url_token;
    if (script_url.SchemeIsBlob()) {
      std::ignore = blob_url_token.InitWithNewPipeAndPassReceiver();
    }

    factory_->CreateWorkerHostAndStartScriptLoad(
        blink::DedicatedWorkerToken(), script_url,
        network::mojom::CredentialsMode::kSameOrigin,
        std::move(fetch_client_settings_object), std::move(blob_url_token),
        receiver_.BindNewPipeAndPassRemote(), allow_parameter);
  }

  ~MockDedicatedWorker() override = default;

  // Non-copyable.
  MockDedicatedWorker(const MockDedicatedWorker& other) = delete;

  mojo::Remote<blink::mojom::BrowserInterfaceBroker>&
  browser_interface_broker() {
    return browser_interface_broker_;
  }

  mojo::Remote<blink::mojom::DedicatedWorkerHost>& remote_host() {
    return remote_host_;
  }

  const blink::mojom::PolicyContainerPoliciesPtr& policy_container_policies()
      const {
    return policy_container_policies_;
  }

  mojo::AssociatedRemote<blink::mojom::PolicyContainerHost>&
  policy_container_host() {
    return policy_container_host_;
  }

  mojo::AssociatedRemote<blink::mojom::ServiceWorkerContainerHost>&
  service_worker_container_host() {
    return service_worker_container_host_;
  }

  const blink::mojom::WorkerMainScriptLoadParamsPtr& main_script_load_params()
      const {
    return main_script_load_params_;
  }

  const std::optional<url::Origin>& updated_origin() const {
    return updated_origin_;
  }
  bool script_load_failed() const { return script_load_failed_; }
  void FlushForTesting() { receiver_.FlushForTesting(); }

  // blink::mojom::DedicatedWorkerHostFactoryClient:
  void OnWorkerHostCreated(
      mojo::PendingRemote<blink::mojom::BrowserInterfaceBroker>
          browser_interface_broker,
      mojo::PendingRemote<blink::mojom::DedicatedWorkerHost> host,
      const url::Origin&,
      const blink::DevToolsWorkerToken& devtools_worker_token) override {
    browser_interface_broker_.Bind(std::move(browser_interface_broker));
    remote_host_.Bind(std::move(host));
    devtools_worker_token_ = devtools_worker_token;
  }

  // The DevTools token that the browser sent in OnWorkerHostCreated().
  const std::optional<blink::DevToolsWorkerToken>& devtools_worker_token()
      const {
    return devtools_worker_token_;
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
          dip_reporting_observer,
      const std::optional<url::Origin>& updated_origin) override {
    if (service_worker_container_info) {
      service_worker_container_host_.Bind(
          std::move(service_worker_container_info->host_remote));
    }
    main_script_load_params_ = std::move(main_script_load_params);
    policy_container_policies_ = std::move(policy_container->policies);
    policy_container_host_.Bind(std::move(policy_container->remote));
    updated_origin_ = updated_origin;
  }

  void OnScriptLoadStartFailed() override { script_load_failed_ = true; }

 private:
  std::unique_ptr<CrossOriginEmbedderPolicyReporter> coep_reporter_;
  mojo::Receiver<blink::mojom::DedicatedWorkerHostFactoryClient> receiver_{
      this};

  // Allows creating the dedicated worker host.
  mojo::Remote<blink::mojom::DedicatedWorkerHostFactory> factory_;

  mojo::Remote<blink::mojom::BrowserInterfaceBroker> browser_interface_broker_;
  mojo::Remote<blink::mojom::DedicatedWorkerHost> remote_host_;
  mojo::AssociatedRemote<blink::mojom::ServiceWorkerContainerHost>
      service_worker_container_host_;
  blink::mojom::PolicyContainerPoliciesPtr policy_container_policies_;
  blink::mojom::WorkerMainScriptLoadParamsPtr main_script_load_params_;
  mojo::AssociatedRemote<blink::mojom::PolicyContainerHost>
      policy_container_host_;
  std::optional<url::Origin> updated_origin_;
  bool script_load_failed_ = false;
  std::optional<blink::DevToolsWorkerToken> devtools_worker_token_;
};

class DedicatedWorkerServiceImplTest : public RenderViewHostImplTestHarness {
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

    PolicyContainerPolicies policies =
        WorkerScriptFetcher::ComputePolicyContainerPoliciesForTesting(
            final_response_url, main_script_load_params->response_head.get(),
            &host->creator_policies_);
    host->DidStartScriptLoad(
        WorkerScriptFetcherResult(std::move(subresource_loader_factories),
                                  std::move(main_script_load_params),
                                  std::move(policies), final_response_url));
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

  bool HasServiceWorkerHandle(DedicatedWorkerHost* host) const {
    return host->service_worker_handle_ != nullptr;
  }

  const net::IsolationInfo& GetIsolationInfo(DedicatedWorkerHost* host) const {
    return host->isolation_info_;
  }

 protected:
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

    if (on_worker_event_callback_) {
      std::move(on_worker_event_callback_).Run();
    }
  }
  void OnBeforeWorkerDestroyed(const blink::DedicatedWorkerToken& token,
                               DedicatedWorkerCreator creator) override {
    size_t removed = dedicated_worker_infos_.erase(token);
    DCHECK_EQ(removed, 1u);

    if (on_worker_event_callback_) {
      std::move(on_worker_event_callback_).Run();
    }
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

// The browser sends the DevTools token of the worker in OnWorkerHostCreated().
// That token is the ID of the DevTools agent host of the worker.
TEST_F(DedicatedWorkerServiceImplTest, DevToolsTokenSentToWorker) {
  WorkerAndHost worker_and_host = CreateWorkerAndHost();
  const blink::DevToolsWorkerToken devtools_token =
      worker_and_host.host->GetDevToolsToken();
  EXPECT_FALSE(devtools_token.value().is_empty());
  EXPECT_EQ(devtools_token, worker_and_host.worker->devtools_worker_token());

  scoped_refptr<DevToolsAgentHost> agent_host =
      DevToolsAgentHost::GetForId(devtools_token.ToString());
  ASSERT_TRUE(agent_host);
  EXPECT_EQ(DevToolsAgentHost::kTypeDedicatedWorker, agent_host->GetType());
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

  // 5. With WebPreferences::allow_file_access disabled, file_url_support should
  // be false even if file access or universal access from file URLs is allowed.
  {
    blink::web_pref::WebPreferences prefs =
        web_contents->GetOrCreateWebPreferences();
    prefs.allow_file_access_from_workers = false;
    prefs.allow_file_access_from_file_urls = true;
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
    EXPECT_FALSE(host->file_url_support());

    mock_worker = nullptr;
    observer.RunUntilWorkerEvent();
    EXPECT_TRUE(observer.dedicated_worker_infos().empty());

    prefs.allow_file_access_from_workers = true;
    prefs.allow_file_access_from_file_urls = false;
    prefs.allow_universal_access_from_file_urls = false;
    web_contents->SetWebPreferences(prefs);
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
            std::move(client_remote), /*allow_parameter=*/{});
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
      render_process_host_id, render_frame_host->GetGlobalId(), origin,
      GURL("data:text/javascript,"));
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

// Tests that DedicatedWorkerHost::DidStartScriptLoad drops the
// ServiceWorkerMainResourceHandle when the worker script response has a CSP
// sandbox directive without allow-same-origin.
TEST_F(DedicatedWorkerServiceImplTest,
       ServiceWorkerHandleDroppedWhenCSPSandboxed) {
  TestDedicatedWorkerServiceObserver observer;
  base::ScopedObservation<DedicatedWorkerService,
                          DedicatedWorkerService::Observer>
      scoped_observation(&observer);
  scoped_observation.Observe(GetDedicatedWorkerService());

  const GURL kUrl("https://example.com/");
  std::unique_ptr<TestWebContents> web_contents = CreateWebContents(kUrl);
  TestRenderFrameHost* render_frame_host = web_contents->GetPrimaryMainFrame();
  render_frame_host->SetStorageAccessApiStatus(
      net::StorageAccessApiStatus::kAccessViaAPI);
  const ChildProcessId render_process_host_id =
      render_frame_host->GetProcess()->GetID();
  const auto origin = url::Origin::Create(kUrl);
  auto mock_dedicated_worker = std::make_unique<MockDedicatedWorker>(
      render_process_host_id, render_frame_host->GetGlobalId(), origin);
  observer.RunUntilWorkerEvent();
  ASSERT_EQ(observer.dedicated_worker_infos().size(), 1u);
  const blink::DedicatedWorkerToken worker_token =
      observer.dedicated_worker_infos().begin()->first;
  DedicatedWorkerHost* host =
      GetDedicatedWorkerServiceImpl()->GetDedicatedWorkerHostFromToken(
          worker_token);
  ASSERT_TRUE(host);
  EXPECT_TRUE(HasServiceWorkerHandle(host));
  EXPECT_FALSE(host->GetWorkerStorageKey().origin().opaque());
  EXPECT_FALSE(GetIsolationInfo(host).site_for_cookies().IsNull());
  EXPECT_EQ(host->storage_access_api_status(),
            net::StorageAccessApiStatus::kAccessViaAPI);

  // Simulate receiving a worker script response with `Content-Security-Policy:
  // sandbox` (which sets `WebSandboxFlags::kOrigin`) and a valid
  // `cache_storage_side_data_writer` capability.
  auto response_head = network::mojom::URLResponseHead::New();
  response_head->parsed_headers = network::mojom::ParsedHeaders::New();
  auto csp = network::mojom::ContentSecurityPolicy::New();
  csp->self_origin = network::mojom::CSPSource::New();
  csp->header = network::mojom::ContentSecurityPolicyHeader::New();
  csp->sandbox = network::mojom::WebSandboxFlags::kOrigin;
  response_head->parsed_headers->content_security_policy.push_back(
      std::move(csp));
  std::ignore = response_head->cache_storage_side_data_writer
                    .InitWithNewPipeAndPassReceiver();

  // Verify that the service worker handle and side data writer are dropped and
  // the worker's storage key, renderer origin, isolation info, and storage
  // access status reflect an opaque origin shared with the renderer.
  DidStartScriptLoad(host, GURL("https://example.com/worker.js"),
                     std::move(response_head));
  mock_dedicated_worker->FlushForTesting();
  EXPECT_FALSE(HasServiceWorkerHandle(host));
  EXPECT_FALSE(host->GetServiceWorkerClient());
  ASSERT_TRUE(mock_dedicated_worker->main_script_load_params());
  ASSERT_TRUE(mock_dedicated_worker->main_script_load_params()->response_head);
  EXPECT_FALSE(mock_dedicated_worker->main_script_load_params()
                   ->response_head->cache_storage_side_data_writer.is_valid());
  EXPECT_TRUE(host->GetWorkerStorageKey().origin().opaque());
  EXPECT_EQ(
      origin.GetTupleOrPrecursorTupleIfOpaque(),
      host->GetWorkerStorageKey().origin().GetTupleOrPrecursorTupleIfOpaque());
  EXPECT_TRUE(host->GetWorkerStorageKey().IsThirdPartyContext());
  EXPECT_EQ(host->GetWorkerStorageKey().origin(),
            GetIsolationInfo(host).frame_origin());
  EXPECT_TRUE(GetIsolationInfo(host).site_for_cookies().IsNull());
  EXPECT_EQ(host->storage_access_api_status(),
            net::StorageAccessApiStatus::kNone);
  ASSERT_TRUE(mock_dedicated_worker->updated_origin().has_value());
  EXPECT_EQ(host->GetWorkerStorageKey().origin(),
            *mock_dedicated_worker->updated_origin());

  // Opaque-origin dedicated workers must drop `LockManager` receivers without
  // serializing an opaque `StorageKey` in `QuotaDatabase`.
  mojo::Remote<blink::mojom::LockManager> lock_manager;
  mock_dedicated_worker->browser_interface_broker()->GetInterface(
      lock_manager.BindNewPipeAndPassReceiver());
  mock_dedicated_worker->browser_interface_broker().FlushForTesting();
  lock_manager.FlushForTesting();
  EXPECT_FALSE(lock_manager.is_connected());
}

// Tests that DedicatedWorkerHost::DidStartScriptLoad() drops both the
// ServiceWorkerMainResourceHandle and the CacheStorageSideDataWriter when the
// worker's StorageKey origin is opaque (e.g. created by a sandboxed frame),
// even though the script response itself carries no CSP sandbox header.
TEST_F(DedicatedWorkerServiceImplTest,
       ServiceWorkerHandleDroppedWhenCreatorHasOpaqueOrigin) {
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
  const url::Origin opaque_origin =
      url::Origin::Create(kUrl).DeriveNewOpaqueOrigin();
  auto mock_dedicated_worker = std::make_unique<MockDedicatedWorker>(
      render_process_host_id, render_frame_host->GetGlobalId(), opaque_origin,
      GURL("https://example.com/worker.js"));
  observer.RunUntilWorkerEvent();
  ASSERT_EQ(observer.dedicated_worker_infos().size(), 1u);
  const blink::DedicatedWorkerToken worker_token =
      observer.dedicated_worker_infos().begin()->first;
  DedicatedWorkerHost* host =
      GetDedicatedWorkerServiceImpl()->GetDedicatedWorkerHostFromToken(
          worker_token);
  ASSERT_TRUE(host);

  auto response_head = network::mojom::URLResponseHead::New();
  response_head->parsed_headers = network::mojom::ParsedHeaders::New();
  std::ignore = response_head->cache_storage_side_data_writer
                    .InitWithNewPipeAndPassReceiver();

  DidStartScriptLoad(host, GURL("https://example.com/worker.js"),
                     std::move(response_head));
  EXPECT_FALSE(HasServiceWorkerHandle(host));
  EXPECT_FALSE(host->GetServiceWorkerClient());
  mock_dedicated_worker->FlushForTesting();
  ASSERT_TRUE(mock_dedicated_worker->main_script_load_params());
  ASSERT_TRUE(mock_dedicated_worker->main_script_load_params()->response_head);
  EXPECT_FALSE(mock_dedicated_worker->main_script_load_params()
                   ->response_head->cache_storage_side_data_writer.is_valid());
}

// Tests that a dedicated worker with a non-opaque origin and no CSP sandbox
// keeps both its ServiceWorkerMainResourceHandle and the
// CacheStorageSideDataWriter on its main script response.
TEST_F(DedicatedWorkerServiceImplTest,
       SideDataWriterRetainedForUnsandboxedWorker) {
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
  auto mock_dedicated_worker = std::make_unique<MockDedicatedWorker>(
      render_process_host_id, render_frame_host->GetGlobalId(), origin);
  observer.RunUntilWorkerEvent();
  ASSERT_EQ(observer.dedicated_worker_infos().size(), 1u);
  const blink::DedicatedWorkerToken worker_token =
      observer.dedicated_worker_infos().begin()->first;
  DedicatedWorkerHost* host =
      GetDedicatedWorkerServiceImpl()->GetDedicatedWorkerHostFromToken(
          worker_token);
  ASSERT_TRUE(host);

  auto response_head = network::mojom::URLResponseHead::New();
  std::ignore = response_head->cache_storage_side_data_writer
                    .InitWithNewPipeAndPassReceiver();
  DidStartScriptLoad(host, GURL("https://example.com/worker.js"),
                     std::move(response_head));
  EXPECT_TRUE(HasServiceWorkerHandle(host));
  mock_dedicated_worker->FlushForTesting();
  ASSERT_TRUE(mock_dedicated_worker->main_script_load_params());
  ASSERT_TRUE(mock_dedicated_worker->main_script_load_params()->response_head);
  EXPECT_TRUE(mock_dedicated_worker->main_script_load_params()
                  ->response_head->cache_storage_side_data_writer.is_valid());
}

// Tests that DedicatedWorkerHost::DidStartScriptLoad preserves the non-opaque
// origin when the worker script response has a CSP sandbox directive with
// allow-same-origin.
TEST_F(DedicatedWorkerServiceImplTest,
       OriginPreservedWhenCSPSandboxedAllowSameOrigin) {
  TestDedicatedWorkerServiceObserver observer;
  base::ScopedObservation<DedicatedWorkerService,
                          DedicatedWorkerService::Observer>
      scoped_observation(&observer);
  scoped_observation.Observe(GetDedicatedWorkerService());

  const GURL kUrl("https://example.com/");
  std::unique_ptr<TestWebContents> web_contents = CreateWebContents(kUrl);
  TestRenderFrameHost* render_frame_host = web_contents->GetPrimaryMainFrame();
  render_frame_host->SetStorageAccessApiStatus(
      net::StorageAccessApiStatus::kAccessViaAPI);
  const ChildProcessId render_process_host_id =
      render_frame_host->GetProcess()->GetID();
  const auto origin = url::Origin::Create(kUrl);
  auto mock_dedicated_worker = std::make_unique<MockDedicatedWorker>(
      render_process_host_id, render_frame_host->GetGlobalId(), origin);
  observer.RunUntilWorkerEvent();
  ASSERT_EQ(observer.dedicated_worker_infos().size(), 1u);
  const blink::DedicatedWorkerToken worker_token =
      observer.dedicated_worker_infos().begin()->first;
  DedicatedWorkerHost* host =
      GetDedicatedWorkerServiceImpl()->GetDedicatedWorkerHostFromToken(
          worker_token);
  ASSERT_TRUE(host);

  auto response_head = network::mojom::URLResponseHead::New();
  response_head->parsed_headers = network::mojom::ParsedHeaders::New();
  auto csp = network::mojom::ContentSecurityPolicy::New();
  csp->self_origin = network::mojom::CSPSource::New();
  csp->header = network::mojom::ContentSecurityPolicyHeader::New();
  csp->sandbox = network::mojom::WebSandboxFlags::kDownloads;
  response_head->parsed_headers->content_security_policy.push_back(
      std::move(csp));

  DidStartScriptLoad(host, GURL("https://example.com/worker.js"),
                     std::move(response_head));
  mock_dedicated_worker->FlushForTesting();
  EXPECT_TRUE(HasServiceWorkerHandle(host));
  EXPECT_FALSE(host->GetWorkerStorageKey().origin().opaque());
  EXPECT_EQ(origin, host->GetWorkerStorageKey().origin());
  EXPECT_TRUE(host->GetWorkerStorageKey().IsFirstPartyContext());
  EXPECT_FALSE(GetIsolationInfo(host).site_for_cookies().IsNull());
  EXPECT_EQ(host->storage_access_api_status(),
            net::StorageAccessApiStatus::kAccessViaAPI);
  EXPECT_FALSE(mock_dedicated_worker->updated_origin().has_value());
}

// Tests that when `kServiceWorkerDropHandleForCSPSandboxedWorker` is disabled,
// a CSP-sandboxed dedicated worker still computes its `PolicyContainerPolicies`
// while retaining its `ServiceWorkerMainResourceHandle` and allowing
// `CloneContainerHost()` / `OnExecutionReady()` without triggering a bad Mojo
// message.
TEST_F(DedicatedWorkerServiceImplTest,
       ServiceWorkerHandleRetainedWhenCSPSandboxedFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kServiceWorkerDropHandleForCSPSandboxedWorker);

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
  auto mock_dedicated_worker = std::make_unique<MockDedicatedWorker>(
      render_process_host_id, render_frame_host->GetGlobalId(), origin);
  observer.RunUntilWorkerEvent();
  ASSERT_EQ(observer.dedicated_worker_infos().size(), 1u);
  const blink::DedicatedWorkerToken worker_token =
      observer.dedicated_worker_infos().begin()->first;
  DedicatedWorkerHost* host =
      GetDedicatedWorkerServiceImpl()->GetDedicatedWorkerHostFromToken(
          worker_token);
  ASSERT_TRUE(host);
  EXPECT_TRUE(HasServiceWorkerHandle(host));

  auto response_head = network::mojom::URLResponseHead::New();
  response_head->parsed_headers = network::mojom::ParsedHeaders::New();
  auto csp = network::mojom::ContentSecurityPolicy::New();
  csp->self_origin = network::mojom::CSPSource::New();
  csp->header = network::mojom::ContentSecurityPolicyHeader::New();
  csp->sandbox = network::mojom::WebSandboxFlags::kOrigin;
  response_head->parsed_headers->content_security_policy.push_back(
      std::move(csp));

  std::ignore = response_head->cache_storage_side_data_writer
                    .InitWithNewPipeAndPassReceiver();

  DidStartScriptLoad(host, GURL("https://example.com/worker.js"),
                     std::move(response_head));
  mock_dedicated_worker->FlushForTesting();
  EXPECT_TRUE(HasServiceWorkerHandle(host));
  EXPECT_TRUE(host->GetServiceWorkerClient());
  // The side-data writer is stripped even with the kill switch disabled.
  ASSERT_TRUE(mock_dedicated_worker->main_script_load_params());
  ASSERT_TRUE(mock_dedicated_worker->main_script_load_params()->response_head);
  EXPECT_FALSE(mock_dedicated_worker->main_script_load_params()
                   ->response_head->cache_storage_side_data_writer.is_valid());
  ASSERT_TRUE(mock_dedicated_worker->policy_container_policies());
  EXPECT_EQ(network::mojom::WebSandboxFlags::kOrigin,
            mock_dedicated_worker->policy_container_policies()->sandbox_flags);

  ASSERT_TRUE(
      mock_dedicated_worker->service_worker_container_host().is_bound());
  mojo::PendingRemote<blink::mojom::ServiceWorkerContainerHost> cloned_remote;
  mock_dedicated_worker->service_worker_container_host()->CloneContainerHost(
      cloned_remote.InitWithNewPipeAndPassReceiver());
  mock_dedicated_worker->service_worker_container_host()->OnExecutionReady();
  mock_dedicated_worker->service_worker_container_host().FlushForTesting();
}

TEST_F(DedicatedWorkerServiceImplTest,
       CreateNestedDedicatedWorkerBeforeScriptLoad) {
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
  auto mock_dedicated_worker = std::make_unique<MockDedicatedWorker>(
      render_process_host_id, render_frame_host->GetGlobalId(), origin);
  observer.RunUntilWorkerEvent();
  ASSERT_EQ(observer.dedicated_worker_infos().size(), 1u);
  mock_dedicated_worker->FlushForTesting();
  ASSERT_TRUE(mock_dedicated_worker->browser_interface_broker().is_bound());

  // Attempting to create a nested dedicated worker before DidStartScriptLoad()
  // (when policy_container_host_ is null) must report a bad Mojo message rather
  // than dereferencing a null pointer.
  mojo::test::BadMessageObserver bad_message_observer;
  mojo::Remote<blink::mojom::DedicatedWorkerHostFactory> nested_factory;
  mock_dedicated_worker->browser_interface_broker()->GetInterface(
      nested_factory.BindNewPipeAndPassReceiver());
  EXPECT_EQ(base::StrCat({blink::mojom::DedicatedWorkerHostFactory::Name_,
                          " called before script load started"}),
            bad_message_observer.WaitForBadMessage());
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

  DidStartScriptLoad(state.host, GURL("https://example.com/worker.js"),
                     /*response_head=*/nullptr);
  state.worker->FlushForTesting();

  mojo::Remote<blink::mojom::WebSocketConnector> ws_connector;
  state.worker->browser_interface_broker()->GetInterface(
      ws_connector.BindNewPipeAndPassReceiver());
  state.worker->browser_interface_broker().FlushForTesting();
  ws_connector.FlushForTesting();
  EXPECT_TRUE(ws_connector.is_connected());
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

// Tests that a CSP-sandboxed dedicated worker creates nested workers with an
// opaque StorageKey origin whose precursor is the sandboxed worker's origin, so
// that nested workers cannot match the precursor origin's service workers or
// receive a CacheStorageSideDataWriter for its CacheStorage entries.
TEST_F(DedicatedWorkerServiceImplTest,
       NestedWorkerOfCSPSandboxedWorkerHasOpaqueStorageKey) {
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

  // 1. Create Worker 1 from the frame, and load its script with
  // `Content-Security-Policy: sandbox` (`WebSandboxFlags::kOrigin`).
  auto worker1 = std::make_unique<MockDedicatedWorker>(
      render_process_host_id, render_frame_host->GetGlobalId(), origin);
  observer.RunUntilWorkerEvent();
  ASSERT_EQ(observer.dedicated_worker_infos().size(), 1u);
  const blink::DedicatedWorkerToken token1 =
      observer.dedicated_worker_infos().begin()->first;
  DedicatedWorkerHost* host1 =
      GetDedicatedWorkerServiceImpl()->GetDedicatedWorkerHostFromToken(token1);
  ASSERT_TRUE(host1);
  EXPECT_FALSE(host1->GetWorkerStorageKey().origin().opaque());

  {
    auto response_head = network::mojom::URLResponseHead::New();
    response_head->parsed_headers = network::mojom::ParsedHeaders::New();
    auto csp = network::mojom::ContentSecurityPolicy::New();
    csp->self_origin = network::mojom::CSPSource::New();
    csp->header = network::mojom::ContentSecurityPolicyHeader::New();
    csp->sandbox = network::mojom::WebSandboxFlags::kOrigin;
    response_head->parsed_headers->content_security_policy.push_back(
        std::move(csp));
    DidStartScriptLoad(host1, GURL("https://example.com/worker1.js"),
                       std::move(response_head));
  }

  // 2. Worker 1 creates nested Worker 2. Its StorageKey origin must be opaque
  // with Worker 1's origin as precursor.
  mojo::Remote<blink::mojom::DedicatedWorkerHostFactory> factory2;
  host1->CreateNestedDedicatedWorker(factory2.BindNewPipeAndPassReceiver());
  auto worker2 =
      std::make_unique<MockDedicatedWorker>(std::move(factory2), origin);
  observer.RunUntilWorkerEvent();
  ASSERT_EQ(observer.dedicated_worker_infos().size(), 2u);
  const blink::DedicatedWorkerToken token2 =
      std::ranges::find_if(observer.dedicated_worker_infos(),
                           [&](const auto& pair) {
                             const auto& [token, info] = pair;
                             return token != token1;
                           })
          ->first;
  DedicatedWorkerHost* host2 =
      GetDedicatedWorkerServiceImpl()->GetDedicatedWorkerHostFromToken(token2);
  ASSERT_TRUE(host2);
  const blink::StorageKey& nested_storage_key = host2->GetWorkerStorageKey();
  EXPECT_TRUE(nested_storage_key.origin().opaque());
  EXPECT_EQ(nested_storage_key.origin().GetTupleOrPrecursorTupleIfOpaque(),
            origin.GetTupleOrPrecursorTupleIfOpaque());

  // A sibling nested worker shares the same opaque StorageKey.
  mojo::Remote<blink::mojom::DedicatedWorkerHostFactory> factory3;
  host1->CreateNestedDedicatedWorker(factory3.BindNewPipeAndPassReceiver());
  auto worker3 =
      std::make_unique<MockDedicatedWorker>(std::move(factory3), origin);
  observer.RunUntilWorkerEvent();
  ASSERT_EQ(observer.dedicated_worker_infos().size(), 3u);
  const blink::DedicatedWorkerToken token3 =
      std::ranges::find_if(observer.dedicated_worker_infos(),
                           [&](const auto& pair) {
                             const auto& [token, info] = pair;
                             return token != token1 && token != token2;
                           })
          ->first;
  DedicatedWorkerHost* host3 =
      GetDedicatedWorkerServiceImpl()->GetDedicatedWorkerHostFromToken(token3);
  ASSERT_TRUE(host3);
  EXPECT_EQ(host3->GetWorkerStorageKey(), nested_storage_key);

  // 3. Even though Worker 2's own script response is not CSP-sandboxed, its
  // opaque StorageKey origin drops the service worker handle and strips the
  // side data writer.
  auto response_head = network::mojom::URLResponseHead::New();
  std::ignore = response_head->cache_storage_side_data_writer
                    .InitWithNewPipeAndPassReceiver();
  DidStartScriptLoad(host2, GURL("https://example.com/worker2.js"),
                     std::move(response_head));
  EXPECT_FALSE(HasServiceWorkerHandle(host2));
  worker2->FlushForTesting();
  ASSERT_TRUE(worker2->main_script_load_params());
  ASSERT_TRUE(worker2->main_script_load_params()->response_head);
  EXPECT_FALSE(worker2->main_script_load_params()
                   ->response_head->cache_storage_side_data_writer.is_valid());
}

// Tests that a nested worker of a dedicated worker that is not CSP-sandboxed
// keeps its creator's StorageKey.
TEST_F(DedicatedWorkerServiceImplTest,
       NestedWorkerOfUnsandboxedWorkerKeepsStorageKey) {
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

  auto worker1 = std::make_unique<MockDedicatedWorker>(
      render_process_host_id, render_frame_host->GetGlobalId(), origin);
  observer.RunUntilWorkerEvent();
  ASSERT_EQ(observer.dedicated_worker_infos().size(), 1u);
  const blink::DedicatedWorkerToken token1 =
      observer.dedicated_worker_infos().begin()->first;
  DedicatedWorkerHost* host1 =
      GetDedicatedWorkerServiceImpl()->GetDedicatedWorkerHostFromToken(token1);
  ASSERT_TRUE(host1);
  DidStartScriptLoad(host1, GURL("https://example.com/worker1.js"),
                     /*response_head=*/nullptr);

  mojo::Remote<blink::mojom::DedicatedWorkerHostFactory> factory2;
  host1->CreateNestedDedicatedWorker(factory2.BindNewPipeAndPassReceiver());
  auto worker2 =
      std::make_unique<MockDedicatedWorker>(std::move(factory2), origin);
  observer.RunUntilWorkerEvent();
  ASSERT_EQ(observer.dedicated_worker_infos().size(), 2u);
  const blink::DedicatedWorkerToken token2 =
      std::ranges::find_if(observer.dedicated_worker_infos(),
                           [&](const auto& pair) {
                             const auto& [token, info] = pair;
                             return token != token1;
                           })
          ->first;
  DedicatedWorkerHost* host2 =
      GetDedicatedWorkerServiceImpl()->GetDedicatedWorkerHostFromToken(token2);
  ASSERT_TRUE(host2);
  EXPECT_FALSE(host2->GetWorkerStorageKey().origin().opaque());
  EXPECT_EQ(host2->GetWorkerStorageKey(), host1->GetWorkerStorageKey());
}

// Tests that nested dedicated workers loaded from local schemes inherit CSP
// sandbox flags from their parent worker (rather than their grandparent's
// policies).
TEST_F(DedicatedWorkerServiceImplTest, NestedWorkersInheritCspSandboxFlags) {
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

  // 1. Create Worker 1 from the frame, and load its script with
  // `Content-Security-Policy: sandbox` (`WebSandboxFlags::kOrigin`).
  auto worker1 = std::make_unique<MockDedicatedWorker>(
      render_process_host_id, render_frame_host->GetGlobalId(), origin);
  observer.RunUntilWorkerEvent();
  ASSERT_EQ(observer.dedicated_worker_infos().size(), 1u);
  const blink::DedicatedWorkerToken token1 =
      observer.dedicated_worker_infos().begin()->first;
  DedicatedWorkerHost* host1 =
      GetDedicatedWorkerServiceImpl()->GetDedicatedWorkerHostFromToken(token1);
  ASSERT_TRUE(host1);
  EXPECT_TRUE(HasServiceWorkerHandle(host1));

  {
    auto response_head = network::mojom::URLResponseHead::New();
    response_head->parsed_headers = network::mojom::ParsedHeaders::New();
    auto csp = network::mojom::ContentSecurityPolicy::New();
    csp->self_origin = network::mojom::CSPSource::New();
    csp->header = network::mojom::ContentSecurityPolicyHeader::New();
    csp->sandbox = network::mojom::WebSandboxFlags::kOrigin;
    response_head->parsed_headers->content_security_policy.push_back(
        std::move(csp));
    DidStartScriptLoad(host1, GURL("https://example.com/worker1.js"),
                       std::move(response_head));
    EXPECT_FALSE(HasServiceWorkerHandle(host1));
  }

  // 2. Worker 1 creates nested Worker 2, loaded from a local scheme (`blob:`)
  // without any CSP headers. Worker 2 must inherit the sandbox flags from
  // Worker 1 and drop its service worker handle.
  const GURL kNullBlobUrl2("blob:null/49146318-7a89-4041-9bcc-36e6b6eeef86");
  mojo::Remote<blink::mojom::DedicatedWorkerHostFactory> factory2;
  host1->CreateNestedDedicatedWorker(factory2.BindNewPipeAndPassReceiver());
  auto worker2 = std::make_unique<MockDedicatedWorker>(std::move(factory2),
                                                       origin, kNullBlobUrl2);
  observer.RunUntilWorkerEvent();
  ASSERT_EQ(observer.dedicated_worker_infos().size(), 2u);
  blink::DedicatedWorkerToken token2 =
      std::ranges::find_if(observer.dedicated_worker_infos(),
                           [&](const auto& pair) {
                             const auto& [token, info] = pair;
                             return token != token1;
                           })
          ->first;
  DedicatedWorkerHost* host2 =
      GetDedicatedWorkerServiceImpl()->GetDedicatedWorkerHostFromToken(token2);
  ASSERT_TRUE(host2);
  EXPECT_TRUE(HasServiceWorkerHandle(host2));

  DidStartScriptLoad(host2, kNullBlobUrl2,
                     /*response_head=*/nullptr);
  EXPECT_FALSE(HasServiceWorkerHandle(host2));

  // 3. Worker 2 creates nested Worker 3, also loaded from a local scheme
  // (`blob:`) without any CSP headers. Worker 3 must also inherit the sandbox
  // flags from Worker 1 via Worker 2 and drop its service worker handle.
  const GURL kNullBlobUrl3("blob:null/49146318-7a89-4041-9bcc-36e6b6eeef87");
  mojo::Remote<blink::mojom::DedicatedWorkerHostFactory> factory3;
  host2->CreateNestedDedicatedWorker(factory3.BindNewPipeAndPassReceiver());
  auto worker3 = std::make_unique<MockDedicatedWorker>(std::move(factory3),
                                                       origin, kNullBlobUrl3);
  observer.RunUntilWorkerEvent();
  ASSERT_EQ(observer.dedicated_worker_infos().size(), 3u);
  blink::DedicatedWorkerToken token3 =
      std::ranges::find_if(observer.dedicated_worker_infos(),
                           [&](const auto& pair) {
                             const auto& [token, info] = pair;
                             return token != token1 && token != token2;
                           })
          ->first;
  DedicatedWorkerHost* host3 =
      GetDedicatedWorkerServiceImpl()->GetDedicatedWorkerHostFromToken(token3);
  ASSERT_TRUE(host3);
  EXPECT_TRUE(HasServiceWorkerHandle(host3));

  DidStartScriptLoad(host3, kNullBlobUrl3,
                     /*response_head=*/nullptr);
  EXPECT_FALSE(HasServiceWorkerHandle(host3));
}

// Tests that updates sent over a worker's `blink::mojom::PolicyContainerHost`
// remote (`SetReferrerPolicy()` and `AddContentSecurityPolicies()`) update the
// `DedicatedWorkerHost`'s policies and flow into nested local-scheme workers.
TEST_F(DedicatedWorkerServiceImplTest,
       NestedWorkersInheritUpdatedPolicyContainerPolicies) {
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

  // 1. Create Worker 1 from the frame and start its script load.
  auto worker1 = std::make_unique<MockDedicatedWorker>(
      render_process_host_id, render_frame_host->GetGlobalId(), origin);
  observer.RunUntilWorkerEvent();
  ASSERT_EQ(observer.dedicated_worker_infos().size(), 1u);
  const blink::DedicatedWorkerToken token1 =
      observer.dedicated_worker_infos().begin()->first;
  DedicatedWorkerHost* host1 =
      GetDedicatedWorkerServiceImpl()->GetDedicatedWorkerHostFromToken(token1);
  ASSERT_TRUE(host1);

  DidStartScriptLoad(host1, GURL("https://example.com/worker1.js"),
                     /*response_head=*/nullptr);
  worker1->FlushForTesting();
  ASSERT_TRUE(worker1->policy_container_host().is_bound());
  ASSERT_TRUE(worker1->policy_container_policies());
  EXPECT_EQ(network::mojom::ReferrerPolicy::kDefault,
            worker1->policy_container_policies()->referrer_policy);
  EXPECT_TRUE(
      worker1->policy_container_policies()->content_security_policies.empty());

  // 2. Simulate the renderer updating Worker 1's PolicyContainerHost via
  // `SetReferrerPolicy()` and `AddContentSecurityPolicies()`.
  worker1->policy_container_host()->SetReferrerPolicy(
      network::mojom::ReferrerPolicy::kNever, blink::InitiatorStateToken());
  auto csp = network::mojom::ContentSecurityPolicy::New();
  csp->self_origin = network::mojom::CSPSource::New();
  csp->header = network::mojom::ContentSecurityPolicyHeader::New();
  csp->header->header_value = "default-src 'self'";
  std::vector<network::mojom::ContentSecurityPolicyPtr> csps;
  csps.push_back(std::move(csp));
  worker1->policy_container_host()->AddContentSecurityPolicies(
      std::move(csps), blink::InitiatorStateToken());
  worker1->policy_container_host().FlushForTesting();

  // 3. Worker 1 creates nested Worker 2, loaded from a local scheme (`blob:`).
  // Worker 2 must inherit the updated referrer policy and CSP from Worker 1.
  mojo::Remote<blink::mojom::DedicatedWorkerHostFactory> factory2;
  host1->CreateNestedDedicatedWorker(factory2.BindNewPipeAndPassReceiver());
  auto worker2 =
      std::make_unique<MockDedicatedWorker>(std::move(factory2), origin);
  observer.RunUntilWorkerEvent();
  ASSERT_EQ(observer.dedicated_worker_infos().size(), 2u);
  blink::DedicatedWorkerToken token2 =
      std::ranges::find_if(observer.dedicated_worker_infos(),
                           [&](const auto& pair) {
                             const auto& [token, info] = pair;
                             return token != token1;
                           })
          ->first;
  DedicatedWorkerHost* host2 =
      GetDedicatedWorkerServiceImpl()->GetDedicatedWorkerHostFromToken(token2);
  ASSERT_TRUE(host2);

  DidStartScriptLoad(host2, GURL("blob:https://example.com/worker2"),
                     /*response_head=*/nullptr);
  worker2->FlushForTesting();
  ASSERT_TRUE(worker2->policy_container_policies());
  EXPECT_EQ(network::mojom::ReferrerPolicy::kNever,
            worker2->policy_container_policies()->referrer_policy);
  ASSERT_EQ(
      1u,
      worker2->policy_container_policies()->content_security_policies.size());
  EXPECT_EQ("default-src 'self'", worker2->policy_container_policies()
                                      ->content_security_policies[0]
                                      ->header->header_value);
}

TEST_F(DedicatedWorkerServiceImplTest,
       CSPSandboxedOpaqueOriginFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      blink::features::kCSPSandboxedWorkerOpaqueOrigin);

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
  auto mock_dedicated_worker = std::make_unique<MockDedicatedWorker>(
      render_process_host_id, render_frame_host->GetGlobalId(), origin);
  observer.RunUntilWorkerEvent();
  ASSERT_EQ(observer.dedicated_worker_infos().size(), 1u);
  const blink::DedicatedWorkerToken worker_token =
      observer.dedicated_worker_infos().begin()->first;
  DedicatedWorkerHost* host =
      GetDedicatedWorkerServiceImpl()->GetDedicatedWorkerHostFromToken(
          worker_token);
  ASSERT_TRUE(host);

  auto response_head = network::mojom::URLResponseHead::New();
  response_head->parsed_headers = network::mojom::ParsedHeaders::New();
  auto csp = network::mojom::ContentSecurityPolicy::New();
  csp->self_origin = network::mojom::CSPSource::New();
  csp->header = network::mojom::ContentSecurityPolicyHeader::New();
  csp->sandbox = network::mojom::WebSandboxFlags::kOrigin;
  response_head->parsed_headers->content_security_policy.push_back(
      std::move(csp));

  DidStartScriptLoad(host, GURL("https://example.com/worker.js"),
                     std::move(response_head));
  mock_dedicated_worker->FlushForTesting();

  // With the feature disabled, the worker will inherit the origin from the
  // creator frame.
  EXPECT_FALSE(host->GetWorkerStorageKey().origin().opaque());
  EXPECT_EQ(origin, host->GetWorkerStorageKey().origin());
  EXPECT_FALSE(mock_dedicated_worker->updated_origin().has_value());
}

namespace {

void CreateWorkerWithPermissionsPolicy(
    TestRenderFrameHost* render_frame_host,
    const url::Origin& creator_origin,
    const GURL& worker_url,
    const network::ParsedPermissionsPolicy& allow_parameter,
    mojo::PendingRemote<blink::mojom::BlobURLToken> blob_url_token =
        mojo::NullRemote()) {
  auto coep_reporter = std::make_unique<CrossOriginEmbedderPolicyReporter>(
      static_cast<StoragePartitionImpl*>(
          render_frame_host->GetStoragePartition())
          ->GetWeakPtr(),
      GURL(), std::nullopt, std::nullopt, base::UnguessableToken::Create(),
      net::NetworkAnonymizationKey());

  mojo::Remote<blink::mojom::DedicatedWorkerHostFactory> factory;
  DedicatedWorkerHostFactoryImpl::Create(
      *render_frame_host, factory.BindNewPipeAndPassReceiver(),
      render_frame_host->GetProcess()->GetID(),
      render_frame_host->GetGlobalId(), render_frame_host->GetWeakDocumentPtr(),
      blink::StorageKey::CreateFirstParty(creator_origin),
      net::IsolationInfo::CreateTransient(std::nullopt),
      network::mojom::ClientSecurityState::New(), PolicyContainerPolicies(),
      coep_reporter->GetWeakPtr(), network::GetTestNetworkRestrictionsId());

  auto fetch_client_settings_object =
      blink::mojom::FetchClientSettingsObject::New();
  fetch_client_settings_object->policy_container_policies =
      blink::mojom::PolicyContainerPolicies::New();

  mojo::PendingRemote<blink::mojom::DedicatedWorkerHostFactoryClient>
      client_remote;
  std::ignore = client_remote.InitWithNewPipeAndPassReceiver();

  factory->CreateWorkerHostAndStartScriptLoad(
      blink::DedicatedWorkerToken(), worker_url,
      network::mojom::CredentialsMode::kSameOrigin,
      std::move(fetch_client_settings_object), std::move(blob_url_token),
      std::move(client_remote), allow_parameter);
  factory.FlushForTesting();
}

}  // namespace

// The renderer chooses the DedicatedWorkerToken. The browser makes a different
// token that identifies the worker to DevTools, and that token is the ID of the
// DevTools agent host of the worker. A DedicatedWorkerToken that is equal to
// the ID of a frame agent host must have no effect on the map of agent hosts.
TEST_F(DedicatedWorkerServiceImplTest, WorkerTokenIsNotDevToolsId) {
  TestDedicatedWorkerServiceObserver observer;
  base::ScopedObservation<DedicatedWorkerService,
                          DedicatedWorkerService::Observer>
      scoped_observation(&observer);
  scoped_observation.Observe(GetDedicatedWorkerService());

  const GURL kUrl("https://example.com/");
  const url::Origin kOrigin = url::Origin::Create(kUrl);
  std::unique_ptr<TestWebContents> web_contents = CreateWebContents(kUrl);
  TestRenderFrameHost* render_frame_host = web_contents->GetPrimaryMainFrame();
  const base::UnguessableToken frame_token =
      render_frame_host->GetDevToolsFrameToken();

  // Create a worker whose token is equal to the DevTools token of the frame,
  // before the frame has an agent host.
  const blink::DedicatedWorkerToken worker_token(frame_token);
  mojo::test::BadMessageObserver bad_message_observer;
  auto worker = std::make_unique<MockDedicatedWorker>(
      render_frame_host->GetProcess()->GetID(),
      render_frame_host->GetGlobalId(),
      DedicatedWorkerCreator(render_frame_host->GetGlobalId()), kOrigin,
      network::mojom::ClientSecurityState::New(),
      /*script_url_override=*/std::nullopt,
      /*allow_parameter=*/network::ParsedPermissionsPolicy(), worker_token);
  observer.RunUntilWorkerEvent();
  worker->FlushForTesting();
  EXPECT_FALSE(bad_message_observer.got_bad_message());

  DedicatedWorkerHost* host =
      GetDedicatedWorkerServiceImpl()->GetDedicatedWorkerHostFromToken(
          worker_token);
  ASSERT_TRUE(host);
  // The ID of the agent host of the worker is the DevTools token that the
  // browser made.
  scoped_refptr<DevToolsAgentHost> worker_agent_host =
      DevToolsAgentHost::GetForId(host->GetDevToolsToken().ToString());
  ASSERT_TRUE(worker_agent_host);
  EXPECT_EQ(DevToolsAgentHost::kTypeDedicatedWorker,
            worker_agent_host->GetType());

  // The browser made the DevTools token and sent it to the worker.
  EXPECT_NE(frame_token, host->GetDevToolsToken().value());
  EXPECT_EQ(host->GetDevToolsToken(), worker->devtools_worker_token());
  EXPECT_FALSE(DevToolsAgentHost::GetForId(frame_token.ToString()));

  // The frame gets its agent host with its own ID.
  scoped_refptr<DevToolsAgentHost> frame_agent_host =
      RenderFrameDevToolsAgentHost::GetOrCreateFor(
          render_frame_host->frame_tree_node());
  EXPECT_EQ(frame_token.ToString(), frame_agent_host->GetId());
  EXPECT_EQ(frame_agent_host,
            DevToolsAgentHost::GetForId(frame_token.ToString()));
  EXPECT_EQ(worker_agent_host,
            DevToolsAgentHost::GetForId(worker_agent_host->GetId()));
}

// The parent ID of the agent host of a nested worker is the ID of the agent
// host of the parent worker. It is not the DedicatedWorkerToken of the parent
// worker, which the renderer chooses.
TEST_F(DedicatedWorkerServiceImplTest, NestedWorkerDevToolsParentId) {
  TestDedicatedWorkerServiceObserver observer;
  base::ScopedObservation<DedicatedWorkerService,
                          DedicatedWorkerService::Observer>
      scoped_observation(&observer);
  scoped_observation.Observe(GetDedicatedWorkerService());

  const GURL kUrl("https://example.com/");
  const url::Origin kOrigin = url::Origin::Create(kUrl);
  std::unique_ptr<TestWebContents> web_contents = CreateWebContents(kUrl);
  TestRenderFrameHost* render_frame_host = web_contents->GetPrimaryMainFrame();

  auto worker1 = std::make_unique<MockDedicatedWorker>(
      render_frame_host->GetProcess()->GetID(),
      render_frame_host->GetGlobalId(), kOrigin);
  observer.RunUntilWorkerEvent();
  ASSERT_EQ(observer.dedicated_worker_infos().size(), 1u);
  const blink::DedicatedWorkerToken token1 =
      observer.dedicated_worker_infos().begin()->first;
  DedicatedWorkerHost* host1 =
      GetDedicatedWorkerServiceImpl()->GetDedicatedWorkerHostFromToken(token1);
  ASSERT_TRUE(host1);
  DidStartScriptLoad(host1, GURL("https://example.com/worker1.js"), nullptr);

  mojo::Remote<blink::mojom::DedicatedWorkerHostFactory> factory2;
  host1->CreateNestedDedicatedWorker(factory2.BindNewPipeAndPassReceiver());
  auto worker2 =
      std::make_unique<MockDedicatedWorker>(std::move(factory2), kOrigin);
  observer.RunUntilWorkerEvent();
  ASSERT_EQ(observer.dedicated_worker_infos().size(), 2u);
  const blink::DedicatedWorkerToken token2 =
      std::ranges::find_if(
          observer.dedicated_worker_infos(),
          [&](const auto& pair) { return pair.first != token1; })
          ->first;
  DedicatedWorkerHost* host2 =
      GetDedicatedWorkerServiceImpl()->GetDedicatedWorkerHostFromToken(token2);
  ASSERT_TRUE(host2);

  scoped_refptr<DevToolsAgentHost> agent_host1 =
      DevToolsAgentHost::GetForId(host1->GetDevToolsToken().ToString());
  scoped_refptr<DevToolsAgentHost> agent_host2 =
      DevToolsAgentHost::GetForId(host2->GetDevToolsToken().ToString());
  ASSERT_TRUE(agent_host1);
  ASSERT_TRUE(agent_host2);
  EXPECT_EQ(agent_host1->GetId(), agent_host2->GetParentId());
  EXPECT_NE(token1.value().ToString(), agent_host2->GetParentId());
}

TEST_F(DedicatedWorkerServiceImplTest,
       InvalidPermissionsPolicyTriggersBadMessage) {
  base::test::ScopedFeatureList feature_list(
      blink::features::kPermissionsPolicyForDedicatedWorkers);

  const GURL kUrl("https://example.com/");
  const GURL kWorkerUrl("https://example.com/worker.js");
  const url::Origin kOrigin = url::Origin::Create(kUrl);

  std::unique_ptr<TestWebContents> web_contents = CreateWebContents(kUrl);
  TestRenderFrameHost* render_frame_host = web_contents->GetPrimaryMainFrame();

  // Navigate with a Permissions-Policy header that disables kUsb and restricts
  // kHid to 'self', while leaving kSerial without a declared policy (enabled
  // for 'self' by default).
  network::ParsedPermissionsPolicy header_policy(2);
  header_policy[0].feature = network::mojom::PermissionsPolicyFeature::kUsb;
  header_policy[1].feature = network::mojom::PermissionsPolicyFeature::kHid;
  header_policy[1].self_if_matches = kOrigin;
  auto navigation_simulator =
      NavigationSimulator::CreateRendererInitiated(kUrl, render_frame_host);
  navigation_simulator->SetPermissionsPolicyHeader(header_policy);
  navigation_simulator->Commit();
  render_frame_host = web_contents->GetPrimaryMainFrame();

  // 1. Requesting an allowed feature (kSerial) should NOT trigger a bad
  // message.
  {
    network::ParsedPermissionsPolicy valid_policy(1);
    valid_policy[0].feature = network::mojom::PermissionsPolicyFeature::kSerial;
    valid_policy[0].self_if_matches = kOrigin;

    mojo::test::BadMessageObserver bad_message_observer;
    CreateWorkerWithPermissionsPolicy(render_frame_host, kOrigin, kWorkerUrl,
                                      valid_policy);
    EXPECT_FALSE(bad_message_observer.got_bad_message());
  }

  // 2. Requesting a feature disabled in the creator context (kUsb) MUST trigger
  // DWH_INVALID_PERMISSIONS_POLICY.
  {
    network::ParsedPermissionsPolicy disallowed_policy(1);
    disallowed_policy[0].feature =
        network::mojom::PermissionsPolicyFeature::kUsb;
    disallowed_policy[0].self_if_matches = kOrigin;

    mojo::test::BadMessageObserver bad_message_observer;
    CreateWorkerWithPermissionsPolicy(render_frame_host, kOrigin, kWorkerUrl,
                                      disallowed_policy);
    EXPECT_EQ("DWH_INVALID_PERMISSIONS_POLICY",
              bad_message_observer.WaitForBadMessage());
  }

  // 3. Explicitly disabling (`'none'`) a feature that is disabled in the
  // creator context (kUsb) should NOT trigger a bad message.
  {
    network::ParsedPermissionsPolicy disabled_policy(1);
    disabled_policy[0].feature = network::mojom::PermissionsPolicyFeature::kUsb;

    mojo::test::BadMessageObserver bad_message_observer;
    CreateWorkerWithPermissionsPolicy(render_frame_host, kOrigin, kWorkerUrl,
                                      disabled_policy);
    EXPECT_FALSE(bad_message_observer.got_bad_message());
  }

  // 4. Requesting a feature with a default allowlist of 'self' (kSerial) and no
  // declared policy in the creator context for a data: URL worker (which has an
  // opaque origin) should NOT trigger a bad message.
  {
    network::ParsedPermissionsPolicy valid_policy(1);
    valid_policy[0].feature = network::mojom::PermissionsPolicyFeature::kSerial;
    valid_policy[0].matches_opaque_src = true;

    mojo::test::BadMessageObserver bad_message_observer;
    CreateWorkerWithPermissionsPolicy(render_frame_host, kOrigin,
                                      GURL("data:text/javascript,"),
                                      valid_policy);
    EXPECT_FALSE(bad_message_observer.got_bad_message());
  }

  // 5. Requesting a feature with a declared policy of 'self' (kHid) for a
  // data: URL worker (which has an opaque origin) MUST trigger
  // DWH_INVALID_PERMISSIONS_POLICY.
  {
    network::ParsedPermissionsPolicy disallowed_policy(1);
    disallowed_policy[0].feature =
        network::mojom::PermissionsPolicyFeature::kHid;
    disallowed_policy[0].matches_opaque_src = true;

    mojo::test::BadMessageObserver bad_message_observer;
    CreateWorkerWithPermissionsPolicy(render_frame_host, kOrigin,
                                      GURL("data:text/javascript,"),
                                      disallowed_policy);
    EXPECT_EQ("DWH_INVALID_PERMISSIONS_POLICY",
              bad_message_observer.WaitForBadMessage());
  }

  // 6. Requesting a feature which is not in the creator context's feature list
  // (kNotFound) MUST trigger DWH_INVALID_PERMISSIONS_POLICY.
  {
    ASSERT_FALSE(
        render_frame_host->GetPermissionsPolicy()->GetFeatureList().contains(
            network::mojom::PermissionsPolicyFeature::kNotFound));
    network::ParsedPermissionsPolicy unknown_policy(1);
    unknown_policy[0].feature =
        network::mojom::PermissionsPolicyFeature::kNotFound;
    unknown_policy[0].self_if_matches = kOrigin;

    mojo::test::BadMessageObserver bad_message_observer;
    CreateWorkerWithPermissionsPolicy(render_frame_host, kOrigin, kWorkerUrl,
                                      unknown_policy);
    EXPECT_EQ("DWH_INVALID_PERMISSIONS_POLICY",
              bad_message_observer.WaitForBadMessage());
  }
}

TEST_F(DedicatedWorkerServiceImplTest, PermissionsPolicy) {
  base::test::ScopedFeatureList feature_list(
      blink::features::kPermissionsPolicyForDedicatedWorkers);

  TestDedicatedWorkerServiceObserver observer;
  base::ScopedObservation<DedicatedWorkerService,
                          DedicatedWorkerService::Observer>
      scoped_observation(&observer);
  scoped_observation.Observe(GetDedicatedWorkerService());

  const GURL kUrl("https://example.com/");
  const url::Origin kOrigin = url::Origin::Create(kUrl);
  std::unique_ptr<TestWebContents> web_contents = CreateWebContents(kUrl);
  TestRenderFrameHost* render_frame_host = web_contents->GetPrimaryMainFrame();
  const ChildProcessId render_process_host_id =
      render_frame_host->GetProcess()->GetID();

  // Create Worker 1 with `allow: "usb 'none'"` (disabling kUsb while kSerial
  // and kHid remain delegated by default for same-origin).
  network::ParsedPermissionsPolicy allow_parameter(1);
  allow_parameter[0].feature = network::mojom::PermissionsPolicyFeature::kUsb;

  auto worker1 = std::make_unique<MockDedicatedWorker>(
      render_process_host_id, render_frame_host->GetGlobalId(), kOrigin,
      network::mojom::ClientSecurityState::New(),
      /*script_url_override=*/std::nullopt, allow_parameter);
  observer.RunUntilWorkerEvent();
  ASSERT_EQ(observer.dedicated_worker_infos().size(), 1u);
  const blink::DedicatedWorkerToken token1 =
      observer.dedicated_worker_infos().begin()->first;
  DedicatedWorkerHost* host1 =
      GetDedicatedWorkerServiceImpl()->GetDedicatedWorkerHostFromToken(token1);
  ASSERT_TRUE(host1);

  DidStartScriptLoad(host1, GURL("https://example.com/worker1.js"),
                     /*response_head=*/nullptr);
  worker1->FlushForTesting();
  ASSERT_TRUE(worker1->remote_host().is_bound());

  // Before SetPermissionsPolicyHeader() is called, GetPermissionsPolicy() is
  // null and IsFeatureEnabled() returns false.
  EXPECT_EQ(nullptr, host1->GetPermissionsPolicy());
  EXPECT_FALSE(host1->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kSerial));

  // Send a Permissions-Policy header that disables kHid (`hid=()`), enables
  // kSerial (`serial=(self)`), and attempts to re-enable kUsb (`usb=(self)`).
  network::ParsedPermissionsPolicy header_policy(3);
  header_policy[0].feature = network::mojom::PermissionsPolicyFeature::kHid;
  header_policy[1].feature = network::mojom::PermissionsPolicyFeature::kSerial;
  header_policy[1].self_if_matches = kOrigin;
  header_policy[2].feature = network::mojom::PermissionsPolicyFeature::kUsb;
  header_policy[2].self_if_matches = kOrigin;
  worker1->remote_host()->SetPermissionsPolicyHeader(header_policy);
  worker1->remote_host().FlushForTesting();

  ASSERT_NE(nullptr, host1->GetPermissionsPolicy());
  // kSerial is enabled (delegated by default and allowed by header).
  EXPECT_TRUE(host1->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kSerial));
  // kHid is disabled by the worker's response header.
  EXPECT_FALSE(
      host1->IsFeatureEnabled(network::mojom::PermissionsPolicyFeature::kHid));
  // kUsb remains disabled by `allow_parameter` despite the response header.
  EXPECT_FALSE(
      host1->IsFeatureEnabled(network::mojom::PermissionsPolicyFeature::kUsb));

  // Nested Worker 2 created by Worker 1 inherits Worker 1's permissions policy.
  mojo::Remote<blink::mojom::DedicatedWorkerHostFactory> factory2;
  host1->CreateNestedDedicatedWorker(factory2.BindNewPipeAndPassReceiver());
  auto worker2 =
      std::make_unique<MockDedicatedWorker>(std::move(factory2), kOrigin);
  observer.RunUntilWorkerEvent();
  ASSERT_EQ(observer.dedicated_worker_infos().size(), 2u);
  blink::DedicatedWorkerToken token2 =
      std::ranges::find_if(observer.dedicated_worker_infos(),
                           [&](const auto& pair) {
                             const auto& [token, info] = pair;
                             return token != token1;
                           })
          ->first;
  DedicatedWorkerHost* host2 =
      GetDedicatedWorkerServiceImpl()->GetDedicatedWorkerHostFromToken(token2);
  ASSERT_TRUE(host2);

  DidStartScriptLoad(host2, GURL("https://example.com/worker2.js"),
                     /*response_head=*/nullptr);
  worker2->FlushForTesting();
  ASSERT_TRUE(worker2->remote_host().is_bound());
  worker2->remote_host()->SetPermissionsPolicyHeader({});
  worker2->remote_host().FlushForTesting();

  ASSERT_NE(nullptr, host2->GetPermissionsPolicy());
  EXPECT_TRUE(host2->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kSerial));
  EXPECT_FALSE(
      host2->IsFeatureEnabled(network::mojom::PermissionsPolicyFeature::kHid));
  EXPECT_FALSE(
      host2->IsFeatureEnabled(network::mojom::PermissionsPolicyFeature::kUsb));

  // Calling SetPermissionsPolicyHeader() a second time on Worker 1 must trigger
  // a bad message.
  mojo::test::BadMessageObserver bad_message_observer;
  worker1->remote_host()->SetPermissionsPolicyHeader({});
  worker1->remote_host().FlushForTesting();
  EXPECT_EQ("DWH_PERMISSIONS_POLICY_HEADER_ALREADY_SET",
            bad_message_observer.WaitForBadMessage());
}

TEST_F(DedicatedWorkerServiceImplTest,
       PermissionsPolicyUsesCreatorOriginForNonDataUrl) {
  base::test::ScopedFeatureList feature_list(
      blink::features::kPermissionsPolicyForDedicatedWorkers);

  const GURL kUrl("https://example.com/");
  const url::Origin kOrigin = url::Origin::Create(kUrl);

  std::unique_ptr<TestWebContents> web_contents = CreateWebContents(kUrl);
  TestRenderFrameHost* render_frame_host = web_contents->GetPrimaryMainFrame();

  // Navigate with `Permissions-Policy: hid=(self)`.
  network::ParsedPermissionsPolicy header_policy(1);
  header_policy[0].feature = network::mojom::PermissionsPolicyFeature::kHid;
  header_policy[0].self_if_matches = kOrigin;
  auto navigation_simulator =
      NavigationSimulator::CreateRendererInitiated(kUrl, render_frame_host);
  navigation_simulator->SetPermissionsPolicyHeader(header_policy);
  navigation_simulator->Commit();
  render_frame_host = web_contents->GetPrimaryMainFrame();

  // Because a non-data: worker runs in the creator's origin
  // (`creator_storage_key_.origin()`), delegating `kHid` must be allowed even
  // when `url::Origin::Create(script_url)` would differ (e.g. `blob:null/...`).
  network::ParsedPermissionsPolicy allow_parameter(1);
  allow_parameter[0].feature = network::mojom::PermissionsPolicyFeature::kHid;
  allow_parameter[0].self_if_matches = kOrigin;

  mojo::PendingRemote<blink::mojom::BlobURLToken> blob_url_token;
  std::ignore = blob_url_token.InitWithNewPipeAndPassReceiver();

  mojo::test::BadMessageObserver bad_message_observer;
  CreateWorkerWithPermissionsPolicy(render_frame_host, kOrigin,
                                    GURL("blob:null/1234"), allow_parameter,
                                    std::move(blob_url_token));
  EXPECT_FALSE(bad_message_observer.got_bad_message());
}

// Verifies that DedicatedWorkerHostFactoryImpl rejects cross-origin HTTP(S) and
// cross-origin blob: script URLs via OnScriptLoadStartFailed() without creating
// a DedicatedWorkerHost, while permitting same-origin and data: script URLs.
TEST_F(DedicatedWorkerServiceImplTest,
       FactoryRejectsCrossOriginScriptUrlWithoutCreatingHost) {
  TestDedicatedWorkerServiceObserver observer;
  base::ScopedObservation<DedicatedWorkerService,
                          DedicatedWorkerService::Observer>
      scoped_observation(&observer);
  scoped_observation.Observe(GetDedicatedWorkerService());

  const GURL kCreatorUrl("https://a.example.com/");
  const auto creator_origin = url::Origin::Create(kCreatorUrl);
  std::unique_ptr<TestWebContents> web_contents =
      CreateWebContents(kCreatorUrl);
  TestRenderFrameHost* rfh = web_contents->GetPrimaryMainFrame();

  // Same-site cross-origin HTTP(S) and cross-origin blob: URLs fail
  // immediately without creating a DedicatedWorkerHost.
  auto cross_http_worker = std::make_unique<MockDedicatedWorker>(
      rfh->GetProcess()->GetID(), rfh->GetGlobalId(), creator_origin,
      GURL("https://b.example.com/worker.js"));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return cross_http_worker->script_load_failed(); }));
  EXPECT_TRUE(observer.dedicated_worker_infos().empty());

  auto cross_blob_worker = std::make_unique<MockDedicatedWorker>(
      rfh->GetProcess()->GetID(), rfh->GetGlobalId(), creator_origin,
      GURL("blob:https://b.example.com/1234"));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return cross_blob_worker->script_load_failed(); }));
  EXPECT_TRUE(observer.dedicated_worker_infos().empty());

  // Same-origin and data: URLs still create a DedicatedWorkerHost.
  auto same_origin_worker = std::make_unique<MockDedicatedWorker>(
      rfh->GetProcess()->GetID(), rfh->GetGlobalId(), creator_origin);
  observer.RunUntilWorkerEvent();
  EXPECT_EQ(1u, observer.dedicated_worker_infos().size());

  auto data_worker = std::make_unique<MockDedicatedWorker>(
      rfh->GetProcess()->GetID(), rfh->GetGlobalId(), creator_origin,
      GURL("data:text/javascript,console.log('ready');"));
  observer.RunUntilWorkerEvent();
  EXPECT_EQ(2u, observer.dedicated_worker_infos().size());
}

// Tests that DedicatedWorkerHost::DidStartScriptLoad rejects a response whose
// final URL is cross-origin to the worker's non-opaque StorageKey origin (even
// when same-site so process-lock CanCommitURL checks would pass).
TEST_F(DedicatedWorkerServiceImplTest, CrossOriginFinalResponseUrlRejected) {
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
  auto mock_dedicated_worker = std::make_unique<MockDedicatedWorker>(
      render_process_host_id, render_frame_host->GetGlobalId(), origin);
  observer.RunUntilWorkerEvent();
  ASSERT_EQ(observer.dedicated_worker_infos().size(), 1u);
  const blink::DedicatedWorkerToken worker_token =
      observer.dedicated_worker_infos().begin()->first;
  DedicatedWorkerHost* host =
      GetDedicatedWorkerServiceImpl()->GetDedicatedWorkerHostFromToken(
          worker_token);
  ASSERT_TRUE(host);

  auto response_head = network::mojom::URLResponseHead::New();
  response_head->was_fetched_via_service_worker = true;
  std::ignore = response_head->cache_storage_side_data_writer
                    .InitWithNewPipeAndPassReceiver();

  DidStartScriptLoad(host, GURL("https://other.example.com/worker.js"),
                     std::move(response_head));
  mock_dedicated_worker->FlushForTesting();
  EXPECT_TRUE(mock_dedicated_worker->script_load_failed());
  EXPECT_FALSE(mock_dedicated_worker->main_script_load_params());
  EXPECT_FALSE(host->GetFinalResponseURL().has_value());
}

// Tests that a `file://` document without `--allow-file-access-from-files`
// (`file_url_support() == false`) can still load a `blob:null/<uuid>` worker
// (matching `BlobURLStoreImpl::BlobUrlIsValid`).
TEST_F(DedicatedWorkerServiceImplTest, FileCreatorAllowsNullOriginBlobWorker) {
  TestDedicatedWorkerServiceObserver observer;
  base::ScopedObservation<DedicatedWorkerService,
                          DedicatedWorkerService::Observer>
      scoped_observation(&observer);
  scoped_observation.Observe(GetDedicatedWorkerService());

  const GURL kNullBlobUrl("blob:null/49146318-7a89-4041-9bcc-36e6b6eeef86");
  const GURL kFileUrl("file:///path/to/index.html");
  std::unique_ptr<TestWebContents> file_web_contents =
      CreateWebContents(kFileUrl);
  TestRenderFrameHost* file_rfh = file_web_contents->GetPrimaryMainFrame();
  const url::Origin file_origin = url::Origin::Create(kFileUrl);
  ASSERT_FALSE(file_origin.opaque());

  auto file_worker = std::make_unique<MockDedicatedWorker>(
      file_rfh->GetProcess()->GetID(), file_rfh->GetGlobalId(), file_origin,
      kNullBlobUrl);
  observer.RunUntilWorkerEvent();
  ASSERT_EQ(observer.dedicated_worker_infos().size(), 1u);
  const blink::DedicatedWorkerToken file_token =
      observer.dedicated_worker_infos().begin()->first;
  DedicatedWorkerHost* file_host =
      GetDedicatedWorkerServiceImpl()->GetDedicatedWorkerHostFromToken(
          file_token);
  ASSERT_TRUE(file_host);
  EXPECT_FALSE(file_host->file_url_support());

  DidStartScriptLoad(file_host, kNullBlobUrl, /*response_head=*/nullptr);
  file_worker->FlushForTesting();
  EXPECT_FALSE(file_worker->script_load_failed());
  EXPECT_TRUE(file_worker->main_script_load_params());
  EXPECT_EQ(kNullBlobUrl, file_host->GetFinalResponseURL());
}

// Tests that a non-local `https://` document cannot adopt a `blob:null/<uuid>`
// worker.
TEST_F(DedicatedWorkerServiceImplTest,
       HttpsCreatorRejectsNullOriginBlobWorker) {
  TestDedicatedWorkerServiceObserver observer;
  base::ScopedObservation<DedicatedWorkerService,
                          DedicatedWorkerService::Observer>
      scoped_observation(&observer);
  scoped_observation.Observe(GetDedicatedWorkerService());

  const GURL kNullBlobUrl("blob:null/49146318-7a89-4041-9bcc-36e6b6eeef86");
  const GURL kHttpsUrl("https://example.com/");
  std::unique_ptr<TestWebContents> https_web_contents =
      CreateWebContents(kHttpsUrl);
  TestRenderFrameHost* https_rfh = https_web_contents->GetPrimaryMainFrame();
  const url::Origin https_origin = url::Origin::Create(kHttpsUrl);

  auto https_worker = std::make_unique<MockDedicatedWorker>(
      https_rfh->GetProcess()->GetID(), https_rfh->GetGlobalId(), https_origin,
      kNullBlobUrl);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return https_worker->script_load_failed(); }));
  EXPECT_TRUE(observer.dedicated_worker_infos().empty());
}

// Tests that when `kDataUrlWorkerOpaqueOrigin` is disabled, a `data:` dedicated
// worker (whose `StorageKey` remains non-opaque while `renderer_origin()` is
// opaque) propagates its opaque `renderer_origin()` to nested
// `blob:null/<uuid>` workers so their script loads continue to succeed.
TEST_F(DedicatedWorkerServiceImplTest,
       NestedNullOriginBlobWorkerFromLegacyDataWorker) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      blink::features::kDataUrlWorkerOpaqueOrigin);

  TestDedicatedWorkerServiceObserver observer;
  base::ScopedObservation<DedicatedWorkerService,
                          DedicatedWorkerService::Observer>
      scoped_observation(&observer);
  scoped_observation.Observe(GetDedicatedWorkerService());

  const GURL kPageUrl("https://example.com/");
  const GURL kDataWorkerUrl("data:text/javascript,");
  const GURL kNullBlobUrl("blob:null/49146318-7a89-4041-9bcc-36e6b6eeef86");
  std::unique_ptr<TestWebContents> web_contents = CreateWebContents(kPageUrl);
  TestRenderFrameHost* rfh = web_contents->GetPrimaryMainFrame();
  const url::Origin page_origin = url::Origin::Create(kPageUrl);

  // 1. Create a `data:` worker from the `https://example.com` document.
  auto worker1 = std::make_unique<MockDedicatedWorker>(
      rfh->GetProcess()->GetID(), rfh->GetGlobalId(), page_origin,
      kDataWorkerUrl);
  observer.RunUntilWorkerEvent();
  ASSERT_EQ(observer.dedicated_worker_infos().size(), 1u);
  const blink::DedicatedWorkerToken token1 =
      observer.dedicated_worker_infos().begin()->first;
  DedicatedWorkerHost* host1 =
      GetDedicatedWorkerServiceImpl()->GetDedicatedWorkerHostFromToken(token1);
  ASSERT_TRUE(host1);
  EXPECT_FALSE(host1->GetWorkerStorageKey().origin().opaque());
  EXPECT_TRUE(host1->renderer_origin().opaque());

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !worker1->main_script_load_params().is_null(); }));
  EXPECT_FALSE(worker1->script_load_failed());

  // 2. Spawn a nested `blob:null/<uuid>` worker from `host1` and verify it
  // inherits the opaque `renderer_origin` and succeeds.
  mojo::Remote<blink::mojom::DedicatedWorkerHostFactory> factory2;
  host1->CreateNestedDedicatedWorker(factory2.BindNewPipeAndPassReceiver());
  auto worker2 = std::make_unique<MockDedicatedWorker>(
      std::move(factory2), page_origin, kNullBlobUrl);
  observer.RunUntilWorkerEvent();
  ASSERT_EQ(observer.dedicated_worker_infos().size(), 2u);
  const blink::DedicatedWorkerToken token2 =
      std::ranges::find_if(
          observer.dedicated_worker_infos(),
          [&](const auto& pair) { return pair.first != token1; })
          ->first;
  DedicatedWorkerHost* host2 =
      GetDedicatedWorkerServiceImpl()->GetDedicatedWorkerHostFromToken(token2);
  ASSERT_TRUE(host2);
  EXPECT_FALSE(host2->GetWorkerStorageKey().origin().opaque());
  EXPECT_TRUE(host2->renderer_origin().opaque());

  DidStartScriptLoad(host2, kNullBlobUrl, /*response_head=*/nullptr);
  worker2->FlushForTesting();
  EXPECT_FALSE(worker2->script_load_failed());
  EXPECT_TRUE(worker2->main_script_load_params());
  EXPECT_EQ(kNullBlobUrl, host2->GetFinalResponseURL());
}

TEST_F(DedicatedWorkerServiceImplTest,
       BrowserInterfaceBrokerBoundWhenPermissionsPolicyHeaderSet) {
  base::test::ScopedFeatureList feature_list(
      blink::features::kPermissionsPolicyForDedicatedWorkers);

  TestDedicatedWorkerServiceObserver observer;
  base::ScopedObservation<DedicatedWorkerService,
                          DedicatedWorkerService::Observer>
      scoped_observation(&observer);
  scoped_observation.Observe(GetDedicatedWorkerService());

  const GURL kUrl("https://example.com/");
  const url::Origin kOrigin = url::Origin::Create(kUrl);
  std::unique_ptr<TestWebContents> web_contents = CreateWebContents(kUrl);
  TestRenderFrameHost* render_frame_host = web_contents->GetPrimaryMainFrame();

  auto worker = std::make_unique<MockDedicatedWorker>(
      render_frame_host->GetProcess()->GetID(),
      render_frame_host->GetGlobalId(), kOrigin);
  observer.RunUntilWorkerEvent();
  ASSERT_EQ(observer.dedicated_worker_infos().size(), 1u);

  const blink::DedicatedWorkerToken token =
      observer.dedicated_worker_infos().begin()->first;
  DedicatedWorkerHost* host =
      GetDedicatedWorkerServiceImpl()->GetDedicatedWorkerHostFromToken(token);
  ASSERT_TRUE(host);

  DidStartScriptLoad(host, GURL("https://example.com/worker.js"),
                     /*response_head=*/nullptr);
  worker->FlushForTesting();
  ASSERT_TRUE(worker->remote_host().is_bound());
  ASSERT_TRUE(worker->browser_interface_broker().is_bound());

  class MockBrowserInterfaceBroker
      : public blink::mojom::BrowserInterfaceBroker {
   public:
    MOCK_METHOD(void, GetInterface, (mojo::GenericPendingReceiver), (override));
  };

  testing::StrictMock<MockBrowserInterfaceBroker> mock_broker;
  mojo::test::ScopedSwapImplForTesting<blink::mojom::BrowserInterfaceBroker>
      swapped_broker(host->browser_interface_broker_receiver_for_testing(),
                     &mock_broker);

  // Send a GetInterface() call before SetPermissionsPolicyHeader(). Because
  // `broker_receiver_` is not bound yet, it must not be dispatched yet.
  EXPECT_FALSE(
      host->browser_interface_broker_receiver_for_testing().is_bound());
  EXPECT_CALL(mock_broker, GetInterface(testing::_)).Times(0);
  mojo::MessagePipe pipe;
  worker->browser_interface_broker()->GetInterface(
      mojo::GenericPendingReceiver("test.Interface", std::move(pipe.handle0)));
  worker->remote_host().FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&mock_broker);

  // Now send SetPermissionsPolicyHeader(). This initializes
  // `permissions_policy_` and binds `broker_receiver_`, dispatching the
  // queued GetInterface() call with the policy already in place.
  EXPECT_CALL(mock_broker, GetInterface(testing::_)).WillOnce([&] {
    EXPECT_NE(nullptr, host->GetPermissionsPolicy());
    EXPECT_TRUE(
        host->IsFeatureEnabled(network::mojom::PermissionsPolicyFeature::kUsb));
  });
  worker->remote_host()->SetPermissionsPolicyHeader({});
  worker->remote_host().FlushForTesting();
  EXPECT_TRUE(host->browser_interface_broker_receiver_for_testing().is_bound());
  worker->browser_interface_broker().FlushForTesting();
}

TEST_F(DedicatedWorkerServiceImplTest,
       BackgroundSyncPipesDisconnectedWhenWorkerDestroyed) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {blink::features::kServiceWorkerInDedicatedWorker,
       blink::features::kServiceWorkerBackgroundSyncInDedicatedWorker},
      {});

  WorkerAndHost state = CreateWorkerAndHost();
  ASSERT_TRUE(state.host);

  DidStartScriptLoad(state.host, GURL("https://example.com/worker.js"),
                     /*response_head=*/nullptr);
  state.worker->FlushForTesting();

  mojo::Remote<blink::mojom::OneShotBackgroundSyncService> one_shot_remote;
  mojo::Remote<blink::mojom::PeriodicBackgroundSyncService> periodic_remote;
  state.worker->browser_interface_broker()->GetInterface(
      one_shot_remote.BindNewPipeAndPassReceiver());
  state.worker->browser_interface_broker()->GetInterface(
      periodic_remote.BindNewPipeAndPassReceiver());
  state.worker->browser_interface_broker().FlushForTesting();
  one_shot_remote.FlushForTesting();
  periodic_remote.FlushForTesting();
  EXPECT_TRUE(one_shot_remote.is_connected());
  EXPECT_TRUE(periodic_remote.is_connected());

  // Destroying the dedicated worker tears down its DedicatedWorkerHost and
  // disconnects both Background Sync pipes.
  base::test::TestFuture<void> one_shot_disconnected;
  base::test::TestFuture<void> periodic_disconnected;
  one_shot_remote.set_disconnect_handler(one_shot_disconnected.GetCallback());
  periodic_remote.set_disconnect_handler(periodic_disconnected.GetCallback());

  state.host = nullptr;
  state.worker.reset();

  EXPECT_TRUE(one_shot_disconnected.Wait());
  EXPECT_TRUE(periodic_disconnected.Wait());
  EXPECT_FALSE(one_shot_remote.is_connected());
  EXPECT_FALSE(periodic_remote.is_connected());
}

TEST_F(DedicatedWorkerServiceImplTest, UkmRecorderFactoryNotBoundOffTheRecord) {
  const GURL kAppUrl("https://example.com/");
  const GURL kWorkerUrl("https://example.com/worker.js");
  const url::Origin origin = url::Origin::Create(kAppUrl);

  for (bool is_off_the_record : {false, true}) {
    browser_context_ = std::make_unique<TestBrowserContext>();
    browser_context_->set_is_off_the_record(is_off_the_record);
    ASSERT_EQ(browser_context_->IsOffTheRecord(), is_off_the_record);

    TestDedicatedWorkerServiceObserver observer;
    base::ScopedObservation<DedicatedWorkerService,
                            DedicatedWorkerService::Observer>
        scoped_observation(&observer);
    scoped_observation.Observe(GetDedicatedWorkerServiceImpl());

    std::unique_ptr<TestWebContents> web_contents = CreateWebContents(kAppUrl);
    TestRenderFrameHost* rfh = web_contents->GetPrimaryMainFrame();

    auto worker = std::make_unique<MockDedicatedWorker>(
        rfh->GetProcess()->GetID(), rfh->GetGlobalId(), origin);
    observer.RunUntilWorkerEvent();
    ASSERT_EQ(observer.dedicated_worker_infos().size(), 1u);
    DedicatedWorkerHost* host =
        GetDedicatedWorkerServiceImpl()->GetDedicatedWorkerHostFromToken(
            observer.dedicated_worker_infos().begin()->first);
    ASSERT_TRUE(host);

    DidStartScriptLoad(host, kWorkerUrl, /*response_head=*/nullptr);
    worker->FlushForTesting();
    ASSERT_TRUE(worker->browser_interface_broker().is_bound());

    mojo::Remote<ukm::mojom::UkmRecorderFactory> ukm_factory;
    worker->browser_interface_broker()->GetInterface(
        ukm_factory.BindNewPipeAndPassReceiver());
    worker->browser_interface_broker().FlushForTesting();
    ukm_factory.FlushForTesting();
    EXPECT_EQ(ukm_factory.is_connected(), !is_off_the_record);
    // Dropping the receiver for off-the-record must not trigger a bad-message
    // disconnection of the `BrowserInterfaceBroker`.
    EXPECT_TRUE(worker->browser_interface_broker().is_connected());
  }
}

}  // namespace content
