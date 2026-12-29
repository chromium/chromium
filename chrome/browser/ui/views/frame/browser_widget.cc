// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/frame/browser_widget.h"

#include <memory>
#include <string_view>
#include <utility>

#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/user_metrics.h"
#include "build/build_config.h"
#include "chrome/browser/app_mode/app_mode_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/themes/custom_theme_supplier.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/browser_init_state.h"
#include "chrome/browser/ui/browser_manager_service.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window_state.h"
#include "chrome/browser/ui/browser_window_theme_observer/browser_window_theme_observer.h"
#include "chrome/browser/ui/immersive/immersive_mode_controller.h"
#include "chrome/browser/ui/sessions/session_service_browser_helper.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/unload_controller.h"
#include "chrome/browser/ui/views/frame/browser_frame_view.h"
#include "chrome/browser/ui/views/frame/browser_native_widget.h"
#include "chrome/browser/ui/views/frame/browser_native_widget_factory.h"
#include "chrome/browser/ui/views/frame/browser_root_view.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/glass_frame_service.h"
#include "chrome/browser/ui/views/frame/system_menu_model_builder.h"
#include "chrome/browser/ui/views/frame/top_container_view.h"
#include "chrome/browser/ui/web_applications/app_browser_controller.h"
#include "chrome/common/chrome_switches.h"
#include "ui/base/hit_test.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/mojom/menu_source_type.mojom-shared.h"
#include "ui/base/mojom/window_show_state.mojom.h"
#include "ui/base/ui_base_features.h"
#include "ui/color/color_provider_key.h"
#include "ui/color/color_provider_manager.h"
#include "ui/color/color_provider_utils.h"
#include "ui/native_theme/native_theme.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/input_protection/widget_stationarity_monitor.h"
#include "ui/views/widget/native_widget.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chromeos/ui/base/window_properties.h"
#include "chromeos/ui/base/window_state_type.h"
#include "chromeos/ui/wm/desks/desks_helper.h"
#include "components/user_manager/user_manager.h"
#include "ui/aura/window.h"
#endif

#if BUILDFLAG(IS_LINUX)
#include "chrome/browser/themes/theme_service_aura_linux.h"
#include "ui/linux/linux_ui.h"
#include "ui/views/views_features.h"
#endif

#if BUILDFLAG(IS_WIN)
#include "content/public/browser/desktop_capture_pip_utils.h"
#include "media/base/media_switches.h"
#include "media/capture/capture_switches.h"
#include "ui/wm/core/window_properties.h"
#endif
namespace {

// Helper to track whether a ThemeChange event has been received by the widget.
class ThemeChangedObserver : public views::WidgetObserver {
 public:
  explicit ThemeChangedObserver(views::Widget* widget) {
    widget_observation.Observe(widget);
  }
  ThemeChangedObserver(const ThemeChangedObserver&) = delete;
  ThemeChangedObserver& operator=(const ThemeChangedObserver&) = delete;
  ~ThemeChangedObserver() override = default;

  // views::WidgetObserver:
  void OnWidgetThemeChanged(views::Widget* widget) override {
    theme_changed_ = true;
  }

  bool theme_changed() const { return theme_changed_; }

 private:
  bool theme_changed_ = false;
  base::ScopedObservation<views::Widget, views::WidgetObserver>
      widget_observation{this};
};

bool IsUsingLinuxSystemTheme(Profile* profile) {
#if BUILDFLAG(IS_LINUX)
  return ThemeServiceFactory::GetForProfile(profile)->UsingSystemTheme();
#else
  return false;
#endif
}

std::string_view ThemeChangeTypeToHistogramName(BrowserThemeChangeType type) {
  switch (type) {
    case BrowserThemeChangeType::kBrowserTheme:
      return "Browser.Window.ThemeChange.BrowserTheme.Duration";
    case BrowserThemeChangeType::kNativeTheme:
      return "Browser.Window.ThemeChange.NativeTheme.Duration";
    case BrowserThemeChangeType::kWebAppTheme:
      return "Browser.Window.ThemeChange.WebAppTheme.Duration";
  }
}

}  // namespace

////////////////////////////////////////////////////////////////////////////////
// BrowserWidget, public:

BrowserWidget::BrowserWidget(BrowserView* browser_view)
    : browser_native_widget_(nullptr),
      root_view_(nullptr),
      browser_frame_view_(nullptr),
      browser_view_(browser_view) {
  // Don't focus anything on creation, selecting a tab will set the focus.
  set_focus_on_creation(false);
  views::WidgetStationarityMonitor::GetInstance().TrackWidget(*this);
}

BrowserWidget::~BrowserWidget() {
  set_widget_closed();

  // Synchronously destroy owned Widgets, which are typically owned by the
  // BrowserWidget's NativeWidget, to mitigate the risk of dangling pointers to
  // Browser and related objects during destruction.
  views::Widget::ForEachOwnedWidget(GetNativeView(),
                                    [this](views::Widget* widget) {
                                      if (widget != this) {
                                        widget->CloseNow();
                                      }
                                    });

  // Invoke the pre-window-destruction lifecycle hook before the owned
  // BrowserView is destroyed.
  // Do this here and not in ~BrowserView() as BrowserWindowFeatures may attempt
  // to read state on the BrowserWidget as they undergo destruction, and
  // BrowserWidget state is destroyed at the end of this scope.
  browser_view_->browser()->GetFeatures().TearDownPreBrowserWindowDestruction();
}

void BrowserWidget::InitBrowserWidget() {
  browser_native_widget_ =
      BrowserNativeWidgetFactory::CreateBrowserNativeWidget(this,
                                                            browser_view_);
  views::Widget::InitParams params = browser_native_widget_->GetWidgetParams(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  params.name = "BrowserWidget";
  params.delegate = browser_view_;

  BrowserWindowInterface* browser = browser_view_->browser();
  if (browser->GetType() == BrowserWindowInterface::Type::TYPE_FLOATING) {
    params.z_order = ui::ZOrderLevel::kFloatingWindow;
    params.visible_on_all_workspaces = true;
#if !BUILDFLAG(IS_WIN)
    // This has the side-effect of keeping the pip window in the tab order.
    //
    // On all platforms, except for Windows, this doesn't change anything
    // visually. If this is set for the Windows platform, the UI will be
    // affected. Specifically, the title bar will not render correctly, see
    // https://crbug.com/40273014 for more details.
    params.remove_standard_frame = true;
#endif  // !BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_WIN)
    // Apply screen capture exclusion at initialization. Note that while this
    // uses Aura window properties, the underlying behavior is currently
    // Windows-only.
    if (base::FeatureList::IsEnabled(features::kExcludePipFromScreenCapture) &&
        content::desktop_capture::IsPipExcludedFromScreenCapture()) {
      params.init_properties_container.SetProperty(
          wm::kExcludeFromScreenCaptureKey, true);
    }
#endif
  }

#if BUILDFLAG(IS_LINUX)
  params.startup_id =
      BrowserInitState::From(browser)->create_params().startup_id;
#endif

#if BUILDFLAG(IS_OZONE)
  params.inhibit_keyboard_shortcuts =
      browser->GetType() == BrowserWindowInterface::Type::TYPE_APP ||
      browser->GetType() == BrowserWindowInterface::Type::TYPE_APP_POPUP;

  params.session_data =
      SessionServiceBrowserHelper::From(browser)->platform_session_data();
#endif

  // The saved window bounds of a window that is shown maximized.
  std::optional<gfx::Rect> saved_maximized_window_bounds;
  if (browser_native_widget_->ShouldRestorePreviousBrowserWidgetState()) {
    if (browser->GetType() == BrowserWindowInterface::Type::TYPE_NORMAL ||
        browser->GetType() == BrowserWindowInterface::Type::TYPE_DEVTOOLS ||
        browser->GetType() == BrowserWindowInterface::Type::TYPE_APP) {
      // Typed panel/popup can only return a size once the widget has been
      // created.
      // DevTools counts as a popup, but DevToolsWindow::CreateDevToolsBrowser
      // ensures there is always a size available. Without this, the tools
      // launch on the wrong display and can have sizing issues when
      // repositioned to the saved bounds in Widget::SetInitialBounds.
      chrome::GetSavedWindowBoundsAndShowState(browser, &params.bounds,
                                               &params.show_state);
      if (params.show_state == ui::mojom::WindowShowState::kMaximized) {
        saved_maximized_window_bounds = params.bounds;
      }

      params.workspace = BrowserInitState::From(browser)->initial_workspace();
      if (browser_native_widget_->ShouldUseInitialVisibleOnAllWorkspaces()) {
        params.visible_on_all_workspaces =
            BrowserInitState::From(browser)
                ->initial_visible_on_all_workspaces_state();
      }
      const base::CommandLine& parsed_command_line =
          *base::CommandLine::ForCurrentProcess();

      if (parsed_command_line.HasSwitch(switches::kWindowWorkspace)) {
        params.workspace =
            parsed_command_line.GetSwitchValueASCII(switches::kWindowWorkspace);
      }
    }
  }

  if (auto* const glass_frame_service = GlassFrameService::GetInstance()) {
    if (glass_frame_service->IsBrowserWindowEligible(
            browser_view_->browser())) {
      params.opacity = views::Widget::InitParams::WindowOpacity::kTranslucent;
    }
  }

#if BUILDFLAG(IS_LINUX)
  // Pre-select the Linux native theme before `Init()` so initial view
  // attachment uses the final `NativeTheme`.
  if (base::FeatureList::IsEnabled(
          views::features::kSkipRedundantSetNativeThemeUpdate)) {
    SelectNativeTheme();
  }
#endif

  Init(std::move(params));

  // A window that is shown maximized is mapped with the bounds passed to
  // Init(), and the window manager restores it to these bounds. The saved
  // bounds exclude the invisible frame insets, so convert them to widget
  // bounds now that the insets are known. Widget::SetInitialBounds() does not
  // set the bounds of a window that is shown maximized.
  if (saved_maximized_window_bounds &&
      !saved_maximized_window_bounds->IsEmpty()) {
    const gfx::Insets insets = GetInvisibleFrameInsets(/*restored=*/true);
    if (!insets.IsEmpty()) {
      gfx::Rect widget_bounds = *saved_maximized_window_bounds;
      widget_bounds.Inset(-insets);
      SetBounds(widget_bounds);
    }
  }

#if BUILDFLAG(IS_LINUX)
  if (!base::FeatureList::IsEnabled(
          views::features::kSkipRedundantSetNativeThemeUpdate)) {
    SelectNativeTheme();
  }
#else
  SetNativeTheme(ui::NativeTheme::GetInstanceForNativeUi());
#endif

  if (!browser_native_widget_->UsesNativeSystemMenu()) {
    CHECK(non_client_view(), base::NotFatalUntil::M162);
    non_client_view()->set_context_menu_controller(this);
  }

  web_contents_color_provider_source_.StartObserving();
}

BrowserFrameView* BrowserWidget::GetFrameView() const {
  return browser_frame_view_;
}

bool BrowserWidget::ShouldSaveWindowPlacement() const {
  return browser_native_widget_ &&
         browser_native_widget_->ShouldSaveWindowPlacement();
}

void BrowserWidget::GetWindowPlacement(
    gfx::Rect* bounds,
    ui::mojom::WindowShowState* show_state) const {
  if (browser_native_widget_) {
    browser_native_widget_->GetWindowPlacement(bounds, show_state);
  }
}

content::KeyboardEventProcessingResult BrowserWidget::PreHandleKeyboardEvent(
    const input::NativeWebKeyboardEvent& event) {
  return browser_native_widget_
             ? browser_native_widget_->PreHandleKeyboardEvent(event)
             : content::KeyboardEventProcessingResult::NOT_HANDLED;
}

bool BrowserWidget::HandleKeyboardEvent(
    const input::NativeWebKeyboardEvent& event) {
  return browser_native_widget_ &&
         browser_native_widget_->HandleKeyboardEvent(event);
}

void BrowserWidget::UserChangedTheme(BrowserThemeChangeType theme_change_type) {
  base::ScopedUmaHistogramTimer timer(
      ThemeChangeTypeToHistogramName(theme_change_type),
      base::ScopedUmaHistogramTimer::ScopedHistogramTiming::kMicrosecondTimes);

  if (theme_change_type != BrowserThemeChangeType::kNativeTheme ||
      !base::FeatureList::IsEnabled(features::kThemeChangeOptimization)) {
    web_contents_color_provider_source_.ResetLastColorProviderKey();
  }
  if (base::FeatureList::IsEnabled(features::kThemeChangeOptimization)) {
    if (theme_change_type != BrowserThemeChangeType::kNativeTheme) {
      // Force ThemeChanged() to run for browser/webapp theme updates because
      // custom ThemeProvider image/tint assets may change without changing
      // ColorProviderKey.
      ResetLastColorProviderKey();
      for (views::Widget* widget : GetAllOwnedWidgets(GetNativeView())) {
        widget->ResetLastColorProviderKey();
      }
    } else if (user_color_override().has_value() &&
               web_contents_color_provider_source_.HasPendingKeyChange()) {
      // Ensure NativeTheme updates whose changes are masked by
      // `user_color_override()` still reach WebContentsColorProviderSource and
      // ContentsWebView without relying on NativeTheme's system_color_version.
      ResetLastColorProviderKey();
    }
  }

  // kWebAppTheme is triggered by web apps and will only change colors, not the
  // frame type; just refresh the theme on all views in the browser window.
  if (theme_change_type == BrowserThemeChangeType::kWebAppTheme) {
    ThemeChanged();
    return;
  }

  // RegenerateFrameOnThemeChange() may or may not result in an implicit call to
  // ThemeChanged(), regardless of whether the frame was regenerated or not.
  // Ensure that ThemeChanged() is called for this Widget if no implicit call
  // occurred.
  // TODO(crbug.com/40280130): The entire theme propagation system needs to be
  // moved to scheduling theme changes rather than synchronously demanding a
  // ThemeChange() event take place. This will reduce a ton of churn resulting
  // from independent clients increasingly issuing theme change requests.
  ThemeChangedObserver theme_changed_observer(this);
  RegenerateFrameOnThemeChange(theme_change_type);

  if (theme_change_type == BrowserThemeChangeType::kBrowserTheme) {
    // When the browser theme changes, the NativeTheme may also change.
    SelectNativeTheme();

    if (!base::FeatureList::IsEnabled(features::kThemeChangeOptimization)) {
      // Browser theme changes are directly observed by the BrowserWidget.
      // However the other Widgets in the frame's hierarchy may inherit this new
      // theme information in their ColorProviderKeys and thus should also be
      // forwarded theme change notifications.
      Widget::Widgets widgets = GetAllOwnedWidgets(GetNativeView());
      for (Widget* widget : widgets) {
        widget->ThemeChanged();
      }
    }
  }

  if (!theme_changed_observer.theme_changed()) {
    ThemeChanged();
  }
}

///////////////////////////////////////////////////////////////////////////////
// BrowserWidget, views::Widget overrides:

views::internal::RootView* BrowserWidget::CreateRootView() {
  root_view_ = new BrowserRootView(browser_view_, this);
  return root_view_;
}

std::unique_ptr<views::FrameView> BrowserWidget::CreateFrameView() {
  auto browser_frame_view = chrome::CreateBrowserFrameView(this, browser_view_);
  browser_frame_view_ = browser_frame_view.get();
  return browser_frame_view;
}

bool BrowserWidget::GetAccelerator(int command_id,
                                   ui::Accelerator* accelerator) const {
  return browser_view_->GetAccelerator(command_id, accelerator);
}

const ui::ThemeProvider* BrowserWidget::GetThemeProvider() const {
  // If there is a user color override (e.g., Focus Mode is active),
  // fallback to the un-themed baseline provider so custom extension
  // theme images are suppressed.
  if (user_color_override().has_value()) {
    Profile* profile = browser_view_->browser()->GetProfile();
    return &ThemeServiceFactory::GetForProfile(profile)
                ->GetDefaultThemeProvider();
  }
  return GetBaseThemeProvider();
}

const ui::ThemeProvider* BrowserWidget::GetBaseThemeProvider() const {
  BrowserWindowInterface* browser = browser_view_->browser();
  auto* app_controller = web_app::AppBrowserController::From(browser);
  // Ignore the system theme for web apps with window-controls-overlay as the
  // display_override so the web contents can blend with the overlay by using
  // the developer-provided theme color for a better experience. Context:
  // https://crbug.com/40771982.
  if (app_controller && (!IsUsingLinuxSystemTheme(browser->GetProfile()) ||
                         app_controller->AppUsesWindowControlsOverlay())) {
    return app_controller->GetThemeProvider();
  }
  return &ThemeService::GetThemeProviderForProfile(browser->GetProfile());
}

ui::ColorProviderKey::ThemeInitializerSupplier* BrowserWidget::GetCustomTheme()
    const {
  return GetCustomTheme(/*include_user_color_override=*/true);
}

ui::ColorProviderKey::ThemeInitializerSupplier* BrowserWidget::GetCustomTheme(
    bool include_user_color_override) const {
  // Do not return any custom theme if this is an incognito browser, an
  // enterprise isolated mode browser, or (when requested) if there is a user
  // color override (e.g. Focus Mode).
  if (IsIncognitoBrowser() || IsEnterpriseIsolatedModeBrowser() ||
      (include_user_color_override && user_color_override().has_value())) {
    return nullptr;
  }

  BrowserWindowInterface* browser = browser_view_->browser();
  auto* app_controller = web_app::AppBrowserController::From(browser);
  // Ignore the system theme for web apps with window-controls-overlay as the
  // display_override so the web contents can blend with the overlay by using
  // the developer-provided theme color for a better experience. Context:
  // https://crbug.com/40771982.
  if (app_controller && (!IsUsingLinuxSystemTheme(browser->GetProfile()) ||
                         app_controller->AppUsesWindowControlsOverlay())) {
    return app_controller->GetThemeSupplier();
  }
  auto* theme_service =
      ThemeServiceFactory::GetForProfile(browser->GetProfile());
  return theme_service->UsingDeviceTheme() ? nullptr
                                           : theme_service->GetThemeSupplier();
}

ui::ColorProviderSource& BrowserWidget::GetWebContentsColorProviderSource() {
  return web_contents_color_provider_source_;
}

void BrowserWidget::OnNativeWidgetWorkspaceChanged() {
  chrome::SaveWindowWorkspace(browser_view_->browser(), GetWorkspace());
  chrome::SaveWindowVisibleOnAllWorkspaces(browser_view_->browser(),
                                           IsVisibleOnAllWorkspaces());
  Widget::OnNativeWidgetWorkspaceChanged();
}

void BrowserWidget::OnNativeWidgetDestroyed() {
  browser_native_widget_ = nullptr;
  BrowserWindowInterface* const browser = browser_view_->browser();

  // Current expectations are that the Browser is destroyed synchronously when
  // its NativeWidget is destroyed. Prepare Browser and request synchronous
  // destruction here.
  // TODO(crbug.com/413168662): Once clients have been migrated away from
  // closing Browsers via their NativeWidgets explore removing this completely.
  UnloadController::From(browser)->set_force_skip_warning_user_on_close(true);
  UnloadController::From(browser)->OnWindowClosing();
  Widget::OnNativeWidgetDestroyed();
  BrowserManagerService::SynchronouslyDestroyBrowser(browser);
}

void BrowserWidget::ShowContextMenuForViewImpl(
    views::View* source,
    const gfx::Point& p,
    ui::mojom::MenuSourceType source_type) {
  if (IsRunningInForcedAppMode()) {
    return;
  }

  // Do not show context menu for Document picture-in-picture browser. Context:
  // http://b/274862709.
  if (browser_view_->browser()->GetType() ==
      BrowserWindowInterface::Type::TYPE_FLOATING) {
    return;
  }

  // Don't show a menu if a tab drag is active. https://crbug.com/41490687
  if (tab_drag_kind_ != TabDragKind::kNone) {
    return;
  }

  // Only show context menu if point is in unobscured parts of browser, i.e.
  // if NonClientHitTest returns :
  // - HTCAPTION: in title bar or unobscured part of tabstrip
  // - HTNOWHERE: as the name implies.
  gfx::Point point_in_view_coords(p);
  views::View::ConvertPointFromScreen(non_client_view(), &point_in_view_coords);
  int hit_test = non_client_view()->NonClientHitTest(point_in_view_coords);
  if (source_type == ui::mojom::MenuSourceType::kKeyboard ||
      hit_test == HTCAPTION || hit_test == HTNOWHERE) {
    menu_runner_ = std::make_unique<views::MenuRunner>(
        GetSystemMenuModel(),
        views::MenuRunner::HAS_MNEMONICS | views::MenuRunner::CONTEXT_MENU,
        base::BindRepeating(&BrowserWidget::OnMenuClosed,
                            base::Unretained(this)));
    menu_runner_->RunMenuAt(source->GetWidget(), nullptr,
                            gfx::Rect(p, gfx::Size(0, 0)),
                            views::MenuAnchorPosition::kTopLeft, source_type);
    base::RecordAction(base::UserMetricsAction("SystemContextMenu_Opened"));
  }
}

bool BrowserWidget::IsMenuRunnerRunningForTesting() const {
  return menu_runner_ ? menu_runner_->IsRunning() : false;
}

ui::MenuModel* BrowserWidget::GetSystemMenuModel() {
  // TODO(b/271137301): Refactor this class to remove chromeos specific code to
  // subclasses.
  if (!menu_model_builder_.get()) {
    menu_model_builder_ = std::make_unique<SystemMenuModelBuilder>(
        browser_view_, browser_view_->browser());
  }
  menu_model_builder_->Init();
  return menu_model_builder_->menu_model();
}

bool BrowserWidget::TryExecuteSystemMenuCommand(int command_id) {
  return menu_model_builder_ &&
         menu_model_builder_->TryExecuteCommand(command_id);
}

gfx::Insets BrowserWidget::GetInvisibleFrameInsets(bool restored) const {
  return browser_native_widget_
             ? browser_native_widget_->GetInvisibleFrameInsets(restored)
             : gfx::Insets();
}

void BrowserWidget::SetTabDragKind(TabDragKind tab_drag_kind) {
  if (tab_drag_kind_ == tab_drag_kind) {
    return;
  }

  if (browser_native_widget_) {
    browser_native_widget_->TabDraggingKindChanged(tab_drag_kind);
  }

  bool was_dragging_any = tab_drag_kind_ != TabDragKind::kNone;
  bool is_dragging_any = tab_drag_kind != TabDragKind::kNone;
  if (was_dragging_any != is_dragging_any) {
    browser_view_->TabDraggingStatusChanged(is_dragging_any);
  }

  tab_drag_kind_ = tab_drag_kind;

  if (was_dragging_any != is_dragging_any) {
    tab_dragging_status_changed_callbacks_.Notify(is_dragging_any);
  }
}

base::CallbackListSubscription BrowserWidget::RegisterTabDraggingStatusChanged(
    TabDraggingStatusChangedCallback callback) {
  return tab_dragging_status_changed_callbacks_.Add(std::move(callback));
}

void BrowserWidget::OnNativeThemeUpdated(ui::NativeTheme* observed_theme) {
  if (features::IsBrowserWindowListenerObservationEnabled() && browser_view_) {
    if (auto* theme_observer =
            BrowserWindowThemeObserver::From(browser_view_->browser());
        theme_observer &&
        theme_observer->IsObservingNativeTheme(observed_theme)) {
      // Already delivered via `BrowserWindowThemeObserver` ->
      // `BrowserView::UserChangedTheme()`.
      return;
    }
  }
  UserChangedTheme(BrowserThemeChangeType::kNativeTheme);
}

ui::ColorProviderKey BrowserWidget::GetColorProviderKey() const {
  return GetColorProviderKey(/*include_user_color_override=*/true);
}

ui::ColorProviderKey BrowserWidget::GetColorProviderKey(
    bool include_user_color_override) const {
  // Pass nullptr for `custom_theme` since `key.custom_theme` is populated
  // below via `GetCustomTheme()`.
  ui::ColorProviderKey key = GetNativeTheme()->GetColorProviderKey(nullptr);

  BrowserWindowInterface* const browser = browser_view_->browser();
  auto* app_controller = web_app::AppBrowserController::From(browser);
  if (app_controller) {
    key.app_controller = app_controller;
    key.app_background_color = app_controller->GetBackgroundColor();
  }

  auto apply_widget_overrides = [&]() {
    if (color_mode_override().has_value()) {
      key.color_mode = color_mode_override().value();
    }
    if (include_user_color_override && user_color_override().has_value()) {
      key.user_color = user_color_override().value();
      key.user_color_source = ui::ColorProviderKey::UserColorSource::kAccent;
    }
  };

#if BUILDFLAG(IS_CHROMEOS)
  // ChromeOS SystemWebApps use the OS theme all the time.
  if (app_controller && app_controller->system_app()) {
    key.custom_theme = GetCustomTheme(include_user_color_override);
    apply_widget_overrides();
    return key;
  }
#endif  // BUILDFLAG(IS_CHROMEOS)

  Profile* const profile = browser->GetProfile();
  const auto* theme_service = ThemeServiceFactory::GetForProfile(profile);
  CHECK(theme_service);

  key = theme_service->GetColorProviderKey(key, profile);
  key.custom_theme = GetCustomTheme(include_user_color_override);

  // Apply Widget overrides after `ThemeService::GetColorProviderKey()` so
  // per-widget overrides take precedence.
  apply_widget_overrides();

  // frame_type.
  const bool use_custom_frame =
      browser_native_widget_ && browser_native_widget_->UseCustomFrame();
  key.frame_type = use_custom_frame ? ui::ColorProviderKey::FrameType::kChromium
                                    : ui::ColorProviderKey::FrameType::kNative;
#if BUILDFLAG(IS_WIN)
  if (theme_service->UsingDeviceTheme() && use_custom_frame) {
    key.frame_style = ui::ColorProviderKey::FrameStyle::kSystem;
  }
#endif

  return key;
}

BrowserWidget::WebContentsColorProviderSource::WebContentsColorProviderSource(
    BrowserWidget* browser_widget)
    : browser_widget_(raw_ref<BrowserWidget>::from_ptr(browser_widget)) {}

BrowserWidget::WebContentsColorProviderSource::
    ~WebContentsColorProviderSource() = default;

void BrowserWidget::WebContentsColorProviderSource::StartObserving() {
  Observe(&browser_widget_.get());
}

void BrowserWidget::WebContentsColorProviderSource::
    ResetLastColorProviderKey() {
  last_color_provider_key_.reset();
}

bool BrowserWidget::WebContentsColorProviderSource::HasPendingKeyChange()
    const {
  return last_color_provider_key_ != GetColorProviderKey();
}

const ui::ColorProvider*
BrowserWidget::WebContentsColorProviderSource::GetColorProvider() const {
  return ui::ColorProviderManager::Get().GetColorProviderFor(
      GetColorProviderKey());
}

ui::RendererColorMap
BrowserWidget::WebContentsColorProviderSource::GetRendererColorMap(
    ui::ColorProviderKey::ColorMode color_mode,
    ui::ColorProviderKey::ForcedColors forced_colors) const {
  auto key = GetColorProviderKey();
  key.color_mode = color_mode;
  key.forced_colors = forced_colors;
  ui::ColorProvider* color_provider =
      ui::ColorProviderManager::Get().GetColorProviderFor(key);
  CHECK(color_provider);
  return ui::CreateRendererColorMap(*color_provider);
}

void BrowserWidget::WebContentsColorProviderSource::OnColorProviderChanged() {
  if (!GetColorProviderSource() || browser_widget_->IsClosed()) {
    return;
  }
  const ui::ColorProviderKey current_key = GetColorProviderKey();
  if (last_color_provider_key_ == current_key) {
    return;
  }
  last_color_provider_key_ = current_key;
  NotifyColorProviderChanged();
}

ui::ColorProviderKey
BrowserWidget::WebContentsColorProviderSource::GetColorProviderKey() const {
  return browser_widget_->GetColorProviderKey(
      /*include_user_color_override=*/false);
}

BEGIN_METADATA(BrowserWidget)
END_METADATA

void BrowserWidget::OnMenuClosed() {
  menu_runner_.reset();
}

void BrowserWidget::SelectNativeTheme() {
#if BUILDFLAG(IS_LINUX)
  // Use the regular NativeTheme instance if running incognito mode or
  // enterprise isolated mode, regardless of system theme (gtk, qt etc).
  ui::NativeTheme* native_theme = ui::NativeTheme::GetInstanceForNativeUi();
  if (!IsIncognitoBrowser() && !IsEnterpriseIsolatedModeBrowser()) {
    // Ignore the system theme for web apps with window-controls-overlay as the
    // display_override so the web contents can blend with the overlay by using
    // the developer-provided theme color for a better experience. Context:
    // https://crbug.com/40771982.
    const auto* linux_ui_theme =
        ThemeServiceAuraLinux::GetLinuxUiThemeForProfile(
            browser_view_->GetProfile());
    if (linux_ui_theme && !browser_view_->AppUsesWindowControlsOverlay()) {
      native_theme = linux_ui_theme->GetNativeTheme();
    }
  }
  // Sync before `SetNativeTheme()` so any synchronous `OnNativeThemeUpdated()`
  // fired during a Linux Classic <-> GTK/Qt theme swap (while
  // `UserChangedTheme(kBrowserTheme)` is already in progress) is suppressed
  // instead of re-entering `UserChangedTheme(kNativeTheme)`.
  if (auto* theme_observer =
          BrowserWindowThemeObserver::From(browser_view_->browser())) {
    theme_observer->SetNativeTheme(native_theme);
  }
  SetNativeTheme(native_theme);
#endif
}

void BrowserWidget::OnTouchUiChanged() {
  client_view()->InvalidateLayout();

  // For standard browser frame, if we do not invalidate the FrameView
  // the client window bounds will not be properly updated which could cause
  // visual artifacts. See crbug.com/40112464 for details.
  if (non_client_view()->frame_view()) {
    // Note that invalidating a view invalidates all of its ancestors, so it is
    // not necessary to also invalidate the NonClientView or RootView here.
    non_client_view()->frame_view()->InvalidateLayout();
  } else {
    non_client_view()->InvalidateLayout();
  }
  GetRootView()->InvalidateLayout();
}

bool BrowserWidget::RegenerateFrameOnThemeChange(
    BrowserThemeChangeType theme_change_type) {
  bool need_regenerate = false;
#if BUILDFLAG(IS_LINUX)
  // System and user theme changes can both change frame buttons, so the frame
  // always needs to be regenerated on Linux.
  need_regenerate = true;
#elif BUILDFLAG(IS_WIN)
  need_regenerate |=
      (theme_change_type == BrowserThemeChangeType::kBrowserTheme) &&
      !IsFullscreen();
#else
  need_regenerate |= theme_change_type == BrowserThemeChangeType::kBrowserTheme;
#endif

  if (need_regenerate) {
    // This is a heavyweight theme change that requires regenerating the frame
    // as well as repainting the browser window.
    // Calling FrameTypeChanged() may or may not result in an implicit call to
    // ThemeChanged().
    FrameTypeChanged();
    return true;
  }

  return false;
}

bool BrowserWidget::IsIncognitoBrowser() const {
  return browser_view_->browser()->GetProfile()->IsIncognitoProfile();
}

bool BrowserWidget::IsEnterpriseIsolatedModeBrowser() const {
  return browser_view_->browser()
      ->GetProfile()
      ->IsEnterpriseIsolatedModeProfile();
}
