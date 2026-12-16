// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/sync/engine/commit_contribution_impl.h"

#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/functional/callback_helpers.h"
#include "base/test/mock_callback.h"
#include "base/test/protobuf_matchers.h"
#include "base/time/time.h"
#include "components/sync/base/attachment_id.h"
#include "components/sync/base/client_tag_hash.h"
#include "components/sync/base/collaboration_id.h"
#include "components/sync/base/data_type.h"
#include "components/sync/base/unique_position.h"
#include "components/sync/engine/cycle/status_controller.h"
#include "components/sync/engine/syncer_error.h"
#include "components/sync/protocol/attachment.pb.h"
#include "components/sync/protocol/attachment_metadata.h"
#include "components/sync/protocol/collaboration_metadata.h"
#include "components/sync/protocol/data_type_progress_marker.pb.h"
#include "components/sync/protocol/entity_data.h"
#include "components/sync/protocol/entity_specifics.pb.h"
#include "components/sync/protocol/sharing_message_specifics.pb.h"
#include "components/sync/protocol/sync.pb.h"
#include "components/sync/protocol/sync_entity.pb.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace syncer {

namespace {

using base::test::EqualsProto;
using sync_pb::CommitResponse;
using sync_pb::EntitySpecifics;
using sync_pb::SharingMessageCommitError;
using sync_pb::SyncEntity;
using testing::IsEmpty;
using testing::Not;
using testing::Optional;
using testing::SizeIs;

constexpr char kValue[] = "value";
constexpr char kURL[] = "url";
constexpr char kTitle[] = "title";

EntitySpecifics GeneratePreferenceSpecifics(const ClientTagHash& tag,
                                            const std::string& value) {
  EntitySpecifics specifics;
  specifics.mutable_preference()->set_name(tag.value());
  specifics.mutable_preference()->set_value(value);
  return specifics;
}

EntitySpecifics GenerateBookmarkSpecifics(const std::string& url,
                                          const std::string& title) {
  EntitySpecifics specifics;
  specifics.mutable_bookmark()->set_legacy_canonicalized_title(title);
  if (url.empty()) {
    specifics.mutable_bookmark()->set_type(sync_pb::BookmarkSpecifics::FOLDER);
  } else {
    specifics.mutable_bookmark()->set_type(sync_pb::BookmarkSpecifics::URL);
    specifics.mutable_bookmark()->set_url(url);
  }
  *specifics.mutable_bookmark()->mutable_unique_position() =
      syncer::UniquePosition::FromInt64(10,
                                        syncer::UniquePosition::RandomSuffix())
          .ToProto();
  return specifics;
}

std::unique_ptr<CommitRequestData> CreateCommitRequestData(
    std::unique_ptr<EntityData> data,
    int64_t base_version = 123) {
  auto request_data = std::make_unique<CommitRequestData>();
  request_data->sequence_number = 2;
  request_data->base_version = base_version;
  request_data->entity = std::move(data);
  return request_data;
}

// Creates a preference `CommitRequestData` with the given `client_tag_hash`
// and `base_version`.
std::unique_ptr<CommitRequestData> CreatePreferenceCommitRequest(
    const ClientTagHash& client_tag_hash,
    int64_t base_version) {
  auto data = std::make_unique<EntityData>();
  data->client_tag_hash = client_tag_hash;
  data->specifics = GeneratePreferenceSpecifics(client_tag_hash, kValue);
  data->creation_time = base::Time::Now();
  data->modification_time = data->creation_time;
  data->name = "Name:";
  return CreateCommitRequestData(std::move(data), base_version);
}

// Creates a `CommitResponse_EntryResponse` with the given `id`, optional
// `response_type`, and optional `version`.
sync_pb::CommitResponse_EntryResponse CreateCommitEntryResponse(
    std::string_view id,
    std::optional<CommitResponse::ResponseType> response_type,
    std::optional<int64_t> version = std::nullopt) {
  sync_pb::CommitResponse_EntryResponse entry;
  if (response_type.has_value()) {
    entry.set_response_type(*response_type);
  }
  entry.set_id_string(id);
  if (version.has_value()) {
    entry.set_version(*version);
  }
  return entry;
}

// Creates a `CommitContributionImpl` and populates an outgoing commit message
// so it is ready to process a server response.
std::unique_ptr<CommitContributionImpl> CreatePreparedContribution(
    DataType type,
    CommitRequestDataList requests_data,
    base::OnceCallback<void(const CommitResponseDataList&,
                            const FailedCommitResponseDataList&)>
        on_commit_response_callback,
    base::OnceCallback<void(SyncCommitError)> on_full_commit_failure_callback =
        base::NullCallback()) {
  auto contribution = std::make_unique<CommitContributionImpl>(
      type, sync_pb::DataTypeContext(), std::move(requests_data),
      std::move(on_commit_response_callback),
      std::move(on_full_commit_failure_callback),
      PassphraseType::kKeystorePassphrase, /*has_more_local_changes=*/false);
  sync_pb::ClientToServerMessage msg;
  contribution->AddToCommitMessage(&msg);
  return contribution;
}

// Prepares a single-entry `CommitContributionImpl` and processes a
// single-entry `ClientToServerResponse`.
SyncerError ProcessSingleEntryCommitResponse(
    DataType type,
    std::unique_ptr<EntityData> entity_data,
    int64_t base_version,
    std::optional<CommitResponse::ResponseType> response_type,
    std::optional<int64_t> response_version,
    StatusController* status,
    base::OnceCallback<void(const CommitResponseDataList&,
                            const FailedCommitResponseDataList&)>
        on_commit_response_callback,
    base::OnceCallback<void(SyncCommitError)> on_full_commit_failure_callback =
        base::NullCallback()) {
  CommitRequestDataList requests_data;
  requests_data.push_back(
      CreateCommitRequestData(std::move(entity_data), base_version));
  std::unique_ptr<CommitContributionImpl> contribution =
      CreatePreparedContribution(type, std::move(requests_data),
                                 std::move(on_commit_response_callback),
                                 std::move(on_full_commit_failure_callback));

  sync_pb::ClientToServerResponse response;
  *response.mutable_commit()->add_entryresponse() =
      CreateCommitEntryResponse("server_id", response_type, response_version);
  return contribution->ProcessCommitResponse(response, status);
}

}  // namespace

class CommitContributionImplTest : public testing::Test {
 public:
  CommitContributionImplTest() = default;

  const ClientTagHash& tag() const { return tag_; }

  std::unique_ptr<EntityData> CreateDefaultPreferenceEntityData() {
    auto data = std::make_unique<syncer::EntityData>();

    data->client_tag_hash = tag();
    data->specifics = GeneratePreferenceSpecifics(tag(), kValue);
    data->creation_time = base::Time::Now();
    data->modification_time = data->creation_time;
    data->name = "Name:";

    return data;
  }

  std::unique_ptr<EntityData> CreateDefaultNigoriEntityData() const {
    auto data = std::make_unique<EntityData>();
    data->client_tag_hash = tag();
    data->specifics.mutable_nigori();
    data->creation_time = base::Time::Now();
    data->modification_time = data->creation_time;
    data->name = "Encryption Keys";
    return data;
  }

 private:
  const ClientTagHash tag_{ClientTagHash::FromHashed("tag")};
};

TEST_F(CommitContributionImplTest, PopulateCommitProtoDefault) {
  const int64_t kBaseVersion = 7;
  base::Time creation_time = base::Time::UnixEpoch() + base::Days(1);
  base::Time modification_time = creation_time + base::Seconds(1);

  std::unique_ptr<EntityData> data = CreateDefaultPreferenceEntityData();
  data->creation_time = creation_time;
  data->modification_time = modification_time;

  CommitRequestData request_data;
  request_data.sequence_number = 2;
  request_data.base_version = kBaseVersion;
  request_data.entity = std::move(data);

  SyncEntity entity;
  CommitContributionImpl::PopulateCommitProto(PREFERENCES, request_data,
                                              &entity);

  // Exhaustively verify the populated SyncEntity.
  EXPECT_TRUE(entity.id_string().empty());
  EXPECT_EQ(7, entity.version());
  EXPECT_EQ(modification_time.InMillisecondsFSinceUnixEpoch(), entity.mtime());
  EXPECT_EQ(creation_time.InMillisecondsFSinceUnixEpoch(), entity.ctime());
  EXPECT_FALSE(entity.name().empty());
  EXPECT_FALSE(entity.client_tag_hash().empty());
  EXPECT_EQ(tag().value(), entity.specifics().preference().name());
  EXPECT_FALSE(entity.deleted());
  EXPECT_EQ(kValue, entity.specifics().preference().value());
  EXPECT_TRUE(entity.parent_id_string().empty());
  EXPECT_FALSE(entity.unique_position().has_custom_compressed_v1());
}

TEST_F(CommitContributionImplTest, PopulateCommitProtoTombstone) {
  const int64_t kBaseVersion = 7;
  base::Time creation_time = base::Time::UnixEpoch() + base::Days(1);
  base::Time modification_time = creation_time + base::Seconds(1);

  std::unique_ptr<EntityData> data = CreateDefaultPreferenceEntityData();
  data->creation_time = creation_time;
  data->modification_time = modification_time;
  data->specifics.Clear();

  // Empty specifics means this is a deletion aka tombstone.
  ASSERT_TRUE(data->is_deleted());

  CommitRequestData request_data;
  request_data.sequence_number = 2;
  request_data.base_version = kBaseVersion;
  request_data.entity = std::move(data);

  SyncEntity entity;
  CommitContributionImpl::PopulateCommitProto(PREFERENCES, request_data,
                                              &entity);

  // Exhaustively verify the populated SyncEntity.
  // It's a deletion!
  EXPECT_TRUE(entity.deleted());
  // Some "standard" fields are the same as for non-tombstone commits.
  EXPECT_TRUE(entity.id_string().empty());
  EXPECT_EQ(7, entity.version());
  EXPECT_FALSE(entity.client_tag_hash().empty());
  EXPECT_TRUE(entity.parent_id_string().empty());
  EXPECT_FALSE(entity.unique_position().has_custom_compressed_v1());
  // The specifics field should be empty.
  // Note: AdjustCommitProto() would ensure that the appropriate specifics is
  // set (`has_preference()` is true), but this test doesn't execute that code.
  EXPECT_EQ(0u, entity.specifics().ByteSizeLong());
  // For deletions, mtime should still be set, but ctime shouldn't.
  EXPECT_EQ(modification_time.InMillisecondsFSinceUnixEpoch(), entity.mtime());
  EXPECT_FALSE(entity.has_ctime());
  // The entity name is still passed on, if it was set in the input EntityData
  // (which it is in this test, even though in practice it isn't).
  EXPECT_FALSE(entity.name().empty());
}

TEST_F(CommitContributionImplTest, PopulateCommitProtoBookmark) {
  const int64_t kBaseVersion = 7;
  base::Time creation_time = base::Time::UnixEpoch() + base::Days(1);
  base::Time modification_time = creation_time + base::Seconds(1);

  auto data = std::make_unique<syncer::EntityData>();

  data->id = "bookmark";
  data->specifics = GenerateBookmarkSpecifics(kURL, kTitle);

  // These fields are not really used for much, but we set them anyway
  // to make this item look more realistic.
  data->creation_time = creation_time;
  data->modification_time = modification_time;
  data->name = "Name:";
  data->legacy_parent_id = "ParentOf:";

  CommitRequestData request_data;
  request_data.sequence_number = 2;
  request_data.base_version = kBaseVersion;
  request_data.deprecated_bookmark_folder = false;
  request_data.deprecated_bookmark_unique_position =
      UniquePosition::FromProto(data->specifics.bookmark().unique_position());
  request_data.entity = std::move(data);

  SyncEntity entity;
  CommitContributionImpl::PopulateCommitProto(BOOKMARKS, request_data, &entity);

  // Exhaustively verify the populated SyncEntity.
  EXPECT_FALSE(entity.id_string().empty());
  EXPECT_EQ(7, entity.version());
  EXPECT_EQ(modification_time.InMillisecondsFSinceUnixEpoch(), entity.mtime());
  EXPECT_EQ(creation_time.InMillisecondsFSinceUnixEpoch(), entity.ctime());
  EXPECT_FALSE(entity.name().empty());
  EXPECT_TRUE(entity.client_tag_hash().empty());
  EXPECT_EQ(kURL, entity.specifics().bookmark().url());
  EXPECT_FALSE(entity.deleted());
  EXPECT_EQ(kTitle, entity.specifics().bookmark().legacy_canonicalized_title());
  EXPECT_FALSE(entity.folder());
  EXPECT_FALSE(entity.parent_id_string().empty());
  EXPECT_TRUE(entity.unique_position().has_custom_compressed_v1());
}

TEST_F(CommitContributionImplTest, PopulateCommitProtoBookmarkFolder) {
  const int64_t kBaseVersion = 7;
  base::Time creation_time = base::Time::UnixEpoch() + base::Days(1);
  base::Time modification_time = creation_time + base::Seconds(1);

  auto data = std::make_unique<syncer::EntityData>();

  data->id = "bookmark";
  data->specifics = GenerateBookmarkSpecifics(/*url=*/"", kTitle);

  // These fields are not really used for much, but we set them anyway
  // to make this item look more realistic.
  data->creation_time = creation_time;
  data->modification_time = modification_time;
  data->name = "Name:";
  data->legacy_parent_id = "ParentOf:";

  CommitRequestData request_data;
  request_data.sequence_number = 2;
  request_data.base_version = kBaseVersion;
  request_data.deprecated_bookmark_folder = true;
  request_data.deprecated_bookmark_unique_position =
      UniquePosition::FromProto(data->specifics.bookmark().unique_position());
  request_data.entity = std::move(data);

  SyncEntity entity;
  CommitContributionImpl::PopulateCommitProto(BOOKMARKS, request_data, &entity);

  // Exhaustively verify the populated SyncEntity.
  EXPECT_FALSE(entity.id_string().empty());
  EXPECT_EQ(7, entity.version());
  EXPECT_EQ(modification_time.InMillisecondsFSinceUnixEpoch(), entity.mtime());
  EXPECT_EQ(creation_time.InMillisecondsFSinceUnixEpoch(), entity.ctime());
  EXPECT_FALSE(entity.name().empty());
  EXPECT_TRUE(entity.client_tag_hash().empty());
  EXPECT_FALSE(entity.specifics().bookmark().has_url());
  EXPECT_FALSE(entity.deleted());
  EXPECT_EQ(kTitle, entity.specifics().bookmark().legacy_canonicalized_title());
  EXPECT_TRUE(entity.folder());
  EXPECT_FALSE(entity.parent_id_string().empty());
  EXPECT_TRUE(entity.unique_position().has_custom_compressed_v1());
}

TEST_F(CommitContributionImplTest, ShouldPropagateFailedItemsOnCommitResponse) {
  auto data = std::make_unique<syncer::EntityData>();
  data->client_tag_hash = ClientTagHash::FromHashed("hash");
  auto request_data = std::make_unique<CommitRequestData>();
  request_data->entity = std::move(data);
  CommitRequestDataList requests_data;
  requests_data.push_back(std::move(request_data));

  FailedCommitResponseDataList actual_error_response_list;

  auto on_commit_response_callback = base::BindOnce(
      [](FailedCommitResponseDataList* actual_error_response_list,
         const CommitResponseDataList& committed_response_list,
         const FailedCommitResponseDataList& error_response_list) {
        // We put expectations outside of the callback, so that they fail if
        // callback is not ran.
        *actual_error_response_list = error_response_list;
      },
      &actual_error_response_list);

  CommitContributionImpl contribution(
      PASSWORDS, sync_pb::DataTypeContext(), std::move(requests_data),
      std::move(on_commit_response_callback),
      /*on_full_commit_failure_callback=*/base::NullCallback(),
      PassphraseType::kCustomPassphrase, /*has_more_local_changes=*/false);

  sync_pb::ClientToServerMessage msg;
  contribution.AddToCommitMessage(&msg);

  sync_pb::ClientToServerResponse response;
  sync_pb::CommitResponse* commit_response = response.mutable_commit();

  {
    sync_pb::CommitResponse_EntryResponse* entry =
        commit_response->add_entryresponse();
    entry->set_response_type(CommitResponse::TRANSIENT_ERROR);
    SharingMessageCommitError* sharing_message_error =
        entry->mutable_datatype_specific_error()
            ->mutable_sharing_message_error();
    sharing_message_error->set_error_code(
        SharingMessageCommitError::INVALID_ARGUMENT);
  }

  StatusController status;
  contribution.ProcessCommitResponse(response, &status);

  ASSERT_EQ(1u, actual_error_response_list.size());
  FailedCommitResponseData failed_item = actual_error_response_list[0];
  EXPECT_EQ(ClientTagHash::FromHashed("hash"), failed_item.client_tag_hash);
  EXPECT_EQ(CommitResponse::TRANSIENT_ERROR, failed_item.response_type);
  EXPECT_EQ(
      SharingMessageCommitError::INVALID_ARGUMENT,
      failed_item.datatype_specific_error.sharing_message_error().error_code());
}

TEST_F(CommitContributionImplTest, ShouldPropagateFullCommitFailure) {
  base::MockOnceCallback<void(SyncCommitError commit_error)>
      on_commit_failure_callback;
  EXPECT_CALL(on_commit_failure_callback, Run(SyncCommitError::kNetworkError));

  CommitContributionImpl contribution(
      BOOKMARKS, sync_pb::DataTypeContext(), CommitRequestDataList(),
      /*on_commit_response_callback=*/base::NullCallback(),
      on_commit_failure_callback.Get(), PassphraseType::kKeystorePassphrase,
      /*has_more_local_changes=*/false);

  contribution.ProcessCommitFailure(SyncCommitError::kNetworkError);
}

TEST_F(CommitContributionImplTest, ShouldPopulateIdStringForCommitOnlyTypes) {
  // Create non-empty commit-only entity.
  auto data = std::make_unique<syncer::EntityData>();
  data->client_tag_hash = ClientTagHash::FromHashed("hash");
  data->specifics.mutable_sharing_message()->set_message_id("message_id");
  auto request_data = std::make_unique<CommitRequestData>();
  request_data->entity = std::move(data);
  request_data->base_version = kUncommittedVersion;
  CommitRequestDataList requests_data;
  requests_data.push_back(std::move(request_data));

  CommitContributionImpl contribution(
      SHARING_MESSAGE, sync_pb::DataTypeContext(), std::move(requests_data),
      /*on_commit_response_callback=*/base::NullCallback(),
      /*on_full_commit_failure_callback=*/base::NullCallback(),
      PassphraseType::kKeystorePassphrase, /*has_more_local_changes=*/false);
  sync_pb::ClientToServerMessage msg;
  contribution.AddToCommitMessage(&msg);

  ASSERT_THAT(msg.commit().entries(), SizeIs(1));
  EXPECT_THAT(msg.commit().entries(0).id_string(), Not(IsEmpty()));
}

TEST_F(CommitContributionImplTest, ShouldPopulateCollaborationId) {
  std::unique_ptr<EntityData> data = CreateDefaultPreferenceEntityData();
  data->collaboration_metadata = CollaborationMetadata::ForLocalChange(
      /*changed_by=*/GaiaId(), CollaborationId("collaboration"));

  CommitRequestData request_data;
  request_data.sequence_number = 2;
  request_data.base_version = 123;
  request_data.entity = std::move(data);

  SyncEntity entity;
  CommitContributionImpl::PopulateCommitProto(PREFERENCES, request_data,
                                              &entity);

  EXPECT_EQ(entity.collaboration().collaboration_id(), "collaboration");
}

// Verifies that `PopulateCommitProto` copies `EntityData::attachment_metadata`
// into `SyncEntity::attachment` for non-deleted entities.
TEST_F(CommitContributionImplTest, ShouldPopulateAttachment) {
  std::unique_ptr<EntityData> data = CreateDefaultPreferenceEntityData();
  const AttachmentMetadata attachment_metadata =
      AttachmentMetadata::ForNew("temp_blob_id_123");
  data->attachment_metadata = attachment_metadata;

  SyncEntity entity;
  CommitContributionImpl::PopulateCommitProto(
      PREFERENCES, *CreateCommitRequestData(std::move(data)), &entity);

  EXPECT_TRUE(entity.has_attachment());
  EXPECT_THAT(entity.attachment(), EqualsProto(attachment_metadata.ToProto()));
}

// Verifies that `PopulateCommitProto` copies an existing attachment's
// `attachment_id` into `SyncEntity::attachment`.
TEST_F(CommitContributionImplTest, ShouldPopulateExistingAttachmentId) {
  std::unique_ptr<EntityData> data = CreateDefaultPreferenceEntityData();
  sync_pb::Attachment attachment_proto;
  attachment_proto.set_attachment_id("attachment_id_123");
  const std::optional<AttachmentMetadata> attachment_metadata =
      AttachmentMetadata::FromProto(attachment_proto);
  ASSERT_TRUE(attachment_metadata.has_value());
  data->attachment_metadata = attachment_metadata;

  SyncEntity entity;
  CommitContributionImpl::PopulateCommitProto(
      PREFERENCES, *CreateCommitRequestData(std::move(data)), &entity);

  EXPECT_TRUE(entity.has_attachment());
  EXPECT_THAT(entity.attachment(), EqualsProto(attachment_proto));
}

// Verifies that `PopulateCommitProto` leaves `SyncEntity::attachment` unset
// when `EntityData::attachment_metadata` is `std::nullopt`.
TEST_F(CommitContributionImplTest, ShouldNotPopulateAttachmentWhenUnset) {
  SyncEntity entity;
  CommitContributionImpl::PopulateCommitProto(
      PREFERENCES,
      *CreateCommitRequestData(CreateDefaultPreferenceEntityData()), &entity);

  EXPECT_FALSE(entity.has_attachment());
}

// Verifies that `PopulateCommitProto` does not populate
// `SyncEntity::attachment` for tombstones even if
// `EntityData::attachment_metadata` is present.
TEST_F(CommitContributionImplTest, ShouldNotPopulateAttachmentForTombstone) {
  std::unique_ptr<EntityData> data = CreateDefaultPreferenceEntityData();
  data->specifics.Clear();
  ASSERT_TRUE(data->is_deleted());
  data->attachment_metadata = AttachmentMetadata::ForNew("temp_blob_id_123");

  SyncEntity entity;
  CommitContributionImpl::PopulateCommitProto(
      PREFERENCES, *CreateCommitRequestData(std::move(data)), &entity);

  EXPECT_TRUE(entity.deleted());
  EXPECT_FALSE(entity.has_attachment());
}

// Verifies that `ProcessCommitResponse` propagates `attachment_id` from
// `EntryResponse` into `CommitResponseData::attachment_id`.
TEST_F(CommitContributionImplTest,
       ShouldPropagateAttachmentIdOnCommitResponse) {
  CommitRequestDataList requests_data;
  requests_data.push_back(
      CreateCommitRequestData(CreateDefaultPreferenceEntityData()));

  CommitResponseDataList committed_response_list;
  CommitContributionImpl contribution(
      PREFERENCES, sync_pb::DataTypeContext(), std::move(requests_data),
      base::BindOnce(
          [](CommitResponseDataList* out_committed,
             const CommitResponseDataList& committed,
             const FailedCommitResponseDataList& error_response_list) {
            *out_committed = committed;
          },
          &committed_response_list),
      /*on_full_commit_failure_callback=*/base::NullCallback(),
      PassphraseType::kKeystorePassphrase, /*has_more_local_changes=*/false);

  sync_pb::ClientToServerMessage msg;
  contribution.AddToCommitMessage(&msg);

  sync_pb::ClientToServerResponse response;
  sync_pb::CommitResponse_EntryResponse* entry =
      response.mutable_commit()->add_entryresponse();
  entry->set_response_type(CommitResponse::SUCCESS);
  entry->set_id_string("server_id");
  entry->set_version(124);
  entry->set_attachment_id("attachment_id_123");

  StatusController status;
  contribution.ProcessCommitResponse(response, &status);

  ASSERT_THAT(committed_response_list, SizeIs(1));
  EXPECT_THAT(committed_response_list[0].attachment_id,
              Optional(AttachmentId("attachment_id_123")));
}

// Verifies that `ProcessCommitResponse` leaves
// `CommitResponseData::attachment_id` unset when `EntryResponse::attachment_id`
// is unset or empty.
TEST_F(CommitContributionImplTest,
       ShouldIgnoreUnsetOrEmptyAttachmentIdOnCommitResponse) {
  CommitRequestDataList requests_data;
  requests_data.push_back(
      CreateCommitRequestData(CreateDefaultPreferenceEntityData()));
  requests_data.push_back(
      CreateCommitRequestData(CreateDefaultPreferenceEntityData()));

  CommitResponseDataList committed_response_list;
  CommitContributionImpl contribution(
      PREFERENCES, sync_pb::DataTypeContext(), std::move(requests_data),
      base::BindOnce(
          [](CommitResponseDataList* out_committed,
             const CommitResponseDataList& committed,
             const FailedCommitResponseDataList& error_response_list) {
            *out_committed = committed;
          },
          &committed_response_list),
      /*on_full_commit_failure_callback=*/base::NullCallback(),
      PassphraseType::kKeystorePassphrase, /*has_more_local_changes=*/false);

  sync_pb::ClientToServerMessage msg;
  contribution.AddToCommitMessage(&msg);

  sync_pb::ClientToServerResponse response;
  sync_pb::CommitResponse_EntryResponse* unset_entry =
      response.mutable_commit()->add_entryresponse();
  unset_entry->set_response_type(CommitResponse::SUCCESS);
  unset_entry->set_id_string("server_id_1");
  unset_entry->set_version(124);

  sync_pb::CommitResponse_EntryResponse* empty_entry =
      response.mutable_commit()->add_entryresponse();
  empty_entry->set_response_type(CommitResponse::SUCCESS);
  empty_entry->set_id_string("server_id_2");
  empty_entry->set_version(125);
  empty_entry->set_attachment_id("");

  StatusController status;
  contribution.ProcessCommitResponse(response, &status);

  ASSERT_THAT(committed_response_list, SizeIs(2));
  EXPECT_EQ(committed_response_list[0].attachment_id, std::nullopt);
  EXPECT_EQ(committed_response_list[1].attachment_id, std::nullopt);
}

TEST_F(CommitContributionImplTest,
       ShouldReturnProtocolViolationWhenResponseTypeMissing) {
  base::MockOnceCallback<void(const CommitResponseDataList&,
                              const FailedCommitResponseDataList&)>
      on_commit_response_callback;
  EXPECT_CALL(on_commit_response_callback, Run).Times(0);

  base::MockOnceCallback<void(SyncCommitError)> on_full_commit_failure_callback;
  EXPECT_CALL(on_full_commit_failure_callback,
              Run(SyncCommitError::kBadServerResponse));

  StatusController status;
  SyncerError error = ProcessSingleEntryCommitResponse(
      NIGORI, CreateDefaultNigoriEntityData(), /*base_version=*/10,
      /*response_type=*/std::nullopt, /*response_version=*/200, &status,
      on_commit_response_callback.Get(), on_full_commit_failure_callback.Get());

  EXPECT_EQ(status.model_neutral_state().num_successful_commits, 0);
  EXPECT_EQ(error.type(), SyncerError::Type::kProtocolViolationError);
}

TEST_F(CommitContributionImplTest,
       ShouldFailWholeContributionWhenAnyEntryHasMissingResponseType) {
  // Build a 3-entry contribution: one valid update, one that will omit
  // `response_type`, and one that will receive a CONFLICT.
  CommitRequestDataList requests_data;
  requests_data.push_back(CreatePreferenceCommitRequest(
      ClientTagHash::FromHashed("tag_valid"), /*base_version=*/10));
  requests_data.push_back(CreatePreferenceCommitRequest(
      ClientTagHash::FromHashed("tag_missing_type"), /*base_version=*/20));
  requests_data.push_back(CreatePreferenceCommitRequest(
      ClientTagHash::FromHashed("tag_conflict"), /*base_version=*/30));

  // The invalid second entry must fail the entire contribution before any entry
  // is acknowledged or counted in `StatusController`.
  base::MockOnceCallback<void(const CommitResponseDataList&,
                              const FailedCommitResponseDataList&)>
      on_commit_response_callback;
  EXPECT_CALL(on_commit_response_callback, Run).Times(0);

  base::MockOnceCallback<void(SyncCommitError)> on_full_commit_failure_callback;
  EXPECT_CALL(on_full_commit_failure_callback,
              Run(SyncCommitError::kBadServerResponse));

  std::unique_ptr<CommitContributionImpl> contribution =
      CreatePreparedContribution(PREFERENCES, std::move(requests_data),
                                 on_commit_response_callback.Get(),
                                 on_full_commit_failure_callback.Get());

  sync_pb::ClientToServerResponse response;
  *response.mutable_commit()->add_entryresponse() = CreateCommitEntryResponse(
      "valid_id", CommitResponse::SUCCESS, /*version=*/11);
  *response.mutable_commit()->add_entryresponse() = CreateCommitEntryResponse(
      "missing_type_id", /*response_type=*/std::nullopt, /*version=*/21);
  *response.mutable_commit()->add_entryresponse() =
      CreateCommitEntryResponse("conflict_id", CommitResponse::CONFLICT);

  StatusController status;
  SyncerError error = contribution->ProcessCommitResponse(response, &status);

  EXPECT_EQ(error.type(), SyncerError::Type::kProtocolViolationError);
  EXPECT_EQ(status.model_neutral_state().num_successful_commits, 0);
  EXPECT_EQ(status.model_neutral_state().num_server_conflicts, 0);
}

}  // namespace syncer
