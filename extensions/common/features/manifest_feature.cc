// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "extensions/common/features/manifest_feature.h"

#include "base/values.h"
#include "extensions/common/extension.h"
#include "extensions/common/manifest.h"
#include "extensions/common/mojom/context_type.mojom.h"

namespace extensions {

Feature::Availability ManifestFeature::IsAvailableToExtension(
    const Extension* extension) const {
  Availability availability = SimpleFeature::IsAvailableToExtension(extension);
  if (!availability.is_available()) {
    return availability;
  }

  // We know we can skip manifest()->GetKey() here because we just did the same
  // validation it would do above.
  if (!extension->manifest()->value()->FindByDottedPath(name())) {
    return CreateAvailability(AvailabilityResult::kNotPresent,
                              extension->GetType());
  }

  return CreateAvailability(AvailabilityResult::kIsAvailable);
}

Feature::Availability ManifestFeature::IsAvailableToContextImpl(
    const Extension* extension,
    mojom::ContextType context,
    const GURL& url,
    Feature::Platform platform,
    int context_id,
    bool check_developer_mode,
    const ContextData& context_data,
    DelegatedAvailabilityCheckHandler delegated_handler) const {
  Availability availability = SimpleFeature::IsAvailableToContextImpl(
      extension, context, url, platform, context_id, check_developer_mode,
      context_data, delegated_handler);
  if (!availability.is_available())
    return availability;

  // We know we can skip manifest()->GetKey() here because we just did the same
  // validation it would do above.
  if (extension && !extension->manifest()->value()->contains(name()))
    return CreateAvailability(AvailabilityResult::kNotPresent,
                              extension->GetType());

  return CreateAvailability(AvailabilityResult::kIsAvailable);
}

}  // namespace extensions
