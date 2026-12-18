// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui_browser/webui_browser_window.h"

#include <utility>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/notimplemented.h"
#include "chrome/browser/app_mode/app_mode_utils.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "content/public/browser/navigation_controller.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#if BUILDFLAG(IS_MAC)
#include "chrome/browser/global_keyboard_shortcuts_mac.h"
#endif
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/themes/custom_theme_supplier.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/accelerator_table.h"
#include "chrome/browser/ui/browser_active_state_manager/browser_active_state_manager.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_init_state.h"
#include "chrome/browser/ui/browser_manager_service.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window_state.h"
#include "chrome/browser/ui/browser_window_theme_observer/browser_window_theme_observer.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_manager.h"
#include "chrome/browser/ui/exclusive_access/fullscreen_controller.h"
#include "chrome/browser/ui/find_bar/find_bar.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/side_panel/side_panel_ui_base.h"
#include "chrome/browser/ui/unload_controller.h"
#include "chrome/browser/ui/views/find_bar_host.h"
#include "chrome/browser/ui/views/find_bar_owner.h"
#include "chrome/browser/ui/views/zoom/zoom_view_controller.h"
#include "chrome/browser/ui/web_applications/app_browser_controller.h"
#include "chrome/browser/ui/webui/webui_toolbar/webui_toolbar_extensions_container.h"
#include "chrome/browser/ui/webui_browser/browser_elements_webui_browser.h"
#include "chrome/browser/ui/webui_browser/webui_browser_client_view.h"
#include "chrome/browser/ui/webui_browser/webui_browser_modal_dialog_host.h"
#include "chrome/browser/ui/webui_browser/webui_browser_side_panel_ui.h"
#include "chrome/browser/ui/webui_browser/webui_browser_ui.h"
#include "chrome/browser/ui/webui_browser/webui_browser_web_contents_delegate.h"
#include "chrome/browser/ui/webui_browser/webui_stub_location_bar.h"
#include "chrome/browser/ui/window_close/tab_close_policy.h"
#include "chrome/browser/ui/window_metadata/window_metadata_controller.h"
#include "chrome/browser/ui/zoom/browser_window_zoom_observer.h"
#include "chrome/common/channel_info.h"
#include "chrome/common/chrome_render_frame.mojom.h"
#include "chrome/common/webui_url_constants.h"
#include "components/input/native_web_keyboard_event.h"
#include "components/sharing_message/sharing_dialog_data.h"
#include "components/version_info/channel.h"
#include "components/version_info/version_info.h"
#include "components/web_modal/web_contents_modal_dialog_manager.h"
#include "content/public/browser/keyboard_event_processing_result.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/common/content_features.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_provider.h"
#include "third_party/blink/public/mojom/page/draggable_region.mojom.h"
#include "ui/base/hit_test.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/theme_provider.h"
#include "ui/base/ui_base_features.h"
#include "ui/color/color_provider_key.h"
#include "ui/compositor/compositor.h"
#include "ui/content_accelerators/accelerator_util.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"

namespace {

const char* const kWebUIBrowserWindowKey = "__WEBUI_BROWSER_WINDOW__";

// Copied from chrome/browser/ui/views/frame/browser_widget.cc.
bool IsUsingLinuxSystemTheme(Profile* profile) {
#if BUILDFLAG(IS_LINUX)
  return ThemeServiceFactory::GetForProfile(profile)->UsingSystemTheme();
#else
  return false;
#endif
}

// WebShell is the WebContents that hosts the top-chrome WebUI. This UserData
// establishes a link from WebShell to WebUIBrowserWindow.
class WebShellWebContentsUserData : public base::SupportsUserData::Data {
 public:
  constexpr static char Key[] = "webshell-user-data";
  explicit WebShellWebContentsUserData(WebUIBrowserWindow* browser_window)
      : browser_window_(browser_window) {}

  raw_ptr<WebUIBrowserWindow> browser_window_;
};

ui::ColorProviderKey::SchemeVariant GetSchemeVariant(
    ui::mojom::BrowserColorVariant color_variant) {
  using BCV = ui::mojom::BrowserColorVariant;
  using SV = ui::ColorProviderKey::SchemeVariant;
  static constexpr auto kSchemeVariantMap = base::MakeFixedFlatMap<BCV, SV>({
      {BCV::kTonalSpot, SV::kTonalSpot},
      {BCV::kNeutral, SV::kNeutral},
      {BCV::kVibrant, SV::kVibrant},
      {BCV::kExpressive, SV::kExpressive},
  });
  return kSchemeVariantMap.at(color_variant);
}

}  // namespace

class WebUIBrowserWindow::Widget : public views::Widget {
 public:
  explicit Widget(WebUIBrowserWindow* window) : browser_window_(window) {}
  ~Widget() override = default;

  void MarkClosed() { set_widget_closed(); }

  // views::Widget:
  const ui::ThemeProvider* GetThemeProvider() const override {
    if (user_color_override().has_value()) {
      return &ThemeServiceFactory::GetForProfile(
                  browser_window_->browser()->GetProfile())
                  ->GetDefaultThemeProvider();
    }
    return browser_window_->GetThemeProvider();
  }
  ui::ColorProviderKey::ThemeInitializerSupplier* GetCustomTheme()
      const override {
    if (user_color_override().has_value()) {
      return nullptr;
    }
    return browser_window_->GetThemeInitializerSupplier();
  }

 protected:
  // views::Widget:
  void OnNativeWidgetDestroyed() override {
    // If the native widget is destroyed externally before
    // ~WebUIBrowserWindow() clears `widget_`, notify UnloadController and
    // destroy the browser synchronously to match BrowserWidget so
    // BrowserClosed observers clean up immediately.
    const bool external_destroy = browser_window_->widget() != nullptr;
    base::WeakPtr<BrowserWindowInterface> browser =
        external_destroy ? browser_window_->browser()->GetWeakPtr() : nullptr;
    if (external_destroy) {
      auto* const unload_controller =
          UnloadController::From(browser_window_->browser());
      if (unload_controller && !unload_controller->is_delete_scheduled()) {
        unload_controller->set_force_skip_warning_user_on_close(true);
        unload_controller->OnWindowClosing();
      }
    }
    views::Widget::OnNativeWidgetDestroyed();
    if (browser) {
      BrowserManagerService::SynchronouslyDestroyBrowser(browser.get());
    }
  }

  ui::ColorProviderKey GetColorProviderKey() const override {
    ui::ColorProviderKey key = browser_window_->GetColorProviderKey();
    if (color_mode_override().has_value()) {
      key.color_mode = color_mode_override().value();
    }
    if (user_color_override().has_value()) {
      key.user_color = user_color_override().value();
      key.user_color_source = ui::ColorProviderKey::UserColorSource::kAccent;
      key.custom_theme = nullptr;
    }
    return key;
  }

 private:
  const raw_ptr<WebUIBrowserWindow> browser_window_;
};

class WebUIBrowserWindow::WidgetDelegate : public views::WidgetDelegate {
 public:
  explicit WidgetDelegate(
      WebUIBrowserWindow* window,
      WebUIBrowserWebContentsDelegate* web_contents_delegate);

  // views::WidgetDelegate:
  bool ShouldSaveWindowPlacement() const override;
  void SaveWindowPlacement(const gfx::Rect& bounds,
                           ui::mojom::WindowShowState show_state) override;
  bool GetSavedWindowPlacement(
      const views::Widget* widget,
      gfx::Rect* bounds,
      ui::mojom::WindowShowState* show_state) const override;
  views::ClientView* CreateClientView(views::Widget* widget) override;
  std::u16string GetWindowTitle() const override;
  bool ShouldDescendIntoChildForEventHandling(
      gfx::NativeView child,
      const gfx::Point& location) override;

 private:
  raw_ptr<WebUIBrowserWindow> browser_window_;
  raw_ptr<WebUIBrowserWebContentsDelegate> web_contents_delegate_;
};

WebUIBrowserWindow::WebUIBrowserWindow(BrowserWindowInterface* browser)
    : browser_(browser) {
  // GuestContents is not approved for use in production. Restrict its
  // proxy content feature kAttachUnownedInnerWebContents to development,
  // canary, and test builds.
  if (base::FeatureList::IsEnabled(features::kAttachUnownedInnerWebContents)) {
    const bool is_development_build = !version_info::IsOfficialBuild();
    const bool is_canary_or_test_build =
        chrome::GetChannel() == version_info::Channel::CANARY ||
        chrome::GetChannel() == version_info::Channel::UNKNOWN;
    CHECK(is_development_build || is_canary_or_test_build);
  }

  location_bar_ = std::make_unique<WebUIStubLocationBar>(this);
  web_contents_delegate_ =
      std::make_unique<WebUIBrowserWebContentsDelegate>(this);
  widget_delegate_ =
      std::make_unique<WidgetDelegate>(this, web_contents_delegate_.get());
  widget_ = std::make_unique<Widget>(this);
  widget_->AddObserver(this);
  views::Widget::InitParams params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  params.name = "WebUIBrowserWindow";
  chrome::GetSavedWindowBoundsAndShowState(browser_, &params.bounds,
                                           &params.show_state);
  params.delegate = widget_delegate_.get();
  params.native_widget = CreateNativeWidget();
#if BUILDFLAG(IS_CHROMEOS)
  params.remove_standard_frame = true;
#endif
  widget_->Init(std::move(params));
  widget_->SetNativeWindowProperty(kWebUIBrowserWindowKey, this);
  widget_->MakeCloseSynchronous(base::BindOnce(
      &WebUIBrowserWindow::OnWindowCloseRequested, base::Unretained(this)));

  auto* browser_elements =
      BrowserElements::From(browser_)->AsA<BrowserElementsWebUiBrowser>();
  browser_elements->Init(widget_.get());

  auto web_view = std::make_unique<views::WebView>(browser_->GetProfile());

  auto* ui_web_contents = web_view->GetWebContents();
  web_contents_delegate_->SetUIWebContents(ui_web_contents);
  ui_web_contents->SetDelegate(web_contents_delegate_.get());
  ui_web_contents->SetUserData(
      WebShellWebContentsUserData::Key,
      std::make_unique<WebShellWebContentsUserData>(this));

  modal_dialog_host_ = std::make_unique<WebUIBrowserModalDialogHost>(this);
  icon_table_ = std::make_unique<webui_toolbar::IconTable>(this);
  extensions_container_ = std::make_unique<WebUIToolbarExtensionsContainer>(
      *browser_, widget_.get(), ui_web_contents->GetWeakPtr(),
      icon_table_.get(), /*push_icon_table_updates=*/true);
  scoped_extensions_container_user_data_ =
      std::make_unique<ui::ScopedUnownedUserData<ExtensionsContainer>>(
          browser_->GetUnownedUserDataHost(), *extensions_container_);

  web_view->LoadInitialURL(GURL(chrome::kChromeUIWebuiBrowserURL));
  web_view_ = widget_->SetClientContentsView(std::move(web_view));
  // Set the ColorProviderSource after attaching to the WebView so theme
  // notifications from `this` directly update the WebShell WebContents.
  // Secondary UI widgets parented to `widget_` inherit `ColorProviderKey` from
  // `WebUIBrowserWindow::Widget`.
  ui_web_contents->SetColorProviderSource(this);

  paint_as_active_subscription_ = widget_->RegisterPaintAsActiveChangedCallback(
      base::BindRepeating(&WebUIBrowserWindow::PaintAsActiveChanged,
                          weak_ptr_factory_.GetWeakPtr()));
  tree_active_subscription_ = widget_->RegisterTreeActiveChangedCallback(
      base::BindRepeating(&WebUIBrowserWindow::TreeActiveChanged,
                          weak_ptr_factory_.GetWeakPtr()));

  if (auto* theme_observer = BrowserWindowThemeObserver::From(browser_.get())) {
    theme_changed_subscription_ =
        theme_observer->RegisterThemeChangedCallback(base::BindRepeating(
            &WebUIBrowserWindow::UserChangedTheme, base::Unretained(this)));
  }

  if (auto* zoom_observer = BrowserWindowZoomObserver::From(browser_.get())) {
    zoom_changed_subscription_ = zoom_observer->RegisterZoomChangedCallback(
        base::BindRepeating(&WebUIBrowserWindow::ZoomChangedForActiveTab,
                            base::Unretained(this)));
  }

  contents_element_shown_subscription_ =
      ui::ElementTracker::GetElementTracker()->AddElementShownCallback(
          kContentsContainerViewElementId,
          views::ElementTrackerViews::GetContextForWidget(widget_.get()),
          base::BindRepeating(&WebUIBrowserWindow::OnContentsElementShown,
                              base::Unretained(this)));

  LoadAccelerators();
}

WebUIBrowserWindow::~WebUIBrowserWindow() {
  // Mark the widget closed before destroying owned child widgets or tearing
  // down BrowserWindowFeatures, matching BrowserWidget::~BrowserWidget().
  static_cast<Widget*>(widget_.get())->MarkClosed();

  // Synchronously destroy owned child widgets (such as bubbles and dialogs)
  // before tearing down BrowserWindowFeatures so child widgets cannot observe
  // partially torn-down features or a destroyed native window.
  views::Widget::ForEachOwnedWidget(widget_->GetNativeView(),
                                    [this](views::Widget* owned) {
                                      if (owned != widget_.get()) {
                                        owned->CloseNow();
                                      }
                                    });
  browser_->GetFeatures().TearDownPreBrowserWindowDestruction();
  web_view_ = nullptr;
  // We want to destroy the extensions container before the `widget_` since
  // it wants to de-register itself for focus stuff.
  scoped_extensions_container_user_data_.reset();
  extensions_container_.reset();
  widget_->RemoveObserver(this);
  // Clear `widget_` before destroying it so any observers invoked during
  // native widget teardown see a null native window rather than a dying one.
  std::unique_ptr<views::Widget> widget = std::move(widget_);
  widget.reset();
}

// static
WebUIBrowserWindow* WebUIBrowserWindow::FromWebShellWebContents(
    content::WebContents* web_contents) {
  WebShellWebContentsUserData* user_data =
      static_cast<WebShellWebContentsUserData*>(
          web_contents->GetUserData(WebShellWebContentsUserData::Key));

  if (!user_data) {
    return nullptr;
  }

  return user_data->browser_window_;
}

// static
const WebUIBrowserWindow* WebUIBrowserWindow::FromBrowser(
    const BrowserWindowInterface* browser) {
  // This function is implemented based on
  // BrowserView::GetBrowserViewForBrowser(). Please see the comments in that
  // function for the implementation rationale.
  if (!browser->GetWindow() || !browser->GetWindow()->GetNativeWindow()) {
    return nullptr;
  }
  return FromNativeWindow(browser->GetWindow()->GetNativeWindow());
}

// static
WebUIBrowserWindow* WebUIBrowserWindow::FromBrowser(
    BrowserWindowInterface* browser) {
  // Implement the non-const overload in terms of the const one and cast the
  // constness back off. Safe because the caller supplied a non-const browser.
  // See //styleguide/c++/const.md#classes-of-const-in_correctness.
  return const_cast<WebUIBrowserWindow*>(
      FromBrowser(static_cast<const BrowserWindowInterface*>(browser)));
}

// static
WebUIBrowserWindow* WebUIBrowserWindow::FromNativeWindow(
    gfx::NativeWindow window) {
  views::Widget* widget = views::Widget::GetWidgetForNativeWindow(window);
  return widget ? reinterpret_cast<WebUIBrowserWindow*>(
                      widget->GetNativeWindowProperty(kWebUIBrowserWindowKey))
                : nullptr;
}

// The code about Browser's activation state is copied from
// BrowserView::Show().
void WebUIBrowserWindow::Show() {
#if !BUILDFLAG(IS_WIN) && !BUILDFLAG(IS_CHROMEOS)
  // The Browser associated with this browser window must become the active
  // browser at the time Show() is called. This is the natural behavior under
  // Windows and Chrome OS, but other platforms will not trigger
  // OnWidgetActivationChanged() until we return to the runloop. Therefore any
  // calls to Browser::GetLastActive() will return the wrong result if we do
  // not explicitly set it here.
  BrowserActiveStateManager::From(browser_)->DidBecomeActive();
#endif

  // If the window is already visible, just activate it.
  if (widget_->IsVisible()) {
    widget_->Activate();
    return;
  }

  widget_->Show();

  // Give the main web contents focus so that accelerators work.
  // This must happen after Show() since focusing triggers widget activation,
  // which calls TreeActiveChanged() ->
  // BrowserActiveStateManager::DidBecomeActive(). The Browser must be fully
  // constructed by that point.
  web_view_->GetWebContents()->SetInitialFocus();

  EnsureActiveTabHasNonZeroSize();
}

void WebUIBrowserWindow::PaintAsActiveChanged() {
  if (browser_->IsDeleteScheduled()) {
    return;
  }

  if (webui_browser::mojom::Page* page = GetWebUIBrowserUI()->page()) {
    page->OnPaintAsActiveChanged(widget_->ShouldPaintAsActive());
  }
}

void WebUIBrowserWindow::TreeActiveChanged() {
  // Do not propagate Browser active state changes if the Browser has already
  // been scheduled for destruction.
  if (browser_->IsDeleteScheduled()) {
    return;
  }

  if (widget_->IsTreeActive()) {
    BrowserActiveStateManager::From(browser_)->DidBecomeActive();
  } else {
    BrowserActiveStateManager::From(browser_)->DidBecomeInactive();
  }
}

// In BrowserView when a new window is opened, the active tab's
// initial size is determined synchronously during the window's layout in the
// browser process.
//
// In contrast, the WebUI Browser's UI is hosted as a WebUI page in a separate
// renderer process, and the tab WebContents is embedded inside it. Sizing of
// the tab is determined asynchronously when the WebUI layout finishes. As a
// result, the tab initially has a size of 0x0. CDP clients can query the page
// while the document still has zero size, causing WPT tests to fail because the
// zero-sized viewport is considered "non-interactive".
//
// To workaround this, we forcefully assign a non-zero initial size to the
// active tab WebContents before clients can interact with it.
void WebUIBrowserWindow::EnsureActiveTabHasNonZeroSize() {
  content::WebContents* active_contents =
      browser_->tab_strip_model()->GetActiveWebContents();
  if (!active_contents) {
    return;
  }

  if (!active_contents->GetSize().IsZero()) {
    return;
  }

  gfx::Size size = GetContentsSize();
  // The content size is determined by the WebUI layout. If the layout is
  // not yet available during browser startup, fallback to the restored bounds
  // of the window.
  if (size.IsEmpty()) {
    size = GetRestoredBounds().size();
  }

  active_contents->Resize(gfx::Rect(size));
}

void WebUIBrowserWindow::ShowInactive() {
  NOTIMPLEMENTED_LOG_ONCE();
}

void WebUIBrowserWindow::Hide() {
  NOTIMPLEMENTED_LOG_ONCE();
}

bool WebUIBrowserWindow::IsVisible() const {
  return widget_ && widget_->IsVisible();
}

void WebUIBrowserWindow::SetBounds(const gfx::Rect& bounds) {
  widget_->SetBounds(bounds);
}

void WebUIBrowserWindow::Close() {
  widget_->Close();

  // This will not close the window immediately.
  // Instead, we send the close request to the OS, then the OS notifies us that
  // such a request has been made. This results in the invocation of
  // OnWindowCloseRequested(), which gives unload handlers
  // a chance to stop the closing. When all unload handlers are clear, Close()
  // will be called again. This time the close request will go through and the
  // window will be actually closed.
}

void WebUIBrowserWindow::Activate() {
  widget_->Activate();
}

void WebUIBrowserWindow::Deactivate() {
  widget_->Deactivate();
}

bool WebUIBrowserWindow::IsActive() const {
  return widget_ && widget_->IsActive();
}

void WebUIBrowserWindow::FlashFrame(bool flash) {
  NOTIMPLEMENTED_LOG_ONCE();
}

ui::ZOrderLevel WebUIBrowserWindow::GetZOrderLevel() const {
  NOTIMPLEMENTED_LOG_ONCE();
  return ui::ZOrderLevel::kNormal;
}

void WebUIBrowserWindow::SetZOrderLevel(ui::ZOrderLevel order) {
  NOTIMPLEMENTED_LOG_ONCE();
}

gfx::NativeWindow WebUIBrowserWindow::GetNativeWindow() const {
  return widget_ ? widget_->GetNativeWindow() : gfx::NativeWindow();
}

bool WebUIBrowserWindow::IsOnCurrentWorkspace() const {
  NOTIMPLEMENTED_LOG_ONCE();
  return false;
}

bool WebUIBrowserWindow::IsVisibleOnScreen() const {
  return widget_ && widget_->IsVisibleOnScreen();
}

void WebUIBrowserWindow::SetTopControlsShownRatio(
    content::WebContents* web_contents,
    float ratio) {
  NOTIMPLEMENTED_LOG_ONCE();
}

bool WebUIBrowserWindow::DoBrowserControlsShrinkRendererSize(
    const content::WebContents* contents) const {
  NOTIMPLEMENTED_LOG_ONCE();
  return false;
}

ui::NativeTheme* WebUIBrowserWindow::GetNativeTheme() {
  return ui::NativeTheme::GetInstanceForNativeUi();
}

const ui::ThemeProvider* WebUIBrowserWindow::GetThemeProvider() const {
  // Copied from BrowserWidget::GetThemeProvider().
  auto* app_controller = web_app::AppBrowserController::From(browser_);
  // Ignore the system theme for web apps with window-controls-overlay as the
  // display_override so the web contents can blend with the overlay by using
  // the developer-provided theme color for a better experience. Context:
  // https://crbug.com/40771982.
  if (app_controller && (!IsUsingLinuxSystemTheme(browser_->GetProfile()) ||
                         app_controller->AppUsesWindowControlsOverlay())) {
    return app_controller->GetThemeProvider();
  }
  return &ThemeService::GetThemeProviderForProfile(browser_->GetProfile());
}

const ui::ColorProvider* WebUIBrowserWindow::GetColorProvider() const {
  return ui::ColorProviderManager::Get().GetColorProviderFor(
      GetColorProviderKey());
}

float WebUIBrowserWindow::GetScaleFactor() const {
  return web_contents_delegate_->web_contents()
      ->GetWebUI()
      ->GetDeviceScaleFactor();
}

ui::ColorProviderKey::ThemeInitializerSupplier*
WebUIBrowserWindow::GetThemeInitializerSupplier() const {
  // Do not return any custom theme if this is an incognito browser or an
  // enterprise isolated mode browser.
  if (browser_->GetProfile()->IsPrimaryOTRProfileWithRegularParent()) {
    return nullptr;
  }

  auto* app_controller = web_app::AppBrowserController::From(browser_);
  // Ignore the system theme for web apps with window-controls-overlay as the
  // display_override so the web contents can blend with the overlay by using
  // the developer-provided theme color for a better experience. Context:
  // https://crbug.com/40771982.
  if (app_controller && (!IsUsingLinuxSystemTheme(browser_->GetProfile()) ||
                         app_controller->AppUsesWindowControlsOverlay())) {
    return app_controller->GetThemeSupplier();
  }
  auto* theme_service =
      ThemeServiceFactory::GetForProfile(browser_->GetProfile());
  return theme_service->UsingDeviceTheme() ? nullptr
                                           : theme_service->GetThemeSupplier();
}

ui::ColorProviderKey WebUIBrowserWindow::GetColorProviderKey() const {
  auto key = ui::NativeTheme::GetInstanceForNativeUi()->GetColorProviderKey(
      GetThemeInitializerSupplier());

  key.app_controller = web_app::AppBrowserController::From(browser_);

#if BUILDFLAG(IS_CHROMEOS)
  // ChromeOS SystemWebApps use the OS theme all the time.
  if (web_app::GetSystemWebAppType(browser_).has_value()) {
    return key;
  }
#endif  // BUILDFLAG(IS_CHROMEOS)

  const auto* theme_service =
      ThemeServiceFactory::GetForProfile(browser_->GetProfile());
  CHECK(theme_service);

  // Determine appropriate key.color_mode.
  [this, &key, theme_service]() {
    // Currently the incognito browser is implemented as unthemed dark mode.
    if (browser_->GetProfile()->IsIncognitoProfile()) {
      key.color_mode = ui::ColorProviderKey::ColorMode::kDark;
      return;
    }

    if (browser_->GetProfile()->IsEnterpriseIsolatedModeProfile()) {
      key.color_mode = ui::ColorProviderKey::ColorMode::kLight;
      return;
    }

    const auto browser_color_scheme = theme_service->GetBrowserColorScheme();
    if (browser_color_scheme != ThemeService::BrowserColorScheme::kSystem) {
      key.color_mode =
          browser_color_scheme == ThemeService::BrowserColorScheme::kLight
              ? ui::ColorProviderKey::ColorMode::kLight
              : ui::ColorProviderKey::ColorMode::kDark;
    }
  }();

  // Determine appropriate key.user_color.
  // Device theme retains the user_color from `Widget`.
  if (!theme_service->UsingDeviceTheme()) {
    if (theme_service->UsingAutogeneratedTheme()) {
      key.user_color = theme_service->GetAutogeneratedThemeColor();
    } else if (auto user_color = theme_service->GetUserColor()) {
      key.user_color = user_color;
    }
  }

  // Determine appropriate key.user_color_source.
  if (browser_->GetProfile()->IsIncognitoProfile()) {
    key.user_color_source = ui::ColorProviderKey::UserColorSource::kGrayscale;
  } else if (browser_->GetProfile()->IsEnterpriseIsolatedModeProfile()) {
    key.user_color_source = ui::ColorProviderKey::UserColorSource::kBaseline;
  } else if (theme_service->UsingDeviceTheme()) {
    key.user_color_source = ui::ColorProviderKey::UserColorSource::kAccent;
  } else if (theme_service->GetIsGrayscale()) {
    key.user_color_source = ui::ColorProviderKey::UserColorSource::kGrayscale;
  } else if (theme_service->GetIsBaseline()) {
    key.user_color_source = ui::ColorProviderKey::UserColorSource::kBaseline;
  } else {
    CHECK(key.user_color.has_value());
    key.user_color_source = ui::ColorProviderKey::UserColorSource::kAccent;
  }

  // Determine appropriate key.scheme_variant.
  ui::mojom::BrowserColorVariant color_variant =
      theme_service->GetBrowserColorVariant();
  if (!theme_service->UsingDeviceTheme() &&
      color_variant != ui::mojom::BrowserColorVariant::kSystem) {
    key.scheme_variant = GetSchemeVariant(color_variant);
  }

  // Determine appropriate key.frame_type.
  // TODO(webium): special windows might need FrameType::kNative.
  key.frame_type = ui::ColorProviderKey::FrameType::kChromium;

#if BUILDFLAG(IS_WIN)
  if (theme_service && theme_service->UsingDeviceTheme()) {
    key.frame_style = ui::ColorProviderKey::FrameStyle::kSystem;
  }
#endif

  return key;
}

ui::RendererColorMap WebUIBrowserWindow::GetRendererColorMap(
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

bool WebUIBrowserWindow::GetAcceleratorForCommandId(
    int command_id,
    ui::Accelerator* accelerator) const {
#if BUILDFLAG(IS_MAC)
  if (GetDefaultMacAcceleratorForCommandId(command_id, accelerator)) {
    return true;
  }
#endif
  // Search for the accelerator in our table.
  for (const auto& entry : accelerator_table_) {
    if (entry.second == command_id) {
      *accelerator = entry.first;
      return true;
    }
  }
  return false;
}

void WebUIBrowserWindow::OnWidgetBoundsChanged(views::Widget* widget,
                                               const gfx::Rect& new_bounds) {
  CHECK_EQ(widget, widget_.get(), base::NotFatalUntil::M162);
  if (modal_dialog_host_) {
    modal_dialog_host_->NotifyPositionRequiresUpdate();
  }
}

gfx::Rect WebUIBrowserWindow::GetContentsBoundsInScreen() const {
  if (!widget_) {
    return gfx::Rect();
  }
  ui::TrackedElement* content_region =
      ui::ElementTracker::GetElementTracker()->GetFirstMatchingElement(
          kContentsContainerViewElementId,
          views::ElementTrackerViews::GetContextForWidget(widget_.get()));
  return content_region ? content_region->GetScreenBounds() : gfx::Rect();
}

void WebUIBrowserWindow::ProcessFullscreen(bool fullscreen) {
  widget_->SetFullscreen(fullscreen);

  auto* manager = ExclusiveAccessManager::From(browser_);
  if (!manager) {
    return;
  }

  auto* controller = manager->fullscreen_controller();

  std::optional<webui_browser::mojom::FullscreenContext> context;
  if (fullscreen) {
    if (controller->IsTabFullscreen()) {
      context = webui_browser::mojom::FullscreenContext::kTab;
    } else if (controller->IsFullscreenForBrowser()) {
      context = webui_browser::mojom::FullscreenContext::kBrowser;
    }
  }

  // Notify the WebUI about the fullscreen mode.
  if (webui_browser::mojom::Page* page = GetWebUIBrowserUI()->page()) {
    page->OnFullscreenModeChanged(fullscreen, context);
  }

  ExclusiveAccessManager::From(browser_)
      ->fullscreen_controller()
      ->WindowFullscreenStateChanged();
}

void WebUIBrowserWindow::DeleteBrowserWindow() {
  // Save window placement before tearing down the widget, since
  // MakeCloseSynchronous() intercepts Widget::CloseWithReason() before
  // Widget::SaveWindowPlacement().
  widget_->SaveWindowPlacementIfNeeded();
  delete this;
}

bool WebUIBrowserWindow::FindCommandIdForAccelerator(
    const ui::Accelerator& accelerator,
    int* command_id) const {
  auto iter = accelerator_table_.find(accelerator);
  if (iter == accelerator_table_.end()) {
    return false;
  }

  *command_id = iter->second;
  if (accelerator.IsRepeat() && !IsCommandRepeatable(*command_id)) {
    return false;
  }

  return true;
}

void WebUIBrowserWindow::LoadAccelerators() {
  // Let's fill our own accelerator table.
  const bool is_app_mode = IsRunningInForcedAppMode();
#if BUILDFLAG(IS_CHROMEOS)
  const bool is_captive_portal_signin_window =
      browser_->GetProfile()->IsOffTheRecord() &&
      browser_->GetProfile()->GetOTRProfileID().IsCaptivePortal();
#endif
  for (const auto& entry : GetAcceleratorList()) {
    // In app mode, only allow accelerators of allowlisted commands to pass
    // through.
    if (is_app_mode &&
        !IsCommandAllowedInAppMode(
            entry.command_id,
            browser_->GetType() == BrowserWindowInterface::Type::TYPE_POPUP)) {
      continue;
    }

#if BUILDFLAG(IS_CHROMEOS)
    if (is_captive_portal_signin_window) {
      int command = entry.command_id;
      // Captive portal signin uses an OTR profile without history.
      if (command == IDC_SHOW_HISTORY) {
        continue;
      }
      // The NewTab command expects navigation to occur in the same browser
      // window. For captive portal signin this is not the case, so hide these
      // to reduce confusion.
      if (command == IDC_NEW_TAB || command == IDC_NEW_TAB_TO_RIGHT ||
          command == IDC_CREATE_NEW_TAB_GROUP) {
        continue;
      }
    }
#endif

    ui::Accelerator accelerator(entry.keycode, entry.modifiers);
    accelerator_table_[accelerator] = entry.command_id;
    accelerator_manager_.Register(
        {accelerator}, ui::AcceleratorManager::kNormalPriority, this);
  }
}

bool WebUIBrowserWindow::AcceleratorPressed(
    const ui::Accelerator& accelerator) {
  int command_id;
  // Though AcceleratorManager should not send unknown |accelerator| to us, it's
  // still possible the command cannot be executed now.
  if (!FindCommandIdForAccelerator(accelerator, &command_id)) {
    return false;
  }

  return chrome::ExecuteCommand(browser_.get(), command_id,
                                accelerator.time_stamp());
}

bool WebUIBrowserWindow::CanHandleAccelerators() const {
  return true;
}

int WebUIBrowserWindow::GetTopControlsHeight() const {
  NOTIMPLEMENTED_LOG_ONCE();
  return 0;
}

void WebUIBrowserWindow::SetTopControlsGestureScrollInProgress(
    bool in_progress) {
  NOTIMPLEMENTED_LOG_ONCE();
}

std::vector<StatusBubble*> WebUIBrowserWindow::GetStatusBubbles() {
  NOTIMPLEMENTED_LOG_ONCE();
  return {};
}

void WebUIBrowserWindow::UpdateTitleBar() {
  if (!widget_) {
    return;
  }
  widget_->UpdateWindowTitle();
  // TODO(webium): The icon might also need updating.
}

void WebUIBrowserWindow::OnBookmarkBarStateChanged(
    BookmarkBar::AnimateChangeType change_type) {
  GetWebUIBrowserUI()->BookmarkBarStateChanged(change_type);
}

void WebUIBrowserWindow::UpdateLoadingAnimations(bool is_visible) {
  NOTIMPLEMENTED_LOG_ONCE();
}

void WebUIBrowserWindow::OnActiveTabChanged(content::WebContents* old_contents,
                                            content::WebContents* new_contents,
                                            int index,
                                            int reason) {
  // A new tab's WebContents is created and starts loading before the WebUI
  // creates its embedding element and attaches it as an embedded WebContents.
  // The WebUI layout therefore cannot size the tab until after loading has
  // started. Seed an unsized foreground tab from the outgoing tab so its
  // initial layout does not use a zero-sized viewport.
  if (old_contents && new_contents->GetSize().IsZero()) {
    const gfx::Size old_size = old_contents->GetContainerBounds().size();
    if (!old_size.IsEmpty()) {
      new_contents->Resize(gfx::Rect(old_size));
    }
  }

  // New tabs have their ColorProviderSource set to the Widget initially.
  // Set the ColorProviderSource back to |this| when they're first activated.
  // This is a no-op if it's already set to |this|.
  new_contents->SetColorProviderSource(this);

  // Unlike BrowserView, WebUIBrowserWindow does not use native views that
  // automatically propagate visibility to WebContents. Explicitly update
  // visibility here so that the old tab is hidden and the new tab reflects
  // the window's current visibility state. Features like prerendering rely
  // on this timing of visibility updates.
  if (old_contents) {
    old_contents->UpdateWebContentsVisibility(content::Visibility::HIDDEN);
  }
  if (IsVisible()) {
    new_contents->UpdateWebContentsVisibility(content::Visibility::VISIBLE);
  } else {
    new_contents->UpdateWebContentsVisibility(content::Visibility::HIDDEN);
  }

  // State of extensions depends on what's active --- e.g. some may be disabled
  // on some URLs.
  extensions_container_->NotifyOfAllActions();

  UpdateTitleBar();
}

void WebUIBrowserWindow::OnTabDetached(content::WebContents* contents,
                                       bool was_active) {
  NOTIMPLEMENTED_LOG_ONCE();
}

gfx::Size WebUIBrowserWindow::GetContentsSize() const {
  return GetContentsBoundsInScreen().size();
}

bool WebUIBrowserWindow::IsContentsElementReady() const {
  BrowserElements* elements = BrowserElements::From(browser_);
  return elements && elements->GetElement(kContentsContainerViewElementId);
}

void WebUIBrowserWindow::SetContentsSize(const gfx::Size& size) {
  if (!IsContentsElementReady()) {
    deferred_contents_size_ = size;
    return;
  }

  if (size == GetContentsSize()) {
    deferred_contents_size_.reset();
    return;
  }

  gfx::Rect bounds = GetBounds();
  bounds.set_size(bounds.size() + size - GetContentsSize());
  SetBounds(bounds);
  deferred_contents_size_.reset();
}

void WebUIBrowserWindow::OnContentsElementShown(ui::TrackedElement* element) {
  if (deferred_contents_size_.has_value()) {
    SetContentsSize(deferred_contents_size_.value());
  }
}

autofill::AutofillBubbleHandler*
WebUIBrowserWindow::GetAutofillBubbleHandler() {
  NOTIMPLEMENTED_LOG_ONCE();
  return nullptr;
}

LocationBar* WebUIBrowserWindow::GetLocationBar() const {
  return location_bar_.get();
}

ui::AcceleratorProvider* WebUIBrowserWindow::GetAcceleratorProvider() {
  return this;
}

PinnedToolbarActions* WebUIBrowserWindow::GetPinnedToolbarActions() {
  return nullptr;
}

void WebUIBrowserWindow::SetFocusToLocationBar(bool is_user_initiated) {
  if (webui_browser::mojom::Page* page = GetWebUIBrowserUI()->page()) {
    page->SetFocusToLocationBar(is_user_initiated);
  }
}

void WebUIBrowserWindow::UpdateReloadStopState(bool is_loading, bool force) {
  if (webui_browser::mojom::Page* page = GetWebUIBrowserUI()->page()) {
    page->SetReloadStopState(is_loading);
  }
}

void WebUIBrowserWindow::UpdateToolbar(content::WebContents* contents) {
  NOTIMPLEMENTED_LOG_ONCE();
}

bool WebUIBrowserWindow::UpdateToolbarSecurityState() {
  NOTIMPLEMENTED_LOG_ONCE();
  return false;
}

void WebUIBrowserWindow::UpdateCustomTabBarVisibility(bool visible,
                                                      bool animate) {
  NOTIMPLEMENTED_LOG_ONCE();
}

void WebUIBrowserWindow::ResetToolbarTabState(content::WebContents* contents) {
  NOTIMPLEMENTED_LOG_ONCE();
}

void WebUIBrowserWindow::FocusToolbar() {
  NOTIMPLEMENTED_LOG_ONCE();
}

void WebUIBrowserWindow::ToolbarSizeChanged(bool is_animating) {
  NOTIMPLEMENTED_LOG_ONCE();
}

void WebUIBrowserWindow::TabDraggingStatusChanged(bool is_dragging) {
  NOTIMPLEMENTED_LOG_ONCE();
}

void WebUIBrowserWindow::LinkOpeningFromGesture(
    ui::mojom::WindowOpenDisposition disposition) {
  NOTIMPLEMENTED_LOG_ONCE();
}

void WebUIBrowserWindow::FocusAppMenu() {
  NOTIMPLEMENTED_LOG_ONCE();
}

void WebUIBrowserWindow::OnFocusBookmarksToolbar() {
  NOTIMPLEMENTED_LOG_ONCE();
}

bool WebUIBrowserWindow::IsTabStripEditable() const {
  return true;
}

bool WebUIBrowserWindow::IsTabStripCloseable() const {
  // TODO(webium): don't close a window during tab dragging.
  return true;
}

void WebUIBrowserWindow::DisableTabStripEditingForTesting() {
  NOTIMPLEMENTED_LOG_ONCE();
}

bool WebUIBrowserWindow::IsToolbarVisible() const {
  NOTIMPLEMENTED_LOG_ONCE();
  return false;
}

bool WebUIBrowserWindow::IsToolbarShowing() const {
  NOTIMPLEMENTED_LOG_ONCE();
  return false;
}

bool WebUIBrowserWindow::IsLocationBarVisible() const {
  return true;
}

void WebUIBrowserWindow::ShowUpdateChromeDialog() {
  NOTIMPLEMENTED_LOG_ONCE();
}

void WebUIBrowserWindow::ShowIntentPickerBubble(
    std::vector<apps::IntentPickerAppInfo> app_info,
    bool show_stay_in_chrome,
    bool show_remember_selection,
    apps::IntentPickerBubbleType bubble_type,
    const std::optional<url::Origin>& initiating_origin,
    IntentPickerResponse callback) {
  NOTIMPLEMENTED_LOG_ONCE();
}

void WebUIBrowserWindow::ShowBookmarkBubble(const GURL& url,
                                            bool already_bookmarked) {
  NOTIMPLEMENTED_LOG_ONCE();
}

#if BUILDFLAG(IS_CHROMEOS)
void WebUIBrowserWindow::ToggleMultitaskMenu() {
  NOTIMPLEMENTED_LOG_ONCE();
}
#endif  // BUILDFLAG(IS_CHROMEOS)

ShowTranslateBubbleResult WebUIBrowserWindow::ShowTranslateBubble(
    content::WebContents* contents,
    translate::TranslateStep step,
    const std::string& source_language,
    const std::string& target_language,
    translate::TranslateErrors error_type,
    bool is_user_gesture) {
  NOTIMPLEMENTED_LOG_ONCE();
  return ShowTranslateBubbleResult::kBrowserWindowNotValid;
}

DownloadBubbleUIController*
WebUIBrowserWindow::GetDownloadBubbleUIController() {
  NOTIMPLEMENTED_LOG_ONCE();
  return nullptr;
}

void WebUIBrowserWindow::ConfirmBrowserCloseWithPendingDownloads(
    int download_count,
    UnloadController::DownloadCloseType dialog_type,
    base::OnceCallback<void(bool)> callback) {
  NOTIMPLEMENTED_LOG_ONCE();
}

void WebUIBrowserWindow::UserChangedTheme(
    BrowserThemeChangeType theme_change_type) {
  NotifyColorProviderChanged();
  if (widget_) {
    const bool optimize_theme_change =
        base::FeatureList::IsEnabled(::features::kThemeChangeOptimization);
    if (theme_change_type != BrowserThemeChangeType::kNativeTheme) {
      // Force ThemeChanged() to run for browser/webapp theme updates because
      // custom ThemeProvider image/tint assets may change without changing
      // ColorProviderKey.
      widget_->ResetLastColorProviderKey();
      views::Widget::ForEachOwnedWidget(
          widget_->GetNativeView(),
          [](views::Widget* owned) { owned->ResetLastColorProviderKey(); });
    }
    widget_->ThemeChanged();
    if (!optimize_theme_change &&
        theme_change_type != BrowserThemeChangeType::kNativeTheme) {
      views::Widget::ForEachOwnedWidget(
          widget_->GetNativeView(),
          [](views::Widget* owned) { owned->ThemeChanged(); });
    }
  }
  extensions_container_->NotifyOfAllActions();  // Icons may need re-rendering.
}

void WebUIBrowserWindow::ZoomChangedForActiveTab(bool can_show_bubble) {
  auto* tab = browser_->GetActiveTabInterface();
  if (!tab) {
    return;
  }

  auto* zoom_view_controller = zoom::ZoomViewController::From(tab);
  if (!zoom_view_controller) {
    return;
  }

  zoom_view_controller->UpdatePageActionIconAndBubbleVisibility(
      /*prefer_to_show_bubble=*/can_show_bubble, /*from_user_gesture=*/false);
}

void WebUIBrowserWindow::ShowAppMenu() {
  NOTIMPLEMENTED_LOG_ONCE();
}

void WebUIBrowserWindow::PreHandleDragUpdate(const content::DropData& drop_data,
                                             const gfx::PointF& point) {
  NOTIMPLEMENTED_LOG_ONCE();
}

void WebUIBrowserWindow::PreHandleDragExit() {
  NOTIMPLEMENTED_LOG_ONCE();
}

void WebUIBrowserWindow::HandleDragEnded() {
  NOTIMPLEMENTED_LOG_ONCE();
}

content::KeyboardEventProcessingResult
WebUIBrowserWindow::PreHandleKeyboardEvent(
    const input::NativeWebKeyboardEvent& event) {
  if ((event.GetType() != blink::WebInputEvent::Type::kRawKeyDown) &&
      (event.GetType() != blink::WebInputEvent::Type::kKeyUp)) {
    return content::KeyboardEventProcessingResult::NOT_HANDLED;
  }

  ui::Accelerator accelerator =
      ui::GetAcceleratorFromNativeWebKeyboardEvent(event);

  // What we have to do here is as follows:
  // - If the |browser_| is for an app, do nothing.
  // - On CrOS if |accelerator| is deprecated, we allow web contents to consume
  //   it if needed.
  // - If the |browser_| is not for an app, and the |accelerator| is not
  //   associated with the browser (e.g. an Ash shortcut), process it.
  // - If the |browser_| is not for an app, and the |accelerator| is associated
  //   with the browser, and it is a reserved one (e.g. Ctrl+w), process it.
  // - If the |browser_| is not for an app, and the |accelerator| is associated
  //   with the browser, and it is not a reserved one, do nothing.

  if (browser_->GetType() == BrowserWindowInterface::Type::TYPE_APP ||
      browser_->GetType() == BrowserWindowInterface::Type::TYPE_APP_POPUP) {
    // Let all keys fall through to a v1 app's web content, even accelerators.
    // We don't use NOT_HANDLED_IS_SHORTCUT here. If we do that, the app
    // might not be able to see a subsequent Char event. See
    // blink::WidgetBaseInputHandler::HandleInputEvent for details.
    return content::KeyboardEventProcessingResult::NOT_HANDLED;
  }

  int command_id;
  if (!FindCommandIdForAccelerator(accelerator, &command_id)) {
    return content::KeyboardEventProcessingResult::NOT_HANDLED;
  }

  // TODO(webium): Handle shortcuts that are registered in the FocusManager.
  // We handle only browser window shortcuts here. Secondary UIs can
  // registered their own shortcuts (e.g. Ctrl+Enter closes the Find Bar) via
  // FocusManager::RegisterAccelerator().
  if (accelerator_manager_.Process(accelerator)) {
    return content::KeyboardEventProcessingResult::HANDLED;
  }

  // BrowserView does not register RELEASED accelerators. So if we can find the
  // command id from |accelerator_table_|, it must be a keydown event. This
  // DCHECK ensures we won't accidentally return NOT_HANDLED for a later added
  // RELEASED accelerator in BrowserView.
  CHECK_EQ(event.GetType(), blink::WebInputEvent::Type::kRawKeyDown,
           base::NotFatalUntil::M162);
  // |accelerator| is a non-reserved browser shortcut (e.g. Ctrl+f).
  return content::KeyboardEventProcessingResult::NOT_HANDLED_IS_SHORTCUT;
}

// These functions have Mac implementations in webui_browser_window_mac.mm.
#if !BUILDFLAG(IS_MAC)
bool WebUIBrowserWindow::HandleKeyboardEvent(
    const input::NativeWebKeyboardEvent& event) {
  return false;
}

views::NativeWidget* WebUIBrowserWindow::CreateNativeWidget() {
  return nullptr;
}
#endif

std::unique_ptr<FindBar> WebUIBrowserWindow::CreateFindBar() {
  return std::make_unique<FindBarHost>(FindBarOwner::From(browser_));
}

web_modal::WebContentsModalDialogHost*
WebUIBrowserWindow::GetWebContentsModalDialogHost() {
  return modal_dialog_host_.get();
}

web_modal::WebContentsModalDialogHost*
WebUIBrowserWindow::GetWebContentsModalDialogHostFor(
    content::WebContents* web_contents) {
  return modal_dialog_host_.get();
}

void WebUIBrowserWindow::ShowAvatarBubbleFromAvatarButton(
    bool is_source_accelerator) {
  NOTIMPLEMENTED_LOG_ONCE();
}

void WebUIBrowserWindow::ShowHatsDialog(
    const std::string& site_id,
    const std::optional<std::string>& hats_histogram_name,
    const std::optional<uint64_t> hats_survey_ukm_id,
    base::OnceClosure success_callback,
    base::OnceClosure failure_callback,
    const SurveyBitsData& product_specific_bits_data,
    const SurveyStringData& product_specific_string_data) {
  NOTIMPLEMENTED_LOG_ONCE();
}

std::string WebUIBrowserWindow::GetWorkspace() const {
  NOTIMPLEMENTED_LOG_ONCE();
  return std::string();
}

bool WebUIBrowserWindow::IsVisibleOnAllWorkspaces() const {
  NOTIMPLEMENTED_LOG_ONCE();
  return false;
}

void WebUIBrowserWindow::ShowEmojiPanel() {
  NOTIMPLEMENTED_LOG_ONCE();
}

std::unique_ptr<content::EyeDropper> WebUIBrowserWindow::OpenEyeDropper(
    content::RenderFrameHost* frame,
    content::EyeDropperListener* listener) {
  NOTIMPLEMENTED_LOG_ONCE();
  return nullptr;
}

void WebUIBrowserWindow::ShowCaretBrowsingDialog() {
  NOTIMPLEMENTED_LOG_ONCE();
}

void WebUIBrowserWindow::CreateTabSearchBubble() {
  NOTIMPLEMENTED_LOG_ONCE();
}

void WebUIBrowserWindow::CloseTabSearchBubble() {
  NOTIMPLEMENTED_LOG_ONCE();
}

void WebUIBrowserWindow::ShowIncognitoClearBrowsingDataDialog() {
  NOTIMPLEMENTED_LOG_ONCE();
}

void WebUIBrowserWindow::ShowIncognitoHistoryDisclaimerDialog() {
  NOTIMPLEMENTED_LOG_ONCE();
}

bool WebUIBrowserWindow::IsUnframedModeEnabled() const {
  NOTIMPLEMENTED_LOG_ONCE();
  return false;
}

bool WebUIBrowserWindow::GetCanResize() {
  return widget_delegate_->CanResize();
}

ui::mojom::WindowShowState WebUIBrowserWindow::GetWindowShowState() const {
  if (IsMaximized()) {
    return ui::mojom::WindowShowState::kMaximized;
  } else if (IsMinimized()) {
    return ui::mojom::WindowShowState::kMinimized;
  } else if (IsFullscreen()) {
    return ui::mojom::WindowShowState::kFullscreen;
  } else {
    return ui::mojom::WindowShowState::kDefault;
  }
}

void WebUIBrowserWindow::ShowChromeLabs() {
  NOTIMPLEMENTED_LOG_ONCE();
}

BrowserView* WebUIBrowserWindow::AsBrowserView() {
  NOTIMPLEMENTED_LOG_ONCE();
  return nullptr;
}

gfx::Rect WebUIBrowserWindow::GetBounds() const {
  return widget_ ? widget_->GetWindowBoundsInScreen() : gfx::Rect();
}

bool WebUIBrowserWindow::IsMaximized() const {
  return widget_ && widget_->IsMaximized();
}

bool WebUIBrowserWindow::IsMinimized() const {
  return widget_ && widget_->IsMinimized();
}

bool WebUIBrowserWindow::IsFullscreen() const {
  return widget_ && widget_->IsFullscreen();
}

gfx::Rect WebUIBrowserWindow::GetRestoredBounds() const {
  return widget_ ? widget_->GetRestoredBounds() : gfx::Rect();
}

ui::mojom::WindowShowState WebUIBrowserWindow::GetRestoredState() const {
  NOTIMPLEMENTED_LOG_ONCE();
  return ui::mojom::WindowShowState::kDefault;
}

void WebUIBrowserWindow::Maximize() {
  widget_->Maximize();
}

void WebUIBrowserWindow::Minimize() {
  widget_->Minimize();
}

void WebUIBrowserWindow::Restore() {
  widget_->Restore();
}

void WebUIBrowserWindow::OnWindowCloseRequested(
    views::Widget::ClosedReason close_reason) {
  // You cannot close a frame for which there is an active originating drag
  // session, and give beforeunload handlers, the user, or policy the chance to
  // cancel the close before we hide the window below.
  if (TabClosePolicy::IsBlockedByTabDrag(browser_) ||
      !UnloadController::From(browser_)->HandleBeforeClose()) {
    // Need to reset the synchronous close callback after each Close() call as
    // it's reset once used.  Close() is generally called twice during shutdown.
    widget_->MakeCloseSynchronous(base::BindOnce(
        &WebUIBrowserWindow::OnWindowCloseRequested, base::Unretained(this)));
    return;
  }

  if (!browser_->tab_strip_model()->empty()) {
    // Tab strip isn't empty.  Hide the frame (so it appears to have closed
    // immediately) and close all the tabs, allowing the renderers to shut
    // down. Re-arm the synchronous close callback so TabStripEmpty() re-enters
    // here instead of falling through to native widget close.
    widget_->MakeCloseSynchronous(base::BindOnce(
        &WebUIBrowserWindow::OnWindowCloseRequested, base::Unretained(this)));
    widget_->Hide();
  }
  UnloadController::From(browser_)->OnWindowClosing();
}

WebUIBrowserWindow::WidgetDelegate::WidgetDelegate(
    WebUIBrowserWindow* window,
    WebUIBrowserWebContentsDelegate* web_contents_delegate)
    : browser_window_(window), web_contents_delegate_(web_contents_delegate) {
  // TODO(webium): May want to override these for Apps or Picture-in-picture.
  SetCanResize(BrowserInitState::From(&*browser_window_->browser_)
                   ->create_params()
                   .can_resize);
  SetCanMaximize(BrowserInitState::From(&*browser_window_->browser_)
                     ->create_params()
                     .can_maximize);
  SetCanFullscreen(BrowserInitState::From(&*browser_window_->browser_)
                       ->create_params()
                       .can_fullscreen);
  SetCanMinimize(true);
}

bool WebUIBrowserWindow::WidgetDelegate::ShouldSaveWindowPlacement() const {
  // If IsFullscreen() is true, we've just changed into fullscreen mode, and
  // we're catching the going-into-fullscreen sizing and positioning calls,
  // which we want to ignore.
  return !browser_window_->IsFullscreen() &&
         chrome::ShouldSaveWindowPlacement(browser_window_->browser());
}

void WebUIBrowserWindow::WidgetDelegate::SaveWindowPlacement(
    const gfx::Rect& bounds,
    ui::mojom::WindowShowState show_state) {
  CHECK(ShouldSaveWindowPlacement());
  views::WidgetDelegate::SaveWindowPlacement(bounds, show_state);
  chrome::SaveWindowPlacement(browser_window_->browser(), bounds, show_state);
}

bool WebUIBrowserWindow::WidgetDelegate::GetSavedWindowPlacement(
    const views::Widget* widget,
    gfx::Rect* bounds,
    ui::mojom::WindowShowState* show_state) const {
  chrome::GetSavedWindowBoundsAndShowState(browser_window_->browser(), bounds,
                                           show_state);
  return true;
}

views::ClientView* WebUIBrowserWindow::WidgetDelegate::CreateClientView(
    views::Widget* widget) {
  return new WebUIBrowserClientView(web_contents_delegate_, widget,
                                    TransferOwnershipOfContentsView());
}

std::u16string WebUIBrowserWindow::WidgetDelegate::GetWindowTitle() const {
  // TODO(webium):  BrowserView::GetWindowTitle() has some magic for media
  // on Mac.
  return WindowMetadataController::From(browser_window_->browser())
      ->GetWindowTitleForCurrentTab(true /* include_app_name */);
}

bool WebUIBrowserWindow::WidgetDelegate::ShouldDescendIntoChildForEventHandling(
    gfx::NativeView child,
    const gfx::Point& location) {
#if BUILDFLAG(IS_CHROMEOS)
  // The titlebar has `app-region: drag;` set, so we shouldn't descend into it
  // for event handling on ChromeOS.
  if (GetWidget() &&
      GetWidget()->GetNonClientComponent(location) == HTCAPTION) {
    return false;
  }
  return true;
#else
  // Other platforms such as Windows do hit testing (WM_NCHITTEST) before
  // sending pointer events. That happens before aura::Window has a chance to
  // call ShouldDescendIntoChildForEventHandling(), so use the default
  // implementation instead.
  return views::WidgetDelegate::ShouldDescendIntoChildForEventHandling(
      child, location);
#endif  // BUILDFLAG(IS_CHROMEOS)
}

WebUIBrowserUI* WebUIBrowserWindow::GetWebUIBrowserUI() const {
  return web_contents_delegate_->web_contents()
      ->GetWebUI()
      ->GetController()
      ->GetAs<WebUIBrowserUI>();
}

void WebUIBrowserWindow::ShowSidePanel(SidePanelEntryKey side_panel_entry_key) {
  GetWebUIBrowserUI()->ShowSidePanel(side_panel_entry_key);
}

void WebUIBrowserWindow::CloseSidePanel() {
  GetWebUIBrowserUI()->CloseSidePanel();
}

WebUIBrowserSidePanelUI* WebUIBrowserWindow::GetWebUIBrowserSidePanelUI() {
  return static_cast<WebUIBrowserSidePanelUI*>(SidePanelUI::From(browser_));
}
