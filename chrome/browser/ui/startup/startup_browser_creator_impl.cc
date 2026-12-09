// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/startup/startup_browser_creator_impl.h"

#include <algorithm>
#include <memory>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/check.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/not_fatal_until.h"
#include "base/time/time.h"
#include "base/version.h"
#include "build/build_config.h"
#include "chrome/browser/apps/platform_apps/install_chrome_app.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/custom_handlers/protocol_handler_registry_factory.h"
#include "chrome/browser/defaults.h"
#include "chrome/browser/headless/headless_command_processor.h"
#include "chrome/browser/lifetime/application_lifetime_desktop.h"
#include "chrome/browser/prefs/session_startup_pref.h"
#include "chrome/browser/profiles/keep_alive/profile_keep_alive_types.h"
#include "chrome/browser/profiles/keep_alive/scoped_profile_keep_alive.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_io_data.h"
#include "chrome/browser/sessions/session_restore.h"
#include "chrome/browser/sessions/session_service.h"
#include "chrome/browser/sessions/session_service_factory.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/startup/infobar_utils.h"
#include "chrome/browser/ui/startup/startup_browser_creator.h"
#include "chrome/browser/ui/startup/startup_infobar_observer.h"
#include "chrome/browser/ui/startup/startup_tab.h"
#include "chrome/browser/ui/startup/startup_tab_provider.h"
#include "chrome/browser/ui/startup/startup_types.h"
#include "chrome/browser/ui/tabs/shared_tab_group_version_upgrade_modal.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/toasts/api/toast_id.h"
#include "chrome/browser/ui/toasts/toast_controller.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/waap/window_creation.h"
#include "chrome/browser/ui/webui/whats_new/whats_new_util.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/chrome_version.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "components/custom_handlers/protocol_handler_registry.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/common/content_switches.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(IS_LINUX)
#include "base/nix/xdg_util.h"
#include "ui/display/screen.h"
#endif

#if BUILDFLAG(IS_MAC)
#include "base/mac/mac_util.h"
#include "chrome/browser/app_controller_mac.h"
#endif  // BUILDFLAG(IS_MAC)

#if BUILDFLAG(ENABLE_RLZ)
#include "components/google/core/common/google_util.h"
#include "components/rlz/rlz_tracker.h"  // nogncheck
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_switches.h"
#include "components/app_restore/full_restore_utils.h"
#endif

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#include "chrome/browser/search_integrity/search_integrity.h"
#include "chrome/browser/search_integrity/search_integrity_factory.h"
#include "chrome/browser/ui/webui/whats_new/whats_new_fetcher.h"
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

namespace {

// Utility functions ----------------------------------------------------------

bool IsShuttingDown(Profile& profile) {
  return GetBrowserWindowCreationStatusForProfile(profile) ==
         BrowserWindowInterface::CreationStatus::kErrorShuttingDown;
}

// On ChromeOS Ash check the previous apps launching history info to decide
// whether restore apps.
//
// In other platforms, restore apps only when the browser is automatically
// restarted.
bool ShouldRestoreApps(bool is_post_restart, Profile* profile) {
#if BUILDFLAG(IS_CHROMEOS)
  // In ChromeOS, restore apps only when there are apps launched before reboot.
  return full_restore::HasAppTypeBrowser(profile->GetPath());
#else
  return is_post_restart;
#endif
}

void UrlsToTabs(const std::vector<GURL>& urls, StartupTabs* tabs) {
  for (const GURL& url : urls) {
    tabs->emplace_back(url);
  }
}

// Appends the contents of |from| to the end of |to|.
void AppendTabs(const StartupTabs& from, StartupTabs* to) {
  to->insert(to->end(), from.begin(), from.end());
}

// Prepends the contents of |from| to the beginning of |to|.
void PrependTabs(const StartupTabs& from, StartupTabs* to) {
  to->insert(to->begin(), from.begin(), from.end());
}

BrowserWindowInterface* GetExistingBrowserForOpenBehavior(
    Profile* profile,
    chrome::startup::IsProcessStartup process_startup) {
  // Only a tabbed browser can take the tabs: for any other type (e.g. an app
  // window), OpenTabsInBrowser() creates a new window. So fall back to the most
  // recently active tabbed browser, on any workspace, rather than to the most
  // recently active browser of any type. This also covers platforms where the
  // current workspace is unknown, such as Linux on Wayland.
  BrowserWindowInterface* workspace_browser = nullptr;
  ProfileBrowserCollection::GetForProfile(profile)->ForEach(
      [&](BrowserWindowInterface* window) {
        if (window->GetType() != BrowserWindowInterface::Type::TYPE_NORMAL ||
            window->IsDeleteScheduled()) {
          return true;
        }
        workspace_browser = window;
        return false;
      },
      BrowserCollection::Order::kActivation);

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)
  // On Windows and ChromeOS we specifically want to select the last active
  // window on the current workspace if possible, see crbug.com/497494119.
  ProfileBrowserCollection::GetForProfile(profile)->ForEach(
      [&](BrowserWindowInterface* window) {
        if (window->GetType() != BrowserWindowInterface::Type::TYPE_NORMAL) {
          return true;
        }

        BrowserWindow* const browser_window =
            BrowserWindow::FromBrowser(window);
        if (!browser_window) {
          return true;
        }

        if (browser_window->IsOnCurrentWorkspace()) {
          workspace_browser = window;
          return false;
        }
        return true;
      },
      BrowserCollection::Order::kActivation);
#endif

#if BUILDFLAG(IS_LINUX)
  const bool match_original_profiles =
      process_startup == chrome::startup::IsProcessStartup::kYes;
  display::Screen* const screen = display::Screen::Get();
  const std::string current_workspace =
      screen ? screen->GetCurrentWorkspace() : std::string();

  if (!current_workspace.empty()) {
    GlobalBrowserCollection::GetInstance()->ForEach(
        [&](BrowserWindowInterface* window) {
          Profile* const candidate_profile = window->GetProfile();
          if (match_original_profiles) {
            if (candidate_profile->GetOriginalProfile() !=
                profile->GetOriginalProfile()) {
              return true;
            }
          } else if (candidate_profile != profile) {
            return true;
          }

          if (window->GetType() != BrowserWindowInterface::Type::TYPE_NORMAL) {
            return true;
          }

          BrowserWindow* const browser_window =
              BrowserWindow::FromBrowser(window);
          if (!browser_window) {
            return true;
          }

          if (browser_window->IsVisibleOnAllWorkspaces() ||
              browser_window->GetWorkspace() == current_workspace) {
            workspace_browser = window;
            return false;
          }
          return true;
        },
        BrowserCollection::Order::kActivation);
  }
#endif  // BUILDFLAG(IS_LINUX)

  return workspace_browser;
}

}  // namespace

StartupBrowserCreatorImpl::StartupBrowserCreatorImpl(
    const base::FilePath& cur_dir,
    const base::CommandLine& command_line,
    chrome::startup::IsFirstRun is_first_run)
    : cur_dir_(cur_dir),
      command_line_(command_line),
      profile_(nullptr),
      browser_creator_(nullptr),
      is_first_run_(is_first_run) {}

StartupBrowserCreatorImpl::StartupBrowserCreatorImpl(
    const base::FilePath& cur_dir,
    const base::CommandLine& command_line,
    StartupBrowserCreator* browser_creator,
    chrome::startup::IsFirstRun is_first_run)
    : cur_dir_(cur_dir),
      command_line_(command_line),
      browser_creator_(browser_creator),
      is_first_run_(is_first_run) {}

StartupBrowserCreatorImpl::~StartupBrowserCreatorImpl() = default;

// static
void StartupBrowserCreatorImpl::MaybeToggleFullscreen(
    BrowserWindowInterface* browser) {
  // In kiosk mode, we want to always be fullscreen.
  if (IsKioskModeEnabled() || base::CommandLine::ForCurrentProcess()->HasSwitch(
                                  switches::kStartFullscreen)) {
    chrome::ToggleFullscreenMode(browser, /*user_initiated=*/false);
  }
}

void StartupBrowserCreatorImpl::Launch(
    Profile* profile,
    chrome::startup::IsProcessStartup process_startup,
    bool restore_tabbed_browser,
    base::TimeTicks trigger_time) {
  CHECK(profile, base::NotFatalUntil::M162);
  profile_ = profile;
  trigger_time_ = trigger_time;
  if (IsShuttingDown(*profile_)) {
    return;
  }

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  // Check for DSE integrity if flag is enabled.
  if (base::FeatureList::IsEnabled(features::kDseIntegrity)) {
    if (auto* search_integrity_service =
            search_integrity::SearchIntegrityFactory::GetForProfile(profile_)) {
      search_integrity_service->CheckSearchEngines();
    }
  }
#endif

  DetermineURLsAndLaunch(process_startup, restore_tabbed_browser);
  // Synchronous session restore runs a nested UI loop. If shutdown started
  // there, don't apply startup actions to the last active browser.
  if (IsShuttingDown(*profile_)) {
    return;
  }

  // It's possible for there to be no browser window, e.g. if someone
  // specified a non-sensical combination of options
  // ("--kiosk --no_startup_window"); do nothing in that case.
  BrowserWindowInterface* const browser =
      GetLastActiveBrowserWindowInterfaceWithAnyProfile();
  if (!browser) {
    LOG(ERROR) << "No browser window found for startup.";
    return;
  }

  if (command_line_->HasSwitch(switches::kInstallChromeApp)) {
    install_chrome_app::InstallChromeApp(
        command_line_->GetSwitchValueASCII(switches::kInstallChromeApp),
        browser);
  }

  MaybeToggleFullscreen(browser);
}

BrowserWindowInterface* StartupBrowserCreatorImpl::OpenURLsInBrowser(
    BrowserWindowInterface* browser,
    chrome::startup::IsProcessStartup process_startup,
    const std::vector<GURL>& urls) {
  StartupTabs tabs;
  UrlsToTabs(urls, &tabs);
  return OpenTabsInBrowser(browser, process_startup, tabs, TabOverWrite::kNo);
}

BrowserWindowInterface* StartupBrowserCreatorImpl::OpenTabsInBrowser(
    BrowserWindowInterface* browser,
    chrome::startup::IsProcessStartup process_startup,
    const StartupTabs& tabs,
    TabOverWrite is_active_tab_overwrite) {
  // TODO(crbug.com/577331562): CHECK-exclusion: Convert to a CHECK once we are
  // confident it won't be triggered.
  DCHECK(!tabs.empty());

  // If we don't yet have a profile, try to use the one we're given from
  // |browser|. While we may not end up actually using |browser| (since it
  // could be a popup window), we can at least use the profile.
  if (!profile_ && browser) {
    profile_ = browser->GetProfile();
  }
  CHECK(profile_);

#if BUILDFLAG(IS_LINUX)
  // Consume the stored token every time, so a later activation cannot reuse the
  // old or outdated token.
  auto token = base::nix::TakeXdgActivationToken();
  if (auto command_line_token =
          base::nix::GetXdgActivationTokenFromCommandLine(*command_line_)) {
    token = std::move(command_line_token);
  }
  std::string startup_id = std::move(token).value_or("");
#endif

  // Launchers that only need to hand a URL to an already-running browser can
  // ask for the tabs to be added without taking the user's focus. This is a
  // no-op when a window has to be created below, since a brand new window has
  // no state worth preserving.
  const bool open_in_background =
      command_line_->HasSwitch(switches::kOpenInBackground);

  const bool create_new_browser =
      !browser ||
      browser->GetType() != BrowserWindowInterface::Type::TYPE_NORMAL;
  if (create_new_browser) {
    // Startup browsers are not counted as being created by a user_gesture
    // because of historical accident, even though the startup browser was
    // created in response to the user clicking on chrome. There was an
    // incomplete check on whether a user gesture created a window which looked
    // at the state of the MessageLoop.
    BrowserWindowCreateParams params(profile_, false);
    params.creation_source =
        BrowserWindowCreateParams::CreationSource::kStartupCreator;
#if BUILDFLAG(IS_LINUX)
    params.startup_id = startup_id;
#endif
    if (command_line_->HasSwitch(switches::kWindowName)) {
      params.user_title =
          command_line_->GetSwitchValueUTF8(switches::kWindowName);
    }

    browser = waap::CreateBrowserWindowAndRecordCreationSource(
        std::move(params), waap::NewWindowCreationSource::kLaunch,
        trigger_time_);
    if (!browser) {
      return nullptr;
    }
  } else if (IsShuttingDown(*profile_)) {
    return nullptr;
  }

  bool first_tab = true;
  bool process_headless_commands = headless::ShouldProcessHeadlessCommands();
  custom_handlers::ProtocolHandlerRegistry* registry =
      ProtocolHandlerRegistryFactory::GetForBrowserContext(profile_);
  for (auto& tab : tabs) {
    // We skip URLs that we'd have to launch an external protocol handler for.
    // This avoids us getting into an infinite loop asking ourselves to open
    // a URL, should the handler be (incorrectly) configured to be us. Anyone
    // asking us to open such a URL should really ask the handler directly.
    bool handled_by_chrome =
        ProfileIOData::IsHandledURL(tab.url) ||
        (registry && registry->IsHandledProtocol(tab.url.scheme()));
    if (process_startup == chrome::startup::IsProcessStartup::kNo &&
        !handled_by_chrome) {
      continue;
    }

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
    // Start the What's New fetch but don't add the tab at this point. The tab
    // will open as the foreground tab only if the remote content can be
    // retrieved successfully. This prevents needing to automatically close the
    // tab after opening it in the case where What's New does not load.
    if (tab.url == whats_new::GetWebUIStartupURL()) {
      whats_new::StartWhatsNewFetch(browser);
      continue;
    }
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

    // Headless mode is restricted to only one url in the command line, so
    // just grab the first one assuming it's the target.
    if (first_tab && process_headless_commands) {
      std::unique_ptr<ScopedProfileKeepAlive> profile_keepalive;
      if (!profile_->IsOffTheRecord()) {
        profile_keepalive = std::make_unique<ScopedProfileKeepAlive>(
            profile_, ProfileKeepAliveOrigin::kHeadlessCommand);
      }
      headless::ProcessHeadlessCommands(
          profile_, tab.url,
          base::BindOnce(
              [](std::unique_ptr<ScopedProfileKeepAlive> profile_keepalive,
                 headless::HeadlessCommandHandler::Result result) {
#if BUILDFLAG(IS_MAC)
                // On Macs Chrome keeps running after the last browser
                // window is closed which is not expected for headless
                // command execution, so explicitly allow application
                // to terminate after the browser window is closed.
                app_controller_mac::AllowApplicationToTerminate();
#endif
                chrome::CloseAllBrowsersAndQuit();
              },
              std::move(profile_keepalive)));
      continue;
    }
    // Active tab overwrites apply only to one tab per launch, and can only
    // happen if there is already a tab open to replace
    if (first_tab && browser->GetTabStripModel()->count() &&
        (is_active_tab_overwrite == TabOverWrite::kYes)) {
      NavigateParams params(browser, tab.url,
                            ui::PAGE_TRANSITION_AUTO_TOPLEVEL);
      params.disposition = ui::mojom::WindowOpenDisposition::kCurrentTab;
      params.tabstrip_add_types = ADD_NONE;
      first_tab = false;
      Navigate(&params);
      continue;
    }

    int add_types = first_tab ? AddTabTypes::ADD_ACTIVE : AddTabTypes::ADD_NONE;
    add_types |= AddTabTypes::ADD_FORCE_INDEX;
    if (tab.type == StartupTab::Type::kPinned) {
      add_types |= AddTabTypes::ADD_PINNED;
    }

    NavigateParams params(browser, tab.url, ui::PAGE_TRANSITION_AUTO_TOPLEVEL);
    if (tab.is_untrusted_launch) {
      // Force an opaque initiator origin for custom scheme launches triggered
      // externally (e.g., from another browser). This prevents downstream
      // components from treating the navigation as a highly privileged,
      // user-typed omnibox navigation.
      params.initiator_origin = url::Origin();
    }
    // NormalizeDisposition() promotes a background tab back to the foreground
    // when the tab strip is empty, so the first tab of a new window is still
    // activated under kOpenInBackground.
    params.disposition =
        (first_tab && !open_in_background)
            ? ui::mojom::WindowOpenDisposition::kNewForegroundTab
            : ui::mojom::WindowOpenDisposition::kNewBackgroundTab;
    params.tabstrip_add_types = add_types;

#if BUILDFLAG(ENABLE_RLZ)
    if (process_startup == chrome::startup::IsProcessStartup::kYes &&
        google_util::IsGoogleHomePageUrl(tab.url)) {
      params.extra_headers = rlz::RLZTracker::GetAccessPointHttpHeader(
          rlz::RLZTracker::ChromeHomePage());
    }
#endif  // BUILDFLAG(ENABLE_RLZ)

    Navigate(&params);
    first_tab = false;
  }
  if (!browser->GetTabStripModel()->GetActiveWebContents() &&
      !process_headless_commands) {
    // TODO(sky): this is a work around for 110909. Figure out why it's needed.
    if (!browser->GetTabStripModel()->count()) {
      chrome::AddTabAt(browser, GURL(), -1, true);
    } else {
      browser->GetTabStripModel()->ActivateTabAt(0);
    }
  }

#if BUILDFLAG(IS_LINUX)
  if (!create_new_browser && !startup_id.empty()) {
    base::nix::SetActivationToken(startup_id);
  }
#endif
  if (open_in_background && !create_new_browser) {
    // A no-op for an already-visible window, which is the common case here;
    // this only matters for a window that is currently hidden.
    browser->GetWindow()->ShowInactive();
  } else {
    browser->GetWindow()->Show();
  }

  return browser;
}

void StartupBrowserCreatorImpl::DetermineURLsAndLaunch(
    chrome::startup::IsProcessStartup process_startup,
    bool restore_tabbed_browser) {
  const bool is_incognito_or_guest = profile_->IsOffTheRecord();
  bool is_post_crash_launch = HasPendingUncleanExit(profile_);

  // Defer adding info bars until the browser window is ready. The observer
  // will delete itself once the infobars are added.
  // It is safe to store Profile* in the callback as callback will be destroyed
  // upon Profile teardown.
  StartupInfoBarObserver::AddInfoBarsCallback add_infobars_callback =
      base::BindOnce(
          [](const base::CommandLine& startup_command_line,
             chrome::startup::IsFirstRun is_first_run,
             bool is_post_crash_launch, bool was_restarted, Profile* profile,
             BrowserWindowInterface* browser) {
            AddInfoBarsIfNecessary(browser, profile, startup_command_line,
                                   is_first_run, /*is_web_app=*/false,
                                   is_post_crash_launch, was_restarted);
          },
          *command_line_, is_first_run_, is_post_crash_launch,
          StartupBrowserCreator::WasRestarted(), base::Unretained(profile_));

  StartupInfoBarObserver::ObserveProfile(*profile_,
                                         std::move(add_infobars_callback));

  // Presentation of promotional and/or educational tabs may be controlled via
  // administrative policy.
  bool promotions_enabled = true;
  const PrefService::Preference* promotions_enabled_pref = nullptr;
  PrefService* local_state = g_browser_process->local_state();
  if (local_state) {
    promotions_enabled_pref =
        local_state->FindPreference(prefs::kPromotionsEnabled);
  }
  if (promotions_enabled_pref && promotions_enabled_pref->IsManaged()) {
    // Presentation is managed; obey the policy setting.
    promotions_enabled = promotions_enabled_pref->GetValue()->GetBool();
  } else {
    // Presentation is not managed. Infer an intent to disable if any value for
    // the RestoreOnStartup policy is mandatory or recommended.
    promotions_enabled =
        !SessionStartupPref::TypeIsManaged(profile_->GetPrefs()) &&
        !SessionStartupPref::TypeHasRecommendedValue(profile_->GetPrefs());
  }

  const bool whats_new_enabled =
      whats_new::ShouldShowForState(local_state, promotions_enabled);

  auto result = DetermineStartupTabs(
      StartupTabProviderImpl(), process_startup, is_incognito_or_guest,
      is_post_crash_launch, promotions_enabled, whats_new_enabled);
  StartupTabs tabs = std::move(result.tabs);

  // Return immediately if we start an async restore, since the remainder of
  // that process is self-contained.
  if (MaybeAsyncRestore(tabs, process_startup, is_post_crash_launch) ||
      IsShuttingDown(*profile_)) {
    return;
  }
  BrowserOpenBehaviorOptions behavior_options = 0;
  if (process_startup == chrome::startup::IsProcessStartup::kYes) {
    behavior_options |= PROCESS_STARTUP;
  }
  if (is_post_crash_launch) {
    behavior_options |= IS_POST_CRASH_LAUNCH;
  }
  if (command_line_->HasSwitch(switches::kOpenInNewWindow)) {
    behavior_options |= HAS_NEW_WINDOW_SWITCH;
  }
  if (command_line_->HasSwitch(switches::kSameTab)) {
    behavior_options |= HAS_SAME_TAB_SWITCH;
  }
  if (result.launch_result == LaunchResult::kWithGivenUrls) {
    behavior_options |= HAS_CMD_LINE_TABS;
  }

  BrowserOpenBehavior behavior = DetermineBrowserOpenBehavior(
      StartupBrowserCreator::GetSessionStartupPref(*command_line_, profile_),
      behavior_options);

  SessionRestore::BehaviorBitmask restore_options =
      restore_tabbed_browser ? SessionRestore::RESTORE_BROWSER : 0;
  if (behavior == BrowserOpenBehavior::SYNCHRONOUS_RESTORE) {
#if BUILDFLAG(IS_MAC)
    bool was_mac_login_or_resume = base::mac::WasLaunchedAsLoginOrResumeItem();
#else
    bool was_mac_login_or_resume = false;
#endif
#if BUILDFLAG(IS_CHROMEOS)
    bool has_create_browser_switch =
        base::CommandLine::ForCurrentProcess()->HasSwitch(
            ash::switches::kCreateBrowserOnStartupForTests);
#else
    bool has_create_browser_switch = false;
#endif
    restore_options = DetermineSynchronousRestoreOptions(
        browser_defaults::kAlwaysCreateTabbedBrowserOnSessionRestore,
        has_create_browser_switch, was_mac_login_or_resume,
        restore_tabbed_browser);
  }

  BrowserWindowInterface* browser = RestoreOrCreateBrowser(
      tabs, behavior, restore_options, process_startup, is_post_crash_launch);

  tab_groups::MaybeShowSharedTabGroupVersionOutOfDateModal(browser);
  tab_groups::MaybeShowSharedTabGroupVersionUpToDateToast(browser);

  if (base::FeatureList::IsEnabled(features::kNonMilestoneUpdateToast)) {
    std::string_view current_version_string =
        current_chrome_version_string_for_testing_.has_value()
            ? std::string_view(*current_chrome_version_string_for_testing_)
            : CHROME_VERSION_STRING;
    MaybeShowNonMilestoneUpdateToast(browser, current_version_string);
  }
}

StartupBrowserCreatorImpl::DetermineStartupTabsResult::
    DetermineStartupTabsResult(StartupTabs tabs, LaunchResult launch_result)
    : tabs(std::move(tabs)), launch_result(launch_result) {}

StartupBrowserCreatorImpl::DetermineStartupTabsResult::
    DetermineStartupTabsResult(DetermineStartupTabsResult&&) = default;

StartupBrowserCreatorImpl::DetermineStartupTabsResult&
StartupBrowserCreatorImpl::DetermineStartupTabsResult::operator=(
    DetermineStartupTabsResult&&) = default;

StartupBrowserCreatorImpl::DetermineStartupTabsResult::
    ~DetermineStartupTabsResult() = default;

StartupBrowserCreatorImpl::DetermineStartupTabsResult
StartupBrowserCreatorImpl::DetermineStartupTabs(
    const StartupTabProvider& provider,
    chrome::startup::IsProcessStartup process_startup,
    bool is_incognito_or_guest,
    bool is_post_crash_launch,
    bool promotions_enabled,
    bool whats_new_enabled) {
  StartupTabs tabs =
      provider.GetCommandLineTabs(*command_line_, cur_dir_, profile_);
  LaunchResult launch_result =
      tabs.empty() ? LaunchResult::kNormally : LaunchResult::kWithGivenUrls;

  if (whats_new_enabled && (launch_result == LaunchResult::kWithGivenUrls ||
                            is_incognito_or_guest || is_post_crash_launch)) {
    whats_new::LogStartupType(whats_new::StartupType::kIneligible);
  }

  // Only the New Tab Page or command line URLs may be shown in incognito mode.
  // A similar policy exists for crash recovery launches, to prevent getting the
  // user stuck in a crash loop.
  if (is_incognito_or_guest || is_post_crash_launch) {
    if (!tabs.empty()) {
      return {std::move(tabs), launch_result};
    }

    return {StartupTabs({StartupTab(chrome::ChromeUINewTabURLAsGURL())}),
            launch_result};
  }

  // A trigger on a profile may indicate that we should show a tab which
  // offers to reset the user's settings.  When this appears, it is first, and
  // may be shown alongside command-line tabs.
  StartupTabs reset_tabs = provider.GetResetTriggerTabs(profile_);

  // URLs passed on the command line supersede all others, except pinned tabs.
  PrependTabs(reset_tabs, &tabs);

  StartupTabs pinned_tabs = provider.GetPinnedTabs(*command_line_, profile_);

  if (launch_result == LaunchResult::kNormally) {
    // An initial preferences file provided with this distribution may specify
    // tabs to be displayed on first run, overriding all non-command-line tabs,
    // including the profile reset tab.
    StartupTabs distribution_tabs =
        provider.GetDistributionFirstRunTabs(browser_creator_);
    if (!distribution_tabs.empty()) {
      return {std::move(distribution_tabs), launch_result};
    }

    // Whether a first run experience was or will be shown as part of this
    // startup.
    bool has_first_run_experience = false;
    if (promotions_enabled) {
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
      if (is_first_run_ == chrome::startup::IsFirstRun::kYes) {
        // We just showed the first run experience in the Desktop FRE window.
        has_first_run_experience = true;
      }
#endif

      // Potentially add the What's New Page. Note that the What's New page
      // should never be shown in the same session as any first-run onboarding
      // tabs. It also shouldn't be shown with reset tabs that are required to
      // always be the first foreground tab.
      if (!has_first_run_experience && reset_tabs.empty()) {
        StartupTabs new_features_tabs;
        new_features_tabs = provider.GetNewFeaturesTabs(whats_new_enabled);
        AppendTabs(new_features_tabs, &tabs);
      } else if (whats_new_enabled) {
        whats_new::LogStartupType(whats_new::StartupType::kOverridden);
      }
    }

    // If the user has set the preference indicating URLs to show on opening,
    // read and add those.
    StartupTabs prefs_tabs =
        provider.GetPreferencesTabs(*command_line_, profile_);

    bool prefs_tabs_originally_empty = prefs_tabs.empty();

    // Filter out tabs from preferences that are already pinned.
    std::erase_if(prefs_tabs, [&pinned_tabs](const StartupTab& pref_tab) {
      return std::ranges::any_of(pinned_tabs,
                                 [&pref_tab](const StartupTab& pinned_tab) {
                                   return pref_tab.url == pinned_tab.url;
                                 });
    });

    AppendTabs(prefs_tabs, &tabs);

    // Potentially add the New Tab Page.
    // Note that URLs from preferences are explicitly meant to override showing
    // the NTP.
    if (prefs_tabs_originally_empty) {
      AppendTabs(provider.GetNewTabPageTabs(*command_line_, profile_), &tabs);
    }
  }

  // Maybe add any tabs which the user has previously pinned.
  AppendTabs(pinned_tabs, &tabs);

  return {std::move(tabs), launch_result};
}

bool StartupBrowserCreatorImpl::MaybeAsyncRestore(
    const StartupTabs& tabs,
    chrome::startup::IsProcessStartup process_startup,
    bool is_post_crash_launch) {
  // Restore is performed synchronously on startup, and is never performed when
  // launching after crashing.
  if (process_startup == chrome::startup::IsProcessStartup::kYes ||
      is_post_crash_launch) {
    return false;
  }

  // Note: there's no session service in incognito or guest mode.
  SessionService* service =
      SessionServiceFactory::GetForProfileForSessionRestore(profile_);
  if (!service) {
    return false;
  }

  const bool restore_apps =
      ShouldRestoreApps(StartupBrowserCreator::WasRestarted(), profile_);
  return service->RestoreIfNecessary(tabs, restore_apps);
}

BrowserWindowInterface* StartupBrowserCreatorImpl::RestoreOrCreateBrowser(
    const StartupTabs& tabs,
    BrowserOpenBehavior behavior,
    SessionRestore::BehaviorBitmask restore_options,
    chrome::startup::IsProcessStartup process_startup,
    bool is_post_crash_launch) {
  BrowserWindowInterface* browser = nullptr;
  if (behavior == BrowserOpenBehavior::SYNCHRONOUS_RESTORE) {
    // It's worth noting that this codepath is not hit by crash restore
    // because we want to avoid a crash restore loop, so we don't
    // automatically restore after a crash.
    // Crash restores are triggered via session_crashed_bubble_view.cc
    if (ShouldRestoreApps(StartupBrowserCreator::WasRestarted(), profile_)) {
      restore_options |= SessionRestore::RESTORE_APPS;
    }

    BrowserWindowInterface* browser_window = SessionRestore::RestoreSession(
        profile_, nullptr, restore_options, tabs);
    if (browser_window) {
#if BUILDFLAG(IS_LINUX)
      if (process_startup == chrome::startup::IsProcessStartup::kYes) {
        // Session-restored windows leave the launch token for any new window
        // opened for the launch; discard any leftover token so a later
        // activation does not reuse a stale startup token. With a
        // `browser_creator_`, defer this until all startup profiles are
        // launched.
        if (browser_creator_) {
          browser_creator_->discard_activation_token_after_launch_ = true;
        } else {
          std::ignore = base::nix::TakeXdgActivationToken();
        }
      }
#endif
      return browser_window;
    }
  } else if (behavior == BrowserOpenBehavior::USE_EXISTING ||
             behavior ==
                 BrowserOpenBehavior::USE_EXISTING_AND_OVERWRITE_ACTIVE_TAB) {
    browser = GetExistingBrowserForOpenBehavior(profile_, process_startup);
  }

  base::AutoReset<bool> synchronous_launch_resetter(
      &StartupBrowserCreator::in_synchronous_profile_launch_, true);

  // OpenTabsInBrowser requires at least one tab be passed. As a fallback to
  // prevent a crash, use the NTP if |tabs| is empty. This could happen if
  // we expected a session restore to happen but it did not occur/succeed.
  browser = OpenTabsInBrowser(
      browser, process_startup,
      (tabs.empty()
           ? StartupTabs({StartupTab(chrome::ChromeUINewTabURLAsGURL())})
           : tabs),
      (behavior == BrowserOpenBehavior::USE_EXISTING_AND_OVERWRITE_ACTIVE_TAB
           ? (TabOverWrite::kYes)
           : (TabOverWrite::kNo)));

  // Now that a restore is no longer possible, it is safe to clear session
  // cookie/storage, unless this is a crash recovery.
  if (browser && !is_post_crash_launch) {
    profile_->GetDefaultStoragePartition()->DeleteStaleSessionData();
  }

  return browser;
}

// static
StartupBrowserCreatorImpl::BrowserOpenBehavior
StartupBrowserCreatorImpl::DetermineBrowserOpenBehavior(
    const SessionStartupPref& pref,
    BrowserOpenBehaviorOptions options) {
  if (!(options & PROCESS_STARTUP)) {
    // For existing processes, restore would have happened before invoking this
    // function. If Chrome was launched with passed URLs, assume these should
    // be appended to an existing window if possible, unless overridden by a
    // switch.
    if (options & HAS_CMD_LINE_TABS && !(options & HAS_NEW_WINDOW_SWITCH)) {
      // If not a new window and the kSameTab switch is included then the
      // active tab will be overwritten (if one exists).
      if (options & HAS_SAME_TAB_SWITCH) {
        return BrowserOpenBehavior::USE_EXISTING_AND_OVERWRITE_ACTIVE_TAB;
      }

      return BrowserOpenBehavior::USE_EXISTING;
    }

    return BrowserOpenBehavior::NEW;
  }

  if (pref.ShouldRestoreLastSession()) {
    // Don't perform a session restore on a post-crash launch, as this could
    // cause a crash loop.
    if (!(options & IS_POST_CRASH_LAUNCH)) {
      return BrowserOpenBehavior::SYNCHRONOUS_RESTORE;
    }
  }

  return BrowserOpenBehavior::NEW;
}

// static
SessionRestore::BehaviorBitmask
StartupBrowserCreatorImpl::DetermineSynchronousRestoreOptions(
    bool has_create_browser_default,
    bool has_create_browser_switch,
    bool was_mac_login_or_resume,
    bool restore_tabbed_browser) {
  SessionRestore::BehaviorBitmask options = SessionRestore::SYNCHRONOUS;

  if (restore_tabbed_browser) {
    options |= SessionRestore::RESTORE_BROWSER;
  }

  // Suppress the creation of a new window on Mac when restoring with no windows
  // if launching Chrome via a login item or the resume feature in OS 10.7+.
  if (!was_mac_login_or_resume &&
      (has_create_browser_default || has_create_browser_switch)) {
    options |= SessionRestore::ALWAYS_CREATE_TABBED_BROWSER;
  }

  return options;
}

// static
void StartupBrowserCreatorImpl::MaybeShowNonMilestoneUpdateToast(
    BrowserWindowInterface* browser,
    std::string_view current_version_string) {
  if (!browser) {
    return;
  }

  PrefService* local_state = g_browser_process->local_state();
  const std::string& last_version_string =
      local_state->GetString(prefs::kNonMilestoneUpdateToastVersion);

  if (IsNonMilestoneUpdate(last_version_string, current_version_string)) {
    ToastController::From(browser)->MaybeShowToast(
        ToastParams(ToastId::kNonMilestoneUpdate));
  }
  local_state->SetString(prefs::kNonMilestoneUpdateToastVersion,
                         current_version_string);
}

bool StartupBrowserCreatorImpl::IsNonMilestoneUpdate(
    std::string_view last_version_string,
    std::string_view current_version_string) {
  base::Version last_version(last_version_string);
  base::Version current_version(current_version_string);
  if (!last_version.IsValid() || !current_version.IsValid()) {
    return false;
  }
  return last_version.components()[0] == current_version.components()[0] &&
         last_version < current_version;
}

// static
bool StartupBrowserCreatorImpl::IsKioskModeEnabled() {
  return base::CommandLine::ForCurrentProcess()->HasSwitch(
      switches::kKioskMode);
}
