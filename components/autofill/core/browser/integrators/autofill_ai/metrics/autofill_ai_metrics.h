// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_CORE_BROWSER_INTEGRATORS_AUTOFILL_AI_METRICS_AUTOFILL_AI_METRICS_H_
#define COMPONENTS_AUTOFILL_CORE_BROWSER_INTEGRATORS_AUTOFILL_AI_METRICS_AUTOFILL_AI_METRICS_H_

#include <stddef.h>

#include <string_view>

#include "base/containers/flat_map.h"
#include "base/containers/span.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_instance.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "services/metrics/public/cpp/ukm_source_id.h"

namespace autofill {

class EntityType;
class FormData;

// Funnel events for fetching and displaying the Google Wallet public pass
// legal disclosure notice during the save prompt.
// GENERATED_JAVA_ENUM_PACKAGE: org.chromium.components.autofill.autofill_ai
// LINT.IfChange(AutofillAiWalletNoticeFunnelEvents)
enum class AutofillAiWalletNoticeFunnelEvents {
  kFetchingUpsertDetails = 0,
  kUpsertDetailsFetchSuccess = 1,
  kUpsertDetailsFetchError = 2,
  kLegalMessageShown = 3,
  kLinkClicked = 4,
  kEntitySaved = 5,
  kEntityNotSaved = 6,
  kMaxValue = kEntityNotSaved,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/autofill/enums.xml:AutofillAiWalletNoticeFunnelEvents)

void LogWalletNoticeFunnelEvent(AutofillAiWalletNoticeFunnelEvents event,
                                bool in_settings = false);

// Status of the preloaded upsert details cache when synchronously extracting
// details for an entity addition in settings.
// LINT.IfChange(AutofillAiUpsertDetailsCacheStatus)
enum class AutofillAiUpsertDetailsCacheStatus {
  // A valid cached response was available and consumed.
  kHit = 0,
  // Cache missed because the background preload request was still in flight.
  kMissRequestInFlight = 1,
  // Cache missed and no preload request was in flight (e.g. failed or never
  // started), or the cached response was invalid.
  kMissNoRequestInFlight = 2,
  kMaxValue = kMissNoRequestInFlight,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/autofill/enums.xml:AutofillAiUpsertDetailsCacheStatus)

void LogUpsertDetailsCacheStatus(AutofillAiUpsertDetailsCacheStatus status);

// Logs whether the account capability requiring equally weighted buttons for
// private passes is unknown when checking import permissions.
void LogPrivatePassEquallyWeightedButtonsCapabilityUnknown(
    bool capability_unknown);

void LogLocalEntitiesDeduplicationMetrics(
    const base::flat_map<EntityType, size_t>&
        local_entities_considered_for_deduplication_per_type,
    const base::flat_map<EntityType, size_t>&
        local_entities_deduplicated_per_type);

void LogStoredEntitiesCount(base::span<const EntityInstance> entities);

void LogEntityDeletedFromSettings(EntityType type,
                                  EntityInstance::RecordType record_type);

void LogEntityUpdatedFromSettings(EntityType type,
                                  EntityInstance::RecordType record_type);

void LogEntityAddedFromSettings(EntityType type,
                                EntityInstance::RecordType record_type);

std::string_view EntityTypeToMetricsString(EntityType type);

std::string_view EntityRecordTypeToMetricsString(
    EntityInstance::RecordType record_type);

std::string_view EntityPromptTypeToMetricsString(
    AutofillClient::AutofillAiImportPromptType prompt_type);

// This function encodes the integer value of a `FieldType` and the
// boolean value of `auth_succeeded` into a 14 bit integer.
// The lower 2 bits are used to encode the reauth result and the higher 12
// bits are used to encode the field type. This integer is used to determine
// which bucket of "Autofill.Ai.ReauthToFill.ResultPerFieldType" should be
// emitted.
int GetBucketForAutofillAiReauthResultByFieldType(FieldType field_type,
                                                  bool auth_succeeded);

// LINT.IfChange(AutofillAiUnmaskResult)
enum class AutofillAiUnmaskResult {
  kSuccess = 0,
  kCacheHit = 1,
  kReauthFailed = 2,
  kNetworkError = 3,
  kEmptyResponse = 4,
  kParsingError = 5,
  kDecryptionFailed = 6,
  kMaxValue = kDecryptionFailed,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/autofill/enums.xml:AutofillAiUnmaskResult)

// Logs the outcome of unmasking a sensitive Autofill AI suggestion.
void LogUnmaskResult(EntityInstance::RecordType record_type,
                     AutofillAiUnmaskResult result);

// Logs the result of the reauthentication flow per field type.
void LogReauthToFillResultPerFieldType(const FieldTypeSet& ai_field_types,
                                       bool auth_succeeded);

// Cause for suppressing (or not suppressing) an eligible Autofill AI import
// prompt on form submission.
// LINT.IfChange(AutofillAiPromptSuppressionCause)
enum class AutofillAiPromptSuppressionCause {
  // The prompt was not suppressed and was initiated.
  kNotSuppressed = 0,
  // Suppressed because another Autofill AI prompt was already initiated (or
  // would have been initiated) for this form submission.
  kSuppressedByAutofillAiPrompt = 1,
  // Suppressed because a higher-priority non-Autofill AI prompt (e.g., credit
  // card or IBAN save) was already initiated for this form submission.
  kSuppressedByHigherPriorityPrompt = 2,
  kMaxValue = kSuppressedByHigherPriorityPrompt,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/autofill/enums.xml:AutofillAiPromptSuppressionCause)

// Logs prompt suppression metrics (`Autofill.Ai.PromptSuppression.*` and
// `Autofill.Ai.PromptSuppressionWithCause.*`, including `.AllEntities`) for an
// eligible Autofill AI import prompt candidate.
void LogPromptSuppressionMetrics(
    AutofillClient::AutofillAiImportPromptType prompt_type,
    EntityType entity_type,
    AutofillAiPromptSuppressionCause cause);

// Logs UMA, UKM, and MQLS metrics for the outcome of an entity import prompt.
void LogImportPromptResult(
    AutofillClient& client,
    const FormData& form,
    AutofillClient::AutofillAiImportPromptType prompt_type,
    EntityType entity_type,
    EntityInstance::RecordType record_type,
    AutofillClient::AutofillAiBubbleResult result,
    ukm::SourceId ukm_source_id);

}  // namespace autofill

#endif  // COMPONENTS_AUTOFILL_CORE_BROWSER_INTEGRATORS_AUTOFILL_AI_METRICS_AUTOFILL_AI_METRICS_H_
