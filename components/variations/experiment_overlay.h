// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_VARIATIONS_EXPERIMENT_OVERLAY_H_
#define COMPONENTS_VARIATIONS_EXPERIMENT_OVERLAY_H_

#include <stddef.h>
#include <stdint.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/component_export.h"
#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/values.h"
#include "base/version_info/channel.h"

namespace variations {

// URL query parameter name for an encoded experiment overlay token.
inline constexpr char kExperimentOverlayQueryParam[] = "experiment_overlay";

// Configuration for a provisioned experiment arm, including its feature
// overrides, trial parameters, variation IDs, and optional layer target.
struct COMPONENT_EXPORT(VARIATIONS) ExperimentOverlayConfig {
  static constexpr int kCurrentPayloadVersion = 1;
  static constexpr size_t kMaxEncodedPayloadBytes = 8 * 1024;
  static constexpr char kDefaultSource[] = "json";
  static constexpr char kKeyVersion[] = "v";
  static constexpr char kKeySource[] = "src";
  static constexpr char kKeyStudyName[] = "s";
  static constexpr char kKeyGroupName[] = "g";
  static constexpr char kKeyEnableFeatures[] = "ef";
  static constexpr char kKeyDisableFeatures[] = "df";
  static constexpr char kKeyParams[] = "p";
  static constexpr char kKeyVariationIds[] = "vid";
  static constexpr char kKeyLayer[] = "l";
  static constexpr char kKeyLayerId[] = "id";
  static constexpr char kKeyLayerMemberId[] = "m";

  struct LayerMemberSpec {
    uint32_t layer_id = 0;
    uint32_t layer_member_id = 0;

    bool operator==(const LayerMemberSpec& other) const = default;
  };

  ExperimentOverlayConfig();
  ~ExperimentOverlayConfig();
  ExperimentOverlayConfig(const ExperimentOverlayConfig&);
  ExperimentOverlayConfig& operator=(const ExperimentOverlayConfig&);
  ExperimentOverlayConfig(ExperimentOverlayConfig&&);
  ExperimentOverlayConfig& operator=(ExperimentOverlayConfig&&);

  bool operator==(const ExperimentOverlayConfig& other) const = default;

  // Returns all feature names referenced by this configuration.
  base::flat_set<std::string> GetAllReferencedFeatures() const;

  // Serializes this configuration into a dictionary.
  base::DictValue ToDict() const;

  // Deserializes `dict` into a validated configuration, or returns
  // `std::nullopt` if `dict` is malformed.
  static std::optional<ExperimentOverlayConfig> FromDict(
      const base::DictValue& dict);

  std::string source;
  std::string study_name;
  std::string group_name;
  std::vector<std::string> enable_features;
  std::vector<std::string> disable_features;
  base::flat_map<std::string, std::string> params;
  std::vector<std::string> variation_ids;
  std::optional<LayerMemberSpec> layer;
};

// Describes a competing flag or study that was suppressed or skipped for the
// active `ExperimentOverlayConfig`.
struct COMPONENT_EXPORT(VARIATIONS) ExperimentOverlayConflict {
  // Canonical `reason_detail` state labels for conflicting `chrome://flags`
  // entries and pre-existing feature overrides.
  static constexpr char kStateEnabled[] = "Enabled";
  static constexpr char kStateDisabled[] = "Disabled";

  static constexpr char kTypeChromeFlags[] = "chrome_flags";
  static constexpr char kTypeSeedSameStudy[] = "seed_same_study";
  static constexpr char kTypeSeedFeatureOverlap[] = "seed_feature_overlap";
  static constexpr char kTypeSeedLayerConflict[] = "seed_layer_conflict";

  enum class Type {
    // A conflicting `chrome://flags` entry was stashed and disabled.
    kChromeFlags,
    // A study with the same name in the Variations seed was overridden.
    kSeedSameStudy,
    // A Variations seed study with an overlapping feature was diverted.
    kSeedFeatureOverlap,
    // A Variations seed study on another member of the same layer was skipped.
    kSeedLayerConflict,
  };

  ExperimentOverlayConflict(Type type,
                            std::string conflicting_name,
                            std::string reason_detail);
  ~ExperimentOverlayConflict();
  ExperimentOverlayConflict(const ExperimentOverlayConflict&);
  ExperimentOverlayConflict& operator=(const ExperimentOverlayConflict&);
  ExperimentOverlayConflict(ExperimentOverlayConflict&&);
  ExperimentOverlayConflict& operator=(ExperimentOverlayConflict&&);

  bool operator==(const ExperimentOverlayConflict& other) const = default;

  // Returns the serialized string identifier for `type`.
  static std::string_view TypeToString(Type type);

  // Parses `type_str` into a `Type`, or returns `std::nullopt` if unrecognized.
  static std::optional<Type> TypeFromString(std::string_view type_str);

  // Serializes this conflict entry into a dictionary, omitting `detail` when
  // `reason_detail` is empty.
  base::DictValue ToDict() const;

  // Deserializes `dict` into a conflict entry, or returns `std::nullopt` if
  // `type` is missing/unrecognized, `name` is missing/empty, or `detail` is
  // present with a non-string value.
  static std::optional<ExperimentOverlayConflict> FromDict(
      const base::DictValue& dict);

  // Category of the suppressed flag or Variations study.
  Type type;
  // Internal name of the conflicting `chrome://flags` entry or study name.
  std::string conflicting_name;
  // Optional context for the conflict, such as a `kState*` label, overlapping
  // feature name, or layer identifier.
  std::string reason_detail;
};

// Returns whether experiment overlays are permitted on `channel`.
COMPONENT_EXPORT(VARIATIONS)
bool IsExperimentOverlayAllowed(version_info::Channel channel);

// Returns whether the experiment overlay feature is enabled.
COMPONENT_EXPORT(VARIATIONS)
bool IsExperimentOverlayFeatureEnabled();

// Parses a variation ID string (with an optional `'t'` trigger prefix) into
// a positive integer, or returns `std::nullopt` if invalid.
COMPONENT_EXPORT(VARIATIONS)
std::optional<int> ParseExperimentOverlayVariationId(std::string_view raw_id);

// Decodes and validates a Base64URL-encoded experiment overlay payload, or
// returns `std::nullopt` if `encoded_payload` is invalid. To be valid,
// `encoded_payload` must:
// - be non-empty and at most `ExperimentOverlayConfig::kMaxEncodedPayloadBytes`
//   encoded bytes,
// - contain only valid Base64URL characters (padded or unpadded, with no
//   whitespace or URL percent-encoding),
// - decode to strict RFC-compliant UTF-8 JSON representing a dictionary that
//   satisfies `ExperimentOverlayConfig::FromDict()`.
COMPONENT_EXPORT(VARIATIONS)
std::optional<ExperimentOverlayConfig> DecodeExperimentOverlayPayload(
    std::string_view encoded_payload);

}  // namespace variations

#endif  // COMPONENTS_VARIATIONS_EXPERIMENT_OVERLAY_H_
