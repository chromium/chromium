// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/ai_overlay_dialog/ai_overlay_dialog_controller_views.h"

#include "base/command_line.h"
#include "base/task/single_thread_task_runner.h"
#include "build/build_config.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/views/interaction/browser_elements_views.h"
#include "chrome/browser/ui/views/toolbar/pinned_toolbar_actions.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/webui_url_constants.h"
#include "components/vector_icons/vector_icons.h"
#include "content/public/browser/web_contents.h"
#include "extensions/browser/view_type_utils.h"
#include "extensions/common/mojom/view_type.mojom.h"
#include "ui/views/controls/webview/web_contents_set_background_color.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_MAC)
#include "chrome/browser/renderer_host/chrome_render_widget_host_view_mac_delegate_options.h"
#endif  // BUILDFLAG(IS_MAC)

namespace ttc {

AiOverlayDialogControllerViews::AiOverlayDialogControllerViews(
    BrowserWindowInterface* browser)
    : AiOverlayDialogController(browser) {
  if (base::CommandLine::ForCurrentProcess()->HasSwitch(
          switches::kAiOverlayDialogTestMode)) {
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&AiOverlayDialogControllerViews::ShowOverlay,
                                  weak_factory_.GetWeakPtr()));
  }
}

AiOverlayDialogControllerViews::~AiOverlayDialogControllerViews() = default;

views::WebView* AiOverlayDialogControllerViews::GetActiveOverlayWebView()
    const {
  auto* elements = BrowserElementsViews::From(browser());
  if (!elements) {
    return nullptr;
  }
  return elements->GetViewAs<views::WebView>(kAiOverlayDialogWebViewElementId);
}

void AiOverlayDialogControllerViews::ShowOverlay() {
  views::WebView* overlay_web_view = GetActiveOverlayWebView();
  if (!overlay_web_view) {
    return;
  }

  views::WebContentsSetBackgroundColor::CreateForWebContentsWithColor(
      overlay_web_view->GetWebContents(), SK_ColorTRANSPARENT);
#if BUILDFLAG(IS_MAC)
  ChromeRenderWidgetHostViewMacDelegateOptions::Set(
      overlay_web_view->GetWebContents(),
      ChromeRenderWidgetHostViewMacDelegateOptions::BrowserUIDefaults());
#endif  // BUILDFLAG(IS_MAC)

  webui::SetBrowserWindowInterface(overlay_web_view->GetWebContents(),
                                   browser());
  extensions::SetViewType(overlay_web_view->GetWebContents(),
                          extensions::mojom::ViewType::kComponent);
  overlay_web_view->GetWebContents()->SetDelegate(this);

  overlay_web_view->LoadInitialURL(
      GURL(chrome::kChromeUIAiOverlayDialogUntrustedURL));

  overlay_web_view->SetVisible(true);
  overlay_web_view->InvalidateLayout();
  overlay_web_view->parent()->InvalidateLayout();

  if (overlay_web_view->GetWidget()) {
    overlay_web_view->GetWidget()->LayoutRootViewIfNecessary();
  }

  BrowserActions* const browser_actions = BrowserActions::From(browser());
  if (auto* action_item = actions::ActionManager::Get().FindAction(
          kActionShowAiOverlayDialog,
          browser_actions ? browser_actions->root_action_item() : nullptr)) {
    action_item->SetImage(ui::ImageModel::FromVectorIcon(
        features::IsRoundedIconsEnabled() ? vector_icons::kPauseFilledIcon
                                          : vector_icons::kPauseOldIcon,
        ui::kColorIcon, ui::SimpleMenuModel::kDefaultIconSize));
    action_item->SetProperty(kActionAiOverlayActiveKey, true);
  }

  // Update the action state to ensure the toolbar button prevents overflow when
  // the dialog is active.
  // AiOverlayDialogPageHandlerTest drives this with a
  // MockBrowserWindowInterface whose GetWindow() is unstubbed, so there is no
  // window to ask.
  BrowserWindow* const browser_window = BrowserWindow::FromBrowser(browser());
  if (auto* pinned_actions = browser_window
                                 ? browser_window->GetPinnedToolbarActions()
                                 : nullptr) {
    pinned_actions->UpdateActionState(kActionShowAiOverlayDialog,
                                      /*is_active=*/true);
  }
}

void AiOverlayDialogControllerViews::CloseOverlay() {
  views::WebView* overlay_web_view = GetActiveOverlayWebView();
  if (overlay_web_view) {
    overlay_web_view->SetVisible(false);
  }

  BrowserActions* const browser_actions = BrowserActions::From(browser());
  if (auto* action_item = actions::ActionManager::Get().FindAction(
          kActionShowAiOverlayDialog,
          browser_actions ? browser_actions->root_action_item() : nullptr)) {
    action_item->SetImage(ui::ImageModel::FromVectorIcon(
        features::IsRoundedIconsEnabled() ? vector_icons::kMicFilledIcon
                                          : vector_icons::kMicOldIcon,
        ui::kColorIcon, ui::SimpleMenuModel::kDefaultIconSize));
    action_item->SetProperty(kActionAiOverlayActiveKey, false);
  }

  // Update the action state to ensure the toolbar button prevents overflow when
  // the dialog is active.
  // AiOverlayDialogPageHandlerTest drives this with a
  // MockBrowserWindowInterface whose GetWindow() is unstubbed, so there is no
  // window to ask.
  BrowserWindow* const browser_window = BrowserWindow::FromBrowser(browser());
  if (auto* pinned_actions = browser_window
                                 ? browser_window->GetPinnedToolbarActions()
                                 : nullptr) {
    pinned_actions->UpdateActionState(kActionShowAiOverlayDialog,
                                      /*is_active=*/false);
  }
}

bool AiOverlayDialogControllerViews::IsOverlayShowing() const {
  views::WebView* overlay_web_view = GetActiveOverlayWebView();
  return overlay_web_view != nullptr && overlay_web_view->GetVisible();
}

void AiOverlayDialogControllerViews::ResizeDueToAutoResize(
    content::WebContents* source,
    const gfx::Size& new_size) {
  views::WebView* overlay_web_view = GetActiveOverlayWebView();
  if (overlay_web_view && overlay_web_view->GetWebContents() == source) {
    overlay_web_view->SetPreferredSize(new_size);
  }
}

}  // namespace ttc
