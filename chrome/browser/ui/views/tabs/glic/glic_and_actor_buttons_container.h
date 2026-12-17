// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_TABS_GLIC_GLIC_AND_ACTOR_BUTTONS_CONTAINER_H_
#define CHROME_BROWSER_UI_VIEWS_TABS_GLIC_GLIC_AND_ACTOR_BUTTONS_CONTAINER_H_

#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/views/layout/flex_layout_view.h"

// Container view for GlicButton and GlicActorTaskIcon.
class GlicAndActorButtonsContainer : public views::FlexLayoutView {
  METADATA_HEADER(GlicAndActorButtonsContainer, views::FlexLayoutView)
 public:
  GlicAndActorButtonsContainer();
  ~GlicAndActorButtonsContainer() override;

  // Remove glic_button from its parent and insert it as this view's child.
  template <typename T>
  T* InsertGlicButton(T* glic_button) {
    return AddChildViewAt(glic_button, 0ul);
  }
};

#endif  // CHROME_BROWSER_UI_VIEWS_TABS_GLIC_GLIC_AND_ACTOR_BUTTONS_CONTAINER_H_
