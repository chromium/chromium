// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_SERVICE_GLIC_UI_EMBEDDER_H_
#define CHROME_BROWSER_GLIC_SERVICE_GLIC_UI_EMBEDDER_H_

#include <memory>

#include "base/memory/weak_ptr.h"
#include "build/build_config.h"
#include "chrome/browser/glic/host/glic.mojom-forward.h"
#include "chrome/browser/glic/host/host.h"
#include "chrome/browser/glic/public/glic_close_options.h"
#include "chrome/browser/glic/service/glic_ui_types.h"

#if !BUILDFLAG(IS_ANDROID)
class BrowserWindowInterface;

namespace views {
class View;
}
#endif

namespace tabs {
class TabInterface;
}

namespace glic {

class GlicUiEmbedder {
 public:
  class Delegate {
   public:
    virtual ~Delegate() = default;
    virtual void OnEmbedderWindowActivationChanged(bool has_focus) = 0;
    virtual void SwitchConversation(
        const ShowOptions& options,
        glic::mojom::ConversationInfoPtr info,
        mojom::WebClientHandler::SwitchConversationCallback callback) = 0;
    // Called by the embedder after it closes. This method will by called by
    // GlicInstanceImpl on behalf of embedders closed by being destroyed when
    // the become inactive.
    virtual void DidCloseFor(EmbedderKey key, EmbedderCloseReason reason) = 0;
    // Called before DidCloseFor() when the user closed the panel (close
    // button, Esc) or switched to another tab in `window`. Closes the user
    // didn't cause, e.g. a conversation switch or another side panel replacing
    // Glic, are not reported. `closed_by_user` is true for the close button,
    // Esc or closing the tab, and false for a tab switch.
    virtual void OnUserLeftPanel(BrowserWindowInterface& window,
                                 bool closed_by_user) {}
    virtual Host& host() = 0;
    virtual void Show(ShowOptions options) = 0;
    // Returns true while automatic embedder activation (e.g. tab/window switch
    // reshowing an inactive side panel) is suppressed in favor of an explicit
    // `Show()` call.
    virtual bool IsAutomaticActivationSuppressed() const = 0;
    // Closes the side panel UI and opens the floating UI for this instance.
    virtual void Detach(tabs::TabInterface& tab) = 0;
    // Closes the floating UI for this instance and opens the side panel UI.
    // If `tab` is valid, it attaches to that specific tab. If `tab` is
    // invalid (e.g., the source tab was closed), it may fall back to
    // another available embedder if kGlicOrphanedReattachment is enabled.
    // This should only be called from GlicFloatingUi.
    virtual void Attach(tabs::TabHandle tab) = 0;
    // Called after the value of GetPanelState() changes.
    virtual void UpdatePanelState() = 0;
    // Called when the user accepts the native FRE.
    virtual void AcceptNativeFre() = 0;
  };

  virtual ~GlicUiEmbedder() = default;

  // Returns the Host::EmbedderDelegate if this embedder uses one.
  virtual Host::EmbedderDelegate* GetHostEmbedderDelegate() = 0;

  // Show the glic UI for this embedder. Do nothing if the embedder is
  // currently showing. Show will be called when switching from an inactive to
  // active embedder.
  virtual void Show(const ShowOptions& options) = 0;

  // Transitions an already-open embedder to display the native FRE UI.
  virtual void ShowNativeFre() = 0;

  // Returns true if the embedder is strictly visible.
  virtual bool IsShowing() const = 0;

  // Returns true if the embedder is visible or backgrounded (but not closed).
  // Note: For side panels, this can mean it's currently visible, or it
  // will be automatically shown when its tab is activated.
  virtual bool IsShowingOrBackgrounded() const = 0;

  // Close the glic UI (keeps webclient alive for now)
  virtual void Close(const CloseOptions& options) = 0;

  // Focus embedder's webcontents.
  virtual void Focus() = 0;
  virtual bool HasFocus() = 0;

#if !BUILDFLAG(IS_ANDROID)
  // Returns the view, if there is one.
  virtual base::WeakPtr<views::View> GetView() = 0;
#endif

  // Creates the inactive version of this embedder.
  virtual std::unique_ptr<GlicUiEmbedder> CreateInactiveEmbedder() const = 0;

  // Returns the current panel state.
  virtual mojom::PanelState GetPanelState() const = 0;

  // Returns the size of the panel.
  virtual gfx::Size GetPanelSize() = 0;

  // Called after this embedder has been successfully registered in the
  // instance.
  virtual void InitializeAfterRegistration() {}

  virtual std::string DescribeForTesting() = 0;
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_SERVICE_GLIC_UI_EMBEDDER_H_
