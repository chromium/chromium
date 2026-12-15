// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/sync_tab_context/tab_context_container_sync_bridge.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/map_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/uuid.h"
#include "components/sync/model/data_type_store.h"
#include "components/sync/model/metadata_batch.h"
#include "components/sync/model/metadata_change_list.h"
#include "components/sync/model/model_error.h"
#include "components/sync/model/mutable_data_batch.h"
#include "components/sync/protocol/entity_data.h"
#include "components/sync/protocol/entity_specifics.pb.h"
#include "components/sync_tab_context/container_id.h"
#include "google_apis/gaia/gaia_id.h"
#include "third_party/tink/src/tink/aead.h"
#include "third_party/tink/src/tink/aead/config_2026.h"
#include "third_party/tink/src/tink/insecure_secret_key_access.h"
#include "third_party/tink/src/tink/keyset_handle.h"
#include "third_party/tink/src/tink/proto_keyset_format.h"
#include "third_party/tink/src/tink/secret_data.h"

namespace sync_tab_context {

namespace {

std::unique_ptr<crypto::tink::KeysetHandle> ParseAeadKeyset(
    std::string_view serialized_keyset) {
  if (serialized_keyset.empty()) {
    return nullptr;
  }
  // `auto` avoids naming StatusOr, which is banned by Chromium presubmit.
  auto keyset_handle = crypto::tink::ParseKeysetFromProtoKeysetFormat(
      serialized_keyset, crypto::tink::InsecureSecretKeyAccess::Get());
  if (!keyset_handle.ok() || !keyset_handle->Validate().ok() ||
      !keyset_handle
           ->GetPrimitive<crypto::tink::Aead>(crypto::tink::ConfigAead2026())
           .ok()) {
    return nullptr;
  }
  return std::make_unique<crypto::tink::KeysetHandle>(
      *std::move(keyset_handle));
}

sync_pb::EncryptedTabContextContainerSpecifics ToLocalStoreSpecifics(
    const ContainerId& container_id,
    const crypto::tink::KeysetHandle* key_set,
    std::optional<std::string_view> pre_minted_access_token) {
  sync_pb::EncryptedTabContextContainerSpecifics specifics;
  specifics.set_uuid(container_id.value().AsLowercaseString());
  if (key_set) {
    CHECK(key_set->Validate().ok());
    const crypto::tink::SecretData serialized_keyset =
        crypto::tink::SerializeKeysetToProtoKeysetFormat(
            *key_set, crypto::tink::InsecureSecretKeyAccess::Get())
            .value();
    specifics.set_encryption_key(std::string(serialized_keyset.AsStringView()));
  }
  if (pre_minted_access_token.has_value()) {
    specifics.set_container_access_token(std::string(*pre_minted_access_token));
  }
  return specifics;
}

std::unique_ptr<syncer::EntityData> ToEntityData(
    const ContainerId& container_id,
    const crypto::tink::KeysetHandle* key_set,
    std::optional<std::string_view> pre_minted_access_token) {
  auto entity_data = std::make_unique<syncer::EntityData>();
  sync_pb::EncryptedTabContextContainerSpecifics* specifics =
      entity_data->specifics.mutable_encrypted_tab_context_container();
  // If `pre_minted_access_token` is present, omit `encryption_key` from the
  // specifics handed to the Sync processor so that the raw key is never
  // uploaded to the Sync server for ephemeral containers.
  const crypto::tink::KeysetHandle* sync_key_set =
      pre_minted_access_token.has_value() ? nullptr : key_set;
  *specifics = ToLocalStoreSpecifics(container_id, sync_key_set,
                                     pre_minted_access_token);
  entity_data->name = container_id.value().AsLowercaseString();
  return entity_data;
}

bool AreSpecificsValid(
    const sync_pb::EncryptedTabContextContainerSpecifics& specifics) {
  if (!base::Uuid::ParseCaseInsensitive(specifics.uuid()).is_valid()) {
    return false;
  }

  if (!specifics.has_encryption_key() &&
      !specifics.has_container_access_token()) {
    return false;
  }

  if (specifics.has_encryption_key() &&
      !ParseAeadKeyset(specifics.encryption_key())) {
    return false;
  }

  if (specifics.has_container_access_token() &&
      specifics.container_access_token().empty()) {
    return false;
  }

  return true;
}

}  // namespace

TabContextContainerSyncBridge::Entry::Entry(
    std::unique_ptr<crypto::tink::KeysetHandle> key_set,
    std::optional<std::string> pre_minted_access_token)
    : key_set(std::move(key_set)),
      pre_minted_access_token(std::move(pre_minted_access_token)) {}

TabContextContainerSyncBridge::Entry::Entry(Entry&&) = default;

TabContextContainerSyncBridge::Entry&
TabContextContainerSyncBridge::Entry::operator=(Entry&&) = default;

TabContextContainerSyncBridge::Entry::~Entry() = default;

TabContextContainerSyncBridge::TabContextContainerSyncBridge(
    syncer::OnceDataTypeStoreFactory store_factory,
    std::unique_ptr<syncer::DataTypeLocalChangeProcessor> change_processor)
    : syncer::DataTypeSyncBridge(std::move(change_processor)) {
  std::move(store_factory)
      .Run(syncer::ENCRYPTED_TAB_CONTEXT_CONTAINER,
           base::BindOnce(&TabContextContainerSyncBridge::OnStoreCreated,
                          weak_ptr_factory_.GetWeakPtr()));
}

TabContextContainerSyncBridge::~TabContextContainerSyncBridge() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void TabContextContainerSyncBridge::CreateContainer(
    const ContainerId& container_id,
    std::unique_ptr<crypto::tink::KeysetHandle> key_set,
    std::optional<std::string> pre_minted_access_token) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(change_processor()->IsTrackingMetadata());
  CHECK(store_);
  CHECK(container_id.value().is_valid());
  CHECK(key_set);
  CHECK(key_set->Validate().ok());
  CHECK(!pre_minted_access_token.has_value() ||
        !pre_minted_access_token->empty());

  const sync_pb::EncryptedTabContextContainerSpecifics local_specifics =
      ToLocalStoreSpecifics(container_id, key_set.get(),
                            pre_minted_access_token);
  const std::string storage_key = container_id.value().AsLowercaseString();

  std::unique_ptr<syncer::DataTypeStore::WriteBatch> write_batch =
      store_->CreateWriteBatch();
  write_batch->WriteData(storage_key, local_specifics.SerializeAsString());

  change_processor()->Put(
      storage_key,
      ToEntityData(container_id, key_set.get(), pre_minted_access_token),
      write_batch->GetMetadataChangeList());

  store_->CommitWriteBatch(
      std::move(write_batch),
      base::BindOnce(&TabContextContainerSyncBridge::OnStoreCommit,
                     weak_ptr_factory_.GetWeakPtr()));

  entries_.insert_or_assign(
      container_id,
      Entry(std::move(key_set), std::move(pre_minted_access_token)));
}

const crypto::tink::KeysetHandle*
TabContextContainerSyncBridge::GetStoredEncryptionKeyForContainer(
    const ContainerId& container_id) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const Entry* entry = base::FindOrNull(entries_, container_id);
  return entry ? entry->key_set.get() : nullptr;
}

std::optional<std::string>
TabContextContainerSyncBridge::GetStoredPreMintedAccessTokenForContainer(
    const ContainerId& container_id) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const Entry* entry = base::FindOrNull(entries_, container_id);
  return entry ? entry->pre_minted_access_token : std::nullopt;
}

bool TabContextContainerSyncBridge::IsTrackingMetadata() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return change_processor()->IsTrackingMetadata();
}

GaiaId TabContextContainerSyncBridge::TrackedGaiaId() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return change_processor()->TrackedGaiaId();
}

std::unique_ptr<syncer::MetadataChangeList>
TabContextContainerSyncBridge::CreateMetadataChangeList() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return syncer::DataTypeStore::WriteBatch::CreateMetadataChangeList();
}

std::optional<syncer::ModelError>
TabContextContainerSyncBridge::MergeFullSyncData(
    std::unique_ptr<syncer::MetadataChangeList> metadata_change_list,
    syncer::EntityChangeList entity_changes) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return ApplyIncrementalSyncChanges(std::move(metadata_change_list),
                                     std::move(entity_changes));
}

std::optional<syncer::ModelError>
TabContextContainerSyncBridge::ApplyIncrementalSyncChanges(
    std::unique_ptr<syncer::MetadataChangeList> metadata_change_list,
    syncer::EntityChangeList entity_changes) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(store_);
  std::unique_ptr<syncer::DataTypeStore::WriteBatch> write_batch =
      store_->CreateWriteBatch(std::move(metadata_change_list));

  for (const std::unique_ptr<syncer::EntityChange>& change : entity_changes) {
    switch (change->type()) {
      case syncer::EntityChange::ACTION_ADD:
      case syncer::EntityChange::ACTION_UPDATE: {
        const sync_pb::EncryptedTabContextContainerSpecifics& specifics =
            change->data().specifics.encrypted_tab_context_container();
        CHECK(AreSpecificsValid(specifics));
        CHECK_EQ(specifics.uuid(), change->storage_key());

        const ContainerId container_id(
            base::Uuid::ParseCaseInsensitive(specifics.uuid()));
        std::unique_ptr<crypto::tink::KeysetHandle> encryption_key =
            ExtractOrPreserveEncryptionKey(container_id, specifics);
        std::optional<std::string> pre_minted_access_token =
            specifics.has_container_access_token()
                ? std::make_optional(specifics.container_access_token())
                : std::nullopt;
        write_batch->WriteData(
            specifics.uuid(),
            ToLocalStoreSpecifics(container_id, encryption_key.get(),
                                  pre_minted_access_token)
                .SerializeAsString());
        entries_.insert_or_assign(container_id,
                                  Entry(std::move(encryption_key),
                                        std::move(pre_minted_access_token)));
        break;
      }
      case syncer::EntityChange::ACTION_DELETE: {
        const ContainerId container_id(
            base::Uuid::ParseCaseInsensitive(change->storage_key()));
        write_batch->DeleteData(change->storage_key());
        entries_.erase(container_id);
        break;
      }
    }
  }

  store_->CommitWriteBatch(
      std::move(write_batch),
      base::BindOnce(&TabContextContainerSyncBridge::OnStoreCommit,
                     weak_ptr_factory_.GetWeakPtr()));
  return std::nullopt;
}

void TabContextContainerSyncBridge::ApplyDisableSyncChanges(
    std::unique_ptr<syncer::MetadataChangeList> delete_metadata_change_list) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(store_);
  entries_.clear();
  store_->DeleteAllDataAndMetadata(std::move(delete_metadata_change_list),
                                   base::DoNothing());
}

std::unique_ptr<syncer::DataBatch>
TabContextContainerSyncBridge::GetDataForCommit(StorageKeyList storage_keys) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto batch = std::make_unique<syncer::MutableDataBatch>();
  for (const std::string& key : storage_keys) {
    const ContainerId container_id(base::Uuid::ParseCaseInsensitive(key));
    if (const Entry* entry = base::FindOrNull(entries_, container_id)) {
      batch->Put(key, ToEntityData(container_id, entry->key_set.get(),
                                   entry->pre_minted_access_token));
    }
  }
  return batch;
}

std::unique_ptr<syncer::DataBatch>
TabContextContainerSyncBridge::GetAllDataForDebugging() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto batch = std::make_unique<syncer::MutableDataBatch>();
  for (const auto& [container_id, entry] : entries_) {
    const std::string key = container_id.value().AsLowercaseString();
    batch->Put(key, ToEntityData(container_id, entry.key_set.get(),
                                 entry.pre_minted_access_token));
  }
  return batch;
}

std::string TabContextContainerSyncBridge::GetClientTag(
    const syncer::EntityData& entity_data) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return entity_data.specifics.encrypted_tab_context_container().uuid();
}

std::string TabContextContainerSyncBridge::GetStorageKey(
    const syncer::EntityData& entity_data) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return entity_data.specifics.encrypted_tab_context_container().uuid();
}

sync_pb::EntitySpecifics
TabContextContainerSyncBridge::TrimAllSupportedFieldsFromRemoteSpecifics(
    const sync_pb::EntitySpecifics& entity_specifics) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return sync_pb::EntitySpecifics();
}

bool TabContextContainerSyncBridge::IsEntityDataValid(
    const syncer::EntityData& entity_data) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return AreSpecificsValid(
      entity_data.specifics.encrypted_tab_context_container());
}

std::unique_ptr<crypto::tink::KeysetHandle>
TabContextContainerSyncBridge::ExtractOrPreserveEncryptionKey(
    const ContainerId& container_id,
    const sync_pb::EncryptedTabContextContainerSpecifics& specifics) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (specifics.has_encryption_key()) {
    return ParseAeadKeyset(specifics.encryption_key());
  }
  if (const crypto::tink::KeysetHandle* existing_key =
          GetStoredEncryptionKeyForContainer(container_id)) {
    // Preserve any locally stored encryption key for an ephemeral container
    // that originated on this device, since the Sync server only stores
    // `container_access_token` for ephemeral containers.
    return std::make_unique<crypto::tink::KeysetHandle>(*existing_key);
  }
  return nullptr;
}

void TabContextContainerSyncBridge::OnStoreCreated(
    const std::optional<syncer::ModelError>& error,
    std::unique_ptr<syncer::DataTypeStore> store) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (error) {
    change_processor()->ReportError(*error);
    return;
  }

  store_ = std::move(store);
  store_->ReadAllDataAndMetadata(
      base::BindOnce(&TabContextContainerSyncBridge::OnReadAllDataAndMetadata,
                     weak_ptr_factory_.GetWeakPtr()));
}

void TabContextContainerSyncBridge::OnReadAllDataAndMetadata(
    const std::optional<syncer::ModelError>& error,
    std::unique_ptr<syncer::DataTypeStore::RecordList> data_records,
    std::unique_ptr<syncer::MetadataBatch> metadata_batch) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (error) {
    change_processor()->ReportError(*error);
    return;
  }

  for (const syncer::DataTypeStore::Record& record : *data_records) {
    sync_pb::EncryptedTabContextContainerSpecifics specifics;
    if (!specifics.ParseFromString(record.value) ||
        !AreSpecificsValid(specifics)) {
      change_processor()->ReportError(
          {FROM_HERE, syncer::ModelError::Type::
                          kTabContextContainerFailedToDeserializeSpecifics});
      return;
    }
    const ContainerId container_id(
        base::Uuid::ParseCaseInsensitive(specifics.uuid()));
    std::unique_ptr<crypto::tink::KeysetHandle> encryption_key =
        specifics.has_encryption_key()
            ? ParseAeadKeyset(specifics.encryption_key())
            : nullptr;
    std::optional<std::string> pre_minted_access_token =
        specifics.has_container_access_token()
            ? std::make_optional(specifics.container_access_token())
            : std::nullopt;
    entries_.insert_or_assign(
        container_id,
        Entry(std::move(encryption_key), std::move(pre_minted_access_token)));
  }

  change_processor()->ModelReadyToSync(std::move(metadata_batch));
}

void TabContextContainerSyncBridge::OnStoreCommit(
    const std::optional<syncer::ModelError>& error) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (error) {
    change_processor()->ReportError(*error);
  }
}

}  // namespace sync_tab_context
