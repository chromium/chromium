// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/omnibox/omnibox_full_popup_webui_content.h"

#include <memory>
#include <utility>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/omnibox/ai_mode_page_action_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_content_delegate.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_presenter_delegate.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/contextual_searchbox_handler.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_handler.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_ui.h"
#include "chrome/browser/ui/webui/top_chrome/webui_contents_wrapper.h"
#include "chrome/common/webui_url_constants.h"
#include "content/public/browser/focused_node_details.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "third_party/blink/public/common/context_menu_data/edit_flags.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/menus/simple_menu_model.h"
#include "ui/touch_selection/touch_editing_controller.h"
#include "ui/views/style/typography.h"
#include "ui/views/style/typography_provider.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"

DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(OmniboxFullPopupWebUIContent,
                                      kContentElementId);

OmniboxFullPopupWebUIContent::OmniboxFullPopupWebUIContent(
    OmniboxPopupContentDelegate* content_delegate,
    OmniboxPopupContentSizer* sizer,
    OmniboxPopupContentConfig config,
    LocationBar* location_bar,
    OmniboxController* controller)
    : OmniboxFullPopupWebUIContent(content_delegate,
                                   sizer,
                                   config,
                                   location_bar,
                                   controller,
                                   /*contents=*/nullptr) {}

OmniboxFullPopupWebUIContent::OmniboxFullPopupWebUIContent(
    OmniboxPopupContentDelegate* content_delegate,
    OmniboxPopupContentSizer* sizer,
    OmniboxPopupContentConfig config,
    LocationBar* location_bar,
    OmniboxController* controller,
    std::unique_ptr<ContentsWrapper> contents)
    : OmniboxPopupWebUIContent(content_delegate,
                               sizer,
                               config,
                               location_bar,
                               controller,
                               /*include_location_bar_cutout=*/false,
                               /*wants_focus=*/true,
                               /*set_content_url=*/false,
                               std::move(contents)),
      OmniboxContextMenuMixin<ui::SimpleMenuModel::Delegate>(location_bar,
                                                             controller) {
  SetProperty(views::kElementIdentifierKey, kContentElementId);
  SetContentURL(chrome::kChromeUIOmniboxPopupURL);
}

OmniboxFullPopupWebUIContent::~OmniboxFullPopupWebUIContent() = default;

bool OmniboxFullPopupWebUIContent::EscClosesUI() const {
  // ESC handling is performed by WebUI rather than by native C++.
  return false;
}

void OmniboxFullPopupWebUIContent::ShowUI() {
  OmniboxPopupWebUIContent::ShowUI();
  // `OnClearCallback()` never runs if the page went away before replying.
  clear_in_flight_ = false;
}

void OmniboxFullPopupWebUIContent::Clear() {
  CancelPendingContextMenuRequest();
  if (auto* handler = popup_handler()) {
    clear_in_flight_ = true;
    handler->ClearPopup(
        base::BindOnce(&OmniboxFullPopupWebUIContent::OnClearCallback,
                       weak_ptr_factory_.GetWeakPtr()));
  } else {
    Detach();
  }
}

void OmniboxFullPopupWebUIContent::OnClearCallback() {
  clear_in_flight_ = false;
  Detach();
}

bool OmniboxFullPopupWebUIContent::CanReleaseContentsWrapper() {
  // A draft keeps the full popup open on blur, and belongs to this window.
  if (clear_in_flight_ || pending_context_menu_request_ ||
      controller()->edit_model()->HasDraft() ||
      !OmniboxPopupWebUIContent::CanReleaseContentsWrapper()) {
    return false;
  }
  // Keep a full popup in this window while the omnibox is focused and
  // `BindWindowSession()` is waiting for the renderer to report handler
  // readiness, so another window's hide-trimming does not destroy it
  // mid-handoff. Checking `popup_handler()` ensures this only pins an active
  // `BindWindowSession()` round-trip (started by
  // `OmniboxPopupWindowSession::CreateHandlersFor()`), not a page whose session
  // never bound. The base check above guarantees `contents_wrapper()` and its
  // WebUI controller are non-null.
  if (controller()->edit_model()->has_focus()) {
    OmniboxPopupUI* webui_controller = contents_wrapper()->GetWebUIController();
    if (webui_controller->popup_handler() &&
        !webui_controller->is_popup_handler_ready()) {
      return false;
    }
  }
  return true;
}

// TODO(b/504668887): If necessary, copy `OmniboxAimPopupWebUIContent::Clear()`
// implementation here to deal with tab state restoration issue(s) when the user
// creates a new tab while there's an in-progress text input in the popup.

std::string_view OmniboxFullPopupWebUIContent::GetMetricPrefix() const {
  return "Omnibox.Popup.FullWebUI";
}

// TODO(b/504669142): If necessary, copy
// `OmniboxAimPopupWebUIContent::UpdateLocationBarFocusForScreenReader()`
// implementation to here to deal with potential popup focus issue(s) when a
// screenreader is being used.

bool OmniboxFullPopupWebUIContent::RequestContextMenu(
    const gfx::Point& screen_point,
    ui::mojom::MenuSourceType source_type) {
  if (!GetWrappedWebContents()) {
    return false;
  }

  pending_context_menu_request_ = ContextMenuRequest{screen_point, source_type};
  ShowPendingContextMenuIfReady();
  return true;
}

void OmniboxFullPopupWebUIContent::OnPopupWidgetActivationChanged(bool active) {
  if (!pending_context_menu_request_) {
    return;
  }
  if (active) {
    ShowPendingContextMenuIfReady();
  } else {
    CancelPendingContextMenuRequest();
  }
}

void OmniboxFullPopupWebUIContent::OnPopupWidgetPresentedChanged(
    bool presented) {
  popup_presented_ = presented;
  if (presented) {
    ShowPendingContextMenuIfReady();
  }
}

void OmniboxFullPopupWebUIContent::CancelPendingContextMenuRequest() {
  pending_context_menu_request_.reset();
}

void OmniboxFullPopupWebUIContent::OnFocusChangedInPage(
    const content::FocusedNodeDetails& details) {
  if (pending_context_menu_request_ &&
      details.editable_level != content::EditableLevel::kNotEditable) {
    ShowPendingContextMenuIfReady();
  }
}

void OmniboxFullPopupWebUIContent::UpdateAimButtonVisibility() {
  auto* controller = contents_wrapper()->GetWebUIController();
  if (auto* handler = controller ? controller->omnibox_handler() : nullptr) {
    // Compute visibility from the omnibox state rather than reading the Views
    // AIM chip. During a tab change, the popup is shown before the location
    // bar's page action container is rebound to the new tab, so the chip still
    // reflects the deactivated previous tab and would report hidden, briefly
    // hiding the AIM button on new tab creation.
    handler->SetAimButtonVisible(
        omnibox::AiModePageActionController::ShouldShowPageAction(
            location_bar()->GetProfile(), *location_bar()));
  }
}

void OmniboxFullPopupWebUIContent::DidFirstVisuallyNonEmptyPaint() {
  // The host's `CompletedFirstVisuallyNonEmptyPaint()` turns true with this
  // paint, so let `LocationBarView` drop its native focus ring.
  if (auto* delegate = presenter_delegate()) {
    delegate->OnPopupFirstVisuallyNonEmptyPaint();
  }
}

void OmniboxFullPopupWebUIContent::ShowPendingContextMenuIfReady() {
  // Query top-level activation: when hosted in `LocationBarView` in macOS
  // fullscreen, `GetWidget()` is a non-activatable overlay widget.
  views::Widget* widget = GetWidget();
  views::Widget* top_level = widget ? widget->GetTopLevelWidget() : nullptr;
  if (!pending_context_menu_request_ || !top_level || !top_level->IsActive()) {
    return;
  }

  content::WebContents* web_contents = GetWrappedWebContents();
  content::RenderFrameHost* frame =
      web_contents ? web_contents->GetPrimaryMainFrame() : nullptr;
  content::RenderWidgetHost* host =
      frame ? frame->GetRenderWidgetHost() : nullptr;
  // Wait until the WebUI `<input>` is focused in Blink so `ContextMenuParams`
  // is editable.
  if (!host || frame->GetFocusedEditableLevel() ==
                   content::EditableLevel::kNotEditable) {
    return;
  }

#if BUILDFLAG(IS_MAC)
  // The native menu's nested run loop holds back the popup's first frame
  // until the menu closes, so wait for that frame before showing the menu.
  if (!popup_presented_) {
    return;
  }
#endif

  const ContextMenuRequest request = *pending_context_menu_request_;
  CancelPendingContextMenuRequest();
  // Convert now that the popup is positioned.
  gfx::Point point = request.screen_point;
  views::View::ConvertPointFromScreen(this, &point);
  host->ShowContextMenuAtPoint(point, request.source_type);
}

// Override of WebUIContentsWrapper::Host::HandleContextMenu. This mirrors
// content::WebContentsDelegate::HandleContextMenu, which is called by the
// WebContentsImpl to allow the delegate to handle the context menu if desired.
// Returning true means the context menu request was handled (and thus
// the caller suppresses their own context menu). Returning false allows
// the default context menu to be shown.
bool OmniboxFullPopupWebUIContent::HandleContextMenu(
    content::RenderFrameHost& render_frame_host,
    const content::ContextMenuParams& params) {
  if (!params.is_editable) {
    return true;
  }

  // Fetch clipboard text asynchronously and store it before showing the menu.
  PrepareToShowContextMenu(
      base::BindOnce(&OmniboxFullPopupWebUIContent::ShowContextMenuComplete,
                     weak_ptr_factory_.GetWeakPtr(), params));
  return true;
}

void OmniboxFullPopupWebUIContent::ShowContextMenuComplete(
    const content::ContextMenuParams& params) {
  params_ = params;

  menu_runner_.reset();
  menu_model_ = std::make_unique<ui::SimpleMenuModel>(this);

  content::WebContents* web_contents = GetWebContents();
  AddTextfieldItems(web_contents ? web_contents->GetWeakPtr()
                                 : base::WeakPtr<content::WebContents>(),
                    params, menu_model_.get());
  AddOmniboxSpecificItems(menu_model_.get());

  menu_runner_ = std::make_unique<views::MenuRunner>(
      menu_model_.get(),
      views::MenuRunner::HAS_MNEMONICS | views::MenuRunner::CONTEXT_MENU);

  gfx::Point screen_point(params.x, params.y);
  views::View::ConvertPointToScreen(this, &screen_point);

  menu_runner_->RunMenuAt(GetWidget(), /*button_controller=*/nullptr,
                          gfx::Rect(screen_point, gfx::Size()),
                          views::MenuAnchorPosition::kTopLeft,
                          params.source_type);
}

void OmniboxFullPopupWebUIContent::ExecuteCommand(int command_id,
                                                  int event_flags) {
  if (HandleExecuteCommand(command_id, event_flags)) {
    return;
  }
  content::WebContents* web_contents = GetWebContents();
  if (!web_contents) {
    return;
  }
  HandleExecuteTextEditingCommandOnWebContents(web_contents, command_id,
                                               event_flags);
}

bool OmniboxFullPopupWebUIContent::GetAcceleratorForCommandId(
    int command_id,
    ui::Accelerator* accelerator) const {
  return HandleGetAcceleratorForCommandId(command_id, accelerator);
}

bool OmniboxFullPopupWebUIContent::IsContextMenuForReadOnlyOmnibox() const {
  return !params_.is_editable;
}

const gfx::FontList& OmniboxFullPopupWebUIContent::FontListForContextMenu()
    const {
  return views::TypographyProvider::Get().GetFont(views::style::CONTEXT_MENU,
                                                  views::style::STYLE_PRIMARY);
}

bool OmniboxFullPopupWebUIContent::IsContextMenuTextEditingCommandEnabled(
    int command_id) const {
  if (const auto* handler = GetPopupHandler()) {
    if (command_id == views::Textfield::kUndo) {
      return handler->can_undo();
    }
  }
  return HandleIsContextMenuTextEditingCommandEnabled(command_id, params_);
}

views::Widget* OmniboxFullPopupWebUIContent::GetWidgetForTextServices() {
  return GetWidget();
}

const OmniboxPopupHandler* OmniboxFullPopupWebUIContent::GetPopupHandler()
    const {
  const auto* wrapper = contents_wrapper();
  const auto* webui_controller =
      wrapper ? wrapper->GetWebUIController() : nullptr;
  const auto* popup_ui = static_cast<const OmniboxPopupUI*>(webui_controller);
  return popup_ui ? popup_ui->popup_handler() : nullptr;
}

BEGIN_METADATA(OmniboxFullPopupWebUIContent)
END_METADATA
