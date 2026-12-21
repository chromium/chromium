// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/web_applications/web_app_browser_controller.h"

#include <algorithm>
#include <string_view>

#include "ash/constants/web_app_id_constants.h"
#include "base/callback_list.h"
#include "base/check_is_test.h"
#include "base/check_op.h"
#include "base/containers/flat_set.h"
#include "base/feature_list.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/apps/app_service/app_service_proxy.h"
#include "chrome/browser/apps/app_service/app_service_proxy_factory.h"
#include "chrome/browser/profiles/keep_alive/profile_keep_alive_types.h"
#include "chrome/browser/profiles/keep_alive/scoped_profile_keep_alive.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/unload_controller.h"
#include "chrome/browser/ui/web_applications/web_app_dialogs.h"
#include "chrome/browser/ui/web_applications/web_app_launch_utils.h"
#include "chrome/browser/ui/web_applications/web_app_tabbed_utils.h"
#include "chrome/browser/web_applications/locks/app_lock.h"
#include "chrome/browser/web_applications/model/display_override.h"
#include "chrome/browser/web_applications/model/migration_behavior.h"
#include "chrome/browser/web_applications/proto/web_app.pb.h"
#include "chrome/browser/web_applications/ui_manager/update_dialog_types.h"
#include "chrome/browser/web_applications/url_pattern_with_regex_matcher.h"
#include "chrome/browser/web_applications/web_app.h"
#include "chrome/browser/web_applications/web_app_command_scheduler.h"
#include "chrome/browser/web_applications/web_app_constants.h"
#include "chrome/browser/web_applications/web_app_filter.h"
#include "chrome/browser/web_applications/web_app_helpers.h"
#include "chrome/browser/web_applications/web_app_icon_generator.h"
#include "chrome/browser/web_applications/web_app_icon_manager.h"
#include "chrome/browser/web_applications/web_app_install_manager.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/browser/web_applications/web_app_registrar.h"
#include "chrome/browser/web_applications/web_app_registry_update.h"
#include "chrome/browser/web_applications/web_app_scope.h"
#include "chrome/browser/web_applications/web_app_sync_bridge.h"
#include "chrome/browser/web_applications/web_app_tab_helper.h"
#include "chrome/browser/web_applications/web_app_ui_manager.h"
#include "chrome/common/chrome_features.h"
#include "chrome/grit/generated_resources.h"
#include "components/keep_alive_registry/keep_alive_types.h"
#include "components/keep_alive_registry/scoped_keep_alive.h"
#include "components/password_manager/core/common/password_manager_features.h"
#include "components/services/app_service/public/cpp/app_registry_cache.h"
#include "components/services/app_service/public/cpp/app_types.h"
#include "components/webapps/browser/installable/installable_metrics.h"
#include "components/webapps/common/web_app_id.h"
#include "content/public/browser/site_isolation_policy.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/safe_url_pattern.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/gfx/favicon_size.h"
#include "ui/gfx/image/image.h"
#include "ui/native_theme/native_theme.h"
#include "ui/views/layout/layout_provider.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_features.h"
#include "chrome/browser/ash/apps/apk_web_app_service.h"
#include "chrome/browser/ash/system_web_apps/color_helpers.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/web_applications/chromeos_web_app_experiments.h"
#include "chromeos/ash/components/browser_delegate/browser_controller.h"
#include "chromeos/ash/experiences/system_web_apps/types/system_web_app_delegate.h"
#include "components/tabs/public/tab_context_menu_command.h"
#include "ui/menus/simple_menu_model.h"
#endif

namespace web_app {

namespace {

#if BUILDFLAG(IS_CHROMEOS)
constexpr char kRelationship[] = "delegate_permission/common.handle_all_urls";
#endif  // BUILDFLAG(IS_CHROMEOS)

base::OnceClosure& IconLoadCallbackForTesting() {
  static base::NoDestructor<base::OnceClosure> callback;
  return *callback;
}

base::OnceClosure& ManifestUpdateAppliedCallbackForTesting() {
  static base::NoDestructor<base::OnceClosure> callback;
  return *callback;
}

}  // namespace

WebAppBrowserController::WebAppBrowserController(
    WebAppProvider& provider,
    BrowserWindowInterface* browser,
    webapps::AppId app_id,
#if BUILDFLAG(IS_CHROMEOS)
    const ash::SystemWebAppDelegate* system_app,
#endif  // BUILDFLAG(IS_CHROMEOS)
    bool has_tab_strip)
    : AppBrowserController(browser, std::move(app_id), has_tab_strip),
      provider_(provider),
#if BUILDFLAG(IS_CHROMEOS)
      system_app_(system_app),
#endif  // BUILDFLAG(IS_CHROMEOS)
      has_pinned_home_tab_(has_tab_strip &&
                           provider.registrar_unsafe()
                               .GetAppPinnedHomeTabUrl(this->app_id())
                               .has_value()) {
  effective_display_mode_ =
      registrar().GetAppEffectiveDisplayMode(this->app_id());
  install_manager_observation_.Observe(&provider.install_manager());
  registrar_observation_.Observe(&provider.registrar_unsafe());
  PerformDigitalAssetLinkVerification(browser);

  if (AppUsesWindowControlsOverlay()) {
    per_window_wco_enabled_ =
        registrar().GetWindowControlsOverlayEnabled(this->app_id());
  }

  if (const WebApp* app = registrar().GetAppById(this->app_id())) {
    if (auto pending_migration_info = app->pending_migration_info()) {
      if (pending_migration_info->behavior() == MigrationBehavior::kForce) {
        base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE,
            base::BindOnce(&WebAppBrowserController::
                               CreateMetadataAndTriggerAppMigrationDialog,
                           weak_ptr_factory_.GetWeakPtr(),
                           /*is_forced_migration_on_startup=*/true,
                           base::TimeTicks::Now()));
      }
    }
  }
}

WebAppBrowserController::~WebAppBrowserController() = default;

WebAppBrowserController* WebAppBrowserController::From(
    BrowserWindowInterface* browser) {
  auto* result = AppBrowserController::From(browser);
  return result ? result->AsWebAppBrowserController() : nullptr;
}

bool WebAppBrowserController::HasMinimalUiButtons() const {
  if (has_tab_strip()) {
    return false;
  }
  return effective_display_mode_ == DisplayMode::kMinimalUi;
}

#if BUILDFLAG(IS_CHROMEOS)
std::optional<base::flat_set<tabs::TabContextMenuCommand>>
WebAppBrowserController::GetAllowedTabMenuCommands() const {
  if (system_app()) {
    return system_app()->GetAllowedTabMenuCommands();
  }
  return std::nullopt;
}
#endif  // BUILDFLAG(IS_CHROMEOS)

bool WebAppBrowserController::AppUsesWindowControlsOverlay() const {
  return effective_display_mode_ == DisplayMode::kWindowControlsOverlay;
}

bool WebAppBrowserController::IsWindowControlsOverlayEnabled() const {
  if (AppUsesWindowControlsOverlay() &&
      base::FeatureList::IsEnabled(
          features::kDesktopPWAsWindowControlsOverlayWithNoToggle)) {
    return true;
  }

  // Default behavior: require both manifest support and user enablement.
  return AppUsesWindowControlsOverlay() && per_window_wco_enabled_;
}

void WebAppBrowserController::ToggleWindowControlsOverlayEnabled(
    base::OnceClosure on_complete) {
  CHECK(AppUsesWindowControlsOverlay(), base::NotFatalUntil::M162);

  per_window_wco_enabled_ = !IsWindowControlsOverlayEnabled();

  provider_->scheduler().ScheduleCallback(
      "WebAppBrowserController::ToggleWindowControlsOverlayEnabled",
      AppLockDescription(app_id()),
      base::BindOnce(
          [](const webapps::AppId& app_id, bool wco_enabled, AppLock& lock,
             base::DictValue& debug_value) {
            if (!lock.registrar().AppMatches(
                    app_id, WebAppFilter::IsAppSurfaceableToUser())) {
              return;
            }
            ScopedRegistryUpdate update = lock.sync_bridge().BeginUpdate();
            update->UpdateApp(app_id)->SetWindowControlsOverlayEnabled(
                wco_enabled);
          },
          app_id(), per_window_wco_enabled_),
      /*on_complete=*/std::move(on_complete));
}

bool WebAppBrowserController::AppUsesUnframedMode() const {
  return IsIsolatedWebApp() &&
         effective_display_mode_ == DisplayMode::kUnframed;
}

bool WebAppBrowserController::UrlMatchesUnframedPattern(const GURL& url) const {
  const WebApp* app = registrar().GetAppById(app_id());
  if (app == nullptr) {
    return false;
  }

  auto it = std::ranges::find_if(
      app->display_mode_override(), [](const DisplayOverride& item) {
        return item.display_mode() == DisplayMode::kUnframed;
      });
  if (it == app->display_mode_override().end()) {
    return false;
  }

  return it->url_patterns().empty() ||
         std::ranges::any_of(
             it->url_patterns(), [&url](const blink::SafeUrlPattern& pattern) {
               return UrlPatternWithRegexMatcher(pattern).Match(url);
             });
}

bool WebAppBrowserController::AppUsesTabbed() const {
  if (!base::FeatureList::IsEnabled(blink::features::kDesktopPWAsTabStrip)) {
    return false;
  }
  return effective_display_mode_ == DisplayMode::kTabbed;
}

bool WebAppBrowserController::IsIsolatedWebApp() const {
  return registrar().AppMatches(app_id(), WebAppFilter::IsIsolatedApp() |
                                              WebAppFilter::IsIsolatedSubApp());
}

gfx::Rect WebAppBrowserController::GetDefaultBounds() const {
#if BUILDFLAG(IS_CHROMEOS)
  if (system_app_) {
    return system_app_->GetDefaultBounds(
        ash::BrowserController::GetInstance()->GetDelegate(browser()));
  }
#endif  // BUILDFLAG(IS_CHROMEOS)
  return gfx::Rect();
}

bool WebAppBrowserController::HasReloadButton() const {
#if BUILDFLAG(IS_CHROMEOS)
  if (system_app_) {
    return system_app_->ShouldHaveReloadButtonInMinimalUi();
  }
#endif  // BUILDFLAG(IS_CHROMEOS)
  return true;
}

bool WebAppBrowserController::HasPendingUpdate() const {
  const WebApp* app = registrar().GetAppById(app_id());
  return app && app->pending_update_info().has_value();
}

bool WebAppBrowserController::HasPendingMigration() const {
  if (!registrar().AppMatches(app_id(),
                              WebAppFilter::IsAppValidMigrationSource())) {
    return false;
  }
  const WebApp* app = registrar().GetAppById(app_id());
  return app && app->pending_migration_info().has_value();
}

bool WebAppBrowserController::HasPendingUpdateNotIgnoredByUser() const {
  const WebApp* app = registrar().GetAppById(app_id());
  if (!app || !app->pending_update_info().has_value()) {
    return false;
  }
  CHECK(app->pending_update_info()->has_was_ignored());
  return !app->pending_update_info()->was_ignored();
}

void WebAppBrowserController::TriggerAppUpdateOrMigrationDialog(
    base::TimeTicks start_time) const {
  if (registrar().GetAppById(app_id())->pending_migration_info()) {
    CreateMetadataAndTriggerAppMigrationDialog(
        /*is_forced_migration_on_startup=*/false, start_time);
  } else {
    CreateMetadataAndTriggerAppUpdateDialog(start_time);
  }
}

void WebAppBrowserController::CreateMetadataAndTriggerAppUpdateDialog(
    base::TimeTicks start_time) const {
  provider_->scheduler().ReadAppUpdateDataFromDisk(
      app_id(),
      base::BindOnce(
          &WebAppBrowserController::OnMetadataObtainedTriggerUpdateDialog,
          weak_ptr_factory_.GetWeakPtr(), start_time));
}

void WebAppBrowserController::CreateMetadataAndTriggerAppMigrationDialog(
    bool is_forced_migration_on_startup,
    base::TimeTicks start_time) const {
  auto pending_migration_info =
      registrar().GetAppById(app_id())->pending_migration_info();
  CHECK(pending_migration_info);
  std::optional<webapps::ManifestId> manifest_id =
      pending_migration_info->manifest_id();
  CHECK(manifest_id.has_value());
  webapps::AppId destination_app_id =
      GenerateAppIdFromManifestId(*manifest_id);
  provider_->scheduler().ReadAppMigrationDataFromDisk(
      app_id(), destination_app_id, is_forced_migration_on_startup,
      base::BindOnce(
          &WebAppBrowserController::OnMetadataObtainedTriggerMigrationDialog,
          weak_ptr_factory_.GetWeakPtr(), start_time));
}

bool WebAppBrowserController::IsWindowCaptureHandleAllowed() const {
// TODO(crbug.com/510716187): Enable for other platforms once macOS native
// window ID translation is implemented.
#if BUILDFLAG(IS_CHROMEOS)
  // Drop PWAs that are actively rendering with a tab strip.
  if (has_tab_strip()) {
    return false;
  }

  return registrar().AppMatches(
      app_id(), web_app::WebAppFilter::IsWindowCaptureHandleAllowed());
#else
  return false;
#endif
}

#if !BUILDFLAG(IS_CHROMEOS)
bool WebAppBrowserController::HasProfileMenuButton() const {
#if BUILDFLAG(IS_MAC)
  return true;
#else
  return app_id() == ash::kPasswordManagerAppId;
#endif
}

bool WebAppBrowserController::IsProfileMenuButtonVisible() const {
  CHECK(HasProfileMenuButton());
  if (app_id() == ash::kPasswordManagerAppId) {
    return true;
  }
#if BUILDFLAG(IS_MAC)
  return AppShimRegistry::Get()->GetInstalledProfilesForApp(app_id()).size() >
         1;
#else
  NOTREACHED();
#endif
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_CHROMEOS)
const ash::SystemWebAppDelegate* WebAppBrowserController::system_app() const {
  return system_app_;
}
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_MAC)
bool WebAppBrowserController::AlwaysShowToolbarInFullscreen() const {
  // Reading this setting synchronously rather than going through the command
  // manager greatly simplifies where this is read. This should be fine, since
  // this is only persisted in the web app db.
  return registrar().AlwaysShowToolbarInFullscreen(app_id());
}

void WebAppBrowserController::ToggleAlwaysShowToolbarInFullscreen() {
  provider_->scheduler().ScheduleCallback(
      "WebAppBrowserController::ToggleAlwaysShowToolbarInFullscreen",
      AppLockDescription(app_id()),
      base::BindOnce(
          [](const webapps::AppId& app_id, AppLock& lock,
             base::DictValue& debug_value) {
            // TODO(crbug.com/379136842): Consider requiring a local install.
            if (!lock.registrar().AppMatches(
                    app_id, WebAppFilter::IsAppSurfaceableToUser())) {
              return;
            }
            const bool show =
                !lock.registrar().AlwaysShowToolbarInFullscreen(app_id);
            {
              ScopedRegistryUpdate update = lock.sync_bridge().BeginUpdate();
              update->UpdateApp(app_id)->SetAlwaysShowToolbarInFullscreen(show);
            }
            lock.registrar().NotifyAlwaysShowToolbarInFullscreenChanged(app_id,
                                                                        show);
          },
          app_id()),
      /*on_complete=*/base::DoNothing());
}
#endif

#if BUILDFLAG(IS_CHROMEOS)
bool WebAppBrowserController::ShouldShowCustomTabBar() const {
  if (AppBrowserController::ShouldShowCustomTabBar()) {
    return true;
  }

  return is_verified_.value_or(false);
}

void WebAppBrowserController::CheckDigitalAssetLinkRelationshipForAndroidApp(
    const std::string& package_name,
    const std::string& fingerprint) {
  // base::Unretained is safe as |asset_link_handler_| is owned by this object
  // and will be destroyed if this object is destroyed.
  // TODO(swestphal): Support passing several fingerprints for verification.
  std::vector<std::string> fingerprints{fingerprint};
  asset_link_handler_->CheckDigitalAssetLinkRelationshipForAndroidApp(
      url::Origin::Create(GetAppStartUrl()), kRelationship,
      std::move(fingerprints), package_name,
      base::BindOnce(&WebAppBrowserController::OnRelationshipCheckComplete,
                     base::Unretained(this)));
}

void WebAppBrowserController::OnRelationshipCheckComplete(
    content_relationship_verification::RelationshipCheckResult result) {
  bool should_show_cct = false;
  switch (result) {
    case content_relationship_verification::RelationshipCheckResult::kSuccess:
      should_show_cct = false;
      break;
    case content_relationship_verification::RelationshipCheckResult::kFailure:
    case content_relationship_verification::RelationshipCheckResult::
        kNoConnection:
      should_show_cct = true;
      break;
  }
  is_verified_ = should_show_cct;
  BrowserWindow::FromBrowser(browser())->UpdateCustomTabBarVisibility(
      should_show_cct, false /* animate */);
}
#endif  // BUILDFLAG(IS_CHROMEOS)

void WebAppBrowserController::OnWebAppUninstalled(
    const webapps::AppId& uninstalled_app_id,
    webapps::WebappUninstallSource uninstall_source) {
  if (uninstalled_app_id == app_id()) {
    // Forcibly close the window, skipping any beforeunload prompts.
    UnloadController::From(browser())->set_force_skip_warning_user_on_close(
        true);
    chrome::CloseWindow(browser());
    UpdateCustomTabBarVisibility(/*animate=*/false);
  }
}

void WebAppBrowserController::OnWebAppManifestUpdated(
    const webapps::AppId& updated_app_id) {
  if (updated_app_id == app_id()) {
    UpdateThemeSupplier();
    app_icon_.reset();
    large_app_icon_.reset();
    large_app_icon_requested_ = false;
    BrowserWindow::FromBrowser(browser())->UpdateTitleBar();

    if (ManifestUpdateAppliedCallbackForTesting()) {
      std::move(ManifestUpdateAppliedCallbackForTesting()).Run();
    }
  }
}

void WebAppBrowserController::OnWebAppInstallManagerDestroyed() {
  install_manager_observation_.Reset();
}

void WebAppBrowserController::OnWebAppEffectiveScopeChanged(
    const webapps::AppId& app_id,
    const WebAppScope& new_scope) {
  if (app_id != this->app_id()) {
    return;
  }

  // When the HostedAppController finally goes away, pipe through the
  // WebAppScope appropriately to remove another registrar lookup.
  UpdateCustomTabBarVisibility(/*animate=*/true);
}

void WebAppBrowserController::OnAppRegistrarDestroyed() {
  registrar_observation_.Reset();
}

ui::ImageModel WebAppBrowserController::GetWindowAppIcon() const {
#if BUILDFLAG(IS_LINUX)
  // Window managers may show the app icon at large sizes (e.g. in task
  // switchers), so provide a larger icon than the one shown in the frame.
  if (large_app_icon_) {
    return *large_app_icon_;
  }
  if (!large_app_icon_requested_ &&
      provider_->icon_manager().HasSmallestIcon(app_id(), {IconPurpose::ANY},
                                                kLauncherIconSize)) {
    large_app_icon_requested_ = true;
    provider_->icon_manager().ReadSmallestIcon(
        app_id(), {IconPurpose::ANY}, kLauncherIconSize,
        base::BindOnce(&WebAppBrowserController::OnReadIcon,
                       weak_ptr_factory_.GetWeakPtr(), /*large=*/true));
  }
#endif
  return GetWindowIcon();
}

ui::ImageModel WebAppBrowserController::GetWindowIcon() const {
  if (app_icon_) {
    return *app_icon_;
  }
  app_icon_ = GetFallbackAppIcon();

#if BUILDFLAG(IS_CHROMEOS)
  if (apps::AppServiceProxyFactory::IsAppServiceAvailableForProfile(
          browser()->GetProfile())) {
    LoadAppIcon(true /* allow_placeholder_icon */);
    return *app_icon_;
  }
#endif

  if (provider_->icon_manager().HasSmallestIcon(app_id(), {IconPurpose::ANY},
                                                kWebAppIconSmall)) {
    provider_->icon_manager().ReadSmallestIcon(
        app_id(), {IconPurpose::ANY}, kWebAppIconSmall,
        base::BindOnce(&WebAppBrowserController::OnReadIcon,
                       weak_ptr_factory_.GetWeakPtr(), /*large=*/false));
  }

  return *app_icon_;
}

gfx::ImageSkia WebAppBrowserController::GetHomeTabIcon() const {
  return provider_->icon_manager().GetMonochromeFavicon(app_id());
}

gfx::ImageSkia WebAppBrowserController::GetFallbackHomeTabIcon() const {
  return provider_->icon_manager().GetFaviconImageSkia(app_id());
}

gfx::ImageSkia WebAppBrowserController::GetAppMenuIcon() const {
  return provider_->icon_manager().GetFaviconImageSkia(app_id());
}

std::optional<SkColor> WebAppBrowserController::GetThemeColor() const {
#if BUILDFLAG(IS_CHROMEOS)
  // System App popups (settings pages) always use default theme.
  if (system_app() &&
      browser()->GetType() == BrowserWindowInterface::Type::TYPE_APP_POPUP) {
    return std::nullopt;
  }
#endif  // BUILDFLAG(IS_CHROMEOS)

  std::optional<SkColor> web_theme_color =
      AppBrowserController::GetThemeColor();
  if (web_theme_color) {
    return web_theme_color;
  }

#if BUILDFLAG(IS_CHROMEOS)
  if (ChromeOsWebAppExperiments::IgnoreManifestColor(app_id())) {
    return std::nullopt;
  }

  // System Apps with dynamic color ignore manifest and pull theme color from
  // the OS.
  if (system_app() && system_app()->UseSystemThemeColor()) {
    return ash::GetSystemThemeColor();
  }
#endif  // BUILDFLAG(IS_CHROMEOS)

  if (ui::NativeTheme::GetInstanceForNativeUi()->preferred_color_scheme() ==
      ui::NativeTheme::PreferredColorScheme::kDark) {
    if (std::optional<SkColor> dark_mode_color =
            registrar().GetAppDarkModeThemeColor(app_id())) {
      return dark_mode_color;
    }
  }

  return registrar().GetAppThemeColor(app_id());
}

std::optional<SkColor> WebAppBrowserController::GetBackgroundColor() const {
  std::optional<SkColor> web_contents_color =
      AppBrowserController::GetBackgroundColor();
  std::optional<SkColor> manifest_color = GetResolvedManifestBackgroundColor();

#if BUILDFLAG(IS_CHROMEOS)
  if (ChromeOsWebAppExperiments::IgnoreManifestColor(app_id())) {
    manifest_color = std::nullopt;
  }
#endif  // BUILDFLAG(IS_CHROMEOS)

  // Prefer an available web contents color but when such a color is
  // unavailable (i.e. in the time between when a window launches and it's web
  // content loads) attempt to pull the background color from the manifest.
  std::optional<SkColor> result =
      web_contents_color ? web_contents_color : manifest_color;

#if BUILDFLAG(IS_CHROMEOS)
  if (system_app() && system_app()->UseSystemThemeColor()) {
    // With jelly enabled, some system apps prefer system color over manifest.
    SkColor os_color = ash::GetSystemBackgroundColor();
    result = web_contents_color ? web_contents_color : os_color;
  }
#endif  // BUILDFLAG(IS_CHROMEOS)

  return result;
}

const GURL& WebAppBrowserController::GetAppStartUrl() const {
  return registrar().GetAppStartUrl(app_id());
}

const GURL& WebAppBrowserController::GetAppNewTabUrl() const {
  return registrar().GetAppNewTabUrl(app_id());
}

content::WebContents* WebAppBrowserController::GetPinnedHomeTab() const {
  return has_pinned_home_tab_
             ? browser()->tab_strip_model()->GetWebContentsAt(0)
             : nullptr;
}

bool WebAppBrowserController::ShouldHideNewTabButton() const {
#if BUILDFLAG(IS_CHROMEOS)
  // Configure new tab button visibility for system apps based on their delegate
  // implementation.
  if (system_app() && system_app()->ShouldHaveTabStrip()) {
    return system_app()->ShouldHideNewTabButton();
  }
#endif  // BUILDFLAG(IS_CHROMEOS)

  if (!registrar().IsTabbedWindowModeEnabled(app_id())) {
    return true;
  }

  // If the app added a pinned home tab without changing their new tab URL, we
  // hide the new tab button to avoid the start_url being opened in a non home
  // tab.
  return IsUrlInHomeTabScope(GetAppNewTabUrl());
}

bool WebAppBrowserController::IsUrlInHomeTabScope(const GURL& url) const {
  return registrar().IsUrlInHomeTabScope(url, app_id());
}

bool WebAppBrowserController::ShouldShowAppIconOnTab(int index) const {
#if BUILDFLAG(IS_CHROMEOS)
  return !system_app() &&
         web_app::IsPinnedHomeTab(browser()->tab_strip_model(), index);
#else
  return web_app::IsPinnedHomeTab(browser()->tab_strip_model(), index);
#endif
}

bool WebAppBrowserController::IsUrlInAppScope(const GURL& url) const {
#if BUILDFLAG(IS_CHROMEOS)
  if (system_app() && system_app()->IsUrlInSystemAppScope(url)) {
    return true;
  }
#endif  // BUILDFLAG(IS_CHROMEOS)

  std::optional<WebAppScope> scope = registrar().GetEffectiveScope(app_id());
  if (!scope.has_value()) {
    return false;
  }
  return scope->IsInScope(url, {.allow_http_to_https_upgrade = true});
}

bool WebAppBrowserController::IsOriginAllowedForAboutBlankPopup(
    const url::Origin& origin) const {
  return AppBrowserController::IsOriginAllowedForAboutBlankPopup(origin) ||
         (!origin.opaque() && IsUrlInAppScope(origin.GetURL()));
}

WebAppBrowserController* WebAppBrowserController::AsWebAppBrowserController() {
  return this;
}

std::u16string WebAppBrowserController::GetTitle() const {
  // When showing the toolbar, display the name of the app, instead of the
  // current page as the title.
  if (ShouldShowCustomTabBar()) {
    // TODO(crbug.com/40118430): Use name instead of short_name.
    return base::UTF8ToUTF16(registrar().GetAppShortName(app_id()));
  }

  std::u16string raw_title = AppBrowserController::GetTitle();

  std::u16string app_name = base::UTF8ToUTF16(
      provider_->registrar_unsafe().GetAppShortName(app_id()));

  // If app title is set, then use that with the app name as the title.
  std::optional<std::u16string> application_title;
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  if (web_contents) {
    application_title = web_contents->GetApplicationTitle();
  }

  // If the app title is empty, then use the app name.
  if (application_title.has_value()) {
    return application_title.value().empty()
               ? app_name
               : l10n_util::GetStringFUTF16(IDS_WEB_APP_WITH_APP_TITLE,
                                            app_name,
                                            application_title.value());
  }
  if (base::StartsWith(raw_title, app_name)) {
    return raw_title;
  }

  if (raw_title.empty()) {
    return app_name;
  }

#if BUILDFLAG(IS_CHROMEOS)
  // Do not omit the page title for System Web Apps (such as Terminal, Files, or
  // Settings), as ChromeOS window management and Tast tests rely on the active
  // page/tab title being present in the window title.
  if (system_app()) {
    return l10n_util::GetStringFUTF16(IDS_WEB_APP_WITH_APP_TITLE, app_name,
                                      raw_title);
  }
#endif  // BUILDFLAG(IS_CHROMEOS)

  if (!has_tab_strip() &&
      provider_->ui_manager().GetNumWindowsForApp(app_id()) == 1) {
    return app_name;
  }

  return l10n_util::GetStringFUTF16(IDS_WEB_APP_WITH_APP_TITLE, app_name,
                                    raw_title);
}

std::u16string WebAppBrowserController::GetAppShortName() const {
  return base::UTF8ToUTF16(registrar().GetAppShortName(app_id()));
}

std::u16string WebAppBrowserController::GetFormattedUrlOrigin() const {
  if (registrar().GetScopeExtensions(app_id()).empty()) {
    return FormatUrlOrigin(GetAppStartUrl());
  }

  CHECK(browser() != nullptr && browser()->tab_strip_model() != nullptr);
  content::WebContents* contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  if (contents == nullptr) {
    return FormatUrlOrigin(GetAppStartUrl());
  }
  GURL last_committed_url = contents->GetLastCommittedURL();
  if (last_committed_url.is_empty()) {
    return FormatUrlOrigin(GetAppStartUrl());
  }
  return FormatUrlOrigin(last_committed_url);
}

bool WebAppBrowserController::CanUserUninstall() const {
  return registrar().CanUserUninstallWebApp(app_id());
}

bool WebAppBrowserController::IsPreinstalledOnly() const {
  return registrar().IsPreinstalledOnly(app_id());
}

void WebAppBrowserController::Uninstall(
    webapps::WebappUninstallSource webapp_uninstall_source) {
  provider_->ui_manager().PresentUserUninstallDialog(
      app_id(), webapp_uninstall_source, BrowserWindow::FromBrowser(browser()),
      base::DoNothing());
}

bool WebAppBrowserController::IsInstalled() const {
  // TODO(crbug.com/379136842): This is likely too 'permissive' of a check, and
  // different more restrictive filter should likely be used instead.
  return registrar().AppMatches(app_id(),
                                WebAppFilter::IsAppSurfaceableToUser());
}

bool WebAppBrowserController::IsFirstLaunchAfterInstall() const {
  return !provider_->scheduler().HasPendingLaunch(app_id()) &&
         !registrar().GetAppLastLaunchTime(app_id()).has_value();
}

void WebAppBrowserController::SetIconLoadCallbackForTesting(
    base::OnceClosure callback) {
  IconLoadCallbackForTesting() = std::move(callback);
}

void WebAppBrowserController::SetManifestUpdateAppliedCallbackForTesting(
    base::OnceClosure callback) {
  ManifestUpdateAppliedCallbackForTesting() = std::move(callback);
}

void WebAppBrowserController::OnTabInserted(content::WebContents* contents) {
  AppBrowserController::OnTabInserted(contents);

  WebAppTabHelper* tab_helper = WebAppTabHelper::FromWebContents(contents);
  tab_helper->SetIsInAppWindow(app_id());

  if (!did_notify_first_tab_) {
    did_notify_first_tab_ = true;
    tab_helper->NotifyIsFirstWebContentsInAppWindow(
        base::PassKey<WebAppBrowserController>());
  }

  RecordTabInsertedMetrics();
}

void WebAppBrowserController::OnTabRemoved(content::WebContents* contents) {
  AppBrowserController::OnTabRemoved(contents);
  WebAppTabHelper::FromWebContents(contents)->SetIsInAppWindow(
      /*window_app_id=*/std::nullopt);
}

const WebAppRegistrar& WebAppBrowserController::registrar() const {
  return provider_->registrar_unsafe();
}

const WebAppInstallManager& WebAppBrowserController::install_manager() const {
  return provider_->install_manager();
}

void WebAppBrowserController::LoadAppIcon(bool allow_placeholder_icon) const {
  apps::AppServiceProxy* proxy =
      apps::AppServiceProxyFactory::GetForProfile(browser()->GetProfile());
  proxy->LoadIcon(app_id(), apps::IconType::kStandard, kWebAppIconSmall,
                  allow_placeholder_icon,
                  base::BindOnce(&WebAppBrowserController::OnLoadIcon,
                                 weak_ptr_factory_.GetWeakPtr()));
}

void WebAppBrowserController::OnLoadIcon(apps::IconValuePtr icon_value) {
  if (!icon_value || icon_value->icon_type != apps::IconType::kStandard) {
    return;
  }

  app_icon_ = ui::ImageModel::FromImageSkia(icon_value->uncompressed);

  if (icon_value->is_placeholder_icon) {
    LoadAppIcon(false /* allow_placeholder_icon */);
  }

  if (auto* contents = web_contents()) {
    contents->NotifyNavigationStateChanged(content::INVALIDATE_TYPE_TAB);
  }
  if (IconLoadCallbackForTesting()) {
    std::move(IconLoadCallbackForTesting()).Run();
  }
}

void WebAppBrowserController::OnReadIcon(bool large,
                                         IconPurpose purpose,
                                         SkBitmap bitmap) {
  // We request only IconPurpose::ANY icons.
  CHECK_EQ(purpose, IconPurpose::ANY, base::NotFatalUntil::M162);

  if (bitmap.empty()) {
    DLOG(ERROR) << "Failed to read icon for web app";
    return;
  }

  (large ? large_app_icon_ : app_icon_) =
      ui::ImageModel::FromImageSkia(gfx::ImageSkia::CreateFrom1xBitmap(bitmap));
  if (auto* contents = web_contents()) {
    contents->NotifyNavigationStateChanged(content::INVALIDATE_TYPE_TAB);
  }
  if (!large && IconLoadCallbackForTesting()) {
    std::move(IconLoadCallbackForTesting()).Run();
  }
}

void WebAppBrowserController::PerformDigitalAssetLinkVerification(
    BrowserWindowInterface* browser) {
#if BUILDFLAG(IS_CHROMEOS)
  asset_link_handler_ = std::make_unique<
      content_relationship_verification::DigitalAssetLinksHandler>(
      browser->GetProfile()->GetURLLoaderFactory());
  is_verified_ = std::nullopt;

  ash::ApkWebAppService* apk_web_app_service =
      ash::ApkWebAppService::Get(browser->GetProfile());
  if (!apk_web_app_service || !apk_web_app_service->IsWebOnlyTwa(app_id())) {
    return;
  }

  const std::optional<std::string> package_name =
      apk_web_app_service->GetPackageNameForWebApp(app_id());
  const std::optional<std::string> fingerprint =
      apk_web_app_service->GetCertificateSha256Fingerprint(app_id());

  // Any web-only TWA should have an associated package name and fingerprint.
  CHECK(package_name.has_value(), base::NotFatalUntil::M162);
  CHECK(fingerprint.has_value(), base::NotFatalUntil::M162);

  CheckDigitalAssetLinkRelationshipForAndroidApp(*package_name, *fingerprint);
#endif
}

void WebAppBrowserController::OnMetadataObtainedTriggerUpdateDialog(
    base::TimeTicks start_time,
    std::optional<WebAppIdentityUpdate> identity_update) const {
  if (!identity_update) {
    return;
  }

  web_app::ShowWebAppReviewUpdateDialog(
      app_id(), *identity_update, browser(), start_time,
      base::BindOnce(&WebAppBrowserController::OnUpdateDialogResult,
                     weak_ptr_factory_.GetWeakPtr()));
}

void WebAppBrowserController::OnMetadataObtainedTriggerMigrationDialog(
    base::TimeTicks start_time,
    std::optional<WebAppIdentityUpdate> identity_update) const {
  if (!identity_update) {
    return;
  }

  web_app::ShowWebAppReviewUpdateDialog(
      app_id(), *identity_update, browser(), start_time,
      base::BindOnce(&WebAppBrowserController::OnMigrationDialogResult,
                     weak_ptr_factory_.GetWeakPtr(), start_time,
                     *identity_update));
}

void WebAppBrowserController::OnUpdateDialogResult(
    WebAppIdentityUpdateResult result) const {
  CHECK(!browser()->GetProfile()->IsOffTheRecord());
  base::UmaHistogramEnumeration("WebApp.PredictableUpdateDialog.Result",
                                result);
  auto* web_app_provider =
      WebAppProvider::GetForWebApps(browser()->GetProfile());
  CHECK(web_app_provider);

  switch (result) {
    case WebAppIdentityUpdateResult::kAccept: {
      auto profile_keep_alive = ScopedProfileKeepAlive::TryAcquire(
          browser()->GetProfile(), ProfileKeepAliveOrigin::kWebAppUpdate);
      if (!profile_keep_alive) {
        // Profile is scheduled for destruction, abort.
        return;
      }
      auto keep_alive = std::make_unique<ScopedKeepAlive>(
          KeepAliveOrigin::APP_MANIFEST_UPDATE,
          KeepAliveRestartOption::DISABLED);
      web_app_provider->scheduler().ScheduleApplyPendingManifestUpdate(
          app_id(), std::move(keep_alive), std::move(profile_keep_alive),
          base::DoNothing());
      return;
    }
    case WebAppIdentityUpdateResult::kIgnore:
      web_app_provider->scheduler().MarkAppPendingUpdateAsIgnored(
          app_id(), base::DoNothing());
      return;
    case WebAppIdentityUpdateResult::kUninstallApp:
      web_app_provider->ui_manager().PresentUserUninstallDialog(
          app_id(), webapps::WebappUninstallSource::kAppMenu,
          BrowserWindow::FromBrowser(browser()), base::DoNothing());
      return;
    case WebAppIdentityUpdateResult::kCloseApp:
      // kCloseApp is only used for migration dialogs.
      NOTREACHED();
    case WebAppIdentityUpdateResult::kAppUninstalledDuringDialog:
    case WebAppIdentityUpdateResult::kUnexpectedError:
      return;
  }
  NOTREACHED();
}

void WebAppBrowserController::OnMigrationDialogResult(
    base::TimeTicks start_time,
    const WebAppIdentityUpdate& identity_update,
    WebAppIdentityUpdateResult result) const {
  CHECK(!browser()->GetProfile()->IsOffTheRecord());

  if (identity_update.is_forced_migration) {
    base::UmaHistogramEnumeration(
        "WebApp.UpdateDialog.MigrateForced.UserAction", result);
  } else {
    base::UmaHistogramEnumeration(
        "WebApp.UpdateDialog.MigrateSuggested.UserAction", result);
  }

  auto* web_app_provider =
      WebAppProvider::GetForWebApps(browser()->GetProfile());
  CHECK(web_app_provider);

  switch (result) {
    case WebAppIdentityUpdateResult::kAccept: {
      auto profile_keep_alive = ScopedProfileKeepAlive::TryAcquire(
          browser()->GetProfile(), ProfileKeepAliveOrigin::kWebAppUpdate);
      if (!profile_keep_alive) {
        // Profile is scheduled for destruction, abort.
        return;
      }
      auto keep_alive = std::make_unique<ScopedKeepAlive>(
          KeepAliveOrigin::APP_MANIFEST_UPDATE,
          KeepAliveRestartOption::DISABLED);

      if (auto pending_migration_info =
              registrar().GetAppById(app_id())->pending_migration_info()) {
        std::optional<webapps::ManifestId> manifest_id =
            pending_migration_info->manifest_id();
        webapps::AppId destination_app_id = GenerateAppIdFromManifestId(
            *manifest_id);

        const MigrationBehavior migration_behavior =
            identity_update.is_forced_migration ? MigrationBehavior::kForce
                                                : MigrationBehavior::kSuggest;

        web_app_provider->scheduler().ApplyManifestMigration(
            app_id(), destination_app_id, migration_behavior,
            std::move(keep_alive), std::move(profile_keep_alive),
            base::DoNothing());
      }
      return;
    }
    case WebAppIdentityUpdateResult::kUninstallApp: {
      UninstallCompleteCallback complete_callback =
          identity_update.is_forced_migration
              ? base::BindOnce(
                    [](base::WeakPtr<WebAppBrowserController> controller,
                       base::TimeTicks start_time,
                       const WebAppIdentityUpdate& identity_update,
                       webapps::UninstallResultCode code) {
                      if (controller &&
                          code == webapps::UninstallResultCode::kCancelled) {
                        controller->OnMetadataObtainedTriggerMigrationDialog(
                            start_time, identity_update);
                      }
                    },
                    weak_ptr_factory_.GetWeakPtr(), start_time, identity_update)
              : base::DoNothing();
      web_app_provider->ui_manager().PresentUserUninstallDialog(
          app_id(), webapps::WebappUninstallSource::kAppMenu,
          BrowserWindow::FromBrowser(browser()), std::move(complete_callback));
      return;
    }
    case WebAppIdentityUpdateResult::kCloseApp:
      chrome::CloseWindow(browser());
      return;
    case WebAppIdentityUpdateResult::kIgnore:
    case WebAppIdentityUpdateResult::kAppUninstalledDuringDialog:
    case WebAppIdentityUpdateResult::kUnexpectedError:
      return;
  }
  NOTREACHED();
}

std::optional<SkColor>
WebAppBrowserController::GetResolvedManifestBackgroundColor() const {
  if (ui::NativeTheme::GetInstanceForNativeUi()->preferred_color_scheme() ==
      ui::NativeTheme::PreferredColorScheme::kDark) {
    if (std::optional<SkColor> dark_mode_color =
            registrar().GetAppDarkModeBackgroundColor(app_id())) {
      return dark_mode_color;
    }
  }
  return registrar().GetAppBackgroundColor(app_id());
}

void WebAppBrowserController::RecordTabInsertedMetrics() {
#if BUILDFLAG(IS_CHROMEOS)
  if (system_app_) {
    return;
  }
#endif  // BUILDFLAG(IS_CHROMEOS)
  if (!has_tab_strip()) {
    return;
  }

  const TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  // Exclude all pinned tabs when the window has a pinned home tab. This handles
  // momentarily having two pinned tabs while
  // `ReparentWebContentsIntoBrowserImpl` replaces an existing home tab. While
  // the web app tab menu has no pin command, any tab pinned by an extension
  // (e.g., via `chrome.tabs.update`) will also be excluded.
  const int pinned_tabs =
      has_pinned_home_tab_ ? tab_strip_model->IndexOfFirstNonPinnedTab() : 0;
  const int non_home_tabs = tab_strip_model->count() - pinned_tabs;
  CHECK_GE(non_home_tabs, 0);
  // Exclusive upper bound for the max non-home tabs histograms, giving exact
  // unit buckets for 0..50 and an overflow bucket for 51+.
  static constexpr int kMaxNonHomeTabsExclusiveMax = 51;
  const int capped_non_home_tabs =
      std::min(non_home_tabs, kMaxNonHomeTabsExclusiveMax);
  // Step through every newly reached threshold (starting at 0 for the window
  // itself, including home-tab-only windows) rather than logging only the new
  // count so batch insertions (e.g., moving multiple tabs at once) still
  // preserve the cumulative invariant that bucket k counts all windows reaching
  // at least k non-home tabs.
  const std::string_view histogram_name =
      has_pinned_home_tab_ ? "WebApp.TabbedWindow.MaxNonHomeTabs.HasHomeTab"
                           : "WebApp.TabbedWindow.MaxNonHomeTabs.NoHomeTab";
  while (max_non_home_tabs_reached_ < capped_non_home_tabs) {
    ++max_non_home_tabs_reached_;
    base::UmaHistogramExactLinear(histogram_name, max_non_home_tabs_reached_,
                                  kMaxNonHomeTabsExclusiveMax);
  }
}

}  // namespace web_app
