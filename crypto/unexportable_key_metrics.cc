// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "crypto/unexportable_key_metrics.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "build/build_config.h"
#include "crypto/keypair.h"
#include "crypto/sign.h"
#include "crypto/unexportable_key.h"
#include "third_party/abseil-cpp/absl/strings/str_format.h"

#if BUILDFLAG(IS_WIN)
#include "crypto/unexportable_key_win.h"
#elif BUILDFLAG(IS_MAC)
#include "crypto/apple/unexportable_key_apple.h"
#endif

namespace crypto {

namespace {

#if BUILDFLAG(IS_APPLE)
// Appended to the keychain access group to form the application tag of the
// benchmark keys. Keys under this tag belong to no feature, so the benchmark
// may delete any it finds.
constexpr std::string_view kTpmMetricsApplicationTagSuffix = ".tpm-metrics";
#endif  // BUILDFLAG(IS_APPLE)

const sign::SignatureKind kAllAlgorithms[] = {
    sign::ECDSA_SHA256,
    sign::RSA_PKCS1_SHA256,
};

// Key algorithms measured by provider-path key telemetry histograms.
// TODO(crbug.com/544560849): Add more EC curves, ML-DSA and possibly RSA-3072.
// LINT.IfChange(KeyAlgorithm)
enum class KeyAlgorithm {
  kEcdsaP256Sha256,
  kRsa2048Pkcs1Sha256,
};

template <typename Sink>
void AbslStringify(Sink& sink, KeyAlgorithm algorithm) {
  switch (algorithm) {
    case KeyAlgorithm::kEcdsaP256Sha256:
      sink.Append("ECDSA_P256_SHA256");
      return;
    case KeyAlgorithm::kRsa2048Pkcs1Sha256:
      sink.Append("RSA2048_PKCS1_SHA256");
      return;
  }
  NOTREACHED();
}
// LINT.ThenChange(//tools/metrics/histograms/metadata/crypto/histograms.xml:KeyAlgorithm)

// Whether the hardware provider can generate a key of some algorithm and
// produce a valid signature with it.
enum class KeySupport {
  kUnsupported,
  kSupported,
};

enum class KeyOperationResult {
  kFailure,
  kSuccess,
};

void RecordKeySupport(KeyAlgorithm algorithm, KeySupport support) {
  base::UmaHistogramBoolean(
      absl::StrFormat("Crypto.UnexportableKeySupport.%v.Hardware", algorithm),
      support == KeySupport::kSupported);
}

// Records whether `operation` succeeded and, if it did, how long it took.
void RecordKeyOperation(KeyAlgorithm algorithm,
                        TPMOperation operation,
                        base::TimeDelta duration,
                        KeyOperationResult result) {
  const std::string operation_string = OperationToString(operation);
  const bool success = result == KeyOperationResult::kSuccess;
  base::UmaHistogramBoolean(
      absl::StrFormat("Crypto.UnexportableKeyOperationSuccess.%v.Hardware.%s",
                      algorithm, operation_string),
      success);
  if (success) {
    base::UmaHistogramMediumTimes(
        absl::StrFormat(
            "Crypto.UnexportableKeyOperationDuration.%v.Hardware.%s", algorithm,
            operation_string),
        duration);
  }
}

bool VerifySignature(sign::SignatureKind alg,
                     base::span<const uint8_t> spki,
                     base::span<const uint8_t> data,
                     base::span<const uint8_t> signature) {
  std::optional<keypair::PublicKey> public_key =
      keypair::PublicKey::FromSubjectPublicKeyInfo(spki);
  return public_key.has_value() &&
         sign::Verify(alg, *public_key, data, signature);
}

// Signs `data` with `key`, checks the signature against the key's public key
// and records the outcome as `operation`. The recorded duration covers signing
// only. Returns whether both steps succeeded.
bool SignAndRecord(KeyAlgorithm algorithm,
                   TPMOperation operation,
                   UnexportableSigningKey& key,
                   base::span<const uint8_t> data) {
  base::ElapsedTimer timer;
  std::optional<std::vector<uint8_t>> signature = key.SignSlowly(data);
  const base::TimeDelta duration = timer.Elapsed();
  const bool success =
      signature &&
      VerifySignature(key.Algorithm(), key.GetSubjectPublicKeyInfo(), data,
                      *signature);
  RecordKeyOperation(
      algorithm, operation, duration,
      success ? KeyOperationResult::kSuccess : KeyOperationResult::kFailure);
  return success;
}

void MeasureTpmOperationsInternal(UnexportableKeyProvider::Config config) {
#if BUILDFLAG(IS_WIN)
  base::UmaHistogramEnumeration("Crypto.KeyHardwareSupport.Win",
                                GetKeyHardwareSupportWin());
  base::UmaHistogramEnumeration("Crypto.MLDSASupport.Win.TPM",
                                GetTpmMldsaSupportWin());
  base::UmaHistogramEnumeration("Crypto.MLDSASupport.Win.Software",
                                GetMicrosoftSoftwareMldsaSupportWin());
  base::UmaHistogramEnumeration("Crypto.MLDSASupport.Win.SoftwareVBS",
                                GetMicrosoftSoftwareVbsMldsaSupportWin());
#elif BUILDFLAG(IS_MAC)
  base::UmaHistogramEnumeration(
      "Crypto.KeyHardwareSupport.Mac",
      apple::GetKeyHardwareSupportMac(config.keychain_access_group));
#endif

#if BUILDFLAG(IS_APPLE)
  // Keys on Apple platforms persist in the keychain. Give the benchmark keys
  // their own tag so that they can be told apart from keys of real features.
  config.application_tag = base::StrCat(
      {config.keychain_access_group, kTpmMetricsApplicationTagSuffix});
#endif  // BUILDFLAG(IS_APPLE)

  internal::TPMSupport supported_algo = internal::TPMSupport::kNone;
  std::optional<KeyAlgorithm> key_algorithm;
  std::unique_ptr<UnexportableKeyProvider> provider =
      GetUnexportableKeyProvider(std::move(config));
  // TODO(crbug.com/544560849): Measure every algorithm the provider supports
  // instead of only the one it prefers.
  if (std::optional<sign::SignatureKind> algo =
          provider ? provider->SelectAlgorithm(kAllAlgorithms) : std::nullopt) {
    switch (*algo) {
      case sign::ECDSA_SHA256:
        supported_algo = internal::TPMSupport::kECDSA;
        key_algorithm = KeyAlgorithm::kEcdsaP256Sha256;
        break;
      case sign::RSA_PKCS1_SHA256:
        supported_algo = internal::TPMSupport::kRSA;
        key_algorithm = KeyAlgorithm::kRsa2048Pkcs1Sha256;
        break;
      case sign::RSA_PKCS1_SHA1:
      case sign::RSA_PKCS1_SHA384:
      case sign::RSA_PKCS1_SHA512:
      case sign::RSA_PSS_SHA256:
      case sign::RSA_PSS_SHA384:
      case sign::RSA_PSS_SHA512:
      case sign::ECDSA_SHA1:
      case sign::ECDSA_SHA384:
      case sign::ECDSA_SHA512:
      case sign::ED25519:
      case sign::MLDSA_44:
      case sign::MLDSA_65:
      case sign::MLDSA_87:
        // Not supported for this metric.
        break;
    }
  }

  // Report if TPM is supported and best algo.
  // TODO(crbug.com/544560849): Remove `Crypto.TPMSupport2` once
  // `Crypto.UnexportableKeySupport.*` and `Crypto.KeyHardwareSupport.*` have
  // replaced it.
  base::UmaHistogramEnumeration("Crypto.TPMSupport2", supported_algo);
  if (!key_algorithm) {
    // Without a provider there is no algorithm to attribute the missing support
    // to. `Crypto.KeyHardwareSupport.*` covers these machines.
    return;
  }

#if BUILDFLAG(IS_APPLE)
  // The keys below are deleted when they go out of scope, but a browser that
  // exits mid-measurement leaves them in the keychain. Delete such leftovers
  // from earlier runs, so that they don't accumulate (crbug.com/566267325).
  if (StatefulUnexportableKeyProvider* stateful_provider =
          provider->AsStatefulUnexportableKeyProvider()) {
    stateful_provider->DeleteAllKeysSlowly();
  }
#endif  // BUILDFLAG(IS_APPLE)

  auto delete_key = [&provider](UnexportableSigningKey* key) {
    if (StatefulUnexportableKeyProvider* stateful_provider =
            provider->AsStatefulUnexportableKeyProvider()) {
      stateful_provider->DeleteWrappedKeysSlowly({key->GetWrappedKey()});
    }
    delete key;
  };

  auto wrap_delete_key =
      [delete_key]<typename KeyT>(std::unique_ptr<KeyT> key) {
        return std::unique_ptr<KeyT, decltype(delete_key)>(
            std::move(key).release(), delete_key);
      };

  base::ElapsedTimer key_creation_timer;
  auto current_key =
      wrap_delete_key(provider->GenerateSigningKeySlowly(kAllAlgorithms));
  RecordKeyOperation(*key_algorithm, TPMOperation::kNewKeyCreation,
                     key_creation_timer.Elapsed(),
                     current_key ? KeyOperationResult::kSuccess
                                 : KeyOperationResult::kFailure);
  if (!current_key) {
    RecordKeySupport(*key_algorithm, KeySupport::kUnsupported);
    return;
  }

  base::ElapsedTimer wrapped_key_creation_timer;
  auto wrapped_key = wrap_delete_key(
      provider->FromWrappedSigningKeySlowly(current_key->GetWrappedKey()));
  RecordKeyOperation(*key_algorithm, TPMOperation::kWrappedKeyCreation,
                     wrapped_key_creation_timer.Elapsed(),
                     wrapped_key ? KeyOperationResult::kSuccess
                                 : KeyOperationResult::kFailure);

  base::ElapsedTimer attestation_key_creation_timer;
  auto attestation_key =
      wrap_delete_key(provider->GenerateAttestationKeySlowly(kAllAlgorithms));
  RecordKeyOperation(*key_algorithm, TPMOperation::kNewAttestationKeyCreation,
                     attestation_key_creation_timer.Elapsed(),
                     attestation_key ? KeyOperationResult::kSuccess
                                     : KeyOperationResult::kFailure);

  if (attestation_key) {
    base::ElapsedTimer wrapped_attestation_key_creation_timer;
    auto wrapped_attestation_key =
        wrap_delete_key(provider->FromWrappedAttestationKeySlowly(
            attestation_key->GetWrappedKey()));
    RecordKeyOperation(*key_algorithm,
                       TPMOperation::kWrappedAttestationKeyCreation,
                       wrapped_attestation_key_creation_timer.Elapsed(),
                       wrapped_attestation_key ? KeyOperationResult::kSuccess
                                               : KeyOperationResult::kFailure);

    base::ElapsedTimer certification_timer;
    std::optional<AttestationStatement> certification =
        attestation_key->CertifySlowly(*current_key, {5, 6, 7, 8});
    RecordKeyOperation(*key_algorithm, TPMOperation::kKeyCertification,
                       certification_timer.Elapsed(),
                       certification ? KeyOperationResult::kSuccess
                                     : KeyOperationResult::kFailure);

    // Multi-part TPM hashing sequences (TPM2_HashSequenceStart,
    // TPM2_SequenceUpdate, TPM2_SequenceComplete) are used for payloads larger
    // than 1024 bytes. Use a 2048-byte buffer to ensure the streaming TPM
    // sequence path is benchmarked.
    std::array<uint8_t, 2048> msg;
    msg.fill(1);
    SignAndRecord(*key_algorithm, TPMOperation::kRestrictedMessageSigning,
                  *attestation_key, msg);
  }

  const uint8_t msg[] = {1, 2, 3, 4};
  RecordKeySupport(*key_algorithm,
                   SignAndRecord(*key_algorithm, TPMOperation::kMessageSigning,
                                 *current_key, msg)
                       ? KeySupport::kSupported
                       : KeySupport::kUnsupported);
}

}  // namespace

namespace internal {

void MeasureTpmOperationsInternalForTesting() {
  MeasureTpmOperationsInternal(/*config=*/{});
}

}  // namespace internal

std::string OperationToString(TPMOperation operation) {
  switch (operation) {
    case TPMOperation::kMessageSigning:
      return "MessageSigning";
    case TPMOperation::kNewKeyCreation:
      return "NewKeyCreation";
    case TPMOperation::kWrappedKeyCreation:
      return "WrappedKeyCreation";
    case TPMOperation::kWrappedKeyExport:
      return "WrappedKeyExport";
    case TPMOperation::kSelectAlgorithm:
      return "SelectAlgorithm";
    case TPMOperation::kKeyDeletion:
      return "KeyDeletion";
    case TPMOperation::kKeyCertification:
      return "KeyCertification";
    case TPMOperation::kNewAttestationKeyCreation:
      return "NewAttestationKeyCreation";
    case TPMOperation::kWrappedAttestationKeyCreation:
      return "WrappedAttestationKeyCreation";
    case TPMOperation::kWrappedAttestationKeyExport:
      return "WrappedAttestationKeyExport";
    case TPMOperation::kMessageHashing:
      return "MessageHashing";
    case TPMOperation::kRestrictedMessageSigning:
      return "RestrictedMessageSigning";
  }
}

std::string AlgorithmToString(sign::SignatureKind algorithm) {
  switch (algorithm) {
    case sign::RSA_PKCS1_SHA1:
    case sign::RSA_PKCS1_SHA256:
    case sign::RSA_PKCS1_SHA384:
    case sign::RSA_PKCS1_SHA512:
    case sign::RSA_PSS_SHA256:
    case sign::RSA_PSS_SHA384:
    case sign::RSA_PSS_SHA512:
      return "RSA";
    case sign::ECDSA_SHA1:
    case sign::ECDSA_SHA256:
    case sign::ECDSA_SHA384:
    case sign::ECDSA_SHA512:
      return "ECDSA";
    case sign::ED25519:
      return "ED25519";
    case sign::MLDSA_44:
    case sign::MLDSA_65:
    case sign::MLDSA_87:
      return "MLDSA";
  }
}

void MaybeMeasureTpmOperations(UnexportableKeyProvider::Config config) {
  MeasureTpmOperationsInternal(std::move(config));
}

}  // namespace crypto
