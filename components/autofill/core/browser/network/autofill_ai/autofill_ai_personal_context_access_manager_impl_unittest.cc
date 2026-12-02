// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/network/autofill_ai/autofill_ai_personal_context_access_manager_impl.h"

#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/scoped_observation.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/gmock_move_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "components/autofill/core/browser/data_manager/autofill_ai/personal_context_entity_metadata_manager.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_type.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_type_names.h"
#include "components/autofill/core/browser/data_model/data_model_util.h"
#include "components/autofill/core/browser/integrators/autofill_ai/metrics/autofill_ai_metrics.h"
#include "components/autofill/core/browser/integrators/autofill_ai/metrics/personal_context_metrics.h"
#include "components/autofill/core/browser/logging/log_manager.h"
#include "components/autofill/core/browser/logging/log_receiver.h"
#include "components/autofill/core/browser/logging/log_router.h"
#include "components/autofill/core/browser/network/autofill_ai/autofill_ai_personal_context_access_manager_impl_test_api.h"
#include "components/autofill/core/browser/network/autofill_ai/personal_context_conversion_util.h"
#include "components/autofill/core/browser/test_utils/entity_data_test_util.h"
#include "components/autofill/core/browser/test_utils/personal_context_test_util.h"
#include "components/autofill/core/browser/webdata/personal_context/personal_context_entity_metadata_sync_bridge.h"
#include "components/autofill/core/browser/webdata/personal_context/personal_context_entity_metadata_sync_bridge_test_util.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/personal_context/core/mock_personal_context_eligibility_service.h"
#include "components/personal_context/core/mock_personal_context_service.h"
#include "components/personal_context/core/personal_context_eligibility_service.h"
#include "components/personal_context/core/personal_context_prefs.h"
#include "components/personal_context/core/personal_context_service.h"
#include "components/personal_context/core/personal_context_types.h"
#include "components/personal_context/proto/features/ambient_autofill.pb.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "components/sync_device_info/fake_device_info_sync_service.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace autofill {

namespace {

using ::base::test::InvokeFuture;
using ::base::test::RunOnceCallback;
using personal_context::ContextMemoryError;
using ::personal_context::MockPersonalContextEligibilityService;
using ::personal_context::MockPersonalContextService;
using ::personal_context::proto::SensitivePiiPresence;
using ::testing::_;
using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::ElementsAreArray;
using ::testing::Eq;
using ::testing::HasSubstr;
using ::testing::InSequence;
using ::testing::IsEmpty;
using ::testing::MockFunction;
using ::testing::Not;
using ::testing::Optional;
using ::testing::Property;
using ::testing::Ref;
using ::testing::Return;
using ::testing::StrictMock;
using ::testing::UnorderedElementsAre;
using ::testing::UnorderedElementsAreArray;
using ::testing::WithArg;

using RequestStatus = AutofillAiPersonalContextAccessManager::RequestStatus;

using test::CreateDriversLicenseProto;
using test::CreateFlightReservationProto;
using test::CreateNationalIdProto;
using test::CreateOrderProto;
using test::CreatePassportProto;
using test::CreateShipmentProto;
using test::CreateVehicleProto;
using test::HasAttributeWithValue;
using test::HasEntityType;

// Cache TTL values initialized directly from production feature defaults.
const base::TimeDelta kPrefetchCacheTTL =
    features::kAutofillAmbientAutofillPrefetchedEntitiesAndSignalsCacheTTL
        .default_value;
const base::TimeDelta kUnmaskedSpiiCacheTTL =
    features::kAutofillAmbientAutofillUnmaskedSpiiCacheTTL.default_value;

// Supported entity types configured for Ambient Autofill in unit tests.
constexpr char kSupportedEntityTypes[] =
    "Passport,Driver's license,Vehicle,National Id Card,Flight "
    "Reservation,Order,Shipment";

constexpr EntityType kPassportType{EntityTypeName::kPassport};
constexpr EntityType kOrderType{EntityTypeName::kOrder};
constexpr EntityType kDriversLicenseType{EntityTypeName::kDriversLicense};
constexpr EntityType kVehicleType{EntityTypeName::kVehicle};
constexpr EntityType kKnownTravelerNumberType{
    EntityTypeName::kKnownTravelerNumber};

// Checks that ContextMemoryAmbientAutofillRequest matches the `expected_types`
// and `expected_presence`.
MATCHER_P2(MatchContextFetchRequest, expected_types, expected_presence, "") {
  const auto& req = static_cast<
      const personal_context::proto::ContextMemoryAmbientAutofillRequest&>(arg);

  return req.return_spii_presence() == expected_presence &&
         ExplainMatchResult(UnorderedElementsAreArray(expected_types),
                            req.requested_types(), result_listener);
}

// Checks that ContextMemoryAmbientAutofillRequest matches the `expected_types`,
// `expected_presence`, and `expected_client_id`.
MATCHER_P3(MatchContextFetchRequestWithClientId,
           expected_types,
           expected_presence,
           expected_client_id,
           "") {
  const auto& req = static_cast<
      const personal_context::proto::ContextMemoryAmbientAutofillRequest&>(arg);

  return req.return_spii_presence() == expected_presence &&
         req.client_id() == expected_client_id &&
         ExplainMatchResult(UnorderedElementsAreArray(expected_types),
                            req.requested_types(), result_listener);
}

// Checks that an Entity proto has an encrypted entity payload matching
// `expected_encrypted_bytes`.
MATCHER_P(MatchEncryptedEntity, expected_encrypted_bytes, "") {
  return arg.entity_case() ==
             personal_context::proto::Entity::kEncryptedEntity &&
         arg.encrypted_entity() == expected_encrypted_bytes;
}

personal_context::FetchContextResult FetchContextSuccess(
    const personal_context::proto::ContextMemoryAmbientAutofillResponse&
        response) {
  personal_context::proto::Any any;
  response.SerializeToString(any.mutable_value());
  return personal_context::FetchContextResult(base::ok(std::move(any)));
}

template <size_t I = 0, typename T>
auto SaveOptSpanToVector(std::vector<T>* vector_ptr) {
  return [vector_ptr](auto&&... args) {
    auto opt_span = std::get<I>(
        std::forward_as_tuple(std::forward<decltype(args)>(args)...));
    if (opt_span.has_value()) {
      vector_ptr->assign(opt_span->begin(), opt_span->end());
    } else {
      vector_ptr->clear();
    }
  };
}

class MockAutofillAiPersonalContextAccessManagerObserver
    : public AutofillAiPersonalContextAccessManager::Observer {
 public:
  MockAutofillAiPersonalContextAccessManagerObserver() = default;
  ~MockAutofillAiPersonalContextAccessManagerObserver() override = default;

  MOCK_METHOD(void,
              OnPrefetchContextComplete,
              (const AutofillAiPersonalContextAccessManager& manager,
               std::optional<base::span<const EntityInstance>> entities),
              (override));
  MOCK_METHOD(void,
              OnMaskedEntityTypeEvicted,
              (const AutofillAiPersonalContextAccessManager& manager,
               EntityType type),
              (override));
};

std::u16string TodayWithDelta(base::TimeDelta delta = base::TimeDelta()) {
  base::Time::Exploded exploded;
  (base::Time::Now() + delta).UTCExplode(&exploded);
  return base::UTF8ToUTF16(base::StringPrintf(
      "%04d-%02d-%02d", exploded.year, exploded.month, exploded.day_of_month));
}

class AutofillAiPersonalContextAccessManagerImplTest : public testing::Test {
 public:
  AutofillAiPersonalContextAccessManagerImplTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{features::kAutofillAmbientAutofill,
          {{features::kAutofillAmbientAutofillSupportedEntityTypes.name,
            kSupportedEntityTypes}}},
         {features::kAutofillAmbientAutofillFilterEntitiesWithoutSource, {}}},
        {});
    personal_context::prefs::RegisterProfilePrefs(pref_service_.registry());
    std::unique_ptr<PersonalContextEntityMetadataSyncBridge> bridge =
        CreateTestPersonalContextEntityMetadataSyncBridge();
    EXPECT_TRUE(base::test::RunUntil([&]() { return bridge->IsLoaded(); }));
    entity_metadata_manager_ =
        std::make_unique<PersonalContextEntityMetadataManager>(
            std::move(bridge));
    access_manager_ =
        std::make_unique<AutofillAiPersonalContextAccessManagerImpl>(
            &mock_personal_context_service_, &mock_eligibility_service_,
            &pref_service_, &fake_device_info_sync_service_,
            entity_metadata_manager_.get(),
            LogManager::Create(&log_router_, base::NullCallback()));
    ON_CALL(mock_eligibility_service_, GetEligibilityState)
        .WillByDefault(Return(
            personal_context::PersonalContextEligibilityState::kEligible));
    ON_CALL(mock_eligibility_service_, GetNonEligibilityReason)
        .WillByDefault(Return(
            personal_context::PersonalContextNonEligibilityReason::kEligible));
    observation_.Observe(access_manager_.get());
  }
  ~AutofillAiPersonalContextAccessManagerImplTest() override = default;

  AutofillAiPersonalContextAccessManagerImpl& access_manager() {
    return *access_manager_;
  }

  PersonalContextEntityMetadataManager& entity_metadata_manager() {
    return *entity_metadata_manager_;
  }

  syncer::FakeDeviceInfoSyncService& fake_device_info_sync_service() {
    return fake_device_info_sync_service_;
  }

  MockPersonalContextService& mock_personal_context_service() {
    return mock_personal_context_service_;
  }

  MockPersonalContextEligibilityService& mock_eligibility_service() {
    return mock_eligibility_service_;
  }

  MockAutofillAiPersonalContextAccessManagerObserver& mock_observer() {
    return mock_observer_;
  }

  LogRouter& log_router() { return log_router_; }

  void SetClockToDate(const std::string& date_string) {
    base::Time time;
    ASSERT_TRUE(base::Time::FromString(date_string.c_str(), &time));
    task_environment_.AdvanceClock(time - base::Time::Now());
  }

  void FastForwardBy(base::TimeDelta delta) {
    task_environment_.FastForwardBy(delta);
  }

  std::optional<EntityInstance> GetUnmaskedSpiiEntitySync(
      const EntityInstance::EntityId& id) {
    base::test::TestFuture<std::optional<EntityInstance>> future;
    access_manager().GetUnmaskedSpiiEntity(id, future.GetCallback());
    return future.Get();
  }

  // Prefetches personal context for the `requested_types`.
  //
  // Parameters:
  // - `requested_types`: The list of entity types to prefetch.
  // - `expected_spii_types`: The subset of `requested_types` that are sensitive
  //   PII (SPII) and expected to be requested from the backend.
  // - `non_spii_and_presence_response`: The mocked response for the main
  //   prefetch request (containing non-SPII entities fully and presence for
  //   any requested SPII types).
  // - `spii_response`: The mocked response for the subsequent SPII-specific
  //   request, if any SPII types are expected.
  void PrefetchContextSync(
      DenseSet<EntityType> requested_types,
      DenseSet<EntityType> expected_spii_types,
      const personal_context::proto::ContextMemoryAmbientAutofillResponse&
          non_spii_and_presence_response,
      const personal_context::proto::ContextMemoryAmbientAutofillResponse&
          spii_response = {}) {
    std::vector<personal_context::proto::EntityType> proto_types;
    for (EntityType type : requested_types) {
      if (!access_manager().IsTypePrefetched(type)) {
        proto_types.push_back(
            AutofillEntityTypeToPersonalContextEntityType(type));
      }
    }

    std::vector<personal_context::proto::EntityType> proto_spii_types;
    for (EntityType type : expected_spii_types) {
      proto_spii_types.push_back(
          AutofillEntityTypeToPersonalContextEntityType(type));
    }

    const bool has_spii = !expected_spii_types.empty();

    {
      InSequence s;

      EXPECT_CALL(
          mock_personal_context_service(),
          FetchContext(
              personal_context::proto::CONTEXT_MEMORY_FEATURE_AMBIENT_AUTOFILL,
              MatchContextFetchRequest(proto_types, has_spii), _, _))
          .WillOnce(RunOnceCallback<3>(
              FetchContextSuccess(non_spii_and_presence_response)));

      if (has_spii) {
        EXPECT_CALL(
            mock_personal_context_service(),
            FetchContext(personal_context::proto::
                             CONTEXT_MEMORY_FEATURE_AMBIENT_AUTOFILL,
                         MatchContextFetchRequest(proto_spii_types, false), _,
                         _))
            .WillOnce(RunOnceCallback<3>(FetchContextSuccess(spii_response)));
      }
    }

    access_manager().PrefetchContext(requested_types);
  }

  // Prefetches a single masked Passport entity and returns its GUID.
  EntityInstance::EntityId PrefetchMaskedPassportAndGetGuid(
      std::string_view passport_number = "P123") {
    personal_context::proto::ContextMemoryAmbientAutofillResponse
        presence_response;
    presence_response.add_entities()
        ->mutable_sensitive_pii_presence()
        ->set_type(SensitivePiiPresence::PASSPORT);
    personal_context::proto::ContextMemoryAmbientAutofillResponse spii_response;
    *spii_response.add_entities() = CreatePassportProto(
        {.number = base::UTF8ToUTF16(passport_number).c_str(),
         .expiry_date = TodayWithDelta(base::Days(365)).c_str()});

    std::vector<EntityInstance> entities;
    MockAutofillAiPersonalContextAccessManagerObserver local_observer;
    base::ScopedObservation<AutofillAiPersonalContextAccessManagerImpl,
                            MockAutofillAiPersonalContextAccessManagerObserver>
        observation{&local_observer};
    observation.Observe(&access_manager());
    EXPECT_CALL(local_observer,
                OnPrefetchContextComplete(_, Optional(IsEmpty())));
    EXPECT_CALL(local_observer,
                OnPrefetchContextComplete(_, Optional(Not(IsEmpty()))))
        .WillOnce(SaveOptSpanToVector<1>(&entities));
    PrefetchContextSync({kPassportType}, {kPassportType}, presence_response,
                        spii_response);
    CHECK_EQ(entities.size(), 1u);
    return entities[0].guid();
  }

  base::HistogramTester& histogram_tester() { return histogram_tester_; }

 protected:
  TestingPrefServiceSimple pref_service_;

 private:
  base::HistogramTester histogram_tester_;
  base::test::ScopedFeatureList feature_list_;
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  MockPersonalContextService mock_personal_context_service_;
  MockPersonalContextEligibilityService mock_eligibility_service_;
  syncer::FakeDeviceInfoSyncService fake_device_info_sync_service_;
  LogRouter log_router_;
  std::unique_ptr<PersonalContextEntityMetadataManager>
      entity_metadata_manager_;
  std::unique_ptr<AutofillAiPersonalContextAccessManagerImpl> access_manager_;
  MockAutofillAiPersonalContextAccessManagerObserver mock_observer_;
  base::ScopedObservation<AutofillAiPersonalContextAccessManagerImpl,
                          MockAutofillAiPersonalContextAccessManagerObserver>
      observation_{&mock_observer_};
};

// Tests that PrefetchContext successfully requests context from the backend and
// parses the returned entities, notifying observers about the result.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest, PrefetchContextSuccess) {
  const DenseSet<EntityType> requested_types = {kOrderType};

  personal_context::proto::ContextMemoryAmbientAutofillResponse
      expected_response;
  *expected_response.add_entities() =
      CreateOrderProto({.id = u"12345",
                        .date = TodayWithDelta().c_str(),
                        .merchant_name = u"Amazon"});

  std::vector<EntityInstance> entities;
  EXPECT_CALL(mock_observer(), OnPrefetchContextComplete)
      .WillOnce(SaveOptSpanToVector<1>(&entities));
  PrefetchContextSync(requested_types, {}, expected_response);

  EXPECT_TRUE(access_manager().IsTypePrefetched(kOrderType));
  EXPECT_THAT(entities,
              UnorderedElementsAre(AllOf(
                  HasEntityType(EntityTypeName::kOrder),
                  HasAttributeWithValue(AttributeTypeName::kOrderId, u"12345"),
                  HasAttributeWithValue(AttributeTypeName::kOrderMerchantName,
                                        u"Amazon"))));
  histogram_tester().ExpectUniqueSample(
      "Autofill.Ai.Suppression.EntitiesFilteredPerPrefetch", 0, 1);
}

// Tests that PrefetchContext ignores entity types in the response that were
// not requested.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       PrefetchContextFiltersUnrequestedTypes) {
  personal_context::proto::ContextMemoryAmbientAutofillResponse response;
  // Add the requested kOrder entity.
  *response.add_entities() = CreateOrderProto({.id = u"12345",
                                               .date = TodayWithDelta().c_str(),
                                               .merchant_name = u"Amazon"});

  // Add an unrequested kPassport presence signal.
  personal_context::proto::Entity* passport_presence = response.add_entities();
  passport_presence->mutable_sensitive_pii_presence()->set_type(
      SensitivePiiPresence::PASSPORT);

  std::vector<EntityInstance> entities;
  EXPECT_CALL(mock_observer(), OnPrefetchContextComplete)
      .WillOnce(SaveOptSpanToVector<1>(&entities));
  PrefetchContextSync({kOrderType}, {}, response);

  // The requested type should be marked as prefetched.
  EXPECT_TRUE(access_manager().IsTypePrefetched(kOrderType));

  // The unrequested kPassport presence signal should NOT be cached.
  EXPECT_FALSE(
      test_api(access_manager()).IsPresenceSignalCached(kPassportType));

  // The returned entities should only contain the requested kOrder.
  EXPECT_THAT(entities,
              UnorderedElementsAre(AllOf(
                  HasEntityType(EntityTypeName::kOrder),
                  HasAttributeWithValue(AttributeTypeName::kOrderId, u"12345"),
                  HasAttributeWithValue(AttributeTypeName::kOrderMerchantName,
                                        u"Amazon"))));
}

// Tests that PrefetchContext filters out and only requests entity types that
// don't have a valid prefetching result available.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       PrefetchContextOnlyRequestsUnfetchedTypes) {
  // 1. First, prefetch Passport.
  PrefetchMaskedPassportAndGetGuid();
  ASSERT_TRUE(access_manager().IsTypePrefetched(kPassportType));

  // 2. Now call PrefetchContext for both Passport and Driver's
  // License. It should only request Driver's License.
  const DenseSet<EntityType> requested_types = {kPassportType,
                                                kDriversLicenseType};

  personal_context::proto::ContextMemoryAmbientAutofillResponse
      expected_response;
  *expected_response.add_entities() = CreateDriversLicenseProto(
      {.number = u"DL98765",
       .expiration_date = TodayWithDelta(base::Days(365)).c_str()});

  personal_context::proto::ContextMemoryAmbientAutofillResponse
      presence_response;
  presence_response.add_entities()->mutable_sensitive_pii_presence()->set_type(
      SensitivePiiPresence::DRIVERS_LICENSE);

  PrefetchContextSync(requested_types, {kDriversLicenseType}, presence_response,
                      expected_response);

  // Both should now be prefetched.
  EXPECT_TRUE(access_manager().IsTypePrefetched(kPassportType));
  EXPECT_TRUE(access_manager().IsTypePrefetched(kDriversLicenseType));
}

// Tests that PrefetchContext immediately returns and triggers no network
// requests when all requested entity types are already prefetched.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       PrefetchContextAllPrefetchedNoRequest) {
  // 1. Prefetch Passport.
  PrefetchMaskedPassportAndGetGuid();
  ASSERT_TRUE(access_manager().IsTypePrefetched(kPassportType));

  // 2. Call PrefetchContext for Passport.
  // No network request should be made.
  EXPECT_CALL(mock_personal_context_service(), FetchContext).Times(0);

  const DenseSet<EntityType> requested_types = {kPassportType};
  access_manager().PrefetchContext(requested_types);
}

// Tests that PrefetchContext does not mark types as prefetched when the fetch
// context request fails.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest, PrefetchContextFailure) {
  const DenseSet<EntityType> requested_types = {kOrderType};

  ContextMemoryError expected_error = ContextMemoryError::FromExecutionError(
      ContextMemoryError::ExecutionError::kGenericFailure);

  EXPECT_CALL(
      mock_personal_context_service(),
      FetchContext(
          personal_context::proto::CONTEXT_MEMORY_FEATURE_AMBIENT_AUTOFILL, _,
          _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::unexpected(expected_error))));
  EXPECT_CALL(mock_observer(), OnPrefetchContextComplete(_, Eq(std::nullopt)));
  access_manager().PrefetchContext(requested_types);
  EXPECT_FALSE(access_manager().IsTypePrefetched(kOrderType));
}

// Tests that trigger results (e.g. initiated, skipped due to fresh cache,
// skipped due to backoff, skipped due to pending request in-flight) are
// correctly logged.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       PrefetchContextTriggerResultLogging) {
  const DenseSet<EntityType> requested_types = {kOrderType};

  // Initial Prefetch (Cache Empty)
  personal_context::proto::ContextMemoryAmbientAutofillResponse
      expected_response;
  *expected_response.add_entities() =
      CreateOrderProto({.id = u"12345",
                        .date = TodayWithDelta().c_str(),
                        .merchant_name = u"Amazon"});

  PrefetchContextSync(requested_types, {}, expected_response);
  histogram_tester().ExpectUniqueSample(
      "Autofill.Ai.PersonalContext.Prefetch.TriggerResult",
      PersonalContextPrefetchTriggerResult::kInitiated, 1);

  // Repeat Prefetch (Cache Fresh)
  access_manager().PrefetchContext(requested_types);
  histogram_tester().ExpectBucketCount(
      "Autofill.Ai.PersonalContext.Prefetch.TriggerResult",
      PersonalContextPrefetchTriggerResult::kSkippedFreshCache, 1);

  // Cache TTL Expired
  FastForwardBy(kPrefetchCacheTTL + base::Seconds(1));

  EXPECT_CALL(
      mock_personal_context_service(),
      FetchContext(
          personal_context::proto::CONTEXT_MEMORY_FEATURE_AMBIENT_AUTOFILL, _,
          _, _))
      .WillOnce(RunOnceCallback<3>(FetchContextSuccess(expected_response)));

  access_manager().PrefetchContext(requested_types);
  histogram_tester().ExpectBucketCount(
      "Autofill.Ai.PersonalContext.Prefetch.TriggerResult",
      PersonalContextPrefetchTriggerResult::kInitiated, 2);

  // Skipped in Backoff (After Failure)
  // Forward past the cache TTL to trigger a new network request.
  FastForwardBy(kPrefetchCacheTTL + base::Seconds(1));

  ContextMemoryError expected_error = ContextMemoryError::FromExecutionError(
      ContextMemoryError::ExecutionError::kGenericFailure);
  EXPECT_CALL(
      mock_personal_context_service(),
      FetchContext(
          personal_context::proto::CONTEXT_MEMORY_FEATURE_AMBIENT_AUTOFILL, _,
          _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::unexpected(expected_error))));

  access_manager().PrefetchContext(requested_types);
  histogram_tester().ExpectBucketCount(
      "Autofill.Ai.PersonalContext.Prefetch.TriggerResult",
      PersonalContextPrefetchTriggerResult::kInitiated, 3);

  access_manager().PrefetchContext(requested_types);
  histogram_tester().ExpectBucketCount(
      "Autofill.Ai.PersonalContext.Prefetch.TriggerResult",
      PersonalContextPrefetchTriggerResult::kSkippedBackoff, 1);

  // Skipped In-Flight (Request Pending)
  // Fast forward past the backoff delay from the previous failure. The 1-second
  // delay comes from kBackoffPolicy.initial_delay_ms in the implementation.
  FastForwardBy(base::Seconds(1));

  // Trigger a prefetch but do not complete the mock callback. This puts the
  // request state in RequestStatus::kPending.
  EXPECT_CALL(
      mock_personal_context_service(),
      FetchContext(
          personal_context::proto::CONTEXT_MEMORY_FEATURE_AMBIENT_AUTOFILL, _,
          _, _));
  access_manager().PrefetchContext(requested_types);
  histogram_tester().ExpectBucketCount(
      "Autofill.Ai.PersonalContext.Prefetch.TriggerResult",
      PersonalContextPrefetchTriggerResult::kInitiated, 4);

  // Call again while the previous request is still pending.
  access_manager().PrefetchContext(requested_types);
  histogram_tester().ExpectBucketCount(
      "Autofill.Ai.PersonalContext.Prefetch.TriggerResult",
      PersonalContextPrefetchTriggerResult::kSkippedInFlight, 1);
}

// Tests that trigger results are only logged once per call to PrefetchContext,
// even if multiple requested types yield the same result.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       PrefetchContextTriggerResultLoggingMultipleTypes) {
  personal_context::proto::ContextMemoryAmbientAutofillResponse
      expected_order_response;
  *expected_order_response.add_entities() =
      CreateOrderProto({.id = u"12345",
                        .date = TodayWithDelta().c_str(),
                        .merchant_name = u"Amazon"});

  personal_context::proto::ContextMemoryAmbientAutofillResponse
      expected_passport_response;
  *expected_passport_response.add_entities() = CreatePassportProto(
      {.number = u"12345",
       .expiry_date = TodayWithDelta(base::Days(365)).c_str()});

  // Since both types are initiated, we should only log `kInitiated` once.
  PrefetchContextSync({kOrderType, kPassportType}, {kPassportType},
                      expected_order_response, expected_passport_response);
  histogram_tester().ExpectUniqueSample(
      "Autofill.Ai.PersonalContext.Prefetch.TriggerResult",
      PersonalContextPrefetchTriggerResult::kInitiated, 1);
}

// Tests that request latency for unmasking sensitive PII entities is correctly
// recorded.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       GetUnmaskedSpiiEntityRequestLatencyLogging) {
  // Prefetch passport.
  const DenseSet<EntityType> requested_types = {kPassportType};
  personal_context::proto::ContextMemoryAmbientAutofillResponse
      presence_response;
  presence_response.add_entities()->mutable_sensitive_pii_presence()->set_type(
      SensitivePiiPresence::PASSPORT);
  personal_context::proto::ContextMemoryAmbientAutofillResponse
      expected_response;
  *expected_response.add_entities() = CreatePassportProto(
      {.number = u"P123",
       .expiry_date = TodayWithDelta(base::Days(365)).c_str()});

  std::vector<EntityInstance> entities;
  EXPECT_CALL(mock_observer(),
              OnPrefetchContextComplete(_, Optional(IsEmpty())));
  EXPECT_CALL(mock_observer(),
              OnPrefetchContextComplete(_, Optional(Not(IsEmpty()))))
      .WillOnce(SaveOptSpanToVector<1>(&entities));
  PrefetchContextSync(requested_types, requested_types, presence_response,
                      expected_response);

  ASSERT_EQ(entities.size(), 1u);
  EntityInstance::EntityId passport_guid = entities[0].guid();

  base::OnceCallback<void(personal_context::FetchPiiEntitiesResult)> callback;
  EXPECT_CALL(mock_personal_context_service(), FetchPiiEntities(_, _, _))
      .WillOnce(MoveArg<2>(&callback));

  base::test::TestFuture<std::optional<EntityInstance>> future;
  access_manager().GetUnmaskedSpiiEntity(passport_guid, future.GetCallback());

  // Fast forward by 456ms.
  FastForwardBy(base::Milliseconds(456));

  personal_context::proto::FetchPiiEntitiesResponse pii_response;
  *pii_response.add_entities() = expected_response.entities(0);
  std::move(callback).Run(personal_context::FetchPiiEntitiesResult(
      base::ok(std::move(pii_response))));

  ASSERT_TRUE(future.Get().has_value());
  histogram_tester().ExpectUniqueTimeSample(
      "Autofill.Ai.PersonalContext.RequestLatency.SpiiUnmasking",
      base::Milliseconds(456), 1);
}

// Tests that total prefetch latency for SPII entity types (which require
// two requests to complete) is correctly recorded when the final request
// completes.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       PrefetchTotalLatencyLogging_Spii) {
  personal_context::proto::ContextMemoryAmbientAutofillResponse
      presence_response;
  personal_context::proto::ContextMemoryAmbientAutofillResponse spii_response;
  *spii_response.add_entities() = CreatePassportProto(
      {.number = u"12345",
       .expiry_date = TodayWithDelta(base::Days(365)).c_str()});

  base::OnceCallback<void(personal_context::FetchContextResult)>
      presence_callback;
  base::OnceCallback<void(personal_context::FetchContextResult)> spii_callback;

  // Expect Request 1 (collects presence).
  EXPECT_CALL(
      mock_personal_context_service(),
      FetchContext(
          personal_context::proto::CONTEXT_MEMORY_FEATURE_AMBIENT_AUTOFILL,
          MatchContextFetchRequest(
              std::vector<personal_context::proto::EntityType>{
                  AutofillEntityTypeToPersonalContextEntityType(kPassportType)},
              true),
          _, _))
      .WillOnce(MoveArg<3>(&presence_callback));

  // Expect Request 2 (collects actual SPII entities).
  EXPECT_CALL(
      mock_personal_context_service(),
      FetchContext(
          personal_context::proto::CONTEXT_MEMORY_FEATURE_AMBIENT_AUTOFILL,
          MatchContextFetchRequest(
              std::vector<personal_context::proto::EntityType>{
                  AutofillEntityTypeToPersonalContextEntityType(kPassportType)},
              false),
          _, _))
      .WillOnce(MoveArg<3>(&spii_callback));

  // Trigger prefetch.
  access_manager().PrefetchContext({kPassportType});

  // Fast forward by 100ms.
  FastForwardBy(base::Milliseconds(100));

  // Complete Request 1 (collects presence signals).
  std::move(presence_callback).Run(FetchContextSuccess(presence_response));

  // Verify NonSpiiAndPresence request latency is recorded.
  histogram_tester().ExpectUniqueTimeSample(
      "Autofill.Ai.PersonalContext.RequestLatency.PrefetchNonSpiiAndPresence",
      base::Milliseconds(100), 1);
  histogram_tester().ExpectTotalCount(
      "Autofill.Ai.PersonalContext.RequestLatency.PrefetchSpiiMasked", 0);
  // Total latency is not logged yet.
  histogram_tester().ExpectTotalCount(
      "Autofill.Ai.PersonalContext.Prefetch.TotalLatency.Passport", 0);

  // Fast forward by another 50ms (total 150ms).
  FastForwardBy(base::Milliseconds(50));

  // Complete Request 2 (collects actual entities).
  std::move(spii_callback).Run(FetchContextSuccess(spii_response));

  // Verify SpiiMasked request latency is recorded.
  histogram_tester().ExpectUniqueTimeSample(
      "Autofill.Ai.PersonalContext.RequestLatency.PrefetchSpiiMasked",
      base::Milliseconds(150), 1);
  histogram_tester().ExpectTotalCount(
      "Autofill.Ai.PersonalContext.RequestLatency.PrefetchNonSpiiAndPresence",
      1);
  // Verify that the total prefetch latency (150ms) is recorded.
  histogram_tester().ExpectUniqueTimeSample(
      "Autofill.Ai.PersonalContext.Prefetch.TotalLatency.Passport",
      base::Milliseconds(150), 1);
}

// Tests that request latency and total prefetch latency for Non-SPII entity
// types (which only require a single request) are correctly recorded.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       PrefetchLatencyLogging_NonSpii) {
  const DenseSet<EntityType> requested_types = {kOrderType};

  personal_context::proto::ContextMemoryAmbientAutofillResponse
      expected_response;
  *expected_response.add_entities() =
      CreateOrderProto({.id = u"12345",
                        .date = TodayWithDelta().c_str(),
                        .merchant_name = u"Amazon"});

  base::OnceCallback<void(personal_context::FetchContextResult)> callback;
  EXPECT_CALL(
      mock_personal_context_service(),
      FetchContext(
          personal_context::proto::CONTEXT_MEMORY_FEATURE_AMBIENT_AUTOFILL, _,
          _, _))
      .WillOnce(MoveArg<3>(&callback));

  // Trigger prefetch.
  access_manager().PrefetchContext(requested_types);

  // Fast forward by 123 milliseconds.
  base::TimeDelta latency = base::Milliseconds(123);
  FastForwardBy(latency);

  // Complete the request.
  std::move(callback).Run(FetchContextSuccess(expected_response));

  // Verify NonSpiiAndPresence request latency is recorded.
  histogram_tester().ExpectUniqueTimeSample(
      "Autofill.Ai.PersonalContext.RequestLatency.PrefetchNonSpiiAndPresence",
      latency, 1);
  // Verify that the total latency is recorded to the histogram.
  histogram_tester().ExpectUniqueTimeSample(
      "Autofill.Ai.PersonalContext.Prefetch.TotalLatency.Order", latency, 1);
}

// Tests that PrefetchContext marks requested types as prefetched even when the
// response is empty.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       PrefetchContextEmptyResponse) {
  const DenseSet<EntityType> requested_types = {kOrderType, kPassportType};

  // Empty response.
  personal_context::proto::ContextMemoryAmbientAutofillResponse empty_response;
  PrefetchContextSync(requested_types, {kPassportType}, empty_response,
                      empty_response);

  // Both types should be marked as prefetched.
  EXPECT_TRUE(access_manager().IsTypePrefetched(kOrderType));
  EXPECT_TRUE(access_manager().IsTypePrefetched(kPassportType));
}

// Tests that prefetched entities are evicted with a 30-minute TTL, and that the
// TTL is tracked per entity type.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest, PrefetchedEntities_TTL) {
  // 1. Prefetch Passport.
  PrefetchMaskedPassportAndGetGuid();
  EXPECT_TRUE(access_manager().IsTypePrefetched(kPassportType));
  EXPECT_FALSE(access_manager().IsTypePrefetched(kDriversLicenseType));

  // Fast forward half TTL (Passport still valid).
  FastForwardBy(kPrefetchCacheTTL / 2);
  EXPECT_TRUE(access_manager().IsTypePrefetched(kPassportType));

  // 2. Prefetch DL at half TTL.
  personal_context::proto::ContextMemoryAmbientAutofillResponse
      dl_presence_response;
  dl_presence_response.add_entities()
      ->mutable_sensitive_pii_presence()
      ->set_type(SensitivePiiPresence::DRIVERS_LICENSE);
  personal_context::proto::ContextMemoryAmbientAutofillResponse
      dl_spii_response;
  *dl_spii_response.add_entities() = CreateDriversLicenseProto(
      {.number = u"DL987",
       .expiration_date = TodayWithDelta(base::Days(365)).c_str()});
  PrefetchContextSync({kDriversLicenseType}, {kDriversLicenseType},
                      dl_presence_response, dl_spii_response);
  EXPECT_TRUE(access_manager().IsTypePrefetched(kPassportType));
  EXPECT_TRUE(access_manager().IsTypePrefetched(kDriversLicenseType));

  // Fast forward past Passport TTL. Passport should expire, DL should be valid.
  EXPECT_CALL(mock_observer(), OnMaskedEntityTypeEvicted(_, kPassportType));
  FastForwardBy(kPrefetchCacheTTL / 2 + base::Seconds(1));
  EXPECT_FALSE(access_manager().IsTypePrefetched(kPassportType));
  EXPECT_TRUE(access_manager().IsTypePrefetched(kDriversLicenseType));

  // Fast forward past DL TTL. DL should expire.
  EXPECT_CALL(mock_observer(),
              OnMaskedEntityTypeEvicted(_, kDriversLicenseType));
  FastForwardBy(kPrefetchCacheTTL / 2 + base::Seconds(1));
  EXPECT_FALSE(access_manager().IsTypePrefetched(kDriversLicenseType));
}

// Tests that a follow-up prefetch request for an already prefetched type
// does nothing, and the original eviction timer correctly clears the cache
// when it expires.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       PrefetchContext_FollowUpRequestNoOp) {
  // 1. Prefetch Passport at T = 0.
  PrefetchMaskedPassportAndGetGuid();
  EXPECT_TRUE(access_manager().IsTypePrefetched(kPassportType));

  // Fast forward half TTL (Passport still valid).
  FastForwardBy(kPrefetchCacheTTL / 2);
  EXPECT_TRUE(access_manager().IsTypePrefetched(kPassportType));

  // 2. Trigger a follow-up prefetch request for Passport at T = TTL/2.
  // Since the cache is still valid, no network request should be made.
  EXPECT_CALL(mock_personal_context_service(), FetchContext).Times(0);
  access_manager().PrefetchContext({kPassportType});

  // Fast forward past the TTL (cached Passport data not valid any more).
  // The original eviction task should have fired and cleared the cache.
  EXPECT_CALL(mock_observer(), OnMaskedEntityTypeEvicted(_, kPassportType));
  FastForwardBy(kPrefetchCacheTTL / 2 + base::Seconds(1));
  EXPECT_FALSE(access_manager().IsTypePrefetched(kPassportType));
}

// Tests that unmasked SPII entities are cached with a 1-minute TTL.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       CacheUnmaskedSpiiEntity_TTL) {
  EntityInstance passport = test::GetPassportEntityInstance(
      {.record_type = EntityInstance::RecordType::kPersonalContext});

  test_api(access_manager()).CacheUnmaskedSpiiEntity(passport);
  EXPECT_EQ(GetUnmaskedSpiiEntitySync(passport.guid()), passport);

  // Fast forward half TTL (still valid).
  FastForwardBy(kUnmaskedSpiiCacheTTL / 2);
  EXPECT_EQ(GetUnmaskedSpiiEntitySync(passport.guid()), passport);

  // Fast forward past TTL (expired).
  FastForwardBy(kUnmaskedSpiiCacheTTL / 2 + base::Seconds(1));
  EXPECT_EQ(GetUnmaskedSpiiEntitySync(passport.guid()), std::nullopt);
}

// Tests that presence signals are cached with a
// kPrefetchedEntitiesAndSignalsCacheTTL TTL.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       CachePresenceSignal_TTL) {
  test_api(access_manager()).CachePresenceSignal(kPassportType);
  EXPECT_TRUE(test_api(access_manager()).IsPresenceSignalCached(kPassportType));

  // Fast forward half TTL (still valid).
  FastForwardBy(kPrefetchCacheTTL / 2);
  EXPECT_TRUE(test_api(access_manager()).IsPresenceSignalCached(kPassportType));

  // Fast forward past TTL (expired).
  FastForwardBy(kPrefetchCacheTTL / 2 + base::Seconds(1));
  EXPECT_FALSE(
      test_api(access_manager()).IsPresenceSignalCached(kPassportType));
}

// Tests that ServerHasSpiiPresenceSignal returns true if presence signals are
// cached for a type.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       ServerHasSpiiPresenceSignal) {
  EntityInstance passport = test::GetPassportEntityInstance(
      {.record_type = EntityInstance::RecordType::kPersonalContext});

  // 1. Initially, no data is available.
  EXPECT_FALSE(access_manager().ServerHasSpiiPresenceSignal(kPassportType));

  // 2. Presence signal cached.
  test_api(access_manager()).CachePresenceSignal(kPassportType);
  EXPECT_TRUE(access_manager().ServerHasSpiiPresenceSignal(kPassportType));
}

// Tests that ServerHasSpiiPresenceSignal remains true even after the masked
// entity was unmasked (fetched).
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       ServerHasSpiiPresenceSignal_TrueAfterUnmasking) {
  // 1. Prefetch (masked) Passport.
  PrefetchMaskedPassportAndGetGuid();
  ASSERT_TRUE(access_manager().IsTypePrefetched(kPassportType));

  // Server should have data available after prefetch (presence signal cached).
  EXPECT_TRUE(access_manager().ServerHasSpiiPresenceSignal(kPassportType));
}

// Tests that if the masked SPII response finishes first (which populates the
// prefetch cache and sets the status to Success), a subsequent presence signal
// response (from the first request) still correctly caches the presence signal,
// so ServerHasSpiiPresenceSignal() returns true.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       PresenceResponseAfterSpiiResponsePopulatesPresenceCache) {
  base::test::TestFuture<personal_context::FetchContextCallback>
      presence_callback_future;
  base::test::TestFuture<personal_context::FetchContextCallback>
      spii_callback_future;

  std::vector<personal_context::proto::EntityType> expected_types = {
      personal_context::proto::EntityType::PASSPORT};

  EXPECT_CALL(
      mock_personal_context_service(),
      FetchContext(
          personal_context::proto::CONTEXT_MEMORY_FEATURE_AMBIENT_AUTOFILL,
          MatchContextFetchRequest(expected_types, true), _, _))
      .WillOnce(WithArg<3>(InvokeFuture(presence_callback_future)));

  EXPECT_CALL(
      mock_personal_context_service(),
      FetchContext(
          personal_context::proto::CONTEXT_MEMORY_FEATURE_AMBIENT_AUTOFILL,
          MatchContextFetchRequest(expected_types, false), _, _))
      .WillOnce(WithArg<3>(InvokeFuture(spii_callback_future)));

  // 1. Trigger the prefetch.
  access_manager().PrefetchContext({kPassportType});

  // 2. Mock responses.
  personal_context::proto::ContextMemoryAmbientAutofillResponse spii_response;
  *spii_response.add_entities() = CreatePassportProto(
      {.number = u"P123",
       .expiry_date = TodayWithDelta(base::Days(365)).c_str()});

  personal_context::proto::ContextMemoryAmbientAutofillResponse
      presence_response;
  presence_response.add_entities()->mutable_sensitive_pii_presence()->set_type(
      SensitivePiiPresence::PASSPORT);

  // 3. Complete SPII request (Request 2) first.
  EXPECT_CALL(mock_observer(),
              OnPrefetchContextComplete(_, Optional(Not(IsEmpty()))));
  spii_callback_future.Take().Run(FetchContextSuccess(spii_response));

  EXPECT_TRUE(access_manager().IsTypePrefetched(kPassportType));

  // 4. Complete Presence request (Request 1) second.
  EXPECT_CALL(mock_observer(),
              OnPrefetchContextComplete(_, Optional(IsEmpty())));
  presence_callback_future.Take().Run(FetchContextSuccess(presence_response));

  // `ServerHasSpiiPresenceSignal` should now return true even if the presence
  // signal arrived after the SPII data was cached.
  EXPECT_TRUE(access_manager().ServerHasSpiiPresenceSignal(kPassportType));
}

// Tests that resetting the state for a type evicts any existing prefetched
// entities of that type.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest, ResetStateForType) {
  // Prefetch passport.
  PrefetchMaskedPassportAndGetGuid();
  EXPECT_TRUE(access_manager().IsTypePrefetched(kPassportType));

  // Reset the prefetch state. Should evict the passport.
  EXPECT_CALL(mock_observer(), OnMaskedEntityTypeEvicted(_, kPassportType));
  test_api(access_manager()).ResetStateForType(kPassportType);
  EXPECT_FALSE(access_manager().IsTypePrefetched(kPassportType));
}

// Tests that natural expiration of the prefetched state also evicts any
// corresponding unmasked SPII entities, even if they haven't reached their
// individual TTL yet.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       PrefetchedEntities_ExpirationResetsUnmaskedCache) {
  // 1. Prefetch a (masked) Passport at T=0.
  EntityInstance::EntityId passport_guid = PrefetchMaskedPassportAndGetGuid();
  EXPECT_TRUE(access_manager().IsTypePrefetched(kPassportType));

  // 2. Fast forward to shortly before before TTL expiration.
  constexpr base::TimeDelta kDeltaBeforeExpiry = base::Seconds(30);
  FastForwardBy(kPrefetchCacheTTL - kDeltaBeforeExpiry);

  // The prefetched state is still valid (expires in 30 seconds).
  EXPECT_TRUE(access_manager().IsTypePrefetched(kPassportType));

  // 3. Cache unmasked SPII Passport shortly before TTL expiration.
  EntityInstance passport_unmasked = test::GetPassportEntityInstance(
      {.record_type = EntityInstance::RecordType::kPersonalContext});
  // Use the same GUID as the masked one to ensure they are linked.
  passport_unmasked = passport_unmasked.CopyWithNewEntityId(passport_guid);
  test_api(access_manager()).CacheUnmaskedSpiiEntity(passport_unmasked);
  EXPECT_EQ(GetUnmaskedSpiiEntitySync(passport_guid), passport_unmasked);

  // 4. Fast forward to TTL + 1s. The prefetched entity expires.
  // This should also trigger the eviction of the unmasked SPII cache.
  EXPECT_CALL(mock_observer(), OnMaskedEntityTypeEvicted(_, kPassportType));
  FastForwardBy(kDeltaBeforeExpiry + base::Seconds(1));
  EXPECT_FALSE(access_manager().IsTypePrefetched(kPassportType));
  EXPECT_EQ(GetUnmaskedSpiiEntitySync(passport_guid), std::nullopt);
}

// Tests that GetUnmaskedSpiiEntity returns the cached entity immediately
// without calling the service if it is already in the unmasked cache.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       GetUnmaskedSpiiEntity_CacheHit) {
  EntityInstance passport = test::GetPassportEntityInstance(
      {.record_type = EntityInstance::RecordType::kPersonalContext});

  test_api(access_manager()).CacheUnmaskedSpiiEntity(passport);

  // No service call expected.
  EXPECT_CALL(mock_personal_context_service(), FetchPiiEntities).Times(0);
  EXPECT_EQ(GetUnmaskedSpiiEntitySync(passport.guid()), passport);
  histogram_tester().ExpectUniqueSample(
      "Autofill.Ai.Unmask.Result.PersonalContext",
      AutofillAiUnmaskResult::kCacheHit, 1);
}

// Tests that GetUnmaskedSpiiEntity triggers a service call on cache miss
// (when the masked entity is prefetched), caches the unmasked result,
// and returns it.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       GetUnmaskedSpiiEntity_CacheMiss_Success) {
  // 1. Prefetch (masked) Passport.
  EntityInstance::EntityId passport_guid = PrefetchMaskedPassportAndGetGuid();
  ASSERT_TRUE(access_manager().IsTypePrefetched(kPassportType));

  // 2. Prepare unmasked response.
  personal_context::proto::FetchPiiEntitiesResponse expected_response;
  *expected_response.add_entities() = CreatePassportProto(
      {.number = u"P123_UNMASKED",
       .expiry_date = TodayWithDelta(base::Days(365)).c_str()});

  EXPECT_CALL(mock_personal_context_service(), FetchPiiEntities(_, _, _))
      .WillOnce(RunOnceCallback<2>(personal_context::FetchPiiEntitiesResult(
          base::ok(std::move(expected_response)))));

  // Call GetUnmaskedSpiiEntity.
  {
    std::optional<EntityInstance> result =
        GetUnmaskedSpiiEntitySync(passport_guid);
    ASSERT_TRUE(result.has_value());
    // The result should be unmasked and have the same GUID.
    EXPECT_FALSE(result->IsMaskedEntity());
    EXPECT_EQ(result->guid(), passport_guid);
    EXPECT_EQ(
        result->attribute(AttributeType(AttributeTypeName::kPassportNumber))
            ->GetCompleteRawInfo(),
        u"P123_UNMASKED");
  }
  histogram_tester().ExpectUniqueSample(
      "Autofill.Ai.Unmask.Result.PersonalContext",
      AutofillAiUnmaskResult::kSuccess, 1);

  // Verify that the unmasked passport is now cached in the unmasked cache by
  // calling `GetUnmaskedSpiiEntitySync` again and ensuring no service call
  // is made.
  EXPECT_CALL(mock_personal_context_service(), FetchPiiEntities).Times(0);
  {
    std::optional<EntityInstance> cached_result =
        GetUnmaskedSpiiEntitySync(passport_guid);
    ASSERT_TRUE(cached_result.has_value());
    EXPECT_EQ(cached_result->guid(), passport_guid);
    EXPECT_FALSE(cached_result->IsMaskedEntity());
  }
  histogram_tester().ExpectBucketCount(
      "Autofill.Ai.Unmask.Result.PersonalContext",
      AutofillAiUnmaskResult::kCacheHit, 1);
}

// Tests that `GetUnmaskedSpiiEntity` returns `std::nullopt` immediately
// if the requested entity is not prefetched.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       GetUnmaskedSpiiEntity_NotPrefetched) {
  EntityInstance::EntityId unknown_id("unknown_id");

  // No service call expected because it's not prefetched.
  EXPECT_CALL(mock_personal_context_service(), FetchPiiEntities).Times(0);
  EXPECT_EQ(GetUnmaskedSpiiEntitySync(unknown_id), std::nullopt);
  histogram_tester().ExpectTotalCount(
      "Autofill.Ai.Unmask.Result.PersonalContext", 0);
}

// Tests that `GetUnmaskedSpiiEntity` returns `std::nullopt` if the service call
// fails.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       GetUnmaskedSpiiEntity_ServiceFailure) {
  // 1. Prefetch (masked) Passport.
  EntityInstance::EntityId passport_guid = PrefetchMaskedPassportAndGetGuid();

  ContextMemoryError expected_error = ContextMemoryError::FromExecutionError(
      ContextMemoryError::ExecutionError::kGenericFailure);

  EXPECT_CALL(mock_personal_context_service(), FetchPiiEntities(_, _, _))
      .WillOnce(RunOnceCallback<2>(personal_context::FetchPiiEntitiesResult(
          base::unexpected(expected_error))));

  EXPECT_EQ(GetUnmaskedSpiiEntitySync(passport_guid), std::nullopt);
  histogram_tester().ExpectUniqueSample(
      "Autofill.Ai.Unmask.Result.PersonalContext",
      AutofillAiUnmaskResult::kNetworkError, 1);
}

// Tests that when the service call returns a 200 OK with no entities,
// kEmptyResponse is logged to the Unmask.Result metric.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       GetUnmaskedSpiiEntity_EmptyResponse) {
  EntityInstance::EntityId passport_guid = PrefetchMaskedPassportAndGetGuid();

  personal_context::proto::FetchPiiEntitiesResponse empty_response;

  EXPECT_CALL(mock_personal_context_service(), FetchPiiEntities(_, _, _))
      .WillOnce(RunOnceCallback<2>(personal_context::FetchPiiEntitiesResult(
          base::ok(std::move(empty_response)))));

  EXPECT_EQ(GetUnmaskedSpiiEntitySync(passport_guid), std::nullopt);
  histogram_tester().ExpectUniqueSample(
      "Autofill.Ai.Unmask.Result.PersonalContext",
      AutofillAiUnmaskResult::kEmptyResponse, 1);
}

// Tests that when the service call returns a ResponseParseError,
// kParsingError is logged to the Unmask.Result metric.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       GetUnmaskedSpiiEntity_ResponseParseError) {
  EntityInstance::EntityId passport_guid = PrefetchMaskedPassportAndGetGuid();

  ContextMemoryError expected_error = ContextMemoryError::FromExecutionError(
      ContextMemoryError::ExecutionError::kResponseParseError);

  EXPECT_CALL(mock_personal_context_service(), FetchPiiEntities(_, _, _))
      .WillOnce(RunOnceCallback<2>(personal_context::FetchPiiEntitiesResult(
          base::unexpected(expected_error))));

  EXPECT_EQ(GetUnmaskedSpiiEntitySync(passport_guid), std::nullopt);
  histogram_tester().ExpectUniqueSample(
      "Autofill.Ai.Unmask.Result.PersonalContext",
      AutofillAiUnmaskResult::kParsingError, 1);
}

// Tests that when OnEligibilityStateChanged is called with a disabled state,
// all state is wiped.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest, WipeStateOnDisablement) {
  // 1. Prefetch a (masked) passport.
  PrefetchMaskedPassportAndGetGuid();
  EXPECT_TRUE(access_manager().IsTypePrefetched(kPassportType));

  // 2. Call OnEligibilityStateChanged with an ENABLED state. State should not
  // be wiped.
  access_manager().OnEligibilityStateChanged(
      personal_context::PersonalContextEligibilityState::kEligible);
  EXPECT_TRUE(access_manager().IsTypePrefetched(kPassportType));

  // 3. Call OnEligibilityStateChanged with a DISABLED state. State should be
  // wiped.
  EXPECT_CALL(mock_observer(), OnMaskedEntityTypeEvicted(_, kPassportType));
  access_manager().OnEligibilityStateChanged(
      personal_context::PersonalContextEligibilityState::kDisabledNotEligible);
  EXPECT_FALSE(access_manager().IsTypePrefetched(kPassportType));
}

// Tests that when OnContextSourceDisabled is called, all cached state is wiped.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       WipeStateOnContextSourceDisabled) {
  EntityInstance::EntityId passport_guid = PrefetchMaskedPassportAndGetGuid();
  EntityInstance passport_unmasked =
      test::GetPassportEntityInstance(
          {.record_type = EntityInstance::RecordType::kPersonalContext})
          .CopyWithNewEntityId(passport_guid);
  test_api(access_manager()).CacheUnmaskedSpiiEntity(passport_unmasked);

  ASSERT_TRUE(access_manager().IsTypePrefetched(kPassportType));
  ASSERT_TRUE(access_manager().ServerHasSpiiPresenceSignal(kPassportType));
  ASSERT_EQ(GetUnmaskedSpiiEntitySync(passport_guid), passport_unmasked);

  EXPECT_CALL(mock_observer(), OnMaskedEntityTypeEvicted(_, kPassportType));
  access_manager().OnContextSourceDisabled();

  EXPECT_FALSE(access_manager().IsTypePrefetched(kPassportType));
  EXPECT_FALSE(access_manager().ServerHasSpiiPresenceSignal(kPassportType));
  EXPECT_EQ(GetUnmaskedSpiiEntitySync(passport_guid), std::nullopt);
}

// Tests that a pending request blocks subsequent requests for the same type.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       PendingRequestBlocksSubsequent) {
  const DenseSet<EntityType> requested_types = {kOrderType};

  base::test::TestFuture<personal_context::FetchContextCallback> future;
  EXPECT_CALL(
      mock_personal_context_service(),
      FetchContext(
          personal_context::proto::CONTEXT_MEMORY_FEATURE_AMBIENT_AUTOFILL, _,
          _, _))
      .WillOnce(WithArg<3>(InvokeFuture(future)));

  // First request should trigger FetchContext.
  access_manager().PrefetchContext(requested_types);
  ASSERT_TRUE(future.IsReady());

  // Second request for the same type should NOT trigger FetchContext.
  EXPECT_CALL(mock_personal_context_service(), FetchContext).Times(0);
  access_manager().PrefetchContext(requested_types);

  // It isn't prefetched yet.
  EXPECT_FALSE(access_manager().IsTypePrefetched(kOrderType));

  // Resolve the first request.
  personal_context::proto::ContextMemoryAmbientAutofillResponse response;
  future.Take().Run(FetchContextSuccess(response));

  // Now it is prefetched.
  EXPECT_TRUE(access_manager().IsTypePrefetched(kOrderType));
}

// Tests that failed requests trigger exponential backoff.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest, FailureTriggersBackoff) {
  const DenseSet<EntityType> requested_types = {kOrderType};

  ContextMemoryError expected_error = ContextMemoryError::FromExecutionError(
      ContextMemoryError::ExecutionError::kGenericFailure);

  personal_context::proto::ContextMemoryAmbientAutofillResponse response;

  MockFunction<void(std::string_view)> check;
  {
    InSequence s;
    // 1. First failure.
    EXPECT_CALL(
        mock_personal_context_service(),
        FetchContext(
            personal_context::proto::CONTEXT_MEMORY_FEATURE_AMBIENT_AUTOFILL, _,
            _, _))
        .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
            base::unexpected(expected_error))));
    EXPECT_CALL(check, Call("1. First failure"));

    // 2. Immediate retry should be blocked by backoff (1s delay).
    EXPECT_CALL(check, Call("2. Immediate retry"));

    // 3. Fast forward 500ms (still blocked).
    EXPECT_CALL(check, Call("3. Fast forward 500ms"));

    // 4. Fast forward another 500ms (total 1s, backoff expired).
    // Second failure.
    EXPECT_CALL(
        mock_personal_context_service(),
        FetchContext(
            personal_context::proto::CONTEXT_MEMORY_FEATURE_AMBIENT_AUTOFILL, _,
            _, _))
        .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
            base::unexpected(expected_error))));
    EXPECT_CALL(check, Call("4. Second failure"));

    // 5. Immediate retry should be blocked by backoff (2s delay now).
    EXPECT_CALL(check, Call("5. Immediate retry"));

    // 6. Fast forward 1.5s (still blocked).
    EXPECT_CALL(check, Call("6. Fast forward 1.5s"));

    // 7. Fast forward another 500ms (total 2s, backoff expired).
    // This time it succeeds.
    EXPECT_CALL(
        mock_personal_context_service(),
        FetchContext(
            personal_context::proto::CONTEXT_MEMORY_FEATURE_AMBIENT_AUTOFILL, _,
            _, _))
        .WillOnce(RunOnceCallback<3>(FetchContextSuccess(response)));
    EXPECT_CALL(check, Call("7. Success"));

    // 9. Success resets failure count.
    EXPECT_CALL(
        mock_personal_context_service(),
        FetchContext(
            personal_context::proto::CONTEXT_MEMORY_FEATURE_AMBIENT_AUTOFILL, _,
            _, _))
        .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
            base::unexpected(expected_error))));
    EXPECT_CALL(check, Call("9. Reset success"));
  }

  // 1. First failure.
  access_manager().PrefetchContext(requested_types);
  EXPECT_FALSE(access_manager().IsTypePrefetched(kOrderType));
  check.Call("1. First failure");

  // 2. Immediate retry should be blocked by backoff (1s delay).
  access_manager().PrefetchContext(requested_types);
  check.Call("2. Immediate retry");

  // 3. Fast forward 500ms (still blocked).
  FastForwardBy(base::Milliseconds(500));
  access_manager().PrefetchContext(requested_types);
  check.Call("3. Fast forward 500ms");

  // 4. Fast forward another 500ms (total 1s, backoff expired).
  FastForwardBy(base::Milliseconds(500));
  access_manager().PrefetchContext(requested_types);
  check.Call("4. Second failure");

  // 5. Immediate retry should be blocked by backoff (2s delay now).
  access_manager().PrefetchContext(requested_types);
  check.Call("5. Immediate retry");

  // 6. Fast forward 1.5s (still blocked).
  FastForwardBy(base::Milliseconds(1500));
  access_manager().PrefetchContext(requested_types);
  check.Call("6. Fast forward 1.5s");

  // 7. Fast forward another 500ms (total 2s, backoff expired).
  FastForwardBy(base::Milliseconds(500));
  access_manager().PrefetchContext(requested_types);
  EXPECT_TRUE(access_manager().IsTypePrefetched(kOrderType));
  check.Call("7. Success");

  // 8. Expire the prefetched state.
  FastForwardBy(kPrefetchCacheTTL + base::Seconds(1));
  EXPECT_FALSE(access_manager().IsTypePrefetched(kOrderType));

  // 9. Request again, should succeed immediately because failure count was
  // reset on success.
  access_manager().PrefetchContext(requested_types);
  check.Call("9. Reset success");
}

// Tests that the prefetch status transitions correctly (`kNotStarted` ->
// `kPending` -> `kSuccess` -> `kNotStarted`) and the observer is notified
// with success = true when a prefetch request succeeds.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       PrefetchStatusAndObserverSuccess) {
  EXPECT_EQ(access_manager().GetPrefetchStatusByEntityType(kOrderType),
            RequestStatus::kNotStarted);

  base::test::TestFuture<personal_context::FetchContextCallback> future;
  EXPECT_CALL(mock_personal_context_service(), FetchContext)
      .WillOnce(WithArg<3>(InvokeFuture(future)));

  // 1. Start prefetch. Status should transition to `kPending`.
  access_manager().PrefetchContext({kOrderType});
  EXPECT_EQ(access_manager().GetPrefetchStatusByEntityType(kOrderType),
            RequestStatus::kPending);

  // 2. Resolve request successfully. Status should transition to `kSuccess`,
  // and observer should be notified with success = true.
  personal_context::proto::ContextMemoryAmbientAutofillResponse response;

  EXPECT_CALL(mock_observer(),
              OnPrefetchContextComplete(_, Optional(IsEmpty())));
  future.Take().Run(FetchContextSuccess(response));

  EXPECT_EQ(access_manager().GetPrefetchStatusByEntityType(kOrderType),
            RequestStatus::kSuccess);

  // 3. Fast forward (TTL expires). Status should transition back to
  // `kNotStarted`.
  FastForwardBy(kPrefetchCacheTTL + base::Seconds(1));
  EXPECT_EQ(access_manager().GetPrefetchStatusByEntityType(kOrderType),
            RequestStatus::kNotStarted);
}

// Tests that the prefetch status transitions correctly (`kNotStarted` ->
// `kPending` -> `kFailure` -> `kNotStarted`) and the observer is notified
// with success = false when a prefetch request fails.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       PrefetchStatusAndObserverFailure) {
  EXPECT_EQ(access_manager().GetPrefetchStatusByEntityType(kOrderType),
            RequestStatus::kNotStarted);

  base::test::TestFuture<personal_context::FetchContextCallback> future;
  EXPECT_CALL(mock_personal_context_service(), FetchContext)
      .WillOnce(WithArg<3>(InvokeFuture(future)));

  // 1. Start prefetch. Status should transition to `kPending`.
  access_manager().PrefetchContext({kOrderType});
  EXPECT_EQ(access_manager().GetPrefetchStatusByEntityType(kOrderType),
            RequestStatus::kPending);

  // 2. Resolve request with failure. Status should transition to `kFailure`,
  // and observer should be notified with success = false.
  EXPECT_CALL(mock_observer(), OnPrefetchContextComplete(_, Eq(std::nullopt)));
  ContextMemoryError expected_error = ContextMemoryError::FromExecutionError(
      ContextMemoryError::ExecutionError::kGenericFailure);
  future.Take().Run(
      personal_context::FetchContextResult(base::unexpected(expected_error)));

  EXPECT_EQ(access_manager().GetPrefetchStatusByEntityType(kOrderType),
            RequestStatus::kFailure);

  // 3. Wipe state. Status should transition back to `kNotStarted`.
  access_manager().OnEligibilityStateChanged(
      personal_context::PersonalContextEligibilityState::kDisabledNotEligible);
  EXPECT_EQ(access_manager().GetPrefetchStatusByEntityType(kOrderType),
            RequestStatus::kNotStarted);
}

// Tests that calling PrefetchContext when all types are
// prefetched indeed notifies the observer synchronously.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       PrefetchWhenAlreadyPrefetchedNotifiesObserver) {
  MockAutofillAiPersonalContextAccessManagerObserver observer;
  access_manager().AddObserver(&observer);

  // 1. Prefetch Passport.
  PrefetchMaskedPassportAndGetGuid();

  // 2. Call Prefetch again. Expect observer to be notified synchronously.
  EXPECT_CALL(observer, OnPrefetchContextComplete(_, Optional(IsEmpty())));
  access_manager().PrefetchContext({kPassportType});
}

// Tests that unmasked SPII entities are cached with a configurable TTL.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       CacheUnmaskedSpiiEntity_TTL_Configurable) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kAutofillAmbientAutofill,
      {{features::kAutofillAmbientAutofillUnmaskedSpiiCacheTTL.name, "2m"}});

  EntityInstance passport = test::GetPassportEntityInstance(
      {.record_type = EntityInstance::RecordType::kPersonalContext});

  test_api(access_manager()).CacheUnmaskedSpiiEntity(passport);
  EXPECT_EQ(GetUnmaskedSpiiEntitySync(passport.guid()), passport);

  // Fast forward 90 seconds (still valid, past the default 1-min TTL).
  FastForwardBy(base::Seconds(90));
  EXPECT_EQ(GetUnmaskedSpiiEntitySync(passport.guid()), passport);

  // Fast forward another 31 seconds (expired, Total T = 121s).
  FastForwardBy(base::Seconds(31));
  EXPECT_EQ(GetUnmaskedSpiiEntitySync(passport.guid()), std::nullopt);
}

// Tests that presence signals are cached with a configurable TTL.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       CachePresenceSignal_TTL_Configurable) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kAutofillAmbientAutofill,
      {{features::kAutofillAmbientAutofillPrefetchedEntitiesAndSignalsCacheTTL
            .name,
        "10m"}});

  test_api(access_manager()).CachePresenceSignal(kPassportType);
  EXPECT_TRUE(test_api(access_manager()).IsPresenceSignalCached(kPassportType));

  // Fast forward 5 minutes (still valid).
  FastForwardBy(base::Minutes(5));
  EXPECT_TRUE(test_api(access_manager()).IsPresenceSignalCached(kPassportType));

  // Fast forward another 6 minutes (expired, Total T = 11m, past the 10m TTL).
  FastForwardBy(base::Minutes(6));
  EXPECT_FALSE(
      test_api(access_manager()).IsPresenceSignalCached(kPassportType));
}

// Tests that PrefetchContext uses the configurable TTL for cache freshness.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       PrefetchContext_TTL_Configurable) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kAutofillAmbientAutofill,
      {{features::kAutofillAmbientAutofillPrefetchedEntitiesAndSignalsCacheTTL
            .name,
        "10m"},
       {features::kAutofillAmbientAutofillSupportedEntityTypes.name,
        kSupportedEntityTypes}});

  // 1. Initial prefetch at T = 0.
  PrefetchMaskedPassportAndGetGuid();
  EXPECT_TRUE(access_manager().IsTypePrefetched(kPassportType));

  // Fast forward 5 minutes (Passport still valid).
  FastForwardBy(base::Minutes(5));
  EXPECT_TRUE(access_manager().IsTypePrefetched(kPassportType));

  // 2. Trigger a follow-up prefetch request for Passport at T = 5.
  // Since the cache is still valid, no network request should be made.
  EXPECT_CALL(mock_personal_context_service(), FetchContext).Times(0);
  access_manager().PrefetchContext({kPassportType});

  // Fast forward another 6 minutes (Total T = 11, past the 10-min TTL).
  // The original eviction task should have fired at T = 10 and cleared the
  // cache.
  EXPECT_CALL(mock_observer(), OnMaskedEntityTypeEvicted(_, kPassportType));
  FastForwardBy(base::Minutes(6));
  EXPECT_FALSE(access_manager().IsTypePrefetched(kPassportType));
}

// Tests that the state is reset when the personal context settings toggle is
// turned off.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       ResetAllStateOnTogglePrefChangedOff) {
  PrefetchMaskedPassportAndGetGuid();
  ASSERT_TRUE(access_manager().IsTypePrefetched(kPassportType));

  // Set the toggle pref to false. This should trigger eviction.
  EXPECT_CALL(mock_observer(), OnMaskedEntityTypeEvicted(_, kPassportType));
  pref_service_.SetBoolean(
      personal_context::prefs::kPersonalContextInAutofillSettingsToggleStatus,
      false);

  // Verify that the state is wiped.
  EXPECT_FALSE(access_manager().IsTypePrefetched(kPassportType));
}

// Tests that `Autofill.Ai.PersonalContext.NonEligibilityReason` is logged after
// a 30-second startup delay.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       LogsAmbientNonEligibilityReasonAfterStartupDelay) {
  // Before the startup delay, startup logging should not have occurred.
  histogram_tester().ExpectTotalCount(
      "Autofill.Ai.PersonalContext.NonEligibilityReason", 0);

  // Fast forward past startup delay to trigger startup logging.
  FastForwardBy(kNonEligibilityLoggingDelayOnStartup + base::Seconds(1));

  histogram_tester().ExpectTotalCount(
      "Autofill.Ai.PersonalContext.NonEligibilityReason", 1);
}

// Tests that `Autofill.Ai.PersonalContext.NonEligibilityReason` is logged on
// settings toggle updates after the startup delay has elapsed.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       LogsAmbientNonEligibilityReasonOnToggleChange) {
  FastForwardBy(kNonEligibilityLoggingDelayOnStartup + base::Seconds(1));

  histogram_tester().ExpectBucketCount(
      "Autofill.Ai.PersonalContext.NonEligibilityReason",
      personal_context::PersonalContextNonEligibilityReason::kEligible, 1);

  pref_service_.SetBoolean(
      personal_context::prefs::kPersonalContextInAutofillSettingsToggleStatus,
      false);
  histogram_tester().ExpectBucketCount(
      "Autofill.Ai.PersonalContext.NonEligibilityReason",
      personal_context::PersonalContextNonEligibilityReason::
          kPersonalIntelligencePrefDisabled,
      1);

  pref_service_.SetBoolean(
      personal_context::prefs::kPersonalContextInAutofillSettingsToggleStatus,
      true);
  histogram_tester().ExpectBucketCount(
      "Autofill.Ai.PersonalContext.NonEligibilityReason",
      personal_context::PersonalContextNonEligibilityReason::kEligible, 2);
}

// Tests that `PrefetchContext` populates an empty `client_id` when local device
// info is unavailable.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       PrefetchContext_EmptyClientIdWhenLocalDeviceInfoUnavailable) {
  fake_device_info_sync_service().GetLocalDeviceInfoProvider()->SetReady(false);

  EXPECT_CALL(
      mock_personal_context_service(),
      FetchContext(
          personal_context::proto::CONTEXT_MEMORY_FEATURE_AMBIENT_AUTOFILL,
          MatchContextFetchRequestWithClientId(
              std::vector<personal_context::proto::EntityType>{
                  AutofillEntityTypeToPersonalContextEntityType(kOrderType)},
              /*expected_presence=*/false,
              /*expected_client_id=*/""),
          _, _));

  access_manager().PrefetchContext({kOrderType});
}

// Tests that prefetched personal context entities that are suppressed in the
// `PersonalContextEntityMetadataManager` are filtered out before notifying
// observers.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       PrefetchContext_SuppressedEntitiesAreFiltered) {
  personal_context::proto::ContextMemoryAmbientAutofillResponse response;
  *response.add_entities() = CreateOrderProto({.id = u"ORD1",
                                               .date = TodayWithDelta().c_str(),
                                               .merchant_name = u"Merchant1"});
  *response.add_entities() = CreateOrderProto({.id = u"ORD2",
                                               .date = TodayWithDelta().c_str(),
                                               .merchant_name = u"Merchant2"});

  entity_metadata_manager().SuppressEntity(
      *PersonalContextEntityToEntityInstance(response.entities(0)));

  EXPECT_CALL(mock_observer(),
              OnPrefetchContextComplete(
                  _, Optional(ElementsAre(HasAttributeWithValue(
                         AttributeTypeName::kOrderId, u"ORD2")))));

  PrefetchContextSync({kOrderType}, {}, response);

  histogram_tester().ExpectUniqueSample(
      "Autofill.Ai.Suppression.EntitiesFilteredPerPrefetch", 1, 1);
}

// Tests that suppressing an entity evicts cached masked entities and re-emits
// the remaining unsuppressed entities.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       OnEntitySuppressionsChanged_SuppressEntityEvictsAndReemits) {
  personal_context::proto::ContextMemoryAmbientAutofillResponse response;
  *response.add_entities() = CreateOrderProto({.id = u"ORD1",
                                               .date = TodayWithDelta().c_str(),
                                               .merchant_name = u"Merchant1"});
  *response.add_entities() = CreateOrderProto({.id = u"ORD2",
                                               .date = TodayWithDelta().c_str(),
                                               .merchant_name = u"Merchant2"});

  EXPECT_CALL(mock_observer(), OnPrefetchContextComplete);
  PrefetchContextSync({kOrderType}, {}, response);

  InSequence s;
  EXPECT_CALL(mock_observer(),
              OnMaskedEntityTypeEvicted(Ref(access_manager()), kOrderType));
  EXPECT_CALL(mock_observer(),
              OnPrefetchContextComplete(
                  _, Optional(ElementsAre(HasAttributeWithValue(
                         AttributeTypeName::kOrderId, u"ORD2")))));

  entity_metadata_manager().SuppressEntity(
      *PersonalContextEntityToEntityInstance(response.entities(0)));
}

// Tests that unsuppressing an entity evicts cached masked entities and re-emits
// all newly unsuppressed entities.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       OnEntitySuppressionsChanged_UnsuppressEntityEvictsAndReemits) {
  personal_context::proto::ContextMemoryAmbientAutofillResponse response;
  *response.add_entities() = CreateOrderProto({.id = u"ORD1",
                                               .date = TodayWithDelta().c_str(),
                                               .merchant_name = u"Merchant1"});
  *response.add_entities() = CreateOrderProto({.id = u"ORD2",
                                               .date = TodayWithDelta().c_str(),
                                               .merchant_name = u"Merchant2"});

  EntityInstance order1_instance =
      *PersonalContextEntityToEntityInstance(response.entities(0));
  entity_metadata_manager().SuppressEntity(order1_instance);

  EXPECT_CALL(mock_observer(), OnPrefetchContextComplete);
  PrefetchContextSync({kOrderType}, {}, response);

  InSequence s;
  EXPECT_CALL(mock_observer(),
              OnMaskedEntityTypeEvicted(Ref(access_manager()), kOrderType));
  EXPECT_CALL(
      mock_observer(),
      OnPrefetchContextComplete(
          _,
          Optional(UnorderedElementsAre(
              HasAttributeWithValue(AttributeTypeName::kOrderId, u"ORD1"),
              HasAttributeWithValue(AttributeTypeName::kOrderId, u"ORD2")))));

  entity_metadata_manager().UndoInSessionSuppressedEntity(
      order1_instance.guid());
}

// Tests that OnEntitySuppressionsChanged is a no-op when the proto cache is
// empty.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       OnEntitySuppressionsChanged_EmptyCacheIsNoOp) {
  EXPECT_CALL(mock_observer(), OnMaskedEntityTypeEvicted).Times(0);
  EXPECT_CALL(mock_observer(), OnPrefetchContextComplete).Times(0);

  EntityInstance passport = test::GetPassportEntityInstance();
  entity_metadata_manager().SuppressEntity(passport);
}

class AutofillAiPersonalContextAccessManagerImplSpiiCacheTest
    : public AutofillAiPersonalContextAccessManagerImplTest {
 public:
  AutofillAiPersonalContextAccessManagerImplSpiiCacheTest() = default;

  // Prefetches personal context for `requested_types` in a single request as
  // expected when `kAutofillAmbientAutofillSpiiCache` is enabled.
  void PrefetchContextSync(
      DenseSet<EntityType> requested_types,
      const personal_context::proto::ContextMemoryAmbientAutofillResponse&
          response) {
    std::vector<personal_context::proto::EntityType> proto_types;
    for (EntityType type : requested_types) {
      if (!access_manager().IsTypePrefetched(type)) {
        proto_types.push_back(
            AutofillEntityTypeToPersonalContextEntityType(type));
      }
    }

    if (proto_types.empty()) {
      access_manager().PrefetchContext(requested_types);
      return;
    }

    EXPECT_CALL(
        mock_personal_context_service(),
        FetchContext(
            personal_context::proto::CONTEXT_MEMORY_FEATURE_AMBIENT_AUTOFILL,
            MatchContextFetchRequest(proto_types, /*expected_presence=*/false),
            _, _))
        .WillOnce(RunOnceCallback<3>(FetchContextSuccess(response)));

    access_manager().PrefetchContext(requested_types);
  }

  // Helper to create an encrypted proto entity wrapper.
  personal_context::proto::Entity CreateEncryptedEntity(
      std::string_view encrypted_bytes) {
    personal_context::proto::Entity entity;
    entity.set_encrypted_entity(std::string(encrypted_bytes));
    return entity;
  }

  // Helper to create a decrypted passport proto entity.
  personal_context::proto::Entity CreateDecryptedPassportEntity(
      std::string_view passport_number,
      std::string_view passport_name) {
    return CreatePassportProto(
        {.name = base::UTF8ToUTF16(passport_name).c_str(),
         .number = base::UTF8ToUTF16(passport_number).c_str(),
         .expiry_date = TodayWithDelta(base::Days(365)).c_str()});
  }

  // Helper to create a decrypted drivers license proto entity.
  personal_context::proto::Entity CreateDecryptedDriversLicenseEntity(
      std::string_view dl_number,
      std::string_view dl_name) {
    return CreateDriversLicenseProto(
        {.name = base::UTF8ToUTF16(dl_name).c_str(),
         .number = base::UTF8ToUTF16(dl_number).c_str(),
         .expiration_date = TodayWithDelta(base::Days(365)).c_str()});
  }

  // Prefetches a single encrypted Passport entity and returns its GUID.
  EntityInstance::EntityId PrefetchEncryptedPassportAndGetGuid(
      std::string_view encrypted_bytes = "encrypted_passport_bytes",
      std::string_view passport_number = "P123",
      std::string_view passport_name = "John Doe") {
    personal_context::proto::ContextMemoryAmbientAutofillResponse response;
    *response.add_entities() = CreateEncryptedEntity(encrypted_bytes);

    ON_CALL(mock_personal_context_service(),
            DecryptEntity(MatchEncryptedEntity(encrypted_bytes)))
        .WillByDefault(Return(
            CreateDecryptedPassportEntity(passport_number, passport_name)));

    std::vector<EntityInstance> entities;
    MockAutofillAiPersonalContextAccessManagerObserver local_observer;
    base::ScopedObservation<AutofillAiPersonalContextAccessManagerImpl,
                            MockAutofillAiPersonalContextAccessManagerObserver>
        observation{&local_observer};
    observation.Observe(&access_manager());
    ON_CALL(local_observer,
            OnPrefetchContextComplete(_, Optional(Not(IsEmpty()))))
        .WillByDefault(SaveOptSpanToVector<1>(&entities));

    PrefetchContextSync({kPassportType}, response);
    CHECK_EQ(entities.size(), 1u);
    return entities.at(0).guid();
  }

 private:
  base::test::ScopedFeatureList feature_list_{
      features::kAutofillAmbientAutofillSpiiCache};
};

// Tests that `PrefetchContext` populates the `client_id` field of
// `ContextMemoryAmbientAutofillRequest` using the cache GUID retrieved from
// `DeviceInfoSyncService`.
TEST_F(AutofillAiPersonalContextAccessManagerImplSpiiCacheTest,
       PrefetchContext_PopulatesClientIdFromCacheGuid) {
  EXPECT_CALL(
      mock_personal_context_service(),
      FetchContext(
          personal_context::proto::CONTEXT_MEMORY_FEATURE_AMBIENT_AUTOFILL,
          MatchContextFetchRequestWithClientId(
              std::vector<personal_context::proto::EntityType>{
                  AutofillEntityTypeToPersonalContextEntityType(kOrderType)},
              /*expected_presence=*/false,
              /*expected_client_id=*/
              fake_device_info_sync_service()
                  .GetLocalDeviceInfoProvider()
                  ->GetLocalDeviceInfo()
                  ->guid()),
          _, _));

  access_manager().PrefetchContext({kOrderType});
}

// Tests that when `kAutofillAmbientAutofillSpiiCache` is enabled, prefetching
// SPII types sends a single request that does not ask for SPII presence, and
// directly marks the type as prefetched.
TEST_F(AutofillAiPersonalContextAccessManagerImplSpiiCacheTest,
       PrefetchContext_SpiiTypesOnlySendsSingleRequestWithMaskedSpii) {
  const DenseSet<EntityType> requested_types = {kPassportType};

  personal_context::proto::ContextMemoryAmbientAutofillResponse response;
  *response.add_entities() = CreateEncryptedEntity("encrypted_passport_data");

  EXPECT_CALL(mock_personal_context_service(),
              DecryptEntity(MatchEncryptedEntity("encrypted_passport_data")))
      .WillOnce(Return(CreateDecryptedPassportEntity("P12345", "Jane Doe")));

  std::vector<EntityInstance> entities;
  EXPECT_CALL(mock_observer(),
              OnPrefetchContextComplete(_, Optional(Not(IsEmpty()))))
      .WillOnce(SaveOptSpanToVector<1>(&entities));

  PrefetchContextSync(requested_types, response);

  EXPECT_TRUE(access_manager().IsTypePrefetched(kPassportType));
  ASSERT_EQ(entities.size(), 1u);
  EXPECT_TRUE(entities[0].IsMaskedEntity());
  EXPECT_THAT(
      entities,
      UnorderedElementsAre(AllOf(
          HasEntityType(EntityTypeName::kPassport),
          HasAttributeWithValue(AttributeTypeName::kPassportName, u"Jane Doe"),
          // Note that the passport number is masked.
          HasAttributeWithValue(AttributeTypeName::kPassportNumber, u"45"))));
}

// Tests that prefetching a mix of non-SPII and SPII types sends a single
// request containing all types without requesting presence, and marks all types
// as prefetched.
TEST_F(AutofillAiPersonalContextAccessManagerImplSpiiCacheTest,
       PrefetchContext_MixedTypesOnlySendsSingleRequest) {
  const DenseSet<EntityType> requested_types = {kOrderType, kPassportType};

  personal_context::proto::ContextMemoryAmbientAutofillResponse response;
  *response.add_entities() = CreateOrderProto({.id = u"ORD-999",
                                               .date = TodayWithDelta().c_str(),
                                               .merchant_name = u"BestBuy"});

  *response.add_entities() = CreateEncryptedEntity("encrypted_passport_bytes");

  EXPECT_CALL(mock_personal_context_service(),
              DecryptEntity(MatchEncryptedEntity("encrypted_passport_bytes")))
      .WillOnce(Return(CreateDecryptedPassportEntity("P5678", "Alice")));

  std::vector<EntityInstance> entities;
  EXPECT_CALL(mock_observer(),
              OnPrefetchContextComplete(_, Optional(Not(IsEmpty()))))
      .WillOnce(SaveOptSpanToVector<1>(&entities));

  PrefetchContextSync(requested_types, response);

  EXPECT_TRUE(access_manager().IsTypePrefetched(kOrderType));
  EXPECT_TRUE(access_manager().IsTypePrefetched(kPassportType));
  ASSERT_EQ(entities.size(), 2u);
  EXPECT_THAT(
      entities,
      UnorderedElementsAre(
          AllOf(HasEntityType(EntityTypeName::kOrder),
                HasAttributeWithValue(AttributeTypeName::kOrderId, u"ORD-999"),
                HasAttributeWithValue(AttributeTypeName::kOrderMerchantName,
                                      u"BestBuy")),
          AllOf(
              HasEntityType(EntityTypeName::kPassport),
              HasAttributeWithValue(AttributeTypeName::kPassportName, u"Alice"),
              HasAttributeWithValue(AttributeTypeName::kPassportNumber,
                                    u"78"))));
}

// Tests that if decrypting an encrypted entity fails, the entity is dropped,
// but the requested type is still marked as prefetched.
TEST_F(AutofillAiPersonalContextAccessManagerImplSpiiCacheTest,
       PrefetchContext_EncryptedEntityDecryptionFails) {
  const DenseSet<EntityType> requested_types = {kPassportType};

  personal_context::proto::ContextMemoryAmbientAutofillResponse response;
  *response.add_entities() = CreateEncryptedEntity("corrupt_encrypted_data");

  EXPECT_CALL(mock_personal_context_service(),
              DecryptEntity(MatchEncryptedEntity("corrupt_encrypted_data")))
      .WillOnce(Return(std::nullopt));

  std::vector<EntityInstance> entities;
  EXPECT_CALL(mock_observer(),
              OnPrefetchContextComplete(_, Optional(IsEmpty())))
      .WillOnce(SaveOptSpanToVector<1>(&entities));

  PrefetchContextSync(requested_types, response);

  EXPECT_TRUE(access_manager().IsTypePrefetched(kPassportType));
  EXPECT_THAT(entities, IsEmpty());
}

// Tests that if the decrypted entity type was not in `requested_types`,
// it is filtered out and not returned to observers.
TEST_F(AutofillAiPersonalContextAccessManagerImplSpiiCacheTest,
       PrefetchContext_FiltersUnrequestedDecryptedTypes) {
  const DenseSet<EntityType> requested_types = {kPassportType};

  personal_context::proto::ContextMemoryAmbientAutofillResponse response;
  *response.add_entities() = CreateEncryptedEntity("encrypted_dl_data");

  EXPECT_CALL(mock_personal_context_service(),
              DecryptEntity(MatchEncryptedEntity("encrypted_dl_data")))
      .WillOnce(Return(CreateDecryptedDriversLicenseEntity("DL12345", "Bob")));

  std::vector<EntityInstance> entities;
  EXPECT_CALL(mock_observer(),
              OnPrefetchContextComplete(_, Optional(IsEmpty())))
      .WillOnce(SaveOptSpanToVector<1>(&entities));

  PrefetchContextSync(requested_types, response);

  EXPECT_TRUE(access_manager().IsTypePrefetched(kPassportType));
  EXPECT_FALSE(access_manager().IsTypePrefetched(kDriversLicenseType));
  EXPECT_THAT(entities, IsEmpty());
}

// Tests prefetching multiple encrypted entities in the same response.
TEST_F(AutofillAiPersonalContextAccessManagerImplSpiiCacheTest,
       PrefetchContext_MultipleEncryptedEntities) {
  const DenseSet<EntityType> requested_types = {kPassportType,
                                                kDriversLicenseType};

  personal_context::proto::ContextMemoryAmbientAutofillResponse response;
  *response.add_entities() = CreateEncryptedEntity("passport_enc_bytes");
  *response.add_entities() = CreateEncryptedEntity("dl_enc_bytes");

  EXPECT_CALL(mock_personal_context_service(),
              DecryptEntity(MatchEncryptedEntity("passport_enc_bytes")))
      .WillOnce(Return(CreateDecryptedPassportEntity("P100", "John")));
  EXPECT_CALL(mock_personal_context_service(),
              DecryptEntity(MatchEncryptedEntity("dl_enc_bytes")))
      .WillOnce(Return(CreateDecryptedDriversLicenseEntity("DL200", "John")));

  std::vector<EntityInstance> entities;
  EXPECT_CALL(mock_observer(),
              OnPrefetchContextComplete(_, Optional(Not(IsEmpty()))))
      .WillOnce(SaveOptSpanToVector<1>(&entities));

  PrefetchContextSync(requested_types, response);

  EXPECT_TRUE(access_manager().IsTypePrefetched(kPassportType));
  EXPECT_TRUE(access_manager().IsTypePrefetched(kDriversLicenseType));
  ASSERT_EQ(entities.size(), 2u);
  EXPECT_THAT(entities,
              UnorderedElementsAre(
                  AllOf(HasEntityType(EntityTypeName::kPassport),
                        HasAttributeWithValue(
                            AttributeTypeName::kPassportNumber, u"0")),
                  AllOf(HasEntityType(EntityTypeName::kDriversLicense),
                        HasAttributeWithValue(
                            AttributeTypeName::kDriversLicenseNumber, u"00"))));
}

// Tests that prefetched encrypted entities expire after the 30-minute TTL and
// can no longer be unmasked once evicted.
TEST_F(AutofillAiPersonalContextAccessManagerImplSpiiCacheTest,
       PrefetchedEntities_TTL) {
  EntityInstance::EntityId passport_guid =
      PrefetchEncryptedPassportAndGetGuid("enc_bytes", "P123", "John Doe");
  EXPECT_TRUE(access_manager().IsTypePrefetched(kPassportType));

  // Fast forward half TTL (still valid).
  FastForwardBy(kPrefetchCacheTTL / 2);
  EXPECT_TRUE(access_manager().IsTypePrefetched(kPassportType));

  // Fast forward another half TTL + 1s (TTL expires at kPrefetchCacheTTL).
  EXPECT_CALL(mock_observer(), OnMaskedEntityTypeEvicted(_, kPassportType));
  FastForwardBy(kPrefetchCacheTTL / 2 + base::Seconds(1));
  EXPECT_FALSE(access_manager().IsTypePrefetched(kPassportType));

  // The encrypted proto should also be evicted from `prefetched_proto_cache_`.
  EXPECT_CALL(mock_personal_context_service(), DecryptEntity).Times(0);
  EXPECT_EQ(GetUnmaskedSpiiEntitySync(passport_guid), std::nullopt);
}

// Tests that wiping the cache (e.g. when disabling the Personal Context toggle)
// evicts encrypted protos so they cannot be unmasked or resurrected via
// `OnEntitySuppressionsChanged`.
TEST_F(AutofillAiPersonalContextAccessManagerImplSpiiCacheTest,
       WipeCacheEvictsEncryptedProtoAndPreventsResurrection) {
  EntityInstance::EntityId passport_guid =
      PrefetchEncryptedPassportAndGetGuid("enc_bytes", "P123", "John Doe");
  ASSERT_TRUE(access_manager().IsTypePrefetched(kPassportType));

  EXPECT_CALL(mock_observer(), OnMaskedEntityTypeEvicted(_, kPassportType));
  pref_service_.SetBoolean(
      personal_context::prefs::kPersonalContextInAutofillSettingsToggleStatus,
      false);
  EXPECT_FALSE(access_manager().IsTypePrefetched(kPassportType));

  // Post-disablement unmasking must fail without attempting decryption.
  EXPECT_CALL(mock_personal_context_service(), DecryptEntity).Times(0);
  EXPECT_EQ(GetUnmaskedSpiiEntitySync(passport_guid), std::nullopt);

  // Subsequent suppression updates must not resurrect the wiped entity.
  EXPECT_CALL(mock_observer(), OnMaskedEntityTypeEvicted).Times(0);
  EXPECT_CALL(mock_observer(), OnPrefetchContextComplete).Times(0);
  access_manager().OnEntitySuppressionsChanged();
}

// Tests that re-prefetching encrypted entities after TTL expiry evicts prior
// encrypted protos so `OnEntitySuppressionsChanged` does not re-emit stale
// entries from earlier prefetches.
TEST_F(AutofillAiPersonalContextAccessManagerImplSpiiCacheTest,
       RePrefetchAfterTtlExpiryReplacesEncryptedProto) {
  EntityInstance::EntityId first_guid =
      PrefetchEncryptedPassportAndGetGuid("enc_bytes_1", "P111", "John Doe");
  FastForwardBy(kPrefetchCacheTTL + base::Seconds(1));

  EntityInstance::EntityId second_guid =
      PrefetchEncryptedPassportAndGetGuid("enc_bytes_2", "P222", "Jane Roe");
  EXPECT_EQ(GetUnmaskedSpiiEntitySync(first_guid), std::nullopt);

  // Trigger `OnEntitySuppressionsChanged`; only the second encrypted passport
  // should remain in the proto cache.
  EXPECT_CALL(mock_observer(), OnMaskedEntityTypeEvicted(_, kPassportType));
  EXPECT_CALL(
      mock_observer(),
      OnPrefetchContextComplete(_, Optional(ElementsAre(Property(
                                       &EntityInstance::guid, second_guid)))));
  access_manager().OnEntitySuppressionsChanged();
}

// Tests that GetUnmaskedSpiiEntity decrypts and unmasks the entity locally
// on the first call, and serves it from cache on subsequent calls when
// SpiiCache is enabled.
TEST_F(AutofillAiPersonalContextAccessManagerImplSpiiCacheTest,
       GetUnmaskedSpiiEntity_SpiiCacheEnabled_Success) {
  EntityInstance::EntityId passport_guid =
      PrefetchEncryptedPassportAndGetGuid("enc_bytes", "P123", "John Doe");
  // GetUnmaskedSpiiEntity should call `DecryptEntity`.
  EXPECT_CALL(mock_personal_context_service(),
              DecryptEntity(MatchEncryptedEntity("enc_bytes")))
      .WillOnce(Return(CreateDecryptedPassportEntity("P123", "John Doe")));

  // Call GetUnmaskedSpiiEntity.
  std::optional<EntityInstance> unmasked =
      GetUnmaskedSpiiEntitySync(passport_guid);
  ASSERT_TRUE(unmasked.has_value());
  EXPECT_FALSE(unmasked->IsMaskedEntity());
  EXPECT_THAT(
      *unmasked,
      AllOf(HasEntityType(EntityTypeName::kPassport),
            HasAttributeWithValue(AttributeTypeName::kPassportNumber, u"P123"),
            HasAttributeWithValue(AttributeTypeName::kPassportName,
                                  u"John Doe")));

  // Subsequent call should be a cache hit(no DecryptEntity call expected).
  std::optional<EntityInstance> cached_unmasked =
      GetUnmaskedSpiiEntitySync(passport_guid);
  ASSERT_TRUE(cached_unmasked.has_value());
  EXPECT_FALSE(cached_unmasked->IsMaskedEntity());
  EXPECT_EQ(cached_unmasked->guid(), passport_guid);
}

// Tests that if local decryption fails during GetUnmaskedSpiiEntity, it
// returns nullopt.
TEST_F(AutofillAiPersonalContextAccessManagerImplSpiiCacheTest,
       GetUnmaskedSpiiEntity_SpiiCacheEnabled_DecryptionFailure) {
  EntityInstance::EntityId passport_guid =
      PrefetchEncryptedPassportAndGetGuid("enc_bytes", "P123", "John Doe");

  // GetUnmaskedSpiiEntity's decryption call fails.
  EXPECT_CALL(mock_personal_context_service(),
              DecryptEntity(MatchEncryptedEntity("enc_bytes")))
      .WillOnce(Return(std::nullopt));
  EXPECT_EQ(GetUnmaskedSpiiEntitySync(passport_guid), std::nullopt);
  histogram_tester().ExpectUniqueSample(
      "Autofill.Ai.Unmask.Result.PersonalContext",
      AutofillAiUnmaskResult::kDecryptionFailed, 1);
}

TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       PrefetchPassport_ValidatesTtlAndImportConstraints) {
  SetClockToDate("2025-06-01 12:00:00");
  personal_context::proto::ContextMemoryAmbientAutofillResponse
      presence_response;
  presence_response.add_entities()->mutable_sensitive_pii_presence()->set_type(
      SensitivePiiPresence::PASSPORT);

  personal_context::proto::ContextMemoryAmbientAutofillResponse spii_response;
  *spii_response.add_entities() =
      CreatePassportProto({.number = u"VALID", .expiry_date = u"2025-06-01"});
  *spii_response.add_entities() =
      CreatePassportProto({.number = u"EXPIRED", .expiry_date = u"2025-05-31"});
  *spii_response.add_entities() = CreatePassportProto(
      {.number = u"NO_EXPIRY_DATE", .expiry_date = nullptr});
  // Missing import constraint (number).
  *spii_response.add_entities() =
      CreatePassportProto({.number = nullptr, .expiry_date = u"2025-06-01"});

  std::vector<EntityInstance> entities;
  EXPECT_CALL(mock_observer(),
              OnPrefetchContextComplete(_, Optional(IsEmpty())));
  EXPECT_CALL(mock_observer(),
              OnPrefetchContextComplete(_, Optional(Not(IsEmpty()))))
      .WillOnce(SaveOptSpanToVector<1>(&entities));

  PrefetchContextSync({kPassportType}, {kPassportType}, presence_response,
                      spii_response);
  ASSERT_EQ(entities.size(), 1u);
  EXPECT_EQ(entities[0]
                .attribute(AttributeType(AttributeTypeName::kPassportNumber))
                ->GetCompleteRawInfo(),
            u"VALID");
}

TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       PrefetchDriversLicense_ValidatesTtlAndImportConstraints) {
  SetClockToDate("2025-06-01 12:00:00");
  personal_context::proto::ContextMemoryAmbientAutofillResponse
      presence_response;
  presence_response.add_entities()->mutable_sensitive_pii_presence()->set_type(
      SensitivePiiPresence::DRIVERS_LICENSE);

  personal_context::proto::ContextMemoryAmbientAutofillResponse spii_response;
  *spii_response.add_entities() = CreateDriversLicenseProto(
      {.number = u"VALID", .expiration_date = u"2025-06-01"});
  *spii_response.add_entities() = CreateDriversLicenseProto(
      {.number = u"EXPIRED", .expiration_date = u"2025-05-31"});
  *spii_response.add_entities() = CreateDriversLicenseProto(
      {.number = u"NO_EXPIRATION_DATE", .expiration_date = nullptr});
  // Missing import constraint (number).
  *spii_response.add_entities() = CreateDriversLicenseProto(
      {.number = nullptr, .expiration_date = u"2025-06-01"});

  std::vector<EntityInstance> entities;
  EXPECT_CALL(mock_observer(),
              OnPrefetchContextComplete(_, Optional(IsEmpty())));
  EXPECT_CALL(mock_observer(),
              OnPrefetchContextComplete(_, Optional(Not(IsEmpty()))))
      .WillOnce(SaveOptSpanToVector<1>(&entities));

  PrefetchContextSync({kDriversLicenseType}, {kDriversLicenseType},
                      presence_response, spii_response);
  ASSERT_EQ(entities.size(), 1u);
  EXPECT_EQ(
      entities[0]
          .attribute(AttributeType(AttributeTypeName::kDriversLicenseNumber))
          ->GetCompleteRawInfo(),
      u"VALID");
}

TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       PrefetchNationalId_ValidatesTtlAndImportConstraints) {
  SetClockToDate("2025-06-01 12:00:00");
  const EntityType nid_type(EntityTypeName::kNationalIdCard);
  personal_context::proto::ContextMemoryAmbientAutofillResponse
      presence_response;
  presence_response.add_entities()->mutable_sensitive_pii_presence()->set_type(
      SensitivePiiPresence::NATIONAL_ID);

  personal_context::proto::ContextMemoryAmbientAutofillResponse spii_response;
  *spii_response.add_entities() =
      CreateNationalIdProto({.number = u"VALID", .expiry_date = u"2025-06-01"});
  *spii_response.add_entities() = CreateNationalIdProto(
      {.number = u"EXPIRED", .expiry_date = u"2025-05-31"});
  *spii_response.add_entities() = CreateNationalIdProto(
      {.number = u"NO_EXPIRY_DATE", .expiry_date = nullptr});
  // Missing import constraint (number).
  *spii_response.add_entities() =
      CreateNationalIdProto({.number = nullptr, .expiry_date = u"2025-06-01"});

  std::vector<EntityInstance> entities;
  EXPECT_CALL(mock_observer(),
              OnPrefetchContextComplete(_, Optional(IsEmpty())));
  EXPECT_CALL(mock_observer(),
              OnPrefetchContextComplete(_, Optional(Not(IsEmpty()))))
      .WillOnce(SaveOptSpanToVector<1>(&entities));

  PrefetchContextSync({nid_type}, {nid_type}, presence_response, spii_response);
  ASSERT_EQ(entities.size(), 1u);
  EXPECT_EQ(
      entities[0]
          .attribute(AttributeType(AttributeTypeName::kNationalIdCardNumber))
          ->GetCompleteRawInfo(),
      u"VALID");
}

TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       PrefetchOrder_ValidatesTtlAndImportConstraints) {
  SetClockToDate("2025-06-01 12:00:00");
  personal_context::proto::ContextMemoryAmbientAutofillResponse response;

  *response.add_entities() = CreateOrderProto(
      {.id = u"VALID", .date = u"2025-03-03", .merchant_name = u"Store"});
  *response.add_entities() = CreateOrderProto(
      {.id = u"EXPIRED", .date = u"2025-03-02", .merchant_name = u"Store"});
  *response.add_entities() = CreateOrderProto(
      {.id = u"NO_DATE", .date = nullptr, .merchant_name = u"Store"});
  // Missing import constraint (order_id).
  *response.add_entities() = CreateOrderProto(
      {.id = nullptr, .date = u"2025-05-01", .merchant_name = u"Store"});

  std::vector<EntityInstance> entities;
  EXPECT_CALL(mock_observer(),
              OnPrefetchContextComplete(_, Optional(Not(IsEmpty()))))
      .WillOnce(SaveOptSpanToVector<1>(&entities));

  PrefetchContextSync({kOrderType}, /*expected_spii_types=*/{}, response);
  ASSERT_EQ(entities.size(), 1u);
  EXPECT_EQ(entities[0]
                .attribute(AttributeType(AttributeTypeName::kOrderId))
                ->GetCompleteRawInfo(),
            u"VALID");
}

TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       PrefetchShipment_ValidatesTtlAndImportConstraints) {
  SetClockToDate("2025-06-01 12:00:00");
  const EntityType shipment_type(EntityTypeName::kShipment);
  personal_context::proto::ContextMemoryAmbientAutofillResponse response;

  *response.add_entities() = CreateShipmentProto({.tracking_number = u"VALID",
                                                  .shipped_date = u"2025-05-02",
                                                  .merchant_name = u"Store"});
  *response.add_entities() = CreateShipmentProto({.tracking_number = u"EXPIRED",
                                                  .shipped_date = u"2025-05-01",
                                                  .merchant_name = u"Store"});
  *response.add_entities() =
      CreateShipmentProto({.tracking_number = u"NO_SHIPPED_DATE",
                           .shipped_date = nullptr,
                           .merchant_name = u"Store"});
  // Missing import constraint (tracking number).
  *response.add_entities() = CreateShipmentProto({.tracking_number = nullptr,
                                                  .shipped_date = u"2025-05-20",
                                                  .merchant_name = u"Store"});

  std::vector<EntityInstance> entities;
  EXPECT_CALL(mock_observer(),
              OnPrefetchContextComplete(_, Optional(Not(IsEmpty()))))
      .WillOnce(SaveOptSpanToVector<1>(&entities));

  PrefetchContextSync({shipment_type}, /*expected_spii_types=*/{}, response);
  ASSERT_EQ(entities.size(), 1u);
  EXPECT_EQ(
      entities[0]
          .attribute(AttributeType(AttributeTypeName::kShipmentTrackingNumber))
          ->GetCompleteRawInfo(),
      u"VALID");
}

TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       PrefetchFlightReservation_ValidatesTtlAndImportConstraints) {
  SetClockToDate("2025-06-01 12:00:00");
  const EntityType flight_type(EntityTypeName::kFlightReservation);
  personal_context::proto::ContextMemoryAmbientAutofillResponse response;

  base::Time valid_departure_date;
  ASSERT_TRUE(
      base::Time::FromString("2025-03-03 00:00:00", &valid_departure_date));
  base::Time expired_departure_date;
  ASSERT_TRUE(
      base::Time::FromString("2025-03-02 00:00:00", &expired_departure_date));

  *response.add_entities() = CreateFlightReservationProto({
      .flight_number = u"VALID",
      .departure_time = valid_departure_date,
  });
  *response.add_entities() = CreateFlightReservationProto({
      .flight_number = u"EXPIRED",
      .departure_time = expired_departure_date,
  });
  *response.add_entities() = CreateFlightReservationProto({
      .flight_number = u"NO_DEPARTURE_DATE",
      .departure_time = std::nullopt,
  });
  // Missing import constraint (flight number, ticket number, confirmation
  // code).
  *response.add_entities() = CreateFlightReservationProto({
      .flight_number = nullptr,
      .ticket_number = nullptr,
      .confirmation_code = nullptr,
      .departure_time = valid_departure_date,
  });

  std::vector<EntityInstance> entities;
  EXPECT_CALL(mock_observer(),
              OnPrefetchContextComplete(_, Optional(Not(IsEmpty()))))
      .WillOnce(SaveOptSpanToVector<1>(&entities));

  PrefetchContextSync({flight_type}, /*expected_spii_types=*/{}, response);
  ASSERT_EQ(entities.size(), 1u);
  EXPECT_EQ(entities[0]
                .attribute(AttributeType(
                    AttributeTypeName::kFlightReservationFlightNumber))
                ->GetCompleteRawInfo(),
            u"VALID");
}

TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       PrefetchVehicle_ValidatesImportConstraints) {
  const EntityType vehicle_type(EntityTypeName::kVehicle);
  personal_context::proto::ContextMemoryAmbientAutofillResponse response;
  *response.add_entities() =
      CreateVehicleProto({.plate = u"VALID", .number = nullptr});
  // Missing import constraint (no VIN and no license plate).
  *response.add_entities() =
      CreateVehicleProto({.plate = nullptr, .number = nullptr});

  std::vector<EntityInstance> entities;
  EXPECT_CALL(mock_observer(),
              OnPrefetchContextComplete(_, Optional(Not(IsEmpty()))))
      .WillOnce(SaveOptSpanToVector<1>(&entities));

  PrefetchContextSync({vehicle_type}, /*expected_spii_types=*/{}, response);
  EXPECT_EQ(entities.size(), 1u);
  EXPECT_EQ(
      entities[0]
          .attribute(AttributeType(AttributeTypeName::kVehiclePlateNumber))
          ->GetCompleteRawInfo(),
      u"VALID");
}

TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       PrefetchUnsupportedEntityType_Dropped) {
  const DenseSet<EntityType> requested_types = {
      EntityType(EntityTypeName::kKnownTravelerNumber)};

  personal_context::proto::ContextMemoryAmbientAutofillResponse response;
  personal_context::proto::Entity* ktn = response.add_entities();
  ktn->mutable_known_traveler_number()->set_number("KTN123");
  ktn->mutable_known_traveler_number()->set_name("Alice");

  EXPECT_CALL(mock_observer(),
              OnPrefetchContextComplete(_, Optional(IsEmpty())));
  EXPECT_CALL(mock_observer(),
              OnPrefetchContextComplete(_, Optional(Not(IsEmpty()))))
      .Times(0);

  PrefetchContextSync(requested_types, /*expected_spii_types=*/{}, response);
}

TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       Prefetch_RecordsEntityValidationResultMetrics) {
  SetClockToDate("2025-06-01 12:00:00");

  personal_context::proto::ContextMemoryAmbientAutofillResponse
      presence_response;
  presence_response.add_entities()->mutable_sensitive_pii_presence()->set_type(
      SensitivePiiPresence::PASSPORT);

  // Non-SPII response (first request).
  // 1. Expired Order -> kFailedTtlExpired
  *presence_response.add_entities() = CreateOrderProto(
      {.id = u"EXPIRED", .date = u"2025-02-01", .merchant_name = u"Store"});
  // 2. Order with malformed date -> kFailedTtlInvalidDate
  personal_context::proto::Entity malformed_order =
      CreateOrderProto({.id = u"MALFORMED", .merchant_name = u"Store"});
  malformed_order.mutable_order()->mutable_order_date()->set_year(2025);
  malformed_order.mutable_order()->mutable_order_date()->set_month(6);
  malformed_order.mutable_order()->mutable_order_date()->set_day(32);
  *presence_response.add_entities() = std::move(malformed_order);
  // 3. Vehicle missing import constraints (no VIN and no plate) ->
  // kFailedImportConstraints
  *presence_response.add_entities() =
      CreateVehicleProto({.plate = nullptr, .number = nullptr});
  // 4. Unsupported Entity (KTN) -> kUnsupportedEntityType
  personal_context::proto::Entity* ktn = presence_response.add_entities();
  ktn->mutable_known_traveler_number()->set_number("KTN123");
  ktn->mutable_known_traveler_number()->set_name("Alice");

  // SPII response (second request).
  personal_context::proto::ContextMemoryAmbientAutofillResponse spii_response;
  // 5. Passport missing expiry date -> kFailedTtlMissingDate
  *spii_response.add_entities() =
      CreatePassportProto({.number = u"NO_EXPIRY", .expiry_date = nullptr});
  // 6. Valid Passport -> kValid
  *spii_response.add_entities() =
      CreatePassportProto({.number = u"VALID", .expiry_date = u"2025-06-01"});

  std::vector<EntityInstance> entities;
  EXPECT_CALL(mock_observer(),
              OnPrefetchContextComplete(_, Optional(IsEmpty())));
  EXPECT_CALL(mock_observer(),
              OnPrefetchContextComplete(_, Optional(Not(IsEmpty()))))
      .WillOnce(SaveOptSpanToVector<1>(&entities));

  PrefetchContextSync(
      {kPassportType, kOrderType, kVehicleType, kKnownTravelerNumberType},
      {kPassportType}, presence_response, spii_response);

  // Only the valid passport should survive.
  ASSERT_EQ(entities.size(), 1u);
  EXPECT_EQ(entities[0].type(), kPassportType);

  using Result = PersonalContextPrefetchEntityValidationResult;
  static constexpr std::string_view kBaseMetric =
      "Autofill.Ai.PersonalContext.Prefetch.EntityValidationResult";

  // Verify Aggregate Metric
  histogram_tester().ExpectBucketCount(kBaseMetric, Result::kValid, 1);
  histogram_tester().ExpectBucketCount(kBaseMetric, Result::kFailedTtlExpired,
                                       1);
  histogram_tester().ExpectBucketCount(kBaseMetric,
                                       Result::kFailedTtlInvalidDate, 1);
  histogram_tester().ExpectBucketCount(kBaseMetric,
                                       Result::kFailedTtlMissingDate, 1);
  histogram_tester().ExpectBucketCount(kBaseMetric,
                                       Result::kFailedImportConstraints, 1);
  histogram_tester().ExpectBucketCount(kBaseMetric,
                                       Result::kUnsupportedEntityType, 1);
  histogram_tester().ExpectTotalCount(kBaseMetric, 6);

  // Verify Type-Specific Metric Breakdown
  histogram_tester().ExpectBucketCount(base::StrCat({kBaseMetric, ".Passport"}),
                                       Result::kValid, 1);
  histogram_tester().ExpectBucketCount(base::StrCat({kBaseMetric, ".Passport"}),
                                       Result::kFailedTtlMissingDate, 1);
  histogram_tester().ExpectTotalCount(base::StrCat({kBaseMetric, ".Passport"}),
                                      2);
  histogram_tester().ExpectBucketCount(base::StrCat({kBaseMetric, ".Order"}),
                                       Result::kFailedTtlExpired, 1);
  histogram_tester().ExpectBucketCount(base::StrCat({kBaseMetric, ".Order"}),
                                       Result::kFailedTtlInvalidDate, 1);
  histogram_tester().ExpectTotalCount(base::StrCat({kBaseMetric, ".Order"}), 2);
  histogram_tester().ExpectUniqueSample(base::StrCat({kBaseMetric, ".Vehicle"}),
                                        Result::kFailedImportConstraints, 1);
  histogram_tester().ExpectUniqueSample(
      base::StrCat({kBaseMetric, ".KnownTravelerNumber"}),
      Result::kUnsupportedEntityType, 1);
}

TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       Prefetch_FiltersEntitiesWithoutSourceWhenFlagEnabled) {
  SetClockToDate("2025-06-01 12:00:00");

  personal_context::proto::ContextMemoryAmbientAutofillResponse response;

  // 1. Order without any source_references -> kFailedMissingSource
  personal_context::proto::Entity no_source_order = CreateOrderProto(
      {.id = u"NO_SOURCE", .date = u"2025-06-01", .merchant_name = u"Store"});
  no_source_order.clear_source_references();
  *response.add_entities() = std::move(no_source_order);

  // 2. Order with only an unsupported source reference (Drive) ->
  // kFailedMissingSource
  personal_context::proto::Entity drive_order =
      CreateOrderProto({.id = u"DRIVE_SOURCE",
                        .date = u"2025-06-01",
                        .merchant_name = u"Store"});
  drive_order.clear_source_references();
  drive_order.add_source_references()->mutable_drive();
  *response.add_entities() = std::move(drive_order);

  // 3. Order with an invalid source URL -> kFailedMissingSource
  personal_context::proto::Entity invalid_url_order =
      CreateOrderProto({.id = u"INVALID_URL_SOURCE",
                        .date = u"2025-06-01",
                        .merchant_name = u"Store"});
  invalid_url_order.clear_source_references();
  personal_context::proto::GmailReference* invalid_gmail =
      invalid_url_order.add_source_references()->mutable_gmail();
  invalid_gmail->mutable_message_urls()->set_desktop_web_url("invalid_url");
  invalid_gmail->mutable_message_urls()->set_mobile_web_url("invalid_url");
  *response.add_entities() = std::move(invalid_url_order);

  // 4. Order with a valid Gmail source reference -> kValid
  personal_context::proto::Entity valid_order =
      CreateOrderProto({.id = u"VALID_SOURCE",
                        .date = u"2025-06-01",
                        .merchant_name = u"Store"});
  valid_order.clear_source_references();
  personal_context::proto::GmailReference* valid_gmail =
      valid_order.add_source_references()->mutable_gmail();
  valid_gmail->mutable_message_urls()->set_desktop_web_url(
      "https://mail.google.com/mail/#inbox/123");
  valid_gmail->mutable_message_urls()->set_mobile_web_url(
      "https://mail.google.com/mail/mu/mp/#cv/Inbox/123");
  valid_gmail->set_subject("Order Confirmation");
  *response.add_entities() = std::move(valid_order);

  std::vector<EntityInstance> entities;
  EXPECT_CALL(mock_observer(),
              OnPrefetchContextComplete(_, Optional(Not(IsEmpty()))))
      .WillOnce(SaveOptSpanToVector<1>(&entities));

  PrefetchContextSync({kOrderType}, /*expected_spii_types=*/{}, response);

  ASSERT_EQ(entities.size(), 1u);
  EXPECT_THAT(entities[0], HasAttributeWithValue(AttributeTypeName::kOrderId,
                                                 u"VALID_SOURCE"));

  using Result = PersonalContextPrefetchEntityValidationResult;
  static constexpr std::string_view kBaseMetric =
      "Autofill.Ai.PersonalContext.Prefetch.EntityValidationResult";

  histogram_tester().ExpectBucketCount(kBaseMetric, Result::kValid, 1);
  histogram_tester().ExpectBucketCount(kBaseMetric,
                                       Result::kFailedMissingSource, 3);
  histogram_tester().ExpectTotalCount(kBaseMetric, 4);

  histogram_tester().ExpectBucketCount(base::StrCat({kBaseMetric, ".Order"}),
                                       Result::kValid, 1);
  histogram_tester().ExpectBucketCount(base::StrCat({kBaseMetric, ".Order"}),
                                       Result::kFailedMissingSource, 3);
  histogram_tester().ExpectTotalCount(base::StrCat({kBaseMetric, ".Order"}), 4);
}

TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       Prefetch_RecordsEntitySourceCountMetrics) {
  SetClockToDate("2025-06-01 12:00:00");

  personal_context::proto::ContextMemoryAmbientAutofillResponse response;

  // 1. Valid Order with 2 valid sources (Gmail + Photos) and 1 invalid source
  // (Drive).
  personal_context::proto::Entity order_with_two_sources = CreateOrderProto(
      {.id = u"ORDER_1", .date = u"2025-06-01", .merchant_name = u"Store"});
  order_with_two_sources.clear_source_references();
  personal_context::proto::GmailReference* gmail =
      order_with_two_sources.add_source_references()->mutable_gmail();
  gmail->mutable_message_urls()->set_desktop_web_url(
      "https://mail.google.com/mail/#inbox/123");
  gmail->mutable_message_urls()->set_mobile_web_url(
      "https://mail.google.com/mail/mu/mp/#cv/Inbox/123");
  gmail->set_subject("Order Confirmation");

  personal_context::proto::PhotosReference* photos =
      order_with_two_sources.add_source_references()->mutable_photos();
  photos->set_photos_url("https://photos.google.com/photo/abc");
  photos->mutable_timestamp()->set_year(2025);
  photos->mutable_timestamp()->set_month(6);
  photos->mutable_timestamp()->set_day(1);
  photos->mutable_timestamp()->set_hours(12);

  order_with_two_sources.add_source_references()->mutable_drive();
  *response.add_entities() = std::move(order_with_two_sources);

  // 2. Expired (invalid) Order with 1 valid source -> should not be recorded.
  *response.add_entities() = CreateOrderProto(
      {.id = u"EXPIRED", .date = u"2025-01-01", .merchant_name = u"Store"});

  // 3. Suppressed Order with 1 valid source -> should not be recorded.
  personal_context::proto::Entity suppressed_order = CreateOrderProto(
      {.id = u"SUPPRESSED", .date = u"2025-06-01", .merchant_name = u"Store"});
  entity_metadata_manager().SuppressEntity(
      *PersonalContextEntityToEntityInstance(suppressed_order));
  *response.add_entities() = std::move(suppressed_order);

  // 4. Valid Vehicle with 1 default source.
  *response.add_entities() =
      CreateVehicleProto({.plate = u"VALID", .number = nullptr});

  EXPECT_CALL(mock_observer(),
              OnPrefetchContextComplete(_, Optional(Not(IsEmpty()))));

  PrefetchContextSync({kOrderType, kVehicleType}, /*expected_spii_types=*/{},
                      response);

  static constexpr std::string_view kSourceCountMetric =
      "Autofill.Ai.PersonalContext.Prefetch.EntitySourceCount";
  histogram_tester().ExpectBucketCount(kSourceCountMetric, 1, 1);
  histogram_tester().ExpectBucketCount(kSourceCountMetric, 2, 1);
  histogram_tester().ExpectTotalCount(kSourceCountMetric, 2);

  histogram_tester().ExpectUniqueSample(
      base::StrCat({kSourceCountMetric, ".Order"}), 2, 1);
  histogram_tester().ExpectUniqueSample(
      base::StrCat({kSourceCountMetric, ".Vehicle"}), 1, 1);
}

// Tests that entities that cannot be parsed are recorded in the aggregate
// entity funnel metric only, since their type is unknown.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       Prefetch_RecordsParsingFailedEntityFunnelOutcome) {
  personal_context::proto::ContextMemoryAmbientAutofillResponse response;
  // An entity without a known entity case cannot be parsed.
  response.add_entities();

  EXPECT_CALL(mock_observer(),
              OnPrefetchContextComplete(_, Optional(IsEmpty())));
  PrefetchContextSync({kOrderType}, /*expected_spii_types=*/{}, response);

  histogram_tester().ExpectUniqueSample(
      "Autofill.Ai.PersonalContext.Prefetch.EntityFunnel",
      PersonalContextPrefetchEntityFunnelOutcome::kParsingFailed, 1);
  EXPECT_THAT(histogram_tester().GetTotalCountsForPrefix(
                  "Autofill.Ai.PersonalContext.Prefetch.EntityFunnel."),
              IsEmpty());
}

// Tests that entities that do not satisfy the requirements of Ambient Autofill
// are recorded as invalid in the entity funnel metric.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       Prefetch_RecordsInvalidEntityFunnelOutcome) {
  SetClockToDate("2025-06-01 12:00:00");
  personal_context::proto::ContextMemoryAmbientAutofillResponse response;
  *response.add_entities() =
      CreateOrderProto({.date = u"2025-01-01"});  // Expired.

  EXPECT_CALL(mock_observer(),
              OnPrefetchContextComplete(_, Optional(IsEmpty())));
  PrefetchContextSync({kOrderType}, /*expected_spii_types=*/{}, response);

  histogram_tester().ExpectUniqueSample(
      "Autofill.Ai.PersonalContext.Prefetch.EntityFunnel",
      PersonalContextPrefetchEntityFunnelOutcome::kInvalid, 1);
  histogram_tester().ExpectUniqueSample(
      "Autofill.Ai.PersonalContext.Prefetch.EntityFunnel.Order",
      PersonalContextPrefetchEntityFunnelOutcome::kInvalid, 1);
}

// Tests that entities of a type that was not requested are recorded as invalid
// in the entity funnel metric.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       Prefetch_RecordsUnrequestedTypeAsInvalidEntityFunnelOutcome) {
  personal_context::proto::ContextMemoryAmbientAutofillResponse response;
  *response.add_entities() = CreateVehicleProto();

  EXPECT_CALL(mock_observer(),
              OnPrefetchContextComplete(_, Optional(IsEmpty())));
  PrefetchContextSync({kOrderType}, /*expected_spii_types=*/{}, response);

  // The vehicle is valid and only dropped because its type was not requested.
  histogram_tester().ExpectUniqueSample(
      "Autofill.Ai.PersonalContext.Prefetch.EntityValidationResult",
      PersonalContextPrefetchEntityValidationResult::kValid, 1);
  histogram_tester().ExpectUniqueSample(
      "Autofill.Ai.PersonalContext.Prefetch.EntityFunnel",
      PersonalContextPrefetchEntityFunnelOutcome::kInvalid, 1);
  histogram_tester().ExpectUniqueSample(
      "Autofill.Ai.PersonalContext.Prefetch.EntityFunnel.Vehicle",
      PersonalContextPrefetchEntityFunnelOutcome::kInvalid, 1);
}

// Tests that suppressed entities are recorded in the entity funnel metric.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       Prefetch_RecordsSuppressedEntityFunnelOutcome) {
  SetClockToDate("2025-06-01 12:00:00");
  personal_context::proto::ContextMemoryAmbientAutofillResponse response;
  *response.add_entities() = CreateOrderProto({.date = u"2025-06-01"});
  ASSERT_TRUE(entity_metadata_manager().SuppressEntity(
      *PersonalContextEntityToEntityInstance(response.entities(0))));

  EXPECT_CALL(mock_observer(),
              OnPrefetchContextComplete(_, Optional(IsEmpty())));
  PrefetchContextSync({kOrderType}, /*expected_spii_types=*/{}, response);

  histogram_tester().ExpectUniqueSample(
      "Autofill.Ai.PersonalContext.Prefetch.EntityFunnel",
      PersonalContextPrefetchEntityFunnelOutcome::kSuppressed, 1);
  histogram_tester().ExpectUniqueSample(
      "Autofill.Ai.PersonalContext.Prefetch.EntityFunnel.Order",
      PersonalContextPrefetchEntityFunnelOutcome::kSuppressed, 1);
}

// Tests that valid entities are not recorded in the entity funnel metric, since
// their outcome is recorded by the `EntityDataManager` after deduplication.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       Prefetch_DoesNotRecordEntityFunnelOutcomeForValidEntities) {
  SetClockToDate("2025-06-01 12:00:00");
  personal_context::proto::ContextMemoryAmbientAutofillResponse response;
  *response.add_entities() = CreateOrderProto({.date = u"2025-06-01"});

  EXPECT_CALL(mock_observer(),
              OnPrefetchContextComplete(_, Optional(Not(IsEmpty()))));
  PrefetchContextSync({kOrderType}, /*expected_spii_types=*/{}, response);

  histogram_tester().ExpectTotalCount(
      "Autofill.Ai.PersonalContext.Prefetch.EntityFunnel", 0);
}

class MockLogReceiver : public LogReceiver {
 public:
  MockLogReceiver() = default;
  ~MockLogReceiver() override = default;
  MOCK_METHOD(void, LogEntry, (const base::DictValue&), (override));
};

// Tests that prefetching personal context entities emits trigger evaluation and
// response completion log entries to `chrome://autofill-internals`.
TEST_F(AutofillAiPersonalContextAccessManagerImplTest,
       PrefetchContext_LogsToAutofillInternals) {
  SetClockToDate("2025-06-01 12:00:00");
  StrictMock<MockLogReceiver> log_receiver;
  base::ScopedObservation<LogRouter, LogReceiver> log_observation(
      &log_receiver);
  log_observation.Observe(&log_router());

  personal_context::proto::ContextMemoryAmbientAutofillResponse response;
  *response.add_entities() = CreateOrderProto({.date = u"2025-06-01"});

  {
    InSequence seq;
    EXPECT_CALL(log_receiver, LogEntry)
        .WillOnce([](const base::DictValue& entry) {
          const std::string log_str = entry.DebugString();
          EXPECT_THAT(log_str, HasSubstr("PersonalContextPrefetch"));
          EXPECT_THAT(log_str, HasSubstr("Trigger Evaluation"));
          EXPECT_THAT(log_str, HasSubstr("Order"));
          EXPECT_THAT(log_str, HasSubstr("kInitiated"));
        });
    EXPECT_CALL(log_receiver, LogEntry)
        .WillOnce([](const base::DictValue& entry) {
          const std::string log_str = entry.DebugString();
          EXPECT_THAT(log_str, HasSubstr("PersonalContextPrefetch"));
          EXPECT_THAT(log_str,
                      HasSubstr("Response (kNonSpiiAndPresence) for [Order]"));
          EXPECT_THAT(log_str, HasSubstr("Success (1 valid, 1 accepted"));
        });
  }

  EXPECT_CALL(mock_observer(),
              OnPrefetchContextComplete(_, Optional(Not(IsEmpty()))));
  PrefetchContextSync({kOrderType}, /*expected_spii_types=*/{}, response);
}

}  // namespace
}  // namespace autofill
