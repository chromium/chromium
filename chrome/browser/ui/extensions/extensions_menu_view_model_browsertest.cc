// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/extensions/extensions_menu_view_model.h"

#include <string>
#include <string_view>

#include "base/callback_list.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/allow_check_is_test_for_testing.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/threading/thread_restrictions.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/extensions/extension_action_runner.h"
#include "chrome/browser/extensions/extension_browsertest.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/extensions/extension_view_host.h"
#include "chrome/browser/feature_engagement/tracker_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/extensions/extension_action_delegate.h"
#include "chrome/grit/generated_resources.h"
#include "components/crx_file/id_util.h"
#include "components/feature_engagement/public/event_constants.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/feature_engagement/test/mock_tracker.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/test_navigation_observer.h"
#include "extensions/browser/disable_reason.h"
#include "extensions/browser/extension_registrar.h"
#include "extensions/browser/extension_util.h"
#include "extensions/browser/host_access_request_helper.h"
#include "extensions/browser/permissions/permissions_updater.h"
#include "extensions/browser/permissions/scripting_permissions_modifier.h"
#include "extensions/browser/permissions/site_permissions_helper.h"
#include "extensions/browser/permissions_manager.h"
#include "extensions/browser/unloaded_extension_reason.h"
#include "extensions/buildflags/buildflags.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_builder.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/manifest_constants.h"
#include "extensions/test/permissions_manager_waiter.h"
#include "extensions/test/test_extension_dir.h"
#include "net/base/filename_util.h"
#include "net/dns/mock_host_resolver.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/gfx/geometry/size.h"

static_assert(BUILDFLAG(ENABLE_EXTENSIONS_CORE));

namespace {

using PermissionsManager = extensions::PermissionsManager;
using SitePermissionsHelper = extensions::SitePermissionsHelper;

// A fake implementation of ExtensionActionDelegate that does nothing.
class FakeExtensionActionDelegate : public ExtensionActionDelegate {
 public:
  void AttachToModel(ExtensionActionViewModel* model) override {}
  void DetachFromModel() override {}
  void RegisterCommand() override {}
  void UnregisterCommand() override {}
  bool IsShowingPopup() const override { return false; }
  void HidePopup() override {}
  gfx::NativeView GetPopupNativeViewForTesting() override {
    return gfx::NativeView();
  }
  void TriggerPopup(std::unique_ptr<extensions::ExtensionViewHost> host,
                    PopupShowAction show_action,
                    bool by_user,
                    ShowPopupCallback callback) override {}
  void ShowContextMenuAsFallback() override {}
  void CloseExtensionsMenuIfOpen() override {}
};

// The test delegate that acts as the factory for Action ViewModels.
class TestExtensionsMenuDelegate : public ExtensionsMenuViewModel::Delegate {
 public:
  explicit TestExtensionsMenuDelegate(BrowserWindowInterface* browser)
      : browser_(browser) {}
  ~TestExtensionsMenuDelegate() override = default;

  void SetActiveWebContents(content::WebContents* web_contents) {
    web_contents_ = web_contents;
  }

  // ExtensionsMenuViewModel::Delegate:
  content::WebContents* GetActiveWebContents() const override {
    return web_contents_;
  }

  std::unique_ptr<ExtensionActionViewModel> CreateActionViewModel(
      const extensions::ExtensionId& extension_id) override {
    return ExtensionActionViewModel::Create(
        extension_id, browser_,
        std::make_unique<FakeExtensionActionDelegate>());
  }

 private:
  raw_ptr<BrowserWindowInterface> browser_;
  raw_ptr<content::WebContents> web_contents_ = nullptr;
};

}  // namespace

class ExtensionsMenuViewModelBrowserTest
    : public extensions::ExtensionBrowserTest {
 public:
  ExtensionsMenuViewModelBrowserTest() = default;
  ~ExtensionsMenuViewModelBrowserTest() override = default;

  // Adds a basic extension.
  scoped_refptr<const extensions::Extension> AddExtension(
      const std::string& name);

  // Adds an extension with the given `host_permission`.
  scoped_refptr<const extensions::Extension> AddExtensionWithHostPermission(
      const std::string& name,
      const std::string& host_permission);

  // Adds an extension with `activeTab` permission.
  scoped_refptr<const extensions::Extension> AddActiveTabExtension(
      const std::string& name);

  // Adds an enterprise-installed extension.
  scoped_refptr<const extensions::Extension> AddEnterpriseExtension(
      const std::string& name,
      const std::vector<std::string>& permissions,
      const std::vector<std::string>& host_permissions);

  // Adds an `extension` with the given `host_permissions`,
  // `permissions` and `location`.
  scoped_refptr<const extensions::Extension> AddExtension(
      const std::string& name,
      const std::vector<std::string>& permissions,
      const std::vector<std::string>& host_permissions,
      extensions::mojom::ManifestLocation location =
          extensions::mojom::ManifestLocation::kUnpacked);

  // Adds a policy restriction blocking access to sites matching `pattern`.
  void AddPolicyBlockedSite(std::string_view pattern);

  // Navigates the active web contents to a URL on `host_name`.
  void NavigateTo(std::string_view host_name);

  // Writes a test page into a temporary directory owned by this fixture and
  // returns its file:// URL with `suffix` appended (e.g. "#section" or
  // "?foo=bar"). The temporary directory outlives the call, so the file
  // remains readable for the duration of the test.
  GURL CreateTempFileUrl(std::string_view suffix);

  ExtensionsMenuViewModel* menu_model() { return menu_model_.get(); }
  SitePermissionsHelper* permissions_helper() {
    return permissions_helper_.get();
  }
  PermissionsManager* permissions_manager() { return permissions_manager_; }

  // ExtensionBrowserTest:
  void SetUpOnMainThread() override;
  void TearDownOnMainThread() override;

 private:
  base::ScopedTempDir temp_dir_;
  std::unique_ptr<TestExtensionsMenuDelegate> menu_delegate_;
  std::unique_ptr<ExtensionsMenuViewModel> menu_model_;
  std::unique_ptr<SitePermissionsHelper> permissions_helper_;
  raw_ptr<PermissionsManager> permissions_manager_;
};

scoped_refptr<const extensions::Extension>
ExtensionsMenuViewModelBrowserTest::AddExtension(const std::string& name) {
  return AddExtension(name, /*permissions=*/{}, /*host_permissions=*/{});
}

scoped_refptr<const extensions::Extension>
ExtensionsMenuViewModelBrowserTest::AddExtensionWithHostPermission(
    const std::string& name,
    const std::string& host_permission) {
  return AddExtension(name, /*permissions=*/{}, {host_permission});
}

scoped_refptr<const extensions::Extension>
ExtensionsMenuViewModelBrowserTest::AddActiveTabExtension(
    const std::string& name) {
  return AddExtension(name, /*permissions=*/{"activeTab"},
                      /*host_permissions=*/{});
}

scoped_refptr<const extensions::Extension>
ExtensionsMenuViewModelBrowserTest::AddEnterpriseExtension(
    const std::string& name,
    const std::vector<std::string>& permissions,
    const std::vector<std::string>& host_permissions) {
  return AddExtension(name, permissions, host_permissions,
                      extensions::mojom::ManifestLocation::kExternalPolicy);
}

scoped_refptr<const extensions::Extension>
ExtensionsMenuViewModelBrowserTest::AddExtension(
    const std::string& name,
    const std::vector<std::string>& permissions,
    const std::vector<std::string>& host_permissions,
    extensions::mojom::ManifestLocation location) {
  scoped_refptr<const extensions::Extension> extension =
      extensions::ExtensionBuilder(name)
          .AddAPIPermissions(permissions)
          .AddHostPermissions(host_permissions)
          .SetLocation(location)
          .SetID(crx_file::id_util::GenerateId(name))
          .Build();
  extension_registrar()->AddExtension(extension.get());
  return extension;
}

void ExtensionsMenuViewModelBrowserTest::AddPolicyBlockedSite(
    std::string_view pattern) {
  URLPattern default_policy_blocked_pattern =
      URLPattern(URLPattern::SCHEME_ALL, pattern);
  extensions::URLPatternSet default_allowed_hosts;
  extensions::URLPatternSet default_blocked_hosts;
  default_blocked_hosts.AddPattern(default_policy_blocked_pattern);
  extensions::PermissionsData::SetDefaultPolicyHostRestrictions(
      extensions::util::GetBrowserContextId(profile()), default_blocked_hosts,
      default_allowed_hosts);
}

void ExtensionsMenuViewModelBrowserTest::NavigateTo(
    std::string_view host_name) {
  const GURL url = embedded_test_server()->GetURL(host_name, "/simple.html");
  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(), url));
}

GURL ExtensionsMenuViewModelBrowserTest::CreateTempFileUrl(
    std::string_view suffix) {
  base::ScopedAllowBlockingForTesting allow_blocking;

  if (!temp_dir_.IsValid()) {
    CHECK(temp_dir_.CreateUniqueTempDir());
  }

  constexpr char kTestHtml[] = "<html>test</html>";

  const base::FilePath file_path =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("page.html"));

  CHECK(base::WriteFile(file_path, kTestHtml));

  return GURL(net::FilePathToFileURL(file_path).spec() + std::string(suffix));
}

void ExtensionsMenuViewModelBrowserTest::SetUpOnMainThread() {
  ExtensionBrowserTest::SetUpOnMainThread();
  host_resolver()->AddRule("*", "127.0.0.1");
  ASSERT_TRUE(embedded_test_server()->Start());

  menu_delegate_ =
      std::make_unique<TestExtensionsMenuDelegate>(browser_window_interface());
  menu_model_ = std::make_unique<ExtensionsMenuViewModel>(
      browser_window_interface(), menu_delegate_.get());

  permissions_helper_ = std::make_unique<SitePermissionsHelper>(profile());
  permissions_manager_ = PermissionsManager::Get(profile());
}

void ExtensionsMenuViewModelBrowserTest::ExtensionsMenuViewModelBrowserTest::
    TearDownOnMainThread() {
  permissions_manager_ = nullptr;
  permissions_helper_.reset();
  menu_model_.reset();
  menu_delegate_.reset();
  ExtensionBrowserTest::TearDownOnMainThread();
}

// Tests that the extensions menu view model correctly updates the site access
// for an extension.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest, UpdateSiteAccess) {
  // Add extension that requests host permissions.
  scoped_refptr<const extensions::Extension> extension =
      AddExtensionWithHostPermission("Extension", "<all_urls>");

  // Navigate to a site the extension has site access to.
  const GURL url =
      embedded_test_server()->GetURL("example.com", "/simple.html");
  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(), url));
  content::WebContents* web_contents = GetActiveWebContents();

  // Verify default initial site access is "on all sites".
  EXPECT_EQ(permissions_manager()->GetUserSiteAccess(
                *extension, web_contents->GetLastCommittedURL()),
            PermissionsManager::UserSiteAccess::kOnAllSites);

  // Update site access to "on site".
  menu_model()->UpdateSiteAccess(
      extension->id(),
      web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin(),
      PermissionsManager::UserSiteAccess::kOnSite);
  EXPECT_EQ(permissions_helper()->GetSiteInteraction(*extension, web_contents),
            SitePermissionsHelper::SiteInteraction::kGranted);
  EXPECT_EQ(permissions_manager()->GetUserSiteAccess(
                *extension, web_contents->GetLastCommittedURL()),
            PermissionsManager::UserSiteAccess::kOnSite);

  // Update site access to "on click".
  menu_model()->UpdateSiteAccess(
      extension->id(),
      web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin(),
      PermissionsManager::UserSiteAccess::kOnClick);
  EXPECT_EQ(permissions_helper()->GetSiteInteraction(*extension, web_contents),
            SitePermissionsHelper::SiteInteraction::kWithheld);
  EXPECT_EQ(permissions_manager()->GetUserSiteAccess(
                *extension, web_contents->GetLastCommittedURL()),
            PermissionsManager::UserSiteAccess::kOnClick);
}

// Tests that the extensions menu view model correctly grants site access to an
// extension that requests hosts permissions and access is currently withheld.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest,
                       GrantSiteAccess_HostPermission) {
  // Add extension that requests host permissions, and withheld site access.
  scoped_refptr<const extensions::Extension> extension =
      AddExtensionWithHostPermission("Extension", "*://example.com/*");
  extensions::ScriptingPermissionsModifier modifier(profile(), extension);
  modifier.SetWithholdHostPermissions(true);

  // Navigate to a site the extension requested access to.
  const GURL url =
      embedded_test_server()->GetURL("example.com", "/simple.html");
  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(), url));
  content::WebContents* web_contents = GetActiveWebContents();

  // Verify site interaction is 'withheld' and site access is 'on click'
  EXPECT_EQ(permissions_helper()->GetSiteInteraction(*extension, web_contents),
            SitePermissionsHelper::SiteInteraction::kWithheld);
  EXPECT_EQ(permissions_manager()->GetUserSiteAccess(
                *extension, web_contents->GetLastCommittedURL()),
            PermissionsManager::UserSiteAccess::kOnClick);

  // Granting site access changes site interaction to 'granted' and site access
  // to 'on site'.
  menu_model()->GrantSiteAccess(
      extension->id(),
      web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin());
  EXPECT_EQ(permissions_helper()->GetSiteInteraction(*extension, web_contents),
            SitePermissionsHelper::SiteInteraction::kGranted);
  EXPECT_EQ(permissions_manager()->GetUserSiteAccess(
                *extension, web_contents->GetLastCommittedURL()),
            PermissionsManager::UserSiteAccess::kOnSite);
}

// Tests that the extensions menu view model correctly grants site
// access for an extension with activeTab permission.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest,
                       GrantSiteAccess_ActiveTab) {
  // Add extension with activeTab permission.
  scoped_refptr<const extensions::Extension> extension =
      AddActiveTabExtension("Extension");

  // Navigate to any (unrestricted) site.
  const GURL url =
      embedded_test_server()->GetURL("example.com", "/simple.html");
  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(), url));
  content::WebContents* web_contents = GetActiveWebContents();

  // Verify site interaction is 'activeTab' and site access is 'on click'
  EXPECT_EQ(permissions_manager()->GetUserSiteAccess(
                *extension, web_contents->GetLastCommittedURL()),
            PermissionsManager::UserSiteAccess::kOnClick);
  EXPECT_EQ(permissions_helper()->GetSiteInteraction(*extension, web_contents),
            SitePermissionsHelper::SiteInteraction::kActiveTab);

  // Granting site access changes site interaction to 'granted' but site access
  // remains 'on click', since it's a one-time grant.
  menu_model()->GrantSiteAccess(
      extension->id(),
      web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin());
  EXPECT_EQ(permissions_helper()->GetSiteInteraction(*extension, web_contents),
            SitePermissionsHelper::SiteInteraction::kGranted);
  EXPECT_EQ(permissions_manager()->GetUserSiteAccess(
                *extension, web_contents->GetLastCommittedURL()),
            PermissionsManager::UserSiteAccess::kOnClick);
}

// Tests that the extensions menu view model fails to grant site access if the
// origin changes.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest,
                       GrantSiteAccess_FailsIfOriginChanges) {
  // Add extension that requests host permissions and withheld site access.
  scoped_refptr<const extensions::Extension> extension =
      AddExtensionWithHostPermission("Extension", "*://example.com/*");
  extensions::ScriptingPermissionsModifier modifier(profile(), extension);
  modifier.SetWithholdHostPermissions(true);

  // Navigate to a site the extension requested access to.
  const GURL urlA =
      embedded_test_server()->GetURL("example.com", "/simple.html");
  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(), urlA));
  content::WebContents* web_contents = GetActiveWebContents();
  auto originA = web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin();

  // Verify site interaction and site access are withheld.
  EXPECT_EQ(permissions_helper()->GetSiteInteraction(*extension, web_contents),
            SitePermissionsHelper::SiteInteraction::kWithheld);
  EXPECT_EQ(permissions_manager()->GetUserSiteAccess(
                *extension, web_contents->GetLastCommittedURL()),
            PermissionsManager::UserSiteAccess::kOnClick);

  // Simulate navigation to another site before user clicks.
  const GURL urlB = embedded_test_server()->GetURL("other.com", "/simple.html");
  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(), urlB));

  // Try to grant site access using the OLD origin.
  menu_model()->GrantSiteAccess(extension->id(), originA);

  // Verify that site access was NOT granted because the origin changed.
  // On the new site (other.com), interaction should be kNone since it didn't
  // request it.
  EXPECT_EQ(permissions_helper()->GetSiteInteraction(*extension, web_contents),
            SitePermissionsHelper::SiteInteraction::kNone);

  // And site access for example.com should still be kOnClick (withheld).
  EXPECT_EQ(permissions_manager()->GetUserSiteAccess(*extension, urlA),
            PermissionsManager::UserSiteAccess::kOnClick);
}

// Tests that the extensions menu view model fails to update site access if the
// origin changes.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest,
                       UpdateSiteAccess_FailsIfOriginChanges) {
  // Add extension that requests host permissions and withheld site access.
  scoped_refptr<const extensions::Extension> extension =
      AddExtensionWithHostPermission("Extension", "*://example.com/*");
  extensions::ScriptingPermissionsModifier modifier(profile(), extension);
  modifier.SetWithholdHostPermissions(true);

  // Navigate to a site the extension requested access to.
  const GURL urlA =
      embedded_test_server()->GetURL("example.com", "/simple.html");
  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(), urlA));
  content::WebContents* web_contents = GetActiveWebContents();
  auto originA = web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin();

  // Verify site interaction and site access are withheld.
  EXPECT_EQ(permissions_helper()->GetSiteInteraction(*extension, web_contents),
            SitePermissionsHelper::SiteInteraction::kWithheld);
  EXPECT_EQ(permissions_manager()->GetUserSiteAccess(
                *extension, web_contents->GetLastCommittedURL()),
            PermissionsManager::UserSiteAccess::kOnClick);

  // Simulate navigation to another site before user clicks.
  const GURL urlB = embedded_test_server()->GetURL("other.com", "/simple.html");
  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(), urlB));

  // Try to update site access using the previous origin.
  menu_model()->UpdateSiteAccess(extension->id(), originA,
                                 PermissionsManager::UserSiteAccess::kOnSite);

  // Verify that site access was NOT granted because the origin changed.
  EXPECT_EQ(permissions_helper()->GetSiteInteraction(*extension, web_contents),
            SitePermissionsHelper::SiteInteraction::kNone);

  // And site access for example.com should still be kOnClick (withheld).
  EXPECT_EQ(permissions_manager()->GetUserSiteAccess(*extension, urlA),
            PermissionsManager::UserSiteAccess::kOnClick);
}

// Tests that the extensions menu view model correctly revokes site access to an
// extension that requests hosts permissions and access is currently granted.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest,
                       RevokeSiteAccess_HostPermission) {
  // Add extension that requests host permissions, which are granted by default.
  scoped_refptr<const extensions::Extension> extension =
      AddExtensionWithHostPermission("Extension", "*://example.com/*");

  // Navigate to a site the extension requested access to.
  const GURL url =
      embedded_test_server()->GetURL("example.com", "/simple.html");
  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(), url));
  content::WebContents* web_contents = GetActiveWebContents();

  // Verify site interaction is 'granted' and site access is 'on site'
  EXPECT_EQ(permissions_helper()->GetSiteInteraction(*extension, web_contents),
            SitePermissionsHelper::SiteInteraction::kGranted);
  EXPECT_EQ(permissions_manager()->GetUserSiteAccess(
                *extension, web_contents->GetLastCommittedURL()),
            PermissionsManager::UserSiteAccess::kOnSite);

  // Revoking site access changes site interaction to 'withheld' and site access
  // to 'on click'
  menu_model()->RevokeSiteAccess(
      extension->id(),
      web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin());
  EXPECT_EQ(permissions_helper()->GetSiteInteraction(*extension, web_contents),
            SitePermissionsHelper::SiteInteraction::kWithheld);
  EXPECT_EQ(permissions_manager()->GetUserSiteAccess(
                *extension, web_contents->GetLastCommittedURL()),
            PermissionsManager::UserSiteAccess::kOnClick);
}

// Tests that the extensions menu view model correctly revokes site
// access for an extension with granted activeTab permission.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest,
                       RevokeSiteAccess_ActiveTab) {
  // Add extension with activeTab permission.
  scoped_refptr<const extensions::Extension> extension =
      AddActiveTabExtension("Extension");

  // Navigate to any (unrestricted) site.
  const GURL url =
      embedded_test_server()->GetURL("example.com", "/simple.html");
  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(), url));
  content::WebContents* web_contents = GetActiveWebContents();

  // Grant one-time site access to the extension.
  extensions::ExtensionActionRunner* action_runner =
      extensions::ExtensionActionRunner::GetForWebContents(web_contents);
  ASSERT_TRUE(action_runner);
  action_runner->GrantTabPermissions({extension.get()}, base::DoNothing());
  EXPECT_EQ(permissions_helper()->GetSiteInteraction(*extension, web_contents),
            SitePermissionsHelper::SiteInteraction::kGranted);
  EXPECT_EQ(permissions_manager()->GetUserSiteAccess(
                *extension, web_contents->GetLastCommittedURL()),
            PermissionsManager::UserSiteAccess::kOnClick);

  // Revoking site access changes site interaction to 'activeTab' and site
  // access remains 'on click'.
  menu_model()->RevokeSiteAccess(
      extension->id(),
      web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin());
  EXPECT_EQ(permissions_helper()->GetSiteInteraction(*extension, web_contents),
            SitePermissionsHelper::SiteInteraction::kActiveTab);
  EXPECT_EQ(permissions_manager()->GetUserSiteAccess(
                *extension, web_contents->GetLastCommittedURL()),
            PermissionsManager::UserSiteAccess::kOnClick);
}

// Tests that the extensions menu view model correctly updates the site setting
// for an extension.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest, UpdateSiteSetting) {
  // Add extension that requests host permissions.
  scoped_refptr<const extensions::Extension> extension =
      AddExtensionWithHostPermission("Extension", "<all_urls>");

  // Navigate to a site the extension has site access to.
  const GURL url =
      embedded_test_server()->GetURL("example.com", "/simple.html");
  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(), url));
  auto origin = url::Origin::Create(url);

  // Verify default initial site setting is "customize by extension".
  EXPECT_EQ(permissions_manager()->GetUserSiteSetting(origin),
            PermissionsManager::UserSiteSetting::kCustomizeByExtension);

  // Update site setting to "block all extensions".
  menu_model()->UpdateSiteSetting(
      PermissionsManager::UserSiteSetting::kBlockAllExtensions);
  EXPECT_EQ(permissions_manager()->GetUserSiteSetting(origin),
            PermissionsManager::UserSiteSetting::kBlockAllExtensions);
}

// Tests that ExecuteAction triggers the extension action and records metrics.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest, ExecuteAction) {
  base::UserActionTester user_action_tester;
  constexpr char kActivatedUserAction[] =
      "Extensions.Toolbar.ExtensionActivatedFromMenu";

  auto extension = AddExtension("Test Extension");
  EXPECT_EQ(0, user_action_tester.GetActionCount(kActivatedUserAction));

  menu_model()->ExecuteAction(extension->id());
  EXPECT_EQ(1, user_action_tester.GetActionCount(kActivatedUserAction));

  // Note: Other tests verify whether the action was actually run (e.g. script
  // execution, popup creation). Here we only verify the action count because
  // that's the only logic handled specifically by this ViewModel.
}

// Tests that the extensions menu view model correctly dismisses a host access
// request for an extension.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest,
                       DismissHostAccessRequest) {
  // Add extension that requests host permissions, and withheld them.
  scoped_refptr<const extensions::Extension> extension =
      AddExtensionWithHostPermission("Extension", "*://example.com/*");
  extensions::ScriptingPermissionsModifier modifier(profile(), extension);
  modifier.SetWithholdHostPermissions(true);

  // Navigate to a site.
  const GURL url =
      embedded_test_server()->GetURL("example.com", "/simple.html");
  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(), url));
  content::WebContents* web_contents = GetActiveWebContents();
  int tab_id = extensions::ExtensionTabUtil::GetTabId(web_contents);

  // Add a host access request.
  permissions_manager()->AddHostAccessRequest(web_contents, tab_id, *extension);
  EXPECT_TRUE(permissions_manager()->HasActiveHostAccessRequest(
      tab_id, extension->id()));

  // Dismiss the host access request.
  menu_model()->DismissHostAccessRequest(extension->id());

  // Verify the host access request was dismissed.
  EXPECT_FALSE(permissions_manager()->HasActiveHostAccessRequest(
      tab_id, extension->id()));
}

// Tests that the extensions menu view model correctly allows a host access
// request for an extension.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest,
                       AllowHostAccessRequest) {
  // Add extension that requests host permissions, and withheld them.
  scoped_refptr<const extensions::Extension> extension =
      AddExtensionWithHostPermission("Extension", "*://example.com/*");
  extensions::ScriptingPermissionsModifier modifier(profile(), extension);
  modifier.SetWithholdHostPermissions(true);

  // Navigate to a site.
  const GURL url =
      embedded_test_server()->GetURL("example.com", "/simple.html");
  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(), url));
  content::WebContents* web_contents = GetActiveWebContents();
  int tab_id = extensions::ExtensionTabUtil::GetTabId(web_contents);

  // Add a host access request.
  permissions_manager()->AddHostAccessRequest(web_contents, tab_id, *extension);
  EXPECT_TRUE(permissions_manager()->HasActiveHostAccessRequest(
      tab_id, extension->id()));
  EXPECT_EQ(permissions_manager()->GetUserSiteAccess(
                *extension, web_contents->GetLastCommittedURL()),
            PermissionsManager::UserSiteAccess::kOnClick);

  // Allow the host access request.
  extensions::PermissionsManagerWaiter waiter(
      PermissionsManager::Get(profile()));
  menu_model()->AllowHostAccessRequest(extension->id());
  waiter.WaitForExtensionPermissionsUpdate();

  // Verify the host access request was allowed and site access is now 'on
  // site'.
  EXPECT_FALSE(permissions_manager()->HasActiveHostAccessRequest(
      tab_id, extension->id()));
  EXPECT_EQ(permissions_manager()->GetUserSiteAccess(
                *extension, web_contents->GetLastCommittedURL()),
            PermissionsManager::UserSiteAccess::kOnSite);
}

// Tests that the extensions menu view model correctly updates whether to show
// host access requests in the toolbar for an extension.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest,
                       ShowHostAccessRequestsInToolbar) {
  // Add extension that requests host permissions.
  scoped_refptr<const extensions::Extension> extension =
      AddExtensionWithHostPermission("Extension", "*://example.com/*");

  // By default, extensions can show host access requests in the toolbar.
  EXPECT_TRUE(
      permissions_helper()->ShowAccessRequestsInToolbar(extension->id()));

  // Set to not show host access requests in the toolbar.
  menu_model()->ShowHostAccessRequestsInToolbar(extension->id(), false);
  EXPECT_FALSE(
      permissions_helper()->ShowAccessRequestsInToolbar(extension->id()));

  // Set to show host access requests in the toolbar.
  menu_model()->ShowHostAccessRequestsInToolbar(extension->id(), true);
  EXPECT_TRUE(
      permissions_helper()->ShowAccessRequestsInToolbar(extension->id()));
}

// Tests that the extensions menu view model correctly determines whether the
// site permissions page can be shown for an extension.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest,
                       CanShowSitePermissionsPage) {
  auto enterprise_extension =
      AddEnterpriseExtension("Enterprise", {}, {"<all_urls>"});
  auto no_permissions_extension = AddExtension("No Permissions");
  auto extension_with_permissions =
      AddExtensionWithHostPermission("Extension", "<all_urls>");

  // Only extension with requested host permissions can show site permissions
  // page on a non-restricted site.
  NavigateTo("example.com");
  EXPECT_FALSE(
      menu_model()->CanShowSitePermissionsPage(enterprise_extension->id()));
  EXPECT_FALSE(
      menu_model()->CanShowSitePermissionsPage(no_permissions_extension->id()));
  EXPECT_TRUE(menu_model()->CanShowSitePermissionsPage(
      extension_with_permissions->id()));

  // No extension can show the site permission page on a restricted-site.
  const GURL restricted_url("chrome://extensions");
  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(), restricted_url));
  EXPECT_FALSE(
      menu_model()->CanShowSitePermissionsPage(enterprise_extension->id()));
  EXPECT_FALSE(
      menu_model()->CanShowSitePermissionsPage(no_permissions_extension->id()));
  EXPECT_FALSE(menu_model()->CanShowSitePermissionsPage(
      extension_with_permissions->id()));
}

// Tests that GetActionButtonState returns the correct state when the extension
// has no action.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest,
                       GetActionButtonState_NoAction) {
  auto extension = AddExtension("Test Extension");

  NavigateTo("example.com");

  auto button_state =
      menu_model()->GetActionButtonState(extension->id(), gfx::Size());

  // Button is disabled when the extension has no action.
  EXPECT_EQ(button_state.text, u"Test Extension");
  EXPECT_EQ(button_state.tooltip_text, u"Test Extension");
  EXPECT_EQ(button_state.status,
            ExtensionsMenuViewModel::ControlState::Status::kDisabled);
  EXPECT_FALSE(button_state.icon.IsEmpty());
}

// Tests that GetActionButtonState returns the correct state when the extension
// has an action.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest,
                       GetActionButtonState_Action) {
  scoped_refptr<const extensions::Extension> extension =
      extensions::ExtensionBuilder("Test Extension")
          .SetManifestKey(
              extensions::manifest_keys::kAction,
              base::DictValue().Set("default_title", "Custom Tooltip"))
          .Build();
  extension_registrar()->AddExtension(extension.get());

  NavigateTo("example.com");

  auto button_state =
      menu_model()->GetActionButtonState(extension->id(), gfx::Size());

  // Button is enabled when extension has an action.
  EXPECT_EQ(button_state.text, u"Test Extension");
  EXPECT_EQ(button_state.tooltip_text, u"Custom Tooltip");
  EXPECT_EQ(button_state.status,
            ExtensionsMenuViewModel::ControlState::Status::kEnabled);
  EXPECT_FALSE(button_state.icon.IsEmpty());
}

// Tests that GetContextMenuButtonState returns the correct state based on
// the extension's pinning status.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest,
                       GetContextMenuButtonState) {
  auto extension = AddExtension("Test Extension");

  // Verify the context menu button state when the extension is unpinned (by
  // default).
  ExtensionsMenuViewModel::ControlState state =
      menu_model()->GetContextMenuButtonState(extension->id());
  EXPECT_FALSE(state.is_on);
  EXPECT_EQ(state.accessible_name, u"See more options for Test Extension");

  // Verify the context menu button state when the extension is pinned.
  ToolbarActionsModel::Get(profile())->SetActionVisibility(extension->id(),
                                                           true);
  state = menu_model()->GetContextMenuButtonState(extension->id());
  EXPECT_TRUE(state.is_on);
  EXPECT_EQ(state.accessible_name,
            u"Test Extension is pinned. See more options.");
}

// Tests that the extensions menu view model correctly gets the site settings
// for the current site.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest,
                       GetSiteSettingsState) {
  // Add an extension that requests host permissions.
  AddExtensionWithHostPermission("Extension", "<all_urls>");

  // Navigate to a site that the extension requests access to.
  NavigateTo("example.com");

  // Verify the site settings when the user can customize the site's access.
  ExtensionsMenuViewModel::SiteSettingsState site_settings_state =
      menu_model()->GetSiteSettingsState();
  EXPECT_FALSE(site_settings_state.has_tooltip);
  EXPECT_EQ(site_settings_state.toggle.status,
            ExtensionsMenuViewModel::ControlState::Status::kEnabled);
  EXPECT_TRUE(site_settings_state.toggle.is_on);
  EXPECT_EQ(site_settings_state.toggle.tooltip_text,
            l10n_util::GetStringUTF16(
                IDS_EXTENSIONS_MENU_SITE_SETTINGS_TOGGLE_ON_TOOLTIP));

  // Update the user site setting to block all extensions on the current site.
  menu_model()->UpdateSiteSetting(
      PermissionsManager::UserSiteSetting::kBlockAllExtensions);

  // Verify the site settings when the user has blocked access to the current
  // site.
  site_settings_state = menu_model()->GetSiteSettingsState();
  EXPECT_FALSE(site_settings_state.has_tooltip);
  EXPECT_EQ(site_settings_state.toggle.status,
            ExtensionsMenuViewModel::ControlState::Status::kEnabled);
  EXPECT_FALSE(site_settings_state.toggle.is_on);
  EXPECT_EQ(site_settings_state.toggle.tooltip_text,
            l10n_util::GetStringUTF16(
                IDS_EXTENSIONS_MENU_SITE_SETTINGS_TOGGLE_OFF_TOOLTIP));

  // Navigate to restricted site.
  std::u16string restricted_site = u"chrome://extensions";
  const GURL restricted_url(restricted_site);
  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(), restricted_url));

  // Verify the site setting when the site is restricted
  site_settings_state = menu_model()->GetSiteSettingsState();
  EXPECT_FALSE(site_settings_state.has_tooltip);
  EXPECT_EQ(site_settings_state.toggle.status,
            ExtensionsMenuViewModel::ControlState::Status::kHidden);
  EXPECT_FALSE(site_settings_state.toggle.is_on);
  EXPECT_EQ(site_settings_state.toggle.tooltip_text, std::u16string());

  // Navigate to a policy blocked site.
  AddPolicyBlockedSite("*://*.policy-blocked.com/*");
  NavigateTo("policy-blocked.com");

  // Verify the site setting when the site is policy blocked.
  site_settings_state = menu_model()->GetSiteSettingsState();
  EXPECT_FALSE(site_settings_state.has_tooltip);
  EXPECT_EQ(site_settings_state.toggle.status,
            ExtensionsMenuViewModel::ControlState::Status::kHidden);
  EXPECT_FALSE(site_settings_state.toggle.is_on);
  EXPECT_EQ(site_settings_state.toggle.tooltip_text, std::u16string());

  // Verify site settings has a tooltip when the site is policy blocked but
  // there is an enterprise-installed extension with site access.
  AddEnterpriseExtension("Enterprise extension", /*permissions=*/{},
                         {"all_urls"});
  site_settings_state = menu_model()->GetSiteSettingsState();
  EXPECT_TRUE(site_settings_state.has_tooltip);
}

// Tests that the extensions menu view model correctly returns the extension's
// site access options state.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest,
                       GetExtensionSitePermissionsState) {
  scoped_refptr<const extensions::Extension> extension_A =
      AddExtensionWithHostPermission("Extension A", "*://a.com/*");
  scoped_refptr<const extensions::Extension> extension_with_all_hosts =
      AddExtensionWithHostPermission("Extension with all hosts", "<all_urls>");
  scoped_refptr<const extensions::Extension> extension_activeTab =
      AddActiveTabExtension("Extension with activeTab");

  // Verify the site access state for an extension with all host permissions
  // granted.
  NavigateTo("example.com");
  auto site_permissions = menu_model()->GetExtensionSitePermissionsState(
      extension_with_all_hosts->id(), gfx::Size());
  EXPECT_EQ(site_permissions.on_click_option.status,
            ExtensionsMenuViewModel::ControlState::Status::kEnabled);
  EXPECT_EQ(site_permissions.on_site_option.status,
            ExtensionsMenuViewModel::ControlState::Status::kEnabled);
  EXPECT_EQ(site_permissions.on_all_sites_option.status,
            ExtensionsMenuViewModel::ControlState::Status::kEnabled);
  EXPECT_FALSE(site_permissions.on_click_option.is_on);
  EXPECT_FALSE(site_permissions.on_site_option.is_on);
  EXPECT_TRUE(site_permissions.on_all_sites_option.is_on);

  // Verify the site permissions for an extension with only access to the
  // current site. 'on site' is enabled because the user can choose that option,
  // whereas 'on all sites' is not.
  NavigateTo("a.com");
  site_permissions = menu_model()->GetExtensionSitePermissionsState(
      extension_A->id(), gfx::Size());
  EXPECT_EQ(site_permissions.on_click_option.status,
            ExtensionsMenuViewModel::ControlState::Status::kEnabled);
  EXPECT_EQ(site_permissions.on_site_option.status,
            ExtensionsMenuViewModel::ControlState::Status::kEnabled);
  EXPECT_EQ(site_permissions.on_all_sites_option.status,
            ExtensionsMenuViewModel::ControlState::Status::kDisabled);
  EXPECT_FALSE(site_permissions.on_click_option.is_on);
  EXPECT_TRUE(site_permissions.on_site_option.is_on);
  EXPECT_FALSE(site_permissions.on_all_sites_option.is_on);

  // Update site access to 'on click'.
  menu_model()->UpdateSiteAccess(
      extension_A->id(),
      url::Origin::Create(GetActiveWebContents()->GetLastCommittedURL()),
      PermissionsManager::UserSiteAccess::kOnClick);

  // Verify the site permissions for an extension with site access withheld when
  // it's requesting access only to the current site. 'on site' is enabled
  // because the user can still choose that option, whereas 'on all sites' is
  // not.
  site_permissions = menu_model()->GetExtensionSitePermissionsState(
      extension_A->id(), gfx::Size());
  EXPECT_EQ(site_permissions.on_click_option.status,
            ExtensionsMenuViewModel::ControlState::Status::kEnabled);
  EXPECT_EQ(site_permissions.on_site_option.status,
            ExtensionsMenuViewModel::ControlState::Status::kEnabled);
  EXPECT_EQ(site_permissions.on_all_sites_option.status,
            ExtensionsMenuViewModel::ControlState::Status::kDisabled);
  EXPECT_TRUE(site_permissions.on_click_option.is_on);
  EXPECT_FALSE(site_permissions.on_site_option.is_on);
  EXPECT_FALSE(site_permissions.on_all_sites_option.is_on);

  // Verify the site permissions for an extension with only on click access
  site_permissions = menu_model()->GetExtensionSitePermissionsState(
      extension_activeTab->id(), gfx::Size());
  EXPECT_EQ(site_permissions.on_click_option.status,
            ExtensionsMenuViewModel::ControlState::Status::kEnabled);
  EXPECT_EQ(site_permissions.on_site_option.status,
            ExtensionsMenuViewModel::ControlState::Status::kDisabled);
  EXPECT_EQ(site_permissions.on_all_sites_option.status,
            ExtensionsMenuViewModel::ControlState::Status::kDisabled);
  EXPECT_TRUE(site_permissions.on_click_option.is_on);
  EXPECT_FALSE(site_permissions.on_site_option.is_on);
  EXPECT_FALSE(site_permissions.on_all_sites_option.is_on);
}

class ExtensionsMenuViewModelSiteAccessOptionsBrowserTest
    : public ExtensionsMenuViewModelBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  ExtensionsMenuViewModelSiteAccessOptionsBrowserTest() {
    if (GetParam()) {
      feature_list_.InitAndEnableFeature(
          extensions_features::kExtensionInstallSiteAccessOptions);
    } else {
      feature_list_.InitAndDisableFeature(
          extensions_features::kExtensionInstallSiteAccessOptions);
    }
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Tests that the site permissions page radio button text and descriptions
// respect `kExtensionInstallSiteAccessOptions`.
IN_PROC_BROWSER_TEST_P(ExtensionsMenuViewModelSiteAccessOptionsBrowserTest,
                       GetExtensionSitePermissionsState_OptionStrings) {
  scoped_refptr<const extensions::Extension> extension =
      AddExtensionWithHostPermission("Extension", "<all_urls>");
  NavigateTo("example.com");

  const bool feature_enabled = GetParam();
  auto site_permissions = menu_model()->GetExtensionSitePermissionsState(
      extension->id(), gfx::Size());
  EXPECT_EQ(
      site_permissions.on_click_option.text,
      l10n_util::GetStringUTF16(
          feature_enabled
              ? IDS_EXTENSIONS_MENU_SITE_PERMISSIONS_PAGE_SITE_ACCESS_ON_CLICK_TEXT_V2
              : IDS_EXTENSIONS_MENU_SITE_PERMISSIONS_PAGE_SITE_ACCESS_ON_CLICK_TEXT));
  EXPECT_EQ(
      site_permissions.on_all_sites_option.text,
      l10n_util::GetStringUTF16(
          IDS_EXTENSIONS_MENU_SITE_PERMISSIONS_PAGE_SITE_ACCESS_ON_ALL_SITES_TEXT));

  EXPECT_EQ(
      ExtensionsMenuViewModel::GetSiteAccessOptionDescription(
          PermissionsManager::UserSiteAccess::kOnClick),
      l10n_util::GetStringUTF16(
          feature_enabled
              ? IDS_EXTENSIONS_MENU_SITE_PERMISSIONS_PAGE_SITE_ACCESS_ON_CLICK_DESCRIPTION_V2
              : IDS_EXTENSIONS_MENU_SITE_PERMISSIONS_PAGE_SITE_ACCESS_ON_CLICK_DESCRIPTION));
  EXPECT_EQ(
      ExtensionsMenuViewModel::GetSiteAccessOptionDescription(
          PermissionsManager::UserSiteAccess::kOnSite),
      l10n_util::GetStringUTF16(
          feature_enabled
              ? IDS_EXTENSIONS_MENU_SITE_PERMISSIONS_PAGE_SITE_ACCESS_ON_SITE_DESCRIPTION_V2
              : IDS_EXTENSIONS_MENU_SITE_PERMISSIONS_PAGE_SITE_ACCESS_ON_SITE_DESCRIPTION));
  EXPECT_EQ(
      ExtensionsMenuViewModel::GetSiteAccessOptionDescription(
          PermissionsManager::UserSiteAccess::kOnAllSites),
      l10n_util::GetStringUTF16(
          feature_enabled
              ? IDS_EXTENSIONS_MENU_SITE_PERMISSIONS_PAGE_SITE_ACCESS_ON_ALL_SITES_DESCRIPTION_V2
              : IDS_EXTENSIONS_MENU_SITE_PERMISSIONS_PAGE_SITE_ACCESS_ON_ALL_SITES_DESCRIPTION));
}

INSTANTIATE_TEST_SUITE_P(All,
                         ExtensionsMenuViewModelSiteAccessOptionsBrowserTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "SiteAccessOptionsEnabled"
                                             : "SiteAccessOptionsDisabled";
                         });

// Tests that the extensions menu view model correctly returns the extension's
// show host access requests toggle.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest,
                       GetExtensionShowRequestsToggleState) {
  scoped_refptr<const extensions::Extension> extension =
      AddExtensionWithHostPermission("Extension", "<all_urls>");
  NavigateTo("example.com");

  // Verify the toggle state is by default enabled and on.
  auto toggle_state =
      menu_model()->GetExtensionShowRequestsToggleState(extension->id());
  EXPECT_EQ(toggle_state.status,
            ExtensionsMenuViewModel::ControlState::Status::kEnabled);
  EXPECT_TRUE(toggle_state.is_on);
  EXPECT_EQ(
      toggle_state.accessible_name,
      l10n_util::GetStringUTF16(
          IDS_EXTENSIONS_MENU_SITE_PERMISSIONS_PAGE_SHOW_REQUESTS_TOGGLE_ON));

  SitePermissionsHelper(profile()).SetShowAccessRequestsInToolbar(
      extension->id(), /*show_access_requests_in_toolbar=*/false);

  // Verify the toggle state is enabled and off.
  toggle_state =
      menu_model()->GetExtensionShowRequestsToggleState(extension->id());
  EXPECT_EQ(toggle_state.status,
            ExtensionsMenuViewModel::ControlState::Status::kEnabled);
  EXPECT_FALSE(toggle_state.is_on);
  EXPECT_EQ(
      toggle_state.accessible_name,
      l10n_util::GetStringUTF16(
          IDS_EXTENSIONS_MENU_SITE_PERMISSIONS_PAGE_SHOW_REQUESTS_TOGGLE_OFF));
}

// Tests the menu item state for an extension that did not request access to
// the current site.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest,
                       GetMenuEntryState_RestrictedSite) {
  // Add an extension that requests site access.
  auto extension = AddExtensionWithHostPermission("Extension", "<all_urls>");

  // Navigate to a restricted site.
  const GURL restricted_url("chrome://extensions");
  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(), restricted_url));

  // User cannot customize the extension's site access. Thus site access toggle
  // and site permissions button are always hidden.
  auto menu_entry_state =
      menu_model()->GetMenuEntryState(extension->id(), gfx::Size());
  EXPECT_EQ(menu_entry_state.site_access_toggle.status,
            ExtensionsMenuViewModel::ControlState::Status::kHidden);
  EXPECT_EQ(menu_entry_state.site_permissions_button.status,
            ExtensionsMenuViewModel::ControlState::Status::kHidden);
}

// Tests the menu item state for an extension that did not request access to
// the current site.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest,
                       GetMenuEntryState_PolicyBlockedSite) {
  // Add an extension that requests site access.
  auto extension = AddExtensionWithHostPermission("Extension", "<all_urls>");

  // Navigate to a policy-blocked site.
  AddPolicyBlockedSite("*://*.policy-blocked.com/*");
  NavigateTo("policy-blocked.com");

  // User cannot customize the extension's site access. THus:
  //   - site access toggle is always hidden.
  //   - site permissions button is disabled. We leave them visible because
  //   enterprise extensions can still have access to the site, but disabled
  //   because site access cannot be changed.
  auto menu_entry_state =
      menu_model()->GetMenuEntryState(extension->id(), gfx::Size());
  EXPECT_EQ(menu_entry_state.site_access_toggle.status,
            ExtensionsMenuViewModel::ControlState::Status::kHidden);
  EXPECT_EQ(menu_entry_state.site_permissions_button.status,
            ExtensionsMenuViewModel::ControlState::Status::kDisabled);
  EXPECT_EQ(menu_entry_state.site_permissions_button.text, u"No access needed");
  EXPECT_EQ(menu_entry_state.site_permissions_button.accessible_name,
            u"No access needed");
  EXPECT_EQ(menu_entry_state.site_permissions_button.tooltip_text, u"");
  EXPECT_EQ(menu_entry_state.action_button.accessible_name,
            u"Extension, No access needed");
}

// Tests the menu item state for an extension that did not request access to
// the current site.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest,
                       GetMenuEntryState_NoSiteAccess) {
  // Add an extension that doesn't request access to the current site.
  auto extension = AddExtension("Simple Extension");

  NavigateTo("example.com");

  // When site setting is set to 'customize by extension' (default):
  //   - site access toggle is hidden.
  //   - site permissions button is disabled.
  auto menu_entry_state =
      menu_model()->GetMenuEntryState(extension->id(), gfx::Size());
  EXPECT_EQ(menu_entry_state.site_access_toggle.status,
            ExtensionsMenuViewModel::ControlState::Status::kHidden);
  EXPECT_EQ(menu_entry_state.site_permissions_button.status,
            ExtensionsMenuViewModel::ControlState::Status::kDisabled);
  EXPECT_EQ(menu_entry_state.site_permissions_button.text, u"No access needed");
  EXPECT_EQ(menu_entry_state.site_permissions_button.accessible_name,
            u"No access needed");
  EXPECT_EQ(menu_entry_state.site_permissions_button.tooltip_text, u"");
  EXPECT_EQ(menu_entry_state.action_button.accessible_name,
            u"Simple Extension, No access needed");

  // When site setting is set to 'block all extensions':
  //   - site access toggle is hidden.
  //   - site permissions button is hidden
  menu_model()->UpdateSiteSetting(
      PermissionsManager::UserSiteSetting::kBlockAllExtensions);
  menu_entry_state =
      menu_model()->GetMenuEntryState(extension->id(), gfx::Size());
  EXPECT_EQ(menu_entry_state.site_access_toggle.status,
            ExtensionsMenuViewModel::ControlState::Status::kHidden);
  EXPECT_EQ(menu_entry_state.site_permissions_button.status,
            ExtensionsMenuViewModel::ControlState::Status::kHidden);
}

// Tests the menu item state for an extension that has withheld access to the
// current site.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest,
                       GetMenuEntryState_WithheldSiteAccess) {
  // Add an extension that requests access, and withhold its access.
  auto extension =
      AddExtensionWithHostPermission("Extension", "*://example.com/*");
  extensions::ScriptingPermissionsModifier modifier(profile(), extension);
  modifier.SetWithholdHostPermissions(true);

  NavigateTo("example.com");

  // When site setting is set to 'customize by extension' (default):
  //   - site access toggle is enabled and off.
  //   - site permissions button is enabled.
  auto menu_entry_state =
      menu_model()->GetMenuEntryState(extension->id(), gfx::Size());
  EXPECT_EQ(menu_entry_state.site_access_toggle.status,
            ExtensionsMenuViewModel::ControlState::Status::kEnabled);
  EXPECT_FALSE(menu_entry_state.site_access_toggle.is_on);
  EXPECT_EQ(menu_entry_state.site_access_toggle.tooltip_text,
            u"Not allowed on this site");
  EXPECT_EQ(menu_entry_state.site_permissions_button.status,
            ExtensionsMenuViewModel::ControlState::Status::kEnabled);
  EXPECT_EQ(menu_entry_state.site_permissions_button.text,
            u"Ask on every visit");
  EXPECT_EQ(menu_entry_state.site_permissions_button.accessible_name,
            u"Ask on every visit. Select to change site permissions");
  EXPECT_EQ(menu_entry_state.site_permissions_button.tooltip_text,
            u"Change site permissions");
  EXPECT_EQ(
      menu_entry_state.action_button.accessible_name,
      u"Extension, Ask on every visit. Select to change site permissions");

  // When site setting is set to 'block all extensions':
  //   - site access toggle is hidden.
  //   - site permissions button is hidden
  menu_model()->UpdateSiteSetting(
      PermissionsManager::UserSiteSetting::kBlockAllExtensions);
  menu_entry_state =
      menu_model()->GetMenuEntryState(extension->id(), gfx::Size());
  EXPECT_EQ(menu_entry_state.site_access_toggle.status,
            ExtensionsMenuViewModel::ControlState::Status::kHidden);
  EXPECT_EQ(menu_entry_state.site_permissions_button.status,
            ExtensionsMenuViewModel::ControlState::Status::kHidden);
}

// Tests the menu item state for an extension that has granted access to the
// current site.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest,
                       GetMenuEntryState_GrantedSiteAccess) {
  // Add an extension that requests access to a specific site.
  auto extension =
      AddExtensionWithHostPermission("Extension", "*://example.com/*");

  NavigateTo("example.com");

  // When site setting is set to 'customize by extension' (default):
  //   - site access toggle is enabled and on.
  //   - site permissions button is enabled.
  auto menu_entry_state =
      menu_model()->GetMenuEntryState(extension->id(), gfx::Size());
  EXPECT_EQ(menu_entry_state.site_access_toggle.status,
            ExtensionsMenuViewModel::ControlState::Status::kEnabled);
  EXPECT_TRUE(menu_entry_state.site_access_toggle.is_on);
  EXPECT_EQ(menu_entry_state.site_access_toggle.tooltip_text,
            u"Allowed on this site");
  EXPECT_EQ(menu_entry_state.site_permissions_button.status,
            ExtensionsMenuViewModel::ControlState::Status::kEnabled);
  EXPECT_EQ(menu_entry_state.site_permissions_button.text,
            u"Always on this site");
  EXPECT_EQ(menu_entry_state.site_permissions_button.accessible_name,
            u"Always on this site. Select to change site permissions");
  EXPECT_EQ(menu_entry_state.site_permissions_button.tooltip_text,
            u"Change site permissions");

  // When site setting is set to 'block all extensions':
  //   - site access toggle is hidden.
  //   - site permissions button is hidden
  menu_model()->UpdateSiteSetting(
      PermissionsManager::UserSiteSetting::kBlockAllExtensions);
  menu_entry_state =
      menu_model()->GetMenuEntryState(extension->id(), gfx::Size());
  EXPECT_EQ(menu_entry_state.site_access_toggle.status,
            ExtensionsMenuViewModel::ControlState::Status::kHidden);
  EXPECT_EQ(menu_entry_state.site_permissions_button.status,
            ExtensionsMenuViewModel::ControlState::Status::kHidden);
}

// Tests the menu item state for an extension that has grant access to all
// sites.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest,
                       GetMenuEntryState_GrantedBroadSiteAccess) {
  // Add an extension that requests access to a specific site.
  auto extension = AddExtensionWithHostPermission("Extension", "<all_urls>");

  NavigateTo("example.com");

  // When site setting is set to 'customize by extension' (default):
  //   - site access toggle is enabled and on.
  //   - site permissions button is enabled.
  auto menu_entry_state =
      menu_model()->GetMenuEntryState(extension->id(), gfx::Size());
  EXPECT_EQ(menu_entry_state.site_access_toggle.status,
            ExtensionsMenuViewModel::ControlState::Status::kEnabled);
  EXPECT_TRUE(menu_entry_state.site_access_toggle.is_on);
  EXPECT_EQ(menu_entry_state.site_access_toggle.tooltip_text,
            u"Allowed on this site");
  EXPECT_EQ(menu_entry_state.site_permissions_button.status,
            ExtensionsMenuViewModel::ControlState::Status::kEnabled);
  EXPECT_EQ(menu_entry_state.site_permissions_button.text,
            u"Always on all sites");
  EXPECT_EQ(menu_entry_state.site_permissions_button.accessible_name,
            u"Always on all sites. Select to change site permissions");
  EXPECT_EQ(menu_entry_state.site_permissions_button.tooltip_text,
            u"Change site permissions");

  // When site setting is set to 'block all extensions':
  //   - site access toggle is hidden.
  //   - site permissions button is hidden
  menu_model()->UpdateSiteSetting(
      PermissionsManager::UserSiteSetting::kBlockAllExtensions);
  menu_entry_state =
      menu_model()->GetMenuEntryState(extension->id(), gfx::Size());
  EXPECT_EQ(menu_entry_state.site_access_toggle.status,
            ExtensionsMenuViewModel::ControlState::Status::kHidden);
  EXPECT_EQ(menu_entry_state.site_permissions_button.status,
            ExtensionsMenuViewModel::ControlState::Status::kHidden);
}

// Tests the menu item state for an extension that did not requested access to
// the current site.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest,
                       GetMenuEntryState_NoSiteAccess_Enterprise) {
  // Add an extension that doesn't request access to the current site.
  auto extension = AddEnterpriseExtension("Extension", /*permissions=*/{},
                                          /*host_permissions=*/{});

  NavigateTo("example.com");

  // When site setting is set to 'customize by extension' (default):
  //   - site access toggle is hidden
  //   - site permissions button is disabled.
  auto menu_entry_state =
      menu_model()->GetMenuEntryState(extension->id(), gfx::Size());
  EXPECT_EQ(menu_entry_state.site_access_toggle.status,
            ExtensionsMenuViewModel::ControlState::Status::kHidden);
  EXPECT_EQ(menu_entry_state.site_permissions_button.status,
            ExtensionsMenuViewModel::ControlState::Status::kDisabled);
  EXPECT_EQ(menu_entry_state.site_permissions_button.text, u"No access needed");
  EXPECT_EQ(menu_entry_state.site_permissions_button.accessible_name,
            u"No access needed. Installed by your administrator");
  EXPECT_EQ(menu_entry_state.site_permissions_button.tooltip_text,
            u"Installed by your administrator");

  // When site setting is set to 'block all extensions':
  //   - site access toggle is hidden.
  //   - site permissions button is hidden
  menu_model()->UpdateSiteSetting(
      PermissionsManager::UserSiteSetting::kBlockAllExtensions);
  menu_entry_state =
      menu_model()->GetMenuEntryState(extension->id(), gfx::Size());
  EXPECT_EQ(menu_entry_state.site_access_toggle.status,
            ExtensionsMenuViewModel::ControlState::Status::kHidden);
  EXPECT_EQ(menu_entry_state.site_permissions_button.status,
            ExtensionsMenuViewModel::ControlState::Status::kHidden);
}

// Tests the menu item state for an enterprise extension that has withheld
// access to a specific site.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest,
                       GetMenuEntryState_WithheldSiteAccess_Enterprise) {
  // Add an extension that request access active tab access.
  auto extension = AddEnterpriseExtension(
      "Extension", /*permissions=*/{"activeTab"}, /*host_permissions=*/{});

  NavigateTo("example.com");

  // When site setting is set to 'customize by extension' (default):
  //   - site access toggle is hidden
  //   - site permissions button is disabled.
  auto menu_entry_state =
      menu_model()->GetMenuEntryState(extension->id(), gfx::Size());
  EXPECT_EQ(menu_entry_state.site_access_toggle.status,
            ExtensionsMenuViewModel::ControlState::Status::kHidden);
  EXPECT_EQ(menu_entry_state.site_permissions_button.status,
            ExtensionsMenuViewModel::ControlState::Status::kDisabled);
  EXPECT_EQ(menu_entry_state.site_permissions_button.text,
            u"Ask on every visit");
  EXPECT_EQ(menu_entry_state.site_permissions_button.accessible_name,
            u"Ask on every visit. Installed by your administrator");
  EXPECT_EQ(menu_entry_state.site_permissions_button.tooltip_text,
            u"Installed by your administrator");

  // When site setting is set to 'block all extensions':
  //   - site access toggle is hidden
  //   - site permissions button is disabled.
  menu_model()->UpdateSiteSetting(
      PermissionsManager::UserSiteSetting::kBlockAllExtensions);
  menu_entry_state =
      menu_model()->GetMenuEntryState(extension->id(), gfx::Size());
  EXPECT_EQ(menu_entry_state.site_access_toggle.status,
            ExtensionsMenuViewModel::ControlState::Status::kHidden);
  EXPECT_EQ(menu_entry_state.site_permissions_button.status,
            ExtensionsMenuViewModel::ControlState::Status::kDisabled);
  EXPECT_EQ(menu_entry_state.site_permissions_button.text,
            u"Ask on every visit");
  EXPECT_EQ(menu_entry_state.site_permissions_button.accessible_name,
            u"Ask on every visit. Installed by your administrator");
  EXPECT_EQ(menu_entry_state.site_permissions_button.tooltip_text,
            u"Installed by your administrator");
}

// Tests the menu item state for an enterprise extension that requests access to
// a specific site.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest,
                       GetMenuEntryState_GrantedSiteAccess_Enterprise) {
  // Add an extension that request access to all sites.
  auto extension =
      AddEnterpriseExtension("Extension", /*permissions=*/{},
                             /*host_permissions=*/{"*://example.com/*"});

  NavigateTo("example.com");

  // When site setting is set to 'customize by extension' (default):
  //   - site access toggle is hidden
  //   - site permissions button is disabled.
  auto menu_entry_state =
      menu_model()->GetMenuEntryState(extension->id(), gfx::Size());
  EXPECT_EQ(menu_entry_state.site_access_toggle.status,
            ExtensionsMenuViewModel::ControlState::Status::kHidden);
  EXPECT_EQ(menu_entry_state.site_permissions_button.status,
            ExtensionsMenuViewModel::ControlState::Status::kDisabled);
  EXPECT_EQ(menu_entry_state.site_permissions_button.text,
            u"Always on this site");
  EXPECT_EQ(menu_entry_state.site_permissions_button.accessible_name,
            u"Always on this site. Installed by your administrator");
  EXPECT_EQ(menu_entry_state.site_permissions_button.tooltip_text,
            u"Installed by your administrator");

  // When site setting is set to 'block all extensions':
  //   - site access toggle is hidden
  //   - site permissions button is disabled.
  menu_model()->UpdateSiteSetting(
      PermissionsManager::UserSiteSetting::kBlockAllExtensions);
  menu_entry_state =
      menu_model()->GetMenuEntryState(extension->id(), gfx::Size());
  EXPECT_EQ(menu_entry_state.site_access_toggle.status,
            ExtensionsMenuViewModel::ControlState::Status::kHidden);
  EXPECT_EQ(menu_entry_state.site_permissions_button.status,
            ExtensionsMenuViewModel::ControlState::Status::kDisabled);
  EXPECT_EQ(menu_entry_state.site_permissions_button.text,
            u"Always on this site");
  EXPECT_EQ(menu_entry_state.site_permissions_button.accessible_name,
            u"Always on this site. Installed by your administrator");
  EXPECT_EQ(menu_entry_state.site_permissions_button.tooltip_text,
            u"Installed by your administrator");
}

// Tests the menu item state for an enterprise extension that requests access to
// all sites.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest,
                       GetMenuEntryState_GrantedBroadSiteAccess_Enterprise) {
  // Add an extension that request access to all sites.
  auto extension = AddEnterpriseExtension("Extension", /*permissions=*/{},
                                          /*host_permissions=*/{"<all_urls>"});

  NavigateTo("example.com");

  // When site setting is set to 'customize by extension' (default):
  //   - site access toggle is hidden
  //   - site permissions button is disabled.
  auto menu_entry_state =
      menu_model()->GetMenuEntryState(extension->id(), gfx::Size());
  EXPECT_EQ(menu_entry_state.site_access_toggle.status,
            ExtensionsMenuViewModel::ControlState::Status::kHidden);
  EXPECT_EQ(menu_entry_state.site_permissions_button.status,
            ExtensionsMenuViewModel::ControlState::Status::kDisabled);
  EXPECT_EQ(menu_entry_state.site_permissions_button.text,
            u"Always on all sites");
  EXPECT_EQ(menu_entry_state.site_permissions_button.accessible_name,
            u"Always on all sites. Installed by your administrator");
  EXPECT_EQ(menu_entry_state.site_permissions_button.tooltip_text,
            u"Installed by your administrator");

  // When site setting is set to 'block all extensions':
  //   - site access toggle is hidden
  //   - site permissions button is disabled.
  menu_model()->UpdateSiteSetting(
      PermissionsManager::UserSiteSetting::kBlockAllExtensions);
  menu_entry_state =
      menu_model()->GetMenuEntryState(extension->id(), gfx::Size());
  EXPECT_EQ(menu_entry_state.site_access_toggle.status,
            ExtensionsMenuViewModel::ControlState::Status::kHidden);
  EXPECT_EQ(menu_entry_state.site_permissions_button.status,
            ExtensionsMenuViewModel::ControlState::Status::kDisabled);
  EXPECT_EQ(menu_entry_state.site_permissions_button.text,
            u"Always on all sites");
  EXPECT_EQ(menu_entry_state.site_permissions_button.accessible_name,
            u"Always on all sites. Installed by your administrator");
  EXPECT_EQ(menu_entry_state.site_permissions_button.tooltip_text,
            u"Installed by your administrator");
}

// Tests that the extensions menu view model correctly returns the optional
// section.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest, GetOptionalSection) {
  AddExtensionWithHostPermission("Extension", "<all_urls>");
  NavigateTo("example.com");

  // Verify the optional section is 'host access requests' when the user can
  // customize the site's access. Platform delegate may hide this section if
  // there are no active requests.
  EXPECT_EQ(menu_model()->GetOptionalSection(),
            ExtensionsMenuViewModel::OptionalSection::kHostAccessRequests);

  // Update the user site setting to block all extensions on the current site.
  // This action implies a state change that requires a page reload.
  menu_model()->UpdateSiteSetting(
      PermissionsManager::UserSiteSetting::kBlockAllExtensions);

  // Verify the optional section is 'reload page' when the page needs to be
  // reloaded for changes to take place.
  EXPECT_EQ(menu_model()->GetOptionalSection(),
            ExtensionsMenuViewModel::OptionalSection::kReloadPage);

  // Reload the page to clear the "reload required" state.
  {
    content::TestNavigationObserver observer(GetActiveWebContents());
    menu_model()->ReloadWebContents();
    observer.Wait();
  }

  // Verify the optional section is 'none' when the user has blocked access to
  // the current site and there is no pending reload.
  EXPECT_EQ(menu_model()->GetOptionalSection(),
            ExtensionsMenuViewModel::OptionalSection::kNone);

  // Update the user site setting to allow extensions on the current site again.
  // This again triggers the need for a reload.
  menu_model()->UpdateSiteSetting(
      PermissionsManager::UserSiteSetting::kCustomizeByExtension);
  EXPECT_EQ(menu_model()->GetOptionalSection(),
            ExtensionsMenuViewModel::OptionalSection::kReloadPage);

  // Reload the page.
  {
    content::TestNavigationObserver observer(GetActiveWebContents());
    menu_model()->ReloadWebContents();
    observer.Wait();
  }

  // Verify we are back to 'host access requests' optional section.
  EXPECT_EQ(menu_model()->GetOptionalSection(),
            ExtensionsMenuViewModel::OptionalSection::kHostAccessRequests);

  // Navigate to a restricted site.
  const GURL restricted_url("chrome://extensions");
  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(), restricted_url));

  // Restricted sites should never show an optional section.
  EXPECT_EQ(menu_model()->GetOptionalSection(),
            ExtensionsMenuViewModel::OptionalSection::kNone);

  // Navigate to a policy blocked site.
  AddPolicyBlockedSite("*://*.policy-blocked.com/*");
  NavigateTo("policy-blocked.com");

  // Policy blocked sites should never show an optional section.
  EXPECT_EQ(menu_model()->GetOptionalSection(),
            ExtensionsMenuViewModel::OptionalSection::kNone);
}

// Tests that an action model is inserted to the menu model its corresponding
// extensions is installed, and that the order is maintained alphabetically
// (case-insensitive).
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest,
                       OnToolbarActionAdded) {
  // Add "Alpha". Should be the only item.
  {
    AddExtension("Alpha");
    const auto& actions = menu_model()->action_models();
    ASSERT_EQ(actions.size(), 1u);
    EXPECT_EQ(actions[0]->GetActionName(), u"Alpha");
  }

  // Add "Gamma". Should be after "Alpha".
  // Current order: Alpha, Gamma.
  {
    AddExtension("Gamma");
    const auto& actions = menu_model()->action_models();
    ASSERT_EQ(actions.size(), 2u);
    EXPECT_EQ(actions[0]->GetActionName(), u"Alpha");
    EXPECT_EQ(actions[1]->GetActionName(), u"Gamma");
  }

  // Add "beta". Should be inserted between "Alpha" and "Gamma" because
  // sorting is case-insensitive ("alpha" < "beta" < "gamma").
  // Current order: Alpha, beta, Gamma.
  {
    AddExtension("beta");
    const auto& actions = menu_model()->action_models();
    ASSERT_EQ(actions.size(), 3u);
    EXPECT_EQ(actions[0]->GetActionName(), u"Alpha");
    EXPECT_EQ(actions[1]->GetActionName(), u"beta");
    EXPECT_EQ(actions[2]->GetActionName(), u"Gamma");
  }
}

// Tests that the action model is removed from the menu model when the
// corresponding extension is uninstalled.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest,
                       OnToolbarActionRemoved) {
  auto extension1 = AddExtension("Alpha");
  auto extension2 = AddExtension("beta");

  // Verify initial state.
  ASSERT_EQ(menu_model()->action_models().size(), 2u);

  // Remove "Alpha". The model should update to remove the entry.
  extension_registrar()->RemoveExtension(
      extension1->id(), extensions::UnloadedExtensionReason::UNINSTALL);

  // Verify "Alpha" is gone and only "beta" remains.
  const auto& actions = menu_model()->action_models();
  ASSERT_EQ(actions.size(), 1u);
  EXPECT_EQ(actions[0]->GetActionName(), u"beta");
}

// Tests that the view model is correctly populated and sorted when initialized
// with existing extensions (e.g., on browser startup).
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest,
                       PopulateActionModels) {
  // Add extensions before creating the model we want to test.
  auto extension1 = AddExtension("Alpha");
  auto extension2 = AddExtension("Gamma");
  auto extension3 = AddExtension("beta");

  // Create a new model. The one in SetUpOnMainThread was created when no
  // extensions existed. We want to test the constructor's population logic.
  auto delegate =
      std::make_unique<TestExtensionsMenuDelegate>(browser_window_interface());
  auto model = std::make_unique<ExtensionsMenuViewModel>(
      browser_window_interface(), delegate.get());

  // Verify action models were added and sorted alphabetically
  // (case-insensitive). Expected order: Alpha, beta, Gamma.
  const auto& actions = model->action_models();
  ASSERT_EQ(actions.size(), 3u);
  EXPECT_EQ(actions[0]->GetActionName(), u"Alpha");
  EXPECT_EQ(actions[1]->GetActionName(), u"beta");
  EXPECT_EQ(actions[2]->GetActionName(), u"Gamma");
}

// Tests that host access requests are maintained in alphabetical order
// matching the action_models_ order, regardless of the order they are added.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest,
                       HostAccessRequests_SortedInsertionAndRemoval) {
  auto cooldown_reset =
      extensions::HostAccessRequestsHelper::SetCooldownForTesting(
          base::TimeDelta());

  // Add 3 extensions (A, B, C) and withhold their permissions, using names that
  // ensure alphabetical order.
  auto extension_A = AddExtensionWithHostPermission("Alpha", "<all_urls>");
  auto extension_B = AddExtensionWithHostPermission("Beta", "<all_urls>");
  auto extension_C = AddExtensionWithHostPermission("Gamma", "<all_urls>");

  extensions::ScriptingPermissionsModifier(profile(), extension_A)
      .SetWithholdHostPermissions(true);
  extensions::ScriptingPermissionsModifier(profile(), extension_B)
      .SetWithholdHostPermissions(true);
  extensions::ScriptingPermissionsModifier(profile(), extension_C)
      .SetWithholdHostPermissions(true);

  NavigateTo("example.com");
  content::WebContents* web_contents = GetActiveWebContents();
  int tab_id = extensions::ExtensionTabUtil::GetTabId(web_contents);

  // Verify initial state for action models are sorted.
  const auto& actions = menu_model()->action_models();
  ASSERT_EQ(3u, actions.size());
  EXPECT_EQ(extension_A->id(), actions[0]->GetId());
  EXPECT_EQ(extension_B->id(), actions[1]->GetId());
  EXPECT_EQ(extension_C->id(), actions[2]->GetId());
  EXPECT_TRUE(menu_model()->host_access_requests().empty());

  // Add request for "Beta".
  permissions_manager()->AddHostAccessRequest(web_contents, tab_id,
                                              *extension_B);
  std::vector<extensions::ExtensionId> requests =
      menu_model()->host_access_requests();
  ASSERT_EQ(1u, requests.size());
  EXPECT_EQ(extension_B->id(), requests[0]);

  // Add request for "Alpha".
  // Order should be [Alpha, Beta, Gamma].
  permissions_manager()->AddHostAccessRequest(web_contents, tab_id,
                                              *extension_A);
  requests = menu_model()->host_access_requests();
  ASSERT_EQ(2u, requests.size());
  EXPECT_EQ(extension_A->id(), requests[0]);
  EXPECT_EQ(extension_B->id(), requests[1]);

  // Add request for "Gamma".
  // Order should be [Alpha, Beta, Gamma].
  permissions_manager()->AddHostAccessRequest(web_contents, tab_id,
                                              *extension_C);
  requests = menu_model()->host_access_requests();
  ASSERT_EQ(3u, requests.size());
  EXPECT_EQ(extension_A->id(), requests[0]);
  EXPECT_EQ(extension_B->id(), requests[1]);
  EXPECT_EQ(extension_C->id(), requests[2]);

  // Remove request for "Beta".
  // Order should be [Alpha, Gamma].
  permissions_manager()->RemoveHostAccessRequest(tab_id, extension_B->id());
  requests = menu_model()->host_access_requests();
  ASSERT_EQ(2u, requests.size());
  EXPECT_EQ(extension_A->id(), requests[0]);
  EXPECT_EQ(extension_C->id(), requests[1]);

  // Dismiss request for "Alpha".
  // Only request left is [Gamma].
  permissions_manager()->UserDismissedHostAccessRequest(web_contents, tab_id,
                                                        extension_A->id());
  requests = menu_model()->host_access_requests();
  ASSERT_EQ(1u, requests.size());
  EXPECT_EQ(extension_C->id(), requests[0]);
}

// Tests that disabling multiple extensions updates the menu model action
// models.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest,
                       RemoveMultipleExtensions) {
  auto extension_A = AddExtension("Extension A");
  auto extension_B = AddExtension("Extension B");

  ASSERT_EQ(2u, menu_model()->action_models().size());

  extension_registrar()->DisableExtension(
      extension_A->id(), {extensions::disable_reason::DISABLE_USER_ACTION});
  extension_registrar()->DisableExtension(
      extension_B->id(), {extensions::disable_reason::DISABLE_USER_ACTION});

  EXPECT_TRUE(menu_model()->action_models().empty());
}

// Tests that triggering an extension requiring reload updates
// PageNeedsRefresh state.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest,
                       ActivateWithReload_PageNeedsRefresh) {
  scoped_refptr<const extensions::Extension> extension =
      extensions::ExtensionBuilder("Extension")
          .AddHostPermissions({"<all_urls>"})
          .SetManifestKey(
              "content_scripts",
              base::ListValue().Append(
                  base::DictValue()
                      .Set("matches", base::ListValue().Append("<all_urls>"))
                      .Set("run_at", "document_start")
                      .Set("js", base::ListValue().Append("script.js"))))
          .SetID(crx_file::id_util::GenerateId("Extension"))
          .Build();
  extension_registrar()->AddExtension(extension.get());

  extensions::ScriptingPermissionsModifier(profile(), extension)
      .SetWithholdHostPermissions(true);

  NavigateTo("example.com");
  content::WebContents* web_contents = GetActiveWebContents();

  extensions::ExtensionActionRunner* action_runner =
      extensions::ExtensionActionRunner::GetForWebContents(web_contents);
  EXPECT_TRUE(action_runner->WantsToRun(extension.get()));

  // A refresh should be needed in order to run the actions and inject the
  // content script.
  EXPECT_TRUE(permissions_helper()->PageNeedsRefreshToRun(
      action_runner->GetBlockedActions(extension->id())));
}

// Tests that GetSiteSettingsState strips '#' fragment from file:// URLs.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest,
                       GetSiteSettingsState_FileUrl_StripFragment) {
#if BUILDFLAG(IS_ANDROID)
  GTEST_SKIP() << "file:// navigation unsupported on Android browsertests";
#else
  AddExtensionWithHostPermission("Extension", "<all_urls>");

  const GURL url = CreateTempFileUrl("#section");
  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(), url));

  ExtensionsMenuViewModel::SiteSettingsState state =
      menu_model()->GetSiteSettingsState();
  // Label should contain full file path including .html, without '#section'.
  EXPECT_TRUE(state.label.find(u"page.html") != std::u16string::npos);
  EXPECT_EQ(state.label.find(u'#'), std::u16string::npos);
#endif
}

// Tests that GetSiteSettingsState strips '?' query from file:// URLs.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest,
                       GetSiteSettingsState_FileUrl_StripQuery) {
#if BUILDFLAG(IS_ANDROID)
  GTEST_SKIP() << "file:// navigation unsupported on Android browsertests";
#else
  AddExtensionWithHostPermission("Extension", "<all_urls>");

  const GURL url = CreateTempFileUrl("?foo=bar");
  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(), url));

  ExtensionsMenuViewModel::SiteSettingsState state =
      menu_model()->GetSiteSettingsState();
  // Label should contain full file path including .html, without '?foo=bar'.
  EXPECT_TRUE(state.label.find(u"page.html") != std::u16string::npos);
  EXPECT_EQ(state.label.find(u'?'), std::u16string::npos);
#endif
}

// Tests that GetSiteSettingsState does not modify a clean file:// URL.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest,
                       GetSiteSettingsState_FileUrl_Clean) {
#if BUILDFLAG(IS_ANDROID)
  GTEST_SKIP() << "file:// navigation unsupported on Android browsertests";
#else
  AddExtensionWithHostPermission("Extension", "<all_urls>");

  const GURL url = CreateTempFileUrl(/*suffix=*/"");
  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(), url));

  ExtensionsMenuViewModel::SiteSettingsState state =
      menu_model()->GetSiteSettingsState();
  // Label should remain unchanged — no #, no ?
  EXPECT_TRUE(state.label.find(u"page.html") != std::u16string::npos);
  EXPECT_EQ(state.label.find(u'?'), std::u16string::npos);
  EXPECT_EQ(state.label.find(u'#'), std::u16string::npos);
#endif
}

// Tests that executing an extension action when host permissions are withheld
// grants active tab permission, clears the host access request from the model,
// and updates the optional section.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest,
                       SiteAccessToggle_RunAction) {
  auto cooldown_reset =
      extensions::HostAccessRequestsHelper::SetCooldownForTesting(
          base::TimeDelta());

  auto extension = AddExtensionWithHostPermission("Extension", "<all_urls>");
  extensions::ScriptingPermissionsModifier(profile(), extension)
      .SetWithholdHostPermissions(true);

  NavigateTo("a.com");
  content::WebContents* web_contents = GetActiveWebContents();
  const GURL urlA = web_contents->GetLastCommittedURL();
  int tab_id = extensions::ExtensionTabUtil::GetTabId(web_contents);

  // Add a site access request for the extension.
  permissions_manager()->AddHostAccessRequest(web_contents, tab_id, *extension);

  // Verify initial state:
  // - site access setting is kCustomizeByExtension and user site access is
  // kOnClick
  // - host access request is present in model
  // - optional section is kHostAccessRequests
  EXPECT_EQ(
      permissions_manager()->GetUserSiteSetting(url::Origin::Create(urlA)),
      PermissionsManager::UserSiteSetting::kCustomizeByExtension);
  EXPECT_EQ(permissions_manager()->GetUserSiteAccess(*extension.get(), urlA),
            PermissionsManager::UserSiteAccess::kOnClick);
  EXPECT_THAT(menu_model()->host_access_requests(),
              testing::ElementsAre(extension->id()));
  EXPECT_EQ(menu_model()->GetOptionalSection(),
            ExtensionsMenuViewModel::OptionalSection::kHostAccessRequests);

  // Execute extension action.
  extensions::PermissionsManagerWaiter waiter(permissions_manager());
  menu_model()->ExecuteAction(extension->id());
  waiter.WaitForActiveTabPermissionGranted(extension->id());

  // After running action and granting site access:
  // - host access requests section in model is empty
  // - optional section type is kHostAccessRequests (and requests list is empty)
  EXPECT_TRUE(menu_model()->host_access_requests().empty());
  EXPECT_EQ(menu_model()->GetOptionalSection(),
            ExtensionsMenuViewModel::OptionalSection::kHostAccessRequests);

  // Navigate to another domain and then back to a.com.
  NavigateTo("b.com");
  NavigateTo("a.com");

  // After cross-origin navigation:
  // - user site access is back to kOnClick
  // - host access requests section is empty
  EXPECT_EQ(permissions_manager()->GetUserSiteAccess(*extension.get(), urlA),
            PermissionsManager::UserSiteAccess::kOnClick);
  EXPECT_TRUE(menu_model()->host_access_requests().empty());
}

// Verifies host access requests added/removed on an inactive tab do not alter
// the host access requests in the active tab's view model.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest,
                       HostAccessRequestsForMultipleTabs) {
  auto cooldown_reset =
      extensions::HostAccessRequestsHelper::SetCooldownForTesting(
          base::TimeDelta());

  auto extension_A =
      AddExtensionWithHostPermission("Extension A", "<all_urls>");
  auto extension_B =
      AddExtensionWithHostPermission("Extension B", "<all_urls>");
  extensions::ScriptingPermissionsModifier(profile(), extension_A)
      .SetWithholdHostPermissions(true);
  extensions::ScriptingPermissionsModifier(profile(), extension_B)
      .SetWithholdHostPermissions(true);

  NavigateTo("first.com");
  content::WebContents* tab1_contents = GetActiveWebContents();
  int tab1_id = extensions::ExtensionTabUtil::GetTabId(tab1_contents);

  // Create a second WebContents representing an inactive tab.
  std::unique_ptr<content::WebContents> tab2_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(profile()));
  int tab2_id = extensions::ExtensionTabUtil::GetTabId(tab2_contents.get());

  // Initially active tab tab1 has no host access requests.
  EXPECT_TRUE(menu_model()->host_access_requests().empty());

  // Add host access request for Extension A on tab1 (active tab).
  permissions_manager()->AddHostAccessRequest(tab1_contents, tab1_id,
                                              *extension_A);
  EXPECT_THAT(menu_model()->host_access_requests(),
              testing::ElementsAre(extension_A->id()));

  // Add host access request for Extension B on tab2 (inactive tab).
  // Model for active tab should still only contain Extension A.
  permissions_manager()->AddHostAccessRequest(tab2_contents.get(), tab2_id,
                                              *extension_B);
  EXPECT_THAT(menu_model()->host_access_requests(),
              testing::ElementsAre(extension_A->id()));

  // Add host access request for Extension A on tab2 (inactive tab).
  // Model for active tab should still only contain Extension A.
  permissions_manager()->AddHostAccessRequest(tab2_contents.get(), tab2_id,
                                              *extension_A);
  EXPECT_THAT(menu_model()->host_access_requests(),
              testing::ElementsAre(extension_A->id()));

  // Remove request for Extension A on tab2 (inactive tab).
  // Model for active tab should still retain Extension A.
  permissions_manager()->RemoveHostAccessRequest(tab2_id, extension_A->id());
  EXPECT_THAT(menu_model()->host_access_requests(),
              testing::ElementsAre(extension_A->id()));
}

// Tests that an ExtensionsMenuViewModel can be explicitly scoped to a custom
// WebContents instead of defaulting to the active tab.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest,
                       ScopedToCustomWebContents) {
  auto extension = AddExtensionWithHostPermission("Extension", "<all_urls>");
  extensions::ScriptingPermissionsModifier(profile(), extension)
      .SetWithholdHostPermissions(true);

  NavigateTo("active-tab.com");
  content::WebContents* active_tab = GetActiveWebContents();

  std::unique_ptr<content::WebContents> custom_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(profile()));
  const GURL custom_url =
      embedded_test_server()->GetURL("custom-site.com", "/simple.html");
  ASSERT_TRUE(NavigateToURL(custom_contents.get(), custom_url));

  TestExtensionsMenuDelegate custom_menu_delegate(browser_window_interface());
  custom_menu_delegate.SetActiveWebContents(custom_contents.get());
  auto custom_menu_model = std::make_unique<ExtensionsMenuViewModel>(
      browser_window_interface(), &custom_menu_delegate);

  EXPECT_EQ(custom_menu_model->GetActiveWebContents(), custom_contents.get());
  EXPECT_EQ(menu_model()->GetActiveWebContents(), active_tab);

  // Check that site permissions state reflects the custom web contents origin.
  auto custom_permissions_state =
      custom_menu_model->GetExtensionSitePermissionsState(extension->id(),
                                                          gfx::Size(20, 20));
  EXPECT_EQ(custom_permissions_state.origin,
            custom_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin());
  EXPECT_NE(custom_permissions_state.origin,
            active_tab->GetPrimaryMainFrame()->GetLastCommittedOrigin());

  // Navigating the active tab should not affect the custom_menu_model.
  NavigateTo("another-active-tab.com");
  EXPECT_EQ(custom_menu_model->GetActiveWebContents(), custom_contents.get());
  EXPECT_EQ(
      custom_menu_model
          ->GetExtensionSitePermissionsState(extension->id(), gfx::Size(20, 20))
          .origin,
      custom_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin());
}

// Tests that calling GrantSiteAccess when site access is already granted (e.g.
// due to UI/model desynchronization while async permission updates are in
// flight) is a safe no-op rather than crashing.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest,
                       GrantSiteAccess_AlreadyGrantedDoesNotCrash) {
  auto all_sites_ext =
      AddExtensionWithHostPermission("All Sites Extension", "<all_urls>");
  auto on_site_ext =
      AddExtensionWithHostPermission("On Site Extension", "*://example.com/*");
  auto active_tab_ext = AddActiveTabExtension("ActiveTab Extension");

  NavigateTo("example.com");
  content::WebContents* web_contents = GetActiveWebContents();
  const GURL& url = web_contents->GetLastCommittedURL();
  const url::Origin origin =
      web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin();

  // Grant one-time tab permissions to `active_tab_ext`.
  auto* action_runner =
      extensions::ExtensionActionRunner::GetForWebContents(web_contents);
  ASSERT_TRUE(action_runner);
  action_runner->GrantTabPermissions({active_tab_ext.get()}, base::DoNothing());

  ASSERT_EQ(permissions_manager()->GetUserSiteAccess(*all_sites_ext, url),
            PermissionsManager::UserSiteAccess::kOnAllSites);
  ASSERT_EQ(permissions_manager()->GetUserSiteAccess(*on_site_ext, url),
            PermissionsManager::UserSiteAccess::kOnSite);
  ASSERT_EQ(
      permissions_helper()->GetSiteInteraction(*active_tab_ext, web_contents),
      SitePermissionsHelper::SiteInteraction::kGranted);

  // Calling GrantSiteAccess when access is already granted must not crash or
  // downgrade existing permissions.
  menu_model()->GrantSiteAccess(all_sites_ext->id(), origin);
  menu_model()->GrantSiteAccess(on_site_ext->id(), origin);
  menu_model()->GrantSiteAccess(active_tab_ext->id(), origin);

  EXPECT_EQ(permissions_manager()->GetUserSiteAccess(*all_sites_ext, url),
            PermissionsManager::UserSiteAccess::kOnAllSites);
  EXPECT_EQ(permissions_manager()->GetUserSiteAccess(*on_site_ext, url),
            PermissionsManager::UserSiteAccess::kOnSite);
  EXPECT_EQ(
      permissions_helper()->GetSiteInteraction(*active_tab_ext, web_contents),
      SitePermissionsHelper::SiteInteraction::kGranted);
}

// Tests that calling RevokeSiteAccess when site access is already revoked (e.g.
// due to UI/model desynchronization) is a safe no-op rather than crashing.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelBrowserTest,
                       RevokeSiteAccess_AlreadyRevokedDoesNotCrash) {
  auto withheld_ext =
      AddExtensionWithHostPermission("Withheld Extension", "<all_urls>");
  extensions::ScriptingPermissionsModifier(profile(), withheld_ext)
      .SetWithholdHostPermissions(true);
  auto active_tab_ext = AddActiveTabExtension("ActiveTab Extension");

  NavigateTo("example.com");
  content::WebContents* web_contents = GetActiveWebContents();
  const GURL& url = web_contents->GetLastCommittedURL();
  const url::Origin origin =
      web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin();

  ASSERT_EQ(permissions_manager()->GetUserSiteAccess(*withheld_ext, url),
            PermissionsManager::UserSiteAccess::kOnClick);
  ASSERT_EQ(
      permissions_helper()->GetSiteInteraction(*active_tab_ext, web_contents),
      SitePermissionsHelper::SiteInteraction::kActiveTab);

  menu_model()->RevokeSiteAccess(withheld_ext->id(), origin);
  menu_model()->RevokeSiteAccess(active_tab_ext->id(), origin);

  EXPECT_EQ(permissions_manager()->GetUserSiteAccess(*withheld_ext, url),
            PermissionsManager::UserSiteAccess::kOnClick);
  EXPECT_EQ(
      permissions_helper()->GetSiteInteraction(*active_tab_ext, web_contents),
      SitePermissionsHelper::SiteInteraction::kActiveTab);
}

// Tests that an extension with `activeTab` and a withheld broad eTLD host
// permission (where `HasPreviousBroadSiteAccess` is false) grants one-time tab
// access on an unrelated site without crashing.
IN_PROC_BROWSER_TEST_F(
    ExtensionsMenuViewModelBrowserTest,
    GrantSiteAccess_WithheldBroadEtldWithActiveTabOnUnrelatedSite) {
  auto extension = AddExtension("eTLD ActiveTab Extension",
                                /*permissions=*/{"activeTab"},
                                /*host_permissions=*/{"*://*.co.uk/*"});
  extensions::ScriptingPermissionsModifier(profile(), extension)
      .SetWithholdHostPermissions(true);

  NavigateTo("example.com");
  content::WebContents* web_contents = GetActiveWebContents();
  const GURL& url = web_contents->GetLastCommittedURL();
  const url::Origin origin =
      web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin();

  ASSERT_FALSE(
      permissions_manager()->HasPreviousBroadSiteAccess(extension->id()));
  ASSERT_EQ(permissions_manager()->GetUserSiteAccess(*extension, url),
            PermissionsManager::UserSiteAccess::kOnClick);
  ASSERT_EQ(permissions_helper()->GetSiteInteraction(*extension, web_contents),
            SitePermissionsHelper::SiteInteraction::kActiveTab);

  menu_model()->GrantSiteAccess(extension->id(), origin);

  EXPECT_EQ(permissions_helper()->GetSiteInteraction(*extension, web_contents),
            SitePermissionsHelper::SiteInteraction::kGranted);
  EXPECT_EQ(permissions_manager()->GetUserSiteAccess(*extension, url),
            PermissionsManager::UserSiteAccess::kOnClick);
}

class ExtensionsMenuViewModelFeatureEngagementBrowserTest
    : public ExtensionsMenuViewModelBrowserTest {
 public:
  void SetUpInProcessBrowserTestFixture() override {
    ExtensionsMenuViewModelBrowserTest::SetUpInProcessBrowserTestFixture();
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(
                base::BindRepeating(&SetMockTrackerFactory));
  }

  feature_engagement::test::MockTracker* mock_tracker() {
    return static_cast<feature_engagement::test::MockTracker*>(
        feature_engagement::TrackerFactory::GetForBrowserContext(profile()));
  }

 private:
  static void SetMockTrackerFactory(content::BrowserContext* context) {
    feature_engagement::TrackerFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating(&CreateMockTracker));
  }

  static std::unique_ptr<KeyedService> CreateMockTracker(
      content::BrowserContext* context) {
    return std::make_unique<
        testing::NiceMock<feature_engagement::test::MockTracker>>();
  }

  base::CallbackListSubscription create_services_subscription_;
};

// Tests that updating an extension's site access from the Site Permissions page
// records the Manage Site Access IPH "used" event so users who already manage
// site access organically are not shown the IPH later.
IN_PROC_BROWSER_TEST_F(ExtensionsMenuViewModelFeatureEngagementBrowserTest,
                       UpdateSiteAccess_NotifiesManageSiteAccessIphUsed) {
  scoped_refptr<const extensions::Extension> extension =
      AddExtensionWithHostPermission("Extension", "<all_urls>");
  extensions::ScriptingPermissionsModifier(profile(), extension)
      .SetWithholdHostPermissions(true);

  NavigateTo("example.com");
  content::WebContents* web_contents = GetActiveWebContents();
  const url::Origin example_origin =
      web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin();
  const url::Origin mismatched_origin =
      url::Origin::Create(GURL("https://other.example"));

  // Mismatched origin is a no-op and must not record the used event.
#if BUILDFLAG(IS_ANDROID)
  EXPECT_CALL(*mock_tracker(),
              NotifyEvent(testing::Ne(
                  feature_engagement::events::kExtensionsManageSiteAccessUsed)))
      .Times(testing::AnyNumber());
  EXPECT_CALL(
      *mock_tracker(),
      NotifyEvent(feature_engagement::events::kExtensionsManageSiteAccessUsed))
      .Times(0);
#else
  EXPECT_CALL(*mock_tracker(),
              NotifyUsedEvent(testing::Not(testing::Ref(
                  feature_engagement::kIPHExtensionsManageSiteAccessTutorial))))
      .Times(testing::AnyNumber());
  EXPECT_CALL(*mock_tracker(),
              NotifyUsedEvent(testing::Ref(
                  feature_engagement::kIPHExtensionsManageSiteAccessTutorial)))
      .Times(0);
#endif
  menu_model()->UpdateSiteAccess(extension->id(), mismatched_origin,
                                 PermissionsManager::UserSiteAccess::kOnSite);
  testing::Mock::VerifyAndClearExpectations(mock_tracker());

  // Valid same-origin update records the used event.
#if BUILDFLAG(IS_ANDROID)
  EXPECT_CALL(*mock_tracker(),
              NotifyEvent(testing::Ne(
                  feature_engagement::events::kExtensionsManageSiteAccessUsed)))
      .Times(testing::AnyNumber());
  EXPECT_CALL(
      *mock_tracker(),
      NotifyEvent(feature_engagement::events::kExtensionsManageSiteAccessUsed))
      .Times(1);
#else
  EXPECT_CALL(*mock_tracker(),
              NotifyUsedEvent(testing::Not(testing::Ref(
                  feature_engagement::kIPHExtensionsManageSiteAccessTutorial))))
      .Times(testing::AnyNumber());
  EXPECT_CALL(*mock_tracker(),
              NotifyUsedEvent(testing::Ref(
                  feature_engagement::kIPHExtensionsManageSiteAccessTutorial)))
      .Times(1);
#endif
  menu_model()->UpdateSiteAccess(extension->id(), example_origin,
                                 PermissionsManager::UserSiteAccess::kOnSite);
  testing::Mock::VerifyAndClearExpectations(mock_tracker());
}
