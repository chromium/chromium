// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/startup/web_app_startup_utils.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_is_test.h"
#include "base/command_line.h"
#include "base/containers/fixed_flat_map.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/metrics/histogram_functions.h"
#include "base/no_destructor.h"
#include "base/strings/string_util.h"
#include "build/build_config.h"
#include "chrome/browser/apps/app_service/app_service_proxy.h"
#include "chrome/browser/apps/app_service/app_service_proxy_factory.h"
#include "chrome/browser/apps/app_service/launch_utils.h"
#include "chrome/browser/lifetime/termination_notification.h"
#include "chrome/browser/profiles/keep_alive/profile_keep_alive_types.h"
#include "chrome/browser/profiles/keep_alive/scoped_profile_keep_alive.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/startup/infobar_utils.h"
#include "chrome/browser/ui/startup/startup_browser_creator.h"
#include "chrome/browser/ui/startup/startup_browser_creator_impl.h"
#include "chrome/browser/ui/startup/startup_types.h"
#include "chrome/browser/ui/web_applications/web_app_dialogs.h"
#include "chrome/browser/web_applications/os_integration/os_integration_manager.h"
#include "chrome/browser/web_applications/os_integration/web_app_file_handler_manager.h"
#include "chrome/browser/web_applications/proto/web_app_install_state.pb.h"
#include "chrome/browser/web_applications/web_app.h"
#include "chrome/browser/web_applications/web_app_command_scheduler.h"
#include "chrome/browser/web_applications/web_app_constants.h"
#include "chrome/browser/web_applications/web_app_filter.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/browser/web_applications/web_app_registrar.h"
#include "chrome/browser/web_applications/web_app_registry_update.h"
#include "chrome/browser/web_applications/web_app_ui_manager.h"
#include "chrome/browser/web_applications/web_app_utils.h"
#include "chrome/common/chrome_switches.h"
#include "components/keep_alive_registry/keep_alive_registry.h"
#include "components/keep_alive_registry/keep_alive_types.h"
#include "components/keep_alive_registry/scoped_keep_alive.h"
#include "components/services/app_service/public/cpp/app_launch_params.h"
#include "components/webapps/common/web_app_id.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "url/gurl.h"

namespace web_app::startup {

namespace {

base::OnceClosure& GetStartupDoneCallback() {
  static base::NoDestructor<base::OnceClosure> instance;
  return *instance;
}

base::OnceClosure& GetBrowserShutdownCompleteCallback() {
  static base::NoDestructor<base::OnceClosure> instance;
  return *instance;
}

bool CanStartWebAppLaunch() {
  // Ensure keep alive registry is available and is not shutting down before
  // attempting a web apps launch.
  KeepAliveRegistry* keep_alive_registry = KeepAliveRegistry::GetInstance();
  return keep_alive_registry && !keep_alive_registry->IsShuttingDown();
}

// Returns the installed web app that should handle --app=`url`, if any. Only
// apps that open in a dedicated window and are already integrated with the OS
// are considered, so that launching never adds OS integration on its own.
std::optional<webapps::AppId> FindWebAppForAppUrl(
    const WebAppRegistrar& registrar,
    const GURL& url) {
  std::optional<webapps::AppId> app_id = registrar.FindBestAppWithUrlInScope(
      url, WebAppFilter::OpensInDedicatedWindow());
  if (!app_id || registrar.GetInstallState(*app_id) !=
                     proto::INSTALLED_WITH_OS_INTEGRATION) {
    return std::nullopt;
  }
  return app_id;
}

// Encapsulates web app startup logic. This object keeps itself alive via ref
// counting, attaching a reference to each callback in its control flow. It will
// be destroyed after a window is created or it has been determined that no
// window should be created.
class StartupWebAppCreator
    : public base::RefCountedThreadSafe<StartupWebAppCreator> {
 public:
  // Factory to create a `StartupWebAppCreator` to handle the given command
  // line. Will return false if this launch will not be handled as a web app
  // launch, or true if it will.
  static bool MaybeHandleWebAppLaunch(
      const base::CommandLine& command_line,
      const base::FilePath& cur_dir,
      Profile* profile,
      chrome::startup::IsFirstRun is_first_run) {
    std::string app_id = command_line.GetSwitchValueASCII(switches::kAppId);
    // There must be a kAppId switch arg in the command line to launch.
    if (app_id.empty()) {
      return false;
    }

    if (!CanStartWebAppLaunch()) {
      return false;
    }

    scoped_refptr<StartupWebAppCreator> web_app_startup = base::AdoptRef(
        new StartupWebAppCreator(command_line, cur_dir, profile, is_first_run,
                                 std::move(app_id), /*app_url=*/GURL(),
                                 /*url_fallback=*/base::NullCallback()));
    // Even though the launch commands can be scheduled before the provider is
    // started, there is logic filtering out incorrect file & protocol launches
    // that happens without locks first, and that has to wait until the database
    // is loaded.
    WebAppProvider::GetForWebApps(profile)->on_registry_ready().Post(
        FROM_HERE,
        base::BindOnce(&StartupWebAppCreator::Start, web_app_startup));
    return true;
  }

  // Factory to create a `StartupWebAppCreator` to handle --app=`url`. See
  // `web_app::startup::HandleWebAppLaunchByUrl()`.
  static void HandleWebAppLaunchByUrl(
      const base::CommandLine& command_line,
      const base::FilePath& cur_dir,
      Profile* profile,
      chrome::startup::IsFirstRun is_first_run,
      const GURL& url,
      base::OnceCallback<void(Profile*)> fallback) {
    CHECK(url.is_valid());
    WebAppProvider* provider = WebAppProvider::GetForWebApps(profile);
    // When the registry is already loaded and no app matches, run `fallback`
    // synchronously.
    if (!CanStartWebAppLaunch() || !provider ||
        (provider->on_registry_ready().is_signaled() &&
         !FindWebAppForAppUrl(provider->registrar_unsafe(), url))) {
      std::move(fallback).Run(profile);
      return;
    }

    scoped_refptr<StartupWebAppCreator> web_app_startup =
        base::AdoptRef(new StartupWebAppCreator(
            command_line, cur_dir, profile, is_first_run,
            /*app_id=*/webapps::AppId(), url, std::move(fallback)));
    provider->on_registry_ready().Post(
        FROM_HERE,
        base::BindOnce(&StartupWebAppCreator::Start, web_app_startup));
  }

  REQUIRE_ADOPTION_FOR_REFCOUNTED_TYPE();

 private:
  friend class base::RefCountedThreadSafe<StartupWebAppCreator>;

  enum class LaunchResult {
    kHandled,
    kNotHandled,
  };

  StartupWebAppCreator(const base::CommandLine& command_line,
                       const base::FilePath& cur_dir,
                       Profile* profile,
                       chrome::startup::IsFirstRun is_first_run,
                       webapps::AppId app_id,
                       GURL app_url,
                       base::OnceCallback<void(Profile*)> url_fallback)
      : command_line_(command_line),
        cur_dir_(cur_dir),
        profile_(profile),
        is_first_run_(is_first_run),
        app_id_(std::move(app_id)),
        app_url_(std::move(app_url)),
        url_fallback_(std::move(url_fallback)),
        provider_(WebAppProvider::GetForWebApps(profile_)),
        profile_keep_alive_(std::make_unique<ScopedProfileKeepAlive>(
            profile,
            ProfileKeepAliveOrigin::kWebAppPermissionDialogWindow)),
        keep_alive_(std::make_unique<ScopedKeepAlive>(
            KeepAliveOrigin::WEB_APP_INTENT_PICKER,
            KeepAliveRestartOption::DISABLED)),
        subscription_(browser_shutdown::AddAppTerminatingCallback(
            base::BindOnce(&StartupWebAppCreator::OnBrowserShutdown,
                           base::Unretained(this)))) {
    CHECK(provider_);
  }

  ~StartupWebAppCreator() {
    auto startup_done = std::move(GetStartupDoneCallback());
    if (startup_done) {
      std::move(startup_done).Run();
    }
  }

  void Start() {
    if (app_url_.is_valid()) {
      LaunchAppByUrl();
      return;
    }

    if (MaybeLaunchProtocolHandler() == LaunchResult::kHandled) {
      return;
    }

    CHECK(protocol_url_.is_empty(), base::NotFatalUntil::M162);

    if (MaybeLaunchFileHandler() == LaunchResult::kHandled) {
      return;
    }

    CHECK(file_launch_infos_.empty(), base::NotFatalUntil::M162);

    open_mode_ = OpenMode::kInWindowByAppId;

    // Fall back to a normal app launch. This opens an empty browser window if
    // the app_id is invalid.
    LaunchApp();
  }

  void LaunchApp() {
    if (file_launch_infos_.empty()) {
      std::optional<GURL> protocol;
      if (!protocol_url_.is_empty()) {
        protocol = std::move(protocol_url_);
      }
      provider_->scheduler().LaunchAppFromCommandLine(
          app_id_, command_line_, cur_dir_, protocol,
          /*file_launch_url=*/std::nullopt, /*launch_files=*/{},
          base::BindOnce(&StartupWebAppCreator::OnAppLaunched,
                         base::WrapRefCounted(this)));
      return;
    }

    for (const auto& [url, paths] : file_launch_infos_) {
      provider_->scheduler().LaunchAppFromCommandLine(
          app_id_, command_line_, cur_dir_,
          /*protocol_handler_launch_url=*/std::nullopt,
          /*file_launch_url=*/url, /*launch_files=*/paths,
          base::BindOnce(&StartupWebAppCreator::OnAppLaunched,
                         base::WrapRefCounted(this)));
    }
  }

  // Handles --app=`app_url_`: opens `app_url_` in a new window of the installed
  // web app whose scope contains it, or runs `url_fallback_` if there is no
  // such app.
  void LaunchAppByUrl() {
    CHECK(provider_->on_registry_ready().is_signaled());
    std::optional<webapps::AppId> app_id =
        FindWebAppForAppUrl(provider_->registrar_unsafe(), app_url_);
    if (!app_id) {
      std::move(url_fallback_).Run(profile_);
      return;
    }

    app_id_ = std::move(*app_id);
    open_mode_ = OpenMode::kInWindowByUrl;
    apps::AppLaunchParams params =
        WebAppUiManager::CreateAppLaunchParamsWithoutWindowConfig(
            app_id_, command_line_, cur_dir_,
            /*protocol_handler_launch_url=*/std::nullopt,
            /*file_launch_url=*/std::nullopt, /*launch_files=*/{});
    params.container = apps::LaunchContainer::kLaunchContainerWindow;
    // Open a new window rather than reusing an existing one, like --app=<url>
    // did before it supported installed web apps. Apps with prevent-close
    // enabled still reuse their only window.
    params.disposition = ui::mojom::WindowOpenDisposition::kNewWindow;
    params.override_url = app_url_;
    provider_->scheduler().LaunchAppWithCustomParams(
        std::move(params), base::BindOnce(&StartupWebAppCreator::OnAppLaunched,
                                          base::WrapRefCounted(this)));
  }

  // Determines if the launch is a protocol handler launch. If so, takes
  // responsibility for the rest of the launch process.
  LaunchResult MaybeLaunchProtocolHandler() {
    GURL protocol_url;
    base::CommandLine::StringVector args = command_line_.GetArgs();

    CHECK(provider_->on_registry_ready().is_signaled());
    WebAppRegistrar& registrar = provider_->registrar_unsafe();
    for (const auto& arg : args) {
#if BUILDFLAG(IS_WIN)
      GURL potential_protocol(base::AsStringPiece16(arg));
#else
      GURL potential_protocol(arg);
#endif  // BUILDFLAG(IS_WIN)
      if (potential_protocol.is_valid() &&
          registrar.IsRegisteredLaunchProtocol(
              app_id_, potential_protocol.GetScheme())) {
        protocol_url = std::move(potential_protocol);
        break;
      }
    }

    if (protocol_url.is_empty()) {
      return LaunchResult::kNotHandled;
    }

    // Check if the user has already disallowed this app to launch the protocol.
    if (registrar.IsDisallowedLaunchProtocol(app_id_,
                                             protocol_url.GetScheme())) {
      // If disallowed, return `kHandled` to signal that the launch is spoken
      // for, but do not launch a browser or app window. `this` will be deleted.
      return LaunchResult::kHandled;
    }

    protocol_url_ = std::move(protocol_url);

    // `this` will stay alive until `launch_callback` is executed or destroyed.
    auto launch_callback =
        base::BindOnce(&StartupWebAppCreator::OnUserDecisionDialogCompleted,
                       base::WrapRefCounted(this));

    // Check if we have permission to launch the app directly.
    if (registrar.IsAllowedLaunchProtocol(app_id_, protocol_url_.GetScheme())) {
      std::move(launch_callback)
          .Run(/*allowed=*/true, /*remember_user_choice=*/false);
    } else {
      ShowWebAppProtocolLaunchDialog(protocol_url_, profile_, app_id_,
                                     std::move(launch_callback));
    }
    return LaunchResult::kHandled;
  }

  // Determines if the launch is a file handler launch. If so, takes
  // responsibility for the rest of the launch process.
  LaunchResult MaybeLaunchFileHandler() {
    std::vector<base::FilePath> launch_files =
        apps::GetLaunchFilesFromCommandLine(command_line_);
    if (launch_files.empty()) {
      return LaunchResult::kNotHandled;
    }

    file_launch_infos_ = provider_->os_integration_manager()
                             .file_handler_manager()
                             .GetMatchingFileHandlerUrls(app_id_, launch_files);
    if (file_launch_infos_.empty()) {
      return LaunchResult::kNotHandled;
    }

    const WebApp* web_app = provider_->registrar_unsafe().GetAppById(app_id_);
    CHECK(web_app, base::NotFatalUntil::M162);

    // `this` will stay alive until `launch_callback` is executed or destroyed.
    auto launch_callback =
        base::BindOnce(&StartupWebAppCreator::OnUserDecisionDialogCompleted,
                       base::WrapRefCounted(this));

    switch (web_app->file_handler_approval_state()) {
      case ApiApprovalState::kRequiresPrompt:
        ShowWebAppFileLaunchDialog(launch_files, profile_, app_id_,
                                   std::move(launch_callback));
        break;
      case ApiApprovalState::kAllowed:
        std::move(launch_callback)
            .Run(/*allowed=*/true, /*remember_user_choice=*/false);
        break;
      case ApiApprovalState::kDisallowed:
        // The disallowed case should have been handled by
        // `GetMatchingFileHandlerURL()`.
        NOTREACHED();
    }
    return LaunchResult::kHandled;
  }

  void OnPersistUserChoiceCompleted(bool allowed) {
    if (allowed) {
      LaunchApp();
    }
    // `this` will be deleted.
  }

  void OnUserDecisionDialogCompleted(bool allowed, bool remember_user_choice) {
    // `this` will stay alive until `persist_callback` is executed or destroyed.
    auto persist_callback =
        base::BindOnce(&StartupWebAppCreator::OnPersistUserChoiceCompleted,
                       base::WrapRefCounted(this), allowed);

    if (remember_user_choice) {
      if (!protocol_url_.is_empty()) {
        ApiApprovalState approval_state = allowed
                                              ? ApiApprovalState::kAllowed
                                              : ApiApprovalState::kDisallowed;
        provider_->scheduler().UpdateProtocolHandlerUserApproval(
            app_id_, protocol_url_.GetScheme(), approval_state,
            std::move(persist_callback));
      } else {
        CHECK(!file_launch_infos_.empty(), base::NotFatalUntil::M162);
        provider_->scheduler().PersistFileHandlersUserChoice(
            app_id_, allowed, std::move(persist_callback));
      }
    } else {
      std::move(persist_callback).Run();
    }
  }

  void OnAppLaunched(base::WeakPtr<BrowserWindowInterface> browser,
                     base::WeakPtr<content::WebContents> web_contents,
                     apps::LaunchContainer container) {
    // The finalization step should only occur for the first app launch.
    if (app_window_has_been_launched_) {
      return;
    }

    FinalizeWebAppLaunch(open_mode_, command_line_, is_first_run_,
                         browser.get(), container);
    app_window_has_been_launched_ = true;
  }

  void OnBrowserShutdown() {
    profile_keep_alive_.reset();
    keep_alive_.reset();

    auto browser_shutdown_complete =
        std::move(GetBrowserShutdownCompleteCallback());
    if (browser_shutdown_complete) {
      CHECK_IS_TEST();
      std::move(browser_shutdown_complete).Run();
    }
  }

  // Command line for this launch.
  const base::CommandLine command_line_;
  const base::FilePath cur_dir_;
  const raw_ptr<Profile> profile_;
  chrome::startup::IsFirstRun is_first_run_;

  // The app id for this launch, corresponding to --app-id on the command line,
  // or the app found for `app_url_`.
  webapps::AppId app_id_;

  // If valid, this launch is for --app=`app_url_`. `url_fallback_` runs if no
  // installed app handles `app_url_`.
  const GURL app_url_;
  base::OnceCallback<void(Profile*)> url_fallback_;

  raw_ptr<WebAppProvider> provider_;

  // This object keeps the profile and browser process alive while determining
  // whether to launch a window.
  std::unique_ptr<ScopedProfileKeepAlive> profile_keep_alive_;
  std::unique_ptr<ScopedKeepAlive> keep_alive_;

  // Registration for AddAppTerminatingCallback().
  base::CallbackListSubscription subscription_;

  std::optional<OpenMode> open_mode_;

  // At most one of the following members should be non-empty.
  // If non-empty, this launch will be treated as a protocol handler launch.
  GURL protocol_url_;

  // If non-empty, this launch will be treated as a file handler launch.
  WebAppFileHandlerManager::LaunchInfos file_launch_infos_;

  // True after at least one app window has been launched.
  bool app_window_has_been_launched_ = false;
};

}  // namespace

bool MaybeHandleWebAppLaunch(const base::CommandLine& command_line,
                             const base::FilePath& cur_dir,
                             Profile* profile,
                             chrome::startup::IsFirstRun is_first_run) {
  return StartupWebAppCreator::MaybeHandleWebAppLaunch(command_line, cur_dir,
                                                       profile, is_first_run);
}

void HandleWebAppLaunchByUrl(const base::CommandLine& command_line,
                             const base::FilePath& cur_dir,
                             Profile* profile,
                             chrome::startup::IsFirstRun is_first_run,
                             const GURL& url,
                             base::OnceCallback<void(Profile*)> fallback) {
  StartupWebAppCreator::HandleWebAppLaunchByUrl(
      command_line, cur_dir, profile, is_first_run, url, std::move(fallback));
}

void FinalizeWebAppLaunch(std::optional<OpenMode> app_open_mode,
                          const base::CommandLine& command_line,
                          chrome::startup::IsFirstRun is_first_run,
                          BrowserWindowInterface* browser,
                          apps::LaunchContainer container) {
  if (!browser) {
    return;
  }

  OpenMode mode = OpenMode::kUnknown;

  switch (container) {
    case apps::LaunchContainer::kLaunchContainerWindow:
      // TODO(crbug.com/591308043): CHECK-exclusion: Convert to a CHECK once we
      // are confident it won't be triggered.
      DCHECK(browser->GetType() == BrowserWindowInterface::TYPE_APP);
      mode = app_open_mode.value_or(OpenMode::kInWindowOther);
      break;
    case apps::LaunchContainer::kLaunchContainerTab:
      CHECK(browser->GetType() != BrowserWindowInterface::TYPE_APP,
            base::NotFatalUntil::M162);
      mode = OpenMode::kInTab;
      break;
    case apps::LaunchContainer::kLaunchContainerPanelDeprecated:
      NOTREACHED();
    case apps::LaunchContainer::kLaunchContainerNone:
      CHECK(browser->GetType() != BrowserWindowInterface::TYPE_APP,
            base::NotFatalUntil::M162);
      break;
  }

  // Log in a histogram the different ways web apps are opened. See
  // OpenMode enum for the values of the buckets.
  base::UmaHistogramEnumeration("WebApp.OpenMode", mode);

  AddInfoBarsIfNecessary(
      browser, browser->GetProfile(), command_line, is_first_run,
      /*is_web_app=*/true, HasPendingUncleanExit(browser->GetProfile()),
      StartupBrowserCreator::WasRestarted());

  StartupBrowserCreatorImpl::MaybeToggleFullscreen(browser);
}

void SetStartupDoneCallbackForTesting(base::OnceClosure callback) {
  GetStartupDoneCallback() = std::move(callback);
}

void SetBrowserShutdownCompleteCallbackForTesting(base::OnceClosure callback) {
  CHECK_IS_TEST();
  GetBrowserShutdownCompleteCallback() = std::move(callback);
}

}  // namespace web_app::startup
