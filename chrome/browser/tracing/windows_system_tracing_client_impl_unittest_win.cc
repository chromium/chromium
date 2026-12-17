// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <array>
#include <optional>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/process/process.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/threading/sequence_bound.h"
#include "base/win/win_util.h"
#include "chrome/browser/tracing/windows_system_tracing_client_impl_win.h"
#include "chrome/windows_services/elevated_tracing_service/public/mojom/elevated_tracing_service.mojom.h"
#include "chrome/windows_services/elevated_tracing_service/tracing_service_idl.h"
#include "mojo/core/embedder/scoped_ipc_support.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/system/message_pipe.h"
#include "services/tracing/public/mojom/traced_process.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using ::testing::_;
using ::testing::Return;
using ::testing::StrictMock;

namespace {

constexpr CLSID kTestClsid = {0xfe929514,
                              0xe621,
                              0x4a08,
                              {0x95, 0x7b, 0x04, 0xa7, 0x38, 0x32, 0x03, 0x78}};
constexpr base::ProcessId kTestPid = 1234;

class MockSystemTraceSession : public ISystemTraceSession {
 public:
  MOCK_METHOD(HRESULT,
              AcceptInvitation,
              (UINT32 endpoint_handle, DWORD* pid),
              (override, Calltype(STDMETHODCALLTYPE)));
  MOCK_METHOD(HRESULT,
              QueryInterface,
              (REFIID riid, void** ppvObject),
              (override, Calltype(STDMETHODCALLTYPE)));
  ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_count_; }
  ULONG STDMETHODCALLTYPE Release() override { return --ref_count_; }

  ULONG ref_count() const { return ref_count_; }

 private:
  ULONG ref_count_ = 0;
};

struct FakeService final
    : public elevated_tracing_service::mojom::ElevatedTracingService {
  void Bind(mojo::ScopedMessagePipeHandle pipe) {
    rx.Bind(mojo::PendingReceiver<
            elevated_tracing_service::mojom::ElevatedTracingService>(
        std::move(pipe)));
    if (on_disconnect) {
      rx.set_disconnect_handler(std::move(on_disconnect));
    }
  }

  void BindTracedProcess(
      mojo::PendingReceiver<tracing::mojom::TracedProcess> receiver) override {
    ++bind_count;
    traced_process_receiver = std::move(receiver);
    if (on_bind) {
      std::move(on_bind).Run();
    }
  }

  int bind_count = 0;
  base::OnceClosure on_bind;
  base::OnceClosure on_disconnect;
  mojo::PendingReceiver<tracing::mojom::TracedProcess> traced_process_receiver;
  mojo::Receiver<elevated_tracing_service::mojom::ElevatedTracingService> rx{
      this};
};

struct FakeHostState {
  raw_ptr<FakeService> service = nullptr;
  base::ProcessId pid = kTestPid;
  std::optional<HRESULT> failure_hr;
  int launch_count = 0;
  int reset_count = 0;
  base::OnceClosure on_reset;
  base::OnceClosure on_destroy;
  base::WeakPtrFactory<FakeHostState> weak_factory{this};
};

class FakeHost final : public WindowsSystemTracingClientImpl::Host {
 public:
  explicit FakeHost(base::WeakPtr<FakeHostState> state)
      : Host(kTestClsid, IID_ISystemTraceSession), state_(std::move(state)) {}

  ~FakeHost() override {
    if (state_ && state_->on_destroy) {
      std::move(state_->on_destroy).Run();
    }
  }

  base::expected<WindowsSystemTracingClientImpl::ServiceState, HRESULT>
  LaunchService() override {
    if (!state_) {
      return base::unexpected(E_ABORT);
    }
    ++state_->launch_count;
    if (state_->failure_hr.has_value()) {
      return base::unexpected(*state_->failure_hr);
    }
    CHECK(state_->service);
    mojo::MessagePipe pipe;
    state_->service->Bind(std::move(pipe.handle1));
    return base::ok(WindowsSystemTracingClientImpl::ServiceState(
        state_->pid, std::move(pipe.handle0)));
  }

  void ResetSession() override {
    if (!state_) {
      return;
    }
    ++state_->reset_count;
    if (state_->on_reset) {
      std::move(state_->on_reset).Run();
    }
  }

 private:
  base::WeakPtr<FakeHostState> state_;
};

base::SequenceBound<WindowsSystemTracingClientImpl::Host> MakeFakeHost(
    FakeHostState& state) {
  return base::SequenceBound<FakeHost>(
      base::SequencedTaskRunner::GetCurrentDefault(),
      state.weak_factory.GetWeakPtr());
}

}  // namespace

class WindowsSystemTracingClientImplTest : public ::testing::Test {
 protected:
  WindowsSystemTracingClientImplTest() = default;

 private:
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::MainThreadType::IO};
  mojo::core::ScopedIPCSupport ipc_support_{
      task_environment_.GetMainThreadTaskRunner(),
      mojo::core::ScopedIPCSupport::ShutdownPolicy::FAST};
};

// Tests that the host sends a valid channel handle to the service on success
// and drops its COM reference on ResetSession().
TEST_F(WindowsSystemTracingClientImplTest, InviteSucceeds) {
  base::HistogramTester histogram_tester;
  StrictMock<MockSystemTraceSession> session;

  // Configure a mock tracing session that will return the current process's PID
  // and capture the handle value for the channel on which the invitation will
  // be sent.
  UINT32 handle_val = 0;
  EXPECT_CALL(session, AcceptInvitation(_, _))
      .WillOnce([&handle_val](UINT32 val, DWORD* pid) {
        handle_val = val;
        *pid = ::GetCurrentProcessId();
        return S_OK;
      });

  WindowsSystemTracingClientImpl::Host host(kTestClsid,
                                            IID_ISystemTraceSession);

  ASSERT_OK_AND_ASSIGN(
      (auto [pid, message_pipe_handle]),
      host.Invite(Microsoft::WRL::ComPtr<ISystemTraceSession>(&session)));
  // The host should return the pid of the current process.
  ASSERT_EQ(pid, base::Process::Current().Pid());
  // The host should return a valid message pipe handle.
  ASSERT_TRUE(message_pipe_handle.is_valid());
  // The host should have held a reference to the service.
  ASSERT_EQ(session.ref_count(), 1U);
  // The host should have recorded success in the proper histogram.
  histogram_tester.ExpectUniqueSample(
      "Tracing.ElevatedTracingService.LaunchResult.AcceptInvitation", S_OK, 1);

  // The host should have given the service a valid handle.
  ASSERT_NE(handle_val, 0u);

  // Resetting the session should drop the host's COM reference.
  host.ResetSession();
  EXPECT_EQ(session.ref_count(), 0U);
}

// Tests that the host properly handles the case where the service reports a
// failure from `AcceptInvitation()`.
TEST_F(WindowsSystemTracingClientImplTest, AcceptFails) {
  base::HistogramTester histogram_tester;
  StrictMock<MockSystemTraceSession> session;

  EXPECT_CALL(session, AcceptInvitation(_, _)).WillOnce(Return(E_FAIL));

  WindowsSystemTracingClientImpl::Host host(kTestClsid,
                                            IID_ISystemTraceSession);

  auto service_state =
      host.Invite(Microsoft::WRL::ComPtr<ISystemTraceSession>(&session));
  ASSERT_FALSE(service_state.has_value());
  ASSERT_EQ(service_state.error(), E_FAIL);
  ASSERT_EQ(session.ref_count(), 0U);
  // The host should have recorded failure in the proper histogram.
  histogram_tester.ExpectUniqueSample(
      "Tracing.ElevatedTracingService.LaunchResult.AcceptInvitation", E_FAIL,
      1);
}

// Tests immediate Mojo pipelining of BindTracedProcess before launch completes
// and teardown when the last scoped_refptr drops.
TEST_F(WindowsSystemTracingClientImplTest,
       PipelinesBindTracedProcessAndTearsDownOnLastRelease) {
  FakeService fake_service;
  base::test::TestFuture<void> bound;
  fake_service.on_bind = bound.GetCallback();
  base::test::TestFuture<void> service_disconnected;
  fake_service.on_disconnect = service_disconnected.GetCallback();

  FakeHostState host_state;
  host_state.service = &fake_service;
  base::test::TestFuture<void> host_destroyed;
  host_state.on_destroy = host_destroyed.GetCallback();

  auto host_override = WindowsSystemTracingClientImpl::SetHostFactoryForTesting(
      base::BindLambdaForTesting([&] { return MakeFakeHost(host_state); }));

  scoped_refptr<WindowsSystemTracingClient> client =
      WindowsSystemTracingClient::GetInstance();
  // Launch is still queued on the host sequence.
  EXPECT_EQ(host_state.launch_count, 0);
  EXPECT_EQ(client->GetLaunchResult(), std::nullopt);

  // Pipeline a Mojo call before COM launch finishes.
  mojo::PendingRemote<tracing::mojom::TracedProcess> traced_process;
  client->GetService().BindTracedProcess(
      traced_process.InitWithNewPipeAndPassReceiver());

  base::test::TestFuture<WindowsSystemTracingClient::LaunchResult> launched;
  auto launch_sub = client->WaitForLaunch(launched.GetCallback());

  EXPECT_THAT(launched.Take(), base::test::ValueIs(kTestPid));
  EXPECT_EQ(host_state.launch_count, 1);
  EXPECT_TRUE(bound.Wait());
  EXPECT_EQ(fake_service.bind_count, 1);
  EXPECT_TRUE(fake_service.traced_process_receiver.is_valid());
  EXPECT_THAT(client->GetLaunchResult(),
              ::testing::Optional(base::test::ValueIs(kTestPid)));
  EXPECT_FALSE(host_destroyed.IsReady());

  client.reset();
  EXPECT_TRUE(host_destroyed.Wait());
  EXPECT_TRUE(service_disconnected.Wait());
}

// Tests that GetInstance() shares a live/connecting generation across callers,
// delivers WaitForLaunch asynchronously after launch, and starts a new
// generation once the last reference drops.
TEST_F(WindowsSystemTracingClientImplTest,
       GetInstanceSharesGenerationAndWaitForLaunchIsAlwaysAsync) {
  FakeService service1;
  FakeService service2;
  std::array<FakeHostState, 2> states;
  states[0].service = &service1;
  states[0].pid = kTestPid;
  states[1].service = &service2;
  states[1].pid = kTestPid + 1;
  size_t created = 0;

  auto host_override = WindowsSystemTracingClientImpl::SetHostFactoryForTesting(
      base::BindLambdaForTesting([&] {
        CHECK_LT(created, states.size());
        return MakeFakeHost(states[created++]);
      }));

  scoped_refptr<WindowsSystemTracingClient> client1 =
      WindowsSystemTracingClient::GetInstance();
  scoped_refptr<WindowsSystemTracingClient> client2 =
      WindowsSystemTracingClient::GetInstance();
  EXPECT_EQ(client1.get(), client2.get());
  EXPECT_EQ(created, 1u);

  base::test::TestFuture<WindowsSystemTracingClient::LaunchResult> launched1;
  auto sub1 = client1->WaitForLaunch(launched1.GetCallback());
  EXPECT_THAT(launched1.Take(), base::test::ValueIs(kTestPid));

  // A third caller reuses the already-connected client and immediately sees the
  // cached launch result.
  scoped_refptr<WindowsSystemTracingClient> client3 =
      WindowsSystemTracingClient::GetInstance();
  EXPECT_EQ(client3.get(), client1.get());
  EXPECT_EQ(created, 1u);
  EXPECT_THAT(client3->GetLaunchResult(),
              ::testing::Optional(base::test::ValueIs(kTestPid)));

  // WaitForLaunch on an already-launched client must not run synchronously.
  bool ran_sync = false;
  base::test::TestFuture<WindowsSystemTracingClient::LaunchResult> launched3;
  auto sub3 = client3->WaitForLaunch(base::BindLambdaForTesting(
      [&](WindowsSystemTracingClient::LaunchResult result) {
        ran_sync = true;
        launched3.SetValue(result);
      }));
  EXPECT_FALSE(ran_sync);
  EXPECT_THAT(launched3.Take(), base::test::ValueIs(kTestPid));

  // Dropping all references tears down generation 1; next GetInstance() starts
  // generation 2.
  sub1 = {};
  sub3 = {};
  client1.reset();
  client2.reset();
  client3.reset();

  scoped_refptr<WindowsSystemTracingClient> client4 =
      WindowsSystemTracingClient::GetInstance();
  EXPECT_EQ(created, 2u);
  base::test::TestFuture<WindowsSystemTracingClient::LaunchResult> launched4;
  auto sub4 = client4->WaitForLaunch(launched4.GetCallback());
  EXPECT_THAT(launched4.Take(), base::test::ValueIs(kTestPid + 1));
}

// Tests that destroying a WaitForLaunch subscription cancels both pending and
// already-launched notifications.
TEST_F(WindowsSystemTracingClientImplTest, WaitForLaunchSubscriptionCancels) {
  FakeService service;
  FakeHostState host_state;
  host_state.service = &service;
  auto host_override = WindowsSystemTracingClientImpl::SetHostFactoryForTesting(
      base::BindLambdaForTesting([&] { return MakeFakeHost(host_state); }));

  scoped_refptr<WindowsSystemTracingClient> client =
      WindowsSystemTracingClient::GetInstance();

  StrictMock<base::MockCallback<WindowsSystemTracingClient::LaunchCallback>>
      canceled_pending;
  auto sub1 = client->WaitForLaunch(canceled_pending.Get());
  sub1 = {};

  base::test::TestFuture<WindowsSystemTracingClient::LaunchResult> launched;
  auto launched_sub = client->WaitForLaunch(launched.GetCallback());
  EXPECT_THAT(launched.Take(), base::test::ValueIs(kTestPid));

  StrictMock<base::MockCallback<WindowsSystemTracingClient::LaunchCallback>>
      canceled_after_launch;
  auto sub2 = client->WaitForLaunch(canceled_after_launch.Get());
  sub2 = {};

  // Flush the posted notification task by awaiting a subsequent subscription.
  base::test::TestFuture<WindowsSystemTracingClient::LaunchResult> flush_future;
  auto sub3 = client->WaitForLaunch(flush_future.GetCallback());
  EXPECT_THAT(flush_future.Take(), base::test::ValueIs(kTestPid));
}

// Tests that launch failure records `GetLaunchResult()` BEFORE pipe 0 closes so
// pipelined child-pipe disconnect handlers observe the error, clears
// `GetInstance()` for fresh callers, and keeps `GetService()` safely callable.
TEST_F(WindowsSystemTracingClientImplTest,
       LaunchFailureRecordsErrorBeforePipeCloseAndClearsInstance) {
  FakeService second_service;
  std::array<FakeHostState, 2> states;
  states[0].failure_hr = REGDB_E_CLASSNOTREG;
  states[1].service = &second_service;
  size_t created = 0;

  auto host_override = WindowsSystemTracingClientImpl::SetHostFactoryForTesting(
      base::BindLambdaForTesting([&] {
        CHECK_LT(created, states.size());
        return MakeFakeHost(states[created++]);
      }));

  scoped_refptr<WindowsSystemTracingClient> stale_client =
      WindowsSystemTracingClient::GetInstance();
  ASSERT_EQ(created, 1u);

  // Pipeline a child pipe and verify `GetLaunchResult()` is already populated
  // when its disconnect handler fires due to launch failure.
  mojo::Remote<tracing::mojom::TracedProcess> traced_process;
  stale_client->GetService().BindTracedProcess(
      traced_process.BindNewPipeAndPassReceiver());
  base::test::TestFuture<
      std::optional<WindowsSystemTracingClient::LaunchResult>>
      result_at_child_disconnect;
  traced_process.set_disconnect_handler(base::BindLambdaForTesting([&] {
    result_at_child_disconnect.SetValue(stale_client->GetLaunchResult());
  }));

  base::test::TestFuture<WindowsSystemTracingClient::LaunchResult> launch_res;
  auto launch_sub = stale_client->WaitForLaunch(launch_res.GetCallback());

  EXPECT_THAT(launch_res.Take(), base::test::ErrorIs(REGDB_E_CLASSNOTREG));
  EXPECT_THAT(result_at_child_disconnect.Take(),
              ::testing::Optional(base::test::ErrorIs(REGDB_E_CLASSNOTREG)));
  EXPECT_THAT(stale_client->GetLaunchResult(),
              ::testing::Optional(base::test::ErrorIs(REGDB_E_CLASSNOTREG)));
  EXPECT_EQ(states[0].reset_count, 0);

  // Calling `GetService()` after failure remains safe and closes passed
  // receivers.
  mojo::Remote<tracing::mojom::TracedProcess> post_failure_pipe;
  stale_client->GetService().BindTracedProcess(
      post_failure_pipe.BindNewPipeAndPassReceiver());
  base::test::TestFuture<void> post_failure_disconnected;
  post_failure_pipe.set_disconnect_handler(
      post_failure_disconnected.GetCallback());
  EXPECT_TRUE(post_failure_disconnected.Wait());

  // `GetInstance()` starts a fresh generation even while `stale_client` lives.
  scoped_refptr<WindowsSystemTracingClient> fresh_client =
      WindowsSystemTracingClient::GetInstance();
  EXPECT_NE(fresh_client.get(), stale_client.get());
  ASSERT_EQ(created, 2u);
  base::test::TestFuture<WindowsSystemTracingClient::LaunchResult> fresh_launch;
  auto fresh_sub = fresh_client->WaitForLaunch(fresh_launch.GetCallback());
  EXPECT_THAT(fresh_launch.Take(), base::test::ValueIs(kTestPid));

  // Dropping `stale_client` must not affect `fresh_client`.
  launch_sub = {};
  stale_client.reset();
  EXPECT_EQ(WindowsSystemTracingClient::GetInstance().get(),
            fresh_client.get());
  EXPECT_EQ(states[1].reset_count, 0);
}

// Tests that an unexpected post-connect disconnect resets the COM session,
// leaves `GetLaunchResult()` holding the original PID, clears `GetInstance()`,
// and keeps `GetService()` safely callable.
TEST_F(WindowsSystemTracingClientImplTest,
       UnexpectedDisconnectResetsClearsInstanceAndKeepsServiceCallable) {
  FakeService first_service;
  FakeService second_service;
  std::array<FakeHostState, 2> states;
  states[0].service = &first_service;
  states[1].service = &second_service;
  size_t created = 0;

  auto host_override = WindowsSystemTracingClientImpl::SetHostFactoryForTesting(
      base::BindLambdaForTesting([&] {
        CHECK_LT(created, states.size());
        return MakeFakeHost(states[created++]);
      }));

  scoped_refptr<WindowsSystemTracingClient> stale_client =
      WindowsSystemTracingClient::GetInstance();
  base::test::TestFuture<WindowsSystemTracingClient::LaunchResult> launched;
  auto launch_sub = stale_client->WaitForLaunch(launched.GetCallback());
  ASSERT_THAT(launched.Take(), base::test::ValueIs(kTestPid));

  base::test::TestFuture<void> reset_called;
  states[0].on_reset = reset_called.GetCallback();

  // Simulate service crash.
  first_service.rx.reset();
  EXPECT_TRUE(reset_called.Wait());
  EXPECT_EQ(states[0].reset_count, 1);
  EXPECT_THAT(stale_client->GetLaunchResult(),
              ::testing::Optional(base::test::ValueIs(kTestPid)));

  // `GetService()` remains safely callable on the disconnected client.
  mojo::Remote<tracing::mojom::TracedProcess> dead_pipe;
  stale_client->GetService().BindTracedProcess(
      dead_pipe.BindNewPipeAndPassReceiver());
  base::test::TestFuture<void> dead_pipe_closed;
  dead_pipe.set_disconnect_handler(dead_pipe_closed.GetCallback());
  EXPECT_TRUE(dead_pipe_closed.Wait());

  // Reconnect while `stale_client` is still alive.
  scoped_refptr<WindowsSystemTracingClient> active_client =
      WindowsSystemTracingClient::GetInstance();
  EXPECT_NE(active_client.get(), stale_client.get());
  ASSERT_EQ(created, 2u);
  base::test::TestFuture<WindowsSystemTracingClient::LaunchResult> active_res;
  auto active_sub = active_client->WaitForLaunch(active_res.GetCallback());
  EXPECT_THAT(active_res.Take(), base::test::ValueIs(kTestPid));

  launch_sub = {};
  stale_client.reset();
  EXPECT_EQ(WindowsSystemTracingClient::GetInstance().get(),
            active_client.get());
  EXPECT_EQ(states[1].reset_count, 0);
}

// Tests reentrant release of the last client reference and cancellation of a
// sibling subscription from inside launch callbacks, exercising both the
// launch-success path (`std::nullopt`) and the launch-failure path
// (`E_ACCESSDENIED`).
TEST_F(WindowsSystemTracingClientImplTest,
       ReentrantReleaseAndSiblingCancelInCallbacks) {
  // Run once for a successful launch (where `g_instance` is still active during
  // callback dispatch) and once for a failed launch (where `g_instance` was
  // cleared before dispatch).
  for (std::optional<HRESULT> failure_hr :
       {std::optional<HRESULT>(std::nullopt),
        std::optional<HRESULT>(E_ACCESSDENIED)}) {
    FakeService service;
    FakeHostState host_state;
    host_state.service = &service;
    host_state.failure_hr = failure_hr;
    base::test::TestFuture<void> host_destroyed;
    host_state.on_destroy = host_destroyed.GetCallback();

    auto host_override =
        WindowsSystemTracingClientImpl::SetHostFactoryForTesting(
            base::BindLambdaForTesting(
                [&] { return MakeFakeHost(host_state); }));

    scoped_refptr<WindowsSystemTracingClient> client =
        WindowsSystemTracingClient::GetInstance();

    StrictMock<base::MockCallback<WindowsSystemTracingClient::LaunchCallback>>
        cb2;
    base::CallbackListSubscription sub1;
    base::CallbackListSubscription sub2;
    sub1 = client->WaitForLaunch(base::BindLambdaForTesting(
        [&](WindowsSystemTracingClient::LaunchResult result) {
          if (failure_hr.has_value()) {
            EXPECT_THAT(result, base::test::ErrorIs(*failure_hr));
          } else {
            EXPECT_THAT(result, base::test::ValueIs(kTestPid));
          }
          sub2 = {};
          client.reset();
        }));
    sub2 = client->WaitForLaunch(cb2.Get());

    EXPECT_TRUE(host_destroyed.Wait());
  }
}
