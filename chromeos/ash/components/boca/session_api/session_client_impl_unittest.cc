// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromeos/ash/components/boca/session_api/session_client_impl.h"

#include <memory>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/task/bind_post_task.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "chromeos/ash/components/boca/proto/session.pb.h"
#include "chromeos/ash/components/boca/session_api/get_session_request.h"
#include "chromeos/ash/components/boca/session_api/renotify_student_request.h"
#include "chromeos/ash/components/boca/session_api/update_student_activities_request.h"
#include "google_apis/common/dummy_auth_service.h"
#include "google_apis/common/request_sender.h"
#include "google_apis/gaia/gaia_id.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "services/network/test/test_shared_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using ::net::test_server::BasicHttpResponse;
using ::net::test_server::HttpMethod;
using ::net::test_server::HttpRequest;
using ::net::test_server::HttpResponse;
using ::testing::_;
using ::testing::ByMove;
using ::testing::Field;
using ::testing::HasSubstr;
using ::testing::Return;
using ::testing::StrictMock;
using GetSessionCallback =
    base::OnceCallback<void(base::expected<std::unique_ptr<::boca::Session>,
                                           google_apis::ApiErrorCode> result)>;

namespace ash::boca {

namespace {

const char kTestUserAgent[] = "test-user-agent";

class MockRequestHandler {
 public:
  MOCK_METHOD(std::unique_ptr<HttpResponse>,
              HandleRequest,
              (const HttpRequest&));
};

// Holds an HTTP response open until the test explicitly runs the completion
// closure provided to `on_request_started`.
class PendingHttpResponse : public HttpResponse {
 public:
  explicit PendingHttpResponse(
      base::OnceCallback<void(base::OnceClosure)> on_request_started,
      std::string response_body = "{}")
      : on_request_started_(std::move(on_request_started)),
        response_body_(std::move(response_body)) {}

  void SendResponse(
      base::WeakPtr<net::test_server::HttpResponseDelegate> delegate) override {
    delegate_ = std::move(delegate);
    base::OnceClosure finish_response =
        base::BindPostTaskToCurrentDefault(base::BindOnce(
            &PendingHttpResponse::Finish, weak_ptr_factory_.GetWeakPtr()));
    std::move(on_request_started_).Run(std::move(finish_response));
  }

 private:
  void Finish() {
    if (delegate_) {
      delegate_->SendHeadersContentAndFinish(net::HTTP_OK, "OK", {},
                                             response_body_);
    }
  }

  base::OnceCallback<void(base::OnceClosure)> on_request_started_;
  std::string response_body_;
  base::WeakPtr<net::test_server::HttpResponseDelegate> delegate_;
  base::WeakPtrFactory<PendingHttpResponse> weak_ptr_factory_{this};
};

}  // namespace

class SessionClientImplTest : public testing::Test {
 protected:
  SessionClientImplTest() = default;
  void SetUp() override {
    test_shared_loader_factory_ =
        base::MakeRefCounted<network::TestSharedURLLoaderFactory>(
            /*network_service=*/nullptr,
            /*is_trusted=*/true);
    auto request_sender = std::make_unique<google_apis::RequestSender>(
        std::make_unique<google_apis::DummyAuthService>(),
        test_shared_loader_factory_,
        task_environment_.GetMainThreadTaskRunner(), kTestUserAgent,
        TRAFFIC_ANNOTATION_FOR_TESTS);
    request_sender_ = request_sender.get();
    test_server_.RegisterRequestHandler(
        base::BindRepeating(&MockRequestHandler::HandleRequest,
                            base::Unretained(&request_handler_)));

    session_client_impl_ =
        std::make_unique<SessionClientImpl>(std::move(request_sender));
    ASSERT_TRUE(test_server_.Start());
  }

  std::unique_ptr<GetSessionRequest> CreateGetSessionRequest(
      GetSessionCallback callback,
      const GaiaId& gaia_id = GaiaId("123")) {
    auto request = std::make_unique<GetSessionRequest>(
        request_sender_, "https://test",
        /*is_producer=*/true, gaia_id, std::move(callback));
    request->OverrideURLForTesting(test_server_.base_url().spec());
    return request;
  }

  std::unique_ptr<UpdateStudentActivitiesRequest> CreateInsertActivityRequest(
      SessionClientImpl::UpdateStudentActivitiesCallback callback,
      const GaiaId& gaia_id = GaiaId("2")) {
    auto request = std::make_unique<UpdateStudentActivitiesRequest>(
        request_sender_, "https://test", "1", gaia_id, "device_id",
        std::move(callback));
    request->OverrideURLForTesting(test_server_.base_url().spec());
    return request;
  }

  net::EmbeddedTestServer test_server_;
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::MainThreadType::IO};
  testing::StrictMock<MockRequestHandler> request_handler_;
  std::unique_ptr<SessionClientImpl> session_client_impl_;
  scoped_refptr<network::TestSharedURLLoaderFactory>
      test_shared_loader_factory_;
  raw_ptr<google_apis::RequestSender> request_sender_;
};

TEST_F(SessionClientImplTest, ConcurrentGetSessionAllowDedupe) {
  base::test::TestFuture<base::expected<std::unique_ptr<::boca::Session>,
                                        google_apis::ApiErrorCode>>
      future_1;
  base::test::TestFuture<base::expected<std::unique_ptr<::boca::Session>,
                                        google_apis::ApiErrorCode>>
      future_2;
  base::test::TestFuture<base::expected<std::unique_ptr<::boca::Session>,
                                        google_apis::ApiErrorCode>>
      future_3;

  EXPECT_CALL(request_handler_, HandleRequest(_)).Times(2);
  session_client_impl_->GetSession(
      CreateGetSessionRequest(future_1.GetCallback()),
      /*can_skip_duplicate_request=*/true);

  // Allow de-dup, but because there is no pending request, always enqueue.
  session_client_impl_->GetSession(
      CreateGetSessionRequest(future_2.GetCallback()),
      /*can_skip_duplicate_request=*/true);

  // Request being de-dup
  session_client_impl_->GetSession(
      CreateGetSessionRequest(future_3.GetCallback()),
      /*can_skip_duplicate_request=*/true);
  EXPECT_TRUE(future_1.Wait());
  EXPECT_TRUE(future_2.Wait());
}

TEST_F(SessionClientImplTest, ConcurrentGetSessionDisallowDedupe) {
  EXPECT_CALL(request_handler_, HandleRequest(_)).Times(3);
  base::test::TestFuture<base::expected<std::unique_ptr<::boca::Session>,
                                        google_apis::ApiErrorCode>>
      future_1;
  base::test::TestFuture<base::expected<std::unique_ptr<::boca::Session>,
                                        google_apis::ApiErrorCode>>
      future_2;
  base::test::TestFuture<base::expected<std::unique_ptr<::boca::Session>,
                                        google_apis::ApiErrorCode>>
      future_3;

  session_client_impl_->GetSession(
      CreateGetSessionRequest(future_1.GetCallback()),
      /*can_skip_duplicate_request=*/false);
  session_client_impl_->GetSession(
      CreateGetSessionRequest(future_2.GetCallback()),
      /*can_skip_duplicate_request=*/false);
  session_client_impl_->GetSession(
      CreateGetSessionRequest(future_3.GetCallback()),
      /*can_skip_duplicate_request=*/false);

  EXPECT_TRUE(future_1.Wait());
  EXPECT_TRUE(future_2.Wait());
  EXPECT_TRUE(future_3.Wait());
}

TEST_F(SessionClientImplTest, SequentialGetSessionRequestRunInOrder) {
  base::test::TestFuture<base::expected<std::unique_ptr<::boca::Session>,
                                        google_apis::ApiErrorCode>>
      future_1;
  base::test::TestFuture<base::expected<std::unique_ptr<::boca::Session>,
                                        google_apis::ApiErrorCode>>
      future_2;
  base::test::TestFuture<base::expected<std::unique_ptr<::boca::Session>,
                                        google_apis::ApiErrorCode>>
      future_3;

  EXPECT_CALL(request_handler_, HandleRequest(_)).Times(1);
  session_client_impl_->GetSession(
      CreateGetSessionRequest(future_1.GetCallback()),
      /*can_skip_duplicate_request=*/false);
  EXPECT_TRUE(future_1.Wait());
  EXPECT_CALL(request_handler_, HandleRequest(_)).Times(1);
  session_client_impl_->GetSession(
      CreateGetSessionRequest(future_2.GetCallback()),
      /*can_skip_duplicate_request=*/false);
  EXPECT_TRUE(future_2.Wait());
  EXPECT_CALL(request_handler_, HandleRequest(_)).Times(1);
  session_client_impl_->GetSession(
      CreateGetSessionRequest(future_3.GetCallback()),
      /*can_skip_duplicate_request=*/false);
  EXPECT_TRUE(future_3.Wait());
}

TEST_F(SessionClientImplTest, RenotifyStudent) {
  base::test::TestFuture<base::expected<bool, google_apis::ApiErrorCode>>
      future;

  std::unique_ptr<RenotifyStudentRequest> request =
      std::make_unique<RenotifyStudentRequest>(request_sender_, "https://test",
                                               GaiaId("gaia_id"), "session_id",
                                               future.GetCallback());

  request->OverrideURLForTesting(test_server_.base_url().spec());

  EXPECT_CALL(request_handler_, HandleRequest(_)).Times(1);
  session_client_impl_->RenotifyStudent(std::move(request));
  EXPECT_TRUE(future.Wait());
}

TEST_F(SessionClientImplTest, ConcurrentInsertActivityDisallowDedupe) {
  EXPECT_CALL(request_handler_, HandleRequest(_)).Times(2);
  base::test::TestFuture<base::expected<bool, google_apis::ApiErrorCode>>
      future_1;
  base::test::TestFuture<base::expected<bool, google_apis::ApiErrorCode>>
      future_2;

  session_client_impl_->UpdateStudentActivity(
      CreateInsertActivityRequest(future_1.GetCallback()));
  session_client_impl_->UpdateStudentActivity(
      CreateInsertActivityRequest(future_2.GetCallback()));

  EXPECT_TRUE(future_1.Wait());
  EXPECT_TRUE(future_2.Wait());
}

TEST_F(SessionClientImplTest, SequentialInsertActivityRequestRunInOrder) {
  base::test::TestFuture<base::expected<bool, google_apis::ApiErrorCode>>
      future_1;
  base::test::TestFuture<base::expected<bool, google_apis::ApiErrorCode>>
      future_2;
  EXPECT_CALL(request_handler_, HandleRequest(_)).Times(1);
  session_client_impl_->UpdateStudentActivity(
      CreateInsertActivityRequest(future_1.GetCallback()));
  EXPECT_TRUE(future_1.Wait());
  EXPECT_CALL(request_handler_, HandleRequest(_)).Times(1);
  session_client_impl_->UpdateStudentActivity(
      CreateInsertActivityRequest(future_2.GetCallback()));
  EXPECT_TRUE(future_2.Wait());
}

TEST_F(SessionClientImplTest, GetSessionAfterInsertActivityShouldBeExecuted) {
  base::test::TestFuture<base::expected<bool, google_apis::ApiErrorCode>>
      future_1;

  EXPECT_CALL(request_handler_, HandleRequest(_)).Times(2);
  session_client_impl_->UpdateStudentActivity(
      CreateInsertActivityRequest(future_1.GetCallback()));
  EXPECT_TRUE(future_1.Wait());

  base::test::TestFuture<base::expected<std::unique_ptr<::boca::Session>,
                                        google_apis::ApiErrorCode>>
      future_2;

  session_client_impl_->GetSession(
      CreateGetSessionRequest(future_2.GetCallback()),
      /*can_skip_duplicate_request=*/false);
  EXPECT_TRUE(future_2.Wait());
}

TEST_F(SessionClientImplTest, QueuedGetSessionBlocksSubsequentRequests) {
  base::test::TestFuture<base::OnceClosure> req_1_started;
  base::test::TestFuture<base::OnceClosure> req_2_started;
  base::test::TestFuture<base::OnceClosure> req_3_started;
  auto on_req_1_started =
      base::BindPostTaskToCurrentDefault(req_1_started.GetCallback());
  auto on_req_2_started =
      base::BindPostTaskToCurrentDefault(req_2_started.GetCallback());
  auto on_req_3_started =
      base::BindPostTaskToCurrentDefault(req_3_started.GetCallback());

  EXPECT_CALL(request_handler_, HandleRequest(Field(&HttpRequest::relative_url,
                                                    HasSubstr("/gaia_1/"))))
      .WillOnce([&](const HttpRequest&) {
        return std::make_unique<PendingHttpResponse>(
            std::move(on_req_1_started), R"({"sessionId": "session_1"})");
      });
  EXPECT_CALL(request_handler_, HandleRequest(Field(&HttpRequest::relative_url,
                                                    HasSubstr("/gaia_2/"))))
      .WillOnce([&](const HttpRequest&) {
        return std::make_unique<PendingHttpResponse>(
            std::move(on_req_2_started), R"({"sessionId": "session_2"})");
      });
  EXPECT_CALL(request_handler_, HandleRequest(Field(&HttpRequest::relative_url,
                                                    HasSubstr("/gaia_3/"))))
      .WillOnce([&](const HttpRequest&) {
        return std::make_unique<PendingHttpResponse>(
            std::move(on_req_3_started), R"({"sessionId": "session_3"})");
      });
  EXPECT_CALL(request_handler_, HandleRequest(Field(&HttpRequest::relative_url,
                                                    HasSubstr("/gaia_4/"))))
      .Times(0);

  base::test::TestFuture<base::expected<std::unique_ptr<::boca::Session>,
                                        google_apis::ApiErrorCode>>
      future_1;
  base::test::TestFuture<base::expected<std::unique_ptr<::boca::Session>,
                                        google_apis::ApiErrorCode>>
      future_2;
  base::test::TestFuture<base::expected<std::unique_ptr<::boca::Session>,
                                        google_apis::ApiErrorCode>>
      future_3;
  base::test::TestFuture<base::expected<std::unique_ptr<::boca::Session>,
                                        google_apis::ApiErrorCode>>
      future_4;

  session_client_impl_->GetSession(
      CreateGetSessionRequest(future_1.GetCallback(), GaiaId("gaia_1")),
      /*can_skip_duplicate_request=*/true);
  session_client_impl_->GetSession(
      CreateGetSessionRequest(future_2.GetCallback(), GaiaId("gaia_2")),
      /*can_skip_duplicate_request=*/true);

  base::OnceClosure finish_req_1 = req_1_started.Take();
  EXPECT_FALSE(req_2_started.IsReady());

  // Completing Request 1 pops and starts Request 2.
  std::move(finish_req_1).Run();
  const auto& result_1 = future_1.Get();
  ASSERT_TRUE(result_1.has_value());
  ASSERT_NE(result_1.value(), nullptr);
  EXPECT_EQ(result_1.value()->session_id(), "session_1");
  base::OnceClosure finish_req_2 = req_2_started.Take();

  // Request 3 arriving while popped Request 2 is in flight must queue rather
  // than execute concurrently, and Request 4 must deduplicate behind Request 3.
  session_client_impl_->GetSession(
      CreateGetSessionRequest(future_3.GetCallback(), GaiaId("gaia_3")),
      /*can_skip_duplicate_request=*/true);
  session_client_impl_->GetSession(
      CreateGetSessionRequest(future_4.GetCallback(), GaiaId("gaia_4")),
      /*can_skip_duplicate_request=*/true);
  EXPECT_FALSE(req_3_started.IsReady());

  std::move(finish_req_2).Run();
  const auto& result_2 = future_2.Get();
  ASSERT_TRUE(result_2.has_value());
  ASSERT_NE(result_2.value(), nullptr);
  EXPECT_EQ(result_2.value()->session_id(), "session_2");
  base::OnceClosure finish_req_3 = req_3_started.Take();

  std::move(finish_req_3).Run();
  const auto& result_3 = future_3.Get();
  ASSERT_TRUE(result_3.has_value());
  ASSERT_NE(result_3.value(), nullptr);
  EXPECT_EQ(result_3.value()->session_id(), "session_3");
  // Deduplicated requests with `can_skip_duplicate_request=true` are
  // intentionally dropped without invoking their callbacks (e.g., periodic
  // polling in BocaSessionManager). Callers that require a callback pass
  // `can_skip_duplicate_request=false`.
  EXPECT_FALSE(future_4.IsReady());
}

TEST_F(SessionClientImplTest, QueuedInsertActivityBlocksSubsequentRequests) {
  // Request 3 is replaced by Request 4 while Request 2 is in flight, so only
  // Requests 1, 2, and 4 are sent to the server.
  base::test::TestFuture<base::OnceClosure> req_1_started;
  base::test::TestFuture<base::OnceClosure> req_2_started;
  base::test::TestFuture<base::OnceClosure> req_4_started;
  auto on_req_1_started =
      base::BindPostTaskToCurrentDefault(req_1_started.GetCallback());
  auto on_req_2_started =
      base::BindPostTaskToCurrentDefault(req_2_started.GetCallback());
  auto on_req_4_started =
      base::BindPostTaskToCurrentDefault(req_4_started.GetCallback());

  EXPECT_CALL(request_handler_, HandleRequest(Field(&HttpRequest::relative_url,
                                                    HasSubstr("/gaia_1/"))))
      .WillOnce([&](const HttpRequest&) {
        return std::make_unique<PendingHttpResponse>(
            std::move(on_req_1_started));
      });
  EXPECT_CALL(request_handler_, HandleRequest(Field(&HttpRequest::relative_url,
                                                    HasSubstr("/gaia_2/"))))
      .WillOnce([&](const HttpRequest&) {
        return std::make_unique<PendingHttpResponse>(
            std::move(on_req_2_started));
      });
  EXPECT_CALL(request_handler_, HandleRequest(Field(&HttpRequest::relative_url,
                                                    HasSubstr("/gaia_3/"))))
      .Times(0);
  EXPECT_CALL(request_handler_, HandleRequest(Field(&HttpRequest::relative_url,
                                                    HasSubstr("/gaia_4/"))))
      .WillOnce([&](const HttpRequest&) {
        return std::make_unique<PendingHttpResponse>(
            std::move(on_req_4_started));
      });

  base::test::TestFuture<base::expected<bool, google_apis::ApiErrorCode>>
      future_1;
  base::test::TestFuture<base::expected<bool, google_apis::ApiErrorCode>>
      future_2;
  base::test::TestFuture<base::expected<bool, google_apis::ApiErrorCode>>
      future_3;
  base::test::TestFuture<base::expected<bool, google_apis::ApiErrorCode>>
      future_4;

  session_client_impl_->UpdateStudentActivity(
      CreateInsertActivityRequest(future_1.GetCallback(), GaiaId("gaia_1")));
  session_client_impl_->UpdateStudentActivity(
      CreateInsertActivityRequest(future_2.GetCallback(), GaiaId("gaia_2")));

  base::OnceClosure finish_req_1 = req_1_started.Take();
  EXPECT_FALSE(req_2_started.IsReady());

  // Completing Request 1 pops and starts Request 2.
  std::move(finish_req_1).Run();
  const auto& result_1 = future_1.Get();
  ASSERT_TRUE(result_1.has_value());
  EXPECT_TRUE(result_1.value());
  base::OnceClosure finish_req_2 = req_2_started.Take();

  // Requests 3 and 4 arriving while popped Request 2 is in flight must wait,
  // with latest Request 4 replacing Request 3 in the pending slot.
  session_client_impl_->UpdateStudentActivity(
      CreateInsertActivityRequest(future_3.GetCallback(), GaiaId("gaia_3")));
  session_client_impl_->UpdateStudentActivity(
      CreateInsertActivityRequest(future_4.GetCallback(), GaiaId("gaia_4")));
  EXPECT_FALSE(req_4_started.IsReady());

  std::move(finish_req_2).Run();
  const auto& result_2 = future_2.Get();
  ASSERT_TRUE(result_2.has_value());
  EXPECT_TRUE(result_2.value());
  base::OnceClosure finish_req_4 = req_4_started.Take();

  std::move(finish_req_4).Run();
  const auto& result_4 = future_4.Get();
  ASSERT_TRUE(result_4.has_value());
  EXPECT_TRUE(result_4.value());
  // Superseded activity updates are intentionally dropped without invoking
  // their callbacks because callers only care about reporting the latest state
  // and only log errors on failure.
  EXPECT_FALSE(future_3.IsReady());
}

}  // namespace ash::boca
