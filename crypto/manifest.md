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

### HPKE

* Implementations: [boringssl][boringssl]
* Aliases: Hybrid Public Key Encryption
* Recommended: yes
* Used: TLS Encrypted Client Hello (ECH)
  ([source](../net/socket/ssl_client_socket_impl.cc)), Oblivious HTTP (OHTTP)
  ([source](../services/network/oblivious_http_request_handler.cc), used by Safe
  Browsing real-time hash prefix lookups), Sync cross-user sharing
  ([source](../components/sync/nigori/cross_user_sharing_public_private_key_pair.cc)),
  sign-in hybrid encryption
  ([source](../components/signin/public/base/hybrid_encryption_key.cc)),
  variations state encryption in feedback reports
  ([source](../components/variations/net/variations_command_line.cc),
  [ChromeOS](../extensions/browser/api/feedback_private/feedback_service.cc)),
  Personal Context payload encryption with ML-KEM-768
  ([source](../components/personal_context/core/personal_context_key_manager.h)),
  Private Insights confidential compute encryption
  ([source](../components/private_insights), via
  [federated_compute](../third_party/federated_compute); replacing deprecated
  DWA / Private Metrics in
  [dwa_service.cc](../components/metrics/dwa/dwa_service.cc))
* Standard: [RFC 9180][rfc-9180]

### RSA-OAEP

* Implementations: [boringssl][boringssl]
* Aliases: RSAES-OAEP, `RSA_OAEP`, `RSA_OAEP_SHA1`, RSA-OAEP-256, RSA-OAEP-384,
  RSA-OAEP-512
* Used: WebCrypto ([source](../components/webcrypto/algorithms/rsa_oaep.cc)),
  Windows Credential Provider password recovery (with SHA-1, deprecated;
  [source](../chrome/credential_provider/gaiacp/password_recovery_manager.cc)),
  enterprise device trust attestation (with SHA-1, deprecated;
  [source](../components/enterprise/device_trust/core/attestation/crypto_utility.cc))
* Standard: [RFC 8017][rfc-8017]

### RSAES-PKCS1-v1.5

* Implementations: [boringssl][boringssl]
* Aliases: `RSAES-PKCS1-v1_5`, RSA-PKCS1-v1.5, `RSA_PKCS1_PADDING`
* Deprecated: yes
* Used: TLS 1.2 RSA key exchange
  ([source](../net/socket/ssl_client_socket_impl.cc))
* Standard: [RFC 8017][rfc-8017]

### ECIES

* Implementations: ChromeOS `easy_unlock` daemon (via D-Bus in
  [secure_message_delegate_impl.cc](../chromeos/ash/components/multidevice/secure_message_delegate_impl.cc))
  using [SecureMessage](../third_party/securemessage)
* Aliases: Elliptic Curve Integrated Encryption Scheme
* Deprecated: yes
* Used: ChromeOS DeviceSync / CryptAuth v2
  ([source](../chromeos/ash/services/device_sync/cryptauth_ecies_encryptor_impl.cc))
* Standard: none (custom P-256 ECDH + AES-256-CBC + HMAC-SHA-256 construction
  conceptually based on [SEC 1][sec-1])

### Web Push Message Encryption

* Implementations:
  [gcm_message_cryptographer.cc](../components/gcm_driver/crypto/gcm_message_cryptographer.cc)
  (using [boringssl][boringssl] primitives)
* Aliases: Web Push ECE, Message Encryption for Web Push
* Used: Web Push / GCM
  ([source](../components/gcm_driver/crypto/gcm_encryption_provider.cc),
  [RFC 8291 utility](../components/gcm_driver/crypto/rfc8291_util.cc)) and
  Chrome Sharing
  ([source](../components/sharing_message/sharing_channel_sender.cc))
* Standard: [RFC 8291][rfc-8291], [RFC 8188][rfc-8188]

## Asymmetric Signatures

### Ed25519

* Implementations: [boringssl][boringssl]
* Aliases: EdDSA (with Curve25519)
* Used: TLS, WebCrypto
  ([source](../components/webcrypto/algorithms/ed25519.cc)), Signed Web Bundles
  / Isolated Web Apps
  ([source](../components/web_package/signed_web_bundles/ed25519_signature.cc)),
  FIDO/WebAuthn ([source](../device/fido/public_key.cc)), Encrypted Reporting
  ([source](../components/reporting/encryption/primitives.cc)), HTTP Message
  Signatures for Subresource Integrity
  ([source](../services/network/public/cpp/sri_message_signatures.cc)), FedCM
  Email Verification Protocol (ephemeral holder keys when advertised, and
  `evt+jwt` verification, accepting `"Ed25519"` and deprecated `"EdDSA"`;
  [source](../content/browser/webid/delegation/email_verification_request.cc),
  [source](../content/browser/webid/delegation/evt_verifier.cc),
  [source](../content/browser/webid/delegation/jwt_signer.cc))
* Standard: [RFC 8032][rfc-8032]

### ECDSA (P-256)

* Implementations: [boringssl][boringssl], Android JCA (used in
  [AndroidKeyStore.java](../net/android/java/src/org/chromium/net/AndroidKeyStore.java),
  [WebApkVerifySignature.java](../components/webapk/android/libs/client/src/org/chromium/components/webapk/lib/client/WebApkVerifySignature.java),
  [BrowserKey.java](../components/enterprise/client_certificates/android/java/src/org/chromium/components/enterprise/client_certificates/BrowserKey.java),
  and
  [BrowserBoundKey.java](../components/payments/content/android/spc/java/src/org/chromium/components/payments/browser_binding/BrowserBoundKey.java)),
  Apple Security framework (used in
  [ssl_platform_key_mac.cc](../net/ssl/ssl_platform_key_mac.cc),
  [unexportable_key_apple.mm](apple/unexportable_key_apple.mm), and
  [util.mm](../device/fido/mac/util.mm)), Windows CNG (used in
  [ssl_platform_key_win.cc](../net/ssl/ssl_platform_key_win.cc) and
  [unexportable_key_win.cc](unexportable_key_win.cc)), NSS (used on
  Linux/ChromeOS in
  [ssl_platform_key_nss.cc](../net/ssl/ssl_platform_key_nss.cc) and
  [platform_keys_service_nss.cc](../chrome/browser/ash/platform_keys/platform_keys_service_nss.cc))
* Aliases: ES256, ECDSA-P256, secp256r1, prime256v1, SHA256withECDSA
* Used: pervasively (including TLS, X.509 certificates, Certificate
  Transparency, WebCrypto, FIDO/WebAuthn, CRX3, Signed Web Bundles,
  hardware-backed unexportable keys, WebRTC peer certificates
  ([source](../third_party/webrtc/rtc_base/openssl_key_pair.cc)), Trusted Vault
  recovery key store HSM certificates
  ([source](../components/trusted_vault/recovery_key_store_certificate.cc)),
  Private Insights endorsement verifying keys
  ([source](../components/private_insights/endorsement_options/contextual_cues_endorsement_options.txtpb),
  via [federated_compute](../third_party/federated_compute)), and FedCM
  Delegation (`ES256` ephemeral holder keys for SD-JWT `kb+jwt` and Email
  Verification Protocol;
  [source](../content/browser/webid/delegation/federated_sd_jwt_handler.cc),
  [source](../content/browser/webid/delegation/jwt_signer.cc))). ECDSA with
  SHA-1 is deprecated and only retained for legacy TLS 1.2 client certificates
  and WebCrypto.
* Standard: [FIPS 186-5][fips-186-5], [SEC 1][sec-1]

### ECDSA (P-384)

* Implementations: [boringssl][boringssl], Android JCA
  ([source](../net/ssl/ssl_platform_key_android.cc)), Apple Security framework
  ([source](../net/ssl/ssl_platform_key_mac.cc)), Windows CNG (used in
  [ssl_platform_key_win.cc](../net/ssl/ssl_platform_key_win.cc) and
  [unexportable_key_win.cc](unexportable_key_win.cc)), NSS
  ([source](../net/ssl/ssl_platform_key_nss.cc))
* Aliases: ES384, ECDSA-P384, secp384r1, SHA384withECDSA
* Used: TLS, X.509 certificates, WebCrypto
  ([source](../components/webcrypto/algorithms/ecdsa.cc)), FIDO enclave
  attestation (deprecated; [source](../device/fido/enclave/attestation.cc))
* Standard: [FIPS 186-5][fips-186-5], [SEC 1][sec-1]

### ECDSA (P-521)

* Implementations: [boringssl][boringssl], Android JCA
  ([source](../net/ssl/ssl_platform_key_android.cc)), Apple Security framework
  ([source](../net/ssl/ssl_platform_key_mac.cc)), Windows CNG
  ([source](../net/ssl/ssl_platform_key_win.cc)), NSS
  ([source](../net/ssl/ssl_platform_key_nss.cc))
* Aliases: ES512, ECDSA-P521, secp521r1, SHA512withECDSA
* Used: TLS client certificates, WebCrypto
  ([source](../components/webcrypto/algorithms/ecdsa.cc))
* Standard: [FIPS 186-5][fips-186-5], [SEC 1][sec-1]

### RSA-PSS

* Implementations: [boringssl][boringssl], Android JCA
  ([source](../net/ssl/ssl_platform_key_android.cc)), Apple Security framework
  ([source](../net/ssl/ssl_platform_key_mac.cc)), Windows CNG
  ([source](../net/ssl/ssl_platform_key_win.cc)), NSS
  ([source](../net/ssl/ssl_platform_key_nss.cc))
* Aliases: RSASSA-PSS, PS1, PS256, PS384, PS512
* Used: TLS 1.2 and TLS 1.3, X.509 certificates, QUIC
  ([source](../net/quic/crypto/proof_source_chromium.cc)), WebCrypto
  ([source](../components/webcrypto/algorithms/rsa_pss.cc)), 2-QWACs
  ([source](../net/cert/two_qwac.cc)), Chrome Remote Desktop host key signing
  ([source](../remoting/base/rsa_key_pair.cc)), FIDO enclave AMD SEV-SNP VCEK
  attestation root (deprecated;
  [source](../device/fido/enclave/attestation.cc))
* Standard: [RFC 8017][rfc-8017]

### RSA-PKCS1-v1.5

* Implementations: [boringssl][boringssl], Android JCA
  ([source](../net/ssl/ssl_platform_key_android.cc)), Apple Security framework
  ([source](../net/ssl/ssl_platform_key_mac.cc)), Windows CNG (used in
  [ssl_platform_key_win.cc](../net/ssl/ssl_platform_key_win.cc) and
  [unexportable_key_win.cc](unexportable_key_win.cc)), NSS (used in
  [ssl_platform_key_nss.cc](../net/ssl/ssl_platform_key_nss.cc) and
  [platform_keys_service_nss.cc](../chrome/browser/ash/platform_keys/platform_keys_service_nss.cc))
* Aliases: RSA-PKCS1, `RSASSA-PKCS1-v1_5`, RS1, RS256, RS384, RS512,
  SHA256withRSA
* Used: pervasively (including TLS 1.2, X.509 certificates, Certificate
  Transparency, WebCrypto
  ([source](../components/webcrypto/algorithms/rsa_ssa.cc)), CRX3
  ([source](../components/crx_file/crx_verifier.cc)), Cast device certificates
  ([source](../components/media_router/common/providers/cast/certificate/cast_cert_validator.cc)),
  FIDO/WebAuthn, cloud policy verification
  ([source](../components/policy/core/common/cloud/cloud_policy_validator.cc)),
  Trusted Vault recovery key store HSM certificates
  ([source](../components/trusted_vault/recovery_key_store_certificate.cc)),
  Chrome Remote Desktop host certificates
  ([source](../remoting/base/rsa_key_pair.cc)), WebRTC peer certificates
  ([source](../third_party/webrtc/rtc_base/openssl_key_pair.cc)), and FedCM
  Email Verification Protocol (`RS256` RSA-2048 holder keys when advertised,
  and `evt+jwt` verification;
  [source](../content/browser/webid/delegation/email_verification_request.cc),
  [source](../content/browser/webid/delegation/evt_verifier.cc))).
  RSA-PKCS1-v1.5 with SHA-1 is deprecated.
* Standard: [RFC 8017][rfc-8017]

### ML-DSA-44

* Implementations: [boringssl][boringssl], Android JCA
  ([source](../net/ssl/ssl_platform_key_android.cc)), Windows CNG
  ([source](../net/ssl/ssl_platform_key_win.cc)), NSS
  ([source](../net/ssl/ssl_platform_key_nss.cc))
* Aliases: MLDSA44, `MLDSA_44`
* Recommended: yes
* Used: Client Update Protocol (CUP)
  ([source](../components/client_update_protocol/cup.cc)), Network Time Tracker
  ([source](../components/network_time/network_time_tracker.cc)), TLS and X.509
  certificates, WebCrypto (experimental,
  [source](../components/webcrypto/algorithms/ml_dsa.cc)), FIDO/WebAuthn
  ([source](../device/fido/public_key.cc)), FedCM Email Verification Protocol
  ([source](../content/browser/webid/delegation/email_verification_request.cc),
  [source](../content/browser/webid/delegation/evt_verifier.cc),
  [source](../content/browser/webid/delegation/jwt_signer.cc))
* Standard: [FIPS 204][fips-204]

### ML-DSA-65

* Implementations: [boringssl][boringssl], Android JCA
  ([source](../net/ssl/ssl_platform_key_android.cc)), Windows CNG (used in
  [ssl_platform_key_win.cc](../net/ssl/ssl_platform_key_win.cc) and
  [unexportable_key_win.cc](unexportable_key_win.cc)), NSS
  ([source](../net/ssl/ssl_platform_key_nss.cc))
* Aliases: MLDSA65, `MLDSA_65`
* Used: TLS and X.509 certificates, WebCrypto (experimental,
  [source](../components/webcrypto/algorithms/ml_dsa.cc)), FIDO/WebAuthn
  ([source](../device/fido/public_key.cc)), FedCM Email Verification Protocol
  ([source](../content/browser/webid/delegation/email_verification_request.cc),
  [source](../content/browser/webid/delegation/evt_verifier.cc),
  [source](../content/browser/webid/delegation/jwt_signer.cc))
* Standard: [FIPS 204][fips-204]

### ML-DSA-87

* Implementations: [boringssl][boringssl], Android JCA
  ([source](../net/ssl/ssl_platform_key_android.cc)), Windows CNG
  ([source](../net/ssl/ssl_platform_key_win.cc)), NSS
  ([source](../net/ssl/ssl_platform_key_nss.cc))
* Aliases: MLDSA87, `MLDSA_87`
* Used: TLS and X.509 certificates, WebCrypto (experimental,
  [source](../components/webcrypto/algorithms/ml_dsa.cc)), FIDO/WebAuthn
  ([source](../device/fido/public_key.cc)), FedCM Email Verification Protocol
  ([source](../content/browser/webid/delegation/email_verification_request.cc),
  [source](../content/browser/webid/delegation/evt_verifier.cc),
  [source](../content/browser/webid/delegation/jwt_signer.cc))
* Standard: [FIPS 204][fips-204]

### RSA Blind Signatures

* Implementations: [`anonymous_tokens`][anonymous-tokens] (built on
  [boringssl][boringssl])
* Aliases: RSABSSA, RSA-BSSA, Partially Blind RSA Signatures
* Used: Private AI blind-signed authentication tokens
  ([source](../components/private_ai/phosphor/blind_sign_auth_factory_impl.cc))
  via QUICHE `BlindSignAuth` ([source](../net/third_party/quiche))
* Standard: [RFC 9474][rfc-9474],
  [draft-amjad-cfrg-partially-blind-rsa][draft-partially-blind-rsa]

## Key Exchange

### X25519

* Implementations: [boringssl][boringssl]
* Aliases: Curve25519
* Used: pervasively (including TLS, QUIC, WebRTC DTLS, WebCrypto
  ([source](../components/webcrypto/algorithms/x25519.cc)), HPKE
  ([source](hpke.cc)), Sync cross-user sharing
  ([source](../components/sync/nigori/cross_user_sharing_public_private_key_pair.cc)),
  encrypted messages
  ([source](../components/encrypted_messages/message_encrypter.cc)),
  encrypted reporting ([source](../components/reporting/encryption/primitives.cc)),
  Private Insights ([source](../components/private_insights), via
  [federated_compute](../third_party/federated_compute)), and Oblivious HTTP).
  New key exchanges should use X25519MLKEM768 or ML-KEM-768 instead.
* Standard: [RFC 7748][rfc-7748]

### X25519MLKEM768

* Implementations: [boringssl][boringssl]
* Aliases: `X25519_MLKEM768`
* Recommended: yes
* Used: TLS ([source](../net/ssl/ssl_config_service.cc)), QUIC, WebRTC DTLS
  ([source](../third_party/webrtc/rtc_base/ssl_stream_adapter.cc))
* Standard: [RFC 10024][rfc-10024]

### MLKEM768-X25519

* Implementations: [boringssl][boringssl]
* Aliases: X-Wing
* Used: WebCrypto
  ([source](../components/webcrypto/algorithms/mlkem768_x25519.cc))
* Standard: [draft-irtf-cfrg-concrete-hybrid-kems-02][draft-cfrg-hybrid-kems]

### ML-KEM-768

* Implementations: [boringssl][boringssl]
* Aliases: MLKEM768, `ML_KEM_768`
* Recommended: yes
* Used: `//crypto` KEM ([source](kem.cc)) and HPKE ([source](hpke.cc)),
  WebCrypto ([source](../components/webcrypto/algorithms/ml_kem.cc)), Personal
  Context key management
  ([source](../components/personal_context/core/personal_context_key_manager.cc)),
  and as a component of X25519MLKEM768 and MLKEM768-X25519
* Standard: [FIPS 203][fips-203]

### ML-KEM-1024

* Implementations: [boringssl][boringssl]
* Aliases: MLKEM1024, `ML_KEM_1024`
* Used: TLS CNSA 2.0 preset
  ([source](../services/network/ssl_config_type_converter.cc)), WebCrypto
  ([source](../components/webcrypto/algorithms/ml_kem.cc))
* Standard: [FIPS 203][fips-203], [draft-ietf-tls-mlkem-04][draft-tls-mlkem]

### ECDH P-256

* Implementations: [boringssl][boringssl]
* Aliases: ECDH secp256r1, ECDH prime256v1, ECDHE P-256
* Used: pervasively (including TLS, WebRTC DTLS, WebCrypto
  ([source](../components/webcrypto/algorithms/ecdh.cc)), FIDO/CTAP2 PIN
  protocol ([source](../device/fido/pin_internal.cc)), FIDO caBLE v2
  ([source](../device/fido/cable/v2_handshake.cc)), Web Push / GCM
  ([source](../components/gcm_driver/crypto/p256_key_util.cc)), Trusted Vault
  SecureBox ([source](../components/trusted_vault/securebox.cc)), ChromeOS Fast
  Pair ([source](../ash/quick_pair/fast_pair_handshake/fast_pair_encryption.cc)),
  Private AI ([source](../components/private_ai/crypto/secure_session_impl.cc)),
  FIDO enclave Noise transport (deprecated;
  [source](../device/fido/enclave/transact.cc)), and UKEY2 / Nearby
  ([source](../third_party/ukey2/src/src/main/cpp/src/securegcm/ukey2_handshake.cc)))
* Standard: [NIST SP 800-56A Rev. 3][nist-sp-800-56a]

### ECDH P-384

* Implementations: [boringssl][boringssl]
* Aliases: ECDH secp384r1, ECDHE P-384
* Used: TLS ([source](../net/ssl/ssl_config_service.cc)), WebRTC DTLS
  ([source](../third_party/webrtc/rtc_base/ssl_stream_adapter.cc)), WebCrypto
  ([source](../components/webcrypto/algorithms/ecdh.cc)), Chrome Remote Desktop
  ([source](../remoting/base/ecdh_key_exchange.cc))
* Standard: [NIST SP 800-56A Rev. 3][nist-sp-800-56a]

### ECDH P-521

* Implementations: [boringssl][boringssl]
* Aliases: ECDH secp521r1
* Used: WebCrypto ([source](../components/webcrypto/algorithms/ecdh.cc))
* Standard: [NIST SP 800-56A Rev. 3][nist-sp-800-56a]

### SPAKE2

* Implementations: [boringssl][boringssl]
* Aliases: `SPAKE2_CURVE25519`, SPAKE2-Ed25519
* Used: Chrome Remote Desktop authentication
  ([source](../remoting/protocol/spake2_authenticator.cc))
* Standard: [draft-irtf-cfrg-spake2-02][draft-cfrg-spake2]

## KDF / XOF

### HKDF

* Implementations: [boringssl][boringssl]
* Aliases: HKDF-SHA-256, HKDF-SHA-384, HKDF-SHA-512
* Recommended: yes
* Used: pervasively (including TLS 1.3, QUIC, HPKE, WebCrypto
  ([source](../components/webcrypto/algorithms/hkdf.cc)), FIDO/WebAuthn
  ([source](../device/fido/cable/v2_handshake.cc)), and Trusted Vault
  ([source](../components/trusted_vault/securebox.cc)))
* Standard: [RFC 5869][rfc-5869]

### PBKDF2

* Implementations: [boringssl][boringssl], [unrar][unrar-pbkdf2]
* Aliases: PBKDF2-HMAC-SHA-1, PBKDF2-HMAC-SHA-256, PBKDF2-HMAC-SHA-384,
  PBKDF2-HMAC-SHA-512, PKCS #5 PBKDF2
* Used: WebCrypto ([source](../components/webcrypto/algorithms/pbkdf2.cc)),
  OS Crypt on macOS and Linux
  ([source](../components/os_crypt/async/browser/keychain_key_provider.mm),
  [source](../components/os_crypt/async/browser/freedesktop_secret_key_provider.cc)),
  Sync legacy Nigori ([source](../components/sync/model/crypto/nigori.cc)),
  ChromeOS ONC decryption ([source](../chromeos/components/onc/onc_utils.cc)),
  ChromeOS token encryption
  ([source](../chrome/browser/device_identity/chromeos/token_encryptor.cc)),
  and RAR5 archive decryption ([source](../third_party/unrar/src/crypt5.cpp)).
  `//crypto` only exposes PBKDF2-HMAC-SHA-1 ([source](kdf.h)), which is
  deprecated.
* Standard: [RFC 8018][rfc-8018]

### scrypt

* Implementations: [boringssl][boringssl]
* Used: Sync custom passphrase key derivation
  ([source](../components/sync/model/crypto/nigori.cc)), Password Manager leak
  detection
  ([source](../components/password_manager/core/browser/leak_detection/encryption_utils.cc)),
  WebAuthn Google Password Manager PIN hashing
  ([source](../chrome/browser/webauthn/gpm_pin_crypto.cc))
* Standard: [RFC 7914][rfc-7914]

### TLS PRF

* Implementations: [boringssl][boringssl]
* Aliases: `P_hash`, TLS 1.2 PRF
* Used: TLS 1.2 key derivation and keying material export
  ([source](../net/socket/ssl_client_socket_impl.cc),
  [source](../net/socket/ssl_server_socket_impl.cc))
* Standard: [RFC 5246][rfc-5246]

## Other

### CTR-DRBG

* Implementations: [boringssl][boringssl]
* Aliases: AES-256-CTR-DRBG, `CTR_DRBG`
* Recommended: yes
* Used: pervasively via `base::RandBytes`
  ([source](../base/rand_util_posix.cc), [source](../base/rand_util_win.cc),
  [source](../base/rand_util_fuchsia.cc)) and `crypto::RandBytes`
  ([source](random.cc)) as Chromium's CSPRNG (seeded from the OS entropy source)
* Standard: [NIST SP 800-90A][sp-800-90a]

### TOTP

* Implementations: [parent access code](../chrome/browser/ash/child_accounts/parent_access_code/authenticator.cc)
  (built on [boringssl][boringssl] HMAC-SHA-1)
* Aliases: Time-Based One-Time Password
* Used: ChromeOS parent access codes
  ([source](../chrome/browser/ash/child_accounts/parent_access_code/authenticator.cc))
* Standard: [RFC 6238][rfc-6238]

### VOPRF (Private State Tokens)

* Implementations: [boringssl][boringssl]
* Aliases: `TRUST_TOKEN_pst_v1_voprf`, Trust Tokens VOPRF
* Used: Private State Tokens
  ([source](../services/network/trust_tokens/boringssl_trust_token_state.cc))
* Standard: [Private State Token API][pst-spec] (P-384 VOPRF, related to
  [RFC 9497][rfc-9497])

### ATHM

* Implementations: [`anonymous_tokens`][anonymous-tokens] (built on
  [boringssl][boringssl])
* Aliases: Anonymous Tokens with Hidden Metadata
* Used: Private Verification Tokens
  ([source](../components/private_verification_tokens/common/athm_ffi/athm_ffi.rs))
* Standard: [draft-yun-cfrg-athm][draft-athm]

### EC Commutative Cipher

* Implementations: [private-join-and-compute][private-join-and-compute] (built
  on [boringssl][boringssl])
* Aliases: ECCommutativeCipher, DH-OPRF
* Used: Password Manager leak detection
  ([source](../components/password_manager/core/browser/leak_detection/encryption_utils.cc)),
  ChromeOS Private Set Membership OPRF
  ([source](../third_party/private_membership/src/internal/oprf_utils.cc))
* Standard: [ePrint 2008/356][eprint-2008-356]

### RLWE Homomorphic Encryption

* Implementations: [shell-encryption][shell-encryption],
  [`private_membership`][private-membership]
* Aliases: Ring-LWE, SHELL, PSM-RLWE
* Used: ChromeOS Private Set Membership for device auto-enrollment
  ([source](../chrome/browser/ash/policy/enrollment/psm/rlwe_dmserver_client_impl.cc)),
  carrier lock
  ([source](../chromeos/ash/components/carrier_lock/psm_claim_verifier_impl.cc)),
  and device active reporting
  ([source](../chromeos/ash/components/report/device_metrics/use_case/psm_client_manager.h))
* Standard: none (research construction; see
  [shell-encryption][shell-encryption] and
  [`private_membership`][private-membership])

[anonymous-tokens]: ../third_party/anonymous_tokens
[boringssl]: ../third_party/boringssl
[draft-athm]: https://datatracker.ietf.org/doc/draft-yun-cfrg-athm/
[draft-cfrg-hybrid-kems]: https://datatracker.ietf.org/doc/html/draft-irtf-cfrg-concrete-hybrid-kems-02
[draft-cfrg-spake2]: https://datatracker.ietf.org/doc/html/draft-irtf-cfrg-spake2-02
[draft-partially-blind-rsa]: https://datatracker.ietf.org/doc/draft-amjad-cfrg-partially-blind-rsa/
[draft-tls-mlkem]: https://datatracker.ietf.org/doc/html/draft-ietf-tls-mlkem-04
[eprint-2008-356]: https://eprint.iacr.org/2008/356
[ffmpeg-aes-ctr]: ../third_party/ffmpeg/libavutil/aes_ctr.c
[ffmpeg-aes]: ../third_party/ffmpeg/libavutil/aes.c
[fips-180-4]: https://csrc.nist.gov/pubs/fips/180-4/upd1/final
[fips-186-5]: https://csrc.nist.gov/pubs/fips/186-5/final
[fips-197]: https://csrc.nist.gov/pubs/fips/197/upd1/final
[fips-198-1]: https://csrc.nist.gov/pubs/fips/198-1/final
[fips-203]: https://csrc.nist.gov/pubs/fips/203/final
[fips-204]: https://csrc.nist.gov/pubs/fips/204/final
[fips-46-3]: https://csrc.nist.gov/pubs/fips/46-3/final
[nist-sp-800-38a]: https://csrc.nist.gov/pubs/sp/800/38/a/final
[nist-sp-800-38d]: https://csrc.nist.gov/pubs/sp/800/38/d/final
[nist-sp-800-56a]: https://csrc.nist.gov/pubs/sp/800/56a/r3/final
[nist-sp-800-67]: https://csrc.nist.gov/pubs/sp/800/67/r2/final
[pdfium-aes]: ../third_party/pdfium/core/fdrm/fx_crypt_aes.cpp
[pdfium-rc4]: ../third_party/pdfium/core/fdrm/fx_crypt.cpp
[private-join-and-compute]: ../third_party/private-join-and-compute
[private-membership]: ../third_party/private_membership
[pst-spec]: https://wicg.github.io/trust-token-api/
[rfc-10024]: https://www.rfc-editor.org/info/rfc10024/
[rfc-1320]: https://www.rfc-editor.org/info/rfc1320/
[rfc-1321]: https://www.rfc-editor.org/info/rfc1321/
[rfc-2104]: https://www.rfc-editor.org/info/rfc2104/
[rfc-2268]: https://www.rfc-editor.org/info/rfc2268/
[rfc-3394]: https://www.rfc-editor.org/info/rfc3394/
[rfc-5116]: https://www.rfc-editor.org/info/rfc5116/
[rfc-5246]: https://www.rfc-editor.org/info/rfc5246/
[rfc-5869]: https://www.rfc-editor.org/info/rfc5869/
[rfc-6238]: https://www.rfc-editor.org/info/rfc6238/
[rfc-7748]: https://www.rfc-editor.org/info/rfc7748/
[rfc-7914]: https://www.rfc-editor.org/info/rfc7914/
[rfc-8017]: https://www.rfc-editor.org/info/rfc8017/
[rfc-8018]: https://www.rfc-editor.org/info/rfc8018/
[rfc-8032]: https://www.rfc-editor.org/info/rfc8032/
[rfc-8188]: https://www.rfc-editor.org/info/rfc8188/
[rfc-8291]: https://www.rfc-editor.org/info/rfc8291/
[rfc-8439]: https://www.rfc-editor.org/info/rfc8439/
[rfc-8452]: https://www.rfc-editor.org/info/rfc8452/
[rfc-9180]: https://www.rfc-editor.org/info/rfc9180/
[rfc-9474]: https://www.rfc-editor.org/info/rfc9474/
[rfc-9497]: https://www.rfc-editor.org/info/rfc9497/
[sec-1]: https://www.secg.org/sec1-v2.pdf
[shell-encryption]: ../third_party/shell-encryption
[sp-800-90a]: https://csrc.nist.gov/pubs/sp/800/90/a/r1/final
[unrar-hmac]: ../third_party/unrar/src/crypt5.cpp
[unrar-pbkdf2]: ../third_party/unrar/src/crypt5.cpp
[webrtc-hmac]: ../third_party/webrtc/rtc_base/message_digest.cc
