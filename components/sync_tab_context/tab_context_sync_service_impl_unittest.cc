// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/sync_tab_context/tab_context_sync_service_impl.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/containers/map_util.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_command_line.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/uuid.h"
#include "components/sync/base/client_tag_hash.h"
#include "components/sync/base/data_type.h"
#include "components/sync/base/sync_stop_metadata_fate.h"
#include "components/sync/engine/commit_and_get_updates_types.h"
#include "components/sync/engine/data_type_activation_response.h"
#include "components/sync/model/data_type_activation_request.h"
#include "components/sync/model/data_type_controller_delegate.h"
#include "components/sync/model/data_type_store.h"
#include "components/sync/model/metadata_change_list.h"
#include "components/sync/protocol/data_type_state.pb.h"
#include "components/sync/protocol/encrypted_tab_context_container_specifics.pb.h"
#include "components/sync/protocol/encrypted_tab_context_item_specifics.pb.h"
#include "components/sync/protocol/entity_specifics.pb.h"
#include "components/sync/protocol/tab_context_container_access_token.pb.h"
#include "components/sync/test/data_type_store_test_util.h"
#include "components/sync/test/mock_data_type_worker.h"
#include "components/sync_tab_context/container_id.h"
#include "components/sync_tab_context/ephemeral_key_fetcher.h"
#include "components/sync_tab_context/tab_context_sync_client.h"
#include "components/sync_tab_context/upload_outcome.h"
#include "google_apis/gaia/gaia_id.h"
#include "google_apis/gaia/gaia_id_literal.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/tink/src/tink/aead.h"
#include "third_party/tink/src/tink/aead/aead_key_templates.h"
#include "third_party/tink/src/tink/aead/config_2026.h"
#include "third_party/tink/src/tink/aead/key_gen_config_2026.h"
#include "third_party/tink/src/tink/insecure_secret_key_access.h"
#include "third_party/tink/src/tink/keyset_handle.h"
#include "third_party/tink/src/tink/proto_keyset_format.h"
#include "third_party/zlib/google/compression_utils.h"

namespace sync_tab_context {
namespace {

using ::testing::ElementsAre;
using ::testing::NotNull;

constexpr GaiaIdLiteral kTestGaiaId("test_obfuscated_gaia_id");
constexpr GaiaIdLiteral kOtherGaiaId("other_obfuscated_gaia_id");

// Fake implementation of `EphemeralKeyFetcher` for testing. Generates a random
// Tink AEAD key and an auto-incremented server token ID for each fetch, storing
// a corresponding AEAD primitive in a map for test verification. As opposed to
// the real implementation, this class implements synchronous behavior, meaning
// that the completion callbacks are triggered immediately, before returning
// from the function.
class FakeEphemeralKeyFetcher : public EphemeralKeyFetcher {
 public:
  FakeEphemeralKeyFetcher() = default;

  void FetchEphemeralKey(const GaiaId& gaia_id,
                         FetchCallback callback) override {
    requested_gaia_ids_.push_back(gaia_id);
    if (defer_callbacks_) {
      deferred_callbacks_.push_back(std::move(callback));
      return;
    }
    RunFetchCallback(std::move(callback));
  }

  const std::vector<GaiaId>& requested_gaia_ids() const {
    return requested_gaia_ids_;
  }

  // Configures whether `FetchEphemeralKey()` should simulate a fetch failure.
  void set_should_fail(bool fail) { should_fail_ = fail; }

  // Configures whether `FetchEphemeralKey()` should defer callbacks until
  // `RunDeferredCallbacks()` is called.
  void set_defer_callbacks(bool defer) { defer_callbacks_ = defer; }

  void RunDeferredCallbacks() {
    std::vector<FetchCallback> callbacks = std::move(deferred_callbacks_);
    for (FetchCallback& callback : callbacks) {
      RunFetchCallback(std::move(callback));
    }
  }

  // Decrypts the `Payload` from `serialized_access_token` using the previously
  // issued ephemeral key set corresponding to the token's name. Returns
  // `std::nullopt` on failure.
  std::optional<sync_pb::TabContextContainerAccessToken::Payload>
  DecryptPayload(std::string_view serialized_access_token) const {
    sync_pb::TabContextContainerAccessToken token_proto;
    if (!token_proto.ParseFromString(serialized_access_token)) {
      return std::nullopt;
    }
    const crypto::tink::Aead* issued_aead =
        base::FindPtrOrNull(issued_aeads_, token_proto.name());
    if (!issued_aead) {
      return std::nullopt;
    }
    // `auto` avoids naming StatusOr, which is banned by Chromium presubmit.
    auto decrypted_payload_bytes =
        issued_aead->Decrypt(token_proto.encrypted_payload(),
                             /*associated_data=*/"");
    if (!decrypted_payload_bytes.ok()) {
      return std::nullopt;
    }
    sync_pb::TabContextContainerAccessToken::Payload payload;
    if (!payload.ParseFromString(*decrypted_payload_bytes)) {
      return std::nullopt;
    }
    return payload;
  }

  // Decrypts the container key set from `serialized_access_token` using the
  // previously issued ephemeral key set corresponding to the token's name.
  // Returns nullptr on failure.
  std::unique_ptr<crypto::tink::KeysetHandle> DecryptContainerKeySet(
      std::string_view serialized_access_token) const {
    const std::optional<sync_pb::TabContextContainerAccessToken::Payload>
        payload = DecryptPayload(serialized_access_token);
    if (!payload.has_value() || payload->container_key().empty()) {
      return nullptr;
    }
    // `auto` avoids naming StatusOr, which is banned by Chromium presubmit.
    auto keyset_handle = crypto::tink::ParseKeysetFromProtoKeysetFormat(
        payload->container_key(), crypto::tink::InsecureSecretKeyAccess::Get());
    if (!keyset_handle.ok() ||
        !keyset_handle
             ->GetPrimitive<crypto::tink::Aead>(crypto::tink::ConfigAead2026())
             .ok()) {
      return nullptr;
    }
    return std::make_unique<crypto::tink::KeysetHandle>(
        *std::move(keyset_handle));
  }

  // Simulates server-side decryption: extracts the container key set from
  // `serialized_access_token` using the issued ephemeral key, and then decrypts
  // `encrypted_data` using that container key set and `associated_data`.
  std::optional<std::string> DecryptWithAccessToken(
      std::string_view serialized_access_token,
      std::string_view encrypted_data,
      std::string_view associated_data) const {
    std::unique_ptr<crypto::tink::KeysetHandle> container_key_set =
        DecryptContainerKeySet(serialized_access_token);
    if (!container_key_set || encrypted_data.empty()) {
      return std::nullopt;
    }
    std::unique_ptr<crypto::tink::Aead> aead =
        container_key_set
            ->GetPrimitive<crypto::tink::Aead>(crypto::tink::ConfigAead2026())
            .value();
    // `auto` avoids naming StatusOr, which is banned by Chromium presubmit.
    auto plaintext = aead->Decrypt(encrypted_data, associated_data);
    if (!plaintext.ok()) {
      return std::nullopt;
    }
    return std::move(*plaintext);
  }

 private:
  void RunFetchCallback(FetchCallback callback) {
    if (should_fail_) {
      std::move(callback).Run(std::nullopt);
      return;
    }
    const std::string name = base::NumberToString(++next_server_token_id_);
    std::unique_ptr<crypto::tink::KeysetHandle> key_set =
        crypto::tink::KeysetHandle::GenerateNew(
            crypto::tink::AeadKeyTemplates::Aes256GcmNoPrefix(),
            crypto::tink::KeyGenConfigAead2026())
            .value();
    issued_aeads_[name] =
        key_set
            ->GetPrimitive<crypto::tink::Aead>(crypto::tink::ConfigAead2026())
            .value();

    EphemeralKeyFetcher::Result result(
        key_set
            ->GetPrimitive<crypto::tink::Aead>(crypto::tink::ConfigAead2026())
            .value(),
        name, base::Time::FromSecondsSinceUnixEpoch(1234567890));
    std::move(callback).Run(std::move(result));
  }

  std::vector<GaiaId> requested_gaia_ids_;
  bool should_fail_ = false;
  bool defer_callbacks_ = false;
  std::vector<FetchCallback> deferred_callbacks_;
  uint64_t next_server_token_id_ = 0;
  base::flat_map<std::string, std::unique_ptr<crypto::tink::Aead>>
      issued_aeads_;
};

class FakeTabContextSyncClient : public TabContextSyncClient {
 public:
  FakeTabContextSyncClient() = default;
  ~FakeTabContextSyncClient() override = default;

  std::optional<syncer::PassphraseType> GetPassphraseType() const override {
    return passphrase_type_;
  }

  void set_passphrase_type(
      std::optional<syncer::PassphraseType> passphrase_type) {
    passphrase_type_ = passphrase_type;
  }

 private:
  std::optional<syncer::PassphraseType> passphrase_type_ =
      syncer::PassphraseType::kTrustedVaultPassphrase;
};

class TabContextSyncServiceImplTest : public ::testing::Test {
 protected:
  TabContextSyncServiceImplTest() {
    store_ = syncer::DataTypeStoreTestUtil::CreateInMemoryStoreForTest();
    sync_pb::DataTypeState data_type_state;
    data_type_state.set_initial_sync_state(
        sync_pb::DataTypeState_InitialSyncState_INITIAL_SYNC_DONE);
    data_type_state.set_cache_guid("test_cache_guid");
    data_type_state.set_authenticated_obfuscated_gaia_id(
        kTestGaiaId.ToString());
    data_type_state.mutable_progress_marker()->set_data_type_id(
        syncer::GetSpecificsFieldNumberFromDataType(
            syncer::ENCRYPTED_TAB_CONTEXT_CONTAINER));
    syncer::DataTypeStoreTestUtil::WriteDataTypeStateAndWait(*store_,
                                                             data_type_state);
    ResetServiceAndStartSync();
  }

  void TearDown() override {
    // Null out raw pointers before `service_` is destroyed and frees the
    // owned instances, preventing PartitionAlloc dangling pointer warnings.
    fake_client_ = nullptr;
    fake_fetcher_ = nullptr;
  }

  void ResetServiceAndStartSync() {
    fake_client_ = nullptr;
    fake_fetcher_ = nullptr;
    container_worker_.reset();
    item_worker_.reset();
    container_future_.Clear();

    auto client = std::make_unique<FakeTabContextSyncClient>();
    fake_client_ = client.get();
    auto fetcher = std::make_unique<FakeEphemeralKeyFetcher>();
    fake_fetcher_ = fetcher.get();
    service_ = std::make_unique<TabContextSyncServiceImpl>(
        std::move(client),
        syncer::DataTypeStoreTestUtil::FactoryForForwardingStore(store_.get()),
        std::move(fetcher), base::DoNothing());

    syncer::DataTypeActivationRequest request;
    request.error_handler = base::DoNothing();
    request.cache_guid = "test_cache_guid";
    request.authenticated_gaia_id = kTestGaiaId;

    service_->GetSyncControllerDelegateForContainer()->OnSyncStarting(
        request, container_future_.GetCallback());

    base::test::TestFuture<std::unique_ptr<syncer::DataTypeActivationResponse>>
        item_future;
    service_->GetSyncControllerDelegateForItem()->OnSyncStarting(
        request, item_future.GetCallback());
    item_worker_ = syncer::MockDataTypeWorker::CreateWorkerAndConnectSync(
        item_future.Take());
  }

  syncer::MockDataTypeWorker* container_worker() {
    if (!container_worker_) {
      container_worker_ =
          syncer::MockDataTypeWorker::CreateWorkerAndConnectSync(
              container_future_.Take());
    }
    return container_worker_.get();
  }

  // Helper method to synchronously call `GetContainerAccessToken()` on
  // `service_`.
  std::optional<std::string> GetContainerAccessToken(
      const ContainerId& container_id) {
    base::test::TestFuture<std::optional<std::string>> future;
    service_->GetContainerAccessToken(container_id, future.GetCallback());
    return future.Take();
  }

  void ActivateItemSyncForAccount(const GaiaId& gaia_id,
                                  const std::string& cache_guid) {
    syncer::DataTypeActivationRequest request;
    request.error_handler = base::DoNothing();
    request.cache_guid = cache_guid;
    request.authenticated_gaia_id = gaia_id;

    base::test::TestFuture<std::unique_ptr<syncer::DataTypeActivationResponse>>
        item_future;
    service_->GetSyncControllerDelegateForItem()->OnSyncStarting(
        request, item_future.GetCallback());
    item_worker_ = syncer::MockDataTypeWorker::CreateWorkerAndConnectSync(
        item_future.Take());
    item_worker_->UpdateFromServer();
  }

  void SwitchAccount(const GaiaId& gaia_id, const std::string& cache_guid) {
    container_worker_.reset();
    item_worker_.reset();
    service_->GetSyncControllerDelegateForContainer()->OnSyncStopping(
        syncer::CLEAR_METADATA);
    service_->GetSyncControllerDelegateForItem()->OnSyncStopping(
        syncer::CLEAR_METADATA);

    container_future_.Clear();
    syncer::DataTypeActivationRequest request;
    request.error_handler = base::DoNothing();
    request.cache_guid = cache_guid;
    request.authenticated_gaia_id = gaia_id;

    service_->GetSyncControllerDelegateForContainer()->OnSyncStarting(
        request, container_future_.GetCallback());
    container_worker()->UpdateFromServer();
    ActivateItemSyncForAccount(gaia_id, cache_guid);
  }

  base::test::TaskEnvironment task_environment_;
  std::unique_ptr<syncer::DataTypeStore> store_;
  raw_ptr<FakeTabContextSyncClient> fake_client_;
  raw_ptr<FakeEphemeralKeyFetcher> fake_fetcher_;
  std::unique_ptr<TabContextSyncServiceImpl> service_;
  base::test::TestFuture<std::unique_ptr<syncer::DataTypeActivationResponse>>
      container_future_;
  std::unique_ptr<syncer::MockDataTypeWorker> container_worker_;
  std::unique_ptr<syncer::MockDataTypeWorker> item_worker_;
};

TEST_F(TabContextSyncServiceImplTest,
       ShouldNotCreateContainerWhenNotTrackingMetadata) {
  ASSERT_TRUE(service_->GetTrackedGaiaId().empty());
  EXPECT_EQ(service_->CreateContainer(), std::nullopt);
  fake_client_->set_passphrase_type(
      syncer::PassphraseType::kKeystorePassphrase);
  EXPECT_EQ(service_->CreateContainerPossiblyUnencryptedEphemeral(),
            std::nullopt);
}

TEST_F(TabContextSyncServiceImplTest,
       ShouldExposeTrackedGaiaIdFromContainerBridge) {
  ASSERT_TRUE(service_->GetTrackedGaiaId().empty());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !service_->GetTrackedGaiaId().empty(); }));
  EXPECT_EQ(service_->GetTrackedGaiaId(), kTestGaiaId);

  // Stopping the item bridge should leave `GetTrackedGaiaId()`,
  // `CreateContainer()`, and `GetContainerAccessToken()` working (as during
  // deferred Sync startup), while item uploads fail and ephemeral containers
  // fail upon key fetch completion without being persisted.
  service_->GetSyncControllerDelegateForItem()->OnSyncStopping(
      syncer::CLEAR_METADATA);
  item_worker_.reset();
  EXPECT_EQ(service_->GetTrackedGaiaId(), kTestGaiaId);

  const std::optional<ContainerId> container_id = service_->CreateContainer();
  ASSERT_TRUE(container_id.has_value());
  EXPECT_TRUE(GetContainerAccessToken(*container_id).has_value());

  fake_client_->set_passphrase_type(
      syncer::PassphraseType::kKeystorePassphrase);
  const std::optional<ContainerId> ephemeral_container_id =
      service_->CreateContainerPossiblyUnencryptedEphemeral();
  ASSERT_TRUE(ephemeral_container_id.has_value());
  EXPECT_EQ(GetContainerAccessToken(*ephemeral_container_id), std::nullopt);

  {
    base::test::TestFuture<UploadOutcome> upload_future;
    service_->UploadPageContext(*container_id, "entry_1", "payload",
                                upload_future.GetCallback());
    EXPECT_EQ(upload_future.Get(), UploadOutcome::kFailed);
  }

  // Even if the item bridge tracks a different account, ephemeral containers
  // fail on completion and item uploads fail without committing to the wrong
  // account.
  ActivateItemSyncForAccount(kOtherGaiaId, "other_cache_guid");
  EXPECT_EQ(service_->GetTrackedGaiaId(), kTestGaiaId);
  const std::optional<ContainerId> mismatched_ephemeral_id =
      service_->CreateContainerPossiblyUnencryptedEphemeral();
  ASSERT_TRUE(mismatched_ephemeral_id.has_value());
  EXPECT_EQ(GetContainerAccessToken(*mismatched_ephemeral_id), std::nullopt);
  {
    base::test::TestFuture<UploadOutcome> upload_future;
    service_->UploadPageContext(*container_id, "entry_2", "payload",
                                upload_future.GetCallback());
    EXPECT_EQ(upload_future.Get(), UploadOutcome::kFailed);
    EXPECT_EQ(item_worker_->GetNumPendingCommits(), 0u);
  }

  // Stopping the container bridge clears `GetTrackedGaiaId()`.
  container_worker_.reset();
  service_->GetSyncControllerDelegateForContainer()->OnSyncStopping(
      syncer::CLEAR_METADATA);
  EXPECT_TRUE(service_->GetTrackedGaiaId().empty());
  fake_client_->set_passphrase_type(
      syncer::PassphraseType::kTrustedVaultPassphrase);
  EXPECT_EQ(service_->CreateContainer(), std::nullopt);
}

TEST_F(TabContextSyncServiceImplTest,
       ShouldNotCreateContainerWhenPassphraseIsNotTrustedVault) {
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !service_->GetTrackedGaiaId().empty(); }));

  fake_client_->set_passphrase_type(
      syncer::PassphraseType::kKeystorePassphrase);
  EXPECT_EQ(service_->CreateContainer(), std::nullopt);

  fake_client_->set_passphrase_type(std::nullopt);
  EXPECT_EQ(service_->CreateContainer(), std::nullopt);
}

TEST_F(TabContextSyncServiceImplTest,
       ShouldReturnNulloptWhenContainerNotFound) {
  EXPECT_EQ(
      GetContainerAccessToken(ContainerId(base::Uuid::GenerateRandomV4())),
      std::nullopt);
}

TEST_F(TabContextSyncServiceImplTest, ShouldReturnNulloptWhenFetcherFails) {
  fake_fetcher_->set_should_fail(true);

  // Wait for the store to finish loading so ModelReadyToSync is called.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !service_->GetTrackedGaiaId().empty(); }));

  std::optional<ContainerId> container_id = service_->CreateContainer();
  ASSERT_TRUE(container_id.has_value());

  EXPECT_EQ(GetContainerAccessToken(*container_id), std::nullopt);
}

TEST_F(TabContextSyncServiceImplTest,
       ShouldReturnAccessTokenWhenContainerExists) {
  // Wait for the store to finish loading so ModelReadyToSync is called.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !service_->GetTrackedGaiaId().empty(); }));

  std::optional<ContainerId> container_id = service_->CreateContainer();
  ASSERT_TRUE(container_id.has_value());

  std::optional<std::string> token_string =
      GetContainerAccessToken(*container_id);
  ASSERT_TRUE(token_string.has_value());

  sync_pb::TabContextContainerAccessToken token_proto;
  ASSERT_TRUE(token_proto.ParseFromString(*token_string));
  EXPECT_FALSE(token_proto.name().empty());
  EXPECT_TRUE(token_proto.has_expire_time());
  EXPECT_EQ(token_proto.expire_time().seconds(), 1234567890);

  // Verify payload fields and container key set can be decrypted from the
  // access token.
  const std::optional<sync_pb::TabContextContainerAccessToken::Payload>
      payload = fake_fetcher_->DecryptPayload(*token_string);
  ASSERT_TRUE(payload.has_value());
  EXPECT_EQ(payload->obfuscated_gaia_id(), kTestGaiaId.ToString());
  EXPECT_EQ(payload->container_id(), container_id->value().AsLowercaseString());
  EXPECT_THAT(fake_fetcher_->DecryptContainerKeySet(*token_string), NotNull());
}

TEST_F(TabContextSyncServiceImplTest,
       ShouldCompressAndEncryptPageContextOnUpload) {
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !service_->GetTrackedGaiaId().empty(); }));

  std::optional<ContainerId> container_id = service_->CreateContainer();
  ASSERT_TRUE(container_id.has_value());

  const std::string kPageContext =
      "Repeated text to test upload. Repeated text to test upload.";
  base::test::TestFuture<UploadOutcome> upload_future;
  service_->UploadPageContext(*container_id, "entry_1", kPageContext,
                              upload_future.GetCallback());

  const std::vector<const syncer::CommitRequestData*> commit_batch =
      item_worker_->WaitForPendingCommits();
  ASSERT_EQ(commit_batch.size(), 1u);
  EXPECT_FALSE(upload_future.IsReady());

  ASSERT_THAT(commit_batch[0]->entity, NotNull());

  const sync_pb::EncryptedTabContextItemSpecifics& item_specifics =
      commit_batch[0]->entity->specifics.encrypted_tab_context_item();
  EXPECT_EQ(item_specifics.container_id(),
            container_id->value().AsLowercaseString());
  EXPECT_EQ(item_specifics.item_id(), "entry_1");
  ASSERT_TRUE(item_specifics.has_encrypted_content());

  // Decrypt the uploaded payload using the container access token.
  std::optional<std::string> token_string =
      GetContainerAccessToken(*container_id);
  ASSERT_TRUE(token_string.has_value());

  std::optional<std::string> decrypted_bytes =
      fake_fetcher_->DecryptWithAccessToken(
          *token_string, item_specifics.encrypted_content(),
          base::StrCat(
              {item_specifics.container_id(), ":", item_specifics.item_id()}));
  ASSERT_TRUE(decrypted_bytes.has_value());

  sync_pb::TabContextItemContent item_content;
  ASSERT_TRUE(item_content.ParseFromString(*decrypted_bytes));
  EXPECT_FALSE(item_content.has_raw_data());
  ASSERT_TRUE(item_content.has_gzip_compressed_data());

  std::string uncompressed_page_context;
  ASSERT_TRUE(compression::GzipUncompress(item_content.gzip_compressed_data(),
                                          &uncompressed_page_context));
  EXPECT_EQ(uncompressed_page_context, kPageContext);

  item_worker_->AckOnePendingCommit();
  EXPECT_EQ(upload_future.Get(), UploadOutcome::kSucceeded);
}

TEST_F(TabContextSyncServiceImplTest,
       ShouldBindContainerAndItemIdInAssociatedData) {
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !service_->GetTrackedGaiaId().empty(); }));

  const std::optional<ContainerId> container_id = service_->CreateContainer();
  ASSERT_TRUE(container_id.has_value());

  base::test::TestFuture<UploadOutcome> upload_future;
  service_->UploadPageContext(*container_id, "entry_1", "page_context",
                              upload_future.GetCallback());

  const std::vector<const syncer::CommitRequestData*> commit_batch =
      item_worker_->WaitForPendingCommits();
  ASSERT_EQ(commit_batch.size(), 1u);
  const sync_pb::EncryptedTabContextItemSpecifics& item_specifics =
      commit_batch[0]->entity->specifics.encrypted_tab_context_item();

  const std::optional<std::string> token_string =
      GetContainerAccessToken(*container_id);
  ASSERT_TRUE(token_string.has_value());

  const std::string valid_aad =
      base::StrCat({container_id->value().AsLowercaseString(), ":entry_1"});
  EXPECT_TRUE(fake_fetcher_
                  ->DecryptWithAccessToken(*token_string,
                                           item_specifics.encrypted_content(),
                                           valid_aad)
                  .has_value());
  EXPECT_EQ(fake_fetcher_->DecryptWithAccessToken(
                *token_string, item_specifics.encrypted_content(), ""),
            std::nullopt);
  EXPECT_EQ(fake_fetcher_->DecryptWithAccessToken(
                *token_string, item_specifics.encrypted_content(),
                base::StrCat(
                    {container_id->value().AsLowercaseString(), ":entry_2"})),
            std::nullopt);
  EXPECT_EQ(
      fake_fetcher_->DecryptWithAccessToken(
          *token_string, item_specifics.encrypted_content(),
          base::StrCat({base::Uuid::GenerateRandomV4().AsLowercaseString(),
                        ":entry_1"})),
      std::nullopt);

  item_worker_->AckOnePendingCommit();
  EXPECT_EQ(upload_future.Get(), UploadOutcome::kSucceeded);
}

TEST_F(TabContextSyncServiceImplTest,
       ShouldFailUploadPageContextWhenContainerDoesNotExist) {
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !service_->GetTrackedGaiaId().empty(); }));

  base::test::TestFuture<UploadOutcome> upload_future;
  service_->UploadPageContext(ContainerId(base::Uuid::GenerateRandomV4()),
                              "entry_1", "page_context",
                              upload_future.GetCallback());
  EXPECT_FALSE(upload_future.IsReady());
  EXPECT_EQ(upload_future.Get(), UploadOutcome::kFailed);
  EXPECT_EQ(item_worker_->GetNumPendingCommits(), 0u);
}

TEST_F(TabContextSyncServiceImplTest,
       ShouldFailUploadPageContextAsynchronouslyOnInvalidInput) {
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !service_->GetTrackedGaiaId().empty(); }));

  const std::optional<ContainerId> container_id = service_->CreateContainer();
  ASSERT_TRUE(container_id.has_value());

  base::test::TestFuture<UploadOutcome> invalid_container_future;
  service_->UploadPageContext(ContainerId(), "entry_1", "page_context",
                              invalid_container_future.GetCallback());
  EXPECT_FALSE(invalid_container_future.IsReady());

  base::test::TestFuture<UploadOutcome> empty_entry_future;
  service_->UploadPageContext(*container_id, "", "page_context",
                              empty_entry_future.GetCallback());
  EXPECT_FALSE(empty_entry_future.IsReady());

  EXPECT_EQ(invalid_container_future.Get(), UploadOutcome::kFailed);
  EXPECT_EQ(empty_entry_future.Get(), UploadOutcome::kFailed);
  EXPECT_EQ(item_worker_->GetNumPendingCommits(), 0u);
}

TEST_F(TabContextSyncServiceImplTest,
       ShouldRetryUploadPageContextAfterTransientCommitError) {
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !service_->GetTrackedGaiaId().empty(); }));

  std::optional<ContainerId> container_id = service_->CreateContainer();
  ASSERT_TRUE(container_id.has_value());

  base::test::TestFuture<UploadOutcome> upload_future;
  service_->UploadPageContext(*container_id, "entry_1", "page_context",
                              upload_future.GetCallback());
  ASSERT_EQ(item_worker_->WaitForPendingCommits().size(), 1u);

  // Simulate a transient per-item commit error. The callback should remain
  // pending and the processor should be able to reload the item via
  // GetDataForCommit() on the next sync cycle.
  item_worker_->FailOneCommit();
  EXPECT_FALSE(upload_future.IsReady());

  item_worker_->NudgeForCommit();
  ASSERT_EQ(item_worker_->GetNumPendingCommits(), 1u);

  item_worker_->AckOnePendingCommit();
  EXPECT_EQ(upload_future.Get(), UploadOutcome::kSucceeded);
}

TEST_F(TabContextSyncServiceImplTest,
       ShouldFailUploadPageContextWhenCommitFails) {
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !service_->GetTrackedGaiaId().empty(); }));

  std::optional<ContainerId> container_id = service_->CreateContainer();
  ASSERT_TRUE(container_id.has_value());

  base::test::TestFuture<UploadOutcome> upload_future;
  service_->UploadPageContext(*container_id, "entry_1", "page_context",
                              upload_future.GetCallback());
  ASSERT_EQ(item_worker_->WaitForPendingCommits().size(), 1u);

  item_worker_->FailFullCommitRequest();
  EXPECT_EQ(upload_future.Get(), UploadOutcome::kFailed);
}

TEST_F(TabContextSyncServiceImplTest,
       ShouldCreateEphemeralContainerAndUploadPageContextWithoutTrustedVault) {
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !service_->GetTrackedGaiaId().empty(); }));
  fake_client_->set_passphrase_type(
      syncer::PassphraseType::kKeystorePassphrase);

  const std::optional<ContainerId> container_id =
      service_->CreateContainerPossiblyUnencryptedEphemeral();
  ASSERT_TRUE(container_id.has_value());

  // Verify the committed container specifics have `container_access_token` set
  // and `encryption_key` stripped.
  const std::vector<const syncer::CommitRequestData*> container_commit_batch =
      container_worker()->WaitForPendingCommits();
  ASSERT_EQ(container_commit_batch.size(), 1u);
  ASSERT_THAT(container_commit_batch[0]->entity, NotNull());
  const sync_pb::EncryptedTabContextContainerSpecifics container_specifics =
      container_commit_batch[0]
          ->entity->specifics.encrypted_tab_context_container();
  EXPECT_EQ(container_specifics.uuid(),
            container_id->value().AsLowercaseString());
  EXPECT_FALSE(container_specifics.has_encryption_key());
  ASSERT_TRUE(container_specifics.has_container_access_token());
  container_worker()->AckOnePendingCommit();

  // Because the creator device still holds the encryption key locally,
  // `GetContainerAccessToken()` mints a fresh token rather than returning the
  // potentially expired pre-minted token, and does not fall back to it if the
  // fetch fails.
  ASSERT_EQ(fake_fetcher_->requested_gaia_ids().size(), 1u);
  fake_fetcher_->set_should_fail(true);
  EXPECT_EQ(GetContainerAccessToken(*container_id), std::nullopt);
  EXPECT_EQ(fake_fetcher_->requested_gaia_ids().size(), 2u);

  fake_fetcher_->set_should_fail(false);
  const std::optional<std::string> token_string =
      GetContainerAccessToken(*container_id);
  ASSERT_TRUE(token_string.has_value());
  EXPECT_EQ(fake_fetcher_->requested_gaia_ids().size(), 3u);
  EXPECT_NE(*token_string, container_specifics.container_access_token());
  const std::optional<sync_pb::TabContextContainerAccessToken::Payload>
      payload = fake_fetcher_->DecryptPayload(*token_string);
  ASSERT_TRUE(payload.has_value());
  EXPECT_EQ(payload->obfuscated_gaia_id(), kTestGaiaId.ToString());
  EXPECT_EQ(payload->container_id(), container_id->value().AsLowercaseString());

  // `UploadPageContext()` encrypts with the locally stored key set and can be
  // decrypted using the container access token.
  const std::string kPageContext = "Ephemeral container page context payload.";
  base::test::TestFuture<UploadOutcome> upload_future;
  service_->UploadPageContext(*container_id, "entry_ephemeral", kPageContext,
                              upload_future.GetCallback());

  const std::vector<const syncer::CommitRequestData*> item_commit_batch =
      item_worker_->WaitForPendingCommits();
  ASSERT_EQ(item_commit_batch.size(), 1u);
  const sync_pb::EncryptedTabContextItemSpecifics& item_specifics =
      item_commit_batch[0]->entity->specifics.encrypted_tab_context_item();

  const std::optional<std::string> decrypted_bytes =
      fake_fetcher_->DecryptWithAccessToken(
          *token_string, item_specifics.encrypted_content(),
          base::StrCat(
              {item_specifics.container_id(), ":", item_specifics.item_id()}));
  ASSERT_TRUE(decrypted_bytes.has_value());

  sync_pb::TabContextItemContent item_content;
  ASSERT_TRUE(item_content.ParseFromString(*decrypted_bytes));
  std::string uncompressed_page_context;
  ASSERT_TRUE(compression::GzipUncompress(item_content.gzip_compressed_data(),
                                          &uncompressed_page_context));
  EXPECT_EQ(uncompressed_page_context, kPageContext);

  item_worker_->AckOnePendingCommit();
  EXPECT_EQ(upload_future.Get(), UploadOutcome::kSucceeded);
}

TEST_F(TabContextSyncServiceImplTest,
       ShouldReturnPreMintedTokenForRemoteEphemeralContainerWithoutKey) {
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !service_->GetTrackedGaiaId().empty(); }));

  const ContainerId remote_container_id(base::Uuid::GenerateRandomV4());
  constexpr char kPreMintedToken[] = "pre_minted_access_token";
  sync_pb::EntitySpecifics specifics;
  sync_pb::EncryptedTabContextContainerSpecifics* const container =
      specifics.mutable_encrypted_tab_context_container();
  container->set_uuid(remote_container_id.value().AsLowercaseString());
  container->set_container_access_token(kPreMintedToken);
  container_worker()->UpdateFromServer(
      syncer::ClientTagHash::FromUnhashed(
          syncer::ENCRYPTED_TAB_CONTEXT_CONTAINER, container->uuid()),
      specifics);

  fake_fetcher_->set_should_fail(true);
  EXPECT_EQ(GetContainerAccessToken(remote_container_id), kPreMintedToken);
  EXPECT_TRUE(fake_fetcher_->requested_gaia_ids().empty());
}

TEST_F(TabContextSyncServiceImplTest,
       ShouldQueueOperationsWhilePendingEphemeralContainerKeyFetchIsInFlight) {
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !service_->GetTrackedGaiaId().empty(); }));
  fake_client_->set_passphrase_type(
      syncer::PassphraseType::kKeystorePassphrase);
  fake_fetcher_->set_defer_callbacks(true);

  const std::optional<ContainerId> container_id =
      service_->CreateContainerPossiblyUnencryptedEphemeral();
  ASSERT_TRUE(container_id.has_value());

  // Queue both `UploadPageContext()` and `GetContainerAccessToken()` while the
  // initial ephemeral key fetch is still in flight.
  const std::string kPageContext = "Queued page context payload.";
  base::test::TestFuture<UploadOutcome> upload_future;
  service_->UploadPageContext(*container_id, "entry_queued", kPageContext,
                              upload_future.GetCallback());

  base::test::TestFuture<std::optional<std::string>> token_future;
  service_->GetContainerAccessToken(*container_id, token_future.GetCallback());

  // Wait for background compression/encryption to finish and enqueue the item
  // on `PendingEphemeralContainer` before completing the key fetch.
  task_environment_.RunUntilIdle();
  EXPECT_EQ(container_worker()->GetNumPendingCommits(), 0u);
  EXPECT_EQ(item_worker_->GetNumPendingCommits(), 0u);
  EXPECT_FALSE(token_future.IsReady());
  EXPECT_FALSE(upload_future.IsReady());

  // Complete the in-flight key fetch. Both the container and the queued item
  // should now be committed, and `token_future` should resolve.
  fake_fetcher_->RunDeferredCallbacks();

  const std::optional<std::string> token_string = token_future.Get();
  ASSERT_TRUE(token_string.has_value());

  ASSERT_EQ(container_worker()->WaitForPendingCommits().size(), 1u);
  container_worker()->AckOnePendingCommit();

  const std::vector<const syncer::CommitRequestData*> item_commit_batch =
      item_worker_->WaitForPendingCommits();
  ASSERT_EQ(item_commit_batch.size(), 1u);
  const sync_pb::EncryptedTabContextItemSpecifics& item_specifics =
      item_commit_batch[0]->entity->specifics.encrypted_tab_context_item();
  EXPECT_TRUE(fake_fetcher_
                  ->DecryptWithAccessToken(
                      *token_string, item_specifics.encrypted_content(),
                      base::StrCat({item_specifics.container_id(), ":",
                                    item_specifics.item_id()}))
                  .has_value());

  item_worker_->AckOnePendingCommit();
  EXPECT_EQ(upload_future.Get(), UploadOutcome::kSucceeded);
}

TEST_F(TabContextSyncServiceImplTest,
       ShouldDelegateToCreateContainerWhenPassphraseIsTrustedVault) {
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !service_->GetTrackedGaiaId().empty(); }));
  fake_client_->set_passphrase_type(
      syncer::PassphraseType::kTrustedVaultPassphrase);

  const std::optional<ContainerId> container_id =
      service_->CreateContainerPossiblyUnencryptedEphemeral();
  ASSERT_TRUE(container_id.has_value());

  const std::vector<const syncer::CommitRequestData*> container_commit_batch =
      container_worker()->WaitForPendingCommits();
  ASSERT_EQ(container_commit_batch.size(), 1u);
  ASSERT_THAT(container_commit_batch[0]->entity, NotNull());

  const sync_pb::EncryptedTabContextContainerSpecifics& container_specifics =
      container_commit_batch[0]
          ->entity->specifics.encrypted_tab_context_container();
  EXPECT_EQ(container_specifics.uuid(),
            container_id->value().AsLowercaseString());
  EXPECT_TRUE(container_specifics.has_encryption_key());
  EXPECT_FALSE(container_specifics.has_container_access_token());
}

TEST_F(
    TabContextSyncServiceImplTest,
    ShouldNotCreateContainerPossiblyUnencryptedEphemeralWhenPassphraseUnknown) {
  fake_client_->set_passphrase_type(std::nullopt);
  EXPECT_EQ(service_->CreateContainerPossiblyUnencryptedEphemeral(),
            std::nullopt);
}

TEST_F(TabContextSyncServiceImplTest,
       ShouldFailPendingEphemeralContainerWhenAccountSwitchesDuringFetch) {
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !service_->GetTrackedGaiaId().empty(); }));
  fake_client_->set_passphrase_type(
      syncer::PassphraseType::kKeystorePassphrase);
  fake_fetcher_->set_defer_callbacks(true);

  const std::optional<ContainerId> container_id =
      service_->CreateContainerPossiblyUnencryptedEphemeral();
  ASSERT_TRUE(container_id.has_value());
  EXPECT_THAT(fake_fetcher_->requested_gaia_ids(), ElementsAre(kTestGaiaId));

  base::test::TestFuture<UploadOutcome> upload_future;
  service_->UploadPageContext(*container_id, "entry_queued", "payload",
                              upload_future.GetCallback());

  base::test::TestFuture<std::optional<std::string>> token_future;
  service_->GetContainerAccessToken(*container_id, token_future.GetCallback());

  // Wait for background compression/encryption to enqueue the item on
  // `PendingEphemeralContainer` before switching accounts.
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(upload_future.IsReady());
  EXPECT_FALSE(token_future.IsReady());

  // Switching accounts makes the stale pending container invisible to lookups
  // under the new account immediately, and completing the stale fetch fails
  // queued operations without persisting the container or committing items.
  SwitchAccount(kOtherGaiaId, "other_cache_guid");
  ASSERT_EQ(service_->GetTrackedGaiaId(), kOtherGaiaId);
  EXPECT_EQ(GetContainerAccessToken(*container_id), std::nullopt);
  {
    base::test::TestFuture<UploadOutcome> other_account_upload_future;
    service_->UploadPageContext(*container_id, "entry_other", "payload",
                                other_account_upload_future.GetCallback());
    EXPECT_EQ(other_account_upload_future.Get(), UploadOutcome::kFailed);
  }

  fake_fetcher_->RunDeferredCallbacks();
  EXPECT_EQ(upload_future.Get(), UploadOutcome::kFailed);
  EXPECT_EQ(token_future.Get(), std::nullopt);
  EXPECT_EQ(container_worker()->GetNumPendingCommits(), 0u);
  EXPECT_EQ(item_worker_->GetNumPendingCommits(), 0u);
  EXPECT_EQ(GetContainerAccessToken(*container_id), std::nullopt);
}

TEST_F(TabContextSyncServiceImplTest,
       ShouldFailUploadPageContextWhenAccountSwitchesDuringEncryption) {
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !service_->GetTrackedGaiaId().empty(); }));

  const std::optional<ContainerId> container_id = service_->CreateContainer();
  ASSERT_TRUE(container_id.has_value());

  base::test::TestFuture<UploadOutcome> upload_future;
  service_->UploadPageContext(*container_id, "entry_1", "payload",
                              upload_future.GetCallback());
  EXPECT_FALSE(upload_future.IsReady());

  // Switch accounts before the background compression/encryption reply runs.
  SwitchAccount(kOtherGaiaId, "other_cache_guid");
  ASSERT_EQ(service_->GetTrackedGaiaId(), kOtherGaiaId);

  EXPECT_EQ(upload_future.Get(), UploadOutcome::kFailed);
  EXPECT_EQ(item_worker_->GetNumPendingCommits(), 0u);
}

TEST_F(TabContextSyncServiceImplTest,
       ShouldFailGetContainerAccessTokenWhenAccountSwitchesDuringFetch) {
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !service_->GetTrackedGaiaId().empty(); }));

  const std::optional<ContainerId> container_id = service_->CreateContainer();
  ASSERT_TRUE(container_id.has_value());

  fake_fetcher_->set_defer_callbacks(true);
  base::test::TestFuture<std::optional<std::string>> token_future;
  service_->GetContainerAccessToken(*container_id, token_future.GetCallback());
  EXPECT_THAT(fake_fetcher_->requested_gaia_ids(), ElementsAre(kTestGaiaId));
  EXPECT_FALSE(token_future.IsReady());

  SwitchAccount(kOtherGaiaId, "other_cache_guid");
  ASSERT_EQ(service_->GetTrackedGaiaId(), kOtherGaiaId);

  fake_fetcher_->RunDeferredCallbacks();
  EXPECT_EQ(token_future.Get(), std::nullopt);
}

TEST_F(TabContextSyncServiceImplTest,
       ShouldCreateContainerAndUploadTestItemFromCommandLineSwitch) {
  const std::string kTestPayload = "Command line test upload payload.";
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      kSyncTabContextTestUploadSwitch, kTestPayload);

  ResetServiceAndStartSync();

  const std::vector<const syncer::CommitRequestData*> container_commit_batch =
      container_worker()->WaitForPendingCommits();
  ASSERT_EQ(container_commit_batch.size(), 1u);
  ASSERT_THAT(container_commit_batch[0]->entity, NotNull());
  const sync_pb::EncryptedTabContextContainerSpecifics& container_specifics =
      container_commit_batch[0]
          ->entity->specifics.encrypted_tab_context_container();
  const ContainerId container_id(
      base::Uuid::ParseLowercase(container_specifics.uuid()));
  ASSERT_TRUE(container_id.value().is_valid());

  const std::vector<const syncer::CommitRequestData*> item_commit_batch =
      item_worker_->WaitForPendingCommits();
  ASSERT_EQ(item_commit_batch.size(), 1u);
  ASSERT_THAT(item_commit_batch[0]->entity, NotNull());
  const sync_pb::EncryptedTabContextItemSpecifics& item_specifics =
      item_commit_batch[0]->entity->specifics.encrypted_tab_context_item();
  EXPECT_EQ(item_specifics.container_id(), container_specifics.uuid());
  EXPECT_EQ(item_specifics.item_id(), "test_entry");

  const std::optional<std::string> token_string =
      GetContainerAccessToken(container_id);
  ASSERT_TRUE(token_string.has_value());
  const std::optional<std::string> decrypted_bytes =
      fake_fetcher_->DecryptWithAccessToken(
          *token_string, item_specifics.encrypted_content(),
          base::StrCat(
              {item_specifics.container_id(), ":", item_specifics.item_id()}));
  ASSERT_TRUE(decrypted_bytes.has_value());

  sync_pb::TabContextItemContent item_content;
  ASSERT_TRUE(item_content.ParseFromString(*decrypted_bytes));
  std::string uncompressed_page_context;
  ASSERT_TRUE(compression::GzipUncompress(item_content.gzip_compressed_data(),
                                          &uncompressed_page_context));
  EXPECT_EQ(uncompressed_page_context, kTestPayload);

  container_worker()->AckOnePendingCommit();
  item_worker_->AckOnePendingCommit();
}

TEST_F(TabContextSyncServiceImplTest,
       ShouldCreateContainerAndUploadTestItemFromFileViaCommandLineSwitch) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  const base::FilePath payload_file =
      temp_dir.GetPath().AppendASCII("test.txt");
  const std::string kFilePayload = "File-based test upload payload.";
  ASSERT_TRUE(base::WriteFile(payload_file, kFilePayload));

  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      kSyncTabContextTestUploadSwitch, "file:" + payload_file.AsUTF8Unsafe());

  ResetServiceAndStartSync();

  const std::vector<const syncer::CommitRequestData*> container_commit_batch =
      container_worker()->WaitForPendingCommits();
  ASSERT_EQ(container_commit_batch.size(), 1u);
  const sync_pb::EncryptedTabContextContainerSpecifics& container_specifics =
      container_commit_batch[0]
          ->entity->specifics.encrypted_tab_context_container();
  const ContainerId container_id(
      base::Uuid::ParseLowercase(container_specifics.uuid()));
  ASSERT_TRUE(container_id.value().is_valid());

  const std::vector<const syncer::CommitRequestData*> item_commit_batch =
      item_worker_->WaitForPendingCommits();
  ASSERT_EQ(item_commit_batch.size(), 1u);
  const sync_pb::EncryptedTabContextItemSpecifics& item_specifics =
      item_commit_batch[0]->entity->specifics.encrypted_tab_context_item();
  EXPECT_EQ(item_specifics.container_id(), container_specifics.uuid());
  EXPECT_EQ(item_specifics.item_id(), "test_entry");

  const std::optional<std::string> token_string =
      GetContainerAccessToken(container_id);
  ASSERT_TRUE(token_string.has_value());
  const std::optional<std::string> decrypted_bytes =
      fake_fetcher_->DecryptWithAccessToken(
          *token_string, item_specifics.encrypted_content(),
          base::StrCat(
              {item_specifics.container_id(), ":", item_specifics.item_id()}));
  ASSERT_TRUE(decrypted_bytes.has_value());

  sync_pb::TabContextItemContent item_content;
  ASSERT_TRUE(item_content.ParseFromString(*decrypted_bytes));
  std::string uncompressed_page_context;
  ASSERT_TRUE(compression::GzipUncompress(item_content.gzip_compressed_data(),
                                          &uncompressed_page_context));
  EXPECT_EQ(uncompressed_page_context, kFilePayload);

  container_worker()->AckOnePendingCommit();
  item_worker_->AckOnePendingCommit();
}

}  // namespace
}  // namespace sync_tab_context
