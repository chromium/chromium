// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "crypto/unexportable_key_metrics.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/span.h"
#include "base/functional/function_ref.h"
#include "base/metrics/histogram_functions.h"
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
#include "crypto/apple/secure_enclave_mldsa_probe.h"
#include "crypto/apple/unexportable_key_apple.h"
#endif

namespace crypto {

namespace {

using internal::KeyAlgorithm;
using internal::SecureEnclaveKeyAlgorithmResult;
using internal::SecureEnclaveKeyOperationResult;

// Probes ML-DSA keys on the Secure Enclave. Returns no results when the Secure
// Enclave does not offer ML-DSA.
using SecureEnclaveMldsaProbe =
    base::FunctionRef<std::vector<SecureEnclaveKeyAlgorithmResult>()>;

#if BUILDFLAG(IS_APPLE)
// Appended to the keychain access group to form the application tag of the
// benchmark keys. Keys under this tag belong to no feature, so the benchmark
// may delete any it finds.
constexpr std::string_view kTpmMetricsApplicationTagSuffix = ".tpm-metrics";
#endif  // BUILDFLAG(IS_APPLE)

// Name of the hardware key provider in histograms. The names of the software
// ones come from `internal::SoftwareKeyKind`.
constexpr std::string_view kHardwareProvider = "Hardware";

// Whether the provider can generate a key of some algorithm and produce a
// valid signature with it.
enum class KeySupport {
  kUnsupported,
  kSupported,
};

enum class KeyOperationResult {
  kFailure,
  kSuccess,
};

void RecordKeySupport(KeyAlgorithm algorithm,
                      KeySupport support,
                      std::string_view provider = kHardwareProvider) {
  base::UmaHistogramBoolean(
      absl::StrFormat("Crypto.UnexportableKeySupport.%v.%v", algorithm,
                      provider),
      support == KeySupport::kSupported);
}

// Records whether `operation` succeeded and, if it did, how long it took.
void RecordKeyOperation(KeyAlgorithm algorithm,
                        UnexportableKeyOperation operation,
                        base::TimeDelta duration,
                        KeyOperationResult result,
                        std::string_view provider = kHardwareProvider) {
  const bool success = result == KeyOperationResult::kSuccess;
  base::UmaHistogramBoolean(
      absl::StrFormat("Crypto.UnexportableKeyOperationSuccess.%v.%v.%v",
                      algorithm, provider, operation),
      success);
  if (success) {
    base::UmaHistogramMediumTimes(
        absl::StrFormat("Crypto.UnexportableKeyOperationDuration.%v.%v.%v",
                        algorithm, provider, operation),
        duration);
  }
}

void RecordSoftwareKeyOperationError(std::string_view provider,
                                     UnexportableKeyOperation operation,
                                     int32_t status) {
  base::UmaHistogramSparse(
      absl::StrFormat("Crypto.%vOperation.Win.%v.Error", provider, operation),
      status);
}

// Records per-operation outcomes, durations, errors, and overall support from
// `result` under the provider name of `kind`. Support reflects signing key
// creation and message signing only, independent of attestation or
// certification. Records nothing for an empty `result`.
void RecordSoftwareKeyProbeResult(
    internal::SoftwareKeyKind kind,
    const internal::SoftwareKeyProbeResult& result) {
  const std::string provider = absl::StrFormat("%v", kind);
  if (result.provider_open_error) {
    // There is no separate operation for opening the provider, so record the
    // error under `kNewKeyCreation`; omit support and operation samples
    // because no algorithm could be probed.
    CHECK(result.algorithms.empty());
    RecordSoftwareKeyOperationError(provider,
                                    UnexportableKeyOperation::kNewKeyCreation,
                                    *result.provider_open_error);
    return;
  }

  for (const internal::SoftwareKeyAlgorithmResult& alg : result.algorithms) {
    if (kind == internal::SoftwareKeyKind::kPlain) {
      // Plain software keys have no histograms for attestation key creation
      // and key certification.
      CHECK(!alg.new_attestation_key_creation);
      CHECK(!alg.key_certification);
    }

    // Records `op_result` if the probe ran `operation`. Returns whether the
    // operation ran and succeeded.
    auto record_operation =
        [&](UnexportableKeyOperation operation,
            const std::optional<internal::SoftwareKeyOperationResult>&
                op_result) {
          if (!op_result) {
            return false;
          }
          const bool success = op_result->Succeeded();
          RecordKeyOperation(alg.algorithm, operation, op_result->duration,
                             success ? KeyOperationResult::kSuccess
                                     : KeyOperationResult::kFailure,
                             provider);
          if (!success) {
            RecordSoftwareKeyOperationError(provider, operation,
                                            op_result->status);
          }
          return success;
        };

    bool supported = false;
    if (record_operation(UnexportableKeyOperation::kNewKeyCreation,
                         alg.new_key_creation)) {
      if (record_operation(UnexportableKeyOperation::kNewAttestationKeyCreation,
                           alg.new_attestation_key_creation)) {
        record_operation(UnexportableKeyOperation::kKeyCertification,
                         alg.key_certification);
      }
      supported = record_operation(UnexportableKeyOperation::kMessageSigning,
                                   alg.message_signing);
    }
    RecordKeySupport(
        alg.algorithm,
        supported ? KeySupport::kSupported : KeySupport::kUnsupported,
        provider);
  }
}

// Probes software keys of `kind`. Returns an empty result on platforms other
// than Windows.
internal::SoftwareKeyProbeResult ProbeSoftwareKeys(
    internal::SoftwareKeyKind kind) {
#if BUILDFLAG(IS_WIN)
  return ProbeSoftwareKeysWin(kind);
#else
  return {};
#endif  // BUILDFLAG(IS_WIN)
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
                   UnexportableKeyOperation operation,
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

// Generates keys for `algorithm` on `provider`, runs every key operation on
// them and records the outcomes and durations as `key_algorithm`. `provider`
// must support `algorithm`.
void MeasureKeyOperations(UnexportableKeyProvider& provider,
                          sign::SignatureKind algorithm,
                          KeyAlgorithm key_algorithm) {
  // Wraps `key` so that it is also removed from the persistent storage of
  // `provider`, if it has one, when it goes out of scope.
  auto wrap_delete_key = [&provider]<typename KeyT>(std::unique_ptr<KeyT> key) {
    auto delete_key = [&provider](UnexportableSigningKey* raw_key) {
      if (StatefulUnexportableKeyProvider* stateful_provider =
              provider.AsStatefulUnexportableKeyProvider()) {
        stateful_provider->DeleteWrappedKeysSlowly({raw_key->GetWrappedKey()});
      }
      delete raw_key;
    };
    return std::unique_ptr<KeyT, decltype(delete_key)>(key.release(),
                                                       delete_key);
  };

  base::ElapsedTimer key_creation_timer;
  auto current_key =
      wrap_delete_key(provider.GenerateSigningKeySlowly({algorithm}));
  RecordKeyOperation(key_algorithm, UnexportableKeyOperation::kNewKeyCreation,
                     key_creation_timer.Elapsed(),
                     current_key ? KeyOperationResult::kSuccess
                                 : KeyOperationResult::kFailure);
  if (!current_key) {
    RecordKeySupport(key_algorithm, KeySupport::kUnsupported);
    return;
  }

  base::ElapsedTimer wrapped_key_creation_timer;
  auto wrapped_key = wrap_delete_key(
      provider.FromWrappedSigningKeySlowly(current_key->GetWrappedKey()));
  RecordKeyOperation(key_algorithm,
                     UnexportableKeyOperation::kWrappedKeyCreation,
                     wrapped_key_creation_timer.Elapsed(),
                     wrapped_key ? KeyOperationResult::kSuccess
                                 : KeyOperationResult::kFailure);

  base::ElapsedTimer attestation_key_creation_timer;
  auto attestation_key =
      wrap_delete_key(provider.GenerateAttestationKeySlowly({algorithm}));
  RecordKeyOperation(key_algorithm,
                     UnexportableKeyOperation::kNewAttestationKeyCreation,
                     attestation_key_creation_timer.Elapsed(),
                     attestation_key ? KeyOperationResult::kSuccess
                                     : KeyOperationResult::kFailure);

  if (attestation_key) {
    base::ElapsedTimer wrapped_attestation_key_creation_timer;
    auto wrapped_attestation_key =
        wrap_delete_key(provider.FromWrappedAttestationKeySlowly(
            attestation_key->GetWrappedKey()));
    RecordKeyOperation(key_algorithm,
                       UnexportableKeyOperation::kWrappedAttestationKeyCreation,
                       wrapped_attestation_key_creation_timer.Elapsed(),
                       wrapped_attestation_key ? KeyOperationResult::kSuccess
                                               : KeyOperationResult::kFailure);

    base::ElapsedTimer certification_timer;
    std::optional<AttestationStatement> certification =
        attestation_key->CertifySlowly(*current_key, {5, 6, 7, 8});
    RecordKeyOperation(key_algorithm,
                       UnexportableKeyOperation::kKeyCertification,
                       certification_timer.Elapsed(),
                       certification ? KeyOperationResult::kSuccess
                                     : KeyOperationResult::kFailure);

    // Multi-part TPM hashing sequences (TPM2_HashSequenceStart,
    // TPM2_SequenceUpdate, TPM2_SequenceComplete) are used for payloads larger
    // than 1024 bytes. Use a 2048-byte buffer to ensure the streaming TPM
    // sequence path is benchmarked.
    std::array<uint8_t, 2048> msg;
    msg.fill(1);
    SignAndRecord(key_algorithm,
                  UnexportableKeyOperation::kRestrictedMessageSigning,
                  *attestation_key, msg);
  }

  RecordKeySupport(
      key_algorithm,
      SignAndRecord(key_algorithm, UnexportableKeyOperation::kMessageSigning,
                    *current_key, {1, 2, 3, 4})
          ? KeySupport::kSupported
          : KeySupport::kUnsupported);
}

#if BUILDFLAG(IS_MAC)
// Records the ML-DSA results of the Secure Enclave probe. An algorithm without
// a result is one the Secure Enclave does not offer: it is recorded as
// unsupported, without any operation samples.
void RecordSecureEnclaveMldsaKeys(
    const std::vector<SecureEnclaveKeyAlgorithmResult>& results) {
  for (KeyAlgorithm algorithm :
       {KeyAlgorithm::kMldsa65, KeyAlgorithm::kMldsa87}) {
    auto record_operation = [algorithm](
                                UnexportableKeyOperation operation,
                                const SecureEnclaveKeyOperationResult& result) {
      RecordKeyOperation(algorithm, operation, result.duration,
                         result.success ? KeyOperationResult::kSuccess
                                        : KeyOperationResult::kFailure);
    };

    bool supported = false;
    if (auto it = std::ranges::find(
            results, algorithm, &SecureEnclaveKeyAlgorithmResult::algorithm);
        it != results.end()) {
      record_operation(UnexportableKeyOperation::kNewKeyCreation,
                       it->new_key_creation);
      if (it->message_signing) {
        record_operation(UnexportableKeyOperation::kMessageSigning,
                         *it->message_signing);
        supported = it->message_signing->success;
      }
    }
    RecordKeySupport(algorithm, supported ? KeySupport::kSupported
                                          : KeySupport::kUnsupported);
  }
}
#endif  // BUILDFLAG(IS_MAC)

// Records platform support histograms and measures the hardware key provider.
void MeasureSupportAndHardwareKeyOperations(
    UnexportableKeyProvider::Config config,
    SecureEnclaveMldsaProbe secure_enclave_mldsa_probe) {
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
  std::unique_ptr<UnexportableKeyProvider> provider =
      GetUnexportableKeyProvider(std::move(config));
  // `Crypto.TPMSupport2` reports which of these two algorithms the provider
  // prefers, with ECDSA P-256 ahead of RSA-2048.
  if (std::optional<sign::SignatureKind> algo =
          provider ? provider->SelectAlgorithm(
                         {sign::ECDSA_SHA256, sign::RSA_PKCS1_SHA256})
                   : std::nullopt) {
    switch (*algo) {
      case sign::ECDSA_SHA256:
        supported_algo = internal::TPMSupport::kECDSA;
        break;
      case sign::RSA_PKCS1_SHA256:
        supported_algo = internal::TPMSupport::kRSA;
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
  if (!provider) {
    // `Crypto.UnexportableKeySupport.*.Hardware` only covers machines with a
    // hardware provider. `Crypto.KeyHardwareSupport.*` covers the others.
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

  // Every algorithm that the key telemetry histograms measure. Each one is
  // measured on its own, so that a provider's preference for one algorithm does
  // not hide its support for the others.
  for (auto [signature_kind, key_algorithm] : {
           std::pair(sign::ECDSA_SHA256, KeyAlgorithm::kEcdsaP256Sha256),
           std::pair(sign::ECDSA_SHA384, KeyAlgorithm::kEcdsaP384Sha384),
           std::pair(sign::RSA_PKCS1_SHA256, KeyAlgorithm::kRsa2048Pkcs1Sha256),
       }) {
    if (provider->SelectAlgorithm({signature_kind})) {
      MeasureKeyOperations(*provider, signature_kind, key_algorithm);
    } else {
      RecordKeySupport(key_algorithm, KeySupport::kUnsupported);
    }
  }

#if BUILDFLAG(IS_MAC)
  // The provider has no ML-DSA keys yet, so these are measured on ephemeral
  // Secure Enclave keys that never reach the keychain.
  RecordSecureEnclaveMldsaKeys(secure_enclave_mldsa_probe());
#endif  // BUILDFLAG(IS_MAC)
}

// Records platform support histograms and measures the hardware key provider,
// then records what `software_probe` returns for Windows VBS and plain
// software keys.
void MeasureTpmOperationsInternal(
    UnexportableKeyProvider::Config config,
    SecureEnclaveMldsaProbe secure_enclave_mldsa_probe,
    base::FunctionRef<internal::SoftwareKeyProbeResult(
        internal::SoftwareKeyKind)> software_probe) {
  MeasureSupportAndHardwareKeyOperations(std::move(config),
                                         secure_enclave_mldsa_probe);

  // Run after hardware measurements so software/VBS probing does not delay
  // them, and even when there is no hardware provider.
  for (internal::SoftwareKeyKind kind :
       {internal::SoftwareKeyKind::kVbs, internal::SoftwareKeyKind::kPlain}) {
    RecordSoftwareKeyProbeResult(kind, software_probe(kind));
  }
}

}  // namespace

namespace internal {

void MeasureTpmOperationsInternalForTesting(
    UnexportableKeyProvider::Config config,
    base::FunctionRef<std::vector<SecureEnclaveKeyAlgorithmResult>()>
        secure_enclave_mldsa_probe,
    base::FunctionRef<SoftwareKeyProbeResult(SoftwareKeyKind)> software_probe) {
  MeasureTpmOperationsInternal(std::move(config), secure_enclave_mldsa_probe,
                               software_probe);
}

}  // namespace internal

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
#if BUILDFLAG(IS_MAC)
  MeasureTpmOperationsInternal(std::move(config),
                               &apple::ProbeSecureEnclaveMldsaKeysMac,
                               &ProbeSoftwareKeys);
#else
  MeasureTpmOperationsInternal(
      std::move(config),
      [] { return std::vector<SecureEnclaveKeyAlgorithmResult>(); },
      &ProbeSoftwareKeys);
#endif  // BUILDFLAG(IS_MAC)
}

}  // namespace crypto
