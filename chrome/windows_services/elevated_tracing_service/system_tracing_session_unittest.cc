// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/windows_services/elevated_tracing_service/system_tracing_session.h"

#include <objbase.h>

#include <stdint.h>
#include <wrl/client.h>

#include <utility>

#include "base/containers/heap_array.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/raw_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/process/process.h"
#include "base/process/process_handle.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/test/tracing/trace_test_utils.h"
#include "base/threading/thread.h"
#include "base/time/time.h"
#include "base/win/scoped_com_initializer.h"
#include "base/win/win_util.h"
#include "base/win/windows_handle_util.h"
#include "chrome/common/win/eventlog_messages.h"
#include "chrome/install_static/install_util.h"
#include "chrome/windows_services/elevated_tracing_service/elevated_tracing_service_delegate.h"
#include "chrome/windows_services/elevated_tracing_service/public/mojom/elevated_tracing_service.mojom.h"
#include "chrome/windows_services/elevated_tracing_service/session_registry.h"
#include "chrome/windows_services/elevated_tracing_service/tracing_service_idl.h"
#include "chrome/windows_services/service_program/service.h"
#include "chrome/windows_services/service_program/test_support/scoped_mock_context.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/platform/platform_channel.h"
#include "mojo/public/cpp/system/invitation.h"
#include "mojo/public/cpp/system/message_pipe.h"
#include "services/tracing/public/mojom/traced_process.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"

namespace {

class DummyOuter
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
          IUnknown> {
 public:
  using Microsoft::WRL::RuntimeClass<
      Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
      IUnknown>::CastToUnknown;
};

// A SequencedTaskRunner that pauses inside PostDelayedTask() until signaled and
// then rejects the task (simulating a shut-down ThreadPool).
class BlockingRejectingTaskRunner : public base::SequencedTaskRunner {
 public:
  BlockingRejectingTaskRunner(base::WaitableEvent& post_entered,
                              base::WaitableEvent& allow_return)
      : post_entered_(post_entered), allow_return_(allow_return) {}

  // base::SequencedTaskRunner:
  bool PostDelayedTask(const base::Location& /*from_here*/,
                       base::OnceClosure /*task*/,
                       base::TimeDelta /*delay*/) override {
    post_entered_->Signal();
    allow_return_->Wait();
    return false;
  }

  bool PostNonNestableDelayedTask(const base::Location& from_here,
                                  base::OnceClosure task,
                                  base::TimeDelta delay) override {
    return PostDelayedTask(from_here, std::move(task), delay);
  }

  bool RunsTasksInCurrentSequence() const override { return false; }

 private:
  ~BlockingRejectingTaskRunner() override = default;

  const raw_ref<base::WaitableEvent> post_entered_;
  const raw_ref<base::WaitableEvent> allow_return_;
};

}  // namespace

class SystemTracingSessionTest : public ::testing::Test {
 protected:
  SystemTracingSessionTest() = default;

  void SetUp() override {
    ASSERT_TRUE(scoped_com_initializer_.Succeeded());
    ASSERT_HRESULT_SUCCEEDED(
        Service::RegisterClassObjects(service_delegate_, {}, cookies_));
  }

  void TearDown() override { Service::UnregisterClassObjects(cookies_); }

  elevated_tracing_service::Delegate& service_delegate() {
    return service_delegate_;
  }

  elevated_tracing_service::SessionRegistry& session_registry() {
    return service_delegate_.session_registry_for_testing();
  }

 private:
  base::test::TaskEnvironment task_environment_;
  base::win::ScopedCOMInitializer scoped_com_initializer_;
  elevated_tracing_service::Delegate service_delegate_;
  base::HeapArray<DWORD> cookies_;
};

TEST_F(SystemTracingSessionTest, GetLogEventCategory) {
  ASSERT_EQ(service_delegate().GetLogEventCategory(), TRACING_SERVICE_CATEGORY);
}

TEST_F(SystemTracingSessionTest, GetLogEventMessageId) {
  ASSERT_EQ(service_delegate().GetLogEventMessageId(),
            MSG_TRACING_SERVICE_LOG_MESSAGE);
}

TEST_F(SystemTracingSessionTest, NoAggregation) {
  ScopedMockContext mock_context;
  ASSERT_TRUE(mock_context.Succeeded());

  auto dummy_outer = Microsoft::WRL::Make<DummyOuter>();
  ASSERT_TRUE(bool(dummy_outer));

  Microsoft::WRL::ComPtr<IUnknown> unknown;
  ASSERT_EQ(::CoCreateInstance(install_static::GetTracingServiceClsid(),
                               dummy_outer->CastToUnknown(),
                               CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&unknown)),
            CLASS_E_NOAGGREGATION);
}

// Tests that the class factory creates at most one SystemTracingSession over
// its lifetime, without consuming that slot on failed activations.
TEST_F(SystemTracingSessionTest, SingleUseClassFactory) {
  // Hold a server process reference before calling CoGetClassObject() so the
  // process count cannot drop to zero (either during same-apartment loopback
  // unmarshaling inside CoGetClassObject(), or after a failed activation or
  // instance release) and suspend the registered class object.
  ::CoAddRefServerProcess();
  absl::Cleanup release_server_process = [] { ::CoReleaseServerProcess(); };

  Microsoft::WRL::ComPtr<IClassFactory> factory;
  ASSERT_HRESULT_SUCCEEDED(
      ::CoGetClassObject(install_static::GetTracingServiceClsid(),
                         CLSCTX_LOCAL_SERVER, nullptr, IID_PPV_ARGS(&factory)));

  // Failed activations must not consume the single-use slot. Call
  // CreateInstance() directly so COM cannot reject aggregation or query the
  // interface out-of-band before reaching the factory.
  {
    auto dummy_outer = Microsoft::WRL::Make<DummyOuter>();
    ASSERT_TRUE(bool(dummy_outer));
    Microsoft::WRL::ComPtr<IUnknown> unknown;
    ASSERT_EQ(factory->CreateInstance(dummy_outer->CastToUnknown(),
                                      IID_PPV_ARGS(&unknown)),
              CLASS_E_NOAGGREGATION);
  }
  ASSERT_EQ(factory->CreateInstance(nullptr, IID_IUnknown, nullptr), E_POINTER);
  {
    Microsoft::WRL::ComPtr<IClassFactory> unsupported;
    ASSERT_EQ(factory->CreateInstance(nullptr, IID_PPV_ARGS(&unsupported)),
              E_NOINTERFACE);
  }

  // The first valid activation succeeds. Request IUnknown because local-server
  // activation marshals the requested interface via CObjServer::CreateInstance
  // even within the same apartment, and ISystemTraceSession has no registered
  // proxy/stub in this test fixture.
  Microsoft::WRL::ComPtr<IUnknown> unknown;
  ASSERT_HRESULT_SUCCEEDED(
      ::CoCreateInstance(install_static::GetTracingServiceClsid(), nullptr,
                         CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&unknown)));
  Microsoft::WRL::ComPtr<ISystemTraceSession> trace_session;
  ASSERT_HRESULT_SUCCEEDED(unknown.As(&trace_session));
  unknown.Reset();

  // A second activation is refused even before AcceptInvitation() is called.
  Microsoft::WRL::ComPtr<IUnknown> second;
  EXPECT_EQ(
      ::CoCreateInstance(install_static::GetTracingServiceClsid(), nullptr,
                         CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&second)),
      kErrorSessionInProgress);
  EXPECT_FALSE(second);

  // Releasing the first instance does not allow creating another from the same
  // factory.
  trace_session.Reset();
  EXPECT_EQ(
      ::CoCreateInstance(install_static::GetTracingServiceClsid(), nullptr,
                         CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&second)),
      kErrorSessionInProgress);
  EXPECT_FALSE(second);
}

// Tests that AcceptInvitation returns E_INVALIDARG as appropriate.
TEST_F(SystemTracingSessionTest, AcceptInvitation) {
  ScopedMockContext mock_context;
  ASSERT_TRUE(mock_context.Succeeded());

  Microsoft::WRL::ComPtr<IUnknown> unknown;
  ASSERT_HRESULT_SUCCEEDED(
      ::CoCreateInstance(install_static::GetTracingServiceClsid(), nullptr,
                         CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&unknown)));

  Microsoft::WRL::ComPtr<ISystemTraceSession> trace_session;
  ASSERT_HRESULT_SUCCEEDED(unknown.As(&trace_session));
  unknown.Reset();

  DWORD pid = base::kNullProcessId;
  ASSERT_EQ(trace_session->AcceptInvitation(0, &pid), E_INVALIDARG);
  ASSERT_EQ(trace_session->AcceptInvitation(1, nullptr), E_INVALIDARG);
  ASSERT_EQ(trace_session->AcceptInvitation(
                base::win::HandleToUint32(::GetCurrentProcess()), &pid),
            E_INVALIDARG);
}

// Tests that AcceptInvitation and subsequent class factory activations return
// CO_E_SERVER_STOPPING once shutdown has been requested on SessionRegistry.
TEST_F(SystemTracingSessionTest, AcceptInvitationWhileStopping) {
  ScopedMockContext mock_context;
  ASSERT_TRUE(mock_context.Succeeded());

  Microsoft::WRL::ComPtr<IUnknown> unknown;
  ASSERT_HRESULT_SUCCEEDED(
      ::CoCreateInstance(install_static::GetTracingServiceClsid(), nullptr,
                         CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&unknown)));

  Microsoft::WRL::ComPtr<ISystemTraceSession> trace_session;
  ASSERT_HRESULT_SUCCEEDED(unknown.As(&trace_session));
  unknown.Reset();

  session_registry().RequestShutdown();

  mojo::PlatformChannel channel;
  auto remote_endpoint = channel.TakeRemoteEndpoint();
  DWORD pid = base::kNullProcessId;
  ASSERT_EQ(trace_session->AcceptInvitation(
                base::win::HandleToUint32(
                    remote_endpoint.platform_handle().GetHandle().get()),
                &pid),
            CO_E_SERVER_STOPPING);

  Microsoft::WRL::ComPtr<IClassFactory> factory;
  ASSERT_HRESULT_SUCCEEDED(
      ::CoGetClassObject(install_static::GetTracingServiceClsid(),
                         CLSCTX_LOCAL_SERVER, nullptr, IID_PPV_ARGS(&factory)));
  EXPECT_EQ(factory->CreateInstance(nullptr, IID_PPV_ARGS(&unknown)),
            CO_E_SERVER_STOPPING);
}

// Tests that an un-activated SystemTracingSession retains its own
// SessionRegistry reference so AcceptInvitation() safely returns
// CO_E_SERVER_STOPPING even after the external registry reference is dropped.
TEST_F(SystemTracingSessionTest, AcceptInvitationAfterRegistryReleased) {
  ScopedMockContext mock_context;
  ASSERT_TRUE(mock_context.Succeeded());

  auto registry =
      base::MakeRefCounted<elevated_tracing_service::SessionRegistry>();
  Microsoft::WRL::ComPtr<elevated_tracing_service::SystemTracingSession>
      session;
  ASSERT_HRESULT_SUCCEEDED(Microsoft::WRL::MakeAndInitialize<
                           elevated_tracing_service::SystemTracingSession>(
      &session, base::SequencedTaskRunner::GetCurrentDefault(), registry));

  registry->RequestShutdown();
  registry.reset();

  mojo::PlatformChannel channel;
  auto remote_endpoint = channel.TakeRemoteEndpoint();
  DWORD pid = base::kNullProcessId;
  EXPECT_EQ(session->AcceptInvitation(
                base::win::HandleToUint32(
                    remote_endpoint.platform_handle().GetHandle().get()),
                &pid),
            CO_E_SERVER_STOPPING);
}

// Tests that a concurrent AcceptInvitation() call on the same instance returns
// kErrorSessionAlreadyActive, and that a PostTask() failure during shutdown
// returns CO_E_SERVER_STOPPING without leaving `accepting_invitation_` set.
TEST_F(SystemTracingSessionTest, AcceptInvitationConcurrentAndPostTaskFailure) {
  base::WaitableEvent post_entered;
  base::WaitableEvent allow_return;

  auto rejecting_runner = base::MakeRefCounted<BlockingRejectingTaskRunner>(
      post_entered, allow_return);
  auto registry =
      base::MakeRefCounted<elevated_tracing_service::SessionRegistry>();
  Microsoft::WRL::ComPtr<elevated_tracing_service::SystemTracingSession>
      session;
  ASSERT_HRESULT_SUCCEEDED(Microsoft::WRL::MakeAndInitialize<
                           elevated_tracing_service::SystemTracingSession>(
      &session, rejecting_runner, registry));

  mojo::PlatformChannel channel;
  auto remote_endpoint = channel.TakeRemoteEndpoint();
  const UINT32 pipe_handle = base::win::HandleToUint32(
      remote_endpoint.platform_handle().GetHandle().get());

  HRESULT first_hr = S_OK;
  DWORD first_pid = base::kNullProcessId;
  base::WaitableEvent first_done;
  base::Thread caller_thread("AcceptInvitationCaller");
  ASSERT_TRUE(caller_thread.Start());
  absl::Cleanup unblock = [&] { allow_return.Signal(); };
  caller_thread.task_runner()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&] {
        absl::Cleanup signal_done = [&] {
          post_entered.Signal();
          first_done.Signal();
        };
        base::win::ScopedCOMInitializer com_init(
            base::win::ScopedCOMInitializer::kMTA);
        ASSERT_TRUE(com_init.Succeeded());
        ScopedMockContext mock_context;
        ASSERT_TRUE(mock_context.Succeeded());
        first_hr = session->AcceptInvitation(pipe_handle, &first_pid);
      }));

  // Wait until the first call is inside `PostTask()` (holding
  // `accepting_invitation_ = true`).
  post_entered.Wait();

  // A concurrent call on the same instance must fail immediately with
  // kErrorSessionAlreadyActive.
  DWORD second_pid = base::kNullProcessId;
  EXPECT_EQ(session->AcceptInvitation(1, &second_pid),
            kErrorSessionAlreadyActive);

  // Let the rejecting task runner return false; the first call must fail with
  // CO_E_SERVER_STOPPING.
  allow_return.Signal();
  first_done.Wait();
  caller_thread.Stop();
  EXPECT_EQ(first_hr, CO_E_SERVER_STOPPING);

  // A subsequent call must not fail with kErrorSessionAlreadyActive, confirming
  // `accepting_invitation_` was cleared; instead it observes the stopping
  // registry and returns CO_E_SERVER_STOPPING.
  ScopedMockContext mock_context;
  ASSERT_TRUE(mock_context.Succeeded());
  DWORD third_pid = base::kNullProcessId;
  EXPECT_EQ(session->AcceptInvitation(pipe_handle, &third_pid),
            CO_E_SERVER_STOPPING);
}

class SystemTracingSessionBindTracedProcessTest
    : public SystemTracingSessionTest {
 protected:
  struct BoundSession {
    Microsoft::WRL::ComPtr<elevated_tracing_service::SystemTracingSession>
        session;
    mojo::Remote<elevated_tracing_service::mojom::ElevatedTracingService>
        service;
    mojo::Remote<tracing::mojom::TracedProcess> traced_process;
    base::test::TestFuture<void> service_disconnected;
    base::test::TestFuture<void> traced_process_disconnected;
  };

  BoundSession MakeBoundSession() {
    BoundSession bound;
    // Run on the main sequence so all tests in the same process batch share
    // the main thread's SequenceToken with process-global `TracedProcessImpl`.
    EXPECT_HRESULT_SUCCEEDED(Microsoft::WRL::MakeAndInitialize<
                             elevated_tracing_service::SystemTracingSession>(
        &bound.session, base::SequencedTaskRunner::GetCurrentDefault(),
        base::MakeRefCounted<elevated_tracing_service::SessionRegistry>()));
    mojo::MessagePipe pipe;
    bound.session->BindServiceForTesting(base::GetCurrentProcId(),
                                         std::move(pipe.handle1));
    bound.service.Bind(mojo::PendingRemote<
                       elevated_tracing_service::mojom::ElevatedTracingService>(
        std::move(pipe.handle0), /*version=*/0));
    bound.service.set_disconnect_handler(
        bound.service_disconnected.GetCallback());
    bound.service->BindTracedProcess(
        bound.traced_process.BindNewPipeAndPassReceiver());
    bound.traced_process.set_disconnect_handler(
        bound.traced_process_disconnected.GetCallback());
    return bound;
  }

 private:
  base::test::TracingEnvironment tracing_environment_;
};

// Tests that releasing the COM session tears down the Mojo service receiver and
// resets the TracedProcess receiver bound by this session.
TEST_F(SystemTracingSessionBindTracedProcessTest,
       BindTracedProcessAndTearDownDisconnects) {
  BoundSession first = MakeBoundSession();
  first.service.FlushForTesting();
  EXPECT_TRUE(first.service.is_connected());
  EXPECT_TRUE(first.traced_process.is_connected());

  first.session.Reset();
  EXPECT_TRUE(first.service_disconnected.Wait());
  EXPECT_TRUE(first.traced_process_disconnected.Wait());
}

// Tests immediate handoff: releasing `prev` and immediately creating `next` on
// the shared task runner disconnects `prev` without disturbing `next`.
TEST_F(SystemTracingSessionBindTracedProcessTest,
       ImmediateHandoffPreservesNewTracedProcess) {
  BoundSession prev = MakeBoundSession();
  prev.service.FlushForTesting();
  EXPECT_TRUE(prev.traced_process.is_connected());

  prev.session.Reset();
  BoundSession next = MakeBoundSession();

  EXPECT_TRUE(prev.service_disconnected.Wait());
  EXPECT_TRUE(prev.traced_process_disconnected.Wait());
  next.service.FlushForTesting();
  next.traced_process.FlushForTesting();
  EXPECT_TRUE(next.service.is_connected());
  EXPECT_TRUE(next.traced_process.is_connected());

  next.session.Reset();
  EXPECT_TRUE(next.service_disconnected.Wait());
  EXPECT_TRUE(next.traced_process_disconnected.Wait());
}

// Tests out-of-order teardown (simulating `OnClientTerminated()` clearing
// `SessionRegistry` before a stale COM reference drops): destroying `stale`
// after `replacement` has bound `TracedProcess` must not clobber `replacement`.
TEST_F(SystemTracingSessionBindTracedProcessTest,
       OutOfOrderTeardownDoesNotClobberReplacement) {
  BoundSession stale = MakeBoundSession();
  stale.service.FlushForTesting();
  EXPECT_TRUE(stale.traced_process.is_connected());

  BoundSession replacement = MakeBoundSession();
  EXPECT_TRUE(stale.traced_process_disconnected.Wait());

  stale.session.Reset();
  EXPECT_TRUE(stale.service_disconnected.Wait());

  replacement.service.FlushForTesting();
  replacement.traced_process.FlushForTesting();
  EXPECT_TRUE(replacement.service.is_connected());
  EXPECT_TRUE(replacement.traced_process.is_connected());

  replacement.session.Reset();
  EXPECT_TRUE(replacement.service_disconnected.Wait());
  EXPECT_TRUE(replacement.traced_process_disconnected.Wait());
}

// Tests that owner IDs remain strictly monotonic across clean session exits:
// A -> B (clean exit) -> C -> delayed teardown of stale A must not clobber C's
// active TracedProcess receiver.
TEST_F(SystemTracingSessionBindTracedProcessTest,
       DelayedStaleTeardownAfterCleanExitDoesNotClobberNewerSession) {
  BoundSession session_a = MakeBoundSession();
  session_a.service.FlushForTesting();
  EXPECT_TRUE(session_a.traced_process.is_connected());

  BoundSession session_b = MakeBoundSession();
  EXPECT_TRUE(session_a.traced_process_disconnected.Wait());

  session_b.session.Reset();
  EXPECT_TRUE(session_b.service_disconnected.Wait());
  EXPECT_TRUE(session_b.traced_process_disconnected.Wait());

  BoundSession session_c = MakeBoundSession();
  session_c.service.FlushForTesting();
  EXPECT_TRUE(session_c.traced_process.is_connected());

  session_a.session.Reset();
  EXPECT_TRUE(session_a.service_disconnected.Wait());

  session_c.service.FlushForTesting();
  session_c.traced_process.FlushForTesting();
  EXPECT_TRUE(session_c.service.is_connected());
  EXPECT_TRUE(session_c.traced_process.is_connected());

  session_c.session.Reset();
  EXPECT_TRUE(session_c.service_disconnected.Wait());
  EXPECT_TRUE(session_c.traced_process_disconnected.Wait());
}
