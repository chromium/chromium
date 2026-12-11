// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/note_taking/note_taking_helper.h"

#include <stddef.h>

#include <algorithm>
#include <atomic>
#include <iterator>
#include <map>
#include <ostream>
#include <utility>

#include "apps/launcher.h"
#include "ash/constants/ash_pref_names.h"
#include "ash/constants/ash_switches.h"
#include "ash/constants/web_app_id_constants.h"
#include "ash/public/cpp/stylus_utils.h"
#include "base/check.h"
#include "base/check_deref.h"
#include "base/command_line.h"
#include "base/debug/dump_without_crashing.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/memory/scoped_refptr.h"
#include "base/metrics/histogram_base.h"
#include "base/metrics/histogram_macros.h"
#include "base/strings/string_split.h"
#include "chrome/browser/apps/app_service/launch_utils.h"
#include "chrome/browser/ash/arc/arc_util.h"
#include "chrome/browser/ash/arc/session/arc_session_manager.h"
#include "chrome/browser/ash/note_taking/note_taking_controller_client.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chromeos/ash/components/browser_context_helper/browser_context_helper.h"
#include "chromeos/ash/experiences/arc/intent_helper/arc_intent_helper_bridge.h"
#include "chromeos/ash/experiences/arc/metrics/arc_metrics_constants.h"
#include "chromeos/ash/experiences/arc/metrics/arc_metrics_service.h"
#include "chromeos/ash/experiences/arc/mojom/file_system.mojom.h"
#include "chromeos/ash/experiences/arc/mojom/intent_common.mojom.h"
#include "chromeos/ash/experiences/arc/mojom/intent_helper.mojom.h"
#include "chromeos/ash/experiences/arc/session/arc_bridge_service.h"
#include "chromeos/ash/experiences/arc/session/arc_service_manager.h"
#include "chromeos/ash/experiences/arc/session/connection_holder.h"
#include "components/account_id/account_id.h"
#include "components/prefs/pref_service.h"
#include "components/services/app_service/public/cpp/app_launch_util.h"
#include "components/services/app_service/public/cpp/app_registry_cache.h"
#include "components/services/app_service/public/cpp/app_service.h"
#include "components/services/app_service/public/cpp/app_service_registry.h"
#include "components/services/app_service/public/cpp/app_types.h"
#include "components/services/app_service/public/cpp/app_update.h"
#include "components/services/app_service/public/cpp/intent.h"
#include "components/services/app_service/public/cpp/intent_filter.h"
#include "components/services/app_service/public/cpp/intent_util.h"
#include "components/services/app_service/public/cpp/types_util.h"
#include "components/user_manager/user.h"
#include "components/user_manager/user_type.h"
#include "content/public/browser/browser_thread.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/common/api/app_runtime.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_set.h"
#include "mojo/public/cpp/bindings/struct_ptr.h"
#include "ui/display/display.h"
#include "ui/display/util/display_util.h"
#include "ui/events/event_constants.h"
#include "url/gurl.h"

namespace ash {
namespace {

namespace app_runtime = ::extensions::api::app_runtime;

// Pointer to singleton instance.
NoteTakingHelper* g_helper = nullptr;

// Allowed note-taking app IDs. These will be treated as note-taking apps
// regardless of the app metadata, and will be shown in this order at the top of
// the list of note-taking apps.
const char* const kDefaultAllowedAppIds[] = {
    ash::kCursiveAppId,
    NoteTakingHelper::kDevKeepExtensionId,
    NoteTakingHelper::kProdKeepExtensionId,
    NoteTakingHelper::kNoteTakingWebAppIdTest,
};

// Types of App Service apps that support note taking.
// TODO (crbug.com/40228788): Add Android here.
const apps::AppType kNoteTakingAppTypes[] = {apps::AppType::kWeb,
                                             apps::AppType::kChromeApp};

// Returns whether `app_id` looks like it's probably an Android package name
// rather than a Chrome extension ID or web app ID.
bool LooksLikeAndroidPackageName(const std::string& app_id) {
  // Android package names are required to contain at least one period (see
  // validateName() in PackageParser.java), while Chrome extension IDs and web
  // app IDs contain only characters in [a-p].
  return app_id.contains('.');
}

bool IsInstalledApp(const std::string& app_id, apps::AppRegistryCache& cache) {
  bool result = false;
  cache.ForOneApp(app_id, [&result](const apps::AppUpdate& update) {
    if (apps_util::IsInstalled(update.Readiness())) {
      result = true;
    }
  });
  return result;
}

bool IsInstalledWebApp(const std::string& app_id,
                       apps::AppRegistryCache& cache) {
  bool result = false;
  cache.ForOneApp(app_id, [&result](const apps::AppUpdate& update) {
    if (apps_util::IsInstalled(update.Readiness()) &&
        update.AppType() == apps::AppType::kWeb) {
      result = true;
    }
  });
  return result;
}

// Creates a new Mojo IntentInfo struct for launching an Android note-taking app
// with an optional ClipData URI.
arc::mojom::IntentInfoPtr CreateIntentInfo(const GURL& clip_data_uri) {
  arc::mojom::IntentInfoPtr intent = arc::mojom::IntentInfo::New();
  intent->action = NoteTakingHelper::kIntentAction;
  if (!clip_data_uri.is_empty())
    intent->clip_data_uri = clip_data_uri.spec();
  return intent;
}

// Returns the name of the installed app with the given `app_id` for `user`.
std::string GetAppName(const user_manager::User& user,
                       apps::AppRegistryCache& cache,
                       const std::string& app_id) {
  CHECK(!app_id.empty(), base::NotFatalUntil::M160);
  std::string name;
  cache.ForOneApp(app_id, [&name](const apps::AppUpdate& update) {
    if (apps_util::IsInstalled(update.Readiness()))
      name = update.Name();
  });

  if (!name.empty())
    return name;

  // TODO(crbug.com/40758396): Remove once Chrome Apps are gone.
  const extensions::Extension* chrome_app =
      extensions::ExtensionRegistry::Get(
          &CHECK_DEREF(
              BrowserContextHelper::Get()->GetBrowserContextByUser(&user)))
          ->enabled_extensions()
          .GetByID(app_id);
  DCHECK(chrome_app) << "app_id must be a valid app";
  name = chrome_app->name();

  DCHECK(!name.empty()) << "app_id must be a valid app";
  return name;
}

bool IsNoteTakingIntentFilter(const apps::IntentFilterPtr& filter) {
  for (const auto& condition : filter->conditions) {
    if (condition->condition_type != apps::ConditionType::kAction)
      continue;

    for (const auto& condition_value : condition->condition_values) {
      if (condition_value->value == apps_util::kIntentActionCreateNote)
        return true;
    }
  }
  return false;
}

bool HasNoteTakingIntentFilter(
    const std::vector<apps::IntentFilterPtr>& filters) {
  for (const apps::IntentFilterPtr& filter : filters) {
    if (IsNoteTakingIntentFilter(filter))
      return true;
  }
  return false;
}

NoteTakingHelper::LaunchResult LaunchWebAppInternal(
    const std::string& app_id,
    apps::AppService& app_service) {
  // IsInstalledWebApp must be called before trying to launch.
  CHECK(IsInstalledWebApp(app_id, app_service.AppRegistryCache()),
        base::NotFatalUntil::M160);

  bool has_note_taking_intent_filter = false;
  app_service.AppRegistryCache().ForOneApp(
      app_id, [&has_note_taking_intent_filter](const apps::AppUpdate& update) {
        if (HasNoteTakingIntentFilter(update.IntentFilters()))
          has_note_taking_intent_filter = true;
      });

  // Apps in 'kDefaultAllowedAppIds' might not have a note-taking intent filter.
  // They can just launch without the intent.
  if (has_note_taking_intent_filter) {
    app_service.LaunchAppWithIntent(
        app_id, ui::EF_NONE, apps_util::CreateCreateNoteIntent(),
        apps::LaunchSource::kFromShelf, nullptr, base::DoNothing());
  } else {
    app_service.Launch(app_id, ui::EF_NONE, apps::LaunchSource::kFromShelf);
  }

  return NoteTakingHelper::LaunchResult::WEB_APP_SUCCESS;
}

}  // namespace

const char NoteTakingHelper::kIntentAction[] =
    "org.chromium.arc.intent.action.CREATE_NOTE";
// ID of a Keep Chrome App used for dev and testing.
const char NoteTakingHelper::kDevKeepExtensionId[] =
    "ogfjaccbdfhecploibfbhighmebiffla";
const char NoteTakingHelper::kProdKeepExtensionId[] =
    "hmjkmjkepdijhoojdojkdfohbdgmmhki";
// ID of a test web app (https://yielding-large-chef.glitch.me/).
const char NoteTakingHelper::kNoteTakingWebAppIdTest[] =
    "clikhfibhokkkabhcgdhcccofienkkhj";
const char NoteTakingHelper::kPreferredLaunchResultHistogramName[] =
    "Apps.NoteTakingApp.PreferredLaunchResult";
const char NoteTakingHelper::kDefaultLaunchResultHistogramName[] =
    "Apps.NoteTakingApp.DefaultLaunchResult";

// static
void NoteTakingHelper::Initialize() {
  CHECK(!g_helper, base::NotFatalUntil::M160);
  g_helper = new NoteTakingHelper();
}

// static
void NoteTakingHelper::Shutdown() {
  CHECK(g_helper, base::NotFatalUntil::M160);
  delete g_helper;
  g_helper = nullptr;
}

// static
NoteTakingHelper* NoteTakingHelper::Get() {
  CHECK(g_helper, base::NotFatalUntil::M160);
  return g_helper;
}

void NoteTakingHelper::AddObserver(Observer* observer) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M160);
  CHECK(observer, base::NotFatalUntil::M160);
  observers_.AddObserver(observer);
}

void NoteTakingHelper::RemoveObserver(Observer* observer) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M160);
  CHECK(observer, base::NotFatalUntil::M160);
  observers_.RemoveObserver(observer);
}

std::vector<NoteTakingAppInfo> NoteTakingHelper::GetAvailableApps(
    const user_manager::User& user) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M160);
  std::vector<NoteTakingAppInfo> infos;

  apps::AppRegistryCache& cache =
      CHECK_DEREF(apps::AppServiceRegistry::Get()->Find(user.GetAccountId()))
          .AppRegistryCache();
  std::vector<std::string> app_ids = GetNoteTakingAppIds(cache);
  for (const auto& app_id : app_ids) {
    infos.push_back(NoteTakingAppInfo{GetAppName(user, cache, app_id), app_id,
                                      /*preferred=*/false});
  }

  // For Guest sessions, the off-the-record Profile is returned.
  const Profile& profile = CHECK_DEREF(Profile::FromBrowserContext(
      BrowserContextHelper::Get()->GetBrowserContextByUser(&user)));
  if (arc::IsArcAllowedForProfile(&profile)) {
    infos.insert(infos.end(), android_apps_.begin(), android_apps_.end());
  }

  // Determine which app, if any, is selected as the preferred note taking app.
  const std::string pref_app_id = CHECK_DEREF(user.GetProfilePrefs())
                                      .GetString(ash::prefs::kNoteTakingAppId);
  for (auto& info : infos) {
    if (info.app_id == pref_app_id) {
      info.preferred = true;
      break;
    }
  }

  return infos;
}

std::string NoteTakingHelper::GetPreferredAppId(
    const user_manager::User& user) {
  std::string app_id = CHECK_DEREF(user.GetProfilePrefs())
                           .GetString(ash::prefs::kNoteTakingAppId);
  if (IsInstalledApp(app_id, CHECK_DEREF(apps::AppServiceRegistry::Get()->Find(
                                             user.GetAccountId()))
                                 .AppRegistryCache())) {
    return app_id;
  }
  return std::string();
}

void NoteTakingHelper::SetPreferredApp(user_manager::User& user,
                                       const std::string& app_id) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M160);
  PrefService& prefs = CHECK_DEREF(user.GetProfilePrefs());

  if (app_id == prefs.GetString(ash::prefs::kNoteTakingAppId)) {
    return;
  }

  prefs.SetString(ash::prefs::kNoteTakingAppId, app_id);

  for (Observer& observer : observers_) {
    observer.OnPreferredNoteTakingAppUpdated(user.GetAccountId());
  }
}

bool NoteTakingHelper::IsAppAvailable(const user_manager::User& user) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M160);
  return stylus_utils::HasStylusInput() && !GetAvailableApps(user).empty();
}

void NoteTakingHelper::LaunchAppForNewNote(const user_manager::User& user) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M160);

  LaunchResult result = LaunchResult::NO_APP_SPECIFIED;
  std::string app_id = CHECK_DEREF(user.GetProfilePrefs())
                           .GetString(ash::prefs::kNoteTakingAppId);
  if (!app_id.empty())
    result = LaunchAppInternal(user, app_id);
  UMA_HISTOGRAM_ENUMERATION(kPreferredLaunchResultHistogramName,
                            static_cast<int>(result),
                            static_cast<int>(LaunchResult::MAX));
  if (result == LaunchResult::CHROME_SUCCESS ||
      result == LaunchResult::WEB_APP_SUCCESS ||
      result == LaunchResult::ANDROID_SUCCESS) {
    return;
  }

  // If the user hasn't chosen an app or we were unable to launch the one that
  // they've chosen, just launch the first one we see.
  result = LaunchResult::NO_APPS_AVAILABLE;
  std::vector<NoteTakingAppInfo> infos = GetAvailableApps(user);
  if (infos.empty()) {
    LOG(WARNING) << "Unable to launch note-taking app; none available";
  } else {
    result = LaunchAppInternal(user, infos[0].app_id);
  }
  UMA_HISTOGRAM_ENUMERATION(kDefaultLaunchResultHistogramName,
                            static_cast<int>(result),
                            static_cast<int>(LaunchResult::MAX));
}

void NoteTakingHelper::OnIntentFiltersUpdated(
    const std::optional<std::string>& package_name) {
  if (play_store_enabled_)
    UpdateAndroidApps();
}

void NoteTakingHelper::OnArcPlayStoreEnabledChanged(bool enabled) {
  play_store_enabled_ = enabled;
  if (!enabled) {
    android_apps_.clear();
    android_apps_received_ = false;
  }
  for (Observer& observer : observers_)
    observer.OnAvailableNoteTakingAppsUpdated();
}

void NoteTakingHelper::OnProfileAdded(Profile* profile) {
  // OnProfileAdded() is called for all Profiles, including the ones not tied
  // to a user (e.g. the sign-in Profile and the lock screen Profile), which
  // do not have AppService. For Guest sessions, AppService is tied to the OTR
  // Profile, which may not be created yet at this moment, so it is not
  // observed.
  if (const user_manager::User* user =
          BrowserContextHelper::Get()->GetUserByBrowserContext(profile);
      user && user->GetType() != user_manager::UserType::kGuest) {
    auto& cache =
        CHECK_DEREF(apps::AppServiceRegistry::Get()->Find(user->GetAccountId()))
            .AppRegistryCache();
    if (app_registry_observations_.IsObservingSource(&cache)) {
      base::debug::DumpWithoutCrashing();
    } else {
      app_registry_observations_.AddObservation(&cache);
    }
  }

  if (!play_store_enabled_ && arc::IsArcPlayStoreEnabledForProfile(profile)) {
    play_store_enabled_ = true;
    for (Observer& observer : observers_)
      observer.OnAvailableNoteTakingAppsUpdated();
  }

  auto* bridge = arc::ArcIntentHelperBridge::GetForBrowserContext(profile);
  if (bridge) {
    if (arc_intent_helper_observations_.IsObservingSource(bridge)) {
      base::debug::DumpWithoutCrashing();
    } else {
      arc_intent_helper_observations_.AddObservation(bridge);
    }
  }
}

void NoteTakingHelper::OnProfileManagerDestroying() {
  profile_manager_observation_.Reset();
}

NoteTakingHelper::NoteTakingHelper()
    : launch_chrome_app_callback_(
          base::BindRepeating(&apps::LaunchPlatformAppWithAction)),
      note_taking_controller_client_(
          std::make_unique<NoteTakingControllerClient>(this)) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M160);

  const std::string switch_value =
      base::CommandLine::ForCurrentProcess()->GetSwitchValueASCII(
          switches::kNoteTakingAppIds);
  if (!switch_value.empty()) {
    force_allowed_app_ids_ = base::SplitString(
        switch_value, ",", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
  }
  force_allowed_app_ids_.insert(force_allowed_app_ids_.end(),
                                std::begin(kDefaultAllowedAppIds),
                                std::end(kDefaultAllowedAppIds));

  // Track profiles so we can observe their app registries.
  profile_manager_observation_.Observe(g_browser_process->profile_manager());
  play_store_enabled_ = false;

  // Watch for changes of Google Play Store enabled state.
  auto* session_manager = arc::ArcSessionManager::Get();
  session_manager->AddObserver(this);
}

NoteTakingHelper::~NoteTakingHelper() {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M160);
  // ArcSessionManagerTest shuts down ARC before NoteTakingHelper.
  if (arc::ArcSessionManager::Get())
    arc::ArcSessionManager::Get()->RemoveObserver(this);
}

std::vector<std::string> NoteTakingHelper::GetNoteTakingAppIds(
    apps::AppRegistryCache& cache) const {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M160);

  std::vector<std::string> app_ids;
  for (const auto& id : force_allowed_app_ids_) {
    cache.ForOneApp(id, [&app_ids](const apps::AppUpdate& update) {
      if (!apps_util::IsInstalled(update.Readiness()))
        return;
      if (!std::ranges::contains(kNoteTakingAppTypes, update.AppType())) {
        return;
      }
      CHECK(!std::ranges::contains(app_ids, update.AppId()),
            base::NotFatalUntil::M160);
      app_ids.push_back(update.AppId());
    });
  }

  cache.ForEachApp([&app_ids](const apps::AppUpdate& update) {
    if (!apps_util::IsInstalled(update.Readiness()))
      return;
    if (std::ranges::contains(app_ids, update.AppId())) {
      return;
    }
    if (!std::ranges::contains(kNoteTakingAppTypes, update.AppType())) {
      return;
    }
    if (HasNoteTakingIntentFilter(update.IntentFilters())) {
      app_ids.push_back(update.AppId());
    }
  });

  return app_ids;
}

void NoteTakingHelper::UpdateAndroidApps() {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M160);
  auto* helper = ARC_GET_INSTANCE_FOR_METHOD(
      arc::ArcServiceManager::Get()->arc_bridge_service()->intent_helper(),
      RequestIntentHandlerList);
  if (!helper)
    return;
  helper->RequestIntentHandlerList(
      CreateIntentInfo(GURL()),
      base::BindOnce(&NoteTakingHelper::OnGotAndroidApps,
                     weak_ptr_factory_.GetWeakPtr()));
}

arc::mojom::ActivityNamePtr AppIdToActivityName(const std::string& id) {
  auto name = arc::mojom::ActivityName::New();

  const size_t separator = id.find('/');
  if (separator == std::string::npos) {
    name->package_name = id;
    name->activity_name = std::string();
  } else {
    name->package_name = id.substr(0, separator);
    name->activity_name = id.substr(separator + 1);
  }
  return name;
}

void NoteTakingHelper::OnGotAndroidApps(
    std::vector<arc::mojom::IntentHandlerInfoPtr> handlers) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M160);
  if (!play_store_enabled_)
    return;

  android_apps_.clear();
  android_apps_.reserve(handlers.size());
  for (const auto& it : handlers) {
    android_apps_.emplace_back(
        NoteTakingAppInfo{it->name, it->package_name, false});
  }
  android_apps_received_ = true;

  for (Observer& observer : observers_)
    observer.OnAvailableNoteTakingAppsUpdated();
}

arc::mojom::OpenUrlsRequestPtr CreateArcNoteRequest(const std::string& app_id) {
  auto request = arc::mojom::OpenUrlsRequest::New();
  request->action_type = arc::mojom::ActionType::CREATE_NOTE;
  request->activity_name = AppIdToActivityName(app_id);
  return request;
}

NoteTakingHelper::LaunchResult NoteTakingHelper::LaunchAppInternal(
    const user_manager::User& user,
    const std::string& app_id) {
  // Android app.
  if (LooksLikeAndroidPackageName(app_id)) {
    // For Guest sessions, the off-the-record Profile is returned.
    Profile& profile = CHECK_DEREF(Profile::FromBrowserContext(
        BrowserContextHelper::Get()->GetBrowserContextByUser(&user)));
    // Android app.
    if (!arc::IsArcAllowedForProfile(&profile)) {
      LOG(WARNING) << "Can't launch Android app " << app_id << " for profile";
      return LaunchResult::ANDROID_NOT_SUPPORTED_BY_PROFILE;
    }
    auto* helper = ARC_GET_INSTANCE_FOR_METHOD(
        arc::ArcServiceManager::Get()->arc_bridge_service()->intent_helper(),
        HandleIntent);
    if (!helper)
      return LaunchResult::ANDROID_NOT_RUNNING;

    // Only set the package name: leaving the activity name unset enables the
    // app to rename its activities.
    arc::mojom::ActivityNamePtr activity = arc::mojom::ActivityName::New();
    activity->package_name = app_id;

    auto request = CreateArcNoteRequest(app_id);
    arc::mojom::FileSystemInstance* arc_file_system =
        ARC_GET_INSTANCE_FOR_METHOD(
            arc::ArcServiceManager::Get()->arc_bridge_service()->file_system(),
            OpenUrlsWithPermissionAndWindowInfo);
    if (!arc_file_system)
      return LaunchResult::ANDROID_NOT_RUNNING;

    if (!display::HasInternalDisplay()) {
      LOG(WARNING) << "Cannot find an internal display!";
      return LaunchResult::NO_INTERNAL_DISPLAY_FOUND;
    }
    apps::WindowInfoPtr window_info = std::make_unique<apps::WindowInfo>(
        display::Display::InternalDisplayId());
    arc_file_system->OpenUrlsWithPermissionAndWindowInfo(
        std::move(request), apps::MakeArcWindowInfo(std::move(window_info)),
        base::DoNothing());

    arc::ArcMetricsService::RecordArcUserInteraction(
        &profile, arc::UserInteractionType::APP_STARTED_FROM_STYLUS_TOOLS);

    return LaunchResult::ANDROID_SUCCESS;
  }

  // Web app.
  if (apps::AppService& app_service = CHECK_DEREF(
          apps::AppServiceRegistry::Get()->Find(user.GetAccountId()));
      IsInstalledWebApp(app_id, app_service.AppRegistryCache())) {
    return LaunchWebAppInternal(app_id, app_service);
  }

  // Chrome app.
  content::BrowserContext& browser_context =
      CHECK_DEREF(BrowserContextHelper::Get()->GetBrowserContextByUser(&user));
  const extensions::ExtensionRegistry* extension_registry =
      extensions::ExtensionRegistry::Get(&browser_context);
  const extensions::Extension* app =
      extension_registry->enabled_extensions().GetByID(app_id);
  if (!app) {
    LOG(WARNING) << "Failed to find note-taking app " << app_id;
    return LaunchResult::CHROME_APP_MISSING;
  }
  launch_chrome_app_callback_.Run(&browser_context, app);
  return LaunchResult::CHROME_SUCCESS;
}

void NoteTakingHelper::OnAppUpdate(const apps::AppUpdate& update) {
  if (!std::ranges::contains(kNoteTakingAppTypes, update.AppType())) {
    return;
  }
  // App was added, removed, enabled, or disabled.
  if (!update.ReadinessChanged())
    return;
  if (!std::ranges::contains(force_allowed_app_ids_, update.AppId()) &&
      !HasNoteTakingIntentFilter(update.IntentFilters())) {
    return;
  }

  // Ok to send false positive notifications to observers.
  for (Observer& observer : observers_)
    observer.OnAvailableNoteTakingAppsUpdated();
}

void NoteTakingHelper::OnAppRegistryCacheWillBeDestroyed(
    apps::AppRegistryCache* cache) {
  app_registry_observations_.RemoveObservation(cache);
}

}  // namespace ash
