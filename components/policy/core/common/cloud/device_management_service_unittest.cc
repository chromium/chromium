// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/policy/core/common/cloud/device_management_service.h"

#include <array>
#include <memory>
#include <optional>
#include <ostream>
#include <string>
#include <utility>
#include <vector>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/metrics/field_trial.h"
#include "base/metrics/statistics_recorder.h"
#include "base/run_loop.h"
#include "base/strings/escape.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/stringprintf.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/enterprise/common/proto/upload_request_response.pb.h"
#include "components/policy/core/common/cloud/cloud_policy_client.h"
#include "components/policy/core/common/cloud/cloud_policy_constants.h"
#include "components/policy/core/common/cloud/dm_auth.h"
#include "components/policy/core/common/cloud/dmserver_job_configurations.h"
#include "components/policy/core/common/cloud/encrypted_reporting_job_configuration.h"
#include "components/policy/core/common/cloud/mock_cloud_policy_client.h"
#include "components/policy/core/common/cloud/mock_device_management_service.h"
#include "components/policy/core/common/cloud/realtime_reporting_job_configuration.h"
#include "components/policy/core/common/features.h"
#include "net/base/load_flags.h"
#include "net/base/net_errors.h"
#include "net/base/proxy_chain.h"
#include "net/base/proxy_server.h"
#include "net/base/url_util.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_util.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "services/network/test/test_url_loader_factory.h"
#include "services/network/test/test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using testing::_;
using testing::DoAll;
using testing::Mock;

namespace em = enterprise_management;

namespace policy {

const char kServiceUrl[] = "https://example.com/management_service";

// Encoded empty response messages for testing the error code paths.
const char kResponseEmpty[] = "\x08\x00";

#define PROTO_STRING(name) (std::string(name, std::size(name) - 1))

// Some helper constants.
const char kOAuthToken[] = "oauth-token";
const char kDMToken[] = "device-management-token";
const char kClientID[] = "device-id";
const char kRobotAuthCode[] = "robot-oauth-auth-code";
const char kEnrollmentToken[] = "enrollment_token";
const char kProfileID[] = "profile-id";
const char kIdToken[] = "id-token";
#if BUILDFLAG(IS_IOS)
const char kOAuthAuthorizationHeaderPrefix[] = "OAuth ";
#endif

// Helper function which generates a DMServer response and populates the
// `error_detail` field.
std::string GenerateResponseWithErrorDetail(
    em::DeviceManagementErrorDetail error_detail) {
  em::DeviceManagementResponse response;
  response.add_error_detail(error_detail);
  return response.SerializeAsString();
}

// Unit tests for the device management policy service. The tests are run
// against a TestURLLoaderFactory that is used to short-circuit the request
// without calling into the actual network stack.
class DeviceManagementServiceTestBase : public testing::Test {
 protected:
  explicit DeviceManagementServiceTestBase(
      base::test::TaskEnvironment::TimeSource time_source)
      : task_environment_(time_source) {
    // Set retry delay to prevent timeouts.
    policy::DeviceManagementService::SetRetryDelayForTesting(0);

    shared_url_loader_factory_ =
        base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
            &url_loader_factory_);
    ResetService();
    InitializeService();
  }

  DeviceManagementServiceTestBase()
      : DeviceManagementServiceTestBase(
            base::test::TaskEnvironment::TimeSource::DEFAULT) {}

  ~DeviceManagementServiceTestBase() override {
    service_.reset();
    base::RunLoop().RunUntilIdle();
  }

  void SetUp() override {
    // Verify the metrics when job is done.
    ON_CALL(*this, OnJobDone(_, _, _, _))
        .WillByDefault(
            [this](DeviceManagementService::Job*, DeviceManagementStatus status,
                   int net_error,
                   const std::string&) { VerifyMetrics(status, net_error); });
  }

  void TearDown() override {
    // Metrics data is always reset after verification so there shouldn't be any
    // data point left.
    EXPECT_EQ(
        0u, histogram_tester_.GetTotalCountsForPrefix(request_uma_name_prefix_)
                .size());
  }

  void ResetService() {
    std::unique_ptr<DeviceManagementService::Configuration> configuration(
        new MockDeviceManagementServiceConfiguration(kServiceUrl));
    service_ =
        std::make_unique<DeviceManagementService>(std::move(configuration));
  }

  void InitializeService() {
    service_->ScheduleInitialization(0);
    base::RunLoop().RunUntilIdle();
  }

  network::TestURLLoaderFactory::PendingRequest* GetPendingRequest(
      size_t index = 0) {
    if (index >= url_loader_factory_.pending_requests()->size()) {
      return nullptr;
    }
    return &(*url_loader_factory_.pending_requests())[index];
  }

  std::unique_ptr<DeviceManagementService::Job> StartJob(
      DeviceManagementService::JobConfiguration::JobType type,
      bool critical,
      DMAuth auth_data,
      std::optional<std::string>&& oauth_token,
      const std::string& payload = std::string(),
      DeviceManagementService::Job::RetryMethod method =
          DeviceManagementService::Job::NO_RETRY,
      base::TimeDelta timeout = base::Seconds(0)) {
    auto params = DMServerJobConfiguration::CreateParams::WithoutClient(
        type, service_.get(), kClientID, shared_url_loader_factory_);
    params.critical = critical;
    params.auth_data = std::move(auth_data);
    params.oauth_token = std::move(oauth_token);
    return StartJob(std::move(params), payload, method, timeout);
  }

  std::unique_ptr<DeviceManagementService::Job> StartJob(
      DMServerJobConfiguration::CreateParams params,
      const std::string& payload = std::string(),
      DeviceManagementService::Job::RetryMethod method =
          DeviceManagementService::Job::NO_RETRY,
      base::TimeDelta timeout = base::Seconds(0)) {
    last_job_type_ =
        DeviceManagementService::JobConfiguration::GetJobTypeAsString(
            params.type);
    std::unique_ptr<FakeJobConfiguration> config =
        std::make_unique<FakeJobConfiguration>(
            std::move(params),
            base::BindOnce(&DeviceManagementServiceTestBase::OnJobDone,
                           base::Unretained(this)),
            base::BindRepeating(&DeviceManagementServiceTestBase::OnJobRetry,
                                base::Unretained(this)),
            base::BindRepeating(
                &DeviceManagementServiceTestBase::OnShouldJobRetry,
                base::Unretained(this)));
    config->SetRequestPayload(payload);
    config->SetShouldRetryResponse(method);
    config->SetTimeoutDuration(timeout);
    return service_->CreateJob(std::move(config));
  }

  std::unique_ptr<DeviceManagementService::Job> StartRegistrationJob(
      const std::string& payload = std::string(),
      DeviceManagementService::Job::RetryMethod method =
          DeviceManagementService::Job::NO_RETRY) {
    return StartJob(
        DeviceManagementService::JobConfiguration::TYPE_REGISTRATION,
        /*critical=*/false, DMAuth::NoAuth(), kOAuthToken, payload, method);
  }

  std::unique_ptr<DeviceManagementService::Job> StartCertBasedRegistrationJob(
      const std::string& payload = std::string(),
      DeviceManagementService::Job::RetryMethod method =
          DeviceManagementService::Job::NO_RETRY) {
    return StartJob(
        DeviceManagementService::JobConfiguration::TYPE_CERT_BASED_REGISTRATION,
        /*critical=*/false, DMAuth::NoAuth(), std::string(), payload, method);
  }

  std::unique_ptr<DeviceManagementService::Job> StartBrowserRegistrationJob(
      const std::string& payload = std::string(),
      DeviceManagementService::Job::RetryMethod method =
          DeviceManagementService::Job::NO_RETRY,
      base::TimeDelta timeout = base::Seconds(0)) {
    return StartJob(
        DeviceManagementService::JobConfiguration::TYPE_BROWSER_REGISTRATION,
        /*critical=*/false, DMAuth::FromEnrollmentToken(kEnrollmentToken),
        std::string(), payload, method, timeout);
  }

  std::unique_ptr<DeviceManagementService::Job> StartPolicyAgentRegistrationJob(
      const std::string& payload = std::string(),
      DeviceManagementService::Job::RetryMethod method =
          DeviceManagementService::Job::NO_RETRY,
      base::TimeDelta timeout = base::Seconds(0)) {
    return StartJob(DeviceManagementService::JobConfiguration::
                        TYPE_POLICY_AGENT_REGISTRATION,
                    /*critical=*/false,
                    DMAuth::FromEnrollmentToken(kEnrollmentToken),
                    std::string(), payload, method, timeout);
  }

  std::unique_ptr<DeviceManagementService::Job> StartRenewDmTokenJob(
      const std::string& payload = std::string(),
      DeviceManagementService::Job::RetryMethod method =
          DeviceManagementService::Job::NO_RETRY,
      base::TimeDelta timeout = base::Seconds(0)) {
    return StartJob(
        DeviceManagementService::JobConfiguration::TYPE_RENEW_DM_TOKEN,
        /*critical=*/false, DMAuth::FromDMToken(kDMToken), std::string(),
        payload, method, timeout);
  }

  std::unique_ptr<DeviceManagementService::Job> StartOidcEnrollmentJob(
      const std::string& payload = std::string(),
      DeviceManagementService::Job::RetryMethod method =
          DeviceManagementService::Job::NO_RETRY,
      base::TimeDelta timeout = base::Seconds(0)) {
    auto params = DMServerJobConfiguration::CreateParams::WithoutClient(
        DeviceManagementService::JobConfiguration::TYPE_OIDC_REGISTRATION,
        service_.get(), kClientID, shared_url_loader_factory_);
    params.critical = false;
    params.oauth_token = kOAuthToken;
    params.auth_data = DMAuth::FromOidcResponse(kIdToken);
    params.profile_id = kProfileID;
    return StartJob(std::move(params), payload, method, timeout);
  }

  std::unique_ptr<DeviceManagementService::Job> StartApiAuthCodeFetchJob(
      const std::string& payload = std::string(),
      DeviceManagementService::Job::RetryMethod method =
          DeviceManagementService::Job::NO_RETRY) {
    return StartJob(
        DeviceManagementService::JobConfiguration::TYPE_API_AUTH_CODE_FETCH,
        /*critical=*/false, DMAuth::NoAuth(), kOAuthToken, payload, method);
  }

  std::unique_ptr<DeviceManagementService::Job> StartUnregistrationJob(
      const std::string& payload = std::string(),
      DeviceManagementService::Job::RetryMethod method =
          DeviceManagementService::Job::NO_RETRY) {
    return StartJob(
        DeviceManagementService::JobConfiguration::TYPE_UNREGISTRATION,
        /*critical=*/false, DMAuth::FromDMToken(kDMToken), std::string(),
        payload, method);
  }

  std::unique_ptr<DeviceManagementService::Job> StartPolicyFetchJob(
      const std::string& payload = std::string(),
      DeviceManagementService::Job::RetryMethod method =
          DeviceManagementService::Job::NO_RETRY) {
    return StartJob(
        DeviceManagementService::JobConfiguration::TYPE_POLICY_FETCH,
        /*critical=*/false, DMAuth::NoAuth(), kOAuthToken, payload, method);
  }

  std::unique_ptr<DeviceManagementService::Job> StartCriticalPolicyFetchJob(
      const std::string& payload = std::string(),
      DeviceManagementService::Job::RetryMethod method =
          DeviceManagementService::Job::NO_RETRY) {
    return StartJob(
        DeviceManagementService::JobConfiguration::TYPE_POLICY_FETCH,
        /*critical=*/true, DMAuth::NoAuth(), kOAuthToken, payload, method);
  }

  std::unique_ptr<DeviceManagementService::Job> StartAutoEnrollmentJob(
      const std::string& payload = std::string(),
      DeviceManagementService::Job::RetryMethod method =
          DeviceManagementService::Job::NO_RETRY) {
    return StartJob(
        DeviceManagementService::JobConfiguration::TYPE_AUTO_ENROLLMENT,
        /*critical=*/false, DMAuth::NoAuth(), std::string(), payload, method);
  }

  void SendResponse(net::Error net_error,
                    int http_status,
                    const std::string& response,
                    size_t request_index = 0u,
                    const std::string& mime_type = std::string(),
                    bool was_fetched_via_proxy = false) {
    const auto* request = GetPendingRequest(request_index);
    ASSERT_TRUE(request);

    // Note: We cannot use `network::CreateURLResponseHead` because we are using
    // some unconventional HTTP status codes, which trigger NOTREACHED in
    // `net::GetHttpReasonPhrase`.
    auto head = network::mojom::URLResponseHead::New();
    std::string status_line(
        base::StringPrintf("HTTP/1.1 %d Something", http_status));
    std::string headers = status_line + "\n" +
                          net::HttpRequestHeaders::kContentType +
                          ": text/html\n\n";
    head->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
        net::HttpUtil::AssembleRawHeaders(headers));

    if (was_fetched_via_proxy) {
      head->proxy_chain = net::ProxyChain(
          net::ProxyServer::Scheme::SCHEME_HTTPS, /*host_port_pair=*/{});
    }
    head->mime_type = mime_type;
    network::URLLoaderCompletionStatus status(net_error);

    // This wakes up pending url loaders on this url.
    url_loader_factory_.AddResponse(request->request.url, std::move(head),
                                    response, status);

    // Unset the response to allow for potential retry attempts
    url_loader_factory_.ClearResponses();

    // Finish SimpleURLLoader::DownloadToStringOfUnboundedSizeUntilCrashAndDie
    base::RunLoop().RunUntilIdle();
  }

  void VerifyMetrics(DeviceManagementStatus status, int net_error) {
    EXPECT_LE(expected_retry_count_, 10);
    DCHECK_NE(last_job_type_, "");
    EXPECT_EQ(
        1u, histogram_tester_.GetTotalCountsForPrefix(request_uma_name_prefix_)
                .size());
    int expected_sample;
    if (net_error != net::OK) {
      expected_sample = static_cast<int>(
          DMServerRequestSuccess::kRequestFailed);  // network error sample
    } else if (status != DM_STATUS_SUCCESS &&
               status != DM_STATUS_RESPONSE_DECODING_ERROR) {
      expected_sample = static_cast<int>(
          DMServerRequestSuccess::kRequestError);  // server error sample
    } else {
      expected_sample = expected_retry_count_;  // Success without retry sample
    }
    histogram_tester_.ExpectUniqueSample(
        request_uma_name_prefix_ + last_job_type_, expected_sample, 1);

    // Reset metrics data for next request.
    statistics_recorder_.reset();
    statistics_recorder_ =
        base::StatisticsRecorder::CreateTemporaryForTesting();
  }

  MOCK_METHOD4(OnJobDone,
               void(DeviceManagementService::Job*,
                    DeviceManagementStatus,
                    int /*net_error*/,
                    const std::string&));

  MOCK_METHOD2(OnJobRetry,
               void(int response_code, const std::string& response_body));

  MOCK_METHOD2(OnShouldJobRetry,
               void(int response_code, const std::string& response_body));

  base::test::SingleThreadTaskEnvironment task_environment_;
  network::TestURLLoaderFactory url_loader_factory_;
  scoped_refptr<network::WeakWrapperSharedURLLoaderFactory>
      shared_url_loader_factory_;
  std::unique_ptr<DeviceManagementService> service_;

  std::string last_job_type_;
  int expected_retry_count_ = 0;
  const std::string request_uma_name_prefix_ =
      "Enterprise.DMServerRequestSuccess.";
  std::unique_ptr<base::StatisticsRecorder> statistics_recorder_ =
      base::StatisticsRecorder::CreateTemporaryForTesting();
  base::HistogramTester histogram_tester_;
};

struct FailedRequestParams {
  DeviceManagementStatus GetExpectedStatus() const {
    if (!feature_enabled_) {
      return expected_status_feature_disabled_.value_or(expected_status_);
    }
    return expected_status_;
  }

  DeviceManagementStatus expected_status_;
  net::Error error_;
  int http_status_;
  std::string response_;
  bool feature_enabled_;
  std::optional<DeviceManagementStatus> expected_status_feature_disabled_;
};

void PrintTo(const FailedRequestParams& params, std::ostream* os) {
  *os << "FailedRequestParams " << params.expected_status_ << " "
      << params.error_ << " " << params.http_status_;
}

// A parameterized test case for erroneous response situations, they're mostly
// the same for all kinds of requests.
class DeviceManagementServiceFailedRequestTest
    : public DeviceManagementServiceTestBase,
      public testing::WithParamInterface<FailedRequestParams> {
 public:
  void SetUp() override {
    DeviceManagementServiceTestBase::SetUp();
    scoped_feature_list_.InitWithFeatureState(
        features::kCbcmRequireErrorDetailForUnenrollment,
        GetParam().feature_enabled_);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_P(DeviceManagementServiceFailedRequestTest, RegisterRequest) {
  EXPECT_CALL(*this, OnJobDone(_, GetParam().GetExpectedStatus(), _, _));
  EXPECT_CALL(*this, OnJobRetry(_, _)).Times(0);
  EXPECT_CALL(*this,
              OnShouldJobRetry(GetParam().http_status_, GetParam().response_));
  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartRegistrationJob());
  auto* request = GetPendingRequest();
  ASSERT_TRUE(request);

  SendResponse(GetParam().error_, GetParam().http_status_,
               GetParam().response_);
}

TEST_P(DeviceManagementServiceFailedRequestTest, CertBasedRegisterRequest) {
  EXPECT_CALL(*this, OnJobDone(_, GetParam().GetExpectedStatus(), _, _));
  EXPECT_CALL(*this, OnJobRetry(_, _)).Times(0);
  EXPECT_CALL(*this,
              OnShouldJobRetry(GetParam().http_status_, GetParam().response_));
  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartCertBasedRegistrationJob());
  auto* request = GetPendingRequest();
  ASSERT_TRUE(request);

  SendResponse(GetParam().error_, GetParam().http_status_,
               GetParam().response_);
}

TEST_P(DeviceManagementServiceFailedRequestTest, BrowserRegistrationRequest) {
  EXPECT_CALL(*this, OnJobDone(_, GetParam().GetExpectedStatus(), _, _));
  EXPECT_CALL(*this, OnJobRetry(_, _)).Times(0);
  EXPECT_CALL(*this,
              OnShouldJobRetry(GetParam().http_status_, GetParam().response_));
  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartBrowserRegistrationJob());
  auto* request = GetPendingRequest();
  ASSERT_TRUE(request);

  SendResponse(GetParam().error_, GetParam().http_status_,
               GetParam().response_);
}

TEST_P(DeviceManagementServiceFailedRequestTest,
       PolicyAgentRegistrationRequest) {
  EXPECT_CALL(*this, OnJobDone(_, GetParam().GetExpectedStatus(), _, _));
  EXPECT_CALL(*this, OnJobRetry(_, _)).Times(0);
  EXPECT_CALL(*this,
              OnShouldJobRetry(GetParam().http_status_, GetParam().response_));
  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartPolicyAgentRegistrationJob());
  auto* request = GetPendingRequest();
  ASSERT_TRUE(request);

  SendResponse(GetParam().error_, GetParam().http_status_,
               GetParam().response_);
}

TEST_P(DeviceManagementServiceFailedRequestTest, OidcEnrollmentRequest) {
  EXPECT_CALL(*this, OnJobDone(_, GetParam().GetExpectedStatus(), _, _));
  EXPECT_CALL(*this, OnJobRetry(_, _)).Times(0);
  EXPECT_CALL(*this,
              OnShouldJobRetry(GetParam().http_status_, GetParam().response_));
  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartOidcEnrollmentJob());
  auto* request = GetPendingRequest();
  ASSERT_TRUE(request);

  SendResponse(GetParam().error_, GetParam().http_status_,
               GetParam().response_);
}

TEST_P(DeviceManagementServiceFailedRequestTest, ApiAuthCodeFetchRequest) {
  EXPECT_CALL(*this, OnJobDone(_, GetParam().GetExpectedStatus(), _, _));
  EXPECT_CALL(*this, OnJobRetry(_, _)).Times(0);
  EXPECT_CALL(*this,
              OnShouldJobRetry(GetParam().http_status_, GetParam().response_));
  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartApiAuthCodeFetchJob());
  auto* request = GetPendingRequest();
  ASSERT_TRUE(request);

  SendResponse(GetParam().error_, GetParam().http_status_,
               GetParam().response_);
}

TEST_P(DeviceManagementServiceFailedRequestTest, PolicyRequest) {
  EXPECT_CALL(*this, OnJobDone(_, GetParam().GetExpectedStatus(), _, _));
  EXPECT_CALL(*this, OnJobRetry(_, _)).Times(0);
  EXPECT_CALL(*this,
              OnShouldJobRetry(GetParam().http_status_, GetParam().response_));
  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartPolicyFetchJob());
  auto* request = GetPendingRequest();
  ASSERT_TRUE(request);

  SendResponse(GetParam().error_, GetParam().http_status_,
               GetParam().response_);
}

TEST_P(DeviceManagementServiceFailedRequestTest, AutoEnrollmentRequest) {
  EXPECT_CALL(*this, OnJobDone(_, GetParam().GetExpectedStatus(), _, _));
  EXPECT_CALL(*this, OnJobRetry(_, _)).Times(0);
  EXPECT_CALL(*this,
              OnShouldJobRetry(GetParam().http_status_, GetParam().response_));
  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartAutoEnrollmentJob());
  auto* request = GetPendingRequest();
  ASSERT_TRUE(request);

  SendResponse(GetParam().error_, GetParam().http_status_,
               GetParam().response_);
}

namespace {

std::vector<FailedRequestParams> GetFailedRequestParamsList() {
  std::vector<FailedRequestParams> params = {
      FailedRequestParams{.expected_status_ = DM_STATUS_REQUEST_FAILED,
                          .error_ = net::ERR_FAILED,
                          .http_status_ = 0,
                          .response_ = ""},
      FailedRequestParams{.expected_status_ = DM_STATUS_REQUEST_FAILED,
                          .error_ = net::ERR_TIMED_OUT,
                          .http_status_ = 0,
                          .response_ = ""},
      FailedRequestParams{.expected_status_ = DM_STATUS_HTTP_STATUS_ERROR,
                          .error_ = net::OK,
                          .http_status_ = 666,
                          .response_ = PROTO_STRING(kResponseEmpty)},
      FailedRequestParams{
          .expected_status_ = DM_STATUS_SERVICE_MANAGEMENT_NOT_SUPPORTED,
          .error_ = net::OK,
          .http_status_ = 403,
          .response_ = PROTO_STRING(kResponseEmpty)},
      FailedRequestParams{
          .expected_status_ = DM_STATUS_SERVICE_INVALID_SERIAL_NUMBER,
          .error_ = net::OK,
          .http_status_ = 405,
          .response_ = PROTO_STRING(kResponseEmpty)},
      FailedRequestParams{
          .expected_status_ = DM_STATUS_SERVICE_DEVICE_ID_CONFLICT,
          .error_ = net::OK,
          .http_status_ = 409,
          .response_ = PROTO_STRING(kResponseEmpty)},
      FailedRequestParams{.expected_status_ =
#if BUILDFLAG(IS_CHROMEOS)
                              DM_STATUS_SERVICE_DEVICE_NOT_FOUND,
#else
                              DM_STATUS_HTTP_STATUS_ERROR,
#endif
                          .error_ = net::OK,
                          .http_status_ = 410,
                          .response_ = PROTO_STRING(kResponseEmpty),
                          .feature_enabled_ = false,
                          .expected_status_feature_disabled_ =
                              DM_STATUS_SERVICE_DEVICE_NOT_FOUND},
      FailedRequestParams{.expected_status_ =
#if BUILDFLAG(IS_CHROMEOS)
                              DM_STATUS_SERVICE_DEVICE_NOT_FOUND,
#else
                              DM_STATUS_HTTP_STATUS_ERROR,
#endif
                          .error_ = net::OK,
                          .http_status_ = 410,
                          .response_ = "bad response",
                          .feature_enabled_ = false,
                          .expected_status_feature_disabled_ =
                              DM_STATUS_SERVICE_DEVICE_NOT_FOUND},
      FailedRequestParams{
          .expected_status_ =
#if BUILDFLAG(IS_CHROMEOS)
              DM_STATUS_SERVICE_DEVICE_NOT_FOUND,
#else
              DM_STATUS_HTTP_STATUS_ERROR,
#endif
          .error_ = net::OK,
          .http_status_ = 410,
          .response_ = GenerateResponseWithErrorDetail(em::NO_ERROR_DETAIL),
          .feature_enabled_ = false,
          .expected_status_feature_disabled_ =
              DM_STATUS_SERVICE_DEVICE_NOT_FOUND},
      FailedRequestParams{
          .expected_status_ = DM_STATUS_SERVICE_DEVICE_NOT_FOUND,
          .error_ = net::OK,
          .http_status_ = 410,
          .response_ = GenerateResponseWithErrorDetail(
              em::CBCM_DELETION_POLICY_PREFERENCE_INVALIDATE_TOKEN)},
      FailedRequestParams{
          .expected_status_ =
#if BUILDFLAG(IS_CHROMEOS)
              DM_STATUS_SERVICE_DEVICE_NOT_FOUND,
#else
              DM_STATUS_SERVICE_DEVICE_NEEDS_RESET,
#endif
          .error_ = net::OK,
          .http_status_ = 410,
          .response_ = GenerateResponseWithErrorDetail(
              em::CBCM_DELETION_POLICY_PREFERENCE_DELETE_TOKEN)},
      FailedRequestParams{
          .expected_status_ = DM_STATUS_SERVICE_MANAGEMENT_TOKEN_INVALID,
          .error_ = net::OK,
          .http_status_ = 401,
          .response_ = PROTO_STRING(kResponseEmpty)},
      FailedRequestParams{.expected_status_ = DM_STATUS_REQUEST_INVALID,
                          .error_ = net::OK,
                          .http_status_ = 400,
                          .response_ = PROTO_STRING(kResponseEmpty)},
      FailedRequestParams{.expected_status_ = DM_STATUS_TEMPORARY_UNAVAILABLE,
                          .error_ = net::OK,
                          .http_status_ = 404,
                          .response_ = PROTO_STRING(kResponseEmpty)},
      FailedRequestParams{
          .expected_status_ = DM_STATUS_SERVICE_ACTIVATION_PENDING,
          .error_ = net::OK,
          .http_status_ = 412,
          .response_ = PROTO_STRING(kResponseEmpty)},
      FailedRequestParams{
          .expected_status_ = DM_STATUS_SERVICE_MISSING_LICENSES,
          .error_ = net::OK,
          .http_status_ = 402,
          .response_ = PROTO_STRING(kResponseEmpty)},
      FailedRequestParams{
          .expected_status_ =
              DM_STATUS_SERVICE_CONSUMER_ACCOUNT_WITH_PACKAGED_LICENSE,
          .error_ = net::OK,
          .http_status_ = 417,
          .response_ = PROTO_STRING(kResponseEmpty)},
      FailedRequestParams{
          .expected_status_ =
              DM_STATUS_SERVICE_ENTERPRISE_ACCOUNT_IS_NOT_ELIGIBLE_TO_ENROLL,
          .error_ = net::OK,
          .http_status_ = 905,
          .response_ = PROTO_STRING(kResponseEmpty)},
      FailedRequestParams{
          .expected_status_ =
              DM_STATUS_SERVICE_ENTERPRISE_TOS_HAS_NOT_BEEN_ACCEPTED,
          .error_ = net::OK,
          .http_status_ = 906,
          .response_ = PROTO_STRING(kResponseEmpty)},
      FailedRequestParams{
          .expected_status_ =
              DM_STATUS_SERVICE_ILLEGAL_ACCOUNT_FOR_PACKAGED_EDU_LICENSE,
          .error_ = net::OK,
          .http_status_ = 907,
          .response_ = PROTO_STRING(kResponseEmpty)},
      FailedRequestParams{.expected_status_ = DM_STATUS_REQUEST_TOO_LARGE,
                          .error_ = net::OK,
                          .http_status_ = 413,
                          .response_ = PROTO_STRING(kResponseEmpty)},
      FailedRequestParams{
          .expected_status_ =
              DM_STATUS_SERVICE_INVALID_PACKAGED_DEVICE_FOR_KIOSK,
          .error_ = net::OK,
          .http_status_ = 418,
          .response_ = PROTO_STRING(kResponseEmpty)},
      FailedRequestParams{
          .expected_status_ =
              DM_STATUS_SERVICE_ORG_UNIT_ENROLLMENT_LIMIT_EXCEEEDED,
          .error_ = net::OK,
          .http_status_ = 419,
          .response_ = PROTO_STRING(kResponseEmpty)},
      FailedRequestParams{
          .expected_status_ = DM_STATUS_SERVICE_TOO_MANY_REQUESTS,
          .error_ = net::OK,
          .http_status_ = 429,
          .response_ = PROTO_STRING(kResponseEmpty)}};
  std::vector<FailedRequestParams> all_params;
  for (const auto& param : params) {
    FailedRequestParams enabled = param;
    enabled.feature_enabled_ = true;
    all_params.push_back(enabled);

    if (param.expected_status_feature_disabled_.has_value()) {
      FailedRequestParams disabled = param;
      disabled.feature_enabled_ = false;
      all_params.push_back(disabled);
    }
  }
  return all_params;
}

}  // namespace

INSTANTIATE_TEST_SUITE_P(DeviceManagementServiceFailedRequestTestInstance,
                         DeviceManagementServiceFailedRequestTest,
                         testing::ValuesIn(GetFailedRequestParamsList()));

// Simple query parameter parser for testing.
class QueryParams {
 public:
  explicit QueryParams(const std::string& query) {
    base::SplitStringIntoKeyValuePairs(query, '=', '&', &params_);
  }

  // Returns true if there is exactly one query parameter with |name| and its
  // value is equal to |expected_value|.
  bool Check(const std::string& name, const std::string& expected_value) {
    std::vector<std::string> params = GetParams(name);
    return params.size() == 1 && params[0] == expected_value;
  }

  // Returns vector containing all values for the query param with |name|.
  std::vector<std::string> GetParams(const std::string& name) {
    std::vector<std::string> results;
    for (const auto& param : params_) {
      std::string unescaped_name = base::UnescapeBinaryURLComponent(
          param.first, base::UnescapeRule::REPLACE_PLUS_WITH_SPACE);
      if (unescaped_name == name) {
        std::string value = base::UnescapeBinaryURLComponent(
            param.second, base::UnescapeRule::REPLACE_PLUS_WITH_SPACE);
        results.push_back(value);
      }
    }
    return results;
  }

 private:
  typedef base::StringPairs ParamMap;
  ParamMap params_;
};

class DeviceManagementServiceTest : public DeviceManagementServiceTestBase {
 protected:
  void CheckURLAndQueryParams(
      const network::TestURLLoaderFactory::PendingRequest* request,
      const std::string& request_type,
      const std::string& device_id,
      const std::string& last_error,
      bool critical = false) {
    const GURL service_url(kServiceUrl);
    const auto& request_url = request->request.url;
    EXPECT_EQ(service_url.GetScheme(), request_url.GetScheme());
    EXPECT_EQ(service_url.GetHost(), request_url.GetHost());
    EXPECT_EQ(service_url.GetPort(), request_url.GetPort());
    EXPECT_EQ(service_url.GetPath(), request_url.GetPath());

    QueryParams query_params(request_url.GetQuery());
    EXPECT_TRUE(query_params.Check(dm_protocol::kParamRequest, request_type));
    EXPECT_TRUE(query_params.Check(dm_protocol::kParamDeviceID, device_id));
    EXPECT_TRUE(query_params.Check(dm_protocol::kParamDeviceType,
                                   dm_protocol::kValueDeviceType));
    EXPECT_TRUE(query_params.Check(dm_protocol::kParamAppType,
                                   dm_protocol::kValueAppType));
    EXPECT_EQ(critical,
              query_params.Check(dm_protocol::kParamCritical, "true"));
    if (last_error == "") {
      EXPECT_TRUE(query_params.Check(dm_protocol::kParamRetry, "false"));
    } else {
      EXPECT_TRUE(query_params.Check(dm_protocol::kParamRetry, "true"));
      EXPECT_TRUE(query_params.Check(dm_protocol::kParamLastError, last_error));
    }
  }
};

TEST_F(DeviceManagementServiceTest, RegisterRequest) {
  em::DeviceManagementResponse expected_response;
  expected_response.mutable_register_response()->set_device_management_token(
      kDMToken);
  std::string expected_data;
  ASSERT_TRUE(expected_response.SerializeToString(&expected_data));

  EXPECT_CALL(*this, OnJobDone(_, DM_STATUS_SUCCESS, _, expected_data));
  EXPECT_CALL(*this, OnJobRetry(_, _)).Times(0);
  EXPECT_CALL(*this, OnShouldJobRetry(200, expected_data));
  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartRegistrationJob(expected_data));
  auto* request = GetPendingRequest();
  ASSERT_TRUE(request);

  CheckURLAndQueryParams(request, dm_protocol::kValueRequestRegister, kClientID,
                         "");

  EXPECT_EQ(expected_data, network::GetUploadData(request->request));

  // Generate the response.
  SendResponse(net::OK, 200, expected_data);
}

TEST_F(DeviceManagementServiceTest, CriticalRequest) {
  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartCriticalPolicyFetchJob());
  auto* request = GetPendingRequest();
  ASSERT_TRUE(request);

  CheckURLAndQueryParams(request, dm_protocol::kValueRequestPolicy, kClientID,
                         "", true);
}

TEST_F(DeviceManagementServiceTest, CertBasedRegisterRequest) {
  em::DeviceManagementResponse expected_response;
  expected_response.mutable_register_response()->set_device_management_token(
      kDMToken);
  std::string expected_data;
  ASSERT_TRUE(expected_response.SerializeToString(&expected_data));

  EXPECT_CALL(*this, OnJobDone(_, DM_STATUS_SUCCESS, _, expected_data));
  EXPECT_CALL(*this, OnJobRetry(_, _)).Times(0);
  EXPECT_CALL(*this, OnShouldJobRetry(200, expected_data));
  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartCertBasedRegistrationJob(expected_data));
  auto* request = GetPendingRequest();
  ASSERT_TRUE(request);

  CheckURLAndQueryParams(request, dm_protocol::kValueRequestCertBasedRegister,
                         kClientID, "");

  EXPECT_EQ(expected_data, network::GetUploadData(request->request));

  // Generate the response.
  SendResponse(net::OK, 200, expected_data);
}

TEST_F(DeviceManagementServiceTest, BrowserRegistrationRequest) {
  em::DeviceManagementResponse expected_response;
  expected_response.mutable_register_response()->set_device_management_token(
      kDMToken);
  std::string expected_data;
  ASSERT_TRUE(expected_response.SerializeToString(&expected_data));

  EXPECT_CALL(*this, OnJobDone(_, DM_STATUS_SUCCESS, _, expected_data));
  EXPECT_CALL(*this, OnJobRetry(_, _)).Times(0);
  EXPECT_CALL(*this, OnShouldJobRetry(200, expected_data));
  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartBrowserRegistrationJob(expected_data));
  auto* request = GetPendingRequest();
  ASSERT_TRUE(request);

  CheckURLAndQueryParams(request, dm_protocol::kValueRequestRegisterBrowser,
                         kClientID, "");

  // Make sure request is properly authorized.
  EXPECT_EQ("GoogleEnrollmentToken token=enrollment_token",
            request->request.headers.GetHeader("Authorization"));

  EXPECT_EQ(expected_data, network::GetUploadData(request->request));

  // Generate the response.
  SendResponse(net::OK, 200, expected_data);
}

TEST_F(DeviceManagementServiceTest, PolicyAgentRegistrationRequest) {
  em::DeviceManagementResponse expected_response;
  expected_response.mutable_register_response()->set_device_management_token(
      kDMToken);
  std::string expected_data;
  ASSERT_TRUE(expected_response.SerializeToString(&expected_data));

  EXPECT_CALL(*this, OnJobDone(_, DM_STATUS_SUCCESS, _, expected_data));
  EXPECT_CALL(*this, OnJobRetry(_, _)).Times(0);
  EXPECT_CALL(*this, OnShouldJobRetry(200, expected_data));
  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartPolicyAgentRegistrationJob(expected_data));
  auto* request = GetPendingRequest();
  ASSERT_TRUE(request);

  CheckURLAndQueryParams(request, dm_protocol::kValueRequestRegisterPolicyAgent,
                         kClientID, "");

  // Make sure request is properly authorized.
  EXPECT_EQ("GoogleEnrollmentToken token=enrollment_token",
            request->request.headers.GetHeader("Authorization"));

  EXPECT_EQ(expected_data, network::GetUploadData(request->request));

  // Generate the response.
  SendResponse(net::OK, 200, expected_data);
}

TEST_F(DeviceManagementServiceTest, RenewDmToken) {
  em::DeviceManagementResponse expected_response;
  expected_response.mutable_renew_dm_token_response()
      ->set_device_management_token(kDMToken);
  std::string expected_data;
  ASSERT_TRUE(expected_response.SerializeToString(&expected_data));

  em::DeviceManagementRequest expected_request;
  expected_request.mutable_renew_dm_token_request();
  std::string request_data;
  ASSERT_TRUE(expected_request.SerializeToString(&request_data));

  EXPECT_CALL(*this, OnJobDone(_, DM_STATUS_SUCCESS, _, expected_data));
  EXPECT_CALL(*this, OnJobRetry(_, _)).Times(0);
  EXPECT_CALL(*this, OnShouldJobRetry(200, expected_data));
  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartRenewDmTokenJob(request_data));
  auto* request = GetPendingRequest();
  ASSERT_TRUE(request);

  CheckURLAndQueryParams(request, dm_protocol::kValueRequestRenewDmToken,
                         kClientID, "");

  // Make sure request is properly authorized.
  EXPECT_EQ("GoogleDMToken token=device-management-token",
            request->request.headers.GetHeader("Authorization"));

  EXPECT_EQ(request_data, network::GetUploadData(request->request));

  // Generate the response.
  SendResponse(net::OK, 200, expected_data);
}

TEST_F(DeviceManagementServiceTest, OidcEnrollmentRequest) {
  em::DeviceManagementResponse expected_response;
  expected_response.mutable_register_response()->set_device_management_token(
      kDMToken);
  std::string expected_data;
  ASSERT_TRUE(expected_response.SerializeToString(&expected_data));

  EXPECT_CALL(*this, OnJobDone(_, DM_STATUS_SUCCESS, _, expected_data));
  EXPECT_CALL(*this, OnJobRetry(_, _)).Times(0);
  EXPECT_CALL(*this, OnShouldJobRetry(200, expected_data));
  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartOidcEnrollmentJob(expected_data));
  auto* request = GetPendingRequest();
  ASSERT_TRUE(request);

  CheckURLAndQueryParams(request, dm_protocol::kValueRequestRegisterProfile,
                         kClientID, "");

  // Make sure request is properly authorized.
  EXPECT_EQ("GoogleDM3PAuth oauth_token=oauth-token, id_token=id-token",
            request->request.headers.GetHeader("Authorization"));

  EXPECT_EQ(expected_data, network::GetUploadData(request->request));

  // Generate the response.
  SendResponse(net::OK, 200, expected_data);
}

TEST_F(DeviceManagementServiceTest, ApiAuthCodeFetchRequest) {
  em::DeviceManagementResponse expected_response;
  expected_response.mutable_service_api_access_response()->set_auth_code(
      kRobotAuthCode);
  std::string expected_data;
  ASSERT_TRUE(expected_response.SerializeToString(&expected_data));

  EXPECT_CALL(*this, OnJobDone(_, DM_STATUS_SUCCESS, _, expected_data));
  EXPECT_CALL(*this, OnJobRetry(_, _)).Times(0);
  EXPECT_CALL(*this, OnShouldJobRetry(200, expected_data));
  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartApiAuthCodeFetchJob(expected_data));
  auto* request = GetPendingRequest();
  ASSERT_TRUE(request);

  CheckURLAndQueryParams(request, dm_protocol::kValueRequestApiAuthorization,
                         kClientID, "");

  EXPECT_EQ(expected_data, network::GetUploadData(request->request));

  // Generate the response.
  SendResponse(net::OK, 200, expected_data);
}

TEST_F(DeviceManagementServiceTest, RequestWithProfileId) {
  auto params = DMServerJobConfiguration::CreateParams::WithoutClient(
      DeviceManagementService::JobConfiguration::TYPE_REGISTRATION,
      service_.get(), kClientID, shared_url_loader_factory_);
  params.oauth_token = kOAuthToken;
  params.profile_id = kProfileID;
  EXPECT_CALL(*this, OnJobDone(_, DM_STATUS_SUCCESS, _, std::string()));
  EXPECT_CALL(*this, OnShouldJobRetry(200, std::string()));
  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartJob(std::move(params)));

  auto* request = GetPendingRequest();
  ASSERT_TRUE(request);

  QueryParams query_params(request->request.url.GetQuery());
  EXPECT_TRUE(query_params.Check(dm_protocol::kParamProfileID, kProfileID));

  // Generate the response.
  SendResponse(net::OK, 200, std::string());
}

TEST_F(DeviceManagementServiceTest, RequestWithCookies) {
  auto params = DMServerJobConfiguration::CreateParams::WithoutClient(
      DeviceManagementService::JobConfiguration::TYPE_CHROME_PROFILE_REPORT,
      service_.get(), kClientID, shared_url_loader_factory_);
  params.use_cookies = true;
  EXPECT_CALL(*this, OnJobDone(_, DM_STATUS_SUCCESS, _, std::string()));
  EXPECT_CALL(*this, OnShouldJobRetry(200, std::string()));
  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartJob(std::move(params)));

  auto* request = GetPendingRequest();
  ASSERT_TRUE(request);

  const auto& rr = request->request;
  EXPECT_TRUE(rr.SendsCookies());
  EXPECT_TRUE(rr.site_for_cookies.IsEquivalent(
      net::SiteForCookies::FromUrl(GURL(kServiceUrl))));

  // Generate the response.
  SendResponse(net::OK, 200, std::string());
}

TEST_F(DeviceManagementServiceTest, RequestWithoutCookies) {
  auto params = DMServerJobConfiguration::CreateParams::WithoutClient(
      DeviceManagementService::JobConfiguration::TYPE_CHROME_PROFILE_REPORT,
      service_.get(), kClientID, shared_url_loader_factory_);
  params.use_cookies = false;
  EXPECT_CALL(*this, OnJobDone(_, DM_STATUS_SUCCESS, _, std::string()));
  EXPECT_CALL(*this, OnShouldJobRetry(200, std::string()));
  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartJob(std::move(params)));

  auto* request = GetPendingRequest();
  ASSERT_TRUE(request);

  const auto& rr = request->request;
  EXPECT_FALSE(rr.SendsCookies());

  // Generate the response.
  SendResponse(net::OK, 200, std::string());
}

TEST_F(DeviceManagementServiceTest, CancelRegisterRequest) {
  EXPECT_CALL(*this, OnJobDone(_, _, _, _)).Times(0);
  EXPECT_CALL(*this, OnJobRetry(_, _)).Times(0);
  EXPECT_CALL(*this, OnShouldJobRetry(_, _)).Times(0);
  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartRegistrationJob());
  auto* request = GetPendingRequest();
  ASSERT_TRUE(request);

  // There shouldn't be any callbacks.
  request_job.reset();
}

TEST_F(DeviceManagementServiceTest, CancelCertBasedRegisterRequest) {
  EXPECT_CALL(*this, OnJobDone(_, _, _, _)).Times(0);
  EXPECT_CALL(*this, OnJobRetry(_, _)).Times(0);
  EXPECT_CALL(*this, OnShouldJobRetry(_, _)).Times(0);
  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartCertBasedRegistrationJob());
  auto* request = GetPendingRequest();
  ASSERT_TRUE(request);

  // There shouldn't be any callbacks.
  request_job.reset();
}

TEST_F(DeviceManagementServiceTest, CancelBrowserRegistrationRequest) {
  EXPECT_CALL(*this, OnJobDone(_, _, _, _)).Times(0);
  EXPECT_CALL(*this, OnJobRetry(_, _)).Times(0);
  EXPECT_CALL(*this, OnShouldJobRetry(_, _)).Times(0);
  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartBrowserRegistrationJob());
  auto* request = GetPendingRequest();
  ASSERT_TRUE(request);

  // There shouldn't be any callbacks.
  request_job.reset();
}

TEST_F(DeviceManagementServiceTest, CancelOidcEnrollmentRequest) {
  EXPECT_CALL(*this, OnJobDone(_, _, _, _)).Times(0);
  EXPECT_CALL(*this, OnJobRetry(_, _)).Times(0);
  EXPECT_CALL(*this, OnShouldJobRetry(_, _)).Times(0);
  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartOidcEnrollmentJob());
  auto* request = GetPendingRequest();
  ASSERT_TRUE(request);

  // There shouldn't be any callbacks.
  request_job.reset();
}

TEST_F(DeviceManagementServiceTest, CancelApiAuthCodeFetch) {
  EXPECT_CALL(*this, OnJobDone(_, _, _, _)).Times(0);
  EXPECT_CALL(*this, OnJobRetry(_, _)).Times(0);
  EXPECT_CALL(*this, OnShouldJobRetry(_, _)).Times(0);
  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartApiAuthCodeFetchJob());
  auto* request = GetPendingRequest();
  ASSERT_TRUE(request);

  // There shouldn't be any callbacks.
  request_job.reset();
}

TEST_F(DeviceManagementServiceTest, CancelPolicyRequest) {
  EXPECT_CALL(*this, OnJobDone(_, _, _, _)).Times(0);
  EXPECT_CALL(*this, OnJobRetry(_, _)).Times(0);
  EXPECT_CALL(*this, OnShouldJobRetry(_, _)).Times(0);
  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartPolicyFetchJob());
  auto* request = GetPendingRequest();
  ASSERT_TRUE(request);

  // There shouldn't be any callbacks.
  request_job.reset();
}

TEST_F(DeviceManagementServiceTest, JobQueueing) {
  // Start with a non-initialized service.
  ResetService();

  em::DeviceManagementResponse expected_response;
  expected_response.mutable_register_response()->set_device_management_token(
      kDMToken);
  std::string expected_data;
  ASSERT_TRUE(expected_response.SerializeToString(&expected_data));

  EXPECT_CALL(*this, OnJobDone(_, DM_STATUS_SUCCESS, _, expected_data));
  EXPECT_CALL(*this, OnJobRetry(_, _)).Times(0);
  EXPECT_CALL(*this, OnShouldJobRetry(200, expected_data));

  // Make a request. We should not see any fetchers being created.
  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartRegistrationJob());
  auto* request = GetPendingRequest();
  ASSERT_FALSE(request);

  // Now initialize the service. That should start the job.
  InitializeService();
  request = GetPendingRequest();
  ASSERT_TRUE(request);

  // Check that the request is processed as expected.
  SendResponse(net::OK, 200, expected_data);
}

TEST_F(DeviceManagementServiceTest, CancelRequestAfterShutdown) {
  EXPECT_CALL(*this, OnJobDone(_, _, _, _)).Times(0);
  EXPECT_CALL(*this, OnJobRetry(_, _)).Times(0);
  EXPECT_CALL(*this, OnShouldJobRetry(_, _)).Times(0);
  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartPolicyFetchJob());
  auto* request = GetPendingRequest();
  ASSERT_TRUE(request);

  // Shutdown the service and cancel the job afterwards.
  service_->Shutdown();
  request_job.reset();
}

ACTION_P(ResetPointer, pointer) {
  pointer->reset();
}

TEST_F(DeviceManagementServiceTest, CancelDuringCallback) {
  // Make a request.
  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartRegistrationJob());
  auto* request = GetPendingRequest();
  ASSERT_TRUE(request);

  EXPECT_CALL(*this, OnJobDone(_, _, _, _))
      .WillOnce(DoAll(
          ResetPointer(&request_job),
          [this](DeviceManagementService::Job*, DeviceManagementStatus status,
                 int net_error,
                 const std::string&) { VerifyMetrics(status, net_error); }));
  EXPECT_CALL(*this, OnJobRetry(_, _)).Times(0);
  EXPECT_CALL(*this, OnShouldJobRetry(500, std::string()));

  // Generate a callback.
  SendResponse(net::OK, 500, std::string());

  // Job should have been reset.
  EXPECT_FALSE(request_job);
}

TEST_F(DeviceManagementServiceTest, RetryOnProxyError) {
  // Make a request.
  EXPECT_CALL(*this, OnJobDone(_, _, _, _)).Times(0);
  EXPECT_CALL(*this, OnJobRetry(0, std::string()));
  EXPECT_CALL(*this, OnShouldJobRetry(_, _)).Times(0);

  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartRegistrationJob());
  auto* request = GetPendingRequest();
  EXPECT_EQ(0, request->request.load_flags & net::LOAD_BYPASS_PROXY);
  // Not a retry.
  CheckURLAndQueryParams(request, dm_protocol::kValueRequestRegister, kClientID,
                         "");
  const std::string upload_data(network::GetUploadData(request->request));

  // Generate a callback with a proxy failure.
  SendResponse(net::ERR_PROXY_CONNECTION_FAILED, 0, std::string());

  // Verify that a new fetch was started that bypasses the proxy.
  request = GetPendingRequest();
  ASSERT_TRUE(request);
  EXPECT_TRUE(request->request.load_flags & net::LOAD_BYPASS_PROXY);
  EXPECT_EQ(upload_data, network::GetUploadData(request->request));
  // Retry with last error net::ERR_PROXY_CONNECTION_FAILED.
  CheckURLAndQueryParams(
      request, dm_protocol::kValueRequestRegister, kClientID,
      base::NumberToString(net::ERR_PROXY_CONNECTION_FAILED));
}

TEST_F(DeviceManagementServiceTest, RetryOnBadResponseFromProxy) {
  // Make a request and expect that it will not succeed.
  EXPECT_CALL(*this, OnJobDone(_, _, _, _)).Times(0);
  EXPECT_CALL(*this, OnJobRetry(200, std::string()));
  EXPECT_CALL(*this, OnShouldJobRetry(_, _)).Times(0);

  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartRegistrationJob());
  auto* request = GetPendingRequest();
  EXPECT_EQ(0, request->request.load_flags & net::LOAD_BYPASS_PROXY);
  const GURL original_url(request->request.url);
  const std::string upload_data(network::GetUploadData(request->request));

  // Generate a callback with a valid http response, that was generated by
  // a bad/wrong proxy.
  SendResponse(net::OK, 200, std::string(), 0u, "bad/type",
               true /* was_fetched_via_proxy */);

  // Verify that a new fetch was started that bypasses the proxy.
  request = GetPendingRequest();
  ASSERT_TRUE(request);
  EXPECT_NE(0, request->request.load_flags & net::LOAD_BYPASS_PROXY);
  EXPECT_EQ(original_url, request->request.url);
  EXPECT_EQ(upload_data, network::GetUploadData(request->request));
}

TEST_F(DeviceManagementServiceTest, AcceptMimeTypeFromProxy) {
  // Make a request and expect that it will succeed.
  EXPECT_CALL(*this, OnJobDone(_, _, _, _)).Times(1);
  EXPECT_CALL(*this, OnJobRetry(_, _)).Times(0);
  EXPECT_CALL(*this, OnShouldJobRetry(200, std::string()));

  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartRegistrationJob());
  auto* request = GetPendingRequest();
  EXPECT_EQ(0, request->request.load_flags & net::LOAD_BYPASS_PROXY);
  const GURL original_url(request->request.url);

  // Generate a callback with a valid http response, containing a charset in the
  // Content-type header.
  SendResponse(net::OK, 200, std::string(), 0u, "application/x-protobuffer",
               true /* was_fetched_via_proxy */);
}

TEST_F(DeviceManagementServiceTest, RetryOnJsonMimeTypeFromProxyForDMServer) {
  EXPECT_CALL(*this, OnJobDone(_, _, _, _)).Times(0);
  EXPECT_CALL(*this, OnJobRetry(200, "{}"));
  EXPECT_CALL(*this, OnShouldJobRetry(_, _)).Times(0);

  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartRegistrationJob());
  auto* request = GetPendingRequest();
  ASSERT_TRUE(request);
  EXPECT_EQ(0, request->request.load_flags & net::LOAD_BYPASS_PROXY);

  SendResponse(net::OK, 200, "{}", 0u, "application/json",
               /*was_fetched_via_proxy=*/true);

  request = GetPendingRequest();
  ASSERT_TRUE(request);
  EXPECT_NE(0, request->request.load_flags & net::LOAD_BYPASS_PROXY);
}

TEST_F(DeviceManagementServiceTest,
       AcceptJsonMimeTypeFromProxyForEncryptedReporting) {
  bool completed = false;
  DeviceManagementStatus final_status = DM_STATUS_REQUEST_FAILED;
  auto config = std::make_unique<EncryptedReportingJobConfiguration>(
      shared_url_loader_factory_, kServiceUrl, base::DictValue(),
      /*dm_token=*/"", kClientID, /*network_name_cache=*/nullptr,
      base::DoNothing(),
      base::BindLambdaForTesting([&](DeviceManagementService::Job*,
                                     DeviceManagementStatus status, int,
                                     std::optional<base::DictValue>) {
        completed = true;
        final_status = status;
      }));

  std::unique_ptr<DeviceManagementService::Job> request_job =
      service_->CreateJob(std::move(config));
  auto* request = GetPendingRequest();
  ASSERT_TRUE(request);
  EXPECT_EQ(0, request->request.load_flags & net::LOAD_BYPASS_PROXY);

  SendResponse(net::OK, 200, "{}", 0u, "application/json",
               /*was_fetched_via_proxy=*/true);

  EXPECT_TRUE(completed);
  EXPECT_EQ(DM_STATUS_SUCCESS, final_status);
  EXPECT_EQ(nullptr, GetPendingRequest());
}

TEST_F(DeviceManagementServiceTest,
       AcceptJsonMimeTypeFromProxyForRealtimeReporting) {
  MockCloudPolicyClient client(shared_url_loader_factory_, service_.get());
  client.SetDMToken(kDMToken);
  bool completed = false;
  DeviceManagementStatus final_status = DM_STATUS_REQUEST_FAILED;
  auto config = std::make_unique<RealtimeReportingJobConfiguration>(
      &client, kServiceUrl, /*include_device_info=*/false,
      base::BindLambdaForTesting(
          [&](DeviceManagementService::Job*, DeviceManagementStatus status, int,
              std::optional<base::DictValue>,
              const ::chrome::cros::reporting::proto::UploadEventsRequest&) {
            completed = true;
            final_status = status;
          }));
  ::chrome::cros::reporting::proto::UploadEventsRequest upload_request;
  upload_request.add_events();
  config->AddRequest(std::move(upload_request));

  std::unique_ptr<DeviceManagementService::Job> request_job =
      service_->CreateJob(std::move(config));
  auto* request = GetPendingRequest();
  ASSERT_TRUE(request);
  EXPECT_EQ(0, request->request.load_flags & net::LOAD_BYPASS_PROXY);

  SendResponse(net::OK, 200, "{}", 0u, "application/json",
               /*was_fetched_via_proxy=*/true);

  EXPECT_TRUE(completed);
  EXPECT_EQ(DM_STATUS_SUCCESS, final_status);
  EXPECT_EQ(nullptr, GetPendingRequest());
}

TEST_F(DeviceManagementServiceTest,
       AcceptProtobufMimeTypeFromProxyForRealtimeReporting) {
  MockCloudPolicyClient client(shared_url_loader_factory_, service_.get());
  client.SetDMToken(kDMToken);
  bool completed = false;
  DeviceManagementStatus final_status = DM_STATUS_REQUEST_FAILED;
  auto config = std::make_unique<RealtimeReportingJobConfiguration>(
      &client, kServiceUrl, /*include_device_info=*/false,
      base::BindLambdaForTesting(
          [&](DeviceManagementService::Job*, DeviceManagementStatus status, int,
              std::optional<base::DictValue>,
              const ::chrome::cros::reporting::proto::UploadEventsRequest&) {
            completed = true;
            final_status = status;
          }));
  ::chrome::cros::reporting::proto::UploadEventsRequest upload_request;
  upload_request.add_events();
  config->AddRequest(std::move(upload_request));

  std::unique_ptr<DeviceManagementService::Job> request_job =
      service_->CreateJob(std::move(config));
  auto* request = GetPendingRequest();
  ASSERT_TRUE(request);
  EXPECT_EQ(0, request->request.load_flags & net::LOAD_BYPASS_PROXY);

  SendResponse(net::OK, 200, "{}", 0u, "application/x-protobuf",
               /*was_fetched_via_proxy=*/true);

  EXPECT_TRUE(completed);
  EXPECT_EQ(DM_STATUS_SUCCESS, final_status);
  EXPECT_EQ(nullptr, GetPendingRequest());
}

TEST_F(DeviceManagementServiceTest,
       RetryOnBadResponseFromProxyForEncryptedReporting) {
  bool completed = false;
  auto config = std::make_unique<EncryptedReportingJobConfiguration>(
      shared_url_loader_factory_, kServiceUrl, base::DictValue(),
      /*dm_token=*/"", kClientID, /*network_name_cache=*/nullptr,
      base::DoNothing(),
      base::BindLambdaForTesting(
          [&](DeviceManagementService::Job*, DeviceManagementStatus, int,
              std::optional<base::DictValue>) { completed = true; }));

  std::unique_ptr<DeviceManagementService::Job> request_job =
      service_->CreateJob(std::move(config));
  auto* request = GetPendingRequest();
  ASSERT_TRUE(request);
  EXPECT_EQ(0, request->request.load_flags & net::LOAD_BYPASS_PROXY);

  SendResponse(net::OK, 200, "<html>proxy error</html>", 0u, "text/html",
               /*was_fetched_via_proxy=*/true);

  EXPECT_FALSE(completed);
  request = GetPendingRequest();
  ASSERT_TRUE(request);
  EXPECT_NE(0, request->request.load_flags & net::LOAD_BYPASS_PROXY);
}

TEST_F(DeviceManagementServiceTest,
       RetryOnJsonMimeTypeFromProxyWhenKillSwitchDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      policy::features::kReportingAcceptExpectedMimeTypeFromProxy);

  bool completed = false;
  auto config = std::make_unique<EncryptedReportingJobConfiguration>(
      shared_url_loader_factory_, kServiceUrl, base::DictValue(),
      /*dm_token=*/"", kClientID, /*network_name_cache=*/nullptr,
      base::DoNothing(),
      base::BindLambdaForTesting(
          [&](DeviceManagementService::Job*, DeviceManagementStatus, int,
              std::optional<base::DictValue>) { completed = true; }));

  std::unique_ptr<DeviceManagementService::Job> request_job =
      service_->CreateJob(std::move(config));
  auto* request = GetPendingRequest();
  ASSERT_TRUE(request);
  EXPECT_EQ(0, request->request.load_flags & net::LOAD_BYPASS_PROXY);

  SendResponse(net::OK, 200, "{}", 0u, "application/json",
               /*was_fetched_via_proxy=*/true);

  EXPECT_FALSE(completed);
  request = GetPendingRequest();
  ASSERT_TRUE(request);
  EXPECT_NE(0, request->request.load_flags & net::LOAD_BYPASS_PROXY);
}

TEST_F(DeviceManagementServiceTest, RetryOnNetworkChanges) {
  // Make a request.
  EXPECT_CALL(*this, OnJobDone(_, _, _, _)).Times(0);
  EXPECT_CALL(*this, OnJobRetry(0, std::string()));
  EXPECT_CALL(*this, OnShouldJobRetry(_, _)).Times(0);

  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartRegistrationJob());
  auto* request = GetPendingRequest();
  // Not a retry.
  CheckURLAndQueryParams(request, dm_protocol::kValueRequestRegister, kClientID,
                         "");
  const std::string original_upload_data(
      network::GetUploadData(request->request));

  // Make it fail with ERR_NETWORK_CHANGED.
  SendResponse(net::ERR_NETWORK_CHANGED, 0, std::string());

  // Verify that a new fetch was started that retries this job, after
  // having called OnJobRetry.
  Mock::VerifyAndClearExpectations(this);
  request = GetPendingRequest();
  ASSERT_TRUE(request);
  EXPECT_EQ(original_upload_data, network::GetUploadData(request->request));
  // Retry with last error net::ERR_NETWORK_CHANGED.
  CheckURLAndQueryParams(request, dm_protocol::kValueRequestRegister, kClientID,
                         base::NumberToString(net::ERR_NETWORK_CHANGED));
}

TEST_F(DeviceManagementServiceTest, PolicyFetchRetryImmediately) {
  // We must not wait before a policy fetch retry, so this must not time out.
  policy::DeviceManagementService::SetRetryDelayForTesting(60000);

  // Make a request.
  EXPECT_CALL(*this, OnJobDone(_, _, _, _)).Times(0);
  EXPECT_CALL(*this, OnJobRetry(0, std::string()));
  EXPECT_CALL(*this, OnShouldJobRetry(_, _)).Times(0);

  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartPolicyFetchJob());
  auto* request = GetPendingRequest();
  // Not a retry.
  CheckURLAndQueryParams(request, dm_protocol::kValueRequestPolicy, kClientID,
                         "");
  const std::string original_upload_data(
      network::GetUploadData(request->request));

  // Make it fail with ERR_NETWORK_CHANGED.
  SendResponse(net::ERR_NETWORK_CHANGED, 0, std::string());

  // Verify that a new fetch was started that retries this job, after
  // having called OnJobRetry.
  Mock::VerifyAndClearExpectations(this);
  request = GetPendingRequest();
  ASSERT_TRUE(request);
  EXPECT_EQ(original_upload_data, network::GetUploadData(request->request));
  // Retry with last error net::ERR_NETWORK_CHANGED.
  CheckURLAndQueryParams(request, dm_protocol::kValueRequestPolicy, kClientID,
                         base::NumberToString(net::ERR_NETWORK_CHANGED));

  // Request is succeeded with retry.
  EXPECT_CALL(*this, OnJobDone(_, DM_STATUS_SUCCESS, _, _));
  EXPECT_CALL(*this, OnJobRetry(_, _)).Times(0);
  EXPECT_CALL(*this, OnShouldJobRetry(_, _));
  expected_retry_count_ = 1;
  SendResponse(net::OK, 200, std::string());
  Mock::VerifyAndClearExpectations(this);
}

TEST_F(DeviceManagementServiceTest, RetryLimit) {
  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartRegistrationJob());

  // Simulate `DeviceManagementService::kMaxRetries` failed network requests.
  for (int i = 0; i < DeviceManagementService::kMaxRetries; ++i) {
    // Make the current fetcher fail with ERR_NETWORK_CHANGED.
    auto* request = GetPendingRequest();
    ASSERT_TRUE(request);
    EXPECT_CALL(*this, OnJobDone(_, _, _, _)).Times(0);
    EXPECT_CALL(*this, OnJobRetry(0, std::string()));
    EXPECT_CALL(*this, OnShouldJobRetry(_, _)).Times(0);
    if (i == 0) {
      // Not a retry.
      CheckURLAndQueryParams(request, dm_protocol::kValueRequestRegister,
                             kClientID, "");
    } else {
      // Retry with last error net::ERR_NETWORK_CHANGED.
      CheckURLAndQueryParams(request, dm_protocol::kValueRequestRegister,
                             kClientID,
                             base::NumberToString(net::ERR_NETWORK_CHANGED));
    }
    SendResponse(net::ERR_NETWORK_CHANGED, 0, std::string());
    Mock::VerifyAndClearExpectations(this);
  }

  // At the next failure the DeviceManagementService should give up retrying and
  // pass the error code to the job's owner.
  EXPECT_CALL(*this, OnJobDone(_, DM_STATUS_REQUEST_FAILED, _, _));
  EXPECT_CALL(*this, OnJobRetry(_, _)).Times(0);
  SendResponse(net::ERR_NETWORK_CHANGED, 0, std::string());
  Mock::VerifyAndClearExpectations(this);
}

TEST_F(DeviceManagementServiceTest, CancelDuringRetry) {
  // Make a request.
  EXPECT_CALL(*this, OnJobDone(_, _, _, _)).Times(0);
  EXPECT_CALL(*this, OnJobRetry(0, std::string()));
  EXPECT_CALL(*this, OnShouldJobRetry(_, _)).Times(0);

  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartRegistrationJob());

  // Make it fail with ERR_NETWORK_CHANGED.
  SendResponse(net::ERR_NETWORK_CHANGED, 0, std::string());

  // Before we retry, cancel the job
  request_job.reset();

  // We must not crash
  base::RunLoop().RunUntilIdle();
}

// Tests that authorization data is correctly added to the request.
class DeviceManagementRequestAuthTest : public DeviceManagementServiceTestBase {
 public:
  DeviceManagementRequestAuthTest(const DeviceManagementRequestAuthTest&) =
      delete;
  DeviceManagementRequestAuthTest& operator=(
      const DeviceManagementRequestAuthTest&) = delete;

 protected:
  DeviceManagementRequestAuthTest() = default;
  ~DeviceManagementRequestAuthTest() override = default;

  std::unique_ptr<DeviceManagementService::Job> StartJobWithAuthData(
      DMAuth auth,
      std::optional<std::string> oauth_token) {
    EXPECT_CALL(*this, OnJobDone(_, DM_STATUS_SUCCESS, _, _));
    EXPECT_CALL(*this, OnJobRetry(_, _)).Times(0);

    // Job type is not really relevant for the test.
    std::unique_ptr<DeviceManagementService::Job> job =
        StartJob(DeviceManagementService::JobConfiguration::TYPE_POLICY_FETCH,
                 /*critical=*/false, std::move(auth),
                 oauth_token ? *oauth_token : std::optional<std::string>());
    return job;
  }

  // Returns vector containing all values for the OAuth query param.
  std::vector<std::string> GetOAuthParams(
      const network::TestURLLoaderFactory::PendingRequest& request) {
    QueryParams query_params(request.request.url.GetQuery());
    return query_params.GetParams(dm_protocol::kParamOAuthToken);
  }

  // Returns the value of 'Authorization' header if found.
  std::optional<std::string> GetAuthHeader(
      const network::TestURLLoaderFactory::PendingRequest& request) {
    return request.request.headers.GetHeader(dm_protocol::kAuthHeader);
  }
};

TEST_F(DeviceManagementRequestAuthTest, OnlyOAuthToken) {
  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartJobWithAuthData(DMAuth::NoAuth(), kOAuthToken));
  EXPECT_CALL(*this, OnShouldJobRetry(200, std::string()));

  const network::TestURLLoaderFactory::PendingRequest* request =
      GetPendingRequest();
  ASSERT_TRUE(request);

#if BUILDFLAG(IS_IOS)
  EXPECT_EQ(base::StrCat({kOAuthAuthorizationHeaderPrefix, kOAuthToken}),
            GetAuthHeader(*request));
  EXPECT_TRUE(GetOAuthParams(*request).empty());
#else
  const std::vector<std::string> params = GetOAuthParams(*request);
  ASSERT_EQ(1u, params.size());
  EXPECT_EQ(kOAuthToken, params[0]);
  EXPECT_FALSE(GetAuthHeader(*request));
#endif

  SendResponse(net::OK, 200, std::string());
}

TEST_F(DeviceManagementRequestAuthTest, OnlyDMToken) {
  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartJobWithAuthData(DMAuth::FromDMToken(kDMToken),
                           std::nullopt /* oauth_token */));
  EXPECT_CALL(*this, OnShouldJobRetry(200, std::string()));

  const network::TestURLLoaderFactory::PendingRequest* request =
      GetPendingRequest();
  ASSERT_TRUE(request);

  const std::vector<std::string> params = GetOAuthParams(*request);
  EXPECT_EQ(0u, params.size());
  EXPECT_EQ(base::StrCat({dm_protocol::kDMTokenAuthHeaderPrefix, kDMToken}),
            GetAuthHeader(*request));

  SendResponse(net::OK, 200, std::string());
}

TEST_F(DeviceManagementRequestAuthTest, OnlyEnrollmentToken) {
  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartJobWithAuthData(DMAuth::FromEnrollmentToken(kEnrollmentToken),
                           std::nullopt /* oauth_token */));
  EXPECT_CALL(*this, OnShouldJobRetry(200, std::string()));

  const network::TestURLLoaderFactory::PendingRequest* request =
      GetPendingRequest();
  ASSERT_TRUE(request);

  const std::vector<std::string> params = GetOAuthParams(*request);
  EXPECT_EQ(0u, params.size());
  EXPECT_EQ(base::StrCat({dm_protocol::kEnrollmentTokenAuthHeaderPrefix,
                          kEnrollmentToken}),
            GetAuthHeader(*request));

  SendResponse(net::OK, 200, std::string());
}

#if !BUILDFLAG(IS_IOS)
// Cannot test requests with an oauth token and another authorization token on
// iOS because they both use the "Authorization" header.

TEST_F(DeviceManagementRequestAuthTest, OAuthAndDMToken) {
  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartJobWithAuthData(DMAuth::FromDMToken(kDMToken), kOAuthToken));
  EXPECT_CALL(*this, OnShouldJobRetry(200, std::string()));

  const network::TestURLLoaderFactory::PendingRequest* request =
      GetPendingRequest();
  ASSERT_TRUE(request);

  std::vector<std::string> params = GetOAuthParams(*request);
  ASSERT_EQ(1u, params.size());
  EXPECT_EQ(kOAuthToken, params[0]);
  EXPECT_EQ(base::StrCat({dm_protocol::kDMTokenAuthHeaderPrefix, kDMToken}),
            GetAuthHeader(*request));

  SendResponse(net::OK, 200, std::string());
}

TEST_F(DeviceManagementRequestAuthTest, OAuthAndEnrollmentToken) {
  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartJobWithAuthData(DMAuth::FromEnrollmentToken(kEnrollmentToken),
                           kOAuthToken));
  EXPECT_CALL(*this, OnShouldJobRetry(200, std::string()));

  const network::TestURLLoaderFactory::PendingRequest* request =
      GetPendingRequest();
  ASSERT_TRUE(request);

  std::vector<std::string> params = GetOAuthParams(*request);
  ASSERT_EQ(1u, params.size());
  EXPECT_EQ(kOAuthToken, params[0]);
  EXPECT_EQ(base::StrCat({dm_protocol::kEnrollmentTokenAuthHeaderPrefix,
                          kEnrollmentToken}),
            GetAuthHeader(*request));

  SendResponse(net::OK, 200, std::string());
}

TEST_F(DeviceManagementRequestAuthTest, OidcAuthAndIdToken) {
  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartJobWithAuthData(DMAuth::FromOidcResponse(kIdToken), kOAuthToken));
  EXPECT_CALL(*this, OnShouldJobRetry(200, std::string()));

  const network::TestURLLoaderFactory::PendingRequest* request =
      GetPendingRequest();
  ASSERT_TRUE(request);

  std::vector<std::string> params = GetOAuthParams(*request);
  ASSERT_EQ(0u, params.size());
  EXPECT_EQ(
      base::StrCat({dm_protocol::kOidcAuthHeaderPrefix,
                    dm_protocol::kOidcAuthTokenHeaderPrefix, kOAuthToken, ",",
                    dm_protocol::kOidcIdTokenHeaderPrefix, kIdToken}),
      GetAuthHeader(*request));
  QueryParams query_params(request->request.url.GetQuery());

  SendResponse(net::OK, 200, std::string());
}
#endif

#if defined(GTEST_HAS_DEATH_TEST)
TEST_F(DeviceManagementRequestAuthTest, CannotUseOAuthTokenAsAuthData) {
  // Job type is not really relevant for the test.
  ASSERT_DEATH(StartJobWithAuthData(DMAuth::FromOAuthToken(kOAuthToken), ""),
               "");
}
#endif  // GTEST_HAS_DEATH_TEST

class DeviceManagementServiceTestWithTimeManipulation
    : public DeviceManagementServiceTestBase {
 protected:
  DeviceManagementServiceTestWithTimeManipulation()
      : DeviceManagementServiceTestBase(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}
  base::TimeDelta GetTimeoutDuration() const { return timeout_test_duration_; }
  static constexpr base::TimeDelta timeout_test_duration_ = base::Seconds(30);
};

TEST_F(DeviceManagementServiceTestWithTimeManipulation,
       BrowserRegistrationRequestWithTimeout) {
  // In enrollment timeout cases, expected status is DM_STATUS_REQUEST_FAILED,
  // and expected net error is NET_ERROR(TIMED_OUT, -7)
  EXPECT_CALL(*this, OnJobDone(_, DM_STATUS_REQUEST_FAILED, _, ""));
  EXPECT_CALL(*this, OnJobRetry(_, _)).Times(0);

  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartBrowserRegistrationJob("", DeviceManagementService::Job::NO_RETRY,
                                  GetTimeoutDuration()));
  ASSERT_TRUE(GetPendingRequest());

  // fast forward 30+ seconds
  task_environment_.FastForwardBy(GetTimeoutDuration() + base::Seconds(1));
}

TEST_F(DeviceManagementServiceTestWithTimeManipulation,
       OidcEnrollmentRequestWithTimeout) {
  // In enrollment timeout cases, expected status is DM_STATUS_REQUEST_FAILED,
  // and expected net error is NET_ERROR(TIMED_OUT, -7)
  EXPECT_CALL(*this, OnJobDone(_, DM_STATUS_REQUEST_FAILED, _, ""));
  EXPECT_CALL(*this, OnJobRetry(_, _)).Times(0);

  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartOidcEnrollmentJob("", DeviceManagementService::Job::NO_RETRY,
                             GetTimeoutDuration()));
  ASSERT_TRUE(GetPendingRequest());

  // fast forward 30+ seconds
  task_environment_.FastForwardBy(GetTimeoutDuration() + base::Seconds(1));
}

class DeviceManagementServiceQueueTest : public ::testing::Test {
 protected:
  DeviceManagementServiceQueueTest()
      : task_environment_(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {
    shared_url_loader_factory_ =
        base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
            &url_loader_factory_);
    ResetService(/*initialize=*/true);
  }

  ~DeviceManagementServiceQueueTest() override {
    DeviceManagementService::SetRetryDelayForTesting(0);
    service_.reset();
    task_environment_.FastForwardBy(base::TimeDelta());
  }

  void ResetService(bool initialize) {
    auto configuration =
        std::make_unique<MockDeviceManagementServiceConfiguration>(kServiceUrl);
    service_ =
        std::make_unique<DeviceManagementService>(std::move(configuration));
    if (initialize) {
      service_->ScheduleInitialization(0);
      task_environment_.FastForwardBy(base::TimeDelta());
    }
  }

  std::unique_ptr<DMServerJobConfiguration> MakeConfig(
      DeviceManagementService::JobConfiguration::JobType type,
      const std::string& client_id,
      std::optional<std::string> profile_id = std::nullopt,
      DMServerJobConfiguration::Callback callback = base::DoNothing()) {
    auto params = DMServerJobConfiguration::CreateParams::WithoutClient(
        type, service_.get(), client_id, shared_url_loader_factory_);
    params.auth_data = DMAuth::FromDMToken(kDMToken);
    params.profile_id = std::move(profile_id);
    params.callback = std::move(callback);
    return std::make_unique<DMServerJobConfiguration>(std::move(params));
  }

  static constexpr char kRealtimeReportingUrl[] =
      "https://realtime.example.com/events";

  std::unique_ptr<RealtimeReportingJobConfiguration> MakeRealtimeConfig(
      const std::string& client_id,
      std::optional<std::string> profile_id = std::nullopt,
      const std::string& event_id = "event-1",
      RealtimeReportingJobConfiguration::UploadCompleteCallback callback =
          base::DoNothing()) {
    auto client = profile_id ? std::make_unique<CloudPolicyClient>(
                                   *profile_id, service_.get(),
                                   shared_url_loader_factory_,
                                   CloudPolicyClient::DeviceDMTokenCallback())
                             : std::make_unique<CloudPolicyClient>(
                                   service_.get(), shared_url_loader_factory_,
                                   CloudPolicyClient::DeviceDMTokenCallback());
    client->SetupRegistration(kDMToken, client_id, {});
    auto config = std::make_unique<RealtimeReportingJobConfiguration>(
        client.get(), kRealtimeReportingUrl,
        /*include_device_info=*/!profile_id.has_value(), std::move(callback));
    ::chrome::cros::reporting::proto::UploadEventsRequest request;
    auto* event = request.add_events();
    event->set_event_id(event_id);
    event->mutable_browser_extension_install_event()->set_id("ext-id");
    config->AddRequest(std::move(request));
    return config;
  }

  void CompletePendingRequest(size_t index,
                              net::Error net_error = net::OK,
                              int http_status = 200,
                              const std::string& body = std::string()) {
    ASSERT_LT(index, url_loader_factory_.pending_requests()->size());
    const GURL url =
        (*url_loader_factory_.pending_requests())[index].request.url;
    auto head = network::mojom::URLResponseHead::New();
    std::string headers = base::StringPrintf(
        "HTTP/1.1 %d OK\nContent-Type: application/x-protobuffer\n\n",
        http_status);
    head->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
        net::HttpUtil::AssembleRawHeaders(headers));
    head->mime_type = "application/x-protobuffer";
    url_loader_factory_.SimulateResponseForPendingRequest(
        url, network::URLLoaderCompletionStatus(net_error), std::move(head),
        body);
  }

  std::string GetPendingRequestParam(size_t index, const std::string& key) {
    if (index >= url_loader_factory_.pending_requests()->size()) {
      return std::string();
    }
    std::string value;
    net::GetValueForKeyInQuery(
        (*url_loader_factory_.pending_requests())[index].request.url, key,
        &value);
    return value;
  }

  base::test::ScopedFeatureList scoped_feature_list_{
      features::kQueueContendingDMServerRequests};
  base::test::SingleThreadTaskEnvironment task_environment_;
  network::TestURLLoaderFactory url_loader_factory_;
  scoped_refptr<network::WeakWrapperSharedURLLoaderFactory>
      shared_url_loader_factory_;
  std::unique_ptr<DeviceManagementService> service_;
  base::HistogramTester histogram_tester_;
};

TEST_F(DeviceManagementServiceQueueTest, FeatureDisabledDoesNotQueue) {
  base::test::ScopedFeatureList disabled_feature;
  disabled_feature.InitAndDisableFeature(
      features::kQueueContendingDMServerRequests);

  auto job1 = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_POLICY_FETCH, kClientID));
  auto job2 = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_CHROME_DESKTOP_REPORT,
      kClientID));

  EXPECT_EQ(2u, url_loader_factory_.pending_requests()->size());
  EXPECT_TRUE(
      histogram_tester_
          .GetTotalCountsForPrefix("Enterprise.DMServerRequestQueueWaitTime.")
          .empty());
  EXPECT_TRUE(histogram_tester_
                  .GetTotalCountsForPrefix(
                      "Enterprise.DMServerRequestQueueWatchdogEvicted.")
                  .empty());
}

TEST_F(DeviceManagementServiceQueueTest,
       SerializesContendingRequestsInSameBrowserScope) {
  bool job1_done = false;
  bool job2_done = false;
  auto job1 = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_POLICY_FETCH, kClientID,
      std::nullopt,
      base::BindOnce([](bool* done, DMServerJobResult) { *done = true; },
                     &job1_done)));
  auto job2 = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_CHROME_DESKTOP_REPORT,
      kClientID, std::nullopt,
      base::BindOnce([](bool* done, DMServerJobResult) { *done = true; },
                     &job2_done)));

  // Only the first request starts; the second waits in the scope queue.
  ASSERT_EQ(1u, url_loader_factory_.pending_requests()->size());
  EXPECT_EQ(dm_protocol::kValueRequestPolicy,
            GetPendingRequestParam(0, dm_protocol::kParamRequest));
  histogram_tester_.ExpectUniqueTimeSample(
      "Enterprise.DMServerRequestQueueWaitTime.PolicyFetch", base::TimeDelta(),
      1);

  task_environment_.FastForwardBy(base::Seconds(2));
  CompletePendingRequest(0);
  EXPECT_TRUE(job1_done);
  EXPECT_FALSE(job2_done);

  // Pumping the queue starts the report with a 2s wait time.
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_EQ(1u, url_loader_factory_.pending_requests()->size());
  EXPECT_EQ(dm_protocol::kValueRequestChromeDesktopReport,
            GetPendingRequestParam(0, dm_protocol::kParamRequest));
  histogram_tester_.ExpectUniqueSample(
      "Enterprise.DMServerRequestQueueWatchdogEvicted.PolicyFetch", false, 1);
  histogram_tester_.ExpectUniqueTimeSample(
      "Enterprise.DMServerRequestQueueWaitTime.ChromeDesktopReport",
      base::Seconds(2), 1);

  CompletePendingRequest(0);
  EXPECT_TRUE(job2_done);
  histogram_tester_.ExpectUniqueSample(
      "Enterprise.DMServerRequestQueueWatchdogEvicted.ChromeDesktopReport",
      false, 1);
}

TEST_F(DeviceManagementServiceQueueTest,
       ReentrantCallbackCreatesAndCancelsJobsWhilePendingExists) {
  std::unique_ptr<DeviceManagementService::Job> canceled_pending;
  std::unique_ptr<DeviceManagementService::Job> reentrant_low;
  bool active_done = false;
  bool canceled_done = false;
  bool surviving_done = false;
  bool reentrant_done = false;

  auto active_job = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_POLICY_FETCH, kClientID,
      std::nullopt,
      base::BindLambdaForTesting([this, &active_done, &canceled_pending,
                                  &reentrant_low,
                                  &reentrant_done](DMServerJobResult) {
        active_done = true;
        // Synchronously cancel one pending job and create another job in the
        // same scope while `PumpScopeQueue` is still pending and
        // `surviving_pending` remains queued.
        canceled_pending.reset();
        reentrant_low = service_->CreateJob(MakeConfig(
            DeviceManagementService::JobConfiguration::
                TYPE_UPLOAD_FM_REGISTRATION_TOKEN,
            kClientID, std::nullopt,
            base::BindLambdaForTesting([&reentrant_done](DMServerJobResult) {
              reentrant_done = true;
            })));
        // `reentrant_low` must queue behind `surviving_pending` rather than
        // starting synchronously while `active_job` is null.
        EXPECT_EQ(0u, url_loader_factory_.pending_requests()->size());
      })));
  canceled_pending = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_POLICY_FETCH, kClientID,
      std::nullopt,
      base::BindLambdaForTesting(
          [&canceled_done](DMServerJobResult) { canceled_done = true; })));
  auto surviving_pending = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_CHROME_DESKTOP_REPORT,
      kClientID, std::nullopt,
      base::BindLambdaForTesting(
          [&surviving_done](DMServerJobResult) { surviving_done = true; })));
  ASSERT_EQ(1u, url_loader_factory_.pending_requests()->size());

  // Completing `active_job` releases the lease, runs the re-entrant callback
  // synchronously, and then `SimulateResponseForPendingRequest()` pumps posted
  // `PumpScopeQueue` tasks, starting only the higher-priority
  // `surviving_pending` report (skipping `canceled_pending` and ignoring any
  // duplicate `PumpScopeQueue` task).
  CompletePendingRequest(0);
  EXPECT_TRUE(active_done);
  EXPECT_TRUE(reentrant_low);
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_EQ(1u, url_loader_factory_.pending_requests()->size());
  EXPECT_EQ(dm_protocol::kValueRequestChromeDesktopReport,
            GetPendingRequestParam(0, dm_protocol::kParamRequest));

  CompletePendingRequest(0);
  EXPECT_TRUE(surviving_done);
  EXPECT_FALSE(canceled_done);
  EXPECT_FALSE(reentrant_done);

  // Completing `surviving_pending` releases the slot for `reentrant_low`.
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_EQ(1u, url_loader_factory_.pending_requests()->size());
  EXPECT_EQ(dm_protocol::kValueRequestFmRegistrationTokenUpload,
            GetPendingRequestParam(0, dm_protocol::kParamRequest));
  CompletePendingRequest(0);
  EXPECT_TRUE(reentrant_done);
}

TEST_F(DeviceManagementServiceQueueTest, IndependentScopesRunConcurrently) {
  auto browser_job = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_CHROME_DESKTOP_REPORT,
      "browser-client-id"));
  auto profile_a_job = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_CHROME_PROFILE_REPORT,
      "profile-a-client", "profile-a"));
  auto profile_b_job = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_CHROME_PROFILE_REPORT,
      "profile-b-client", "profile-b"));
  // Jobs with an empty `client_id` fall back to keying on `profile_id`,
  // running concurrently with `client_id`-scoped jobs while serializing
  // within that `profile_id`.
  auto profile_only_job1 = service_->CreateJob(
      MakeConfig(DeviceManagementService::JobConfiguration::TYPE_POLICY_FETCH,
                 /*client_id=*/"", "profile-only"));
  auto profile_only_job2 = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_CHROME_PROFILE_REPORT,
      /*client_id=*/"", "profile-only"));

  EXPECT_EQ(4u, url_loader_factory_.pending_requests()->size());
}

TEST_F(DeviceManagementServiceQueueTest, PriorityOrderingAndFifoWithinTier) {
  using JobConfiguration = DeviceManagementService::JobConfiguration;

  // Initial job holds the slot while we enqueue jobs across all three tiers
  // (low, then medium, then high) so dispatch order proves both tier priority
  // and FIFO ordering within each tier.
  auto holder = service_->CreateJob(
      MakeConfig(JobConfiguration::TYPE_POLICY_FETCH, kClientID));
  ASSERT_EQ(1u, url_loader_factory_.pending_requests()->size());

  const std::vector<JobConfiguration::JobType> queued_types = {
      // kLow
      JobConfiguration::TYPE_UPLOAD_FM_REGISTRATION_TOKEN,
      JobConfiguration::TYPE_UPLOAD_POLICY_VALIDATION_REPORT,
      JobConfiguration::TYPE_DETERMINE_PROMOTION_ELIGIBILITY,
      // kMedium
      JobConfiguration::TYPE_CHROME_DESKTOP_REPORT,
      JobConfiguration::TYPE_REMOTE_COMMANDS,
      JobConfiguration::TYPE_BROWSER_UPLOAD_PUBLIC_KEY,
      JobConfiguration::TYPE_CERT_PROVISIONING_REQUEST,
      JobConfiguration::TYPE_UPLOAD_CERTIFICATE,
      JobConfiguration::TYPE_GENERATE_CHROME_PROFILE_CHALLENGE,
      JobConfiguration::TYPE_REQUEST_SAML_URL,
      JobConfiguration::TYPE_ATTRIBUTE_UPDATE_PERMISSION,
      JobConfiguration::TYPE_ATTRIBUTE_UPDATE,
      JobConfiguration::TYPE_API_AUTH_CODE_FETCH,
      // kHigh
      JobConfiguration::TYPE_POLICY_FETCH,
      JobConfiguration::TYPE_RENEW_DM_TOKEN,
      JobConfiguration::TYPE_TOKEN_BASED_DEVICE_REGISTRATION,
      JobConfiguration::TYPE_POLICY_AGENT_REGISTRATION,
      JobConfiguration::TYPE_USER_MANAGEMENT_STATUS_AND_POLICIES,
  };
  std::vector<std::unique_ptr<DeviceManagementService::Job>> jobs;
  jobs.reserve(queued_types.size());
  for (JobConfiguration::JobType type : queued_types) {
    jobs.push_back(service_->CreateJob(MakeConfig(type, kClientID)));
  }

  // Still only the holder is in flight.
  ASSERT_EQ(1u, url_loader_factory_.pending_requests()->size());

  const std::vector<const char*> expected_order = {
      // kHigh (FIFO)
      dm_protocol::kValueRequestPolicy,
      dm_protocol::kValueRequestRenewDmToken,
      dm_protocol::kValueRequestTokenBasedRegister,
      dm_protocol::kValueRequestRegisterPolicyAgent,
      dm_protocol::kValueRequestUserManagementStatusAndPolicies,
      // kMedium (FIFO)
      dm_protocol::kValueRequestChromeDesktopReport,
      dm_protocol::kValueRequestRemoteCommands,
      dm_protocol::kValueBrowserUploadPublicKey,
      dm_protocol::kValueRequestCertProvisioningRequest,
      dm_protocol::kValueRequestUploadCertificate,
      dm_protocol::kValueRequestGenerateChromeProfileChallenge,
      dm_protocol::kValueRequestPublicSamlUser,
      dm_protocol::kValueRequestDeviceAttributeUpdatePermission,
      dm_protocol::kValueRequestDeviceAttributeUpdate,
      dm_protocol::kValueRequestApiAuthorization,
      // kLow (FIFO)
      dm_protocol::kValueRequestFmRegistrationTokenUpload,
      dm_protocol::kValueRequestUploadPolicyValidationReport,
      dm_protocol::kValueRequestDeterminePromotionEligibility,
  };

  for (const char* expected_request : expected_order) {
    CompletePendingRequest(0);
    task_environment_.FastForwardBy(base::TimeDelta());
    ASSERT_EQ(1u, url_loader_factory_.pending_requests()->size());
    EXPECT_EQ(expected_request,
              GetPendingRequestParam(0, dm_protocol::kParamRequest));
  }
  CompletePendingRequest(0);
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(0u, url_loader_factory_.pending_requests()->size());
}

TEST_F(DeviceManagementServiceQueueTest, StartupBufferedJobsOrderedByPriority) {
  ResetService(/*initialize=*/false);
  auto fm_token =
      service_->CreateJob(MakeConfig(DeviceManagementService::JobConfiguration::
                                         TYPE_UPLOAD_FM_REGISTRATION_TOKEN,
                                     kClientID));
  auto report = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_CHROME_DESKTOP_REPORT,
      kClientID));
  auto commands = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_REMOTE_COMMANDS,
      kClientID));
  auto policy_fetch = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_POLICY_FETCH, kClientID));

  EXPECT_EQ(0u, url_loader_factory_.pending_requests()->size());

  service_->ScheduleInitialization(0);
  task_environment_.FastForwardBy(base::TimeDelta());

  // Policy fetch (high) acquires the slot ahead of report and commands
  // (medium, FIFO) and FM token upload (low), even though FM token was
  // buffered first.
  const std::vector<const char*> expected_order = {
      dm_protocol::kValueRequestPolicy,
      dm_protocol::kValueRequestChromeDesktopReport,
      dm_protocol::kValueRequestRemoteCommands,
      dm_protocol::kValueRequestFmRegistrationTokenUpload,
  };
  for (const char* expected_request : expected_order) {
    ASSERT_EQ(1u, url_loader_factory_.pending_requests()->size());
    EXPECT_EQ(expected_request,
              GetPendingRequestParam(0, dm_protocol::kParamRequest));
    CompletePendingRequest(0);
    task_environment_.FastForwardBy(base::TimeDelta());
  }
  EXPECT_EQ(0u, url_loader_factory_.pending_requests()->size());
}

TEST_F(DeviceManagementServiceQueueTest,
       AllScopedDMServerRequestsQueueByPriorityAndUnscopedBypass) {
  // Hold the profile scope slot with a policy fetch.
  auto holder = service_->CreateJob(
      MakeConfig(DeviceManagementService::JobConfiguration::TYPE_POLICY_FETCH,
                 kClientID, kProfileID));
  ASSERT_EQ(1u, url_loader_factory_.pending_requests()->size());

  // Promotion eligibility, signals-only profile report, cert provisioning,
  // attestation challenge, and extension-install policy fetches all queue in
  // the same profile scope rather than bypassing.
  auto promotion_eligibility_job =
      service_->CreateJob(MakeConfig(DeviceManagementService::JobConfiguration::
                                         TYPE_DETERMINE_PROMOTION_ELIGIBILITY,
                                     kClientID, kProfileID));

  auto signals_config = MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_CHROME_PROFILE_REPORT,
      kClientID, kProfileID);
  signals_config->request()
      ->mutable_chrome_profile_report_request()
      ->set_report_type(
          em::ChromeProfileReportRequest::PROFILE_SECURITY_SIGNALS);
  auto signals_job = service_->CreateJob(std::move(signals_config));

  auto certificate_config = MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_BROWSER_UPLOAD_PUBLIC_KEY,
      kClientID, kProfileID);
  certificate_config->request()
      ->mutable_browser_public_key_upload_request()
      ->set_provision_certificate(true);
  auto certificate_job = service_->CreateJob(std::move(certificate_config));

  auto challenge_job =
      service_->CreateJob(MakeConfig(DeviceManagementService::JobConfiguration::
                                         TYPE_GENERATE_CHROME_PROFILE_CHALLENGE,
                                     kClientID, kProfileID));

  // Extension-install policy fetches omit `profile_id` in production (copying
  // the profile's `client_id`), and must still queue in the same scope as
  // requests that pass `profile_id`.
  auto extension_policy_config = MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_POLICY_FETCH, kClientID);
  extension_policy_config->request()
      ->mutable_policy_request()
      ->add_requests()
      ->set_policy_type(
          dm_protocol::kChromeExtensionInstallUserCloudPolicyType);
  auto extension_policy_job =
      service_->CreateJob(std::move(extension_policy_config));

  ASSERT_EQ(1u, url_loader_factory_.pending_requests()->size());

  // Unscoped DMServer jobs (empty `client_id`, no `profile_id`) bypass the
  // queue even for normally queued job types.
  auto unscoped_job = service_->CreateJob(
      MakeConfig(DeviceManagementService::JobConfiguration::TYPE_POLICY_FETCH,
                 /*client_id=*/""));
  ASSERT_EQ(2u, url_loader_factory_.pending_requests()->size());
  EXPECT_EQ(dm_protocol::kValueRequestPolicy,
            GetPendingRequestParam(1, dm_protocol::kParamRequest));
  CompletePendingRequest(1);
  ASSERT_EQ(1u, url_loader_factory_.pending_requests()->size());

  // Ephemeral-ID pre-enrollment and account-check types bypass the queue even
  // when a non-empty `client_id` is passed.
  auto account_check_job = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_CHECK_USER_ACCOUNT,
      kClientID));
  auto android_check_job = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_ANDROID_MANAGEMENT_CHECK,
      kClientID));
  auto psm_job =
      service_->CreateJob(MakeConfig(DeviceManagementService::JobConfiguration::
                                         TYPE_PSM_HAS_DEVICE_STATE_REQUEST,
                                     kClientID));
  auto state_retrieval_job = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_DEVICE_STATE_RETRIEVAL,
      kClientID));
  auto auto_enrollment_job = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_AUTO_ENROLLMENT,
      kClientID));
  auto initial_enrollment_job = service_->CreateJob(
      MakeConfig(DeviceManagementService::JobConfiguration::
                     TYPE_INITIAL_ENROLLMENT_STATE_RETRIEVAL,
                 kClientID));
  ASSERT_EQ(7u, url_loader_factory_.pending_requests()->size());
  CompletePendingRequest(6);
  CompletePendingRequest(5);
  CompletePendingRequest(4);
  CompletePendingRequest(3);
  CompletePendingRequest(2);
  CompletePendingRequest(1);
  ASSERT_EQ(1u, url_loader_factory_.pending_requests()->size());

  // Remaining scoped jobs dispatch in priority order: extension-install policy
  // fetch (`kHigh`), then signals-only profile report, cert provisioning, and
  // profile challenge (`kMedium`, FIFO), then promotion eligibility (`kLow`).
  const std::vector<const char*> expected_order = {
      dm_protocol::kValueRequestPolicy,
      dm_protocol::kValueRequestChromeProfileReport,
      dm_protocol::kValueBrowserUploadPublicKey,
      dm_protocol::kValueRequestGenerateChromeProfileChallenge,
      dm_protocol::kValueRequestDeterminePromotionEligibility,
  };
  for (const char* expected_request : expected_order) {
    CompletePendingRequest(0);
    task_environment_.FastForwardBy(base::TimeDelta());
    ASSERT_EQ(1u, url_loader_factory_.pending_requests()->size());
    EXPECT_EQ(expected_request,
              GetPendingRequestParam(0, dm_protocol::kParamRequest));
  }
  CompletePendingRequest(0);
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(0u, url_loader_factory_.pending_requests()->size());
}

TEST_F(DeviceManagementServiceQueueTest,
       WatchdogEvictsLeaseWithoutCancelingSlowJob) {
  bool slow_done = false;
  bool next_done = false;
  auto slow_report = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_CHROME_DESKTOP_REPORT,
      kClientID, std::nullopt,
      base::BindOnce(
          [](bool* done, DMServerJobResult result) {
            EXPECT_EQ(DM_STATUS_SUCCESS, result.dm_status);
            *done = true;
          },
          &slow_done)));
  auto queued_policy = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_POLICY_FETCH, kClientID,
      std::nullopt,
      base::BindOnce([](bool* done, DMServerJobResult) { *done = true; },
                     &next_done)));
  auto third_commands = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_REMOTE_COMMANDS,
      kClientID));

  ASSERT_EQ(1u, url_loader_factory_.pending_requests()->size());

  // Before the 15s default watchdog expires, queued jobs still wait.
  task_environment_.FastForwardBy(base::Seconds(14));
  EXPECT_EQ(1u, url_loader_factory_.pending_requests()->size());

  // At 15s, watchdog releases the slot for policy fetch without canceling
  // the slow report.
  task_environment_.FastForwardBy(base::Seconds(1));
  ASSERT_EQ(2u, url_loader_factory_.pending_requests()->size());
  EXPECT_EQ(dm_protocol::kValueRequestChromeDesktopReport,
            GetPendingRequestParam(0, dm_protocol::kParamRequest));
  EXPECT_EQ(dm_protocol::kValueRequestPolicy,
            GetPendingRequestParam(1, dm_protocol::kParamRequest));
  histogram_tester_.ExpectUniqueSample(
      "Enterprise.DMServerRequestQueueWatchdogEvicted.ChromeDesktopReport",
      true, 1);
  histogram_tester_.ExpectUniqueTimeSample(
      "Enterprise.DMServerRequestQueueWaitTime.PolicyFetch", base::Seconds(15),
      1);

  // Completing the slow report afterwards still succeeds and does NOT release
  // the policy fetch's lease (so `third_commands` stays queued).
  CompletePendingRequest(0);
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_TRUE(slow_done);
  ASSERT_EQ(1u, url_loader_factory_.pending_requests()->size());
  EXPECT_EQ(dm_protocol::kValueRequestPolicy,
            GetPendingRequestParam(0, dm_protocol::kParamRequest));

  // Completing policy fetch releases its lease and starts `third_commands`.
  CompletePendingRequest(0);
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_TRUE(next_done);
  ASSERT_EQ(1u, url_loader_factory_.pending_requests()->size());
  EXPECT_EQ(dm_protocol::kValueRequestRemoteCommands,
            GetPendingRequestParam(0, dm_protocol::kParamRequest));
}

TEST_F(DeviceManagementServiceQueueTest,
       WatchdogEvictedImmediateRetryRequeuesBehindActiveLease) {
  bool policy_done = false;
  bool report_done = false;
  auto policy_fetch = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_POLICY_FETCH, kClientID,
      std::nullopt,
      base::BindLambdaForTesting([&policy_done](DMServerJobResult result) {
        EXPECT_EQ(DM_STATUS_SUCCESS, result.dm_status);
        policy_done = true;
      })));
  auto report = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_CHROME_DESKTOP_REPORT,
      kClientID, std::nullopt,
      base::BindLambdaForTesting([&report_done](DMServerJobResult result) {
        EXPECT_EQ(DM_STATUS_SUCCESS, result.dm_status);
        report_done = true;
      })));
  ASSERT_EQ(1u, url_loader_factory_.pending_requests()->size());

  // After the 15s watchdog evicts `policy_fetch`, `report` acquires the slot.
  task_environment_.FastForwardBy(base::Seconds(15));
  ASSERT_EQ(2u, url_loader_factory_.pending_requests()->size());
  EXPECT_EQ(dm_protocol::kValueRequestPolicy,
            GetPendingRequestParam(0, dm_protocol::kParamRequest));
  EXPECT_EQ(dm_protocol::kValueRequestChromeDesktopReport,
            GetPendingRequestParam(1, dm_protocol::kParamRequest));

  // Connection error on the evicted `policy_fetch` triggers `RETRY_IMMEDIATELY`
  // (0ms), but because its lease was cleared on eviction it must re-queue
  // behind `report` rather than running concurrently.
  CompletePendingRequest(0, net::ERR_NETWORK_CHANGED, 0);
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_EQ(1u, url_loader_factory_.pending_requests()->size());
  EXPECT_EQ(dm_protocol::kValueRequestChromeDesktopReport,
            GetPendingRequestParam(0, dm_protocol::kParamRequest));
  EXPECT_FALSE(policy_done);

  // Completing `report` after 2s releases the slot so the retried
  // `policy_fetch` acquires a fresh lease and finishes.
  task_environment_.FastForwardBy(base::Seconds(2));
  CompletePendingRequest(0);
  EXPECT_TRUE(report_done);
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_EQ(1u, url_loader_factory_.pending_requests()->size());
  EXPECT_EQ(dm_protocol::kValueRequestPolicy,
            GetPendingRequestParam(0, dm_protocol::kParamRequest));

  CompletePendingRequest(0);
  EXPECT_TRUE(policy_done);
  histogram_tester_.ExpectBucketCount(
      "Enterprise.DMServerRequestQueueWatchdogEvicted.PolicyFetch", true, 1);
  histogram_tester_.ExpectBucketCount(
      "Enterprise.DMServerRequestQueueWatchdogEvicted.PolicyFetch", false, 1);
  histogram_tester_.ExpectTimeBucketCount(
      "Enterprise.DMServerRequestQueueWaitTime.PolicyFetch", base::TimeDelta(),
      1);
  histogram_tester_.ExpectTimeBucketCount(
      "Enterprise.DMServerRequestQueueWaitTime.PolicyFetch", base::Seconds(2),
      1);
}

TEST_F(DeviceManagementServiceQueueTest, CustomWatchdogParamRespected) {
  scoped_feature_list_.Reset();
  scoped_feature_list_.InitAndEnableFeatureWithParameters(
      features::kQueueContendingDMServerRequests, {{"slot_timeout", "5s"}});

  auto slow_report = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_CHROME_DESKTOP_REPORT,
      kClientID));
  auto queued_policy = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_POLICY_FETCH, kClientID));

  task_environment_.FastForwardBy(base::Seconds(4));
  EXPECT_EQ(1u, url_loader_factory_.pending_requests()->size());

  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_EQ(2u, url_loader_factory_.pending_requests()->size());
}

TEST_F(DeviceManagementServiceQueueTest,
       DelayedRetryReleasesSlotAndRequeuesAfterBackoff) {
  DeviceManagementService::SetRetryDelayForTesting(10000);

  auto report = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_CHROME_DESKTOP_REPORT,
      kClientID));
  auto policy_fetch = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_POLICY_FETCH, kClientID));
  ASSERT_EQ(1u, url_loader_factory_.pending_requests()->size());

  // Connection error triggers `RETRY_WITH_DELAY` (10s backoff) and immediately
  // releases the slot so `policy_fetch` can run.
  CompletePendingRequest(0, net::ERR_NETWORK_CHANGED, 0);
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_EQ(1u, url_loader_factory_.pending_requests()->size());
  EXPECT_EQ(dm_protocol::kValueRequestPolicy,
            GetPendingRequestParam(0, dm_protocol::kParamRequest));
  histogram_tester_.ExpectUniqueSample(
      "Enterprise.DMServerRequestQueueWatchdogEvicted.ChromeDesktopReport",
      false, 1);

  // When the 10s retry backoff fires while `policy_fetch` is still active,
  // `report` re-enters the queue rather than overlapping `policy_fetch`.
  task_environment_.FastForwardBy(base::Seconds(10));
  ASSERT_EQ(1u, url_loader_factory_.pending_requests()->size());
  EXPECT_EQ(dm_protocol::kValueRequestPolicy,
            GetPendingRequestParam(0, dm_protocol::kParamRequest));

  // Completing `policy_fetch` lets the retrying report acquire the slot.
  CompletePendingRequest(0);
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_EQ(1u, url_loader_factory_.pending_requests()->size());
  EXPECT_EQ(dm_protocol::kValueRequestChromeDesktopReport,
            GetPendingRequestParam(0, dm_protocol::kParamRequest));
}

TEST_F(DeviceManagementServiceQueueTest, CancelActiveAndPendingJobs) {
  bool active_done = false;
  bool canceled_done = false;
  bool surviving_done = false;
  auto mark_done = [](bool* flag, DMServerJobResult) { *flag = true; };
  auto active_job = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_POLICY_FETCH, kClientID,
      std::nullopt, base::BindOnce(mark_done, &active_done)));
  auto canceled_pending = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_REMOTE_COMMANDS,
      kClientID, std::nullopt, base::BindOnce(mark_done, &canceled_done)));
  auto surviving_pending = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_CHROME_DESKTOP_REPORT,
      kClientID, std::nullopt, base::BindOnce(mark_done, &surviving_done)));
  ASSERT_EQ(1u, url_loader_factory_.pending_requests()->size());

  // Cancel the medium-priority pending job before `active_job` releases.
  canceled_pending.reset();

  // Cancel the active job; the surviving report should acquire the slot while
  // the canceled medium-priority job is skipped. `TestURLLoaderFactory` retains
  // the canceled loader entry at index 0, so the newly started report appears
  // at index 1.
  active_job.reset();
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_EQ(2u, url_loader_factory_.pending_requests()->size());
  EXPECT_EQ(dm_protocol::kValueRequestChromeDesktopReport,
            GetPendingRequestParam(1, dm_protocol::kParamRequest));
  CompletePendingRequest(1);
  EXPECT_FALSE(active_done);
  EXPECT_FALSE(canceled_done);
  EXPECT_TRUE(surviving_done);
  histogram_tester_.ExpectUniqueTimeSample(
      "Enterprise.DMServerRequestQueueWaitTime.PolicyFetch", base::TimeDelta(),
      1);
  histogram_tester_.ExpectUniqueSample(
      "Enterprise.DMServerRequestQueueWatchdogEvicted.PolicyFetch", false, 1);
  histogram_tester_.ExpectTotalCount(
      "Enterprise.DMServerRequestQueueWaitTime.RemoteCommands", 0);
  histogram_tester_.ExpectTotalCount(
      "Enterprise.DMServerRequestQueueWatchdogEvicted.RemoteCommands", 0);
  histogram_tester_.ExpectUniqueTimeSample(
      "Enterprise.DMServerRequestQueueWaitTime.ChromeDesktopReport",
      base::TimeDelta(), 1);
  histogram_tester_.ExpectUniqueSample(
      "Enterprise.DMServerRequestQueueWatchdogEvicted.ChromeDesktopReport",
      false, 1);

  // Destroying service while an active job and queued waiter exist must remain
  // safe when those jobs are destroyed afterwards.
  auto shutdown_active = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_POLICY_FETCH, kClientID));
  auto shutdown_queued = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_CHROME_DESKTOP_REPORT,
      kClientID));
  service_.reset();
  shutdown_queued.reset();
  shutdown_active.reset();
}

TEST_F(DeviceManagementServiceQueueTest,
       ImmediateRetryKeepsLeaseAndPreventsOverlap) {
  auto policy_fetch = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_POLICY_FETCH, kClientID));
  auto report = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_CHROME_DESKTOP_REPORT,
      kClientID));
  ASSERT_EQ(1u, url_loader_factory_.pending_requests()->size());
  EXPECT_EQ(dm_protocol::kValueRequestPolicy,
            GetPendingRequestParam(0, dm_protocol::kParamRequest));

  // Connection error on `TYPE_POLICY_FETCH` triggers `RETRY_IMMEDIATELY` and
  // keeps the scope lease instead of letting the report overlap.
  CompletePendingRequest(0, net::ERR_NETWORK_CHANGED, 0);
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_EQ(1u, url_loader_factory_.pending_requests()->size());
  EXPECT_EQ(dm_protocol::kValueRequestPolicy,
            GetPendingRequestParam(0, dm_protocol::kParamRequest));
  histogram_tester_.ExpectTotalCount(
      "Enterprise.DMServerRequestQueueWatchdogEvicted.PolicyFetch", 0);

  // Completing the retried fetch releases the lease and starts the report.
  CompletePendingRequest(0);
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_EQ(1u, url_loader_factory_.pending_requests()->size());
  EXPECT_EQ(dm_protocol::kValueRequestChromeDesktopReport,
            GetPendingRequestParam(0, dm_protocol::kParamRequest));
  histogram_tester_.ExpectUniqueSample(
      "Enterprise.DMServerRequestQueueWatchdogEvicted.PolicyFetch", false, 1);
}

TEST_F(DeviceManagementServiceQueueTest, NonPositiveWatchdogParamFallsBack) {
  scoped_feature_list_.Reset();
  scoped_feature_list_.InitAndEnableFeatureWithParameters(
      features::kQueueContendingDMServerRequests, {{"slot_timeout", "0s"}});
  ASSERT_TRUE(features::kDMServerRequestQueueSlotTimeout.Get().is_zero());

  auto slow_report = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_CHROME_DESKTOP_REPORT,
      kClientID));
  auto queued_policy = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_POLICY_FETCH, kClientID));

  task_environment_.FastForwardBy(base::Seconds(14));
  EXPECT_EQ(1u, url_loader_factory_.pending_requests()->size());

  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_EQ(2u, url_loader_factory_.pending_requests()->size());
}

TEST_F(DeviceManagementServiceQueueTest, InfiniteWatchdogParamFallsBack) {
  scoped_feature_list_.Reset();
  scoped_feature_list_.InitAndEnableFeatureWithParameters(
      features::kQueueContendingDMServerRequests, {{"slot_timeout", "inf"}});
  ASSERT_TRUE(features::kDMServerRequestQueueSlotTimeout.Get().is_inf());

  auto slow_report = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_CHROME_DESKTOP_REPORT,
      kClientID));
  auto queued_policy = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_POLICY_FETCH, kClientID));

  task_environment_.FastForwardBy(base::Seconds(14));
  EXPECT_EQ(1u, url_loader_factory_.pending_requests()->size());

  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_EQ(2u, url_loader_factory_.pending_requests()->size());
}

TEST_F(DeviceManagementServiceQueueTest,
       ShutdownClearsScopeQueuesAndStopsWatchdog) {
  // Pre-initialization `Shutdown()` clears startup-buffered jobs so a later
  // `ScheduleInitialization()` does not grant leases to pre-shutdown jobs.
  ResetService(/*initialize=*/false);
  auto pre_init_job = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_POLICY_FETCH, kClientID));
  service_->Shutdown();
  service_->ScheduleInitialization(0);
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(0u, url_loader_factory_.pending_requests()->size());
  pre_init_job.reset();

  ResetService(/*initialize=*/true);
  auto active_job = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_POLICY_FETCH, kClientID));
  auto queued_job = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_CHROME_DESKTOP_REPORT,
      kClientID));
  ASSERT_EQ(1u, url_loader_factory_.pending_requests()->size());

  service_->Shutdown();
  task_environment_.FastForwardBy(base::Seconds(20));

  EXPECT_EQ(1u, url_loader_factory_.pending_requests()->size());
  histogram_tester_.ExpectTotalCount(
      "Enterprise.DMServerRequestQueueWatchdogEvicted.PolicyFetch", 0);

  // Scope queues were cleared on `Shutdown()`, so a post-shutdown job in the
  // same scope is not blocked behind the stale `active_job` entry.
  auto post_shutdown_job = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_POLICY_FETCH, kClientID));
  EXPECT_EQ(2u, url_loader_factory_.pending_requests()->size());
}

TEST_F(DeviceManagementServiceQueueTest, RealtimeEventsBypassQueue) {
  // Hold both browser and profile scope slots with contending DMServer jobs.
  auto browser_holder = service_->CreateJob(
      MakeConfig(DeviceManagementService::JobConfiguration::TYPE_POLICY_FETCH,
                 "browser-client-id"));
  auto profile_holder = service_->CreateJob(
      MakeConfig(DeviceManagementService::JobConfiguration::TYPE_POLICY_FETCH,
                 "profile-client-id", kProfileID));
  ASSERT_EQ(2u, url_loader_factory_.pending_requests()->size());

  // Real-time event uploads bypass the queue and start immediately without
  // recording queue UMA.
  auto browser_realtime = service_->CreateJob(
      MakeRealtimeConfig("browser-client-id", std::nullopt, "evt-b"));
  auto profile_realtime = service_->CreateJob(
      MakeRealtimeConfig("profile-client-id", kProfileID, "evt-p"));
  ASSERT_EQ(4u, url_loader_factory_.pending_requests()->size());
  EXPECT_TRUE((*url_loader_factory_.pending_requests())[2]
                  .request.url.spec()
                  .starts_with(kRealtimeReportingUrl));
  EXPECT_TRUE((*url_loader_factory_.pending_requests())[3]
                  .request.url.spec()
                  .starts_with(kRealtimeReportingUrl));

  CompletePendingRequest(3, net::OK, 200, R"({"uploadedEventIds":["evt-p"]})");
  CompletePendingRequest(2, net::OK, 200, R"({"uploadedEventIds":["evt-b"]})");
  histogram_tester_.ExpectTotalCount(
      "Enterprise.DMServerRequestQueueWaitTime.UploadrealtimeReport", 0);
  histogram_tester_.ExpectTotalCount(
      "Enterprise.DMServerRequestQueueWatchdogEvicted.UploadrealtimeReport", 0);
}

TEST_F(DeviceManagementServiceQueueTest,
       DoesNotActivateFeatureForEmptyInitOrUnscopedJobs) {
  scoped_feature_list_.Reset();
  constexpr char kTrialName[] = "QueueContendingDMServerRequestsTrial";
  base::test::ScopedFeatureList isolated_trial_scope;
  isolated_trial_scope.Init();
  base::FieldTrial* trial =
      base::FieldTrialList::CreateFieldTrial(kTrialName, "Enabled");
  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->RegisterFieldTrialOverride(
      features::kQueueContendingDMServerRequests.name,
      base::FeatureList::OVERRIDE_ENABLE_FEATURE, trial);
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatureList(std::move(feature_list));

  // Empty initialization does not query the feature.
  ResetService(/*initialize=*/false);
  service_->ScheduleInitialization(0);
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(kTrialName));

  // Startup drain with unscoped jobs (empty `client_id`, no `profile_id`) and
  // ephemeral-ID pre-enrollment/account-check jobs (non-empty `client_id`) does
  // not query the feature.
  ResetService(/*initialize=*/false);
  auto unscoped_buffered_1 = service_->CreateJob(
      MakeConfig(DeviceManagementService::JobConfiguration::
                     TYPE_USER_MANAGEMENT_STATUS_AND_POLICIES,
                 /*client_id=*/""));
  auto unscoped_buffered_2 = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_CHECK_USER_ACCOUNT,
      "ephemeral-account-check-id"));
  auto ephemeral_android_check = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_ANDROID_MANAGEMENT_CHECK,
      "ephemeral-android-check-id"));
  auto ephemeral_psm =
      service_->CreateJob(MakeConfig(DeviceManagementService::JobConfiguration::
                                         TYPE_PSM_HAS_DEVICE_STATE_REQUEST,
                                     "ephemeral-psm-id"));
  auto ephemeral_state_retrieval = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_DEVICE_STATE_RETRIEVAL,
      "ephemeral-state-id"));
  auto ephemeral_auto_enrollment = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_AUTO_ENROLLMENT,
      "ephemeral-auto-enrollment-id"));
  auto ephemeral_initial_enrollment = service_->CreateJob(
      MakeConfig(DeviceManagementService::JobConfiguration::
                     TYPE_INITIAL_ENROLLMENT_STATE_RETRIEVAL,
                 "ephemeral-initial-enrollment-id"));
  service_->ScheduleInitialization(0);
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(kTrialName));
  ASSERT_EQ(7u, url_loader_factory_.pending_requests()->size());

  // Retrying both an unscoped job and an ephemeral-ID job does not query the
  // feature.
  DeviceManagementService::SetRetryDelayForTesting(1000);
  EXPECT_EQ(dm_protocol::kValueRequestUserManagementStatusAndPolicies,
            GetPendingRequestParam(0, dm_protocol::kParamRequest));
  CompletePendingRequest(0, net::ERR_NETWORK_CHANGED, 0);
  EXPECT_EQ(dm_protocol::kValueCheckUserAccount,
            GetPendingRequestParam(0, dm_protocol::kParamRequest));
  CompletePendingRequest(0, net::ERR_NETWORK_CHANGED, 0);
  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(kTrialName));

  // Real-time reporting jobs (no queueing info) do not query the feature.
  auto realtime_job =
      service_->CreateJob(MakeRealtimeConfig(kClientID, std::nullopt, "evt-1"));
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(kTrialName));

  // A scoped DMServer job activates the feature on query.
  auto scoped_job = service_->CreateJob(MakeConfig(
      DeviceManagementService::JobConfiguration::TYPE_POLICY_FETCH, kClientID));
  EXPECT_TRUE(base::FieldTrialList::IsTrialActive(kTrialName));
}

TEST_F(DeviceManagementServiceTestWithTimeManipulation,
       RetryableHttpStatusBackoffAndExhaustion) {
  DeviceManagementService::SetRetryDelayForTesting(10000);

  base::test::TestFuture<DMServerJobResult> result_future;
  const auto job_type =
      DeviceManagementService::JobConfiguration::TYPE_CERT_BASED_REGISTRATION;
  last_job_type_ =
      DeviceManagementService::JobConfiguration::GetJobTypeAsString(job_type);

  auto params = DMServerJobConfiguration::CreateParams::WithoutClient(
      job_type, service_.get(), kClientID, shared_url_loader_factory_);
  params.callback = result_future.GetCallback();
  params.retryable_http_status_codes = {
      DeviceManagementService::kTooManyRequests};

  auto config =
      std::make_unique<RegistrationJobConfiguration>(std::move(params));
  config->request()
      ->mutable_certificate_based_register_request()
      ->mutable_signed_request()
      ->set_data("signed-request-data");
  const std::string expected_payload = config->request()->SerializeAsString();

  std::unique_ptr<DeviceManagementService::Job> request_job =
      service_->CreateJob(std::move(config));

  // Up to kMaxRetries (3) retries with 50% downward jitter:
  // [5s, 10s), [10s, 20s), [20s, 40s).
  const std::array<std::pair<base::TimeDelta, base::TimeDelta>, 3>
      expected_delay_bounds = {
          std::make_pair(base::Seconds(5), base::Seconds(10)),
          std::make_pair(base::Seconds(10), base::Seconds(20)),
          std::make_pair(base::Seconds(20), base::Seconds(40)),
      };
  for (const auto& [min_delay, max_delay] : expected_delay_bounds) {
    const network::TestURLLoaderFactory::PendingRequest* pending_request =
        GetPendingRequest();
    ASSERT_TRUE(pending_request);
    EXPECT_EQ(network::GetUploadData(pending_request->request),
              expected_payload);

    SendResponse(net::OK, DeviceManagementService::kTooManyRequests,
                 std::string());
    EXPECT_FALSE(result_future.IsReady());
    EXPECT_FALSE(GetPendingRequest());

    task_environment_.FastForwardBy(min_delay - base::Milliseconds(1));
    EXPECT_FALSE(GetPendingRequest());

    task_environment_.FastForwardBy(max_delay - min_delay +
                                    base::Milliseconds(1));
  }

  // Final attempt after all 3 retries are exhausted.
  const network::TestURLLoaderFactory::PendingRequest* final_request =
      GetPendingRequest();
  ASSERT_TRUE(final_request);
  EXPECT_EQ(network::GetUploadData(final_request->request), expected_payload);

  SendResponse(net::OK, DeviceManagementService::kTooManyRequests,
               std::string());
  ASSERT_TRUE(result_future.IsReady());
  const DMServerJobResult result = result_future.Take();
  EXPECT_EQ(result.dm_status, DM_STATUS_SERVICE_TOO_MANY_REQUESTS);
  EXPECT_EQ(result.response_code, DeviceManagementService::kTooManyRequests);
  VerifyMetrics(result.dm_status, result.net_error);
}

TEST_F(DeviceManagementServiceTestWithTimeManipulation,
       RetryableHttpStatusRecoversOnRetry) {
  DeviceManagementService::SetRetryDelayForTesting(10000);

  base::test::TestFuture<DMServerJobResult> result_future;
  const auto job_type = DeviceManagementService::JobConfiguration::
      TYPE_TOKEN_BASED_DEVICE_REGISTRATION;
  last_job_type_ =
      DeviceManagementService::JobConfiguration::GetJobTypeAsString(job_type);

  auto params = DMServerJobConfiguration::CreateParams::WithoutClient(
      job_type, service_.get(), kClientID, shared_url_loader_factory_);
  params.auth_data = DMAuth::FromEnrollmentToken(kEnrollmentToken);
  params.callback = result_future.GetCallback();
  params.retryable_http_status_codes = {
      DeviceManagementService::kTooManyRequests};

  auto config =
      std::make_unique<RegistrationJobConfiguration>(std::move(params));
  config->request()
      ->mutable_token_based_device_register_request()
      ->mutable_device_register_request()
      ->set_reregister(false);

  std::unique_ptr<DeviceManagementService::Job> request_job =
      service_->CreateJob(std::move(config));

  // Two HTTP 429 responses followed by HTTP 200.
  ASSERT_TRUE(GetPendingRequest());
  SendResponse(net::OK, DeviceManagementService::kTooManyRequests,
               std::string());
  task_environment_.FastForwardBy(base::Seconds(10));

  ASSERT_TRUE(GetPendingRequest());
  SendResponse(net::OK, DeviceManagementService::kTooManyRequests,
               std::string());
  task_environment_.FastForwardBy(base::Seconds(20));

  const network::TestURLLoaderFactory::PendingRequest* retry_request =
      GetPendingRequest();
  ASSERT_TRUE(retry_request);
  em::DeviceManagementRequest parsed_request;
  ASSERT_TRUE(parsed_request.ParseFromString(
      network::GetUploadData(retry_request->request)));
  EXPECT_FALSE(parsed_request.has_register_request());
  EXPECT_FALSE(parsed_request.token_based_device_register_request()
                   .device_register_request()
                   .reregister());

  em::DeviceManagementResponse success_response;
  success_response.mutable_token_based_device_register_response()
      ->mutable_device_register_response()
      ->set_device_management_token(kDMToken);
  std::string serialized_response;
  ASSERT_TRUE(success_response.SerializeToString(&serialized_response));
  SendResponse(net::OK, DeviceManagementService::kSuccess, serialized_response);

  ASSERT_TRUE(result_future.IsReady());
  const DMServerJobResult result = result_future.Take();
  EXPECT_EQ(result.dm_status, DM_STATUS_SUCCESS);
  expected_retry_count_ = 2;
  VerifyMetrics(result.dm_status, result.net_error);
}

TEST_F(DeviceManagementServiceTestWithTimeManipulation,
       RetryableHttpStatusDoesNotRetryNonMatchingStatusCode) {
  DeviceManagementService::SetRetryDelayForTesting(10000);

  base::test::TestFuture<DMServerJobResult> result_future;
  const auto job_type =
      DeviceManagementService::JobConfiguration::TYPE_CERT_BASED_REGISTRATION;
  last_job_type_ =
      DeviceManagementService::JobConfiguration::GetJobTypeAsString(job_type);

  auto params = DMServerJobConfiguration::CreateParams::WithoutClient(
      job_type, service_.get(), kClientID, shared_url_loader_factory_);
  params.callback = result_future.GetCallback();
  params.retryable_http_status_codes = {
      DeviceManagementService::kTooManyRequests};

  auto config =
      std::make_unique<RegistrationJobConfiguration>(std::move(params));
  std::unique_ptr<DeviceManagementService::Job> request_job =
      service_->CreateJob(std::move(config));

  // First attempt throttled (429) -> schedules retry #1.
  ASSERT_TRUE(GetPendingRequest());
  SendResponse(net::OK, DeviceManagementService::kTooManyRequests,
               std::string());
  task_environment_.FastForwardBy(base::Seconds(10));

  // Second attempt fails with HTTP 503 (not in retryable set) -> fails
  // immediately without further retry.
  ASSERT_TRUE(GetPendingRequest());
  SendResponse(net::OK, DeviceManagementService::kServiceUnavailable,
               std::string());
  ASSERT_TRUE(result_future.IsReady());
  EXPECT_FALSE(GetPendingRequest());
  const DMServerJobResult result = result_future.Take();
  EXPECT_EQ(result.dm_status, DM_STATUS_TEMPORARY_UNAVAILABLE);
  VerifyMetrics(result.dm_status, result.net_error);
}

TEST_F(DeviceManagementServiceTestWithTimeManipulation,
       RetryableHttpStatusCancelDuringBackoff) {
  DeviceManagementService::SetRetryDelayForTesting(10000);

  base::test::TestFuture<DMServerJobResult> result_future;
  auto params = DMServerJobConfiguration::CreateParams::WithoutClient(
      DeviceManagementService::JobConfiguration::TYPE_CERT_BASED_REGISTRATION,
      service_.get(), kClientID, shared_url_loader_factory_);
  params.callback = result_future.GetCallback();
  params.retryable_http_status_codes = {
      DeviceManagementService::kTooManyRequests};

  auto config =
      std::make_unique<RegistrationJobConfiguration>(std::move(params));
  std::unique_ptr<DeviceManagementService::Job> request_job =
      service_->CreateJob(std::move(config));

  ASSERT_TRUE(GetPendingRequest());
  SendResponse(net::OK, DeviceManagementService::kTooManyRequests,
               std::string());
  EXPECT_FALSE(GetPendingRequest());

  // Cancel while retry timer is pending.
  request_job.reset();
  task_environment_.FastForwardBy(base::Seconds(60));
  EXPECT_FALSE(GetPendingRequest());
  EXPECT_FALSE(result_future.IsReady());
}

TEST_F(DeviceManagementServiceTestWithTimeManipulation,
       ConfigDrivenRetryUsesJitteredBackoffAndCapsAtMaxRetries) {
  DeviceManagementService::SetRetryDelayForTesting(10000);

  EXPECT_CALL(*this, OnShouldJobRetry(200, std::string()))
      .Times(DeviceManagementService::kMaxRetries);
  EXPECT_CALL(*this, OnJobRetry(200, std::string()))
      .Times(DeviceManagementService::kMaxRetries);
  EXPECT_CALL(*this, OnJobDone(_, DM_STATUS_SUCCESS, net::OK, std::string()))
      .Times(1);

  std::unique_ptr<DeviceManagementService::Job> request_job(
      StartRegistrationJob(std::string(),
                           DeviceManagementService::Job::RETRY_WITH_DELAY));

  const std::array<std::pair<base::TimeDelta, base::TimeDelta>, 3>
      expected_delay_bounds = {
          std::make_pair(base::Seconds(5), base::Seconds(10)),
          std::make_pair(base::Seconds(10), base::Seconds(20)),
          std::make_pair(base::Seconds(20), base::Seconds(40)),
      };
  for (const auto& [min_delay, max_delay] : expected_delay_bounds) {
    ASSERT_TRUE(GetPendingRequest());
    SendResponse(net::OK, 200, std::string());
    EXPECT_FALSE(GetPendingRequest());
    task_environment_.FastForwardBy(min_delay - base::Milliseconds(1));
    EXPECT_FALSE(GetPendingRequest());
    task_environment_.FastForwardBy(max_delay - min_delay +
                                    base::Milliseconds(1));
  }

  // Fourth response hits kMaxRetries and completes the job.
  ASSERT_TRUE(GetPendingRequest());
  expected_retry_count_ = DeviceManagementService::kMaxRetries;
  SendResponse(net::OK, 200, std::string());
  EXPECT_FALSE(GetPendingRequest());
}

TEST_F(DeviceManagementServiceTestWithTimeManipulation,
       RegistrationJobOnBeforeRetryPreservesCertRequest) {
  // Cert-based registration must not add a stray top-level register_request on
  // connection retry.
  auto params = DMServerJobConfiguration::CreateParams::WithoutClient(
      DeviceManagementService::JobConfiguration::TYPE_CERT_BASED_REGISTRATION,
      service_.get(), kClientID, shared_url_loader_factory_);
  auto config =
      std::make_unique<RegistrationJobConfiguration>(std::move(params));
  config->request()
      ->mutable_certificate_based_register_request()
      ->mutable_signed_request()
      ->set_data("signed");

  std::unique_ptr<DeviceManagementService::Job> request_job =
      service_->CreateJob(std::move(config));
  ASSERT_TRUE(GetPendingRequest());

  SendResponse(net::ERR_NETWORK_CHANGED, 0, std::string());
  const network::TestURLLoaderFactory::PendingRequest* retry_request =
      GetPendingRequest();
  ASSERT_TRUE(retry_request);

  em::DeviceManagementRequest parsed_request;
  ASSERT_TRUE(parsed_request.ParseFromString(
      network::GetUploadData(retry_request->request)));
  EXPECT_FALSE(parsed_request.has_register_request());
  EXPECT_EQ(parsed_request.certificate_based_register_request()
                .signed_request()
                .data(),
            "signed");
  request_job.reset();
}

TEST_F(DeviceManagementServiceTestWithTimeManipulation,
       RegistrationJobOnBeforeRetrySetsTokenReregister) {
  // Token-based device registration sets reregister on its inner
  // device_register_request on connection retry without adding a top-level
  // register_request.
  auto params = DMServerJobConfiguration::CreateParams::WithoutClient(
      DeviceManagementService::JobConfiguration::
          TYPE_TOKEN_BASED_DEVICE_REGISTRATION,
      service_.get(), kClientID, shared_url_loader_factory_);
  params.auth_data = DMAuth::FromEnrollmentToken(kEnrollmentToken);
  auto config =
      std::make_unique<RegistrationJobConfiguration>(std::move(params));
  config->request()
      ->mutable_token_based_device_register_request()
      ->mutable_device_register_request()
      ->set_reregister(false);

  std::unique_ptr<DeviceManagementService::Job> request_job =
      service_->CreateJob(std::move(config));
  ASSERT_TRUE(GetPendingRequest());

  SendResponse(net::ERR_NETWORK_CHANGED, 0, std::string());
  const network::TestURLLoaderFactory::PendingRequest* retry_request =
      GetPendingRequest();
  ASSERT_TRUE(retry_request);

  em::DeviceManagementRequest parsed_request;
  ASSERT_TRUE(parsed_request.ParseFromString(
      network::GetUploadData(retry_request->request)));
  EXPECT_FALSE(parsed_request.has_register_request());
  EXPECT_TRUE(parsed_request.token_based_device_register_request()
                  .device_register_request()
                  .reregister());
  request_job.reset();
}

TEST_F(DeviceManagementServiceTestWithTimeManipulation,
       RegistrationJobOnBeforeRetrySetsReregisterAfterHttp200ConnectionDrop) {
  // If HTTP 200 headers are parsed before the connection drops, the server may
  // have processed the registration and the retry must set reregister=true.
  auto params = DMServerJobConfiguration::CreateParams::WithoutClient(
      DeviceManagementService::JobConfiguration::TYPE_REGISTRATION,
      service_.get(), kClientID, shared_url_loader_factory_);
  params.oauth_token = kOAuthToken;
  auto config =
      std::make_unique<RegistrationJobConfiguration>(std::move(params));
  config->request()->mutable_register_request()->set_reregister(false);

  std::unique_ptr<DeviceManagementService::Job> request_job =
      service_->CreateJob(std::move(config));
  ASSERT_TRUE(GetPendingRequest());

  SendResponse(net::ERR_NETWORK_CHANGED, DeviceManagementService::kSuccess,
               std::string());
  const network::TestURLLoaderFactory::PendingRequest* retry_request =
      GetPendingRequest();
  ASSERT_TRUE(retry_request);

  em::DeviceManagementRequest parsed_request;
  ASSERT_TRUE(parsed_request.ParseFromString(
      network::GetUploadData(retry_request->request)));
  ASSERT_TRUE(parsed_request.has_register_request());
  EXPECT_TRUE(parsed_request.register_request().reregister());
  request_job.reset();
}

class DeviceManagementServiceConfigRetryHistogramTest
    : public DeviceManagementServiceTest {
 protected:
  static constexpr auto kJobType =
      DeviceManagementService::JobConfiguration::TYPE_CERT_BASED_REGISTRATION;
  static constexpr char kResultHistogram[] =
      "Enterprise.DMServerConfigRetryResult.CertBasedRegistration";
  static constexpr char kRetryCodeHistogram[] =
      "Enterprise.DMServerRetryResponseCode.CertBasedRegistration";

  void SetUp() override {
    DeviceManagementServiceTest::SetUp();
    last_job_type_ =
        DeviceManagementService::JobConfiguration::GetJobTypeAsString(kJobType);
    auto params = DMServerJobConfiguration::CreateParams::WithoutClient(
        kJobType, service_.get(), kClientID, shared_url_loader_factory_);
    params.callback = result_future_.GetCallback();
    params.retryable_http_status_codes = {
        DeviceManagementService::kTooManyRequests};
    job_ = service_->CreateJob(
        std::make_unique<RegistrationJobConfiguration>(std::move(params)));
  }

  void TearDown() override {
    job_.reset();
    DeviceManagementServiceTest::TearDown();
  }

  void SendHttp429(int count = 1) {
    for (int i = 0; i < count; ++i) {
      SendResponse(net::OK, DeviceManagementService::kTooManyRequests,
                   std::string());
    }
  }

  void SendNetworkChanged(int count = 1) {
    for (int i = 0; i < count; ++i) {
      SendResponse(net::ERR_NETWORK_CHANGED, 0, std::string());
    }
  }

  void SendRegisterSuccessResponse() {
    em::DeviceManagementResponse response;
    response.mutable_register_response()->set_device_management_token(kDMToken);
    std::string body;
    ASSERT_TRUE(response.SerializeToString(&body));
    SendResponse(net::OK, DeviceManagementService::kSuccess, body);
  }

  base::test::TestFuture<DMServerJobResult> result_future_;
  std::unique_ptr<DeviceManagementService::Job> job_;
};

TEST_F(DeviceManagementServiceConfigRetryHistogramTest, NetworkOnlyRetries) {
  SendNetworkChanged(2);
  SendRegisterSuccessResponse();

  ASSERT_TRUE(result_future_.IsReady());
  const DMServerJobResult result = result_future_.Take();
  EXPECT_EQ(result.dm_status, DM_STATUS_SUCCESS);
  histogram_tester_.ExpectTotalCount(kResultHistogram, 0);
  histogram_tester_.ExpectTotalCount(kRetryCodeHistogram, 0);
  expected_retry_count_ = 2;
  VerifyMetrics(result.dm_status, result.net_error);
}

TEST_F(DeviceManagementServiceConfigRetryHistogramTest, SuccessAfter1Retry) {
  SendHttp429(1);
  SendRegisterSuccessResponse();

  ASSERT_TRUE(result_future_.IsReady());
  const DMServerJobResult result = result_future_.Take();
  EXPECT_EQ(result.dm_status, DM_STATUS_SUCCESS);
  histogram_tester_.ExpectUniqueSample(
      kResultHistogram, DMServerConfigRetryResult::kSucceededAfter1Retry, 1);
  histogram_tester_.ExpectUniqueSample(
      kRetryCodeHistogram, DeviceManagementService::kTooManyRequests, 1);
  expected_retry_count_ = 1;
  VerifyMetrics(result.dm_status, result.net_error);
}

TEST_F(DeviceManagementServiceConfigRetryHistogramTest, SuccessAfter2Retries) {
  SendHttp429(2);
  SendRegisterSuccessResponse();

  ASSERT_TRUE(result_future_.IsReady());
  const DMServerJobResult result = result_future_.Take();
  EXPECT_EQ(result.dm_status, DM_STATUS_SUCCESS);
  histogram_tester_.ExpectUniqueSample(
      kResultHistogram, DMServerConfigRetryResult::kSucceededAfter2Retries, 1);
  histogram_tester_.ExpectUniqueSample(
      kRetryCodeHistogram, DeviceManagementService::kTooManyRequests, 2);
  expected_retry_count_ = 2;
  VerifyMetrics(result.dm_status, result.net_error);
}

TEST_F(DeviceManagementServiceConfigRetryHistogramTest,
       CombinedConnectionAndConfigRetries) {
  SendNetworkChanged(DeviceManagementService::kMaxRetries);
  SendHttp429(DeviceManagementService::kMaxRetries);
  SendRegisterSuccessResponse();

  ASSERT_TRUE(result_future_.IsReady());
  const DMServerJobResult result = result_future_.Take();
  EXPECT_EQ(result.dm_status, DM_STATUS_SUCCESS);
  histogram_tester_.ExpectUniqueSample(
      kResultHistogram, DMServerConfigRetryResult::kSucceededAfter3Retries, 1);
  histogram_tester_.ExpectUniqueSample(
      kRetryCodeHistogram, DeviceManagementService::kTooManyRequests,
      DeviceManagementService::kMaxRetries);
  expected_retry_count_ = 2 * DeviceManagementService::kMaxRetries;
  VerifyMetrics(result.dm_status, result.net_error);
}

TEST_F(DeviceManagementServiceConfigRetryHistogramTest, FailureOnExhaustion) {
  SendHttp429(DeviceManagementService::kMaxRetries + 1);

  ASSERT_TRUE(result_future_.IsReady());
  const DMServerJobResult result = result_future_.Take();
  EXPECT_EQ(result.dm_status, DM_STATUS_SERVICE_TOO_MANY_REQUESTS);
  histogram_tester_.ExpectUniqueSample(kResultHistogram,
                                       DMServerConfigRetryResult::kFailed, 1);
  histogram_tester_.ExpectUniqueSample(
      kRetryCodeHistogram, DeviceManagementService::kTooManyRequests,
      DeviceManagementService::kMaxRetries);
  histogram_tester_.ExpectUniqueSample(
      "Enterprise.DMServerResponseCode.CertBasedRegistration",
      DeviceManagementService::kTooManyRequests, 1);
  VerifyMetrics(result.dm_status, result.net_error);
}

TEST_F(DeviceManagementServiceConfigRetryHistogramTest,
       FailureOnSubsequentNetworkError) {
  SendHttp429(1);
  SendResponse(net::ERR_CONNECTION_REFUSED, 0, std::string());

  ASSERT_TRUE(result_future_.IsReady());
  const DMServerJobResult result = result_future_.Take();
  EXPECT_EQ(result.dm_status, DM_STATUS_REQUEST_FAILED);
  histogram_tester_.ExpectUniqueSample(kResultHistogram,
                                       DMServerConfigRetryResult::kFailed, 1);
  histogram_tester_.ExpectUniqueSample(
      kRetryCodeHistogram, DeviceManagementService::kTooManyRequests, 1);
  VerifyMetrics(result.dm_status, result.net_error);
}

}  // namespace policy
