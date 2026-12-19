// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef ASH_TEST_PIXEL_ASH_PIXEL_TEST_HELPER_H_
#define ASH_TEST_PIXEL_ASH_PIXEL_TEST_HELPER_H_

#include <string>

#include "ash/public/cpp/wallpaper/wallpaper_controller_observer.h"
#include "ash/test/pixel/ash_pixel_test_init_params.h"
#include "base/functional/callback.h"
#include "base/scoped_observation.h"
#include "base/test/icu_test_util.h"

namespace ash {

class WallpaperController;

// A test helper class that sets up the system UI for pixel tests.
class AshPixelTestHelper : public WallpaperControllerObserver {
 public:
  explicit AshPixelTestHelper(pixel_test::InitParams params);
  AshPixelTestHelper(const AshPixelTestHelper&) = delete;
  AshPixelTestHelper& operator=(const AshPixelTestHelper&) = delete;
  ~AshPixelTestHelper() override;

  // Makes variable UI components (such as the color mode, shelf alignment,
  // battery view, and wallpaper) consistent to avoid flakiness in pixel tests.
  // Also applies one-time initial settings (`display_spec`,
  // `tablet_mode_enabled`) on the first invocation.
  void StabilizeUi();

  bool IsDarkModeEnabled() const {
    return params_.color_mode.value_or(pixel_test::ColorMode::kDark) ==
           pixel_test::ColorMode::kDark;
  }

  bool IsSystemBlurEnabled() const {
    return params_.system_blur_enabled.value_or(true);
  }

  bool IsRtlEnabled() const { return params_.under_rtl.value_or(false); }

  bool IsTabletModeEnabled() const {
    return params_.tablet_mode_enabled.value_or(false);
  }

  const pixel_test::InitParams& params() const { return params_; }

  // TODO(b/596132308): Deprecate once existing pixel tests migrate to uniform
  // `TEST_P` param names via `pixel_test::ParamNameGenerator`.
  std::string GenerateScreenshotName(const std::string& prefix) const {
    std::string name(prefix);
    if (params_.system_blur_enabled) {
      name += (IsSystemBlurEnabled() ? "_with_system_blur"
                                     : "_without_system_blur");
    }

    return name;
  }

 private:
  // Applies `params_.display_spec` via `DisplayManagerTestApi::UpdateDisplay()`
  // and refreshes natural screen orientation.
  void SetDisplaySpec();

  // Applies the configured dark/light color mode.
  void SetColorMode();

  // Applies `params_.tablet_mode_enabled` via `TabletModeController`.
  void SetTabletMode();

  // Applies `params_.shelf_alignment` to all root windows' shelves.
  void SetShelfAlignment();

  // Sets a pure color wallpaper and waits for wallpaper async tasks (resize,
  // color calculation) to complete.
  void SetWallpaper();

  // Sets the battery state. It ensures that the tray battery icon does not
  // change during pixel tests.
  void SetBatteryState();

  // WallpaperControllerObserver:
  void OnWallpaperColorsChanged() override;

  const pixel_test::InitParams params_;

  // Tracks whether one-time display and tablet-mode setup has run so later
  // `StabilizeUi()` calls (e.g. on `SimulateUserLogin()`) do not clobber
  // runtime test changes.
  bool initial_setup_applied_ = false;

  // Allows blocking until wallpaper async tasks have finished and the UI has
  // stabilized. Async tasks include wallpaper resize and color calculation.
  base::OnceClosure on_wallpaper_finalized_;
  base::ScopedObservation<WallpaperController, WallpaperControllerObserver>
      wallpaper_controller_observation_{this};

  // Used for setting the locale and the time zone.
  const base::test::ScopedRestoreICUDefaultLocale scoped_locale_;
  const base::test::ScopedRestoreDefaultTimezone time_zone_;
};

}  // namespace ash

#endif  // ASH_TEST_PIXEL_ASH_PIXEL_TEST_HELPER_H_
