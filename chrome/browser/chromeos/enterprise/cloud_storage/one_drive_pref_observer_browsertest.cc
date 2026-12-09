// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/chromeos/enterprise/cloud_storage/one_drive_pref_observer.h"

#include <algorithm>
#include <string>
#include <vector>

#include "ash/constants/ash_extension_constants.h"
#include "ash/constants/ash_pref_names.h"
#include "ash/constants/web_app_id_constants.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "chrome/browser/apps/app_service/app_service_proxy.h"
#include "chrome/browser/apps/app_service/app_service_proxy_factory.h"
#include "chrome/browser/apps/intent_helper/preferred_apps_test_util.h"
#include "chrome/browser/extensions/extension_service.h"
#include "chrome/browser/policy/policy_test_utils.h"
#include "chrome/browser/policy/profile_policy_connector.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/browser/web_applications/web_app_install_info.h"
#include "chromeos/ash/experiences/extensions/common/api/odfs_config_private.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/keyed_service/core/dependency_graph.h"
#include "components/keyed_service/core/keyed_service_base_factory.h"
#include "components/policy/policy_constants.h"
#include "components/prefs/pref_service.h"
#include "components/services/app_service/public/cpp/app_types.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/test_utils.h"
#include "extensions/browser/event_router.h"
#include "extensions/browser/extension_event_histogram_value.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/extension_system.h"
#include "extensions/browser/extension_system_provider.h"
#include "extensions/browser/extensions_browser_client.h"
#include "extensions/browser/test_event_router_observer.h"
#include "extensions/common/extension_builder.h"
#include "testing/gmock/include/gmock/gmock.h"

using extensions::api::odfs_config_private::Mount;
using testing::ElementsAreArray;

namespace {
constexpr char kMicrosoft365PWAStartUrl[] =
    "https://www.microsoft365.com/?from=Homescreen";
}  // namespace

namespace chromeos::cloud_storage {

class OneDrivePrefObserverBrowserTest : public policy::PolicyTest {
 public:
  OneDrivePrefObserverBrowserTest() = default;
  ~OneDrivePrefObserverBrowserTest() override = default;

 protected:
  void SetOneDriveMount(const std::string& mount) {
    policy::PolicyMap policies;
    policy::PolicyTest::SetPolicy(
        &policies, policy::key::kMicrosoftOneDriveMount, base::Value(mount));
    provider_.UpdateChromePolicy(policies);
  }

  void SetOneDriveAccountRestrictions(std::vector<std::string> restrictions) {
    base::ListValue restrictions_list;
    for (auto& restriction : restrictions) {
      restrictions_list.Append(std::move(restriction));
    }
    policy::PolicyMap policies;
    policy::PolicyTest::SetPolicy(
        &policies, policy::key::kMicrosoftOneDriveAccountRestrictions,
        base::Value(std::move(restrictions_list)));
    provider_.UpdateChromePolicy(policies);
  }

  bool OneDrivePrefObserverServiceExists() {
    std::vector<raw_ptr<DependencyNode, DanglingUntriaged>> nodes;
    const bool success = BrowserContextDependencyManager::GetInstance()
                             ->GetDependencyGraphForTesting()
                             .GetConstructionOrder(&nodes);
    EXPECT_TRUE(success);
    return std::ranges::contains(
        nodes, "OneDrivePrefObserverFactory",
        [](const DependencyNode* node) -> std::string_view {
          return static_cast<const KeyedServiceBaseFactory*>(node)->name();
        });
  }

  void InstallMicrosoft365() {
    auto m365_app_info =
        web_app::WebAppInstallInfo::CreateWithStartUrlForTesting(
            GURL(kMicrosoft365PWAStartUrl));
    const webapps::AppId m365_app_id =
        web_app::test::InstallWebApp(profile(), std::move(m365_app_info));
    EXPECT_EQ(ash::kMicrosoft365AppId, m365_app_id);
  }

  void CheckMountChangedEvent(const extensions::Event& event,
                              const std::string& expected_mode) {
    EXPECT_EQ(event.event_name,
              extensions::api::odfs_config_private::OnMountChanged::kEventName);
    ASSERT_EQ(1u, event.args().size());
    const base::DictValue* event_dict = event.args().front().GetIfDict();
    ASSERT_TRUE(event_dict);
    const std::string* mode = event_dict->FindString("mode");
    ASSERT_TRUE(mode);
    EXPECT_THAT(*mode, expected_mode);
  }

  void CheckRestrictionChangedEvent(
      const extensions::Event& event,
      const std::vector<std::string>& expected_restrictions) {
    EXPECT_EQ(event.event_name, extensions::api::odfs_config_private::
                                    OnAccountRestrictionsChanged::kEventName);
    ASSERT_EQ(1u, event.args().size());
    const base::DictValue* event_dict = event.args().front().GetIfDict();
    ASSERT_TRUE(event_dict);
    const base::ListValue* restrictions = event_dict->FindList("restrictions");
    ASSERT_TRUE(restrictions);
    EXPECT_THAT(*restrictions, ElementsAreArray(expected_restrictions));
  }

  void CheckM365SupportedLinkDefaultPrefSet(bool value) {
    PrefService* pref_service = profile()->GetPrefs();
    ASSERT_TRUE(pref_service);
    EXPECT_EQ(value, pref_service->GetBoolean(
                         ash::prefs::kM365SupportedLinkDefaultSet));
  }

  void WaitForSupportedLinksPreference(const std::string& app_id,
                                       bool is_preferred_app) {
    auto* proxy = apps::AppServiceProxyFactory::GetForProfile(profile());
    if (proxy->PreferredAppsList().IsPreferredAppForSupportedLinks(app_id) ==
        is_preferred_app) {
      return;
    }
    apps_util::PreferredAppUpdateWaiter waiter(proxy->PreferredAppsList(),
                                               app_id);
    waiter.Wait();
    EXPECT_EQ(
        is_preferred_app,
        proxy->PreferredAppsList().IsPreferredAppForSupportedLinks(app_id));
  }

  Profile* profile() { return browser()->GetProfile(); }

  extensions::ExtensionRegistrar* extension_registrar() {
    return extensions::ExtensionRegistrar::Get(profile());
  }

  const extensions::ExtensionRegistry* extension_registry() {
    return extensions::ExtensionRegistry::Get(profile());
  }

  policy::ProfilePolicyConnector* profile_policy_connector() {
    return browser()->GetProfile()->GetProfilePolicyConnector();
  }
};

IN_PROC_BROWSER_TEST_F(OneDrivePrefObserverBrowserTest,
                       KeyedServiceRegistered) {
  ASSERT_TRUE(OneDrivePrefObserverServiceExists());
}

IN_PROC_BROWSER_TEST_F(OneDrivePrefObserverBrowserTest,
                       OneDriveModeChangedEventTriggered) {
  extensions::EventRouter* event_router =
      extensions::EventRouter::Get(profile());
  extensions::TestEventRouterObserver observer(event_router);

  SetOneDriveMount(ToString(Mount::kAutomated));
  ASSERT_EQ(1u, observer.events().size());
  CheckMountChangedEvent(*observer.events().begin()->second, "automated");
  observer.ClearEvents();

  SetOneDriveMount(ToString(Mount::kAutomated));
  ASSERT_EQ(0u, observer.events().size());

  SetOneDriveMount(ToString(Mount::kAllowed));
  ASSERT_EQ(1u, observer.events().size());
  CheckMountChangedEvent(*observer.events().begin()->second, "allowed");
  observer.ClearEvents();

  SetOneDriveMount(ToString(Mount::kDisallowed));
  ASSERT_EQ(1u, observer.events().size());
  CheckMountChangedEvent(*observer.events().begin()->second, "disallowed");
  observer.ClearEvents();

  SetOneDriveMount(ToString(Mount::kNone));
  ASSERT_EQ(1u, observer.events().size());
  CheckMountChangedEvent(*observer.events().begin()->second, "");
  observer.ClearEvents();
}

IN_PROC_BROWSER_TEST_F(OneDrivePrefObserverBrowserTest,
                       OneDriveAccountRestrictionsChangedEventTriggered) {
  extensions::EventRouter* event_router =
      extensions::EventRouter::Get(profile());
  extensions::TestEventRouterObserver observer(event_router);

  SetOneDriveAccountRestrictions({"https://www.google.com"});
  ASSERT_EQ(1u, observer.events().size());
  CheckRestrictionChangedEvent(*observer.events().begin()->second,
                               {"https://www.google.com"});
  observer.ClearEvents();

  SetOneDriveAccountRestrictions({"https://www.google.com"});
  ASSERT_EQ(0u, observer.events().size());

  SetOneDriveAccountRestrictions(
      {"https://www.google.com", "https://chromium.org"});
  ASSERT_EQ(1u, observer.events().size());
  CheckRestrictionChangedEvent(
      *observer.events().begin()->second,
      {"https://www.google.com", "https://chromium.org"});
  observer.ClearEvents();

  SetOneDriveAccountRestrictions({"common"});
  ASSERT_EQ(1u, observer.events().size());
  CheckRestrictionChangedEvent(*observer.events().begin()->second, {"common"});
  observer.ClearEvents();

  SetOneDriveAccountRestrictions({"abcd1234-1234-1234-1234-1234abcd1234"});
  ASSERT_EQ(1u, observer.events().size());
  CheckRestrictionChangedEvent(*observer.events().begin()->second,
                               {"abcd1234-1234-1234-1234-1234abcd1234"});
  observer.ClearEvents();
}

IN_PROC_BROWSER_TEST_F(OneDrivePrefObserverBrowserTest,
                       OdfsExtensionUninstalledOnDisallowed) {
  profile_policy_connector()->OverrideIsManagedForTesting(true);
  SetOneDriveMount(ToString(Mount::kAutomated));
  scoped_refptr<const extensions::Extension> extension =
      extensions::ExtensionBuilder("Odfs extension")
          .SetID(extension_misc::kODFSExtensionId)
          .Build();
  extension_registrar()->AddExtension(extension.get());
  ASSERT_TRUE(extension_registry()->enabled_extensions().Contains(
      extension_misc::kODFSExtensionId));

  SetOneDriveMount(ToString(Mount::kDisallowed));
  ASSERT_FALSE(extension_registry()->GetExtensionById(
      extension_misc::kODFSExtensionId,
      extensions::ExtensionRegistry::IncludeFlag::EVERYTHING));
}

IN_PROC_BROWSER_TEST_F(OneDrivePrefObserverBrowserTest,
                       UnmanagedOdfsExtensionNotUninstalledOnDisallowed) {
  profile_policy_connector()->OverrideIsManagedForTesting(false);
  SetOneDriveMount(ToString(Mount::kAutomated));
  scoped_refptr<const extensions::Extension> extension =
      extensions::ExtensionBuilder("Odfs extension")
          .SetID(extension_misc::kODFSExtensionId)
          .Build();
  extension_registrar()->AddExtension(extension.get());
  ASSERT_TRUE(extension_registry()->enabled_extensions().Contains(
      extension_misc::kODFSExtensionId));

  SetOneDriveMount(ToString(Mount::kDisallowed));
  ASSERT_TRUE(extension_registry()->GetExtensionById(
      extension_misc::kODFSExtensionId,
      extensions::ExtensionRegistry::IncludeFlag::EVERYTHING));
}

IN_PROC_BROWSER_TEST_F(OneDrivePrefObserverBrowserTest,
                       SetSupportedLinksPreferenceForM365SuccessOnInstall) {
  profile_policy_connector()->OverrideIsManagedForTesting(true);
  SetOneDriveMount(ToString(Mount::kAutomated));
  InstallMicrosoft365();

  WaitForSupportedLinksPreference(ash::kMicrosoft365AppId, true);
  CheckM365SupportedLinkDefaultPrefSet(true);
}

IN_PROC_BROWSER_TEST_F(
    OneDrivePrefObserverBrowserTest,
    PRE_SetSupportedLinksPreferenceForM365SuccessOnAppReadiness) {
  // Install Microsoft365 while Clippy is deactivated, then clear the
  // default-on supported link preference so the main test exercises
  // OneDrivePrefObserver restoring it on startup.
  profile_policy_connector()->OverrideIsManagedForTesting(true);
  SetOneDriveMount(ToString(Mount::kDisallowed));
  InstallMicrosoft365();

  WaitForSupportedLinksPreference(ash::kMicrosoft365AppId, true);
  // TODO(crbug.com/537369804): Replace with a targeted waiter.
  base::RunLoop().RunUntilIdle();
  CheckM365SupportedLinkDefaultPrefSet(false);

  apps_util::RemoveSupportedLinksPreferenceAndWait(profile(),
                                                   ash::kMicrosoft365AppId);

  // Let the main test start with Clippy set to automated.
  SetOneDriveMount(ToString(Mount::kAutomated));

  // TODO(crbug.com/537369804): Replace with a targeted waiter for disk writes.
  content::RunAllTasksUntilIdle();
}

// The Microsoft 365 PWA was installed in the pre-test and its supported link
// preference was cleared to simulate an existing user with Microsoft 365
// already installed before enabling Clippy.
IN_PROC_BROWSER_TEST_F(
    OneDrivePrefObserverBrowserTest,
    SetSupportedLinksPreferenceForM365SuccessOnAppReadiness) {
  WaitForSupportedLinksPreference(ash::kMicrosoft365AppId, true);
  CheckM365SupportedLinkDefaultPrefSet(true);
}

IN_PROC_BROWSER_TEST_F(
    OneDrivePrefObserverBrowserTest,
    PRE_SetSupportedLinksPreferenceForM365DontResetUserActions) {
  auto* proxy = apps::AppServiceProxyFactory::GetForProfile(profile());

  // The supported link preference for M365 is set on the first install
  profile_policy_connector()->OverrideIsManagedForTesting(true);
  SetOneDriveMount(ToString(Mount::kAutomated));
  InstallMicrosoft365();

  WaitForSupportedLinksPreference(ash::kMicrosoft365AppId, true);
  CheckM365SupportedLinkDefaultPrefSet(true);

  // Reset the link preference for M365 before simulating a user logout.
  proxy->RemoveSupportedLinksPreference(ash::kMicrosoft365AppId);
}

// Since the supported links preference was already set once by default in the
// pre test, it should not be set again on session start.
IN_PROC_BROWSER_TEST_F(OneDrivePrefObserverBrowserTest,
                       SetSupportedLinksPreferenceForM365DontResetUserActions) {
  WaitForSupportedLinksPreference(ash::kMicrosoft365AppId, false);
  CheckM365SupportedLinkDefaultPrefSet(true);
}

IN_PROC_BROWSER_TEST_F(OneDrivePrefObserverBrowserTest,
                       SetSupportedLinksPreferenceForM365NoDefaultOnAllowed) {
  profile_policy_connector()->OverrideIsManagedForTesting(true);
  SetOneDriveMount(ToString(Mount::kAllowed));
  InstallMicrosoft365();
  // Default-on PWA link capturing sets M365 as preferred while
  // OneDrivePrefObserver leaves kM365SupportedLinkDefaultSet false.
  WaitForSupportedLinksPreference(ash::kMicrosoft365AppId, true);
  CheckM365SupportedLinkDefaultPrefSet(false);
}

}  // namespace chromeos::cloud_storage
