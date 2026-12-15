// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/sync_tab_context/build_container_access_token.h"

#include <memory>
#include <string>
#include <utility>

#include "base/time/time.h"
#include "base/uuid.h"
#include "components/sync/protocol/tab_context_container_access_token.pb.h"
#include "components/sync_tab_context/container_id.h"
#include "components/sync_tab_context/ephemeral_key_fetcher.h"
#include "google_apis/gaia/gaia_id.h"
#include "google_apis/gaia/gaia_id_literal.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/tink/src/tink/aead.h"
#include "third_party/tink/src/tink/aead/aead_key_templates.h"
#include "third_party/tink/src/tink/aead/config_2026.h"
#include "third_party/tink/src/tink/aead/key_gen_config_2026.h"
#include "third_party/tink/src/tink/insecure_secret_key_access.h"
#include "third_party/tink/src/tink/keyset_handle.h"
#include "third_party/tink/src/tink/proto_keyset_format.h"
#include "third_party/tink/src/tink/secret_data.h"

namespace sync_tab_context {
namespace {

constexpr GaiaIdLiteral kTestGaiaId("test_obfuscated_gaia_id");
constexpr char kTestContainerUuid[] = "12345678-1234-4123-8123-123456789abc";

ContainerId CreateTestContainerId() {
  return ContainerId(base::Uuid::ParseLowercase(kTestContainerUuid));
}

std::unique_ptr<crypto::tink::KeysetHandle> CreateTestContainerKeyset() {
  return crypto::tink::KeysetHandle::GenerateNew(
             crypto::tink::AeadKeyTemplates::Aes256Gcm(),
             crypto::tink::KeyGenConfigAead2026())
      .value();
}

std::unique_ptr<crypto::tink::KeysetHandle> CreateTestEphemeralKeyset() {
  return crypto::tink::KeysetHandle::GenerateNew(
             crypto::tink::AeadKeyTemplates::Aes256GcmNoPrefix(),
             crypto::tink::KeyGenConfigAead2026())
      .value();
}

TEST(BuildContainerAccessTokenTest, ShouldBuildAccessTokenAndEncryptPayload) {
  std::unique_ptr<crypto::tink::KeysetHandle> container_key_set =
      CreateTestContainerKeyset();
  const crypto::tink::SecretData serialized_container_keyset =
      crypto::tink::SerializeKeysetToProtoKeysetFormat(
          *container_key_set, crypto::tink::InsecureSecretKeyAccess::Get())
          .value();
  const std::string expected_serialized_container_keyset(
      serialized_container_keyset.AsStringView());
  std::unique_ptr<crypto::tink::KeysetHandle> ephemeral_keyset =
      CreateTestEphemeralKeyset();
  std::unique_ptr<crypto::tink::Aead> ephemeral_aead_for_encryption =
      ephemeral_keyset
          ->GetPrimitive<crypto::tink::Aead>(crypto::tink::ConfigAead2026())
          .value();
  std::unique_ptr<crypto::tink::Aead> ephemeral_aead_for_decryption =
      ephemeral_keyset
          ->GetPrimitive<crypto::tink::Aead>(crypto::tink::ConfigAead2026())
          .value();

  const base::Time kExpireTime = base::Time::UnixEpoch() +
                                 base::Seconds(1700000000) +
                                 base::Nanoseconds(123456000);

  EphemeralKeyFetcher::Result ephemeral_key_result(
      std::move(ephemeral_aead_for_encryption), "ephemeralKeyInfos/key_1",
      kExpireTime);

  const std::string serialized_token = BuildContainerAccessToken(
      *container_key_set, kTestGaiaId, CreateTestContainerId(),
      std::move(ephemeral_key_result));

  sync_pb::TabContextContainerAccessToken token_proto;
  ASSERT_TRUE(token_proto.ParseFromString(serialized_token));
  EXPECT_EQ(token_proto.name(), "ephemeralKeyInfos/key_1");
  ASSERT_TRUE(token_proto.has_expire_time());
  EXPECT_EQ(token_proto.expire_time().seconds(), 1700000000);
  EXPECT_EQ(token_proto.expire_time().nanos(), 123456000);

  const std::string decrypted_payload_bytes =
      ephemeral_aead_for_decryption
          ->Decrypt(token_proto.encrypted_payload(), /*associated_data=*/"")
          .value();
  sync_pb::TabContextContainerAccessToken::Payload payload;
  ASSERT_TRUE(payload.ParseFromString(decrypted_payload_bytes));
  EXPECT_EQ(payload.container_key(), expected_serialized_container_keyset);
  EXPECT_EQ(payload.obfuscated_gaia_id(), kTestGaiaId.ToString());
  EXPECT_EQ(payload.container_id(), kTestContainerUuid);
}

TEST(BuildContainerAccessTokenTest, ShouldOmitExpireTimeWhenNull) {
  std::unique_ptr<crypto::tink::KeysetHandle> container_key_set =
      CreateTestContainerKeyset();

  EphemeralKeyFetcher::Result ephemeral_key_result(
      CreateTestEphemeralKeyset()
          ->GetPrimitive<crypto::tink::Aead>(crypto::tink::ConfigAead2026())
          .value(),
      "ephemeralKeyInfos/key_1", base::Time());

  const std::string serialized_token = BuildContainerAccessToken(
      *container_key_set, kTestGaiaId, CreateTestContainerId(),
      std::move(ephemeral_key_result));

  sync_pb::TabContextContainerAccessToken token_proto;
  ASSERT_TRUE(token_proto.ParseFromString(serialized_token));
  EXPECT_EQ(token_proto.name(), "ephemeralKeyInfos/key_1");
  EXPECT_FALSE(token_proto.has_expire_time());
}

}  // namespace
}  // namespace sync_tab_context
