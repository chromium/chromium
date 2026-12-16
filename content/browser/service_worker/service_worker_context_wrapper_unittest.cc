// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/service_worker/service_worker_context_wrapper.h"

#include <stdint.h>

#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/unguessable_token.h"
#include "components/services/storage/service_worker/service_worker_storage_control_impl.h"
#include "content/browser/devtools/devtools_throttle_handle.h"
#include "content/browser/devtools/service_worker_devtools_manager.h"
#include "content/browser/service_worker/service_worker_context_core.h"
#include "content/browser/service_worker/service_worker_context_wrapper_test_api.h"
#include "content/browser/service_worker/service_worker_registration.h"
#include "content/browser/service_worker/service_worker_test_utils.h"
#include "content/browser/service_worker/service_worker_version.h"
#include "content/browser/storage_partition_impl.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/common/content_client.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_content_browser_client.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "net/base/features.h"
#include "net/base/isolation_info.h"
#include "net/base/schemeful_site.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/url_loader_factory_builder.h"
#include "services/network/public/mojom/client_security_state.mojom.h"
#include "services/network/public/mojom/cross_origin_embedder_policy.mojom.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "services/network/public/mojom/url_loader_factory.mojom.h"
#include "services/network/test/test_network_context.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/mojom/service_worker/service_worker_registration.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace content {

// Fixture for the ServiceWorkerContextWrapper test. It uses a disk user data
// directory in order to test starting the browser with a registration already
// written to storage.
class ServiceWorkerContextWrapperTest : public testing::Test {
 public:
  ServiceWorkerContextWrapperTest() = default;

  ServiceWorkerContextWrapperTest(const ServiceWorkerContextWrapperTest&) =
      delete;
  ServiceWorkerContextWrapperTest& operator=(
      const ServiceWorkerContextWrapperTest&) = delete;

  void SetUp() override {
    ASSERT_TRUE(user_data_directory_.CreateUniqueTempDir());
    InitWrapper();
  }

  void TearDown() override {
    // Shutdown or else ASAN complains of leaks.
    wrapper_->Shutdown();
    base::RunLoop().RunUntilIdle();
  }

  void InitWrapper() {
    browser_context_ = std::make_unique<TestBrowserContext>();
    wrapper_ = base::MakeRefCounted<ServiceWorkerContextWrapper>(
        browser_context_.get());
    // Set up a mojo connection binder which binds a connection to a
    // ServiceWorkerStorageControlImpl instance owned by `this`. This is needed
    // to work around strange situations (e.g. nested
    // ServiceWorkerContextWrapper::Init() calls) caused by overwriting
    // StoragePartitionImpl the below.
    wrapper_->SetStorageControlBinderForTest(base::BindRepeating(
        &ServiceWorkerContextWrapperTest::BindStorageControl,
        base::Unretained(this)));
    StoragePartitionImpl* storage_partition =
        static_cast<StoragePartitionImpl*>(
            browser_context_->GetStoragePartitionForUrl(
                GURL("https://example.com")));
    ServiceWorkerContextWrapperTestApi(wrapper_.get())
        .set_storage_partition(storage_partition);
    wrapper_->Init(user_data_directory_.GetPath(), nullptr, nullptr, nullptr);
    // Init() posts a couple tasks to the IO thread. Let them finish.
    base::RunLoop().RunUntilIdle();
  }

  ServiceWorkerContextCore* context() { return wrapper_->context(); }
  ServiceWorkerRegistry& registry() { return context()->registry(); }

  blink::ServiceWorkerStatusCode StoreRegistration(
      scoped_refptr<ServiceWorkerRegistration> registration) {
    blink::ServiceWorkerStatusCode result;
    base::RunLoop loop;
    registry().StoreRegistration(
        registration.get(), registration->waiting_version(),
        base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
          result = status;
          loop.Quit();
        }));
    loop.Run();
    return result;
  }

  blink::ServiceWorkerStatusCode DeleteRegistration(
      scoped_refptr<ServiceWorkerRegistration> registration) {
    blink::ServiceWorkerStatusCode result;
    base::RunLoop loop;
    registry().DeleteRegistration(
        registration,
        base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
          result = status;
          loop.Quit();
        }));
    loop.Run();
    return result;
  }

 protected:
  class ScopedCommandLineSwitch {
   public:
    explicit ScopedCommandLineSwitch(std::string_view switch_string) {
      command_line_.GetProcessCommandLine()->AppendSwitch(switch_string);
    }

   private:
    base::test::ScopedCommandLine command_line_;
  };

  explicit ServiceWorkerContextWrapperTest(std::string_view command_line_switch)
      : scoped_command_line_(std::in_place, command_line_switch) {}

  void BindStorageControl(
      mojo::PendingReceiver<storage::mojom::ServiceWorkerStorageControl>
          receiver) {
    storage_control_ =
        std::make_unique<storage::ServiceWorkerStorageControlImpl>(
            user_data_directory_.GetPath(),
            base::MakeRefCounted<
                storage::ServiceWorkerStorage::StorageSharedBuffer>(),
            std::move(receiver));
  }

  // Must be declared before `task_environment_` so command-line switches are
  // appended before the ThreadPool starts and restored after it is joined.
  std::optional<ScopedCommandLineSwitch> scoped_command_line_;
  BrowserTaskEnvironment task_environment_{BrowserTaskEnvironment::IO_MAINLOOP};
  base::ScopedTempDir user_data_directory_;
  std::unique_ptr<TestBrowserContext> browser_context_;
  scoped_refptr<ServiceWorkerContextWrapper> wrapper_;
  std::unique_ptr<storage::ServiceWorkerStorageControlImpl> storage_control_;
};

// Test that the UI thread knows which origins have registrations upon
// browser startup. Regression test for https://crbug.com/991143.
TEST_F(ServiceWorkerContextWrapperTest, HasRegistration) {
  // Make a service worker.
  GURL scope("https://example.com/");
  const blink::StorageKey key =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(scope));
  GURL script("https://example.com/sw.js");
  scoped_refptr<ServiceWorkerRegistration> registration =
      CreateServiceWorkerRegistrationAndVersion(context(), scope, script, key,
                                                /*resource_id=*/1);

  // Store it.
  base::RunLoop loop;
  registry().StoreRegistration(
      registration.get(), registration->waiting_version(),
      base::BindLambdaForTesting(
          [&loop](blink::ServiceWorkerStatusCode status) {
            ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk, status);
            loop.Quit();
          }));
  loop.Run();

  // Simulate browser shutdown and restart.
  wrapper_->Shutdown();
  base::RunLoop().RunUntilIdle();
  wrapper_.reset();
  InitWrapper();

  // Now test that registrations are recognized.
  wrapper_->context()->registry().WaitForRegistrationsInitializedForTest();
  EXPECT_TRUE(wrapper_->MaybeHasRegistrationForStorageKey(key));
  EXPECT_FALSE(wrapper_->MaybeHasRegistrationForStorageKey(
      blink::StorageKey::CreateFromStringForTesting("https://example.org")));
}

// This test involves storing two registrations for the same key to storage
// and deleting one of them to check that MaybeHasRegistrationForStorageKey
// still correctly returns TRUE since there is still one registration for the
// key, and should only return FALSE when ALL registrations for that key
// have been deleted from storage.
TEST_F(ServiceWorkerContextWrapperTest, DeleteRegistrationsForSameKey) {
  wrapper_->context()->registry().WaitForRegistrationsInitializedForTest();

  // Make two registrations for same origin.
  GURL scope1("https://example1.com/abc/");
  const blink::StorageKey key =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(scope1));
  GURL script1("https://example1.com/abc/sw.js");
  scoped_refptr<ServiceWorkerRegistration> registration1 =
      CreateServiceWorkerRegistrationAndVersion(context(), scope1, script1, key,
                                                /*resource_id=*/1);
  GURL scope2("https://example1.com/xyz/");
  GURL script2("https://example1.com/xyz/sw.js");
  scoped_refptr<ServiceWorkerRegistration> registration2 =
      CreateServiceWorkerRegistrationAndVersion(context(), scope2, script2, key,
                                                1);

  // Store both registrations.
  ASSERT_EQ(StoreRegistration(registration1),
            blink::ServiceWorkerStatusCode::kOk);
  ASSERT_EQ(StoreRegistration(registration2),
            blink::ServiceWorkerStatusCode::kOk);

  // Delete one of the registrations.
  ASSERT_EQ(DeleteRegistration(registration1),
            blink::ServiceWorkerStatusCode::kOk);

  // Run loop until idle to wait for
  // ServiceWorkerRegistry::DidDeleteRegistration() to be executed, and make
  // sure that NotifyAllRegistrationsDeletedForStorageKey() is not called.
  base::RunLoop().RunUntilIdle();

  // Now test that a registration for a key is still recognized.
  EXPECT_TRUE(wrapper_->MaybeHasRegistrationForStorageKey(key));

  // Remove second registration.
  ASSERT_EQ(DeleteRegistration(registration2),
            blink::ServiceWorkerStatusCode::kOk);

  // Run loop until idle to wait for
  // ServiceWorkerRegistry::DidDeleteRegistration() to be executed, and make
  // sure that this time NotifyAllRegistrationsDeletedForStorageKey() is called.
  base::RunLoop().RunUntilIdle();

  // Now test that key does not have any registrations.
  EXPECT_FALSE(wrapper_->MaybeHasRegistrationForStorageKey(key));
}

// This tests installs two registrations with the same origin but different
// top-level site, then deletes one, then confirms that the other still appears
// for MaybeHasRegistrationForStorageKey().
TEST_F(ServiceWorkerContextWrapperTest, DeleteRegistrationsForPartitionedKeys) {
  base::test::ScopedFeatureList scope_feature_list_;
  scope_feature_list_.InitAndEnableFeature(
      net::features::kThirdPartyStoragePartitioning);

  wrapper_->context()->registry().WaitForRegistrationsInitializedForTest();

  // Make two registrations for same origin, but different top-level site.
  GURL scope("https://example1.com/abc/");
  net::SchemefulSite site1 = net::SchemefulSite(GURL("https://site1.example"));
  blink::StorageKey key1 =
      blink::StorageKey::Create(url::Origin::Create(scope), site1,
                                blink::mojom::AncestorChainBit::kCrossSite);
  GURL script("https://example1.com/abc/sw.js");
  scoped_refptr<ServiceWorkerRegistration> registration1 =
      CreateServiceWorkerRegistrationAndVersion(context(), scope, script, key1,
                                                /*resource_id=*/1);

  net::SchemefulSite site2 = net::SchemefulSite(GURL("https://site2.example"));
  blink::StorageKey key2 =
      blink::StorageKey::Create(url::Origin::Create(scope), site2,
                                blink::mojom::AncestorChainBit::kCrossSite);
  scoped_refptr<ServiceWorkerRegistration> registration2 =
      CreateServiceWorkerRegistrationAndVersion(context(), scope, script, key2,
                                                2);

  // Store both registrations.
  ASSERT_EQ(StoreRegistration(registration1),
            blink::ServiceWorkerStatusCode::kOk);
  ASSERT_EQ(StoreRegistration(registration2),
            blink::ServiceWorkerStatusCode::kOk);

  // Delete one of the registrations.
  ASSERT_EQ(DeleteRegistration(registration1),
            blink::ServiceWorkerStatusCode::kOk);

  // Run loop until idle to wait for
  // ServiceWorkerRegistry::DidDeleteRegistration() to be executed, and make
  // sure that NotifyAllRegistrationsDeletedForStorageKey() is not called.
  base::RunLoop().RunUntilIdle();

  // The first key should be gone.
  EXPECT_FALSE(wrapper_->MaybeHasRegistrationForStorageKey(key1));
  // Now test that a registration for the second is still recognized.
  EXPECT_TRUE(wrapper_->MaybeHasRegistrationForStorageKey(key2));

  // Remove second registration.
  ASSERT_EQ(DeleteRegistration(registration2),
            blink::ServiceWorkerStatusCode::kOk);

  // Run loop until idle to wait for
  // ServiceWorkerRegistry::DidDeleteRegistration() to be executed, and make
  // sure that this time NotifyAllRegistrationsDeletedForStorageKey() is called.
  base::RunLoop().RunUntilIdle();

  // Now test that key does not have any registrations.
  EXPECT_FALSE(wrapper_->MaybeHasRegistrationForStorageKey(key2));
}

// This tests deleting registrations from storage and checking that even if live
// registrations may exist, MaybeHasRegistrationForStorageKey correctly returns
// FALSE since the registrations do not exist in storage.
TEST_F(ServiceWorkerContextWrapperTest, DeleteRegistration) {
  wrapper_->context()->registry().WaitForRegistrationsInitializedForTest();

  // Make registration.
  GURL scope1("https://example2.com/");
  const blink::StorageKey key =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(scope1));
  GURL script1("https://example2.com/");
  scoped_refptr<ServiceWorkerRegistration> registration =
      CreateServiceWorkerRegistrationAndVersion(context(), scope1, script1, key,
                                                /*resource_id=*/1);

  // Store registration.
  ASSERT_EQ(StoreRegistration(registration),
            blink::ServiceWorkerStatusCode::kOk);

  wrapper_->OnRegistrationCompleted(registration->id(), registration->scope(),
                                    registration->key());
  base::RunLoop().RunUntilIdle();

  // Now test that a registration is recognized.
  EXPECT_TRUE(wrapper_->MaybeHasRegistrationForStorageKey(key));

  // Delete registration from storage.
  ASSERT_EQ(DeleteRegistration(registration),
            blink::ServiceWorkerStatusCode::kOk);

  // Finish deleting registration from storage.
  base::RunLoop().RunUntilIdle();

  // Now test that key does not have any registrations. This should return
  // FALSE even when live registrations may exist, as the registrations have
  // been deleted from storage.
  EXPECT_FALSE(wrapper_->MaybeHasRegistrationForStorageKey(key));
}

namespace {

class FactoryParamsCapturingNetworkContext
    : public network::TestNetworkContext {
 public:
  FactoryParamsCapturingNetworkContext() = default;
  ~FactoryParamsCapturingNetworkContext() override = default;

  mojo::PendingRemote<network::mojom::NetworkContext>
  BindNewPipeAndPassRemote() {
    receiver_.reset();
    return receiver_.BindNewPipeAndPassRemote();
  }

  void FlushForTesting() { receiver_.FlushForTesting(); }

  network::mojom::URLLoaderFactoryParamsPtr TakeLastParams() {
    return std::move(last_params_);
  }

  void CreateURLLoaderFactory(
      mojo::PendingReceiver<network::mojom::URLLoaderFactory> receiver,
      network::mojom::URLLoaderFactoryParamsPtr params) override {
    last_params_ = std::move(params);
  }

 private:
  network::mojom::URLLoaderFactoryParamsPtr last_params_;
  mojo::Receiver<network::mojom::NetworkContext> receiver_{this};
};

class ScopedFactoryParamsTestBrowserClient : public TestContentBrowserClient {
 public:
  ScopedFactoryParamsTestBrowserClient()
      : previous_client_(SetBrowserClientForTesting(this)) {}
  ~ScopedFactoryParamsTestBrowserClient() override {
    SetBrowserClientForTesting(previous_client_);
  }

  void set_bind_header_client(bool bind_header_client) {
    bind_header_client_ = bind_header_client;
  }
  void set_populate_factory_override(bool populate_factory_override) {
    populate_factory_override_ = populate_factory_override;
  }
  void set_disable_secure_dns(bool disable_secure_dns) {
    disable_secure_dns_ = disable_secure_dns;
  }
  void set_relax_orb_in_override_params(bool relax_orb) {
    relax_orb_in_override_params_ = relax_orb;
  }

  bool saw_disable_secure_dns_ptr() const {
    return saw_disable_secure_dns_ptr_;
  }
  bool saw_factory_override_ptr() const { return saw_factory_override_ptr_; }
  int override_called_count() const { return override_called_count_; }
  bool last_is_for_isolated_world() const {
    return last_is_for_isolated_world_;
  }
  bool last_is_for_service_worker() const {
    return last_is_for_service_worker_;
  }
  bool orb_enabled_at_override_time() const {
    return orb_enabled_at_override_time_;
  }
  const url::Origin& last_override_origin() const {
    return last_override_origin_;
  }

  void WillCreateURLLoaderFactory(
      BrowserContext* browser_context,
      RenderFrameHost* frame,
      int render_process_id,
      URLLoaderFactoryType type,
      const url::Origin& request_initiator,
      const net::IsolationInfo& isolation_info,
      std::optional<int64_t> navigation_id,
      ukm::SourceIdObj ukm_source_id,
      network::URLLoaderFactoryBuilder& factory_builder,
      mojo::PendingRemote<network::mojom::TrustedURLLoaderHeaderClient>*
          header_client,
      bool* bypass_redirect_checks,
      bool* disable_secure_dns,
      network::mojom::URLLoaderFactoryOverridePtr* factory_override,
      scoped_refptr<base::SequencedTaskRunner> navigation_response_task_runner,
      bool is_for_network_service) override {
    saw_disable_secure_dns_ptr_ = (disable_secure_dns != nullptr);
    saw_factory_override_ptr_ = (factory_override != nullptr);
    if (bind_header_client_ && header_client) {
      header_client_receivers_.push_back(
          header_client->InitWithNewPipeAndPassReceiver());
    }
    if (disable_secure_dns) {
      *disable_secure_dns = disable_secure_dns_;
    }
    if (populate_factory_override_ && factory_override) {
      mojo::PendingRemote<network::mojom::URLLoaderFactory> overriding_factory;
      override_factory_receivers_.push_back(
          overriding_factory.InitWithNewPipeAndPassReceiver());
      mojo::PendingRemote<network::mojom::URLLoaderFactory> overridden_factory;
      auto overridden_receiver =
          overridden_factory.InitWithNewPipeAndPassReceiver();
      overridden_factory_remotes_.push_back(std::move(overridden_factory));
      *factory_override = network::mojom::URLLoaderFactoryOverride::New(
          std::move(overriding_factory), std::move(overridden_receiver),
          /*skip_cors_enabled_scheme_check=*/false);
    }
  }

  void OverrideURLLoaderFactoryParams(
      BrowserContext* browser_context,
      const url::Origin& origin,
      bool is_for_isolated_world,
      bool is_for_service_worker,
      network::mojom::URLLoaderFactoryParams* factory_params) override {
    ++override_called_count_;
    last_override_origin_ = origin;
    last_is_for_isolated_world_ = is_for_isolated_world;
    last_is_for_service_worker_ = is_for_service_worker;
    orb_enabled_at_override_time_ = factory_params->is_orb_enabled;
    if (relax_orb_in_override_params_) {
      factory_params->is_orb_enabled = false;
    }
  }

 private:
  raw_ptr<ContentBrowserClient> previous_client_;
  bool bind_header_client_ = false;
  bool populate_factory_override_ = false;
  bool disable_secure_dns_ = false;
  bool relax_orb_in_override_params_ = false;
  bool saw_disable_secure_dns_ptr_ = false;
  bool saw_factory_override_ptr_ = false;
  int override_called_count_ = 0;
  bool last_is_for_isolated_world_ = true;
  bool last_is_for_service_worker_ = false;
  bool orb_enabled_at_override_time_ = false;
  url::Origin last_override_origin_;
  std::vector<
      mojo::PendingReceiver<network::mojom::TrustedURLLoaderHeaderClient>>
      header_client_receivers_;
  std::vector<mojo::PendingReceiver<network::mojom::URLLoaderFactory>>
      override_factory_receivers_;
  std::vector<mojo::PendingRemote<network::mojom::URLLoaderFactory>>
      overridden_factory_remotes_;
};

}  // namespace

class ServiceWorkerLoaderFactoryParamsTest
    : public ServiceWorkerContextWrapperTest {
 public:
  using ServiceWorkerContextWrapperTest::ServiceWorkerContextWrapperTest;

 protected:
  void SetUpCapturingNetworkContext() {
    wrapper_->context()->registry().WaitForRegistrationsInitializedForTest();
    StoragePartitionImpl* storage_partition =
        static_cast<StoragePartitionImpl*>(
            browser_context_->GetStoragePartitionForUrl(
                GURL("https://example.com")));
    ASSERT_TRUE(storage_partition);
    storage_partition->SetNetworkContextForTesting(
        test_network_context_.BindNewPipeAndPassRemote());
  }

  static network::mojom::ClientSecurityStatePtr MakeSecurityState() {
    auto security_state = network::mojom::ClientSecurityState::New();
    security_state->cross_origin_embedder_policy.value =
        network::mojom::CrossOriginEmbedderPolicyValue::kRequireCorp;
    security_state->is_web_secure_context = true;
    return security_state;
  }

  void ExpectUnifiedOrbFactoryParams(
      const ScopedFactoryParamsTestBrowserClient& test_browser_client,
      const url::Origin& expected_origin,
      const base::UnguessableToken& expected_restrictions_id,
      bool expect_header_client) {
    test_network_context_.FlushForTesting();
    network::mojom::URLLoaderFactoryParamsPtr params =
        test_network_context_.TakeLastParams();
    ASSERT_TRUE(params);
    EXPECT_TRUE(params->process_id.is_browser());
    EXPECT_TRUE(params->is_orb_enabled);
    EXPECT_TRUE(params->is_trusted);
    EXPECT_FALSE(params->disable_web_security);
    EXPECT_TRUE(params->automatically_assign_isolation_info);
    EXPECT_TRUE(params->url_loader_network_observer.is_valid());
    ASSERT_TRUE(params->client_security_state);
    EXPECT_EQ(
        network::mojom::CrossOriginEmbedderPolicyValue::kRequireCorp,
        params->client_security_state->cross_origin_embedder_policy.value);
    EXPECT_TRUE(params->client_security_state->is_web_secure_context);
    EXPECT_EQ(expected_restrictions_id, params->network_restrictions_id);
    EXPECT_EQ(expect_header_client, params->header_client.is_valid());
    ASSERT_TRUE(params->factory_override);
    EXPECT_TRUE(params->factory_override->overriding_factory.is_valid());
    EXPECT_TRUE(params->disable_secure_dns);
    EXPECT_TRUE(test_browser_client.saw_disable_secure_dns_ptr());
    EXPECT_TRUE(test_browser_client.saw_factory_override_ptr());
    EXPECT_EQ(1, test_browser_client.override_called_count());
    EXPECT_FALSE(test_browser_client.last_is_for_isolated_world());
    EXPECT_TRUE(test_browser_client.last_is_for_service_worker());
    EXPECT_TRUE(test_browser_client.orb_enabled_at_override_time());
    EXPECT_EQ(expected_origin, test_browser_client.last_override_origin());
  }

  FactoryParamsCapturingNetworkContext test_network_context_;
};

TEST_F(ServiceWorkerLoaderFactoryParamsTest,
       GetLoaderFactoryForUpdateCheckDefaultParams) {
  ASSERT_NO_FATAL_FAILURE(SetUpCapturingNetworkContext());

  ScopedFactoryParamsTestBrowserClient test_browser_client;
  test_browser_client.set_populate_factory_override(true);
  test_browser_client.set_disable_secure_dns(true);

  const GURL scope("https://example.com/app/");
  const base::UnguessableToken restrictions_id =
      base::UnguessableToken::Create();

  scoped_refptr<network::SharedURLLoaderFactory> factory =
      wrapper_->GetLoaderFactoryForUpdateCheck(scope, MakeSecurityState(),
                                               restrictions_id);
  ASSERT_TRUE(factory);
  ASSERT_NO_FATAL_FAILURE(ExpectUnifiedOrbFactoryParams(
      test_browser_client, url::Origin::Create(scope), restrictions_id,
      /*expect_header_client=*/false));
}

TEST_F(ServiceWorkerLoaderFactoryParamsTest,
       GetLoaderFactoryForUpdateCheckWithHeaderClientParams) {
  ASSERT_NO_FATAL_FAILURE(SetUpCapturingNetworkContext());

  ScopedFactoryParamsTestBrowserClient test_browser_client;
  test_browser_client.set_populate_factory_override(true);
  test_browser_client.set_disable_secure_dns(true);
  test_browser_client.set_bind_header_client(true);

  const GURL scope("https://example.com/app/");
  const base::UnguessableToken restrictions_id =
      base::UnguessableToken::Create();

  scoped_refptr<network::SharedURLLoaderFactory> factory =
      wrapper_->GetLoaderFactoryForUpdateCheck(scope, MakeSecurityState(),
                                               restrictions_id);
  ASSERT_TRUE(factory);
  ASSERT_NO_FATAL_FAILURE(ExpectUnifiedOrbFactoryParams(
      test_browser_client, url::Origin::Create(scope), restrictions_id,
      /*expect_header_client=*/true));
}

TEST_F(ServiceWorkerLoaderFactoryParamsTest,
       GetLoaderFactoryForUpdateCheckEmbedderOverridesParams) {
  ASSERT_NO_FATAL_FAILURE(SetUpCapturingNetworkContext());

  // Embedder OverrideURLLoaderFactoryParams runs after default ORB
  // initialization and can customize is_orb_enabled.
  ScopedFactoryParamsTestBrowserClient test_browser_client;
  test_browser_client.set_relax_orb_in_override_params(true);

  const GURL scope("https://example.com/app/");
  scoped_refptr<network::SharedURLLoaderFactory> factory =
      wrapper_->GetLoaderFactoryForUpdateCheck(
          scope, MakeSecurityState(), base::UnguessableToken::Create());
  ASSERT_TRUE(factory);
  test_network_context_.FlushForTesting();

  network::mojom::URLLoaderFactoryParamsPtr params =
      test_network_context_.TakeLastParams();
  ASSERT_TRUE(params);
  EXPECT_TRUE(test_browser_client.orb_enabled_at_override_time());
  EXPECT_FALSE(params->is_orb_enabled);
  EXPECT_EQ(1, test_browser_client.override_called_count());
  EXPECT_FALSE(test_browser_client.last_is_for_isolated_world());
  EXPECT_TRUE(test_browser_client.last_is_for_service_worker());
  EXPECT_EQ(url::Origin::Create(scope),
            test_browser_client.last_override_origin());
}

class ServiceWorkerLoaderFactoryParamsDisableWebSecurityTest
    : public ServiceWorkerLoaderFactoryParamsTest {
 public:
  ServiceWorkerLoaderFactoryParamsDisableWebSecurityTest()
      : ServiceWorkerLoaderFactoryParamsTest(switches::kDisableWebSecurity) {}
};

TEST_F(ServiceWorkerLoaderFactoryParamsDisableWebSecurityTest,
       GetLoaderFactoryForUpdateCheckRespectsDisableWebSecurity) {
  ASSERT_NO_FATAL_FAILURE(SetUpCapturingNetworkContext());

  scoped_refptr<network::SharedURLLoaderFactory> factory =
      wrapper_->GetLoaderFactoryForUpdateCheck(
          GURL("https://example.com/"), MakeSecurityState(),
          base::UnguessableToken::Create());
  ASSERT_TRUE(factory);
  test_network_context_.FlushForTesting();

  network::mojom::URLLoaderFactoryParamsPtr params =
      test_network_context_.TakeLastParams();
  ASSERT_TRUE(params);
  EXPECT_TRUE(params->disable_web_security);
  EXPECT_FALSE(params->is_orb_enabled);
  ASSERT_TRUE(params->client_security_state);
  EXPECT_EQ(network::mojom::CrossOriginEmbedderPolicyValue::kRequireCorp,
            params->client_security_state->cross_origin_embedder_policy.value);
}

TEST_F(ServiceWorkerLoaderFactoryParamsTest,
       GetLoaderFactoryForUpdateCheckFeatureDisabledDefaultParams) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(kServiceWorkerScriptFetchOrb);
  ASSERT_NO_FATAL_FAILURE(SetUpCapturingNetworkContext());

  ScopedFactoryParamsTestBrowserClient test_browser_client;
  test_browser_client.set_populate_factory_override(true);
  test_browser_client.set_disable_secure_dns(true);

  const GURL scope("https://example.com/app/");
  const base::UnguessableToken restrictions_id =
      base::UnguessableToken::Create();

  scoped_refptr<network::SharedURLLoaderFactory> factory =
      wrapper_->GetLoaderFactoryForUpdateCheck(scope, MakeSecurityState(),
                                               restrictions_id);
  ASSERT_TRUE(factory);
  test_network_context_.FlushForTesting();

  network::mojom::URLLoaderFactoryParamsPtr params =
      test_network_context_.TakeLastParams();
  ASSERT_TRUE(params);
  EXPECT_TRUE(params->process_id.is_browser());
  EXPECT_FALSE(params->is_orb_enabled);
  EXPECT_TRUE(params->is_trusted);
  ASSERT_TRUE(params->client_security_state);
  EXPECT_EQ(network::mojom::CrossOriginEmbedderPolicyValue::kRequireCorp,
            params->client_security_state->cross_origin_embedder_policy.value);
  EXPECT_EQ(restrictions_id, params->network_restrictions_id);
  EXPECT_FALSE(params->header_client.is_valid());
  EXPECT_FALSE(params->factory_override);
  EXPECT_FALSE(params->disable_secure_dns);
  EXPECT_FALSE(test_browser_client.saw_disable_secure_dns_ptr());
  EXPECT_FALSE(test_browser_client.saw_factory_override_ptr());
  EXPECT_EQ(0, test_browser_client.override_called_count());
}

TEST_F(ServiceWorkerLoaderFactoryParamsTest,
       GetLoaderFactoryForUpdateCheckFeatureDisabledWithHeaderClientParams) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(kServiceWorkerScriptFetchOrb);
  ASSERT_NO_FATAL_FAILURE(SetUpCapturingNetworkContext());

  ScopedFactoryParamsTestBrowserClient test_browser_client;
  test_browser_client.set_populate_factory_override(true);
  test_browser_client.set_disable_secure_dns(true);
  test_browser_client.set_bind_header_client(true);

  const GURL scope("https://example.com/app/");
  const base::UnguessableToken restrictions_id =
      base::UnguessableToken::Create();

  scoped_refptr<network::SharedURLLoaderFactory> factory =
      wrapper_->GetLoaderFactoryForUpdateCheck(scope, MakeSecurityState(),
                                               restrictions_id);
  ASSERT_TRUE(factory);
  test_network_context_.FlushForTesting();

  network::mojom::URLLoaderFactoryParamsPtr params =
      test_network_context_.TakeLastParams();
  ASSERT_TRUE(params);
  EXPECT_TRUE(params->process_id.is_browser());
  EXPECT_FALSE(params->is_orb_enabled);
  EXPECT_TRUE(params->is_trusted);
  EXPECT_FALSE(params->client_security_state);
  EXPECT_EQ(restrictions_id, params->network_restrictions_id);
  EXPECT_TRUE(params->header_client.is_valid());
  EXPECT_FALSE(params->factory_override);
  EXPECT_FALSE(params->disable_secure_dns);
  EXPECT_FALSE(test_browser_client.saw_disable_secure_dns_ptr());
  EXPECT_FALSE(test_browser_client.saw_factory_override_ptr());
  EXPECT_EQ(0, test_browser_client.override_called_count());
}

TEST_F(ServiceWorkerLoaderFactoryParamsTest,
       GetLoaderFactoryForMainScriptFetchDefaultParams) {
  ASSERT_NO_FATAL_FAILURE(SetUpCapturingNetworkContext());

  ScopedFactoryParamsTestBrowserClient test_browser_client;
  test_browser_client.set_populate_factory_override(true);
  test_browser_client.set_disable_secure_dns(true);

  const GURL scope("https://example.com/app/");
  const GURL script_url("https://example.com/app/sw.js");
  const int64_t kVersionId = 1;
  const base::UnguessableToken restrictions_id =
      base::UnguessableToken::Create();

  ServiceWorkerDevToolsManager::GetInstance()->WorkerMainScriptFetchingStarting(
      wrapper_, kVersionId, script_url, scope, GlobalRenderFrameHostId(),
      base::MakeRefCounted<DevToolsThrottleHandle>(base::DoNothing()));
  scoped_refptr<network::SharedURLLoaderFactory> factory =
      wrapper_->GetLoaderFactoryForMainScriptFetch(
          scope, kVersionId, MakeSecurityState(), restrictions_id);
  ServiceWorkerDevToolsManager::GetInstance()->WorkerMainScriptFetchingFailed(
      wrapper_, kVersionId);

  ASSERT_TRUE(factory);
  ASSERT_NO_FATAL_FAILURE(ExpectUnifiedOrbFactoryParams(
      test_browser_client, url::Origin::Create(scope), restrictions_id,
      /*expect_header_client=*/false));
}

TEST_F(ServiceWorkerLoaderFactoryParamsTest,
       GetLoaderFactoryForMainScriptFetchWithHeaderClientParams) {
  ASSERT_NO_FATAL_FAILURE(SetUpCapturingNetworkContext());

  ScopedFactoryParamsTestBrowserClient test_browser_client;
  test_browser_client.set_populate_factory_override(true);
  test_browser_client.set_disable_secure_dns(true);
  test_browser_client.set_bind_header_client(true);

  const GURL scope("https://example.com/app/");
  const GURL script_url("https://example.com/app/sw.js");
  const int64_t kVersionId = 2;
  const base::UnguessableToken restrictions_id =
      base::UnguessableToken::Create();

  ServiceWorkerDevToolsManager::GetInstance()->WorkerMainScriptFetchingStarting(
      wrapper_, kVersionId, script_url, scope, GlobalRenderFrameHostId(),
      base::MakeRefCounted<DevToolsThrottleHandle>(base::DoNothing()));
  scoped_refptr<network::SharedURLLoaderFactory> factory =
      wrapper_->GetLoaderFactoryForMainScriptFetch(
          scope, kVersionId, MakeSecurityState(), restrictions_id);
  ServiceWorkerDevToolsManager::GetInstance()->WorkerMainScriptFetchingFailed(
      wrapper_, kVersionId);

  ASSERT_TRUE(factory);
  ASSERT_NO_FATAL_FAILURE(ExpectUnifiedOrbFactoryParams(
      test_browser_client, url::Origin::Create(scope), restrictions_id,
      /*expect_header_client=*/true));
}

}  // namespace content
