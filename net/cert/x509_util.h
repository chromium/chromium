// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef NET_CERT_X509_UTIL_H_
#define NET_CERT_X509_UTIL_H_

#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "base/memory/raw_span.h"
#include "base/memory/scoped_refptr.h"
#include "base/time/time.h"
#include "crypto/sign.h"
#include "net/base/hash_value.h"
#include "net/base/net_export.h"
#include "net/cert/x509_certificate.h"
#include "third_party/boringssl/src/include/openssl/base.h"
#include "third_party/boringssl/src/include/openssl/pool.h"
#include "third_party/boringssl/src/pki/parsed_certificate.h"

namespace net {

namespace x509_util {

// Convert a vector of bytes into X509Certificate objects.
// This will silently drop all input that does not parse, so be careful using
// this.
NET_EXPORT net::CertificateList ConvertToX509CertificatesIgnoreErrors(
    const std::vector<std::vector<uint8_t>>& certs_bytes);

// Parse all certificiates with default parsing options. Return those that
// parse.
// This will silently drop all certs with parsing errors, so be careful using
// this.
NET_EXPORT bssl::ParsedCertificateList ParseAllValidCerts(
    const CertificateList& x509_certs);

// Supported digest algorithms for signing certificates.
enum DigestAlgorithm { DIGEST_SHA256 };

// Adds a RFC 5280 Time value to the given CBB.
NET_EXPORT bool CBBAddTime(CBB* cbb, base::Time time);

// Adds an X.509 name to |cbb|. The name is determined by parsing |name| as
// a comma-separated list of type=value pairs, such as "O=Organization,
// CN=Common Name".
//
// WARNING: This function does not implement the full RFC 4514 syntax for
// distinguished names. It should only be used if |name| is a constant
// value, rather than programmatically constructed. If programmatic support
// is needed, this input should be replaced with a richer type.
NET_EXPORT bool AddName(CBB* cbb, std::string_view name);

// Generate a 'tls-server-end-point' channel binding based on the specified
// certificate. Channel bindings are based on RFC 5929.
NET_EXPORT_PRIVATE bool GetTLSServerEndPointChannelBinding(
    const X509Certificate& certificate,
    std::string* token);

// Creates a certificate which cannot be used: a random private key is
// generated, then a self-signed certificate using that private key is created
// and the private key is discarded. The resulting cert can never be used to
// actually authenticate anything because the private key is unknown, so this
// function is only useful for test and demonstration purposes.
//
// |subject| specifies the subject and issuer names as in AddName() - a string
// consisting of a very small subset of the X.509 DN syntax. All fields of the
// cert that are not specified here are hardcoded. The certificate's lifetime is
// always from 5 minutes ago to 1 hour from now.
NET_EXPORT std::vector<uint8_t> CreateUnusableCert(std::string_view subject);

struct NET_EXPORT Extension {
  Extension(base::span<const uint8_t> oid,
            bool critical,
            base::span<const uint8_t> contents);
  ~Extension();
  Extension(const Extension&);

  base::raw_span<const uint8_t> oid;
  bool critical;
  base::raw_span<const uint8_t> contents;
};

// Create a certificate signed by |issuer_key| and write it to |der_encoded|.
//
// |subject| and |issuer| specify names as in AddName(). If you want to create
// a self-signed certificate, see |CreateSelfSignedCert|.
NET_EXPORT bool CreateCert(EVP_PKEY* subject_key,
                           DigestAlgorithm digest_alg,
                           std::string_view subject,
                           uint32_t serial_number,
                           base::Time not_valid_before,
                           base::Time not_valid_after,
                           const std::vector<Extension>& extension_specs,
                           std::string_view issuer,
                           EVP_PKEY* issuer_key,
                           std::string* der_encoded);

// Creates a self-signed certificate from a provided key, using the specified
// hash algorithm.
//
// |subject| specifies the subject and issuer names as in AddName().
NET_EXPORT bool CreateSelfSignedCert(
    EVP_PKEY* key,
    DigestAlgorithm alg,
    std::string_view subject,
    uint32_t serial_number,
    base::Time not_valid_before,
    base::Time not_valid_after,
    const std::vector<Extension>& extension_specs,
    std::string* der_cert);

// Returns a CRYPTO_BUFFER_POOL for deduplicating certificates.
NET_EXPORT CRYPTO_BUFFER_POOL* GetBufferPool();

// Creates a CRYPTO_BUFFER in the same pool returned by GetBufferPool.
NET_EXPORT bssl::UniquePtr<CRYPTO_BUFFER> CreateCryptoBuffer(
    base::span<const uint8_t> data);

// Creates a CRYPTO_BUFFER in the same pool returned by GetBufferPool.
NET_EXPORT bssl::UniquePtr<CRYPTO_BUFFER> CreateCryptoBuffer(
    std::string_view data);

// Overload with no definition, to disallow creating a CRYPTO_BUFFER from a
// char* due to std::string_view implicit ctor.
NET_EXPORT bssl::UniquePtr<CRYPTO_BUFFER> CreateCryptoBuffer(
    const char* invalid_data);

// Creates a CRYPTO_BUFFER in the same pool returned by GetBufferPool backed by
// |data| without copying. |data| must be immutable and last for the lifetime
// of the address space.
NET_EXPORT bssl::UniquePtr<CRYPTO_BUFFER>
CreateCryptoBufferFromStaticDataUnsafe(base::span<const uint8_t> data);

// Returns a vector containing new references to the same buffers.
NET_EXPORT std::vector<bssl::UniquePtr<CRYPTO_BUFFER>> DupCryptoBuffers(
    base::span<const bssl::UniquePtr<CRYPTO_BUFFER>> buffers);

// Compares two CRYPTO_BUFFERs and returns true if they have the same contents.
NET_EXPORT bool CryptoBufferEqual(const CRYPTO_BUFFER* a,
                                  const CRYPTO_BUFFER* b);

// Returns a std::string_view pointing to the data in |buffer|.
NET_EXPORT std::string_view CryptoBufferAsStringPiece(
    const CRYPTO_BUFFER* buffer);

// Returns a span pointing to the data in |buffer|.
NET_EXPORT base::span<const uint8_t> CryptoBufferAsSpan(
    const CRYPTO_BUFFER* buffer);

// Creates a new X509Certificate from the chain in |buffers|, which must have at
// least one element.
NET_EXPORT scoped_refptr<X509Certificate> CreateX509CertificateFromBuffers(
    const STACK_OF(CRYPTO_BUFFER) * buffers);

// Parses certificates from a PKCS#7 SignedData structure, appending them to
// |handles|. Returns true on success (in which case zero or more elements were
// added to |handles|) and false on error (in which case |handles| is
// unmodified).
NET_EXPORT bool CreateCertBuffersFromPKCS7Bytes(
    base::span<const uint8_t> data,
    std::vector<bssl::UniquePtr<CRYPTO_BUFFER>>* handles);

// Returns the default ParseCertificateOptions for the net stack.
NET_EXPORT bssl::ParseCertificateOptions DefaultParseCertificateOptions();

// Values for the Net.Certificate.SerialNumberType histogram. These values are
// persisted to logs. Entries should not be renumbered and numeric values should
// never be reused.
// LINT.IfChange(SerialNumberType)
enum class SerialNumberType {
  kPositive = 0,
  kZero = 1,
  kNegative = 2,
  kInvalid = 3,
  kMaxValue = kInvalid,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/net/enums.xml:NetCertificateSerialNumberType)

// Values for the Net.Certificate.RdnAttributeOrder.* histograms. These values
// are persisted to logs. Entries should not be renumbered and numeric values
// should never be reused.
// LINT.IfChange(RdnAttributeOrder)
enum class RdnAttributeOrder {
  // Every RDN contains exactly one attribute.
  kAllSingleValued = 0,
  // At least one RDN contains multiple attributes, and all such RDNs are
  // sorted in DER SET OF order.
  kMultiValuedSorted = 1,
  // At least one RDN is not sorted in DER SET OF order.
  kMultiValuedUnsorted = 2,
  kMaxValue = kMultiValuedUnsorted,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/net/enums.xml:NetCertificateRdnAttributeOrder)

// Parses a certificate from `cert_buffer` with
// `DefaultParseCertificateOptions()` and records histograms on the certificate.
NET_EXPORT std::shared_ptr<const bssl::ParsedCertificate>
CreateParsedCertificate(bssl::UniquePtr<CRYPTO_BUFFER> cert_buffer,
                        bssl::CertErrors* errors);

// Returns the SHA-256 hash of the SubjectPublicKeyInfo of the certificate in
// |buffer|. CHECK-fails if |buffer| is not a valid certificate, so don't use
// this to parse certificates in production code.
NET_EXPORT SHA256HashValue CalculateSha256SpkiHash(const CRYPTO_BUFFER* buffer);

// Creates a `crypto::sign::Verifier` using the public key from `certificate`,
// checking that the digitalSignature key usage bit is present (if the
// keyUsage extension is present). Returns `std::nullopt` on certificate or key
// usage error. `signature_algorithm` must be compatible with `certificate`'s
// public key (CHECKed by `crypto::sign::Verifier`).
NET_EXPORT std::optional<crypto::sign::Verifier>
CreateSignatureVerifierWithCertificate(
    crypto::sign::SignatureKind signature_algorithm,
    base::span<const uint8_t> signature,
    const CRYPTO_BUFFER* certificate);

// Returns true if the signature on the certificate is RSASSA-PKCS1-v1_5 with
// SHA-1.
NET_EXPORT_PRIVATE bool HasRsaPkcs1Sha1Signature(
    const CRYPTO_BUFFER* cert_buffer);

// Given a DER-encoded OID or Relative-OID, appends a single OID component and
// returns the result.
NET_EXPORT std::vector<uint8_t> AppendOidComponent(
    base::span<const uint8_t> oid,
    uint64_t component);

// Given a DER-encoded OID or relative OID that starts with |base|, returns the
// single component of the OID that follows base. Returns nullopt if |oid| does
// not start with |base|, if the bytes are not well-formed after |base|, if it
// does not contain exactly one component following |base|, or if the single
// component does not fit in a uint64_t.
//
// This function performs steps 1 thru 3 of the procedure described in
// https://www.ietf.org/archive/id/draft-davidben-tls-merkle-tree-certs-09.html#section-8.1
NET_EXPORT std::optional<uint64_t> LastOidComponentFromBase(
    base::span<const uint8_t> oid,
    base::span<const uint8_t> base);

// Given a DER-encoded relative OID, returns a struct containing the span of
// the encoded base OID (the input OID with the last component removed), and
// the integer value of the last component. If the input `oid` only contains
// one component, the base_id returned will be empty. Returns nullopt on error.
struct NET_EXPORT BaseOidAndComponent {
  // The base id of `oid`, referring to memory in the `oid` that was passed into
  // SplitLastOidComponent. This is not guaranteed to be valid DER.
  base::raw_span<const uint8_t> base_id;

  // The last component of `oid`, in integer form.
  uint64_t last_component;
};
NET_EXPORT std::optional<BaseOidAndComponent> SplitLastOidComponent(
    base::span<const uint8_t> oid);

// Returns the textual representation of a DER-encoded Relative-OID.
NET_EXPORT std::string RelativeOidToString(
    base::span<const uint8_t> relative_oid);

// Converts the wire format of the trust anchor ID TLS extension (see
// https://www.ietf.org/archive/id/draft-ietf-tls-trust-anchor-ids-02.html#section-4.1)
// into a vector of trust anchor IDs. If the input is unparsable, returns an
// empty vector. Note that |wire_ids| should not include the 16-bit length for
// the whole list.
NET_EXPORT std::vector<std::vector<uint8_t>> ParseTlsTrustAnchorIDs(
    base::span<const uint8_t> wire_ids);

// Returns a string representation of the provided trust anchor IDs by
// stringifying each ID (using RelativeOidToString) and joining them with ", ".
NET_EXPORT std::string TrustAnchorIDsToString(
    const std::vector<std::vector<uint8_t>>& trust_anchor_ids);

NET_EXPORT std::vector<uint8_t> CreateMtcLandmarkGroupTrustAnchorID(
    base::span<const uint8_t> ca_id,
    uint16_t log_number,
    uint64_t landmark_number);

// Encodes a list of Trust Anchor IDs into a TLS wire format
// RequestedTrustAnchorList. The contents will be sorted so that the result is
// the same regardless of the input ordering. The output does not include the
// 16-bit length for the whole list.
NET_EXPORT std::vector<uint8_t> EncodeTlsRequestedTrustAnchorIDList(
    std::vector<std::vector<uint8_t>> trust_anchor_ids);

// Parses the DER-encoded certificate in |cert| and returns its Merkle Tree
// Certificate CA Trust Anchor ID (CA ID) if it is a valid MTC CA certificate,
// or std::nullopt if it is not an MTC CA certificate or fails to parse.
NET_EXPORT std::optional<std::vector<uint8_t>>
ExtractMtcTrustAnchorIdFromDERCert(base::span<const uint8_t> cert);

}  // namespace x509_util

}  // namespace net

#endif  // NET_CERT_X509_UTIL_H_
