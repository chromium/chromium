// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/guest_view/mime_handler_view/chrome_mime_handler_view_guest_delegate.h"

#include <memory>
#include <utility>

#include "base/check_op.h"
#include "chrome/browser/ui/tab_contents/chrome_web_contents_menu_helper.h"
#include "components/renderer_context_menu/context_menu_delegate.h"
#include "components/renderer_context_menu/render_view_context_menu_base.h"
#include "content/public/browser/web_contents.h"

namespace extensions {

ChromeMimeHandlerViewGuestDelegate::ChromeMimeHandlerViewGuestDelegate() =
    default;

ChromeMimeHandlerViewGuestDelegate::~ChromeMimeHandlerViewGuestDelegate() =
    default;

bool ChromeMimeHandlerViewGuestDelegate::HandleContextMenu(
    content::RenderFrameHost& render_frame_host,
    const content::ContextMenuParams& params) {
  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(&render_frame_host);
  ContextMenuDelegate* menu_delegate =
      ContextMenuDelegate::FromWebContents(web_contents);
  CHECK(menu_delegate, base::NotFatalUntil::M161);

  std::unique_ptr<RenderViewContextMenuBase> menu = menu_delegate->BuildMenu(
      render_frame_host,
      AddContextMenuParamsPropertiesFromPreferences(web_contents, params));
  menu_delegate->ShowMenu(std::move(menu));
  return true;
}

}  // namespace extensions
