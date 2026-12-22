// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/worker_host/shared_worker_host.h"

#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>

#include "base/functional/callback_helpers.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/unguessable_token.h"
#include "build/build_config.h"
#include "content/browser/navigation_subresource_loader_params.h"
#include "content/browser/process_lock.h"
#include "content/browser/renderer_host/render_process_host_impl.h"
#include "content/browser/security/cpsp/child_process_security_policy_impl.h"
#include "content/browser/service_worker/embedded_worker_test_helper.h"
#include "content/browser/service_worker/service_worker_context_core.h"
#include "content/browser/service_worker/service_worker_main_resource_handle.h"
#include "content/browser/site_instance_impl.h"
#include "content/browser/storage_partition_impl.h"
#include "content/browser/worker_host/mock_shared_worker.h"
#include "content/browser/worker_host/shared_worker_connector_impl.h"
#include "content/browser/worker_host/shared_worker_service_impl.h"
#include "content/browser/worker_host/worker_script_fetcher.h"
#include "content/browser/worker_host/worker_util.h"
#include "content/common/features.h"
#include "content/public/browser/shared_worker_instance.h"
#include "content/public/browser/site_isolation_policy.h"
#include "content/public/common/content_client.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_content_browser_client.h"
#include "content/public/test/test_utils.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/bindings/self_owned_receiver.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "net/base/schemeful_site.h"
#include "net/cookies/cookie_partition_key.h"
#include "net/cookies/site_for_cookies.h"
#include "services/metrics/public/mojom/ukm_interface.mojom.h"
#include "services/network/public/cpp/cross_origin_embedder_policy.h"
#include "services/network/public/cpp/features.h"
#include "services/network/public/cpp/not_implemented_url_loader_factory.h"
#include "services/network/public/cpp/permissions_policy/permissions_policy_declaration.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "services/network/public/mojom/parsed_headers.mojom.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom-shared.h"
#include "services/network/test/client_security_state_builder.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/messaging/message_port_channel.h"
#include "third_party/blink/public/common/messaging/message_port_descriptor.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/mojom/blob/blob_url_store.mojom.h"
#include "third_party/blink/public/mojom/browser_interface_broker.mojom.h"
#include "third_party/blink/public/mojom/locks/lock_manager.mojom.h"
#include "third_party/blink/public/mojom/worker/shared_worker_exception_details.mojom.h"
#include "url/origin.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "base/logging.h"
#include "base/test/mock_log.h"
#include "base/time/time.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

using blink::MessagePortChannel;

namespace content {

class SharedWorkerHostTest : public testing::Test {
 public:
  const GURL kSiteUrl{"http://www.example.com/"};
  const GURL kWorkerUrl{"http://www.example.com/w.js"};

  void SetUp() override {
    helper_ = std::make_unique<EmbeddedWorkerTestHelper>(base::FilePath());
    RenderProcessHostImpl::set_render_process_host_factory_for_testing(
        &mock_render_process_host_factory_);
    site_instance_ =
        SiteInstanceImpl::CreateForTesting(&browser_context_, kWorkerUrl);
    RenderProcessHost* rph = site_instance_->GetOrCreateProcessForTesting();

    std::vector<std::unique_ptr<MockRenderProcessHost>>* processes =
        mock_render_process_host_factory_.GetProcesses();
    ASSERT_EQ(processes->size(), 1u);
    mock_render_process_host_ = processes->at(0).get();
    ASSERT_EQ(rph, mock_render_process_host_);
    ASSERT_TRUE(mock_render_process_host_->Init());
  }

  SharedWorkerHostTest()
      : SharedWorkerHostTest(base::test::TaskEnvironment::TimeSource::DEFAULT) {
  }

  SharedWorkerHostTest(const SharedWorkerHostTest&) = delete;
  SharedWorkerHostTest& operator=(const SharedWorkerHostTest&) = delete;

  base::WeakPtr<SharedWorkerHost> CreateHost() {
    return CreateHostWithExtendedLifetime(/*extended_lifetime=*/false);
  }

  base::WeakPtr<SharedWorkerHost> CreateHostWithExtendedLifetime(
      bool extended_lifetime) {
    return CreateHostWithParams(blink::mojom::SharedWorkerSameSiteCookies::kAll,
                                extended_lifetime);
  }

  base::WeakPtr<SharedWorkerHost> CreateHostWithSameSiteCookies(
      blink::mojom::SharedWorkerSameSiteCookies same_site_cookies) {
    return CreateHostWithParams(same_site_cookies, /*extended_lifetime=*/false);
  }

  base::WeakPtr<SharedWorkerHost> CreateHostWithParams(
      blink::mojom::SharedWorkerSameSiteCookies same_site_cookies,
      bool extended_lifetime,
      PolicyContainerPolicies creator_policies = PolicyContainerPolicies(),
      std::optional<GURL> script_url_override = std::nullopt,
      std::optional<url::Origin> creator_origin_override = std::nullopt,
      net::StorageAccessApiStatus storage_access_api_status =
          net::StorageAccessApiStatus::kNone) {
    const GURL script_url = script_url_override.value_or(kWorkerUrl);
    blink::StorageKey creator_storage_key = blink::StorageKey::CreateFirstParty(
        creator_origin_override.value_or(url::Origin::Create(kWorkerUrl)));
    bool is_opaque_origin_enabled = base::FeatureList::IsEnabled(
        blink::features::kDataUrlWorkerOpaqueOrigin);
    blink::StorageKey worker_storage_key = CalculateWorkerStorageKey(
        script_url, creator_storage_key, is_opaque_origin_enabled);
    url::Origin renderer_origin = CalculateWorkerRendererOrigin(
        script_url, worker_storage_key, is_opaque_origin_enabled);
    SharedWorkerInstance instance(
        script_url, blink::mojom::ScriptType::kClassic,
        network::mojom::CredentialsMode::kSameOrigin, "name",
        creator_storage_key, worker_storage_key, renderer_origin,
        blink::mojom::SharedWorkerCreationContextType::kSecure,
        same_site_cookies, extended_lifetime,
        network::PermissionsPolicyFeaturesBitset());
    auto host = std::make_unique<SharedWorkerHost>(
        &service_, instance, site_instance_,
        std::vector<network::mojom::ContentSecurityPolicyPtr>(),
        base::MakeRefCounted<PolicyContainerHost>(std::move(creator_policies)),
        storage_access_api_status);
    auto weak_host = host->AsWeakPtr();
    service_.worker_hosts_.insert(std::move(host));
    return weak_host;
  }

  void StartWorker(
      SharedWorkerHost* host,
      mojo::PendingRemote<blink::mojom::SharedWorkerFactory> factory,
      const GURL& final_response_url = GURL(),
      network::mojom::URLResponseHeadPtr response_head =
          network::mojom::URLResponseHead::New()) {
    auto main_script_load_params =
        blink::mojom::WorkerMainScriptLoadParams::New();
    if (!response_head->parsed_headers) {
      response_head->parsed_headers = network::mojom::ParsedHeaders::New();
    }
    main_script_load_params->response_head = std::move(response_head);
    mojo::ScopedDataPipeProducerHandle producer_handle;
    mojo::ScopedDataPipeConsumerHandle consumer_handle;
    MojoResult rv =
        mojo::CreateDataPipe(nullptr, producer_handle, consumer_handle);
    ASSERT_EQ(MOJO_RESULT_OK, rv);
    main_script_load_params->response_body = std::move(consumer_handle);
    auto subresource_loader_factories =
        std::make_unique<blink::PendingURLLoaderFactoryBundle>();

    SubresourceLoaderParams subresource_loader_params =
        SubresourceLoaderParams();
    mojo::PendingRemote<network::mojom::URLLoaderFactory>
        loader_factory_remote =
            network::NotImplementedURLLoaderFactory::Create();

    // Set up for service worker.
    auto service_worker_handle =
        std::make_unique<ServiceWorkerMainResourceHandle>(
            helper_->context_wrapper(), base::DoNothing(),
            /*fetch_event_client_id=*/"");
    service_worker_handle->set_service_worker_client(
        helper_->context()
            ->service_worker_client_owner()
            .CreateServiceWorkerClientForWorker(
                mock_render_process_host_->GetID(),
                ServiceWorkerClientInfo(host->token())),
        net::IsolationInfo());
    host->SetServiceWorkerHandle(std::move(service_worker_handle));

    TestContentBrowserClient client;
    PolicyContainerPolicies policies =
        WorkerScriptFetcher::ComputePolicyContainerPoliciesForTesting(
            final_response_url, main_script_load_params->response_head.get(),
            &host->creator_policies());
    host->Start(
        std::move(factory),
        blink::mojom::FetchClientSettingsObject::New(
            []() {
              auto policies = blink::mojom::PolicyContainerPolicies::New();
              policies->referrer_policy =
                  network::mojom::ReferrerPolicy::kDefault;
              return policies;
            }(),
            /*outgoing_referrer=*/GURL(),
            blink::mojom::InsecureRequestsPolicy::kDoNotUpgrade),
        /*outside_settings_reporter=*/mojo::NullRemote(), &client,
        WorkerScriptFetcherResult(std::move(subresource_loader_factories),
                                  std::move(main_script_load_params),
                                  std::move(policies), final_response_url));
  }

  MessagePortChannel AddClient(
      SharedWorkerHost* host,
      mojo::PendingRemote<blink::mojom::SharedWorkerClient> client) {
    GlobalRenderFrameHostId dummy_render_frame_host_id(
        mock_render_process_host_->GetID(), 22);

    blink::MessagePortDescriptorPair port_pair;
    MessagePortChannel local_port(port_pair.TakePort0());
    MessagePortChannel remote_port(port_pair.TakePort1());
    host->AddClient(std::move(client), dummy_render_frame_host_id,
                    std::move(remote_port));
    return local_port;
  }

  bool HasServiceWorkerHandle(SharedWorkerHost* host) const {
    return host->service_worker_handle_ != nullptr;
  }

  void RunNormalTest(bool extended_lifetime) {
    base::WeakPtr<SharedWorkerHost> host = CreateHostWithExtendedLifetime(
        /*extended_lifetime=*/extended_lifetime);

    // Start the worker.
    mojo::PendingRemote<blink::mojom::SharedWorkerFactory> factory;
    MockSharedWorkerFactory factory_impl(
        factory.InitWithNewPipeAndPassReceiver());
    StartWorker(host.get(), std::move(factory));

    // Add the initiating client.
    MockSharedWorkerClient client;
    mojo::PendingRemote<blink::mojom::SharedWorkerClient> remote_client;
    client.Bind(remote_client.InitWithNewPipeAndPassReceiver());
    MessagePortChannel local_port =
        AddClient(host.get(), std::move(remote_client));
    base::RunLoop().RunUntilIdle();

    // The factory should have gotten the CreateSharedWorker message.
    mojo::Remote<blink::mojom::SharedWorkerHost> worker_host;
    mojo::PendingReceiver<blink::mojom::SharedWorker> worker_receiver;
    EXPECT_TRUE(factory_impl.CheckReceivedCreateSharedWorker(
        host->instance().url(), host->instance().name(),
        host->content_security_policies(), &worker_host, &worker_receiver));
    {
      MockSharedWorker worker(std::move(worker_receiver));
      base::RunLoop().RunUntilIdle();

      // The worker and client should have gotten initial messages.
      int connection_request_id;
      MessagePortChannel port;
      EXPECT_TRUE(worker.CheckReceivedConnect(&connection_request_id, &port));
      EXPECT_TRUE(client.CheckReceivedOnCreated());
      // Simulate events the shared worker would send.

      // Create message pipes. We may need to keep |devtools_agent_receiver| and
      // |devtools_agent_host_remote| if we want not to invoke connection error
      // handlers.
      mojo::PendingRemote<blink::mojom::DevToolsAgent> devtools_agent_remote;
      mojo::PendingReceiver<blink::mojom::DevToolsAgent>
          devtools_agent_receiver =
              devtools_agent_remote.InitWithNewPipeAndPassReceiver();
      mojo::PendingRemote<blink::mojom::DevToolsAgentHost>
          devtools_agent_host_remote;
      worker_host->OnReadyForInspection(
          std::move(devtools_agent_remote),
          devtools_agent_host_remote.InitWithNewPipeAndPassReceiver());

      worker_host->OnConnected(connection_request_id);
      base::RunLoop().RunUntilIdle();

      // The client should be connected.
      EXPECT_TRUE(client.CheckReceivedOnConnected({
          blink::mojom::WebFeature::kCoepNoneSharedWorker,
      }));

      client.Close();
      base::RunLoop().RunUntilIdle();
      if (extended_lifetime) {
        // Close the client. The host should detect that there are no clients
        // left but the worker keeps on running due to the extended_lifetime`
        // option.
        EXPECT_FALSE(worker.CheckReceivedTerminate());
      } else {
        // Close the client. The host should detect that there are no clients
        // left and ask the worker to terminate.
        EXPECT_TRUE(worker.CheckReceivedTerminate());
      }

      // Simulate the worker terminating by breaking the Mojo connection when
      // |worker| goes out of scope. `OnWorkerConnectionLost()` should be
      // kicked.
    }
    base::RunLoop().RunUntilIdle();

    // The host should have self-destructed.
    EXPECT_FALSE(host);
  }

 protected:
  explicit SharedWorkerHostTest(
      base::test::TaskEnvironment::TimeSource time_source,
      bool is_off_the_record = false)
      : task_environment_(time_source),
        service_(static_cast<StoragePartitionImpl*>(
                     InitBrowserContext(is_off_the_record)
                         .GetDefaultStoragePartition()),
                 /*service_worker_context=*/nullptr) {}

  // `is_off_the_record` must be set before `GetDefaultStoragePartition()` and
  // `SetUp()` create `StoragePartitionConfig`s (`CHECK(...in_memory())`).
  TestBrowserContext& InitBrowserContext(bool is_off_the_record) {
    browser_context_.set_is_off_the_record(is_off_the_record);
    return browser_context_;
  }

  BrowserTaskEnvironment task_environment_;
  TestBrowserContext browser_context_;
  MockRenderProcessHostFactory mock_render_process_host_factory_;
  raw_ptr<MockRenderProcessHost> mock_render_process_host_;

  std::unique_ptr<EmbeddedWorkerTestHelper> helper_;
  scoped_refptr<SiteInstanceImpl> site_instance_;

  SharedWorkerServiceImpl service_;
};

TEST_F(SharedWorkerHostTest, Normal) {
  RunNormalTest(/*extended_lifetime=*/false);
}

TEST_F(SharedWorkerHostTest, NormalWithExtendedLifetime) {
  RunNormalTest(/*extended_lifetime=*/true);
}

TEST_F(SharedWorkerHostTest, TerminateBeforeStarting) {
  base::WeakPtr<SharedWorkerHost> host = CreateHost();

  // Add a client.
  MockSharedWorkerClient client;
  mojo::PendingRemote<blink::mojom::SharedWorkerClient> remote_client;
  client.Bind(remote_client.InitWithNewPipeAndPassReceiver());
  MessagePortChannel local_port =
      AddClient(host.get(), std::move(remote_client));
  base::RunLoop().RunUntilIdle();

  // Terminate the host before starting.
  service_.DestroyHost(host.get());
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(host);

  // The client should be told startup failed.
  EXPECT_TRUE(client.CheckReceivedOnScriptLoadFailed());
}

TEST_F(SharedWorkerHostTest, TerminateAfterStarting) {
  base::WeakPtr<SharedWorkerHost> host = CreateHost();

  // Create the factory.
  mojo::PendingRemote<blink::mojom::SharedWorkerFactory> factory;
  MockSharedWorkerFactory factory_impl(
      factory.InitWithNewPipeAndPassReceiver());
  // Start the worker.
  StartWorker(host.get(), std::move(factory));

  // Add a client.
  MockSharedWorkerClient client;
  mojo::PendingRemote<blink::mojom::SharedWorkerClient> remote_client;
  client.Bind(remote_client.InitWithNewPipeAndPassReceiver());
  MessagePortChannel local_port =
      AddClient(host.get(), std::move(remote_client));
  base::RunLoop().RunUntilIdle();

  {
    mojo::Remote<blink::mojom::SharedWorkerHost> worker_host;
    mojo::PendingReceiver<blink::mojom::SharedWorker> worker_receiver;
    EXPECT_TRUE(factory_impl.CheckReceivedCreateSharedWorker(
        host->instance().url(), host->instance().name(),
        host->content_security_policies(), &worker_host, &worker_receiver));
    MockSharedWorker worker(std::move(worker_receiver));

    // Terminate after starting.
    service_.DestroyHost(host.get());
    base::RunLoop().RunUntilIdle();

    EXPECT_TRUE(worker.CheckReceivedTerminate());
    // We simulate the worker terminating by breaking the Mojo connection when
    // it goes out of scope.
  }

  // Simulate the worker in the renderer terminating.
  base::RunLoop().RunUntilIdle();

  // The client should not have been told startup failed.
  EXPECT_FALSE(client.CheckReceivedOnScriptLoadFailed());
  // The host should no longer exist.
  EXPECT_FALSE(host);
}

TEST_F(SharedWorkerHostTest, OnContextClosed) {
  base::WeakPtr<SharedWorkerHost> host = CreateHost();

  // Start the worker.
  mojo::PendingRemote<blink::mojom::SharedWorkerFactory> factory;
  MockSharedWorkerFactory factory_impl(
      factory.InitWithNewPipeAndPassReceiver());
  StartWorker(host.get(), std::move(factory));

  // Add a client.
  MockSharedWorkerClient client;
  mojo::PendingRemote<blink::mojom::SharedWorkerClient> remote_client;
  client.Bind(remote_client.InitWithNewPipeAndPassReceiver());
  MessagePortChannel local_port =
      AddClient(host.get(), std::move(remote_client));
  base::RunLoop().RunUntilIdle();

  {
    mojo::Remote<blink::mojom::SharedWorkerHost> worker_host;
    mojo::PendingReceiver<blink::mojom::SharedWorker> worker_receiver;
    EXPECT_TRUE(factory_impl.CheckReceivedCreateSharedWorker(
        host->instance().url(), host->instance().name(),
        host->content_security_policies(), &worker_host, &worker_receiver));
    MockSharedWorker worker(std::move(worker_receiver));

    // Simulate the worker calling OnContextClosed().
    worker_host->OnContextClosed();
    base::RunLoop().RunUntilIdle();

    // Close the client. The host should detect that there are no clients left
    // and terminate the worker.
    client.Close();
    base::RunLoop().RunUntilIdle();
    EXPECT_TRUE(worker.CheckReceivedTerminate());

    // Simulate the worker terminating by breaking the Mojo connection when
    // |worker| goes out of scope.
  }
  base::RunLoop().RunUntilIdle();

  // The host should no longer exist.
  EXPECT_FALSE(host);
}

TEST_F(SharedWorkerHostTest, CreateNetworkFactoryParamsForSubresources) {
  base::WeakPtr<SharedWorkerHost> host = CreateHost();

  // Start the worker.
  mojo::PendingRemote<blink::mojom::SharedWorkerFactory> factory;
  MockSharedWorkerFactory factory_impl(
      factory.InitWithNewPipeAndPassReceiver());
  StartWorker(host.get(), std::move(factory));

  network::mojom::URLLoaderFactoryParamsPtr params =
      host->CreateNetworkFactoryParamsForSubresources();
  EXPECT_EQ(host->GetWorkerStorageKey().origin(),
            params->isolation_info.frame_origin());
  EXPECT_FALSE(params->isolation_info.nonce().has_value());
  EXPECT_TRUE(
      params->isolation_info.site_for_cookies().IsFirstParty(kWorkerUrl));
  EXPECT_EQ(params->isolation_info.GetNetworkIsolationPartition(),
            net::NetworkIsolationPartition::kGeneral);
  EXPECT_EQ(net::CookiePartitionKey::FromNetworkIsolationKey(
                params->isolation_info.network_isolation_key(),
                params->isolation_info.site_for_cookies(),
                net::SchemefulSite(kWorkerUrl),
                /*main_frame_navigation=*/false),
            net::CookiePartitionKey::FromWire(
                net::SchemefulSite(kWorkerUrl),
                net::CookiePartitionKey::AncestorChainBit::kSameSite));
}

TEST_F(SharedWorkerHostTest,
       CreateNetworkFactoryParamsForSubresources_CrossSiteCookieRestrictions) {
  // Create a SharedWorkerHost with a first-party storage key and
  // SharedWorkerSameSiteCookies::kNone (e.g. created in a third-party context
  // via the Storage Access API or with `sameSiteCookies: 'none'`).
  base::WeakPtr<SharedWorkerHost> host = CreateHostWithSameSiteCookies(
      blink::mojom::SharedWorkerSameSiteCookies::kNone);

  // Start the worker.
  mojo::PendingRemote<blink::mojom::SharedWorkerFactory> factory;
  MockSharedWorkerFactory factory_impl(
      factory.InitWithNewPipeAndPassReceiver());
  StartWorker(host.get(), std::move(factory));

  network::mojom::URLLoaderFactoryParamsPtr params =
      host->CreateNetworkFactoryParamsForSubresources();
  EXPECT_EQ(host->GetWorkerStorageKey().origin(),
            params->isolation_info.top_frame_origin());
  EXPECT_EQ(host->GetWorkerStorageKey().origin(),
            params->isolation_info.frame_origin());
  // SiteForCookies must be null so that subresource requests do not derive a
  // first-party (kSameSite) CHIPS cookie partition key.
  EXPECT_TRUE(params->isolation_info.site_for_cookies().IsNull());
  EXPECT_EQ(params->isolation_info.GetNetworkIsolationPartition(),
            net::NetworkIsolationPartition::kSharedWorkerSameSiteCookiesNone);
  EXPECT_EQ(net::CookiePartitionKey::FromNetworkIsolationKey(
                params->isolation_info.network_isolation_key(),
                params->isolation_info.site_for_cookies(),
                net::SchemefulSite(kWorkerUrl),
                /*main_frame_navigation=*/false),
            net::CookiePartitionKey::FromWire(
                net::SchemefulSite(kWorkerUrl),
                net::CookiePartitionKey::AncestorChainBit::kCrossSite));
}

TEST_F(SharedWorkerHostTest, CreateBlobUrlStoreProvider) {
  base::WeakPtr<SharedWorkerHost> host = CreateHost();
  mojo::Remote<blink::mojom::BlobURLStore> remote;
  host->CreateBlobUrlStoreProvider(remote.BindNewPipeAndPassReceiver());
  EXPECT_TRUE(remote.is_bound());
}

TEST_F(SharedWorkerHostTest, CreateBlobUrlStoreProviderOpaqueOrigin) {
  const GURL kDataWorkerUrl("data:text/javascript,");
  blink::StorageKey creator_storage_key =
      blink::StorageKey::CreateFirstParty(url::Origin());
  blink::StorageKey worker_storage_key =
      blink::StorageKey::CreateFirstParty(url::Origin());
  url::Origin renderer_origin = url::Origin();
  SharedWorkerInstance instance(
      kDataWorkerUrl, blink::mojom::ScriptType::kClassic,
      network::mojom::CredentialsMode::kSameOrigin, "name", creator_storage_key,
      worker_storage_key, renderer_origin,
      blink::mojom::SharedWorkerCreationContextType::kSecure,
      blink::mojom::SharedWorkerSameSiteCookies::kNone,
      /*extended_lifetime=*/false, network::PermissionsPolicyFeaturesBitset());
  auto host = std::make_unique<SharedWorkerHost>(
      &service_, instance, site_instance_,
      std::vector<network::mojom::ContentSecurityPolicyPtr>(),
      base::MakeRefCounted<PolicyContainerHost>(),
      net::StorageAccessApiStatus::kNone);
  mojo::Remote<blink::mojom::BlobURLStore> remote;
  host->CreateBlobUrlStoreProvider(remote.BindNewPipeAndPassReceiver());
  EXPECT_TRUE(remote.is_bound());
}

TEST_F(SharedWorkerHostTest,
       CreateNetworkFactoryParamsForSubresourcesWithNonce) {
  base::UnguessableToken nonce = base::UnguessableToken::Create();
  blink::StorageKey creator_storage_key = blink::StorageKey::CreateWithNonce(
      url::Origin::Create(kWorkerUrl), nonce);
  bool is_opaque_origin_enabled =
      base::FeatureList::IsEnabled(blink::features::kDataUrlWorkerOpaqueOrigin);
  blink::StorageKey worker_storage_key = CalculateWorkerStorageKey(
      kWorkerUrl, creator_storage_key, is_opaque_origin_enabled);
  url::Origin renderer_origin = CalculateWorkerRendererOrigin(
      kWorkerUrl, worker_storage_key, is_opaque_origin_enabled);

  SharedWorkerInstance instance(
      kWorkerUrl, blink::mojom::ScriptType::kClassic,
      network::mojom::CredentialsMode::kSameOrigin, "name", creator_storage_key,
      worker_storage_key, renderer_origin,
      blink::mojom::SharedWorkerCreationContextType::kSecure,
      blink::mojom::SharedWorkerSameSiteCookies::kNone,
      /*extended_lifetime=*/false, network::PermissionsPolicyFeaturesBitset());
  auto host = std::make_unique<SharedWorkerHost>(
      &service_, instance, site_instance_,
      std::vector<network::mojom::ContentSecurityPolicyPtr>(),
      base::MakeRefCounted<PolicyContainerHost>(),
      net::StorageAccessApiStatus::kNone);

  // Start the worker.
  mojo::PendingRemote<blink::mojom::SharedWorkerFactory> factory;
  MockSharedWorkerFactory factory_impl(
      factory.InitWithNewPipeAndPassReceiver());
  StartWorker(host.get(), std::move(factory));

  network::mojom::URLLoaderFactoryParamsPtr params =
      host->CreateNetworkFactoryParamsForSubresources();
  EXPECT_EQ(url::Origin::Create(kWorkerUrl),
            params->isolation_info.frame_origin());
  EXPECT_THAT(params->isolation_info.nonce(), testing::Optional(nonce));
}

// Enable Local Network Access checks enforcement.
class SharedWorkerHostTestWithLNAEnabled : public SharedWorkerHostTest {
 public:
  SharedWorkerHostTestWithLNAEnabled() {
    base::FieldTrialParams params;
    params["LocalNetworkAccessChecksWarn"] = "false";
    feature_list_.InitAndEnableFeatureWithParameters(
        network::features::kLocalNetworkAccessChecks, params);
  }

  ~SharedWorkerHostTestWithLNAEnabled() override = default;

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(SharedWorkerHostTestWithLNAEnabled,
       CreateNetworkFactoryParamsForSubresources) {
  blink::StorageKey creator_storage_key =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(kWorkerUrl));
  bool is_opaque_origin_enabled =
      base::FeatureList::IsEnabled(blink::features::kDataUrlWorkerOpaqueOrigin);
  blink::StorageKey worker_storage_key = CalculateWorkerStorageKey(
      kWorkerUrl, creator_storage_key, is_opaque_origin_enabled);
  url::Origin renderer_origin = CalculateWorkerRendererOrigin(
      kWorkerUrl, worker_storage_key, is_opaque_origin_enabled);

  SharedWorkerInstance instance(
      kWorkerUrl, blink::mojom::ScriptType::kClassic,
      network::mojom::CredentialsMode::kSameOrigin, "name", creator_storage_key,
      worker_storage_key, renderer_origin,
      blink::mojom::SharedWorkerCreationContextType::kSecure,
      blink::mojom::SharedWorkerSameSiteCookies::kAll,
      /*extended_lifetime=*/false, network::PermissionsPolicyFeaturesBitset());
  PolicyContainerPolicies policies;
  policies.cross_origin_embedder_policy.value =
      network::mojom::CrossOriginEmbedderPolicyValue::kRequireCorp;
  policies.ip_address_space = network::mojom::IPAddressSpace::kPublic;
  policies.is_web_secure_context = true;
  network::CrossOriginEmbedderPolicy worker_cross_origin_embedder_policy;
  worker_cross_origin_embedder_policy.value =
      network::mojom::CrossOriginEmbedderPolicyValue::kCredentialless;
  network::mojom::URLResponseHeadPtr response_head =
      network::mojom::URLResponseHead::New();
  response_head->parsed_headers = network::mojom::ParsedHeaders::New();
  response_head->parsed_headers->cross_origin_embedder_policy =
      worker_cross_origin_embedder_policy;
  auto host = std::make_unique<SharedWorkerHost>(
      &service_, instance, site_instance_,
      std::vector<network::mojom::ContentSecurityPolicyPtr>(),
      base::MakeRefCounted<PolicyContainerHost>(std::move(policies)),
      net::StorageAccessApiStatus::kNone);

  // Start the worker.
  mojo::PendingRemote<blink::mojom::SharedWorkerFactory> factory;
  MockSharedWorkerFactory factory_impl(
      factory.InitWithNewPipeAndPassReceiver());
  StartWorker(host.get(), std::move(factory), GURL("devtools://test.url"),
              std::move(response_head));

  network::mojom::URLLoaderFactoryParamsPtr params =
      host->CreateNetworkFactoryParamsForSubresources();
  ASSERT_TRUE(params->client_security_state);
  EXPECT_TRUE(params->client_security_state->is_web_secure_context);
  EXPECT_EQ(params->client_security_state->ip_address_space,
            network::mojom::IPAddressSpace::kLoopback);
  EXPECT_EQ(params->client_security_state->local_network_access_request_policy,
            network::mojom::LocalNetworkAccessRequestPolicy::kPermissionBlock);
  EXPECT_EQ(params->client_security_state->cross_origin_embedder_policy.value,
            network::mojom::CrossOriginEmbedderPolicyValue::kCredentialless);
}

TEST_F(SharedWorkerHostTest, ReportException) {
  base::WeakPtr<SharedWorkerHost> host = CreateHost();

  // Start the worker.
  mojo::PendingRemote<blink::mojom::SharedWorkerFactory> factory;
  MockSharedWorkerFactory factory_impl(
      factory.InitWithNewPipeAndPassReceiver());
  StartWorker(host.get(), std::move(factory));

  // Add a client.
  MockSharedWorkerClient client;
  mojo::PendingRemote<blink::mojom::SharedWorkerClient> remote_client;
  client.Bind(remote_client.InitWithNewPipeAndPassReceiver());
  base::RunLoop run_loop;
  factory_impl.SetCreateWorkerCallback(run_loop.QuitClosure());
  AddClient(host.get(), std::move(remote_client));
  run_loop.Run();

  // Get the worker host remote.
  mojo::Remote<blink::mojom::SharedWorkerHost> worker_host;
  mojo::PendingReceiver<blink::mojom::SharedWorker> worker_receiver;
  EXPECT_TRUE(factory_impl.CheckReceivedCreateSharedWorker(
      host->instance().url(), host->instance().name(),
      host->content_security_policies(), &worker_host, &worker_receiver));
  MockSharedWorker worker(std::move(worker_receiver));
  base::RunLoop run_loop2;
  worker.SetConnectCallback(run_loop2.QuitClosure());
  run_loop2.Run();

  // The worker and client should have gotten initial messages.
  int connection_request_id;
  blink::MessagePortChannel port;
  EXPECT_TRUE(worker.CheckReceivedConnect(&connection_request_id, &port));
  EXPECT_TRUE(client.CheckReceivedOnCreated());

  // Simulate the worker reporting an exception.
  auto details = blink::mojom::SharedWorkerExceptionDetails::New();
  details->error_message = "test error";
  details->source_location =
      network::mojom::SourceLocation::New("http://example.com/worker.js", 1, 2);
  details->error_type = blink::mojom::SharedWorkerErrorType::kRuntimeError;
  base::RunLoop run_loop3;
  client.SetOnReportExceptionCallback(run_loop3.QuitClosure());
  worker_host->OnReportException(details.Clone());
  run_loop3.Run();

  // The client should have received the exception.
  blink::mojom::SharedWorkerExceptionDetailsPtr received_details;
  EXPECT_TRUE(client.CheckReceivedOnReportException(&received_details));
  EXPECT_EQ(details->error_message, received_details->error_message);
  EXPECT_EQ(*details->source_location, *received_details->source_location);
  EXPECT_EQ(details->error_type, received_details->error_type);
}

TEST_F(SharedWorkerHostTest, CreateWebSocketConnector_SameOrigin) {
  const GURL kWorkerUrl{"http://www.example.com/w.js"};
  url::Origin worker_origin = url::Origin::Create(kWorkerUrl);

  // Create a SharedWorkerInstance for a worker created in a same-origin
  // context. This worker should not have any special cookie restrictions.
  blink::StorageKey creator_storage_key =
      blink::StorageKey::CreateFirstParty(worker_origin);
  blink::StorageKey worker_storage_key =
      blink::StorageKey::CreateFirstParty(worker_origin);

  SharedWorkerInstance instance(
      kWorkerUrl, blink::mojom::ScriptType::kClassic,
      network::mojom::CredentialsMode::kSameOrigin, "name", creator_storage_key,
      worker_storage_key, worker_origin,
      blink::mojom::SharedWorkerCreationContextType::kSecure,
      blink::mojom::SharedWorkerSameSiteCookies::kAll,
      /*extended_lifetime=*/false, network::PermissionsPolicyFeaturesBitset());

  auto host = std::make_unique<SharedWorkerHost>(
      &service_, instance, site_instance_,
      std::vector<network::mojom::ContentSecurityPolicyPtr>(),
      base::MakeRefCounted<PolicyContainerHost>(),
      net::StorageAccessApiStatus::kNone);
  host->set_client_security_state_for_testing(
      network::mojom::ClientSecurityState::New());

  base::HistogramTester histogram_tester;
  net::IsolationInfo isolation_info =
      host->ComputeIsolationInfoForNetworkRequest(
          /*is_websocket_request=*/true);
  // SiteForCookies should NOT be null for same-origin workers.
  EXPECT_FALSE(isolation_info.site_for_cookies().IsNull());
  EXPECT_EQ(isolation_info.GetNetworkIsolationPartition(),
            net::NetworkIsolationPartition::kGeneral);

  histogram_tester.ExpectUniqueSample(
      "Content.SharedWorker.WebSocket.DoesRequireCrossSiteRequestForCookies",
      false, 1);
}

TEST_F(SharedWorkerHostTest,
       CreateWebSocketConnector_CrossSiteCookieRestrictions) {
  const GURL kWorkerUrl{"http://www.example.com/w.js"};
  url::Origin worker_origin = url::Origin::Create(kWorkerUrl);

  blink::StorageKey creator_storage_key =
      blink::StorageKey::CreateFirstParty(worker_origin);
  blink::StorageKey worker_storage_key =
      blink::StorageKey::CreateFirstParty(worker_origin);

  // Create a SharedWorkerInstance that requires cross-site cookie restrictions.
  // This simulates a worker in a third-party context (e.g. created via the
  // Storage Access API), which explicitly requests no SameSite cookies.
  SharedWorkerInstance instance(
      kWorkerUrl, blink::mojom::ScriptType::kClassic,
      network::mojom::CredentialsMode::kSameOrigin, "name", creator_storage_key,
      worker_storage_key, worker_origin,
      blink::mojom::SharedWorkerCreationContextType::kSecure,
      blink::mojom::SharedWorkerSameSiteCookies::kNone,
      /*extended_lifetime=*/false, network::PermissionsPolicyFeaturesBitset());

  auto host = std::make_unique<SharedWorkerHost>(
      &service_, instance, site_instance_,
      std::vector<network::mojom::ContentSecurityPolicyPtr>(),
      base::MakeRefCounted<PolicyContainerHost>(),
      net::StorageAccessApiStatus::kNone);
  host->set_client_security_state_for_testing(
      network::mojom::ClientSecurityState::New());

  // The SiteForCookies should be cleared.
  base::HistogramTester histogram_tester;

  net::IsolationInfo isolation_info =
      host->ComputeIsolationInfoForNetworkRequest(
          /*is_websocket_request=*/true);
  EXPECT_TRUE(isolation_info.site_for_cookies().IsNull());
  EXPECT_EQ(isolation_info.GetNetworkIsolationPartition(),
            net::NetworkIsolationPartition::kSharedWorkerSameSiteCookiesNone);

  histogram_tester.ExpectUniqueSample(
      "Content.SharedWorker.WebSocket.DoesRequireCrossSiteRequestForCookies",
      true, 1);
}

TEST_F(SharedWorkerHostTest, NetworkIsolationPartitionForSameSiteCookies) {
  base::WeakPtr<SharedWorkerHost> host_all = CreateHostWithSameSiteCookies(
      blink::mojom::SharedWorkerSameSiteCookies::kAll);
  base::WeakPtr<SharedWorkerHost> host_none = CreateHostWithSameSiteCookies(
      blink::mojom::SharedWorkerSameSiteCookies::kNone);

  ASSERT_TRUE(host_all);
  ASSERT_TRUE(host_none);

  EXPECT_EQ(host_all->GetNetworkIsolationPartition(),
            net::NetworkIsolationPartition::kGeneral);
  EXPECT_EQ(host_none->GetNetworkIsolationPartition(),
            net::NetworkIsolationPartition::kSharedWorkerSameSiteCookiesNone);

  EXPECT_EQ(host_all->GetNetworkIsolationKey().GetNetworkIsolationPartition(),
            net::NetworkIsolationPartition::kGeneral);
  EXPECT_EQ(host_none->GetNetworkIsolationKey().GetNetworkIsolationPartition(),
            net::NetworkIsolationPartition::kSharedWorkerSameSiteCookiesNone);
  EXPECT_NE(host_all->GetNetworkIsolationKey(),
            host_none->GetNetworkIsolationKey());
  EXPECT_NE(host_all->GetNetworkIsolationKey().ToCacheKeyString(),
            host_none->GetNetworkIsolationKey().ToCacheKeyString());

  EXPECT_EQ(
      host_all->GetNetworkAnonymizationKey().network_isolation_partition(),
      net::NetworkIsolationPartition::kGeneral);
  EXPECT_EQ(
      host_none->GetNetworkAnonymizationKey().network_isolation_partition(),
      net::NetworkIsolationPartition::kSharedWorkerSameSiteCookiesNone);
  EXPECT_NE(host_all->GetNetworkAnonymizationKey(),
            host_none->GetNetworkAnonymizationKey());

  net::IsolationInfo isolation_info_all =
      host_all->ComputeIsolationInfoForNetworkRequest(
          /*is_websocket_request=*/false);
  net::IsolationInfo isolation_info_none =
      host_none->ComputeIsolationInfoForNetworkRequest(
          /*is_websocket_request=*/false);
  EXPECT_EQ(isolation_info_all.GetNetworkIsolationPartition(),
            net::NetworkIsolationPartition::kGeneral);
  EXPECT_EQ(isolation_info_none.GetNetworkIsolationPartition(),
            net::NetworkIsolationPartition::kSharedWorkerSameSiteCookiesNone);
  EXPECT_NE(isolation_info_all.network_isolation_key().ToCacheKeyString(),
            isolation_info_none.network_isolation_key().ToCacheKeyString());

  // When a worker with `sameSiteCookies: 'none'` is in a cross-site embed
  // `A(B)` (where `top_level_site` and `origin` are cross-site), the NIK
  // already captures the cross-site relationship, so it should use `kGeneral`.
  const url::Origin kWorkerOrigin = url::Origin::Create(kWorkerUrl);
  const net::SchemefulSite kCrossSiteTopLevel(
      GURL("https://cross-site.example.test/"));
  blink::StorageKey cross_site_storage_key =
      blink::StorageKey::Create(kWorkerOrigin, kCrossSiteTopLevel,
                                blink::mojom::AncestorChainBit::kCrossSite);
  SharedWorkerInstance cross_site_instance(
      kWorkerUrl, blink::mojom::ScriptType::kClassic,
      network::mojom::CredentialsMode::kSameOrigin, "name",
      cross_site_storage_key, cross_site_storage_key, kWorkerOrigin,
      blink::mojom::SharedWorkerCreationContextType::kSecure,
      blink::mojom::SharedWorkerSameSiteCookies::kNone,
      /*extended_lifetime=*/false, network::PermissionsPolicyFeaturesBitset());
  auto host_cross_site = std::make_unique<SharedWorkerHost>(
      &service_, cross_site_instance, site_instance_,
      std::vector<network::mojom::ContentSecurityPolicyPtr>(),
      base::MakeRefCounted<PolicyContainerHost>(),
      net::StorageAccessApiStatus::kNone);
  EXPECT_EQ(host_cross_site->GetNetworkIsolationPartition(),
            net::NetworkIsolationPartition::kGeneral);

  // In an `A(B(A))` embed (where `top_level_site` and `origin` are same-site
  // despite a cross-site ancestor chain), it must use
  // `kSharedWorkerSameSiteCookiesNone`.
  blink::StorageKey aba_storage_key = blink::StorageKey::Create(
      kWorkerOrigin, net::SchemefulSite(kWorkerOrigin),
      blink::mojom::AncestorChainBit::kCrossSite);
  SharedWorkerInstance aba_instance(
      kWorkerUrl, blink::mojom::ScriptType::kClassic,
      network::mojom::CredentialsMode::kSameOrigin, "name", aba_storage_key,
      aba_storage_key, kWorkerOrigin,
      blink::mojom::SharedWorkerCreationContextType::kSecure,
      blink::mojom::SharedWorkerSameSiteCookies::kNone,
      /*extended_lifetime=*/false, network::PermissionsPolicyFeaturesBitset());
  auto host_aba = std::make_unique<SharedWorkerHost>(
      &service_, aba_instance, site_instance_,
      std::vector<network::mojom::ContentSecurityPolicyPtr>(),
      base::MakeRefCounted<PolicyContainerHost>(),
      net::StorageAccessApiStatus::kNone);
  EXPECT_EQ(host_aba->GetNetworkIsolationPartition(),
            net::NetworkIsolationPartition::kSharedWorkerSameSiteCookiesNone);
}

TEST_F(SharedWorkerHostTest, ServiceWorkerHandleDroppedWhenCSPSandboxed) {
  base::WeakPtr<SharedWorkerHost> host = CreateHostWithParams(
      blink::mojom::SharedWorkerSameSiteCookies::kAll,
      /*extended_lifetime=*/false, PolicyContainerPolicies(),
      /*script_url_override=*/std::nullopt,
      /*creator_origin_override=*/std::nullopt,
      net::StorageAccessApiStatus::kAccessViaAPI);
  mojo::PendingRemote<blink::mojom::SharedWorkerFactory> factory;
  MockSharedWorkerFactory factory_impl(
      factory.InitWithNewPipeAndPassReceiver());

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

  EXPECT_FALSE(host->GetWorkerStorageKey().origin().opaque());
  StartWorker(host.get(), std::move(factory),
              GURL("https://www.example.com/w.js"), std::move(response_head));
  EXPECT_FALSE(HasServiceWorkerHandle(host.get()));
  EXPECT_FALSE(host->instance().creator_storage_key().origin().opaque());
  EXPECT_TRUE(host->GetWorkerStorageKey().origin().opaque());
  EXPECT_EQ(host->GetWorkerRendererOrigin(),
            host->GetWorkerStorageKey().origin());
  EXPECT_EQ(
      host->GetWorkerStorageKey().origin().GetTupleOrPrecursorTupleIfOpaque(),
      url::Origin::Create(kWorkerUrl).GetTupleOrPrecursorTupleIfOpaque());
  EXPECT_TRUE(host->GetWorkerStorageKey().IsThirdPartyContext());
  EXPECT_TRUE(host->RequiresCrossSiteRequestForCookies());

  net::IsolationInfo isolation_info =
      host->ComputeIsolationInfoForNetworkRequest(
          /*is_websocket_request=*/true);
  EXPECT_EQ(host->GetWorkerStorageKey().origin(),
            isolation_info.frame_origin());
  EXPECT_TRUE(isolation_info.site_for_cookies().IsNull());

  MockSharedWorkerClient client;
  mojo::PendingRemote<blink::mojom::SharedWorkerClient> remote_client;
  client.Bind(remote_client.InitWithNewPipeAndPassReceiver());
  AddClient(host.get(), std::move(remote_client));
  base::RunLoop().RunUntilIdle();

  mojo::Remote<blink::mojom::SharedWorkerHost> worker_host;
  mojo::PendingReceiver<blink::mojom::SharedWorker> worker_receiver;
  blink::mojom::WorkerMainScriptLoadParamsPtr main_script_load_params;
  EXPECT_TRUE(factory_impl.CheckReceivedCreateSharedWorker(
      host->instance().url(), host->instance().name(),
      host->content_security_policies(), &worker_host, &worker_receiver,
      &main_script_load_params));
  EXPECT_EQ(net::StorageAccessApiStatus::kNone,
            factory_impl.last_storage_access_api_status());
  ASSERT_TRUE(main_script_load_params);
  ASSERT_TRUE(main_script_load_params->response_head);
  EXPECT_FALSE(main_script_load_params->response_head
                   ->cache_storage_side_data_writer.is_valid());

  // Opaque-origin shared workers must drop `LockManager` receivers without
  // serializing an opaque `StorageKey` in `QuotaDatabase`.
  mojo::Remote<blink::mojom::BrowserInterfaceBroker> broker(
      factory_impl.TakeBrowserInterfaceBroker());
  ASSERT_TRUE(broker.is_bound());
  mojo::Remote<blink::mojom::LockManager> lock_manager;
  broker->GetInterface(lock_manager.BindNewPipeAndPassReceiver());
  broker.FlushForTesting();
  lock_manager.FlushForTesting();
  EXPECT_FALSE(lock_manager.is_connected());
}

// Tests that a shared worker whose StorageKey origin is opaque (here, a data:
// URL worker) drops the ServiceWorkerMainResourceHandle and the
// CacheStorageSideDataWriter even though its script response carries no CSP
// sandbox header.
TEST_F(SharedWorkerHostTest,
       ServiceWorkerHandleDroppedWhenWorkerOriginIsOpaque) {
  const GURL kDataWorkerUrl("data:text/javascript,");
  base::WeakPtr<SharedWorkerHost> host = CreateHostWithParams(
      blink::mojom::SharedWorkerSameSiteCookies::kAll,
      /*extended_lifetime=*/false, PolicyContainerPolicies(), kDataWorkerUrl);
  ASSERT_TRUE(host->GetWorkerStorageKey().origin().opaque());
  mojo::PendingRemote<blink::mojom::SharedWorkerFactory> factory;
  MockSharedWorkerFactory factory_impl(
      factory.InitWithNewPipeAndPassReceiver());

  auto response_head = network::mojom::URLResponseHead::New();
  response_head->parsed_headers = network::mojom::ParsedHeaders::New();
  std::ignore = response_head->cache_storage_side_data_writer
                    .InitWithNewPipeAndPassReceiver();

  StartWorker(host.get(), std::move(factory), kDataWorkerUrl,
              std::move(response_head));
  EXPECT_FALSE(HasServiceWorkerHandle(host.get()));

  MockSharedWorkerClient client;
  mojo::PendingRemote<blink::mojom::SharedWorkerClient> remote_client;
  client.Bind(remote_client.InitWithNewPipeAndPassReceiver());
  AddClient(host.get(), std::move(remote_client));
  base::RunLoop().RunUntilIdle();

  mojo::Remote<blink::mojom::SharedWorkerHost> worker_host;
  mojo::PendingReceiver<blink::mojom::SharedWorker> worker_receiver;
  blink::mojom::WorkerMainScriptLoadParamsPtr main_script_load_params;
  EXPECT_TRUE(factory_impl.CheckReceivedCreateSharedWorker(
      host->instance().url(), host->instance().name(),
      host->content_security_policies(), &worker_host, &worker_receiver,
      &main_script_load_params));
  ASSERT_TRUE(main_script_load_params);
  ASSERT_TRUE(main_script_load_params->response_head);
  EXPECT_FALSE(main_script_load_params->response_head
                   ->cache_storage_side_data_writer.is_valid());
}

TEST_F(SharedWorkerHostTest, OriginPreservedWhenCSPSandboxedAllowSameOrigin) {
  base::WeakPtr<SharedWorkerHost> host = CreateHostWithParams(
      blink::mojom::SharedWorkerSameSiteCookies::kAll,
      /*extended_lifetime=*/false, PolicyContainerPolicies(),
      /*script_url_override=*/std::nullopt,
      /*creator_origin_override=*/std::nullopt,
      net::StorageAccessApiStatus::kAccessViaAPI);
  mojo::PendingRemote<blink::mojom::SharedWorkerFactory> factory;
  MockSharedWorkerFactory factory_impl(
      factory.InitWithNewPipeAndPassReceiver());

  auto response_head = network::mojom::URLResponseHead::New();
  response_head->parsed_headers = network::mojom::ParsedHeaders::New();
  auto csp = network::mojom::ContentSecurityPolicy::New();
  csp->self_origin = network::mojom::CSPSource::New();
  csp->header = network::mojom::ContentSecurityPolicyHeader::New();
  csp->sandbox = network::mojom::WebSandboxFlags::kDownloads;
  response_head->parsed_headers->content_security_policy.push_back(
      std::move(csp));

  base::RunLoop create_worker_loop;
  factory_impl.SetCreateWorkerCallback(create_worker_loop.QuitClosure());
  StartWorker(host.get(), std::move(factory),
              GURL("https://www.example.com/w.js"), std::move(response_head));
  create_worker_loop.Run();
  EXPECT_TRUE(HasServiceWorkerHandle(host.get()));
  EXPECT_FALSE(host->GetWorkerStorageKey().origin().opaque());
  EXPECT_FALSE(host->RequiresCrossSiteRequestForCookies());
  EXPECT_EQ(factory_impl.last_storage_access_api_status(),
            net::StorageAccessApiStatus::kAccessViaAPI);

  net::IsolationInfo isolation_info =
      host->ComputeIsolationInfoForNetworkRequest(
          /*is_websocket_request=*/true);
  EXPECT_EQ(host->GetWorkerStorageKey().origin(),
            isolation_info.frame_origin());
  EXPECT_FALSE(isolation_info.site_for_cookies().IsNull());
}

TEST_F(SharedWorkerHostTest, NetworkResponseDoesNotInheritCreatorSandboxFlags) {
  PolicyContainerPolicies creator_policies;
  creator_policies.sandbox_flags = network::mojom::WebSandboxFlags::kOrigin;
  base::WeakPtr<SharedWorkerHost> host = CreateHostWithParams(
      blink::mojom::SharedWorkerSameSiteCookies::kAll,
      /*extended_lifetime=*/false, std::move(creator_policies));
  mojo::PendingRemote<blink::mojom::SharedWorkerFactory> factory;
  MockSharedWorkerFactory factory_impl(
      factory.InitWithNewPipeAndPassReceiver());

  StartWorker(host.get(), std::move(factory),
              GURL("https://www.example.com/w.js"));
  EXPECT_TRUE(HasServiceWorkerHandle(host.get()));
}

TEST_F(SharedWorkerHostTest, PermissionsPolicy) {
  base::test::ScopedFeatureList feature_list(
      blink::features::kPermissionsPolicyForSharedWorkers);

  const url::Origin kWorkerOrigin = url::Origin::Create(kWorkerUrl);
  blink::StorageKey storage_key =
      blink::StorageKey::CreateFirstParty(kWorkerOrigin);
  network::PermissionsPolicyFeaturesBitset allow_parameter;
  allow_parameter.Add(network::mojom::PermissionsPolicyFeature::kSerial);
  allow_parameter.Add(network::mojom::PermissionsPolicyFeature::kUsb);

  SharedWorkerInstance instance(
      kWorkerUrl, blink::mojom::ScriptType::kClassic,
      network::mojom::CredentialsMode::kSameOrigin, "name", storage_key,
      storage_key, kWorkerOrigin,
      blink::mojom::SharedWorkerCreationContextType::kSecure,
      blink::mojom::SharedWorkerSameSiteCookies::kAll,
      /*extended_lifetime=*/false, allow_parameter);
  auto host = std::make_unique<SharedWorkerHost>(
      &service_, instance, site_instance_,
      std::vector<network::mojom::ContentSecurityPolicyPtr>(),
      base::MakeRefCounted<PolicyContainerHost>(),
      net::StorageAccessApiStatus::kNone);

  // Initially, `permissions_policy_` is not set until the renderer reports the
  // parsed Permissions-Policy header.
  EXPECT_FALSE(host->GetPermissionsPolicy());
  EXPECT_FALSE(host->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kSerial));

  mojo::PendingRemote<blink::mojom::SharedWorkerFactory> factory;
  MockSharedWorkerFactory factory_impl(
      factory.InitWithNewPipeAndPassReceiver());
  base::RunLoop run_loop;
  factory_impl.SetCreateWorkerCallback(run_loop.QuitClosure());
  StartWorker(host.get(), std::move(factory));
  run_loop.Run();

  mojo::Remote<blink::mojom::SharedWorkerHost> worker_host;
  mojo::PendingReceiver<blink::mojom::SharedWorker> worker_receiver;
  ASSERT_TRUE(factory_impl.CheckReceivedCreateSharedWorker(
      host->instance().url(), host->instance().name(),
      host->content_security_policies(), &worker_host, &worker_receiver));
  MockSharedWorker worker(std::move(worker_receiver));

  // Simulate the renderer sending a Permissions-Policy header that disables
  // `serial` and attempts to enable `hid` (which was not in `allow_parameter`).
  network::ParsedPermissionsPolicy header_policy(2);
  header_policy[0].feature = network::mojom::PermissionsPolicyFeature::kSerial;
  header_policy[1].feature = network::mojom::PermissionsPolicyFeature::kHid;
  header_policy[1].matches_all_origins = true;
  worker_host->SetPermissionsPolicyHeader(header_policy);
  worker_host.FlushForTesting();

  EXPECT_FALSE(host->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kSerial));
  EXPECT_TRUE(
      host->IsFeatureEnabled(network::mojom::PermissionsPolicyFeature::kUsb));
  EXPECT_FALSE(
      host->IsFeatureEnabled(network::mojom::PermissionsPolicyFeature::kHid));
}

TEST_F(SharedWorkerHostTest,
       BrowserInterfaceBrokerBoundWhenPermissionsPolicyHeaderSet) {
  base::test::ScopedFeatureList feature_list(
      blink::features::kPermissionsPolicyForSharedWorkers);

  const url::Origin kWorkerOrigin = url::Origin::Create(kWorkerUrl);
  blink::StorageKey storage_key =
      blink::StorageKey::CreateFirstParty(kWorkerOrigin);
  network::PermissionsPolicyFeaturesBitset allow_parameter;
  allow_parameter.Add(network::mojom::PermissionsPolicyFeature::kUsb);

  SharedWorkerInstance instance(
      kWorkerUrl, blink::mojom::ScriptType::kClassic,
      network::mojom::CredentialsMode::kSameOrigin, "name", storage_key,
      storage_key, kWorkerOrigin,
      blink::mojom::SharedWorkerCreationContextType::kSecure,
      blink::mojom::SharedWorkerSameSiteCookies::kAll,
      /*extended_lifetime=*/false, allow_parameter);
  auto host = std::make_unique<SharedWorkerHost>(
      &service_, instance, site_instance_,
      std::vector<network::mojom::ContentSecurityPolicyPtr>(),
      base::MakeRefCounted<PolicyContainerHost>(),
      net::StorageAccessApiStatus::kNone);

  mojo::PendingRemote<blink::mojom::SharedWorkerFactory> factory;
  MockSharedWorkerFactory factory_impl(
      factory.InitWithNewPipeAndPassReceiver());
  base::RunLoop start_run_loop;
  factory_impl.SetCreateWorkerCallback(start_run_loop.QuitClosure());
  StartWorker(host.get(), std::move(factory));
  start_run_loop.Run();

  mojo::Remote<blink::mojom::SharedWorkerHost> worker_host;
  mojo::PendingReceiver<blink::mojom::SharedWorker> worker_receiver;
  ASSERT_TRUE(factory_impl.CheckReceivedCreateSharedWorker(
      host->instance().url(), host->instance().name(),
      host->content_security_policies(), &worker_host, &worker_receiver));
  MockSharedWorker worker(std::move(worker_receiver));

  mojo::Remote<blink::mojom::BrowserInterfaceBroker> broker(
      factory_impl.TakeBrowserInterfaceBroker());
  ASSERT_TRUE(broker.is_bound());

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
  broker->GetInterface(
      mojo::GenericPendingReceiver("test.Interface", std::move(pipe.handle0)));
  worker_host.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&mock_broker);

  // Now send SetPermissionsPolicyHeader(). This initializes
  // `permissions_policy_` and binds `broker_receiver_`, dispatching the
  // queued GetInterface() call with the policy already in place.
  EXPECT_CALL(mock_broker, GetInterface(testing::_)).WillOnce([&] {
    EXPECT_NE(nullptr, host->GetPermissionsPolicy());
    EXPECT_TRUE(
        host->IsFeatureEnabled(network::mojom::PermissionsPolicyFeature::kUsb));
  });
  worker_host->SetPermissionsPolicyHeader({});
  worker_host.FlushForTesting();
  EXPECT_TRUE(host->browser_interface_broker_receiver_for_testing().is_bound());
  broker.FlushForTesting();
}

#if BUILDFLAG(IS_CHROMEOS)
// TODO(crbug.com/589433673): Remove these temporary diagnostic tests and
// matcher aliases once the temporary startup watchdog is removed.
using ::testing::_;
using ::testing::AllOf;
using ::testing::AnyNumber;
using ::testing::HasSubstr;
using ::testing::Not;
using ::testing::Return;

class SharedWorkerHostStartupWatchdogTest : public SharedWorkerHostTest {
 public:
  explicit SharedWorkerHostStartupWatchdogTest(bool is_off_the_record = false)
      : SharedWorkerHostTest(base::test::TaskEnvironment::TimeSource::MOCK_TIME,
                             is_off_the_record) {}

  base::WeakPtr<SharedWorkerHost> CreateWebUIHost(
      const GURL& script_url = GURL("chrome://camera-app/js/test_bridge.js")) {
    return CreateHostWithParams(blink::mojom::SharedWorkerSameSiteCookies::kAll,
                                /*extended_lifetime=*/false,
                                PolicyContainerPolicies(), script_url,
                                url::Origin::Create(script_url));
  }

  void RegisterDefaultLogHandler(base::test::MockLog& log) {
    EXPECT_CALL(log, Log(_, _, _, _, _))
        .Times(AnyNumber())
        .WillRepeatedly(Return(false));
  }

  void ExpectNoWatchdogLog(base::test::MockLog& log) {
    EXPECT_CALL(
        log, Log(logging::LOGGING_WARNING, HasSubstr("shared_worker_host.cc"),
                 _, _, HasSubstr("SharedWorkerHost startup stalled")))
        .Times(0);
  }
};

TEST_F(SharedWorkerHostStartupWatchdogTest, StallBeforeAndAfterStart) {
  base::test::MockLog log;
  RegisterDefaultLogHandler(log);
  ExpectNoWatchdogLog(log);
  log.StartCapturingLogs();

  base::WeakPtr<SharedWorkerHost> host = CreateWebUIHost();

  // Advancing just short of 10s must not trigger the watchdog.
  task_environment_.FastForwardBy(base::Seconds(9));
  log.StopCapturingLogs();
  ::testing::Mock::VerifyAndClearExpectations(&log);

  // At 10s before Start(), the pre-Start watchdog fires with started=0.
  RegisterDefaultLogHandler(log);
  EXPECT_CALL(
      log,
      Log(logging::LOGGING_WARNING, HasSubstr("shared_worker_host.cc"), _, _,
          AllOf(HasSubstr("SharedWorkerHost startup stalled for 10s:"),
                HasSubstr("origin=chrome://camera-app"),
                Not(HasSubstr("test_bridge.js")), HasSubstr("scheme=chrome"),
                HasSubstr("otr=0"), HasSubstr("started=0"),
                HasSubstr("ready_for_inspection=0"),
                HasSubstr("pause_on_start=0"), HasSubstr("rph_alive=1"),
                HasSubstr("rph_ready_ctor=0"), HasSubstr("rph_ready_start=0"),
                HasSubstr("rph_ready_now=0"), HasSubstr("factory_bound=0"),
                HasSubstr("factory_connected=0"), HasSubstr("worker_bound=1"),
                HasSubstr("worker_connected=1"))))
      .WillOnce(Return(false));
  log.StartCapturingLogs();
  task_environment_.FastForwardBy(base::Seconds(1));
  log.StopCapturingLogs();
  ::testing::Mock::VerifyAndClearExpectations(&log);

  // Simulate RPH becoming ready, Start() re-arming the timer, and
  // OnReadyForInspection() before a post-Start hang.
  mock_render_process_host_->SimulateReady();
  mojo::PendingRemote<blink::mojom::SharedWorkerFactory> factory;
  MockSharedWorkerFactory factory_impl(
      factory.InitWithNewPipeAndPassReceiver());
  StartWorker(host.get(), std::move(factory));
  base::RunLoop().RunUntilIdle();

  mojo::Remote<blink::mojom::SharedWorkerHost> worker_host;
  mojo::PendingReceiver<blink::mojom::SharedWorker> worker_receiver;
  ASSERT_TRUE(factory_impl.CheckReceivedCreateSharedWorker(
      host->instance().url(), host->instance().name(),
      host->content_security_policies(), &worker_host, &worker_receiver));
  MockSharedWorker worker(std::move(worker_receiver));

  mojo::PendingRemote<blink::mojom::DevToolsAgent> devtools_agent_remote;
  mojo::PendingReceiver<blink::mojom::DevToolsAgent> devtools_agent_receiver =
      devtools_agent_remote.InitWithNewPipeAndPassReceiver();
  mojo::PendingRemote<blink::mojom::DevToolsAgentHost>
      devtools_agent_host_remote;
  worker_host->OnReadyForInspection(
      std::move(devtools_agent_remote),
      devtools_agent_host_remote.InitWithNewPipeAndPassReceiver());
  worker_host.FlushForTesting();

  // Advancing 9s after Start() must not fire yet because Start() re-armed.
  RegisterDefaultLogHandler(log);
  ExpectNoWatchdogLog(log);
  log.StartCapturingLogs();
  task_environment_.FastForwardBy(base::Seconds(9));
  log.StopCapturingLogs();
  ::testing::Mock::VerifyAndClearExpectations(&log);

  // At 10s after Start(), the watchdog fires with post-Start diagnostics.
  RegisterDefaultLogHandler(log);
  EXPECT_CALL(
      log,
      Log(logging::LOGGING_WARNING, HasSubstr("shared_worker_host.cc"), _, _,
          AllOf(HasSubstr("SharedWorkerHost startup stalled for 10s:"),
                HasSubstr("started=1"), HasSubstr("ready_for_inspection=1"),
                HasSubstr("rph_alive=1"), HasSubstr("rph_ready_ctor=0"),
                HasSubstr("rph_ready_start=1"), HasSubstr("rph_ready_now=1"),
                HasSubstr("factory_bound=1"), HasSubstr("factory_connected=1"),
                HasSubstr("worker_bound=1"), HasSubstr("worker_connected=1"))))
      .WillOnce(Return(false));
  log.StartCapturingLogs();
  task_environment_.FastForwardBy(base::Seconds(1));
  log.StopCapturingLogs();
}

TEST_F(SharedWorkerHostStartupWatchdogTest,
       StartResetsRunningWatchdogAndReportsCrashedProcess) {
  base::test::MockLog log;
  RegisterDefaultLogHandler(log);
  ExpectNoWatchdogLog(log);
  log.StartCapturingLogs();

  base::WeakPtr<SharedWorkerHost> host =
      CreateWebUIHost(GURL("chrome-untrusted://camera-app/js/worker.js"));
  task_environment_.FastForwardBy(base::Seconds(9));

  // Call Start() while the pre-Start watchdog still has 1s left; advancing
  // 9s post-Start (18s total) must not fire either timer.
  mojo::PendingRemote<blink::mojom::SharedWorkerFactory> factory;
  MockSharedWorkerFactory factory_impl(
      factory.InitWithNewPipeAndPassReceiver());
  StartWorker(host.get(), std::move(factory));
  base::RunLoop().RunUntilIdle();

  mojo::Remote<blink::mojom::SharedWorkerHost> worker_host;
  mojo::PendingReceiver<blink::mojom::SharedWorker> worker_receiver;
  ASSERT_TRUE(factory_impl.CheckReceivedCreateSharedWorker(
      host->instance().url(), host->instance().name(),
      host->content_security_policies(), &worker_host, &worker_receiver));
  MockSharedWorker worker(std::move(worker_receiver));

  task_environment_.FastForwardBy(base::Seconds(9));
  log.StopCapturingLogs();
  ::testing::Mock::VerifyAndClearExpectations(&log);

  // Simulate renderer crash without destroying SharedWorkerHost, then expire.
  mock_render_process_host_->SimulateCrash();
  RegisterDefaultLogHandler(log);
  EXPECT_CALL(log, Log(logging::LOGGING_WARNING,
                       HasSubstr("shared_worker_host.cc"), _, _,
                       AllOf(HasSubstr("SharedWorkerHost startup stalled"),
                             HasSubstr("origin=chrome-untrusted://camera-app"),
                             HasSubstr("scheme=chrome-untrusted"),
                             HasSubstr("started=1"), HasSubstr("rph_alive=0"))))
      .WillOnce(Return(false));
  log.StartCapturingLogs();
  task_environment_.FastForwardBy(base::Seconds(1));
  log.StopCapturingLogs();
}

TEST_F(SharedWorkerHostStartupWatchdogTest, IgnoredForNonWebUISchemes) {
  base::test::MockLog log;
  RegisterDefaultLogHandler(log);
  ExpectNoWatchdogLog(log);
  log.StartCapturingLogs();

  base::WeakPtr<SharedWorkerHost> host = CreateHost();
  task_environment_.FastForwardBy(base::Seconds(10));

  mojo::PendingRemote<blink::mojom::SharedWorkerFactory> factory;
  MockSharedWorkerFactory factory_impl(
      factory.InitWithNewPipeAndPassReceiver());
  StartWorker(host.get(), std::move(factory));
  base::RunLoop().RunUntilIdle();

  task_environment_.FastForwardBy(base::Seconds(10));
  log.StopCapturingLogs();
}

class SharedWorkerHostOffTheRecordStartupWatchdogTest
    : public SharedWorkerHostStartupWatchdogTest {
 public:
  SharedWorkerHostOffTheRecordStartupWatchdogTest()
      : SharedWorkerHostStartupWatchdogTest(/*is_off_the_record=*/true) {}
};

TEST_F(SharedWorkerHostOffTheRecordStartupWatchdogTest,
       RedactsOriginWhenOffTheRecord) {
  ASSERT_TRUE(browser_context_.IsOffTheRecord());

  base::test::MockLog log;
  RegisterDefaultLogHandler(log);
  EXPECT_CALL(
      log,
      Log(logging::LOGGING_WARNING, HasSubstr("shared_worker_host.cc"), _, _,
          AllOf(HasSubstr("SharedWorkerHost startup stalled for 10s:"),
                HasSubstr("origin=<redacted>"), Not(HasSubstr("camera-app")),
                HasSubstr("scheme=chrome"), HasSubstr("otr=1"))))
      .WillOnce(Return(false));
  log.StartCapturingLogs();

  base::WeakPtr<SharedWorkerHost> host = CreateWebUIHost();
  task_environment_.FastForwardBy(base::Seconds(10));
  log.StopCapturingLogs();
  ASSERT_TRUE(host);
}

TEST_F(SharedWorkerHostStartupWatchdogTest, StoppedOnConnected) {
  base::test::MockLog log;
  RegisterDefaultLogHandler(log);
  ExpectNoWatchdogLog(log);
  log.StartCapturingLogs();

  base::WeakPtr<SharedWorkerHost> host = CreateWebUIHost();
  mojo::PendingRemote<blink::mojom::SharedWorkerFactory> factory;
  MockSharedWorkerFactory factory_impl(
      factory.InitWithNewPipeAndPassReceiver());
  StartWorker(host.get(), std::move(factory));

  MockSharedWorkerClient client;
  mojo::PendingRemote<blink::mojom::SharedWorkerClient> remote_client;
  client.Bind(remote_client.InitWithNewPipeAndPassReceiver());
  MessagePortChannel local_port =
      AddClient(host.get(), std::move(remote_client));
  base::RunLoop().RunUntilIdle();

  mojo::Remote<blink::mojom::SharedWorkerHost> worker_host;
  mojo::PendingReceiver<blink::mojom::SharedWorker> worker_receiver;
  ASSERT_TRUE(factory_impl.CheckReceivedCreateSharedWorker(
      host->instance().url(), host->instance().name(),
      host->content_security_policies(), &worker_host, &worker_receiver));
  MockSharedWorker worker(std::move(worker_receiver));
  base::RunLoop().RunUntilIdle();

  int connection_request_id = 0;
  MessagePortChannel port;
  ASSERT_TRUE(worker.CheckReceivedConnect(&connection_request_id, &port));

  mojo::PendingRemote<blink::mojom::DevToolsAgent> devtools_agent_remote;
  mojo::PendingReceiver<blink::mojom::DevToolsAgent> devtools_agent_receiver =
      devtools_agent_remote.InitWithNewPipeAndPassReceiver();
  mojo::PendingRemote<blink::mojom::DevToolsAgentHost>
      devtools_agent_host_remote;
  worker_host->OnReadyForInspection(
      std::move(devtools_agent_remote),
      devtools_agent_host_remote.InitWithNewPipeAndPassReceiver());
  worker_host->OnConnected(connection_request_id);
  worker_host.FlushForTesting();
  ASSERT_TRUE(host);

  task_environment_.FastForwardBy(base::Seconds(10));
  log.StopCapturingLogs();
}

TEST_F(SharedWorkerHostStartupWatchdogTest, StoppedOnScriptLoadFailed) {
  base::test::MockLog log;
  RegisterDefaultLogHandler(log);
  ExpectNoWatchdogLog(log);
  log.StartCapturingLogs();

  base::WeakPtr<SharedWorkerHost> host = CreateWebUIHost();
  mojo::PendingRemote<blink::mojom::SharedWorkerFactory> factory;
  MockSharedWorkerFactory factory_impl(
      factory.InitWithNewPipeAndPassReceiver());
  StartWorker(host.get(), std::move(factory));
  base::RunLoop().RunUntilIdle();

  mojo::Remote<blink::mojom::SharedWorkerHost> worker_host;
  mojo::PendingReceiver<blink::mojom::SharedWorker> worker_receiver;
  ASSERT_TRUE(factory_impl.CheckReceivedCreateSharedWorker(
      host->instance().url(), host->instance().name(),
      host->content_security_policies(), &worker_host, &worker_receiver));
  MockSharedWorker worker(std::move(worker_receiver));

  worker_host->OnScriptLoadFailed("load failed");
  worker_host.FlushForTesting();
  ASSERT_TRUE(host);

  task_environment_.FastForwardBy(base::Seconds(10));
  log.StopCapturingLogs();
}

TEST_F(SharedWorkerHostStartupWatchdogTest, StoppedOnHostDestruction) {
  base::test::MockLog log;
  RegisterDefaultLogHandler(log);
  ExpectNoWatchdogLog(log);
  log.StartCapturingLogs();

  base::WeakPtr<SharedWorkerHost> host = CreateWebUIHost();
  service_.DestroyHost(host.get());
  base::RunLoop().RunUntilIdle();
  ASSERT_FALSE(host);

  task_environment_.FastForwardBy(base::Seconds(10));
  log.StopCapturingLogs();
}
#endif  // BUILDFLAG(IS_CHROMEOS)

namespace {

class NoStrictSiteIsolationBrowserClient : public TestContentBrowserClient {
 public:
  bool ShouldEnableStrictSiteIsolation() override { return false; }
};

class ScopedBrowserClient {
 public:
  explicit ScopedBrowserClient(ContentBrowserClient* client)
      : previous_client_(SetBrowserClientForTesting(client)) {}
  ~ScopedBrowserClient() { SetBrowserClientForTesting(previous_client_); }

 private:
  raw_ptr<ContentBrowserClient> previous_client_;
};

}  // namespace

TEST_F(
    SharedWorkerHostTest,
    CreateNetworkFactoryParamsForSubresources_UnlockedProcessRestrictsOriginLock) {
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->RemoveSwitch(
      switches::kSitePerProcess);
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{features::kDefaultSiteInstanceGroups},
      /*disabled_features=*/{features::kOriginKeyedProcessesByDefault,
                             features::kStrictOriginIsolation});
  NoStrictSiteIsolationBrowserClient browser_client;
  ScopedBrowserClient scoped_browser_client(&browser_client);

  ASSERT_FALSE(SiteIsolationPolicy::UseDedicatedProcessesForAllSites());

  auto* policy = ChildProcessSecurityPolicyImpl::GetInstance();
  const GURL kIsolatedSiteUrl("https://isolated.example.com/");
  const url::Origin kIsolatedOrigin = url::Origin::Create(kIsolatedSiteUrl);
  policy->AddFutureIsolatedOrigins(
      {kIsolatedOrigin}, ChildProcessSecurityPolicy::IsolatedOriginSource::TEST,
      &browser_context_);

  // Allocate an unlocked default-group SiteInstance and process.
  scoped_refptr<SiteInstanceImpl> unlocked_si =
      SiteInstanceImpl::CreateForTesting(&browser_context_,
                                         GURL("https://other.example.com/"));
  RenderProcessHost* unlocked_rph = unlocked_si->GetOrCreateProcessForTesting();
  ASSERT_TRUE(unlocked_rph->Init());
  ASSERT_FALSE(unlocked_rph->GetProcessLock().IsLockedToSite());
  ASSERT_FALSE(
      policy->CanCommitNewOrigin(unlocked_rph->GetID(), kIsolatedOrigin));

  // Allocate a locked SiteInstance and process for `kIsolatedOrigin`.
  scoped_refptr<SiteInstanceImpl> locked_si =
      SiteInstanceImpl::CreateForTesting(&browser_context_, kIsolatedSiteUrl);
  RenderProcessHost* locked_rph = locked_si->GetOrCreateProcessForTesting();
  ASSERT_TRUE(locked_rph->Init());
  ASSERT_TRUE(locked_rph->GetProcessLock().IsLockedToSite());
  ASSERT_TRUE(policy->CanCommitNewOrigin(locked_rph->GetID(), kIsolatedOrigin));

  const GURL kDataWorkerUrl("data:text/javascript,");
  blink::StorageKey creator_storage_key =
      blink::StorageKey::CreateFirstParty(kIsolatedOrigin);

  // 1. Whether `is_opaque_origin_enabled` is false or true, a host bound to an
  // unlocked process without access to `kIsolatedOrigin` must clamp the
  // subresource factory's initiator lock and IsolationInfo to a precursorless
  // opaque origin, require cross-site cookie semantics, and clear
  // `SiteForCookies`.
  for (bool is_opaque_origin_enabled : {false, true}) {
    blink::StorageKey worker_storage_key = CalculateWorkerStorageKey(
        kDataWorkerUrl, creator_storage_key, is_opaque_origin_enabled);
    url::Origin renderer_origin = CalculateWorkerRendererOrigin(
        kDataWorkerUrl, worker_storage_key, is_opaque_origin_enabled);
    SharedWorkerInstance unlocked_instance(
        kDataWorkerUrl, blink::mojom::ScriptType::kModule,
        network::mojom::CredentialsMode::kSameOrigin, "unlocked-worker",
        creator_storage_key, worker_storage_key, renderer_origin,
        blink::mojom::SharedWorkerCreationContextType::kSecure,
        blink::mojom::SharedWorkerSameSiteCookies::kAll,
        /*extended_lifetime=*/false,
        network::PermissionsPolicyFeaturesBitset());
    auto unlocked_host = std::make_unique<SharedWorkerHost>(
        &service_, unlocked_instance, unlocked_si,
        std::vector<network::mojom::ContentSecurityPolicyPtr>(),
        base::MakeRefCounted<PolicyContainerHost>(),
        net::StorageAccessApiStatus::kNone);
    unlocked_host->set_client_security_state_for_testing(
        network::mojom::ClientSecurityState::New());

    network::mojom::URLLoaderFactoryParamsPtr unlocked_params =
        unlocked_host->CreateNetworkFactoryParamsForSubresources();
    ASSERT_TRUE(unlocked_params->request_initiator_origin_lock.has_value());
    EXPECT_TRUE(unlocked_params->request_initiator_origin_lock->opaque());
    EXPECT_FALSE(unlocked_params->request_initiator_origin_lock
                     ->GetTupleOrPrecursorTupleIfOpaque()
                     .IsValid());
    EXPECT_TRUE(unlocked_params->require_cross_site_request_for_cookies);
    EXPECT_TRUE(unlocked_params->isolation_info.site_for_cookies().IsNull());
    ASSERT_TRUE(unlocked_params->isolation_info.top_frame_origin().has_value());
    EXPECT_TRUE(unlocked_params->isolation_info.top_frame_origin()->opaque());
    ASSERT_TRUE(unlocked_params->isolation_info.frame_origin().has_value());
    EXPECT_TRUE(unlocked_params->isolation_info.frame_origin()->opaque());
    EXPECT_TRUE(
        unlocked_params->isolation_info.network_isolation_key().IsTransient());
    EXPECT_TRUE(unlocked_host->GetWorkerStorageKey().origin().opaque());
    EXPECT_FALSE(unlocked_host->GetWorkerStorageKey()
                     .origin()
                     .GetTupleOrPrecursorTupleIfOpaque()
                     .IsValid());
  }

  // 2. Positive control: when the host runs in a process locked to
  // `kIsolatedOrigin`, `request_initiator_origin_lock` stays `kIsolatedOrigin`
  // so module worker static imports continue to work.
  blink::StorageKey default_worker_storage_key = CalculateWorkerStorageKey(
      kDataWorkerUrl, creator_storage_key, /*is_opaque_origin_enabled=*/true);
  url::Origin default_renderer_origin =
      CalculateWorkerRendererOrigin(kDataWorkerUrl, default_worker_storage_key,
                                    /*is_opaque_origin_enabled=*/true);
  SharedWorkerInstance locked_instance(
      kDataWorkerUrl, blink::mojom::ScriptType::kModule,
      network::mojom::CredentialsMode::kSameOrigin, "locked-worker",
      creator_storage_key, default_worker_storage_key, default_renderer_origin,
      blink::mojom::SharedWorkerCreationContextType::kSecure,
      blink::mojom::SharedWorkerSameSiteCookies::kAll,
      /*extended_lifetime=*/false, network::PermissionsPolicyFeaturesBitset());
  auto locked_host = std::make_unique<SharedWorkerHost>(
      &service_, locked_instance, locked_si,
      std::vector<network::mojom::ContentSecurityPolicyPtr>(),
      base::MakeRefCounted<PolicyContainerHost>(),
      net::StorageAccessApiStatus::kNone);
  locked_host->set_client_security_state_for_testing(
      network::mojom::ClientSecurityState::New());

  network::mojom::URLLoaderFactoryParamsPtr locked_params =
      locked_host->CreateNetworkFactoryParamsForSubresources();
  EXPECT_EQ(locked_params->request_initiator_origin_lock, kIsolatedOrigin);
  EXPECT_FALSE(locked_params->require_cross_site_request_for_cookies);
}

TEST_F(SharedWorkerHostTest, Start_UnlockedProcessRestrictsCapabilities) {
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->RemoveSwitch(
      switches::kSitePerProcess);
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{features::kDefaultSiteInstanceGroups},
      /*disabled_features=*/{features::kOriginKeyedProcessesByDefault,
                             features::kStrictOriginIsolation});
  NoStrictSiteIsolationBrowserClient browser_client;
  ScopedBrowserClient scoped_browser_client(&browser_client);
  SiteIsolationPolicy::DisableFlagCachingForTesting();

  ASSERT_FALSE(SiteIsolationPolicy::UseDedicatedProcessesForAllSites());

  auto* policy = ChildProcessSecurityPolicyImpl::GetInstance();
  const GURL kIsolatedSiteUrl("https://isolated.example.com/");
  const url::Origin kIsolatedOrigin = url::Origin::Create(kIsolatedSiteUrl);
  policy->AddFutureIsolatedOrigins(
      {kIsolatedOrigin}, ChildProcessSecurityPolicy::IsolatedOriginSource::TEST,
      &browser_context_);

  scoped_refptr<SiteInstanceImpl> unlocked_si =
      SiteInstanceImpl::CreateForTesting(&browser_context_,
                                         GURL("https://other.example.com/"));
  RenderProcessHost* unlocked_rph = unlocked_si->GetOrCreateProcessForTesting();
  ASSERT_TRUE(unlocked_rph->Init());
  ASSERT_FALSE(unlocked_rph->GetProcessLock().IsLockedToSite());
  ASSERT_FALSE(
      policy->CanCommitNewOrigin(unlocked_rph->GetID(), kIsolatedOrigin));

  const GURL kDataWorkerUrl("data:text/javascript,");
  blink::StorageKey creator_storage_key =
      blink::StorageKey::CreateFirstParty(kIsolatedOrigin);
  blink::StorageKey worker_storage_key = CalculateWorkerStorageKey(
      kDataWorkerUrl, creator_storage_key, /*is_opaque_origin_enabled=*/true);
  url::Origin renderer_origin = CalculateWorkerRendererOrigin(
      kDataWorkerUrl, worker_storage_key, /*is_opaque_origin_enabled=*/true);
  SharedWorkerInstance instance(
      kDataWorkerUrl, blink::mojom::ScriptType::kClassic,
      network::mojom::CredentialsMode::kSameOrigin, "restricted-worker",
      creator_storage_key, worker_storage_key, renderer_origin,
      blink::mojom::SharedWorkerCreationContextType::kSecure,
      blink::mojom::SharedWorkerSameSiteCookies::kAll,
      /*extended_lifetime=*/false, network::PermissionsPolicyFeaturesBitset());
  auto host = std::make_unique<SharedWorkerHost>(
      &service_, instance, unlocked_si,
      std::vector<network::mojom::ContentSecurityPolicyPtr>(),
      base::MakeRefCounted<PolicyContainerHost>(),
      net::StorageAccessApiStatus::kNone);
  host->set_client_security_state_for_testing(
      network::mojom::ClientSecurityState::New());

  EXPECT_TRUE(host->ShouldRestrictCreatorOriginForProcess());
  EXPECT_TRUE(host->RequiresCrossSiteRequestForCookies());
  net::IsolationInfo ws_isolation_info =
      host->ComputeIsolationInfoForNetworkRequest(
          /*is_websocket_request=*/true);
  EXPECT_TRUE(ws_isolation_info.site_for_cookies().IsNull());
  EXPECT_TRUE(ws_isolation_info.network_isolation_key().IsTransient());

  mojo::PendingRemote<blink::mojom::SharedWorkerFactory> factory;
  MockSharedWorkerFactory factory_impl(
      factory.InitWithNewPipeAndPassReceiver());
  auto response_head = network::mojom::URLResponseHead::New();
  response_head->parsed_headers = network::mojom::ParsedHeaders::New();
  std::ignore = response_head->cache_storage_side_data_writer
                    .InitWithNewPipeAndPassReceiver();

  StartWorker(host.get(), std::move(factory), kDataWorkerUrl,
              std::move(response_head));
  EXPECT_FALSE(HasServiceWorkerHandle(host.get()));
  base::RunLoop().RunUntilIdle();

  mojo::Remote<blink::mojom::SharedWorkerHost> worker_host;
  mojo::PendingReceiver<blink::mojom::SharedWorker> worker_receiver;
  blink::mojom::WorkerMainScriptLoadParamsPtr main_script_load_params;
  EXPECT_TRUE(factory_impl.CheckReceivedCreateSharedWorker(
      host->instance().url(), host->instance().name(),
      host->content_security_policies(), &worker_host, &worker_receiver,
      &main_script_load_params));
  ASSERT_TRUE(main_script_load_params);
  ASSERT_TRUE(main_script_load_params->response_head);
  EXPECT_FALSE(main_script_load_params->response_head
                   ->cache_storage_side_data_writer.is_valid());
}

TEST_F(SharedWorkerHostTest, PermissionsPolicyCSPSandboxedOpaqueOrigin) {
  base::test::ScopedFeatureList feature_list(
      blink::features::kPermissionsPolicyForSharedWorkers);

  const url::Origin kWorkerOrigin = url::Origin::Create(kWorkerUrl);
  blink::StorageKey storage_key =
      blink::StorageKey::CreateFirstParty(kWorkerOrigin);
  network::PermissionsPolicyFeaturesBitset allow_parameter;
  allow_parameter.Add(network::mojom::PermissionsPolicyFeature::kSerial);
  allow_parameter.Add(network::mojom::PermissionsPolicyFeature::kUsb);

  SharedWorkerInstance instance(
      kWorkerUrl, blink::mojom::ScriptType::kClassic,
      network::mojom::CredentialsMode::kSameOrigin, "name", storage_key,
      storage_key, kWorkerOrigin,
      blink::mojom::SharedWorkerCreationContextType::kSecure,
      blink::mojom::SharedWorkerSameSiteCookies::kAll,
      /*extended_lifetime=*/false, allow_parameter);
  auto host = std::make_unique<SharedWorkerHost>(
      &service_, instance, site_instance_,
      std::vector<network::mojom::ContentSecurityPolicyPtr>(),
      base::MakeRefCounted<PolicyContainerHost>(),
      net::StorageAccessApiStatus::kNone);

  auto response_head = network::mojom::URLResponseHead::New();
  response_head->parsed_headers = network::mojom::ParsedHeaders::New();
  auto csp = network::mojom::ContentSecurityPolicy::New();
  csp->self_origin = network::mojom::CSPSource::New();
  csp->header = network::mojom::ContentSecurityPolicyHeader::New();
  csp->sandbox = network::mojom::WebSandboxFlags::kOrigin;
  response_head->parsed_headers->content_security_policy.push_back(
      std::move(csp));

  mojo::PendingRemote<blink::mojom::SharedWorkerFactory> factory;
  MockSharedWorkerFactory factory_impl(
      factory.InitWithNewPipeAndPassReceiver());
  base::RunLoop run_loop;
  factory_impl.SetCreateWorkerCallback(run_loop.QuitClosure());
  StartWorker(host.get(), std::move(factory),
              GURL("https://www.example.com/w.js"), std::move(response_head));
  run_loop.Run();
  ASSERT_TRUE(host->GetWorkerStorageKey().origin().opaque());

  mojo::Remote<blink::mojom::SharedWorkerHost> worker_host;
  mojo::PendingReceiver<blink::mojom::SharedWorker> worker_receiver;
  ASSERT_TRUE(factory_impl.CheckReceivedCreateSharedWorker(
      host->instance().url(), host->instance().name(),
      host->content_security_policies(), &worker_host, &worker_receiver));
  MockSharedWorker worker(std::move(worker_receiver));

  // Verify SetPermissionsPolicyHeader() evaluates declarations against the
  // worker's derived opaque `renderer_origin_` rather than the pre-sandbox
  // `instance_.renderer_origin()`:
  network::ParsedPermissionsPolicy header_policy(2);
  header_policy[0].feature = network::mojom::PermissionsPolicyFeature::kSerial;
  header_policy[0].allowed_origins.push_back(
      *network::OriginWithPossibleWildcards::FromOrigin(kWorkerOrigin));
  header_policy[1].feature = network::mojom::PermissionsPolicyFeature::kUsb;
  header_policy[1].self_if_matches = host->GetWorkerStorageKey().origin();
  worker_host->SetPermissionsPolicyHeader(header_policy);
  worker_host.FlushForTesting();

  // Serial should not match the opaque origin.
  EXPECT_FALSE(host->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kSerial));
  // Usb should match the opaque origin (since it's parsed by Blink with
  // `self_if_matches` set to the opaque worker origin).
  EXPECT_TRUE(
      host->IsFeatureEnabled(network::mojom::PermissionsPolicyFeature::kUsb));
}

TEST_F(SharedWorkerHostTest, CSPSandboxedOpaqueOriginFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      blink::features::kCSPSandboxedWorkerOpaqueOrigin);

  base::WeakPtr<SharedWorkerHost> host = CreateHost();
  mojo::PendingRemote<blink::mojom::SharedWorkerFactory> factory;
  MockSharedWorkerFactory factory_impl(
      factory.InitWithNewPipeAndPassReceiver());

  auto response_head = network::mojom::URLResponseHead::New();
  response_head->parsed_headers = network::mojom::ParsedHeaders::New();
  auto csp = network::mojom::ContentSecurityPolicy::New();
  csp->self_origin = network::mojom::CSPSource::New();
  csp->header = network::mojom::ContentSecurityPolicyHeader::New();
  csp->sandbox = network::mojom::WebSandboxFlags::kOrigin;
  response_head->parsed_headers->content_security_policy.push_back(
      std::move(csp));

  StartWorker(host.get(), std::move(factory),
              GURL("https://www.example.com/w.js"), std::move(response_head));

  // The worker should not be sandboxed to an opaque origin when the feature is
  // disabled.
  EXPECT_FALSE(host->GetWorkerStorageKey().origin().opaque());
  EXPECT_FALSE(host->RequiresCrossSiteRequestForCookies());
}

TEST_F(SharedWorkerHostTest, DataUrlSharedWorkerClearsStorageAccessApiStatus) {
  const GURL kDataWorkerUrl("data:text/javascript,");
  base::WeakPtr<SharedWorkerHost> host = CreateHostWithParams(
      blink::mojom::SharedWorkerSameSiteCookies::kAll,
      /*extended_lifetime=*/false, PolicyContainerPolicies(), kDataWorkerUrl,
      /*creator_origin_override=*/std::nullopt,
      net::StorageAccessApiStatus::kAccessViaAPI);
  ASSERT_TRUE(host->GetWorkerStorageKey().origin().opaque());

  mojo::PendingRemote<blink::mojom::SharedWorkerFactory> factory;
  MockSharedWorkerFactory factory_impl(
      factory.InitWithNewPipeAndPassReceiver());
  base::RunLoop create_worker_loop;
  factory_impl.SetCreateWorkerCallback(create_worker_loop.QuitClosure());
  StartWorker(host.get(), std::move(factory), kDataWorkerUrl);
  create_worker_loop.Run();

  EXPECT_EQ(factory_impl.last_storage_access_api_status(),
            net::StorageAccessApiStatus::kNone);
}

TEST_F(SharedWorkerHostTest,
       DataUrlSharedWorkerRendererOriginWhenOpaqueStorageKeyDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      blink::features::kDataUrlWorkerOpaqueOrigin);

  const GURL kDataWorkerUrl("data:text/javascript,");
  base::WeakPtr<SharedWorkerHost> host = CreateHostWithParams(
      blink::mojom::SharedWorkerSameSiteCookies::kAll,
      /*extended_lifetime=*/false, PolicyContainerPolicies(), kDataWorkerUrl);
  EXPECT_FALSE(host->GetWorkerStorageKey().origin().opaque());
  EXPECT_TRUE(host->GetWorkerRendererOrigin().opaque());
}

class SharedWorkerHostUkmRecorderFactoryTest
    : public SharedWorkerHostTest,
      public testing::WithParamInterface<bool> {
 public:
  SharedWorkerHostUkmRecorderFactoryTest()
      : SharedWorkerHostTest(base::test::TaskEnvironment::TimeSource::DEFAULT,
                             /*is_off_the_record=*/GetParam()) {}
};

TEST_P(SharedWorkerHostUkmRecorderFactoryTest,
       UkmRecorderFactoryNotBoundOffTheRecord) {
  const bool is_off_the_record = GetParam();
  ASSERT_EQ(browser_context_.IsOffTheRecord(), is_off_the_record);

  base::WeakPtr<SharedWorkerHost> host = CreateHost();
  mojo::PendingRemote<blink::mojom::SharedWorkerFactory> factory;
  MockSharedWorkerFactory factory_impl(
      factory.InitWithNewPipeAndPassReceiver());
  base::RunLoop start_run_loop;
  factory_impl.SetCreateWorkerCallback(start_run_loop.QuitClosure());
  StartWorker(host.get(), std::move(factory));
  start_run_loop.Run();

  mojo::Remote<blink::mojom::BrowserInterfaceBroker> broker(
      factory_impl.TakeBrowserInterfaceBroker());
  ASSERT_TRUE(broker.is_bound());

  mojo::Remote<ukm::mojom::UkmRecorderFactory> ukm_factory;
  broker->GetInterface(ukm_factory.BindNewPipeAndPassReceiver());
  broker.FlushForTesting();
  ukm_factory.FlushForTesting();
  EXPECT_EQ(ukm_factory.is_connected(), !is_off_the_record);
  // Dropping the receiver for off-the-record must not trigger a bad-message
  // disconnection of the `BrowserInterfaceBroker`.
  EXPECT_TRUE(broker.is_connected());
}

INSTANTIATE_TEST_SUITE_P(All,
                         SharedWorkerHostUkmRecorderFactoryTest,
                         testing::Bool());

}  // namespace content
