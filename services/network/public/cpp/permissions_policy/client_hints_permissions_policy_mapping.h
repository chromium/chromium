// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef SERVICES_NETWORK_PUBLIC_CPP_PERMISSIONS_POLICY_CLIENT_HINTS_PERMISSIONS_POLICY_MAPPING_H_
#define SERVICES_NETWORK_PUBLIC_CPP_PERMISSIONS_POLICY_CLIENT_HINTS_PERMISSIONS_POLICY_MAPPING_H_

#include <stddef.h>

#include <algorithm>
#include <array>
#include <utility>

#include "base/containers/enum_set.h"
#include "base/containers/fixed_flat_map.h"
#include "base/containers/span.h"
#include "services/network/public/cpp/client_hints.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom-shared.h"
#include "services/network/public/mojom/web_client_hints_types.mojom-shared.h"

namespace network {

// Mapping from WebClientHintsType to the corresponding Permissions-Policy (e.g.
// kDpr => kClientHintDPR). The order matches the header mapping and the enum
// order in services/network/public/mojom/web_client_hints_types.mojom.
inline constexpr auto kClientHintToPolicyFeatureMap = base::MakeFixedFlatMap<
    network::mojom::WebClientHintsType,
    network::mojom::PermissionsPolicyFeature>({
    {network::mojom::WebClientHintsType::kDeviceMemory_DEPRECATED,
     network::mojom::PermissionsPolicyFeature::kClientHintDeviceMemory},
    {network::mojom::WebClientHintsType::kDpr_DEPRECATED,
     network::mojom::PermissionsPolicyFeature::kClientHintDPR},
    {network::mojom::WebClientHintsType::kResourceWidth_DEPRECATED,
     network::mojom::PermissionsPolicyFeature::kClientHintWidth},
    {network::mojom::WebClientHintsType::kViewportWidth_DEPRECATED,
     network::mojom::PermissionsPolicyFeature::kClientHintViewportWidth},
    {network::mojom::WebClientHintsType::kRtt_DEPRECATED,
     network::mojom::PermissionsPolicyFeature::kClientHintRTT},
    {network::mojom::WebClientHintsType::kDownlink_DEPRECATED,
     network::mojom::PermissionsPolicyFeature::kClientHintDownlink},
    {network::mojom::WebClientHintsType::kEct_DEPRECATED,
     network::mojom::PermissionsPolicyFeature::kClientHintECT},
    {network::mojom::WebClientHintsType::kUA,
     network::mojom::PermissionsPolicyFeature::kClientHintUA},
    {network::mojom::WebClientHintsType::kUAArch,
     network::mojom::PermissionsPolicyFeature::kClientHintUAArch},
    {network::mojom::WebClientHintsType::kUAPlatform,
     network::mojom::PermissionsPolicyFeature::kClientHintUAPlatform},
    {network::mojom::WebClientHintsType::kUAModel,
     network::mojom::PermissionsPolicyFeature::kClientHintUAModel},
    {network::mojom::WebClientHintsType::kUAMobile,
     network::mojom::PermissionsPolicyFeature::kClientHintUAMobile},
    {network::mojom::WebClientHintsType::kUAFullVersion,
     network::mojom::PermissionsPolicyFeature::kClientHintUAFullVersion},
    {network::mojom::WebClientHintsType::kUAPlatformVersion,
     network::mojom::PermissionsPolicyFeature::kClientHintUAPlatformVersion},
    {network::mojom::WebClientHintsType::kPrefersColorScheme,
     network::mojom::PermissionsPolicyFeature::kClientHintPrefersColorScheme},
    {network::mojom::WebClientHintsType::kUABitness,
     network::mojom::PermissionsPolicyFeature::kClientHintUABitness},
    {network::mojom::WebClientHintsType::kViewportHeight,
     network::mojom::PermissionsPolicyFeature::kClientHintViewportHeight},
    {network::mojom::WebClientHintsType::kDeviceMemory,
     network::mojom::PermissionsPolicyFeature::kClientHintDeviceMemory},
    {network::mojom::WebClientHintsType::kDpr,
     network::mojom::PermissionsPolicyFeature::kClientHintDPR},
    {network::mojom::WebClientHintsType::kResourceWidth,
     network::mojom::PermissionsPolicyFeature::kClientHintWidth},
    {network::mojom::WebClientHintsType::kViewportWidth,
     network::mojom::PermissionsPolicyFeature::kClientHintViewportWidth},
    {network::mojom::WebClientHintsType::kUAFullVersionList,
     network::mojom::PermissionsPolicyFeature::kClientHintUAFullVersionList},
    {network::mojom::WebClientHintsType::kUAWoW64,
     network::mojom::PermissionsPolicyFeature::kClientHintUAWoW64},
    {network::mojom::WebClientHintsType::kSaveData,
     network::mojom::PermissionsPolicyFeature::kClientHintSaveData},
    {network::mojom::WebClientHintsType::kPrefersReducedMotion,
     network::mojom::PermissionsPolicyFeature::kClientHintPrefersReducedMotion},
    {network::mojom::WebClientHintsType::kUAFormFactors,
     network::mojom::PermissionsPolicyFeature::kClientHintUAFormFactors},
    {network::mojom::WebClientHintsType::kPrefersReducedTransparency,
     network::mojom::PermissionsPolicyFeature::
         kClientHintPrefersReducedTransparency},
});

static_assert(kClientHintToPolicyFeatureMap.size() ==
              kClientHintToNameMap.size());

namespace internal {

consteval size_t CountUniquePolicyFeatures() {
  std::array<network::mojom::PermissionsPolicyFeature,
             kClientHintToPolicyFeatureMap.size()>
      features{};
  size_t i = 0;
  for (const auto& [hint, feature] : kClientHintToPolicyFeatureMap) {
    features[i++] = feature;
  }
  std::ranges::sort(features);
  return features.size() - std::ranges::unique(features).size();
}

consteval auto MakePolicyFeatureToClientHintMap() {
  using Entry = std::pair<network::mojom::PermissionsPolicyFeature,
                          base::EnumSet<network::mojom::WebClientHintsType>>;
  std::array<Entry, CountUniquePolicyFeatures()> entries{};
  size_t count = 0;
  for (const auto& [hint, feature] : kClientHintToPolicyFeatureMap) {
    base::span<Entry> existing = base::span(entries).first(count);
    auto it = std::ranges::find(existing, feature, &Entry::first);
    if (it != existing.end()) {
      it->second.Put(hint);
    } else {
      entries[count++] = {feature, {hint}};
    }
  }
  return base::MakeFixedFlatMap<
      network::mojom::PermissionsPolicyFeature,
      base::EnumSet<network::mojom::WebClientHintsType>>(entries);
}

}  // namespace internal

// Mapping from Permissions-Policy to the corresponding WebClientHintsType(s)
// (e.g. kClientHintDPR => {kDpr, kDpr_DEPRECATED}).
inline constexpr auto kPolicyFeatureToClientHintMap =
    internal::MakePolicyFeatureToClientHintMap();

}  // namespace network

#endif  // SERVICES_NETWORK_PUBLIC_CPP_PERMISSIONS_POLICY_CLIENT_HINTS_PERMISSIONS_POLICY_MAPPING_H_
