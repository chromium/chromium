// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/extensions/extensions_menu_site_permissions_page_view.h"

#include <vector>

#include "base/memory/scoped_refptr.h"
#include "chrome/browser/extensions/chrome_test_extension_loader.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/extensions/extensions_menu_coordinator.h"
#include "chrome/browser/ui/views/extensions/extensions_menu_delegate_desktop.h"
#include "chrome/browser/ui/views/extensions/extensions_menu_entry_view.h"
#include "chrome/browser/ui/views/extensions/extensions_menu_main_page_view.h"
#include "chrome/browser/ui/views/extensions/extensions_request_access_button.h"
#include "chrome/browser/ui/views/extensions/extensions_toolbar_browsertest.h"
#include "chrome/browser/ui/views/extensions/extensions_toolbar_button.h"
#include "chrome/common/chrome_features.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/ui_test_utils.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/browser/permissions/scripting_permissions_modifier.h"
#include "extensions/browser/permissions/site_permissions_helper.h"
#include "extensions/browser/permissions_manager.h"
#include "extensions/browser/test_extension_registry_observer.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_features.h"
#include "extensions/test/permissions_manager_waiter.h"
#include "extensions/test/test_extension_dir.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/events/event.h"
#include "ui/events/event_utils.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/controls/button/radio_button.h"
#include "ui/views/controls/button/toggle_button.h"
#include "ui/views/controls/label.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "url/gurl.h"

namespace {

using PermissionsManager = extensions::PermissionsManager;
using SitePermissionsHelper = extensions::SitePermissionsHelper;

}  // namespace

class ExtensionsSitePermissionsPageViewBrowserTest
    : public ExtensionsToolbarBrowserTest {
 public:
  ExtensionsSitePermissionsPageViewBrowserTest();
  ~ExtensionsSitePermissionsPageViewBrowserTest() override = default;
  ExtensionsSitePermissionsPageViewBrowserTest(
      const ExtensionsSitePermissionsPageViewBrowserTest&) = delete;
  ExtensionsSitePermissionsPageViewBrowserTest& operator=(
      const ExtensionsSitePermissionsPageViewBrowserTest&) = delete;

  // Opens menu on the main page with `close_on_deactivate` disabled before
  // showing the widget so that asynchronous/concurrent window deactivation in
  // parallel browser_tests does not close the menu.
  void ShowMenu();

  // Opens menu and navigates to site permissions page for `extension_id`. This
  // will CHECK if extension cannot have a site permissions page (e.g
  // restricted site).
  void ShowSitePermissionsPage(extensions::ExtensionId extension_id);

  // Returns whether me menu has the main page opened.
  bool IsMainPageOpened();

  // Returns whether the menu has the `extension_id` site permissions page
  // opened.
  bool IsSitePermissionsPageOpened(extensions::ExtensionId extension_id);

  // Returns the extensions that are showing site access requests in the
  // toolbar.
  std::vector<extensions::ExtensionId> GetExtensionsShowingRequests();

  // Since this is a test, the extensions menu widget sometimes needs a
  // nudge to re-layout the views.
  void LayoutMenuIfNecessary();

  ExtensionsMenuMainPageView* main_page();
  ExtensionsMenuSitePermissionsPageView* site_permissions_page();

  // ExtensionsToolbarBrowserTest:
  void TearDownOnMainThread() override;
};

ExtensionsSitePermissionsPageViewBrowserTest::
    ExtensionsSitePermissionsPageViewBrowserTest()
    : ExtensionsToolbarBrowserTest(
          /*enabled_features=*/{extensions_features::
                                    kExtensionsMenuAccessControl},
          /*disabled_features=*/{features::kWebUIExtensionsContainer}) {}

void ExtensionsSitePermissionsPageViewBrowserTest::ShowMenu() {
  std::unique_ptr<views::BubbleDialogDelegate> bubble_delegate =
      menu_coordinator()->CreateExtensionsMenuBubbleDialogDelegateForTesting(
          views::BubbleAnchor(extensions_button()), extensions_container());
  bubble_delegate->set_close_on_deactivate(false);
  views::BubbleDialogDelegate::CreateBubbleDeprecated(
      std::move(bubble_delegate),
      views::Widget::InitParams::NATIVE_WIDGET_OWNS_WIDGET)
      ->Show();
}

void ExtensionsSitePermissionsPageViewBrowserTest::ShowSitePermissionsPage(
    extensions::ExtensionId extension_id) {
  ShowMenu();
  menu_coordinator()->GetDelegateForTesting()->OpenSitePermissionsPage(
      extension_id);
}

bool ExtensionsSitePermissionsPageViewBrowserTest::IsMainPageOpened() {
  ExtensionsMenuMainPageView* page = main_page();
  return !!page;
}

bool ExtensionsSitePermissionsPageViewBrowserTest::IsSitePermissionsPageOpened(
    extensions::ExtensionId extension_id) {
  ExtensionsMenuSitePermissionsPageView* page = site_permissions_page();
  return page && page->extension_id() == extension_id;
}

std::vector<extensions::ExtensionId>
ExtensionsSitePermissionsPageViewBrowserTest::GetExtensionsShowingRequests() {
  return extensions_container()
      ->GetRequestAccessButton()
      ->GetExtensionIdsForTesting();
}

void ExtensionsSitePermissionsPageViewBrowserTest::LayoutMenuIfNecessary() {
  if (views::Widget* menu_widget =
          menu_coordinator()->GetExtensionsMenuWidget()) {
    menu_widget->LayoutRootViewIfNecessary();
  }
}

ExtensionsMenuMainPageView*
ExtensionsSitePermissionsPageViewBrowserTest::main_page() {
  ExtensionsMenuDelegateDesktop* menu_delegate =
      menu_coordinator()->GetDelegateForTesting();
  return menu_delegate ? menu_delegate->GetMainPageViewForTesting() : nullptr;
}

ExtensionsMenuSitePermissionsPageView*
ExtensionsSitePermissionsPageViewBrowserTest::site_permissions_page() {
  ExtensionsMenuDelegateDesktop* menu_delegate =
      menu_coordinator()->GetDelegateForTesting();
  return menu_delegate ? menu_delegate->GetSitePermissionsPageForTesting()
                       : nullptr;
}

void ExtensionsSitePermissionsPageViewBrowserTest::TearDownOnMainThread() {
  if (views::Widget* menu_widget =
          menu_coordinator()->GetExtensionsMenuWidget()) {
    menu_widget->CloseNow();
  }
  ExtensionsToolbarBrowserTest::TearDownOnMainThread();
}

IN_PROC_BROWSER_TEST_F(ExtensionsSitePermissionsPageViewBrowserTest,
                       AddAndRemoveExtensionWhenSitePermissionsPageIsOpen) {
  auto extensionA =
      InstallExtensionWithHostPermissions("A Extension", {"<all_urls>"});

  NavigateAndCommit(GURL("http://www.url.com"));
  ShowSitePermissionsPage(extensionA->id());

  // Verify site permissions page is open for extension A.
  EXPECT_TRUE(IsSitePermissionsPageOpened(extensionA->id()));

  // Adding a new extension doesn't affect the opened site permissions page for
  // extension A.
  auto extensionB =
      InstallExtensionWithHostPermissions("B Extension", {"<all_urls>"});
  // Add another extension to the menu, so that the menu doesn't close when
  // both extension A and B are removed.
  auto extensionC =
      InstallExtensionWithHostPermissions("C Extension", {"<all_urls>"});
  EXPECT_TRUE(IsSitePermissionsPageOpened(extensionA->id()));

  // Removing extension B doesn't affect the opened site permissions page for
  // extension A.
  UninstallExtension(extensionB->id());
  EXPECT_TRUE(IsSitePermissionsPageOpened(extensionA->id()));

  // Removing extension A closes its open site permissions page and menu
  // navigates back to the main page.
  UninstallExtension(extensionA->id());
  EXPECT_FALSE(IsSitePermissionsPageOpened(extensionA->id()));
  EXPECT_TRUE(IsMainPageOpened());
}

// Tests that removing the last extension while its site permissions page is
// open closes the menu bubble.
IN_PROC_BROWSER_TEST_F(ExtensionsSitePermissionsPageViewBrowserTest,
                       RemoveLastExtensionWhenSitePermissionsPageIsOpen) {
  auto extension =
      InstallExtensionWithHostPermissions("Extension", {"<all_urls>"});

  NavigateAndCommit(GURL("http://www.url.com"));
  ShowSitePermissionsPage(extension->id());
  EXPECT_TRUE(IsSitePermissionsPageOpened(extension->id()));

  UninstallExtension(extension->id());
  EXPECT_FALSE(IsSitePermissionsPageOpened(extension->id()));
  EXPECT_FALSE(IsMainPageOpened());
  EXPECT_FALSE(menu_coordinator()->IsShowing());
}

// Tests that the extension name is elided if it is too long.
IN_PROC_BROWSER_TEST_F(ExtensionsSitePermissionsPageViewBrowserTest,
                       LongExtensionNameIsElided) {
  std::string long_name =
      "A very very very very very very very very long extension name";
  auto extension =
      InstallExtensionWithHostPermissions(long_name, {"<all_urls>"});

  NavigateAndCommit(GURL("http://www.url.com"));
  ShowSitePermissionsPage(extension->id());
  EXPECT_TRUE(IsSitePermissionsPageOpened(extension->id()));

  views::Label* extension_name_label =
      site_permissions_page()->GetExtensionNameForTesting();
  ASSERT_TRUE(extension_name_label);
  EXPECT_EQ(extension_name_label->GetElideBehavior(), gfx::ELIDE_TAIL);
}

// Tests that menu navigates back to the main page when an extension, whose site
// permissions page is open, is disabled.
IN_PROC_BROWSER_TEST_F(ExtensionsSitePermissionsPageViewBrowserTest,
                       DisableAndEnableExtension) {
  auto extension =
      InstallExtensionWithHostPermissions("Test Extension", {"<all_urls>"});
  // Add another extension to the menu, so that the menu doesn't close when the
  // only extension is disabled.
  InstallExtensionWithHostPermissions("Other Extension", {"<all_urls>"});

  NavigateAndCommit(GURL("http://www.url.com"));
  ShowSitePermissionsPage(extension->id());
  EXPECT_TRUE(IsSitePermissionsPageOpened(extension->id()));

  DisableExtension(extension->id());
  LayoutMenuIfNecessary();
  WaitForAnimation();

  EXPECT_FALSE(IsSitePermissionsPageOpened(extension->id()));
  EXPECT_TRUE(IsMainPageOpened());
}

// Tests that menu navigates back to the main page when an extension, whose site
// permissions page is open, is reloaded.
IN_PROC_BROWSER_TEST_F(ExtensionsSitePermissionsPageViewBrowserTest,
                       ReloadExtension) {
  // Add another extension to the menu, so that the menu doesn't close when the
  // only extension is reloaded.
  InstallExtensionWithHostPermissions("Other Extension", {"<all_urls>"});

  // The extension must have a manifest to be reloaded.
  extensions::TestExtensionDir extension_directory;
  constexpr char kManifest[] = R"({
        "name": "Test Extension",
        "version": "1",
        "manifest_version": 3,
        "host_permissions": [
          "<all_urls>"
        ]
      })";
  extension_directory.WriteManifest(kManifest);
  extensions::ChromeTestExtensionLoader loader(profile());
  scoped_refptr<const extensions::Extension> extension =
      loader.LoadExtension(extension_directory.UnpackedPath());

  NavigateAndCommit(GURL("http://www.url.com"));
  ShowSitePermissionsPage(extension->id());
  EXPECT_TRUE(IsSitePermissionsPageOpened(extension->id()));

  // Reload the extension.
  extensions::TestExtensionRegistryObserver registry_observer(
      extensions::ExtensionRegistry::Get(profile()));
  ReloadExtension(extension->id());
  ASSERT_TRUE(registry_observer.WaitForExtensionLoaded());
  LayoutMenuIfNecessary();

  EXPECT_FALSE(IsSitePermissionsPageOpened(extension->id()));
  EXPECT_TRUE(IsMainPageOpened());
}

// Tests that toggling the show requests button changes whether an extension can
// show site access requests in the toolbar, and the UI is properly updated.
IN_PROC_BROWSER_TEST_F(ExtensionsSitePermissionsPageViewBrowserTest,
                       ShowRequestsTogglePressed) {
  auto extensionA =
      InstallExtensionWithHostPermissions("Extension A", {"<all_urls>"});
  auto extensionB =
      InstallExtensionWithHostPermissions("Extension B", {"<all_urls>"});
  WithholdHostPermissions(extensionA.get());
  WithholdHostPermissions(extensionB.get());

  NavigateAndCommit(GURL("http://www.url.com"));
  ShowSitePermissionsPage(extensionA->id());
  ASSERT_TRUE(IsSitePermissionsPageOpened(extensionA->id()));

  // RunScheduledLayout() is needed due to widget auto-resize.
  views::test::RunScheduledLayout(site_permissions_page());

  // By default, extensions are allowed to show request access in the toolbar.
  // However, request is only shown if extension adds a request for the site.
  EXPECT_TRUE(
      site_permissions_page()->GetShowRequestsToggleForTesting()->GetIsOn());
  EXPECT_THAT(GetExtensionsShowingRequests(), testing::IsEmpty());

  // Add site access requests for both extensions.
  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  AddHostAccessRequest(*extensionA, web_contents);
  AddHostAccessRequest(*extensionB, web_contents);

  // Both extensions should have a visible request in the toolbar.
  EXPECT_THAT(GetExtensionsShowingRequests(),
              testing::ElementsAre(extensionA->id(), extensionB->id()));

  // Toggle off the show requests button for extension A and verify it is not
  // requesting access in the toolbar.
  ClickButton(site_permissions_page()->GetShowRequestsToggleForTesting());
  WaitForAnimation();
  EXPECT_THAT(GetExtensionsShowingRequests(),
              testing::ElementsAre(extensionB->id()));

  // Toggle on the shows requests button for extension A and verify it is
  // requesting access in the toolbar.
  ASSERT_TRUE(site_permissions_page());
  ClickButton(site_permissions_page()->GetShowRequestsToggleForTesting());
  WaitForAnimation();
  EXPECT_THAT(GetExtensionsShowingRequests(),
              testing::ElementsAre(extensionA->id(), extensionB->id()));
}

// Tests that the UI is properly updated when an extension pref for showing site
// access requests in the toolbar changes while the menu is open.
IN_PROC_BROWSER_TEST_F(ExtensionsSitePermissionsPageViewBrowserTest,
                       ShowRequestsPrefChangedWithMenuOpen) {
  auto extension =
      InstallExtensionWithHostPermissions("Extension", {"<all_urls>"});
  WithholdHostPermissions(extension.get());

  NavigateAndCommit(GURL("http://www.url.com"));
  ShowSitePermissionsPage(extension->id());
  EXPECT_TRUE(IsSitePermissionsPageOpened(extension->id()));

  // Add site access request for extension.
  AddHostAccessRequest(*extension,
                       browser()->GetTabStripModel()->GetActiveWebContents());

  // By default, extensions are allowed to show request access in the toolbar.
  EXPECT_TRUE(
      site_permissions_page()->GetShowRequestsToggleForTesting()->GetIsOn());
  EXPECT_THAT(GetExtensionsShowingRequests(),
              testing::ElementsAre(extension->id()));

  // Directly change the show access requests pref for extension, since it can
  // be changed when menu is open, and verify toggle is updated and extension is
  // not requesting access in the toolbar.
  SitePermissionsHelper(browser()->GetProfile())
      .SetShowAccessRequestsInToolbar(extension->id(), false);
  EXPECT_FALSE(
      site_permissions_page()->GetShowRequestsToggleForTesting()->GetIsOn());
  EXPECT_THAT(GetExtensionsShowingRequests(), testing::IsEmpty());
}

// Tests that selecting a site acces option in the menu updates the extension
// site access.
IN_PROC_BROWSER_TEST_F(ExtensionsSitePermissionsPageViewBrowserTest,
                       SiteAccessUpdated) {
  auto extension =
      InstallExtensionWithHostPermissions("Extension", {"<all_urls>"});

  NavigateAndCommit(GURL("http://www.url.com"));

  ShowSitePermissionsPage(extension->id());
  EXPECT_TRUE(IsSitePermissionsPageOpened(extension->id()));

  // RunScheduledLayout() is needed due to widget auto-resize.
  views::test::RunScheduledLayout(site_permissions_page());

  auto* on_click_button =
      site_permissions_page()->GetSiteAccessButtonForTesting(
          PermissionsManager::UserSiteAccess::kOnClick);
  auto* on_site_button = site_permissions_page()->GetSiteAccessButtonForTesting(
      PermissionsManager::UserSiteAccess::kOnSite);
  auto* on_all_sites_button =
      site_permissions_page()->GetSiteAccessButtonForTesting(
          PermissionsManager::UserSiteAccess::kOnAllSites);

  // By default, an extension has site access to all sites.
  EXPECT_FALSE(on_click_button->GetChecked());
  EXPECT_FALSE(on_site_button->GetChecked());
  EXPECT_TRUE(on_all_sites_button->GetChecked());

  extensions::PermissionsManagerWaiter waiter(
      PermissionsManager::Get(browser()->GetProfile()));
  ClickButton(on_click_button);
  waiter.WaitForExtensionPermissionsUpdate();

  // Selecting a different site access updates the extension site access, which
  // is reflected in the UI.
  EXPECT_TRUE(on_click_button->GetChecked());
  EXPECT_FALSE(on_site_button->GetChecked());
  EXPECT_FALSE(on_all_sites_button->GetChecked());
}

// Tests that the menu UI is properly updated when the extension's site access
// is changed to "on click" while the menu is open.
IN_PROC_BROWSER_TEST_F(ExtensionsSitePermissionsPageViewBrowserTest,
                       SiteAccessUpdatedWithMenuOpen_OnClick) {
  auto extension =
      InstallExtensionWithHostPermissions("Extension", {"<all_urls>"});

  NavigateAndCommit(GURL("http://www.url.com"));
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();

  ShowSitePermissionsPage(extension->id());
  EXPECT_TRUE(IsSitePermissionsPageOpened(extension->id()));

  UpdateUserSiteAccess(*extension, web_contents,
                       PermissionsManager::UserSiteAccess::kOnClick);

  auto* on_click_button =
      site_permissions_page()->GetSiteAccessButtonForTesting(
          PermissionsManager::UserSiteAccess::kOnClick);
  auto* on_site_button = site_permissions_page()->GetSiteAccessButtonForTesting(
      PermissionsManager::UserSiteAccess::kOnSite);
  auto* on_all_sites_button =
      site_permissions_page()->GetSiteAccessButtonForTesting(
          PermissionsManager::UserSiteAccess::kOnAllSites);
  EXPECT_TRUE(on_click_button->GetChecked());
  EXPECT_FALSE(on_site_button->GetChecked());
  EXPECT_FALSE(on_all_sites_button->GetChecked());
}

// Tests that the menu UI is properly updated when the extension's site access
// is changed to "on site" while the menu is open.
IN_PROC_BROWSER_TEST_F(ExtensionsSitePermissionsPageViewBrowserTest,
                       SiteAccessUpdatedWithMenuOpen_OnSite) {
  auto extension =
      InstallExtensionWithHostPermissions("Extension", {"<all_urls>"});

  NavigateAndCommit(GURL("http://www.url.com"));
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();

  ShowSitePermissionsPage(extension->id());
  EXPECT_TRUE(IsSitePermissionsPageOpened(extension->id()));

  UpdateUserSiteAccess(*extension, web_contents,
                       PermissionsManager::UserSiteAccess::kOnSite);

  auto* on_click_button =
      site_permissions_page()->GetSiteAccessButtonForTesting(
          PermissionsManager::UserSiteAccess::kOnClick);
  auto* on_site_button = site_permissions_page()->GetSiteAccessButtonForTesting(
      PermissionsManager::UserSiteAccess::kOnSite);
  auto* on_all_sites_button =
      site_permissions_page()->GetSiteAccessButtonForTesting(
          PermissionsManager::UserSiteAccess::kOnAllSites);
  EXPECT_FALSE(on_click_button->GetChecked());
  EXPECT_TRUE(on_site_button->GetChecked());
  EXPECT_FALSE(on_all_sites_button->GetChecked());
}

// Tests that the menu UI is properly updated when the extension's site access
// is changed to "on all sites" while the menu is open.
IN_PROC_BROWSER_TEST_F(ExtensionsSitePermissionsPageViewBrowserTest,
                       SiteAccessUpdatedWithMenuOpen_OnAllSites) {
  auto extension =
      InstallExtensionWithHostPermissions("Extension", {"<all_urls>"});

  // Withhold the extension host permissions since they are granted by default,
  // so we can test changing site access to "on all sites".
  WithholdHostPermissions(extension.get());

  NavigateAndCommit(GURL("http://www.url.com"));
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();

  ShowSitePermissionsPage(extension->id());
  EXPECT_TRUE(IsSitePermissionsPageOpened(extension->id()));

  UpdateUserSiteAccess(*extension, web_contents,
                       PermissionsManager::UserSiteAccess::kOnAllSites);

  auto* on_click_button =
      site_permissions_page()->GetSiteAccessButtonForTesting(
          PermissionsManager::UserSiteAccess::kOnClick);
  auto* on_site_button = site_permissions_page()->GetSiteAccessButtonForTesting(
      PermissionsManager::UserSiteAccess::kOnSite);
  auto* on_all_sites_button =
      site_permissions_page()->GetSiteAccessButtonForTesting(
          PermissionsManager::UserSiteAccess::kOnAllSites);
  EXPECT_FALSE(on_click_button->GetChecked());
  EXPECT_FALSE(on_site_button->GetChecked());
  EXPECT_TRUE(on_all_sites_button->GetChecked());
}

// Test that navigating to a new site where the user doesn't have runtime host
// permissions controls (e.g restricted site) closes the site permissions page.
IN_PROC_BROWSER_TEST_F(
    ExtensionsSitePermissionsPageViewBrowserTest,
    PageNavigationWithMenuOpen_UserLosesRuntimeHostPermissionsControls) {
  auto extension =
      InstallExtensionWithHostPermissions("Extension", {"<all_urls>"});

  NavigateAndCommit(GURL("http://www.non-restricted.com"));

  ShowSitePermissionsPage(extension->id());
  EXPECT_FALSE(IsMainPageOpened());
  EXPECT_TRUE(IsSitePermissionsPageOpened(extension->id()));

  // While the menu is open, navigate to an url where extension should not have
  // a site permissions page.
  NavigateAndCommit(GURL("chrome://extensions"));

  // Menu should navigate back to main page since site permissions page should
  // not be visible for the new url.
  EXPECT_TRUE(IsMainPageOpened());
  EXPECT_FALSE(IsSitePermissionsPageOpened(extension->id()));
}

// Test that navigating to a new site where the user still has runtime host
// permissions controls updates the page contents.
IN_PROC_BROWSER_TEST_F(
    ExtensionsSitePermissionsPageViewBrowserTest,
    PageNavigationWithMenuOpen_UserMaintainsRuntimeHostPermissionsControls) {
  constexpr char kUrlA[] = "http://www.a.com";
  const GURL url_A(kUrlA);
  auto extension = InstallExtension("Extension", {"activeTab"}, {url_A.spec()});

  NavigateAndCommit(url_A);
  ShowSitePermissionsPage(extension->id());

  // Menu should be open in site permissions page because the extension has site
  // permissions.
  EXPECT_FALSE(IsMainPageOpened());
  EXPECT_TRUE(IsSitePermissionsPageOpened(extension->id()));

  auto* on_click_button =
      site_permissions_page()->GetSiteAccessButtonForTesting(
          PermissionsManager::UserSiteAccess::kOnClick);
  auto* on_site_button = site_permissions_page()->GetSiteAccessButtonForTesting(
      PermissionsManager::UserSiteAccess::kOnSite);
  auto* on_all_sites_button =
      site_permissions_page()->GetSiteAccessButtonForTesting(
          PermissionsManager::UserSiteAccess::kOnAllSites);

  // Extension requested access to url A, thus user can select "on site" or "on
  // click" access.
  EXPECT_TRUE(on_click_button->GetEnabled());
  EXPECT_TRUE(on_site_button->GetEnabled());
  EXPECT_FALSE(on_all_sites_button->GetEnabled());

  // While the menu is open, navigate to an url where the extension should
  // also have a site permissions page.
  NavigateAndCommit(GURL("http://www.b.com"));

  // Menu should navigate back to main page.
  EXPECT_TRUE(IsMainPageOpened());
  EXPECT_FALSE(IsSitePermissionsPageOpened(extension->id()));
}

// Tests that uncommitted navigations (e.g. 204 No Content or aborted old frame
// navigations) and subframe navigations do not close the site permissions page.
IN_PROC_BROWSER_TEST_F(
    ExtensionsSitePermissionsPageViewBrowserTest,
    UncommittedOrSubframeNavigationDoesNotCloseSitePermissionsPage) {
  auto extension =
      InstallExtensionWithHostPermissions("Extension", {"<all_urls>"});

  NavigateAndCommit(
      embedded_test_server()->GetURL("www.a.com", "/iframe.html"));
  ShowSitePermissionsPage(extension->id());
  ASSERT_FALSE(IsMainPageOpened());
  ASSERT_TRUE(IsSitePermissionsPageOpened(extension->id()));

  // An uncommitted main-frame navigation (204 No Content) should not cause the
  // menu to navigate back to the main page.
  EXPECT_FALSE(content::NavigateToURL(
      web_contents(),
      embedded_test_server()->GetURL("www.a.com", "/nocontent")));
  EXPECT_FALSE(IsMainPageOpened());
  EXPECT_TRUE(IsSitePermissionsPageOpened(extension->id()));

  // Navigating a subframe should also not cause the menu to navigate back to
  // the main page.
  ASSERT_TRUE(content::NavigateIframeToURL(
      web_contents(), "test",
      embedded_test_server()->GetURL("www.b.com", "/title1.html")));
  EXPECT_FALSE(IsMainPageOpened());
  EXPECT_TRUE(IsSitePermissionsPageOpened(extension->id()));
}

// Tests that the site access radio buttons are mutually exclusive, and focusing
// a radio button does not result in multiple selected radio buttons.
IN_PROC_BROWSER_TEST_F(ExtensionsSitePermissionsPageViewBrowserTest,
                       RadioButtonsAreMutuallyExclusive) {
  auto extension =
      InstallExtensionWithHostPermissions("Extension", {"<all_urls>"});

  NavigateAndCommit(GURL("http://www.url.com"));
  ShowSitePermissionsPage(extension->id());
  EXPECT_TRUE(IsSitePermissionsPageOpened(extension->id()));

  // Activate the widget so focus changes are processed.
  auto* widget = site_permissions_page()->GetWidget();
  ASSERT_TRUE(widget);
  widget->Activate();

  // RunScheduledLayout() is needed due to widget auto-resize.
  views::test::RunScheduledLayout(site_permissions_page());

  auto* on_click_button =
      site_permissions_page()->GetSiteAccessButtonForTesting(
          PermissionsManager::UserSiteAccess::kOnClick);
  auto* on_site_button = site_permissions_page()->GetSiteAccessButtonForTesting(
      PermissionsManager::UserSiteAccess::kOnSite);
  auto* on_all_sites_button =
      site_permissions_page()->GetSiteAccessButtonForTesting(
          PermissionsManager::UserSiteAccess::kOnAllSites);

  // By default, the "always on all sites" option is checked.
  EXPECT_FALSE(on_click_button->GetChecked());
  EXPECT_FALSE(on_site_button->GetChecked());
  EXPECT_TRUE(on_all_sites_button->GetChecked());

  // Focus the "always on site" button. Since `select_on_focus_` is true for
  // RadioButton, focusing it checks the button.
  on_site_button->OnFocus();

  // Verify that only the focused button is checked, and the previously checked
  // one is now unchecked.
  EXPECT_FALSE(on_click_button->GetChecked());
  EXPECT_TRUE(on_site_button->GetChecked());
  EXPECT_FALSE(on_all_sites_button->GetChecked());

  // Focus the "ask on every visit" button.
  on_click_button->OnFocus();

  // Verify that only the newly focused button is checked.
  EXPECT_TRUE(on_click_button->GetChecked());
  EXPECT_FALSE(on_site_button->GetChecked());
  EXPECT_FALSE(on_all_sites_button->GetChecked());
}

// Verifies that if a cross-origin navigation occurs while the site permissions
// sub-page is open and causes
// `ExtensionsMenuDelegateDesktop::OnPageNavigation()` to rebuild back to
// `ExtensionsMenuMainPageView`, an immediate in-flight click on the rebuilt
// version does not inadvertently grant site access to the newly committed
// origin (crbug.com/523237501).
IN_PROC_BROWSER_TEST_F(
    ExtensionsSitePermissionsPageViewBrowserTest,
    SitePermissionsPageNavigationDoesNotGrantNewOriginAccessOnImmediateToggleClick) {
  // Install an extension requesting `<all_urls>` host permissions.
  scoped_refptr<const extensions::Extension> extension =
      InstallExtensionWithHostPermissions(
          /*name=*/"Test Extension", /*host_permissions=*/{"<all_urls>"});
  ASSERT_TRUE(extension);

  const GURL origin_a_url = embedded_test_server()->GetURL(
      /*hostname=*/"a.com", /*relative_url=*/"/title1.html");
  const GURL origin_b_url = embedded_test_server()->GetURL(
      /*hostname=*/"b.com", /*relative_url=*/"/title1.html");

  // Navigate to the initial origin.
  NavigateAndCommit(origin_a_url);

  // Set the extension's user site access to on-click (withheld) on all sites so
  // that the user must explicitly grant access per site.
  extensions::PermissionsManagerWaiter waiter(
      PermissionsManager::Get(profile()));
  SitePermissionsHelper(profile()).UpdateSiteAccess(
      *extension, web_contents(),
      /*new_access=*/PermissionsManager::UserSiteAccess::kOnClick,
      /*expected_origin=*/
      web_contents()->GetPrimaryMainFrame()->GetLastCommittedOrigin());
  {
    SCOPED_TRACE("Waiting for initial on click site access update");
    waiter.WaitForExtensionPermissionsUpdate();
  }
  ASSERT_EQ(GetUserSiteAccess(*extension, origin_a_url),
            PermissionsManager::UserSiteAccess::kOnClick);
  ASSERT_EQ(GetUserSiteAccess(*extension, origin_b_url),
            PermissionsManager::UserSiteAccess::kOnClick);

  // Open the Extensions Menu and navigate to the extension's site permissions
  // sub-page while on `origin_a_url`.
  ShowSitePermissionsPage(extension->id());
  ASSERT_FALSE(IsMainPageOpened());
  ASSERT_TRUE(IsSitePermissionsPageOpened(extension->id()));

  // Trigger a cross-origin same-tab navigation to `origin_b_url` while the site
  // permissions sub-page is open.
  // `ExtensionsMenuDelegateDesktop::OnPageNavigation()` synchronously switches
  // the menu back to a freshly constructed `ExtensionsMenuMainPageView`.
  NavigateAndCommit(origin_b_url);
  ASSERT_TRUE(IsMainPageOpened());
  ASSERT_FALSE(IsSitePermissionsPageOpened(extension->id()));
  LayoutMenuIfNecessary();

  // Locate the newly rebuilt `ExtensionsMenuEntryView` on the main page.
  ASSERT_TRUE(main_page());
  std::vector<ExtensionsMenuEntryView*> entries = main_page()->GetMenuEntries();
  ASSERT_EQ(entries.size(), 1u);
  ExtensionsMenuEntryView* entry_view = entries.front();
  views::ToggleButton* site_access_toggle =
      entry_view->site_access_toggle_for_testing();
  ASSERT_TRUE(site_access_toggle);
  EXPECT_FALSE(site_access_toggle->GetIsOn());

  // Simulate an in-flight user mouse click landing immediately on the rebuilt
  // `site_access_toggle` right after the sub-page to main-page swap.
  ui::MouseEvent press_event(ui::EventType::kMousePressed,
                             /*location=*/gfx::PointF(1, 1),
                             /*root_location=*/gfx::PointF(1, 1),
                             /*time_stamp=*/ui::EventTimeForNow(),
                             /*flags=*/ui::EF_LEFT_MOUSE_BUTTON,
                             /*changed_button_flags=*/ui::EF_LEFT_MOUSE_BUTTON);
  ui::MouseEvent release_event(
      ui::EventType::kMouseReleased, /*location=*/gfx::PointF(1, 1),
      /*root_location=*/gfx::PointF(1, 1),
      /*time_stamp=*/ui::EventTimeForNow(),
      /*flags=*/ui::EF_LEFT_MOUSE_BUTTON,
      /*changed_button_flags=*/ui::EF_LEFT_MOUSE_BUTTON);
  site_access_toggle->OnMousePressed(press_event);
  site_access_toggle->OnMouseReleased(release_event);

  // Verify that `origin_b_url` remains at on-click (withheld) and has not been
  // granted on-site or on-all-sites access.
  EXPECT_FALSE(site_access_toggle->GetIsOn());
  EXPECT_EQ(GetUserSiteAccess(*extension, origin_b_url),
            PermissionsManager::UserSiteAccess::kOnClick);
}

// Verifies that if a cross-origin navigation occurs while
// `ExtensionsMenuMainPageView` is open and
// `ExtensionsMenuDelegateDesktop::OnPageNavigation()` updates the menu entries,
// an immediate in-flight click on the site access toggle does not inadvertently
// grant site access to the newly committed origin (crbug.com/523237501).
// This test is placed in `ExtensionsSitePermissionsPageViewBrowserTest` rather
// than `ExtensionsMenuMainPageViewBrowserTest` because
// `ExtensionsMenuMainPageViewBrowserTest` disables input protection via the
// `views::switches::kDisableInputEventActivationProtectionForTesting` command
// line switch for all of its tests.
IN_PROC_BROWSER_TEST_F(
    ExtensionsSitePermissionsPageViewBrowserTest,
    MainPageNavigationDoesNotGrantNewOriginAccessOnImmediateToggleClick) {
  // Install an extension requesting `<all_urls>` host permissions.
  scoped_refptr<const extensions::Extension> extension =
      InstallExtensionWithHostPermissions(
          /*name=*/"Test Extension", /*host_permissions=*/{"<all_urls>"});
  ASSERT_TRUE(extension);

  const GURL origin_a_url = embedded_test_server()->GetURL(
      /*hostname=*/"a.com", /*relative_url=*/"/title1.html");
  const GURL origin_b_url = embedded_test_server()->GetURL(
      /*hostname=*/"b.com", /*relative_url=*/"/title1.html");

  // Navigate to the initial origin (`origin_a_url`).
  NavigateAndCommit(origin_a_url);

  // Set the extension's user site access to on-click (withheld) on all sites so
  // that the user must explicitly grant access per site.
  extensions::PermissionsManagerWaiter waiter(
      PermissionsManager::Get(profile()));
  SitePermissionsHelper(profile()).UpdateSiteAccess(
      *extension, web_contents(),
      /*new_access=*/PermissionsManager::UserSiteAccess::kOnClick,
      /*expected_origin=*/
      web_contents()->GetPrimaryMainFrame()->GetLastCommittedOrigin());
  {
    SCOPED_TRACE("Waiting for initial on click site access update");
    waiter.WaitForExtensionPermissionsUpdate();
  }
  ASSERT_EQ(GetUserSiteAccess(*extension, origin_a_url),
            PermissionsManager::UserSiteAccess::kOnClick);
  ASSERT_EQ(GetUserSiteAccess(*extension, origin_b_url),
            PermissionsManager::UserSiteAccess::kOnClick);

  // Open the Extensions Menu main page while on `origin_a_url`.
  ShowMenu();
  ASSERT_TRUE(IsMainPageOpened());
  LayoutMenuIfNecessary();

  // Trigger a cross-origin same-tab navigation to `origin_b_url` while the main
  // page is open. `ExtensionsMenuDelegateDesktop::OnPageNavigation()` updates
  // the existing `ExtensionsMenuEntryView` in place and resets input
  // protection.
  NavigateAndCommit(origin_b_url);
  ASSERT_TRUE(IsMainPageOpened());
  LayoutMenuIfNecessary();

  // Locate `ExtensionsMenuEntryView` on the main page.
  ASSERT_TRUE(main_page());
  std::vector<ExtensionsMenuEntryView*> entries = main_page()->GetMenuEntries();
  ASSERT_EQ(entries.size(), 1u);
  ExtensionsMenuEntryView* entry_view = entries.front();
  views::ToggleButton* site_access_toggle =
      entry_view->site_access_toggle_for_testing();
  ASSERT_TRUE(site_access_toggle);
  EXPECT_FALSE(site_access_toggle->GetIsOn());

  // Simulate an in-flight user mouse click landing immediately on
  // `site_access_toggle` right after the cross-origin navigation update.
  ui::MouseEvent press_event(ui::EventType::kMousePressed,
                             /*location=*/gfx::PointF(1, 1),
                             /*root_location=*/gfx::PointF(1, 1),
                             /*time_stamp=*/ui::EventTimeForNow(),
                             /*flags=*/ui::EF_LEFT_MOUSE_BUTTON,
                             /*changed_button_flags=*/ui::EF_LEFT_MOUSE_BUTTON);
  ui::MouseEvent release_event(
      ui::EventType::kMouseReleased, /*location=*/gfx::PointF(1, 1),
      /*root_location=*/gfx::PointF(1, 1),
      /*time_stamp=*/ui::EventTimeForNow(),
      /*flags=*/ui::EF_LEFT_MOUSE_BUTTON,
      /*changed_button_flags=*/ui::EF_LEFT_MOUSE_BUTTON);
  site_access_toggle->OnMousePressed(press_event);
  site_access_toggle->OnMouseReleased(release_event);

  // Verify that `origin_b_url` remains at on-click (withheld) and
  // `site_access_toggle` remains off.
  EXPECT_FALSE(site_access_toggle->GetIsOn());
  EXPECT_EQ(GetUserSiteAccess(*extension, origin_b_url),
            PermissionsManager::UserSiteAccess::kOnClick);
}

// Verifies that the site access radio group section exposes its
// `ui::ElementIdentifier` to `ElementTrackerViews` (used by IPH tutorials).
IN_PROC_BROWSER_TEST_F(ExtensionsSitePermissionsPageViewBrowserTest,
                       SiteAccessSectionElementIdentifierIsTracked) {
  auto extension =
      InstallExtensionWithHostPermissions("Extension", {"<all_urls>"});

  NavigateAndCommit(GURL("http://www.url.com"));
  ShowSitePermissionsPage(extension->id());
  LayoutMenuIfNecessary();
  ASSERT_TRUE(IsSitePermissionsPageOpened(extension->id()));

  const ui::ElementContext context =
      views::ElementTrackerViews::GetContextForView(extensions_button());
  ASSERT_TRUE(context);

  views::View* site_access_section =
      views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
          kExtensionsMenuSiteAccessSectionElementId, context);
  ASSERT_TRUE(site_access_section);
  EXPECT_TRUE(site_permissions_page()->Contains(site_access_section));
  EXPECT_TRUE(site_access_section->Contains(
      site_permissions_page()->GetSiteAccessButtonForTesting(
          PermissionsManager::UserSiteAccess::kOnClick)));
  EXPECT_TRUE(site_access_section->Contains(
      site_permissions_page()->GetSiteAccessButtonForTesting(
          PermissionsManager::UserSiteAccess::kOnSite)));
  EXPECT_TRUE(site_access_section->Contains(
      site_permissions_page()->GetSiteAccessButtonForTesting(
          PermissionsManager::UserSiteAccess::kOnAllSites)));
}

class ExtensionsSitePermissionsPageViewSiteAccessOptionsBrowserTest
    : public ExtensionsToolbarBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  ExtensionsSitePermissionsPageViewSiteAccessOptionsBrowserTest()
      : ExtensionsToolbarBrowserTest(
            /*enabled_features=*/
            GetParam()
                ? std::vector<base::test::FeatureRef>(
                      {extensions_features::kExtensionsMenuAccessControl,
                       extensions_features::kExtensionInstallSiteAccessOptions})
                : std::vector<base::test::FeatureRef>(
                      {extensions_features::kExtensionsMenuAccessControl}),
            /*disabled_features=*/
            GetParam() ? std::vector<base::test::FeatureRef>(
                             {features::kWebUIExtensionsContainer})
                       : std::vector<base::test::FeatureRef>(
                             {features::kWebUIExtensionsContainer,
                              extensions_features::
                                  kExtensionInstallSiteAccessOptions})) {}

  void ShowSitePermissionsPage(extensions::ExtensionId extension_id) {
    std::unique_ptr<views::BubbleDialogDelegate> bubble_delegate =
        menu_coordinator()->CreateExtensionsMenuBubbleDialogDelegateForTesting(
            views::BubbleAnchor(extensions_button()), extensions_container());
    bubble_delegate->set_close_on_deactivate(false);
    views::BubbleDialogDelegate::CreateBubbleDeprecated(
        std::move(bubble_delegate),
        views::Widget::InitParams::NATIVE_WIDGET_OWNS_WIDGET)
        ->Show();
    menu_coordinator()->GetDelegateForTesting()->OpenSitePermissionsPage(
        extension_id);
  }

  ExtensionsMenuSitePermissionsPageView* site_permissions_page() {
    return menu_coordinator()
        ->GetDelegateForTesting()
        ->GetSitePermissionsPageForTesting();
  }

  void TearDownOnMainThread() override {
    if (menu_coordinator() && menu_coordinator()->IsShowing()) {
      menu_coordinator()->Hide();
    }
    ExtensionsToolbarBrowserTest::TearDownOnMainThread();
  }
};

// Verifies that the site access option titles and descriptions in the site
// permissions page update when `kExtensionInstallSiteAccessOptions` is enabled.
IN_PROC_BROWSER_TEST_P(
    ExtensionsSitePermissionsPageViewSiteAccessOptionsBrowserTest,
    SiteAccessOptionStrings) {
  auto extension =
      InstallExtensionWithHostPermissions("Extension", {"<all_urls>"});
  NavigateAndCommit(GURL("http://www.url.com"));

  ShowSitePermissionsPage(extension->id());
  ASSERT_TRUE(site_permissions_page());

  auto get_description_label = [](views::RadioButton* button) -> views::Label* {
    views::View* container = button->parent();
    if (!container || container->children().size() < 2) {
      return nullptr;
    }
    return views::AsViewClass<views::Label>(container->children()[1]);
  };

  auto* on_click_button =
      site_permissions_page()->GetSiteAccessButtonForTesting(
          PermissionsManager::UserSiteAccess::kOnClick);
  auto* on_site_button = site_permissions_page()->GetSiteAccessButtonForTesting(
      PermissionsManager::UserSiteAccess::kOnSite);
  auto* on_all_sites_button =
      site_permissions_page()->GetSiteAccessButtonForTesting(
          PermissionsManager::UserSiteAccess::kOnAllSites);
  ASSERT_TRUE(on_click_button);
  ASSERT_TRUE(on_site_button);
  ASSERT_TRUE(on_all_sites_button);

  views::Label* on_click_description = get_description_label(on_click_button);
  views::Label* on_site_description = get_description_label(on_site_button);
  views::Label* on_all_sites_description =
      get_description_label(on_all_sites_button);
  ASSERT_TRUE(on_click_description);
  ASSERT_TRUE(on_site_description);
  ASSERT_TRUE(on_all_sites_description);

  const bool feature_enabled = GetParam();
  EXPECT_EQ(
      on_click_button->GetText(),
      l10n_util::GetStringUTF16(
          feature_enabled
              ? IDS_EXTENSIONS_MENU_SITE_PERMISSIONS_PAGE_SITE_ACCESS_ON_CLICK_TEXT_V2
              : IDS_EXTENSIONS_MENU_SITE_PERMISSIONS_PAGE_SITE_ACCESS_ON_CLICK_TEXT));
  EXPECT_EQ(
      on_all_sites_button->GetText(),
      l10n_util::GetStringUTF16(
          IDS_EXTENSIONS_MENU_SITE_PERMISSIONS_PAGE_SITE_ACCESS_ON_ALL_SITES_TEXT));

  EXPECT_EQ(
      on_click_description->GetText(),
      l10n_util::GetStringUTF16(
          feature_enabled
              ? IDS_EXTENSIONS_MENU_SITE_PERMISSIONS_PAGE_SITE_ACCESS_ON_CLICK_DESCRIPTION_V2
              : IDS_EXTENSIONS_MENU_SITE_PERMISSIONS_PAGE_SITE_ACCESS_ON_CLICK_DESCRIPTION));
  EXPECT_EQ(
      on_site_description->GetText(),
      l10n_util::GetStringUTF16(
          feature_enabled
              ? IDS_EXTENSIONS_MENU_SITE_PERMISSIONS_PAGE_SITE_ACCESS_ON_SITE_DESCRIPTION_V2
              : IDS_EXTENSIONS_MENU_SITE_PERMISSIONS_PAGE_SITE_ACCESS_ON_SITE_DESCRIPTION));
  EXPECT_EQ(
      on_all_sites_description->GetText(),
      l10n_util::GetStringUTF16(
          feature_enabled
              ? IDS_EXTENSIONS_MENU_SITE_PERMISSIONS_PAGE_SITE_ACCESS_ON_ALL_SITES_DESCRIPTION_V2
              : IDS_EXTENSIONS_MENU_SITE_PERMISSIONS_PAGE_SITE_ACCESS_ON_ALL_SITES_DESCRIPTION));
}

INSTANTIATE_TEST_SUITE_P(
    All,
    ExtensionsSitePermissionsPageViewSiteAccessOptionsBrowserTest,
    testing::Bool(),
    [](const testing::TestParamInfo<bool>& info) {
      return info.param ? "SiteAccessOptionsEnabled"
                        : "SiteAccessOptionsDisabled";
    });
