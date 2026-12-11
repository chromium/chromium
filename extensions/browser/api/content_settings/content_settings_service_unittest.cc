// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "extensions/browser/api/content_settings/content_settings_service.h"

#include <memory>

#include "base/memory/scoped_refptr.h"
#include "base/time/time.h"
#include "components/content_settings/core/browser/content_settings_rule.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_pattern.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/user_prefs/user_prefs.h"
#include "content/public/browser/browser_context.h"
#include "extensions/browser/api/content_settings/content_settings_store.h"
#include "extensions/browser/extension_prefs.h"
#include "extensions/browser/extensions_test.h"
#include "extensions/browser/unloaded_extension_reason.h"
#include "extensions/buildflags/buildflags.h"
#include "extensions/common/api/types.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_builder.h"
#include "extensions/common/extension_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

static_assert(BUILDFLAG(ENABLE_EXTENSIONS_CORE));

namespace extensions {

namespace {

using api::types::ChromeSettingScope;
using ::testing::Mock;
using ::testing::StrictMock;

class MockContentSettingsStoreObserver : public ContentSettingsStore::Observer {
 public:
  MOCK_METHOD(void,
              OnContentSettingChanged,
              (const ExtensionId& extension_id, bool incognito),
              (override));
};

}  // namespace

class ContentSettingsServiceTest : public ExtensionsTest {
 protected:
  void SetUp() override {
    ExtensionsTest::SetUp();
    // `util::IsIncognitoEnabled()` reads `UserPrefs` on ChromeOS.
    user_prefs::UserPrefs::Set(browser_context(), pref_service());
  }

  ContentSettingsService* service() {
    return ContentSettingsService::Get(browser_context());
  }

  ContentSettingsStore* store() {
    return service()->content_settings_store().get();
  }
};

// Tests that `ContentSettingsService::OnExtensionLoaded()` syncs incognito
// access before enabling the extension so observers never see disallowed
// incognito rules exposed during load.
TEST_F(ContentSettingsServiceTest,
       OnExtensionLoadedSyncsIncognitoBeforeEnabling) {
  const GURL url("https://example.com/");
  const ContentSettingsPattern pattern = ContentSettingsPattern::FromURL(url);
  scoped_refptr<const Extension> extension = ExtensionBuilder("Test").Build();
  const ExtensionId& ext_id = extension->id();

  // Register a disabled extension whose store entry currently has stale
  // incognito access enabled, while prefs disallow incognito.
  service()->OnExtensionRegistered(ext_id, base::Time::Now(),
                                   /*is_enabled=*/false);
  store()->SetExtensionIncognitoState(ext_id, /*is_incognito_enabled=*/true);
  store()->SetExtensionContentSetting(
      ext_id, pattern, pattern, ContentSettingsType::COOKIES,
      CONTENT_SETTING_ALLOW, ChromeSettingScope::kRegular);
  store()->SetExtensionContentSetting(
      ext_id, pattern, pattern, ContentSettingsType::COOKIES,
      CONTENT_SETTING_ALLOW, ChromeSettingScope::kIncognitoSessionOnly);
  ExtensionPrefs::Get(browser_context())->SetIsIncognitoEnabled(ext_id, false);

  StrictMock<MockContentSettingsStoreObserver> observer;
  store()->AddObserver(&observer);

  // Loading the extension syncs `incognito_enabled` to false before enabling
  // the entry, so only regular observers are notified and `GetRule()` stays
  // null for incognito reads even inside the observer callback.
  EXPECT_CALL(observer, OnContentSettingChanged(ext_id, /*incognito=*/false))
      .WillOnce([&] {
        EXPECT_FALSE(store()->GetRule(url, url, ContentSettingsType::COOKIES,
                                      /*off_the_record=*/true));
      });
  service()->OnExtensionLoaded(browser_context(), extension.get());
  Mock::VerifyAndClear(&observer);
  store()->RemoveObserver(&observer);

  EXPECT_FALSE(store()->GetRule(url, url, ContentSettingsType::COOKIES,
                                /*off_the_record=*/true));
}

// Tests that `ContentSettingsService::OnExtensionUnloaded()` resets incognito
// access so a subsequent `OnExtensionStateChanged(id, true)` before
// `OnExtensionLoaded()` does not expose stale incognito rules.
TEST_F(ContentSettingsServiceTest, OnExtensionUnloadedResetsIncognitoState) {
  const GURL url("https://example.com/");
  const ContentSettingsPattern pattern = ContentSettingsPattern::FromURL(url);
  scoped_refptr<const Extension> extension = ExtensionBuilder("Test").Build();
  const ExtensionId& ext_id = extension->id();

  // Register and load the extension with incognito access allowed.
  service()->OnExtensionRegistered(ext_id, base::Time::Now(),
                                   /*is_enabled=*/false);
  ExtensionPrefs::Get(browser_context())->SetIsIncognitoEnabled(ext_id, true);
  store()->SetExtensionContentSetting(
      ext_id, pattern, pattern, ContentSettingsType::COOKIES,
      CONTENT_SETTING_ALLOW, ChromeSettingScope::kIncognitoSessionOnly);
  service()->OnExtensionLoaded(browser_context(), extension.get());
  ASSERT_TRUE(store()->GetRule(url, url, ContentSettingsType::COOKIES,
                               /*off_the_record=*/true));

  // Unload the extension and simulate `OnExtensionStateChanged(..., true)`
  // running before `OnExtensionLoaded()` during reload or re-enable.
  service()->OnExtensionUnloaded(browser_context(), extension.get(),
                                 UnloadedExtensionReason::DISABLE);
  service()->OnExtensionStateChanged(ext_id, /*state=*/true);

  EXPECT_FALSE(store()->GetRule(url, url, ContentSettingsType::COOKIES,
                                /*off_the_record=*/true));
}

}  // namespace extensions
