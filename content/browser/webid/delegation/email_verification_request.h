// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_WEBID_DELEGATION_EMAIL_VERIFICATION_REQUEST_H_
#define CONTENT_BROWSER_WEBID_DELEGATION_EMAIL_VERIFICATION_REQUEST_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/barrier_closure.h"
#include "base/compiler_specific.h"
#include "base/functional/callback.h"
#include "base/memory/ref_counted.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/observer_list.h"
#include "base/observer_list_types.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "content/browser/webid/delegation/dns_request.h"
#include "content/browser/webid/delegation/email_verifier_network_request_manager.h"
#include "content/browser/webid/delegation/evt_verifier.h"
#include "content/browser/webid/delegation/sd_jwt.h"
#include "content/browser/webid/idp_network_request_manager.h"
#include "content/common/content_export.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/webid/email_verifier.h"
#include "content/public/browser/webid/identity_request_account.h"
#include "crypto/keypair.h"
#include "third_party/blink/public/mojom/webid/email_verification_request.mojom-shared.h"
#include "ui/gfx/image/image.h"
#include "url/gurl.h"
#include "url/origin.h"

// This class implements the Email Verification Protocol as described here:
// https://github.com/dickhardt/email-verification-protocol

namespace content {
class RenderFrameHostImpl;
}

namespace content::webid {

// For a given email address, returns the domain in lowercase. Returns
// std::nullopt if the email is not valid.
// e.g. "test@example.com" -> "example.com"
CONTENT_EXPORT std::optional<std::string> GetDomainFromEmail(
    std::string_view email);

// Performs the email verification process, which involves making a DNS TXT
// record request to determine the issuer, and then fetching a token from the
// issuer.
// This class is associated with a valid and alive RenderFrameHost which has
// to outlive it.
class CONTENT_EXPORT EmailVerificationRequest {
 public:
  using AccountsOrError = base::RefCountedData<
      base::expected<std::vector<scoped_refptr<IdentityRequestAccount>>,
                     blink::mojom::EmailVerificationRequestResult>>;
  using JwksResultOrError = base::RefCountedData<
      base::expected<base::DictValue,
                     blink::mojom::EmailVerificationRequestResult>>;
  using TokenResultOrError = base::RefCountedData<
      base::expected<EmailVerifierNetworkRequestManager::TokenResult,
                     blink::mojom::EmailVerificationRequestResult>>;
  using WellKnownOrError = base::RefCountedData<
      base::expected<EmailVerifierNetworkRequestManager::WellKnown,
                     blink::mojom::EmailVerificationRequestResult>>;
  explicit EmailVerificationRequest(RenderFrameHostImpl& render_frame_host);
  EmailVerificationRequest(
      std::unique_ptr<EmailVerifierNetworkRequestManager> network_manager,
      std::unique_ptr<IdpNetworkRequestManager> idp_network_manager,
      std::unique_ptr<DnsRequest> dns_request,
      RenderFrameHostImpl& render_frame_host);
  virtual ~EmailVerificationRequest();

  EmailVerificationRequest(const EmailVerificationRequest&) = delete;
  EmailVerificationRequest& operator=(const EmailVerificationRequest&) = delete;

  // Checks if the given `email` is verifiable. This also checks if the user is
  // logged in to the issuer and whether the browser (built-in support), issuer
  // (via `signing_alg_values_supported`), and relying party (via
  // `relying_party_accepted_algs`, if provided) share a supported signing
  // algorithm. On success, the negotiated algorithm is stored in
  // `EmailVerifier::Result::signing_alg`.
  // `relying_party_accepted_algs` is the list of fully-specified signing
  // algorithms (RFC 9864) accepted by the relying party, or `std::nullopt` if
  // omitted (no RP-side restriction). An explicit empty list (or one with no
  // browser-supported algorithm) fails negotiation.
  // `brand_icon_size` specifies the ideal and minimum dimensions (in pixels)
  // for selecting the issuer's logo from `.well-known/web-identity`; if either
  // dimension is non-positive (including `{0, 0}`), logo selection and download
  // are skipped.
  // `on_dns_resolved_callback` is invoked immediately after DNS TXT record
  // lookup confirms the domain supports EVP, before well-known and account
  // metadata fetches begin.
  virtual void CheckIfVerifiable(
      const std::string& email,
      std::optional<std::vector<std::string>> relying_party_accepted_algs,
      const EmailVerifier::BrandIconSize& brand_icon_size,
      base::OnceClosure on_dns_resolved_callback,
      EmailVerifier::IsVerifiableCallback callback);

  // Issues the verification token using the signing algorithm negotiated in
  // `result.signing_alg`.
  virtual void Verify(const EmailVerifier::Result& result,
                      const std::string& nonce,
                      EmailVerifier::OnEmailVerifiedCallback callback);

 private:
  struct BrandIcon {
    gfx::Image image;
    GURL url;
  };

  void OnDnsRequestComplete(
      const std::string& email,
      std::optional<std::vector<std::string>> relying_party_accepted_algs,
      const EmailVerifier::BrandIconSize& brand_icon_size,
      base::OnceClosure on_dns_resolved_callback,
      EmailVerifier::IsVerifiableCallback callback,
      const std::optional<std::vector<std::string>>& text_records);

  void OnEmailVerificationWellKnownFetched(
      base::RepeatingClosure barrier,
      scoped_refptr<WellKnownOrError> well_known,
      FetchStatus status,
      EmailVerifierNetworkRequestManager::WellKnown fetched_well_known);
  void OnBrandIconFetched(
      base::RepeatingClosure barrier,
      scoped_refptr<base::RefCountedData<BrandIcon>> brand_icon,
      const GURL& brand_icon_url,
      const gfx::Image& image);
  void OnWebIdentityWellKnownFetched(
      const url::Origin& issuer,
      base::RepeatingClosure barrier,
      scoped_refptr<AccountsOrError> accounts,
      scoped_refptr<base::RefCountedData<BrandIcon>> brand_icon,
      FetchStatus status,
      const IdpNetworkRequestManager::WellKnown& well_known);
  void OnAccountsResponseReceived(
      base::RepeatingClosure barrier,
      scoped_refptr<AccountsOrError> accounts,
      FetchStatus status,
      IdpNetworkRequestManager::AccountsResponse response);
  void OnAccountStatusFetched(
      scoped_refptr<WellKnownOrError> well_known,
      scoped_refptr<AccountsOrError> accounts,
      scoped_refptr<base::RefCountedData<BrandIcon>> brand_icon,
      const url::Origin& issuer_origin,
      const std::string& email,
      std::optional<std::vector<std::string>> relying_party_accepted_algs,
      EmailVerifier::IsVerifiableCallback callback);
  void OnTokenAndKeysFetchComplete(
      scoped_refptr<TokenResultOrError> token,
      scoped_refptr<JwksResultOrError> jwks,
      const url::Origin& issuer,
      const std::string& nonce,
      crypto::keypair::PrivateKey private_key,
      const std::string& email,
      EmailVerifier::OnEmailVerifiedCallback callback);

  void CompleteIsVerifiableRequest(
      EmailVerifier::IsVerifiableCallback callback,
      std::optional<EmailVerifier::Result> response,
      blink::mojom::EmailVerificationRequestResult status);

  void CompleteVerifyRequest(
      EmailVerifier::OnEmailVerifiedCallback callback,
      std::optional<std::string> response,
      blink::mojom::EmailVerificationRequestResult status);

  void MaybeAddDevToolsIssue(
      blink::mojom::EmailVerificationRequestResult status);

  std::unique_ptr<DnsRequest> dns_request_;
  std::unique_ptr<EmailVerifierNetworkRequestManager> network_manager_;
  std::unique_ptr<IdpNetworkRequestManager> idp_network_manager_;
  base::WeakPtr<RenderFrameHostImpl> render_frame_host_;

  base::TimeTicks is_verifiable_start_time_;
  base::TimeTicks verify_start_time_;

  base::WeakPtrFactory<EmailVerificationRequest> weak_ptr_factory_{this};
};

}  // namespace content::webid

#endif  // CONTENT_BROWSER_WEBID_DELEGATION_EMAIL_VERIFICATION_REQUEST_H_
