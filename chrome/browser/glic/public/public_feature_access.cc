// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/public/public_feature_access.h"

#include <utility>

#include "chrome/browser/glic/public/provider_features.h"
#include "chrome/browser/user_education/user_education_service.h"
#include "components/user_education/common/feature_promo/feature_promo_registry.h"
#include "components/user_education/common/new_badge/new_badge_specification.h"
#include "components/user_education/common/user_education_metadata.h"

namespace glic {

void RegisterContextMenuNewBadge(user_education::NewBadgeRegistry& registry,
                                 user_education::Metadata metadata) {
  registry.RegisterFeature(user_education::NewBadgeSpecification(
      features::kGlicContextMenu, std::move(metadata)));
}

user_education::DisplayNewBadge MaybeShowContextMenuNewBadge(
    content::BrowserContext* context) {
  return UserEducationService::MaybeShowNewBadge(context,
                                                 features::kGlicContextMenu);
}

}  // namespace glic
