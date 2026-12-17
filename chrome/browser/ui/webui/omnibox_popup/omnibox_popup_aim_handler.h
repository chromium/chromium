// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_OMNIBOX_POPUP_OMNIBOX_POPUP_AIM_HANDLER_H_
#define CHROME_BROWSER_UI_WEBUI_OMNIBOX_POPUP_OMNIBOX_POPUP_AIM_HANDLER_H_

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/ui/contextual_search/searchbox_context_data.h"
#include "chrome/browser/ui/webui/omnibox_popup/mojom/omnibox_popup_aim.mojom.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_web_ui_controller.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "third_party/omnibox_proto/input_type.pb.h"

class OmniboxAimPopupWebUIContent;

namespace content {
class WebContents;
}

namespace gfx {
class Point;
}

class OmniboxPopupAimHandler : public omnibox_popup_aim::mojom::PageHandler {
 public:
  OmniboxPopupAimHandler(
      mojo::PendingReceiver<omnibox_popup_aim::mojom::PageHandler> receiver,
      mojo::PendingRemote<omnibox_popup_aim::mojom::Page> page,
      content::WebContents* web_contents);

  OmniboxPopupAimHandler(const OmniboxPopupAimHandler&) = delete;
  OmniboxPopupAimHandler& operator=(const OmniboxPopupAimHandler&) = delete;

  ~OmniboxPopupAimHandler() override;

  // Sets the embedder. If the popup was shown before the page created this
  // handler, also sends that show to the page.
  void set_embedder(base::WeakPtr<TopChromeWebUIController::Embedder> embedder);

  // omnibox_popup_aim::mojom::PageHandler:
  // Forwards a close event from the page to the browser with the current input.
  void RequestClose(const std::string& input) override;
  void ShowContextMenu(const gfx::Point& point) override;
  void ExecuteContextMenuInputAction(omnibox::InputType input_type) override;

  // Draft text from the most recent `RequestClose()`, drained by
  // `OmniboxAimPopupWebUIContent::CloseUI()`.
  const std::string& cached_draft_text() const { return cached_draft_text_; }
  void clear_cached_draft_text() { cached_draft_text_.clear(); }

  // Forwards an `OnPopupShown()` call to the page.
  void OnPopupShown(std::unique_ptr<SearchboxContextData::Context> context);

  // Sets whether the context should be preserved when the popup is closed. This
  // value is reset to false when the popup is shown again.
  void SetPreserveContextOnClose(bool preserve_context_on_close);

  // Whether the page keeps its context on the next close. Mirrors the page,
  // which resets it when the popup is shown or context is added.
  bool preserve_context_on_close() const { return preserve_context_on_close_; }

  // Forwards a `ClearPopup()` call to the page. `callback` is called
  // with the final input text from the page and whether a query was submitted
  // from the page since it was last shown.
  void ClearPopup(base::OnceCallback<void(const std::string&, bool)> callback);

  // Forwards an `AddContext()` call to the page. This call is intended to be
  // used to notify the page that searchbox context has been added.
  void AddContext(std::unique_ptr<SearchboxContextData::Context> context);

  // Forwards a `FocusInput()` call to the page.
  void FocusInput();

  // Forwards an `OnContextMenuClosed()` call to the page.
  void OnContextMenuClosed();

 protected:
  virtual OmniboxAimPopupWebUIContent* GetAimPopupContent();

 private:
  mojo::Receiver<omnibox_popup_aim::mojom::PageHandler> receiver_;
  mojo::Remote<omnibox_popup_aim::mojom::Page> page_;
  raw_ptr<content::WebContents> web_contents_;
  base::WeakPtr<TopChromeWebUIController::Embedder> embedder_;
  std::string cached_draft_text_;
  bool preserve_context_on_close_ = false;
};

#endif  // CHROME_BROWSER_UI_WEBUI_OMNIBOX_POPUP_OMNIBOX_POPUP_AIM_HANDLER_H_
