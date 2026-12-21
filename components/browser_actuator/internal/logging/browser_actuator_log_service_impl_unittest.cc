// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/browser_actuator/internal/logging/browser_actuator_log_service_impl.h"

#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/protobuf_matchers.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "base/uuid.h"
#include "build/build_config.h"
#include "components/browser_actuator/internal/logging/record_logs_client.h"
#include "components/browser_actuator/public/proto/browser_actuator_flow.pb.h"
#include "components/browser_actuator/public/proto/logging_service.pb.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/signin/public/identity_manager/primary_account_change_event.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace browser_actuator {
namespace {

using ::base::test::EqualsProto;
using ::testing::IsEmpty;
using ::testing::Pointwise;
using ::testing::SizeIs;

constexpr char kEndpoint[] = "https://example.com/v1:recordLogs?alt=proto";
constexpr char kSessionId[] = "session-1";
constexpr char kChromeVersion[] = "1.2.3.4";
constexpr int32_t kTaskId = 42;
constexpr BrowserActuatorClient kClient = BROWSER_ACTUATOR_CLIENT_UNSPECIFIED;

// What the service passed to its client. Outlives the client, so tests can read
// it after the service destroys the client.
struct ClientRecord {
  std::vector<RecordLogsRequest> uploads;
  raw_ptr<RecordLogsClient> client = nullptr;
  bool destroyed = false;
};

// Records each request, then forwards it to the real `RecordLogsClient`, so
// that tests can check pending requests and their cancellation.
class SpyRecordLogsClient : public RecordLogsClient {
 public:
  SpyRecordLogsClient(
      scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
      signin::IdentityManager* identity_manager,
      ClientRecord* record)
      : RecordLogsClient(std::move(url_loader_factory),
                         identity_manager,
                         GURL(kEndpoint),
                         TRAFFIC_ANNOTATION_FOR_TESTS),
        record_(record) {
    record_->client = this;
  }

  ~SpyRecordLogsClient() override {
    // Clears the pointer first, because `record_` outlives this client.
    record_->client = nullptr;
    record_->destroyed = true;
  }

  // RecordLogsClient:
  void RecordLogs(const RecordLogsRequest& request,
                  RecordLogsCallback callback) override {
    record_->uploads.push_back(request);
    RecordLogsClient::RecordLogs(request, std::move(callback));
  }

 private:
  raw_ptr<ClientRecord> record_;
};

std::vector<BrowserActuatorFlow> CreateFlows(int count) {
  std::vector<BrowserActuatorFlow> flows(count);
  for (int i = 0; i < count; ++i) {
    flows[i].mutable_start_walltime()->set_seconds(100 + i);
    flows[i].set_platform(BrowserActuatorFlow::PLATFORM_DESKTOP);
    flows[i].add_steps()->set_type(
        BrowserActuatorFlow::Step::ACTUATION_TURN_FLOW_START);
  }
  return flows;
}

class BrowserActuatorLogServiceImplTest : public testing::Test {
 protected:
  BrowserActuatorLogServiceImplTest() { CreateService(kChromeVersion); }

  void CreateService(std::string chrome_version) {
    service_.reset();
    record_ = ClientRecord();
    service_ = std::make_unique<BrowserActuatorLogServiceImpl>(
        std::make_unique<SpyRecordLogsClient>(test_shared_loader_factory_,
                                              identity_env_->identity_manager(),
                                              &record_),
        std::move(chrome_version), identity_env_->identity_manager(),
        base::BindRepeating(
            &BrowserActuatorLogServiceImplTest::IsMetricsReportingEnabled,
            base::Unretained(this)));
  }

  bool IsMetricsReportingEnabled() const { return metrics_reporting_enabled_; }

  void Record(std::string_view session_id,
              std::optional<int32_t> task_id,
              std::vector<BrowserActuatorFlow> flows) {
    service_->RecordFlows(session_id, task_id, kClient, std::move(flows));
  }

  void RecordOneFlow(std::optional<int32_t> task_id = kTaskId) {
    Record(kSessionId, task_id, CreateFlows(1));
  }

  // Signs in, so that the client accepts requests and issues access tokens.
  void SignIn(std::string_view email = "user@example.com") {
    identity_env_->MakePrimaryAccountAvailable(std::string(email),
                                               signin::ConsentLevel::kSignin);
    identity_env_->SetAutomaticIssueOfAccessTokens(true);
  }

  // Records one flow and waits until its request reaches the network.
  void RecordOneFlowAndWaitForNetworkRequest() {
    RecordOneFlow();
    // Avoid `NumPending()` inside `RunUntil()`, since `NumPending()` spins a
    // nested `RunLoop` that times out under iOS's `CFRunLoop` idle observer.
    ASSERT_TRUE(base::test::RunUntil([&] {
      return test_url_loader_factory_.pending_requests()->size() == 1u;
    }));
    ASSERT_EQ(1, test_url_loader_factory_.NumPending());
    ASSERT_TRUE(record_.client);
    ASSERT_EQ(1u, record_.client->GetPendingRequestsCountForTesting());
  }

  base::test::TaskEnvironment task_environment_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  scoped_refptr<network::SharedURLLoaderFactory> test_shared_loader_factory_ =
      base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
          &test_url_loader_factory_);
  std::unique_ptr<signin::IdentityTestEnvironment> identity_env_ =
      std::make_unique<signin::IdentityTestEnvironment>(
          &test_url_loader_factory_);
  bool metrics_reporting_enabled_ = true;
  ClientRecord record_;
  std::unique_ptr<BrowserActuatorLogServiceImpl> service_;
};

TEST_F(BrowserActuatorLogServiceImplTest, PopulatesRequestEnvelope) {
  RecordOneFlow();

  ASSERT_THAT(record_.uploads, SizeIs(1));
  const RecordLogsRequest& request = record_.uploads[0];
  EXPECT_EQ(kSessionId, request.session_id());
  EXPECT_EQ(kChromeVersion, request.chrome_version());
  ASSERT_TRUE(request.has_task_id());
  EXPECT_EQ(kTaskId, request.task_id());
  // Set explicitly, even for the default enum value.
  ASSERT_TRUE(request.has_browser_actuator_client());
  EXPECT_EQ(kClient, request.browser_actuator_client());
  EXPECT_THAT(request.flows(), SizeIs(1));
}

TEST_F(BrowserActuatorLogServiceImplTest, PreservesFlowsInOrder) {
  const std::vector<BrowserActuatorFlow> flows = CreateFlows(3);

  Record(kSessionId, kTaskId, flows);

  ASSERT_THAT(record_.uploads, SizeIs(1));
  EXPECT_THAT(record_.uploads[0].flows(), Pointwise(EqualsProto(), flows));
}

TEST_F(BrowserActuatorLogServiceImplTest, OmitsTaskIdWhenAbsent) {
  RecordOneFlow(/*task_id=*/std::nullopt);

  ASSERT_THAT(record_.uploads, SizeIs(1));
  EXPECT_FALSE(record_.uploads[0].has_task_id());
}

// 0 is a valid task ID, not a missing one.
TEST_F(BrowserActuatorLogServiceImplTest, KeepsZeroTaskId) {
  RecordOneFlow(/*task_id=*/0);

  ASSERT_THAT(record_.uploads, SizeIs(1));
  ASSERT_TRUE(record_.uploads[0].has_task_id());
  EXPECT_EQ(0, record_.uploads[0].task_id());
}

TEST_F(BrowserActuatorLogServiceImplTest, OmitsEmptyChromeVersion) {
  CreateService(/*chrome_version=*/"");

  RecordOneFlow();

  ASSERT_THAT(record_.uploads, SizeIs(1));
  EXPECT_FALSE(record_.uploads[0].has_chrome_version());
}

// The server drops duplicate uploads by `request_id`, so each call needs a new
// ID.
TEST_F(BrowserActuatorLogServiceImplTest, RequestIdsAreUniqueUuids) {
  constexpr size_t kCount = 10;
  for (size_t i = 0; i < kCount; ++i) {
    RecordOneFlow();
  }

  ASSERT_THAT(record_.uploads, SizeIs(kCount));
  std::set<std::string> ids;
  for (const RecordLogsRequest& request : record_.uploads) {
    EXPECT_TRUE(base::Uuid::ParseLowercase(request.request_id()).is_valid())
        << request.request_id();
    ids.insert(request.request_id());
  }
  EXPECT_THAT(ids, SizeIs(kCount));
}

TEST_F(BrowserActuatorLogServiceImplTest, IgnoresEmptySessionId) {
  Record(/*session_id=*/"", kTaskId, CreateFlows(1));

  EXPECT_THAT(record_.uploads, IsEmpty());
}

TEST_F(BrowserActuatorLogServiceImplTest, IgnoresEmptyFlows) {
  Record(kSessionId, kTaskId, /*flows=*/{});

  EXPECT_THAT(record_.uploads, IsEmpty());
}

TEST_F(BrowserActuatorLogServiceImplTest,
       DropsFlowsWhenMetricsReportingDisabled) {
  metrics_reporting_enabled_ = false;
  SignIn();

  RecordOneFlow();

  EXPECT_THAT(record_.uploads, IsEmpty());
  EXPECT_EQ(0, test_url_loader_factory_.NumPending());
}

TEST_F(BrowserActuatorLogServiceImplTest,
       UploadsFlowsAfterMetricsReportingEnabledAtRuntime) {
  metrics_reporting_enabled_ = false;
  RecordOneFlow();
  EXPECT_THAT(record_.uploads, IsEmpty());

  metrics_reporting_enabled_ = true;
  RecordOneFlow();
  EXPECT_THAT(record_.uploads, SizeIs(1));
}

TEST_F(BrowserActuatorLogServiceImplTest,
       DropsFlowsAfterMetricsReportingDisabledAtRuntime) {
  RecordOneFlow();
  ASSERT_THAT(record_.uploads, SizeIs(1));

  metrics_reporting_enabled_ = false;
  RecordOneFlow();
  EXPECT_THAT(record_.uploads, SizeIs(1));
}

TEST_F(BrowserActuatorLogServiceImplTest,
       ShutdownCancelsUploadsAndDropsLaterCalls) {
  SignIn();
  RecordOneFlowAndWaitForNetworkRequest();

  service_->Shutdown();
  EXPECT_TRUE(record_.destroyed);
  EXPECT_EQ(0, test_url_loader_factory_.NumPending());

  RecordOneFlow();
  EXPECT_THAT(record_.uploads, SizeIs(1));

  // A second shutdown and the destructor are no-ops.
  service_->Shutdown();
  service_.reset();
}

TEST_F(BrowserActuatorLogServiceImplTest,
       DestructionWithoutShutdownCancelsUploads) {
  SignIn();
  RecordOneFlowAndWaitForNetworkRequest();

  service_.reset();

  EXPECT_TRUE(record_.destroyed);
  EXPECT_EQ(0, test_url_loader_factory_.NumPending());
}

#if !BUILDFLAG(IS_CHROMEOS)
// ChromeOS does not support clearing the primary account.
TEST_F(BrowserActuatorLogServiceImplTest, SignOutCancelsPendingUploads) {
  SignIn();
  RecordOneFlowAndWaitForNetworkRequest();

  identity_env_->ClearPrimaryAccount();

  ASSERT_TRUE(record_.client);
  EXPECT_EQ(0u, record_.client->GetPendingRequestsCountForTesting());
  EXPECT_EQ(0, test_url_loader_factory_.NumPending());
  EXPECT_FALSE(record_.destroyed);

  // The service still accepts flows after sign-out.
  RecordOneFlow();
  EXPECT_THAT(record_.uploads, SizeIs(2));
}

// A switch to another account clears the primary account first, which cancels
// pending uploads.
TEST_F(BrowserActuatorLogServiceImplTest, AccountSwitchCancelsPendingUploads) {
  SignIn("a@example.com");
  RecordOneFlowAndWaitForNetworkRequest();

  identity_env_->ClearPrimaryAccount();
  identity_env_->MakePrimaryAccountAvailable("b@example.com",
                                             signin::ConsentLevel::kSignin);

  ASSERT_TRUE(record_.client);
  EXPECT_EQ(0u, record_.client->GetPendingRequestsCountForTesting());
  EXPECT_EQ(0, test_url_loader_factory_.NumPending());
  EXPECT_FALSE(record_.destroyed);

  // Later flows are sent for the new account.
  RecordOneFlow();
  EXPECT_THAT(record_.uploads, SizeIs(2));
  EXPECT_EQ(1u, record_.client->GetPendingRequestsCountForTesting());
}

TEST_F(BrowserActuatorLogServiceImplTest,
       AccountSwitchAfterShutdownDoesNotCrash) {
  SignIn("a@example.com");
  service_->Shutdown();
  EXPECT_TRUE(record_.destroyed);

  // `Shutdown()` stops observing, so account changes do not reach the service.
  identity_env_->ClearPrimaryAccount();
  identity_env_->MakePrimaryAccountAvailable("b@example.com",
                                             signin::ConsentLevel::kSignin);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

// Only a cleared primary account cancels pending uploads. Sign-in from the
// signed-out state does not affect them.
TEST_F(BrowserActuatorLogServiceImplTest, SignInFromSignedOutDoesNotCancel) {
  SignIn();
  EXPECT_FALSE(record_.destroyed);
  RecordOneFlowAndWaitForNetworkRequest();

  const CoreAccountInfo account_info =
      identity_env_->identity_manager()->GetPrimaryAccountInfo(
          signin::ConsentLevel::kSignin);
  service_->OnPrimaryAccountChanged(signin::PrimaryAccountChangeEvent(
      signin::PrimaryAccountChangeEvent::State(),
      signin::PrimaryAccountChangeEvent::State(account_info,
                                               signin::ConsentLevel::kSignin),
      signin_metrics::AccessPoint::kStartPage));

  ASSERT_TRUE(record_.client);
  EXPECT_EQ(1u, record_.client->GetPendingRequestsCountForTesting());
  EXPECT_EQ(1, test_url_loader_factory_.NumPending());
}

// Once the identity layer shuts down, account changes are no longer reported.
// The service then stops uploading, and destroys its client before the
// `IdentityManager` is destroyed.
TEST_F(BrowserActuatorLogServiceImplTest,
       IdentityManagerShutdownCancelsUploadsAndDropsLaterCalls) {
  SignIn();
  RecordOneFlowAndWaitForNetworkRequest();

  identity_env_.reset();
  EXPECT_TRUE(record_.destroyed);
  EXPECT_EQ(0, test_url_loader_factory_.NumPending());

  RecordOneFlow();
  EXPECT_THAT(record_.uploads, SizeIs(1));

  // Destruction does not touch the destroyed `IdentityManager`.
  service_.reset();
}

}  // namespace
}  // namespace browser_actuator
