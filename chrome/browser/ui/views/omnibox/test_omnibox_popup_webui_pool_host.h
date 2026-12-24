// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_OMNIBOX_TEST_OMNIBOX_POPUP_WEBUI_POOL_HOST_H_
#define CHROME_BROWSER_UI_VIEWS_OMNIBOX_TEST_OMNIBOX_POPUP_WEBUI_POOL_HOST_H_

#include <memory>
#include <string_view>

#include "chrome/browser/ui/omnibox/omnibox_popup_state_manager.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_webui_pool_host.h"

namespace views {
class Widget;
}  // namespace views

class OmniboxPopupUI;
class OmniboxPopupWebUIBaseContent;
template <typename T>
class WebUIContentsWrapperT;

// Minimal `OmniboxPopupWebUIPoolHost` with no WebUI content, for pool tests.
class TestOmniboxPopupWebUIPoolHost : public OmniboxPopupWebUIPoolHost {
 public:
  explicit TestOmniboxPopupWebUIPoolHost(OmniboxPopupState kind);
  TestOmniboxPopupWebUIPoolHost(const TestOmniboxPopupWebUIPoolHost&) = delete;
  TestOmniboxPopupWebUIPoolHost& operator=(
      const TestOmniboxPopupWebUIPoolHost&) = delete;
  ~TestOmniboxPopupWebUIPoolHost() override;

  // OmniboxPopupWebUIPoolHost:
  OmniboxPopupState GetSharedPopupKind() const override;
  OmniboxPopupWebUIBaseContent* GetWebUIContent() override;
  bool IsShown() const override;
  bool CanReleaseWebUIContents() override;
  std::unique_ptr<WebUIContentsWrapperT<OmniboxPopupUI>> ReleaseWebUIContents()
      override;
  std::unique_ptr<WebUIContentsWrapperT<OmniboxPopupUI>>
  ReleaseWebUIContentsForClose() override;
  OmniboxPopupWebUIBaseContent* AdoptWebUIContents(
      std::unique_ptr<WebUIContentsWrapperT<OmniboxPopupUI>> contents) override;
  views::Widget* GetBrowserWidget() const override;
  std::string_view GetPopupMetricPrefix() const override;

 private:
  const OmniboxPopupState kind_;
};

#endif  // CHROME_BROWSER_UI_VIEWS_OMNIBOX_TEST_OMNIBOX_POPUP_WEBUI_POOL_HOST_H_
