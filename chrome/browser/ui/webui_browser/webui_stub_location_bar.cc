// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui_browser/webui_stub_location_bar.h"

#include "base/notimplemented.h"
#include "chrome/browser/ui/browser_command_controller.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/bubble_anchor_util_views.h"
#include "chrome/browser/ui/views/permissions/chip/permission_dashboard_controller.h"
#include "chrome/browser/ui/views/permissions/chip/webui_permission_dashboard.h"
#include "chrome/browser/ui/webui_browser/webui_browser_window.h"
#include "ui/views/bubble/bubble_anchor.h"
#include "ui/views/bubble/bubble_border.h"

WebUIStubLocationBar::WebUIStubLocationBar(WebUIBrowserWindow* window)
    : LocationBar(chrome::BrowserCommandController::From(window->browser())),
      window_(window) {
  permission_dashboard_ = std::make_unique<WebUIPermissionDashboard>(this);
  permission_dashboard_controller_ =
      std::make_unique<PermissionDashboardController>(
          /*location_bar=*/this,
          /*content_settings_image_delegate=*/this,
          permission_dashboard_.get());
}

WebUIStubLocationBar::~WebUIStubLocationBar() = default;

bool WebUIStubLocationBar::ShouldHideContentSettingImage() {
  return false;
}

content::WebContents* WebUIStubLocationBar::GetContentSettingWebContents() {
  return GetWebContents();
}

ContentSettingBubbleModelDelegate*
WebUIStubLocationBar::GetContentSettingBubbleModelDelegate() {
  return nullptr;
}

void WebUIStubLocationBar::FocusLocation(bool is_user_initiated,
                                         bool clear_focus_if_failed) {
  NOTIMPLEMENTED();
}

void WebUIStubLocationBar::FocusSearch() {
  NOTIMPLEMENTED();
}

void WebUIStubLocationBar::UpdateFocusBehavior(bool toolbar_visible) {
  NOTIMPLEMENTED();
}

void WebUIStubLocationBar::UpdateContentSettingsIcons() {
  NOTIMPLEMENTED();
}

void WebUIStubLocationBar::SaveStateToContents(content::WebContents* contents) {
  NOTIMPLEMENTED();
}

void WebUIStubLocationBar::Revert() {
  NOTIMPLEMENTED();
}

OmniboxView* WebUIStubLocationBar::GetOmniboxView() {
  NOTIMPLEMENTED();
  return nullptr;
}

OmniboxPopupView* WebUIStubLocationBar::GetOmniboxPopupView() {
  NOTIMPLEMENTED();
  return nullptr;
}

OmniboxController* WebUIStubLocationBar::GetOmniboxController() {
  NOTIMPLEMENTED_LOG_ONCE();
  return nullptr;
}

bool WebUIStubLocationBar::ShouldCloseOmniboxPopup(ui::MouseEvent* event) {
  NOTIMPLEMENTED();
  return false;
}

ChipController* WebUIStubLocationBar::GetChipController() {
  return permission_dashboard_controller_->request_chip_controller();
}

bool WebUIStubLocationBar::IsPermissionPromptChipVisible() const {
  return permission_dashboard_controller_ &&
         permission_dashboard_controller_->IsPermissionPromptChipVisible();
}

PermissionDashboardController*
WebUIStubLocationBar::GetPermissionDashboardController() {
  return permission_dashboard_controller_.get();
}

content::WebContents* WebUIStubLocationBar::GetWebContents() {
  return GetBrowser()->tab_strip_model()->GetActiveWebContents();
}

LocationBarModel* WebUIStubLocationBar::GetLocationBarModel() {
  NOTIMPLEMENTED();
  return nullptr;
}

std::optional<bubble_anchor_util::AnchorConfiguration>
WebUIStubLocationBar::GetChipAnchor() {
  ui::TrackedElement* location_button = GetAnchorOrNull();
  return {{views::BubbleAnchor(location_button), std::nullopt,
           views::BubbleBorder::TOP_LEFT}};
}

ui::TrackedElement* WebUIStubLocationBar::GetAnchorOrNull() {
  return BrowserElements::From(window_->browser())
      ->GetElement(kLocationIconElementId);
}

BrowserWindowInterface* WebUIStubLocationBar::GetBrowser() {
  return window_->browser();
}

Profile* WebUIStubLocationBar::GetProfile() {
  return window_->browser()->GetProfile();
}

void WebUIStubLocationBar::OnChanged() {}

void WebUIStubLocationBar::UpdateWithoutTabRestore() {
  NOTIMPLEMENTED();
}

bool WebUIStubLocationBar::IsInitialized() const {
  NOTIMPLEMENTED();
  return true;
}

bool WebUIStubLocationBar::IsVisible() const {
  NOTIMPLEMENTED();
  return true;
}

bool WebUIStubLocationBar::IsDrawn() const {
  NOTIMPLEMENTED();
  return true;
}

bool WebUIStubLocationBar::IsFullscreen() const {
  NOTIMPLEMENTED();
  return false;
}

bool WebUIStubLocationBar::IsEditingOrEmpty() const {
  NOTIMPLEMENTED();
  return false;
}

bool WebUIStubLocationBar::IsMouseHovered() const {
  NOTIMPLEMENTED();
  return false;
}

bool WebUIStubLocationBar::IsFocusWithin() const {
  NOTIMPLEMENTED();
  return false;
}

void WebUIStubLocationBar::InvalidateLayout() {
  NOTIMPLEMENTED();
}

gfx::Rect WebUIStubLocationBar::Bounds() const {
  NOTIMPLEMENTED();
  return gfx::Rect();
}

gfx::Rect WebUIStubLocationBar::BoundsInScreen() const {
  NOTIMPLEMENTED();
  return gfx::Rect();
}

gfx::Size WebUIStubLocationBar::MinimumSize() const {
  NOTIMPLEMENTED();
  return gfx::Size();
}

gfx::Size WebUIStubLocationBar::PreferredSize() const {
  NOTIMPLEMENTED();
  return gfx::Size();
}

void WebUIStubLocationBar::Update(content::WebContents* contents) {
  NOTIMPLEMENTED();
}

void WebUIStubLocationBar::ResetTabState(content::WebContents* contents) {
  NOTIMPLEMENTED();
}

bool WebUIStubLocationBar::HasSecurityStateChanged() {
  NOTIMPLEMENTED();
  return false;
}

LocationBarTesting* WebUIStubLocationBar::GetLocationBarForTesting() {
  NOTIMPLEMENTED();
  return nullptr;
}

void WebUIStubLocationBar::AnnounceAlert(const std::u16string& announcement) {
  NOTIMPLEMENTED();
}

views::BubbleAnchor WebUIStubLocationBar::GetFallbackBubbleAnchor() {
  return views::BubbleAnchor(
      bubble_anchor_util::GetWindowContentsView(GetBrowser()));
}
