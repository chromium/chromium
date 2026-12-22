// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/integrators/autofill_ai/metrics/autofill_ai_metrics.h"

#include <stddef.h>
#include <stdint.h>

#include <array>
#include <string_view>
#include <utility>

#include "base/containers/flat_map.h"
#include "base/containers/span.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_instance.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_type.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_type_names.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/autofill/core/browser/integrators/autofill_ai/metrics/autofill_ai_ukm_logger.h"
#include "components/autofill/core/common/dense_set.h"
#include "services/metrics/public/cpp/ukm_source_id.h"

namespace autofill {
namespace {

constexpr std::string_view
    kNumberOfEntitiesConsideredForDeduplicationHistogramName =
        "Autofill.Ai.Deduplication.NumberOfLocalEntitiesConsidered";

constexpr std::string_view kNumberOfEntitiesDedupedHistogramName =
    "Autofill.Ai.Deduplication.NumberOfLocalEntitiesDeduped";

}  // namespace

void LogWalletNoticeFunnelEvent(AutofillAiWalletNoticeFunnelEvents event,
                                bool in_settings) {
  base::UmaHistogramEnumeration(in_settings
                                    ? "Autofill.Ai.WalletNotice.Settings.Funnel"
                                    : "Autofill.Ai.WalletNotice.Save.Funnel",
                                event);
}

void LogUpsertDetailsCacheStatus(AutofillAiUpsertDetailsCacheStatus status) {
  base::UmaHistogramEnumeration("Autofill.Ai.WalletNotice.Settings.CacheStatus",
                                status);
}

void LogPrivatePassEquallyWeightedButtonsCapabilityUnknown(
    bool capability_unknown) {
  base::UmaHistogramBoolean(
      "Autofill.Ai.Import.CapabilityUnknown.EquallyWeightedButtons",
      capability_unknown);
}

void LogLocalEntitiesDeduplicationMetrics(
    const base::flat_map<EntityType, size_t>&
        local_entities_considered_for_deduplication_per_type,
    const base::flat_map<EntityType, size_t>&
        local_entities_deduplicated_per_type) {
  size_t n_total_entities_considered = 0;
  size_t n_total_entities_removed = 0;

  for (auto const [type, count] :
       local_entities_considered_for_deduplication_per_type) {
    if (count < 2) {
      continue;
    }
    n_total_entities_considered += count;
    base::UmaHistogramCounts100(
        base::StrCat({kNumberOfEntitiesConsideredForDeduplicationHistogramName,
                      ".",
                      {EntityTypeToMetricsString(type)}}),
        count);

    auto it = local_entities_deduplicated_per_type.find(type);
    const size_t n_removed_for_entity =
        (it != local_entities_deduplicated_per_type.end() ? it->second : 0);
    n_total_entities_removed += n_removed_for_entity;

    base::UmaHistogramCounts100(
        base::StrCat({kNumberOfEntitiesDedupedHistogramName, ".",
                      EntityTypeToMetricsString(type)}),
        n_removed_for_entity);
  }

  base::UmaHistogramCounts100(
      base::StrCat({kNumberOfEntitiesConsideredForDeduplicationHistogramName,
                    ".AllEntities"}),
      n_total_entities_considered);
  base::UmaHistogramCounts100(
      base::StrCat({kNumberOfEntitiesDedupedHistogramName, ".AllEntities"}),
      n_total_entities_removed);
}

void LogStoredEntitiesCount(base::span<const EntityInstance> entities) {
  static constexpr std::string_view kHistogramPrefix =
      "Autofill.Ai.StoredEntitiesCount";
  std::array<
      std::array<size_t,
                 std::to_underlying(EntityInstance::RecordType::kMaxValue) + 1>,
      std::to_underlying(EntityTypeName::kMaxValue) + 1>
      counts = {};
  for (const EntityInstance& entity : entities) {
    ++counts[std::to_underlying(entity.type().name())]
            [std::to_underlying(entity.record_type())];
  }

  for (const EntityType entity_type : DenseSet<EntityType>::all()) {
    size_t total_count = 0;
    for (const EntityInstance::RecordType record_type :
         DenseSet<EntityInstance::RecordType>::all()) {
      const size_t count = counts[std::to_underlying(entity_type.name())]
                                 [std::to_underlying(record_type)];
      total_count += count;
      base::UmaHistogramCounts1000(
          base::StrCat({kHistogramPrefix, ".",
                        EntityTypeToMetricsString(entity_type), ".",
                        EntityRecordTypeToMetricsString(record_type)}),
          count);
    }
    base::UmaHistogramCounts1000(
        base::StrCat(
            {kHistogramPrefix, ".", EntityTypeToMetricsString(entity_type)}),
        total_count);
  }
}

void LogEntityDeletedFromSettings(EntityType type,
                                  EntityInstance::RecordType record_type) {
  static constexpr std::string_view kHistogramPrefix =
      "Autofill.Ai.EntityDeletedFromSettings";
  const std::string_view type_string = EntityTypeToMetricsString(type);
  const std::string_view record_type_string =
      EntityRecordTypeToMetricsString(record_type);
  base::UmaHistogramEnumeration(
      base::StrCat(
          {kHistogramPrefix, ".", type_string, ".", record_type_string}),
      type.name());
  base::UmaHistogramEnumeration(
      base::StrCat({kHistogramPrefix, ".", record_type_string}), type.name());
  base::UmaHistogramEnumeration(
      base::StrCat({kHistogramPrefix, ".", type_string}), type.name());
  base::UmaHistogramEnumeration(kHistogramPrefix, type.name());
}

void LogEntityUpdatedFromSettings(EntityType type,
                                  EntityInstance::RecordType record_type) {
  static constexpr std::string_view kHistogramPrefix =
      "Autofill.Ai.EntityUpdatedFromSettings";
  const std::string_view type_string = EntityTypeToMetricsString(type);
  const std::string_view record_type_string =
      EntityRecordTypeToMetricsString(record_type);
  base::UmaHistogramEnumeration(
      base::StrCat(
          {kHistogramPrefix, ".", type_string, ".", record_type_string}),
      type.name());
  base::UmaHistogramEnumeration(
      base::StrCat({kHistogramPrefix, ".", record_type_string}), type.name());
  base::UmaHistogramEnumeration(
      base::StrCat({kHistogramPrefix, ".", type_string}), type.name());
  base::UmaHistogramEnumeration(kHistogramPrefix, type.name());
}

void LogEntityAddedFromSettings(EntityType type,
                                EntityInstance::RecordType record_type) {
  static constexpr std::string_view kHistogramPrefix =
      "Autofill.Ai.EntityAddedFromSettings";
  const std::string_view type_string = EntityTypeToMetricsString(type);
  const std::string_view record_type_string =
      EntityRecordTypeToMetricsString(record_type);
  base::UmaHistogramEnumeration(
      base::StrCat(
          {kHistogramPrefix, ".", type_string, ".", record_type_string}),
      type.name());
  base::UmaHistogramEnumeration(
      base::StrCat({kHistogramPrefix, ".", record_type_string}), type.name());
  base::UmaHistogramEnumeration(
      base::StrCat({kHistogramPrefix, ".", type_string}), type.name());
  base::UmaHistogramEnumeration(kHistogramPrefix, type.name());
}

// LINT.IfChange(EntityTypeToMetricsString)
std::string_view EntityTypeToMetricsString(EntityType type) {
  switch (type.name()) {
    case EntityTypeName::kPassport:
      return "Passport";
    case EntityTypeName::kDriversLicense:
      return "DriversLicense";
    case EntityTypeName::kVehicle:
      return "Vehicle";
    case EntityTypeName::kNationalIdCard:
      return "NationalIdCard";
    case EntityTypeName::kKnownTravelerNumber:
      return "KnownTravelerNumber";
    case EntityTypeName::kRedressNumber:
      return "RedressNumber";
    case EntityTypeName::kFlightReservation:
      return "FlightReservation";
    case EntityTypeName::kOrder:
      return "Order";
    case EntityTypeName::kShipment:
      return "Shipment";
  }
  NOTREACHED();
}
// LINT.ThenChange(//tools/metrics/histograms/metadata/autofill/histograms.xml:Autofill.Ai.EntityType)

// LINT.IfChange(EntityRecordTypeToMetricsString)
std::string_view EntityRecordTypeToMetricsString(
    EntityInstance::RecordType record_type) {
  switch (record_type) {
    case EntityInstance::RecordType::kLocal:
      return "Local";
    case EntityInstance::RecordType::kServerWallet:
      return "ServerWallet";
    case EntityInstance::RecordType::kPersonalContext:
      return "PersonalContext";
  }
  NOTREACHED();
}
// LINT.ThenChange(//tools/metrics/histograms/metadata/autofill/histograms.xml:Autofill.Ai.EntityRecordType)

// LINT.IfChange(EntityPromptTypeToMetricsString)
std::string_view EntityPromptTypeToMetricsString(
    AutofillClient::AutofillAiImportPromptType prompt_type) {
  switch (prompt_type) {
    case AutofillClient::AutofillAiImportPromptType::kSave:
      return "SavePrompt";
    case AutofillClient::AutofillAiImportPromptType::kUpdate:
      return "UpdatePrompt";
    case AutofillClient::AutofillAiImportPromptType::kMigrate:
      return "MigratePrompt";
  }
  NOTREACHED();
}
// LINT.ThenChange(//tools/metrics/histograms/metadata/autofill/histograms.xml:Autofill.Ai.EntityPromptType)

int GetBucketForAutofillAiReauthResultByFieldType(FieldType field_type,
                                                  bool auth_succeeded) {
  static_assert(
      static_cast<int>(FieldType::MAX_VALID_FIELD_TYPE) <= (UINT16_MAX >> 4),
      "Autofill::FieldType value needs more than 12 bits.");

  return (static_cast<int>(field_type) << 2) | (auth_succeeded ? 0 : 1);
}

void LogReauthToFillResultPerFieldType(const FieldTypeSet& ai_field_types,
                                       bool auth_succeeded) {
  for (FieldType field_type : ai_field_types) {
    base::UmaHistogramSparse("Autofill.Ai.ReauthToFill.ResultPerFieldType",
                             GetBucketForAutofillAiReauthResultByFieldType(
                                 field_type, auth_succeeded));
  }
}

void LogUnmaskResult(EntityInstance::RecordType record_type,
                     AutofillAiUnmaskResult result) {
  base::UmaHistogramEnumeration(
      base::StrCat({"Autofill.Ai.Unmask.Result.",
                    EntityRecordTypeToMetricsString(record_type)}),
      result);
}

void LogPromptSuppressionMetrics(
    AutofillClient::AutofillAiImportPromptType prompt_type,
    EntityType entity_type,
    AutofillAiPromptSuppressionCause cause) {
  const std::string_view prompt_str =
      EntityPromptTypeToMetricsString(prompt_type);
  const std::string_view entity_str = EntityTypeToMetricsString(entity_type);

  base::UmaHistogramBoolean(
      base::StrCat(
          {"Autofill.Ai.PromptSuppression.", prompt_str, ".", entity_str}),
      cause != AutofillAiPromptSuppressionCause::kNotSuppressed);
  base::UmaHistogramEnumeration(
      base::StrCat({"Autofill.Ai.PromptSuppressionWithCause.", prompt_str, ".",
                    entity_str}),
      cause);
  base::UmaHistogramEnumeration(
      base::StrCat({"Autofill.Ai.PromptSuppressionWithCause.", prompt_str,
                    ".AllEntities"}),
      cause);
}

void LogImportPromptResult(
    AutofillClient& client,
    const FormData& form,
    AutofillClient::AutofillAiImportPromptType prompt_type,
    EntityType entity_type,
    EntityInstance::RecordType record_type,
    AutofillClient::AutofillAiBubbleResult result,
    ukm::SourceId ukm_source_id) {
  base::UmaHistogramEnumeration(
      base::StrCat({"Autofill.Ai.",
                    EntityPromptTypeToMetricsString(prompt_type), ".",
                    EntityTypeToMetricsString(entity_type), ".",
                    EntityRecordTypeToMetricsString(record_type)}),
      result);
  base::UmaHistogramEnumeration(
      base::StrCat({"Autofill.Ai.",
                    EntityPromptTypeToMetricsString(prompt_type), ".",
                    EntityTypeToMetricsString(entity_type)}),
      result);
  base::UmaHistogramEnumeration(
      base::StrCat({"Autofill.Ai.",
                    EntityPromptTypeToMetricsString(prompt_type),
                    ".AllEntities"}),
      result);
  AutofillAiUkmLogger::LogImportPromptResult(client, form, prompt_type,
                                             entity_type, record_type, result,
                                             ukm_source_id);
}

}  // namespace autofill
