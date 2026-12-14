// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "extensions/browser/api/content_settings/content_settings_store.h"

#include <stdint.h>

#include <memory>

#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "components/content_settings/core/browser/content_settings_registry.h"
#include "components/content_settings/core/browser/content_settings_rule.h"
#include "components/content_settings/core/browser/content_settings_uma_util.h"
#include "components/content_settings/core/browser/content_settings_utils.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_utils.h"
#include "components/content_settings/core/common/features.h"
#include "components/content_settings/core/test/content_settings_test_utils.h"
#include "components/permissions/features.h"
#include "extensions/buildflags/buildflags.h"
#include "extensions/common/api/types.h"
#include "extensions/common/extension_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

static_assert(BUILDFLAG(ENABLE_EXTENSIONS_CORE));

using extensions::api::types::ChromeSettingScope;
using ::testing::Mock;

namespace extensions {

namespace {

void CheckRule(std::unique_ptr<content_settings::Rule> rule,
               const ContentSettingsPattern& primary_pattern,
               const ContentSettingsPattern& secondary_pattern,
               ContentSetting setting) {
  EXPECT_EQ(primary_pattern.ToString(), rule->primary_pattern.ToString());
  EXPECT_EQ(secondary_pattern.ToString(), rule->secondary_pattern.ToString());
  EXPECT_EQ(setting, content_settings::ValueToContentSetting(rule->value));
}

// Helper class which returns monotonically-increasing base::Time objects.
class FakeTimer {
 public:
  FakeTimer() = default;

  base::Time GetNext() {
    return base::Time::FromInternalValue(++internal_);
  }

 private:
  int64_t internal_ = 0;
};

class MockContentSettingsStoreObserver
    : public ContentSettingsStore::Observer {
 public:
  MOCK_METHOD2(OnContentSettingChanged,
               void(const ExtensionId& extension_id, bool incognito));
};

ContentSetting GetContentSettingFromStore(
    const ContentSettingsStore* store,
    const GURL& primary_url, const GURL& secondary_url,
    ContentSettingsType content_type,
    bool incognito) {
  auto rule =
      store->GetRule(primary_url, secondary_url, content_type, incognito);

  return rule ? content_settings::ValueToContentSetting(rule->value)
              : CONTENT_SETTING_DEFAULT;
}

std::vector<std::unique_ptr<content_settings::Rule>>
GetSettingsForOneTypeFromStore(const ContentSettingsStore* store,
                               ContentSettingsType content_type,
                               bool incognito) {
  std::vector<std::unique_ptr<content_settings::Rule>> rules;
  std::unique_ptr<content_settings::RuleIterator> rule_iterator(
      store->GetRuleIterator(content_type, incognito));
  if (rule_iterator) {
    while (rule_iterator->HasNext())
      rules.push_back(rule_iterator->Next());
  }
  return rules;
}

}  // namespace

class ContentSettingsStoreTest : public ::testing::Test {
 public:
  ContentSettingsStoreTest() :
      store_(new ContentSettingsStore()) {
  }

 protected:
  void RegisterExtension(const std::string& ext_id,
                         bool is_incognito_enabled = false) {
    store_->RegisterExtension(ext_id, timer_.GetNext(), true);
    if (is_incognito_enabled) {
      store_->SetExtensionIncognitoState(ext_id, /*is_incognito_enabled=*/true);
    }
  }

  ContentSettingsStore* store() {
    return store_.get();
  }

 private:
  FakeTimer timer_;
  scoped_refptr<ContentSettingsStore> store_;
};

TEST_F(ContentSettingsStoreTest, RegisterUnregister) {
  ::testing::StrictMock<MockContentSettingsStoreObserver> observer;
  store()->AddObserver(&observer);

  GURL url("http://www.youtube.com");

  EXPECT_EQ(CONTENT_SETTING_DEFAULT,
            GetContentSettingFromStore(store(), url, url,
                                       ContentSettingsType::COOKIES, false));

  // Register first extension
  std::string ext_id("my_extension");
  RegisterExtension(ext_id);

  EXPECT_EQ(CONTENT_SETTING_DEFAULT,
            GetContentSettingFromStore(store(), url, url,
                                       ContentSettingsType::COOKIES, false));

  // Set setting
  ContentSettingsPattern pattern =
      ContentSettingsPattern::FromURL(GURL("http://www.youtube.com"));
  EXPECT_CALL(observer, OnContentSettingChanged(ext_id, false));
  store()->SetExtensionContentSetting(
      ext_id, pattern, pattern, ContentSettingsType::COOKIES,
      CONTENT_SETTING_ALLOW, ChromeSettingScope::kRegular);
  Mock::VerifyAndClear(&observer);

  EXPECT_EQ(CONTENT_SETTING_ALLOW,
            GetContentSettingFromStore(store(), url, url,
                                       ContentSettingsType::COOKIES, false));

  // Register second extension.
  std::string ext_id_2("my_second_extension");
  RegisterExtension(ext_id_2);
  EXPECT_CALL(observer, OnContentSettingChanged(ext_id_2, false));
  store()->SetExtensionContentSetting(
      ext_id_2, pattern, pattern, ContentSettingsType::COOKIES,
      CONTENT_SETTING_BLOCK, ChromeSettingScope::kRegular);

  EXPECT_EQ(CONTENT_SETTING_BLOCK,
            GetContentSettingFromStore(store(), url, url,
                                       ContentSettingsType::COOKIES, false));

  // Unregister first extension. This shouldn't change the setting.
  EXPECT_CALL(observer, OnContentSettingChanged(ext_id, false));
  store()->UnregisterExtension(ext_id);
  EXPECT_EQ(CONTENT_SETTING_BLOCK,
            GetContentSettingFromStore(store(), url, url,
                                       ContentSettingsType::COOKIES, false));
  Mock::VerifyAndClear(&observer);

  // Unregister second extension. This should reset the setting to its default
  // value.
  EXPECT_CALL(observer, OnContentSettingChanged(ext_id_2, false));
  store()->UnregisterExtension(ext_id_2);
  EXPECT_EQ(CONTENT_SETTING_DEFAULT,
            GetContentSettingFromStore(store(), url, url,
                                       ContentSettingsType::COOKIES, false));

  store()->RemoveObserver(&observer);
}

TEST_F(ContentSettingsStoreTest, GetAllSettings) {
  const bool incognito = false;
  std::vector<std::unique_ptr<content_settings::Rule>> rules =
      GetSettingsForOneTypeFromStore(store(), ContentSettingsType::COOKIES,
                                     incognito);
  ASSERT_EQ(0u, rules.size());
  rules.clear();

  // Register first extension.
  std::string ext_id("my_extension");
  RegisterExtension(ext_id);
  ContentSettingsPattern pattern =
      ContentSettingsPattern::FromURL(GURL("http://www.youtube.com"));
  store()->SetExtensionContentSetting(
      ext_id, pattern, pattern, ContentSettingsType::COOKIES,
      CONTENT_SETTING_ALLOW, ChromeSettingScope::kRegular);

  rules = GetSettingsForOneTypeFromStore(store(), ContentSettingsType::COOKIES,
                                         incognito);
  ASSERT_EQ(1u, rules.size());
  CheckRule(std::move(rules[0]), pattern, pattern, CONTENT_SETTING_ALLOW);
  rules.clear();

  // Register second extension.
  std::string ext_id_2("my_second_extension");
  RegisterExtension(ext_id_2);
  ContentSettingsPattern pattern_2 =
      ContentSettingsPattern::FromURL(GURL("http://www.example.com"));
  store()->SetExtensionContentSetting(
      ext_id_2, pattern_2, pattern_2, ContentSettingsType::COOKIES,
      CONTENT_SETTING_BLOCK, ChromeSettingScope::kRegular);

  rules = GetSettingsForOneTypeFromStore(store(), ContentSettingsType::COOKIES,
                                         incognito);
  ASSERT_EQ(2u, rules.size());
  // Rules appear in the reverse installation order of the extensions.
  CheckRule(std::move(rules[0]), pattern_2, pattern_2, CONTENT_SETTING_BLOCK);
  CheckRule(std::move(rules[1]), pattern, pattern, CONTENT_SETTING_ALLOW);
  rules.clear();

  // Disable first extension.
  store()->SetExtensionState(ext_id, false);

  rules = GetSettingsForOneTypeFromStore(store(), ContentSettingsType::COOKIES,
                                         incognito);
  ASSERT_EQ(1u, rules.size());
  CheckRule(std::move(rules[0]), pattern_2, pattern_2, CONTENT_SETTING_BLOCK);
  rules.clear();

  // Uninstall second extension.
  store()->UnregisterExtension(ext_id_2);

  rules = GetSettingsForOneTypeFromStore(store(), ContentSettingsType::COOKIES,
                                         incognito);
  ASSERT_EQ(0u, rules.size());
}

TEST_F(ContentSettingsStoreTest, GetRuleDisabledExtension) {
  GURL url("http://www.youtube.com");
  ContentSettingsPattern pattern = ContentSettingsPattern::FromURL(url);
  std::string ext_id("my_extension");
  RegisterExtension(ext_id);
  store()->SetExtensionContentSetting(
      ext_id, pattern, pattern, ContentSettingsType::COOKIES,
      CONTENT_SETTING_ALLOW, ChromeSettingScope::kRegular);

  EXPECT_EQ(CONTENT_SETTING_ALLOW,
            GetContentSettingFromStore(store(), url, url,
                                       ContentSettingsType::COOKIES, false));

  // Disable the extension.
  store()->SetExtensionState(ext_id, false);

  // GetRule should now return CONTENT_SETTING_DEFAULT.
  EXPECT_EQ(CONTENT_SETTING_DEFAULT,
            GetContentSettingFromStore(store(), url, url,
                                       ContentSettingsType::COOKIES, false));
}

TEST_F(ContentSettingsStoreTest, GetRuleDisabledExtensionIncognito) {
  GURL url("http://www.youtube.com");
  ContentSettingsPattern pattern = ContentSettingsPattern::FromURL(url);
  std::string ext_id("my_extension");
  RegisterExtension(ext_id, /*is_incognito_enabled=*/true);

  // Set incognito setting.
  store()->SetExtensionContentSetting(
      ext_id, pattern, pattern, ContentSettingsType::COOKIES,
      CONTENT_SETTING_ALLOW, ChromeSettingScope::kIncognitoPersistent);

  EXPECT_EQ(CONTENT_SETTING_ALLOW,
            GetContentSettingFromStore(store(), url, url,
                                       ContentSettingsType::COOKIES, true));

  // Disable the extension.
  store()->SetExtensionState(ext_id, false);

  // GetRule should now return CONTENT_SETTING_DEFAULT even for incognito.
  EXPECT_EQ(CONTENT_SETTING_DEFAULT,
            GetContentSettingFromStore(store(), url, url,
                                       ContentSettingsType::COOKIES, true));
}

// Tests that `GetRuleIterator()` gates incognito rules on incognito access and
// notifies observers when incognito state changes for an enabled extension.
// - Registered extensions fail closed for incognito reads.
// - Toggling incognito shows or hides both incognito buckets and notifies.
// - Regular rules stay visible when incognito access is disabled.
// Regression test for crbug.com/517632791.
TEST_F(ContentSettingsStoreTest, GetRuleIteratorIncognitoGating) {
  const GURL url("https://example.com/");
  const ContentSettingsPattern pattern = ContentSettingsPattern::FromURL(url);
  const std::string ext_id("my_extension");
  RegisterExtension(ext_id);

  // Add one rule to each bucket before enabling incognito on the entry.
  store()->SetExtensionContentSetting(
      ext_id, pattern, pattern, ContentSettingsType::COOKIES,
      CONTENT_SETTING_ALLOW, ChromeSettingScope::kRegular);
  store()->SetExtensionContentSetting(
      ext_id, pattern, pattern, ContentSettingsType::COOKIES,
      CONTENT_SETTING_BLOCK, ChromeSettingScope::kIncognitoPersistent);
  store()->SetExtensionContentSetting(
      ext_id, pattern, pattern, ContentSettingsType::COOKIES,
      CONTENT_SETTING_ALLOW, ChromeSettingScope::kIncognitoSessionOnly);

  // New entries default to incognito disabled, so incognito iteration is empty.
  EXPECT_TRUE(GetSettingsForOneTypeFromStore(
                  store(), ContentSettingsType::COOKIES, /*incognito=*/true)
                  .empty());

  ::testing::StrictMock<MockContentSettingsStoreObserver> observer;
  store()->AddObserver(&observer);

  // Enabling incognito exposes both incognito buckets and notifies observers.
  EXPECT_CALL(observer, OnContentSettingChanged(ext_id, /*incognito=*/true));
  store()->SetExtensionIncognitoState(ext_id, /*is_incognito_enabled=*/true);
  // Setting the same state again does not notify observers.
  store()->SetExtensionIncognitoState(ext_id, /*is_incognito_enabled=*/true);
  Mock::VerifyAndClear(&observer);
  std::vector<std::unique_ptr<content_settings::Rule>> rules =
      GetSettingsForOneTypeFromStore(store(), ContentSettingsType::COOKIES,
                                     /*incognito=*/true);
  ASSERT_EQ(2u, rules.size());
  CheckRule(std::move(rules[0]), pattern, pattern, CONTENT_SETTING_ALLOW);
  CheckRule(std::move(rules[1]), pattern, pattern, CONTENT_SETTING_BLOCK);

  // Disabling incognito hides both incognito buckets and keeps regular rules.
  EXPECT_CALL(observer, OnContentSettingChanged(ext_id, /*incognito=*/true));
  store()->SetExtensionIncognitoState(ext_id, /*is_incognito_enabled=*/false);
  Mock::VerifyAndClear(&observer);
  EXPECT_TRUE(GetSettingsForOneTypeFromStore(
                  store(), ContentSettingsType::COOKIES, /*incognito=*/true)
                  .empty());
  EXPECT_EQ(1u, GetSettingsForOneTypeFromStore(
                    store(), ContentSettingsType::COOKIES, /*incognito=*/false)
                    .size());

  // Changing incognito state while the extension is disabled does not notify,
  // but persists the new state for when the extension is re-enabled.
  EXPECT_CALL(observer, OnContentSettingChanged(ext_id, /*incognito=*/false));
  store()->SetExtensionState(ext_id, /*is_enabled=*/false);
  Mock::VerifyAndClear(&observer);
  store()->SetExtensionIncognitoState(ext_id, /*is_incognito_enabled=*/true);
  EXPECT_TRUE(GetSettingsForOneTypeFromStore(
                  store(), ContentSettingsType::COOKIES, /*incognito=*/true)
                  .empty());
  EXPECT_CALL(observer, OnContentSettingChanged(ext_id, /*incognito=*/false));
  EXPECT_CALL(observer, OnContentSettingChanged(ext_id, /*incognito=*/true));
  store()->SetExtensionState(ext_id, /*is_enabled=*/true);
  Mock::VerifyAndClear(&observer);
  EXPECT_EQ(2u, GetSettingsForOneTypeFromStore(
                    store(), ContentSettingsType::COOKIES, /*incognito=*/true)
                    .size());
  store()->RemoveObserver(&observer);
}

// Tests that `GetRule()` gates both persistent and session-only incognito
// rules on incognito access, returning `CONTENT_SETTING_DEFAULT` when
// disallowed.
// - Registered extensions fail closed for `GetRule(..., incognito=true)`.
// - Enabling incognito exposes `kIncognitoPersistent` and
//   `kIncognitoSessionOnly` rules.
// - Disabling incognito hides them again without affecting `kRegular` rules.
TEST_F(ContentSettingsStoreTest, GetRuleIncognitoGating) {
  const GURL url("https://example.com/");
  const ContentSettingsPattern pattern = ContentSettingsPattern::FromURL(url);
  const std::string ext_id("my_extension");
  RegisterExtension(ext_id);

  // Add a regular rule and a persistent incognito rule before enabling
  // incognito access.
  store()->SetExtensionContentSetting(
      ext_id, pattern, pattern, ContentSettingsType::COOKIES,
      CONTENT_SETTING_ALLOW, ChromeSettingScope::kRegular);
  store()->SetExtensionContentSetting(
      ext_id, pattern, pattern, ContentSettingsType::COOKIES,
      CONTENT_SETTING_BLOCK, ChromeSettingScope::kIncognitoPersistent);
  EXPECT_EQ(CONTENT_SETTING_DEFAULT,
            GetContentSettingFromStore(store(), url, url,
                                       ContentSettingsType::COOKIES,
                                       /*incognito=*/true));
  EXPECT_EQ(CONTENT_SETTING_ALLOW,
            GetContentSettingFromStore(store(), url, url,
                                       ContentSettingsType::COOKIES,
                                       /*incognito=*/false));

  // Enabling incognito exposes the persistent rule; adding a session-only
  // rule overrides it.
  store()->SetExtensionIncognitoState(ext_id, /*is_incognito_enabled=*/true);
  EXPECT_EQ(CONTENT_SETTING_BLOCK,
            GetContentSettingFromStore(store(), url, url,
                                       ContentSettingsType::COOKIES,
                                       /*incognito=*/true));
  store()->SetExtensionContentSetting(
      ext_id, pattern, pattern, ContentSettingsType::COOKIES,
      CONTENT_SETTING_ALLOW, ChromeSettingScope::kIncognitoSessionOnly);
  EXPECT_EQ(CONTENT_SETTING_ALLOW,
            GetContentSettingFromStore(store(), url, url,
                                       ContentSettingsType::COOKIES,
                                       /*incognito=*/true));

  // Disabling incognito hides both incognito rules while keeping regular rules.
  store()->SetExtensionIncognitoState(ext_id, /*is_incognito_enabled=*/false);
  EXPECT_EQ(CONTENT_SETTING_DEFAULT,
            GetContentSettingFromStore(store(), url, url,
                                       ContentSettingsType::COOKIES,
                                       /*incognito=*/true));
  EXPECT_EQ(CONTENT_SETTING_ALLOW,
            GetContentSettingFromStore(store(), url, url,
                                       ContentSettingsType::COOKIES,
                                       /*incognito=*/false));
}

// Tests that a newer extension disallowed in incognito does not mask an older
// extension that is allowed in incognito. Regression test for
// crbug.com/517632791.
TEST_F(ContentSettingsStoreTest, IncognitoPrecedenceSkipsDisallowedExtension) {
  const GURL url("https://example.com/");
  const ContentSettingsPattern pattern = ContentSettingsPattern::FromURL(url);
  const std::string older_ext("older_extension");
  const std::string newer_ext("newer_extension");

  // Register an older and newer extension with conflicting session-only rules.
  RegisterExtension(older_ext, /*is_incognito_enabled=*/true);
  RegisterExtension(newer_ext, /*is_incognito_enabled=*/true);
  store()->SetExtensionContentSetting(
      older_ext, pattern, pattern, ContentSettingsType::MEDIASTREAM_CAMERA,
      CONTENT_SETTING_ALLOW, ChromeSettingScope::kIncognitoSessionOnly);
  store()->SetExtensionContentSetting(
      newer_ext, pattern, pattern, ContentSettingsType::MEDIASTREAM_CAMERA,
      CONTENT_SETTING_BLOCK, ChromeSettingScope::kIncognitoSessionOnly);
  ASSERT_EQ(CONTENT_SETTING_BLOCK,
            GetContentSettingFromStore(store(), url, url,
                                       ContentSettingsType::MEDIASTREAM_CAMERA,
                                       /*incognito=*/true));

  // Disallow the newer extension in incognito so reads fall through to older.
  store()->SetExtensionIncognitoState(newer_ext,
                                      /*is_incognito_enabled=*/false);
  EXPECT_EQ(CONTENT_SETTING_ALLOW,
            GetContentSettingFromStore(store(), url, url,
                                       ContentSettingsType::MEDIASTREAM_CAMERA,
                                       /*incognito=*/true));
  std::vector<std::unique_ptr<content_settings::Rule>> rules =
      GetSettingsForOneTypeFromStore(store(),
                                     ContentSettingsType::MEDIASTREAM_CAMERA,
                                     /*incognito=*/true);
  ASSERT_EQ(1u, rules.size());
  CheckRule(std::move(rules[0]), pattern, pattern, CONTENT_SETTING_ALLOW);
}

// Tests observer notifications emitted by `SetExtensionState()`.
// - Setting the same enabled state emits zero notifications.
// - Changing enabled state while incognito is disallowed notifies only regular
//   observers, not incognito observers.
TEST_F(ContentSettingsStoreTest, SetExtensionStateNotifications) {
  const GURL url("https://example.com/");
  const ContentSettingsPattern pattern = ContentSettingsPattern::FromURL(url);
  const std::string ext_id("my_extension");

  // Register an enabled extension with incognito disallowed and rules in both
  // regular and incognito scopes.
  RegisterExtension(ext_id);
  store()->SetExtensionContentSetting(
      ext_id, pattern, pattern, ContentSettingsType::COOKIES,
      CONTENT_SETTING_ALLOW, ChromeSettingScope::kRegular);
  store()->SetExtensionContentSetting(
      ext_id, pattern, pattern, ContentSettingsType::COOKIES,
      CONTENT_SETTING_ALLOW, ChromeSettingScope::kIncognitoSessionOnly);

  ::testing::StrictMock<MockContentSettingsStoreObserver> observer;
  store()->AddObserver(&observer);

  // Re-enabling an already-enabled extension emits zero notifications.
  store()->SetExtensionState(ext_id, /*is_enabled=*/true);
  Mock::VerifyAndClear(&observer);

  // Disabling the extension notifies only regular observers because incognito
  // is disallowed. Disabling it a second time emits zero notifications.
  EXPECT_CALL(observer, OnContentSettingChanged(ext_id, /*incognito=*/false));
  store()->SetExtensionState(ext_id, /*is_enabled=*/false);
  store()->SetExtensionState(ext_id, /*is_enabled=*/false);
  Mock::VerifyAndClear(&observer);
  store()->RemoveObserver(&observer);
}

// Tests that `UnregisterExtension()` notifies incognito observers only when the
// unregistered extension was allowed in incognito.
TEST_F(ContentSettingsStoreTest, UnregisterExtensionIncognitoNotification) {
  const GURL url("https://example.com/");
  const ContentSettingsPattern pattern = ContentSettingsPattern::FromURL(url);
  const std::string ext_disallowed("ext_disallowed");
  const std::string ext_allowed("ext_allowed");

  // Register two enabled extensions with incognito rules, one disallowed and
  // one allowed in incognito.
  RegisterExtension(ext_disallowed, /*is_incognito_enabled=*/false);
  store()->SetExtensionContentSetting(
      ext_disallowed, pattern, pattern, ContentSettingsType::COOKIES,
      CONTENT_SETTING_ALLOW, ChromeSettingScope::kIncognitoSessionOnly);
  RegisterExtension(ext_allowed, /*is_incognito_enabled=*/true);
  store()->SetExtensionContentSetting(
      ext_allowed, pattern, pattern, ContentSettingsType::COOKIES,
      CONTENT_SETTING_ALLOW, ChromeSettingScope::kIncognitoSessionOnly);

  ::testing::StrictMock<MockContentSettingsStoreObserver> observer;
  store()->AddObserver(&observer);

  // Unregistering the incognito-disallowed extension emits zero notifications.
  store()->UnregisterExtension(ext_disallowed);
  Mock::VerifyAndClear(&observer);

  // Unregistering the incognito-allowed extension notifies incognito observers.
  EXPECT_CALL(observer,
              OnContentSettingChanged(ext_allowed, /*incognito=*/true));
  store()->UnregisterExtension(ext_allowed);
  Mock::VerifyAndClear(&observer);
  store()->RemoveObserver(&observer);
}

// Tests observer notifications emitted by `SetExtensionIncognitoState()`:
// - Toggling incognito on an enabled extension with only
//   `kIncognitoSessionOnly` rules notifies `incognito=true` observers.
// - Toggling incognito on an enabled extension with only `kRegular` rules
//   emits zero notifications.
// - Toggling incognito on an unregistered extension emits zero notifications.
TEST_F(ContentSettingsStoreTest, SetExtensionIncognitoStateNotifications) {
  const GURL url("https://example.com/");
  const ContentSettingsPattern pattern = ContentSettingsPattern::FromURL(url);
  const std::string ext_session("ext_session");
  const std::string ext_regular("ext_regular");

  // Register two enabled extensions: one with only a session-only incognito
  // rule and one with only a regular rule.
  RegisterExtension(ext_session);
  store()->SetExtensionContentSetting(
      ext_session, pattern, pattern, ContentSettingsType::COOKIES,
      CONTENT_SETTING_ALLOW, ChromeSettingScope::kIncognitoSessionOnly);
  RegisterExtension(ext_regular);
  store()->SetExtensionContentSetting(
      ext_regular, pattern, pattern, ContentSettingsType::COOKIES,
      CONTENT_SETTING_ALLOW, ChromeSettingScope::kRegular);

  ::testing::StrictMock<MockContentSettingsStoreObserver> observer;
  store()->AddObserver(&observer);

  // Enabling and disabling incognito for the session-only extension each emit
  // one incognito notification even when `kIncognitoPersistent` is empty.
  EXPECT_CALL(observer,
              OnContentSettingChanged(ext_session, /*incognito=*/true));
  store()->SetExtensionIncognitoState(ext_session,
                                      /*is_incognito_enabled=*/true);
  Mock::VerifyAndClear(&observer);

  EXPECT_CALL(observer,
              OnContentSettingChanged(ext_session, /*incognito=*/true));
  store()->SetExtensionIncognitoState(ext_session,
                                      /*is_incognito_enabled=*/false);
  Mock::VerifyAndClear(&observer);

  // Toggling incognito for an extension with only regular rules or an
  // unregistered extension emits zero notifications.
  store()->SetExtensionIncognitoState(ext_regular,
                                      /*is_incognito_enabled=*/true);
  store()->SetExtensionIncognitoState("unregistered",
                                      /*is_incognito_enabled=*/true);
  Mock::VerifyAndClear(&observer);
  store()->RemoveObserver(&observer);
}

// Tests that `ClearAllIncognitoSessionOnlySettings()` clears session-only rules
// for every extension while leaving regular and persistent incognito rules
// intact.
// - Clears rules even when an extension is currently disallowed in incognito or
//   disabled.
// - Notifies observers only for enabled, incognito-allowed extensions with
//   session-only rules, outside the store lock.
// - A second call sends no notifications and leaves the remaining rules
//   unchanged, because no session-only rules are left to clear.
// Regression test for crbug.com/517632791.
TEST_F(ContentSettingsStoreTest, ClearAllIncognitoSessionOnlySettings) {
  const GURL url("https://example.com/");
  const ContentSettingsPattern pattern = ContentSettingsPattern::FromURL(url);
  const std::string all_scopes_ext("all_scopes_extension");
  const std::string incognito_disallowed_ext("incognito_disallowed_extension");
  const std::string no_session_only_ext("no_session_only_rules_extension");
  const std::string disabled_ext("disabled_extension");

  // Register the extensions and give each one the rules that its name
  // describes. Every extension except `no_session_only_ext` has a session-only
  // camera rule.
  RegisterExtension(all_scopes_ext, /*is_incognito_enabled=*/true);
  RegisterExtension(incognito_disallowed_ext, /*is_incognito_enabled=*/true);
  RegisterExtension(no_session_only_ext, /*is_incognito_enabled=*/true);
  RegisterExtension(disabled_ext, /*is_incognito_enabled=*/true);
  store()->SetExtensionContentSetting(
      all_scopes_ext, pattern, pattern, ContentSettingsType::COOKIES,
      CONTENT_SETTING_ALLOW, ChromeSettingScope::kRegular);
  store()->SetExtensionContentSetting(
      all_scopes_ext, pattern, pattern, ContentSettingsType::JAVASCRIPT,
      CONTENT_SETTING_BLOCK, ChromeSettingScope::kIncognitoPersistent);
  store()->SetExtensionContentSetting(
      all_scopes_ext, pattern, pattern, ContentSettingsType::MEDIASTREAM_CAMERA,
      CONTENT_SETTING_ALLOW, ChromeSettingScope::kIncognitoSessionOnly);
  store()->SetExtensionContentSetting(
      incognito_disallowed_ext, pattern, pattern,
      ContentSettingsType::MEDIASTREAM_CAMERA, CONTENT_SETTING_ALLOW,
      ChromeSettingScope::kIncognitoSessionOnly);
  store()->SetExtensionIncognitoState(incognito_disallowed_ext,
                                      /*is_incognito_enabled=*/false);
  store()->SetExtensionContentSetting(
      no_session_only_ext, pattern, pattern, ContentSettingsType::POPUPS,
      CONTENT_SETTING_BLOCK, ChromeSettingScope::kRegular);
  store()->SetExtensionContentSetting(
      no_session_only_ext, pattern, pattern, ContentSettingsType::IMAGES,
      CONTENT_SETTING_BLOCK, ChromeSettingScope::kIncognitoPersistent);
  store()->SetExtensionContentSetting(
      disabled_ext, pattern, pattern, ContentSettingsType::MEDIASTREAM_CAMERA,
      CONTENT_SETTING_ALLOW, ChromeSettingScope::kIncognitoSessionOnly);
  store()->SetExtensionState(disabled_ext, /*is_enabled=*/false);

  ::testing::StrictMock<MockContentSettingsStoreObserver> observer;
  store()->AddObserver(&observer);

  // Expect an incognito notification only for the enabled, incognito-allowed
  // extension with session-only rules, and re-enter the store from the
  // callback to ensure `lock_` is free.
  EXPECT_CALL(observer,
              OnContentSettingChanged(all_scopes_ext, /*incognito=*/true))
      .WillOnce([this, &all_scopes_ext] {
        EXPECT_TRUE(
            store()
                ->GetSettingsForExtension(
                    all_scopes_ext, ChromeSettingScope::kIncognitoSessionOnly)
                .empty());
      });
  store()->ClearAllIncognitoSessionOnlySettings();
  Mock::VerifyAndClear(&observer);

  // A second call finds no session-only rules left. The strict mock observer
  // fails the test if this call sends any notification.
  store()->ClearAllIncognitoSessionOnlySettings();
  Mock::VerifyAndClear(&observer);
  store()->RemoveObserver(&observer);

  // After both calls, session-only rules stay gone even after re-enabling
  // incognito or the extension itself, while regular and persistent incognito
  // rules remain.
  store()->SetExtensionIncognitoState(incognito_disallowed_ext,
                                      /*is_incognito_enabled=*/true);
  store()->SetExtensionState(disabled_ext, /*is_enabled=*/true);
  EXPECT_EQ(CONTENT_SETTING_DEFAULT,
            GetContentSettingFromStore(store(), url, url,
                                       ContentSettingsType::MEDIASTREAM_CAMERA,
                                       /*incognito=*/true));
  EXPECT_EQ(CONTENT_SETTING_ALLOW,
            GetContentSettingFromStore(store(), url, url,
                                       ContentSettingsType::COOKIES,
                                       /*incognito=*/false));
  EXPECT_EQ(
      CONTENT_SETTING_BLOCK,
      GetContentSettingFromStore(store(), url, url, ContentSettingsType::POPUPS,
                                 /*incognito=*/false));
  EXPECT_EQ(CONTENT_SETTING_BLOCK,
            GetContentSettingFromStore(store(), url, url,
                                       ContentSettingsType::JAVASCRIPT,
                                       /*incognito=*/true));
  EXPECT_EQ(
      CONTENT_SETTING_BLOCK,
      GetContentSettingFromStore(store(), url, url, ContentSettingsType::IMAGES,
                                 /*incognito=*/true));
}

TEST_F(ContentSettingsStoreTest, SetFromList) {
  // Force creation of ContentSettingsRegistry, so that the string to content
  // setting type lookup can succeed.
  content_settings::ContentSettingsRegistry::GetInstance();

  ::testing::StrictMock<MockContentSettingsStoreObserver> observer;
  store()->AddObserver(&observer);

  GURL url("http://www.youtube.com");

  EXPECT_EQ(CONTENT_SETTING_DEFAULT,
            GetContentSettingFromStore(store(), url, url,
                                       ContentSettingsType::COOKIES, false));

  // Register first extension
  std::string ext_id("my_extension");
  RegisterExtension(ext_id);

  // Set setting via a list
  ContentSettingsPattern pattern =
      ContentSettingsPattern::FromURL(GURL("http://www.youtube.com"));
  EXPECT_CALL(observer, OnContentSettingChanged(ext_id, false));

  // Build a preference list in JSON format.
  base::ListValue pref_list;
  // {"primaryPattern": pattern, "secondaryPattern": pattern, "type": "cookies",
  //  "setting": "allow"}
  base::DictValue dict_value;
  dict_value.Set(ContentSettingsStore::kPrimaryPatternKey, pattern.ToString());
  dict_value.Set(ContentSettingsStore::kSecondaryPatternKey,
                 pattern.ToString());
  dict_value.Set(ContentSettingsStore::kContentSettingsTypeKey, "cookies");
  dict_value.Set(ContentSettingsStore::kContentSettingKey, "allow");
  pref_list.Append(std::move(dict_value));
  // Test content settings types that have been removed. Should be ignored.
  // {"primaryPattern": pattern, "secondaryPattern": pattern,
  //  "type": "fullscreen", "setting": "allow"}
  dict_value = base::DictValue();
  dict_value.Set(ContentSettingsStore::kPrimaryPatternKey, pattern.ToString());
  dict_value.Set(ContentSettingsStore::kSecondaryPatternKey,
                 pattern.ToString());
  dict_value.Set(ContentSettingsStore::kContentSettingsTypeKey, "fullscreen");
  dict_value.Set(ContentSettingsStore::kContentSettingKey, "allow");
  pref_list.Append(std::move(dict_value));
  // {"primaryPattern": pattern, "secondaryPattern": pattern,
  //  "type": "mouselock", "setting": "allow"}
  dict_value = base::DictValue();
  dict_value.Set(ContentSettingsStore::kPrimaryPatternKey, pattern.ToString());
  dict_value.Set(ContentSettingsStore::kSecondaryPatternKey,
                 pattern.ToString());
  dict_value.Set(ContentSettingsStore::kContentSettingsTypeKey, "mouselock");
  dict_value.Set(ContentSettingsStore::kContentSettingKey, "allow");
  pref_list.Append(std::move(dict_value));

  store()->SetExtensionContentSettingFromList(ext_id, pref_list,
                                              ChromeSettingScope::kRegular);
  Mock::VerifyAndClear(&observer);

  EXPECT_EQ(CONTENT_SETTING_ALLOW,
            GetContentSettingFromStore(store(), url, url,
                                       ContentSettingsType::COOKIES, false));

  store()->RemoveObserver(&observer);
}

// Test that embedded patterns are properly removed.
TEST_F(ContentSettingsStoreTest, RemoveEmbedded) {
  content_settings::ContentSettingsRegistry::GetInstance();

  ::testing::StrictMock<MockContentSettingsStoreObserver> observer;
  store()->AddObserver(&observer);

  GURL primary_url("http://www.youtube.com");
  GURL secondary_url("http://www.google.com");

  // Register first extension.
  std::string ext_id("my_extension");
  RegisterExtension(ext_id);

  // Set setting via a list.
  ContentSettingsPattern primary_pattern =
      ContentSettingsPattern::FromURL(primary_url);
  ContentSettingsPattern secondary_pattern =
      ContentSettingsPattern::FromURL(secondary_url);
  EXPECT_CALL(observer, OnContentSettingChanged(ext_id, false)).Times(1);

  // Build a preference list in JSON format.
  base::ListValue pref_list;
  base::DictValue dict_value;
  dict_value.Set(ContentSettingsStore::kPrimaryPatternKey,
                 primary_pattern.ToString());
  dict_value.Set(ContentSettingsStore::kSecondaryPatternKey,
                 secondary_pattern.ToString());
  dict_value.Set(ContentSettingsStore::kContentSettingsTypeKey, "cookies");
  dict_value.Set(ContentSettingsStore::kContentSettingKey, "allow");
  pref_list.Append(std::move(dict_value));

  dict_value = base::DictValue();
  dict_value.Set(ContentSettingsStore::kPrimaryPatternKey,
                 primary_pattern.ToString());
  dict_value.Set(ContentSettingsStore::kSecondaryPatternKey,
                 secondary_pattern.ToString());
  dict_value.Set(ContentSettingsStore::kContentSettingsTypeKey, "geolocation");
  dict_value.Set(ContentSettingsStore::kContentSettingKey, "allow");
  pref_list.Append(std::move(dict_value));

  store()->SetExtensionContentSettingFromList(ext_id, pref_list,
                                              ChromeSettingScope::kRegular);

  // The embedded geolocation pattern should be removed but cookies kept.
  EXPECT_EQ(CONTENT_SETTING_ALLOW,
            GetContentSettingFromStore(store(), primary_url, secondary_url,
                                       ContentSettingsType::COOKIES, false));
  EXPECT_EQ(
      CONTENT_SETTING_DEFAULT,
      GetContentSettingFromStore(store(), primary_url, secondary_url,
                                 ContentSettingsType::GEOLOCATION, false));

  Mock::VerifyAndClear(&observer);
  store()->RemoveObserver(&observer);
}

TEST_F(ContentSettingsStoreTest, ChromeExtensionOriginMetrics) {
  base::HistogramTester histogram_tester;
  content_settings::ContentSettingsRegistry::GetInstance();
  std::string extension_id(32, 'a');
  ContentSettingsPattern chrome_extension_pattern =
      ContentSettingsPattern::FromString("*://" + extension_id + "/*");
  ContentSettingsPattern https_pattern =
      ContentSettingsPattern::FromString("https://example.test/");

  RegisterExtension(extension_id);
  store()->SetExtensionContentSetting(
      extension_id, chrome_extension_pattern, https_pattern,
      ContentSettingsType::COOKIES, CONTENT_SETTING_ALLOW,
      ChromeSettingScope::kRegular);
  histogram_tester.ExpectUniqueSample(
      "Extensions.ContentSettings.PrimaryPatternMatchesExtensionOrigin",
      content_settings_uma_util::ContentSettingTypeToHistogramValue(
          ContentSettingsType::COOKIES),
      1);

  RegisterExtension(extension_id);
  store()->SetExtensionContentSetting(
      extension_id, https_pattern, chrome_extension_pattern,
      ContentSettingsType::IMAGES, CONTENT_SETTING_ALLOW,
      ChromeSettingScope::kRegular);
  histogram_tester.ExpectUniqueSample(
      "Extensions.ContentSettings.SecondaryPatternMatchesExtensionOrigin",
      content_settings_uma_util::ContentSettingTypeToHistogramValue(
          ContentSettingsType::IMAGES),
      1);
}

TEST_F(ContentSettingsStoreTest, SetExtensionContentSettingFromList) {
  content_settings::ContentSettingsRegistry::GetInstance();

  std::string extension = "extension_id";
  RegisterExtension(extension);

  base::DictValue valid_setting;
  valid_setting.Set(ContentSettingsStore::kPrimaryPatternKey,
                    "http://example1.com");
  valid_setting.Set(ContentSettingsStore::kSecondaryPatternKey, "*");
  valid_setting.Set(ContentSettingsStore::kContentSettingsTypeKey,
                    "javascript");
  valid_setting.Set(ContentSettingsStore::kContentSettingKey, "allow");

  // Missing secondary key.
  base::DictValue invalid_setting1;
  invalid_setting1.Set(ContentSettingsStore::kPrimaryPatternKey,
                       "http://example2.com");
  invalid_setting1.Set(ContentSettingsStore::kContentSettingsTypeKey,
                       "javascript");
  invalid_setting1.Set(ContentSettingsStore::kContentSettingKey, "allow");

  // Invalid secondary pattern.
  base::DictValue invalid_setting2;
  invalid_setting2.Set(ContentSettingsStore::kPrimaryPatternKey,
                       "http://example3.com");
  invalid_setting2.Set(ContentSettingsStore::kSecondaryPatternKey, "[*.].");
  invalid_setting2.Set(ContentSettingsStore::kContentSettingsTypeKey,
                       "javascript");
  invalid_setting2.Set(ContentSettingsStore::kContentSettingKey, "allow");

  // Invalid setting.
  base::DictValue invalid_setting3;
  invalid_setting3.Set(ContentSettingsStore::kPrimaryPatternKey,
                       "http://example4.com");
  invalid_setting3.Set(ContentSettingsStore::kSecondaryPatternKey, "*");
  invalid_setting3.Set(ContentSettingsStore::kContentSettingsTypeKey,
                       "javascript");
  invalid_setting3.Set(ContentSettingsStore::kContentSettingKey, "notasetting");

  base::ListValue list;
  list.Append(valid_setting.Clone());
  list.Append(invalid_setting1.Clone());
  list.Append(invalid_setting2.Clone());
  list.Append(invalid_setting3.Clone());
  store()->SetExtensionContentSettingFromList(extension, list,
                                              ChromeSettingScope::kRegular);

  base::ListValue expected;
  expected.Append(valid_setting.Clone());
  EXPECT_EQ(expected, store()->GetSettingsForExtension(
                          extension, ChromeSettingScope::kRegular));
}

}  // namespace extensions
