// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_POLICY_TEST_SUPPORT_REQUEST_HANDLER_FOR_RENEW_DM_TOKEN_H_
#define COMPONENTS_POLICY_TEST_SUPPORT_REQUEST_HANDLER_FOR_RENEW_DM_TOKEN_H_

#include <memory>
#include <string>

#include "components/policy/test_support/embedded_policy_test_server.h"

namespace policy {

// Handler for request type `renew_dm_token`.
class RequestHandlerForRenewDmToken
    : public EmbeddedPolicyTestServer::RequestHandler {
 public:
  explicit RequestHandlerForRenewDmToken(EmbeddedPolicyTestServer* parent);
  RequestHandlerForRenewDmToken(RequestHandlerForRenewDmToken&& handler) =
      delete;
  RequestHandlerForRenewDmToken& operator=(
      RequestHandlerForRenewDmToken&& handler) = delete;
  ~RequestHandlerForRenewDmToken() override;

  // EmbeddedPolicyTestServer::RequestHandler:
  std::string RequestType() override;
  std::unique_ptr<net::test_server::HttpResponse> HandleRequest(
      const net::test_server::HttpRequest& request) override;
};

}  // namespace policy

#endif  // COMPONENTS_POLICY_TEST_SUPPORT_REQUEST_HANDLER_FOR_RENEW_DM_TOKEN_H_
