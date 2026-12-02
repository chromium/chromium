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

### AES-128-GCM

* Implementations: [boringssl][boringssl]
* Aliases: `AEAD_AES_128_GCM`, AES128-GCM
* Recommended: yes
* Used: pervasively (including TLS, QUIC, WebRTC/SRTP, WebCrypto, HPKE, Web Push)
* Standard: [FIPS 197][fips-197], [NIST SP 800-38D][nist-sp-800-38d], [RFC 5116][rfc-5116]

### AES-256-GCM

* Implementations: [boringssl][boringssl]
* Aliases: `AEAD_AES_256_GCM`, AES256-GCM
* Used: pervasively (including TLS, QUIC, WebRTC/SRTP, WebCrypto, HPKE, OS Crypt, Sync, WebAuthn/FIDO)
* Standard: [FIPS 197][fips-197], [NIST SP 800-38D][nist-sp-800-38d], [RFC 5116][rfc-5116]

### AES-256-GCM-SIV

* Implementations: [boringssl][boringssl]
* Aliases: `AEAD_AES_256_GCM_SIV`, AES256-GCM-SIV
* Used: macOS WebAuthn credential metadata ([source](../device/fido/mac/credential_metadata.cc)), enterprise network chunked encryption ([source](../services/network/enterprise/encryption/chunked_encryptor.cc))
* Standard: [RFC 8452][rfc-8452]

### ChaCha20-Poly1305

* Implementations: [boringssl][boringssl]
* Aliases: `AEAD_CHACHA20_POLY1305`
* Used: pervasively (including TLS, QUIC, WebCrypto, HPKE, Sync, encrypted reporting)
* Standard: [RFC 8439][rfc-8439]

### ChaCha20

* Implementations: [boringssl][boringssl]
* Used: QUIC header protection ([source](../net/third_party/quiche/src/quiche/quic/core/crypto/chacha_base_encrypter.cc)), `shell-encryption` PRNG ([source](../third_party/shell-encryption/src/prng/chacha_prng_util.cc))
* Standard: [RFC 8439][rfc-8439]

### AES-128-CTR-HMAC-SHA256

* Implementations: [boringssl][boringssl]
* Used: encrypted messages ([source](../components/encrypted_messages/message_encrypter.cc)), Android tab state encryption ([source](../chrome/browser/tab/payload_util.cc))
* Standard: none (BoringSSL-specific AEAD construction; see [aead.h](../third_party/boringssl/src/include/openssl/aead.h))

### AES-128-CBC

* Implementations: [boringssl][boringssl], [pdfium][pdfium-aes], [ffmpeg][ffmpeg-aes]
* Aliases: AES128-CBC
* Deprecated: yes
* Used: pervasively (including TLS 1.2, WebCrypto, OS Crypt on Linux/macOS, Sync/Nigori, HLS, CENC `cbcs`, PDFium)
* Standard: [FIPS 197][fips-197], [NIST SP 800-38A][nist-sp-800-38a]

### AES-256-CBC

* Implementations: [boringssl][boringssl], [pdfium][pdfium-aes]
* Aliases: AES256-CBC
* Deprecated: yes
* Used: TLS 1.2, WebCrypto ([source](../components/webcrypto/algorithms/aes_cbc.cc)), FIDO CTAP2 PIN protocol ([source](../device/fido/pin_internal.cc)), HLS ([source](../media/formats/hls/media_segment.cc)), enterprise device trust attestation ([source](../components/enterprise/device_trust/core/attestation/browser_attestation_service.cc)), ChromeOS ONC ([source](../chromeos/components/onc/onc_utils.cc)), PDFium ([source](../third_party/pdfium/core/fpdfapi/parser/cpdf_crypto_handler.cpp))
* Standard: [FIPS 197][fips-197], [NIST SP 800-38A][nist-sp-800-38a]

### AES-128-CTR

* Implementations: [boringssl][boringssl], [ffmpeg][ffmpeg-aes-ctr]
* Aliases: AES128-CTR
* Deprecated: yes
* Used: WebCrypto ([source](../components/webcrypto/algorithms/aes_ctr.cc)), WebRTC/SRTP ([source](../third_party/libsrtp/crypto/cipher/aes_icm_ossl.c)), WebRTC SFrame ([source](../third_party/sframe/src/src/crypto_boringssl.cpp)), Cast Streaming ([source](../third_party/openscreen/src/cast/streaming/impl/frame_crypto.cc)), media CENC decryption ([source](../media/cdm/cenc_decryptor.cc) and FFmpeg), ChromeOS Fast Pair ([source](../ash/quick_pair/fast_pair_handshake/fast_pair_encryption.cc))
* Standard: [FIPS 197][fips-197], [NIST SP 800-38A][nist-sp-800-38a]

### AES-256-CTR

* Implementations: [boringssl][boringssl]
* Aliases: AES256-CTR
* Deprecated: yes
* Used: WebCrypto ([source](../components/webcrypto/algorithms/aes_ctr.cc)), WebRTC SFrame ([source](../third_party/sframe/src/src/crypto_boringssl.cpp)), ChromeOS token encryption ([source](../chrome/browser/device_identity/chromeos/token_encryptor.cc)), Nearby Share certificates ([source](../chrome/browser/nearby_sharing/certificates/nearby_share_private_certificate.cc)), ChromeOS Private Membership ([source](../third_party/private_membership/src/internal/aes_ctr_256_with_fixed_iv.cc))
* Standard: [FIPS 197][fips-197], [NIST SP 800-38A][nist-sp-800-38a]

### AES-ECB

* Implementations: [boringssl][boringssl]
* Aliases: AES-128-ECB, AES-256-ECB
* Deprecated: yes
* Used: QUIC header protection ([source](../net/third_party/quiche/src/quiche/quic/core/crypto/aes_base_encrypter.cc)), FIDO caBLE v2 EID encryption ([source](../device/fido/cable/v2_handshake.cc)), ChromeOS Fast Pair ([source](../ash/quick_pair/fast_pair_handshake/fast_pair_encryption.cc))
* Standard: [FIPS 197][fips-197], [NIST SP 800-38A][nist-sp-800-38a]

### AES-KW

* Implementations: [boringssl][boringssl]
* Aliases: AES-128-KW, AES-256-KW, AES Key Wrap
* Deprecated: yes
* Used: WebCrypto ([source](../components/webcrypto/algorithms/aes_kw.cc))
* Standard: [RFC 3394][rfc-3394]

### 3DES

* Implementations: [boringssl][boringssl], NSS
* Aliases: 3DES-CBC, DES-EDE3-CBC, Triple DES, TDES
* Deprecated: yes
* Used: PKCS#12 support ([ARC cert store](../chrome/browser/ash/arc/enterprise/cert_store/arc_cert_installer_utils.cc), [NSS PKCS#12](../net/third_party/mozilla_security_manager/nsPKCS12Blob.cpp))
* Standard: [NIST SP 800-67][nist-sp-800-67]

### DES

* Implementations: [boringssl][boringssl], NSS
* Aliases: DES-ECB, DES-CBC
* Deprecated: yes
* Used: NTLMv1 support ([source](../net/ntlm/ntlm.cc)), NSS PKCS#12 support ([source](../net/third_party/mozilla_security_manager/nsPKCS12Blob.cpp))
* Standard: [FIPS 46-3][fips-46-3]

### RC2

* Implementations: [boringssl][boringssl], NSS
* Aliases: RC2-CBC, RC2-40-CBC, RC2-128-CBC
* Deprecated: yes
* Used: PKCS#12 support ([ARC cert store](../chrome/browser/ash/arc/enterprise/cert_store/arc_cert_installer_utils.cc), [NSS PKCS#12](../net/third_party/mozilla_security_manager/nsPKCS12Blob.cpp))
* Standard: [RFC 2268][rfc-2268]

### RC4

* Implementations: [pdfium][pdfium-rc4], NSS
* Aliases: ARC4, ARCFOUR
* Deprecated: yes
* Used: encrypted PDF support ([source](../third_party/pdfium/core/fpdfapi/parser/cpdf_crypto_handler.cpp)), NSS PKCS#12 support ([source](../net/third_party/mozilla_security_manager/nsPKCS12Blob.cpp))
* Standard: none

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
[ffmpeg-aes]: ../third_party/ffmpeg/libavutil/aes.c
[ffmpeg-aes-ctr]: ../third_party/ffmpeg/libavutil/aes_ctr.c
[fips-46-3]: https://csrc.nist.gov/pubs/fips/46-3/final
[fips-180-4]: https://csrc.nist.gov/pubs/fips/180-4/upd1/final
[fips-197]: https://csrc.nist.gov/pubs/fips/197/upd1/final
[fips-198-1]: https://csrc.nist.gov/pubs/fips/198-1/final
[nist-sp-800-38a]: https://csrc.nist.gov/pubs/sp/800/38/a/final
[nist-sp-800-38d]: https://csrc.nist.gov/pubs/sp/800/38/d/final
[nist-sp-800-67]: https://csrc.nist.gov/pubs/sp/800/67/r2/final
[pdfium-aes]: ../third_party/pdfium/core/fdrm/fx_crypt_aes.cpp
[pdfium-rc4]: ../third_party/pdfium/core/fdrm/fx_crypt.cpp
[rfc-1320]: https://www.rfc-editor.org/info/rfc1320/
[rfc-1321]: https://www.rfc-editor.org/info/rfc1321/
[rfc-2104]: https://www.rfc-editor.org/info/rfc2104/
[rfc-2268]: https://www.rfc-editor.org/info/rfc2268/
[rfc-3394]: https://www.rfc-editor.org/info/rfc3394/
[rfc-5116]: https://www.rfc-editor.org/info/rfc5116/
[rfc-8439]: https://www.rfc-editor.org/info/rfc8439/
[rfc-8452]: https://www.rfc-editor.org/info/rfc8452/
[unrar-hmac]: ../third_party/unrar/src/crypt5.cpp
[webrtc-hmac]: ../third_party/webrtc/rtc_base/message_digest.cc
