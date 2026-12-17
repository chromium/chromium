// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/webid/delegation/email_verification_request.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/base64url.h"
#include "base/containers/span.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/string_view_util.h"
#include "base/strings/stringprintf.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/webid/delegation/dns_request.h"
#include "content/browser/webid/delegation/email_verifier_network_request_manager.h"
#include "content/browser/webid/delegation/jwt_signer.h"
#include "content/browser/webid/delegation/sd_jwt.h"
#include "content/browser/webid/test/mock_idp_network_request_manager.h"
#include "content/browser/webid/test/mock_permission_delegate.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/weak_document_ptr.h"
#include "content/public/common/content_features.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_renderer_host.h"
#include "content/test/test_render_frame_host.h"
#include "crypto/ecdsa_utils.h"
#include "crypto/hash.h"
#include "crypto/sign.h"
#include "net/http/http_response_headers.h"
#include "net/http/structured_headers.h"
#include "services/data_decoder/public/cpp/test_support/in_process_data_decoder.h"
#include "services/network/test/test_network_context.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/gfx/image/image.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace content::webid {

using ParseJsonCallback = EmailVerifierNetworkRequestManager::ParseJsonCallback;
using blink::mojom::EmailVerificationRequestResult;
using testing::_;
using testing::NiceMock;
using testing::Return;
using testing::StrictMock;
using testing::WithArgs;

constexpr EmailVerifier::BrandIconSize kDefaultBrandIconSize{
    .ideal_size = 40,
    .minimum_size = 20,
};

void VerifyMessageSignature(const net::HttpRequestHeaders& extra_headers,
                            const std::string& authority,
                            const std::string& path,
                            const std::string& expected_alg,
                            const std::string& post_data = "",
                            std::optional<sdjwt::Jwk>* out_jwk = nullptr) {
  // 1. Verify Content-Digest
  std::optional<std::string> content_digest_header =
      extra_headers.GetHeader("Content-Digest");
  ASSERT_TRUE(content_digest_header.has_value())
      << "Missing Content-Digest header";
  auto parsed_digest_dict =
      net::structured_headers::ParseDictionary(*content_digest_header);
  ASSERT_TRUE(parsed_digest_dict.has_value())
      << "Failed to parse Content-Digest header";
  auto sha256_it = parsed_digest_dict->find("sha-256");
  ASSERT_NE(sha256_it, parsed_digest_dict->end())
      << "Missing 'sha-256' in Content-Digest header";
  const net::structured_headers::ParameterizedItem* sha256_member =
      sha256_it->second.GetIfItem();
  ASSERT_TRUE(sha256_member)
      << "Invalid sha-256 format in Content-Digest header";
  const std::string* sha256_byte_sequence =
      sha256_member->item.GetIfByteSequence();
  ASSERT_TRUE(sha256_byte_sequence)
      << "sha-256 in Content-Digest header is not a byte sequence";
  if (!post_data.empty()) {
    std::array<uint8_t, crypto::hash::kSha256Size> expected_hash =
        crypto::hash::Sha256(post_data);
    ASSERT_EQ(*sha256_byte_sequence, base::as_string_view(expected_hash))
        << "Content-Digest hash mismatch with post_data";
  }

  // 2. Verify Signature-Key
  std::optional<std::string> signature_key_header =
      extra_headers.GetHeader("Signature-Key");
  ASSERT_TRUE(signature_key_header.has_value())
      << "Missing Signature-Key header";

  // Parse Signature-Key to get public key for verification
  auto parsed_key_dict =
      net::structured_headers::ParseDictionary(*signature_key_header);
  ASSERT_TRUE(parsed_key_dict.has_value())
      << "Failed to parse Signature-Key header";
  auto sig_member_it = parsed_key_dict->find("sig");
  ASSERT_NE(sig_member_it, parsed_key_dict->end())
      << "Missing 'sig' member in Signature-Key";
  const net::structured_headers::ParameterizedItem* sig_member =
      sig_member_it->second.GetIfItem();
  ASSERT_TRUE(sig_member) << "'sig' member is not an item";
  const net::structured_headers::Parameters& sig_member_params =
      sig_member->params;

  // Parse kty
  auto kty_it = std::ranges::find_if(
      sig_member_params, [](const auto& pair) { return pair.first == "kty"; });
  ASSERT_NE(kty_it, sig_member_params.end())
      << "Missing 'kty' parameter in Signature-Key";
  const net::structured_headers::Item& kty_item = kty_it->second;
  const std::string* kty = kty_item.GetIfString();
  ASSERT_TRUE(kty) << "'kty' parameter is not a string";

  std::optional<crypto::keypair::PublicKey> public_key;
  crypto::sign::SignatureKind sig_kind;
  std::optional<sdjwt::Jwk> jwk;

  if (*kty == "OKP") {
    auto crv_it = std::ranges::find_if(sig_member_params, [](const auto& pair) {
      return pair.first == "crv";
    });
    ASSERT_NE(crv_it, sig_member_params.end())
        << "Missing 'crv' parameter in Signature-Key";
    const std::string* crv = crv_it->second.GetIfString();
    ASSERT_TRUE(crv) << "'crv' parameter is not a string";
    ASSERT_EQ(*crv, "Ed25519") << "Unsupported OKP curve: " << *crv;

    auto x_it = std::ranges::find_if(
        sig_member_params, [](const auto& pair) { return pair.first == "x"; });
    ASSERT_NE(x_it, sig_member_params.end())
        << "Missing 'x' parameter in Signature-Key";
    const std::string* base64url_x = x_it->second.GetIfString();
    ASSERT_TRUE(base64url_x) << "'x' parameter is not a string";

    std::optional<std::vector<uint8_t>> x_bytes = base::Base64UrlDecode(
        *base64url_x, base::Base64UrlDecodePolicy::IGNORE_PADDING);
    ASSERT_TRUE(x_bytes) << "Failed to decode 'x' parameter";
    ASSERT_EQ(x_bytes->size(), 32u) << "Invalid 'x' length";
    base::span<const uint8_t, 32> x = base::span(*x_bytes).first<32>();
    jwk = sdjwt::Jwk::Ed25519(x);
    public_key = crypto::keypair::PublicKey::FromEd25519PublicKey(x);
    sig_kind = crypto::sign::SignatureKind::ED25519;
  } else if (*kty == "RSA") {
    auto n_it = std::ranges::find_if(
        sig_member_params, [](const auto& pair) { return pair.first == "n"; });
    ASSERT_NE(n_it, sig_member_params.end())
        << "Missing 'n' parameter in Signature-Key";
    const std::string* base64url_n = n_it->second.GetIfString();
    ASSERT_TRUE(base64url_n) << "'n' parameter is not a string";

    auto e_it = std::ranges::find_if(
        sig_member_params, [](const auto& pair) { return pair.first == "e"; });
    ASSERT_NE(e_it, sig_member_params.end())
        << "Missing 'e' parameter in Signature-Key";
    const std::string* base64url_e = e_it->second.GetIfString();
    ASSERT_TRUE(base64url_e) << "'e' parameter is not a string";

    std::optional<std::vector<uint8_t>> n_bytes = base::Base64UrlDecode(
        *base64url_n, base::Base64UrlDecodePolicy::IGNORE_PADDING);
    ASSERT_TRUE(n_bytes) << "Failed to decode 'n' parameter";
    std::optional<std::vector<uint8_t>> e_bytes = base::Base64UrlDecode(
        *base64url_e, base::Base64UrlDecodePolicy::IGNORE_PADDING);
    ASSERT_TRUE(e_bytes) << "Failed to decode 'e' parameter";
    jwk = sdjwt::Jwk::Rs256(*n_bytes, *e_bytes);
    public_key = crypto::keypair::PublicKey::FromRsaPublicKeyComponents(
        *n_bytes, *e_bytes);
    sig_kind = crypto::sign::SignatureKind::RSA_PKCS1_SHA256;
  } else if (*kty == "AKP") {
    auto alg_it = std::ranges::find_if(sig_member_params, [](const auto& pair) {
      return pair.first == "alg";
    });
    ASSERT_NE(alg_it, sig_member_params.end())
        << "Missing 'alg' parameter in Signature-Key";
    const std::string* akp_alg = alg_it->second.GetIfString();
    ASSERT_TRUE(akp_alg) << "'alg' parameter is not a string";

    auto pub_it = std::ranges::find_if(sig_member_params, [](const auto& pair) {
      return pair.first == "pub";
    });
    ASSERT_NE(pub_it, sig_member_params.end())
        << "Missing 'pub' parameter in Signature-Key";
    const std::string* base64url_pub = pub_it->second.GetIfString();
    ASSERT_TRUE(base64url_pub) << "'pub' parameter is not a string";

    std::optional<std::vector<uint8_t>> pub_bytes = base::Base64UrlDecode(
        *base64url_pub, base::Base64UrlDecodePolicy::IGNORE_PADDING);
    ASSERT_TRUE(pub_bytes) << "Failed to decode 'pub' parameter";
    if (*akp_alg == "ML-DSA-44") {
      jwk = sdjwt::Jwk::Mldsa44(*pub_bytes);
      public_key = crypto::keypair::PublicKey::FromMldsa44PublicKey(*pub_bytes);
      sig_kind = crypto::sign::SignatureKind::MLDSA_44;
    } else if (*akp_alg == "ML-DSA-65") {
      jwk = sdjwt::Jwk::Mldsa65(*pub_bytes);
      public_key = crypto::keypair::PublicKey::FromMldsa65PublicKey(*pub_bytes);
      sig_kind = crypto::sign::SignatureKind::MLDSA_65;
    } else if (*akp_alg == "ML-DSA-87") {
      jwk = sdjwt::Jwk::Mldsa87(*pub_bytes);
      public_key = crypto::keypair::PublicKey::FromMldsa87PublicKey(*pub_bytes);
      sig_kind = crypto::sign::SignatureKind::MLDSA_87;
    } else {
      FAIL() << "Unsupported AKP alg: " << *akp_alg;
    }
  } else if (*kty == "EC") {
    auto crv_it = std::ranges::find_if(sig_member_params, [](const auto& pair) {
      return pair.first == "crv";
    });
    ASSERT_NE(crv_it, sig_member_params.end())
        << "Missing 'crv' parameter in Signature-Key";
    const std::string* crv = crv_it->second.GetIfString();
    ASSERT_TRUE(crv) << "'crv' parameter is not a string";
    ASSERT_EQ(*crv, "P-256") << "Unsupported EC curve: " << *crv;

    auto x_it = std::ranges::find_if(
        sig_member_params, [](const auto& pair) { return pair.first == "x"; });
    ASSERT_NE(x_it, sig_member_params.end())
        << "Missing 'x' parameter in Signature-Key";
    const std::string* base64url_x = x_it->second.GetIfString();
    ASSERT_TRUE(base64url_x) << "'x' parameter is not a string";

    auto y_it = std::ranges::find_if(
        sig_member_params, [](const auto& pair) { return pair.first == "y"; });
    ASSERT_NE(y_it, sig_member_params.end())
        << "Missing 'y' parameter in Signature-Key";
    const std::string* base64url_y = y_it->second.GetIfString();
    ASSERT_TRUE(base64url_y) << "'y' parameter is not a string";

    std::optional<std::vector<uint8_t>> x_bytes = base::Base64UrlDecode(
        *base64url_x, base::Base64UrlDecodePolicy::IGNORE_PADDING);
    std::optional<std::vector<uint8_t>> y_bytes = base::Base64UrlDecode(
        *base64url_y, base::Base64UrlDecodePolicy::IGNORE_PADDING);
    ASSERT_TRUE(x_bytes && x_bytes->size() == 32u) << "Invalid 'x' parameter";
    ASSERT_TRUE(y_bytes && y_bytes->size() == 32u) << "Invalid 'y' parameter";
    jwk = sdjwt::Jwk::Es256(*x_bytes, *y_bytes);
    std::array<uint8_t, 65> point;
    point[0] = 0x04;
    auto [x_dest, y_dest] = base::span(point).subspan<1, 64>().split_at<32>();
    x_dest.copy_from(*x_bytes);
    y_dest.copy_from(*y_bytes);
    public_key = crypto::keypair::PublicKey::FromEcP256Point(point);
    sig_kind = crypto::sign::SignatureKind::ECDSA_SHA256;
  } else {
    FAIL() << "Unsupported kty: " << *kty;
  }

  ASSERT_TRUE(public_key.has_value()) << "Failed to create public key";

  // 2b. Verify the `alg` parameter.
  // draft-hardt-httpbis-signature-key-08 Section 3.4 makes `alg` REQUIRED for
  // every key conveyed via the `hwk` scheme, and Section 3.3 requires it to be
  // a fully-specified identifier: verifiers take the algorithm from `alg`
  // rather than deriving it from `kty` and `crv`.
  auto alg_it = std::ranges::find_if(
      sig_member_params, [](const auto& pair) { return pair.first == "alg"; });
  ASSERT_NE(alg_it, sig_member_params.end())
      << "Missing 'alg' parameter in Signature-Key";
  const std::string* alg = alg_it->second.GetIfString();
  ASSERT_TRUE(alg) << "'alg' parameter is not a string";
  // RFC 9864 deprecated the polymorphic "EdDSA" identifier, and Section 3.3
  // forbids it outright.
  EXPECT_NE(*alg, "EdDSA")
      << "The polymorphic EdDSA identifier is forbidden; use Ed25519";
  // `kty`/`crv` agreement is covered implicitly: the key below is built from
  // them, so a disagreement fails signature verification.
  EXPECT_EQ(*alg, expected_alg);

  // Section 3.4: "The `kid` parameter MUST NOT be used." The key is carried
  // inline, so there is nothing for an identifier to select.
  EXPECT_EQ(std::ranges::find_if(
                sig_member_params,
                [](const auto& pair) { return pair.first == "kid"; }),
            sig_member_params.end())
      << "'kid' MUST NOT be used with the hwk scheme";

  // 3. Verify Signature-Input
  std::optional<std::string> signature_input_header =
      extra_headers.GetHeader("Signature-Input");
  ASSERT_TRUE(signature_input_header.has_value())
      << "Missing Signature-Input header";
  auto parsed_input_dict =
      net::structured_headers::ParseDictionary(*signature_input_header);
  ASSERT_TRUE(parsed_input_dict.has_value())
      << "Failed to parse Signature-Input header";
  auto input_sig_it = parsed_input_dict->find("sig");
  ASSERT_NE(input_sig_it, parsed_input_dict->end())
      << "Missing 'sig' member in Signature-Input";
  const net::structured_headers::InnerList* input_sig_member =
      input_sig_it->second.GetIfInnerList();

  // Verify sig components in Signature-Input
  ASSERT_TRUE(input_sig_member)
      << "'sig' member in Signature-Input is not an inner list";
  ASSERT_EQ(input_sig_member->items.size(), 5u)
      << "'sig' member in Signature-Input has incorrect size";
  std::vector<std::string> expected_components = {
      "@method", "@authority", "@path", "content-digest", "signature-key"};
  for (size_t i = 0; i < expected_components.size(); ++i) {
    const auto* str = input_sig_member->items[i].item.GetIfString();
    ASSERT_TRUE(str) << "Component in Signature-Input is not a string";
    ASSERT_EQ(*str, expected_components[i])
        << "Component in Signature-Input mismatch. Expected "
        << expected_components[i] << ", got " << *str;
  }

  auto created_it = std::ranges::find_if(
      input_sig_member->params,
      [](const auto& pair) { return pair.first == "created"; });
  ASSERT_NE(created_it, input_sig_member->params.end())
      << "Missing 'created' parameter in Signature-Input";
  const int64_t* created_time = created_it->second.GetIfInteger();
  ASSERT_TRUE(created_time) << "'created' parameter is not an integer";

  // 4. Verify Signature
  std::optional<std::string> signature_header =
      extra_headers.GetHeader("Signature");
  ASSERT_TRUE(signature_header.has_value()) << "Missing Signature header";
  auto parsed_sig_dict =
      net::structured_headers::ParseDictionary(*signature_header);
  ASSERT_TRUE(parsed_sig_dict.has_value())
      << "Failed to parse Signature header";
  auto sig_it = parsed_sig_dict->find("sig");
  ASSERT_NE(sig_it, parsed_sig_dict->end())
      << "Missing 'sig' member in Signature";
  const net::structured_headers::ParameterizedItem* sig_member_val =
      sig_it->second.GetIfItem();
  ASSERT_TRUE(sig_member_val) << "Invalid Signature format";
  const std::string* signature_bytes = sig_member_val->item.GetIfByteSequence();
  ASSERT_TRUE(signature_bytes) << "Signature item is not a byte sequence";

  std::string signature_base = base::StringPrintf(
      "\"@method\": POST\n"
      "\"@authority\": %s\n"
      "\"@path\": %s\n"
      "\"content-digest\": %s\n"
      "\"signature-key\": %s\n"
      "\"@signature-params\": (\"@method\" \"@authority\" \"@path\" "
      "\"content-digest\" \"signature-key\");created=%s",
      authority.c_str(), path.c_str(), content_digest_header->c_str(),
      signature_key_header->c_str(),
      base::NumberToString(*created_time).c_str());

  if (public_key->IsEc()) {
    std::optional<std::vector<uint8_t>> der_sig =
        crypto::ConvertEcdsaRawSignatureToDer(
            *public_key, base::as_byte_span(*signature_bytes));
    ASSERT_TRUE(der_sig) << "Invalid raw ECDSA signature";
    ASSERT_TRUE(crypto::sign::Verify(
        sig_kind, *public_key, base::as_byte_span(signature_base), *der_sig))
        << "Signature verification failed";
  } else {
    ASSERT_TRUE(crypto::sign::Verify(sig_kind, *public_key,
                                     base::as_byte_span(signature_base),
                                     base::as_byte_span(*signature_bytes)))
        << "Signature verification failed";
  }

  if (out_jwk) {
    *out_jwk = std::move(jwk);
    ASSERT_TRUE(out_jwk->has_value());
  }
}

// Mock DnsRequest for testing
class MockDnsRequest : public DnsRequest {
 public:
  explicit MockDnsRequest()
      : DnsRequest(base::BindRepeating(
            []() -> EmailVerifierNetworkRequestManager* { return nullptr; })) {}
  ~MockDnsRequest() override = default;

  MOCK_METHOD(void,
              SendRequest,
              (const std::string& hostname, DnsRequestCallback callback),
              (override));
};

class MockEmailVerifierNetworkRequestManager
    : public EmailVerifierNetworkRequestManager {
 public:
  MockEmailVerifierNetworkRequestManager()
      : EmailVerifierNetworkRequestManager(url::Origin(),
                                           nullptr,
                                           nullptr,
                                           FrameTreeNodeId(),
                                           WeakDocumentPtr()) {}
  ~MockEmailVerifierNetworkRequestManager() override = default;

  MOCK_METHOD(void,
              FetchWellKnown,
              (const GURL&, FetchWellKnownCallback),
              (override));
  MOCK_METHOD(void,
              SendTokenRequest,
              (const GURL&,
               const std::string&,
               const net::HttpRequestHeaders&,
               TokenRequestCallback),
              (override));
  MOCK_METHOD(void,
              DownloadAndParseUncredentialedUrl,
              (const GURL&, ParseJsonCallback),
              (override));
};

class EmailVerificationRequestTest : public RenderViewHostTestHarness {
 public:
  EmailVerificationRequestTest() = default;

 protected:
  std::unique_ptr<BrowserContext> CreateBrowserContext() override {
    class PermissionTestBrowserContext : public TestBrowserContext {
     public:
      explicit PermissionTestBrowserContext(
          FederatedIdentityPermissionContextDelegate* delegate)
          : delegate_(delegate) {}
      FederatedIdentityPermissionContextDelegate*
      GetFederatedIdentityPermissionContext() override {
        return delegate_;
      }

     private:
      raw_ptr<FederatedIdentityPermissionContextDelegate> delegate_;
    };
    return std::make_unique<PermissionTestBrowserContext>(
        &mock_permission_delegate_);
  }

  struct VerificationOptions {
    std::optional<std::vector<std::string>> accepted_algs;
    std::vector<std::string> accepted_algs_response_headers;
    raw_ptr<RenderFrameHost> target_rfh = nullptr;
  };

  // Navigates and commits `url` (on `target_rfh`, or the main frame if null)
  // with the given `Email-Verification-Accepted-Alg-Values` HTTP response
  // header values.
  RenderFrameHost* NavigateAndCommitWithAcceptedAlgsHeaders(
      const GURL& url,
      const std::vector<std::string>& header_values,
      RenderFrameHost* target_rfh = nullptr) {
    std::unique_ptr<NavigationSimulator> simulator =
        target_rfh
            ? NavigationSimulator::CreateRendererInitiated(url, target_rfh)
            : NavigationSimulator::CreateBrowserInitiated(url, web_contents());
    if (!header_values.empty()) {
      auto headers = base::MakeRefCounted<net::HttpResponseHeaders>("");
      for (const std::string& value : header_values) {
        headers->AddHeader("Email-Verification-Accepted-Alg-Values", value);
      }
      simulator->SetResponseHeaders(std::move(headers));
    }
    simulator->Commit();
    return simulator->GetFinalRenderFrameHost();
  }

  // Drives a full CheckIfVerifiable() + Verify() against an issuer that
  // advertises `signing_alg_values_supported` and signs the EVT with
  // `issuer_key` under the header `alg` `evt_alg`, verifying that the browser
  // conveys `expected_signature_key_alg` in `Signature-Key`. `out_status`
  // receives the outcome, and `out_kb_jwt_alg` the `alg` the browser put in
  // the KB-JWT header (left untouched when verification does not get that far).
  void RunVerificationWithKey(
      crypto::keypair::PrivateKey issuer_key,
      const std::vector<std::string>& signing_alg_values_supported,
      const std::string& expected_signature_key_alg,
      const std::string& evt_alg,
      blink::mojom::EmailVerificationRequestResult* out_status,
      std::string* out_kb_jwt_alg,
      std::optional<std::vector<std::string>> accepted_algs = std::nullopt);

  // Like `RunVerificationWithKey`, but configures optional RP accepted
  // algorithm inputs (response headers, `<meta>` values, and target frame) via
  // `options` before the output parameters.
  void RunVerificationWithOptions(
      crypto::keypair::PrivateKey issuer_key,
      const std::vector<std::string>& signing_alg_values_supported,
      const std::string& expected_signature_key_alg,
      const std::string& evt_alg,
      const VerificationOptions& options,
      blink::mojom::EmailVerificationRequestResult* out_status,
      std::string* out_kb_jwt_alg);

  void RunEd25519Verification(
      const std::vector<std::string>& signing_alg_values_supported,
      const std::string& evt_alg,
      blink::mojom::EmailVerificationRequestResult* out_status,
      std::string* out_kb_jwt_alg);

  const url::Origin kRpOrigin =
      url::Origin::Create(GURL("https://rp.example.com"));
  NiceMock<MockPermissionDelegate> mock_permission_delegate_;
  data_decoder::test::InProcessDataDecoder in_process_data_decoder_;
};

void EmailVerificationRequestTest::RunEd25519Verification(
    const std::vector<std::string>& signing_alg_values_supported,
    const std::string& evt_alg,
    blink::mojom::EmailVerificationRequestResult* out_status,
    std::string* out_kb_jwt_alg) {
  RunVerificationWithKey(crypto::keypair::PrivateKey::GenerateEd25519(),
                         signing_alg_values_supported, "Ed25519", evt_alg,
                         out_status, out_kb_jwt_alg);
}

void EmailVerificationRequestTest::RunVerificationWithKey(
    crypto::keypair::PrivateKey issuer_key,
    const std::vector<std::string>& signing_alg_values_supported,
    const std::string& expected_signature_key_alg,
    const std::string& evt_alg,
    blink::mojom::EmailVerificationRequestResult* out_status,
    std::string* out_kb_jwt_alg,
    std::optional<std::vector<std::string>> accepted_algs) {
  RunVerificationWithOptions(
      std::move(issuer_key), signing_alg_values_supported,
      expected_signature_key_alg, evt_alg,
      VerificationOptions{.accepted_algs = std::move(accepted_algs)},
      out_status, out_kb_jwt_alg);
}

void EmailVerificationRequestTest::RunVerificationWithOptions(
    crypto::keypair::PrivateKey issuer_key,
    const std::vector<std::string>& signing_alg_values_supported,
    const std::string& expected_signature_key_alg,
    const std::string& evt_alg,
    const VerificationOptions& options,
    blink::mojom::EmailVerificationRequestResult* out_status,
    std::string* out_kb_jwt_alg) {
  RenderFrameHost* rfh = options.target_rfh;
  if (!rfh) {
    rfh = NavigateAndCommitWithAcceptedAlgsHeaders(
        GURL("https://rp.example.com"), options.accepted_algs_response_headers);
  }
  std::optional<std::vector<std::string>> accepted_algs = options.accepted_algs;

  auto mock_dns_request_ptr = std::make_unique<NiceMock<MockDnsRequest>>();
  NiceMock<MockDnsRequest>* mock_dns_request = mock_dns_request_ptr.get();
  auto mock_network_manager_ptr =
      std::make_unique<NiceMock<MockEmailVerifierNetworkRequestManager>>();
  NiceMock<MockEmailVerifierNetworkRequestManager>* mock_network_manager =
      mock_network_manager_ptr.get();
  auto mock_idp_network_manager_ptr =
      std::make_unique<NiceMock<MockIdpNetworkRequestManager>>();
  NiceMock<MockIdpNetworkRequestManager>* mock_idp_network_manager =
      mock_idp_network_manager_ptr.get();
  EmailVerificationRequest email_verification_request(
      std::move(mock_network_manager_ptr),
      std::move(mock_idp_network_manager_ptr), std::move(mock_dns_request_ptr),
      static_cast<RenderFrameHostImpl&>(*rfh));

  const std::string kEmail = "test@example.com";
  const std::string kNonce = "test_nonce";
  const GURL kIssuerUrl = GURL("https://issuer.example.com");
  const GURL kIssuanceEndpoint = GURL("https://issuer.example.com/token");
  const GURL kJwksUri = GURL("https://issuer.example.com/jwks");

  base::DictValue jwks;
  base::ListValue keys;
  auto jwk = sdjwt::ExportPublicKey(issuer_key);
  ASSERT_TRUE(jwk);
  base::DictValue key_dict = jwk->ToDict();
  key_dict.Set("kid", "test_kid");
  keys.Append(std::move(key_dict));
  jwks.Set("keys", std::move(keys));

  EXPECT_CALL(*mock_dns_request,
              SendRequest("_email-verification.example.com", _))
      .WillOnce(WithArgs<1>([&](DnsRequest::DnsRequestCallback callback) {
        std::move(callback).Run(
            std::vector<std::string>{"iss=issuer.example.com"});
      }));

  EXPECT_CALL(*mock_network_manager, FetchWellKnown(kIssuerUrl, _))
      .WillOnce(WithArgs<1>(
          [&](EmailVerifierNetworkRequestManager::FetchWellKnownCallback
                  callback) {
            EmailVerifierNetworkRequestManager::WellKnown well_known;
            well_known.issuance_endpoint = kIssuanceEndpoint;
            well_known.jwks_uri = kJwksUri;
            well_known.signing_alg_values_supported =
                signing_alg_values_supported;
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    well_known);
          }));

  EXPECT_CALL(*mock_network_manager,
              DownloadAndParseUncredentialedUrl(kJwksUri, _))
      .WillRepeatedly(WithArgs<1>([&](ParseJsonCallback callback) {
        std::move(callback).Run({ParseStatus::kSuccess}, jwks.Clone());
      }));

  const GURL kAccountsEndpoint = GURL("https://issuer.example.com/accounts");

  EXPECT_CALL(*mock_idp_network_manager, FetchWellKnown(kIssuerUrl, _, _, _))
      .WillOnce(WithArgs<3>(
          [&](IdpNetworkRequestManager::FetchWellKnownCallback callback) {
            IdpNetworkRequestManager::WellKnown well_known;
            well_known.accounts = kAccountsEndpoint;
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    well_known);
          }));

  EXPECT_CALL(*mock_idp_network_manager,
              SendAccountsRequest(_, kAccountsEndpoint, _))
      .WillOnce(WithArgs<2>(
          [&](IdpNetworkRequestManager::AccountsRequestCallback callback) {
            IdpNetworkRequestManager::AccountsResponse response;
            auto account = base::MakeRefCounted<IdentityRequestAccount>(
                "id", "email", "name", kEmail, "name", "given_name", GURL(),
                "phone", "username", std::vector<std::string>(),
                std::vector<std::string>(), std::vector<std::string>(),
                std::vector<std::string>());
            response.accounts.push_back(account);
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    std::move(response));
            return true;
          }));

  EXPECT_CALL(*mock_network_manager,
              SendTokenRequest(kIssuanceEndpoint, _, _, _))
      .WillRepeatedly(
          [&](const GURL& url, const std::string& post_data,
              const net::HttpRequestHeaders& extra_headers,
              EmailVerifierNetworkRequestManager::TokenRequestCallback
                  callback) {
            std::optional<sdjwt::Jwk> verified_public_key;
            // Whatever the issuer advertised, the browser conveys the
            // fully-specified identifier in `Signature-Key`.
            ASSERT_NO_FATAL_FAILURE(VerifyMessageSignature(
                extra_headers, "issuer.example.com", "/token",
                expected_signature_key_alg, post_data, &verified_public_key));
            ASSERT_TRUE(verified_public_key);

            sdjwt::SdJwt token;
            sdjwt::Header h(evt_alg, "evt+jwt", "test_kid");
            sdjwt::Payload p;
            p.iss = url::Origin::Create(kIssuerUrl).Serialize();
            p.email = kEmail;
            p.email_verified = true;
            p.iat = base::Time::Now();
            // The issuer echoes back the key the browser conveyed, `alg`
            // included.
            p.cnf = sdjwt::ConfirmationKey(std::move(*verified_public_key));

            auto signer = sdjwt::CreateJwtSigner(issuer_key);
            sdjwt::Jwt issued_jwt;
            issued_jwt.header = *(h.ToJson());
            issued_jwt.payload = *(p.ToJson());
            EXPECT_TRUE(issued_jwt.Sign(std::move(signer)));
            token.jwt = issued_jwt;

            EmailVerifierNetworkRequestManager::TokenResult result;
            result.token = base::Value(token.Serialize());
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    std::move(result));
          });

  base::test::TestFuture<std::optional<EmailVerifier::Result>,
                         blink::mojom::EmailVerificationRequestResult,
                         base::TimeDelta>
      is_verifiable;
  base::test::TestFuture<void> on_dns_resolved;
  email_verification_request.CheckIfVerifiable(
      kEmail, std::move(accepted_algs), kDefaultBrandIconSize,
      on_dns_resolved.GetCallback(), is_verifiable.GetCallback());
  auto issuer = is_verifiable.Get<0>();
  ASSERT_TRUE(issuer.has_value());
  EXPECT_EQ(issuer->signing_alg, expected_signature_key_alg);

  base::test::TestFuture<std::optional<std::string>,
                         blink::mojom::EmailVerificationRequestResult,
                         base::TimeDelta>
      future;
  email_verification_request.Verify(*issuer, kNonce, future.GetCallback());
  *out_status = future.Get<1>();

  std::optional<std::string> result = future.Get<0>();
  if (!result) {
    return;
  }

  auto sd_jwt_kb = sdjwt::SdJwtKb::Parse(*result);
  ASSERT_TRUE(sd_jwt_kb);
  auto kb_jwt_json = sdjwt::Jwt::Parse(sd_jwt_kb->kb_jwt.Serialize().value());
  ASSERT_TRUE(kb_jwt_json);
  auto kb_jwt = sdjwt::Jwt::From(*kb_jwt_json);
  ASSERT_TRUE(kb_jwt);
  auto kb_header = sdjwt::Header::From(*base::JSONReader::ReadDict(
      kb_jwt->header.value(), base::JSON_PARSE_CHROMIUM_EXTENSIONS));
  ASSERT_TRUE(kb_header);
  *out_kb_jwt_alg = std::string(kb_header->GetAlg());
}

TEST_F(EmailVerificationRequestTest, SuccessfulVerification) {
  base::HistogramTester histogram_tester;
  NavigateAndCommit(GURL("https://rp.example.com"));

  auto mock_dns_request_ptr = std::make_unique<NiceMock<MockDnsRequest>>();
  NiceMock<MockDnsRequest>* mock_dns_request = mock_dns_request_ptr.get();
  auto mock_network_manager_ptr =
      std::make_unique<NiceMock<MockEmailVerifierNetworkRequestManager>>();
  NiceMock<MockEmailVerifierNetworkRequestManager>* mock_network_manager =
      mock_network_manager_ptr.get();
  auto mock_idp_network_manager_ptr =
      std::make_unique<NiceMock<MockIdpNetworkRequestManager>>();
  NiceMock<MockIdpNetworkRequestManager>* mock_idp_network_manager_ =
      mock_idp_network_manager_ptr.get();
  EmailVerificationRequest email_verification_request_(
      std::move(mock_network_manager_ptr),
      std::move(mock_idp_network_manager_ptr), std::move(mock_dns_request_ptr),
      static_cast<RenderFrameHostImpl&>(*main_rfh()));

  const std::string kEmail = "test@example.com";
  const std::string kNonce = "test_nonce";
  const GURL kIssuerUrl = GURL("https://issuer.example.com");
  const GURL kIssuanceEndpoint = GURL("https://issuer.example.com/token");
  const GURL kJwksUri = GURL("https://issuer.example.com/jwks");

  // Generate issuer key pair for signing and verification.
  auto issuer_key = crypto::keypair::PrivateKey::GenerateEd25519();

  // Construct JWKS.
  base::DictValue jwks;
  base::ListValue keys;
  auto jwk = sdjwt::ExportPublicKey(issuer_key);
  ASSERT_TRUE(jwk);
  base::DictValue key_dict = jwk->ToDict();
  key_dict.Set("kid", "test_kid");

  keys.Append(std::move(key_dict));
  jwks.Set("keys", std::move(keys));

  EXPECT_CALL(*mock_dns_request,
              SendRequest("_email-verification.example.com", _))
      .WillOnce(WithArgs<1>([&](DnsRequest::DnsRequestCallback callback) {
        std::move(callback).Run(
            std::vector<std::string>{"iss=issuer.example.com"});
      }));

  EXPECT_CALL(*mock_network_manager, FetchWellKnown(kIssuerUrl, _))
      .WillOnce(WithArgs<1>(
          [&](EmailVerifierNetworkRequestManager::FetchWellKnownCallback
                  callback) {
            EmailVerifierNetworkRequestManager::WellKnown well_known;
            well_known.issuance_endpoint = kIssuanceEndpoint;
            well_known.jwks_uri = kJwksUri;
            well_known.signing_alg_values_supported.push_back("EdDSA");
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    well_known);
          }));

  EXPECT_CALL(*mock_network_manager,
              DownloadAndParseUncredentialedUrl(kJwksUri, _))
      .WillOnce(WithArgs<1>([&](ParseJsonCallback callback) {
        std::move(callback).Run({ParseStatus::kSuccess}, std::move(jwks));
      }));

  const GURL kAccountsEndpoint = GURL("https://issuer.example.com/accounts");

  EXPECT_CALL(*mock_idp_network_manager_, FetchWellKnown(kIssuerUrl, _, _, _))
      .WillOnce(WithArgs<3>(
          [&](IdpNetworkRequestManager::FetchWellKnownCallback callback) {
            IdpNetworkRequestManager::WellKnown well_known;
            well_known.accounts = kAccountsEndpoint;
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    well_known);
          }));

  EXPECT_CALL(*mock_idp_network_manager_,
              SendAccountsRequest(_, kAccountsEndpoint, _))
      .WillOnce(WithArgs<2>(
          [&](IdpNetworkRequestManager::AccountsRequestCallback callback) {
            IdpNetworkRequestManager::AccountsResponse response;
            auto account = base::MakeRefCounted<IdentityRequestAccount>(
                "id", "email", "name", kEmail, "name", "given_name", GURL(),
                "phone", "username", std::vector<std::string>(),
                std::vector<std::string>(), std::vector<std::string>(),
                std::vector<std::string>());
            response.accounts.push_back(account);
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    std::move(response));
            return true;
          }));

  EXPECT_CALL(*mock_network_manager,
              SendTokenRequest(kIssuanceEndpoint, _, _, _))
      .WillOnce([&](const GURL& url, const std::string& post_data,
                    const net::HttpRequestHeaders& extra_headers,
                    EmailVerifierNetworkRequestManager::TokenRequestCallback
                        callback) {
        auto post_dict = base::JSONReader::ReadDict(
            post_data, base::JSON_PARSE_CHROMIUM_EXTENSIONS);
        ASSERT_TRUE(post_dict);
        EXPECT_FALSE(post_dict->FindString("request_token"));
        const std::string* email = post_dict->FindString("email");
        ASSERT_TRUE(email);
        EXPECT_EQ(*email, kEmail);

        std::optional<sdjwt::Jwk> verified_public_key;
        ASSERT_NO_FATAL_FAILURE(VerifyMessageSignature(
            extra_headers, "issuer.example.com", "/token", "Ed25519", post_data,
            &verified_public_key));
        ASSERT_TRUE(verified_public_key);

        sdjwt::SdJwt token;
        sdjwt::Header h("EdDSA", "evt+jwt", "test_kid");
        sdjwt::Payload p;
        p.iss = url::Origin::Create(kIssuerUrl).Serialize();
        p.email = kEmail;
        p.email_verified = true;
        p.iat = base::Time::Now();
        p.cnf = sdjwt::ConfirmationKey(std::move(*verified_public_key));

        auto key = crypto::keypair::PrivateKey::GenerateEd25519();
        auto signer = sdjwt::CreateJwtSigner(issuer_key);

        sdjwt::Jwt issued_jwt;
        issued_jwt.header = *(h.ToJson());
        issued_jwt.payload = *(p.ToJson());
        EXPECT_TRUE(issued_jwt.Sign(std::move(signer)));

        token.jwt = issued_jwt;

        EmailVerifierNetworkRequestManager::TokenResult result;
        result.token = base::Value(token.Serialize());
        std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                std::move(result));
      });

  base::test::TestFuture<std::optional<EmailVerifier::Result>,
                         blink::mojom::EmailVerificationRequestResult,
                         base::TimeDelta>
      is_verifiable;
  base::test::TestFuture<void> on_dns_resolved;
  std::string nonce = kNonce;
  base::Time before = base::Time::Now();
  email_verification_request_.CheckIfVerifiable(
      kEmail, std::nullopt, kDefaultBrandIconSize,
      on_dns_resolved.GetCallback(), is_verifiable.GetCallback());
  EXPECT_TRUE(on_dns_resolved.IsReady());
  auto issuer = is_verifiable.Get<0>();
  ASSERT_TRUE(issuer.has_value());

  base::test::TestFuture<std::optional<std::string>,
                         blink::mojom::EmailVerificationRequestResult,
                         base::TimeDelta>
      future;
  email_verification_request_.Verify(*issuer, nonce, future.GetCallback());
  std::optional<std::string> result = future.Get<0>();
  base::Time after = base::Time::Now();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(issuer->issuer_origin,
            url::Origin::Create(GURL("https://issuer.example.com")));

  auto sd_jwt_kb = sdjwt::SdJwtKb::Parse(*result);
  ASSERT_TRUE(sd_jwt_kb);

  auto kb_jwt_json = sdjwt::Jwt::Parse(sd_jwt_kb->kb_jwt.Serialize().value());
  ASSERT_TRUE(kb_jwt_json);
  auto kb_jwt = sdjwt::Jwt::From(*kb_jwt_json);
  ASSERT_TRUE(kb_jwt);
  auto kb_payload = sdjwt::Payload::From(*base::JSONReader::ReadDict(
      kb_jwt->payload.value(), base::JSON_PARSE_CHROMIUM_EXTENSIONS));
  ASSERT_TRUE(kb_payload);
  ASSERT_EQ(kb_payload->aud, main_rfh()->GetLastCommittedOrigin().Serialize());
  ASSERT_EQ(kb_payload->nonce, kNonce);
  ASSERT_TRUE(kb_payload->iat);
  base::Time iat_time = kb_payload->iat.value();
  // The `iat` is seconds since the epoch, so there is a loss of precision.
  // We check that `iat` is between `before` and `after`, allowing for a
  // tolerance of 1 second for the loss of precision.
  EXPECT_GE(iat_time, before - base::Seconds(1));
  EXPECT_LE(iat_time, after + base::Seconds(1));

  std::array<uint8_t, crypto::hash::kSha256Size> sd_jwt_sha256 =
      crypto::hash::Sha256(sd_jwt_kb->sd_jwt.Serialize());
  std::string sd_hash_expected = base::Base64UrlEncode(
      sd_jwt_sha256, base::Base64UrlEncodePolicy::OMIT_PADDING);
  ASSERT_EQ(kb_payload->sd_hash.value(), sd_hash_expected);
  histogram_tester.ExpectUniqueSample("Blink.Evp.Status.IsVerifiable",
                                      EmailVerificationRequestResult::kSuccess,
                                      1);
  histogram_tester.ExpectUniqueSample(
      "Blink.Evp.Status.Verify", EmailVerificationRequestResult::kSuccess, 1);
  EXPECT_EQ(0, static_cast<TestRenderFrameHost*>(main_rfh())
                   ->GetEmailVerificationRequestIssueCount(std::nullopt));
}

// The browser has to pick an Ed25519 key whichever spelling the issuer
// advertises. Before this was fixed only "EdDSA" matched, so a conformant
// issuer advertising "Ed25519" got no key at all and every verification failed.
TEST_F(EmailVerificationRequestTest, Ed25519AlgorithmSelection) {
  const struct {
    const char* name;
    std::vector<std::string> advertised;
    std::string evt_alg;
  } kCases[] = {
      {"fully-specified", {"Ed25519"}, "Ed25519"},
      // Issuers that have not migrated yet advertise and sign with "EdDSA".
      {"polymorphic", {"EdDSA"}, "EdDSA"},
  };

  for (const auto& test_case : kCases) {
    SCOPED_TRACE(test_case.name);
    // Sentinel: the failure this test guards against.
    auto status =
        EmailVerificationRequestResult::kWellKnownUnsupportedSigningAlgorithm;
    std::string kb_jwt_alg;
    ASSERT_NO_FATAL_FAILURE(RunEd25519Verification(
        test_case.advertised, test_case.evt_alg, &status, &kb_jwt_alg));
    EXPECT_EQ(status, EmailVerificationRequestResult::kSuccess);
    // The browser never emits the deprecated identifier, even when the issuer
    // does.
    EXPECT_EQ(kb_jwt_alg, "Ed25519");
  }
}

TEST_F(EmailVerificationRequestTest, MldsaAlgorithmSelection) {
  const struct {
    const char* alg;
    crypto::keypair::PrivateKey (*generate)();
  } kCases[] = {
      {"ML-DSA-44", &crypto::keypair::PrivateKey::GenerateMldsa44},
      {"ML-DSA-65", &crypto::keypair::PrivateKey::GenerateMldsa65},
      {"ML-DSA-87", &crypto::keypair::PrivateKey::GenerateMldsa87},
  };

  for (const auto& test_case : kCases) {
    SCOPED_TRACE(test_case.alg);
    auto status =
        EmailVerificationRequestResult::kWellKnownUnsupportedSigningAlgorithm;
    std::string kb_jwt_alg;
    ASSERT_NO_FATAL_FAILURE(RunVerificationWithKey(
        test_case.generate(), {test_case.alg}, test_case.alg, test_case.alg,
        &status, &kb_jwt_alg));
    EXPECT_EQ(status, EmailVerificationRequestResult::kSuccess);
    EXPECT_EQ(kb_jwt_alg, test_case.alg);
  }
}

// When an issuer advertises multiple algorithms, the browser selects according
// to its own preference order (ML-DSA-44 > ML-DSA-65 > ML-DSA-87 > RS256 >
// ES256 > Ed25519) regardless of the order advertised by the issuer, ignoring
// unsupported entries.
TEST_F(EmailVerificationRequestTest, AlgorithmPreferenceOrder) {
  const struct {
    const char* name;
    std::vector<std::string> advertised;
    const char* expected_alg;
    crypto::keypair::PrivateKey (*generate_issuer_key)();
  } kCases[] = {
      {"prefers post-quantum ML-DSA-44 over classical algorithms",
       {"RS256", "ES256", "Ed25519", "ML-DSA-44"},
       "ML-DSA-44",
       &crypto::keypair::PrivateKey::GenerateMldsa44},
      {"prefers ML-DSA-44 over ML-DSA-65 and ML-DSA-87",
       {"Ed25519", "ML-DSA-87", "ML-DSA-65", "ML-DSA-44"},
       "ML-DSA-44",
       &crypto::keypair::PrivateKey::GenerateMldsa44},
      {"prefers ML-DSA-65 over ML-DSA-87 and classical algorithms",
       {"RS256", "ML-DSA-87", "ML-DSA-65"},
       "ML-DSA-65",
       &crypto::keypair::PrivateKey::GenerateMldsa65},
      {"prefers ML-DSA-87 over classical algorithms",
       {"RS256", "Ed25519", "ML-DSA-87"},
       "ML-DSA-87",
       &crypto::keypair::PrivateKey::GenerateMldsa87},
      {"prefers RS256 over ES256 and Ed25519",
       {"Ed25519", "ES256", "RS256"},
       "RS256",
       &crypto::keypair::PrivateKey::GenerateRsa2048},
      {"prefers RS256 over legacy EdDSA",
       {"EdDSA", "RS256"},
       "RS256",
       &crypto::keypair::PrivateKey::GenerateRsa2048},
      {"prefers ES256 over Ed25519 when Ed25519 is listed first",
       {"Ed25519", "ES256"},
       "ES256",
       &crypto::keypair::PrivateKey::GenerateEcP256},
      {"prefers ES256 over Ed25519 when ES256 is listed first",
       {"ES256", "Ed25519"},
       "ES256",
       &crypto::keypair::PrivateKey::GenerateEcP256},
      {"ignores unsupported algorithms before supported ones",
       {"HS256", "none", "Ed25519"},
       "Ed25519",
       &crypto::keypair::PrivateKey::GenerateEd25519},
      {"falls back to Ed25519 via legacy EdDSA when nothing higher is offered",
       {"HS256", "EdDSA"},
       "Ed25519",
       &crypto::keypair::PrivateKey::GenerateEd25519},
  };

  for (const auto& test_case : kCases) {
    SCOPED_TRACE(test_case.name);
    auto status =
        EmailVerificationRequestResult::kWellKnownUnsupportedSigningAlgorithm;
    std::string kb_jwt_alg;
    ASSERT_NO_FATAL_FAILURE(RunVerificationWithKey(
        test_case.generate_issuer_key(), test_case.advertised,
        test_case.expected_alg, test_case.expected_alg, &status, &kb_jwt_alg));
    EXPECT_EQ(status, EmailVerificationRequestResult::kSuccess);
    EXPECT_EQ(kb_jwt_alg, test_case.expected_alg);
  }
}

// When the relying party specifies `relying_party_accepted_algs` and the issuer
// specifies `signing_alg_values_supported`, the browser negotiates the 3-way
// intersection (browser ∩ issuer ∩ RP) using the browser's preference order
// (ML-DSA-44 > ML-DSA-65 > ML-DSA-87 > RS256 > ES256 > Ed25519).
// Disjoint/incompatible negotiations are covered separately in
// `AcceptedAlgsRejectedPrePrompt`.
TEST_F(EmailVerificationRequestTest, AcceptedAlgsNegotiation) {
  const struct {
    const char* name;
    std::vector<std::string> issuer_algs;
    std::optional<std::vector<std::string>> rp_algs;
    const char* expected_alg;
    crypto::keypair::PrivateKey (*generate_issuer_key)();
  } kCases[] = {
      {"status quo: issuer advertises Ed25519 and RP omits accepted algs",
       {"Ed25519"},
       std::nullopt,
       "Ed25519",
       &crypto::keypair::PrivateKey::GenerateEd25519},
      {"target state: issuer and RP both specify ML-DSA-44",
       {"ML-DSA-44"},
       std::vector<std::string>{"ML-DSA-44"},
       "ML-DSA-44",
       &crypto::keypair::PrivateKey::GenerateMldsa44},
      {"RP restricts issuer away from ML-DSA to RS256",
       {"ML-DSA-44", "ML-DSA-65", "RS256", "ES256", "Ed25519"},
       std::vector<std::string>{"RS256"},
       "RS256",
       &crypto::keypair::PrivateKey::GenerateRsa2048},
      {"browser preference order wins over RP listing order",
       {"ML-DSA-44", "RS256", "ES256", "Ed25519"},
       std::vector<std::string>{"Ed25519", "ES256"},
       "ES256",
       &crypto::keypair::PrivateKey::GenerateEcP256},
      {"Browser selects ML-DSA-65 over RS256 even when the RP listed RS256 "
       "first",
       {"ML-DSA-44", "ML-DSA-65", "RS256"},
       std::vector<std::string>{"RS256", "ML-DSA-65"},
       "ML-DSA-65",
       &crypto::keypair::PrivateKey::GenerateMldsa65},
      {"ignores unsupported algorithms in RP accepted algs alongside valid "
       "ones",
       {"RS256", "Ed25519"},
       std::vector<std::string>{"HS256", "none", "RS256"},
       "RS256",
       &crypto::keypair::PrivateKey::GenerateRsa2048},
      {"omitted RP accepted algs falls back to browser and issuer intersection",
       {"Ed25519", "ML-DSA-44"},
       std::nullopt,
       "ML-DSA-44",
       &crypto::keypair::PrivateKey::GenerateMldsa44},
  };

  for (const auto& test_case : kCases) {
    SCOPED_TRACE(test_case.name);
    auto status =
        EmailVerificationRequestResult::kWellKnownUnsupportedSigningAlgorithm;
    std::string kb_jwt_alg;
    ASSERT_NO_FATAL_FAILURE(RunVerificationWithKey(
        test_case.generate_issuer_key(), test_case.issuer_algs,
        test_case.expected_alg, test_case.expected_alg, &status, &kb_jwt_alg,
        test_case.rp_algs));
    EXPECT_EQ(status, EmailVerificationRequestResult::kSuccess);
    EXPECT_EQ(kb_jwt_alg, test_case.expected_alg);
  }
}

// Verifies that incompatible `relying_party_accepted_algs` values fail
// pre-prompt in CheckIfVerifiable() (and fast-fail before DNS/network when no
// algorithm is browser-supported, including deprecated "EdDSA").
TEST_F(EmailVerificationRequestTest, AcceptedAlgsRejectedPrePrompt) {
  NavigateAndCommit(GURL("https://rp.example.com"));
  const std::string kEmail = "test@example.com";
  const GURL kIssuerUrl = GURL("https://issuer.example.com");
  const GURL kIssuanceEndpoint = GURL("https://issuer.example.com/token");
  const GURL kAccountsEndpoint = GURL("https://issuer.example.com/accounts");

  // 1. Explicit empty list, browser-unsupported algorithms, and deprecated
  // "EdDSA" all fail fast before any DNS or well-known network request.
  for (const std::vector<std::string>& unsupported_rp_algs :
       {std::vector<std::string>{}, std::vector<std::string>{"HS256", "none"},
        std::vector<std::string>{"EdDSA"}}) {
    auto mock_dns = std::make_unique<NiceMock<MockDnsRequest>>();
    auto mock_net =
        std::make_unique<NiceMock<MockEmailVerifierNetworkRequestManager>>();
    auto mock_idp = std::make_unique<NiceMock<MockIdpNetworkRequestManager>>();

    EXPECT_CALL(*mock_dns, SendRequest).Times(0);
    EXPECT_CALL(*mock_net, FetchWellKnown).Times(0);
    EXPECT_CALL(*mock_net, SendTokenRequest).Times(0);

    EmailVerificationRequest request(
        std::move(mock_net), std::move(mock_idp), std::move(mock_dns),
        static_cast<RenderFrameHostImpl&>(*main_rfh()));

    base::test::TestFuture<std::optional<EmailVerifier::Result>,
                           EmailVerificationRequestResult, base::TimeDelta>
        is_verifiable;
    request.CheckIfVerifiable(kEmail, unsupported_rp_algs,
                              kDefaultBrandIconSize, base::DoNothing(),
                              is_verifiable.GetCallback());
    EXPECT_FALSE(is_verifiable.Get<0>().has_value());
    EXPECT_EQ(
        is_verifiable.Get<1>(),
        EmailVerificationRequestResult::kWellKnownUnsupportedSigningAlgorithm);
  }

  // 2. Disjoint issuer and RP algorithms (including legacy issuer "EdDSA" vs.
  // RP "Ed25519") fail pre-prompt in CheckIfVerifiable() once well-known
  // metadata is fetched.
  const struct {
    std::vector<std::string> issuer_algs;
    std::vector<std::string> rp_algs;
  } kDisjointCases[] = {
      {{"Ed25519", "ES256"}, {"ML-DSA-44", "RS256"}},
      {{"EdDSA"}, {"Ed25519"}},
  };
  for (const auto& test_case : kDisjointCases) {
    auto mock_dns = std::make_unique<NiceMock<MockDnsRequest>>();
    NiceMock<MockDnsRequest>* mock_dns_ptr = mock_dns.get();
    auto mock_net =
        std::make_unique<NiceMock<MockEmailVerifierNetworkRequestManager>>();
    NiceMock<MockEmailVerifierNetworkRequestManager>* mock_net_ptr =
        mock_net.get();
    auto mock_idp = std::make_unique<NiceMock<MockIdpNetworkRequestManager>>();
    NiceMock<MockIdpNetworkRequestManager>* mock_idp_ptr = mock_idp.get();

    EXPECT_CALL(*mock_dns_ptr,
                SendRequest("_email-verification.example.com", _))
        .WillOnce(WithArgs<1>([](DnsRequest::DnsRequestCallback cb) {
          std::move(cb).Run(std::vector<std::string>{"iss=issuer.example.com"});
        }));
    EXPECT_CALL(*mock_net_ptr, FetchWellKnown(kIssuerUrl, _))
        .WillOnce(WithArgs<1>(
            [&](EmailVerifierNetworkRequestManager::FetchWellKnownCallback cb) {
              EmailVerifierNetworkRequestManager::WellKnown well_known;
              well_known.issuance_endpoint = kIssuanceEndpoint;
              well_known.signing_alg_values_supported = test_case.issuer_algs;
              std::move(cb).Run(FetchStatus{ParseStatus::kSuccess}, well_known);
            }));
    EXPECT_CALL(*mock_idp_ptr, FetchWellKnown(kIssuerUrl, _, _, _))
        .WillOnce(WithArgs<3>(
            [&](IdpNetworkRequestManager::FetchWellKnownCallback cb) {
              IdpNetworkRequestManager::WellKnown well_known;
              well_known.accounts = kAccountsEndpoint;
              std::move(cb).Run(FetchStatus{ParseStatus::kSuccess}, well_known);
            }));
    EXPECT_CALL(*mock_idp_ptr, SendAccountsRequest(_, kAccountsEndpoint, _))
        .WillOnce(WithArgs<2>(
            [&](IdpNetworkRequestManager::AccountsRequestCallback cb) {
              IdpNetworkRequestManager::AccountsResponse response;
              response.accounts.push_back(
                  base::MakeRefCounted<IdentityRequestAccount>(
                      "id", "email", "name", kEmail, "name", "given_name",
                      GURL(), "phone", "username", std::vector<std::string>(),
                      std::vector<std::string>(), std::vector<std::string>(),
                      std::vector<std::string>()));
              std::move(cb).Run(FetchStatus{ParseStatus::kSuccess},
                                std::move(response));
              return true;
            }));
    EXPECT_CALL(*mock_net_ptr, SendTokenRequest).Times(0);

    EmailVerificationRequest request(
        std::move(mock_net), std::move(mock_idp), std::move(mock_dns),
        static_cast<RenderFrameHostImpl&>(*main_rfh()));

    base::test::TestFuture<std::optional<EmailVerifier::Result>,
                           EmailVerificationRequestResult, base::TimeDelta>
        is_verifiable;
    request.CheckIfVerifiable(kEmail, test_case.rp_algs, kDefaultBrandIconSize,
                              base::DoNothing(), is_verifiable.GetCallback());
    EXPECT_FALSE(is_verifiable.Get<0>().has_value());
    EXPECT_EQ(
        is_verifiable.Get<1>(),
        EmailVerificationRequestResult::kWellKnownUnsupportedSigningAlgorithm);
  }
}

// Verifies that the `Email-Verification-Accepted-Alg-Values` HTTP response
// header restricts algorithm negotiation on its own, supports repeated headers,
// and is overridden by caller-supplied `relying_party_accepted_algs` (e.g.
// `<meta>`) when present.
TEST_F(EmailVerificationRequestTest, AcceptedAlgsResponseHeaderNegotiation) {
  const struct {
    const char* name;
    std::vector<std::string> issuer_algs;
    std::vector<std::string> response_headers;
    std::optional<std::vector<std::string>> meta_algs;
    const char* expected_alg;
    crypto::keypair::PrivateKey (*generate_issuer_key)();
  } kCases[] = {
      {"HTTP header restricts issuer away from ML-DSA to RS256",
       {"ML-DSA-44", "ML-DSA-65", "RS256", "ES256"},
       {"RS256"},
       std::nullopt,
       "RS256",
       &crypto::keypair::PrivateKey::GenerateRsa2048},
      {"HTTP header selects ML-DSA-65 over RS256 regardless of listing order",
       {"ML-DSA-44", "ML-DSA-65", "RS256"},
       {"RS256, ML-DSA-65"},
       std::nullopt,
       "ML-DSA-65",
       &crypto::keypair::PrivateKey::GenerateMldsa65},
      {"repeated HTTP header lines are combined as a structured list",
       {"ML-DSA-44", "ML-DSA-65", "RS256"},
       {"RS256", "ML-DSA-65"},
       std::nullopt,
       "ML-DSA-65",
       &crypto::keypair::PrivateKey::GenerateMldsa65},
      {"HTTP header ignores unsupported tokens alongside valid ones",
       {"RS256", "Ed25519"},
       {"HS256, none, RS256"},
       std::nullopt,
       "RS256",
       &crypto::keypair::PrivateKey::GenerateRsa2048},
      {"meta overrides HTTP response header with narrower list",
       {"ML-DSA-44", "RS256", "ES256"},
       {"ML-DSA-44, RS256"},
       std::vector<std::string>{"RS256"},
       "RS256",
       &crypto::keypair::PrivateKey::GenerateRsa2048},
      {"meta overrides HTTP response header with disjoint list",
       {"ML-DSA-44", "RS256"},
       {"RS256"},
       std::vector<std::string>{"ML-DSA-44"},
       "ML-DSA-44",
       &crypto::keypair::PrivateKey::GenerateMldsa44},
      {"meta overrides empty HTTP response header",
       {"ML-DSA-44", "RS256"},
       {""},
       std::vector<std::string>{"ML-DSA-44"},
       "ML-DSA-44",
       &crypto::keypair::PrivateKey::GenerateMldsa44},
  };

  for (const auto& test_case : kCases) {
    SCOPED_TRACE(test_case.name);
    auto status =
        EmailVerificationRequestResult::kWellKnownUnsupportedSigningAlgorithm;
    std::string kb_jwt_alg;
    ASSERT_NO_FATAL_FAILURE(RunVerificationWithOptions(
        test_case.generate_issuer_key(), test_case.issuer_algs,
        test_case.expected_alg, test_case.expected_alg,
        VerificationOptions{
            .accepted_algs = test_case.meta_algs,
            .accepted_algs_response_headers = test_case.response_headers,
        },
        &status, &kb_jwt_alg));
    EXPECT_EQ(status, EmailVerificationRequestResult::kSuccess);
    EXPECT_EQ(kb_jwt_alg, test_case.expected_alg);
  }
}

// Verifies that empty, whitespace-only, unparsable, deprecated ("EdDSA"), or
// browser-unsupported `Email-Verification-Accepted-Alg-Values` HTTP response
// headers (and empty `<meta>` overriding a valid HTTP header) fail closed
// pre-prompt before DNS/network requests.
TEST_F(EmailVerificationRequestTest,
       AcceptedAlgsResponseHeaderRejectedPrePrompt) {
  const std::string kEmail = "test@example.com";

  const struct {
    const char* name;
    std::string header_value;
    std::optional<std::vector<std::string>> meta_algs;
  } kFastFailCases[] = {
      {"empty HTTP header fails closed", "", std::nullopt},
      {"whitespace-only HTTP header fails closed", "   ", std::nullopt},
      {"unparsable HTTP header fails closed", "invalid@@syntax", std::nullopt},
      {"deprecated EdDSA HTTP header fails fast", "EdDSA", std::nullopt},
      {"browser-unsupported HTTP header fails fast", "HS256, none",
       std::nullopt},
      {"empty meta overrides valid HTTP header and fails closed", "ML-DSA-44",
       std::vector<std::string>{}},
  };

  for (const auto& test_case : kFastFailCases) {
    SCOPED_TRACE(test_case.name);
    NavigateAndCommitWithAcceptedAlgsHeaders(GURL("https://rp.example.com"),
                                             {test_case.header_value});

    auto mock_dns = std::make_unique<NiceMock<MockDnsRequest>>();
    auto mock_net =
        std::make_unique<NiceMock<MockEmailVerifierNetworkRequestManager>>();
    auto mock_idp = std::make_unique<NiceMock<MockIdpNetworkRequestManager>>();

    EXPECT_CALL(*mock_dns, SendRequest).Times(0);
    EXPECT_CALL(*mock_net, FetchWellKnown).Times(0);
    EXPECT_CALL(*mock_net, SendTokenRequest).Times(0);

    EmailVerificationRequest request(
        std::move(mock_net), std::move(mock_idp), std::move(mock_dns),
        static_cast<RenderFrameHostImpl&>(*main_rfh()));

    base::test::TestFuture<std::optional<EmailVerifier::Result>,
                           EmailVerificationRequestResult, base::TimeDelta>
        is_verifiable;
    request.CheckIfVerifiable(kEmail, test_case.meta_algs,
                              kDefaultBrandIconSize, base::DoNothing(),
                              is_verifiable.GetCallback());
    EXPECT_FALSE(is_verifiable.Get<0>().has_value());
    EXPECT_EQ(
        is_verifiable.Get<1>(),
        EmailVerificationRequestResult::kWellKnownUnsupportedSigningAlgorithm);
  }
}

// Verifies that a same-origin iframe uses its own committed HTTP response
// header rather than the top-level document's header.
TEST_F(EmailVerificationRequestTest,
       AcceptedAlgsResponseHeaderInSameOriginIframe) {
  NavigateAndCommitWithAcceptedAlgsHeaders(GURL("https://rp.example.com"),
                                           {"ES256"});

  RenderFrameHost* child_rfh =
      RenderFrameHostTester::For(main_rfh())->AppendChild("same_origin_iframe");
  RenderFrameHost* committed_iframe = NavigateAndCommitWithAcceptedAlgsHeaders(
      GURL("https://rp.example.com/iframe.html"), {"RS256"}, child_rfh);
  ASSERT_TRUE(committed_iframe);

  auto status =
      EmailVerificationRequestResult::kWellKnownUnsupportedSigningAlgorithm;
  std::string kb_jwt_alg;
  ASSERT_NO_FATAL_FAILURE(RunVerificationWithOptions(
      crypto::keypair::PrivateKey::GenerateRsa2048(),
      {"ML-DSA-44", "RS256", "ES256"}, "RS256", "RS256",
      VerificationOptions{.target_rfh = committed_iframe}, &status,
      &kb_jwt_alg));
  EXPECT_EQ(status, EmailVerificationRequestResult::kSuccess);
  EXPECT_EQ(kb_jwt_alg, "RS256");
}

// Verifies that `Email-Verification-Accepted-Alg-Values` HTTP response headers
// are only read from frames served over HTTPS: non-HTTPS frames (`http:`) and
// local-scheme iframes (`about:blank`, `about:srcdoc`) do not apply or inherit
// an HTTP response header policy.
TEST_F(EmailVerificationRequestTest,
       AcceptedAlgsResponseHeaderRequiresHttpsFrame) {
  // Non-HTTPS top-level frame ignores its HTTP response header.
  {
    SCOPED_TRACE("http://rp.example.com");
    RenderFrameHost* http_rfh = NavigateAndCommitWithAcceptedAlgsHeaders(
        GURL("http://rp.example.com"), {"RS256"});
    ASSERT_TRUE(http_rfh);

    auto status =
        EmailVerificationRequestResult::kWellKnownUnsupportedSigningAlgorithm;
    std::string kb_jwt_alg;
    ASSERT_NO_FATAL_FAILURE(RunVerificationWithOptions(
        crypto::keypair::PrivateKey::GenerateMldsa44(), {"ML-DSA-44", "RS256"},
        "ML-DSA-44", "ML-DSA-44", VerificationOptions{.target_rfh = http_rfh},
        &status, &kb_jwt_alg));
    EXPECT_EQ(status, EmailVerificationRequestResult::kSuccess);
    EXPECT_EQ(kb_jwt_alg, "ML-DSA-44");
  }

  // Local-scheme iframes do not walk up to inherit their HTTPS parent's header.
  NavigateAndCommitWithAcceptedAlgsHeaders(GURL("https://rp.example.com"),
                                           {"RS256"});
  for (const char* local_url : {"about:blank", "about:srcdoc"}) {
    SCOPED_TRACE(local_url);
    RenderFrameHost* child_rfh =
        RenderFrameHostTester::For(main_rfh())->AppendChild("local_iframe");
    RenderFrameHost* committed_iframe =
        NavigationSimulator::NavigateAndCommitFromDocument(GURL(local_url),
                                                           child_rfh);
    ASSERT_TRUE(committed_iframe);

    auto status =
        EmailVerificationRequestResult::kWellKnownUnsupportedSigningAlgorithm;
    std::string kb_jwt_alg;
    ASSERT_NO_FATAL_FAILURE(RunVerificationWithOptions(
        crypto::keypair::PrivateKey::GenerateMldsa44(), {"ML-DSA-44", "RS256"},
        "ML-DSA-44", "ML-DSA-44",
        VerificationOptions{.target_rfh = committed_iframe}, &status,
        &kb_jwt_alg));
    EXPECT_EQ(status, EmailVerificationRequestResult::kSuccess);
    EXPECT_EQ(kb_jwt_alg, "ML-DSA-44");
  }
}

// The logo advertised by the issuer is downloaded and returned in the result.
TEST_F(EmailVerificationRequestTest, IssuerLogoIsDownloaded) {
  NavigateAndCommit(GURL("https://rp.example.com"));

  auto mock_dns_request_ptr = std::make_unique<NiceMock<MockDnsRequest>>();
  NiceMock<MockDnsRequest>* mock_dns_request = mock_dns_request_ptr.get();
  auto mock_network_manager_ptr =
      std::make_unique<NiceMock<MockEmailVerifierNetworkRequestManager>>();
  NiceMock<MockEmailVerifierNetworkRequestManager>* mock_network_manager =
      mock_network_manager_ptr.get();
  auto mock_idp_network_manager_ptr =
      std::make_unique<NiceMock<MockIdpNetworkRequestManager>>();
  NiceMock<MockIdpNetworkRequestManager>* mock_idp_network_manager =
      mock_idp_network_manager_ptr.get();
  EmailVerificationRequest email_verification_request(
      std::move(mock_network_manager_ptr),
      std::move(mock_idp_network_manager_ptr), std::move(mock_dns_request_ptr),
      static_cast<RenderFrameHostImpl&>(*main_rfh()));

  const std::string kEmail = "test@example.com";
  const GURL kIssuerUrl = GURL("https://issuer.example.com");
  const GURL kAccountsEndpoint = GURL("https://issuer.example.com/accounts");
  const GURL kLogoUrl = GURL("https://issuer.example.com/logo.png");
  SkBitmap bitmap;
  bitmap.allocN32Pixels(40, 40);
  bitmap.eraseColor(SK_ColorRED);
  const gfx::Image kLogo = gfx::Image::CreateFrom1xBitmap(bitmap);

  EXPECT_CALL(*mock_dns_request,
              SendRequest("_email-verification.example.com", _))
      .WillOnce(WithArgs<1>([&](DnsRequest::DnsRequestCallback callback) {
        std::move(callback).Run(
            std::vector<std::string>{"iss=issuer.example.com"});
      }));

  EXPECT_CALL(*mock_network_manager, FetchWellKnown(kIssuerUrl, _))
      .WillOnce(WithArgs<1>(
          [&](EmailVerifierNetworkRequestManager::FetchWellKnownCallback
                  callback) {
            EmailVerifierNetworkRequestManager::WellKnown well_known;
            well_known.issuance_endpoint =
                GURL("https://issuer.example.com/token");
            well_known.jwks_uri = GURL("https://issuer.example.com/jwks");
            well_known.signing_alg_values_supported.push_back("EdDSA");
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    well_known);
          }));

  EXPECT_CALL(*mock_idp_network_manager, FetchWellKnown(kIssuerUrl, 96, 32, _))
      .WillOnce(WithArgs<3>(
          [&](IdpNetworkRequestManager::FetchWellKnownCallback callback) {
            IdpNetworkRequestManager::WellKnown well_known;
            well_known.accounts = kAccountsEndpoint;
            well_known.brand_icon_url = kLogoUrl;
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    well_known);
          }));

  EXPECT_CALL(*mock_idp_network_manager,
              SendAccountsRequest(_, kAccountsEndpoint, _))
      .WillOnce(WithArgs<2>(
          [&](IdpNetworkRequestManager::AccountsRequestCallback callback) {
            IdpNetworkRequestManager::AccountsResponse response;
            auto account = base::MakeRefCounted<IdentityRequestAccount>(
                "id", "email", "name", kEmail, "name", "given_name", GURL(),
                "phone", "username", std::vector<std::string>(),
                std::vector<std::string>(), std::vector<std::string>(),
                std::vector<std::string>());
            response.accounts.push_back(account);
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    std::move(response));
            return true;
          }));

  EXPECT_CALL(*mock_idp_network_manager, DownloadAndDecodeImage(kLogoUrl, _))
      .WillOnce(
          WithArgs<1>([&](IdpNetworkRequestManager::ImageCallback callback) {
            std::move(callback).Run(kLogo);
          }));

  base::test::TestFuture<std::optional<EmailVerifier::Result>,
                         blink::mojom::EmailVerificationRequestResult,
                         base::TimeDelta>
      future;
  email_verification_request.CheckIfVerifiable(
      kEmail, std::nullopt, EmailVerifier::BrandIconSize{96, 32},
      base::DoNothing(), future.GetCallback());
  EXPECT_EQ(future.Get<1>(), EmailVerificationRequestResult::kSuccess);
  std::optional<EmailVerifier::Result> result = future.Get<0>();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->brand_icon, kLogo);
  EXPECT_EQ(result->brand_icon_url, kLogoUrl);
}

// A logo that fails to download or decode does not fail the request.
TEST_F(EmailVerificationRequestTest, IssuerLogoDownloadFailureIsIgnored) {
  NavigateAndCommit(GURL("https://rp.example.com"));

  auto mock_dns_request_ptr = std::make_unique<NiceMock<MockDnsRequest>>();
  NiceMock<MockDnsRequest>* mock_dns_request = mock_dns_request_ptr.get();
  auto mock_network_manager_ptr =
      std::make_unique<NiceMock<MockEmailVerifierNetworkRequestManager>>();
  NiceMock<MockEmailVerifierNetworkRequestManager>* mock_network_manager =
      mock_network_manager_ptr.get();
  auto mock_idp_network_manager_ptr =
      std::make_unique<NiceMock<MockIdpNetworkRequestManager>>();
  NiceMock<MockIdpNetworkRequestManager>* mock_idp_network_manager =
      mock_idp_network_manager_ptr.get();
  EmailVerificationRequest email_verification_request(
      std::move(mock_network_manager_ptr),
      std::move(mock_idp_network_manager_ptr), std::move(mock_dns_request_ptr),
      static_cast<RenderFrameHostImpl&>(*main_rfh()));

  const std::string kEmail = "test@example.com";
  const GURL kIssuerUrl = GURL("https://issuer.example.com");
  const GURL kAccountsEndpoint = GURL("https://issuer.example.com/accounts");
  const GURL kLogoUrl = GURL("https://issuer.example.com/logo.png");

  EXPECT_CALL(*mock_dns_request,
              SendRequest("_email-verification.example.com", _))
      .WillOnce(WithArgs<1>([&](DnsRequest::DnsRequestCallback callback) {
        std::move(callback).Run(
            std::vector<std::string>{"iss=issuer.example.com"});
      }));

  EXPECT_CALL(*mock_network_manager, FetchWellKnown(kIssuerUrl, _))
      .WillOnce(WithArgs<1>(
          [&](EmailVerifierNetworkRequestManager::FetchWellKnownCallback
                  callback) {
            EmailVerifierNetworkRequestManager::WellKnown well_known;
            well_known.issuance_endpoint =
                GURL("https://issuer.example.com/token");
            well_known.jwks_uri = GURL("https://issuer.example.com/jwks");
            well_known.signing_alg_values_supported.push_back("EdDSA");
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    well_known);
          }));

  EXPECT_CALL(*mock_idp_network_manager, FetchWellKnown(kIssuerUrl, _, _, _))
      .WillOnce(WithArgs<3>(
          [&](IdpNetworkRequestManager::FetchWellKnownCallback callback) {
            IdpNetworkRequestManager::WellKnown well_known;
            well_known.accounts = kAccountsEndpoint;
            well_known.brand_icon_url = kLogoUrl;
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    well_known);
          }));

  EXPECT_CALL(*mock_idp_network_manager,
              SendAccountsRequest(_, kAccountsEndpoint, _))
      .WillOnce(WithArgs<2>(
          [&](IdpNetworkRequestManager::AccountsRequestCallback callback) {
            IdpNetworkRequestManager::AccountsResponse response;
            auto account = base::MakeRefCounted<IdentityRequestAccount>(
                "id", "email", "name", kEmail, "name", "given_name", GURL(),
                "phone", "username", std::vector<std::string>(),
                std::vector<std::string>(), std::vector<std::string>(),
                std::vector<std::string>());
            response.accounts.push_back(account);
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    std::move(response));
            return true;
          }));

  EXPECT_CALL(*mock_idp_network_manager, DownloadAndDecodeImage(kLogoUrl, _))
      .WillOnce(
          WithArgs<1>([&](IdpNetworkRequestManager::ImageCallback callback) {
            std::move(callback).Run(gfx::Image());
          }));

  base::test::TestFuture<std::optional<EmailVerifier::Result>,
                         blink::mojom::EmailVerificationRequestResult,
                         base::TimeDelta>
      future;
  email_verification_request.CheckIfVerifiable(
      kEmail, std::nullopt, kDefaultBrandIconSize, base::DoNothing(),
      future.GetCallback());
  EXPECT_EQ(future.Get<1>(), EmailVerificationRequestResult::kSuccess);
  std::optional<EmailVerifier::Result> result = future.Get<0>();
  ASSERT_TRUE(result.has_value());
  EXPECT_TRUE(result->brand_icon.IsEmpty());
  EXPECT_TRUE(result->brand_icon_url.is_empty());
}

// Without an advertised logo, nothing is downloaded.
TEST_F(EmailVerificationRequestTest, NoIssuerLogo) {
  NavigateAndCommit(GURL("https://rp.example.com"));

  auto mock_dns_request_ptr = std::make_unique<NiceMock<MockDnsRequest>>();
  NiceMock<MockDnsRequest>* mock_dns_request = mock_dns_request_ptr.get();
  auto mock_network_manager_ptr =
      std::make_unique<NiceMock<MockEmailVerifierNetworkRequestManager>>();
  NiceMock<MockEmailVerifierNetworkRequestManager>* mock_network_manager =
      mock_network_manager_ptr.get();
  auto mock_idp_network_manager_ptr =
      std::make_unique<NiceMock<MockIdpNetworkRequestManager>>();
  NiceMock<MockIdpNetworkRequestManager>* mock_idp_network_manager =
      mock_idp_network_manager_ptr.get();
  EmailVerificationRequest email_verification_request(
      std::move(mock_network_manager_ptr),
      std::move(mock_idp_network_manager_ptr), std::move(mock_dns_request_ptr),
      static_cast<RenderFrameHostImpl&>(*main_rfh()));

  const std::string kEmail = "test@example.com";
  const GURL kIssuerUrl = GURL("https://issuer.example.com");
  const GURL kAccountsEndpoint = GURL("https://issuer.example.com/accounts");

  EXPECT_CALL(*mock_dns_request,
              SendRequest("_email-verification.example.com", _))
      .WillOnce(WithArgs<1>([&](DnsRequest::DnsRequestCallback callback) {
        std::move(callback).Run(
            std::vector<std::string>{"iss=issuer.example.com"});
      }));

  EXPECT_CALL(*mock_network_manager, FetchWellKnown(kIssuerUrl, _))
      .WillOnce(WithArgs<1>(
          [&](EmailVerifierNetworkRequestManager::FetchWellKnownCallback
                  callback) {
            EmailVerifierNetworkRequestManager::WellKnown well_known;
            well_known.issuance_endpoint =
                GURL("https://issuer.example.com/token");
            well_known.jwks_uri = GURL("https://issuer.example.com/jwks");
            well_known.signing_alg_values_supported.push_back("EdDSA");
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    well_known);
          }));

  EXPECT_CALL(*mock_idp_network_manager, FetchWellKnown(kIssuerUrl, _, _, _))
      .WillOnce(WithArgs<3>(
          [&](IdpNetworkRequestManager::FetchWellKnownCallback callback) {
            IdpNetworkRequestManager::WellKnown well_known;
            well_known.accounts = kAccountsEndpoint;
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    well_known);
          }));

  EXPECT_CALL(*mock_idp_network_manager,
              SendAccountsRequest(_, kAccountsEndpoint, _))
      .WillOnce(WithArgs<2>(
          [&](IdpNetworkRequestManager::AccountsRequestCallback callback) {
            IdpNetworkRequestManager::AccountsResponse response;
            auto account = base::MakeRefCounted<IdentityRequestAccount>(
                "id", "email", "name", kEmail, "name", "given_name", GURL(),
                "phone", "username", std::vector<std::string>(),
                std::vector<std::string>(), std::vector<std::string>(),
                std::vector<std::string>());
            response.accounts.push_back(account);
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    std::move(response));
            return true;
          }));

  EXPECT_CALL(*mock_idp_network_manager, DownloadAndDecodeImage).Times(0);

  base::test::TestFuture<std::optional<EmailVerifier::Result>,
                         blink::mojom::EmailVerificationRequestResult,
                         base::TimeDelta>
      future;
  email_verification_request.CheckIfVerifiable(
      kEmail, std::nullopt, kDefaultBrandIconSize, base::DoNothing(),
      future.GetCallback());
  EXPECT_EQ(future.Get<1>(), EmailVerificationRequestResult::kSuccess);
  std::optional<EmailVerifier::Result> result = future.Get<0>();
  ASSERT_TRUE(result.has_value());
  EXPECT_TRUE(result->brand_icon.IsEmpty());
  EXPECT_TRUE(result->brand_icon_url.is_empty());
}

// The logo is fetched even when the email does not match any of the user's
// accounts at the issuer. The relying party can observe that the logo request
// was made (e.g. through Connection-Allowlist reports), so fetching it only on
// a match would reveal, before the user consents, that the user is signed in
// to the issuer with the email entered in the relying party's form.
TEST_F(EmailVerificationRequestTest, IssuerLogoIsFetchedIfEmailDoesNotMatch) {
  NavigateAndCommit(GURL("https://rp.example.com"));

  auto mock_dns_request_ptr = std::make_unique<NiceMock<MockDnsRequest>>();
  NiceMock<MockDnsRequest>* mock_dns_request = mock_dns_request_ptr.get();
  auto mock_network_manager_ptr =
      std::make_unique<NiceMock<MockEmailVerifierNetworkRequestManager>>();
  NiceMock<MockEmailVerifierNetworkRequestManager>* mock_network_manager =
      mock_network_manager_ptr.get();
  auto mock_idp_network_manager_ptr =
      std::make_unique<NiceMock<MockIdpNetworkRequestManager>>();
  NiceMock<MockIdpNetworkRequestManager>* mock_idp_network_manager =
      mock_idp_network_manager_ptr.get();
  EmailVerificationRequest email_verification_request(
      std::move(mock_network_manager_ptr),
      std::move(mock_idp_network_manager_ptr), std::move(mock_dns_request_ptr),
      static_cast<RenderFrameHostImpl&>(*main_rfh()));

  const std::string kEmail = "test@example.com";
  const GURL kIssuerUrl = GURL("https://issuer.example.com");
  const GURL kAccountsEndpoint = GURL("https://issuer.example.com/accounts");
  const GURL kLogoUrl = GURL("https://issuer.example.com/logo.png");

  EXPECT_CALL(*mock_dns_request,
              SendRequest("_email-verification.example.com", _))
      .WillOnce(WithArgs<1>([&](DnsRequest::DnsRequestCallback callback) {
        std::move(callback).Run(
            std::vector<std::string>{"iss=issuer.example.com"});
      }));

  EXPECT_CALL(*mock_network_manager, FetchWellKnown(kIssuerUrl, _))
      .WillOnce(WithArgs<1>(
          [&](EmailVerifierNetworkRequestManager::FetchWellKnownCallback
                  callback) {
            EmailVerifierNetworkRequestManager::WellKnown well_known;
            well_known.issuance_endpoint =
                GURL("https://issuer.example.com/token");
            well_known.jwks_uri = GURL("https://issuer.example.com/jwks");
            well_known.signing_alg_values_supported.push_back("EdDSA");
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    well_known);
          }));

  EXPECT_CALL(*mock_idp_network_manager, FetchWellKnown(kIssuerUrl, _, _, _))
      .WillOnce(WithArgs<3>(
          [&](IdpNetworkRequestManager::FetchWellKnownCallback callback) {
            IdpNetworkRequestManager::WellKnown well_known;
            well_known.accounts = kAccountsEndpoint;
            well_known.brand_icon_url = kLogoUrl;
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    well_known);
          }));

  // The user is signed in to the issuer with a different email.
  EXPECT_CALL(*mock_idp_network_manager,
              SendAccountsRequest(_, kAccountsEndpoint, _))
      .WillOnce(WithArgs<2>(
          [&](IdpNetworkRequestManager::AccountsRequestCallback callback) {
            IdpNetworkRequestManager::AccountsResponse response;
            auto account = base::MakeRefCounted<IdentityRequestAccount>(
                "id", "email", "name", "different@example.com", "name",
                "given_name", GURL(), "phone", "username",
                std::vector<std::string>(), std::vector<std::string>(),
                std::vector<std::string>(), std::vector<std::string>());
            response.accounts.push_back(account);
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    std::move(response));
            return true;
          }));

  // The logo is requested anyway.
  EXPECT_CALL(*mock_idp_network_manager, DownloadAndDecodeImage(kLogoUrl, _))
      .WillOnce(
          WithArgs<1>([&](IdpNetworkRequestManager::ImageCallback callback) {
            std::move(callback).Run(gfx::Image());
          }));

  base::test::TestFuture<std::optional<EmailVerifier::Result>,
                         blink::mojom::EmailVerificationRequestResult,
                         base::TimeDelta>
      future;
  email_verification_request.CheckIfVerifiable(
      kEmail, std::nullopt, kDefaultBrandIconSize, base::DoNothing(),
      future.GetCallback());
  // The email is not verifiable, so no result, and no logo, is returned.
  EXPECT_FALSE(future.Get<0>().has_value());
  EXPECT_EQ(future.Get<1>(), EmailVerificationRequestResult::kUserLoggedOut);
}

// When the issuer's login status is explicitly logged-out, neither
// .well-known/web-identity nor the issuer logo is fetched.
TEST_F(EmailVerificationRequestTest,
       LoggedOutStatusSkipsWebIdentityAndLogoFetch) {
  NavigateAndCommit(GURL("https://rp.example.com"));

  auto mock_dns_request_ptr = std::make_unique<NiceMock<MockDnsRequest>>();
  NiceMock<MockDnsRequest>* mock_dns_request = mock_dns_request_ptr.get();
  auto mock_network_manager_ptr =
      std::make_unique<NiceMock<MockEmailVerifierNetworkRequestManager>>();
  NiceMock<MockEmailVerifierNetworkRequestManager>* mock_network_manager =
      mock_network_manager_ptr.get();
  auto mock_idp_network_manager_ptr =
      std::make_unique<NiceMock<MockIdpNetworkRequestManager>>();
  NiceMock<MockIdpNetworkRequestManager>* mock_idp_network_manager =
      mock_idp_network_manager_ptr.get();
  EmailVerificationRequest email_verification_request(
      std::move(mock_network_manager_ptr),
      std::move(mock_idp_network_manager_ptr), std::move(mock_dns_request_ptr),
      static_cast<RenderFrameHostImpl&>(*main_rfh()));

  const std::string kEmail = "test@example.com";
  const GURL kIssuerUrl = GURL("https://issuer.example.com");

  EXPECT_CALL(mock_permission_delegate_,
              GetIdpSigninStatus(url::Origin::Create(kIssuerUrl)))
      .WillOnce(Return(false));

  EXPECT_CALL(*mock_dns_request,
              SendRequest("_email-verification.example.com", _))
      .WillOnce(WithArgs<1>([](DnsRequest::DnsRequestCallback callback) {
        std::move(callback).Run(
            std::vector<std::string>{"iss=issuer.example.com"});
      }));

  EXPECT_CALL(*mock_network_manager, FetchWellKnown(kIssuerUrl, _))
      .WillOnce(WithArgs<1>(
          [](EmailVerifierNetworkRequestManager::FetchWellKnownCallback
                 callback) {
            EmailVerifierNetworkRequestManager::WellKnown well_known;
            well_known.issuance_endpoint =
                GURL("https://issuer.example.com/token");
            well_known.jwks_uri = GURL("https://issuer.example.com/jwks");
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    well_known);
          }));

  EXPECT_CALL(*mock_idp_network_manager, FetchWellKnown).Times(0);
  EXPECT_CALL(*mock_idp_network_manager, DownloadAndDecodeImage).Times(0);

  base::test::TestFuture<std::optional<EmailVerifier::Result>,
                         blink::mojom::EmailVerificationRequestResult,
                         base::TimeDelta>
      future;
  email_verification_request.CheckIfVerifiable(
      kEmail, std::nullopt, kDefaultBrandIconSize, base::DoNothing(),
      future.GetCallback());
  EXPECT_FALSE(future.Get<0>().has_value());
  EXPECT_EQ(future.Get<1>(), EmailVerificationRequestResult::kUserLoggedOut);
}

// A .well-known/web-identity file missing accounts_endpoint fails without
// downloading the issuer logo.
TEST_F(EmailVerificationRequestTest,
       WebIdentityWellKnownMissingAccountsEndpointSkipsLogoFetch) {
  NavigateAndCommit(GURL("https://rp.example.com"));

  auto mock_dns_request_ptr = std::make_unique<NiceMock<MockDnsRequest>>();
  NiceMock<MockDnsRequest>* mock_dns_request = mock_dns_request_ptr.get();
  auto mock_network_manager_ptr =
      std::make_unique<NiceMock<MockEmailVerifierNetworkRequestManager>>();
  NiceMock<MockEmailVerifierNetworkRequestManager>* mock_network_manager =
      mock_network_manager_ptr.get();
  auto mock_idp_network_manager_ptr =
      std::make_unique<NiceMock<MockIdpNetworkRequestManager>>();
  NiceMock<MockIdpNetworkRequestManager>* mock_idp_network_manager =
      mock_idp_network_manager_ptr.get();
  EmailVerificationRequest email_verification_request(
      std::move(mock_network_manager_ptr),
      std::move(mock_idp_network_manager_ptr), std::move(mock_dns_request_ptr),
      static_cast<RenderFrameHostImpl&>(*main_rfh()));

  const std::string kEmail = "test@example.com";
  const GURL kIssuerUrl = GURL("https://issuer.example.com");

  EXPECT_CALL(*mock_dns_request,
              SendRequest("_email-verification.example.com", _))
      .WillOnce(WithArgs<1>([](DnsRequest::DnsRequestCallback callback) {
        std::move(callback).Run(
            std::vector<std::string>{"iss=issuer.example.com"});
      }));

  EXPECT_CALL(*mock_network_manager, FetchWellKnown(kIssuerUrl, _))
      .WillOnce(WithArgs<1>(
          [](EmailVerifierNetworkRequestManager::FetchWellKnownCallback
                 callback) {
            EmailVerifierNetworkRequestManager::WellKnown well_known;
            well_known.issuance_endpoint =
                GURL("https://issuer.example.com/token");
            well_known.jwks_uri = GURL("https://issuer.example.com/jwks");
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    well_known);
          }));

  EXPECT_CALL(*mock_idp_network_manager, FetchWellKnown(kIssuerUrl, _, _, _))
      .WillOnce(WithArgs<3>(
          [](IdpNetworkRequestManager::FetchWellKnownCallback callback) {
            IdpNetworkRequestManager::WellKnown well_known;
            well_known.brand_icon_url =
                GURL("https://issuer.example.com/logo.png");
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    well_known);
          }));

  EXPECT_CALL(*mock_idp_network_manager, DownloadAndDecodeImage).Times(0);
  EXPECT_CALL(*mock_idp_network_manager, SendAccountsRequest).Times(0);

  base::test::TestFuture<std::optional<EmailVerifier::Result>,
                         blink::mojom::EmailVerificationRequestResult,
                         base::TimeDelta>
      future;
  email_verification_request.CheckIfVerifiable(
      kEmail, std::nullopt, kDefaultBrandIconSize, base::DoNothing(),
      future.GetCallback());
  EXPECT_FALSE(future.Get<0>().has_value());
  EXPECT_EQ(future.Get<1>(),
            EmailVerificationRequestResult::kWellKnownMissingAccountsEndpoint);
}

// A .well-known/web-identity file with a cross-origin accounts_endpoint fails
// without downloading the issuer logo.
TEST_F(EmailVerificationRequestTest,
       WebIdentityWellKnownCrossOriginAccountsEndpointSkipsLogoFetch) {
  NavigateAndCommit(GURL("https://rp.example.com"));

  auto mock_dns_request_ptr = std::make_unique<NiceMock<MockDnsRequest>>();
  NiceMock<MockDnsRequest>* mock_dns_request = mock_dns_request_ptr.get();
  auto mock_network_manager_ptr =
      std::make_unique<NiceMock<MockEmailVerifierNetworkRequestManager>>();
  NiceMock<MockEmailVerifierNetworkRequestManager>* mock_network_manager =
      mock_network_manager_ptr.get();
  auto mock_idp_network_manager_ptr =
      std::make_unique<NiceMock<MockIdpNetworkRequestManager>>();
  NiceMock<MockIdpNetworkRequestManager>* mock_idp_network_manager =
      mock_idp_network_manager_ptr.get();
  EmailVerificationRequest email_verification_request(
      std::move(mock_network_manager_ptr),
      std::move(mock_idp_network_manager_ptr), std::move(mock_dns_request_ptr),
      static_cast<RenderFrameHostImpl&>(*main_rfh()));

  const std::string kEmail = "test@example.com";
  const GURL kIssuerUrl = GURL("https://issuer.example.com");

  EXPECT_CALL(*mock_dns_request,
              SendRequest("_email-verification.example.com", _))
      .WillOnce(WithArgs<1>([](DnsRequest::DnsRequestCallback callback) {
        std::move(callback).Run(
            std::vector<std::string>{"iss=issuer.example.com"});
      }));

  EXPECT_CALL(*mock_network_manager, FetchWellKnown(kIssuerUrl, _))
      .WillOnce(WithArgs<1>(
          [](EmailVerifierNetworkRequestManager::FetchWellKnownCallback
                 callback) {
            EmailVerifierNetworkRequestManager::WellKnown well_known;
            well_known.issuance_endpoint =
                GURL("https://issuer.example.com/token");
            well_known.jwks_uri = GURL("https://issuer.example.com/jwks");
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    well_known);
          }));

  EXPECT_CALL(*mock_idp_network_manager, FetchWellKnown(kIssuerUrl, _, _, _))
      .WillOnce(WithArgs<3>(
          [](IdpNetworkRequestManager::FetchWellKnownCallback callback) {
            IdpNetworkRequestManager::WellKnown well_known;
            well_known.accounts = GURL("https://other.example.com/accounts");
            well_known.brand_icon_url =
                GURL("https://issuer.example.com/logo.png");
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    well_known);
          }));

  EXPECT_CALL(*mock_idp_network_manager, DownloadAndDecodeImage).Times(0);
  EXPECT_CALL(*mock_idp_network_manager, SendAccountsRequest).Times(0);

  base::test::TestFuture<std::optional<EmailVerifier::Result>,
                         blink::mojom::EmailVerificationRequestResult,
                         base::TimeDelta>
      future;
  email_verification_request.CheckIfVerifiable(
      kEmail, std::nullopt, kDefaultBrandIconSize, base::DoNothing(),
      future.GetCallback());
  EXPECT_FALSE(future.Get<0>().has_value());
  EXPECT_EQ(
      future.Get<1>(),
      EmailVerificationRequestResult::kWellKnownAccountsEndpointCrossOrigin);
}

TEST_F(EmailVerificationRequestTest, CaseInsensitiveEmailMatch) {
  base::HistogramTester histogram_tester;
  NavigateAndCommit(GURL("https://rp.example.com"));

  auto mock_dns_request_ptr = std::make_unique<NiceMock<MockDnsRequest>>();
  NiceMock<MockDnsRequest>* mock_dns_request = mock_dns_request_ptr.get();
  auto mock_network_manager_ptr =
      std::make_unique<NiceMock<MockEmailVerifierNetworkRequestManager>>();
  NiceMock<MockEmailVerifierNetworkRequestManager>* mock_network_manager =
      mock_network_manager_ptr.get();
  auto mock_idp_network_manager_ptr =
      std::make_unique<NiceMock<MockIdpNetworkRequestManager>>();
  NiceMock<MockIdpNetworkRequestManager>* mock_idp_network_manager_ =
      mock_idp_network_manager_ptr.get();
  EmailVerificationRequest email_verification_request_(
      std::move(mock_network_manager_ptr),
      std::move(mock_idp_network_manager_ptr), std::move(mock_dns_request_ptr),
      *static_cast<RenderFrameHostImpl*>(main_rfh()));

  const std::string kEmail = "test@issuer.example.com";
  const std::string kEmailUpper = "TEST@ISSUER.EXAMPLE.COM";
  const std::string kNonce = "test_nonce";
  const GURL kIssuerUrl = GURL("https://issuer.example.com");
  const GURL kIssuanceEndpoint = GURL("https://issuer.example.com/token");
  // Generate issuer key pair for signing and verification.
  auto issuer_key = crypto::keypair::PrivateKey::GenerateRsa2048();

  // Construct JWKS.
  base::DictValue jwks;
  base::ListValue keys;
  auto jwk = sdjwt::ExportPublicKey(issuer_key);
  ASSERT_TRUE(jwk);
  base::DictValue key_dict = jwk->ToDict();
  key_dict.Set("kid", "test_kid");

  keys.Append(std::move(key_dict));
  jwks.Set("keys", std::move(keys));

  const GURL kJwksUri = GURL("https://issuer.example.com/jwks");

  EXPECT_CALL(*mock_network_manager,
              DownloadAndParseUncredentialedUrl(kJwksUri, _))
      .WillOnce(WithArgs<1>([&](ParseJsonCallback callback) {
        std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                std::move(jwks));
      }));
  EXPECT_CALL(*mock_dns_request,
              SendRequest("_email-verification.issuer.example.com", _))
      .WillOnce(WithArgs<1>([&](DnsRequest::DnsRequestCallback callback) {
        std::move(callback).Run(
            std::vector<std::string>{"iss=issuer.example.com"});
      }));

  EXPECT_CALL(*mock_network_manager, FetchWellKnown(kIssuerUrl, _))
      .WillOnce(WithArgs<1>(
          [&](EmailVerifierNetworkRequestManager::FetchWellKnownCallback
                  callback) {
            EmailVerifierNetworkRequestManager::WellKnown well_known;
            well_known.issuance_endpoint = kIssuanceEndpoint;
            well_known.jwks_uri = kJwksUri;
            well_known.signing_alg_values_supported.push_back("RS256");
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    well_known);
          }));

  const GURL kAccountsEndpoint = GURL("https://issuer.example.com/accounts");

  EXPECT_CALL(*mock_idp_network_manager_, FetchWellKnown(kIssuerUrl, _, _, _))
      .WillOnce(WithArgs<3>(
          [&](IdpNetworkRequestManager::FetchWellKnownCallback callback) {
            IdpNetworkRequestManager::WellKnown well_known;
            well_known.accounts = kAccountsEndpoint;
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    well_known);
          }));

  EXPECT_CALL(*mock_idp_network_manager_,
              SendAccountsRequest(_, kAccountsEndpoint, _))
      .WillOnce(WithArgs<2>(
          [&](IdpNetworkRequestManager::AccountsRequestCallback callback) {
            IdpNetworkRequestManager::AccountsResponse response;
            auto account = base::MakeRefCounted<IdentityRequestAccount>(
                "id", "email", "name", kEmailUpper, "name", "given_name",
                GURL(), "phone", "username", std::vector<std::string>(),
                std::vector<std::string>(), std::vector<std::string>(),
                std::vector<std::string>());
            response.accounts.push_back(account);
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    std::move(response));
            return true;
          }));

  EXPECT_CALL(*mock_network_manager,
              SendTokenRequest(kIssuanceEndpoint, _, _, _))
      .WillOnce([&](const GURL& url, const std::string& post_data,
                    const net::HttpRequestHeaders& extra_headers,
                    EmailVerifierNetworkRequestManager::TokenRequestCallback
                        callback) {
        auto post_dict = base::JSONReader::ReadDict(
            post_data, base::JSON_PARSE_CHROMIUM_EXTENSIONS);
        ASSERT_TRUE(post_dict);
        EXPECT_FALSE(post_dict->FindString("request_token"));
        const std::string* email = post_dict->FindString("email");
        ASSERT_TRUE(email);
        EXPECT_EQ(*email, kEmail);

        std::optional<sdjwt::Jwk> verified_public_key;
        ASSERT_NO_FATAL_FAILURE(VerifyMessageSignature(
            extra_headers, "issuer.example.com", "/token", "RS256", post_data,
            &verified_public_key));
        ASSERT_TRUE(verified_public_key);

        sdjwt::SdJwt token;
        sdjwt::Header h("RS256", "evt+jwt");
        sdjwt::Payload p;
        p.iss = url::Origin::Create(kIssuerUrl).Serialize();
        p.email = kEmail;
        p.iat = base::Time::Now();
        p.email_verified = true;
        p.cnf = sdjwt::ConfirmationKey(std::move(*verified_public_key));

        auto signer = sdjwt::CreateJwtSigner(issuer_key);

        sdjwt::Jwt issued_jwt;
        issued_jwt.header = *(h.ToJson());
        issued_jwt.payload = *(p.ToJson());
        EXPECT_TRUE(issued_jwt.Sign(std::move(signer)));

        token.jwt = issued_jwt;

        EmailVerifierNetworkRequestManager::TokenResult result;
        result.token = base::Value(token.Serialize());
        std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                std::move(result));
      });

  base::test::TestFuture<std::optional<EmailVerifier::Result>,
                         blink::mojom::EmailVerificationRequestResult,
                         base::TimeDelta>
      future;
  email_verification_request_.CheckIfVerifiable(
      kEmail, std::nullopt, kDefaultBrandIconSize, base::DoNothing(),
      future.GetCallback());
  std::optional<EmailVerifier::Result> result = future.Get<0>();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->issuer_origin,
            url::Origin::Create(GURL("https://issuer.example.com")));

  base::test::TestFuture<std::optional<std::string>,
                         blink::mojom::EmailVerificationRequestResult,
                         base::TimeDelta>
      verify_future;
  email_verification_request_.Verify(*result, kNonce,
                                     verify_future.GetCallback());
  EXPECT_TRUE(verify_future.Get<0>().has_value());
}

TEST_F(EmailVerificationRequestTest, CrossOriginIssuanceEndpointRejected) {
  base::HistogramTester histogram_tester;
  NavigateAndCommit(GURL("https://rp.example.com"));

  auto mock_dns_request_ptr = std::make_unique<NiceMock<MockDnsRequest>>();
  NiceMock<MockDnsRequest>* mock_dns_request = mock_dns_request_ptr.get();
  auto mock_network_manager_ptr =
      std::make_unique<NiceMock<MockEmailVerifierNetworkRequestManager>>();
  NiceMock<MockEmailVerifierNetworkRequestManager>* mock_network_manager =
      mock_network_manager_ptr.get();
  auto mock_idp_network_manager_ptr =
      std::make_unique<NiceMock<MockIdpNetworkRequestManager>>();
  NiceMock<MockIdpNetworkRequestManager>* mock_idp_network_manager_ =
      mock_idp_network_manager_ptr.get();
  EmailVerificationRequest email_verification_request_(
      std::move(mock_network_manager_ptr),
      std::move(mock_idp_network_manager_ptr), std::move(mock_dns_request_ptr),
      static_cast<RenderFrameHostImpl&>(*main_rfh()));

  const std::string kEmail = "test@example.com";
  const GURL kIssuerUrl = GURL("https://issuer.example.com");
  const GURL kCrossOriginIssuanceEndpoint = GURL("https://attacker.com/token");

  EXPECT_CALL(*mock_dns_request,
              SendRequest("_email-verification.example.com", _))
      .WillOnce(WithArgs<1>([&](DnsRequest::DnsRequestCallback callback) {
        std::move(callback).Run(
            std::vector<std::string>{"iss=issuer.example.com"});
      }));

  EXPECT_CALL(*mock_network_manager, FetchWellKnown(kIssuerUrl, _))
      .WillOnce(WithArgs<1>(
          [&](EmailVerifierNetworkRequestManager::FetchWellKnownCallback
                  callback) {
            EmailVerifierNetworkRequestManager::WellKnown well_known;
            well_known.issuance_endpoint = kCrossOriginIssuanceEndpoint;
            well_known.signing_alg_values_supported.push_back("EdDSA");
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    well_known);
          }));

  const GURL kAccountsEndpoint = GURL("https://issuer.example.com/accounts");

  EXPECT_CALL(*mock_idp_network_manager_, FetchWellKnown(kIssuerUrl, _, _, _))
      .WillOnce(WithArgs<3>(
          [&](IdpNetworkRequestManager::FetchWellKnownCallback callback) {
            IdpNetworkRequestManager::WellKnown well_known;
            well_known.accounts = kAccountsEndpoint;
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    well_known);
          }));

  EXPECT_CALL(*mock_idp_network_manager_,
              SendAccountsRequest(_, kAccountsEndpoint, _))
      .WillOnce(WithArgs<2>(
          [&](IdpNetworkRequestManager::AccountsRequestCallback callback) {
            IdpNetworkRequestManager::AccountsResponse response;
            auto account = base::MakeRefCounted<IdentityRequestAccount>(
                "id", "email", "name", kEmail, "name", "given_name", GURL(),
                "phone", "username", std::vector<std::string>(),
                std::vector<std::string>(), std::vector<std::string>(),
                std::vector<std::string>());
            response.accounts.push_back(account);
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    std::move(response));
            return true;
          }));

  // SendTokenRequest should NOT be called.
  EXPECT_CALL(*mock_network_manager, SendTokenRequest).Times(0);

  base::test::TestFuture<std::optional<EmailVerifier::Result>,
                         blink::mojom::EmailVerificationRequestResult,
                         base::TimeDelta>
      future;
  email_verification_request_.CheckIfVerifiable(
      kEmail, std::nullopt, kDefaultBrandIconSize, base::DoNothing(),
      future.GetCallback());
  EXPECT_FALSE(future.Get<0>().has_value());
  histogram_tester.ExpectUniqueSample(
      "Blink.Evp.Status.IsVerifiable",
      EmailVerificationRequestResult::kWellKnownIssuanceEndpointCrossOrigin, 1);
  EXPECT_EQ(1, static_cast<TestRenderFrameHost*>(main_rfh())
                   ->GetEmailVerificationRequestIssueCount(
                       EmailVerificationRequestResult::
                           kWellKnownIssuanceEndpointCrossOrigin));
}

TEST_F(EmailVerificationRequestTest, UserLoggedOut) {
  base::HistogramTester histogram_tester;
  NavigateAndCommit(GURL("https://rp.example.com"));

  auto mock_dns_request_ptr = std::make_unique<NiceMock<MockDnsRequest>>();
  NiceMock<MockDnsRequest>* mock_dns_request_ = mock_dns_request_ptr.get();
  auto mock_network_manager_ptr =
      std::make_unique<NiceMock<MockEmailVerifierNetworkRequestManager>>();
  NiceMock<MockEmailVerifierNetworkRequestManager>* mock_network_manager_ =
      mock_network_manager_ptr.get();
  auto mock_idp_network_manager_ptr =
      std::make_unique<NiceMock<MockIdpNetworkRequestManager>>();
  NiceMock<MockIdpNetworkRequestManager>* mock_idp_network_manager_ =
      mock_idp_network_manager_ptr.get();
  EmailVerificationRequest email_verification_request_(
      std::move(mock_network_manager_ptr),
      std::move(mock_idp_network_manager_ptr), std::move(mock_dns_request_ptr),
      static_cast<RenderFrameHostImpl&>(*main_rfh()));

  const std::string kEmail = "test@example.com";
  const GURL kIssuerUrl = GURL("https://issuer.example.com");
  const GURL kIssuanceEndpoint = GURL("https://issuer.example.com/token");
  const GURL kAccountsEndpoint = GURL("https://issuer.example.com/accounts");

  EXPECT_CALL(*mock_dns_request_,
              SendRequest("_email-verification.example.com", _))
      .WillOnce(WithArgs<1>([&](DnsRequest::DnsRequestCallback callback) {
        std::move(callback).Run(
            std::vector<std::string>{"iss=issuer.example.com"});
      }));

  EXPECT_CALL(*mock_network_manager_, FetchWellKnown(kIssuerUrl, _))
      .WillOnce(WithArgs<1>(
          [&](EmailVerifierNetworkRequestManager::FetchWellKnownCallback
                  callback) {
            EmailVerifierNetworkRequestManager::WellKnown well_known;
            well_known.issuance_endpoint = kIssuanceEndpoint;
            well_known.signing_alg_values_supported.push_back("EdDSA");
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    well_known);
          }));

  EXPECT_CALL(*mock_idp_network_manager_, FetchWellKnown(kIssuerUrl, _, _, _))
      .WillOnce(WithArgs<3>(
          [&](IdpNetworkRequestManager::FetchWellKnownCallback callback) {
            IdpNetworkRequestManager::WellKnown well_known;
            well_known.accounts = kAccountsEndpoint;
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    well_known);
          }));

  EXPECT_CALL(*mock_idp_network_manager_,
              SendAccountsRequest(_, kAccountsEndpoint, _))
      .WillOnce(WithArgs<2>(
          [&](IdpNetworkRequestManager::AccountsRequestCallback callback) {
            IdpNetworkRequestManager::AccountsResponse response;
            auto account = base::MakeRefCounted<IdentityRequestAccount>(
                "id", "email", "name", "different@example.com", "name",
                "given_name", GURL(), "phone", "username",
                std::vector<std::string>(), std::vector<std::string>(),
                std::vector<std::string>(), std::vector<std::string>());
            response.accounts.push_back(account);
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    std::move(response));
            return true;
          }));

  EXPECT_CALL(*mock_network_manager_, SendTokenRequest).Times(0);

  base::test::TestFuture<std::optional<EmailVerifier::Result>,
                         blink::mojom::EmailVerificationRequestResult,
                         base::TimeDelta>
      future;
  email_verification_request_.CheckIfVerifiable(
      kEmail, std::nullopt, kDefaultBrandIconSize, base::DoNothing(),
      future.GetCallback());
  EXPECT_FALSE(future.Get<0>().has_value());

  histogram_tester.ExpectUniqueSample(
      "Blink.Evp.Status.IsVerifiable",
      EmailVerificationRequestResult::kUserLoggedOut, 1);
  EXPECT_EQ(1, static_cast<TestRenderFrameHost*>(main_rfh())
                   ->GetEmailVerificationRequestIssueCount(
                       EmailVerificationRequestResult::kUserLoggedOut));
}

TEST_F(EmailVerificationRequestTest, AccountsListEmpty) {
  base::HistogramTester histogram_tester;
  NavigateAndCommit(GURL("https://rp.example.com"));

  auto mock_dns_request_ptr = std::make_unique<NiceMock<MockDnsRequest>>();
  NiceMock<MockDnsRequest>* mock_dns_request_ = mock_dns_request_ptr.get();
  auto mock_network_manager_ptr =
      std::make_unique<NiceMock<MockEmailVerifierNetworkRequestManager>>();
  NiceMock<MockEmailVerifierNetworkRequestManager>* mock_network_manager_ =
      mock_network_manager_ptr.get();
  auto mock_idp_network_manager_ptr =
      std::make_unique<NiceMock<MockIdpNetworkRequestManager>>();
  NiceMock<MockIdpNetworkRequestManager>* mock_idp_network_manager_ =
      mock_idp_network_manager_ptr.get();
  EmailVerificationRequest email_verification_request_(
      std::move(mock_network_manager_ptr),
      std::move(mock_idp_network_manager_ptr), std::move(mock_dns_request_ptr),
      static_cast<RenderFrameHostImpl&>(*main_rfh()));

  const std::string kEmail = "test@example.com";
  const GURL kIssuerUrl = GURL("https://issuer.example.com");
  const GURL kIssuanceEndpoint = GURL("https://issuer.example.com/token");
  const GURL kAccountsEndpoint = GURL("https://issuer.example.com/accounts");

  EXPECT_CALL(*mock_dns_request_,
              SendRequest("_email-verification.example.com", _))
      .WillOnce(WithArgs<1>([&](DnsRequest::DnsRequestCallback callback) {
        std::move(callback).Run(
            std::vector<std::string>{"iss=issuer.example.com"});
      }));

  EXPECT_CALL(*mock_network_manager_, FetchWellKnown(kIssuerUrl, _))
      .WillOnce(WithArgs<1>(
          [&](EmailVerifierNetworkRequestManager::FetchWellKnownCallback
                  callback) {
            EmailVerifierNetworkRequestManager::WellKnown well_known;
            well_known.issuance_endpoint = kIssuanceEndpoint;
            well_known.signing_alg_values_supported.push_back("EdDSA");
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    well_known);
          }));

  EXPECT_CALL(*mock_idp_network_manager_, FetchWellKnown(kIssuerUrl, _, _, _))
      .WillOnce(WithArgs<3>(
          [&](IdpNetworkRequestManager::FetchWellKnownCallback callback) {
            IdpNetworkRequestManager::WellKnown well_known;
            well_known.accounts = kAccountsEndpoint;
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    well_known);
          }));

  EXPECT_CALL(*mock_idp_network_manager_,
              SendAccountsRequest(_, kAccountsEndpoint, _))
      .WillOnce(WithArgs<2>(
          [&](IdpNetworkRequestManager::AccountsRequestCallback callback) {
            IdpNetworkRequestManager::AccountsResponse response;
            std::move(callback).Run(FetchStatus{ParseStatus::kEmptyListError},
                                    std::move(response));
            return true;
          }));

  EXPECT_CALL(*mock_network_manager_, SendTokenRequest).Times(0);

  base::test::TestFuture<std::optional<EmailVerifier::Result>,
                         blink::mojom::EmailVerificationRequestResult,
                         base::TimeDelta>
      future;
  email_verification_request_.CheckIfVerifiable(
      kEmail, std::nullopt, kDefaultBrandIconSize, base::DoNothing(),
      future.GetCallback());
  EXPECT_FALSE(future.Get<0>().has_value());

  histogram_tester.ExpectUniqueSample(
      "Blink.Evp.Status.IsVerifiable",
      EmailVerificationRequestResult::kAccountsEmptyList, 1);
  EXPECT_EQ(1, static_cast<TestRenderFrameHost*>(main_rfh())
                   ->GetEmailVerificationRequestIssueCount(
                       EmailVerificationRequestResult::kAccountsEmptyList));
}

TEST_F(EmailVerificationRequestTest, UnsupportedSigningAlgorithm) {
  base::HistogramTester histogram_tester;
  NavigateAndCommit(GURL("https://rp.example.com"));

  auto mock_dns_request_ptr = std::make_unique<NiceMock<MockDnsRequest>>();
  NiceMock<MockDnsRequest>* mock_dns_request_ = mock_dns_request_ptr.get();
  auto mock_network_manager_ptr =
      std::make_unique<NiceMock<MockEmailVerifierNetworkRequestManager>>();
  NiceMock<MockEmailVerifierNetworkRequestManager>* mock_network_manager_ =
      mock_network_manager_ptr.get();
  auto mock_idp_network_manager_ptr =
      std::make_unique<NiceMock<MockIdpNetworkRequestManager>>();
  NiceMock<MockIdpNetworkRequestManager>* mock_idp_network_manager_ =
      mock_idp_network_manager_ptr.get();
  EmailVerificationRequest email_verification_request_(
      std::move(mock_network_manager_ptr),
      std::move(mock_idp_network_manager_ptr), std::move(mock_dns_request_ptr),
      static_cast<RenderFrameHostImpl&>(*main_rfh()));

  const std::string kEmail = "test@example.com";
  const std::string kNonce = "test_nonce";
  const GURL kIssuerUrl = GURL("https://issuer.example.com");
  const GURL kIssuanceEndpoint = GURL("https://issuer.example.com/token");
  const GURL kAccountsEndpoint = GURL("https://issuer.example.com/accounts");

  EXPECT_CALL(*mock_dns_request_,
              SendRequest("_email-verification.example.com", _))
      .WillOnce(WithArgs<1>([&](DnsRequest::DnsRequestCallback callback) {
        std::move(callback).Run(
            std::vector<std::string>{"iss=issuer.example.com"});
      }));

  EXPECT_CALL(*mock_network_manager_, FetchWellKnown(kIssuerUrl, _))
      .WillOnce(WithArgs<1>(
          [&](EmailVerifierNetworkRequestManager::FetchWellKnownCallback
                  callback) {
            EmailVerifierNetworkRequestManager::WellKnown well_known;
            well_known.issuance_endpoint = kIssuanceEndpoint;
            // Add ONLY unsupported algorithms!
            well_known.signing_alg_values_supported.push_back("HS256");
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    well_known);
          }));

  EXPECT_CALL(*mock_idp_network_manager_, FetchWellKnown(kIssuerUrl, _, _, _))
      .WillOnce(WithArgs<3>(
          [&](IdpNetworkRequestManager::FetchWellKnownCallback callback) {
            IdpNetworkRequestManager::WellKnown well_known;
            well_known.accounts = kAccountsEndpoint;
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    well_known);
          }));

  EXPECT_CALL(*mock_idp_network_manager_,
              SendAccountsRequest(_, kAccountsEndpoint, _))
      .WillOnce(WithArgs<2>(
          [&](IdpNetworkRequestManager::AccountsRequestCallback callback) {
            IdpNetworkRequestManager::AccountsResponse response;
            auto account = base::MakeRefCounted<IdentityRequestAccount>(
                "id", "email", "name", kEmail, "name", "given_name", GURL(),
                "phone", "username", std::vector<std::string>(),
                std::vector<std::string>(), std::vector<std::string>(),
                std::vector<std::string>());
            response.accounts.push_back(account);
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    std::move(response));
            return true;
          }));

  EXPECT_CALL(*mock_network_manager_, SendTokenRequest).Times(0);

  base::test::TestFuture<std::optional<EmailVerifier::Result>,
                         blink::mojom::EmailVerificationRequestResult,
                         base::TimeDelta>
      is_verifiable;
  email_verification_request_.CheckIfVerifiable(
      kEmail, std::nullopt, kDefaultBrandIconSize, base::DoNothing(),
      is_verifiable.GetCallback());
  EXPECT_FALSE(is_verifiable.Get<0>().has_value());
  EXPECT_EQ(
      is_verifiable.Get<1>(),
      EmailVerificationRequestResult::kWellKnownUnsupportedSigningAlgorithm);

  // Verify() also rejects unsupported signing algorithms independently.
  EmailVerifier::Result issuer;
  issuer.email = kEmail;
  issuer.issuer_origin = url::Origin::Create(kIssuerUrl);
  issuer.issuance_endpoint = kIssuanceEndpoint;
  issuer.signing_alg = "HS256";

  base::test::TestFuture<std::optional<std::string>,
                         blink::mojom::EmailVerificationRequestResult,
                         base::TimeDelta>
      future;
  email_verification_request_.Verify(issuer, kNonce, future.GetCallback());
  std::optional<std::string> token = future.Get<0>();
  EXPECT_FALSE(token.has_value());

  histogram_tester.ExpectUniqueSample(
      "Blink.Evp.Status.IsVerifiable",
      EmailVerificationRequestResult::kWellKnownUnsupportedSigningAlgorithm, 1);
  histogram_tester.ExpectUniqueSample(
      "Blink.Evp.Status.Verify",
      EmailVerificationRequestResult::kWellKnownUnsupportedSigningAlgorithm, 1);
  EXPECT_EQ(2, static_cast<TestRenderFrameHost*>(main_rfh())
                   ->GetEmailVerificationRequestIssueCount(
                       EmailVerificationRequestResult::
                           kWellKnownUnsupportedSigningAlgorithm));
}

// Verifies that when the issuer advertises no browser-supported algorithm,
// CheckIfVerifiable() fails with kWellKnownUnsupportedSigningAlgorithm even if
// the user's email is not in the accounts list (preceding kUserLoggedOut).
TEST_F(EmailVerificationRequestTest,
       UnsupportedSigningAlgorithmPrecedesEmailMismatch) {
  base::HistogramTester histogram_tester;
  NavigateAndCommit(GURL("https://rp.example.com"));

  auto mock_dns_request_ptr = std::make_unique<NiceMock<MockDnsRequest>>();
  NiceMock<MockDnsRequest>* mock_dns_request = mock_dns_request_ptr.get();
  auto mock_network_manager_ptr =
      std::make_unique<NiceMock<MockEmailVerifierNetworkRequestManager>>();
  NiceMock<MockEmailVerifierNetworkRequestManager>* mock_network_manager =
      mock_network_manager_ptr.get();
  auto mock_idp_network_manager_ptr =
      std::make_unique<NiceMock<MockIdpNetworkRequestManager>>();
  NiceMock<MockIdpNetworkRequestManager>* mock_idp_network_manager =
      mock_idp_network_manager_ptr.get();
  EmailVerificationRequest email_verification_request(
      std::move(mock_network_manager_ptr),
      std::move(mock_idp_network_manager_ptr), std::move(mock_dns_request_ptr),
      static_cast<RenderFrameHostImpl&>(*main_rfh()));

  const std::string kEmail = "test@example.com";
  const GURL kIssuerUrl = GURL("https://issuer.example.com");
  const GURL kIssuanceEndpoint = GURL("https://issuer.example.com/token");
  const GURL kAccountsEndpoint = GURL("https://issuer.example.com/accounts");

  EXPECT_CALL(*mock_dns_request,
              SendRequest("_email-verification.example.com", _))
      .WillOnce(WithArgs<1>([&](DnsRequest::DnsRequestCallback callback) {
        std::move(callback).Run(
            std::vector<std::string>{"iss=issuer.example.com"});
      }));

  EXPECT_CALL(*mock_network_manager, FetchWellKnown(kIssuerUrl, _))
      .WillOnce(WithArgs<1>(
          [&](EmailVerifierNetworkRequestManager::FetchWellKnownCallback
                  callback) {
            EmailVerifierNetworkRequestManager::WellKnown well_known;
            well_known.issuance_endpoint = kIssuanceEndpoint;
            well_known.signing_alg_values_supported.push_back("HS256");
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    well_known);
          }));

  EXPECT_CALL(*mock_idp_network_manager, FetchWellKnown(kIssuerUrl, _, _, _))
      .WillOnce(WithArgs<3>(
          [&](IdpNetworkRequestManager::FetchWellKnownCallback callback) {
            IdpNetworkRequestManager::WellKnown well_known;
            well_known.accounts = kAccountsEndpoint;
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    well_known);
          }));

  EXPECT_CALL(*mock_idp_network_manager,
              SendAccountsRequest(_, kAccountsEndpoint, _))
      .WillOnce(WithArgs<2>(
          [&](IdpNetworkRequestManager::AccountsRequestCallback callback) {
            IdpNetworkRequestManager::AccountsResponse response;
            auto other_account = base::MakeRefCounted<IdentityRequestAccount>(
                "id", "email", "name", "other@example.com", "name",
                "given_name", GURL(), "phone", "username",
                std::vector<std::string>(), std::vector<std::string>(),
                std::vector<std::string>(), std::vector<std::string>());
            response.accounts.push_back(other_account);
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    std::move(response));
            return true;
          }));

  base::test::TestFuture<std::optional<EmailVerifier::Result>,
                         blink::mojom::EmailVerificationRequestResult,
                         base::TimeDelta>
      is_verifiable;
  email_verification_request.CheckIfVerifiable(
      kEmail, std::nullopt, kDefaultBrandIconSize, base::DoNothing(),
      is_verifiable.GetCallback());
  EXPECT_FALSE(is_verifiable.Get<0>().has_value());
  EXPECT_EQ(
      is_verifiable.Get<1>(),
      EmailVerificationRequestResult::kWellKnownUnsupportedSigningAlgorithm);
  histogram_tester.ExpectUniqueSample(
      "Blink.Evp.Status.IsVerifiable",
      EmailVerificationRequestResult::kWellKnownUnsupportedSigningAlgorithm, 1);
}

TEST_F(EmailVerificationRequestTest, MissingSigningAlgValuesSupported) {
  base::HistogramTester histogram_tester;
  NavigateAndCommit(GURL("https://rp.example.com"));

  auto mock_dns_request_ptr = std::make_unique<NiceMock<MockDnsRequest>>();
  NiceMock<MockDnsRequest>* mock_dns_request_ = mock_dns_request_ptr.get();
  auto mock_network_manager_ptr =
      std::make_unique<NiceMock<MockEmailVerifierNetworkRequestManager>>();
  NiceMock<MockEmailVerifierNetworkRequestManager>* mock_network_manager_ =
      mock_network_manager_ptr.get();
  auto mock_idp_network_manager_ptr =
      std::make_unique<NiceMock<MockIdpNetworkRequestManager>>();
  NiceMock<MockIdpNetworkRequestManager>* mock_idp_network_manager_ =
      mock_idp_network_manager_ptr.get();
  EmailVerificationRequest email_verification_request_(
      std::move(mock_network_manager_ptr),
      std::move(mock_idp_network_manager_ptr), std::move(mock_dns_request_ptr),
      static_cast<RenderFrameHostImpl&>(*main_rfh()));

  const std::string kEmail = "test@example.com";
  const std::string kNonce = "test_nonce";
  const GURL kIssuerUrl = GURL("https://issuer.example.com");
  const GURL kIssuanceEndpoint = GURL("https://issuer.example.com/token");
  const GURL kAccountsEndpoint = GURL("https://issuer.example.com/accounts");

  EXPECT_CALL(*mock_dns_request_,
              SendRequest("_email-verification.example.com", _))
      .WillOnce(WithArgs<1>([&](DnsRequest::DnsRequestCallback callback) {
        std::move(callback).Run(
            std::vector<std::string>{"iss=issuer.example.com"});
      }));

  EXPECT_CALL(*mock_network_manager_, FetchWellKnown(kIssuerUrl, _))
      .WillOnce(WithArgs<1>(
          [&](EmailVerifierNetworkRequestManager::FetchWellKnownCallback
                  callback) {
            EmailVerifierNetworkRequestManager::WellKnown well_known;
            well_known.issuance_endpoint = kIssuanceEndpoint;
            // Omit signing_alg_values_supported; Verify() must reject rather
            // than silently defaulting to an algorithm.
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    well_known);
          }));

  EXPECT_CALL(*mock_idp_network_manager_, FetchWellKnown(kIssuerUrl, _, _, _))
      .WillOnce(WithArgs<3>(
          [&](IdpNetworkRequestManager::FetchWellKnownCallback callback) {
            IdpNetworkRequestManager::WellKnown well_known;
            well_known.accounts = kAccountsEndpoint;
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    well_known);
          }));

  EXPECT_CALL(*mock_idp_network_manager_,
              SendAccountsRequest(_, kAccountsEndpoint, _))
      .WillOnce(WithArgs<2>(
          [&](IdpNetworkRequestManager::AccountsRequestCallback callback) {
            IdpNetworkRequestManager::AccountsResponse response;
            auto account = base::MakeRefCounted<IdentityRequestAccount>(
                "id", "email", "name", kEmail, "name", "given_name", GURL(),
                "phone", "username", std::vector<std::string>(),
                std::vector<std::string>(), std::vector<std::string>(),
                std::vector<std::string>());
            response.accounts.push_back(account);
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    std::move(response));
            return true;
          }));

  EXPECT_CALL(*mock_network_manager_, SendTokenRequest).Times(0);

  base::test::TestFuture<std::optional<EmailVerifier::Result>,
                         blink::mojom::EmailVerificationRequestResult,
                         base::TimeDelta>
      is_verifiable;
  email_verification_request_.CheckIfVerifiable(
      kEmail, std::nullopt, kDefaultBrandIconSize, base::DoNothing(),
      is_verifiable.GetCallback());
  EXPECT_FALSE(is_verifiable.Get<0>().has_value());
  EXPECT_EQ(
      is_verifiable.Get<1>(),
      EmailVerificationRequestResult::kWellKnownUnsupportedSigningAlgorithm);

  // Verify() also rejects missing signing_alg independently.
  EmailVerifier::Result issuer;
  issuer.email = kEmail;
  issuer.issuer_origin = url::Origin::Create(kIssuerUrl);
  issuer.issuance_endpoint = kIssuanceEndpoint;

  base::test::TestFuture<std::optional<std::string>,
                         blink::mojom::EmailVerificationRequestResult,
                         base::TimeDelta>
      future;
  email_verification_request_.Verify(issuer, kNonce, future.GetCallback());
  EXPECT_FALSE(future.Get<0>().has_value());

  histogram_tester.ExpectUniqueSample(
      "Blink.Evp.Status.IsVerifiable",
      EmailVerificationRequestResult::kWellKnownUnsupportedSigningAlgorithm, 1);
  histogram_tester.ExpectUniqueSample(
      "Blink.Evp.Status.Verify",
      EmailVerificationRequestResult::kWellKnownUnsupportedSigningAlgorithm, 1);
  EXPECT_EQ(2, static_cast<TestRenderFrameHost*>(main_rfh())
                   ->GetEmailVerificationRequestIssueCount(
                       EmailVerificationRequestResult::
                           kWellKnownUnsupportedSigningAlgorithm));
}

TEST_F(EmailVerificationRequestTest, WebIdentityWellKnownHttpNotFound) {
  base::HistogramTester histogram_tester;
  NavigateAndCommit(GURL("https://rp.example.com"));

  auto mock_dns_request_ptr = std::make_unique<NiceMock<MockDnsRequest>>();
  NiceMock<MockDnsRequest>* mock_dns_request_ = mock_dns_request_ptr.get();
  auto mock_network_manager_ptr =
      std::make_unique<NiceMock<MockEmailVerifierNetworkRequestManager>>();
  NiceMock<MockEmailVerifierNetworkRequestManager>* mock_network_manager_ =
      mock_network_manager_ptr.get();
  auto mock_idp_network_manager_ptr =
      std::make_unique<NiceMock<MockIdpNetworkRequestManager>>();
  NiceMock<MockIdpNetworkRequestManager>* mock_idp_network_manager_ =
      mock_idp_network_manager_ptr.get();
  EmailVerificationRequest email_verification_request_(
      std::move(mock_network_manager_ptr),
      std::move(mock_idp_network_manager_ptr), std::move(mock_dns_request_ptr),
      static_cast<RenderFrameHostImpl&>(*main_rfh()));

  const std::string kEmail = "test@example.com";
  const GURL kIssuerUrl = GURL("https://issuer.example.com");
  const GURL kIssuanceEndpoint = GURL("https://issuer.example.com/token");

  EXPECT_CALL(*mock_dns_request_,
              SendRequest("_email-verification.example.com", _))
      .WillOnce(WithArgs<1>([&](DnsRequest::DnsRequestCallback callback) {
        std::move(callback).Run(
            std::vector<std::string>{"iss=issuer.example.com"});
      }));

  EXPECT_CALL(*mock_network_manager_, FetchWellKnown(kIssuerUrl, _))
      .WillOnce(WithArgs<1>(
          [&](EmailVerifierNetworkRequestManager::FetchWellKnownCallback
                  callback) {
            EmailVerifierNetworkRequestManager::WellKnown well_known;
            well_known.issuance_endpoint = kIssuanceEndpoint;
            well_known.signing_alg_values_supported.push_back("EdDSA");
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    well_known);
          }));

  // Task 2 FAILS!
  EXPECT_CALL(*mock_idp_network_manager_, FetchWellKnown(kIssuerUrl, _, _, _))
      .WillOnce(WithArgs<3>(
          [&](IdpNetworkRequestManager::FetchWellKnownCallback callback) {
            std::move(callback).Run(
                FetchStatus{ParseStatus::kHttpNotFoundError},
                IdpNetworkRequestManager::WellKnown());
          }));

  // SendTokenRequest should NOT be called.
  EXPECT_CALL(*mock_network_manager_, SendTokenRequest).Times(0);

  base::test::TestFuture<std::optional<EmailVerifier::Result>,
                         blink::mojom::EmailVerificationRequestResult,
                         base::TimeDelta>
      future;
  email_verification_request_.CheckIfVerifiable(
      kEmail, std::nullopt, kDefaultBrandIconSize, base::DoNothing(),
      future.GetCallback());
  EXPECT_FALSE(future.Get<0>().has_value());

  histogram_tester.ExpectUniqueSample(
      "Blink.Evp.Status.IsVerifiable",
      EmailVerificationRequestResult::kWellKnownHttpNotFound, 1);
  EXPECT_EQ(1, static_cast<TestRenderFrameHost*>(main_rfh())
                   ->GetEmailVerificationRequestIssueCount(
                       EmailVerificationRequestResult::kWellKnownHttpNotFound));
}

TEST_F(EmailVerificationRequestTest, OpaqueOriginRejected) {
  base::HistogramTester histogram_tester;
  NavigateAndCommit(GURL("data:text/html,<html></html>"));

  auto mock_dns_request_ptr = std::make_unique<NiceMock<MockDnsRequest>>();
  NiceMock<MockDnsRequest>* mock_dns_request = mock_dns_request_ptr.get();
  auto mock_network_manager_ptr =
      std::make_unique<NiceMock<MockEmailVerifierNetworkRequestManager>>();
  NiceMock<MockEmailVerifierNetworkRequestManager>* mock_network_manager =
      mock_network_manager_ptr.get();
  auto mock_idp_network_manager_ptr =
      std::make_unique<NiceMock<MockIdpNetworkRequestManager>>();

  EmailVerificationRequest email_verification_request_(
      std::move(mock_network_manager_ptr),
      std::move(mock_idp_network_manager_ptr), std::move(mock_dns_request_ptr),
      static_cast<RenderFrameHostImpl&>(*main_rfh()));

  const std::string kEmail = "test@example.com";

  EXPECT_CALL(*mock_dns_request, SendRequest).Times(0);
  EXPECT_CALL(*mock_network_manager, FetchWellKnown).Times(0);
  EXPECT_CALL(*mock_network_manager, SendTokenRequest).Times(0);

  base::test::TestFuture<std::optional<EmailVerifier::Result>,
                         blink::mojom::EmailVerificationRequestResult,
                         base::TimeDelta>
      future;
  email_verification_request_.CheckIfVerifiable(
      kEmail, std::nullopt, kDefaultBrandIconSize, base::DoNothing(),
      future.GetCallback());
  EXPECT_FALSE(future.Get<0>().has_value());
  histogram_tester.ExpectUniqueSample(
      "Blink.Evp.Status.IsVerifiable",
      EmailVerificationRequestResult::kRpOriginIsOpaque, 1);
  EXPECT_EQ(1, static_cast<TestRenderFrameHost*>(main_rfh())
                   ->GetEmailVerificationRequestIssueCount(
                       EmailVerificationRequestResult::kRpOriginIsOpaque));
}

TEST_F(EmailVerificationRequestTest, DnsFetchFailed) {
  base::HistogramTester histogram_tester;
  NavigateAndCommit(GURL("https://rp.example.com"));

  auto mock_dns_request_ptr = std::make_unique<NiceMock<MockDnsRequest>>();
  NiceMock<MockDnsRequest>* mock_dns_request = mock_dns_request_ptr.get();
  auto mock_network_manager_ptr =
      std::make_unique<NiceMock<MockEmailVerifierNetworkRequestManager>>();
  auto mock_idp_network_manager_ptr =
      std::make_unique<NiceMock<MockIdpNetworkRequestManager>>();
  EmailVerificationRequest email_verification_request_(
      std::move(mock_network_manager_ptr),
      std::move(mock_idp_network_manager_ptr), std::move(mock_dns_request_ptr),
      static_cast<RenderFrameHostImpl&>(*main_rfh()));

  const std::string kEmail = "test@example.com";

  EXPECT_CALL(*mock_dns_request,
              SendRequest("_email-verification.example.com", _))
      .WillOnce(WithArgs<1>([&](DnsRequest::DnsRequestCallback callback) {
        std::move(callback).Run(std::nullopt);
      }));

  base::test::TestFuture<std::optional<EmailVerifier::Result>,
                         blink::mojom::EmailVerificationRequestResult,
                         base::TimeDelta>
      future;
  email_verification_request_.CheckIfVerifiable(
      kEmail, std::nullopt, kDefaultBrandIconSize, base::DoNothing(),
      future.GetCallback());
  EXPECT_FALSE(future.Get<0>().has_value());
  histogram_tester.ExpectUniqueSample(
      "Blink.Evp.Status.IsVerifiable",
      EmailVerificationRequestResult::kDnsFetchFailed, 1);
  EXPECT_EQ(0, static_cast<TestRenderFrameHost*>(main_rfh())
                   ->GetEmailVerificationRequestIssueCount(std::nullopt));
}

class EmailVerificationRequestDnsRecordTest
    : public EmailVerificationRequestTest,
      public ::testing::WithParamInterface<std::pair<std::string, bool>> {};

// The DNS record must carry a bare host name, from which the issuer identifier
// is derived:
// https://dickhardt.github.io/email-verification/draft-hardt-email-verification.html#name-issuer-identifier
// EVP-COMPLIANCE: EVP-3.2-M01
TEST_P(EmailVerificationRequestDnsRecordTest, RequiresBareHost) {
  auto [record, accepted] = GetParam();
  NavigateAndCommit(GURL("https://rp.example.com"));

  auto mock_dns_request_ptr = std::make_unique<NiceMock<MockDnsRequest>>();
  NiceMock<MockDnsRequest>* mock_dns_request = mock_dns_request_ptr.get();
  auto mock_network_manager_ptr =
      std::make_unique<NiceMock<MockEmailVerifierNetworkRequestManager>>();
  NiceMock<MockEmailVerifierNetworkRequestManager>* mock_network_manager =
      mock_network_manager_ptr.get();
  EmailVerificationRequest email_verification_request(
      std::move(mock_network_manager_ptr),
      std::make_unique<NiceMock<MockIdpNetworkRequestManager>>(),
      std::move(mock_dns_request_ptr),
      static_cast<RenderFrameHostImpl&>(*main_rfh()));

  EXPECT_CALL(*mock_dns_request,
              SendRequest("_email-verification.example.com", _))
      .WillOnce(WithArgs<1>([&](DnsRequest::DnsRequestCallback callback) {
        std::move(callback).Run(std::vector<std::string>{record});
      }));
  EXPECT_CALL(*mock_network_manager,
              FetchWellKnown(GURL("https://issuer.example.com"), _))
      .Times(accepted ? 1 : 0);

  base::test::TestFuture<void> on_dns_resolved;
  base::test::TestFuture<std::optional<EmailVerifier::Result>,
                         blink::mojom::EmailVerificationRequestResult,
                         base::TimeDelta>
      future;
  email_verification_request.CheckIfVerifiable(
      "test@example.com", std::nullopt, kDefaultBrandIconSize,
      on_dns_resolved.GetCallback(), future.GetCallback());

  EXPECT_EQ(on_dns_resolved.IsReady(), accepted);
  EXPECT_EQ(future.IsReady(), !accepted);
  if (future.IsReady()) {
    EXPECT_EQ(future.Get<1>(),
              EmailVerificationRequestResult::kDnsInvalidRecord);
  }
}

INSTANTIATE_TEST_SUITE_P(
    All,
    EmailVerificationRequestDnsRecordTest,
    ::testing::Values(std::make_pair("iss=issuer.example.com", true),
                      std::make_pair("iss=", false),
                      std::make_pair("iss=Issuer.example.com", false),
                      std::make_pair("iss=issuer.example.com:443", false),
                      std::make_pair("iss=issuer.example.com:8443", false),
                      std::make_pair("iss=issuer.example.com/", false),
                      std::make_pair("iss=issuer.example.com/path", false),
                      std::make_pair("iss=issuer.example.com?query", false),
                      std::make_pair("iss=issuer.example.com#fragment", false),
                      std::make_pair("iss=user@issuer.example.com", false),
                      std::make_pair("iss=https://issuer.example.com", false),
                      std::make_pair("iss= issuer.example.com", false),
                      std::make_pair("iss=issuer%2Eexample.com", false)));

// `kFedCmPreservePortsForTesting` used to let the record name a port. It no
// longer does: the identifier has to be a bare host name whether or not the
// flag is on.
TEST_F(EmailVerificationRequestTest, DnsRecordRejectsPortWhenPreservingPorts) {
  base::test::ScopedFeatureList feature_list(
      features::kFedCmPreservePortsForTesting);
  NavigateAndCommit(GURL("https://rp.example.com"));

  auto mock_dns_request_ptr = std::make_unique<NiceMock<MockDnsRequest>>();
  NiceMock<MockDnsRequest>* mock_dns_request = mock_dns_request_ptr.get();
  auto mock_network_manager_ptr =
      std::make_unique<NiceMock<MockEmailVerifierNetworkRequestManager>>();
  NiceMock<MockEmailVerifierNetworkRequestManager>* mock_network_manager =
      mock_network_manager_ptr.get();
  EmailVerificationRequest email_verification_request(
      std::move(mock_network_manager_ptr),
      std::make_unique<NiceMock<MockIdpNetworkRequestManager>>(),
      std::move(mock_dns_request_ptr),
      static_cast<RenderFrameHostImpl&>(*main_rfh()));

  EXPECT_CALL(*mock_dns_request,
              SendRequest("_email-verification.example.com", _))
      .WillOnce(WithArgs<1>([&](DnsRequest::DnsRequestCallback callback) {
        std::move(callback).Run(
            std::vector<std::string>{"iss=issuer.example.com:8443"});
      }));
  EXPECT_CALL(*mock_network_manager, FetchWellKnown).Times(0);

  base::test::TestFuture<void> on_dns_resolved;
  base::test::TestFuture<std::optional<EmailVerifier::Result>,
                         blink::mojom::EmailVerificationRequestResult,
                         base::TimeDelta>
      future;
  email_verification_request.CheckIfVerifiable(
      "test@example.com", std::nullopt, kDefaultBrandIconSize,
      on_dns_resolved.GetCallback(), future.GetCallback());

  EXPECT_FALSE(on_dns_resolved.IsReady());
  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get<1>(), EmailVerificationRequestResult::kDnsInvalidRecord);
}

TEST_F(EmailVerificationRequestTest, WellKnownHttpNotFound) {
  base::HistogramTester histogram_tester;
  NavigateAndCommit(GURL("https://rp.example.com"));

  auto mock_dns_request_ptr = std::make_unique<NiceMock<MockDnsRequest>>();
  NiceMock<MockDnsRequest>* mock_dns_request = mock_dns_request_ptr.get();
  auto mock_network_manager_ptr =
      std::make_unique<NiceMock<MockEmailVerifierNetworkRequestManager>>();
  NiceMock<MockEmailVerifierNetworkRequestManager>* mock_network_manager =
      mock_network_manager_ptr.get();
  auto mock_idp_network_manager_ptr =
      std::make_unique<NiceMock<MockIdpNetworkRequestManager>>();
  NiceMock<MockIdpNetworkRequestManager>* mock_idp_network_manager_ =
      mock_idp_network_manager_ptr.get();
  EmailVerificationRequest email_verification_request_(
      std::move(mock_network_manager_ptr),
      std::move(mock_idp_network_manager_ptr), std::move(mock_dns_request_ptr),
      static_cast<RenderFrameHostImpl&>(*main_rfh()));

  const std::string kEmail = "test@example.com";
  const GURL kIssuerUrl = GURL("https://issuer.example.com");

  EXPECT_CALL(*mock_dns_request,
              SendRequest("_email-verification.example.com", _))
      .WillOnce(WithArgs<1>([&](DnsRequest::DnsRequestCallback callback) {
        std::move(callback).Run(
            std::vector<std::string>{"iss=issuer.example.com"});
      }));

  EXPECT_CALL(*mock_network_manager, FetchWellKnown(kIssuerUrl, _))
      .WillOnce(WithArgs<1>(
          [&](EmailVerifierNetworkRequestManager::FetchWellKnownCallback
                  callback) {
            std::move(callback).Run(
                FetchStatus{ParseStatus::kHttpNotFoundError},
                EmailVerifierNetworkRequestManager::WellKnown());
          }));

  const GURL kAccountsEndpoint = GURL("https://issuer.example.com/accounts");

  EXPECT_CALL(*mock_idp_network_manager_, FetchWellKnown(kIssuerUrl, _, _, _))
      .WillOnce(WithArgs<3>(
          [&](IdpNetworkRequestManager::FetchWellKnownCallback callback) {
            IdpNetworkRequestManager::WellKnown well_known;
            well_known.accounts = kAccountsEndpoint;
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    well_known);
          }));

  EXPECT_CALL(*mock_idp_network_manager_,
              SendAccountsRequest(_, kAccountsEndpoint, _))
      .WillOnce(WithArgs<2>(
          [&](IdpNetworkRequestManager::AccountsRequestCallback callback) {
            IdpNetworkRequestManager::AccountsResponse response;
            auto account = base::MakeRefCounted<IdentityRequestAccount>(
                "id", "email", "name", kEmail, "name", "given_name", GURL(),
                "phone", "username", std::vector<std::string>(),
                std::vector<std::string>(), std::vector<std::string>(),
                std::vector<std::string>());
            response.accounts.push_back(account);
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    std::move(response));
            return true;
          }));

  base::test::TestFuture<std::optional<EmailVerifier::Result>,
                         blink::mojom::EmailVerificationRequestResult,
                         base::TimeDelta>
      future;
  email_verification_request_.CheckIfVerifiable(
      kEmail, std::nullopt, kDefaultBrandIconSize, base::DoNothing(),
      future.GetCallback());
  EXPECT_FALSE(future.Get<0>().has_value());
  histogram_tester.ExpectUniqueSample(
      "Blink.Evp.Status.IsVerifiable",
      EmailVerificationRequestResult::kEmailVerificationWellKnownHttpNotFound,
      1);
  EXPECT_EQ(1, static_cast<TestRenderFrameHost*>(main_rfh())
                   ->GetEmailVerificationRequestIssueCount(
                       EmailVerificationRequestResult::
                           kEmailVerificationWellKnownHttpNotFound));
}

TEST_F(EmailVerificationRequestTest, TokenInvalidResponse) {
  base::HistogramTester histogram_tester;
  NavigateAndCommit(GURL("https://rp.example.com"));

  auto mock_dns_request_ptr = std::make_unique<NiceMock<MockDnsRequest>>();
  NiceMock<MockDnsRequest>* mock_dns_request = mock_dns_request_ptr.get();
  auto mock_network_manager_ptr =
      std::make_unique<NiceMock<MockEmailVerifierNetworkRequestManager>>();
  NiceMock<MockEmailVerifierNetworkRequestManager>* mock_network_manager =
      mock_network_manager_ptr.get();
  auto mock_idp_network_manager_ptr =
      std::make_unique<NiceMock<MockIdpNetworkRequestManager>>();
  NiceMock<MockIdpNetworkRequestManager>* mock_idp_network_manager_ =
      mock_idp_network_manager_ptr.get();
  EmailVerificationRequest email_verification_request_(
      std::move(mock_network_manager_ptr),
      std::move(mock_idp_network_manager_ptr), std::move(mock_dns_request_ptr),
      static_cast<RenderFrameHostImpl&>(*main_rfh()));

  const std::string kEmail = "test@issuer.example.com";
  const std::string kNonce = "test_nonce";
  const GURL kIssuerUrl = GURL("https://issuer.example.com");
  const GURL kIssuanceEndpoint = GURL("https://issuer.example.com/token");
  const GURL kJwksUri = GURL("https://issuer.example.com/jwks");

  EXPECT_CALL(*mock_network_manager, DownloadAndParseUncredentialedUrl(_, _))
      .WillOnce(WithArgs<1>([&](ParseJsonCallback callback) {
        base::DictValue empty_dict;
        std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                std::move(empty_dict));
      }));
  EXPECT_CALL(*mock_dns_request,
              SendRequest("_email-verification.issuer.example.com", _))
      .WillOnce(WithArgs<1>([&](DnsRequest::DnsRequestCallback callback) {
        std::move(callback).Run(
            std::vector<std::string>{"iss=issuer.example.com"});
      }));

  EXPECT_CALL(*mock_network_manager, FetchWellKnown(_, _))
      .WillOnce(WithArgs<1>(
          [&](EmailVerifierNetworkRequestManager::FetchWellKnownCallback
                  callback) {
            EmailVerifierNetworkRequestManager::WellKnown well_known;
            well_known.issuance_endpoint = kIssuanceEndpoint;
            well_known.jwks_uri = GURL("https://issuer.example.com/jwks");
            well_known.signing_alg_values_supported.push_back("EdDSA");
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    well_known);
          }));

  const GURL kAccountsEndpoint = GURL("https://issuer.example.com/accounts");

  EXPECT_CALL(*mock_idp_network_manager_, FetchWellKnown(kIssuerUrl, _, _, _))
      .WillOnce(WithArgs<3>(
          [&](IdpNetworkRequestManager::FetchWellKnownCallback callback) {
            IdpNetworkRequestManager::WellKnown well_known;
            well_known.accounts = kAccountsEndpoint;
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    well_known);
          }));

  EXPECT_CALL(*mock_idp_network_manager_,
              SendAccountsRequest(_, kAccountsEndpoint, _))
      .WillOnce(WithArgs<2>(
          [&](IdpNetworkRequestManager::AccountsRequestCallback callback) {
            IdpNetworkRequestManager::AccountsResponse response;
            auto account = base::MakeRefCounted<IdentityRequestAccount>(
                "id", "email", "name", kEmail, "name", "given_name", GURL(),
                "phone", "username", std::vector<std::string>(),
                std::vector<std::string>(), std::vector<std::string>(),
                std::vector<std::string>());
            response.accounts.push_back(account);
            std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                    std::move(response));
            return true;
          }));

  EXPECT_CALL(*mock_network_manager,
              SendTokenRequest(kIssuanceEndpoint, _, _, _))
      .WillOnce(WithArgs<3>(
          [&](EmailVerifierNetworkRequestManager::TokenRequestCallback
                  callback) {
            std::move(callback).Run(
                FetchStatus{ParseStatus::kInvalidResponseError},
                EmailVerifierNetworkRequestManager::TokenResult());
          }));

  base::test::TestFuture<std::optional<EmailVerifier::Result>,
                         blink::mojom::EmailVerificationRequestResult,
                         base::TimeDelta>
      is_verifiable;
  email_verification_request_.CheckIfVerifiable(
      kEmail, std::nullopt, kDefaultBrandIconSize, base::DoNothing(),
      is_verifiable.GetCallback());
  auto issuer = is_verifiable.Get<0>();
  ASSERT_TRUE(issuer.has_value());

  base::test::TestFuture<std::optional<std::string>,
                         blink::mojom::EmailVerificationRequestResult,
                         base::TimeDelta>
      future;
  email_verification_request_.Verify(*issuer, kNonce, future.GetCallback());
  std::optional<std::string> token = future.Get<0>();
  EXPECT_FALSE(token.has_value());
  histogram_tester.ExpectUniqueSample("Blink.Evp.Status.IsVerifiable",
                                      EmailVerificationRequestResult::kSuccess,
                                      1);
  histogram_tester.ExpectUniqueSample(
      "Blink.Evp.Status.Verify",
      EmailVerificationRequestResult::kTokenInvalidResponse, 1);
  EXPECT_EQ(1, static_cast<TestRenderFrameHost*>(main_rfh())
                   ->GetEmailVerificationRequestIssueCount(
                       EmailVerificationRequestResult::kTokenInvalidResponse));
}

class EmailVerificationRequestJwksErrorTest
    : public EmailVerificationRequestTest,
      public ::testing::WithParamInterface<
          std::pair<ParseStatus, EmailVerificationRequestResult>> {};

TEST_P(EmailVerificationRequestJwksErrorTest, VerifyFailsOnJwksError) {
  auto [parse_status, expected_result] = GetParam();

  base::HistogramTester histogram_tester;
  NavigateAndCommit(GURL("https://rp.example.com"));

  auto mock_network_manager_ptr =
      std::make_unique<NiceMock<MockEmailVerifierNetworkRequestManager>>();
  NiceMock<MockEmailVerifierNetworkRequestManager>* mock_network_manager =
      mock_network_manager_ptr.get();
  EmailVerificationRequest email_verification_request(
      std::move(mock_network_manager_ptr),
      std::make_unique<NiceMock<MockIdpNetworkRequestManager>>(),
      std::make_unique<NiceMock<MockDnsRequest>>(),
      static_cast<RenderFrameHostImpl&>(*main_rfh()));

  const GURL kIssuerUrl("https://issuer.example.com");
  const GURL kIssuanceEndpoint("https://issuer.example.com/token");
  const GURL kJwksUri("https://issuer.example.com/jwks");

  EXPECT_CALL(*mock_network_manager,
              DownloadAndParseUncredentialedUrl(kJwksUri, _))
      .WillOnce(WithArgs<1>([&](ParseJsonCallback callback) {
        std::move(callback).Run(FetchStatus{parse_status}, std::nullopt);
      }));

  EXPECT_CALL(*mock_network_manager,
              SendTokenRequest(kIssuanceEndpoint, _, _, _))
      .WillOnce([&](const GURL&, const std::string&,
                    const net::HttpRequestHeaders&,
                    EmailVerifierNetworkRequestManager::TokenRequestCallback
                        callback) {
        auto issuer_key = crypto::keypair::PrivateKey::GenerateEd25519();
        sdjwt::Header h("EdDSA", "evt+jwt", "test_kid");
        sdjwt::Payload p;
        p.iss = url::Origin::Create(kIssuerUrl).Serialize();
        p.email = "test@issuer.example.com";
        p.email_verified = true;
        p.iat = base::Time::Now();

        sdjwt::Jwt issued_jwt;
        issued_jwt.header = *(h.ToJson());
        issued_jwt.payload = *(p.ToJson());
        EXPECT_TRUE(issued_jwt.Sign(sdjwt::CreateJwtSigner(issuer_key)));

        sdjwt::SdJwt token;
        token.jwt = issued_jwt;

        EmailVerifierNetworkRequestManager::TokenResult result;
        result.token = base::Value(token.Serialize());
        std::move(callback).Run(FetchStatus{ParseStatus::kSuccess},
                                std::move(result));
      });

  EmailVerifier::Result issuer_result;
  issuer_result.email = "test@issuer.example.com";
  issuer_result.issuer_origin = url::Origin::Create(kIssuerUrl);
  issuer_result.issuance_endpoint = kIssuanceEndpoint;
  issuer_result.jwks_uri = kJwksUri;
  issuer_result.signing_alg = "Ed25519";

  base::test::TestFuture<std::optional<std::string>,
                         blink::mojom::EmailVerificationRequestResult,
                         base::TimeDelta>
      future;
  email_verification_request.Verify(issuer_result, "test_nonce",
                                    future.GetCallback());
  EXPECT_FALSE(future.Get<0>().has_value());

  histogram_tester.ExpectUniqueSample("Blink.Evp.Status.Verify",
                                      expected_result, 1);
  EXPECT_EQ(1, static_cast<TestRenderFrameHost*>(main_rfh())
                   ->GetEmailVerificationRequestIssueCount(expected_result));
}

INSTANTIATE_TEST_SUITE_P(
    All,
    EmailVerificationRequestJwksErrorTest,
    ::testing::Values(
        std::make_pair(ParseStatus::kInvalidResponseError,
                       EmailVerificationRequestResult::kJwksInvalidResponse),
        std::make_pair(ParseStatus::kHttpNotFoundError,
                       EmailVerificationRequestResult::kJwksHttpNotFound)));

TEST_F(EmailVerificationRequestTest, FencedFrameRejected) {
  NavigateAndCommit(GURL("https://rp.example.com"));

  RenderFrameHost* fenced_frame =
      RenderFrameHostTester::For(main_rfh())->AppendFencedFrame();
  ASSERT_TRUE(fenced_frame);

  GURL fenced_frame_url = GURL("https://fencedframe.com");
  std::unique_ptr<NavigationSimulator> navigation_simulator =
      NavigationSimulator::CreateRendererInitiated(fenced_frame_url,
                                                   fenced_frame);
  navigation_simulator->Commit();
  fenced_frame = navigation_simulator->GetFinalRenderFrameHost();
  ASSERT_TRUE(fenced_frame);

  auto mock_dns_request_ptr = std::make_unique<NiceMock<MockDnsRequest>>();
  auto mock_network_manager_ptr =
      std::make_unique<NiceMock<MockEmailVerifierNetworkRequestManager>>();
  auto mock_idp_network_manager_ptr =
      std::make_unique<NiceMock<MockIdpNetworkRequestManager>>();

  EmailVerificationRequest email_verification_request_(
      std::move(mock_network_manager_ptr),
      std::move(mock_idp_network_manager_ptr), std::move(mock_dns_request_ptr),
      static_cast<RenderFrameHostImpl&>(*fenced_frame));

  const std::string kEmail = "test@example.com";

  base::test::TestFuture<std::optional<EmailVerifier::Result>,
                         blink::mojom::EmailVerificationRequestResult,
                         base::TimeDelta>
      future;
  email_verification_request_.CheckIfVerifiable(
      kEmail, std::nullopt, kDefaultBrandIconSize, base::DoNothing(),
      future.GetCallback());
  EXPECT_FALSE(future.Get<0>().has_value());
}

TEST_F(EmailVerificationRequestTest, CrossOriginFrameRejected) {
  base::HistogramTester histogram_tester;
  NavigateAndCommit(GURL("https://rp.example.com"));

  RenderFrameHost* cross_origin_iframe =
      NavigationSimulator::NavigateAndCommitFromDocument(
          GURL("https://other-rp.com"),
          RenderFrameHostTester::For(main_rfh())
              ->AppendChild("cross_origin_iframe"));
  ASSERT_TRUE(cross_origin_iframe);

  auto mock_dns_request_ptr = std::make_unique<NiceMock<MockDnsRequest>>();
  auto mock_network_manager_ptr =
      std::make_unique<NiceMock<MockEmailVerifierNetworkRequestManager>>();
  auto mock_idp_network_manager_ptr =
      std::make_unique<NiceMock<MockIdpNetworkRequestManager>>();

  EmailVerificationRequest email_verification_request_(
      std::move(mock_network_manager_ptr),
      std::move(mock_idp_network_manager_ptr), std::move(mock_dns_request_ptr),
      static_cast<RenderFrameHostImpl&>(*cross_origin_iframe));

  const std::string kEmail = "test@example.com";

  base::test::TestFuture<std::optional<EmailVerifier::Result>,
                         blink::mojom::EmailVerificationRequestResult,
                         base::TimeDelta>
      future;
  email_verification_request_.CheckIfVerifiable(
      kEmail, std::nullopt, kDefaultBrandIconSize, base::DoNothing(),
      future.GetCallback());
  EXPECT_FALSE(future.Get<0>().has_value());
  EXPECT_EQ(future.Get<1>(),
            EmailVerificationRequestResult::kCrossOriginIframeNotSupported);
  histogram_tester.ExpectUniqueSample(
      "Blink.Evp.Status.IsVerifiable",
      EmailVerificationRequestResult::kCrossOriginIframeNotSupported, 1);
  EXPECT_EQ(
      1,
      static_cast<TestRenderFrameHost*>(cross_origin_iframe)
          ->GetEmailVerificationRequestIssueCount(
              EmailVerificationRequestResult::kCrossOriginIframeNotSupported));
}

TEST_F(EmailVerificationRequestTest, SameOriginFrameAllowed) {
  base::HistogramTester histogram_tester;
  NavigateAndCommit(GURL("https://rp.example.com"));

  RenderFrameHost* same_origin_iframe =
      NavigationSimulator::NavigateAndCommitFromDocument(
          GURL("https://rp.example.com/iframe.html"),
          RenderFrameHostTester::For(main_rfh())
              ->AppendChild("same_origin_iframe"));
  ASSERT_TRUE(same_origin_iframe);

  auto mock_dns_request_ptr = std::make_unique<NiceMock<MockDnsRequest>>();
  NiceMock<MockDnsRequest>* mock_dns_request_ = mock_dns_request_ptr.get();
  auto mock_network_manager_ptr =
      std::make_unique<NiceMock<MockEmailVerifierNetworkRequestManager>>();
  NiceMock<MockEmailVerifierNetworkRequestManager>* mock_network_manager_ =
      mock_network_manager_ptr.get();
  auto mock_idp_network_manager_ptr =
      std::make_unique<NiceMock<MockIdpNetworkRequestManager>>();
  NiceMock<MockIdpNetworkRequestManager>* mock_idp_network_manager_ =
      mock_idp_network_manager_ptr.get();

  EmailVerificationRequest email_verification_request_(
      std::move(mock_network_manager_ptr),
      std::move(mock_idp_network_manager_ptr), std::move(mock_dns_request_ptr),
      static_cast<RenderFrameHostImpl&>(*same_origin_iframe));

  const std::string kEmail = "test@example.com";
  const GURL kIssuerUrl = GURL("https://issuer.example.com");

  EXPECT_CALL(*mock_dns_request_,
              SendRequest("_email-verification.example.com", _))
      .WillOnce(WithArgs<1>([&](DnsRequest::DnsRequestCallback callback) {
        std::move(callback).Run(
            std::vector<std::string>{"iss=issuer.example.com"});
      }));

  EXPECT_CALL(*mock_network_manager_, FetchWellKnown(kIssuerUrl, _))
      .WillOnce(WithArgs<1>(
          [&](EmailVerifierNetworkRequestManager::FetchWellKnownCallback
                  callback) {
            EmailVerifierNetworkRequestManager::WellKnown well_known;
            std::move(callback).Run(
                FetchStatus{ParseStatus::kInvalidResponseError}, well_known);
          }));

  EXPECT_CALL(*mock_idp_network_manager_, FetchWellKnown)
      .WillOnce(WithArgs<3>(
          [&](IdpNetworkRequestManager::FetchWellKnownCallback callback) {
            std::move(callback).Run(
                FetchStatus{ParseStatus::kHttpNotFoundError},
                IdpNetworkRequestManager::WellKnown());
          }));

  base::test::TestFuture<std::optional<EmailVerifier::Result>,
                         blink::mojom::EmailVerificationRequestResult,
                         base::TimeDelta>
      future;
  email_verification_request_.CheckIfVerifiable(
      kEmail, std::nullopt, kDefaultBrandIconSize, base::DoNothing(),
      future.GetCallback());
  EXPECT_FALSE(future.Get<0>().has_value());
  histogram_tester.ExpectUniqueSample(
      "Blink.Evp.Status.IsVerifiable",
      EmailVerificationRequestResult::
          kEmailVerificationWellKnownInvalidResponse,
      1);
  EXPECT_EQ(1, static_cast<TestRenderFrameHost*>(same_origin_iframe)
                   ->GetEmailVerificationRequestIssueCount(
                       EmailVerificationRequestResult::
                           kEmailVerificationWellKnownInvalidResponse));
}

TEST_F(EmailVerificationRequestTest,
       SameOriginFrameNestedInCrossOriginFrameRejected) {
  base::HistogramTester histogram_tester;
  NavigateAndCommit(GURL("https://rp.example.com"));

  // Main Frame: https://rp.example.com
  // Subframe B: https://other-rp.com (cross-origin)
  RenderFrameHost* iframe_b =
      NavigationSimulator::NavigateAndCommitFromDocument(
          GURL("https://other-rp.com"),
          RenderFrameHostTester::For(main_rfh())->AppendChild("iframe_b"));
  ASSERT_TRUE(iframe_b);

  // Subframe A (nested inside B): https://rp.example.com (same-origin with main
  // frame)
  RenderFrameHost* iframe_a =
      NavigationSimulator::NavigateAndCommitFromDocument(
          GURL("https://rp.example.com"),
          RenderFrameHostTester::For(iframe_b)->AppendChild("iframe_a"));
  ASSERT_TRUE(iframe_a);

  auto mock_dns_request_ptr = std::make_unique<NiceMock<MockDnsRequest>>();
  auto mock_network_manager_ptr =
      std::make_unique<NiceMock<MockEmailVerifierNetworkRequestManager>>();
  auto mock_idp_network_manager_ptr =
      std::make_unique<NiceMock<MockIdpNetworkRequestManager>>();

  EmailVerificationRequest email_verification_request_(
      std::move(mock_network_manager_ptr),
      std::move(mock_idp_network_manager_ptr), std::move(mock_dns_request_ptr),
      static_cast<RenderFrameHostImpl&>(*iframe_a));

  const std::string kEmail = "test@example.com";

  base::test::TestFuture<std::optional<EmailVerifier::Result>,
                         blink::mojom::EmailVerificationRequestResult,
                         base::TimeDelta>
      future;
  email_verification_request_.CheckIfVerifiable(
      kEmail, std::nullopt, kDefaultBrandIconSize, base::DoNothing(),
      future.GetCallback());
  EXPECT_FALSE(future.Get<0>().has_value());
  EXPECT_EQ(future.Get<1>(),
            EmailVerificationRequestResult::kCrossOriginIframeNotSupported);
  histogram_tester.ExpectUniqueSample(
      "Blink.Evp.Status.IsVerifiable",
      EmailVerificationRequestResult::kCrossOriginIframeNotSupported, 1);
  EXPECT_EQ(
      1,
      static_cast<TestRenderFrameHost*>(iframe_a)
          ->GetEmailVerificationRequestIssueCount(
              EmailVerificationRequestResult::kCrossOriginIframeNotSupported));
}

TEST_F(EmailVerificationRequestTest, DnsResolvedCallbackCalledOnDnsSuccess) {
  NavigateAndCommit(GURL("https://rp.example.com"));

  auto mock_dns_request_ptr = std::make_unique<NiceMock<MockDnsRequest>>();
  NiceMock<MockDnsRequest>* mock_dns_request = mock_dns_request_ptr.get();
  EmailVerificationRequest request(
      std::make_unique<NiceMock<MockEmailVerifierNetworkRequestManager>>(),
      std::make_unique<NiceMock<MockIdpNetworkRequestManager>>(),
      std::move(mock_dns_request_ptr),
      static_cast<RenderFrameHostImpl&>(*main_rfh()));

  EXPECT_CALL(*mock_dns_request,
              SendRequest("_email-verification.example.com", _))
      .WillOnce(WithArgs<1>([](DnsRequest::DnsRequestCallback callback) {
        std::move(callback).Run(
            std::vector<std::string>{"iss=issuer.example.com"});
      }));

  base::test::TestFuture<void> dns_resolved;
  base::test::TestFuture<std::optional<EmailVerifier::Result>,
                         blink::mojom::EmailVerificationRequestResult,
                         base::TimeDelta>
      is_verifiable;
  request.CheckIfVerifiable("test@example.com", std::nullopt,
                            kDefaultBrandIconSize, dns_resolved.GetCallback(),
                            is_verifiable.GetCallback());
  EXPECT_TRUE(dns_resolved.Wait());
}

// Verifies that destroying `EmailVerificationRequest` inside
// `on_dns_resolved_callback` returns early without starting well-known fetches
// or accessing freed memory.
TEST_F(EmailVerificationRequestTest, DnsResolvedCallbackDestroysRequest) {
  base::HistogramTester histogram_tester;
  NavigateAndCommit(GURL("https://rp.example.com"));

  auto mock_network_manager_ptr =
      std::make_unique<StrictMock<MockEmailVerifierNetworkRequestManager>>();
  EXPECT_CALL(*mock_network_manager_ptr, FetchWellKnown).Times(0);
  auto mock_idp_network_manager_ptr =
      std::make_unique<StrictMock<MockIdpNetworkRequestManager>>();
  EXPECT_CALL(*mock_idp_network_manager_ptr, FetchWellKnown).Times(0);
  auto mock_dns_request_ptr = std::make_unique<StrictMock<MockDnsRequest>>();
  StrictMock<MockDnsRequest>* mock_dns_request = mock_dns_request_ptr.get();

  auto request = std::make_unique<EmailVerificationRequest>(
      std::move(mock_network_manager_ptr),
      std::move(mock_idp_network_manager_ptr), std::move(mock_dns_request_ptr),
      *RenderFrameHostImpl::From(main_rfh()));

  EXPECT_CALL(*mock_dns_request,
              SendRequest("_email-verification.example.com", _))
      .WillOnce(WithArgs<1>([](DnsRequest::DnsRequestCallback callback) {
        std::move(callback).Run(
            std::vector<std::string>{"iss=issuer.example.com"});
      }));

  StrictMock<base::MockCallback<EmailVerifier::IsVerifiableCallback>>
      is_verifiable_cb;
  EXPECT_CALL(is_verifiable_cb, Run).Times(0);
  bool dns_resolved = false;
  request->CheckIfVerifiable(
      "test@example.com", std::nullopt, kDefaultBrandIconSize,
      base::BindLambdaForTesting([&request, &dns_resolved]() {
        dns_resolved = true;
        request.reset();
      }),
      is_verifiable_cb.Get());
  EXPECT_TRUE(dns_resolved);
  EXPECT_FALSE(request);
  histogram_tester.ExpectTotalCount("Blink.Evp.Status.IsVerifiable", 0);
  histogram_tester.ExpectTotalCount("Blink.Evp.Timing.IsVerifiable", 0);
}

TEST_F(EmailVerificationRequestTest, DnsResolvedCallbackNotCalledOnDnsFailure) {
  NavigateAndCommit(GURL("https://rp.example.com"));

  auto mock_dns_request_ptr = std::make_unique<NiceMock<MockDnsRequest>>();
  NiceMock<MockDnsRequest>* mock_dns_request = mock_dns_request_ptr.get();
  EmailVerificationRequest request(
      std::make_unique<NiceMock<MockEmailVerifierNetworkRequestManager>>(),
      std::make_unique<NiceMock<MockIdpNetworkRequestManager>>(),
      std::move(mock_dns_request_ptr),
      static_cast<RenderFrameHostImpl&>(*main_rfh()));

  EXPECT_CALL(*mock_dns_request,
              SendRequest("_email-verification.example.com", _))
      .WillOnce(WithArgs<1>([](DnsRequest::DnsRequestCallback callback) {
        std::move(callback).Run(std::nullopt);
      }));

  base::test::TestFuture<void> dns_resolved;
  base::test::TestFuture<std::optional<EmailVerifier::Result>,
                         blink::mojom::EmailVerificationRequestResult,
                         base::TimeDelta>
      is_verifiable;
  request.CheckIfVerifiable("test@example.com", std::nullopt,
                            kDefaultBrandIconSize, dns_resolved.GetCallback(),
                            is_verifiable.GetCallback());
  EXPECT_FALSE(is_verifiable.Get<0>().has_value());
  EXPECT_FALSE(dns_resolved.IsReady());
}

TEST(EmailVerificationRequestStaticTest, ValidEmail) {
  EXPECT_EQ(GetDomainFromEmail("test@example.com"), "example.com");
}

TEST(EmailVerificationRequestStaticTest, ValidEmailUppercaseDomain) {
  EXPECT_EQ(GetDomainFromEmail("test@EXAMPLE.COM"), "example.com");
}

TEST(EmailVerificationRequestStaticTest, ValidEmailWithSubdomain) {
  EXPECT_EQ(GetDomainFromEmail("test@mail.example.com"), "mail.example.com");
}

TEST(EmailVerificationRequestStaticTest, EmptyEmail) {
  EXPECT_EQ(GetDomainFromEmail(""), std::nullopt);
}

TEST(EmailVerificationRequestStaticTest, NoAtSign) {
  EXPECT_EQ(GetDomainFromEmail("testexample.com"), std::nullopt);
}

TEST(EmailVerificationRequestStaticTest, NoDomain) {
  EXPECT_EQ(GetDomainFromEmail("test@"), std::nullopt);
}

TEST(EmailVerificationRequestStaticTest, NoUsername) {
  EXPECT_EQ(GetDomainFromEmail("@example.com"), std::nullopt);
}

TEST(EmailVerificationRequestStaticTest, NotADomain) {
  EXPECT_EQ(GetDomainFromEmail("user@e x a m p l e"), std::nullopt);
}

TEST(EmailVerificationRequestStaticTest, MultipleAtSigns) {
  EXPECT_EQ(GetDomainFromEmail("test@test@example.com"), "example.com");
}

}  // namespace content::webid
