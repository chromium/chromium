// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/push_messaging/push_messaging_manager.h"

#include <memory>
#include <string>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/scoped_observation.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/test_future.h"
#include "base/unguessable_token.h"
#include "content/browser/bad_message.h"
#include "content/browser/origin_agent_cluster_isolation_state.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/security/cpsp/child_process_security_policy_impl.h"
#include "content/browser/service_worker/service_worker_context_core.h"
#include "content/browser/service_worker/service_worker_context_core_observer.h"
#include "content/browser/service_worker/service_worker_context_wrapper.h"
#include "content/browser/service_worker/service_worker_registration.h"
#include "content/browser/service_worker/service_worker_registry.h"
#include "content/browser/service_worker/service_worker_test_utils.h"
#include "content/browser/service_worker/service_worker_version.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/child_process_host.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_utils.h"
#include "content/test/test_render_view_host.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "net/base/schemeful_site.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/mojom/push_messaging/push_messaging.mojom.h"
#include "third_party/blink/public/mojom/push_messaging/push_messaging_status.mojom.h"
#include "third_party/blink/public/mojom/service_worker/service_worker_database.mojom-forward.h"
#include "third_party/blink/public/mojom/service_worker/service_worker_registration.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace content {

namespace {

using SubscribeFuture =
    base::test::TestFuture<blink::mojom::PushRegistrationStatus,
                           blink::mojom::PushSubscriptionPtr>;
using GetSubscriptionFuture =
    base::test::TestFuture<blink::mojom::PushGetRegistrationStatus,
                           blink::mojom::PushSubscriptionPtr>;
using UnsubscribeFuture =
    base::test::TestFuture<blink::mojom::PushErrorType,
                           bool,
                           const std::optional<std::string>&>;

blink::mojom::PushSubscriptionOptionsPtr MakePushOptions() {
  auto options = blink::mojom::PushSubscriptionOptions::New();
  options->user_visible_only = true;
  options->application_server_key = {1, 2, 3, 4};
  return options;
}

// Holds a live ServiceWorkerRegistration and its active version, unsetting the
// version on destruction so ServiceWorkerRegistration teardown stays clean.
struct ScopedLiveRegistration {
  ScopedLiveRegistration() = default;
  ScopedLiveRegistration(ScopedLiveRegistration&&) = default;
  ScopedLiveRegistration& operator=(ScopedLiveRegistration&&) = default;
  ~ScopedLiveRegistration() {
    if (registration && version) {
      registration->UnsetVersion(version.get());
    }
  }

  int64_t id() const { return registration->id(); }

  scoped_refptr<ServiceWorkerRegistration> registration;
  scoped_refptr<ServiceWorkerVersion> version;
};

}  // namespace

class MockPushMessagingService : public PushMessagingService {
 public:
  void SubscribeFromDocument(const GURL& requesting_origin,
                             int64_t service_worker_registration_id,
                             int render_process_id,
                             int render_frame_id,
                             blink::mojom::PushSubscriptionOptionsPtr options,
                             bool user_gesture,
                             RegisterCallback callback) override {
    std::move(callback).Run(
        "sub_id", GURL("https://victim.com/endpoint"), std::nullopt, {}, {},
        blink::mojom::PushRegistrationStatus::SUCCESS_FROM_PUSH_SERVICE);
  }

  void SubscribeFromWorker(const GURL& requesting_origin,
                           int64_t service_worker_registration_id,
                           int render_process_id,
                           blink::mojom::PushSubscriptionOptionsPtr options,
                           RegisterCallback callback) override {
    std::move(callback).Run(
        "sub_id", GURL("https://victim.com/endpoint"), std::nullopt, {}, {},
        blink::mojom::PushRegistrationStatus::SUCCESS_FROM_PUSH_SERVICE);
  }

  void GetSubscriptionInfo(const GURL& origin,
                           int64_t service_worker_registration_id,
                           const std::string& sender_id,
                           const std::string& subscription_id,
                           SubscriptionInfoCallback callback) override {
    std::move(callback).Run(/*is_valid=*/true, /*user_visible_only=*/true,
                            GURL("https://victim.com/endpoint"), std::nullopt,
                            {}, {});
  }

  void Unsubscribe(blink::mojom::PushUnregistrationReason reason,
                   const GURL& requesting_origin,
                   int64_t service_worker_registration_id,
                   UnregisterCallback callback) override {
    std::move(callback).Run(
        blink::mojom::PushUnregistrationStatus::SUCCESS_UNREGISTERED);
  }

  bool SupportNonVisibleMessages() override { return true; }

  void DidDeleteServiceWorkerRegistration(
      const GURL& origin,
      int64_t service_worker_registration_id) override {}

  void DidDeleteServiceWorkerDatabase() override {
    did_delete_service_worker_database_ = true;
  }

  bool did_delete_service_worker_database() const {
    return did_delete_service_worker_database_;
  }

 private:
  bool did_delete_service_worker_database_ = false;
};

class CustomTestBrowserContext : public TestBrowserContext {
 public:
  PushMessagingService* GetPushMessagingService() override {
    return &push_service_;
  }

  MockPushMessagingService& push_service() { return push_service_; }

 private:
  MockPushMessagingService push_service_;
};

class PushMessagingManagerTest : public RenderViewHostImplTestHarness {
 protected:
  PushMessagingManagerTest() = default;
  ~PushMessagingManagerTest() override = default;

  std::unique_ptr<BrowserContext> CreateBrowserContext() override {
    return std::make_unique<CustomTestBrowserContext>();
  }

  CustomTestBrowserContext* custom_browser_context() {
    return static_cast<CustomTestBrowserContext*>(browser_context());
  }

  scoped_refptr<ServiceWorkerContextWrapper> GetServiceWorkerContext(
      RenderFrameHost* rfh = nullptr) {
    StoragePartition* partition =
        rfh ? rfh->GetStoragePartition()
            : browser_context()->GetDefaultStoragePartition();
    return base::WrapRefCounted(static_cast<ServiceWorkerContextWrapper*>(
        partition->GetServiceWorkerContext()));
  }

  void LockProcessToUrl(
      MockRenderProcessHost& process,
      const GURL& url,
      BrowsingInstanceId browsing_instance_id = BrowsingInstanceId(1)) {
    auto* policy = ChildProcessSecurityPolicyImpl::GetInstance();
    policy->LockProcessForTesting(
        IsolationContext(
            browsing_instance_id, browser_context(),
            /*is_guest=*/false, /*is_fenced=*/false,
            OriginAgentClusterIsolationState::CreateForDefaultIsolation(
                browser_context())),
        process.GetID(), url);
    const url::Origin origin = url::Origin::Create(url);
    policy->AddCommittedOrigin(process.GetDeprecatedID(), origin);
    EXPECT_TRUE(
        policy->CanAccessDataForOrigin(process.GetDeprecatedID(), origin));
  }

  RenderFrameHostImpl* NavigateCrossSiteSubframe(const GURL& top_level_url,
                                                 const GURL& subframe_url) {
    NavigateAndCommit(top_level_url);
    RenderFrameHost* subframe =
        RenderFrameHostTester::For(main_rfh())->AppendChild("subframe");
    subframe = NavigationSimulator::NavigateAndCommitFromDocument(subframe_url,
                                                                  subframe);
    return static_cast<RenderFrameHostImpl*>(subframe);
  }

  scoped_refptr<ServiceWorkerRegistration> CreateLiveRegistration(
      ServiceWorkerContextWrapper* sw_context,
      int64_t registration_id,
      const GURL& scope,
      const blink::StorageKey& storage_key) {
    auto sw_options = blink::mojom::ServiceWorkerRegistrationOptions::New();
    sw_options->scope = scope;
    return ServiceWorkerRegistration::Create(
        *sw_options, storage_key, registration_id,
        sw_context->context()->AsWeakPtr(),
        blink::mojom::AncestorFrameType::kNormalFrame);
  }

  ScopedLiveRegistration CreateAndStoreActiveRegistration(
      ServiceWorkerContextWrapper* sw_context,
      const GURL& scope,
      const blink::StorageKey& storage_key,
      int64_t resource_id = 1) {
    ScopedLiveRegistration result;
    result.registration = CreateServiceWorkerRegistrationAndVersion(
        sw_context->context(), scope, scope.Resolve("sw.js"), storage_key,
        resource_id);
    result.version = result.registration->waiting_version();
    result.version->SetStatus(ServiceWorkerVersion::Status::ACTIVATED);
    result.registration->SetActiveVersion(result.version);
    base::test::TestFuture<blink::ServiceWorkerStatusCode> store_future;
    sw_context->context()->registry().StoreRegistration(
        result.registration.get(), result.version.get(),
        store_future.GetCallback());
    EXPECT_EQ(store_future.Get(), blink::ServiceWorkerStatusCode::kOk);
    return result;
  }

  void ExpectDidGetSubscriptionBadMessage(
      PushMessagingManager& push_manager,
      int64_t registration_id,
      const blink::StorageKey& requesting_storage_key,
      bad_message::BadMessageReason expected_reason) {
    base::HistogramTester histogram_tester;
    push_manager.DidGetSubscription(
        base::BindOnce([](blink::mojom::PushGetRegistrationStatus,
                          blink::mojom::PushSubscriptionPtr) {
          FAIL()
              << "Callback should not be called when bad message is detected.";
        }),
        registration_id, requesting_storage_key, /*receiver_id=*/0,
        {"sub_id_abc", "1234567890"}, blink::ServiceWorkerStatusCode::kOk);
    histogram_tester.ExpectUniqueSample(
        "Stability.BadMessageTerminated.Content", expected_reason, 1);
  }
};

// Verifies that GetSubscription short-circuits dormant registrations without
// leaking data, and that DidGetSubscription's defense-in-depth origin check
// still blocks unauthorized access.
TEST_F(PushMessagingManagerTest, TimeOfCheckToTimeOfUse_OriginSecurityCheck) {
  MockRenderProcessHost mock_render_process_host(browser_context());
  const GURL kGoodUrl("https://good.com/");
  const GURL kEvilUrl("https://evil.com/");
  LockProcessToUrl(mock_render_process_host, kGoodUrl);

  const int64_t kServiceWorkerRegistrationId = 123L;
  const blink::StorageKey kGoodKey =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(kGoodUrl));
  const blink::StorageKey kEvilKey =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(kEvilUrl));
  scoped_refptr<ServiceWorkerContextWrapper> sw_context =
      GetServiceWorkerContext();

  auto push_manager = std::make_unique<PushMessagingManager>(
      mock_render_process_host, ChildProcessHost::kInvalidUniqueID, sw_context);
  mojo::Remote<blink::mojom::PushMessaging> push_remote;
  push_manager->AddPushMessagingReceiver(
      push_remote.BindNewPipeAndPassReceiver(), kGoodKey);

  // When the registration is dormant, GetSubscription returns
  // REGISTRATION_NOT_FOUND without querying storage.
  GetSubscriptionFuture dormant_future;
  push_remote->GetSubscription(kServiceWorkerRegistrationId,
                               dormant_future.GetCallback());
  EXPECT_EQ(dormant_future.Get<0>(),
            blink::mojom::PushGetRegistrationStatus::REGISTRATION_NOT_FOUND);
  EXPECT_FALSE(dormant_future.Get<1>());

  // Even if DidGetSubscription runs after a registration turns live, the
  // defense-in-depth check rejects it with PMM_GET_SUBSCRIPTION_INVALID_ORIGIN.
  scoped_refptr<ServiceWorkerRegistration> registration =
      CreateLiveRegistration(sw_context.get(), kServiceWorkerRegistrationId,
                             kEvilUrl, kEvilKey);
  ExpectDidGetSubscriptionBadMessage(
      *push_manager, kServiceWorkerRegistrationId, kEvilKey,
      bad_message::PMM_GET_SUBSCRIPTION_INVALID_ORIGIN);
}

TEST_F(PushMessagingManagerTest,
       TimeOfCheckToTimeOfUse_CrossPartitionStorageKey) {
  MockRenderProcessHost mock_render_process_host(browser_context());
  const GURL kVictimUrl("https://victim.com/");
  const url::Origin kVictimOrigin = url::Origin::Create(kVictimUrl);

  // Lock the process to https://victim.com/ so CanAccessDataForOrigin passes.
  LockProcessToUrl(mock_render_process_host, kVictimUrl);

  const int64_t kServiceWorkerRegistrationId = 124L;
  scoped_refptr<ServiceWorkerContextWrapper> sw_context =
      GetServiceWorkerContext();
  const blink::StorageKey kFirstPartyKey =
      blink::StorageKey::CreateFirstParty(kVictimOrigin);
  const blink::StorageKey kCrossPartitionKey = blink::StorageKey::Create(
      kVictimOrigin, net::SchemefulSite(GURL("https://attacker.com/")),
      blink::mojom::AncestorChainBit::kCrossSite);

  auto push_manager = std::make_unique<PushMessagingManager>(
      mock_render_process_host, ChildProcessHost::kInvalidUniqueID, sw_context);
  scoped_refptr<ServiceWorkerRegistration> registration =
      CreateLiveRegistration(sw_context.get(), kServiceWorkerRegistrationId,
                             kVictimUrl, kFirstPartyKey);
  ExpectDidGetSubscriptionBadMessage(
      *push_manager, kServiceWorkerRegistrationId, kCrossPartitionKey,
      bad_message::PMM_GET_SUBSCRIPTION_INVALID_STORAGE_KEY);
}

TEST_F(PushMessagingManagerTest,
       InvalidRegistrationIdRejectedWithoutStorageWipe) {
  struct StorageWipeObserver : public ServiceWorkerContextCoreObserver {
    void OnDeleteAndStartOver() override { ++delete_and_start_over_count; }
    void OnStorageWiped() override { ++storage_wiped_count; }
    int delete_and_start_over_count = 0;
    int storage_wiped_count = 0;
  } observer;

  scoped_refptr<ServiceWorkerContextWrapper> sw_context =
      GetServiceWorkerContext();

  base::ScopedObservation<ServiceWorkerContextWrapper,
                          ServiceWorkerContextCoreObserver>
      observation(&observer);
  observation.Observe(sw_context.get());

  // Persist a Service Worker registration and user data for another origin.
  const GURL kOtherScope("https://other.example.com/scope/");
  const GURL kOtherScript("https://other.example.com/sw.js");
  const blink::StorageKey kOtherKey =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(kOtherScope));
  scoped_refptr<ServiceWorkerRegistration> stored_reg =
      CreateServiceWorkerRegistrationAndVersion(
          sw_context->context(), kOtherScope, kOtherScript, kOtherKey,
          /*resource_id=*/1);
  const int64_t kStoredRegistrationId = stored_reg->id();
  {
    base::test::TestFuture<blink::ServiceWorkerStatusCode> store_reg_future;
    sw_context->context()->registry().StoreRegistration(
        stored_reg.get(), stored_reg->waiting_version(),
        store_reg_future.GetCallback());
    ASSERT_EQ(store_reg_future.Get(), blink::ServiceWorkerStatusCode::kOk);
  }
  {
    base::test::TestFuture<blink::ServiceWorkerStatusCode> store_data_future;
    sw_context->StoreRegistrationUserData(kStoredRegistrationId, kOtherKey,
                                          {{"sample_key", "sample_value"}},
                                          store_data_future.GetCallback());
    ASSERT_EQ(store_data_future.Get(), blink::ServiceWorkerStatusCode::kOk);
  }

  MockRenderProcessHost mock_render_process_host(browser_context());
  const GURL kCallerUrl("https://caller.example.com/");
  const blink::StorageKey kCallerKey =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(kCallerUrl));
  LockProcessToUrl(mock_render_process_host, kCallerUrl, BrowsingInstanceId(2));

  auto push_manager = std::make_unique<PushMessagingManager>(
      mock_render_process_host, ChildProcessHost::kInvalidUniqueID, sw_context);

  // GetSubscription with kInvalidServiceWorkerRegistrationId must report a bad
  // Mojo message, disconnect the pipe, and leave stored registrations intact.
  {
    mojo::test::BadMessageObserver bad_message_observer;
    mojo::Remote<blink::mojom::PushMessaging> push_remote;
    push_manager->AddPushMessagingReceiver(
        push_remote.BindNewPipeAndPassReceiver(), kCallerKey);
    push_remote->GetSubscription(
        blink::mojom::kInvalidServiceWorkerRegistrationId, base::DoNothing());
    EXPECT_EQ("Invalid service worker registration ID",
              bad_message_observer.WaitForBadMessage());
    push_remote.FlushForTesting();
    EXPECT_FALSE(push_remote.is_connected());
  }

  // Subscribe and Unsubscribe with kInvalidServiceWorkerRegistrationId must
  // also report bad Mojo messages and disconnect the offending pipes.
  {
    mojo::test::BadMessageObserver bad_message_observer;
    mojo::Remote<blink::mojom::PushMessaging> push_remote;
    push_manager->AddPushMessagingReceiver(
        push_remote.BindNewPipeAndPassReceiver(), kCallerKey);
    auto options = blink::mojom::PushSubscriptionOptions::New();
    options->user_visible_only = true;
    push_remote->Subscribe(blink::mojom::kInvalidServiceWorkerRegistrationId,
                           std::move(options), /*user_gesture=*/true,
                           base::DoNothing());
    EXPECT_EQ("Invalid service worker registration ID",
              bad_message_observer.WaitForBadMessage());
    push_remote.FlushForTesting();
    EXPECT_FALSE(push_remote.is_connected());
  }
  {
    mojo::test::BadMessageObserver bad_message_observer;
    mojo::Remote<blink::mojom::PushMessaging> push_remote;
    push_manager->AddPushMessagingReceiver(
        push_remote.BindNewPipeAndPassReceiver(), kCallerKey);
    push_remote->Unsubscribe(blink::mojom::kInvalidServiceWorkerRegistrationId,
                             base::DoNothing());
    EXPECT_EQ("Invalid service worker registration ID",
              bad_message_observer.WaitForBadMessage());
    push_remote.FlushForTesting();
    EXPECT_FALSE(push_remote.is_connected());
  }

  // Positive controls: unknown positive registration IDs and synthetic response
  // registration IDs (<= -10) return REGISTRATION_NOT_FOUND without reporting a
  // bad message or wiping storage.
  for (int64_t non_sentinel_id :
       {int64_t{31337},
        blink::mojom::kSyntheticResponseServiceWorkerRegistrationId}) {
    mojo::Remote<blink::mojom::PushMessaging> push_remote;
    push_manager->AddPushMessagingReceiver(
        push_remote.BindNewPipeAndPassReceiver(), kCallerKey);
    base::test::TestFuture<blink::mojom::PushGetRegistrationStatus,
                           blink::mojom::PushSubscriptionPtr>
        get_sub_future;
    push_remote->GetSubscription(non_sentinel_id, get_sub_future.GetCallback());
    EXPECT_EQ(get_sub_future.Get<0>(),
              blink::mojom::PushGetRegistrationStatus::REGISTRATION_NOT_FOUND);
    EXPECT_FALSE(get_sub_future.Get<1>());
    EXPECT_TRUE(push_remote.is_connected());
  }

  content::RunAllTasksUntilIdle();
  EXPECT_EQ(0, observer.delete_and_start_over_count);
  EXPECT_EQ(0, observer.storage_wiped_count);
  EXPECT_FALSE(custom_browser_context()
                   ->push_service()
                   .did_delete_service_worker_database());

  // Verify the other origin's stored registration and user data remain intact.
  {
    base::test::TestFuture<blink::ServiceWorkerStatusCode,
                           scoped_refptr<ServiceWorkerRegistration>>
        find_future;
    sw_context->context()->registry().FindRegistrationForId(
        kStoredRegistrationId, kOtherKey, find_future.GetCallback());
    EXPECT_EQ(find_future.Get<0>(), blink::ServiceWorkerStatusCode::kOk);
    EXPECT_TRUE(find_future.Get<1>());
  }
  {
    base::test::TestFuture<const std::vector<std::string>&,
                           blink::ServiceWorkerStatusCode>
        get_data_future;
    sw_context->GetRegistrationUserData(kStoredRegistrationId, {"sample_key"},
                                        get_data_future.GetCallback());
    ASSERT_EQ(get_data_future.Get<1>(), blink::ServiceWorkerStatusCode::kOk);
    ASSERT_EQ(1u, get_data_future.Get<0>().size());
    EXPECT_EQ("sample_value", get_data_future.Get<0>()[0]);
  }
}

TEST_F(PushMessagingManagerTest,
       DormantCrossPartitionRegistrationReturnsNotFound) {
  const GURL kAttackerUrl("https://attacker.com/");
  const GURL kVictimUrl("https://victim.com/");
  RenderFrameHostImpl* subframe =
      NavigateCrossSiteSubframe(kAttackerUrl, kVictimUrl);

  const blink::StorageKey kFirstPartyKey =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(kVictimUrl));
  scoped_refptr<ServiceWorkerContextWrapper> sw_context =
      GetServiceWorkerContext(subframe);

  // Store a first-party registration and push subscription user data, then let
  // the registration become dormant (no longer live in memory).
  int64_t dormant_reg_id = blink::mojom::kInvalidServiceWorkerRegistrationId;
  {
    ScopedLiveRegistration stored_reg = CreateAndStoreActiveRegistration(
        sw_context.get(), kVictimUrl, kFirstPartyKey);
    dormant_reg_id = stored_reg.id();
    base::test::TestFuture<blink::ServiceWorkerStatusCode> store_data_future;
    sw_context->StoreRegistrationUserData(
        dormant_reg_id, kFirstPartyKey,
        {{kPushRegistrationIdServiceWorkerKey, "sub_id"},
         {kPushSenderIdServiceWorkerKey, "1234"}},
        store_data_future.GetCallback());
    ASSERT_EQ(store_data_future.Get(), blink::ServiceWorkerStatusCode::kOk);
  }
  ASSERT_FALSE(sw_context->GetLiveRegistration(dormant_reg_id));

  // Querying GetSubscription from a cross-partition subframe must return
  // REGISTRATION_NOT_FOUND rather than querying storage and returning
  // NO_LIVE_SERVICE_WORKER (which would act as a cross-partition oracle).
  mojo::Remote<blink::mojom::PushMessaging> push_messaging;
  subframe->GetPushMessaging(push_messaging.BindNewPipeAndPassReceiver());
  GetSubscriptionFuture future;
  push_messaging->GetSubscription(dormant_reg_id, future.GetCallback());
  EXPECT_EQ(future.Get<0>(),
            blink::mojom::PushGetRegistrationStatus::REGISTRATION_NOT_FOUND);
  EXPECT_FALSE(future.Get<1>());
}

TEST_F(PushMessagingManagerTest, FrameCrossPartitionCallsRejected) {
  const GURL kAttackerUrl("https://attacker.com/");
  const GURL kVictimUrl("https://victim.com/");
  RenderFrameHostImpl* subframe =
      NavigateCrossSiteSubframe(kAttackerUrl, kVictimUrl);

  const blink::StorageKey kFirstPartyKey =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(kVictimUrl));
  ASSERT_EQ(subframe->GetStorageKey().origin(), kFirstPartyKey.origin());
  ASSERT_NE(subframe->GetStorageKey(), kFirstPartyKey);

  scoped_refptr<ServiceWorkerContextWrapper> sw_context =
      GetServiceWorkerContext(subframe);
  ScopedLiveRegistration registration = CreateAndStoreActiveRegistration(
      sw_context.get(), kVictimUrl, kFirstPartyKey);
  const int64_t reg_id = registration.id();

  auto expect_rejected = [&](bad_message::BadMessageReason expected_reason,
                             auto invoke) {
    mojo::Remote<blink::mojom::PushMessaging> push_messaging;
    subframe->GetPushMessaging(push_messaging.BindNewPipeAndPassReceiver());
    base::HistogramTester histogram_tester;
    invoke(push_messaging.get());
    push_messaging.FlushForTesting();
    EXPECT_FALSE(push_messaging.is_connected());
    histogram_tester.ExpectUniqueSample(
        "Stability.BadMessageTerminated.Content", expected_reason, 1);
  };

  expect_rejected(bad_message::PMM_SUBSCRIBE_INVALID_STORAGE_KEY,
                  [&](blink::mojom::PushMessagingProxy* remote) {
                    remote->Subscribe(
                        reg_id, MakePushOptions(), /*user_gesture=*/true,
                        base::BindOnce([](blink::mojom::PushRegistrationStatus,
                                          blink::mojom::PushSubscriptionPtr) {
                          FAIL() << "Callback should not run on bad message.";
                        }));
                  });
  expect_rejected(bad_message::PMM_UNSUBSCRIBE_INVALID_STORAGE_KEY,
                  [&](blink::mojom::PushMessagingProxy* remote) {
                    remote->Unsubscribe(
                        reg_id,
                        base::BindOnce([](blink::mojom::PushErrorType, bool,
                                          const std::optional<std::string>&) {
                          FAIL() << "Callback should not run on bad message.";
                        }));
                  });
  expect_rejected(
      bad_message::PMM_GET_SUBSCRIPTION_INVALID_STORAGE_KEY,
      [&](blink::mojom::PushMessagingProxy* remote) {
        remote->GetSubscription(
            reg_id, base::BindOnce([](blink::mojom::PushGetRegistrationStatus,
                                      blink::mojom::PushSubscriptionPtr) {
              FAIL() << "Callback should not run on bad message.";
            }));
      });
}

TEST_F(PushMessagingManagerTest,
       WorkerReceiverRejectsMismatchedStorageKeysAndAllowsMatchingKey) {
  MockRenderProcessHost mock_render_process_host(browser_context());
  const GURL kVictimUrl("https://victim.com/");
  const url::Origin kVictimOrigin = url::Origin::Create(kVictimUrl);
  LockProcessToUrl(mock_render_process_host, kVictimUrl);

  scoped_refptr<ServiceWorkerContextWrapper> sw_context =
      GetServiceWorkerContext();
  const blink::StorageKey kFirstPartyKey =
      blink::StorageKey::CreateFirstParty(kVictimOrigin);
  const blink::StorageKey kCrossSiteKey = blink::StorageKey::Create(
      kVictimOrigin, net::SchemefulSite(GURL("https://attacker.com/")),
      blink::mojom::AncestorChainBit::kCrossSite);
  const blink::StorageKey kNoncedKey = blink::StorageKey::CreateWithNonce(
      kVictimOrigin, base::UnguessableToken::Create());
  const blink::StorageKey kAbACrossSiteKey = blink::StorageKey::Create(
      kVictimOrigin, net::SchemefulSite(kVictimOrigin),
      blink::mojom::AncestorChainBit::kCrossSite);

  const int64_t kServiceWorkerRegistrationId = 125L;
  scoped_refptr<ServiceWorkerRegistration> registration =
      CreateLiveRegistration(sw_context.get(), kServiceWorkerRegistrationId,
                             kVictimUrl, kFirstPartyKey);

  // Process-wide worker PushMessagingManager multiplexing receivers with
  // different StorageKeys in the same renderer process.
  auto push_manager = std::make_unique<PushMessagingManager>(
      mock_render_process_host, ChildProcessHost::kInvalidUniqueID, sw_context);

  mojo::Remote<blink::mojom::PushMessaging> matching_remote;
  push_manager->AddPushMessagingReceiver(
      matching_remote.BindNewPipeAndPassReceiver(), kFirstPartyKey);

  // Each mismatched StorageKey variant (cross-site top-level site, nonced, and
  // A-B-A AncestorChainBit mismatch) is rejected with a bad message while the
  // matching first-party receiver remains unaffected.
  for (const blink::StorageKey& mismatched_key :
       {kCrossSiteKey, kNoncedKey, kAbACrossSiteKey}) {
    mojo::Remote<blink::mojom::PushMessaging> mismatched_remote;
    push_manager->AddPushMessagingReceiver(
        mismatched_remote.BindNewPipeAndPassReceiver(), mismatched_key);

    base::HistogramTester histogram_tester;
    mismatched_remote->Unsubscribe(
        kServiceWorkerRegistrationId,
        base::BindOnce([](blink::mojom::PushErrorType, bool,
                          const std::optional<std::string>&) {
          FAIL() << "Callback should not be called on StorageKey mismatch.";
        }));
    mismatched_remote.FlushForTesting();

    EXPECT_FALSE(mismatched_remote.is_connected());
    histogram_tester.ExpectUniqueSample(
        "Stability.BadMessageTerminated.Content",
        bad_message::PMM_UNSUBSCRIBE_INVALID_STORAGE_KEY, 1);
  }

  // The matching first-party receiver still succeeds.
  base::HistogramTester matching_histogram_tester;
  UnsubscribeFuture unsub_future;
  matching_remote->Unsubscribe(kServiceWorkerRegistrationId,
                               unsub_future.GetCallback());
  EXPECT_EQ(unsub_future.Get<0>(), blink::mojom::PushErrorType::NONE);
  EXPECT_TRUE(unsub_future.Get<1>());
  EXPECT_TRUE(matching_remote.is_connected());
  matching_histogram_tester.ExpectTotalCount(
      "Stability.BadMessageTerminated.Content", 0);
}

TEST_F(PushMessagingManagerTest,
       MatchingStorageKeyAllowedForFirstPartyAndThirdPartyFrames) {
  const GURL kAttackerUrl("https://attacker.com/");
  const GURL kVictimUrl("https://victim.com/");
  RenderFrameHostImpl* subframe =
      NavigateCrossSiteSubframe(kAttackerUrl, kVictimUrl);
  RenderFrameHostImpl* main_frame =
      static_cast<RenderFrameHostImpl*>(main_rfh());

  // Verify both a first-party frame and a third-party iframe can Subscribe,
  // GetSubscription, and Unsubscribe against a registration matching their own
  // StorageKey.
  struct FrameCase {
    raw_ptr<RenderFrameHostImpl> rfh;
    GURL scope;
    int64_t resource_id;
  };
  const FrameCase cases[] = {
      {main_frame, kAttackerUrl, /*resource_id=*/10},
      {subframe, kVictimUrl, /*resource_id=*/11},
  };

  for (const FrameCase& test_case : cases) {
    scoped_refptr<ServiceWorkerContextWrapper> sw_context =
        GetServiceWorkerContext(test_case.rfh);
    ScopedLiveRegistration registration = CreateAndStoreActiveRegistration(
        sw_context.get(), test_case.scope, test_case.rfh->GetStorageKey(),
        test_case.resource_id);
    const int64_t reg_id = registration.id();

    mojo::Remote<blink::mojom::PushMessaging> push_messaging;
    test_case.rfh->GetPushMessaging(
        push_messaging.BindNewPipeAndPassReceiver());

    base::HistogramTester histogram_tester;

    SubscribeFuture subscribe_future;
    push_messaging->Subscribe(reg_id, MakePushOptions(), /*user_gesture=*/true,
                              subscribe_future.GetCallback());
    EXPECT_EQ(subscribe_future.Get<0>(),
              blink::mojom::PushRegistrationStatus::SUCCESS_FROM_PUSH_SERVICE);
    EXPECT_TRUE(subscribe_future.Get<1>());

    GetSubscriptionFuture get_sub_future;
    push_messaging->GetSubscription(reg_id, get_sub_future.GetCallback());
    EXPECT_EQ(get_sub_future.Get<0>(),
              blink::mojom::PushGetRegistrationStatus::SUCCESS);
    EXPECT_TRUE(get_sub_future.Get<1>());

    UnsubscribeFuture unsub_future;
    push_messaging->Unsubscribe(reg_id, unsub_future.GetCallback());
    EXPECT_EQ(unsub_future.Get<0>(), blink::mojom::PushErrorType::NONE);
    EXPECT_TRUE(unsub_future.Get<1>());

    EXPECT_TRUE(push_messaging.is_connected());
    histogram_tester.ExpectTotalCount("Stability.BadMessageTerminated.Content",
                                      0);
  }
}

TEST_F(PushMessagingManagerTest,
       DocumentNavigationDisconnectsOldPushMessagingReceiver) {
  NavigateAndCommit(GURL("https://victim.com/page1"));
  RenderFrameHost* child =
      RenderFrameHostTester::For(main_rfh())->AppendChild("subframe");
  auto* child_impl = static_cast<RenderFrameHostImpl*>(child);

  // Bind PushMessaging on the initial empty document.
  mojo::Remote<blink::mojom::PushMessaging> push_messaging;
  child_impl->GetPushMessaging(push_messaging.BindNewPipeAndPassReceiver());
  push_messaging.FlushForTesting();
  EXPECT_TRUE(push_messaging.is_connected());

  // Committing a new document (even when reusing the same RenderFrameHostImpl)
  // destroys the previous document's PushMessagingManager and disconnects the
  // old receiver.
  RenderFrameHost* committed_rfh =
      NavigationSimulator::NavigateAndCommitFromDocument(
          GURL("https://victim.com/page2"), child);
  ASSERT_EQ(committed_rfh, child);
  push_messaging.FlushForTesting();
  EXPECT_FALSE(push_messaging.is_connected());
}

}  // namespace content
