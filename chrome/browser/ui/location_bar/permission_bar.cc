// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/location_bar/permission_bar.h"

#include "ui/views/bubble/bubble_anchor.h"

PermissionDashboardController*
PermissionBar::GetPermissionDashboardController() {
  return nullptr;
}

bool PermissionBar::CanAnnounceAlert() const {
  return true;
}

bool PermissionBar::ShouldAnnounceAddressBarHint() const {
  return false;
}

void PermissionBar::SetPermissionPromptShowing(bool showing) {}

bool PermissionBar::IsPermissionPromptChipVisible() const {
  return false;
}

ui::ElementContext PermissionBar::GetElementContext() const {
  return ui::ElementContext();
}

void PermissionBar::ConfigurePageInfoBubbleSpecification(
    PageInfoBubbleSpecification& specification) {}

bool PermissionBar::IsFullscreen() const {
  return false;
}

bool PermissionBar::IsUserInputInProgress() const {
  return false;
}

bool PermissionBar::CanShowPermissionPromptBubble() {
  return false;
}

views::BubbleAnchor PermissionBar::GetFallbackBubbleAnchor() {
  return views::BubbleAnchor();
}

bool PermissionBar::ShouldAllowChipWithoutUserGesture() const {
  return false;
}

bool PermissionBar::ShouldSuppressPromptsForTabOverlay() const {
  return true;
}

PermissionBar::~PermissionBar() = default;
