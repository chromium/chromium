// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_TAB_PICKER_GLIC_TAB_PICKER_UI_H_
#define CHROME_BROWSER_GLIC_TAB_PICKER_GLIC_TAB_PICKER_UI_H_

#include <cstdint>
#include <memory>
#include <string>

#include "base/callback_list.h"
#include "base/containers/flat_set.h"
#include "base/containers/span.h"
#include "base/functional/callback_forward.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/glic/tab_picker/glic_tab_picker.mojom.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/webui_config.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "ui/webui/mojo_web_ui_controller.h"

namespace content {
class BrowserContext;
class WebContents;
class WebUI;
}  // namespace content

namespace glic {

class GlicTabPickerPageHandler;
class GlicTabPickerUI;

// Delegate interface bridging the chrome://glic-tab-picker WebUI to its modal
// host without coupling the WebUI to any specific tab-sharing backend.
class GlicTabPickerDelegate {
 public:
  virtual ~GlicTabPickerDelegate() = default;

  virtual tabs::TabHandle GetHostTabHandle() const = 0;
  virtual const base::flat_set<tabs::TabHandle>& GetExcludedTabs() const = 0;
  virtual std::u16string GetHeadingText() const = 0;
  virtual std::u16string GetPrivacyNoteText() const = 0;

  // Returns all tab handles currently selected in the backing store.
  virtual base::flat_set<tabs::TabHandle> GetSelectedTabs() const = 0;

  // Returns the maximum total number of selected tabs allowed by the backing
  // store (including any hidden or excluded tabs).
  virtual uint32_t GetMaxSelectedTabs() const = 0;

  // Registers a callback invoked when the backing store's selected tabs change
  // externally.
  virtual base::CallbackListSubscription AddSelectionChangedCallback(
      base::RepeatingClosure callback) = 0;

  // Applies the user's confirmed selection delta: deselects `tabs_to_deselect`
  // first (freeing capacity) and then selects `tabs_to_select`.
  virtual void ApplySelectionChanges(
      base::span<const tabs::TabHandle> tabs_to_deselect,
      base::span<const tabs::TabHandle> tabs_to_select) = 0;

  virtual void CloseModal() = 0;
};

class GlicTabPickerUIConfig
    : public content::DefaultWebUIConfig<GlicTabPickerUI> {
 public:
  GlicTabPickerUIConfig();
  ~GlicTabPickerUIConfig() override;

  // content::WebUIConfig:
  bool IsWebUIEnabled(content::BrowserContext* browser_context) override;
};

// MojoWebUIController for chrome://glic-tab-picker/.
class GlicTabPickerUI : public ui::MojoWebUIController,
                        public tab_picker::mojom::PageHandlerFactory {
 public:
  // Associates `delegate` with `contents` so reloads of the modal WebUI
  // preserve access to the host modal delegate.
  static void SetDelegateForWebContents(
      content::WebContents* contents,
      base::WeakPtr<GlicTabPickerDelegate> delegate);

  explicit GlicTabPickerUI(content::WebUI* web_ui);
  GlicTabPickerUI(const GlicTabPickerUI&) = delete;
  GlicTabPickerUI& operator=(const GlicTabPickerUI&) = delete;
  ~GlicTabPickerUI() override;

  void Initialize(base::WeakPtr<GlicTabPickerDelegate> delegate);

  void BindInterface(
      mojo::PendingReceiver<tab_picker::mojom::PageHandlerFactory> receiver);

 private:
  // tab_picker::mojom::PageHandlerFactory:
  void CreatePageHandler(
      mojo::PendingRemote<tab_picker::mojom::Page> page,
      mojo::PendingReceiver<tab_picker::mojom::PageHandler> handler) override;

  base::WeakPtr<GlicTabPickerDelegate> delegate_;
  std::unique_ptr<GlicTabPickerPageHandler> page_handler_;
  mojo::Receiver<tab_picker::mojom::PageHandlerFactory> page_factory_receiver_{
      this};

  WEB_UI_CONTROLLER_TYPE_DECL();
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_TAB_PICKER_GLIC_TAB_PICKER_UI_H_
