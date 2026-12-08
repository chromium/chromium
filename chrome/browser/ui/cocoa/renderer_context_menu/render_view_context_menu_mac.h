// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_COCOA_RENDERER_CONTEXT_MENU_RENDER_VIEW_CONTEXT_MENU_MAC_H_
#define CHROME_BROWSER_UI_COCOA_RENDERER_CONTEXT_MENU_RENDER_VIEW_CONTEXT_MENU_MAC_H_

#import <Cocoa/Cocoa.h>

#include <memory>

#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/renderer_context_menu/render_view_context_menu.h"
#include "ui/menus/cocoa/text_services_context_menu.h"

// Mac implementation of the context menu display code. Uses a Cocoa NSMenu
// to display the context menu. Internally uses an obj-c object as the
// target of the NSMenu, bridging back to this C++ class.
class RenderViewContextMenuMac : public RenderViewContextMenu,
                                 public ui::TextServicesContextMenu::Delegate {
 public:
  RenderViewContextMenuMac(content::RenderFrameHost& render_frame_host,
                           const content::ContextMenuParams& params,
                           bool is_paste_enabled,
                           bool is_paste_and_match_style_enabled);

  RenderViewContextMenuMac(const RenderViewContextMenuMac&) = delete;
  RenderViewContextMenuMac& operator=(const RenderViewContextMenuMac&) = delete;

  ~RenderViewContextMenuMac() override;

  void Show() override {}

  // SimpleMenuModel::Delegate:
  bool IsCommandIdChecked(int command_id) const override;
  bool IsCommandIdEnabled(int command_id) const override;
  void MenuClosed(ui::SimpleMenuModel* source) override;

  // TextServicesContextMenu::Delegate:
  std::u16string_view GetSelectedText() const override;
  bool IsTextDirectionEnabled(
      base::i18n::TextDirection direction) const override;
  bool IsTextDirectionChecked(
      base::i18n::TextDirection direction) const override;
  void UpdateTextDirection(base::i18n::TextDirection direction) override;

  // Adds menu to the platform's toolkit.
  void InitToolkitMenu();

 protected:
  friend class ToolkitDelegateMacCocoa;

  // Cancels the menu.
  virtual void CancelToolkitMenu() {}
  // Updates the status and text of the specified context-menu item.
  virtual void UpdateToolkitMenuItem(int command_id,
                                     bool enabled,
                                     bool hidden,
                                     const std::u16string& title) {}

  // RenderViewContextMenu:
  bool ExecPlatformCommand(int command_id, int event_flags) override;
  void AppendPlatformEditableItems() override;

  // Returns true if an active permission prompt is present, or if the
  // WebContents cannot be resolved.
  bool HasActivePermissionPrompt() const;
  // Returns the WebContents associated with this menu, or nullptr if it has
  // been destroyed.
  content::WebContents* ResolveWebContents();
  // Starts observing PermissionRequestManager to cancel the menu if a
  // permission prompt is added or the tab becomes inactive.
  void StartObservingPermissionPrompts();
  // Starts observing PermissionRequestManager and returns a runner that stops
  // observation when it goes out of scope.
  [[nodiscard]] base::ScopedClosureRunner
  StartObservingPermissionPromptsScoped();
  // Stops observing PermissionRequestManager.
  void StopObservingPermissionPrompts();

 private:
  class PermissionPromptObserver;

  // Handler for the "Look Up" menu item.
  void LookUpInDictionary();

  // Handler for the "Remove from Dictionary" menu item.
  void RemoveFromDictionary();

  // Returns the ContextMenuParams value associated with |direction|.
  int ParamsForTextDirection(base::i18n::TextDirection direction) const;

  // The context menu that adds and handles Speech and BiDi.
  ui::TextServicesContextMenu text_services_context_menu_;

  // The word under the cursor that the user has manually added to their
  // dictionary. This will be empty if the word is not in the user dictionary.
  std::u16string user_added_word_;

  base::WeakPtr<content::WebContents> web_contents_;
  std::unique_ptr<PermissionPromptObserver> permission_prompt_observer_;

  base::WeakPtrFactory<RenderViewContextMenuMac> weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_UI_COCOA_RENDERER_CONTEXT_MENU_RENDER_VIEW_CONTEXT_MENU_MAC_H_
