// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef DEVICE_FIDO_DEVICE_RESPONSE_CONVERTER_H_
#define DEVICE_FIDO_DEVICE_RESPONSE_CONVERTER_H_

#include <stdint.h>

#include <optional>

#include "base/component_export.h"
#include "base/containers/span.h"
#include "base/memory/raw_ref.h"
#include "device/fido/authenticator_get_assertion_response.h"
#include "device/fido/authenticator_get_info_response.h"
#include "device/fido/authenticator_make_credential_response.h"
#include "device/fido/public/fido_constants.h"
#include "device/fido/public/fido_transport_protocol.h"

// Converts response from authenticators to CTAPResponse objects. If the
// response of the authenticator does not conform to format specified by the
// CTAP protocol, null optional is returned.
namespace device {

// Parses response code from response received from the authenticator. If
// unknown response code value is received, then CTAP2_ERR_OTHER is returned.
COMPONENT_EXPORT(DEVICE_FIDO)
CtapDeviceResponseCode GetResponseCode(base::span<const uint8_t> buffer);

// Converts |cbor| to an |AuthenticatorMakeCredentialResponse| using map keys
// that conform to format of attestation object defined by the Webauthn spec:
// https://w3c.github.io/webauthn/#fig-attStructs
COMPONENT_EXPORT(DEVICE_FIDO)
std::optional<AuthenticatorMakeCredentialResponse>
ReadCTAPMakeCredentialResponse(FidoTransportProtocol transport_used,
                               const std::optional<cbor::Value>& cbor);

// Converts |cbor|, the response to an |AuthenticatorGetAssertion| /
// |AuthenticatorGetNextAssertion| request, to an
// |AuthenticatorGetAssertionResponse|.
COMPONENT_EXPORT(DEVICE_FIDO)
std::optional<AuthenticatorGetAssertionResponse> ReadCTAPGetAssertionResponse(
    FidoTransportProtocol transport_used,
    const std::optional<cbor::Value>& cbor);

// De-serializes CBOR encoded response to AuthenticatorGetInfo request to
// AuthenticatorGetInfoResponse object.
COMPONENT_EXPORT(DEVICE_FIDO)
std::optional<AuthenticatorGetInfoResponse> ReadCTAPGetInfoResponse(
    base::span<const uint8_t> buffer);

// CBORPathPredicate takes a span of CBOR `Value`s that are map keys and
// returns true if the string at that location may validly be truncated.
// For example, the path of the string "bar" in {"x": {"y": "foo",
// "z": "bar"}} is ["x", "z"].
//
// It's a function pointer rather than a callback to emphasise that the result
// should be stateless and based only on the static structure of the expected
// message.
using CBORPathPredicate =
    bool (*)(base::span<const base::raw_ref<const cbor::Value>> path);

// Repairs truncated UTF-8 strings in `in` in-place at paths permitted by
// `predicate`. Returns true if all `INVALID_UTF8` values in `in` were
// successfully repaired (or none were present), and false if any `INVALID_UTF8`
// value could not be repaired or was not permitted by `predicate`, or if an
// unsupported map key type was encountered. When false is returned, `in` may be
// in a partially mutated state.
[[nodiscard]] COMPONENT_EXPORT(DEVICE_FIDO) bool FixInvalidUTF8(
    cbor::Value& in,
    CBORPathPredicate predicate);

// Converts |in| to the equivalent |PINUVAuthProtocol|.
std::optional<PINUVAuthProtocol> ToPINUVAuthProtocol(int64_t in);

// Returns a copy of a CTAP get assertion response with its sensitive fields
// redacted.
COMPONENT_EXPORT(DEVICE_FIDO)
cbor::Value RedactCtapGetAssertionResponse(const cbor::Value& cbor);

}  // namespace device

#endif  // DEVICE_FIDO_DEVICE_RESPONSE_CONVERTER_H_
