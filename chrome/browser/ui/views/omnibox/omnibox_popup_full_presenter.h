// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_OMNIBOX_OMNIBOX_POPUP_FULL_PRESENTER_H_
#define CHROME_BROWSER_UI_VIEWS_OMNIBOX_OMNIBOX_POPUP_FULL_PRESENTER_H_

#include <memory>
#include <optional>
#include <string_view>
#include <vector>

#include "base/callback_list.h"
#include "base/cancelable_callback.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_multi_source_observation.h"
#include "base/scoped_observation.h"
#include "base/timer/timer.h"
#include "build/build_config.h"
#include "chrome/browser/ui/views/frame/app_menu_button_observer.h"
#include "chrome/browser/ui/views/omnibox/omnibox_full_popup_webui_content.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_presenter_base.h"
#include "ui/events/event_observer.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/point.h"
#include "ui/views/event_monitor.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/view_observer.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_observer.h"

#if BUILDFLAG(IS_MAC)
#include "chrome/browser/ui/immersive/immersive_mode_controller.h"
#endif

class AppMenuControl;
class LocationBar;
class OmniboxPopupPresenterDelegate;
class OmniboxController;
class OmniboxPopupUI;
template <typename T>
class WebUIContentsWrapperT;

namespace ui {
class TrackedElement;
}  // namespace ui

// Implements subclass of OmniboxPopupPresenterBase to present a single full
// WebUI (input row + suggestions dropdown) into the Omnibox popup.
class OmniboxPopupFullPresenter : public OmniboxPopupPresenterBase,
                                  public views::WidgetObserver,
                                  public views::FocusChangeListener,
                                  public ui::EventObserver,
#if BUILDFLAG(IS_MAC)
                                  public ImmersiveModeController::Observer,
#endif
                                  public AppMenuButtonObserver,
                                  public views::ViewObserver {
 public:
  OmniboxPopupFullPresenter(LocationBar* location_bar,
                            OmniboxPopupPresenterDelegate& presenter_delegate,
                            OmniboxController* controller);
  OmniboxPopupFullPresenter(const OmniboxPopupFullPresenter&) = delete;
  OmniboxPopupFullPresenter& operator=(const OmniboxPopupFullPresenter&) =
      delete;
  ~OmniboxPopupFullPresenter() override;

  // Where keyboard focus goes when `DeactivatePopupAndKillFocus()` blurs the
  // omnibox.
  enum class FocusAfterBlur {
    // The web contents, e.g. after the user clicked into the page.
    kWebContents,
    // Nowhere. Another window, such as a bubble, took activation, so only
    // Views focus is cleared, as focusing the web contents would reactivate
    // this window.
    kNone,
    // Wherever it already is. Another view in the browser window took focus,
    // so it's left there.
    kCurrent,
  };

  // Blurs the omnibox and closes the popup unless it holds a draft, i.e. user
  // text or keyword mode, through `OmniboxPopupViewFullWebUI::BlurOmnibox()`.
  // Also keeps the popup open if `ShouldKeepPopupOpenForInactiveWindow()`.
  // Adds the widget's own steps: drops pending focus work and the permission
  // prompt state, and moves the browser window's focus as `FocusAfterBlur`
  // says.
  void DeactivatePopupAndKillFocus(FocusAfterBlur focus_after_blur);

  // OmniboxPopupPresenterBase:
  void Show() override;
  void Hide() override;
  void OnOmniboxFocused() override;
  void NotifyEscapeKeyPressed() override;
  // Requests activation of the popup widget and focuses the WebUI content,
  // while clearing stored focus on the container widget to prevent stealing
  // focus back from the WebUI input field.
  void RequestFocus() override;
  std::string_view GetPopupMetricPrefix() const override;
  // Calls `DeactivatePopupAndKillFocus(FocusAfterBlur::kNone)`.
  void DeactivateAndKillFocus() override;
  OmniboxPopupState GetSharedPopupKind() const override;

  bool ShouldReceiveFocus() const override;

  // Called when a native file dialog opened from the popup's "+" menu is shown
  // and closed. See `OnModalDialogShown()`. Selecting files opens AI Mode with
  // them, so the omnibox isn't refocused then. Unlike deactivation blockers,
  // these are called regardless of `omnibox::kOmniboxKeepOpenOnFileSelection`.
  // TODO(b/582886941): Merge deactivation blockers with these.
  //
  // Other modal dialogs are detected through
  // `OnWidgetWindowModalVisibilityChanged()`. That can't tell whether a file
  // was selected, though. Also, it reports native file dialogs on macOS, which
  // are window-modal sheets, but not on other platforms (crbug.com/450705434).
  // TODO(b/581984657): Handle other native file dialogs on those platforms,
  // such as the one Ctrl+O opens.
  void OnFileDialogOpened() override;
  void OnFileDialogClosed(bool file_selected) override;

  void OnTabChanged() override;

  // On macOS, defers while the browser window isn't on screen, e.g. while it's
  // on another Space, and starts observing it so that
  // `OnWidgetVisibilityOnScreenChanged()` can call `ReshowPopup()` once it's
  // back. A popup shown before then may not be attached to the browser window,
  // and then appears on the active Space, over another window.
  bool DeferReshowPopup() override;

 protected:
  // OmniboxPopupPresenterBase:
  // Returns true so that explicit focus requests (`focus_requested_`) are
  // preserved across asynchronous widget show/hide layout transitions.
  bool ShouldPreserveRequestedFocus() const override;
  std::unique_ptr<RoundedOmniboxResultsFrame> CreateResultsFrame(
      std::unique_ptr<views::View> contents,
      LocationBar* location_bar,
      bool forward_mouse_events) override;
  void SynchronizePopupBounds() override;
  void WidgetDestroyed() override;
  void OnWidgetPresentedChanged(bool presented) override;
  std::unique_ptr<OmniboxPopupWebUIBaseContent> CreateWebUIContent(
      std::unique_ptr<WebUIContentsWrapperT<OmniboxPopupUI>> contents) override;
  // The popup shows only once its page is ready (see
  // `OmniboxPopupViewFullWebUI::OnFocus()`), so `Show()` never creates it.
  bool NeedsWebUIContentBeforeShow() const override;
  void OnWebUIContentsAdopted() override;
  void OnWebUIContentsReleased() override;

  // Transparent margin around the popup content reserved for the drop shadow:
  // the full shadow insets when the dropdown is expanded, or the same insets
  // with `bottom = 0` when collapsed.
  gfx::Insets GetShadowMargin() const;

  OmniboxFullPopupWebUIContent* GetWebUIContent() override;

 private:
  // views::WidgetObserver:
  // Observes the browser widget's activation (to keep the location bar as its
  // stored focus view while the popup is active) and the popup widget's own
  // activation (Escape handling, macOS key window restoration). The browser or
  // popup widget deactivating schedules `BlurIfBrowserOrPopupInactive()`.
  // Either activating while `refocus_on_activation_` is set schedules
  // `RequestFocusIfOmniboxFocused()`.
  void OnWidgetActivationChanged(views::Widget* widget, bool active) override;
  // Keeps the popup over the location bar when the browser widget moves or
  // resizes. The popup is its own top-level window, which doesn't always move
  // with the browser window, e.g. a macOS child window stays put when its
  // parent is resized from the top edge.
  void OnWidgetBoundsChanged(views::Widget* widget,
                             const gfx::Rect& new_bounds) override;
  // Stops observing the browser widget, which may still be observed while the
  // popup is hidden. See `Hide()`.
  void OnWidgetDestroying(views::Widget* widget) override;
  // Reports window-modal dialogs to `OnModalDialogShown()` and
  // `OnModalDialogClosed()`.
  void OnWidgetWindowModalVisibilityChanged(views::Widget* widget,
                                            bool visible) override;
  // Gives the popup focus when it appears on screen while the omnibox is
  // focused. On macOS, a popup opened in a window that isn't on the active
  // Space only appears once that Space becomes active, which is too late for
  // the focus request made when the popup opened.
  // Also, on macOS, reopens a draft's popup that `DeferReshowPopup()` deferred
  // once the browser window is back on screen.
  void OnWidgetVisibilityOnScreenChanged(views::Widget* widget,
                                         bool visible) override;

#if BUILDFLAG(IS_MAC)
  // Calls `ReshowPopup()` once the browser window is back on screen, unless a
  // modal dialog closed the popup, as `RestoreFocusAfterModalDialog()` reopens
  // it then. Stops observing the browser window if the popup stays closed,
  // e.g. because the draft is gone.
  void ReshowDeferredPopup();
#endif  // BUILDFLAG(IS_MAC)

  void StopForwardingEvents();

  // Tells this window's popup view that the adopted page's handler is ready,
  // if the page bound it in its previous window. Otherwise
  // `OmniboxPopupUI::CreatePageHandler()` tells it once the page binds it.
  void NotifyPopupHandlerReadyIfBound();

  // views::FocusChangeListener:
  // Blurs the omnibox when another view in the browser window takes focus
  // while the omnibox is focused, e.g. the find bar on Ctrl/Cmd+F. The Views
  // omnibox is the browser window's focused view, so its `FocusManager` blurs
  // it when another view takes focus. The WebUI omnibox is focused in the
  // popup widget instead, so nothing else would blur it.
  void OnDidChangeFocus(views::View* focused_before,
                        views::View* focused_now) override;

  // AppMenuButtonObserver:
  void AppMenuClosed() override;

#if BUILDFLAG(IS_MAC)
  // ImmersiveModeController::Observer:
  // Closes an unfocused kFull popup, keeping its draft, when the immersive
  // toolbar hides, unless `ShouldKeepPopupOpenForInactiveWindow()`. Refocusing
  // the omnibox reopens it.
  void OnImmersiveRevealEnded() override;
  void OnImmersiveModeControllerDestroyed() override;

  // Returns whether immersive fullscreen has hidden the toolbar.
  bool IsImmersiveToolbarHidden() const;
#endif  // BUILDFLAG(IS_MAC)

  // views::ViewObserver:
  void OnViewVisibilityChanged(views::View* observed_view,
                               views::View* starting_view,
                               bool visible) override;
  void OnViewBoundsChanged(views::View* observed_view) override;
  void OnViewHierarchyChanged(
      views::View* observed_view,
      const views::ViewHierarchyChangedDetails& details) override;
  void OnViewIsDeleting(views::View* observed_view) override;

  // ui::EventObserver:
  // Handles click and touch events and determines if the popup should be
  // deactivated.
  void OnEvent(const ui::Event& event) override;

  // Focuses the native Views content, underlying WebContents, and DOM input.
  void FocusPopupContent();
  // Blurs the omnibox unless the browser window, including the popup, is
  // active. Any other window taking activation, including a bubble anchored to
  // the browser window, blurs it, as with the Views omnibox. Exceptions:
  // - On ChromeOS, the system emoji picker, until it closes.
  // - On Linux, while the browser window still paints as active with no widget
  //   in its tree active, as during a Wayland compositor grab (e.g. input
  //   source switching). See
  //   `OmniboxPopupViewFullWebUI::ShouldDeferBlurForBrowserPaintAsActive()`.
  void BlurIfBrowserOrPopupInactive();
  // If the omnibox is focused with the full popup open, blurs it after another
  // window, such as a bubble, took activation, and sets what the browser window
  // restores focus to when it's reactivated. If a modal dialog took
  // activation, also closes the popup, even if a draft would keep it open, and
  // even if the omnibox was already blurred. See `OnModalDialogShown()`.
  void BlurForWindowDeactivation();
  // Returns whether blurring the omnibox, or the immersive toolbar hiding,
  // leaves the popup open, unfocused, even without a draft. True on macOS while
  // the browser window is fullscreen and activation is outside it, in another
  // window or app. Ordering the popup's window out then makes AppKit make the
  // browser window key again, which takes activation back from the window the
  // user switched to. False while a widget that the browser window owns, such
  // as a bubble, is active, and while a modal dialog is shown (see
  // `OnModalDialogShown()`): both close the popup. Always false on other
  // platforms.
  bool ShouldKeepPopupOpenForInactiveWindow();
  // Gives the popup focus if the omnibox is still focused with the popup open.
  // Runs after the browser window or popup is activated while
  // `refocus_on_activation_` is set, and when the popup appears on screen.
  void RequestFocusIfOmniboxFocused();

#if BUILDFLAG(IS_CHROMEOS)
  // Returns whether the system emoji picker is shown, e.g. after picking Emoji
  // in the omnibox's context menu.
  static bool IsEmojiPickerShown();
  // Checks again whether to blur the omnibox once the emoji picker closes.
  void OnEmojiPickerHidden(ui::TrackedElement* element);
#endif  // BUILDFLAG(IS_CHROMEOS)

  // Returns whether the popup shows only its input row, with nothing painted
  // below the location bar.
  bool IsPopupCollapsed() const;

  // Clips the part of the collapsed popup that the expanded vertical tab strip
  // or the organizer tray covers, which also sends events there to the view
  // beneath.
  void UpdatePopupOcclusion();

  // Returns whether the top container is parented to the browser view, where
  // the vertical tab strip and the organizer tray draw above it. False in
  // immersive fullscreen, and if there is no browser view.
  bool IsTopContainerInBrowserView();

  // Called when a modal dialog, e.g. a native file dialog, is shown over the
  // browser window or the popup, and when it closes. While it's shown, the
  // omnibox is blurred, like for any other window taking activation, and the
  // popup is closed even if it shows a draft, so that it can't be used until
  // the dialog closes, as with the classic omnibox. Once the dialog closes and
  // the browser window is reactivated, the omnibox is refocused with the text
  // (including any draft) and selection it had when the dialog was shown. If
  // the omnibox wasn't focused, but a draft kept the popup open, the popup is
  // reopened unfocused instead.
  void OnModalDialogShown();
  void OnModalDialogClosed();

  // Posts `BlurIfBrowserOrPopupInactive()`, e.g. after `OnModalDialogShown()`.
  void BlurIfBrowserOrPopupInactiveSoon();

  // Refocuses the omnibox after a modal dialog closed, if the dialog blurred it
  // and the browser window is active again. See `OnModalDialogShown()`.
  void RestoreFocusAfterModalDialog();

  // Clears `had_focus_before_modal_dialog_`. If the popup is hidden, also
  // stops observing the browser window, which `Hide()` keeps observing while
  // that state is set.
  void ClearModalDialogState();

  // Returns whether a focus request may activate the popup. This is
  // `IsBrowserOrPopupActive()`, plus, on Mac, a child widget such as a bubble
  // anchored to the browser window holding activation.
  bool CanTakeFocus();

  // Returns the browser window's focus manager, or null if there is none.
  views::FocusManager* GetBrowserFocusManager();

  // Activation moves between the browser window and the popup in two steps,
  // deactivating one before activating the other. Keeps the browser window
  // painting as active in between, until a posted task.
  void KeepBrowserPaintingAsActiveAcrossHandoff();
  void ReleaseBrowserPaintAsActiveLockIfPopupInactive();

  // Flag set when an ESC key event is intercepted before widget deactivation.
  bool is_handling_escape_key_ = false;

  base::ScopedObservation<views::Widget, views::WidgetObserver>
      popup_widget_observation_{this};
  base::ScopedObservation<views::Widget, views::WidgetObserver>
      browser_widget_observation_{this};
  // Observes the browser window's focus while the popup is shown. See
  // `OnDidChangeFocus()`.
  base::ScopedObservation<views::FocusManager, views::FocusChangeListener>
      browser_focus_manager_observation_{this};
  base::ScopedObservation<AppMenuControl, AppMenuButtonObserver>
      app_menu_control_observation_{this};
  // Observes the vertical tab strip and the organizer tray while the popup is
  // shown. See `UpdatePopupOcclusion()`.
  base::ScopedMultiSourceObservation<views::View, views::ViewObserver>
      occluding_view_observations_{this};
#if BUILDFLAG(IS_MAC)
  // Observed from the first `Show()`. See `OnImmersiveRevealEnded()`.
  base::ScopedObservation<ImmersiveModeController,
                          ImmersiveModeController::Observer>
      immersive_mode_observation_{this};
#endif  // BUILDFLAG(IS_MAC)

#if BUILDFLAG(IS_CHROMEOS)
  // Observed while shown: the immersive reveal moves the top container
  // without resizing the location bar, and immersive fullscreen reparents it.
  base::ScopedObservation<views::View, views::ViewObserver>
      top_container_observation_{this};
#endif

  // Used to determine where a click event happened to decide if the popup
  // should be deactivated.
  std::unique_ptr<views::EventMonitor> event_monitor_;

  // Timer to stop forwarding events after a short delay.
  base::OneShotTimer forward_events_timer_;

  // Pending asynchronous focus and activation task.
  base::CancelableOnceClosure pending_focus_task_;

  // Set when `RequestFocus()` couldn't activate the popup because another
  // window held activation, or when `BlurIfBrowserOrPopupInactive()` kept the
  // omnibox focused while another window holds activation, leaving the omnibox
  // focused with the popup open but inactive. Cleared once the browser window
  // or popup is activated again,
  // which refocuses the popup, or when the omnibox is blurred or the popup is
  // hidden.
  bool refocus_on_activation_ = false;

#if BUILDFLAG(IS_CHROMEOS)
  // Set while the omnibox is kept focused for the emoji picker. See
  // `BlurIfBrowserOrPopupInactive()`.
  base::CallbackListSubscription emoji_picker_hidden_subscription_;
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_LINUX)
  // Subscriptions that call `BlurIfBrowserOrPopupInactiveSoon()` when the
  // browser window's activation state changes after
  // `BlurIfBrowserOrPopupInactive()` kept the omnibox focused. Reset by the
  // next `BlurIfBrowserOrPopupInactive()`.
  std::vector<base::CallbackListSubscription> deferred_blur_subscriptions_;
#endif  // BUILDFLAG(IS_LINUX)

  // Keeps the browser window painting as active while the popup is active, and
  // until a posted task after the browser window or popup deactivates.
  std::unique_ptr<views::Widget::PaintAsActiveLock>
      browser_paint_as_active_lock_;

  // Whether the "first shown" metrics have been logged at least once.
  bool logged_first_shown_metric_ = false;

  // Set when a modal dialog is shown while the popup is open: true if the
  // omnibox had focus, false if the popup was open with a draft while the
  // omnibox wasn't focused, in which case it's reopened, unfocused, once the
  // dialog closes. The popup view restores the selection, which it saved when
  // the dialog blurred the omnibox. Cleared once the omnibox is refocused, or
  // the popup reopened, after the dialog closes. Also cleared if the omnibox is
  // still focused when the dialog closes. That happens if the dialog never took
  // activation. For example, when policy blocks a file dialog, it reports that
  // it closed without ever being shown.
  std::optional<bool> had_focus_before_modal_dialog_;
  // Whether a native file dialog opened from the popup's "+" menu is open. See
  // `OnFileDialogOpened()`.
  bool file_dialog_open_ = false;

  base::WeakPtrFactory<OmniboxPopupFullPresenter> weak_factory_{this};
};

#endif  // CHROME_BROWSER_UI_VIEWS_OMNIBOX_OMNIBOX_POPUP_FULL_PRESENTER_H_
