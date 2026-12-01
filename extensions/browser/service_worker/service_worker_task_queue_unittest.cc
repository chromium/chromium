// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "extensions/browser/service_worker/service_worker_task_queue.h"

#include <cstddef>
#include <initializer_list>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "base/unguessable_token.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/version_info/channel.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/service_worker_context.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/extensions_test.h"
#include "extensions/browser/lazy_context_id.h"
#include "extensions/browser/lazy_context_task_queue.h"
#include "extensions/browser/process_manager.h"
#include "extensions/browser/service_worker/sequenced_context_id.h"
#include "extensions/browser/service_worker/service_worker_state.h"
#include "extensions/browser/test_extensions_browser_client.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_builder.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/extension_id.h"
#include "extensions/common/features/feature_channel.h"
#include "extensions/common/mojom/manifest.mojom-shared.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/service_worker/service_worker_status_code.h"

namespace extensions {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::UnorderedElementsAre;

class DeferralTestExtensionsBrowserClient : public TestExtensionsBrowserClient {
 public:
  // TestExtensionsBrowserClient:
  bool IsShuttingDown() override { return is_shutting_down_; }
  bool IsDeferringServiceWorkerStartup() const override {
    return is_deferring_;
  }
  base::CallbackListSubscription RegisterOnServiceWorkerStartupDeferralComplete(
      base::OnceClosure callback) override {
    CHECK(is_deferring_);
    ++registration_count_;
    return callbacks_.Add(std::move(callback));
  }

  void CompleteDeferral() {
    is_deferring_ = false;
    callbacks_.Notify();
  }

  void set_is_shutting_down(bool is_shutting_down) {
    is_shutting_down_ = is_shutting_down;
  }
  size_t registration_count() const { return registration_count_; }

 private:
  bool is_deferring_ = true;
  bool is_shutting_down_ = false;
  size_t registration_count_ = 0;
  base::OnceClosureList callbacks_;
};

class WorkerStartObserver : public ServiceWorkerTaskQueue::TestObserver {
 public:
  WorkerStartObserver() { ServiceWorkerTaskQueue::SetObserverForTest(this); }
  ~WorkerStartObserver() override {
    ServiceWorkerTaskQueue::SetObserverForTest(nullptr);
  }

  // ServiceWorkerTaskQueue::TestObserver:
  void RequestedWorkerStart(const ExtensionId& extension_id) override {
    requested_starts_.push_back(extension_id);
  }
  void OnWorkerRegistered(const ExtensionId& extension_id) override {
    completed_registrations_.insert(extension_id);
    if (on_registered_ && extension_id == waiting_for_registration_id_) {
      std::move(on_registered_).Run();
    }
  }

  void WaitForRegistrationAttempt(const ExtensionId& extension_id) {
    if (completed_registrations_.contains(extension_id)) {
      return;
    }
    waiting_for_registration_id_ = extension_id;
    base::RunLoop run_loop;
    on_registered_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  const std::vector<ExtensionId>& requested_starts() const {
    return requested_starts_;
  }
  void Clear() { requested_starts_.clear(); }

 private:
  std::vector<ExtensionId> requested_starts_;
  std::set<ExtensionId> completed_registrations_;
  ExtensionId waiting_for_registration_id_;
  base::OnceClosure on_registered_;
};

// Registers a live test `RenderFrameHost` for `extension` in `ProcessManager`
// for the lifetime of the helper.
class ScopedRegisteredExtensionFrame {
 public:
  ScopedRegisteredExtensionFrame(content::BrowserContext* browser_context,
                                 const Extension& extension)
      : process_manager_(ProcessManager::Get(browser_context)),
        web_contents_(content::WebContentsTester::CreateTestWebContents(
            browser_context,
            content::SiteInstance::CreateForURL(browser_context,
                                                extension.url()))) {
    rfh_ = web_contents_->GetPrimaryMainFrame();
    content::RenderFrameHostTester::For(rfh_)->InitializeRenderFrameIfNeeded();
    process_manager_->RegisterRenderFrameHost(rfh_, &extension);
  }

  ~ScopedRegisteredExtensionFrame() {
    process_manager_->UnregisterRenderFrameHost(rfh_);
  }

 private:
  raw_ptr<ProcessManager> process_manager_;
  std::unique_ptr<content::WebContents> web_contents_;
  raw_ptr<content::RenderFrameHost> rfh_;
};

}  // namespace

class ServiceWorkerTaskQueueTest : public ExtensionsTest {
 public:
  ServiceWorkerTaskQueueTest()
      : ExtensionsTest(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  // ExtensionsTest:
  void SetUp() override {
    auto browser_client =
        std::make_unique<DeferralTestExtensionsBrowserClient>();
    browser_client_ = browser_client.get();
    SetExtensionsBrowserClient(std::move(browser_client));
    ExtensionsTest::SetUp();
  }

  void TearDown() override {
    browser_client_ = nullptr;
    ExtensionsTest::TearDown();
  }

 protected:
  ServiceWorkerTaskQueue* task_queue() {
    return ServiceWorkerTaskQueue::Get(browser_context());
  }

  DeferralTestExtensionsBrowserClient* browser_client() {
    return browser_client_;
  }

  scoped_refptr<const Extension> ActivateBuiltExtension(
      scoped_refptr<const Extension> extension) {
    ExtensionRegistry::Get(browser_context())->AddEnabled(extension);
    task_queue()->SetRegisteredServiceWorkerInfoForTesting(
        extension->id(), extension->version());
    task_queue()->ActivateExtension(extension.get());
    return extension;
  }

  scoped_refptr<const Extension> CreateAndActivateExtension(
      const std::string& name) {
    return ActivateBuiltExtension(
        ExtensionBuilder(name)
            .SetBackgroundContext(
                ExtensionBuilder::BackgroundContext::SERVICE_WORKER)
            .Build());
  }

  void EnqueueNoOpTask(const Extension& extension) {
    task_queue()->AddPendingTask(
        LazyContextId::ForServiceWorker(browser_context(), extension.id()),
        base::DoNothing());
  }

  std::optional<SequencedContextId> GetCurrentContextId(
      const ExtensionId& extension_id) {
    std::optional<base::UnguessableToken> token =
        task_queue()->GetCurrentActivationToken(extension_id);
    if (!token) {
      return std::nullopt;
    }
    return SequencedContextId{extension_id, browser_context()->UniqueToken(),
                              *token};
  }

  ServiceWorkerState* GetCurrentWorkerState(const ExtensionId& extension_id) {
    std::optional<SequencedContextId> context_id =
        GetCurrentContextId(extension_id);
    return context_id ? task_queue()->GetWorkerStateForTesting(*context_id)
                      : nullptr;
  }

  void FinishRegistration(const SequencedContextId& context_id,
                          blink::ServiceWorkerStatusCode status =
                              blink::ServiceWorkerStatusCode::kOk,
                          ServiceWorkerTaskQueue::RegistrationReason reason =
                              ServiceWorkerTaskQueue::RegistrationReason::
                                  RE_REGISTER_ON_STATE_MISMATCH) {
    task_queue()->DidRegisterServiceWorker(context_id, reason, status);
  }

  void AbortRegistrationOnExtensionLoad(const SequencedContextId& context_id) {
    FinishRegistration(
        context_id, blink::ServiceWorkerStatusCode::kErrorAbort,
        ServiceWorkerTaskQueue::RegistrationReason::REGISTER_ON_EXTENSION_LOAD);
  }

  bool IsObservingProcessManagerForDeferral() {
    return task_queue()->process_manager_deferral_observation_.IsObserving();
  }

  bool HasPendingStartRetry(const ExtensionId& extension_id) {
    std::optional<base::UnguessableToken> token =
        task_queue()->GetCurrentActivationToken(extension_id);
    return token && task_queue()->HasPendingStartRetry(*token);
  }

  std::optional<base::TimeDelta> GetPendingStartRetryDelay(
      const ExtensionId& extension_id) {
    std::optional<base::UnguessableToken> token =
        task_queue()->GetCurrentActivationToken(extension_id);
    return token ? task_queue()->GetPendingStartRetryDelayForTesting(*token)
                 : std::nullopt;
  }

  // Waits for async `VerifyRegistration()` tasks on the in-memory test context
  // to settle via `OnWorkerRegistered()` and restores `kRegistered` so
  // advancing mock time does not trigger a storage mismatch re-registration.
  void StabilizeRegistrationForMockTime(
      WorkerStartObserver& observer,
      std::initializer_list<ExtensionId> extension_ids) {
    SCOPED_TRACE("waiting for async VerifyRegistration on test context");
    for (const ExtensionId& id : extension_ids) {
      observer.WaitForRegistrationAttempt(id);
      GetCurrentWorkerState(id)->SetRegistrationState(
          ServiceWorkerState::RegistrationState::kRegistered);
    }
  }

  // Quits a `RunLoop` synchronously inside `OnWorkerStartFail()` (right after
  // `ServiceWorkerTaskQueue::OnWorkerStartFail()` arms `worker_start_retries_`
  // and before `MOCK_TIME` can fast-forward the newly scheduled retry timer).
  void WaitForPendingStartRetry(ServiceWorkerState* state,
                                const ExtensionId& extension_id) {
    SCOPED_TRACE("waiting for worker start failure to arm retry timer");
    if (!HasPendingStartRetry(extension_id)) {
      class StartFailWaiter : public ServiceWorkerState::Observer {
       public:
        explicit StartFailWaiter(ServiceWorkerState* state) {
          observation_.Observe(state);
        }
        void Wait() { run_loop_.Run(); }
        // ServiceWorkerState::Observer:
        void OnWorkerStartFail(const SequencedContextId& context_id,
                               base::Time start_time,
                               content::StatusCodeResponse status) override {
          run_loop_.Quit();
        }

       private:
        base::RunLoop run_loop_;
        base::ScopedObservation<ServiceWorkerState,
                                ServiceWorkerState::Observer>
            observation_{this};
      } waiter(state);
      waiter.Wait();
    }
    ASSERT_TRUE(HasPendingStartRetry(extension_id));
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_{
      extensions_features::kDeferExtensionServiceWorkerStartup};
  raw_ptr<DeferralTestExtensionsBrowserClient> browser_client_ = nullptr;
};

using ServiceWorkerStartDeferralTest = ServiceWorkerTaskQueueTest;

TEST_F(ServiceWorkerStartDeferralTest,
       DefersWorkerStartAndFlushesOnCompletion) {
  base::HistogramTester histograms;
  WorkerStartObserver observer;
  scoped_refptr<const Extension> ext1 = CreateAndActivateExtension("sw_1");
  scoped_refptr<const Extension> ext2 = CreateAndActivateExtension("sw_2");
  StabilizeRegistrationForMockTime(observer, {ext1->id(), ext2->id()});
  const LazyContextId context_1 =
      LazyContextId::ForServiceWorker(browser_context(), ext1->id());

  EnqueueNoOpTask(*ext1);
  EnqueueNoOpTask(*ext1);
  EnqueueNoOpTask(*ext2);
  EXPECT_THAT(observer.requested_starts(), IsEmpty());
  EXPECT_EQ(2u, task_queue()->GetNumPendingTasksForTest(context_1));
  EXPECT_EQ(1u, browser_client()->registration_count());

  {
    SCOPED_TRACE("advancing mock clock during startup deferral");
    task_environment()->FastForwardBy(base::Milliseconds(120));
  }
  browser_client()->CompleteDeferral();
  EXPECT_THAT(observer.requested_starts(),
              UnorderedElementsAre(ext1->id(), ext2->id()));
  histograms.ExpectUniqueSample(
      "Extensions.ServiceWorkerBackground.StartupDeferredWorkerCount", 2, 1);
  histograms.ExpectUniqueTimeSample(
      "Extensions.ServiceWorkerBackground.StartupDeferralWaitTime",
      base::Milliseconds(120), 2);

  // Subsequent worker starts after deferral completes run immediately.
  observer.Clear();
  scoped_refptr<const Extension> ext3 = CreateAndActivateExtension("sw_3");
  EnqueueNoOpTask(*ext3);
  EXPECT_THAT(observer.requested_starts(), ElementsAre(ext3->id()));
}

TEST_F(ServiceWorkerStartDeferralTest, ExemptExtensionsStartImmediately) {
  ScopedCurrentChannel scoped_channel(version_info::Channel::BETA);
  WorkerStartObserver observer;

  auto expect_immediate_start = [&](scoped_refptr<const Extension> ext) {
    observer.Clear();
    ActivateBuiltExtension(ext);
    EnqueueNoOpTask(*ext);
    EXPECT_THAT(observer.requested_starts(), ElementsAre(ext->id()));
  };

  for (const auto& [name, location] :
       std::initializer_list<std::pair<const char*, mojom::ManifestLocation>>{
           {"component", mojom::ManifestLocation::kComponent},
           {"external_component", mojom::ManifestLocation::kExternalComponent},
           {"external_policy", mojom::ManifestLocation::kExternalPolicy},
           {"external_policy_download",
            mojom::ManifestLocation::kExternalPolicyDownload}}) {
    SCOPED_TRACE(name);
    expect_immediate_start(
        ExtensionBuilder(name)
            .SetLocation(location)
            .SetBackgroundContext(
                ExtensionBuilder::BackgroundContext::SERVICE_WORKER)
            .Build());
  }

  for (const char* perm : {"webRequestBlocking", "webRequestAuthProvider"}) {
    SCOPED_TRACE(perm);
    expect_immediate_start(
        ExtensionBuilder(perm)
            .SetManifestVersion(2)
            .SetLocation(mojom::ManifestLocation::kInternal)
            .SetBackgroundContext(
                ExtensionBuilder::BackgroundContext::SERVICE_WORKER)
            .AddAPIPermission(perm)
            .Build());
  }

  // Preference-backed permissions such as `proxy` do not block requests on a
  // worker listener and are deferred like regular extensions.
  observer.Clear();
  scoped_refptr<const Extension> proxy_ext = ActivateBuiltExtension(
      ExtensionBuilder("proxy_deferred")
          .SetLocation(mojom::ManifestLocation::kInternal)
          .SetBackgroundContext(
              ExtensionBuilder::BackgroundContext::SERVICE_WORKER)
          .AddAPIPermission("proxy")
          .Build());
  EnqueueNoOpTask(*proxy_ext);
  EXPECT_THAT(observer.requested_starts(), IsEmpty());

  browser_client()->CompleteDeferral();
  EXPECT_THAT(observer.requested_starts(), ElementsAre(proxy_ext->id()));
}

TEST_F(ServiceWorkerStartDeferralTest, OpenExtensionPageSkipsAndWakesDeferral) {
  base::HistogramTester histograms;
  WorkerStartObserver observer;
  scoped_refptr<const Extension> woken = CreateAndActivateExtension("woken");
  scoped_refptr<const Extension> already_open =
      CreateAndActivateExtension("already_open");
  StabilizeRegistrationForMockTime(observer, {woken->id(), already_open->id()});

  // 1. A deferred worker wakes immediately when an extension page opens for it
  // (e.g. a restored extension tab or `chrome_url_overrides` page).
  EnqueueNoOpTask(*woken);
  EXPECT_THAT(observer.requested_starts(), IsEmpty());
  {
    SCOPED_TRACE("advancing mock clock before extension frame opens");
    task_environment()->FastForwardBy(base::Milliseconds(50));
  }
  ScopedRegisteredExtensionFrame woken_frame(browser_context(), *woken);
  EXPECT_THAT(observer.requested_starts(), ElementsAre(woken->id()));
  histograms.ExpectUniqueTimeSample(
      "Extensions.ServiceWorkerBackground.StartupDeferralWaitTime",
      base::Milliseconds(50), 1);
  observer.Clear();

  // 2. While deferral is still active, an extension with an already-open
  // extension page skips deferral and starts immediately.
  ScopedRegisteredExtensionFrame open_frame(browser_context(), *already_open);
  EnqueueNoOpTask(*already_open);
  EXPECT_THAT(observer.requested_starts(), ElementsAre(already_open->id()));
  observer.Clear();

  browser_client()->CompleteDeferral();
  EXPECT_THAT(observer.requested_starts(), IsEmpty());
  histograms.ExpectUniqueSample(
      "Extensions.ServiceWorkerBackground.StartupDeferredWorkerCount", 1, 1);
}

TEST_F(ServiceWorkerStartDeferralTest, DeactivateAndReloadWhileDeferred) {
  WorkerStartObserver observer;
  scoped_refptr<const Extension> deactivated =
      CreateAndActivateExtension("deactivated");
  scoped_refptr<const Extension> reloaded =
      CreateAndActivateExtension("reloaded");

  EnqueueNoOpTask(*deactivated);
  bool first_task_failed = false;
  task_queue()->AddPendingTask(
      LazyContextId::ForServiceWorker(browser_context(), reloaded->id()),
      base::BindOnce(
          [](bool* failed,
             std::unique_ptr<LazyContextTaskQueue::ContextInfo> context_info) {
            *failed = (context_info == nullptr);
          },
          &first_task_failed));
  EXPECT_THAT(observer.requested_starts(), IsEmpty());

  const std::optional<base::UnguessableToken> first_token =
      task_queue()->GetCurrentActivationToken(reloaded->id());
  ASSERT_TRUE(first_token.has_value());

  ExtensionRegistry::Get(browser_context())->RemoveEnabled(deactivated->id());
  task_queue()->DeactivateExtension(deactivated.get());

  task_queue()->DeactivateExtension(reloaded.get());
  EXPECT_TRUE(first_task_failed);

  task_queue()->SetRegisteredServiceWorkerInfoForTesting(reloaded->id(),
                                                         reloaded->version());
  task_queue()->ActivateExtension(reloaded.get());
  GetCurrentWorkerState(reloaded->id())
      ->SetRegistrationState(
          ServiceWorkerState::RegistrationState::kRegistered);
  EXPECT_NE(first_token,
            task_queue()->GetCurrentActivationToken(reloaded->id()));

  EnqueueNoOpTask(*reloaded);
  EXPECT_THAT(observer.requested_starts(), IsEmpty());

  browser_client()->CompleteDeferral();
  EXPECT_THAT(observer.requested_starts(), ElementsAre(reloaded->id()));
}

TEST_F(ServiceWorkerStartDeferralTest, FlushSkipsContextStillRegistering) {
  WorkerStartObserver observer;
  scoped_refptr<const Extension> ext = CreateAndActivateExtension("reg_sw");
  const LazyContextId lazy_context_id =
      LazyContextId::ForServiceWorker(browser_context(), ext->id());
  const std::optional<SequencedContextId> context_id =
      GetCurrentContextId(ext->id());
  ASSERT_TRUE(context_id.has_value());

  // Enqueue while kRegistered so the deferral subscription is registered, then
  // transition to kRegistering (e.g. re-registration in flight).
  EnqueueNoOpTask(*ext);
  ASSERT_EQ(1u, browser_client()->registration_count());
  GetCurrentWorkerState(ext->id())->SetRegistrationState(
      ServiceWorkerState::RegistrationState::kRegistering);

  browser_client()->CompleteDeferral();
  EXPECT_THAT(observer.requested_starts(), IsEmpty());
  EXPECT_EQ(1u, task_queue()->GetNumPendingTasksForTest(lazy_context_id));

  // Once registration completes, the queued task starts the worker.
  FinishRegistration(*context_id);
  EXPECT_THAT(observer.requested_starts(), ElementsAre(ext->id()));
}

TEST_F(ServiceWorkerStartDeferralTest,
       WorkerInitializedByContentBypassesDeferral) {
  base::HistogramTester histograms;
  WorkerStartObserver observer;
  scoped_refptr<const Extension> external =
      CreateAndActivateExtension("external");
  GetCurrentWorkerState(external->id())
      ->SetRendererState(ServiceWorkerState::RendererState::kInitialized);

  EnqueueNoOpTask(*external);
  EXPECT_THAT(observer.requested_starts(), ElementsAre(external->id()));

  // Completing deferral still records a `0` sample when an extension was
  // activated during startup deferral without any worker being deferred.
  browser_client()->CompleteDeferral();
  histograms.ExpectUniqueSample(
      "Extensions.ServiceWorkerBackground.StartupDeferredWorkerCount", 0, 1);
}

TEST_F(ServiceWorkerStartDeferralTest,
       RetryStartWorkerDuringDeferralFlushesOnCompletion) {
  WorkerStartObserver observer;
  scoped_refptr<const Extension> ext = CreateAndActivateExtension("retry_sw");
  StabilizeRegistrationForMockTime(observer, {ext->id()});
  ServiceWorkerState* state = GetCurrentWorkerState(ext->id());
  ASSERT_TRUE(state);

  // Simulate //content initializing the worker so the initial task starts
  // immediately, then drain the in-memory `StartWorkerForScope()` failure
  // (`kErrorNotFound`) so a start-retry timer is scheduled.
  state->SetRendererState(ServiceWorkerState::RendererState::kInitialized);
  EnqueueNoOpTask(*ext);
  EXPECT_THAT(observer.requested_starts(), ElementsAre(ext->id()));
  observer.Clear();
  ASSERT_NO_FATAL_FAILURE(WaitForPendingStartRetry(state, ext->id()));
  const std::optional<base::TimeDelta> retry_delay =
      GetPendingStartRetryDelay(ext->id());
  ASSERT_TRUE(retry_delay.has_value());
  state->SetRendererState(ServiceWorkerState::RendererState::kNotActive);

  // Let the retry timer fire while startup deferral is still active; the retry
  // is deferred rather than starting immediately or wedging `RetryState`.
  {
    SCOPED_TRACE("waiting for start-retry timer during startup deferral");
    task_environment()->FastForwardBy(*retry_delay);
  }
  EXPECT_THAT(observer.requested_starts(), IsEmpty());

  // Completing deferral flushes the deferred retry start.
  browser_client()->CompleteDeferral();
  EXPECT_THAT(observer.requested_starts(), ElementsAre(ext->id()));
}

TEST_F(ServiceWorkerStartDeferralTest,
       FlushSkipsExemptWorkerInStartRetryBackoff) {
  WorkerStartObserver observer;
  scoped_refptr<const Extension> exempt = ActivateBuiltExtension(
      ExtensionBuilder("exempt_backoff")
          .SetLocation(mojom::ManifestLocation::kComponent)
          .SetBackgroundContext(
              ExtensionBuilder::BackgroundContext::SERVICE_WORKER)
          .Build());
  scoped_refptr<const Extension> deferred =
      CreateAndActivateExtension("deferred_sw");
  StabilizeRegistrationForMockTime(observer, {exempt->id(), deferred->id()});

  EnqueueNoOpTask(*exempt);
  EnqueueNoOpTask(*deferred);
  EXPECT_THAT(observer.requested_starts(), ElementsAre(exempt->id()));
  observer.Clear();

  // Drain `exempt`'s in-memory `StartWorkerForScope()` failure
  // (`kErrorNotFound`) so its start-retry backoff timer is armed.
  ASSERT_NO_FATAL_FAILURE(WaitForPendingStartRetry(
      GetCurrentWorkerState(exempt->id()), exempt->id()));
  const std::optional<base::TimeDelta> retry_delay =
      GetPendingStartRetryDelay(exempt->id());
  ASSERT_TRUE(retry_delay.has_value());
  const base::TimeDelta half_delay = *retry_delay / 2;
  {
    SCOPED_TRACE("advancing mock clock partway through exempt retry backoff");
    task_environment()->FastForwardBy(half_delay);
  }
  EXPECT_THAT(observer.requested_starts(), IsEmpty());

  // Completing deferral partway through backoff flushes only `deferred` and
  // leaves `exempt` waiting on its remaining backoff.
  browser_client()->CompleteDeferral();
  EXPECT_THAT(observer.requested_starts(), ElementsAre(deferred->id()));
  observer.Clear();

  {
    SCOPED_TRACE("waiting for exempt worker start-retry backoff timer");
    task_environment()->FastForwardBy(*retry_delay - half_delay);
  }
  EXPECT_THAT(observer.requested_starts(), ElementsAre(exempt->id()));
}

TEST_F(ServiceWorkerStartDeferralTest, BrowserShutdownSuppressesDeferredFlush) {
  WorkerStartObserver observer;
  scoped_refptr<const Extension> ext = CreateAndActivateExtension("shutdown");
  EnqueueNoOpTask(*ext);
  EXPECT_THAT(observer.requested_starts(), IsEmpty());

  browser_client()->set_is_shutting_down(true);
  browser_client()->CompleteDeferral();
  EXPECT_THAT(observer.requested_starts(), IsEmpty());
}

TEST_F(ServiceWorkerStartDeferralTest,
       ContextShutdownCancelsActiveDeferralSubscription) {
  WorkerStartObserver observer;
  scoped_refptr<const Extension> deferred =
      CreateAndActivateExtension("ctx_shutdown");
  scoped_refptr<const Extension> registering =
      CreateAndActivateExtension("ctx_shutdown_reg");
  const std::optional<SequencedContextId> registering_context =
      GetCurrentContextId(registering->id());
  ASSERT_TRUE(registering_context.has_value());

  EnqueueNoOpTask(*deferred);
  ASSERT_EQ(1u, browser_client()->registration_count());

  GetCurrentWorkerState(registering->id())
      ->SetRegistrationState(
          ServiceWorkerState::RegistrationState::kRegistering);
  EnqueueNoOpTask(*registering);

  static_cast<KeyedService*>(task_queue())->Shutdown();

  // An in-flight registration aborting after `Shutdown()` must not re-subscribe
  // to startup deferral or re-observe `ProcessManager`.
  AbortRegistrationOnExtensionLoad(*registering_context);
  EXPECT_EQ(1u, browser_client()->registration_count());
  EXPECT_FALSE(IsObservingProcessManagerForDeferral());
  observer.Clear();

  browser_client()->CompleteDeferral();
  EXPECT_THAT(observer.requested_starts(), IsEmpty());
}

TEST_F(ServiceWorkerStartDeferralTest, DoesNotDeferWhenFeatureDisabled) {
  base::test::ScopedFeatureList disabled_feature_list;
  disabled_feature_list.InitAndDisableFeature(
      extensions_features::kDeferExtensionServiceWorkerStartup);

  WorkerStartObserver observer;
  scoped_refptr<const Extension> ext = CreateAndActivateExtension("disabled");
  EnqueueNoOpTask(*ext);
  EXPECT_THAT(observer.requested_starts(), ElementsAre(ext->id()));
  EXPECT_EQ(0u, browser_client()->registration_count());
}

}  // namespace extensions
