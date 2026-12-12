// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/webid/delegation/email_verification_request.h"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/barrier_closure.h"
#include "base/base64url.h"
#include "base/json/json_writer.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/strcat.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/string_view_util.h"
#include "base/strings/stringprintf.h"
#include "base/time/time.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/webid/delegation/email_verifier_network_request_manager.h"
#include "content/browser/webid/delegation/evt_verifier.h"
#include "content/browser/webid/delegation/jwt_signer.h"
#include "content/browser/webid/delegation/sd_jwt.h"
#include "content/browser/webid/mappers.h"
#include "content/browser/webid/webid_utils.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/webid/federated_identity_permission_context_delegate.h"
#include "crypto/hash.h"
#include "crypto/keypair.h"
#include "net/http/http_request_headers.h"
#include "net/http/structured_headers.h"
#include "third_party/blink/public/mojom/devtools/inspector_issue.mojom.h"
#include "ui/gfx/image/image.h"
#include "url/origin.h"

namespace content::webid {

namespace {

using AccountsOrError = EmailVerificationRequest::AccountsOrError;
using JwksResultOrError = EmailVerificationRequest::JwksResultOrError;
using TokenResultOrError = EmailVerificationRequest::TokenResultOrError;
using WellKnownOrError = EmailVerificationRequest::WellKnownOrError;
using blink::mojom::EmailVerificationRequestResult;

// Browser preference order when negotiating a signing algorithm across the
// browser, the issuer (`signing_alg_values_supported`), and optionally the
// relying party (`relying_party_accepted_algs`): prefer post-quantum ML-DSA
// over classical schemes (with ML-DSA-44 preferred first per //crypto/README.md
// to balance security margin and HTTP header size), and among classical schemes
// prefer RS256 over 256-bit elliptic curves (ES256, Ed25519) as the interim
// fallback while issuers migrate to post-quantum algorithms
// (ML-DSA-44 > ML-DSA-65 > ML-DSA-87 > RS256 > ES256 > Ed25519), regardless of
// the order listed by the issuer or relying party. Unsupported identifiers
// advertised alongside supported ones are ignored.
//
// The Email Verification Protocol requires fully-specified identifiers
// (RFC 9864). Legacy "EdDSA" in an issuer's `signing_alg_values_supported`
// falls back to "Ed25519" only when the relying party does not specify
// `relying_party_accepted_algs` (crbug.com/561405995).
//
// TODO(crbug.com/593520518, crbug.com/593520521): Deprecate and remove
// classical signing algorithms once issuers have migrated to post-quantum
// algorithms.
struct AlgorithmPreference {
  std::string_view alg;
  crypto::keypair::PrivateKey (*generate)();
};

// Wrap `PrivateKey::Generate*` in non-capturing lambdas rather than taking
// their addresses directly: `crypto::keypair::PrivateKey` is `dllimport` on
// Windows component builds, so its method addresses are not constant
// expressions.
constexpr AlgorithmPreference kPreferredAlgorithms[] = {
    {"ML-DSA-44",
     [] { return crypto::keypair::PrivateKey::GenerateMldsa44(); }},
    {"ML-DSA-65",
     [] { return crypto::keypair::PrivateKey::GenerateMldsa65(); }},
    {"ML-DSA-87",
     [] { return crypto::keypair::PrivateKey::GenerateMldsa87(); }},
    {"RS256", [] { return crypto::keypair::PrivateKey::GenerateRsa2048(); }},
    {"ES256", [] { return crypto::keypair::PrivateKey::GenerateEcP256(); }},
    {"Ed25519", [] { return crypto::keypair::PrivateKey::GenerateEd25519(); }},
};

const AlgorithmPreference* FindAlgorithm(std::string_view alg) {
  for (const auto& pref : kPreferredAlgorithms) {
    if (pref.alg == alg) {
      return &pref;
    }
  }
  return nullptr;
}

bool HasBrowserSupportedAlgorithm(const std::vector<std::string>& rp_algs) {
  return std::ranges::any_of(kPreferredAlgorithms,
                             [&rp_algs](const auto& pref) {
                               return std::ranges::contains(rp_algs, pref.alg);
                             });
}

const AlgorithmPreference* FindPreferredAlgorithm(
    const std::vector<std::string>& issuer_signing_alg_values_supported,
    std::optional<std::vector<std::string>> relying_party_accepted_algs) {
  for (const auto& pref : kPreferredAlgorithms) {
    if (!std::ranges::contains(issuer_signing_alg_values_supported, pref.alg)) {
      continue;
    }
    if (relying_party_accepted_algs &&
        !std::ranges::contains(*relying_party_accepted_algs, pref.alg)) {
      continue;
    }
    return &pref;
  }
  // TODO(crbug.com/561405995): drop "EdDSA" once no deployed issuer advertises
  // it. Only applies when the relying party did not constrain accepted
  // algorithms.
  if (!relying_party_accepted_algs &&
      std::ranges::contains(issuer_signing_alg_values_supported, "EdDSA")) {
    return FindAlgorithm("Ed25519");
  }
  return nullptr;
}

std::optional<crypto::keypair::PrivateKey> GenerateSigningKey(
    std::string_view signing_alg) {
  const AlgorithmPreference* pref = FindAlgorithm(signing_alg);
  return pref ? std::make_optional(pref->generate()) : std::nullopt;
}

std::string CreateContentDigestHeader(const std::string& post_data) {
  std::array<uint8_t, 32> digest = crypto::hash::Sha256(post_data);
  net::structured_headers::Dictionary dict;
  dict["sha-256"] = net::structured_headers::ParameterizedMember(
      net::structured_headers::Item(
          net::structured_headers::Item::byte_sequence,
          base::as_string_view(digest)));
  std::optional<std::string> val =
      net::structured_headers::SerializeDictionary(dict);
  CHECK(val);
  return *std::move(val);
}

std::string SerializeSigDictionary(
    net::structured_headers::ParameterizedMember member) {
  net::structured_headers::Dictionary dict;
  dict["sig"] = std::move(member);
  std::optional<std::string> val =
      net::structured_headers::SerializeDictionary(dict);
  CHECK(val);
  return *std::move(val);
}

std::string CreateMessageSignatureKey(const sdjwt::Jwk& public_key) {
  // draft-hardt-httpbis-signature-key-08 Section 3.4 requires `alg` to be
  // present and fully specified: the verifier takes the algorithm from it
  // rather than deriving it from `kty` and `crv`. `ExportPublicKey()` populates
  // it, so the whole JWK is emitted verbatim here, less the private parameter.
  CHECK(public_key.GetAlg() && !public_key.GetAlg()->empty())
      << "Missing alg for the hwk scheme: " << public_key.GetKty();
  net::structured_headers::Parameters params;
  for (auto [key, value] : public_key.ToDict()) {
    if (key == "d" || key == "priv") {
      continue;
    }
    std::string* str = value.GetIfString();
    if (!str) {
      continue;
    }
    params.emplace_back(
        key, net::structured_headers::Item(
                 net::structured_headers::Item::string, std::move(*str)));
  }

  return SerializeSigDictionary(net::structured_headers::ParameterizedMember(
      net::structured_headers::Item(net::structured_headers::Item::token,
                                    "hwk"),
      std::move(params)));
}

net::structured_headers::ParameterizedMember CreateMessageSignatureParams(
    base::Time created_time) {
  std::vector<net::structured_headers::ParameterizedItem> list_items;
  list_items.emplace_back(net::structured_headers::Item(
                              net::structured_headers::Item::string, "@method"),
                          net::structured_headers::Parameters());
  list_items.emplace_back(
      net::structured_headers::Item(net::structured_headers::Item::string,
                                    "@authority"),
      net::structured_headers::Parameters());
  list_items.emplace_back(net::structured_headers::Item(
                              net::structured_headers::Item::string, "@path"),
                          net::structured_headers::Parameters());
  list_items.emplace_back(
      net::structured_headers::Item(net::structured_headers::Item::string,
                                    "content-digest"),
      net::structured_headers::Parameters());
  list_items.emplace_back(
      net::structured_headers::Item(net::structured_headers::Item::string,
                                    "signature-key"),
      net::structured_headers::Parameters());

  net::structured_headers::Parameters params_input;
  params_input.emplace_back("created",
                            net::structured_headers::Item(
                                static_cast<int64_t>(created_time.ToTimeT())));

  return net::structured_headers::ParameterizedMember(std::move(list_items),
                                                      std::move(params_input));
}

std::string CreateMessageSignature(
    const GURL& issuance_endpoint,
    const std::string& content_digest_val,
    const std::string& signature_key_val,
    net::structured_headers::ParameterizedMember signature_params,
    const crypto::keypair::PrivateKey& private_key) {
  std::string authority = std::string(issuance_endpoint.host());
  // RFC 9421 Section 2.2.3 specifies that the @authority component must be
  // normalized and therefore that the port MUST be omitted if it is the default
  // port for the scheme.
  if (issuance_endpoint.has_port() &&
      issuance_endpoint.EffectiveIntPort() !=
          url::DefaultPortForScheme(issuance_endpoint.scheme())) {
    authority += ":";
    authority += issuance_endpoint.port();
  }

  const net::structured_headers::InnerList* inner_list =
      signature_params.GetIfInnerList();
  CHECK(inner_list);

  // We should include the cookie header, but it is not available at this point
  // in time.
  // https://github.com/dickhardt/email-verification/issues/11
  std::string signature_base;
  for (const net::structured_headers::ParameterizedItem& param :
       inner_list->items) {
    const std::string* component_name = param.item.GetIfString();
    CHECK(component_name);
    std::string_view component_value;
    if (*component_name == "@method") {
      component_value = "POST";
    } else if (*component_name == "@authority") {
      component_value = authority;
    } else if (*component_name == "@path") {
      component_value = issuance_endpoint.path();
    } else if (*component_name == "content-digest") {
      component_value = content_digest_val;
    } else if (*component_name == "signature-key") {
      component_value = signature_key_val;
    } else {
      NOTREACHED();
    }
    base::StringAppendF(&signature_base, "\"%s\": %s\n", *component_name,
                        component_value);
  }

  net::structured_headers::List list_wrapper;
  list_wrapper.push_back(std::move(signature_params));
  std::optional<std::string> serialized_params =
      net::structured_headers::SerializeList(list_wrapper);
  CHECK(serialized_params);
  // Note that per the spec, the signature-params line does not include a
  // trailing newline:
  // https://datatracker.ietf.org/doc/html/rfc9421#create-sig-input
  base::StringAppendF(&signature_base, "\"@signature-params\": %s",
                      *serialized_params);

  sdjwt::Signer http_signer = sdjwt::CreateJwtSigner(private_key);
  std::optional<std::vector<uint8_t>> signature_opt =
      std::move(http_signer).Run(signature_base);
  CHECK(signature_opt);

  return SerializeSigDictionary(net::structured_headers::ParameterizedMember(
      net::structured_headers::Item(
          net::structured_headers::Item::byte_sequence,
          base::as_string_view(*signature_opt))));
}

net::HttpRequestHeaders CreateMessageSignatureHeaders(
    const GURL& issuance_endpoint,
    const std::string& post_data,
    const crypto::keypair::PrivateKey& private_key) {
  base::Time created_time = base::Time::Now();

  std::optional<sdjwt::Jwk> public_key = sdjwt::ExportPublicKey(private_key);
  CHECK(public_key);

  std::string content_digest_val = CreateContentDigestHeader(post_data);
  std::string signature_key_val = CreateMessageSignatureKey(*public_key);
  net::structured_headers::ParameterizedMember signature_params =
      CreateMessageSignatureParams(created_time);
  std::string signature_input_val = SerializeSigDictionary(signature_params);
  std::string signature_val = CreateMessageSignature(
      issuance_endpoint, content_digest_val, signature_key_val,
      std::move(signature_params), private_key);

  net::HttpRequestHeaders extra_headers;
  extra_headers.SetHeader("Content-Digest", std::move(content_digest_val));
  extra_headers.SetHeader("Signature-Key", std::move(signature_key_val));
  extra_headers.SetHeader("Signature-Input", std::move(signature_input_val));
  extra_headers.SetHeader("Signature", std::move(signature_val));
  return extra_headers;
}

}  // namespace

std::optional<std::string> GetDomainFromEmail(std::string_view email) {
  auto parts = base::RSplitStringOnce(email, "@");

  if (!parts) {
    return std::nullopt;
  }

  if (parts->first.empty() || parts->second.empty()) {
    return std::nullopt;
  }

  // Use GURL to validate that the domain is a valid host.
  // TODO(crbug.com/380367784): consider better ways to validate if
  // the email domain is well formed.
  GURL url(base::StrCat({"https://", parts->second}));
  if (!url.is_valid() || !url.has_host() ||
      !base::EqualsCaseInsensitiveASCII(url.GetHost(), parts->second)) {
    return std::nullopt;
  }

  return url.GetHost();
}

EmailVerificationRequest::EmailVerificationRequest(
    RenderFrameHostImpl& render_frame_host)
    : EmailVerificationRequest(
          EmailVerifierNetworkRequestManager::Create(&render_frame_host),
          IdpNetworkRequestManager::Create(&render_frame_host),
          std::make_unique<DnsRequest>(base::BindRepeating(
              [](EmailVerificationRequest* request)
                  -> EmailVerifierNetworkRequestManager* {
                return request->network_manager_.get();
              },
              this)),
          render_frame_host) {}

EmailVerificationRequest::EmailVerificationRequest(
    std::unique_ptr<EmailVerifierNetworkRequestManager> network_manager,
    std::unique_ptr<IdpNetworkRequestManager> idp_network_manager,
    std::unique_ptr<DnsRequest> dns_request,
    RenderFrameHostImpl& render_frame_host)
    : dns_request_(std::move(dns_request)),
      network_manager_(std::move(network_manager)),
      idp_network_manager_(std::move(idp_network_manager)),
      render_frame_host_(render_frame_host.GetWeakPtr()) {}

EmailVerificationRequest::~EmailVerificationRequest() {
}

// The email verification process starts once the user
// goes through Step 1 and 2 described here:
//
// https://github.com/dickhardt/email-verification-protocol#3-token-request

void EmailVerificationRequest::CheckIfVerifiable(
    const std::string& email,
    std::optional<std::vector<std::string>> relying_party_accepted_algs,
    base::OnceClosure on_dns_resolved_callback,
    EmailVerifier::IsVerifiableCallback callback) {
  is_verifiable_start_time_ = base::TimeTicks::Now();
  if (!render_frame_host_) {
    CompleteIsVerifiableRequest(
        std::move(callback), std::nullopt,
        EmailVerificationRequestResult::kRpOriginIsOpaque);
    return;
  }

  if (render_frame_host_->GetLastCommittedOrigin().opaque() ||
      render_frame_host_->IsNestedWithinFencedFrame()) {
    CompleteIsVerifiableRequest(
        std::move(callback), std::nullopt,
        EmailVerificationRequestResult::kRpOriginIsOpaque);
    return;
  }

  if (!IsSameOriginWithAncestors(render_frame_host_->GetLastCommittedOrigin(),
                                 render_frame_host_.get())) {
    CompleteIsVerifiableRequest(
        std::move(callback), std::nullopt,
        EmailVerificationRequestResult::kCrossOriginIframeNotSupported);
    return;
  }

  if (relying_party_accepted_algs &&
      !HasBrowserSupportedAlgorithm(*relying_party_accepted_algs)) {
    // TODO(crbug.com/596085308): Introduce a dedicated
    // EmailVerificationRequestResult / UMA / DevTools issue for RP-side
    // unsupported or empty accepted algorithms instead of overloading
    // kWellKnownUnsupportedSigningAlgorithm.
    CompleteIsVerifiableRequest(
        std::move(callback), std::nullopt,
        EmailVerificationRequestResult::kWellKnownUnsupportedSigningAlgorithm);
    return;
  }

  // Step 3: Token Request

  // Step 3.1: the browser extracts the domain from the email address and
  // asks the DNS server who the issuer is:

  std::optional<std::string> domain = GetDomainFromEmail(email);
  if (!domain) {
    CompleteIsVerifiableRequest(std::move(callback), std::nullopt,
                                EmailVerificationRequestResult::kInvalidEmail);
    return;
  }
  std::string hostname = base::StrCat({"_email-verification.", *domain});

  dns_request_->SendRequest(
      hostname,
      base::BindOnce(&EmailVerificationRequest::OnDnsRequestComplete,
                     weak_ptr_factory_.GetWeakPtr(), email,
                     std::move(relying_party_accepted_algs),
                     std::move(on_dns_resolved_callback), std::move(callback)));
}

void EmailVerificationRequest::OnDnsRequestComplete(
    const std::string& email,
    std::optional<std::vector<std::string>> relying_party_accepted_algs,
    base::OnceClosure on_dns_resolved_callback,
    EmailVerifier::IsVerifiableCallback callback,
    const std::optional<std::vector<std::string>>& text_records) {
  if (!render_frame_host_) {
    CompleteIsVerifiableRequest(
        std::move(callback), std::nullopt,
        EmailVerificationRequestResult::kRpOriginIsOpaque);
    return;
  }
  // Step 3.2: when the DNS response is received, the browser
  // parses the TXT record to extract the issuer's origin.
  if (!text_records || text_records->size() != 1) {
    CompleteIsVerifiableRequest(
        std::move(callback), std::nullopt,
        EmailVerificationRequestResult::kDnsFetchFailed);
    return;
  }

  const std::string_view record = text_records->front();
  static constexpr char kIssPrefix[] = "iss=";
  if (!base::StartsWith(record, kIssPrefix, base::CompareCase::SENSITIVE)) {
    CompleteIsVerifiableRequest(
        std::move(callback), std::nullopt,
        EmailVerificationRequestResult::kDnsInvalidRecord);
    return;
  }

  const std::string_view iss = record.substr(sizeof(kIssPrefix) - 1);
  if (iss.empty()) {
    CompleteIsVerifiableRequest(
        std::move(callback), std::nullopt,
        EmailVerificationRequestResult::kDnsInvalidRecord);
    return;
  }

  // The record carries `iss=` followed by a host name (§3.1), and the issuer
  // identifier is "https://" followed by that host, with no port, path or
  // trailing slash (§3.2):
  // https://dickhardt.github.io/email-verification/draft-hardt-email-verification.html#name-dns-delegation
  // https://dickhardt.github.io/email-verification/draft-hardt-email-verification.html#name-issuer-identifier
  // Reject anything that is not exactly a canonical host, e.g. one with a
  // port, path, query, userinfo or uppercase letters, rather than letting GURL
  // normalize it into a different identifier.
  const std::string issuer_spec = base::StrCat({"https://", iss});
  GURL issuer(issuer_spec);
  url::Origin issuer_origin = url::Origin::Create(issuer);
  if (issuer_origin.host() != iss) {
    CompleteIsVerifiableRequest(
        std::move(callback), std::nullopt,
        EmailVerificationRequestResult::kDnsInvalidRecord);
    return;
  }

  if (on_dns_resolved_callback) {
    // Preventative: guard against `on_dns_resolved_callback` synchronously
    // destroying `this` (only exercised in unit tests today).
    base::WeakPtr<EmailVerificationRequest> weak_this =
        weak_ptr_factory_.GetWeakPtr();
    std::move(on_dns_resolved_callback).Run();
    if (!weak_this) {
      return;
    }
  }

  auto well_known = base::MakeRefCounted<WellKnownOrError>();
  auto accounts = base::MakeRefCounted<AccountsOrError>();
  auto brand_icon = base::MakeRefCounted<base::RefCountedData<BrandIcon>>();

  // Create a barrier closure that will run OnAccountStatusFetched when called
  // twice: once for the .well-known/email-verification file and once for the
  // .well-known/web-identity branch (accounts and optional issuer logo).
  base::RepeatingClosure barrier = base::BarrierClosure(
      2, base::BindOnce(&EmailVerificationRequest::OnAccountStatusFetched,
                        weak_ptr_factory_.GetWeakPtr(), well_known, accounts,
                        brand_icon, issuer_origin, email,
                        std::move(relying_party_accepted_algs),
                        std::move(callback)));

  auto* permission_delegate = render_frame_host_->GetBrowserContext()
                                  ->GetFederatedIdentityPermissionContext();
  std::optional<bool> login_status =
      permission_delegate
          ? permission_delegate->GetIdpSigninStatus(issuer_origin)
          : std::nullopt;

  // Treat "unknown" login state as "logged-in" to avoid stopping early
  // unnecessarily. We only stop if we explicitly know the user is logged out.
  bool is_logged_in = login_status.value_or(true);

  // --- Task 1: Fetch .well-known/email-verification ---
  network_manager_->FetchWellKnown(
      issuer,
      base::BindOnce(
          &EmailVerificationRequest::OnEmailVerificationWellKnownFetched,
          weak_ptr_factory_.GetWeakPtr(), barrier, well_known));

  // --- Task 2: Verify User is Logged In and fetch the issuer logo ---
  // If the issuer is found, the browser fetches the issuer's
  // .well-known/web-identity file:
  if (!is_logged_in) {
    accounts->data =
        base::unexpected(EmailVerificationRequestResult::kUserLoggedOut);
    barrier.Run();
    return;
  }

  idp_network_manager_->FetchWellKnown(
      issuer,
      base::BindOnce(&EmailVerificationRequest::OnWebIdentityWellKnownFetched,
                     weak_ptr_factory_.GetWeakPtr(), std::move(issuer_origin),
                     std::move(barrier), std::move(accounts),
                     std::move(brand_icon)));
}

void EmailVerificationRequest::OnEmailVerificationWellKnownFetched(
    base::RepeatingClosure barrier,
    scoped_refptr<WellKnownOrError> well_known,
    FetchStatus status,
    EmailVerifierNetworkRequestManager::WellKnown fetched_well_known) {
  if (status.parse_status != ParseStatus::kSuccess) {
    well_known->data = base::unexpected(
        EmailVerificationWellKnownParseStatusToEvpRequestStatus(
            status.parse_status));
  } else {
    well_known->data = std::move(fetched_well_known);
  }
  barrier.Run();
}

void EmailVerificationRequest::OnBrandIconFetched(
    base::RepeatingClosure barrier,
    scoped_refptr<base::RefCountedData<BrandIcon>> brand_icon,
    const GURL& brand_icon_url,
    const gfx::Image& image) {
  if (!image.IsEmpty()) {
    brand_icon->data.image = image;
    brand_icon->data.url = brand_icon_url;
  }
  barrier.Run();
}

void EmailVerificationRequest::OnWebIdentityWellKnownFetched(
    const url::Origin& issuer,
    base::RepeatingClosure barrier,
    scoped_refptr<AccountsOrError> accounts,
    scoped_refptr<base::RefCountedData<BrandIcon>> brand_icon,
    FetchStatus status,
    const IdpNetworkRequestManager::WellKnown& well_known) {
  if (status.parse_status != ParseStatus::kSuccess) {
    accounts->data = base::unexpected(
        WellKnownParseStatusToEvpRequestStatus(status.parse_status));
    barrier.Run();
    return;
  }

  if (well_known.accounts.is_empty()) {
    accounts->data = base::unexpected(
        EmailVerificationRequestResult::kWellKnownMissingAccountsEndpoint);
    barrier.Run();
    return;
  }

  if (!IsEndpointSameOrigin(issuer.GetURL(), well_known.accounts)) {
    accounts->data = base::unexpected(
        EmailVerificationRequestResult::kWellKnownAccountsEndpointCrossOrigin);
    barrier.Run();
    return;
  }

  // If the issuer provides a logo, download it in parallel with the accounts
  // request so that the embedder can show it in the permission prompt.
  //
  // Note: this must not depend on whether the email matches one of the user's
  // accounts. The relying party knows the email (it was entered in its form)
  // and can observe which requests are made on its behalf (e.g. through
  // Connection-Allowlist reports), so a logo that is fetched only on a match
  // would tell it that the user is signed in to the issuer with this email
  // before the user consents. The request being uncredentialed does not help,
  // as the signal is that the request happens at all.
  if (well_known.brand_icon_url.is_valid()) {
    // Wrap `barrier` in a 2-count sub-barrier so both the brand icon fetch and
    // the accounts request must complete before signaling the outer barrier.
    barrier = base::BarrierClosure(2, std::move(barrier));
    idp_network_manager_->DownloadAndDecodeImage(
        well_known.brand_icon_url,
        base::BindOnce(&EmailVerificationRequest::OnBrandIconFetched,
                       weak_ptr_factory_.GetWeakPtr(), barrier,
                       std::move(brand_icon), well_known.brand_icon_url));
  }

  idp_network_manager_->SendAccountsRequest(
      url::Origin::Create(well_known.accounts), well_known.accounts,
      base::BindOnce(&EmailVerificationRequest::OnAccountsResponseReceived,
                     weak_ptr_factory_.GetWeakPtr(), std::move(barrier),
                     std::move(accounts)));
}

void EmailVerificationRequest::OnAccountsResponseReceived(
    base::RepeatingClosure barrier,
    scoped_refptr<AccountsOrError> accounts,
    FetchStatus status,
    IdpNetworkRequestManager::AccountsResponse response) {
  if (status.parse_status != ParseStatus::kSuccess) {
    accounts->data = base::unexpected(
        AccountsListParseStatusToEvpRequestStatus(status.parse_status));
  } else {
    accounts->data = std::move(response.accounts);
  }
  barrier.Run();
}

void EmailVerificationRequest::OnAccountStatusFetched(
    scoped_refptr<WellKnownOrError> well_known,
    scoped_refptr<AccountsOrError> accounts,
    scoped_refptr<base::RefCountedData<BrandIcon>> brand_icon,
    const url::Origin& issuer_origin,
    const std::string& email,
    std::optional<std::vector<std::string>> relying_party_accepted_algs,
    EmailVerifier::IsVerifiableCallback callback) {
  if (!well_known->data.has_value()) {
    CompleteIsVerifiableRequest(std::move(callback), std::nullopt,
                                well_known->data.error());
    return;
  }

  if (!accounts->data.has_value()) {
    CompleteIsVerifiableRequest(std::move(callback), std::nullopt,
                                accounts->data.error());
    return;
  }

  // Step 3.3: when the .well-known/email-verification file is fetched,
  // the browser checks that the issuance_endpoint is present.
  if (well_known->data->issuance_endpoint.is_empty()) {
    CompleteIsVerifiableRequest(
        std::move(callback), std::nullopt,
        EmailVerificationRequestResult::kWellKnownMissingIssuanceEndpoint);
    return;
  }

  if (!IsEndpointSameOrigin(issuer_origin.GetURL(),
                            well_known->data->issuance_endpoint)) {
    CompleteIsVerifiableRequest(
        std::move(callback), std::nullopt,
        EmailVerificationRequestResult::kWellKnownIssuanceEndpointCrossOrigin);
    return;
  }

  const AlgorithmPreference* selected_alg =
      FindPreferredAlgorithm(well_known->data->signing_alg_values_supported,
                             std::move(relying_party_accepted_algs));
  if (!selected_alg) {
    // TODO(crbug.com/596085308): Introduce a dedicated
    // EmailVerificationRequestResult / UMA / DevTools issue when the relying
    // party's accepted algorithms do not overlap with the issuer's supported
    // algorithms instead of overloading kWellKnownUnsupportedSigningAlgorithm.
    CompleteIsVerifiableRequest(
        std::move(callback), std::nullopt,
        EmailVerificationRequestResult::kWellKnownUnsupportedSigningAlgorithm);
    return;
  }

  bool email_matched = false;
  for (const auto& account : accounts->data.value()) {
    if (base::EqualsCaseInsensitiveASCII(account->email, email)) {
      email_matched = true;
      break;
    }
  }

  if (!email_matched) {
    CompleteIsVerifiableRequest(std::move(callback), std::nullopt,
                                EmailVerificationRequestResult::kUserLoggedOut);
    return;
  }

  EmailVerifier::Result result;
  result.email = email;
  result.issuer_origin = issuer_origin;
  result.issuance_endpoint = well_known->data->issuance_endpoint;
  result.jwks_uri = well_known->data->jwks_uri;
  result.signing_alg = std::string(selected_alg->alg);

  // A logo that fails to download or decode does not fail the request.
  if (!brand_icon->data.image.IsEmpty()) {
    result.brand_icon = brand_icon->data.image;
    result.brand_icon_url = brand_icon->data.url;
  }

  CompleteIsVerifiableRequest(std::move(callback), std::move(result),
                              EmailVerificationRequestResult::kSuccess);
}

void EmailVerificationRequest::Verify(
    const EmailVerifier::Result& result,
    const std::string& nonce,
    EmailVerifier::OnEmailVerifiedCallback callback) {
  verify_start_time_ = base::TimeTicks::Now();
  if (!render_frame_host_) {
    CompleteVerifyRequest(std::move(callback), std::nullopt,
                          EmailVerificationRequestResult::kRpOriginIsOpaque);
    return;
  }
  // Both conditions are met! Proceed to generate keypair and send request.

  std::optional<crypto::keypair::PrivateKey> private_key =
      GenerateSigningKey(result.signing_alg);

  if (!private_key) {
    CompleteVerifyRequest(
        std::move(callback), std::nullopt,
        EmailVerificationRequestResult::kWellKnownUnsupportedSigningAlgorithm);
    return;
  }

  base::DictValue post_dict;
  post_dict.Set("email", result.email);
  std::string post_data = *base::WriteJson(post_dict);

  // Create shared objects to hold the results
  scoped_refptr<TokenResultOrError> token =
      base::MakeRefCounted<TokenResultOrError>();
  scoped_refptr<JwksResultOrError> jwks =
      base::MakeRefCounted<JwksResultOrError>();
  net::HttpRequestHeaders message_signature_headers =
      CreateMessageSignatureHeaders(result.issuance_endpoint, post_data,
                                    *private_key);

  // Create BarrierClosure to wait for both requests.
  base::RepeatingClosure done_closure = base::BarrierClosure(
      2, base::BindOnce(&EmailVerificationRequest::OnTokenAndKeysFetchComplete,
                        weak_ptr_factory_.GetWeakPtr(), token, jwks,
                        url::Origin::Create(result.issuance_endpoint), nonce,
                        std::move(*private_key), result.email,
                        std::move(callback)));

  // Step 3.5: finally, the browser sends a POST request to the
  // issuance_endpoint, passing the signature headers.
  network_manager_->SendTokenRequest(
      result.issuance_endpoint, post_data, message_signature_headers,
      base::BindOnce(
          [](scoped_refptr<TokenResultOrError> token,
             base::RepeatingClosure closure, FetchStatus status,
             EmailVerifierNetworkRequestManager::TokenResult result) {
            if (status.parse_status == ParseStatus::kSuccess) {
              token->data = std::move(result);
            } else {
              token->data = base::unexpected(
                  TokenParseStatusToEvpRequestStatus(status.parse_status));
            }
            closure.Run();
          },
          token, done_closure));

  // Start JWKS Fetch.
  network_manager_->DownloadAndParseUncredentialedUrl(
      result.jwks_uri,
      base::BindOnce(
          [](scoped_refptr<JwksResultOrError> jwks,
             base::RepeatingClosure closure, FetchStatus status,
             std::optional<base::DictValue> result) {
            if (status.parse_status != ParseStatus::kSuccess) {
              jwks->data = base::unexpected(
                  JwksParseStatusToEvpRequestStatus(status.parse_status));
            } else {
              jwks->data = std::move(*result);
            }
            closure.Run();
          },
          jwks, done_closure));
}

void EmailVerificationRequest::OnTokenAndKeysFetchComplete(
    scoped_refptr<TokenResultOrError> token,
    scoped_refptr<JwksResultOrError> jwks,
    const url::Origin& issuer,
    const std::string& nonce,
    crypto::keypair::PrivateKey private_key,
    const std::string& email,
    EmailVerifier::OnEmailVerifiedCallback callback) {
  if (!render_frame_host_) {
    CompleteVerifyRequest(std::move(callback), std::nullopt,
                          EmailVerificationRequestResult::kRpOriginIsOpaque);
    return;
  }
  // Step 5: Token Presentation

  // Check results.
  if (!token->data.has_value()) {
    CompleteVerifyRequest(std::move(callback), std::nullopt,
                          token->data.error());
    return;
  }

  if (!token->data.value().token || !token->data.value().token->is_string()) {
    CompleteVerifyRequest(
        std::move(callback), std::nullopt,
        EmailVerificationRequestResult::kTokenInvalidResponse);
    return;
  }

  std::optional<base::ListValue> parsed_token =
      sdjwt::SdJwt::Parse(token->data.value().token->GetString());

  // Step 5.1: The browser parses and verifies if the SD-JWT
  // is valid.
  if (!parsed_token) {
    CompleteVerifyRequest(std::move(callback), std::nullopt,
                          EmailVerificationRequestResult::kTokenMalformedSdJwt);
    return;
  }

  if (!jwks->data.has_value()) {
    CompleteVerifyRequest(std::move(callback), std::nullopt,
                          jwks->data.error());
    return;
  }

  std::optional<sdjwt::SdJwt> sd_jwt = sdjwt::SdJwt::From(*parsed_token);

  if (!sd_jwt) {
    CompleteVerifyRequest(std::move(callback), std::nullopt,
                          EmailVerificationRequestResult::kTokenInvalidSdJwt);
    return;
  }

  // Step 5.2: bind the nonce and the website to the
  // key binding JWT.

  sdjwt::SdJwtKb sd_jwt_kb;
  sd_jwt_kb.sd_jwt = *sd_jwt;

  std::optional<sdjwt::Jwk> holder_pub_key =
      sdjwt::ExportPublicKey(private_key);
  CHECK(holder_pub_key);

  // Matches what the browser conveyed in the Signature-Key header, and so what
  // the issuer echoes back in `cnf.jwk`.
  CHECK(holder_pub_key->GetAlg());
  sdjwt::Header header(*holder_pub_key->GetAlg(), "kb+jwt");

  sdjwt::Payload payload;
  CHECK(render_frame_host_);
  payload.aud = render_frame_host_->GetLastCommittedOrigin().Serialize();
  payload.nonce = nonce;
  payload.iat = base::Time::Now();

  std::array<uint8_t, 32> sd_jwt_sha256 =
      crypto::hash::Sha256(token->data.value().token->GetString());
  payload.sd_hash = sdjwt::Base64String(base::Base64UrlEncode(
      sd_jwt_sha256, base::Base64UrlEncodePolicy::OMIT_PADDING));

  sdjwt::Jwt kb_jwt;
  kb_jwt.header = *header.ToJson();
  kb_jwt.payload = *payload.ToJson();

  auto signer = sdjwt::CreateJwtSigner(std::move(private_key));

  if (!kb_jwt.Sign(std::move(signer))) {
    CompleteVerifyRequest(
        std::move(callback), std::nullopt,
        EmailVerificationRequestResult::kKeyBindingSigningFailed);
    return;
  }

  sd_jwt_kb.kb_jwt = kb_jwt;

  std::string result = sd_jwt_kb.Serialize();

  EvtVerifier::Result verification_result =
      EvtVerifier::Verify(result, issuer, jwks->data.value(),
                          render_frame_host_->GetLastCommittedOrigin(), email,
                          nonce, *holder_pub_key);

  if (verification_result == EvtVerifier::Result::kVerified) {
    // Step 5.3: the browser notifies the page that
    // the SD-JWT+KB is ready.
    CompleteVerifyRequest(std::move(callback), result,
                          EmailVerificationRequestResult::kSuccess);
  } else {
    CompleteVerifyRequest(
        std::move(callback), std::nullopt,
        VerificationResultToEvpRequestStatus(verification_result));
  }
}

void EmailVerificationRequest::CompleteIsVerifiableRequest(
    EmailVerifier::IsVerifiableCallback callback,
    std::optional<EmailVerifier::Result> response,
    blink::mojom::EmailVerificationRequestResult status) {
  CHECK(!is_verifiable_start_time_.is_null());
  base::TimeDelta duration = base::TimeTicks::Now() - is_verifiable_start_time_;
  base::UmaHistogramEnumeration("Blink.Evp.Status.IsVerifiable", status);
  base::UmaHistogramMediumTimes("Blink.Evp.Timing.IsVerifiable", duration);
  if (status != EmailVerificationRequestResult::kSuccess) {
    MaybeAddDevToolsIssue(status);
  }
  std::move(callback).Run(std::move(response), status, duration);
}

void EmailVerificationRequest::CompleteVerifyRequest(
    EmailVerifier::OnEmailVerifiedCallback callback,
    std::optional<std::string> response,
    blink::mojom::EmailVerificationRequestResult status) {
  CHECK(!verify_start_time_.is_null());
  base::TimeDelta duration = base::TimeTicks::Now() - verify_start_time_;
  base::UmaHistogramEnumeration("Blink.Evp.Status.Verify", status);
  base::UmaHistogramMediumTimes("Blink.Evp.Timing.Verify", duration);
  if (status != EmailVerificationRequestResult::kSuccess) {
    MaybeAddDevToolsIssue(status);
  }
  std::move(callback).Run(std::move(response), status, duration);
}

void EmailVerificationRequest::MaybeAddDevToolsIssue(
    EmailVerificationRequestResult status) {
  CHECK_NE(status, EmailVerificationRequestResult::kSuccess,
           base::NotFatalUntil::M158);

  if (!render_frame_host_) {
    return;
  }

  switch (status) {
    case EmailVerificationRequestResult::kSuccess:
      NOTREACHED();

    // Do not report DNS fetch failures to DevTools. This prevents spamming the
    // DevTools console with issues when the user autofills an email from a
    // non-EVP-compatible provider (which is currently the common case and
    // fails the DNS check).
    case EmailVerificationRequestResult::kDnsFetchFailed:
      return;

    case EmailVerificationRequestResult::kRpOriginIsOpaque:
    case EmailVerificationRequestResult::kCrossOriginIframeNotSupported:
    case EmailVerificationRequestResult::kInvalidEmail:
    case EmailVerificationRequestResult::kDnsInvalidRecord:
    case EmailVerificationRequestResult::kWellKnownHttpNotFound:
    case EmailVerificationRequestResult::kWellKnownNoResponse:
    case EmailVerificationRequestResult::kWellKnownInvalidResponse:
    case EmailVerificationRequestResult::kWellKnownListEmpty:
    case EmailVerificationRequestResult::kWellKnownInvalidContentType:
    case EmailVerificationRequestResult::kWellKnownMissingIssuanceEndpoint:
    case EmailVerificationRequestResult::kWellKnownIssuanceEndpointCrossOrigin:
    case EmailVerificationRequestResult::kWellKnownUnsupportedSigningAlgorithm:
    case EmailVerificationRequestResult::kTokenHttpNotFound:
    case EmailVerificationRequestResult::kTokenNoResponse:
    case EmailVerificationRequestResult::kTokenInvalidResponse:
    case EmailVerificationRequestResult::kTokenInvalidContentType:
    case EmailVerificationRequestResult::kTokenMalformedSdJwt:
    case EmailVerificationRequestResult::kTokenInvalidSdJwt:
    case EmailVerificationRequestResult::kKeyBindingSigningFailed:
    case EmailVerificationRequestResult::kWellKnownMissingAccountsEndpoint:
    case EmailVerificationRequestResult::kUserLoggedOut:
    case EmailVerificationRequestResult::kWellKnownAccountsEndpointCrossOrigin:
    case EmailVerificationRequestResult::kAccountsHttpNotFound:
    case EmailVerificationRequestResult::kAccountsNoResponse:
    case EmailVerificationRequestResult::kAccountsInvalidResponse:
    case EmailVerificationRequestResult::kAccountsInvalidContentType:
    case EmailVerificationRequestResult::kAccountsEmptyList:
    case EmailVerificationRequestResult::
        kEmailVerificationWellKnownHttpNotFound:
    case EmailVerificationRequestResult::kEmailVerificationWellKnownNoResponse:
    case EmailVerificationRequestResult::
        kEmailVerificationWellKnownInvalidResponse:
    case EmailVerificationRequestResult::
        kEmailVerificationWellKnownInvalidContentType:
    case EmailVerificationRequestResult::kJwksHttpNotFound:
    case EmailVerificationRequestResult::kJwksInvalidResponse:
    case EmailVerificationRequestResult::
        kTokenVerificationSdJwtUnsupportedHeaderAlg:
    case EmailVerificationRequestResult::kTokenVerificationSdJwtInvalidTyp:
    case EmailVerificationRequestResult::kTokenVerificationSdJwtMissingIss:
    case EmailVerificationRequestResult::kTokenVerificationSdJwtMissingIat:
    case EmailVerificationRequestResult::kTokenVerificationSdJwtMissingCnf:
    case EmailVerificationRequestResult::kTokenVerificationSdJwtMissingEmail:
    case EmailVerificationRequestResult::kTokenVerificationSdJwtInvalidIssuedAt:
    case EmailVerificationRequestResult::kTokenVerificationSdJwtInvalidIssuer:
    case EmailVerificationRequestResult::kTokenVerificationSdJwtJwksMissingKeys:
    case EmailVerificationRequestResult::kTokenVerificationSdJwtSignatureFailed:
    case EmailVerificationRequestResult::
        kTokenVerificationSdJwtInvalidEmailVerified:
    case EmailVerificationRequestResult::kTokenVerificationSdJwtInvalidEmail:
    case EmailVerificationRequestResult::
        kTokenVerificationSdJwtInvalidHolderKey:
    case EmailVerificationRequestResult::kTokenVerificationKbInvalidTyp:
    case EmailVerificationRequestResult::kTokenVerificationKbMissingAud:
    case EmailVerificationRequestResult::kTokenVerificationKbMissingNonce:
    case EmailVerificationRequestResult::kTokenVerificationKbMissingIat:
    case EmailVerificationRequestResult::kTokenVerificationKbMissingSdHash:
    case EmailVerificationRequestResult::kTokenVerificationKbInvalidIssuedAt:
    case EmailVerificationRequestResult::kTokenVerificationKbInvalidAudience:
    case EmailVerificationRequestResult::kTokenVerificationKbInvalidNonce:
    case EmailVerificationRequestResult::kTokenVerificationKbInvalidSdHash:
    case EmailVerificationRequestResult::kTokenVerificationKbMissingCnf:
    case EmailVerificationRequestResult::kTokenVerificationKbSignatureFailed:
      break;
  }

  auto details = blink::mojom::InspectorIssueDetails::New();
  auto email_verification_request_details =
      blink::mojom::EmailVerificationRequestIssueDetails::New(status);
  details->email_verification_request_details =
      std::move(email_verification_request_details);
  render_frame_host_->ReportInspectorIssue(
      blink::mojom::InspectorIssueInfo::New(
          blink::mojom::InspectorIssueCode::kEmailVerificationRequestIssue,
          std::move(details)));
}

}  // namespace content::webid
