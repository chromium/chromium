// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_EVERYWHERE_SERVICE_H_
#define CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_EVERYWHERE_SERVICE_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

#include "base/containers/flat_map.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "components/keyed_service/core/keyed_service.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/mojom/menu_source_type.mojom-forward.h"
#include "ui/base/mojom/window_open_disposition.mojom-forward.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/native_ui_types.h"
#include "url/gurl.h"

class BrowserWindowInterface;
class Profile;
class ScopedProfileKeepAlive;

namespace base {
class FilePath;
}

namespace user_education {
class FeaturePromoController;
}

namespace content {
class NavigationHandle;
}

namespace omnibox_everywhere {
class DesktopWindowService;
class OmniboxEverywhereController;
class OmniboxEverywhereFeaturePromoController;
class OmniboxEverywhereFreController;
class OmniboxEverywhereUIManager;
}

class OmniboxEverywhereService : public KeyedService {
 public:
  struct RegionCaptureSource {
    enum class Type { kAllDisplays, kSpecificDisplay };
    Type type = Type::kAllDisplays;
    std::optional<int64_t> display_id;

    static RegionCaptureSource AllDisplays() {
      return {.type = Type::kAllDisplays};
    }
    static RegionCaptureSource ForDisplay(int64_t id) {
      return {.type = Type::kSpecificDisplay, .display_id = id};
    }
  };

  // The parameters of `ShowRegionSelectOverlayForDisplays()`.
  struct RegionSelectDisplaysParams {
    // Maps a display's `display::Display::id()` to a screenshot of that
    // display.
    base::flat_map<int64_t, SkBitmap> screenshots;
  };

  // Outcome of `ShowRegionSelectOverlayForDisplays()`.
  struct RegionSelectDisplaysResult {
    enum class Outcome {
      kSelected,
      kCancelled,
      kShareDisplayRequested,
    };
    Outcome outcome = Outcome::kCancelled;
    // Non-empty when `outcome == Outcome::kSelected`; empty otherwise.
    SkBitmap bitmap;
  };

  explicit OmniboxEverywhereService(Profile* profile);
  OmniboxEverywhereService(const OmniboxEverywhereService&) = delete;
  OmniboxEverywhereService& operator=(const OmniboxEverywhereService&) = delete;
  ~OmniboxEverywhereService() override;

  user_education::FeaturePromoController* feature_promo_controller();
  const user_education::FeaturePromoController* feature_promo_controller()
      const;

  omnibox_everywhere::OmniboxEverywhereFreController* fre_controller();
  const omnibox_everywhere::OmniboxEverywhereFreController* fre_controller()
      const;

  virtual void HidePopup();
  virtual bool IsPopupVisible() const;
  virtual bool IsPopupVisibleForProfile() const;
  virtual omnibox_everywhere::DesktopWindowService* GetDesktopWindowService();
  Profile* profile() const { return profile_; }
  virtual void MaybeShowLensPromo();
  virtual void EndLensPromo();
  virtual void OnLensSearchClicked();
  virtual void ShowProfilePicker();
  virtual bool IsProfileEligible(Profile* profile) const;
  virtual void SwitchToProfile(const base::FilePath& profile_path,
                               gfx::NativeWindow context);
  virtual void OnDrivePickerOpened();
  virtual void OnDrivePickerClosed();
  virtual void OnScreensharePickerOpened();
  virtual void OnScreensharePickerClosed();
  virtual void ShowScreenshotDisclosureDialog(base::OnceClosure on_accepted,
                                              base::OnceClosure on_cancelled);
  using RegionSelectedCallback =
      base::OnceCallback<void(const SkBitmap& result_bitmap)>;
  virtual void ShowRegionSelectOverlay(const SkBitmap& screenshot,
                                       const RegionCaptureSource& source,
                                       RegionSelectedCallback callback);
  using RegionSelectDisplaysCallback =
      base::OnceCallback<void(const RegionSelectDisplaysResult& result)>;
  // Like `ShowRegionSelectOverlay()`, but takes one screenshot per display
  // rather than one screenshot that spans the displays, and shows a
  // share-screen bubble on connected displays without a screenshot (when at
  // least one display has a screenshot). `callback` must be non-null and is
  // always invoked once (synchronously or asynchronously).
  virtual void ShowRegionSelectOverlayForDisplays(
      const RegionSelectDisplaysParams& params,
      RegionSelectDisplaysCallback callback);
  virtual void OnFileChooserOpened();
  virtual void OnFileChooserClosed();
  virtual void OnHotkeyDropdownOpened();
  virtual void OnHotkeyDropdownClosed();
  // Shows the Omnibox Everywhere overflow (three-dot) menu anchored below
  // `anchor_screen_rect` (screen DIPs). `source_type` is how the button was
  // activated. `on_closed` runs once the menu closes, or immediately if the
  // menu cannot be shown.
  void ShowOverflowMenu(const gfx::Rect& anchor_screen_rect,
                        ui::mojom::MenuSourceType source_type,
                        base::OnceClosure on_closed);
  void OpenUrl(const GURL& url,
               ui::mojom::WindowOpenDisposition disposition,
               ui::PageTransition transition);
  // Opens `url` in the last active browser window (or a new window if none
  // exists). `extra_headers` uses `NavigateParams::extra_headers` format
  // ("<name>: <value>\r\n") and is stripped on cross-origin redirects.
  virtual void OpenUrl(const GURL& url,
                       ui::mojom::WindowOpenDisposition disposition,
                       ui::PageTransition transition,
                       const std::string& extra_headers,
                       base::OnceCallback<void(content::NavigationHandle&)>
                           navigation_handle_callback);
  // Opens `url` in a new browser window aligned with the popup widget.
  // `extra_headers` uses `NavigateParams::extra_headers` format and is stripped
  // on cross-origin redirects.
  virtual void OpenUrlInNewWindow(
      const GURL& url,
      ui::PageTransition transition,
      const std::string& extra_headers,
      base::OnceCallback<void(content::NavigationHandle&)>
          navigation_handle_callback);
  // Opens the result of a submitted query, in a new window if
  // `force_new_window` or `ShouldOpenQueryInNewWindow()` is true.
  // `extra_headers` uses `NavigateParams::extra_headers` format and is stripped
  // on cross-origin redirects.
  void OpenQueryUrl(const GURL& url,
                    ui::mojom::WindowOpenDisposition disposition,
                    ui::PageTransition transition,
                    const std::string& extra_headers,
                    base::OnceCallback<void(content::NavigationHandle&)>
                        navigation_handle_callback = {},
                    bool force_new_window = false);

  // Returns false if `disposition` explicitly asks for a tab (e.g. Ctrl+Enter),
  // which always wins over opening a new window.
  static bool CanOpenInNewWindow(ui::mojom::WindowOpenDisposition disposition);

  // Returns true if a query submitted with `disposition` should open in a new
  // window.
  static bool ShouldOpenQueryInNewWindow(
      ui::mojom::WindowOpenDisposition disposition);

  static gfx::Rect CalculateInPlaceWindowBounds(const gfx::Rect& popup_bounds,
                                                const gfx::Rect& work_area);

  // Acquires a ScopedProfileKeepAlive for this profile while the popup widget
  // is active or being shown. Returns true if profile keep alive was acquired
  // successfully, false otherwise.
  bool AcquireProfileKeepAlive();

  // Releases the ScopedProfileKeepAlive when the popup widget is hidden or
  // closed.
  void ReleaseProfileKeepAlive();

  // KeyedService:
  void Shutdown() override;

  void OnScreenshotDisclosureAcceptedForTesting(base::OnceClosure on_accepted) {
    OnScreenshotDisclosureAccepted(std::move(on_accepted));
  }

 private:
  gfx::Rect GetInPlaceWindowBounds() const;
  void NavigateInBrowserWindow(
      BrowserWindowInterface* bwi,
      const GURL& url,
      ui::mojom::WindowOpenDisposition disposition,
      ui::PageTransition transition,
      const std::string& extra_headers,
      base::OnceCallback<void(content::NavigationHandle&)>
          navigation_handle_callback);
  void OnQueryNavigationStarted(
      base::OnceCallback<void(content::NavigationHandle&)>
          navigation_handle_callback,
      content::NavigationHandle& handle);
  void OnScreenshotDisclosureAccepted(base::OnceClosure on_accepted);

  omnibox_everywhere::OmniboxEverywhereController* controller() const;
  omnibox_everywhere::OmniboxEverywhereUIManager* ui_manager() const;

  raw_ptr<Profile> profile_;
  std::unique_ptr<omnibox_everywhere::OmniboxEverywhereFreController>
      fre_controller_;
  std::unique_ptr<omnibox_everywhere::OmniboxEverywhereFeaturePromoController>
      feature_promo_controller_;
  std::unique_ptr<ScopedProfileKeepAlive> profile_keep_alive_;

  base::WeakPtrFactory<OmniboxEverywhereService> weak_factory_{this};
};

#endif  // CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_EVERYWHERE_SERVICE_H_
