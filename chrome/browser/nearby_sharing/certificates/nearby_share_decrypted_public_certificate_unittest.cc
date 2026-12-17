// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/nearby_sharing/certificates/nearby_share_decrypted_public_certificate.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/strings/string_view_util.h"
#include "chrome/browser/nearby_sharing/certificates/common.h"
#include "chrome/browser/nearby_sharing/certificates/constants.h"
#include "chrome/browser/nearby_sharing/certificates/test_util.h"
#include "chromeos/ash/services/nearby/public/mojom/nearby_share_settings.mojom.h"
#include "crypto/aead.h"
#include "crypto/keypair.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/nearby/sharing/proto/rpc_resources.pb.h"

namespace {

// The for_selected_contacts field of a public certificate proto is irrelevant
// for remote device certificates. Even if set, it is meaningless. It only has
// meaning for private certificates converted to public certificates and
// uploaded to the Nearby server.
const nearby_share::mojom::Visibility kTestPublicCertificateVisibility =
    nearby_share::mojom::Visibility::kNoOne;

}  // namespace

TEST(NearbyShareDecryptedPublicCertificateTest, Decrypt) {
  nearby::sharing::proto::PublicCertificate proto_cert =
      GetNearbyShareTestPublicCertificate(kTestPublicCertificateVisibility);
  proto_cert.set_for_self_share(true);

  std::optional<NearbyShareDecryptedPublicCertificate> cert =
      NearbyShareDecryptedPublicCertificate::DecryptPublicCertificate(
          proto_cert, GetNearbyShareTestEncryptedMetadataKey());
  EXPECT_TRUE(cert);
  EXPECT_EQ(
      base::Time::FromSecondsSinceUnixEpoch(proto_cert.start_time().seconds()),
      cert->not_before());
  EXPECT_EQ(
      base::Time::FromSecondsSinceUnixEpoch(proto_cert.end_time().seconds()),
      cert->not_after());
  EXPECT_EQ(std::vector<uint8_t>(proto_cert.secret_id().begin(),
                                 proto_cert.secret_id().end()),
            cert->id());
  EXPECT_EQ(GetNearbyShareTestMetadata().SerializeAsString(),
            cert->unencrypted_metadata().SerializeAsString());
  EXPECT_EQ(proto_cert.for_self_share(), cert->for_self_share());
}

TEST(NearbyShareDecryptedPublicCertificateTest, Decrypt_IncorrectKeyFailure) {
  // Input incorrect metadata encryption key.
  EXPECT_FALSE(NearbyShareDecryptedPublicCertificate::DecryptPublicCertificate(
      GetNearbyShareTestPublicCertificate(kTestPublicCertificateVisibility),
      NearbyShareEncryptedMetadataKey(
          std::array<uint8_t, kNearbyShareNumBytesMetadataEncryptionKeySalt>(),
          std::array<uint8_t, kNearbyShareNumBytesMetadataEncryptionKey>())));
}

TEST(NearbyShareDecryptedPublicCertificateTest,
     Decrypt_MetadataDecryptionFailure) {
  // Use metadata that cannot be decrypted with the given key.
  nearby::sharing::proto::PublicCertificate proto_cert =
      GetNearbyShareTestPublicCertificate(kTestPublicCertificateVisibility);
  proto_cert.set_encrypted_metadata_bytes("invalid metadata");
  EXPECT_FALSE(NearbyShareDecryptedPublicCertificate::DecryptPublicCertificate(
      proto_cert, GetNearbyShareTestEncryptedMetadataKey()));
}

TEST(NearbyShareDecryptedPublicCertificateTest, Decrypt_InvalidDataFailure) {
  // Do not accept the input PublicCertificate because the validity period does
  // not make sense.
  nearby::sharing::proto::PublicCertificate proto_cert =
      GetNearbyShareTestPublicCertificate(kTestPublicCertificateVisibility);
  proto_cert.mutable_end_time()->set_seconds(proto_cert.start_time().seconds() -
                                             1);
  EXPECT_FALSE(NearbyShareDecryptedPublicCertificate::DecryptPublicCertificate(
      proto_cert, GetNearbyShareTestEncryptedMetadataKey()));
}

TEST(NearbyShareDecryptedPublicCertificateTest, Verify) {
  std::optional<NearbyShareDecryptedPublicCertificate> cert =
      NearbyShareDecryptedPublicCertificate::DecryptPublicCertificate(
          GetNearbyShareTestPublicCertificate(kTestPublicCertificateVisibility),
          GetNearbyShareTestEncryptedMetadataKey());
  EXPECT_TRUE(cert->VerifySignature(GetNearbyShareTestPayloadToSign(),
                                    GetNearbyShareTestSampleSignature()));
}

TEST(NearbyShareDecryptedPublicCertificateTest, Verify_InitFailure) {
  // Public key has invalid SubjectPublicKeyInfo format.
  nearby::sharing::proto::PublicCertificate proto_cert =
      GetNearbyShareTestPublicCertificate(kTestPublicCertificateVisibility);
  proto_cert.set_public_key("invalid public key");

  std::optional<NearbyShareDecryptedPublicCertificate> cert =
      NearbyShareDecryptedPublicCertificate::DecryptPublicCertificate(
          proto_cert, GetNearbyShareTestEncryptedMetadataKey());
  ASSERT_TRUE(cert);
  EXPECT_FALSE(cert->VerifySignature(GetNearbyShareTestPayloadToSign(),
                                     GetNearbyShareTestSampleSignature()));
}

TEST(NearbyShareDecryptedPublicCertificateTest, Verify_WrongSignature) {
  std::optional<NearbyShareDecryptedPublicCertificate> cert =
      NearbyShareDecryptedPublicCertificate::DecryptPublicCertificate(
          GetNearbyShareTestPublicCertificate(kTestPublicCertificateVisibility),
          GetNearbyShareTestEncryptedMetadataKey());
  EXPECT_FALSE(
      cert->VerifySignature(GetNearbyShareTestPayloadToSign(),
                            /*signature=*/base::span<const uint8_t>()));
}

TEST(NearbyShareDecryptedPublicCertificateTest, HashAuthenticationToken) {
  std::optional<NearbyShareDecryptedPublicCertificate> cert =
      NearbyShareDecryptedPublicCertificate::DecryptPublicCertificate(
          GetNearbyShareTestPublicCertificate(kTestPublicCertificateVisibility),
          GetNearbyShareTestEncryptedMetadataKey());
  EXPECT_EQ(GetNearbyShareTestPayloadHashUsingSecretKey(),
            cert->HashAuthenticationToken(GetNearbyShareTestPayloadToSign()));
}

TEST(NearbyShareDecryptedPublicCertificateTest, Decrypt_ForSelfShareFalse) {
  nearby::sharing::proto::PublicCertificate proto_cert =
      GetNearbyShareTestPublicCertificate(kTestPublicCertificateVisibility);
  proto_cert.set_for_self_share(false);

  std::optional<NearbyShareDecryptedPublicCertificate> cert =
      NearbyShareDecryptedPublicCertificate::DecryptPublicCertificate(
          proto_cert, GetNearbyShareTestEncryptedMetadataKey());
  ASSERT_TRUE(cert);
  EXPECT_FALSE(cert->for_self_share());
}

TEST(NearbyShareDecryptedPublicCertificateTest,
     Decrypt_EqualStartAndEndTimeFailure) {
  nearby::sharing::proto::PublicCertificate proto_cert =
      GetNearbyShareTestPublicCertificate(kTestPublicCertificateVisibility);
  proto_cert.mutable_end_time()->set_seconds(proto_cert.start_time().seconds());
  EXPECT_FALSE(NearbyShareDecryptedPublicCertificate::DecryptPublicCertificate(
      proto_cert, GetNearbyShareTestEncryptedMetadataKey()));
}

TEST(NearbyShareDecryptedPublicCertificateTest, Decrypt_EmptyPublicKeyFailure) {
  nearby::sharing::proto::PublicCertificate proto_cert =
      GetNearbyShareTestPublicCertificate(kTestPublicCertificateVisibility);
  proto_cert.clear_public_key();
  EXPECT_FALSE(NearbyShareDecryptedPublicCertificate::DecryptPublicCertificate(
      proto_cert, GetNearbyShareTestEncryptedMetadataKey()));
}

TEST(NearbyShareDecryptedPublicCertificateTest,
     Decrypt_InvalidSecretKeyLengthFailure) {
  for (size_t length : {size_t{0}, kNearbyShareNumBytesSecretKey - 1,
                        kNearbyShareNumBytesSecretKey + 1}) {
    SCOPED_TRACE(length);
    nearby::sharing::proto::PublicCertificate proto_cert =
        GetNearbyShareTestPublicCertificate(kTestPublicCertificateVisibility);
    proto_cert.set_secret_key(std::string(length, '\x01'));
    EXPECT_FALSE(
        NearbyShareDecryptedPublicCertificate::DecryptPublicCertificate(
            proto_cert, GetNearbyShareTestEncryptedMetadataKey()));
  }
}

TEST(NearbyShareDecryptedPublicCertificateTest,
     Decrypt_InvalidSecretIdLengthFailure) {
  for (size_t length : {size_t{0}, kNearbyShareNumBytesCertificateId - 1,
                        kNearbyShareNumBytesCertificateId + 1}) {
    SCOPED_TRACE(length);
    nearby::sharing::proto::PublicCertificate proto_cert =
        GetNearbyShareTestPublicCertificate(kTestPublicCertificateVisibility);
    proto_cert.set_secret_id(std::string(length, '\x01'));
    EXPECT_FALSE(
        NearbyShareDecryptedPublicCertificate::DecryptPublicCertificate(
            proto_cert, GetNearbyShareTestEncryptedMetadataKey()));
  }
}

TEST(NearbyShareDecryptedPublicCertificateTest,
     Decrypt_EmptyEncryptedMetadataFailure) {
  nearby::sharing::proto::PublicCertificate proto_cert =
      GetNearbyShareTestPublicCertificate(kTestPublicCertificateVisibility);
  proto_cert.clear_encrypted_metadata_bytes();
  EXPECT_FALSE(NearbyShareDecryptedPublicCertificate::DecryptPublicCertificate(
      proto_cert, GetNearbyShareTestEncryptedMetadataKey()));
}

TEST(NearbyShareDecryptedPublicCertificateTest,
     Decrypt_InvalidMetadataEncryptionKeyTagLengthFailure) {
  for (size_t length :
       {size_t{0}, kNearbyShareNumBytesMetadataEncryptionKeyTag - 1,
        kNearbyShareNumBytesMetadataEncryptionKeyTag + 1}) {
    SCOPED_TRACE(length);
    nearby::sharing::proto::PublicCertificate proto_cert =
        GetNearbyShareTestPublicCertificate(kTestPublicCertificateVisibility);
    proto_cert.set_metadata_encryption_key_tag(std::string(length, '\x01'));
    EXPECT_FALSE(
        NearbyShareDecryptedPublicCertificate::DecryptPublicCertificate(
            proto_cert, GetNearbyShareTestEncryptedMetadataKey()));
  }
}

TEST(NearbyShareDecryptedPublicCertificateTest,
     Decrypt_MetadataEncryptionKeyTagMismatchFailure) {
  nearby::sharing::proto::PublicCertificate proto_cert =
      GetNearbyShareTestPublicCertificate(kTestPublicCertificateVisibility);
  std::string tag = proto_cert.metadata_encryption_key_tag();
  tag[0] ^= 0xff;
  proto_cert.set_metadata_encryption_key_tag(tag);
  EXPECT_FALSE(NearbyShareDecryptedPublicCertificate::DecryptPublicCertificate(
      proto_cert, GetNearbyShareTestEncryptedMetadataKey()));
}

TEST(NearbyShareDecryptedPublicCertificateTest, Decrypt_MetadataParseFailure) {
  nearby::sharing::proto::PublicCertificate proto_cert =
      GetNearbyShareTestPublicCertificate(kTestPublicCertificateVisibility);

  const auto key = DeriveNearbyShareKey<kNearbyShareNumBytesAesGcmKey>(
      GetNearbyShareTestMetadataEncryptionKey());
  const auto nonce = DeriveNearbyShareKey<kNearbyShareNumBytesAesGcmIv>(
      GetNearbyShareTestSecretKey());
  const std::array<uint8_t, 5> invalid_proto = {0xff, 0xff, 0xff, 0xff, 0xff};
  std::vector<uint8_t> encrypted = crypto::aead::Seal(
      crypto::aead::AES_256_GCM, key, invalid_proto, nonce, {});
  proto_cert.set_encrypted_metadata_bytes(base::as_string_view(encrypted));

  EXPECT_FALSE(NearbyShareDecryptedPublicCertificate::DecryptPublicCertificate(
      proto_cert, GetNearbyShareTestEncryptedMetadataKey()));
}

TEST(NearbyShareDecryptedPublicCertificateTest, Verify_NonEcPublicKeyFailure) {
  nearby::sharing::proto::PublicCertificate proto_cert =
      GetNearbyShareTestPublicCertificate(kTestPublicCertificateVisibility);
  std::vector<uint8_t> non_ec_spki =
      crypto::keypair::PublicKey::FromEd25519PublicKey(
          std::array<uint8_t, 32>{})
          .ToSubjectPublicKeyInfo();
  proto_cert.set_public_key(base::as_string_view(non_ec_spki));

  std::optional<NearbyShareDecryptedPublicCertificate> cert =
      NearbyShareDecryptedPublicCertificate::DecryptPublicCertificate(
          proto_cert, GetNearbyShareTestEncryptedMetadataKey());
  ASSERT_TRUE(cert);
  EXPECT_FALSE(cert->VerifySignature(GetNearbyShareTestPayloadToSign(),
                                     GetNearbyShareTestSampleSignature()));
}

TEST(NearbyShareDecryptedPublicCertificateTest, Verify_CorruptedSignature) {
  std::optional<NearbyShareDecryptedPublicCertificate> cert =
      NearbyShareDecryptedPublicCertificate::DecryptPublicCertificate(
          GetNearbyShareTestPublicCertificate(kTestPublicCertificateVisibility),
          GetNearbyShareTestEncryptedMetadataKey());
  ASSERT_TRUE(cert);

  auto bad_sig = GetNearbyShareTestSampleSignature();
  bad_sig.back() ^= 0x01;
  EXPECT_FALSE(
      cert->VerifySignature(GetNearbyShareTestPayloadToSign(), bad_sig));
}

TEST(NearbyShareDecryptedPublicCertificateTest, Verify_WrongPayload) {
  std::optional<NearbyShareDecryptedPublicCertificate> cert =
      NearbyShareDecryptedPublicCertificate::DecryptPublicCertificate(
          GetNearbyShareTestPublicCertificate(kTestPublicCertificateVisibility),
          GetNearbyShareTestEncryptedMetadataKey());
  ASSERT_TRUE(cert);

  std::vector<uint8_t> bad_payload = GetNearbyShareTestPayloadToSign();
  bad_payload[0] ^= 0x01;
  EXPECT_FALSE(
      cert->VerifySignature(bad_payload, GetNearbyShareTestSampleSignature()));
}

TEST(NearbyShareDecryptedPublicCertificateTest, CopyAndMove) {
  nearby::sharing::proto::PublicCertificate proto_cert =
      GetNearbyShareTestPublicCertificate(kTestPublicCertificateVisibility);
  proto_cert.set_for_self_share(true);

  std::optional<NearbyShareDecryptedPublicCertificate> original =
      NearbyShareDecryptedPublicCertificate::DecryptPublicCertificate(
          proto_cert, GetNearbyShareTestEncryptedMetadataKey());
  ASSERT_TRUE(original);

  auto expect_valid = [&](const NearbyShareDecryptedPublicCertificate& cert) {
    EXPECT_EQ(original->not_before(), cert.not_before());
    EXPECT_EQ(original->not_after(), cert.not_after());
    EXPECT_EQ(original->id(), cert.id());
    EXPECT_EQ(original->unencrypted_metadata().SerializeAsString(),
              cert.unencrypted_metadata().SerializeAsString());
    EXPECT_EQ(original->for_self_share(), cert.for_self_share());
    EXPECT_TRUE(cert.VerifySignature(GetNearbyShareTestPayloadToSign(),
                                     GetNearbyShareTestSampleSignature()));
    EXPECT_EQ(GetNearbyShareTestPayloadHashUsingSecretKey(),
              cert.HashAuthenticationToken(GetNearbyShareTestPayloadToSign()));
  };

  nearby::sharing::proto::PublicCertificate other_proto_cert =
      GetNearbyShareTestPublicCertificate(kTestPublicCertificateVisibility);
  other_proto_cert.set_for_self_share(false);
  other_proto_cert.mutable_start_time()->set_seconds(
      other_proto_cert.start_time().seconds() + 10);
  other_proto_cert.mutable_end_time()->set_seconds(
      other_proto_cert.end_time().seconds() + 10);
  other_proto_cert.set_secret_id(
      std::string(kNearbyShareNumBytesCertificateId, '\xaa'));
  other_proto_cert.set_public_key("other public key");

  std::optional<NearbyShareDecryptedPublicCertificate> other =
      NearbyShareDecryptedPublicCertificate::DecryptPublicCertificate(
          other_proto_cert, GetNearbyShareTestEncryptedMetadataKey());
  ASSERT_TRUE(other);

  NearbyShareDecryptedPublicCertificate copy_constructed(*original);
  expect_valid(copy_constructed);

  NearbyShareDecryptedPublicCertificate copy_assigned(*other);
  copy_assigned = *original;
  expect_valid(copy_assigned);

  NearbyShareDecryptedPublicCertificate& self_ref = copy_assigned;
  copy_assigned = self_ref;
  expect_valid(copy_assigned);

  NearbyShareDecryptedPublicCertificate move_constructed(
      std::move(copy_constructed));
  expect_valid(move_constructed);

  NearbyShareDecryptedPublicCertificate move_assigned(*other);
  move_assigned = std::move(copy_assigned);
  expect_valid(move_assigned);
}
