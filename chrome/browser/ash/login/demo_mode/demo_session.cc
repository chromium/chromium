// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/login/demo_mode/demo_session.h"

#include <algorithm>
#include <optional>
#include <string_view>
#include <utility>

#include "ash/constants/ash_features.h"
#include "ash/constants/ash_pref_names.h"
#include "ash/constants/ash_switches.h"
#include "ash/login/resources/grit/ash_login_strings.h"
#include "ash/public/cpp/locale_update_controller.h"
#include "ash/public/cpp/wallpaper/wallpaper_controller.h"
#include "base/barrier_closure.h"
#include "base/check.h"
#include "base/check_deref.h"
#include "base/command_line.h"
#include "base/containers/fixed_flat_map.h"
#include "base/containers/flat_set.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/i18n/language_tag.h"
#include "base/i18n/string_compare.h"
#include "base/i18n/tag_converters.h"
#include "base/json/json_string_value_serializer.h"
#include "base/logging.h"
#include "base/metrics/histogram_macros.h"
#include "base/metrics/user_metrics.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/syslog_logging.h"
#include "base/task/thread_pool.h"
#include "base/timer/timer.h"
#include "base/trace_event/trace_event.h"
#include "chrome/browser/apps/app_service/browser_app_launcher.h"
#include "chrome/browser/apps/app_service/policy_util.h"
#include "chrome/browser/apps/platform_apps/app_load_service.h"
#include "chrome/browser/ash/file_manager/path_util.h"
#include "chrome/browser/ash/login/demo_mode/demo_components.h"
#include "chrome/browser/ash/login/demo_mode/demo_mode_dimensions.h"
#include "chrome/browser/ash/login/demo_mode/demo_mode_window_closer.h"
#include "chrome/browser/ash/login/demo_mode/demo_setup_controller.h"
#include "chrome/browser/ash/policy/core/browser_policy_connector_ash.h"
#include "chrome/browser/ash/system_web_apps/system_web_app_manager.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/ash/system/system_tray_client_impl.h"
#include "chrome/browser/ui/ash/system_web_apps/system_web_app_ui_utils.h"
#include "chromeos/ash/components/browser_context_helper/browser_context_helper.h"
#include "chromeos/ash/components/demo_mode/utils/demo_session_utils.h"
#include "chromeos/ash/components/growth/campaigns_manager.h"
#include "chromeos/ash/components/growth/campaigns_model.h"
#include "chromeos/ash/components/growth/growth_metrics.h"
#include "chromeos/ash/components/system/statistics_provider.h"
#include "chromeos/constants/chromeos_features.h"
#include "components/application_locale_storage/application_locale_storage.h"
#include "components/language/core/browser/pref_names.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "components/services/app_service/public/cpp/app_launch_params.h"
#include "components/services/app_service/public/cpp/app_launch_util.h"
#include "components/services/app_service/public/cpp/app_types.h"
#include "components/session_manager/core/session.h"
#include "components/user_manager/user.h"
#include "components/user_manager/user_manager.h"
#include "components/variations/synthetic_trials.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/network_service_instance.h"
#include "extensions/browser/app_window/app_window.h"
#include "extensions/common/constants.h"
#include "net/base/url_util.h"
#include "services/network/public/cpp/network_connection_tracker.h"
#include "third_party/icu/source/common/unicode/uloc.h"
#include "third_party/icu/source/i18n/unicode/coll.h"
#include "ui/base/l10n/l10n_util.h"

namespace ash {

namespace {

// The splash screen should be removed either when this timeout passes or the
// demo mode launches and enters the full screen, whichever comes first.
inline constexpr base::TimeDelta kRemoveSplashScreenTimeout = base::Seconds(20);

// Global DemoSession instance.
DemoSession* g_demo_session = nullptr;

// Type of demo config forced on for tests.
std::optional<DemoSession::DemoModeConfig> g_force_demo_config;

// Path relative to the path at which offline demo resources are loaded that
// contains sample photos.
inline constexpr char kPhotosPath[] = "media/photos";

// Path relative to the path at which offline demo resources are loaded that
// contains splash screen images.
inline constexpr char kSplashScreensPath[] = "media/splash_screens";

// Demo Mode app base URL. Used for launching the demo mode app (potentially
// with URL param).
inline constexpr char kDemoModeAppUrl[] =
    "chrome-untrusted://demo-mode-app/index.html";

// Demo Mode app customization model URL param key. Used for passing a
// serialized JSON model to demo mode app for customization.
inline constexpr char kDemoModeAppModelParam[] = "model";

// Returns the list of apps normally pinned by Demo Mode policy that shouldn't
// be pinned if the device is offline.
std::vector<std::string> GetIgnorePinPolicyApps() {
  return {
      // Popular third-party game preinstalled in Demo Mode that is
      // online-only, so shouldn't be featured in the shelf when offline.
      "com.pixonic.wwr.chbkdemo",
      // TODO(michaelpg): YouTube is also pinned as a *default* app.
      extension_misc::kYoutubeAppId,
  };
}

// Copies photos into the Downloads directory.
void InstallDemoMedia(const base::FilePath& offline_resources_path,
                      const base::FilePath& dest_path) {
  if (offline_resources_path.empty()) {
    LOG(ERROR) << "Offline resources not loaded - no media available.";
    return;
  }

  base::FilePath src_path = offline_resources_path.Append(kPhotosPath);

  if (!base::CopyDirectory(src_path, dest_path, false /* recursive */)) {
    LOG(ERROR) << "Failed to install demo mode media.";
  }
}

std::string GetSwitchOrDefault(std::string_view switch_string,
                               const std::string& default_value) {
  auto* const command_line = base::CommandLine::ForCurrentProcess();

  if (command_line->HasSwitch(switch_string)) {
    return command_line->GetSwitchValueASCII(switch_string);
  }
  return default_value;
}

// Returns the list of locales (and related info) supported by demo mode.
std::vector<LocaleInfo> GetSupportedLocales(
    const std::string& current_locale_iso_code) {
  const base::flat_set<std::string> kSupportedLocales(
      {"da", "de", "en-GB", "en-US", "es", "fi", "fr", "fr-CA", "it", "ja",
       "nb", "nl", "sv"});

  const std::vector<std::string>& available_locales =
      l10n_util::GetUserFacingUILocaleList();
  std::vector<LocaleInfo> supported_locales;
  for (const std::string& locale : available_locales) {
    if (!kSupportedLocales.contains(locale))
      continue;
    LocaleInfo locale_info;
    locale_info.iso_code = locale;
    locale_info.display_name = l10n_util::GetDisplayNameForLocale(
        locale, current_locale_iso_code, true /* is_for_ui */);
    const std::u16string native_display_name =
        l10n_util::GetDisplayNameForLocale(locale, locale,
                                           true /* is_for_ui */);
    if (locale_info.display_name != native_display_name) {
      locale_info.display_name += u" - " + native_display_name;
    }
    supported_locales.push_back(std::move(locale_info));
  }
  return supported_locales;
}

void RecordDemoModeDimensions(PrefService& local_state) {
  SYSLOG(INFO) << "Demo mode country: " << demo_mode::Country(local_state);
  SYSLOG(INFO) << "Demo mode retailer: "
               << demo_mode::RetailerName(local_state);
  SYSLOG(INFO) << "Demo mode store: " << demo_mode::StoreNumber(local_state);
}

GURL GetDemoDemoAppUrl(const growth::Payload* model) {
  GURL url(kDemoModeAppUrl);

  if (!model || model->empty()) {
    return url;
  }

  std::string payload_string;
  if (!JSONStringValueSerializer(&payload_string).Serialize(*model) ||
      payload_string.empty()) {
    growth::RecordCampaignsManagerError(
        growth::CampaignsManagerError::kSerializingDemoModePayloadFail);
    LOG(ERROR) << "Failed to serialize demo mode payload.";
    return url;
  }

  return net::AppendQueryParameter(url, kDemoModeAppModelParam, payload_string);
}

void LaunchDemoSystemWebApp(const AccountId& account_id,
                            const growth::Payload* model) {
  content::BrowserContext* browser_context =
      BrowserContextHelper::Get()->GetBrowserContextByAccountId(account_id);
  CHECK(browser_context);
  ash::SystemAppLaunchParams params;
  params.url = GetDemoDemoAppUrl(model);
  LaunchSystemWebAppAsync(Profile::FromBrowserContext(browser_context),
                          SystemWebAppType::DEMO_MODE, params);
}

const growth::Payload* GetDemoModeAppPayload() {
  auto* campaigns_manager = growth::CampaignsManager::Get();
  CHECK(campaigns_manager);

  auto* campaign =
      campaigns_manager->GetCampaignBySlot(growth::Slot::kDemoModeApp);
  if (!campaign) {
    // No campaign selected. Return early.
    return nullptr;
  }

  auto* payload = GetPayloadBySlot(campaign, growth::Slot::kDemoModeApp);
  return payload;
}

void TriggerLaunchDemoModeApp(const AccountId& account_id) {
  content::BrowserContext* browser_context =
      BrowserContextHelper::Get()->GetBrowserContextByAccountId(account_id);
  CHECK(browser_context);
  Profile* profile = Profile::FromBrowserContext(browser_context);
  if (auto* swa_manager = SystemWebAppManager::Get(profile)) {
    auto* model = (features::IsGrowthCampaignsInDemoModeEnabled()
                       ? GetDemoModeAppPayload()
                       : nullptr);
    swa_manager->on_apps_synchronized().Post(
        FROM_HERE, base::BindOnce(&LaunchDemoSystemWebApp, account_id, model));
  }
}

// Get country code and full name in current language pair sorted by their
// full name in currently selected language.
std::vector<CountryCodeAndFullNamePair> GetSortedCountryCodeAndNamePairList(
    const std::string& application_locale) {
  std::vector<CountryCodeAndFullNamePair> result;
  const base::i18n::LanguageTag display_locale =
      base::i18n::GetLanguageTagFromString(application_locale)
          .value_or(base::i18n::GetKnownLanguageTag("und"));
  for (const std::string country : demo_mode::kSupportedCountries) {
    result.push_back({country, l10n_util::GetDisplayNameForCountry(
                                   country, display_locale)});
  }
  UErrorCode error_code = U_ZERO_ERROR;
  std::unique_ptr<icu::Collator> collator(
      icu::Collator::createInstance(error_code));
  CHECK(U_SUCCESS(error_code), base::NotFatalUntil::M160);

  std::sort(result.begin(), result.end(),
            [&collator](const CountryCodeAndFullNamePair& pair1,
                        const CountryCodeAndFullNamePair& pair2) {
              return base::i18n::CompareString16WithCollator(
                         *collator, pair1.country_name, pair2.country_name) < 0;
            });
  return result;
}

}  // namespace

constexpr char DemoSession::kCountryNotSelectedId[];

// static
std::string DemoSession::DemoConfigToString(
    DemoSession::DemoModeConfig config) {
  switch (config) {
    case DemoSession::DemoModeConfig::kNone:
      return "none";
    case DemoSession::DemoModeConfig::kOnline:
      return "online";
    case DemoSession::DemoModeConfig::kOfflineDeprecated:
      return "offlineDeprecated";
  }
  NOTREACHED() << "Unknown demo mode configuration";
}

// static
DemoSession::DemoModeConfig DemoSession::GetDemoConfig(
    const PrefService& local_state) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M160);

  if (g_force_demo_config.has_value())
    return *g_force_demo_config;

  // In test env we may not download components and go through ZTE. Fake online
  // status.
  const auto* command_line = base::CommandLine::ForCurrentProcess();
  if (command_line->HasSwitch(ash::switches::kDemoModeResourceDirectory) ||
      command_line->HasSwitch(ash::switches::kDemoModeSwaContentDirectory)) {
    return DemoModeConfig::kOnline;
  }

  // Demo mode config preference is set at the end of the demo setup after
  // device is enrolled.
  auto demo_config = DemoModeConfig::kNone;
  int demo_config_pref = local_state.GetInteger(prefs::kDemoModeConfig);
  if (demo_config_pref >= static_cast<int>(DemoModeConfig::kNone) &&
      demo_config_pref <= static_cast<int>(DemoModeConfig::kLast)) {
    demo_config = static_cast<DemoModeConfig>(demo_config_pref);
  }

  bool is_demo_mode = ash::demo_mode::IsDeviceInDemoMode();
  if (is_demo_mode && demo_config == DemoModeConfig::kNone) {
    LOG(WARNING) << "Device mode is demo, but no demo mode config set";
  } else if (!is_demo_mode && demo_config != DemoModeConfig::kNone) {
    LOG(WARNING) << "Device mode is not demo, but demo mode config is set";
  }

  return is_demo_mode ? demo_config : DemoModeConfig::kNone;
}

// static
void DemoSession::SetDemoConfigForTesting(DemoModeConfig demo_config) {
  g_force_demo_config = demo_config;
}

// static
void DemoSession::ResetDemoConfigForTesting() {
  g_force_demo_config = std::nullopt;
}

// static
DemoSession* DemoSession::StartIfInDemoMode(
    PrefService* local_state,
    const ApplicationLocaleStorage* application_locale_storage,
    scoped_refptr<component_updater::ComponentManagerAsh>
        component_manager_ash) {
  if (!ash::demo_mode::IsDeviceInDemoMode()) {
    return nullptr;
  }

  if (g_demo_session && g_demo_session->started())
    return g_demo_session;

  if (!g_demo_session)
    g_demo_session = new DemoSession(local_state, application_locale_storage,
                                     std::move(component_manager_ash));

  g_demo_session->started_ = true;
  return g_demo_session;
}

// static
void DemoSession::ShutDownIfInitialized() {
  if (!g_demo_session)
    return;

  DemoSession* demo_session = g_demo_session;
  g_demo_session = nullptr;
  delete demo_session;
}

// static
DemoSession* DemoSession::Get() {
  return g_demo_session;
}

// static
std::string DemoSession::GetScreensaverAppId() {
  return GetSwitchOrDefault(switches::kDemoModeScreensaverApp,
                            extension_misc::kScreensaverAppId);
}

// static
bool DemoSession::ShouldShowExtensionInAppLauncher(const std::string& app_id) {
  if (!ash::demo_mode::IsDeviceInDemoMode()) {
    return true;
  }
  return app_id != GetScreensaverAppId() &&
         app_id != extensions::kWebStoreAppId;
}

// Static function to default region from VPD.
static std::string GetDefaultRegion() {
  const std::optional<std::string_view> region_code =
      system::StatisticsProvider::GetInstance()->GetMachineStatistic(
          system::kRegionKey);
  if (region_code) {
    std::string region_code_upper_case =
        base::ToUpperASCII(region_code.value());
    std::string region_upper_case =
        region_code_upper_case.substr(0, region_code_upper_case.find("."));
    return region_upper_case.length() == 2 ? region_upper_case : "";
  }

  return "";
}

// static
bool DemoSession::ShouldShowWebApp(const std::string& app_id) {
  if (ash::demo_mode::IsDeviceInDemoMode() &&
      content::GetNetworkConnectionTracker()->IsOffline()) {
    GURL app_id_as_url(app_id);
    // When offline, return false for web apps that are HTTP(S), return true
    // otherwise (such as SWA, Android apps since they can work offline)
    return !app_id_as_url.SchemeIsHTTPOrHTTPS();
  }
  return true;
}

bool DemoSession::ShouldShowAppInShelf(const std::string& app_id_or_package) {
  if (!g_demo_session->started()) {
    return false;
  }
  // TODO(crbug.com/278643115): Take `account_id` from the callers.
  const session_manager::Session* active_session =
      session_manager::SessionManager::Get()->GetActiveSession();
  CHECK(active_session);
  content::BrowserContext* browser_context =
      BrowserContextHelper::Get()->GetBrowserContextByAccountId(
          active_session->account_id());
  CHECK(browser_context);
  Profile* profile = Profile::FromBrowserContext(browser_context);

  // Check if the app has been installed by checking `app_registry_cache_`.
  std::vector<std::string> app_ids = apps_util::GetAppIdsFromPolicyId(
      profile, apps_util::TransformRawPolicyId(app_id_or_package));
  // If the app has not been installed, we should not pin app to the shelf at
  // this moment.
  if (app_ids.empty()) {
    return false;
  } else if (!installed_app_.count(app_id_or_package)) {
    installed_app_.insert(app_id_or_package);
    LOG(WARNING) << "The app " << app_id_or_package
                 << " has been installed in demo mode";
  }

  // Ignore for specified chrome/android apps.
  if (content::GetNetworkConnectionTracker()->IsOffline() &&
      std::ranges::contains(ignore_pin_policy_offline_apps_,
                            app_id_or_package)) {
    return false;
  }

  // TODO(b/356904504): Update shelf when network status changes.
  // TODO(b/356910516): Also check for captive portal.
  return ShouldShowWebApp(app_id_or_package);
}

// static
base::ListValue DemoSession::GetCountryList(
    PrefService& local_state,
    const std::string& application_locale) {
  base::ListValue country_list;
  std::string region(GetDefaultRegion());
  bool country_selected = false;

  for (CountryCodeAndFullNamePair pair :
       GetSortedCountryCodeAndNamePairList(application_locale)) {
    std::string country = pair.country_id;
    base::DictValue dict;
    dict.Set("value", country);
    dict.Set("title", pair.country_name);
    if (country == region) {
      dict.Set("selected", true);
      local_state.SetString(prefs::kDemoModeCountry, country);
      country_selected = true;
    } else {
      dict.Set("selected", false);
    }
    country_list.Append(std::move(dict));
  }

  if (!country_selected) {
    base::DictValue countryNotSelectedDict;
    countryNotSelectedDict.Set("value", DemoSession::kCountryNotSelectedId);
    countryNotSelectedDict.Set(
        "title",
        l10n_util::GetStringUTF16(
            IDS_OOBE_DEMO_SETUP_PREFERENCES_SCREEN_COUNTRY_NOT_SELECTED_TITLE));
    countryNotSelectedDict.Set("selected", true);
    country_list.Append(std::move(countryNotSelectedDict));
  }
  return country_list;
}

void DemoSession::EnsureResourcesLoaded(base::OnceClosure load_callback) {
  if (!components_) {
    components_ = std::make_unique<DemoComponents>(
        &local_state_.get(), component_manager_ash_,
        GetDemoConfig(local_state_.get()));
  }
  components_->LoadResourcesComponent(std::move(load_callback));
}

// static
void DemoSession::RecordAppLaunchSource(AppLaunchSource source) {
  UMA_HISTOGRAM_ENUMERATION("DemoMode.AppLaunchSource", source);
}

void DemoSession::OverrideIgnorePinPolicyAppsForTesting(
    std::vector<std::string> apps) {
  ignore_pin_policy_offline_apps_ = std::move(apps);
}

void DemoSession::SetTimerForTesting(
    std::unique_ptr<base::OneShotTimer> timer) {
  remove_splash_screen_fallback_timer_ = std::move(timer);
}

base::OneShotTimer* DemoSession::GetTimerForTesting() {
  return remove_splash_screen_fallback_timer_.get();
}

void DemoSession::ActiveUserChanged(user_manager::User* active_user) {
  active_user->AddProfileCreatedObserver(base::BindOnce(
      [](const AccountId& account_id) {
        PrefService* prefs =
            CHECK_DEREF(
                user_manager::UserManager::Get()->FindUserAndModify(account_id))
                .GetProfilePrefs();
        CHECK(prefs);
        prefs->SetBoolean(policy::policy_prefs::kHideWebStoreIcon, true);
      },
      active_user->GetAccountId()));
}

DemoSession::DemoSession(
    PrefService* local_state,
    const ApplicationLocaleStorage* application_locale_storage,
    scoped_refptr<component_updater::ComponentManagerAsh> component_manager_ash)
    : local_state_(CHECK_DEREF(local_state)),
      application_locale_storage_(CHECK_DEREF(application_locale_storage)),
      component_manager_ash_(std::move(component_manager_ash)),
      ignore_pin_policy_offline_apps_(GetIgnorePinPolicyApps()),
      remove_splash_screen_fallback_timer_(
          std::make_unique<base::OneShotTimer>()),
      blocking_task_runner_(base::ThreadPool::CreateSequencedTaskRunner(
          {base::MayBlock(), base::TaskPriority::USER_BLOCKING,
           base::TaskShutdownBehavior::SKIP_ON_SHUTDOWN})) {
  CHECK(component_manager_ash_);

  // SessionManager may be unset in unit tests.
  if (session_manager::SessionManager::Get()) {
    session_manager_observation_.Observe(
        session_manager::SessionManager::Get());
    OnSessionStateChanged();
  }
  user_manager::UserManager::Get()->AddSessionStateObserver(this);
}

DemoSession::~DemoSession() {
  // Reset observation before destroying `idle_handler_`.
  idle_handler_observation_.Reset();

  user_manager::UserManager::Get()->RemoveSessionStateObserver(this);
}

// static

void DemoSession::InstallDemoResources(const AccountId& account_id) {
  CHECK(components_->resources_component_loaded(), base::NotFatalUntil::M160);

  const user_manager::User& user =
      CHECK_DEREF(user_manager::UserManager::Get()->FindUser(account_id));
  const base::FilePath downloads = file_manager::util::GetDownloadsFolder(user);
  auto install_media = base::BindOnce(
      &InstallDemoMedia, components_->resources_component_path(), downloads);

  blocking_task_runner_->PostTask(FROM_HERE, std::move(install_media));
}

void DemoSession::SetKeyboardBrightnessToOneHundredPercentFromCurrentLevel(
    std::optional<double> keyboard_brightness_percentage) {
  // Map of current keyboard brightness percentage to times needed to call
  // IncreaseKeyboardBrightness to reach max brightness level.
  static constexpr auto kTimesToIncreaseKeyboardBrightnessToMax =
      base::MakeFixedFlatMap<int, int>(
          {{0, 5}, {10, 4}, {20, 3}, {40, 2}, {60, 1}, {100, 0}});

  if (keyboard_brightness_percentage.has_value()) {
    const auto timesToIncreaseKeyboardBrightness =
        kTimesToIncreaseKeyboardBrightnessToMax.find(
            keyboard_brightness_percentage.value());

    if (kTimesToIncreaseKeyboardBrightnessToMax.end() !=
        timesToIncreaseKeyboardBrightness) {
      for (int i = 0; i < timesToIncreaseKeyboardBrightness->second; i++) {
        chromeos::PowerManagerClient::Get()->IncreaseKeyboardBrightness();
      }
    }
  }
}

void DemoSession::OnSessionStateChanged() {
  TRACE_EVENT0("login", "DemoSession::OnSessionStateChanged");
  switch (session_manager::SessionManager::Get()->session_state()) {
    case session_manager::SessionState::LOGIN_PRIMARY:
      EnsureResourcesLoaded(
          base::BindOnce(&DemoSession::ConfigureAndStartSplashScreen,
                         weak_ptr_factory_.GetWeakPtr()));
      break;
    case session_manager::SessionState::ACTIVE: {
      const AccountId account_id =
          CHECK_DEREF(
              session_manager::SessionManager::Get()->GetActiveSession())
              .account_id();
      PrefService* prefs =
          CHECK_DEREF(
              user_manager::UserManager::Get()->FindUserAndModify(account_id))
              .GetProfilePrefs();
      CHECK(prefs);

      // SystemTrayClientImpl may not exist in unit tests.
      if (SystemTrayClientImpl::Get()) {
        const std::string current_locale_iso_code =
            prefs->GetString(language::prefs::kApplicationLocale);
        SystemTrayClientImpl::Get()->SetLocaleList(
            GetSupportedLocales(current_locale_iso_code),
            current_locale_iso_code);
        SYSLOG(INFO) << "Demo mode session current locale: "
                     << current_locale_iso_code;
      }

      if (features::IsDemoModeSecondaryGoogleAccountSigninAllowedFalse()) {
        // Prevent users from signing in with their own account.
        prefs->SetBoolean(
            policy::policy_prefs::kSecondaryGoogleAccountSigninAllowed, false);
      }

      RestoreDefaultLocaleForNextSession(account_id);

      if (chromeos::PowerManagerClient::Get()) {
        chromeos::PowerManagerClient::Get()->GetKeyboardBrightnessPercent(
            base::BindOnce(
                &DemoSession::
                    SetKeyboardBrightnessToOneHundredPercentFromCurrentLevel,
                weak_ptr_factory_.GetWeakPtr()));
      }

      // Download/update the Demo app component during session startup
      if (!components_) {
        components_ = std::make_unique<DemoComponents>(
            &local_state_.get(), component_manager_ash_,
            GetDemoConfig(local_state_.get()));
      }

      // Create the window closer.
      window_closer_ = std::make_unique<DemoModeWindowCloser>(
          account_id,
          base::BindRepeating(&TriggerLaunchDemoModeApp, account_id));

      if (features::IsGrowthCampaignsInDemoModeEnabled()) {
        auto* campaigns_manager = growth::CampaignsManager::Get();
        CHECK(campaigns_manager);

        // `CampaignsManager` is available for loading Growth Campaigns
        // component. Loads both Demo Mode app component and Growth Campaigns
        // component before launching the Demo Mode app.
        base::OnceClosure load_callback =
            base::BindOnce(&DemoSession::OnDemoAppComponentLoaded,
                           weak_ptr_factory_.GetWeakPtr(), account_id);

        base::RepeatingClosure barrier_closure =
            base::BarrierClosure(2, std::move(load_callback));
        components_->LoadAppComponent(barrier_closure);
        campaigns_manager->LoadCampaigns(barrier_closure);
      } else {
        components_->LoadAppComponent(
            base::BindOnce(&DemoSession::OnDemoAppComponentLoaded,
                           weak_ptr_factory_.GetWeakPtr(), account_id));
      }

      EnsureResourcesLoaded(base::BindOnce(&DemoSession::InstallDemoResources,
                                           weak_ptr_factory_.GetWeakPtr(),
                                           account_id));

      // When the session successfully starts, we record the action
      // DemoMode.DemoSessionStarts.
      base::RecordAction(base::UserMetricsAction("DemoMode.DemoSessionStarts"));

      break;
    }
    default:
      break;
  }

  RecordDemoModeDimensions(local_state_.get());
}

base::FilePath DemoSession::GetDemoAppComponentPath() {
  CHECK(components_, base::NotFatalUntil::M160);
  CHECK(!components_->default_app_component_path().empty(),
        base::NotFatalUntil::M160);
  return base::FilePath(
      GetSwitchOrDefault(switches::kDemoModeSwaContentDirectory,
                         components_->default_app_component_path().value()));
}

DemoModeIdleHandler* DemoSession::GetIdleHandlerForTest() const {
  return idle_handler_.get();
}

scoped_refptr<base::SequencedTaskRunner>
DemoSession::GetBlockingTaskRunnerForTest() {
  return blocking_task_runner_;
}

void DemoSession::OnLocalFilesCleanupCompleted() {
  InstallDemoResources(
      CHECK_DEREF(session_manager::SessionManager::Get()->GetActiveSession())
          .account_id());
}

void DemoSession::OnDemoAppComponentLoaded(const AccountId& account_id) {
  const auto& app_component_version = components_->app_component_version();
  SYSLOG(INFO) << "Demo mode app component version: "
               << (app_component_version.has_value()
                       ? app_component_version.value().GetString()
                       : "");
  auto error = components_->app_component_error().value_or(
      component_updater::ComponentManagerAsh::Error::NOT_FOUND);

  if (error != component_updater::ComponentManagerAsh::Error::NONE) {
    LOG(WARNING) << "Error loading demo mode app component: "
                 << static_cast<int>(error);
    return;
  }

  TriggerLaunchDemoModeApp(account_id);

  if (demo_mode::IsDemoAccountSignInEnabled()) {
    CHECK(window_closer_);
    idle_handler_ = std::make_unique<DemoModeIdleHandler>(
        account_id, window_closer_.get(), blocking_task_runner_);
    idle_handler_observation_.Observe(idle_handler_.get());
  }
}

base::FilePath GetSplashScreenImagePath(base::FilePath localized_image_path,
                                        base::FilePath fallback_path) {
  return base::PathExists(localized_image_path) ? localized_image_path
                                                : fallback_path;
}

void DemoSession::ShowSplashScreen(base::FilePath image_path) {
  ash::WallpaperController::Get()->ShowOverrideWallpaper(
      image_path, /*always_on_top=*/true);
  splash_screen_activated_ = true;
  remove_splash_screen_fallback_timer_->Start(
      FROM_HERE, kRemoveSplashScreenTimeout,
      base::BindOnce(&DemoSession::RemoveSplashScreen,
                     weak_ptr_factory_.GetWeakPtr()));
}

void DemoSession::ConfigureAndStartSplashScreen() {
  const std::string current_locale(
      application_locale_storage_->GetTag().tag_string());
  base::FilePath localized_image_path = components_->resources_component_path()
                                            .Append(kSplashScreensPath)
                                            .Append(current_locale + ".jpg");
  base::FilePath fallback_path = components_->resources_component_path()
                                     .Append(kSplashScreensPath)
                                     .Append("en-US.jpg");
  const auto& version = components_->resources_component_version();
  SYSLOG(INFO) << "Demo mode resources version: "
               << (version.has_value() ? version.value().GetString() : "");

  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&GetSplashScreenImagePath, localized_image_path,
                     fallback_path),
      base::BindOnce(&DemoSession::ShowSplashScreen,
                     weak_ptr_factory_.GetWeakPtr()));
}

void DemoSession::RemoveSplashScreen() {
  // The splash screen is shown after the active session starts and the demo
  // mode app launches and enters the full screen, so that there's no need to
  // check the session state here like before.
  if (!splash_screen_activated_) {
    return;
  }
  ash::WallpaperController::Get()->RemoveOverrideWallpaper();
  remove_splash_screen_fallback_timer_.reset();
  splash_screen_activated_ = false;
}

// If the current locale is not the default one, ensure it is reverted to the
// default when demo session restarts (i.e. user-selected locale is only allowed
// to be used for a single session), unless the restart is triggered by the user
// explicitly changing the locale. (e.g. if the current locale is de-de and the
// user changes the locale to fr-fr from the system tray, when the demo session
// restarts, the system doesn't revert to the default locale en-us, but instead,
// goes to fr-fr as specified.
void DemoSession::RestoreDefaultLocaleForNextSession(
    const AccountId& account_id) {
  user_manager::User& user = CHECK_DEREF(
      user_manager::UserManager::Get()->FindUserAndModify(account_id));
  const PrefService* prefs = user.GetProfilePrefs();
  CHECK(prefs);
  const std::string current_locale =
      prefs->GetString(language::prefs::kApplicationLocale);
  if (current_locale.empty()) {
    LOG(WARNING) << "Current locale read from kApplicationLocale is empty!";
    return;
  }
  const std::string default_locale =
      local_state_->GetString(prefs::kDemoModeDefaultLocale);
  if (default_locale.empty()) {
    // If the default locale is uninitialized, consider the current locale to be
    // the default. This is safe because users are not allowed to change the
    // locale prior to introduction of this code.
    local_state_->SetString(prefs::kDemoModeDefaultLocale, current_locale);
    return;
  }
  if (current_locale != default_locale) {
    // If the user has changed the locale, request to change it back (which will
    // take effect when the session restarts).
    content::BrowserContext* browser_context =
        BrowserContextHelper::Get()->GetBrowserContextByAccountId(account_id);
    CHECK(browser_context);
    Profile::FromBrowserContext(browser_context)
        ->ChangeAppLocale(default_locale,
                          Profile::APP_LOCALE_CHANGED_VIA_DEMO_SESSION_REVERT);
  }
}

}  // namespace ash
