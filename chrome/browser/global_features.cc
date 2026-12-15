// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/global_features.h"

#include <memory>
#include <utility>

#include "base/check_is_test.h"
#include "base/feature_list.h"
#include "base/memory/ptr_util.h"
#include "base/no_destructor.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/enterprise/reporting/browser_histogram/browser_histogram_reporting_coordinator.h"
#include "chrome/browser/glic/glic_profile_manager.h"
#include "chrome/browser/glic/host/glic_synthetic_trial_manager.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/infobars/browser_infobar_manager.h"
#include "chrome/browser/infobars/infobar_features.h"
#include "chrome/browser/local_network_access/ip_address_space_overrides_prefs_observer.h"
#include "chrome/browser/media/audio_process_ml_model_forwarder.h"
#include "chrome/browser/optimization_guide/model_execution/optimization_guide_global_state.h"
#include "chrome/browser/permissions/system/platform_handle.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/safe_browsing/advanced_protection/application_advanced_protection_status_detector.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/views/frame/glass_frame_service.h"
#include "components/application_locale_storage/application_locale_storage.h"
#include "components/browser_apis/tab_drag/sessions/tab_drag_session_manager.h"
#include "components/enterprise/browser/reporting/reporting_features.h"
#include "components/on_device_translation/buildflags/buildflags.h"
#include "components/safe_browsing/core/common/features.h"
#include "media/base/media_switches.h"
#include "net/net_buildflags.h"
#include "ui/base/ui_base_features.h"

#if !BUILDFLAG(IS_ANDROID)
#include "base/command_line.h"
#include "base/files/file_path.h"
#include "chrome/browser/background/glic/glic_background_mode_manager.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/tabs/tab_drag_api/desktop_tab_drag_impl/tab_drag_session_desktop_injector.h"
#include "components/autofill/core/browser/integrators/custom_form_controls/custom_form_control_script_index.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/autofill_switches.h"
#include "components/webapps/isolated_web_apps/key_distribution/iwa_key_distribution_info_provider.h"
#endif

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/signin/android/account_manager_facade_android.h"
#include "chrome/browser/signin/android/account_manager_facade_android_impl.h"
#include "components/signin/public/base/signin_switches.h"
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#include "chrome/browser/child_module/child_module_manager.h"
#include "chrome/browser/child_module/features.h"
#include "chrome/browser/default_browser/default_browser_manager.h"
#include "chrome/browser/ui/startup/default_browser_prompt/default_browser_prompt_manager.h"
#include "chrome/browser/ui/webui/whats_new/whats_new_registrar.h"
#endif

#if BUILDFLAG(IS_WIN) && BUILDFLAG(GOOGLE_CHROME_BRANDING)
#include "chrome/browser/metrics/chrome_metrics_service_accessor.h"
#include "chrome/browser/win/installer_downloader/installer_downloader_controller.h"
#include "chrome/browser/win/installer_downloader/installer_downloader_infobar_delegate.h"
#endif

#if BUILDFLAG(IS_MAC)
#include "chrome/browser/browser_actuator/local_actuation/local_actuation_service.h"
#endif

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#include "chrome/browser/lifetime/scheduled_restart_manager.h"
#endif

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/lifetime/smart_restart_manager.h"
#include "chrome/browser/lifetime/smart_restart_metrics_observer.h"
#include "chrome/browser/ui/startup/profile_launch_observer.h"
#include "chrome/browser/upgrade_detector/upgrade_detector.h"
#include "chrome/common/chrome_features.h"
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#include "chrome/browser/lifetime/scheduled_restart_manager.h"
#include "chrome/browser/ui/views/scheduled_restart/scheduled_restart_bubble_controller.h"
#endif
#if BUILDFLAG(IS_WIN)
#include "chrome/browser/startup/startup_launch_manager.h"
#endif

#if BUILDFLAG(ENABLE_DEVICE_BOUND_SESSIONS)
#include "chrome/browser/signin/bound_session_credentials/unexportable_key_obsolete_profile_garbage_collector.h"
#include "chrome/browser/signin/bound_session_credentials/unexportable_key_provider_config.h"
#include "components/unexportable_keys/features.h"
#include "components/unexportable_keys/unexportable_key_service_impl.h"
#endif  // BUILDFLAG(ENABLE_DEVICE_BOUND_SESSIONS)

#if BUILDFLAG(ENABLE_ON_DEVICE_TRANSLATION)
#include "chrome/browser/on_device_translation/installer_impl.h"
#endif  // BUILDFLAG(ENABLE_ON_DEVICE_TRANSLATION)

#if BUILDFLAG(ENABLE_REQUEST_HEADER_INTEGRITY)
#include "chrome/browser/request_header_integrity/chrome_companero_host.h"
#include "chrome/common/request_header_integrity/request_header_integrity_url_loader_throttle.h"
#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/request_header_integrity/platform_runtime_host.h"
#endif
#endif

namespace {

// This is the generic entry point for test code to stub out browser
// functionality. It is called by production code, but only used by tests.
GlobalFeatures::GlobalFeaturesFactory& GetFactory() {
  static base::NoDestructor<GlobalFeatures::GlobalFeaturesFactory> factory;
  return *factory;
}

}  // namespace

// static
std::unique_ptr<GlobalFeatures> GlobalFeatures::CreateGlobalFeatures() {
  if (GetFactory()) {
    CHECK_IS_TEST();
    return GetFactory().Run();
  }
  // Constructor is protected.
  return base::WrapUnique(new GlobalFeatures());
}

GlobalFeatures::~GlobalFeatures() = default;

// static
void GlobalFeatures::ReplaceGlobalFeaturesForTesting(
    GlobalFeaturesFactory factory) {
  GlobalFeatures::GlobalFeaturesFactory& f = GetFactory();
  f = std::move(factory);
}

void GlobalFeatures::PostBrowserProcessInit() {
#if BUILDFLAG(IS_WIN)
  startup_launch_manager_ =
      GetUserDataFactory().CreateInstance<StartupLaunchManager>(
          *g_browser_process, g_browser_process);
#endif  // !BUILDFLAG(IS_ANDROID)

  PostBrowserProcessInitCore();

  // Create Glic global features for all users in case they are only
  // temporarily ineligible (in which case we continue to show the entrypoint
  // but surface IPH dialogs instead of the webclient).
  // Many tests do not initialize profile_manager so we gate on that too.
  if (g_browser_process->profile_manager()) {
    glic_profile_manager_ = std::make_unique<glic::GlicProfileManager>();
#if !BUILDFLAG(IS_ANDROID)
    glic_background_mode_manager_ =
        std::make_unique<glic::GlicBackgroundModeManager>();
#endif
    synthetic_trial_manager_ =
        std::make_unique<glic::GlicSyntheticTrialManager>();
  }

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
  if (base::FeatureList::IsEnabled(omnibox::kOmniboxEverywhere)) {
    omnibox_everywhere_controller_ =
        std::make_unique<omnibox_everywhere::OmniboxEverywhereController>();
  }
#endif

#if BUILDFLAG(ENABLE_DEVICE_BOUND_SESSIONS)
  // Check the feature first. On Windows, asking for the key provider loads
  // tbs.dll on the UI thread.
  if (base::FeatureList::IsEnabled(
          unexportable_keys::kUnexportableKeyDeletion) &&
      unexportable_keys::UnexportableKeyServiceImpl::
          IsStatefulUnexportableKeyProviderSupported(
              unexportable_keys::GetDefaultConfig())) {
    unexportable_key_obsolete_profile_garbage_collector_ = std::make_unique<
        unexportable_keys::UnexportableKeyObsoleteProfileGarbageCollector>(
        g_browser_process->profile_manager());
  }
#endif  // BUILDFLAG(ENABLE_DEVICE_BOUND_SESSIONS)

  ip_address_space_overrides_prefs_observer_ = std::make_unique<
      local_network_access::IPAddressSpaceOverridesPrefsObserver>(
      g_browser_process->local_state());
#if BUILDFLAG(ENABLE_ON_DEVICE_TRANSLATION)
  on_device_translation_installer_ = std::make_unique<
      on_device_translation::OnDeviceTranslationInstallerImpl>();
#endif  // BUILDFLAG(ENABLE_ON_DEVICE_TRANSLATION)

#if !BUILDFLAG(IS_ANDROID)
  profile_launch_observer_ = std::make_unique<ProfileLaunchObserver>();

  if (base::FeatureList::IsEnabled(features::kSmartRestartMetrics)) {
    smart_restart_metrics_observer_ =
        std::make_unique<smart_restart::SmartRestartMetricsObserver>(
            UpgradeDetector::GetInstance());
  }

  if (base::FeatureList::IsEnabled(features::kSmartRestart)) {
    smart_restart_manager_ =
        std::make_unique<smart_restart::SmartRestartManager>(
            UpgradeDetector::GetInstance());
  }
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  default_browser_manager_ =
      GetUserDataFactory()
          .CreateInstance<default_browser::DefaultBrowserManager>(
              *g_browser_process, g_browser_process,
              default_browser::DefaultBrowserManager::CreateDefaultDelegate(),
              base::BindRepeating(&ProfileManager::GetLastUsedProfile));

  if (base::FeatureList::IsEnabled(features::kScheduledRestart)) {
    scheduled_restart_manager_ = CreateScheduledRestartManager();
    scheduled_restart_bubble_controller_ =
        GetUserDataFactory()
            .CreateInstance<
                scheduled_restart::ScheduledRestartBubbleController>(
                *g_browser_process);
  }
#endif

#if !BUILDFLAG(IS_ANDROID)
  tab_drag_session_manager_ = std::make_unique<tabs_api::TabDragSessionManager>(
      std::make_unique<tabs_api::TabDragSessionDesktopInjector>());
#endif
}

void GlobalFeatures::PostBrowserProcessInitCore() {
#if !BUILDFLAG(IS_ANDROID)
  if (base::FeatureList::IsEnabled(infobars::kCentralizedInfoBarFramework)) {
    browser_infobar_manager_ =
        GetUserDataFactory().CreateInstance<infobars::BrowserInfoBarManager>(
            *g_browser_process, g_browser_process);
  }
#endif
  system_permissions_platform_handle_ = CreateSystemPermissionsPlatformHandle();
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  // TODO(crbug.com/463742800): Migrate WhatsNewRegistry (and other non-core
  // features) to Init().
  whats_new_registry_ = CreateWhatsNewRegistry();
#endif

  application_locale_storage_ = std::make_unique<ApplicationLocaleStorage>();

  glic_global_enabling_ = std::make_unique<glic::GlicGlobalEnabling>();

#if BUILDFLAG(IS_WIN) && BUILDFLAG(GOOGLE_CHROME_BRANDING)
  installer_downloader_controller_ = std::make_unique<
      installer_downloader::InstallerDownloaderController>(
      base::BindRepeating(
          &installer_downloader::InstallerDownloaderInfoBarDelegate::Show),
      base::BindRepeating(static_cast<bool (*)()>(
          &ChromeMetricsServiceAccessor::IsMetricsAndCrashReportingEnabled)));
#endif

  optimization_guide_global_feature_ =
      std::make_unique<optimization_guide::OptimizationGuideGlobalFeature>();

  if (media::IsAudioProcessMlModelUsageEnabled()) {
    audio_process_ml_model_forwarder_ =
        AudioProcessMlModelForwarder::Create(g_browser_process->local_state());
  }

  if (base::FeatureList::IsEnabled(
          safe_browsing::kRelaunchNotificationForAdvancedProtection)) {
    application_advanced_protection_status_detector_ = std::make_unique<
        safe_browsing::ApplicationAdvancedProtectionStatusDetector>(
        g_browser_process->profile_manager());
  }

#if BUILDFLAG(ENABLE_REQUEST_HEADER_INTEGRITY)
  if (request_header_integrity::RequestHeaderIntegrityURLLoaderThrottle::
          IsFeatureEnabled()) {
    chrome_companero_host_ = CreateChromeCompaneroHost();
#if !BUILDFLAG(IS_ANDROID)
    platform_runtime_host_ = CreatePlatformRuntimeHost();
#endif
  }
#endif
}

void GlobalFeatures::Init() {
  global_browser_collection_ = CreateGlobalBrowserCollection();

#if !BUILDFLAG(IS_ANDROID)
  iwa_key_distribution_info_provider_ =
      std::make_unique<web_app::IwaKeyDistributionInfoProvider>();
#endif  // !BUILDFLAG(IS_ANDROID)
}

void GlobalFeatures::PreMainMessageLoopRun() {
#if !BUILDFLAG(IS_ANDROID)
  // Custom form control scripts are only supported on desktop. Component
  // Updater populates the index once ready;
  // `--autofill-custom-form-control-scripts-dir` can also initialize it from a
  // local directory.
  if (base::FeatureList::IsEnabled(
          autofill::features::kAutofillCustomFormControlScripts)) {
    custom_form_control_script_index_ =
        std::make_unique<autofill::CustomFormControlScriptIndex>();
    const base::FilePath directory =
        base::CommandLine::ForCurrentProcess()->GetSwitchValuePath(
            autofill::switches::kAutofillCustomFormControlScriptsDir);
    if (!directory.empty()) {
      custom_form_control_script_index_->InitializeFromDirectory(directory);
    }
  }
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  if (base::FeatureList::IsEnabled(child_module::features::kDynamicPatching)) {
    child_module_manager_ = std::make_unique<child_module::ChildModuleManager>(
        *g_browser_process->local_state());
  }
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_MAC)
  if (features::IsGlassFrameEnabled()) {
    glass_frame_service_ =
        GetUserDataFactory().CreateInstance<GlassFrameService>(
            *g_browser_process, *g_browser_process);
  }
  // This runs after the process singleton is acquired, so a browser process
  // that hands off to a running one and exits never registers the service.
  // Unlike the profile registry, the service also starts for a non-default
  // user data directory, under that directory's own name.
  local_actuation_service_ =
      browser_actuator::LocalActuationService::MaybeCreate();
#endif

  if (base::FeatureList::IsEnabled(
          enterprise_reporting::kChromeEnterpriseUMAMetricsCollection) &&
      g_browser_process->local_state()) {
    browser_histogram_reporting_coordinator_ = std::make_unique<
        enterprise_reporting::BrowserHistogramReportingCoordinator>(
        g_browser_process->local_state(), g_browser_process->profile_manager());
  }

#if BUILDFLAG(IS_ANDROID)
  if (base::FeatureList::IsEnabled(switches::kAndroidAccountProfileMapper)) {
    account_manager_facade_android_ = CreateAccountManagerFacadeAndroid();
  }
#endif  // BUILDFLAG(IS_ANDROID)
}

void GlobalFeatures::PostMainMessageLoopRun() {
  browser_histogram_reporting_coordinator_.reset();

#if !BUILDFLAG(IS_ANDROID)
  smart_restart_manager_.reset();
  smart_restart_metrics_observer_.reset();
  profile_launch_observer_.reset();
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  scheduled_restart_bubble_controller_.reset();
  scheduled_restart_manager_.reset();
  child_module_manager_.reset();
#endif

#if !BUILDFLAG(IS_ANDROID)
  if (glic_background_mode_manager_) {
    glic_background_mode_manager_->Shutdown();
    glic_background_mode_manager_.reset();
  }
  omnibox_everywhere_controller_.reset();
#endif
  if (glic_profile_manager_) {
    glic_profile_manager_->Shutdown();
    glic_profile_manager_.reset();
  }
  synthetic_trial_manager_.reset();
  audio_process_ml_model_forwarder_.reset();
  optimization_guide_global_feature_.reset();

  application_advanced_protection_status_detector_.reset();
  tab_drag_session_manager_.reset();

  glass_frame_service_.reset();
#if BUILDFLAG(IS_MAC)
  local_actuation_service_.reset();
#endif

#if BUILDFLAG(ENABLE_REQUEST_HEADER_INTEGRITY)
  chrome_companero_host_.reset();
#if !BUILDFLAG(IS_ANDROID)
  platform_runtime_host_.reset();
#endif
#endif

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  DefaultBrowserPromptManager::GetInstance()->CloseAllPrompts(
      DefaultBrowserPromptManager::CloseReason::kDismiss);
  default_browser_manager_.reset();
#endif
}

void GlobalFeatures::PostDestroyThreads() {
#if BUILDFLAG(IS_ANDROID)
  account_manager_facade_android_.reset();
#endif  // BUILDFLAG(IS_ANDROID)
#if !BUILDFLAG(IS_ANDROID)
  // BrowserInfoBarManager should be destroyed before GlobalBrowserCollection
  // since it observes GlobalBrowserCollection.
  browser_infobar_manager_.reset();
#endif  // !BUILDFLAG(IS_ANDROID)
#if BUILDFLAG(IS_WIN)
  // Startup launch manager should be destroyed before GlobalBrowserCollection
  // since its infobar manager observes GlobalBrowserCollection.
  startup_launch_manager_.reset();
#endif  // BUILDFLAG(IS_WIN)
#if BUILDFLAG(ENABLE_ON_DEVICE_TRANSLATION)
  // Shut down the installer before Local State and ComponentUpdateService tear
  // down so its component manager, pref registrar, and download progress
  // trackers drop raw_ptrs, while keeping the installer and observer list alive
  // until `~GlobalFeatures()` so late profile teardown can still call
  // `RemoveObserver()`.
  if (on_device_translation_installer_) {
    on_device_translation_installer_->Shutdown();
  }
#endif  // BUILDFLAG(ENABLE_ON_DEVICE_TRANSLATION)
}

std::unique_ptr<system_permission_settings::PlatformHandle>
GlobalFeatures::CreateSystemPermissionsPlatformHandle() {
  return system_permission_settings::PlatformHandle::Create();
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
std::unique_ptr<whats_new::WhatsNewRegistry>
GlobalFeatures::CreateWhatsNewRegistry() {
  return whats_new::CreateWhatsNewRegistry();
}
#endif

std::unique_ptr<GlobalBrowserCollection>
GlobalFeatures::CreateGlobalBrowserCollection() {
  return std::make_unique<GlobalBrowserCollection>();
}

#if BUILDFLAG(IS_ANDROID)
std::unique_ptr<AccountManagerFacadeAndroid>
GlobalFeatures::CreateAccountManagerFacadeAndroid() {
  return std::make_unique<AccountManagerFacadeAndroidImpl>();
}
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
std::unique_ptr<scheduled_restart::ScheduledRestartManager>
GlobalFeatures::CreateScheduledRestartManager() {
  return std::make_unique<scheduled_restart::ScheduledRestartManager>(
      *UpgradeDetector::GetInstance());
}
#endif

#if BUILDFLAG(ENABLE_REQUEST_HEADER_INTEGRITY)
std::unique_ptr<request_header_integrity::ChromeCompaneroHost>
GlobalFeatures::CreateChromeCompaneroHost() {
  return std::make_unique<request_header_integrity::ChromeCompaneroHost>();
}

#if !BUILDFLAG(IS_ANDROID)
std::unique_ptr<request_header_integrity::PlatformRuntimeHost>
GlobalFeatures::CreatePlatformRuntimeHost() {
  return std::make_unique<request_header_integrity::PlatformRuntimeHost>();
}
#endif
#endif

// static
ui::UserDataFactoryWithOwner<BrowserProcess>&
GlobalFeatures::GetUserDataFactoryForTesting() {
  return GetUserDataFactory();
}

// static
ui::UserDataFactoryWithOwner<BrowserProcess>&
GlobalFeatures::GetUserDataFactory() {
  static base::NoDestructor<ui::UserDataFactoryWithOwner<BrowserProcess>>
      factory;
  return *factory;
}

GlobalFeatures::GlobalFeatures() = default;
