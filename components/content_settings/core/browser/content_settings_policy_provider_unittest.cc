// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/content_settings/core/browser/content_settings_policy_provider.h"

#include <memory>
#include <utility>

#include "base/synchronization/lock.h"
#include "base/values.h"
#include "components/content_settings/core/browser/content_settings_origin_value_map.h"
#include "components/content_settings/core/browser/content_settings_registry.h"
#include "components/content_settings/core/browser/content_settings_rule.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_pattern.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/content_settings/core/common/pref_names.h"
#include "components/content_settings/core/test/content_settings_test_utils.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace content_settings {
namespace {

class ContentSettingsPolicyProviderTest : public testing::Test {
 public:
  void SetUp() override {
    ContentSettingsRegistry::GetInstance();
    PolicyProvider::RegisterProfilePrefs(prefs_.registry());
  }

  void TearDown() override {
    if (provider_) {
      provider_->ShutdownOnUIThread();
    }
  }

 protected:
  sync_preferences::TestingPrefServiceSyncable prefs_;
  std::unique_ptr<PolicyProvider> provider_;
};

// Tests that setting `prefs::kManagedDefaultLegacyCookieScope` before
// initializing `PolicyProvider` (such as at browser startup via the
// `LegacyCookieScopeEnabled` policy) correctly configures the default content
// setting for `ContentSettingsType::LEGACY_COOKIE_SCOPE` without hitting
// `NOTREACHED()` (crbug.com/582263720).
TEST_F(ContentSettingsPolicyProviderTest,
       ManagedDefaultLegacyCookieScopeSetting) {
  prefs_.SetManagedPref(prefs::kManagedDefaultLegacyCookieScope,
                        base::Value(CONTENT_SETTING_ALLOW));

  provider_ = std::make_unique<PolicyProvider>(&prefs_);

  {
    std::unique_ptr<RuleIterator> rule_iterator = provider_->GetRuleIterator(
        ContentSettingsType::LEGACY_COOKIE_SCOPE, /*incognito=*/false);
    ASSERT_TRUE(rule_iterator);
    ASSERT_TRUE(rule_iterator->HasNext());
    std::unique_ptr<Rule> rule = rule_iterator->Next();
    EXPECT_EQ(ContentSettingsPattern::Wildcard(), rule->primary_pattern);
    EXPECT_EQ(ContentSettingsPattern::Wildcard(), rule->secondary_pattern);
    EXPECT_EQ(base::Value(CONTENT_SETTING_ALLOW), rule->value);
    EXPECT_FALSE(rule_iterator->HasNext());
  }

  GURL url("https://example.com");
  EXPECT_EQ(CONTENT_SETTING_ALLOW, TestUtils::GetContentSetting(
                                       provider_.get(), url, url,
                                       ContentSettingsType::LEGACY_COOKIE_SCOPE,
                                       /*include_incognito=*/false));
}

// Tests that setting `prefs::kManagedLegacyCookieScopeForDomains` correctly
// configures pattern-based rules for
// `ContentSettingsType::LEGACY_COOKIE_SCOPE`.
TEST_F(ContentSettingsPolicyProviderTest, ManagedLegacyCookieScopeForDomains) {
  base::ListValue domain_list;
  domain_list.Append("[*.]example.com");
  prefs_.SetManagedPref(prefs::kManagedLegacyCookieScopeForDomains,
                        base::Value(std::move(domain_list)));

  provider_ = std::make_unique<PolicyProvider>(&prefs_);

  {
    std::unique_ptr<RuleIterator> rule_iterator = provider_->GetRuleIterator(
        ContentSettingsType::LEGACY_COOKIE_SCOPE, /*incognito=*/false);
    ASSERT_TRUE(rule_iterator);
    ASSERT_TRUE(rule_iterator->HasNext());
    std::unique_ptr<Rule> rule = rule_iterator->Next();
    EXPECT_EQ(ContentSettingsPattern::FromString("[*.]example.com"),
              rule->primary_pattern);
    EXPECT_EQ(ContentSettingsPattern::Wildcard(), rule->secondary_pattern);
    EXPECT_EQ(base::Value(CONTENT_SETTING_ALLOW), rule->value);
    EXPECT_FALSE(rule_iterator->HasNext());
  }

  EXPECT_EQ(
      CONTENT_SETTING_ALLOW,
      TestUtils::GetContentSetting(provider_.get(), GURL("https://example.com"),
                                   GURL("https://example.com"),
                                   ContentSettingsType::LEGACY_COOKIE_SCOPE,
                                   /*include_incognito=*/false));
  EXPECT_EQ(
      CONTENT_SETTING_DEFAULT,
      TestUtils::GetContentSetting(provider_.get(), GURL("https://other.com"),
                                   GURL("https://other.com"),
                                   ContentSettingsType::LEGACY_COOKIE_SCOPE,
                                   /*include_incognito=*/false));
}

TEST_F(ContentSettingsPolicyProviderTest,
       PopulateAutoSelectCertificateSettings) {
  base::ListValue pref_list;
  pref_list.Append(
      R"({"pattern":"https://[*.]example.com","filter":{"ISSUER":{"CN":"Test CA"}}})");
  // Dict entries, non-dict `filter` values, invalid JSON, and non-strings are
  // ignored by the JSON-string parser.
  pref_list.Append(base::DictValue()
                       .Set("pattern", "https://dict.other.test")
                       .Set("filter", base::DictValue().Set(
                                          "ISSUER", base::DictValue().Set(
                                                        "CN", "Dict CA"))));
  pref_list.Append(
      R"({"pattern":"https://string-filter.other.test","filter":"{\"ISSUER\":{\"CN\":\"Bad\"}}"})");
  pref_list.Append("invalid-json");
  pref_list.Append(123);

  OriginValueMap value_map;
  base::AutoLock auto_lock(value_map.GetLock());
  PolicyProvider::PopulateAutoSelectCertificateSettings(pref_list, value_map);

  const base::Value* setting = value_map.GetValue(
      GURL("https://sub.example.com"), GURL("https://sub.example.com"),
      ContentSettingsType::AUTO_SELECT_CERTIFICATE);
  ASSERT_TRUE(setting);
  ASSERT_TRUE(setting->is_dict());
  const base::ListValue* filters = setting->GetDict().FindList("filters");
  ASSERT_TRUE(filters);
  ASSERT_EQ(1u, filters->size());
  EXPECT_EQ("Test CA",
            *(*filters)[0].GetDict().FindStringByDottedPath("ISSUER.CN"));

  EXPECT_FALSE(value_map.GetValue(
      GURL("https://dict.other.test"), GURL("https://dict.other.test"),
      ContentSettingsType::AUTO_SELECT_CERTIFICATE));
  EXPECT_FALSE(
      value_map.GetValue(GURL("https://string-filter.other.test"),
                         GURL("https://string-filter.other.test"),
                         ContentSettingsType::AUTO_SELECT_CERTIFICATE));
  EXPECT_FALSE(
      value_map.GetValue(GURL("https://other.com"), GURL("https://other.com"),
                         ContentSettingsType::AUTO_SELECT_CERTIFICATE));
}

TEST_F(ContentSettingsPolicyProviderTest,
       PopulateAutoSelectCertificateSettingsFromDicts) {
  base::ListValue rule_list;
  rule_list.Append(base::DictValue()
                       .Set("pattern", "https://dict.example.com")
                       .Set("filter", base::DictValue().Set(
                                          "ISSUER", base::DictValue().Set(
                                                        "CN", "Dict CA"))));
  // JSON-encoded strings, entries missing `filter`, entries with a non-dict
  // `filter`, and non-dicts are ignored.
  rule_list.Append(
      R"({"pattern":"https://legacy.other.test","filter":{"ISSUER":{"CN":"Legacy CA"}}})");
  rule_list.Append(
      base::DictValue().Set("pattern", "https://missing-filter.other.test"));
  rule_list.Append(base::DictValue()
                       .Set("pattern", "https://string-filter.other.test")
                       .Set("filter", R"({"ISSUER":{"CN":"Bad"}})"));
  rule_list.Append(123);

  OriginValueMap value_map;
  base::AutoLock auto_lock(value_map.GetLock());
  PolicyProvider::PopulateAutoSelectCertificateSettingsFromDicts(rule_list,
                                                                 value_map);

  const base::Value* dict_setting = value_map.GetValue(
      GURL("https://dict.example.com"), GURL("https://dict.example.com"),
      ContentSettingsType::AUTO_SELECT_CERTIFICATE);
  ASSERT_TRUE(dict_setting);
  const base::ListValue* dict_filters =
      dict_setting->GetDict().FindList("filters");
  ASSERT_TRUE(dict_filters);
  ASSERT_EQ(1u, dict_filters->size());
  EXPECT_EQ("Dict CA",
            (*dict_filters)[0].GetDict().FindStrByDottedPath("ISSUER.CN"));

  EXPECT_FALSE(value_map.GetValue(
      GURL("https://legacy.other.test"), GURL("https://legacy.other.test"),
      ContentSettingsType::AUTO_SELECT_CERTIFICATE));
  EXPECT_FALSE(
      value_map.GetValue(GURL("https://missing-filter.other.test"),
                         GURL("https://missing-filter.other.test"),
                         ContentSettingsType::AUTO_SELECT_CERTIFICATE));
  EXPECT_FALSE(
      value_map.GetValue(GURL("https://string-filter.other.test"),
                         GURL("https://string-filter.other.test"),
                         ContentSettingsType::AUTO_SELECT_CERTIFICATE));
}

}  // namespace
}  // namespace content_settings
