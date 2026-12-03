// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/personal_context/core/personal_context_service_impl.h"

#include <string>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/protobuf_matchers.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test.pb.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "components/personal_context/core/context_memory_error.h"
#include "components/personal_context/core/mock_personal_context_eligibility_service.h"
#include "components/personal_context/core/personal_context_features.h"
#include "components/personal_context/core/personal_context_key_manager.h"
#include "components/personal_context/core/personal_context_prefs.h"
#include "components/personal_context/core/personal_context_types.h"
#include "components/personal_context/proto/context_memory_service.pb.h"
#include "components/personal_context/proto/features/common_data.pb.h"
#include "components/prefs/testing_pref_service.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/sync_device_info/fake_device_info_sync_service.h"
#include "components/variations/net/variations_http_headers.h"
#include "components/variations/scoped_variations_ids_provider.h"
#include "net/http/http_status_code.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "services/network/test/test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace personal_context {

namespace {

using ::base::test::EqualsProto;
using ::base::test::TestMessage;

proto::Timestamp CreateTimestamp(int64_t seconds, int32_t nanos = 0) {
  proto::Timestamp timestamp;
  timestamp.set_seconds(seconds);
  timestamp.set_nanos(nanos);
  return timestamp;
}

proto::DateTime CreateDateTime(int year,
                               int month,
                               int day,
                               int hours,
                               int minutes,
                               int seconds,
                               int nanos = 0) {
  proto::DateTime date_time;
  date_time.set_year(year);
  date_time.set_month(month);
  date_time.set_day(day);
  date_time.set_hours(hours);
  date_time.set_minutes(minutes);
  date_time.set_seconds(seconds);
  date_time.set_nanos(nanos);
  return date_time;
}

proto::FetchContextResponse BuildFetchContextResponse(std::string_view output) {
  proto::FetchContextResponse fetch_response;
  proto::Any* any_metadata = fetch_response.mutable_response_metadata();
  any_metadata->set_type_url("type.googleapis.com/test.Message");
  any_metadata->set_value(std::string(output));
  return fetch_response;
}

class PersonalContextServiceImplTest : public testing::Test {
 public:
  PersonalContextServiceImplTest() {
    scoped_feature_list_.InitWithFeatures(
        {features::kPersonalContext,
         features::kPersonalContextHandleEncryptedPayloads},
        {});
  }
  ~PersonalContextServiceImplTest() override = default;

  void SetUp() override {
    prefs::RegisterProfilePrefs(pref_service_.registry());
    url_loader_factory_ =
        base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
            &test_url_loader_factory_);
    key_manager_ = std::make_unique<PersonalContextKeyManager>(
        &pref_service_, &fake_sync_service_, &mock_eligibility_service_);
    personal_context_service_ = std::make_unique<PersonalContextServiceImpl>(
        url_loader_factory_, identity_test_env_.identity_manager(),
        &pref_service_, &fake_sync_service_, &mock_eligibility_service_);
  }

  void SetAutomaticIssueOfAccessTokens() {
    identity_test_env_.MakePrimaryAccountAvailable(
        "test_email", signin::ConsentLevel::kSignin);
    identity_test_env_.SetAutomaticIssueOfAccessTokens(true);
  }

  bool SimulateResponse(const std::string& content,
                        net::HttpStatusCode http_status) {
    return test_url_loader_factory_.SimulateResponseForPendingRequest(
        "https://contextmemoryservice.pa.googleapis.com/v1:fetchContext",
        content, http_status, network::TestURLLoaderFactory::kUrlMatchPrefix);
  }

  bool SimulateSuccessfulResponse() {
    std::string serialized_response;
    proto::FetchContextResponse fetch_response =
        BuildFetchContextResponse("foo response");
    fetch_response.SerializeToString(&serialized_response);
    return SimulateResponse(serialized_response, net::HTTP_OK);
  }

  PersonalContextServiceImpl* personal_context_service() {
    return personal_context_service_.get();
  }

 protected:
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  variations::test::ScopedVariationsIdsProvider scoped_variations_ids_provider_{
      variations::VariationsIdsProvider::Mode::kUseSignedInState};
  base::test::ScopedFeatureList scoped_feature_list_;
  signin::IdentityTestEnvironment identity_test_env_;
  TestingPrefServiceSimple pref_service_;
  syncer::FakeDeviceInfoSyncService fake_sync_service_;
  testing::NiceMock<MockPersonalContextEligibilityService>
      mock_eligibility_service_;
  scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  std::unique_ptr<PersonalContextKeyManager> key_manager_;
  std::unique_ptr<PersonalContextServiceImpl> personal_context_service_;
};

TEST_F(PersonalContextServiceImplTest, FetchContextDelegatesToManager) {
  SetAutomaticIssueOfAccessTokens();

  base::test::TestFuture<FetchContextResult> future;

  ContextMemoryRequestOptions options;
  personal_context_service()->FetchContext(
      proto::CONTEXT_MEMORY_FEATURE_AMBIENT_AUTOFILL, TestMessage(), options,
      future.GetCallback());

  EXPECT_TRUE(SimulateSuccessfulResponse());

  FetchContextResult result = future.Take();
  ASSERT_TRUE(result.response.has_value());
  ASSERT_EQ("foo response", result.response.value().value());
}

TEST_F(PersonalContextServiceImplTest, FetchPiiEntitiesDelegatesToManager) {
  SetAutomaticIssueOfAccessTokens();

  base::test::TestFuture<FetchPiiEntitiesResult> future;

  proto::FetchPiiEntitiesRequest request;
  request.set_feature(proto::CONTEXT_MEMORY_FEATURE_AMBIENT_AUTOFILL);
  ContextMemoryRequestOptions options;
  personal_context_service()->FetchPiiEntities(request, options,
                                               future.GetCallback());

  proto::FetchPiiEntitiesResponse pii_response;
  pii_response.set_server_request_id("test_id");
  std::string serialized_response;
  pii_response.SerializeToString(&serialized_response);
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://contextmemoryservice.pa.googleapis.com/v1:fetchPiiEntities",
      serialized_response, net::HTTP_OK,
      network::TestURLLoaderFactory::kUrlMatchPrefix);

  FetchPiiEntitiesResult result = future.Take();
  ASSERT_TRUE(result.response.has_value());
  EXPECT_EQ("test_id", result.response.value().server_request_id());
}

TEST_F(PersonalContextServiceImplTest, MutateContextDelegatesToManager) {
  SetAutomaticIssueOfAccessTokens();

  base::test::TestFuture<MutateContextResult> future;
  TestMessage request_metadata;
  request_metadata.set_test("mutate_request_payload");
  const ContextMemoryRequestOptions options{.request_timeout =
                                                base::Seconds(15)};
  personal_context_service()->MutateContext(
      proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS, request_metadata, options,
      future.GetCallback());

  ASSERT_EQ(test_url_loader_factory_.NumPending(), 1);
  auto* pending_request = test_url_loader_factory_.GetPendingRequest(0);
  EXPECT_EQ(pending_request->request.headers.GetHeader("X-Server-Timeout"),
            "15");

  proto::MutateContextRequest sent_request;
  ASSERT_TRUE(sent_request.ParseFromString(
      network::GetUploadData(pending_request->request)));
  EXPECT_EQ(sent_request.feature(), proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS);
  TestMessage sent_metadata;
  ASSERT_TRUE(
      sent_metadata.ParseFromString(sent_request.request_metadata().value()));
  EXPECT_THAT(sent_metadata, EqualsProto(request_metadata));

  proto::MutateContextResponse mutate_response;
  mutate_response.set_server_request_id("mutate_req_id");
  mutate_response.mutable_response_metadata()->set_type_url(
      "type.googleapis.com/test.Message");
  mutate_response.mutable_response_metadata()->set_value("mutate response");
  EXPECT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://contextmemoryservice.pa.googleapis.com/v1:mutateContext",
      mutate_response.SerializeAsString(), net::HTTP_OK,
      network::TestURLLoaderFactory::kUrlMatchPrefix));

  MutateContextResult result = future.Take();
  ASSERT_TRUE(result.response.has_value());
  EXPECT_THAT(*result.response,
              EqualsProto(mutate_response.response_metadata()));
  EXPECT_EQ(result.server_request_id, "mutate_req_id");
}

TEST_F(PersonalContextServiceImplTest, MutateContextPropagatesError) {
  SetAutomaticIssueOfAccessTokens();

  base::test::TestFuture<MutateContextResult> future;
  const ContextMemoryRequestOptions options;
  personal_context_service()->MutateContext(
      proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS, TestMessage(), options,
      future.GetCallback());

  EXPECT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://contextmemoryservice.pa.googleapis.com/v1:mutateContext", "",
      net::HTTP_TOO_MANY_REQUESTS,
      network::TestURLLoaderFactory::kUrlMatchPrefix));

  MutateContextResult result = future.Take();
  ASSERT_FALSE(result.response.has_value());
  EXPECT_EQ(result.response.error().error(),
            ContextMemoryError::ExecutionError::kRequestThrottled);
}

TEST_F(PersonalContextServiceImplTest, DecryptEntitySuccess_Passport) {
  proto::DecryptedEntity decrypted_entity;
  decrypted_entity.mutable_passport()->set_full_name("Jane Doe");
  decrypted_entity.mutable_passport()->set_number("123456789");
  decrypted_entity.mutable_passport()->set_issuing_country("US");
  decrypted_entity.mutable_passport()->mutable_issue_date()->set_year(2020);
  decrypted_entity.mutable_passport()->mutable_issue_date()->set_month(1);
  decrypted_entity.mutable_passport()->mutable_issue_date()->set_day(15);
  decrypted_entity.mutable_passport()->mutable_expiration_date()->set_year(2030);
  decrypted_entity.mutable_passport()->mutable_expiration_date()->set_month(1);
  decrypted_entity.mutable_passport()->mutable_expiration_date()->set_day(15);

  // 1780605015s = 2026-06-04T20:30:15Z.
  proto::DecryptedReference* gmail_ref = decrypted_entity.add_references();
  gmail_ref->mutable_gmail_message()->set_subject("Your Passport Application");
  gmail_ref->mutable_gmail_message()
      ->mutable_message_urls()
      ->set_desktop_web_url("https://mail.google.com/mail/#inbox/123");
  gmail_ref->mutable_gmail_message()
      ->mutable_message_urls()
      ->set_mobile_web_url("https://mail.google.com/mail/mu/mp/#cv/Inbox/123");
  gmail_ref->mutable_gmail_message()->set_message_id(111);
  gmail_ref->mutable_gmail_message()->set_thread_id(222);
  *gmail_ref->mutable_gmail_message()->mutable_timestamp() =
      CreateTimestamp(1780605015, 123456789);

  std::string serialized_entity = decrypted_entity.SerializeAsString();
  std::optional<std::vector<uint8_t>> ciphertext = key_manager_->Seal(
      key_manager_->GetPublicKey(), base::as_byte_span(serialized_entity));
  ASSERT_TRUE(ciphertext.has_value());

  proto::Entity entity;
  entity.set_encrypted_entity(
      std::string(ciphertext->begin(), ciphertext->end()));

  base::HistogramTester histogram_tester;
  std::optional<proto::Entity> result =
      personal_context_service()->DecryptEntity(entity);
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->entity_case(), proto::Entity::kPassport);
  EXPECT_EQ(result->passport().name(), "Jane Doe");
  EXPECT_EQ(result->passport().number(), "123456789");
  EXPECT_EQ(result->passport().issuing_country(), "US");
  EXPECT_EQ(result->passport().issue_date().year(), 2020);
  EXPECT_EQ(result->passport().issue_date().month(), 1);
  EXPECT_EQ(result->passport().issue_date().day(), 15);
  EXPECT_EQ(result->passport().expiration_date().year(), 2030);
  EXPECT_EQ(result->passport().expiration_date().month(), 1);
  EXPECT_EQ(result->passport().expiration_date().day(), 15);

  ASSERT_EQ(result->source_references_size(), 1);
  EXPECT_EQ(result->source_references(0).gmail().subject(),
            "Your Passport Application");
  EXPECT_EQ(
      result->source_references(0).gmail().message_urls().desktop_web_url(),
      "https://mail.google.com/mail/#inbox/123");
  EXPECT_EQ(
      result->source_references(0).gmail().message_urls().mobile_web_url(),
      "https://mail.google.com/mail/mu/mp/#cv/Inbox/123");
  EXPECT_EQ(result->source_references(0).gmail().message_id(), 111);
  EXPECT_EQ(result->source_references(0).gmail().thread_id(), 222);
  EXPECT_THAT(result->source_references(0).gmail().timestamp(),
              EqualsProto(CreateDateTime(2026, 6, 4, 20, 30, 15, 123456789)));

  histogram_tester.ExpectUniqueSample("PersonalContext.DecryptEntity.Result",
                                      /*sample=*/true,
                                      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      "PersonalContext.DecryptEntity.Status",
      PersonalContextDecryptionStatus::kSuccess, /*expected_bucket_count=*/1);
  histogram_tester.ExpectTotalCount("PersonalContext.DecryptEntity.Latency", 1);
}

TEST_F(PersonalContextServiceImplTest, DecryptEntitySuccess_DriversLicense) {
  proto::DecryptedEntity decrypted_entity;
  decrypted_entity.mutable_drivers_license()->set_full_name("John Smith");
  decrypted_entity.mutable_drivers_license()->set_number("D1234567");
  decrypted_entity.mutable_drivers_license()->set_issuing_region("CA");
  decrypted_entity.mutable_drivers_license()->mutable_issue_date()->set_year(2021);
  decrypted_entity.mutable_drivers_license()->mutable_issue_date()->set_month(6);
  decrypted_entity.mutable_drivers_license()->mutable_issue_date()->set_day(1);
  decrypted_entity.mutable_drivers_license()->mutable_expiration_date()->set_year(2026);
  decrypted_entity.mutable_drivers_license()->mutable_expiration_date()->set_month(6);
  decrypted_entity.mutable_drivers_license()->mutable_expiration_date()->set_day(1);

  // 1780605015s = 2026-06-04T20:30:15Z.
  proto::DecryptedReference* photo_ref = decrypted_entity.add_references();
  photo_ref->mutable_photo()->set_deeplink_url(
      "https://photos.google.com/photo/123");
  *photo_ref->mutable_photo()->mutable_timestamp() =
      CreateTimestamp(1780605015, 123456789);

  // 1780691415s = 2026-06-05T20:30:15Z.
  proto::DecryptedReference* video_ref = decrypted_entity.add_references();
  video_ref->mutable_video()->set_deeplink_url(
      "https://photos.google.com/video/456");
  *video_ref->mutable_video()->mutable_timestamp() =
      CreateTimestamp(1780691415, 500);

  // 1780777815s = 2026-06-06T20:30:15Z.
  proto::DecryptedReference* album_ref = decrypted_entity.add_references();
  album_ref->mutable_photos_album()->set_deeplink_url(
      "https://photos.google.com/album/789");
  *album_ref->mutable_photos_album()->mutable_start_time() =
      CreateTimestamp(1780777815);

  std::string serialized_entity = decrypted_entity.SerializeAsString();
  std::optional<std::vector<uint8_t>> ciphertext = key_manager_->Seal(
      key_manager_->GetPublicKey(), base::as_byte_span(serialized_entity));
  ASSERT_TRUE(ciphertext.has_value());

  proto::Entity entity;
  entity.set_encrypted_entity(
      std::string(ciphertext->begin(), ciphertext->end()));

  base::HistogramTester histogram_tester;
  std::optional<proto::Entity> result =
      personal_context_service()->DecryptEntity(entity);
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->entity_case(), proto::Entity::kDriversLicense);
  EXPECT_EQ(result->drivers_license().name(), "John Smith");
  EXPECT_EQ(result->drivers_license().number(), "D1234567");
  EXPECT_EQ(result->drivers_license().state(), "CA");
  EXPECT_EQ(result->drivers_license().issue_date().year(), 2021);
  EXPECT_EQ(result->drivers_license().issue_date().month(), 6);
  EXPECT_EQ(result->drivers_license().issue_date().day(), 1);
  EXPECT_EQ(result->drivers_license().expiration_date().year(), 2026);
  EXPECT_EQ(result->drivers_license().expiration_date().month(), 6);
  EXPECT_EQ(result->drivers_license().expiration_date().day(), 1);

  ASSERT_EQ(result->source_references_size(), 3);
  EXPECT_EQ(result->source_references(0).photos().photos_url(),
            "https://photos.google.com/photo/123");
  EXPECT_THAT(result->source_references(0).photos().timestamp(),
              EqualsProto(CreateDateTime(2026, 6, 4, 20, 30, 15, 123456789)));

  EXPECT_EQ(result->source_references(1).photos().photos_url(),
            "https://photos.google.com/video/456");
  EXPECT_THAT(result->source_references(1).photos().timestamp(),
              EqualsProto(CreateDateTime(2026, 6, 5, 20, 30, 15, 500)));

  EXPECT_EQ(result->source_references(2).photos().photos_url(),
            "https://photos.google.com/album/789");
  EXPECT_THAT(result->source_references(2).photos().timestamp(),
              EqualsProto(CreateDateTime(2026, 6, 6, 20, 30, 15)));

  histogram_tester.ExpectUniqueSample("PersonalContext.DecryptEntity.Result",
                                      /*sample=*/true,
                                      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      "PersonalContext.DecryptEntity.Status",
      PersonalContextDecryptionStatus::kSuccess, /*expected_bucket_count=*/1);
  histogram_tester.ExpectTotalCount("PersonalContext.DecryptEntity.Latency", 1);
}

TEST_F(PersonalContextServiceImplTest, DecryptEntity_IgnoresUnspecifiedAndEmptyFields) {
  proto::DecryptedEntity decrypted_entity;
  decrypted_entity.mutable_passport()->set_full_name("UNSPECIFIED");
  decrypted_entity.mutable_passport()->set_number("  unspecified  ");
  decrypted_entity.mutable_passport()->set_issuing_country("");

  // Gmail reference with unspecified message_urls should be ignored.
  proto::DecryptedReference* gmail_ref = decrypted_entity.add_references();
  gmail_ref->mutable_gmail_message()->set_subject("Subject");
  gmail_ref->mutable_gmail_message()
      ->mutable_message_urls()
      ->set_desktop_web_url("UNSPECIFIED");
  gmail_ref->mutable_gmail_message()
      ->mutable_message_urls()
      ->set_mobile_web_url("UNSPECIFIED");

  // Gmail reference with an unspecified subject and desktop URL should only
  // set the mobile URL.
  proto::DecryptedReference* partial_gmail_ref =
      decrypted_entity.add_references();
  partial_gmail_ref->mutable_gmail_message()->set_subject("   ");
  partial_gmail_ref->mutable_gmail_message()
      ->mutable_message_urls()
      ->set_desktop_web_url("UNSPECIFIED");
  partial_gmail_ref->mutable_gmail_message()
      ->mutable_message_urls()
      ->set_mobile_web_url("https://mail.google.com/mail/mu/mp/#cv/Inbox/456");

  std::string serialized_entity = decrypted_entity.SerializeAsString();
  std::optional<std::vector<uint8_t>> ciphertext = key_manager_->Seal(
      key_manager_->GetPublicKey(), base::as_byte_span(serialized_entity));
  ASSERT_TRUE(ciphertext.has_value());

  proto::Entity entity;
  entity.set_encrypted_entity(
      std::string(ciphertext->begin(), ciphertext->end()));

  std::optional<proto::Entity> result =
      personal_context_service()->DecryptEntity(entity);
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->entity_case(), proto::Entity::kPassport);
  EXPECT_TRUE(result->passport().name().empty());
  EXPECT_TRUE(result->passport().number().empty());
  EXPECT_TRUE(result->passport().issuing_country().empty());

  ASSERT_EQ(result->source_references_size(), 1);
  EXPECT_TRUE(result->source_references(0).gmail().subject().empty());
  EXPECT_TRUE(result->source_references(0)
                  .gmail()
                  .message_urls()
                  .desktop_web_url()
                  .empty());
  EXPECT_EQ(
      result->source_references(0).gmail().message_urls().mobile_web_url(),
      "https://mail.google.com/mail/mu/mp/#cv/Inbox/456");
}

TEST_F(PersonalContextServiceImplTest, DecryptEntity_DeduplicatesReferences) {
  proto::DecryptedEntity decrypted_entity;
  decrypted_entity.mutable_passport()->set_full_name("Jane Doe");

  // Add duplicate photo references.
  proto::DecryptedReference* photo1 = decrypted_entity.add_references();
  photo1->mutable_photo()->set_deeplink_url("https://photos.google.com/photo/123");

  proto::DecryptedReference* photo2 = decrypted_entity.add_references();
  photo2->mutable_photo()->set_deeplink_url("https://photos.google.com/photo/123");

  std::string serialized_entity = decrypted_entity.SerializeAsString();
  std::optional<std::vector<uint8_t>> ciphertext = key_manager_->Seal(
      key_manager_->GetPublicKey(), base::as_byte_span(serialized_entity));
  ASSERT_TRUE(ciphertext.has_value());

  proto::Entity entity;
  entity.set_encrypted_entity(
      std::string(ciphertext->begin(), ciphertext->end()));

  std::optional<proto::Entity> result =
      personal_context_service()->DecryptEntity(entity);
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->source_references_size(), 1);
  EXPECT_EQ(result->source_references(0).photos().photos_url(),
            "https://photos.google.com/photo/123");
}

TEST_F(PersonalContextServiceImplTest, DecryptEntity_EmptyDecryptedEntityReturnsNullopt) {
  proto::DecryptedEntity decrypted_entity;
  // Neither passport nor drivers_license set.

  std::string serialized_entity = decrypted_entity.SerializeAsString();
  std::optional<std::vector<uint8_t>> ciphertext = key_manager_->Seal(
      key_manager_->GetPublicKey(), base::as_byte_span(serialized_entity));
  ASSERT_TRUE(ciphertext.has_value());

  proto::Entity entity;
  entity.set_encrypted_entity(
      std::string(ciphertext->begin(), ciphertext->end()));

  base::HistogramTester histogram_tester;
  EXPECT_EQ(personal_context_service()->DecryptEntity(entity), std::nullopt);

  histogram_tester.ExpectUniqueSample("PersonalContext.DecryptEntity.Result",
                                      /*sample=*/false,
                                      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      "PersonalContext.DecryptEntity.Status",
      PersonalContextDecryptionStatus::kProtoParseFailed,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectTotalCount("PersonalContext.DecryptEntity.Latency", 1);
}

TEST_F(PersonalContextServiceImplTest, DecryptEntityNullKeyManager) {
  PersonalContextServiceImpl service_without_prefs(
      url_loader_factory_, identity_test_env_.identity_manager(),
      /*pref_service=*/nullptr, /*device_info_sync_service=*/nullptr,
      /*eligibility_service=*/nullptr);

  base::HistogramTester histogram_tester;
  proto::Entity entity;
  entity.set_encrypted_entity("some_ciphertext");
  EXPECT_EQ(service_without_prefs.DecryptEntity(entity), std::nullopt);

  histogram_tester.ExpectUniqueSample("PersonalContext.DecryptEntity.Result",
                                      /*sample=*/false,
                                      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      "PersonalContext.DecryptEntity.Status",
      PersonalContextDecryptionStatus::kNoKeyManager,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectTotalCount("PersonalContext.DecryptEntity.Latency", 1);
}

TEST_F(PersonalContextServiceImplTest, DecryptEntityEmptyEntityReturnsNullopt) {
  base::HistogramTester histogram_tester;
  proto::Entity empty_entity;
  empty_entity.set_encrypted_entity("");
  EXPECT_EQ(personal_context_service()->DecryptEntity(empty_entity),
            std::nullopt);

  histogram_tester.ExpectUniqueSample("PersonalContext.DecryptEntity.Result",
                                      /*sample=*/false,
                                      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      "PersonalContext.DecryptEntity.Status",
      PersonalContextDecryptionStatus::kEmptyEncryptedEntity,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectTotalCount("PersonalContext.DecryptEntity.Latency", 1);
}

TEST_F(PersonalContextServiceImplTest,
       DecryptEntityCorruptedCiphertextReturnsNullopt) {
  base::HistogramTester histogram_tester;
  proto::Entity entity;
  entity.set_encrypted_entity("invalid_ciphertext");
  EXPECT_EQ(personal_context_service()->DecryptEntity(entity), std::nullopt);

  histogram_tester.ExpectUniqueSample("PersonalContext.DecryptEntity.Result",
                                      /*sample=*/false,
                                      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      "PersonalContext.DecryptEntity.Status",
      PersonalContextDecryptionStatus::kDecryptionFailed,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectTotalCount("PersonalContext.DecryptEntity.Latency", 1);
}

TEST_F(PersonalContextServiceImplTest,
       DecryptEntityInvalidProtoPayloadReturnsNullopt) {
  const std::string invalid_proto_bytes = "\xFF\xFF\xFF\xFF\xFF";
  std::optional<std::vector<uint8_t>> ciphertext = key_manager_->Seal(
      key_manager_->GetPublicKey(), base::as_byte_span(invalid_proto_bytes));
  ASSERT_TRUE(ciphertext.has_value());

  proto::Entity entity;
  entity.set_encrypted_entity(
      std::string(ciphertext->begin(), ciphertext->end()));
  base::HistogramTester histogram_tester;
  EXPECT_EQ(personal_context_service()->DecryptEntity(entity), std::nullopt);

  histogram_tester.ExpectUniqueSample("PersonalContext.DecryptEntity.Result",
                                      /*sample=*/false,
                                      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      "PersonalContext.DecryptEntity.Status",
      PersonalContextDecryptionStatus::kProtoParseFailed,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectTotalCount("PersonalContext.DecryptEntity.Latency", 1);
}

TEST_F(PersonalContextServiceImplTest,
       DecryptEntityGeneratesKeyAndCallsRefreshLocalDeviceInfo) {
  EXPECT_EQ(fake_sync_service_.RefreshLocalDeviceInfoCount(), 0);

  proto::Entity entity;
  entity.set_encrypted_entity("some_ciphertext");
  personal_context_service()->DecryptEntity(entity);
  EXPECT_EQ(fake_sync_service_.RefreshLocalDeviceInfoCount(), 1);

  // Decrypting again with the key already stored in prefs should not trigger
  // an additional refresh.
  personal_context_service()->DecryptEntity(entity);
  EXPECT_EQ(fake_sync_service_.RefreshLocalDeviceInfoCount(), 1);
}

}  // namespace

}  // namespace personal_context
