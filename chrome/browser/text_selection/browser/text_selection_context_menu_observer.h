// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TEXT_SELECTION_BROWSER_TEXT_SELECTION_CONTEXT_MENU_OBSERVER_H_
#define CHROME_BROWSER_TEXT_SELECTION_BROWSER_TEXT_SELECTION_CONTEXT_MENU_OBSERVER_H_

#include <memory>
#include <optional>
#include <string>

#include "base/callback_list.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/text_selection/selection_classifier.h"
#include "components/renderer_context_menu/render_view_context_menu_observer.h"
#include "content/public/browser/weak_document_ptr.h"

class RenderViewContextMenuProxy;

namespace content {
class RenderFrameHost;
class WebContents;
}  // namespace content

namespace tabs {
class TabInterface;
}  // namespace tabs

namespace text_selection {

// Context-menu observer that appends the primary classified text-selection
// action (e.g., "Copy 6:00 AM PST") to `RenderViewContextMenu`. Reads the
// cached match from `TextSelectionActionTabHelper`, or inserts a hidden
// placeholder and updates it dynamically if classification is still in flight.
class TextSelectionContextMenuObserver : public RenderViewContextMenuObserver {
 public:
  static std::unique_ptr<TextSelectionContextMenuObserver> Create(
      RenderViewContextMenuProxy* proxy);

  TextSelectionContextMenuObserver(const TextSelectionContextMenuObserver&) =
      delete;
  TextSelectionContextMenuObserver& operator=(
      const TextSelectionContextMenuObserver&) = delete;
  ~TextSelectionContextMenuObserver() override;

  // RenderViewContextMenuObserver:
  void InitMenu(const content::ContextMenuParams& params) override;
  bool IsCommandIdSupported(int command_id) override;
  bool IsCommandIdEnabled(int command_id) override;
  void ExecuteCommand(int command_id) override;
  void OnMenuClosed() override;

  // Returns whether `command_id` should currently be visible in the menu. Used
  // by `RenderViewContextMenu::IsCommandIdVisible` so in-flight placeholders
  // remain hidden until classification finishes without calling
  // `UpdateMenuItem` before `ToolkitDelegateViews::Init` runs.
  bool IsCommandIdVisible(int command_id) const;

 private:
  explicit TextSelectionContextMenuObserver(RenderViewContextMenuProxy& proxy);

  void ClearPendingClassification();

  // Verifies that the document pinned during `InitMenu()` is still active on
  // the primary page of `web_contents_` and returns its `RenderFrameHost`.
  content::RenderFrameHost* ResolveOriginatingSourceFrame() const;

  // Builds and caches the primary action for `match`, returning the raw
  // unescaped menu label.
  std::optional<std::u16string> TryActivatePrimaryAction(
      tabs::TabInterface& tab,
      const ClassifiedSelection& match);
  void OnClassificationComplete();

  const raw_ref<RenderViewContextMenuProxy> proxy_;
  bool initialized_ = false;
  base::WeakPtr<content::WebContents> web_contents_;
  content::WeakDocumentPtr source_document_;
  std::u16string pending_selection_text_;
  std::optional<ClassifiedSelection> matched_selection_;
  base::CallbackListSubscription classification_subscription_;
  base::WeakPtrFactory<TextSelectionContextMenuObserver> weak_factory_{this};
};

}  // namespace text_selection

#endif  // CHROME_BROWSER_TEXT_SELECTION_BROWSER_TEXT_SELECTION_CONTEXT_MENU_OBSERVER_H_
