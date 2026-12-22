// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_FRAME_IMMERSIVE_MODE_CONTROLLER_MAC_H_
#define CHROME_BROWSER_UI_VIEWS_FRAME_IMMERSIVE_MODE_CONTROLLER_MAC_H_

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/immersive/immersive_mode_controller.h"
#include "components/remote_cocoa/common/native_widget_ns_window.mojom.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/views/cocoa/immersive_mode_reveal_client.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/view_observer.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_observer.h"

class BrowserView;
class ImmersiveModeControllerMac;

// This class notifies the browser view to refresh layout whenever the overlay
// widget moves. This is necessary for positioning web dialogs.
class ImmersiveModeOverlayWidgetObserver : public views::WidgetObserver {
 public:
  explicit ImmersiveModeOverlayWidgetObserver(
      ImmersiveModeControllerMac* controller);

  ImmersiveModeOverlayWidgetObserver(
      const ImmersiveModeOverlayWidgetObserver&) = delete;
  ImmersiveModeOverlayWidgetObserver& operator=(
      const ImmersiveModeOverlayWidgetObserver&) = delete;
  ~ImmersiveModeOverlayWidgetObserver() override;

  // views::WidgetObserver:
  void OnWidgetBoundsChanged(views::Widget* widget,
                             const gfx::Rect& new_bounds) override;
  void OnWidgetDestroying(views::Widget* widget) override;

 private:
  raw_ptr<ImmersiveModeControllerMac> controller_;
};

class ImmersiveModeControllerMac : public ImmersiveModeController,
                                   public views::FocusChangeListener,
                                   public views::ViewObserver,
                                   public views::WidgetObserver,
                                   public views::FocusTraversable,
                                   public views::ImmersiveModeRevealClient {
 public:
  class RevealedLock : public ImmersiveRevealedLock {
   public:
    explicit RevealedLock(base::WeakPtr<ImmersiveModeControllerMac> controller);

    RevealedLock(const RevealedLock&) = delete;
    RevealedLock& operator=(const RevealedLock&) = delete;

    ~RevealedLock() override;

   private:
    base::WeakPtr<ImmersiveModeControllerMac> controller_;
  };

  // If `separate_tab_strip` is true, the tab strip is split out into its own
  // widget separate from the overlay view so that it can live in the title bar.
  explicit ImmersiveModeControllerMac(ui::UnownedUserDataHost& host,
                                      bool separate_tab_strip);

  ImmersiveModeControllerMac(const ImmersiveModeControllerMac&) = delete;
  ImmersiveModeControllerMac& operator=(const ImmersiveModeControllerMac&) =
      delete;

  ~ImmersiveModeControllerMac() override;

  // ImmersiveModeController overrides:
  void Init(BrowserView* browser_view) override;
  void SetEnabled(bool enabled) override;
  bool IsEnabled() const override;
  bool IsRevealed() const override;
  int GetTopContainerVerticalOffset(
      const gfx::Size& top_container_size) const override;
  std::unique_ptr<ImmersiveRevealedLock> GetRevealedLock(
      AnimateReveal animate_reveal) override;
  void OnFindBarVisibleBoundsChanged(
      const gfx::Rect& new_visible_bounds_in_screen) override;
  bool ShouldStayImmersiveAfterExitingFullscreen() override;
  int GetMinimumContentOffset() const override;
  int GetExtraInfobarOffset() const override;
  void OnContentFullscreenChanged(bool is_content_fullscreen) override;
  void OnTabStripStateChanged() override;

  // Set the widget id of the tab hosting widget. Set before calling SetEnabled.
  void SetTabNativeWidgetID(uint64_t widget_id);

  // views::FocusChangeListener implementation.
  void OnDidChangeFocus(views::View* focused_before,
                        views::View* focused_now) override;
  void OnFocusManagerDestroying(views::FocusManager* focus_manager) override;

  // views::ViewObserver implementation
  void OnViewBoundsChanged(views::View* observed_view) override;

  // views::Traversable:
  views::FocusSearch* GetFocusSearch() override;
  views::FocusTraversable* GetFocusTraversableParent() override;
  views::View* GetFocusTraversableParentView() override;

  // views::ImmersiveModeRevealClient:
  void OnImmersiveModeToolbarRevealChanged(bool is_revealed) override;
  void OnImmersiveModeMenuBarRevealChanged(double reveal_amount) override;
  void OnAutohidingMenuBarHeightChanged(int menu_bar_height) override;

  BrowserView* browser_view() { return browser_view_; }

 private:
  friend class RevealedLock;

  // Configures `tab_overlay_widget` (calling Show() before reparenting when
  // `show_widget` is true) and reparents the horizontal tab strip into
  // `tab_overlay_view`. Returns true if the tab overlay was enabled, or false
  // when `separate_tab_strip_` is false, vertical tabs are active, or no tab
  // strip should be drawn.
  bool EnableTabOverlay(bool show_widget);

  // Hides `tab_overlay_widget`, clears borders on `tab_overlay_view` children,
  // clears its focus traversable parent when its root view is still alive, and
  // always resets cached tab overlay widget ID and height.
  void DisableTabOverlay();

  void LockDestroyed();

  // Moves children from `from_widget` to `to_widget`. Certain child widgets
  // will be held back from the move; see `ShouldMoveChild` for details. When
  // `tab_overlay_bubbles_only` is true, only bubbles anchored to
  // `tab_overlay_view` are moved (used when toggling between horizontal and
  // vertical tabs mid-fullscreen without disturbing other overlay children).
  void MoveChildren(views::Widget* from_widget,
                    views::Widget* to_widget,
                    bool tab_overlay_bubbles_only = false);

  // Returns true if the child should be moved.
  bool ShouldMoveChild(views::Widget* child,
                       bool tab_overlay_bubbles_only) const;

  // Returns true if there is a bubble anchored to the top container in the
  // overlay widget.
  bool HasVisibleBubbleInOverlay() const;

  gfx::Insets GetTabStripRegionViewInsets();

  // Invoked when the associated browser is closed.
  void BrowserDidClose(BrowserWindowInterface* browser);

  // Clears this controller as the focus traversable parent on the browser and
  // overlay widgets, if their root views are still alive.
  void ClearFocusTraversableParents();

  raw_ptr<BrowserView> browser_view_ = nullptr;  // weak
  std::unique_ptr<ImmersiveRevealedLock> focus_lock_;
  bool enabled_ = false;
  // Set once BrowserDidClose() has run; immersive mode must not be re-enabled
  // afterwards.
  bool browser_did_close_ = false;
  // Observes the browser widget's FocusManager while immersive mode is enabled.
  base::ScopedObservation<views::FocusManager, views::FocusChangeListener>
      focus_manager_observation_{this};
  base::ScopedObservation<views::View, views::ViewObserver>
      top_container_observation_{this};
  ImmersiveModeOverlayWidgetObserver overlay_widget_observer_{this};
  base::ScopedObservation<views::Widget, views::WidgetObserver>
      overlay_widget_observation_{&overlay_widget_observer_};
  remote_cocoa::mojom::NativeWidgetNSWindow* GetNSWindowMojo();
  std::unique_ptr<views::FocusSearch> focus_search_;

  // Used to hold the widget id for the tab hosting widget. This will be passed
  // to the remote_cocoa immersive mode controller where the tab strip will be
  // placed in the titlebar.
  uint64_t tab_native_widget_id_ = 0;

  // Whether the tab strip should be a separate widget.
  bool separate_tab_strip_ = false;
  // Height of the tab widget, used when resizing. Only non-zero if
  // `separate_tab_strip_` is true.
  int tab_widget_height_ = 0;
  // Total height of the overlay (including the separate tab strip if relevant).
  int overlay_height_ = 0;
  // Whether the find bar is currently visible.
  bool find_bar_visible_ = false;
  // Whether the toolbar is currently visible.
  bool is_revealed_ = false;
  // The proportion of the menubar/topchrome that has been revealed as a result
  // of the user mousing to the top of the screen.
  double reveal_amount_ = 0;
  // The height of the menubar, if the menubar should be accounted for when
  // compensating for reveal animations, otherwise 0. Situations where it is
  // not accounted for include screens with notches (where there is always
  // space reserved for it) and the "Always Show Menu Bar" system setting.
  int menu_bar_height_ = 0;

  std::optional<base::CallbackListSubscription> browser_close_subscription_;

  base::WeakPtrFactory<ImmersiveModeControllerMac> weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_UI_VIEWS_FRAME_IMMERSIVE_MODE_CONTROLLER_MAC_H_
