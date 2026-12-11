// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_WEBAUTH_CLIENT_CAPABILITIES_H_
#define CONTENT_BROWSER_WEBAUTH_CLIENT_CAPABILITIES_H_

#include <array>
#include <string_view>

// https://w3c.github.io/webauthn/#enumdef-clientcapability
namespace content::client_capabilities {

// This is the subset of client capabilities computed by the browser. See also
// //third_party/blink/renderer/modules/credentialmanagement/public_key_credential.cc.
inline constexpr char kConditionalCreate[] = "conditionalCreate";
inline constexpr char kConditionalGet[] = "conditionalGet";
inline constexpr char kConditionalPassiveGet[] = "conditionalPassiveGet";
inline constexpr char kHybridTransport[] = "hybridTransport";
inline constexpr char kPasskeyPlatformAuthenticator[] =
    "passkeyPlatformAuthenticator";
inline constexpr char kUserVerifyingPlatformAuthenticator[] =
    "userVerifyingPlatformAuthenticator";
inline constexpr char kRelatedOrigins[] = "relatedOrigins";
inline constexpr char kImmediateGet[] = "immediateGet";
inline constexpr char kSignalAllAcceptedCredentials[] =
    "signalAllAcceptedCredentials";
inline constexpr char kSignalCurrentUserDetails[] = "signalCurrentUserDetails";
inline constexpr char kSignalUnknownCredential[] = "signalUnknownCredential";

// All capabilities always reported by the browser (excludes feature-gated
// capabilities such as kConditionalPassiveGet).
inline constexpr auto kAll = std::to_array<std::string_view>({
    kConditionalCreate,
    kConditionalGet,
    kHybridTransport,
    kImmediateGet,
    kPasskeyPlatformAuthenticator,
    kRelatedOrigins,
    kSignalAllAcceptedCredentials,
    kSignalCurrentUserDetails,
    kSignalUnknownCredential,
    kUserVerifyingPlatformAuthenticator,
});

}  // namespace content::client_capabilities

#endif  // CONTENT_BROWSER_WEBAUTH_CLIENT_CAPABILITIES_H_
