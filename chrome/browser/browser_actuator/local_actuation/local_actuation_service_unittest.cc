// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browser_actuator/local_actuation/local_actuation_service.h"

#include <mach/mach.h>
#include <mach/message.h>
#include <servers/bootstrap.h>

#include <cstdint>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/apple/scoped_mach_port.h"
#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/path_service.h"
#include "base/strings/strcat.h"
#include "base/task/execution_fence.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/scoped_path_override.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/unguessable_token.h"
#include "chrome/browser/browser_actuator/local_actuation/local_actuation_names.h"
#include "chrome/browser/browser_actuator/local_actuation/local_actuation_service_name.h"
#include "chrome/browser/browser_actuator/local_actuation/local_actuation_wire_format.h"
#include "chrome/browser/browser_actuator/local_actuation/mach_request_server.h"
#include "chrome/browser/browser_actuator/local_actuation/mach_test_client.h"
#include "chrome/browser/browser_actuator/local_actuation/peer_verifier.h"
#include "chrome/common/chrome_paths.h"
#include "components/browser_actuator/local_actuation/proto/local_actuation_ipc.pb.h"
#include "components/browser_actuator/public/features.h"
#include "crypto/apple/scoped_fake_keychain_v2.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace browser_actuator {
namespace {

constexpr uint8_t kChromePlist[] = {'<', 'p', 'l', 'i', 's', 't', '>'};

class AcceptingPeerVerifier : public PeerVerifier {
 public:
  bool Verify(audit_token_t audit_token,
              base::span<const uint8_t> info_plist) const override {
    return true;
  }
};

std::unique_ptr<MachRequestServer> CreateTestServer(
    const std::string& bootstrap_name,
    scoped_refptr<base::SequencedTaskRunner> request_task_runner,
    MachRequestServer::RequestCallback on_request) {
  return MachRequestServer::CreateForTesting(
      bootstrap_name, std::make_unique<AcceptingPeerVerifier>(),
      std::move(request_task_runner), std::move(on_request),
      std::vector<uint8_t>(std::begin(kChromePlist), std::end(kChromePlist)));
}

class LocalActuationServiceTest : public testing::Test {
 protected:
  void TearDown() override {
    service_.reset();
    // Let `SequenceBound` finish destroying the server and releasing its
    // bootstrap receive right before the test environment goes away.
    task_environment_.RunUntilIdle();
  }

  void StartService() {
    base::FilePath expected_user_data_dir;
    ASSERT_TRUE(
        base::PathService::Get(chrome::DIR_USER_DATA, &expected_user_data_dir));

    base::test::TestFuture<bool> started;
    service_ = LocalActuationService::CreateForTesting(
        base::BindOnce(
            [](std::string name, base::FilePath expected_dir,
               const base::FilePath& user_data_dir,
               scoped_refptr<base::SequencedTaskRunner> request_task_runner,
               MachRequestServer::RequestCallback on_request) {
              EXPECT_EQ(user_data_dir, expected_dir);
              return CreateTestServer(name, std::move(request_task_runner),
                                      std::move(on_request));
            },
            bootstrap_name_, expected_user_data_dir),
        started.GetCallback());
    ASSERT_TRUE(started.Get());

    kern_return_t kr = bootstrap_look_up(
        bootstrap_port, bootstrap_name_.c_str(),
        base::apple::ScopedMachSendRight::Receiver(service_port_).get());
    ASSERT_EQ(kr, KERN_SUCCESS);
  }

  MachClientResult Send(const LocalActuationRequest& request) {
    static constexpr std::string_view kCallerPlist = "<plist>caller</plist>";
    return SendLocalActuationRequestOnThreadPool(service_port_.get(),
                                                 kCallerPlist, request);
  }

  base::test::ScopedFeatureList feature_list_{
      kBrowserActuatorLocalActuationService};
  // The fake keychain reports its own access group as the binary's
  // entitlement.
  std::optional<crypto::apple::ScopedFakeKeychainV2> fake_keychain_{
      std::in_place, kLocalActuationKeychainAccessGroup};
  base::test::TaskEnvironment task_environment_;
  base::ScopedPathOverride user_data_dir_override_{chrome::DIR_USER_DATA};
  const std::string bootstrap_name_ =
      base::StrCat({"org.chromium.local-actuation.service-test.",
                    base::UnguessableToken::Create().ToString()});
  base::apple::ScopedMachSendRight service_port_;
  std::unique_ptr<LocalActuationService> service_;
};

TEST_F(LocalActuationServiceTest, HelloRequestIsAnswered) {
  StartService();
  ASSERT_TRUE(service_port_.is_valid());

  LocalActuationRequest request;
  request.mutable_hello();
  MachClientResult result = Send(request);

  EXPECT_EQ(result.send_result, MACH_MSG_SUCCESS);
  ASSERT_EQ(result.receive_result, MACH_MSG_SUCCESS);
  EXPECT_EQ(result.msgh_id, kLocalActuationReplyMsgId);
  EXPECT_EQ(result.chrome_info_plist,
            std::string(std::begin(kChromePlist), std::end(kChromePlist)));
  ASSERT_TRUE(result.response.has_value());
  EXPECT_EQ(result.response->result_case(), LocalActuationResponse::kHello);
}

TEST_F(LocalActuationServiceTest,
       UnimplementedMethodsReturnUnsupportedRequest) {
  StartService();
  ASSERT_TRUE(service_port_.is_valid());

  {
    LocalActuationRequest request;
    request.mutable_ensure_profile_window()->set_profile_dir("Default");
    MachClientResult result = Send(request);
    ASSERT_EQ(result.receive_result, MACH_MSG_SUCCESS);
    ASSERT_TRUE(result.response.has_value());
    ASSERT_EQ(result.response->result_case(), LocalActuationResponse::kError);
    EXPECT_EQ(result.response->error(),
              LocalActuationResponse::UNSUPPORTED_REQUEST);
  }

  {
    LocalActuationRequest request;
    request.mutable_focus_actuated_tab()->set_profile_dir("Default");
    request.mutable_focus_actuated_tab()->set_conversation_id("conv-1");
    MachClientResult result = Send(request);
    ASSERT_EQ(result.receive_result, MACH_MSG_SUCCESS);
    ASSERT_TRUE(result.response.has_value());
    ASSERT_EQ(result.response->result_case(), LocalActuationResponse::kError);
    EXPECT_EQ(result.response->error(),
              LocalActuationResponse::UNSUPPORTED_REQUEST);
  }
}

TEST_F(LocalActuationServiceTest, ReportsWhenServerIsNotCreated) {
  base::test::TestFuture<bool> started;
  service_ = LocalActuationService::CreateForTesting(
      base::BindOnce(
          [](const base::FilePath& user_data_dir,
             scoped_refptr<base::SequencedTaskRunner> request_task_runner,
             MachRequestServer::RequestCallback on_request)
              -> std::unique_ptr<MachRequestServer> { return nullptr; }),
      started.GetCallback());
  EXPECT_FALSE(started.Get());
}

TEST_F(LocalActuationServiceTest, DestroyingServiceFreesBootstrapName) {
  StartService();

  // Registration fails while another server holds the name.
  ASSERT_FALSE(CreateTestServer(bootstrap_name_,
                                base::SequencedTaskRunner::GetCurrentDefault(),
                                base::DoNothing()));

  service_.reset();
  task_environment_.RunUntilIdle();

  EXPECT_TRUE(CreateTestServer(bootstrap_name_,
                               base::SequencedTaskRunner::GetCurrentDefault(),
                               base::DoNothing()));
}

TEST_F(LocalActuationServiceTest, DestroyingServiceBeforeItStartsFreesName) {
  base::test::TestFuture<bool> started;
  {
    // Keeps the factory from running until the service is destroyed.
    base::ScopedThreadPoolExecutionFence fence;
    service_ = LocalActuationService::CreateForTesting(
        base::BindOnce(
            [](std::string name, const base::FilePath& user_data_dir,
               scoped_refptr<base::SequencedTaskRunner> request_task_runner,
               MachRequestServer::RequestCallback on_request) {
              return CreateTestServer(name, std::move(request_task_runner),
                                      std::move(on_request));
            },
            bootstrap_name_),
        started.GetCallback());
    service_.reset();
  }

  EXPECT_TRUE(started.Get());
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(CreateTestServer(bootstrap_name_,
                               base::SequencedTaskRunner::GetCurrentDefault(),
                               base::DoNothing()));
}

TEST_F(LocalActuationServiceTest, DestroyingServiceDropsQueuedRequest) {
  // The factory creates no server; it hands the test what the service would
  // give one.
  scoped_refptr<base::SequencedTaskRunner> request_task_runner;
  MachRequestServer::RequestCallback on_request;
  base::test::TestFuture<bool> started;
  service_ = LocalActuationService::CreateForTesting(
      base::BindOnce(
          [](scoped_refptr<base::SequencedTaskRunner>* out_task_runner,
             MachRequestServer::RequestCallback* out_on_request,
             const base::FilePath& user_data_dir,
             scoped_refptr<base::SequencedTaskRunner> task_runner,
             MachRequestServer::RequestCallback callback)
              -> std::unique_ptr<MachRequestServer> {
            *out_task_runner = std::move(task_runner);
            *out_on_request = std::move(callback);
            return nullptr;
          },
          &request_task_runner, &on_request),
      started.GetCallback());
  ASSERT_FALSE(started.Get());
  ASSERT_TRUE(request_task_runner);
  ASSERT_TRUE(on_request);

  bool replied = false;
  bool reply_destroyed = false;
  MachRequestServer::ReplyCallback reply = base::BindOnce(
      [](bool* replied, base::ScopedClosureRunner on_destroyed,
         LocalActuationResponse response) { *replied = true; },
      &replied,
      base::ScopedClosureRunner(base::BindOnce(
          [](bool* destroyed) { *destroyed = true; }, &reply_destroyed)));
  LocalActuationRequest request;
  request.mutable_hello();
  request_task_runner->PostTask(
      FROM_HERE,
      base::BindOnce(on_request, std::move(request), std::move(reply)));

  service_.reset();
  task_environment_.RunUntilIdle();

  EXPECT_FALSE(replied);
  EXPECT_TRUE(reply_destroyed);
}

TEST_F(LocalActuationServiceTest, MaybeCreateReturnsNullWhenFeatureDisabled) {
  base::test::ScopedFeatureList disabled;
  disabled.InitAndDisableFeature(kBrowserActuatorLocalActuationService);
  EXPECT_FALSE(LocalActuationService::MaybeCreate());
}

TEST_F(LocalActuationServiceTest, MaybeCreateReturnsNullWithoutEntitlement) {
  fake_keychain_.emplace("TEAMID.com.example.other-group");
  EXPECT_FALSE(LocalActuationService::MaybeCreate());
}

TEST_F(LocalActuationServiceTest, MaybeCreateRegistersInstallIdAsName) {
  base::FilePath user_data_dir;
  ASSERT_TRUE(base::PathService::Get(chrome::DIR_USER_DATA, &user_data_dir));

  service_ = LocalActuationService::MaybeCreate();
  ASSERT_TRUE(service_);
  task_environment_.RunUntilIdle();

  base::apple::ScopedMachSendRight port;
  kern_return_t kr = bootstrap_look_up(
      bootstrap_port, GetLocalActuationInstallId(user_data_dir).c_str(),
      base::apple::ScopedMachSendRight::Receiver(port).get());
  EXPECT_EQ(kr, KERN_SUCCESS) << bootstrap_strerror(kr);
}

}  // namespace
}  // namespace browser_actuator
