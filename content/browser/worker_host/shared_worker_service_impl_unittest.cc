// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/worker_host/shared_worker_service_impl.h"

#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>

#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/containers/queue.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "content/browser/back_forward_cache/back_forward_cache_impl.h"
#include "content/browser/embedder_isolation_info.h"
#include "content/browser/origin_agent_cluster_isolation_state.h"
#include "content/browser/process_lock.h"
#include "content/browser/renderer_host/frame_tree_node.h"
#include "content/browser/renderer_host/render_process_host_impl.h"
#include "content/browser/security/cpsp/child_process_security_policy_impl.h"
#include "content/browser/site_info.h"
#include "content/browser/site_instance_impl.h"
#include "content/browser/url_info.h"
#include "content/browser/web_exposed_isolation_info.h"
#include "content/browser/worker_host/mock_shared_worker.h"
#include "content/browser/worker_host/shared_worker_connector_impl.h"
#include "content/browser/worker_host/shared_worker_host.h"
#include "content/browser/worker_host/worker_util.h"
#include "content/common/content_navigation_policy.h"
#include "content/common/features.h"
#include "content/public/browser/back_forward_cache.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/shared_worker_instance.h"
#include "content/public/browser/site_isolation_policy.h"
#include "content/public/browser/spare_render_process_host_manager.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/common/content_client.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_content_browser_client.h"
#include "content/public/test/test_utils.h"
#include "content/test/fake_network_url_loader_factory.h"
#include "content/test/navigation_simulator_impl.h"
#include "content/test/render_document_feature.h"
#include "content/test/test_render_frame_host.h"
#include "content/test/test_render_view_host.h"
#include "content/test/test_web_contents.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "net/cookies/site_for_cookies.h"
#include "net/http/http_response_headers.h"
#include "net/storage_access_api/status.h"
#include "services/network/public/cpp/features.h"
#include "services/network/public/cpp/permissions_policy/permissions_policy_declaration.h"
#include "services/network/public/cpp/permissions_policy/permissions_policy_features_bitset.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/public/mojom/fetch_api.mojom.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom.h"
#include "services/network/public/mojom/web_sandbox_flags.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/frame/frame_policy.h"
#include "third_party/blink/public/common/messaging/message_port_channel.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/mojom/script/script_type.mojom.h"
#include "third_party/blink/public/mojom/worker/shared_worker_info.mojom.h"
#include "url/origin.h"
#include "url/url_constants.h"
#include "url/url_util.h"

using blink::MessagePortChannel;

namespace content {

namespace {

using ::testing::ElementsAre;

blink::mojom::SharedWorkerInfoPtr MakeSharedWorkerInfo(
    const GURL& url,
    const std::string& name) {
  auto options = blink::mojom::WorkerOptions::New();
  options->name = name;
  return blink::mojom::SharedWorkerInfo::New(
      url, std::move(options),
      std::vector<network::mojom::ContentSecurityPolicyPtr>(),
      blink::mojom::FetchClientSettingsObject::New(
          []() {
            auto policies = blink::mojom::PolicyContainerPolicies::New();
            policies->referrer_policy =
                network::mojom::ReferrerPolicy::kDefault;
            return policies;
          }(),
          GURL(), blink::mojom::InsecureRequestsPolicy::kDoNotUpgrade),
      /*outside_settings_reporter=*/mojo::NullRemote(),
      blink::mojom::SharedWorkerSameSiteCookies::kAll,
      /*extended_lifetime=*/false, network::PermissionsPolicyFeaturesBitset());
}

void ConnectToSharedWorkerWithContextType(
    mojo::Remote<blink::mojom::SharedWorkerConnector> connector,
    const GURL& url,
    const std::string& name,
    blink::mojom::SharedWorkerCreationContextType creation_context_type,
    MockSharedWorkerClient* client,
    MessagePortChannel* local_port,
    bool flush_connector = true) {
  blink::mojom::SharedWorkerInfoPtr info = MakeSharedWorkerInfo(url, name);

  blink::MessagePortDescriptorPair pipe;
  *local_port = MessagePortChannel(pipe.TakePort0());

  mojo::PendingRemote<blink::mojom::SharedWorkerClient> client_proxy;
  client->Bind(client_proxy.InitWithNewPipeAndPassReceiver());

  connector->Connect(std::move(info), std::move(client_proxy),
                     creation_context_type, pipe.TakePort1(),
                     mojo::NullRemote());
  if (flush_connector) {
    connector.FlushForTesting();
  }
}

void ConnectToSharedWorker(
    mojo::Remote<blink::mojom::SharedWorkerConnector> connector,
    const GURL& url,
    const std::string& name,
    MockSharedWorkerClient* client,
    MessagePortChannel* local_port,
    bool flush_connector = true) {
  ConnectToSharedWorkerWithContextType(
      std::move(connector), url, name,
      blink::mojom::SharedWorkerCreationContextType::kSecure, client,
      local_port, flush_connector);
}

class CallbackAllowSharedWorkerBrowserClient : public TestContentBrowserClient {
 public:
  explicit CallbackAllowSharedWorkerBrowserClient(
      base::RepeatingClosure on_allow_shared_worker,
      bool allow_result = true)
      : on_allow_shared_worker_(std::move(on_allow_shared_worker)),
        allow_result_(allow_result) {}

  void set_on_allow_shared_worker(
      base::RepeatingClosure on_allow_shared_worker) {
    on_allow_shared_worker_ = std::move(on_allow_shared_worker);
  }

  int call_count() const { return call_count_; }

  bool AllowSharedWorker(
      const GURL& worker_url,
      const net::SiteForCookies& site_for_cookies,
      const std::optional<url::Origin>& top_frame_origin,
      const std::string& name,
      const blink::StorageKey& storage_key,
      const blink::mojom::SharedWorkerSameSiteCookies same_site_cookies,
      BrowserContext* context,
      int render_process_id,
      int render_frame_id) override {
    ++call_count_;
    if (on_allow_shared_worker_) {
      on_allow_shared_worker_.Run();
    }
    return allow_result_;
  }

 private:
  base::RepeatingClosure on_allow_shared_worker_;
  bool allow_result_ = true;
  int call_count_ = 0;
};

}  // namespace

class SharedWorkerServiceImplTest : public RenderViewHostImplTestHarness {
 public:
  class MockRenderProcessHostFactoryForSharedWorker;

  class MockRenderProcessHostForSharedWorker : public MockRenderProcessHost {
   public:
    MockRenderProcessHostForSharedWorker(BrowserContext* browser_context,
                                         SharedWorkerServiceImplTest* test)
        : MockRenderProcessHost(browser_context), test_(test) {}

    ~MockRenderProcessHostForSharedWorker() override {}

    void BindReceiver(mojo::GenericPendingReceiver receiver) override {
      if (*receiver.interface_name() !=
          blink::mojom::SharedWorkerFactory::Name_) {
        return;
      }
      test_->BindSharedWorkerFactory(GetDeprecatedID(), receiver.PassPipe());
    }

    const raw_ptr<SharedWorkerServiceImplTest> test_;
  };

  class MockRenderProcessHostFactoryForSharedWorker
      : public MockRenderProcessHostFactory {
   public:
    explicit MockRenderProcessHostFactoryForSharedWorker(
        SharedWorkerServiceImplTest* test)
        : test_(test) {}

   protected:
    std::unique_ptr<MockRenderProcessHost> BuildRenderProcessHost(
        BrowserContext* browser_context,
        SiteInstance* site_instance) override {
      return std::make_unique<MockRenderProcessHostForSharedWorker>(
          browser_context, test_);
    }

   private:
    const raw_ptr<SharedWorkerServiceImplTest> test_;
  };

  SharedWorkerServiceImplTest(const SharedWorkerServiceImplTest&) = delete;
  SharedWorkerServiceImplTest& operator=(const SharedWorkerServiceImplTest&) =
      delete;

  mojo::Remote<blink::mojom::SharedWorkerConnector> MakeSharedWorkerConnector(
      RenderFrameHost& render_frame_host) {
    mojo::Remote<blink::mojom::SharedWorkerConnector> connector;
    SharedWorkerConnectorImpl::Create(render_frame_host,
                                      connector.BindNewPipeAndPassReceiver());
    return connector;
  }

  // Waits until a mojo::PendingReceiver<blink::mojom::SharedWorkerFactory>
  // is received. Return a pair of the receiver and the process id.
  std::pair<mojo::PendingReceiver<blink::mojom::SharedWorkerFactory>, int>
  WaitForFactoryReceiver() {
    if (factorys_receivers_.empty()) {
      base::RunLoop run_loop;
      factory_receiver_callback_ = run_loop.QuitClosure();
      run_loop.Run();
    }

    DCHECK(!factorys_receivers_.empty());
    auto rv = std::move(factorys_receivers_.front());
    factorys_receivers_.pop();
    return rv;
  }

  // Receives a PendingReceiver<blink::mojom::SharedWorkerFactory>.
  void BindSharedWorkerFactory(int process_id,
                               mojo::ScopedMessagePipeHandle handle) {
    if (factory_receiver_callback_) {
      std::move(factory_receiver_callback_).Run();
    }

    factorys_receivers_.emplace(std::move(handle), process_id);
  }

  std::unique_ptr<TestWebContents> CreateWebContents(const GURL& url) {
    std::unique_ptr<TestWebContents> web_contents(TestWebContents::Create(
        browser_context_.get(),
        SiteInstanceImpl::Create(browser_context_.get())));
    web_contents->NavigateAndCommit(url);
    return web_contents;
  }

  base::WeakPtr<SharedWorkerServiceImpl> GetServiceWeakPtr(
      SharedWorkerServiceImpl* service) {
    return service->weak_factory_.GetWeakPtr();
  }

  SharedWorkerServiceImpl* GetSharedWorkerService() {
    return static_cast<SharedWorkerServiceImpl*>(
        browser_context_->GetDefaultStoragePartition()
            ->GetSharedWorkerService());
  }

  SharedWorkerHost* FindSharedWorkerHost(
      const GURL& url,
      const std::string& name,
      const blink::StorageKey& storage_key,
      blink::mojom::SharedWorkerSameSiteCookies same_site_cookies =
          blink::mojom::SharedWorkerSameSiteCookies::kAll) {
    return GetSharedWorkerService()->FindMatchingSharedWorkerHost(
        url, name, storage_key, same_site_cookies);
  }

  SharedWorkerHost* InsertSharedWorkerHostForTesting(
      const SharedWorkerInstance& instance,
      scoped_refptr<SiteInstanceImpl> site_instance,
      scoped_refptr<PolicyContainerHost> policy_container_host) {
    auto [it, inserted] = GetSharedWorkerService()->worker_hosts_.insert(
        std::make_unique<SharedWorkerHost>(
            GetSharedWorkerService(), instance, std::move(site_instance),
            std::vector<network::mojom::ContentSecurityPolicyPtr>{},
            std::move(policy_container_host),
            net::StorageAccessApiStatus::kNone));
    if (!inserted) {
      return nullptr;
    }
    SharedWorkerHost* host = it->get();
    GetSharedWorkerService()->shared_worker_hosts_[host->token()] = host;
    return host;
  }

  void ExpectDataWorkerConnectRejected(
      TestRenderFrameHost* rfh,
      const GURL& data_worker_url,
      const std::string& worker_name,
      const url::Origin* forbidden_origin = nullptr,
      bool ignore_isolated_processes = false) {
    SpareRenderProcessHostManager::Get().CleanupSparesForTesting();
    ASSERT_TRUE(SpareRenderProcessHostManager::Get().GetSpareIds().empty());
    const size_t initial_process_count =
        render_process_host_factory_->GetProcesses()->size();
    blink::mojom::SharedWorkerInfoPtr info =
        MakeSharedWorkerInfo(data_worker_url, worker_name);
    info->same_site_cookies = blink::mojom::SharedWorkerSameSiteCookies::kNone;
    blink::MessagePortDescriptorPair pipe;
    MockSharedWorkerClient client;
    mojo::PendingRemote<blink::mojom::SharedWorkerClient> client_proxy;
    client.Bind(client_proxy.InitWithNewPipeAndPassReceiver());
    mojo::Remote<blink::mojom::SharedWorkerConnector> connector =
        MakeSharedWorkerConnector(*rfh);
    connector->Connect(std::move(info), std::move(client_proxy),
                       blink::mojom::SharedWorkerCreationContextType::kSecure,
                       pipe.TakePort1(), mojo::NullRemote());
    connector.FlushForTesting();
    EXPECT_TRUE(base::test::RunUntil(
        [&]() { return client.CheckReceivedOnScriptLoadFailed(); }));

    EXPECT_FALSE(
        FindSharedWorkerHost(data_worker_url, worker_name, rfh->GetStorageKey(),
                             blink::mojom::SharedWorkerSameSiteCookies::kNone));
    EXPECT_EQ(render_process_host_factory_->GetProcesses()->size(),
              initial_process_count);
    if (forbidden_origin) {
      for (const auto& process :
           *render_process_host_factory_->GetProcesses()) {
        if (ignore_isolated_processes && process->GetProcessLock()
                                             .GetWebExposedIsolationInfo()
                                             .is_isolated()) {
          continue;
        }
        EXPECT_FALSE(
            CanWorkerProcessHostOrigin(process.get(), *forbidden_origin));
      }
    }
  }

 protected:
  SharedWorkerServiceImplTest() : browser_context_(new TestBrowserContext()) {}

  void SetUp() override {
    RenderViewHostImplTestHarness::SetUp();
    render_process_host_factory_ =
        std::make_unique<MockRenderProcessHostFactoryForSharedWorker>(this);
    RenderProcessHostImpl::set_render_process_host_factory_for_testing(
        render_process_host_factory_.get());

    fake_url_loader_factory_ = std::make_unique<FakeNetworkURLLoaderFactory>();
    url_loader_factory_wrapper_ =
        base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
            fake_url_loader_factory_.get());
    static_cast<SharedWorkerServiceImpl*>(
        browser_context_->GetDefaultStoragePartition()
            ->GetSharedWorkerService())
        ->SetURLLoaderFactoryForTesting(url_loader_factory_wrapper_);
  }

  void TearDown() override {
    if (url_loader_factory_wrapper_) {
      url_loader_factory_wrapper_->Detach();
    }
    render_process_host_factory_.reset();

    browser_context_.reset();
    RenderProcessHostImpl::set_render_process_host_factory_for_testing(nullptr);
    RenderViewHostImplTestHarness::TearDown();
  }

  std::unique_ptr<TestBrowserContext> browser_context_;

  // Holds pending receivers of SharedWorkerFactory.
  base::queue<
      std::pair<mojo::PendingReceiver<blink::mojom::SharedWorkerFactory>,
                int /* process_id */>>
      factorys_receivers_;

  // The callback is called when a pending receiver of SharedWorkerFactory is
  // received.
  base::OnceClosure factory_receiver_callback_;

  std::unique_ptr<MockRenderProcessHostFactoryForSharedWorker>
      render_process_host_factory_;

  std::unique_ptr<FakeNetworkURLLoaderFactory> fake_url_loader_factory_;
  scoped_refptr<network::WeakWrapperSharedURLLoaderFactory>
      url_loader_factory_wrapper_;
};

enum class ContextTypeTestCase {
  kMatch,
  kMismatchRendererSecure,
  kMismatchRendererNonsecure,
};

class SharedWorkerServiceImplCreationContextTest
    : public SharedWorkerServiceImplTest,
      public testing::WithParamInterface<
          std::tuple<bool, ContextTypeTestCase>> {
 public:
  SharedWorkerServiceImplCreationContextTest() {
    if (is_flag_enabled()) {
      feature_list_.InitAndEnableFeature(
          features::kSharedWorkerSecureContextDerivationFromBrowser);
    } else {
      feature_list_.InitAndDisableFeature(
          features::kSharedWorkerSecureContextDerivationFromBrowser);
    }
  }

  bool is_flag_enabled() const { return std::get<0>(GetParam()); }
  ContextTypeTestCase test_case() const { return std::get<1>(GetParam()); }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(SharedWorkerServiceImplTest, BasicTest) {
  std::unique_ptr<TestWebContents> web_contents =
      CreateWebContents(GURL("http://example.com/"));
  TestRenderFrameHost* render_frame_host = web_contents->GetPrimaryMainFrame();
  MockRenderProcessHost* renderer_host = render_frame_host->GetProcess();
  const int process_id = renderer_host->GetDeprecatedID();
  renderer_host->OverrideBinderForTesting(
      blink::mojom::SharedWorkerFactory::Name_,
      base::BindRepeating(&SharedWorkerServiceImplTest::BindSharedWorkerFactory,
                          base::Unretained(this), process_id));

  MockSharedWorkerClient client;
  MessagePortChannel local_port;
  const GURL kUrl("http://example.com/w.js");
  ConnectToSharedWorker(MakeSharedWorkerConnector(*render_frame_host), kUrl,
                        "name", &client, &local_port);

  mojo::PendingReceiver<blink::mojom::SharedWorkerFactory> factory_receiver;
  std::tie(factory_receiver, std::ignore) = WaitForFactoryReceiver();
  MockSharedWorkerFactory factory(std::move(factory_receiver));
  base::RunLoop().RunUntilIdle();

  mojo::Remote<blink::mojom::SharedWorkerHost> worker_host;
  mojo::PendingReceiver<blink::mojom::SharedWorker> worker_receiver;
  EXPECT_TRUE(factory.CheckReceivedCreateSharedWorker(
      kUrl, "name", std::vector<network::mojom::ContentSecurityPolicyPtr>(),
      &worker_host, &worker_receiver));
  MockSharedWorker worker(std::move(worker_receiver));
  base::RunLoop().RunUntilIdle();

  int connection_request_id;
  MessagePortChannel port;
  EXPECT_TRUE(worker.CheckReceivedConnect(&connection_request_id, &port));

  EXPECT_TRUE(client.CheckReceivedOnCreated());

  // Simulate events the shared worker would send.

  // Create message pipes. We may need to keep |devtools_agent_receiver| and
  // |devtools_agent_host_remote| if we want not to invoke connection error
  // handlers.
  mojo::PendingRemote<blink::mojom::DevToolsAgent> devtools_agent_remote;
  mojo::PendingReceiver<blink::mojom::DevToolsAgent> devtools_agent_receiver =
      devtools_agent_remote.InitWithNewPipeAndPassReceiver();
  mojo::PendingRemote<blink::mojom::DevToolsAgentHost>
      devtools_agent_host_remote;
  worker_host->OnReadyForInspection(
      std::move(devtools_agent_remote),
      devtools_agent_host_remote.InitWithNewPipeAndPassReceiver());

  worker_host->OnConnected(connection_request_id);

  base::RunLoop().RunUntilIdle();

  auto feature3 = blink::mojom::WebFeature::kCoepNoneSharedWorker;
  worker_host->OnFeatureUsed(feature3);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(client.CheckReceivedOnFeatureUsed(feature3));

  // Verify that |port| corresponds to |connector->local_port()|.
  std::string expected_message("test1");
  EXPECT_TRUE(mojo::test::WriteTextMessage(
      local_port.GetHandle().handle().get(), expected_message));
  std::string received_message;
  EXPECT_TRUE(mojo::test::ReadTextMessage(port.GetHandle().handle().get(),
                                          &received_message));
  EXPECT_EQ(expected_message, received_message);

  // Send feature from shared worker to host.
  auto feature1 = static_cast<blink::mojom::WebFeature>(124);
  worker_host->OnFeatureUsed(feature1);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(client.CheckReceivedOnFeatureUsed(feature1));

  // A message should be sent only one time per feature.
  worker_host->OnFeatureUsed(feature1);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(client.CheckNotReceivedOnFeatureUsed());

  // Send another feature.
  auto feature2 = static_cast<blink::mojom::WebFeature>(901);
  worker_host->OnFeatureUsed(feature2);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(client.CheckReceivedOnFeatureUsed(feature2));

  // Tear down the worker host.
  worker_host->OnContextClosed();
  base::RunLoop().RunUntilIdle();
}

// Tests for the Storage Access API status that is sent to the renderer when a
// shared worker is started. Workers created via
// `StorageAccessHandle.SharedWorker()` pass a `storage_key_override` and must
// be started with `kAccessViaAPI`, so that `WorkerFetchContext` marks their
// subresource requests as eligible to use the storage-access grant.
class SharedWorkerServiceImplStorageAccessApiStatusTest
    : public SharedWorkerServiceImplTest {
 protected:
  // Connects to a new shared worker from a main frame, optionally with a
  // first-party `storage_key_override`, and returns the
  // `storage_access_api_status` the browser sent in CreateSharedWorker().
  std::optional<net::StorageAccessApiStatus>
  ConnectAndGetStorageAccessApiStatus(bool use_storage_key_override) {
    std::unique_ptr<TestWebContents> web_contents =
        CreateWebContents(GURL("https://example.com/"));
    TestRenderFrameHost* render_frame_host =
        web_contents->GetPrimaryMainFrame();
    MockRenderProcessHost* renderer_host = render_frame_host->GetProcess();
    const int process_id = renderer_host->GetDeprecatedID();
    renderer_host->OverrideBinderForTesting(
        blink::mojom::SharedWorkerFactory::Name_,
        base::BindRepeating(
            &SharedWorkerServiceImplTest::BindSharedWorkerFactory,
            base::Unretained(this), process_id));

    // `SharedWorkerServiceImpl::ConnectToWorker()` requires the override to be
    // the first-party version of the creator's storage key.
    std::optional<blink::StorageKey> storage_key_override;
    if (use_storage_key_override) {
      storage_key_override = blink::StorageKey::CreateFirstParty(
          render_frame_host->GetStorageKey().origin());
    }

    // Call ConnectToWorker() directly, since the SharedWorkerConnectorImpl
    // factory that takes a `storage_key_override` is restricted to
    // StorageAccessHandle.
    MockSharedWorkerClient client;
    mojo::PendingRemote<blink::mojom::SharedWorkerClient> client_remote;
    client.Bind(client_remote.InitWithNewPipeAndPassReceiver());
    blink::MessagePortDescriptorPair pipe;
    MessagePortChannel local_port(pipe.TakePort0());
    const GURL kUrl("https://example.com/w.js");
    static_cast<SharedWorkerServiceImpl*>(
        browser_context_->GetDefaultStoragePartition()
            ->GetSharedWorkerService())
        ->ConnectToWorker(
            render_frame_host->GetGlobalId(),
            MakeSharedWorkerInfo(kUrl, "name"), std::move(client_remote),
            blink::mojom::SharedWorkerCreationContextType::kSecure,
            MessagePortChannel(pipe.TakePort1()),
            /*blob_url_loader_factory=*/nullptr, storage_key_override);

    mojo::PendingReceiver<blink::mojom::SharedWorkerFactory> factory_receiver;
    std::tie(factory_receiver, std::ignore) = WaitForFactoryReceiver();
    MockSharedWorkerFactory factory(std::move(factory_receiver));
    EXPECT_TRUE(base::test::RunUntil(
        [&] { return factory.last_storage_access_api_status().has_value(); }));

    mojo::Remote<blink::mojom::SharedWorkerHost> worker_host;
    mojo::PendingReceiver<blink::mojom::SharedWorker> worker_receiver;
    EXPECT_TRUE(factory.CheckReceivedCreateSharedWorker(
        kUrl, "name", std::vector<network::mojom::ContentSecurityPolicyPtr>(),
        &worker_host, &worker_receiver));
    return factory.last_storage_access_api_status();
  }
};

TEST_F(SharedWorkerServiceImplStorageAccessApiStatusTest,
       NoStorageKeyOverride) {
  EXPECT_EQ(ConnectAndGetStorageAccessApiStatus(
                /*use_storage_key_override=*/false),
            net::StorageAccessApiStatus::kNone);
}

TEST_F(SharedWorkerServiceImplStorageAccessApiStatusTest,
       WithStorageKeyOverride) {
  EXPECT_EQ(ConnectAndGetStorageAccessApiStatus(
                /*use_storage_key_override=*/true),
            net::StorageAccessApiStatus::kAccessViaAPI);
}

// Tests that the shared worker will not be started if the hosting web contents
// is destroyed while the script is being fetched.
TEST_F(SharedWorkerServiceImplTest, WebContentsDestroyed) {
  std::unique_ptr<TestWebContents> web_contents =
      CreateWebContents(GURL("http://example.com/"));
  TestRenderFrameHost* render_frame_host = web_contents->GetPrimaryMainFrame();
  MockRenderProcessHost* renderer_host = render_frame_host->GetProcess();
  const int process_id = renderer_host->GetDeprecatedID();
  renderer_host->OverrideBinderForTesting(
      blink::mojom::SharedWorkerFactory::Name_,
      base::BindRepeating(&SharedWorkerServiceImplTest::BindSharedWorkerFactory,
                          base::Unretained(this), process_id));

  MockSharedWorkerClient client;
  MessagePortChannel local_port;
  const GURL kUrl("http://example.com/w.js");
  ConnectToSharedWorker(MakeSharedWorkerConnector(*render_frame_host), kUrl,
                        "name", &client, &local_port,
                        /*flush_connector=*/false);

  // Now asynchronously destroy |web_contents| so that the startup sequence at
  // least reaches SharedWorkerServiceImpl::StartWorker().
  base::SequencedTaskRunner::GetCurrentDefault()->DeleteSoon(
      FROM_HERE, std::move(web_contents));

  base::RunLoop().RunUntilIdle();

  // The shared worker creation failed, which means the client never connects
  // and receives OnScriptLoadFailed().
  EXPECT_TRUE(client.CheckReceivedOnCreated());
  EXPECT_FALSE(client.CheckReceivedOnConnected({}));
  EXPECT_TRUE(client.CheckReceivedOnScriptLoadFailed());
}

TEST_F(SharedWorkerServiceImplTest, TwoRendererTest) {
  // The first renderer host.
  std::unique_ptr<TestWebContents> web_contents0 =
      CreateWebContents(GURL("http://example.com/"));
  TestRenderFrameHost* render_frame_host0 =
      web_contents0->GetPrimaryMainFrame();
  MockRenderProcessHost* renderer_host0 = render_frame_host0->GetProcess();

  MockSharedWorkerClient client0;
  MessagePortChannel local_port0;
  const GURL kUrl("http://example.com/w.js");
  ConnectToSharedWorker(MakeSharedWorkerConnector(*render_frame_host0), kUrl,
                        "name", &client0, &local_port0);

  base::RunLoop().RunUntilIdle();

  auto [factory_receiver, process_id] = WaitForFactoryReceiver();
  // Currently shared worker is created in the same process with the creator's
  // process by default.
  EXPECT_EQ(renderer_host0->GetDeprecatedID(), process_id);

  MockSharedWorkerFactory factory(std::move(factory_receiver));
  base::RunLoop().RunUntilIdle();

  mojo::Remote<blink::mojom::SharedWorkerHost> worker_host;
  mojo::PendingReceiver<blink::mojom::SharedWorker> worker_receiver;
  EXPECT_TRUE(factory.CheckReceivedCreateSharedWorker(
      kUrl, "name", std::vector<network::mojom::ContentSecurityPolicyPtr>(),
      &worker_host, &worker_receiver));
  MockSharedWorker worker(std::move(worker_receiver));
  base::RunLoop().RunUntilIdle();

  int connection_request_id0;
  MessagePortChannel port0;
  EXPECT_TRUE(worker.CheckReceivedConnect(&connection_request_id0, &port0));

  EXPECT_TRUE(client0.CheckReceivedOnCreated());

  // Simulate events the shared worker would send.

  // Create message pipes. We may need to keep |devtools_agent_receiver| and
  // |devtools_agent_host_remote| if we want not to invoke connection error
  // handlers.
  mojo::PendingRemote<blink::mojom::DevToolsAgent> devtools_agent_remote;
  mojo::PendingReceiver<blink::mojom::DevToolsAgent> devtools_agent_receiver =
      devtools_agent_remote.InitWithNewPipeAndPassReceiver();
  mojo::PendingRemote<blink::mojom::DevToolsAgentHost>
      devtools_agent_host_remote;
  worker_host->OnReadyForInspection(
      std::move(devtools_agent_remote),
      devtools_agent_host_remote.InitWithNewPipeAndPassReceiver());
  worker_host->OnConnected(connection_request_id0);

  base::RunLoop().RunUntilIdle();

  auto feature4 = blink::mojom::WebFeature::kCoepNoneSharedWorker;
  worker_host->OnFeatureUsed(feature4);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(client0.CheckReceivedOnFeatureUsed(feature4));

  // Verify that |port0| corresponds to |connector0->local_port()|.
  std::string expected_message0("test1");
  EXPECT_TRUE(mojo::test::WriteTextMessage(
      local_port0.GetHandle().handle().get(), expected_message0));
  std::string received_message0;
  EXPECT_TRUE(mojo::test::ReadTextMessage(port0.GetHandle().handle().get(),
                                          &received_message0));
  EXPECT_EQ(expected_message0, received_message0);

  auto feature1 = static_cast<blink::mojom::WebFeature>(124);
  worker_host->OnFeatureUsed(feature1);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(client0.CheckReceivedOnFeatureUsed(feature1));
  auto feature2 = static_cast<blink::mojom::WebFeature>(901);
  worker_host->OnFeatureUsed(feature2);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(client0.CheckReceivedOnFeatureUsed(feature2));

  // Only a single worker instance in process 0.
  EXPECT_EQ(1u, renderer_host0->GetWorkerRefCount());

  // The second renderer host.
  std::unique_ptr<TestWebContents> web_contents1 =
      CreateWebContents(GURL("http://example.com/"));
  TestRenderFrameHost* render_frame_host1 =
      web_contents1->GetPrimaryMainFrame();
  MockRenderProcessHost* renderer_host1 = render_frame_host1->GetProcess();

  MockSharedWorkerClient client1;
  MessagePortChannel local_port1;
  ConnectToSharedWorker(MakeSharedWorkerConnector(*render_frame_host1), kUrl,
                        "name", &client1, &local_port1);

  base::RunLoop().RunUntilIdle();

  // Should not have tried to create a new shared worker.
  EXPECT_TRUE(factorys_receivers_.empty());

  int connection_request_id1;
  MessagePortChannel port1;
  EXPECT_TRUE(worker.CheckReceivedConnect(&connection_request_id1, &port1));

  EXPECT_TRUE(client1.CheckReceivedOnCreated());

  // Only a single worker instance in process 0.
  EXPECT_EQ(1u, renderer_host0->GetWorkerRefCount());
  EXPECT_EQ(0u, renderer_host1->GetWorkerRefCount());

  worker_host->OnConnected(connection_request_id1);

  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(client1.CheckReceivedOnConnected({feature1, feature2, feature4}));

  // Verify that |worker_msg_port2| corresponds to |connector1->local_port()|.
  std::string expected_message1("test2");
  EXPECT_TRUE(mojo::test::WriteTextMessage(
      local_port1.GetHandle().handle().get(), expected_message1));
  std::string received_message1;
  EXPECT_TRUE(mojo::test::ReadTextMessage(port1.GetHandle().handle().get(),
                                          &received_message1));
  EXPECT_EQ(expected_message1, received_message1);

  worker_host->OnFeatureUsed(feature1);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(client0.CheckNotReceivedOnFeatureUsed());
  EXPECT_TRUE(client1.CheckNotReceivedOnFeatureUsed());

  auto feature3 = static_cast<blink::mojom::WebFeature>(1019);
  worker_host->OnFeatureUsed(feature3);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(client0.CheckReceivedOnFeatureUsed(feature3));
  EXPECT_TRUE(client1.CheckReceivedOnFeatureUsed(feature3));

  // Tear down the worker host.
  worker_host->OnContextClosed();
  base::RunLoop().RunUntilIdle();
}

TEST_F(SharedWorkerServiceImplTest, CreateWorkerTest_NormalCase) {
  const GURL kUrl("http://example.com/w.js");
  const char kName[] = "name";

  // The first renderer host.
  std::unique_ptr<TestWebContents> web_contents0 =
      CreateWebContents(GURL("http://example.com/"));
  TestRenderFrameHost* render_frame_host0 =
      web_contents0->GetPrimaryMainFrame();
  MockRenderProcessHost* renderer_host0 = render_frame_host0->GetProcess();
  const int process_id0 = renderer_host0->GetDeprecatedID();
  renderer_host0->OverrideBinderForTesting(
      blink::mojom::SharedWorkerFactory::Name_,
      base::BindRepeating(&SharedWorkerServiceImplTest::BindSharedWorkerFactory,
                          base::Unretained(this), process_id0));

  // The second renderer host.
  std::unique_ptr<TestWebContents> web_contents1 =
      CreateWebContents(GURL("http://example.com/"));
  TestRenderFrameHost* render_frame_host1 =
      web_contents1->GetPrimaryMainFrame();

  // First client, creates worker.

  MockSharedWorkerClient client0;
  MessagePortChannel local_port0;
  ConnectToSharedWorker(MakeSharedWorkerConnector(*render_frame_host0), kUrl,
                        kName, &client0, &local_port0);
  base::RunLoop().RunUntilIdle();

  mojo::PendingReceiver<blink::mojom::SharedWorkerFactory> factory_receiver;
  std::tie(factory_receiver, std::ignore) = WaitForFactoryReceiver();
  MockSharedWorkerFactory factory(std::move(factory_receiver));
  base::RunLoop().RunUntilIdle();

  mojo::Remote<blink::mojom::SharedWorkerHost> worker_host;
  mojo::PendingReceiver<blink::mojom::SharedWorker> worker_receiver;
  EXPECT_TRUE(factory.CheckReceivedCreateSharedWorker(
      kUrl, kName, std::vector<network::mojom::ContentSecurityPolicyPtr>(),
      &worker_host, &worker_receiver));
  MockSharedWorker worker(std::move(worker_receiver));
  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(worker.CheckReceivedConnect(nullptr, nullptr));
  EXPECT_TRUE(client0.CheckReceivedOnCreated());

  // Second client, same worker.

  MockSharedWorkerClient client1;
  MessagePortChannel local_port1;
  ConnectToSharedWorker(MakeSharedWorkerConnector(*render_frame_host1), kUrl,
                        kName, &client1, &local_port1);
  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(factorys_receivers_.empty());

  EXPECT_TRUE(worker.CheckReceivedConnect(nullptr, nullptr));
  EXPECT_TRUE(client1.CheckReceivedOnCreated());

  // Cleanup

  client0.Close();
  client1.Close();
  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(worker.CheckReceivedTerminate());
}

TEST_F(SharedWorkerServiceImplTest, CreateWorkerTest_NormalCase_URLMismatch) {
  const GURL kUrl0("http://example.com/w0.js");
  const GURL kUrl1("http://example.com/w1.js");
  const char kName[] = "name";

  // The first renderer host.
  std::unique_ptr<TestWebContents> web_contents0 =
      CreateWebContents(GURL("http://example.com/"));
  TestRenderFrameHost* render_frame_host0 =
      web_contents0->GetPrimaryMainFrame();

  // The second renderer host.
  std::unique_ptr<TestWebContents> web_contents1 =
      CreateWebContents(GURL("http://example.com/"));
  TestRenderFrameHost* render_frame_host1 =
      web_contents1->GetPrimaryMainFrame();

  // First client, creates worker.

  MockSharedWorkerClient client0;
  MessagePortChannel local_port0;
  ConnectToSharedWorker(MakeSharedWorkerConnector(*render_frame_host0), kUrl0,
                        kName, &client0, &local_port0);
  base::RunLoop().RunUntilIdle();

  mojo::PendingReceiver<blink::mojom::SharedWorkerFactory> factory_receiver0;
  std::tie(factory_receiver0, std::ignore) = WaitForFactoryReceiver();
  MockSharedWorkerFactory factory0(std::move(factory_receiver0));
  base::RunLoop().RunUntilIdle();

  mojo::Remote<blink::mojom::SharedWorkerHost> worker_host0;
  mojo::PendingReceiver<blink::mojom::SharedWorker> worker_receiver0;
  EXPECT_TRUE(factory0.CheckReceivedCreateSharedWorker(
      kUrl0, kName, std::vector<network::mojom::ContentSecurityPolicyPtr>(),
      &worker_host0, &worker_receiver0));
  MockSharedWorker worker0(std::move(worker_receiver0));
  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(worker0.CheckReceivedConnect(nullptr, nullptr));
  EXPECT_TRUE(client0.CheckReceivedOnCreated());

  // Second client, creates worker.

  MockSharedWorkerClient client1;
  MessagePortChannel local_port1;
  ConnectToSharedWorker(MakeSharedWorkerConnector(*render_frame_host1), kUrl1,
                        kName, &client1, &local_port1);
  base::RunLoop().RunUntilIdle();

  mojo::PendingReceiver<blink::mojom::SharedWorkerFactory> factory_receiver1;
  std::tie(factory_receiver1, std::ignore) = WaitForFactoryReceiver();
  MockSharedWorkerFactory factory1(std::move(factory_receiver1));
  base::RunLoop().RunUntilIdle();

  mojo::Remote<blink::mojom::SharedWorkerHost> worker_host1;
  mojo::PendingReceiver<blink::mojom::SharedWorker> worker_receiver1;
  EXPECT_TRUE(factory1.CheckReceivedCreateSharedWorker(
      kUrl1, kName, std::vector<network::mojom::ContentSecurityPolicyPtr>(),
      &worker_host1, &worker_receiver1));
  MockSharedWorker worker1(std::move(worker_receiver1));
  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(worker1.CheckReceivedConnect(nullptr, nullptr));
  EXPECT_TRUE(client1.CheckReceivedOnCreated());

  // Cleanup

  client0.Close();
  client1.Close();
  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(worker0.CheckReceivedTerminate());
  EXPECT_TRUE(worker1.CheckReceivedTerminate());
}

TEST_F(SharedWorkerServiceImplTest, CreateWorkerTest_NormalCase_NameMismatch) {
  const GURL kUrl("http://example.com/w.js");
  const char kName0[] = "name0";
  const char kName1[] = "name1";

  // The first renderer host.
  std::unique_ptr<TestWebContents> web_contents0 =
      CreateWebContents(GURL("http://example.com/"));
  TestRenderFrameHost* render_frame_host0 =
      web_contents0->GetPrimaryMainFrame();
  MockRenderProcessHost* renderer_host0 = render_frame_host0->GetProcess();
  const int process_id0 = renderer_host0->GetDeprecatedID();
  renderer_host0->OverrideBinderForTesting(
      blink::mojom::SharedWorkerFactory::Name_,
      base::BindRepeating(&SharedWorkerServiceImplTest::BindSharedWorkerFactory,
                          base::Unretained(this), process_id0));

  // The second renderer host.
  std::unique_ptr<TestWebContents> web_contents1 =
      CreateWebContents(GURL("http://example.com/"));
  TestRenderFrameHost* render_frame_host1 =
      web_contents1->GetPrimaryMainFrame();
  MockRenderProcessHost* renderer_host1 = render_frame_host1->GetProcess();
  const int process_id1 = renderer_host1->GetDeprecatedID();
  renderer_host1->OverrideBinderForTesting(
      blink::mojom::SharedWorkerFactory::Name_,
      base::BindRepeating(&SharedWorkerServiceImplTest::BindSharedWorkerFactory,
                          base::Unretained(this), process_id1));

  // First client, creates worker.

  MockSharedWorkerClient client0;
  MessagePortChannel local_port0;
  ConnectToSharedWorker(MakeSharedWorkerConnector(*render_frame_host0), kUrl,
                        kName0, &client0, &local_port0);
  base::RunLoop().RunUntilIdle();

  mojo::PendingReceiver<blink::mojom::SharedWorkerFactory> factory_receiver0;
  std::tie(factory_receiver0, std::ignore) = WaitForFactoryReceiver();
  MockSharedWorkerFactory factory0(std::move(factory_receiver0));
  base::RunLoop().RunUntilIdle();

  mojo::Remote<blink::mojom::SharedWorkerHost> worker_host0;
  mojo::PendingReceiver<blink::mojom::SharedWorker> worker_receiver0;
  EXPECT_TRUE(factory0.CheckReceivedCreateSharedWorker(
      kUrl, kName0, std::vector<network::mojom::ContentSecurityPolicyPtr>(),
      &worker_host0, &worker_receiver0));
  MockSharedWorker worker0(std::move(worker_receiver0));
  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(worker0.CheckReceivedConnect(nullptr, nullptr));
  EXPECT_TRUE(client0.CheckReceivedOnCreated());

  // Second client, creates worker.

  MockSharedWorkerClient client1;
  MessagePortChannel local_port1;
  ConnectToSharedWorker(MakeSharedWorkerConnector(*render_frame_host1), kUrl,
                        kName1, &client1, &local_port1);
  base::RunLoop().RunUntilIdle();

  mojo::PendingReceiver<blink::mojom::SharedWorkerFactory> factory_receiver1;
  std::tie(factory_receiver1, std::ignore) = WaitForFactoryReceiver();
  MockSharedWorkerFactory factory1(std::move(factory_receiver1));
  base::RunLoop().RunUntilIdle();

  mojo::Remote<blink::mojom::SharedWorkerHost> worker_host1;
  mojo::PendingReceiver<blink::mojom::SharedWorker> worker_receiver1;
  EXPECT_TRUE(factory1.CheckReceivedCreateSharedWorker(
      kUrl, kName1, std::vector<network::mojom::ContentSecurityPolicyPtr>(),
      &worker_host1, &worker_receiver1));
  MockSharedWorker worker1(std::move(worker_receiver1));
  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(worker1.CheckReceivedConnect(nullptr, nullptr));
  EXPECT_TRUE(client1.CheckReceivedOnCreated());

  // Cleanup

  client0.Close();
  client1.Close();
  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(worker0.CheckReceivedTerminate());
  EXPECT_TRUE(worker1.CheckReceivedTerminate());
}

TEST_F(SharedWorkerServiceImplTest, CreateWorkerTest_PendingCase) {
  const GURL kUrl("http://example.com/w.js");
  const char kName[] = "name";

  // The first renderer host.
  std::unique_ptr<TestWebContents> web_contents0 =
      CreateWebContents(GURL("http://example.com/"));
  TestRenderFrameHost* render_frame_host0 =
      web_contents0->GetPrimaryMainFrame();
  MockRenderProcessHost* renderer_host0 = render_frame_host0->GetProcess();
  const int process_id0 = renderer_host0->GetDeprecatedID();
  renderer_host0->OverrideBinderForTesting(
      blink::mojom::SharedWorkerFactory::Name_,
      base::BindRepeating(&SharedWorkerServiceImplTest::BindSharedWorkerFactory,
                          base::Unretained(this), process_id0));

  // The second renderer host.
  std::unique_ptr<TestWebContents> web_contents1 =
      CreateWebContents(GURL("http://example.com/"));
  TestRenderFrameHost* render_frame_host1 =
      web_contents1->GetPrimaryMainFrame();
  MockRenderProcessHost* renderer_host1 = render_frame_host1->GetProcess();
  const int process_id1 = renderer_host1->GetDeprecatedID();
  renderer_host1->OverrideBinderForTesting(
      blink::mojom::SharedWorkerFactory::Name_,
      base::BindRepeating(&SharedWorkerServiceImplTest::BindSharedWorkerFactory,
                          base::Unretained(this), process_id1));

  // First client and second client are created before the worker starts.

  MockSharedWorkerClient client0;
  MessagePortChannel local_port0;
  ConnectToSharedWorker(MakeSharedWorkerConnector(*render_frame_host0), kUrl,
                        kName, &client0, &local_port0);

  MockSharedWorkerClient client1;
  MessagePortChannel local_port1;
  ConnectToSharedWorker(MakeSharedWorkerConnector(*render_frame_host1), kUrl,
                        kName, &client1, &local_port1);

  base::RunLoop().RunUntilIdle();

  // Check that the worker was created. The receiver could come from either
  // process.

  mojo::PendingReceiver<blink::mojom::SharedWorkerFactory> factory_receiver;
  std::tie(factory_receiver, std::ignore) = WaitForFactoryReceiver();
  MockSharedWorkerFactory factory(std::move(factory_receiver));

  base::RunLoop().RunUntilIdle();

  mojo::Remote<blink::mojom::SharedWorkerHost> worker_host;
  mojo::PendingReceiver<blink::mojom::SharedWorker> worker_receiver;
  EXPECT_TRUE(factory.CheckReceivedCreateSharedWorker(
      kUrl, kName, std::vector<network::mojom::ContentSecurityPolicyPtr>(),
      &worker_host, &worker_receiver));
  MockSharedWorker worker(std::move(worker_receiver));

  base::RunLoop().RunUntilIdle();

  // Check that the worker received two connections.

  EXPECT_TRUE(worker.CheckReceivedConnect(nullptr, nullptr));
  EXPECT_TRUE(client0.CheckReceivedOnCreated());

  EXPECT_TRUE(worker.CheckReceivedConnect(nullptr, nullptr));
  EXPECT_TRUE(client1.CheckReceivedOnCreated());

  // Cleanup

  client0.Close();
  client1.Close();
  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(worker.CheckReceivedTerminate());
}

TEST_F(SharedWorkerServiceImplTest, CreateWorkerTest_PendingCase_URLMismatch) {
  const GURL kUrl0("http://example.com/w0.js");
  const GURL kUrl1("http://example.com/w1.js");
  const char kName[] = "name";

  // The first renderer host.
  std::unique_ptr<TestWebContents> web_contents0 =
      CreateWebContents(GURL("http://example.com/"));
  TestRenderFrameHost* render_frame_host0 =
      web_contents0->GetPrimaryMainFrame();

  // The second renderer host.
  std::unique_ptr<TestWebContents> web_contents1 =
      CreateWebContents(GURL("http://example.com/"));
  TestRenderFrameHost* render_frame_host1 =
      web_contents1->GetPrimaryMainFrame();

  // First client and second client are created before the workers start.

  MockSharedWorkerClient client0;
  MessagePortChannel local_port0;
  ConnectToSharedWorker(MakeSharedWorkerConnector(*render_frame_host0), kUrl0,
                        kName, &client0, &local_port0);

  MockSharedWorkerClient client1;
  MessagePortChannel local_port1;
  ConnectToSharedWorker(MakeSharedWorkerConnector(*render_frame_host1), kUrl1,
                        kName, &client1, &local_port1);

  base::RunLoop().RunUntilIdle();

  // Check that both workers were created.

  mojo::PendingReceiver<blink::mojom::SharedWorkerFactory> factory_receiver0;
  std::tie(factory_receiver0, std::ignore) = WaitForFactoryReceiver();
  MockSharedWorkerFactory factory0(std::move(factory_receiver0));

  mojo::PendingReceiver<blink::mojom::SharedWorkerFactory> factory_receiver1;
  std::tie(factory_receiver1, std::ignore) = WaitForFactoryReceiver();
  MockSharedWorkerFactory factory1(std::move(factory_receiver1));

  base::RunLoop().RunUntilIdle();

  mojo::Remote<blink::mojom::SharedWorkerHost> worker_host0;
  mojo::PendingReceiver<blink::mojom::SharedWorker> worker_receiver0;
  EXPECT_TRUE(factory0.CheckReceivedCreateSharedWorker(
      kUrl0, kName, std::vector<network::mojom::ContentSecurityPolicyPtr>(),
      &worker_host0, &worker_receiver0));
  MockSharedWorker worker0(std::move(worker_receiver0));

  mojo::Remote<blink::mojom::SharedWorkerHost> worker_host1;
  mojo::PendingReceiver<blink::mojom::SharedWorker> worker_receiver1;
  EXPECT_TRUE(factory1.CheckReceivedCreateSharedWorker(
      kUrl1, kName, std::vector<network::mojom::ContentSecurityPolicyPtr>(),
      &worker_host1, &worker_receiver1));
  MockSharedWorker worker1(std::move(worker_receiver1));

  base::RunLoop().RunUntilIdle();

  // Check that the workers each received a connection.

  EXPECT_TRUE(worker0.CheckReceivedConnect(nullptr, nullptr));
  EXPECT_TRUE(worker0.CheckNotReceivedConnect());
  EXPECT_TRUE(client0.CheckReceivedOnCreated());

  EXPECT_TRUE(worker1.CheckReceivedConnect(nullptr, nullptr));
  EXPECT_TRUE(worker1.CheckNotReceivedConnect());
  EXPECT_TRUE(client1.CheckReceivedOnCreated());

  // Cleanup

  client0.Close();
  client1.Close();
  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(worker0.CheckReceivedTerminate());
  EXPECT_TRUE(worker1.CheckReceivedTerminate());
}

TEST_F(SharedWorkerServiceImplTest, CreateWorkerTest_PendingCase_NameMismatch) {
  const GURL kUrl("http://example.com/w.js");
  const char kName0[] = "name0";
  const char kName1[] = "name1";

  // The first renderer host.
  std::unique_ptr<TestWebContents> web_contents0 =
      CreateWebContents(GURL("http://example.com/"));
  TestRenderFrameHost* render_frame_host0 =
      web_contents0->GetPrimaryMainFrame();
  MockRenderProcessHost* renderer_host0 = render_frame_host0->GetProcess();
  const int process_id0 = renderer_host0->GetDeprecatedID();
  renderer_host0->OverrideBinderForTesting(
      blink::mojom::SharedWorkerFactory::Name_,
      base::BindRepeating(&SharedWorkerServiceImplTest::BindSharedWorkerFactory,
                          base::Unretained(this), process_id0));

  // The second renderer host.
  std::unique_ptr<TestWebContents> web_contents1 =
      CreateWebContents(GURL("http://example.com/"));
  TestRenderFrameHost* render_frame_host1 =
      web_contents1->GetPrimaryMainFrame();

  // First client and second client are created before the workers start.

  MockSharedWorkerClient client0;
  MessagePortChannel local_port0;
  ConnectToSharedWorker(MakeSharedWorkerConnector(*render_frame_host0), kUrl,
                        kName0, &client0, &local_port0);

  MockSharedWorkerClient client1;
  MessagePortChannel local_port1;
  ConnectToSharedWorker(MakeSharedWorkerConnector(*render_frame_host1), kUrl,
                        kName1, &client1, &local_port1);

  base::RunLoop().RunUntilIdle();

  // Check that both workers were created.

  mojo::PendingReceiver<blink::mojom::SharedWorkerFactory> factory_receiver0;
  std::tie(factory_receiver0, std::ignore) = WaitForFactoryReceiver();
  MockSharedWorkerFactory factory0(std::move(factory_receiver0));

  mojo::PendingReceiver<blink::mojom::SharedWorkerFactory> factory_receiver1;
  std::tie(factory_receiver1, std::ignore) = WaitForFactoryReceiver();
  MockSharedWorkerFactory factory1(std::move(factory_receiver1));

  base::RunLoop().RunUntilIdle();

  mojo::Remote<blink::mojom::SharedWorkerHost> worker_host0;
  mojo::PendingReceiver<blink::mojom::SharedWorker> worker_receiver0;
  EXPECT_TRUE(factory0.CheckReceivedCreateSharedWorker(
      kUrl, kName0, std::vector<network::mojom::ContentSecurityPolicyPtr>(),
      &worker_host0, &worker_receiver0));
  MockSharedWorker worker0(std::move(worker_receiver0));

  mojo::Remote<blink::mojom::SharedWorkerHost> worker_host1;
  mojo::PendingReceiver<blink::mojom::SharedWorker> worker_receiver1;
  EXPECT_TRUE(factory1.CheckReceivedCreateSharedWorker(
      kUrl, kName1, std::vector<network::mojom::ContentSecurityPolicyPtr>(),
      &worker_host1, &worker_receiver1));
  MockSharedWorker worker1(std::move(worker_receiver1));

  base::RunLoop().RunUntilIdle();

  // Check that the workers each received a connection.

  EXPECT_TRUE(worker0.CheckReceivedConnect(nullptr, nullptr));
  EXPECT_TRUE(worker0.CheckNotReceivedConnect());
  EXPECT_TRUE(client0.CheckReceivedOnCreated());

  EXPECT_TRUE(worker1.CheckReceivedConnect(nullptr, nullptr));
  EXPECT_TRUE(worker1.CheckNotReceivedConnect());
  EXPECT_TRUE(client1.CheckReceivedOnCreated());

  // Cleanup

  client0.Close();
  client1.Close();
  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(worker0.CheckReceivedTerminate());
  EXPECT_TRUE(worker1.CheckReceivedTerminate());
}

TEST_F(SharedWorkerServiceImplTest, CreateWorkerRaceTest) {
  const GURL kUrl("http://example.com/w.js");
  const char kName[] = "name";

  // Create three renderer hosts.

  std::unique_ptr<TestWebContents> web_contents0 =
      CreateWebContents(GURL("http://example.com/"));
  TestRenderFrameHost* render_frame_host0 =
      web_contents0->GetPrimaryMainFrame();

  std::unique_ptr<TestWebContents> web_contents1 =
      CreateWebContents(GURL("http://example.com/"));
  TestRenderFrameHost* render_frame_host1 =
      web_contents1->GetPrimaryMainFrame();

  std::unique_ptr<TestWebContents> web_contents2 =
      CreateWebContents(GURL("http://example.com/"));
  TestRenderFrameHost* render_frame_host2 =
      web_contents2->GetPrimaryMainFrame();

  MockSharedWorkerClient client0;
  MessagePortChannel local_port0;
  ConnectToSharedWorker(MakeSharedWorkerConnector(*render_frame_host0), kUrl,
                        kName, &client0, &local_port0);

  base::RunLoop().RunUntilIdle();

  // Starts a worker.

  auto [factory_receiver0, worker_process_id0] = WaitForFactoryReceiver();
  MockSharedWorkerFactory factory0(std::move(factory_receiver0));

  base::RunLoop().RunUntilIdle();

  mojo::Remote<blink::mojom::SharedWorkerHost> worker_host0;
  mojo::PendingReceiver<blink::mojom::SharedWorker> worker_receiver0;
  EXPECT_TRUE(factory0.CheckReceivedCreateSharedWorker(
      kUrl, kName, std::vector<network::mojom::ContentSecurityPolicyPtr>(),
      &worker_host0, &worker_receiver0));
  MockSharedWorker worker0(std::move(worker_receiver0));

  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(worker0.CheckReceivedConnect(nullptr, nullptr));
  EXPECT_TRUE(client0.CheckReceivedOnCreated());

  // Simulate unexpected disconnection that results in discarding worker0.
  worker0.Disconnect();
  base::RunLoop().RunUntilIdle();

  // Start a new client, attemping to connect to the same worker.
  MockSharedWorkerClient client1;
  MessagePortChannel local_port1;
  ConnectToSharedWorker(MakeSharedWorkerConnector(*render_frame_host1), kUrl,
                        kName, &client1, &local_port1);

  base::RunLoop().RunUntilIdle();

  // The previous worker is unavailable, so a new worker is created.

  mojo::PendingReceiver<blink::mojom::SharedWorkerFactory> factory_receiver1;
  std::tie(factory_receiver1, std::ignore) = WaitForFactoryReceiver();
  MockSharedWorkerFactory factory1(std::move(factory_receiver1));

  base::RunLoop().RunUntilIdle();

  mojo::Remote<blink::mojom::SharedWorkerHost> worker_host1;
  mojo::PendingReceiver<blink::mojom::SharedWorker> worker_receiver1;
  EXPECT_TRUE(factory1.CheckReceivedCreateSharedWorker(
      kUrl, kName, std::vector<network::mojom::ContentSecurityPolicyPtr>(),
      &worker_host1, &worker_receiver1));
  MockSharedWorker worker1(std::move(worker_receiver1));

  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(worker0.CheckNotReceivedConnect());
  EXPECT_TRUE(worker1.CheckReceivedConnect(nullptr, nullptr));
  EXPECT_TRUE(client1.CheckReceivedOnCreated());

  // Start another client to confirm that it can connect to the same worker.
  MockSharedWorkerClient client2;
  MessagePortChannel local_port2;
  ConnectToSharedWorker(MakeSharedWorkerConnector(*render_frame_host2), kUrl,
                        kName, &client2, &local_port2);

  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(factorys_receivers_.empty());

  EXPECT_TRUE(worker1.CheckReceivedConnect(nullptr, nullptr));
  EXPECT_TRUE(client2.CheckReceivedOnCreated());

  // Tear down the worker host.
  worker_host1->OnContextClosed();
  base::RunLoop().RunUntilIdle();
}

TEST_F(SharedWorkerServiceImplTest, CreateWorkerRaceTest2) {
  const GURL kUrl("http://example.com/w.js");
  const char kName[] = "name";

  // Create three renderer hosts.

  std::unique_ptr<TestWebContents> web_contents0 =
      CreateWebContents(GURL("http://example.com/"));
  TestRenderFrameHost* render_frame_host0 =
      web_contents0->GetPrimaryMainFrame();

  std::unique_ptr<TestWebContents> web_contents1 =
      CreateWebContents(GURL("http://example.com/"));
  TestRenderFrameHost* render_frame_host1 =
      web_contents1->GetPrimaryMainFrame();

  std::unique_ptr<TestWebContents> web_contents2 =
      CreateWebContents(GURL("http://example.com/"));
  TestRenderFrameHost* render_frame_host2 =
      web_contents2->GetPrimaryMainFrame();

  MockSharedWorkerClient client0;
  MessagePortChannel local_port0;
  ConnectToSharedWorker(MakeSharedWorkerConnector(*render_frame_host0), kUrl,
                        kName, &client0, &local_port0);

  auto [factory_receiver0, worker_process_id0] = WaitForFactoryReceiver();
  MockSharedWorkerFactory factory0(std::move(factory_receiver0));

  // Simulate unexpected disconnection like a process crash.
  factory0.Disconnect();
  base::RunLoop().RunUntilIdle();

  // Start a new client, attempting to connect to the same worker.
  MockSharedWorkerClient client1;
  MessagePortChannel local_port1;
  ConnectToSharedWorker(MakeSharedWorkerConnector(*render_frame_host1), kUrl,
                        kName, &client1, &local_port1);

  base::RunLoop().RunUntilIdle();

  // The previous worker is unavailable, so a new worker is created.

  mojo::PendingReceiver<blink::mojom::SharedWorkerFactory> factory_receiver1;
  std::tie(factory_receiver1, std::ignore) = WaitForFactoryReceiver();
  MockSharedWorkerFactory factory1(std::move(factory_receiver1));

  EXPECT_TRUE(factorys_receivers_.empty());

  base::RunLoop().RunUntilIdle();

  mojo::Remote<blink::mojom::SharedWorkerHost> worker_host1;
  mojo::PendingReceiver<blink::mojom::SharedWorker> worker_receiver1;
  EXPECT_TRUE(factory1.CheckReceivedCreateSharedWorker(
      kUrl, kName, std::vector<network::mojom::ContentSecurityPolicyPtr>(),
      &worker_host1, &worker_receiver1));
  MockSharedWorker worker1(std::move(worker_receiver1));

  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(worker1.CheckReceivedConnect(nullptr, nullptr));
  EXPECT_TRUE(client1.CheckReceivedOnCreated());

  // Start another client to confirm that it can connect to the same worker.
  MockSharedWorkerClient client2;
  MessagePortChannel local_port2;
  ConnectToSharedWorker(MakeSharedWorkerConnector(*render_frame_host2), kUrl,
                        kName, &client2, &local_port2);

  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(factorys_receivers_.empty());

  EXPECT_TRUE(worker1.CheckReceivedConnect(nullptr, nullptr));
  EXPECT_TRUE(client2.CheckReceivedOnCreated());

  // Tear down the worker host.
  worker_host1->OnContextClosed();
  base::RunLoop().RunUntilIdle();
}

TEST_F(SharedWorkerServiceImplTest, CreateWorkerRaceTest3) {
  const GURL kURL("http://example.com/w.js");
  const char kName[] = "name";

  // The first renderer host.
  std::unique_ptr<TestWebContents> web_contents0 =
      CreateWebContents(GURL("http://example.com/"));
  TestRenderFrameHost* render_frame_host0 =
      web_contents0->GetPrimaryMainFrame();
  MockRenderProcessHost* renderer_host0 = render_frame_host0->GetProcess();
  const int process_id0 = renderer_host0->GetDeprecatedID();
  renderer_host0->OverrideBinderForTesting(
      blink::mojom::SharedWorkerFactory::Name_,
      base::BindRepeating(&SharedWorkerServiceImplTest::BindSharedWorkerFactory,
                          base::Unretained(this), process_id0));

  // The second renderer host.
  std::unique_ptr<TestWebContents> web_contents1 =
      CreateWebContents(GURL("http://example.com/"));
  TestRenderFrameHost* render_frame_host1 =
      web_contents1->GetPrimaryMainFrame();

  // Both clients try to connect/create a worker.

  MockSharedWorkerClient client0;
  MessagePortChannel local_port0;
  ConnectToSharedWorker(MakeSharedWorkerConnector(*render_frame_host0), kURL,
                        kName, &client0, &local_port0);

  MockSharedWorkerClient client1;
  MessagePortChannel local_port1;
  ConnectToSharedWorker(MakeSharedWorkerConnector(*render_frame_host1), kURL,
                        kName, &client1, &local_port1);
  base::RunLoop().RunUntilIdle();

  // Expect a factory receiver. It can come from either process.
  mojo::PendingReceiver<blink::mojom::SharedWorkerFactory> factory_receiver;
  std::tie(factory_receiver, std::ignore) = WaitForFactoryReceiver();
  MockSharedWorkerFactory factory(std::move(factory_receiver));
  base::RunLoop().RunUntilIdle();

  // Expect a create shared worker.
  mojo::Remote<blink::mojom::SharedWorkerHost> worker_host;
  mojo::PendingReceiver<blink::mojom::SharedWorker> worker_receiver;
  EXPECT_TRUE(factory.CheckReceivedCreateSharedWorker(
      kURL, kName, std::vector<network::mojom::ContentSecurityPolicyPtr>(),
      &worker_host, &worker_receiver));
  MockSharedWorker worker(std::move(worker_receiver));
  base::RunLoop().RunUntilIdle();

  // Expect one connect for the first client.
  EXPECT_TRUE(worker.CheckReceivedConnect(nullptr, nullptr));
  client0.CheckReceivedOnCreated();

  // Expect one connect for the second client.
  EXPECT_TRUE(worker.CheckReceivedConnect(nullptr, nullptr));
  client1.CheckReceivedOnCreated();

  // Cleanup

  client0.Close();
  client1.Close();
  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(worker.CheckReceivedTerminate());
}

class TestSharedWorkerServiceObserver : public SharedWorkerService::Observer {
 public:
  TestSharedWorkerServiceObserver() = default;

  TestSharedWorkerServiceObserver(const TestSharedWorkerServiceObserver&) =
      delete;
  TestSharedWorkerServiceObserver& operator=(
      const TestSharedWorkerServiceObserver&) = delete;

  ~TestSharedWorkerServiceObserver() override = default;

  // SharedWorkerService::Observer:
  void OnWorkerCreated(const blink::SharedWorkerToken& shared_worker_token,
                       ChildProcessId worker_process_id,
                       const url::Origin& security_origin,
                       const base::UnguessableToken& dev_tools_token) override {
    EXPECT_TRUE(shared_workers_.insert({shared_worker_token, {}}).second);
    shared_worker_origins_.insert(security_origin);
  }
  void OnBeforeWorkerDestroyed(
      const blink::SharedWorkerToken& shared_worker_token) override {
    auto it = shared_workers_.find(shared_worker_token);
    EXPECT_TRUE(it != shared_workers_.end());
    EXPECT_EQ(0u, it->second.size());
    shared_workers_.erase(it);
  }
  void OnFinalResponseURLDetermined(
      const blink::SharedWorkerToken& shared_worker_token,
      const GURL& url) override {}
  void OnClientAdded(
      const blink::SharedWorkerToken& shared_worker_token,
      GlobalRenderFrameHostId client_render_frame_host_id) override {
    auto it = shared_workers_.find(shared_worker_token);
    EXPECT_TRUE(it != shared_workers_.end());
    std::set<GlobalRenderFrameHostId>& clients = it->second;
    EXPECT_TRUE(clients.insert(client_render_frame_host_id).second);
  }
  void OnClientRemoved(
      const blink::SharedWorkerToken& shared_worker_token,
      GlobalRenderFrameHostId client_render_frame_host_id) override {
    auto it = shared_workers_.find(shared_worker_token);
    EXPECT_TRUE(it != shared_workers_.end());
    std::set<GlobalRenderFrameHostId>& clients = it->second;
    EXPECT_EQ(1u, clients.erase(client_render_frame_host_id));
  }

  size_t GetWorkerCount() { return shared_workers_.size(); }

  size_t GetClientCount() {
    size_t client_count = 0;
    for (const auto& worker : shared_workers_) {
      client_count += worker.second.size();
    }
    return client_count;
  }

  const base::flat_set<url::Origin>& GetWorkerOrigins() const {
    return shared_worker_origins_;
  }

 private:
  base::flat_map<blink::SharedWorkerToken, std::set<GlobalRenderFrameHostId>>
      shared_workers_;
  base::flat_set<url::Origin> shared_worker_origins_;
};

TEST_F(SharedWorkerServiceImplTest, Observer) {
  TestSharedWorkerServiceObserver observer;

  base::ScopedObservation<SharedWorkerService, SharedWorkerService::Observer>
      scoped_observation(&observer);
  scoped_observation.Observe(
      browser_context_->GetDefaultStoragePartition()->GetSharedWorkerService());

  std::unique_ptr<TestWebContents> web_contents =
      CreateWebContents(GURL("http://example.com/"));
  TestRenderFrameHost* render_frame_host = web_contents->GetPrimaryMainFrame();
  MockRenderProcessHost* renderer_host = render_frame_host->GetProcess();
  const int process_id = renderer_host->GetDeprecatedID();
  renderer_host->OverrideBinderForTesting(
      blink::mojom::SharedWorkerFactory::Name_,
      base::BindRepeating(&SharedWorkerServiceImplTest::BindSharedWorkerFactory,
                          base::Unretained(this), process_id));

  MockSharedWorkerClient client;
  MessagePortChannel local_port;
  const GURL kUrl("http://example.com/w.js");
  ConnectToSharedWorker(MakeSharedWorkerConnector(*render_frame_host), kUrl,
                        "name", &client, &local_port);

  mojo::PendingReceiver<blink::mojom::SharedWorkerFactory> factory_receiver;
  std::tie(factory_receiver, std::ignore) = WaitForFactoryReceiver();
  MockSharedWorkerFactory factory(std::move(factory_receiver));
  base::RunLoop().RunUntilIdle();

  mojo::Remote<blink::mojom::SharedWorkerHost> worker_host;
  mojo::PendingReceiver<blink::mojom::SharedWorker> worker_receiver;
  EXPECT_TRUE(factory.CheckReceivedCreateSharedWorker(
      kUrl, "name", std::vector<network::mojom::ContentSecurityPolicyPtr>(),
      &worker_host, &worker_receiver));
  MockSharedWorker worker(std::move(worker_receiver));
  base::RunLoop().RunUntilIdle();

  int connection_request_id;
  MessagePortChannel port;
  EXPECT_TRUE(worker.CheckReceivedConnect(&connection_request_id, &port));

  EXPECT_TRUE(client.CheckReceivedOnCreated());

  EXPECT_EQ(1u, observer.GetWorkerCount());
  EXPECT_EQ(1u, observer.GetClientCount());
  EXPECT_THAT(observer.GetWorkerOrigins(),
              ElementsAre(url::Origin::Create(kUrl)));

  // Tear down the worker host.
  worker_host->OnContextClosed();
  base::RunLoop().RunUntilIdle();

  EXPECT_EQ(0u, observer.GetWorkerCount());
  EXPECT_EQ(0u, observer.GetClientCount());
}

TEST_F(SharedWorkerServiceImplTest, EnumerateSharedWorkers) {
  TestSharedWorkerServiceObserver observer;

  std::unique_ptr<TestWebContents> web_contents =
      CreateWebContents(GURL("http://example.com/"));
  TestRenderFrameHost* render_frame_host = web_contents->GetPrimaryMainFrame();

  MockSharedWorkerClient client;
  MessagePortChannel local_port;
  const GURL kUrl("http://example.com/w.js");
  ConnectToSharedWorker(MakeSharedWorkerConnector(*render_frame_host), kUrl,
                        "name", &client, &local_port);

  mojo::PendingReceiver<blink::mojom::SharedWorkerFactory> factory_receiver;
  std::tie(factory_receiver, std::ignore) = WaitForFactoryReceiver();
  MockSharedWorkerFactory factory(std::move(factory_receiver));
  base::RunLoop().RunUntilIdle();

  mojo::Remote<blink::mojom::SharedWorkerHost> worker_host;
  mojo::PendingReceiver<blink::mojom::SharedWorker> worker_receiver;
  EXPECT_TRUE(factory.CheckReceivedCreateSharedWorker(
      kUrl, "name", std::vector<network::mojom::ContentSecurityPolicyPtr>(),
      &worker_host, &worker_receiver));
  MockSharedWorker worker(std::move(worker_receiver));
  base::RunLoop().RunUntilIdle();

  int connection_request_id;
  MessagePortChannel port;
  EXPECT_TRUE(worker.CheckReceivedConnect(&connection_request_id, &port));

  EXPECT_TRUE(client.CheckReceivedOnCreated());

  // The observer was never registered to the SharedWorkerService.
  EXPECT_EQ(0u, observer.GetWorkerCount());

  // Retrieve running shared workers.
  browser_context_->GetDefaultStoragePartition()
      ->GetSharedWorkerService()
      ->EnumerateSharedWorkers(&observer);

  EXPECT_EQ(1u, observer.GetWorkerCount());
  EXPECT_THAT(observer.GetWorkerOrigins(),
              ElementsAre(url::Origin::Create(kUrl)));

  // Cleanup.
  worker_host->OnContextClosed();
  base::RunLoop().RunUntilIdle();
}

TEST_F(SharedWorkerServiceImplTest, CollapseDuplicateNotifications) {
  TestSharedWorkerServiceObserver observer;

  base::ScopedObservation<SharedWorkerService, SharedWorkerService::Observer>
      scoped_observation(&observer);
  scoped_observation.Observe(
      browser_context_->GetDefaultStoragePartition()->GetSharedWorkerService());

  const GURL kUrl("http://example.com/w.js");
  const char kName[] = "name";

  // The first renderer host.
  std::unique_ptr<TestWebContents> web_contents =
      CreateWebContents(GURL("http://example.com/"));
  TestRenderFrameHost* render_frame_host = web_contents->GetPrimaryMainFrame();

  // First client, creates worker.

  MockSharedWorkerClient client0;
  MessagePortChannel local_port0;
  ConnectToSharedWorker(MakeSharedWorkerConnector(*render_frame_host), kUrl,
                        kName, &client0, &local_port0);
  base::RunLoop().RunUntilIdle();

  mojo::PendingReceiver<blink::mojom::SharedWorkerFactory> factory_receiver;
  std::tie(factory_receiver, std::ignore) = WaitForFactoryReceiver();
  MockSharedWorkerFactory factory(std::move(factory_receiver));
  base::RunLoop().RunUntilIdle();

  mojo::Remote<blink::mojom::SharedWorkerHost> worker_host;
  mojo::PendingReceiver<blink::mojom::SharedWorker> worker_receiver;
  EXPECT_TRUE(factory.CheckReceivedCreateSharedWorker(
      kUrl, kName, std::vector<network::mojom::ContentSecurityPolicyPtr>(),
      &worker_host, &worker_receiver));
  MockSharedWorker worker(std::move(worker_receiver));
  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(worker.CheckReceivedConnect(nullptr, nullptr));
  EXPECT_TRUE(client0.CheckReceivedOnCreated());

  // The observer now sees one worker with one client.
  EXPECT_EQ(1u, observer.GetWorkerCount());
  EXPECT_EQ(1u, observer.GetClientCount());

  // Now the same frame connects to the same worker.
  MockSharedWorkerClient client1;
  MessagePortChannel local_port1;
  ConnectToSharedWorker(MakeSharedWorkerConnector(*render_frame_host), kUrl,
                        kName, &client1, &local_port1);
  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(factorys_receivers_.empty());

  EXPECT_TRUE(worker.CheckReceivedConnect(nullptr, nullptr));
  EXPECT_TRUE(client1.CheckReceivedOnCreated());

  // Duplicate notification for the same client/worker pair are not sent.
  EXPECT_EQ(1u, observer.GetWorkerCount());
  EXPECT_EQ(1u, observer.GetClientCount());

  // Cleanup

  client0.Close();
  base::RunLoop().RunUntilIdle();

  // With the first connection closed, the observer is still aware of one
  // client.
  EXPECT_EQ(1u, observer.GetWorkerCount());
  EXPECT_EQ(1u, observer.GetClientCount());

  client1.Close();
  base::RunLoop().RunUntilIdle();

  // Both connection are closed, the worker is stopped and there's no active
  // clients.
  EXPECT_EQ(0u, observer.GetWorkerCount());
  EXPECT_EQ(0u, observer.GetClientCount());

  EXPECT_TRUE(worker.CheckReceivedTerminate());
}

// This test ensures that OnClientRemoved is still invoked if the connection
// with the client was lost.
TEST_F(SharedWorkerServiceImplTest, Observer_OnClientConnectionLost) {
  TestSharedWorkerServiceObserver observer;

  base::ScopedObservation<SharedWorkerService, SharedWorkerService::Observer>
      scoped_observation(&observer);
  scoped_observation.Observe(
      browser_context_->GetDefaultStoragePartition()->GetSharedWorkerService());

  std::unique_ptr<TestWebContents> web_contents =
      CreateWebContents(GURL("http://example.com/"));
  TestRenderFrameHost* render_frame_host = web_contents->GetPrimaryMainFrame();

  MockSharedWorkerClient client;
  MessagePortChannel local_port;
  const GURL kUrl("http://example.com/w.js");
  ConnectToSharedWorker(MakeSharedWorkerConnector(*render_frame_host), kUrl,
                        "name", &client, &local_port);

  mojo::PendingReceiver<blink::mojom::SharedWorkerFactory> factory_receiver;
  std::tie(factory_receiver, std::ignore) = WaitForFactoryReceiver();
  MockSharedWorkerFactory factory(std::move(factory_receiver));
  base::RunLoop().RunUntilIdle();

  mojo::Remote<blink::mojom::SharedWorkerHost> worker_host;
  mojo::PendingReceiver<blink::mojom::SharedWorker> worker_receiver;
  EXPECT_TRUE(factory.CheckReceivedCreateSharedWorker(
      kUrl, "name", std::vector<network::mojom::ContentSecurityPolicyPtr>(),
      &worker_host, &worker_receiver));
  MockSharedWorker worker(std::move(worker_receiver));
  base::RunLoop().RunUntilIdle();

  int connection_request_id;
  MessagePortChannel port;
  EXPECT_TRUE(worker.CheckReceivedConnect(&connection_request_id, &port));

  EXPECT_TRUE(client.CheckReceivedOnCreated());

  EXPECT_EQ(1u, observer.GetWorkerCount());
  EXPECT_EQ(1u, observer.GetClientCount());

  // Simulate losing the client's connection.
  client.ResetReceiver();
  base::RunLoop().RunUntilIdle();

  EXPECT_EQ(0u, observer.GetWorkerCount());
  EXPECT_EQ(0u, observer.GetClientCount());
}

// This test ensures that the shared worker is frozen when all connected clients
// are in the BackForwardCache, and resumed when a client is restored.
TEST_F(SharedWorkerServiceImplTest, FreezeAndResumeOnBFCache) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(blink::features::kFreezeSharedWorker);

  std::unique_ptr<TestWebContents> web_contents =
      CreateWebContents(GURL("http://example.com/"));
  TestRenderFrameHost* render_frame_host = web_contents->GetPrimaryMainFrame();
  MockRenderProcessHost* renderer_host = render_frame_host->GetProcess();
  const int process_id = renderer_host->GetDeprecatedID();
  renderer_host->OverrideBinderForTesting(
      blink::mojom::SharedWorkerFactory::Name_,
      base::BindRepeating(&SharedWorkerServiceImplTest::BindSharedWorkerFactory,
                          base::Unretained(this), process_id));

  MockSharedWorkerClient client;
  MessagePortChannel local_port;
  const GURL kUrl("http://example.com/w.js");
  ConnectToSharedWorker(MakeSharedWorkerConnector(*render_frame_host), kUrl,
                        "name", &client, &local_port);

  mojo::PendingReceiver<blink::mojom::SharedWorkerFactory> factory_receiver;
  std::tie(factory_receiver, std::ignore) = WaitForFactoryReceiver();
  MockSharedWorkerFactory factory(std::move(factory_receiver));
  base::RunLoop().RunUntilIdle();

  mojo::Remote<blink::mojom::SharedWorkerHost> worker_host;
  mojo::PendingReceiver<blink::mojom::SharedWorker> worker_receiver;
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return factory.CheckReceivedCreateSharedWorker(
        kUrl, "name", std::vector<network::mojom::ContentSecurityPolicyPtr>(),
        &worker_host, &worker_receiver);
  }));
  MockSharedWorker worker(std::move(worker_receiver));

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return worker.CheckReceivedConnect(nullptr, nullptr);
  }));
  EXPECT_TRUE(client.CheckReceivedOnCreated());

  // The worker is not frozen when the frame is active.
  EXPECT_FALSE(worker.IsFrozen());

  RenderFrameHostImpl* rfh_impl =
      static_cast<RenderFrameHostImpl*>(render_frame_host);
  rfh_impl->SetLifecycleState(
      RenderFrameHostLifecycleStateImpl::kInBackForwardCache);
  // The worker is frozen when the frame is in BackForwardCache.
  EXPECT_TRUE(base::test::RunUntil([&]() { return worker.IsFrozen(); }));

  rfh_impl->SetLifecycleState(RenderFrameHostLifecycleStateImpl::kActive);
  // The worker is resumed when the frame is active.
  EXPECT_TRUE(base::test::RunUntil([&]() { return !worker.IsFrozen(); }));
}

// This test ensures that a frozen shared worker is resumed when a new client
// connects to it.
TEST_F(SharedWorkerServiceImplTest, FreezeAndResumeOnAddClient) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(blink::features::kFreezeSharedWorker);

  std::unique_ptr<TestWebContents> web_contents1 =
      CreateWebContents(GURL("http://example.com/"));
  TestRenderFrameHost* rfh1 = web_contents1->GetPrimaryMainFrame();
  MockRenderProcessHost* renderer_host1 = rfh1->GetProcess();
  const int process_id = renderer_host1->GetDeprecatedID();
  renderer_host1->OverrideBinderForTesting(
      blink::mojom::SharedWorkerFactory::Name_,
      base::BindRepeating(&SharedWorkerServiceImplTest::BindSharedWorkerFactory,
                          base::Unretained(this), process_id));

  MockSharedWorkerClient client1;
  MessagePortChannel local_port1;
  const GURL kUrl("http://example.com/w.js");
  ConnectToSharedWorker(MakeSharedWorkerConnector(*rfh1), kUrl, "name",
                        &client1, &local_port1);

  mojo::PendingReceiver<blink::mojom::SharedWorkerFactory> factory_receiver;
  std::tie(factory_receiver, std::ignore) = WaitForFactoryReceiver();
  MockSharedWorkerFactory factory(std::move(factory_receiver));
  base::RunLoop().RunUntilIdle();

  mojo::Remote<blink::mojom::SharedWorkerHost> worker_host;
  mojo::PendingReceiver<blink::mojom::SharedWorker> worker_receiver;
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return factory.CheckReceivedCreateSharedWorker(
        kUrl, "name", std::vector<network::mojom::ContentSecurityPolicyPtr>(),
        &worker_host, &worker_receiver);
  }));
  MockSharedWorker worker(std::move(worker_receiver));

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return worker.CheckReceivedConnect(nullptr, nullptr);
  }));
  EXPECT_TRUE(client1.CheckReceivedOnCreated());

  // The worker is not frozen when the frame is active.
  EXPECT_FALSE(worker.IsFrozen());

  RenderFrameHostImpl* rfh_impl1 = static_cast<RenderFrameHostImpl*>(rfh1);
  rfh_impl1->SetLifecycleState(
      RenderFrameHostLifecycleStateImpl::kInBackForwardCache);
  // The worker is frozen when the frame is in BackForwardCache.
  EXPECT_TRUE(base::test::RunUntil([&]() { return worker.IsFrozen(); }));

  std::unique_ptr<TestWebContents> web_contents2 =
      CreateWebContents(GURL("http://example.com/"));
  TestRenderFrameHost* rfh2 = web_contents2->GetPrimaryMainFrame();

  MockSharedWorkerClient client2;
  MessagePortChannel local_port2;
  ConnectToSharedWorker(MakeSharedWorkerConnector(*rfh2), kUrl, "name",
                        &client2, &local_port2);

  // The worker is resumed when a new client connects to it.
  EXPECT_TRUE(base::test::RunUntil([&]() { return !worker.IsFrozen(); }));

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return worker.CheckReceivedConnect(nullptr, nullptr);
  }));
  EXPECT_TRUE(client2.CheckReceivedOnCreated());
}

// Regression test verifying that CanRestoreEntry() on a BFCached page with a
// pending-deletion subframe connected to a SharedWorker does not evict other
// BFCached clients or mark the queried entry ineligible when
// kFreezeSharedWorker is disabled.
TEST_F(
    SharedWorkerServiceImplTest,
    CanRestoreEntryWithPendingDeletionSubframeDoesNotEvictSharedWorkerClients) {
  if (!BackForwardCache::IsBackForwardCacheFeatureEnabled()) {
    GTEST_SKIP() << "Requires BackForwardCache to be enabled.";
  }

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({blink::features::kBFCacheWithSharedWorker},
                                {blink::features::kFreezeSharedWorker});

  const GURL kPageUrl("http://example.com/");
  const GURL kWorkerUrl("http://example.com/w.js");

  // Page 1 has a subframe connected to the SharedWorker.
  std::unique_ptr<TestWebContents> web_contents1 = CreateWebContents(kPageUrl);
  TestRenderFrameHost* rfh1 = web_contents1->GetPrimaryMainFrame();
  base::WeakPtr<RenderFrameHostImpl> weak_rfh1 = rfh1->GetWeakPtr();
  const int page1_entry_id = rfh1->nav_entry_id();
  TestRenderFrameHost* child1 = rfh1->AppendChild("child");
  child1 = static_cast<TestRenderFrameHost*>(
      NavigationSimulator::NavigateAndCommitFromDocument(
          GURL("http://example.com/child"), child1));
  ASSERT_TRUE(child1);
  MockRenderProcessHost* process1 = child1->GetProcess();
  const int process_id1 = process1->GetDeprecatedID();
  process1->OverrideBinderForTesting(
      blink::mojom::SharedWorkerFactory::Name_,
      base::BindRepeating(&SharedWorkerServiceImplTest::BindSharedWorkerFactory,
                          base::Unretained(this), process_id1));

  MockSharedWorkerClient client1;
  MessagePortChannel local_port1;
  ConnectToSharedWorker(MakeSharedWorkerConnector(*child1), kWorkerUrl, "name",
                        &client1, &local_port1);

  mojo::PendingReceiver<blink::mojom::SharedWorkerFactory> factory_receiver;
  std::tie(factory_receiver, std::ignore) = WaitForFactoryReceiver();
  MockSharedWorkerFactory factory(std::move(factory_receiver));

  mojo::Remote<blink::mojom::SharedWorkerHost> worker_host;
  mojo::PendingReceiver<blink::mojom::SharedWorker> worker_receiver;
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return factory.CheckReceivedCreateSharedWorker(
        kWorkerUrl, "name",
        std::vector<network::mojom::ContentSecurityPolicyPtr>(), &worker_host,
        &worker_receiver);
  }));
  MockSharedWorker worker(std::move(worker_receiver));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return worker.CheckReceivedConnect(nullptr, nullptr); }));
  ASSERT_TRUE(client1.CheckReceivedOnCreated());

  // Page 2 also connects to the same SharedWorker.
  std::unique_ptr<TestWebContents> web_contents2 = CreateWebContents(kPageUrl);
  TestRenderFrameHost* rfh2 = web_contents2->GetPrimaryMainFrame();
  base::WeakPtr<RenderFrameHostImpl> weak_rfh2 = rfh2->GetWeakPtr();
  MockSharedWorkerClient client2;
  MessagePortChannel local_port2;
  ConnectToSharedWorker(MakeSharedWorkerConnector(*rfh2), kWorkerUrl, "name",
                        &client2, &local_port2);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return worker.CheckReceivedConnect(nullptr, nullptr); }));
  ASSERT_TRUE(client2.CheckReceivedOnCreated());

  // Keep an active third client while Pages 1 and 2 enter BFCache so neither is
  // blocked as the last active client on store.
  std::unique_ptr<TestWebContents> web_contents3 = CreateWebContents(kPageUrl);
  TestRenderFrameHost* rfh3 = web_contents3->GetPrimaryMainFrame();
  MockSharedWorkerClient client3;
  MessagePortChannel local_port3;
  ConnectToSharedWorker(MakeSharedWorkerConnector(*rfh3), kWorkerUrl, "name",
                        &client3, &local_port3);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return worker.CheckReceivedConnect(nullptr, nullptr); }));
  ASSERT_TRUE(client3.CheckReceivedOnCreated());

  NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents2.get(), GURL("http://other2.example/"));
  ASSERT_TRUE(weak_rfh2);
  ASSERT_TRUE(weak_rfh2->IsInBackForwardCache());

  NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents1.get(), GURL("http://other1.example/"));
  ASSERT_TRUE(weak_rfh1);
  ASSERT_TRUE(weak_rfh1->IsInBackForwardCache());

  // Drop the active client so only the two BFCached pages remain connected, and
  // put Page 1's subframe in pending-deletion state.
  web_contents3.reset();
  child1->SetLifecycleState(
      RenderFrameHostLifecycleStateImpl::kReadyToBeDeleted);
  ASSERT_FALSE(child1->IsInBackForwardCache());

  // CanRestoreEntry() must not treat the pending-deletion subframe as an active
  // client: it must neither evict Page 2 nor mark Page 1 ineligible.
  EXPECT_TRUE(
      web_contents1->GetController().GetBackForwardCache().CanRestoreEntry(
          page1_entry_id));
  ASSERT_TRUE(weak_rfh2);
  EXPECT_FALSE(weak_rfh2->is_evicted_from_back_forward_cache());
  EXPECT_FALSE(weak_rfh1->is_evicted_from_back_forward_cache());
}

TEST_P(SharedWorkerServiceImplCreationContextTest,
       CreationContextTypeMismatchUMA) {
  base::HistogramTester histogram_tester;
  const std::string kName =
      "uma_name_" + base::NumberToString(static_cast<int>(test_case()));
  const GURL kUrl("https://example.com/w.js");

  std::unique_ptr<TestWebContents> web_contents =
      CreateWebContents(GURL("https://example.com/"));
  TestRenderFrameHost* rfh = web_contents->GetPrimaryMainFrame();

  blink::mojom::SharedWorkerCreationContextType renderer_type;
  SharedWorkerServiceImpl::SharedWorkerCreationContextTypeMismatch
      expected_uma_bucket;

  switch (test_case()) {
    case ContextTypeTestCase::kMatch:
      renderer_type = blink::mojom::SharedWorkerCreationContextType::kSecure;
      expected_uma_bucket = SharedWorkerServiceImpl::
          SharedWorkerCreationContextTypeMismatch::kMatch;
      break;
    case ContextTypeTestCase::kMismatchRendererSecure: {
      auto policies = rfh->policy_container_host()->policies().Clone();
      policies.is_web_secure_context = false;
      rfh->SetPolicyContainerHostForTesting(
          base::MakeRefCounted<PolicyContainerHost>(std::move(policies)),
          blink::InitiatorStateToken());
    }
      renderer_type = blink::mojom::SharedWorkerCreationContextType::kSecure;
      expected_uma_bucket =
          SharedWorkerServiceImpl::SharedWorkerCreationContextTypeMismatch::
              kMismatchRendererSecureBrowserNonsecure;
      break;
    case ContextTypeTestCase::kMismatchRendererNonsecure:
      renderer_type = blink::mojom::SharedWorkerCreationContextType::kNonsecure;
      expected_uma_bucket =
          SharedWorkerServiceImpl::SharedWorkerCreationContextTypeMismatch::
              kMismatchRendererNonsecureBrowserSecure;
      break;
  }

  MockSharedWorkerClient client;
  MessagePortChannel local_port;
  ConnectToSharedWorkerWithContextType(MakeSharedWorkerConnector(*rfh), kUrl,
                                       kName, renderer_type, &client,
                                       &local_port);

  EXPECT_TRUE(base::test::RunUntil([&histogram_tester, expected_uma_bucket]() {
    return histogram_tester.GetBucketCount(
               "Content.SharedWorker.CreationContextTypeMismatch",
               static_cast<int>(expected_uma_bucket)) == 1;
  }));
}

TEST_P(SharedWorkerServiceImplCreationContextTest, SpoofingProtection) {
  if (test_case() != ContextTypeTestCase::kMismatchRendererSecure) {
    GTEST_SKIP()
        << "Only test spoofing protection for renderer secure mismatch";
  }

  const std::string kName = "spoof_name";
  const GURL kUrl("https://example.com/w.js");

  // 1. Create a legitimate Secure worker.
  std::unique_ptr<TestWebContents> web_contents_b =
      CreateWebContents(GURL("https://example.com/"));
  TestRenderFrameHost* rfh_b = web_contents_b->GetPrimaryMainFrame();
  EXPECT_TRUE(rfh_b->policy_container_host()->policies().is_web_secure_context);

  MockSharedWorkerClient client_b;
  MessagePortChannel local_port_b;
  ConnectToSharedWorkerWithContextType(
      MakeSharedWorkerConnector(*rfh_b), kUrl, kName,
      blink::mojom::SharedWorkerCreationContextType::kSecure, &client_b,
      &local_port_b);

  auto [factory_receiver, process_id] = WaitForFactoryReceiver();
  MockSharedWorkerFactory factory(std::move(factory_receiver));
  {
    base::RunLoop run_loop;
    factory.SetCreateWorkerCallback(run_loop.QuitClosure());
    run_loop.Run();
  }
  mojo::Remote<blink::mojom::SharedWorkerHost> worker_host;
  mojo::PendingReceiver<blink::mojom::SharedWorker> worker_receiver;
  EXPECT_TRUE(factory.CheckReceivedCreateSharedWorker(
      kUrl, kName, std::vector<network::mojom::ContentSecurityPolicyPtr>(),
      &worker_host, &worker_receiver));
  MockSharedWorker worker(std::move(worker_receiver));

  // 2. Attempt to connect from a Non-secure context spoofing as Secure.
  std::unique_ptr<TestWebContents> web_contents_a =
      CreateWebContents(GURL("https://example.com/"));
  TestRenderFrameHost* rfh_a = web_contents_a->GetPrimaryMainFrame();
  {
    auto policies = rfh_a->policy_container_host()->policies().Clone();
    policies.is_web_secure_context = false;
    rfh_a->SetPolicyContainerHostForTesting(
        base::MakeRefCounted<PolicyContainerHost>(std::move(policies)),
        blink::InitiatorStateToken());
  }

  MockSharedWorkerClient client_a;
  MessagePortChannel local_port_a;
  ConnectToSharedWorkerWithContextType(
      MakeSharedWorkerConnector(*rfh_a), kUrl, kName,
      blink::mojom::SharedWorkerCreationContextType::kSecure, &client_a,
      &local_port_a);

  if (is_flag_enabled()) {
    // Rejection expected.
    EXPECT_TRUE(base::test::RunUntil(
        [&client_a]() { return client_a.CheckReceivedOnScriptLoadFailed(); }));
  } else {
    // Connection success expected (vulnerable state).
    EXPECT_TRUE(base::test::RunUntil(
        [&worker]() { return worker.CheckReceivedConnect(nullptr, nullptr); }));
  }
}

INSTANTIATE_TEST_SUITE_P(
    All,
    SharedWorkerServiceImplCreationContextTest,
    testing::Combine(
        testing::Bool(),
        testing::Values(ContextTypeTestCase::kMatch,
                        ContextTypeTestCase::kMismatchRendererSecure,
                        ContextTypeTestCase::kMismatchRendererNonsecure)));

// Tests the security hardening that prevents a compromised renderer from
// starting a cross-origin SharedWorker from a chrome-extension:// context.
// See https://crbug.com/504073872.
TEST_F(SharedWorkerServiceImplTest, ExtensionCrossOriginSameOriginCheck) {
  // Required to make url::Origin recognize "chrome-extension" as a standard
  // scheme in the content_unittests environment.
  url::ScopedSchemeRegistryForTests scoped_registry;
  url::AddStandardScheme("chrome-extension", url::SCHEME_WITH_HOST);

  // Enable the security check feature.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      features::kEnforceSharedWorkerSameOriginCheck);

  // Set up a renderer process with an extension origin.
  const GURL kExtensionUrl("chrome-extension://abc/");
  const GURL kWorkerUrl("https://example.com/worker.js");
  const char kName[] = "name";

  std::unique_ptr<TestWebContents> web_contents =
      CreateWebContents(kExtensionUrl);
  TestRenderFrameHost* render_frame_host = web_contents->GetPrimaryMainFrame();
  MockRenderProcessHost* renderer_host = render_frame_host->GetProcess();

  EXPECT_EQ(kExtensionUrl, web_contents->GetLastCommittedURL());
  EXPECT_EQ("chrome-extension",
            render_frame_host->GetStorageKey().origin().scheme());

  int initial_bad_msg_count = renderer_host->bad_msg_count();

  // Create worker info with a cross-origin script URL (https://example.com).
  auto options = blink::mojom::WorkerOptions::New();
  options->name = kName;
  blink::mojom::SharedWorkerInfoPtr info(blink::mojom::SharedWorkerInfo::New(
      kWorkerUrl, std::move(options),
      std::vector<network::mojom::ContentSecurityPolicyPtr>(),
      blink::mojom::FetchClientSettingsObject::New(
          []() {
            auto policies = blink::mojom::PolicyContainerPolicies::New();
            policies->referrer_policy =
                network::mojom::ReferrerPolicy::kDefault;
            return policies;
          }(),
          GURL(), blink::mojom::InsecureRequestsPolicy::kDoNotUpgrade),
      /*outside_settings_reporter=*/mojo::NullRemote(),
      blink::mojom::SharedWorkerSameSiteCookies::kAll,
      /*extended_lifetime=*/false, network::PermissionsPolicyFeaturesBitset()));

  blink::MessagePortDescriptorPair pipe;
  mojo::PendingRemote<blink::mojom::SharedWorkerClient> client_proxy;
  MockSharedWorkerClient client;
  client.Bind(client_proxy.InitWithNewPipeAndPassReceiver());

  SharedWorkerServiceImpl* service = static_cast<SharedWorkerServiceImpl*>(
      browser_context_->GetDefaultStoragePartition()->GetSharedWorkerService());

  // Simulate a renderer calling ConnectToWorker with a cross-origin URL.
  service->ConnectToWorker(
      render_frame_host->GetGlobalId(), std::move(info),
      std::move(client_proxy),
      blink::mojom::SharedWorkerCreationContextType::kSecure,
      blink::MessagePortChannel(pipe.TakePort1()), nullptr, std::nullopt);

  // The browser process should detect the cross-origin request from the
  // extension and terminate the renderer (reflected as a bad message count).
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return renderer_host->bad_msg_count() > initial_bad_msg_count;
  }));
}

// Verifies that the same same-origin hardening also applies to Isolated Web
// Apps (isolated-app://), preventing a compromised IWA renderer from
// starting cross-origin SharedWorkers.
TEST_F(SharedWorkerServiceImplTest, IwaCrossOriginSameOriginCheck) {
  url::ScopedSchemeRegistryForTests scoped_registry;
  url::AddStandardScheme("isolated-app", url::SCHEME_WITH_HOST);

  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      features::kEnforceSharedWorkerSameOriginCheck);

  const GURL kIwaUrl("isolated-app://abc/");
  const GURL kWorkerUrl("https://example.com/worker.js");
  const char kName[] = "name";

  std::unique_ptr<TestWebContents> web_contents = CreateWebContents(kIwaUrl);
  TestRenderFrameHost* render_frame_host = web_contents->GetPrimaryMainFrame();
  MockRenderProcessHost* renderer_host = render_frame_host->GetProcess();

  int initial_bad_msg_count = renderer_host->bad_msg_count();

  auto options = blink::mojom::WorkerOptions::New();
  options->name = kName;
  blink::mojom::SharedWorkerInfoPtr info(blink::mojom::SharedWorkerInfo::New(
      kWorkerUrl, std::move(options),
      std::vector<network::mojom::ContentSecurityPolicyPtr>(),
      blink::mojom::FetchClientSettingsObject::New(
          []() {
            auto policies = blink::mojom::PolicyContainerPolicies::New();
            policies->referrer_policy =
                network::mojom::ReferrerPolicy::kDefault;
            return policies;
          }(),
          GURL(), blink::mojom::InsecureRequestsPolicy::kDoNotUpgrade),
      /*outside_settings_reporter=*/mojo::NullRemote(),
      blink::mojom::SharedWorkerSameSiteCookies::kAll,
      /*extended_lifetime=*/false, network::PermissionsPolicyFeaturesBitset()));

  blink::MessagePortDescriptorPair pipe;
  mojo::PendingRemote<blink::mojom::SharedWorkerClient> client_proxy;
  MockSharedWorkerClient client;
  client.Bind(client_proxy.InitWithNewPipeAndPassReceiver());

  SharedWorkerServiceImpl* service = static_cast<SharedWorkerServiceImpl*>(
      browser_context_->GetDefaultStoragePartition()->GetSharedWorkerService());

  service->ConnectToWorker(
      render_frame_host->GetGlobalId(), std::move(info),
      std::move(client_proxy),
      blink::mojom::SharedWorkerCreationContextType::kSecure,
      blink::MessagePortChannel(pipe.TakePort1()), nullptr, std::nullopt);

  // IWA cross-origin request should also be blocked.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return renderer_host->bad_msg_count() > initial_bad_msg_count;
  }));
}

// Verifies that when the security feature flag is disabled, cross-origin
// SharedWorker creation from extensions is allowed (legacy behavior).
TEST_F(SharedWorkerServiceImplTest, ExtensionSameOriginCheckFlagOff) {
  url::ScopedSchemeRegistryForTests scoped_registry;
  url::AddStandardScheme("chrome-extension", url::SCHEME_WITH_HOST);

  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kEnforceSharedWorkerSameOriginCheck);

  const GURL kExtensionUrl("chrome-extension://abc/");
  const GURL kWorkerUrl("https://example.com/worker.js");
  const char kName[] = "name";

  std::unique_ptr<TestWebContents> web_contents =
      CreateWebContents(kExtensionUrl);
  TestRenderFrameHost* render_frame_host = web_contents->GetPrimaryMainFrame();
  MockRenderProcessHost* renderer_host = render_frame_host->GetProcess();

  int initial_bad_msg_count = renderer_host->bad_msg_count();

  auto options = blink::mojom::WorkerOptions::New();
  options->name = kName;
  blink::mojom::SharedWorkerInfoPtr info(blink::mojom::SharedWorkerInfo::New(
      kWorkerUrl, std::move(options),
      std::vector<network::mojom::ContentSecurityPolicyPtr>(),
      blink::mojom::FetchClientSettingsObject::New(
          []() {
            auto policies = blink::mojom::PolicyContainerPolicies::New();
            policies->referrer_policy =
                network::mojom::ReferrerPolicy::kDefault;
            return policies;
          }(),
          GURL(), blink::mojom::InsecureRequestsPolicy::kDoNotUpgrade),
      /*outside_settings_reporter=*/mojo::NullRemote(),
      blink::mojom::SharedWorkerSameSiteCookies::kAll,
      /*extended_lifetime=*/false, network::PermissionsPolicyFeaturesBitset()));

  blink::MessagePortDescriptorPair pipe;
  mojo::PendingRemote<blink::mojom::SharedWorkerClient> client_proxy;
  MockSharedWorkerClient client;
  client.Bind(client_proxy.InitWithNewPipeAndPassReceiver());

  SharedWorkerServiceImpl* service = static_cast<SharedWorkerServiceImpl*>(
      browser_context_->GetDefaultStoragePartition()->GetSharedWorkerService());

  TestSharedWorkerServiceObserver observer;
  base::ScopedObservation<SharedWorkerService, SharedWorkerService::Observer>
      observation(&observer);
  observation.Observe(service);

  service->ConnectToWorker(
      render_frame_host->GetGlobalId(), std::move(info),
      std::move(client_proxy),
      blink::mojom::SharedWorkerCreationContextType::kSecure,
      blink::MessagePortChannel(pipe.TakePort1()), nullptr, std::nullopt);

  // With the flag off, the connection should proceed to host creation
  // instead of being blocked with a bad message.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return observer.GetWorkerCount() > 0 ||
           client.CheckReceivedOnScriptLoadFailed() ||
           renderer_host->bad_msg_count() > initial_bad_msg_count;
  }));
  EXPECT_EQ(initial_bad_msg_count, renderer_host->bad_msg_count());
}

TEST_F(SharedWorkerServiceImplTest, EvictBFCachedClientsIfLastActive) {
  std::unique_ptr<TestWebContents> web_contents1 =
      CreateWebContents(GURL("http://example.com/"));
  TestRenderFrameHost* rfh1 = web_contents1->GetPrimaryMainFrame();
  MockRenderProcessHost* renderer_host1 = rfh1->GetProcess();
  const int process_id1 = renderer_host1->GetDeprecatedID();
  renderer_host1->OverrideBinderForTesting(
      blink::mojom::SharedWorkerFactory::Name_,
      base::BindRepeating(&SharedWorkerServiceImplTest::BindSharedWorkerFactory,
                          base::Unretained(this), process_id1));

  std::unique_ptr<TestWebContents> web_contents2 =
      CreateWebContents(GURL("http://example.com/"));
  TestRenderFrameHost* rfh2 = web_contents2->GetPrimaryMainFrame();

  MockSharedWorkerClient client1;
  MessagePortChannel local_port1;
  const GURL kUrl("http://example.com/w.js");
  ConnectToSharedWorker(MakeSharedWorkerConnector(*rfh1), kUrl, "name",
                        &client1, &local_port1);

  MockSharedWorkerClient client2;
  MessagePortChannel local_port2;
  ConnectToSharedWorker(MakeSharedWorkerConnector(*rfh2), kUrl, "name",
                        &client2, &local_port2);

  RenderFrameHostImpl* rfh_impl1 = static_cast<RenderFrameHostImpl*>(rfh1);
  RenderFrameHostImpl* rfh_impl2 = static_cast<RenderFrameHostImpl*>(rfh2);

  SharedWorkerServiceImpl* service = static_cast<SharedWorkerServiceImpl*>(
      browser_context_->GetDefaultStoragePartition()->GetSharedWorkerService());

  // 1. When rfh2 is Active:
  // EvictBFCachedClientsIfLastActive returns false because rfh2 is active.
  EXPECT_FALSE(service->EvictBFCachedClientsIfLastActive(rfh_impl1));
  EXPECT_FALSE(rfh_impl2->is_evicted_from_back_forward_cache());

  // 2. When rfh2 is in BackForwardCache:
  rfh_impl2->SetLifecycleState(
      RenderFrameHostImpl::LifecycleStateImpl::kInBackForwardCache);
  // EvictBFCachedClientsIfLastActive returns true (rfh1 is last active client)
  // and evicts rfh2 from BFCache.
  EXPECT_TRUE(service->EvictBFCachedClientsIfLastActive(rfh_impl1));
  EXPECT_TRUE(rfh_impl2->is_evicted_from_back_forward_cache());

  // 3. When a client (rfh3) is pending deletion (neither active nor in
  // BFCache):
  std::unique_ptr<TestWebContents> web_contents3 =
      CreateWebContents(GURL("http://example.com/"));
  TestRenderFrameHost* rfh3 = web_contents3->GetPrimaryMainFrame();
  MockSharedWorkerClient client3;
  MessagePortChannel local_port3;
  ConnectToSharedWorker(MakeSharedWorkerConnector(*rfh3), kUrl, "name",
                        &client3, &local_port3);
  RenderFrameHostImpl* rfh_impl3 = static_cast<RenderFrameHostImpl*>(rfh3);

  rfh_impl3->SetLifecycleState(
      RenderFrameHostImpl::LifecycleStateImpl::kRunningUnloadHandlers);
  // EvictBFCachedClientsIfLastActive returns true because rfh1 is the last
  // active client (rfh3 is pending deletion, so not active), but rfh3 is not
  // evicted from BFCache because it is not in BFCache.
  EXPECT_TRUE(service->EvictBFCachedClientsIfLastActive(rfh_impl1));
  EXPECT_FALSE(rfh_impl3->is_evicted_from_back_forward_cache());
}

// Verifies that ConnectToWorker fails with OnScriptLoadFailed when the
// requesting process does not have data access permission for the origin.
TEST_F(SharedWorkerServiceImplTest, CanAccessDataForOriginDenied) {
  const GURL kUrl("https://example.com/");
  const GURL kWorkerUrl("https://example.com/worker.js");

  std::unique_ptr<TestWebContents> web_contents = CreateWebContents(kUrl);
  TestRenderFrameHost* render_frame_host = web_contents->GetPrimaryMainFrame();
  MockRenderProcessHost* renderer_host = render_frame_host->GetProcess();

  UrlInfo pdf_url_info(UrlInfoInit(kUrl).WithEmbedderIsolationInfo(
      EmbedderIsolationInfo::CreateForPdf()));
  scoped_refptr<SiteInstanceImpl> pdf_site_instance =
      SiteInstanceImpl::CreateForUrlInfo(browser_context_.get(), pdf_url_info,
                                         /*is_guest=*/false,
                                         /*is_fenced=*/false,
                                         /*is_fixed_storage_partition=*/false);
  auto* policy = ChildProcessSecurityPolicyImpl::GetInstance();
  policy->Remove(renderer_host->GetID());
  policy->AddForTesting(renderer_host->GetID(), browser_context_.get());
  policy->LockProcess(
      renderer_host->GetID(),
      ProcessLock::FromSiteInfo(pdf_site_instance->GetSiteInfo()));
  policy->IncludeIsolationContext(renderer_host->GetDeprecatedID(),
                                  pdf_site_instance->GetIsolationContext());

  ASSERT_FALSE(policy->CanAccessDataForOrigin(
      renderer_host->GetID().value(),
      render_frame_host->GetStorageKey().origin()));

  auto options = blink::mojom::WorkerOptions::New();
  options->name = "name";
  blink::mojom::SharedWorkerInfoPtr info(blink::mojom::SharedWorkerInfo::New(
      kWorkerUrl, std::move(options),
      std::vector<network::mojom::ContentSecurityPolicyPtr>(),
      blink::mojom::FetchClientSettingsObject::New(
          []() {
            auto policies = blink::mojom::PolicyContainerPolicies::New();
            policies->referrer_policy =
                network::mojom::ReferrerPolicy::kDefault;
            return policies;
          }(),
          GURL(), blink::mojom::InsecureRequestsPolicy::kDoNotUpgrade),
      /*outside_settings_reporter=*/mojo::NullRemote(),
      blink::mojom::SharedWorkerSameSiteCookies::kAll,
      /*extended_lifetime=*/false, network::PermissionsPolicyFeaturesBitset()));

  blink::MessagePortDescriptorPair pipe;
  mojo::PendingRemote<blink::mojom::SharedWorkerClient> client_proxy;
  MockSharedWorkerClient client;
  client.Bind(client_proxy.InitWithNewPipeAndPassReceiver());

  SharedWorkerServiceImpl* service = static_cast<SharedWorkerServiceImpl*>(
      browser_context_->GetDefaultStoragePartition()->GetSharedWorkerService());

  service->ConnectToWorker(
      render_frame_host->GetGlobalId(), std::move(info),
      std::move(client_proxy),
      blink::mojom::SharedWorkerCreationContextType::kSecure,
      blink::MessagePortChannel(pipe.TakePort1()), nullptr, std::nullopt);

  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return client.CheckReceivedOnScriptLoadFailed(); }));
}

TEST_F(SharedWorkerServiceImplTest,
       InvalidPermissionsPolicyTriggersBadMessage) {
  base::test::ScopedFeatureList feature_list(
      blink::features::kPermissionsPolicyForSharedWorkers);

  const GURL kUrl("https://example.com/");
  const GURL kWorkerUrl("https://example.com/w.js");

  std::unique_ptr<TestWebContents> web_contents = CreateWebContents(kUrl);
  TestRenderFrameHost* render_frame_host = web_contents->GetPrimaryMainFrame();

  // Navigate with a Permissions-Policy header that disables kUsb and restricts
  // kHid to 'self', while leaving kSerial without a declared policy (enabled
  // for 'self' by default).
  network::ParsedPermissionsPolicy header_policy(2);
  header_policy[0].feature = network::mojom::PermissionsPolicyFeature::kUsb;
  header_policy[1].feature = network::mojom::PermissionsPolicyFeature::kHid;
  header_policy[1].self_if_matches = url::Origin::Create(kUrl);
  auto navigation_simulator =
      NavigationSimulator::CreateRendererInitiated(kUrl, render_frame_host);
  navigation_simulator->SetPermissionsPolicyHeader(header_policy);
  navigation_simulator->Commit();
  render_frame_host = web_contents->GetPrimaryMainFrame();

  auto connect_with_policy =
      [&](mojo::Remote<blink::mojom::SharedWorkerConnector>& connector,
          const GURL& worker_url,
          const network::PermissionsPolicyFeaturesBitset& worker_policy) {
        auto options = blink::mojom::WorkerOptions::New();
        options->name = "name";
        blink::mojom::SharedWorkerInfoPtr info(
            blink::mojom::SharedWorkerInfo::New(
                worker_url, std::move(options),
                std::vector<network::mojom::ContentSecurityPolicyPtr>(),
                blink::mojom::FetchClientSettingsObject::New(
                    []() {
                      auto policies =
                          blink::mojom::PolicyContainerPolicies::New();
                      policies->referrer_policy =
                          network::mojom::ReferrerPolicy::kDefault;
                      return policies;
                    }(),
                    GURL(),
                    blink::mojom::InsecureRequestsPolicy::kDoNotUpgrade),
                /*outside_settings_reporter=*/mojo::NullRemote(),
                blink::mojom::SharedWorkerSameSiteCookies::kAll,
                /*extended_lifetime=*/false, worker_policy));

        blink::MessagePortDescriptorPair pipe;
        mojo::PendingRemote<blink::mojom::SharedWorkerClient> client_proxy;
        std::ignore = client_proxy.InitWithNewPipeAndPassReceiver();

        connector->Connect(
            std::move(info), std::move(client_proxy),
            blink::mojom::SharedWorkerCreationContextType::kSecure,
            pipe.TakePort1(), mojo::NullRemote());
        connector.FlushForTesting();
      };

  // 1. Requesting an allowed feature (kSerial) should NOT trigger a bad
  // message.
  {
    mojo::Remote<blink::mojom::SharedWorkerConnector> connector =
        MakeSharedWorkerConnector(*render_frame_host);

    network::PermissionsPolicyFeaturesBitset valid_policy;
    valid_policy.Add(network::mojom::PermissionsPolicyFeature::kSerial);

    mojo::test::BadMessageObserver bad_message_observer;
    connect_with_policy(connector, kWorkerUrl, valid_policy);
    EXPECT_FALSE(bad_message_observer.got_bad_message());
  }

  // 2. Requesting a feature disabled in the creator context (kUsb) MUST trigger
  // SWH_INVALID_PERMISSIONS_POLICY, since the renderer should always check
  // whether the policy is allowed in the parent context.
  {
    mojo::Remote<blink::mojom::SharedWorkerConnector> connector =
        MakeSharedWorkerConnector(*render_frame_host);

    network::PermissionsPolicyFeaturesBitset disallowed_policy;
    disallowed_policy.Add(network::mojom::PermissionsPolicyFeature::kUsb);

    mojo::test::BadMessageObserver bad_message_observer;
    connect_with_policy(connector, kWorkerUrl, disallowed_policy);
    EXPECT_EQ("SWH_INVALID_PERMISSIONS_POLICY",
              bad_message_observer.WaitForBadMessage());
  }

  // 3. Requesting a feature with a default allowlist of 'self' (kSerial) and no
  // declared policy in the creator context for a data: URL worker (which has an
  // opaque origin) should NOT trigger a bad message.
  {
    mojo::Remote<blink::mojom::SharedWorkerConnector> connector =
        MakeSharedWorkerConnector(*render_frame_host);

    network::PermissionsPolicyFeaturesBitset valid_policy;
    valid_policy.Add(network::mojom::PermissionsPolicyFeature::kSerial);

    mojo::test::BadMessageObserver bad_message_observer;
    connect_with_policy(connector, GURL("data:text/javascript,"), valid_policy);
    EXPECT_FALSE(bad_message_observer.got_bad_message());
  }

  // 4. Requesting a feature with a declared policy of 'self' (kHid) for a
  // same-origin worker should NOT trigger a bad message.
  {
    mojo::Remote<blink::mojom::SharedWorkerConnector> connector =
        MakeSharedWorkerConnector(*render_frame_host);

    network::PermissionsPolicyFeaturesBitset valid_policy;
    valid_policy.Add(network::mojom::PermissionsPolicyFeature::kHid);

    mojo::test::BadMessageObserver bad_message_observer;
    connect_with_policy(connector, kWorkerUrl, valid_policy);
    EXPECT_FALSE(bad_message_observer.got_bad_message());
  }

  // 5. Requesting a feature with a declared policy of 'self' (kHid) for a
  // data: URL worker (which has an opaque origin) MUST trigger
  // SWH_INVALID_PERMISSIONS_POLICY.
  {
    mojo::Remote<blink::mojom::SharedWorkerConnector> connector =
        MakeSharedWorkerConnector(*render_frame_host);

    network::PermissionsPolicyFeaturesBitset disallowed_policy;
    disallowed_policy.Add(network::mojom::PermissionsPolicyFeature::kHid);

    mojo::test::BadMessageObserver bad_message_observer;
    connect_with_policy(connector, GURL("data:text/javascript,"),
                        disallowed_policy);
    EXPECT_EQ("SWH_INVALID_PERMISSIONS_POLICY",
              bad_message_observer.WaitForBadMessage());
  }

  // 6. Requesting a feature which is not in the creator context's feature list
  // (kNotFound) MUST trigger SWH_INVALID_PERMISSIONS_POLICY.
  {
    mojo::Remote<blink::mojom::SharedWorkerConnector> connector =
        MakeSharedWorkerConnector(*render_frame_host);

    ASSERT_FALSE(
        render_frame_host->GetPermissionsPolicy()->GetFeatureList().contains(
            network::mojom::PermissionsPolicyFeature::kNotFound));
    network::PermissionsPolicyFeaturesBitset unknown_policy;
    unknown_policy.Add(network::mojom::PermissionsPolicyFeature::kNotFound);

    mojo::test::BadMessageObserver bad_message_observer;
    connect_with_policy(connector, kWorkerUrl, unknown_policy);
    EXPECT_EQ("SWH_INVALID_PERMISSIONS_POLICY",
              bad_message_observer.WaitForBadMessage());
  }
}

TEST_F(SharedWorkerServiceImplTest,
       CrossOriginSharedWorkerPermissionsPolicyUsesCreatorOrigin) {
  base::test::ScopedFeatureList feature_list(
      blink::features::kPermissionsPolicyForSharedWorkers);

  class AllowCrossOriginSharedWorkerBrowserClient
      : public TestContentBrowserClient {
   public:
    bool DoesSchemeAllowCrossOriginSharedWorker(
        const std::string& scheme) override {
      return scheme == url::kHttpsScheme;
    }
  };
  AllowCrossOriginSharedWorkerBrowserClient browser_client;
  ScopedContentBrowserClientSetting browser_client_setting(&browser_client);

  const GURL kUrl("https://example.com/");
  const GURL kCrossOriginWorkerUrl("https://other.example/w.js");

  std::unique_ptr<TestWebContents> web_contents = CreateWebContents(kUrl);
  TestRenderFrameHost* render_frame_host = web_contents->GetPrimaryMainFrame();

  // Navigate with `Permissions-Policy: hid=(self)`.
  network::ParsedPermissionsPolicy header_policy(1);
  header_policy[0].feature = network::mojom::PermissionsPolicyFeature::kHid;
  header_policy[0].self_if_matches = url::Origin::Create(kUrl);
  auto navigation_simulator =
      NavigationSimulator::CreateRendererInitiated(kUrl, render_frame_host);
  navigation_simulator->SetPermissionsPolicyHeader(header_policy);
  navigation_simulator->Commit();
  render_frame_host = web_contents->GetPrimaryMainFrame();

  // Because the cross-origin shared worker runs in the creator's origin
  // (`storage_key.origin()`), delegating `kHid` must be allowed without
  // triggering SWH_INVALID_PERMISSIONS_POLICY.
  mojo::Remote<blink::mojom::SharedWorkerConnector> connector =
      MakeSharedWorkerConnector(*render_frame_host);

  network::PermissionsPolicyFeaturesBitset valid_policy;
  valid_policy.Add(network::mojom::PermissionsPolicyFeature::kHid);

  auto options = blink::mojom::WorkerOptions::New();
  options->name = "name";
  auto policies = blink::mojom::PolicyContainerPolicies::New();
  policies->referrer_policy = network::mojom::ReferrerPolicy::kDefault;
  blink::mojom::SharedWorkerInfoPtr info = blink::mojom::SharedWorkerInfo::New(
      kCrossOriginWorkerUrl, std::move(options),
      std::vector<network::mojom::ContentSecurityPolicyPtr>(),
      blink::mojom::FetchClientSettingsObject::New(
          std::move(policies), GURL(),
          blink::mojom::InsecureRequestsPolicy::kDoNotUpgrade),
      /*outside_settings_reporter=*/mojo::NullRemote(),
      blink::mojom::SharedWorkerSameSiteCookies::kAll,
      /*extended_lifetime=*/false, valid_policy);

  blink::MessagePortDescriptorPair pipe;
  mojo::PendingRemote<blink::mojom::SharedWorkerClient> client_proxy;
  std::ignore = client_proxy.InitWithNewPipeAndPassReceiver();

  mojo::test::BadMessageObserver bad_message_observer;
  connector->Connect(std::move(info), std::move(client_proxy),
                     blink::mojom::SharedWorkerCreationContextType::kSecure,
                     pipe.TakePort1(), mojo::NullRemote());
  connector.FlushForTesting();
  EXPECT_FALSE(bad_message_observer.got_bad_message());
}

TEST_F(SharedWorkerServiceImplTest,
       PermissionsPolicyMismatchOnExistingSharedWorker) {
  base::test::ScopedFeatureList scoped_feature_list(
      blink::features::kPermissionsPolicyForSharedWorkers);

  const GURL kUrl("https://example.com/");
  const GURL kWorkerUrl("https://example.com/worker.js");

  std::unique_ptr<TestWebContents> web_contents = CreateWebContents(kUrl);
  TestRenderFrameHost* render_frame_host = web_contents->GetPrimaryMainFrame();

  auto make_info = [&](const network::PermissionsPolicyFeaturesBitset& policy) {
    auto options = blink::mojom::WorkerOptions::New();
    options->name = "name";
    auto policies = blink::mojom::PolicyContainerPolicies::New();
    policies->referrer_policy = network::mojom::ReferrerPolicy::kDefault;
    return blink::mojom::SharedWorkerInfo::New(
        kWorkerUrl, std::move(options),
        std::vector<network::mojom::ContentSecurityPolicyPtr>(),
        blink::mojom::FetchClientSettingsObject::New(
            std::move(policies), GURL(),
            blink::mojom::InsecureRequestsPolicy::kDoNotUpgrade),
        /*outside_settings_reporter=*/mojo::NullRemote(),
        blink::mojom::SharedWorkerSameSiteCookies::kAll,
        /*extended_lifetime=*/false, policy);
  };

  network::PermissionsPolicyFeaturesBitset policy;
  policy.Add(network::mojom::PermissionsPolicyFeature::kSerial);
  policy.Add(network::mojom::PermissionsPolicyFeature::kUsb);

  SharedWorkerServiceImpl* service = static_cast<SharedWorkerServiceImpl*>(
      browser_context_->GetDefaultStoragePartition()->GetSharedWorkerService());

  // First client creates the SharedWorker with `{serial, usb}`.
  blink::MessagePortDescriptorPair pipe1;
  mojo::PendingRemote<blink::mojom::SharedWorkerClient> client_proxy1;
  MockSharedWorkerClient client1;
  client1.Bind(client_proxy1.InitWithNewPipeAndPassReceiver());
  service->ConnectToWorker(
      render_frame_host->GetGlobalId(), make_info(policy),
      std::move(client_proxy1),
      blink::mojom::SharedWorkerCreationContextType::kSecure,
      blink::MessagePortChannel(pipe1.TakePort1()), nullptr, std::nullopt);
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return client1.CheckReceivedOnCreated(); }));

  // Second client connects with a mismatched permissions policy (empty).
  blink::MessagePortDescriptorPair pipe2;
  mojo::PendingRemote<blink::mojom::SharedWorkerClient> client_proxy2;
  MockSharedWorkerClient client2;
  client2.Bind(client_proxy2.InitWithNewPipeAndPassReceiver());
  service->ConnectToWorker(
      render_frame_host->GetGlobalId(),
      make_info(network::PermissionsPolicyFeaturesBitset()),
      std::move(client_proxy2),
      blink::mojom::SharedWorkerCreationContextType::kSecure,
      blink::MessagePortChannel(pipe2.TakePort1()), nullptr, std::nullopt);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return client2.CheckReceivedOnScriptLoadFailed(); }));

  // Third client connects with a matching permissions policy (`{serial, usb}`).
  blink::MessagePortDescriptorPair pipe3;
  mojo::PendingRemote<blink::mojom::SharedWorkerClient> client_proxy3;
  MockSharedWorkerClient client3;
  client3.Bind(client_proxy3.InitWithNewPipeAndPassReceiver());
  service->ConnectToWorker(
      render_frame_host->GetGlobalId(), make_info(policy),
      std::move(client_proxy3),
      blink::mojom::SharedWorkerCreationContextType::kSecure,
      blink::MessagePortChannel(pipe3.TakePort1()), nullptr, std::nullopt);
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return client3.CheckReceivedOnCreated(); }));
  EXPECT_FALSE(client3.CheckReceivedOnScriptLoadFailed());
}

// Regression test for https://crbug.com/571966729: verifies that a
// SharedWorkerConnector bound to a document is disconnected when the frame
// commits a new document in the same RenderFrameHost, preventing both queued
// and subsequent Connect() calls from the previous document from executing
// against the new document's origin and StorageKey.
TEST_F(SharedWorkerServiceImplTest, ConnectorResetOnCrossDocumentNavigation) {
  base::test::ScopedFeatureList feature_list;
  InitAndEnableRenderDocumentFeature(
      &feature_list,
      GetRenderDocumentLevelName(RenderDocumentLevel::kCrashedFrame));

  const GURL kUrlA("http://a.example.com/");
  const GURL kUrlB("http://b.example.com/");
  const GURL kWorkerUrlB("http://b.example.com/w.js");

  std::unique_ptr<TestWebContents> web_contents = CreateWebContents(kUrlA);
  // Disable back/forward cache so the previous document is destroyed on
  // navigation rather than being preserved.
  web_contents->GetController().GetBackForwardCache().DisableForTesting(
      BackForwardCache::TEST_REQUIRES_NO_CACHING);

  TestRenderFrameHost* rfh = web_contents->GetPrimaryMainFrame();
  const GlobalRenderFrameHostId rfh_id = rfh->GetGlobalId();
  mojo::Remote<blink::mojom::SharedWorkerConnector> queued_connector =
      MakeSharedWorkerConnector(*rfh);
  mojo::Remote<blink::mojom::SharedWorkerConnector> connector =
      MakeSharedWorkerConnector(*rfh);
  connector.FlushForTesting();
  ASSERT_TRUE(connector.is_connected());

  // Queue a Connect() call before navigation commit without flushing the pipe.
  MockSharedWorkerClient queued_client;
  MessagePortChannel queued_local_port;
  ConnectToSharedWorker(std::move(queued_connector), kWorkerUrlB, "name",
                        &queued_client, &queued_local_port,
                        /*flush_connector=*/false);

  DisableProactiveBrowsingInstanceSwapFor(rfh);
  NavigationSimulator::NavigateAndCommitFromDocument(kUrlB, rfh);
  ASSERT_EQ(web_contents->GetPrimaryMainFrame(), rfh);
  ASSERT_EQ(rfh->GetGlobalId(), rfh_id);
  ASSERT_EQ(rfh->GetLastCommittedOrigin(), url::Origin::Create(kUrlB));

  connector.FlushForTesting();
  EXPECT_FALSE(connector.is_connected());

  MockSharedWorkerClient client;
  MessagePortChannel local_port;
  ConnectToSharedWorker(std::move(connector), kWorkerUrlB, "name", &client,
                        &local_port);
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return queued_client.IsDisconnected() && client.IsDisconnected();
  }));

  EXPECT_TRUE(factorys_receivers_.empty());
  EXPECT_FALSE(queued_client.CheckReceivedOnCreated());
  EXPECT_FALSE(client.CheckReceivedOnCreated());
}

TEST_F(SharedWorkerServiceImplTest, AllowSharedWorkerDestroysRenderFrameHost) {
  CallbackAllowSharedWorkerBrowserClient browser_client(base::DoNothing());
  ScopedContentBrowserClientSetting browser_client_setting(&browser_client);

  const GURL kPageUrl("https://example.com/");
  const GURL kExistingWorkerUrl("https://example.com/existing.js");
  const GURL kNewWorkerUrl("https://example.com/new.js");

  // 1. Normal path: when the frame remains alive across AllowSharedWorker(),
  // connecting to a shared worker succeeds and starts the worker.
  std::unique_ptr<TestWebContents> web_contents_1 = CreateWebContents(kPageUrl);
  MockSharedWorkerClient client_1;
  MessagePortChannel local_port_1;
  ConnectToSharedWorker(
      MakeSharedWorkerConnector(*web_contents_1->GetPrimaryMainFrame()),
      kExistingWorkerUrl, "name", &client_1, &local_port_1);
  ASSERT_EQ(browser_client.call_count(), 1);

  mojo::PendingReceiver<blink::mojom::SharedWorkerFactory> factory_receiver;
  std::tie(factory_receiver, std::ignore) = WaitForFactoryReceiver();
  MockSharedWorkerFactory factory(std::move(factory_receiver));
  base::RunLoop().RunUntilIdle();

  mojo::Remote<blink::mojom::SharedWorkerHost> worker_host;
  mojo::PendingReceiver<blink::mojom::SharedWorker> worker_receiver;
  ASSERT_TRUE(factory.CheckReceivedCreateSharedWorker(
      kExistingWorkerUrl, "name",
      std::vector<network::mojom::ContentSecurityPolicyPtr>(), &worker_host,
      &worker_receiver));
  MockSharedWorker worker(std::move(worker_receiver));
  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(worker.CheckReceivedConnect(nullptr, nullptr));
  EXPECT_TRUE(client_1.CheckReceivedOnCreated());
  ASSERT_TRUE(factorys_receivers_.empty());

  // 2. Detaching and destroying a subframe inside AllowSharedWorker() fails
  // cleanly without creating a worker.
  {
    std::unique_ptr<TestWebContents> subframe_contents =
        CreateWebContents(kPageUrl);
    TestRenderFrameHost* subframe = static_cast<TestRenderFrameHost*>(
        RenderFrameHostTester::For(subframe_contents->GetPrimaryMainFrame())
            ->AppendChild("subframe"));
    subframe = static_cast<TestRenderFrameHost*>(
        NavigationSimulator::NavigateAndCommitFromDocument(kPageUrl, subframe));
    ASSERT_TRUE(subframe);

    browser_client.set_on_allow_shared_worker(base::BindLambdaForTesting([&]() {
      RenderFrameHostTester::For(subframe)->Detach();
      subframe = nullptr;
    }));
    MockSharedWorkerClient subframe_client;
    MessagePortChannel subframe_port;
    ConnectToSharedWorker(MakeSharedWorkerConnector(*subframe), kNewWorkerUrl,
                          "subframe_worker", &subframe_client, &subframe_port);
    browser_client.set_on_allow_shared_worker(base::DoNothing());
    ASSERT_EQ(browser_client.call_count(), 2);
    ASSERT_EQ(subframe, nullptr);
    EXPECT_TRUE(base::test::RunUntil(
        [&]() { return subframe_client.CheckReceivedOnScriptLoadFailed(); }));
    EXPECT_FALSE(subframe_client.CheckReceivedOnCreated());
    EXPECT_TRUE(factorys_receivers_.empty());
  }

  // 3. Destroying the requesting WebContents during AllowSharedWorker() while
  // connecting to an existing worker fails cleanly without adding the client.
  std::unique_ptr<TestWebContents> web_contents_2 = CreateWebContents(kPageUrl);
  browser_client.set_on_allow_shared_worker(
      base::BindLambdaForTesting([&]() { web_contents_2.reset(); }));
  MockSharedWorkerClient client_2;
  MessagePortChannel local_port_2;
  ConnectToSharedWorker(
      MakeSharedWorkerConnector(*web_contents_2->GetPrimaryMainFrame()),
      kExistingWorkerUrl, "name", &client_2, &local_port_2);
  browser_client.set_on_allow_shared_worker(base::DoNothing());
  ASSERT_EQ(browser_client.call_count(), 3);
  ASSERT_EQ(web_contents_2, nullptr);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return client_2.CheckReceivedOnScriptLoadFailed(); }));
  EXPECT_FALSE(client_2.CheckReceivedOnCreated());
  EXPECT_TRUE(worker.CheckNotReceivedConnect());
  EXPECT_TRUE(factorys_receivers_.empty());

  // 4. Destroying the requesting WebContents during AllowSharedWorker() while
  // creating a new worker fails cleanly without creating a worker.
  std::unique_ptr<TestWebContents> web_contents_3 = CreateWebContents(kPageUrl);
  browser_client.set_on_allow_shared_worker(
      base::BindLambdaForTesting([&]() { web_contents_3.reset(); }));
  MockSharedWorkerClient client_3;
  MessagePortChannel local_port_3;
  ConnectToSharedWorker(
      MakeSharedWorkerConnector(*web_contents_3->GetPrimaryMainFrame()),
      kNewWorkerUrl, "name", &client_3, &local_port_3);
  browser_client.set_on_allow_shared_worker(base::DoNothing());
  ASSERT_EQ(browser_client.call_count(), 4);
  ASSERT_EQ(web_contents_3, nullptr);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return client_3.CheckReceivedOnScriptLoadFailed(); }));
  EXPECT_FALSE(client_3.CheckReceivedOnCreated());
  EXPECT_TRUE(factorys_receivers_.empty());

  client_1.Close();
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(worker.CheckReceivedTerminate());
}

TEST_F(SharedWorkerServiceImplTest, AllowSharedWorkerCrossDocumentNavigation) {
  base::test::ScopedFeatureList feature_list;
  InitAndEnableRenderDocumentFeature(
      &feature_list,
      GetRenderDocumentLevelName(RenderDocumentLevel::kCrashedFrame));

  // Use same-origin cross-document URLs so the same RenderFrameHostImpl is
  // reused even when origin-keyed process isolation is enabled, while its
  // DocumentAssociatedData and WeakDocumentPtr are invalidated at commit.
  const GURL kUrlA("https://a.example.com/page1");
  const GURL kUrlB("https://a.example.com/page2");
  const GURL kWorkerUrlA("https://a.example.com/w.js");

  std::unique_ptr<TestWebContents> web_contents = CreateWebContents(kUrlA);
  web_contents->GetController().GetBackForwardCache().DisableForTesting(
      BackForwardCache::TEST_REQUIRES_NO_CACHING);

  TestRenderFrameHost* rfh = web_contents->GetPrimaryMainFrame();
  const GlobalRenderFrameHostId rfh_id = rfh->GetGlobalId();
  DisableProactiveBrowsingInstanceSwapFor(rfh);

  CallbackAllowSharedWorkerBrowserClient browser_client(
      base::BindLambdaForTesting([&]() {
        NavigationSimulator::NavigateAndCommitFromDocument(kUrlB, rfh);
      }));
  ScopedContentBrowserClientSetting browser_client_setting(&browser_client);

  MockSharedWorkerClient client;
  MessagePortChannel local_port;
  ConnectToSharedWorker(MakeSharedWorkerConnector(*rfh), kWorkerUrlA, "name",
                        &client, &local_port);
  browser_client.set_on_allow_shared_worker(base::DoNothing());

  ASSERT_EQ(browser_client.call_count(), 1);
  ASSERT_EQ(web_contents->GetPrimaryMainFrame(), rfh);
  ASSERT_EQ(rfh->GetGlobalId(), rfh_id);
  ASSERT_EQ(rfh->GetLastCommittedURL(), kUrlB);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return client.CheckReceivedOnScriptLoadFailed(); }));
  EXPECT_FALSE(client.CheckReceivedOnCreated());
  EXPECT_TRUE(factorys_receivers_.empty());
}

TEST_F(SharedWorkerServiceImplTest, AllowSharedWorkerDestroysService) {
  const GURL kPageUrl("https://example.com/");
  const GURL kWorkerUrl("https://example.com/w.js");

  for (bool allow_result : {true, false}) {
    SCOPED_TRACE(allow_result);
    auto local_browser_context = std::make_unique<TestBrowserContext>();
    std::unique_ptr<TestWebContents> web_contents(TestWebContents::Create(
        local_browser_context.get(),
        SiteInstanceImpl::Create(local_browser_context.get())));
    web_contents->NavigateAndCommit(kPageUrl);

    auto* service = static_cast<SharedWorkerServiceImpl*>(
        local_browser_context->GetDefaultStoragePartition()
            ->GetSharedWorkerService());
    base::WeakPtr<SharedWorkerServiceImpl> weak_service =
        GetServiceWeakPtr(service);
    ASSERT_TRUE(weak_service);

    CallbackAllowSharedWorkerBrowserClient browser_client(
        base::BindLambdaForTesting([&]() {
          web_contents.reset();
          local_browser_context.reset();
        }),
        allow_result);
    ScopedContentBrowserClientSetting browser_client_setting(&browser_client);

    MockSharedWorkerClient client;
    MessagePortChannel local_port;
    ConnectToSharedWorker(
        MakeSharedWorkerConnector(*web_contents->GetPrimaryMainFrame()),
        kWorkerUrl, "name", &client, &local_port);
    browser_client.set_on_allow_shared_worker(base::DoNothing());

    ASSERT_EQ(browser_client.call_count(), 1);
    ASSERT_EQ(web_contents, nullptr);
    ASSERT_EQ(local_browser_context, nullptr);
    ASSERT_FALSE(weak_service);
    EXPECT_TRUE(base::test::RunUntil(
        [&]() { return client.CheckReceivedOnScriptLoadFailed(); }));
    EXPECT_FALSE(client.CheckReceivedOnCreated());
    EXPECT_TRUE(factorys_receivers_.empty());
  }
}

TEST_F(SharedWorkerServiceImplTest,
       AllowSharedWorkerStorageKeyOverrideByValue) {
  const GURL kPageUrl("https://example.com/");
  const GURL kWorkerUrl("https://example.com/w.js");

  std::unique_ptr<TestWebContents> web_contents = CreateWebContents(kPageUrl);
  TestRenderFrameHost* render_frame_host = web_contents->GetPrimaryMainFrame();
  MockRenderProcessHost* renderer_host = render_frame_host->GetProcess();
  const int process_id = renderer_host->GetDeprecatedID();
  renderer_host->OverrideBinderForTesting(
      blink::mojom::SharedWorkerFactory::Name_,
      base::BindRepeating(&SharedWorkerServiceImplTest::BindSharedWorkerFactory,
                          base::Unretained(this), process_id));

  auto storage_key_override =
      std::make_unique<std::optional<blink::StorageKey>>(
          blink::StorageKey::CreateFirstParty(
              render_frame_host->GetStorageKey().origin()));

  CallbackAllowSharedWorkerBrowserClient browser_client(
      base::BindLambdaForTesting([&]() { storage_key_override.reset(); }));
  ScopedContentBrowserClientSetting browser_client_setting(&browser_client);

  MockSharedWorkerClient client;
  mojo::PendingRemote<blink::mojom::SharedWorkerClient> client_remote;
  client.Bind(client_remote.InitWithNewPipeAndPassReceiver());
  blink::MessagePortDescriptorPair pipe;
  MessagePortChannel local_port(pipe.TakePort0());
  static_cast<SharedWorkerServiceImpl*>(
      browser_context_->GetDefaultStoragePartition()->GetSharedWorkerService())
      ->ConnectToWorker(
          render_frame_host->GetGlobalId(),
          MakeSharedWorkerInfo(kWorkerUrl, "name"), std::move(client_remote),
          blink::mojom::SharedWorkerCreationContextType::kSecure,
          MessagePortChannel(pipe.TakePort1()),
          /*blob_url_loader_factory=*/nullptr, *storage_key_override);
  browser_client.set_on_allow_shared_worker(base::DoNothing());

  ASSERT_EQ(browser_client.call_count(), 1);
  ASSERT_EQ(storage_key_override, nullptr);

  mojo::PendingReceiver<blink::mojom::SharedWorkerFactory> factory_receiver;
  std::tie(factory_receiver, std::ignore) = WaitForFactoryReceiver();
  MockSharedWorkerFactory factory(std::move(factory_receiver));
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return factory.last_storage_access_api_status().has_value(); }));
  EXPECT_EQ(factory.last_storage_access_api_status(),
            net::StorageAccessApiStatus::kAccessViaAPI);
}

namespace {

class PartialSiteIsolationBrowserClient : public TestContentBrowserClient {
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

class ScopedMaxRendererProcessCount {
 public:
  explicit ScopedMaxRendererProcessCount(size_t count) {
    RenderProcessHost::SetMaxRendererProcessCount(count);
  }
  ~ScopedMaxRendererProcessCount() {
    RenderProcessHost::SetMaxRendererProcessCount(0);
  }
};

scoped_refptr<net::HttpResponseHeaders> MakeCoopCoepResponseHeaders() {
  return net::HttpResponseHeaders::Builder({1, 1}, "200 OK")
      .AddHeader("Cross-Origin-Opener-Policy", "same-origin")
      .AddHeader("Cross-Origin-Embedder-Policy", "require-corp")
      .Build();
}

}  // namespace

TEST_F(SharedWorkerServiceImplTest,
       DataUrlWorkerFromCrossOriginIsolatedCreatorPreservesSiteIsolation) {
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->RemoveSwitch(
      switches::kSitePerProcess);
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{features::kDefaultSiteInstanceGroups,
                            features::kOriginIsolationHeader,
                            features::kSiteIsolationForCrossOriginOpenerPolicy},
      /*disabled_features=*/{features::kOriginKeyedProcessesByDefault,
                             features::kStrictOriginIsolation});
  SiteIsolationPolicy::DisableFlagCachingForTesting();
  PartialSiteIsolationBrowserClient browser_client;
  ScopedBrowserClient scoped_browser_client(&browser_client);
  ScopedMaxRendererProcessCount max_process_count(1);

  ASSERT_FALSE(SiteIsolationPolicy::UseDedicatedProcessesForAllSites());

  auto* policy = ChildProcessSecurityPolicyImpl::GetInstance();

  const GURL kIsolatedUrl("https://isolated.example.com/");
  const url::Origin kIsolatedOrigin = url::Origin::Create(kIsolatedUrl);
  policy->AddFutureIsolatedOrigins(
      {kIsolatedOrigin}, ChildProcessSecurityPolicy::IsolatedOriginSource::TEST,
      browser_context_.get());

  // 1. Create an unisolated page so an unlocked renderer process is available
  // for pooling when the process limit is reached.
  const GURL kUnisolatedUrl("https://other.example.com/");
  std::unique_ptr<TestWebContents> unisolated_contents =
      CreateWebContents(kUnisolatedUrl);
  RenderProcessHost* unlocked_rph =
      unisolated_contents->GetPrimaryMainFrame()->GetProcess();
  ASSERT_FALSE(unlocked_rph->GetProcessLock().IsLockedToSite());
  ASSERT_TRUE(RenderProcessHostImpl::IsProcessLimitReached());
  ASSERT_FALSE(
      policy->CanCommitNewOrigin(unlocked_rph->GetID(), kIsolatedOrigin));

  // 2. Commit a cross-origin-isolated document on `kIsolatedUrl`.
  std::unique_ptr<TestWebContents> isolated_contents(TestWebContents::Create(
      browser_context_.get(),
      SiteInstanceImpl::Create(browser_context_.get())));
  {
    auto simulator = NavigationSimulator::CreateBrowserInitiated(
        kIsolatedUrl, isolated_contents.get());
    simulator->Start();
    simulator->SetResponseHeaders(MakeCoopCoepResponseHeaders());
    simulator->Commit();
  }
  TestRenderFrameHost* isolated_rfh = isolated_contents->GetPrimaryMainFrame();
  ASSERT_TRUE(isolated_rfh->GetSiteInstance()->IsCrossOriginIsolated());
  ASSERT_TRUE(isolated_rfh->GetProcess()->GetProcessLock().IsLockedToSite());
  ASSERT_NE(isolated_rfh->GetProcess(), unlocked_rph);

  const GURL kDataWorkerUrl("data:text/javascript,onconnect=function(){};");
  MockSharedWorkerClient data_client;
  MessagePortChannel data_local_port;
  ConnectToSharedWorker(MakeSharedWorkerConnector(*isolated_rfh),
                        kDataWorkerUrl, "isolated-data-worker", &data_client,
                        &data_local_port);

  mojo::PendingReceiver<blink::mojom::SharedWorkerFactory> factory_receiver;
  int worker_process_id = ChildProcessHost::kInvalidUniqueID;
  std::tie(factory_receiver, worker_process_id) = WaitForFactoryReceiver();
  MockSharedWorkerFactory factory(std::move(factory_receiver));
  base::RunLoop().RunUntilIdle();

  SharedWorkerHost* data_host = FindSharedWorkerHost(
      kDataWorkerUrl, "isolated-data-worker", isolated_rfh->GetStorageKey());
  ASSERT_TRUE(data_host);
  RenderProcessHost* data_worker_rph = data_host->GetProcessHost();
  EXPECT_EQ(data_worker_rph->GetDeprecatedID(), worker_process_id);
  EXPECT_NE(data_worker_rph, unlocked_rph);
  EXPECT_NE(data_worker_rph, isolated_rfh->GetProcess());
  EXPECT_FALSE(data_host->site_instance()->IsCrossOriginIsolated());
  EXPECT_TRUE(data_worker_rph->GetProcessLock().IsLockedToSite());
  EXPECT_TRUE(
      policy->CanCommitNewOrigin(data_worker_rph->GetID(), kIsolatedOrigin));
  network::mojom::URLLoaderFactoryParamsPtr data_params =
      data_host->CreateNetworkFactoryParamsForSubresources();
  EXPECT_EQ(data_params->request_initiator_origin_lock, kIsolatedOrigin);

  // 3. Verify COOP-requested site isolation (before user activation, so scoped
  // to the creator's BrowsingInstance) also propagates to the worker's
  // BrowsingInstance for data: SharedWorkers.
  const GURL kCoopUrl("https://coop.example.org/");
  const url::Origin kCoopOrigin = url::Origin::Create(kCoopUrl);
  std::unique_ptr<TestWebContents> coop_contents(TestWebContents::Create(
      browser_context_.get(),
      SiteInstanceImpl::Create(browser_context_.get())));
  {
    auto simulator = NavigationSimulator::CreateBrowserInitiated(
        kCoopUrl, coop_contents.get());
    simulator->Start();
    simulator->SetResponseHeaders(MakeCoopCoepResponseHeaders());
    simulator->Commit();
  }
  TestRenderFrameHost* coop_rfh = coop_contents->GetPrimaryMainFrame();
  ASSERT_TRUE(coop_rfh->GetSiteInstance()->IsCrossOriginIsolated());
  ASSERT_TRUE(coop_rfh->GetSiteInstance()
                  ->GetSiteInfo()
                  .does_site_request_dedicated_process_for_coop());
  ASSERT_NE(coop_rfh->GetProcess(), unlocked_rph);

  MockSharedWorkerClient coop_client;
  MessagePortChannel coop_local_port;
  ConnectToSharedWorker(MakeSharedWorkerConnector(*coop_rfh), kDataWorkerUrl,
                        "coop-data-worker", &coop_client, &coop_local_port);

  mojo::PendingReceiver<blink::mojom::SharedWorkerFactory>
      coop_factory_receiver;
  std::tie(coop_factory_receiver, std::ignore) = WaitForFactoryReceiver();
  MockSharedWorkerFactory coop_factory(std::move(coop_factory_receiver));
  base::RunLoop().RunUntilIdle();

  SharedWorkerHost* coop_host = FindSharedWorkerHost(
      kDataWorkerUrl, "coop-data-worker", coop_rfh->GetStorageKey());
  ASSERT_TRUE(coop_host);
  RenderProcessHost* coop_worker_rph = coop_host->GetProcessHost();
  EXPECT_NE(coop_worker_rph, unlocked_rph);
  EXPECT_NE(coop_worker_rph, coop_rfh->GetProcess());
  EXPECT_FALSE(coop_host->site_instance()->IsCrossOriginIsolated());
  EXPECT_TRUE(coop_worker_rph->GetProcessLock().IsLockedToSite());
  EXPECT_TRUE(
      policy->CanCommitNewOrigin(coop_worker_rph->GetID(), kCoopOrigin));
  network::mojom::URLLoaderFactoryParamsPtr coop_params =
      coop_host->CreateNetworkFactoryParamsForSubresources();
  EXPECT_EQ(coop_params->request_initiator_origin_lock, kCoopOrigin);

  // 4. Verify Document-Isolation-Policy (even without Origin-Agent-Cluster or
  // COOP) preserves origin-keyed process isolation on the worker's
  // BrowsingInstance rather than pooling into `unlocked_rph`.
  ASSERT_TRUE(
      SiteIsolationPolicy::IsProcessIsolationForOriginAgentClusterEnabled());
  const GURL kDipUrl("https://payroll.example.net/");
  const url::Origin kDipOrigin = url::Origin::Create(kDipUrl);
  std::unique_ptr<TestWebContents> dip_contents(TestWebContents::Create(
      browser_context_.get(),
      SiteInstanceImpl::Create(browser_context_.get())));
  {
    auto simulator = NavigationSimulator::CreateBrowserInitiated(
        kDipUrl, dip_contents.get());
    simulator->Start();
    simulator->SetResponseHeaders(
        net::HttpResponseHeaders::Builder({1, 1}, "200 OK")
            .AddHeader("Document-Isolation-Policy", "isolate-and-require-corp")
            .Build());
    simulator->Commit();
  }
  TestRenderFrameHost* dip_rfh = dip_contents->GetPrimaryMainFrame();
  ASSERT_TRUE(dip_rfh->GetSiteInstance()->IsCrossOriginIsolated());
  ASSERT_TRUE(dip_rfh->GetProcess()->GetProcessLock().IsLockedToSite());
  ASSERT_NE(dip_rfh->GetProcess(), unlocked_rph);

  MockSharedWorkerClient dip_client;
  MessagePortChannel dip_local_port;
  ConnectToSharedWorker(MakeSharedWorkerConnector(*dip_rfh), kDataWorkerUrl,
                        "dip-data-worker", &dip_client, &dip_local_port);

  mojo::PendingReceiver<blink::mojom::SharedWorkerFactory> dip_factory_receiver;
  std::tie(dip_factory_receiver, std::ignore) = WaitForFactoryReceiver();
  MockSharedWorkerFactory dip_factory(std::move(dip_factory_receiver));
  base::RunLoop().RunUntilIdle();

  SharedWorkerHost* dip_host = FindSharedWorkerHost(
      kDataWorkerUrl, "dip-data-worker", dip_rfh->GetStorageKey());
  ASSERT_TRUE(dip_host);
  RenderProcessHost* dip_worker_rph = dip_host->GetProcessHost();
  EXPECT_NE(dip_worker_rph, unlocked_rph);
  EXPECT_NE(dip_worker_rph, dip_rfh->GetProcess());
  EXPECT_FALSE(dip_host->site_instance()->IsCrossOriginIsolated());
  EXPECT_TRUE(dip_worker_rph->GetProcessLock().IsLockedToSite());
  EXPECT_TRUE(
      dip_worker_rph->GetProcessLock().agent_cluster_key().IsOriginKeyed());
  EXPECT_TRUE(policy->CanCommitNewOrigin(dip_worker_rph->GetID(), kDipOrigin));
  network::mojom::URLLoaderFactoryParamsPtr dip_params =
      dip_host->CreateNetworkFactoryParamsForSubresources();
  EXPECT_EQ(dip_params->request_initiator_origin_lock, kDipOrigin);

  // 5. Verify an unsandboxed opaque-origin data: subframe inside a COI+OAC
  // page preserves its precursor origin's isolation rather than pooling into
  // `unlocked_rph`.
  TestRenderFrameHost* child_rfh = isolated_rfh->AppendChild("data_child");
  {
    auto sub_nav = NavigationSimulator::CreateRendererInitiated(
        GURL("data:text/html,subframe"), child_rfh);
    sub_nav->Commit();
    child_rfh =
        static_cast<TestRenderFrameHost*>(sub_nav->GetFinalRenderFrameHost());
  }
  ASSERT_TRUE(child_rfh->GetSiteInstance()->IsCrossOriginIsolated());
  ASSERT_TRUE(child_rfh->GetStorageKey().origin().opaque());

  blink::mojom::SharedWorkerInfoPtr sub_info =
      MakeSharedWorkerInfo(kDataWorkerUrl, "opaque-precursor-worker");
  sub_info->same_site_cookies =
      blink::mojom::SharedWorkerSameSiteCookies::kNone;
  blink::MessagePortDescriptorPair sub_pipe;
  MockSharedWorkerClient sub_client;
  mojo::PendingRemote<blink::mojom::SharedWorkerClient> sub_client_proxy;
  sub_client.Bind(sub_client_proxy.InitWithNewPipeAndPassReceiver());
  mojo::Remote<blink::mojom::SharedWorkerConnector> sub_connector =
      MakeSharedWorkerConnector(*child_rfh);
  sub_connector->Connect(std::move(sub_info), std::move(sub_client_proxy),
                         blink::mojom::SharedWorkerCreationContextType::kSecure,
                         sub_pipe.TakePort1(), mojo::NullRemote());
  sub_connector.FlushForTesting();

  SharedWorkerHost* sub_host = FindSharedWorkerHost(
      kDataWorkerUrl, "opaque-precursor-worker", child_rfh->GetStorageKey(),
      blink::mojom::SharedWorkerSameSiteCookies::kNone);
  ASSERT_TRUE(sub_host);
  EXPECT_NE(sub_host->GetProcessHost(), unlocked_rph);
  EXPECT_TRUE(sub_host->GetProcessHost()->GetProcessLock().IsLockedToSite());
  EXPECT_TRUE(policy->CanCommitNewOrigin(sub_host->GetProcessHost()->GetID(),
                                         kIsolatedOrigin));
}

TEST_F(SharedWorkerServiceImplTest,
       IsolatedWebAppCreatorIsolatesDataUrlWorkerWithoutApplicationIsolation) {
  url::ScopedSchemeRegistryForTests scoped_registry;
  url::AddStandardScheme("isolated-app", url::SCHEME_WITH_HOST);
  url::AddSecureScheme("isolated-app");

  class IwaBrowserClient : public TestContentBrowserClient {
   public:
    bool ShouldUrlUseApplicationIsolationLevel(BrowserContext* context,
                                               const GURL& url) override {
      return url::Origin::Create(url).scheme() == "isolated-app";
    }
    bool DoesSiteRequireDedicatedProcess(BrowserContext* context,
                                         const GURL& site_url) override {
      return site_url.SchemeIs("isolated-app");
    }
  };
  IwaBrowserClient iwa_client;
  ScopedBrowserClient scoped_client(&iwa_client);

  const GURL kIwaUrl("isolated-app://appbundleid/index.html");
  const GURL kDataWorkerUrl("data:text/javascript,");
  std::unique_ptr<TestWebContents> web_contents(TestWebContents::Create(
      browser_context_.get(),
      SiteInstanceImpl::Create(browser_context_.get())));
  {
    auto navigation = NavigationSimulator::CreateBrowserInitiated(
        kIwaUrl, web_contents.get());
    navigation->SetResponseHeaders(MakeCoopCoepResponseHeaders());
    navigation->Commit();
  }

  TestRenderFrameHost* iwa_rfh = web_contents->GetPrimaryMainFrame();
  ASSERT_TRUE(iwa_rfh->GetSiteInstance()->IsCrossOriginIsolated());
  ASSERT_EQ(
      WebExposedIsolationLevel::kIsolatedApplication,
      iwa_rfh->GetSiteInstance()->GetSiteInfo().web_exposed_isolation_level());

  MockSharedWorkerClient client;
  MessagePortChannel local_port;
  ConnectToSharedWorker(MakeSharedWorkerConnector(*iwa_rfh), kDataWorkerUrl,
                        "iwa-data-worker", &client, &local_port);

  auto* service = static_cast<SharedWorkerServiceImpl*>(
      browser_context_->GetDefaultStoragePartition()->GetSharedWorkerService());
  SharedWorkerHost* host = FindSharedWorkerHost(
      kDataWorkerUrl, "iwa-data-worker", iwa_rfh->GetStorageKey());
  ASSERT_TRUE(host);
  const SiteInfo& worker_site_info = host->site_instance()->GetSiteInfo();
  EXPECT_TRUE(worker_site_info.site_url().SchemeIs("isolated-app"));
  EXPECT_FALSE(host->site_instance()->IsCrossOriginIsolated());
  EXPECT_EQ(WebExposedIsolationLevel::kNotIsolated,
            worker_site_info.web_exposed_isolation_level());
  EXPECT_TRUE(worker_site_info.RequiresDedicatedProcess(
      host->site_instance()->GetIsolationContext()));

  service->DestroyHost(host);
  web_contents.reset();
  base::RunLoop().RunUntilIdle();
}

TEST_F(
    SharedWorkerServiceImplTest,
    CrossOriginIsolatedExtensionCrossOriginWorkerPreservesExtensionIsolation) {
  url::ScopedSchemeRegistryForTests scoped_registry;
  url::AddStandardScheme("chrome-extension", url::SCHEME_WITH_HOST);
  url::AddSecureScheme("chrome-extension");

  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kEnforceSharedWorkerSameOriginCheck);

  class CrossOriginExtensionBrowserClient : public TestContentBrowserClient {
   public:
    bool DoesSchemeAllowCrossOriginSharedWorker(
        const std::string& scheme) override {
      return scheme == "chrome-extension";
    }
    bool DoesSiteRequireDedicatedProcess(
        BrowserContext* browser_context,
        const GURL& effective_site_url) override {
      return effective_site_url.SchemeIs("chrome-extension") ||
             effective_site_url.SchemeIsHTTPOrHTTPS();
    }
  };
  CrossOriginExtensionBrowserClient custom_client;
  ScopedBrowserClient scoped_client(&custom_client);

  const GURL kExtensionUrl("chrome-extension://abc/");
  const GURL kWorkerUrl("https://example.com/worker.js");
  const url::Origin kExtensionOrigin = url::Origin::Create(kExtensionUrl);

  UrlInfo coi_ext_url_info(
      UrlInfoInit(kExtensionUrl)
          .WithWebExposedIsolationInfo(
              WebExposedIsolationInfo::CreateIsolated(kExtensionOrigin)));
  scoped_refptr<SiteInstanceImpl> coi_ext_site_instance =
      SiteInstanceImpl::CreateForUrlInfo(browser_context_.get(),
                                         coi_ext_url_info,
                                         /*is_guest=*/false,
                                         /*is_fenced=*/false,
                                         /*is_fixed_storage_partition=*/false);
  std::unique_ptr<TestWebContents> web_contents(
      TestWebContents::Create(browser_context_.get(), coi_ext_site_instance));
  {
    auto navigation = NavigationSimulator::CreateBrowserInitiated(
        kExtensionUrl, web_contents.get());
    navigation->SetResponseHeaders(MakeCoopCoepResponseHeaders());
    navigation->Commit();
  }

  TestRenderFrameHost* rfh = web_contents->GetPrimaryMainFrame();
  ASSERT_TRUE(rfh->GetSiteInstance()->IsCrossOriginIsolated());
  const int initial_bad_msg_count = rfh->GetProcess()->bad_msg_count();

  MockSharedWorkerClient client;
  MessagePortChannel local_port;
  ConnectToSharedWorker(MakeSharedWorkerConnector(*rfh), kWorkerUrl,
                        "ext-cross-origin-worker", &client, &local_port);

  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return client.CheckReceivedOnScriptLoadFailed(); }));
  EXPECT_EQ(initial_bad_msg_count, rfh->GetProcess()->bad_msg_count());
  EXPECT_FALSE(FindSharedWorkerHost(kWorkerUrl, "ext-cross-origin-worker",
                                    rfh->GetStorageKey()));
  const url::Origin kCrossOriginWorkerOrigin = url::Origin::Create(kWorkerUrl);
  for (const auto& process : *render_process_host_factory_->GetProcesses()) {
    EXPECT_FALSE(
        ChildProcessSecurityPolicyImpl::GetInstance()->CanAccessDataForOrigin(
            process->GetID().value(), kCrossOriginWorkerOrigin));
    EXPECT_FALSE(ChildProcessSecurityPolicyImpl::GetInstance()->HostsOrigin(
        process->GetID().value(), kCrossOriginWorkerOrigin));
  }
}

TEST_F(SharedWorkerServiceImplTest,
       DataUrlWorkerPreservesBrowsingInstanceScopedOac) {
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->RemoveSwitch(
      switches::kSitePerProcess);

  ScopedMaxRendererProcessCount max_process_count(1);
  auto* policy = ChildProcessSecurityPolicyImpl::GetInstance();
  const GURL kDataWorkerUrl("data:text/javascript,onconnect=function(){};");

  std::unique_ptr<TestWebContents> unlocked_contents;
  RenderProcessHost* unlocked_rph = nullptr;
  std::unique_ptr<TestWebContents> default_oac_contents;
  TestRenderFrameHost* default_oac_rfh = nullptr;
  const GURL kDefaultOacUrl("https://default-oac.example.net/");
  const url::Origin kDefaultOacOrigin = url::Origin::Create(kDefaultOacUrl);

  {
    base::test::ScopedFeatureList default_oac_features;
    default_oac_features.InitWithFeatures(
        /*enabled_features=*/{features::kDefaultSiteInstanceGroups,
                              features::kOriginIsolationHeader,
                              features::kOriginKeyedProcessesByDefault},
        /*disabled_features=*/{features::kStrictOriginIsolation});
    base::test::ScopedCommandLine strict_cmd;
    strict_cmd.GetProcessCommandLine()->AppendSwitch(switches::kSitePerProcess);
    TestContentBrowserClient strict_client;
    ScopedBrowserClient scoped_strict_client(&strict_client);
    SiteIsolationPolicy::DisableFlagCachingForTesting();

    default_oac_contents =
        std::unique_ptr<TestWebContents>(TestWebContents::Create(
            browser_context_.get(),
            SiteInstanceImpl::Create(browser_context_.get())));
    auto simulator = NavigationSimulator::CreateBrowserInitiated(
        kDefaultOacUrl, default_oac_contents.get());
    simulator->Start();
    simulator->SetResponseHeaders(MakeCoopCoepResponseHeaders());
    simulator->Commit();
    default_oac_rfh = default_oac_contents->GetPrimaryMainFrame();
    ASSERT_TRUE(default_oac_rfh->GetSiteInstance()->IsCrossOriginIsolated());
    ASSERT_TRUE(default_oac_rfh->GetSiteInstance()
                    ->GetIsolationContext()
                    .default_isolation_state()
                    .requires_origin_keyed_process());
  }

  PartialSiteIsolationBrowserClient browser_client;
  ScopedBrowserClient scoped_browser_client(&browser_client);
  base::test::ScopedFeatureList site_keyed_features;
  site_keyed_features.InitWithFeatures(
      /*enabled_features=*/{features::kDefaultSiteInstanceGroups,
                            features::kOriginIsolationHeader},
      /*disabled_features=*/{features::kOriginKeyedProcessesByDefault,
                             features::kStrictOriginIsolation});
  SiteIsolationPolicy::DisableFlagCachingForTesting();
  ASSERT_FALSE(SiteIsolationPolicy::UseDedicatedProcessesForAllSites());

  unlocked_contents = CreateWebContents(GURL("https://other.example.com/"));
  unlocked_rph = unlocked_contents->GetPrimaryMainFrame()->GetProcess();
  ASSERT_FALSE(unlocked_rph->GetProcessLock().IsLockedToSite());
  ASSERT_TRUE(RenderProcessHostImpl::IsProcessLimitReached());

  MockSharedWorkerClient default_oac_client;
  MessagePortChannel default_oac_port;
  ConnectToSharedWorker(MakeSharedWorkerConnector(*default_oac_rfh),
                        kDataWorkerUrl, "default-oac-worker",
                        &default_oac_client, &default_oac_port);
  mojo::PendingReceiver<blink::mojom::SharedWorkerFactory> default_factory_rx;
  std::tie(default_factory_rx, std::ignore) = WaitForFactoryReceiver();
  MockSharedWorkerFactory default_factory(std::move(default_factory_rx));
  base::RunLoop().RunUntilIdle();

  SharedWorkerHost* default_oac_host = FindSharedWorkerHost(
      kDataWorkerUrl, "default-oac-worker", default_oac_rfh->GetStorageKey());
  ASSERT_TRUE(default_oac_host);
  RenderProcessHost* default_worker_rph = default_oac_host->GetProcessHost();
  EXPECT_NE(default_worker_rph, unlocked_rph);
  EXPECT_TRUE(default_worker_rph->GetProcessLock().IsLockedToSite());
  EXPECT_TRUE(
      default_worker_rph->GetProcessLock().agent_cluster_key().IsOriginKeyed());
  EXPECT_TRUE(policy->CanCommitNewOrigin(default_worker_rph->GetID(),
                                         kDefaultOacOrigin));

  // 2. BrowsingInstance-scoped OAC opt-in: navigate a parent frame on
  // `parent.example.net` (COOP+COEP), then a child frame on `kOptInOrigin`
  // with `Origin-Agent-Cluster: ?1` (its first navigation in the
  // BrowsingInstance), and verify a data: SharedWorker created by it inherits
  // origin-keyed process isolation.
  const GURL kParentUrl("https://parent.example.net/");
  const GURL kOptInUrl("https://optin.example.net/");
  const url::Origin kOptInOrigin = url::Origin::Create(kOptInUrl);
  std::unique_ptr<TestWebContents> opt_in_contents(TestWebContents::Create(
      browser_context_.get(),
      SiteInstanceImpl::Create(browser_context_.get())));
  {
    auto simulator = NavigationSimulator::CreateBrowserInitiated(
        kParentUrl, opt_in_contents.get());
    simulator->Start();
    simulator->SetResponseHeaders(MakeCoopCoepResponseHeaders());
    simulator->Commit();
  }
  TestRenderFrameHost* parent_rfh = opt_in_contents->GetPrimaryMainFrame();
  ASSERT_TRUE(parent_rfh->GetSiteInstance()->IsCrossOriginIsolated());

  TestRenderFrameHost* opt_in_rfh = parent_rfh->AppendChild("oac_child");
  {
    auto sub_nav =
        NavigationSimulator::CreateRendererInitiated(kOptInUrl, opt_in_rfh);
    sub_nav->Start();
    sub_nav->SetResponseHeaders(
        net::HttpResponseHeaders::Builder({1, 1}, "200 OK")
            .AddHeader("Cross-Origin-Embedder-Policy", "require-corp")
            .AddHeader("Cross-Origin-Resource-Policy", "cross-origin")
            .AddHeader("Origin-Agent-Cluster", "?1")
            .Build());
    sub_nav->Commit();
    opt_in_rfh =
        static_cast<TestRenderFrameHost*>(sub_nav->GetFinalRenderFrameHost());
  }
  ASSERT_TRUE(opt_in_rfh->GetSiteInstance()->IsCrossOriginIsolated());

  MockSharedWorkerClient opt_in_client;
  MessagePortChannel opt_in_port;
  ConnectToSharedWorker(MakeSharedWorkerConnector(*opt_in_rfh), kDataWorkerUrl,
                        "optin-oac-worker", &opt_in_client, &opt_in_port);
  mojo::PendingReceiver<blink::mojom::SharedWorkerFactory> opt_in_factory_rx;
  std::tie(opt_in_factory_rx, std::ignore) = WaitForFactoryReceiver();
  MockSharedWorkerFactory opt_in_factory(std::move(opt_in_factory_rx));
  base::RunLoop().RunUntilIdle();

  SharedWorkerHost* opt_in_host = FindSharedWorkerHost(
      kDataWorkerUrl, "optin-oac-worker", opt_in_rfh->GetStorageKey());
  ASSERT_TRUE(opt_in_host);
  RenderProcessHost* opt_in_worker_rph = opt_in_host->GetProcessHost();
  EXPECT_NE(opt_in_worker_rph, unlocked_rph);
  EXPECT_TRUE(opt_in_worker_rph->GetProcessLock().IsLockedToSite());
  EXPECT_TRUE(
      opt_in_worker_rph->GetProcessLock().agent_cluster_key().IsOriginKeyed());
  EXPECT_TRUE(
      policy->CanCommitNewOrigin(opt_in_worker_rph->GetID(), kOptInOrigin));
}

TEST_F(SharedWorkerServiceImplTest,
       SandboxedCrossOriginIsolatedCreatorCannotPoolDataWorker) {
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->RemoveSwitch(
      switches::kSitePerProcess);
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{features::kDefaultSiteInstanceGroups,
                            features::kSiteIsolationForCrossOriginOpenerPolicy},
      /*disabled_features=*/{features::kOriginKeyedProcessesByDefault,
                             features::kStrictOriginIsolation});
  SiteIsolationPolicy::DisableFlagCachingForTesting();
  PartialSiteIsolationBrowserClient browser_client;
  ScopedBrowserClient scoped_browser_client(&browser_client);
  ScopedMaxRendererProcessCount max_process_count(1);

  std::unique_ptr<TestWebContents> unlocked_contents =
      CreateWebContents(GURL("https://other.example.com/"));
  ASSERT_FALSE(unlocked_contents->GetPrimaryMainFrame()
                   ->GetProcess()
                   ->GetProcessLock()
                   .IsLockedToSite());
  ASSERT_TRUE(RenderProcessHostImpl::IsProcessLimitReached());

  const GURL kParentUrl("https://sandboxed.example.com/");
  const GURL kSandboxedUrl("https://sandboxed.example.com/frame.html");
  std::unique_ptr<TestWebContents> parent_contents(TestWebContents::Create(
      browser_context_.get(),
      SiteInstanceImpl::Create(browser_context_.get())));
  {
    auto simulator = NavigationSimulator::CreateBrowserInitiated(
        kParentUrl, parent_contents.get());
    simulator->Start();
    simulator->SetResponseHeaders(MakeCoopCoepResponseHeaders());
    simulator->Commit();
  }
  TestRenderFrameHost* parent_rfh = parent_contents->GetPrimaryMainFrame();
  ASSERT_TRUE(parent_rfh->GetSiteInstance()->IsCrossOriginIsolated());

  TestRenderFrameHost* sandboxed_rfh = parent_rfh->AppendChild("sandbox_child");
  {
    auto sub_nav = NavigationSimulator::CreateRendererInitiated(kSandboxedUrl,
                                                                sandboxed_rfh);
    sub_nav->Start();
    sub_nav->SetResponseHeaders(
        net::HttpResponseHeaders::Builder({1, 1}, "200 OK")
            .AddHeader("Content-Security-Policy", "sandbox allow-scripts")
            .AddHeader("Cross-Origin-Embedder-Policy", "require-corp")
            .Build());
    sub_nav->Commit();
    sandboxed_rfh =
        static_cast<TestRenderFrameHost*>(sub_nav->GetFinalRenderFrameHost());
  }
  ASSERT_TRUE(sandboxed_rfh->GetSiteInstance()->IsCrossOriginIsolated());
  ASSERT_TRUE(sandboxed_rfh->GetSiteInstance()->GetSiteInfo().IsSandboxed());

  const GURL kDataWorkerUrl("data:text/javascript,onconnect=function(){};");
  blink::mojom::SharedWorkerInfoPtr info =
      MakeSharedWorkerInfo(kDataWorkerUrl, "sandboxed-data-worker");
  info->same_site_cookies = blink::mojom::SharedWorkerSameSiteCookies::kNone;
  blink::MessagePortDescriptorPair pipe;
  MockSharedWorkerClient client;
  mojo::PendingRemote<blink::mojom::SharedWorkerClient> client_proxy;
  client.Bind(client_proxy.InitWithNewPipeAndPassReceiver());
  mojo::Remote<blink::mojom::SharedWorkerConnector> connector =
      MakeSharedWorkerConnector(*sandboxed_rfh);
  connector->Connect(std::move(info), std::move(client_proxy),
                     blink::mojom::SharedWorkerCreationContextType::kSecure,
                     pipe.TakePort1(), mojo::NullRemote());

  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return client.CheckReceivedOnScriptLoadFailed(); }));
  EXPECT_FALSE(FindSharedWorkerHost(
      kDataWorkerUrl, "sandboxed-data-worker", sandboxed_rfh->GetStorageKey(),
      blink::mojom::SharedWorkerSameSiteCookies::kNone));
}

namespace {

constexpr char kTestDataDocumentUrl[] = "data:text/html,subframe";
constexpr char kTestDataWorkerUrl[] =
    "data:text/javascript,onconnect=function(){};";

class ScopedStrictSiteIsolation {
 public:
  ScopedStrictSiteIsolation() {
    cmd_.GetProcessCommandLine()->RemoveSwitch(switches::kDisableSiteIsolation);
#if BUILDFLAG(IS_ANDROID)
    cmd_.GetProcessCommandLine()->RemoveSwitch(
        switches::kDisableSiteIsolationForPolicy);
#endif
    cmd_.GetProcessCommandLine()->AppendSwitch(switches::kSitePerProcess);
    features_.InitAndEnableFeature(blink::features::kIsolateSandboxedIframes);
    SiteIsolationPolicy::DisableFlagCachingForTesting();
  }

 private:
  base::test::ScopedCommandLine cmd_;
  base::test::ScopedFeatureList features_;
};

std::unique_ptr<TestWebContents> CreateCrossOriginIsolatedWebContents(
    TestBrowserContext* browser_context,
    const GURL& url) {
  std::unique_ptr<TestWebContents> contents(TestWebContents::Create(
      browser_context, SiteInstanceImpl::Create(browser_context)));
  auto simulator =
      NavigationSimulator::CreateBrowserInitiated(url, contents.get());
  simulator->Start();
  simulator->SetResponseHeaders(MakeCoopCoepResponseHeaders());
  simulator->Commit();
  return contents;
}

std::pair<std::unique_ptr<TestWebContents>, TestRenderFrameHost*>
CreateCrossOriginIsolatedBlobNullSubframe(TestBrowserContext* browser_context,
                                          const GURL& host_url,
                                          const GURL& sandboxed_frame_url) {
  std::unique_ptr<TestWebContents> host_contents =
      CreateCrossOriginIsolatedWebContents(browser_context, host_url);
  EXPECT_TRUE(host_contents->GetPrimaryMainFrame()
                  ->GetSiteInstance()
                  ->IsCrossOriginIsolated());

  TestRenderFrameHost* blob_rfh =
      host_contents->GetPrimaryMainFrame()->AppendChild("blob_child");
  {
    blink::FramePolicy sandbox_policy;
    sandbox_policy.sandbox_flags = network::mojom::WebSandboxFlags::kAll &
                                   ~network::mojom::WebSandboxFlags::kScripts;
    blob_rfh->frame_tree_node()->SetPendingFramePolicy(sandbox_policy);

    auto sandbox_nav = NavigationSimulator::CreateRendererInitiated(
        sandboxed_frame_url, blob_rfh);
    sandbox_nav->Start();
    sandbox_nav->SetResponseHeaders(
        net::HttpResponseHeaders::Builder({1, 1}, "200 OK")
            .AddHeader("Cross-Origin-Embedder-Policy", "require-corp")
            .AddHeader("Cross-Origin-Resource-Policy", "cross-origin")
            .Build());
    sandbox_nav->Commit();
    blob_rfh = static_cast<TestRenderFrameHost*>(
        sandbox_nav->GetFinalRenderFrameHost());
  }
  EXPECT_TRUE(blob_rfh->GetSiteInstance()->GetSiteInfo().IsSandboxed());
  EXPECT_TRUE(blob_rfh->GetStorageKey().origin().opaque());
  EXPECT_EQ(
      blob_rfh->GetStorageKey().origin().GetTupleOrPrecursorTupleIfOpaque(),
      url::Origin::Create(sandboxed_frame_url)
          .GetTupleOrPrecursorTupleIfOpaque());

  blob_rfh->frame_tree_node()->SetPendingFramePolicy(blink::FramePolicy());
  {
    auto blob_nav = NavigationSimulator::CreateRendererInitiated(
        GURL("blob:null/12345678-1234-1234-1234-123456789abc"), blob_rfh);
    blob_nav->Commit();
    blob_rfh =
        static_cast<TestRenderFrameHost*>(blob_nav->GetFinalRenderFrameHost());
  }
  return {std::move(host_contents), blob_rfh};
}

}  // namespace

TEST_F(SharedWorkerServiceImplTest,
       CrossOriginIsolatedDataCreatorCannotAllocatePrecursorWorker) {
  ScopedStrictSiteIsolation strict_site_isolation;
  auto* policy = ChildProcessSecurityPolicyImpl::GetInstance();
  const GURL kHostUrl("https://host.example.net/");
  const GURL kDataDocumentUrl(kTestDataDocumentUrl);
  const GURL kDataWorkerUrl(kTestDataWorkerUrl);

  // History traversal to a `data:` subframe carrying a cross-site precursor
  // must be rejected via SharedWorkerConnector::Connect without allocating a
  // non-isolated process for the precursor.
  std::unique_ptr<TestWebContents> host_contents =
      CreateCrossOriginIsolatedWebContents(browser_context_.get(), kHostUrl);
  TestRenderFrameHost* host_rfh = host_contents->GetPrimaryMainFrame();
  ASSERT_TRUE(host_rfh->GetSiteInstance()->IsCrossOriginIsolated());

  const GURL kHistoryPrecursorUrl("https://history-target.example.org/");
  const url::Origin kHistoryPrecursorOrigin =
      url::Origin::Create(kHistoryPrecursorUrl);
  auto commit_coep_corp_subframe = [&](TestRenderFrameHost* rfh,
                                       const GURL& url,
                                       ui::PageTransition transition,
                                       bool has_user_gesture) {
    auto nav = NavigationSimulator::CreateRendererInitiated(url, rfh);
    nav->SetTransition(transition);
    if (has_user_gesture) {
      nav->SetHasUserGesture(true);
    }
    nav->Start();
    nav->SetResponseHeaders(
        net::HttpResponseHeaders::Builder({1, 1}, "200 OK")
            .AddHeader("Cross-Origin-Embedder-Policy", "require-corp")
            .AddHeader("Cross-Origin-Resource-Policy", "cross-origin")
            .Build());
    nav->Commit();
    return static_cast<TestRenderFrameHost*>(nav->GetFinalRenderFrameHost());
  };

  TestRenderFrameHost* history_data_rfh =
      host_rfh->AppendChild("history_data_child");
  history_data_rfh = commit_coep_corp_subframe(
      history_data_rfh, GURL("https://host.example.net/blank1"),
      ui::PAGE_TRANSITION_AUTO_SUBFRAME, /*has_user_gesture=*/false);
  history_data_rfh = commit_coep_corp_subframe(
      history_data_rfh, kHistoryPrecursorUrl,
      ui::PAGE_TRANSITION_MANUAL_SUBFRAME, /*has_user_gesture=*/true);
  {
    auto data_nav = NavigationSimulator::CreateRendererInitiated(
        kDataDocumentUrl, history_data_rfh);
    data_nav->SetTransition(ui::PAGE_TRANSITION_MANUAL_SUBFRAME);
    data_nav->SetHasUserGesture(true);
    data_nav->Commit();
    history_data_rfh =
        static_cast<TestRenderFrameHost*>(data_nav->GetFinalRenderFrameHost());
  }
  history_data_rfh = commit_coep_corp_subframe(
      history_data_rfh, GURL("https://host.example.net/blank2"),
      ui::PAGE_TRANSITION_MANUAL_SUBFRAME, /*has_user_gesture=*/true);
  {
    FrameTreeNode* child_ftn =
        host_contents->GetPrimaryFrameTree().root()->child_at(0);
    ASSERT_TRUE(host_contents->GetController().CanGoToOffset(-1));
    host_contents->GetController().GoToOffset(-1);
    auto back_nav =
        NavigationSimulatorImpl::CreateFromPendingInFrame(child_ftn);
    ASSERT_TRUE(back_nav);
    back_nav->SetTransition(ui::PAGE_TRANSITION_AUTO_SUBFRAME);
    back_nav->Commit();
    history_data_rfh =
        static_cast<TestRenderFrameHost*>(back_nav->GetFinalRenderFrameHost());
  }
  ASSERT_TRUE(history_data_rfh->GetSiteInstance()->IsCrossOriginIsolated());
  ASSERT_FALSE(
      history_data_rfh->GetSiteInstance()->GetSiteInfo().IsSandboxed());
  ASSERT_TRUE(history_data_rfh->GetProcess()->GetProcessLock().MatchesScheme(
      url::kDataScheme));
  ASSERT_TRUE(history_data_rfh->GetStorageKey().origin().opaque());
  ASSERT_EQ(history_data_rfh->GetStorageKey()
                .origin()
                .GetTupleOrPrecursorTupleIfOpaque(),
            kHistoryPrecursorOrigin.GetTupleOrPrecursorTupleIfOpaque());
  ASSERT_TRUE(policy->CanAccessDataForOrigin(
      history_data_rfh->GetProcess()->GetID().value(),
      history_data_rfh->GetStorageKey().origin()));
  ASSERT_FALSE(policy->CanCommitNewOrigin(
      history_data_rfh->GetProcess()->GetID(), kHistoryPrecursorOrigin));

  ExpectDataWorkerConnectRejected(history_data_rfh, kDataWorkerUrl,
                                  "history-data-lock-worker",
                                  &kHistoryPrecursorOrigin,
                                  /*ignore_isolated_processes=*/true);
}

TEST_F(SharedWorkerServiceImplTest,
       PrecursorlessOpaqueCreatorCannotAllocateWorker) {
  ScopedStrictSiteIsolation strict_site_isolation;
  const GURL kDataWorkerUrl(kTestDataWorkerUrl);

  std::unique_ptr<TestWebContents> standalone_data_contents =
      CreateWebContents(GURL("data:text/html,standalone"));
  TestRenderFrameHost* standalone_rfh =
      standalone_data_contents->GetPrimaryMainFrame();
  ASSERT_TRUE(standalone_rfh->GetStorageKey().origin().opaque());
  ASSERT_FALSE(standalone_rfh->GetStorageKey()
                   .origin()
                   .GetTupleOrPrecursorTupleIfOpaque()
                   .IsValid());
  ExpectDataWorkerConnectRejected(standalone_rfh, kDataWorkerUrl,
                                  "standalone-precursorless");
}

TEST_F(SharedWorkerServiceImplTest,
       IneligibleCreatorCannotConnectToExistingSharedWorker) {
  ScopedStrictSiteIsolation strict_site_isolation;
  auto* policy = ChildProcessSecurityPolicyImpl::GetInstance();
  const GURL kHostUrl("https://host.example.org/host.html");
  const GURL kPageUrl("https://shared.example.org/index.html");
  const GURL kDataWorkerUrl(kTestDataWorkerUrl);

  // Construct a cross-origin-isolated `blob:null/` creator carrying a
  // `shared.example.org` precursor. Its `CanAccessDataForOrigin` check passes
  // via `blob:null/` precursor exemption, so reaching an existing matching
  // `SharedWorkerHost` directly exercises the existing-host eligibility check
  // in `ConnectToWorker`.
  auto [host_contents, blob_rfh] = CreateCrossOriginIsolatedBlobNullSubframe(
      browser_context_.get(), kHostUrl,
      GURL("https://shared.example.org/frame.html"));
  ASSERT_FALSE(blob_rfh->GetSiteInstance()->GetSiteInfo().IsSandboxed());
  ASSERT_TRUE(blob_rfh->GetProcess()
                  ->GetProcessLock()
                  .GetProcessLockURL()
                  .SchemeIsBlob());
  ASSERT_TRUE(
      policy->CanAccessDataForOrigin(blob_rfh->GetProcess()->GetID().value(),
                                     blob_rfh->GetStorageKey().origin()));
  ASSERT_FALSE(CanCreatorProcessCreateSharedWorker(
      blob_rfh->GetProcess(), blob_rfh->GetSiteInstance()->GetSiteInfo(),
      blob_rfh->GetStorageKey().origin()));

  std::unique_ptr<TestWebContents> page1_contents = CreateWebContents(kPageUrl);
  TestRenderFrameHost* page1_rfh = page1_contents->GetPrimaryMainFrame();

  SharedWorkerInstance instance(
      kDataWorkerUrl, blink::mojom::ScriptType::kClassic,
      network::mojom::CredentialsMode::kSameOrigin, "existing-worker",
      blob_rfh->GetStorageKey(), blob_rfh->GetStorageKey(),
      blob_rfh->GetStorageKey().origin(),
      blink::mojom::SharedWorkerCreationContextType::kSecure,
      blink::mojom::SharedWorkerSameSiteCookies::kNone,
      /*extended_lifetime=*/false, network::PermissionsPolicyFeaturesBitset());
  SharedWorkerHost* existing_host = InsertSharedWorkerHostForTesting(
      instance, page1_rfh->GetSiteInstance(),
      page1_rfh->policy_container_host()->Clone());
  ASSERT_TRUE(existing_host);
  ASSERT_EQ(FindSharedWorkerHost(
                kDataWorkerUrl, "existing-worker", blob_rfh->GetStorageKey(),
                blink::mojom::SharedWorkerSameSiteCookies::kNone),
            existing_host);

  MockSharedWorkerClient blob_client;
  MessagePortChannel blob_port;
  ConnectToSharedWorker(MakeSharedWorkerConnector(*blob_rfh), kDataWorkerUrl,
                        "existing-worker", &blob_client, &blob_port);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return blob_client.CheckReceivedOnScriptLoadFailed(); }));
  EXPECT_TRUE(existing_host->GetRenderFrameIDsForWorker().empty());
  GetSharedWorkerService()->DestroyHost(existing_host);
}

}  // namespace content
