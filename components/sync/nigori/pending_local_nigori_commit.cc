// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/sync/nigori/pending_local_nigori_commit.h"

#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/feature_list.h"
#include "base/functional/callback.h"
#include "base/logging.h"
#include "base/metrics/histogram_functions.h"
#include "base/time/time.h"
#include "components/sync/base/custom_passphrase_bootstrap_token.h"
#include "components/sync/base/features.h"
#include "components/sync/base/passphrase_enums.h"
#include "components/sync/base/time.h"
#include "components/sync/model/crypto/key_derivation_params.h"
#include "components/sync/model/crypto/nigori.h"
#include "components/sync/nigori/cross_user_sharing_keys.h"
#include "components/sync/nigori/cross_user_sharing_public_key.h"
#include "components/sync/nigori/cross_user_sharing_public_private_key_pair.h"
#include "components/sync/nigori/cryptographer_impl.h"
#include "components/sync/nigori/keystore_keys_cryptographer.h"
#include "components/sync/nigori/nigori_state.h"
#include "components/sync/nigori/sync_encryption_handler_observer_list.h"
#include "components/sync/protocol/nigori_specifics.pb.h"

namespace syncer {

namespace {

using sync_pb::NigoriSpecifics;

// Populates a new key pair with a version 0 to `state`, or replaces the
// existing key pair with the current key version. This method does not affect
// key pairs with other versions.
void InitNewOrFixCorruptedKeyPair(
    const CrossUserSharingPublicPrivateKeyPair& cross_user_sharing_key_pair,
    NigoriState& state) {
  CHECK(state.NeedsGenerateCrossUserSharingKeyPair());

  // Keep the existing version in case if the key pair is corrupted.
  const uint32_t version =
      state.cross_user_sharing_key_pair_version.value_or(0);

  state.cross_user_sharing_public_key =
      CrossUserSharingPublicKey::CreateByImport(
          cross_user_sharing_key_pair.GetRawPublicKey());
  state.cross_user_sharing_key_pair_version = version;
  CrossUserSharingPublicPrivateKeyPair key_pair(
      cross_user_sharing_key_pair.GetRawPrivateKey());
  state.cryptographer->SetCrossUserSharingKeyPair(std::move(key_pair), version);
  state.cryptographer->SelectPrimaryCrossUserSharingKey(version);
}

// Drops all existing cross-user sharing key pairs and installs
// `cross_user_sharing_key_pair` at the current key version (or 0 if unset),
// keeping version compatibility with older clients that do not populate
// `sender_key_version`.
//
// TODO(crbug.com/574904060): Populate `sender_key_version` explicitly when
// encrypting outgoing password sharing invitations.
void ReplaceCrossUserSharingKeyPair(
    const CrossUserSharingPublicPrivateKeyPair& cross_user_sharing_key_pair,
    NigoriState& state) {
  state.cross_user_sharing_public_key.reset();
  state.cryptographer->ReplaceCrossUserSharingKeys(
      CrossUserSharingKeys::CreateEmpty());
  InitNewOrFixCorruptedKeyPair(cross_user_sharing_key_pair, state);
}

class CustomPassphraseSetter : public PendingLocalNigoriCommit {
 public:
  explicit CustomPassphraseSetter(const std::string& passphrase)
      : passphrase_(passphrase),
        key_derivation_params_(
            KeyDerivationParams::CreateForScrypt(Nigori::GenerateScryptSalt())),
        cross_user_sharing_public_private_key_pair_(
            CrossUserSharingPublicPrivateKeyPair::GenerateNewKeyPair()) {}

  CustomPassphraseSetter(const CustomPassphraseSetter&) = delete;
  CustomPassphraseSetter& operator=(const CustomPassphraseSetter&) = delete;

  ~CustomPassphraseSetter() override = default;

  bool TryApply(NigoriState& state) const override {
    if (state.pending_keys.has_value()) {
      return false;
    }

    switch (state.passphrase_type) {
      case NigoriSpecifics::UNKNOWN:
        return false;
      case NigoriSpecifics::FROZEN_IMPLICIT_PASSPHRASE:
      case NigoriSpecifics::CUSTOM_PASSPHRASE:
        // Attempt to set the explicit passphrase when one was already set. It's
        // possible if we received new NigoriSpecifics during the passphrase
        // setup.
        DVLOG(1)
            << "Attempt to set explicit passphrase failed, because one was "
               "already set.";
        return false;
      case NigoriSpecifics::IMPLICIT_PASSPHRASE:
      case NigoriSpecifics::KEYSTORE_PASSPHRASE:
      case NigoriSpecifics::TRUSTED_VAULT_PASSPHRASE:
        break;
    }

    state.cryptographer->RotatePrimaryKeyByDerivation(passphrase_,
                                                      key_derivation_params_);
    state.pending_keystore_decryptor_token.reset();
    state.passphrase_type = NigoriSpecifics::CUSTOM_PASSPHRASE;
    state.custom_passphrase_key_derivation_params = key_derivation_params_;
    state.encrypt_everything = true;
    state.custom_passphrase_time = base::Time::Now();

    if (base::FeatureList::IsEnabled(
            kSyncReplaceCrossUserSharingKeyOnPassphraseUpgrade)) {
      ReplaceCrossUserSharingKeyPair(
          cross_user_sharing_public_private_key_pair_, state);
    }

    return true;
  }

  void OnSuccess(const NigoriState& state,
                 SyncEncryptionHandlerObserverList& observer_list) override {
    DCHECK(!state.pending_keys.has_value());

    observer_list.NotifyPassphraseTypeChanged(PassphraseType::kCustomPassphrase,
                                              state.custom_passphrase_time);
    observer_list.NotifyCryptographerStateChanged(state.cryptographer.get(),
                                                  /*has_pending_keys=*/false);
    observer_list.NotifyEncryptedTypesChanged(state.GetEncryptedTypes(),
                                              /*encrypt_everything=*/true);
    CustomPassphraseBootstrapToken token =
        CustomPassphraseBootstrapToken::FromProto(
            state.cryptographer->ExportPrimaryKey());
    observer_list.NotifyPassphraseAccepted(token);
  }

  void OnFailure(SyncEncryptionHandlerObserverList& observer_list) override {}

 private:
  const std::string passphrase_;
  const KeyDerivationParams key_derivation_params_;
  const CrossUserSharingPublicPrivateKeyPair
      cross_user_sharing_public_private_key_pair_;
};

class TrustedVaultPassphraseSetter : public PendingLocalNigoriCommit {
 public:
  TrustedVaultPassphraseSetter(const std::vector<uint8_t>& key,
                               int version,
                               base::OnceCallback<void(bool)> done_cb)
      : key_(key),
        version_(version),
        done_cb_(std::move(done_cb)),
        cross_user_sharing_public_private_key_pair_(
            CrossUserSharingPublicPrivateKeyPair::GenerateNewKeyPair()) {
    CHECK(!key_.empty());
    CHECK_GE(version_, 0);
    CHECK(done_cb_);
  }

  TrustedVaultPassphraseSetter(const TrustedVaultPassphraseSetter&) = delete;
  TrustedVaultPassphraseSetter& operator=(const TrustedVaultPassphraseSetter&) =
      delete;

  ~TrustedVaultPassphraseSetter() override = default;

  bool TryApply(NigoriState& state) const override {
    if (state.pending_keys.has_value()) {
      return false;
    }

    switch (state.passphrase_type) {
      case NigoriSpecifics::UNKNOWN:
      case NigoriSpecifics::IMPLICIT_PASSPHRASE:
      case NigoriSpecifics::CUSTOM_PASSPHRASE:
      case NigoriSpecifics::FROZEN_IMPLICIT_PASSPHRASE:
      case NigoriSpecifics::TRUSTED_VAULT_PASSPHRASE:
        return false;
      case NigoriSpecifics::KEYSTORE_PASSPHRASE:
        break;
    }

    state.cryptographer->RotatePrimaryKeyByDerivation(
        base::Base64Encode(key_), KeyDerivationParams::CreateForPbkdf2());
    state.pending_keystore_decryptor_token.reset();
    state.passphrase_type = NigoriSpecifics::TRUSTED_VAULT_PASSPHRASE;
    state.custom_passphrase_time = base::Time();

    state.trusted_vault_debug_info.set_migration_time(
        TimeToProtoTime(creation_time_));
    state.trusted_vault_debug_info.set_key_version(version_);

    if (base::FeatureList::IsEnabled(
            kSyncReplaceCrossUserSharingKeyOnPassphraseUpgrade)) {
      ReplaceCrossUserSharingKeyPair(
          cross_user_sharing_public_private_key_pair_, state);
    }

    return true;
  }

  void OnSuccess(const NigoriState& state,
                 SyncEncryptionHandlerObserverList& observer_list) override {
    CHECK(!state.pending_keys.has_value());

    observer_list.NotifyPassphraseTypeChanged(
        PassphraseType::kTrustedVaultPassphrase,
        /*passphrase_time=*/base::Time());
    observer_list.NotifyCryptographerStateChanged(state.cryptographer.get(),
                                                  /*has_pending_keys=*/false);
    CHECK(done_cb_);
    std::move(done_cb_).Run(true);
  }

  void OnFailure(SyncEncryptionHandlerObserverList& observer_list) override {
    CHECK(done_cb_);
    std::move(done_cb_).Run(false);
  }

 private:
  const std::vector<uint8_t> key_;
  const int version_;
  base::OnceCallback<void(bool)> done_cb_;
  const base::Time creation_time_ = base::Time::Now();
  const CrossUserSharingPublicPrivateKeyPair
      cross_user_sharing_public_private_key_pair_;
};

class KeystoreInitializer : public PendingLocalNigoriCommit {
 public:
  KeystoreInitializer() {
    cross_user_sharing_public_private_key_pair_ =
        CrossUserSharingPublicPrivateKeyPair::GenerateNewKeyPair();
  }

  KeystoreInitializer(const KeystoreInitializer&) = delete;
  KeystoreInitializer& operator=(const KeystoreInitializer&) = delete;

  ~KeystoreInitializer() override = default;

  bool TryApply(NigoriState& state) const override {
    DCHECK(!state.keystore_keys_cryptographer->IsEmpty());
    if (state.passphrase_type != NigoriSpecifics::UNKNOWN) {
      return false;
    }

    CHECK(state.cryptographer->TryFollowRemoteKeyRotation(
        state.keystore_keys_cryptographer->GetKeystoreKeybag(),
        state.keystore_keys_cryptographer->GetLastKeystoreKeyName(),
        /*enforce_key_continuity=*/false));
    state.passphrase_type = NigoriSpecifics::KEYSTORE_PASSPHRASE;
    state.keystore_migration_time = base::Time::Now();

    if (cross_user_sharing_public_private_key_pair_.has_value()) {
      InitNewOrFixCorruptedKeyPair(
          cross_user_sharing_public_private_key_pair_.value(), state);
    }
    return true;
  }

  void OnSuccess(const NigoriState& state,
                 SyncEncryptionHandlerObserverList& observer_list) override {
    // Note: `passphrase_time` isn't populated for keystore passphrase.
    observer_list.NotifyPassphraseTypeChanged(
        PassphraseType::kKeystorePassphrase,
        /*passphrase_time=*/base::Time());
    observer_list.NotifyCryptographerStateChanged(state.cryptographer.get(),
                                                  /*has_pending_keys=*/false);
  }

  void OnFailure(SyncEncryptionHandlerObserverList& observer_list) override {}

 private:
  std::optional<CrossUserSharingPublicPrivateKeyPair>
      cross_user_sharing_public_private_key_pair_;
};

class CrossUserSharingPublicPrivateKeyInitializer
    : public PendingLocalNigoriCommit {
 public:
  CrossUserSharingPublicPrivateKeyInitializer()
      : cross_user_sharing_public_private_key_pair_(
            CrossUserSharingPublicPrivateKeyPair::GenerateNewKeyPair()) {}

  CrossUserSharingPublicPrivateKeyInitializer(
      const CrossUserSharingPublicPrivateKeyInitializer&) = delete;
  CrossUserSharingPublicPrivateKeyInitializer& operator=(
      const CrossUserSharingPublicPrivateKeyInitializer&) = delete;

  ~CrossUserSharingPublicPrivateKeyInitializer() override = default;

  bool TryApply(NigoriState& state) const override {
    if (!state.NeedsGenerateCrossUserSharingKeyPair()) {
      return false;
    }

    InitNewOrFixCorruptedKeyPair(cross_user_sharing_public_private_key_pair_,
                                 state);
    return true;
  }

  void OnSuccess(const NigoriState& state,
                 SyncEncryptionHandlerObserverList& observer_list) override {
    observer_list.NotifyCryptographerStateChanged(state.cryptographer.get(),
                                                  /*has_pending_keys=*/false);
  }

  void OnFailure(SyncEncryptionHandlerObserverList& observer_list) override {}

 private:
  CrossUserSharingPublicPrivateKeyPair
      cross_user_sharing_public_private_key_pair_;
};

class ImplicitPassphraseMigrator : public PendingLocalNigoriCommit {
 public:
  ImplicitPassphraseMigrator() = default;

  ImplicitPassphraseMigrator(const ImplicitPassphraseMigrator&) = delete;
  ImplicitPassphraseMigrator& operator=(const ImplicitPassphraseMigrator&) =
      delete;

  ~ImplicitPassphraseMigrator() override = default;

  bool TryApply(NigoriState& state) const override {
    if (!state.NeedsImplicitPassphraseMigration()) {
      return false;
    }

    if (state.encrypt_everything) {
      state.passphrase_type = NigoriSpecifics::CUSTOM_PASSPHRASE;
      state.custom_passphrase_key_derivation_params =
          KeyDerivationParams::CreateForPbkdf2();
      // Leave `custom_passphrase_time` unset rather than `base::Time::Now()`
      // because this is an automatic migration and the timestamp is surfaced in
      // UI as when the user set their passphrase.
      state.custom_passphrase_time = base::Time();
      state.keystore_migration_time = base::Time();
    } else {
      CHECK(!state.keystore_keys_cryptographer->IsEmpty());
      CHECK(state.cryptographer->TryFollowRemoteKeyRotation(
          state.keystore_keys_cryptographer->GetKeystoreKeybag(),
          state.keystore_keys_cryptographer->GetLastKeystoreKeyName(),
          /*enforce_key_continuity=*/false));
      state.passphrase_type = NigoriSpecifics::KEYSTORE_PASSPHRASE;
      state.keystore_migration_time = base::Time::Now();
      state.custom_passphrase_time = base::Time();
    }

    return true;
  }

  void OnSuccess(const NigoriState& state,
                 SyncEncryptionHandlerObserverList& observer_list) override {
    DCHECK(!state.pending_keys.has_value());

    if (state.passphrase_type == NigoriSpecifics::CUSTOM_PASSPHRASE) {
      observer_list.NotifyPassphraseTypeChanged(
          PassphraseType::kCustomPassphrase, state.custom_passphrase_time);
    } else {
      DCHECK_EQ(state.passphrase_type, NigoriSpecifics::KEYSTORE_PASSPHRASE);
      // Note: `passphrase_time` isn't populated for keystore passphrase.
      observer_list.NotifyPassphraseTypeChanged(
          PassphraseType::kKeystorePassphrase,
          /*passphrase_time=*/base::Time());
    }
    observer_list.NotifyCryptographerStateChanged(state.cryptographer.get(),
                                                  /*has_pending_keys=*/false);
  }

  void OnFailure(SyncEncryptionHandlerObserverList& observer_list) override {}
};

}  // namespace

// static
std::unique_ptr<PendingLocalNigoriCommit>
PendingLocalNigoriCommit::ForSetCustomPassphrase(
    const std::string& passphrase) {
  return std::make_unique<CustomPassphraseSetter>(passphrase);
}

// static
std::unique_ptr<PendingLocalNigoriCommit>
PendingLocalNigoriCommit::ForSetTrustedVaultPassphrase(
    const std::vector<uint8_t>& key,
    int version,
    base::OnceCallback<void(bool)> done_cb) {
  return std::make_unique<TrustedVaultPassphraseSetter>(key, version,
                                                        std::move(done_cb));
}

// static
std::unique_ptr<PendingLocalNigoriCommit>
PendingLocalNigoriCommit::ForKeystoreInitialization() {
  return std::make_unique<KeystoreInitializer>();
}

// static
std::unique_ptr<PendingLocalNigoriCommit>
PendingLocalNigoriCommit::ForCrossUserSharingPublicPrivateKeyInitializer() {
  return std::make_unique<CrossUserSharingPublicPrivateKeyInitializer>();
}

// static
std::unique_ptr<PendingLocalNigoriCommit>
PendingLocalNigoriCommit::ForImplicitPassphraseMigration() {
  return std::make_unique<ImplicitPassphraseMigrator>();
}

}  // namespace syncer
