// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/mac/agent_process_broker.h"

#include <inttypes.h>
#include <stddef.h>
#include <sys/types.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/command_line.h"
#include "base/containers/span.h"
#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/ptr_util.h"
#include "base/process/process.h"
#include "base/process/process_handle.h"
#include "base/rand_util.h"
#include "base/run_loop.h"
#include "base/strings/stringprintf.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/mock_callback.h"
#include "base/test/multiprocess_test.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/values.h"
#include "components/named_mojo_ipc_server/connection_info.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/platform/named_platform_channel.h"
#include "remoting/host/chromoting_host_services_client.h"
#include "remoting/host/mac/agent_process_broker_client.h"
#include "remoting/host/mojom/agent_process_broker.mojom.h"
#include "remoting/host/mojom/chromoting_host_services.mojom.h"
#include "remoting/host/mojom/remoting_host.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "testing/multiprocess_func_list.h"

namespace remoting {

namespace {

using testing::_;
using testing::Return;

static constexpr char kRemotingTestAgentProcessName[] =
    "RemotingTestAgentProcess";
static constexpr char kRemotingTestChromotingHostServicesClientProcessName[] =
    "RemotingTestChromotingHostServicesClientProcess";

static constexpr char kServerNameSwitch[] = "server-name";
static constexpr char kAgentStateFilePathSwitch[] = "state-file";

static constexpr char kAgentStateAwaiting[] = "awaiting";
static constexpr char kAgentStateResumed[] = "resumed";
static constexpr char kAgentStateSuspended[] = "suspended";
static constexpr char kAgentStateChromotingHostServicesBound[] =
    "chromotingHostServicesBound";

static constexpr int kAgentExitCodeTerminatedByBroker = 1;
static constexpr int kAgentExitCodeBrokerDisconnected = 2;

static constexpr uid_t kRootUid = 0;
static constexpr uid_t kTestUserUid = 501;
static constexpr uid_t kOtherTestUserUid = 502;

// A struct that holds both the real process object and the path of the agent
// state file.
struct Process {
  base::Process process;
  base::FilePath agent_state_file_path;
};

// A test AgentProcess implementation that simply writes state changes to
// `agent_state_file_path`. It will immediately write `kAgentStateAwaiting`
// when the object is constructed.
class TestAgentProcess : public mojom::AgentProcess,
                         public mojom::RemotingHostControl {
 public:
  explicit TestAgentProcess(const base::FilePath& agent_state_file_path);
  ~TestAgentProcess() override;

  void ResumeProcess() override;
  void SuspendProcess() override;
  void BindRemotingHostControl(
      mojo::PendingReceiver<mojom::RemotingHostControl> receiver) override;
  void BindChromotingHostServices(
      mojo::PendingReceiver<mojom::ChromotingHostServices> receiver) override;
  void ApplyHostConfig(base::DictValue config) override;

 private:
  void WriteAgentState(std::string_view state);

  base::File agent_state_file_;
  mojo::Receiver<mojom::RemotingHostControl> remoting_host_control_{this};
};

TestAgentProcess::TestAgentProcess(
    const base::FilePath& agent_state_file_path) {
  agent_state_file_ = base::File(
      agent_state_file_path, base::File::FLAG_OPEN | base::File::FLAG_WRITE);
  EXPECT_TRUE(agent_state_file_.IsValid());
  WriteAgentState(kAgentStateAwaiting);
}

TestAgentProcess::~TestAgentProcess() = default;

void TestAgentProcess::ResumeProcess() {
  WriteAgentState(kAgentStateResumed);
}

void TestAgentProcess::SuspendProcess() {
  WriteAgentState(kAgentStateSuspended);
}

void TestAgentProcess::BindRemotingHostControl(
    mojo::PendingReceiver<mojom::RemotingHostControl> receiver) {
  remoting_host_control_.Bind(std::move(receiver));
}

void TestAgentProcess::BindChromotingHostServices(
    mojo::PendingReceiver<mojom::ChromotingHostServices> receiver) {
  WriteAgentState(kAgentStateChromotingHostServicesBound);
}

void TestAgentProcess::ApplyHostConfig(base::DictValue config) {}

void TestAgentProcess::WriteAgentState(std::string_view state) {
  agent_state_file_.SetLength(state.size());
  agent_state_file_.Write(0, base::as_byte_span(state));
  agent_state_file_.Flush();
}

}  // namespace

class AgentProcessBrokerTest : public testing::Test {
 public:
  AgentProcessBrokerTest();
  ~AgentProcessBrokerTest() override;

 protected:
  Process LaunchTestAgentProcess(bool is_root);
  // Returns nullopt if the process has exited.
  std::optional<std::string> GetTestAgentState(const Process& process);
  // Returns false if the process has exited.
  bool WaitForTestAgentState(const Process& process, std::string_view state);

  // Asks the broker to bind ChromotingHostServices on behalf of a caller whose
  // real UID is `caller_uid`.
  void BindChromotingHostServicesAsCaller(uid_t caller_uid);

  // Waits until all messages previously sent by the broker to the active agent
  // process have been processed by the agent process.
  void FlushActiveAgentProcess();

  // Polls the process until it exits while pumping the current message loop,
  // and returns its exit code.
  int WaitForTestAgentExit(const Process& process);

  bool is_host_enabled() const { return is_host_enabled_; }
  size_t GetAgentProcessCount() const {
    return agent_process_broker_->agent_processes_.size();
  }

  bool is_host_enabled_ = true;
  base::MockCallback<AgentProcessBroker::ProcessUidGetter> process_uid_getter_;
  std::unique_ptr<AgentProcessBroker> agent_process_broker_;
  mojo::NamedPlatformChannel::ServerName chromoting_host_services_server_name_;

 private:
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::MainThreadType::IO};
  mojo::NamedPlatformChannel::ServerName server_name_;
  base::ScopedTempDir temp_dir_;
  std::vector<mojo::Remote<mojom::ChromotingHostServices>>
      chromoting_host_services_remotes_;
};

AgentProcessBrokerTest::AgentProcessBrokerTest() {
  EXPECT_TRUE(temp_dir_.CreateUniqueTempDir());
  server_name_ = mojo::NamedPlatformChannel::ServerNameFromUTF8(
      base::StringPrintf("remoting_agent_process_broker_test_server.%" PRIu64,
                         base::RandUint64()));
  chromoting_host_services_server_name_ =
      mojo::NamedPlatformChannel::ServerNameFromUTF8(base::StringPrintf(
          "chromoting_host_services_test_server.%" PRIu64, base::RandUint64()));
  agent_process_broker_ = base::WrapUnique(new AgentProcessBroker(
      server_name_,
      base::BindRepeating(
          [](const named_mojo_ipc_server::ConnectionInfo&) { return true; }),
      process_uid_getter_.Get(),
      base::BindRepeating(&AgentProcessBrokerTest::is_host_enabled,
                          base::Unretained(this))));
  agent_process_broker_->chromoting_host_services_server_ =
      std::make_unique<ChromotingHostServicesServer>(
          chromoting_host_services_server_name_,
          /* validator= */
          base::BindRepeating([](const named_mojo_ipc_server::ConnectionInfo&) {
            return true;
          }),
          base::BindRepeating(&AgentProcessBroker::BindChromotingHostServices,
                              base::Unretained(agent_process_broker_.get())));
  agent_process_broker_->Start();
}

AgentProcessBrokerTest::~AgentProcessBrokerTest() = default;

Process AgentProcessBrokerTest::LaunchTestAgentProcess(bool is_root) {
  base::FilePath agent_state_file_path;
  EXPECT_TRUE(base::CreateTemporaryFileInDir(temp_dir_.GetPath(),
                                             &agent_state_file_path));
  EXPECT_CALL(process_uid_getter_, Run(_))
      .WillOnce(Return(is_root ? kRootUid : kTestUserUid))
      .RetiresOnSaturation();
  base::CommandLine cmd_line = base::GetMultiProcessTestChildBaseCommandLine();
  cmd_line.AppendSwitchNative(kServerNameSwitch, server_name_);
  cmd_line.AppendSwitchPath(kAgentStateFilePathSwitch, agent_state_file_path);
  base::RunLoop run_loop;
  agent_process_broker_->set_on_agent_process_launched_for_testing(
      run_loop.QuitClosure());
  base::Process process = base::SpawnMultiProcessTestChild(
      kRemotingTestAgentProcessName, cmd_line, /* options= */ {});
  run_loop.Run();
  return {
      .process = std::move(process),
      .agent_state_file_path = agent_state_file_path,
  };
}

void AgentProcessBrokerTest::BindChromotingHostServicesAsCaller(
    uid_t caller_uid) {
  EXPECT_CALL(process_uid_getter_, Run(_))
      .WillOnce(Return(caller_uid))
      .RetiresOnSaturation();
  auto connection_info =
      std::make_unique<named_mojo_ipc_server::ConnectionInfo>();
  connection_info->pid = base::GetCurrentProcId();
  mojo::Remote<mojom::ChromotingHostServices> remote;
  agent_process_broker_->BindChromotingHostServices(
      remote.BindNewPipeAndPassReceiver(), std::move(connection_info));
  chromoting_host_services_remotes_.push_back(std::move(remote));
}

void AgentProcessBrokerTest::FlushActiveAgentProcess() {
  for (auto& [reference_id, process] :
       agent_process_broker_->agent_processes_) {
    if (process.is_active) {
      process.remoting_host_control_remote.FlushForTesting();
      return;
    }
  }
  ADD_FAILURE() << "No active agent process.";
}

std::optional<std::string> AgentProcessBrokerTest::GetTestAgentState(
    const Process& process) {
  if (process.process.WaitForExitWithTimeout(base::TimeDelta(), nullptr)) {
    // Process has exited.
    return std::nullopt;
  }
  base::File file(process.agent_state_file_path,
                  base::File::FLAG_OPEN | base::File::FLAG_READ);
  std::vector<char> buffer(
      std::max({sizeof(kAgentStateAwaiting), sizeof(kAgentStateResumed),
                sizeof(kAgentStateSuspended),
                sizeof(kAgentStateChromotingHostServicesBound)}));
  std::optional<size_t> num_bytes_read =
      file.Read(0, base::as_writable_byte_span(buffer));
  if (!num_bytes_read.has_value()) {
    return std::nullopt;
  }
  return std::string(buffer.data(), *num_bytes_read);
}

bool AgentProcessBrokerTest::WaitForTestAgentState(const Process& process,
                                                   std::string_view state) {
  base::RunLoop run_loop;
  bool result;
  base::RepeatingClosure quit_loop_on_state = base::BindLambdaForTesting([&]() {
    std::optional<std::string> agent_state = GetTestAgentState(process);
    if (!agent_state.has_value() || *agent_state == state) {
      result = agent_state.has_value();
      run_loop.Quit();
      return;
    }
    base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, quit_loop_on_state, base::Milliseconds(10));
  });
  quit_loop_on_state.Run();
  run_loop.Run();
  return result;
}

int AgentProcessBrokerTest::WaitForTestAgentExit(const Process& process) {
  int exit_code = -1;
  if (process.process.WaitForExitWithTimeout(base::TimeDelta(), &exit_code)) {
    return exit_code;
  }
  base::RunLoop run_loop;
  base::RepeatingTimer poll_timer;
  poll_timer.Start(
      FROM_HERE, base::Milliseconds(10),
      base::BindLambdaForTesting([&process, &exit_code, &run_loop]() {
        if (process.process.WaitForExitWithTimeout(base::TimeDelta(),
                                                   &exit_code)) {
          run_loop.Quit();
        }
      }));
  run_loop.Run();
  return exit_code;
}

TEST_F(AgentProcessBrokerTest, UserAgentProcessOnly_ResumedImmediately) {
  auto process = LaunchTestAgentProcess(/* is_root= */ false);
  ASSERT_TRUE(WaitForTestAgentState(process, kAgentStateResumed));
}

TEST_F(AgentProcessBrokerTest, RootAgentProcessOnly_ResumedImmediately) {
  auto process = LaunchTestAgentProcess(/* is_root= */ true);
  ASSERT_TRUE(WaitForTestAgentState(process, kAgentStateResumed));
}

TEST_F(AgentProcessBrokerTest,
       UserAgentProcessCloseAndRelaunch_ResumedImmediately) {
  auto p1 = LaunchTestAgentProcess(/* is_root= */ false);
  ASSERT_TRUE(WaitForTestAgentState(p1, kAgentStateResumed));
  ASSERT_TRUE(p1.process.Terminate(0, true));

  auto p2 = LaunchTestAgentProcess(/* is_root= */ false);
  ASSERT_TRUE(WaitForTestAgentState(p2, kAgentStateResumed));
}

TEST_F(AgentProcessBrokerTest,
       RootAgentProcessCloseAndRelaunch_ResumedImmediately) {
  auto p1 = LaunchTestAgentProcess(/* is_root= */ true);
  ASSERT_TRUE(WaitForTestAgentState(p1, kAgentStateResumed));
  ASSERT_TRUE(p1.process.Terminate(0, true));

  auto p2 = LaunchTestAgentProcess(/* is_root= */ true);
  ASSERT_TRUE(WaitForTestAgentState(p2, kAgentStateResumed));
}

TEST_F(
    AgentProcessBrokerTest,
    UserAgentProcessAfterUserAgentProcess_SecondProcessTerminatedImmediately) {
  auto p1 = LaunchTestAgentProcess(/* is_root= */ false);
  ASSERT_TRUE(WaitForTestAgentState(p1, kAgentStateResumed));

  auto p2 = LaunchTestAgentProcess(/* is_root= */ false);
  int exit_code;
  ASSERT_TRUE(p2.process.WaitForExit(&exit_code));
  ASSERT_EQ(exit_code, kAgentExitCodeTerminatedByBroker);
}

TEST_F(
    AgentProcessBrokerTest,
    RootAgentProcessAfterRootAgentProcess_SecondProcessTerminatedImmediately) {
  auto p1 = LaunchTestAgentProcess(/* is_root= */ true);
  ASSERT_TRUE(WaitForTestAgentState(p1, kAgentStateResumed));

  auto p2 = LaunchTestAgentProcess(/* is_root= */ true);
  int exit_code;
  ASSERT_TRUE(p2.process.WaitForExit(&exit_code));
  ASSERT_EQ(exit_code, kAgentExitCodeTerminatedByBroker);
}

TEST_F(AgentProcessBrokerTest,
       UserAgentProcessAfterRootAgentProcess_RootProcessSuspended) {
  auto root_process = LaunchTestAgentProcess(/* is_root= */ true);
  ASSERT_TRUE(WaitForTestAgentState(root_process, kAgentStateResumed));

  auto user_process = LaunchTestAgentProcess(/* is_root= */ false);
  ASSERT_TRUE(WaitForTestAgentState(user_process, kAgentStateResumed));
  ASSERT_TRUE(WaitForTestAgentState(root_process, kAgentStateSuspended));
}

TEST_F(
    AgentProcessBrokerTest,
    RootAgentProcessAfterUserAgentProcess_RootProcessResumedAfterUserProcessExited) {
  auto user_process = LaunchTestAgentProcess(/* is_root= */ false);
  ASSERT_TRUE(WaitForTestAgentState(user_process, kAgentStateResumed));

  auto root_process = LaunchTestAgentProcess(/* is_root= */ true);
  ASSERT_TRUE(WaitForTestAgentState(root_process, kAgentStateAwaiting));

  user_process.process.Terminate(0, true);
  ASSERT_TRUE(WaitForTestAgentState(root_process, kAgentStateResumed));
}

TEST_F(AgentProcessBrokerTest,
       DestroyServer_ClientProcessesObserveDisconnectEvents) {
  auto user_process = LaunchTestAgentProcess(/* is_root= */ false);
  ASSERT_TRUE(WaitForTestAgentState(user_process, kAgentStateResumed));

  auto root_process = LaunchTestAgentProcess(/* is_root= */ true);
  ASSERT_TRUE(WaitForTestAgentState(root_process, kAgentStateAwaiting));

  agent_process_broker_.reset();

  int exit_code;
  ASSERT_TRUE(user_process.process.WaitForExit(&exit_code));
  ASSERT_EQ(exit_code, kAgentExitCodeBrokerDisconnected);
  ASSERT_TRUE(root_process.process.WaitForExit(&exit_code));
  ASSERT_EQ(exit_code, kAgentExitCodeBrokerDisconnected);
}

TEST_F(AgentProcessBrokerTest, BindChromotingHostServices) {
  auto user_process = LaunchTestAgentProcess(/* is_root= */ false);
  ASSERT_TRUE(WaitForTestAgentState(user_process, kAgentStateResumed));

  // The services client process runs as the same user as the agent process.
  EXPECT_CALL(process_uid_getter_, Run(_))
      .WillOnce(Return(kTestUserUid))
      .RetiresOnSaturation();
  base::CommandLine services_client_cmd_line =
      base::GetMultiProcessTestChildBaseCommandLine();
  services_client_cmd_line.AppendSwitchNative(
      kServerNameSwitch, chromoting_host_services_server_name_);
  base::Process process = base::SpawnMultiProcessTestChild(
      kRemotingTestChromotingHostServicesClientProcessName,
      services_client_cmd_line,
      /* options= */ {});

  ASSERT_TRUE(WaitForTestAgentState(user_process,
                                    kAgentStateChromotingHostServicesBound));
}

TEST_F(AgentProcessBrokerTest,
       BindChromotingHostServices_UserAgentActive_SameUserCallerAllowed) {
  auto user_process = LaunchTestAgentProcess(/* is_root= */ false);
  ASSERT_TRUE(WaitForTestAgentState(user_process, kAgentStateResumed));

  BindChromotingHostServicesAsCaller(kTestUserUid);

  ASSERT_TRUE(WaitForTestAgentState(user_process,
                                    kAgentStateChromotingHostServicesBound));
}

TEST_F(AgentProcessBrokerTest,
       BindChromotingHostServices_UserAgentActive_OtherUserCallerRejected) {
  auto user_process = LaunchTestAgentProcess(/* is_root= */ false);
  ASSERT_TRUE(WaitForTestAgentState(user_process, kAgentStateResumed));

  BindChromotingHostServicesAsCaller(kOtherTestUserUid);
  FlushActiveAgentProcess();

  ASSERT_EQ(GetTestAgentState(user_process), kAgentStateResumed);
}

TEST_F(AgentProcessBrokerTest,
       BindChromotingHostServices_UserAgentActive_RootCallerRejected) {
  auto user_process = LaunchTestAgentProcess(/* is_root= */ false);
  ASSERT_TRUE(WaitForTestAgentState(user_process, kAgentStateResumed));

  BindChromotingHostServicesAsCaller(kRootUid);
  FlushActiveAgentProcess();

  ASSERT_EQ(GetTestAgentState(user_process), kAgentStateResumed);
}

TEST_F(AgentProcessBrokerTest,
       BindChromotingHostServices_RootAgentActive_RootCallerAllowed) {
  auto root_process = LaunchTestAgentProcess(/* is_root= */ true);
  ASSERT_TRUE(WaitForTestAgentState(root_process, kAgentStateResumed));

  BindChromotingHostServicesAsCaller(kRootUid);

  ASSERT_TRUE(WaitForTestAgentState(root_process,
                                    kAgentStateChromotingHostServicesBound));
}

TEST_F(AgentProcessBrokerTest,
       BindChromotingHostServices_RootAgentActive_UserCallerRejected) {
  auto root_process = LaunchTestAgentProcess(/* is_root= */ true);
  ASSERT_TRUE(WaitForTestAgentState(root_process, kAgentStateResumed));

  BindChromotingHostServicesAsCaller(kTestUserUid);
  FlushActiveAgentProcess();

  ASSERT_EQ(GetTestAgentState(root_process), kAgentStateResumed);
}

TEST_F(AgentProcessBrokerTest,
       HostDisabled_UserAgentProcessTerminatedImmediately) {
  is_host_enabled_ = false;
  auto process = LaunchTestAgentProcess(/* is_root= */ false);
  int exit_code;
  ASSERT_TRUE(process.process.WaitForExit(&exit_code));
  ASSERT_EQ(exit_code, kAgentExitCodeTerminatedByBroker);
  EXPECT_EQ(GetAgentProcessCount(), 0u);
}

TEST_F(AgentProcessBrokerTest,
       HostDisabled_RootAgentProcessTerminatedImmediately) {
  is_host_enabled_ = false;
  auto process = LaunchTestAgentProcess(/* is_root= */ true);
  int exit_code;
  ASSERT_TRUE(process.process.WaitForExit(&exit_code));
  ASSERT_EQ(exit_code, kAgentExitCodeTerminatedByBroker);
  EXPECT_EQ(GetAgentProcessCount(), 0u);
}

TEST_F(AgentProcessBrokerTest,
       HostReenabled_UserAgentProcessResumedImmediately) {
  is_host_enabled_ = false;
  auto rejected_process = LaunchTestAgentProcess(/* is_root= */ false);
  int exit_code;
  ASSERT_TRUE(rejected_process.process.WaitForExit(&exit_code));
  ASSERT_EQ(exit_code, kAgentExitCodeTerminatedByBroker);

  is_host_enabled_ = true;
  auto allowed_process = LaunchTestAgentProcess(/* is_root= */ false);
  ASSERT_TRUE(WaitForTestAgentState(allowed_process, kAgentStateResumed));
}

TEST_F(AgentProcessBrokerTest,
       HostDisabledWhileActive_NewAgentRejectedWithoutDisturbingActive) {
  auto active_process = LaunchTestAgentProcess(/* is_root= */ true);
  ASSERT_TRUE(WaitForTestAgentState(active_process, kAgentStateResumed));

  is_host_enabled_ = false;
  auto new_process = LaunchTestAgentProcess(/* is_root= */ false);
  int exit_code;
  ASSERT_TRUE(new_process.process.WaitForExit(&exit_code));
  ASSERT_EQ(exit_code, kAgentExitCodeTerminatedByBroker);

  FlushActiveAgentProcess();
  ASSERT_EQ(GetTestAgentState(active_process), kAgentStateResumed);
  EXPECT_EQ(GetAgentProcessCount(), 1u);
}

TEST_F(AgentProcessBrokerTest,
       HostDisabledWithSuspendedRoot_RootTerminatedWhenUserExits) {
  auto root_process = LaunchTestAgentProcess(/* is_root= */ true);
  ASSERT_TRUE(WaitForTestAgentState(root_process, kAgentStateResumed));

  auto user_process = LaunchTestAgentProcess(/* is_root= */ false);
  ASSERT_TRUE(WaitForTestAgentState(user_process, kAgentStateResumed));
  ASSERT_TRUE(WaitForTestAgentState(root_process, kAgentStateSuspended));

  is_host_enabled_ = false;
  ASSERT_TRUE(user_process.process.Terminate(0, true));

  ASSERT_EQ(WaitForTestAgentExit(root_process),
            kAgentExitCodeTerminatedByBroker);
  EXPECT_EQ(GetAgentProcessCount(), 0u);
}

MULTIPROCESS_TEST_MAIN(RemotingTestAgentProcess) {
  base::test::TaskEnvironment task_environment{
      base::test::TaskEnvironment::MainThreadType::IO};
  base::CommandLine* cmd_line = base::CommandLine::ForCurrentProcess();
  mojo::NamedPlatformChannel::ServerName server_name =
      cmd_line->GetSwitchValueNative(kServerNameSwitch);
  base::RunLoop run_loop;
  int exit_code;
  AgentProcessBrokerClient broker_client(
      base::BindLambdaForTesting([&]() {
        exit_code = kAgentExitCodeTerminatedByBroker;
        run_loop.Quit();
      }),
      base::BindLambdaForTesting([&]() {
        exit_code = kAgentExitCodeBrokerDisconnected;
        run_loop.Quit();
      }));
  EXPECT_TRUE(broker_client.ConnectToServer(server_name));
  base::FilePath state_file_path =
      cmd_line->GetSwitchValuePath(kAgentStateFilePathSwitch);
  TestAgentProcess test_process(state_file_path);
  broker_client.OnAgentProcessLaunched(&test_process);
  run_loop.Run();
  return exit_code;
}

MULTIPROCESS_TEST_MAIN(RemotingTestChromotingHostServicesClientProcess) {
  base::test::TaskEnvironment task_environment{
      base::test::TaskEnvironment::MainThreadType::IO};
  base::CommandLine* cmd_line = base::CommandLine::ForCurrentProcess();
  mojo::NamedPlatformChannel::ServerName server_name =
      cmd_line->GetSwitchValueNative(kServerNameSwitch);
  ChromotingHostServicesClient client{server_name};
  client.GetSessionServices();
  base::RunLoop().Run();
  return 0;
}

}  // namespace remoting
