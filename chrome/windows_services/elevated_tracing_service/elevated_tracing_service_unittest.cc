// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <objbase.h>

#include <windows.h>

#include <shlobj.h>
#include <wrl/client.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

#include "base/base_switches.h"
#include "base/command_line.h"
#include "base/containers/span.h"
#include "base/process/process.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/multiprocess_test.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/test/test_timeouts.h"
#include "base/types/expected.h"
#include "base/win/elevation_util.h"
#include "base/win/scoped_com_initializer.h"
#include "base/win/win_util.h"
#include "base/win/windows_handle_util.h"
#include "chrome/windows_services/elevated_tracing_service/public/mojom/elevated_tracing_service.mojom.h"
#include "chrome/windows_services/elevated_tracing_service/system_tracing_session.h"
#include "chrome/windows_services/elevated_tracing_service/tracing_service_idl.h"
#include "chrome/windows_services/elevated_tracing_service/with_child_test.h"
#include "chrome/windows_services/service_program/test_support/scoped_medium_integrity.h"
#include "chrome/windows_services/service_program/test_support/service_environment.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/platform/named_platform_channel.h"
#include "mojo/public/cpp/platform/platform_channel.h"
#include "mojo/public/cpp/platform/platform_handle.h"
#include "mojo/public/cpp/system/invitation.h"
#include "mojo/public/cpp/system/message_pipe.h"
#include "services/tracing/public/mojom/traced_process.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "testing/multiprocess_func_list.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"

namespace {

void TestGetServiceProcessHandle() {
  Microsoft::WRL::ComPtr<IUnknown> unknown;
  ASSERT_HRESULT_SUCCEEDED(::CoCreateInstance(
      elevated_tracing_service::kTestSystemTracingSessionClsid, nullptr,
      CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&unknown)));

  Microsoft::WRL::ComPtr<ISystemTraceSession> trace_session;
  ASSERT_HRESULT_SUCCEEDED(unknown.As(&trace_session));
  unknown.Reset();

  ASSERT_HRESULT_SUCCEEDED(::CoSetProxyBlanket(
      trace_session.Get(), RPC_C_AUTHN_DEFAULT, RPC_C_AUTHZ_DEFAULT,
      COLE_DEFAULT_PRINCIPAL, RPC_C_AUTHN_LEVEL_PKT_PRIVACY,
      RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_DYNAMIC_CLOAKING));

  mojo::PlatformChannel channel;
  mojo::OutgoingInvitation invitation;
  invitation.set_extra_flags(MOJO_SEND_INVITATION_FLAG_ELEVATED);
  mojo::ScopedMessagePipeHandle pipe = invitation.AttachMessagePipe(/*name=*/0);

  auto remote_endpoint = channel.TakeRemoteEndpoint();
  DWORD pid = base::kNullProcessId;
  ASSERT_HRESULT_SUCCEEDED(trace_session->AcceptInvitation(
      base::win::HandleToUint32(
          remote_endpoint.platform_handle().GetHandle().get()),
      &pid));
  ASSERT_NE(pid, base::kNullProcessId);

  mojo::OutgoingInvitation::Send(std::move(invitation),
                                 /*target_process=*/base::kNullProcessHandle,
                                 channel.TakeLocalEndpoint());

  // Bind ElevatedTracingService on pipe 0 and exercise BindTracedProcess().
  mojo::Remote<elevated_tracing_service::mojom::ElevatedTracingService> service(
      mojo::PendingRemote<
          elevated_tracing_service::mojom::ElevatedTracingService>(
          std::move(pipe), /*version=*/0));
  base::test::TestFuture<void> service_disconnected;
  service.set_disconnect_handler(service_disconnected.GetCallback());

  mojo::Remote<tracing::mojom::TracedProcess> traced_process;
  service->BindTracedProcess(traced_process.BindNewPipeAndPassReceiver());
  base::test::TestFuture<void> traced_process_disconnected;
  traced_process.set_disconnect_handler(
      traced_process_disconnected.GetCallback());

  service.FlushForTesting();
  EXPECT_TRUE(service.is_connected());
  EXPECT_TRUE(traced_process.is_connected());

  // Releasing `trace_session` will trigger teardown and disconnect both pipes.
  trace_session.Reset();
  EXPECT_TRUE(service_disconnected.Wait());
  EXPECT_TRUE(traced_process_disconnected.Wait());
}

// Tests that AcceptInvitation refuses a second invitation from a client.
void TestOnlyOneInvitation() {
  // Create a session and activate it by sending an invitation.
  Microsoft::WRL::ComPtr<IUnknown> unknown;
  ASSERT_HRESULT_SUCCEEDED(::CoCreateInstance(
      elevated_tracing_service::kTestSystemTracingSessionClsid, nullptr,
      CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&unknown)));

  Microsoft::WRL::ComPtr<ISystemTraceSession> trace_session;
  ASSERT_HRESULT_SUCCEEDED(unknown.As(&trace_session));
  unknown.Reset();

  ASSERT_HRESULT_SUCCEEDED(::CoSetProxyBlanket(
      trace_session.Get(), RPC_C_AUTHN_DEFAULT, RPC_C_AUTHZ_DEFAULT,
      COLE_DEFAULT_PRINCIPAL, RPC_C_AUTHN_LEVEL_PKT_PRIVACY,
      RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_DYNAMIC_CLOAKING));

  mojo::ScopedMessagePipeHandle pipe;
  {
    mojo::PlatformChannel channel;
    mojo::OutgoingInvitation invitation;
    invitation.set_extra_flags(MOJO_SEND_INVITATION_FLAG_ELEVATED);
    pipe = invitation.AttachMessagePipe(/*name=*/0);

    auto remote_endpoint = channel.TakeRemoteEndpoint();
    DWORD pid = base::kNullProcessId;
    ASSERT_HRESULT_SUCCEEDED(trace_session->AcceptInvitation(
        base::win::HandleToUint32(
            remote_endpoint.platform_handle().GetHandle().get()),
        &pid));
    ASSERT_NE(pid, base::kNullProcessId);

    mojo::OutgoingInvitation::Send(std::move(invitation),
                                   /*target_process=*/base::kNullProcessHandle,
                                   channel.TakeLocalEndpoint());
  }

  {
    mojo::PlatformChannel channel;
    mojo::OutgoingInvitation invitation;
    invitation.set_extra_flags(MOJO_SEND_INVITATION_FLAG_ELEVATED);
    mojo::ScopedMessagePipeHandle pipe2 =
        invitation.AttachMessagePipe(/*name=*/0);

    auto remote_endpoint = channel.TakeRemoteEndpoint();
    DWORD pid = base::kNullProcessId;
    ASSERT_EQ(trace_session->AcceptInvitation(
                  base::win::HandleToUint32(
                      remote_endpoint.platform_handle().GetHandle().get()),
                  &pid),
              kErrorSessionAlreadyActive);
  }
}

// Tests that a second session is refused at activation time both before and
// after the first session is activated.
void TestOnlyOneSession() {
  // Create a session.
  Microsoft::WRL::ComPtr<IUnknown> unknown;
  ASSERT_HRESULT_SUCCEEDED(::CoCreateInstance(
      elevated_tracing_service::kTestSystemTracingSessionClsid, nullptr,
      CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&unknown)));

  Microsoft::WRL::ComPtr<ISystemTraceSession> trace_session;
  ASSERT_HRESULT_SUCCEEDED(unknown.As(&trace_session));
  unknown.Reset();

  // A second client is refused even before the first session calls
  // AcceptInvitation().
  ASSERT_EQ(::CoCreateInstance(
                elevated_tracing_service::kTestSystemTracingSessionClsid,
                nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&unknown)),
            kErrorSessionInProgress);

  ASSERT_HRESULT_SUCCEEDED(::CoSetProxyBlanket(
      trace_session.Get(), RPC_C_AUTHN_DEFAULT, RPC_C_AUTHZ_DEFAULT,
      COLE_DEFAULT_PRINCIPAL, RPC_C_AUTHN_LEVEL_PKT_PRIVACY,
      RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_DYNAMIC_CLOAKING));

  mojo::ScopedMessagePipeHandle pipe;
  {
    mojo::PlatformChannel channel;
    mojo::OutgoingInvitation invitation;
    invitation.set_extra_flags(MOJO_SEND_INVITATION_FLAG_ELEVATED);
    pipe = invitation.AttachMessagePipe(/*name=*/0);

    auto remote_endpoint = channel.TakeRemoteEndpoint();
    DWORD pid = base::kNullProcessId;
    ASSERT_HRESULT_SUCCEEDED(trace_session->AcceptInvitation(
        base::win::HandleToUint32(
            remote_endpoint.platform_handle().GetHandle().get()),
        &pid));
    ASSERT_NE(pid, base::kNullProcessId);

    mojo::OutgoingInvitation::Send(std::move(invitation),
                                   /*target_process=*/base::kNullProcessHandle,
                                   channel.TakeLocalEndpoint());
  }

  // A second client is still refused while the first session is active.
  ASSERT_EQ(::CoCreateInstance(
                elevated_tracing_service::kTestSystemTracingSessionClsid,
                nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&unknown)),
            kErrorSessionInProgress);
}

void TestInvalidHandle() {
  Microsoft::WRL::ComPtr<IUnknown> unknown;
  ASSERT_HRESULT_SUCCEEDED(::CoCreateInstance(
      elevated_tracing_service::kTestSystemTracingSessionClsid, nullptr,
      CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&unknown)));

  Microsoft::WRL::ComPtr<ISystemTraceSession> trace_session;
  ASSERT_HRESULT_SUCCEEDED(unknown.As(&trace_session));
  unknown.Reset();

  ASSERT_HRESULT_SUCCEEDED(::CoSetProxyBlanket(
      trace_session.Get(), RPC_C_AUTHN_DEFAULT, RPC_C_AUTHZ_DEFAULT,
      COLE_DEFAULT_PRINCIPAL, RPC_C_AUTHN_LEVEL_PKT_PRIVACY,
      RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_DYNAMIC_CLOAKING));

  DWORD pid = base::kNullProcessId;

  // An event is not a pipe.
  base::win::ScopedHandle event(::CreateEvent(nullptr, TRUE, FALSE, nullptr));
  ASSERT_EQ(trace_session->AcceptInvitation(
                base::win::HandleToUint32(event.get()), &pid),
            E_INVALIDARG);
}

MULTIPROCESS_TEST_MAIN(GetServiceProcessHandleInChild) {
  // base::debug::WaitForDebugger(30, /*silent=*/false);

  base::win::ScopedCOMInitializer com_initializer;
  if (!com_initializer.Succeeded()) {
    return 1;
  }

  base::test::SingleThreadTaskEnvironment task_environment;

  TestGetServiceProcessHandle();

  return ::testing::Test::HasFailure() ? 1 : 0;
}

MULTIPROCESS_TEST_MAIN(OnlyOneInvitationInChild) {
  // base::debug::WaitForDebugger(30, /*silent=*/false);

  base::win::ScopedCOMInitializer com_initializer;
  if (!com_initializer.Succeeded()) {
    return 1;
  }

  TestOnlyOneInvitation();

  return ::testing::Test::HasFailure() ? 1 : 0;
}

MULTIPROCESS_TEST_MAIN(InvalidHandleInChild) {
  // base::debug::WaitForDebugger(30, /*silent=*/false);

  base::win::ScopedCOMInitializer com_initializer;
  if (!com_initializer.Succeeded()) {
    return 1;
  }

  TestInvalidHandle();

  return ::testing::Test::HasFailure() ? 1 : 0;
}

MULTIPROCESS_TEST_MAIN(OnlyOneSessionInChild) {
  // base::debug::WaitForDebugger(30, /*silent=*/false);

  base::win::ScopedCOMInitializer com_initializer;
  if (!com_initializer.Succeeded()) {
    return 1;
  }

  TestOnlyOneSession();

  return ::testing::Test::HasFailure() ? 1 : 0;
}

// Relaunches the test process de-elevated; using the multi-process test
// facilitied to run the named function.
base::expected<base::Process, DWORD> RunInChildDeElevated(
    std::string_view function_name) {
  base::CommandLine command_line =
      base::GetMultiProcessTestChildBaseCommandLine();
  command_line.AppendSwitchASCII(switches::kTestChildProcess, function_name);

  return base::win::RunDeElevated(command_line);
}

}  // namespace

// A test harness that installs the tracing service so that tests can call into
// it. The service's log output is redirected to the test process's stderr.
class TracingServiceTest : public elevated_tracing_service::WithChildTest {
 protected:
  static void SetUpTestSuite() {
    if (!::IsUserAnAdmin()) {
      GTEST_SKIP() << "Test requires admin rights";
    }
    service_environment_ = new ServiceEnvironment(
        L"Test Tracing Service",
        FILE_PATH_LITERAL("elevated_tracing_service.exe"),
        base::span_from_ref(
            std::string_view(elevated_tracing_service::switches::
                                 kSystemTracingClsIdForTestingSwitch)),
        elevated_tracing_service::kTestSystemTracingSessionClsid,
        __uuidof(ISystemTraceSession));
    ASSERT_TRUE(service_environment_->is_valid());
  }

  static void TearDownTestSuite() {
    delete std::exchange(service_environment_, nullptr);
  }

  // Returns a handle to the service process if it is running, or an invalid
  // process otherwise.
  base::Process GetRunningService() {
    return service_environment_->GetRunningService();
  }

  // Sends `SERVICE_CONTROL_STOP` to the installed service.
  bool StopService() { return service_environment_->StopService(); }

 private:
  static ServiceEnvironment* service_environment_;
};

// static
ServiceEnvironment* TracingServiceTest::service_environment_ = nullptr;

// Tests calling into the service from the main test process itself after
// dropping to medium integrity level.
TEST_F(TracingServiceTest, GetServiceProcessHandle) {
  base::win::ScopedCOMInitializer com_initializer;
  ASSERT_TRUE(com_initializer.Succeeded());

  ScopedMediumIntegrity medium_integrity;
  ASSERT_TRUE(medium_integrity.Succeeded());

  TestGetServiceProcessHandle();
}

// Tests calling into the service from the main test process itself after
// dropping to medium integrity level.
TEST_F(TracingServiceTest, OnlyOneInvitation) {
  base::win::ScopedCOMInitializer com_initializer;
  ASSERT_TRUE(com_initializer.Succeeded());

  ScopedMediumIntegrity medium_integrity;
  ASSERT_TRUE(medium_integrity.Succeeded());

  TestOnlyOneInvitation();
}

// Tests calling into the service from the main test process itself after
// dropping to medium integrity level.
TEST_F(TracingServiceTest, OnlyOneSession) {
  base::win::ScopedCOMInitializer com_initializer;
  ASSERT_TRUE(com_initializer.Succeeded());

  ScopedMediumIntegrity medium_integrity;
  ASSERT_TRUE(medium_integrity.Succeeded());

  TestOnlyOneSession();
}

// Tests calling into the service from the main test process itself after
// dropping to medium integrity level.
TEST_F(TracingServiceTest, InvalidHandle) {
  base::win::ScopedCOMInitializer com_initializer;
  ASSERT_TRUE(com_initializer.Succeeded());

  ScopedMediumIntegrity medium_integrity;
  ASSERT_TRUE(medium_integrity.Succeeded());

  TestInvalidHandle();
}

// Tests calling into the service from a de-elevated child process. This test is
// skipped if UAC is disabled.
TEST_F(TracingServiceTest, GetServiceProcessHandleInChild) {
  // Pro tip: Add --show-error-dialogs to the test's command line and put
  // base::debug::WaitForDebugger(30, /*silent=*/false); in
  // `GetServiceProcessHandleInChild()` to more easily debug in the child
  // process.
  auto child_or_error = RunInChildDeElevated("GetServiceProcessHandleInChild");

  if (!child_or_error.has_value()) {
    GTEST_SKIP() << "Cannot de-elevate when UAC is disabled.";
  }
  int exit_code;
  ASSERT_TRUE(child_or_error->WaitForExit(&exit_code));
  ASSERT_EQ(exit_code, 0);
}

// Tests calling into the service from a de-elevated child process. This test is
// skipped if UAC is disabled.
TEST_F(TracingServiceTest, OnlyOneInvitationInChild) {
  // Pro tip: Add --show-error-dialogs to the test's command line and put
  // base::debug::WaitForDebugger(30, /*silent=*/false); in
  // `OnlyOneInvitationInChild()` to more easily debug in the child process.
  auto child_or_error = RunInChildDeElevated("OnlyOneInvitationInChild");

  if (!child_or_error.has_value()) {
    GTEST_SKIP() << "Cannot de-elevate when UAC is disabled.";
  }
  int exit_code;
  ASSERT_TRUE(child_or_error->WaitForExit(&exit_code));
  ASSERT_EQ(exit_code, 0);
}

// Tests calling into the service from a de-elevated child process. This test is
// skipped if UAC is disabled.
TEST_F(TracingServiceTest, OnlyOneSessionInChild) {
  // Pro tip: Add --show-error-dialogs to the test's command line and put
  // base::debug::WaitForDebugger(30, /*silent=*/false); in
  // `OnlyOneSessionInChild()` to more easily debug in the child process.
  auto child_or_error = RunInChildDeElevated("OnlyOneSessionInChild");

  if (!child_or_error.has_value()) {
    GTEST_SKIP() << "Cannot de-elevate when UAC is disabled.";
  }
  int exit_code;
  ASSERT_TRUE(child_or_error->WaitForExit(&exit_code));
  ASSERT_EQ(exit_code, 0);
}

// Tests calling into the service from a de-elevated child process. This test is
// skipped if UAC is disabled.
TEST_F(TracingServiceTest, InvalidHandleInChild) {
  // Pro tip: Add --show-error-dialogs to the test's command line and put
  // base::debug::WaitForDebugger(30, /*silent=*/false); in
  // `InvalidHandleInChild()` to more easily debug in the child process.
  auto child_or_error = RunInChildDeElevated("InvalidHandleInChild");

  if (!child_or_error.has_value()) {
    GTEST_SKIP() << "Cannot de-elevate when UAC is disabled.";
  }
  int exit_code;
  ASSERT_TRUE(child_or_error->WaitForExit(&exit_code));
  ASSERT_EQ(exit_code, 0);
}

MULTIPROCESS_TEST_MAIN(ConnectToServiceAndTerminateInChild) {
  base::win::ScopedCOMInitializer com_initializer;
  if (!com_initializer.Succeeded()) {
    return 1;
  }

  // Create a session and activate it by sending an invitation.
  Microsoft::WRL::ComPtr<IUnknown> unknown;
  CHECK(SUCCEEDED(::CoCreateInstance(
      elevated_tracing_service::kTestSystemTracingSessionClsid, nullptr,
      CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&unknown))));

  Microsoft::WRL::ComPtr<ISystemTraceSession> trace_session;
  CHECK(SUCCEEDED(unknown.As(&trace_session)));
  unknown.Reset();

  CHECK(SUCCEEDED(::CoSetProxyBlanket(
      trace_session.Get(), RPC_C_AUTHN_DEFAULT, RPC_C_AUTHZ_DEFAULT,
      COLE_DEFAULT_PRINCIPAL, RPC_C_AUTHN_LEVEL_PKT_PRIVACY,
      RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_DYNAMIC_CLOAKING)));

  mojo::ScopedMessagePipeHandle pipe;
  {
    mojo::PlatformChannel channel;
    mojo::OutgoingInvitation invitation;
    invitation.set_extra_flags(MOJO_SEND_INVITATION_FLAG_ELEVATED);
    pipe = invitation.AttachMessagePipe(/*name=*/0);

    auto remote_endpoint = channel.TakeRemoteEndpoint();
    DWORD pid = base::kNullProcessId;
    CHECK(SUCCEEDED(trace_session->AcceptInvitation(
        base::win::HandleToUint32(
            remote_endpoint.platform_handle().GetHandle().get()),
        &pid)));
    CHECK_NE(pid, base::kNullProcessId);

    mojo::OutgoingInvitation::Send(std::move(invitation),
                                   /*target_process=*/base::kNullProcessHandle,
                                   channel.TakeLocalEndpoint());
  }

  // A session is now active. Tell the test that the child has started. The test
  // will monitor the service and then release the child.
  elevated_tracing_service::WithChildTest::SignalChildStart();

  // Wait for the test to release the child for termination.
  elevated_tracing_service::WithChildTest::WaitForChildTermination();

  base::Process::TerminateCurrentProcessImmediately(1);
}

// Tests that the service terminates promptly when the child process terminates
// while holding a session.
TEST_F(TracingServiceTest, ServiceTerminatesOnChildTermination) {
  auto child =
      SpawnChildWithEventHandles("ConnectToServiceAndTerminateInChild");
  ASSERT_TRUE(child.IsValid());
  absl::Cleanup child_stopper = [this] { SignalChildTermination(); };

  // Wait for the child to attach to the service.
  WaitForChildStart();

  // Get a handle to the service process.
  auto service_process = GetRunningService();
  ASSERT_TRUE(service_process.IsValid());

  // Tell the child to terminate.
  std::move(child_stopper).Invoke();

  // Wait for the service to terminate.
  ASSERT_EQ(::WaitForSingleObject(
                service_process.Handle(),
                TestTimeouts::action_max_timeout().InMilliseconds()),
            WAIT_OBJECT_0);
}

// Tests that the service terminates promptly on SERVICE_CONTROL_STOP while a
// session is active without waiting for the client to disconnect.
TEST_F(TracingServiceTest, ServiceTerminatesOnControlStop) {
  auto child =
      SpawnChildWithEventHandles("ConnectToServiceAndTerminateInChild");
  ASSERT_TRUE(child.IsValid());
  absl::Cleanup child_stopper = [this] { SignalChildTermination(); };

  // Wait for the child to attach to the service.
  WaitForChildStart();

  // Get a handle to the service process.
  auto service_process = GetRunningService();
  ASSERT_TRUE(service_process.IsValid());

  // Send SERVICE_CONTROL_STOP while the child still holds an active session.
  ASSERT_TRUE(StopService());

  // Wait for the service to terminate promptly.
  ASSERT_EQ(::WaitForSingleObject(
                service_process.Handle(),
                TestTimeouts::action_max_timeout().InMilliseconds()),
            WAIT_OBJECT_0);

  // Confirm the child process is still alive (the service exited due to the
  // stop control, not client termination).
  EXPECT_EQ(::WaitForSingleObject(child.Handle(), 0),
            static_cast<DWORD>(WAIT_TIMEOUT));
}

namespace {

constexpr char kPipeNameSwitch[] = "test-pipe-name";
constexpr char kPipeCreatedEventSwitch[] = "test-pipe-created-event";
constexpr char kPipeConnectedEventSwitch[] = "test-pipe-connected-event";
constexpr char kInvitationAcceptedEventSwitch[] =
    "test-invitation-accepted-event";

HANDLE RawHandleFromSwitch(const base::CommandLine& cmd,
                           std::string_view switch_name) {
  uint32_t handle_val = 0;
  CHECK(base::StringToUint(cmd.GetSwitchValueASCII(switch_name), &handle_val));
  return base::win::Uint32ToHandle(handle_val);
}

}  // namespace

MULTIPROCESS_TEST_MAIN(AcceptMismatchedPipeInvitationInChild) {
  const auto& cmd = *base::CommandLine::ForCurrentProcess();
  std::wstring pipe_name = cmd.GetSwitchValueNative(kPipeNameSwitch);
  CHECK(!pipe_name.empty());

  // Keep raw handles and stay alive until terminated by the parent: the service
  // binds remote_process_ to this process and may invoke DuplicateHandle(...,
  // DUPLICATE_CLOSE_SOURCE) on an arbitrary handle value received from the
  // mismatched pipe client, which could otherwise trip ScopedHandle's handle
  // verifier during destruction.
  HANDLE pipe_created_event = RawHandleFromSwitch(cmd, kPipeCreatedEventSwitch);
  HANDLE pipe_connected_event =
      RawHandleFromSwitch(cmd, kPipeConnectedEventSwitch);
  HANDLE invitation_accepted_event =
      RawHandleFromSwitch(cmd, kInvitationAcceptedEventSwitch);

  base::win::ScopedCOMInitializer com_initializer;
  CHECK(com_initializer.Succeeded());

  HANDLE server_pipe = ::CreateNamedPipeW(
      pipe_name.c_str(),
      PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
      PIPE_TYPE_BYTE | PIPE_READMODE_BYTE, 1, 4096, 4096, 5000, nullptr);
  PCHECK(server_pipe != INVALID_HANDLE_VALUE);

  PCHECK(::SetEvent(pipe_created_event));
  CHECK_EQ(::WaitForSingleObject(
               pipe_connected_event,
               TestTimeouts::action_max_timeout().InMilliseconds()),
           WAIT_OBJECT_0);

  ULONG srv_pid = 0;
  ULONG cli_pid = 0;
  PCHECK(::GetNamedPipeServerProcessId(server_pipe, &srv_pid));
  PCHECK(::GetNamedPipeClientProcessId(server_pipe, &cli_pid));
  CHECK_EQ(srv_pid, ::GetCurrentProcessId());
  CHECK_NE(cli_pid, ::GetCurrentProcessId());

  Microsoft::WRL::ComPtr<IUnknown> unknown;
  CHECK(SUCCEEDED(::CoCreateInstance(
      elevated_tracing_service::kTestSystemTracingSessionClsid, nullptr,
      CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&unknown))));
  Microsoft::WRL::ComPtr<ISystemTraceSession> trace_session;
  CHECK(SUCCEEDED(unknown.As(&trace_session)));
  unknown.Reset();
  CHECK(SUCCEEDED(::CoSetProxyBlanket(
      trace_session.Get(), RPC_C_AUTHN_DEFAULT, RPC_C_AUTHZ_DEFAULT,
      COLE_DEFAULT_PRINCIPAL, RPC_C_AUTHN_LEVEL_PKT_PRIVACY,
      RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_DYNAMIC_CLOAKING)));

  DWORD service_pid = base::kNullProcessId;
  CHECK(SUCCEEDED(trace_session->AcceptInvitation(
      base::win::HandleToUint32(server_pipe), &service_pid)));
  CHECK_NE(service_pid, base::kNullProcessId);

  // Close this process's duplicate of the server end so that when the service
  // tears down the channel on handshake failure, the pipe client observes
  // ERROR_BROKEN_PIPE immediately.
  PCHECK(::CloseHandle(server_pipe));

  PCHECK(::SetEvent(invitation_accepted_event));

  // Keep the COM session alive while the parent tests the Mojo pipe; the parent
  // terminates this child once done.
  ::Sleep(INFINITE);
  return 0;
}

// Regression test for https://crbug.com/585388849: verifies that
// AcceptInvitation binds its Mojo transport's remote process to the
// RPC-authenticated COM caller rather than the named pipe's client PID.
TEST_F(TracingServiceTest, AcceptInvitationBindsPeerToCallerNotPipeClient) {
  std::wstring pipe_name =
      mojo::NamedPlatformChannel::GetPipeNameFromServerName(
          mojo::NamedPlatformChannel::GenerateRandomServerName(),
          mojo::NamedPlatformChannel::PipeNameType::kLocalPipe);

  base::win::ScopedHandle pipe_created_event(
      ::CreateEventW(nullptr, TRUE, FALSE, nullptr));
  base::win::ScopedHandle pipe_connected_event(
      ::CreateEventW(nullptr, TRUE, FALSE, nullptr));
  base::win::ScopedHandle invitation_accepted_event(
      ::CreateEventW(nullptr, TRUE, FALSE, nullptr));
  ASSERT_TRUE(pipe_created_event.is_valid());
  ASSERT_TRUE(pipe_connected_event.is_valid());
  ASSERT_TRUE(invitation_accepted_event.is_valid());

  base::CommandLine child_cmd = base::GetMultiProcessTestChildBaseCommandLine();
  child_cmd.AppendSwitchASCII(switches::kTestChildProcess,
                              "AcceptMismatchedPipeInvitationInChild");
  child_cmd.AppendSwitchNative(kPipeNameSwitch, pipe_name);
  child_cmd.AppendSwitchASCII(kPipeCreatedEventSwitch,
                              base::NumberToString(base::win::HandleToUint32(
                                  pipe_created_event.get())));
  child_cmd.AppendSwitchASCII(kPipeConnectedEventSwitch,
                              base::NumberToString(base::win::HandleToUint32(
                                  pipe_connected_event.get())));
  child_cmd.AppendSwitchASCII(kInvitationAcceptedEventSwitch,
                              base::NumberToString(base::win::HandleToUint32(
                                  invitation_accepted_event.get())));

  base::LaunchOptions launch_options;
  launch_options.handles_to_inherit.push_back(pipe_created_event.get());
  launch_options.handles_to_inherit.push_back(pipe_connected_event.get());
  launch_options.handles_to_inherit.push_back(invitation_accepted_event.get());
  base::Process child = base::LaunchProcess(child_cmd, launch_options);
  ASSERT_TRUE(child.IsValid());
  absl::Cleanup child_stopper = [&] {
    base::Process service_process = GetRunningService();
    EXPECT_TRUE(child.Terminate(/*exit_code=*/0, /*wait=*/true));
    if (service_process.IsValid()) {
      EXPECT_EQ(::WaitForSingleObject(
                    service_process.Handle(),
                    TestTimeouts::action_max_timeout().InMilliseconds()),
                WAIT_OBJECT_0);
    }
  };

  ASSERT_EQ(::WaitForSingleObject(
                pipe_created_event.get(),
                TestTimeouts::action_max_timeout().InMilliseconds()),
            WAIT_OBJECT_0);

  // Connect to the child's pipe as the client end. The child will pass its
  // server end to AcceptInvitation.
  const DWORD kDesiredAccess =
      (FILE_GENERIC_READ | FILE_GENERIC_WRITE) & ~FILE_APPEND_DATA;
  base::win::ScopedHandle client_pipe(::CreateFileW(
      pipe_name.c_str(), kDesiredAccess, 0, nullptr, OPEN_EXISTING,
      SECURITY_SQOS_PRESENT | SECURITY_ANONYMOUS | FILE_FLAG_OVERLAPPED,
      nullptr));
  ASSERT_TRUE(client_pipe.is_valid());

  ASSERT_TRUE(::SetEvent(pipe_connected_event.get()));
  ASSERT_EQ(::WaitForSingleObject(
                invitation_accepted_event.get(),
                TestTimeouts::action_max_timeout().InMilliseconds()),
            WAIT_OBJECT_0);

  // Send an elevated Mojo invitation from this process (the pipe client, not
  // the COM caller). Because the service binds remote_process_ to the COM
  // caller (the child) rather than GetNamedPipeClientProcessId (this process),
  // decoding this process's NodeLinkMemory handle fails and the Mojo pipe
  // disconnects instead of completing the handshake.
  mojo::OutgoingInvitation invitation;
  invitation.set_extra_flags(MOJO_SEND_INVITATION_FLAG_ELEVATED);
  mojo::ScopedMessagePipeHandle pipe = invitation.AttachMessagePipe(/*name=*/0);
  mojo::OutgoingInvitation::Send(
      std::move(invitation), /*target_process=*/base::kNullProcessHandle,
      mojo::PlatformChannelEndpoint(
          mojo::PlatformHandle(std::move(client_pipe))));

  mojo::Remote<elevated_tracing_service::mojom::ElevatedTracingService> remote(
      mojo::PendingRemote<
          elevated_tracing_service::mojom::ElevatedTracingService>(
          std::move(pipe), /*version=*/0));
  remote.FlushForTesting();
  EXPECT_FALSE(remote.is_connected());
}
