// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "crypto/unexportable_key_metrics.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/containers/transparent_hash.h"
#include "base/strings/strcat.h"
#include "base/test/metrics/histogram_tester.h"
#include "build/build_config.h"
#include "crypto/mock_unexportable_key.h"
#include "crypto/scoped_fake_unexportable_key_provider.h"
#include "crypto/sign.h"
#include "crypto/unexportable_key.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#include "third_party/abseil-cpp/absl/strings/str_format.h"

#if BUILDFLAG(IS_MAC)
#include "base/check_deref.h"
#include "crypto/apple/scoped_fake_keychain_v2.h"
#include "crypto/apple/secure_enclave_mldsa_probe.h"
#elif BUILDFLAG(IS_WIN)
#include <winerror.h>

#include "crypto/unexportable_key_win.h"
#endif  // BUILDFLAG(IS_MAC) / BUILDFLAG(IS_WIN)

namespace crypto {

namespace {

#if BUILDFLAG(IS_WIN)
using ::testing::AnyOf;
using ::testing::ElementsAreArray;
#endif  // BUILDFLAG(IS_WIN)
using ::testing::IsEmpty;
using ::testing::NiceMock;
#if BUILDFLAG(IS_WIN)
using ::testing::Optional;
#endif  // BUILDFLAG(IS_WIN)
using ::testing::Return;
using ::testing::SizeIs;
#if BUILDFLAG(IS_MAC)
using ::testing::UnorderedElementsAre;
#endif  // BUILDFLAG(IS_MAC)

constexpr auto kAllOperations = std::to_array<std::string_view>({
    "NewKeyCreation",
    "WrappedKeyCreation",
    "MessageSigning",
    "NewAttestationKeyCreation",
    "WrappedAttestationKeyCreation",
    "RestrictedMessageSigning",
    "KeyCertification",
});

// Mock that wraps the stateless software unexportable key provider while
// tracking key creation and removal. CHECKs if there are keys left that have
// not been removed when destroyed.
class MockTrackingUnexportableKeyProvider
    : public StatefulUnexportableKeyProvider {
 public:
  MockTrackingUnexportableKeyProvider()
      : key_provider_(GetSoftwareUnsecureUnexportableKeyProvider()) {}

  ~MockTrackingUnexportableKeyProvider() override {
    CHECK(keys_.empty()) << keys_.size() << " key(s) not deleted.";
  }

  // UnexportableKeyProvider:
  std::optional<sign::SignatureKind> SelectAlgorithm(
      base::span<const sign::SignatureKind> acceptable_algorithms) override {
    return key_provider_->SelectAlgorithm(acceptable_algorithms);
  }
  std::unique_ptr<UnexportableSigningKey> GenerateSigningKeySlowly(
      base::span<const sign::SignatureKind> acceptable_algorithms) override {
    // Each algorithm is measured on its own.
    EXPECT_THAT(acceptable_algorithms, SizeIs(1));
    std::unique_ptr<UnexportableSigningKey> key =
        key_provider_->GenerateSigningKeySlowly(acceptable_algorithms);
    if (key) {
      keys_.emplace(key->GetWrappedKey());
    }
    return key;
  }
  std::unique_ptr<UnexportableSigningKey> FromWrappedSigningKeySlowly(
      base::span<const uint8_t> wrapped_key) override {
    CHECK(keys_.contains(wrapped_key))
        << "Attempted to delete non existing key";
    return key_provider_->FromWrappedSigningKeySlowly(wrapped_key);
  }

  std::unique_ptr<UnexportableAttestationKey> GenerateAttestationKeySlowly(
      base::span<const sign::SignatureKind> acceptable_algorithms) override {
    // Each algorithm is measured on its own.
    EXPECT_THAT(acceptable_algorithms, SizeIs(1));
    std::unique_ptr<UnexportableAttestationKey> key =
        key_provider_->GenerateAttestationKeySlowly(acceptable_algorithms);
    if (key) {
      keys_.emplace(key->GetWrappedKey());
    }
    return key;
  }

  std::unique_ptr<UnexportableAttestationKey> FromWrappedAttestationKeySlowly(
      base::span<const uint8_t> wrapped_key) override {
    CHECK(keys_.contains(wrapped_key))
        << "Attempted to load non existing attestation key";
    return key_provider_->FromWrappedAttestationKeySlowly(wrapped_key);
  }

  StatefulUnexportableKeyProvider* AsStatefulUnexportableKeyProvider()
      override {
    return this;
  }

  // StatefulUnexportableKeyProvider:
  std::optional<std::vector<std::unique_ptr<UnexportableSigningKey>>>
  GetAllKeysSlowly() override {
    return base::ToVector(keys_, [&](base::span<const uint8_t> key) {
      return FromWrappedSigningKeySlowly(key);
    });
  }

  std::optional<size_t> DeleteWrappedKeysSlowly(
      base::span<const base::span<const uint8_t>> wrapped_keys) override {
    if (StatefulUnexportableKeyProvider* stateful_key_provider =
            key_provider_->AsStatefulUnexportableKeyProvider()) {
      stateful_key_provider->DeleteWrappedKeysSlowly(wrapped_keys);
    }
    return std::ranges::count_if(
        wrapped_keys, [&](auto key) { return keys_.erase(key) != 0; });
  }

  std::optional<size_t> DeleteKeysSlowly(
      base::span<const UnexportableSigningKey* const> keys) override {
    if (StatefulUnexportableKeyProvider* stateful_key_provider =
            key_provider_->AsStatefulUnexportableKeyProvider()) {
      stateful_key_provider->DeleteKeysSlowly(keys);
    }
    return std::ranges::count_if(keys, [&](auto* key) {
      return keys_.erase(key->GetWrappedKey()) != 0;
    });
  }

  std::optional<size_t> DeleteAllKeysSlowly() override {
    if (StatefulUnexportableKeyProvider* stateful_key_provider =
            key_provider_->AsStatefulUnexportableKeyProvider()) {
      stateful_key_provider->DeleteAllKeysSlowly();
    }
    return std::exchange(keys_, {}).size();
  }

 private:
  std::unique_ptr<UnexportableKeyProvider> key_provider_;
  absl::flat_hash_set<std::vector<uint8_t>,
                      base::TransparentHashAs<base::span<const uint8_t>>,
                      base::TransparentEqualAs<base::span<const uint8_t>>>
      keys_;
};

// Returns a mock key that reports the algorithm, public key and wrapped key of
// `key`, but whose `SignSlowly()` returns `signature` instead of signing.
// `MockKey` is `MockUnexportableSigningKey` or
// `MockUnexportableAttestationKey`.
template <typename MockKey>
std::unique_ptr<MockKey> MakeKeyWithFixedSignature(
    const UnexportableSigningKey& key,
    std::optional<std::vector<uint8_t>> signature) {
  auto mock_key = std::make_unique<NiceMock<MockKey>>();
  ON_CALL(*mock_key, Algorithm).WillByDefault(Return(key.Algorithm()));
  ON_CALL(*mock_key, GetSubjectPublicKeyInfo)
      .WillByDefault(Return(key.GetSubjectPublicKeyInfo()));
  ON_CALL(*mock_key, GetWrappedKey).WillByDefault(Return(key.GetWrappedKey()));
  ON_CALL(*mock_key, SignSlowly).WillByDefault(Return(std::move(signature)));
  return mock_key;
}

// Provider that offers no algorithm.
class NoAlgorithmProvider : public MockTrackingUnexportableKeyProvider {
 public:
  std::optional<sign::SignatureKind> SelectAlgorithm(
      base::span<const sign::SignatureKind> acceptable_algorithms) override {
    return std::nullopt;
  }
};

// Provider that offers every algorithm but fails key generation.
class FailingGenerateProvider : public MockTrackingUnexportableKeyProvider {
 public:
  std::unique_ptr<UnexportableSigningKey> GenerateSigningKeySlowly(
      base::span<const sign::SignatureKind> acceptable_algorithms) override {
    return nullptr;
  }
};

// Provider whose keys return `signature` from `SignSlowly()` instead of
// signing.
class FixedSignatureProvider : public MockTrackingUnexportableKeyProvider {
 public:
  explicit FixedSignatureProvider(std::optional<std::vector<uint8_t>> signature)
      : signature_(std::move(signature)) {}

  std::unique_ptr<UnexportableSigningKey> GenerateSigningKeySlowly(
      base::span<const sign::SignatureKind> acceptable_algorithms) override {
    std::unique_ptr<UnexportableSigningKey> key =
        MockTrackingUnexportableKeyProvider::GenerateSigningKeySlowly(
            acceptable_algorithms);
    return key ? MakeKeyWithFixedSignature<MockUnexportableSigningKey>(
                     *key, signature_)
               : nullptr;
  }

  std::unique_ptr<UnexportableAttestationKey> GenerateAttestationKeySlowly(
      base::span<const sign::SignatureKind> acceptable_algorithms) override {
    std::unique_ptr<UnexportableAttestationKey> key =
        MockTrackingUnexportableKeyProvider::GenerateAttestationKeySlowly(
            acceptable_algorithms);
    return key ? MakeKeyWithFixedSignature<MockUnexportableAttestationKey>(
                     *key, signature_)
               : nullptr;
  }

 private:
  std::optional<std::vector<uint8_t>> signature_;
};

// Software provider that only offers `sign::RSA_PKCS1_SHA256` and has no
// attestation keys.
class FakeRsa2048Provider : public UnexportableKeyProvider {
 public:
  std::optional<sign::SignatureKind> SelectAlgorithm(
      base::span<const sign::SignatureKind> acceptable_algorithms) override {
    return std::ranges::contains(acceptable_algorithms, sign::RSA_PKCS1_SHA256)
               ? std::optional(sign::RSA_PKCS1_SHA256)
               : std::nullopt;
  }
  std::unique_ptr<UnexportableSigningKey> GenerateSigningKeySlowly(
      base::span<const sign::SignatureKind> acceptable_algorithms) override {
    static constexpr sign::SignatureKind kRsaOnly[] = {sign::RSA_PKCS1_SHA256};
    return SelectAlgorithm(acceptable_algorithms)
               ? key_provider_->GenerateSigningKeySlowly(kRsaOnly)
               : nullptr;
  }
  std::unique_ptr<UnexportableSigningKey> FromWrappedSigningKeySlowly(
      base::span<const uint8_t> wrapped_key) override {
    return key_provider_->FromWrappedSigningKeySlowly(wrapped_key);
  }
  StatefulUnexportableKeyProvider* AsStatefulUnexportableKeyProvider()
      override {
    return nullptr;
  }

 private:
  std::unique_ptr<UnexportableKeyProvider> key_provider_ =
      GetSoftwareUnsecureUnexportableKeyProvider();
};

// Expects that `operation` on an `algorithm` key was recorded once as
// successful, together with its duration.
void ExpectKeyOperationSuccess(const base::HistogramTester& histogram_tester,
                               std::string_view algorithm,
                               std::string_view operation) {
  SCOPED_TRACE(operation);
  histogram_tester.ExpectUniqueSample(
      absl::StrFormat("Crypto.UnexportableKeyOperationSuccess.%s.Hardware.%s",
                      algorithm, operation),
      true, 1);
  histogram_tester.ExpectTotalCount(
      absl::StrFormat("Crypto.UnexportableKeyOperationDuration.%s.Hardware.%s",
                      algorithm, operation),
      1);
}

// Expects that `operation` on an `algorithm` key was recorded once as failed,
// without a duration.
void ExpectKeyOperationFailure(const base::HistogramTester& histogram_tester,
                               std::string_view algorithm,
                               std::string_view operation) {
  SCOPED_TRACE(operation);
  histogram_tester.ExpectUniqueSample(
      absl::StrFormat("Crypto.UnexportableKeyOperationSuccess.%s.Hardware.%s",
                      algorithm, operation),
      false, 1);
  histogram_tester.ExpectTotalCount(
      absl::StrFormat("Crypto.UnexportableKeyOperationDuration.%s.Hardware.%s",
                      algorithm, operation),
      0);
}

std::unique_ptr<UnexportableKeyProvider> GetUnexportableKeyProviderMock() {
  return std::make_unique<MockTrackingUnexportableKeyProvider>();
}

// Each test installs its own provider, which is removed again after the test.
class UnexportableKeyMetricTest : public testing::Test {
 protected:
  void TearDown() override {
    internal::SetUnexportableKeyProviderForTesting(nullptr);
  }
};

// Every algorithm is measured, not only the one the provider prefers.
TEST_F(UnexportableKeyMetricTest, GatherAllMetrics) {
  internal::SetUnexportableKeyProviderForTesting(
      GetUnexportableKeyProviderMock);
  base::HistogramTester histogram_tester;
  histogram_tester.ExpectTotalCount("Crypto.TPMSupport2", 0);

  internal::MeasureTpmOperationsInternalForTesting();

  // `Crypto.TPMSupport2` keeps reporting the preferred algorithm.
  EXPECT_THAT(histogram_tester.GetAllSamples("Crypto.TPMSupport2"),
              BucketsAre(base::Bucket(internal::TPMSupport::kECDSA, 1)));
  histogram_tester.ExpectUniqueSample(
      "Crypto.UnexportableKeySupport.ECDSA_P256_SHA256.Hardware", true, 1);
  histogram_tester.ExpectUniqueSample(
      "Crypto.UnexportableKeySupport.ECDSA_P384_SHA384.Hardware", true, 1);
  histogram_tester.ExpectUniqueSample(
      "Crypto.UnexportableKeySupport.RSA2048_PKCS1_SHA256.Hardware", true, 1);
  for (std::string_view operation : kAllOperations) {
    ExpectKeyOperationSuccess(histogram_tester, "ECDSA_P256_SHA256", operation);
    ExpectKeyOperationSuccess(histogram_tester, "ECDSA_P384_SHA384", operation);
    ExpectKeyOperationSuccess(histogram_tester, "RSA2048_PKCS1_SHA256",
                              operation);
  }
  EXPECT_THAT(histogram_tester.GetTotalCountsForPrefix(
                  "Crypto.UnexportableKeyOperationSuccess."),
              SizeIs(3 * kAllOperations.size()));
  EXPECT_THAT(histogram_tester.GetTotalCountsForPrefix("Crypto.TPMDuration."),
              IsEmpty());
}

TEST_F(UnexportableKeyMetricTest, GenerateFailureRecordsFalseSupport) {
  internal::SetUnexportableKeyProviderForTesting(
      []() -> std::unique_ptr<UnexportableKeyProvider> {
        return std::make_unique<FailingGenerateProvider>();
      });
  base::HistogramTester histogram_tester;

  internal::MeasureTpmOperationsInternalForTesting();

  EXPECT_THAT(histogram_tester.GetAllSamples("Crypto.TPMSupport2"),
              BucketsAre(base::Bucket(internal::TPMSupport::kECDSA, 1)));
  histogram_tester.ExpectUniqueSample(
      "Crypto.UnexportableKeySupport.ECDSA_P256_SHA256.Hardware", false, 1);
  histogram_tester.ExpectUniqueSample(
      "Crypto.UnexportableKeySupport.ECDSA_P384_SHA384.Hardware", false, 1);
  histogram_tester.ExpectUniqueSample(
      "Crypto.UnexportableKeySupport.RSA2048_PKCS1_SHA256.Hardware", false, 1);
  ExpectKeyOperationFailure(histogram_tester, "ECDSA_P256_SHA256",
                            "NewKeyCreation");
  ExpectKeyOperationFailure(histogram_tester, "ECDSA_P384_SHA384",
                            "NewKeyCreation");
  ExpectKeyOperationFailure(histogram_tester, "RSA2048_PKCS1_SHA256",
                            "NewKeyCreation");
  // No operation is attempted after a failed NewKeyCreation.
  EXPECT_THAT(histogram_tester.GetTotalCountsForPrefix(
                  "Crypto.UnexportableKeyOperationSuccess."),
              SizeIs(3));
}

// Unlike a missing provider, a provider that offers none of the algorithms
// records each of them as unsupported.
TEST_F(UnexportableKeyMetricTest, NoAlgorithmRecordsFalseSupport) {
  internal::SetUnexportableKeyProviderForTesting(
      []() -> std::unique_ptr<UnexportableKeyProvider> {
        return std::make_unique<NoAlgorithmProvider>();
      });
  base::HistogramTester histogram_tester;

  internal::MeasureTpmOperationsInternalForTesting();

  EXPECT_THAT(histogram_tester.GetAllSamples("Crypto.TPMSupport2"),
              BucketsAre(base::Bucket(internal::TPMSupport::kNone, 1)));
  histogram_tester.ExpectUniqueSample(
      "Crypto.UnexportableKeySupport.ECDSA_P256_SHA256.Hardware", false, 1);
  histogram_tester.ExpectUniqueSample(
      "Crypto.UnexportableKeySupport.ECDSA_P384_SHA384.Hardware", false, 1);
  histogram_tester.ExpectUniqueSample(
      "Crypto.UnexportableKeySupport.RSA2048_PKCS1_SHA256.Hardware", false, 1);
  EXPECT_THAT(histogram_tester.GetTotalCountsForPrefix(
                  "Crypto.UnexportableKeyOperationSuccess."),
              IsEmpty());
}

TEST_F(UnexportableKeyMetricTest, InvalidSignatureRecordsFalseSignAndSupport) {
  internal::SetUnexportableKeyProviderForTesting(
      []() -> std::unique_ptr<UnexportableKeyProvider> {
        return std::make_unique<FixedSignatureProvider>(
            std::vector<uint8_t>{0x00, 0x01, 0x02});
      });
  base::HistogramTester histogram_tester;

  internal::MeasureTpmOperationsInternalForTesting();

  histogram_tester.ExpectUniqueSample(
      "Crypto.UnexportableKeySupport.ECDSA_P256_SHA256.Hardware", false, 1);
  ExpectKeyOperationSuccess(histogram_tester, "ECDSA_P256_SHA256",
                            "NewKeyCreation");
  ExpectKeyOperationFailure(histogram_tester, "ECDSA_P256_SHA256",
                            "MessageSigning");
  ExpectKeyOperationFailure(histogram_tester, "ECDSA_P256_SHA256",
                            "RestrictedMessageSigning");
}

TEST_F(UnexportableKeyMetricTest, SignFailureRecordsFalseSignAndSupport) {
  internal::SetUnexportableKeyProviderForTesting(
      []() -> std::unique_ptr<UnexportableKeyProvider> {
        return std::make_unique<FixedSignatureProvider>(std::nullopt);
      });
  base::HistogramTester histogram_tester;

  internal::MeasureTpmOperationsInternalForTesting();

  histogram_tester.ExpectUniqueSample(
      "Crypto.UnexportableKeySupport.ECDSA_P256_SHA256.Hardware", false, 1);
  ExpectKeyOperationSuccess(histogram_tester, "ECDSA_P256_SHA256",
                            "NewKeyCreation");
  ExpectKeyOperationFailure(histogram_tester, "ECDSA_P256_SHA256",
                            "MessageSigning");
  ExpectKeyOperationFailure(histogram_tester, "ECDSA_P256_SHA256",
                            "RestrictedMessageSigning");
}

TEST_F(UnexportableKeyMetricTest, RsaProviderRecordsMetrics) {
  internal::SetUnexportableKeyProviderForTesting(
      []() -> std::unique_ptr<UnexportableKeyProvider> {
        return std::make_unique<FakeRsa2048Provider>();
      });
  base::HistogramTester histogram_tester;

  internal::MeasureTpmOperationsInternalForTesting();

  EXPECT_THAT(histogram_tester.GetAllSamples("Crypto.TPMSupport2"),
              BucketsAre(base::Bucket(internal::TPMSupport::kRSA, 1)));
  histogram_tester.ExpectUniqueSample(
      "Crypto.UnexportableKeySupport.RSA2048_PKCS1_SHA256.Hardware", true, 1);
  histogram_tester.ExpectUniqueSample(
      "Crypto.UnexportableKeySupport.ECDSA_P256_SHA256.Hardware", false, 1);
  histogram_tester.ExpectUniqueSample(
      "Crypto.UnexportableKeySupport.ECDSA_P384_SHA384.Hardware", false, 1);
  for (std::string_view operation :
       {"NewKeyCreation", "WrappedKeyCreation", "MessageSigning"}) {
    ExpectKeyOperationSuccess(histogram_tester, "RSA2048_PKCS1_SHA256",
                              operation);
  }
  ExpectKeyOperationFailure(histogram_tester, "RSA2048_PKCS1_SHA256",
                            "NewAttestationKeyCreation");
  // Without a restricted key, no other restricted operation is attempted.
  EXPECT_THAT(histogram_tester.GetTotalCountsForPrefix(
                  "Crypto.UnexportableKeyOperationSuccess."),
              SizeIs(4));
}

TEST(UnexportableKeyMetricNoProviderTest, RecordsNoSupport) {
  ScopedNullUnexportableKeyProvider null_provider;
  base::HistogramTester histogram_tester;

  internal::MeasureTpmOperationsInternalForTesting();

  EXPECT_THAT(histogram_tester.GetAllSamples("Crypto.TPMSupport2"),
              BucketsAre(base::Bucket(internal::TPMSupport::kNone, 1)));
  EXPECT_THAT(histogram_tester.GetTotalCountsForPrefix(
                  "Crypto.UnexportableKeyOperationSuccess."),
              IsEmpty());
  EXPECT_THAT(histogram_tester.GetTotalCountsForPrefix(
                  "Crypto.UnexportableKeySupport."),
              IsEmpty());
}

// Crypto.KeyHardwareSupport.{Win,Mac} doesn't depend on the key provider.
TEST(UnexportableKeyMetricNoProviderTest, RecordsKeyHardwareSupport) {
  ScopedNullUnexportableKeyProvider null_provider;
  base::HistogramTester histogram_tester;

  internal::MeasureTpmOperationsInternalForTesting();

#if BUILDFLAG(IS_WIN)
  // The bucket depends on the machine.
  histogram_tester.ExpectTotalCount("Crypto.KeyHardwareSupport.Win", 1);
  histogram_tester.ExpectTotalCount("Crypto.KeyHardwareSupport.Mac", 0);
#elif BUILDFLAG(IS_MAC)
  // The bucket depends on the machine.
  histogram_tester.ExpectTotalCount("Crypto.KeyHardwareSupport.Mac", 1);
  histogram_tester.ExpectTotalCount("Crypto.KeyHardwareSupport.Win", 0);
#else
  histogram_tester.ExpectTotalCount("Crypto.KeyHardwareSupport.Win", 0);
  histogram_tester.ExpectTotalCount("Crypto.KeyHardwareSupport.Mac", 0);
#endif
}

#if BUILDFLAG(IS_WIN)
// Crypto.MLDSASupport.Win.* doesn't depend on the key provider either.
TEST(UnexportableKeyMetricNoProviderTest, RecordsMldsaSupport) {
  using internal::WinMldsaSupport;
  ScopedNullUnexportableKeyProvider null_provider;
  base::HistogramTester histogram_tester;

  internal::MeasureTpmOperationsInternalForTesting();

  // The bucket depends on the machine.
  histogram_tester.ExpectTotalCount("Crypto.MLDSASupport.Win.TPM", 1);
  // The software provider is always there. Whether it lists ML-DSA depends on
  // the Windows version, but if it does, every later step has to succeed.
  EXPECT_THAT(
      histogram_tester.GetAllSamples("Crypto.MLDSASupport.Win.Software"),
      AnyOf(
          BucketsAre(base::Bucket(WinMldsaSupport::kAlgorithmNotSupported, 1)),
          BucketsAre(base::Bucket(WinMldsaSupport::kSupported, 1))));
  // Same, except that key creation fails on machines without VBS.
  EXPECT_THAT(
      histogram_tester.GetAllSamples("Crypto.MLDSASupport.Win.SoftwareVBS"),
      AnyOf(
          BucketsAre(base::Bucket(WinMldsaSupport::kAlgorithmNotSupported, 1)),
          BucketsAre(base::Bucket(WinMldsaSupport::kKeyCreationFailed, 1)),
          BucketsAre(base::Bucket(WinMldsaSupport::kSupported, 1))));
}

constexpr auto kAllSoftwareProbeAlgorithms =
    std::to_array<internal::KeyAlgorithm>({
        internal::KeyAlgorithm::kEcdsaP256Sha256,
        internal::KeyAlgorithm::kEcdsaP384Sha384,
        internal::KeyAlgorithm::kEcdsaP521Sha512,
        internal::KeyAlgorithm::kRsa2048Pkcs1Sha256,
        internal::KeyAlgorithm::kRsa3072Pkcs1Sha256,
        internal::KeyAlgorithm::kMldsa44,
        internal::KeyAlgorithm::kMldsa65,
        internal::KeyAlgorithm::kMldsa87,
    });

bool IsMldsaAlgorithm(internal::KeyAlgorithm algorithm) {
  return algorithm == internal::KeyAlgorithm::kMldsa44 ||
         algorithm == internal::KeyAlgorithm::kMldsa65 ||
         algorithm == internal::KeyAlgorithm::kMldsa87;
}

// Matches the result of a probed operation that succeeded.
MATCHER(Succeeded, "") {
  *result_listener << absl::StrFormat("whose status is 0x%08x",
                                      static_cast<uint32_t>(arg.status));
  return arg.Succeeded();
}

// Exercises the real Windows CNG VBS probe against the local machine.
TEST(UnexportableKeyWinProbeTest, VbsKeys) {
  const internal::SoftwareKeyProbeResult result =
      ProbeSoftwareKeysWin(internal::SoftwareKeyKind::kVbs);

  ASSERT_EQ(result.provider_open_error, std::nullopt);
  ASSERT_THAT(base::ToVector(result.algorithms,
                             &internal::SoftwareKeyAlgorithmResult::algorithm),
              ElementsAreArray(kAllSoftwareProbeAlgorithms));

  // On a machine without VBS (NTE_VBS_UNAVAILABLE) or a Windows version without
  // VBS-isolated keys (NTE_NOT_SUPPORTED, e.g. Windows 10), no key can be
  // created.
  const int32_t p256_status = result.algorithms[0].new_key_creation.status;
  const bool has_vbs_keys =
      p256_status != NTE_VBS_UNAVAILABLE && p256_status != NTE_NOT_SUPPORTED;

  for (const internal::SoftwareKeyAlgorithmResult& alg : result.algorithms) {
    SCOPED_TRACE(absl::StrFormat("%v", alg.algorithm));
    const bool is_mldsa = IsMldsaAlgorithm(alg.algorithm);
    // Whether the provider has ML-DSA depends on the Windows version.
    if (!has_vbs_keys ||
        (is_mldsa && alg.new_key_creation.status == NTE_NOT_SUPPORTED)) {
      EXPECT_THAT(alg.new_key_creation.status,
                  AnyOf(NTE_VBS_UNAVAILABLE, NTE_NOT_SUPPORTED));
      EXPECT_EQ(alg.message_signing, std::nullopt);
      EXPECT_EQ(alg.new_attestation_key_creation, std::nullopt);
      EXPECT_EQ(alg.key_certification, std::nullopt);
      continue;
    }
    EXPECT_THAT(alg.new_key_creation, Succeeded());
    EXPECT_THAT(alg.message_signing, Optional(Succeeded()));
    EXPECT_THAT(alg.new_attestation_key_creation, Optional(Succeeded()));
    // Windows cannot certify ML-DSA keys yet (`NTE_INTERNAL_ERROR` on Windows
    // 11 25H2), so only require that it was attempted.
    EXPECT_NE(alg.key_certification, std::nullopt);
    if (!is_mldsa) {
      EXPECT_THAT(alg.key_certification, Optional(Succeeded()));
    }
  }
}

// Exercises the real Windows CNG plain software key probe against the local
// machine.
TEST(UnexportableKeyWinProbeTest, PlainSoftwareKeys) {
  const internal::SoftwareKeyProbeResult result =
      ProbeSoftwareKeysWin(internal::SoftwareKeyKind::kPlain);

  ASSERT_EQ(result.provider_open_error, std::nullopt);
  ASSERT_THAT(base::ToVector(result.algorithms,
                             &internal::SoftwareKeyAlgorithmResult::algorithm),
              ElementsAreArray(kAllSoftwareProbeAlgorithms));

  for (const internal::SoftwareKeyAlgorithmResult& alg : result.algorithms) {
    SCOPED_TRACE(absl::StrFormat("%v", alg.algorithm));
    EXPECT_EQ(alg.new_attestation_key_creation, std::nullopt);
    EXPECT_EQ(alg.key_certification, std::nullopt);
    // Whether the provider has ML-DSA depends on the Windows version.
    if (IsMldsaAlgorithm(alg.algorithm) &&
        alg.new_key_creation.status == NTE_NOT_SUPPORTED) {
      EXPECT_EQ(alg.message_signing, std::nullopt);
      continue;
    }
    EXPECT_THAT(alg.new_key_creation, Succeeded());
    EXPECT_THAT(alg.message_signing, Optional(Succeeded()));
  }
}
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_MAC)
constexpr char kTestKeychainAccessGroup[] = "test-keychain-access-group";

void GenerateKeyWithTag(std::string application_tag) {
  std::unique_ptr<UnexportableKeyProvider> provider =
      GetUnexportableKeyProvider({
          .keychain_access_group = kTestKeychainAccessGroup,
          .application_tag = std::move(application_tag),
      });
  ASSERT_TRUE(provider);
  const sign::SignatureKind kAlgorithms[] = {sign::ECDSA_SHA256};
  ASSERT_TRUE(provider->GenerateSigningKeySlowly(kAlgorithms));
}

// Returns the application tags of all keys in the test access group.
std::vector<std::string> GetAllKeyTags() {
  std::unique_ptr<UnexportableKeyProvider> provider =
      GetUnexportableKeyProvider(
          {.keychain_access_group = kTestKeychainAccessGroup});
  std::optional<std::vector<std::unique_ptr<UnexportableSigningKey>>> keys =
      CHECK_DEREF(
          CHECK_DEREF(provider.get()).AsStatefulUnexportableKeyProvider())
          .GetAllKeysSlowly();
  return base::ToVector(keys.value(), [](const auto& key) {
    return CHECK_DEREF(key->AsStatefulKey()).GetKeyTag();
  });
}

// Tests that the benchmark deletes its own keys, including ones left behind
// by an earlier interrupted run, and leaves keys with other tags alone.
TEST(UnexportableKeyMetricMacTest, DeletesLeftoverKeys) {
  apple::ScopedFakeKeychainV2 scoped_fake_keychain(kTestKeychainAccessGroup);
  const std::string other_tag =
      base::StrCat({kTestKeychainAccessGroup, ".other"});
  GenerateKeyWithTag(base::StrCat({kTestKeychainAccessGroup, ".tpm-metrics"}));
  GenerateKeyWithTag(other_tag);
  GenerateKeyWithTag("");

  base::HistogramTester histogram_tester;
  MaybeMeasureTpmOperations(
      {.keychain_access_group = kTestKeychainAccessGroup});

  histogram_tester.ExpectUniqueSample(
      "Crypto.UnexportableKeySupport.ECDSA_P256_SHA256.Hardware", true, 1);
  histogram_tester.ExpectUniqueSample(
      "Crypto.UnexportableKeyOperationSuccess.ECDSA_P256_SHA256.Hardware."
      "NewKeyCreation",
      true, 1);
  EXPECT_THAT(GetAllKeyTags(), UnorderedElementsAre("", other_tag));
}

TEST(UnexportableKeyMetricMacTest, KeyHardwareSupportSecureEnclave) {
  apple::ScopedFakeKeychainV2 scoped_fake_keychain(kTestKeychainAccessGroup);
  base::HistogramTester histogram_tester;

  internal::MeasureTpmOperationsInternalForTesting(
      {.keychain_access_group = kTestKeychainAccessGroup});

  histogram_tester.ExpectUniqueSample(
      "Crypto.KeyHardwareSupport.Mac",
      internal::MacKeyHardwareSupport::kSecureEnclave, 1);
  histogram_tester.ExpectUniqueSample("Crypto.TPMSupport2",
                                      internal::TPMSupport::kECDSA, 1);
  histogram_tester.ExpectUniqueSample(
      "Crypto.UnexportableKeySupport.ECDSA_P256_SHA256.Hardware", true, 1);
  for (std::string_view operation : kAllOperations) {
    ExpectKeyOperationSuccess(histogram_tester, "ECDSA_P256_SHA256", operation);
  }
  EXPECT_THAT(histogram_tester.GetTotalCountsForPrefix(
                  "Crypto.UnexportableKeyOperationSuccess."),
              SizeIs(kAllOperations.size()));
  EXPECT_THAT(histogram_tester.GetTotalCountsForPrefix(
                  "Crypto.UnexportableKeyOperationDuration."),
              SizeIs(kAllOperations.size()));
  // The Secure Enclave has no other classical keys, and the default probe
  // reports that it does not offer ML-DSA.
  histogram_tester.ExpectUniqueSample(
      "Crypto.UnexportableKeySupport.ECDSA_P384_SHA384.Hardware", false, 1);
  histogram_tester.ExpectUniqueSample(
      "Crypto.UnexportableKeySupport.RSA2048_PKCS1_SHA256.Hardware", false, 1);
  histogram_tester.ExpectUniqueSample(
      "Crypto.UnexportableKeySupport.MLDSA_65.Hardware", false, 1);
  histogram_tester.ExpectUniqueSample(
      "Crypto.UnexportableKeySupport.MLDSA_87.Hardware", false, 1);
  EXPECT_THAT(histogram_tester.GetTotalCountsForPrefix(
                  "Crypto.UnexportableKeySupport."),
              SizeIs(5));
}

// Tests that the results of the Secure Enclave ML-DSA probe are recorded.
TEST(UnexportableKeyMetricMacTest, RecordsSecureEnclaveMldsaKeys) {
  apple::ScopedFakeKeychainV2 scoped_fake_keychain(kTestKeychainAccessGroup);
  base::HistogramTester histogram_tester;

  internal::MeasureTpmOperationsInternalForTesting(
      {.keychain_access_group = kTestKeychainAccessGroup}, [] {
        return std::vector<internal::SecureEnclaveKeyAlgorithmResult>{
            {.algorithm = internal::KeyAlgorithm::kMldsa65,
             .new_key_creation = {.success = true},
             .message_signing = {{.success = true}}},
            {.algorithm = internal::KeyAlgorithm::kMldsa87,
             .new_key_creation = {.success = true},
             .message_signing = {{.success = true}}},
        };
      });

  for (std::string_view algorithm : {"MLDSA_65", "MLDSA_87"}) {
    SCOPED_TRACE(algorithm);
    histogram_tester.ExpectUniqueSample(
        absl::StrFormat("Crypto.UnexportableKeySupport.%s.Hardware", algorithm),
        true, 1);
    ExpectKeyOperationSuccess(histogram_tester, algorithm, "NewKeyCreation");
    ExpectKeyOperationSuccess(histogram_tester, algorithm, "MessageSigning");
  }
  // Nothing else is recorded for ML-DSA keys.
  EXPECT_THAT(histogram_tester.GetTotalCountsForPrefix(
                  "Crypto.UnexportableKeyOperationSuccess.MLDSA_"),
              SizeIs(4));
}

// Tests that a failed operation of the Secure Enclave ML-DSA probe is recorded
// and makes the algorithm unsupported.
TEST(UnexportableKeyMetricMacTest, RecordsSecureEnclaveMldsaFailures) {
  apple::ScopedFakeKeychainV2 scoped_fake_keychain(kTestKeychainAccessGroup);
  base::HistogramTester histogram_tester;

  internal::MeasureTpmOperationsInternalForTesting(
      {.keychain_access_group = kTestKeychainAccessGroup}, [] {
        return std::vector<internal::SecureEnclaveKeyAlgorithmResult>{
            {.algorithm = internal::KeyAlgorithm::kMldsa65,
             .new_key_creation = {.success = false}},
            {.algorithm = internal::KeyAlgorithm::kMldsa87,
             .new_key_creation = {.success = true},
             .message_signing = {{.success = false}}},
        };
      });

  histogram_tester.ExpectUniqueSample(
      "Crypto.UnexportableKeySupport.MLDSA_65.Hardware", false, 1);
  ExpectKeyOperationFailure(histogram_tester, "MLDSA_65", "NewKeyCreation");
  histogram_tester.ExpectUniqueSample(
      "Crypto.UnexportableKeySupport.MLDSA_87.Hardware", false, 1);
  ExpectKeyOperationSuccess(histogram_tester, "MLDSA_87", "NewKeyCreation");
  ExpectKeyOperationFailure(histogram_tester, "MLDSA_87", "MessageSigning");
  // Signing is not attempted without a key.
  EXPECT_THAT(histogram_tester.GetTotalCountsForPrefix(
                  "Crypto.UnexportableKeyOperationSuccess.MLDSA_"),
              SizeIs(3));
}

// Tests that startup runs the real Secure Enclave ML-DSA probe and records its
// results. Whether the Secure Enclave offers ML-DSA depends on the machine.
TEST(UnexportableKeyMetricMacTest, MeasuresSecureEnclaveMldsaKeys) {
  apple::ScopedFakeKeychainV2 scoped_fake_keychain(kTestKeychainAccessGroup);
  const bool has_mldsa = !apple::ProbeSecureEnclaveMldsaKeysMac().empty();
  base::HistogramTester histogram_tester;

  MaybeMeasureTpmOperations(
      {.keychain_access_group = kTestKeychainAccessGroup});

  for (std::string_view algorithm : {"MLDSA_65", "MLDSA_87"}) {
    SCOPED_TRACE(algorithm);
    histogram_tester.ExpectUniqueSample(
        absl::StrFormat("Crypto.UnexportableKeySupport.%s.Hardware", algorithm),
        has_mldsa, 1);
    if (has_mldsa) {
      ExpectKeyOperationSuccess(histogram_tester, algorithm, "NewKeyCreation");
      ExpectKeyOperationSuccess(histogram_tester, algorithm, "MessageSigning");
    }
  }
  EXPECT_THAT(histogram_tester.GetTotalCountsForPrefix(
                  "Crypto.UnexportableKeyOperationSuccess.MLDSA_"),
              SizeIs(has_mldsa ? 4 : 0));
  EXPECT_THAT(histogram_tester.GetTotalCountsForPrefix(
                  "Crypto.UnexportableKeyOperationDuration.MLDSA_"),
              SizeIs(has_mldsa ? 4 : 0));
}

TEST(UnexportableKeyMetricMacTest, KeyHardwareSupportNoSecureEnclave) {
  apple::ScopedFakeKeychainV2 scoped_fake_keychain(kTestKeychainAccessGroup);
  scoped_fake_keychain.SetSecureEnclaveAvailable(false);
  base::HistogramTester histogram_tester;

  MaybeMeasureTpmOperations(
      {.keychain_access_group = kTestKeychainAccessGroup});

  histogram_tester.ExpectUniqueSample(
      "Crypto.KeyHardwareSupport.Mac",
      internal::MacKeyHardwareSupport::kNoSecureEnclave, 1);
  EXPECT_THAT(histogram_tester.GetTotalCountsForPrefix(
                  "Crypto.UnexportableKeySupport."),
              IsEmpty());
  EXPECT_THAT(histogram_tester.GetTotalCountsForPrefix(
                  "Crypto.UnexportableKeyOperationSuccess."),
              IsEmpty());
}

TEST(UnexportableKeyMetricMacTest, KeyHardwareSupportMissingEntitlement) {
  // The fake grants the entitlement for its own access group only.
  apple::ScopedFakeKeychainV2 scoped_fake_keychain(kTestKeychainAccessGroup);
  base::HistogramTester histogram_tester;

  MaybeMeasureTpmOperations({.keychain_access_group = "other-access-group"});

  histogram_tester.ExpectUniqueSample(
      "Crypto.KeyHardwareSupport.Mac",
      internal::MacKeyHardwareSupport::kMissingEntitlement, 1);
  EXPECT_THAT(histogram_tester.GetTotalCountsForPrefix(
                  "Crypto.UnexportableKeySupport."),
              IsEmpty());
  EXPECT_THAT(histogram_tester.GetTotalCountsForPrefix(
                  "Crypto.UnexportableKeyOperationSuccess."),
              IsEmpty());
}
#endif  // BUILDFLAG(IS_MAC)

}  // namespace

}  // namespace crypto
