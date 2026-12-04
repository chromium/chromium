// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/data_manager/autofill_ai/personal_context_entity_metadata_manager.h"

#include <memory>
#include <utility>

#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/gtest_util.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_instance.h"
#include "components/autofill/core/browser/test_utils/entity_data_test_util.h"
#include "components/autofill/core/browser/webdata/personal_context/personal_context_entity_metadata_sync_bridge.h"
#include "components/os_crypt/async/browser/os_crypt_async.h"
#include "components/os_crypt/async/browser/test_utils.h"
#include "components/sync/test/data_type_store_test_util.h"
#include "components/sync/test/mock_data_type_local_change_processor.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace autofill {
namespace {

using test::GetVehicleEntityInstance;
using testing::NiceMock;
using testing::Return;
using testing::ReturnRef;

EntityInstance CreateMaskedPersonalContextPassport(
    test::PassportEntityOptions options = {}) {
  options.record_type = EntityInstance::RecordType::kPersonalContext;
  return test::MaskEntityInstance(test::GetPassportEntityInstance(options));
}

class MockPersonalContextEntityMetadataManagerObserver
    : public PersonalContextEntityMetadataManager::Observer {
 public:
  MOCK_METHOD(void, OnEntitySuppressionsChanged, (), (override));
};

class PersonalContextEntityMetadataManagerTest : public testing::Test {
 public:
  PersonalContextEntityMetadataManagerTest()
      : os_crypt_async_(os_crypt_async::GetTestOSCryptAsyncForTesting(
            /*is_sync_for_unittests=*/true)) {}
  ~PersonalContextEntityMetadataManagerTest() override = default;

  void SetUp() override {
    ON_CALL(mock_processor_, IsTrackingMetadata()).WillByDefault(Return(true));
    ON_CALL(mock_processor_, GetPossiblyTrimmedRemoteSpecifics)
        .WillByDefault(ReturnRef(sync_pb::EntitySpecifics::default_instance()));
    auto bridge = std::make_unique<PersonalContextEntityMetadataSyncBridge>(
        mock_processor_.CreateForwardingProcessor(),
        syncer::DataTypeStoreTestUtil::FactoryForInMemoryStoreForTest(),
        os_crypt_async_.get());
    ASSERT_TRUE(base::test::RunUntil([&]() { return bridge->IsLoaded(); }));
    manager_ = std::make_unique<PersonalContextEntityMetadataManager>(
        std::move(bridge));
  }

 protected:
  PersonalContextEntityMetadataManager& manager() { return *manager_; }
  syncer::MockDataTypeLocalChangeProcessor& mock_processor() {
    return mock_processor_;
  }
  base::test::SingleThreadTaskEnvironment& task_environment() {
    return task_environment_;
  }

 private:
  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  std::unique_ptr<os_crypt_async::OSCryptAsync> os_crypt_async_;
  NiceMock<syncer::MockDataTypeLocalChangeProcessor> mock_processor_;
  std::unique_ptr<PersonalContextEntityMetadataManager> manager_;
};

// Tests that a new entity instance is initially not suppressed.
TEST_F(PersonalContextEntityMetadataManagerTest, InitiallyNotSuppressed) {
  EntityInstance passport = test::GetPassportEntityInstance();

  EXPECT_FALSE(manager().IsSuppressed(passport));
}

// Tests that suppressing an entity instance marks it as suppressed.
TEST_F(PersonalContextEntityMetadataManagerTest,
       SuppressEntityMarksAsSuppressed) {
  EntityInstance passport = test::GetPassportEntityInstance();

  EXPECT_TRUE(manager().SuppressEntity(passport));
  EXPECT_TRUE(manager().IsSuppressed(passport));
}

// Tests that re-suppressing an already suppressed entity returns false.
TEST_F(PersonalContextEntityMetadataManagerTest,
       DuplicateSuppressReturnsFalse) {
  EntityInstance passport = test::GetPassportEntityInstance();
  ASSERT_TRUE(manager().SuppressEntity(passport));

  EXPECT_FALSE(manager().SuppressEntity(passport));
}

// Tests that an entity is not suppressed if no merge constraints are satisfied.
TEST_F(PersonalContextEntityMetadataManagerTest,
       IsNotSuppressedIfNoMergeConstraintsSatisfied) {
  // Passport requires either {number} or {name, country}. Setting only {name}
  // leaves no constraint satisfied.
  EntityInstance passport = test::GetPassportEntityInstance(
      test::PassportEntityOptions{.name = u"Alice",
                                  .number = nullptr,
                                  .country = nullptr,
                                  .expiry_date = nullptr,
                                  .issue_date = nullptr});

  EXPECT_FALSE(manager().SuppressEntity(passport));
  EXPECT_FALSE(manager().IsSuppressed(passport));
}

// Tests unsuppressing a previously suppressed entity instance.
TEST_F(PersonalContextEntityMetadataManagerTest,
       UndoInSessionSuppressedEntity) {
  EntityInstance passport = test::GetPassportEntityInstance();
  ASSERT_TRUE(manager().SuppressEntity(passport));
  ASSERT_TRUE(manager().IsSuppressed(passport));

  EXPECT_TRUE(manager().UndoInSessionSuppressedEntity(passport.guid()));

  EXPECT_FALSE(manager().IsSuppressed(passport));
}

// Tests that `UndoInSessionSuppressedEntity()` completes cleanly when an
// observer destroys the object owning the `EntityId` reference during the
// first suppression-change notification.
TEST_F(PersonalContextEntityMetadataManagerTest,
       UndoInSessionSuppressedEntity_EntityIdDestroyedByObserver) {
  auto vehicle = std::make_unique<EntityInstance>(
      GetVehicleEntityInstance({.plate = u"PLATE123", .number = u"VIN123"}));
  EntityInstance vehicle_copy = *vehicle;
  ASSERT_TRUE(manager().SuppressEntity(vehicle_copy));
  ASSERT_TRUE(manager().IsSuppressed(vehicle_copy));

  MockPersonalContextEntityMetadataManagerObserver observer;
  base::ScopedObservation<PersonalContextEntityMetadataManager,
                          PersonalContextEntityMetadataManager::Observer>
      observation{&observer};
  observation.Observe(&manager());
  EXPECT_CALL(observer, OnEntitySuppressionsChanged())
      .WillOnce([&]() { vehicle.reset(); })
      .WillOnce(Return());

  EXPECT_TRUE(manager().UndoInSessionSuppressedEntity(vehicle->guid()));
  EXPECT_EQ(vehicle, nullptr);
  EXPECT_FALSE(manager().IsSuppressed(vehicle_copy));
  EXPECT_FALSE(manager().UndoInSessionSuppressedEntity(vehicle_copy.guid()));
}

// Tests that `UndoInSessionSuppressedEntity()` still unsuppresses all merge
// constraints when an observer mutates in-session suppression state during
// notification.
TEST_F(PersonalContextEntityMetadataManagerTest,
       UndoInSessionSuppressedEntity_ReentrantMutationDuringNotification) {
  // Vehicle satisfies two merge constraints: [Plate number] and [VIN].
  EntityInstance vehicle =
      GetVehicleEntityInstance({.plate = u"PLATE123", .number = u"VIN123"});
  EntityInstance vehicle_matching_plate = GetVehicleEntityInstance(
      {.plate = u"PLATE123", .number = u"Different VIN"});
  EntityInstance vehicle_matching_vin = GetVehicleEntityInstance(
      {.plate = u"Different Plate", .number = u"VIN123"});
  ASSERT_TRUE(manager().SuppressEntity(vehicle));

  // Record a confirmation at a later timestamp so `ClearEntries()` targeting
  // that timestamp prunes in-session suppression entries without firing an
  // extra suppression-change notification.
  task_environment().FastForwardBy(base::Hours(1));
  const base::Time confirmation_time = base::Time::Now();
  ASSERT_TRUE(manager().ConfirmEntity(CreateMaskedPersonalContextPassport()));

  MockPersonalContextEntityMetadataManagerObserver observer;
  base::ScopedObservation<PersonalContextEntityMetadataManager,
                          PersonalContextEntityMetadataManager::Observer>
      observation{&observer};
  observation.Observe(&manager());
  EXPECT_CALL(observer, OnEntitySuppressionsChanged())
      .WillOnce([&]() {
        EXPECT_FALSE(manager().UndoInSessionSuppressedEntity(vehicle.guid()));
        EXPECT_TRUE(
            manager().ClearEntries(confirmation_time, confirmation_time));
      })
      .WillOnce(Return());

  EXPECT_TRUE(manager().UndoInSessionSuppressedEntity(vehicle.guid()));
  EXPECT_FALSE(manager().IsSuppressed(vehicle_matching_plate));
  EXPECT_FALSE(manager().IsSuppressed(vehicle_matching_vin));
}

// Tests that entities matching satisfied merge constraints are recognized as
// suppressed.
TEST_F(PersonalContextEntityMetadataManagerTest,
       SuppressedIfConstraintMatches) {
  EntityInstance passport1 =
      test::GetPassportEntityInstance(test::PassportEntityOptions{
          .name = u"BOB", .number = u"P12345", .country = u"US"});
  EntityInstance passport2 =
      test::GetPassportEntityInstance(test::PassportEntityOptions{
          .name = u"B0B", .number = u"P12345", .country = u"US"});
  ASSERT_TRUE(manager().SuppressEntity(passport1));

  EXPECT_TRUE(manager().IsSuppressed(passport2));
}

// Tests that suppressing an entity does not suppress another entity when merge
// constraints differ.
TEST_F(PersonalContextEntityMetadataManagerTest,
       NotSuppressedIfConstraintsDiffer) {
  EntityInstance passport1 =
      test::GetPassportEntityInstance(test::PassportEntityOptions{
          .name = u"Alice", .number = u"P12345", .country = u"US"});
  EntityInstance passport2 =
      test::GetPassportEntityInstance(test::PassportEntityOptions{
          .name = u"Bob", .number = u"P67890", .country = u"CA"});
  ASSERT_TRUE(manager().SuppressEntity(passport1));

  EXPECT_FALSE(manager().IsSuppressed(passport2));
}

// Tests that a masked entity can be suppressed.
TEST_F(PersonalContextEntityMetadataManagerTest, MaskedEntitySuppression) {
  EntityInstance passport = test::MaskEntityInstance(
      test::GetPassportEntityInstance(test::PassportEntityOptions{
          .name = nullptr,
          .number = u"LR1234567",
          .country = nullptr,
          .record_type = EntityInstance::RecordType::kServerWallet}));

  EXPECT_TRUE(manager().SuppressEntity(passport));
  EXPECT_TRUE(manager().IsSuppressed(passport));
}

// Tests that entities matching different attribute types with identical values
// match, since suppression hashes don't cover attribute types.
TEST_F(PersonalContextEntityMetadataManagerTest,
       SuppressesDifferentAttributeTypesWithSameValue) {
  EntityInstance vehicle1 =
      GetVehicleEntityInstance({.plate = u"12345", .number = nullptr});
  EntityInstance vehicle2 =
      GetVehicleEntityInstance({.plate = nullptr, .number = u"12345"});

  ASSERT_TRUE(manager().SuppressEntity(vehicle1));

  EXPECT_TRUE(manager().IsSuppressed(vehicle2));
}

// Tests that an entity is considered suppressed if any of its satisfied merge
// constraints matches a suppressed entry.
TEST_F(PersonalContextEntityMetadataManagerTest,
       SuppressedIfAnyConstraintMatches) {
  // Vehicle has two separate merge constraints: [Plate number] and [VIN].
  EntityInstance vehicle_to_suppress =
      GetVehicleEntityInstance({.plate = u"PLATE123", .number = u"VIN123"});
  EntityInstance vehicle_matching_plate = GetVehicleEntityInstance(
      {.plate = u"PLATE123", .number = u"Different VIN"});
  EntityInstance vehicle_matching_vin = GetVehicleEntityInstance(
      {.plate = u"Different Plate", .number = u"VIN123"});

  ASSERT_TRUE(manager().SuppressEntity(vehicle_to_suppress));

  EXPECT_TRUE(manager().IsSuppressed(vehicle_matching_plate));
  EXPECT_TRUE(manager().IsSuppressed(vehicle_matching_vin));
}

// Tests that observers are notified when an entity is successfully suppressed.
TEST_F(PersonalContextEntityMetadataManagerTest,
       SuppressEntity_NotifiesObserversOnSuccess) {
  MockPersonalContextEntityMetadataManagerObserver observer;
  manager().AddObserver(&observer);

  EntityInstance passport = test::GetPassportEntityInstance();
  EXPECT_CALL(observer, OnEntitySuppressionsChanged()).Times(1);
  EXPECT_TRUE(manager().SuppressEntity(passport));
}

// Tests that observers are not notified when suppressing an entity that is
// already suppressed.
TEST_F(PersonalContextEntityMetadataManagerTest,
       SuppressEntity_DoesNotNotifyObserversIfAlreadySuppressed) {
  EntityInstance passport = test::GetPassportEntityInstance();
  ASSERT_TRUE(manager().SuppressEntity(passport));

  MockPersonalContextEntityMetadataManagerObserver observer;
  manager().AddObserver(&observer);

  EXPECT_CALL(observer, OnEntitySuppressionsChanged()).Times(0);
  EXPECT_FALSE(manager().SuppressEntity(passport));
}

// Tests that observers are notified when an entity is successfully
// unsuppressed.
TEST_F(PersonalContextEntityMetadataManagerTest,
       UndoInSessionSuppressedEntity_NotifiesObserversOnSuccess) {
  EntityInstance passport = test::GetPassportEntityInstance();
  ASSERT_TRUE(manager().SuppressEntity(passport));

  MockPersonalContextEntityMetadataManagerObserver observer;
  manager().AddObserver(&observer);

  EXPECT_CALL(observer, OnEntitySuppressionsChanged()).Times(1);
  EXPECT_TRUE(manager().UndoInSessionSuppressedEntity(passport.guid()));
}

// Tests that observers are not notified when unsuppressing an entity that is
// not suppressed.
TEST_F(PersonalContextEntityMetadataManagerTest,
       UndoInSessionSuppressedEntity_DoesNotNotifyObserversIfNotSuppressed) {
  MockPersonalContextEntityMetadataManagerObserver observer;
  manager().AddObserver(&observer);

  EntityInstance passport = test::GetPassportEntityInstance();
  EXPECT_CALL(observer, OnEntitySuppressionsChanged()).Times(0);
  EXPECT_FALSE(manager().UndoInSessionSuppressedEntity(passport.guid()));
}

// Tests that remote sync or bridge-triggered updates notify manager observers.
TEST_F(PersonalContextEntityMetadataManagerTest,
       SyncBridgeObserverNotifiesManagerObservers) {
  MockPersonalContextEntityMetadataManagerObserver observer;
  manager().AddObserver(&observer);

  EXPECT_CALL(observer, OnEntitySuppressionsChanged()).Times(1);
  PersonalContextEntityMetadataSyncBridge::Observer& bridge_observer =
      manager();
  bridge_observer.OnSuppressionsChanged();
}

// Tests that GetSyncControllerDelegate forwards to the sync bridge.
TEST_F(PersonalContextEntityMetadataManagerTest, GetSyncControllerDelegate) {
  EXPECT_CALL(mock_processor(), GetControllerDelegate());
  manager().GetSyncControllerDelegate();
}

// Tests that ClearEntries with a full time range removes all suppressed
// entities and notifies observers.
TEST_F(PersonalContextEntityMetadataManagerTest, ClearEntries) {
  EntityInstance passport = test::GetPassportEntityInstance();
  EntityInstance vehicle = GetVehicleEntityInstance();
  ASSERT_TRUE(manager().SuppressEntity(passport));
  ASSERT_TRUE(manager().SuppressEntity(vehicle));

  MockPersonalContextEntityMetadataManagerObserver observer;
  manager().AddObserver(&observer);

  EXPECT_CALL(observer, OnEntitySuppressionsChanged()).Times(1);
  EXPECT_TRUE(manager().ClearEntries(base::Time(), base::Time::Max()));

  EXPECT_FALSE(manager().IsSuppressed(passport));
  EXPECT_FALSE(manager().IsSuppressed(vehicle));
}

// Tests that ClearEntries only removes suppressed entities created within
// [delete_begin, delete_end].
TEST_F(PersonalContextEntityMetadataManagerTest, ClearEntries_TimeRange) {
  EntityInstance passport = test::GetPassportEntityInstance();
  EntityInstance vehicle = GetVehicleEntityInstance();
  ASSERT_TRUE(manager().SuppressEntity(passport));

  task_environment().FastForwardBy(base::Hours(2));
  const base::Time delete_begin = base::Time::Now() - base::Hours(1);
  ASSERT_TRUE(manager().SuppressEntity(vehicle));

  MockPersonalContextEntityMetadataManagerObserver observer;
  manager().AddObserver(&observer);

  EXPECT_CALL(observer, OnEntitySuppressionsChanged());
  EXPECT_TRUE(manager().ClearEntries(delete_begin, base::Time::Max()));

  EXPECT_TRUE(manager().IsSuppressed(passport));
  EXPECT_FALSE(manager().IsSuppressed(vehicle));
  EXPECT_FALSE(manager().UndoInSessionSuppressedEntity(vehicle.guid()));
  EXPECT_CALL(observer, OnEntitySuppressionsChanged());
  EXPECT_TRUE(manager().UndoInSessionSuppressedEntity(passport.guid()));
}

// Tests that ClearEntries returns false and does not notify observers
// when nothing is suppressed.
TEST_F(PersonalContextEntityMetadataManagerTest, ClearEntries_Empty) {
  MockPersonalContextEntityMetadataManagerObserver observer;
  manager().AddObserver(&observer);

  EXPECT_CALL(observer, OnEntitySuppressionsChanged()).Times(0);
  EXPECT_FALSE(manager().ClearEntries(base::Time(), base::Time::Max()));
}

// Tests that CountEntriesCreatedBetween counts the suppressions created
// within the given inclusive time range.
TEST_F(PersonalContextEntityMetadataManagerTest, CountEntriesCreatedBetween) {
  EXPECT_EQ(
      manager().CountEntriesCreatedBetween(base::Time(), base::Time::Max()),
      0u);

  const base::Time suppression_time = base::Time::Now();
  ASSERT_TRUE(manager().SuppressEntity(test::GetPassportEntityInstance()));

  EXPECT_EQ(
      manager().CountEntriesCreatedBetween(base::Time(), base::Time::Max()),
      1u);
  // Both bounds are inclusive.
  EXPECT_EQ(
      manager().CountEntriesCreatedBetween(suppression_time, suppression_time),
      1u);
  EXPECT_EQ(manager().CountEntriesCreatedBetween(
                base::Time(), suppression_time - base::Seconds(1)),
            0u);

  // The vehicle satisfies two merge constraints (plate number and VIN), so
  // suppressing it records two entries.
  task_environment().FastForwardBy(base::Hours(2));
  ASSERT_TRUE(manager().SuppressEntity(GetVehicleEntityInstance()));
  EXPECT_EQ(
      manager().CountEntriesCreatedBetween(base::Time(), base::Time::Max()),
      3u);
  EXPECT_EQ(manager().CountEntriesCreatedBetween(
                base::Time::Now() - base::Hours(1), base::Time::Max()),
            2u);

  ASSERT_TRUE(manager().ClearEntries(base::Time(), base::Time::Max()));
  EXPECT_EQ(
      manager().CountEntriesCreatedBetween(base::Time(), base::Time::Max()),
      0u);
}

// Tests that all operations fail gracefully if the sync bridge never loads,
// e.g. because encryption is unavailable.
TEST_F(PersonalContextEntityMetadataManagerTest, BridgeNotLoaded) {
  base::RunLoop run_loop;
  EXPECT_CALL(mock_processor(), ReportError)
      .WillOnce(base::test::RunOnceClosure(run_loop.QuitClosure()));
  os_crypt_async::OSCryptAsync os_crypt_async_without_keys({});
  auto bridge = std::make_unique<PersonalContextEntityMetadataSyncBridge>(
      mock_processor().CreateForwardingProcessor(),
      syncer::DataTypeStoreTestUtil::FactoryForInMemoryStoreForTest(),
      &os_crypt_async_without_keys);
  run_loop.Run();
  ASSERT_FALSE(bridge->IsLoaded());
  PersonalContextEntityMetadataManager manager(std::move(bridge));

  MockPersonalContextEntityMetadataManagerObserver observer;
  base::ScopedObservation<PersonalContextEntityMetadataManager,
                          PersonalContextEntityMetadataManager::Observer>
      observation{&observer};
  observation.Observe(&manager);
  EXPECT_CALL(observer, OnEntitySuppressionsChanged()).Times(0);

  EntityInstance passport = CreateMaskedPersonalContextPassport();
  EXPECT_FALSE(manager.SuppressEntity(passport));
  EXPECT_FALSE(manager.IsSuppressed(passport));
  EXPECT_FALSE(manager.ConfirmEntity(passport));
  EXPECT_FALSE(manager.IsConfirmed(passport));
  EXPECT_FALSE(manager.UndoInSessionSuppressedEntity(passport.guid()));
  EXPECT_FALSE(manager.ClearEntries(base::Time(), base::Time::Max()));
  EXPECT_EQ(manager.CountEntriesCreatedBetween(base::Time(), base::Time::Max()),
            0u);
}

// Tests that a new masked personal context entity instance is initially not
// confirmed.
TEST_F(PersonalContextEntityMetadataManagerTest, InitiallyNotConfirmed) {
  EntityInstance passport = CreateMaskedPersonalContextPassport();

  EXPECT_FALSE(manager().IsConfirmed(passport));
}

// Tests that confirming a masked personal context entity instance marks it as
// confirmed without notifying suppression observers.
TEST_F(PersonalContextEntityMetadataManagerTest,
       ConfirmEntityMarksAsConfirmed) {
  MockPersonalContextEntityMetadataManagerObserver observer;
  base::ScopedObservation<PersonalContextEntityMetadataManager,
                          PersonalContextEntityMetadataManager::Observer>
      observation{&observer};
  observation.Observe(&manager());
  EXPECT_CALL(observer, OnEntitySuppressionsChanged()).Times(0);

  EntityInstance passport = CreateMaskedPersonalContextPassport();
  EXPECT_TRUE(manager().ConfirmEntity(passport));
  EXPECT_TRUE(manager().IsConfirmed(passport));
}

// Tests that re-confirming an already confirmed entity returns false.
TEST_F(PersonalContextEntityMetadataManagerTest, DuplicateConfirmReturnsFalse) {
  EntityInstance passport = CreateMaskedPersonalContextPassport();
  ASSERT_TRUE(manager().ConfirmEntity(passport));

  EXPECT_FALSE(manager().ConfirmEntity(passport));
}

// Tests that confirming an entity does not confirm another entity when any
// attribute differs (even if merge constraints match).
TEST_F(PersonalContextEntityMetadataManagerTest,
       NotConfirmedIfAnyAttributeDiffers) {
  EntityInstance passport1 =
      CreateMaskedPersonalContextPassport(test::PassportEntityOptions{
          .name = u"Alice", .number = u"LR1234567", .country = u"US"});
  EntityInstance passport2 =
      CreateMaskedPersonalContextPassport(test::PassportEntityOptions{
          .name = u"Bob", .number = u"LR1234567", .country = u"US"});
  ASSERT_TRUE(manager().ConfirmEntity(passport1));

  EXPECT_TRUE(manager().IsConfirmed(passport1));
  EXPECT_FALSE(manager().IsConfirmed(passport2));
}

// Tests that passing an unmasked, non-masked, or non-personal-context entity to
// `ConfirmEntity()` or `IsConfirmed()` triggers a `CHECK`.
TEST_F(PersonalContextEntityMetadataManagerTest,
       ConfirmAndIsConfirmedRequireMaskedPersonalContextEntity) {
  EntityInstance unmasked_personal_context_passport =
      test::GetPassportEntityInstance(test::PassportEntityOptions{
          .record_type = EntityInstance::RecordType::kPersonalContext});
  EntityInstance masked_wallet_passport = test::MaskEntityInstance(
      test::GetPassportEntityInstance(test::PassportEntityOptions{
          .record_type = EntityInstance::RecordType::kServerWallet}));
  EntityInstance non_masked_personal_context_vehicle = GetVehicleEntityInstance(
      {.record_type = EntityInstance::RecordType::kPersonalContext});

  EXPECT_CHECK_DEATH(
      manager().ConfirmEntity(unmasked_personal_context_passport));
  EXPECT_CHECK_DEATH(manager().IsConfirmed(unmasked_personal_context_passport));
  EXPECT_CHECK_DEATH(manager().ConfirmEntity(masked_wallet_passport));
  EXPECT_CHECK_DEATH(manager().IsConfirmed(masked_wallet_passport));
  EXPECT_CHECK_DEATH(
      manager().ConfirmEntity(non_masked_personal_context_vehicle));
  EXPECT_CHECK_DEATH(
      manager().IsConfirmed(non_masked_personal_context_vehicle));
}

// Tests that ClearEntries and CountEntriesCreatedBetween also cover confirmed
// entities without notifying suppression observers when no suppressions were
// removed.
TEST_F(PersonalContextEntityMetadataManagerTest,
       ClearAndCountIncludeConfirmedEntities) {
  EntityInstance passport = CreateMaskedPersonalContextPassport();
  ASSERT_TRUE(manager().ConfirmEntity(passport));
  EXPECT_EQ(
      manager().CountEntriesCreatedBetween(base::Time(), base::Time::Max()),
      1u);

  MockPersonalContextEntityMetadataManagerObserver observer;
  base::ScopedObservation<PersonalContextEntityMetadataManager,
                          PersonalContextEntityMetadataManager::Observer>
      observation{&observer};
  observation.Observe(&manager());
  EXPECT_CALL(observer, OnEntitySuppressionsChanged()).Times(0);

  EXPECT_TRUE(manager().ClearEntries(base::Time(), base::Time::Max()));
  EXPECT_FALSE(manager().IsConfirmed(passport));
  EXPECT_EQ(
      manager().CountEntriesCreatedBetween(base::Time(), base::Time::Max()),
      0u);
}

// Tests that a masked personal context entity whose attributes are all empty or
// whitespace-only cannot be confirmed.
TEST_F(PersonalContextEntityMetadataManagerTest,
       EmptyOrWhitespaceOnlyEntityCannotBeConfirmed) {
  EntityInstance passport = CreateMaskedPersonalContextPassport(
      test::PassportEntityOptions{.name = u"",
                                  .number = u"   ",
                                  .country = nullptr,
                                  .expiry_date = nullptr,
                                  .issue_date = nullptr});

  EXPECT_FALSE(manager().ConfirmEntity(passport));
  EXPECT_FALSE(manager().IsConfirmed(passport));
}

}  // namespace
}  // namespace autofill
