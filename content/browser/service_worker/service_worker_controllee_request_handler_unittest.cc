// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/service_worker/service_worker_controllee_request_handler.h"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "components/offline_pages/buildflags/buildflags.h"
#include "content/browser/loader/response_head_update_params.h"
#include "content/browser/renderer_host/policy_container_host.h"
#include "content/browser/service_worker/embedded_worker_test_helper.h"
#include "content/browser/service_worker/service_worker_client.h"
#include "content/browser/service_worker/service_worker_context_core.h"
#include "content/browser/service_worker/service_worker_context_wrapper.h"
#include "content/browser/service_worker/service_worker_host.h"
#include "content/browser/service_worker/service_worker_registration.h"
#include "content/browser/service_worker/service_worker_test_utils.h"
#include "content/public/browser/frame_tree_node_id.h"
#include "content/public/common/content_client.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_content_browser_client.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "net/base/network_handle.h"
#include "net/cookies/site_for_cookies.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "net/url_request/url_request_context.h"
#include "net/url_request/url_request_context_builder.h"
#include "net/url_request/url_request_test_util.h"
#include "services/network/public/cpp/resource_request_body.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/service_worker/embedded_worker_status.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/mojom/fetch/fetch_api_request.mojom.h"
#include "third_party/blink/public/mojom/service_worker/service_worker_registration.mojom.h"
#include "third_party/blink/public/mojom/service_worker/service_worker_registration_options.mojom.h"
#include "url/origin.h"

namespace content {
namespace service_worker_controllee_request_handler_unittest {

namespace {

class DeleteAndStartOverWaiter : public ServiceWorkerContextCoreObserver {
 public:
  explicit DeleteAndStartOverWaiter(
      ServiceWorkerContextWrapper& service_worker_context_wrapper)
      : service_worker_context_wrapper_(service_worker_context_wrapper) {
    service_worker_context_wrapper_->AddObserver(this);
  }
  void OnDeleteAndStartOver() override { run_loop_.Quit(); }
  void Wait() {
    run_loop_.Run();
    service_worker_context_wrapper_->RemoveObserver(this);
  }

 private:
  raw_ref<ServiceWorkerContextWrapper> service_worker_context_wrapper_;
  base::RunLoop run_loop_;
};

}  // namespace

class ServiceWorkerControlleeRequestHandlerTest : public testing::Test {
 public:
  class ServiceWorkerRequestTestResources {
   public:
    ServiceWorkerRequestTestResources(
        ServiceWorkerControlleeRequestHandlerTest* test,
        const GURL& url,
        network::mojom::RequestDestination destination,
        network::mojom::RequestMode request_mode =
            network::mojom::RequestMode::kNoCors)
        : destination_(destination),
          request_(test->url_request_context_->CreateRequest(
              url,
              net::DEFAULT_PRIORITY,
              &test->url_request_delegate_,
              TRAFFIC_ANNOTATION_FOR_TESTS,
              net::handles::kInvalidNetworkHandle)),
          service_worker_client_(test->service_worker_client_),
          handler_(std::make_unique<ServiceWorkerControlleeRequestHandler>(
              test->context()->AsWeakPtr(),
              /*fetch_event_client_id=*/"",
              service_worker_client_,
              /*skip_service_worker=*/false,
              base::DoNothing())) {}

    void MaybeCreateLoader(bool is_outermost_main_frame = false,
                           BrowserContext* browser_context = nullptr) {
      network::ResourceRequest resource_request;
      resource_request.url = request_->url();
      resource_request.destination = destination_;
      resource_request.is_outermost_main_frame = is_outermost_main_frame;
      resource_request.headers = request()->extra_request_headers();
      DCHECK(!loader_loop_.AnyQuitCalled());
      service_worker_client_->UpdateUrls(
          resource_request.url, url::Origin::Create(resource_request.url),
          blink::StorageKey::CreateFirstParty(
              url::Origin::Create(resource_request.url)));
      handler_->MaybeCreateLoader(
          resource_request, browser_context,
          base::BindOnce(
              [](base::OnceClosure closure, bool* called,
                 base::OnceClosure on_loader_callback,
                 std::optional<NavigationLoaderInterceptor::Result>
                     interceptor_result) {
                *called = true;
                if (on_loader_callback) {
                  std::move(on_loader_callback).Run();
                }
                std::move(closure).Run();
              },
              loader_loop_.QuitClosure(), &loader_callback_called_,
              std::move(on_loader_callback_)),
          base::BindOnce([](ResponseHeadUpdateParams) {
            return static_cast<network::mojom::URLLoaderFactory*>(nullptr);
          }));
    }

    void WaitLoader() { loader_loop_.Run(); }

    bool loader_callback_called() const { return loader_callback_called_; }

    void SetOnLoaderCallback(base::OnceClosure callback) {
      on_loader_callback_ = std::move(callback);
    }

    ServiceWorkerMainResourceLoader* loader() { return handler_->loader(); }

    void SetHandler(
        std::unique_ptr<ServiceWorkerControlleeRequestHandler> handler) {
      handler_ = std::move(handler);
    }

    void ResetHandler() { handler_.reset(nullptr); }

    net::URLRequest* request() const { return request_.get(); }

   private:
    const network::mojom::RequestDestination destination_;
    base::RunLoop loader_loop_;
    bool loader_callback_called_ = false;
    base::OnceClosure on_loader_callback_;
    std::unique_ptr<net::URLRequest> request_;
    base::WeakPtr<ServiceWorkerClient> service_worker_client_;
    std::unique_ptr<ServiceWorkerControlleeRequestHandler> handler_;
  };

  // A fake instance client for toggling whether a fetch event handler exists.
  class FetchHandlerInstanceClient : public FakeEmbeddedWorkerInstanceClient {
   public:
    explicit FetchHandlerInstanceClient(EmbeddedWorkerTestHelper* helper)
        : FakeEmbeddedWorkerInstanceClient(helper) {}
    ~FetchHandlerInstanceClient() override = default;

    void set_fetch_handler_type(
        ServiceWorkerVersion::FetchHandlerType fetch_handler_type) {
      fetch_handler_type_ = fetch_handler_type;
    }

   protected:
    void EvaluateScript() override {
      host()->OnScriptEvaluationStart();
      host()->OnStarted(
          blink::mojom::ServiceWorkerStartStatus::kNormalCompletion,
          fetch_handler_type_, /*has_hid_event_handlers=*/false,
          /*has_usb_event_handlers=*/false, helper()->GetNextThreadId(),
          blink::mojom::EmbeddedWorkerStartTiming::New());
    }

   private:
    ServiceWorkerVersion::FetchHandlerType fetch_handler_type_ =
        ServiceWorkerVersion::FetchHandlerType::kNoHandler;
  };

  ServiceWorkerControlleeRequestHandlerTest()
      : task_environment_(BrowserTaskEnvironment::IO_MAINLOOP),
        url_request_context_(
            net::CreateTestURLRequestContextBuilder()->Build()) {}

  void SetUp() override { SetUpWithHelper(/*is_parent_frame_secure=*/true); }

  void SetUpWithHelper(bool is_parent_frame_secure) {
    SetUpWithHelperAndFetchHandlerType(
        is_parent_frame_secure,
        ServiceWorkerVersion::FetchHandlerType::kNotSkippable);
  }

  void SetUpWithHelperAndFetchHandlerType(
      bool is_parent_frame_secure,
      ServiceWorkerVersion::FetchHandlerType fetch_handler_type) {
    helper_ = std::make_unique<EmbeddedWorkerTestHelper>(base::FilePath());
    auto* fetch_handler_worker =
        helper_->AddNewPendingInstanceClient<FetchHandlerInstanceClient>(
            helper_.get());
    fetch_handler_worker->set_fetch_handler_type(fetch_handler_type);

    // A new unstored registration/version.
    scope_ = GURL("https://host/scope/");
    script_url_ = GURL("https://host/script.js");
    blink::mojom::ServiceWorkerRegistrationOptions options;
    options.scope = scope_;
    registration_ = ServiceWorkerRegistration::Create(
        options,
        blink::StorageKey::CreateFirstParty(url::Origin::Create(scope_)), 1L,
        context()->AsWeakPtr(), blink::mojom::AncestorFrameType::kNormalFrame);
    version_ = new ServiceWorkerVersion(
        registration_.get(), script_url_, blink::mojom::ScriptType::kClassic,
        1L, mojo::PendingRemote<storage::mojom::ServiceWorkerLiveVersionRef>(),
        context()->AsWeakPtr(),
        /*creator_network_restrictions_id=*/std::nullopt,
        /*network_restrictions_id=*/std::nullopt, PolicyContainerPolicies());
    version_->SetPolicyContainerHost(
        base::MakeRefCounted<PolicyContainerHost>(PolicyContainerPolicies()));

    std::vector<storage::mojom::ServiceWorkerResourceRecordPtr> records;
    records.push_back(WriteToDiskCacheSync(
        context()->GetStorageControl(), version_->script_url(),
        {} /* headers */, "I'm a body", "I'm a meta data"));
    version_->script_cache_map()->SetResources(records);
    version_->SetMainScriptResponse(
        EmbeddedWorkerTestHelper::CreateMainScriptResponse());

    // An empty host.
    ScopedServiceWorkerClient service_worker_client =
        helper_->context()
            ->service_worker_client_owner()
            .CreateServiceWorkerClientForWindow(is_parent_frame_secure,
                                                FrameTreeNodeId(1));
    service_worker_client_ = service_worker_client.AsWeakPtr();
    service_worker_clients_.push_back(std::move(service_worker_client));
  }

  void TearDown() override {
    version_ = nullptr;
    registration_ = nullptr;
    helper_.reset();
  }

  ServiceWorkerContextCore* context() const { return helper_->context(); }

  void CloseRemotes() { service_worker_clients_.clear(); }

  void StoreRegistrationSync(ServiceWorkerVersion* version) {
    std::optional<blink::ServiceWorkerStatusCode> store_status;
    base::RunLoop loop;
    context()->registry().StoreRegistration(
        registration_.get(), version,
        ReceiveServiceWorkerStatus(&store_status, loop.QuitClosure()));
    loop.Run();
    ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk, store_status);
  }

  scoped_refptr<ServiceWorkerVersion> SetUpActiveAndWaitingVersions(
      ServiceWorkerVersion::Status active_status,
      bool skip_waiting) {
    version_->set_fetch_handler_type(
        ServiceWorkerVersion::FetchHandlerType::kNotSkippable);
    version_->SetStatus(active_status);
    registration_->SetActiveVersion(version_);

    auto waiting_version = base::MakeRefCounted<ServiceWorkerVersion>(
        registration_.get(), GURL("https://host/script_v2.js"),
        blink::mojom::ScriptType::kClassic, 2L,
        mojo::PendingRemote<storage::mojom::ServiceWorkerLiveVersionRef>(),
        context()->AsWeakPtr(),
        /*creator_network_restrictions_id=*/std::nullopt,
        /*network_restrictions_id=*/std::nullopt, PolicyContainerPolicies());
    waiting_version->SetPolicyContainerHost(
        base::MakeRefCounted<PolicyContainerHost>(PolicyContainerPolicies()));
    std::vector<storage::mojom::ServiceWorkerResourceRecordPtr> records;
    records.push_back(WriteToDiskCacheSync(
        context()->GetStorageControl(), waiting_version->script_url(),
        /*headers=*/{}, "I'm a body", "I'm a meta data"));
    waiting_version->script_cache_map()->SetResources(records);
    waiting_version->SetMainScriptResponse(
        EmbeddedWorkerTestHelper::CreateMainScriptResponse());
    waiting_version->set_fetch_handler_type(
        ServiceWorkerVersion::FetchHandlerType::kNotSkippable);
    waiting_version->set_skip_waiting(skip_waiting);
    waiting_version->SetStatus(ServiceWorkerVersion::INSTALLED);
    registration_->SetWaitingVersion(waiting_version);

    StoreRegistrationSync(waiting_version.get());
    return waiting_version;
  }

 protected:
  BrowserTaskEnvironment task_environment_;
  std::unique_ptr<EmbeddedWorkerTestHelper> helper_;
  scoped_refptr<ServiceWorkerRegistration> registration_;
  scoped_refptr<ServiceWorkerVersion> version_;
  base::WeakPtr<ServiceWorkerClient> service_worker_client_;
  std::unique_ptr<net::URLRequestContext> url_request_context_;
  net::TestDelegate url_request_delegate_;
  GURL scope_;
  GURL script_url_;
  std::vector<ScopedServiceWorkerClient> service_worker_clients_;
};

// A test ContentBrowserClient that unconditionally denies Service Worker access
// to simulate the embedder blocking the Service Worker.
class DisallowServiceWorkerContentBrowserClient
    : public TestContentBrowserClient {
 public:
  DisallowServiceWorkerContentBrowserClient() = default;
  AllowServiceWorkerResult AllowServiceWorker(
      const GURL& scope,
      const net::SiteForCookies& site_for_cookies,
      const std::optional<url::Origin>& top_frame_origin,
      const blink::StorageKey& storage_key,
      const GURL& script_url,
      content::BrowserContext* context) override {
    return AllowServiceWorkerResult::No();
  }
};

TEST_F(ServiceWorkerControlleeRequestHandlerTest, Basic) {
  // Prepare a valid version and registration.
  version_->set_fetch_handler_type(
      ServiceWorkerVersion::FetchHandlerType::kNotSkippable);
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration_->SetActiveVersion(version_);
  {
    base::RunLoop loop;
    context()->registry().StoreRegistration(
        registration_.get(), version_.get(),
        base::BindOnce(
            [](base::OnceClosure closure,
               blink::ServiceWorkerStatusCode status) {
              ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk, status);
              std::move(closure).Run();
            },
            loop.QuitClosure()));
    loop.Run();
  }

  // Conduct a main resource load.
  ServiceWorkerRequestTestResources test_resources(
      this, GURL("https://host/scope/doc"),
      network::mojom::RequestDestination::kDocument);
  test_resources.MaybeCreateLoader();
  EXPECT_FALSE(test_resources.loader());

  test_resources.WaitLoader();

  EXPECT_TRUE(test_resources.loader());
  EXPECT_TRUE(version_->HasControllee());

  test_resources.ResetHandler();
}

TEST_F(ServiceWorkerControlleeRequestHandlerTest, DoesNotExist) {
  // No version and registration exists in the scope.

  // Conduct a main resource load.
  ServiceWorkerRequestTestResources test_resources(
      this, GURL("https://host/scope/doc"),
      network::mojom::RequestDestination::kDocument);
  test_resources.MaybeCreateLoader();
  EXPECT_FALSE(test_resources.loader());

  test_resources.WaitLoader();

  EXPECT_FALSE(test_resources.loader());
  EXPECT_FALSE(version_->HasControllee());
  test_resources.ResetHandler();
}

TEST_F(ServiceWorkerControlleeRequestHandlerTest, Error) {
  // Disabling the storage makes looking up the registration return an error.
  context()->registry().DisableStorageForTesting(base::DoNothing());

  // Conduct a main resource load.
  ServiceWorkerRequestTestResources test_resources(
      this, GURL("https://host/scope/doc"),
      network::mojom::RequestDestination::kDocument);
  test_resources.MaybeCreateLoader();
  EXPECT_FALSE(test_resources.loader());

  test_resources.WaitLoader();

  EXPECT_FALSE(test_resources.loader());
  EXPECT_FALSE(version_->HasControllee());
  test_resources.ResetHandler();
}

TEST_F(ServiceWorkerControlleeRequestHandlerTest, DisallowServiceWorker) {
  DisallowServiceWorkerContentBrowserClient test_browser_client;
  ContentBrowserClient* old_browser_client =
      SetBrowserClientForTesting(&test_browser_client);

  // Store an activated worker.
  version_->set_fetch_handler_type(
      ServiceWorkerVersion::FetchHandlerType::kNotSkippable);
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration_->SetActiveVersion(version_);
  base::RunLoop loop;
  context()->registry().StoreRegistration(
      registration_.get(), version_.get(),
      base::BindLambdaForTesting(
          [&loop](blink::ServiceWorkerStatusCode status) { loop.Quit(); }));
  loop.Run();

  // Conduct a main resource load.
  ServiceWorkerRequestTestResources test_resources(
      this, GURL("https://host/scope/doc"),
      network::mojom::RequestDestination::kDocument);
  test_resources.MaybeCreateLoader();
  EXPECT_FALSE(test_resources.loader());

  test_resources.WaitLoader();

  // Verify we did not use the worker.
  EXPECT_FALSE(test_resources.loader());
  EXPECT_FALSE(version_->HasControllee());

  SetBrowserClientForTesting(old_browser_client);
}

// When the embedder disallows the service worker, the registration loaded
// from storage during navigation should not be associated with the client as
// a matching registration. Otherwise navigator.serviceWorker.ready could
// resolve for a client the embedder intended to block.
TEST_F(ServiceWorkerControlleeRequestHandlerTest,
       DisallowServiceWorkerDoesNotAddMatchingRegistration) {
  DisallowServiceWorkerContentBrowserClient test_browser_client;
  ContentBrowserClient* old_browser_client =
      SetBrowserClientForTesting(&test_browser_client);

  // Store an activated worker.
  version_->set_fetch_handler_type(
      ServiceWorkerVersion::FetchHandlerType::kNotSkippable);
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration_->SetActiveVersion(version_);
  base::RunLoop loop;
  context()->registry().StoreRegistration(
      registration_.get(), version_.get(),
      base::BindLambdaForTesting(
          [&loop](blink::ServiceWorkerStatusCode status) { loop.Quit(); }));
  loop.Run();
  // Drop the live references so the registration must be loaded from storage
  // by FindRegistrationForClientUrl rather than picked up via
  // SyncMatchingRegistrations.
  int64_t registration_id = registration_->id();
  version_ = nullptr;
  registration_ = nullptr;
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !context()->GetLiveRegistration(registration_id); }));

  // Conduct a main resource load.
  ServiceWorkerRequestTestResources test_resources(
      this, GURL("https://host/scope/doc"),
      network::mojom::RequestDestination::kDocument);
  test_resources.MaybeCreateLoader();
  test_resources.WaitLoader();

  // Verify we did not use the worker and did not expose the registration to
  // the client.
  EXPECT_FALSE(test_resources.loader());
  EXPECT_FALSE(service_worker_client_->controller());
  EXPECT_FALSE(service_worker_client_->MatchRegistration());

  SetBrowserClientForTesting(old_browser_client);
}

TEST_F(ServiceWorkerControlleeRequestHandlerTest, InsecureContext) {
  // Reset the provider host as insecure.
  SetUpWithHelper(/*is_parent_frame_secure=*/false);

  // Store an activated worker.
  version_->set_fetch_handler_type(
      ServiceWorkerVersion::FetchHandlerType::kNotSkippable);
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration_->SetActiveVersion(version_);
  base::RunLoop loop;
  context()->registry().StoreRegistration(
      registration_.get(), version_.get(),
      base::BindLambdaForTesting(
          [&loop](blink::ServiceWorkerStatusCode status) { loop.Quit(); }));
  loop.Run();

  // Conduct a main resource load.
  ServiceWorkerRequestTestResources test_resources(
      this, GURL("https://host/scope/doc"),
      network::mojom::RequestDestination::kDocument);
  test_resources.MaybeCreateLoader();
  EXPECT_FALSE(test_resources.loader());
  EXPECT_FALSE(version_->HasControllee());
  test_resources.WaitLoader();

  // Verify we did not use the worker.
  EXPECT_FALSE(test_resources.loader());
  EXPECT_FALSE(version_->HasControllee());
}

TEST_F(ServiceWorkerControlleeRequestHandlerTest, ActivateWaitingVersion) {
  // Store a registration that is installed but not activated yet.
  version_->set_fetch_handler_type(
      ServiceWorkerVersion::FetchHandlerType::kNotSkippable);
  version_->SetStatus(ServiceWorkerVersion::INSTALLED);
  registration_->SetWaitingVersion(version_);
  base::RunLoop loop;
  context()->registry().StoreRegistration(
      registration_.get(), version_.get(),
      base::BindLambdaForTesting(
          [&loop](blink::ServiceWorkerStatusCode status) { loop.Quit(); }));
  loop.Run();

  // Conduct a main resource load.
  ServiceWorkerRequestTestResources test_resources(
      this, GURL("https://host/scope/doc"),
      network::mojom::RequestDestination::kDocument);
  test_resources.MaybeCreateLoader();
  EXPECT_FALSE(test_resources.loader());
  EXPECT_FALSE(version_->HasControllee());

  test_resources.WaitLoader();

  EXPECT_EQ(ServiceWorkerVersion::ACTIVATED, version_->status());
  EXPECT_TRUE(test_resources.loader());
  EXPECT_TRUE(version_->HasControllee());

  test_resources.ResetHandler();
}

TEST_F(ServiceWorkerControlleeRequestHandlerTest,
       DestroyHandlerDuringActivateWaitingVersion) {
  scoped_refptr<ServiceWorkerVersion> waiting_version =
      SetUpActiveAndWaitingVersions(ServiceWorkerVersion::ACTIVATING,
                                    /*skip_waiting=*/true);

  ServiceWorkerRequestTestResources test_resources(
      this, GURL("https://host/scope/doc"),
      network::mojom::RequestDestination::kDocument);

  // Destroy the request handler synchronously when the retiring active version
  // transitions to REDUNDANT during ActivateWaitingVersionWhenReady().
  bool status_change_callback_called = false;
  version_->RegisterStatusChangeCallback(base::BindLambdaForTesting([&]() {
    status_change_callback_called = true;
    test_resources.ResetHandler();
  }));

  test_resources.MaybeCreateLoader();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return waiting_version->status() == ServiceWorkerVersion::ACTIVATED;
  }));

  EXPECT_TRUE(status_change_callback_called);
  EXPECT_FALSE(test_resources.loader_callback_called());
  EXPECT_EQ(ServiceWorkerVersion::REDUNDANT, version_->status());
  EXPECT_EQ(waiting_version.get(), registration_->active_version());
  EXPECT_EQ(ServiceWorkerVersion::ACTIVATED, waiting_version->status());
  EXPECT_FALSE(service_worker_client_->controller());

  // Verify a subsequent navigation still succeeds and is controlled by the
  // newly activated version.
  ServiceWorkerRequestTestResources next_resources(
      this, GURL("https://host/scope/doc"),
      network::mojom::RequestDestination::kDocument);
  next_resources.MaybeCreateLoader();
  next_resources.WaitLoader();

  EXPECT_TRUE(next_resources.loader());
  EXPECT_EQ(waiting_version.get(), service_worker_client_->controller());
  next_resources.ResetHandler();
}

TEST_F(ServiceWorkerControlleeRequestHandlerTest,
       DestroyHandlerDuringServiceWorkerAccessedCallback) {
  version_->set_fetch_handler_type(
      ServiceWorkerVersion::FetchHandlerType::kNotSkippable);
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration_->SetActiveVersion(version_);
  StoreRegistrationSync(version_.get());
  int64_t registration_id = registration_->id();
  version_ = nullptr;
  registration_ = nullptr;
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !context()->GetLiveRegistration(registration_id); }));

  ServiceWorkerRequestTestResources test_resources(
      this, GURL("https://host/scope/doc"),
      network::mojom::RequestDestination::kDocument);
  bool accessed_callback_called = false;
  base::RunLoop accessed_loop;
  test_resources.SetHandler(
      std::make_unique<ServiceWorkerControlleeRequestHandler>(
          context()->AsWeakPtr(),
          /*fetch_event_client_id=*/"", service_worker_client_,
          /*skip_service_worker=*/false,
          base::BindLambdaForTesting(
              [&](const GURL& scope, AllowServiceWorkerResult allowed) {
                accessed_callback_called = true;
                test_resources.ResetHandler();
                accessed_loop.Quit();
              })));

  test_resources.MaybeCreateLoader();
  accessed_loop.Run();

  EXPECT_TRUE(accessed_callback_called);
  EXPECT_FALSE(test_resources.loader_callback_called());
  EXPECT_FALSE(service_worker_client_->controller());
  EXPECT_FALSE(service_worker_client_->MatchRegistration());
}

TEST_F(ServiceWorkerControlleeRequestHandlerTest,
       RegistrationDeletedWhileWaitingForActivation) {
  version_->set_fetch_handler_type(
      ServiceWorkerVersion::FetchHandlerType::kNotSkippable);
  version_->SetStatus(ServiceWorkerVersion::ACTIVATING);
  registration_->SetActiveVersion(version_);
  StoreRegistrationSync(version_.get());

  // Keep an existing controllee on `version_` so DeleteAndClearWhenReady()
  // marks `registration_` as uninstalling without immediately clearing it.
  ScopedServiceWorkerClient existing_client =
      CreateServiceWorkerClient(context(), GURL("https://host/scope/existing"));
  existing_client->SetControllerRegistration(registration_,
                                             /*notify_controllerchange=*/false);
  service_worker_clients_.push_back(std::move(existing_client));

  ServiceWorkerRequestTestResources test_resources(
      this, GURL("https://host/scope/doc"),
      network::mojom::RequestDestination::kDocument);
  base::RunLoop accessed_loop;
  test_resources.SetHandler(
      std::make_unique<ServiceWorkerControlleeRequestHandler>(
          context()->AsWeakPtr(),
          /*fetch_event_client_id=*/"", service_worker_client_,
          /*skip_service_worker=*/false,
          base::BindLambdaForTesting(
              [&](const GURL& scope, AllowServiceWorkerResult allowed) {
                accessed_loop.Quit();
              })));

  test_resources.MaybeCreateLoader();
  accessed_loop.Run();
  ASSERT_FALSE(test_resources.loader_callback_called());

  registration_->DeleteAndClearWhenReady(
      ServiceWorkerRegistration::DeleteInitiator::kTest);
  ASSERT_TRUE(registration_->is_deleted());

  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  EXPECT_TRUE(test_resources.loader_callback_called());
  EXPECT_FALSE(test_resources.loader());
  EXPECT_FALSE(service_worker_client_->controller());
}

TEST_F(ServiceWorkerControlleeRequestHandlerTest,
       DestroyHandlerDuringEmptyFetchHandlerCompletion) {
  base::HistogramTester histogram_tester;
  ServiceWorkerControlleeRequestHandler::
      SetStartServiceWorkerForEmptyFetchHandlerDurationForTesting(0);
  base::ScopedClosureRunner restore_duration(base::BindLambdaForTesting([]() {
    ServiceWorkerControlleeRequestHandler::
        SetStartServiceWorkerForEmptyFetchHandlerDurationForTesting(
            ServiceWorkerControlleeRequestHandler::
                kStartServiceWorkerForEmptyFetchHandlerDurationInMs);
  }));

  version_->set_fetch_handler_type(
      ServiceWorkerVersion::FetchHandlerType::kEmptyFetchHandler);
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration_->SetActiveVersion(version_);
  StoreRegistrationSync(version_.get());

  ServiceWorkerRequestTestResources test_resources(
      this, GURL("https://host/scope/doc"),
      network::mojom::RequestDestination::kDocument);
  test_resources.SetOnLoaderCallback(
      base::BindLambdaForTesting([&]() { test_resources.ResetHandler(); }));

  test_resources.MaybeCreateLoader();
  test_resources.WaitLoader();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return version_->running_status() == blink::EmbeddedWorkerStatus::kRunning;
  }));

  EXPECT_TRUE(test_resources.loader_callback_called());
  EXPECT_EQ(version_.get(), service_worker_client_->controller());
  histogram_tester.ExpectUniqueSample(
      "ServiceWorker.FetchHandler.SkipReason",
      ServiceWorkerControlleeRequestHandler::FetchHandlerSkipReason::
          kSkippedForEmptyFetchHandler,
      1);
}

// Test that an installing registration is associated with a provider host.
TEST_F(ServiceWorkerControlleeRequestHandlerTest, InstallingRegistration) {
  // Create an installing registration.
  version_->SetStatus(ServiceWorkerVersion::INSTALLING);
  version_->set_fetch_handler_type(
      ServiceWorkerVersion::FetchHandlerType::kNotSkippable);
  registration_->SetInstallingVersion(version_);
  context()->registry().NotifyInstallingRegistration(registration_.get());

  // Conduct a main resource load.
  ServiceWorkerRequestTestResources test_resources(
      this, GURL("https://host/scope/doc"),
      network::mojom::RequestDestination::kDocument);
  test_resources.MaybeCreateLoader();

  test_resources.WaitLoader();

  // The handler should have fallen back to network and destroyed the job. The
  // provider host should not be controlled. However it should add the
  // registration as a matching registration so it can be used for .ready and
  // claim().
  EXPECT_FALSE(test_resources.loader());
  EXPECT_FALSE(version_->HasControllee());
  EXPECT_FALSE(service_worker_client_->controller());
  EXPECT_EQ(registration_.get(), service_worker_client_->MatchRegistration());
}

// Test to not regress crbug/414118.
TEST_F(ServiceWorkerControlleeRequestHandlerTest, DeletedContainerHost) {
  // Store a registration so the call to FindRegistrationForDocument will read
  // from the database.
  version_->set_fetch_handler_type(
      ServiceWorkerVersion::FetchHandlerType::kNotSkippable);
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration_->SetActiveVersion(version_);
  base::RunLoop loop;
  context()->registry().StoreRegistration(
      registration_.get(), version_.get(),
      base::BindLambdaForTesting(
          [&loop](blink::ServiceWorkerStatusCode status) { loop.Quit(); }));
  loop.Run();
  version_ = nullptr;
  registration_ = nullptr;

  // Conduct a main resource load.
  ServiceWorkerRequestTestResources test_resources(
      this, GURL("https://host/scope/doc"),
      network::mojom::RequestDestination::kDocument);
  test_resources.MaybeCreateLoader();
  EXPECT_FALSE(test_resources.loader());

  // Shouldn't crash if the ProviderHost is deleted prior to completion of
  // the database lookup.
  CloseRemotes();
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(service_worker_client_);
  EXPECT_FALSE(test_resources.loader());
}

TEST_F(ServiceWorkerControlleeRequestHandlerTest, SkipServiceWorker) {
  // Store an activated worker.
  version_->set_fetch_handler_type(
      ServiceWorkerVersion::FetchHandlerType::kNotSkippable);
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration_->SetActiveVersion(version_);
  base::RunLoop loop;
  context()->registry().StoreRegistration(
      registration_.get(), version_.get(),
      base::BindLambdaForTesting(
          [&loop](blink::ServiceWorkerStatusCode status) { loop.Quit(); }));
  loop.Run();

  // Create an interceptor that skips service workers.
  ServiceWorkerRequestTestResources test_resources(
      this, GURL("https://host/scope/doc"),
      network::mojom::RequestDestination::kDocument);
  test_resources.SetHandler(
      std::make_unique<ServiceWorkerControlleeRequestHandler>(
          context()->AsWeakPtr(),
          /*fetch_event_client_id=*/"", service_worker_client_,
          /*skip_service_worker=*/true, base::DoNothing()));

  // Conduct a main resource load.
  test_resources.MaybeCreateLoader();
  EXPECT_FALSE(test_resources.loader());

  test_resources.WaitLoader();

  // Verify we did not use the worker.
  EXPECT_FALSE(test_resources.loader());
  EXPECT_FALSE(version_->HasControllee());

  // The host should still have the correct URL.
  EXPECT_EQ(GURL("https://host/scope/doc"), service_worker_client_->url());
}

// Tests interception after the context core has been destroyed and the provider
// host is transferred to a new context.
// TODO(crbug.com/41409843): Remove this test when transferring contexts is
// removed.
TEST_F(ServiceWorkerControlleeRequestHandlerTest, NullContext) {
  // Store an activated worker.
  version_->set_fetch_handler_type(
      ServiceWorkerVersion::FetchHandlerType::kNotSkippable);
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration_->SetActiveVersion(version_);
  base::RunLoop loop;
  context()->registry().StoreRegistration(
      registration_.get(), version_.get(),
      base::BindLambdaForTesting(
          [&loop](blink::ServiceWorkerStatusCode status) { loop.Quit(); }));
  loop.Run();

  // Create an interceptor.
  ServiceWorkerRequestTestResources test_resources(
      this, GURL("https://host/scope/doc"),
      network::mojom::RequestDestination::kDocument);
  test_resources.SetHandler(
      std::make_unique<ServiceWorkerControlleeRequestHandler>(
          context()->AsWeakPtr(), /*fetch_event_client_id=*/"",
          service_worker_client_, /*skip_service_worker=*/false,
          base::DoNothing()));

  // Destroy the context and make a new one.
  DeleteAndStartOverWaiter delete_and_start_over_waiter(
      *helper_->context_wrapper());
  helper_->context_wrapper()->DeleteAndStartOver();
  delete_and_start_over_waiter.Wait();

  // Conduct a main resource load. The loader won't be created because the
  // interceptor's context is now null.
  test_resources.MaybeCreateLoader();
  EXPECT_FALSE(test_resources.loader());

  // Since the interceptor's context is now null, `test_resources.WaitLoader()`
  // won't finish.  Use RunUntilIdle() instead.
  base::RunLoop().RunUntilIdle();

  // Verify we did not use the worker.
  EXPECT_FALSE(test_resources.loader());
  EXPECT_FALSE(version_->HasControllee());

  // The host should still have the correct URL.
  EXPECT_EQ(GURL("https://host/scope/doc"), service_worker_client_->url());
}

// Verifies that when synthetic response interception is enabled for the URL, a
// real service worker with an empty skippable fetch handler still skips
// `ServiceWorkerMainResourceLoader` creation via `CompleteWithoutLoader()`,
// whereas a synthetic registration (`id <=
// kSyntheticResponseServiceWorkerRegistrationId`) creates the loader
// (crbug.com/582423396).
TEST_F(ServiceWorkerControlleeRequestHandlerTest,
       SyntheticResponseSkipsRealSkippableRegistration) {
  class SyntheticResponseContentBrowserClient
      : public TestContentBrowserClient {
   public:
    bool IsServiceWorkerSyntheticResponseAllowed(BrowserContext*,
                                                 const GURL&) override {
      return true;
    }
  };

  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      blink::features::kServiceWorkerSyntheticResponse);
  SyntheticResponseContentBrowserClient test_browser_client;
  ContentBrowserClient* old_browser_client =
      SetBrowserClientForTesting(&test_browser_client);
  base::ScopedClosureRunner restore_client(base::BindLambdaForTesting(
      [&]() { SetBrowserClientForTesting(old_browser_client); }));

  context()->registry().WaitForRegistrationsInitializedForTest();

  // 1. Real skippable service worker (`id >= 0`, `kEmptyFetchHandler`) must
  // assign the controller and skip loader creation despite synthetic response
  // eligibility on the outermost main frame.
  version_->set_fetch_handler_type(
      ServiceWorkerVersion::FetchHandlerType::kEmptyFetchHandler);
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration_->SetActiveVersion(version_);
  base::RunLoop store_loop;
  context()->registry().StoreRegistration(
      registration_.get(), version_.get(),
      base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
        EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk, status);
        store_loop.Quit();
      }));
  store_loop.Run();

  ServiceWorkerRequestTestResources real_resources(
      this, GURL("https://host/scope/doc"),
      network::mojom::RequestDestination::kDocument);
  real_resources.MaybeCreateLoader(/*is_outermost_main_frame=*/true,
                                   helper_->browser_context());
  real_resources.WaitLoader();

  EXPECT_FALSE(real_resources.loader());
  EXPECT_EQ(version_.get(), service_worker_client_->controller());
  histogram_tester.ExpectUniqueSample(
      "ServiceWorker.FetchHandler.SkipReason",
      ServiceWorkerControlleeRequestHandler::FetchHandlerSkipReason::
          kSkippedForEmptyFetchHandler,
      1);

  // 2. Positive control: an origin with no real registration falls back to a
  // synthetic registration (`kNoHandler`) and creates the loader, confirming
  // `needs_interception_for_synthetic_response_` was active above.
  ServiceWorkerRequestTestResources synthetic_resources(
      this, GURL("https://no-sw.host/scope/doc"),
      network::mojom::RequestDestination::kDocument);
  synthetic_resources.MaybeCreateLoader(/*is_outermost_main_frame=*/true,
                                        helper_->browser_context());
  synthetic_resources.WaitLoader();

  EXPECT_TRUE(synthetic_resources.loader());
  histogram_tester.ExpectTotalCount("ServiceWorker.FetchHandler.SkipReason", 1);
}

#if BUILDFLAG(ENABLE_OFFLINE_PAGES)
TEST_F(ServiceWorkerControlleeRequestHandlerTest, FallbackWithOfflineHeader) {
  version_->set_fetch_handler_type(
      ServiceWorkerVersion::FetchHandlerType::kNotSkippable);
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration_->SetActiveVersion(version_);
  base::RunLoop loop;
  context()->registry().StoreRegistration(
      registration_.get(), version_.get(),
      base::BindLambdaForTesting(
          [&loop](blink::ServiceWorkerStatusCode status) { loop.Quit(); }));
  loop.Run();
  version_.reset();
  registration_.reset();

  ServiceWorkerRequestTestResources test_resources(
      this, GURL("https://host/scope/doc"),
      network::mojom::RequestDestination::kDocument);
  // Sets an offline header to indicate force loading offline page.
  test_resources.request()->SetExtraRequestHeaderByName(
      "X-Chrome-offline", "reason=download", true);
  test_resources.MaybeCreateLoader();
  test_resources.WaitLoader();
  EXPECT_FALSE(test_resources.loader());
}

TEST_F(ServiceWorkerControlleeRequestHandlerTest, FallbackWithNoOfflineHeader) {
  version_->set_fetch_handler_type(
      ServiceWorkerVersion::FetchHandlerType::kNotSkippable);
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration_->SetActiveVersion(version_);
  base::RunLoop loop;
  context()->registry().StoreRegistration(
      registration_.get(), version_.get(),
      base::BindLambdaForTesting(
          [&loop](blink::ServiceWorkerStatusCode status) { loop.Quit(); }));
  loop.Run();
  version_.reset();
  registration_.reset();

  ServiceWorkerRequestTestResources test_resources(
      this, GURL("https://host/scope/doc"),
      network::mojom::RequestDestination::kDocument);
  // Empty offline header value should not cause fallback.
  test_resources.request()->SetExtraRequestHeaderByName("X-Chrome-offline", "",
                                                        true);
  test_resources.MaybeCreateLoader();
  test_resources.WaitLoader();
  EXPECT_TRUE(test_resources.loader());
}
#endif  // BUILDFLAG(ENABLE_OFFLINE_PAGE)

}  // namespace service_worker_controllee_request_handler_unittest
}  // namespace content
