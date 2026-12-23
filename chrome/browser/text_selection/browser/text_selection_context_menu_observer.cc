// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/text_selection/browser/text_selection_context_menu_observer.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/memory/ptr_util.h"
#include "base/strings/string_util.h"
#include "base/types/optional_ref.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/text_selection/browser/primary_selection_action.h"
#include "chrome/browser/text_selection/browser/selection_action_provider.h"
#include "chrome/browser/text_selection/browser/text_selection_action_tab_helper.h"
#include "chrome/browser/text_selection/features.h"
#include "components/renderer_context_menu/render_view_context_menu_proxy.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/context_menu_params.h"
#include "content/public/browser/page.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/accelerators/menu_label_accelerator_util.h"

namespace text_selection {

// static
std::unique_ptr<TextSelectionContextMenuObserver>
TextSelectionContextMenuObserver::Create(RenderViewContextMenuProxy* proxy) {
  if (!base::FeatureList::IsEnabled(features::kTextSelectionActions) ||
      !proxy) {
    return nullptr;
  }
  content::WebContents* web_contents = proxy->GetWebContents();
  if (!web_contents || web_contents->IsBeingDestroyed()) {
    return nullptr;
  }
  tabs::TabInterface* tab =
      tabs::TabInterface::MaybeGetFromContents(web_contents);
  if (!TextSelectionActionTabHelper::From(tab)) {
    return nullptr;
  }
  return base::WrapUnique(new TextSelectionContextMenuObserver(*proxy));
}

TextSelectionContextMenuObserver::TextSelectionContextMenuObserver(
    RenderViewContextMenuProxy& proxy)
    : proxy_(proxy) {}

TextSelectionContextMenuObserver::~TextSelectionContextMenuObserver() = default;

void TextSelectionContextMenuObserver::InitMenu(
    const content::ContextMenuParams& params) {
  // Each observer instance belongs to a single menu build; ignore duplicate
  // `InitMenu()` calls to prevent duplicate command IDs in `SimpleMenuModel`.
  if (initialized_) {
    return;
  }
  initialized_ = true;

  content::WebContents* web_contents = proxy_->GetWebContents();
  if (!web_contents || web_contents->IsBeingDestroyed()) {
    return;
  }
  tabs::TabInterface* tab =
      tabs::TabInterface::MaybeGetFromContents(web_contents);
  TextSelectionActionTabHelper* helper =
      TextSelectionActionTabHelper::From(tab);
  if (!tab || !helper) {
    return;
  }

  // Dismiss any visible floating pill and suppress showing it for this
  // selection sequence so it cannot overlap the context menu even when the
  // menu opens on an editable field, link, image, or blank area via keyboard,
  // touch, or accessibility paths.
  base::WeakPtr<TextSelectionContextMenuObserver> weak_this =
      weak_factory_.GetWeakPtr();
  web_contents_ = web_contents->GetWeakPtr();
  helper->DismissUIForCurrentSelection();
  if (!weak_this || !web_contents_ || web_contents_->IsBeingDestroyed()) {
    return;
  }

  if (params.is_editable) {
    return;
  }

  const std::u16string_view trimmed =
      base::TrimWhitespace(params.selection_text, base::TRIM_ALL);
  if (trimmed.empty()) {
    return;
  }

  tab = tabs::TabInterface::MaybeGetFromContents(web_contents_.get());
  helper = TextSelectionActionTabHelper::From(tab);
  if (!tab || !helper) {
    return;
  }

  content::RenderFrameHost* primary_rfh = web_contents_->GetPrimaryMainFrame();
  content::RenderFrameHost* source_rfh = proxy_->GetRenderFrameHost();
  if (!primary_rfh || !primary_rfh->IsActive() || !source_rfh ||
      !source_rfh->IsActive() ||
      &source_rfh->GetPage() != &primary_rfh->GetPage() ||
      !helper->MatchesSelectedDocument(*source_rfh)) {
    return;
  }
  source_document_ = source_rfh->GetWeakDocumentPtr();

  if (helper->HasActiveEntityForSelection(trimmed)) {
    const base::optional_ref<const ClassifiedSelection> match =
        helper->GetCurrentMatch();
    if (match.has_value()) {
      if (std::optional<std::u16string> label =
              TryActivatePrimaryAction(*tab, *match);
          label.has_value()) {
        proxy_->AddMenuItem(IDC_CONTENT_CONTEXT_TEXT_ENTITY_ACTION,
                            ui::EscapeMenuLabelAmpersands(*label));
      }
    }
    return;
  }

  if (helper->IsClassificationInFlightForSelection(trimmed)) {
    pending_selection_text_.assign(trimmed);
    // Do not call `proxy_->UpdateMenuItem()` inside `InitMenu()`: on Views,
    // `ToolkitDelegateViews::Init()` has not initialized `menu_adapter_` yet.
    // Instead, leave `matched_selection_` empty so `IsCommandIdVisible()` hides
    // the placeholder until `OnClassificationComplete()` reveals it safely.
    proxy_->AddMenuItem(IDC_CONTENT_CONTEXT_TEXT_ENTITY_ACTION,
                        std::u16string());
    classification_subscription_ =
        helper->RegisterClassificationCompleteCallback(base::BindRepeating(
            &TextSelectionContextMenuObserver::OnClassificationComplete,
            weak_factory_.GetWeakPtr()));
  }
}

bool TextSelectionContextMenuObserver::IsCommandIdSupported(int command_id) {
  return command_id == IDC_CONTENT_CONTEXT_TEXT_ENTITY_ACTION;
}

bool TextSelectionContextMenuObserver::IsCommandIdEnabled(int command_id) {
  return command_id == IDC_CONTENT_CONTEXT_TEXT_ENTITY_ACTION &&
         matched_selection_.has_value();
}

bool TextSelectionContextMenuObserver::IsCommandIdVisible(
    int command_id) const {
  return command_id == IDC_CONTENT_CONTEXT_TEXT_ENTITY_ACTION &&
         matched_selection_.has_value();
}

void TextSelectionContextMenuObserver::ExecuteCommand(int command_id) {
  if (command_id != IDC_CONTENT_CONTEXT_TEXT_ENTITY_ACTION ||
      !matched_selection_.has_value()) {
    return;
  }
  content::RenderFrameHost* source_rfh = ResolveOriginatingSourceFrame();
  if (!source_rfh) {
    return;
  }
  tabs::TabInterface* tab =
      tabs::TabInterface::MaybeGetFromContents(web_contents_.get());
  if (!tab) {
    return;
  }
  const ClassifiedSelection selection = *matched_selection_;
  ExecutePrimarySelectionAction(*tab, *source_rfh, selection);
}

void TextSelectionContextMenuObserver::OnMenuClosed() {
  // Stop listening for in-flight classification replies once the menu closes.
  // Keep `matched_selection_` and `source_document_` intact in case the
  // platform dispatches `ExecuteCommand` immediately after `MenuClosed`.
  ClearPendingClassification();
}

void TextSelectionContextMenuObserver::ClearPendingClassification() {
  classification_subscription_ = {};
  pending_selection_text_.clear();
}

content::RenderFrameHost*
TextSelectionContextMenuObserver::ResolveOriginatingSourceFrame() const {
  if (!web_contents_ || web_contents_->IsBeingDestroyed()) {
    return nullptr;
  }
  content::RenderFrameHost* primary_rfh = web_contents_->GetPrimaryMainFrame();
  content::RenderFrameHost* source_rfh =
      source_document_.AsRenderFrameHostIfValid();
  if (!primary_rfh || !primary_rfh->IsActive() || !source_rfh ||
      !source_rfh->IsActive() ||
      &source_rfh->GetPage() != &primary_rfh->GetPage()) {
    return nullptr;
  }
  return source_rfh;
}

std::optional<std::u16string>
TextSelectionContextMenuObserver::TryActivatePrimaryAction(
    tabs::TabInterface& tab,
    const ClassifiedSelection& match) {
  std::optional<SelectionAction> action =
      BuildPrimarySelectionAction(tab, match);
  if (!action.has_value() || action->menu_label.empty()) {
    return std::nullopt;
  }
  matched_selection_ = match;
  return std::move(action->menu_label);
}

void TextSelectionContextMenuObserver::OnClassificationComplete() {
  content::RenderFrameHost* source_rfh = ResolveOriginatingSourceFrame();
  if (!source_rfh || pending_selection_text_.empty()) {
    ClearPendingClassification();
    return;
  }
  tabs::TabInterface* tab =
      tabs::TabInterface::MaybeGetFromContents(web_contents_.get());
  TextSelectionActionTabHelper* helper =
      TextSelectionActionTabHelper::From(tab);
  if (!tab || !helper || !helper->MatchesSelectedDocument(*source_rfh)) {
    ClearPendingClassification();
    return;
  }
  if (helper->IsClassificationInFlightForSelection(pending_selection_text_)) {
    return;
  }

  const std::u16string selection_text = std::move(pending_selection_text_);
  ClearPendingClassification();
  if (!helper->HasActiveEntityForSelection(selection_text)) {
    return;
  }
  const base::optional_ref<const ClassifiedSelection> match =
      helper->GetCurrentMatch();
  if (!match.has_value()) {
    return;
  }

  if (std::optional<std::u16string> label =
          TryActivatePrimaryAction(*tab, *match);
      label.has_value()) {
#if BUILDFLAG(IS_MAC)
    // Both `RenderViewContextMenuMacCocoa::UpdateToolkitMenuItem()` and
    // `remote_cocoa::ContextMenuRunner::UpdateMenuItem()` assign `item.title`
    // verbatim without unescaping mnemonics.
    proxy_->UpdateMenuItem(IDC_CONTENT_CONTEXT_TEXT_ENTITY_ACTION,
                           /*enabled=*/true, /*hidden=*/false, *label);
#else
    proxy_->UpdateMenuItem(IDC_CONTENT_CONTEXT_TEXT_ENTITY_ACTION,
                           /*enabled=*/true, /*hidden=*/false,
                           ui::EscapeMenuLabelAmpersands(*label));
#endif
  }
}

}  // namespace text_selection
