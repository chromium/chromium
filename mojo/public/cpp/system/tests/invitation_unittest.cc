// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "mojo/public/cpp/system/invitation.h"

#include <optional>
#include <string_view>
#include <utility>

#include "base/base_paths.h"
#include "base/base_switches.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/command_line.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/multiprocess_test.h"
#include "base/test/task_environment.h"
#include "base/test/test_timeouts.h"
#include "build/build_config.h"
#include "mojo/core/embedder/embedder.h"
#include "mojo/core/test/test_switches.h"
#include "mojo/public/c/system/invitation.h"
#include "mojo/public/cpp/platform/platform_channel.h"
#include "mojo/public/cpp/system/message_pipe.h"
#include "mojo/public/cpp/system/platform_handle.h"
#include "mojo/public/cpp/system/wait.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "testing/multiprocess_func_list.h"

#if !BUILDFLAG(IS_FUCHSIA) && !BUILDFLAG(IS_IOS)
#include "mojo/public/cpp/platform/named_platform_channel.h"
#endif

#if BUILDFLAG(IS_WIN)
#include <windows.h>

#include "base/process/process.h"
#include "base/strings/string_number_conversions.h"
#include "base/win/access_token.h"
#include "base/win/scoped_handle.h"
#include "base/win/windows_handle_util.h"
#endif

namespace mojo {
namespace {

enum class InvitationType {
  kNormal,
  kIsolated,
#if BUILDFLAG(IS_WIN)
  // For now, the concept of an elevated process is only meaningful on Windows.
  kElevated,
#endif
};

enum class TransportType {
  kChannel,
#if !BUILDFLAG(IS_FUCHSIA) && !BUILDFLAG(IS_IOS)
  // Fuchsia has no named pipe support.
  kChannelServer,
  // Test the scenario of calling SendIsolated without providing remote process
  // handle.
  kChannelServerWithoutHandle,
#endif
};

// Switches and values to tell clients of parameterized test runs what mode they
// should be testing against.
const char kTransportTypeSwitch[] = "test-transport-type";
const char kTransportTypeChannel[] = "channel";
#if !BUILDFLAG(IS_FUCHSIA) && !BUILDFLAG(IS_IOS)
const char kTransportTypeChannelServer[] = "channel-server";
#endif

// TODO(crbug.com/40900578): Flaky on Tsan.
#if defined(THREAD_SANITIZER)
#define MAYBE_InvitationCppTest DISABLED_InvitationCppTest
#else
#define MAYBE_InvitationCppTest InvitationCppTest
#endif
class MAYBE_InvitationCppTest
    : public testing::Test,
      public testing::WithParamInterface<TransportType> {
 public:
  MAYBE_InvitationCppTest() = default;

  MAYBE_InvitationCppTest(const MAYBE_InvitationCppTest&) = delete;
  MAYBE_InvitationCppTest& operator=(const MAYBE_InvitationCppTest&) = delete;

  ~MAYBE_InvitationCppTest() override = default;

 protected:
  void LaunchChildTestClient(
      const std::string& test_client_name,
      base::span<ScopedMessagePipeHandle> primordial_pipes,
      InvitationType invitation_type,
      TransportType transport_type,
      const ProcessErrorCallback& error_callback = {}) {
    base::CommandLine command_line(
        base::GetMultiProcessTestChildBaseCommandLine());

    base::LaunchOptions launch_options;
    std::optional<PlatformChannel> channel;
    PlatformChannelEndpoint channel_endpoint;
    PlatformChannelServerEndpoint server_endpoint;
    switch (transport_type) {
      case TransportType::kChannel: {
        command_line.AppendSwitchASCII(kTransportTypeSwitch,
                                       kTransportTypeChannel);
        channel.emplace();
        channel->PrepareToPassRemoteEndpoint(&launch_options, &command_line);
#if BUILDFLAG(IS_WIN)
        launch_options.start_hidden = true;
#endif
        channel_endpoint = channel->TakeLocalEndpoint();
        break;
      }
#if !BUILDFLAG(IS_FUCHSIA) && !BUILDFLAG(IS_IOS)
      case TransportType::kChannelServer:
      case TransportType::kChannelServerWithoutHandle: {
        command_line.AppendSwitchASCII(kTransportTypeSwitch,
                                       kTransportTypeChannelServer);
        NamedPlatformChannel::Options named_channel_options;
#if !BUILDFLAG(IS_WIN)
        CHECK(base::PathService::Get(base::DIR_TEMP,
                                     &named_channel_options.socket_dir));
#endif
        NamedPlatformChannel named_channel(named_channel_options);
        named_channel.PassServerNameOnCommandLine(&command_line);
        server_endpoint = named_channel.TakeServerEndpoint();
        break;
      }
#endif  //  !BUILDFLAG(IS_FUCHSIA)
    }

    std::string enable_features;
    std::string disable_features;
    base::FeatureList::GetInstance()->GetCommandLineFeatureOverrides(
        &enable_features, &disable_features);
    command_line.AppendSwitchASCII(switches::kEnableFeatures, enable_features);
    command_line.AppendSwitchASCII(switches::kDisableFeatures,
                                   disable_features);
    if (invitation_type == InvitationType::kIsolated) {
      command_line.AppendSwitch(test_switches::kMojoIsBroker);
    }

    child_process_ = base::SpawnMultiProcessTestChild(
        test_client_name, command_line, launch_options);
    if (channel) {
      channel->RemoteProcessLaunchAttempted();
    }

    OutgoingInvitation invitation;
    if (invitation_type != InvitationType::kIsolated) {
      for (uint64_t name = 0; name < primordial_pipes.size(); ++name) {
        primordial_pipes[name] = invitation.AttachMessagePipe(name);
      }
    }

#if BUILDFLAG(IS_WIN)
    if (invitation_type == InvitationType::kElevated) {
      // We can't elevate the child process because of UAC, so instead we just
      // lower the integrity level on the IO thread, so that OpenProcess() will
      // fail with access denied error on the server side, forcing the client
      // to be responsible for handle duplication. This trick works regardless
      // of whether the current process is elevated.
      core::GetIOTaskRunner()->PostTask(
          FROM_HERE, base::BindOnce(&LowerCurrentThreadIntegrityLevel));

      invitation.set_extra_flags(MOJO_SEND_INVITATION_FLAG_ELEVATED);
    }
#endif

    switch (transport_type) {
      case TransportType::kChannel:
        DCHECK(channel_endpoint.is_valid());
        if (invitation_type != InvitationType::kIsolated) {
          OutgoingInvitation::Send(std::move(invitation),
                                   child_process_.Handle(),
                                   std::move(channel_endpoint), error_callback);
        } else {
          DCHECK(!primordial_pipes.empty());
          DCHECK_EQ(primordial_pipes.size(), 1u);
          primordial_pipes[0] = OutgoingInvitation::SendIsolated(
              std::move(channel_endpoint), {}, child_process_.Handle());
        }
        break;
#if !BUILDFLAG(IS_FUCHSIA) && !BUILDFLAG(IS_IOS)
      case TransportType::kChannelServer:
        DCHECK(server_endpoint.is_valid());
        if (invitation_type != InvitationType::kIsolated) {
          OutgoingInvitation::Send(std::move(invitation),
                                   child_process_.Handle(),
                                   std::move(server_endpoint), error_callback);
        } else {
          DCHECK(!primordial_pipes.empty());
          DCHECK_EQ(primordial_pipes.size(), 1u);
          // Provide the remote process handle when calling SendIsolated
          // function.
          primordial_pipes[0] = OutgoingInvitation::SendIsolated(
              std::move(server_endpoint), {}, child_process_.Handle());
        }
        break;
      case TransportType::kChannelServerWithoutHandle:
        DCHECK(server_endpoint.is_valid());
        if (invitation_type != InvitationType::kIsolated) {
          OutgoingInvitation::Send(std::move(invitation), {},
                                   std::move(server_endpoint), error_callback);
        } else {
          DCHECK(!primordial_pipes.empty());
          DCHECK_EQ(primordial_pipes.size(), 1u);
          // Don't provide the remote process handle when calling SendIsolated
          // function.
          primordial_pipes[0] =
              OutgoingInvitation::SendIsolated(std::move(server_endpoint), {});
        }
        break;
#endif  // !BUILDFLAG(IS_FUCHSIA) && !BUILDFLAG(IS_IOS)
    }
  }

  void WaitForChildExit() {
    int wait_result = -1;
    base::WaitForMultiprocessTestChildExit(
        child_process_, TestTimeouts::action_timeout(), &wait_result);
    child_process_.Close();
    EXPECT_EQ(0, wait_result);
  }

  static void WriteMessage(const ScopedMessagePipeHandle& pipe,
                           std::string_view message) {
    CHECK_EQ(MOJO_RESULT_OK,
             WriteMessageRaw(pipe.get(), message.data(), message.size(),
                             nullptr, 0, MOJO_WRITE_MESSAGE_FLAG_NONE));
  }

  static std::string ReadMessage(const ScopedMessagePipeHandle& pipe) {
    CHECK_EQ(MOJO_RESULT_OK, Wait(pipe.get(), MOJO_HANDLE_SIGNAL_READABLE));

    std::vector<uint8_t> payload;
    std::vector<ScopedHandle> handles;
    CHECK_EQ(MOJO_RESULT_OK, ReadMessageRaw(pipe.get(), &payload, &handles,
                                            MOJO_READ_MESSAGE_FLAG_NONE));
    return std::string(payload.begin(), payload.end());
  }

#if BUILDFLAG(IS_WIN)
  static void LowerCurrentThreadIntegrityLevel() {
    auto restricted_access_token = base::win::AccessToken::FromCurrentProcess(
        /* impersonation= */ true, TOKEN_ALL_ACCESS);
    PCHECK(restricted_access_token);
    CHECK(restricted_access_token->IsImpersonation());
    CHECK_GT(restricted_access_token->IntegrityLevel(),
             static_cast<DWORD>(SECURITY_MANDATORY_UNTRUSTED_RID))
        << "Current integrity level must be higher than UNTRUSTED.";
    PCHECK(restricted_access_token->SetIntegrityLevel(
        SECURITY_MANDATORY_UNTRUSTED_RID));
    PCHECK(ImpersonateLoggedOnUser(restricted_access_token->get()));
  }
#endif

 private:
  base::test::TaskEnvironment task_environment_;
  base::Process child_process_;
};

class TestClientBase : public MAYBE_InvitationCppTest {
 public:
  TestClientBase(const TestClientBase&) = delete;
  TestClientBase& operator=(const TestClientBase&) = delete;

  static PlatformChannelEndpoint RecoverEndpointFromCommandLine() {
    const auto& command_line = *base::CommandLine::ForCurrentProcess();
#if !BUILDFLAG(IS_FUCHSIA) && !BUILDFLAG(IS_IOS)
    std::string transport_type_string =
        command_line.GetSwitchValueASCII(kTransportTypeSwitch);
    CHECK(!transport_type_string.empty());
    if (transport_type_string != kTransportTypeChannel) {
      return NamedPlatformChannel::ConnectToServer(command_line);
    }
#endif
    return PlatformChannel::RecoverPassedEndpointFromCommandLine(command_line);
  }

  static IncomingInvitation AcceptInvitation(
      MojoAcceptInvitationFlags flags = MOJO_ACCEPT_INVITATION_FLAG_NONE) {
    return IncomingInvitation::Accept(RecoverEndpointFromCommandLine(), flags);
  }

  static ScopedMessagePipeHandle AcceptIsolatedInvitation() {
    return IncomingInvitation::AcceptIsolated(RecoverEndpointFromCommandLine());
  }
};

#define DEFINE_TEST_CLIENT(name)             \
  class name##Impl : public TestClientBase { \
   public:                                   \
    static void Run();                       \
  };                                         \
  MULTIPROCESS_TEST_MAIN(name) {             \
    name##Impl::Run();                       \
    return 0;                                \
  }                                          \
  void name##Impl::Run()

const char kTestMessage1[] = "hello";
const char kTestMessage2[] = "hello";

TEST_P(MAYBE_InvitationCppTest, Send) {
  ScopedMessagePipeHandle pipe;
  LaunchChildTestClient("CppSendClient", base::span_from_ref(pipe),
                        InvitationType::kNormal, GetParam());
  WriteMessage(pipe, kTestMessage1);
  WaitForChildExit();
}

DEFINE_TEST_CLIENT(CppSendClient) {
  auto invitation = AcceptInvitation();
  auto pipe = invitation.ExtractMessagePipe(0);
  CHECK_EQ(kTestMessage1, ReadMessage(pipe));
}

TEST_P(MAYBE_InvitationCppTest, SendIsolated) {
  ScopedMessagePipeHandle pipe;
  LaunchChildTestClient("CppSendIsolatedClient", base::span_from_ref(pipe),
                        InvitationType::kIsolated, GetParam());
  WriteMessage(pipe, kTestMessage1);
  WaitForChildExit();
}

DEFINE_TEST_CLIENT(CppSendIsolatedClient) {
  auto pipe = AcceptIsolatedInvitation();
  CHECK_EQ(kTestMessage1, ReadMessage(pipe));
}

#if BUILDFLAG(IS_WIN)
TEST_P(MAYBE_InvitationCppTest, SendElevated) {
  ScopedMessagePipeHandle pipe;
  LaunchChildTestClient("CppSendElevatedClient", base::span_from_ref(pipe),
                        InvitationType::kElevated, GetParam());
  WriteMessage(pipe, kTestMessage1);
  WaitForChildExit();
}

DEFINE_TEST_CLIENT(CppSendElevatedClient) {
  auto invitation = AcceptInvitation(MOJO_ACCEPT_INVITATION_FLAG_ELEVATED);
  auto pipe = invitation.ExtractMessagePipe(0);
  CHECK_EQ(kTestMessage1, ReadMessage(pipe));
}

constexpr char kParentPidSwitch[] = "test-parent-pid";
constexpr char kReplyPipeSwitch[] = "test-reply-pipe";

// Verifies that IncomingInvitation::Accept uses an explicitly provided
// remote_process handle instead of inferring the remote process from the pipe.
// Here the accepting child creates the PlatformChannel itself so both pipe ends
// report the child's own PID (where OpenRemoteProcess() would fail).
TEST(InvitationCppExplicitRemoteProcessTest,
     SendElevatedWithExplicitRemoteProcess) {
  base::test::TaskEnvironment task_environment;

  HANDLE raw_read = nullptr;
  HANDLE raw_write = nullptr;
  ASSERT_TRUE(::CreatePipe(&raw_read, &raw_write, nullptr, 0));
  base::win::ScopedHandle reply_read(raw_read);
  base::win::ScopedHandle reply_write(raw_write);

  base::CommandLine command_line(
      base::GetMultiProcessTestChildBaseCommandLine());
  command_line.AppendSwitchASCII(kParentPidSwitch,
                                 base::NumberToString(::GetCurrentProcessId()));
  command_line.AppendSwitchASCII(
      kReplyPipeSwitch,
      base::NumberToString(base::win::HandleToUint32(reply_write.get())));

  base::LaunchOptions launch_options;
  launch_options.start_hidden = true;
  launch_options.handles_to_inherit.push_back(reply_write.get());
  base::Process child = base::SpawnMultiProcessTestChild(
      "CppSendElevatedExplicitRemoteClient", command_line, launch_options);
  ASSERT_TRUE(child.IsValid());
  reply_write.Close();

  uint32_t dup_endpoint_u32 = 0;
  DWORD bytes_read = 0;
  ASSERT_TRUE(::ReadFile(reply_read.get(), &dup_endpoint_u32,
                         sizeof(dup_endpoint_u32), &bytes_read, nullptr));
  ASSERT_EQ(bytes_read, sizeof(dup_endpoint_u32));

  PlatformChannelEndpoint local_endpoint(PlatformHandle(
      base::win::ScopedHandle(base::win::Uint32ToHandle(dup_endpoint_u32))));
  ASSERT_TRUE(local_endpoint.is_valid());

  OutgoingInvitation invitation;
  invitation.set_extra_flags(MOJO_SEND_INVITATION_FLAG_ELEVATED);
  ScopedMessagePipeHandle pipe = invitation.AttachMessagePipe(0);
  OutgoingInvitation::Send(std::move(invitation), base::kNullProcessHandle,
                           std::move(local_endpoint));

  const std::string msg(kTestMessage1);
  ASSERT_EQ(MOJO_RESULT_OK,
            WriteMessageRaw(pipe.get(), msg.data(), msg.size(), nullptr, 0,
                            MOJO_WRITE_MESSAGE_FLAG_NONE));

  int exit_code = -1;
  ASSERT_TRUE(child.WaitForExitWithTimeout(TestTimeouts::action_max_timeout(),
                                           &exit_code));
  EXPECT_EQ(exit_code, 0);
}

DEFINE_TEST_CLIENT(CppSendElevatedExplicitRemoteClient) {
  const auto& cmd = *base::CommandLine::ForCurrentProcess();
  uint32_t parent_pid = 0;
  uint32_t reply_pipe_u32 = 0;
  CHECK(base::StringToUint(cmd.GetSwitchValueASCII(kParentPidSwitch),
                           &parent_pid));
  CHECK(base::StringToUint(cmd.GetSwitchValueASCII(kReplyPipeSwitch),
                           &reply_pipe_u32));

  base::Process parent =
      base::Process::OpenWithAccess(parent_pid, PROCESS_DUP_HANDLE);
  PCHECK(parent.IsValid());

  PlatformChannel channel;
  HANDLE dup_in_parent = nullptr;
  PCHECK(::DuplicateHandle(
      ::GetCurrentProcess(),
      channel.TakeLocalEndpoint().TakePlatformHandle().ReleaseHandle(),
      parent.Handle(), &dup_in_parent, 0, FALSE,
      DUPLICATE_SAME_ACCESS | DUPLICATE_CLOSE_SOURCE));

  base::win::ScopedHandle reply_write(
      base::win::Uint32ToHandle(reply_pipe_u32));
  uint32_t handle_u32 = base::win::HandleToUint32(dup_in_parent);
  DWORD bytes_written = 0;
  PCHECK(::WriteFile(reply_write.get(), &handle_u32, sizeof(handle_u32),
                     &bytes_written, nullptr));
  CHECK_EQ(bytes_written, sizeof(handle_u32));
  reply_write.Close();

  auto invitation = IncomingInvitation::Accept(
      channel.TakeRemoteEndpoint(), MOJO_ACCEPT_INVITATION_FLAG_ELEVATED,
      parent.Handle());
  CHECK(invitation.is_valid());
  auto pipe = invitation.ExtractMessagePipe(0);
  CHECK_EQ(kTestMessage1, ReadMessage(pipe));
}
#endif  // BUILDFLAG(IS_WIN)

TEST_P(MAYBE_InvitationCppTest, SendWithMultiplePipes) {
  ScopedMessagePipeHandle pipes[2];
  LaunchChildTestClient("CppSendWithMultiplePipesClient", pipes,
                        InvitationType::kNormal, GetParam());
  WriteMessage(pipes[0], kTestMessage1);
  WriteMessage(pipes[1], kTestMessage2);
  WaitForChildExit();
}

DEFINE_TEST_CLIENT(CppSendWithMultiplePipesClient) {
  auto invitation = AcceptInvitation();
  auto pipe0 = invitation.ExtractMessagePipe(0);
  auto pipe1 = invitation.ExtractMessagePipe(1);
  CHECK_EQ(kTestMessage1, ReadMessage(pipe0));
  CHECK_EQ(kTestMessage2, ReadMessage(pipe1));
}

const char kErrorMessage[] = "ur bad :{{";
const char kDisconnectMessage[] = "go away plz";

TEST_P(MAYBE_InvitationCppTest, ProcessErrors) {
  ProcessErrorCallback actual_error_callback;

  ScopedMessagePipeHandle pipe;
  LaunchChildTestClient(
      "CppProcessErrorsClient", base::span_from_ref(pipe),
      InvitationType::kNormal, GetParam(),
      base::BindLambdaForTesting([&](const std::string& error_message) {
        ASSERT_TRUE(actual_error_callback);
        actual_error_callback.Run(error_message);
      }));

  MojoMessageHandle message;
  Wait(pipe.get(), MOJO_HANDLE_SIGNAL_READABLE);
  EXPECT_EQ(MOJO_RESULT_OK,
            MojoReadMessage(pipe.get().value(), nullptr, &message));

  // Report the message as bad and expect to be notified through the process
  // error callback.
  base::RunLoop error_loop;
  actual_error_callback =
      base::BindLambdaForTesting([&](const std::string& error_message) {
        EXPECT_TRUE(error_message.contains(kErrorMessage));
        error_loop.Quit();
      });
  EXPECT_EQ(MOJO_RESULT_OK,
            MojoNotifyBadMessage(message, kErrorMessage, sizeof(kErrorMessage),
                                 nullptr));
  error_loop.Run();
  EXPECT_EQ(MOJO_RESULT_OK, MojoDestroyMessage(message));

  // The C++ invitation API doesn't notify on disconnect, so this test just tells
  // the process to exit and waits for it. See crbug.com/40578072 for context.
  WriteMessage(pipe, kDisconnectMessage);
  WaitForChildExit();
}

DEFINE_TEST_CLIENT(CppProcessErrorsClient) {
  auto invitation = AcceptInvitation();
  auto pipe = invitation.ExtractMessagePipe(0);
  WriteMessage(pipe, "ignored");
  EXPECT_EQ(kDisconnectMessage, ReadMessage(pipe));
}

INSTANTIATE_TEST_SUITE_P(
    All,
    MAYBE_InvitationCppTest,
    testing::Values(TransportType::kChannel
#if !BUILDFLAG(IS_FUCHSIA) && !BUILDFLAG(IS_IOS)
                    ,
                    TransportType::kChannelServer,
                    TransportType::kChannelServerWithoutHandle
#endif
                    ));

}  // namespace
}  // namespace mojo
