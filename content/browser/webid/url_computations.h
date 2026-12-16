// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_WEBID_URL_COMPUTATIONS_H_
#define CONTENT_BROWSER_WEBID_URL_COMPUTATIONS_H_

#include <optional>
#include <string>
#include <vector>

#include "content/browser/webid/delegation/sd_jwt.h"
#include "content/browser/webid/idp_network_request_manager.h"
#include "content/public/browser/render_frame_host.h"
#include "third_party/blink/public/mojom/webid/federated_request.mojom-forward.h"
#include "url/gurl.h"

namespace content {
namespace webid {

// This file contains functions that compute URLs that are used in FedCM.

// Computes the URL-encoded POST data for the token endpoint.
std::string ComputeUrlEncodedTokenPostData(
    RenderFrameHost& render_frame_host,
    const std::string& client_id,
    const std::string& nonce,
    const std::string& account_id,
    bool is_auto_reauthn,
    const blink::mojom::RpMode& rp_mode,
    const std::optional<std::vector<std::string>>& fields,
    const std::vector<std::string>& disclosure_shown_for,
    const std::string& params_json,
    const std::optional<GURL>& federation);

// Resolves an IdP-supplied error URL against `idp_url` and classifies it
// relative to `idp_url`'s origin. `url` may be null, empty, or relative.
//
// Returns an empty `GURL` when the error URL is absent, unparsable,
// non-HTTP(S), or cross-site with respect to the IdP: non-HTTP(S) and
// cross-site error URLs are deliberately dropped so that they are never
// surfaced to the relying party. The returned type is `std::nullopt` when there
// was no usable error URL to classify.
//
// This must be applied to every IdP-supplied error URL regardless of whether it
// arrived over HTTP or from a native identity provider application.
std::pair<GURL, std::optional<IdpNetworkRequestManager::FedCmErrorUrlType>>
GetErrorUrlAndType(const std::string* url, const GURL& idp_url);

struct IdentityProviderLoginUrlInfo {
  std::string login_hint;
  std::string domain_hint;
};

void MaybeAppendQueryParameters(
    const IdentityProviderLoginUrlInfo& idp_login_info,
    GURL* login_url);

}  // namespace webid
}  // namespace content

#endif  // CONTENT_BROWSER_WEBID_URL_COMPUTATIONS_H_
