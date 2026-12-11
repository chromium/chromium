// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef NET_CERT_CT_SCT_TO_STRING_H_
#define NET_CERT_CT_SCT_TO_STRING_H_

#include <stdint.h>

#include <string>

#include "net/base/net_export.h"
#include "net/cert/sct_status_flags.h"
#include "net/cert/signed_certificate_timestamp.h"

// Functions for converting non-string attributes of
// net::ct::SignedCertificateTimestamp and net::ct::SCTVerifyStatus values to
// strings.
namespace net::ct {

// The |signature_scheme| arguments below are TLS SignatureScheme code points,
// as stored in DigitallySigned::signature_scheme.

// TODO(crbug.com/592722099): HashAlgorithmToString() and
// SignatureAlgorithmToString() only remain for the DevTools protocol's
// Network.SignedCertificateTimestamp `hashAlgorithm` and `signatureAlgorithm`
// fields. Switch DevTools to SignatureSchemeToString(), then remove both
// functions.

// Returns a textual representation of the hash algorithm in
// |signature_scheme|, or "Unknown" if the scheme is not one that
// CTLogVerifier implements.
NET_EXPORT const std::string HashAlgorithmToString(uint16_t signature_scheme);

// Returns a textual representation of |origin|.
NET_EXPORT const std::string OriginToString(
    SignedCertificateTimestamp::Origin origin);

// Returns a textual representation of the signature algorithm in
// |signature_scheme|, or "Unknown" if the scheme is not one that
// CTLogVerifier implements.
NET_EXPORT const std::string SignatureAlgorithmToString(
    uint16_t signature_scheme);

// Returns BoringSSL's name for |signature_scheme| (e.g. "ecdsa_sha256"), or
// the code point in hex (e.g. "0x0000") if BoringSSL has no name for it.
NET_EXPORT const std::string SignatureSchemeToString(uint16_t signature_scheme);

// Returns a textual representation of |status|.
NET_EXPORT const std::string StatusToString(SCTVerifyStatus status);

}  // namespace net::ct

#endif  // NET_CERT_CT_SCT_TO_STRING_H_
