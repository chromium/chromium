// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/webdata/valuables/valuable_sync_bridge.h"

#include <memory>

#include "base/files/scoped_temp_dir.h"
#include "base/i18n/language_tag.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/protobuf_matchers.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_instance.h"
#include "components/autofill/core/browser/data_model/payments/autofill_offer_data.h"
#include "components/autofill/core/browser/data_model/valuables/loyalty_card.h"
#include "components/autofill/core/browser/test_utils/entity_data_test_util.h"
#include "components/autofill/core/browser/webdata/autofill_ai/entity_sync_util.h"
#include "components/autofill/core/browser/webdata/autofill_ai/entity_table.h"
#include "components/autofill/core/browser/webdata/mock_autofill_webdata_backend.h"
#include "components/autofill/core/browser/webdata/payments/payments_autofill_table.h"
#include "components/autofill/core/browser/webdata/valuables/valuables_sync_test_util.h"
#include "components/autofill/core/browser/webdata/valuables/valuables_sync_util.h"
#include "components/autofill/core/browser/webdata/valuables/valuables_table.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/autofill_payments_features.h"
#include "components/os_crypt/async/browser/test_utils.h"
#include "components/sync/base/data_type.h"
#include "components/sync/base/features.h"
#include "components/sync/model/data_batch.h"
#include "components/sync/protocol/autofill_valuable_specifics.pb.h"
#include "components/sync/test/mock_data_type_local_change_processor.h"
#include "components/sync/test/unknown_field_util.h"
#include "components/webdata/common/web_database.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace autofill {
namespace {

using base::test::EqualsProto;
using syncer::test::AddUnknownFieldToProto;
using syncer::test::HasUnknownField;
using testing::_;
using testing::ElementsAre;
using testing::Property;
using testing::Return;
using testing::ReturnRef;
using testing::UnorderedElementsAre;

#if !BUILDFLAG(IS_IOS)
constexpr char kId1[] = "1";
constexpr char kId2[] = "2";
constexpr char kInvalidId[] = "";

std::vector<LoyaltyCard> ExtractLoyaltyCardsFromDataBatch(
    std::unique_ptr<syncer::DataBatch> batch) {
  std::vector<LoyaltyCard> loyalty_cards;
  while (batch->HasNext()) {
    const syncer::KeyAndData& data_pair = batch->Next();
    loyalty_cards.push_back(CreateAutofillLoyaltyCardFromSpecifics(
        data_pair.second->specifics.autofill_valuable()));
  }
  return loyalty_cards;
}

std::vector<AutofillOfferData> ExtractOffersFromDataBatch(
    std::unique_ptr<syncer::DataBatch> batch) {
  std::vector<AutofillOfferData> offers;
  while (batch->HasNext()) {
    const syncer::KeyAndData& data_pair = batch->Next();
    offers.push_back(CreateOfferDataFromValuableSpecifics(
        data_pair.second->specifics.autofill_valuable()));
  }
  return offers;
}
#endif  // !BUILDFLAG(IS_IOS)

std::unique_ptr<syncer::EntityData> CreateEntityDataFromSpecifics(
    sync_pb::AutofillValuableSpecifics specifics) {
  std::unique_ptr<syncer::EntityData> entity_data =
      std::make_unique<syncer::EntityData>();
  entity_data->name = specifics.id();
  entity_data->specifics.mutable_autofill_valuable()->CopyFrom(specifics);
  return entity_data;
}

std::vector<EntityInstance> ExtractEntitiesFromDataBatch(
    std::unique_ptr<syncer::DataBatch> batch) {
  std::vector<EntityInstance> entities;
  while (batch->HasNext()) {
    const syncer::KeyAndData& data_pair = batch->Next();
    entities.push_back(*CreateEntityInstanceFromSpecifics(
        data_pair.second->specifics.autofill_valuable()));
  }
  return entities;
}

EntityInstance GetLocalVehicleEntityInstance(
    test::VehicleOptions options = {}) {
  return test::GetVehicleEntityInstance(
      {.record_type = EntityInstance::RecordType::kLocal});
}

EntityInstance GetServerVehicleEntityInstance(
    test::VehicleOptions options = {}) {
  options.nickname = "";
  options.date_modified = {};
  options.use_date = {};
  options.record_type = EntityInstance::RecordType::kServerWallet;
  return test::GetVehicleEntityInstance(options);
}

}  // namespace

class ValuableSyncBridgeTest : public testing::Test {
 public:
  // Creates the `bridge()` and mocks its `ValuablesTable`.
  void SetUp() override {
    feature_list_.InitWithFeatures(
        {syncer::kSyncWalletFlightReservations,
         syncer::kSyncWalletVehicleRegistrations,
         features::kAutofillAiWalletShopping,
         features::kAutofillEnableWalletDisclosureNoticePublicPass},
        /*disabled_features=*/{});
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    db_.AddTable(&valuables_table_);
    db_.AddTable(&sync_metadata_table_);
    db_.AddTable(&entity_table_);
    db_.AddTable(&payments_table_);
    db_.Init(temp_dir_.GetPath().AppendASCII("SyncTestWebDatabase"),
             encryptor_);
    ON_CALL(backend_, GetDatabase()).WillByDefault(Return(&db_));
    ON_CALL(mock_processor_, GetPossiblyTrimmedRemoteSpecifics)
        .WillByDefault(ReturnRef(sync_pb::EntitySpecifics::default_instance()));

    ResetBridge();
  }

  // (Re)creates the `bridge()` with the given `app_locale`.
  void ResetBridge(const base::i18n::LanguageTag& app_locale =
                       base::i18n::GetKnownLanguageTag("en-US")) {
    bridge_ = std::make_unique<ValuableSyncBridge>(
        mock_processor_.CreateForwardingProcessor(), app_locale, &backend_);
  }

#if !BUILDFLAG(IS_IOS)
  // Tells the processor to starts syncing with pre-existing `loyalty_cards`.
  // Triggers the `bridge()`'s `MergeFullSyncData()`.
  // Returns true if syncing started successfully.
  bool SyncLoyaltyCards(const std::vector<LoyaltyCard>& loyalty_cards) {
    ON_CALL(mock_processor(), IsTrackingMetadata).WillByDefault(Return(true));
    syncer::EntityChangeList entity_data;
    for (const LoyaltyCard& card : loyalty_cards) {
      entity_data.push_back(syncer::EntityChange::CreateAdd(
          card.id().value(), CardToEntityData(card)));
    }
    // `MergeFullSyncData()` returns an error if it fails.
    return !bridge().MergeFullSyncData(bridge().CreateMetadataChangeList(),
                                       std::move(entity_data));
  }

  void AddLoyaltyCards(const std::vector<LoyaltyCard>& loyalty_cards) {
    valuables_table_.SetLoyaltyCards(loyalty_cards);
  }

  std::vector<LoyaltyCard> GetAllLoyaltyCardsFromTable() {
    return valuables_table_.GetLoyaltyCards();
  }

  syncer::EntityData CardToEntityData(const LoyaltyCard& card) {
    return std::move(*CreateEntityDataFromLoyaltyCard(card,
                                                      /*base_specifics=*/{}));
  }
#endif  // !BUILDFLAG(IS_IOS)

  // Tells the processor to starts syncing with pre-existing `entities`.
  // Triggers the `bridge()`'s `MergeFullSyncData()`.
  // Returns true if syncing started successfully.
  bool SyncEntityInstances(const std::vector<EntityInstance>& entities) {
    ON_CALL(mock_processor(), IsTrackingMetadata).WillByDefault(Return(true));
    syncer::EntityChangeList entity_data;
    for (const EntityInstance& entity : entities) {
      entity_data.push_back(syncer::EntityChange::CreateAdd(
          entity.guid().value(), EntityInstanceToEntityData(entity)));
    }
    // `MergeFullSyncData()` returns an error if it fails.
    return !bridge().MergeFullSyncData(bridge().CreateMetadataChangeList(),
                                       std::move(entity_data));
  }

  void AddEntities(const std::vector<EntityInstance>& entities) {
    for (const EntityInstance& entity : entities) {
      entity_table_.AddOrUpdateEntityInstance(entity);
    }
  }

  std::vector<EntityInstance> GetAllEntityInstancesFromTable() {
    return entity_table_.GetEntityInstances();
  }

  syncer::EntityData EntityInstanceToEntityData(const EntityInstance& entity) {
    return std::move(
        *CreateEntityDataFromEntityInstance(entity,
                                            /*base_specifics=*/{},
                                            /*legal_message_token=*/{}));
  }

  // Tells the processor to start syncing with pre-existing `offers`.
  // Triggers the `bridge()`'s `MergeFullSyncData()`.
  // Returns true if syncing started successfully.
  bool SyncOffers(
      const std::vector<sync_pb::AutofillValuableSpecifics>& offers) {
    ON_CALL(mock_processor(), IsTrackingMetadata).WillByDefault(Return(true));
    syncer::EntityChangeList entity_data;
    for (const sync_pb::AutofillValuableSpecifics& offer : offers) {
      entity_data.push_back(syncer::EntityChange::CreateAdd(
          offer.id(), std::move(*CreateEntityDataFromSpecifics(offer))));
    }
    // `MergeFullSyncData()` returns an error if it fails.
    return !bridge().MergeFullSyncData(bridge().CreateMetadataChangeList(),
                                       std::move(entity_data));
  }

  void AddOffers(const std::vector<AutofillOfferData>& offers) {
    payments_table_.SetAutofillOffers(offers);
  }

  std::vector<AutofillOfferData> GetAllOffersFromTable() {
    std::vector<std::unique_ptr<AutofillOfferData>> offer_ptrs;
    payments_table_.GetAutofillOffers(&offer_ptrs);
    return base::ToVector(
        offer_ptrs,
        [](const std::unique_ptr<AutofillOfferData>& offer) { return *offer; });
  }

  MockAutofillWebDataBackend& backend() { return backend_; }

  syncer::MockDataTypeLocalChangeProcessor& mock_processor() {
    return mock_processor_;
  }

  ValuableSyncBridge& bridge() { return *bridge_; }

 protected:
  base::ScopedTempDir temp_dir_;
  base::test::SingleThreadTaskEnvironment task_environment_;
  testing::NiceMock<MockAutofillWebDataBackend> backend_;
  scoped_refptr<const os_crypt_async::Encryptor> encryptor_ =
      os_crypt_async::GetTestEncryptorForTesting();
  ValuablesTable valuables_table_;
  AutofillSyncMetadataTable sync_metadata_table_;
  EntityTable entity_table_;
  PaymentsAutofillTable payments_table_;
  WebDatabase db_;
  testing::NiceMock<syncer::MockDataTypeLocalChangeProcessor> mock_processor_;
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<ValuableSyncBridge> bridge_;
};

// Tests that a failure in the database initialization reports an error and
// doesn't cause a crash.
// Regression test for crbug.com/1421663.
TEST_F(ValuableSyncBridgeTest, InitializationFailure) {
  // The database will be null if it failed to initialize.
  ON_CALL(backend(), GetDatabase()).WillByDefault(Return(nullptr));
  EXPECT_CALL(mock_processor(), ReportError);
  // The `bridge()` was already initialized during `SetUp()`. Recreate it.
  ValuableSyncBridge(mock_processor().CreateForwardingProcessor(),
                     base::i18n::GetKnownLanguageTag("en-US"), &backend());
}

// Tests that for specifics that represent AutofillAi entities, import
// constraints are enforced by the bridge's IsEntityDataValid().
TEST_F(ValuableSyncBridgeTest, IsEntityDataValid_ImportConstraints) {
  sync_pb::AutofillValuableSpecifics specifics;
  specifics.set_id("client-tag");
  // One way for an order to meet its import constraints is by having (at least)
  // an order id, merchant name and order date.
  sync_pb::Order& order = *specifics.mutable_order();
  order.set_id("123");
  order.set_merchant_name("Amazon");
  order.mutable_order_date()->set_day(30);
  order.mutable_order_date()->set_month(1);
  order.mutable_order_date()->set_year(2026);
  {
    base::HistogramTester histogram_tester;
    EXPECT_TRUE(
        bridge().IsEntityDataValid(*CreateEntityDataFromSpecifics(specifics)));
    histogram_tester.ExpectUniqueSample(
        "Autofill.Ai.ImportConstraintsMet.WalletSync.Order", true, 1);
  }

  // Without an order date, expect the specifics to be considered invalid.
  order.clear_order_date();
  {
    base::HistogramTester histogram_tester;
    EXPECT_FALSE(
        bridge().IsEntityDataValid(*CreateEntityDataFromSpecifics(specifics)));
    histogram_tester.ExpectUniqueSample(
        "Autofill.Ai.ImportConstraintsMet.WalletSync.Order", false, 1);
  }
}

// Tests that specifics w/o a management URL are counted but considered valid.
TEST_F(ValuableSyncBridgeTest, IsEntityDataValid_MissingManagementUrl) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillAiWalletServerProvidedDeepLink};
  sync_pb::AutofillValuableSpecifics specifics =
      CreateSpecificsFromEntityInstance(GetServerVehicleEntityInstance(),
                                        /*base_specifics=*/{});

  base::HistogramTester histogram_tester;
  EXPECT_TRUE(
      bridge().IsEntityDataValid(*CreateEntityDataFromSpecifics(specifics)));
  histogram_tester.ExpectUniqueSample(
      "Autofill.ValuableSync.ManagementUrlStatus",
      ValuableSyncBridge::AutofillAiWalletManagementUrlSyncStatus::
          kMissingOrEmpty,
      1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.ValuableSync.ManagementUrlStatus.Vehicle",
      ValuableSyncBridge::AutofillAiWalletManagementUrlSyncStatus::
          kMissingOrEmpty,
      1);
}

// Tests a successful check of specifics with a management URL.
TEST_F(ValuableSyncBridgeTest, IsEntityDataValid_ValidManagementUrl) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillAiWalletServerProvidedDeepLink};
  sync_pb::AutofillValuableSpecifics specifics =
      CreateSpecificsFromEntityInstance(GetServerVehicleEntityInstance(),
                                        /*base_specifics=*/{});
  specifics.set_pass_view_url("https://wallet.google.com/wallet/passes/123");

  base::HistogramTester histogram_tester;
  EXPECT_TRUE(
      bridge().IsEntityDataValid(*CreateEntityDataFromSpecifics(specifics)));
  histogram_tester.ExpectUniqueSample(
      "Autofill.ValuableSync.ManagementUrlStatus",
      ValuableSyncBridge::AutofillAiWalletManagementUrlSyncStatus::kValid, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.ValuableSync.ManagementUrlStatus.Vehicle",
      ValuableSyncBridge::AutofillAiWalletManagementUrlSyncStatus::kValid, 1);
}

// Tests that specifics with an invalid management URL are counted and flagged
// as illegal.
TEST_F(ValuableSyncBridgeTest, IsEntityDataValid_InvalidManagementUrl) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillAiWalletServerProvidedDeepLink};
  sync_pb::AutofillValuableSpecifics specifics =
      CreateSpecificsFromEntityInstance(GetServerVehicleEntityInstance(),
                                        /*base_specifics=*/{});
  specifics.set_pass_view_url("https://illegal.site.com/");

  base::HistogramTester histogram_tester;
  EXPECT_FALSE(
      bridge().IsEntityDataValid(*CreateEntityDataFromSpecifics(specifics)));
  histogram_tester.ExpectUniqueSample(
      "Autofill.ValuableSync.ManagementUrlStatus",
      ValuableSyncBridge::AutofillAiWalletManagementUrlSyncStatus::kInvalid, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.ValuableSync.ManagementUrlStatus.Vehicle",
      ValuableSyncBridge::AutofillAiWalletManagementUrlSyncStatus::kInvalid, 1);
}

// Tests that specifics with an invalid management URL are counted but not
// flagged as illegal if the feature flag for Wallet deeplinks is not enabled.
TEST_F(ValuableSyncBridgeTest,
       IsEntityDataValid_InvalidManagementUrl_FeatureDisabled) {
  sync_pb::AutofillValuableSpecifics specifics =
      CreateSpecificsFromEntityInstance(GetServerVehicleEntityInstance(),
                                        /*base_specifics=*/{});
  specifics.set_pass_view_url("https://illegal.site.com/");

  base::HistogramTester histogram_tester;
  // The illegal URL is tolerated if the deeplink feature is not enabled.
  EXPECT_TRUE(
      bridge().IsEntityDataValid(*CreateEntityDataFromSpecifics(specifics)));
  // The illegal URL is still counted, though.
  histogram_tester.ExpectUniqueSample(
      "Autofill.ValuableSync.ManagementUrlStatus",
      ValuableSyncBridge::AutofillAiWalletManagementUrlSyncStatus::kInvalid, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.ValuableSync.ManagementUrlStatus.Vehicle",
      ValuableSyncBridge::AutofillAiWalletManagementUrlSyncStatus::kInvalid, 1);
}

#if !BUILDFLAG(IS_IOS)
TEST_F(ValuableSyncBridgeTest, IsEntityDataValid_NonEmptyId) {
  // Valid case.
  std::unique_ptr<syncer::EntityData> entity =
      CreateEntityDataFromLoyaltyCard(TestLoyaltyCard(kId1),
                                      /*base_specifics=*/{});
  EXPECT_TRUE(bridge().IsEntityDataValid(*entity));
  // Invalid case.
  entity->specifics.mutable_autofill_valuable()->set_id(kInvalidId);
  EXPECT_FALSE(bridge().IsEntityDataValid(*entity));
}

// Tests that loyalty cards without a pass view URL are counted but considered
// valid.
TEST_F(ValuableSyncBridgeTest,
       IsLoyaltyCardEntityDataValid_MissingPassViewUrl) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillAiWalletServerProvidedDeepLink};
  sync_pb::AutofillValuableSpecifics specifics = TestLoyaltyCardSpecifics(kId1);
  specifics.clear_pass_view_url();

  base::HistogramTester histogram_tester;
  EXPECT_TRUE(
      bridge().IsEntityDataValid(*CreateEntityDataFromSpecifics(specifics)));
  histogram_tester.ExpectUniqueSample(
      "Autofill.ValuableSync.ManagementUrlStatus.LoyaltyCard",
      ValuableSyncBridge::AutofillAiWalletManagementUrlSyncStatus::
          kMissingOrEmpty,
      1);
}

// Tests a successful check of loyalty cards with a pass view URL.
TEST_F(ValuableSyncBridgeTest, IsLoyaltyCardEntityDataValid_ValidPassViewUrl) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillAiWalletServerProvidedDeepLink};
  sync_pb::AutofillValuableSpecifics specifics = TestLoyaltyCardSpecifics(kId1);
  specifics.set_pass_view_url("https://pay.google.com/gp/v/valuable/123");

  base::HistogramTester histogram_tester;
  EXPECT_TRUE(
      bridge().IsEntityDataValid(*CreateEntityDataFromSpecifics(specifics)));
  histogram_tester.ExpectUniqueSample(
      "Autofill.ValuableSync.ManagementUrlStatus.LoyaltyCard",
      ValuableSyncBridge::AutofillAiWalletManagementUrlSyncStatus::kValid, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.ValuableSync.ManagementUrlStatus",
      ValuableSyncBridge::AutofillAiWalletManagementUrlSyncStatus::kValid, 1);
}

// Tests that loyalty cards with an invalid pass view URL are counted and
// flagged as illegal.
TEST_F(ValuableSyncBridgeTest,
       IsLoyaltyCardEntityDataValid_InvalidPassViewUrl) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillAiWalletServerProvidedDeepLink};
  sync_pb::AutofillValuableSpecifics specifics = TestLoyaltyCardSpecifics(kId1);
  specifics.set_pass_view_url("https://illegal.site.com/");

  base::HistogramTester histogram_tester;
  EXPECT_FALSE(
      bridge().IsEntityDataValid(*CreateEntityDataFromSpecifics(specifics)));
  histogram_tester.ExpectUniqueSample(
      "Autofill.ValuableSync.ManagementUrlStatus.LoyaltyCard",
      ValuableSyncBridge::AutofillAiWalletManagementUrlSyncStatus::kInvalid, 1);
}

// Tests that loyalty cards with an invalid pass view URL are counted but not
// flagged as illegal if the Wallet server-provided deep link feature is not
// enabled.
TEST_F(ValuableSyncBridgeTest,
       IsLoyaltyCardEntityDataValid_InvalidPassViewUrl_FeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kAutofillAiWalletServerProvidedDeepLink);
  sync_pb::AutofillValuableSpecifics specifics = TestLoyaltyCardSpecifics(kId1);
  specifics.set_pass_view_url("https://illegal.site.com/");

  base::HistogramTester histogram_tester;
  EXPECT_TRUE(
      bridge().IsEntityDataValid(*CreateEntityDataFromSpecifics(specifics)));
  histogram_tester.ExpectUniqueSample(
      "Autofill.ValuableSync.ManagementUrlStatus.LoyaltyCard",
      ValuableSyncBridge::AutofillAiWalletManagementUrlSyncStatus::kInvalid, 1);
}

TEST_F(ValuableSyncBridgeTest, IsLoyaltyCardEntityDataValid) {
  sync_pb::AutofillValuableSpecifics specifics = TestLoyaltyCardSpecifics(kId1);
  EXPECT_TRUE(
      bridge().IsEntityDataValid(*CreateEntityDataFromSpecifics(specifics)));

  specifics.mutable_loyalty_card()->clear_program_logo();
  EXPECT_TRUE(
      bridge().IsEntityDataValid(*CreateEntityDataFromSpecifics(specifics)));
  EXPECT_TRUE(bridge().IsEntityDataValid(*CreateEntityDataFromSpecifics(
      TestLoyaltyCardSpecifics(kId1, /*program_logo=*/""))));
}

TEST_F(ValuableSyncBridgeTest, IsLoyaltyCardEntityDataInvalid) {
  // Invalid id.
  EXPECT_FALSE(bridge().IsEntityDataValid(
      *CreateEntityDataFromSpecifics(TestLoyaltyCardSpecifics(kInvalidId))));

  // Invalid program logo.
  EXPECT_FALSE(bridge().IsEntityDataValid(*CreateEntityDataFromSpecifics(
      TestLoyaltyCardSpecifics(kId1, /*program_logo=*/"logo.png"))));

  // Invalid number.
  EXPECT_FALSE(bridge().IsEntityDataValid(
      *CreateEntityDataFromSpecifics(TestLoyaltyCardSpecifics(
          kId1, /*program_logo=*/"http://foobar.com/logo.png",
          /*number=*/""))));

  // Invalid merchant name.
  sync_pb::AutofillValuableSpecifics empty_merchant_name_specifics =
      TestLoyaltyCardSpecifics(kId1);
  empty_merchant_name_specifics.mutable_loyalty_card()->clear_merchant_name();
  EXPECT_FALSE(bridge().IsEntityDataValid(
      *CreateEntityDataFromSpecifics(empty_merchant_name_specifics)));
}

TEST_F(ValuableSyncBridgeTest, IsOfferEntityDataValid) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableWalletDirectOffers};
  sync_pb::AutofillValuableSpecifics specifics = TestOfferSpecifics(kId1);
  EXPECT_TRUE(
      bridge().IsEntityDataValid(*CreateEntityDataFromSpecifics(specifics)));

  // The offer title image url is not used and doesn't affect validity.
  specifics.mutable_offer()->clear_offer_title_image_url();
  EXPECT_TRUE(
      bridge().IsEntityDataValid(*CreateEntityDataFromSpecifics(specifics)));
  EXPECT_TRUE(bridge().IsEntityDataValid(*CreateEntityDataFromSpecifics(
      TestOfferSpecifics(kId1, {.offer_title_image_url = ""}))));
  EXPECT_TRUE(bridge().IsEntityDataValid(*CreateEntityDataFromSpecifics(
      TestOfferSpecifics(kId1, {.offer_title_image_url = "invalid_url"}))));

  // Description is optional and does not affect validity.
  specifics.mutable_offer()->clear_description();
  EXPECT_TRUE(
      bridge().IsEntityDataValid(*CreateEntityDataFromSpecifics(specifics)));
  EXPECT_TRUE(bridge().IsEntityDataValid(*CreateEntityDataFromSpecifics(
      TestOfferSpecifics(kId1, {.description = ""}))));
}

// The server is not required to send numeric offer ids, so ids that cannot be
// parsed as an int64 must still be accepted.
TEST_F(ValuableSyncBridgeTest, IsOfferEntityDataValid_NonNumericId) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableWalletDirectOffers};
  for (const char* id :
       {"offer-abc", "0123", "9223372036854775808", "-1", "  ", "a1b2c3"}) {
    SCOPED_TRACE(id);
    EXPECT_TRUE(bridge().IsEntityDataValid(
        *CreateEntityDataFromSpecifics(TestOfferSpecifics(id))));
  }
}

TEST_F(ValuableSyncBridgeTest, IsOfferEntityDataInvalid_Id) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableWalletDirectOffers};
  // Invalid id.
  EXPECT_FALSE(bridge().IsEntityDataValid(
      *CreateEntityDataFromSpecifics(TestOfferSpecifics(kInvalidId))));
}

TEST_F(ValuableSyncBridgeTest, IsOfferEntityDataInvalid_OfferCode) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableWalletDirectOffers};
  // Invalid offer code.
  EXPECT_FALSE(bridge().IsEntityDataValid(*CreateEntityDataFromSpecifics(
      TestOfferSpecifics(kId1, {.offer_code = ""}))));
}

TEST_F(ValuableSyncBridgeTest, IsOfferEntityDataInvalid_OfferDetailsUrl) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableWalletDirectOffers};
  // Invalid offer details url.
  EXPECT_FALSE(bridge().IsEntityDataValid(*CreateEntityDataFromSpecifics(
      TestOfferSpecifics(kId1, {.pass_view_url = "invalid_url"}))));

  // Empty offer details url.
  EXPECT_FALSE(bridge().IsEntityDataValid(*CreateEntityDataFromSpecifics(
      TestOfferSpecifics(kId1, {.pass_view_url = ""}))));

  // Missing offer details url.
  sync_pb::AutofillValuableSpecifics missing_pass_view_url_specifics =
      TestOfferSpecifics(kId1);
  missing_pass_view_url_specifics.clear_pass_view_url();
  EXPECT_FALSE(bridge().IsEntityDataValid(
      *CreateEntityDataFromSpecifics(missing_pass_view_url_specifics)));

  // Offer details url that isn't a Google domain.
  EXPECT_FALSE(bridge().IsEntityDataValid(
      *CreateEntityDataFromSpecifics(TestOfferSpecifics(
          kId1, {.pass_view_url = "https://illegal.site.com/"}))));

  // Offer details url that isn't HTTPS.
  EXPECT_FALSE(bridge().IsEntityDataValid(
      *CreateEntityDataFromSpecifics(TestOfferSpecifics(
          kId1, {.pass_view_url = "http://pay.google.com/gp/v/valuable/1"}))));
}

TEST_F(ValuableSyncBridgeTest, IsOfferEntityDataValid_WalletOfferDetailsUrls) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableWalletDirectOffers};
  for (const char* url : {"https://pay.google.com/gp/v/valuable/1",
                          "https://wallet.google.com/wallet/passes/1"}) {
    SCOPED_TRACE(url);
    EXPECT_TRUE(bridge().IsEntityDataValid(*CreateEntityDataFromSpecifics(
        TestOfferSpecifics(kId1, {.pass_view_url = url}))));
  }
}

TEST_F(ValuableSyncBridgeTest, IsOfferEntityDataInvalid_IssuerDomains) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableWalletDirectOffers};
  // Missing issuer domains.
  sync_pb::AutofillValuableSpecifics empty_issuer_domains_specifics =
      TestOfferSpecifics(kId1);
  empty_issuer_domains_specifics.mutable_offer()->clear_issuer_domains();
  EXPECT_FALSE(bridge().IsEntityDataValid(
      *CreateEntityDataFromSpecifics(empty_issuer_domains_specifics)));

  // Empty issuer domain entry.
  sync_pb::AutofillValuableSpecifics empty_issuer_domain_entry_specifics =
      TestOfferSpecifics(kId1);
  empty_issuer_domain_entry_specifics.mutable_offer()->add_issuer_domains("");
  EXPECT_FALSE(bridge().IsEntityDataValid(
      *CreateEntityDataFromSpecifics(empty_issuer_domain_entry_specifics)));

  // Invalid issuer domain entry.
  sync_pb::AutofillValuableSpecifics invalid_issuer_domain_specifics =
      TestOfferSpecifics(kId1);
  invalid_issuer_domain_specifics.mutable_offer()->add_issuer_domains(
      "invalid_url");
  EXPECT_FALSE(bridge().IsEntityDataValid(
      *CreateEntityDataFromSpecifics(invalid_issuer_domain_specifics)));
}

TEST_F(ValuableSyncBridgeTest, IsOfferEntityDataInvalid_OfferShortTitle) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableWalletDirectOffers};
  // Invalid offer short title.
  EXPECT_FALSE(bridge().IsEntityDataValid(*CreateEntityDataFromSpecifics(
      TestOfferSpecifics(kId1, {.offer_short_title = ""}))));

  // Missing offer short title.
  sync_pb::AutofillValuableSpecifics empty_short_title_specifics =
      TestOfferSpecifics(kId1);
  empty_short_title_specifics.mutable_offer()->clear_offer_short_title();
  EXPECT_FALSE(bridge().IsEntityDataValid(
      *CreateEntityDataFromSpecifics(empty_short_title_specifics)));
}

TEST_F(ValuableSyncBridgeTest, IsOfferEntityDataInvalid_Expiry) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableWalletDirectOffers};
  // Invalid expiry (<= 0).
  EXPECT_FALSE(bridge().IsEntityDataValid(*CreateEntityDataFromSpecifics(
      TestOfferSpecifics(kId1, {.expiration_time_unix_epoch_micros = 0}))));

  // Missing expiry.
  sync_pb::AutofillValuableSpecifics missing_expiry_specifics =
      TestOfferSpecifics(kId1);
  missing_expiry_specifics.mutable_offer()
      ->clear_expiration_time_unix_epoch_micros();
  EXPECT_FALSE(bridge().IsEntityDataValid(
      *CreateEntityDataFromSpecifics(missing_expiry_specifics)));

  // Expired, so that expired offers aren't stored.
  EXPECT_FALSE(bridge().IsEntityDataValid(*CreateEntityDataFromSpecifics(
      TestOfferSpecifics(kId1, {.expiration_time_unix_epoch_micros =
                                    (base::Time::Now() - base::Days(1) -
                                     base::Time::UnixEpoch())
                                        .InMicroseconds()}))));

  // Not expired.
  EXPECT_TRUE(bridge().IsEntityDataValid(*CreateEntityDataFromSpecifics(
      TestOfferSpecifics(kId1, {.expiration_time_unix_epoch_micros =
                                    (base::Time::Now() + base::Days(1) -
                                     base::Time::UnixEpoch())
                                        .InMicroseconds()}))));
}

// The issue time is optional, so offers without one must not be dropped.
TEST_F(ValuableSyncBridgeTest, IsOfferEntityDataValid_OptionalIssueTime) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableWalletDirectOffers};
  // Missing issue time.
  sync_pb::AutofillValuableSpecifics missing_issue_time_specifics =
      TestOfferSpecifics(kId1);
  missing_issue_time_specifics.mutable_offer()
      ->clear_issue_time_unix_epoch_micros();
  EXPECT_TRUE(bridge().IsEntityDataValid(
      *CreateEntityDataFromSpecifics(missing_issue_time_specifics)));

  // Non-positive issue time.
  sync_pb::AutofillValuableSpecifics negative_issue_time_specifics =
      TestOfferSpecifics(kId1);
  negative_issue_time_specifics.mutable_offer()
      ->set_issue_time_unix_epoch_micros(-1);
  EXPECT_TRUE(bridge().IsEntityDataValid(
      *CreateEntityDataFromSpecifics(negative_issue_time_specifics)));
}

TEST_F(ValuableSyncBridgeTest, IsOfferEntityDataInvalid_MissingIssuerName) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableWalletDirectOffers};
  sync_pb::AutofillValuableSpecifics specifics = TestOfferSpecifics(kId1);
  specifics.mutable_offer()->clear_issuer_name();
  EXPECT_FALSE(
      bridge().IsEntityDataValid(*CreateEntityDataFromSpecifics(specifics)));
}

TEST_F(ValuableSyncBridgeTest, IsOfferEntityDataInvalid_FeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kAutofillEnableWalletDirectOffers);
  EXPECT_FALSE(bridge().IsEntityDataValid(
      *CreateEntityDataFromSpecifics(TestOfferSpecifics(kId1))));
}

TEST_F(ValuableSyncBridgeTest, IsOfferEntityDataInvalid_LocaleNotSupported) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableWalletDirectOffers};
  ResetBridge(base::i18n::GetKnownLanguageTag("fr-FR"));
  EXPECT_FALSE(bridge().IsEntityDataValid(
      *CreateEntityDataFromSpecifics(TestOfferSpecifics(kId1))));
}

// Tests that during the initial sync, `MergeFullSyncData()` writes remote
// offers to the `PaymentsAutofillTable` and notifies observers.
TEST_F(ValuableSyncBridgeTest, MergeFullSyncData_Offers) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableWalletDirectOffers};

  EXPECT_CALL(backend(),
              NotifyOnAutofillChangedBySync(syncer::AUTOFILL_VALUABLE));

  EXPECT_TRUE(SyncOffers({TestOfferSpecifics(kId1), TestOfferSpecifics(kId2)}));

  const std::vector<AutofillOfferData> offers = GetAllOffersFromTable();
  ASSERT_EQ(offers.size(), 2u);
  EXPECT_EQ(offers[0].offer_id(), "1");
  EXPECT_EQ(offers[1].offer_id(), "2");
  EXPECT_EQ(offers[0].promo_code(), "SAFEWAY50");
  EXPECT_EQ(offers[0].offer_details_url(),
            GURL("https://pay.google.com/gp/v/valuable/1"));
  EXPECT_THAT(offers[0].merchant_origins(),
              ElementsAre(GURL("https://safeway.com/")));
  EXPECT_EQ(offers[0].display_strings().value_prop_text,
            "50% off your next purchase");
  EXPECT_EQ(offers[0].offer_short_title(), "50% off");
  EXPECT_EQ(offers[0].expiry(),
            base::Time::UnixEpoch() +
                base::Microseconds(kTestOfferExpirationTimeUnixEpochMicros));
}

// Tests that syncing the same offers twice doesn't notify observers.
TEST_F(ValuableSyncBridgeTest, MergeFullSyncData_SameOffers) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableWalletDirectOffers};

  ASSERT_TRUE(SyncOffers({TestOfferSpecifics(kId1)}));
  ASSERT_EQ(GetAllOffersFromTable().size(), 1u);

  EXPECT_CALL(backend(), NotifyOnAutofillChangedBySync).Times(0);
  EXPECT_TRUE(SyncOffers({TestOfferSpecifics(kId1)}));
  EXPECT_EQ(GetAllOffersFromTable().size(), 1u);
}

// Tests that turning sync off clears all offers.
TEST_F(ValuableSyncBridgeTest, ApplyDisableSyncChanges_Offers) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableWalletDirectOffers};

  ASSERT_TRUE(SyncOffers({TestOfferSpecifics(kId1)}));
  ASSERT_EQ(GetAllOffersFromTable().size(), 1u);

  EXPECT_CALL(backend(),
              NotifyOnAutofillChangedBySync(syncer::AUTOFILL_VALUABLE));
  bridge().ApplyDisableSyncChanges(bridge().CreateMetadataChangeList());

  EXPECT_TRUE(GetAllOffersFromTable().empty());
}

// Tests that during the initial sync, `MergeFullSyncData()` incorporates remote
// loyalty cards.
TEST_F(ValuableSyncBridgeTest, MergeFullSyncData) {
  const LoyaltyCard remote1 = TestLoyaltyCard(kId1);
  const LoyaltyCard remote2 = TestLoyaltyCard(kId2);

  EXPECT_CALL(mock_processor(), Put).Times(0);
  EXPECT_CALL(mock_processor(), Delete).Times(0);
  EXPECT_CALL(backend(), CommitChanges);
  EXPECT_CALL(backend(),
              NotifyOnAutofillChangedBySync(syncer::AUTOFILL_VALUABLE));

  EXPECT_TRUE(SyncLoyaltyCards({remote1, remote2}));

  EXPECT_THAT(GetAllLoyaltyCardsFromTable(),
              UnorderedElementsAre(remote1, remote2));
}

// Tests that loyalty cards with empty logo url are synced and stored.
TEST_F(ValuableSyncBridgeTest, LoyaltyCardsWithNoProgramLogo) {
  const LoyaltyCard remote1 = LoyaltyCard(
      ValuableId(std::string("no_logo")), "merchant_name", "program_name",
      GURL(), "card_number", {GURL("https://domain.example")},
      /*use_date=*/{}, /*use_count=*/0);

  EXPECT_CALL(mock_processor(), Put).Times(0);
  EXPECT_CALL(mock_processor(), Delete).Times(0);
  EXPECT_CALL(backend(), CommitChanges);
  EXPECT_CALL(backend(),
              NotifyOnAutofillChangedBySync(syncer::AUTOFILL_VALUABLE));

  EXPECT_TRUE(SyncLoyaltyCards({remote1}));

  EXPECT_THAT(GetAllLoyaltyCardsFromTable(), UnorderedElementsAre(remote1));
}

// Tests that `MergeFullSyncData()` replaces currently stored loyalty cards.
TEST_F(ValuableSyncBridgeTest, MergeFullSyncData_ReplacePreviousData) {
  const LoyaltyCard remote1 = TestLoyaltyCard(kId1);
  const LoyaltyCard remote2 = TestLoyaltyCard(kId2);

  EXPECT_CALL(backend(), CommitChanges).Times(2);
  EXPECT_CALL(backend(),
              NotifyOnAutofillChangedBySync(syncer::AUTOFILL_VALUABLE))
      .Times(2);

  EXPECT_TRUE(SyncLoyaltyCards({remote1}));
  EXPECT_THAT(GetAllLoyaltyCardsFromTable(), ElementsAre(remote1));

  EXPECT_TRUE(SyncLoyaltyCards({remote2}));
  EXPECT_THAT(GetAllLoyaltyCardsFromTable(), ElementsAre(remote2));
}

// Tests that `GetDataForCommit()` returns only the requested loyalty cards.
TEST_F(ValuableSyncBridgeTest, GetDataForCommit_LoyaltyCards) {
  const LoyaltyCard card1 = TestLoyaltyCard(kId1);
  const LoyaltyCard card2 = TestLoyaltyCard(kId2);
  AddLoyaltyCards({card1, card2});

  std::unique_ptr<syncer::DataBatch> batch = bridge().GetDataForCommit({kId1});
  EXPECT_THAT(ExtractLoyaltyCardsFromDataBatch(std::move(batch)),
              ElementsAre(card1));
}

// Tests that `GetDataForCommit()` includes unknown fields from the server for
// loyalty cards.
TEST_F(ValuableSyncBridgeTest,
       GetDataForCommit_LoyaltyCards_PreservesUnknownFields) {
  const LoyaltyCard card = TestLoyaltyCard(kId1);
  AddLoyaltyCards({card});

  sync_pb::EntitySpecifics base_specifics;
  AddUnknownFieldToProto(*base_specifics.mutable_autofill_valuable(),
                         "unknown_field");

  ON_CALL(mock_processor_, GetPossiblyTrimmedRemoteSpecifics)
      .WillByDefault(ReturnRef(base_specifics));

  std::unique_ptr<syncer::DataBatch> batch = bridge().GetDataForCommit({kId1});
  ASSERT_TRUE(batch->HasNext());
  const syncer::KeyAndData& data_pair = batch->Next();
  ASSERT_EQ(data_pair.first, kId1);
  EXPECT_THAT(data_pair.second->specifics.autofill_valuable(),
              HasUnknownField("unknown_field"));
}

// Tests that `GetAllDataForDebugging()` returns all loyalty cards.
TEST_F(ValuableSyncBridgeTest, GetAllDataForDebuggingForLoyaltyCards) {
  const LoyaltyCard card1 = TestLoyaltyCard(kId1);
  const LoyaltyCard card2 = TestLoyaltyCard(kId2);
  AddLoyaltyCards({card1, card2});

  std::vector<LoyaltyCard> loyalty_cards =
      ExtractLoyaltyCardsFromDataBatch(bridge().GetAllDataForDebugging());
  EXPECT_THAT(loyalty_cards, UnorderedElementsAre(card1, card2));
}

// Tests that `GetAllDataForDebugging()` returns all offers.
TEST_F(ValuableSyncBridgeTest, GetAllDataForDebuggingForOffers) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableWalletDirectOffers};
  const AutofillOfferData offer1 =
      CreateOfferDataFromValuableSpecifics(TestOfferSpecifics(kId1));
  const AutofillOfferData offer2 =
      CreateOfferDataFromValuableSpecifics(TestOfferSpecifics(kId2));
  AddOffers({offer1, offer2});

  EXPECT_THAT(ExtractOffersFromDataBatch(bridge().GetAllDataForDebugging()),
              UnorderedElementsAre(offer1, offer2));
}

// Tests that `GetAllDataForDebugging()` doesn't return offers if Wallet Direct
// Offers are disabled.
TEST_F(ValuableSyncBridgeTest,
       GetAllDataForDebuggingForOffers_DirectOffersDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kAutofillEnableWalletDirectOffers);
  AddOffers({CreateOfferDataFromValuableSpecifics(TestOfferSpecifics(kId1))});

  EXPECT_FALSE(bridge().GetAllDataForDebugging()->HasNext());
}

// Tests that trimming `AutofillValuableSpecifics` with only supported values
// set results in a zero-length specifics.
TEST_F(ValuableSyncBridgeTest,
       TrimAllSupportedFieldsFromRemoteSpecificsPreservesOnlySupportedFields) {
  sync_pb::EntitySpecifics specifics;
  sync_pb::AutofillValuableSpecifics* autofill_valuables_specifics =
      specifics.mutable_autofill_valuable();
  sync_pb::LoyaltyCard* loyalty_card =
      autofill_valuables_specifics->mutable_loyalty_card();
  loyalty_card->mutable_program_name()->assign("program_name");
  loyalty_card->mutable_program_logo()->assign("program_logo");
  loyalty_card->mutable_merchant_name()->assign("merchant_name");
  loyalty_card->mutable_loyalty_card_number()->assign("card_number");
  *loyalty_card->add_merchant_domains() = "https://www.domain.example";

  EXPECT_EQ(bridge()
                .TrimAllSupportedFieldsFromRemoteSpecifics(specifics)
                .ByteSizeLong(),
            0u);
}

// Tests that trimming `AutofillValuableSpecifics` with unsupported fields
// will only preserve the unknown fields.
TEST_F(ValuableSyncBridgeTest,
       TrimRemoteSpecificsReturnsEmptyProtoWhenAllFieldsAreSupported) {
  sync_pb::EntitySpecifics specifics_with_only_unknown_fields;
  *specifics_with_only_unknown_fields.mutable_autofill_valuable()
       ->mutable_unknown_fields() = "unsupported_fields";

  sync_pb::EntitySpecifics specifics_with_known_and_unknown_fields =
      specifics_with_only_unknown_fields;
  sync_pb::AutofillValuableSpecifics* autofill_valuables_specifics =
      specifics_with_known_and_unknown_fields.mutable_autofill_valuable();
  sync_pb::LoyaltyCard* loyalty_card =
      autofill_valuables_specifics->mutable_loyalty_card();

  loyalty_card->mutable_program_name()->assign("program_name");
  loyalty_card->mutable_program_logo()->assign("program_logo");
  loyalty_card->mutable_merchant_name()->assign("merchant_name");
  loyalty_card->mutable_loyalty_card_number()->assign("card_number");
  *loyalty_card->add_merchant_domains() = "https://www.domain.example";

  EXPECT_THAT(bridge().TrimAllSupportedFieldsFromRemoteSpecifics(
                  specifics_with_known_and_unknown_fields),
              EqualsProto(specifics_with_only_unknown_fields));
}

// Tests that when the server sends the same data as the client has, nothing
// changes on the client.
TEST_F(ValuableSyncBridgeTest, MergeFullSyncData_SameValuablesData) {
  const LoyaltyCard card1 = TestLoyaltyCard(kId1);
  const LoyaltyCard card2 = TestLoyaltyCard(kId2);
  AddLoyaltyCards({card1, card2});

  EXPECT_CALL(backend(),
              NotifyOnAutofillChangedBySync(syncer::AUTOFILL_VALUABLE))
      .Times(0);
  // We still need to commit the updated progress marker on the client.
  EXPECT_CALL(backend(), CommitChanges());
  SyncLoyaltyCards({card1, card2});
  EXPECT_THAT(GetAllLoyaltyCardsFromTable(),
              UnorderedElementsAre(card1, card2));
}

// Tests that local metadata of server loyalty cards is preserved during a full
// sync.
TEST_F(ValuableSyncBridgeTest,
       MergeFullSyncData_LoyaltyCard_PreservesLocalMetadata) {
  // 1. Setup an initial server entity and simulate local usage, which updates
  // the metadata.
  LoyaltyCard server_card = TestLoyaltyCard(kId1);
  server_card.RecordLoyaltyCardUsed(test::kJune2017);
  AddLoyaltyCards({server_card});

  const ValuableMetadata local_metadata =
      *valuables_table_.GetValuableMetadata(server_card.id());

  // 2. Prepare new data from sync. It has the same ID but different
  // attributes and default metadata.
  LoyaltyCard synced_card = TestLoyaltyCard(kId1);
  synced_card.set_merchant_name("server_merchant_name");

  // 3. Trigger the sync.
  EXPECT_CALL(backend(), CommitChanges);
  EXPECT_CALL(backend(),
              NotifyOnAutofillChangedBySync(syncer::AUTOFILL_VALUABLE));
  EXPECT_TRUE(SyncLoyaltyCards({synced_card}));

  // 4. Verify the result.
  std::vector<LoyaltyCard> cards_in_db = GetAllLoyaltyCardsFromTable();
  ASSERT_THAT(cards_in_db, testing::SizeIs(1));
  // Metadata should be the preserved local metadata.
  EXPECT_EQ(cards_in_db[0].metadata(), local_metadata);
}

#endif  // !BUILDFLAG(IS_IOS)

TEST_F(ValuableSyncBridgeTest, GetStorageKey) {
  EntityInstance vehicle = GetServerVehicleEntityInstance(
      {.guid = "00000000-0000-4000-8000-300000000000"});
  std::unique_ptr<syncer::EntityData> entity =
      CreateEntityDataFromEntityInstance(vehicle, /*base_specifics=*/{},
                                         /*legal_message_token=*/{});
  ASSERT_TRUE(bridge().IsEntityDataValid(*entity));
  EXPECT_EQ("00000000-0000-4000-8000-300000000000",
            bridge().GetStorageKey(*entity));
}

TEST_F(ValuableSyncBridgeTest, GetClientTag) {
  EntityInstance vehicle = GetServerVehicleEntityInstance(
      {.guid = "00000000-0000-4000-8000-300000000000"});
  std::unique_ptr<syncer::EntityData> entity =
      CreateEntityDataFromEntityInstance(vehicle, /*base_specifics=*/{},
                                         /*legal_message_token=*/{});
  ASSERT_TRUE(bridge().IsEntityDataValid(*entity));
  EXPECT_EQ("00000000-0000-4000-8000-300000000000",
            bridge().GetClientTag(*entity));
}

TEST_F(ValuableSyncBridgeTest, SupportsIncrementalUpdates) {
  EXPECT_TRUE(bridge().SupportsIncrementalUpdates());
}

// Tests that `GetDataForCommit()` returns only the requested entities.
TEST_F(ValuableSyncBridgeTest, GetDataForCommit_Entities) {
  const EntityInstance vehicle1 = GetServerVehicleEntityInstance(
      {.guid = "00000000-0000-2000-8000-300000000000"});
  const EntityInstance vehicle2 = GetServerVehicleEntityInstance(
      {.guid = "00000000-0000-4000-8000-300000000000"});
  AddEntities({vehicle1, vehicle2});

  std::unique_ptr<syncer::DataBatch> batch =
      bridge().GetDataForCommit({"00000000-0000-4000-8000-300000000000"});
  EXPECT_THAT(ExtractEntitiesFromDataBatch(std::move(batch)),
              ElementsAre(vehicle2));
}

// Tests that `GetDataForCommit()` includes unknown fields from the server.
TEST_F(ValuableSyncBridgeTest,
       GetDataForCommit_Entities_PreservesUnknownFields) {
  const EntityInstance vehicle = GetServerVehicleEntityInstance(
      {.guid = "00000000-0000-2000-8000-300000000000"});
  AddEntities({vehicle});

  sync_pb::EntitySpecifics base_specifics;
  AddUnknownFieldToProto(*base_specifics.mutable_autofill_valuable(),
                         "unknown_field");

  ON_CALL(mock_processor_, GetPossiblyTrimmedRemoteSpecifics)
      .WillByDefault(ReturnRef(base_specifics));

  std::unique_ptr<syncer::DataBatch> batch =
      bridge().GetDataForCommit({vehicle.guid().value()});
  ASSERT_TRUE(batch->HasNext());
  const syncer::KeyAndData& data_pair = batch->Next();
  ASSERT_EQ(data_pair.first, vehicle.guid().value());
  EXPECT_THAT(data_pair.second->specifics.autofill_valuable(),
              HasUnknownField("unknown_field"));
}

// Tests that `GetDataForCommit()` returns an empty batch for no keys.
TEST_F(ValuableSyncBridgeTest, GetDataForCommit_NoKeys) {
  const EntityInstance vehicle = GetServerVehicleEntityInstance(
      {.guid = "00000000-0000-4000-8000-300000000000"});
  AddEntities({vehicle});

  std::unique_ptr<syncer::DataBatch> batch = bridge().GetDataForCommit({});
  EXPECT_FALSE(batch->HasNext());
}

// Tests that `GetDataForCommit()` returns an empty batch for non-existent keys.
TEST_F(ValuableSyncBridgeTest, GetDataForCommit_NonExistentKeys) {
  const EntityInstance vehicle = GetServerVehicleEntityInstance(
      {.guid = "00000000-0000-4000-8000-300000000000"});
  AddEntities({vehicle});

  std::unique_ptr<syncer::DataBatch> batch =
      bridge().GetDataForCommit({"non-existent-key"});
  EXPECT_FALSE(batch->HasNext());
}

// Tests that `ApplyDisableSyncChanges()` clears all data in ValuablesTable when
// the data type gets disabled.
TEST_F(ValuableSyncBridgeTest, ApplyDisableSyncChanges) {
  const EntityInstance vehicle = GetServerVehicleEntityInstance(
      {.guid = "00000000-0000-4000-8000-300000000000"});
  ASSERT_TRUE(SyncEntityInstances({vehicle}));
  ASSERT_THAT(GetAllEntityInstancesFromTable(), ElementsAre(vehicle));

  EXPECT_CALL(backend(), CommitChanges());
  EXPECT_CALL(backend(),
              NotifyOnAutofillChangedBySync(syncer::AUTOFILL_VALUABLE));

  bridge().ApplyDisableSyncChanges(bridge().CreateMetadataChangeList());

  EXPECT_TRUE(GetAllEntityInstancesFromTable().empty());
}

// Tests that local metadata of server entities is preserved during a full sync.
TEST_F(ValuableSyncBridgeTest,
       MergeFullSyncData_EntityInstance_PreservesLocalMetadata) {
  // 1. Setup an initial server entity and simulate local usage, which updates
  // the metadata.
  EntityInstance server_vehicle = GetServerVehicleEntityInstance(
      {.model = u"Model T", .guid = "00000000-0000-4000-8000-300000000000"});
  server_vehicle.RecordEntityUsed(test::kJune2017);
  AddEntities({server_vehicle});

  const EntityInstance::EntityMetadata local_metadata =
      *entity_table_.GetEntityMetadata(server_vehicle.guid());

  // 2. Prepare new data from sync. It has the same GUID but different
  // attributes and default metadata.
  EntityInstance synced_vehicle = GetServerVehicleEntityInstance(
      {.model = u"Model S", .guid = "00000000-0000-4000-8000-300000000000"});

  // 3. Trigger the sync.
  EXPECT_CALL(backend(), CommitChanges);
  EXPECT_CALL(backend(),
              NotifyOnAutofillChangedBySync(syncer::AUTOFILL_VALUABLE));
  EXPECT_TRUE(SyncEntityInstances({synced_vehicle}));

  // 4. Verify the result.
  std::vector<EntityInstance> entities_in_db = GetAllEntityInstancesFromTable();
  ASSERT_THAT(entities_in_db, testing::SizeIs(1));
  // Metadata should be the preserved local metadata.
  EXPECT_EQ(entities_in_db[0].metadata(), local_metadata);
}

// Tests that `GetAllDataForDebugging()` returns all server stored entities.
TEST_F(ValuableSyncBridgeTest,
       GetAllDataForDebuggingReturnsOnlyServerEntities) {
  EntityInstance local_vehicle = GetLocalVehicleEntityInstance(
      {.guid = "00000000-0000-4000-8000-300000000000"});
  EntityInstance server_vehicle = GetServerVehicleEntityInstance(
      {.guid = "00000000-0000-4000-8000-500000000000"});
  AddEntities({local_vehicle, server_vehicle});

  std::vector<EntityInstance> entities =
      ExtractEntitiesFromDataBatch(bridge().GetAllDataForDebugging());
  EXPECT_THAT(entities, ElementsAre(server_vehicle));
}

// Tests that `SetEntities()` correctly adds entities to the table.
TEST_F(ValuableSyncBridgeTest, SetEntities) {
  const EntityInstance vehicle1 = GetServerVehicleEntityInstance(
      {.guid = "00000000-0000-4000-8000-300000000000"});
  const EntityInstance vehicle2 = GetServerVehicleEntityInstance(
      {.guid = "00000000-0000-5000-3000-200000000000"});

  EXPECT_CALL(backend(), CommitChanges);
  EXPECT_CALL(backend(),
              NotifyOnAutofillChangedBySync(syncer::AUTOFILL_VALUABLE));
  EXPECT_TRUE(SyncEntityInstances({vehicle1, vehicle2}));

  EXPECT_THAT(GetAllEntityInstancesFromTable(),
              UnorderedElementsAre(vehicle1, vehicle2));
}

// Tests that `SetEntities()` clears any existing server entities before adding
// new ones.
TEST_F(ValuableSyncBridgeTest, SetEntities_ClearsExistingServerEntities) {
  const EntityInstance local_vehicle = GetLocalVehicleEntityInstance(
      {.guid = "00000000-0000-4000-8000-300000000000"});
  const EntityInstance wallet_vehicle = GetServerVehicleEntityInstance(
      {.guid = "00000000-0000-5000-3000-200000000000"});

  AddEntities({local_vehicle, wallet_vehicle});
  ASSERT_THAT(GetAllEntityInstancesFromTable(),
              UnorderedElementsAre(local_vehicle, wallet_vehicle));

  EXPECT_CALL(backend(), CommitChanges);
  EXPECT_CALL(backend(),
              NotifyOnAutofillChangedBySync(syncer::AUTOFILL_VALUABLE));

  const EntityInstance new_wallet_vehicle = GetServerVehicleEntityInstance(
      {.guid = "00000000-0000-1000-1000-100000000000"});
  EXPECT_TRUE(SyncEntityInstances({new_wallet_vehicle}));

  EXPECT_THAT(GetAllEntityInstancesFromTable(),
              UnorderedElementsAre(local_vehicle, new_wallet_vehicle));
}

// Tests that `SetEntities()` clears any existing server entities
// when the server syncs an empty list.
TEST_F(ValuableSyncBridgeTest,
       SetEntities_ClearsExistingEntitiesWhenServerEmpty) {
  const EntityInstance local_vehicle = GetLocalVehicleEntityInstance(
      {.guid = "00000000-0000-4000-8000-300000000000"});
  const EntityInstance wallet_vehicle = GetServerVehicleEntityInstance(
      {.guid = "00000000-0000-5000-3000-200000000000"});

  AddEntities({local_vehicle, wallet_vehicle});
  ASSERT_THAT(GetAllEntityInstancesFromTable(),
              UnorderedElementsAre(local_vehicle, wallet_vehicle));

  EXPECT_CALL(backend(), CommitChanges);
  EXPECT_CALL(backend(),
              NotifyOnAutofillChangedBySync(syncer::AUTOFILL_VALUABLE));

  EXPECT_TRUE(SyncEntityInstances({}));
  EXPECT_THAT(GetAllEntityInstancesFromTable(),
              UnorderedElementsAre(local_vehicle));
}

// Tests that `EntityInstanceChanged()` does nothing when flight and vehicle
// sync features are disabled.
TEST_F(ValuableSyncBridgeTest,
       EntityInstanceChanged_DoesNothingWhenFeaturesDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({}, {syncer::kSyncWalletFlightReservations,
                                     syncer::kSyncWalletVehicleRegistrations});
  const EntityInstance vehicle = GetServerVehicleEntityInstance();

  EXPECT_CALL(mock_processor(), Put).Times(0);

  bridge().EntityInstanceChanged(
      EntityInstanceChange(EntityInstanceChange::ADD, vehicle.guid(), vehicle),
      /*legal_message_token=*/std::nullopt);
}

// Tests that `EntityInstanceChanged()` ignores local entities.
TEST_F(ValuableSyncBridgeTest, EntityInstanceChanged_IgnoresLocalEntities) {
  EXPECT_CALL(mock_processor(), Put).Times(0);
  const EntityInstance vehicle = GetLocalVehicleEntityInstance();

  bridge().EntityInstanceChanged(
      EntityInstanceChange(EntityInstanceChange::ADD, vehicle.guid(), vehicle),
      /*legal_message_token=*/std::nullopt);
}

// Tests that `EntityInstanceChanged()` handles ADD and UPDATE changes.
TEST_F(ValuableSyncBridgeTest, EntityInstanceChanged_AddUpdate) {
  ON_CALL(mock_processor(), IsTrackingMetadata).WillByDefault(Return(true));
  const EntityInstance vehicle = GetServerVehicleEntityInstance();

  EXPECT_CALL(mock_processor(), Put)
      .WillOnce([](const std::string&,
                   std::unique_ptr<syncer::EntityData> entity_data,
                   syncer::MetadataChangeList*) {
        EXPECT_FALSE(entity_data->specifics.autofill_valuable()
                         .has_legal_message_token());
      });
  bridge().EntityInstanceChanged(
      EntityInstanceChange(EntityInstanceChange::ADD, vehicle.guid(), vehicle),
      /*legal_message_token=*/std::nullopt);

  EXPECT_CALL(mock_processor(), Put)
      .WillOnce([](const std::string&,
                   std::unique_ptr<syncer::EntityData> entity_data,
                   syncer::MetadataChangeList*) {
        EXPECT_FALSE(entity_data->specifics.autofill_valuable()
                         .has_legal_message_token());
      });
  bridge().EntityInstanceChanged(
      EntityInstanceChange(EntityInstanceChange::UPDATE, vehicle.guid(),
                           vehicle),
      /*legal_message_token=*/std::nullopt);
}

// Tests that `EntityInstanceChanged()` includes the legal message token.
TEST_F(ValuableSyncBridgeTest, EntityInstanceChanged_WithLegalMessageToken) {
  ON_CALL(mock_processor(), IsTrackingMetadata).WillByDefault(Return(true));
  const EntityInstance vehicle = GetServerVehicleEntityInstance();

  EXPECT_CALL(mock_processor(), Put)
      .WillOnce([&vehicle](const std::string& storage_key,
                           std::unique_ptr<syncer::EntityData> entity_data,
                           syncer::MetadataChangeList* metadata) {
        ASSERT_EQ(storage_key, vehicle.guid().value());
        EXPECT_EQ(
            entity_data->specifics.autofill_valuable().legal_message_token(),
            "test_token");
      });

  bridge().EntityInstanceChanged(
      EntityInstanceChange(EntityInstanceChange::ADD, vehicle.guid(), vehicle),
      "test_token");
}

// Tests that `GetDataForCommit()` reads a stored legal message token from
// `EntityTable` while the entity is unsynced (without `GetAllDataForDebugging`
// populating it), and that `ApplyIncrementalSyncChanges()` clears it once the
// commit succeeds.
TEST_F(ValuableSyncBridgeTest,
       GetDataForCommit_PreservesLegalMessageTokenUntilCommitSucceeds) {
  ON_CALL(mock_processor(), IsTrackingMetadata).WillByDefault(Return(true));
  const EntityInstance vehicle = GetServerVehicleEntityInstance();
  ASSERT_TRUE(entity_table_.AddOrUpdateEntityInstance(vehicle, "test_token"));

  // `GetAllDataForDebugging()` (`GetData()`) does not query or attach
  // `legal_message_token`.
  std::unique_ptr<syncer::DataBatch> debug_batch =
      bridge().GetAllDataForDebugging();
  ASSERT_TRUE(debug_batch);
  ASSERT_TRUE(debug_batch->HasNext());
  EXPECT_FALSE(debug_batch->Next()
                   .second->specifics.autofill_valuable()
                   .has_legal_message_token());

  // While the entity is unsynced, `ApplyIncrementalSyncChanges()` keeps the
  // token and `GetDataForCommit()` includes it on retry.
  ON_CALL(mock_processor(), IsEntityUnsynced(vehicle.guid().value()))
      .WillByDefault(Return(true));
  EXPECT_FALSE(bridge().ApplyIncrementalSyncChanges(
      bridge().CreateMetadataChangeList(), syncer::EntityChangeList()));

  std::unique_ptr<syncer::DataBatch> retry_batch =
      bridge().GetDataForCommit({vehicle.guid().value()});
  ASSERT_TRUE(retry_batch);
  ASSERT_TRUE(retry_batch->HasNext());
  EXPECT_EQ(retry_batch->Next()
                .second->specifics.autofill_valuable()
                .legal_message_token(),
            "test_token");
  EXPECT_FALSE(retry_batch->HasNext());

  // Once the commit succeeds (`IsEntityUnsynced` is false),
  // `OnCommitCompleted()` triggers `ApplyIncrementalSyncChanges()` with an
  // empty `EntityChangeList`, which clears the stored token in `EntityTable`.
  ON_CALL(mock_processor(), IsEntityUnsynced(vehicle.guid().value()))
      .WillByDefault(Return(false));
  EXPECT_FALSE(bridge().ApplyIncrementalSyncChanges(
      bridge().CreateMetadataChangeList(), syncer::EntityChangeList()));
  EXPECT_EQ(entity_table_.GetLegalMessageToken(vehicle.guid()), std::nullopt);

  std::unique_ptr<syncer::DataBatch> post_commit_batch =
      bridge().GetDataForCommit({vehicle.guid().value()});
  ASSERT_TRUE(post_commit_batch);
  ASSERT_TRUE(post_commit_batch->HasNext());
  EXPECT_FALSE(post_commit_batch->Next()
                   .second->specifics.autofill_valuable()
                   .has_legal_message_token());
}

// Tests that locally updating an entity before its initial creation commit has
// synced preserves the pending `legal_message_token` in both `Put()` and
// `GetDataForCommit()`, while subsequent updates after commit completion do not
// include the token.
TEST_F(
    ValuableSyncBridgeTest,
    EntityInstanceChanged_LocalUpdateBeforeInitialSyncPreservesLegalMessageToken) {
  ON_CALL(mock_processor(), IsTrackingMetadata).WillByDefault(Return(true));
  const EntityInstance vehicle = GetServerVehicleEntityInstance();
  ASSERT_TRUE(entity_table_.AddOrUpdateEntityInstance(vehicle, "test_token"));
  ON_CALL(mock_processor(), IsEntityUnsynced(vehicle.guid().value()))
      .WillByDefault(Return(true));

  // Simulate a local edit to the entity while it is still unsynced.
  const EntityInstance updated_vehicle =
      GetServerVehicleEntityInstance({.model = u"Updated Model"});
  ASSERT_EQ(updated_vehicle.guid(), vehicle.guid());
  ASSERT_TRUE(entity_table_.AddOrUpdateEntityInstance(updated_vehicle));

  EXPECT_CALL(mock_processor(), Put)
      .WillOnce([&updated_vehicle](
                    const std::string& storage_key,
                    std::unique_ptr<syncer::EntityData> entity_data,
                    syncer::MetadataChangeList*) {
        ASSERT_EQ(storage_key, updated_vehicle.guid().value());
        EXPECT_EQ(
            entity_data->specifics.autofill_valuable().legal_message_token(),
            "test_token");
      });
  bridge().EntityInstanceChanged(
      EntityInstanceChange(EntityInstanceChange::UPDATE, updated_vehicle.guid(),
                           updated_vehicle),
      /*legal_message_token=*/std::nullopt);

  std::unique_ptr<syncer::DataBatch> retry_batch =
      bridge().GetDataForCommit({updated_vehicle.guid().value()});
  ASSERT_TRUE(retry_batch);
  ASSERT_TRUE(retry_batch->HasNext());
  EXPECT_EQ(retry_batch->Next()
                .second->specifics.autofill_valuable()
                .legal_message_token(),
            "test_token");

  // Once the initial commit succeeds, the token is cleared and later updates no
  // longer include a `legal_message_token`.
  ON_CALL(mock_processor(), IsEntityUnsynced(vehicle.guid().value()))
      .WillByDefault(Return(false));
  EXPECT_FALSE(bridge().ApplyIncrementalSyncChanges(
      bridge().CreateMetadataChangeList(), syncer::EntityChangeList()));
  EXPECT_EQ(entity_table_.GetLegalMessageToken(vehicle.guid()), std::nullopt);

  EXPECT_CALL(mock_processor(), Put)
      .WillOnce([](const std::string&,
                   std::unique_ptr<syncer::EntityData> entity_data,
                   syncer::MetadataChangeList*) {
        EXPECT_FALSE(entity_data->specifics.autofill_valuable()
                         .has_legal_message_token());
      });
  bridge().EntityInstanceChanged(
      EntityInstanceChange(EntityInstanceChange::UPDATE, updated_vehicle.guid(),
                           updated_vehicle),
      /*legal_message_token=*/std::nullopt);
}

// Tests that `EntityInstanceChanged()` ignores a local entity REMOVE
// change.
TEST_F(ValuableSyncBridgeTest, EntityInstanceChanged_RemoveLocal) {
  EXPECT_CALL(mock_processor(), Put).Times(0);
  const EntityInstance vehicle = GetLocalVehicleEntityInstance();
  bridge().EntityInstanceChanged(
      EntityInstanceChange(EntityInstanceChange::REMOVE, vehicle.guid(),
                           vehicle),
      /*legal_message_token=*/std::nullopt);
}

// Tests that `EntityInstanceChanged()` doesn't commit changes for private
// passes.
TEST_F(ValuableSyncBridgeTest, EntityInstanceChanged_PrivatePasses) {
  const EntityInstance passport =
      test::MaskEntityInstance(test::GetPassportEntityInstance(
          {.record_type = EntityInstance::RecordType::kServerWallet}));
  EXPECT_CALL(mock_processor(), Put).Times(0);
  bridge().EntityInstanceChanged(
      EntityInstanceChange(EntityInstanceChange::ADD, passport.guid(),
                           passport),
      /*legal_message_token=*/std::nullopt);
  bridge().EntityInstanceChanged(
      EntityInstanceChange(EntityInstanceChange::UPDATE, passport.guid(),
                           passport),
      /*legal_message_token=*/std::nullopt);
  bridge().EntityInstanceChanged(
      EntityInstanceChange(EntityInstanceChange::REMOVE, passport.guid(),
                           passport),
      /*legal_message_token=*/std::nullopt);
}

// Tests that `EntityInstanceChanged()` doesn't commit changes for shopping
// types.
// Since shopping types are read-only this should never happen in practice - not
// even for metadata changes, since those are not propagated through
// `EntityInstanceChanged()`.
TEST_F(ValuableSyncBridgeTest, EntityInstanceChanged_Shopping) {
  const EntityInstance order = test::GetOrderEntityInstance(
      {.record_type = EntityInstance::RecordType::kServerWallet});
  const EntityInstance shipment = test::GetShipmentEntityInstance(
      {.record_type = EntityInstance::RecordType::kServerWallet});
  EXPECT_CALL(mock_processor(), Put).Times(0);
  bridge().EntityInstanceChanged(
      EntityInstanceChange(EntityInstanceChange::ADD, order.guid(), order),
      /*legal_message_token=*/std::nullopt);
  bridge().EntityInstanceChanged(
      EntityInstanceChange(EntityInstanceChange::UPDATE, shipment.guid(),
                           shipment),
      /*legal_message_token=*/std::nullopt);
}

// Tests that `EntityInstanceChanged()` includes unknown fields from the server.
TEST_F(ValuableSyncBridgeTest, EntityInstanceChanged_PreservesUnknownFields) {
  ON_CALL(mock_processor(), IsTrackingMetadata).WillByDefault(Return(true));
  const EntityInstance vehicle = GetServerVehicleEntityInstance(
      {.guid = "00000000-0000-2000-8000-300000000000"});

  sync_pb::EntitySpecifics base_specifics;
  AddUnknownFieldToProto(*base_specifics.mutable_autofill_valuable(),
                         "unknown_field");
  EXPECT_CALL(mock_processor(),
              GetPossiblyTrimmedRemoteSpecifics(vehicle.guid().value()))
      .WillOnce(ReturnRef(base_specifics));

  EXPECT_CALL(mock_processor(), Put)
      .WillOnce([&vehicle](const std::string& storage_key,
                           std::unique_ptr<syncer::EntityData> entity_data,
                           syncer::MetadataChangeList* metadata) {
        ASSERT_EQ(storage_key, vehicle.guid().value());
        EXPECT_THAT(entity_data->specifics.autofill_valuable(),
                    HasUnknownField("unknown_field"));
      });

  bridge().EntityInstanceChanged(
      EntityInstanceChange(EntityInstanceChange::ADD, vehicle.guid(), vehicle),
      /*legal_message_token=*/std::nullopt);
}

class ValuableSyncBridgeWithIncrementalUpdates : public ValuableSyncBridge {
 public:
  ValuableSyncBridgeWithIncrementalUpdates(
      std::unique_ptr<syncer::DataTypeLocalChangeProcessor> change_processor,
      const base::i18n::LanguageTag& app_locale,
      AutofillWebDataBackend* web_data_backend)
      : ValuableSyncBridge(std::move(change_processor),
                           app_locale,
                           web_data_backend) {}

  // syncer::DataTypeSyncBridge:
  bool SupportsIncrementalUpdates() const override { return true; }
};

class ValuableSyncBridgeIncrementalUpdatesTest : public ValuableSyncBridgeTest {
 public:
  void SetUp() override {
    ValuableSyncBridgeTest::SetUp();
    bridge_ = std::make_unique<ValuableSyncBridgeWithIncrementalUpdates>(
        mock_processor().CreateForwardingProcessor(),
        base::i18n::GetKnownLanguageTag("en-US"), &backend());
  }
};

#if !BUILDFLAG(IS_IOS)
// Tests that loyalty card changes passed to `ApplyIncrementalSyncChanges()`
// are applied.
TEST_F(ValuableSyncBridgeIncrementalUpdatesTest,
       ApplyIncrementalSyncChanges_LoyaltyCard) {
  const LoyaltyCard remote1 = TestLoyaltyCard(kId1);
  const LoyaltyCard remote2 = TestLoyaltyCard(kId2);

  // Expect changes to the loyalty cards.
  EXPECT_CALL(backend(), CommitChanges).Times(2);
  EXPECT_CALL(backend(),
              NotifyOnAutofillChangedBySync(syncer::AUTOFILL_VALUABLE))
      .Times(2);

  ASSERT_TRUE(SyncLoyaltyCards(/*loyalty_cards=*/{remote1}));
  EXPECT_THAT(GetAllLoyaltyCardsFromTable(), ElementsAre(remote1));

  // Add a new loyalty card.
  syncer::EntityChangeList entity_change_list;
  entity_change_list.push_back(syncer::EntityChange::CreateAdd(
      kId2, std::move(*CreateEntityDataFromLoyaltyCard(
                remote2, /*base_specifics=*/{}))));
  entity_change_list.push_back(
      syncer::EntityChange::CreateDelete(kId1, syncer::EntityData()));

  EXPECT_FALSE(bridge().ApplyIncrementalSyncChanges(
      bridge().CreateMetadataChangeList(), std::move(entity_change_list)));

  // Incremental updates were applied. Only `remote2` remains.
  EXPECT_THAT(GetAllLoyaltyCardsFromTable(), ElementsAre(remote2));
}

// Tests that local metadata of server loyalty cards is preserved during
// incremental updates.
TEST_F(ValuableSyncBridgeIncrementalUpdatesTest,
       ApplyIncrementalSyncChanges_LoyaltyCard_PreservesLocalMetadata) {
  // 1. Setup an entity and simulate local usage, which updates the metadata.
  LoyaltyCard local_card = TestLoyaltyCard(kId1);
  local_card.RecordLoyaltyCardUsed(test::kJune2017);
  AddLoyaltyCards({local_card});

  const ValuableMetadata local_metadata =
      *valuables_table_.GetValuableMetadata(local_card.id());

  // 2. Prepare an incremental update from sync.
  LoyaltyCard server_card = TestLoyaltyCard(kId1);
  server_card.set_merchant_name("server_merchant_name");

  syncer::EntityChangeList entity_change_list;
  entity_change_list.push_back(syncer::EntityChange::CreateUpdate(
      server_card.id().value(), CardToEntityData(server_card)));

  // 3. Apply the change.
  EXPECT_CALL(backend(), CommitChanges);
  EXPECT_CALL(backend(),
              NotifyOnAutofillChangedBySync(syncer::AUTOFILL_VALUABLE));
  EXPECT_FALSE(bridge().ApplyIncrementalSyncChanges(
      bridge().CreateMetadataChangeList(), std::move(entity_change_list)));

  // 4. Verify the result.
  std::vector<LoyaltyCard> cards_in_db = GetAllLoyaltyCardsFromTable();
  ASSERT_THAT(cards_in_db, testing::SizeIs(1));
  // Metadata should be the preserved local metadata.
  EXPECT_EQ(cards_in_db[0].metadata(), local_metadata);
}

// Tests that `NotifyOnValuableMetadataChanged` is called on loyalty card
// deletion when the `kSyncLoyaltyCardMetadata` and
// `kSyncAutofillValuableMetadata` features are enabled.
TEST_F(
    ValuableSyncBridgeIncrementalUpdatesTest,
    ApplyIncrementalSyncChanges_LoyaltyCard_NotifiesMetadataObserverOnDelete) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{syncer::kSyncAutofillValuableMetadata,
                            syncer::kSyncLoyaltyCardMetadata},
      /*disabled_features=*/{});

  const LoyaltyCard remote1 = TestLoyaltyCard(kId1);
  AddLoyaltyCards({remote1});
  const ValuableMetadata metadata = remote1.metadata();

  ValuableMetadataChange change(ValuableMetadataChange::REMOVE, remote1.id(),
                                metadata);
  EXPECT_CALL(backend(), NotifyOnValuableMetadataChanged(change));

  syncer::EntityChangeList entity_change_list;
  entity_change_list.push_back(syncer::EntityChange::CreateDelete(
      remote1.id().value(), syncer::EntityData()));

  EXPECT_FALSE(bridge().ApplyIncrementalSyncChanges(
      bridge().CreateMetadataChangeList(), std::move(entity_change_list)));
}

// Tests that `NotifyOnValuableMetadataChanged` is not called on entity
// deletion when the `kSyncLoyaltyCardMetadata` feature is disabled.
TEST_F(
    ValuableSyncBridgeIncrementalUpdatesTest,
    ApplyIncrementalSyncChanges_LoyaltyCard_DoesNotNotifyMetadataObserverOnDeleteWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{syncer::kSyncAutofillValuableMetadata},
      /*disabled_features=*/{syncer::kSyncLoyaltyCardMetadata});

  const LoyaltyCard remote1 = TestLoyaltyCard(kId1);
  AddLoyaltyCards({remote1});
  const ValuableMetadata metadata = remote1.metadata();

  ValuableMetadataChange change(ValuableMetadataChange::REMOVE, remote1.id(),
                                metadata);
  EXPECT_CALL(backend(), NotifyOnValuableMetadataChanged).Times(0);

  syncer::EntityChangeList entity_change_list;
  entity_change_list.push_back(syncer::EntityChange::CreateDelete(
      remote1.id().value(), syncer::EntityData()));

  EXPECT_FALSE(bridge().ApplyIncrementalSyncChanges(
      bridge().CreateMetadataChangeList(), std::move(entity_change_list)));
}

// Tests that an offer added through `ApplyIncrementalSyncChanges()` is written
// to `PaymentsAutofillTable` without dropping the offers already stored there.
TEST_F(ValuableSyncBridgeIncrementalUpdatesTest,
       ApplyIncrementalSyncChanges_AddsOffer) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableWalletDirectOffers};

  ASSERT_TRUE(SyncOffers({TestOfferSpecifics(kId1)}));
  ASSERT_EQ(GetAllOffersFromTable().size(), 1u);

  syncer::EntityChangeList entity_change_list;
  entity_change_list.push_back(syncer::EntityChange::CreateAdd(
      kId2,
      std::move(*CreateEntityDataFromSpecifics(TestOfferSpecifics(kId2)))));

  EXPECT_FALSE(bridge().ApplyIncrementalSyncChanges(
      bridge().CreateMetadataChangeList(), std::move(entity_change_list)));

  EXPECT_THAT(
      GetAllOffersFromTable(),
      UnorderedElementsAre(Property(&AutofillOfferData::offer_id, "1"),
                           Property(&AutofillOfferData::offer_id, "2")));
}

// Tests that an updated offer replaces the stored offer with the same id
// instead of being added a second time.
TEST_F(ValuableSyncBridgeIncrementalUpdatesTest,
       ApplyIncrementalSyncChanges_UpdatesOffer) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableWalletDirectOffers};

  ASSERT_TRUE(SyncOffers({TestOfferSpecifics(kId1)}));
  ASSERT_EQ(GetAllOffersFromTable().size(), 1u);
  ASSERT_EQ(GetAllOffersFromTable()[0].promo_code(), "SAFEWAY50");

  syncer::EntityChangeList entity_change_list;
  entity_change_list.push_back(syncer::EntityChange::CreateUpdate(
      kId1, std::move(*CreateEntityDataFromSpecifics(TestOfferSpecifics(
                kId1, {.offer_code = "SAFEWAY75",
                       .description = "75% off your next purchase"})))));

  EXPECT_FALSE(bridge().ApplyIncrementalSyncChanges(
      bridge().CreateMetadataChangeList(), std::move(entity_change_list)));

  const std::vector<AutofillOfferData> offers = GetAllOffersFromTable();
  ASSERT_EQ(offers.size(), 1u);
  EXPECT_EQ(offers[0].offer_id(), "1");
  EXPECT_EQ(offers[0].promo_code(), "SAFEWAY75");
}

// Tests that a deletion removes only the offer with the matching id.
TEST_F(ValuableSyncBridgeIncrementalUpdatesTest,
       ApplyIncrementalSyncChanges_DeletesOffer) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableWalletDirectOffers};

  ASSERT_TRUE(SyncOffers({TestOfferSpecifics(kId1), TestOfferSpecifics(kId2)}));
  ASSERT_EQ(GetAllOffersFromTable().size(), 2u);

  syncer::EntityChangeList entity_change_list;
  entity_change_list.push_back(
      syncer::EntityChange::CreateDelete(kId1, syncer::EntityData()));

  EXPECT_FALSE(bridge().ApplyIncrementalSyncChanges(
      bridge().CreateMetadataChangeList(), std::move(entity_change_list)));

  const std::vector<AutofillOfferData> offers = GetAllOffersFromTable();
  ASSERT_EQ(offers.size(), 1u);
  EXPECT_EQ(offers[0].offer_id(), "2");
}

// Tests that a deletion whose storage key doesn't belong to any offer leaves
// the stored offers untouched.
TEST_F(ValuableSyncBridgeIncrementalUpdatesTest,
       ApplyIncrementalSyncChanges_UnrelatedDeleteKeepsOffers) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableWalletDirectOffers};

  ASSERT_TRUE(SyncOffers({TestOfferSpecifics(kId1)}));
  ASSERT_EQ(GetAllOffersFromTable().size(), 1u);

  syncer::EntityChangeList entity_change_list;
  entity_change_list.push_back(syncer::EntityChange::CreateDelete(
      "00000000-0000-0000-0000-000000000009", syncer::EntityData()));

  EXPECT_FALSE(bridge().ApplyIncrementalSyncChanges(
      bridge().CreateMetadataChangeList(), std::move(entity_change_list)));

  const std::vector<AutofillOfferData> offers = GetAllOffersFromTable();
  ASSERT_EQ(offers.size(), 1u);
  EXPECT_EQ(offers[0].offer_id(), "1");
}
#endif  // !BUILDFLAG(IS_IOS)

// Tests that entity instance changes passed to `ApplyIncrementalSyncChanges()`
// are applied.
TEST_F(ValuableSyncBridgeIncrementalUpdatesTest,
       ApplyIncrementalSyncChanges_EntityInstance) {
  const EntityInstance remote1 = GetServerVehicleEntityInstance(
      {.guid = "00000000-0000-0000-0000-000000000001"});
  const EntityInstance remote2 = GetServerVehicleEntityInstance(
      {.guid = "00000000-0000-0000-0000-000000000002"});
  const EntityInstance remote2_updated = GetServerVehicleEntityInstance(
      {.model = u"updated", .guid = "00000000-0000-0000-0000-000000000002"});
  const EntityInstance local_entity = GetLocalVehicleEntityInstance(
      {.guid = "00000000-0000-0000-0000-000000000003"});

  AddEntities({local_entity});

  // Expect changes to the entities.
  EXPECT_CALL(backend(), CommitChanges).Times(2);
  EXPECT_CALL(backend(),
              NotifyOnAutofillChangedBySync(syncer::AUTOFILL_VALUABLE))
      .Times(2);

  ASSERT_TRUE(SyncEntityInstances(/*entities=*/{remote1}));
  EXPECT_THAT(GetAllEntityInstancesFromTable(),
              UnorderedElementsAre(remote1, local_entity));

  // Add a new entity and remove the old one.
  syncer::EntityChangeList entity_change_list;
  entity_change_list.push_back(syncer::EntityChange::CreateAdd(
      remote2.guid().value(), EntityInstanceToEntityData(remote2)));
  entity_change_list.push_back(syncer::EntityChange::CreateDelete(
      remote1.guid().value(), syncer::EntityData()));
  // Add an update.
  entity_change_list.push_back(syncer::EntityChange::CreateUpdate(
      remote2_updated.guid().value(),
      EntityInstanceToEntityData(remote2_updated)));

  EXPECT_FALSE(bridge().ApplyIncrementalSyncChanges(
      bridge().CreateMetadataChangeList(), std::move(entity_change_list)));

  // Incremental updates were applied. Only `remote2` and the local entity
  // remain.
  EXPECT_THAT(GetAllEntityInstancesFromTable(),
              UnorderedElementsAre(remote2_updated, local_entity));
}

// Tests that local metadata of server entities is preserved during incremental
// updates.
TEST_F(ValuableSyncBridgeIncrementalUpdatesTest,
       ApplyIncrementalSyncChanges_EntityInstance_PreservesLocalMetadata) {
  // 1. Setup an entity and simulate local usage, which updates the metadata.
  EntityInstance local_vehicle = GetServerVehicleEntityInstance(
      {.model = u"Model T", .guid = "00000000-0000-4000-8000-300000000000"});
  local_vehicle.RecordEntityUsed(test::kJune2017);
  AddEntities({local_vehicle});

  const EntityInstance::EntityMetadata local_metadata =
      *entity_table_.GetEntityMetadata(local_vehicle.guid());

  // 2. Prepare an incremental update from sync.
  const EntityInstance remote1_updated = GetServerVehicleEntityInstance(
      {.model = u"Model S", .guid = "00000000-0000-4000-8000-300000000000"});

  syncer::EntityChangeList entity_change_list;
  entity_change_list.push_back(syncer::EntityChange::CreateUpdate(
      remote1_updated.guid().value(),
      EntityInstanceToEntityData(remote1_updated)));

  // 3. Apply the change.
  EXPECT_CALL(backend(), CommitChanges);
  EXPECT_CALL(backend(),
              NotifyOnAutofillChangedBySync(syncer::AUTOFILL_VALUABLE));
  EXPECT_FALSE(bridge().ApplyIncrementalSyncChanges(
      bridge().CreateMetadataChangeList(), std::move(entity_change_list)));

  // 4. Verify the result.
  std::vector<EntityInstance> entities_in_db = GetAllEntityInstancesFromTable();
  ASSERT_THAT(entities_in_db, testing::SizeIs(1));
  // Metadata should be the preserved local metadata.
  EXPECT_EQ(entities_in_db[0].metadata(), local_metadata);
}

// Tests that `NotifyOnServerEntityMetadataChanged` is called on entity deletion
// when the `kSyncAutofillValuableMetadata` feature is enabled.
TEST_F(
    ValuableSyncBridgeIncrementalUpdatesTest,
    ApplyIncrementalSyncChanges_EntityInstance_NotifiesMetadataObserverOnDelete) {
  base::test::ScopedFeatureList feature_list{
      syncer::kSyncAutofillValuableMetadata};

  const EntityInstance remote1 = GetServerVehicleEntityInstance(
      {.guid = "00000000-0000-0000-0000-000000000001",
       .date_modified = base::Time::FromSecondsSinceUnixEpoch(200),
       .use_date = base::Time::FromSecondsSinceUnixEpoch(100),
       .use_count = 2});
  AddEntities({remote1});
  const EntityInstance::EntityMetadata metadata = remote1.metadata();

  EntityInstanceMetadataChange change(EntityInstanceMetadataChange::REMOVE,
                                      remote1.guid(), metadata);
  EXPECT_CALL(backend(), NotifyOnServerEntityMetadataChanged(change));

  syncer::EntityChangeList entity_change_list;
  entity_change_list.push_back(syncer::EntityChange::CreateDelete(
      remote1.guid().value(), syncer::EntityData()));

  EXPECT_FALSE(bridge().ApplyIncrementalSyncChanges(
      bridge().CreateMetadataChangeList(), std::move(entity_change_list)));
}

// Tests that `NotifyOnServerEntityMetadataChanged` is not called on entity
// deletion when the `kSyncAutofillValuableMetadata` feature is disabled.
TEST_F(
    ValuableSyncBridgeIncrementalUpdatesTest,
    ApplyIncrementalSyncChanges_EntityInstance_DoesNotNotifyMetadataObserverOnDeleteWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(syncer::kSyncAutofillValuableMetadata);

  const EntityInstance remote1 = GetServerVehicleEntityInstance(
      {.guid = "00000000-0000-0000-0000-000000000001",
       .date_modified = base::Time::FromSecondsSinceUnixEpoch(200),
       .use_date = base::Time::FromSecondsSinceUnixEpoch(100),
       .use_count = 2});
  AddEntities({remote1});
  const EntityInstance::EntityMetadata metadata = remote1.metadata();

  EntityInstanceMetadataChange change(EntityInstanceMetadataChange::REMOVE,
                                      remote1.guid(), metadata);
  EXPECT_CALL(backend(), NotifyOnServerEntityMetadataChanged).Times(0);

  syncer::EntityChangeList entity_change_list;
  entity_change_list.push_back(syncer::EntityChange::CreateDelete(
      remote1.guid().value(), syncer::EntityData()));

  EXPECT_FALSE(bridge().ApplyIncrementalSyncChanges(
      bridge().CreateMetadataChangeList(), std::move(entity_change_list)));
}

}  // namespace autofill
