// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/service_worker/service_worker_container_host.h"

#include <memory>
#include <set>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "content/browser/renderer_host/frame_tree_node.h"
#include "content/browser/renderer_host/policy_container_host.h"
#include "content/browser/service_worker/embedded_worker_test_helper.h"
#include "content/browser/service_worker/service_worker_client.h"
#include "content/browser/service_worker/service_worker_context_core.h"
#include "content/browser/service_worker/service_worker_context_core_observer.h"
#include "content/browser/service_worker/service_worker_context_wrapper.h"
#include "content/browser/service_worker/service_worker_host.h"
#include "content/browser/service_worker/service_worker_main_resource_handle.h"
#include "content/browser/service_worker/service_worker_metrics.h"
#include "content/browser/service_worker/service_worker_register_job.h"
#include "content/browser/service_worker/service_worker_registration.h"
#include "content/browser/service_worker/service_worker_security_utils.h"
#include "content/browser/service_worker/service_worker_test_utils.h"
#include "content/browser/service_worker/service_worker_version.h"
#include "content/common/content_navigation_policy.h"
#include "content/common/features.h"
#include "content/common/url_schemes.h"
#include "content/public/browser/child_process_host.h"
#include "content/public/browser/frame_tree_node_id.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_switches.h"
#include "content/public/common/origin_util.h"
#include "content/public/test/back_forward_cache_util.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_content_browser_client.h"
#include "content/public/test/test_content_client.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/web_contents_tester.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/system/functions.h"
#include "net/cookies/site_for_cookies.h"
#include "services/metrics/public/mojom/ukm_interface.mojom.h"
#include "services/network/public/cpp/is_potentially_trustworthy.h"
#include "services/network/public/mojom/web_sandbox_flags.mojom-shared.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/mojom/browser_interface_broker.mojom.h"
#include "third_party/blink/public/mojom/messaging/delegated_capability.mojom.h"
#include "third_party/blink/public/mojom/service_worker/service_worker_ancestor_frame_type.mojom.h"
#include "third_party/blink/public/mojom/service_worker/service_worker_fetch_handler_bypass_option.mojom-shared.h"
#include "third_party/blink/public/mojom/service_worker/service_worker_object.mojom.h"
#include "third_party/blink/public/mojom/service_worker/service_worker_registration.mojom.h"
#include "third_party/blink/public/mojom/service_worker/service_worker_registration_options.mojom.h"
#include "url/origin.h"
#include "url/url_util.h"

namespace content {

namespace {

const char kServiceWorkerScheme[] = "i-can-use-service-worker";

class ServiceWorkerTestContentClient : public TestContentClient {
 public:
  void AddAdditionalSchemes(Schemes* schemes) override {
    schemes->service_worker_schemes.push_back(kServiceWorkerScheme);
  }
};

class DisallowServiceWorkerWithLogsContentBrowserClient
    : public TestContentBrowserClient {
 public:
  struct AllowServiceWorkerCallLog {
    AllowServiceWorkerCallLog(
        const GURL& scope,
        const net::SiteForCookies& site_for_cookies,
        const std::optional<url::Origin>& top_frame_origin,
        const GURL& script_url)
        : scope(scope),
          site_for_cookies(site_for_cookies),
          top_frame_origin(top_frame_origin),
          script_url(script_url) {}
    const GURL scope;
    const net::SiteForCookies site_for_cookies;
    const std::optional<url::Origin> top_frame_origin;
    const GURL script_url;
  };

  DisallowServiceWorkerWithLogsContentBrowserClient() = default;

  AllowServiceWorkerResult AllowServiceWorker(
      const GURL& scope,
      const net::SiteForCookies& site_for_cookies,
      const std::optional<url::Origin>& top_frame_origin,
      const blink::StorageKey& storage_key,
      const GURL& script_url,
      content::BrowserContext* context) override {
    logs_.emplace_back(scope, site_for_cookies, top_frame_origin, script_url);
    return AllowServiceWorkerResult::No();
  }

  const std::vector<AllowServiceWorkerCallLog>& logs() const { return logs_; }

 private:
  std::vector<AllowServiceWorkerCallLog> logs_;
};

enum class ClientType { kWindow, kDedicatedWorker, kSharedWorker };

}  // namespace

class ServiceWorkerContainerHostTest : public testing::Test {
 public:
  ServiceWorkerContainerHostTest(const ServiceWorkerContainerHostTest&) =
      delete;
  ServiceWorkerContainerHostTest& operator=(
      const ServiceWorkerContainerHostTest&) = delete;

 protected:
  ServiceWorkerContainerHostTest()
      : task_environment_(BrowserTaskEnvironment::IO_MAINLOOP) {
    SetContentClient(&test_content_client_);
    ReRegisterContentSchemesForTests();
  }
  ~ServiceWorkerContainerHostTest() override {}

  void SetUp() override {
    old_content_browser_client_ =
        SetBrowserClientForTesting(&test_content_browser_client_);

    helper_ = std::make_unique<EmbeddedWorkerTestHelper>(base::FilePath());
    context_ = helper_->context()->AsWeakPtr();
    script_url_ = GURL("https://www.example.com/service_worker.js");

    blink::mojom::ServiceWorkerRegistrationOptions options1;
    options1.scope = GURL("https://www.example.com/");
    const blink::StorageKey key1 = blink::StorageKey::CreateFirstParty(
        url::Origin::Create(options1.scope));
    registration1_ = ServiceWorkerRegistration::Create(
        options1, key1, 1L, context_,
        blink::mojom::AncestorFrameType::kNormalFrame);

    blink::mojom::ServiceWorkerRegistrationOptions options2;
    options2.scope = GURL("https://www.example.com/example");
    const blink::StorageKey key2 = blink::StorageKey::CreateFirstParty(
        url::Origin::Create(options2.scope));
    registration2_ = ServiceWorkerRegistration::Create(
        options2, key2, 2L, context_,
        blink::mojom::AncestorFrameType::kNormalFrame);

    blink::mojom::ServiceWorkerRegistrationOptions options3;
    options3.scope = GURL("https://other.example.com/");
    const blink::StorageKey key3 = blink::StorageKey::CreateFirstParty(
        url::Origin::Create(options3.scope));
    registration3_ = ServiceWorkerRegistration::Create(
        options3, key3, 3L, context_,
        blink::mojom::AncestorFrameType::kNormalFrame);
  }

  void TearDown() override {
    registration1_ = nullptr;
    registration2_ = nullptr;
    registration3_ = nullptr;
    helper_.reset();
    SetBrowserClientForTesting(old_content_browser_client_);
  }

  // Creates a committed ServiceWorkerContainerHost.
  CommittedServiceWorkerClient PrepareServiceWorkerContainerHost(
      const GURL& document_url,
      const PolicyContainerPolicies& policies = PolicyContainerPolicies()) {
    return CommittedServiceWorkerClient(
        CreateServiceWorkerClient(context_.get(), document_url),
        GlobalRenderFrameHostId(helper_->mock_render_process_id(),
                                /*mock frame_routing_id=*/1),
        policies);
  }

  CommittedServiceWorkerClient FinishNavigation(
      ScopedServiceWorkerClient service_worker_client) {
    // In production code, the loader/request handler does this.
    GURL url("https://www.example.com/page");
    service_worker_client->UpdateUrls(
        url, url::Origin::Create(url),
        blink::StorageKey::CreateFirstParty(url::Origin::Create(url)));

    return CommittedServiceWorkerClient(
        std::move(service_worker_client),
        GlobalRenderFrameHostId(helper_->mock_render_process_id(),
                                /*route_id=*/1));
  }

  blink::mojom::ServiceWorkerErrorType Register(
      blink::mojom::ServiceWorkerContainerHost* container_host,
      GURL scope,
      GURL worker_url) {
    blink::mojom::ServiceWorkerErrorType error =
        blink::mojom::ServiceWorkerErrorType::kUnknown;
    auto options = blink::mojom::ServiceWorkerRegistrationOptions::New();
    options->scope = scope;
    auto fetch_client_settings_object =
        blink::mojom::FetchClientSettingsObject::New();
    fetch_client_settings_object->policy_container_policies =
        blink::mojom::PolicyContainerPolicies::New();
    container_host->Register(
        worker_url, std::move(options), std::move(fetch_client_settings_object),
        base::BindOnce([](blink::mojom::ServiceWorkerErrorType* out_error,
                          blink::mojom::ServiceWorkerErrorType error,
                          const std::optional<std::string>& error_msg,
                          blink::mojom::ServiceWorkerRegistrationObjectInfoPtr
                              registration) { *out_error = error; },
                       &error));
    base::RunLoop().RunUntilIdle();
    return error;
  }

  blink::mojom::ServiceWorkerErrorType GetRegistration(
      blink::mojom::ServiceWorkerContainerHost* container_host,
      GURL document_url,
      blink::mojom::ServiceWorkerRegistrationObjectInfoPtr* out_info =
          nullptr) {
    blink::mojom::ServiceWorkerErrorType error =
        blink::mojom::ServiceWorkerErrorType::kUnknown;
    container_host->GetRegistration(
        document_url,
        base::BindOnce(
            [](blink::mojom::ServiceWorkerErrorType* out_error,
               blink::mojom::ServiceWorkerRegistrationObjectInfoPtr* out_info,
               blink::mojom::ServiceWorkerErrorType error,
               const std::optional<std::string>& error_msg,
               blink::mojom::ServiceWorkerRegistrationObjectInfoPtr
                   registration) {
              *out_error = error;
              if (out_info) {
                *out_info = std::move(registration);
              }
            },
            &error, out_info));
    base::RunLoop().RunUntilIdle();
    return error;
  }

  blink::mojom::ServiceWorkerErrorType GetRegistrations(
      blink::mojom::ServiceWorkerContainerHost* container_host) {
    blink::mojom::ServiceWorkerErrorType error =
        blink::mojom::ServiceWorkerErrorType::kUnknown;
    container_host->GetRegistrations(base::BindOnce(
        [](blink::mojom::ServiceWorkerErrorType* out_error,
           blink::mojom::ServiceWorkerErrorType error,
           const std::optional<std::string>& error_msg,
           std::optional<std::vector<
               blink::mojom::ServiceWorkerRegistrationObjectInfoPtr>> infos) {
          *out_error = error;
        },
        &error));
    base::RunLoop().RunUntilIdle();
    return error;
  }

  void GetRegistrationForReady(
      blink::mojom::ServiceWorkerContainerHost* container_host) {
    base::RunLoop run_loop;
    container_host->GetRegistrationForReady(base::BindOnce(
        [](base::OnceClosure quit_closure,
           blink::mojom::ServiceWorkerRegistrationObjectInfoPtr info) {
          std::move(quit_closure).Run();
        },
        run_loop.QuitClosure()));
    run_loop.Run();
  }

  void OnMojoError(const std::string& error) { bad_messages_.push_back(error); }

  bool CanFindServiceWorkerClient(ServiceWorkerClient* service_worker_client) {
    if (context_) {
      for (auto it =
               context_->service_worker_client_owner().GetServiceWorkerClients(
                   service_worker_client->key(),
                   false /* include_reserved_clients */,
                   false /* include_back_forward_cached_clients */);
           !it.IsAtEnd(); ++it) {
        if (service_worker_client == &*it) {
          return true;
        }
      }
    }
    return false;
  }

  void ExpectUpdateIsScheduled(ServiceWorkerVersion* version) {
    EXPECT_TRUE(version->is_update_scheduled_);
    EXPECT_TRUE(version->update_timer_.IsRunning());
  }

  void ExpectUpdateIsNotScheduled(ServiceWorkerVersion* version) {
    EXPECT_FALSE(version->is_update_scheduled_);
    EXPECT_FALSE(version->update_timer_.IsRunning());
  }

  // Runs Client#postMessage() of the service worker `version`.
  void PostMessageFromServiceWorker(
      ServiceWorkerVersion& version,
      const std::string& client_uuid,
      blink::mojom::DelegatedCapability delegated_capability =
          blink::mojom::DelegatedCapability::kNone) {
    blink::TransferableMessage message;
    message.sender_agent_cluster_id = base::UnguessableToken::Create();
    message.delegated_capability = delegated_capability;
    version.PostMessageToClient(client_uuid, std::move(message));
  }

  // Whether `version` expects to Uncontrol() the client `client_uuid` after
  // evicting it from the back/forward cache.
  bool IsControlleeToBeEvicted(const ServiceWorkerVersion& version,
                               const std::string& client_uuid) const {
    return version.controllees_to_be_evicted_.contains(client_uuid);
  }

  bool HasVersionToUpdate(ServiceWorkerClient* service_worker_client) {
    return !service_worker_client->versions_to_update_.empty();
  }

  blink::StorageKey GetCorrectStorageKeyForWebSecurityState(
      ServiceWorkerClient* service_worker_client,
      const GURL& url) const {
    return service_worker_security_utils::
        GetCorrectStorageKeyForWebSecurityState(service_worker_client->key(),
                                                url);
  }

  void TestReservedClientsAreNotExposed(ServiceWorkerClientInfo client_info,
                                        const GURL& url);

  void TestBackForwardCachedClientsAreNotExposed(const GURL& url);

  BrowserTaskEnvironment task_environment_;

  std::unique_ptr<EmbeddedWorkerTestHelper> helper_;
  base::WeakPtr<ServiceWorkerContextCore> context_;
  scoped_refptr<ServiceWorkerRegistration> registration1_;
  scoped_refptr<ServiceWorkerRegistration> registration2_;
  scoped_refptr<ServiceWorkerRegistration> registration3_;
  GURL script_url_;
  ServiceWorkerTestContentClient test_content_client_;
  TestContentBrowserClient test_content_browser_client_;
  raw_ptr<ContentBrowserClient> old_content_browser_client_ = nullptr;
  std::vector<std::string> bad_messages_;

 private:
  url::ScopedSchemeRegistryForTests scoped_registry_;
  mojo::ScopedDefaultProcessErrorHandlerForTesting mojo_error_handler_{
      base::BindRepeating(&ServiceWorkerContainerHostTest::OnMojoError,
                          base::Unretained(this))};
};

TEST_F(ServiceWorkerContainerHostTest, MatchRegistration) {
  ScopedServiceWorkerClient service_worker_client = CreateServiceWorkerClient(
      context_.get(), GURL("https://www.example.com/example1.html"));

  // Match registration should return the longest matching one.
  ASSERT_EQ(registration2_, service_worker_client->MatchRegistration());
  service_worker_client->RemoveMatchingRegistration(registration2_.get());
  ASSERT_EQ(registration1_, service_worker_client->MatchRegistration());

  // Should return nullptr after removing all matching registrations.
  service_worker_client->RemoveMatchingRegistration(registration1_.get());
  ASSERT_EQ(nullptr, service_worker_client->MatchRegistration());

  // UpdateUrls sets all of matching registrations
  service_worker_client->UpdateUrls(
      GURL("https://www.example.com/example1"),
      url::Origin::Create(GURL("https://www.example.com/example1")),
      blink::StorageKey::CreateFromStringForTesting(
          "https://www.example.com/example1"));
  ASSERT_EQ(registration2_, service_worker_client->MatchRegistration());
  service_worker_client->RemoveMatchingRegistration(registration2_.get());
  ASSERT_EQ(registration1_, service_worker_client->MatchRegistration());

  // UpdateUrls with another origin also updates matching registrations
  service_worker_client->UpdateUrls(
      GURL("https://other.example.com/example"),
      url::Origin::Create(GURL("https://other.example.com/example")),
      blink::StorageKey::CreateFromStringForTesting(
          "https://other.example.com/example1"));
  ASSERT_EQ(registration3_, service_worker_client->MatchRegistration());
  service_worker_client->RemoveMatchingRegistration(registration3_.get());
  ASSERT_EQ(nullptr, service_worker_client->MatchRegistration());
}

TEST_F(ServiceWorkerContainerHostTest, ContextSecurity) {
  // Insecure document URL.
  EXPECT_FALSE(CreateServiceWorkerClient(context_.get(), GURL("http://host"))
                   ->IsEligibleForServiceWorkerController());

  // Insecure parent frame.
  EXPECT_FALSE(CreateServiceWorkerClient(context_.get(), GURL("https://host"),
                                         /*is_parent_frame_secure=*/false)
                   ->IsEligibleForServiceWorkerController());

  // Secure URL and parent frame.
  EXPECT_TRUE(CreateServiceWorkerClient(context_.get(), GURL("https://host"))
                  ->IsEligibleForServiceWorkerController());

  // Exceptional service worker scheme.
  GURL url(std::string(kServiceWorkerScheme) + "://host");
  url::Origin origin = url::Origin::Create(url);
  EXPECT_TRUE(url.is_valid());
  EXPECT_FALSE(network::IsUrlPotentiallyTrustworthy(url));
  EXPECT_TRUE(OriginCanAccessServiceWorkers(url));
  EXPECT_TRUE(CreateServiceWorkerClient(context_.get(), url, origin)
                  ->IsEligibleForServiceWorkerController());

  // Exceptional service worker scheme with insecure parent frame.
  EXPECT_FALSE(CreateServiceWorkerClient(context_.get(), url, origin,
                                         /*is_parent_frame_secure=*/false)
                   ->IsEligibleForServiceWorkerController());
}

TEST_F(ServiceWorkerContainerHostTest,
       CommitResponse_IneligibleClientClearsMatchingRegistrations) {
  ScopedServiceWorkerClient client = CreateServiceWorkerClient(
      context_.get(), GURL("https://www.example.com/example1"));
  ASSERT_EQ(registration2_, client->MatchRegistration());

  client->SetDisallowsServiceWorkerControl();
  EXPECT_FALSE(client->IsEligibleForServiceWorkerController());

  CommittedServiceWorkerClient committed_client(
      std::move(client),
      GlobalRenderFrameHostId(helper_->mock_render_process_id(),
                              /*mock frame_routing_id=*/1));
  EXPECT_EQ(nullptr, committed_client->MatchRegistration());
}

TEST_F(ServiceWorkerContainerHostTest,
       WorkerClientInheritsDisallowsServiceWorkerControlFromCreator) {
  ScopedServiceWorkerClient parent_client = CreateServiceWorkerClient(
      context_.get(), GURL("https://www.example.com/example1"));
  parent_client->SetDisallowsServiceWorkerControl();
  ASSERT_TRUE(parent_client->disallows_service_worker_control());

  ServiceWorkerMainResourceHandle handle(
      helper_->context_wrapper(), base::DoNothing(),
      parent_client->client_uuid(), parent_client->AsWeakPtr());
  const GURL worker_url("https://www.example.com/worker.js");
  const url::Origin origin = url::Origin::Create(worker_url);
  handle.set_service_worker_client(
      context_->service_worker_client_owner()
          .CreateServiceWorkerClientForWorker(
              helper_->mock_render_process_id(),
              ServiceWorkerClientInfo(blink::DedicatedWorkerToken())),
      net::IsolationInfo::Create(net::IsolationInfo::RequestType::kOther,
                                 origin, origin,
                                 net::SiteForCookies::FromOrigin(origin)));

  ASSERT_TRUE(handle.service_worker_client());
  EXPECT_TRUE(
      handle.service_worker_client()->disallows_service_worker_control());
  EXPECT_TRUE(handle.InitializeForRequest(worker_url, origin,
                                          /*client_for_prefetch=*/nullptr));
  EXPECT_FALSE(
      handle.service_worker_client()->IsEligibleForServiceWorkerController());
  EXPECT_EQ(nullptr, handle.service_worker_client()->MatchRegistration());

  mojo::PendingRemote<network::mojom::CrossOriginEmbedderPolicyReporter>
      coep_reporter;
  std::ignore = coep_reporter.InitWithNewPipeAndPassReceiver();
  mojo::PendingRemote<network::mojom::DocumentIsolationPolicyReporter>
      dip_reporter;
  std::ignore = dip_reporter.InitWithNewPipeAndPassReceiver();
  std::ignore = handle.scoped_service_worker_client()->CommitResponseAndRelease(
      /*rfh_id=*/std::nullopt, PolicyContainerPolicies(),
      std::move(coep_reporter), std::move(dip_reporter), ukm::kInvalidSourceId);
  ASSERT_TRUE(handle.service_worker_client());
  ASSERT_TRUE(handle.service_worker_client()->container_host());
  EXPECT_FALSE(
      handle.service_worker_client()->container_host()->AllowServiceWorker(
          GURL("https://www.example.com/"), worker_url));
}

TEST_F(ServiceWorkerContainerHostTest, UpdateUrls_SameOriginRedirect) {
  const GURL url1("https://origin1.example.com/page1.html");
  const GURL url2("https://origin1.example.com/page2.html");

  ScopedServiceWorkerClient service_worker_client =
      CreateServiceWorkerClient(context_.get(), url1);
  const std::string uuid1 = service_worker_client->client_uuid();
  EXPECT_EQ(url1, service_worker_client->url());
  EXPECT_TRUE(service_worker_security_utils::site_for_cookies(
                  service_worker_client->key())
                  .IsEquivalent(net::SiteForCookies::FromUrl(url1)));

  service_worker_client->UpdateUrls(
      url2, url::Origin::Create(url2),
      blink::StorageKey::CreateFirstParty(url::Origin::Create(url2)));
  EXPECT_EQ(url2, service_worker_client->url());
  EXPECT_TRUE(service_worker_security_utils::site_for_cookies(
                  service_worker_client->key())
                  .IsEquivalent(net::SiteForCookies::FromUrl(url2)));
  EXPECT_EQ(uuid1, service_worker_client->client_uuid());

  ASSERT_TRUE(context_);
  EXPECT_EQ(
      service_worker_client.get(),
      context_->service_worker_client_owner().GetServiceWorkerClientByClientID(
          service_worker_client->client_uuid()));
}

TEST_F(ServiceWorkerContainerHostTest, UpdateUrls_CrossOriginRedirect) {
  const GURL url1("https://origin1.example.com/page1.html");
  const GURL url2("https://origin2.example.com/page2.html");

  ScopedServiceWorkerClient service_worker_client =
      CreateServiceWorkerClient(context_.get(), url1);
  const std::string uuid1 = service_worker_client->client_uuid();
  EXPECT_EQ(url1, service_worker_client->url());
  EXPECT_TRUE(service_worker_security_utils::site_for_cookies(
                  service_worker_client->key())
                  .IsEquivalent(net::SiteForCookies::FromUrl(url1)));

  service_worker_client->UpdateUrls(
      url2, url::Origin::Create(url2),
      blink::StorageKey::CreateFirstParty(url::Origin::Create(url2)));
  EXPECT_EQ(url2, service_worker_client->url());
  EXPECT_TRUE(service_worker_security_utils::site_for_cookies(
                  service_worker_client->key())
                  .IsEquivalent(net::SiteForCookies::FromUrl(url2)));
  EXPECT_NE(uuid1, service_worker_client->client_uuid());

  ASSERT_TRUE(context_);
  EXPECT_FALSE(
      context_->service_worker_client_owner().GetServiceWorkerClientByClientID(
          uuid1));
  EXPECT_EQ(
      service_worker_client.get(),
      context_->service_worker_client_owner().GetServiceWorkerClientByClientID(
          service_worker_client->client_uuid()));
}

TEST_F(ServiceWorkerContainerHostTest, UpdateUrls_CorrectStorageKey) {
  const GURL url1("https://origin1.example.com/page1.html");
  const blink::StorageKey key1 =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(url1));
  const GURL url2("https://origin2.example.com/page2.html");
  const blink::StorageKey key2 =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(url2));

  ScopedServiceWorkerClient service_worker_client =
      CreateServiceWorkerClient(context_.get(), url1);
  EXPECT_EQ(key1, service_worker_client->key());

  service_worker_client->UpdateUrls(url2, url::Origin::Create(url2), key2);
  EXPECT_EQ(key2, service_worker_client->key());
}

TEST_F(ServiceWorkerContainerHostTest, ForServiceWorker_CorrectStorageKey) {
  const GURL url3("https://origin3.example.com/sw.js");
  const blink::StorageKey key3 =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(url3));

  auto container_host_for_service_worker =
      std::make_unique<ServiceWorkerContainerHostForServiceWorker>(
          helper_->context()->AsWeakPtr(), /*service_worker_host=*/nullptr,
          url3, key3);
  EXPECT_EQ(key3, container_host_for_service_worker->key());
}

TEST_F(ServiceWorkerContainerHostTest,
       ForServiceWorkerWithTopLevelSite_CorrectStorageKey) {
  const GURL url4("https://origin3.example.com/sw.js");
  const GURL url4_top_level_site("https://other.com/");
  const blink::StorageKey key4 = blink::StorageKey::Create(
      url::Origin::Create(url4), net::SchemefulSite(url4_top_level_site),
      blink::mojom::AncestorChainBit::kCrossSite, true);

  auto container_host_for_service_worker =
      std::make_unique<ServiceWorkerContainerHostForServiceWorker>(
          helper_->context()->AsWeakPtr(), /*service_worker_host=*/nullptr,
          url4, key4);
  EXPECT_EQ(key4, container_host_for_service_worker->key());
}

TEST_F(ServiceWorkerContainerHostTest,
       GetCorrectStorageKeyForWebSecurityState) {
  // Without disable-web-security this function should return always return the
  // container host's key.
  const GURL url1("https://origin1.example.com/");
  const blink::StorageKey key1 =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(url1));
  const GURL url2("https://origin2.example.com/");
  const blink::StorageKey key2 =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(url2));
  const GURL url3("https://origin3.example.com/");
  const blink::StorageKey key3 =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(url3));

  ScopedServiceWorkerClient service_worker_client =
      CreateServiceWorkerClient(context_.get(), url1);

  EXPECT_EQ(service_worker_client->key(), key1);

  EXPECT_EQ(service_worker_client->key(),
            GetCorrectStorageKeyForWebSecurityState(service_worker_client.get(),
                                                    url1));
  EXPECT_EQ(service_worker_client->key(),
            GetCorrectStorageKeyForWebSecurityState(service_worker_client.get(),
                                                    url2));
  EXPECT_EQ(service_worker_client->key(),
            GetCorrectStorageKeyForWebSecurityState(service_worker_client.get(),
                                                    url3));

  // With disable-web-security we should get a new key for the cross-origin
  // urls.
  base::CommandLine* command_line = base::CommandLine::ForCurrentProcess();
  command_line->AppendSwitch(switches::kDisableWebSecurity);

  EXPECT_EQ(service_worker_client->key(),
            GetCorrectStorageKeyForWebSecurityState(service_worker_client.get(),
                                                    url1));
  EXPECT_EQ(key2, GetCorrectStorageKeyForWebSecurityState(
                      service_worker_client.get(), url2));
  EXPECT_EQ(key3, GetCorrectStorageKeyForWebSecurityState(
                      service_worker_client.get(), url3));
}

TEST_F(ServiceWorkerContainerHostTest, RemoveProvider) {
  // Create a container host connected with the renderer process.
  CommittedServiceWorkerClient service_worker_client =
      PrepareServiceWorkerContainerHost(
          GURL("https://www.example.com/example1.html"));

  // Disconnect the mojo pipe from the renderer side.
  ASSERT_TRUE(service_worker_client.host_remote().is_bound());
  service_worker_client.host_remote().reset();
  EXPECT_TRUE(service_worker_client.get());
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(service_worker_client.get());
}

class MockServiceWorkerContainer : public blink::mojom::ServiceWorkerContainer {
 public:
  explicit MockServiceWorkerContainer(
      mojo::PendingAssociatedReceiver<blink::mojom::ServiceWorkerContainer>
          receiver)
      : receiver_(this, std::move(receiver)) {}

  ~MockServiceWorkerContainer() override = default;

  void SetController(
      blink::mojom::ControllerServiceWorkerInfoPtr controller_info,
      bool should_notify_controllerchange) override {
    was_set_controller_called_ = true;
  }
  void PostMessageToClient(blink::mojom::ServiceWorkerObjectInfoPtr controller,
                           blink::TransferableMessage message) override {
    received_delegated_capabilities_.push_back(message.delegated_capability);
  }
  void CountFeature(blink::mojom::WebFeature feature) override {}

  bool was_set_controller_called() const { return was_set_controller_called_; }
  const std::vector<blink::mojom::DelegatedCapability>&
  received_delegated_capabilities() const {
    return received_delegated_capabilities_;
  }

 private:
  bool was_set_controller_called_ = false;
  std::vector<blink::mojom::DelegatedCapability>
      received_delegated_capabilities_;
  mojo::AssociatedReceiver<blink::mojom::ServiceWorkerContainer> receiver_;
};

TEST_F(ServiceWorkerContainerHostTest, Controller) {
  ScopedServiceWorkerClient service_worker_client = CreateServiceWorkerClient(
      context_.get(), GURL("https://www.example.com/"));

  // Create an active version and then start the navigation.
  scoped_refptr<ServiceWorkerVersion> version = new ServiceWorkerVersion(
      registration1_.get(), GURL("https://www.example.com/sw.js"),
      blink::mojom::ScriptType::kClassic, 1 /* version_id */,
      mojo::PendingRemote<storage::mojom::ServiceWorkerLiveVersionRef>(),
      helper_->context()->AsWeakPtr(), std::nullopt, std::nullopt,
      PolicyContainerPolicies());
  version->set_fetch_handler_type(
      ServiceWorkerVersion::FetchHandlerType::kNotSkippable);
  version->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration1_->SetActiveVersion(version);

  // Finish the navigation.
  CommittedServiceWorkerClient committed_service_worker_client =
      FinishNavigation(std::move(service_worker_client));
  auto container = std::make_unique<MockServiceWorkerContainer>(
      committed_service_worker_client.TakeClientReceiver());
  committed_service_worker_client->SetControllerRegistration(
      registration1_, false /* notify_controllerchange */);
  committed_service_worker_client.host_remote()->OnExecutionReady();
  base::RunLoop().RunUntilIdle();

  // The page should be controlled since there was an active version at the
  // time navigation started. The SetController IPC should have been sent.
  EXPECT_TRUE(committed_service_worker_client->controller());
  EXPECT_TRUE(container->was_set_controller_called());
  EXPECT_EQ(registration1_.get(),
            committed_service_worker_client->MatchRegistration());
}

TEST_F(ServiceWorkerContainerHostTest,
       InitializeForRequestResetsFetchHandlerBypassOption) {
  const GURL initial_url("https://www.example.com/initial");
  const url::Origin initial_origin = url::Origin::Create(initial_url);
  ServiceWorkerMainResourceHandle handle(helper_->context_wrapper(),
                                         base::DoNothing(),
                                         /*fetch_event_client_id=*/"");
  handle.set_service_worker_client(
      context_->service_worker_client_owner()
          .CreateServiceWorkerClientForWindow(
              /*are_ancestors_secure=*/true, FrameTreeNodeId(1)),
      net::IsolationInfo::Create(
          net::IsolationInfo::RequestType::kMainFrame, initial_origin,
          initial_origin, net::SiteForCookies::FromOrigin(initial_origin)));

  ASSERT_TRUE(handle.service_worker_client());
  ASSERT_TRUE(handle.InitializeForRequest(initial_url, initial_origin,
                                          /*client_for_prefetch=*/nullptr));

  auto version = base::MakeRefCounted<ServiceWorkerVersion>(
      registration1_.get(), GURL("https://www.example.com/sw.js"),
      blink::mojom::ScriptType::kClassic, /*version_id=*/1,
      mojo::PendingRemote<storage::mojom::ServiceWorkerLiveVersionRef>(),
      helper_->context()->AsWeakPtr(), std::nullopt, std::nullopt,
      PolicyContainerPolicies());
  version->set_fetch_handler_type(
      ServiceWorkerVersion::FetchHandlerType::kNotSkippable);
  version->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration1_->SetActiveVersion(version);
  handle.service_worker_client()->SetControllerRegistration(
      registration1_, /*notify_controllerchange=*/false);
  ASSERT_EQ(handle.service_worker_client()->controller(), version.get());

  handle.service_worker_client()->set_fetch_handler_bypass_option(
      blink::mojom::ServiceWorkerFetchHandlerBypassOption::kSyntheticResponse);

  const GURL redirect_url("https://other.example/redirect");
  const url::Origin redirect_origin = url::Origin::Create(redirect_url);
  EXPECT_TRUE(handle.InitializeForRequest(redirect_url, redirect_origin,
                                          /*client_for_prefetch=*/nullptr));
  EXPECT_EQ(handle.service_worker_client()->controller(), nullptr);
  EXPECT_EQ(handle.service_worker_client()->fetch_handler_bypass_option(),
            blink::mojom::ServiceWorkerFetchHandlerBypassOption::kDefault);
}

TEST_F(ServiceWorkerContainerHostTest,
       UpdateControllerResetsFetchHandlerBypassOption) {
  auto make_version = [&](ServiceWorkerRegistration* registration,
                          int64_t version_id,
                          ServiceWorkerVersion::Status status) {
    auto version = base::MakeRefCounted<ServiceWorkerVersion>(
        registration, GURL("https://www.example.com/sw.js"),
        blink::mojom::ScriptType::kClassic, version_id,
        mojo::PendingRemote<storage::mojom::ServiceWorkerLiveVersionRef>(),
        helper_->context()->AsWeakPtr(), std::nullopt, std::nullopt,
        PolicyContainerPolicies());
    version->set_fetch_handler_type(
        ServiceWorkerVersion::FetchHandlerType::kNotSkippable);
    version->SetStatus(status);
    return version;
  };

  scoped_refptr<ServiceWorkerVersion> version1 = make_version(
      registration1_.get(), /*version_id=*/1, ServiceWorkerVersion::ACTIVATED);
  registration1_->SetActiveVersion(version1);

  CommittedServiceWorkerClient client = PrepareServiceWorkerContainerHost(
      GURL("https://www.example.com/example/page"));
  auto container =
      std::make_unique<MockServiceWorkerContainer>(client.TakeClientReceiver());
  client->SetControllerRegistration(registration1_,
                                    /*notify_controllerchange=*/false);
  client.host_remote()->OnExecutionReady();
  client.host_remote().FlushForTesting();
  ASSERT_EQ(client->controller(), version1.get());

  // OnSkippedWaiting(): a waiting version activates on the same registration.
  client->set_fetch_handler_bypass_option(
      blink::mojom::ServiceWorkerFetchHandlerBypassOption::kSyntheticResponse);
  scoped_refptr<ServiceWorkerVersion> version2 = make_version(
      registration1_.get(), /*version_id=*/2, ServiceWorkerVersion::ACTIVATING);
  registration1_->SetActiveVersion(version2);
  client->OnSkippedWaiting(registration1_.get());
  EXPECT_EQ(client->controller(), version2.get());
  EXPECT_EQ(client->fetch_handler_bypass_option(),
            blink::mojom::ServiceWorkerFetchHandlerBypassOption::kDefault);

  // ClaimedByRegistration(): another registration claims the client.
  client->set_fetch_handler_bypass_option(
      blink::mojom::ServiceWorkerFetchHandlerBypassOption::kSyntheticResponse);
  scoped_refptr<ServiceWorkerVersion> version3 = make_version(
      registration2_.get(), /*version_id=*/3, ServiceWorkerVersion::ACTIVATED);
  registration2_->SetActiveVersion(version3);
  client->ClaimedByRegistration(registration2_);
  EXPECT_EQ(client->controller(), version3.get());
  EXPECT_EQ(client->fetch_handler_bypass_option(),
            blink::mojom::ServiceWorkerFetchHandlerBypassOption::kDefault);

  // NotifyControllerLost(): the controller is lost.
  client->set_fetch_handler_bypass_option(
      blink::mojom::ServiceWorkerFetchHandlerBypassOption::kSyntheticResponse);
  client->NotifyControllerLost();
  EXPECT_EQ(client->controller(), nullptr);
  EXPECT_EQ(client->fetch_handler_bypass_option(),
            blink::mojom::ServiceWorkerFetchHandlerBypassOption::kDefault);
}

TEST_F(ServiceWorkerContainerHostTest, UncontrolledWithMatchingRegistration) {
  ScopedServiceWorkerClient service_worker_client = CreateServiceWorkerClient(
      context_.get(), GURL("https://www.example.com/"));

  // Create an installing version and then start the navigation.
  scoped_refptr<ServiceWorkerVersion> version = new ServiceWorkerVersion(
      registration1_.get(), GURL("https://www.example.com/sw.js"),
      blink::mojom::ScriptType::kClassic, 1 /* version_id */,
      mojo::PendingRemote<storage::mojom::ServiceWorkerLiveVersionRef>(),
      helper_->context()->AsWeakPtr(), std::nullopt, std::nullopt,
      PolicyContainerPolicies());
  registration1_->SetInstallingVersion(version);

  // Finish the navigation.
  CommittedServiceWorkerClient committed_service_worker_client =
      FinishNavigation(std::move(service_worker_client));
  auto container = std::make_unique<MockServiceWorkerContainer>(
      committed_service_worker_client.TakeClientReceiver());

  // Promote the worker to active while navigation is still happening.
  registration1_->SetActiveVersion(version);
  base::RunLoop().RunUntilIdle();

  // The page should not be controlled since there was no active version at the
  // time navigation started. Furthermore, no SetController IPC should have been
  // sent.
  EXPECT_FALSE(committed_service_worker_client->controller());
  EXPECT_FALSE(container->was_set_controller_called());
  // However, the host should know the registration is its best match, for
  // .ready and claim().
  EXPECT_EQ(registration1_.get(),
            committed_service_worker_client->MatchRegistration());
}

TEST_F(ServiceWorkerContainerHostTest,
       Register_ContentSettingsDisallowsServiceWorker) {
  DisallowServiceWorkerWithLogsContentBrowserClient test_browser_client;
  ContentBrowserClient* old_browser_client =
      SetBrowserClientForTesting(&test_browser_client);

  CommittedServiceWorkerClient service_worker_client =
      PrepareServiceWorkerContainerHost(GURL("https://www.example.com/foo"));

  EXPECT_EQ(blink::mojom::ServiceWorkerErrorType::kDisabled,
            Register(service_worker_client.host_remote().get(),
                     GURL("https://www.example.com/scope"),
                     GURL("https://www.example.com/bar")));
  ASSERT_EQ(1ul, test_browser_client.logs().size());
  EXPECT_EQ(GURL("https://www.example.com/scope"),
            test_browser_client.logs()[0].scope);
  EXPECT_TRUE(test_browser_client.logs()[0].site_for_cookies.IsEquivalent(
      net::SiteForCookies::FromUrl(GURL("https://www.example.com/top"))));
  EXPECT_EQ(url::Origin::Create(GURL("https://www.example.com")),
            test_browser_client.logs()[0].top_frame_origin);
  EXPECT_EQ(GURL("https://www.example.com/bar"),
            test_browser_client.logs()[0].script_url);

  EXPECT_EQ(blink::mojom::ServiceWorkerErrorType::kDisabled,
            GetRegistration(service_worker_client.host_remote().get(),
                            GURL("https://www.example.com/")));
  ASSERT_EQ(2ul, test_browser_client.logs().size());
  EXPECT_EQ(GURL("https://www.example.com/foo"),
            test_browser_client.logs()[1].scope);
  EXPECT_TRUE(test_browser_client.logs()[1].site_for_cookies.IsEquivalent(
      net::SiteForCookies::FromUrl(GURL("https://www.example.com/top"))));

  EXPECT_EQ(url::Origin::Create(GURL("https://www.example.com")),
            test_browser_client.logs()[1].top_frame_origin);
  EXPECT_EQ(GURL(), test_browser_client.logs()[1].script_url);

  EXPECT_EQ(blink::mojom::ServiceWorkerErrorType::kDisabled,
            GetRegistrations(service_worker_client.host_remote().get()));
  ASSERT_EQ(3ul, test_browser_client.logs().size());
  EXPECT_EQ(GURL("https://www.example.com/foo"),
            test_browser_client.logs()[2].scope);
  EXPECT_TRUE(test_browser_client.logs()[2].site_for_cookies.IsEquivalent(
      net::SiteForCookies::FromUrl(GURL("https://www.example.com/top"))));
  EXPECT_EQ(url::Origin::Create(GURL("https://www.example.com")),
            *test_browser_client.logs()[2].top_frame_origin);
  EXPECT_EQ(GURL(), test_browser_client.logs()[2].script_url);

  SetBrowserClientForTesting(old_browser_client);
}

// Tests that the container host's registration logic correctly forwards and
// stores the ancestor frame type (specifically kFencedFrame) that was cached
// on the ServiceWorkerClient.
TEST_F(ServiceWorkerContainerHostTest, Register_AncestorFrameType) {
  // Set up a ServiceWorkerClient and its associated container host for
  // a mock window client.
  CommittedServiceWorkerClient service_worker_client =
      PrepareServiceWorkerContainerHost(GURL("https://www.example.com/foo"));

  // Manually set the ancestor frame type of the client to kFencedFrame.
  // This simulates the client having been determined to be nested within a
  // fenced frame during navigation commit.
  service_worker_client->SetAncestorFrameTypeForTesting(
      blink::mojom::AncestorFrameType::kFencedFrame);

  // Trigger registration of a service worker using the container host's
  // Mojo interface. This exercises the path that forwards the cached ancestor
  // frame type from the client to the context registration logic.
  const GURL kScope("https://www.example.com/new_scope");
  EXPECT_EQ(blink::mojom::ServiceWorkerErrorType::kNone,
            Register(service_worker_client.host_remote().get(), kScope,
                     GURL("https://www.example.com/bar")));

  // Verify that the resulting service worker registration was correctly
  // created and populated with the correct ancestor frame type (kFencedFrame).
  scoped_refptr<ServiceWorkerRegistration> registration;
  for (const auto& [id, reg] : context_->GetLiveRegistrations()) {
    if (reg->scope() == kScope) {
      registration = reg;
      break;
    }
  }
  ASSERT_TRUE(registration);
  EXPECT_EQ(registration->ancestor_frame_type(),
            blink::mojom::AncestorFrameType::kFencedFrame);
}

TEST_F(ServiceWorkerContainerHostTest, AllowServiceWorker) {
  // Create an active version.
  scoped_refptr<ServiceWorkerVersion> version =
      base::MakeRefCounted<ServiceWorkerVersion>(
          registration1_.get(), GURL("https://www.example.com/sw.js"),
          blink::mojom::ScriptType::kClassic, 1 /* version_id */,
          mojo::PendingRemote<storage::mojom::ServiceWorkerLiveVersionRef>(),
          helper_->context()->AsWeakPtr(), std::nullopt, std::nullopt,
          PolicyContainerPolicies());
  registration1_->SetActiveVersion(version);

  std::unique_ptr<ServiceWorkerHost> worker_host = CreateServiceWorkerHost(
      helper_->mock_render_process_id(), true /* is_parent_frame_secure */,
      *version, helper_->context()->AsWeakPtr());
  ServiceWorkerContainerHost* container_host = worker_host->container_host();

  DisallowServiceWorkerWithLogsContentBrowserClient test_browser_client;
  ContentBrowserClient* old_browser_client =
      SetBrowserClientForTesting(&test_browser_client);

  EXPECT_FALSE(container_host->AllowServiceWorker(
      GURL("https://www.example.com/scope"), GURL()));

  ASSERT_EQ(1ul, test_browser_client.logs().size());
  EXPECT_EQ(GURL("https://www.example.com/scope"),
            test_browser_client.logs()[0].scope);
  EXPECT_TRUE(test_browser_client.logs()[0].site_for_cookies.IsEquivalent(
      net::SiteForCookies::FromUrl(GURL("https://www.example.com/sw.js"))));
  EXPECT_EQ(url::Origin::Create(GURL("https://example.com")),
            test_browser_client.logs()[0].top_frame_origin);
  SetBrowserClientForTesting(old_browser_client);
}

class ServiceWorkerContainerHostContextValidationTest
    : public ServiceWorkerContainerHostTest,
      public testing::WithParamInterface<bool> {
 public:
  ServiceWorkerContainerHostContextValidationTest() {
    if (GetParam()) {
      feature_list_.InitAndEnableFeature(
          features::kServiceWorkerStrictContextValidation);
    } else {
      feature_list_.InitAndDisableFeature(
          features::kServiceWorkerStrictContextValidation);
    }
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         ServiceWorkerContainerHostContextValidationTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "StrictValidationEnabled"
                                             : "StrictValidationDisabled";
                         });

TEST_P(ServiceWorkerContainerHostContextValidationTest,
       DispatchExtendableMessageEvent_ContentSettingsDisallowsServiceWorker) {
  scoped_refptr<ServiceWorkerVersion> version =
      base::MakeRefCounted<ServiceWorkerVersion>(
          registration1_.get(), GURL("https://www.example.com/sw.js"),
          blink::mojom::ScriptType::kClassic, 1 /* version_id */,
          mojo::PendingRemote<storage::mojom::ServiceWorkerLiveVersionRef>(),
          helper_->context()->AsWeakPtr(), std::nullopt, std::nullopt,
          PolicyContainerPolicies());
  registration1_->SetActiveVersion(version);

  std::unique_ptr<ServiceWorkerHost> worker_host = CreateServiceWorkerHost(
      helper_->mock_render_process_id(), true /* is_parent_frame_secure */,
      *version, helper_->context()->AsWeakPtr());
  ServiceWorkerContainerHost* container_host = worker_host->container_host();

  DisallowServiceWorkerWithLogsContentBrowserClient test_browser_client;
  ContentBrowserClient* old_browser_client =
      SetBrowserClientForTesting(&test_browser_client);

  base::HistogramTester histogram_tester;
  blink::ServiceWorkerStatusCode result_status =
      blink::ServiceWorkerStatusCode::kOk;
  base::RunLoop loop;
  container_host->DispatchExtendableMessageEvent(
      version, blink::TransferableMessage(),
      base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
        result_status = status;
        loop.Quit();
      }));
  loop.Run();

  if (GetParam()) {
    EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorDisallowed, result_status);
  } else {
    EXPECT_NE(blink::ServiceWorkerStatusCode::kErrorDisallowed, result_status);
  }

  ASSERT_EQ(1ul, test_browser_client.logs().size());
  EXPECT_EQ(GURL("https://www.example.com/"),
            test_browser_client.logs()[0].scope);
  EXPECT_EQ(GURL("https://www.example.com/sw.js"),
            test_browser_client.logs()[0].script_url);

  histogram_tester.ExpectUniqueSample(
      "ServiceWorker.MessageDispatch.ContextValidation",
      ServiceWorkerMessageDispatchContextValidationResult::kDisallowed, 1);

  SetBrowserClientForTesting(old_browser_client);
}

TEST_P(
    ServiceWorkerContainerHostContextValidationTest,
    DispatchExtendableMessageEvent_Client_ContentSettingsDisallowsServiceWorker) {
  scoped_refptr<ServiceWorkerVersion> version =
      base::MakeRefCounted<ServiceWorkerVersion>(
          registration1_.get(), GURL("https://www.example.com/sw.js"),
          blink::mojom::ScriptType::kClassic, 1 /* version_id */,
          mojo::PendingRemote<storage::mojom::ServiceWorkerLiveVersionRef>(),
          helper_->context()->AsWeakPtr(), std::nullopt, std::nullopt,
          PolicyContainerPolicies());
  registration1_->SetActiveVersion(version);

  CommittedServiceWorkerClient service_worker_client =
      PrepareServiceWorkerContainerHost(GURL("https://www.example.com/foo"));
  ServiceWorkerContainerHost& container_host =
      service_worker_client.container_host();

  DisallowServiceWorkerWithLogsContentBrowserClient test_browser_client;
  ContentBrowserClient* old_browser_client =
      SetBrowserClientForTesting(&test_browser_client);

  base::HistogramTester histogram_tester;
  blink::ServiceWorkerStatusCode result_status =
      blink::ServiceWorkerStatusCode::kOk;
  base::RunLoop loop;
  container_host.DispatchExtendableMessageEvent(
      version, blink::TransferableMessage(),
      base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
        result_status = status;
        loop.Quit();
      }));
  loop.Run();

  if (GetParam()) {
    EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorDisallowed, result_status);
  } else {
    EXPECT_NE(blink::ServiceWorkerStatusCode::kErrorDisallowed, result_status);
  }

  ASSERT_EQ(1ul, test_browser_client.logs().size());
  EXPECT_EQ(GURL("https://www.example.com/"),
            test_browser_client.logs()[0].scope);
  EXPECT_EQ(GURL("https://www.example.com/sw.js"),
            test_browser_client.logs()[0].script_url);
  EXPECT_EQ(url::Origin::Create(GURL("https://www.example.com")),
            test_browser_client.logs()[0].top_frame_origin);

  histogram_tester.ExpectUniqueSample(
      "ServiceWorker.MessageDispatch.ContextValidation",
      ServiceWorkerMessageDispatchContextValidationResult::kDisallowed, 1);

  SetBrowserClientForTesting(old_browser_client);
}

TEST_F(ServiceWorkerContainerHostTest, Register_HTTPS) {
  CommittedServiceWorkerClient service_worker_client =
      PrepareServiceWorkerContainerHost(GURL("https://www.example.com/foo"));

  EXPECT_EQ(blink::mojom::ServiceWorkerErrorType::kNone,
            Register(service_worker_client.host_remote().get(),
                     GURL("https://www.example.com/"),
                     GURL("https://www.example.com/bar")));
}

TEST_F(ServiceWorkerContainerHostTest, Register_NonSecureTransportLocalhost) {
  CommittedServiceWorkerClient service_worker_client =
      PrepareServiceWorkerContainerHost(GURL("http://127.0.0.3:81/foo"));

  EXPECT_EQ(blink::mojom::ServiceWorkerErrorType::kNone,
            Register(service_worker_client.host_remote().get(),
                     GURL("http://127.0.0.3:81/bar"),
                     GURL("http://127.0.0.3:81/baz")));
}

TEST_F(ServiceWorkerContainerHostTest, Register_InvalidScopeShouldFail) {
  CommittedServiceWorkerClient service_worker_client =
      PrepareServiceWorkerContainerHost(GURL("https://www.example.com/foo"));

  ASSERT_TRUE(bad_messages_.empty());
  Register(service_worker_client.host_remote().get(), GURL(""),
           GURL("https://www.example.com/bar/hoge.js"));
  EXPECT_EQ(1u, bad_messages_.size());
}

TEST_F(ServiceWorkerContainerHostTest, Register_InvalidScriptShouldFail) {
  CommittedServiceWorkerClient service_worker_client =
      PrepareServiceWorkerContainerHost(GURL("https://www.example.com/foo"));

  ASSERT_TRUE(bad_messages_.empty());
  Register(service_worker_client.host_remote().get(),
           GURL("https://www.example.com/bar/"), GURL(""));
  EXPECT_EQ(1u, bad_messages_.size());
}

TEST_F(ServiceWorkerContainerHostTest, Register_NonSecureOriginShouldFail) {
  CommittedServiceWorkerClient service_worker_client =
      PrepareServiceWorkerContainerHost(GURL("http://www.example.com/foo"));

  ASSERT_TRUE(bad_messages_.empty());
  Register(service_worker_client.host_remote().get(),
           GURL("http://www.example.com/"), GURL("http://www.example.com/bar"));
  EXPECT_EQ(1u, bad_messages_.size());
}

TEST_F(ServiceWorkerContainerHostTest, Register_CrossOriginShouldFail) {
  CommittedServiceWorkerClient service_worker_client =
      PrepareServiceWorkerContainerHost(GURL("https://www.example.com/foo"));

  ASSERT_TRUE(bad_messages_.empty());
  // Script has a different host
  Register(service_worker_client.host_remote().get(),
           GURL("https://www.example.com/"),
           GURL("https://foo.example.com/bar"));
  EXPECT_EQ(1u, bad_messages_.size());

  // Scope has a different host
  Register(service_worker_client.host_remote().get(),
           GURL("https://foo.example.com/"),
           GURL("https://www.example.com/bar"));
  EXPECT_EQ(2u, bad_messages_.size());

  // Script has a different port
  Register(service_worker_client.host_remote().get(),
           GURL("https://www.example.com/"),
           GURL("https://www.example.com:8080/bar"));
  EXPECT_EQ(3u, bad_messages_.size());

  // Scope has a different transport
  Register(service_worker_client.host_remote().get(),
           GURL("wss://www.example.com/"), GURL("https://www.example.com/bar"));
  EXPECT_EQ(4u, bad_messages_.size());

  // Script and scope have a different host but match each other
  Register(service_worker_client.host_remote().get(),
           GURL("https://foo.example.com/"),
           GURL("https://foo.example.com/bar"));
  EXPECT_EQ(5u, bad_messages_.size());

  // Script and scope URLs are invalid
  Register(service_worker_client.host_remote().get(), GURL(),
           GURL("h@ttps://@"));
  EXPECT_EQ(6u, bad_messages_.size());
}

TEST_F(ServiceWorkerContainerHostTest, Register_SandboxedDocumentRejected) {
  PolicyContainerPolicies policies;
  policies.sandbox_flags = network::mojom::WebSandboxFlags::kOrigin;
  CommittedServiceWorkerClient service_worker_client =
      PrepareServiceWorkerContainerHost(GURL("https://www.example.com/foo"),
                                        policies);

  EXPECT_TRUE(bad_messages_.empty());
  Register(service_worker_client.host_remote().get(),
           GURL("https://www.example.com/"),
           GURL("https://www.example.com/sw.js"));
  EXPECT_EQ(1u, bad_messages_.size());
}

TEST_F(ServiceWorkerContainerHostTest,
       Register_SandboxedDocumentWithAllowSameOrigin) {
  PolicyContainerPolicies policies;
  policies.sandbox_flags = network::mojom::WebSandboxFlags::kAutomaticFeatures;
  CommittedServiceWorkerClient service_worker_client =
      PrepareServiceWorkerContainerHost(GURL("https://www.example.com/foo"),
                                        policies);

  EXPECT_TRUE(bad_messages_.empty());
  Register(service_worker_client.host_remote().get(),
           GURL("https://www.example.com/"),
           GURL("https://www.example.com/sw.js"));
  EXPECT_TRUE(bad_messages_.empty());
}

TEST_F(ServiceWorkerContainerHostTest,
       GetRegistration_SandboxedDocumentRejected) {
  PolicyContainerPolicies policies;
  policies.sandbox_flags = network::mojom::WebSandboxFlags::kOrigin;
  CommittedServiceWorkerClient service_worker_client =
      PrepareServiceWorkerContainerHost(GURL("https://www.example.com/foo"),
                                        policies);

  EXPECT_TRUE(bad_messages_.empty());
  GetRegistration(service_worker_client.host_remote().get(),
                  GURL("https://www.example.com/"));
  EXPECT_EQ(1u, bad_messages_.size());
}

TEST_F(ServiceWorkerContainerHostTest,
       GetRegistrations_SandboxedDocumentRejected) {
  PolicyContainerPolicies policies;
  policies.sandbox_flags = network::mojom::WebSandboxFlags::kOrigin;
  CommittedServiceWorkerClient service_worker_client =
      PrepareServiceWorkerContainerHost(GURL("https://www.example.com/foo"),
                                        policies);

  EXPECT_TRUE(bad_messages_.empty());
  GetRegistrations(service_worker_client.host_remote().get());
  EXPECT_EQ(1u, bad_messages_.size());
}

TEST_F(ServiceWorkerContainerHostTest,
       GetRegistrationForReady_SandboxedDocumentRejected) {
  PolicyContainerPolicies policies;
  policies.sandbox_flags = network::mojom::WebSandboxFlags::kOrigin;
  CommittedServiceWorkerClient service_worker_client =
      PrepareServiceWorkerContainerHost(GURL("https://www.example.com/foo"),
                                        policies);

  EXPECT_TRUE(bad_messages_.empty());
  GetRegistrationForReady(service_worker_client.host_remote().get());
  EXPECT_EQ(1u, bad_messages_.size());
}

TEST_F(ServiceWorkerContainerHostTest,
       OnExecutionReady_SandboxedDocumentRejected) {
  PolicyContainerPolicies policies;
  policies.sandbox_flags = network::mojom::WebSandboxFlags::kOrigin;
  CommittedServiceWorkerClient service_worker_client =
      PrepareServiceWorkerContainerHost(GURL("https://www.example.com/foo"),
                                        policies);

  EXPECT_TRUE(bad_messages_.empty());
  service_worker_client.host_remote()->OnExecutionReady();
  service_worker_client.host_remote().FlushForTesting();
  EXPECT_EQ(1u, bad_messages_.size());
}

TEST_F(ServiceWorkerContainerHostTest,
       HintToUpdateServiceWorker_SandboxedDocumentRejected) {
  PolicyContainerPolicies policies;
  policies.sandbox_flags = network::mojom::WebSandboxFlags::kOrigin;
  CommittedServiceWorkerClient service_worker_client =
      PrepareServiceWorkerContainerHost(GURL("https://www.example.com/foo"),
                                        policies);

  EXPECT_TRUE(bad_messages_.empty());
  service_worker_client.host_remote()->HintToUpdateServiceWorker();
  service_worker_client.host_remote().FlushForTesting();
  EXPECT_EQ(1u, bad_messages_.size());
}

TEST_F(ServiceWorkerContainerHostTest,
       EnsureControllerServiceWorker_SandboxedDocumentRejected) {
  PolicyContainerPolicies policies;
  policies.sandbox_flags = network::mojom::WebSandboxFlags::kOrigin;
  CommittedServiceWorkerClient service_worker_client =
      PrepareServiceWorkerContainerHost(GURL("https://www.example.com/foo"),
                                        policies);

  EXPECT_TRUE(bad_messages_.empty());
  mojo::PendingRemote<blink::mojom::ControllerServiceWorker> remote;
  service_worker_client.host_remote()->EnsureControllerServiceWorker(
      remote.InitWithNewPipeAndPassReceiver(),
      blink::mojom::ControllerServiceWorkerPurpose::FETCH_SUB_RESOURCE);
  service_worker_client.host_remote().FlushForTesting();
  EXPECT_EQ(1u, bad_messages_.size());
}

TEST_F(ServiceWorkerContainerHostTest,
       EnsureFileAccess_SandboxedDocumentRejected) {
  PolicyContainerPolicies policies;
  policies.sandbox_flags = network::mojom::WebSandboxFlags::kOrigin;
  CommittedServiceWorkerClient service_worker_client =
      PrepareServiceWorkerContainerHost(GURL("https://www.example.com/foo"),
                                        policies);

  EXPECT_TRUE(bad_messages_.empty());
  base::RunLoop run_loop;
  service_worker_client.host_remote()->EnsureFileAccess({},
                                                        run_loop.QuitClosure());
  run_loop.Run();
  EXPECT_EQ(1u, bad_messages_.size());
}

TEST_F(ServiceWorkerContainerHostTest,
       CloneContainerHost_SandboxedDocumentRejected) {
  PolicyContainerPolicies policies;
  policies.sandbox_flags = network::mojom::WebSandboxFlags::kOrigin;
  CommittedServiceWorkerClient service_worker_client =
      PrepareServiceWorkerContainerHost(GURL("https://www.example.com/foo"),
                                        policies);

  EXPECT_TRUE(bad_messages_.empty());
  mojo::PendingRemote<blink::mojom::ServiceWorkerContainerHost> cloned_remote;
  service_worker_client.host_remote()->CloneContainerHost(
      cloned_remote.InitWithNewPipeAndPassReceiver());
  service_worker_client.host_remote().FlushForTesting();
  EXPECT_EQ(1u, bad_messages_.size());
}

TEST_F(ServiceWorkerContainerHostTest,
       IsEligibleForServiceWorkerController_SandboxedDocumentFalse) {
  PolicyContainerPolicies policies;
  policies.sandbox_flags = network::mojom::WebSandboxFlags::kOrigin;
  CommittedServiceWorkerClient service_worker_client =
      PrepareServiceWorkerContainerHost(GURL("https://www.example.com/foo"),
                                        policies);

  EXPECT_FALSE(service_worker_client->IsEligibleForServiceWorkerController());
}

TEST_F(ServiceWorkerContainerHostTest, SandboxedWorker_FeatureEnabledRejected) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      features::kServiceWorkerDropHandleForCSPSandboxedWorker);

  GURL url("https://www.example.com/worker.js");
  ScopedServiceWorkerClient client(
      helper_->context()
          ->service_worker_client_owner()
          .CreateServiceWorkerClientForWorker(
              helper_->mock_render_process_id(),
              ServiceWorkerClientInfo(blink::DedicatedWorkerToken())));
  client->UpdateUrls(
      url, url::Origin::Create(url),
      blink::StorageKey::CreateFirstParty(url::Origin::Create(url)));

  PolicyContainerPolicies policies;
  policies.sandbox_flags = network::mojom::WebSandboxFlags::kOrigin;
  CommittedServiceWorkerClient committed_client(std::move(client), policies);

  EXPECT_FALSE(committed_client->IsEligibleForServiceWorkerController());
  EXPECT_FALSE(committed_client->container_host()->HasValidSandboxFlags());
}

TEST_F(ServiceWorkerContainerHostTest, SandboxedWorker_FeatureDisabledAllowed) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kServiceWorkerDropHandleForCSPSandboxedWorker);

  GURL url("https://www.example.com/worker.js");
  ScopedServiceWorkerClient client(
      helper_->context()
          ->service_worker_client_owner()
          .CreateServiceWorkerClientForWorker(
              helper_->mock_render_process_id(),
              ServiceWorkerClientInfo(blink::DedicatedWorkerToken())));
  client->UpdateUrls(
      url, url::Origin::Create(url),
      blink::StorageKey::CreateFirstParty(url::Origin::Create(url)));

  PolicyContainerPolicies policies;
  policies.sandbox_flags = network::mojom::WebSandboxFlags::kOrigin;
  CommittedServiceWorkerClient committed_client(std::move(client), policies);

  EXPECT_TRUE(committed_client->IsEligibleForServiceWorkerController());
  EXPECT_TRUE(committed_client->container_host()->HasValidSandboxFlags());
}

TEST_F(ServiceWorkerContainerHostTest, Register_BadCharactersShouldFail) {
  CommittedServiceWorkerClient service_worker_client =
      PrepareServiceWorkerContainerHost(GURL("https://www.example.com"));

  ASSERT_TRUE(bad_messages_.empty());
  Register(service_worker_client.host_remote().get(),
           GURL("https://www.example.com/%2f"),
           GURL("https://www.example.com/"));
  EXPECT_EQ(1u, bad_messages_.size());

  Register(service_worker_client.host_remote().get(),
           GURL("https://www.example.com/%2F"),
           GURL("https://www.example.com/"));
  EXPECT_EQ(2u, bad_messages_.size());

  Register(service_worker_client.host_remote().get(),
           GURL("https://www.example.com/"),
           GURL("https://www.example.com/%2f"));
  EXPECT_EQ(3u, bad_messages_.size());

  Register(service_worker_client.host_remote().get(),
           GURL("https://www.example.com/%5c"),
           GURL("https://www.example.com/"));
  EXPECT_EQ(4u, bad_messages_.size());

  Register(service_worker_client.host_remote().get(),
           GURL("https://www.example.com/"),
           GURL("https://www.example.com/%5c"));
  EXPECT_EQ(5u, bad_messages_.size());

  Register(service_worker_client.host_remote().get(),
           GURL("https://www.example.com/"),
           GURL("https://www.example.com/%5C"));
  EXPECT_EQ(6u, bad_messages_.size());
}

TEST_F(ServiceWorkerContainerHostTest, Register_FileSystemDocumentShouldFail) {
  CommittedServiceWorkerClient service_worker_client =
      PrepareServiceWorkerContainerHost(
          GURL("filesystem:https://www.example.com/temporary/a"));

  ASSERT_TRUE(bad_messages_.empty());
  Register(service_worker_client.host_remote().get(),
           GURL("filesystem:https://www.example.com/temporary/"),
           GURL("https://www.example.com/temporary/bar"));
  EXPECT_EQ(1u, bad_messages_.size());

  Register(service_worker_client.host_remote().get(),
           GURL("https://www.example.com/temporary/"),
           GURL("filesystem:https://www.example.com/temporary/bar"));
  EXPECT_EQ(2u, bad_messages_.size());

  Register(service_worker_client.host_remote().get(),
           GURL("filesystem:https://www.example.com/temporary/"),
           GURL("filesystem:https://www.example.com/temporary/bar"));
  EXPECT_EQ(3u, bad_messages_.size());
}

TEST_F(ServiceWorkerContainerHostTest,
       Register_FileSystemScriptOrScopeShouldFail) {
  CommittedServiceWorkerClient service_worker_client =
      PrepareServiceWorkerContainerHost(
          GURL("https://www.example.com/temporary/"));

  ASSERT_TRUE(bad_messages_.empty());
  Register(service_worker_client.host_remote().get(),
           GURL("filesystem:https://www.example.com/temporary/"),
           GURL("https://www.example.com/temporary/bar"));
  EXPECT_EQ(1u, bad_messages_.size());

  Register(service_worker_client.host_remote().get(),
           GURL("https://www.example.com/temporary/"),
           GURL("filesystem:https://www.example.com/temporary/bar"));
  EXPECT_EQ(2u, bad_messages_.size());

  Register(service_worker_client.host_remote().get(),
           GURL("filesystem:https://www.example.com/temporary/"),
           GURL("filesystem:https://www.example.com/temporary/bar"));
  EXPECT_EQ(3u, bad_messages_.size());
}

// Test that chrome:// service workers are natively disallowed.
TEST_F(ServiceWorkerContainerHostTest, Register_ChromeRegistrationShouldFail) {
  CommittedServiceWorkerClient service_worker_client =
      PrepareServiceWorkerContainerHost(GURL("chrome://testwebui/"));

  ASSERT_TRUE(bad_messages_.empty());
  Register(service_worker_client.host_remote().get(),
           GURL("chrome://testwebui/"), GURL("chrome://testwebui/sw.js"));

  // Registration should trigger a bad message since the scheme is unsupported.
  EXPECT_EQ(1u, bad_messages_.size());
}

// Test that chrome-untrusted:// service workers are natively disallowed.
TEST_F(ServiceWorkerContainerHostTest,
       Register_ChromeUntrustedRegistrationShouldFail) {
  CommittedServiceWorkerClient service_worker_client =
      PrepareServiceWorkerContainerHost(GURL("chrome-untrusted://testwebui/"));

  ASSERT_TRUE(bad_messages_.empty());
  Register(service_worker_client.host_remote().get(),
           GURL("chrome-untrusted://testwebui/"),
           GURL("chrome-untrusted://testwebui/sw.js"));

  // Registration should trigger a bad message since the scheme is unsupported.
  EXPECT_EQ(1u, bad_messages_.size());
}

TEST_F(ServiceWorkerContainerHostTest, EarlyContextDeletion) {
  CommittedServiceWorkerClient service_worker_client =
      PrepareServiceWorkerContainerHost(GURL("https://www.example.com/foo"));

  helper_->ShutdownContext();

  // Let the shutdown reach the simulated IO thread.
  base::RunLoop().RunUntilIdle();

  // Because ServiceWorkerContextCore owns ServiceWorkerClient, our
  // ServiceWorkerClient instance has destroyed.
  EXPECT_FALSE(service_worker_client.host_remote().is_connected());
}

TEST_F(ServiceWorkerContainerHostTest, GetRegistration_Success) {
  CommittedServiceWorkerClient service_worker_client =
      PrepareServiceWorkerContainerHost(GURL("https://www.example.com/foo"));

  const GURL kScope("https://www.example.com/");
  EXPECT_EQ(blink::mojom::ServiceWorkerErrorType::kNone,
            Register(service_worker_client.host_remote().get(), kScope,
                     GURL("https://www.example.com/sw.js")));
  blink::mojom::ServiceWorkerRegistrationObjectInfoPtr info;
  EXPECT_EQ(blink::mojom::ServiceWorkerErrorType::kNone,
            GetRegistration(service_worker_client.host_remote().get(), kScope,
                            &info));
  ASSERT_TRUE(info);
  EXPECT_EQ(kScope, info->scope);
}

TEST_F(ServiceWorkerContainerHostTest,
       GetRegistration_NotFoundShouldReturnNull) {
  CommittedServiceWorkerClient service_worker_client =
      PrepareServiceWorkerContainerHost(GURL("https://www.example.com/foo"));

  blink::mojom::ServiceWorkerRegistrationObjectInfoPtr info;
  EXPECT_EQ(blink::mojom::ServiceWorkerErrorType::kNone,
            GetRegistration(service_worker_client.host_remote().get(),
                            GURL("https://www.example.com/"), &info));
  EXPECT_FALSE(info);
}

TEST_F(ServiceWorkerContainerHostTest, GetRegistration_CrossOriginShouldFail) {
  CommittedServiceWorkerClient service_worker_client =
      PrepareServiceWorkerContainerHost(GURL("https://www.example.com/foo"));

  ASSERT_TRUE(bad_messages_.empty());
  GetRegistration(service_worker_client.host_remote().get(),
                  GURL("https://foo.example.com/"));
  EXPECT_EQ(1u, bad_messages_.size());
}

TEST_F(ServiceWorkerContainerHostTest, GetRegistration_InvalidScopeShouldFail) {
  CommittedServiceWorkerClient service_worker_client =
      PrepareServiceWorkerContainerHost(GURL("https://www.example.com/foo"));

  ASSERT_TRUE(bad_messages_.empty());
  GetRegistration(service_worker_client.host_remote().get(), GURL(""));
  EXPECT_EQ(1u, bad_messages_.size());
}

TEST_F(ServiceWorkerContainerHostTest,
       GetRegistration_NonSecureOriginShouldFail) {
  CommittedServiceWorkerClient service_worker_client =
      PrepareServiceWorkerContainerHost(GURL("http://www.example.com/foo"));

  ASSERT_TRUE(bad_messages_.empty());
  GetRegistration(service_worker_client.host_remote().get(),
                  GURL("http://www.example.com/"));
  EXPECT_EQ(1u, bad_messages_.size());
}

TEST_F(ServiceWorkerContainerHostTest, GetRegistrations_SecureOrigin) {
  CommittedServiceWorkerClient service_worker_client =
      PrepareServiceWorkerContainerHost(GURL("https://www.example.com/foo"));

  EXPECT_EQ(blink::mojom::ServiceWorkerErrorType::kNone,
            GetRegistrations(service_worker_client.host_remote().get()));
}

TEST_F(ServiceWorkerContainerHostTest,
       GetRegistrations_NonSecureOriginShouldFail) {
  CommittedServiceWorkerClient service_worker_client =
      PrepareServiceWorkerContainerHost(GURL("http://www.example.com/foo"));

  ASSERT_TRUE(bad_messages_.empty());
  GetRegistrations(service_worker_client.host_remote().get());
  EXPECT_EQ(1u, bad_messages_.size());
}

class ServiceWorkerContainerHostTestByClientType
    : public ServiceWorkerContainerHostTest,
      public testing::WithParamInterface<ClientType> {
 public:
  ServiceWorkerContainerHostTestByClientType() = default;

  ScopedServiceWorkerClient CreateClient() {
    switch (GetParam()) {
      case ClientType::kWindow:
        return CreateServiceWorkerClient(context_.get());
      case ClientType::kDedicatedWorker:
        return ScopedServiceWorkerClient(
            helper_->context()
                ->service_worker_client_owner()
                .CreateServiceWorkerClientForWorker(
                    helper_->mock_render_process_id(),
                    ServiceWorkerClientInfo(blink::DedicatedWorkerToken())));
      case ClientType::kSharedWorker:
        return ScopedServiceWorkerClient(
            helper_->context()
                ->service_worker_client_owner()
                .CreateServiceWorkerClientForWorker(
                    helper_->mock_render_process_id(),
                    ServiceWorkerClientInfo(blink::SharedWorkerToken())));
    }
  }

  CommittedServiceWorkerClient CommitClient(
      ScopedServiceWorkerClient service_worker_client) {
    switch (GetParam()) {
      case ClientType::kWindow:
        return FinishNavigation(std::move(service_worker_client));
      case ClientType::kDedicatedWorker:
      case ClientType::kSharedWorker:
        return CommittedServiceWorkerClient(std::move(service_worker_client));
    }
  }

  blink::mojom::ServiceWorkerContainerInfoForClientPtr CommitResponseAndRelease(
      ScopedServiceWorkerClient& service_worker_client) {
    switch (GetParam()) {
      case ClientType::kWindow: {
        mojo::PendingReceiver<network::mojom::CrossOriginEmbedderPolicyReporter>
            coep_reporter;
        mojo::PendingReceiver<network::mojom::DocumentIsolationPolicyReporter>
            dip_reporter;
        return std::get<0>(service_worker_client.CommitResponseAndRelease(
            GlobalRenderFrameHostId(helper_->mock_render_process_id(),
                                    /*route_id=*/1),
            PolicyContainerPolicies(),
            coep_reporter.InitWithNewPipeAndPassRemote(),
            dip_reporter.InitWithNewPipeAndPassRemote(),
            ukm::kInvalidSourceId));
      }
      case ClientType::kDedicatedWorker:
      case ClientType::kSharedWorker:
        return std::get<0>(service_worker_client.CommitResponseAndRelease(
            /*rfh_id=*/std::nullopt, PolicyContainerPolicies(),
            /*coep_reporter=*/{}, /*dip_reporter=*/{}, ukm::kInvalidSourceId));
    }
  }

  void SetExecutionReady(
      CommittedServiceWorkerClient& committed_service_worker_client) {
    switch (GetParam()) {
      case ClientType::kWindow: {
        base::RunLoop run_loop;
        committed_service_worker_client->AddExecutionReadyCallback(
            run_loop.QuitClosure());
        committed_service_worker_client.host_remote()->OnExecutionReady();
        run_loop.Run();
      } break;
      case ClientType::kDedicatedWorker:
      case ClientType::kSharedWorker:
        committed_service_worker_client->SetExecutionReady();
        break;
    }
  }
};

// Test that a "reserved" (i.e., not execution ready) client is not included
// when iterating over client container hosts. If it were, it'd be undesirably
// exposed via the Clients API.
TEST_P(ServiceWorkerContainerHostTestByClientType,
       ReservedClientsAreNotExposedToClientsApi) {
  GURL url("https://www.example.com/");

  ScopedServiceWorkerClient service_worker_client = CreateClient();
  service_worker_client->UpdateUrls(
      url, url::Origin::Create(url),
      blink::StorageKey::CreateFirstParty(url::Origin::Create(url)));
  EXPECT_FALSE(CanFindServiceWorkerClient(service_worker_client.get()));

  CommittedServiceWorkerClient committed_service_worker_client =
      CommitClient(std::move(service_worker_client));
  EXPECT_FALSE(
      CanFindServiceWorkerClient(committed_service_worker_client.get()));

  SetExecutionReady(committed_service_worker_client);
  EXPECT_TRUE(
      CanFindServiceWorkerClient(committed_service_worker_client.get()));
}

// Tests the client phase transitions.
TEST_P(ServiceWorkerContainerHostTestByClientType, ClientPhaseTransition) {
  GURL url("https://www.example.com/");

  ScopedServiceWorkerClient service_worker_client = CreateClient();
  EXPECT_FALSE(service_worker_client->is_response_committed());
  EXPECT_FALSE(service_worker_client->is_execution_ready());

  service_worker_client->UpdateUrls(
      url, url::Origin::Create(url),
      blink::StorageKey::CreateFirstParty(url::Origin::Create(url)));

  CommittedServiceWorkerClient committed_service_worker_client =
      CommitClient(std::move(service_worker_client));
  EXPECT_TRUE(committed_service_worker_client->is_response_committed());
  EXPECT_FALSE(committed_service_worker_client->is_execution_ready());

  SetExecutionReady(committed_service_worker_client);
  EXPECT_TRUE(committed_service_worker_client->is_response_committed());
  EXPECT_TRUE(committed_service_worker_client->is_execution_ready());
}

TEST_P(ServiceWorkerContainerHostTestByClientType,
       LifetimeScopedClientReleased) {
  base::WeakPtr<ServiceWorkerClient> weak_service_worker_client;

  {
    blink::mojom::ServiceWorkerContainerInfoForClientPtr container_info;

    {
      ScopedServiceWorkerClient service_worker_client = CreateClient();
      EXPECT_TRUE(service_worker_client.get());
      weak_service_worker_client = service_worker_client.AsWeakPtr();

      container_info = CommitResponseAndRelease(service_worker_client);
      // The keep-alive control is moved out to `container_info`. Because
      // `container_info` is still alive, the `ServiceWorkerClient` should be
      // also alive.
      EXPECT_TRUE(service_worker_client.get());
      base::RunLoop().RunUntilIdle();
      EXPECT_TRUE(service_worker_client.get());
    }

    // Destroying already-released `ScopedServiceWorkerClient` is no-op.
    EXPECT_TRUE(weak_service_worker_client.get());
    base::RunLoop().RunUntilIdle();
    EXPECT_TRUE(weak_service_worker_client.get());
  }

  // `container_info` is destroyed. The `ServiceWorkerClient` is still alive
  // because it will be destroyed asynchronously.
  EXPECT_TRUE(weak_service_worker_client.get());

  base::RunLoop().RunUntilIdle();
  // Destroyed asynchronously.
  EXPECT_FALSE(weak_service_worker_client.get());
}

TEST_P(ServiceWorkerContainerHostTestByClientType,
       LifetimeScopedClientDestroyed) {
  base::WeakPtr<ServiceWorkerClient> weak_service_worker_client;

  {
    ScopedServiceWorkerClient service_worker_client = CreateClient();
    weak_service_worker_client = service_worker_client.AsWeakPtr();
    EXPECT_TRUE(service_worker_client.get());
  }

  // `ScopedServiceWorkerClient` is destroyed.
  // The `ServiceWorkerClient` is destroyed synchronously.
  EXPECT_FALSE(weak_service_worker_client.get());
}

TEST_P(ServiceWorkerContainerHostTestByClientType,
       LifetimeCommittedClientDestroyed) {
  ScopedServiceWorkerClient service_worker_client = CreateClient();
  base::WeakPtr<ServiceWorkerClient> weak_service_worker_client;

  {
    CommittedServiceWorkerClient committed_service_worker_client =
        CommitClient(std::move(service_worker_client));
    weak_service_worker_client = committed_service_worker_client.AsWeakPtr();

    EXPECT_TRUE(committed_service_worker_client.get());
    base::RunLoop().RunUntilIdle();
    EXPECT_TRUE(committed_service_worker_client.get());
  }

  // The `ServiceWorkerClient` is still alive because it will be destroyed
  // asynchronously.
  EXPECT_TRUE(weak_service_worker_client.get());

  base::RunLoop().RunUntilIdle();
  // Destroyed asynchronously.
  EXPECT_FALSE(weak_service_worker_client.get());
}

TEST_P(ServiceWorkerContainerHostTestByClientType,
       LifetimeCommittedClientReset) {
  ScopedServiceWorkerClient service_worker_client = CreateClient();

  // The keep-alive control is moved out to `committed_service_worker_client`.
  // Because `committed_service_worker_client` is still alive, the
  // `ServiceWorkerClient` should be also alive.
  CommittedServiceWorkerClient committed_service_worker_client =
      CommitClient(std::move(service_worker_client));
  EXPECT_TRUE(committed_service_worker_client.get());
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(committed_service_worker_client.get());

  // The mojo pipe is closed. The `ServiceWorkerClient` is still alive because
  // it will be destroyed asynchronously.
  committed_service_worker_client.host_remote().reset();
  EXPECT_TRUE(committed_service_worker_client.get());

  base::RunLoop().RunUntilIdle();
  // The `ServiceWorkerClient` is destroyed asynchronously.
  EXPECT_FALSE(committed_service_worker_client.get());
}

TEST_P(ServiceWorkerContainerHostTestByClientType, LifetimeContextDestroyed) {
  {
    ScopedServiceWorkerClient service_worker_client = CreateClient();
    ScopedServiceWorkerClient service_worker_client2 = CreateClient();
    ScopedServiceWorkerClient service_worker_client3 = CreateClient();
    blink::mojom::ServiceWorkerContainerInfoForClientPtr container_info =
        CommitResponseAndRelease(service_worker_client);

    CommittedServiceWorkerClient service_worker_client4 =
        CommitClient(CreateClient());
    CommittedServiceWorkerClient service_worker_client5 =
        CommitClient(CreateClient());

    EXPECT_TRUE(service_worker_client.get());
    EXPECT_TRUE(service_worker_client2.get());
    EXPECT_TRUE(service_worker_client3.get());
    EXPECT_TRUE(service_worker_client4.get());
    EXPECT_TRUE(service_worker_client5.get());

    // Destroy `ServiceWorkerContextCore`.
    helper_->ShutdownContext();

    // `ServiceWorkerClient`s are destroyed because it is owned by
    // `ServiceWorkerContextCore`, even if we still have non-released
    // `ScopedServiceWorkerClient`s.
    EXPECT_FALSE(service_worker_client.get());
    EXPECT_FALSE(service_worker_client2.get());
    EXPECT_FALSE(service_worker_client3.get());
    EXPECT_FALSE(service_worker_client4.get());
    EXPECT_FALSE(service_worker_client5.get());

    // Releasing and destroying `ScopedServiceWorkerClient`s after context
    // destruction are no-op and doesn't crash.
    std::ignore = CommitResponseAndRelease(service_worker_client2);
    service_worker_client4.host_remote().reset();
    base::RunLoop().RunUntilIdle();
  }
  base::RunLoop().RunUntilIdle();
}

INSTANTIATE_TEST_SUITE_P(All,
                         ServiceWorkerContainerHostTestByClientType,
                         testing::Values(ClientType::kWindow,
                                         ClientType::kDedicatedWorker,
                                         ClientType::kSharedWorker));

// Run tests with BackForwardCache.
class ServiceWorkerContainerHostTestWithBackForwardCache
    : public ServiceWorkerContainerHostTest {
 public:
  ServiceWorkerContainerHostTestWithBackForwardCache() {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        GetDefaultEnabledBackForwardCacheFeaturesForTesting(
            /*ignore_outstanding_network_request=*/false),
        GetDefaultDisabledBackForwardCacheFeaturesForTesting());
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Test that a client in BackForwardCache is not included
// when iterating over client container hosts. If it were, it'd be undesirably
// exposed via the Clients API.
void ServiceWorkerContainerHostTest::TestBackForwardCachedClientsAreNotExposed(
    const GURL& url) {
  std::unique_ptr<ServiceWorkerHost> worker_host;
  {
    // Create an active version.
    scoped_refptr<ServiceWorkerVersion> version =
        base::MakeRefCounted<ServiceWorkerVersion>(
            registration1_.get(), url, blink::mojom::ScriptType::kClassic,
            1 /* version_id */,
            mojo::PendingRemote<storage::mojom::ServiceWorkerLiveVersionRef>(),
            helper_->context()->AsWeakPtr(), std::nullopt, std::nullopt,
            PolicyContainerPolicies());
    registration1_->SetActiveVersion(version);

    worker_host = CreateServiceWorkerHost(
        helper_->mock_render_process_id(), true /* is_parent_frame_secure */,
        *version, helper_->context()->AsWeakPtr());
    ASSERT_TRUE(worker_host);
  }
  {
    CommittedServiceWorkerClient service_worker_client =
        PrepareServiceWorkerContainerHost(GURL("https://www.example.com/page"));
    EXPECT_FALSE(CanFindServiceWorkerClient(service_worker_client.get()));

    base::RunLoop run_loop;
    service_worker_client->AddExecutionReadyCallback(run_loop.QuitClosure());
    service_worker_client.host_remote()->OnExecutionReady();
    run_loop.Run();
    EXPECT_TRUE(CanFindServiceWorkerClient(service_worker_client.get()));
    service_worker_client->EnterBackForwardCacheForTesting();
    EXPECT_FALSE(CanFindServiceWorkerClient(service_worker_client.get()));
    service_worker_client->LeaveBackForwardCacheForTesting();
    EXPECT_TRUE(CanFindServiceWorkerClient(service_worker_client.get()));
  }
}

TEST_F(ServiceWorkerContainerHostTestWithBackForwardCache,
       SkipBackForwardCachedServiceWorker) {
  ASSERT_TRUE(IsBackForwardCacheEnabled());

  TestBackForwardCachedClientsAreNotExposed(
      GURL("https://www.example.com/sw.js"));
}

class TestServiceWorkerContextCoreObserver
    : public ServiceWorkerContextCoreObserver {
 public:
  explicit TestServiceWorkerContextCoreObserver(
      ServiceWorkerContextWrapper* wrapper) {
    observation_.Observe(wrapper);
  }

  void OnControlleeAdded(int64_t version_id,
                         const std::string& uuid,
                         const ServiceWorkerClientInfo& info) override {
    ++on_controllee_added_count_;
  }
  void OnControlleeRemoved(int64_t version_id,
                           const std::string& uuid) override {
    ++on_controllee_removed_count_;
  }
  void OnControlleeNavigationCommitted(
      int64_t version_id,
      const std::string& uuid,
      GlobalRenderFrameHostId render_frame_host_id) override {
    ++on_controllee_navigation_committed_count_;
  }

  int on_controllee_added_count() const { return on_controllee_added_count_; }
  int on_controllee_removed_count() const {
    return on_controllee_removed_count_;
  }
  int on_controllee_navigation_committed_count() const {
    return on_controllee_navigation_committed_count_;
  }

 private:
  int on_controllee_added_count_ = 0;
  int on_controllee_removed_count_ = 0;
  int on_controllee_navigation_committed_count_ = 0;

  base::ScopedObservation<ServiceWorkerContextWrapper,
                          ServiceWorkerContextCoreObserver>
      observation_{this};
};

TEST_F(ServiceWorkerContainerHostTestWithBackForwardCache, ControlleeEvents) {
  TestServiceWorkerContextCoreObserver observer(helper_->context_wrapper());

  ScopedServiceWorkerClient service_worker_client = CreateServiceWorkerClient(
      context_.get(), GURL("https://www.example.com/"));

  // Create an active version and then start the navigation.
  scoped_refptr<ServiceWorkerVersion> version = new ServiceWorkerVersion(
      registration1_.get(), GURL("https://www.example.com/sw.js"),
      blink::mojom::ScriptType::kClassic, 1 /* version_id */,
      mojo::PendingRemote<storage::mojom::ServiceWorkerLiveVersionRef>(),
      helper_->context()->AsWeakPtr(), std::nullopt, std::nullopt,
      PolicyContainerPolicies());
  version->set_fetch_handler_type(
      ServiceWorkerVersion::FetchHandlerType::kNotSkippable);
  version->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration1_->SetActiveVersion(version);

  // Finish the navigation.
  CommittedServiceWorkerClient committed_service_worker_client =
      FinishNavigation(std::move(service_worker_client));
  auto container = std::make_unique<MockServiceWorkerContainer>(
      committed_service_worker_client.TakeClientReceiver());

  committed_service_worker_client->SetControllerRegistration(
      registration1_, false /* notify_controllerchange */);
  committed_service_worker_client.host_remote()->OnExecutionReady();
  base::RunLoop().RunUntilIdle();

  EXPECT_EQ(observer.on_controllee_added_count(), 1);
  EXPECT_EQ(observer.on_controllee_navigation_committed_count(), 0);
  EXPECT_EQ(observer.on_controllee_removed_count(), 0);

  // The navigation commit ending should send the
  // OnControlleeNavigationCommitted() notification.
  committed_service_worker_client->OnEndNavigationCommit();
  base::RunLoop().RunUntilIdle();

  EXPECT_EQ(observer.on_controllee_added_count(), 1);
  EXPECT_EQ(observer.on_controllee_navigation_committed_count(), 1);
  EXPECT_EQ(observer.on_controllee_removed_count(), 0);

  version->MoveControlleeToBackForwardCacheMap(
      committed_service_worker_client->client_uuid());
  base::RunLoop().RunUntilIdle();

  EXPECT_EQ(observer.on_controllee_added_count(), 1);
  EXPECT_EQ(observer.on_controllee_navigation_committed_count(), 1);
  EXPECT_EQ(observer.on_controllee_removed_count(), 1);

  version->RestoreControlleeFromBackForwardCacheMap(
      committed_service_worker_client->client_uuid());
  base::RunLoop().RunUntilIdle();

  EXPECT_EQ(observer.on_controllee_added_count(), 2);
  EXPECT_EQ(observer.on_controllee_navigation_committed_count(), 2);
  EXPECT_EQ(observer.on_controllee_removed_count(), 1);
}

// A service worker can hold a client that another service worker controls:
// clients.matchAll({includeUncontrolled: true}) returns one, and so does
// `event.source` when the page posts to a worker other than its controller.
// When the worker posts back after the page entered the back/forward cache,
// the page is in its controller's bfcache map, not in the sender's. Evicting
// it through the sender CHECK-failed in RemoveControlleeFromBackForwardCacheMap
// and took down the browser process (crbug.com/341322515).
TEST_F(ServiceWorkerContainerHostTestWithBackForwardCache,
       PostMessageFromNonControllerToBackForwardCachedClient) {
  ScopedServiceWorkerClient service_worker_client = CreateServiceWorkerClient(
      context_.get(), GURL("https://www.example.com/"));

  // The service worker that controls the page.
  scoped_refptr<ServiceWorkerVersion> controller =
      base::MakeRefCounted<ServiceWorkerVersion>(
          registration1_.get(), GURL("https://www.example.com/sw.js"),
          blink::mojom::ScriptType::kClassic, 1 /* version_id */,
          mojo::PendingRemote<storage::mojom::ServiceWorkerLiveVersionRef>(),
          helper_->context()->AsWeakPtr(), std::nullopt, std::nullopt,
          PolicyContainerPolicies());
  controller->set_fetch_handler_type(
      ServiceWorkerVersion::FetchHandlerType::kNotSkippable);
  controller->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration1_->SetActiveVersion(controller);

  // A service worker of the same origin with another scope.
  scoped_refptr<ServiceWorkerVersion> sender =
      base::MakeRefCounted<ServiceWorkerVersion>(
          registration2_.get(), GURL("https://www.example.com/sw.js"),
          blink::mojom::ScriptType::kClassic, 2 /* version_id */,
          mojo::PendingRemote<storage::mojom::ServiceWorkerLiveVersionRef>(),
          helper_->context()->AsWeakPtr(), std::nullopt, std::nullopt,
          PolicyContainerPolicies());
  sender->set_fetch_handler_type(
      ServiceWorkerVersion::FetchHandlerType::kNotSkippable);
  sender->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration2_->SetActiveVersion(sender);

  base::RunLoop client_destroyed;
  {
    CommittedServiceWorkerClient committed_service_worker_client =
        FinishNavigation(std::move(service_worker_client));
    auto container = std::make_unique<MockServiceWorkerContainer>(
        committed_service_worker_client.TakeClientReceiver());
    committed_service_worker_client->SetControllerRegistration(
        registration1_, false /* notify_controllerchange */);
    committed_service_worker_client.host_remote()->OnExecutionReady();
    base::RunLoop().RunUntilIdle();
    ASSERT_EQ(controller.get(), committed_service_worker_client->controller());
    const std::string client_uuid =
        committed_service_worker_client->client_uuid();

    committed_service_worker_client->OnEnterBackForwardCache();
    ASSERT_TRUE(controller->BFCacheContainsControllee(client_uuid));

    // The page is evicted and leaves its controller's bfcache map.
    PostMessageFromServiceWorker(*sender, client_uuid);
    EXPECT_FALSE(committed_service_worker_client->IsInBackForwardCache());
    EXPECT_FALSE(controller->BFCacheContainsControllee(client_uuid));

    committed_service_worker_client->SetDestructionCallbackForTesting(
        client_destroyed.QuitClosure());
  }
  // Destroying the evicted page un-controls it from `controller`, which
  // CHECKs that `controller` is the one that recorded the eviction.
  client_destroyed.Run();
}

// A service worker can also hold a client that no service worker controls,
// via clients.matchAll({includeUncontrolled: true}). When it posts to the
// client in the back/forward cache, the client is evicted without being
// recorded in the sender, since no controller will Uncontrol() it later.
TEST_F(ServiceWorkerContainerHostTestWithBackForwardCache,
       PostMessageToUncontrolledBackForwardCachedClient) {
  ScopedServiceWorkerClient service_worker_client = CreateServiceWorkerClient(
      context_.get(), GURL("https://www.example.com/"));

  scoped_refptr<ServiceWorkerVersion> sender =
      base::MakeRefCounted<ServiceWorkerVersion>(
          registration1_.get(), GURL("https://www.example.com/sw.js"),
          blink::mojom::ScriptType::kClassic, 1 /* version_id */,
          mojo::PendingRemote<storage::mojom::ServiceWorkerLiveVersionRef>(),
          helper_->context()->AsWeakPtr(), std::nullopt, std::nullopt,
          PolicyContainerPolicies());
  sender->set_fetch_handler_type(
      ServiceWorkerVersion::FetchHandlerType::kNotSkippable);
  sender->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration1_->SetActiveVersion(sender);

  CommittedServiceWorkerClient committed_service_worker_client =
      FinishNavigation(std::move(service_worker_client));
  auto container = std::make_unique<MockServiceWorkerContainer>(
      committed_service_worker_client.TakeClientReceiver());
  committed_service_worker_client.host_remote()->OnExecutionReady();
  base::RunLoop().RunUntilIdle();
  ASSERT_FALSE(committed_service_worker_client->controller());
  const std::string client_uuid =
      committed_service_worker_client->client_uuid();

  committed_service_worker_client->OnEnterBackForwardCache();
  ASSERT_TRUE(committed_service_worker_client->IsInBackForwardCache());

  PostMessageFromServiceWorker(*sender, client_uuid);
  EXPECT_FALSE(committed_service_worker_client->IsInBackForwardCache());
  EXPECT_FALSE(IsControlleeToBeEvicted(*sender, client_uuid));
}

// Tests that the service worker involved with a navigation (via
// AddServiceWorkerToUpdate) is updated when the host for the navigation is
// destroyed.
TEST_F(ServiceWorkerContainerHostTest, UpdateServiceWorkerOnDestruction) {
  scoped_refptr<ServiceWorkerVersion> version1;
  scoped_refptr<ServiceWorkerVersion> version2;

  {
    // Make a window.
    ScopedServiceWorkerClient service_worker_client = CreateServiceWorkerClient(
        context_.get(), GURL("https://www.example.com/example.html"));

    // Make an active version.
    version1 = base::MakeRefCounted<ServiceWorkerVersion>(
        registration1_.get(), GURL("https://www.example.com/sw.js"),
        blink::mojom::ScriptType::kClassic, 1 /* version_id */,
        mojo::PendingRemote<storage::mojom::ServiceWorkerLiveVersionRef>(),
        helper_->context()->AsWeakPtr(), std::nullopt, std::nullopt,
        PolicyContainerPolicies());
    version1->set_fetch_handler_type(
        ServiceWorkerVersion::FetchHandlerType::kNotSkippable);
    version1->SetStatus(ServiceWorkerVersion::ACTIVATED);
    registration1_->SetActiveVersion(version1);

    version2 = base::MakeRefCounted<ServiceWorkerVersion>(
        registration2_.get(), GURL("https://www.example.com/sw.js"),
        blink::mojom::ScriptType::kClassic, 2 /* version_id */,
        mojo::PendingRemote<storage::mojom::ServiceWorkerLiveVersionRef>(),
        helper_->context()->AsWeakPtr(), std::nullopt, std::nullopt,
        PolicyContainerPolicies());
    version2->set_fetch_handler_type(
        ServiceWorkerVersion::FetchHandlerType::kNotSkippable);
    version2->SetStatus(ServiceWorkerVersion::ACTIVATED);
    registration2_->SetActiveVersion(version1);

    service_worker_client->AddServiceWorkerToUpdate(version1);
    service_worker_client->AddServiceWorkerToUpdate(version2);
    ExpectUpdateIsNotScheduled(version1.get());
    ExpectUpdateIsNotScheduled(version2.get());

    // Destroy `service_worker_client` by scoping out.
  }
  base::RunLoop().RunUntilIdle();

  // The container host's destructor should have scheduled the update.
  ExpectUpdateIsScheduled(version1.get());
  ExpectUpdateIsScheduled(version2.get());
}

// Tests that the service worker involved with a navigation is updated when the
// host receives a HintToUpdateServiceWorker message.
TEST_F(ServiceWorkerContainerHostTest, HintToUpdateServiceWorker) {
  // Make an active version.
  auto version1 = base::MakeRefCounted<ServiceWorkerVersion>(
      registration1_.get(), GURL("https://www.example.com/sw.js"),
      blink::mojom::ScriptType::kClassic, 1 /* version_id */,
      mojo::PendingRemote<storage::mojom::ServiceWorkerLiveVersionRef>(),
      helper_->context()->AsWeakPtr(), std::nullopt, std::nullopt,
      PolicyContainerPolicies());
  version1->set_fetch_handler_type(
      ServiceWorkerVersion::FetchHandlerType::kNotSkippable);
  version1->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration1_->SetActiveVersion(version1);

  // Make a window.
  CommittedServiceWorkerClient service_worker_client =
      PrepareServiceWorkerContainerHost(
          GURL("https://www.example.com/example.html"));

  // Mark the service worker as needing update. Update should not be scheduled
  // yet.
  service_worker_client->AddServiceWorkerToUpdate(version1);
  ExpectUpdateIsNotScheduled(version1.get());
  EXPECT_TRUE(HasVersionToUpdate(service_worker_client.get()));

  // Send the hint from the renderer. Update should be scheduled.
  service_worker_client.host_remote()->HintToUpdateServiceWorker();
  base::RunLoop().RunUntilIdle();
  ExpectUpdateIsScheduled(version1.get());
  EXPECT_FALSE(HasVersionToUpdate(service_worker_client.get()));
}

// Tests that the host receives a HintToUpdateServiceWorker message but
// there was no service worker at main resource request time. This
// can happen due to claim().
TEST_F(ServiceWorkerContainerHostTest,
       HintToUpdateServiceWorkerButNoVersionToUpdate) {
  // Make a window.
  CommittedServiceWorkerClient service_worker_client =
      PrepareServiceWorkerContainerHost(
          GURL("https://www.example.com/example.html"));

  // Make an active version.
  auto version1 = base::MakeRefCounted<ServiceWorkerVersion>(
      registration1_.get(), GURL("https://www.example.com/sw.js"),
      blink::mojom::ScriptType::kClassic, 1 /* version_id */,
      mojo::PendingRemote<storage::mojom::ServiceWorkerLiveVersionRef>(),
      helper_->context()->AsWeakPtr(), std::nullopt, std::nullopt,
      PolicyContainerPolicies());
  version1->set_fetch_handler_type(
      ServiceWorkerVersion::FetchHandlerType::kNotSkippable);
  version1->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration1_->SetActiveVersion(version1);

  // Pretend the registration gets associated after the main
  // resource request, so AddServiceWorkerToUpdate() is not called.

  ExpectUpdateIsNotScheduled(version1.get());
  EXPECT_FALSE(HasVersionToUpdate(service_worker_client.get()));

  // Send the hint from the renderer. Update should not be scheduled, since
  // AddServiceWorkerToUpdate() was not called.
  service_worker_client.host_remote()->HintToUpdateServiceWorker();
  base::RunLoop().RunUntilIdle();
  ExpectUpdateIsNotScheduled(version1.get());
  EXPECT_FALSE(HasVersionToUpdate(service_worker_client.get()));
}

TEST_F(ServiceWorkerContainerHostTest, HintToUpdateServiceWorkerMultiple) {
  // Make active versions.
  auto version1 = base::MakeRefCounted<ServiceWorkerVersion>(
      registration1_.get(), GURL("https://www.example.com/sw.js"),
      blink::mojom::ScriptType::kClassic, 1 /* version_id */,
      mojo::PendingRemote<storage::mojom::ServiceWorkerLiveVersionRef>(),
      helper_->context()->AsWeakPtr(), std::nullopt, std::nullopt,
      PolicyContainerPolicies());
  version1->set_fetch_handler_type(
      ServiceWorkerVersion::FetchHandlerType::kNotSkippable);
  version1->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration1_->SetActiveVersion(version1);

  auto version2 = base::MakeRefCounted<ServiceWorkerVersion>(
      registration2_.get(), GURL("https://www.example.com/sw.js"),
      blink::mojom::ScriptType::kClassic, 2 /* version_id */,
      mojo::PendingRemote<storage::mojom::ServiceWorkerLiveVersionRef>(),
      helper_->context()->AsWeakPtr(), std::nullopt, std::nullopt,
      PolicyContainerPolicies());
  version2->set_fetch_handler_type(
      ServiceWorkerVersion::FetchHandlerType::kNotSkippable);
  version2->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration2_->SetActiveVersion(version1);

  auto version3 = base::MakeRefCounted<ServiceWorkerVersion>(
      registration3_.get(), GURL("https://other.example.com/sw.js"),
      blink::mojom::ScriptType::kClassic, 3 /* version_id */,
      mojo::PendingRemote<storage::mojom::ServiceWorkerLiveVersionRef>(),
      helper_->context()->AsWeakPtr(), std::nullopt, std::nullopt,
      PolicyContainerPolicies());
  version3->set_fetch_handler_type(
      ServiceWorkerVersion::FetchHandlerType::kNotSkippable);
  version3->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration3_->SetActiveVersion(version1);

  // Make a window.
  CommittedServiceWorkerClient service_worker_client =
      PrepareServiceWorkerContainerHost(
          GURL("https://www.example.com/example.html"));

  // Mark the service worker as needing update. Update should not be scheduled
  // yet.
  service_worker_client->AddServiceWorkerToUpdate(version1);
  service_worker_client->AddServiceWorkerToUpdate(version2);
  service_worker_client->AddServiceWorkerToUpdate(version3);
  ExpectUpdateIsNotScheduled(version1.get());
  ExpectUpdateIsNotScheduled(version2.get());
  ExpectUpdateIsNotScheduled(version3.get());
  EXPECT_TRUE(HasVersionToUpdate(service_worker_client.get()));

  // Pretend another page also used version3.
  version3->IncrementPendingUpdateHintCount();

  // Send the hint from the renderer. Update should be scheduled except for
  // |version3| as it's being used by another page.
  service_worker_client.host_remote()->HintToUpdateServiceWorker();
  base::RunLoop().RunUntilIdle();
  ExpectUpdateIsScheduled(version1.get());
  ExpectUpdateIsScheduled(version2.get());
  ExpectUpdateIsNotScheduled(version3.get());
  EXPECT_FALSE(HasVersionToUpdate(service_worker_client.get()));

  // Pretend the other page also finished for version3.
  version3->DecrementPendingUpdateHintCount();
  ExpectUpdateIsScheduled(version3.get());
}

class ServiceWorkerContainerHostPopupDelegationTest
    : public ServiceWorkerContainerHostTest {
 protected:
  void TearDown() override {
    web_contents_.clear();
    ServiceWorkerContainerHostTest::TearDown();
  }

  scoped_refptr<ServiceWorkerVersion> StartActivatedVersion(
      scoped_refptr<ServiceWorkerRegistration> registration,
      const GURL& script_url,
      int64_t resource_id) {
    scoped_refptr<ServiceWorkerVersion> version = CreateNewServiceWorkerVersion(
        helper_->context()->registry(), registration.get(), script_url,
        blink::mojom::ScriptType::kClassic);
    std::vector<storage::mojom::ServiceWorkerResourceRecordPtr> records;
    records.push_back(WriteToDiskCacheWithIdSync(
        helper_->context()->GetStorageControl(), version->script_url(),
        resource_id, /*headers=*/{}, "I'm a body", "I'm a meta data"));
    version->script_cache_map()->SetResources(records);
    version->SetMainScriptResponse(
        EmbeddedWorkerTestHelper::CreateMainScriptResponse());
    version->set_fetch_handler_type(
        ServiceWorkerVersion::FetchHandlerType::kNotSkippable);

    std::optional<blink::ServiceWorkerStatusCode> status;
    base::RunLoop run_loop;
    helper_->context()->registry().StoreRegistration(
        registration.get(), version.get(),
        ReceiveServiceWorkerStatus(&status, run_loop.QuitClosure()));
    run_loop.Run();
    EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk, status.value());

    EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk,
              StartServiceWorker(version.get()));
    version->SetStatus(ServiceWorkerVersion::ACTIVATED);
    registration->SetActiveVersion(version);
    return version;
  }

  std::pair<CommittedServiceWorkerClient,
            std::unique_ptr<MockServiceWorkerContainer>>
  CreateReadyWindowClient(const GURL& document_url) {
    std::unique_ptr<WebContents> web_contents(
        WebContentsTester::CreateTestWebContents(helper_->browser_context(),
                                                 nullptr));
    CommittedServiceWorkerClient client(
        CreateServiceWorkerClient(helper_->context(), document_url),
        web_contents->GetPrimaryMainFrame()->GetGlobalId());
    web_contents_.push_back(std::move(web_contents));
    auto container = std::make_unique<MockServiceWorkerContainer>(
        client.TakeClientReceiver());
    client.host_remote()->OnExecutionReady();
    base::RunLoop().RunUntilIdle();
    return {std::move(client), std::move(container)};
  }

  std::pair<CommittedServiceWorkerClient,
            std::unique_ptr<MockServiceWorkerContainer>>
  CreateReadyDedicatedWorkerClient(const GURL& worker_url) {
    ScopedServiceWorkerClient worker_client(
        helper_->context()
            ->service_worker_client_owner()
            .CreateServiceWorkerClientForWorker(
                helper_->mock_render_process_id(),
                ServiceWorkerClientInfo(blink::DedicatedWorkerToken())));
    const url::Origin origin = url::Origin::Create(worker_url);
    worker_client->UpdateUrls(worker_url, origin,
                              blink::StorageKey::CreateFirstParty(origin));
    CommittedServiceWorkerClient committed_worker(std::move(worker_client));
    auto worker_receiver = committed_worker.TakeClientReceiver();
    worker_receiver.EnableUnassociatedUsage();
    auto worker_container = std::make_unique<MockServiceWorkerContainer>(
        std::move(worker_receiver));
    committed_worker->SetExecutionReady();
    return {std::move(committed_worker), std::move(worker_container)};
  }

 private:
  RenderViewHostTestEnabler rvh_test_enabler_;
  std::vector<std::unique_ptr<WebContents>> web_contents_;
};

TEST_F(ServiceWorkerContainerHostPopupDelegationTest,
       PostMessageToClient_PopupDelegationSingleGrantPerNotificationClick) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      blink::features::kCapabilityDelegationPopup);

  auto [client, container] =
      CreateReadyWindowClient(GURL("https://www.example.com/page.html"));
  scoped_refptr<ServiceWorkerVersion> version =
      StartActivatedVersion(registration1_, script_url_, /*resource_id=*/10);

  ServiceWorkerRequestId click_request_id = version->StartRequest(
      ServiceWorkerMetrics::EventType::NOTIFICATION_CLICK, base::DoNothing());

  PostMessageFromServiceWorker(*version, client->client_uuid(),
                               blink::mojom::DelegatedCapability::kPopup);
  base::RunLoop().RunUntilIdle();
  PostMessageFromServiceWorker(*version, client->client_uuid(),
                               blink::mojom::DelegatedCapability::kPopup);
  base::RunLoop().RunUntilIdle();

  EXPECT_EQ(container->received_delegated_capabilities(),
            (std::vector<blink::mojom::DelegatedCapability>{
                blink::mojom::DelegatedCapability::kPopup,
                blink::mojom::DelegatedCapability::kNone}));

  version->FinishRequest(click_request_id, /*was_handled=*/true);
}

TEST_F(
    ServiceWorkerContainerHostPopupDelegationTest,
    PostMessageToClient_PopupDelegationStrippedForOtherWindowInteractionEvents) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      blink::features::kCapabilityDelegationPopup);

  auto [client, container] =
      CreateReadyWindowClient(GURL("https://www.example.com/page.html"));
  scoped_refptr<ServiceWorkerVersion> version =
      StartActivatedVersion(registration1_, script_url_, /*resource_id=*/10);

  ServiceWorkerRequestId payment_request_id = version->StartRequest(
      ServiceWorkerMetrics::EventType::PAYMENT_REQUEST, base::DoNothing());
  PostMessageFromServiceWorker(*version, client->client_uuid(),
                               blink::mojom::DelegatedCapability::kPopup);
  base::RunLoop().RunUntilIdle();
  version->FinishRequest(payment_request_id, /*was_handled=*/true);

  ServiceWorkerRequestId bg_fetch_request_id = version->StartRequest(
      ServiceWorkerMetrics::EventType::BACKGROUND_FETCH_CLICK,
      base::DoNothing());
  PostMessageFromServiceWorker(*version, client->client_uuid(),
                               blink::mojom::DelegatedCapability::kPopup);
  base::RunLoop().RunUntilIdle();
  version->FinishRequest(bg_fetch_request_id, /*was_handled=*/true);

  EXPECT_EQ(container->received_delegated_capabilities(),
            (std::vector<blink::mojom::DelegatedCapability>{
                blink::mojom::DelegatedCapability::kNone,
                blink::mojom::DelegatedCapability::kNone}));
}

TEST_F(ServiceWorkerContainerHostPopupDelegationTest,
       PostMessageToClient_PopupDelegationNonWindowClientDoesNotConsumeGrant) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      blink::features::kCapabilityDelegationPopup);

  auto [window_client, window_container] =
      CreateReadyWindowClient(GURL("https://www.example.com/page.html"));
  auto [worker_client, worker_container] = CreateReadyDedicatedWorkerClient(
      GURL("https://www.example.com/worker.js"));
  scoped_refptr<ServiceWorkerVersion> version =
      StartActivatedVersion(registration1_, script_url_, /*resource_id=*/10);

  ServiceWorkerRequestId click_request_id = version->StartRequest(
      ServiceWorkerMetrics::EventType::NOTIFICATION_CLICK, base::DoNothing());

  // Sending kPopup to a non-window client must strip the capability without
  // consuming the notificationclick's popup delegation allowance.
  PostMessageFromServiceWorker(*version, worker_client->client_uuid(),
                               blink::mojom::DelegatedCapability::kPopup);
  base::RunLoop().RunUntilIdle();
  PostMessageFromServiceWorker(*version, window_client->client_uuid(),
                               blink::mojom::DelegatedCapability::kPopup);
  base::RunLoop().RunUntilIdle();

  EXPECT_EQ(worker_container->received_delegated_capabilities(),
            (std::vector<blink::mojom::DelegatedCapability>{
                blink::mojom::DelegatedCapability::kNone}));
  EXPECT_EQ(window_container->received_delegated_capabilities(),
            (std::vector<blink::mojom::DelegatedCapability>{
                blink::mojom::DelegatedCapability::kPopup}));

  version->FinishRequest(click_request_id, /*was_handled=*/true);
}

TEST_F(ServiceWorkerContainerHostPopupDelegationTest,
       PostMessageToClient_PopupDelegationMissingRfhDoesNotConsumeGrant) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      blink::features::kCapabilityDelegationPopup);

  CommittedServiceWorkerClient detached_client =
      PrepareServiceWorkerContainerHost(
          GURL("https://www.example.com/detached.html"));
  auto detached_container = std::make_unique<MockServiceWorkerContainer>(
      detached_client.TakeClientReceiver());
  detached_client.host_remote()->OnExecutionReady();
  base::RunLoop().RunUntilIdle();

  auto [active_client, active_container] =
      CreateReadyWindowClient(GURL("https://www.example.com/page.html"));
  scoped_refptr<ServiceWorkerVersion> version =
      StartActivatedVersion(registration1_, script_url_, /*resource_id=*/10);

  ServiceWorkerRequestId click_request_id = version->StartRequest(
      ServiceWorkerMetrics::EventType::NOTIFICATION_CLICK, base::DoNothing());

  PostMessageFromServiceWorker(*version, detached_client->client_uuid(),
                               blink::mojom::DelegatedCapability::kPopup);
  base::RunLoop().RunUntilIdle();
  PostMessageFromServiceWorker(*version, active_client->client_uuid(),
                               blink::mojom::DelegatedCapability::kPopup);
  base::RunLoop().RunUntilIdle();

  EXPECT_EQ(detached_container->received_delegated_capabilities(),
            (std::vector<blink::mojom::DelegatedCapability>{
                blink::mojom::DelegatedCapability::kNone}));
  EXPECT_EQ(active_container->received_delegated_capabilities(),
            (std::vector<blink::mojom::DelegatedCapability>{
                blink::mojom::DelegatedCapability::kPopup}));

  version->FinishRequest(click_request_id, /*was_handled=*/true);
}

TEST_F(ServiceWorkerContainerHostPopupDelegationTest,
       PostMessageToClient_PopupDelegationConcurrentNotificationClicks) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      blink::features::kCapabilityDelegationPopup);

  auto [client, container] =
      CreateReadyWindowClient(GURL("https://www.example.com/page.html"));
  scoped_refptr<ServiceWorkerVersion> version =
      StartActivatedVersion(registration1_, script_url_, /*resource_id=*/10);

  ServiceWorkerRequestId click1_id = version->StartRequest(
      ServiceWorkerMetrics::EventType::NOTIFICATION_CLICK, base::DoNothing());
  ServiceWorkerRequestId click2_id = version->StartRequest(
      ServiceWorkerMetrics::EventType::NOTIFICATION_CLICK, base::DoNothing());

  PostMessageFromServiceWorker(*version, client->client_uuid(),
                               blink::mojom::DelegatedCapability::kPopup);
  base::RunLoop().RunUntilIdle();
  // Completing the earlier click leaves the later click's grant intact (FIFO).
  version->FinishRequest(click1_id, /*was_handled=*/true);
  PostMessageFromServiceWorker(*version, client->client_uuid(),
                               blink::mojom::DelegatedCapability::kPopup);
  base::RunLoop().RunUntilIdle();
  PostMessageFromServiceWorker(*version, client->client_uuid(),
                               blink::mojom::DelegatedCapability::kPopup);
  base::RunLoop().RunUntilIdle();

  EXPECT_EQ(container->received_delegated_capabilities(),
            (std::vector<blink::mojom::DelegatedCapability>{
                blink::mojom::DelegatedCapability::kPopup,
                blink::mojom::DelegatedCapability::kPopup,
                blink::mojom::DelegatedCapability::kNone}));

  version->FinishRequest(click2_id, /*was_handled=*/true);
}

TEST_F(ServiceWorkerContainerHostPopupDelegationTest,
       PostMessageToClient_PopupDelegationFencedFrameStripped) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      blink::features::kCapabilityDelegationPopup);

  blink::mojom::ServiceWorkerRegistrationOptions options;
  options.scope = GURL("https://www.example.com/fenced/");
  const blink::StorageKey key =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(options.scope));
  scoped_refptr<ServiceWorkerRegistration> fenced_registration =
      CreateNewServiceWorkerRegistration(
          helper_->context()->registry(), options, key,
          blink::mojom::AncestorFrameType::kFencedFrame);
  scoped_refptr<ServiceWorkerVersion> version = StartActivatedVersion(
      fenced_registration, GURL("https://www.example.com/fenced/sw.js"),
      /*resource_id=*/20);

  auto [client, container] =
      CreateReadyWindowClient(GURL("https://www.example.com/page.html"));
  ServiceWorkerRequestId click_request_id = version->StartRequest(
      ServiceWorkerMetrics::EventType::NOTIFICATION_CLICK, base::DoNothing());

  PostMessageFromServiceWorker(*version, client->client_uuid(),
                               blink::mojom::DelegatedCapability::kPopup);
  base::RunLoop().RunUntilIdle();

  EXPECT_EQ(container->received_delegated_capabilities(),
            (std::vector<blink::mojom::DelegatedCapability>{
                blink::mojom::DelegatedCapability::kNone}));

  version->FinishRequest(click_request_id, /*was_handled=*/true);
}

TEST_F(ServiceWorkerContainerHostPopupDelegationTest,
       PostMessageToClient_PopupDelegationStrippedWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      blink::features::kCapabilityDelegationPopup);

  auto [client, container] =
      CreateReadyWindowClient(GURL("https://www.example.com/page.html"));
  scoped_refptr<ServiceWorkerVersion> version =
      StartActivatedVersion(registration1_, script_url_, /*resource_id=*/10);

  ServiceWorkerRequestId click_request_id = version->StartRequest(
      ServiceWorkerMetrics::EventType::NOTIFICATION_CLICK, base::DoNothing());

  PostMessageFromServiceWorker(*version, client->client_uuid(),
                               blink::mojom::DelegatedCapability::kPopup);
  base::RunLoop().RunUntilIdle();

  EXPECT_EQ(container->received_delegated_capabilities(),
            (std::vector<blink::mojom::DelegatedCapability>{
                blink::mojom::DelegatedCapability::kNone}));

  version->FinishRequest(click_request_id, /*was_handled=*/true);
}

TEST_F(ServiceWorkerContainerHostTest, UkmRecorderFactoryNotBoundOffTheRecord) {
  auto verify_ukm_binding = [](EmbeddedWorkerTestHelper* helper,
                               bool expected_connected) {
    blink::mojom::ServiceWorkerRegistrationOptions options;
    options.scope = GURL("https://www.example.com/");
    const blink::StorageKey key =
        blink::StorageKey::CreateFirstParty(url::Origin::Create(options.scope));
    auto registration = ServiceWorkerRegistration::Create(
        options, key, 10L, helper->context()->AsWeakPtr(),
        blink::mojom::AncestorFrameType::kNormalFrame);
    auto version = base::MakeRefCounted<ServiceWorkerVersion>(
        registration.get(), GURL("https://www.example.com/sw.js"),
        blink::mojom::ScriptType::kClassic, 10L,
        mojo::PendingRemote<storage::mojom::ServiceWorkerLiveVersionRef>(),
        helper->context()->AsWeakPtr(), std::nullopt, std::nullopt,
        PolicyContainerPolicies());
    registration->SetActiveVersion(version);

    mojo::AssociatedRemote<blink::mojom::ServiceWorkerContainerHost>
        container_host_remote;
    auto worker_host = std::make_unique<ServiceWorkerHost>(
        container_host_remote.BindNewEndpointAndPassDedicatedReceiver(),
        *version, helper->context()->AsWeakPtr());

    mojo::Remote<blink::mojom::BrowserInterfaceBroker> broker;
    mojo::PendingReceiver<service_manager::mojom::InterfaceProvider>
        pending_interface_provider;
    worker_host->CompleteStartWorkerPreparation(
        helper->mock_render_process_id(), broker.BindNewPipeAndPassReceiver(),
        pending_interface_provider.InitWithNewPipeAndPassRemote());

    mojo::Remote<ukm::mojom::UkmRecorderFactory> ukm_factory;
    broker->GetInterface(ukm_factory.BindNewPipeAndPassReceiver());
    broker.FlushForTesting();
    ukm_factory.FlushForTesting();
    EXPECT_EQ(ukm_factory.is_connected(), expected_connected);
    // Dropping the receiver for off-the-record must not trigger a bad-message
    // disconnection of the `BrowserInterfaceBroker`.
    EXPECT_TRUE(broker.is_connected());
  };

  ASSERT_FALSE(helper_->browser_context()->IsOffTheRecord());
  verify_ukm_binding(helper_.get(), /*expected_connected=*/true);

  auto otr_context = std::make_unique<TestBrowserContext>();
  otr_context->set_is_off_the_record(true);
  ASSERT_TRUE(otr_context->IsOffTheRecord());
  auto otr_helper = std::make_unique<EmbeddedWorkerTestHelper>(
      base::FilePath(), std::move(otr_context));
  verify_ukm_binding(otr_helper.get(), /*expected_connected=*/false);
}

}  // namespace content
