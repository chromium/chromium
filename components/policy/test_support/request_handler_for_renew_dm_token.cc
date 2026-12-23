// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/policy/test_support/request_handler_for_renew_dm_token.h"

#include <memory>
#include <string>

#include "components/policy/core/common/cloud/cloud_policy_constants.h"
#include "components/policy/proto/device_management_backend.pb.h"
#include "components/policy/test_support/client_storage.h"
#include "components/policy/test_support/embedded_policy_test_server.h"
#include "components/policy/test_support/policy_storage.h"
#include "components/policy/test_support/test_server_helpers.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"

using net::test_server::HttpRequest;
using net::test_server::HttpResponse;

namespace em = enterprise_management;

namespace policy {

RequestHandlerForRenewDmToken::RequestHandlerForRenewDmToken(
    EmbeddedPolicyTestServer* parent)
    : EmbeddedPolicyTestServer::RequestHandler(parent) {}

RequestHandlerForRenewDmToken::~RequestHandlerForRenewDmToken() = default;

std::string RequestHandlerForRenewDmToken::RequestType() {
  return dm_protocol::kValueRequestRenewDmToken;
}

std::unique_ptr<HttpResponse> RequestHandlerForRenewDmToken::HandleRequest(
    const HttpRequest& request) {
  std::string request_device_token;
  if (!GetDeviceTokenFromRequest(request, &request_device_token)) {
    return CreateHttpResponse(net::HTTP_UNAUTHORIZED, "Invalid device token.");
  }

  std::string device_id =
      KeyValueFromUrl(request.GetURL(), dm_protocol::kParamDeviceID);
  const ClientStorage::ClientInfo* client_info =
      client_storage()->GetClientOrNull(device_id);
  if (!client_info || client_info->device_token != request_device_token) {
    return CreateHttpResponse(net::HTTP_UNAUTHORIZED,
                              "Client not registered or token mismatch.");
  }

  em::DeviceManagementRequest device_management_request;
  if (!device_management_request.ParseFromString(request.content) ||
      !device_management_request.has_renew_dm_token_request()) {
    return CreateHttpResponse(net::HTTP_BAD_REQUEST,
                              "Invalid request content.");
  }

  std::string new_dm_token = policy_storage()->renewed_dm_token().value_or(
      kRenewedFakeDeviceToken);
  client_storage()->UpdateClientDeviceToken(device_id, new_dm_token);
  policy_storage()->clear_client_action_required();

  em::DeviceManagementResponse device_management_response;
  device_management_response.mutable_renew_dm_token_response()
      ->set_device_management_token(new_dm_token);
  return CreateHttpResponse(net::HTTP_OK, device_management_response);
}

}  // namespace policy
