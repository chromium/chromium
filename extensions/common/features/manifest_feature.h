// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef EXTENSIONS_COMMON_FEATURES_MANIFEST_FEATURE_H_
#define EXTENSIONS_COMMON_FEATURES_MANIFEST_FEATURE_H_

#include "extensions/common/features/simple_feature.h"
#include "extensions/common/mojom/context_type.mojom-forward.h"

namespace extensions {

class ComplexFeature;

class ManifestFeature : public SimpleFeature {
 public:
  constexpr explicit ManifestFeature(StaticFeatureData<SimpleFeatureData> data)
      : SimpleFeature(data) {}
  ~ManifestFeature() override = default;

  // Feature:
  // TODO(crbug.com/40689631): `IsAvailableToExtension` checks manifest key
  // presence, while `IsAvailableToManifest` still does not take a manifest
  // dictionary.
  Feature::Availability IsAvailableToExtension(
      const Extension* extension) const override;

 protected:
  Feature::Availability IsAvailableToContextImpl(
      const Extension* extension,
      mojom::ContextType context,
      const GURL& url,
      Feature::Platform platform,
      int context_id,
      bool check_developer_mode,
      const ContextData& context_data,
      DelegatedAvailabilityCheckHandler delegated_handler) const override;

 private:
  friend class ComplexFeature;

  constexpr explicit ManifestFeature(const SimpleFeatureData* data)
      : SimpleFeature(data) {}
};

}  // namespace extensions

#endif  // EXTENSIONS_COMMON_FEATURES_MANIFEST_FEATURE_H_
