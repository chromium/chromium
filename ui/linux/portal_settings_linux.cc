// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/linux/portal_settings_linux.h"

#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "base/containers/enum_set.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "components/dbus/thread_linux/dbus_thread_linux.h"
#include "components/dbus/utils/call_method.h"
#include "components/dbus/utils/connect_to_signal.h"
#include "components/dbus/utils/variant.h"
#include "components/dbus/xdg/portal.h"
#include "dbus/bus.h"
#include "dbus/message.h"
#include "dbus/object_proxy.h"
#include "ui/base/ui_base_features.h"
#include "ui/gfx/animation/animation.h"
#include "ui/linux/linux_ui.h"
#include "ui/linux/linux_ui_factory.h"
#include "ui/native_theme/native_theme.h"
#include "ui/views/window/frame_buttons.h"
#include "ui/views/window/window_button_order_provider.h"

namespace ui {

PortalSettingsLinux::PortalSettingsLinux()
    : PortalSettingsLinux(dbus_thread_linux::GetSharedSessionBus(),
                          &ui::GetLinuxUiThemes()) {}

PortalSettingsLinux::PortalSettingsLinux(
    scoped_refptr<dbus::Bus> bus,
    const std::vector<raw_ptr<LinuxUiTheme>>* linux_ui_themes)
    : linux_ui_themes_(linux_ui_themes),
      bus_(bus),
      settings_proxy_(bus_->GetObjectProxy(
          kFreedesktopSettingsService,
          dbus::ObjectPath(kFreedesktopSettingsObjectPath))) {
  dbus_xdg::RequestXdgDesktopPortal(
      bus_.get(), kFreedesktopSettingsInterface,
      base::BindOnce(&PortalSettingsLinux::OnPortalRequestResult,
                     weak_ptr_factory_.GetWeakPtr()));
  // No seeding is needed: until the portal preference (if any) arrives, the
  // toolkit OsSettingsProviders source the toolkit-derived color scheme for
  // the web NativeTheme.
}

PortalSettingsLinux::~PortalSettingsLinux() {
  if (has_portal_button_placement_) {
    LinuxUi::SetHasPortalWindowButtonOrder(false);
  }
}

// static
NativeTheme::PreferredColorScheme
PortalSettingsLinux::FreedesktopColorSchemeToNativeThemeColorScheme(
    FreedesktopColorScheme color_scheme) {
  switch (color_scheme) {
    case FreedesktopColorScheme::kNoPreference:
      return NativeTheme::PreferredColorScheme::kNoPreference;
    case FreedesktopColorScheme::kDark:
      return NativeTheme::PreferredColorScheme::kDark;
    case FreedesktopColorScheme::kLight:
      return NativeTheme::PreferredColorScheme::kLight;
  }
  return NativeTheme::PreferredColorScheme::kNoPreference;
}

void PortalSettingsLinux::OnPortalRequestResult(uint32_t version) {
  if (version == 0) {
    return;
  }
  // Subscribe to changes in appearance preferences.
  dbus_utils::ConnectToSignal<"ssv">(
      settings_proxy_, kFreedesktopSettingsInterface, kSettingChangedSignal,
      base::BindRepeating(&PortalSettingsLinux::OnPortalSettingChanged,
                          weak_ptr_factory_.GetWeakPtr()),
      base::BindOnce(&PortalSettingsLinux::OnSignalConnected,
                     weak_ptr_factory_.GetWeakPtr()));

  // Read all initial appearance preferences in a single round-trip.
  dbus_utils::CallMethod<"as", "a{sa{sv}}">(
      settings_proxy_, kFreedesktopSettingsInterface, kReadAllMethod,
      base::BindOnce(&PortalSettingsLinux::OnReadAll,
                     weak_ptr_factory_.GetWeakPtr()),
      std::vector<std::string>{kSettingsNamespace});
}

void PortalSettingsLinux::OnSignalConnected(const std::string& interface_name,
                                            const std::string& signal_name,
                                            bool connected) {
  // Nothing to do.  Continue using the toolkit setting if !connected.
}

void PortalSettingsLinux::OnPortalSettingChanged(
    dbus_utils::ConnectToSignalResultSig<"ssv"> result) {
  if (!result.has_value()) {
    LOG(ERROR) << "Received malformed Setting Changed signal from "
                  "org.freedesktop.portal.Settings";
    return;
  }

  auto& [namespace_changed, key_changed, value_variant] = result.value();

  if (namespace_changed != kSettingsNamespace) {
    return;
  }

  ApplySetting(key_changed, std::move(value_variant));
}

void PortalSettingsLinux::OnReadAll(
    dbus_utils::CallMethodResultSig<"a{sa{sv}}"> result) {
  if (!result.has_value()) {
    // Continue using toolkit settings.
    return;
  }

  auto& [all_settings] = result.value();
  auto it = all_settings.find(kSettingsNamespace);
  if (it == all_settings.end()) {
    return;
  }

  for (auto& [key, value] : it->second) {
    ApplySetting(key, std::move(value));
  }
}

void PortalSettingsLinux::ApplySetting(const std::string& key,
                                       dbus_utils::Variant value) {
  if (key == kColorSchemeKey) {
    auto new_color_scheme = std::move(value).Take<uint32_t>();
    if (!new_color_scheme.has_value()) {
      LOG(ERROR) << "Failed to read color-scheme value from portal setting";
      return;
    }

    SetColorScheme(FreedesktopColorSchemeToNativeThemeColorScheme(
        static_cast<FreedesktopColorScheme>(*new_color_scheme)));
  } else if (key == kAccentColorKey &&
             base::FeatureList::IsEnabled(features::kUsePortalAccentColor)) {
    SetAccentColor(std::move(value));
  } else if (key == kContrastKey) {
    SetContrast(std::move(value));
  } else if (key == kReducedMotionKey) {
    SetReducedMotion(std::move(value));
  } else if (key == kButtonPlacementKey) {
    SetButtonPlacement(std::move(value));
  }
}

void PortalSettingsLinux::SetColorScheme(
    NativeTheme::PreferredColorScheme color_scheme) {
  // Convert to the toolkit-independent tri-state used by `LinuxUiTheme`, where
  // `std::nullopt` means "no preference expressed" and makes the provider fall
  // back to the toolkit-derived scheme.
  //
  // This is only reached once the portal has answered, and the portal is
  // authoritative from that point on - including when it answers
  // `kNoPreference`, which resolves to light. The spec defines `0` only as "no
  // preference"; resolving that to light is what the rest of the ecosystem
  // does. Firefox maps portal `0` and `2` alike to its light color scheme and
  // consults the GTK theme only when the portal never answered, and
  // libadwaita's default color scheme is `PREFER_LIGHT`. It also matters
  // because GNOME reports its Light style (`color-scheme='default'`) as
  // no-preference rather than as an explicit light preference - its Settings UI
  // offers only "Default" and "Dark", so `0` is the only way to ask for light.
  //
  // Deferring to the provider's "is the toolkit window background dark?"
  // heuristic instead would permanently answer "dark" for themes that have no
  // light variant (Adwaita-dark, Yaru-dark, Breeze-Dark, ...), leaving those
  // users unable to leave dark mode at all. See crbug.com/462191707.
  //
  // `std::nullopt` is therefore reserved for "the portal never answered", which
  // is the provider's initial state.
  const bool prefer_dark =
      color_scheme == NativeTheme::PreferredColorScheme::kDark;

  // Push the portal color-scheme preference into each toolkit. `SetDarkTheme()`
  // toggles the toolkit's own dark/light variant for native widgets, while
  // `SetColorScheme()` routes the preference through the toolkit's
  // `OsSettingsProvider`, which is the single source of the web
  // `NativeTheme::preferred_color_scheme()` (via
  // `UpdateVariablesForToolkitSettings()`). Writing `preferred_color_scheme`
  // directly here would race with that provider-sourced write
  // (crbug.com/536445418).
  for (ui::LinuxUiTheme* linux_ui_theme : *linux_ui_themes_) {
    linux_ui_theme->SetDarkTheme(prefer_dark);
    linux_ui_theme->SetColorScheme(prefer_dark);
  }
}

void PortalSettingsLinux::SetAccentColor(dbus_utils::Variant variant) {
  auto color_tuple =
      std::move(variant).Take<std::tuple<double, double, double>>();
  if (!color_tuple.has_value()) {
    LOG(ERROR) << "Failed to read accent-color from variant";
    return;
  }

  auto& [r, g, b] = *color_tuple;
  bool valid = (r >= 0.0 && r <= 1.0) && (g >= 0.0 && g <= 1.0) &&
               (b >= 0.0 && b <= 1.0);

  std::optional<SkColor> accent_color;
  if (valid) {
    accent_color = SkColorSetRGB(r * 255, g * 255, b * 255);
  }

  // Push the accent color into the toolkit UI. Each toolkit routes it through
  // its `OsSettingsProvider` (`OsSettingsProviderGtk`/`OsSettingsProviderQt`),
  // which updates `NativeTheme::user_color()` via
  // `UpdateVariablesForToolkitSettings()` and notifies observers. Writing
  // `user_color` directly here would race with that provider-sourced write and
  // could be clobbered back to `nullopt` (crbug.com/536445418).
  for (ui::LinuxUiTheme* linux_ui_theme : *linux_ui_themes_) {
    linux_ui_theme->SetAccentColor(accent_color);
  }
}

void PortalSettingsLinux::SetContrast(dbus_utils::Variant variant) {
  auto contrast = std::move(variant).Take<uint32_t>();
  if (!contrast.has_value()) {
    LOG(ERROR) << "Failed to read contrast from variant";
    return;
  }

  // Per the org.freedesktop.portal.Settings spec, 1 means higher contrast and
  // 0 (or any unknown value) means no preference.
  const bool high_contrast =
      *contrast == static_cast<uint32_t>(FreedesktopContrast::kHigh);
  for (ui::LinuxUiTheme* linux_ui_theme : *linux_ui_themes_) {
    linux_ui_theme->SetHighContrast(high_contrast);
  }
}

void PortalSettingsLinux::SetReducedMotion(dbus_utils::Variant variant) {
  auto reduced_motion_value = std::move(variant).Take<uint32_t>();
  if (!reduced_motion_value.has_value()) {
    LOG(ERROR) << "Failed to read reduced-motion from variant";
    return;
  }

  // Per the org.freedesktop.portal.Settings spec, 1 means reduced motion and
  // 0 (or any unknown value) means no preference.
  const bool reduced_motion =
      *reduced_motion_value ==
      static_cast<uint32_t>(FreedesktopReducedMotion::kReduced);
  auto* linux_ui = LinuxUi::instance();
  if (!linux_ui || linux_ui->portal_reduced_motion() == reduced_motion) {
    return;
  }
  linux_ui->SetPortalReducedMotion(reduced_motion);
  gfx::Animation::UpdatePrefersReducedMotion();
}

void PortalSettingsLinux::SetButtonPlacement(dbus_utils::Variant variant) {
  auto placement =
      std::move(variant)
          .Take<
              std::tuple<std::vector<std::string>, std::vector<std::string>>>();
  if (!placement.has_value()) {
    LOG(ERROR) << "Failed to read button-placement from variant";
    return;
  }

  auto& [leading_names, trailing_names] = *placement;
  std::vector<views::FrameButton> leading_buttons;
  std::vector<views::FrameButton> trailing_buttons;
  base::EnumSet<views::FrameButton, views::FrameButton::kMinimize,
                views::FrameButton::kClose>
      seen_buttons;
  auto append_buttons = [&](const std::vector<std::string>& names,
                            std::vector<views::FrameButton>& out) {
    for (const std::string& name : names) {
      std::optional<views::FrameButton> button;
      if (name == "minimize") {
        button = views::FrameButton::kMinimize;
      } else if (name == "maximize") {
        button = views::FrameButton::kMaximize;
      } else if (name == "close") {
        button = views::FrameButton::kClose;
      }
      if (button && !seen_buttons.Has(*button)) {
        seen_buttons.Put(*button);
        out.push_back(*button);
      }
    }
  };
  append_buttons(leading_names, leading_buttons);
  append_buttons(trailing_names, trailing_buttons);

  has_portal_button_placement_ = true;
  LinuxUi::SetHasPortalWindowButtonOrder(true);

  auto* provider = views::WindowButtonOrderProvider::GetInstance();
  if (provider->leading_buttons() == leading_buttons &&
      provider->trailing_buttons() == trailing_buttons) {
    return;
  }
  provider->SetWindowButtonOrder(leading_buttons, trailing_buttons);
  LinuxUi::NotifyWindowButtonOrderChanged();
}

}  // namespace ui
