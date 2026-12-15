// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/frame/tab_strip_region_view.h"

#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/views/widget/widget.h"

views::Widget* TabStripRegionView::GetHostWidget() {
  return GetWidget();
}

bool TabStripRegionView::IsVisibleOnScreen() const {
  const views::Widget* widget = GetWidget();
  return widget && widget->IsVisibleOnScreen();
}

agents::AgentToolbarButtonsContainer*
TabStripRegionView::GetAgentToolbarButtonsContainer() {
  return nullptr;
}

BEGIN_METADATA(TabStripRegionView)
END_METADATA
