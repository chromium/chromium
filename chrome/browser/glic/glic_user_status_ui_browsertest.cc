// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>
#include <string_view>

#include "base/functional/bind.h"
#include "base/strings/strcat.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/enterprise/browser_management/management_service_factory.h"
#include "chrome/browser/glic/glic_user_status_code.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/chrome_pages.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "components/policy/core/common/management/scoped_management_service_override_for_testing.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "google_apis/gaia/gaia_auth_util.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"

namespace glic {
namespace {

constexpr char kQueryShadowJs[] = R"js(
  function queryShadow(selectors) {
    let el = document;
    for (let i = 0; i < selectors.length; ++i) {
      if (!el) {
        return null;
      }
      el = el.querySelector(selectors[i]);
      if (el && el.shadowRoot && i < selectors.length - 1) {
        el = el.shadowRoot;
      }
    }
    return el;
  }
  function querySubpage(selector) {
    return queryShadow([
      'settings-ui',
      'settings-main',
      'settings-ai-page-index',
      'settings-glic-subpage',
      selector,
    ]);
  }
)js";

// Browser test for the Glic user status UI.
// Verifies that the Glic button in the toolbar/tabstrip shows and hides based
// on the user's Glic status, and that the Glic settings subpage shows the
// admin-disabled notice and disables/re-enables toggles while preserving their
// checked states.
class GlicUserStatusUiBrowserTest : public GlicBrowserTest {
 public:
  GlicUserStatusUiBrowserTest() {
    scoped_feature_list_.InitAndEnableFeatureWithParameters(
        features::kGlicUserStatusCheck,
        {{features::kGlicUserStatusThrottleInterval.name, "100ms"}});
  }

  void SetUpOnMainThread() override {
    GlicBrowserTest::SetUpOnMainThread();
    service()->enabling().SetUserStatusFetchOverrideForTest(base::BindRepeating(
        &GlicUserStatusUiBrowserTest::UserStatusFetch, base::Unretained(this)));
  }

  content::WebContents* ActiveWebContents() {
    return GetTabListInterface()->GetActiveTab()->GetContents();
  }

  bool IsGlicButtonShown() {
    return BrowserElements::From(GetBrowser())
               ->GetElement(kGlicButtonElementId) != nullptr;
  }

  bool WaitForGlicButtonVisible(bool visible) {
    return base::test::RunUntil(
        [&]() { return IsGlicButtonShown() == visible; });
  }

  content::EvalJsResult EvalShadowJs(std::string_view script) {
    return content::EvalJs(ActiveWebContents(),
                           base::StrCat({kQueryShadowJs, script}));
  }

  bool WaitForGlicSettingsPage() {
    return base::test::RunUntil([&]() {
      return EvalShadowJs(R"js(
          (() => {
            return !!queryShadow([
              'settings-ui',
              'settings-main',
              'settings-ai-page-index',
              'settings-glic-page'
            ]);
          })()
        )js") == true;
    });
  }

  bool WaitForSettingsToggleEnabled(std::string_view element_id, bool enabled) {
    return base::test::RunUntil([&]() {
      return EvalShadowJs(content::JsReplace(
                 R"js(
            (() => {
              const el = querySubpage($1);
              return !!el && el.disabled === $2;
            })()
          )js",
                 element_id, !enabled)) == true;
    });
  }

  testing::AssertionResult SetToggleState(std::string_view element_id,
                                          bool state) {
    return content::ExecJs(
        ActiveWebContents(),
        base::StrCat({kQueryShadowJs, content::JsReplace(
                                          R"js(
          (() => {
            const el = querySubpage($1);
            if (!el) {
              throw new Error('Toggle not found: ' + $1);
            }
            if (el.checked !== $2) {
              el.click();
            }
          })()
        )js",
                                          element_id, state)}));
  }

  void ExpectToggleChecked(std::string_view element_id, bool expected) {
    EXPECT_EQ(expected, EvalShadowJs(content::JsReplace(
                            R"js(
          (() => {
            const el = querySubpage($1);
            if (!el) {
              throw new Error('Toggle not found: ' + $1);
            }
            return el.checked;
          })()
        )js",
                            element_id)));
  }

  bool WaitForDisabledByAdminNotice(bool shown) {
    const std::string disabled_notice =
        l10n_util::GetStringUTF8(IDS_SETTINGS_GLIC_POLICY_DISABLED_MESSAGE);
    return base::test::RunUntil([&]() {
      return EvalShadowJs(content::JsReplace(
                 R"js(
              (() => {
                const el = querySubpage(
                    ".section:has(cr-icon[icon='cr:domain'])");
                return $1 ? (!!el && el.textContent.includes($2)) : !el;
              })()
            )js",
                 shown, disabled_notice)) == true;
    });
  }

  void UserStatusFetch(
      base::OnceCallback<void(const CachedUserStatus&)> callback) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), user_status_));
  }

  CachedUserStatus user_status_{.user_status_code = UserStatusCode::ENABLED};

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

void UpdatePrimaryAccountToBeManaged(Profile* profile) {
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);
  CoreAccountInfo core_account_info =
      identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  AccountInfo account_info =
      identity_manager->FindExtendedAccountInfo(core_account_info);
  account_info =
      AccountInfo::Builder(account_info)
          .SetHostedDomain(gaia::ExtractDomainName(account_info.GetEmail()))
          .Build();
  signin::UpdateAccountInfoForAccount(identity_manager, account_info);
}

IN_PROC_BROWSER_TEST_F(GlicUserStatusUiBrowserTest,
                       GlicButtonVisibilityAndSettingsState) {
  Profile* profile = GetProfile();
  policy::ScopedManagementServiceOverrideForTesting platform_management(
      policy::ManagementServiceFactory::GetForProfile(profile),
      policy::EnterpriseManagementAuthority::CLOUD);
  UpdatePrimaryAccountToBeManaged(profile);

  ASSERT_FALSE(GlicEnabling::EnablementForProfile(profile).DisallowedByAdmin());

  // Open the Glic settings page.
  chrome::ShowSettingsSubPage(GetBrowser(), chrome::kGlicSettingsSubpage);
  ASSERT_TRUE(content::WaitForLoadStop(ActiveWebContents()));
  EXPECT_EQ(ActiveWebContents()->GetLastCommittedURL(),
            chrome::GetSettingsUrl(chrome::kGlicSettingsSubpage));
  ASSERT_TRUE(WaitForGlicSettingsPage());

  // The Glic related controls should be available and enabled.
  EXPECT_TRUE(WaitForGlicButtonVisible(true));
  EXPECT_TRUE(WaitForDisabledByAdminNotice(false));
  EXPECT_TRUE(WaitForSettingsToggleEnabled("#launcherToggle", true));
  EXPECT_TRUE(WaitForSettingsToggleEnabled("#geolocationToggle", true));
  EXPECT_TRUE(WaitForSettingsToggleEnabled("#microphoneToggle", true));
  EXPECT_TRUE(WaitForSettingsToggleEnabled("#tabAccessToggle", true));

  // Flip some of these settings so we can check that these settings are
  // used when re-enabled.
  ASSERT_TRUE(SetToggleState("#geolocationToggle", true));
  ASSERT_TRUE(SetToggleState("#microphoneToggle", false));

  // Learn that Glic is disabled.
  user_status_.user_status_code = UserStatusCode::DISABLED_BY_ADMIN;
  service()->enabling().UpdateUserStatusWithThrottling();

  // The Glic related controls should be hidden or disabled.
  EXPECT_TRUE(WaitForGlicButtonVisible(false));
  EXPECT_TRUE(WaitForDisabledByAdminNotice(true));
  EXPECT_TRUE(WaitForSettingsToggleEnabled("#launcherToggle", false));
  EXPECT_TRUE(WaitForSettingsToggleEnabled("#geolocationToggle", false));
  EXPECT_TRUE(WaitForSettingsToggleEnabled("#microphoneToggle", false));
  EXPECT_TRUE(WaitForSettingsToggleEnabled("#tabAccessToggle", false));

  // Learn that Glic is enabled.
  user_status_.user_status_code = UserStatusCode::ENABLED;
  service()->enabling().UpdateUserStatusWithThrottling();

  // The Glic related controls should be available and enabled.
  EXPECT_TRUE(WaitForGlicButtonVisible(true));
  EXPECT_TRUE(WaitForDisabledByAdminNotice(false));
  EXPECT_TRUE(WaitForSettingsToggleEnabled("#launcherToggle", true));
  EXPECT_TRUE(WaitForSettingsToggleEnabled("#geolocationToggle", true));
  EXPECT_TRUE(WaitForSettingsToggleEnabled("#microphoneToggle", true));
  EXPECT_TRUE(WaitForSettingsToggleEnabled("#tabAccessToggle", true));

  // Check that the settings we flipped earlier are still there.
  ExpectToggleChecked("#geolocationToggle", true);
  ExpectToggleChecked("#microphoneToggle", false);
}

}  // namespace
}  // namespace glic
