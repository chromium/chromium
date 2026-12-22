// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_LOCATION_BAR_LOCATION_BAR_H_
#define CHROME_BROWSER_UI_LOCATION_BAR_LOCATION_BAR_H_

#include <stddef.h>

#include <string_view>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/scoped_observation_traits.h"
#include "base/time/time.h"
#include "chrome/browser/ui/location_bar/permission_bar.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "url/gurl.h"

class BrowserWindowInterface;
class CommandUpdater;
class LocationBarModel;
class LocationBarTesting;
class OmniboxController;
class OmniboxView;
class OmniboxPopupPresenterDelegate;
class OmniboxPopupView;
class Profile;

namespace content {
class WebContents;
}

namespace ui {
class MouseEvent;
}  // namespace ui

namespace views {
class Widget;
}

// The LocationBar class is a virtual interface, defining access to the
// window's location bar component.  This class exists so that cross-platform
// components like the browser command system can talk to the platform
// specific implementations of the location bar control.  It also allows the
// location bar to be mocked for testing.
class LocationBar : public PermissionBar {
 public:
  // Holds the details necessary to open the omnibox match via browser commands.
  struct NavigationParams {
    GURL destination_url;
    ui::mojom::WindowOpenDisposition disposition{
        ui::mojom::WindowOpenDisposition::kCurrentTab};
    ui::PageTransition transition{ui::PAGE_TRANSITION_TYPED |
                                  ui::PAGE_TRANSITION_FROM_ADDRESS_BAR};
    base::TimeTicks match_selection_timestamp;
    bool url_typed_without_scheme;
    bool url_typed_with_http_scheme;
    std::string_view extra_headers;
  };

  class Observer : public base::CheckedObserver {
   public:
    ~Observer() override;

    virtual void OnLocationBarBoundsChanged();
    virtual void OnLocationBarFocusChanged();
  };

  explicit LocationBar(CommandUpdater* command_updater);

  const NavigationParams& navigation_params() { return navigation_params_; }
  void set_navigation_params(NavigationParams navigation_params) {
    navigation_params_ = navigation_params;
  }

  // Focuses the location bar. User-initiated focuses (like pressing Ctrl+L)
  // should have |is_user_initiated| set to true. In those cases, we want to
  // take some extra steps, like selecting everything and maybe uneliding.
  //
  // Renderer-initiated focuses (like browser startup or NTP finished loading),
  // should have |is_user_initiated| set to false, so we can avoid disrupting
  // user actions and avoid requesting on-focus suggestions.
  //
  // If `clear_focus_if_failed` is true, the focus should be cleared entirely
  // if the location bar can't take it.
  virtual void FocusLocation(bool is_user_initiated,
                             bool clear_focus_if_failed) = 0;

  // Puts the user into keyword mode with their default search provider.
  // TODO(tommycli): See if there's a more descriptive name for this method.
  virtual void FocusSearch() = 0;

  // Adjust whether the location bar is focusable based on toolbar visibility.
  virtual void UpdateFocusBehavior(bool toolbar_visible) = 0;

  // Saves the state of the location bar to the specified WebContents, so that
  // it can be restored later. (Done when switching tabs).
  virtual void SaveStateToContents(content::WebContents* contents) = 0;

  // Reverts the location bar.  The bar's permanent text will be shown.
  virtual void Revert() = 0;

  virtual OmniboxView* GetOmniboxView() = 0;

  virtual OmniboxPopupView* GetOmniboxPopupView() = 0;

  virtual OmniboxPopupPresenterDelegate* GetPresenterDelegate();

  // Returns the OmniboxController owned by this LocationBar.
  virtual OmniboxController* GetOmniboxController() = 0;

  // Returns true if given mouse event should result in omnibox popup getting
  // closed.
  virtual bool ShouldCloseOmniboxPopup(ui::MouseEvent* event) = 0;

  virtual LocationBarModel* GetLocationBarModel() = 0;

  // Called when the edit should update itself without restoring any tab state.
  virtual void UpdateWithoutTabRestore() = 0;

  CommandUpdater* command_updater() { return command_updater_; }
  const CommandUpdater* command_updater() const { return command_updater_; }

  // Returns whether permission chips owned by this location bar may fall back
  // to anchoring bubbles on the browser window's contents view when neither the
  // chip nor the location bar element is tracked yet. Secondary UI surfaces
  // (such as side panels) return false so bubbles fail closed instead of
  // anchoring to the main browser window.
  virtual bool ShouldFallbackToWindowContentsAnchor() const;

  // Returns true if the location bar is currently in the middle of a popup
  // state transition.
  virtual bool in_popup_state_transition() const;

  // Returns the Browser object this is for. This may be nullptr sometimes;
  // known cases include captive portals on ChromeOS and
  // PresentationReceiverWindowView.
  virtual BrowserWindowInterface* GetBrowser() = 0;

  // Returns the profile this is for.
  virtual Profile* GetProfile() = 0;

  // Returns true if the location bar is visible.
  virtual bool IsVisible() const = 0;

  // Returns true if corresponding omnibox is editing text or empty.
  virtual bool IsEditingOrEmpty() const = 0;

  // Returns true if the mouse is over the location bar.
  virtual bool IsMouseHovered() const = 0;

  // Returns true if the focus is within location bar, including any of the
  // child widgets.
  virtual bool IsFocusWithin() const = 0;

  // Returns the the location bar's bounds relative to the toolbar.
  virtual gfx::Rect Bounds() const = 0;

  // Returns the the location bar's bounds in screen coordinates.
  virtual gfx::Rect BoundsInScreen() const = 0;

  // Returns the minimum size of the location bar.
  virtual gfx::Size MinimumSize() const = 0;

  // Returns the preferred size of the location bar.
  virtual gfx::Size PreferredSize() const = 0;

  // Updates the controller, and, if `contents` is non-null, restores saved
  // state that the tab holds.
  virtual void Update(content::WebContents* contents) = 0;

  // Clears the location bar's state for `contents`.
  virtual void ResetTabState(content::WebContents* contents) = 0;

  // Returns true if the location bar's current security state does not match
  // the currently visible state.
  virtual bool HasSecurityStateChanged() = 0;

  // Returns a pointer to the testing interface.
  virtual LocationBarTesting* GetLocationBarForTesting() = 0;

  // PermissionBar:
  bool ShouldAnnounceAddressBarHint() const override;
  bool CanShowPermissionPromptBubble() override;

  void AddLocationBarObserver(Observer* observer);
  void RemoveLocationBarObserver(Observer* observer);

  base::WeakPtr<LocationBar> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }
  base::WeakPtr<const LocationBar> GetWeakPtr() const {
    return weak_ptr_factory_.GetWeakPtr();
  }

 protected:
  ~LocationBar() override;

  void NotifyBoundsChanged();
  void NotifyFocusChanged();

 private:
  NavigationParams navigation_params_;
  const raw_ptr<CommandUpdater, DanglingUntriaged> command_updater_;
  base::ObserverList<Observer> observers_;
  base::WeakPtrFactory<LocationBar> weak_ptr_factory_{this};
};

class LocationBarTesting {
 public:
  // Invokes the content setting image at |index|, displaying the bubble.
  // Returns false if there is none.
  virtual bool TestContentSettingImagePressed(size_t index) = 0;

  // Returns if the content setting image at |index| is displaying a bubble.
  virtual bool IsContentSettingBubbleShowing(size_t index) = 0;

  // Returns the bubble widget for the content setting image at |index|, if
  // showing.
  virtual views::Widget* GetContentSettingBubbleWidget(size_t index) = 0;

  // Returns if the content setting image at |index| is currently visible.
  virtual bool IsContentSettingImageVisible(size_t index) = 0;

 protected:
  virtual ~LocationBarTesting() = default;
};

namespace base {

template <>
struct ScopedObservationTraits<LocationBar, LocationBar::Observer> {
  static void AddObserver(LocationBar* source,
                          LocationBar::Observer* observer) {
    source->AddLocationBarObserver(observer);
  }
  static void RemoveObserver(LocationBar* source,
                             LocationBar::Observer* observer) {
    source->RemoveLocationBarObserver(observer);
  }
};

}  // namespace base

#endif  // CHROME_BROWSER_UI_LOCATION_BAR_LOCATION_BAR_H_
