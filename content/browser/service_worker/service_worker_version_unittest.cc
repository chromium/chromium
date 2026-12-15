// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/service_worker/service_worker_version.h"

#include <stdint.h>

#include <limits>
#include <memory>
#include <tuple>
#include <type_traits>
#include <utility>

#include "base/check_deref.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/simple_test_tick_clock.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/uuid.h"
#include "build/android_buildflags.h"
#include "build/build_config.h"
#include "content/browser/renderer_host/frame_tree_node.h"
#include "content/browser/renderer_host/policy_container_host.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/renderer_host/render_widget_host_impl.h"
#include "content/browser/service_worker/embedded_worker_test_helper.h"
#include "content/browser/service_worker/fake_embedded_worker_instance_client.h"
#include "content/browser/service_worker/fake_service_worker.h"
#include "content/browser/service_worker/service_worker_client.h"
#include "content/browser/service_worker/service_worker_context_core.h"
#include "content/browser/service_worker/service_worker_context_wrapper_test_api.h"
#include "content/browser/service_worker/service_worker_hid_delegate_observer.h"
#include "content/browser/service_worker/service_worker_info.h"
#include "content/browser/service_worker/service_worker_metrics.h"
#include "content/browser/service_worker/service_worker_ping_controller.h"
#include "content/browser/service_worker/service_worker_process_manager.h"
#include "content/browser/service_worker/service_worker_registration.h"
#include "content/browser/service_worker/service_worker_security_utils.h"
#include "content/browser/service_worker/service_worker_test_utils.h"
#include "content/browser/storage_partition_impl.h"
#include "content/common/features.h"
#include "content/public/browser/service_worker_external_request_result.h"
#include "content/public/browser/service_worker_external_request_timeout_type.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_content_browser_client.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_service.mojom.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/web_contents_tester.h"
#include "content/test/test_render_view_host.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "net/base/test_completion_callback.h"
#include "net/cookies/site_for_cookies.h"
#include "services/metrics/public/cpp/ukm_recorder.h"
#include "services/network/public/mojom/cross_origin_embedder_policy.mojom-shared.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/common/service_worker/embedded_worker_status.h"
#include "third_party/blink/public/common/service_worker/service_worker_router_rule.h"
#include "third_party/blink/public/common/service_worker/service_worker_types.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/mojom/service_worker/service_worker.mojom.h"
#include "third_party/blink/public/mojom/service_worker/service_worker_ancestor_frame_type.mojom.h"
#include "third_party/blink/public/mojom/service_worker/service_worker_event_status.mojom.h"
#include "third_party/blink/public/mojom/service_worker/service_worker_installed_scripts_manager.mojom.h"
#include "third_party/blink/public/mojom/service_worker/service_worker_registration.mojom.h"
#include "third_party/blink/public/mojom/service_worker/service_worker_registration_options.mojom.h"
#include "ui/gfx/geometry/size.h"

#if BUILDFLAG(IS_ANDROID)
#include "content/public/common/content_features.h"
#include "third_party/blink/public/common/features.h"
#endif  // BUILDFLAG(IS_ANDROID)

#if !BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_DESKTOP_ANDROID)
#include "content/browser/service_worker/service_worker_usb_delegate_observer.h"
#endif  // !BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_DESKTOP_ANDROID)

namespace content {
namespace service_worker_version_unittest {

using ::blink::mojom::ServiceWorkerClientInfoPtr;

constexpr base::TimeDelta kTestTimeoutBeyondRequestTimeout =
    // Value of kRequestTimeout in service_worker_version.cc
    base::Minutes(5) +
    // A little past that.
    base::Minutes(1);

base::OnceCallback<void()> VerifyCalled(
    bool* called,
    base::OnceClosure quit_closure = base::OnceClosure()) {
  return base::BindOnce(
      [](bool* called, base::OnceClosure quit_closure) {
        *called = true;
        if (!quit_closure.is_null())
          std::move(quit_closure).Run();
      },
      called, std::move(quit_closure));
}

void ObserveStatusChanges(ServiceWorkerVersion* version,
                          std::vector<ServiceWorkerVersion::Status>* statuses) {
  statuses->push_back(version->status());
  version->RegisterStatusChangeCallback(base::BindOnce(
      &ObserveStatusChanges, base::Unretained(version), statuses));
}

base::Time GetYesterday() {
  return base::Time::Now() - base::Days(1) - base::Seconds(1);
}

enum class StorageKeyTestCase {
  kFirstParty,
  kThirdParty,
};

class DisallowServiceWorkerWithLogsContentBrowserClient
    : public TestContentBrowserClient {
 public:
  struct AllowServiceWorkerCallLog {
    AllowServiceWorkerCallLog(
        const GURL& scope,
        const net::SiteForCookies& site_for_cookies,
        const std::optional<url::Origin>& top_frame_origin,
        const blink::StorageKey& storage_key,
        const GURL& script_url)
        : scope(scope),
          site_for_cookies(site_for_cookies),
          top_frame_origin(top_frame_origin),
          storage_key(storage_key),
          script_url(script_url) {}
    const GURL scope;
    const net::SiteForCookies site_for_cookies;
    const std::optional<url::Origin> top_frame_origin;
    const blink::StorageKey storage_key;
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
    logs_.emplace_back(scope, site_for_cookies, top_frame_origin, storage_key,
                       script_url);
    return AllowServiceWorkerResult::No();
  }

  const std::vector<AllowServiceWorkerCallLog>& logs() const { return logs_; }

 private:
  std::vector<AllowServiceWorkerCallLog> logs_;
};

class ServiceWorkerVersionTest
    : public testing::Test,
      public testing::WithParamInterface<StorageKeyTestCase> {
 public:
  ServiceWorkerVersionTest(const ServiceWorkerVersionTest&) = delete;
  ServiceWorkerVersionTest& operator=(const ServiceWorkerVersionTest&) = delete;

 protected:
  using FetchHandlerExistence = blink::mojom::FetchHandlerExistence;

  virtual blink::mojom::AncestorFrameType GetAncestorFrameType() const {
    return blink::mojom::AncestorFrameType::kNormalFrame;
  }

  struct CachedMetadataUpdateListener : public ServiceWorkerVersion::Observer {
    CachedMetadataUpdateListener() = default;
    ~CachedMetadataUpdateListener() override = default;
    void OnCachedMetadataUpdated(ServiceWorkerVersion* version,
                                 size_t size) override {
      ++updated_count;
    }
    int updated_count = 0;
  };

  class NoWorkObserver : public ServiceWorkerVersion::Observer {
   public:
    explicit NoWorkObserver(ServiceWorkerVersion* version)
        : weak_version_(version->GetWeakPtr()) {
      version->AddObserver(this);
    }
    ~NoWorkObserver() override {
      if (is_observing_ && weak_version_) {
        weak_version_->RemoveObserver(this);
      }
    }
    void OnNoWork(ServiceWorkerVersion* version) override {
      EXPECT_TRUE(weak_version_);
      ++no_work_count_;
      is_observing_ = false;
      version->RemoveObserver(this);
    }
    int no_work_count() const { return no_work_count_; }

   private:
    base::WeakPtr<ServiceWorkerVersion> weak_version_;
    bool is_observing_ = true;
    int no_work_count_ = 0;
  };

  ServiceWorkerVersionTest()
      : task_environment_(BrowserTaskEnvironment::IO_MAINLOOP,
                          base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  void SetUp() override {
    helper_ = GetHelper();
    scope_ = GURL("https://www.example.com/test/");

    auto* storage_partition = static_cast<StoragePartitionImpl*>(
        helper_->browser_context()->GetStoragePartitionForUrl(scope_));
    ServiceWorkerContextWrapperTestApi(helper_->context_wrapper())
        .set_storage_partition(storage_partition);

    blink::mojom::ServiceWorkerRegistrationOptions options;
    options.scope = scope_;
    registration_ = CreateNewServiceWorkerRegistration(
        helper_->context()->registry(), options, GetTestStorageKey(scope_),
        GetAncestorFrameType());
    version_ = CreateNewServiceWorkerVersion(
        helper_->context()->registry(), registration_.get(),
        GURL("https://www.example.com/test/service_worker.js"),
        blink::mojom::ScriptType::kClassic);
    EXPECT_EQ(url::Origin::Create(scope_), version_->key().origin());
    std::vector<storage::mojom::ServiceWorkerResourceRecordPtr> records;
    records.push_back(WriteToDiskCacheWithIdSync(
        helper_->context()->GetStorageControl(), version_->script_url(), 10,
        {} /* headers */, "I'm a body", "I'm a meta data"));
    version_->script_cache_map()->SetResources(records);
    version_->SetMainScriptResponse(
        EmbeddedWorkerTestHelper::CreateMainScriptResponse());
    if (GetFetchHandlerType()) {
      version_->set_fetch_handler_type(*GetFetchHandlerType());
    }

    // Make the registration findable via storage functions.
    std::optional<blink::ServiceWorkerStatusCode> status;
    base::RunLoop run_loop;
    helper_->context()->registry().StoreRegistration(
        registration_.get(), version_.get(),
        ReceiveServiceWorkerStatus(&status, run_loop.QuitClosure()));
    run_loop.Run();
    ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk, status.value());
  }

  virtual std::unique_ptr<EmbeddedWorkerTestHelper> GetHelper() {
    return std::make_unique<EmbeddedWorkerTestHelper>(base::FilePath());
  }

  void TearDown() override {
    client_render_process_hosts_.clear();
    version_ = nullptr;
    registration_ = nullptr;
    helper_.reset();
  }

  bool IsPingActivated(ServiceWorkerVersion* version) const {
    return version->ping_controller_.IsActivated();
  }

  void StopTimeoutTimer(ServiceWorkerVersion* version) const {
    version->StopTimeoutTimer();
  }

  void ExpectNotInDeviceDelegateObservers(int64_t registration_id) {
    EXPECT_FALSE(helper_->context()
                     ->hid_delegate_observer()
                     ->registration_id_map()
                     .contains(registration_id));
#if !BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_DESKTOP_ANDROID)
    EXPECT_FALSE(helper_->context()
                     ->usb_delegate_observer()
                     ->registration_id_map()
                     .contains(registration_id));
#endif  // !BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_DESKTOP_ANDROID)
  }

  void ResetWorkerHost(ServiceWorkerVersion* version) const {
    version->worker_host_.reset();
  }

  void NotifyScriptEvaluationStart(ServiceWorkerVersion* version) {
    version->OnScriptEvaluationStart();
  }

  void NotifyStartSent(ServiceWorkerVersion* version,
                       blink::ServiceWorkerStatusCode status) {
    version->OnStartSent(status);
  }

  void SetEnforcedConnectionAllowlist() {
    PolicyContainerPolicies policies;
    policies.connection_allowlists.enforced.emplace();
    version_->SetPolicyContainerHost(
        base::MakeRefCounted<PolicyContainerHost>(std::move(policies)));
  }

  mojo::PendingReceiver<network::mojom::NetworkContext>
  BindUnservicedNetworkContext() {
    mojo::PendingRemote<network::mojom::NetworkContext> network_context;
    mojo::PendingReceiver<network::mojom::NetworkContext> receiver =
        network_context.InitWithNewPipeAndPassReceiver();
    helper_->context_wrapper()
        ->storage_partition()
        ->SetNetworkContextForTesting(std::move(network_context));
    return receiver;
  }

  bool RequestTermination(ServiceWorkerVersion* version) {
    return version->OnRequestTermination(
        /*observed_keepalive_sequence_number=*/0);
  }

  void SimulateDispatchEvent(ServiceWorkerMetrics::EventType event_type) {
    std::optional<blink::ServiceWorkerStatusCode> status;
    base::RunLoop run_loop;

    // Make sure worker is running.
    version_->RunAfterStartWorker(
        event_type,
        ReceiveServiceWorkerStatus(&status, run_loop.QuitClosure()));
    run_loop.Run();
    EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk, status.value());
    EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning,
              version_->running_status());

    // Start request, as if an event is being dispatched.
    ServiceWorkerRequestId request_id =
        version_->StartRequest(event_type, base::DoNothing());
    base::RunLoop().RunUntilIdle();

    // And finish request, as if a response to the event was received.
    EXPECT_TRUE(version_->FinishRequest(request_id, /*was_handled=*/true));
  }

  // Like SimulateDispatchEvent, but uses the functional event code path:
  // RunAfterStartWorkerForFunctionalEvent (step 5) and
  // StartRequestForFunctionalEvent (step 8).
  void SimulateDispatchFunctionalEvent(
      ServiceWorkerMetrics::EventType event_type,
      bool was_handled = true) {
    std::optional<blink::ServiceWorkerStatusCode> status;
    base::RunLoop run_loop;

    // Start worker via the functional event entrance.
    version_->RunAfterStartWorkerForFunctionalEvent(
        event_type,
        ReceiveServiceWorkerStatus(&status, run_loop.QuitClosure()));
    run_loop.Run();
    EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk, status.value());
    EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning,
              version_->running_status());

    // Start request with soft_update_on_completion flag.
    ServiceWorkerRequestId request_id =
        version_->StartRequestForFunctionalEvent(event_type, base::DoNothing());

    // And finish request, as if a response to the event was received.
    EXPECT_TRUE(version_->FinishRequest(request_id, was_handled));
  }

  // Accessors for private members — needed because TEST_P generates subclasses
  // and friend access doesn't inherit in C++.
  bool is_update_scheduled() const { return version_->is_update_scheduled_; }
  bool IsRegistrationStale() { return version_->IsRegistrationStale(); }
  bool HasStartCallbacks(ServiceWorkerVersion* version) const {
    return !version->start_callbacks_.empty();
  }

  static constexpr bool HasStrongInflightRequestKeyType() {
    using KeyType = decltype(ServiceWorkerVersion::inflight_requests_)::KeyType;
    using GeneratorType = decltype(ServiceWorkerVersion::request_id_generator_);
    return std::is_same_v<KeyType, ServiceWorkerRequestId> &&
           std::is_same_v<GeneratorType, ServiceWorkerRequestId::Generator>;
  }

  // Inserts a request with an explicit ID into `version_` so tests can
  // exercise IDs above INT32_MAX without iterating 2^31 times. Callers should
  // pass IDs distinct from any `StartRequest*()` IDs on the same `version_`.
  void AddInflightRequestWithId(
      ServiceWorkerRequestId request_id,
      ServiceWorkerMetrics::EventType event_type,
      ServiceWorkerVersion::StatusCallback error_callback,
      base::TimeDelta timeout,
      ServiceWorkerVersion::TimeoutBehavior timeout_behavior,
      std::optional<base::Uuid> external_uuid = std::nullopt) {
    ASSERT_TRUE(
        version_->running_status() == blink::EmbeddedWorkerStatus::kRunning ||
        version_->running_status() == blink::EmbeddedWorkerStatus::kStarting);
    base::TimeTicks expiration_time =
        version_->tick_clock_->NowTicks() + timeout;
    auto request = std::make_unique<ServiceWorkerVersion::InflightRequest>(
        std::move(error_callback), version_->clock_->Now(),
        version_->tick_clock_->NowTicks(), event_type, expiration_time,
        timeout_behavior);
    ServiceWorkerVersion::InflightRequest* request_rawptr = request.get();
    version_->inflight_requests_.AddWithID(std::move(request), request_id);
    if (!base::FeatureList::IsEnabled(
            features::kServiceWorkerInlineRequestTimeouts)) {
      auto [iter, inserted] = version_->request_timeouts_.emplace(
          request_id, expiration_time, timeout_behavior);
      ASSERT_TRUE(inserted);
      request_rawptr->timeout_iter = iter;
    }
    if (expiration_time > version_->max_request_expiration_time_) {
      version_->max_request_expiration_time_ = expiration_time;
    }
    version_->worker_is_idle_on_renderer_ = false;
    if (external_uuid.has_value()) {
      version_->external_request_uuid_to_request_id_[*external_uuid] =
          request_id;
      ++version_->latest_external_keepalive_sequence_number_;
      version_->has_external_keepalive_ = true;
      version_->endpoint()->AddKeepAlive(
          version_->latest_external_keepalive_sequence_number_);
    }
  }

  void RunTimeoutTimer() { version_->OnTimeoutTimer(); }

  void SetupTestTickClock() { version_->SetTickClockForTesting(&tick_clock_); }

  virtual std::optional<ServiceWorkerVersion::FetchHandlerType>
  GetFetchHandlerType() const {
    return ServiceWorkerVersion::FetchHandlerType::kNotSkippable;
  }

  // Make the client in a different process from the service worker when
  // |in_different_process| is true.
  CommittedServiceWorkerClient ActivateWithControllee(
      bool in_different_process = false) {
    version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
    registration_->SetActiveVersion(version_);
    ChildProcessId controllee_process_id;

    if (in_different_process) {
      auto client_render_process_host =
          std::make_unique<MockRenderProcessHost>(helper_->browser_context());
      controllee_process_id = client_render_process_host->GetID();
      client_render_process_hosts_.push_back(
          std::move(client_render_process_host));
    } else {
      controllee_process_id = version_->embedded_worker()->process_id();
    }

    ScopedServiceWorkerClient service_worker_client =
        CreateServiceWorkerClient(helper_->context());
    service_worker_client->UpdateUrls(registration_->scope(),
                                      registration_->key().origin(),
                                      registration_->key());

    // Just to set `controllee_process_id`.
    auto committed_service_worker_client = CommittedServiceWorkerClient(
        std::move(service_worker_client),
        GlobalRenderFrameHostId(controllee_process_id,
                                /*mock frame_routing_id=*/1));

    committed_service_worker_client->SetControllerRegistration(
        registration_, false /* notify_controllerchange */);
    EXPECT_TRUE(version_->HasControllee());
    EXPECT_TRUE(committed_service_worker_client->controller());
    return committed_service_worker_client;
  }

  bool UseFirstPartyStorageKey() {
    return GetParam() == StorageKeyTestCase::kFirstParty;
  }

  blink::StorageKey GetTestStorageKey(const GURL& scope_url) {
    auto scope_origin = url::Origin::Create(scope_url);
    if (UseFirstPartyStorageKey()) {
      return blink::StorageKey::CreateFirstParty(std::move(scope_origin));
    } else {
      // For simplicity create a third-party storage key by setting the ancestor
      // chain bit to kCrossSite.
      auto storage_key = blink::StorageKey::Create(
          scope_origin, net::SchemefulSite(scope_origin),
          blink::mojom::AncestorChainBit::kCrossSite,
          /*third_party_partitioning_allowed=*/true);
      EXPECT_TRUE(storage_key.IsThirdPartyContext());
      return storage_key;
    }
  }

  BrowserTaskEnvironment task_environment_;
  std::unique_ptr<EmbeddedWorkerTestHelper> helper_;
  scoped_refptr<ServiceWorkerRegistration> registration_;
  scoped_refptr<ServiceWorkerVersion> version_;
  // Used to hold render process hosts for clients which reside in different
  // processes from the service worker.
  std::vector<std::unique_ptr<MockRenderProcessHost>>
      client_render_process_hosts_;
  GURL scope_;
  // Some tests sets a custom tick clock, store it here to ensure that it
  // outlives `version_`.
  base::SimpleTestTickClock tick_clock_;
};

INSTANTIATE_TEST_SUITE_P(
    All,
    ServiceWorkerVersionTest,
    testing::ValuesIn({StorageKeyTestCase::kFirstParty,
                       StorageKeyTestCase::kThirdParty}),
    [](const testing::TestParamInfo<StorageKeyTestCase>& info) {
      switch (info.param) {
        case (StorageKeyTestCase::kFirstParty):
          return "FirstPartyStorageKey";
        case (StorageKeyTestCase::kThirdParty):
          return "ThirdPartyStorageKey";
      }
    });

// An instance client that breaks the Mojo connection upon receiving the
// Start() message.
class FailStartInstanceClient : public FakeEmbeddedWorkerInstanceClient {
 public:
  FailStartInstanceClient(EmbeddedWorkerTestHelper* helper)
      : FakeEmbeddedWorkerInstanceClient(helper) {}

  FailStartInstanceClient(const FailStartInstanceClient&) = delete;
  FailStartInstanceClient& operator=(const FailStartInstanceClient&) = delete;

  void StartWorker(blink::mojom::EmbeddedWorkerStartParamsPtr params) override {
    // Don't save the Mojo ptrs. The connection breaks.
  }
};

TEST_P(ServiceWorkerVersionTest, ConcurrentStartAndStop) {
  // Call StartWorker() multiple times.
  std::optional<blink::ServiceWorkerStatusCode> status1;
  std::optional<blink::ServiceWorkerStatusCode> status2;
  std::optional<blink::ServiceWorkerStatusCode> status3;
  base::RunLoop run_loop_1;
  base::RunLoop run_loop_2;
  base::RunLoop run_loop_3;

  version_->StartWorker(
      ServiceWorkerMetrics::EventType::UNKNOWN,
      ReceiveServiceWorkerStatus(&status1, run_loop_1.QuitClosure()));
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStarting, version_->running_status());
  EXPECT_TRUE(helper_->context_wrapper()->IsLiveStartingServiceWorker(
      version_->version_id()));
  version_->StartWorker(
      ServiceWorkerMetrics::EventType::UNKNOWN,
      ReceiveServiceWorkerStatus(&status2, run_loop_2.QuitClosure()));
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version_->running_status());
  EXPECT_TRUE(helper_->context_wrapper()->IsLiveRunningServiceWorker(
      version_->version_id()));

  // Call StartWorker() after it's started.
  version_->StartWorker(
      ServiceWorkerMetrics::EventType::UNKNOWN,
      ReceiveServiceWorkerStatus(&status3, run_loop_3.QuitClosure()));

  run_loop_1.Run();
  run_loop_2.Run();
  run_loop_3.Run();

  // All should just succeed.
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk, status1.value());
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk, status2.value());
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk, status3.value());

  {
    // Call StopWorker() multiple times.
    bool has_stopped1 = false;
    bool has_stopped2 = false;
    base::RunLoop run_loop_4;
    base::RunLoop run_loop_5;

    version_->StopWorker(VerifyCalled(&has_stopped1, run_loop_4.QuitClosure()));
    version_->StopWorker(VerifyCalled(&has_stopped2, run_loop_5.QuitClosure()));

    EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopping,
              version_->running_status());
    EXPECT_FALSE(helper_->context_wrapper()->IsLiveRunningServiceWorker(
        version_->version_id()));
    run_loop_4.Run();
    run_loop_5.Run();
    EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped,
              version_->running_status());
    EXPECT_FALSE(helper_->context_wrapper()->IsLiveRunningServiceWorker(
        version_->version_id()));

    // All StopWorker should just succeed.
    EXPECT_TRUE(has_stopped1);
    EXPECT_TRUE(has_stopped2);
  }

  // Start worker again.
  status1.reset();
  status2.reset();

  base::RunLoop run_loop_6;
  base::RunLoop run_loop_7;

  version_->StartWorker(
      ServiceWorkerMetrics::EventType::UNKNOWN,
      ReceiveServiceWorkerStatus(&status1, run_loop_6.QuitClosure()));

  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStarting, version_->running_status());
  EXPECT_TRUE(helper_->context_wrapper()->IsLiveStartingServiceWorker(
      version_->version_id()));
  run_loop_6.Run();
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version_->running_status());
  EXPECT_TRUE(helper_->context_wrapper()->IsLiveRunningServiceWorker(
      version_->version_id()));

  {
    // Call StopWorker()
    bool has_stopped = false;
    version_->StopWorker(VerifyCalled(&has_stopped));

    // And try calling StartWorker while StopWorker is in queue.
    version_->StartWorker(
        ServiceWorkerMetrics::EventType::UNKNOWN,
        ReceiveServiceWorkerStatus(&status2, run_loop_7.QuitClosure()));

    EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopping,
              version_->running_status());
    EXPECT_FALSE(helper_->context_wrapper()->IsLiveRunningServiceWorker(
        version_->version_id()));
    run_loop_7.Run();
    EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning,
              version_->running_status());
    EXPECT_TRUE(helper_->context_wrapper()->IsLiveRunningServiceWorker(
        version_->version_id()));

    // All should just succeed.
    EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk, status1.value());
    EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk, status2.value());
    EXPECT_TRUE(has_stopped);
  }
}

TEST_P(ServiceWorkerVersionTest, DispatchEventToStoppedWorker) {
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version_->running_status());

  // Dispatch an event without starting the worker.
  version_->SetStatus(ServiceWorkerVersion::INSTALLING);
  EXPECT_TRUE(version_->HasNoWork());
  SimulateDispatchEvent(ServiceWorkerMetrics::EventType::INSTALL);

  // The worker may still be handling events dispatched directly from
  // controllees. We cannot say the version doesn't handle any tasks until the
  // worker reports "No Work" (= ServiceWorkerVersion::OnRequestTermination()
  // is called).
  EXPECT_FALSE(version_->HasNoWork());

  // The worker should be now started.
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version_->running_status());

  // Stop the worker, and then dispatch an event immediately after that.
  bool has_stopped = false;
  version_->StopWorker(VerifyCalled(&has_stopped));
  SimulateDispatchEvent(ServiceWorkerMetrics::EventType::INSTALL);
  EXPECT_TRUE(has_stopped);

  // The worker may still be handling events dispatched directly from
  // controllees. We cannot say the version doesn't handle any tasks until the
  // worker reports "No Work" (= ServiceWorkerVersion::OnRequestTermination()
  // is called).
  EXPECT_FALSE(version_->HasNoWork());

  // The worker should be now started again.
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version_->running_status());
}

TEST_P(ServiceWorkerVersionTest, StartUnregisteredButStillLiveWorker) {
  // Start the worker.
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);

  // Delete the registration.
  std::optional<blink::ServiceWorkerStatusCode> status;
  base::RunLoop run_loop;
  helper_->context()->registry().DeleteRegistration(
      registration_,
      ReceiveServiceWorkerStatus(&status, run_loop.QuitClosure()));
  run_loop.Run();
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk, status.value());

  // The live registration is marked as uninstalling, but still exists.
  ASSERT_TRUE(registration_->is_uninstalling());
  EXPECT_TRUE(helper_->context_wrapper()->IsLiveRunningServiceWorker(
      version_->version_id()));

  // Stop the worker.
  StopServiceWorker(version_.get());
  EXPECT_FALSE(helper_->context_wrapper()->IsLiveRunningServiceWorker(
      version_->version_id()));

  // Dispatch an event on the unregistered and stopped but still live worker.
  SimulateDispatchEvent(ServiceWorkerMetrics::EventType::FETCH_MAIN_FRAME);

  // The worker should be now started again.
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version_->running_status());
  EXPECT_TRUE(helper_->context_wrapper()->IsLiveRunningServiceWorker(
      version_->version_id()));
}

TEST_P(ServiceWorkerVersionTest, InstallAndWaitCompletion) {
  version_->SetStatus(ServiceWorkerVersion::INSTALLING);

  // Wait for the completion.
  bool status_change_called = false;
  version_->RegisterStatusChangeCallback(VerifyCalled(&status_change_called));

  // Dispatch an install event.
  SimulateDispatchEvent(ServiceWorkerMetrics::EventType::INSTALL);

  // Version's status must not have changed during installation.
  EXPECT_FALSE(status_change_called);
  EXPECT_EQ(ServiceWorkerVersion::INSTALLING, version_->status());
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version_->running_status());
  EXPECT_TRUE(helper_->context_wrapper()->IsLiveRunningServiceWorker(
      version_->version_id()));
}

TEST_P(ServiceWorkerVersionTest, ActivateAndWaitCompletion) {
  // TODO(mek): This test (and the one above for the install event) made more
  // sense back when ServiceWorkerVersion was responsible for updating the
  // status. Now a better version of this test should probably be added to
  // ServiceWorkerRegistrationTest instead.

  version_->SetStatus(ServiceWorkerVersion::ACTIVATING);

  // Wait for the completion.
  bool status_change_called = false;
  version_->RegisterStatusChangeCallback(VerifyCalled(&status_change_called));

  // Dispatch an activate event.
  SimulateDispatchEvent(ServiceWorkerMetrics::EventType::ACTIVATE);

  // Version's status must not have changed during activation.
  EXPECT_FALSE(status_change_called);
  EXPECT_EQ(ServiceWorkerVersion::ACTIVATING, version_->status());
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version_->running_status());
  EXPECT_TRUE(helper_->context_wrapper()->IsLiveRunningServiceWorker(
      version_->version_id()));
}

TEST_P(ServiceWorkerVersionTest, RepeatedlyObserveStatusChanges) {
  EXPECT_EQ(ServiceWorkerVersion::NEW, version_->status());

  // Repeatedly observe status changes (the callback re-registers itself).
  std::vector<ServiceWorkerVersion::Status> statuses;
  version_->RegisterStatusChangeCallback(base::BindOnce(
      &ObserveStatusChanges, base::RetainedRef(version_), &statuses));

  version_->SetStatus(ServiceWorkerVersion::INSTALLING);
  version_->SetStatus(ServiceWorkerVersion::INSTALLED);
  version_->SetStatus(ServiceWorkerVersion::ACTIVATING);
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  version_->SetStatus(ServiceWorkerVersion::REDUNDANT);

  // Verify that we could successfully observe repeated status changes.
  ASSERT_EQ(5U, statuses.size());
  ASSERT_EQ(ServiceWorkerVersion::INSTALLING, statuses[0]);
  ASSERT_EQ(ServiceWorkerVersion::INSTALLED, statuses[1]);
  ASSERT_EQ(ServiceWorkerVersion::ACTIVATING, statuses[2]);
  ASSERT_EQ(ServiceWorkerVersion::ACTIVATED, statuses[3]);
  ASSERT_EQ(ServiceWorkerVersion::REDUNDANT, statuses[4]);
}

TEST_P(ServiceWorkerVersionTest, Doom) {
  // Add a controllee.
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration_->SetActiveVersion(version_);
  ScopedServiceWorkerClient service_worker_client =
      CreateServiceWorkerClient(helper_->context());
  service_worker_client->UpdateUrls(registration_->scope(),
                                    registration_->key().origin(),
                                    registration_->key());
  service_worker_client->SetControllerRegistration(registration_, false);
  EXPECT_TRUE(version_->HasControllee());
  EXPECT_TRUE(service_worker_client->controller());

  // Set main_script_load_params_.
  version_->set_main_script_load_params(
      blink::mojom::WorkerMainScriptLoadParams::New());

  // Doom the version.
  version_->Doom();

  EXPECT_FALSE(helper_->context_wrapper()->IsLiveRunningServiceWorker(
      version_->version_id()));

  // The controllee should have been removed.
  EXPECT_EQ(ServiceWorkerVersion::REDUNDANT, version_->status());
  EXPECT_FALSE(version_->HasControllee());
  EXPECT_FALSE(service_worker_client->controller());

  // Ensure that the params are released.
  EXPECT_TRUE(version_->main_script_load_params_.is_null());
}

TEST_P(ServiceWorkerVersionTest, SetDevToolsAttached) {
  std::optional<blink::ServiceWorkerStatusCode> status;
  base::RunLoop run_loop;
  version_->StartWorker(
      ServiceWorkerMetrics::EventType::UNKNOWN,
      ReceiveServiceWorkerStatus(&status, run_loop.QuitClosure()));

  ASSERT_EQ(blink::EmbeddedWorkerStatus::kStarting, version_->running_status());

  ASSERT_TRUE(version_->timeout_timer_.IsRunning());
  ASSERT_FALSE(version_->start_time_.is_null());
  ASSERT_FALSE(version_->skip_recording_startup_time_);

  // Simulate DevTools is attached. This should deactivate the timer for start
  // timeout, but not stop the timer itself.
  version_->SetDevToolsAttached(true);
  EXPECT_TRUE(version_->timeout_timer_.IsRunning());
  EXPECT_TRUE(version_->start_time_.is_null());
  EXPECT_TRUE(version_->skip_recording_startup_time_);

  // Simulate DevTools is detached. This should reactivate the timer for start
  // timeout.
  version_->SetDevToolsAttached(false);
  EXPECT_TRUE(version_->timeout_timer_.IsRunning());
  EXPECT_FALSE(version_->start_time_.is_null());
  EXPECT_TRUE(version_->skip_recording_startup_time_);

  run_loop.Run();
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk, status.value());
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version_->running_status());
}

// Tests that a worker containing external request with
// ServiceWorkerExternalRequestTimeoutType::kDoesNotTimeout does not stop
// if devtools is detached (after it is attached).
//
// Regression test for crbug.com/1152255#c144
TEST_P(ServiceWorkerVersionTest, DevToolsAttachThenDetach) {
  SetupTestTickClock();
  std::optional<blink::ServiceWorkerStatusCode> status;

  auto start_external_request_test =
      [&](ServiceWorkerExternalRequestTimeoutType timeout_type,
          bool expect_running) {
        SCOPED_TRACE(testing::Message()
                     << std::boolalpha << "expect_running: " << expect_running);
        {
          // Start worker.
          base::RunLoop run_loop;
          version_->StartWorker(
              ServiceWorkerMetrics::EventType::UNKNOWN,
              ReceiveServiceWorkerStatus(&status, run_loop.QuitClosure()));
          ASSERT_EQ(blink::EmbeddedWorkerStatus::kStarting,
                    version_->running_status());

          // Add an external request.
          EXPECT_EQ(ServiceWorkerExternalRequestResult::kOk,
                    version_->StartExternalRequest(
                        base::Uuid::GenerateRandomV4(), timeout_type));
          run_loop.Run();
          EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk, status.value());
          EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning,
                    version_->running_status());
        }

        {
          // Simulate DevTools is attached.
          version_->SetDevToolsAttached(true);
          EXPECT_TRUE(version_->timeout_timer_.IsRunning());
          EXPECT_TRUE(version_->start_time_.is_null());
          EXPECT_TRUE(version_->skip_recording_startup_time_);

          // Simulate DevTools is detached.
          version_->SetDevToolsAttached(false);
          EXPECT_TRUE(version_->timeout_timer_.IsRunning());
          EXPECT_TRUE(version_->skip_recording_startup_time_);

          EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk, status.value());
          EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning,
                    version_->running_status());
        }

        // Now advance time to check worker's running state.
        tick_clock_.Advance(kTestTimeoutBeyondRequestTimeout);
        version_->timeout_timer_.user_task().Run();
        base::RunLoop().RunUntilIdle();

        const bool worker_stopped_or_stopping = version_->OnRequestTermination(
            version_->GetLatestExternalKeepaliveSequenceNumberForTest());

        EXPECT_EQ(!expect_running, worker_stopped_or_stopping);
        const bool worker_running =
            version_->running_status() == blink::EmbeddedWorkerStatus::kRunning;
        EXPECT_EQ(expect_running, worker_running);

        // Ensure the worker is stopped, so that start_external_request_test()
        // works next time.
        {
          bool has_stopped = false;
          base::RunLoop run_loop;
          version_->StopWorker(
              VerifyCalled(&has_stopped, run_loop.QuitClosure()));
          run_loop.Run();
          EXPECT_TRUE(has_stopped);
          EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped,
                    version_->running_status());
        }
      };

  // kDoesNotTimeout timeout external request would continue to keep the worker
  // running.
  start_external_request_test(
      ServiceWorkerExternalRequestTimeoutType::kDoesNotTimeout,
      true /* expect_running */);

  // And ensure that kDefault timeout external request does not keep the worker
  // running.
  start_external_request_test(ServiceWorkerExternalRequestTimeoutType::kDefault,
                              false /* expect_running */);
}

TEST_P(ServiceWorkerVersionTest, RequestTerminationWithDevToolsAttached) {
  auto* service_worker =
      helper_->AddNewPendingServiceWorker<FakeServiceWorker>(helper_.get());

  version_->SetDevToolsAttached(true);

  std::optional<blink::ServiceWorkerStatusCode> status;
  base::RunLoop run_loop;
  version_->StartWorker(
      ServiceWorkerMetrics::EventType::UNKNOWN,
      ReceiveServiceWorkerStatus(&status, run_loop.QuitClosure()));
  run_loop.Run();
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk, status.value());
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version_->running_status());

  // Idle delay is not set at this point. The renderer process uses the default
  // value.
  EXPECT_FALSE(service_worker->idle_delay().has_value());

  // If OnRequestTermination() is called when DevTools is attached, then the
  // worker's idle timeout is set to the default value forcefully because the
  // worker needs to be running until DevTools is detached even if there's no
  // inflight event.
  version_->OnRequestTermination(0);
  service_worker->FlushForTesting();
  EXPECT_EQ(blink::mojom::kServiceWorkerDefaultIdleDelayInSeconds,
            service_worker->idle_delay()->InSeconds());
}

// Test that update isn't triggered for a non-stale worker.
TEST_P(ServiceWorkerVersionTest, StaleUpdate_FreshWorker) {
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration_->SetActiveVersion(version_);
  registration_->set_last_update_check(base::Time::Now());
  SimulateDispatchEvent(ServiceWorkerMetrics::EventType::PUSH);

  EXPECT_TRUE(version_->stale_time_.is_null());
  EXPECT_FALSE(version_->update_timer_.IsRunning());
}

// Test that update isn't triggered for a non-active worker.
TEST_P(ServiceWorkerVersionTest, StaleUpdate_NonActiveWorker) {
  version_->SetStatus(ServiceWorkerVersion::INSTALLING);
  registration_->SetInstallingVersion(version_);
  registration_->set_last_update_check(GetYesterday());
  SimulateDispatchEvent(ServiceWorkerMetrics::EventType::INSTALL);

  EXPECT_TRUE(version_->stale_time_.is_null());
  EXPECT_FALSE(version_->update_timer_.IsRunning());
}

// Test that staleness is detected when starting a worker.
TEST_P(ServiceWorkerVersionTest, StaleUpdate_StartWorker) {
  // Starting the worker marks it as stale.
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration_->SetActiveVersion(version_);
  registration_->set_last_update_check(GetYesterday());
  SimulateDispatchEvent(ServiceWorkerMetrics::EventType::PUSH);
  EXPECT_FALSE(version_->stale_time_.is_null());
  EXPECT_FALSE(version_->update_timer_.IsRunning());

  // Update is actually scheduled after the worker stops.
  StopServiceWorker(version_.get());
  EXPECT_TRUE(version_->stale_time_.is_null());
  EXPECT_TRUE(version_->update_timer_.IsRunning());
}

// Test that staleness is detected on a running worker.
TEST_P(ServiceWorkerVersionTest, StaleUpdate_RunningWorker) {
  // Start a fresh worker.
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration_->SetActiveVersion(version_);
  registration_->set_last_update_check(base::Time::Now());
  SimulateDispatchEvent(ServiceWorkerMetrics::EventType::PUSH);
  EXPECT_TRUE(version_->stale_time_.is_null());

  // Simulate it running for a day. It will be marked stale.
  registration_->set_last_update_check(GetYesterday());
  version_->OnTimeoutTimer();
  EXPECT_FALSE(version_->stale_time_.is_null());
  EXPECT_FALSE(version_->update_timer_.IsRunning());

  // Simulate it running for past the wait threshold. The update will be
  // scheduled.
  version_->stale_time_ = base::TimeTicks::Now() -
                          ServiceWorkerVersion::kStartNewWorkerTimeout -
                          base::Minutes(1);
  version_->OnTimeoutTimer();
  EXPECT_TRUE(version_->stale_time_.is_null());
  EXPECT_TRUE(version_->update_timer_.IsRunning());
}

// Test that a stream of events doesn't restart the timer.
TEST_P(ServiceWorkerVersionTest, StaleUpdate_DoNotDeferTimer) {
  // Make a stale worker.
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration_->SetActiveVersion(version_);
  registration_->set_last_update_check(GetYesterday());
  base::TimeTicks stale_time = base::TimeTicks::Now() -
                               ServiceWorkerVersion::kStartNewWorkerTimeout -
                               base::Minutes(1);
  version_->stale_time_ = stale_time;

  // Stale time is not deferred.
  version_->RunAfterStartWorker(ServiceWorkerMetrics::EventType::UNKNOWN,
                                base::DoNothing());
  version_->RunAfterStartWorker(ServiceWorkerMetrics::EventType::UNKNOWN,
                                base::DoNothing());
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(stale_time, version_->stale_time_);

  // Timeout triggers the update.
  version_->OnTimeoutTimer();
  EXPECT_TRUE(version_->stale_time_.is_null());
  EXPECT_TRUE(version_->update_timer_.IsRunning());

  // Update timer is not deferred.
  base::TimeTicks run_time = version_->update_timer_.desired_run_time();
  SimulateDispatchEvent(ServiceWorkerMetrics::EventType::PUSH);
  SimulateDispatchEvent(ServiceWorkerMetrics::EventType::PUSH);
  SimulateDispatchEvent(ServiceWorkerMetrics::EventType::PUSH);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(version_->stale_time_.is_null());
  EXPECT_EQ(run_time, version_->update_timer_.desired_run_time());
}

TEST_P(ServiceWorkerVersionTest, StartRequestWithNullContext) {
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  version_->context_ = nullptr;
  version_->StartRequest(ServiceWorkerMetrics::EventType::PUSH,
                         base::DoNothing());
  // Test passes if it doesn't crash.
}

// Tests the delay mechanism for self-updating service workers, to prevent
// them from running forever (see https://crbug.com/805496).
TEST_P(ServiceWorkerVersionTest, ResetUpdateDelay) {
  const base::TimeDelta kMinute = base::Minutes(1);
  const base::TimeDelta kNoDelay = base::TimeDelta();

  // Initialize the delay.
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration_->SetActiveVersion(version_);
  registration_->set_self_update_delay(kMinute);

  // Events that can be triggered by a worker should not reset the delay.
  // See the comment in ServiceWorkerVersion::StartRequestWithCustomTimeout.
  SimulateDispatchEvent(ServiceWorkerMetrics::EventType::INSTALL);
  SimulateDispatchEvent(ServiceWorkerMetrics::EventType::ACTIVATE);
  SimulateDispatchEvent(ServiceWorkerMetrics::EventType::MESSAGE);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(kMinute, registration_->self_update_delay());

  // Events that can only be triggered externally reset the delay.
  // Repeat the test for several such events.
  SimulateDispatchEvent(ServiceWorkerMetrics::EventType::SYNC);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(kNoDelay, registration_->self_update_delay());

  registration_->set_self_update_delay(kMinute);
  SimulateDispatchEvent(ServiceWorkerMetrics::EventType::NOTIFICATION_CLICK);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(kNoDelay, registration_->self_update_delay());

  registration_->set_self_update_delay(kMinute);
  SimulateDispatchEvent(ServiceWorkerMetrics::EventType::PUSH);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(kNoDelay, registration_->self_update_delay());
}

TEST_P(ServiceWorkerVersionTest, UpdateCachedMetadata) {
  CachedMetadataUpdateListener listener;
  version_->AddObserver(&listener);
  ASSERT_EQ(0, listener.updated_count);
  auto* service_worker =
      helper_->AddNewPendingServiceWorker<FakeServiceWorker>(helper_.get());
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  service_worker->RunUntilInitializeGlobalScope();

  // Simulate requesting SetCachedMetadata from the service worker global scope.
  std::vector<uint8_t> data{1, 2, 3};
  service_worker->host()->SetCachedMetadata(version_->script_url(), data);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1, listener.updated_count);

  // Simulate requesting ClearCachedMetadata from the service worker global
  // scope.
  service_worker->host()->ClearCachedMetadata(version_->script_url());
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(2, listener.updated_count);
  version_->RemoveObserver(&listener);
}

TEST_P(ServiceWorkerVersionTest, RestartWorker) {
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  bool has_stopped = false;

  std::optional<blink::ServiceWorkerStatusCode> status;
  base::RunLoop run_loop;
  version_->StartRequest(
      ServiceWorkerMetrics::EventType::FETCH_MAIN_FRAME,
      ReceiveServiceWorkerStatus(&status, run_loop.QuitClosure()));

  // Restart the worker. The inflight event should have been failed.
  version_->StopWorker(VerifyCalled(&has_stopped));
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopping, version_->running_status());
  run_loop.Run();

  // Restart the worker.
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));

  // The worker should have been stopped.
  EXPECT_TRUE(has_stopped);
  // All inflight events should have been aborted.
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorFailed, status.value());
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version_->running_status());

  // SetAllRequestExpirations() after restarting should not crash since all
  // events should have been removed at this point: crbug.com/791451.
  version_->SetAllRequestExpirations(base::TimeTicks());
}

class DelayMessageWorker : public FakeServiceWorker {
 public:
  explicit DelayMessageWorker(EmbeddedWorkerTestHelper* helper)
      : FakeServiceWorker(helper) {}

  DelayMessageWorker(const DelayMessageWorker&) = delete;
  DelayMessageWorker& operator=(const DelayMessageWorker&) = delete;

  ~DelayMessageWorker() override = default;

  void DispatchExtendableMessageEvent(
      blink::mojom::ExtendableMessageEventPtr event,
      DispatchExtendableMessageEventCallback callback) override {
    event_ = std::move(event);
    callback_ = std::move(callback);
    if (quit_closure_)
      std::move(quit_closure_).Run();
  }

  void AbortMessageEvent() {
    std::move(callback_).Run(blink::mojom::ServiceWorkerEventStatus::ABORTED);
  }

  void RunUntilDispatchMessageEvent() {
    if (event_)
      return;
    base::RunLoop loop;
    quit_closure_ = loop.QuitClosure();
    loop.Run();
  }

 private:
  blink::mojom::ExtendableMessageEventPtr event_;
  DispatchExtendableMessageEventCallback callback_;
  base::OnceClosure quit_closure_;
};

TEST_P(ServiceWorkerVersionTest, RequestTimeout) {
  auto* client = helper_->AddNewPendingInstanceClient<
      DelayedFakeEmbeddedWorkerInstanceClient>(helper_.get());
  auto* worker =
      helper_->AddNewPendingServiceWorker<DelayMessageWorker>(helper_.get());

  std::optional<blink::ServiceWorkerStatusCode> error_status;
  base::RunLoop run_loop;
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  client->UnblockStartWorker();
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));

  // Create a request.
  ServiceWorkerRequestId request_id = version_->StartRequest(
      ServiceWorkerMetrics::EventType::FETCH_MAIN_FRAME,
      ReceiveServiceWorkerStatus(&error_status, run_loop.QuitClosure()));

  // Dispatch a dummy event.
  auto message_event = blink::mojom::ExtendableMessageEvent::New();
  message_event->message.sender_agent_cluster_id =
      base::UnguessableToken::Create();
  version_->endpoint()->DispatchExtendableMessageEvent(
      std::move(message_event),
      version_->CreateSimpleEventCallback(request_id));
  worker->RunUntilDispatchMessageEvent();

  // Request callback has not completed yet.
  EXPECT_FALSE(error_status);

  // Simulate timeout.
  EXPECT_TRUE(version_->timeout_timer_.IsRunning());
  version_->SetAllRequestExpirations(base::TimeTicks::Now());
  version_->timeout_timer_.user_task().Run();

  // The renderer should have received a StopWorker request.
  client->RunUntilStopWorker();

  // The request should have timed out.
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorTimeout,
            error_status.value());
  // Calling FinishRequest should be no-op, since the request timed out.
  EXPECT_FALSE(version_->FinishRequest(request_id, /*was_handled=*/true));

  // Simulate the renderer aborting the inflight event.
  // This should not crash: https://crbug.com/676984.
  worker->AbortMessageEvent();
  base::RunLoop().RunUntilIdle();

  // Simulate the renderer stopping the worker.
  client->UnblockStopWorker();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version_->running_status());
}

TEST_P(ServiceWorkerVersionTest, RequestNowTimeout) {
  std::optional<blink::ServiceWorkerStatusCode> status;
  base::RunLoop run_loop;
  auto* service_worker =
      helper_->AddNewPendingServiceWorker<FakeServiceWorker>(helper_.get());
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));

  // Create a request that should expire Now().
  ServiceWorkerRequestId request_id = version_->StartRequestWithCustomTimeout(
      ServiceWorkerMetrics::EventType::SYNC,
      ReceiveServiceWorkerStatus(&status, run_loop.QuitClosure()),
      base::TimeDelta(), ServiceWorkerVersion::CONTINUE_ON_TIMEOUT);

  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(version_->timeout_timer_.IsRunning());
  version_->timeout_timer_.user_task().Run();
  run_loop.Run();
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorTimeout, status.value());

  service_worker->FlushForTesting();
  // Non-external CONTINUE_ON_TIMEOUT requests do not call AddKeepAlive(), so
  // ClearKeepAlive() should not be sent when they expire.
  EXPECT_FALSE(service_worker->idle_delay().has_value());

  EXPECT_FALSE(version_->FinishRequest(request_id, /*was_handled=*/true));

  // CONTINUE_ON_TIMEOUT timeouts don't stop the service worker.
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version_->running_status());
}

TEST_P(ServiceWorkerVersionTest, RequestNowTimeoutKill) {
  std::optional<blink::ServiceWorkerStatusCode> status;
  base::RunLoop run_loop;
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));

  // Create a request that should expire Now().
  ServiceWorkerRequestId request_id = version_->StartRequestWithCustomTimeout(
      ServiceWorkerMetrics::EventType::SYNC,
      ReceiveServiceWorkerStatus(&status, run_loop.QuitClosure()),
      base::TimeDelta(), ServiceWorkerVersion::KILL_ON_TIMEOUT);

  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(version_->timeout_timer_.IsRunning());
  version_->timeout_timer_.user_task().Run();
  run_loop.Run();
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorTimeout, status.value());

  EXPECT_FALSE(version_->FinishRequest(request_id, /*was_handled=*/true));

  // KILL_ON_TIMEOUT timeouts should stop the service worker.
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version_->running_status());
}

TEST_P(ServiceWorkerVersionTest, RequestCustomizedTimeout) {
  std::optional<blink::ServiceWorkerStatusCode> first_status;
  std::optional<blink::ServiceWorkerStatusCode> second_status;
  base::RunLoop first_run_loop;
  base::RunLoop second_run_loop;

  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));

  SetupTestTickClock();

  // Create two requests. One which times out in 10 seconds, one in 20 seconds.
  int timeout_seconds = 10;
  ServiceWorkerRequestId first_request_id =
      version_->StartRequestWithCustomTimeout(
          ServiceWorkerMetrics::EventType::SYNC,
          ReceiveServiceWorkerStatus(&first_status,
                                     first_run_loop.QuitClosure()),
          base::Seconds(2 * timeout_seconds),
          ServiceWorkerVersion::KILL_ON_TIMEOUT);

  ServiceWorkerRequestId second_request_id =
      version_->StartRequestWithCustomTimeout(
          ServiceWorkerMetrics::EventType::SYNC,
          ReceiveServiceWorkerStatus(&second_status,
                                     second_run_loop.QuitClosure()),
          base::Seconds(timeout_seconds),
          ServiceWorkerVersion::CONTINUE_ON_TIMEOUT);

  // The status should not have changed since neither task has timed out yet.
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(version_->timeout_timer_.IsRunning());
  version_->timeout_timer_.user_task().Run();
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(first_status);
  EXPECT_FALSE(second_status);

  // Now advance time until the second task timeout should expire.
  tick_clock_.Advance(base::Seconds(timeout_seconds + 1));
  version_->timeout_timer_.user_task().Run();
  second_run_loop.Run();
  EXPECT_FALSE(first_status);
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorTimeout,
            second_status.value());

  // CONTINUE_ON_TIMEOUT timeouts don't stop the service worker.
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version_->running_status());

  // Now advance time until both tasks should be expired.
  tick_clock_.Advance(base::Seconds(timeout_seconds + 1));
  version_->timeout_timer_.user_task().Run();
  first_run_loop.Run();
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorTimeout,
            first_status.value());
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorTimeout,
            second_status.value());

  EXPECT_FALSE(version_->FinishRequest(first_request_id, /*was_handled=*/true));

  EXPECT_FALSE(
      version_->FinishRequest(second_request_id, /*was_handled=*/true));
  base::RunLoop().RunUntilIdle();

  // KILL_ON_TIMEOUT timeouts should stop the service worker.
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version_->running_status());
}

TEST_P(ServiceWorkerVersionTest, MixedRequestTimeouts) {
  std::optional<blink::ServiceWorkerStatusCode> sync_status;
  std::optional<blink::ServiceWorkerStatusCode> fetch_status;
  base::RunLoop sync_run_loop;
  base::RunLoop fetch_run_loop;

  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));

  // Create a fetch request that should expire sometime later.
  ServiceWorkerRequestId fetch_request_id = version_->StartRequest(
      ServiceWorkerMetrics::EventType::FETCH_MAIN_FRAME,
      ReceiveServiceWorkerStatus(&fetch_status, fetch_run_loop.QuitClosure()));
  // Create a request that should expire Now().
  ServiceWorkerRequestId sync_request_id =
      version_->StartRequestWithCustomTimeout(
          ServiceWorkerMetrics::EventType::SYNC,
          ReceiveServiceWorkerStatus(&sync_status, sync_run_loop.QuitClosure()),
          base::TimeDelta(), ServiceWorkerVersion::CONTINUE_ON_TIMEOUT);
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(sync_status);

  // Verify the sync has timed out but not the fetch.
  EXPECT_TRUE(version_->timeout_timer_.IsRunning());
  version_->timeout_timer_.user_task().Run();
  sync_run_loop.Run();
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorTimeout, sync_status.value());
  EXPECT_FALSE(fetch_status);

  // Background sync timeouts don't stop the service worker.
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version_->running_status());

  // Gracefully handle the sync event finishing after the timeout.
  EXPECT_FALSE(version_->FinishRequest(sync_request_id, /*was_handled=*/true));

  // Verify that the fetch times out later.
  version_->SetAllRequestExpirations(base::TimeTicks::Now());
  version_->timeout_timer_.user_task().Run();
  fetch_run_loop.Run();
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorTimeout,
            fetch_status.value());

  // Fetch request should no longer exist.
  EXPECT_FALSE(version_->FinishRequest(fetch_request_id, /*was_handled=*/true));
  base::RunLoop().RunUntilIdle();

  // Other timeouts do stop the service worker.
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version_->running_status());
}

TEST_P(ServiceWorkerVersionTest, FailToStart_RendererCrash) {
  std::optional<blink::ServiceWorkerStatusCode> status;
  base::RunLoop run_loop;
  auto* client = helper_->AddNewPendingInstanceClient<
      DelayedFakeEmbeddedWorkerInstanceClient>(helper_.get());
  version_->StartWorker(
      ServiceWorkerMetrics::EventType::UNKNOWN,
      ReceiveServiceWorkerStatus(&status, run_loop.QuitClosure()));
  base::RunLoop().RunUntilIdle();

  // Callback has not completed yet.
  EXPECT_FALSE(status);
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStarting, version_->running_status());
  EXPECT_TRUE(helper_->context_wrapper()->IsLiveStartingServiceWorker(
      version_->version_id()));

  // Simulate renderer crash: break EmbeddedWorkerInstance's Mojo connection to
  // the renderer-side client.
  client->Disconnect();
  run_loop.Run();
  // Callback completed.
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorStartWorkerFailed,
            status.value());
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version_->running_status());
  EXPECT_FALSE(helper_->context_wrapper()->IsLiveRunningServiceWorker(
      version_->version_id()));
}

TEST_P(ServiceWorkerVersionTest, FailToStart_Timeout) {
  std::optional<blink::ServiceWorkerStatusCode> status;
  base::RunLoop run_loop;

  // Start starting the worker.
  auto* client = helper_->AddNewPendingInstanceClient<
      DelayedFakeEmbeddedWorkerInstanceClient>(helper_.get());
  client->UnblockStopWorker();
  version_->StartWorker(
      ServiceWorkerMetrics::EventType::UNKNOWN,
      ReceiveServiceWorkerStatus(&status, run_loop.QuitClosure()));
  base::RunLoop().RunUntilIdle();

  // Callback has not completed yet.
  EXPECT_FALSE(status);
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStarting, version_->running_status());
  EXPECT_TRUE(helper_->context_wrapper()->IsLiveStartingServiceWorker(
      version_->version_id()));

  // Simulate timeout.
  EXPECT_TRUE(version_->timeout_timer_.IsRunning());
  version_->start_time_ = base::TimeTicks::Now() -
                          ServiceWorkerVersion::kStartNewWorkerTimeout -
                          base::Minutes(1);
  version_->timeout_timer_.user_task().Run();
  run_loop.Run();
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorTimeout, status.value());
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version_->running_status());
  EXPECT_FALSE(helper_->context_wrapper()->IsLiveRunningServiceWorker(
      version_->version_id()));
}

// Test that a service worker stalled in stopping will timeout and not get in a
// sticky error state.
TEST_P(ServiceWorkerVersionTest, StallInStopping_DetachThenStart) {
  // Start a worker.
  auto* client = helper_->AddNewPendingInstanceClient<
      DelayedFakeEmbeddedWorkerInstanceClient>(helper_.get());
  client->UnblockStartWorker();
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));

  // Try to stop the worker.
  bool has_stopped = false;
  base::RunLoop run_loop;
  version_->StopWorker(VerifyCalled(&has_stopped, run_loop.QuitClosure()));
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopping, version_->running_status());
  base::RunLoop().RunUntilIdle();

  // Worker is now stalled in stopping. Verify a fast timeout is in place.
  EXPECT_TRUE(version_->timeout_timer_.IsRunning());
  EXPECT_EQ(ServiceWorkerVersion::kStopWorkerTimeout,
            version_->timeout_timer_.GetCurrentDelay());

  // Simulate timeout.
  version_->stop_time_ = base::TimeTicks::Now() -
                         ServiceWorkerVersion::kStopWorkerTimeout -
                         base::Seconds(1);
  version_->timeout_timer_.user_task().Run();
  run_loop.Run();
  EXPECT_TRUE(has_stopped);
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version_->running_status());

  // Try to start the worker again. It should work.
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));

  // The timeout interval should be reset to normal.
  EXPECT_TRUE(version_->timeout_timer_.IsRunning());
  EXPECT_EQ(ServiceWorkerVersion::kTimeoutTimerDelay,
            version_->timeout_timer_.GetCurrentDelay());
}

// Test that a service worker stalled in stopping with a start worker
// request queued up will timeout and restart.
TEST_P(ServiceWorkerVersionTest, StallInStopping_DetachThenRestart) {
  // Start a worker.
  auto* client = helper_->AddNewPendingInstanceClient<
      DelayedFakeEmbeddedWorkerInstanceClient>(helper_.get());
  client->UnblockStartWorker();
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));

  // Try to stop the worker.
  bool has_stopped = false;
  version_->StopWorker(VerifyCalled(&has_stopped));
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopping, version_->running_status());

  // Worker is now stalled in stopping. Add a start worker request.
  std::optional<blink::ServiceWorkerStatusCode> start_status;
  base::RunLoop run_loop;
  version_->StartWorker(
      ServiceWorkerMetrics::EventType::UNKNOWN,
      ReceiveServiceWorkerStatus(&start_status, run_loop.QuitClosure()));

  // Simulate timeout. The worker should stop and get restarted.
  EXPECT_TRUE(version_->timeout_timer_.IsRunning());
  version_->stop_time_ = base::TimeTicks::Now() -
                         ServiceWorkerVersion::kStopWorkerTimeout -
                         base::Seconds(1);
  version_->timeout_timer_.user_task().Run();
  run_loop.Run();
  EXPECT_TRUE(has_stopped);
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk, start_status.value());
}

// When the browser issues `Stop` on a worker that is still `kStarting`,
// `installed_scripts_sender_` must be torn down promptly so a renderer wedged
// in `ThreadSafeScriptContainer::WaitOnWorkerThread` can wake before
// `kStopWorkerTimeout` expires. Regression test for crbug.com/484218883.
TEST_P(ServiceWorkerVersionTest, InstalledScriptsSenderResetOnStopping) {
  // `installed_scripts_sender_` is only created for installed versions.
  version_->SetStatus(ServiceWorkerVersion::INSTALLED);

  // Stall in starting; the `StopWorker` IPC is left unanswered so the worker
  // remains in `kStopping` and `OnStoppedInternal` does not run.
  helper_->AddNewPendingInstanceClient<DelayedFakeEmbeddedWorkerInstanceClient>(
      helper_.get());
  std::optional<blink::ServiceWorkerStatusCode> status;
  base::RunLoop run_loop;
  version_->StartWorker(
      ServiceWorkerMetrics::EventType::UNKNOWN,
      ReceiveServiceWorkerStatus(&status, run_loop.QuitClosure()));
  base::RunLoop().RunUntilIdle();

  ASSERT_EQ(blink::EmbeddedWorkerStatus::kStarting, version_->running_status());
  ASSERT_NE(nullptr, version_->installed_scripts_sender_);

  // Trigger the start timeout to force a `Stop` while still `kStarting`.
  // `kStartNewWorkerTimeout` (5m) exceeds `kStartInstalledWorkerTimeout` (60s),
  // so backdating by it triggers the timeout regardless of installed state.
  EXPECT_TRUE(version_->timeout_timer_.IsRunning());
  version_->start_time_ = base::TimeTicks::Now() -
                          ServiceWorkerVersion::kStartNewWorkerTimeout -
                          base::Minutes(1);
  version_->timeout_timer_.user_task().Run();
  run_loop.Run();
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorTimeout, status.value());
  base::RunLoop().RunUntilIdle();

  // The worker is still `kStopping` (the renderer never acked `StopWorker`),
  // but `installed_scripts_sender_` has already been dropped by `OnStopping`.
  // Without this, a renderer wedged in `WaitOnWorkerThread` could not wake
  // until `OnStoppedInternal` ran after `kStopWorkerTimeout`.
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopping, version_->running_status());
  EXPECT_EQ(nullptr, version_->installed_scripts_sender_);
}

TEST_P(ServiceWorkerVersionTest, RendererCrashDuringEvent) {
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);

  auto* client =
      helper_->AddNewPendingInstanceClient<FakeEmbeddedWorkerInstanceClient>(
          helper_.get());
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));

  base::RunLoop loop;
  blink::ServiceWorkerStatusCode status = blink::ServiceWorkerStatusCode::kOk;
  ServiceWorkerRequestId request_id = version_->StartRequest(
      ServiceWorkerMetrics::EventType::SYNC,
      base::BindOnce(
          [](base::OnceClosure done, blink::ServiceWorkerStatusCode* out_status,
             blink::ServiceWorkerStatusCode result_status) {
            *out_status = result_status;
            std::move(done).Run();
          },
          loop.QuitClosure(), &status));

  // Simulate renderer crash: break EmbeddedWorkerInstance's Mojo connection to
  // the renderer-side client. The request callback should be called.
  client->Disconnect();
  loop.Run();
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorFailed, status);
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version_->running_status());
  EXPECT_FALSE(helper_->context_wrapper()->IsLiveRunningServiceWorker(
      version_->version_id()));

  // Request already failed, calling finish should return false.
  EXPECT_FALSE(version_->FinishRequest(request_id, /*was_handled=*/true));
}

TEST_P(ServiceWorkerVersionTest, PingController) {
  // Start starting an worker. Ping should not be active.
  version_->StartWorker(ServiceWorkerMetrics::EventType::UNKNOWN,
                        base::DoNothing());
  EXPECT_FALSE(IsPingActivated(version_.get()));

  // Start script evaluation. Ping should be active.
  NotifyScriptEvaluationStart(version_.get());
  EXPECT_TRUE(IsPingActivated(version_.get()));

  // Finish starting the worker. Ping should still be active.
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version_->running_status());
  EXPECT_TRUE(IsPingActivated(version_.get()));
}

// Test starting a service worker from a disallowed origin.
TEST_P(ServiceWorkerVersionTest, BadOrigin) {
  // An https URL would have been allowed but http is not trustworthy.
  const GURL scope("http://www.example.com/test/");
  blink::mojom::ServiceWorkerRegistrationOptions options;
  options.scope = scope;

  auto registration = CreateNewServiceWorkerRegistration(
      helper_->context()->registry(), options, GetTestStorageKey(scope));
  auto version = CreateNewServiceWorkerVersion(
      helper_->context()->registry(), registration_.get(),
      GURL("http://www.example.com/test/service_worker.js"),
      blink::mojom::ScriptType::kClassic);
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kErrorDisallowed,
            StartServiceWorker(version.get()));
}

// Test that GetClient() returns null when requested for a client with the same
// origin but a different storage key.
TEST_P(ServiceWorkerVersionTest, GetClientWithDifferentStorageKey) {
  auto* service_worker =
      helper_->AddNewPendingServiceWorker<FakeServiceWorker>(helper_.get());
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  service_worker->RunUntilInitializeGlobalScope();
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);

  ScopedServiceWorkerClient service_worker_client =
      helper_->context()
          ->service_worker_client_owner()
          .CreateServiceWorkerClientForWorker(
              helper_->mock_render_process_id(),
              ServiceWorkerClientInfo(blink::SharedWorkerToken()));

  GURL client_url = scope_.Resolve("shared_worker.js");
  auto client_origin = url::Origin::Create(client_url);
  auto different_top_level_origin =
      url::Origin::Create(GURL("https://www.different.com/"));
  auto different_storage_key = blink::StorageKey::Create(
      client_origin, net::SchemefulSite(different_top_level_origin),
      blink::mojom::AncestorChainBit::kCrossSite,
      /*third_party_partitioning_allowed=*/true);

  service_worker_client->UpdateUrls(client_url, different_top_level_origin,
                                    different_storage_key);

  CommittedServiceWorkerClient committed_client(
      std::move(service_worker_client));
  committed_client->SetExecutionReady();

  base::test::TestFuture<blink::mojom::ServiceWorkerClientInfoPtr> future;
  service_worker->host()->GetClient(committed_client->client_uuid(),
                                    future.GetCallback());

  EXPECT_TRUE(future.Get().is_null());
}

TEST_P(ServiceWorkerVersionTest,
       StartWorker_ContentSettingsDisallowsServiceWorker_FeatureEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      features::kServiceWorkerStrictContextValidation);

  base::HistogramTester histogram_tester;
  DisallowServiceWorkerWithLogsContentBrowserClient test_browser_client;
  ContentBrowserClient* old_browser_client =
      SetBrowserClientForTesting(&test_browser_client);

  ASSERT_EQ(blink::ServiceWorkerStatusCode::kErrorDisallowed,
            StartServiceWorker(version_.get()));

  ASSERT_EQ(2ul, test_browser_client.logs().size());
  EXPECT_EQ(version_->scope(), test_browser_client.logs()[1].scope);
  EXPECT_TRUE(test_browser_client.logs()[1].site_for_cookies.IsEquivalent(
      service_worker_security_utils::site_for_cookies(version_->key())));
  EXPECT_EQ(url::Origin::Create(version_->key().top_level_site().GetURL()),
            test_browser_client.logs()[1].top_frame_origin);
  EXPECT_EQ(version_->key(), test_browser_client.logs()[1].storage_key);
  EXPECT_EQ(version_->script_url(), test_browser_client.logs()[1].script_url);

  histogram_tester.ExpectUniqueSample(
      "ServiceWorker.StartWorker.ContextValidationDifference",
      ServiceWorkerStartWorkerContextValidationDifference::kBothDisallowed, 1);

  SetBrowserClientForTesting(old_browser_client);
}

TEST_P(ServiceWorkerVersionTest,
       StartWorker_ContentSettingsDisallowsServiceWorker_FeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kServiceWorkerStrictContextValidation);

  base::HistogramTester histogram_tester;
  DisallowServiceWorkerWithLogsContentBrowserClient test_browser_client;
  ContentBrowserClient* old_browser_client =
      SetBrowserClientForTesting(&test_browser_client);

  ASSERT_EQ(blink::ServiceWorkerStatusCode::kErrorDisallowed,
            StartServiceWorker(version_.get()));

  ASSERT_EQ(2ul, test_browser_client.logs().size());
  EXPECT_EQ(version_->scope(), test_browser_client.logs()[0].scope);
  EXPECT_TRUE(test_browser_client.logs()[0].site_for_cookies.IsEquivalent(
      net::SiteForCookies::FromUrl(version_->scope())));
  EXPECT_EQ(url::Origin::Create(version_->scope()),
            test_browser_client.logs()[0].top_frame_origin);
  EXPECT_EQ(version_->key(), test_browser_client.logs()[0].storage_key);
  EXPECT_EQ(version_->script_url(), test_browser_client.logs()[0].script_url);

  histogram_tester.ExpectUniqueSample(
      "ServiceWorker.StartWorker.ContextValidationDifference",
      ServiceWorkerStartWorkerContextValidationDifference::kBothDisallowed, 1);

  SetBrowserClientForTesting(old_browser_client);
}

TEST_P(ServiceWorkerVersionTest,
       ForegroundServiceWorkerCountUpdatedByControllee) {
  // Start the worker before we have a controllee.
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  EXPECT_EQ(
      0,
      helper_->mock_render_process_host()->foreground_service_worker_count());

  {
    // Add a controllee in a different process from the service worker.
    auto service_worker_client =
        ActivateWithControllee(/*in_different_process=*/true);

    // RenderProcessHost should be notified of foreground worker.
    base::RunLoop().RunUntilIdle();
    EXPECT_EQ(
        1,
        helper_->mock_render_process_host()->foreground_service_worker_count());

    // Remove the controllee by scoping out `service_worker_client`.
  }
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(version_->HasControllee());

  // RenderProcessHost should be notified that there are no foreground workers.
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(
      0,
      helper_->mock_render_process_host()->foreground_service_worker_count());
}

TEST_P(ServiceWorkerVersionTest,
       ForegroundServiceWorkerCountNotUpdatedBySameProcessControllee) {
  // Start the worker before we have a controllee.
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  EXPECT_EQ(
      0,
      helper_->mock_render_process_host()->foreground_service_worker_count());

  // Add a controllee in the same process as the service worker.
  auto service_worker_client = ActivateWithControllee();

  // RenderProcessHost should be notified of foreground worker.
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(
      0,
      helper_->mock_render_process_host()->foreground_service_worker_count());
}

TEST_P(ServiceWorkerVersionTest,
       ForegroundServiceWorkerCountUpdatedByControlleeProcessIdChange) {
  // Start the worker before we have a controllee.
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  EXPECT_EQ(
      0,
      helper_->mock_render_process_host()->foreground_service_worker_count());

  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration_->SetActiveVersion(version_);

  // Add a controllee, but don't begin the navigation commit yet.  This will
  // cause the client to have an invalid process id like we see in real
  // navigations.
  ScopedServiceWorkerClient service_worker_client =
      CreateServiceWorkerClient(helper_->context());
  service_worker_client->UpdateUrls(registration_->scope(),
                                    registration_->key().origin(),
                                    registration_->key());
  service_worker_client->SetControllerRegistration(
      registration_, false /* notify_controllerchange */);
  EXPECT_TRUE(version_->HasControllee());
  EXPECT_TRUE(service_worker_client->controller());

  // RenderProcessHost should be notified of foreground worker.
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(
      1,
      helper_->mock_render_process_host()->foreground_service_worker_count());

  // Establish dummy connections to allow sending messages without errors.
  mojo::PendingRemote<network::mojom::CrossOriginEmbedderPolicyReporter>
      coep_reporter;
  mojo::PendingRemote<network::mojom::DocumentIsolationPolicyReporter>
      dip_reporter;
  auto dummy_coep = coep_reporter.InitWithNewPipeAndPassReceiver();
  auto dummy_dip = dip_reporter.InitWithNewPipeAndPassReceiver();

  // Now begin the navigation commit with the same process id used by the
  // worker. This should cause the worker to stop being considered foreground
  // priority.
  auto container_info = service_worker_client.CommitResponseAndRelease(
      GlobalRenderFrameHostId(version_->embedded_worker()->process_id(),
                              /*frame_routing_id=*/1),
      PolicyContainerPolicies(), std::move(coep_reporter),
      std::move(dip_reporter), ukm::UkmRecorder::GetNewSourceID());

  // RenderProcessHost should be notified of foreground worker.
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(
      0,
      helper_->mock_render_process_host()->foreground_service_worker_count());
}

TEST_P(ServiceWorkerVersionTest,
       ForegroundServiceWorkerCountUpdatedByWorkerStatus) {
  // Add a controllee in a different process from the service worker.
  auto service_worker_client =
      ActivateWithControllee(/*in_different_process=*/true);

  // RenderProcessHost should not be notified of foreground worker yet since
  // there is no worker running.
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(
      0,
      helper_->mock_render_process_host()->foreground_service_worker_count());

  // Starting the worker should notify the RenderProcessHost of the foreground
  // worker.
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  EXPECT_EQ(
      1,
      helper_->mock_render_process_host()->foreground_service_worker_count());

  // Stopping the worker should notify the RenderProcessHost that the foreground
  // worker has been removed.
  version_->StopWorker(base::DoNothing());
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(
      0,
      helper_->mock_render_process_host()->foreground_service_worker_count());
}

TEST_P(ServiceWorkerVersionTest,
       ForegroundServiceWorkerCountUpdatedByControlleeForegroundStateChange) {
  // Start the worker before we have a controllee.
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  EXPECT_EQ(
      0,
      helper_->mock_render_process_host()->foreground_service_worker_count());

  // Add a controllee in a different process from the service worker.
  auto service_worker_client =
      ActivateWithControllee(/*in_different_process=*/true);

  // RenderProcessHost should be notified of foreground worker.
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(
      1,
      helper_->mock_render_process_host()->foreground_service_worker_count());

  // Set controllee process to background priority.
  client_render_process_hosts_[0]->set_priority(
      base::Process::Priority::kBestEffort);
  version_->UpdateForegroundPriority();

  EXPECT_EQ(
      0,
      helper_->mock_render_process_host()->foreground_service_worker_count());

  // Set controllee process to foreground priority.
  client_render_process_hosts_[0]->set_priority(
      base::Process::Priority::kUserBlocking);
  version_->UpdateForegroundPriority();

  EXPECT_EQ(
      1,
      helper_->mock_render_process_host()->foreground_service_worker_count());
}

// An instance client whose fetch handler type is kNoHandler.
class NoFetchHandlerClient : public FakeEmbeddedWorkerInstanceClient {
 public:
  explicit NoFetchHandlerClient(EmbeddedWorkerTestHelper* helper)
      : FakeEmbeddedWorkerInstanceClient(helper) {}

  NoFetchHandlerClient(const NoFetchHandlerClient&) = delete;
  NoFetchHandlerClient& operator=(const NoFetchHandlerClient&) = delete;

  void EvaluateScript() override {
    host()->OnScriptEvaluationStart();
    host()->OnStarted(blink::mojom::ServiceWorkerStartStatus::kNormalCompletion,
                      blink::mojom::ServiceWorkerFetchHandlerType::kNoHandler,
                      /*has_hid_event_handlers=*/false,
                      /*has_usb_event_handlers=*/false,
                      helper()->GetNextThreadId(),
                      blink::mojom::EmbeddedWorkerStartTiming::New());
  }
};

class ServiceWorkerVersionNoFetchHandlerTest : public ServiceWorkerVersionTest {
 protected:
  void SetUp() override {
    ServiceWorkerVersionTest::SetUp();
    // Make the service worker says no handler.
    helper_->AddPendingInstanceClient(
        std::make_unique<NoFetchHandlerClient>(helper_.get()));
  }
  std::optional<ServiceWorkerVersion::FetchHandlerType> GetFetchHandlerType()
      const override {
    return ServiceWorkerVersion::FetchHandlerType::kNoHandler;
  }
};

INSTANTIATE_TEST_SUITE_P(
    All,
    ServiceWorkerVersionNoFetchHandlerTest,
    testing::ValuesIn({StorageKeyTestCase::kFirstParty,
                       StorageKeyTestCase::kThirdParty}),
    [](const testing::TestParamInfo<StorageKeyTestCase>& info) {
      switch (info.param) {
        case (StorageKeyTestCase::kFirstParty):
          return "FirstPartyStorageKey";
        case (StorageKeyTestCase::kThirdParty):
          return "ThirdPartyStorageKey";
      }
    });

TEST_P(ServiceWorkerVersionNoFetchHandlerTest,
       ForegroundServiceWorkerCountNotUpdated) {
  // Start the worker before we have a controllee.
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  EXPECT_EQ(
      0,
      helper_->mock_render_process_host()->foreground_service_worker_count());

  // Add a controllee in a different process from the service worker.
  auto service_worker_client =
      ActivateWithControllee(/*in_different_process=*/true);

  // RenderProcessHost should not be notified if the service worker does not
  // have a FetchEvent handler.
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(
      0,
      helper_->mock_render_process_host()->foreground_service_worker_count());
}

TEST_P(ServiceWorkerVersionTest, FailToStart_UseNewRendererProcess) {
  ServiceWorkerContextCore* context = helper_->context();
  int64_t id = version_->version_id();
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);

  // Start once. It should choose the "existing process".
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  EXPECT_EQ(helper_->mock_render_process_id(),
            version_->embedded_worker()->process_id());

  StopServiceWorker(version_.get());

  // Fail once.
  helper_->AddPendingInstanceClient(
      std::make_unique<FailStartInstanceClient>(helper_.get()));
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kErrorStartWorkerFailed,
            StartServiceWorker(version_.get()));
  EXPECT_EQ(1, context->GetVersionFailureCount(id));
  EXPECT_FALSE(helper_->context_wrapper()->IsLiveRunningServiceWorker(id));

  // Fail again.
  helper_->AddPendingInstanceClient(
      std::make_unique<FailStartInstanceClient>(helper_.get()));
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kErrorStartWorkerFailed,
            StartServiceWorker(version_.get()));
  EXPECT_EQ(2, context->GetVersionFailureCount(id));
  EXPECT_FALSE(helper_->context_wrapper()->IsLiveRunningServiceWorker(id));

  // Succeed. It should choose the "new process".
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  EXPECT_EQ(helper_->new_render_process_id(),
            version_->embedded_worker()->process_id());
  EXPECT_EQ(0, context->GetVersionFailureCount(id));
  EXPECT_TRUE(helper_->context_wrapper()->IsLiveRunningServiceWorker(id));
  version_->StopWorker(base::DoNothing());
  base::RunLoop().RunUntilIdle();

  // Start again. It should choose the "existing process" again as we no longer
  // force creation of a new process.
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  EXPECT_EQ(helper_->mock_render_process_id(),
            version_->embedded_worker()->process_id());
  version_->StopWorker(base::DoNothing());
  base::RunLoop().RunUntilIdle();
}

TEST_P(ServiceWorkerVersionTest, FailToStart_RestartStalledWorker) {
  std::optional<blink::ServiceWorkerStatusCode> status;
  base::RunLoop run_loop;
  // Stall in starting.
  auto* client = helper_->AddNewPendingInstanceClient<
      DelayedFakeEmbeddedWorkerInstanceClient>(helper_.get());
  client->UnblockStopWorker();
  version_->StartWorker(
      ServiceWorkerMetrics::EventType::FETCH_MAIN_FRAME,
      ReceiveServiceWorkerStatus(&status, run_loop.QuitClosure()));

  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(status);

  // The restart logic is triggered because OnStopped is called before
  // OnStarted. So the Start message is sent again. The delayed instance client
  // was already consumed, so a default fake instance client will be created,
  // which starts normally.
  bool has_stopped = false;
  version_->StopWorker(VerifyCalled(&has_stopped));
  run_loop.Run();

  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk, status.value());
  EXPECT_TRUE(has_stopped);
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version_->running_status());
  EXPECT_TRUE(helper_->context_wrapper()->IsLiveRunningServiceWorker(
      version_->version_id()));
}

// Like FailToStart_RestartStalledWorker, but starting the worker is disallowed
// by the time it stops, so it must not be restarted (crbug.com/531900625).
TEST_P(ServiceWorkerVersionTest, FailToStart_DoNotRestartDisallowedWorker) {
  std::optional<blink::ServiceWorkerStatusCode> status;
  base::RunLoop run_loop;
  // Stall in starting.
  auto* client = helper_->AddNewPendingInstanceClient<
      DelayedFakeEmbeddedWorkerInstanceClient>(helper_.get());
  client->UnblockStopWorker();
  version_->StartWorker(
      ServiceWorkerMetrics::EventType::FETCH_MAIN_FRAME,
      ReceiveServiceWorkerStatus(&status, run_loop.QuitClosure()));
  base::RunLoop().RunUntilIdle();

  DisallowServiceWorkerWithLogsContentBrowserClient test_browser_client;
  ScopedContentBrowserClientSetting browser_client_setting(
      &test_browser_client);
  version_->StopWorker(base::DoNothing());
  run_loop.Run();

  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorDisallowed, status.value());
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version_->running_status());
}

TEST_P(ServiceWorkerVersionTest, InstalledFetchEventHandlerExists) {
  auto* service_worker =
      helper_->AddNewPendingServiceWorker<FakeServiceWorker>(helper_.get());
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  service_worker->RunUntilInitializeGlobalScope();
  EXPECT_EQ(FetchHandlerExistence::EXISTS,
            service_worker->fetch_handler_existence());
}

TEST_P(ServiceWorkerVersionNoFetchHandlerTest,
       InstalledFetchEventHandlerDoesNotExist) {
  auto* service_worker =
      helper_->AddNewPendingServiceWorker<FakeServiceWorker>(helper_.get());
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  service_worker->RunUntilInitializeGlobalScope();
  EXPECT_EQ(FetchHandlerExistence::DOES_NOT_EXIST,
            service_worker->fetch_handler_existence());
}

class StoreMessageServiceWorker : public FakeServiceWorker {
 public:
  explicit StoreMessageServiceWorker(EmbeddedWorkerTestHelper* helper)
      : FakeServiceWorker(helper) {}
  ~StoreMessageServiceWorker() override = default;

  // Returns messages from AddMessageToConsole.
  const std::vector<std::pair<blink::mojom::ConsoleMessageLevel, std::string>>&
  console_messages() {
    return console_messages_;
  }

  void SetAddMessageToConsoleReceivedCallback(
      const base::RepeatingClosure& closure) {
    add_message_to_console_callback_ = closure;
  }

 private:
  void AddMessageToConsole(blink::mojom::ConsoleMessageLevel level,
                           const std::string& message) override {
    console_messages_.emplace_back(level, message);
    if (add_message_to_console_callback_)
      add_message_to_console_callback_.Run();
  }

  std::vector<std::pair<blink::mojom::ConsoleMessageLevel, std::string>>
      console_messages_;
  base::RepeatingClosure add_message_to_console_callback_;
};

TEST_P(ServiceWorkerVersionTest, AddMessageToConsole) {
  auto* service_worker =
      helper_->AddNewPendingServiceWorker<StoreMessageServiceWorker>(
          helper_.get());

  // Attempt to start the worker and immediate AddMessageToConsole should not
  // cause a crash.
  std::pair<blink::mojom::ConsoleMessageLevel, std::string> test_message =
      std::make_pair(blink::mojom::ConsoleMessageLevel::kVerbose, "");
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  version_->AddMessageToConsole(test_message.first, test_message.second);
  service_worker->RunUntilInitializeGlobalScope();
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version_->running_status());

  // Messages sent before sending StartWorker message won't be dispatched.
  ASSERT_EQ(0UL, service_worker->console_messages().size());

  // Messages sent after sending StartWorker message should be reached to
  // the renderer.
  base::RunLoop loop;
  service_worker->SetAddMessageToConsoleReceivedCallback(loop.QuitClosure());
  version_->AddMessageToConsole(test_message.first, test_message.second);
  loop.Run();
  ASSERT_EQ(1UL, service_worker->console_messages().size());
  EXPECT_EQ(test_message, service_worker->console_messages()[0]);
}

// Test that writing metadata aborts gracefully when a remote connection to
// the Storage Service is disconnected.
TEST_P(ServiceWorkerVersionTest, WriteMetadata_RemoteStorageDisconnection) {
  const std::string kMetadata("Test metadata");

  net::TestCompletionCallback completion;
  version_->script_cache_map()->WriteMetadata(version_->script_url(),
                                              base::as_byte_span(kMetadata),
                                              completion.callback());

  helper_->SimulateStorageRestartForTesting();

  ASSERT_EQ(completion.WaitForResult(), net::ERR_FAILED);
}

// Test that writing metadata aborts gracefully when the storage is disabled.
TEST_P(ServiceWorkerVersionTest, WriteMetadata_StorageDisabled) {
  const std::string kMetadata("Test metadata");

  base::RunLoop loop;
  helper_->context()->registry().DisableStorageForTesting(loop.QuitClosure());
  loop.Run();

  net::TestCompletionCallback completion;
  version_->script_cache_map()->WriteMetadata(version_->script_url(),
                                              base::as_byte_span(kMetadata),
                                              completion.callback());

  ASSERT_EQ(completion.WaitForResult(), net::ERR_FAILED);
}

// Test that writing metadata twice at the same time finishes successfully.
TEST_P(ServiceWorkerVersionTest, WriteMetadata_MultipleWrites) {
  const std::string kMetadata("Test metadata");

  net::TestCompletionCallback completion1;
  version_->script_cache_map()->WriteMetadata(version_->script_url(),
                                              base::as_byte_span(kMetadata),
                                              completion1.callback());
  net::TestCompletionCallback completion2;
  version_->script_cache_map()->WriteMetadata(version_->script_url(),
                                              base::as_byte_span(kMetadata),
                                              completion2.callback());

  ASSERT_EQ(completion1.WaitForResult(), static_cast<int>(kMetadata.size()));
  ASSERT_EQ(completion2.WaitForResult(), static_cast<int>(kMetadata.size()));
}

// Tests that adding pending external requests with different
// ServiceWorkerExternalRequestTimeoutType is handled correctly within
// ServiceWorkerVersion::pending_external_requests_.
TEST_P(ServiceWorkerVersionTest, PendingExternalRequest) {
  using TimeoutType = ServiceWorkerExternalRequestTimeoutType;
  using Result = ServiceWorkerExternalRequestResult;
  auto get_pending_request_size = [&]() -> size_t {
    return version_->pending_external_requests_.size();
  };

  std::optional<blink::ServiceWorkerStatusCode> status;
  base::RunLoop run_loop;
  version_->StartWorker(
      ServiceWorkerMetrics::EventType::UNKNOWN,
      ReceiveServiceWorkerStatus(&status, run_loop.QuitClosure()));
  ASSERT_EQ(blink::EmbeddedWorkerStatus::kStarting, version_->running_status());

  base::Uuid uuid1 = base::Uuid::GenerateRandomV4();
  base::Uuid uuid2 = base::Uuid::GenerateRandomV4();

  // Test adding request with |uuid1| and different TimeoutType-s.
  EXPECT_EQ(Result::kOk,
            version_->StartExternalRequest(uuid1, TimeoutType::kDefault));
  EXPECT_EQ(1u, get_pending_request_size());
  // |uuid1| already exists, with same or different TimeoutType.
  EXPECT_EQ(Result::kBadRequestId, version_->StartExternalRequest(
                                       uuid1, TimeoutType::kDoesNotTimeout));
  EXPECT_EQ(Result::kBadRequestId,
            version_->StartExternalRequest(uuid1, TimeoutType::kDefault));
  EXPECT_EQ(1u, get_pending_request_size());
  // |uuid2| does not exist yet.
  EXPECT_EQ(Result::kBadRequestId, version_->FinishExternalRequest(uuid2));

  // Test adding request with |uuid2|.
  EXPECT_EQ(Result::kOk, version_->StartExternalRequest(
                             uuid2, TimeoutType::kDoesNotTimeout));
  EXPECT_EQ(2u, get_pending_request_size());
  EXPECT_EQ(Result::kOk, version_->FinishExternalRequest(uuid1));
  EXPECT_EQ(Result::kBadRequestId, version_->FinishExternalRequest(uuid1));

  run_loop.Run();
}

TEST_P(ServiceWorkerVersionTest, StaleRequestTerminationWithExternalKeepalive) {
  using Result = ServiceWorkerExternalRequestResult;
  using TimeoutType = ServiceWorkerExternalRequestTimeoutType;

  std::optional<blink::ServiceWorkerStatusCode> status;
  base::RunLoop run_loop;
  version_->StartWorker(
      ServiceWorkerMetrics::EventType::UNKNOWN,
      ReceiveServiceWorkerStatus(&status, run_loop.QuitClosure()));
  run_loop.Run();
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk, status.value());
  ASSERT_EQ(blink::EmbeddedWorkerStatus::kRunning, version_->running_status());

  // Simulate the browser dispatching a new event/request to the worker.
  // Internally increments browser's latest_external_keepalive_sequence_number_.
  const base::Uuid uuid = base::Uuid::GenerateRandomV4();
  EXPECT_EQ(Result::kOk,
            version_->StartExternalRequest(uuid, TimeoutType::kDefault));

  // Verify that the browser advanced the keepalive sequence number to 1.
  const uint64_t keepalive_sequence_number =
      version_->GetLatestExternalKeepaliveSequenceNumberForTest();
  EXPECT_EQ(1u, keepalive_sequence_number);

  // Finish the request. The worker has no active requests now and is
  // technically eligible to be terminated if it has been idle long enough.
  EXPECT_EQ(Result::kOk, version_->FinishExternalRequest(uuid));
  EXPECT_EQ(0u, version_->GetExternalRequestCountForTest());

  // Simulate a delayed message arriving from the renderer. The renderer says:
  // "I was idle, can I terminate? My sequence number is 0." Because the browser
  // knows it recently dispatched a request that pushed the sequence number to
  // 1, it recognizes this request as stale.
  EXPECT_FALSE(version_->OnRequestTermination(keepalive_sequence_number - 1));

  // The browser rejects the termination. The worker stays alive to handle
  // the (potentially still arriving) events of sequence number 1.
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version_->running_status());

  // Simulate the proper, up-to-date message arriving from the renderer.
  // The renderer says: "I finished sequence number 1, and I'm idle. Can I
  // terminate?" Because the sequence number matches the browser's current
  // sequence number, it is accepted.
  EXPECT_TRUE(version_->OnRequestTermination(keepalive_sequence_number));
  EXPECT_NE(blink::EmbeddedWorkerStatus::kRunning, version_->running_status());
}

TEST_P(ServiceWorkerVersionTest,
       ClearKeepAliveAfterNonExternalRequestFinishes) {
  using Result = ServiceWorkerExternalRequestResult;
  using TimeoutType = ServiceWorkerExternalRequestTimeoutType;

  auto* service_worker =
      helper_->AddNewPendingServiceWorker<FakeServiceWorker>(helper_.get());
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  service_worker->RunUntilInitializeGlobalScope();
  ASSERT_EQ(blink::EmbeddedWorkerStatus::kRunning, version_->running_status());
  version_->endpoint()->SetIdleDelay(base::Seconds(30));

  // Start a standard (non-external) request such as ACTIVATE.
  ServiceWorkerRequestId request_id = version_->StartRequest(
      ServiceWorkerMetrics::EventType::ACTIVATE, base::DoNothing());

  // Start an external request, which sends AddKeepAlive() and clears the
  // worker's idle delay.
  const base::Uuid uuid = base::Uuid::GenerateRandomV4();
  EXPECT_EQ(Result::kOk,
            version_->StartExternalRequest(uuid, TimeoutType::kDefault));
  service_worker->FlushForTesting();
  EXPECT_FALSE(service_worker->idle_delay().has_value());

  // Finish the external request while the ACTIVATE request is still in flight.
  // ClearKeepAlive() should not be sent yet because HasWorkInBrowser() is true.
  EXPECT_EQ(Result::kOk, version_->FinishExternalRequest(uuid));
  service_worker->FlushForTesting();
  EXPECT_FALSE(service_worker->idle_delay().has_value());

  // When the remaining non-external request finishes and HasWorkInBrowser()
  // becomes false, ClearKeepAlive() must be sent so the renderer schedules its
  // idle timer.
  EXPECT_TRUE(version_->FinishRequest(request_id, /*was_handled=*/true));
  service_worker->FlushForTesting();
  EXPECT_EQ(base::Seconds(30), service_worker->idle_delay());

  // Subsequent non-external requests finishing should not re-send
  // ClearKeepAlive().
  version_->endpoint()->SetIdleDelay(base::Seconds(0));
  ServiceWorkerRequestId next_request_id = version_->StartRequest(
      ServiceWorkerMetrics::EventType::ACTIVATE, base::DoNothing());
  EXPECT_TRUE(version_->FinishRequest(next_request_id, /*was_handled=*/true));
  service_worker->FlushForTesting();
  EXPECT_EQ(base::Seconds(0), service_worker->idle_delay());
}

// Tests worker lifetime with ServiceWorkerVersion::StartExternalRequest.
TEST_P(ServiceWorkerVersionTest, WorkerLifetimeWithExternalRequest) {
  SetupTestTickClock();
  std::optional<blink::ServiceWorkerStatusCode> status;

  auto start_external_request_test =
      [&](ServiceWorkerExternalRequestTimeoutType timeout_type,
          bool expect_running) {
        SCOPED_TRACE(testing::Message()
                     << std::boolalpha << "expect_running: " << expect_running);
        auto* service_worker =
            helper_->AddNewPendingServiceWorker<FakeServiceWorker>(
                helper_.get());
        {
          // Start worker.
          base::RunLoop run_loop;
          version_->StartWorker(
              ServiceWorkerMetrics::EventType::UNKNOWN,
              ReceiveServiceWorkerStatus(&status, run_loop.QuitClosure()));
          ASSERT_EQ(blink::EmbeddedWorkerStatus::kStarting,
                    version_->running_status());

          // Add an external request.
          EXPECT_EQ(ServiceWorkerExternalRequestResult::kOk,
                    version_->StartExternalRequest(
                        base::Uuid::GenerateRandomV4(), timeout_type));
          run_loop.Run();
          EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk, status.value());
          EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning,
                    version_->running_status());
        }

        // Now advance time to check worker's running state.
        tick_clock_.Advance(kTestTimeoutBeyondRequestTimeout);
        version_->timeout_timer_.user_task().Run();
        base::RunLoop().RunUntilIdle();
        service_worker->FlushForTesting();
        EXPECT_EQ(!expect_running, service_worker->idle_delay().has_value());

        version_->OnPongFromWorker();  // Avoids ping timeout.
        const bool worker_stopped_or_stopping = version_->OnRequestTermination(
            version_->GetLatestExternalKeepaliveSequenceNumberForTest());

        EXPECT_EQ(!expect_running, worker_stopped_or_stopping);
        const bool worker_running =
            version_->running_status() == blink::EmbeddedWorkerStatus::kRunning;
        EXPECT_EQ(expect_running, worker_running);

        // Ensure the worker is stopped, so that start_external_request_test()
        // works next time.
        {
          bool has_stopped = false;
          base::RunLoop run_loop;
          version_->StopWorker(
              VerifyCalled(&has_stopped, run_loop.QuitClosure()));
          run_loop.Run();
          EXPECT_TRUE(has_stopped);
          EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped,
                    version_->running_status());
        }
      };

  start_external_request_test(ServiceWorkerExternalRequestTimeoutType::kDefault,
                              // External request with kDefault timeout stops
                              // the worker after default timeout.
                              false /* expect_running */);
  start_external_request_test(
      ServiceWorkerExternalRequestTimeoutType::kDoesNotTimeout,
      // External request with kDoesNotTimeout timeout keeps the worker running
      // beyond the default timeout.
      true /* expect_running */);
}

// Tests that a worker containing external request with
// ServiceWorkerExternalRequestTimeoutType::kDoesNotTimeout is not
// stopped by an external request with "default" timeout.
//
// Regression test for https://crbug.com/1189678
TEST_P(ServiceWorkerVersionTest,
       DefaultTimeoutRequestDoesNotAffectMaxTimeoutRequest) {
  SetupTestTickClock();
  std::optional<blink::ServiceWorkerStatusCode> status;

  using ReqTimeoutType = ServiceWorkerExternalRequestTimeoutType;
  {
    // Start worker.
    base::RunLoop run_loop;
    version_->StartWorker(
        ServiceWorkerMetrics::EventType::UNKNOWN,
        ReceiveServiceWorkerStatus(&status, run_loop.QuitClosure()));
    ASSERT_EQ(blink::EmbeddedWorkerStatus::kStarting,
              version_->running_status());

    // Add an external request, with kDoesNotTimeout timeout.
    EXPECT_EQ(ServiceWorkerExternalRequestResult::kOk,
              version_->StartExternalRequest(base::Uuid::GenerateRandomV4(),
                                             ReqTimeoutType::kDoesNotTimeout));
    run_loop.Run();
    EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk, status.value());
    EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning,
              version_->running_status());

    // Add another external request with kDefault timeout.
    EXPECT_EQ(ServiceWorkerExternalRequestResult::kOk,
              version_->StartExternalRequest(base::Uuid::GenerateRandomV4(),
                                             ReqTimeoutType::kDefault));
  }

  // Now advance time to check worker's running state.
  tick_clock_.Advance(kTestTimeoutBeyondRequestTimeout);
  version_->timeout_timer_.user_task().Run();
  version_->OnPongFromWorker();  // Avoids ping timeout.
  base::RunLoop().RunUntilIdle();

  // Expect the worker to be still running.
  const bool worker_stopped_or_stopping = version_->OnRequestTermination(
      version_->GetLatestExternalKeepaliveSequenceNumberForTest());
  EXPECT_FALSE(worker_stopped_or_stopping);
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version_->running_status());
}

TEST_P(ServiceWorkerVersionTest, SetResources) {
  // Create a new version
  scoped_refptr<ServiceWorkerVersion> version = CreateNewServiceWorkerVersion(
      helper_->context()->registry(), registration_.get(),
      GURL("https://www.example.com/test/service_worker.js"),
      blink::mojom::ScriptType::kClassic);

  // The checksum is empty because still no resource records.
  EXPECT_FALSE(version->sha256_script_checksum());

  // Set resource records.
  std::vector<storage::mojom::ServiceWorkerResourceRecordPtr> records;
  records.push_back(WriteToDiskCacheWithIdSync(
      helper_->context()->GetStorageControl(), version->script_url(), 10,
      {} /* headers */, "I'm a body", "I'm a meta data"));

  // Set fetch_handler_type, which is refereed in SetResources().
  version->set_fetch_handler_type(
      ServiceWorkerVersion::FetchHandlerType::kNotSkippable);
  version->SetResources(records);

  // The checksum has been calculated after the SetResources.
  EXPECT_EQ("CBE5CFDF7C2118A9C3D78EF1D684F3AFA089201352886449A06A6511CFEF74A7",
            version->sha256_script_checksum());
}

class ServiceWorkerVersionStaticRouterTest : public ServiceWorkerVersionTest {
 public:
  ServiceWorkerVersionStaticRouterTest() = default;
};

INSTANTIATE_TEST_SUITE_P(
    All,
    ServiceWorkerVersionStaticRouterTest,
    testing::ValuesIn({StorageKeyTestCase::kFirstParty,
                       StorageKeyTestCase::kThirdParty}),
    [](const testing::TestParamInfo<StorageKeyTestCase>& info) {
      switch (info.param) {
        case (StorageKeyTestCase::kFirstParty):
          return "FirstPartyStorageKey";
        case (StorageKeyTestCase::kThirdParty):
          return "ThirdPartyStorageKey";
      }
    });

TEST_P(ServiceWorkerVersionStaticRouterTest, SetRouterEvaluator) {
  // Create a new version
  scoped_refptr<ServiceWorkerVersion> version = CreateNewServiceWorkerVersion(
      helper_->context()->registry(), registration_.get(),
      GURL("https://www.example.com/test/service_worker.js"),
      blink::mojom::ScriptType::kClassic);
  version->set_fetch_handler_type(
      ServiceWorkerVersion::FetchHandlerType::kNotSkippable);

  // The router_evaluator should be unset on setup.
  EXPECT_FALSE(version->router_evaluator());

  // Leave the router_evaluator unset for invalid rules.
  {
    // No condition & source rule is invalid.
    blink::ServiceWorkerRouterRules rules;
    blink::ServiceWorkerRouterRule rule;
    rules.rules.emplace_back(rule);
    EXPECT_NE(version->SetupRouterEvaluator(rules),
              ServiceWorkerRouterEvaluatorErrorEnums::kNoError);
    EXPECT_FALSE(version->router_evaluator());
  }

  // Set correct rules will make the router_evaluator() return non-null.
  {
    blink::ServiceWorkerRouterRules rules;
    blink::ServiceWorkerRouterRule rule;
    rule.condition = blink::ServiceWorkerRouterCondition::WithRunningStatus(
        {blink::ServiceWorkerRouterRunningStatusCondition::RunningStatusEnum::
             kRunning});
    blink::ServiceWorkerRouterSource source;
    source.type = network::mojom::ServiceWorkerRouterSourceType::kNetwork;
    source.network_source = blink::ServiceWorkerRouterNetworkSource{};
    rule.sources.emplace_back(source);
    rules.rules.emplace_back(rule);
    EXPECT_EQ(version->SetupRouterEvaluator(rules),
              ServiceWorkerRouterEvaluatorErrorEnums::kNoError);
    EXPECT_TRUE(version->router_evaluator());
  }

  // SetupRouterEvaluator() will merge existing rules if router_evaluator()
  // already exists.
  {
    EXPECT_TRUE(version->router_evaluator());
    EXPECT_EQ(version->router_evaluator()->rules().rules.size(), 1UL);
    blink::ServiceWorkerRouterRules rules;
    blink::ServiceWorkerRouterRule rule;
    rule.condition = blink::ServiceWorkerRouterCondition::WithRunningStatus(
        {blink::ServiceWorkerRouterRunningStatusCondition::RunningStatusEnum::
             kNotRunning});
    blink::ServiceWorkerRouterSource source;
    source.type = network::mojom::ServiceWorkerRouterSourceType::kFetchEvent;
    source.fetch_event_source = blink::ServiceWorkerRouterFetchEventSource{};
    rule.sources.emplace_back(source);
    rules.rules.emplace_back(rule);
    EXPECT_EQ(version->SetupRouterEvaluator(rules),
              ServiceWorkerRouterEvaluatorErrorEnums::kNoError);
    EXPECT_TRUE(version->router_evaluator());
    EXPECT_EQ(version->router_evaluator()->rules().rules.size(), 2UL);
    auto first_rule = version->router_evaluator()->rules().rules[0];
    auto second_rule = version->router_evaluator()->rules().rules[1];
    auto&& [first_url_pattern, first_request, first_running_status,
            first_or_condition, first_not_condition] =
        first_rule.condition.get();
    EXPECT_EQ(first_running_status->status,
              blink::ServiceWorkerRouterRunningStatusCondition::
                  RunningStatusEnum::kRunning);
    EXPECT_EQ(first_rule.sources.begin()->type,
              network::mojom::ServiceWorkerRouterSourceType::kNetwork);
    auto&& [second_url_pattern, second_request, second_running_status,
            second_or_condition, second_not_condition] =
        second_rule.condition.get();
    EXPECT_EQ(second_running_status->status,
              blink::ServiceWorkerRouterRunningStatusCondition::
                  RunningStatusEnum::kNotRunning);
    EXPECT_EQ(second_rule.sources.begin()->type,
              network::mojom::ServiceWorkerRouterSourceType::kFetchEvent);
  }
}

// An instance client for controlling whether it has hid event handlers or not.
class HidEventHandlerClient : public FakeEmbeddedWorkerInstanceClient {
 public:
  HidEventHandlerClient(EmbeddedWorkerTestHelper* helper,
                        bool has_hid_event_handlers)
      : FakeEmbeddedWorkerInstanceClient(helper),
        has_hid_event_handlers_(has_hid_event_handlers) {}

  HidEventHandlerClient(const NoFetchHandlerClient&) = delete;
  HidEventHandlerClient& operator=(const NoFetchHandlerClient&) = delete;

  void EvaluateScript() override {
    host()->OnScriptEvaluationStart();
    host()->OnStarted(
        blink::mojom::ServiceWorkerStartStatus::kNormalCompletion,
        blink::mojom::ServiceWorkerFetchHandlerType::kNotSkippable,
        has_hid_event_handlers_, /*has_usb_event_handlers_=*/false,
        helper()->GetNextThreadId(),
        blink::mojom::EmbeddedWorkerStartTiming::New());
  }

 private:
  bool has_hid_event_handlers_;
};

TEST_P(ServiceWorkerVersionTest, HasHidEventHandler) {
  helper_->AddNewPendingInstanceClient<HidEventHandlerClient>(
      helper_.get(), /*has_hid_event_handlers*/ true);
  StartServiceWorker(version_.get());
  EXPECT_TRUE(version_->has_hid_event_handlers());
}

TEST_P(ServiceWorkerVersionTest, NoHidEventHandler) {
  helper_->AddNewPendingInstanceClient<HidEventHandlerClient>(
      helper_.get(), /*has_hid_event_handlers*/ false);
  StartServiceWorker(version_.get());
  EXPECT_FALSE(version_->has_hid_event_handlers());
}

// An instance client for controlling whether it has hid event handlers or not.
class UsbEventHandlerClient : public FakeEmbeddedWorkerInstanceClient {
 public:
  UsbEventHandlerClient(EmbeddedWorkerTestHelper* helper,
                        bool has_usb_event_handlers)
      : FakeEmbeddedWorkerInstanceClient(helper),
        has_usb_event_handlers_(has_usb_event_handlers) {}

  UsbEventHandlerClient(const NoFetchHandlerClient&) = delete;
  UsbEventHandlerClient& operator=(const NoFetchHandlerClient&) = delete;

  void EvaluateScript() override {
    host()->OnScriptEvaluationStart();
    host()->OnStarted(
        blink::mojom::ServiceWorkerStartStatus::kNormalCompletion,
        blink::mojom::ServiceWorkerFetchHandlerType::kNotSkippable,
        /*has_hid_event_handlers_=*/false, has_usb_event_handlers_,
        helper()->GetNextThreadId(),
        blink::mojom::EmbeddedWorkerStartTiming::New());
  }

 private:
  bool has_usb_event_handlers_;
};

TEST_P(ServiceWorkerVersionTest, HasUsbEventHandler) {
  helper_->AddNewPendingInstanceClient<UsbEventHandlerClient>(
      helper_.get(), /*has_usb_event_handlers*/ true);
  StartServiceWorker(version_.get());
  EXPECT_TRUE(version_->has_usb_event_handlers());
}

TEST_P(ServiceWorkerVersionTest, NoUsbEventHandler) {
  helper_->AddNewPendingInstanceClient<UsbEventHandlerClient>(
      helper_.get(), /*has_usb_event_handlers*/ false);
  StartServiceWorker(version_.get());
  EXPECT_FALSE(version_->has_usb_event_handlers());
}

TEST_P(ServiceWorkerVersionTest, GetInfoDefaultNavigationPreloadState) {
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration_->SetActiveVersion(version_);

  ServiceWorkerVersionInfo info = version_->GetInfo();
  EXPECT_FALSE(info.navigation_preload_state.enabled);
  EXPECT_EQ("true", info.navigation_preload_state.header);
}

TEST_P(ServiceWorkerVersionTest, GetInfoCustomNavigationPreloadState) {
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration_->SetActiveVersion(version_);

  // Enable navigation preload with a custom header via the registration.
  registration_->EnableNavigationPreload(true);
  registration_->SetNavigationPreloadHeader("custom-header-value");

  ServiceWorkerVersionInfo info = version_->GetInfo();
  EXPECT_TRUE(info.navigation_preload_state.enabled);
  EXPECT_EQ("custom-header-value", info.navigation_preload_state.header);
}

// Test that soft update is triggered after a functional event completes
// when the registration is stale (step 8).
TEST_P(ServiceWorkerVersionTest, SoftUpdate_StaleRegistration) {
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration_->SetActiveVersion(version_);
  registration_->set_last_update_check(GetYesterday());

  SimulateDispatchFunctionalEvent(ServiceWorkerMetrics::EventType::PUSH);

  EXPECT_TRUE(is_update_scheduled());
}

// Test that soft update is NOT triggered when the registration is fresh.
TEST_P(ServiceWorkerVersionTest, SoftUpdate_FreshRegistration) {
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration_->SetActiveVersion(version_);
  registration_->set_last_update_check(base::Time::Now());

  SimulateDispatchFunctionalEvent(ServiceWorkerMetrics::EventType::PUSH);

  EXPECT_FALSE(is_update_scheduled());
}

// Test that soft update is NOT triggered for non-functional events.
TEST_P(ServiceWorkerVersionTest, SoftUpdate_NonFunctionalEvent) {
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration_->SetActiveVersion(version_);
  registration_->set_last_update_check(GetYesterday());

  SimulateDispatchEvent(ServiceWorkerMetrics::EventType::FETCH_MAIN_FRAME);

  EXPECT_FALSE(is_update_scheduled());
}

// Test that soft update is NOT triggered when an installing version is present.
TEST_P(ServiceWorkerVersionTest, SoftUpdate_InstallingVersionPresent) {
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration_->SetActiveVersion(version_);
  registration_->set_last_update_check(GetYesterday());

  // Create and set an installing version.
  scoped_refptr<ServiceWorkerVersion> installing_version =
      CreateNewServiceWorkerVersion(
          helper_->context()->registry(), registration_.get(),
          GURL("https://www.example.com/test/service_worker2.js"),
          blink::mojom::ScriptType::kClassic);
  registration_->SetInstallingVersion(installing_version);

  SimulateDispatchFunctionalEvent(ServiceWorkerMetrics::EventType::PUSH);

  EXPECT_FALSE(is_update_scheduled());
}

// Test that soft update is still triggered when was_handled is false (the spec
// says soft update is unconditional on handled status).
TEST_P(ServiceWorkerVersionTest, SoftUpdate_NotHandled) {
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration_->SetActiveVersion(version_);
  registration_->set_last_update_check(GetYesterday());

  SimulateDispatchFunctionalEvent(ServiceWorkerMetrics::EventType::PUSH,
                                  /*was_handled=*/false);

  EXPECT_TRUE(is_update_scheduled());
}

// Test that IsRegistrationStale doesn't crash when context_ is null.
TEST_P(ServiceWorkerVersionTest, SoftUpdate_NullContext) {
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration_->SetActiveVersion(version_);
  registration_->set_last_update_check(GetYesterday());

  // Simulate null context by clearing it.
  StopServiceWorker(version_.get());
  helper_.reset();

  // Should not crash, and should return false (no context).
  EXPECT_FALSE(IsRegistrationStale());
}

// Test that RunAfterStartWorkerForFunctionalEvent triggers soft update on
// worker start failure when the registration is stale (step 5).
TEST_P(ServiceWorkerVersionTest,
       RunAfterStartWorkerForFunctionalEvent_WorkerStartFailure_StaleRegistration) {
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration_->SetActiveVersion(version_);
  registration_->set_last_update_check(GetYesterday());

  // Set up the worker to fail to start.
  helper_->AddPendingInstanceClient(
      std::make_unique<FailStartInstanceClient>(helper_.get()));

  std::optional<blink::ServiceWorkerStatusCode> status;
  base::RunLoop run_loop;
  version_->RunAfterStartWorkerForFunctionalEvent(
      ServiceWorkerMetrics::EventType::PUSH,
      ReceiveServiceWorkerStatus(&status, run_loop.QuitClosure()));
  run_loop.Run();

  EXPECT_NE(blink::ServiceWorkerStatusCode::kOk, status.value());
  EXPECT_TRUE(is_update_scheduled());
}

// Test that RunAfterStartWorkerForFunctionalEvent does NOT trigger soft update
// on worker start failure when the registration is fresh.
TEST_P(ServiceWorkerVersionTest,
       RunAfterStartWorkerForFunctionalEvent_WorkerStartFailure_FreshRegistration) {
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration_->SetActiveVersion(version_);
  registration_->set_last_update_check(base::Time::Now());

  // Set up the worker to fail to start.
  helper_->AddPendingInstanceClient(
      std::make_unique<FailStartInstanceClient>(helper_.get()));

  std::optional<blink::ServiceWorkerStatusCode> status;
  base::RunLoop run_loop;
  version_->RunAfterStartWorkerForFunctionalEvent(
      ServiceWorkerMetrics::EventType::PUSH,
      ReceiveServiceWorkerStatus(&status, run_loop.QuitClosure()));
  run_loop.Run();

  EXPECT_NE(blink::ServiceWorkerStatusCode::kOk, status.value());
  EXPECT_FALSE(is_update_scheduled());
}

// A synchronous observer that checks whether the `ServiceWorkerVersion` is
// still discoverable in `ServiceWorkerContextCore` while `OnStoppedSync()` is
// executing. Part of the regression test for https://crbug.com/513424000.
class SyncObserverForTest : public ServiceWorkerContextObserverSynchronous {
 public:
  SyncObserverForTest(ServiceWorkerContextWrapper* wrapper,
                      int64_t expected_version_id)
      : wrapper_(wrapper), expected_version_id_(expected_version_id) {}

  void OnStoppedSync(
      int64_t version_id,
      const GURL& scope,
      const blink::ServiceWorkerToken& service_worker_token) override {
    if (version_id != expected_version_id_) {
      return;
    }

    called_ = true;
    // Verify that the version is erased from `live_versions_` before observers
    // are notified. If it were still in the map, looking it up would wrap a raw
    // pointer undergoing destruction into a new `scoped_refptr`, causing a
    // double free.
    EXPECT_FALSE(wrapper_->GetLiveVersion(version_id));
  }

  bool called() const { return called_; }

 private:
  raw_ptr<ServiceWorkerContextWrapper> wrapper_;
  int64_t expected_version_id_;
  bool called_ = false;
};

// Verifies that during the destruction of a `ServiceWorkerVersion`, synchronous
// observers notified via `OnStoppedSync()` cannot re-acquire a reference to the
// version being destroyed (e.g. via `GetLiveVersion()`). This ensures the
// version is erased from the live map prior to observer notifications,
// preventing double-free and use-after-free vulnerabilities.
// Regression test for https://crbug.com/513424000.
TEST_P(ServiceWorkerVersionTest, RemoveLiveVersion_NoResurrection) {
  // Ensure the version starts with exactly 1 reference, representing the sole
  // reference held by `version_`.
  EXPECT_TRUE(version_->HasOneRef());

  // Initiate starting the worker. This transitions `running_status` to
  // `kStarting`, which ensures that when the version is destroyed,
  // `RemoveLiveVersion()` will notify `OnStoppedSync()` observers.
  version_->StartWorker(ServiceWorkerMetrics::EventType::UNKNOWN,
                        base::DoNothing());
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStarting, version_->running_status());

  // Attach a synchronous observer to intercept `OnStoppedSync()`.
  SyncObserverForTest sync_observer(helper_->context_wrapper(),
                                    version_->version_id());
  helper_->context_wrapper()->AddSyncObserver(&sync_observer);

  // Drop all internal references (e.g., pending timer callbacks and worker
  // hosts) that were created by `StartWorker()`, so that `version_` remains the
  // only reference.
  StopTimeoutTimer(version_.get());
  ResetWorkerHost(version_.get());
  registration_.reset();
  EXPECT_TRUE(version_->HasOneRef());

  // Trigger destruction of the version. As part of destruction,
  // `RemoveLiveVersion()` is invoked. The observer verifies that the version is
  // erased from the live map prior to the observer notification.
  version_.reset();
  EXPECT_TRUE(sync_observer.called());

  // Unregister the observer before it goes out of scope to prevent dangling
  // pointer crashes during fixture teardown.
  helper_->context_wrapper()->RemoveSyncObserver(&sync_observer);
}

// Verifies that OpenPaymentHandlerWindow() accepts calls for a service worker
// that has a pending PAYMENT_REQUEST event and opens a window.
TEST_P(ServiceWorkerVersionTest, OpenPaymentHandlerWindow_WithPendingEvent) {
  auto* service_worker =
      helper_->AddNewPendingServiceWorker<FakeServiceWorker>(helper_.get());
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  service_worker->RunUntilInitializeGlobalScope();
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);

  mojo::test::BadMessageObserver bad_message_observer;

  // Simulate a pending PAYMENT_REQUEST event.
  ServiceWorkerRequestId request_id = version_->StartRequest(
      ServiceWorkerMetrics::EventType::PAYMENT_REQUEST, base::DoNothing());

  GURL url = scope_.Resolve("payment_handler.html");
  base::test::TestFuture<bool, ServiceWorkerClientInfoPtr,
                         const std::optional<std::string>&>
      future;

  service_worker->host()->OpenPaymentHandlerWindow(
      url, blink::mojom::PaymentHandlerOpenWindowOptions::New(),
      future.GetCallback());
  EXPECT_TRUE(future.Wait());

  EXPECT_FALSE(bad_message_observer.got_bad_message());

  // Clean up the pending request.
  version_->FinishRequest(request_id, /*was_handled=*/true);
}

// Verifies that OpenPaymentHandlerWindow() rejects cross-origin URLs and kills
// the renderer.
TEST_P(ServiceWorkerVersionTest, OpenPaymentHandlerWindow_CrossOrigin) {
  auto* service_worker =
      helper_->AddNewPendingServiceWorker<FakeServiceWorker>(helper_.get());
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  service_worker->RunUntilInitializeGlobalScope();
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);

  mojo::test::BadMessageObserver bad_message_observer;

  // Cross-origin URL.
  GURL url("https://www.google.com/test/payment_handler.html");
  base::test::TestFuture<bool, ServiceWorkerClientInfoPtr,
                         const std::optional<std::string>&>
      future;

  service_worker->host()->OpenPaymentHandlerWindow(
      url, blink::mojom::PaymentHandlerOpenWindowOptions::New(),
      future.GetCallback());

  EXPECT_EQ(
      "Received PaymentRequestEvent#openWindow() request for a cross-origin "
      "URL.",
      bad_message_observer.WaitForBadMessage());
}

// Verifies that OpenPaymentHandlerWindow() rejects calls for a service worker
// that doesn't have a pending PAYMENT_REQUEST event, and kills the renderer.
TEST_P(ServiceWorkerVersionTest, OpenPaymentHandlerWindow_NoPendingEvent) {
  auto* service_worker =
      helper_->AddNewPendingServiceWorker<FakeServiceWorker>(helper_.get());
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  service_worker->RunUntilInitializeGlobalScope();
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);

  mojo::test::BadMessageObserver bad_message_observer;

  // Same-origin URL but no pending PAYMENT_REQUEST event.
  GURL url = scope_.Resolve("payment_handler.html");
  base::test::TestFuture<bool, ServiceWorkerClientInfoPtr,
                         const std::optional<std::string>&>
      future;

  service_worker->host()->OpenPaymentHandlerWindow(
      url, blink::mojom::PaymentHandlerOpenWindowOptions::New(),
      future.GetCallback());

  EXPECT_EQ(
      "Received PaymentRequestEvent#openWindow() request without a pending "
      "PaymentRequestEvent.",
      bad_message_observer.WaitForBadMessage());
}

TEST_P(ServiceWorkerVersionTest,
       OpenPaymentHandlerWindow_PreferredSizeWithFeatureEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      blink::features::kPaymentHandlerStaticCustomSize);

  auto* service_worker =
      helper_->AddNewPendingServiceWorker<FakeServiceWorker>(helper_.get());
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  service_worker->RunUntilInitializeGlobalScope();
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);

  mojo::test::BadMessageObserver bad_message_observer;

  // Simulate a pending PAYMENT_REQUEST event.
  ServiceWorkerRequestId request_id = version_->StartRequest(
      ServiceWorkerMetrics::EventType::PAYMENT_REQUEST, base::DoNothing());

  GURL url = scope_.Resolve("payment_handler.html");
  auto options = blink::mojom::PaymentHandlerOpenWindowOptions::New();
  options->preferred_inner_size = gfx::Size(400, 600);
  base::test::TestFuture<bool, ServiceWorkerClientInfoPtr,
                         const std::optional<std::string>&>
      future;

  service_worker->host()->OpenPaymentHandlerWindow(url, std::move(options),
                                                   future.GetCallback());
  EXPECT_TRUE(future.Wait());

  EXPECT_FALSE(bad_message_observer.got_bad_message());

  // Clean up the pending request.
  version_->FinishRequest(request_id, /*was_handled=*/true);
}

TEST_P(ServiceWorkerVersionTest,
       OpenPaymentHandlerWindow_PreferredSizeWithFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      blink::features::kPaymentHandlerStaticCustomSize);

  auto* service_worker =
      helper_->AddNewPendingServiceWorker<FakeServiceWorker>(helper_.get());
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  service_worker->RunUntilInitializeGlobalScope();
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);

  mojo::test::BadMessageObserver bad_message_observer;

  // Simulate a pending PAYMENT_REQUEST event, so that the request reaches the
  // preferred size checks.
  ServiceWorkerRequestId request_id = version_->StartRequest(
      ServiceWorkerMetrics::EventType::PAYMENT_REQUEST, base::DoNothing());

  GURL url = scope_.Resolve("payment_handler.html");
  auto options = blink::mojom::PaymentHandlerOpenWindowOptions::New();
  options->preferred_inner_size = gfx::Size(400, 600);
  base::test::TestFuture<bool, ServiceWorkerClientInfoPtr,
                         const std::optional<std::string>&>
      future;

  service_worker->host()->OpenPaymentHandlerWindow(url, std::move(options),
                                                   future.GetCallback());

  EXPECT_EQ(
      "Received PaymentRequestEvent#openWindow() request with a preferred "
      "size while PaymentHandlerStaticCustomSize is disabled.",
      bad_message_observer.WaitForBadMessage());

  // Clean up the pending request.
  version_->FinishRequest(request_id, /*was_handled=*/true);
}

TEST_P(ServiceWorkerVersionTest, OpenPaymentHandlerWindow_ZeroPreferredSize) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      blink::features::kPaymentHandlerStaticCustomSize);

  auto* service_worker =
      helper_->AddNewPendingServiceWorker<FakeServiceWorker>(helper_.get());
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  service_worker->RunUntilInitializeGlobalScope();
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);

  mojo::test::BadMessageObserver bad_message_observer;

  // Simulate a pending PAYMENT_REQUEST event, so that the request reaches the
  // preferred size checks.
  ServiceWorkerRequestId request_id = version_->StartRequest(
      ServiceWorkerMetrics::EventType::PAYMENT_REQUEST, base::DoNothing());

  GURL url = scope_.Resolve("payment_handler.html");
  auto options = blink::mojom::PaymentHandlerOpenWindowOptions::New();
  options->preferred_inner_size = gfx::Size(0, 600);
  base::test::TestFuture<bool, ServiceWorkerClientInfoPtr,
                         const std::optional<std::string>&>
      future;

  service_worker->host()->OpenPaymentHandlerWindow(url, std::move(options),
                                                   future.GetCallback());

  EXPECT_EQ(
      "Received PaymentRequestEvent#openWindow() request with a non-positive "
      "preferred size.",
      bad_message_observer.WaitForBadMessage());

  // Clean up the pending request.
  version_->FinishRequest(request_id, /*was_handled=*/true);
}

class ServiceWorkerVersionFencedFrameTest : public ServiceWorkerVersionTest {
 protected:
  blink::mojom::AncestorFrameType GetAncestorFrameType() const override {
    return blink::mojom::AncestorFrameType::kFencedFrame;
  }
};

INSTANTIATE_TEST_SUITE_P(
    All,
    ServiceWorkerVersionFencedFrameTest,
    testing::ValuesIn({StorageKeyTestCase::kFirstParty,
                       StorageKeyTestCase::kThirdParty}),
    [](const testing::TestParamInfo<StorageKeyTestCase>& info) {
      switch (info.param) {
        case (StorageKeyTestCase::kFirstParty):
          return "FirstPartyStorageKey";
        case (StorageKeyTestCase::kThirdParty):
          return "ThirdPartyStorageKey";
      }
    });

// Verifies that FocusClient() rejects calls for a service worker registered
// in a fenced frame and reports a bad message.
TEST_P(ServiceWorkerVersionFencedFrameTest, FocusClient_Rejected) {
  auto* service_worker =
      helper_->AddNewPendingServiceWorker<FakeServiceWorker>(helper_.get());
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  service_worker->RunUntilInitializeGlobalScope();
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);

  mojo::test::BadMessageObserver bad_message_observer;

  base::test::TestFuture<blink::mojom::FocusResultPtr> future;
  service_worker->host()->FocusClient("some-uuid", future.GetCallback());

  EXPECT_EQ("Received WindowClient#focus() request from a fenced frame.",
            bad_message_observer.WaitForBadMessage());
}

// Verifies that OpenNewTab() rejects calls for a service worker registered
// in a fenced frame and reports a bad message.
TEST_P(ServiceWorkerVersionFencedFrameTest, OpenNewTab_Rejected) {
  auto* service_worker =
      helper_->AddNewPendingServiceWorker<FakeServiceWorker>(helper_.get());
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  service_worker->RunUntilInitializeGlobalScope();
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);

  mojo::test::BadMessageObserver bad_message_observer;

  GURL url = scope_.Resolve("new_tab.html");
  base::test::TestFuture<bool, blink::mojom::ServiceWorkerClientInfoPtr,
                         const std::optional<std::string>&>
      future;

  service_worker->host()->OpenNewTab(url, future.GetCallback());

  EXPECT_EQ("Received Clients#openWindow() request from a fenced frame.",
            bad_message_observer.WaitForBadMessage());
}

// Verifies that ConsumePendingNotificationClickForPopupDelegation() returns
// false for a service worker registered in a fenced frame even with a pending
// NOTIFICATION_CLICK event.
TEST_P(ServiceWorkerVersionFencedFrameTest,
       ConsumePendingNotificationClickForPopupDelegation_Rejected) {
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);

  ServiceWorkerRequestId request_id = version_->StartRequest(
      ServiceWorkerMetrics::EventType::NOTIFICATION_CLICK, base::DoNothing());
  EXPECT_FALSE(version_->ConsumePendingNotificationClickForPopupDelegation());

  version_->FinishRequest(request_id, /*was_handled=*/true);
}

// Verifies that OpenPaymentHandlerWindow() rejects calls for a service worker
// registered in a fenced frame and reports a bad message.
TEST_P(ServiceWorkerVersionFencedFrameTest, OpenPaymentHandlerWindow_Rejected) {
  auto* service_worker =
      helper_->AddNewPendingServiceWorker<FakeServiceWorker>(helper_.get());
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  service_worker->RunUntilInitializeGlobalScope();
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);

  mojo::test::BadMessageObserver bad_message_observer;

  GURL url = scope_.Resolve("payment_handler.html");
  base::test::TestFuture<bool, blink::mojom::ServiceWorkerClientInfoPtr,
                         const std::optional<std::string>&>
      future;

  service_worker->host()->OpenPaymentHandlerWindow(
      url, blink::mojom::PaymentHandlerOpenWindowOptions::New(),
      future.GetCallback());

  EXPECT_EQ(
      "Received PaymentRequestEvent#openWindow() request from a fenced frame.",
      bad_message_observer.WaitForBadMessage());
}

// Verifies that OpenNewTab() rejects calls for a service worker that doesn't
// have a pending event that allows window interaction, and kills the renderer.
TEST_P(ServiceWorkerVersionTest, OpenNewTab_NoPendingEvent) {
  auto* service_worker =
      helper_->AddNewPendingServiceWorker<FakeServiceWorker>(helper_.get());
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  service_worker->RunUntilInitializeGlobalScope();
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);

  mojo::test::BadMessageObserver bad_message_observer;

  GURL url = scope_.Resolve("page.html");
  base::test::TestFuture<bool, ServiceWorkerClientInfoPtr,
                         const std::optional<std::string>&>
      future;

  service_worker->host()->OpenNewTab(url, future.GetCallback());

  EXPECT_EQ(
      "Received Clients#openWindow() request without a pending event that "
      "allows window interaction.",
      bad_message_observer.WaitForBadMessage());
}

// Verifies that OpenNewTab() accepts calls for a service worker that has a
// pending NOTIFICATION_CLICK event.
TEST_P(ServiceWorkerVersionTest, OpenNewTab_WithPendingNotificationClickEvent) {
  auto* service_worker =
      helper_->AddNewPendingServiceWorker<FakeServiceWorker>(helper_.get());
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  service_worker->RunUntilInitializeGlobalScope();
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);

  mojo::test::BadMessageObserver bad_message_observer;

  // Simulate a pending NOTIFICATION_CLICK event.
  ServiceWorkerRequestId request_id = version_->StartRequest(
      ServiceWorkerMetrics::EventType::NOTIFICATION_CLICK, base::DoNothing());

  GURL url = scope_.Resolve("page.html");
  base::test::TestFuture<bool, ServiceWorkerClientInfoPtr,
                         const std::optional<std::string>&>
      future;

  service_worker->host()->OpenNewTab(url, future.GetCallback());
  EXPECT_TRUE(future.Wait());

  EXPECT_FALSE(bad_message_observer.got_bad_message());

  // Clean up the pending request.
  version_->FinishRequest(request_id, /*was_handled=*/true);
}

TEST_P(ServiceWorkerVersionTest,
       ConsumePendingNotificationClickForPopupDelegation_EnforcesLifespan) {
  SetupTestTickClock();
  tick_clock_.SetNowTicks(base::TimeTicks::Now());
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);

  // Exactly at the lifespan boundary, consumption succeeds once.
  ServiceWorkerRequestId boundary_id = version_->StartRequest(
      ServiceWorkerMetrics::EventType::NOTIFICATION_CLICK, base::DoNothing());
  tick_clock_.Advance(blink::kPopupCapabilityDelegationLifespan);
  EXPECT_TRUE(version_->ConsumePendingNotificationClickForPopupDelegation());
  EXPECT_FALSE(version_->ConsumePendingNotificationClickForPopupDelegation());
  version_->FinishRequest(boundary_id, /*was_handled=*/true);

  // Past the lifespan boundary, FIFO skips the expired click and consumes the
  // fresher concurrent click; once the fresh click finishes, the expired click
  // remains ineligible.
  ServiceWorkerRequestId expired_id = version_->StartRequest(
      ServiceWorkerMetrics::EventType::NOTIFICATION_CLICK, base::DoNothing());
  tick_clock_.Advance(blink::kPopupCapabilityDelegationLifespan);
  ServiceWorkerRequestId fresh_id = version_->StartRequest(
      ServiceWorkerMetrics::EventType::NOTIFICATION_CLICK, base::DoNothing());
  tick_clock_.Advance(base::Milliseconds(1));
  EXPECT_TRUE(version_->ConsumePendingNotificationClickForPopupDelegation());
  EXPECT_FALSE(version_->ConsumePendingNotificationClickForPopupDelegation());
  version_->FinishRequest(fresh_id, /*was_handled=*/true);
  EXPECT_FALSE(version_->ConsumePendingNotificationClickForPopupDelegation());
  version_->FinishRequest(expired_id, /*was_handled=*/true);
}

TEST_P(ServiceWorkerVersionTest, OpenNewTab_BlocksPopupDelegation) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      blink::features::kCapabilityDelegationPopup);

  auto* service_worker =
      helper_->AddNewPendingServiceWorker<FakeServiceWorker>(helper_.get());
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  service_worker->RunUntilInitializeGlobalScope();
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);

  mojo::test::BadMessageObserver bad_message_observer;

  ServiceWorkerRequestId request_id = version_->StartRequest(
      ServiceWorkerMetrics::EventType::NOTIFICATION_CLICK, base::DoNothing());

  GURL url = scope_.Resolve("page.html");
  base::test::TestFuture<bool, ServiceWorkerClientInfoPtr,
                         const std::optional<std::string>&>
      future;
  service_worker->host()->OpenNewTab(url, future.GetCallback());
  EXPECT_TRUE(future.Wait());
  EXPECT_FALSE(bad_message_observer.got_bad_message());

  // The pending NOTIFICATION_CLICK was consumed by OpenNewTab(), so popup
  // delegation is no longer available for this event.
  EXPECT_FALSE(version_->ConsumePendingNotificationClickForPopupDelegation());

  version_->FinishRequest(request_id, /*was_handled=*/true);
}

TEST_P(ServiceWorkerVersionTest, PopupDelegation_BlocksOpenNewTab) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      blink::features::kCapabilityDelegationPopup);

  auto* service_worker =
      helper_->AddNewPendingServiceWorker<FakeServiceWorker>(helper_.get());
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  service_worker->RunUntilInitializeGlobalScope();
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);

  mojo::test::BadMessageObserver bad_message_observer;

  ServiceWorkerRequestId request_id = version_->StartRequest(
      ServiceWorkerMetrics::EventType::NOTIFICATION_CLICK, base::DoNothing());

  ASSERT_TRUE(version_->ConsumePendingNotificationClickForPopupDelegation());

  GURL url = scope_.Resolve("page.html");
  base::test::TestFuture<bool, ServiceWorkerClientInfoPtr,
                         const std::optional<std::string>&>
      future;
  service_worker->host()->OpenNewTab(url, future.GetCallback());
  EXPECT_TRUE(future.Wait());
  EXPECT_FALSE(bad_message_observer.got_bad_message());
  EXPECT_FALSE(std::get<0>(future.Get()));
  EXPECT_EQ(std::optional<std::string>("Not allowed to open a window."),
            std::get<2>(future.Get()));

  version_->FinishRequest(request_id, /*was_handled=*/true);
}

TEST_P(ServiceWorkerVersionTest,
       PopupDelegation_DoesNotBlockOtherEventsOpenNewTab) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      blink::features::kCapabilityDelegationPopup);

  auto* service_worker =
      helper_->AddNewPendingServiceWorker<FakeServiceWorker>(helper_.get());
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  service_worker->RunUntilInitializeGlobalScope();
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);

  mojo::test::BadMessageObserver bad_message_observer;
  GURL url = scope_.Resolve("page.html");

  // 1. Two concurrent NOTIFICATION_CLICK requests: delegating popup on one
  // leaves the second available for OpenNewTab().
  ServiceWorkerRequestId click1 = version_->StartRequest(
      ServiceWorkerMetrics::EventType::NOTIFICATION_CLICK, base::DoNothing());
  ServiceWorkerRequestId click2 = version_->StartRequest(
      ServiceWorkerMetrics::EventType::NOTIFICATION_CLICK, base::DoNothing());
  ASSERT_TRUE(version_->ConsumePendingNotificationClickForPopupDelegation());
  {
    base::test::TestFuture<bool, ServiceWorkerClientInfoPtr,
                           const std::optional<std::string>&>
        future;
    service_worker->host()->OpenNewTab(url, future.GetCallback());
    EXPECT_TRUE(future.Wait());
    EXPECT_NE(std::optional<std::string>("Not allowed to open a window."),
              std::get<2>(future.Get()));
  }
  version_->FinishRequest(click1, /*was_handled=*/true);
  version_->FinishRequest(click2, /*was_handled=*/true);

  // 2. NOTIFICATION_CLICK with popup delegation + active PAYMENT_REQUEST:
  // OpenNewTab() is allowed once (consuming the active PAYMENT_REQUEST), and a
  // second OpenNewTab() is blocked (no 2N + 1 bypass).
  ServiceWorkerRequestId click3 = version_->StartRequest(
      ServiceWorkerMetrics::EventType::NOTIFICATION_CLICK, base::DoNothing());
  ServiceWorkerRequestId payment = version_->StartRequest(
      ServiceWorkerMetrics::EventType::PAYMENT_REQUEST, base::DoNothing());
  ASSERT_TRUE(version_->ConsumePendingNotificationClickForPopupDelegation());
  {
    base::test::TestFuture<bool, ServiceWorkerClientInfoPtr,
                           const std::optional<std::string>&>
        future;
    service_worker->host()->OpenNewTab(url, future.GetCallback());
    EXPECT_TRUE(future.Wait());
    EXPECT_NE(std::optional<std::string>("Not allowed to open a window."),
              std::get<2>(future.Get()));
  }
  {
    base::test::TestFuture<bool, ServiceWorkerClientInfoPtr,
                           const std::optional<std::string>&>
        future;
    service_worker->host()->OpenNewTab(url, future.GetCallback());
    EXPECT_TRUE(future.Wait());
    EXPECT_FALSE(std::get<0>(future.Get()));
    EXPECT_EQ(std::optional<std::string>("Not allowed to open a window."),
              std::get<2>(future.Get()));
  }
  version_->FinishRequest(click3, /*was_handled=*/true);
  version_->FinishRequest(payment, /*was_handled=*/true);

  // 2b. Opposite order: OpenNewTab() consumes PAYMENT_REQUEST first, leaving
  // the concurrent NOTIFICATION_CLICK able to delegate popup.
  ServiceWorkerRequestId click3b = version_->StartRequest(
      ServiceWorkerMetrics::EventType::NOTIFICATION_CLICK, base::DoNothing());
  ServiceWorkerRequestId payment2 = version_->StartRequest(
      ServiceWorkerMetrics::EventType::PAYMENT_REQUEST, base::DoNothing());
  {
    base::test::TestFuture<bool, ServiceWorkerClientInfoPtr,
                           const std::optional<std::string>&>
        future;
    service_worker->host()->OpenNewTab(url, future.GetCallback());
    EXPECT_TRUE(future.Wait());
    EXPECT_NE(std::optional<std::string>("Not allowed to open a window."),
              std::get<2>(future.Get()));
  }
  EXPECT_TRUE(version_->ConsumePendingNotificationClickForPopupDelegation());
  {
    base::test::TestFuture<bool, ServiceWorkerClientInfoPtr,
                           const std::optional<std::string>&>
        future;
    service_worker->host()->OpenNewTab(url, future.GetCallback());
    EXPECT_TRUE(future.Wait());
    EXPECT_FALSE(std::get<0>(future.Get()));
    EXPECT_EQ(std::optional<std::string>("Not allowed to open a window."),
              std::get<2>(future.Get()));
  }
  version_->FinishRequest(click3b, /*was_handled=*/true);
  version_->FinishRequest(payment2, /*was_handled=*/true);

  // 2c. Deterministic FIFO ordering across overlapping NOTIFICATION_CLICKs:
  // delegating popup on click_first leaves click_second unconsumed even after
  // click_first finishes.
  ServiceWorkerRequestId click_first = version_->StartRequest(
      ServiceWorkerMetrics::EventType::NOTIFICATION_CLICK, base::DoNothing());
  task_environment_.AdvanceClock(base::Milliseconds(10));
  ServiceWorkerRequestId click_second = version_->StartRequest(
      ServiceWorkerMetrics::EventType::NOTIFICATION_CLICK, base::DoNothing());
  EXPECT_TRUE(version_->ConsumePendingNotificationClickForPopupDelegation());
  version_->FinishRequest(click_first, /*was_handled=*/true);
  EXPECT_TRUE(version_->ConsumePendingNotificationClickForPopupDelegation());
  EXPECT_FALSE(version_->ConsumePendingNotificationClickForPopupDelegation());
  version_->FinishRequest(click_second, /*was_handled=*/true);

  // 3. NOTIFICATION_CLICK strictly permits only one OpenNewTab() call even
  // without popup delegation.
  ServiceWorkerRequestId click4 = version_->StartRequest(
      ServiceWorkerMetrics::EventType::NOTIFICATION_CLICK, base::DoNothing());
  {
    base::test::TestFuture<bool, ServiceWorkerClientInfoPtr,
                           const std::optional<std::string>&>
        future;
    service_worker->host()->OpenNewTab(url, future.GetCallback());
    EXPECT_TRUE(future.Wait());
    EXPECT_NE(std::optional<std::string>("Not allowed to open a window."),
              std::get<2>(future.Get()));
  }
  {
    base::test::TestFuture<bool, ServiceWorkerClientInfoPtr,
                           const std::optional<std::string>&>
        future;
    service_worker->host()->OpenNewTab(url, future.GetCallback());
    EXPECT_TRUE(future.Wait());
    EXPECT_FALSE(std::get<0>(future.Get()));
    EXPECT_EQ(std::optional<std::string>("Not allowed to open a window."),
              std::get<2>(future.Get()));
  }
  version_->FinishRequest(click4, /*was_handled=*/true);
  EXPECT_FALSE(bad_message_observer.got_bad_message());
}

TEST_P(ServiceWorkerVersionTest,
       PopupDelegationSkipsExpiredClickWithoutBlockingItsOpenNewTab) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      blink::features::kCapabilityDelegationPopup);
  SetupTestTickClock();
  tick_clock_.SetNowTicks(base::TimeTicks::Now());

  auto* service_worker =
      helper_->AddNewPendingServiceWorker<FakeServiceWorker>(helper_.get());
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  service_worker->RunUntilInitializeGlobalScope();
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);

  mojo::test::BadMessageObserver bad_message_observer;
  ServiceWorkerRequestId click1 = version_->StartRequest(
      ServiceWorkerMetrics::EventType::NOTIFICATION_CLICK, base::DoNothing());
  tick_clock_.Advance(blink::kPopupCapabilityDelegationLifespan);
  ServiceWorkerRequestId click2 = version_->StartRequest(
      ServiceWorkerMetrics::EventType::NOTIFICATION_CLICK, base::DoNothing());
  tick_clock_.Advance(base::Milliseconds(1));

  // Popup delegation skips expired click1 and consumes fresh click2.
  ASSERT_TRUE(version_->ConsumePendingNotificationClickForPopupDelegation());
  version_->FinishRequest(click2, /*was_handled=*/true);

  // click1 remains unconsumed for OpenNewTab() after click2 finishes.
  base::test::TestFuture<bool, ServiceWorkerClientInfoPtr,
                         const std::optional<std::string>&>
      future;
  service_worker->host()->OpenNewTab(scope_.Resolve("page.html"),
                                     future.GetCallback());
  EXPECT_TRUE(future.Wait());
  EXPECT_NE(std::optional<std::string>("Not allowed to open a window."),
            std::get<2>(future.Get()));

  version_->FinishRequest(click1, /*was_handled=*/true);
  EXPECT_FALSE(bad_message_observer.got_bad_message());
}

TEST_P(ServiceWorkerVersionTest,
       OpenPaymentHandlerWindow_ConsumesOnlyPaymentRequestCredit) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      blink::features::kCapabilityDelegationPopup);

  auto* service_worker =
      helper_->AddNewPendingServiceWorker<FakeServiceWorker>(helper_.get());
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  service_worker->RunUntilInitializeGlobalScope();
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);

  mojo::test::BadMessageObserver bad_message_observer;
  const GURL url = scope_.Resolve("payment_handler.html");
  auto open_payment_window = [&]() {
    base::test::TestFuture<bool, ServiceWorkerClientInfoPtr,
                           const std::optional<std::string>&>
        future;
    service_worker->host()->OpenPaymentHandlerWindow(
        url, blink::mojom::PaymentHandlerOpenWindowOptions::New(),
        future.GetCallback());
    EXPECT_TRUE(future.Wait());
    return future.Take();
  };
  auto open_new_tab = [&]() {
    base::test::TestFuture<bool, ServiceWorkerClientInfoPtr,
                           const std::optional<std::string>&>
        future;
    service_worker->host()->OpenNewTab(url, future.GetCallback());
    EXPECT_TRUE(future.Wait());
    return future.Take();
  };

  // Mirror PaymentEventDispatcher + InvokeRespondWithCallback: only the primary
  // dispatch request carries a window-interaction allowance.
  ServiceWorkerRequestId payment = version_->StartRequest(
      ServiceWorkerMetrics::EventType::PAYMENT_REQUEST, base::DoNothing());
  ServiceWorkerRequestId payment_keepalive = version_->StartRequest(
      ServiceWorkerMetrics::EventType::PAYMENT_REQUEST, base::DoNothing());
  version_->DisableWindowInteractionForRequest(payment_keepalive);
  ServiceWorkerRequestId click = version_->StartRequest(
      ServiceWorkerMetrics::EventType::NOTIFICATION_CLICK, base::DoNothing());

  // First OpenPaymentHandlerWindow() spends the primary PAYMENT_REQUEST credit.
  EXPECT_NE(std::optional<std::string>(
                "Not allowed to open a window without user activation."),
            std::get<2>(open_payment_window()));
  // A second OpenPaymentHandlerWindow() cannot spend the companion keepalive or
  // the concurrent NOTIFICATION_CLICK credit.
  auto second_payment = open_payment_window();
  EXPECT_FALSE(std::get<0>(second_payment));
  EXPECT_EQ(std::optional<std::string>(
                "Not allowed to open a window without user activation."),
            std::get<2>(second_payment));
  // OpenNewTab() spends the remaining NOTIFICATION_CLICK credit (not the
  // disabled payment keepalive), exhausting popup delegation as well.
  EXPECT_NE(std::optional<std::string>("Not allowed to open a window."),
            std::get<2>(open_new_tab()));
  auto second_tab = open_new_tab();
  EXPECT_FALSE(std::get<0>(second_tab));
  EXPECT_EQ(std::optional<std::string>("Not allowed to open a window."),
            std::get<2>(second_tab));
  EXPECT_FALSE(version_->ConsumePendingNotificationClickForPopupDelegation());

  version_->FinishRequest(click, /*was_handled=*/true);
  version_->FinishRequest(payment, /*was_handled=*/true);
  EXPECT_FALSE(bad_message_observer.got_bad_message());

  // With only the disabled companion keepalive still in flight,
  // OpenPaymentHandlerWindow() is rejected as a bad message rather than
  // treating the keepalive as an active PaymentRequestEvent.
  service_worker->host()->OpenPaymentHandlerWindow(
      url, blink::mojom::PaymentHandlerOpenWindowOptions::New(),
      base::DoNothing());
  EXPECT_EQ(
      "Received PaymentRequestEvent#openWindow() request without a pending "
      "PaymentRequestEvent.",
      bad_message_observer.WaitForBadMessage());
  version_->FinishRequest(payment_keepalive, /*was_handled=*/true);
}

// Verifies that OpenNewTab() accepts calls for a service worker that has a
// pending BACKGROUND_FETCH_CLICK event.
TEST_P(ServiceWorkerVersionTest,
       OpenNewTab_WithPendingBackgroundFetchClickEvent) {
  auto* service_worker =
      helper_->AddNewPendingServiceWorker<FakeServiceWorker>(helper_.get());
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  service_worker->RunUntilInitializeGlobalScope();
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);

  mojo::test::BadMessageObserver bad_message_observer;

  // Simulate a pending BACKGROUND_FETCH_CLICK event.
  ServiceWorkerRequestId request_id = version_->StartRequest(
      ServiceWorkerMetrics::EventType::BACKGROUND_FETCH_CLICK,
      base::DoNothing());

  GURL url = scope_.Resolve("page.html");
  base::test::TestFuture<bool, ServiceWorkerClientInfoPtr,
                         const std::optional<std::string>&>
      future;

  service_worker->host()->OpenNewTab(url, future.GetCallback());
  EXPECT_TRUE(future.Wait());

  EXPECT_FALSE(bad_message_observer.got_bad_message());

  // Clean up the pending request.
  version_->FinishRequest(request_id, /*was_handled=*/true);
}

// Verifies that FocusClient() rejects calls for a service worker that doesn't
// have a pending event that allows window interaction, and kills the renderer.
TEST_P(ServiceWorkerVersionTest, FocusClient_NoPendingEvent) {
  auto* service_worker =
      helper_->AddNewPendingServiceWorker<FakeServiceWorker>(helper_.get());
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  service_worker->RunUntilInitializeGlobalScope();
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);

  mojo::test::BadMessageObserver bad_message_observer;

  base::test::TestFuture<blink::mojom::FocusResultPtr> future;
  service_worker->host()->FocusClient(
      base::Uuid::GenerateRandomV4().AsLowercaseString(), future.GetCallback());

  EXPECT_EQ(
      "Received WindowClient#focus() request without a pending event that "
      "allows window interaction.",
      bad_message_observer.WaitForBadMessage());
}

namespace {

// Test view that runs a callback from Focus() so tests can observe or inject
// re-entrant WebContents destruction during RenderWidgetHostView::Focus() in
// FocusWindowClient().
class FocusCallbackRenderWidgetHostView : public TestRenderWidgetHostView {
 public:
  FocusCallbackRenderWidgetHostView(RenderWidgetHost* rwh,
                                    base::OnceClosure on_focus)
      : TestRenderWidgetHostView(rwh), on_focus_(std::move(on_focus)) {}
  ~FocusCallbackRenderWidgetHostView() override = default;

  void Focus() override {
    if (on_focus_) {
      // Move the callback to the stack before running it, as it may
      // synchronously destroy the WebContents and `this`.
      base::OnceClosure callback = std::move(on_focus_);
      std::move(callback).Run();
    }
  }

 private:
  base::OnceClosure on_focus_;
};

// Test delegate that runs a callback from ActivateContents() so tests can
// observe activation or inject synchronous destruction during
// WebContentsImpl::Activate().
class ActivateCallbackWebContentsDelegate : public WebContentsDelegate {
 public:
  explicit ActivateCallbackWebContentsDelegate(
      base::OnceClosure on_activate = base::NullCallback())
      : on_activate_(std::move(on_activate)) {}
  ~ActivateCallbackWebContentsDelegate() override = default;

  void set_on_activate(base::OnceClosure on_activate) {
    on_activate_ = std::move(on_activate);
  }

  void ActivateContents(WebContents* contents) override {
    if (on_activate_) {
      // Move to the stack before running in case the callback destroys the
      // WebContents or resets state referenced by `this`.
      base::OnceClosure callback = std::move(on_activate_);
      std::move(callback).Run();
    }
  }

 private:
  base::OnceClosure on_activate_;
};

// Embedder stub that synchronously hands a test WebContents to DidOpenURL()
// when OpenWindow() calls ContentBrowserClient::OpenURL().
class OpenURLCallbackContentBrowserClient : public TestContentBrowserClient {
 public:
  explicit OpenURLCallbackContentBrowserClient(WebContents* web_contents)
      : web_contents_(web_contents) {}

  void OpenURL(SiteInstance* site_instance,
               const OpenURLParams& params,
               base::OnceCallback<void(WebContents*)> callback) override {
    // Clear `web_contents_` before running `callback` so the `raw_ptr` does
    // not dangle if DidOpenURL() synchronously destroys the WebContents inside
    // Activate().
    WebContents* contents = web_contents_;
    web_contents_ = nullptr;
    std::move(callback).Run(contents);
  }

 private:
  raw_ptr<WebContents> web_contents_;
};

// Bundles the WebContents, custom focus/activate hooks, and committed window
// ServiceWorkerClient needed to drive FocusWindowClient() end-to-end.
struct WindowClientFocusHarness {
  WindowClientFocusHarness(EmbeddedWorkerTestHelper* helper,
                           ServiceWorkerRegistration* registration,
                           const GURL& scope,
                           base::OnceClosure on_focus,
                           base::OnceClosure on_activate)
      : delegate(std::move(on_activate)) {
    // 1. Create a WebContents backed by `delegate` so Activate() routes into
    //    `on_activate`.
    web_contents = WebContentsTester::CreateTestWebContents(
        helper->browser_context(), nullptr);
    web_contents->SetDelegate(&delegate);

    // 2. Swap out the default TestRenderWidgetHostView with one that invokes
    //    `on_focus` during Focus(). RenderWidgetHostViewBase is
    //    self-owned; TestRenderWidgetHostView's constructor registers `this`
    //    via `rwh->SetView(this)` and RenderWidgetHostImpl deletes it via
    //    DestroyImpl(), so the raw `new` here does not leak.
    auto* frame_host =
        static_cast<RenderFrameHostImpl*>(web_contents->GetPrimaryMainFrame());
    RenderWidgetHostImpl* rwh = frame_host->GetRenderWidgetHost();
    CHECK(rwh->GetView());
    rwh->GetView()->DestroyOrDefer();
    new FocusCallbackRenderWidgetHostView(rwh, std::move(on_focus));

    // 3. Register a committed window ServiceWorkerClient matching the worker's
    //    storage key and bound to `frame_host` so FocusClient() resolves this
    //    WebContents as the target client.
    ScopedServiceWorkerClient sw_client =
        CreateServiceWorkerClient(helper->context(), scope);
    sw_client->UpdateUrls(registration->scope(), registration->key().origin(),
                          registration->key());
    client_uuid = sw_client->client_uuid();
    committed_client.emplace(std::move(sw_client), frame_host->GetGlobalId());
  }

  ~WindowClientFocusHarness() {
    if (web_contents) {
      web_contents->SetDelegate(nullptr);
    }
  }

  // Declaration order is load-bearing: `web_contents` must be destroyed before
  // `rvh_test_enabler` (which owns the test RenderViewHost environment) and
  // before `delegate` (to prevent `WebContentsImpl::delegate_` from dangling
  // if a test fails before clearing it).
  ActivateCallbackWebContentsDelegate delegate;
  RenderViewHostTestEnabler rvh_test_enabler;
  std::unique_ptr<WebContents> web_contents;
  std::optional<CommittedServiceWorkerClient> committed_client;
  std::string client_uuid;
};

}  // namespace

// Verifies that FocusClient() focuses and activates the target window client
// when a pending window interaction event is present.
TEST_P(ServiceWorkerVersionTest, FocusClient_Success) {
  // Start and activate the service worker so we can send FocusClient() over
  // its ServiceWorkerHost Mojo interface.
  auto* service_worker =
      helper_->AddNewPendingServiceWorker<FakeServiceWorker>(helper_.get());
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  service_worker->RunUntilInitializeGlobalScope();
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration_->SetActiveVersion(version_);

  // Set up a live window client whose view and delegate record Focus() and
  // Activate() without destroying any objects (baseline happy path).
  bool focused = false;
  bool activated = false;
  WindowClientFocusHarness harness(
      helper_.get(), registration_.get(), scope_,
      base::BindLambdaForTesting([&]() { focused = true; }),
      base::BindLambdaForTesting([&]() { activated = true; }));

  // Start a NOTIFICATION_CLICK request to satisfy the browser-side window
  // interaction gate; otherwise FocusClient() rejects with a bad message.
  ServiceWorkerRequestId request_id = version_->StartRequest(
      ServiceWorkerMetrics::EventType::NOTIFICATION_CLICK, base::DoNothing());

  EXPECT_FALSE(focused);
  EXPECT_FALSE(activated);

  // Trigger WindowClient#focus() and verify it focuses the view, activates the
  // WebContents, and resolves with the target client's info.
  base::test::TestFuture<blink::mojom::FocusResultPtr> future;
  service_worker->host()->FocusClient(harness.client_uuid,
                                      future.GetCallback());

  blink::mojom::FocusResultPtr result = future.Take();
  ASSERT_TRUE(result);
  ASSERT_TRUE(result->is_client());
  EXPECT_EQ(harness.client_uuid, result->get_client()->client_uuid);
  EXPECT_TRUE(focused);
  EXPECT_TRUE(activated);

  version_->FinishRequest(request_id, /*was_handled=*/true);
}

// Verifies that FocusClient() handles synchronous WebContents destruction
// during RenderWidgetHostView::Focus() and returns CLIENT_NOT_FOUND.
TEST_P(ServiceWorkerVersionTest, FocusClient_WebContentsDestroyedDuringFocus) {
  // Start and activate the service worker to obtain its ServiceWorkerHost.
  auto* service_worker =
      helper_->AddNewPendingServiceWorker<FakeServiceWorker>(helper_.get());
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  service_worker->RunUntilInitializeGlobalScope();
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration_->SetActiveVersion(version_);

  // Inject synchronous WebContents destruction inside view->Focus(), modeling
  // a synchronous platform or delegate callback that destroys the WebContents.
  // Only `web_contents` is destroyed here (matching production, where
  // ServiceWorkerClient teardown waits for async Mojo pipe disconnect), and
  // `harness` is heap-allocated so the focus callback can capture it before
  // construction completes.
  bool activated = false;
  std::unique_ptr<WindowClientFocusHarness> harness;
  harness = std::make_unique<WindowClientFocusHarness>(
      helper_.get(), registration_.get(), scope_,
      base::BindLambdaForTesting([&]() { harness->web_contents.reset(); }),
      base::BindLambdaForTesting([&]() { activated = true; }));

  // Satisfy the browser-side window interaction gate for FocusClient().
  ServiceWorkerRequestId request_id = version_->StartRequest(
      ServiceWorkerMetrics::EventType::NOTIFICATION_CLICK, base::DoNothing());

  ASSERT_TRUE(harness->web_contents);

  // Call FocusClient(). After view->Focus() destroys the WebContents,
  // FocusWindowClient() must detect the invalidated WeakPtr, skip Activate(),
  // and return CLIENT_NOT_FOUND.
  base::test::TestFuture<blink::mojom::FocusResultPtr> future;
  service_worker->host()->FocusClient(harness->client_uuid,
                                      future.GetCallback());

  blink::mojom::FocusResultPtr result = future.Take();
  ASSERT_TRUE(result);
  ASSERT_TRUE(result->is_error_code());
  EXPECT_EQ(blink::mojom::FocusError::CLIENT_NOT_FOUND,
            result->get_error_code());
  EXPECT_FALSE(harness->web_contents);
  EXPECT_FALSE(activated);

  version_->FinishRequest(request_id, /*was_handled=*/true);
}

// Verifies that FocusClient() handles synchronous WebContents destruction
// during WebContents::Activate() and returns CLIENT_NOT_FOUND.
TEST_P(ServiceWorkerVersionTest,
       FocusClient_WebContentsDestroyedDuringActivate) {
  // Start and activate the service worker to obtain its ServiceWorkerHost.
  auto* service_worker =
      helper_->AddNewPendingServiceWorker<FakeServiceWorker>(helper_.get());
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  service_worker->RunUntilInitializeGlobalScope();
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration_->SetActiveVersion(version_);

  // Allow view->Focus() to succeed, then synchronously destroy only
  // `web_contents` inside WebContents::Activate() to isolate the
  // `!weak_web_contents` / `!weak_render_frame_host` post-Activate() check.
  bool focused = false;
  std::unique_ptr<WindowClientFocusHarness> harness;
  harness = std::make_unique<WindowClientFocusHarness>(
      helper_.get(), registration_.get(), scope_,
      base::BindLambdaForTesting([&]() { focused = true; }),
      base::BindLambdaForTesting([&]() { harness->web_contents.reset(); }));

  // Satisfy the browser-side window interaction gate for FocusClient().
  ServiceWorkerRequestId request_id = version_->StartRequest(
      ServiceWorkerMetrics::EventType::NOTIFICATION_CLICK, base::DoNothing());

  ASSERT_TRUE(harness->web_contents);

  // Call FocusClient(). Focus() runs normally, Activate() destroys the
  // WebContents, and FocusWindowClient() must return CLIENT_NOT_FOUND.
  base::test::TestFuture<blink::mojom::FocusResultPtr> future;
  service_worker->host()->FocusClient(harness->client_uuid,
                                      future.GetCallback());

  blink::mojom::FocusResultPtr result = future.Take();
  ASSERT_TRUE(result);
  ASSERT_TRUE(result->is_error_code());
  EXPECT_EQ(blink::mojom::FocusError::CLIENT_NOT_FOUND,
            result->get_error_code());
  EXPECT_TRUE(focused);
  EXPECT_FALSE(harness->web_contents);

  version_->FinishRequest(request_id, /*was_handled=*/true);
}

// Verifies that FocusClient() handles synchronous ServiceWorkerClient
// destruction during WebContents::Activate() and returns CLIENT_NOT_FOUND.
TEST_P(ServiceWorkerVersionTest,
       FocusClient_ServiceWorkerClientDestroyedDuringActivate) {
  // Start and activate the service worker to obtain its ServiceWorkerHost.
  auto* service_worker =
      helper_->AddNewPendingServiceWorker<FakeServiceWorker>(helper_.get());
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  service_worker->RunUntilInitializeGlobalScope();
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration_->SetActiveVersion(version_);

  // Allow view->Focus() to succeed, then synchronously destroy only the
  // ServiceWorkerClient inside WebContents::Activate() while keeping
  // `web_contents` alive so `!weak_service_worker_client` is exercised without
  // short-circuiting on `!weak_web_contents`.
  bool focused = false;
  std::unique_ptr<WindowClientFocusHarness> harness;
  harness = std::make_unique<WindowClientFocusHarness>(
      helper_.get(), registration_.get(), scope_,
      base::BindLambdaForTesting([&]() { focused = true; }),
      base::BindLambdaForTesting([&]() {
        helper_->context()
            ->service_worker_client_owner()
            .DestroyServiceWorkerClient(harness->committed_client->AsWeakPtr());
      }));

  // Satisfy the browser-side window interaction gate for FocusClient().
  ServiceWorkerRequestId request_id = version_->StartRequest(
      ServiceWorkerMetrics::EventType::NOTIFICATION_CLICK, base::DoNothing());

  ASSERT_TRUE(harness->web_contents);
  ASSERT_TRUE(harness->committed_client->AsWeakPtr());

  // Call FocusClient(). Focus() runs normally, Activate() destroys only the
  // ServiceWorkerClient, and FocusWindowClient() must bail with
  // CLIENT_NOT_FOUND before reading fields from `weak_service_worker_client`.
  base::test::TestFuture<blink::mojom::FocusResultPtr> future;
  service_worker->host()->FocusClient(harness->client_uuid,
                                      future.GetCallback());

  blink::mojom::FocusResultPtr result = future.Take();
  ASSERT_TRUE(result);
  ASSERT_TRUE(result->is_error_code());
  EXPECT_EQ(blink::mojom::FocusError::CLIENT_NOT_FOUND,
            result->get_error_code());
  EXPECT_TRUE(focused);
  EXPECT_TRUE(harness->web_contents);
  EXPECT_FALSE(harness->committed_client->AsWeakPtr());

  version_->FinishRequest(request_id, /*was_handled=*/true);
}

// Verifies that OpenNewTab() handles synchronous WebContents destruction during
// WebContents::Activate() in DidOpenURL().
TEST_P(ServiceWorkerVersionTest,
       OpenNewTab_WebContentsDestroyedDuringActivate) {
  // Start and activate the service worker to obtain its ServiceWorkerHost.
  auto* service_worker =
      helper_->AddNewPendingServiceWorker<FakeServiceWorker>(helper_.get());
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  service_worker->RunUntilInitializeGlobalScope();
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);

  // Create the WebContents that OpenURL() will return to DidOpenURL(), and
  // wire its delegate to destroy it synchronously inside Activate().
  // Note that `delegate` is declared before `web_contents` (and its callback is
  // bound afterward) so `web_contents` is always torn down before `delegate`
  // even if an assertion fails early.
  ActivateCallbackWebContentsDelegate delegate;
  RenderViewHostTestEnabler rvh_test_enabler;
  std::unique_ptr<WebContents> web_contents =
      WebContentsTester::CreateTestWebContents(helper_->browser_context(),
                                               nullptr);
  delegate.set_on_activate(
      base::BindLambdaForTesting([&]() { web_contents.reset(); }));
  web_contents->SetDelegate(&delegate);

  // EmbeddedWorkerTestHelper sets `process_id_for_test_`, which
  // short-circuits AllocateWorkerProcess() and leaves `worker_process_map_`
  // empty. Clear that shortcut and allocate a real SiteInstance for the
  // running worker so OpenWindow() resolves a non-null SiteInstance and
  // reaches ContentBrowserClient::OpenURL() -> DidOpenURL().
  ServiceWorkerProcessManager* process_manager =
      helper_->context_wrapper()->process_manager();
  process_manager->SetProcessIdForTest(ChildProcessId());
  ServiceWorkerProcessManager::AllocatedProcessInfo allocated_info;
  ASSERT_EQ(
      blink::ServiceWorkerStatusCode::kOk,
      process_manager->AllocateWorkerProcess(
          version_->embedded_worker()->embedded_worker_id(),
          version_->script_url(),
          network::mojom::CrossOriginEmbedderPolicyValue::kNone,
          /*can_use_existing_process=*/true,
          blink::mojom::AncestorFrameType::kNormalFrame, &allocated_info));

  // Override the ContentBrowserClient for this test so OpenURL() invokes
  // DidOpenURL() with our test WebContents; restore the prior client on exit.
  OpenURLCallbackContentBrowserClient browser_client(web_contents.get());
  ScopedContentBrowserClientSetting browser_client_setting(&browser_client);

  // Satisfy the browser-side window interaction gate for OpenNewTab().
  ServiceWorkerRequestId request_id = version_->StartRequest(
      ServiceWorkerMetrics::EventType::NOTIFICATION_CLICK, base::DoNothing());

  ASSERT_TRUE(web_contents);

  // Trigger Clients#openWindow(). DidOpenURL() calls Activate(), which
  // destroys `web_contents`; DidOpenURL() must detect the invalid WeakPtr,
  // skip GetPrimaryMainFrame() / OpenURLObserver creation, and report failure.
  base::test::TestFuture<bool, ServiceWorkerClientInfoPtr,
                         const std::optional<std::string>&>
      future;
  service_worker->host()->OpenNewTab(scope_.Resolve("page.html"),
                                     future.GetCallback());

  ASSERT_TRUE(future.Wait());
  EXPECT_FALSE(std::get<0>(future.Get()));
  EXPECT_FALSE(std::get<1>(future.Get()));
  EXPECT_FALSE(web_contents);

  version_->FinishRequest(request_id, /*was_handled=*/true);
}

TEST_P(ServiceWorkerVersionTest, SetStatus_ReentrantSkipWaiting) {
  registration_->SetWaitingVersion(version_);
  version_->SetStatus(ServiceWorkerVersion::INSTALLED);
  bool callback1_called = false;
  bool callback2_called = false;

  version_->SkipWaiting(base::BindLambdaForTesting([&](bool success) {
    EXPECT_TRUE(success);
    callback1_called = true;
    // Call SkipWaiting from inside the callback.
    version_->SkipWaiting(base::BindLambdaForTesting([&](bool success2) {
      EXPECT_TRUE(success2);
      callback2_called = true;
    }));
  }));

  // Transitioning to ACTIVATED resolves skip waiting promises.
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  EXPECT_TRUE(callback1_called);
  EXPECT_TRUE(callback2_called);
}

TEST_P(ServiceWorkerVersionTest, OnStopped_MultipleInflightRequests) {
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);

  bool error_callback1_called = false;
  bool error_callback2_called = false;
  base::RunLoop run_loop;

  version_->StartRequest(
      ServiceWorkerMetrics::EventType::FETCH_MAIN_FRAME,
      base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
        EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorFailed, status);
        error_callback1_called = true;
      }));

  version_->StartRequest(
      ServiceWorkerMetrics::EventType::SYNC,
      base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
        EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorFailed, status);
        error_callback2_called = true;
      }));

  version_->StopWorker(run_loop.QuitClosure());
  run_loop.Run();

  EXPECT_TRUE(error_callback1_called);
  EXPECT_TRUE(error_callback2_called);
}

// Regression test for crbug.com/562219084: StartWorker() requests arriving
// while the registration of network restrictions is in flight must wait for
// it. If they started the worker themselves, the reply to the first request
// would start it a second time.
TEST_P(ServiceWorkerVersionTest,
       StartWorker_ConcurrentWithNetworkRestrictions) {
  PolicyContainerPolicies policies;
  policies.connection_allowlists.enforced.emplace();
  version_->SetPolicyContainerHost(
      base::MakeRefCounted<PolicyContainerHost>(std::move(policies)));

  std::optional<blink::ServiceWorkerStatusCode> status1;
  std::optional<blink::ServiceWorkerStatusCode> status2;
  base::RunLoop run_loop1;
  base::RunLoop run_loop2;

  version_->StartWorker(
      ServiceWorkerMetrics::EventType::UNKNOWN,
      ReceiveServiceWorkerStatus(&status1, run_loop1.QuitClosure()));
  version_->StartWorker(
      ServiceWorkerMetrics::EventType::UNKNOWN,
      ReceiveServiceWorkerStatus(&status2, run_loop2.QuitClosure()));
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version_->running_status());
  // Requests waiting for the registration count as work in the browser.
  EXPECT_FALSE(version_->HasNoWork());

  run_loop1.Run();
  run_loop2.Run();
  ASSERT_TRUE(status1.has_value());
  ASSERT_TRUE(status2.has_value());
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk, status1.value());
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk, status2.value());
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version_->running_status());
}

// Verifies that WARM_UP and regular StartWorker() requests arriving while the
// registration of network restrictions is in flight all complete and leave the
// worker running. In particular they must not reach
// EmbeddedWorkerInstance::SetPauseInitializingGlobalScope() twice, which
// CHECKs.
TEST_P(ServiceWorkerVersionTest,
       StartWorker_WarmUpWhileRegisteringNetworkRestrictions) {
  PolicyContainerPolicies policies;
  policies.connection_allowlists.enforced.emplace();
  version_->SetPolicyContainerHost(
      base::MakeRefCounted<PolicyContainerHost>(std::move(policies)));

  std::optional<blink::ServiceWorkerStatusCode> status1;
  std::optional<blink::ServiceWorkerStatusCode> status2;
  std::optional<blink::ServiceWorkerStatusCode> status3;
  base::RunLoop run_loop1;
  base::RunLoop run_loop2;
  base::RunLoop run_loop3;

  version_->StartWorker(
      ServiceWorkerMetrics::EventType::WARM_UP,
      ReceiveServiceWorkerStatus(&status1, run_loop1.QuitClosure()));
  version_->StartWorker(
      ServiceWorkerMetrics::EventType::WARM_UP,
      ReceiveServiceWorkerStatus(&status2, run_loop2.QuitClosure()));
  version_->StartWorker(
      ServiceWorkerMetrics::EventType::FETCH_MAIN_FRAME,
      ReceiveServiceWorkerStatus(&status3, run_loop3.QuitClosure()));
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version_->running_status());

  run_loop1.Run();
  run_loop2.Run();
  run_loop3.Run();

  ASSERT_TRUE(status1.has_value());
  ASSERT_TRUE(status2.has_value());
  ASSERT_TRUE(status3.has_value());
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk, status1.value());
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk, status2.value());
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk, status3.value());
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version_->running_status());
}

// Verifies that StartWorker() requests waiting for network restrictions
// registration fail with kErrorRedundant, without starting the worker, if the
// version is doomed in the meantime.
TEST_P(ServiceWorkerVersionTest,
       StartWorker_DoomWhileRegisteringNetworkRestrictions) {
  PolicyContainerPolicies policies;
  policies.connection_allowlists.enforced.emplace();
  version_->SetPolicyContainerHost(
      base::MakeRefCounted<PolicyContainerHost>(std::move(policies)));

  std::optional<blink::ServiceWorkerStatusCode> status1;
  std::optional<blink::ServiceWorkerStatusCode> status2;
  base::RunLoop run_loop1;
  base::RunLoop run_loop2;

  version_->StartWorker(
      ServiceWorkerMetrics::EventType::UNKNOWN,
      ReceiveServiceWorkerStatus(&status1, run_loop1.QuitClosure()));
  version_->StartWorker(
      ServiceWorkerMetrics::EventType::UNKNOWN,
      ReceiveServiceWorkerStatus(&status2, run_loop2.QuitClosure()));
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version_->running_status());

  version_->Doom();

  run_loop1.Run();
  run_loop2.Run();

  ASSERT_TRUE(status1.has_value());
  ASSERT_TRUE(status2.has_value());
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorRedundant, status1.value());
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorRedundant, status2.value());
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version_->running_status());
}

// Verifies that destroying the version while network restrictions registration
// is in flight aborts the waiting StartWorker() requests with kErrorAbort.
TEST_P(ServiceWorkerVersionTest,
       StartWorker_DestroyVersionWhileRegisteringNetworkRestrictions) {
  PolicyContainerPolicies policies;
  policies.connection_allowlists.enforced.emplace();
  version_->SetPolicyContainerHost(
      base::MakeRefCounted<PolicyContainerHost>(std::move(policies)));

  std::optional<blink::ServiceWorkerStatusCode> status;
  base::RunLoop run_loop;

  version_->StartWorker(
      ServiceWorkerMetrics::EventType::UNKNOWN,
      ReceiveServiceWorkerStatus(&status, run_loop.QuitClosure()));
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version_->running_status());

  base::WeakPtr<ServiceWorkerVersion> weak_version = version_->GetWeakPtr();
  registration_.reset();
  version_.reset();
  EXPECT_FALSE(weak_version);

  run_loop.Run();
  ASSERT_TRUE(status.has_value());
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorAbort, status.value());
}

// Verifies that a StartWorker() request waiting for network restrictions
// registration proceeds if the network context is disconnected before it
// replies, rather than waiting forever.
TEST_P(
    ServiceWorkerVersionTest,
    StartWorker_NetworkContextDisconnectedWhileRegisteringNetworkRestrictions) {
  PolicyContainerPolicies policies;
  policies.connection_allowlists.enforced.emplace();
  version_->SetPolicyContainerHost(
      base::MakeRefCounted<PolicyContainerHost>(std::move(policies)));

  // Send the registration to a network context that never replies.
  mojo::PendingRemote<network::mojom::NetworkContext> network_context;
  mojo::PendingReceiver<network::mojom::NetworkContext> receiver =
      network_context.InitWithNewPipeAndPassReceiver();
  helper_->context_wrapper()->storage_partition()->SetNetworkContextForTesting(
      std::move(network_context));

  std::optional<blink::ServiceWorkerStatusCode> status;
  base::RunLoop run_loop;

  version_->StartWorker(
      ServiceWorkerMetrics::EventType::UNKNOWN,
      ReceiveServiceWorkerStatus(&status, run_loop.QuitClosure()));
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version_->running_status());

  receiver.reset();

  run_loop.Run();
  ASSERT_TRUE(status.has_value());
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk, status.value());
}

// Verifies that StartWorkerAfterNetworkRestrictions() aborts queued requests
// when the context is shut down while network restrictions registration is in
// flight and a callback releases the final external reference.
TEST_P(ServiceWorkerVersionTest,
       StartWorker_ContextDestroyedWhileRegisteringNetworkRestrictions) {
  SetEnforcedConnectionAllowlist();
  mojo::PendingReceiver<network::mojom::NetworkContext> receiver =
      BindUnservicedNetworkContext();

  base::WeakPtr<ServiceWorkerVersion> weak_version = version_->GetWeakPtr();
  std::optional<blink::ServiceWorkerStatusCode> status1;
  std::optional<blink::ServiceWorkerStatusCode> status2;
  base::RunLoop run_loop1;
  base::RunLoop run_loop2;

  scoped_refptr<ServiceWorkerVersion> held_version = std::move(version_);
  held_version->StartWorker(
      ServiceWorkerMetrics::EventType::UNKNOWN,
      base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
        status1 = status;
        held_version.reset();
        EXPECT_FALSE(weak_version);
        run_loop1.Quit();
      }));
  held_version->StartWorker(
      ServiceWorkerMetrics::EventType::UNKNOWN,
      ReceiveServiceWorkerStatus(&status2, run_loop2.QuitClosure()));
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped,
            held_version->running_status());

  registration_.reset();
  ASSERT_TRUE(weak_version);
  ASSERT_TRUE(held_version->HasOneRef());

  helper_->ShutdownContext();
  ASSERT_TRUE(weak_version);
  ASSERT_FALSE(held_version->context());

  receiver.reset();
  run_loop1.Run();
  run_loop2.Run();

  ASSERT_TRUE(status1.has_value());
  ASSERT_TRUE(status2.has_value());
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorAbort, status1.value());
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorAbort, status2.value());
  EXPECT_FALSE(weak_version);
}

// Verifies that multiple WARM_UP requests awaiting network restrictions
// registration abort when the context is shut down prior to completion, without
// setting `pause_initializing_global_scope_` on the stopped worker.
TEST_P(ServiceWorkerVersionTest,
       StartWorker_WarmUpContextDestroyedWhileRegisteringNetworkRestrictions) {
  SetEnforcedConnectionAllowlist();
  mojo::PendingReceiver<network::mojom::NetworkContext> receiver =
      BindUnservicedNetworkContext();

  base::WeakPtr<ServiceWorkerVersion> weak_version = version_->GetWeakPtr();
  std::optional<blink::ServiceWorkerStatusCode> status1;
  std::optional<blink::ServiceWorkerStatusCode> status2;
  base::RunLoop run_loop1;
  base::RunLoop run_loop2;

  scoped_refptr<ServiceWorkerVersion> held_version = std::move(version_);
  held_version->StartWorker(
      ServiceWorkerMetrics::EventType::WARM_UP,
      ReceiveServiceWorkerStatus(&status1, run_loop1.QuitClosure()));
  held_version->StartWorker(
      ServiceWorkerMetrics::EventType::WARM_UP,
      base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
        status2 = status;
        EXPECT_FALSE(
            held_version->embedded_worker()->pause_initializing_global_scope());
        held_version.reset();
        run_loop2.Quit();
      }));
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped,
            held_version->running_status());

  registration_.reset();
  ASSERT_TRUE(weak_version);
  ASSERT_TRUE(held_version->HasOneRef());

  helper_->ShutdownContext();
  ASSERT_TRUE(weak_version);
  ASSERT_FALSE(held_version->context());

  receiver.reset();
  run_loop1.Run();
  run_loop2.Run();

  ASSERT_TRUE(status1.has_value());
  ASSERT_TRUE(status2.has_value());
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorAbort, status1.value());
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorAbort, status2.value());
  EXPECT_FALSE(weak_version);
}

// Verifies that FinishStartWorker() preserves the lifetime of `this` across
// `start_callbacks_` and `warm_up_callbacks_` when invoked without an outer
// strong reference (for example, via OnStartSent()) and a start callback
// releases the final external reference.
TEST_P(ServiceWorkerVersionTest,
       FinishStartWorker_VersionDestroyedDuringStartCallback) {
  auto* client = helper_->AddNewPendingInstanceClient<
      DelayedFakeEmbeddedWorkerInstanceClient>(helper_.get());

  base::WeakPtr<ServiceWorkerVersion> weak_version = version_->GetWeakPtr();
  scoped_refptr<ServiceWorkerVersion> held_version = std::move(version_);
  std::optional<blink::ServiceWorkerStatusCode> warm_up_status;
  std::optional<blink::ServiceWorkerStatusCode> start_status;

  held_version->StartWorker(
      ServiceWorkerMetrics::EventType::WARM_UP,
      base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
        warm_up_status = status;
        EXPECT_TRUE(weak_version);
      }));
  // Stop the startup timeout timer prior to running a RunLoop under MOCK_TIME
  // to prevent OnTimeoutTimer() from aborting startup.
  StopTimeoutTimer(held_version.get());
  client->RunUntilStartWorker();
  ASSERT_EQ(blink::EmbeddedWorkerStatus::kStarting,
            held_version->running_status());

  held_version->StartWorker(
      ServiceWorkerMetrics::EventType::UNKNOWN,
      base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
        start_status = status;
        held_version.reset();
        EXPECT_TRUE(weak_version);
      }));
  ASSERT_FALSE(
      held_version->embedded_worker()->pause_initializing_global_scope());

  // Release remaining references such that `held_version` holds the sole
  // reference to the version when OnStartSent() invokes FinishStartWorker().
  ResetWorkerHost(held_version.get());
  registration_.reset();
  ASSERT_TRUE(weak_version);
  ASSERT_TRUE(held_version->HasOneRef());

  NotifyStartSent(held_version.get(),
                  blink::ServiceWorkerStatusCode::kErrorStartWorkerFailed);

  ASSERT_TRUE(start_status.has_value());
  ASSERT_TRUE(warm_up_status.has_value());
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorStartWorkerFailed,
            start_status.value());
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorStartWorkerFailed,
            warm_up_status.value());
  EXPECT_FALSE(weak_version);
}

// Verifies that StartWorkerInternal() preserves the lifetime of the version
// (and its owned `embedded_worker_`) across EmbeddedWorkerInstance::Start()
// when an OnRunningStateChanged observer releases the final external reference
// during OnStarting().
TEST_P(ServiceWorkerVersionTest, StartWorker_VersionDestroyedDuringOnStarting) {
  base::WeakPtr<ServiceWorkerVersion> weak_version = version_->GetWeakPtr();
  scoped_refptr<ServiceWorkerVersion> held_version = std::move(version_);
  ASSERT_TRUE(held_version->HasOneRef());

  class DropVersionOnStartingObserver : public ServiceWorkerVersion::Observer {
   public:
    DropVersionOnStartingObserver(ServiceWorkerVersion* version,
                                  base::OnceClosure on_starting)
        : on_starting_(std::move(on_starting)) {
      observation_.Observe(version);
    }
    ~DropVersionOnStartingObserver() override = default;

    void OnRunningStateChanged(ServiceWorkerVersion* version) override {
      if (version->running_status() == blink::EmbeddedWorkerStatus::kStarting) {
        observed_starting_ = true;
        observation_.Reset();
        std::move(on_starting_).Run();
      }
    }

    bool observed_starting() const { return observed_starting_; }

   private:
    base::OnceClosure on_starting_;
    bool observed_starting_ = false;
    base::ScopedObservation<ServiceWorkerVersion,
                            ServiceWorkerVersion::Observer>
        observation_{this};
  };

  DropVersionOnStartingObserver observer(held_version.get(),
                                         base::BindLambdaForTesting([&]() {
                                           held_version.reset();
                                           EXPECT_TRUE(weak_version);
                                         }));

  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(held_version.get()));
  EXPECT_TRUE(observer.observed_starting());
  ASSERT_TRUE(weak_version);

  // Stopping the worker destroys `worker_host_` and its self-references,
  // permitting the version to be deallocated.
  StopServiceWorker(weak_version.get());
  EXPECT_FALSE(weak_version);
}

// Verifies that NavigateClient() keeps the version alive across
// service_worker_client_utils::NavigateClient() when the last external
// reference is dropped before NotifyClientNavigated() runs
// (crbug.com/583907056).
TEST_P(ServiceWorkerVersionTest,
       NavigateClient_VersionDestroyedDuringNavigation) {
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  StopTimeoutTimer(version_.get());
  ResetWorkerHost(version_.get());
  std::optional<CommittedServiceWorkerClient> client = ActivateWithControllee();

  ServiceWorkerVersion* raw_version = version_.get();
  base::WeakPtr<ServiceWorkerVersion> weak_version = version_->GetWeakPtr();
  bool callback_called = false;

  static_cast<blink::mojom::ServiceWorkerHost*>(raw_version)
      ->NavigateClient(
          (*client)->client_uuid(), scope_.Resolve("page.html"),
          base::BindLambdaForTesting(
              [&](bool success,
                  blink::mojom::ServiceWorkerClientInfoPtr client_info,
                  const std::optional<std::string>& error_msg) {
                callback_called = true;
                (*client)->SetControllerRegistration(
                    nullptr, /*notify_controllerchange=*/false);
                registration_->SetActiveVersion(nullptr);
                registration_.reset();
                version_.reset();
              }));

  EXPECT_TRUE(callback_called);
  EXPECT_FALSE(weak_version);
}

// Verifies that OpenWindow() keeps the version alive across
// service_worker_client_utils::OpenWindow() when the last external reference is
// dropped before NotifyWindowOpened() runs.
TEST_P(ServiceWorkerVersionTest, OpenNewTab_VersionDestroyedDuringOpenWindow) {
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  version_->StartRequest(ServiceWorkerMetrics::EventType::NOTIFICATION_CLICK,
                         base::DoNothing());

  StopTimeoutTimer(version_.get());
  ResetWorkerHost(version_.get());
  ServiceWorkerVersion* raw_version = version_.get();
  base::WeakPtr<ServiceWorkerVersion> weak_version = version_->GetWeakPtr();
  bool callback_called = false;

  static_cast<blink::mojom::ServiceWorkerHost*>(raw_version)
      ->OpenNewTab(scope_.Resolve("page.html"),
                   base::BindLambdaForTesting(
                       [&](bool success,
                           blink::mojom::ServiceWorkerClientInfoPtr client_info,
                           const std::optional<std::string>& error_msg) {
                         callback_called = true;
                         registration_.reset();
                         version_.reset();
                       }));

  EXPECT_TRUE(callback_called);
  EXPECT_FALSE(weak_version);
}

// Verifies that OnNoWorkInBrowser() keeps the version alive across
// ServiceWorkerRegistration::OnNoWork() when synchronous activation of a
// waiting version drops `registration_->active_version_` before `observers_`
// are notified.
TEST_P(ServiceWorkerVersionTest,
       OnNoWorkInBrowser_VersionDestroyedDuringActivation) {
  auto* client = helper_->AddNewPendingInstanceClient<
      DelayedFakeEmbeddedWorkerInstanceClient>(helper_.get());
  client->UnblockStartWorker();

  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  ResetWorkerHost(version_.get());
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration_->SetActiveVersion(version_);

  ServiceWorkerRequestId request_id = version_->StartRequest(
      ServiceWorkerMetrics::EventType::FETCH_MAIN_FRAME, base::DoNothing());

  scoped_refptr<ServiceWorkerVersion> waiting_version =
      CreateNewServiceWorkerVersion(
          helper_->context()->registry(), registration_.get(),
          GURL("https://www.example.com/test/service_worker_v2.js"),
          blink::mojom::ScriptType::kClassic);
  waiting_version->set_fetch_handler_type(
      ServiceWorkerVersion::FetchHandlerType::kNotSkippable);
  waiting_version->SetStatus(ServiceWorkerVersion::INSTALLED);
  registration_->SetWaitingVersion(waiting_version);

  // Calling SkipWaiting() while `version_` has an in-flight request marks
  // `registration_` ready to activate once work finishes and requests idle
  // termination ASAP (`needs_to_be_terminated_asap_ = true`).
  static_cast<blink::mojom::ServiceWorkerHost*>(waiting_version.get())
      ->SkipWaiting(base::DoNothing());
  waiting_version.reset();

  // With DevTools attached and `needs_to_be_terminated_asap_` set,
  // OnRequestTermination() transitions `version_` to `kStopping` with
  // `worker_is_idle_on_renderer_ = true` while `request_id` is still in-flight.
  version_->SetDevToolsAttached(true);
  EXPECT_TRUE(RequestTermination(version_.get()));
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopping, version_->running_status());

  struct NoWorkObserver : public ServiceWorkerVersion::Observer {
    void OnNoWork(ServiceWorkerVersion* version) override {
      ++no_work_count;
      version->RemoveObserver(this);
    }
    int no_work_count = 0;
  } observer;
  version_->AddObserver(&observer);

  StopTimeoutTimer(version_.get());
  ServiceWorkerVersion* raw_version = version_.get();
  base::WeakPtr<ServiceWorkerVersion> weak_version = version_->GetWeakPtr();
  // Drop the test's reference so `registration_->active_version_` holds the
  // sole reference to `raw_version`.
  version_.reset();
  ASSERT_TRUE(weak_version);
  EXPECT_TRUE(raw_version->HasOneRef());

  // Finishing the last request calls OnNoWorkInBrowser(), which invokes
  // registration_->OnNoWork() -> ActivateWaitingVersion(), replacing
  // `registration_->active_version_` before `observers_` are notified.
  EXPECT_TRUE(raw_version->FinishRequest(request_id, /*was_handled=*/true));
  EXPECT_EQ(1, observer.no_work_count);
  EXPECT_FALSE(weak_version);
}

// Verifies that FinishRequestWithFetchCount() keeps the version alive until it
// returns when removing the in-flight request destroys an error callback
// holding the sole remaining reference to the version.
TEST_P(ServiceWorkerVersionTest,
       FinishRequest_VersionDestroyedByErrorCallback) {
  auto* client = helper_->AddNewPendingInstanceClient<
      DelayedFakeEmbeddedWorkerInstanceClient>(helper_.get());
  client->UnblockStartWorker();

  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  ResetWorkerHost(version_.get());
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);

  ServiceWorkerRequestId request_id = version_->StartRequest(
      ServiceWorkerMetrics::EventType::FETCH_MAIN_FRAME,
      base::BindOnce([](scoped_refptr<ServiceWorkerVersion>,
                        blink::ServiceWorkerStatusCode) {},
                     version_));

  // Transition `version_` to `kStopping` with `worker_is_idle_on_renderer_`
  // set while `request_id` is still in-flight so FinishRequest() reaches
  // OnNoWorkInBrowser() and notifies observers after removing `request_id`.
  version_->SetDevToolsAttached(true);
  version_->TriggerIdleTerminationAsap();
  ASSERT_TRUE(RequestTermination(version_.get()));
  ASSERT_EQ(blink::EmbeddedWorkerStatus::kStopping, version_->running_status());

  ServiceWorkerVersion* raw_version = version_.get();
  base::WeakPtr<ServiceWorkerVersion> weak_version = version_->GetWeakPtr();
  NoWorkObserver observer(raw_version);

  StopTimeoutTimer(version_.get());
  // Drop all external references so the in-flight request's error callback
  // holds the sole reference to `raw_version`.
  registration_.reset();
  version_.reset();
  ASSERT_TRUE(weak_version);
  ASSERT_TRUE(raw_version->HasOneRef());

  EXPECT_TRUE(raw_version->FinishRequest(request_id, /*was_handled=*/true));
  EXPECT_EQ(1, observer.no_work_count());
  EXPECT_FALSE(weak_version);
}

// Verifies that a non-timing-out external request does not retain a
// self-reference cycle that keeps a doomed, otherwise unreferenced version
// alive.
TEST_P(ServiceWorkerVersionTest,
       StartExternalRequest_DoesNotHoldSelfReference) {
  using Result = ServiceWorkerExternalRequestResult;
  using TimeoutType = ServiceWorkerExternalRequestTimeoutType;

  auto* client = helper_->AddNewPendingInstanceClient<
      DelayedFakeEmbeddedWorkerInstanceClient>(helper_.get());
  client->UnblockStartWorker();

  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));

  const base::Uuid active_uuid = base::Uuid::GenerateRandomV4();
  ASSERT_EQ(Result::kOk, version_->StartExternalRequest(
                             active_uuid, TimeoutType::kDoesNotTimeout));
  ASSERT_EQ(1u, version_->GetExternalRequestCountForTest());

  version_->Doom();
  ASSERT_EQ(blink::EmbeddedWorkerStatus::kStopping, version_->running_status());
  ASSERT_EQ(1u, version_->GetExternalRequestCountForTest());

  StopTimeoutTimer(version_.get());
  ResetWorkerHost(version_.get());
  base::WeakPtr<ServiceWorkerVersion> weak_version = version_->GetWeakPtr();

  registration_.reset();
  EXPECT_TRUE(version_->HasOneRef());
  version_.reset();
  EXPECT_FALSE(weak_version);
}

// Verifies that a default-timeout external request is still cleaned up via
// WeakPtr on timeout while the version is alive.
TEST_P(ServiceWorkerVersionTest, StartExternalRequest_CleanedUpOnTimeout) {
  using Result = ServiceWorkerExternalRequestResult;
  using TimeoutType = ServiceWorkerExternalRequestTimeoutType;

  SetupTestTickClock();
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));

  const base::Uuid timeout_uuid = base::Uuid::GenerateRandomV4();
  ASSERT_EQ(Result::kOk, version_->StartExternalRequest(timeout_uuid,
                                                        TimeoutType::kDefault));
  EXPECT_EQ(1u, version_->GetExternalRequestCountForTest());

  tick_clock_.Advance(kTestTimeoutBeyondRequestTimeout);
  version_->RunUserTasksForTesting();
  EXPECT_EQ(0u, version_->GetExternalRequestCountForTest());
}

// Verifies that FinishRequestWithFetchCount() does not resurrect the refcount,
// schedule updates, or notify OnNoWorkInBrowser() if re-entered from a
// callback run during ~ServiceWorkerVersion().
TEST_P(ServiceWorkerVersionTest, FinishRequest_ReenteredDuringDestructor) {
  auto* client = helper_->AddNewPendingInstanceClient<
      DelayedFakeEmbeddedWorkerInstanceClient>(helper_.get());
  client->UnblockStartWorker();

  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration_->set_last_update_check(GetYesterday());
  ASSERT_TRUE(IsRegistrationStale());

  ServiceWorkerRequestId request_id = version_->StartRequestForFunctionalEvent(
      ServiceWorkerMetrics::EventType::FETCH_MAIN_FRAME, base::DoNothing());

  // Transition `version_` to `kStopping` with `worker_is_idle_on_renderer_`
  // set while `request_id` is still in-flight so all three `!in_dtor_` guards
  // (`protect`, `ScheduleUpdate`, and `OnNoWorkInBrowser`) are exercised when
  // `FinishRequest()` runs inside `~ServiceWorkerVersion()`.
  version_->SetDevToolsAttached(true);
  version_->TriggerIdleTerminationAsap();
  ASSERT_TRUE(RequestTermination(version_.get()));
  ASSERT_EQ(blink::EmbeddedWorkerStatus::kStopping, version_->running_status());
  StopTimeoutTimer(version_.get());

  base::WeakPtr<ServiceWorkerVersion> weak_version = version_->GetWeakPtr();
  NoWorkObserver observer(version_.get());
  bool callback_called = false;
  // In `kStopping`, StartWorker() queues into `start_callbacks_` without
  // resetting `worker_is_idle_on_renderer_`.
  version_->StartWorker(
      ServiceWorkerMetrics::EventType::FETCH_MAIN_FRAME,
      base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
        callback_called = true;
        EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorAbort, status);
        ASSERT_TRUE(weak_version);
        EXPECT_TRUE(
            weak_version->FinishRequest(request_id, /*was_handled=*/false));
      }));
  ASSERT_TRUE(HasStartCallbacks(version_.get()));

  ResetWorkerHost(version_.get());
  ASSERT_TRUE(version_->HasOneRef());

  // Dropping the last reference runs `start_callbacks_` synchronously inside
  // `~ServiceWorkerVersion()` while `in_dtor_` is true and `weak_version` is
  // still valid.
  version_.reset();
  EXPECT_TRUE(callback_called);
  EXPECT_EQ(0, observer.no_work_count());
  EXPECT_FALSE(weak_version);
}

// Regression test for crbug.com/585428627: long-lived workers must support
// request IDs beyond INT32_MAX without exhausting `inflight_requests_` or
// truncating IDs across completion, callback, timeout, and external-request
// lookup paths.
TEST_P(ServiceWorkerVersionTest, RequestIdsExceedInt32Max) {
  constexpr int64_t kInt32Max = std::numeric_limits<int32_t>::max();
  constexpr ServiceWorkerRequestId kLargeFinishId =
      ServiceWorkerRequestId::FromUnsafeValue(kInt32Max + 1);
  constexpr ServiceWorkerRequestId kLargeSimpleCallbackId =
      ServiceWorkerRequestId::FromUnsafeValue(kInt32Max + 2);
  constexpr ServiceWorkerRequestId kLargePushCallbackId =
      ServiceWorkerRequestId::FromUnsafeValue(kInt32Max + 3);
  constexpr ServiceWorkerRequestId kLargeTimeoutId =
      ServiceWorkerRequestId::FromUnsafeValue(kInt32Max + 4);
  constexpr ServiceWorkerRequestId kLargeExternalId =
      ServiceWorkerRequestId::FromUnsafeValue(kInt32Max + 5);

  static_assert(HasStrongInflightRequestKeyType());
  static_assert(
      std::is_same_v<ServiceWorkerRequestId::underlying_type, int64_t>);
  static_assert(!std::is_convertible_v<ServiceWorkerRequestId, int32_t>);

  SetupTestTickClock();
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));

  // 1. Direct FinishRequest() distinguishes the 64-bit ID from its truncated
  // 32-bit value.
  AddInflightRequestWithId(
      kLargeFinishId, ServiceWorkerMetrics::EventType::PUSH, base::DoNothing(),
      ServiceWorkerVersion::kRequestTimeout,
      ServiceWorkerVersion::KILL_ON_TIMEOUT);
  EXPECT_FALSE(
      version_->FinishRequest(ServiceWorkerRequestId::FromUnsafeValue(
                                  static_cast<int32_t>(kLargeFinishId.value())),
                              /*was_handled=*/true));
  EXPECT_TRUE(version_->FinishRequest(kLargeFinishId, /*was_handled=*/true));

  // 2. SimpleEventCallback routes the full 64-bit ID to OnSimpleEventFinished.
  std::optional<blink::ServiceWorkerStatusCode> simple_callback_status;
  AddInflightRequestWithId(
      kLargeSimpleCallbackId, ServiceWorkerMetrics::EventType::PUSH,
      base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
        simple_callback_status = status;
      }),
      ServiceWorkerVersion::kRequestTimeout,
      ServiceWorkerVersion::KILL_ON_TIMEOUT);
  version_->CreateSimpleEventCallback(kLargeSimpleCallbackId)
      .Run(blink::mojom::ServiceWorkerEventStatus::COMPLETED);
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk, simple_callback_status);
  EXPECT_FALSE(
      version_->FinishRequest(kLargeSimpleCallbackId, /*was_handled=*/true));

  // 3. PushEventCallback routes the full 64-bit ID to OnPushEventFinished.
  std::optional<blink::ServiceWorkerStatusCode> push_callback_status;
  AddInflightRequestWithId(
      kLargePushCallbackId, ServiceWorkerMetrics::EventType::PUSH,
      base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
        push_callback_status = status;
      }),
      ServiceWorkerVersion::kRequestTimeout,
      ServiceWorkerVersion::KILL_ON_TIMEOUT);
  version_->CreatePushEventCallback(kLargePushCallbackId)
      .Run(blink::mojom::ServiceWorkerEventStatus::COMPLETED, std::nullopt);
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk, push_callback_status);
  EXPECT_FALSE(
      version_->FinishRequest(kLargePushCallbackId, /*was_handled=*/true));

  // 4. Timeout tracking preserves the 64-bit ID and expires the right request.
  std::optional<blink::ServiceWorkerStatusCode> timeout_status;
  AddInflightRequestWithId(
      kLargeTimeoutId, ServiceWorkerMetrics::EventType::SYNC,
      base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
        timeout_status = status;
      }),
      base::Seconds(10), ServiceWorkerVersion::CONTINUE_ON_TIMEOUT);
  tick_clock_.Advance(base::Seconds(11));
  RunTimeoutTimer();
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorTimeout, timeout_status);
  EXPECT_FALSE(version_->FinishRequest(kLargeTimeoutId, /*was_handled=*/true));

  // 5. External request UUID -> request ID map preserves 64-bit IDs.
  const base::Uuid uuid = base::Uuid::GenerateRandomV4();
  AddInflightRequestWithId(
      kLargeExternalId, ServiceWorkerMetrics::EventType::EXTERNAL_REQUEST,
      base::DoNothing(), ServiceWorkerVersion::kRequestTimeout,
      ServiceWorkerVersion::CONTINUE_ON_TIMEOUT, uuid);
  EXPECT_EQ(1u, version_->GetExternalRequestCountForTest());
  EXPECT_EQ(ServiceWorkerExternalRequestResult::kOk,
            version_->FinishExternalRequest(uuid));
  EXPECT_EQ(0u, version_->GetExternalRequestCountForTest());
  EXPECT_FALSE(version_->FinishRequest(kLargeExternalId, /*was_handled=*/true));
}

TEST_P(ServiceWorkerVersionTest,
       FinishRequestWithFetchCount_ReentrantOnNoWork) {
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration_->SetActiveVersion(version_);
  registration_->set_last_update_check(GetYesterday());

  std::optional<blink::ServiceWorkerStatusCode> initial_status;
  ServiceWorkerRequestId request_id = version_->StartRequestForFunctionalEvent(
      ServiceWorkerMetrics::EventType::FETCH_MAIN_FRAME,
      base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
        initial_status = status;
      }));

  // Simulate renderer idle so `FinishRequestWithFetchCount()` invokes
  // `ScheduleUpdate()` and then `OnNoWorkInBrowser()`.
  version_->worker_is_idle_on_renderer_ = true;

  std::optional<blink::ServiceWorkerStatusCode> reentrant_status;
  ServiceWorkerRequestId reentrant_finished_id;
  ServiceWorkerRequestId reentrant_kept_id;
  class ReentrantNoWorkObserver : public ServiceWorkerVersion::Observer {
   public:
    // Output pointers must be non-null and outlive this observer.
    ReentrantNoWorkObserver(
        std::optional<blink::ServiceWorkerStatusCode>* reentrant_status,
        ServiceWorkerRequestId* reentrant_finished_id,
        ServiceWorkerRequestId* reentrant_kept_id)
        : reentrant_status_(CHECK_DEREF(reentrant_status)),
          reentrant_finished_id_(CHECK_DEREF(reentrant_finished_id)),
          reentrant_kept_id_(CHECK_DEREF(reentrant_kept_id)) {}

    void OnNoWork(ServiceWorkerVersion* version) override {
      version->RemoveObserver(this);
      // The finished request must already be removed before callbacks run.
      EXPECT_TRUE(version->inflight_requests_.IsEmpty());
      // Mutate `inflight_requests_` re-entrantly (start + finish, plus keep one
      // request active).
      *reentrant_finished_id_ = version->StartRequest(
          ServiceWorkerMetrics::EventType::PUSH, base::DoNothing());
      EXPECT_TRUE(version->FinishRequest(*reentrant_finished_id_,
                                         /*was_handled=*/true));
      *reentrant_kept_id_ =
          version->StartRequest(ServiceWorkerMetrics::EventType::PUSH,
                                base::BindLambdaForTesting(
                                    [&](blink::ServiceWorkerStatusCode status) {
                                      *reentrant_status_ = status;
                                    }));
    }

   private:
    const raw_ref<std::optional<blink::ServiceWorkerStatusCode>>
        reentrant_status_;
    const raw_ref<ServiceWorkerRequestId> reentrant_finished_id_;
    const raw_ref<ServiceWorkerRequestId> reentrant_kept_id_;
  };
  ReentrantNoWorkObserver observer(&reentrant_status, &reentrant_finished_id,
                                   &reentrant_kept_id);
  version_->AddObserver(&observer);

  EXPECT_TRUE(version_->FinishRequestWithFetchCount(
      request_id, /*was_handled=*/true, /*fetch_count=*/2));
  EXPECT_TRUE(version_->update_timer_.IsRunning());
  EXPECT_FALSE(initial_status.has_value());
  EXPECT_FALSE(reentrant_finished_id.is_null());
  EXPECT_FALSE(reentrant_kept_id.is_null());
  EXPECT_EQ(1u, version_->inflight_requests_.size());

  // Finish the remaining request and verify clean stop.
  EXPECT_TRUE(version_->FinishRequest(reentrant_kept_id, /*was_handled=*/true));
  EXPECT_FALSE(reentrant_status.has_value());
  StopServiceWorker(version_.get());
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version_->running_status());
}

TEST_P(ServiceWorkerVersionTest,
       FinishRequestWithFetchCount_ReentrantStopWorker) {
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration_->SetActiveVersion(version_);
  registration_->set_last_update_check(GetYesterday());

  ServiceWorkerRequestId request_id = version_->StartRequestForFunctionalEvent(
      ServiceWorkerMetrics::EventType::FETCH_MAIN_FRAME, base::DoNothing());

  scoped_refptr<ServiceWorkerVersion> waiting_version =
      CreateNewServiceWorkerVersion(
          helper_->context()->registry(), registration_.get(),
          GURL("https://www.example.com/test/service_worker_v2.js"),
          blink::mojom::ScriptType::kClassic);
  waiting_version->set_fetch_handler_type(
      ServiceWorkerVersion::FetchHandlerType::kNotSkippable);
  waiting_version->SetStatus(ServiceWorkerVersion::INSTALLED);
  registration_->SetWaitingVersion(waiting_version);

  // `SkipWaiting()` marks the registration ready to activate on `NoWork`.
  static_cast<blink::mojom::ServiceWorkerHost*>(waiting_version.get())
      ->SkipWaiting(base::DoNothing());
  waiting_version.reset();

  version_->worker_is_idle_on_renderer_ = true;

  bool redundant_observed = false;
  version_->RegisterStatusChangeCallback(base::BindLambdaForTesting([&]() {
    if (version_->status() == ServiceWorkerVersion::REDUNDANT) {
      redundant_observed = true;
      EXPECT_TRUE(version_->inflight_requests_.IsEmpty());
    }
  }));

  // `FinishRequestWithFetchCount()` removes `request_id` first, calls
  // `ScheduleUpdate()`, and then invokes `OnNoWorkInBrowser()` ->
  // `ActivateWaitingVersion()`, which synchronously calls `StopWorker()` and
  // `SetStatus(REDUNDANT)` on `version_`.
  EXPECT_TRUE(version_->FinishRequestWithFetchCount(
      request_id, /*was_handled=*/true, /*fetch_count=*/1));
  EXPECT_TRUE(version_->update_timer_.IsRunning());
  EXPECT_TRUE(redundant_observed);
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopping, version_->running_status());

  base::RunLoop stop_run_loop;
  version_->StopWorker(stop_run_loop.QuitClosure());
  stop_run_loop.Run();
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version_->running_status());
}

TEST_P(ServiceWorkerVersionTest,
       OnTimeoutTimer_DeterministicOrderAndReentrantMutation) {
  base::test::ScopedFeatureList feature_list(
      features::kServiceWorkerInlineRequestTimeouts);

  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  SetupTestTickClock();

  std::vector<std::string> fired_order;
  std::optional<blink::ServiceWorkerStatusCode> skipped_status;
  std::optional<blink::ServiceWorkerStatusCode> reentrant_status;

  // Start requests out of expiration order to verify sorting by
  // (`expiration_time`, `id`).
  ServiceWorkerRequestId late_id = version_->StartRequestWithCustomTimeout(
      ServiceWorkerMetrics::EventType::SYNC,
      base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
        EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorTimeout, status);
        fired_order.push_back("late");
      }),
      base::Seconds(20), ServiceWorkerVersion::KILL_ON_TIMEOUT);

  ServiceWorkerRequestId early_skipped_id;

  ServiceWorkerRequestId early_1_id = version_->StartRequestWithCustomTimeout(
      ServiceWorkerMetrics::EventType::SYNC,
      base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
        EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorTimeout, status);
        fired_order.push_back("early_1");
        // Finish another already-expired request before its turn in the loop.
        EXPECT_TRUE(
            version_->FinishRequest(early_skipped_id, /*was_handled=*/true));
        // Start a new request and update expirations in place during timeout
        // handling.
        version_->StartRequestWithCustomTimeout(
            ServiceWorkerMetrics::EventType::PUSH,
            base::BindLambdaForTesting(
                [&](blink::ServiceWorkerStatusCode status2) {
                  reentrant_status = status2;
                }),
            base::Seconds(5), ServiceWorkerVersion::CONTINUE_ON_TIMEOUT);
        version_->SetAllRequestExpirations(tick_clock_.NowTicks() +
                                           base::Seconds(100));
      }),
      base::Seconds(10), ServiceWorkerVersion::CONTINUE_ON_TIMEOUT);

  ServiceWorkerRequestId early_2_id = version_->StartRequestWithCustomTimeout(
      ServiceWorkerMetrics::EventType::SYNC,
      base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
        EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorTimeout, status);
        fired_order.push_back("early_2");
      }),
      base::Seconds(10), ServiceWorkerVersion::CONTINUE_ON_TIMEOUT);

  early_skipped_id = version_->StartRequestWithCustomTimeout(
      ServiceWorkerMetrics::EventType::SYNC,
      base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
        skipped_status = status;
        fired_order.push_back("early_skipped");
      }),
      base::Seconds(10), ServiceWorkerVersion::CONTINUE_ON_TIMEOUT);

  // Also add an infinite external request whose max expiration must be
  // preserved by `SetAllRequestExpirations()`.
  const base::Uuid external_uuid = base::Uuid::GenerateRandomV4();
  EXPECT_EQ(ServiceWorkerExternalRequestResult::kOk,
            version_->StartExternalRequest(
                external_uuid,
                ServiceWorkerExternalRequestTimeoutType::kDoesNotTimeout));
  const ServiceWorkerRequestId external_id =
      version_->external_request_uuid_to_request_id_.at(external_uuid);
  EXPECT_TRUE(version_->inflight_requests_.Lookup(external_id)
                  ->expiration_time.is_max());

  EXPECT_LT(early_1_id, early_2_id);
  EXPECT_LT(early_2_id, early_skipped_id);
  EXPECT_NE(late_id, early_1_id);

  // Advance past all finite expirations (not max) and verify max expiration is
  // preserved across `SetAllRequestExpirations()`.
  version_->SetAllRequestExpirations(tick_clock_.NowTicks() +
                                     base::Seconds(20));
  EXPECT_TRUE(version_->inflight_requests_.Lookup(external_id)
                  ->expiration_time.is_max());

  // Re-establish the staggered expiration times directly to verify
  // (`expiration_time`, `id`) ordering on a single `OnTimeoutTimer()` pass.
  version_->inflight_requests_.Lookup(late_id)->expiration_time =
      tick_clock_.NowTicks() + base::Seconds(20);
  version_->inflight_requests_.Lookup(early_1_id)->expiration_time =
      tick_clock_.NowTicks() + base::Seconds(10);
  version_->inflight_requests_.Lookup(early_2_id)->expiration_time =
      tick_clock_.NowTicks() + base::Seconds(10);
  version_->inflight_requests_.Lookup(early_skipped_id)->expiration_time =
      tick_clock_.NowTicks() + base::Seconds(10);

  tick_clock_.Advance(base::Seconds(25));
  EXPECT_TRUE(version_->request_timeouts_.empty());
  version_->OnTimeoutTimer();
  EXPECT_TRUE(version_->request_timeouts_.empty());

  const std::vector<std::string> expected_order = {"early_1", "early_2",
                                                   "late"};
  EXPECT_EQ(expected_order, fired_order);
  EXPECT_FALSE(skipped_status.has_value());

  // `KILL_ON_TIMEOUT` from `late_id` should stop the worker and abort the
  // re-entrantly started request with `kErrorFailed` (not `kErrorTimeout`).
  base::RunLoop stop_run_loop;
  version_->StopWorker(stop_run_loop.QuitClosure());
  stop_run_loop.Run();
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorFailed,
            reentrant_status.value());
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version_->running_status());
}

TEST_P(ServiceWorkerVersionTest, OnTimeoutTimer_ReentrantStopWorker) {
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  SetupTestTickClock();

  int req1_calls = 0;
  int req2_calls = 0;
  int req3_calls = 0;
  std::optional<blink::ServiceWorkerStatusCode> req1_status;
  std::optional<blink::ServiceWorkerStatusCode> req2_status;
  std::optional<blink::ServiceWorkerStatusCode> req3_status;
  bool stop_called = false;
  base::RunLoop stop_run_loop;

  version_->StartRequestWithCustomTimeout(
      ServiceWorkerMetrics::EventType::SYNC,
      base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
        ++req1_calls;
        req1_status = status;
        version_->StopWorker(
            VerifyCalled(&stop_called, stop_run_loop.QuitClosure()));
      }),
      base::Seconds(5), ServiceWorkerVersion::CONTINUE_ON_TIMEOUT);

  version_->StartRequestWithCustomTimeout(
      ServiceWorkerMetrics::EventType::SYNC,
      base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
        ++req2_calls;
        req2_status = status;
      }),
      base::Seconds(10), ServiceWorkerVersion::KILL_ON_TIMEOUT);

  version_->StartRequestWithCustomTimeout(
      ServiceWorkerMetrics::EventType::SYNC,
      base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
        ++req3_calls;
        req3_status = status;
      }),
      base::Seconds(60), ServiceWorkerVersion::CONTINUE_ON_TIMEOUT);

  tick_clock_.Advance(base::Seconds(15));
  version_->OnTimeoutTimer();
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopping, version_->running_status());
  stop_run_loop.Run();

  EXPECT_TRUE(stop_called);
  EXPECT_EQ(1, req1_calls);
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorTimeout, req1_status.value());
  EXPECT_EQ(1, req2_calls);
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorTimeout, req2_status.value());
  EXPECT_EQ(1, req3_calls);
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorFailed, req3_status.value());
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version_->running_status());
}

TEST_P(ServiceWorkerVersionTest, OnTimeoutTimer_ReentrantSyncStopWorker) {
  base::test::ScopedFeatureList feature_list(
      features::kServiceWorkerInlineRequestTimeouts);

  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  SetupTestTickClock();

  int req1_calls = 0;
  int req2_calls = 0;
  std::optional<blink::ServiceWorkerStatusCode> req1_status;
  std::optional<blink::ServiceWorkerStatusCode> req2_status;

  version_->StartRequestWithCustomTimeout(
      ServiceWorkerMetrics::EventType::SYNC,
      base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
        ++req1_calls;
        req1_status = status;
        // `Detach()` simulates synchronous renderer exit / detach, calling
        // `OnDetached()` -> `OnStoppedInternal()` synchronously.
        version_->embedded_worker_->Detach();
        EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped,
                  version_->running_status());
      }),
      base::Seconds(5), ServiceWorkerVersion::CONTINUE_ON_TIMEOUT);

  version_->StartRequestWithCustomTimeout(
      ServiceWorkerMetrics::EventType::SYNC,
      base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
        ++req2_calls;
        req2_status = status;
      }),
      base::Seconds(10), ServiceWorkerVersion::KILL_ON_TIMEOUT);

  tick_clock_.Advance(base::Seconds(15));
  version_->OnTimeoutTimer();

  EXPECT_EQ(1, req1_calls);
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorTimeout, req1_status.value());
  // `req2` was already aborted with `kErrorFailed` by synchronous `Detach()` /
  // `OnStoppedInternal()` and must not be double-invoked with `kErrorTimeout`.
  EXPECT_EQ(1, req2_calls);
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorFailed, req2_status.value());
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version_->running_status());
}

TEST_P(ServiceWorkerVersionTest, LegacyRequestTimeoutsKillSwitch) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kServiceWorkerInlineRequestTimeouts);

  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StartServiceWorker(version_.get()));
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration_->SetActiveVersion(version_);
  registration_->set_last_update_check(GetYesterday());
  SetupTestTickClock();

  // Verify `FinishRequestWithFetchCount()` removes the request from both
  // `request_timeouts_` and `inflight_requests_` before `ScheduleUpdate()` and
  // `OnNoWorkInBrowser()`, even when the kill switch is disabled.
  ServiceWorkerRequestId functional_id =
      version_->StartRequestForFunctionalEvent(
          ServiceWorkerMetrics::EventType::FETCH_MAIN_FRAME, base::DoNothing());
  EXPECT_EQ(1u, version_->inflight_requests_.size());
  EXPECT_EQ(1u, version_->request_timeouts_.size());
  version_->worker_is_idle_on_renderer_ = true;

  class ReentrantLegacyNoWorkObserver : public ServiceWorkerVersion::Observer {
   public:
    // `observed` must be non-null and outlive this observer.
    explicit ReentrantLegacyNoWorkObserver(bool* observed)
        : observed_(CHECK_DEREF(observed)) {}

    void OnNoWork(ServiceWorkerVersion* version) override {
      version->RemoveObserver(this);
      *observed_ = true;
      EXPECT_TRUE(version->inflight_requests_.IsEmpty());
      EXPECT_TRUE(version->request_timeouts_.empty());
    }

   private:
    const raw_ref<bool> observed_;
  };
  bool on_no_work_observed = false;
  ReentrantLegacyNoWorkObserver observer(&on_no_work_observed);
  version_->AddObserver(&observer);

  EXPECT_TRUE(version_->FinishRequestWithFetchCount(
      functional_id, /*was_handled=*/true, /*fetch_count=*/1));
  EXPECT_TRUE(on_no_work_observed);
  EXPECT_TRUE(version_->update_timer_.IsRunning());
  EXPECT_TRUE(version_->inflight_requests_.IsEmpty());
  EXPECT_TRUE(version_->request_timeouts_.empty());

  // Verify legacy `request_timeouts_` expiration updates and `OnTimeoutTimer()`
  // handling with re-entrant `FinishRequest()` and `KILL_ON_TIMEOUT`.
  std::vector<std::string> fired_order;
  std::optional<blink::ServiceWorkerStatusCode> skipped_status;
  ServiceWorkerRequestId late_id = version_->StartRequestWithCustomTimeout(
      ServiceWorkerMetrics::EventType::SYNC,
      base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
        EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorTimeout, status);
        fired_order.push_back("late");
      }),
      base::Seconds(20), ServiceWorkerVersion::KILL_ON_TIMEOUT);

  ServiceWorkerRequestId skipped_id;
  ServiceWorkerRequestId early_id = version_->StartRequestWithCustomTimeout(
      ServiceWorkerMetrics::EventType::SYNC,
      base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
        EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorTimeout, status);
        fired_order.push_back("early");
        EXPECT_TRUE(version_->FinishRequest(skipped_id, /*was_handled=*/true));
      }),
      base::Seconds(10), ServiceWorkerVersion::CONTINUE_ON_TIMEOUT);

  skipped_id = version_->StartRequestWithCustomTimeout(
      ServiceWorkerMetrics::EventType::SYNC,
      base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
        skipped_status = status;
      }),
      base::Seconds(10), ServiceWorkerVersion::CONTINUE_ON_TIMEOUT);

  const base::Uuid external_uuid = base::Uuid::GenerateRandomV4();
  EXPECT_EQ(ServiceWorkerExternalRequestResult::kOk,
            version_->StartExternalRequest(
                external_uuid,
                ServiceWorkerExternalRequestTimeoutType::kDoesNotTimeout));
  const ServiceWorkerRequestId external_id =
      version_->external_request_uuid_to_request_id_.at(external_uuid);
  EXPECT_EQ(4u, version_->inflight_requests_.size());
  EXPECT_EQ(4u, version_->request_timeouts_.size());
  EXPECT_NE(late_id, early_id);

  // `SetAllRequestExpirations()` must preserve `is_max()` on `external_id` and
  // keep `request_timeouts_` in sync with `inflight_requests_`.
  version_->SetAllRequestExpirations(tick_clock_.NowTicks() +
                                     base::Seconds(15));
  EXPECT_TRUE(version_->inflight_requests_.Lookup(external_id)
                  ->expiration_time.is_max());
  EXPECT_EQ(4u, version_->request_timeouts_.size());

  tick_clock_.Advance(base::Seconds(20));
  version_->OnTimeoutTimer();

  // `late_id` had the lowest ID among the equal-expiration requests after
  // `SetAllRequestExpirations()`, followed by `early_id` which finishes
  // `skipped_id` before its turn.
  const std::vector<std::string> expected_order = {"late", "early"};
  EXPECT_EQ(expected_order, fired_order);
  EXPECT_FALSE(skipped_status.has_value());
  EXPECT_EQ(1u, version_->inflight_requests_.size());
  EXPECT_EQ(1u, version_->request_timeouts_.size());

  base::RunLoop stop_run_loop;
  version_->StopWorker(stop_run_loop.QuitClosure());
  stop_run_loop.Run();
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version_->running_status());
  EXPECT_TRUE(version_->inflight_requests_.IsEmpty());
  EXPECT_TRUE(version_->request_timeouts_.empty());
}

// Verifies that SetStatus() keeps the version alive across synchronous
// status-change callbacks when a callback drops the last external reference.
TEST_P(ServiceWorkerVersionTest,
       SetStatus_VersionDestroyedDuringStatusChangeCallback) {
  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);

  ServiceWorkerVersion* raw_version = version_.get();
  base::WeakPtr<ServiceWorkerVersion> weak_version = version_->GetWeakPtr();
  ASSERT_TRUE(raw_version->HasOneRef());

  bool callback_called = false;
  raw_version->RegisterStatusChangeCallback(base::BindLambdaForTesting([&]() {
    callback_called = true;
    version_.reset();
  }));

  raw_version->SetStatus(ServiceWorkerVersion::REDUNDANT);
  EXPECT_TRUE(callback_called);
  EXPECT_FALSE(weak_version);
}

// Verifies that SetStatus(ACTIVATED) skips HID/USB delegate observer updates
// when a synchronous status-change callback drops the live registration.
TEST_P(ServiceWorkerVersionTest,
       SetStatusActivated_RegistrationDestroyedDuringStatusChangeCallback) {
#if BUILDFLAG(IS_ANDROID)
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {blink::features::kWebHID,
       features::kWebHidOnDesktopAndroidServiceWorkers},
      {});
#endif  // BUILDFLAG(IS_ANDROID)
  version_->set_has_hid_event_handlers(true);
  version_->set_has_usb_event_handlers(true);
  version_->SetStatus(ServiceWorkerVersion::ACTIVATING);

  const int64_t registration_id = registration_->id();
  ASSERT_TRUE(registration_->HasOneRef());

  bool callback_called = false;
  version_->RegisterStatusChangeCallback(base::BindLambdaForTesting([&]() {
    callback_called = true;
    registration_.reset();
  }));

  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  EXPECT_TRUE(callback_called);
  EXPECT_EQ(ServiceWorkerVersion::ACTIVATED, version_->status());
  EXPECT_FALSE(helper_->context()->GetLiveRegistration(registration_id));
  ExpectNotInDeviceDelegateObservers(registration_id);
}

TEST_P(ServiceWorkerVersionTest,
       SetStatusActivated_VersionDoomedDuringStatusChangeCallback) {
#if BUILDFLAG(IS_ANDROID)
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {blink::features::kWebHID,
       features::kWebHidOnDesktopAndroidServiceWorkers},
      {});
#endif  // BUILDFLAG(IS_ANDROID)
  version_->set_has_hid_event_handlers(true);
  version_->set_has_usb_event_handlers(true);
  version_->SetStatus(ServiceWorkerVersion::ACTIVATING);

  const int64_t registration_id = registration_->id();
  bool callback_called = false;
  version_->RegisterStatusChangeCallback(base::BindLambdaForTesting([&]() {
    callback_called = true;
    version_->Doom();
  }));

  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  EXPECT_TRUE(callback_called);
  EXPECT_EQ(ServiceWorkerVersion::REDUNDANT, version_->status());
  ExpectNotInDeviceDelegateObservers(registration_id);
}

TEST_P(ServiceWorkerVersionTest,
       SetStatusActivated_RegistrationUninstallingDuringStatusChangeCallback) {
#if BUILDFLAG(IS_ANDROID)
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {blink::features::kWebHID,
       features::kWebHidOnDesktopAndroidServiceWorkers},
      {});
#endif  // BUILDFLAG(IS_ANDROID)
  version_->set_has_hid_event_handlers(true);
  version_->set_has_usb_event_handlers(true);
  version_->SetStatus(ServiceWorkerVersion::ACTIVATING);
  registration_->SetActiveVersion(version_);

  // Attach a controllee so DeleteAndClearWhenReady() marks the registration
  // uninstalling without immediately clearing `version_`.
  ScopedServiceWorkerClient service_worker_client =
      CreateServiceWorkerClient(helper_->context());
  service_worker_client->UpdateUrls(registration_->scope(),
                                    registration_->key().origin(),
                                    registration_->key());
  service_worker_client->SetControllerRegistration(registration_, false);
  ASSERT_TRUE(version_->HasControllee());

  const int64_t registration_id = registration_->id();
  bool callback_called = false;
  version_->RegisterStatusChangeCallback(base::BindLambdaForTesting([&]() {
    callback_called = true;
    registration_->DeleteAndClearWhenReady(
        ServiceWorkerRegistration::DeleteInitiator::kTest);
  }));

  version_->SetStatus(ServiceWorkerVersion::ACTIVATED);
  EXPECT_TRUE(callback_called);
  EXPECT_EQ(ServiceWorkerVersion::ACTIVATED, version_->status());
  EXPECT_TRUE(registration_->is_uninstalling());
  ExpectNotInDeviceDelegateObservers(registration_id);
}

}  // namespace service_worker_version_unittest
}  // namespace content
