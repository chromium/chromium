// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_VARIATIONS_METRICS_H_
#define COMPONENTS_VARIATIONS_METRICS_H_

#include "base/component_export.h"

namespace variations {

// The result of importing a seed during first run.
// Note: UMA histogram enum - don't re-order or remove entries.
enum class FirstRunSeedImportResult {
  kSuccess = 0,
  kFailNoCallback = 1,
  kFailNoFirstRunSeed = 2,
  kFailStoreFailed = 3,
  kFailInvalidResponseDate = 4,
  kSkippedSeedAlreadyStored = 5,
  kMaxValue = kSkippedSeedAlreadyStored
};

// The result of attempting to load a variations seed during startup.
//
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// GENERATED_JAVA_ENUM_PACKAGE: org.chromium.components.variations
// LINT.IfChange(LoadSeedResult)
enum class LoadSeedResult {
  kSuccess = 0,
  kEmpty = 1,
  // kCorrupt = 2,  // Deprecated.
  kInvalidSignature = 3,
  kCorruptBase64 = 4,
  kCorruptProtobuf = 5,
  kCorruptGzip = 6,
  kLoadTimedOut = 7,
  kLoadInterrupted = 8,
  kLoadOtherFailure = 9,
  kExceedsUncompressedSizeLimit = 10,
  kErrorReadingFile = 11,
  kSeedInfoParseToProtoError = 12,
  kZstdContentSizeError = 13,
  kCorruptZstd = 14,
  kFileNotFound = 15,
  kMaxValue = kFileNotFound,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/variations/enums.xml:VariationsSeedLoadResult)

// The result of attempting to store a variations seed received from the server.
//
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(StoreSeedResult)
enum class StoreSeedResult {
  kSuccess = 0,
  // kFailedEmpty = 1,  // Deprecated.
  kFailedParse = 2,
  kFailedSignature = 3,
  kFailedGzip = 4,
  // kDeltaCount = 5,  // Deprecated.
  kFailedDeltaReadSeed = 6,
  kFailedDeltaApply = 7,
  kFailedDeltaStore = 8,
  kFailedUngzip = 9,
  kFailedEmptyGzipContents = 10,
  kFailedUnsupportedSeedFormat = 11,
  // The following are not so much a result of the seed store, but rather
  // counting the types of seeds the SeedStore() function saw. Kept in the same
  // histogram for efficiency and convenience of comparing against the other
  // values.
  kGzipDeltaCount = 12,
  kNonGzipDeltaCount = 13,
  kGzipFullCount = 14,
  kNonGzipFullCount = 15,
  // The uncompressed size of the seed exceeded the limit.
  kUncompressedSizeLimitExceeded = 16,
  kMaxValue = kUncompressedSizeLimitExceeded,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/variations/enums.xml:VariationsSeedStoreResult)

// The result of updating the date associated with an existing stored variations
// seed.
// Note: UMA histogram enum - don't re-order or remove entries.
// LINT.IfChange(UpdateSeedDateResult)
enum class UpdateSeedDateResult {
  kNoOldDate = 0,
  kNewDateIsOlder = 1,
  kSameDay = 2,
  kNewDay = 3,
  // The response did not provide a trusted server date. Takes precedence over
  // kNoOldDate.
  kNoNewDate = 4,
  kMaxValue = kNoNewDate,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/variations/enums.xml:UpdateSeedDateResult)

// The result of verifying a variation seed's signature.
// Note: UMA histogram enum - don't re-order or remove entries.
enum class VerifySignatureResult {
  kMissingSignature = 0,
  kDecodeFailed = 1,
  // kInvalidPublicKey = 2, // no longer used
  kInvalidSeedSignature = 3,
  kValidSignature = 4,
  kLegacyKeyDistrusted = 5,
  kMaxValue = kLegacyKeyDistrusted,
};

// The result of attempting to prepare runtime mutable changes from a new seed.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(VariationsPrepareRuntimeMutableChangesResult)
enum class PrepareRuntimeMutableChangesResult {
  // Reserve the default/uninitialized value. This should not be used.
  kUnknown = 0,
  kSuccess = 1,
  kSimulatedGroupIsNull = 2,
  kSimulatedGroupNotFound = 3,
  // Deprecated: runtime mutability now allows enabling features as well as
  // killswitches, so this will no longer be recorded.
  // kNotStrictKillswitch = 4,
  // Deprecated: both ACTIVATE_ON_STARTUP and ACTIVATE_ON_QUERY are now
  // supported; replaced by kInvalidActivationType.
  // kNotStartsActive = 5,
  kNotPermanentConsistency = 6,
  kAlreadyApplied = 7,
  kNonRuntimeMutableFeature = 8,
  kFeatureOverriddenFromCommandLine = 9,
  kFeaturesNotControlledBySameTrial = 10,
  kControllingTrialHasOtherFeatures = 11,
  kTrialNameCollision = 12,
  kControllingTrialNotFound = 13,
  // Deprecated: preparing the feature state update is now CHECK()ed, so this
  // can no longer be recorded.
  // kPrepareFeatureStateUpdateFailed = 14,
  kRuntimeExperimentHasGoogleWebId = 15,
  kOverriddenTrialHasGoogleWebId = 16,
  // Deprecated: runtime mutability now supports experiment params, so this will
  // no longer be recorded.
  // kRuntimeExperimentHasParams = 17,
  kFeatureBothEnabledAndDisabled = 18,
  kInvalidActivationType = 19,
  kLowAnonymityStudy = 20,
  kControllingTrialIsOverridden = 21,
  kMaxValue = kControllingTrialIsOverridden,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/variations/enums.xml:VariationsPrepareRuntimeMutableChangesResult)

// Describes instance manipulations applied to data.
struct InstanceManipulations {
  const bool gzip_compressed;
  const bool delta_compressed;
};

// Records the result of importing a seed during first run.
COMPONENT_EXPORT(VARIATIONS)
void RecordFirstRunSeedImportResult(FirstRunSeedImportResult result);

// Records the result of attempting to load the latest variations seed on
// startup.
COMPONENT_EXPORT(VARIATIONS) void RecordLoadSeedResult(LoadSeedResult state);

// Records the result of attempting to load the safe variations seed on startup.
COMPONENT_EXPORT(VARIATIONS)
void RecordLoadSafeSeedResult(LoadSeedResult state);

// Records the result of attempting to store a variations seed received from the
// server.
COMPONENT_EXPORT(VARIATIONS) void RecordStoreSeedResult(StoreSeedResult result);

// Records the result of attempting to store a seed as the safe seed.
COMPONENT_EXPORT(VARIATIONS)
void RecordStoreSafeSeedResult(StoreSeedResult result);

// Reports to UMA that the seed format specified by the server is unsupported.
COMPONENT_EXPORT(VARIATIONS) void ReportUnsupportedSeedFormatError();

// Records the instance manipulations a seed was received with.
COMPONENT_EXPORT(VARIATIONS)
void RecordSeedInstanceManipulations(const InstanceManipulations& im);

}  // namespace variations

#endif  // COMPONENTS_VARIATIONS_METRICS_H_
