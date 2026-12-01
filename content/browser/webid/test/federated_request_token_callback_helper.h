// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_WEBID_TEST_FEDERATED_REQUEST_TOKEN_CALLBACK_HELPER_H_
#define CONTENT_BROWSER_WEBID_TEST_FEDERATED_REQUEST_TOKEN_CALLBACK_HELPER_H_

#include <optional>
#include <string>

#include "base/functional/bind.h"
#include "base/functional/callback_forward.h"
#include "base/run_loop.h"
#include "base/types/expected.h"
#include "content/browser/webid/request_handler.h"
#include "third_party/blink/public/mojom/webid/federated_request.mojom.h"
#include "url/gurl.h"

namespace content {

// Helper class for waiting for the StartTokenRequest mojo callback.
class FederatedRequestTokenCallbackHelper {
 public:
  FederatedRequestTokenCallbackHelper();
  ~FederatedRequestTokenCallbackHelper();

  FederatedRequestTokenCallbackHelper(
      const FederatedRequestTokenCallbackHelper&) = delete;
  FederatedRequestTokenCallbackHelper& operator=(
      const FederatedRequestTokenCallbackHelper&) = delete;

  std::optional<blink::mojom::RequestTokenStatus> status() const {
    return status_;
  }
  std::optional<GURL> selected_idp_config_url() const {
    return selected_idp_config_url_;
  }
  const std::optional<base::Value>& token() const { return token_; }
  const blink::mojom::TokenErrorPtr& error() const { return error_; }
  bool is_auto_selected() const { return is_auto_selected_; }

  // Returns base::OnceClosure which quits base::RunLoop started by
  // WaitForCallback().
  base::OnceClosure quit_closure() {
    return base::BindOnce(&FederatedRequestTokenCallbackHelper::Quit,
                          base::Unretained(this));
  }

  // This can only be called once per lifetime of this object.
  blink::mojom::FederatedRequestService::StartTokenRequestCallback callback() {
    return base::BindOnce(&FederatedRequestTokenCallbackHelper::ReceiverMethod,
                          base::Unretained(this));
  }

  bool was_callback_called() const { return was_called_; }

  // Returns when callback() is called, which can be immediately if it has
  // already been called.
  void WaitForCallback();

 private:
  void ReceiverMethod(
      base::expected<blink::mojom::TokenRequestSuccessPtr,
                     blink::mojom::TokenRequestFailurePtr> result);

  void Quit();

  bool was_called_ = false;
  base::RunLoop wait_for_callback_loop_;
  std::optional<blink::mojom::RequestTokenStatus> status_;
  std::optional<GURL> selected_idp_config_url_;
  std::optional<base::Value> token_;
  blink::mojom::TokenErrorPtr error_;
  bool is_auto_selected_{false};
};

}  // namespace content

#endif  // CONTENT_BROWSER_WEBID_TEST_FEDERATED_REQUEST_TOKEN_CALLBACK_HELPER_H_
