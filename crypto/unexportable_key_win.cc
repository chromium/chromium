// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "crypto/unexportable_key_win.h"

#include <ncrypt.h>
#include <tbs.h>

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/check_deref.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/containers/span_reader.h"
#include "base/containers/span_rust.h"
#include "base/containers/span_writer.h"
#include "base/containers/to_vector.h"
#include "base/logging.h"
#include "base/metrics/histogram_functions.h"
#include "base/notimplemented.h"
#include "base/notreached.h"
#include "base/numerics/byte_conversions.h"
#include "base/numerics/safe_conversions.h"
#include "base/numerics/safe_math.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/string_util_win.h"
#include "base/strings/utf_string_conversions.h"
#include "base/threading/scoped_blocking_call.h"
#include "base/threading/scoped_thread_priority.h"
#include "base/timer/elapsed_timer.h"
#include "base/types/expected.h"
#include "base/types/expected_macros.h"
#include "base/types/optional_util.h"
#include "base/win/delayload_helpers.h"
#include "crypto/ecdsa_utils.h"
#include "crypto/hash.h"
#include "crypto/keypair.h"
#include "crypto/random.h"
#include "crypto/sign.h"
#include "crypto/tpm_parser.h"
#include "crypto/unexportable_key.h"
#include "crypto/unexportable_key_metrics.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"
#include "third_party/abseil-cpp/absl/strings/str_format.h"
#include "third_party/boringssl/src/include/openssl/ec.h"

namespace crypto {

BASE_FEATURE(kUnexportableKeyProviderWinRequiresTpm,
             base::FEATURE_ENABLED_BY_DEFAULT);

namespace {

// Persistent ECC Storage Root Key (SRK) handle used as the parent key for
// TPM 2.0 ECC keys by the Microsoft Platform Crypto Provider (PCP).
//
// In the TCG TPM 2.0 handle registry, 0x81000001 is reserved for the primary
// RSA Storage Root Key (SRK), while 0x81000002 is recommended for ECC.
//
// In Windows (PCPKsp.dll), handle 0x81000002 is repurposed as an RSA signing
// key, and the ECC Storage Root Key is hardcoded to handle 0x81000009:
//   - TpmKey20Ecc::ReadParent / GetEccSrk explicitly probes handle 0x81000009
//     via TPM2_ReadPublic.
//   - If absent, GetEccSrk creates a NIST P-256 primary key under TPM_RH_OWNER
//     (objectAttributes = 0x00030472) and persists it to handle 0x81000009 via
//     TPM2_EvictControl.
//   - When importing opaque ECC blobs (NCryptImportKey), PCPKsp.dll
//     unconditionally passes 0x81000009 as the parentHandle to TPM2_Load.
//
// The handle can be verified on a provisioned machine by executing
// TPM2_ReadPublic(0x81000009) via TBS, which returns a TPM_ALG_ECC key with
// attributes 0x00030472.
constexpr uint32_t kEccSrkHandle = 0x81000009;

enum class ProviderType {
  // Keys will be backed by a TPM. Requires TPM support.
  kTPM,

  // Keys will be backed by software. Widely available.
  kSoftware
};

// Identifies the purpose of the key to be generated.
enum class KeyUsage {
  // The key will be used for signing data (e.g. a session binding key).
  kSigning,
  // The key will be used as an attestation key (e.g. an AIK).
  kAttestation
};

// Holds the results of a successful key generation or loading.
struct KeyDetails {
  // The handle to the key.
  ScopedNCryptKey key;
  // The wrapped key blob that can be used to restore the key later.
  std::vector<uint8_t> wrapped_key;
  // The SubjectPublicKeyInfo for the public key.
  std::vector<uint8_t> spki;
  // The algorithm used for the key.
  sign::SignatureKind algo = sign::ECDSA_SHA256;
};

// WinKeyImpl shares common implementation for unexportable keys on Windows.
template <typename BaseInterface>
class WinKeyImpl : public BaseInterface {
 public:
  WinKeyImpl(ProviderType provider_type, KeyDetails details)
      : provider_type_(provider_type),
        key_(std::move(details.key)),
        wrapped_key_(std::move(details.wrapped_key)),
        spki_(std::move(details.spki)),
        algo_(details.algo) {}

  sign::SignatureKind Algorithm() const override { return algo_; }

  std::vector<uint8_t> GetSubjectPublicKeyInfo() const override {
    return spki_;
  }

  std::vector<uint8_t> GetWrappedKey() const override { return wrapped_key_; }

  bool IsHardwareBacked() const override {
    return provider_type_ == ProviderType::kTPM;
  }

  NCRYPT_KEY_HANDLE GetNCryptKeyHandle() const override { return key_.get(); }

 protected:
  const ProviderType provider_type_;
  ScopedNCryptKey key_;
  const std::vector<uint8_t> wrapped_key_;
  const std::vector<uint8_t> spki_;
  const sign::SignatureKind algo_;
};

LPCWSTR GetWindowsIdentifierForProvider(ProviderType type) {
  switch (type) {
    case ProviderType::kTPM:
      return MS_PLATFORM_CRYPTO_PROVIDER;
    case ProviderType::kSoftware:
      return MS_KEY_STORAGE_PROVIDER;
  }
}

std::u16string KeyIdToWindowsLabel(base::span<const uint8_t> key_id) {
  return u"unexportable-key-" + base::UTF8ToUTF16(base::Base64Encode(key_id));
}

template <typename T>
using SecurityStatusOr = base::expected<T, SECURITY_STATUS>;

template <typename T>
SecurityStatusOr<T> GetNCryptProperty(NCRYPT_HANDLE handle, LPCWSTR property) {
  T value{};
  DWORD cb_value = 0;
  SECURITY_STATUS status =
      NCryptGetProperty(handle, property, reinterpret_cast<PBYTE>(&value),
                        sizeof(value), &cb_value, 0);
  if (FAILED(status)) {
    return base::unexpected(status);
  }
  CHECK_EQ(cb_value, sizeof(value));
  return base::ok(value);
}

// Sets a property to a DWORD or to a wide string literal, which is sent with
// its terminating null. NCryptSetProperty sends sizeof(value) bytes, and the
// Platform Crypto Provider expects four for the DWORD properties set here.
// `value` must be exactly a DWORD or a `wchar_t` array, so a wider or narrower
// integer or a pointer fails to compile instead of being silently converted.
template <typename T>
SecurityStatusOr<void> SetNCryptProperty(NCRYPT_HANDLE handle,
                                         LPCWSTR property,
                                         const T& value)
  requires std::same_as<DWORD, T> ||
           (std::is_bounded_array_v<T> &&
            std::same_as<wchar_t, std::remove_extent_t<T>>)
{
  SECURITY_STATUS status = NCryptSetProperty(
      handle, property,
      const_cast<PBYTE>(reinterpret_cast<const BYTE*>(&value)), sizeof(value),
      0);
  return SUCCEEDED(status) ? SecurityStatusOr<void>()
                           : base::unexpected(status);
}

SecurityStatusOr<void> SetNCryptStringProperty(
    NCRYPT_HANDLE handle,
    LPCWSTR property,
    base::span<const wchar_t> value_with_nul) {
  CHECK(!value_with_nul.empty() && value_with_nul.back() == L'\0');
  base::span<const uint8_t> bytes = base::as_bytes(value_with_nul);
  SECURITY_STATUS status =
      NCryptSetProperty(handle, property, const_cast<PBYTE>(bytes.data()),
                        base::checked_cast<DWORD>(bytes.size()), /*dwFlags=*/0);
  return SUCCEEDED(status) ? SecurityStatusOr<void>()
                           : base::unexpected(status);
}

// Logs `status` and `selected_algorithm` to an error histogram capturing that
// `operation` failed for a TPM-backed key.
void LogTPMOperationError(UnexportableKeyOperation operation,
                          HRESULT status,
                          std::optional<sign::SignatureKind> selected_algorithm,
                          bool open_storage_provider_error = false) {
  // There are two cases that can be recorded without a `selected_algorithm`:
  //    1- OpenStorageProvider errors because these happen before an algorithm
  //       is chosen.
  //    2- Errors during `kWrappedKeyCreation` TPM operation.
  if (!open_storage_provider_error) {
    CHECK_EQ(!selected_algorithm.has_value(),
             (operation == UnexportableKeyOperation::kWrappedKeyCreation ||
              operation ==
                  UnexportableKeyOperation::kWrappedAttestationKeyCreation));
  }

  std::string algorithm_string =
      selected_algorithm ? AlgorithmToString(*selected_algorithm) : "";
  base::UmaHistogramSparse(absl::StrFormat("Crypto.TPMOperation.Win.%v%s.Error",
                                           operation, algorithm_string),
                           status);
}

// BCryptAlgorithmFor returns the BCrypt algorithm ID for the given Chromium
// signing algorithm.
std::optional<LPCWSTR> BCryptAlgorithmFor(sign::SignatureKind algo) {
  switch (algo) {
    case sign::RSA_PKCS1_SHA256:
      return BCRYPT_RSA_ALGORITHM;

    case sign::ECDSA_SHA256:
      return BCRYPT_ECDSA_P256_ALGORITHM;

    case sign::ECDSA_SHA384:
      return BCRYPT_ECDSA_P384_ALGORITHM;

    default:
      return std::nullopt;
  }
}

// The curve-specific constants of an ECDSA signing algorithm.
struct EcdsaCurve {
  // `dwMagic` of a `BCRYPT_ECCKEY_BLOB` holding a public key on this curve.
  uint32_t public_magic = 0;
  // Value of `NCRYPT_ECC_CURVE_NAME_PROPERTY` for keys on this curve.
  std::wstring_view curve_name;
  // Size of a field element in bytes.
  size_t field_size = 0;
  // The hash that the signing algorithm pairs with this curve.
  hash::HashKind hash = hash::kSha256;
  // The same hash as a TPM algorithm ID.
  tpm::TpmAlgHash tpm_hash = tpm::TPM_ALG_SHA256;
  // Imports an X9.62 point on this curve.
  std::optional<keypair::PublicKey> (*from_x962_point)(
      base::span<const uint8_t>) = nullptr;
};

// `algo` must be `ECDSA_SHA256`, `ECDSA_SHA384` or `ECDSA_SHA512`.
EcdsaCurve EcdsaCurveFor(sign::SignatureKind algo) {
  switch (algo) {
    case sign::ECDSA_SHA256:
      return {.public_magic = BCRYPT_ECDSA_PUBLIC_P256_MAGIC,
              .curve_name = BCRYPT_ECC_CURVE_NISTP256,
              .field_size = 32,
              .hash = hash::kSha256,
              .tpm_hash = tpm::TPM_ALG_SHA256,
              .from_x962_point = &keypair::PublicKey::FromEcP256Point};
    case sign::ECDSA_SHA384:
      return {.public_magic = BCRYPT_ECDSA_PUBLIC_P384_MAGIC,
              .curve_name = BCRYPT_ECC_CURVE_NISTP384,
              .field_size = 48,
              .hash = hash::kSha384,
              .tpm_hash = tpm::TPM_ALG_SHA384,
              .from_x962_point = &keypair::PublicKey::FromEcP384Point};
    case sign::ECDSA_SHA512:
      return {.public_magic = BCRYPT_ECDSA_PUBLIC_P521_MAGIC,
              .curve_name = BCRYPT_ECC_CURVE_NISTP521,
              .field_size = 66,
              .hash = hash::kSha512,
              .tpm_hash = tpm::TPM_ALG_SHA512,
              .from_x962_point = &keypair::PublicKey::FromEcP521Point};
    default:
      NOTREACHED();
  }
}

// GetBestSupported returns the first element of |acceptable_algorithms| that
// |provider| supports, or |nullopt| if there isn't any.
std::optional<sign::SignatureKind> GetBestSupported(
    NCRYPT_PROV_HANDLE provider,
    base::span<const sign::SignatureKind> acceptable_algorithms) {
  for (auto algo : acceptable_algorithms) {
    std::optional<LPCWSTR> bcrypto_algo_name = BCryptAlgorithmFor(algo);
    if (!bcrypto_algo_name) {
      continue;
    }

    SCOPED_MAY_LOAD_LIBRARY_AT_BACKGROUND_PRIORITY();
    SECURITY_STATUS status = NCryptIsAlgSupported(provider, *bcrypto_algo_name,
                                                  /*flags=*/0);
    if (FAILED(status)) {
      // `NTE_NOT_SUPPORTED` is expected when an algorithm is not supported.
      // Avoid recording it as an error as it may unnecessarily clutter the
      // metrics.
      //
      // https://learn.microsoft.com/en-us/windows/win32/api/ncrypt/nf-ncrypt-ncryptisalgsupported#return-value
      if (status != NTE_NOT_SUPPORTED) {
        LogTPMOperationError(UnexportableKeyOperation::kSelectAlgorithm, status,
                             algo);
      }
      continue;
    }
    return algo;
  }

  return std::nullopt;
}

// GetKeyProperty returns the given NCrypt key property of |key|.
std::optional<std::vector<uint8_t>> GetKeyProperty(NCRYPT_KEY_HANDLE key,
                                                   LPCWSTR property) {
  SCOPED_MAY_LOAD_LIBRARY_AT_BACKGROUND_PRIORITY();
  DWORD size;
  if (FAILED(NCryptGetProperty(key, property, nullptr, 0, &size, 0))) {
    return std::nullopt;
  }

  std::vector<uint8_t> ret(size);
  if (FAILED(
          NCryptGetProperty(key, property, ret.data(), ret.size(), &size, 0))) {
    return std::nullopt;
  }
  CHECK_EQ(ret.size(), size);

  return ret;
}

// GetKeyStringProperty returns the given NCrypt key property of `key` as a
// string, removing the trailing null character if present.
std::optional<std::wstring> GetKeyStringProperty(NCRYPT_KEY_HANDLE key,
                                                 LPCWSTR property) {
  return GetKeyProperty(key, property)
      .transform([](base::span<const uint8_t> bytes) {
        auto chars = base::subtle::reinterpret_span<const wchar_t>(bytes);
        std::wstring_view str = {chars.data(), chars.size()};
        if (str.ends_with(L'\0')) {
          str.remove_suffix(1);
        }
        return std::wstring(str);
      });
}

// Returns true if the key has the NCRYPT_PCP_IDENTITY_KEY flag set in its
// usage policy. This flag indicates that the key is an Attestation Identity
// Key (AIK) restricted by the TPM, meaning it cannot be used to sign arbitrary
// data.
bool IsIdentityKey(NCRYPT_KEY_HANDLE key) {
  auto usage_policy =
      GetNCryptProperty<DWORD>(key, NCRYPT_PCP_KEY_USAGE_POLICY_PROPERTY);
  return usage_policy.has_value() &&
         ((*usage_policy & NCRYPT_PCP_IDENTITY_KEY) != 0);
}

// ExportKey returns |key| exported in the given format or nullopt on error.
SecurityStatusOr<std::vector<uint8_t>> ExportKey(NCRYPT_KEY_HANDLE key,
                                                 LPCWSTR format) {
  SCOPED_MAY_LOAD_LIBRARY_AT_BACKGROUND_PRIORITY();
  DWORD output_size;
  SECURITY_STATUS status =
      NCryptExportKey(key, 0, format, nullptr, nullptr, 0, &output_size, 0);
  if (FAILED(status)) {
    return base::unexpected(status);
  }

  std::vector<uint8_t> output(output_size);
  status = NCryptExportKey(key, 0, format, nullptr, output.data(),
                           output.size(), &output_size, 0);
  if (FAILED(status)) {
    return base::unexpected(status);
  }
  CHECK_EQ(output.size(), output_size);

  return output;
}

SecurityStatusOr<std::vector<uint8_t>> SignMldsa(
    NCRYPT_KEY_HANDLE key,
    base::span<const uint8_t> message) {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::WILL_BLOCK);
  // ML-DSA signs the message itself, so `NCryptSignHash()` takes it in place of
  // a hash. Null padding info selects pure ML-DSA with an empty context.
  DWORD signature_size = 0;
  SCOPED_MAY_LOAD_LIBRARY_AT_BACKGROUND_PRIORITY();
  SECURITY_STATUS status = NCryptSignHash(
      key, /*pPaddingInfo=*/nullptr, const_cast<BYTE*>(message.data()),
      base::checked_cast<DWORD>(message.size()), /*pbSignature=*/nullptr,
      /*cbSignature=*/0, &signature_size, NCRYPT_SILENT_FLAG);
  if (FAILED(status)) {
    return base::unexpected(status);
  }
  std::vector<uint8_t> signature(signature_size);
  status = NCryptSignHash(
      key, /*pPaddingInfo=*/nullptr, const_cast<BYTE*>(message.data()),
      base::checked_cast<DWORD>(message.size()), signature.data(),
      signature.size(), &signature_size, NCRYPT_SILENT_FLAG);
  if (FAILED(status)) {
    return base::unexpected(status);
  }
  signature.resize(signature_size);
  return signature;
}

SecurityStatusOr<keypair::PublicKey> ExportMldsaPublicKey(
    NCRYPT_KEY_HANDLE key,
    sign::SignatureKind signature_kind) {
  // The blob is a `BCRYPT_PQDSA_KEY_BLOB` header, followed by the parameter set
  // name and the raw public key.
  // https://learn.microsoft.com/en-us/windows/win32/seccng/bcrypt/ns-bcrypt-bcrypt_pqdsa_key_blob
  ASSIGN_OR_RETURN(const std::vector<uint8_t> blob,
                   ExportKey(key, BCRYPT_PQDSA_PUBLIC_BLOB));
  base::SpanReader reader(base::span{blob});
  const auto header = reader.ReadNativeEndian<BCRYPT_PQDSA_KEY_BLOB>();
  if (!header || !reader.Skip(header->cbParameterSet)) {
    return base::unexpected(NTE_FAIL);
  }
  std::optional<keypair::PublicKey> public_key;
  switch (signature_kind) {
    case sign::MLDSA_44:
      public_key =
          keypair::PublicKey::FromMldsa44PublicKey(reader.remaining_span());
      break;
    case sign::MLDSA_65:
      public_key =
          keypair::PublicKey::FromMldsa65PublicKey(reader.remaining_span());
      break;
    case sign::MLDSA_87:
      public_key =
          keypair::PublicKey::FromMldsa87PublicKey(reader.remaining_span());
      break;
    default:
      NOTREACHED();
  }
  return base::OptionalToExpected(std::move(public_key), NTE_FAIL);
}

// Returns whether the provider of `provider_type` can create an ML-DSA-65 key
// with `creation_flags` and sign with it, or the first step that failed.
internal::WinMldsaSupport ProbeMldsaSupport(ProviderType provider_type,
                                            DWORD creation_flags) {
  using internal::WinMldsaSupport;
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::WILL_BLOCK);
  // Each provider loads its own DLLs, so boost on every call.
  SCOPED_MAY_LOAD_LIBRARY_AT_BACKGROUND_PRIORITY_REPEATEDLY();

  ScopedNCryptProvider provider;
  if (FAILED(NCryptOpenStorageProvider(
          ScopedNCryptProvider::Receiver(provider).get(),
          GetWindowsIdentifierForProvider(provider_type), /*flags=*/0))) {
    return WinMldsaSupport::kProviderUnavailable;
  }
  if (FAILED(NCryptIsAlgSupported(provider.get(), NCRYPT_MLDSA_ALGORITHM,
                                  /*flags=*/0))) {
    return WinMldsaSupport::kAlgorithmNotSupported;
  }

  // A null key name makes the key ephemeral, so the probe leaves nothing
  // behind.
  ScopedNCryptKey key;
  if (FAILED(NCryptCreatePersistedKey(
          provider.get(), ScopedNCryptKey::Receiver(key).get(),
          NCRYPT_MLDSA_ALGORITHM, /*pszKeyName=*/nullptr,
          /*dwLegacyKeySpec=*/0, creation_flags))) {
    return WinMldsaSupport::kKeyCreationFailed;
  }
  if (!SetNCryptProperty(key.get(), NCRYPT_PARAMETER_SET_NAME_PROPERTY,
                         BCRYPT_MLDSA_PARAMETER_SET_65) ||
      FAILED(NCryptFinalizeKey(key.get(), NCRYPT_SILENT_FLAG))) {
    return WinMldsaSupport::kKeyCreationFailed;
  }

  std::array<uint8_t, 4> message = {1, 2, 3, 4};
  ASSIGN_OR_RETURN(
      const std::vector<uint8_t> signature, SignMldsa(key.get(), message),
      [](SECURITY_STATUS) { return WinMldsaSupport::kSigningFailed; });
  ASSIGN_OR_RETURN(
      const keypair::PublicKey public_key,
      ExportMldsaPublicKey(key.get(), sign::MLDSA_65),
      [](SECURITY_STATUS) { return WinMldsaSupport::kPublicKeyExportFailed; });

  return sign::Verify(sign::MLDSA_65, public_key, message, signature)
             ? WinMldsaSupport::kSupported
             : WinMldsaSupport::kVerificationFailed;
}

// Parses the public key in `blob`, the `BCRYPT_ECCPUBLIC_BLOB` exported from
// `key`, or returns nullopt if it is not on the curve of `algo`.
std::optional<keypair::PublicKey> EcdsaPublicKeyFromBlob(
    NCRYPT_KEY_HANDLE key,
    base::span<const uint8_t> blob,
    sign::SignatureKind algo) {
  const EcdsaCurve curve = EcdsaCurveFor(algo);

  // The exported key is a `BCRYPT_ECCKEY_BLOB` followed by the bytes of the
  // public key itself.
  // https://docs.microsoft.com/en-us/windows/win32/api/bcrypt/ns-bcrypt-bcrypt_ecckey_blob
  base::SpanReader reader(blob);
  ASSIGN_OR_RETURN(const auto header,
                   reader.ReadNativeEndian<BCRYPT_ECCKEY_BLOB>());
  base::span key_bytes = reader.remaining_span();
  // |cbKey| is documented[1] as "the length, in bytes, of the key". It is
  // not. For ECDSA public keys it is the length of a field element.
  if ((header.dwMagic != curve.public_magic &&
       header.dwMagic != BCRYPT_ECDSA_PUBLIC_GENERIC_MAGIC) ||
      header.cbKey != curve.field_size ||
      key_bytes.size() != 2 * curve.field_size) {
    return std::nullopt;
  }

  // Sometimes NCrypt will return a generic dwMagic even when asked for a
  // specific curve. In that case, do extra validation to make sure that `key`
  // is in fact on the expected curve.
  if (header.dwMagic == BCRYPT_ECDSA_PUBLIC_GENERIC_MAGIC) {
    if (GetKeyStringProperty(key, NCRYPT_ECC_CURVE_NAME_PROPERTY) !=
        curve.curve_name) {
      return std::nullopt;
    }
  }

  std::vector<uint8_t> x962 = {POINT_CONVERSION_UNCOMPRESSED};
  x962.append_range(key_bytes);

  return curve.from_x962_point(x962);
}

// Returns the SPKI of the public key in `blob`, the `BCRYPT_ECCPUBLIC_BLOB`
// exported from `key`, or nullopt if it is not on the curve of `algo`.
std::optional<std::vector<uint8_t>> EcdsaSpkiFromBlob(
    NCRYPT_KEY_HANDLE key,
    base::span<const uint8_t> blob,
    sign::SignatureKind algo) {
  return EcdsaPublicKeyFromBlob(key, blob, algo).transform([](const auto& key) {
    return key.ToSubjectPublicKeyInfo();
  });
}

SecurityStatusOr<keypair::PublicKey> ExportEcdsaPublicKey(
    NCRYPT_KEY_HANDLE key,
    sign::SignatureKind algo) {
  ASSIGN_OR_RETURN(const std::vector<uint8_t> blob,
                   ExportKey(key, BCRYPT_ECCPUBLIC_BLOB));
  return base::OptionalToExpected(EcdsaPublicKeyFromBlob(key, blob, algo),
                                  NTE_FAIL);
}

// Returns the SPKI of `key`, or nullopt if it is not an ECDSA key on the curve
// of `algo`.
std::optional<std::vector<uint8_t>> GetECDSASPKI(NCRYPT_KEY_HANDLE key,
                                                 sign::SignatureKind algo) {
  return base::OptionalFromExpected(ExportEcdsaPublicKey(key, algo))
      .transform([](const auto& key) { return key.ToSubjectPublicKeyInfo(); });
}

SecurityStatusOr<keypair::PublicKey> ExportRsaPublicKey(NCRYPT_KEY_HANDLE key) {
  ASSIGN_OR_RETURN(const std::vector<uint8_t> pub_key,
                   ExportKey(key, BCRYPT_RSAPUBLIC_BLOB));

  // The exported key is a `BCRYPT_RSAKEY_BLOB` followed by the bytes of the
  // key itself.
  // https://docs.microsoft.com/en-us/windows/win32/api/bcrypt/ns-bcrypt-bcrypt_rsakey_blob
  base::SpanReader reader(base::span{pub_key});
  const auto header = reader.ReadNativeEndian<BCRYPT_RSAKEY_BLOB>();
  if (!header) {
    return base::unexpected(NTE_FAIL);
  }
  base::span key_bytes = reader.remaining_span();
  if (header->Magic != static_cast<ULONG>(BCRYPT_RSAPUBLIC_MAGIC)) {
    return base::unexpected(NTE_FAIL);
  }

  if (key_bytes.size() <
      base::ClampedNumeric<size_t>(header->cbPublicExp) + header->cbModulus) {
    return base::unexpected(NTE_FAIL);
  }

  auto [e_bytes, rest_bytes] = key_bytes.split_at(header->cbPublicExp);
  auto n_bytes = rest_bytes.first(header->cbModulus);

  return base::OptionalToExpected(
      keypair::PublicKey::FromRsaPublicKeyComponents(n_bytes, e_bytes),
      NTE_FAIL);
}

std::optional<std::vector<uint8_t>> GetRSASPKI(NCRYPT_KEY_HANDLE key) {
  return base::OptionalFromExpected(ExportRsaPublicKey(key))
      .transform([](const auto& key) { return key.ToSubjectPublicKeyInfo(); });
}

SecurityStatusOr<std::vector<uint8_t>> SignECDSA(
    NCRYPT_KEY_HANDLE key,
    sign::SignatureKind algo,
    base::span<const uint8_t> data) {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::WILL_BLOCK);

  const EcdsaCurve curve = EcdsaCurveFor(algo);
  std::vector<uint8_t> digest = hash::Hash(curve.hash, data);
  // The signature is written as a pair of big-endian field elements.
  std::vector<uint8_t> sig(2 * curve.field_size);
  DWORD sig_size;
  {
    SCOPED_MAY_LOAD_LIBRARY_AT_BACKGROUND_PRIORITY();
    SECURITY_STATUS status =
        NCryptSignHash(key, nullptr, digest.data(), digest.size(), sig.data(),
                       sig.size(), &sig_size, NCRYPT_SILENT_FLAG);
    if (FAILED(status)) {
      return base::unexpected(status);
    }
  }
  CHECK_EQ(sig.size(), sig_size);

  auto [r_bytes, s_bytes] = base::span(sig).split_at(curve.field_size);
  return base::OptionalToExpected(
      ConvertEcdsaRawComponentsToDer(r_bytes, s_bytes), NTE_FAIL);
}

SecurityStatusOr<std::vector<uint8_t>> SignRSA(NCRYPT_KEY_HANDLE key,
                                               base::span<const uint8_t> data) {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::WILL_BLOCK);

  std::array<uint8_t, hash::kSha256Size> digest = hash::Sha256(data);
  BCRYPT_PKCS1_PADDING_INFO padding_info = {0};
  padding_info.pszAlgId = NCRYPT_SHA256_ALGORITHM;

  DWORD sig_size;
  SCOPED_MAY_LOAD_LIBRARY_AT_BACKGROUND_PRIORITY();
  SECURITY_STATUS status =
      NCryptSignHash(key, &padding_info, digest.data(), digest.size(), nullptr,
                     0, &sig_size, NCRYPT_SILENT_FLAG | BCRYPT_PAD_PKCS1);
  if (FAILED(status)) {
    return base::unexpected(status);
  }

  std::vector<uint8_t> sig(sig_size);
  status = NCryptSignHash(key, &padding_info, digest.data(), digest.size(),
                          sig.data(), sig.size(), &sig_size,
                          NCRYPT_SILENT_FLAG | BCRYPT_PAD_PKCS1);
  if (FAILED(status)) {
    return base::unexpected(status);
  }
  CHECK_EQ(sig.size(), sig_size);

  return sig;
}

ScopedNCryptKey LoadWrappedKey(base::span<const uint8_t> wrapped,
                               ProviderType provider_type,
                               KeyUsage usage) {
  SCOPED_MAY_LOAD_LIBRARY_AT_BACKGROUND_PRIORITY();
  ScopedNCryptProvider provider;
  SECURITY_STATUS status =
      NCryptOpenStorageProvider(ScopedNCryptProvider::Receiver(provider).get(),
                                GetWindowsIdentifierForProvider(provider_type),
                                /*flags=*/0);
  UnexportableKeyOperation operation =
      usage == KeyUsage::kAttestation
          ? UnexportableKeyOperation::kWrappedAttestationKeyCreation
          : UnexportableKeyOperation::kWrappedKeyCreation;
  if (FAILED(status)) {
    LogTPMOperationError(operation, status, std::nullopt,
                         /*open_storage_provider_error=*/true);
    return ScopedNCryptKey();
  }

  ScopedNCryptKey key;
  SECURITY_STATUS import_status = -1;
  if (provider_type == ProviderType::kSoftware) {
    // Software keys are labelled with a random identifier. Attempt to obtain a
    // handle from the identifier.
    std::u16string key_label = KeyIdToWindowsLabel(wrapped);
    import_status =
        NCryptOpenKey(provider.get(), ScopedNCryptKey::Receiver(key).get(),
                      base::as_wcstr(key_label),
                      /*dwLegacyKeySpec=*/0, /*dwFlags=*/0);
  } else {
    // TPM keys use an undocumented Windows feature to export a wrapped key.
    // Attempt to obtain a handle from the wrapped key.
    import_status = NCryptImportKey(
        provider.get(), /*hImportKey=*/NULL, BCRYPT_OPAQUE_KEY_BLOB,
        /*pParameterList=*/nullptr, ScopedNCryptKey::Receiver(key).get(),
        const_cast<PBYTE>(wrapped.data()), wrapped.size(),
        /*dwFlags=*/NCRYPT_SILENT_FLAG);
  }
  if (FAILED(import_status)) {
    LogTPMOperationError(operation, import_status, std::nullopt);
    return ScopedNCryptKey();
  }
  return key;
}

// Builds a Windows Platform Crypto Provider (PCP) opaque key blob
// (BCRYPT_OPAQUE_KEY_BLOB) from the TPM2_Create response. This function is
// strictly TPM 2.0 only, formatting the TPM2_Create outputs into a
// PCP_KEY_BLOB_WIN8 structure with pcpType = 2 (PCPTYPE_TPM20).
//
// The binary layout corresponds to the PCP_KEY_BLOB_WIN8 structure used by the
// Microsoft Platform Crypto Provider for TPM 2.0 keys. See:
// https://github.com/microsoft/TSS.MSR/tree/main/PCPTool.v11
std::vector<uint8_t> BuildWrappedAttestationKey(
    const tpm::CreateResponse& response) {
  // Layout for BCRYPT_OPAQUE_KEY_BLOB under Windows 8+ for TPM 2.0 keys.
  // See
  // https://raw.githack.com/microsoft/TSS.MSR/master/PCPTool.v11/Using%20the%20Windows%208%20Platform%20Crypto%20Provider%20and%20Associated%20TPM%20Functionality.pdf#page=25
  struct PCP_KEY_BLOB_WIN8 {
    DWORD magic = 0x4D504350;  // 'MPCP'
    DWORD cbHeader = sizeof(PCP_KEY_BLOB_WIN8);
    DWORD pcpType = 2;  // PCP_TYPE_TPM20
    DWORD flags = 0;
    ULONG cbPublic = 0;
    ULONG cbPrivate = 0;
    ULONG cbMigrationPublic = 0;
    ULONG cbMigrationPrivate = 0;
    ULONG cbPolicyDigestList = 0;
    ULONG cbPCRBinding = 0;
    ULONG cbPCRDigest = 0;
    ULONG cbEncryptedSecret = 0;
    ULONG cbTpm12HostageBlob = 0;
  };

  const PCP_KEY_BLOB_WIN8 header{
      .flags = NCRYPT_PCP_IDENTITY_KEY,
      .cbPublic = base::checked_cast<ULONG>(response.out_public.size()),
      .cbPrivate = base::checked_cast<ULONG>(response.out_private.size()),
  };

  std::vector<uint8_t> wrapped_key(header.cbHeader + header.cbPublic +
                                   header.cbPrivate);
  base::SpanWriter<uint8_t> writer(wrapped_key);
  writer.Write(base::byte_span_from_ref(header));
  writer.Write(response.out_public);
  writer.Write(response.out_private);
  CHECK_EQ(writer.remaining(), 0u);

  return wrapped_key;
}

// ECDSASigningKey wraps a P-256 or P-384 ECDSA key stored in the given
// provider.
class ECDSASigningKey : public WinKeyImpl<UnexportableSigningKey> {
 public:
  ECDSASigningKey(ProviderType provider_type, KeyDetails details)
      : WinKeyImpl(provider_type, std::move(details)) {}

  std::optional<std::vector<uint8_t>> SignSlowly(
      base::span<const uint8_t> data) override {
    return base::OptionalFromExpected(
        SignECDSA(key_.get(), Algorithm(), data)
            .transform_error([&](SECURITY_STATUS status) {
              LogTPMOperationError(UnexportableKeyOperation::kMessageSigning,
                                   status, Algorithm());
              return status;
            }));
  }

  bool SupportsTls13() override { return true; }
};

// RSASigningKey wraps a RSA key stored in the given provider.
class RSASigningKey : public WinKeyImpl<UnexportableSigningKey> {
 public:
  RSASigningKey(ProviderType provider_type, KeyDetails details)
      : WinKeyImpl(provider_type, std::move(details)) {}

  std::optional<std::vector<uint8_t>> SignSlowly(
      base::span<const uint8_t> data) override {
    return base::OptionalFromExpected(
        SignRSA(key_.get(), data).transform_error([&](SECURITY_STATUS status) {
          LogTPMOperationError(UnexportableKeyOperation::kMessageSigning,
                               status, Algorithm());
          return status;
        }));
  }

  bool SupportsTls13() override {
    if (!is_compatible_with_tls13.has_value()) {
      is_compatible_with_tls13 = CanSignPssWithExpectedSaltLength();
    }

    return is_compatible_with_tls13.value();
  }

 private:
  bool CanSignPssWithExpectedSaltLength() {
    // TLS 1.3 requires support of RSA-PSS algorithm with Salt Length == Hash
    // Length (32 bytes for SHA-256).
    BCRYPT_PSS_PADDING_INFO padding_info = {0};
    padding_info.pszAlgId = BCRYPT_SHA256_ALGORITHM;
    padding_info.cbSalt = 32;

    constexpr auto dummy_data = std::to_array<uint8_t>({
        0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a,
        0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15,
        0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f,
    });

    auto dummy_hash = hash::Sha256(dummy_data);
    DWORD cb_signature = 0;

    if (FAILED(NCryptSignHash(key_.get(), &padding_info, dummy_hash.data(),
                              dummy_hash.size(), nullptr, 0, &cb_signature,
                              NCRYPT_SILENT_FLAG | NCRYPT_PAD_PSS_FLAG))) {
      return false;
    }

    std::vector<uint8_t> signature(cb_signature);
    if (FAILED(NCryptSignHash(key_.get(), &padding_info, dummy_hash.data(),
                              dummy_hash.size(), signature.data(),
                              signature.size(), &cb_signature,
                              NCRYPT_SILENT_FLAG | NCRYPT_PAD_PSS_FLAG))) {
      return false;
    }

    auto public_key = keypair::PublicKey::FromSubjectPublicKeyInfo(spki_);
    if (!public_key) {
      return false;
    }

    return sign::Verify(sign::SignatureKind::RSA_PSS_SHA256, public_key.value(),
                        dummy_data, signature);
  }

  std::optional<bool> is_compatible_with_tls13;
};

// Dynamically loading tbs.dll prevents the browser from crashing on startup
// if the Windows TPM Base Services are missing or disabled.
bool IsTbsAvailable() {
  static const bool is_available = [] {
    SCOPED_MAY_LOAD_LIBRARY_AT_BACKGROUND_PRIORITY();

    // Resolve all delay-loaded imports for tbs.dll on the first call to
    // prevent failed loads being treated as a fatal failure later, which
    // can happen in rare cases due to missing or corrupted DLL file.
    base::expected<bool, HRESULT> load_result =
        base::win::LoadAllImportsForDllUnchecked("tbs.dll");
    bool available = load_result.value_or(false);
    base::UmaHistogramSparse(
        "Crypto.TPMOperation.Win.LoadTBSLibrary.Result",
        available
            ? S_OK
            : load_result.error_or(HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND)));
    return available;
  }();
  return is_available;
}

// Returns the TPM version reported by TBS, or nullopt if there is no usable
// TPM. Cached for the lifetime of the process. The first call loads tbs.dll.
std::optional<UINT32> GetTpmVersion() {
  static const auto tpm_version = []() -> std::optional<UINT32> {
    if (!IsTbsAvailable()) {
      return std::nullopt;
    }
    TPM_DEVICE_INFO tpm_info{};
    if (::Tbsi_GetDeviceInfo(sizeof(tpm_info), &tpm_info) != TBS_SUCCESS) {
      return std::nullopt;
    }
    return tpm_info.tpmVersion;
  }();
  return tpm_version;
}

// Maps a TPM operation (represented by a TPM command) to a
// UnexportableKeyOperation enum.
//
// NOTE: Right now only restricted signing keys directly issue commands to the
// TPM. Regular signing keys are completely supported by the higher level NCrypt
// library. The mapping here needs to be changed should this cease to be the
// case.
std::optional<UnexportableKeyOperation> TpmCommandToOperation(
    tpm::TpmCommand command) {
  switch (command) {
    case tpm::TpmCommand::kCreate:
    case tpm::TpmCommand::kCreatePrimary:
      return UnexportableKeyOperation::kNewAttestationKeyCreation;
    case tpm::TpmCommand::kSign:
      return UnexportableKeyOperation::kRestrictedMessageSigning;

    case tpm::TpmCommand::kHash:
    case tpm::TpmCommand::kHashSequenceStart:
    case tpm::TpmCommand::kSequenceComplete:
    case tpm::TpmCommand::kSequenceUpdate:
      return UnexportableKeyOperation::kMessageHashing;
    case tpm::TpmCommand::kFlushContext:
      return std::nullopt;
  }

  NOTREACHED();
}

void LogTpmExtractPropertyResult(tpm::TpmCommand command,
                                 SECURITY_STATUS status,
                                 sign::SignatureKind algorithm) {
  base::UmaHistogramSparse(
      absl::StrFormat("Crypto.TPMOperation.Win.Tpm%vExtractProperty.Result",
                      command),
      status);
  if (auto op = TpmCommandToOperation(command)) {
    LogTPMOperationError(*op, status, algorithm);
  }
}

std::optional<TBS_HCONTEXT> GetTbsContext(NCRYPT_KEY_HANDLE key_handle,
                                          tpm::TpmCommand command,
                                          sign::SignatureKind algorithm) {
  auto log_extract_property_error = [&](SECURITY_STATUS status) {
    LogTpmExtractPropertyResult(command, status, algorithm);
    return std::nullopt;
  };

  ASSIGN_OR_RETURN(NCRYPT_PROV_HANDLE prov_handle,
                   GetNCryptProperty<NCRYPT_PROV_HANDLE>(
                       key_handle, NCRYPT_PROVIDER_HANDLE_PROPERTY),
                   log_extract_property_error);

  ASSIGN_OR_RETURN(TBS_HCONTEXT h_context,
                   GetNCryptProperty<TBS_HCONTEXT>(
                       prov_handle, NCRYPT_PCP_PLATFORMHANDLE_PROPERTY),
                   log_extract_property_error);

  return h_context;
}

std::optional<uint32_t> GetTpmPlatformHandle(NCRYPT_KEY_HANDLE key_handle,
                                             tpm::TpmCommand command,
                                             sign::SignatureKind algorithm) {
  return base::OptionalFromExpected(
      GetNCryptProperty<uint32_t>(key_handle,
                                  NCRYPT_PCP_PLATFORMHANDLE_PROPERTY)
          .transform_error([&](SECURITY_STATUS status) {
            LogTpmExtractPropertyResult(command, status, algorithm);
            return status;
          }));
}

std::optional<std::vector<uint8_t>> SubmitTbsCommand(
    TBS_HCONTEXT h_context,
    tpm::TpmCommand command,
    base::span<const uint8_t> cmd,
    size_t max_resp_size,
    sign::SignatureKind algorithm) {
  // A max_resp_size buffer handles the maximum expected TPM response.
  // Heap-allocating it protects the local stack from potential buffer
  // overflow vulnerabilities in the OS API.
  std::vector<uint8_t> resp(max_resp_size);
  UINT32 resp_len = resp.size();
  TBS_RESULT tbs_result = ::Tbsip_Submit_Command(
      h_context, TBS_COMMAND_LOCALITY_ZERO, TBS_COMMAND_PRIORITY_NORMAL,
      cmd.data(), cmd.size(), resp.data(), &resp_len);

  // Overwriting tbs_result safely catches buggy API returns that indicate
  // more bytes were written than the buffer size, preventing false "Success"
  // codes from polluting UMA metrics.
  if (tbs_result == TBS_SUCCESS && resp_len > resp.size()) {
    tbs_result = TBS_E_INSUFFICIENT_BUFFER;
  }

  if (tbs_result != TBS_SUCCESS) {
    base::UmaHistogramSparse("Crypto.TPMOperation.Win.TbsSubmitCommand.Error",
                             tbs_result);
    ASSIGN_OR_RETURN(UnexportableKeyOperation op,
                     TpmCommandToOperation(command));
    LogTPMOperationError(op, tbs_result, algorithm);
    return std::nullopt;
  }

  resp.resize(resp_len);
  return resp;
}

template <typename T>
std::optional<T> ToOptionalAndRecordParseMetrics(
    tpm::TpmParseErrorOr<T> parsed_or_error) {
  auto parse_error = parsed_or_error.error_or(
      tpm::TpmParseError(tpm::kNoTpmParseErrorForMetrics));
  base::UmaHistogramEnumeration(
      absl::StrFormat("Crypto.TPMOperation.Win.Tpm%vParse.Result", T::kCommand),
      parse_error.type);
  base::UmaHistogramSparse(
      absl::StrFormat("Crypto.TPMOperation.Win.Tpm%vResponse.TpmResponseCode",
                      T::kCommand),
      parse_error.tpm_error_code.value_or(0));
  return base::OptionalFromExpected(std::move(parsed_or_error));
}

// Maximum buffer size for a TPM2B_MAX_BUFFER structure (e.g. TPM2_Hash data
// payload).
constexpr size_t kMaxTpmHashBufferSize = 1024;

// Maximum expected response buffer size for TPM commands (e.g. TPM2_Sign).
constexpr size_t kMaxTpmResponseSize = 4096;

// Holds the digest and validation ticket produced by hashing data with the TPM.
struct HashResult {
  std::vector<uint8_t> digest;
  std::vector<uint8_t> validation_ticket;
};

// Extracts the hash algorithm (`crypto::hash::HashKind`) from a
// `sign::SignatureKind`.
constexpr std::optional<hash::HashKind> ToHashKind(
    sign::SignatureKind algorithm) {
  switch (algorithm) {
    case sign::RSA_PKCS1_SHA256:
    case sign::ECDSA_SHA256:
    case sign::RSA_PSS_SHA256:
      return hash::kSha256;
    case sign::RSA_PKCS1_SHA384:
    case sign::ECDSA_SHA384:
    case sign::RSA_PSS_SHA384:
      return hash::kSha384;
    case sign::RSA_PKCS1_SHA512:
    case sign::ECDSA_SHA512:
    case sign::RSA_PSS_SHA512:
      return hash::kSha512;
    case sign::RSA_PKCS1_SHA1:
    case sign::ECDSA_SHA1:
    case sign::ED25519:
    case sign::MLDSA_44:
    case sign::MLDSA_65:
    case sign::MLDSA_87:
      return std::nullopt;
  }
}

// Hashes data using either single-shot TPM2_Hash (if data <= 1024 bytes) or
// streaming TPM sequence commands (TPM2_HashSequenceStart, TPM2_SequenceUpdate,
// TPM2_SequenceComplete) for larger buffers.
std::optional<HashResult> HashDataSlowly(TBS_HCONTEXT h_context,
                                         base::span<const uint8_t> data,
                                         sign::SignatureKind algorithm) {
  ASSIGN_OR_RETURN(const hash::HashKind hash_kind, ToHashKind(algorithm));
  if (data.size() <= kMaxTpmHashBufferSize) {
    std::vector<uint8_t> hash_cmd = tpm::BuildHashCommand(data, hash_kind);

    ASSIGN_OR_RETURN(
        std::vector<uint8_t> hash_resp,
        SubmitTbsCommand(h_context, tpm::TpmCommand::kHash, hash_cmd,
                         kMaxTpmResponseSize, algorithm));

    ASSIGN_OR_RETURN(
        tpm::HashResponse hash_parsed,
        ToOptionalAndRecordParseMetrics(tpm::ParseHashResponse(hash_resp)));

    return HashResult{
        .digest = std::move(hash_parsed.digest),
        .validation_ticket = std::move(hash_parsed.validation_ticket),
    };
  }

  // Multi-part hashing sequence for payloads larger than 1024 bytes.
  // 1. TPM2_HashSequenceStart
  std::vector<uint8_t> start_cmd =
      tpm::BuildHashSequenceStartCommand(hash_kind);

  ASSIGN_OR_RETURN(
      std::vector<uint8_t> start_resp,
      SubmitTbsCommand(h_context, tpm::TpmCommand::kHashSequenceStart,
                       start_cmd, kMaxTpmResponseSize, algorithm));

  ASSIGN_OR_RETURN(tpm::HashSequenceStartResponse start_parsed,
                   ToOptionalAndRecordParseMetrics(
                       tpm::ParseHashSequenceStartResponse(start_resp)));

  uint32_t sequence_handle = start_parsed.sequence_handle;

  // TPM2_HashSequenceStart allocates a transient sequence handle in the TPM's
  // volatile memory. If an error occurs before the sequence completes, we
  // must flush the context via TPM2_FlushContext to prevent leaking limited
  // TPM RAM resources (which would eventually cause TPM_RC_MEMORY /
  // TPM_RC_HANDLES). On success, TPM2_SequenceComplete automatically frees the
  // handle, so we cancel the cleanup guard.
  absl::Cleanup flush_guard = [h_context, sequence_handle, algorithm] {
    if (auto resp =
            SubmitTbsCommand(h_context, tpm::TpmCommand::kFlushContext,
                             tpm::BuildFlushContextCommand(sequence_handle),
                             kMaxTpmResponseSize, algorithm)) {
      ToOptionalAndRecordParseMetrics(tpm::ParseFlushContextResponse(*resp));
    }
  };

  // 2. Loop TPM2_SequenceUpdate for all chunks while remaining > 1024 bytes.
  base::span<const uint8_t> remaining = data;
  while (remaining.size() > kMaxTpmHashBufferSize) {
    auto chunk = remaining.take_first<kMaxTpmHashBufferSize>();

    std::vector<uint8_t> update_cmd =
        tpm::BuildSequenceUpdateCommand(sequence_handle, chunk);

    ASSIGN_OR_RETURN(
        std::vector<uint8_t> update_resp,
        SubmitTbsCommand(h_context, tpm::TpmCommand::kSequenceUpdate,
                         update_cmd, kMaxTpmResponseSize, algorithm));

    RETURN_IF_ERROR(ToOptionalAndRecordParseMetrics(
        tpm::ParseSequenceUpdateResponse(update_resp)));
  }

  // 3. TPM2_SequenceComplete with remaining data (<= 1024 bytes).
  std::vector<uint8_t> complete_cmd =
      tpm::BuildSequenceCompleteCommand(sequence_handle, remaining);

  ASSIGN_OR_RETURN(
      std::vector<uint8_t> complete_resp,
      SubmitTbsCommand(h_context, tpm::TpmCommand::kSequenceComplete,
                       complete_cmd, kMaxTpmResponseSize, algorithm));

  ASSIGN_OR_RETURN(tpm::SequenceCompleteResponse complete_parsed,
                   ToOptionalAndRecordParseMetrics(
                       tpm::ParseSequenceCompleteResponse(complete_resp)));

  std::move(flush_guard).Cancel();
  return HashResult{
      .digest = std::move(complete_parsed.digest),
      .validation_ticket = std::move(complete_parsed.validation_ticket),
  };
}

// Small helper to write a TPM2B sized buffer. Consisting of a uint16_t size and
// payload.
void WriteTpm2b(base::SpanWriter<uint8_t>& writer,
                base::span<const uint8_t> data) {
  CHECK(writer.WriteU16BigEndian(base::checked_cast<uint16_t>(data.size())));
  CHECK(writer.Write(data));
}

// Converts raw signature bytes into a serialized TPMT_SIGNATURE binary
// structure. This is needed, because
// NCRYPT_PCP_TPM_WEB_AUTHN_ATTESTATION_STATEMENT version 1 returns the TPM
// signature in raw format, rather than a serialized `TPMT_SIGNATURE`. This is
// fixed in version 2, but requires Windows 11, version 23H2.
std::optional<std::vector<uint8_t>> ConvertRawToTpmtSignature(
    sign::SignatureKind alg,
    base::span<const uint8_t> raw_sig) {
  switch (alg) {
    case sign::ECDSA_SHA256:
    case sign::ECDSA_SHA384: {
      const EcdsaCurve curve = EcdsaCurveFor(alg);
      if (raw_sig.size() != 2 * curve.field_size) {
        return std::nullopt;
      }
      auto [r_bytes, s_bytes] = raw_sig.split_at(curve.field_size);

      std::vector<uint8_t> signature(2 + 2 + 2 * (2 + curve.field_size));
      base::SpanWriter<uint8_t> sig_writer(signature);
      sig_writer.WriteEnumBigEndian(tpm::TPM_ALG_ECDSA);
      sig_writer.WriteEnumBigEndian(curve.tpm_hash);
      WriteTpm2b(sig_writer, r_bytes);
      WriteTpm2b(sig_writer, s_bytes);
      CHECK_EQ(sig_writer.remaining(), 0u);
      return signature;
    }
    case sign::RSA_PKCS1_SHA256: {
      constexpr size_t kRsa2048SigSize = 256;
      if (raw_sig.size() != kRsa2048SigSize) {
        return std::nullopt;
      }
      constexpr size_t kRsaTpmSigSize = 2 + 2 + 2 + kRsa2048SigSize;
      std::vector<uint8_t> signature(kRsaTpmSigSize);
      base::SpanWriter<uint8_t> sig_writer(signature);
      sig_writer.WriteEnumBigEndian(tpm::TPM_ALG_RSASSA);
      sig_writer.WriteEnumBigEndian(tpm::TPM_ALG_SHA256);
      WriteTpm2b(sig_writer, raw_sig);
      CHECK_EQ(sig_writer.remaining(), 0u);
      return signature;
    }
    default:
      return std::nullopt;
  }
}

// Parses an NCRYPT_PCP_TPM_WEB_AUTHN_ATTESTATION_STATEMENT claim blob.
std::optional<AttestationStatement> ParseWebAuthnAttestationStatement(
    sign::SignatureKind alg,
    base::span<const uint8_t> claim_blob) {
  // Magic value for NCRYPT_PCP_TPM_WEB_AUTHN_ATTESTATION_STATEMENT ('KAWA').
  static constexpr uint32_t kPcpTpmWebAuthnAttestationMagic = 0x4B415741;
  using Header = NCRYPT_PCP_TPM_WEB_AUTHN_ATTESTATION_STATEMENT;
  base::SpanReader reader(claim_blob);
  ASSIGN_OR_RETURN(const auto header, reader.ReadNativeEndian<Header>());

  if (header.Magic != kPcpTpmWebAuthnAttestationMagic || header.Version != 1 ||
      header.HeaderSize != sizeof(Header)) {
    return std::nullopt;
  }

  ASSIGN_OR_RETURN(base::span certify_info, reader.Read(header.cbCertifyInfo));
  ASSIGN_OR_RETURN(std::vector tpmt_signature,
                   reader.Read(header.cbSignature)
                       .and_then([alg](base::span<const uint8_t> raw_sig) {
                         return ConvertRawToTpmtSignature(alg, raw_sig);
                       }));
  ASSIGN_OR_RETURN(base::span tpm_public, reader.Read(header.cbTpmPublic));

  return AttestationStatement{
      .format = AttestationStatement::kTpm,
      .statement = base::ToVector(certify_info),
      .signature = std::move(tpmt_signature),
      .subject_key = base::ToVector(tpm_public),
  };
}

// AttestationKeyWin wraps an Attestation Identity Key (AIK) on Windows.
// While signing still communicates with the TPM directly via TBS (due to the
// restricted key policy preventing arbitrary message signing through NCrypt),
// key certification is performed via NCryptCreateClaim.
class AttestationKeyWin : public WinKeyImpl<UnexportableAttestationKey> {
 public:
  AttestationKeyWin(ProviderType provider_type, KeyDetails details)
      : WinKeyImpl(provider_type, std::move(details)) {}

  // UnexportableSigningKey:
  std::optional<std::vector<uint8_t>> SignSlowly(
      base::span<const uint8_t> data) override {
    base::ScopedBlockingCall scoped_blocking_call(
        FROM_HERE, base::BlockingType::WILL_BLOCK);

    // 1. Check TBS availability
    if (!IsTbsAvailable()) {
      return std::nullopt;
    }

    // 2. Extract Provider Context and TPM handles
    ASSIGN_OR_RETURN(TBS_HCONTEXT h_context,
                     GetTbsContext(GetNCryptKeyHandle(), tpm::TpmCommand::kSign,
                                   Algorithm()));

    ASSIGN_OR_RETURN(uint32_t sign_handle,
                     GetTpmPlatformHandle(GetNCryptKeyHandle(),
                                          tpm::TpmCommand::kSign, Algorithm()));

    // 3. Hash Data (single-shot or streaming sequence)
    ASSIGN_OR_RETURN(HashResult hash_result,
                     HashDataSlowly(h_context, data, Algorithm()));

    // 4. Submit TPM2_Sign Command
    // Attestation Identity Keys (AIKs) are restricted signing keys whose
    // signature scheme is fixed in the key's public template upon creation.
    // Per TPM 2.0 Part 3 Section 19.2 (TPM2_Sign), `inScheme` is set to
    // `TPM_ALG_NULL` for restricted keys so the TPM uses the scheme defined in
    // the key object itself. Setting `inScheme` to `TPM_ALG_NULL` specifies no
    // scheme-specific parameters, meaning `hash_alg` is ignored in the
    // serialized `TPMT_SIG_SCHEME`.
    std::vector<uint8_t> sign_cmd = tpm::BuildSignCommand(
        sign_handle, hash_result.digest, hash_result.validation_ticket);

    ASSIGN_OR_RETURN(
        std::vector<uint8_t> sign_resp,
        SubmitTbsCommand(h_context, tpm::TpmCommand::kSign, sign_cmd,
                         kMaxTpmResponseSize, Algorithm()));

    // 5. Parse TPM2_Sign Response
    ASSIGN_OR_RETURN(
        tpm::SignResponse sign_parsed,
        ToOptionalAndRecordParseMetrics(tpm::ParseSignResponse(sign_resp)));

    // 6. Normalize signature format (DER for ECDSA, raw for RSA)
    return tpm::ParseTpmSignature(sign_parsed.signature);
  }

  bool SupportsTls13() override {
    // TODO(crbug.com/530828835): Implement.
    NOTIMPLEMENTED();
    return false;
  }

  // UnexportableAttestationKey:
  std::optional<AttestationStatement> CertifySlowly(
      const UnexportableSigningKey& signing_key,
      base::span<const uint8_t> challenge) override {
    base::ScopedBlockingCall scoped_blocking_call(
        FROM_HERE, base::BlockingType::WILL_BLOCK);
    const auto qualifying_data =
        hash::Hash(CHECK_DEREF(ToHashKind(Algorithm())), challenge);
    NCryptBuffer nonce_buffer{
        .cbBuffer = static_cast<ULONG>(qualifying_data.size()),
        .BufferType = NCRYPTBUFFER_CLAIM_KEYATTESTATION_NONCE,
        .pvBuffer = const_cast<uint8_t*>(qualifying_data.data()),
    };
    NCryptBufferDesc parameter_list{
        .ulVersion = BCRYPTBUFFER_VERSION,
        .cBuffers = 1,
        .pBuffers = &nonce_buffer,
    };

    // Pre-allocate a 1024-byte buffer which is sufficient for ECDSA P-256
    // (~330 bytes), ECDSA P-384 and RSA 2048 (~730 bytes) attestation
    // statements. This avoids an extra TPM transaction for size querying.
    std::vector<uint8_t> claim_blob(1024);
    DWORD bytes_written = 0;
    SECURITY_STATUS status = NCryptCreateClaim(
        signing_key.GetNCryptKeyHandle(), GetNCryptKeyHandle(),
        NCRYPT_CLAIM_WEB_AUTH_SUBJECT_ONLY, &parameter_list, claim_blob.data(),
        static_cast<DWORD>(claim_blob.size()), &bytes_written, /*dwFlags=*/0);

    if (FAILED(status)) {
      LogTPMOperationError(UnexportableKeyOperation::kKeyCertification, status,
                           Algorithm());
      return std::nullopt;
    }

    claim_blob.resize(bytes_written);
    return ParseWebAuthnAttestationStatement(Algorithm(), claim_blob);
  }
};

// Outcome of attempting to recover from a missing persistent SRK handle.
//
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(SrkRecoveryResult)
enum class SrkRecoveryResult {
  // TPM2_CreatePrimary did not yield a usable transient SRK, so no retry was
  // made.
  kCreatePrimaryFailed = 0,
  // The transient SRK was created, but TPM2_Create could not be rebuilt
  // against it or could not be resubmitted over TBS, so the TPM never saw the
  // retry.
  kRetryNotSubmitted = 1,
  // The transient SRK was created and TPM2_Create was retried, but the TPM
  // still rejected it.
  kRetryFailed = 2,
  // The transient SRK was created and the retried TPM2_Create succeeded.
  kSuccess = 3,
  kMaxValue = kSuccess,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/crypto/enums.xml:SrkRecoveryResult)

// Recovers from a TPM2_Create that failed with `error`, if `error` reports that
// the parent handle does not exist, by recreating the ECC Storage Root Key as a
// transient object and creating the AIK under that instead. Returns `error`
// unchanged otherwise.
//
// The persistent ECC SRK (0x81000009) is provisioned lazily and only on a best
// effort basis: PCPKsp!GetEccSrk creates the key with TPM2_CreatePrimary and
// then tries to persist it with TPM2_EvictControl, but simply keeps using the
// transient object when that fails. NCrypt therefore works indefinitely on
// machines where the handle never materializes, while submitting TPM2_Create
// directly over TBS does not, because the command has to name its parent.
// Provisioning the SRK through NCrypt and retrying was measured in the field
// and rejected: the affected population already performs NCrypt ECC operations
// immediately before attestation key creation without the handle appearing.
//
// TPM2_CreatePrimary reproduces exactly the key PCP would have persisted. A
// primary key is derived deterministically from the hierarchy's seed and the
// template, so the transient object has the same name as the persistent SRK,
// and the AIK created under it is accepted by PCP on import. This was verified
// on hardware by comparing the two public areas byte for byte.
//
// TPM2_Create takes exactly one handle (parentHandle), so a handle error
// necessarily refers to the SRK.
tpm::TpmParseErrorOr<tpm::CreateResponse> CreateAikUnderTransientSrk(
    tpm::TpmParseError error,
    TBS_HCONTEXT h_context,
    sign::SignatureKind algo) {
  if (!tpm::IsHandleError(error)) {
    return base::unexpected(error);
  }

  auto fail = [&](SrkRecoveryResult result) {
    base::UmaHistogramEnumeration("Crypto.TPMOperation.Win.SrkRecovery.Result",
                                  result);
    return error;
  };

  ASSIGN_OR_RETURN(
      std::vector<uint8_t> primary_resp,
      SubmitTbsCommand(h_context, tpm::TpmCommand::kCreatePrimary,
                       tpm::BuildCreatePrimaryEccSrkCommand(),
                       kMaxTpmResponseSize, algo),
      [&] { return fail(SrkRecoveryResult::kCreatePrimaryFailed); });

  ASSIGN_OR_RETURN(
      tpm::CreatePrimaryResponse primary,
      ToOptionalAndRecordParseMetrics(
          tpm::ParseCreatePrimaryResponse(primary_resp)),
      [&] { return fail(SrkRecoveryResult::kCreatePrimaryFailed); });

  // The primary object occupies one of the TPM's few transient object slots
  // until it is explicitly released, so flush it on every path out of here.
  // Unlike a hash sequence, nothing consumes the handle implicitly, so this
  // guard is never cancelled.
  absl::Cleanup flush_guard = [h_context, handle = primary.object_handle,
                               algo] {
    if (auto resp = SubmitTbsCommand(h_context, tpm::TpmCommand::kFlushContext,
                                     tpm::BuildFlushContextCommand(handle),
                                     kMaxTpmResponseSize, algo)) {
      ToOptionalAndRecordParseMetrics(tpm::ParseFlushContextResponse(*resp));
    }
  };

  ASSIGN_OR_RETURN(hash::HashKind hash_kind, ToHashKind(algo),
                   [&] { return fail(SrkRecoveryResult::kRetryNotSubmitted); });

  ASSIGN_OR_RETURN(std::vector<uint8_t> retry_resp,
                   SubmitTbsCommand(h_context, tpm::TpmCommand::kCreate,
                                    tpm::BuildCreateEcdsaAikCommand(
                                        primary.object_handle, hash_kind),
                                    kMaxTpmResponseSize, algo),
                   [&] { return fail(SrkRecoveryResult::kRetryNotSubmitted); });

  tpm::TpmParseErrorOr<tpm::CreateResponse> retried =
      tpm::ParseCreateResponse(retry_resp);
  base::UmaHistogramEnumeration("Crypto.TPMOperation.Win.SrkRecovery.Result",
                                retried.has_value()
                                    ? SrkRecoveryResult::kSuccess
                                    : SrkRecoveryResult::kRetryFailed);
  return retried;
}

// UnexportableKeyProviderWin uses NCrypt and the Platform Crypto
// Provider to expose TPM-backed keys on Windows.
class UnexportableKeyProviderWin : public UnexportableKeyProvider {
 public:
  explicit UnexportableKeyProviderWin(ProviderType provider_type)
      : provider_type_(provider_type) {}
  ~UnexportableKeyProviderWin() override = default;

  std::optional<sign::SignatureKind> SelectAlgorithm(
      base::span<const sign::SignatureKind> acceptable_algorithms) override {
    ScopedNCryptProvider provider;
    {
      SCOPED_MAY_LOAD_LIBRARY_AT_BACKGROUND_PRIORITY();
      SECURITY_STATUS status = NCryptOpenStorageProvider(
          ScopedNCryptProvider::Receiver(provider).get(),
          GetWindowsIdentifierForProvider(provider_type_), /*flags=*/0);
      if (FAILED(status)) {
        LogTPMOperationError(UnexportableKeyOperation::kSelectAlgorithm, status,
                             std::nullopt,
                             /*open_storage_provider_error=*/true);
        return std::nullopt;
      }
    }

    return GetBestSupported(provider.get(), acceptable_algorithms);
  }

  std::unique_ptr<UnexportableSigningKey> GenerateSigningKeySlowly(
      base::span<const sign::SignatureKind> acceptable_algorithms) override {
    base::ScopedBlockingCall scoped_blocking_call(
        FROM_HERE, base::BlockingType::WILL_BLOCK);

    ScopedNCryptProvider provider;
    {
      SCOPED_MAY_LOAD_LIBRARY_AT_BACKGROUND_PRIORITY();
      SECURITY_STATUS status = NCryptOpenStorageProvider(
          ScopedNCryptProvider::Receiver(provider).get(),
          GetWindowsIdentifierForProvider(provider_type_), /*flags=*/0);
      if (FAILED(status)) {
        LogTPMOperationError(UnexportableKeyOperation::kNewKeyCreation, status,
                             std::nullopt,
                             /*open_storage_provider_error=*/true);
        return nullptr;
      }
    }

    ASSIGN_OR_RETURN(sign::SignatureKind algo,
                     GetBestSupported(provider.get(), acceptable_algorithms),
                     nullptr);

    ASSIGN_OR_RETURN(KeyDetails key_details,
                     GenerateKeyImpl(provider.get(), algo, KeyUsage::kSigning),
                     nullptr);

    switch (algo) {
      case sign::ECDSA_SHA256:
      case sign::ECDSA_SHA384:
        return std::make_unique<ECDSASigningKey>(provider_type_,
                                                 std::move(key_details));
      case sign::RSA_PKCS1_SHA256:
        return std::make_unique<RSASigningKey>(provider_type_,
                                               std::move(key_details));
      default:
        return nullptr;
    }
  }

  // Generates a TPM 2.0 Attestation Identity Key (AIK).
  //
  // The two algorithms take different routes. An AIK is a restricted signing
  // key, whose signature scheme and hash algorithm are fixed in its public
  // template when it is created. The Platform Crypto Provider (PCP) exposes
  // properties to choose those for RSA, but none for ECC, where it always
  // fixes the hash at SHA-1. ECDSA AIKs are therefore built by submitting a
  // raw TPM2_Create over TBS, while RSA AIKs are left to PCP, which avoids
  // both the hand-built key template and the dependency on the persistent SRK
  // handle that TPM2_Create needs as a parent.
  std::unique_ptr<UnexportableAttestationKey> GenerateAttestationKeySlowly(
      base::span<const sign::SignatureKind> acceptable_algorithms) override {
    base::ScopedBlockingCall scoped_blocking_call(
        FROM_HERE, base::BlockingType::WILL_BLOCK);

    // Both routes yield a restricted signing key, which `AttestationKeyWin`
    // can only sign with over TBS, so require TBS even on the PCP route.
    // `GetTpmVersion()` returns nullopt without TBS.
    if (provider_type_ != ProviderType::kTPM ||
        GetTpmVersion() < TPM_VERSION_20) {
      return nullptr;
    }

    // 1. Open the Platform Crypto Provider and select the best supported
    // algorithm.
    ScopedNCryptProvider provider;
    {
      SCOPED_MAY_LOAD_LIBRARY_AT_BACKGROUND_PRIORITY();
      SECURITY_STATUS status = NCryptOpenStorageProvider(
          ScopedNCryptProvider::Receiver(provider).get(),
          GetWindowsIdentifierForProvider(provider_type_), /*flags=*/0);
      if (FAILED(status)) {
        LogTPMOperationError(
            UnexportableKeyOperation::kNewAttestationKeyCreation, status,
            std::nullopt,
            /*open_storage_provider_error=*/true);
        return nullptr;
      }
    }

    ASSIGN_OR_RETURN(sign::SignatureKind algo,
                     GetBestSupported(provider.get(), acceptable_algorithms),
                     nullptr);

    switch (algo) {
      case sign::ECDSA_SHA256:
      case sign::ECDSA_SHA384:
        return GenerateAttestationKeyECDSA(provider.get(), algo);
      case sign::RSA_PKCS1_SHA256:
        return GenerateAttestationKeyRSA(provider.get(), algo);
      default:
        // `GetBestSupported()` only returns algorithms that
        // `BCryptAlgorithmFor()` maps, which is exactly these three.
        NOTREACHED();
    }
  }

  // Generates an ECDSA AIK by submitting a raw TPM2_Create command via TBS and
  // importing the resulting opaque key blob into PCP.
  std::unique_ptr<UnexportableAttestationKey> GenerateAttestationKeyECDSA(
      NCRYPT_PROV_HANDLE provider,
      sign::SignatureKind algo) {
    // 1. Extract the underlying TBS context handle from the provider.
    ASSIGN_OR_RETURN(TBS_HCONTEXT h_context,
                     GetNCryptProperty<TBS_HCONTEXT>(
                         provider, NCRYPT_PCP_PLATFORMHANDLE_PROPERTY),
                     [&](SECURITY_STATUS status) {
                       LogTPMOperationError(
                           UnexportableKeyOperation::kNewAttestationKeyCreation,
                           status, algo);
                       return nullptr;
                     });

    // 2. Construct and submit the TPM2_Create command to generate the AIK under
    // the ECC Storage Root Key (SRK).
    ASSIGN_OR_RETURN(hash::HashKind hash_kind, ToHashKind(algo), [&] {
      LogTPMOperationError(UnexportableKeyOperation::kNewAttestationKeyCreation,
                           NTE_NOT_SUPPORTED, algo);
      return nullptr;
    });

    ASSIGN_OR_RETURN(std::vector<uint8_t> create_resp,
                     SubmitTbsCommand(h_context, tpm::TpmCommand::kCreate,
                                      tpm::BuildCreateEcdsaAikCommand(
                                          kEccSrkHandle, hash_kind),
                                      kMaxTpmResponseSize, algo),
                     nullptr);

    // 3. Parse the TPM2_Create response to extract the public and private key
    // areas, falling back to a transient SRK if the persistent one is missing.
    ASSIGN_OR_RETURN(tpm::CreateResponse parsed_create,
                     ToOptionalAndRecordParseMetrics(
                         tpm::ParseCreateResponse(create_resp)
                             .or_else([&](tpm::TpmParseError error) {
                               return CreateAikUnderTransientSrk(
                                   error, h_context, algo);
                             })),
                     nullptr);

    // 4. Build a BCRYPT_OPAQUE_KEY_BLOB (PCP_KEY_BLOB_WIN8) from the
    // TPM2_Create output and import it to obtain a functional key handle.
    return FromWrappedAttestationKeySlowly(
        BuildWrappedAttestationKey(parsed_create));
  }

  // Generates an RSA AIK through the Platform Crypto Provider, which builds
  // the key template itself and parents the key to the Storage Root Key
  // without Chromium having to name that handle.
  std::unique_ptr<UnexportableAttestationKey> GenerateAttestationKeyRSA(
      NCRYPT_PROV_HANDLE provider,
      sign::SignatureKind algo) {
    ASSIGN_OR_RETURN(KeyDetails key_details,
                     GenerateKeyImpl(provider, algo, KeyUsage::kAttestation),
                     nullptr);

    return std::make_unique<AttestationKeyWin>(provider_type_,
                                               std::move(key_details));
  }

  // Creates a key of the given `usage` in `provider`. The two usages are
  // created identically apart from the usage policy that marks a key as an
  // Attestation Identity Key, and the signature scheme that an AIK, being a
  // restricted key, has to commit to when it is created.
  std::optional<KeyDetails> GenerateKeyImpl(NCRYPT_PROV_HANDLE provider,
                                            sign::SignatureKind algo,
                                            KeyUsage usage) {
    const bool is_attestation = usage == KeyUsage::kAttestation;
    const UnexportableKeyOperation creation_operation =
        is_attestation ? UnexportableKeyOperation::kNewAttestationKeyCreation
                       : UnexportableKeyOperation::kNewKeyCreation;

    std::vector<uint8_t> key_id;
    ScopedNCryptKey key;
    {
      SCOPED_MAY_LOAD_LIBRARY_AT_BACKGROUND_PRIORITY();

      SECURITY_STATUS creation_status;
      if (provider_type_ == ProviderType::kSoftware) {
        // Windows support for wrapped keys is undocumented, and doesn't seem to
        // work for the software backend. The API wants Chrome to provide a
        // label for the key, so we assign one randomly.
        key_id = crypto::RandBytesAsVector(16);
        std::u16string key_label = KeyIdToWindowsLabel(key_id);
        creation_status = NCryptCreatePersistedKey(
            provider, ScopedNCryptKey::Receiver(key).get(),
            BCryptAlgorithmFor(algo).value(), base::as_wcstr(key_label),
            /*dwLegacyKeySpec=*/0, /*dwFlags=*/0);
      } else {
        // An empty key name stops the key being persisted to disk.
        // TODO(crbug.com/398125799): assign labels to these keys instead.
        creation_status = NCryptCreatePersistedKey(
            provider, ScopedNCryptKey::Receiver(key).get(),
            BCryptAlgorithmFor(algo).value(),
            /*pszKeyName=*/nullptr,
            /*dwLegacyKeySpec=*/0, /*dwFlags=*/0);
      }
      if (FAILED(creation_status)) {
        LogTPMOperationError(creation_operation, creation_status, algo);
        return std::nullopt;
      }

      auto log_error = [&](SECURITY_STATUS status) {
        LogTPMOperationError(creation_operation, status, algo);
        return std::nullopt;
      };

      if (is_attestation) {
        // Marks the key as an Attestation Identity Key, which restricts it from
        // being used to sign arbitrary data.
        RETURN_IF_ERROR(
            SetNCryptProperty(key.get(), NCRYPT_PCP_KEY_USAGE_POLICY_PROPERTY,
                              DWORD{NCRYPT_PCP_IDENTITY_KEY}),
            log_error);

        // Signing keys don't set the RSA scheme properties: TPM 1.2 rejects
        // them with `NTE_NOT_SUPPORTED`, and `SignRSA()` already requests
        // SHA-256 through `BCRYPT_PKCS1_PADDING_INFO`. An AIK is a restricted
        // key, which carries its signature scheme in its public template and
        // signs with nothing else, so it needs both. Without them PCP defaults
        // to SHA-1.
        if (algo == sign::RSA_PKCS1_SHA256) {
          RETURN_IF_ERROR(
              SetNCryptProperty(key.get(), NCRYPT_PCP_RSA_SCHEME_PROPERTY,
                                DWORD{std::to_underlying(tpm::TPM_ALG_RSASSA)}),
              log_error);
          RETURN_IF_ERROR(
              SetNCryptProperty(key.get(),
                                NCRYPT_PCP_RSA_SCHEME_HASH_ALG_PROPERTY,
                                DWORD{std::to_underlying(tpm::TPM_ALG_SHA256)}),
              log_error);
        }
      }

      // Finalization is where the TPM actually generates the key.
      SECURITY_STATUS finalize_status =
          NCryptFinalizeKey(key.get(), NCRYPT_SILENT_FLAG);
      if (FAILED(finalize_status)) {
        return log_error(finalize_status);
      }
    }
    if (provider_type_ == ProviderType::kTPM) {
      ASSIGN_OR_RETURN(
          key_id, ExportKey(key.get(), BCRYPT_OPAQUE_KEY_BLOB),
          [&](SECURITY_STATUS status) {
            LogTPMOperationError(
                is_attestation
                    ? UnexportableKeyOperation::kWrappedAttestationKeyExport
                    : UnexportableKeyOperation::kWrappedKeyExport,
                status, algo);
            return std::nullopt;
          });
    }

    ASSIGN_OR_RETURN(std::vector<uint8_t> spki,
                     [&]() -> std::optional<std::vector<uint8_t>> {
                       switch (algo) {
                         case sign::ECDSA_SHA256:
                         case sign::ECDSA_SHA384:
                           return GetECDSASPKI(key.get(), algo);
                         case sign::RSA_PKCS1_SHA256:
                           return GetRSASPKI(key.get());
                         default:
                           return std::nullopt;
                       }
                     }());

    return KeyDetails{std::move(key), std::move(key_id), std::move(spki), algo};
  }

  std::optional<KeyDetails> FromWrappedKeyImpl(
      base::span<const uint8_t> wrapped,
      KeyUsage usage) {
    base::ScopedBlockingCall scoped_blocking_call(
        FROM_HERE, base::BlockingType::WILL_BLOCK);

    ScopedNCryptKey key = LoadWrappedKey(wrapped, provider_type_, usage);
    if (!key.is_valid()) {
      return std::nullopt;
    }

    if ((usage == KeyUsage::kAttestation) != IsIdentityKey(key.get())) {
      return std::nullopt;
    }

    // The documentation suggests that `NCRYPT_ALGORITHM_PROPERTY` should return
    // the original algorithm, e.g. `BCRYPT_ECDSA_P256_ALGORITHM` for ECDSA. But
    // it actually returns just "ECDSA" for keys backed by the TPM.
    ASSIGN_OR_RETURN(
        std::wstring algorithm,
        GetKeyStringProperty(key.get(), NCRYPT_ALGORITHM_PROPERTY));

    if (algorithm == BCRYPT_ECDSA_P256_ALGORITHM ||
        algorithm == BCRYPT_ECDSA_P384_ALGORITHM ||
        algorithm == BCRYPT_ECDSA_ALGORITHM) {
      // Export the public key once: `EcdsaSpkiFromBlob()` checks the curve, so
      // try each in turn.
      ASSIGN_OR_RETURN(const std::vector<uint8_t> blob,
                       ExportKey(key.get(), BCRYPT_ECCPUBLIC_BLOB),
                       std::nullopt);
      for (sign::SignatureKind algo :
           {sign::ECDSA_SHA256, sign::ECDSA_SHA384}) {
        if (std::optional<std::vector<uint8_t>> spki =
                EcdsaSpkiFromBlob(key.get(), blob, algo)) {
          return KeyDetails{std::move(key), base::ToVector(wrapped),
                            std::move(*spki), algo};
        }
      }
      return std::nullopt;
    }

    if (algorithm == BCRYPT_RSA_ALGORITHM) {
      ASSIGN_OR_RETURN(std::vector<uint8_t> spki, GetRSASPKI(key.get()));
      return KeyDetails{std::move(key), base::ToVector(wrapped),
                        std::move(spki), sign::RSA_PKCS1_SHA256};
    }

    return std::nullopt;
  }

  std::unique_ptr<UnexportableSigningKey> FromWrappedSigningKeySlowly(
      base::span<const uint8_t> wrapped) override {
    ASSIGN_OR_RETURN(KeyDetails key,
                     FromWrappedKeyImpl(wrapped, KeyUsage::kSigning), nullptr);

    switch (key.algo) {
      case sign::ECDSA_SHA256:
      case sign::ECDSA_SHA384:
        return std::make_unique<ECDSASigningKey>(provider_type_,
                                                 std::move(key));
      case sign::RSA_PKCS1_SHA256:
        return std::make_unique<RSASigningKey>(provider_type_, std::move(key));
      default:
        return nullptr;
    }
  }

  std::unique_ptr<UnexportableAttestationKey> FromWrappedAttestationKeySlowly(
      base::span<const uint8_t> wrapped) override {
    ASSIGN_OR_RETURN(KeyDetails key,
                     FromWrappedKeyImpl(wrapped, KeyUsage::kAttestation),
                     nullptr);

    return std::make_unique<AttestationKeyWin>(provider_type_, std::move(key));
  }

  StatefulUnexportableKeyProvider* AsStatefulUnexportableKeyProvider()
      override {
    // Unexportable keys are stateless on Windows.
    return nullptr;
  }

 private:
  ProviderType provider_type_;
};

struct SoftwareAlgorithmSpec {
  internal::KeyAlgorithm key_algorithm;
  sign::SignatureKind signature_kind;
  LPCWSTR cng_algorithm;
  // Non-zero for RSA keys (set via NCRYPT_LENGTH_PROPERTY).
  DWORD rsa_bit_length = 0;
  // Non-empty for ML-DSA keys (null-terminated parameter set name).
  base::span<const wchar_t> mldsa_parameter_set;
  // Null-terminated hash name passed in
  // NCRYPTBUFFER_ATTESTATION_STATEMENT_SIGNATURE_HASH. ML-DSA attestation keys
  // need it too: they sign the hash of the claim.
  base::span<const wchar_t> claim_hash_algorithm;
};

// The algorithms `ProbeSoftwareKeysWin()` probes, in this order.
constexpr SoftwareAlgorithmSpec kSoftwareAlgorithms[] = {
    {
        .key_algorithm = internal::KeyAlgorithm::kEcdsaP256Sha256,
        .signature_kind = sign::ECDSA_SHA256,
        .cng_algorithm = BCRYPT_ECDSA_P256_ALGORITHM,
        .claim_hash_algorithm = BCRYPT_SHA256_ALGORITHM,
    },
    {
        .key_algorithm = internal::KeyAlgorithm::kEcdsaP384Sha384,
        .signature_kind = sign::ECDSA_SHA384,
        .cng_algorithm = BCRYPT_ECDSA_P384_ALGORITHM,
        .claim_hash_algorithm = BCRYPT_SHA384_ALGORITHM,
    },
    {
        .key_algorithm = internal::KeyAlgorithm::kEcdsaP521Sha512,
        .signature_kind = sign::ECDSA_SHA512,
        .cng_algorithm = BCRYPT_ECDSA_P521_ALGORITHM,
        .claim_hash_algorithm = BCRYPT_SHA512_ALGORITHM,
    },
    {
        .key_algorithm = internal::KeyAlgorithm::kRsa2048Pkcs1Sha256,
        .signature_kind = sign::RSA_PKCS1_SHA256,
        .cng_algorithm = BCRYPT_RSA_ALGORITHM,
        .rsa_bit_length = 2048,
        .claim_hash_algorithm = BCRYPT_SHA256_ALGORITHM,
    },
    {
        .key_algorithm = internal::KeyAlgorithm::kRsa3072Pkcs1Sha256,
        .signature_kind = sign::RSA_PKCS1_SHA256,
        .cng_algorithm = BCRYPT_RSA_ALGORITHM,
        .rsa_bit_length = 3072,
        .claim_hash_algorithm = BCRYPT_SHA256_ALGORITHM,
    },
    {
        .key_algorithm = internal::KeyAlgorithm::kMldsa44,
        .signature_kind = sign::MLDSA_44,
        .cng_algorithm = NCRYPT_MLDSA_ALGORITHM,
        .mldsa_parameter_set = BCRYPT_MLDSA_PARAMETER_SET_44,
        .claim_hash_algorithm = BCRYPT_SHA256_ALGORITHM,
    },
    {
        .key_algorithm = internal::KeyAlgorithm::kMldsa65,
        .signature_kind = sign::MLDSA_65,
        .cng_algorithm = NCRYPT_MLDSA_ALGORITHM,
        .mldsa_parameter_set = BCRYPT_MLDSA_PARAMETER_SET_65,
        .claim_hash_algorithm = BCRYPT_SHA256_ALGORITHM,
    },
    {
        .key_algorithm = internal::KeyAlgorithm::kMldsa87,
        .signature_kind = sign::MLDSA_87,
        .cng_algorithm = NCRYPT_MLDSA_ALGORITHM,
        .mldsa_parameter_set = BCRYPT_MLDSA_PARAMETER_SET_87,
        .claim_hash_algorithm = BCRYPT_SHA256_ALGORITHM,
    },
};

SecurityStatusOr<ScopedNCryptKey> CreateEphemeralSoftwareKey(
    NCRYPT_PROV_HANDLE provider,
    const SoftwareAlgorithmSpec& spec,
    KeyUsage usage,
    DWORD creation_flags) {
  ScopedNCryptKey key;
  // A null key name creates an ephemeral key so nothing is persisted.
  SECURITY_STATUS status = NCryptCreatePersistedKey(
      provider, ScopedNCryptKey::Receiver(key).get(), spec.cng_algorithm,
      /*pszKeyName=*/nullptr, /*dwLegacyKeySpec=*/0, creation_flags);
  if (FAILED(status)) {
    return base::unexpected(status);
  }
  if (spec.rsa_bit_length != 0) {
    RETURN_IF_ERROR(SetNCryptProperty(key.get(), NCRYPT_LENGTH_PROPERTY,
                                      spec.rsa_bit_length));
  }
  if (!spec.mldsa_parameter_set.empty()) {
    RETURN_IF_ERROR(SetNCryptStringProperty(key.get(),
                                            NCRYPT_PARAMETER_SET_NAME_PROPERTY,
                                            spec.mldsa_parameter_set));
  }
  if (usage == KeyUsage::kAttestation) {
    RETURN_IF_ERROR(
        SetNCryptProperty(key.get(), NCRYPT_KEY_USAGE_PROPERTY,
                          DWORD{NCRYPT_ALLOW_KEY_ATTESTATION_FLAG}));
  }
  status = NCryptFinalizeKey(key.get(), NCRYPT_SILENT_FLAG);
  if (FAILED(status)) {
    return base::unexpected(status);
  }
  return key;
}

SecurityStatusOr<std::vector<uint8_t>> CreateVbsIdentityClaim(
    NCRYPT_KEY_HANDLE subject_key,
    NCRYPT_KEY_HANDLE authority_key,
    const SoftwareAlgorithmSpec& spec,
    base::span<const uint8_t, 32> nonce) {
  base::span<const uint8_t> hash_bytes =
      base::as_bytes(spec.claim_hash_algorithm);
  DWORD pad_scheme = BCRYPT_PAD_PSS;
  DWORD salt_size = 32;
  // RSA attestation keys sign the claim with RSASSA-PSS and need the last
  // three buffers: without them `NCryptCreateClaim()` fails with
  // `NTE_INVALID_PARAMETER`. Other keys don't take them.
  auto buffers = std::to_array<NCryptBuffer>({
      {.cbBuffer = base::checked_cast<ULONG>(nonce.size()),
       .BufferType = NCRYPTBUFFER_ATTESTATION_STATEMENT_NONCE,
       .pvBuffer = const_cast<uint8_t*>(nonce.data())},
      {.cbBuffer = base::checked_cast<ULONG>(hash_bytes.size()),
       .BufferType = NCRYPTBUFFER_ATTESTATION_STATEMENT_SIGNATURE_HASH,
       .pvBuffer = const_cast<uint8_t*>(hash_bytes.data())},
      {.cbBuffer = sizeof(pad_scheme),
       .BufferType =
           NCRYPTBUFFER_ATTESTATION_STATEMENT_SIGNATURE_PADDING_SCHEME,
       .pvBuffer = &pad_scheme},
      {.cbBuffer = base::checked_cast<ULONG>(hash_bytes.size()),
       .BufferType = NCRYPTBUFFER_ATTESTATION_STATEMENT_SIGNATURE_PADDING_ALGO,
       .pvBuffer = const_cast<uint8_t*>(hash_bytes.data())},
      {.cbBuffer = sizeof(salt_size),
       .BufferType =
           NCRYPTBUFFER_ATTESTATION_STATEMENT_SIGNATURE_PADDING_SALT_SIZE,
       .pvBuffer = &salt_size},
  });
  NCryptBufferDesc params = {
      .ulVersion = NCRYPTBUFFER_VERSION,
      .cBuffers = spec.rsa_bit_length != 0 ? 5u : 2u,
      .pBuffers = buffers.data(),
  };

  // Passing NCRYPT_SILENT_FLAG to NCryptCreateClaim fails with
  // NTE_INVALID_PARAMETER.
  DWORD claim_size = 0;
  SECURITY_STATUS status = NCryptCreateClaim(
      subject_key, authority_key, NCRYPT_CLAIM_VBS_IDENTITY, &params,
      /*pbClaimBlob=*/nullptr, /*cbClaimBlob=*/0, &claim_size, /*dwFlags=*/0);
  if (FAILED(status)) {
    return base::unexpected(status);
  }
  std::vector<uint8_t> claim(claim_size);
  status = NCryptCreateClaim(
      subject_key, authority_key, NCRYPT_CLAIM_VBS_IDENTITY, &params,
      claim.data(), base::checked_cast<DWORD>(claim.size()), &claim_size,
      /*dwFlags=*/0);
  if (FAILED(status)) {
    return base::unexpected(status);
  }
  claim.resize(claim_size);
  return claim;
}

bool IsWellFormedVbsIdentityClaim(base::span<const uint8_t> claim) {
  base::SpanReader reader(claim);
  const auto statement =
      reader.ReadNativeEndian<NCRYPT_VBS_KEY_ATTESTATION_STATEMENT>();
  const auto header =
      reader.ReadNativeEndian<NCRYPT_VBS_IDENTITY_ATTESTATION_HEADER>();
  if (!statement || !header ||
      statement->Magic != VBS_KEY_ATTESTATION_STATEMENT_MAGIC ||
      statement->ClaimType != NCRYPT_CLAIM_VBS_IDENTITY ||
      header->Magic != VBS_IDENTITY_ATTESTATION_HEADER_MAGIC ||
      header->cbSignature == 0) {
    return false;
  }
  base::CheckedNumeric<size_t> payload_size = header->cbAttributes;
  payload_size += header->cbNonce;
  payload_size += header->cbHashAlg;
  payload_size += header->cbPadding;
  payload_size += header->cbSignatureAlg;
  payload_size += header->cbSignature;
  return payload_size.IsValid() &&
         reader.remaining() == payload_size.ValueOrDie();
}

// Probes the algorithm of `spec` with ephemeral keys of `kind` in `provider`.
// Returns after the first failed step that later steps depend on.
internal::SoftwareKeyAlgorithmResult ProbeSoftwareAlgorithm(
    NCRYPT_PROV_HANDLE provider,
    const SoftwareAlgorithmSpec& spec,
    internal::SoftwareKeyKind kind) {
  static constexpr auto kMessage = std::to_array<uint8_t>({1, 2, 3, 4});
  static constexpr auto kNonce = std::to_array<uint8_t>(
      {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a,
       0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15,
       0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f});
  const DWORD creation_flags = kind == internal::SoftwareKeyKind::kVbs
                                   ? NCRYPT_USE_VIRTUAL_ISOLATION_FLAG
                                   : 0;
  internal::SoftwareKeyAlgorithmResult result{.algorithm = spec.key_algorithm};

  // Creating the signing key includes exporting and parsing its public key.
  base::ElapsedTimer create_timer;
  if (SECURITY_STATUS status =
          NCryptIsAlgSupported(provider, spec.cng_algorithm, /*dwFlags=*/0);
      FAILED(status)) {
    result.new_key_creation = {.status = status,
                               .duration = create_timer.Elapsed()};
    return result;
  }
  SecurityStatusOr<ScopedNCryptKey> signing_key = CreateEphemeralSoftwareKey(
      provider, spec, KeyUsage::kSigning, creation_flags);
  SecurityStatusOr<keypair::PublicKey> public_key =
      signing_key.and_then([&spec](const ScopedNCryptKey& key) {
        if (spec.rsa_bit_length != 0) {
          return ExportRsaPublicKey(key.get());
        }
        return spec.mldsa_parameter_set.empty()
                   ? ExportEcdsaPublicKey(key.get(), spec.signature_kind)
                   : ExportMldsaPublicKey(key.get(), spec.signature_kind);
      });
  result.new_key_creation = {.status = public_key.error_or(S_OK),
                             .duration = create_timer.Elapsed()};
  if (!public_key) {
    return result;
  }

  // The signing duration leaves out verifying the signature.
  base::ElapsedTimer sign_timer;
  SecurityStatusOr<std::vector<uint8_t>> signature =
      spec.rsa_bit_length != 0 ? SignRSA(signing_key->get(), kMessage)
      : spec.mldsa_parameter_set.empty()
          ? SignECDSA(signing_key->get(), spec.signature_kind, kMessage)
          : SignMldsa(signing_key->get(), kMessage);
  result.message_signing = {.status = signature.error_or(S_OK),
                            .duration = sign_timer.Elapsed()};
  if (signature &&
      !sign::Verify(spec.signature_kind, *public_key, kMessage, *signature)) {
    result.message_signing->status = NTE_BAD_SIGNATURE;
  }
  if (kind != internal::SoftwareKeyKind::kVbs) {
    return result;
  }

  base::ElapsedTimer attestation_timer;
  SecurityStatusOr<ScopedNCryptKey> attestation_key =
      CreateEphemeralSoftwareKey(provider, spec, KeyUsage::kAttestation,
                                 creation_flags);
  result.new_attestation_key_creation = {
      .status = attestation_key.error_or(S_OK),
      .duration = attestation_timer.Elapsed()};
  if (!attestation_key) {
    return result;
  }

  // The certification duration leaves out checking the claim.
  base::ElapsedTimer certify_timer;
  SecurityStatusOr<std::vector<uint8_t>> claim = CreateVbsIdentityClaim(
      signing_key->get(), attestation_key->get(), spec, kNonce);
  result.key_certification = {.status = claim.error_or(S_OK),
                              .duration = certify_timer.Elapsed()};
  if (claim && !IsWellFormedVbsIdentityClaim(*claim)) {
    result.key_certification->status = NTE_VALIDATION_FAILED;
  }
  return result;
}

}  // namespace

ScopedNCryptKey DuplicatePlatformKeyHandle(const UnexportableSigningKey& key) {
  return LoadWrappedKey(
      key.GetWrappedKey(),
      key.IsHardwareBacked() ? ProviderType::kTPM : ProviderType::kSoftware,
      IsIdentityKey(key.GetNCryptKeyHandle()) ? KeyUsage::kAttestation
                                              : KeyUsage::kSigning);
}

std::unique_ptr<UnexportableKeyProvider> GetUnexportableKeyProviderWin() {
  // Any TPM version counts. TPM 1.2 machines get an RSA-only provider.
  if (base::FeatureList::IsEnabled(kUnexportableKeyProviderWinRequiresTpm) &&
      !GetTpmVersion()) {
    return nullptr;
  }
  return std::make_unique<UnexportableKeyProviderWin>(ProviderType::kTPM);
}

internal::WinKeyHardwareSupport GetKeyHardwareSupportWin() {
  using internal::WinKeyHardwareSupport;
  if (!IsTbsAvailable()) {
    return WinKeyHardwareSupport::kTbsUnavailable;
  }
  TPM_DEVICE_INFO tpm_info{};
  TBS_RESULT result = ::Tbsi_GetDeviceInfo(sizeof(tpm_info), &tpm_info);
  // `TBS_RESULT` is unsigned, while `TBS_E_*` are signed HRESULTs.
  if (result == static_cast<TBS_RESULT>(TBS_E_TPM_NOT_FOUND)) {
    return WinKeyHardwareSupport::kTpmNotFound;
  }
  if (result != TBS_SUCCESS) {
    return WinKeyHardwareSupport::kGetDeviceInfoFailed;
  }
  switch (tpm_info.tpmVersion) {
    case TPM_VERSION_12:
      return WinKeyHardwareSupport::kTpm12;
    case TPM_VERSION_20:
      return WinKeyHardwareSupport::kTpm20;
    default:
      return WinKeyHardwareSupport::kUnknownTpmVersion;
  }
}

std::unique_ptr<UnexportableKeyProvider>
GetMicrosoftSoftwareUnexportableKeyProviderWin() {
  return std::make_unique<UnexportableKeyProviderWin>(ProviderType::kSoftware);
}

internal::WinMldsaSupport GetTpmMldsaSupportWin() {
  return ProbeMldsaSupport(ProviderType::kTPM, /*creation_flags=*/0);
}

internal::WinMldsaSupport GetMicrosoftSoftwareMldsaSupportWin() {
  return ProbeMldsaSupport(ProviderType::kSoftware, /*creation_flags=*/0);
}

internal::WinMldsaSupport GetMicrosoftSoftwareVbsMldsaSupportWin() {
  return ProbeMldsaSupport(ProviderType::kSoftware,
                           NCRYPT_USE_VIRTUAL_ISOLATION_FLAG);
}

internal::SoftwareKeyProbeResult ProbeSoftwareKeysWin(
    internal::SoftwareKeyKind kind) {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::WILL_BLOCK);
  // Plain and VBS keys of each algorithm may load different DLLs, so boost on
  // every call.
  SCOPED_MAY_LOAD_LIBRARY_AT_BACKGROUND_PRIORITY_REPEATEDLY();

  ScopedNCryptProvider provider;
  SECURITY_STATUS open_status = NCryptOpenStorageProvider(
      ScopedNCryptProvider::Receiver(provider).get(),
      GetWindowsIdentifierForProvider(ProviderType::kSoftware), /*flags=*/0);
  if (FAILED(open_status)) {
    return {.provider_open_error = open_status};
  }

  internal::SoftwareKeyProbeResult result;
  result.algorithms.reserve(std::size(kSoftwareAlgorithms));
  for (const SoftwareAlgorithmSpec& spec : kSoftwareAlgorithms) {
    result.algorithms.push_back(
        ProbeSoftwareAlgorithm(provider.get(), spec, kind));
  }
  return result;
}

}  // namespace crypto
