// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/enterprise/platform_auth/extensible_enterprise_sso_ping.h"

#import <AuthenticationServices/AuthenticationServices.h>
#import <Foundation/Foundation.h>

#include <memory>
#include <optional>

#include "base/test/metrics/histogram_tester.h"
#include "base/test/test_future.h"
#include "chrome/browser/enterprise/platform_auth/extensible_enterprise_sso_metadata.h"
#include "chrome/browser/enterprise/platform_auth/extensible_enterprise_sso_provider_mac.h"
#include "net/http/http_request_headers.h"
#include "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "third_party/ocmock/OCMock/OCMock.h"

namespace {

using enterprise_auth::kPingFailureReasonHistogram;
using enterprise_auth::PingSsoFailureReason;

constexpr NSString* kAuthHeadersField = @"chrome_sso_auth_headers";
constexpr NSString* kProtocolVersionField = @"chrome_sso_protocol_ver";

constexpr NSString* kValidAuthHeaders =
    @"{\"X-Auth-Header-1\": \"auth_header_value\","
    @" \"x-client-request-id\": \"request_id_value\"}";

}  // namespace

class ExtensibleEnterpriseSSOPingTest : public testing::Test {
 protected:
  void SetUp() override {
    auth_provider_ = [ASAuthorizationSingleSignOnProvider
        authorizationProviderWithIdentityProviderURL:url_];
    ping_delegate_ = [[SSOServicePingAuthControllerDelegate alloc]
        initWithAuthorizationSingleSignOnProvider:auth_provider_];
  }

  NSHTTPURLResponse* CreateResponse(NSDictionary* header_fields) {
    return [[NSHTTPURLResponse alloc] initWithURL:url_
                                       statusCode:200
                                      HTTPVersion:@"HTTP/1.1"
                                     headerFields:header_fields];
  }

  // Returns a successful response whose auth headers are `auth_headers_json`.
  NSHTTPURLResponse* CreateResponseWithAuthHeaders(
      NSString* auth_headers_json) {
    return CreateResponse(@{
      kProtocolVersionField : @"1",
      kAuthHeadersField : auth_headers_json,
    });
  }

  SSOServicePingAuthControllerDelegate* ping_delegate() {
    return ping_delegate_;
  }
  NSURL* url() { return url_; }
  base::HistogramTester& histogram_tester() { return histogram_tester_; }

 private:
  ASAuthorizationSingleSignOnProvider* auth_provider_;
  SSOServicePingAuthControllerDelegate* ping_delegate_;
  NSURL* url_ = [[NSURL alloc] initWithString:@"https://www.example.com/"];
  base::HistogramTester histogram_tester_;
};

// Tests that the delegate reports the Ping IdP.
TEST_F(ExtensibleEnterpriseSSOPingTest, IdentityProviderName) {
  EXPECT_EQ([ping_delegate() identityProviderName],
            enterprise_auth::kPingIdentityProvider);
}

// Tests that the request has the payload defined by the protocol.
TEST_F(ExtensibleEnterpriseSSOPingTest, CreateRequest) {
  ASAuthorizationSingleSignOnRequest* request = [ping_delegate() createRequest];
  NSArray* expected_options = @[
    [NSURLQueryItem queryItemWithName:@"chrome_sso_url"
                                value:url().absoluteString],
    [NSURLQueryItem queryItemWithName:@"chrome_sso_protocol_ver" value:@"1"],
  ];

  ASSERT_TRUE(request);
  EXPECT_NSEQ(request.requestedOperation, @"chrome_sso_get_headers");
  EXPECT_NSEQ(request.authorizationOptions, expected_options);
  EXPECT_FALSE(request.userInterfaceEnabled);
}

// Tests that the headers of a well-formed response are returned.
TEST_F(ExtensibleEnterpriseSSOPingTest, GetHeadersFromHttpResponse) {
  NSHTTPURLResponse* response =
      CreateResponseWithAuthHeaders(kValidAuthHeaders);

  std::optional<net::HttpRequestHeaders> auth_headers =
      [ping_delegate() getHeadersFromHttpResponse:response];
  ASSERT_TRUE(auth_headers.has_value());
  EXPECT_EQ(auth_headers->GetHeaderVector().size(), 2u);
  EXPECT_EQ(auth_headers->GetHeader("X-Auth-Header-1"), "auth_header_value");
  EXPECT_EQ(auth_headers->GetHeader("x-client-request-id"), "request_id_value");
  histogram_tester().ExpectTotalCount(kPingFailureReasonHistogram, 0);
}

// Tests that the status code of the response is ignored.
TEST_F(ExtensibleEnterpriseSSOPingTest, StatusCodeIsIgnored) {
  NSHTTPURLResponse* response =
      [[NSHTTPURLResponse alloc] initWithURL:url()
                                  statusCode:500
                                 HTTPVersion:@"HTTP/1.1"
                                headerFields:@{
                                  kProtocolVersionField : @"1",
                                  kAuthHeadersField : kValidAuthHeaders,
                                }];

  std::optional<net::HttpRequestHeaders> auth_headers =
      [ping_delegate() getHeadersFromHttpResponse:response];
  ASSERT_TRUE(auth_headers.has_value());
  EXPECT_EQ(auth_headers->GetHeaderVector().size(), 2u);
  histogram_tester().ExpectTotalCount(kPingFailureReasonHistogram, 0);
}

// Tests that the response header fields are matched case-insensitively.
TEST_F(ExtensibleEnterpriseSSOPingTest, FieldNamesAreCaseInsensitive) {
  NSHTTPURLResponse* response = CreateResponse(@{
    @"Chrome_SSO_Protocol_Ver" : @"1",
    @"CHROME_SSO_AUTH_HEADERS" : kValidAuthHeaders,
  });

  std::optional<net::HttpRequestHeaders> auth_headers =
      [ping_delegate() getHeadersFromHttpResponse:response];
  ASSERT_TRUE(auth_headers.has_value());
  EXPECT_EQ(auth_headers->GetHeaderVector().size(), 2u);
  histogram_tester().ExpectTotalCount(kPingFailureReasonHistogram, 0);

  NSHTTPURLResponse* error_response = CreateResponse(@{
    @"Chrome_SSO_Protocol_Ver" : @"1",
    @"CHROME_SSO_AUTH_HEADERS" : kValidAuthHeaders,
    @"Chrome_Sso_Error" : @"error_message",
  });
  EXPECT_FALSE(
      [ping_delegate() getHeadersFromHttpResponse:error_response].has_value());
  histogram_tester().ExpectUniqueSample(
      kPingFailureReasonHistogram, PingSsoFailureReason::kExtensionError, 1);
}

// Tests that a nil response is a failure.
TEST_F(ExtensibleEnterpriseSSOPingTest, NilResponseFails) {
  EXPECT_FALSE([ping_delegate() getHeadersFromHttpResponse:nil].has_value());
  histogram_tester().ExpectUniqueSample(kPingFailureReasonHistogram,
                                        PingSsoFailureReason::kNoResponse, 1);
}

// Tests that a response with an error is a failure.
TEST_F(ExtensibleEnterpriseSSOPingTest, ErrorFails) {
  static constexpr NSString* kErrorField = @"chrome_sso_error";
  NSHTTPURLResponse* response = CreateResponse(@{
    kProtocolVersionField : @"1",
    kAuthHeadersField : kValidAuthHeaders,
    kErrorField : @"error_message",
  });

  EXPECT_FALSE(
      [ping_delegate() getHeadersFromHttpResponse:response].has_value());
  histogram_tester().ExpectUniqueSample(
      kPingFailureReasonHistogram, PingSsoFailureReason::kExtensionError, 1);
}

// Tests that a response which doesn't echo the protocol version is a failure.
TEST_F(ExtensibleEnterpriseSSOPingTest, MissingProtocolVersionFails) {
  NSHTTPURLResponse* response =
      CreateResponse(@{kAuthHeadersField : kValidAuthHeaders});

  EXPECT_FALSE(
      [ping_delegate() getHeadersFromHttpResponse:response].has_value());
  histogram_tester().ExpectUniqueSample(
      kPingFailureReasonHistogram,
      PingSsoFailureReason::kMissingProtocolVersion, 1);
}

// Tests that a response with another protocol version is a failure.
TEST_F(ExtensibleEnterpriseSSOPingTest, MismatchedProtocolVersionFails) {
  NSHTTPURLResponse* response = CreateResponse(@{
    kProtocolVersionField : @"2",
    kAuthHeadersField : kValidAuthHeaders,
  });

  EXPECT_FALSE(
      [ping_delegate() getHeadersFromHttpResponse:response].has_value());
  histogram_tester().ExpectUniqueSample(
      kPingFailureReasonHistogram,
      PingSsoFailureReason::kUnexpectedProtocolVersion, 1);
}

// Tests that a response without auth headers is a failure.
TEST_F(ExtensibleEnterpriseSSOPingTest, MissingAuthHeadersFails) {
  NSHTTPURLResponse* response = CreateResponse(@{kProtocolVersionField : @"1"});

  EXPECT_FALSE(
      [ping_delegate() getHeadersFromHttpResponse:response].has_value());
  histogram_tester().ExpectUniqueSample(
      kPingFailureReasonHistogram, PingSsoFailureReason::kMissingAuthHeaders,
      1);
}

// Tests that auth headers that are not a JSON object are a failure.
TEST_F(ExtensibleEnterpriseSSOPingTest, MalformedAuthHeadersFail) {
  for (NSString* auth_headers_json in
       @[ @"", @"{\"x-header: json}", @"[\"x-header\"]", @"\"x-header\"" ]) {
    SCOPED_TRACE(auth_headers_json.UTF8String);
    base::HistogramTester histogram_tester;
    NSHTTPURLResponse* response =
        CreateResponseWithAuthHeaders(auth_headers_json);

    EXPECT_FALSE(
        [ping_delegate() getHeadersFromHttpResponse:response].has_value());
    histogram_tester.ExpectUniqueSample(
        kPingFailureReasonHistogram,
        PingSsoFailureReason::kMalformedAuthHeaders, 1);
  }
}

// Tests that an empty JSON object in auth headers succeeds with no headers.
TEST_F(ExtensibleEnterpriseSSOPingTest, EmptyAuthHeaders) {
  NSHTTPURLResponse* response = CreateResponseWithAuthHeaders(@"{}");

  std::optional<net::HttpRequestHeaders> auth_headers =
      [ping_delegate() getHeadersFromHttpResponse:response];
  ASSERT_TRUE(auth_headers.has_value());
  EXPECT_TRUE(auth_headers->IsEmpty());
  histogram_tester().ExpectTotalCount(kPingFailureReasonHistogram, 0);
}

// Tests that headers that don't meet the requirements of the protocol are
// dropped, while the valid ones next to them are kept.
TEST_F(ExtensibleEnterpriseSSOPingTest, NonConformingHeadersAreDropped) {
  NSHTTPURLResponse* response = CreateResponseWithAuthHeaders(
      @"{\"x-valid-header\": \"valid_value\","
      @" \"Cookie\": \"missing_prefix_value\","
      @" \"x-invalid name\": \"invalid_name_value\","
      @" \"x-invalid-value\": \"invalid\\r\\nvalue\","
      @" \"x-http-method-override\": \"TRACE\","
      @" \"x-number-value\": 1,"
      @" \"x-null-value\": null,"
      @" \"x-object-value\": {\"x-nested\": \"nested_value\"}}");

  std::optional<net::HttpRequestHeaders> auth_headers =
      [ping_delegate() getHeadersFromHttpResponse:response];
  ASSERT_TRUE(auth_headers.has_value());
  EXPECT_EQ(auth_headers->GetHeaderVector().size(), 1u);
  EXPECT_EQ(auth_headers->GetHeader("x-valid-header"), "valid_value");
  histogram_tester().ExpectTotalCount(kPingFailureReasonHistogram, 0);
}

// Tests that a non-empty JSON object whose headers are all rejected is a
// failure.
TEST_F(ExtensibleEnterpriseSSOPingTest, AllHeadersRejectedFails) {
  NSHTTPURLResponse* response =
      CreateResponseWithAuthHeaders(@"{\"Cookie\": \"missing_prefix_value\","
                                    @" \"x-http-method-override\": \"TRACE\","
                                    @" \"x-number-value\": 1}");

  EXPECT_FALSE(
      [ping_delegate() getHeadersFromHttpResponse:response].has_value());
  histogram_tester().ExpectUniqueSample(
      kPingFailureReasonHistogram, PingSsoFailureReason::kAllHeadersRejected,
      1);
}

// Tests that an OS authorization error records the OS error failure metric.
TEST_F(ExtensibleEnterpriseSSOPingTest, OsErrorRecordsFailureMetric) {
  id mock_delegate = OCMPartialMock(ping_delegate());
  OCMStub([mock_delegate performRequest]);

  base::test::TestFuture<std::unique_ptr<
      enterprise_auth::ExtensibleEnterpriseSSOProvider::DelegateResult>>
      future;
  [ping_delegate() getAuthHeadersWithCallback:future.GetCallback()];

  NSError* error = [NSError errorWithDomain:ASAuthorizationErrorDomain
                                       code:ASAuthorizationErrorNotInteractive
                                   userInfo:nil];
  [ping_delegate()
      authorizationController:OCMClassMock([ASAuthorizationController class])
         didCompleteWithError:error];

  std::unique_ptr<
      enterprise_auth::ExtensibleEnterpriseSSOProvider::DelegateResult>
      result = future.Take();
  ASSERT_TRUE(result);
  EXPECT_FALSE(result->success);
  histogram_tester().ExpectUniqueSample(kPingFailureReasonHistogram,
                                        PingSsoFailureReason::kOsError, 1);
  [mock_delegate stopMocking];
}
