# Crypto Manifest

This document describes which cryptographic primitives, constructions, and
protocols Chromium uses, where to find their implementations, and under what
circumstances they are used. The overarching goal of this doc is to answer a
common question: "which cryptography does Chromium use?"

The exact definitions of "primitive", "construction", and "protocol" are murky.
When one of these objects has multiple names, all the applicable names are
listed here, for ease of searching.

This document is still being drafted so it is very incomplete.

Each section is structured like so:

### Name

* Implementations: list of links to implementations of this thing
* Aliases: list of other names for this thing
* Deprecated: whether we forbid new uses; default no, if not specified
* Recommended: whether we encourage new protocols to use this; default no, if
  not specified
* Used: what it is used for in Chromium. "Pervasively" means it has too many
  uses to list them individually.
* Standard: which document specifies _Chromium's implementation of_ this thing;
  may not be the latest public standard if we implemented an earlier version.

## Hash Functions

### SHA-1

* Implementations: [boringssl][boringssl]
* Aliases: SHA1
* Deprecated: yes
* Used: pervasively ([list](obsolete/sha1.h))
* Standard: [FIPS 180-4][fips-180-4]

### SHA-256

* Implementations: [boringssl][boringssl]
* Aliases: SHA256
* Recommended: yes
* Used: pervasively (including TLS)
* Standard: [FIPS 180-4][fips-180-4]

### SHA-384

* Implementations: [boringssl][boringssl]
* Aliases: SHA384
* Used: pervasively (including TLS)
* Standard: [FIPS 180-4][fips-180-4]

### SHA-512

* Implementations: [boringssl][boringssl]
* Aliases: SHA512
* Recommended: yes
* Used: pervasively
* Standard: [FIPS 180-4][fips-180-4]

### MD5

* Implementations: [boringssl][boringssl]
* Used: pervasively ([list](obsolete/md5.h))
* Deprecated: yes
* Standard: [RFC 1321][rfc-1321]

### MD4

* Implementations: [boringssl][boringssl]
* Used: NTLMv1 support ([source](../net/ntlm/ntlm.cc))
* Deprecated: yes
* Standard [RFC 1320][rfc-1320]

## Symmetric Encryption

## Symmetric Signatures

### HMAC-SHA-1

* Implementations: [boringssl][boringssl], [webrtc][webrtc-hmac]
* Aliases: HMAC-SHA1, HS1
* Deprecated: yes
* Used: TLS 1.2 CBC cipher suites, WebCrypto
  ([source](../components/webcrypto/algorithms/hmac.cc)), WebRTC SRTP (via
  [libsrtp](../third_party/libsrtp)) and STUN
  ([source](../third_party/webrtc/api/transport/stun.cc)), ChromeOS ONC
  decryption ([source](../chromeos/components/onc/onc_utils.cc)), ChromeOS
  parent access codes
  ([source](../chrome/browser/ash/child_accounts/parent_access_code/authenticator.cc))
* Standard: [RFC 2104][rfc-2104], [FIPS 198-1][fips-198-1]

### HMAC-SHA-256

* Implementations: [boringssl][boringssl], [webrtc][webrtc-hmac],
  [unrar][unrar-hmac], Android JCA (used in
  [WebappAuthenticator](../chrome/android/java/src/org/chromium/chrome/browser/webapps/WebappAuthenticator.java)
  and
  [PackageHash](../components/installedapp/android/java/src/org/chromium/components/installedapp/PackageHash.java)),
  NSS (used on ChromeOS in
  [platform_keys_service_nss.cc](../chrome/browser/ash/platform_keys/platform_keys_service_nss.cc))
* Aliases: HMAC-SHA256, HS256, HmacSHA256
* Recommended: yes
* Used: pervasively (including TLS, WebCrypto, Sync, FIDO/WebAuthn, and WebRTC
  STUN)
* Standard: [RFC 2104][rfc-2104], [FIPS 198-1][fips-198-1]

### HMAC-SHA-384

* Implementations: [boringssl][boringssl]
* Aliases: HMAC-SHA384, HS384
* Used: TLS, WebCrypto ([source](../components/webcrypto/algorithms/hmac.cc))
* Standard: [RFC 2104][rfc-2104], [FIPS 198-1][fips-198-1]

### HMAC-SHA-512

* Implementations: [boringssl][boringssl]
* Aliases: HMAC-SHA512, HS512
* Used: WebCrypto ([source](../components/webcrypto/algorithms/hmac.cc)),
  enterprise device trust attestation
  ([source](../components/enterprise/device_trust/core/attestation/browser_attestation_service.cc))
* Standard: [RFC 2104][rfc-2104], [FIPS 198-1][fips-198-1]

### HMAC-MD5

* Implementations: [boringssl][boringssl]
* Deprecated: yes
* Used: NTLMv2 support ([source](../net/ntlm/ntlm.cc))
* Standard: [RFC 2104][rfc-2104]

## Asymmetric Encryption

## Asymmetric Signatures

## Key Exchange

## Other

[boringssl]: ../third_party/boringssl
[fips-180-4]: https://csrc.nist.gov/pubs/fips/180-4/upd1/final
[fips-198-1]: https://csrc.nist.gov/pubs/fips/198-1/final
[rfc-1320]: https://www.rfc-editor.org/info/rfc1320/
[rfc-1321]: https://www.rfc-editor.org/info/rfc1321/
[rfc-2104]: https://www.rfc-editor.org/info/rfc2104/
[unrar-hmac]: ../third_party/unrar/src/crypt5.cpp
[webrtc-hmac]: ../third_party/webrtc/rtc_base/message_digest.cc
