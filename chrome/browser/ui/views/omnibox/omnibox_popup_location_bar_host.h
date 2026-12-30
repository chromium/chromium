// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_OMNIBOX_OMNIBOX_POPUP_LOCATION_BAR_HOST_H_
#define CHROME_BROWSER_UI_VIEWS_OMNIBOX_OMNIBOX_POPUP_LOCATION_BAR_HOST_H_

#include <cstddef>
#include <memory>
#include <string_view>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_multi_source_observation.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_content_delegate.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_host.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_webui_pool_host.h"
#include "content/public/browser/web_contents_observer.h"
#include "ui/views/view.h"
#include "ui/views/view_observer.h"
#include "ui/views/widget/widget_observer.h"

class OmniboxController;
class OmniboxFullPopupWebUIContent;
class OmniboxPopupUI;
class OmniboxPopupWebUIBaseContent;
class OmniboxPopupWebUIPoolClient;
enum class OmniboxPopupState;

template <typename T>
class WebUIContentsWrapperT;

namespace base {
class ScopedClosureRunner;
}  // namespace base

namespace gfx {
class Rect;
struct PresentationFeedback;
}  // namespace gfx

namespace views {
class Widget;
}  // namespace views

// An `OmniboxPopupHost` that hosts `OmniboxFullPopupWebUIContent` (the same
// content view the popup widget uses) directly inside the location bar's view
// (`LocationBarView`, or a view over the WebUI toolbar's location bar), without
// a popup widget. The content fills that view, while `#inputWrapper` in the
// page pops the suggestions dropdown out of it with the Blink Unbounded Element
// API. `OmniboxPopupViewFullWebUI` keeps the input sync, tab state and focus
// handling; this host shows, hides, sizes and focuses the content. Gated behind
// `omnibox::ShouldHostUnboundedOmniboxInLocationBar()`.
class OmniboxPopupLocationBarHost final : public OmniboxPopupHost,
                                          public OmniboxPopupContentDelegate,
                                          public OmniboxPopupWebUIPoolHost,
                                          public LocationBar::Observer,
                                          public content::WebContentsObserver,
                                          public views::ViewObserver,
                                          public views::WidgetObserver {
 public:
  // Creates and initializes an `OmniboxPopupLocationBarHost` hosting the
  // content in `host_view`, joining the profile's popup pool and prewarming
  // content when no other window holds one. `host_view`, `location_bar`, and
  // `controller` must be non-null and outlive the returned host. When
  // deactivating the window blurs the omnibox, `FocusManager` restores focus on
  // reactivation to the view `on_blurred_by_deactivation` returns (passing a
  // null return value through to `FocusManager` to clear stored focus), or to
  // `host_view` when the callback itself is null.
  static std::unique_ptr<OmniboxPopupLocationBarHost> Create(
      views::View* host_view,
      LocationBar* location_bar,
      OmniboxController* controller,
      base::RepeatingCallback<views::View*()> on_blurred_by_deactivation = {});
  OmniboxPopupLocationBarHost(const OmniboxPopupLocationBarHost&) = delete;
  OmniboxPopupLocationBarHost& operator=(const OmniboxPopupLocationBarHost&) =
      delete;
  ~OmniboxPopupLocationBarHost() override;

  // Prevents `CanReleaseWebUIContents()` from returning true until the returned
  // runner is destroyed, so tests can pin a popup to its window.
  base::ScopedClosureRunner BlockReleaseForTesting();

  // Takes an idle popup or creates new content without showing it, so tests
  // can exercise on-demand acquisition directly.
  OmniboxPopupWebUIBaseContent* GetOrCreateWebUIContentForTesting();

  // OmniboxPopupHost:
  void Show() override;
  void Hide() override;
  void RequestFocus() override;
  bool IsShown() const override;
  bool IsBrowserOrPopupActive() override;
  OmniboxPopupWebUIBaseContent* GetWebUIContent() override;
  void OnOmniboxFocused() override;
  void SetPermissionPromptShowing(bool showing) override;
  bool IsClosePrevented() const override;
  bool CompletedFirstVisuallyNonEmptyPaint() override;
  // No-op: the content fills `host_view_`, so it caches no content height.
  void ResetContentHeightForTabSwitch() override {}
  // Blurs the omnibox, as `OnViewBlurred()` does, and clears views focus from
  // the content.
  void DeactivateAndKillFocus() override;
  // Never defers: the content has no window of its own.
  bool DeferReshowPopup() override;
  // Sends the page its screen origin, which the new handler hasn't sent yet.
  void OnPopupHandlerReady() override;

  // OmniboxPopupWebUIPoolHost:
  OmniboxPopupState GetSharedPopupKind() const override;
  // Also notifies the presenter delegate to restore native omnibox
  // focusability until this host has a ready page again.
  std::unique_ptr<WebUIContentsWrapperT<OmniboxPopupUI>> ReleaseWebUIContents()
      override;
  std::unique_ptr<WebUIContentsWrapperT<OmniboxPopupUI>>
  ReleaseWebUIContentsForClose() override;
  bool CanReleaseWebUIContents() override;
  // The adopted content starts hidden; refreshes first-paint state on the
  // presenter delegate if the page already painted.
  OmniboxPopupWebUIBaseContent* AdoptWebUIContents(
      std::unique_ptr<WebUIContentsWrapperT<OmniboxPopupUI>> contents) override;
  views::Widget* GetBrowserWidget() const override;
  std::string_view GetPopupMetricPrefix() const override;

  // content::WebContentsObserver:
  void DidStopLoading() override;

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

  // LocationBar::Observer:
  // Sends the page its new screen origin when an ancestor moves the location
  // bar within the widget without changing `host_view_`'s local bounds.
  void OnLocationBarBoundsChanged() override;

  // views::ViewObserver:
  void OnViewBoundsChanged(views::View* observed_view) override;
  // Re-observes widgets and sends the new screen origin when `host_view_` is
  // reparented while shown (e.g. entering macOS immersive fullscreen).
  void OnViewAddedToWidget(views::View* observed_view) override;
  // Runs the Full popup's blur sequence (`OmniboxPopupViewFullWebUI::
  // BlurOmnibox()`) when focus leaves the content, including when the window
  // is deactivated (on Linux, once activation settles; see
  // `BlurIfWindowInactive()`).
  void OnViewBlurred(views::View* observed_view) override;
  // Clears views focus that lands on the content while it's hidden.
  void OnViewFocused(views::View* observed_view) override;

  // views::WidgetObserver:
  // Sends the page its new screen origin when the browser window, or the
  // widget of `host_view_` if that's another one (e.g. the macOS fullscreen
  // overlay), moves.
  void OnWidgetBoundsChanged(views::Widget* widget,
                             const gfx::Rect& new_bounds) override;
  void OnWidgetDestroying(views::Widget* widget) override;

  // Runs the task that `BlurForFocusLoss()` posts after a deactivation blurs
  // the omnibox, so tests can set up the focus state it sees.
  void StoreLocationBarForReactivationForTesting() {
    StoreLocationBarForReactivation();
  }

 private:
  OmniboxPopupLocationBarHost(
      views::View* host_view,
      LocationBar* location_bar,
      OmniboxController* controller,
      base::RepeatingCallback<views::View*()> on_blurred_by_deactivation);
  // Joins the profile's popup pool and prewarms content when no other window
  // holds one. Runs after construction so pool registration never invokes
  // virtual `OmniboxPopupWebUIPoolHost` methods inside the constructor.
  void Initialize();

  // Sizes the content to `host_view_`'s local bounds and keeps it above the
  // host view's other children.
  void UpdateLayout();
  // Observes the widget of `host_view_` and its top-level widget, whose moves
  // move the page on screen, replacing any previously observed widgets.
  void ObserveWidgets();
  // While shown, sends the page its origin in screen DIPs. In this host the
  // page's window is the browser window, so `window.screenX` and
  // `window.screenY` don't give the page's origin.
  void SendScreenOrigin();
  // Blurs the omnibox if it's still focused while views focus is outside it.
  void BlurIfFocusLeftOmnibox();
  // Runs the Full popup's blur sequence for views focus leaving the omnibox.
  void BlurForFocusLoss();
  // Clears views focus and stored focus from the content.
  void ClearFocusFromContent();
  // Clears views focus from the content if it's still focused while hidden.
  void ClearFocusFromHiddenContent();
  // True while views focus is on `host_view_` (when `host_view_` is a Full
  // WebUI focus proxy, e.g. `LocationBarView`, that `FocusLocation()` moves
  // through) or inside the content, and false once focus has moved elsewhere
  // (including to another child of `host_view_`, such as the location icon
  // after Shift+Tab, or to nothing when the window is deactivated).
  bool IsViewsFocusInOmnibox() const;
  // Runs `on_blurred_by_deactivation_` if set, otherwise returns `host_view_`.
  views::View* OnBlurredByDeactivation();
  // Replaces `content_` as the stored focus view with the view to restore
  // focus to (see `Create()`) after a deactivation blurs the omnibox, so
  // `FocusManager`'s restore on reactivation lands there. If the window was
  // already reactivated, restores focus to that view instead (or clears stored
  // focus if the callback returns null).
  void StoreLocationBarForReactivation();
#if BUILDFLAG(IS_LINUX)
  // Unless focus came back to the omnibox, blurs it once activation has
  // settled after a window deactivation, then stores the view to restore focus
  // to (see `Create()`) for reactivation in place of `content_`, as
  // `StoreLocationBarForReactivation()` does. Until then `content_` stays
  // visible, so a reactivation that comes first (e.g. `wl_keyboard::enter`
  // right after a Wayland compositor grab) restores focus to it. Keeps the
  // omnibox focused, and checks again whenever the browser window's activation
  // state changes, while the window paints as active with no widget in its
  // tree active; see
  // `OmniboxPopupViewFullWebUI::ShouldDeferBlurForBrowserPaintAsActive()`.
  void BlurIfWindowInactive();
  // Posts `BlurIfWindowInactive()`.
  void BlurIfWindowInactiveSoon();
#endif  // BUILDFLAG(IS_LINUX)
  // Ensures `content_` exists, taking an idle popup from the pool if one is
  // available or loading a new `WebContents` otherwise.
  void EnsureWebUIContent();
  // Adds a hidden content to `host_view_`. The content adopts `contents` if
  // set, and loads a new `WebContents` otherwise.
  void CreateContent(
      std::unique_ptr<WebUIContentsWrapperT<OmniboxPopupUI>> contents);
  // Called once the compositor presents the first frame after `Show()`.
  void OnContentPresented(base::TimeTicks show_request_time,
                          const gfx::PresentationFeedback& feedback);
  // Releases `content_`'s `WebContents` and removes `content_` from
  // `host_view_`. Skips notifying the presenter delegate when
  // `notify_delegate` is false (during host teardown).
  std::unique_ptr<WebUIContentsWrapperT<OmniboxPopupUI>>
  ReleaseWebUIContentsInternal(bool notify_delegate);

  // The view `content_` is added to and fills. Must outlive `this`.
  const raw_ref<views::View> host_view_;
  const raw_ref<LocationBar> location_bar_;
  const raw_ref<OmniboxController> controller_;
  // Returns the view `FocusManager` restores focus to after a deactivation
  // blurs the omnibox. A null callback restores to `host_view_`.
  const base::RepeatingCallback<views::View*()> on_blurred_by_deactivation_;

  // Owned by `host_view_`; removed and destroyed in the destructor and in
  // `ReleaseWebUIContents()`.
  raw_ptr<OmniboxFullPopupWebUIContent> content_ = nullptr;

  // Whether the first paint metric of this host has been logged.
  bool has_logged_first_paint_ = false;

  // Whether the current show has already painted a frame on screen. Used so
  // detached spare preloading waits until after the visible popup presents.
  bool is_content_presented_ = false;

  // Whether the current content was taken from another browser window, as
  // opposed to created by this host.
  bool content_taken_from_other_window_ = false;

  // Active `BlockReleaseForTesting()` scopes.
  size_t release_blockers_for_testing_ = 0;

  base::ScopedObservation<LocationBar, LocationBar::Observer>
      location_bar_observation_{this};
  base::ScopedObservation<views::View, views::ViewObserver>
      host_view_observation_{this};
  base::ScopedObservation<views::View, views::ViewObserver>
      content_observation_{this};
  base::ScopedMultiSourceObservation<views::Widget, views::WidgetObserver>
      widget_observations_{this};

  // Set when this host shares its popup with the profile's other windows.
  // Destroyed explicitly before `content_` is cleared in the destructor.
  std::unique_ptr<OmniboxPopupWebUIPoolClient> pool_client_;

#if BUILDFLAG(IS_LINUX)
  // Subscriptions that call `BlurIfWindowInactiveSoon()` when the browser
  // window's activation state changes after `BlurIfWindowInactive()` kept
  // the omnibox focused. Reset by the next `BlurIfWindowInactive()`.
  std::vector<base::CallbackListSubscription> deferred_blur_subscriptions_;
#endif  // BUILDFLAG(IS_LINUX)

  // Invalidated on `Hide()` and `ReleaseWebUIContents()` to drop a pending
  // presentation callback.
  base::WeakPtrFactory<OmniboxPopupLocationBarHost> presentation_weak_factory_{
      this};

  // Invalidated on `ReleaseWebUIContents()` to drop pending focus/blur tasks
  // for the released content.
  base::WeakPtrFactory<OmniboxPopupLocationBarHost> focus_weak_factory_{this};

  base::WeakPtrFactory<OmniboxPopupLocationBarHost> weak_factory_{this};
};

#endif  // CHROME_BROWSER_UI_VIEWS_OMNIBOX_OMNIBOX_POPUP_LOCATION_BAR_HOST_H_
