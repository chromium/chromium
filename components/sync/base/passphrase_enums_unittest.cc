// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/sync/base/passphrase_enums.h"

#include <optional>

#include "base/test/scoped_feature_list.h"
#include "components/sync/base/features.h"
#include "components/sync/protocol/nigori_specifics.pb.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace syncer {
namespace {

TEST(PassphraseEnumsTest,
     ProtoPassphraseInt32ConversionWithImplicitDisallowed) {
  base::test::ScopedFeatureList feature_list(kSyncDisallowImplicitPassphrase);

  EXPECT_EQ(ProtoPassphraseInt32ToProtoEnum(sync_pb::NigoriSpecifics::UNKNOWN),
            sync_pb::NigoriSpecifics::UNKNOWN);
  EXPECT_EQ(ProtoPassphraseInt32ToEnum(sync_pb::NigoriSpecifics::UNKNOWN),
            std::nullopt);

  EXPECT_EQ(ProtoPassphraseInt32ToProtoEnum(
                sync_pb::NigoriSpecifics::IMPLICIT_PASSPHRASE),
            sync_pb::NigoriSpecifics::UNKNOWN);
  EXPECT_EQ(
      ProtoPassphraseInt32ToEnum(sync_pb::NigoriSpecifics::IMPLICIT_PASSPHRASE),
      std::nullopt);

  EXPECT_EQ(ProtoPassphraseInt32ToProtoEnum(
                sync_pb::NigoriSpecifics::KEYSTORE_PASSPHRASE),
            sync_pb::NigoriSpecifics::KEYSTORE_PASSPHRASE);
  EXPECT_EQ(
      ProtoPassphraseInt32ToEnum(sync_pb::NigoriSpecifics::KEYSTORE_PASSPHRASE),
      PassphraseType::kKeystorePassphrase);

  EXPECT_EQ(ProtoPassphraseInt32ToProtoEnum(
                sync_pb::NigoriSpecifics::FROZEN_IMPLICIT_PASSPHRASE),
            sync_pb::NigoriSpecifics::FROZEN_IMPLICIT_PASSPHRASE);
  EXPECT_EQ(ProtoPassphraseInt32ToEnum(
                sync_pb::NigoriSpecifics::FROZEN_IMPLICIT_PASSPHRASE),
            PassphraseType::kFrozenImplicitPassphrase);

  EXPECT_EQ(ProtoPassphraseInt32ToProtoEnum(
                sync_pb::NigoriSpecifics::CUSTOM_PASSPHRASE),
            sync_pb::NigoriSpecifics::CUSTOM_PASSPHRASE);
  EXPECT_EQ(
      ProtoPassphraseInt32ToEnum(sync_pb::NigoriSpecifics::CUSTOM_PASSPHRASE),
      PassphraseType::kCustomPassphrase);

  EXPECT_EQ(ProtoPassphraseInt32ToProtoEnum(
                sync_pb::NigoriSpecifics::TRUSTED_VAULT_PASSPHRASE),
            sync_pb::NigoriSpecifics::TRUSTED_VAULT_PASSPHRASE);
  EXPECT_EQ(ProtoPassphraseInt32ToEnum(
                sync_pb::NigoriSpecifics::TRUSTED_VAULT_PASSPHRASE),
            PassphraseType::kTrustedVaultPassphrase);

  EXPECT_EQ(ProtoPassphraseInt32ToProtoEnum(
                sync_pb::NigoriSpecifics::TRUSTED_VAULT_PASSPHRASE + 1),
            sync_pb::NigoriSpecifics::UNKNOWN);
  EXPECT_EQ(ProtoPassphraseInt32ToEnum(
                sync_pb::NigoriSpecifics::TRUSTED_VAULT_PASSPHRASE + 1),
            std::nullopt);
}

TEST(PassphraseEnumsTest, ProtoPassphraseInt32ConversionWithImplicitAllowed) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kSyncDisallowImplicitPassphrase);

  EXPECT_EQ(ProtoPassphraseInt32ToProtoEnum(
                sync_pb::NigoriSpecifics::IMPLICIT_PASSPHRASE),
            sync_pb::NigoriSpecifics::IMPLICIT_PASSPHRASE);
  EXPECT_EQ(
      ProtoPassphraseInt32ToEnum(sync_pb::NigoriSpecifics::IMPLICIT_PASSPHRASE),
      PassphraseType::kImplicitPassphrase);
}

}  // namespace
}  // namespace syncer
