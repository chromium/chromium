// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/policy/test_support/request_handler_for_renew_dm_token.h"

#include "components/policy/core/common/cloud/cloud_policy_constants.h"
#include "components/policy/proto/device_management_backend.pb.h"
#include "components/policy/test_support/client_storage.h"
#include "components/policy/test_support/embedded_policy_test_server.h"
#include "components/policy/test_support/embedded_policy_test_server_test_base.h"
#include "components/policy/test_support/policy_storage.h"
#include "net/http/http_status_code.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace em = enterprise_management;

namespace policy {

namespace {

constexpr char kDeviceId[] = "fake_device_id";
constexpr char kDeviceToken[] = "fake_device_token";
constexpr char kNonExistingDeviceToken[] = "non_existing_device_token";

}  // namespace

class RequestHandlerForRenewDmTokenTest
    : public EmbeddedPolicyTestServerTestBase {
 protected:
  RequestHandlerForRenewDmTokenTest() = default;
  ~RequestHandlerForRenewDmTokenTest() override = default;

  void SetUp() override {
    EmbeddedPolicyTestServerTestBase::SetUp();

    SetRequestTypeParam(dm_protocol::kValueRequestRenewDmToken);
    SetAppType(dm_protocol::kValueAppType);
    SetDeviceIdParam(kDeviceId);
    SetDeviceType(dm_protocol::kValueDeviceType);

    ClientStorage::ClientInfo client_info;
    client_info.device_id = kDeviceId;
    client_info.device_token = kDeviceToken;
    client_storage()->RegisterClient(client_info);
  }
};

TEST_F(RequestHandlerForRenewDmTokenTest, HandleRequest_NoDeviceToken) {
  StartRequestAndWait();

  EXPECT_EQ(GetResponseCode(), net::HTTP_UNAUTHORIZED);
  EXPECT_EQ(client_storage()->GetClient(kDeviceId).device_token, kDeviceToken);
}

TEST_F(RequestHandlerForRenewDmTokenTest, HandleRequest_ClientNotFound) {
  SetDeviceTokenHeader(kNonExistingDeviceToken);

  StartRequestAndWait();

  EXPECT_EQ(GetResponseCode(), net::HTTP_UNAUTHORIZED);
  EXPECT_EQ(client_storage()->GetClient(kDeviceId).device_token, kDeviceToken);
}

TEST_F(RequestHandlerForRenewDmTokenTest, HandleRequest_NoRenewRequest) {
  SetDeviceTokenHeader(kDeviceToken);
  em::DeviceManagementRequest request;
  SetPayload(request);

  StartRequestAndWait();

  EXPECT_EQ(GetResponseCode(), net::HTTP_BAD_REQUEST);
  EXPECT_EQ(client_storage()->GetClient(kDeviceId).device_token, kDeviceToken);
}

TEST_F(RequestHandlerForRenewDmTokenTest, HandleRequest_Success) {
  SetDeviceTokenHeader(kDeviceToken);
  em::DeviceManagementRequest request;
  request.mutable_renew_dm_token_request();
  SetPayload(request);

  StartRequestAndWait();

  EXPECT_EQ(GetResponseCode(), net::HTTP_OK);
  em::DeviceManagementResponse response = GetDeviceManagementResponse();
  EXPECT_TRUE(response.has_renew_dm_token_response());
  EXPECT_EQ(response.renew_dm_token_response().device_management_token(),
            kRenewedFakeDeviceToken);
  EXPECT_EQ(client_storage()->GetClient(kDeviceId).device_token,
            kRenewedFakeDeviceToken);
}

TEST_F(RequestHandlerForRenewDmTokenTest, HandleRequest_CustomRenewedToken) {
  constexpr char kCustomRenewedToken[] = "custom_renewed_token";
  policy_storage()->set_renewed_dm_token(kCustomRenewedToken);

  SetDeviceTokenHeader(kDeviceToken);
  em::DeviceManagementRequest request;
  request.mutable_renew_dm_token_request();
  SetPayload(request);

  StartRequestAndWait();

  EXPECT_EQ(GetResponseCode(), net::HTTP_OK);
  em::DeviceManagementResponse response = GetDeviceManagementResponse();
  EXPECT_TRUE(response.has_renew_dm_token_response());
  EXPECT_EQ(response.renew_dm_token_response().device_management_token(),
            kCustomRenewedToken);
  EXPECT_EQ(client_storage()->GetClient(kDeviceId).device_token,
            kCustomRenewedToken);
}

}  // namespace policy
