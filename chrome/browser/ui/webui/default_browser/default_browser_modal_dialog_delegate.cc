// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/default_browser/default_browser_modal_dialog_delegate.h"

#include <memory>
#include <utility>

#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/views/web_dialogs/chrome_webui_dialog.h"
#include "chrome/browser/ui/webui/default_browser/default_browser_modal_ui.h"
#include "chrome/browser/ui/webui/top_chrome/webui_contents_wrapper.h"
#include "chrome/common/webui_url_constants.h"
#include "net/base/url_util.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/mojom/ui_base_types.mojom-shared.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/widget/scoped_widget.h"
#include "url/gurl.h"

namespace default_browser {

DEFINE_ELEMENT_IDENTIFIER_VALUE(kDefaultBrowserModalDialogId);

views::ScopedWidget Show(Profile* profile,
                         gfx::NativeWindow parent,
                         bool use_settings_illustration,
                         bool can_pin_to_taskbar,
                         bool activate_on_show,
                         views::ScopedWidget::OnCloseCallback on_close) {
  GURL url(chrome::kChromeUIDefaultBrowserModalURL);
  if (use_settings_illustration) {
    url = net::AppendQueryParameter(url, "illustration", "true");
  }
  if (can_pin_to_taskbar) {
    url = net::AppendQueryParameter(url, "can_pin_to_taskbar", "true");
  }
  url = net::AppendQueryParameter(url, "is_modal", "true");

  auto contents_wrapper =
      std::make_unique<WebUIContentsWrapperT<DefaultBrowserModalUI>>(
          url, profile,
          /*task_manager_string_id=*/0,
          /*esc_closes_ui=*/true);

  constexpr int kInitialWidth = 615;

  webui_dialog::WebDialogSpec spec;
  spec.min_size = gfx::Size(kInitialWidth, 100);
  spec.max_size = gfx::Size(kInitialWidth, 1000);
  spec.wait_for_explicit_show = true;
  spec.modal_type = ui::mojom::ModalType::kWindow;
  spec.element_identifier = kDefaultBrowserModalDialogId;
  spec.show_close_button = true;
  spec.activate_on_show = activate_on_show;

  return webui_dialog::ChromeWebUIDialog::Show(
      parent, std::move(contents_wrapper), spec, std::move(on_close));
}

}  // namespace default_browser
