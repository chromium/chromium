// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/metrics/net/net_metrics_log_uploader.h"

#include <memory>
#include <string_view>

#include "base/base64.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "components/encrypted_messages/encrypted_message.pb.h"
#include "net/base/net_errors.h"
#include "net/http/http_status_code.h"
#include "services/network/public/cpp/url_loader_completion_status.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "services/network/test/test_url_loader_factory.h"
#include "services/network/test/test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/metrics_proto/reporting_info.pb.h"
#include "third_party/zlib/google/compression_utils.h"
#include "url/gurl.h"

namespace metrics {
namespace {

class NetMetricsLogUploaderTest : public testing::Test {
 public:
  NetMetricsLogUploaderTest()
      : on_upload_complete_count_(0),
        test_shared_url_loader_factory_(
            base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
                &test_url_loader_factory_)) {
    test_url_loader_factory_.SetInterceptor(base::BindLambdaForTesting(
        [&](const network::ResourceRequest& request) {
          last_request_url_ = request.url;
          upload_data_ = network::GetUploadData(request);
          headers_ = request.headers;
          loop_->Quit();
        }));
  }

  NetMetricsLogUploaderTest(const NetMetricsLogUploaderTest&) = delete;
  NetMetricsLogUploaderTest& operator=(const NetMetricsLogUploaderTest&) =
      delete;

  void CreateAndOnUploadCompleteReuseUploader() {
    ReportingInfo reporting_info;
    reporting_info.set_attempt_count(10);
    uploader_ = std::make_unique<NetMetricsLogUploader>(
        test_shared_url_loader_factory_, GURL("https://dummy_server"),
        "dummy_mime", MetricsLogUploader::UMA,
        base::BindRepeating(
            &NetMetricsLogUploaderTest::OnUploadCompleteReuseUploader,
            base::Unretained(this)));
    uploader_->UploadLog("initial_dummy_data", LogMetadata(),
                         "initial_dummy_hash", "initial_dummy_signature",
                         reporting_info);
  }

  void CreateUploaderAndUploadToSecureURL(const std::string& url) {
    ReportingInfo dummy_reporting_info;
    uploader_ = std::make_unique<NetMetricsLogUploader>(
        test_shared_url_loader_factory_, GURL(url), "dummy_mime",
        MetricsLogUploader::UMA,
        base::BindRepeating(&NetMetricsLogUploaderTest::DummyOnUploadComplete,
                            base::Unretained(this)));
    uploader_->UploadLog("dummy_data", LogMetadata(), "dummy_hash",
                         "dummy_signature", dummy_reporting_info);
  }

  void CreateUploaderAndUploadToInsecureURL() {
    ReportingInfo dummy_reporting_info;
    uploader_ = std::make_unique<NetMetricsLogUploader>(
        test_shared_url_loader_factory_, GURL("http://dummy_insecure_server"),
        "dummy_mime", MetricsLogUploader::UMA,
        base::BindRepeating(&NetMetricsLogUploaderTest::DummyOnUploadComplete,
                            base::Unretained(this)));
    std::string compressed_message;
    // Compress the data since the encryption code expects a compressed log,
    // and tries to decompress it before encrypting it.
    compression::GzipCompress(base::span_from_cstring("dummy_data"),
                              &compressed_message);
    uploader_->UploadLog(compressed_message, LogMetadata(), "dummy_hash",
                         "dummy_signature", dummy_reporting_info);
  }

  void DummyOnUploadComplete(int response_code,
                             int error_code,
                             bool was_https,
                             bool force_discard,
                             std::string_view force_discard_reason) {
    last_response_code_ = response_code;
    last_error_code_ = error_code;
    last_was_https_ = was_https;
    log_was_force_discarded_ = force_discard;
  }

  void OnUploadCompleteReuseUploader(int response_code,
                                     int error_code,
                                     bool was_https,
                                     bool force_discard,
                                     std::string_view force_discard_reason) {
    ++on_upload_complete_count_;
    if (on_upload_complete_count_ == 1) {
      ReportingInfo reporting_info;
      reporting_info.set_attempt_count(20);
      uploader_->UploadLog("dummy_data", LogMetadata(), "dummy_hash",
                           "dummy_signature", reporting_info);
    }
    log_was_force_discarded_ = force_discard;
  }

  int on_upload_complete_count() const {
    return on_upload_complete_count_;
  }

  network::TestURLLoaderFactory* test_url_loader_factory() {
    return &test_url_loader_factory_;
  }

  const GURL& last_request_url() const { return last_request_url_; }

  const net::HttpRequestHeaders& last_request_headers() { return headers_; }

  const std::string& last_upload_data() { return upload_data_; }

  void WaitForRequest() {
    loop_->Run();
    loop_ = std::make_unique<base::RunLoop>();
  }

  int last_response_code() const { return last_response_code_; }
  int last_error_code() const { return last_error_code_; }
  bool last_was_https() const { return last_was_https_; }
  bool log_was_force_discarded() { return log_was_force_discarded_; }

  std::unique_ptr<NetMetricsLogUploader> CreateUploaderWithFallback(
      const GURL& server_url,
      const GURL& insecure_server_url) {
    return std::make_unique<NetMetricsLogUploader>(
        test_shared_url_loader_factory_, server_url, insecure_server_url,
        "dummy_mime", MetricsLogUploader::UMA,
        base::BindRepeating(&NetMetricsLogUploaderTest::DummyOnUploadComplete,
                            base::Unretained(this)));
  }

 private:
  std::unique_ptr<NetMetricsLogUploader> uploader_;
  int on_upload_complete_count_;

  network::TestURLLoaderFactory test_url_loader_factory_;
  scoped_refptr<network::SharedURLLoaderFactory>
      test_shared_url_loader_factory_;

  base::test::TaskEnvironment task_environment_;

  std::unique_ptr<base::RunLoop> loop_ = std::make_unique<base::RunLoop>();
  GURL last_request_url_;
  std::string upload_data_;
  net::HttpRequestHeaders headers_;
  int last_response_code_ = -1;
  int last_error_code_ = 0;
  bool last_was_https_ = false;
  bool log_was_force_discarded_ = false;
};

void CheckReportingInfoHeader(net::HttpRequestHeaders headers,
                              int expected_attempt_count) {
  std::string reporting_info_string;
  EXPECT_TRUE(base::Base64Decode(
      headers.GetHeader("X-Chrome-UMA-ReportingInfo").value(),
      &reporting_info_string));
  ReportingInfo reporting_info;
  EXPECT_TRUE(reporting_info.ParseFromString(reporting_info_string));
  EXPECT_EQ(reporting_info.attempt_count(), expected_attempt_count);
}

TEST_F(NetMetricsLogUploaderTest, OnUploadCompleteReuseUploader) {
  CreateAndOnUploadCompleteReuseUploader();
  WaitForRequest();

  // Mimic the initial fetcher callback.
  CheckReportingInfoHeader(last_request_headers(), 10);
  auto* pending_request_0 = test_url_loader_factory()->GetPendingRequest(0);
  test_url_loader_factory()->SimulateResponseWithoutRemovingFromPendingList(
      pending_request_0, "");

  // Mimic the second fetcher callback.
  CheckReportingInfoHeader(last_request_headers(), 20);
  auto* pending_request_1 = test_url_loader_factory()->GetPendingRequest(1);
  test_url_loader_factory()->SimulateResponseWithoutRemovingFromPendingList(
      pending_request_1, "");

  EXPECT_EQ(on_upload_complete_count(), 2);
  EXPECT_FALSE(log_was_force_discarded());
}

// Verifies that when no server URLs are specified, the logs are forcibly
// discarded.
TEST_F(NetMetricsLogUploaderTest, ForceDiscard) {
  CreateUploaderAndUploadToSecureURL(/*url=*/"");
  WaitForRequest();

  // Mimic the initial fetcher callback.
  auto* pending_request_0 = test_url_loader_factory()->GetPendingRequest(0);
  test_url_loader_factory()->SimulateResponseWithoutRemovingFromPendingList(
      pending_request_0, "");

  EXPECT_TRUE(log_was_force_discarded());
}

// Test that attempting to upload to an HTTP URL results in an encrypted
// message.
TEST_F(NetMetricsLogUploaderTest, MessageOverHTTPIsEncrypted) {
  CreateUploaderAndUploadToInsecureURL();
  WaitForRequest();
  encrypted_messages::EncryptedMessage message;
  EXPECT_TRUE(message.ParseFromString(last_upload_data()));
}

// Test that attempting to upload to an HTTPS URL results in an unencrypted
// message.
TEST_F(NetMetricsLogUploaderTest, MessageOverHTTPSIsNotEncrypted) {
  CreateUploaderAndUploadToSecureURL("https://dummy_secure_server");
  WaitForRequest();
  EXPECT_EQ(last_upload_data(), "dummy_data");
}

// Test that attempting to upload to localhost over http results in an
// unencrypted message.
TEST_F(NetMetricsLogUploaderTest, MessageOverHTTPLocalhostIsNotEncrypted) {
  CreateUploaderAndUploadToSecureURL("http://localhost");
  WaitForRequest();
  EXPECT_EQ(last_upload_data(), "dummy_data");
}

// Verifies that an HTTP error status (e.g., 500) over HTTPS reports net::OK
// rather than ERR_HTTP_RESPONSE_CODE_FAILURE and does not downgrade a retry to
// the insecure HTTP fallback URL.
TEST_F(NetMetricsLogUploaderTest, HttpsHttpErrorDoesNotTriggerHttpFallback) {
  const GURL kSecureUrl("https://dummy_secure_server");
  const GURL kInsecureUrl("http://dummy_insecure_server");
  auto uploader = CreateUploaderWithFallback(kSecureUrl, kInsecureUrl);

  ReportingInfo reporting_info;
  reporting_info.set_attempt_count(1);
  uploader->UploadLog("dummy_data", LogMetadata(), "dummy_hash",
                      "dummy_signature", reporting_info);
  WaitForRequest();
  EXPECT_EQ(last_request_url(), kSecureUrl);

  EXPECT_TRUE(test_url_loader_factory()->SimulateResponseForPendingRequest(
      kSecureUrl.spec(), "", net::HTTP_INTERNAL_SERVER_ERROR));
  EXPECT_EQ(last_response_code(), net::HTTP_INTERNAL_SERVER_ERROR);
  EXPECT_EQ(last_error_code(), net::OK);
  EXPECT_TRUE(last_was_https());

  // Retry with ReportingInfo populated from the failed HTTPS attempt.
  reporting_info.set_attempt_count(2);
  reporting_info.set_last_response_code(last_response_code());
  reporting_info.set_last_error_code(last_error_code());
  reporting_info.set_last_attempt_was_https(last_was_https());
  uploader->UploadLog("dummy_data", LogMetadata(), "dummy_hash",
                      "dummy_signature", reporting_info);
  WaitForRequest();
  EXPECT_EQ(last_request_url(), kSecureUrl);
}

// Verifies that a genuine network error over HTTPS still triggers encrypted
// HTTP fallback on retry.
TEST_F(NetMetricsLogUploaderTest, HttpsNetworkErrorTriggersHttpFallback) {
  const GURL kSecureUrl("https://dummy_secure_server");
  const GURL kInsecureUrl("http://dummy_insecure_server");
  auto uploader = CreateUploaderWithFallback(kSecureUrl, kInsecureUrl);

  ReportingInfo reporting_info;
  reporting_info.set_attempt_count(1);
  uploader->UploadLog("dummy_data", LogMetadata(), "dummy_hash",
                      "dummy_signature", reporting_info);
  WaitForRequest();
  EXPECT_EQ(last_request_url(), kSecureUrl);

  EXPECT_TRUE(test_url_loader_factory()->SimulateResponseForPendingRequest(
      kSecureUrl, network::URLLoaderCompletionStatus(net::ERR_CONNECTION_RESET),
      network::mojom::URLResponseHead::New(), ""));
  EXPECT_EQ(last_response_code(), -1);
  EXPECT_EQ(last_error_code(), net::ERR_CONNECTION_RESET);
  EXPECT_TRUE(last_was_https());

  // Retry should fall back to the insecure URL with an encrypted payload.
  reporting_info.set_attempt_count(2);
  reporting_info.set_last_response_code(last_response_code());
  reporting_info.set_last_error_code(last_error_code());
  reporting_info.set_last_attempt_was_https(last_was_https());
  uploader->UploadLog("dummy_data", LogMetadata(), "dummy_hash",
                      "dummy_signature", reporting_info);
  WaitForRequest();
  EXPECT_EQ(last_request_url(), kInsecureUrl);
  encrypted_messages::EncryptedMessage message;
  EXPECT_TRUE(message.ParseFromString(last_upload_data()));
}

// Verifies that ERR_HTTP_RESPONSE_CODE_FAILURE in ReportingInfo does not
// trigger HTTP fallback.
TEST_F(NetMetricsLogUploaderTest,
       ErrHttpResponseCodeFailureDoesNotTriggerHttpFallback) {
  const GURL kSecureUrl("https://dummy_secure_server");
  const GURL kInsecureUrl("http://dummy_insecure_server");
  auto uploader = CreateUploaderWithFallback(kSecureUrl, kInsecureUrl);

  ReportingInfo reporting_info;
  reporting_info.set_attempt_count(2);
  reporting_info.set_last_error_code(net::ERR_HTTP_RESPONSE_CODE_FAILURE);
  reporting_info.set_last_attempt_was_https(true);
  uploader->UploadLog("dummy_data", LogMetadata(), "dummy_hash",
                      "dummy_signature", reporting_info);
  WaitForRequest();
  EXPECT_EQ(last_request_url(), kSecureUrl);
}

}  // namespace
}  // namespace metrics
