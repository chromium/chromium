// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/test/base/testing_profile.h"

#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "base/base_paths.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/test_file_util.h"
#include "base/threading/thread_restrictions.h"
#include "build/build_config.h"
#include "chrome/browser/autocomplete/in_memory_url_index_factory.h"
#include "chrome/browser/autofill/personal_data_manager_factory.h"
#include "chrome/browser/background_fetch/background_fetch_delegate_factory.h"
#include "chrome/browser/background_fetch/background_fetch_delegate_impl.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/browsing_data/chrome_browsing_data_remover_delegate.h"
#include "chrome/browser/browsing_data/chrome_browsing_data_remover_delegate_factory.h"
#include "chrome/browser/chrome_content_browser_client.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/device_reauth/chrome_device_authenticator_factory.h"
#include "chrome/browser/enterprise/isolated_mode/isolated_mode_settings_service_factory.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/origin_trials/origin_trials_factory.h"
#include "chrome/browser/policy/profile_policy_connector.h"
#include "chrome/browser/policy/schema_registry_service.h"
#include "chrome/browser/policy/schema_registry_service_builder.h"
#include "chrome/browser/prefs/browser_prefs.h"
#include "chrome/browser/prefs/pref_service_syncable_util.h"
#include "chrome/browser/profiles/chrome_browser_main_extra_parts_profiles.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_key.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_observer.h"
#include "chrome/browser/profiles/storage_partition_descriptor.h"
#include "chrome/browser/reading_list/reading_list_model_factory.h"
#include "chrome/browser/search_engines/template_url_fetcher_factory.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/ssl/stateful_ssl_host_state_delegate_factory.h"
#include "chrome/browser/supervised_user/family_link_settings_service_factory.h"
#include "chrome/browser/transition_manager/full_browser_transition_manager.h"
#include "chrome/browser/ui/zoom/chrome_zoom_level_prefs.h"
#include "chrome/common/buildflags.h"
#include "chrome/common/chrome_constants.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/common/chrome_paths_internal.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/url_constants.h"
#include "chrome/test/base/testing_profile_key.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/device_reauth/device_authenticator_common.h"
#include "components/guest_view/buildflags/buildflags.h"
#include "components/history/core/browser/history_service.h"
#include "components/history/core/test/history_service_test_util.h"
#include "components/keyed_service/core/refcounted_keyed_service.h"
#include "components/keyed_service/core/simple_factory_key.h"
#include "components/keyed_service/core/simple_key_map.h"
#include "components/leveldb_proto/public/proto_database_provider.h"
#include "components/omnibox/browser/autocomplete_classifier.h"
#include "components/omnibox/browser/in_memory_url_index.h"
#include "components/policy/core/common/cloud/cloud_external_data_manager.h"
#include "components/policy/core/common/cloud/mock_user_cloud_policy_store.h"
#include "components/policy/core/common/cloud/profile_cloud_policy_manager.h"
#include "components/policy/core/common/cloud/user_cloud_policy_manager.h"
#include "components/policy/core/common/configuration_policy_provider.h"
#include "components/policy/core/common/policy_service.h"
#include "components/policy/core/common/policy_service_impl.h"
#include "components/policy/core/common/schema.h"
#include "components/prefs/pref_notifier_impl.h"
#include "components/prefs/testing_pref_store.h"
#include "components/profile_metrics/browser_profile_type.h"
#include "components/security_interstitials/content/stateful_ssl_host_state_delegate.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/supervised_user/core/browser/family_link_settings_service.h"
#include "components/supervised_user/core/browser/supervised_user_test_environment.h"
#include "components/supervised_user/core/common/pref_names.h"
#include "components/supervised_user/core/common/supervised_user_constants.h"
#include "components/sync/test/fake_sync_change_processor.h"
#include "components/sync_preferences/pref_service_syncable.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "components/user_prefs/user_prefs.h"
#include "components/zoom/zoom_event_manager.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/cookie_store_factory.h"
#include "content/public/browser/network_service_instance.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/zoom_level_delegate.h"
#include "content/public/test/test_utils.h"
#include "extensions/buildflags/buildflags.h"
#include "extensions/common/constants.h"
#include "net/cookies/cookie_store.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/test/test_network_connection_tracker.h"
#include "services/service_manager/public/cpp/service.h"
#include "testing/gmock/include/gmock/gmock.h"

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "chrome/browser/extensions/chrome_extension_system_factory.h"
#include "chrome/browser/extensions/extension_special_storage_policy.h"
#include "chrome/browser/extensions/test_extension_system.h"
#include "extensions/browser/extension_pref_value_map.h"
#include "extensions/browser/extension_pref_value_map_factory.h"
#include "extensions/browser/extension_prefs.h"
#include "extensions/browser/extension_prefs_factory.h"
#include "extensions/browser/extension_prefs_observer.h"
#include "extensions/browser/extension_system.h"
#include "extensions/common/switches.h"
#endif

#if BUILDFLAG(ENABLE_EXTENSIONS)
#include "chrome/browser/web_applications/test/fake_web_app_provider.h"
#include "chrome/browser/web_applications/web_app_provider_factory.h"
#endif

#if BUILDFLAG(ENABLE_GUEST_VIEW)
#include "components/guest_view/browser/guest_view_manager.h"
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/arc/session/arc_service_launcher.h"
#include "chrome/browser/ash/login/users/fake_chrome_user_manager.h"
#include "chrome/browser/ash/net/delay_network_call.h"
#include "chrome/browser/ash/policy/core/user_cloud_policy_manager_ash.h"
#include "chrome/browser/ash/settings/scoped_cros_settings_test_helper.h"
#include "chrome/browser/ash/system_web_apps/system_web_app_manager_factory.h"
#include "chrome/browser/ash/system_web_apps/test_support/test_system_web_app_manager.h"
#include "chromeos/ash/components/account_manager/account_manager_factory.h"
#include "chromeos/ash/components/settings/cros_settings.h"
#include "components/account_manager_core/chromeos/account_manager.h"
#endif

#if BUILDFLAG(IS_WIN)
#include "chrome/browser/profiles/profile_load_tracker_win.h"
#endif

namespace {
using base::Time;
using content::BrowserThread;
using content::DownloadManagerDelegate;
using testing::NiceMock;
using testing::Return;

// Returns `path`, or a new unique temporary profile directory if `path` is
// empty.
base::FilePath PathOrNewTempProfilePath(const base::FilePath& path) {
  if (!path.empty()) {
    return path;
  }
  return base::CreateUniqueTempDirectoryScopedToTestInDir(
      base::PathService::CheckedGet(chrome::DIR_USER_DATA));
}
}  // namespace

TestingProfile::TestingFactory::TestingFactory(
    BrowserContextKeyedServiceFactory* service_factory,
    BrowserContextKeyedServiceFactory::TestingFactory testing_factory)
    : service_factory_and_testing_factory(
          std::pair(service_factory, std::move(testing_factory))) {}

TestingProfile::TestingFactory::TestingFactory(
    RefcountedBrowserContextKeyedServiceFactory* service_factory,
    RefcountedBrowserContextKeyedServiceFactory::TestingFactory testing_factory)
    : service_factory_and_testing_factory(
          std::pair(service_factory, std::move(testing_factory))) {}

TestingProfile::TestingFactory::TestingFactory(TestingFactory&&) = default;

TestingProfile::TestingFactory& TestingProfile::TestingFactory::operator=(
    TestingFactory&&) = default;

TestingProfile::TestingFactory::~TestingFactory() = default;

TestingProfile::TestingFactories::TestingFactories() = default;

TestingProfile::TestingFactories::TestingFactories(TestingFactories&&) =
    default;

TestingProfile::TestingFactories& TestingProfile::TestingFactories::operator=(
    TestingFactories&&) = default;

TestingProfile::TestingFactories::~TestingFactories() = default;

// static
const char TestingProfile::kDefaultProfileUserName[] = "testing_profile@test";

// static
#if BUILDFLAG(IS_CHROMEOS)
// Must be kept in sync with
// `ChromeBrowserMainPartsAsh::PreEarlyInitialization`.
const char TestingProfile::kTestUserProfileDir[] = "test-user";
#else
const char TestingProfile::kTestUserProfileDir[] = "Default";
#endif

TestingProfile::TestingProfile() : TestingProfile(base::FilePath()) {}

TestingProfile::TestingProfile(const base::FilePath& path)
    : TestingProfile(path,
                     /*delegate=*/nullptr,
                     Profile::CreateMode::kSynchronous) {}

TestingProfile::TestingProfile(const base::FilePath& path,
                               Delegate* delegate,
                               CreateMode create_mode)
    : TestingProfile(path,
                     delegate,
                     create_mode,
#if BUILDFLAG(ENABLE_EXTENSIONS)
                     /*extension_policy=*/nullptr,
#endif
                     /*prefs=*/nullptr,
                     /*parent=*/nullptr,
                     /*guest_session=*/false,
                     /*allows_browser_windows=*/std::nullopt,
                     /*is_new_profile=*/false,
                     /*is_supervised_profile=*/false,
                     /*policy_manager=*/{},
                     /*policy_service=*/nullptr,
                     /*testing_factories=*/{},
                     /*profile_name=*/kDefaultProfileUserName,
                     /*override_policy_connector_is_managed=*/std::nullopt,
                     /*otr_profile_id=*/nullptr,
                     /*url_loader_factory=*/nullptr) {
}

TestingProfile::TestingProfile(
    const base::FilePath& path,
    Delegate* delegate,
    CreateMode create_mode,
#if BUILDFLAG(ENABLE_EXTENSIONS)
    scoped_refptr<ExtensionSpecialStoragePolicy> extension_policy,
#endif
    std::unique_ptr<sync_preferences::PrefServiceSyncable> prefs,
    TestingProfile* parent,
    bool guest_session,
    std::optional<bool> allows_browser_windows,
    bool is_new_profile,
    bool is_supervised_profile,
#if BUILDFLAG(IS_CHROMEOS)
    std::unique_ptr<policy::UserCloudPolicyManagerAsh> policy_manager,
#else
    std::variant<std::unique_ptr<policy::UserCloudPolicyManager>,
                 std::unique_ptr<policy::ProfileCloudPolicyManager>>
        policy_manager,
#endif  // BUILDFLAG(IS_CHROMEOS)
    std::unique_ptr<policy::PolicyService> policy_service,
    TestingFactories testing_factories,
    const std::string& profile_name,
    std::optional<bool> override_policy_connector_is_managed,
    const OTRProfileID* otr_profile_id,
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory
#if BUILDFLAG(IS_WIN)
    ,
    bool profile_load_tracker_enabled
#endif
    )
    : Profile(PathOrNewTempProfilePath(path), otr_profile_id),
      prefs_(std::move(prefs)),
      original_profile_(parent),
      guest_session_(guest_session),
      is_new_profile_(is_new_profile),
#if BUILDFLAG(ENABLE_EXTENSIONS)
      extension_special_storage_policy_(extension_policy),
#endif
      delegate_(delegate),
      profile_name_(profile_name),
      override_policy_connector_is_managed_(
          override_policy_connector_is_managed),
      policy_service_(std::move(policy_service)),
      url_loader_factory_(url_loader_factory)
#if BUILDFLAG(IS_WIN)
      ,
      profile_load_tracker_enabled_(profile_load_tracker_enabled)
#endif
{
  if (allows_browser_windows.has_value()) {
    set_allows_browser_windows_for_testing(*allows_browser_windows);
  }
  // TestingProfile is not registered with ProfileManager in most unit tests,
  // but AddKeepAlive() should still work on it without failing CHECK().
  set_lifecycle_state(LifecycleState::kRegistered);
#if BUILDFLAG(IS_CHROMEOS)
  user_cloud_policy_manager_ = std::move(policy_manager);
#else
  if (std::holds_alternative<std::unique_ptr<policy::UserCloudPolicyManager>>(
          policy_manager)) {
    user_cloud_policy_manager_ =
        std::move(std::get<std::unique_ptr<policy::UserCloudPolicyManager>>(
            policy_manager));
  } else {
    profile_cloud_policy_manager_ =
        std::move(std::get<std::unique_ptr<policy::ProfileCloudPolicyManager>>(
            policy_manager));
  }
#endif  // BUILDFLAG(IS_CHROMEOS)
#if BUILDFLAG(IS_CHROMEOS)
  if (!user_manager::UserManager::IsInitialized()) {
    scoped_user_manager_ = std::make_unique<user_manager::ScopedUserManager>(
        std::make_unique<ash::FakeChromeUserManager>());
  }
#endif

  if (parent)
    parent->SetOffTheRecordProfile(std::unique_ptr<Profile>(this));

  // Only OffTheRecord profiles have an OTRProfileID.
  DCHECK(!parent || otr_profile_id_.has_value());


  // Set any testing factories prior to initializing the services.
  for (auto& f : testing_factories) {
    std::visit(
        [this](auto& p) {
          p.first->SetTestingFactory(this, std::move(p.second));
        },
        f.service_factory_and_testing_factory);
  }

  Init(is_supervised_profile, create_mode);

  switch (create_mode) {
    case CreateMode::kSynchronous:
      FinishInit(CreateMode::kSynchronous);
      break;
    case CreateMode::kAsynchronous:
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(&TestingProfile::FinishInit, base::Unretained(this),
                         CreateMode::kAsynchronous));
      break;
  }
}

void TestingProfile::Init(bool is_supervised_profile, CreateMode create_mode) {
  if (!g_browser_process) {
    // This is intentionally not a CHECK because that would exonerate any
    // EXPECT_CHECK_DEATH()s for the wrong reason by printing "Check failed" to
    // the log. See https://crbug.com/332587367.
    LOG(FATAL) << "g_browser_process not set yet, if this is happening during "
                  "some variant of EXPECT_DEATH, EXPECT_CHECK_DEATH etc, see "
                  "https://crbug.com/332587367. The TestingBrowserProcess has "
                  "not been set up yet.";
  }
  base::ScopedAllowBlockingForTesting allow_blocking;
  // If threads have been initialized, we should be on the UI thread.
  DCHECK(!content::BrowserThread::IsThreadInitialized(
             content::BrowserThread::UI) ||
         content::BrowserThread::CurrentlyOn(content::BrowserThread::UI));

  InitializeProfileType();

#if BUILDFLAG(IS_WIN)
  if (profile_load_tracker_enabled_ &&
      base::FeatureList::IsEnabled(features::kProfileLoadTracker)) {
    profile_load_tracker_ = std::make_unique<ProfileLoadTracker>(*this);
  }
#endif

  if (delegate_) {
    delegate_->OnProfileCreationStarted(this, create_mode);
  }

  if (IsOffTheRecord()) {
    key_ = std::make_unique<TestingProfileKey>(
        this, original_profile_->GetPath(), original_profile_->GetProfileKey());
  } else {
    key_ = std::make_unique<TestingProfileKey>(this, GetPath());
  }

#if BUILDFLAG(IS_ANDROID)
  signin::SetUpFakeAccountManagerFacade();
#endif

  // Normally this would happen during browser startup, but for tests
  // we need to trigger creation of Profile-related services.
  ChromeBrowserMainExtraPartsProfiles::
      EnsureBrowserContextKeyedServiceFactoriesBuilt();

  if (!IsOffTheRecord()) {
    supervised_user::InitializeSettingsServiceForTesting(
        supervised_user::FamilyLinkSettingsServiceFactory::GetForKey(
            key_.get()));
  }

  if (prefs_.get()) {
    user_prefs::UserPrefs::Set(this, prefs_.get());
  } else if (IsOffTheRecord()) {
    CreateIncognitoPrefService();
  } else {
    CreateTestingPrefService();
  }

  if (is_supervised_profile)
    SetIsSupervisedProfile();

  key_->SetPrefs(prefs_.get());
  SimpleKeyMap::GetInstance()->Associate(this, key_.get());

  if (!base::PathExists(GetPath())) {
    base::CreateDirectory(GetPath());
  }

#if BUILDFLAG(IS_CHROMEOS)
  // Initialize |account_manager::AccountManager|.
  auto* account_manager =
      ash::AccountManagerFactory::Get()->GetAccountManager(GetPath().value());
  account_manager::AccountManager::DelayNetworkCallRunner
      immediate_callback_runner = base::BindRepeating(
          [](base::OnceClosure closure) -> void { std::move(closure).Run(); });
  account_manager->Initialize(GetPath(), GetURLLoaderFactory(),
                              immediate_callback_runner);
  account_manager->SetPrefService(GetPrefs());
  if (!ash::CrosSettings::IsInitialized()) {
    scoped_cros_settings_test_helper_ =
        std::make_unique<ash::ScopedCrosSettingsTestHelper>();
  }
  arc::ArcServiceLauncher* launcher = arc::ArcServiceLauncher::Get();
  if (launcher)
    launcher->MaybeSetProfile(this);
#endif  // BUILDFLAG(IS_CHROMEOS)

  if (!AreKeyedServicesDisabledForProfileByDefault(this)) {
    ReadingListModelFactory::GetInstance()->SetTestingFactory(
        this, ReadingListModelFactory::GetDefaultFactoryForTesting());

    // TODO(joaodasilva): remove this once this PKS isn't created in ProfileImpl
    // anymore, after converting the PrefService to a PKS. Until then it must
    // be associated with a TestingProfile too.
    if (!IsOffTheRecord())
      CreateProfilePolicyConnector();

    extensions_path_ = GetPath().AppendASCII("Extensions");

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
    // Note that the GetPrefs() creates a TestingPrefService, therefore
    // the extension controlled pref values set in ExtensionPrefs
    // are not reflected in the pref service. One would need to
    // inject a new ExtensionPrefStore(extension_pref_value_map, false).
    bool extensions_disabled =
        base::CommandLine::ForCurrentProcess()->HasSwitch(
            extensions::switches::kDisableExtensions);
    std::unique_ptr<extensions::ExtensionPrefs> extension_prefs =
        extensions::ExtensionPrefs::Create(
            this, GetPrefs(), extensions_path_,
            ExtensionPrefValueMapFactory::GetForBrowserContext(this),
            extensions_disabled,
            std::vector<extensions::EarlyExtensionPrefsObserver*>());
    extensions::ExtensionPrefsFactory::GetInstance()->SetInstanceForTesting(
        this, std::move(extension_prefs));

    extensions::ChromeExtensionSystemFactory::GetInstance()->SetTestingFactory(
        this, base::BindRepeating(&extensions::TestExtensionSystem::Build));
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

#if BUILDFLAG(ENABLE_EXTENSIONS)
    web_app::WebAppProviderFactory::GetInstance()->SetTestingFactory(
        this, base::BindRepeating(&web_app::FakeWebAppProvider::BuildDefault));
#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

#if BUILDFLAG(IS_CHROMEOS)
    ash::SystemWebAppManagerFactory::GetInstance()->SetTestingFactory(
        this, base::BindRepeating(&ash::TestSystemWebAppManager::BuildDefault));
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || \
    BUILDFLAG(IS_CHROMEOS)
    ChromeDeviceAuthenticatorFactory::GetInstance()->SetTestingFactory(
        this, base::BindRepeating([](content::BrowserContext* browser)
                                      -> std::unique_ptr<KeyedService> {
          return std::make_unique<DeviceAuthenticatorProxy>();
        }));
#endif
  }

  // Prefs for incognito profiles are set in CreateIncognitoPrefService().
  SimpleFactoryKey* key = GetProfileKey();
  if (!IsOffTheRecord()) {
    DCHECK(!original_profile_);
    user_prefs::PrefRegistrySyncable* pref_registry =
        static_cast<user_prefs::PrefRegistrySyncable*>(
            prefs_->DeprecatedGetPrefRegistry());
    simple_dependency_manager_->RegisterProfilePrefsForServices(pref_registry);
    browser_context_dependency_manager_->RegisterProfilePrefsForServices(
        pref_registry);
    MigrateObsoleteProfilePrefs(prefs_.get(), GetPath());
    pref_change_registrar_.Init(prefs_.get());
    pref_change_registrar_.Add(
        prefs::kSupervisedUserId,
        base::BindRepeating(&TestingProfile::UpdateSupervisedUserIdInStorage,
                            base::Unretained(this)));
  }

  FullBrowserTransitionManager::Get()->OnProfileCreated(this);

  simple_dependency_manager_->CreateServicesForTest(key);
  browser_context_dependency_manager_->CreateBrowserContextServicesForTest(
      this);
}

void TestingProfile::InitializeProfileType() {
  if (guest_session_) {
    profile_metrics::SetBrowserProfileType(
        this, profile_metrics::BrowserProfileType::kGuest);
    return;
  }

#if !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_ANDROID)
  bool is_system = false;
  if (IsOffTheRecord()) {
    is_system = original_profile_->IsSystemProfile();
  } else {
    ProfileManager* profile_manager = g_browser_process->profile_manager();
    if (profile_manager) {
      is_system = (GetPath() == profile_manager->GetSystemProfilePath());
    }
  }
  if (is_system) {
    profile_metrics::SetBrowserProfileType(
        this, profile_metrics::BrowserProfileType::kSystem);
    return;
  }
#endif  // !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_ANDROID)

  if (IsOffTheRecord()) {
    if (otr_profile_id_ != OTRProfileID::PrimaryID()) {
      profile_metrics::SetBrowserProfileType(
          this, profile_metrics::BrowserProfileType::kOtherOffTheRecordProfile);
      return;
    }

    profile_metrics::SetBrowserProfileType(
        this, enterprise_isolated_mode::IsolatedModeReplacesIncognito(
                  original_profile_)
                  ? profile_metrics::BrowserProfileType::kEnterpriseIsolated
                  : profile_metrics::BrowserProfileType::kIncognito);
    return;
  }

  profile_metrics::SetBrowserProfileType(
      this, profile_metrics::BrowserProfileType::kRegular);
}

void TestingProfile::FinishInit(CreateMode create_mode) {
  ProfileManager* profile_manager = g_browser_process->profile_manager();
  if (profile_manager)
    profile_manager->InitProfileUserPrefs(this);

  if (original_profile_) {
    DCHECK(!delegate_) << "Not expecting a delegate for an OTR profile";
    original_profile_->NotifyOffTheRecordProfileCreated(this);
    return;
  }

  UpdateSupervisedUserIdInStorage();

  if (delegate_) {
    delegate_->OnProfileCreationFinished(this, create_mode,
                                         /*success=*/true,
                                         /*is_new_profile=*/false);
    // `OnProfileCreationFinished()` may synchronously destroy `this`, so do
    // not execute code touching `this` after it.
  }
}

void TestingProfile::UpdateSupervisedUserIdInStorage() {
  if (!GetPrefs()->FindPreference(prefs::kSupervisedUserId)) {
    return;
  }
  ProfileManager* profile_manager = g_browser_process->profile_manager();
  if (!profile_manager) {
    return;
  }
  ProfileAttributesEntry* entry = profile_manager->GetProfileAttributesStorage()
                                      .GetProfileAttributesWithPath(GetPath());
  if (entry) {
    entry->SetSupervisedUserId(GetPrefs()->GetString(prefs::kSupervisedUserId));
  }
}

TestingProfile::~TestingProfile() {
  if (!profile_destruction_callback_.is_null())
    std::move(profile_destruction_callback_).Run();

  // If this profile owns OffTheRecord profiles, tear them down first.
  otr_profiles_.clear();

  // Any objects holding live URLFetchers should be deleted before teardown.
  TemplateURLFetcherFactory::ShutdownForProfile(this);

  MaybeSendDestroyedNotification();

  FullBrowserTransitionManager::Get()->OnProfileDestroyed(this);

  // The SimpleDependencyManager should always be passed after the
  // BrowserContextDependencyManager. This is because the KeyedService
  // instances in the BrowserContextDependencyManager's dependency graph can
  // depend on the ones in the SimpleDependencyManager's graph.
  DependencyManager::PerformInterlockedTwoPhaseShutdown(
      browser_context_dependency_manager_, this, simple_dependency_manager_,
      key_.get());
  key_.reset();

  SimpleKeyMap::GetInstance()->Dissociate(this);

  if (profile_policy_connector_)
    profile_policy_connector_->Shutdown();

  if (user_cloud_policy_manager_)
    user_cloud_policy_manager_->Shutdown();

#if !BUILDFLAG(IS_CHROMEOS)
  if (profile_cloud_policy_manager_) {
    profile_cloud_policy_manager_->Shutdown();
  }
#endif  // !BUILDFLAG(IS_CHROMEOS)

  if (host_content_settings_map_.get())
    host_content_settings_map_->ShutdownOnUIThread();

  // Make sure SharedProtoDatabase doesn't post delayed tasks anymore.
  ForEachLoadedStoragePartition(
      [](content::StoragePartition* storage_partition) {
        if (auto* provider =
                storage_partition->GetProtoDatabaseProviderForTesting()) {
          provider->SetSharedDBDeleteObsoleteDelayForTesting(base::TimeDelta());
        }
      });

  // Shutdown storage partitions before we post a task to delete
  // the resource context.
  ShutdownStoragePartitions();
}

void TestingProfile::SetGuestSession(bool guest) {
  guest_session_ = guest;
  InitializeProfileType();
}

void TestingProfile::SetIsNewProfile(bool is_new_profile) {
  is_new_profile_ = is_new_profile;
}

base::Time TestingProfile::GetCreationTime() const {
  return start_time_;
}

std::unique_ptr<content::ZoomLevelDelegate>
TestingProfile::CreateZoomLevelDelegate(const base::FilePath& partition_path) {
  return std::make_unique<ChromeZoomLevelPrefs>(
      GetPrefs(), GetPath(), partition_path,
      zoom::ZoomEventManager::GetForBrowserContext(this)->GetWeakPtr());
}

scoped_refptr<base::SequencedTaskRunner> TestingProfile::GetIOTaskRunner() {
  return base::SingleThreadTaskRunner::GetCurrentDefault();
}

sync_preferences::TestingPrefServiceSyncable*
TestingProfile::GetTestingPrefService() {
  DCHECK(prefs_);
  DCHECK(testing_prefs_);
  return testing_prefs_;
}

TestingProfile* TestingProfile::AsTestingProfile() {
  return this;
}

std::string TestingProfile::GetProfileUserName() const {
  return profile_name_;
}

void TestingProfile::SetOffTheRecordProfile(
    std::unique_ptr<Profile> otr_profile) {
  DCHECK(otr_profile);
  DCHECK(!IsOffTheRecord());
  DCHECK_EQ(this, otr_profile->GetOriginalProfile());
  otr_profiles_[otr_profile->GetOTRProfileID()] = std::move(otr_profile);
}

Profile* TestingProfile::GetOffTheRecordProfile(
    const OTRProfileID& otr_profile_id,
    bool create_if_needed) {
  if (IsOffTheRecord()) {
    return original_profile_->GetOffTheRecordProfile(otr_profile_id,
                                                     create_if_needed);
  }

  if (!HasOffTheRecordProfile(otr_profile_id)) {
    if (!create_if_needed)
      return nullptr;

#if BUILDFLAG(IS_CHROMEOS)
    if (IsGuestSession()) {
      CHECK_EQ(otr_profile_id, OTRProfileID::PrimaryID());
    }
#endif

    TestingProfile::Builder builder;
    if (IsGuestSession() && otr_profile_id == OTRProfileID::PrimaryID())
      builder.SetGuestSession();
    builder.SetPath(GetPath());
    builder.BuildOffTheRecord(this, otr_profile_id);
    DCHECK(HasOffTheRecordProfile(otr_profile_id));
  }

  return otr_profiles_[otr_profile_id].get();
}

std::vector<Profile*> TestingProfile::GetAllOffTheRecordProfiles() {
  // This matches the implementation of OffTheRecordProfileImpl:
  if (IsOffTheRecord())
    return original_profile_->GetAllOffTheRecordProfiles();

  // This matches the implementation of ProfileImpl:
  std::vector<Profile*> otr_profiles;
  for (auto& otr : otr_profiles_)
    otr_profiles.push_back(otr.second.get());
  return otr_profiles;
}

void TestingProfile::DestroyOffTheRecordProfile(Profile* otr_profile) {
  if (HasOffTheRecordProfile(otr_profile->GetOTRProfileID()))
    otr_profiles_.erase(otr_profile->GetOTRProfileID());
}

bool TestingProfile::HasOffTheRecordProfile(
    const OTRProfileID& otr_profile_id) {
  return otr_profiles_.contains(otr_profile_id);
}

bool TestingProfile::HasAnyOffTheRecordProfile() {
  return !otr_profiles_.empty();
}

Profile* TestingProfile::GetOriginalProfile() {
  if (original_profile_)
    return original_profile_;
  return this;
}

const Profile* TestingProfile::GetOriginalProfile() const {
  if (original_profile_)
    return original_profile_;
  return this;
}

void TestingProfile::SetIsSupervisedProfile(bool is_supervised_profile) {
  if (is_supervised_profile) {
    supervised_user::EnableParentalControls(*GetPrefs());
  } else {
    supervised_user::DisableParentalControls(*GetPrefs());
  }
}

bool TestingProfile::IsChild() const {
  return supervised_user::IsSubjectToParentalControls(*GetPrefs());
}

#if BUILDFLAG(ENABLE_EXTENSIONS)
void TestingProfile::SetExtensionSpecialStoragePolicy(
    scoped_refptr<ExtensionSpecialStoragePolicy>
        extension_special_storage_policy) {
  extension_special_storage_policy_ =
      std::move(extension_special_storage_policy);
}
#endif

ExtensionSpecialStoragePolicy*
TestingProfile::GetExtensionSpecialStoragePolicy() {
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  if (!extension_special_storage_policy_.get()) {
    extension_special_storage_policy_ =
        base::MakeRefCounted<ExtensionSpecialStoragePolicy>(nullptr);
  }
  return extension_special_storage_policy_.get();
#else
  return nullptr;
#endif
}

void TestingProfile::CreateTestingPrefService() {
  DCHECK(!prefs_.get());

  // Construct testing_prefs_ by hand to add the supervised user pref store.
  testing_prefs_ = new sync_preferences::TestingPrefServiceSyncable(
      /*managed_prefs=*/base::MakeRefCounted<TestingPrefStore>(),
      /*supervised_user_prefs=*/
      supervised_user::CreateTestingPrefStore(
          supervised_user::FamilyLinkSettingsServiceFactory::GetForKey(
              key_.get()),
          g_browser_process->device_parental_controls()),
      /*extension_prefs=*/base::MakeRefCounted<TestingPrefStore>(),
      /*user_prefs=*/base::MakeRefCounted<TestingPrefStore>(),
      /*recommended_prefs=*/base::MakeRefCounted<TestingPrefStore>(),
      base::MakeRefCounted<user_prefs::PrefRegistrySyncable>(),
      std::make_unique<PrefNotifierImpl>());
  prefs_.reset(testing_prefs_);
  user_prefs::UserPrefs::Set(this, prefs_.get());
  RegisterUserProfilePrefs(testing_prefs_->registry());
}

void TestingProfile::CreateIncognitoPrefService() {
  DCHECK(original_profile_);
  DCHECK(!testing_prefs_);
  // Simplified version of ProfileImpl::GetOffTheRecordPrefs(). Note this
  // leaves testing_prefs_ unset.
  prefs_ = CreateIncognitoPrefServiceSyncable(original_profile_->prefs_.get(),
                                              nullptr);
  user_prefs::UserPrefs::Set(this, prefs_.get());
}

void TestingProfile::CreateProfilePolicyConnector() {
  schema_registry_service_ = BuildSchemaRegistryServiceForProfile(
      this, policy::Schema(), policy::Schema(), nullptr);

  if (!policy_service_) {
    std::vector<raw_ptr<policy::ConfigurationPolicyProvider, DanglingUntriaged>>
        providers;
    std::unique_ptr<policy::PolicyServiceImpl> policy_service =
        std::make_unique<policy::PolicyServiceImpl>(
            std::move(providers),
            policy::PolicyServiceImpl::ScopeForMetrics::kUser);
    policy_service_ = std::move(policy_service);
  }
  profile_policy_connector_ =
      std::make_unique<policy::ProfilePolicyConnector>();
  profile_policy_connector_->InitForTesting(std::move(policy_service_));
  if (override_policy_connector_is_managed_.has_value())
    profile_policy_connector_->OverrideIsManagedForTesting(
        override_policy_connector_is_managed_.value());
}

PrefService* TestingProfile::GetPrefs() {
  DCHECK(prefs_);
  return prefs_.get();
}

const PrefService* TestingProfile::GetPrefs() const {
  DCHECK(prefs_);
  return prefs_.get();
}

ChromeZoomLevelPrefs* TestingProfile::GetZoomLevelPrefs() {
  return static_cast<ChromeZoomLevelPrefs*>(
      GetDefaultStoragePartition()->GetZoomLevelDelegate());
}

DownloadManagerDelegate* TestingProfile::GetDownloadManagerDelegate() {
  return nullptr;
}

scoped_refptr<network::SharedURLLoaderFactory>
TestingProfile::GetURLLoaderFactory() {
  return url_loader_factory_;
}

content::BrowserPluginGuestManager* TestingProfile::GetGuestManager() {
#if BUILDFLAG(ENABLE_EXTENSIONS)
  return guest_view::GuestViewManager::FromBrowserContext(this);
#else
  return nullptr;
#endif
}

content::PlatformNotificationService*
TestingProfile::GetPlatformNotificationService() {
  return nullptr;
}

content::PushMessagingService* TestingProfile::GetPushMessagingService() {
  return nullptr;
}

content::StorageNotificationService*
TestingProfile::GetStorageNotificationService() {
  return nullptr;
}

bool TestingProfile::IsSameOrParent(Profile* profile) {
  if (this == profile)
    return true;
  return profile && profile->GetOriginalProfile() == this;
}

base::Time TestingProfile::GetStartTime() const {
  return start_time_;
}

ProfileKey* TestingProfile::GetProfileKey() const {
  DCHECK(key_);
  return key_.get();
}

policy::SchemaRegistryService*
TestingProfile::GetPolicySchemaRegistryService() {
  return schema_registry_service_.get();
}

#if BUILDFLAG(IS_CHROMEOS)
void TestingProfile::SetUserCloudPolicyManagerAsh(
    std::unique_ptr<policy::UserCloudPolicyManagerAsh>
        user_cloud_policy_manager) {
  user_cloud_policy_manager_ = std::move(user_cloud_policy_manager);
}

policy::UserCloudPolicyManagerAsh*
TestingProfile::GetUserCloudPolicyManagerAsh() {
  return user_cloud_policy_manager_.get();
}
#else
policy::UserCloudPolicyManager* TestingProfile::GetUserCloudPolicyManager() {
  return user_cloud_policy_manager_.get();
}

policy::ProfileCloudPolicyManager*
TestingProfile::GetProfileCloudPolicyManager() {
  return profile_cloud_policy_manager_.get();
}
#endif  // BUILDFLAG(IS_CHROMEOS)

policy::CloudPolicyManager* TestingProfile::GetCloudPolicyManager() {
  // OffTheRecordProfileImpl delegates to the original profile.
  if (IsOffTheRecord()) {
    return original_profile_->GetCloudPolicyManager();
  }
#if BUILDFLAG(IS_CHROMEOS)
  return GetUserCloudPolicyManagerAsh();
#else
  if (user_cloud_policy_manager_) {
    return GetUserCloudPolicyManager();
  }
  if (profile_cloud_policy_manager_) {
    return GetProfileCloudPolicyManager();
  }
  return nullptr;
#endif
}

policy::ProfilePolicyConnector* TestingProfile::GetProfilePolicyConnector() {
  // This matches OffTheRecordProfileImpl::GetProfilePolicyConnector()
  // implementation.
  if (IsOffTheRecord())
    return original_profile_->GetProfilePolicyConnector();

  return profile_policy_connector_.get();
}

const policy::ProfilePolicyConnector*
TestingProfile::GetProfilePolicyConnector() const {
  // This matches OffTheRecordProfileImpl::GetProfilePolicyConnector()
  // implementation.
  if (IsOffTheRecord())
    return original_profile_->GetProfilePolicyConnector();

  return profile_policy_connector_.get();
}

base::FilePath TestingProfile::last_selected_directory() {
  return last_selected_directory_;
}

void TestingProfile::set_last_selected_directory(const base::FilePath& path) {
  last_selected_directory_ = path;
}

#if BUILDFLAG(IS_CHROMEOS)
void TestingProfile::ChangeAppLocale(const std::string& locale,
                                     AppLocaleChangedVia via) {
  requested_locale_ = locale;
}

ash::ScopedCrosSettingsTestHelper*
TestingProfile::ScopedCrosSettingsTestHelper() {
  return scoped_cros_settings_test_helper_.get();
}
#endif

void TestingProfile::BlockUntilHistoryProcessesPendingRequests() {
  history::HistoryService* history_service =
      HistoryServiceFactory::GetForProfile(this,
                                           ServiceAccessType::EXPLICIT_ACCESS);
  DCHECK(history_service);
  history::BlockUntilHistoryProcessesPendingRequests(history_service);
}

GURL TestingProfile::GetHomePage() {
  return chrome::ChromeUINewTabURLAsGURL();
}

void TestingProfile::SetCreationTimeForTesting(base::Time creation_time) {
  start_time_ = creation_time;
}

#if BUILDFLAG(IS_WIN)
void TestingProfile::AckCrashForTracking() {
  if (profile_load_tracker_) {
    profile_load_tracker_->AckCrashForTracking();
  }
}
#endif

bool TestingProfile::IsSignedIn() {
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(this);
  return identity_manager &&
         identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin);
}

storage::SpecialStoragePolicy* TestingProfile::GetSpecialStoragePolicy() {
#if BUILDFLAG(ENABLE_EXTENSIONS)
  return GetExtensionSpecialStoragePolicy();
#else
  return nullptr;
#endif
}

content::SSLHostStateDelegate* TestingProfile::GetSSLHostStateDelegate() {
  return StatefulSSLHostStateDelegateFactory::GetForProfile(this);
}

content::PermissionControllerDelegate*
TestingProfile::GetPermissionControllerDelegate() {
  return permission_controller_delegate_ ? permission_controller_delegate_.get()
                                         : nullptr;
}

content::ClientHintsControllerDelegate*
TestingProfile::GetClientHintsControllerDelegate() {
  return nullptr;
}

content::BackgroundFetchDelegate* TestingProfile::GetBackgroundFetchDelegate() {
  return BackgroundFetchDelegateFactory::GetForProfile(this);
}

content::BackgroundSyncController*
TestingProfile::GetBackgroundSyncController() {
  return nullptr;
}

content::BrowsingDataRemoverDelegate*
TestingProfile::GetBrowsingDataRemoverDelegate() {
  // TestingProfile contains a real BrowsingDataRemover from BrowserContext.
  // Since ChromeBrowsingDataRemoverDelegate is just a Chrome-specific extension
  // of BrowsingDataRemover, we include it here for consistency.
  //
  // This is not a problem, since ChromeBrowsingDataRemoverDelegate mostly
  // just serves as an interface to deletion mechanisms of various browsing
  // data backends, which are already mocked if considered too heavy-weight
  // for TestingProfile.
  return ChromeBrowsingDataRemoverDelegateFactory::GetForProfile(this);
}

content::OriginTrialsControllerDelegate*
TestingProfile::GetOriginTrialsControllerDelegate() {
  return OriginTrialsFactory::GetForBrowserContext(this);
}

bool TestingProfile::WasCreatedByVersionOrLater(const std::string& version) {
  return true;
}

bool TestingProfile::IsGuestSession() const {
  return profile_metrics::GetBrowserProfileType(this) ==
         profile_metrics::BrowserProfileType::kGuest;
}

bool TestingProfile::IsNewProfile() const {
  return is_new_profile_;
}

TestingProfile::Builder::Builder() = default;

TestingProfile::Builder::Builder(Builder&&) = default;

TestingProfile::Builder& TestingProfile::Builder::operator=(Builder&&) =
    default;

TestingProfile::Builder::~Builder() = default;

TestingProfile::Builder& TestingProfile::Builder::SetPath(
    const base::FilePath& path) {
  path_ = path;
  return *this;
}

#if BUILDFLAG(IS_WIN)
TestingProfile::Builder& TestingProfile::Builder::EnableProfileLoadTracker() {
  profile_load_tracker_enabled_ = true;
  return *this;
}
#endif

TestingProfile::Builder& TestingProfile::Builder::SetDelegate(
    Delegate* delegate) {
  delegate_ = delegate;
  return *this;
}

TestingProfile::Builder& TestingProfile::Builder::SetCreateMode(
    Profile::CreateMode create_mode) {
  create_mode_ = create_mode;
  return *this;
}

#if BUILDFLAG(ENABLE_EXTENSIONS)
TestingProfile::Builder&
TestingProfile::Builder::SetExtensionSpecialStoragePolicy(
    scoped_refptr<ExtensionSpecialStoragePolicy> policy) {
  extension_policy_ = policy;
  return *this;
}
#endif

TestingProfile::Builder& TestingProfile::Builder::SetPrefService(
    std::unique_ptr<sync_preferences::PrefServiceSyncable> prefs) {
  pref_service_ = std::move(prefs);
  return *this;
}

TestingProfile::Builder& TestingProfile::Builder::SetGuestSession() {
  guest_session_ = true;
  return *this;
}

TestingProfile::Builder& TestingProfile::Builder::DisallowBrowserWindows() {
  allows_browser_windows_ = false;
  return *this;
}

TestingProfile::Builder& TestingProfile::Builder::SetIsNewProfile(
    bool is_new_profile) {
  is_new_profile_ = is_new_profile;
  return *this;
}

TestingProfile::Builder& TestingProfile::Builder::SetIsSupervisedProfile() {
  is_supervised_profile_ = true;
  return *this;
}

#if BUILDFLAG(IS_CHROMEOS)
TestingProfile::Builder& TestingProfile::Builder::SetUserCloudPolicyManagerAsh(
    std::unique_ptr<policy::UserCloudPolicyManagerAsh>
        user_cloud_policy_manager) {
  user_cloud_policy_manager_ = std::move(user_cloud_policy_manager);
  return *this;
}
#else
TestingProfile::Builder& TestingProfile::Builder::SetUserCloudPolicyManager(
    std::unique_ptr<policy::UserCloudPolicyManager> user_cloud_policy_manager) {
  DCHECK_EQ(profile_cloud_policy_manager_, nullptr);
  user_cloud_policy_manager_ = std::move(user_cloud_policy_manager);
  return *this;
}

TestingProfile::Builder& TestingProfile::Builder::SetProfileCloudPolicyManager(
    std::unique_ptr<policy::ProfileCloudPolicyManager>
        profile_cloud_policy_manager) {
  DCHECK_EQ(user_cloud_policy_manager_, nullptr);
  profile_cloud_policy_manager_ = std::move(profile_cloud_policy_manager);
  return *this;
}
#endif

TestingProfile::Builder& TestingProfile::Builder::SetPolicyService(
    std::unique_ptr<policy::PolicyService> policy_service) {
  policy_service_ = std::move(policy_service);
  return *this;
}

TestingProfile::Builder& TestingProfile::Builder::SetProfileName(
    const std::string& profile_name) {
  profile_name_ = profile_name;
  return *this;
}

TestingProfile::Builder& TestingProfile::Builder::SetSharedURLLoaderFactory(
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory) {
  url_loader_factory_ = url_loader_factory;
  return *this;
}

TestingProfile::Builder&
TestingProfile::Builder::OverridePolicyConnectorIsManagedForTesting(
    bool is_managed) {
  override_policy_connector_is_managed_ = is_managed;
  return *this;
}

TestingProfile::Builder& TestingProfile::Builder::AddTestingFactory(
    BrowserContextKeyedServiceFactory* service_factory,
    BrowserContextKeyedServiceFactory::TestingFactory testing_factory) {
  testing_factories_.emplace_back(service_factory, std::move(testing_factory));
  return *this;
}

TestingProfile::Builder& TestingProfile::Builder::AddTestingFactory(
    RefcountedBrowserContextKeyedServiceFactory* service_factory,
    RefcountedBrowserContextKeyedServiceFactory::TestingFactory
        testing_factory) {
  testing_factories_.emplace_back(service_factory, std::move(testing_factory));
  return *this;
}

TestingProfile::Builder& TestingProfile::Builder::AddTestingFactories(
    TestingFactories testing_factories) {
  for (auto& item : testing_factories) {
    testing_factories_.push_back(std::move(item));
  }
  return *this;
}

std::unique_ptr<TestingProfile> TestingProfile::Builder::Build() {
  DCHECK(!build_called_);
  build_called_ = true;

#if !BUILDFLAG(IS_CHROMEOS)
  std::variant<std::unique_ptr<policy::UserCloudPolicyManager>,
               std::unique_ptr<policy::ProfileCloudPolicyManager>>
      policy_manager;
  if (user_cloud_policy_manager_) {
    DCHECK(!profile_cloud_policy_manager_);
    policy_manager = std::move(user_cloud_policy_manager_);
  } else {
    policy_manager = std::move(profile_cloud_policy_manager_);
  }
#endif  // !BUILDFLAG(IS_CHROMEOS)
  return std::make_unique<TestingProfile>(
      path_, delegate_, create_mode_,
#if BUILDFLAG(ENABLE_EXTENSIONS)
      extension_policy_,
#endif
      std::move(pref_service_), nullptr, guest_session_,
      allows_browser_windows_, is_new_profile_, is_supervised_profile_,
#if BUILDFLAG(IS_CHROMEOS)
      std::move(user_cloud_policy_manager_),
#else
      std::move(policy_manager),
#endif  // BUILDFLAG(IS_CHROMEOS)
      std::move(policy_service_), std::move(testing_factories_), profile_name_,
      override_policy_connector_is_managed_, nullptr, url_loader_factory_
#if BUILDFLAG(IS_WIN)
      ,
      profile_load_tracker_enabled_
#endif
  );
}

TestingProfile* TestingProfile::Builder::BuildOffTheRecord(
    TestingProfile* original_profile,
    const OTRProfileID& otr_profile_id) {
  DCHECK(!build_called_);
  DCHECK(original_profile);
  build_called_ = true;

  if (original_profile->IsGuestSession()) {
    // Guest Session has only one primary OTR. If your test hits this check, and
    // you think your case is valid use case, please let us know by updating
    // crbug.com/374351946.
    CHECK_EQ(otr_profile_id, OTRProfileID::PrimaryID());
  }

  // Note: Owned by |original_profile|.
  return new TestingProfile(
      path_, delegate_, create_mode_,
#if BUILDFLAG(ENABLE_EXTENSIONS)
      extension_policy_,
#endif
      std::move(pref_service_), original_profile, guest_session_,
      allows_browser_windows_, is_new_profile_, is_supervised_profile_,
      std::move(user_cloud_policy_manager_), std::move(policy_service_),
      std::move(testing_factories_), profile_name_,
      override_policy_connector_is_managed_, &otr_profile_id,
      url_loader_factory_
#if BUILDFLAG(IS_WIN)
      ,
      profile_load_tracker_enabled_
#endif
  );
}

TestingProfile* TestingProfile::Builder::BuildIncognito(
    TestingProfile* original_profile) {
  return BuildOffTheRecord(original_profile, OTRProfileID::PrimaryID());
}
