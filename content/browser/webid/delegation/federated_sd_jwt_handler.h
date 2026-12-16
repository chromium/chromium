// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_WEBID_DELEGATION_FEDERATED_SD_JWT_HANDLER_H_
#define CONTENT_BROWSER_WEBID_DELEGATION_FEDERATED_SD_JWT_HANDLER_H_

#include <string>
#include <utility>

#include "base/functional/callback_forward.h"
#include "base/memory/weak_ptr.h"
#include "content/browser/webid/delegation/sd_jwt.h"
#include "crypto/keypair.h"
#include "third_party/blink/public/mojom/webid/federated_request.mojom-forward.h"
#include "url/gurl.h"

namespace net {
class HttpRequestHeaders;
}  // namespace net

namespace content {

class RenderFrameHost;

namespace webid {
class RequestHandler;
}

class FederatedSdJwtHandler {
 public:
  // `format` is the format of the delegated credential to request from the
  // IdP's VC issuance endpoint, e.g. "vc+sd-jwt" or "hvt+jwt".
  FederatedSdJwtHandler(
      const blink::mojom::IdentityProviderRequestOptionsPtr& provider,
      std::string format,
      RenderFrameHost& render_frame_host,
      webid::RequestHandler* request_handler);
  ~FederatedSdJwtHandler();

  // Returns the issuance request to `issuance_url` for `account_id`: its JSON
  // body, with the `format` and the `account_id`, and the headers that sign it
  // with HTTP Message Signatures, using the holder key, which they carry in
  // `Signature-Key`.
  std::pair<std::string, net::HttpRequestHeaders> CreateIssuanceRequest(
      const GURL& issuance_url,
      const std::string& account_id) const;

  void ProcessSdJwt(const std::string& token);

 private:
  void OnSdJwtParsed(const sdjwt::Jwt& jwt);

  // A list of disclosures that were parsed in the token response, when
  // the token's format is "vc+sd-jwt".
  std::vector<std::pair<std::string, sdjwt::JSONString>> disclosures_;
  // A private key that is used to bind the token when the token "format" is
  // "vc+sd-jwt".
  std::optional<crypto::keypair::PrivateKey> private_key_;

  std::optional<std::vector<std::string>> fields_;
  std::string format_;
  std::string nonce_;
  GURL config_url_;

  raw_ptr<RenderFrameHost> render_frame_host_;
  raw_ptr<webid::RequestHandler> request_handler_;

  base::WeakPtrFactory<FederatedSdJwtHandler> weak_ptr_factory_{this};
};

}  // namespace content

#endif  // CONTENT_BROWSER_WEBID_DELEGATION_FEDERATED_SD_JWT_HANDLER_H_
