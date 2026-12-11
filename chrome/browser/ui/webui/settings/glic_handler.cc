// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/glic_handler.h"

#include <string>

#include "base/check.h"
#include "base/check_op.h"
#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/affiliations/affiliation_service_factory.h"
#include "chrome/browser/background/glic/glic_launcher_configuration.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/glic/actor/glic_actor_policy_checker.h"
#include "chrome/browser/glic/common/local_hotkey_manager.h"
#include "chrome/browser/glic/glic_enums.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/glic_provider_switch_notice.h"
#include "chrome/browser/password_manager/actor_login/actor_login_permission_service_factory.h"
#include "chrome/browser/password_manager/factories/account_password_store_factory.h"
#include "chrome/browser/password_manager/factories/profile_password_store_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/subscription_eligibility/subscription_eligibility_service_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/user_education/user_education_service.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_switches.h"
#include "components/keyed_service/core/service_access_type.h"
#include "components/password_manager/core/browser/actor_login/actor_login_permissions_manager_impl.h"
#include "components/password_manager/core/browser/password_store/password_store_interface.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/subscription_eligibility/subscription_eligibility_prefs.h"
#include "components/subscription_eligibility/subscription_eligibility_service.h"
#include "components/variations/service/variations_service.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/accelerators/global_accelerator_listener/global_accelerator_listener.h"

namespace settings {

namespace {

base::ListValue ConvertActorLoginPermissionsToList(
    base::flat_set<password_manager::ActorLoginPermission> all_permissions) {
  base::ListValue permissions_list;
  for (const password_manager::ActorLoginPermission& permission :
       all_permissions) {
    auto permission_dict =
        base::DictValue()
            .Set("signonRealm", permission.domain_info.signon_realm)
            .Set("username", permission.username)
            .Set("displayName", permission.domain_info.name)
            .Set("faviconUrl", permission.favicon_url.spec());
    permissions_list.Append(std::move(permission_dict));
  }
  return permissions_list;
}

void RecordHotkeyCleared(glic::prefs::DefaultHotkeyScope default_scope,
                         bool is_global,
                         bool launcher_enabled) {
  if (default_scope == glic::prefs::DefaultHotkeyScope::kGlobal) {
    base::UmaHistogramEnumeration(
        "Glic.Preferences.HotkeyCleared",
        is_global ? glic::GlicHotkeyCleared::kDefaultGlobalWithGlobalScope
                  : glic::GlicHotkeyCleared::kDefaultGlobalWithLocalScope);
  } else if (default_scope == glic::prefs::DefaultHotkeyScope::kLocal) {
    base::UmaHistogramEnumeration(
        "Glic.Preferences.HotkeyCleared",
        is_global ? glic::GlicHotkeyCleared::kDefaultLocalWithGlobalScope
                  : glic::GlicHotkeyCleared::kDefaultLocalWithLocalScope);
  } else if (launcher_enabled) {
    // When `default_scope` is `kNotMigrated` (i.e. `kGlicHotkeyLocalScope` is
    // disabled) and the launcher is enabled, the user has an active global
    // hotkey and maps to `kDefaultGlobalWithGlobalScope` for Control vs.
    // Treatment comparison.
    base::UmaHistogramEnumeration(
        "Glic.Preferences.HotkeyCleared",
        glic::GlicHotkeyCleared::kDefaultGlobalWithGlobalScope);
  }
}

}  // namespace

GlicHandler::GlicHandler() = default;
GlicHandler::~GlicHandler() = default;

void GlicHandler::RegisterMessages() {
  web_ui()->RegisterMessageCallback(
      "setGlicOsLauncherEnabled",
      base::BindRepeating(&GlicHandler::HandleSetGlicOsLauncherEnabled,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "getGlicShortcut",
      base::BindRepeating(&GlicHandler::HandleGetGlicShortcut,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "setGlicShortcut",
      base::BindRepeating(&GlicHandler::HandleSetGlicShortcut,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "getGlicFocusToggleShortcut",
      base::BindRepeating(&GlicHandler::HandleGetGlicFocusToggleShortcut,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "setGlicFocusToggleShortcut",
      base::BindRepeating(&GlicHandler::HandleSetGlicFocusToggleShortcut,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "onHotkeyScopeSettingsChange",
      base::BindRepeating(&GlicHandler::HandleOnHotkeyScopeSettingsChange,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "setShortcutSuspensionState",
      base::BindRepeating(&GlicHandler::HandleSetShortcutSuspensionState,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "getGlicDisallowedByAdmin",
      base::BindRepeating(&GlicHandler::HandleGetGlicDisallowedByAdmin,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "getShowGeicDevicePolicyToggle",
      base::BindRepeating(&GlicHandler::HandleGetShowGeicDevicePolicyToggle,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "switchAssistantSelection",
      base::BindRepeating(&GlicHandler::HandleSwitchAssistantSelection,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "getActorLoginPermissions",
      base::BindRepeating(&GlicHandler::HandleGetActorLoginPermissions,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "startObservingActorLoginPermissions",
      base::BindRepeating(
          &GlicHandler::HandleStartObservingActorLoginPermissions,
          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "stopObservingActorLoginPermissions",
      base::BindRepeating(
          &GlicHandler::HandleStopObservingActorLoginPermissions,
          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "revokeActorLoginPermission",
      base::BindRepeating(&GlicHandler::HandleRevokeActorLoginPermission,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "getGlicSelectionShortcut",
      base::BindRepeating(&GlicHandler::HandleGetGlicSelectionShortcut,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "setGlicSelectionShortcut",
      base::BindRepeating(&GlicHandler::HandleSetGlicSelectionShortcut,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "getWebActuationToggleVisibility",
      base::BindRepeating(&GlicHandler::HandleGetWebActuationToggleVisibility,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "getWebActuationEnabled",
      base::BindRepeating(&GlicHandler::HandleGetWebActuationEnabled,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "setWebActuationEnabled",
      base::BindRepeating(&GlicHandler::HandleSetWebActuationEnabled,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "getExperimentalTriggeringEnabled",
      base::BindRepeating(&GlicHandler::HandleGetExperimentalTriggeringEnabled,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "setExperimentalTriggeringEnabled",
      base::BindRepeating(&GlicHandler::HandleSetExperimentalTriggeringEnabled,
                          base::Unretained(this)));
}

void GlicHandler::OnJavascriptAllowed() {
  Profile* profile = Profile::FromWebUI(web_ui());
  if (auto* service =
          glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile)) {
    // Unretained is safe here since our subscription will expire upon our
    // destruction.
    glic_enabling_subscription_ = service->enabling().RegisterAllowedChanged(
        base::BindRepeating(&GlicHandler::OnGlicAllowedChanged,
                            base::Unretained(this)));

    web_actuation_subscription_ = service->AddActOnWebCapabilityChangedCallback(
        base::BindRepeating(&GlicHandler::OnWebActuationCapabilityChanged,
                            base::Unretained(this)));

    web_actuation_pref_subscription_ =
        service->enabling().RegisterOnUserEnabledActuationOnWebChanged(
            base::BindRepeating(&GlicHandler::OnWebActuationPrefChanged,
                                base::Unretained(this)));
    experimental_triggering_pref_subscription_ =
        service->enabling().RegisterOnExperimentalTriggeringEnabledChanged(
            base::BindRepeating(
                &GlicHandler::OnExperimentalTriggeringPrefChanged,
                base::Unretained(this)));

    pref_change_registrar_.Init(profile->GetPrefs());
    pref_change_registrar_.Add(
        ::subscription_eligibility::prefs::kAiSubscriptionTier,
        base::BindRepeating(&GlicHandler::OnWebActuationPrefChanged,
                            base::Unretained(this)));
  }

  if (!actor_login_permissions_manager_) {
    actor_login_permissions_manager_ =
        std::make_unique<actor_login::ActorLoginPermissionsManagerImpl>(
            AffiliationServiceFactory::GetForProfile(profile),
            actor_login::ActorLoginPermissionServiceFactory::GetForProfile(
                profile),
            ProfilePasswordStoreFactory::GetForProfile(
                profile, ServiceAccessType::EXPLICIT_ACCESS),
            AccountPasswordStoreFactory::GetForProfile(
                profile, ServiceAccessType::EXPLICIT_ACCESS));
  }
}

void GlicHandler::OnJavascriptDisallowed() {
  glic_enabling_subscription_ = {};
  web_actuation_subscription_ = {};
  web_actuation_pref_subscription_ = {};
  experimental_triggering_pref_subscription_ = {};
  observation_.Reset();
  pref_change_registrar_.RemoveAll();
}

void GlicHandler::OnPermissionsChanged() {
  RequestPermissionsList(base::BindOnce(&GlicHandler::NotifyPermissionsChanged,
                                        weak_ptr_factory_.GetWeakPtr()));
}

void GlicHandler::NotifyPermissionsChanged(base::ListValue permissions_list) {
  if (IsJavascriptAllowed()) {
    FireWebUIListener("actor-login-permissions-changed", permissions_list);
  }
}

void GlicHandler::SetWebUIForTesting(content::WebUI* web_ui) {
  set_web_ui(web_ui);
}

void GlicHandler::HandleSetGlicOsLauncherEnabled(const base::ListValue& args) {
  UserEducationService::MaybeNotifyNewBadgeFeatureUsed(
      web_ui()->GetWebContents()->GetBrowserContext(), features::kGlic);
}

void GlicHandler::HandleGetGlicShortcut(const base::ListValue& args) {
  CHECK_EQ(1U, args.size());
  const base::Value& callback_id = args[0];

  AllowJavascript();
  ResolveJavascriptCallback(
      callback_id,
      base::UTF16ToUTF8(glic::GlicLauncherConfiguration::GetToggleHotkey()
                            .GetShortcutText()));
}

void GlicHandler::HandleSetGlicShortcut(const base::ListValue& args) {
  CHECK_EQ(2U, args.size());
  const base::Value& callback_id = args[0];
  const std::string accelerator_string = args[1].GetString();
  PrefService* local_state = g_browser_process->local_state();
  const bool had_hotkey =
      !local_state->GetString(glic::prefs::kGlicLauncherHotkey).empty();
  local_state->SetString(glic::prefs::kGlicLauncherHotkey, accelerator_string);

  if (had_hotkey && accelerator_string.empty()) {
    auto default_scope = static_cast<glic::prefs::DefaultHotkeyScope>(
        local_state->GetInteger(glic::prefs::kGlicDefaultHotkeyScope));
    RecordHotkeyCleared(
        default_scope,
        local_state->GetBoolean(glic::prefs::kGlicHotkeyGlobalScopeEnabled),
        local_state->GetBoolean(glic::prefs::kGlicLauncherEnabled));
  }

  UserEducationService::MaybeNotifyNewBadgeFeatureUsed(
      web_ui()->GetWebContents()->GetBrowserContext(),
      features::kGlicKeyboardShortcutNewBadge);

  AllowJavascript();
  ResolveJavascriptCallback(callback_id, base::Value());
}

void GlicHandler::HandleGetGlicFocusToggleShortcut(
    const base::ListValue& args) {
  CHECK_EQ(1U, args.size());
  const base::Value& callback_id = args[0];

  AllowJavascript();
  ResolveJavascriptCallback(
      callback_id,
      base::UTF16ToUTF8(glic::LocalHotkeyManager::GetConfigurableAccelerator(
                            glic::LocalHotkeyManager::Command::kFocusToggle)
                            .GetShortcutText()));
}

void GlicHandler::HandleSetGlicFocusToggleShortcut(
    const base::ListValue& args) {
  CHECK_EQ(2U, args.size());
  const base::Value& callback_id = args[0];
  const std::string accelerator_string = args[1].GetString();
  g_browser_process->local_state()->SetString(
      glic::prefs::kGlicFocusToggleHotkey, accelerator_string);

  AllowJavascript();
  ResolveJavascriptCallback(callback_id, base::Value());
}

void GlicHandler::HandleOnHotkeyScopeSettingsChange(
    const base::ListValue& args) {
  CHECK_EQ(1U, args.size());
  const bool is_global = args[0].GetBool();

  int default_scope_int = g_browser_process->local_state()->GetInteger(
      glic::prefs::kGlicDefaultHotkeyScope);
  auto default_scope =
      static_cast<glic::prefs::DefaultHotkeyScope>(default_scope_int);

  const glic::GlicHotkeyScopeChange scope_change = [&] {
    if (default_scope == glic::prefs::DefaultHotkeyScope::kGlobal) {
      return is_global ? glic::GlicHotkeyScopeChange::kDefaultGlobalToGlobal
                       : glic::GlicHotkeyScopeChange::kDefaultGlobalToLocal;
    }
    if (default_scope == glic::prefs::DefaultHotkeyScope::kLocal) {
      return is_global ? glic::GlicHotkeyScopeChange::kDefaultLocalToGlobal
                       : glic::GlicHotkeyScopeChange::kDefaultLocalToLocal;
    }
    // This should never be recorded to unless users change internal
    // preferences.
    return glic::GlicHotkeyScopeChange::kNotMigrated;
  }();
  base::UmaHistogramEnumeration("Glic.Preferences.HotkeyScopeChange",
                                scope_change);
}

void GlicHandler::HandleSetShortcutSuspensionState(
    const base::ListValue& args) {
  CHECK_EQ(1U, args.size());
  const bool should_suspend = args[0].GetBool();
  auto* const global_accelerator_listener =
      ui::GlobalAcceleratorListener::GetInstance();
  // `global_accelerator_listener` may be null on Linux Wayland builds.
  if (global_accelerator_listener) {
    global_accelerator_listener->SetShortcutHandlingSuspended(should_suspend);
  }
}

void GlicHandler::HandleGetGlicDisallowedByAdmin(const base::ListValue& args) {
  CHECK_EQ(1U, args.size());
  const base::Value& callback_id = args[0];
  AllowJavascript();

  Profile* profile = Profile::FromWebUI(web_ui());
  const bool disallowed =
      glic::GlicEnabling::EnablementForProfile(profile).DisallowedByAdmin();

  ResolveJavascriptCallback(callback_id, base::Value(disallowed));
}

void GlicHandler::HandleGetShowGeicDevicePolicyToggle(
    const base::ListValue& args) {
  CHECK_EQ(1U, args.size());
  const base::Value& callback_id = args[0];
  AllowJavascript();

  ResolveJavascriptCallback(
      callback_id,
      base::Value(glic::GlicEnabling::ShouldShowProviderSwitcherInSettings(
          Profile::FromWebUI(web_ui()))));
}

void GlicHandler::FireShowGeicDevicePolicyToggleChanged() {
  FireWebUIListener(
      "show-geic-device-policy-toggle-changed",
      base::Value(glic::GlicEnabling::ShouldShowProviderSwitcherInSettings(
          Profile::FromWebUI(web_ui()))));
}

void GlicHandler::HandleSwitchAssistantSelection(const base::ListValue& args) {
  CHECK_EQ(1U, args.size());
  const int selection = args[0].GetInt();
  CHECK_GE(selection, 0);
  CHECK_LE(selection,
           static_cast<int>(glic::prefs::AssistantSelection::kMaxValue));
  glic::SwitchAssistantSelection(
      *Profile::FromWebUI(web_ui()),
      static_cast<glic::prefs::AssistantSelection>(selection));
}

void GlicHandler::HandleGetGlicSelectionShortcut(const base::ListValue& args) {
  CHECK_EQ(1U, args.size());
  const base::Value& callback_id = args[0];

  Profile* profile = Profile::FromWebUI(web_ui());
  ui::Accelerator accelerator =
      glic::GlicLauncherConfiguration::GetSelectionHotkey(profile);

  AllowJavascript();
  ResolveJavascriptCallback(callback_id,
                            base::UTF16ToUTF8(accelerator.GetShortcutText()));
}

void GlicHandler::HandleSetGlicSelectionShortcut(const base::ListValue& args) {
  CHECK_EQ(2U, args.size());
  const base::Value& callback_id = args[0];
  const std::string accelerator_string = args[1].GetString();
  g_browser_process->local_state()->SetString(glic::prefs::kGlicSelectionHotkey,
                                              accelerator_string);

  AllowJavascript();
  ResolveJavascriptCallback(callback_id, base::Value());
}

void GlicHandler::OnGlicAllowedChanged() {
  FireOnGlicDisallowedByAdminChanged();
  FireShowGeicDevicePolicyToggleChanged();
}

void GlicHandler::FireOnGlicDisallowedByAdminChanged() {
  Profile* profile = Profile::FromWebUI(web_ui());
  const bool disallowed =
      glic::GlicEnabling::EnablementForProfile(profile).DisallowedByAdmin();
  FireWebUIListener("glic-disallowed-by-admin-changed",
                    base::Value(disallowed));
}

void GlicHandler::OnWebActuationPrefChanged() {
  FireWebActuationToggleVisibilityChanged();

  Profile* profile = Profile::FromWebUI(web_ui());
  auto* glic_service =
      glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile);
  if (glic_service) {
    bool enabled = glic_service->enabling().GetUserEnabledActuationOnWeb();
    FireWebUIListener("glic-web-actuation-enabled-changed",
                      base::Value(enabled));
  }
}

void GlicHandler::OnExperimentalTriggeringPrefChanged() {
  Profile* profile = Profile::FromWebUI(web_ui());
  auto* glic_service =
      glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile);
  if (glic_service) {
    bool enabled = glic_service->enabling().GetExperimentalTriggeringEnabled();
    FireWebUIListener("glic-experimental-triggering-enabled-changed",
                      base::Value(enabled));
  }
}

void GlicHandler::OnWebActuationCapabilityChanged(bool /*can_act_on_web*/) {
  // Recompute enterprise state so a subscription lapse does not show an
  // enterprise policy indicator.
  FireWebUIListener(
      "glic-web-actuation-disabled-for-enterprise-changed",
      base::Value(GlicHandler::IsWebActuationDisabledForEnterprise(
          Profile::FromWebUI(web_ui()))));
}

void GlicHandler::HandleGetWebActuationToggleVisibility(
    const base::ListValue& args) {
  CHECK_EQ(1U, args.size());
  const base::Value& callback_id = args[0];
  AllowJavascript();
  ResolveJavascriptCallback(
      callback_id,
      base::Value(ShouldShowWebActuationToggle(Profile::FromWebUI(web_ui()))));
}

void GlicHandler::HandleGetWebActuationEnabled(const base::ListValue& args) {
  CHECK_EQ(1U, args.size());
  const base::Value& callback_id = args[0];
  AllowJavascript();

  Profile* profile = Profile::FromWebUI(web_ui());
  auto* glic_service =
      glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile);
  bool enabled = false;
  if (glic_service) {
    enabled = glic_service->enabling().GetUserEnabledActuationOnWeb();
  }
  ResolveJavascriptCallback(callback_id, base::Value(enabled));
}

void GlicHandler::HandleSetWebActuationEnabled(const base::ListValue& args) {
  CHECK_EQ(1U, args.size());
  const bool enabled = args[0].GetBool();

  Profile* profile = Profile::FromWebUI(web_ui());
  auto* glic_service =
      glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile);
  if (glic_service) {
    glic_service->enabling().SetUserEnabledActuationOnWeb(enabled);
    if (!enabled) {
      glic_service->enabling().SetExperimentalTriggeringEnabled(false);
    }
  }
}

void GlicHandler::HandleGetExperimentalTriggeringEnabled(
    const base::ListValue& args) {
  CHECK_EQ(1U, args.size());
  const base::Value& callback_id = args[0];
  AllowJavascript();

  Profile* profile = Profile::FromWebUI(web_ui());
  auto* glic_service =
      glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile);
  bool enabled = false;
  if (glic_service) {
    enabled = glic_service->enabling().GetExperimentalTriggeringEnabled();
  }
  ResolveJavascriptCallback(callback_id, base::Value(enabled));
}

void GlicHandler::HandleSetExperimentalTriggeringEnabled(
    const base::ListValue& args) {
  CHECK_EQ(1U, args.size());
  const bool enabled = args[0].GetBool();

  Profile* profile = Profile::FromWebUI(web_ui());
  auto* glic_service =
      glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile);
  if (glic_service) {
    glic_service->enabling().SetExperimentalTriggeringEnabled(enabled);
  }
}

void GlicHandler::FireWebActuationToggleVisibilityChanged() {
  bool is_visible =
      GlicHandler::ShouldShowWebActuationToggle(Profile::FromWebUI(web_ui()));
  FireWebUIListener("glic-web-actuation-toggle-visibility-changed",
                    base::Value(is_visible));
}

bool GlicHandler::ShouldShowWebActuationToggle(Profile* profile) {
  auto* glic_service =
      glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile);
  return glic_service &&
         glic_service->enabling().ShouldShowWebActuationToggle();
}

bool GlicHandler::IsWebActuationDisabledForEnterprise(Profile* profile) {
  if (!base::FeatureList::IsEnabled(features::kGlicActor)) {
    return false;
  }
  auto* glic_service =
      glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile);
  if (!glic_service || !glic_service->HasActorPolicyChecker()) {
    return false;
  }
  return !glic_service->actor_policy_checker().CanActOnWeb() &&
         glic_service->actor_policy_checker().CannotActOnWebReason() ==
             glic::GlicActorPolicyChecker::CannotActReason::kDisabledByPolicy;
}

bool GlicHandler::ShouldShowExperimentalTriggeringToggle(Profile* profile) {
  auto* glic_service =
      glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile);
  return glic_service &&
         glic_service->enabling().ShouldShowExperimentalTriggeringToggle();
}

void GlicHandler::HandleGetActorLoginPermissions(const base::ListValue& args) {
  CHECK_EQ(1U, args.size());
  AllowJavascript();
  const base::Value& callback_id = args[0];
  RequestPermissionsList(
      base::BindOnce(&GlicHandler::OnGetActorLoginPermissions,
                     weak_ptr_factory_.GetWeakPtr(), callback_id.GetString()));
}

void GlicHandler::OnGetActorLoginPermissions(std::string callback_id_str,
                                             base::ListValue permissions_list) {
  if (IsJavascriptAllowed()) {
    ResolveJavascriptCallback(base::Value(callback_id_str), permissions_list);
  }
}

void GlicHandler::HandleRevokeActorLoginPermission(
    const base::ListValue& args) {
  CHECK_EQ(3U, args.size());
  const std::string& callback_id = args[0].GetString();
  const std::string* signon_realm = args[1].GetIfString();
  const std::string* username = args[2].GetIfString();
  if (signon_realm && username) {
    AllowJavascript();
    actor_login_permissions_manager_->RevokePermission(
        *signon_realm, *username,
        base::BindOnce(&GlicHandler::OnRevokeActorLoginPermission,
                       weak_ptr_factory_.GetWeakPtr(), callback_id));
  }
}

void GlicHandler::HandleStartObservingActorLoginPermissions(
    const base::ListValue& args) {
  AllowJavascript();
  if (actor_login_permissions_manager_ && !observation_.IsObserving()) {
    observation_.Observe(actor_login_permissions_manager_.get());
  }
}

void GlicHandler::HandleStopObservingActorLoginPermissions(
    const base::ListValue& args) {
  observation_.Reset();
}

void GlicHandler::OnRevokeActorLoginPermission(std::string callback_id_str,
                                               bool success) {
  if (IsJavascriptAllowed()) {
    ResolveJavascriptCallback(base::Value(callback_id_str),
                              base::Value(success));
  }
}

void GlicHandler::RequestPermissionsList(
    base::OnceCallback<void(base::ListValue)> callback) {
  Profile* profile = Profile::FromWebUI(web_ui());
  actor_login_permissions_manager_->GetAllPermissions(
      SyncServiceFactory::GetForProfile(profile),
      base::BindOnce(&ConvertActorLoginPermissionsToList)
          .Then(std::move(callback)));
}

}  // namespace settings
