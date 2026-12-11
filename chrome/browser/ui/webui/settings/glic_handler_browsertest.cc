// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/glic_handler.h"

#include <algorithm>
#include <memory>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>

#include "base/test/gmock_callback_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "build/build_config.h"
#include "build/buildflag.h"
#include "chrome/browser/background/glic/glic_launcher_configuration.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/enterprise/browser_management/management_service_factory.h"
#include "chrome/browser/extensions/api/settings_private/prefs_util.h"
#include "chrome/browser/glic/actor/glic_actor_policy_checker.h"
#include "chrome/browser/glic/glic_enums.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/provider_features.h"
#include "chrome/browser/glic/test_support/glic_test_environment.h"
#include "chrome/browser/glic/test_support/scoped_geic_test_features.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/optimization_guide/core/feature_registry/feature_registration.h"
#include "components/password_manager/core/browser/actor_login/actor_login_permissions_manager.h"
#include "components/policy/core/common/management/scoped_management_service_override_for_testing.h"
#include "components/prefs/pref_service.h"
#include "components/subscription_eligibility/subscription_eligibility_prefs.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/test_web_ui.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/accelerators/global_accelerator_listener/global_accelerator_listener.h"
#include "ui/base/ozone_buildflags.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_OZONE)
#include "ui/ozone/public/ozone_platform.h"
#endif

using testing::_;
using testing::Return;

namespace settings {

class MockActorLoginPermissionsManager
    : public actor_login::ActorLoginPermissionsManager {
 public:
  MOCK_METHOD(void, AddObserver, (Observer*), (override));
  MOCK_METHOD(void, RemoveObserver, (Observer*), (override));
  MOCK_METHOD(void,
              RevokePermission,
              (const std::string&,
               const std::string&,
               base::OnceCallback<void(bool)>),
              (override));
  MOCK_METHOD(void,
              GetAllPermissions,
              (const syncer::SyncService*, GetAllPermissionsResult),
              (override));
};

class GlicHandlerBrowserTest : public InProcessBrowserTest {
 public:
  void SetUpOnMainThread() override {
    web_ui_ = std::make_unique<content::TestWebUI>();
    web_ui_->set_web_contents(
        browser()->GetTabStripModel()->GetActiveWebContents());
    glic_handler_ = std::make_unique<GlicHandler>();
    glic_handler_->SetWebUIForTesting(web_ui_.get());
  }

  void TearDownOnMainThread() override {
    // Disable glic so that the glic_background_mode_manager won't prevent the
    // browser process from closing which causes the test to hang.
    g_browser_process->local_state()->SetBoolean(
        glic::prefs::kGlicLauncherEnabled, false);

    // Destroy the handler before the profile is destroyed to avoid dangling
    // pointers to KeyedServices.
    glic_handler_.reset();
    web_ui_.reset();
  }

  GlicHandler* glic_handler() { return glic_handler_.get(); }
  content::TestWebUI* web_ui() { return web_ui_.get(); }

 protected:
  bool CallBooleanWebUiMessage(const std::string& message,
                               std::string_view callback_id) {
    web_ui()->ClearTrackedCalls();
    web_ui()->ProcessWebUIMessage(GURL(), message,
                                  base::ListValue().Append(callback_id));
    EXPECT_FALSE(web_ui()->call_data().empty());
    if (web_ui()->call_data().empty()) {
      return false;
    }
    const content::TestWebUI::CallData& data = *web_ui()->call_data().back();
    EXPECT_EQ("cr.webUIResponse", data.function_name());
    EXPECT_EQ(callback_id, data.arg1()->GetString());
    EXPECT_TRUE(data.arg2()->GetBool());
    EXPECT_TRUE(data.arg3() && data.arg3()->is_bool());
    if (!data.arg3() || !data.arg3()->is_bool()) {
      return false;
    }
    return data.arg3()->GetBool();
  }

 private:
  glic::GlicTestEnvironment glic_test_environment_;
  std::unique_ptr<GlicHandler> glic_handler_;
  std::unique_ptr<content::TestWebUI> web_ui_;
};

class GlicHandlerConsentBrowserTest : public GlicHandlerBrowserTest {
 public:
  GlicHandlerConsentBrowserTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{features::kGlicActor, {}},
         {features::kGlicActorPolicyControlExemption, {}},
         {features::kGlicWebActuationSetting, {}}},
        /*disabled_features=*/{features::kGlicWebActuationSettingsToggle});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

class GlicHandlerSubscriptionTierBrowserTest : public GlicHandlerBrowserTest {
 public:
  GlicHandlerSubscriptionTierBrowserTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{features::kGlicActor,
          {{features::kGlicActorEligibleTiers.name, "1,2"}}},
         {features::kGlicActorPolicyControlExemption, {}},
         {features::kGlicIgnoreDogfoodClient, {}},
         {features::kGlicWebActuationSetting, {}},
         {features::kGlicWebActuationSettingsToggle, {}}},
        /*disabled_features=*/{
            features::kGlicSubscriptionBenefitsEligibility});
  }

  void SetUpOnMainThread() override {
    GlicHandlerBrowserTest::SetUpOnMainThread();
    browser_management_override_ =
        std::make_unique<policy::ScopedManagementServiceOverrideForTesting>(
            policy::ManagementServiceFactory::GetForProfile(
                browser()->GetProfile()),
            policy::EnterpriseManagementAuthority::NONE);
  }

  void TearDownOnMainThread() override {
    browser_management_override_.reset();
    GlicHandlerBrowserTest::TearDownOnMainThread();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<policy::ScopedManagementServiceOverrideForTesting>
      browser_management_override_;
};

class GlicHandlerExperimentalTriggeringDisabledBrowserTest
    : public GlicHandlerConsentBrowserTest {
 public:
  GlicHandlerExperimentalTriggeringDisabledBrowserTest() {
    feature_list_.InitAndDisableFeature(features::kGlicExperimentalTriggering);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

class GlicHandlerExperimentalTriggeringBrowserTest
    : public GlicHandlerConsentBrowserTest {
 public:
  GlicHandlerExperimentalTriggeringBrowserTest() {
    feature_list_.InitWithFeatures({features::kGlicExperimentalTriggering}, {});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// TODO(crbug.com/388101855): Remove buildflag when GlobalAcceleratorListener
// supports Linux Wayland.
IN_PROC_BROWSER_TEST_F(GlicHandlerBrowserTest, UpdateShortcutSuspension) {
#if BUILDFLAG(IS_OZONE)
  if (::ui::OzonePlatform::RunningOnWaylandForTest()) {
    GTEST_SKIP() << "GlobalAcceleratorListener doesn't support Linux Wayland";
  }
#endif
  auto* const global_accelerator_listener =
      ui::GlobalAcceleratorListener::GetInstance();
  EXPECT_FALSE(global_accelerator_listener->IsShortcutHandlingSuspended());

  glic_handler()->HandleSetShortcutSuspensionState(
      base::ListValue().Append(true));
  EXPECT_TRUE(global_accelerator_listener->IsShortcutHandlingSuspended());

  glic_handler()->HandleSetShortcutSuspensionState(
      base::ListValue().Append(false));
  EXPECT_FALSE(global_accelerator_listener->IsShortcutHandlingSuspended());
}

IN_PROC_BROWSER_TEST_F(GlicHandlerBrowserTest, UpdateGlicShortcut) {
  const ui::Accelerator invalid_shortcut(ui::VKEY_A, ui::EF_NONE);
  glic_handler()->HandleSetGlicShortcut(
      base::ListValue()
          .Append("callback_id")
          .Append(ui::Command::AcceleratorToString(invalid_shortcut)));
  ui::Accelerator saved_hotkey =
      glic::GlicLauncherConfiguration::GetToggleHotkey();
  EXPECT_EQ(ui::VKEY_UNKNOWN, saved_hotkey.key_code());
  EXPECT_EQ(ui::EF_NONE, saved_hotkey.modifiers());

  const ui::Accelerator valid_shortcut(ui::VKEY_A, ui::EF_CONTROL_DOWN);
  glic_handler()->HandleSetGlicShortcut(
      base::ListValue()
          .Append("callback_id")
          .Append(ui::Command::AcceleratorToString(valid_shortcut)));
  saved_hotkey = glic::GlicLauncherConfiguration::GetToggleHotkey();
  EXPECT_EQ(valid_shortcut.key_code(), saved_hotkey.key_code());
  EXPECT_EQ(valid_shortcut.modifiers(), saved_hotkey.modifiers());
}

IN_PROC_BROWSER_TEST_F(GlicHandlerBrowserTest, OnHotkeyScopeSettingsChange) {
  base::HistogramTester histogram_tester;

  // Test when default is global:
  g_browser_process->local_state()->SetInteger(
      glic::prefs::kGlicDefaultHotkeyScope,
      std::to_underlying(glic::prefs::DefaultHotkeyScope::kGlobal));

  glic_handler()->HandleOnHotkeyScopeSettingsChange(
      base::ListValue().Append(false));
  histogram_tester.ExpectUniqueSample(
      "Glic.Preferences.HotkeyScopeChange",
      glic::GlicHotkeyScopeChange::kDefaultGlobalToLocal, 1);

  glic_handler()->HandleOnHotkeyScopeSettingsChange(
      base::ListValue().Append(true));
  histogram_tester.ExpectBucketCount(
      "Glic.Preferences.HotkeyScopeChange",
      glic::GlicHotkeyScopeChange::kDefaultGlobalToGlobal, 1);

  // Test when default is local:
  g_browser_process->local_state()->SetInteger(
      glic::prefs::kGlicDefaultHotkeyScope,
      std::to_underlying(glic::prefs::DefaultHotkeyScope::kLocal));

  glic_handler()->HandleOnHotkeyScopeSettingsChange(
      base::ListValue().Append(true));
  histogram_tester.ExpectBucketCount(
      "Glic.Preferences.HotkeyScopeChange",
      glic::GlicHotkeyScopeChange::kDefaultLocalToGlobal, 1);

  glic_handler()->HandleOnHotkeyScopeSettingsChange(
      base::ListValue().Append(false));
  histogram_tester.ExpectBucketCount(
      "Glic.Preferences.HotkeyScopeChange",
      glic::GlicHotkeyScopeChange::kDefaultLocalToLocal, 1);

  // Test when default is not migrated:
  g_browser_process->local_state()->SetInteger(
      glic::prefs::kGlicDefaultHotkeyScope,
      std::to_underlying(glic::prefs::DefaultHotkeyScope::kNotMigrated));

  glic_handler()->HandleOnHotkeyScopeSettingsChange(
      base::ListValue().Append(true));
  histogram_tester.ExpectBucketCount("Glic.Preferences.HotkeyScopeChange",
                                     glic::GlicHotkeyScopeChange::kNotMigrated,
                                     1);

  glic_handler()->HandleOnHotkeyScopeSettingsChange(
      base::ListValue().Append(false));
  histogram_tester.ExpectBucketCount("Glic.Preferences.HotkeyScopeChange",
                                     glic::GlicHotkeyScopeChange::kNotMigrated,
                                     2);
}

IN_PROC_BROWSER_TEST_F(GlicHandlerBrowserTest, OnHotkeyCleared) {
  base::HistogramTester histogram_tester;

  // Default Global, Global Scope Enabled:
  g_browser_process->local_state()->SetInteger(
      glic::prefs::kGlicDefaultHotkeyScope,
      std::to_underlying(glic::prefs::DefaultHotkeyScope::kGlobal));
  g_browser_process->local_state()->SetBoolean(
      glic::prefs::kGlicHotkeyGlobalScopeEnabled, true);

  // Setting a non-empty shortcut should not record HotkeyCleared:
  glic_handler()->HandleSetGlicShortcut(
      base::ListValue().Append("callback_id").Append("Ctrl+A"));
  histogram_tester.ExpectTotalCount("Glic.Preferences.HotkeyCleared", 0);

  glic_handler()->HandleSetGlicShortcut(
      base::ListValue().Append("callback_id").Append(""));
  histogram_tester.ExpectUniqueSample(
      "Glic.Preferences.HotkeyCleared",
      glic::GlicHotkeyCleared::kDefaultGlobalWithGlobalScope, 1);

  // Clearing when already empty should not record an extra sample:
  glic_handler()->HandleSetGlicShortcut(
      base::ListValue().Append("callback_id").Append(""));
  histogram_tester.ExpectTotalCount("Glic.Preferences.HotkeyCleared", 1);

  // Default Global, Local Scope Enabled:
  glic_handler()->HandleSetGlicShortcut(
      base::ListValue().Append("callback_id").Append("Ctrl+A"));
  g_browser_process->local_state()->SetBoolean(
      glic::prefs::kGlicHotkeyGlobalScopeEnabled, false);
  glic_handler()->HandleSetGlicShortcut(
      base::ListValue().Append("callback_id").Append(""));
  histogram_tester.ExpectBucketCount(
      "Glic.Preferences.HotkeyCleared",
      glic::GlicHotkeyCleared::kDefaultGlobalWithLocalScope, 1);

  // Default Local, Global Scope Enabled:
  glic_handler()->HandleSetGlicShortcut(
      base::ListValue().Append("callback_id").Append("Ctrl+A"));
  g_browser_process->local_state()->SetInteger(
      glic::prefs::kGlicDefaultHotkeyScope,
      std::to_underlying(glic::prefs::DefaultHotkeyScope::kLocal));
  g_browser_process->local_state()->SetBoolean(
      glic::prefs::kGlicHotkeyGlobalScopeEnabled, true);
  glic_handler()->HandleSetGlicShortcut(
      base::ListValue().Append("callback_id").Append(""));
  histogram_tester.ExpectBucketCount(
      "Glic.Preferences.HotkeyCleared",
      glic::GlicHotkeyCleared::kDefaultLocalWithGlobalScope, 1);

  // Default Local, Local Scope Enabled:
  glic_handler()->HandleSetGlicShortcut(
      base::ListValue().Append("callback_id").Append("Ctrl+A"));
  g_browser_process->local_state()->SetBoolean(
      glic::prefs::kGlicHotkeyGlobalScopeEnabled, false);
  glic_handler()->HandleSetGlicShortcut(
      base::ListValue().Append("callback_id").Append(""));
  histogram_tester.ExpectBucketCount(
      "Glic.Preferences.HotkeyCleared",
      glic::GlicHotkeyCleared::kDefaultLocalWithLocalScope, 1);

  // Not migrated (kGlicHotkeyLocalScope disabled), launcher disabled should not
  // record:
  glic_handler()->HandleSetGlicShortcut(
      base::ListValue().Append("callback_id").Append("Ctrl+A"));
  g_browser_process->local_state()->SetInteger(
      glic::prefs::kGlicDefaultHotkeyScope,
      std::to_underlying(glic::prefs::DefaultHotkeyScope::kNotMigrated));
  g_browser_process->local_state()->SetBoolean(
      glic::prefs::kGlicLauncherEnabled, false);
  glic_handler()->HandleSetGlicShortcut(
      base::ListValue().Append("callback_id").Append(""));
  histogram_tester.ExpectTotalCount("Glic.Preferences.HotkeyCleared", 4);

  // Not migrated (kGlicHotkeyLocalScope disabled), launcher enabled:
  glic_handler()->HandleSetGlicShortcut(
      base::ListValue().Append("callback_id").Append("Ctrl+A"));
  g_browser_process->local_state()->SetBoolean(
      glic::prefs::kGlicLauncherEnabled, true);
  glic_handler()->HandleSetGlicShortcut(
      base::ListValue().Append("callback_id").Append(""));
  histogram_tester.ExpectBucketCount(
      "Glic.Preferences.HotkeyCleared",
      glic::GlicHotkeyCleared::kDefaultGlobalWithGlobalScope, 2);
}

IN_PROC_BROWSER_TEST_F(GlicHandlerBrowserTest, GetActorLoginPermissions) {
  glic_handler()->AllowJavascript();

  auto mock_manager =
      std::make_unique<testing::NiceMock<MockActorLoginPermissionsManager>>();
  password_manager::ActorLoginPermission permission;
  permission.domain_info.signon_realm = "example.com";
  permission.username = u"user";
  permission.domain_info.name = "Example";
  permission.favicon_url = GURL("http://example.com/favicon.ico");
  EXPECT_CALL(*mock_manager, GetAllPermissions)
      .WillOnce(base::test::RunOnceCallback<1>(
          base::flat_set<password_manager::ActorLoginPermission>{permission}));

  glic_handler()->observation_.Reset();
  glic_handler()->actor_login_permissions_manager_ = std::move(mock_manager);
  glic_handler()->observation_.Observe(
      glic_handler()->actor_login_permissions_manager_.get());

  base::ListValue args;
  args.Append("callback-id");
  glic_handler()->HandleGetActorLoginPermissions(args);

  const content::TestWebUI::CallData& data = *web_ui()->call_data().back();
  EXPECT_EQ("cr.webUIResponse", data.function_name());
  EXPECT_EQ("callback-id", data.arg1()->GetString());
  EXPECT_TRUE(data.arg2()->GetBool());
  const base::ListValue& result = data.arg3()->GetList();
  ASSERT_EQ(1u, result.size());
  const base::DictValue& permission_dict = result[0].GetDict();
  EXPECT_EQ("example.com", *permission_dict.FindString("signonRealm"));
}

IN_PROC_BROWSER_TEST_F(GlicHandlerBrowserTest,
                       ToggleActorLoginPermissionsObservation) {
  glic_handler()->AllowJavascript();
  EXPECT_FALSE(glic_handler()->observation_.IsObserving());

  base::ListValue start_args;
  glic_handler()->HandleStartObservingActorLoginPermissions(start_args);
  EXPECT_TRUE(glic_handler()->observation_.IsObserving());

  base::ListValue stop_args;
  glic_handler()->HandleStopObservingActorLoginPermissions(stop_args);
  EXPECT_FALSE(glic_handler()->observation_.IsObserving());
}

IN_PROC_BROWSER_TEST_F(GlicHandlerBrowserTest,
                       RevokeActorLoginPermissionSucceeded) {
  glic_handler()->AllowJavascript();

  auto mock_manager =
      std::make_unique<testing::NiceMock<MockActorLoginPermissionsManager>>();
  EXPECT_CALL(*mock_manager, RevokePermission("example.com", "user", _))
      .WillOnce([](const std::string&, const std::string&,
                   base::OnceCallback<void(bool)> callback) {
        std::move(callback).Run(true);
      });

  glic_handler()->observation_.Reset();
  glic_handler()->actor_login_permissions_manager_ = std::move(mock_manager);
  glic_handler()->observation_.Observe(
      glic_handler()->actor_login_permissions_manager_.get());

  base::ListValue args;
  args.Append("callback-id");
  args.Append("example.com");
  args.Append("user");
  glic_handler()->HandleRevokeActorLoginPermission(args);

  const content::TestWebUI::CallData& data = *web_ui()->call_data().back();
  EXPECT_EQ("cr.webUIResponse", data.function_name());
  EXPECT_EQ("callback-id", data.arg1()->GetString());
  // promise resolved successfully
  EXPECT_TRUE(data.arg2()->GetBool());
  // boolean true returned by RevokePermission
  EXPECT_TRUE(data.arg3()->GetBool());
}

IN_PROC_BROWSER_TEST_F(GlicHandlerBrowserTest,
                       RevokeActorLoginPermissionFailed) {
  glic_handler()->AllowJavascript();

  auto mock_manager =
      std::make_unique<testing::NiceMock<MockActorLoginPermissionsManager>>();
  EXPECT_CALL(*mock_manager, RevokePermission("example.com", "user", _))
      .WillOnce([](const std::string&, const std::string&,
                   base::OnceCallback<void(bool)> callback) {
        std::move(callback).Run(false);
      });

  glic_handler()->observation_.Reset();
  glic_handler()->actor_login_permissions_manager_ = std::move(mock_manager);
  glic_handler()->observation_.Observe(
      glic_handler()->actor_login_permissions_manager_.get());

  base::ListValue args;
  args.Append("callback-id");
  args.Append("example.com");
  args.Append("user");
  glic_handler()->HandleRevokeActorLoginPermission(args);

  const content::TestWebUI::CallData& data = *web_ui()->call_data().back();
  EXPECT_EQ("cr.webUIResponse", data.function_name());
  EXPECT_EQ("callback-id", data.arg1()->GetString());
  // promise resolved successfully
  EXPECT_TRUE(data.arg2()->GetBool());
  // boolean false returned by RevokePermission
  EXPECT_FALSE(data.arg3()->GetBool());
}

IN_PROC_BROWSER_TEST_F(GlicHandlerBrowserTest, GetWebActuationEnabled) {
  glic_handler()->AllowJavascriptForTesting();

  glic::GlicKeyedService::Get(browser()->GetProfile())
      ->enabling()
      .SetUserEnabledActuationOnWeb(true);

  base::ListValue args;
  args.Append("callback-id");
  glic_handler()->HandleGetWebActuationEnabled(args);

  const content::TestWebUI::CallData& data = *web_ui()->call_data().back();
  EXPECT_EQ("cr.webUIResponse", data.function_name());
  EXPECT_EQ("callback-id", data.arg1()->GetString());
  EXPECT_TRUE(data.arg2()->GetBool());
  EXPECT_TRUE(data.arg3()->GetBool());
}

IN_PROC_BROWSER_TEST_F(GlicHandlerBrowserTest, SetWebActuationEnabled) {
  glic_handler()->AllowJavascriptForTesting();

  glic::GlicKeyedService::Get(browser()->GetProfile())
      ->enabling()
      .SetExperimentalTriggeringEnabled(true);

  base::ListValue args;
  args.Append(true);
  glic_handler()->HandleSetWebActuationEnabled(args);

  EXPECT_TRUE(glic::GlicKeyedService::Get(browser()->GetProfile())
                  ->enabling()
                  .GetUserEnabledActuationOnWeb());
  EXPECT_TRUE(glic::GlicKeyedService::Get(browser()->GetProfile())
                  ->enabling()
                  .GetExperimentalTriggeringEnabled());

  base::ListValue args2;
  args2.Append(false);
  glic_handler()->HandleSetWebActuationEnabled(args2);

  EXPECT_FALSE(glic::GlicKeyedService::Get(browser()->GetProfile())
                   ->enabling()
                   .GetUserEnabledActuationOnWeb());
  EXPECT_FALSE(glic::GlicKeyedService::Get(browser()->GetProfile())
                   ->enabling()
                   .GetExperimentalTriggeringEnabled());
}

IN_PROC_BROWSER_TEST_F(GlicHandlerConsentBrowserTest,
                       GetWebActuationToggleVisibility_ConsentAccepted) {
  glic::GlicKeyedService::Get(browser()->GetProfile())
      ->enabling()
      .SetUserEnabledActuationOnWeb(true);

  glic_handler()->HandleGetWebActuationToggleVisibility(
      base::ListValue().Append("callback_id"));

  const content::TestWebUI::CallData& data = *web_ui()->call_data().back();
  EXPECT_EQ("cr.webUIResponse", data.function_name());
  EXPECT_EQ("callback_id", data.arg1()->GetString());
  EXPECT_TRUE(data.arg3()->GetBool());
}

IN_PROC_BROWSER_TEST_F(GlicHandlerConsentBrowserTest,
                       GetWebActuationToggleVisibility_ConsentNotAccepted) {
  glic_handler()->HandleGetWebActuationToggleVisibility(
      base::ListValue().Append("callback_id"));

  const content::TestWebUI::CallData& data = *web_ui()->call_data().back();
  EXPECT_EQ("cr.webUIResponse", data.function_name());
  EXPECT_EQ("callback_id", data.arg1()->GetString());
  EXPECT_FALSE(data.arg3()->GetBool());
}

IN_PROC_BROWSER_TEST_F(
    GlicHandlerSubscriptionTierBrowserTest,
    GetWebActuationToggleVisibility_SubscriptionTierIneligible) {
  browser()->GetProfile()->GetPrefs()->SetInteger(
      subscription_eligibility::prefs::kAiSubscriptionTier, 0);

  glic_handler()->HandleGetWebActuationToggleVisibility(
      base::ListValue().Append("callback_id"));

  const content::TestWebUI::CallData& data = *web_ui()->call_data().back();
  EXPECT_EQ("cr.webUIResponse", data.function_name());
  EXPECT_EQ("callback_id", data.arg1()->GetString());
  EXPECT_FALSE(data.arg3()->GetBool());
}

IN_PROC_BROWSER_TEST_F(
    GlicHandlerSubscriptionTierBrowserTest,
    GetWebActuationToggleVisibility_SubscriptionTierEligible) {
  browser()->GetProfile()->GetPrefs()->SetInteger(
      subscription_eligibility::prefs::kAiSubscriptionTier, 1);

  glic_handler()->HandleGetWebActuationToggleVisibility(
      base::ListValue().Append("callback_id"));

  const content::TestWebUI::CallData& data = *web_ui()->call_data().back();
  EXPECT_EQ("cr.webUIResponse", data.function_name());
  EXPECT_EQ("callback_id", data.arg1()->GetString());
  EXPECT_TRUE(data.arg3()->GetBool());
}

IN_PROC_BROWSER_TEST_F(
    GlicHandlerSubscriptionTierBrowserTest,
    FireWebActuationToggleVisibilityChanged_SubscriptionTierBecomesEligible) {
  browser()->GetProfile()->GetPrefs()->SetInteger(
      subscription_eligibility::prefs::kAiSubscriptionTier, 0);
  glic_handler()->AllowJavascript();
  web_ui()->ClearTrackedCalls();
  browser()->GetProfile()->GetPrefs()->SetInteger(
      subscription_eligibility::prefs::kAiSubscriptionTier, 1);

  glic_handler()->FireWebActuationToggleVisibilityChanged();

  ASSERT_FALSE(web_ui()->call_data().empty());
  const content::TestWebUI::CallData& data = *web_ui()->call_data().back();
  EXPECT_EQ("cr.webUIListenerCallback", data.function_name());
  EXPECT_EQ("glic-web-actuation-toggle-visibility-changed",
            data.arg1()->GetString());
  EXPECT_TRUE(data.arg2()->GetBool());
}

IN_PROC_BROWSER_TEST_F(
    GlicHandlerConsentBrowserTest,
    FireWebActuationToggleVisibilityChanged_ConsentAccepted) {
  glic::GlicKeyedService::Get(browser()->GetProfile())
      ->enabling()
      .SetUserEnabledActuationOnWeb(false);
  glic_handler()->AllowJavascript();
  web_ui()->ClearTrackedCalls();
  glic::GlicKeyedService::Get(browser()->GetProfile())
      ->enabling()
      .SetUserEnabledActuationOnWeb(true);

  glic_handler()->FireWebActuationToggleVisibilityChanged();

  ASSERT_FALSE(web_ui()->call_data().empty());
  const content::TestWebUI::CallData& data = *web_ui()->call_data().back();
  EXPECT_EQ("cr.webUIListenerCallback", data.function_name());
  EXPECT_EQ("glic-web-actuation-toggle-visibility-changed",
            data.arg1()->GetString());
  EXPECT_TRUE(data.arg2()->GetBool());
}

IN_PROC_BROWSER_TEST_F(
    GlicHandlerExperimentalTriggeringDisabledBrowserTest,
    ShouldShowExperimentalTriggeringToggle_FeatureFlagDisabled) {
  auto& enabling =
      glic::GlicKeyedService::Get(browser()->GetProfile())->enabling();
  enabling.SetUserEnabledActuationOnWeb(true);
  enabling.SetExperimentalTriggeringEnabled(true);

  EXPECT_FALSE(GlicHandler::ShouldShowExperimentalTriggeringToggle(
      browser()->GetProfile()));
}

IN_PROC_BROWSER_TEST_F(
    GlicHandlerExperimentalTriggeringBrowserTest,
    ShouldShowExperimentalTriggeringToggle_FeatureFlagEnabled) {
  // When both features are enabled and user has consented to Web Actuation:
  glic::GlicKeyedService::Get(browser()->GetProfile())
      ->enabling()
      .SetUserEnabledActuationOnWeb(true);

  // 1. If the experimental triggering preference is at its default value,
  // ShouldShowExperimentalTriggeringToggle should return false.
  EXPECT_FALSE(GlicHandler::ShouldShowExperimentalTriggeringToggle(
      browser()->GetProfile()));

  // 2. If the experimental triggering preference has been modified (not
  // default), ShouldShowExperimentalTriggeringToggle should return true.
  glic::GlicKeyedService::Get(browser()->GetProfile())
      ->enabling()
      .SetExperimentalTriggeringEnabled(true);
  EXPECT_TRUE(GlicHandler::ShouldShowExperimentalTriggeringToggle(
      browser()->GetProfile()));
}

// Tests enterprise policy detection for web actuation.
class GlicHandlerEnterpriseDisabledBrowserTest : public GlicHandlerBrowserTest {
 public:
  GlicHandlerEnterpriseDisabledBrowserTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{features::kGlicWebActuationSetting, {}},
         {features::kGlicActor,
          {{features::kGlicActorEligibleTiers.name, "1"}}}},
        /*disabled_features=*/{});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Missing subscription tier must not be treated as an enterprise policy block.
IN_PROC_BROWSER_TEST_F(GlicHandlerEnterpriseDisabledBrowserTest,
                       IsWebActuationDisabledForEnterprise_TierIneligible) {
  Profile* profile = browser()->GetProfile();
  profile->GetPrefs()->SetInteger(
      subscription_eligibility::prefs::kAiSubscriptionTier, 0);

  auto* glic_service = glic::GlicKeyedService::Get(profile);
  ASSERT_TRUE(glic_service->HasActorPolicyChecker());
  ASSERT_FALSE(glic_service->actor_policy_checker().CanActOnWeb());
  ASSERT_NE(glic_service->actor_policy_checker().CannotActOnWebReason(),
            glic::GlicActorPolicyChecker::CannotActReason::kDisabledByPolicy);

  EXPECT_FALSE(GlicHandler::IsWebActuationDisabledForEnterprise(profile));
}

IN_PROC_BROWSER_TEST_F(GlicHandlerEnterpriseDisabledBrowserTest,
                       IsWebActuationDisabledForEnterprise_DisabledByPolicy) {
  Profile* profile = browser()->GetProfile();
  policy::ScopedManagementServiceOverrideForTesting browser_management(
      policy::ManagementServiceFactory::GetForProfile(profile),
      policy::EnterpriseManagementAuthority::CLOUD_DOMAIN);

  // Writing the policy pref triggers the policy checker to recompute.
  profile->GetPrefs()->SetInteger(
      glic::prefs::kGlicActuationOnWeb,
      std::to_underlying(
          glic::prefs::GlicActuationOnWebPolicyState::kDisabled));

  auto* glic_service = glic::GlicKeyedService::Get(profile);
  ASSERT_TRUE(glic_service->HasActorPolicyChecker());
  ASSERT_EQ(glic_service->actor_policy_checker().CannotActOnWebReason(),
            glic::GlicActorPolicyChecker::CannotActReason::kDisabledByPolicy);

  EXPECT_TRUE(GlicHandler::IsWebActuationDisabledForEnterprise(profile));
}

// The Settings provider switcher sets the selection and marks the switch as
// user-initiated, so the user isn't told about it after the restart.
IN_PROC_BROWSER_TEST_F(GlicHandlerBrowserTest, SwitchAssistantSelection) {
  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  prefs->SetString(glic::prefs::kGlicProviderSwitchNoticeKnownProviderKey, "");

  glic_handler()->RegisterMessages();
  web_ui()->ProcessWebUIMessage(
      GURL(), "switchAssistantSelection",
      base::ListValue().Append(
          static_cast<int>(glic::prefs::AssistantSelection::kEnterprise)));

  EXPECT_EQ(prefs->GetInteger(glic::prefs::kGlicAssistantSelection),
            static_cast<int>(glic::prefs::AssistantSelection::kEnterprise));
  // Marked as user-initiated.
  EXPECT_FALSE(prefs->HasPrefPath(
      glic::prefs::kGlicProviderSwitchNoticeKnownProviderKey));
}

class GlicHandlerGeicActuationDisabledBrowserTest
    : public GlicHandlerBrowserTest {
 public:
  GlicHandlerGeicActuationDisabledBrowserTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{features::kGlicWebActuationSetting, {}},
         {features::kGlicActor,
          {{features::kGlicActorEligibleTiers.name, "100,200"}}}},
        /*disabled_features=*/{features::kGeicActuation});
  }

  void SetUpOnMainThread() override {
    GlicHandlerBrowserTest::SetUpOnMainThread();
    glic_handler()->RegisterMessages();
  }

 private:
  glic::ScopedGeicTestFeatures geic_features_;
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    GlicHandlerGeicActuationDisabledBrowserTest,
    GetWebActuationVisibilityAndEnabled_HiddenWithPreservedPref) {
  glic::GlicKeyedService::Get(browser()->GetProfile())
      ->enabling()
      .SetUserEnabledActuationOnWeb(true);

  EXPECT_FALSE(CallBooleanWebUiMessage("getWebActuationToggleVisibility",
                                       "visibility_cb"));
  EXPECT_TRUE(CallBooleanWebUiMessage("getWebActuationEnabled", "enabled_cb"));
}

class GlicHandlerProviderSwitcherBrowserTest : public GlicHandlerBrowserTest {
 public:
  void SetUpOnMainThread() override {
    GlicHandlerBrowserTest::SetUpOnMainThread();
    glic_handler()->RegisterMessages();
  }
};

// A consumer profile without the machine-level GeminiEnterpriseUrl policy
// can't switch providers, so the Settings switcher is hidden.
IN_PROC_BROWSER_TEST_F(GlicHandlerProviderSwitcherBrowserTest,
                       GetShowGeicDevicePolicyToggle) {
  EXPECT_FALSE(
      CallBooleanWebUiMessage("getShowGeicDevicePolicyToggle", "switcher_cb"));
}

// Enablement changes, such as the GeminiSettings policy changing, tell the page
// whether to show the Settings switcher.
IN_PROC_BROWSER_TEST_F(GlicHandlerProviderSwitcherBrowserTest,
                       FiresShowGeicDevicePolicyToggleChanged) {
  glic_handler()->AllowJavascriptForTesting();
  web_ui()->ClearTrackedCalls();

  browser()->GetProfile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled));

  auto it = std::ranges::find_if(web_ui()->call_data(), [](const auto& call) {
    return call->function_name() == "cr.webUIListenerCallback" &&
           call->arg1()->GetString() ==
               "show-geic-device-policy-toggle-changed";
  });
  ASSERT_NE(it, web_ui()->call_data().end());
  EXPECT_FALSE((*it)->arg2()->GetBool());
}

// A Gemini Enterprise profile that can switch providers.
class GlicHandlerSwitchableProviderBrowserTest
    : public GlicHandlerProviderSwitcherBrowserTest {
 private:
  glic::ScopedGeicTestFeatures geic_features_;
  base::test::ScopedFeatureList allow_switch_{
      features::kGeicAllowAssistantSwitch};
};

// A profile that can switch to a provider it's eligible for shows the Settings
// switcher.
IN_PROC_BROWSER_TEST_F(GlicHandlerSwitchableProviderBrowserTest,
                       GetShowGeicDevicePolicyToggle) {
  // Makes the signed-out testing profile eligible for consumer Gemini.
  glic::GlicEnabling::ScopedBypassEnablementChecksForTesting bypass;

  EXPECT_TRUE(
      CallBooleanWebUiMessage("getShowGeicDevicePolicyToggle", "switcher_cb"));
}

// Disabling consumer Gemini with the GeminiSettings policy hides the Settings
// switcher.
IN_PROC_BROWSER_TEST_F(GlicHandlerSwitchableProviderBrowserTest,
                       HidesSwitcherWhenGeminiSettingsDisabled) {
  glic::GlicEnabling::ScopedBypassEnablementChecksForTesting bypass;
  ASSERT_TRUE(
      CallBooleanWebUiMessage("getShowGeicDevicePolicyToggle", "switcher_cb"));
  web_ui()->ClearTrackedCalls();

  browser()->GetProfile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled));

  auto it = std::ranges::find_if(web_ui()->call_data(), [](const auto& call) {
    return call->function_name() == "cr.webUIListenerCallback" &&
           call->arg1()->GetString() ==
               "show-geic-device-policy-toggle-changed";
  });
  ASSERT_NE(it, web_ui()->call_data().end());
  EXPECT_FALSE((*it)->arg2()->GetBool());
}

}  // namespace settings
