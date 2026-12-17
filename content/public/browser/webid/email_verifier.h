// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_PUBLIC_BROWSER_WEBID_EMAIL_VERIFIER_H_
#define CONTENT_PUBLIC_BROWSER_WEBID_EMAIL_VERIFIER_H_

#include <optional>
#include <string>
#include <vector>

#include "base/functional/callback.h"
#include "base/supports_user_data.h"
#include "base/time/time.h"
#include "content/public/browser/render_frame_host.h"
#include "third_party/blink/public/mojom/webid/email_verification_request.mojom-shared.h"
#include "ui/gfx/image/image.h"
#include "url/origin.h"

namespace content::webid {

// An implementation of an email verifier that follows the
// Email Verification Protocol (EVP for short) as described here:
// https://github.com/dickhardt/email-verification-protocol
//
// EmailVerifier is associated with a valid and alive
// RenderFrameHost which has to outlive it.
class EmailVerifier : public base::SupportsUserData::Data {
 public:
  // The result of checking for EVP support on the issuer
  // for a specific email address.
  struct Result {
    // The email address that is being verified.
    std::string email;

    // The origin of the issuer that verified the email.
    url::Origin issuer_origin;

    // The endpoint to request tokens from.
    GURL issuance_endpoint;

    // The JWKS URI to fetch public keys.
    GURL jwks_uri;

    // The fully-specified signing algorithm (RFC 9864, e.g. "ML-DSA-44",
    // "RS256", "ES256", "Ed25519") negotiated by `CheckIfVerifiable()` from
    // the intersection of browser, issuer, and relying party support.
    std::string signing_alg;

    // The issuer's logo, if any.
    gfx::Image brand_icon;

    // The URL of `brand_icon`. Empty if `brand_icon` is empty.
    GURL brand_icon_url;

    bool operator==(const Result& other) const = default;
  };

  // Callback invoked upon completion of `Verify()`.
  // `verify_duration` measures the elapsed time from when `Verify()` was
  // initiated until token generation and verification completed or failed.
  using OnEmailVerifiedCallback = base::OnceCallback<void(
      std::optional<std::string> token,
      blink::mojom::EmailVerificationRequestResult status,
      base::TimeDelta verify_duration)>;

  // Destroying `this` cancels any in-flight `CheckIfVerifiable()` and
  // `Verify()` requests; their callbacks are not invoked after `this` is
  // destroyed.
  ~EmailVerifier() override = default;

  // Desired dimensions (in pixels) for the issuer brand icon selected from
  // `.well-known/web-identity`'s `branding.icons`. If either dimension is
  // non-positive (including the default `{0, 0}`), selecting and downloading
  // an issuer logo is skipped.
  struct BrandIconSize {
    int ideal_size = 0;
    int minimum_size = 0;

    bool operator==(const BrandIconSize& other) const = default;
  };

  // Phase 1: Pre-Prompt Validation
  // Performs a silent background check to determine if an email address can be
  // verified automatically. This triggers network discovery (DNS lookups and
  // .well-known fetches and the accounts list fetch) to confirm that:
  //   1) The email domain supports EVP.
  //   2) The user is actively logged into that issuer.
  //   3) The browser, the issuer, and (if provided) the relying party share a
  //      signing algorithm, which is returned in `Result::signing_alg`.
  //
  // Embedders MUST call this before showing a permission prompt to ensure
  // the browser only requests permission for flows it is confident it can
  // fulfill.
  // `brand_icon_size` specifies the ideal and minimum dimensions (in pixels)
  // for selecting the issuer's logo from `.well-known/web-identity`; if either
  // dimension is non-positive (including the default `{0, 0}`), logo selection
  // and download are skipped.
  // `on_dns_resolved_callback` may be null; if non-null, it is invoked
  // immediately after DNS TXT record lookup confirms the domain supports EVP,
  // before well-known and account metadata fetches begin.
  // `is_verifiable_duration` measures the elapsed time from when
  // `CheckIfVerifiable()` was initiated until discovery completed or failed.
  // `relying_party_accepted_algs` is the list of fully-specified signing
  // algorithms (RFC 9864) accepted by the relying party, or `std::nullopt` if
  // omitted (no RP-side algorithm restriction). Entries not supported by the
  // browser are ignored, so an explicit empty list or a list containing only
  // unsupported entries fails algorithm negotiation.
  using IsVerifiableCallback = base::OnceCallback<void(
      std::optional<Result> result,
      blink::mojom::EmailVerificationRequestResult status,
      base::TimeDelta is_verifiable_duration)>;
  virtual void CheckIfVerifiable(
      const std::string& email,
      std::optional<std::vector<std::string>> relying_party_accepted_algs,
      const BrandIconSize& brand_icon_size,
      base::OnceClosure on_dns_resolved_callback,
      IsVerifiableCallback callback) = 0;

  // Phase 2: Post-Prompt Execution
  // Generates and fetches the signed cryptographic verification token.
  // This MUST only be called after the user has explicitly confirmed the
  // permission prompt.
  //
  // To avoid duplicate network latency, this requires the `Result` object
  // returned by `CheckIfVerifiable()`, allowing this step to reuse the
  // discovered metadata endpoints instead of re-fetching them.
  virtual void Verify(const Result& result,
                      const std::string& nonce,
                      OnEmailVerifiedCallback callback) = 0;

  // Returns the EmailVerifier associated with the given RenderFrameHost, or
  // creates one if none exists yet. Returns nullptr in Off-The-Record contexts.
  // The RenderFrameHost must outlive it.
  CONTENT_EXPORT static EmailVerifier* GetOrCreateForFrame(
      content::RenderFrameHost* render_frame_host);

  // Enforces `GetOrCreateForFrame(render_frame_host) == verifier.get()`.
  CONTENT_EXPORT static void SetForFrameForTest(
      content::RenderFrameHost* render_frame_host,
      std::unique_ptr<EmailVerifier> verifier);
};

}  // namespace content::webid

#endif  // CONTENT_PUBLIC_BROWSER_WEBID_EMAIL_VERIFIER_H_
