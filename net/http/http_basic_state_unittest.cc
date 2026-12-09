// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/http/http_basic_state.h"

#include <memory>
#include <string_view>
#include <utility>

#include "base/containers/span.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/test/task_environment.h"
#include "net/base/address_list.h"
#include "net/base/chunked_upload_data_stream.h"
#include "net/base/net_errors.h"
#include "net/base/request_priority.h"
#include "net/base/test_completion_callback.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_request_info.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_response_info.h"
#include "net/http/http_stream_parser.h"
#include "net/log/net_log_with_source.h"
#include "net/socket/client_socket_handle.h"
#include "net/socket/socket_test_util.h"
#include "net/socket/stream_socket.h"
#include "net/socket/stream_socket_handle.h"
#include "net/test/gtest_util.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace net {
namespace {

using test::IsError;
using test::IsOk;

// StreamSocketHandle that, when reset, hands its socket to the test instead of
// returning it to a pool, so the test can check if it was disconnected.
class TestStreamSocketHandle : public StreamSocketHandle {
 public:
  TestStreamSocketHandle(std::unique_ptr<StreamSocket> socket,
                         std::unique_ptr<StreamSocket>* released_socket)
      : released_socket_(released_socket) {
    SetSocket(std::move(socket));
    set_is_initialized(true);
  }

  ~TestStreamSocketHandle() override { Reset(); }

  // StreamSocketHandle implementation:
  void Reset() override {
    if (socket()) {
      *released_socket_ = PassSocket();
    }
    set_is_initialized(false);
  }
  bool IsPoolStalled() const override { return false; }

 private:
  const raw_ptr<std::unique_ptr<StreamSocket>> released_socket_;
};

std::unique_ptr<StreamSocket> CreateConnectedSocket(SequencedSocketData* data) {
  data->set_connect_data(MockConnect(SYNCHRONOUS, OK));
  auto socket =
      std::make_unique<MockTCPClientSocket>(AddressList(), nullptr, data);
  TestCompletionCallback callback;
  EXPECT_THAT(socket->Connect(callback.callback()), IsOk());
  return socket;
}

HttpRequestInfo CreateRequestInfo(std::string_view method) {
  HttpRequestInfo request_info;
  request_info.url = GURL("http://www.example.com/");
  request_info.method = method;
  request_info.traffic_annotation =
      MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS);
  return request_info;
}

TEST(HttpBasicStateTest, ConstructsProperly) {
  auto handle = std::make_unique<ClientSocketHandle>();
  ClientSocketHandle* const handle_ptr = handle.get();
  // Ownership of |handle| is passed to |state|.
  const HttpBasicState state(std::move(handle),
                             true /* is_for_get_to_http_proxy */);
  EXPECT_EQ(handle_ptr, state.connection());
  EXPECT_TRUE(state.is_for_get_to_http_proxy());
}

TEST(HttpBasicStateTest, ConstructsProperlyWithDifferentOptions) {
  const HttpBasicState state(std::make_unique<ClientSocketHandle>(),
                             false /* is_for_get_to_http_proxy */);
  EXPECT_FALSE(state.is_for_get_to_http_proxy());
}

TEST(HttpBasicStateTest, ReleaseConnectionWorks) {
  auto handle = std::make_unique<ClientSocketHandle>();
  ClientSocketHandle* const handle_ptr = handle.get();
  // Ownership of |handle| is passed to |state|.
  HttpBasicState state(std::move(handle), false);
  const std::unique_ptr<StreamSocketHandle> released_connection(
      state.ReleaseConnection());
  EXPECT_EQ(nullptr, state.parser());
  EXPECT_EQ(nullptr, state.connection());
  EXPECT_EQ(handle_ptr, released_connection.get());
}

TEST(HttpBasicStateTest, InitializeWorks) {
  HttpBasicState state(std::make_unique<ClientSocketHandle>(), false);
  const HttpRequestInfo request_info;
  state.Initialize(&request_info, LOW, NetLogWithSource());
  EXPECT_TRUE(state.parser());
}

TEST(HttpBasicStateTest, TrafficAnnotationStored) {
  HttpBasicState state(std::make_unique<ClientSocketHandle>(), false);
  HttpRequestInfo request_info;
  request_info.traffic_annotation =
      MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS);
  state.Initialize(&request_info, LOW, NetLogWithSource());
  EXPECT_EQ(TRAFFIC_ANNOTATION_FOR_TESTS,
            NetworkTrafficAnnotationTag(state.traffic_annotation()));
}

TEST(HttpBasicStateTest, GenerateRequestLineNoProxy) {
  const bool use_proxy = false;
  HttpBasicState state(std::make_unique<ClientSocketHandle>(), use_proxy);
  HttpRequestInfo request_info;
  request_info.url = GURL("http://www.example.com/path?foo=bar#hoge");
  request_info.method = "PUT";
  state.Initialize(&request_info, LOW, NetLogWithSource());
  EXPECT_EQ("PUT /path?foo=bar HTTP/1.1\r\n", state.GenerateRequestLine());
}

TEST(HttpBasicStateTest, GenerateRequestLineWithProxy) {
  const bool use_proxy = true;
  HttpBasicState state(std::make_unique<ClientSocketHandle>(), use_proxy);
  HttpRequestInfo request_info;
  request_info.url = GURL("http://www.example.com/path?foo=bar#hoge");
  request_info.method = "PUT";
  state.Initialize(&request_info, LOW, NetLogWithSource());
  EXPECT_EQ("PUT http://www.example.com/path?foo=bar HTTP/1.1\r\n",
            state.GenerateRequestLine());
}

// If Initialize() was never called, nothing was sent over the socket, so
// destroying the HttpBasicState should not close it.
TEST(HttpBasicStateTest, DestroyUninitializedDoesNotCloseSocket) {
  base::test::TaskEnvironment task_environment;
  SequencedSocketData data;
  std::unique_ptr<StreamSocket> released_socket;
  {
    HttpBasicState state(std::make_unique<TestStreamSocketHandle>(
                             CreateConnectedSocket(&data), &released_socket),
                         /*is_for_get_to_http_proxy=*/false);
  }
  ASSERT_TRUE(released_socket);
  EXPECT_TRUE(released_socket->IsConnected());
}

// Destroying the HttpBasicState while the request headers are still being
// written should close the socket.
TEST(HttpBasicStateTest, DestroyDuringHeadersWriteClosesSocket) {
  base::test::TaskEnvironment task_environment;
  MockWrite writes[] = {
      MockWrite(SYNCHRONOUS, ERR_IO_PENDING, 0),
  };
  SequencedSocketData data(base::span<MockRead>(), writes);
  HttpRequestInfo request_info = CreateRequestInfo("GET");
  HttpResponseInfo response;
  TestCompletionCallback callback;

  std::unique_ptr<StreamSocket> released_socket;
  {
    HttpBasicState state(std::make_unique<TestStreamSocketHandle>(
                             CreateConnectedSocket(&data), &released_socket),
                         /*is_for_get_to_http_proxy=*/false);
    state.Initialize(&request_info, LOW, NetLogWithSource());
    EXPECT_THAT(state.parser()->SendRequest(state.GenerateRequestLine(),
                                            HttpRequestHeaders(),
                                            TRAFFIC_ANNOTATION_FOR_TESTS,
                                            &response, callback.callback()),
                IsError(ERR_IO_PENDING));
  }
  ASSERT_TRUE(released_socket);
  EXPECT_FALSE(released_socket->IsConnected());
}

// Destroying the HttpBasicState in the middle of uploading a request body
// should close the socket, so it can't be reused with a partial request
// written to it.
TEST(HttpBasicStateTest, DestroyDuringUploadClosesSocket) {
  base::test::TaskEnvironment task_environment;
  MockWrite writes[] = {
      MockWrite(SYNCHRONOUS, 0,
                "POST / HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n"),
      MockWrite(SYNCHRONOUS, 1, "5\r\nhello\r\n"),
  };
  SequencedSocketData data(base::span<MockRead>(), writes);

  ChunkedUploadDataStream upload_data_stream(0);
  upload_data_stream.AppendData(base::as_byte_span(std::string_view("hello")),
                                /*is_done=*/false);
  TestCompletionCallback init_callback;
  ASSERT_THAT(
      upload_data_stream.Init(init_callback.callback(), NetLogWithSource()),
      IsOk());
  HttpRequestInfo request_info = CreateRequestInfo("POST");
  request_info.upload_data_stream = &upload_data_stream;
  HttpRequestHeaders headers;
  headers.SetHeader("Transfer-Encoding", "chunked");
  HttpResponseInfo response;
  TestCompletionCallback callback;

  std::unique_ptr<StreamSocket> released_socket;
  {
    HttpBasicState state(std::make_unique<TestStreamSocketHandle>(
                             CreateConnectedSocket(&data), &released_socket),
                         /*is_for_get_to_http_proxy=*/false);
    state.Initialize(&request_info, LOW, NetLogWithSource());
    // The headers and the first chunk are sent, and then the parser waits for
    // more upload data.
    EXPECT_THAT(
        state.parser()->SendRequest(state.GenerateRequestLine(), headers,
                                    TRAFFIC_ANNOTATION_FOR_TESTS, &response,
                                    callback.callback()),
        IsError(ERR_IO_PENDING));
    EXPECT_TRUE(data.AllWriteDataConsumed());
  }
  ASSERT_TRUE(released_socket);
  EXPECT_FALSE(released_socket->IsConnected());
  EXPECT_FALSE(callback.have_result());
}

// Destroying the HttpBasicState after the response headers were received, but
// before the body was fully read, should close the socket, even if the
// connection could otherwise be reused.
TEST(HttpBasicStateTest, DestroyBeforeBodyCompleteClosesSocket) {
  base::test::TaskEnvironment task_environment;
  MockWrite writes[] = {
      MockWrite(SYNCHRONOUS, 0, "GET / HTTP/1.1\r\n\r\n"),
  };
  MockRead reads[] = {
      MockRead(SYNCHRONOUS, 1, "HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\n"),
      MockRead(SYNCHRONOUS, ERR_IO_PENDING, 2),
  };
  SequencedSocketData data(reads, writes);
  HttpRequestInfo request_info = CreateRequestInfo("GET");
  HttpResponseInfo response;

  std::unique_ptr<StreamSocket> released_socket;
  {
    HttpBasicState state(std::make_unique<TestStreamSocketHandle>(
                             CreateConnectedSocket(&data), &released_socket),
                         /*is_for_get_to_http_proxy=*/false);
    state.Initialize(&request_info, LOW, NetLogWithSource());
    TestCompletionCallback callback;
    ASSERT_THAT(state.parser()->SendRequest(state.GenerateRequestLine(),
                                            HttpRequestHeaders(),
                                            TRAFFIC_ANNOTATION_FOR_TESTS,
                                            &response, callback.callback()),
                IsOk());
    ASSERT_THAT(state.parser()->ReadResponseHeaders(callback.callback()),
                IsOk());
    EXPECT_TRUE(state.parser()->CanReuseConnection());
    EXPECT_FALSE(state.parser()->IsResponseBodyComplete());
  }
  ASSERT_TRUE(released_socket);
  EXPECT_FALSE(released_socket->IsConnected());
}

// Destroying the HttpBasicState after a complete response was received on a
// reusable connection should not close the socket.
TEST(HttpBasicStateTest, DestroyAfterResponseCompleteDoesNotCloseSocket) {
  base::test::TaskEnvironment task_environment;
  MockWrite writes[] = {
      MockWrite(SYNCHRONOUS, 0, "GET / HTTP/1.1\r\n\r\n"),
  };
  MockRead reads[] = {
      MockRead(SYNCHRONOUS, 1, "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n"),
      MockRead(SYNCHRONOUS, ERR_IO_PENDING, 2),
  };
  SequencedSocketData data(reads, writes);
  HttpRequestInfo request_info = CreateRequestInfo("GET");
  HttpResponseInfo response;

  std::unique_ptr<StreamSocket> released_socket;
  {
    HttpBasicState state(std::make_unique<TestStreamSocketHandle>(
                             CreateConnectedSocket(&data), &released_socket),
                         /*is_for_get_to_http_proxy=*/false);
    state.Initialize(&request_info, LOW, NetLogWithSource());
    TestCompletionCallback callback;
    ASSERT_THAT(state.parser()->SendRequest(state.GenerateRequestLine(),
                                            HttpRequestHeaders(),
                                            TRAFFIC_ANNOTATION_FOR_TESTS,
                                            &response, callback.callback()),
                IsOk());
    ASSERT_THAT(state.parser()->ReadResponseHeaders(callback.callback()),
                IsOk());
    EXPECT_TRUE(state.parser()->IsResponseBodyComplete());
  }
  ASSERT_TRUE(released_socket);
  EXPECT_TRUE(released_socket->IsConnected());
}

// Destroying the HttpBasicState after a complete response was received on a
// connection that can't be reused should close the socket.
TEST(HttpBasicStateTest,
     DestroyAfterResponseCompleteConnectionCloseClosesSocket) {
  base::test::TaskEnvironment task_environment;
  MockWrite writes[] = {
      MockWrite(SYNCHRONOUS, 0, "GET / HTTP/1.1\r\n\r\n"),
  };
  MockRead reads[] = {
      MockRead(SYNCHRONOUS, 1,
               "HTTP/1.1 200 OK\r\nConnection: close\r\n"
               "Content-Length: 0\r\n\r\n"),
      MockRead(SYNCHRONOUS, ERR_IO_PENDING, 2),
  };
  SequencedSocketData data(reads, writes);
  HttpRequestInfo request_info = CreateRequestInfo("GET");
  HttpResponseInfo response;

  std::unique_ptr<StreamSocket> released_socket;
  {
    HttpBasicState state(std::make_unique<TestStreamSocketHandle>(
                             CreateConnectedSocket(&data), &released_socket),
                         /*is_for_get_to_http_proxy=*/false);
    state.Initialize(&request_info, LOW, NetLogWithSource());
    TestCompletionCallback callback;
    ASSERT_THAT(state.parser()->SendRequest(state.GenerateRequestLine(),
                                            HttpRequestHeaders(),
                                            TRAFFIC_ANNOTATION_FOR_TESTS,
                                            &response, callback.callback()),
                IsOk());
    ASSERT_THAT(state.parser()->ReadResponseHeaders(callback.callback()),
                IsOk());
    EXPECT_TRUE(state.parser()->IsResponseBodyComplete());
    EXPECT_FALSE(state.parser()->CanReuseConnection());
  }
  ASSERT_TRUE(released_socket);
  EXPECT_FALSE(released_socket->IsConnected());
}

// Destroying the HttpBasicState after receiving the headers of a response
// whose body is terminated by closing the connection should close the socket,
// since the end of the body can't be found.
TEST(HttpBasicStateTest, DestroyAfterHeadersWithNoBodyLengthClosesSocket) {
  base::test::TaskEnvironment task_environment;
  MockWrite writes[] = {
      MockWrite(SYNCHRONOUS, 0, "GET / HTTP/1.1\r\n\r\n"),
  };
  MockRead reads[] = {
      MockRead(SYNCHRONOUS, 1, "HTTP/1.1 200 OK\r\n\r\n"),
      MockRead(SYNCHRONOUS, ERR_IO_PENDING, 2),
  };
  SequencedSocketData data(reads, writes);
  HttpRequestInfo request_info = CreateRequestInfo("GET");
  HttpResponseInfo response;

  std::unique_ptr<StreamSocket> released_socket;
  {
    HttpBasicState state(std::make_unique<TestStreamSocketHandle>(
                             CreateConnectedSocket(&data), &released_socket),
                         /*is_for_get_to_http_proxy=*/false);
    state.Initialize(&request_info, LOW, NetLogWithSource());
    TestCompletionCallback callback;
    ASSERT_THAT(state.parser()->SendRequest(state.GenerateRequestLine(),
                                            HttpRequestHeaders(),
                                            TRAFFIC_ANNOTATION_FOR_TESTS,
                                            &response, callback.callback()),
                IsOk());
    ASSERT_THAT(state.parser()->ReadResponseHeaders(callback.callback()),
                IsOk());
    EXPECT_FALSE(state.parser()->IsResponseBodyComplete());
    EXPECT_FALSE(state.parser()->CanReuseConnection());
  }
  ASSERT_TRUE(released_socket);
  EXPECT_FALSE(released_socket->IsConnected());
}

// Destroying the HttpBasicState after receiving a 1xx response, but before the
// final response, should close the socket.
TEST(HttpBasicStateTest, DestroyAfterInformationalResponseClosesSocket) {
  base::test::TaskEnvironment task_environment;
  MockWrite writes[] = {
      MockWrite(SYNCHRONOUS, 0, "GET / HTTP/1.1\r\n\r\n"),
  };
  MockRead reads[] = {
      MockRead(SYNCHRONOUS, 1,
               "HTTP/1.1 103 Early Hints\r\n"
               "Link: </style.css>; rel=preload\r\n\r\n"),
      MockRead(SYNCHRONOUS, ERR_IO_PENDING, 2),
  };
  SequencedSocketData data(reads, writes);
  HttpRequestInfo request_info = CreateRequestInfo("GET");
  HttpResponseInfo response;

  std::unique_ptr<StreamSocket> released_socket;
  {
    HttpBasicState state(std::make_unique<TestStreamSocketHandle>(
                             CreateConnectedSocket(&data), &released_socket),
                         /*is_for_get_to_http_proxy=*/false);
    state.Initialize(&request_info, LOW, NetLogWithSource());
    TestCompletionCallback callback;
    ASSERT_THAT(state.parser()->SendRequest(state.GenerateRequestLine(),
                                            HttpRequestHeaders(),
                                            TRAFFIC_ANNOTATION_FOR_TESTS,
                                            &response, callback.callback()),
                IsOk());
    ASSERT_THAT(state.parser()->ReadResponseHeaders(callback.callback()),
                IsOk());
    ASSERT_TRUE(response.headers);
    EXPECT_EQ(103, response.headers->response_code());
    EXPECT_FALSE(state.parser()->IsResponseBodyComplete());
    EXPECT_FALSE(state.parser()->CanReuseConnection());
  }
  ASSERT_TRUE(released_socket);
  EXPECT_FALSE(released_socket->IsConnected());
}

// Destroying the HttpBasicState after Close(false) should not affect the
// already-released socket.
TEST(HttpBasicStateTest, DestroyAfterCloseDoesNotCloseSocket) {
  base::test::TaskEnvironment task_environment;
  MockWrite writes[] = {
      MockWrite(SYNCHRONOUS, 0, "GET / HTTP/1.1\r\n\r\n"),
  };
  SequencedSocketData data(base::span<MockRead>(), writes);
  HttpRequestInfo request_info = CreateRequestInfo("GET");
  HttpResponseInfo response;

  std::unique_ptr<StreamSocket> released_socket;
  {
    HttpBasicState state(std::make_unique<TestStreamSocketHandle>(
                             CreateConnectedSocket(&data), &released_socket),
                         /*is_for_get_to_http_proxy=*/false);
    state.Initialize(&request_info, LOW, NetLogWithSource());
    TestCompletionCallback callback;
    ASSERT_THAT(state.parser()->SendRequest(state.GenerateRequestLine(),
                                            HttpRequestHeaders(),
                                            TRAFFIC_ANNOTATION_FOR_TESTS,
                                            &response, callback.callback()),
                IsOk());
    // Normally, the caller should only use Close(false) if the connection is
    // reusable. This test does it in the middle of a request, to make sure the
    // destructor doesn't touch the already-released socket.
    state.Close(/*not_reusable=*/false);
    ASSERT_TRUE(released_socket);
  }
  ASSERT_TRUE(released_socket);
  EXPECT_TRUE(released_socket->IsConnected());
}

// Destroying the HttpBasicState after ReleaseConnection() should not affect
// the released connection.
TEST(HttpBasicStateTest, DestroyAfterReleaseConnectionDoesNotCloseSocket) {
  base::test::TaskEnvironment task_environment;
  SequencedSocketData data;
  HttpRequestInfo request_info = CreateRequestInfo("GET");
  std::unique_ptr<StreamSocket> released_socket;
  std::unique_ptr<StreamSocketHandle> released_connection;
  {
    HttpBasicState state(std::make_unique<TestStreamSocketHandle>(
                             CreateConnectedSocket(&data), &released_socket),
                         /*is_for_get_to_http_proxy=*/false);
    state.Initialize(&request_info, LOW, NetLogWithSource());
    released_connection = state.ReleaseConnection();
  }
  EXPECT_FALSE(released_socket);
  ASSERT_TRUE(released_connection->socket());
  EXPECT_TRUE(released_connection->socket()->IsConnected());
}

}  // namespace
}  // namespace net
