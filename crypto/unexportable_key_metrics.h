// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CRYPTO_UNEXPORTABLE_KEY_METRICS_H_
#define CRYPTO_UNEXPORTABLE_KEY_METRICS_H_

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "base/functional/function_ref.h"
#include "base/notreached.h"
#include "base/time/time.h"
#include "crypto/crypto_export.h"
#include "crypto/sign.h"
#include "crypto/unexportable_key.h"

namespace crypto {

// Operations on unexportable keys, as named in the provider error histograms
// and the `Crypto.UnexportableKeyOperation{Duration,Success}.*` histograms.
// LINT.IfChange(UnexportableKeyOperation)
enum class UnexportableKeyOperation {
  // An operation to sign data with a TPM key.
  kMessageSigning,
  // An operation to create a TPM key from a wrapped key or a similar
  // representation identifying a TPM key.
  kWrappedKeyCreation,
  // An operation to create a new TPM-protected key.
  kNewKeyCreation,
  // An operation to export a wrapped key (or a similar representation
  // identifying a TPM key) from an existing TPM key.
  kWrappedKeyExport,
  // An operation to select a signature algorithm supported by the TPM.
  kSelectAlgorithm,
  // An operation to delete a TPM-protected key.
  kKeyDeletion,
  // An operation to certify a key with an attestation key.
  kKeyCertification,
  // An operation to create a new TPM-protected attestation key.
  kNewAttestationKeyCreation,
  // An operation to create an attestation key from a wrapped key.
  kWrappedAttestationKeyCreation,
  // An operation to export a wrapped attestation key.
  kWrappedAttestationKeyExport,
  // An operation to hash data using the TPM.
  kMessageHashing,
  // An operation to sign data with a restricted signing key (such as a TPM 2.0
  // Attestation Identity Key) using restricted credentials.
  kRestrictedMessageSigning,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/crypto/histograms.xml:UnexportableKeyOperation)

// Formats `operation` as the name it has in histograms.
template <typename Sink>
void AbslStringify(Sink& sink, UnexportableKeyOperation operation) {
  switch (operation) {
    case UnexportableKeyOperation::kMessageSigning:
      sink.Append("MessageSigning");
      return;
    case UnexportableKeyOperation::kWrappedKeyCreation:
      sink.Append("WrappedKeyCreation");
      return;
    case UnexportableKeyOperation::kNewKeyCreation:
      sink.Append("NewKeyCreation");
      return;
    case UnexportableKeyOperation::kWrappedKeyExport:
      sink.Append("WrappedKeyExport");
      return;
    case UnexportableKeyOperation::kSelectAlgorithm:
      sink.Append("SelectAlgorithm");
      return;
    case UnexportableKeyOperation::kKeyDeletion:
      sink.Append("KeyDeletion");
      return;
    case UnexportableKeyOperation::kKeyCertification:
      sink.Append("KeyCertification");
      return;
    case UnexportableKeyOperation::kNewAttestationKeyCreation:
      sink.Append("NewAttestationKeyCreation");
      return;
    case UnexportableKeyOperation::kWrappedAttestationKeyCreation:
      sink.Append("WrappedAttestationKeyCreation");
      return;
    case UnexportableKeyOperation::kWrappedAttestationKeyExport:
      sink.Append("WrappedAttestationKeyExport");
      return;
    case UnexportableKeyOperation::kMessageHashing:
      sink.Append("MessageHashing");
      return;
    case UnexportableKeyOperation::kRestrictedMessageSigning:
      sink.Append("RestrictedMessageSigning");
      return;
  }
  NOTREACHED();
}

// Converts the given `algorithm` to a string representation.
CRYPTO_EXPORT std::string AlgorithmToString(sign::SignatureKind algorithm);

// Records UMA metrics of TPM availability, latency and successful usage.
// Runs slow, blocking TPM operations on the calling sequence, which must allow
// blocking.
CRYPTO_EXPORT void MaybeMeasureTpmOperations(
    UnexportableKeyProvider::Config config);

// internal namespace to be used by tests only
namespace internal {

// Note that values here are used in a recorded histogram. Don't change
// the values of existing members.
enum class TPMSupport {
  kNone = 0,
  kRSA = 1,
  kECDSA = 2,
  kMaxValue = 2,
};

// Whether a Windows machine has TPM hardware for unexportable keys and, if not,
// why. Recorded as Crypto.KeyHardwareSupport.Win.
//
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(WinKeyHardwareSupport)
enum class WinKeyHardwareSupport {
  // tbs.dll could not be loaded.
  kTbsUnavailable = 0,
  // `Tbsi_GetDeviceInfo()` returned `TBS_E_TPM_NOT_FOUND`. There is no TPM, it
  // is disabled in firmware, or no driver claimed it.
  kTpmNotFound = 1,
  // `Tbsi_GetDeviceInfo()` failed with any other error.
  kGetDeviceInfoFailed = 2,
  kTpm12 = 3,
  kTpm20 = 4,
  // TBS reported a TPM version other than 1.2 or 2.0.
  kUnknownTpmVersion = 5,
  kMaxValue = kUnknownTpmVersion,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/crypto/enums.xml:WinKeyHardwareSupport)

// Whether a Windows key storage provider can create an ML-DSA-65 key and sign
// with it, or the first step that failed. Recorded as
// Crypto.MLDSASupport.Win.{Provider}.
//
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(WinMldsaSupport)
enum class WinMldsaSupport {
  // The key storage provider could not be opened.
  kProviderUnavailable = 0,
  // The provider does not list ML-DSA among its algorithms.
  kAlgorithmNotSupported = 1,
  // The provider lists ML-DSA, but could not create an ML-DSA-65 key.
  kKeyCreationFailed = 2,
  kSigningFailed = 3,
  // The public key could not be exported or parsed.
  kPublicKeyExportFailed = 4,
  // The signature did not verify against the exported public key.
  kVerificationFailed = 5,
  kSupported = 6,
  kMaxValue = kSupported,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/crypto/enums.xml:WinMldsaSupport)

// Whether a Mac has a Secure Enclave and the executable has the
// keychain-access-groups entitlement that unexportable keys need, or which of
// the two is missing. Recorded as Crypto.KeyHardwareSupport.Mac.
//
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(MacKeyHardwareSupport)
enum class MacKeyHardwareSupport {
  // There is no Secure Enclave.
  kNoSecureEnclave = 0,
  // There is a Secure Enclave, but the executable lacks the
  // keychain-access-groups entitlement for the configured access group.
  kMissingEntitlement = 1,
  // There is a Secure Enclave and the executable has the entitlement.
  kSecureEnclave = 2,
  kMaxValue = kSecureEnclave,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/crypto/enums.xml:MacKeyHardwareSupport)

// Key algorithms measured by provider-path key telemetry histograms and by
// `ProbeSoftwareKeysWin()`.
// LINT.IfChange(KeyAlgorithm)
enum class KeyAlgorithm {
  kEcdsaP256Sha256,
  kEcdsaP384Sha384,
  kEcdsaP521Sha512,
  kRsa2048Pkcs1Sha256,
  // TODO(crbug.com/544560849): Also measure RSA-3072 on Hardware.
  kRsa3072Pkcs1Sha256,
  kMldsa44,
  kMldsa65,
  kMldsa87,
};

// Formats `algorithm` as the name it has in histograms.
template <typename Sink>
void AbslStringify(Sink& sink, KeyAlgorithm algorithm) {
  switch (algorithm) {
    case KeyAlgorithm::kEcdsaP256Sha256:
      sink.Append("ECDSA_P256_SHA256");
      return;
    case KeyAlgorithm::kEcdsaP384Sha384:
      sink.Append("ECDSA_P384_SHA384");
      return;
    case KeyAlgorithm::kEcdsaP521Sha512:
      sink.Append("ECDSA_P521_SHA512");
      return;
    case KeyAlgorithm::kRsa2048Pkcs1Sha256:
      sink.Append("RSA2048_PKCS1_SHA256");
      return;
    case KeyAlgorithm::kRsa3072Pkcs1Sha256:
      sink.Append("RSA3072_PKCS1_SHA256");
      return;
    case KeyAlgorithm::kMldsa44:
      sink.Append("MLDSA_44");
      return;
    case KeyAlgorithm::kMldsa65:
      sink.Append("MLDSA_65");
      return;
    case KeyAlgorithm::kMldsa87:
      sink.Append("MLDSA_87");
      return;
  }
  NOTREACHED();
}
// LINT.ThenChange(//tools/metrics/histograms/metadata/crypto/histograms.xml:KeyAlgorithm)

// Kind of ephemeral key in the Windows Microsoft Software Key Storage Provider
// probed at startup.
// LINT.IfChange(SoftwareKeyKind)
enum class SoftwareKeyKind {
  // Plain software key (no VBS isolation, creation flags 0). Only signing key
  // creation and message signing are probed.
  kPlain,
  // VBS-isolated key (`NCRYPT_USE_VIRTUAL_ISOLATION_FLAG`). Also probes
  // attestation key creation and VBS identity claim certification.
  kVbs,
};

// Formats `kind` as the key provider name it has in histograms.
template <typename Sink>
void AbslStringify(Sink& sink, SoftwareKeyKind kind) {
  switch (kind) {
    case SoftwareKeyKind::kPlain:
      sink.Append("Software");
      return;
    case SoftwareKeyKind::kVbs:
      sink.Append("SoftwareVBS");
      return;
  }
  NOTREACHED();
}
// LINT.ThenChange(//tools/metrics/histograms/metadata/crypto/histograms.xml:KeyProvider)

// Result of a single operation on an ephemeral Windows software/VBS key.
struct SoftwareKeyOperationResult {
  // S_OK (0) on success, otherwise the failing SECURITY_STATUS / HRESULT.
  int32_t status = 0;
  // Wall-clock duration of the operation, whether or not it succeeded.
  base::TimeDelta duration;

  bool Succeeded() const { return status >= 0; }
};

// Results of probing one algorithm on ephemeral Windows software/VBS keys.
struct SoftwareKeyAlgorithmResult {
  KeyAlgorithm algorithm = KeyAlgorithm::kEcdsaP256Sha256;
  // For `SoftwareKeyKind::kVbs`, fails for every algorithm if VBS is turned off
  // or the Windows version lacks VBS-isolated keys.
  SoftwareKeyOperationResult new_key_creation;
  // Populated only when `new_key_creation` succeeded.
  std::optional<SoftwareKeyOperationResult> message_signing;
  // Populated only for `SoftwareKeyKind::kVbs` when `new_key_creation`
  // succeeded.
  std::optional<SoftwareKeyOperationResult> new_attestation_key_creation;
  // Populated only for `SoftwareKeyKind::kVbs` when `new_key_creation` and
  // `new_attestation_key_creation` succeeded.
  std::optional<SoftwareKeyOperationResult> key_certification;
};

// Plain results returned by the Windows software/VBS key startup probe.
struct SoftwareKeyProbeResult {
  // Set if opening `MS_KEY_STORAGE_PROVIDER` failed; `algorithms` is empty.
  std::optional<int32_t> provider_open_error;
  std::vector<SoftwareKeyAlgorithmResult> algorithms;
};

// Result of a single operation on an ephemeral macOS Secure Enclave key.
struct SecureEnclaveKeyOperationResult {
  bool success = false;
  // Wall-clock duration of the operation, whether or not it succeeded.
  base::TimeDelta duration;
};

// Results of probing one algorithm on an ephemeral macOS Secure Enclave key.
struct SecureEnclaveKeyAlgorithmResult {
  KeyAlgorithm algorithm = KeyAlgorithm::kMldsa65;
  SecureEnclaveKeyOperationResult new_key_creation;
  // Populated only when `new_key_creation` succeeded. Succeeds only if the
  // signature also verifies in-process; the duration covers signing alone.
  std::optional<SecureEnclaveKeyOperationResult> message_signing;
};

// Exported for testing. `secure_enclave_mldsa_probe` replaces
// `apple::ProbeSecureEnclaveMldsaKeysMac()`, which only macOS calls. By
// default it reports that the Secure Enclave does not offer ML-DSA.
// `software_probe` replaces `ProbeSoftwareKeysWin()`, which only Windows
// calls. By default it returns an empty result, which records nothing, so that
// tests of the other providers do not run the real Windows probe.
CRYPTO_EXPORT void MeasureTpmOperationsInternalForTesting(
    UnexportableKeyProvider::Config config = {},
    base::FunctionRef<std::vector<SecureEnclaveKeyAlgorithmResult>()>
        secure_enclave_mldsa_probe =
            [] { return std::vector<SecureEnclaveKeyAlgorithmResult>(); },
    base::FunctionRef<SoftwareKeyProbeResult(SoftwareKeyKind)> software_probe =
        [](SoftwareKeyKind) { return SoftwareKeyProbeResult(); });
}  // namespace internal

}  // namespace crypto

#endif  // CRYPTO_UNEXPORTABLE_KEY_METRICS_H_
