// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/policy/core/common/remote_commands/remote_commands_service.h"

#include <stddef.h>

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/repeating_test_future.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/test/test_mock_time_task_runner.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/policy/core/common/cloud/cloud_policy_client.h"
#include "components/policy/core/common/cloud/cloud_policy_constants.h"
#include "components/policy/core/common/cloud/mock_cloud_policy_store.h"
#include "components/policy/core/common/cloud/test/policy_builder.h"
#include "components/policy/core/common/features.h"
#include "components/policy/core/common/remote_commands/remote_command_job.h"
#include "components/policy/core/common/remote_commands/remote_commands_factory.h"
#include "components/policy/core/common/remote_commands/remote_commands_fetch_reason.h"
#include "components/policy/core/common/remote_commands/test_support/echo_remote_command_job.h"
#include "components/policy/core/common/remote_commands/test_support/remote_command_builders.h"
#include "components/policy/core/common/remote_commands/test_support/testing_remote_commands_server.h"
#include "components/policy/proto/device_management_backend.pb.h"
#include "remote_commands_service.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using testing::_;
using testing::NiceMock;
using testing::Return;
using testing::ReturnNew;
using testing::StrictMock;

namespace policy {

namespace {

namespace em = enterprise_management;

const char kDMToken[] = "dmtoken";
const int kTestEchoCommandExecutionTimeInSeconds = 1;
const char kDeviceId[] = "acme-device";

#define EXPECT_NO_CALLS(args...) EXPECT_CALL(args).Times(0)

// Future value that waits for the remote command result that is sent to the
// server.
class ServerResponseFuture
    : public base::test::TestFuture<em::RemoteCommandResult> {
 public:
  ServerResponseFuture() = default;
  ServerResponseFuture(const ServerResponseFuture&) = delete;
  ServerResponseFuture& operator=(const ServerResponseFuture&) = delete;
  ~ServerResponseFuture() = default;

  ResultReportedCallback GetCallback() {
    return base::test::TestFuture<em::RemoteCommandResult>::GetCallback<
        const em::RemoteCommandResult&>();
  }
};

// A fake remote command job. It will not report completion until the test
// calls any of the Finish*() methods.
class FakeJob : public RemoteCommandJob {
 public:
  explicit FakeJob(enterprise_management::RemoteCommand_Type type)
      : type_(type) {}
  FakeJob(const FakeJob&) = delete;
  FakeJob& operator=(const FakeJob&) = delete;
  ~FakeJob() override = default;

  // Returns the payload passed to |ParseCommandPayload|.
  const std::string& GetPayload() const { return payload_; }

  // Finish this job and report success.
  void FinishWithSuccess(const std::string& payload) {
    DCHECK(!result_callback_.is_null());
    std::move(result_callback_).Run(ResultType::kSuccess, payload);
  }
  // Finish this job and report an error.
  void FinishWithFailure(const std::string& payload) {
    DCHECK(!result_callback_.is_null());
    std::move(result_callback_).Run(ResultType::kFailure, payload);
  }

  void Finish() { FinishWithSuccess(""); }

  // RemoteCommandJob implementation:
  enterprise_management::RemoteCommand_Type GetType() const override {
    return type_;
  }
  bool ParseCommandPayload(const std::string& command_payload) override {
    payload_ = command_payload;
    return true;
  }
  bool IsExpired(base::TimeTicks now) override { return false; }
  void RunImpl(CallbackWithResult result_callback) override {
    result_callback_ = std::move(result_callback);
  }

 private:
  const enterprise_management::RemoteCommand_Type type_;

  // The payload passed to ParseCommandPayload().
  std::string payload_;

  CallbackWithResult result_callback_;
};

// Fake RemoteCommand factory that creates FakeJob instances.
// It also provides a WaitForJob() method that will block until a job is
// created, and return the corresponding fake_job. It is the responsibility of
// the test to finish the fake_job (by calling any of the Finish*() methods).
class FakeJobFactory : public RemoteCommandsFactory {
 public:
  FakeJobFactory() = default;
  FakeJobFactory(const FakeJobFactory&) = delete;
  FakeJobFactory& operator=(const FakeJobFactory&) = delete;
  ~FakeJobFactory() override { DCHECK(created_jobs_.IsEmpty()); }

  // Wait until a new job is constructed.
  FakeJob& WaitForJob() {
    FakeJob* result = created_jobs_.Take();
    DCHECK_NE(result, nullptr);
    return *result;
  }

 private:
  // RemoteCommandJobsFactory:
  std::unique_ptr<RemoteCommandJob> BuildJobForType(
      em::RemoteCommand_Type type,
      RemoteCommandsService* service) override {
    auto result = std::make_unique<FakeJob>(type);

    created_jobs_.AddValue(result.get());
    return result;
  }

  // List of all jobs created in BuildJobForType() and consumed in
  // WaitForJob().
  base::test::RepeatingTestFuture<FakeJob*> created_jobs_;
};

// Mocked RemoteCommand factory.
// This will by default create remote command jobs that finish automatically,
// but you can overwrite this by adding an EXPECT_CALL to your code:
// EXPECT_CALL(job_factory, BuildJobForType).WillOnce(Return(<your job>));
//
// You can use this instead of |FakeJobFactory| if:
//     - You need to simulate a failure to create the job (in which case you
//       can return nullptr like this):
//         EXPECT_CALL(job_factory, BuildJobForType).WillOnce(Return(nullptr));
//     - You want the job to auto-finish without having to call one of the
//       Finish*() methods like you have to do with the |FakeJobFactory|.
class MockJobFactory : public RemoteCommandsFactory {
 public:
  MockJobFactory() {
    ON_CALL(*this, BuildJobForType(testing::_))
        .WillByDefault(ReturnNew<EchoRemoteCommandJob>(
            /*succeed=*/true,
            /*execution_duration=*/base::Seconds(
                kTestEchoCommandExecutionTimeInSeconds)));
  }
  MockJobFactory(const MockJobFactory&) = delete;
  MockJobFactory& operator=(const MockJobFactory&) = delete;

  MOCK_METHOD(RemoteCommandJob*,
              BuildJobForType,
              (em::RemoteCommand::Type type));

  // ON_CALL(...).WillByDefault() does not support methods that return an
  // unique_ptr, so we have to mock a version that returns a raw pointer, and
  // wrap it here.
  std::unique_ptr<RemoteCommandJob> BuildJobForType(
      em::RemoteCommand::Type type,
      RemoteCommandsService* service) override {
    return base::WrapUnique<RemoteCommandJob>(BuildJobForType(type));
  }
};

// A mocked CloudPolicyClient to interact with a TestingRemoteCommandsServer.
class TestingCloudPolicyClientForRemoteCommands : public CloudPolicyClient {
 public:
  explicit TestingCloudPolicyClientForRemoteCommands(
      TestingRemoteCommandsServer* server,
      PolicyInvalidationScope scope)
      : CloudPolicyClient(nullptr /* service */,
                          nullptr /* url_loader_factory */,
                          CloudPolicyClient::DeviceDMTokenCallback()),
        server_(server),
        scope_(scope) {
    dm_token_ = kDMToken;
  }
  TestingCloudPolicyClientForRemoteCommands(
      const TestingCloudPolicyClientForRemoteCommands&) = delete;
  TestingCloudPolicyClientForRemoteCommands& operator=(
      const TestingCloudPolicyClientForRemoteCommands&) = delete;

  ~TestingCloudPolicyClientForRemoteCommands() override = default;

  // Reasons of the remote command fetch requests sent so far.
  const std::vector<RemoteCommandsFetchReason>& fetch_reasons() const {
    return fetch_reasons_;
  }

  // All command results sent to the server.
  const std::vector<em::RemoteCommandResult>& sent_results() const {
    return sent_results_;
  }

  void set_server(TestingRemoteCommandsServer* server) { server_ = server; }

  void SetNextFetchStatus(DeviceManagementStatus status) {
    next_fetch_status_ = status;
  }

 private:
  void FetchRemoteCommands(
      std::unique_ptr<RemoteCommandJob::UniqueIDType> last_command_id,
      const std::vector<em::RemoteCommandResult>& command_results,
      em::PolicyFetchRequest::SignatureType signature_type,
      const std::string& request_type,
      RemoteCommandsFetchReason reason,
      RemoteCommandCallback callback) override {
    fetch_reasons_.push_back(reason);
    sent_results_.insert(sent_results_.end(), command_results.begin(),
                         command_results.end());

    EXPECT_EQ(RemoteCommandsService::GetRequestType(scope_), request_type);

    const DeviceManagementStatus status = next_fetch_status_;
    next_fetch_status_ = DM_STATUS_SUCCESS;
    std::vector<em::SignedData> commands =
        status == DM_STATUS_SUCCESS
            ? server_->FetchCommands(std::move(last_command_id),
                                     command_results)
            : std::vector<em::SignedData>();

    // Asynchronously send the response from the DMServer back to client.
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), status, commands));
  }

  raw_ptr<TestingRemoteCommandsServer> server_;
  PolicyInvalidationScope scope_;
  DeviceManagementStatus next_fetch_status_ = DM_STATUS_SUCCESS;
  std::vector<RemoteCommandsFetchReason> fetch_reasons_;
  std::vector<em::RemoteCommandResult> sent_results_;
};

}  // namespace

// Base class for unit tests regarding remote commands service.
class RemoteCommandsServiceTest
    : public testing::TestWithParam<PolicyInvalidationScope> {
 public:
  RemoteCommandsServiceTest(const RemoteCommandsServiceTest&) = delete;
  RemoteCommandsServiceTest& operator=(const RemoteCommandsServiceTest&) =
      delete;

 protected:
  void SetUp() override {
    // Set the public key and the device id.
    std::vector<uint8_t> public_key = PolicyBuilder::GetPublicTestKey();
    store_.policy_signature_public_key_.assign(public_key.begin(),
                                               public_key.end());
    auto policy_data = std::make_unique<em::PolicyData>();
    policy_data->set_device_id("acme-device");
    policy_data->set_cec_enabled(true);
    policy_data->set_command_invalidation_topic("test_topic");
    store_.set_policy_data_for_testing(std::move(policy_data));
  }

  RemoteCommandsServiceTest() {
    server_.SetClock(mock_task_runner_->GetMockTickClock());
  }

  // Starts the RemoteCommandService using a job factory of the given type.
  // Returns a reference to the job factory.
  template <typename FactoryType>
  FactoryType& StartServiceWith() {
    auto factory = std::make_unique<FactoryType>();
    auto* factory_ptr = factory.get();

    remote_commands_service_ = std::make_unique<RemoteCommandsService>(
        std::move(factory), &cloud_policy_client_, &store_, GetScope());
    remote_commands_service_->SetClocksForTesting(
        mock_task_runner_->GetMockClock(),
        mock_task_runner_->GetMockTickClock());

    return *factory_ptr;
  }

  [[nodiscard]] bool FetchRemoteCommands() {
    // A return value of |true| means the fetch command was successfully issued.
    return remote_commands_service_->FetchRemoteCommands(
        RemoteCommandsFetchReason::kTest);
  }

  // Return a builder for a signed RemoteCommand, with the important fields set
  // to valid defaults.
  SignedDataBuilder Command() {
    return std::move(
        SignedDataBuilder{}
            .SetCommandId(server_.GetNextCommandId())
            .SetCommandType(em::RemoteCommand_Type_COMMAND_ECHO_TEST)
            .SetTargetDeviceId(kDeviceId));
  }

  void FlushAllTasks() { mock_task_runner_->FastForwardUntilNoTasksRemain(); }

  PolicyInvalidationScope GetScope() const { return GetParam(); }

  const scoped_refptr<base::TestMockTimeTaskRunner> mock_task_runner_ =
      base::MakeRefCounted<base::TestMockTimeTaskRunner>(
          base::TestMockTimeTaskRunner::Type::kBoundToThread);

  TestingRemoteCommandsServer server_;
  TestingCloudPolicyClientForRemoteCommands cloud_policy_client_{&server_,
                                                                 GetScope()};
  MockCloudPolicyStore store_{policy::dm_protocol::GetChromeUserPolicyType()};
  std::unique_ptr<RemoteCommandsService> remote_commands_service_;
};

TEST_P(RemoteCommandsServiceTest,
       ShouldCreateNoJobsIfServerHasNoRemoteCommands) {
  auto& job_factory = StartServiceWith<MockJobFactory>();

  EXPECT_NO_CALLS(job_factory, BuildJobForType);

  EXPECT_TRUE(FetchRemoteCommands());
  FlushAllTasks();
}

TEST_P(RemoteCommandsServiceTest, ShouldCreateJobWhenRemoteCommandIsFetched) {
  auto& job_factory = StartServiceWith<FakeJobFactory>();

  server_.IssueCommand(
      Command()
          .SetCommandType(em::RemoteCommand_Type_DEVICE_FETCH_STATUS)
          .SetCommandPayload("the payload")
          .Build(),
      {});

  EXPECT_TRUE(FetchRemoteCommands());

  FakeJob& job = job_factory.WaitForJob();
  EXPECT_EQ(job.GetType(), em::RemoteCommand_Type_DEVICE_FETCH_STATUS);
  EXPECT_EQ(job.GetPayload(), "the payload");
  job.Finish();
}

TEST_P(RemoteCommandsServiceTest, ShouldSendJobSuccessToRemoteServer) {
  auto& job_factory = StartServiceWith<FakeJobFactory>();
  ServerResponseFuture response_future;
  server_.IssueCommand(Command().Build(), response_future.GetCallback());
  EXPECT_TRUE(FetchRemoteCommands());

  job_factory.WaitForJob().FinishWithSuccess("<the-payload>");

  // Now we wait until the result of the job is received by the server.
  em::RemoteCommandResult result = response_future.Get();
  EXPECT_EQ(result.result(), em::RemoteCommandResult_ResultType_RESULT_SUCCESS);
  EXPECT_EQ(result.payload(), "<the-payload>");
}

TEST_P(RemoteCommandsServiceTest, ShouldSendJobFailureToRemoteServer) {
  auto& job_factory = StartServiceWith<FakeJobFactory>();

  ServerResponseFuture response_future;
  server_.IssueCommand(Command().Build(), response_future.GetCallback());
  EXPECT_TRUE(FetchRemoteCommands());

  job_factory.WaitForJob().FinishWithFailure("<the-failure-payload>");

  // Now we wait until the result of the job is received by the server.
  em::RemoteCommandResult result = response_future.Get();
  EXPECT_EQ(result.result(), em::RemoteCommandResult_ResultType_RESULT_FAILURE);
  EXPECT_EQ(result.payload(), "<the-failure-payload>");
}

TEST_P(RemoteCommandsServiceTest, ShouldSendFailureToCreateJobToRemoteServer) {
  auto& job_factory = StartServiceWith<MockJobFactory>();

  ServerResponseFuture response_future;
  server_.IssueCommand(Command().Build(), response_future.GetCallback());
  EXPECT_TRUE(FetchRemoteCommands());

  // Fail building of the job
  EXPECT_CALL(job_factory, BuildJobForType).WillOnce(Return(nullptr));

  // Now we wait until the result of the job is received by the server.
  em::RemoteCommandResult result = response_future.Get();
  EXPECT_EQ(result.result(), em::RemoteCommandResult_ResultType_RESULT_IGNORED);
  EXPECT_EQ(result.payload(), "");
}

TEST_P(RemoteCommandsServiceTest,
       ShouldSupportMultipleRemoteCommandsSentTogether) {
  auto& job_factory = StartServiceWith<FakeJobFactory>();

  // Send 2 remote commands
  ServerResponseFuture first_future;
  server_.IssueCommand(Command().SetCommandPayload("first").Build(),
                       first_future.GetCallback());
  ServerResponseFuture second_future;
  server_.IssueCommand(Command().SetCommandPayload("second").Build(),
                       second_future.GetCallback());
  EXPECT_TRUE(FetchRemoteCommands());

  // Handle both jobs - in order.
  FakeJob& first_job = job_factory.WaitForJob();
  EXPECT_EQ(first_job.GetPayload(), "first");
  first_job.FinishWithSuccess("first-result");

  FakeJob& second_job = job_factory.WaitForJob();
  EXPECT_EQ(second_job.GetPayload(), "second");
  second_job.FinishWithSuccess("second-result");

  // Expect results to both remote commands on the server.
  em::RemoteCommandResult first_result = first_future.Get();
  EXPECT_EQ(first_result.payload(), "first-result");

  em::RemoteCommandResult second_result = second_future.Get();
  EXPECT_EQ(second_result.payload(), "second-result");
}

TEST_P(RemoteCommandsServiceTest,
       ShouldSupportMultipleRemoteCommandsSentBackToBack) {
  auto& job_factory = StartServiceWith<FakeJobFactory>();

  // Send the first remote command.
  ServerResponseFuture first_future;
  server_.IssueCommand(Command().SetCommandPayload("first").Build(),
                       first_future.GetCallback());

  EXPECT_TRUE(FetchRemoteCommands());

  // Send the second remote command after the first one is fetched.
  ServerResponseFuture second_future;
  server_.IssueCommand(Command().SetCommandPayload("second").Build(),
                       second_future.GetCallback());

  // The system should now allow us to handle both jobs
  // (by automatically fetching new remote commands when a job is finished).
  FakeJob& first_job = job_factory.WaitForJob();
  EXPECT_EQ(first_job.GetPayload(), "first");
  first_job.FinishWithSuccess("first-result");

  FakeJob& second_job = job_factory.WaitForJob();
  EXPECT_EQ(second_job.GetPayload(), "second");
  second_job.FinishWithSuccess("second-result");

  // And the result of both jobs should be sent to the server.
  em::RemoteCommandResult first_result = first_future.Get();
  EXPECT_EQ(first_result.payload(), "first-result");

  em::RemoteCommandResult second_result = second_future.Get();
  EXPECT_EQ(second_result.payload(), "second-result");
}

TEST_P(RemoteCommandsServiceTest, NewCommandFollowingFetch) {
  auto& job_factory = StartServiceWith<FakeJobFactory>();

  // Don't return anything on the first fetch.
  server_.OnNextFetchCommandsCallReturnNothing();

  // Add a command which will be issued after the first fetch.
  server_.IssueCommand(
      Command().SetCommandPayload("Command sent in the second fetch").Build(),
      {});

  // Attempt to fetch commands.
  EXPECT_TRUE(FetchRemoteCommands());

  // The command fetch should be in progress.
  EXPECT_TRUE(remote_commands_service_->IsCommandFetchInProgressForTesting());

  // And a following up fetch request should be enqueued.
  // A return value of |false| means exactly that - another fetch request is in
  // progress, but a follow up request has been enqueued.
  EXPECT_FALSE(FetchRemoteCommands());

  FakeJob& job = job_factory.WaitForJob();
  EXPECT_EQ(job.GetPayload(), "Command sent in the second fetch");
  job.Finish();
}

// Tests that the 'acked callback' gets called after the next response from the
// server.
TEST_P(RemoteCommandsServiceTest, AckedCallback) {
  auto& job_factory = StartServiceWith<FakeJobFactory>();

  // Fetch the command.
  ServerResponseFuture response_future;
  server_.IssueCommand(Command().Build(), response_future.GetCallback());
  EXPECT_TRUE(FetchRemoteCommands());

  // Wait for the job to be created. This means the fetch is completed.
  FakeJob& job = job_factory.WaitForJob();

  // Now we install the ack callback, which should be invoked only after the
  // job finished and its result was uploaded to the server.
  StrictMock<base::MockOnceCallback<void()>> ack_callback;
  remote_commands_service_->SetOnCommandAckedCallback(ack_callback.Get());

  job.Finish();

  // Wait for the result to be uploaded to the server.
  ASSERT_TRUE(response_future.Wait());

  // Only now we should expect the ack callback to be called.
  EXPECT_CALL(ack_callback, Run());

  FlushAllTasks();
}

TEST_P(RemoteCommandsServiceTest, ShouldRejectCommandWithInvalidSignature) {
  // See `RemoteCommandsServiceKeyRotationTest` for the enabled feature.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kRemoteCommandsRetryOnPolicyKeyChange);
  auto& job_factory = StartServiceWith<MockJobFactory>();
  ServerResponseFuture response_future;

  server_.IssueCommand(Command().SetSignature("random-signature").Build(),
                       response_future.GetCallback());
  EXPECT_TRUE(FetchRemoteCommands());

  EXPECT_NO_CALLS(job_factory, BuildJobForType);
  EXPECT_EQ(response_future.Get().result(),
            em::RemoteCommandResult_ResultType_RESULT_IGNORED);
}

TEST_P(RemoteCommandsServiceTest, ShouldRejectCommandWithInvalidSignedData) {
  auto& job_factory = StartServiceWith<MockJobFactory>();
  ServerResponseFuture response_future;

  server_.IssueCommand(Command().SetSignedData("random-data").Build(),
                       response_future.GetCallback());
  EXPECT_TRUE(FetchRemoteCommands());

  EXPECT_NO_CALLS(job_factory, BuildJobForType);
  EXPECT_EQ(response_future.Get().result(),
            em::RemoteCommandResult_ResultType_RESULT_IGNORED);
}

TEST_P(RemoteCommandsServiceTest, ShouldRejectCommandWithInvalidPolicyType) {
  auto& job_factory = StartServiceWith<MockJobFactory>();
  ServerResponseFuture response_future;

  server_.IssueCommand(Command().SetPolicyType("random-policy-type").Build(),
                       response_future.GetCallback());
  EXPECT_TRUE(FetchRemoteCommands());

  EXPECT_NO_CALLS(job_factory, BuildJobForType);
  EXPECT_EQ(response_future.Get().result(),
            em::RemoteCommandResult_ResultType_RESULT_IGNORED);
}

TEST_P(RemoteCommandsServiceTest, ShouldRejectCommandWithInvalidPolicyValue) {
  auto& job_factory = StartServiceWith<MockJobFactory>();
  ServerResponseFuture response_future;

  server_.IssueCommand(Command().SetPolicyValue("random-policy-value").Build(),
                       response_future.GetCallback());
  EXPECT_TRUE(FetchRemoteCommands());

  EXPECT_NO_CALLS(job_factory, BuildJobForType);
  EXPECT_EQ(response_future.Get().result(),
            em::RemoteCommandResult_ResultType_RESULT_IGNORED);
}

TEST_P(RemoteCommandsServiceTest,
       ShouldRejectCommandWithInvalidTargetDeviceId) {
  auto& job_factory = StartServiceWith<MockJobFactory>();
  ServerResponseFuture response_future;

  server_.IssueCommand(Command().SetTargetDeviceId("wrong-device-id").Build(),
                       response_future.GetCallback());
  EXPECT_TRUE(FetchRemoteCommands());

  EXPECT_NO_CALLS(job_factory, BuildJobForType);
  EXPECT_EQ(response_future.Get().result(),
            em::RemoteCommandResult_ResultType_RESULT_IGNORED);
}

#if !BUILDFLAG(IS_CHROMEOS)
TEST_P(RemoteCommandsServiceTest, ShouldRejectCommandWithCecDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(features::kUseCECFlagInPolicyData);
  StartServiceWith<MockJobFactory>();

  auto policy_data = std::make_unique<em::PolicyData>();
  policy_data->set_device_id("acme-device");
  policy_data->set_cec_enabled(false);
  store_.set_policy_data_for_testing(std::move(policy_data));

  if (GetScope() == PolicyInvalidationScope::kUser) {
    EXPECT_FALSE(FetchRemoteCommands());
  } else {
    EXPECT_TRUE(FetchRemoteCommands());
  }
}

TEST_P(RemoteCommandsServiceTest, ShouldRejectCommandWithoutTopic) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(features::kUseCECFlagInPolicyData);
  StartServiceWith<MockJobFactory>();

  auto policy_data = std::make_unique<em::PolicyData>();
  policy_data->set_device_id("acme-device");
  store_.set_policy_data_for_testing(std::move(policy_data));

  if (GetScope() == PolicyInvalidationScope::kUser) {
    EXPECT_FALSE(FetchRemoteCommands());
  } else {
    EXPECT_TRUE(FetchRemoteCommands());
  }
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

// Tests for `features::kRemoteCommandsRetryOnPolicyKeyChange`. Commands are
// signed with `PolicyBuilder::CreateTestSigningKey()`, so a store holding
// `PolicyBuilder::GetPublicTestOtherKey()` simulates a client that has not
// received the rotated policy key yet.
class RemoteCommandsServiceKeyRotationTest : public RemoteCommandsServiceTest {
 protected:
  void SetUp() override {
    RemoteCommandsServiceTest::SetUp();
    SetStorePolicyKey(PolicyBuilder::GetPublicTestOtherKey());
  }

  void TearDown() override {
    // The service holds `request_policy_refresh_`'s callback.
    remote_commands_service_.reset();
    RemoteCommandsServiceTest::TearDown();
  }

  template <typename FactoryType>
  FactoryType& StartService() {
    auto& factory = StartServiceWith<FactoryType>();
    remote_commands_service_->SetRequestPolicyRefreshCallback(
        request_policy_refresh_.Get());
    return factory;
  }

  void SetStorePolicyKey(const std::vector<uint8_t>& key) {
    store_.policy_signature_public_key_.assign(key.begin(), key.end());
  }

  // Simulates the store loading policy signed with the rotated key.
  void InstallRotatedPolicyKey() {
    SetStorePolicyKey(PolicyBuilder::GetPublicTestKey());
    store_.NotifyStoreLoaded();
  }

  // Runs the tasks that are due without advancing the mock time.
  void RunPendingTasks() { FastForwardBy(base::TimeDelta()); }

  void FastForwardBy(base::TimeDelta delta) {
    mock_task_runner_->FastForwardBy(delta);
  }

  size_t FetchCount() const {
    return cloud_policy_client_.fetch_reasons().size();
  }

  std::unique_ptr<MockCloudPolicyStore> CreateLocalStoreWithKey(
      const std::vector<uint8_t>& key) {
    auto local_store = std::make_unique<MockCloudPolicyStore>(
        dm_protocol::GetChromeUserPolicyType());
    local_store->policy_signature_public_key_.assign(key.begin(), key.end());
    auto policy_data = std::make_unique<em::PolicyData>();
    policy_data->set_device_id(kDeviceId);
    policy_data->set_cec_enabled(true);
    policy_data->set_command_invalidation_topic("test_topic");
    local_store->set_policy_data_for_testing(std::move(policy_data));
    return local_store;
  }

  std::unique_ptr<RemoteCommandsService> CreateServiceWithStore(
      std::unique_ptr<RemoteCommandsFactory> factory,
      CloudPolicyStore* store) {
    auto service = std::make_unique<RemoteCommandsService>(
        std::move(factory), &cloud_policy_client_, store, GetScope());
    service->SetClocksForTesting(mock_task_runner_->GetMockClock(),
                                 mock_task_runner_->GetMockTickClock());
    service->SetRequestPolicyRefreshCallback(request_policy_refresh_.Get());
    return service;
  }

  void ExpectInvalidSignatureCount(int count) {
    histogram_tester_.ExpectBucketCount(
        RemoteCommandsService::GetMetricNameReceivedRemoteCommand(GetScope()),
        RemoteCommandsService::MetricReceivedRemoteCommand::kInvalidSignature,
        count);
  }

  // Upper bound of the random delay before a policy refresh is requested.
  static constexpr base::TimeDelta kMaxRefreshDelay = base::Seconds(10);

  base::test::ScopedFeatureList feature_list_{
      features::kRemoteCommandsRetryOnPolicyKeyChange};
  base::HistogramTester histogram_tester_;
  base::MockRepeatingClosure request_policy_refresh_;
};

TEST_P(RemoteCommandsServiceKeyRotationTest,
       BadSignatureRequestsOnePolicyRefreshAndDoesNotFetchAgain) {
  auto& job_factory = StartService<MockJobFactory>();
  server_.IssueCommand(Command().Build(), {});

  EXPECT_NO_CALLS(job_factory, BuildJobForType);
  EXPECT_NO_CALLS(request_policy_refresh_, Run());
  EXPECT_TRUE(FetchRemoteCommands());
  RunPendingTasks();
  testing::Mock::VerifyAndClearExpectations(&request_policy_refresh_);
  ExpectInvalidSignatureCount(1);

  // The policy refresh is requested once within the maximum jitter delay.
  EXPECT_CALL(request_policy_refresh_, Run());
  FastForwardBy(kMaxRefreshDelay);
  testing::Mock::VerifyAndClearExpectations(&request_policy_refresh_);

  // While the policy key does not change, remote commands are not fetched
  // again and no result is sent. The command stays pending on the server.
  EXPECT_NO_CALLS(request_policy_refresh_, Run());
  FastForwardBy(base::Days(1));
  EXPECT_EQ(FetchCount(), 1u);
  EXPECT_TRUE(cloud_policy_client_.sent_results().empty());
  EXPECT_EQ(server_.NumberOfCommandsPendingResult(), 1u);
}

TEST_P(RemoteCommandsServiceKeyRotationTest,
       StoreLoadFetchesOnlyForNewNonEmptyKey) {
  // The store has no key yet when the command is rejected.
  SetStorePolicyKey({});
  StartService<NiceMock<MockJobFactory>>();
  server_.IssueCommand(Command().Build(), {});
  EXPECT_CALL(request_policy_refresh_, Run());
  EXPECT_TRUE(FetchRemoteCommands());
  FastForwardBy(kMaxRefreshDelay);
  testing::Mock::VerifyAndClearExpectations(&request_policy_refresh_);

  // Loading the empty key again does not fetch.
  store_.NotifyStoreLoaded();
  RunPendingTasks();
  EXPECT_EQ(FetchCount(), 1u);

  // The first non-empty key fetches. The command does not verify against this
  // key either, which requests a refresh for it.
  EXPECT_CALL(request_policy_refresh_, Run());
  SetStorePolicyKey(PolicyBuilder::GetPublicTestOtherKey());
  store_.NotifyStoreLoaded();
  FastForwardBy(kMaxRefreshDelay);
  testing::Mock::VerifyAndClearExpectations(&request_policy_refresh_);
  ASSERT_EQ(FetchCount(), 2u);
  EXPECT_EQ(cloud_policy_client_.fetch_reasons()[1],
            RemoteCommandsFetchReason::kPolicyKeyChanged);

  // Loading the unchanged or an empty key does not fetch.
  EXPECT_NO_CALLS(request_policy_refresh_, Run());
  store_.NotifyStoreLoaded();
  RunPendingTasks();
  SetStorePolicyKey({});
  store_.NotifyStoreLoaded();
  RunPendingTasks();
  EXPECT_EQ(FetchCount(), 2u);

  // A rejection while the store has no key does not request another refresh:
  // the service still waits for the rejected key to change.
  EXPECT_TRUE(FetchRemoteCommands());
  FastForwardBy(kMaxRefreshDelay);
  EXPECT_EQ(FetchCount(), 3u);

  // So the rejected key coming back does not fetch either.
  SetStorePolicyKey(PolicyBuilder::GetPublicTestOtherKey());
  store_.NotifyStoreLoaded();
  RunPendingTasks();
  EXPECT_EQ(FetchCount(), 3u);
}

TEST_P(RemoteCommandsServiceKeyRotationTest,
       NewPolicyKeyFetchesAndRunsCommand) {
  auto& job_factory = StartService<MockJobFactory>();
  server_.IssueCommand(Command().Build(), {});
  EXPECT_TRUE(FetchRemoteCommands());
  RunPendingTasks();
  ASSERT_EQ(FetchCount(), 1u);

  // The command verifies against the new key and runs. The key changed before
  // the policy refresh was due, so the refresh is not requested.
  EXPECT_NO_CALLS(request_policy_refresh_, Run());
  EXPECT_CALL(job_factory, BuildJobForType);
  InstallRotatedPolicyKey();
  RunPendingTasks();
  ASSERT_EQ(FetchCount(), 2u);
  EXPECT_EQ(cloud_policy_client_.fetch_reasons()[1],
            RemoteCommandsFetchReason::kPolicyKeyChanged);

  // Its result is uploaded.
  FastForwardBy(kMaxRefreshDelay);
  EXPECT_EQ(FetchCount(), 3u);
  EXPECT_EQ(server_.NumberOfCommandsPendingResult(), 0u);
  ExpectInvalidSignatureCount(1);
}

TEST_P(RemoteCommandsServiceKeyRotationTest, ValidCommandRunsBesideBadOne) {
  SetStorePolicyKey(PolicyBuilder::GetPublicTestKey());
  StartService<NiceMock<MockJobFactory>>();
  server_.IssueCommand(Command().SetSignature("random-signature").Build(), {});
  ServerResponseFuture valid_result;
  server_.IssueCommand(Command().Build(), valid_result.GetCallback());

  // The valid command runs, and its result is uploaded with one more fetch.
  // That fetch returns the bad command again, without another refresh.
  EXPECT_CALL(request_policy_refresh_, Run());
  EXPECT_TRUE(FetchRemoteCommands());
  FastForwardBy(kMaxRefreshDelay);
  ASSERT_TRUE(valid_result.IsReady());
  EXPECT_EQ(valid_result.Get().result(),
            em::RemoteCommandResult_ResultType_RESULT_SUCCESS);
  EXPECT_EQ(FetchCount(), 2u);
  ExpectInvalidSignatureCount(2);

  // Then nothing is fetched while the key does not change.
  FastForwardBy(base::Days(1));
  EXPECT_EQ(FetchCount(), 2u);
  EXPECT_EQ(server_.NumberOfCommandsPendingResult(), 1u);
}

TEST_P(RemoteCommandsServiceKeyRotationTest,
       OnePolicyRefreshPerRejectedPolicyKey) {
  StartService<NiceMock<MockJobFactory>>();
  // Signed with neither test key, so these fail before and after the change.
  server_.IssueCommand(Command().SetSignature("random-signature").Build(), {});
  server_.IssueCommand(Command().SetSignature("random-signature").Build(), {});

  // Two rejected commands in one response request one refresh.
  EXPECT_CALL(request_policy_refresh_, Run());
  EXPECT_TRUE(FetchRemoteCommands());
  FastForwardBy(kMaxRefreshDelay);
  testing::Mock::VerifyAndClearExpectations(&request_policy_refresh_);
  ExpectInvalidSignatureCount(2);

  // Another fetch rejects them against the same key: no further refresh.
  EXPECT_NO_CALLS(request_policy_refresh_, Run());
  EXPECT_TRUE(FetchRemoteCommands());
  FastForwardBy(kMaxRefreshDelay);
  testing::Mock::VerifyAndClearExpectations(&request_policy_refresh_);
  ExpectInvalidSignatureCount(4);

  // They are rejected against the new key too, which requests one refresh.
  EXPECT_CALL(request_policy_refresh_, Run());
  InstallRotatedPolicyKey();
  FastForwardBy(kMaxRefreshDelay);
  testing::Mock::VerifyAndClearExpectations(&request_policy_refresh_);
  EXPECT_EQ(FetchCount(), 3u);
  ExpectInvalidSignatureCount(6);
  EXPECT_TRUE(cloud_policy_client_.sent_results().empty());
}

TEST_P(RemoteCommandsServiceKeyRotationTest,
       KeyChangeDuringBadSignatureFetchTriggersFollowUpFetch) {
  auto& job_factory = StartService<MockJobFactory>();
  server_.IssueCommand(Command().Build(), {});
  EXPECT_CALL(request_policy_refresh_, Run());
  EXPECT_TRUE(FetchRemoteCommands());
  FastForwardBy(kMaxRefreshDelay);
  testing::Mock::VerifyAndClearExpectations(&request_policy_refresh_);
  ExpectInvalidSignatureCount(1);

  // Start another fetch, and load a different (still non-matching) key while
  // it is in flight. The in-flight fetch finishes with a bad signature, yet
  // the enqueued fetch from `OnStoreLoaded()` still runs afterwards.
  EXPECT_NO_CALLS(job_factory, BuildJobForType);
  EXPECT_TRUE(FetchRemoteCommands());
  SetStorePolicyKey({'n', 'e', 'w', '_', 'k', 'e', 'y'});
  store_.NotifyStoreLoaded();
  EXPECT_CALL(request_policy_refresh_, Run());
  RunPendingTasks();
  EXPECT_EQ(FetchCount(), 3u);
  ExpectInvalidSignatureCount(3);
  FastForwardBy(kMaxRefreshDelay);
  testing::Mock::VerifyAndClearExpectations(&request_policy_refresh_);

  // Once the rotated key arrives, the command runs.
  EXPECT_NO_CALLS(request_policy_refresh_, Run());
  EXPECT_CALL(job_factory, BuildJobForType);
  InstallRotatedPolicyKey();
  FastForwardBy(kMaxRefreshDelay);
  EXPECT_EQ(server_.NumberOfCommandsPendingResult(), 0u);
}

TEST_P(RemoteCommandsServiceKeyRotationTest,
       KeyChangeDuringNonEmptyFetchRunsCommandWithoutLooping) {
  auto& job_factory = StartService<MockJobFactory>();
  server_.IssueCommand(Command().Build(), {});
  EXPECT_CALL(request_policy_refresh_, Run());
  EXPECT_TRUE(FetchRemoteCommands());
  FastForwardBy(kMaxRefreshDelay);
  testing::Mock::VerifyAndClearExpectations(&request_policy_refresh_);
  ASSERT_EQ(FetchCount(), 1u);

  // Start a fetch that returns the pending command while the rotated key loads.
  // The in-flight fetch verifies and starts the command against the rotated
  // key, and the enqueued follow-up fetch receives the same in-progress command
  // as a duplicate without looping.
  EXPECT_TRUE(FetchRemoteCommands());
  EXPECT_NO_CALLS(request_policy_refresh_, Run());
  EXPECT_CALL(job_factory, BuildJobForType).Times(1);
  InstallRotatedPolicyKey();
  RunPendingTasks();
  EXPECT_EQ(FetchCount(), 3u);
  histogram_tester_.ExpectBucketCount(
      RemoteCommandsService::GetMetricNameReceivedRemoteCommand(GetScope()),
      RemoteCommandsService::MetricReceivedRemoteCommand::kDuplicated, 1);

  FastForwardBy(kMaxRefreshDelay);
  EXPECT_EQ(FetchCount(), 4u);
  EXPECT_EQ(server_.NumberOfCommandsPendingResult(), 0u);
}

TEST_P(RemoteCommandsServiceKeyRotationTest,
       ResponseWithoutBadCommandEndsWaitAndStopsRefreshTimer) {
  StartService<NiceMock<MockJobFactory>>();
  server_.IssueCommand(Command().Build(), {});
  EXPECT_TRUE(FetchRemoteCommands());
  RunPendingTasks();

  // The server returns no command before the policy refresh timer fires, e.g.
  // because the command expired. This stops the pending policy refresh and
  // ends the wait.
  EXPECT_NO_CALLS(request_policy_refresh_, Run());
  server_.OnNextFetchCommandsCallReturnNothing();
  EXPECT_TRUE(FetchRemoteCommands());
  FastForwardBy(kMaxRefreshDelay);
  testing::Mock::VerifyAndClearExpectations(&request_policy_refresh_);

  // A later rejection against the same key is a new incident.
  EXPECT_CALL(request_policy_refresh_, Run());
  EXPECT_TRUE(FetchRemoteCommands());
  FastForwardBy(kMaxRefreshDelay);
  testing::Mock::VerifyAndClearExpectations(&request_policy_refresh_);
  EXPECT_EQ(FetchCount(), 3u);
}

TEST_P(RemoteCommandsServiceKeyRotationTest,
       StoreDestructionStopsRefreshTimerAndUnsubscribes) {
  auto local_store =
      CreateLocalStoreWithKey(PolicyBuilder::GetPublicTestOtherKey());
  auto service = CreateServiceWithStore(
      std::make_unique<NiceMock<MockJobFactory>>(), local_store.get());

  server_.IssueCommand(Command().Build(), {});
  EXPECT_TRUE(service->FetchRemoteCommands(RemoteCommandsFetchReason::kTest));
  RunPendingTasks();
  ExpectInvalidSignatureCount(1);

  // Destroying the store resets wait state, stops `policy_refresh_timer_`,
  // unsubscribes cleanly, and prevents further fetches.
  local_store.reset();
  EXPECT_NO_CALLS(request_policy_refresh_, Run());
  FastForwardBy(kMaxRefreshDelay);
  EXPECT_FALSE(service->FetchRemoteCommands(RemoteCommandsFetchReason::kTest));
  EXPECT_EQ(FetchCount(), 1u);
  service.reset();
}

TEST_P(RemoteCommandsServiceKeyRotationTest,
       StoreDestructionDuringInFlightFetch) {
  auto local_store = CreateLocalStoreWithKey(PolicyBuilder::GetPublicTestKey());
  auto job_factory = std::make_unique<MockJobFactory>();
  auto* job_factory_ptr = job_factory.get();
  auto service =
      CreateServiceWithStore(std::move(job_factory), local_store.get());

  server_.IssueCommand(Command().Build(), {});
  EXPECT_CALL(*job_factory_ptr, BuildJobForType).Times(0);
  EXPECT_TRUE(service->FetchRemoteCommands(RemoteCommandsFetchReason::kTest));
  EXPECT_FALSE(
      service->FetchRemoteCommands(RemoteCommandsFetchReason::kInvalidation));

  // Destroy the store while the fetch is in flight and another fetch is
  // enqueued. Completing the in-flight fetch ignores returned commands cleanly
  // and does not start the enqueued fetch.
  local_store.reset();
  RunPendingTasks();
  EXPECT_EQ(FetchCount(), 1u);
  service.reset();
}

TEST_P(RemoteCommandsServiceKeyRotationTest,
       FailedFetchDuringWaitPreservesStateAndTimer) {
  auto& job_factory = StartService<MockJobFactory>();
  server_.IssueCommand(Command().Build(), {});
  EXPECT_TRUE(FetchRemoteCommands());
  RunPendingTasks();

  // A failed fetch does not end the wait or stop the pending refresh timer.
  cloud_policy_client_.SetNextFetchStatus(DM_STATUS_REQUEST_FAILED);
  EXPECT_TRUE(FetchRemoteCommands());
  RunPendingTasks();

  EXPECT_CALL(request_policy_refresh_, Run());
  FastForwardBy(kMaxRefreshDelay);
  testing::Mock::VerifyAndClearExpectations(&request_policy_refresh_);

  // A subsequent key rotation still recovers and runs the command.
  EXPECT_CALL(job_factory, BuildJobForType);
  InstallRotatedPolicyKey();
  FastForwardBy(kMaxRefreshDelay);
  EXPECT_EQ(server_.NumberOfCommandsPendingResult(), 0u);
}

TEST_P(RemoteCommandsServiceKeyRotationTest,
       CleanResponseEndsWaitAndStopsRefreshTimer) {
  SetStorePolicyKey(PolicyBuilder::GetPublicTestKey());
  StartService<NiceMock<MockJobFactory>>();

  auto trigger_bad_signature = [&]() {
    TestingRemoteCommandsServer bad_server;
    bad_server.SetClock(mock_task_runner_->GetMockTickClock());
    bad_server.IssueCommand(Command().SetSignature("random-signature").Build(),
                            {});
    cloud_policy_client_.set_server(&bad_server);
    EXPECT_TRUE(FetchRemoteCommands());
    RunPendingTasks();
    cloud_policy_client_.set_server(&server_);
  };

  // A clean response containing a valid command (with the bad command no longer
  // returned) ends the wait and cancels the pending policy refresh.
  trigger_bad_signature();
  ServerResponseFuture valid_result;
  server_.IssueCommand(Command().Build(), valid_result.GetCallback());
  EXPECT_NO_CALLS(request_policy_refresh_, Run());
  EXPECT_TRUE(FetchRemoteCommands());
  FastForwardBy(kMaxRefreshDelay);
  testing::Mock::VerifyAndClearExpectations(&request_policy_refresh_);
  ASSERT_TRUE(valid_result.IsReady());
  EXPECT_EQ(valid_result.Get().result(),
            em::RemoteCommandResult_ResultType_RESULT_SUCCESS);

  // A later rejection against the same key is treated as a new incident.
  EXPECT_CALL(request_policy_refresh_, Run());
  trigger_bad_signature();
  FastForwardBy(kMaxRefreshDelay);
  testing::Mock::VerifyAndClearExpectations(&request_policy_refresh_);

  // Reset the wait via an empty response, then verify a non-signature
  // rejection (wrong target device id) also ends the wait and stops the timer.
  // (`TestingRemoteCommandsServer` enforces `commands_.size() == 1` for
  // `command_id == -1` results, so this cannot share a response with the valid
  // command above.)
  EXPECT_TRUE(FetchRemoteCommands());
  RunPendingTasks();
  trigger_bad_signature();
  ServerResponseFuture wrong_target_result;
  server_.IssueCommand(Command().SetTargetDeviceId("wrong-device-id").Build(),
                       wrong_target_result.GetCallback());
  EXPECT_NO_CALLS(request_policy_refresh_, Run());
  EXPECT_TRUE(FetchRemoteCommands());
  FastForwardBy(kMaxRefreshDelay);
  testing::Mock::VerifyAndClearExpectations(&request_policy_refresh_);
  ASSERT_TRUE(wrong_target_result.IsReady());
  EXPECT_EQ(wrong_target_result.Get().result(),
            em::RemoteCommandResult_ResultType_RESULT_IGNORED);

  // A later signature failure against the same key is treated as a new
  // incident.
  EXPECT_CALL(request_policy_refresh_, Run());
  trigger_bad_signature();
  FastForwardBy(kMaxRefreshDelay);
  testing::Mock::VerifyAndClearExpectations(&request_policy_refresh_);
}

TEST_P(RemoteCommandsServiceKeyRotationTest,
       FailedPostKeyChangeFetchDoesNotRetryAndLaterFetchRecovers) {
  auto& job_factory = StartService<MockJobFactory>();
  server_.IssueCommand(Command().Build(), {});
  EXPECT_CALL(request_policy_refresh_, Run());
  EXPECT_TRUE(FetchRemoteCommands());
  FastForwardBy(kMaxRefreshDelay);
  testing::Mock::VerifyAndClearExpectations(&request_policy_refresh_);
  ASSERT_EQ(FetchCount(), 1u);

  // When the policy key changes, the service exits the wait and fetches once.
  // If that fetch fails, it does not retry and a further key change does not
  // re-fetch.
  cloud_policy_client_.SetNextFetchStatus(DM_STATUS_REQUEST_FAILED);
  EXPECT_NO_CALLS(request_policy_refresh_, Run());
  EXPECT_NO_CALLS(job_factory, BuildJobForType);
  InstallRotatedPolicyKey();
  FastForwardBy(base::Days(1));
  ASSERT_EQ(FetchCount(), 2u);
  EXPECT_EQ(cloud_policy_client_.fetch_reasons()[1],
            RemoteCommandsFetchReason::kPolicyKeyChanged);

  SetStorePolicyKey({'o', 't', 'h', 'e', 'r', '_', 'k', 'e', 'y'});
  store_.NotifyStoreLoaded();
  RunPendingTasks();
  EXPECT_EQ(FetchCount(), 2u);

  // A later unrelated fetch recovers and runs the command against the rotated
  // key.
  SetStorePolicyKey(PolicyBuilder::GetPublicTestKey());
  store_.NotifyStoreLoaded();
  EXPECT_CALL(job_factory, BuildJobForType);
  EXPECT_TRUE(remote_commands_service_->FetchRemoteCommands(
      RemoteCommandsFetchReason::kInvalidation));
  FastForwardBy(kMaxRefreshDelay);
  EXPECT_EQ(server_.NumberOfCommandsPendingResult(), 0u);
}

TEST_P(RemoteCommandsServiceKeyRotationTest,
       FeatureDisabledSendsIgnoredResultAndFetchesAgain) {
  feature_list_.Reset();
  feature_list_.InitAndDisableFeature(
      features::kRemoteCommandsRetryOnPolicyKeyChange);
  auto& job_factory = StartService<MockJobFactory>();
  ServerResponseFuture response_future;
  server_.IssueCommand(Command().Build(), response_future.GetCallback());

  EXPECT_NO_CALLS(job_factory, BuildJobForType);
  EXPECT_NO_CALLS(request_policy_refresh_, Run());
  EXPECT_TRUE(FetchRemoteCommands());

  // Sent right away, with a fetch of its own.
  RunPendingTasks();
  EXPECT_EQ(FetchCount(), 2u);
  ASSERT_TRUE(response_future.IsReady());
  EXPECT_EQ(response_future.Get().result(),
            em::RemoteCommandResult_ResultType_RESULT_IGNORED);
  EXPECT_EQ(response_future.Get().command_id(), -1);
  EXPECT_EQ(cloud_policy_client_.fetch_reasons()[1],
            RemoteCommandsFetchReason::kUploadExecutionResults);

  // A key change does not fetch.
  InstallRotatedPolicyKey();
  FastForwardBy(kMaxRefreshDelay);
  EXPECT_EQ(FetchCount(), 2u);
}

class RemoteCommandsServiceHistogramTest : public RemoteCommandsServiceTest {
 protected:
  using MetricReceivedRemoteCommand =
      RemoteCommandsService::MetricReceivedRemoteCommand;

  RemoteCommandsServiceHistogramTest() {
    StartServiceWith<NiceMock<MockJobFactory>>();
  }

  std::string GetMetricNameReceived() {
    return RemoteCommandsService::GetMetricNameReceivedRemoteCommand(
        GetScope());
  }

  std::string GetMetricNameExecuted() {
    return RemoteCommandsService::GetMetricNameExecutedRemoteCommand(
        GetScope(), em::RemoteCommand_Type_COMMAND_ECHO_TEST);
  }

  void ExpectReceivedCommandsMetrics(
      const std::vector<MetricReceivedRemoteCommand>& metrics) {
    for (const auto& metric : metrics) {
      histogram_tester_.ExpectBucketCount(GetMetricNameReceived(), metric, 1);
    }
    histogram_tester_.ExpectTotalCount(GetMetricNameReceived(), metrics.size());
  }

  void ExpectExecutedCommandsMetrics(
      const std::vector<RemoteCommandJob::Status>& metrics) {
    for (const auto& metric : metrics) {
      histogram_tester_.ExpectBucketCount(GetMetricNameExecuted(), metric, 1);
    }
    histogram_tester_.ExpectTotalCount(GetMetricNameExecuted(), metrics.size());
  }

 private:
  base::HistogramTester histogram_tester_;
};

TEST_P(RemoteCommandsServiceHistogramTest, WhenNoCommandsNothingRecorded) {
  EXPECT_TRUE(FetchRemoteCommands());
  FlushAllTasks();

  ExpectReceivedCommandsMetrics({});
  ExpectExecutedCommandsMetrics({});
}

TEST_P(RemoteCommandsServiceHistogramTest,
       WhenReceivedCommandOfUnknownTypeRecordUnknownType) {
  server_.IssueCommand(Command().ClearCommandType().Build(), {});
  EXPECT_TRUE(FetchRemoteCommands());
  FlushAllTasks();

  ExpectReceivedCommandsMetrics({MetricReceivedRemoteCommand::kUnknownType});
  ExpectExecutedCommandsMetrics({});
}

TEST_P(RemoteCommandsServiceHistogramTest,
       WhenReceivedCommandWithoutIdRecordInvalid) {
  server_.IssueCommand(Command().ClearCommandId().Build(), {});
  EXPECT_TRUE(FetchRemoteCommands());
  FlushAllTasks();

  ExpectReceivedCommandsMetrics({MetricReceivedRemoteCommand::kInvalid});
  ExpectExecutedCommandsMetrics({});
}

TEST_P(RemoteCommandsServiceHistogramTest,
       WhenReceivedExistingCommandRecordDuplicated) {
  server_.IssueCommand(Command().SetCommandId(222).Build(), {});
  EXPECT_TRUE(FetchRemoteCommands());
  FlushAllTasks();

  server_.IssueCommand(Command().SetCommandId(222).Build(), {});
  EXPECT_TRUE(FetchRemoteCommands());
  FlushAllTasks();

  ExpectReceivedCommandsMetrics({MetricReceivedRemoteCommand::kCommandEchoTest,
                                 MetricReceivedRemoteCommand::kDuplicated});
  ExpectExecutedCommandsMetrics({RemoteCommandJob::SUCCEEDED});
}

TEST_P(RemoteCommandsServiceHistogramTest,
       WhenCannotBuildJobRecordInvalidScope) {
  auto& job_factory = StartServiceWith<MockJobFactory>();
  EXPECT_CALL(job_factory, BuildJobForType).WillOnce(Return(nullptr));

  server_.IssueCommand(Command().Build(), {});
  EXPECT_TRUE(FetchRemoteCommands());
  FlushAllTasks();

  ExpectReceivedCommandsMetrics({MetricReceivedRemoteCommand::kInvalidScope});
  ExpectExecutedCommandsMetrics({});
}

TEST_P(RemoteCommandsServiceHistogramTest,
       WhenReceivedInvalidSignatureRecordInvalidSignature) {
  server_.IssueCommand(Command().SetSignature("wrong-signature").Build(), {});
  EXPECT_TRUE(FetchRemoteCommands());
  FlushAllTasks();

  ExpectReceivedCommandsMetrics(
      {MetricReceivedRemoteCommand::kInvalidSignature});
  ExpectExecutedCommandsMetrics({});
}

TEST_P(RemoteCommandsServiceHistogramTest,
       WhenReceivedInvalidPolicyDataRecordInvalid) {
  server_.IssueCommand(Command().SetPolicyType("random-policy-type").Build(),
                       {});
  EXPECT_TRUE(FetchRemoteCommands());
  FlushAllTasks();

  ExpectExecutedCommandsMetrics({});
}

TEST_P(RemoteCommandsServiceHistogramTest,
       WhenReceivedInvalidTargetDeviceRecordInvalid) {
  server_.IssueCommand(Command().SetTargetDeviceId("invalid-device-id").Build(),
                       {});
  EXPECT_TRUE(FetchRemoteCommands());
  FlushAllTasks();

  ExpectReceivedCommandsMetrics({MetricReceivedRemoteCommand::kInvalid});
  ExpectExecutedCommandsMetrics({});
}

TEST_P(RemoteCommandsServiceHistogramTest,
       WhenReceivedInvalidCommandRecordInvalid) {
  server_.IssueCommand(Command().SetPolicyValue("wrong-value").Build(), {});
  EXPECT_TRUE(FetchRemoteCommands());
  FlushAllTasks();

  ExpectReceivedCommandsMetrics({MetricReceivedRemoteCommand::kInvalid});
  ExpectExecutedCommandsMetrics({});
}

TEST_P(RemoteCommandsServiceHistogramTest, WhenReceivedValidCommandRecordType) {
  server_.IssueCommand(Command().Build(), {});
  EXPECT_TRUE(FetchRemoteCommands());
  FlushAllTasks();

  ExpectReceivedCommandsMetrics(
      {MetricReceivedRemoteCommand::kCommandEchoTest});
  ExpectExecutedCommandsMetrics({RemoteCommandJob::SUCCEEDED});
}

INSTANTIATE_TEST_SUITE_P(RemoteCommandsServiceTestInstance,
                         RemoteCommandsServiceTest,
                         testing::Values(PolicyInvalidationScope::kUser,
                                         PolicyInvalidationScope::kDevice,
                                         PolicyInvalidationScope::kCBCM));

INSTANTIATE_TEST_SUITE_P(RemoteCommandsServiceKeyRotationTestInstance,
                         RemoteCommandsServiceKeyRotationTest,
                         testing::Values(PolicyInvalidationScope::kUser,
                                         PolicyInvalidationScope::kDevice,
                                         PolicyInvalidationScope::kCBCM));

INSTANTIATE_TEST_SUITE_P(RemoteCommandsServiceHistogramTestInstance,
                         RemoteCommandsServiceHistogramTest,
                         testing::Values(PolicyInvalidationScope::kUser,
                                         PolicyInvalidationScope::kDevice,
                                         PolicyInvalidationScope::kCBCM));
}  // namespace policy
