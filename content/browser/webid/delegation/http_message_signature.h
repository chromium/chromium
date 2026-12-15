// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_WEBID_DELEGATION_HTTP_MESSAGE_SIGNATURE_H_
#define CONTENT_BROWSER_WEBID_DELEGATION_HTTP_MESSAGE_SIGNATURE_H_

#include <string_view>

#include "content/common/content_export.h"
#include "net/http/http_request_headers.h"

class GURL;

namespace crypto::keypair {
class PrivateKey;
}  // namespace crypto::keypair

namespace content::webid {

// Returns the headers that sign a POST request to `url` with the
// body `post_data` using HTTP Message Signatures (RFC 9421), as the Email
// Verification Protocol's token request does: `Content-Digest`,
// `Signature-Key` (with the `hwk` scheme, carrying the public key of
// `private_key`), `Signature-Input`, and `Signature`, which covers `@method`,
// `@authority`, `@path`, `content-digest`, and `signature-key`.
CONTENT_EXPORT net::HttpRequestHeaders CreateMessageSignatureHeaders(
    const GURL& url,
    std::string_view post_data,
    const crypto::keypair::PrivateKey& private_key);

}  // namespace content::webid

#endif  // CONTENT_BROWSER_WEBID_DELEGATION_HTTP_MESSAGE_SIGNATURE_H_
