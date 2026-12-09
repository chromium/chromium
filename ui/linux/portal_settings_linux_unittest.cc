// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/linux/portal_settings_linux.h"

#include <map>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "components/dbus/utils/variant.h"
#include "components/dbus/utils/write_value.h"
#include "components/dbus/xdg/portal.h"
#include "dbus/mock_bus.h"
#include "dbus/mock_object_proxy.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/ui_base_features.h"
#include "ui/gfx/animation/animation.h"
#include "ui/linux/fake_linux_ui.h"
#include "ui/linux/window_button_order_observer.h"
#include "ui/native_theme/mock_os_settings_provider.h"
#include "ui/native_theme/native_theme.h"
#include "ui/views/window/frame_buttons.h"
#include "ui/views/window/window_button_order_provider.h"

namespace ui {

namespace {

class MockLinuxUi : public FakeLinuxUi {
 public:
  MOCK_METHOD(void, SetDarkTheme, (bool dark), (override));
  MOCK_METHOD(void,
              SetColorScheme,
              (std::optional<bool> prefer_dark),
              (override));
  MOCK_METHOD(void, SetAccentColor, (std::optional<SkColor> color), (override));
  MOCK_METHOD(void, SetHighContrast, (bool high_contrast), (override));
};

class CountingWindowButtonOrderObserver : public WindowButtonOrderObserver {
 public:
  void OnWindowButtonOrderingChange() override { ++count_; }
  int count() const { return count_; }

 private:
  int count_ = 0;
};

// Matches a method call to the specified dbus target.
MATCHER_P2(Calls, interface, member, "") {
  return arg->GetInterface() == interface && arg->GetMember() == member;
}

}  // namespace

using testing::_;
using testing::ElementsAre;
using testing::IsEmpty;
using testing::Mock;
using testing::Return;
using testing::StrictMock;

class PortalSettingsLinuxTest : public testing::Test {
 public:
  ~PortalSettingsLinuxTest() override = default;

 protected:
  // The web color scheme is sourced from the active `OsSettingsProvider` via
  // `UpdateVariablesForToolkitSettings()`, so it reflects what
  // `PortalSettingsLinux` pushed into the toolkit (emulated by the
  // `SetColorScheme` wiring below).
  bool PrefersDarkTheme() const {
    return NativeTheme::GetInstanceForNativeUi()->preferred_color_scheme() ==
           NativeTheme::PreferredColorScheme::kDark;
  }

  std::unique_ptr<dbus::Response> MakeReadAllResponse(
      std::map<std::string, dbus_utils::Variant> appearance_settings) {
    dbus::MethodCall method_call(
        PortalSettingsLinux::kFreedesktopSettingsInterface,
        PortalSettingsLinux::kReadAllMethod);
    method_call.SetSerial(123);
    auto response = dbus::Response::FromMethodCall(&method_call);
    dbus::MessageWriter writer(response.get());
    std::map<std::string, std::map<std::string, dbus_utils::Variant>> all;
    all.emplace(PortalSettingsLinux::kSettingsNamespace,
                std::move(appearance_settings));
    dbus_utils::WriteValue(writer, all);
    return response;
  }

  dbus::ObjectProxy::SignalCallback& setting_changed_callback() {
    return setting_changed_callback_;
  }
  dbus::ObjectProxy::OnConnectedCallback& signal_connected_callback() {
    return signal_connected_callback_;
  }
  dbus::ObjectProxy::ResponseOrErrorCallback& read_all_callback() {
    return read_all_callback_;
  }
  MockOsSettingsProvider& os_settings_provider() {
    return os_settings_provider_;
  }
  MockLinuxUi* mock_linux_ui() { return mock_linux_ui_.get(); }

 private:
  void SetUp() override {
    dbus_xdg::SetPortalStateForTesting(
        dbus_xdg::PortalRegistrarState::kSuccess);
    mock_bus_ = base::MakeRefCounted<dbus::MockBus>(dbus::Bus::Options());
    mock_dbus_proxy_ = base::MakeRefCounted<dbus::MockObjectProxy>(
        mock_bus_.get(), DBUS_SERVICE_DBUS, dbus::ObjectPath(DBUS_PATH_DBUS));
    mock_portal_proxy_ =
        base::MakeRefCounted<StrictMock<dbus::MockObjectProxy>>(
            mock_bus_.get(), PortalSettingsLinux::kFreedesktopSettingsService,
            dbus::ObjectPath(
                PortalSettingsLinux::kFreedesktopSettingsObjectPath));

    EXPECT_CALL(*mock_bus_, GetObjectProxy(DBUS_SERVICE_DBUS,
                                           dbus::ObjectPath(DBUS_PATH_DBUS)))
        .WillRepeatedly(Return(mock_dbus_proxy_.get()));

    EXPECT_CALL(*mock_bus_,
                GetObjectProxy(
                    PortalSettingsLinux::kFreedesktopSettingsService,
                    dbus::ObjectPath(
                        PortalSettingsLinux::kFreedesktopSettingsObjectPath)))
        .WillRepeatedly(Return(mock_portal_proxy_.get()));

    EXPECT_CALL(
        *mock_portal_proxy_,
        ConnectToSignal(PortalSettingsLinux::kFreedesktopSettingsInterface,
                        PortalSettingsLinux::kSettingChangedSignal, _, _))
        .WillOnce(
            [&](const std::string& interface_name,
                const std::string& signal_name,
                dbus::ObjectProxy::SignalCallback signal_callback,
                dbus::ObjectProxy::OnConnectedCallback on_connected_callback) {
              setting_changed_callback_ = signal_callback;
              signal_connected_callback_ = std::move(on_connected_callback);
            });

    EXPECT_CALL(*mock_portal_proxy_,
                CallMethodWithErrorResponse(
                    Calls(PortalSettingsLinux::kFreedesktopSettingsInterface,
                          PortalSettingsLinux::kReadAllMethod),
                    _, _))
        .WillOnce([&](dbus::MethodCall* method_call, int timeout_ms,
                      dbus::ObjectProxy::ResponseOrErrorCallback callback) {
          read_all_callback_ = std::move(callback);
        });

    mock_linux_ui_ = std::make_unique<MockLinuxUi>();
    old_linux_ui_ = LinuxUi::SetInstance(mock_linux_ui_.get());
    linux_ui_themes_ = std::vector<raw_ptr<LinuxUiTheme>>{mock_linux_ui_.get()};

    // In production, each toolkit's `SetColorScheme()`, `SetAccentColor()`, and
    // `SetHighContrast()` route the value through its `OsSettingsProvider`,
    // which is what drives the web `NativeTheme` via
    // `UpdateVariablesForToolkitSettings()`. Emulate that here so the
    // assertions below exercise the provider path rather than a direct write
    // from `PortalSettingsLinux`.
    ON_CALL(*mock_linux_ui_, SetColorScheme(_))
        .WillByDefault([this](std::optional<bool> prefer_dark) {
          os_settings_provider_.SetPreferredColorScheme(
              prefer_dark
                  ? (*prefer_dark ? NativeTheme::PreferredColorScheme::kDark
                                  : NativeTheme::PreferredColorScheme::kLight)
                  : NativeTheme::PreferredColorScheme::kNoPreference);
        });
    ON_CALL(*mock_linux_ui_, SetAccentColor(_))
        .WillByDefault([this](std::optional<SkColor> color) {
          if (color.has_value()) {
            os_settings_provider_.SetAccentColor(color.value());
          }
        });
    ON_CALL(*mock_linux_ui_, SetHighContrast(_))
        .WillByDefault([this](bool high_contrast) {
          os_settings_provider_.SetPreferredContrast(
              high_contrast ? NativeTheme::PreferredContrast::kMore
                            : NativeTheme::PreferredContrast::kNoPreference);
        });

    enable_portal_accent_color_.InitAndEnableFeature(
        features::kUsePortalAccentColor);

    // Baseline: no portal preference yet, so the toolkit-sourced scheme (here,
    // the mock provider) is "no preference".
    os_settings_provider_.SetPreferredColorScheme(
        NativeTheme::PreferredColorScheme::kNoPreference);
    os_settings_provider_.SetPreferredContrast(
        NativeTheme::PreferredContrast::kNoPreference);

    auto* button_provider = views::WindowButtonOrderProvider::GetInstance();
    original_leading_buttons_ = button_provider->leading_buttons();
    original_trailing_buttons_ = button_provider->trailing_buttons();
    button_provider->SetWindowButtonOrder(
        {}, {views::FrameButton::kMinimize, views::FrameButton::kMaximize,
             views::FrameButton::kClose});
    gfx::Animation::UpdatePrefersReducedMotion();

    portal_settings_ =
        std::make_unique<PortalSettingsLinux>(mock_bus_, &linux_ui_themes_);

    auto* const native_theme = ui::NativeTheme::GetInstanceForNativeUi();
    EXPECT_FALSE(PrefersDarkTheme());
    EXPECT_EQ(native_theme->preferred_color_scheme(),
              NativeTheme::PreferredColorScheme::kNoPreference);
    EXPECT_EQ(native_theme->preferred_contrast(),
              NativeTheme::PreferredContrast::kNoPreference);
    EXPECT_FALSE(native_theme->user_color().has_value());
  }

  void TearDown() override {
    portal_settings_.reset();
    views::WindowButtonOrderProvider::GetInstance()->SetWindowButtonOrder(
        original_leading_buttons_, original_trailing_buttons_);
    LinuxUi::SetInstance(old_linux_ui_);
    old_linux_ui_ = nullptr;
    gfx::Animation::UpdatePrefersReducedMotion();
    dbus_xdg::SetPortalStateForTesting(dbus_xdg::PortalRegistrarState::kIdle);
  }

  raw_ptr<LinuxUi> old_linux_ui_ = nullptr;
  std::unique_ptr<MockLinuxUi> mock_linux_ui_;
  std::vector<raw_ptr<LinuxUiTheme>> linux_ui_themes_;

  MockOsSettingsProvider os_settings_provider_;
  std::vector<views::FrameButton> original_leading_buttons_;
  std::vector<views::FrameButton> original_trailing_buttons_;

  scoped_refptr<dbus::MockBus> mock_bus_;
  scoped_refptr<dbus::MockObjectProxy> mock_dbus_proxy_;
  scoped_refptr<dbus::MockObjectProxy> mock_portal_proxy_;

  dbus::ObjectProxy::SignalCallback setting_changed_callback_;
  dbus::ObjectProxy::OnConnectedCallback signal_connected_callback_;
  dbus::ObjectProxy::ResponseOrErrorCallback read_all_callback_;

  base::test::ScopedFeatureList enable_portal_accent_color_;

  std::unique_ptr<PortalSettingsLinux> portal_settings_;
};

TEST_F(PortalSettingsLinuxTest, UseNativeThemeSetting) {
  // Without a portal preference, the toolkit-sourced scheme (the provider)
  // drives the web theme directly; `PortalSettingsLinux` is not involved.
  os_settings_provider().SetPreferredColorScheme(
      NativeTheme::PreferredColorScheme::kDark);
  EXPECT_TRUE(PrefersDarkTheme());
  os_settings_provider().SetPreferredColorScheme(
      NativeTheme::PreferredColorScheme::kLight);
  EXPECT_FALSE(PrefersDarkTheme());

  // Let `PortalSettingsLinux` know the DBus method call and signal connection
  // failed.
  dbus::MethodCall method_call(
      PortalSettingsLinux::kFreedesktopSettingsInterface,
      PortalSettingsLinux::kReadAllMethod);
  method_call.SetSerial(123);
  auto error = dbus::ErrorResponse::FromMethodCall(
      &method_call, "org.freedesktop.DBus.Error.Failed", "");
  std::move(read_all_callback()).Run(nullptr, error.get());
  std::move(signal_connected_callback())
      .Run(PortalSettingsLinux::kFreedesktopSettingsInterface,
           PortalSettingsLinux::kSettingChangedSignal, false);

  // The toolkit-sourced scheme should still drive the web theme.
  os_settings_provider().SetPreferredColorScheme(
      NativeTheme::PreferredColorScheme::kDark);
  EXPECT_TRUE(PrefersDarkTheme());
  os_settings_provider().SetPreferredColorScheme(
      NativeTheme::PreferredColorScheme::kLight);
  EXPECT_FALSE(PrefersDarkTheme());
}

TEST_F(PortalSettingsLinuxTest, UsePortalSetting) {
  // Let `PortalSettingsLinux` know the DBus method call and signal connection
  // succeeded.
  std::map<std::string, dbus_utils::Variant> settings;
  settings.emplace(PortalSettingsLinux::kColorSchemeKey,
                   dbus_utils::Variant::Wrap<"u">(static_cast<uint32_t>(
                       PortalSettingsLinux::FreedesktopColorScheme::kDark)));
  auto response = MakeReadAllResponse(std::move(settings));
  // `PortalSettingsLinux` pushes the portal preference into the toolkit:
  // SetDarkTheme() for native widgets, and SetColorScheme() for the web theme
  // (via the provider).
  EXPECT_CALL(*mock_linux_ui(), SetDarkTheme(true));
  EXPECT_CALL(*mock_linux_ui(), SetColorScheme(std::optional<bool>(true)));
  std::move(read_all_callback()).Run(response.get(), nullptr);
  EXPECT_TRUE(PrefersDarkTheme());

  // Changes in the portal preference should be processed by
  // `PortalSettingsLinux` and the web theme should be updated.
  dbus::Signal signal(PortalSettingsLinux::kFreedesktopSettingsInterface,
                      PortalSettingsLinux::kSettingChangedSignal);
  dbus::MessageWriter signal_writer(&signal);
  signal_writer.AppendString(PortalSettingsLinux::kSettingsNamespace);
  signal_writer.AppendString(PortalSettingsLinux::kColorSchemeKey);
  signal_writer.AppendVariantOfUint32(static_cast<uint32_t>(
      PortalSettingsLinux::FreedesktopColorScheme::kLight));
  EXPECT_CALL(*mock_linux_ui(), SetDarkTheme(false));
  EXPECT_CALL(*mock_linux_ui(), SetColorScheme(std::optional<bool>(false)));
  std::move(setting_changed_callback()).Run(&signal);
  EXPECT_FALSE(PrefersDarkTheme());
}

// The portal's "no preference" must be pushed into the toolkit as an explicit
// non-dark preference rather than as `std::nullopt`. `std::nullopt` means "the
// portal never answered" and makes the provider fall back to its
// toolkit-derived scheme, which answers "dark" forever for themes with no light
// variant. GNOME reports its Light style as no-preference, so treating it as
// "ask the toolkit" leaves the browser stuck in dark mode.
// Regression test for crbug.com/462191707.
TEST_F(PortalSettingsLinuxTest, UsePortalSettingNoPreference) {
  // Start from an explicit dark portal preference.
  std::map<std::string, dbus_utils::Variant> settings;
  settings.emplace(PortalSettingsLinux::kColorSchemeKey,
                   dbus_utils::Variant::Wrap<"u">(static_cast<uint32_t>(
                       PortalSettingsLinux::FreedesktopColorScheme::kDark)));
  auto response = MakeReadAllResponse(std::move(settings));
  EXPECT_CALL(*mock_linux_ui(), SetDarkTheme(true));
  EXPECT_CALL(*mock_linux_ui(), SetColorScheme(std::optional<bool>(true)));
  std::move(read_all_callback()).Run(response.get(), nullptr);
  EXPECT_TRUE(PrefersDarkTheme());
  Mock::VerifyAndClearExpectations(mock_linux_ui());

  // Switching to "no preference" must leave dark mode, and must express that as
  // `false` so the provider does not fall back to the toolkit-derived scheme.
  dbus::Signal signal(PortalSettingsLinux::kFreedesktopSettingsInterface,
                      PortalSettingsLinux::kSettingChangedSignal);
  dbus::MessageWriter signal_writer(&signal);
  signal_writer.AppendString(PortalSettingsLinux::kSettingsNamespace);
  signal_writer.AppendString(PortalSettingsLinux::kColorSchemeKey);
  signal_writer.AppendVariantOfUint32(static_cast<uint32_t>(
      PortalSettingsLinux::FreedesktopColorScheme::kNoPreference));
  EXPECT_CALL(*mock_linux_ui(), SetDarkTheme(false));
  EXPECT_CALL(*mock_linux_ui(), SetColorScheme(std::optional<bool>(false)));
  std::move(setting_changed_callback()).Run(&signal);
  EXPECT_FALSE(PrefersDarkTheme());
}

TEST_F(PortalSettingsLinuxTest, UsePortalAccentColor) {
  // Let `PortalSettingsLinux` know the DBus method call succeeded.
  std::map<std::string, dbus_utils::Variant> settings;
  settings.emplace(
      PortalSettingsLinux::kAccentColorKey,
      dbus_utils::Variant::Wrap<"(ddd)">(std::make_tuple(0.0, 0.5, 1.0)));
  auto response = MakeReadAllResponse(std::move(settings));
  static constexpr std::optional<SkColor> kExpectedColor1 =
      SkColorSetRGB(0, 127, 255);
  EXPECT_CALL(*mock_linux_ui(), SetAccentColor(kExpectedColor1));
  std::move(read_all_callback()).Run(response.get(), nullptr);
  auto* const native_theme = ui::NativeTheme::GetInstanceForNativeUi();
  EXPECT_EQ(native_theme->user_color(), kExpectedColor1);
  Mock::VerifyAndClearExpectations(mock_linux_ui());

  // Changes in the portal accent color should be processed by
  // `PortalSettingsLinux` and the native theme should be updated.
  dbus::Signal signal(PortalSettingsLinux::kFreedesktopSettingsInterface,
                      PortalSettingsLinux::kSettingChangedSignal);
  dbus::MessageWriter signal_writer(&signal);
  signal_writer.AppendString(PortalSettingsLinux::kSettingsNamespace);
  signal_writer.AppendString(PortalSettingsLinux::kAccentColorKey);
  dbus_utils::Variant::Wrap<"(ddd)">(std::make_tuple(1.0, 0.5, 0.0))
      .Write(signal_writer);
  static constexpr std::optional<SkColor> kExpectedColor2 =
      SkColorSetRGB(255, 127, 0);
  EXPECT_CALL(*mock_linux_ui(), SetAccentColor(kExpectedColor2));
  std::move(setting_changed_callback()).Run(&signal);
  EXPECT_EQ(native_theme->user_color(), kExpectedColor2);
}

TEST_F(PortalSettingsLinuxTest, UsePortalContrast) {
  std::map<std::string, dbus_utils::Variant> settings;
  settings.emplace(PortalSettingsLinux::kContrastKey,
                   dbus_utils::Variant::Wrap<"u">(static_cast<uint32_t>(
                       PortalSettingsLinux::FreedesktopContrast::kHigh)));
  auto response = MakeReadAllResponse(std::move(settings));
  EXPECT_CALL(*mock_linux_ui(), SetHighContrast(true));
  std::move(read_all_callback()).Run(response.get(), nullptr);
  auto* const native_theme = ui::NativeTheme::GetInstanceForNativeUi();
  EXPECT_EQ(native_theme->preferred_contrast(),
            NativeTheme::PreferredContrast::kMore);
  Mock::VerifyAndClearExpectations(mock_linux_ui());

  // Returning to 0 (no preference) or an unknown value clears high contrast.
  for (uint32_t value : {0u, 42u}) {
    dbus::Signal signal(PortalSettingsLinux::kFreedesktopSettingsInterface,
                        PortalSettingsLinux::kSettingChangedSignal);
    dbus::MessageWriter signal_writer(&signal);
    signal_writer.AppendString(PortalSettingsLinux::kSettingsNamespace);
    signal_writer.AppendString(PortalSettingsLinux::kContrastKey);
    signal_writer.AppendVariantOfUint32(value);
    EXPECT_CALL(*mock_linux_ui(), SetHighContrast(false));
    setting_changed_callback().Run(&signal);
    EXPECT_EQ(native_theme->preferred_contrast(),
              NativeTheme::PreferredContrast::kNoPreference);
    Mock::VerifyAndClearExpectations(mock_linux_ui());
  }
}

TEST_F(PortalSettingsLinuxTest, UsePortalReducedMotion) {
  int animation_callbacks = 0;
  auto subscription = LinuxUi::RegisterAnimationsEnabledCallback(
      base::BindLambdaForTesting([&] { ++animation_callbacks; }));
  EXPECT_FALSE(gfx::Animation::PrefersReducedMotion());

  std::map<std::string, dbus_utils::Variant> settings;
  settings.emplace(
      PortalSettingsLinux::kReducedMotionKey,
      dbus_utils::Variant::Wrap<"u">(static_cast<uint32_t>(
          PortalSettingsLinux::FreedesktopReducedMotion::kReduced)));
  auto response = MakeReadAllResponse(std::move(settings));
  std::move(read_all_callback()).Run(response.get(), nullptr);
  EXPECT_EQ(animation_callbacks, 1);
  EXPECT_TRUE(mock_linux_ui()->portal_reduced_motion());
  EXPECT_TRUE(gfx::Animation::PrefersReducedMotion());

  dbus::Signal signal(PortalSettingsLinux::kFreedesktopSettingsInterface,
                      PortalSettingsLinux::kSettingChangedSignal);
  dbus::MessageWriter signal_writer(&signal);
  signal_writer.AppendString(PortalSettingsLinux::kSettingsNamespace);
  signal_writer.AppendString(PortalSettingsLinux::kReducedMotionKey);
  signal_writer.AppendVariantOfUint32(static_cast<uint32_t>(
      PortalSettingsLinux::FreedesktopReducedMotion::kNoPreference));
  setting_changed_callback().Run(&signal);
  EXPECT_EQ(animation_callbacks, 2);
  EXPECT_FALSE(mock_linux_ui()->portal_reduced_motion());
  EXPECT_FALSE(gfx::Animation::PrefersReducedMotion());
}

TEST_F(PortalSettingsLinuxTest, UsePortalButtonPlacement) {
  CountingWindowButtonOrderObserver observer;
  base::ScopedObservation<LinuxUi, WindowButtonOrderObserver> observation(
      &observer);
  observation.Observe(mock_linux_ui());

  // Unknown names and duplicate buttons across tuples must be ignored.
  std::map<std::string, dbus_utils::Variant> settings;
  settings.emplace(PortalSettingsLinux::kButtonPlacementKey,
                   dbus_utils::Variant::Wrap<"(asas)">(std::make_tuple(
                       std::vector<std::string>{"close", "maximize", "unknown"},
                       std::vector<std::string>{"close", "appmenu"})));
  auto response = MakeReadAllResponse(std::move(settings));
  std::move(read_all_callback()).Run(response.get(), nullptr);

  auto* button_provider = views::WindowButtonOrderProvider::GetInstance();
  EXPECT_TRUE(LinuxUi::HasPortalWindowButtonOrder());
  EXPECT_EQ(observer.count(), 1);
  EXPECT_THAT(
      button_provider->leading_buttons(),
      ElementsAre(views::FrameButton::kClose, views::FrameButton::kMaximize));
  EXPECT_THAT(button_provider->trailing_buttons(), IsEmpty());

  // SettingChanged updates the button placement dynamically.
  dbus::Signal signal(PortalSettingsLinux::kFreedesktopSettingsInterface,
                      PortalSettingsLinux::kSettingChangedSignal);
  dbus::MessageWriter signal_writer(&signal);
  signal_writer.AppendString(PortalSettingsLinux::kSettingsNamespace);
  signal_writer.AppendString(PortalSettingsLinux::kButtonPlacementKey);
  dbus_utils::Variant::Wrap<"(asas)">(
      std::make_tuple(
          std::vector<std::string>{},
          std::vector<std::string>{"minimize", "maximize", "close"}))
      .Write(signal_writer);
  setting_changed_callback().Run(&signal);

  EXPECT_EQ(observer.count(), 2);
  EXPECT_THAT(button_provider->leading_buttons(), IsEmpty());
  EXPECT_THAT(
      button_provider->trailing_buttons(),
      ElementsAre(views::FrameButton::kMinimize, views::FrameButton::kMaximize,
                  views::FrameButton::kClose));
}

}  // namespace ui
