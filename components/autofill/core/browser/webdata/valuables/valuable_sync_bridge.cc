// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/webdata/valuables/valuable_sync_bridge.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/sequence_checker.h"
#include "base/strings/strcat.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_instance.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_type_names.h"
#include "components/autofill/core/browser/data_model/valuables/loyalty_card.h"
#include "components/autofill/core/browser/data_model/valuables/valuable_types.h"
#include "components/autofill/core/browser/integrators/autofill_ai/autofill_ai_import_util.h"
#include "components/autofill/core/browser/integrators/autofill_ai/autofill_ai_wallet_util.h"
#include "components/autofill/core/browser/integrators/autofill_ai/metrics/autofill_ai_metrics.h"
#include "components/autofill/core/browser/webdata/autofill_ai/entity_sync_util.h"
#include "components/autofill/core/browser/webdata/autofill_change.h"
#include "components/autofill/core/browser/webdata/autofill_sync_bridge_util.h"
#include "components/autofill/core/browser/webdata/autofill_sync_metadata_table.h"
#include "components/autofill/core/browser/webdata/autofill_webdata_service.h"
#include "components/autofill/core/browser/webdata/payments/payments_autofill_table.h"
#include "components/autofill/core/browser/webdata/valuables/valuables_sync_util.h"
#include "components/autofill/core/browser/webdata/valuables/valuables_table.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/autofill_payments_features.h"
#include "components/autofill/core/common/dense_set.h"
#include "components/sync/base/data_type.h"
#include "components/sync/base/features.h"
#include "components/sync/model/client_tag_based_data_type_processor.h"
#include "components/sync/model/data_batch.h"
#include "components/sync/model/data_type_local_change_processor.h"
#include "components/sync/model/data_type_sync_bridge.h"
#include "components/sync/model/entity_change.h"
#include "components/sync/model/metadata_batch.h"
#include "components/sync/model/metadata_change_list.h"
#include "components/sync/model/model_error.h"
#include "components/sync/model/mutable_data_batch.h"
#include "components/sync/model/sync_metadata_store_change_list.h"
#include "components/sync/protocol/autofill_valuable_specifics.pb.h"
#include "components/sync/protocol/entity_data.h"
#include "components/webdata/common/web_database.h"
#include "sql/transaction.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#include "url/gurl.h"

namespace autofill {
namespace {

using AutofillAiWalletManagementUrlSyncStatus =
    ValuableSyncBridge::AutofillAiWalletManagementUrlSyncStatus;
using ValuableDatabaseOperationResult =
    ValuableSyncBridge::ValuableDatabaseOperationResult;

// The address of this variable is used as the user data key.
static const int kAutofillValuableSyncBridgeUserDataKey = 0;

constexpr bool IsLoyaltyCardSyncEnabled() {
#if BUILDFLAG(IS_IOS)
  return false;
#else
  return true;
#endif
}

// Tests whether `specifics` has an empty or valid Wallet management URL and
// logs the validation status to UMA. `valuable_type` is the metrics name of
// the valuable's type (e.g. "LoyaltyCard" or "Passport").
bool HasEmptyOrValidManagementUrl(
    const sync_pb::AutofillValuableSpecifics& specifics,
    std::string_view valuable_type) {
  const auto status =
      specifics.pass_view_url().empty()
          ? AutofillAiWalletManagementUrlSyncStatus::kMissingOrEmpty
      : IsValidWalletManagementUrl(GURL(specifics.pass_view_url()))
          ? AutofillAiWalletManagementUrlSyncStatus::kValid
          : AutofillAiWalletManagementUrlSyncStatus::kInvalid;
  constexpr char kHistogramPrefix[] =
      "Autofill.ValuableSync.ManagementUrlStatus";
  base::UmaHistogramEnumeration(kHistogramPrefix, status);
  base::UmaHistogramEnumeration(
      base::StrCat({kHistogramPrefix, ".", valuable_type}), status);

  if (!base::FeatureList::IsEnabled(
          features::kAutofillAiWalletServerProvidedDeepLink)) {
    // Tolerate invalid management URLs if the feature is not enabled.
    return true;
  }

  return status != AutofillAiWalletManagementUrlSyncStatus::kInvalid;
}

// Tests if the valuable `specifics` are valid and can be converted into an
// Autofill class instance using `CreateAutofillLoyaltyCardFromSpecifics()`.
bool AreAutofillLoyaltyCardSpecificsValid(
    const sync_pb::AutofillValuableSpecifics& specifics) {
  const auto HasEmptyOrValidProgramLogo =
      [](const sync_pb::AutofillValuableSpecifics& specifics) {
        return !specifics.loyalty_card().has_program_logo() ||
               specifics.loyalty_card().program_logo().empty() ||
               GURL(specifics.loyalty_card().program_logo()).is_valid();
      };

  return !specifics.id().empty() && specifics.has_loyalty_card() &&
         !specifics.loyalty_card().loyalty_card_number().empty() &&
         !specifics.loyalty_card().merchant_name().empty() &&
         HasEmptyOrValidProgramLogo(specifics) &&
         HasEmptyOrValidManagementUrl(specifics, "LoyaltyCard");
}

// Tests if the valuable `specifics` are valid and can be converted into an
// AutofillOfferData instance using `CreateOfferDataFromValuableSpecifics()`.
// The offer details URL (`pass_view_url`) is opened from Chrome UI, so it must
// be an HTTPS Google URL, like the Wallet management URL of loyalty cards.
// Expired offers are invalid, since they can't be used.
bool AreAutofillOfferSpecificsValid(
    const sync_pb::AutofillValuableSpecifics& specifics) {
  CHECK(specifics.has_offer());
  const sync_pb::Offer& offer = specifics.offer();
  const bool has_valid_issuer_domains =
      !offer.issuer_domains().empty() &&
      std::ranges::all_of(offer.issuer_domains(),
                          [](const std::string& domain) {
                            return !domain.empty() && GURL(domain).is_valid();
                          });
  // Matches `AutofillOfferData::IsActive()`. This also rejects a missing or
  // non-positive expiration time.
  const bool is_active =
      base::Time::UnixEpoch() +
          base::Microseconds(offer.expiration_time_unix_epoch_micros()) >
      base::Time::Now();
  return !specifics.id().empty() && !offer.offer_code().empty() &&
         !offer.offer_short_title().empty() && !offer.issuer_name().empty() &&
         is_active &&
         IsValidWalletManagementUrl(GURL(specifics.pass_view_url())) &&
         has_valid_issuer_domains;
}

// Tests whether the `EntityInstance` represented by the `specifics` meets the
// AutofillAi import constraints and has an empty or valid management URL.
bool AreAutofillAiSpecificsValid(
    const sync_pb::AutofillValuableSpecifics& specifics) {
  std::optional<EntityInstance> entity =
      CreateEntityInstanceFromSpecifics(specifics);
  if (!entity) {
    return false;
  }
  const bool meets_import_constraints = AttributesMeetImportConstraints(
      entity->type(), DenseSet(entity->attributes(), &AttributeInstance::type));
  base::UmaHistogramBoolean(
      base::StrCat({"Autofill.Ai.ImportConstraintsMet.WalletSync.",
                    EntityTypeToMetricsString(entity->type())}),
      meets_import_constraints);
  const bool has_valid_management_url = HasEmptyOrValidManagementUrl(
      specifics, EntityTypeToMetricsString(entity->type()));
  return meets_import_constraints && has_valid_management_url;
}

bool IsSyncWalletFlightReservationsEnabled() {
  return base::FeatureList::IsEnabled(syncer::kSyncWalletFlightReservations);
}

bool IsSyncWalletVehicleRegistrationsEnabled() {
  return base::FeatureList::IsEnabled(syncer::kSyncWalletVehicleRegistrations);
}

bool IsSyncAutofillValuableMetadataEnabled() {
  return base::FeatureList::IsEnabled(syncer::kSyncAutofillValuableMetadata);
}

bool IsSyncLoyaltyCardValuableMetadataEnabled() {
  return IsSyncAutofillValuableMetadataEnabled() &&
         base::FeatureList::IsEnabled(syncer::kSyncLoyaltyCardMetadata);
}

bool IsSyncWalletPrivatePassesEnabled() {
  return base::FeatureList::IsEnabled(features::kAutofillAiWalletPrivatePasses);
}

bool IsSyncWalletShoppingEnabled() {
  return base::FeatureList::IsEnabled(features::kAutofillAiWalletShopping);
}

bool IsWalletDisclosureNoticePublicPassEnabled() {
  return base::FeatureList::IsEnabled(
      features::kAutofillEnableWalletDisclosureNoticePublicPass);
}

std::optional<std::string> GetLegalMessageToken(
    const EntityTable& entity_table,
    const EntityInstance::EntityId& guid) {
  if (!IsWalletDisclosureNoticePublicPassEnabled()) {
    return std::nullopt;
  }
  return entity_table.GetLegalMessageToken(guid);
}

bool IsSyncWalletDirectOffersEnabled(
    const base::i18n::LanguageTag& app_locale) {
  if (!base::FeatureList::IsEnabled(
          features::kAutofillEnableWalletDirectOffers)) {
    return false;
  }
  if (base::FeatureList::IsEnabled(
          features::
              kAutofillDisableWalletDirectOffersLocaleCountryCheckForTesting)) {
    return true;
  }
  return app_locale == base::i18n::GetKnownLanguageTag("en-US") ||
         app_locale == base::i18n::GetKnownLanguageTag("en-CA") ||
         app_locale == base::i18n::GetKnownLanguageTag("en-GB");
}

// Returns if the entity `change` should be uploaded to AUTOFILL_VALUABLE.
bool ShouldUploadEntityChange(const EntityInstanceChange& change) {
  // AUTOFILL_VALUABLE is only used to sync kServerWallet entities.
  if (change.data_model().record_type() !=
      EntityInstance::RecordType::kServerWallet) {
    return false;
  }
  switch (change.data_model().type().name()) {
    // Vehicle info is read and written through AUTOFILL_VALUABLE.
    case EntityTypeName::kVehicle:
      return true;
    // Flights and shopping types are read-only (except for metadata sync).
    case EntityTypeName::kFlightReservation:
    case EntityTypeName::kOrder:
    case EntityTypeName::kShipment:
    // AUTOFILL_VALUABLE is read-only for private passes. Saves go directly
    // through the Wallet API.
    case EntityTypeName::kPassport:
    case EntityTypeName::kDriversLicense:
    case EntityTypeName::kNationalIdCard:
    case EntityTypeName::kKnownTravelerNumber:
    case EntityTypeName::kRedressNumber:
      return false;
  }
  NOTREACHED();
}

// Creates an `EntityInstance` from `specifics` and loads its metadata from
// `entity_table` if it exists. Server entities do not come with metadata
// attached. Therefore, we update the entity's metadata with the client's
// existing metadata. This prevents the client from removing entity-related
// metadata when replacing an old entity instance with a new one during
// `EntityTable::AddOrUpdateEntityInstance`.
std::optional<EntityInstance> CreateEntityInstanceFromSpecificsAndLoadMetadata(
    const sync_pb::AutofillValuableSpecifics& specifics,
    const EntityTable& entity_table) {
  if (std::optional<EntityInstance> entity =
          CreateEntityInstanceFromSpecifics(specifics)) {
    if (std::optional<EntityInstance::EntityMetadata> metadata =
            entity_table.GetEntityMetadata(entity->guid())) {
      entity->set_metadata(std::move(*metadata));
    }
    return entity;
  }

  return std::nullopt;
}

bool IsPassTypeEnabled(EntityTypeName entity_name) {
  switch (entity_name) {
    case EntityTypeName::kVehicle:
      return IsSyncWalletVehicleRegistrationsEnabled();
    case EntityTypeName::kFlightReservation:
      return IsSyncWalletFlightReservationsEnabled();
    case EntityTypeName::kPassport:
    case EntityTypeName::kDriversLicense:
    case EntityTypeName::kNationalIdCard:
    case EntityTypeName::kKnownTravelerNumber:
    case EntityTypeName::kRedressNumber:
      return IsSyncWalletPrivatePassesEnabled();
    case EntityTypeName::kOrder:
    case EntityTypeName::kShipment:
      return IsSyncWalletShoppingEnabled();
  }
}

// Creates a `LoyaltyCard` from `specifics` and loads its metadata from
// `valuables_table` if it exists. Server entities do not come with metadata
// attached. Therefore, we update the loyalty card's metadata with the client's
// existing metadata. This prevents the client from removing the related
// metadata when replacing an old loyalty card with a new one during
// `ValuablesTable::AddOrUpdateLoyaltyCard`.
LoyaltyCard CreateLoyaltyCardFromSpecificsAndLoadMetadata(
    const sync_pb::AutofillValuableSpecifics& specifics,
    const ValuablesTable& valuables_table) {
  LoyaltyCard loyalty_card = CreateAutofillLoyaltyCardFromSpecifics(specifics);
  if (std::optional<ValuableMetadata> metadata =
          valuables_table.GetValuableMetadata(loyalty_card.id())) {
    loyalty_card.set_metadata(std::move(*metadata));
  }
  return loyalty_card;
}

}  // namespace

ValuableSyncBridge::ValuableSyncBridge(
    std::unique_ptr<syncer::DataTypeLocalChangeProcessor> change_processor,
    const base::i18n::LanguageTag& app_locale,
    AutofillWebDataBackend* backend)
    : DataTypeSyncBridge(std::move(change_processor)),
      app_locale_(app_locale),
      web_data_backend_(backend) {
  if (!web_data_backend_ || !web_data_backend_->GetDatabase() ||
      !GetValuablesTable() || !GetEntityTable() ||
      !GetPaymentsAutofillTable()) {
    DataTypeSyncBridge::change_processor()->ReportError(
        {FROM_HERE,
         syncer::ModelError::Type::kAutofillValuableFailedToLoadDatabase});
    return;
  }

  if (IsSyncWalletFlightReservationsEnabled() ||
      IsSyncWalletVehicleRegistrationsEnabled()) {
    scoped_observation_.Observe(web_data_backend_.get());
  }

  LoadMetadata();
}

ValuableSyncBridge::~ValuableSyncBridge() = default;

// static
void ValuableSyncBridge::CreateForWebDataServiceAndBackend(
    const base::i18n::LanguageTag& app_locale,
    AutofillWebDataBackend* web_data_backend,
    AutofillWebDataService* web_data_service) {
  web_data_service->GetDBUserData().SetUserData(
      &kAutofillValuableSyncBridgeUserDataKey,
      std::make_unique<ValuableSyncBridge>(
          std::make_unique<syncer::ClientTagBasedDataTypeProcessor>(
              syncer::AUTOFILL_VALUABLE,
              /*dump_stack=*/base::DoNothing()),
          app_locale, web_data_backend));
}

// static
syncer::DataTypeSyncBridge* ValuableSyncBridge::FromWebDataService(
    AutofillWebDataService* web_data_service) {
  return static_cast<ValuableSyncBridge*>(
      web_data_service->GetDBUserData().GetUserData(
          &kAutofillValuableSyncBridgeUserDataKey));
}

bool ValuableSyncBridge::SupportsIncrementalUpdates() const {
  // To allow write requests for sync types that are always fully downloaded,
  // the client must be able to process incremental updates locally, despite the
  // server not supporting them.
  return IsSyncWalletFlightReservationsEnabled() ||
         IsSyncWalletVehicleRegistrationsEnabled();
}

AutofillSyncMetadataTable* ValuableSyncBridge::GetSyncMetadataStore() {
  return AutofillSyncMetadataTable::FromWebDatabase(
      web_data_backend_->GetDatabase());
}

std::unique_ptr<syncer::MetadataChangeList>
ValuableSyncBridge::CreateMetadataChangeList() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return std::make_unique<syncer::SyncMetadataStoreChangeList>(
      GetSyncMetadataStore(), syncer::AUTOFILL_VALUABLE,
      base::BindRepeating(&syncer::DataTypeLocalChangeProcessor::ReportError,
                          change_processor()->GetWeakPtr()));
}

ValuableDatabaseOperationResult ValuableSyncBridge::HandleDeleteRequest(
    const std::string& storage_key) {
  if (std::optional<LoyaltyCard> loyalty_card =
          GetValuablesTable()->GetLoyaltyCardById(ValuableId(storage_key))) {
    // Requesting the associated metadata before the loyalty card is removed.
    std::optional<ValuableMetadata> metadata =
        GetValuablesTable()->GetValuableMetadata(loyalty_card->id());
    if (!GetValuablesTable()->RemoveLoyaltyCard(loyalty_card->id())) {
      return ValuableDatabaseOperationResult::kDatabaseError;
    }

    // Server entities can not be removed directly by the user in the client.
    // They are only removed via a ACTION_DELETE directive received through the
    // valuables bridge. When the bridge removes a loyalty card and its
    // associated metadata directly from the local table, server metadata
    // observers (e.g. ValuableMetadataSyncBridge) must be manually notified of
    // the deletion so it can be committed to the server.
    if (IsSyncLoyaltyCardValuableMetadataEnabled() && metadata) {
      web_data_backend_->NotifyOnValuableMetadataChanged(
          ValuableMetadataChange(ValuableMetadataChange::REMOVE,
                                 loyalty_card->id(), std::move(*metadata)));
    }
    return ValuableDatabaseOperationResult::kDataChanged;
  }

  if (IsSyncWalletFlightReservationsEnabled() ||
      IsSyncWalletVehicleRegistrationsEnabled() ||
      IsSyncWalletPrivatePassesEnabled() || IsSyncWalletShoppingEnabled()) {
    EntityInstance::EntityId entity_id(storage_key);
    if (GetEntityTable()->EntityInstanceExists(entity_id)) {
      // Requesting the associated metadata before the entity removed.
      std::optional<EntityInstance::EntityMetadata> metadata =
          GetEntityTable()->GetEntityMetadata(entity_id);
      if (!GetEntityTable()->RemoveEntityInstance(entity_id)) {
        return ValuableDatabaseOperationResult::kDatabaseError;
      }

      // Server entities can not be removed directly by the user in the client.
      // They are only removed via a ACTION_DELETE directive received through
      // the valuables bridge. When the bridge removes an entity instance and
      // its associated metadata directly from the local table, server metadata
      // observers (e.g. ValuableMetadataSyncBridge) must be manually notified
      // of the deletion so it can be committed to the server.
      if (IsSyncAutofillValuableMetadataEnabled() && metadata) {
        web_data_backend_->NotifyOnServerEntityMetadataChanged(
            EntityInstanceMetadataChange(EntityInstanceMetadataChange::REMOVE,
                                         entity_id, std::move(*metadata)));
      }
      return ValuableDatabaseOperationResult::kDataChanged;
    }
  }

  if (IsSyncWalletDirectOffersEnabled(app_locale_)) {
    PaymentsAutofillTable* payments_table = GetPaymentsAutofillTable();
    if (payments_table->AutofillOfferExists(storage_key)) {
      if (!payments_table->RemoveAutofillOffer(storage_key)) {
        return ValuableDatabaseOperationResult::kDatabaseError;
      }
      return ValuableDatabaseOperationResult::kDataChanged;
    }
  }

  return ValuableDatabaseOperationResult::kNoChange;
}

std::optional<syncer::ModelError> ValuableSyncBridge::MergeFullSyncData(
    std::unique_ptr<syncer::MetadataChangeList> metadata_change_list,
    syncer::EntityChangeList entity_data) {
  return SetSyncData(entity_data);
}

std::optional<syncer::ModelError>
ValuableSyncBridge::ApplyIncrementalSyncChanges(
    std::unique_ptr<syncer::MetadataChangeList> metadata_change_list,
    syncer::EntityChangeList entity_changes) {
  // Although the `AUTOFILL_VALUABLE` type does not support incremental update
  // on the server, it has been implemented as a workaround to
  // crbug.com/40668179.
  if (!SupportsIncrementalUpdates()) {
    CHECK(entity_changes.empty())
        << "Received an unsupported incremental update.";
    return std::nullopt;
  }

  std::unique_ptr<sql::Transaction> transaction =
      web_data_backend_->GetDatabase()->AcquireTransaction();
  ValuableDatabaseOperationResult db_operation_result =
      ValuableDatabaseOperationResult::kNoChange;

  for (const std::unique_ptr<syncer::EntityChange>& change : entity_changes) {
    const syncer::EntityData& entity_data = change->data();

    switch (change->type()) {
      case syncer::EntityChange::ACTION_ADD:
      case syncer::EntityChange::ACTION_UPDATE: {
        const sync_pb::AutofillValuableSpecifics& specifics =
            entity_data.specifics.autofill_valuable();
        switch (specifics.valuable_data_case()) {
          case sync_pb::AutofillValuableSpecifics::kLoyaltyCard: {
            if (IsLoyaltyCardSyncEnabled()) {
              const LoyaltyCard loyalty_card =
                  CreateLoyaltyCardFromSpecificsAndLoadMetadata(
                      specifics, *GetValuablesTable());
              if (!GetValuablesTable()->AddOrUpdateLoyaltyCard(loyalty_card)) {
                db_operation_result =
                    ValuableDatabaseOperationResult::kDatabaseError;
                break;
              }
            }
            break;
          }
          case sync_pb::AutofillValuableSpecifics::kVehicleRegistration:
          case sync_pb::AutofillValuableSpecifics::kFlightReservation:
          case sync_pb::AutofillValuableSpecifics::kPassport:
          case sync_pb::AutofillValuableSpecifics::kDriverLicense:
          case sync_pb::AutofillValuableSpecifics::kNationalIdCard:
          case sync_pb::AutofillValuableSpecifics::kRedressNumber:
          case sync_pb::AutofillValuableSpecifics::kKnownTravelerNumber:
          case sync_pb::AutofillValuableSpecifics::kOrder:
          case sync_pb::AutofillValuableSpecifics::kShipment:
            if (std::optional<EntityInstance> entity =
                    CreateEntityInstanceFromSpecificsAndLoadMetadata(
                        specifics, *GetEntityTable())) {
              if (!GetEntityTable()->AddOrUpdateEntityInstance(
                      *entity, /*legal_message_token=*/"")) {
                db_operation_result =
                    ValuableDatabaseOperationResult::kDatabaseError;
              }
            }
            break;
          case sync_pb::AutofillValuableSpecifics::kOffer: {
            if (!GetPaymentsAutofillTable()->AddOrUpdateAutofillOffer(
                    CreateOfferDataFromValuableSpecifics(specifics))) {
              db_operation_result =
                  ValuableDatabaseOperationResult::kDatabaseError;
            }
            break;
          }
          // Event ticket and transit pass are not supported by Chrome.
          case sync_pb::AutofillValuableSpecifics::kEventTicket:
          case sync_pb::AutofillValuableSpecifics::kTransitPass:
          // Ignore new entry types that the client doesn't know about.
          case sync_pb::AutofillValuableSpecifics::VALUABLE_DATA_NOT_SET:
            break;
        }
        break;
      }
      case syncer::EntityChange::ACTION_DELETE:
        if (HandleDeleteRequest(change->storage_key()) ==
            ValuableDatabaseOperationResult::kDatabaseError) {
          db_operation_result = ValuableDatabaseOperationResult::kDatabaseError;
        }
        break;
    }
  }

  // When Sync finishes uploading local changes to the server
  // (`ClientTagBasedDataTypeProcessor::OnCommitCompleted`), it marks those
  // entities as synced and calls `ApplyIncrementalSyncChanges()` with an empty
  // `entity_changes` list. Clear any non-empty `legal_message_token` whose
  // entity is no longer unsynced so the single-use creation token is not
  // retained after commit.
  if (IsWalletDisclosureNoticePublicPassEnabled()) {
    std::vector<EntityInstance::EntityId> guids_to_clear =
        GetEntityTable()->GetEntityGuidsWithLegalMessageToken();
    std::erase_if(guids_to_clear, [this](const EntityInstance::EntityId& guid) {
      return change_processor()->IsEntityUnsynced(guid.value());
    });
    if (!GetEntityTable()->ClearLegalMessageTokens(guids_to_clear)) {
      db_operation_result = ValuableDatabaseOperationResult::kDatabaseError;
    }
  }

  if (db_operation_result == ValuableDatabaseOperationResult::kDatabaseError) {
    return syncer::ModelError(
        FROM_HERE,
        syncer::ModelError::Type::kAutofillValuableFailedToWriteToDatabase);
  }

  web_data_backend_->CommitChanges();
  if (transaction && !transaction->Commit()) {
    return syncer::ModelError(
        FROM_HERE,
        syncer::ModelError::Type::kAutofillValuableFailedToWriteToDatabase);
  }

  if (!entity_changes.empty()) {
    web_data_backend_->NotifyOnAutofillChangedBySync(syncer::AUTOFILL_VALUABLE);
  }

  return std::nullopt;
}

std::unique_ptr<syncer::MutableDataBatch> ValuableSyncBridge::GetData() {
  auto batch = std::make_unique<syncer::MutableDataBatch>();
  if (IsLoyaltyCardSyncEnabled()) {
    for (const LoyaltyCard& card : GetValuablesTable()->GetLoyaltyCards()) {
      const std::string& id = card.id().value();
      batch->Put(id, CreateEntityDataFromLoyaltyCard(
                         card, GetPossiblyTrimmedValuableSpecifics(id)));
    }
  }

  for (const EntityInstance& instance : GetEntityTable()->GetEntityInstances(
           EntityInstance::RecordType::kServerWallet)) {
    if (IsPassTypeEnabled(instance.type().name())) {
      const std::string& id = instance.guid().value();
      batch->Put(id, CreateEntityDataFromEntityInstance(
                         instance, GetPossiblyTrimmedValuableSpecifics(id),
                         /*legal_message_token=*/{}));
    }
  }

  if (IsSyncWalletDirectOffersEnabled(app_locale_)) {
    std::vector<std::unique_ptr<AutofillOfferData>> offers;
    GetPaymentsAutofillTable()->GetAutofillOffers(&offers);
    for (const std::unique_ptr<AutofillOfferData>& offer : offers) {
      const std::string& id = offer->offer_id();
      batch->Put(id, CreateEntityDataFromOfferData(
                         *offer, GetPossiblyTrimmedValuableSpecifics(id)));
    }
  }
  return batch;
}

const sync_pb::AutofillValuableSpecifics&
ValuableSyncBridge::GetPossiblyTrimmedValuableSpecifics(
    std::string_view storage_key) {
  return change_processor()
      ->GetPossiblyTrimmedRemoteSpecifics(std::string(storage_key))
      .autofill_valuable();
}

std::unique_ptr<syncer::DataBatch> ValuableSyncBridge::GetDataForCommit(
    StorageKeyList storage_keys) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto batch = std::make_unique<syncer::MutableDataBatch>();
  absl::flat_hash_set<std::string> keys_set(std::from_range, storage_keys);
  std::unique_ptr<syncer::DataBatch> all_data = GetData();
  while (all_data->HasNext()) {
    syncer::KeyAndData item = all_data->Next();
    if (keys_set.contains(item.first)) {
      if (std::optional<std::string> legal_message_token = GetLegalMessageToken(
              *GetEntityTable(), EntityInstance::EntityId(item.first))) {
        item.second->specifics.mutable_autofill_valuable()
            ->set_legal_message_token(std::move(*legal_message_token));
      }
      batch->Put(item.first, std::move(item.second));
    }
  }
  return batch;
}

std::unique_ptr<syncer::DataBatch>
ValuableSyncBridge::GetAllDataForDebugging() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return GetData();
}

bool ValuableSyncBridge::IsEntityDataValid(
    const syncer::EntityData& entity_data) const {
  DCHECK(entity_data.specifics.has_autofill_valuable());
  const sync_pb::AutofillValuableSpecifics& autofill_valuable =
      entity_data.specifics.autofill_valuable();

  // Valuables must contain a non-empty id.
  if (autofill_valuable.id().empty()) {
    return false;
  }

  switch (autofill_valuable.valuable_data_case()) {
    case sync_pb::AutofillValuableSpecifics::kLoyaltyCard:
      return IsLoyaltyCardSyncEnabled() &&
             AreAutofillLoyaltyCardSpecificsValid(autofill_valuable);
    case sync_pb::AutofillValuableSpecifics::kFlightReservation:
      return IsSyncWalletFlightReservationsEnabled() &&
             AreAutofillAiSpecificsValid(autofill_valuable);
    case sync_pb::AutofillValuableSpecifics::kVehicleRegistration:
      return IsSyncWalletVehicleRegistrationsEnabled() &&
             AreAutofillAiSpecificsValid(autofill_valuable);
    case sync_pb::AutofillValuableSpecifics::kPassport:
    case sync_pb::AutofillValuableSpecifics::kDriverLicense:
    case sync_pb::AutofillValuableSpecifics::kNationalIdCard:
    case sync_pb::AutofillValuableSpecifics::kRedressNumber:
    case sync_pb::AutofillValuableSpecifics::kKnownTravelerNumber:
      return IsSyncWalletPrivatePassesEnabled() &&
             AreAutofillAiSpecificsValid(autofill_valuable);
    case sync_pb::AutofillValuableSpecifics::kOrder:
    case sync_pb::AutofillValuableSpecifics::kShipment:
      return IsSyncWalletShoppingEnabled() &&
             AreAutofillAiSpecificsValid(autofill_valuable);
    case sync_pb::AutofillValuableSpecifics::kOffer:
      return IsSyncWalletDirectOffersEnabled(app_locale_) &&
             AreAutofillOfferSpecificsValid(autofill_valuable);
    case sync_pb::AutofillValuableSpecifics::kEventTicket:
    case sync_pb::AutofillValuableSpecifics::kTransitPass:
    // Ignore new entry types that the client doesn't know about.
    case sync_pb::AutofillValuableSpecifics::VALUABLE_DATA_NOT_SET:
      return false;
  }
}

std::string ValuableSyncBridge::GetClientTag(
    const syncer::EntityData& entity_data) const {
  return GetStorageKey(entity_data);
}

std::string ValuableSyncBridge::GetStorageKey(
    const syncer::EntityData& entity_data) const {
  DCHECK(IsEntityDataValid(entity_data));
  return entity_data.specifics.autofill_valuable().id();
}

void ValuableSyncBridge::ApplyDisableSyncChanges(
    std::unique_ptr<syncer::MetadataChangeList> delete_metadata_change_list) {
  SetSyncData(syncer::EntityChangeList());
}

sync_pb::EntitySpecifics
ValuableSyncBridge::TrimAllSupportedFieldsFromRemoteSpecifics(
    const sync_pb::EntitySpecifics& entity_specifics) const {
  sync_pb::AutofillValuableSpecifics trimmed_autofill_valuable_specifics =
      TrimAutofillValuableSpecificsDataForCaching(
          entity_specifics.autofill_valuable());

  // If all fields are cleared from the valuable specifics, return a fresh
  // EntitySpecifics to avoid caching a few residual bytes.
  if (trimmed_autofill_valuable_specifics.ByteSizeLong() == 0u) {
    return sync_pb::EntitySpecifics();
  }

  sync_pb::EntitySpecifics trimmed_entity_specifics;
  *trimmed_entity_specifics.mutable_autofill_valuable() =
      std::move(trimmed_autofill_valuable_specifics);

  return trimmed_entity_specifics;
}

// TODO(crbug.com/40253286): Consider moving this logic to processor.
bool ValuableSyncBridge::SyncMetadataCacheContainsSupportedFields(
    const syncer::EntityMetadataMap& metadata_map) const {
  for (const auto& metadata_entry : metadata_map) {
    // Serialize the cached specifics and parse them back to a proto. Any fields
    // that were cached as unknown and are known in the current browser version
    // should be parsed correctly.
    std::string serialized_specifics;
    metadata_entry.second->possibly_trimmed_base_specifics().SerializeToString(
        &serialized_specifics);
    sync_pb::EntitySpecifics parsed_specifics;
    parsed_specifics.ParseFromString(serialized_specifics);

    // If `parsed_specifics` contain any supported fields, they would be cleared
    // by the trimming function.
    if (parsed_specifics.ByteSizeLong() !=
        TrimAllSupportedFieldsFromRemoteSpecifics(parsed_specifics)
            .ByteSizeLong()) {
      return true;
    }
  }

  return false;
}

void ValuableSyncBridge::LoadMetadata() {
  auto batch = std::make_unique<syncer::MetadataBatch>();
  if (!GetSyncMetadataStore()->GetAllSyncMetadata(syncer::AUTOFILL_VALUABLE,
                                                  batch.get())) {
    change_processor()->ReportError(
        {FROM_HERE,
         syncer::ModelError::Type::kAutofillValuableFailedToLoadMetadata});
    return;
  } else if (SyncMetadataCacheContainsSupportedFields(
                 batch->GetAllMetadata())) {
    // Caching entity specifics is meant to preserve fields not supported in a
    // given browser version during commits to the server. If the cache
    // contains supported fields, this means that the browser was updated and
    // we should force the initial sync flow to propagate the cached data into
    // the local model.
    GetSyncMetadataStore()->DeleteAllSyncMetadata(
        syncer::DataType::AUTOFILL_VALUABLE);

    batch = std::make_unique<syncer::MetadataBatch>();
  }
  change_processor()->ModelReadyToSync(std::move(batch));
}

ValuableDatabaseOperationResult ValuableSyncBridge::SetLoyaltyCards(
    std::vector<LoyaltyCard> loyalty_cards) {
  const bool valuables_data_changed = AreAnyItemsDifferent(
      GetValuablesTable()->GetLoyaltyCards(), loyalty_cards);

  if (!valuables_data_changed) {
    return ValuableDatabaseOperationResult::kNoChange;
  }

  if (!GetValuablesTable()->SetLoyaltyCards(std::move(loyalty_cards))) {
    return ValuableDatabaseOperationResult::kDatabaseError;
  }

  return ValuableDatabaseOperationResult::kDataChanged;
}

ValuableDatabaseOperationResult ValuableSyncBridge::SetEntities(
    std::vector<EntityInstance> entities) {
  EntityTable* entity_table = GetEntityTable();
  // No updates are necessary if both the local and the server list of entities
  // are empty.
  if (entities.empty() &&
      entity_table
          ->GetEntityInstances(EntityInstance::RecordType::kServerWallet)
          .empty()) {
    return ValuableDatabaseOperationResult::kNoChange;
  }
  bool success = entity_table->DeleteEntityInstances(
      EntityInstance::RecordType::kServerWallet);

  for (const EntityInstance& entity : entities) {
    success &= entity_table->AddOrUpdateEntityInstance(
        entity, /*legal_message_token=*/"");
  }

  return success ? ValuableDatabaseOperationResult::kDataChanged
                 : ValuableDatabaseOperationResult::kDatabaseError;
}

ValuableDatabaseOperationResult ValuableSyncBridge::SetWalletDirectOffers(
    std::vector<AutofillOfferData> wallet_direct_offers) {
  PaymentsAutofillTable* table = GetPaymentsAutofillTable();

  std::vector<std::unique_ptr<AutofillOfferData>> existing_offers;
  table->GetAutofillOffers(&existing_offers);

  if (!AreAnyItemsDifferent(
          existing_offers, wallet_direct_offers,
          [](const AutofillOfferData& a, const AutofillOfferData& b) {
            return a.Compare(b) < 0;
          },
          [](const std::unique_ptr<AutofillOfferData>& offer)
              -> const AutofillOfferData& { return *offer; })) {
    return ValuableDatabaseOperationResult::kNoChange;
  }

  table->SetAutofillOffers(wallet_direct_offers);
  return ValuableDatabaseOperationResult::kDataChanged;
}

std::optional<syncer::ModelError> ValuableSyncBridge::SetSyncData(
    const syncer::EntityChangeList& entity_data) {
  std::unique_ptr<sql::Transaction> transaction =
      web_data_backend_->GetDatabase()->AcquireTransaction();

  std::vector<LoyaltyCard> loyalty_cards;
  std::vector<EntityInstance> entities;
  std::vector<AutofillOfferData> wallet_direct_offers;
  for (const std::unique_ptr<syncer::EntityChange>& change : entity_data) {
    switch (change->type()) {
      case syncer::EntityChange::ACTION_ADD: {
        DCHECK(change->data().specifics.has_autofill_valuable());
        // Deserialize the AutofillValuableSpecifics and add them in the DB.
        const sync_pb::AutofillValuableSpecifics& autofill_valuable =
            change->data().specifics.autofill_valuable();
        switch (autofill_valuable.valuable_data_case()) {
          case sync_pb::AutofillValuableSpecifics::kLoyaltyCard: {
            if (IsLoyaltyCardSyncEnabled()) {
              loyalty_cards.push_back(
                  CreateLoyaltyCardFromSpecificsAndLoadMetadata(
                      autofill_valuable, *GetValuablesTable()));
            }
            break;
          }
          case sync_pb::AutofillValuableSpecifics::kFlightReservation:
          case sync_pb::AutofillValuableSpecifics::kVehicleRegistration:
          case sync_pb::AutofillValuableSpecifics::kPassport:
          case sync_pb::AutofillValuableSpecifics::kDriverLicense:
          case sync_pb::AutofillValuableSpecifics::kNationalIdCard:
          case sync_pb::AutofillValuableSpecifics::kRedressNumber:
          case sync_pb::AutofillValuableSpecifics::kKnownTravelerNumber:
          case sync_pb::AutofillValuableSpecifics::kOrder:
          case sync_pb::AutofillValuableSpecifics::kShipment:
            if (std::optional<EntityInstance> entity =
                    CreateEntityInstanceFromSpecificsAndLoadMetadata(
                        autofill_valuable, *GetEntityTable())) {
              entities.push_back(std::move(*entity));
            }
            break;
          case sync_pb::AutofillValuableSpecifics::kOffer: {
            wallet_direct_offers.push_back(
                CreateOfferDataFromValuableSpecifics(autofill_valuable));
            break;
          }
          // Event ticket and transit pass are not supported by Chrome.
          case sync_pb::AutofillValuableSpecifics::kEventTicket:
          case sync_pb::AutofillValuableSpecifics::kTransitPass:
          // Ignore new entry types that the client doesn't know about.
          case sync_pb::AutofillValuableSpecifics::VALUABLE_DATA_NOT_SET:
            break;
        }

        break;
      }
      case syncer::EntityChange::ACTION_DELETE:
      case syncer::EntityChange::ACTION_UPDATE: {
        // Valuables sync does not support incremental updates server side.
        return syncer::ModelError(
            FROM_HERE,
            syncer::ModelError::Type::kAutofillValuableUnsupportedActionType);
      }
    }
  }

  const ValuableDatabaseOperationResult set_loyalty_cards_result =
      SetLoyaltyCards(std::move(loyalty_cards));
  const ValuableDatabaseOperationResult set_entities_result =
      SetEntities(std::move(entities));
  const ValuableDatabaseOperationResult set_wallet_direct_offers_result =
      SetWalletDirectOffers(std::move(wallet_direct_offers));

  const bool set_valuables_error =
      set_loyalty_cards_result ==
          ValuableDatabaseOperationResult::kDatabaseError ||
      set_entities_result == ValuableDatabaseOperationResult::kDatabaseError ||
      set_wallet_direct_offers_result ==
          ValuableDatabaseOperationResult::kDatabaseError;

  if (set_valuables_error) {
    return syncer::ModelError(
        FROM_HERE,
        syncer::ModelError::Type::kAutofillValuableFailedToWriteToDatabase);
  }

  // Commits changes through CommitChanges(...) or through the scoped
  // sql::Transaction `transaction` depending on the
  // 'SqlScopedTransactionWebDatabase' Finch experiment.
  web_data_backend_->CommitChanges();
  if (transaction) {
    transaction->Commit();
  }

  const bool valuables_data_changed =
      set_loyalty_cards_result ==
          ValuableDatabaseOperationResult::kDataChanged ||
      set_entities_result == ValuableDatabaseOperationResult::kDataChanged ||
      set_wallet_direct_offers_result ==
          ValuableDatabaseOperationResult::kDataChanged;

  if (valuables_data_changed) {
    web_data_backend_->NotifyOnAutofillChangedBySync(syncer::AUTOFILL_VALUABLE);
  }
  return std::nullopt;
}

void ValuableSyncBridge::EntityInstanceChanged(
    const EntityInstanceChange& change,
    std::optional<std::string_view> legal_message_token) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!IsSyncWalletFlightReservationsEnabled() &&
      !IsSyncWalletVehicleRegistrationsEnabled()) {
    return;
  }

  if (!ShouldUploadEntityChange(change)) {
    return;
  }

  if (!change_processor()->IsTrackingMetadata()) {
    // TODO(crbug.com/486845921): Don't drop the commit. Consider queuing it and
    // uploading it once sync is available.
    return;
  }

  std::unique_ptr<syncer::MetadataChangeList> metadata_change_list =
      CreateMetadataChangeList();

  switch (change.type()) {
    case EntityInstanceChange::ADD:
      change_processor()->Put(
          *change.key(),
          CreateEntityDataFromEntityInstance(
              change.data_model(),
              GetPossiblyTrimmedValuableSpecifics(*change.key()),
              legal_message_token.value_or("")),
          metadata_change_list.get());
      break;
    case EntityInstanceChange::UPDATE:
      CHECK(!legal_message_token.has_value());
      // If the entity is updated locally before its initial creation commit has
      // synced, preserve the pending creation `legal_message_token` from
      // `EntityTable`. Once synced, `GetLegalMessageToken()` returns
      // `std::nullopt`.
      change_processor()->Put(
          *change.key(),
          CreateEntityDataFromEntityInstance(
              change.data_model(),
              GetPossiblyTrimmedValuableSpecifics(*change.key()),
              GetLegalMessageToken(*GetEntityTable(), change.key())
                  .value_or("")),
          metadata_change_list.get());
      break;
    case EntityInstanceChange::REMOVE:
    case EntityInstanceChange::HIDE_IN_AUTOFILL:
      // Removing valuables is not supported from the client.
      NOTREACHED();
  }
}

ValuablesTable* ValuableSyncBridge::GetValuablesTable() {
  return ValuablesTable::FromWebDatabase(web_data_backend_->GetDatabase());
}

EntityTable* ValuableSyncBridge::GetEntityTable() {
  return EntityTable::FromWebDatabase(web_data_backend_->GetDatabase());
}

PaymentsAutofillTable* ValuableSyncBridge::GetPaymentsAutofillTable() {
  return PaymentsAutofillTable::FromWebDatabase(
      web_data_backend_->GetDatabase());
}

}  // namespace autofill
