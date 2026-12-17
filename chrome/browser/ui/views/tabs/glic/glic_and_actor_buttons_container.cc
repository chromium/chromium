// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/glic/glic_and_actor_buttons_container.h"

#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/views/layout/layout_types.h"

GlicAndActorButtonsContainer::GlicAndActorButtonsContainer() {
  SetCollapseMargins(true);
  SetCrossAxisAlignment(views::LayoutAlignment::kCenter);
}

GlicAndActorButtonsContainer::~GlicAndActorButtonsContainer() = default;

BEGIN_METADATA(GlicAndActorButtonsContainer)
END_METADATA
