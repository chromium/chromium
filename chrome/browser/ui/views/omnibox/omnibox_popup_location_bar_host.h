// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_OMNIBOX_OMNIBOX_POPUP_LOCATION_BAR_HOST_H_
#define CHROME_BROWSER_UI_VIEWS_OMNIBOX_OMNIBOX_POPUP_LOCATION_BAR_HOST_H_

#include <memory>
#include <vector>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "build/build_config.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_content_delegate.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_host.h"
#include "ui/views/view.h"
#include "ui/views/view_observer.h"

class LocationBarView;
class OmniboxController;
class OmniboxFullPopupWebUIContent;

namespace gfx {
struct PresentationFeedback;
}  // namespace gfx

namespace views {
class Widget;
}  // namespace views

// An `OmniboxPopupHost` that hosts `OmniboxFullPopupWebUIContent` (the same
// content view the popup widget uses) directly inside `LocationBarView`,
// without a popup widget. The content fills the location bar, while
// `#inputWrapper` in the page pops the suggestions dropdown out of it with the
// Blink Unbounded Element API. `OmniboxPopupViewFullWebUI` keeps the input
// sync, tab state and focus handling; this host shows, hides, sizes and
// focuses the content. Gated behind
// `omnibox::ShouldHostUnboundedOmniboxInLocationBar()`.
class OmniboxPopupLocationBarHost : public OmniboxPopupHost,
                                    public OmniboxPopupContentDelegate,
                                    public views::ViewObserver {
 public:
  OmniboxPopupLocationBarHost(LocationBarView& location_bar,
                              OmniboxController& controller);
  OmniboxPopupLocationBarHost(const OmniboxPopupLocationBarHost&) = delete;
  OmniboxPopupLocationBarHost& operator=(const OmniboxPopupLocationBarHost&) =
      delete;
  ~OmniboxPopupLocationBarHost() override;

  // OmniboxPopupHost:
  void Show() override;
  void Hide() override;
  void RequestFocus() override;
  bool IsShown() const override;
  bool IsBrowserOrPopupActive() override;
  OmniboxPopupWebUIBaseContent* GetWebUIContent() override;
  void OnOmniboxFocused() override {}
  void SetPermissionPromptShowing(bool showing) override;
  bool IsClosePrevented() const override;
  bool CompletedFirstVisuallyNonEmptyPaint() override;
  // No-op: the content fills LocationBarView, so it caches no content height.
  void ResetContentHeightForTabSwitch() override {}
  // Blurs the omnibox, as `OnViewBlurred()` does, and clears views focus from
  // the content.
  void DeactivateAndKillFocus() override;
  // Never defers: the content has no window of its own.
  bool DeferReshowPopup() override;

  // OmniboxPopupContentDelegate:
  bool ShouldReceiveFocus() const override;
  void NotifyEscapeKeyPressed() override {}
  std::unique_ptr<OmniboxPopupDeactivationBlocker> CreateDeactivationBlocker()
      override;
  void OnFileSelectionClosed() override {}

  // OmniboxPopupContentDelegate (SearchboxHandler::Delegate):
  void OnEmbeddedPermissionDialogChanged(
      bool is_showing,
      const gfx::Size& prompt_size) override {}
  OmniboxController* GetOmniboxController() override;

  // views::ViewObserver:
  void OnViewBoundsChanged(views::View* observed_view) override;
  // Runs the Full popup's blur sequence (`OmniboxPopupViewFullWebUI::
  // BlurOmnibox()`) when focus leaves the content, including when the window
  // is deactivated (on Linux, once activation settles; see
  // `BlurIfWindowInactive()`).
  void OnViewBlurred(views::View* observed_view) override;
  // Clears views focus that lands on the content while it's hidden.
  void OnViewFocused(views::View* observed_view) override;

  // Runs the task that `BlurForFocusLoss()` posts after a deactivation blurs
  // the omnibox, so tests can set up the focus state it sees.
  void StoreLocationBarForReactivationForTesting() {
    StoreLocationBarForReactivation();
  }

 private:
  // Returns the top-level widget of `LocationBarView`, or null if there is
  // none.
  views::Widget* GetBrowserWidget();
  // Sizes the content to `LocationBarView`'s local bounds and keeps it above
  // the location bar's other children.
  void UpdateLayout();
  // Blurs the omnibox if it's still focused while views focus is outside it.
  void BlurIfFocusLeftOmnibox();
  // Runs the Full popup's blur sequence for views focus leaving the omnibox.
  void BlurForFocusLoss();
  // Clears views focus and stored focus from the content.
  void ClearFocusFromContent();
  // Clears views focus from the content if it's still focused while hidden.
  void ClearFocusFromHiddenContent();
  // True while views focus is on LocationBarView (the Full WebUI focus proxy
  // that `LocationBarView::FocusLocation()` moves through) or inside the
  // content, and false once focus has moved elsewhere (including to another
  // child of LocationBarView, such as the location icon after Shift+Tab, or to
  // nothing when the window is deactivated).
  bool IsViewsFocusInOmnibox() const;
  // Replaces `content_` as the stored focus view with `LocationBarView` after
  // a deactivation blurred the omnibox, so `FocusManager`'s restore on
  // reactivation lands on `LocationBarView`. If the window was already
  // reactivated, restores focus to `LocationBarView` instead.
  void StoreLocationBarForReactivation();
#if BUILDFLAG(IS_LINUX)
  // Unless focus came back to the omnibox, blurs it once activation has
  // settled after a window deactivation, then stores `LocationBarView` for
  // reactivation in place of `content_`, as `StoreLocationBarForReactivation()`
  // does. Until then `content_` stays visible, so a reactivation that comes
  // first (e.g. `wl_keyboard::enter` right after a Wayland compositor grab)
  // restores focus to it. Keeps the omnibox focused, and checks again whenever
  // the browser window's activation state changes, while the window paints as
  // active with no widget in its tree active; see
  // `OmniboxPopupViewFullWebUI::ShouldDeferBlurForBrowserPaintAsActive()`.
  void BlurIfWindowInactive();
  // Posts `BlurIfWindowInactive()`.
  void BlurIfWindowInactiveSoon();
#endif  // BUILDFLAG(IS_LINUX)
  // Called once the compositor presents the first frame after `Show()`.
  void OnContentPresented(const gfx::PresentationFeedback& feedback);

  const raw_ref<LocationBarView> location_bar_view_;
  const raw_ref<OmniboxController> controller_;

  // Owned by `location_bar_view_`; removed and destroyed in the destructor.
  raw_ptr<OmniboxFullPopupWebUIContent> content_ = nullptr;

  base::ScopedObservation<views::View, views::ViewObserver>
      location_bar_observation_{this};
  base::ScopedObservation<views::View, views::ViewObserver>
      content_observation_{this};

#if BUILDFLAG(IS_LINUX)
  // Subscriptions that call `BlurIfWindowInactiveSoon()` when the browser
  // window's activation state changes after `BlurIfWindowInactive()` kept
  // the omnibox focused. Reset by the next `BlurIfWindowInactive()`.
  std::vector<base::CallbackListSubscription> deferred_blur_subscriptions_;
#endif  // BUILDFLAG(IS_LINUX)

  // Invalidated on `Hide()` to drop a pending presentation callback.
  base::WeakPtrFactory<OmniboxPopupLocationBarHost> presentation_weak_factory_{
      this};

  base::WeakPtrFactory<OmniboxPopupLocationBarHost> weak_factory_{this};
};

#endif  // CHROME_BROWSER_UI_VIEWS_OMNIBOX_OMNIBOX_POPUP_LOCATION_BAR_HOST_H_
