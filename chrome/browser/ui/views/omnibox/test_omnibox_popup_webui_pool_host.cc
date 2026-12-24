// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/omnibox/test_omnibox_popup_webui_pool_host.h"

#include <memory>
#include <string_view>

#include "chrome/browser/ui/omnibox/omnibox_popup_state_manager.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_webui_base_content.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_webui_pool_host.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_ui.h"
#include "chrome/browser/ui/webui/top_chrome/webui_contents_wrapper.h"
#include "ui/views/widget/widget.h"

TestOmniboxPopupWebUIPoolHost::TestOmniboxPopupWebUIPoolHost(
    OmniboxPopupState kind)
    : kind_(kind) {}

TestOmniboxPopupWebUIPoolHost::~TestOmniboxPopupWebUIPoolHost() = default;

OmniboxPopupState TestOmniboxPopupWebUIPoolHost::GetSharedPopupKind() const {
  return kind_;
}

OmniboxPopupWebUIBaseContent* TestOmniboxPopupWebUIPoolHost::GetWebUIContent() {
  return nullptr;
}

bool TestOmniboxPopupWebUIPoolHost::IsShown() const {
  return false;
}

bool TestOmniboxPopupWebUIPoolHost::CanReleaseWebUIContents() {
  return false;
}

std::unique_ptr<WebUIContentsWrapperT<OmniboxPopupUI>>
TestOmniboxPopupWebUIPoolHost::ReleaseWebUIContents() {
  return nullptr;
}

std::unique_ptr<WebUIContentsWrapperT<OmniboxPopupUI>>
TestOmniboxPopupWebUIPoolHost::ReleaseWebUIContentsForClose() {
  return nullptr;
}

OmniboxPopupWebUIBaseContent* TestOmniboxPopupWebUIPoolHost::AdoptWebUIContents(
    std::unique_ptr<WebUIContentsWrapperT<OmniboxPopupUI>> contents) {
  return nullptr;
}

views::Widget* TestOmniboxPopupWebUIPoolHost::GetBrowserWidget() const {
  return nullptr;
}

std::string_view TestOmniboxPopupWebUIPoolHost::GetPopupMetricPrefix() const {
  return kWebUIPopupMetricPrefix;
}
