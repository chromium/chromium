// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/policy/profile_policy_connector.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <ranges>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/browser_switcher/browser_switcher_policy_migrator.h"
#include "chrome/browser/enterprise/util/affiliation.h"
#include "chrome/browser/infobars/confirm_infobar_creation_allowlist.h"
#include "chrome/browser/infobars/simple_alert_infobar_creator.h"
#include "chrome/browser/policy/chrome_browser_policy_connector.h"
#include "components/infobars/content/content_infobar_manager.h"
#include "components/infobars/core/infobar.h"
#include "components/infobars/core/infobar_delegate.h"
#include "components/policy/core/browser/browser_policy_connector.h"
#include "components/policy/core/common/cloud/cloud_policy_core.h"
#include "components/policy/core/common/cloud/cloud_policy_manager.h"
#include "components/policy/core/common/cloud/cloud_policy_store.h"
#include "components/policy/core/common/cloud/machine_level_user_cloud_policy_manager.h"
#include "components/policy/core/common/configuration_policy_provider.h"
#include "components/policy/core/common/local_test_policy_provider.h"
#include "components/policy/core/common/policy_bundle.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_namespace.h"
#include "components/policy/core/common/policy_service_impl.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/core/common/proxy_policy_provider.h"
#include "components/policy/core/common/schema_registry_tracking_policy_provider.h"
#include "components/policy/policy_constants.h"
#include "components/strings/grit/components_strings.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/l10n/l10n_util.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_features.h"
#include "base/hash/hash.h"
#include "base/location.h"
#include "base/strings/strcat.h"
#include "chrome/browser/ash/policy/core/browser_policy_connector_ash.h"
#include "chrome/browser/ash/policy/core/device_cloud_policy_manager_ash.h"
#include "chrome/browser/ash/policy/core/device_local_account.h"
#include "chrome/browser/ash/policy/core/device_local_account_policy_provider.h"
#include "chrome/browser/ash/policy/login/login_profile_policy_provider.h"
#include "chrome/browser/browser_process_platform_part.h"
#include "chrome/browser/policy/restricted_mgs_policy_provider.h"
#include "chromeos/ash/components/demo_mode/utils/demo_session_utils.h"
#include "chromeos/ash/components/settings/cros_settings.h"
#include "components/user_manager/user.h"
#include "components/user_manager/user_manager.h"
#include "components/user_manager/user_type.h"
#endif

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/ui/android/tab_model/tab_model.h"
#include "chrome/browser/ui/android/tab_model/tab_model_list.h"
#else
#include "chrome/browser/infobars/browser_infobar_manager.h"
#include "chrome/browser/infobars/infobar_features.h"
#include "chrome/browser/ui/browser_window/public/browser_collection_observer.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"  // nogncheck crbug.com/40147906
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#endif

namespace policy {

namespace internal {
#if BUILDFLAG(IS_CHROMEOS)
// This class allows observing a |device_wide_policy_service| for policy updates
// during which the |source_policy_provider| has already been initialized.
// It is used to know when propagation of primary user policies proxied to the
// device-wide PolicyService has finished.
class ProxiedPoliciesPropagatedWatcher : PolicyService::ProviderUpdateObserver {
 public:
  ProxiedPoliciesPropagatedWatcher(
      PolicyService* device_wide_policy_service,
      ProxyPolicyProvider* proxy_policy_provider,
      ConfigurationPolicyProvider* source_policy_provider,
      base::OnceClosure proxied_policies_propagated_callback)
      : device_wide_policy_service_(device_wide_policy_service),
        proxy_policy_provider_(proxy_policy_provider),
        source_policy_provider_(source_policy_provider),
        proxied_policies_propagated_callback_(
            std::move(proxied_policies_propagated_callback)) {
    device_wide_policy_service->AddProviderUpdateObserver(this);

    timeout_timer_.Start(
        FROM_HERE, base::Seconds(kProxiedPoliciesPropagationTimeoutInSeconds),
        this,
        &ProxiedPoliciesPropagatedWatcher::OnProviderUpdatePropagationTimedOut);
  }

  ProxiedPoliciesPropagatedWatcher(const ProxiedPoliciesPropagatedWatcher&) =
      delete;
  ProxiedPoliciesPropagatedWatcher& operator=(
      const ProxiedPoliciesPropagatedWatcher&) = delete;
  ~ProxiedPoliciesPropagatedWatcher() override {
    device_wide_policy_service_->RemoveProviderUpdateObserver(this);
  }

  // PolicyService::Observer:
  void OnProviderUpdatePropagated(
      ConfigurationPolicyProvider* provider) override {
    if (!proxied_policies_propagated_callback_) {
      return;
    }
    if (provider != proxy_policy_provider_) {
      return;
    }

    if (!source_policy_provider_->IsInitializationComplete(
            POLICY_DOMAIN_CHROME)) {
      return;
    }

    std::move(proxied_policies_propagated_callback_).Run();
  }

  void OnProviderUpdatePropagationTimedOut() {
    if (!proxied_policies_propagated_callback_) {
      return;
    }
    LOG(WARNING) << "Waiting for proxied policies to propagate timed out.";
    std::move(proxied_policies_propagated_callback_).Run();
  }

 private:
  static constexpr int kProxiedPoliciesPropagationTimeoutInSeconds = 5;

  const raw_ptr<PolicyService> device_wide_policy_service_;
  const raw_ptr<const ProxyPolicyProvider> proxy_policy_provider_;
  const raw_ptr<const ConfigurationPolicyProvider> source_policy_provider_;
  base::OnceClosure proxied_policies_propagated_callback_;
  base::OneShotTimer timeout_timer_;
};
#endif
// Class responsible for showing infobar when test policies are set from
// the chrome://policy/test page
class LocalTestInfoBarVisibilityManager :
#if BUILDFLAG(IS_ANDROID)
    public TabModelObserver
#else
    public BrowserCollectionObserver,
    public TabStripModelObserver
#endif  // BUILDFLAG(IS_ANDROID)
{
 public:
#if BUILDFLAG(IS_ANDROID)
  explicit LocalTestInfoBarVisibilityManager(
      const ConfigurationPolicyProvider* /*local_test_policy_provider*/) {}
#else
  explicit LocalTestInfoBarVisibilityManager(
      const ConfigurationPolicyProvider* local_test_policy_provider)
      : local_test_policy_provider_(local_test_policy_provider) {}
#endif

  LocalTestInfoBarVisibilityManager(const LocalTestInfoBarVisibilityManager&) =
      delete;
  LocalTestInfoBarVisibilityManager& operator=(
      const LocalTestInfoBarVisibilityManager&) = delete;

  ~LocalTestInfoBarVisibilityManager() override {
#if !BUILDFLAG(IS_ANDROID)
    if (use_migrated_infobar_) {
      // A different profile may still be using the browser-global provider.
      // Only an explicit policy revert may hide its global warning.
      StopStartupRetry();
      return;
    }
#endif
    if (infobar_active_) {
      DismissInfobarsForActiveLocalTestPoliciesAllTabs();
    }
  }

#if BUILDFLAG(IS_ANDROID)
  // TabModelObserver
  void DidAddTab(TabAndroid* tab, TabModel::TabLaunchType type) override {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
    if (tab && tab->web_contents()) {
      EnsureInfobarForActiveLocalTestPolicies(tab->web_contents());
    }
  }

  // TabModelObserver
  void DidSelectTab(TabAndroid* tab, TabModel::TabSelectionType type) override {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
    if (tab && tab->web_contents()) {
      EnsureInfobarForActiveLocalTestPolicies(tab->web_contents());
    }
  }
#else
  void OnBrowserCreated(BrowserWindowInterface* browser) override {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
    CHECK(browser);

    if (use_migrated_infobar_ &&
        MaybeShowInfoBar() != ShowInfoBarResult::kRetryLater) {
      return;
    }
    // TODO(crbug.com/452120900): TabStripModel auto-unregistered by dtor
    browser->GetTabStripModel()->AddObserver(this);
  }

  void OnBrowserClosed(BrowserWindowInterface* browser) override {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
    CHECK(browser);

    if (use_migrated_infobar_) {
      // A pending startup attempt must survive an empty browser collection.
      // TabStripModelObserver removes destroyed models automatically.
      return;
    }
    if (GlobalBrowserCollection::GetInstance()->IsEmpty()) {
      browser_collection_observation_.Reset();
    }
  }

  void OnTabStripModelChanged(
      TabStripModel* tab_strip_model,
      const TabStripModelChange& change,
      const TabStripSelectionChange& selection) override {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
    if (use_migrated_infobar_) {
      MaybeShowInfoBar();
      return;
    }
    if (change.type() == TabStripModelChange::kInserted) {
      for (const auto& contents : change.GetInsert()->contents) {
        EnsureInfobarForActiveLocalTestPolicies(contents.contents);
      }
    } else if (change.type() == TabStripModelChange::kRemoved &&
               tab_strip_model->empty()) {
      tab_strip_model->RemoveObserver(this);
    }
  }
#endif  // BUILDFLAG(IS_ANDROID)

  void AddInfobarsForActiveLocalTestPoliciesAllTabs() {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
#if !BUILDFLAG(IS_ANDROID)
    if (use_migrated_infobar_) {
      infobar_active_ = true;
      if (MaybeShowInfoBar() != ShowInfoBarResult::kRetryLater ||
          browser_collection_observation_.IsObserving()) {
        return;
      }
      browser_collection_observation_.Observe(
          GlobalBrowserCollection::GetInstance());
      ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
          [this](BrowserWindowInterface* browser) {
            // TODO(crbug.com/452120900): TabStripModel dtor auto-unregisters.
            browser->GetTabStripModel()->AddObserver(this);
            return true;
          });
      return;
    }
#endif
    if (infobar_active_) {
      return;
    }
#if BUILDFLAG(IS_ANDROID)
    TabModelList::ForEachAll([this](TabModel* model) {
      for (int index = 0; index < model->GetTabCount(); ++index) {
        TabAndroid* tab = model->GetTabAt(index);
        if (tab && tab->web_contents()) {
          EnsureInfobarForActiveLocalTestPolicies(tab->web_contents());
        }
      }
      model->AddObserver(this);
      return true;
    });
#else
    ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
        [this](BrowserWindowInterface* browser) {
          CHECK(browser);

          OnBrowserCreated(browser);

          TabStripModel* const tab_strip_model = browser->GetTabStripModel();
          for (int i = 0; i < tab_strip_model->count(); i++) {
            EnsureInfobarForActiveLocalTestPolicies(
                tab_strip_model->GetWebContentsAt(i));
          }
          return true;
        });
    browser_collection_observation_.Observe(
        GlobalBrowserCollection::GetInstance());
#endif  // BUILDFLAG(IS_ANDROID)
    infobar_active_ = true;
  }

  void EnsureInfobarForActiveLocalTestPolicies(
      content::WebContents* web_contents) {
    infobars::ContentInfoBarManager::CreateForWebContents(web_contents);
    auto* infobar_manager =
        infobars::ContentInfoBarManager::FromWebContents(web_contents);
    if (std::ranges::contains(
            infobar_manager->infobars(),
            infobars::InfoBarDelegate::LOCAL_TEST_POLICIES_APPLIED_INFOBAR,
            &infobars::InfoBar::GetIdentifier)) {
      return;
    }
    CreateSimpleAlertInfoBar(
        ConfirmInfoBarCreationAllowlist::GetPassKeyForMigration(),
        infobar_manager,
        infobars::InfoBarDelegate::LOCAL_TEST_POLICIES_APPLIED_INFOBAR, nullptr,
        l10n_util::GetStringUTF16(IDS_LOCAL_TEST_POLICIES_ENABLED),
        /*auto_expire=*/false, /*should_animate=*/false, /*closeable=*/false,
        /*infobar_priority=*/
        infobars::InfoBarDelegate::InfobarPriority::kLow);
  }

  void DismissInfobarsForActiveLocalTestPoliciesAllTabs() {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
#if !BUILDFLAG(IS_ANDROID)
    if (use_migrated_infobar_) {
      infobar_active_ = false;
      StopStartupRetry();
      // This method is called explicitly when test policies are reverted,
      // never from the migrated helper's destructor.
      if (auto* manager =
              infobars::BrowserInfoBarManager::From(g_browser_process)) {
        manager->Hide(
            infobars::InfoBarDelegate::LOCAL_TEST_POLICIES_APPLIED_INFOBAR);
      }
      return;
    }
#endif
    if (!infobar_active_) {
      return;
    }
#if BUILDFLAG(IS_ANDROID)
    TabModelList::ForEachAll([this](TabModel* model) {
      for (int index = 0; index < model->GetTabCount(); ++index) {
        TabAndroid* tab = model->GetTabAt(index);
        if (tab && tab->web_contents()) {
          DismissInfobarForActiveLocalTestPolicies(tab->web_contents());
        }
      }
      model->RemoveObserver(this);
      return true;
    });
#else
    ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
        [this](BrowserWindowInterface* browser) {
          CHECK(browser);

          browser->GetTabStripModel()->RemoveObserver(this);

          TabStripModel* const tab_strip_model = browser->GetTabStripModel();
          for (int i = 0; i < tab_strip_model->count(); i++) {
            DismissInfobarForActiveLocalTestPolicies(
                tab_strip_model->GetWebContentsAt(i));
          }
          return true;
        });
    browser_collection_observation_.Reset();
#endif  // BUILDFLAG(IS_ANDROID)
    infobar_active_ = false;
  }

  void DismissInfobarForActiveLocalTestPolicies(
      content::WebContents* web_contents) {
    // If the tab has no infobar manager, it cannot be showing the infobar, so
    // there is nothing to dismiss.
    auto* infobar_manager =
        infobars::ContentInfoBarManager::FromWebContents(web_contents);
    if (!infobar_manager) {
      return;
    }
    const auto it = std::ranges::find(
        infobar_manager->infobars(),
        infobars::InfoBarDelegate::LOCAL_TEST_POLICIES_APPLIED_INFOBAR,
        &infobars::InfoBar::GetIdentifier);
    if (it != infobar_manager->infobars().cend()) {
      infobar_manager->RemoveInfoBar(*it);
    }
  }

  base::WeakPtr<LocalTestInfoBarVisibilityManager> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
#if !BUILDFLAG(IS_ANDROID)
  enum class ShowInfoBarResult { kActive, kRetryLater, kCancelled };

  void StopStartupRetry() {
    TabStripModelObserver::StopObservingAll(this);
    browser_collection_observation_.Reset();
  }

  // Only kRetryLater requires continued startup observation. Cancellation also
  // clears infobar_active_.
  ShowInfoBarResult MaybeShowInfoBar() {
    // Another profile may have reverted the browser-global provider while
    // this profile was still waiting for its first active tab.
    if (!infobar_active_ || !local_test_policy_provider_ ||
        !local_test_policy_provider_->is_active()) {
      infobar_active_ = false;
      StopStartupRetry();
      return ShowInfoBarResult::kCancelled;
    }
    if (auto* manager =
            infobars::BrowserInfoBarManager::From(g_browser_process)) {
      constexpr auto kInfoBarId =
          infobars::InfoBarDelegate::LOCAL_TEST_POLICIES_APPLIED_INFOBAR;
      if (manager->IsActiveGlobally(kInfoBarId) ||
          manager->ShowGlobally(kInfoBarId)) {
        // Mirroring now belongs entirely to BrowserInfoBarManager.
        StopStartupRetry();
        return ShowInfoBarResult::kActive;
      }
    }
    return ShowInfoBarResult::kRetryLater;
  }

  // This is the same browser-owned provider used by the profile connector.
  // It outlives the profile/helper; destruction only cancels observations.
  const raw_ptr<const ConfigurationPolicyProvider> local_test_policy_provider_;
  const bool use_migrated_infobar_ = infobars::IsInfoBarMigrated(
      infobars::InfoBarDelegate::LOCAL_TEST_POLICIES_APPLIED_INFOBAR);
#endif
  bool infobar_active_ = false;
#if !BUILDFLAG(IS_ANDROID)
  base::ScopedObservation<GlobalBrowserCollection, BrowserCollectionObserver>
      browser_collection_observation_{this};
#endif  // !BUILDFLAG(IS_ANDROID)
  base::WeakPtrFactory<LocalTestInfoBarVisibilityManager> weak_ptr_factory_{
      this};
};
}  // namespace internal

namespace {

// Runs a task on the UI thread, eagerly if currently on the UI thread (to
// reduce the risk for potential race conditions), else posted to the UI thread.
void RunNowOnOrPostToUIThread(base::OnceClosure task) {
  if (content::BrowserThread::CurrentlyOn(content::BrowserThread::UI)) {
    std::move(task).Run();
  } else {
    content::GetUIThreadTaskRunner({})->PostTask(FROM_HERE, std::move(task));
  }
}

}  // namespace

#if BUILDFLAG(IS_CHROMEOS)
namespace {
// Returns the PolicyService that holds device-wide policies.
PolicyService* GetDeviceWidePolicyService() {
  BrowserPolicyConnectorAsh* browser_policy_connector =
      g_browser_process->platform_part()->browser_policy_connector_ash();
  return browser_policy_connector->GetPolicyService();
}

// Returns the ProxyPolicyProvider which is used to forward primary Profile
// policies into the device-wide PolicyService.
ProxyPolicyProvider* GetProxyPolicyProvider() {
  BrowserPolicyConnectorAsh* browser_policy_connector =
      g_browser_process->platform_part()->browser_policy_connector_ash();
  return browser_policy_connector->GetGlobalUserCloudPolicyProvider();
}

// Returns the hash to identify the caller for investigation.
// To stabilize against unrelated line edits in the file, we drop line number
// from the source of the hash.
uint32_t LocationHash(const base::Location& location) {
  if (!location.has_source_info()) {
    // Use 0 to indicate "missing source info" error.
    return 0;
  }
  return base::PersistentHash(
      base::StrCat({location.function_name(), location.file_name()}));
}

// ProfilePolicyConnector::IsManaged() is equivalent to
// user_manager::User::is_managed().value_or(false) for most cases. This
// function records UMA metrics on other unexpected situations.
void RecordIsManagedCallerForChromeOS(
    const user_manager::User* user,
    const CloudPolicyStore* actual_policy_store,
    base::Location original_caller) {
  if (!user) {
    // This case cannot be replaced with user_->is_managed() and we need to
    // address case-by-case.
    base::UmaHistogramSparse(
        "Ash.RefactoringHint.ProfilePolicyConnectorIsManaged.NonUserProfile",
        LocationHash(original_caller));
    return;
  }

  if (user->IsDeviceLocalAccount()) {
    CHECK(user->is_managed().has_value() && user->is_managed().value());

    // `actual_policy_store` should be non-null.
    // TODO(crbug.com/489635809): Put CHECK(actual_policy_store).
    if (!actual_policy_store || !actual_policy_store->is_managed()) {
      base::UmaHistogramSparse(
          "Ash.RefactoringHint.ProfilePolicyConnectorIsManaged."
          "DeviceLocalAccountUnexpected",
          LocationHash(original_caller));
    } else {
      base::UmaHistogramSparse(
          "Ash.RefactoringHint.ProfilePolicyConnectorIsManaged.Consistent",
          LocationHash(original_caller));
    }
    return;
  }

  // Regular users (UserType::kRegular or UserType::kChild)

  if (!user->is_managed().has_value()) {
    if (!actual_policy_store) {
      // Null actual_policy_store means, the user should be unmanaged and
      // user->is_managed() should have false, which is set on OnProfileAdded().
      // !has_value() means that the call is too early, i.e. before
      // ProfileManagerObserver::OnProfileAdedd().
      base::UmaHistogramSparse(
          "Ash.RefactoringHint.ProfilePolicyConnectorIsManaged."
          "RegularUserEarlyCallUnmanaged",
          LocationHash(original_caller));
    } else if (actual_policy_store->is_managed()) {
      // User should be managed, but User::is_managed_ has not been updated yet.
      // !has_value() means that the call is in between when the policy is set
      // and when UserManager::SetUserPolicyStatus() is called.
      base::UmaHistogramSparse(
          "Ash.RefactoringHint.ProfilePolicyConnectorIsManaged."
          "RegularUserEarlyCallManaged",
          LocationHash(original_caller));
    } else {
      base::UmaHistogramSparse(
          "Ash.RefactoringHint.ProfilePolicyConnectorIsManaged.Consistent",
          LocationHash(original_caller));
    }
    return;
  }

  if (user->is_managed().value()) {
    // `actual_policy_store` should be non-null.
    // TODO(crbug.com/489635809): Put CHECK(actual_policy_store).
    if (!actual_policy_store || !actual_policy_store->is_managed()) {
      base::UmaHistogramSparse(
          "Ash.RefactoringHint.ProfilePolicyConnectorIsManaged."
          "RegularUserUnexpectedUserIsManaged",
          LocationHash(original_caller));
    } else {
      base::UmaHistogramSparse(
          "Ash.RefactoringHint.ProfilePolicyConnectorIsManaged.Consistent",
          LocationHash(original_caller));
    }
  } else {
    if (actual_policy_store && actual_policy_store->is_managed()) {
      base::UmaHistogramSparse(
          "Ash.RefactoringHint.ProfilePolicyConnectorIsManaged."
          "RegularUserUnexpectedProfileIsManaged",
          LocationHash(original_caller));
    } else {
      base::UmaHistogramSparse(
          "Ash.RefactoringHint.ProfilePolicyConnectorIsManaged.Consistent",
          LocationHash(original_caller));
    }
  }
}

}  // namespace
#endif  // BUILDFLAG(IS_CHROMEOS)

ProfilePolicyConnector::ProfilePolicyConnector() = default;

ProfilePolicyConnector::~ProfilePolicyConnector() {
  if (policy_service_) {
    // We should've subscribed by this point, but in case not that's a no-op.
    policy_service_->RemoveObserver(POLICY_DOMAIN_CHROME, this);
  }
}

void ProfilePolicyConnector::Init(
    const user_manager::User* user,
    SchemaRegistry* schema_registry,
    ConfigurationPolicyProvider* configuration_policy_provider,
    const CloudPolicyStore* policy_store,
    policy::ChromeBrowserPolicyConnector* connector,
    bool force_immediate_load) {
  CHECK(!configuration_policy_provider_, base::NotFatalUntil::M162);
  CHECK(!policy_store_, base::NotFatalUntil::M162);
  CHECK(!policy_service_, base::NotFatalUntil::M162);

  configuration_policy_provider_ = configuration_policy_provider;
  policy_store_ = policy_store;

#if BUILDFLAG(IS_CHROMEOS)
  user_ = user;
  auto* browser_policy_connector =
      static_cast<BrowserPolicyConnectorAsh*>(connector);
#else
  CHECK_EQ(nullptr, user, base::NotFatalUntil::M162);
#endif

  ConfigurationPolicyProvider* platform_provider =
      connector->GetPlatformProvider();
  if (platform_provider) {
    AppendPolicyProviderWithSchemaTracking(platform_provider, schema_registry);
  }

#if BUILDFLAG(IS_CHROMEOS)
  if (browser_policy_connector->GetDeviceCloudPolicyManager()) {
    policy_providers_.push_back(
        browser_policy_connector->GetDeviceCloudPolicyManager());
  }
#else
  ConfigurationPolicyProvider* machine_level_user_cloud_policy_provider =
      connector->proxy_policy_provider();
  if (machine_level_user_cloud_policy_provider) {
    policy_providers_.push_back(machine_level_user_cloud_policy_provider);
  }

  if (connector->command_line_policy_provider()) {
    policy_providers_.push_back(connector->command_line_policy_provider());
  }
#endif

  local_test_policy_provider_ = connector->local_test_policy_provider();
  local_test_infobar_visibility_manager_ =
      std::make_unique<internal::LocalTestInfoBarVisibilityManager>(
          local_test_policy_provider_);

  if (configuration_policy_provider) {
    policy_providers_.push_back(configuration_policy_provider);
  }

#if BUILDFLAG(IS_CHROMEOS)
  if (!user) {
    CHECK(schema_registry, base::NotFatalUntil::M162);
    // This case occurs for the signin and the lock screen app profiles.
    special_user_policy_provider_ =
        std::make_unique<LoginProfilePolicyProvider>(
            browser_policy_connector->GetPolicyService());
  } else {
    auto* const manager = user_manager::UserManager::Get();
    // |user| should never be nullptr except for the signin and the lock screen
    // app profile.
    is_primary_user_ = user == manager->GetPrimaryUser();
    is_user_new_ =
        user == manager->GetActiveUser() && manager->IsCurrentUserNew();
    // Note that |DeviceLocalAccountPolicyProvider::Create| returns nullptr when
    // the user supplied is not a device-local account user or not in demo mode.
    std::string user_id = user->GetAccountId().GetUserEmail();
    if (ash::demo_mode::IsDemoAccountSignInEnabled()) {
      std::vector<DeviceLocalAccount> device_local_accounts =
          GetDeviceLocalAccounts(ash::CrosSettings::Get());
      CHECK_EQ(device_local_accounts.size(), 1u);
      user_id = device_local_accounts[0].user_id;
    }

    special_user_policy_provider_ = DeviceLocalAccountPolicyProvider::Create(
        user_id, browser_policy_connector->GetDeviceLocalAccountPolicyService(),
        force_immediate_load);
  }
  if (special_user_policy_provider_) {
    special_user_policy_provider_->Init(schema_registry);
    policy_providers_.push_back(special_user_policy_provider_.get());
  }

  // `RestrictedMGSPolicyProvider::Create()` returns a nullptr when we are not
  // in a Managed Guest Session.
  restricted_mgs_policy_provider = RestrictedMGSPolicyProvider::Create();
  if (restricted_mgs_policy_provider) {
    restricted_mgs_policy_provider->Init(schema_registry);
    policy_providers_.push_back(restricted_mgs_policy_provider.get());
  }
#endif

  std::vector<std::unique_ptr<PolicyMigrator>> migrators;
#if BUILDFLAG(IS_WIN)
  migrators.push_back(
      std::make_unique<browser_switcher::BrowserSwitcherPolicyMigrator>());
#endif

#if BUILDFLAG(IS_CHROMEOS)
  ConfigurationPolicyProvider* user_policy_delegate_candidate =
      configuration_policy_provider ? configuration_policy_provider
                                    : special_user_policy_provider_.get();

  // Only proxy primary user policies to the device_wide policy service if all
  // of the following are true:
  // (*) This ProfilePolicyConnector has been created for the primary user.
  // (*) There is a policy provider for this profile. Note that for unmanaged
  //     users, |user_policy_delegate_candidate| will be nullptr.
  // (*) The ProxyPolicyProvider is actually used by the device-wide policy
  //     service. This may not be the case  e.g. in tests that use
  //     BrowserPolicyConnectorBase::SetPolicyProviderForTesting.
  if (is_primary_user_ && user_policy_delegate_candidate &&
      GetDeviceWidePolicyService()->HasProvider(GetProxyPolicyProvider())) {
    GetProxyPolicyProvider()->SetUnownedDelegate(
        user_policy_delegate_candidate);

    // When proxying primary user policies to the device-wide PolicyService,
    // delay signaling that initialization is complete until the policies have
    // propagated. See CreatePolicyServiceWithInitializationThrottled for
    // details.
    policy_service_ = CreatePolicyServiceWithInitializationThrottled(
        policy_providers_, std::move(migrators),
        user_policy_delegate_candidate);
  } else {
    policy_service_ = std::make_unique<PolicyServiceImpl>(
        policy_providers_, PolicyServiceImpl::ScopeForMetrics::kUser,
        std::move(migrators));
  }
#else   // BUILDFLAG(IS_CHROMEOS)
  policy_service_ = std::make_unique<PolicyServiceImpl>(
      policy_providers_, PolicyServiceImpl::ScopeForMetrics::kUser,
      std::move(migrators));
#endif  // BUILDFLAG(IS_CHROMEOS)

  if (local_test_policy_provider_ && local_test_policy_provider_->is_active()) {
    UseLocalTestPolicyProvider();
  }
  DoPostInit();
}

void ProfilePolicyConnector::InitForTesting(
    std::unique_ptr<PolicyService> service) {
  CHECK(!policy_service_, base::NotFatalUntil::M162);
  policy_service_ = std::move(service);
  DoPostInit();
}

void ProfilePolicyConnector::OverrideIsManagedForTesting(bool is_managed) {
  is_managed_override_ = std::make_unique<bool>(is_managed);
}

void ProfilePolicyConnector::SetPolicyStoreForTesting(
    const CloudPolicyStore* policy_store) {
  policy_store_ = policy_store;
}

void ProfilePolicyConnector::Shutdown() {
#if BUILDFLAG(IS_CHROMEOS)
  if (is_primary_user_) {
    GetProxyPolicyProvider()->SetUnownedDelegate(nullptr);
  }

  if (special_user_policy_provider_) {
    special_user_policy_provider_->Shutdown();
  }
#endif

#if BUILDFLAG(IS_CHROMEOS)
  if (restricted_mgs_policy_provider) {
    restricted_mgs_policy_provider->Shutdown();
  }
#endif

  for (auto& wrapped_policy_provider : wrapped_policy_providers_) {
    wrapped_policy_provider->Shutdown();
  }
}

bool ProfilePolicyConnector::IsManaged(
#if BUILDFLAG(IS_CHROMEOS)
    base::Location caller_location
#endif  // BUILDFLAG(IS_CHROMEOS)
) const {
  if (is_managed_override_) {
    return *is_managed_override_;
  }
  const CloudPolicyStore* actual_policy_store = GetActualPolicyStore();
#if BUILDFLAG(IS_CHROMEOS)
  RecordIsManagedCallerForChromeOS(user_.get(), actual_policy_store,
                                   caller_location);
#endif  // BUILDFLAG(IS_CHROMEOS)
  if (actual_policy_store) {
    return actual_policy_store->is_managed();
  }
  return false;
}

bool ProfilePolicyConnector::IsProfilePolicy(const char* policy_key) const {
  const ConfigurationPolicyProvider* const provider =
      DeterminePolicyProviderForPolicy(policy_key);
  return provider == configuration_policy_provider_;
}

#if BUILDFLAG(IS_CHROMEOS)
void ProfilePolicyConnector::TriggerProxiedPoliciesWaitTimeoutForTesting() {
  CHECK(proxied_policies_propagated_watcher_);
  proxied_policies_propagated_watcher_->OnProviderUpdatePropagationTimedOut();
}
#endif  // BUILDFLAG(IS_CHROMEOS)

base::flat_set<std::string> ProfilePolicyConnector::user_affiliation_ids()
    const {
  if (!user_affiliation_ids_for_testing_.empty()) {
    return user_affiliation_ids_for_testing_;
  }
  auto* store = GetActualPolicyStore();
  if (!store || !store->has_policy()) {
    return {};
  }
  const auto& ids = store->policy()->user_affiliation_ids();
  return {ids.begin(), ids.end()};
}

void ProfilePolicyConnector::SetUserAffiliationIdsForTesting(
    const base::flat_set<std::string>& user_affiliation_ids) {
  user_affiliation_ids_for_testing_ = user_affiliation_ids;
}

void ProfilePolicyConnector::OnPolicyServiceInitialized(PolicyDomain domain) {
  CHECK_EQ(domain, POLICY_DOMAIN_CHROME, base::NotFatalUntil::M162);
  RecordAffiliationMetrics();
}

void ProfilePolicyConnector::DoPostInit() {
  CHECK(policy_service_, base::NotFatalUntil::M162);
  policy_service_->AddObserver(POLICY_DOMAIN_CHROME, this);
}

const CloudPolicyStore* ProfilePolicyConnector::GetActualPolicyStore() const {
  if (policy_store_) {
    return policy_store_;
  }
#if BUILDFLAG(IS_CHROMEOS)
  if (special_user_policy_provider_) {
    // |special_user_policy_provider_| is non-null for device-local accounts,
    // for the login profile, and the lock screen app profile.
    const DeviceCloudPolicyManagerAsh* const device_cloud_policy_manager =
        g_browser_process->platform_part()
            ->browser_policy_connector_ash()
            ->GetDeviceCloudPolicyManager();
    // The device_cloud_policy_manager can be a nullptr in unit tests.
    if (device_cloud_policy_manager) {
      return device_cloud_policy_manager->core()->store();
    }
  }
#endif
  return nullptr;
}

const ConfigurationPolicyProvider*
ProfilePolicyConnector::DeterminePolicyProviderForPolicy(
    const char* policy_key) const {
  const PolicyNamespace chrome_ns(POLICY_DOMAIN_CHROME, "");
  for (const ConfigurationPolicyProvider* provider : policy_providers_) {
    if (provider->policies().Get(chrome_ns).Get(policy_key)) {
      return provider;
    }
  }
  return nullptr;
}

void ProfilePolicyConnector::AppendPolicyProviderWithSchemaTracking(
    ConfigurationPolicyProvider* policy_provider,
    SchemaRegistry* schema_registry) {
  auto wrapped_policy_provider =
      std::make_unique<SchemaRegistryTrackingPolicyProvider>(policy_provider);
  wrapped_policy_provider->Init(schema_registry);
  policy_providers_.push_back(wrapped_policy_provider.get());
  wrapped_policy_providers_.push_back(std::move(wrapped_policy_provider));
}

std::string ProfilePolicyConnector::GetTimeToFirstPolicyLoadMetricSuffix()
    const {
#if BUILDFLAG(IS_CHROMEOS)
  if (!is_primary_user_) {
    // Don't report the metric for secondary users: we're only interested in the
    // delay during the initial load as it blocks any other UX.
    return "";
  }
#endif  // BUILDFLAG(IS_CHROMEOS)

  if (!IsManaged()) {
    return "Unmanaged";
  }

#if BUILDFLAG(IS_CHROMEOS)
  CHECK(user_, base::NotFatalUntil::M162);
  switch (user_->GetType()) {
    case user_manager::UserType::kRegular:
      if (user_manager::UserManager::Get()->IsUserCryptohomeDataEphemeral(
              user_->GetAccountId())) {
        return "Managed.Ephemeral";
      }
      return is_user_new_ ? "Managed.NewPersistent" : "Managed.Existing";
    case user_manager::UserType::kChild:
      return "Child";
    case user_manager::UserType::kPublicAccount:
      return "ManagedGuestSession";
    case user_manager::UserType::kKioskChromeApp:
    case user_manager::UserType::kKioskWebApp:
    case user_manager::UserType::kKioskIWA:
    case user_manager::UserType::kKioskArcvmApp:
      return "Kiosk";
    case user_manager::UserType::kGuest:
      // Don't report the metric in uninteresting or unreachable cases.
      return "";
  }
#else   // BUILDFLAG(IS_CHROMEOS)
  return "Managed";
#endif  // BUILDFLAG(IS_CHROMEOS)
}

void ProfilePolicyConnector::UseLocalTestPolicyProvider() {
  if (IsManaged()) {
    return;
  }
  local_test_policy_provider_->set_active(true);
  policy_service_->UseLocalTestPolicyProvider(local_test_policy_provider_);
  policy_service()->RefreshPolicies(base::DoNothing(),
                                    PolicyFetchReason::kTest);
  UpdateLocalTestInfoBar(/*show=*/true);
}

void ProfilePolicyConnector::RevertUseLocalTestPolicyProvider() {
  local_test_policy_provider_->set_active(false);
  policy_service_->UseLocalTestPolicyProvider(nullptr);
  static_cast<LocalTestPolicyProvider*>(local_test_policy_provider_)
      ->ClearPolicies();
  policy_service()->RefreshPolicies(base::DoNothing(),
                                    PolicyFetchReason::kTest);
  UpdateLocalTestInfoBar(/*show=*/false);
}

bool ProfilePolicyConnector::IsUsingLocalTestPolicyProvider() const {
  return local_test_policy_provider_ &&
         local_test_policy_provider_->is_active();
}

void ProfilePolicyConnector::UpdateLocalTestInfoBar(bool show) {
  if (show) {
    // Another profile may have reverted and hidden the shared warning since
    // this profile last activated it. The helper checks the global state.
    RunNowOnOrPostToUIThread(
        base::BindOnce(&internal::LocalTestInfoBarVisibilityManager::
                           AddInfobarsForActiveLocalTestPoliciesAllTabs,
                       local_test_infobar_visibility_manager_->GetWeakPtr()));
  } else {
    // Reverting the shared provider must hide the global warning even if this
    // profile never needed to show one itself. Legacy dismissal is a no-op
    // when it has no active observers.
    RunNowOnOrPostToUIThread(
        base::BindOnce(&internal::LocalTestInfoBarVisibilityManager::
                           DismissInfobarsForActiveLocalTestPoliciesAllTabs,
                       local_test_infobar_visibility_manager_->GetWeakPtr()));
  }
}

void ProfilePolicyConnector::RecordAffiliationMetrics() {
  const PolicyMap& chrome_policies = policy_service()->GetPolicies(
      policy::PolicyNamespace(policy::POLICY_DOMAIN_CHROME, std::string()));

  base::UmaHistogramBoolean("Enterprise.ProfileAffiliation.IsAffiliated",
                            chrome_policies.IsUserAffiliated());

  if (!chrome_policies.IsUserAffiliated()) {
    const auto reason = enterprise_util::GetUnaffiliatedReason(this);
    base::UmaHistogramEnumeration(
        "Enterprise.ProfileAffiliation.UnaffiliatedReason", reason);
  }

  // base::Unretained is safe because `this` owns the timer.
  management_status_metrics_timer_.Start(
      FROM_HERE, base::Days(7),
      base::BindRepeating(&ProfilePolicyConnector::RecordAffiliationMetrics,
                          base::Unretained(this)));
}

#if BUILDFLAG(IS_CHROMEOS)
std::unique_ptr<PolicyService>
ProfilePolicyConnector::CreatePolicyServiceWithInitializationThrottled(
    const std::vector<raw_ptr<ConfigurationPolicyProvider, DanglingUntriaged>>&
        policy_providers,
    std::vector<std::unique_ptr<PolicyMigrator>> migrators,
    ConfigurationPolicyProvider* user_policy_delegate) {
  CHECK(user_policy_delegate, base::NotFatalUntil::M162);

  auto policy_service = PolicyServiceImpl::CreateWithThrottledInitialization(
      policy_providers, PolicyServiceImpl::ScopeForMetrics::kUser,
      std::move(migrators));

  // base::Unretained is OK for |this| because
  // |proxied_policies_propagated_watcher_| is guaranteed not to call its
  // callback after it has been destroyed. base::Unretained is also OK for
  // |policy_service.get()| because it will be owned by |*this| and is never
  // explicitly destroyed.
  proxied_policies_propagated_watcher_ =
      std::make_unique<internal::ProxiedPoliciesPropagatedWatcher>(
          GetDeviceWidePolicyService(), GetProxyPolicyProvider(),
          user_policy_delegate,
          base::BindOnce(&ProfilePolicyConnector::OnProxiedPoliciesPropagated,
                         base::Unretained(this),
                         base::Unretained(policy_service.get())));
  return std::move(policy_service);
}

void ProfilePolicyConnector::OnProxiedPoliciesPropagated(
    PolicyServiceImpl* policy_service) {
  policy_service->UnthrottleInitialization();
  // Do not delete |proxied_policies_propagated_watcher_| synchronously, as the
  // PolicyService it is observing is expected to be iterating its observer
  // list.
  base::SingleThreadTaskRunner::GetCurrentDefault()->DeleteSoon(
      FROM_HERE, std::move(proxied_policies_propagated_watcher_));
}
#endif

}  // namespace policy
