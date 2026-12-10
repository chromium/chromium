// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/ui/views/tab_contents/chrome_web_contents_view_delegate_views_mac.h"

#include <memory>
#include <optional>

#include "base/feature_list.h"
#import "chrome/browser/renderer_host/chrome_render_widget_host_view_mac_delegate.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/cocoa/renderer_context_menu/render_view_context_menu_mac_cocoa.h"
#include "chrome/browser/ui/cocoa/renderer_context_menu/render_view_context_menu_mac_remote_cocoa.h"
#include "chrome/browser/ui/cocoa/tab_contents/web_drag_bookmark_handler_mac.h"
#include "chrome/browser/ui/sad_tab_helper.h"
#include "chrome/browser/ui/tab_contents/chrome_web_contents_menu_helper.h"
#include "chrome/browser/ui/tab_contents/chrome_web_contents_view_handle_drop.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/sad_tab_view.h"
#include "chrome/browser/ui/views/tab_contents/chrome_web_contents_view_focus_helper.h"
#include "components/remote_cocoa/browser/window.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/user_browser_context.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_guard.h"
#include "content/public/common/drop_data.h"
#include "third_party/blink/public/common/context_menu_data/edit_flags.h"
#include "ui/base/base_window.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/data_transfer_policy/data_transfer_endpoint.h"
#include "ui/views/widget/widget.h"

namespace {

// Killswitch for forbidding synchronous WebContents destruction while building
// a context menu on macOS.
BASE_FEATURE(kPreventWebContentsDestructionDuringMacBuildMenu,
             base::FEATURE_ENABLED_BY_DEFAULT);

}  // namespace

ChromeWebContentsViewDelegateViewsMac::ChromeWebContentsViewDelegateViewsMac(
    content::WebContents* web_contents)
    : ContextMenuDelegate(web_contents),
      web_contents_(web_contents),
      bookmark_handler_(new WebDragBookmarkHandlerMac) {
  ChromeWebContentsViewFocusHelper::CreateForWebContents(web_contents);
}

ChromeWebContentsViewDelegateViewsMac::
    ~ChromeWebContentsViewDelegateViewsMac() = default;

gfx::NativeWindow ChromeWebContentsViewDelegateViewsMac::GetNativeWindow() {
  BrowserWindowInterface* browser =
      GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(web_contents_);
  return browser ? browser->GetWindow()->GetNativeWindow()
                 : gfx::NativeWindow();
}

content::OwnedRWHVMacDelegate
ChromeWebContentsViewDelegateViewsMac::GetDelegateForHost(
    content::RenderWidgetHost* render_widget_host,
    bool is_popup) {
  // We don't need a delegate for popups since they don't have overscroll.
  if (is_popup) {
    return content::OwnedRWHVMacDelegate(nil);
  }
  return content::OwnedRWHVMacDelegate(
      [[ChromeRenderWidgetHostViewMacDelegate alloc]
          initWithRenderWidgetHost:render_widget_host]);
}

content::WebDragDestDelegate*
ChromeWebContentsViewDelegateViewsMac::GetDragDestDelegate() {
  return bookmark_handler_.get();
}

void ChromeWebContentsViewDelegateViewsMac::ShowContextMenu(
    content::RenderFrameHost& render_frame_host,
    const content::ContextMenuParams& params) {
  BuildMenuAsync(
      render_frame_host, params,
      base::BindOnce(&ChromeWebContentsViewDelegateViewsMac::ShowMenu,
                     weak_ptr_factory_.GetWeakPtr()));
}

void ChromeWebContentsViewDelegateViewsMac::BuildMenuAsync(
    content::RenderFrameHost& render_frame_host,
    const content::ContextMenuParams& params,
    base::OnceCallback<void(std::unique_ptr<RenderViewContextMenuBase>)>
        callback) {
  // MacOS doesn't activate the `WebContents` on click by default so it must be
  // manually configured.
  tabs::TabInterface* tab_interface =
      tabs::TabInterface::MaybeGetFromContents(web_contents_);
  if (tab_interface && !tab_interface->IsActivated()) {
    web_contents_->Focus();
  }

  const uint64_t request_id = ++context_menu_request_id_;
  const content::ContextMenuParams enriched_params =
      AddContextMenuParamsPropertiesFromPreferences(web_contents_, params);
  if (!(enriched_params.edit_flags &
        blink::ContextMenuDataEditFlags::kCanPaste)) {
    is_paste_enabled_ = false;
    is_paste_and_match_style_enabled_ = false;
    std::move(callback).Run(BuildMenu(render_frame_host, enriched_params));
    return;
  }

  std::optional<ui::DataTransferEndpoint> data_dst;
  if (params.page_url.is_valid()) {
    data_dst.emplace(
        params.page_url,
        ui::DataTransferEndpointOptions{
            .notify_if_restricted = false,
            .off_the_record = content::GetUserBrowserContext(*web_contents_)
                                  ->IsOffTheRecord(),
        });
  }
  ui::Clipboard::GetForCurrentThread()->ReadAvailableTypes(
      ui::ClipboardBuffer::kCopyPaste, data_dst,
      base::BindOnce(
          &ChromeWebContentsViewDelegateViewsMac::OnReadAvailableTypes,
          weak_ptr_factory_.GetWeakPtr(), request_id,
          render_frame_host.GetGlobalId(), enriched_params, data_dst,
          std::move(callback)));
}

void ChromeWebContentsViewDelegateViewsMac::OnReadAvailableTypes(
    uint64_t request_id,
    content::GlobalRenderFrameHostId render_frame_host_id,
    const content::ContextMenuParams& params,
    std::optional<ui::DataTransferEndpoint> data_dst,
    base::OnceCallback<void(std::unique_ptr<RenderViewContextMenuBase>)>
        callback,
    std::vector<std::u16string> types) {
  if (request_id != context_menu_request_id_) {
    return;
  }

  ui::Clipboard::GetForCurrentThread()->GetAllAvailableFormats(
      ui::ClipboardBuffer::kCopyPaste, std::move(data_dst),
      base::BindOnce(
          &ChromeWebContentsViewDelegateViewsMac::OnGetAllAvailableFormats,
          weak_ptr_factory_.GetWeakPtr(), request_id, render_frame_host_id,
          params, std::move(callback), !types.empty()));
}

void ChromeWebContentsViewDelegateViewsMac::OnGetAllAvailableFormats(
    uint64_t request_id,
    content::GlobalRenderFrameHostId render_frame_host_id,
    const content::ContextMenuParams& params,
    base::OnceCallback<void(std::unique_ptr<RenderViewContextMenuBase>)>
        callback,
    bool is_paste_enabled,
    base::flat_set<ui::ClipboardFormatType> formats) {
  if (request_id != context_menu_request_id_) {
    return;
  }

  content::RenderFrameHost* render_frame_host =
      content::RenderFrameHost::FromID(render_frame_host_id);
  if (!render_frame_host) {
    std::move(callback).Run(nullptr);
    return;
  }

  is_paste_enabled_ = is_paste_enabled;
  is_paste_and_match_style_enabled_ =
      formats.contains(ui::ClipboardFormatType::PlainTextType());
  std::move(callback).Run(BuildMenu(*render_frame_host, params));
}

void ChromeWebContentsViewDelegateViewsMac::StoreFocus() {
  GetFocusHelper()->StoreFocus();
}

bool ChromeWebContentsViewDelegateViewsMac::RestoreFocus() {
  return GetFocusHelper()->RestoreFocus();
}

void ChromeWebContentsViewDelegateViewsMac::ResetStoredFocus() {
  GetFocusHelper()->ResetStoredFocus();
}

bool ChromeWebContentsViewDelegateViewsMac::Focus() {
  return GetFocusHelper()->Focus();
}

bool ChromeWebContentsViewDelegateViewsMac::TakeFocus(bool reverse) {
  return GetFocusHelper()->TakeFocus(reverse);
}

void ChromeWebContentsViewDelegateViewsMac::OnPerformingDrop(
    const content::DropData& drop_data,
    DropCompletionCallback callback) {
  HandleOnPerformingDrop(web_contents_, drop_data, std::move(callback));
}

std::unique_ptr<RenderViewContextMenuBase>
ChromeWebContentsViewDelegateViewsMac::BuildMenu(
    content::RenderFrameHost& render_frame_host,
    const content::ContextMenuParams& params) {
  std::optional<content::WebContentsGuard> guard;
  if (base::FeatureList::IsEnabled(
          kPreventWebContentsDestructionDuringMacBuildMenu)) {
    guard.emplace(*web_contents_);
  }
  std::unique_ptr<RenderViewContextMenuMac> menu;
  if (remote_cocoa::IsWindowRemote(GetNativeWindow())) {
    menu = std::make_unique<RenderViewContextMenuMacRemoteCocoa>(
        render_frame_host, params, is_paste_enabled_,
        is_paste_and_match_style_enabled_, GetActiveRenderWidgetHostView());
  } else {
    gfx::NativeView parent_view =
        GetActiveRenderWidgetHostView()->GetNativeView();
    menu = std::make_unique<RenderViewContextMenuMacCocoa>(
        render_frame_host, params, is_paste_enabled_,
        is_paste_and_match_style_enabled_, parent_view.GetNativeNSView());
  }

  menu->Init();

  return menu;
}

void ChromeWebContentsViewDelegateViewsMac::ShowMenu(
    std::unique_ptr<RenderViewContextMenuBase> menu) {
  context_menu_ = std::move(menu);
  if (!context_menu_.get()) {
    return;
  }

  // The renderer may send the "show context menu" message multiple times, one
  // for each right click mouse event it receives. Normally, this doesn't happen
  // because mouse events are not forwarded once the context menu is showing.
  // However, there's a race - the context menu may not yet be showing when
  // the second mouse event arrives. In this case, |ShowContextMenu()| will
  // get called multiple times - if so, don't create another context menu.
  // TODO(asvitkine): Fix the renderer so that it doesn't do this.
  if (web_contents_->IsShowingContextMenu()) {
    return;
  }

  context_menu_->Show();
}

content::RenderWidgetHostView*
ChromeWebContentsViewDelegateViewsMac::GetActiveRenderWidgetHostView() const {
  return web_contents_->GetTopLevelRenderWidgetHostView();
}

ChromeWebContentsViewFocusHelper*
ChromeWebContentsViewDelegateViewsMac::GetFocusHelper() const {
  ChromeWebContentsViewFocusHelper* helper =
      ChromeWebContentsViewFocusHelper::FromWebContents(web_contents_);
  CHECK(helper, base::NotFatalUntil::M162);
  return helper;
}

std::unique_ptr<content::WebContentsViewDelegate> CreateWebContentsViewDelegate(
    content::WebContents* web_contents) {
  return std::make_unique<ChromeWebContentsViewDelegateViewsMac>(web_contents);
}
