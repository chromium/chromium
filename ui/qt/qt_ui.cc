// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// IMPORTANT NOTE: All QtUi members that use `shim_` must be decorated
// with DISABLE_CFI_VCALL.

#include "ui/qt/qt_ui.h"

#include <dlfcn.h>

#include <algorithm>
#include <array>

#include "base/check.h"
#include "base/command_line.h"
#include "base/compiler_specific.h"
#include "base/environment.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/nix/xdg_util.h"
#include "base/notreached.h"
#include "base/path_service.h"
#include "base/scoped_environment_variable_override.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/task/single_thread_task_runner.h"
#include "cc/paint/paint_canvas.h"
#include "chrome/browser/themes/theme_properties.h"  // nogncheck
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/ime/linux/linux_input_method_context.h"
#include "ui/base/ime/text_edit_commands.h"
#include "ui/base/ui_base_switches.h"
#include "ui/color/color_mixer.h"
#include "ui/color/color_provider.h"
#include "ui/color/color_provider_manager.h"
#include "ui/color/color_recipe.h"
#include "ui/color/color_transform.h"
#include "ui/gfx/color_palette.h"
#include "ui/gfx/color_utils.h"
#include "ui/gfx/font.h"
#include "ui/gfx/font_render_params.h"
#include "ui/gfx/font_render_params_linux.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_skia_rep.h"
#include "ui/gfx/image/image_skia_source.h"
#include "ui/linux/device_scale_factor_observer.h"
#include "ui/linux/linux_key_bindings_handler.h"
#include "ui/linux/linux_ui.h"
#include "ui/linux/linux_ui_delegate.h"
#include "ui/linux/nav_button_provider.h"
#include "ui/qt/native_theme_qt.h"
#include "ui/qt/os_settings_provider_qt.h"
#include "ui/qt/qt_interface.h"
#include "ui/shell_dialogs/select_file_dialog.h"
#include "ui/shell_dialogs/select_file_policy.h"
#include "ui/views/controls/button/label_button_border.h"

#if BUILDFLAG(ENABLE_PRINTING)
#include "printing/print_dialog_linux_interface.h"  // nogncheck
#endif

#if defined(USE_GSETTINGS)
#include "ui/base/glib/gsettings.h"
#endif

namespace qt {

namespace {

void* LoadLibrary(const base::FilePath& path) {
  return dlopen(path.value().c_str(), RTLD_NOW | RTLD_GLOBAL);
}

bool PreferQt6() {
  auto* cmd = base::CommandLine::ForCurrentProcess();
  if (cmd->HasSwitch(switches::kQtVersionFlag)) {
    std::string qt_version_string =
        cmd->GetSwitchValueASCII(switches::kQtVersionFlag);
    unsigned int qt_version = 0;
    if (base::StringToUint(qt_version_string, &qt_version)) {
      switch (qt_version) {
        case 5:
          return false;
        case 6:
          return true;
        default:
          LOG(ERROR) << "Unsupported QT version " << qt_version;
      }
    } else {
      LOG(ERROR) << "Unable to parse QT version " << qt_version_string;
    }
  }

  auto env = base::Environment::Create();
  auto desktop = base::nix::GetDesktopEnvironment(env.get());
  return desktop == base::nix::DESKTOP_ENVIRONMENT_KDE6;
}

int Qt5WeightToCssWeight(int weight) {
  struct Mapping {
    int qt_weight;
    int css_weight;
  };
  constexpr auto kMapping = std::to_array<Mapping>({
      // https://doc.qt.io/qt-5/qfont.html#Weight-enum
      {0, 100},
      {12, 200},
      {25, 300},
      {50, 400},
      {57, 500},
      {63, 600},
      {75, 700},
      {81, 800},
      {87, 900},
      {99, 1000},
  });

  weight = std::clamp(weight, 0, 99);
  for (size_t i = 0; i < kMapping.size() - 1; i++) {
    const auto& lo = kMapping[i];
    const auto& hi = kMapping[i + 1];
    if (weight <= hi.qt_weight) {
      return (weight - lo.qt_weight) * (hi.css_weight - lo.css_weight) /
                 (hi.qt_weight - lo.qt_weight) +
             lo.css_weight;
    }
  }
  NOTREACHED();
}

gfx::FontRenderParams::Hinting QtHintingToGfxHinting(
    qt::FontHinting hinting,
    gfx::FontRenderParams::Hinting default_hinting) {
  switch (hinting) {
    case FontHinting::kDefault:
      return default_hinting;
    case FontHinting::kNone:
      return gfx::FontRenderParams::HINTING_NONE;
    case FontHinting::kLight:
      return gfx::FontRenderParams::HINTING_SLIGHT;
    case FontHinting::kFull:
      return gfx::FontRenderParams::HINTING_FULL;
  }
}

bool IsLibraryLoaded(const char* soname, const char* name) {
  void* handle = dlopen(soname, RTLD_LAZY | RTLD_NOLOAD);
  if (!handle) {
    handle = dlopen(name, RTLD_LAZY | RTLD_NOLOAD);
  }
  if (handle) {
    dlclose(handle);
    return true;
  }
  return false;
}

bool IsGtk4Loaded() {
  return IsLibraryLoaded("libgtk-4.so.1", "libgtk-4.so");
}

bool IsGtkLoaded() {
  return IsGtk4Loaded() || IsLibraryLoaded("libgtk-3.so.0", "libgtk-3.so");
}

bool IsGtkStyle(std::string_view style) {
  return base::EqualsCaseInsensitiveASCII(style, "gtk") ||
         base::EqualsCaseInsensitiveASCII(style, "gtk2") ||
         base::EqualsCaseInsensitiveASCII(style, "gtk3");
}

// Returns the value of `key` in `section` of the INI-style file at `path`.
std::optional<std::string> ReadIniValue(const base::FilePath& path,
                                        std::string_view section,
                                        std::string_view key) {
  std::string contents;
  if (!base::ReadFileToString(path, &contents)) {
    return std::nullopt;
  }
  const std::string section_header = base::StrCat({"[", section, "]"});
  bool in_section = false;
  for (std::string_view line : base::SplitStringPiece(
           contents, "\n", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY)) {
    if (line.starts_with('[')) {
      in_section = line == section_header;
      continue;
    }
    auto key_value = base::SplitStringOnce(line, '=');
    if (in_section && key_value &&
        base::TrimWhitespaceASCII(key_value->first, base::TRIM_ALL) == key) {
      return std::string(
          base::TrimWhitespaceASCII(key_value->second, base::TRIM_ALL));
    }
  }
  return std::nullopt;
}

// Returns the QT style configured in the config file of `platform_theme`, for
// platform themes that choose the style themselves (LXQt, qt5ct and qt6ct).
std::optional<std::string> GetPlatformThemeStyle(
    base::Environment* env,
    std::string_view platform_theme) {
  const base::FilePath config_dir = base::nix::GetXDGDirectory(
      env, base::nix::kXdgConfigHomeEnvVar, base::nix::kDotConfigDir);
  if (platform_theme == "lxqt") {
    return ReadIniValue(config_dir.Append("lxqt/lxqt.conf"), "Qt", "style");
  }
  if (platform_theme == "qt5ct" || platform_theme == "qt6ct") {
    return ReadIniValue(config_dir.Append(platform_theme)
                            .Append(base::StrCat({platform_theme, ".conf"})),
                        "Appearance", "style");
  }
  return std::nullopt;
}

// Determines if running in a GTK-based desktop environment by inspecting the
// same environment variables that Qt's QGenericUnixTheme uses.
// This logic has been stable across Qt 5 and Qt 6 and is unlikely to change,
// as doing so would break theme auto-detection across standard Unix desktop
// environments.
bool IsGtkDesktop(base::Environment* env) {
  std::string xdg_desktop = env->GetVar("XDG_CURRENT_DESKTOP").value_or("");
  if (!xdg_desktop.empty()) {
    xdg_desktop = base::ToUpperASCII(xdg_desktop);
    // Qt splits XDG_CURRENT_DESKTOP by ':' and checks if any part is one of
    // the GTK-based environments: GNOME, X-CINNAMON, UNITY, MATE, XFCE, LXDE.
    // PANTHEON and COSMIC are also checked as they are GTK-based or
    // GNOME-derived.
    for (const auto& part :
         base::SplitStringPiece(xdg_desktop, ":", base::TRIM_WHITESPACE,
                                base::SPLIT_WANT_NONEMPTY)) {
      if (part == "GNOME" || part == "X-CINNAMON" || part == "CINNAMON" ||
          part == "UNITY" || part == "MATE" || part == "XFCE" ||
          part == "LXDE" || part == "PANTHEON" || part == "COSMIC") {
        return true;
      }
    }
    return false;
  }

  // Classic fallbacks used by Qt when XDG_CURRENT_DESKTOP is empty.
  if (env->HasVar("GNOME_DESKTOP_SESSION_ID")) {
    return true;
  }

  std::string desktop_session = env->GetVar("DESKTOP_SESSION").value_or("");
  desktop_session = base::ToLowerASCII(desktop_session);
  // Extract the basename of the desktop session if it's a path.
  size_t last_slash = desktop_session.find_last_of('/');
  if (last_slash != std::string::npos) {
    desktop_session = desktop_session.substr(last_slash + 1);
  }
  return desktop_session == "gnome" || desktop_session == "mate" ||
         desktop_session == "xfce" || desktop_session == "xubuntu" ||
         desktop_session == "cinnamon" || desktop_session == "lxde" ||
         desktop_session == "pantheon";
}

// Returns true if QT must be prevented from loading GTK3 (eg. via its GTK3
// platform theme or style plugins).
bool ShouldPreventQtFromLoadingGtk3(ui::LinuxUiBackend backend) {
  // GTK3 and GTK4 symbols collide, so GTK3 can't be loaded if Chrome is using
  // GTK4.
  if (IsGtk4Loaded()) {
    return true;
  }
  // On Wayland, GDK3 aborts during initialization if the GSettings font
  // schemas are invalid.  This is the case where GtkUi refuses to initialize,
  // and QT is used as a fallback.  See https://crbug.com/573086583.
#if defined(USE_GSETTINGS)
  return backend == ui::LinuxUiBackend::kWayland &&
         !ui::AreGdkWaylandFontSchemasValid();
#else
  return false;
#endif
}

}  // namespace

std::vector<std::unique_ptr<base::ScopedEnvironmentVariableOverride>>
GetGtkQtCollisionPreventionOverrides(bool gtk_loaded, bool prevent_gtk3) {
  std::vector<std::unique_ptr<base::ScopedEnvironmentVariableOverride>>
      env_overrides;
  // GTK2 collides with both GTK3 and GTK4, so it must be blocked whenever GTK
  // is loaded. GTK3 must only be blocked when `prevent_gtk3` is set.
  if (!gtk_loaded && !prevent_gtk3) {
    return env_overrides;
  }

  auto env = base::Environment::Create();
  const bool is_gtk_desktop = prevent_gtk3 && IsGtkDesktop(env.get());

  auto platform_theme_opt = env->GetVar("QT_QPA_PLATFORMTHEME");
  const std::string platform_theme = platform_theme_opt.value_or("");
  const bool has_gtk_platform_theme =
      platform_theme == "gtk2" ||
      (prevent_gtk3 && (platform_theme == "gnome" || platform_theme == "gtk3"));

  // If the platform theme is explicitly set to a clashing GTK-based theme,
  // or if it is unset and the current desktop environment is GTK-based,
  // override it to a custom non-existent theme to prevent loading GTK
  // plugins.
  if (has_gtk_platform_theme ||
      (!platform_theme_opt.has_value() && is_gtk_desktop)) {
    env_overrides.push_back(
        std::make_unique<base::ScopedEnvironmentVariableOverride>(
            "QT_QPA_PLATFORMTHEME", "chromium-fallback"));
  }

  // To prevent Qt's fallback/auto-detection logic from loading the GTK3
  // platform theme plugin (e.g. if the explicitly set theme plugin like qt5ct
  // is missing, or if overridden to "chromium-fallback"), unset the
  // desktop environment variables during initialization if running on a
  // GTK-based desktop or if a GTK-based platform theme was requested.
  if (prevent_gtk3 && (is_gtk_desktop || has_gtk_platform_theme)) {
    env_overrides.push_back(
        std::make_unique<base::ScopedEnvironmentVariableOverride>(
            "XDG_CURRENT_DESKTOP"));
    env_overrides.push_back(
        std::make_unique<base::ScopedEnvironmentVariableOverride>(
            "DESKTOP_SESSION"));
    env_overrides.push_back(
        std::make_unique<base::ScopedEnvironmentVariableOverride>(
            "GNOME_DESKTOP_SESSION_ID"));
    env_overrides.push_back(
        std::make_unique<base::ScopedEnvironmentVariableOverride>(
            "KDE_FULL_SESSION"));
  }

  // GTK styles load GTK2 (qt5-style-plugins). The style comes from
  // QT_STYLE_OVERRIDE, or else from the platform theme, which may read it
  // from its own config file. Force the built-in Fusion style: an invalid
  // style would make QT fall back to the platform theme's style.
  std::optional<std::string> style = env->GetVar("QT_STYLE_OVERRIDE");
  if (!style.has_value()) {
    style = GetPlatformThemeStyle(env.get(), platform_theme);
  }
  if (style.has_value() && IsGtkStyle(*style)) {
    env_overrides.push_back(
        std::make_unique<base::ScopedEnvironmentVariableOverride>(
            "QT_STYLE_OVERRIDE", "Fusion"));
  }

  return env_overrides;
}

QtUi::QtUi(ui::LinuxUi* fallback_linux_ui)
    : fallback_linux_ui_(fallback_linux_ui) {}

QtUi::~QtUi() = default;

std::unique_ptr<ui::LinuxInputMethodContext> QtUi::CreateInputMethodContext(
    ui::LinuxInputMethodContextDelegate* delegate) const {
  return fallback_linux_ui_
             ? fallback_linux_ui_->CreateInputMethodContext(delegate)
             : nullptr;
}

gfx::FontRenderParams QtUi::GetDefaultFontRenderParams() {
  if (!font_params_.has_value()) {
    InitializeFontSettings();
  }
  return *font_params_;
}

ui::SelectFileDialog* QtUi::CreateSelectFileDialog(
    ui::SelectFileDialogListener* listener,
    std::unique_ptr<ui::SelectFilePolicy> policy) const {
  return fallback_linux_ui_ ? fallback_linux_ui_->CreateSelectFileDialog(
                                  listener, std::move(policy))
                            : nullptr;
}

DISABLE_CFI_DLSYM
DISABLE_CFI_VCALL
bool QtUi::Initialize() {
  // Under certain conditions, a hang may occur in libICE when reading from the
  // ICE connection.  Chrome doesn't use QT's session save/restore capabilities
  // and instead manages it's own sessions, so this is not needed anyway.  Unset
  // SESSION_MANAGER to prevent creating an ICE connection.  See [1] and [2].
  // [1] https://crbug.com/1450759
  // [2] https://bugreports.qt.io/browse/QTBUG-38599
  base::ScopedEnvironmentVariableOverride session_manager("SESSION_MANAGER");

  // Disable QT input device handling since it's not needed and may result in
  // crashes on certain device changes. See [3].
  // [3] https://crbug.com/396193145
  base::ScopedEnvironmentVariableOverride qt_xcb_no_xi2("QT_XCB_NO_XI2", "1");

  auto* delegate = ui::LinuxUiDelegate::GetInstance();
  const auto backend =
      delegate ? delegate->GetBackend() : ui::LinuxUiBackend::kStub;

  // Prevent QT from loading GTK2 or GTK3 if it would crash the browser
  // process: either because Chrome is using GTK3 or GTK4 and the symbols from
  // both versions would collide, or because GDK3 would abort due to invalid
  // GSettings schemas.
  auto env_overrides = GetGtkQtCollisionPreventionOverrides(
      IsGtkLoaded(), ShouldPreventQtFromLoadingGtk3(backend));

  // Set up command line.
  auto cmd_line = *base::CommandLine::ForCurrentProcess();
  // Ensure QT is initialized with the same display server protocol as Chrome.
  // In particular, when running under XWayland, make sure to use the xcb QT
  // backend instead of the wayland backend.
  switch (backend) {
    case ui::LinuxUiBackend::kStub:
      break;
    case ui::LinuxUiBackend::kX11:
      cmd_line.AppendArg("-platform");
      cmd_line.AppendArg("xcb");
      break;
    case ui::LinuxUiBackend::kWayland:
      // The QT wayland platform plugin is packaged separately on some distros
      // (e.g. qtwayland5 on Debian and Ubuntu) and may not be installed. QT
      // calls qFatal() if none of the listed platforms can be initialized, so
      // fall back to xcb (XWayland) and then to offscreen, which needs no
      // display server, rather than crashing the browser.
      cmd_line.AppendArg("-platform");
      cmd_line.AppendArg("wayland;xcb;offscreen");
      break;
  }
  cmd_line_ = CopyCmdLine(cmd_line);

  // Create shim.
  base::FilePath path;
  if (!base::PathService::Get(base::DIR_MODULE, &path)) {
    return false;
  }
  void* libqt_shim = nullptr;
  auto load_libqt_shim = [&](int qt_version) {
    auto file_name = base::StringPrintf("libqt%d_shim.so", qt_version);
    if ((libqt_shim = LoadLibrary(path.Append(file_name)))) {
      qt_version_ = qt_version;
    }
    return !!libqt_shim;
  };
  PreferQt6() ? load_libqt_shim(6) || load_libqt_shim(5)
              : load_libqt_shim(5) || load_libqt_shim(6);
  if (!libqt_shim) {
    return false;
  }
  void* create_qt_interface = dlsym(libqt_shim, "CreateQtInterface");
  CHECK(create_qt_interface, base::NotFatalUntil::M163);
  shim_.reset((reinterpret_cast<decltype(&CreateQtInterface)>(
      create_qt_interface)(this, &cmd_line_.argc, cmd_line_.argv.data())));

  // Initialize native theme.
  os_settings_provider_ = std::make_unique<OsSettingsProviderQt>(shim_.get());
  native_theme_ = std::make_unique<NativeThemeQt>(shim_.get());
  native_theme_->BeginObservingOsSettingChanges();

  ui::ColorProviderManager::Get().AppendColorProviderInitializer(
      base::BindRepeating(&QtUi::AddNativeColorMixer, base::Unretained(this)));
  ScaleFactorMaybeChangedImpl();

  return true;
}

DISABLE_CFI_VCALL
void QtUi::InitializeFontSettings() {
  auto params = shim_->GetFontRenderParams();
  auto desc = shim_->GetFontDescription();

  gfx::FontRenderParamsQuery query;
  query.families = {desc.family.c_str()};
  // Points are defined at 72 DPI and pixels are 96 DPI by default.
  constexpr double kPointToPixelRatio = 96.0 / 72.0;
  if (desc.size_pixels > 0) {
    query.pixel_size = desc.size_pixels;
    query.point_size = std::round(query.pixel_size / kPointToPixelRatio);
  } else {
    query.point_size = desc.size_points;
    query.pixel_size = std::round(query.point_size * kPointToPixelRatio);
  }
  query.style = desc.is_italic ? gfx::Font::ITALIC : gfx::Font::NORMAL;
  int weight =
      qt_version_ == 5 ? Qt5WeightToCssWeight(desc.weight) : desc.weight;
  query.weight = static_cast<gfx::Font::Weight>(weight);

  gfx::FontRenderParams fc_params;
  gfx::QueryFontconfig(query, &fc_params, nullptr);
  font_params_ = gfx::FontRenderParams{
      .antialiasing = params.antialiasing,
      .use_bitmaps = params.use_bitmaps,
      .hinting = QtHintingToGfxHinting(params.hinting, fc_params.hinting),
      // QT doesn't expose a subpixel rendering setting, so fall back to
      // fontconfig for it.
      .subpixel_rendering = fc_params.subpixel_rendering,
  };
  set_default_font_settings(FontSettings{
      .family = std::move(query.families[0]),
      .size_pixels = query.pixel_size,
      .style = query.style,
      .weight = static_cast<int>(query.weight),
  });
}

ui::NativeTheme* QtUi::GetNativeTheme() const {
  return native_theme_.get();
}

bool QtUi::GetColor(int id, SkColor* color, bool use_custom_frame) const {
  auto value = GetColor(id, use_custom_frame);
  if (value) {
    *color = *value;
  }
  return value.has_value();
}

bool QtUi::GetDisplayProperty(int id, int* result) const {
  switch (id) {
    case ThemeProperties::SHOULD_FILL_BACKGROUND_TAB_COLOR:
      *result = false;
      return true;
    default:
      return false;
  }
}

DISABLE_CFI_VCALL
void QtUi::GetFocusRingColor(SkColor* color) const {
  *color = shim_->GetColor(ColorType::kHighlightBg, ColorState::kNormal);
}

DISABLE_CFI_VCALL
void QtUi::GetActiveSelectionBgColor(SkColor* color) const {
  *color = shim_->GetColor(ColorType::kHighlightBg, ColorState::kNormal);
}

DISABLE_CFI_VCALL
void QtUi::GetActiveSelectionFgColor(SkColor* color) const {
  *color = shim_->GetColor(ColorType::kHighlightFg, ColorState::kNormal);
}

DISABLE_CFI_VCALL
void QtUi::GetInactiveSelectionBgColor(SkColor* color) const {
  *color = shim_->GetColor(ColorType::kHighlightBg, ColorState::kInactive);
}

DISABLE_CFI_VCALL
void QtUi::GetInactiveSelectionFgColor(SkColor* color) const {
  *color = shim_->GetColor(ColorType::kHighlightFg, ColorState::kInactive);
}

DISABLE_CFI_VCALL
gfx::Image QtUi::GetIconForContentType(const std::string& content_type,
                                       int size,
                                       float scale) const {
  Image image =
      shim_->GetIconForContentType(String(content_type.c_str()), size * scale);
  if (!image.data_argb.size()) {
    return {};
  }

  SkImageInfo image_info = SkImageInfo::Make(
      image.width, image.height, kBGRA_8888_SkColorType, kPremul_SkAlphaType);
  SkBitmap bitmap;
  bitmap.installPixels(
      image_info, image.data_argb.Take(), image_info.minRowBytes(),
      [](void* data, void*) { free(data); }, nullptr);
  gfx::ImageSkia image_skia =
      gfx::ImageSkia::CreateFromBitmap(bitmap, image.scale);
  image_skia.MakeThreadSafe();
  return gfx::Image(image_skia);
}

QtUi::WindowFrameAction QtUi::GetWindowFrameAction(
    WindowFrameActionSource source) {
  // QT doesn't have settings for the window frame action since it prefers
  // server-side decorations.  So use the hardcoded behavior of a QMdiSubWindow,
  // which also matches the default Chrome behavior when there's no LinuxUI.
  switch (source) {
    case WindowFrameActionSource::kDoubleClick:
      return WindowFrameAction::kToggleMaximize;
    case WindowFrameActionSource::kMiddleClick:
      return WindowFrameAction::kNone;
    case WindowFrameActionSource::kRightClick:
      return WindowFrameAction::kMenu;
  }
}

bool QtUi::PrimaryPasteEnabled() const {
  // Qt 6 does not have any setting that controls middle click behavior.
  return true;
}

int QtUi::GetWindowDragThresholdPx() const {
  // TODO(crbug.com/459840685): Qt supports both startDragDistance and
  // startDragTime as thresholds:
  // https://doc.qt.io/qt-6/qapplication.html#startDragDistance-prop.
  return kDefaultWindowDragThreshold;
}

std::vector<std::string> QtUi::GetCmdLineFlagsForCopy() const {
  return {std::string(switches::kUiToolkitFlag) + "=qt",
          base::StrCat({switches::kQtVersionFlag, "=",
                        base::NumberToString(qt_version_)})};
}

bool QtUi::PreferDarkTheme() const {
  return native_theme_->preferred_color_scheme() ==
         ui::NativeTheme::PreferredColorScheme::kDark;
}

DISABLE_CFI_VCALL
void QtUi::SetDarkTheme(bool dark) {
  // Qt::ColorScheme is only available in QT 6.5 and later.
}

void QtUi::SetColorScheme(std::optional<bool> prefer_dark) {
  // Route the color scheme through the OS settings provider, which sources the
  // web `NativeTheme::preferred_color_scheme()` via
  // `UpdateVariablesForToolkitSettings()`.
  os_settings_provider_->SetColorScheme(prefer_dark);
}

DISABLE_CFI_VCALL
void QtUi::SetAccentColor(std::optional<SkColor> accent_color) {
  accent_color_ = accent_color;
  // Route the accent color through the OS settings provider. This updates
  // `NativeTheme::user_color()` (via `UpdateVariablesForToolkitSettings()`) and
  // notifies all observing native themes, which re-runs the native color mixer
  // above using the freshly-set `accent_color_`.
  os_settings_provider_->SetAccentColor(accent_color);
}

DISABLE_CFI_VCALL
bool QtUi::AnimationsEnabled() const {
  return shim_->GetAnimationDurationMs() > 0;
}

void QtUi::AddWindowButtonOrderObserver(
    ui::WindowButtonOrderObserver* observer) {
  if (fallback_linux_ui_) {
    fallback_linux_ui_->AddWindowButtonOrderObserver(observer);
  }
}

void QtUi::RemoveWindowButtonOrderObserver(
    ui::WindowButtonOrderObserver* observer) {
  if (fallback_linux_ui_) {
    fallback_linux_ui_->RemoveWindowButtonOrderObserver(observer);
  }
}

std::unique_ptr<ui::NavButtonProvider> QtUi::CreateNavButtonProvider(
    ui::FrameType type) {
  // QT prefers server-side decorations.
  return nullptr;
}

ui::WindowFrameProvider* QtUi::GetWindowFrameProvider(ui::FrameType type,
                                                      bool solid_frame,
                                                      bool tiled,
                                                      bool maximized) {
  // QT prefers server-side decorations.
  return nullptr;
}

std::string QtUi::GetCursorThemeName() {
  // This is only used on X11 where QT obtains the cursor theme from XSettings.
  // However, ui/base/x/x11_cursor_loader.cc already handles this.
  return std::string();
}

int QtUi::GetCursorThemeSize() {
  // This is only used on X11 where QT obtains the cursor size from XSettings.
  // However, ui/base/x/x11_cursor_loader.cc already handles this.
  return 0;
}

ui::TextEditCommand QtUi::GetTextEditCommandForEvent(const ui::Event& event,
                                                     int text_flags) {
  if (!key_bindings_handler_) {
    key_bindings_handler_ = std::make_unique<ui::LinuxKeyBindingsHandler>();
  }
  return key_bindings_handler_->MatchEvent(event);
}

#if BUILDFLAG(ENABLE_PRINTING)
std::unique_ptr<printing::PrintDialogLinuxInterface> QtUi::CreatePrintDialog(
    printing::PrintingContextLinux* context) {
  return fallback_linux_ui_ ? fallback_linux_ui_->CreatePrintDialog(context)
                            : nullptr;
}

gfx::Size QtUi::GetPdfPaperSize(printing::PrintingContextLinux* context) {
  return fallback_linux_ui_ ? fallback_linux_ui_->GetPdfPaperSize(context)
                            : gfx::Size();
}
#endif

void QtUi::FontChanged() {
  font_params_ = std::nullopt;
  if (UpdateDefaultFont()) {
    native_theme_->NotifyOnNativeThemeUpdated();
  }
}

void QtUi::ThemeChanged() {
  native_theme_->OnQtThemeChanged();
  // Unlike GTK (which has settings signals), the Qt provider must be told to
  // re-derive the toolkit color scheme when the Qt theme changes.
  os_settings_provider_->OnThemeChanged();
  // Animations enabled depends on the theme animation duration.
  NotifyAnimationsEnabledChanged();
}

void QtUi::ScaleFactorMaybeChanged() {
  // This gets called whenever the monitor configuration changes. Handle the
  // scale change asynchronously to allow the change to propagate to QT's scale
  // factor. This also coalesces scale change events together.
  if (!scale_factor_task_active_) {
    scale_factor_task_active_ = true;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&QtUi::ScaleFactorMaybeChangedImpl,
                                  weak_factory_.GetWeakPtr()));
  }
}

DISABLE_CFI_VCALL
void QtUi::AddNativeColorMixer(ui::ColorProvider* provider,
                               const ui::ColorProviderKey& key) {
  if (key.system_theme != ui::SystemTheme::kQt) {
    return;
  }

  ui::ColorMixer& mixer = provider->AddMixer();
  // These color constants are required by native_chrome_color_mixer_linux.cc
  struct {
    ui::ColorId id;
    ColorType role;
    ColorState state = ColorState::kNormal;
  } const kMaps[] = {
      // Core colors
      {ui::kColorEndpointBackground, ColorType::kEntryBg},
      {ui::kColorEndpointForeground, ColorType::kEntryFg},
      {ui::kColorMidground, ColorType::kMidground},
      {ui::kColorPrimaryBackground, ColorType::kWindowBg},
      {ui::kColorSubtleAccent, ColorType::kHighlightBg, ColorState::kInactive},
      {ui::kColorSubtleEmphasisBackground, ColorType::kWindowBg},

      // UI element colors
      {ui::kColorMenuBackground, ColorType::kEntryBg},
      {ui::kColorMenuItemForeground, ColorType::kEntryFg},
      {ui::kColorMenuItemForegroundHighlighted, ColorType::kHighlightFg},
      {ui::kColorMenuItemForegroundSelected, ColorType::kHighlightFg},
      {ui::kColorBubbleBackground, ColorType::kEntryBg},
      {ui::kColorBubbleFooterBackground, ColorType::kWindowBg},
      {ui::kColorTextSelectionForeground, ColorType::kHighlightFg},

      // Platform-specific UI elements
      {ui::kColorNativeBoxFrameBorder, ColorType::kMidground},
      {ui::kColorNativeHeaderButtonBorderActive, ColorType::kMidground},
      {ui::kColorNativeHeaderButtonBorderInactive, ColorType::kMidground,
       ColorState::kInactive},
      {ui::kColorNativeHeaderSeparatorBorderActive, ColorType::kMidground},
      {ui::kColorNativeHeaderSeparatorBorderInactive, ColorType::kMidground,
       ColorState::kInactive},
      {ui::kColorNativeLabelForeground, ColorType::kWindowFg},
      {ui::kColorNativeTextfieldBorderUnfocused, ColorType::kMidground,
       ColorState::kInactive},
      {ui::kColorNativeToolbarBackground, ColorType::kButtonBg},
  };
  for (const auto& map : kMaps) {
    mixer[map.id] = {shim_->GetColor(map.role, map.state)};
  }

  // Some palettes provide text colors with little or no contrast against their
  // own window background (e.g. a white disabled text color on a light
  // window). Nudge them just enough to stay legible: readable for regular and
  // secondary text, and visible for disabled text.
  const SkColor window_fg =
      shim_->GetColor(ColorType::kWindowFg, ColorState::kNormal);
  const SkColor window_fg_disabled =
      shim_->GetColor(ColorType::kWindowFg, ColorState::kDisabled);
  mixer[ui::kColorDisabledForeground] = ui::BlendForMinContrast(
      window_fg_disabled, ui::kColorPrimaryBackground, std::nullopt,
      color_utils::kMinimumVisibleContrastRatio);
  mixer[ui::kColorPrimaryForeground] =
      ui::BlendForMinContrast(window_fg, ui::kColorPrimaryBackground);
  mixer[ui::kColorSecondaryForeground] =
      ui::BlendForMinContrast(window_fg_disabled, ui::kColorPrimaryBackground);

  const ui::ColorId kAccentIds[] = {
      ui::kColorAccent,
      ui::kColorItemHighlight,
      ui::kColorItemSelectionBackground,
      ui::kColorMenuSelectionBackground,
      ui::kColorTextSelectionBackground,
      ui::kColorMenuItemBackgroundHighlighted,
      ui::kColorMenuItemBackgroundSelected,
  };
  const SkColor accent = accent_color_.value_or(
      shim_->GetColor(ColorType::kHighlightBg, ColorState::kNormal));
  for (ui::ColorId accent_id : kAccentIds) {
    mixer[accent_id] = {accent};
  }

  const bool use_custom_frame =
      key.frame_type == ui::ColorProviderKey::FrameType::kChromium;
  mixer[ui::kColorNativeFrameActive] = {
      shim_->GetFrameColor(ColorState::kNormal, use_custom_frame)};
  mixer[ui::kColorNativeFrameInactive] = {
      shim_->GetFrameColor(ColorState::kInactive, use_custom_frame)};
  mixer[ui::kColorFrameActive] = {ui::kColorNativeFrameActive};
  mixer[ui::kColorFrameInactive] = {ui::kColorNativeFrameInactive};

  const SkColor button_fg =
      shim_->GetColor(ColorType::kButtonFg, ColorState::kNormal);
  mixer[ui::kColorNativeTabForegroundInactiveFrameActive] =
      ui::BlendForMinContrast({button_fg}, {ui::kColorFrameActive});
  mixer[ui::kColorNativeTabForegroundInactiveFrameInactive] =
      ui::BlendForMinContrast({button_fg}, {ui::kColorFrameInactive});
}

DISABLE_CFI_VCALL
std::optional<SkColor> QtUi::GetColor(int id, bool use_custom_frame) const {
  switch (id) {
    case ThemeProperties::COLOR_LOCATION_BAR_BORDER:
      return shim_->GetColor(ColorType::kEntryFg, ColorState::kNormal);
    case ThemeProperties::COLOR_TOOLBAR_CONTENT_AREA_SEPARATOR:
      return shim_->GetColor(ColorType::kButtonFg, ColorState::kNormal);
    case ThemeProperties::COLOR_TOOLBAR_VERTICAL_SEPARATOR:
      return shim_->GetColor(ColorType::kButtonFg, ColorState::kNormal);
    case ThemeProperties::COLOR_NTP_BACKGROUND:
      return shim_->GetColor(ColorType::kEntryBg, ColorState::kNormal);
    case ThemeProperties::COLOR_NTP_TEXT:
      return shim_->GetColor(ColorType::kEntryFg, ColorState::kNormal);
    case ThemeProperties::COLOR_NTP_HEADER:
      return shim_->GetColor(ColorType::kButtonFg, ColorState::kNormal);
    case ThemeProperties::COLOR_TOOLBAR_BUTTON_ICON:
      return shim_->GetColor(ColorType::kWindowFg, ColorState::kNormal);
    case ThemeProperties::COLOR_TOOLBAR_BUTTON_ICON_HOVERED:
      return shim_->GetColor(ColorType::kWindowFg, ColorState::kNormal);
    case ThemeProperties::COLOR_TOOLBAR_BUTTON_ICON_PRESSED:
      return shim_->GetColor(ColorType::kWindowFg, ColorState::kNormal);
    case ThemeProperties::COLOR_TOOLBAR_TEXT:
      return shim_->GetColor(ColorType::kWindowFg, ColorState::kNormal);
    case ThemeProperties::COLOR_NTP_LINK:
      return shim_->GetColor(ColorType::kHighlightBg, ColorState::kNormal);
    case ThemeProperties::COLOR_FRAME_ACTIVE:
      return shim_->GetFrameColor(ColorState::kNormal, use_custom_frame);
    case ThemeProperties::COLOR_FRAME_INACTIVE:
      return shim_->GetFrameColor(ColorState::kInactive, use_custom_frame);
    case ThemeProperties::COLOR_FRAME_ACTIVE_INCOGNITO:
      return shim_->GetFrameColor(ColorState::kNormal, use_custom_frame);
    case ThemeProperties::COLOR_FRAME_INACTIVE_INCOGNITO:
      return shim_->GetFrameColor(ColorState::kInactive, use_custom_frame);
    case ThemeProperties::COLOR_TOOLBAR:
      return shim_->GetColor(ColorType::kButtonBg, ColorState::kNormal);
    case ThemeProperties::COLOR_TAB_BACKGROUND_ACTIVE_FRAME_ACTIVE:
      return shim_->GetColor(ColorType::kButtonBg, ColorState::kNormal);
    case ThemeProperties::COLOR_TAB_BACKGROUND_ACTIVE_FRAME_INACTIVE:
      return shim_->GetColor(ColorType::kButtonBg, ColorState::kInactive);
    case ThemeProperties::COLOR_TAB_FOREGROUND_INACTIVE_FRAME_ACTIVE:
      return color_utils::BlendForMinContrast(
                 shim_->GetColor(ColorType::kButtonBg, ColorState::kNormal),
                 shim_->GetFrameColor(ColorState::kNormal, use_custom_frame))
          .color;
    case ThemeProperties::COLOR_TAB_FOREGROUND_INACTIVE_FRAME_INACTIVE:
      return color_utils::BlendForMinContrast(
                 shim_->GetColor(ColorType::kButtonBg, ColorState::kInactive),
                 shim_->GetFrameColor(ColorState::kInactive, use_custom_frame))
          .color;
    case ThemeProperties::COLOR_TAB_STROKE_FRAME_ACTIVE:
      return color_utils::BlendForMinContrast(
                 shim_->GetColor(ColorType::kButtonBg, ColorState::kNormal),
                 shim_->GetColor(ColorType::kButtonBg, ColorState::kNormal),
                 SK_ColorBLACK, 2.0)
          .color;
    case ThemeProperties::COLOR_TAB_STROKE_FRAME_INACTIVE:
      return color_utils::BlendForMinContrast(
                 shim_->GetColor(ColorType::kButtonBg, ColorState::kInactive),
                 shim_->GetColor(ColorType::kButtonBg, ColorState::kInactive),
                 SK_ColorBLACK, 2.0)
          .color;
    default:
      return std::nullopt;
  }
}

DISABLE_CFI_VCALL
void QtUi::ScaleFactorMaybeChangedImpl() {
  scale_factor_task_active_ = false;
  qt::MonitorScale* qt_monitors;
  display::DisplayConfig new_config;
  size_t n_monitors =
      shim_->GetMonitorConfig(&qt_monitors, &new_config.primary_scale);
  new_config.display_geometries.reserve(n_monitors);
  for (size_t i = 0; i < n_monitors; i++) {
    const qt::MonitorScale& monitor = UNSAFE_TODO(qt_monitors[i]);
    new_config.display_geometries.push_back(display::DisplayGeometry{
        {monitor.x_px, monitor.y_px, monitor.width_px, monitor.height_px},
        monitor.scale});
  }
  if (display_config() != new_config) {
    display_config() = std::move(new_config);
    device_scale_factor_observer_list().Notify(
        &ui::DeviceScaleFactorObserver::OnDeviceScaleFactorChanged);
  }
}

std::unique_ptr<ui::LinuxUiAndTheme> CreateQtUi(
    ui::LinuxUi* fallback_linux_ui) {
  return std::make_unique<QtUi>(fallback_linux_ui);
}

}  // namespace qt
