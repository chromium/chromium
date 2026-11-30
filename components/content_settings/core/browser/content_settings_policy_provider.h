// Copyright 2011 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_CONTENT_SETTINGS_CORE_BROWSER_CONTENT_SETTINGS_POLICY_PROVIDER_H_
#define COMPONENTS_CONTENT_SETTINGS_CORE_BROWSER_CONTENT_SETTINGS_POLICY_PROVIDER_H_

// A content settings provider that takes its settings out of policies.

#include "base/memory/raw_ptr.h"
#include "base/synchronization/lock.h"
#include "components/content_settings/core/browser/content_settings_observable_provider.h"
#include "components/content_settings/core/browser/content_settings_origin_value_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/prefs/pref_change_registrar.h"

class PrefService;

namespace base {
class ListValue;
}  // namespace base

namespace user_prefs {
class PrefRegistrySyncable;
}

namespace content_settings {

// PolicyProvider that provides managed content-settings.
class PolicyProvider : public ObservableProvider {
 public:
  explicit PolicyProvider(PrefService* prefs);

  PolicyProvider(const PolicyProvider&) = delete;
  PolicyProvider& operator=(const PolicyProvider&) = delete;

  ~PolicyProvider() override;
  static void RegisterProfilePrefs(user_prefs::PrefRegistrySyncable* registry);

  // Parses `pref_list`, where each element is a JSON-encoded string
  // representing `{ "pattern": <string>, "filter": <dict> }` (used by existing
  // enterprise policies such as `AutoSelectCertificateForUrls` and
  // `DeviceLoginScreenAutoSelectCertificateForUrls`, which remain supported
  // long-term for backward compatibility via `LEGACY_EMBEDDED_JSON_ALLOWLIST`).
  // Non-string entries and invalid entries (including entries whose `filter` is
  // not a dictionary) are ignored. Appends
  // `ContentSettingsType::AUTO_SELECT_CERTIFICATE` entries to `value_map`;
  // callers should clear existing entries first (or pass a fresh map) if they
  // want to replace them.
  static void PopulateAutoSelectCertificateSettings(
      const base::ListValue& pref_list,
      OriginValueMap& value_map) EXCLUSIVE_LOCKS_REQUIRED(value_map.GetLock());

  // Structured-dict counterpart to `PopulateAutoSelectCertificateSettings()`
  // above: each element of `rule_list` must already be a `base::DictValue` with
  // `{ "pattern": <string>, "filter": <dict> }`. No JSON parsing is performed,
  // and non-dict entries (including JSON strings) are ignored. Required for new
  // policies such as `DeviceSystemNetworkRequestsAutoSelectCertificateForUrls`,
  // since embedding JSON strings in new policies is disallowed (see
  // `LEGACY_EMBEDDED_JSON_ALLOWLIST` in
  // `components/policy/tools/syntax_check_policy_template_json.py`). Appends
  // `ContentSettingsType::AUTO_SELECT_CERTIFICATE` entries to `value_map`;
  // callers should clear existing entries first (or pass a fresh map) if they
  // want to replace them.
  static void PopulateAutoSelectCertificateSettingsFromDicts(
      const base::ListValue& rule_list,
      OriginValueMap& value_map) EXCLUSIVE_LOCKS_REQUIRED(value_map.GetLock());

  // ProviderInterface implementations.
  std::unique_ptr<RuleIterator> GetRuleIterator(
      ContentSettingsType content_type,
      bool incognito) const override;
  std::unique_ptr<Rule> GetRule(const GURL& primary_url,
                                const GURL& secondary_url,
                                ContentSettingsType content_type,
                                bool off_the_record) const override;

  bool SetWebsiteSetting(const ContentSettingsPattern& primary_pattern,
                         const ContentSettingsPattern& secondary_pattern,
                         ContentSettingsType content_type,
                         const base::Value& value,
                         const ContentSettingConstraints& constraints) override;

  void ClearAllContentSettingsRules(ContentSettingsType content_type) override;

  void ShutdownOnUIThread() override;

 private:
  struct PrefsForManagedDefaultMapEntry;

  static const PrefsForManagedDefaultMapEntry kPrefsForManagedDefault[];

  // Reads the policy managed default settings.
  void ReadManagedDefaultSettings();

  // Callback for preference changes.
  void OnPreferenceChanged(const std::string& pref_name);

  // Reads the policy controlled default settings for a specific content type.
  void UpdateManagedDefaultSetting(const PrefsForManagedDefaultMapEntry& entry);

  void ReadManagedContentSettings(bool overwrite);

  void SetDefaultValue(ContentSettingsType type,
                       std::optional<PermissionSetting> setting)
      EXCLUSIVE_LOCKS_REQUIRED(value_map_.GetLock());

  void GetContentSettingsFromPreferences()
      EXCLUSIVE_LOCKS_REQUIRED(value_map_.GetLock());

  void GetAutoSelectCertificateSettingsFromPreferences()
      EXCLUSIVE_LOCKS_REQUIRED(value_map_.GetLock());

  void ReadManagedContentSettingsTypes(ContentSettingsType content_type);

  OriginValueMap value_map_;

  raw_ptr<PrefService> prefs_;

  PrefChangeRegistrar pref_change_registrar_;
};

}  // namespace content_settings

#endif  // COMPONENTS_CONTENT_SETTINGS_CORE_BROWSER_CONTENT_SETTINGS_POLICY_PROVIDER_H_
