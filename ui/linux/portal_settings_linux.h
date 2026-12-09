// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_LINUX_PORTAL_SETTINGS_LINUX_H_
#define UI_LINUX_PORTAL_SETTINGS_LINUX_H_

#include <optional>
#include <string>
#include <vector>

#include "base/gtest_prod_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "components/dbus/utils/call_method.h"
#include "components/dbus/utils/connect_to_signal.h"
#include "components/dbus/utils/variant.h"
#include "ui/native_theme/native_theme.h"

namespace dbus {
class Bus;
class ObjectProxy;
}  // namespace dbus

namespace ui {

class LinuxUiTheme;
class PortalSettingsLinuxTest;

// Reads standardized `org.freedesktop.appearance` preferences (`color-scheme`,
// `accent-color`, `contrast`, `reduced-motion`, and `button-placement`) from
// `org.freedesktop.portal.Settings` and pushes them into each toolkit's
// `OsSettingsProvider` (`OsSettingsProviderGtk`/`OsSettingsProviderQt`),
// `LinuxUi`, and `views::WindowButtonOrderProvider`. When the portal or a key
// is unavailable, Chromium falls back to toolkit-derived values.
class PortalSettingsLinux {
 public:
  PortalSettingsLinux();
  PortalSettingsLinux(
      scoped_refptr<dbus::Bus> bus,
      const std::vector<raw_ptr<LinuxUiTheme>>* linux_ui_themes);
  PortalSettingsLinux(const PortalSettingsLinux&) = delete;
  PortalSettingsLinux& operator=(const PortalSettingsLinux&) = delete;
  ~PortalSettingsLinux();

 private:
  friend class PortalSettingsLinuxTest;
  FRIEND_TEST_ALL_PREFIXES(PortalSettingsLinuxTest, UseNativeThemeSetting);
  FRIEND_TEST_ALL_PREFIXES(PortalSettingsLinuxTest, UsePortalSetting);
  FRIEND_TEST_ALL_PREFIXES(PortalSettingsLinuxTest,
                           UsePortalSettingNoPreference);
  FRIEND_TEST_ALL_PREFIXES(PortalSettingsLinuxTest, UsePortalAccentColor);
  FRIEND_TEST_ALL_PREFIXES(PortalSettingsLinuxTest, UsePortalContrast);
  FRIEND_TEST_ALL_PREFIXES(PortalSettingsLinuxTest, UsePortalReducedMotion);
  FRIEND_TEST_ALL_PREFIXES(PortalSettingsLinuxTest, UsePortalButtonPlacement);

  constexpr static char kFreedesktopSettingsService[] =
      "org.freedesktop.portal.Desktop";
  constexpr static char kFreedesktopSettingsObjectPath[] =
      "/org/freedesktop/portal/desktop";
  constexpr static char kFreedesktopSettingsInterface[] =
      "org.freedesktop.portal.Settings";
  constexpr static char kSettingChangedSignal[] = "SettingChanged";
  constexpr static char kReadAllMethod[] = "ReadAll";
  constexpr static char kSettingsNamespace[] = "org.freedesktop.appearance";
  constexpr static char kColorSchemeKey[] = "color-scheme";
  constexpr static char kAccentColorKey[] = "accent-color";
  constexpr static char kContrastKey[] = "contrast";
  constexpr static char kReducedMotionKey[] = "reduced-motion";
  constexpr static char kButtonPlacementKey[] = "button-placement";

  enum class FreedesktopColorScheme {
    // These constants are defined by the org.freedesktop.portal.Settings spec.
    kNoPreference = 0,
    kDark = 1,
    kLight = 2,
  };

  enum class FreedesktopContrast {
    // These constants are defined by the org.freedesktop.portal.Settings spec.
    kNoPreference = 0,
    kHigh = 1,
  };

  enum class FreedesktopReducedMotion {
    // These constants are defined by the org.freedesktop.portal.Settings spec.
    kNoPreference = 0,
    kReduced = 1,
  };

  static NativeTheme::PreferredColorScheme
  FreedesktopColorSchemeToNativeThemeColorScheme(
      PortalSettingsLinux::FreedesktopColorScheme color_scheme);

  // D-Bus async handlers
  void OnPortalRequestResult(uint32_t version);
  void OnSignalConnected(const std::string& interface_name,
                         const std::string& signal_name,
                         bool connected);
  void OnPortalSettingChanged(
      dbus_utils::ConnectToSignalResultSig<"ssv"> result);
  void OnReadAll(dbus_utils::CallMethodResultSig<"a{sa{sv}}"> result);

  void ApplySetting(const std::string& key, dbus_utils::Variant value);

  // Pushes the portal color-scheme preference into each toolkit's
  // `OsSettingsProvider`, which sources the web theme.
  void SetColorScheme(NativeTheme::PreferredColorScheme color_scheme);

  void SetAccentColor(dbus_utils::Variant variant);

  void SetContrast(dbus_utils::Variant variant);

  void SetReducedMotion(dbus_utils::Variant variant);

  void SetButtonPlacement(dbus_utils::Variant variant);

  raw_ptr<const std::vector<raw_ptr<LinuxUiTheme>>> linux_ui_themes_;

  scoped_refptr<dbus::Bus> bus_;
  raw_ptr<dbus::ObjectProxy> settings_proxy_;
  bool has_portal_button_placement_ = false;

  base::WeakPtrFactory<PortalSettingsLinux> weak_ptr_factory_{this};
};

}  // namespace ui

#endif  // UI_LINUX_PORTAL_SETTINGS_LINUX_H_
