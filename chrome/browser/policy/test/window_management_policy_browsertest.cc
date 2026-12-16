// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string_view>
#include <utility>

#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/policy/policy_test_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_enums.mojom.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/policy_constants.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/test/scoped_feature_list.h"
#include "components/permissions/features.h"
#include "ui/android/display_android_manager.h"
#endif  // BUILDFLAG(IS_ANDROID)

namespace policy {

namespace {

constexpr char kGetScreensScript[] = R"(
  (async () => {
    try {
      const screenDetails = await self.getScreenDetails();
    } catch {
      return 'error';
    }
    try {
      return (await navigator.permissions.query({name:'window-management'}))
              .state;
    } catch {
      return "permission_error";
    }
  })();
)";

constexpr char kCheckPermissionScript[] = R"(
  (async () => {
    try {
      return (await navigator.permissions.query({name:'window-management'}))
              .state;
     } catch {
      return 'permission_error';
    }
  })();
)";

struct PolicySet {
  const char* default_setting;
  const char* allowed_for_urls_setting;
  const char* blocked_for_urls_setting;
};

class PolicyTestWindowManagement
    : public PolicyTest,
      public testing::WithParamInterface<PolicySet> {
 protected:
#if BUILDFLAG(IS_ANDROID)
  void SetUpOnMainThread() override {
    PolicyTest::SetUpOnMainThread();
    prev_display_topology_available_ =
        ui::DisplayAndroidManager::IsDisplayTopologyAvailable();
    ui::DisplayAndroidManager::SetIsDisplayTopologyAvailableForTesting(true);
  }

  void TearDownOnMainThread() override {
    ui::DisplayAndroidManager::SetIsDisplayTopologyAvailableForTesting(
        prev_display_topology_available_);
    PolicyTest::TearDownOnMainThread();
  }
#endif  // BUILDFLAG(IS_ANDROID)

  void ExpectDefaultSetting(ContentSetting expected_setting,
                            content_settings::ProviderType expected_provider,
                            std::string_view expected_permission) {
    HostContentSettingsMap* host_content_settings_map =
        HostContentSettingsMapFactory::GetForProfile(
            chrome_test_utils::GetProfile(this));
    content_settings::ProviderType provider =
        content_settings::ProviderType::kNone;
    EXPECT_EQ(expected_setting,
              host_content_settings_map->GetDefaultContentSetting(
                  ContentSettingsType::WINDOW_MANAGEMENT, &provider));
    EXPECT_EQ(expected_provider, provider);
    EXPECT_EQ(expected_permission,
              EvalJs(chrome_test_utils::GetActiveWebContents(this),
                     kCheckPermissionScript));
  }

  const PolicySet& PolicySet() const { return GetParam(); }

 private:
#if BUILDFLAG(IS_ANDROID)
  base::test::ScopedFeatureList scoped_feature_list_{
      permissions::features::kAndroidWindowManagementWebApi};
  bool prev_display_topology_available_ = false;
#endif  // BUILDFLAG(IS_ANDROID)
};

IN_PROC_BROWSER_TEST_P(PolicyTestWindowManagement, DefaultSetting) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url(embedded_test_server()->GetURL("/empty.html"));
  ASSERT_TRUE(NavigateToUrl(url, this));
  auto* tab = chrome_test_utils::GetActiveWebContents(this);

  // RejectsInvalidDefaultSetting: verify prohibited (1 = ALLOW) and
  // out-of-range (0, 4) values are rejected and clear an active BLOCK rule
  // instead of leaving stale policy state.
  {
    SCOPED_TRACE("RejectsInvalidDefaultSetting");
    for (int invalid_value : {1, 0, 4}) {
      SCOPED_TRACE(invalid_value);
      PolicyMap policies;
      SetPolicy(&policies, PolicySet().default_setting, base::Value(2));
      UpdateProviderPolicy(policies);
      ExpectDefaultSetting(CONTENT_SETTING_BLOCK,
                           content_settings::ProviderType::kPolicyProvider,
                           "denied");

      SetPolicy(&policies, PolicySet().default_setting,
                base::Value(invalid_value));
      UpdateProviderPolicy(policies);
      ExpectDefaultSetting(CONTENT_SETTING_ASK,
                           content_settings::ProviderType::kDefaultProvider,
                           "prompt");
    }

    // Verify recommended policy level is rejected and default stays ASK.
    PolicyMap recommended_policies;
    recommended_policies.Set(PolicySet().default_setting,
                             POLICY_LEVEL_RECOMMENDED, POLICY_SCOPE_USER,
                             POLICY_SOURCE_CLOUD, base::Value(2), nullptr);
    UpdateProviderPolicy(recommended_policies);
    ExpectDefaultSetting(CONTENT_SETTING_ASK,
                         content_settings::ProviderType::kDefaultProvider,
                         "prompt");
    UpdateProviderPolicy(PolicyMap());
  }

  Profile* profile = chrome_test_utils::GetProfile(this);
  HostContentSettingsMap* host_content_settings_map =
      HostContentSettingsMapFactory::GetForProfile(profile);
  HostContentSettingsMap* otr_map =
      HostContentSettingsMapFactory::GetForProfile(
          profile->GetPrimaryOTRProfile(/*create_if_needed=*/true));
  // DefaultSetting: verify default policy behavior on regular and OTR profiles.
  {
    SCOPED_TRACE("DefaultSetting");
    EXPECT_EQ(CONTENT_SETTING_ASK,
              host_content_settings_map->GetDefaultContentSetting(
                  ContentSettingsType::WINDOW_MANAGEMENT, nullptr));
    EXPECT_EQ(CONTENT_SETTING_ASK,
              host_content_settings_map->GetContentSetting(
                  url, url, ContentSettingsType::WINDOW_MANAGEMENT));

    EXPECT_EQ("prompt", EvalJs(tab, kCheckPermissionScript));

    PolicyMap policies;
    SetPolicy(&policies, PolicySet().default_setting, base::Value(2));
    UpdateProviderPolicy(policies);

    EXPECT_EQ(CONTENT_SETTING_BLOCK,
              host_content_settings_map->GetDefaultContentSetting(
                  ContentSettingsType::WINDOW_MANAGEMENT, nullptr));
    EXPECT_EQ(CONTENT_SETTING_BLOCK,
              host_content_settings_map->GetContentSetting(
                  url, url, ContentSettingsType::WINDOW_MANAGEMENT));
    content_settings::ProviderType otr_provider =
        content_settings::ProviderType::kNone;
    EXPECT_EQ(CONTENT_SETTING_BLOCK,
              otr_map->GetDefaultContentSetting(
                  ContentSettingsType::WINDOW_MANAGEMENT, &otr_provider));
    EXPECT_EQ(content_settings::ProviderType::kPolicyProvider, otr_provider);

    EXPECT_EQ("denied", EvalJs(tab, kCheckPermissionScript));
    EXPECT_EQ("error", EvalJs(tab, kGetScreensScript));

    SetPolicy(&policies, PolicySet().default_setting, base::Value(3));
    UpdateProviderPolicy(policies);

    EXPECT_EQ(CONTENT_SETTING_ASK,
              host_content_settings_map->GetDefaultContentSetting(
                  ContentSettingsType::WINDOW_MANAGEMENT, nullptr));
    EXPECT_EQ(CONTENT_SETTING_ASK,
              host_content_settings_map->GetContentSetting(
                  url, url, ContentSettingsType::WINDOW_MANAGEMENT));
    EXPECT_EQ(CONTENT_SETTING_ASK,
              otr_map->GetDefaultContentSetting(
                  ContentSettingsType::WINDOW_MANAGEMENT, &otr_provider));
    EXPECT_EQ(content_settings::ProviderType::kPolicyProvider, otr_provider);

    EXPECT_EQ("prompt", EvalJs(tab, kCheckPermissionScript));
    UpdateProviderPolicy(PolicyMap());
  }

  // DefaultSettingOverridesUserSettings: verify policy overrides user
  // settings and clearing policy restores them.
  {
    SCOPED_TRACE("DefaultSettingOverridesUserSettings");
    host_content_settings_map->SetDefaultContentSetting(
        ContentSettingsType::WINDOW_MANAGEMENT, CONTENT_SETTING_BLOCK);
    host_content_settings_map->SetContentSettingDefaultScope(
        url, url, ContentSettingsType::WINDOW_MANAGEMENT,
        CONTENT_SETTING_ALLOW);

    ExpectDefaultSetting(CONTENT_SETTING_BLOCK,
                         content_settings::ProviderType::kDefaultProvider,
                         "granted");
    EXPECT_EQ(CONTENT_SETTING_ALLOW,
              host_content_settings_map->GetContentSetting(
                  url, url, ContentSettingsType::WINDOW_MANAGEMENT));

    PolicyMap policies;
    SetPolicy(&policies, PolicySet().default_setting, base::Value(2));
    UpdateProviderPolicy(policies);
    ExpectDefaultSetting(CONTENT_SETTING_BLOCK,
                         content_settings::ProviderType::kPolicyProvider,
                         "denied");
    EXPECT_EQ(CONTENT_SETTING_BLOCK,
              host_content_settings_map->GetContentSetting(
                  url, url, ContentSettingsType::WINDOW_MANAGEMENT));
    EXPECT_EQ("error", EvalJs(tab, kGetScreensScript));

    SetPolicy(&policies, PolicySet().default_setting, base::Value(3));
    UpdateProviderPolicy(policies);
    ExpectDefaultSetting(CONTENT_SETTING_ASK,
                         content_settings::ProviderType::kPolicyProvider,
                         "prompt");
    EXPECT_EQ(CONTENT_SETTING_ASK,
              host_content_settings_map->GetContentSetting(
                  url, url, ContentSettingsType::WINDOW_MANAGEMENT));

    UpdateProviderPolicy(PolicyMap());
    ExpectDefaultSetting(CONTENT_SETTING_BLOCK,
                         content_settings::ProviderType::kDefaultProvider,
                         "granted");
    EXPECT_EQ(CONTENT_SETTING_ALLOW,
              host_content_settings_map->GetContentSetting(
                  url, url, ContentSettingsType::WINDOW_MANAGEMENT));
  }
}

IN_PROC_BROWSER_TEST_P(PolicyTestWindowManagement, UrlSettings) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url(embedded_test_server()->GetURL("/empty.html"));
  ASSERT_TRUE(NavigateToUrl(url, this));
  auto* tab = chrome_test_utils::GetActiveWebContents(this);
  HostContentSettingsMap* host_content_settings_map =
      HostContentSettingsMapFactory::GetForProfile(
          chrome_test_utils::GetProfile(this));

  {
    SCOPED_TRACE("AllowedForUrlsSettings");
    auto eval_no_gesture = [tab](const char* script) {
      return EvalJs(tab, script, content::EXECUTE_SCRIPT_NO_USER_GESTURE);
    };

    auto expect_url_setting =
        [&](ContentSetting expected_setting,
            content_settings::SettingSource expected_source,
            std::string_view expected_permission,
            std::string_view expected_screens_result) {
          content_settings::SettingInfo info;
          EXPECT_EQ(
              expected_setting,
              host_content_settings_map->GetContentSetting(
                  url, url, ContentSettingsType::WINDOW_MANAGEMENT, &info));
          EXPECT_EQ(expected_source, info.source);
          EXPECT_EQ(expected_permission,
                    eval_no_gesture(kCheckPermissionScript));
          EXPECT_EQ(expected_screens_result,
                    eval_no_gesture(kGetScreensScript));
        };

    EXPECT_EQ(CONTENT_SETTING_ASK,
              host_content_settings_map->GetDefaultContentSetting(
                  ContentSettingsType::WINDOW_MANAGEMENT, nullptr));
    expect_url_setting(CONTENT_SETTING_ASK,
                       content_settings::SettingSource::kUser, "prompt",
                       "error");

    // Verify the policy overrides an existing user-level block (dirty profile).
    host_content_settings_map->SetContentSettingDefaultScope(
        url, url, ContentSettingsType::WINDOW_MANAGEMENT,
        CONTENT_SETTING_BLOCK);
    expect_url_setting(CONTENT_SETTING_BLOCK,
                       content_settings::SettingSource::kUser, "denied",
                       "error");

    PolicyMap policies;
    base::ListValue list;
    list.Append(url.spec());
    SetPolicy(&policies, PolicySet().allowed_for_urls_setting,
              base::Value(std::move(list)));
    UpdateProviderPolicy(policies);

    EXPECT_EQ(CONTENT_SETTING_ASK,
              host_content_settings_map->GetDefaultContentSetting(
                  ContentSettingsType::WINDOW_MANAGEMENT, nullptr));
    EXPECT_EQ(false, eval_no_gesture("navigator.userActivation.isActive"));
    expect_url_setting(CONTENT_SETTING_ALLOW,
                       content_settings::SettingSource::kPolicy, "granted",
                       "granted");

    // Clearing the policy dynamically restores the underlying user block.
    UpdateProviderPolicy(PolicyMap());
    EXPECT_EQ(CONTENT_SETTING_ASK,
              host_content_settings_map->GetDefaultContentSetting(
                  ContentSettingsType::WINDOW_MANAGEMENT, nullptr));
    expect_url_setting(CONTENT_SETTING_BLOCK,
                       content_settings::SettingSource::kUser, "denied",
                       "error");

    // Same-URL overlap with the block policy fails closed to block.
    SetPolicy(&policies, PolicySet().blocked_for_urls_setting,
              base::Value(base::ListValue().Append(url.spec())));
    UpdateProviderPolicy(policies);
    expect_url_setting(CONTENT_SETTING_BLOCK,
                       content_settings::SettingSource::kPolicy, "denied",
                       "error");

    // Clear both policy and user-level rule before the next subcase.
    UpdateProviderPolicy(PolicyMap());
    host_content_settings_map->SetContentSettingDefaultScope(
        url, url, ContentSettingsType::WINDOW_MANAGEMENT,
        CONTENT_SETTING_DEFAULT);
  }

  {
    SCOPED_TRACE("BlockedForUrlsSettings");
    EXPECT_EQ(CONTENT_SETTING_ASK,
              host_content_settings_map->GetDefaultContentSetting(
                  ContentSettingsType::WINDOW_MANAGEMENT, nullptr));
    EXPECT_EQ(CONTENT_SETTING_ASK,
              host_content_settings_map->GetContentSetting(
                  url, url, ContentSettingsType::WINDOW_MANAGEMENT));
    EXPECT_EQ("prompt", EvalJs(tab, kCheckPermissionScript));

    PolicyMap policies;
    base::ListValue list;
    list.Append(url.spec());
    SetPolicy(&policies, PolicySet().blocked_for_urls_setting,
              base::Value(std::move(list)));
    UpdateProviderPolicy(policies);

    EXPECT_EQ(CONTENT_SETTING_ASK,
              host_content_settings_map->GetDefaultContentSetting(
                  ContentSettingsType::WINDOW_MANAGEMENT, nullptr));
    EXPECT_EQ(CONTENT_SETTING_BLOCK,
              host_content_settings_map->GetContentSetting(
                  url, url, ContentSettingsType::WINDOW_MANAGEMENT));
    EXPECT_EQ("denied", EvalJs(tab, kCheckPermissionScript));
    EXPECT_EQ("error", EvalJs(tab, kGetScreensScript));
  }
}

INSTANTIATE_TEST_SUITE_P(All,
                         PolicyTestWindowManagement,
                         ::testing::Values(
#if !BUILDFLAG(IS_ANDROID)
                             PolicySet{key::kDefaultWindowPlacementSetting,
                                       key::kWindowPlacementAllowedForUrls,
                                       key::kWindowPlacementBlockedForUrls},
#endif  // !BUILDFLAG(IS_ANDROID)
                             PolicySet{key::kDefaultWindowManagementSetting,
                                       key::kWindowManagementAllowedForUrls,
                                       key::kWindowManagementBlockedForUrls}));
}  // namespace

}  // namespace policy
