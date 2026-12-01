// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/extensions/extensions_toolbar_view_model.h"

#include <optional>

#include "base/auto_reset.h"
#include "base/json/values_util.h"
#include "base/memory/raw_ptr.h"
#include "base/time/time.h"
#include "chrome/browser/extensions/extension_browsertest.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/extensions/extension_view_host.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/extensions/extension_action_delegate.h"
#include "chrome/browser/ui/extensions/extension_action_view_model.h"
#include "chrome/browser/ui/toolbar/toolbar_actions_model.h"
#include "components/crx_file/id_util.h"
#include "components/prefs/pref_service.h"
#include "components/sync/model/string_ordinal.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/browser/extension_pref_names.h"
#include "extensions/browser/extension_prefs.h"
#include "extensions/browser/extension_registrar.h"
#include "extensions/browser/host_access_request_helper.h"
#include "extensions/browser/install_flag.h"
#include "extensions/browser/permissions/scripting_permissions_modifier.h"
#include "extensions/browser/permissions_manager.h"
#include "extensions/browser/pref_names.h"
#include "extensions/browser/unloaded_extension_reason.h"
#include "extensions/buildflags/buildflags.h"
#include "extensions/common/extension_builder.h"
#include "extensions/common/mojom/manifest.mojom-shared.h"
#include "extensions/test/permissions_manager_waiter.h"
#include "net/dns/mock_host_resolver.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "url/gurl.h"
#include "url/origin.h"

static_assert(BUILDFLAG(ENABLE_EXTENSIONS_CORE));

using testing::_;
using ::testing::ElementsAre;
using ::testing::ElementsAreArray;

namespace {

// Minimal stub for ExtensionActionDelegate.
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
class TestExtensionsToolbarDelegate
    : public ExtensionsToolbarViewModel::Delegate {
 public:
  explicit TestExtensionsToolbarDelegate(BrowserWindowInterface* browser)
      : browser_(browser) {}
  ~TestExtensionsToolbarDelegate() override = default;

  std::unique_ptr<ExtensionActionViewModel> CreateActionViewModel(
      const ToolbarActionsModel::ActionId& action_id,
      ExtensionsContainer* extensions_container) override {
    return ExtensionActionViewModel::Create(
        action_id, browser_, std::make_unique<FakeExtensionActionDelegate>());
  }

  void HideActivePopup() override {}
  void CloseExtensionsMenuIfOpen() override {}
  void ToggleExtensionsMenu() override {}
  bool CanShowToolbarActionPopupForAPICall(
      const std::string& action_id) override {
    return true;
  }

 private:
  raw_ptr<BrowserWindowInterface> browser_;
};

class MockExtensionsToolbarObserver
    : public ExtensionsToolbarViewModel::Observer {
 public:
  MockExtensionsToolbarObserver() = default;
  ~MockExtensionsToolbarObserver() override = default;

  MOCK_METHOD(void, OnActionsInitialized, (), (override));
  MOCK_METHOD(void,
              OnActionAdded,
              (const ToolbarActionsModel::ActionId&),
              (override));
  MOCK_METHOD(void,
              OnActionRemoved,
              (const ToolbarActionsModel::ActionId&),
              (override));
  MOCK_METHOD(void,
              OnActionUpdated,
              (const ToolbarActionsModel::ActionId&),
              (override));
  MOCK_METHOD(void, OnPinnedActionsChanged, (), (override));
  MOCK_METHOD(void,
              OnActiveWebContentsChanged,
              (bool, content::WebContents*),
              (override));
};

}  // namespace

class ExtensionsToolbarViewModelBrowserTest
    : public extensions::ExtensionBrowserTest {
 public:
  ExtensionsToolbarViewModelBrowserTest() = default;
  ~ExtensionsToolbarViewModelBrowserTest() override = default;

  // Adds a basic extension.
  scoped_refptr<const extensions::Extension> AddExtension(
      const std::string& name);

  // Adds an `extension` with the given `host_permissions`,
  // `permissions` and `location`.
  scoped_refptr<const extensions::Extension> AddExtension(
      const std::string& name,
      const std::vector<std::string>& permissions,
      const std::vector<std::string>& host_permissions,
      bool withhold_permissions = false);

  // Navigates the active web contents to a URL on `host_name`.
  void NavigateTo(std::string_view host_name);

  // ExtensionBrowserTest:
  void SetUpOnMainThread() override;
  void TearDownOnMainThread() override;

  ExtensionsToolbarViewModel* toolbar_model() { return toolbar_model_.get(); }
  MockExtensionsToolbarObserver& mock_observer() { return mock_observer_; }

 private:
  std::unique_ptr<TestExtensionsToolbarDelegate> toolbar_delegate_;
  std::unique_ptr<ExtensionsToolbarViewModel> toolbar_model_;

  testing::NiceMock<MockExtensionsToolbarObserver> mock_observer_;
  std::optional<base::AutoReset<base::TimeDelta>> cooldown_reset_;
};

scoped_refptr<const extensions::Extension>
ExtensionsToolbarViewModelBrowserTest::AddExtension(const std::string& name) {
  return AddExtension(name, /*permissions=*/{}, /*host_permissions=*/{});
}

scoped_refptr<const extensions::Extension>
ExtensionsToolbarViewModelBrowserTest::AddExtension(
    const std::string& name,
    const std::vector<std::string>& permissions,
    const std::vector<std::string>& host_permissions,
    bool withhold_permissions) {
  scoped_refptr<const extensions::Extension> extension =
      extensions::ExtensionBuilder(name)
          .AddAPIPermissions(permissions)
          .AddHostPermissions(host_permissions)
          .SetAction(extensions::ActionInfo::Type::kBrowser)
          .SetID(crx_file::id_util::GenerateId(name))
          .Build();
  if (withhold_permissions) {
    extensions::ExtensionPrefs::Get(profile())->SetWithholdingPermissions(
        extension->id(), true);
  }
  extension_registrar()->AddExtension(extension.get());
  return extension;
}

void ExtensionsToolbarViewModelBrowserTest::NavigateTo(
    std::string_view host_name) {
  const GURL url = embedded_test_server()->GetURL(host_name, "/simple.html");
  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(), url));
}

void ExtensionsToolbarViewModelBrowserTest::SetUpOnMainThread() {
  ExtensionBrowserTest::SetUpOnMainThread();
  host_resolver()->AddRule("*", "127.0.0.1");
  ASSERT_TRUE(embedded_test_server()->Start());

  cooldown_reset_.emplace(
      extensions::HostAccessRequestsHelper::SetCooldownForTesting(
          base::TimeDelta()));

  toolbar_delegate_ = std::make_unique<TestExtensionsToolbarDelegate>(
      browser_window_interface());
  toolbar_model_ = std::make_unique<ExtensionsToolbarViewModel>(
      toolbar_delegate_.get(), browser_window_interface(),
      ToolbarActionsModel::Get(profile()));

  toolbar_model_->AddObserver(&mock_observer());
}

void ExtensionsToolbarViewModelBrowserTest::TearDownOnMainThread() {
  if (toolbar_model_) {
    toolbar_model_->RemoveObserver(&mock_observer());
  }

  toolbar_model_.reset();
  toolbar_delegate_.reset();
  ExtensionBrowserTest::TearDownOnMainThread();
}

// Tests that the view model is correctly populated when initialized.
IN_PROC_BROWSER_TEST_F(ExtensionsToolbarViewModelBrowserTest,
                       PopulateActionModels) {
  // Add extensions before creating the model we want to test.
  auto extension1 = AddExtension("Alpha");
  auto extension2 = AddExtension("Beta");
  auto extension3 = AddExtension("Gamma");

  // Create a new model. The one in SetUpOnMainThread was created when no
  // extensions existed. We want to test the constructor's population logic.
  auto delegate = std::make_unique<TestExtensionsToolbarDelegate>(
      browser_window_interface());
  auto model = std::make_unique<ExtensionsToolbarViewModel>(
      delegate.get(), browser_window_interface(),
      ToolbarActionsModel::Get(profile()));

  // Verify that action models were added and that sorted in alphabetical order.
  std::vector<std::string> expected = {extension1->id(), extension2->id(),
                                       extension3->id()};
  std::sort(expected.begin(), expected.end());
  EXPECT_THAT(model->GetAllActionIds(), ElementsAreArray(expected));
}

// Tests that an action model is created in the view model when its
// corresponding extension is installed.
IN_PROC_BROWSER_TEST_F(ExtensionsToolbarViewModelBrowserTest,
                       OnToolbarActionAdded) {
  EXPECT_CALL(mock_observer(), OnActionAdded(_));

  // Add an extension.
  auto extension = AddExtension("Alpha");

  // Verify the View Model automatically updated its state to include it.
  EXPECT_TRUE(toolbar_model()->GetActionForId(extension->id()));
}

// Tests that the action model is removed from the view model when the
// corresponding extension is uninstalled.
IN_PROC_BROWSER_TEST_F(ExtensionsToolbarViewModelBrowserTest,
                       OnToolbarActionRemoved) {
  // Add an extension.
  auto extension = AddExtension("Alpha");
  ASSERT_TRUE(toolbar_model()->GetActionForId(extension->id()));

  // Uninstall the extension.
  EXPECT_CALL(mock_observer(), OnActionRemoved(extension->id()));
  extension_registrar()->RemoveExtension(
      extension->id(), extensions::UnloadedExtensionReason::UNINSTALL);

  // Verify the View Model updated its state to remove it.
  EXPECT_FALSE(toolbar_model()->GetActionForId(extension->id()));
  EXPECT_FALSE(toolbar_model()->HasAnyExtensions());
}

IN_PROC_BROWSER_TEST_F(ExtensionsToolbarViewModelBrowserTest,
                       OnToolbarPinnedActionsChanged) {
  auto extension1 = AddExtension("Alpha");
  auto extension2 = AddExtension("Beta");
  auto extension3 = AddExtension("Gamma");

  // No pinned action yet.
  EXPECT_THAT(toolbar_model()->GetPinnedActionIds(), ElementsAre());

  // This updates the ToolbarActionsModel, which in turn notifies our ViewModel.
  EXPECT_CALL(mock_observer(), OnPinnedActionsChanged());
  ToolbarActionsModel::Get(profile())->SetActionVisibility(extension1->id(),
                                                           true);
  EXPECT_THAT(toolbar_model()->GetPinnedActionIds(),
              ElementsAre(extension1->id()));

  // Pin another action and confirm the order.
  EXPECT_CALL(mock_observer(), OnPinnedActionsChanged());
  ToolbarActionsModel::Get(profile())->SetActionVisibility(extension2->id(),
                                                           true);
  EXPECT_THAT(toolbar_model()->GetPinnedActionIds(),
              ElementsAre(extension1->id(), extension2->id()));

  // Pin another action and confirm the order.
  EXPECT_CALL(mock_observer(), OnPinnedActionsChanged());
  ToolbarActionsModel::Get(profile())->SetActionVisibility(extension3->id(),
                                                           true);
  EXPECT_THAT(
      toolbar_model()->GetPinnedActionIds(),
      ElementsAre(extension1->id(), extension2->id(), extension3->id()));
}

IN_PROC_BROWSER_TEST_F(ExtensionsToolbarViewModelBrowserTest,
                       OnToolbarPinnedActionMoved) {
  // Set up 3 pinned extensions.
  auto extension1 = AddExtension("Alpha");
  auto extension2 = AddExtension("Beta");
  auto extension3 = AddExtension("Gamma");
  ToolbarActionsModel::Get(profile())->SetActionVisibility(extension1->id(),
                                                           true);
  ToolbarActionsModel::Get(profile())->SetActionVisibility(extension2->id(),
                                                           true);
  ToolbarActionsModel::Get(profile())->SetActionVisibility(extension3->id(),
                                                           true);
  EXPECT_THAT(
      toolbar_model()->GetPinnedActionIds(),
      ElementsAre(extension1->id(), extension2->id(), extension3->id()));

  // Move extension 1 to the second position.
  EXPECT_CALL(mock_observer(), OnPinnedActionsChanged());
  toolbar_model()->MovePinnedAction(extension1->id(), 1);

  // Confirm that the action was moved.
  EXPECT_THAT(
      toolbar_model()->GetPinnedActionIds(),
      ElementsAre(extension2->id(), extension1->id(), extension3->id()));
}

// Tests that the observer is notified when navigation happens.
IN_PROC_BROWSER_TEST_F(ExtensionsToolbarViewModelBrowserTest,
                       ObserverCalledOnNavigation) {
  EXPECT_CALL(mock_observer(), OnActiveWebContentsChanged(_, _))
      .Times(testing::AtLeast(1));

  NavigateTo("example.com");
}

// Tests that the observer is notified when the active tab changes.
IN_PROC_BROWSER_TEST_F(ExtensionsToolbarViewModelBrowserTest,
                       ObserverCalledOnActiveTabChanged) {
  EXPECT_CALL(mock_observer(), OnActiveWebContentsChanged(_, _))
      .Times(testing::AtLeast(1));

  TabListInterface* tab_list =
      TabListInterface::From(browser_window_interface());
  toolbar_model()->OnActiveTabChanged(*tab_list, tab_list->GetActiveTab());
}

// Tests that GetRequestAccessButtonParams returns empty when there are no
// extensions requesting access.
IN_PROC_BROWSER_TEST_F(ExtensionsToolbarViewModelBrowserTest,
                       GetRequestAccessButtonParams_NoRequests) {
  NavigateTo("example.com");
  auto params =
      toolbar_model()->GetRequestAccessButtonParams(GetActiveWebContents());
  EXPECT_TRUE(params.extension_ids.empty());
  EXPECT_TRUE(params.tooltip_text.empty());
  EXPECT_TRUE(params.origin.opaque());
}

IN_PROC_BROWSER_TEST_F(ExtensionsToolbarViewModelBrowserTest,
                       GetRequestAccessButtonParams_AddAndRemoveRequests) {
  NavigateTo("example.com");
  auto* web_contents = GetActiveWebContents();
  int tab_id = extensions::ExtensionTabUtil::GetTabId(web_contents);
  extensions::PermissionsManager* permissions_manager =
      extensions::PermissionsManager::Get(profile());

  // Add one request
  const std::string extension_a_id =
      crx_file::id_util::GenerateId("Extension A");
  extensions::ExtensionPrefs::Get(profile())->SetWithholdingPermissions(
      extension_a_id, true);
  auto extension_a = AddExtension("Extension A", {}, {"*://example.com/*"});
  permissions_manager->AddHostAccessRequest(web_contents, tab_id, *extension_a);
  auto params = toolbar_model()->GetRequestAccessButtonParams(web_contents);
  EXPECT_THAT(params.extension_ids, testing::ElementsAre(extension_a->id()));
  EXPECT_NE(params.tooltip_text.find(u"Extension A"), std::u16string::npos);
  EXPECT_NE(params.tooltip_text.find(u"example.com"), std::u16string::npos);
  EXPECT_EQ(params.origin,
            web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin());

  // Add a second request
  const std::string extension_b_id =
      crx_file::id_util::GenerateId("Extension B");
  extensions::ExtensionPrefs::Get(profile())->SetWithholdingPermissions(
      extension_b_id, true);
  auto extension_b = AddExtension("Extension B", {}, {"*://example.com/*"});
  permissions_manager->AddHostAccessRequest(web_contents, tab_id, *extension_b);
  params = toolbar_model()->GetRequestAccessButtonParams(web_contents);
  EXPECT_THAT(params.extension_ids, testing::UnorderedElementsAre(
                                        extension_a->id(), extension_b->id()));
  EXPECT_NE(params.tooltip_text.find(u"Extension A"), std::u16string::npos);
  EXPECT_NE(params.tooltip_text.find(u"Extension B"), std::u16string::npos);
  EXPECT_EQ(params.origin,
            web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin());

  // Remove the request for extension A
  permissions_manager->RemoveHostAccessRequest(tab_id, extension_a->id());
  params = toolbar_model()->GetRequestAccessButtonParams(web_contents);
  EXPECT_THAT(params.extension_ids, testing::ElementsAre(extension_b->id()));
  EXPECT_EQ(params.tooltip_text.find(u"Extension A"), std::u16string::npos);
  EXPECT_NE(params.tooltip_text.find(u"Extension B"), std::u16string::npos);
  EXPECT_EQ(params.origin,
            web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin());

  // Remove the second request to return to the initial state
  permissions_manager->RemoveHostAccessRequest(tab_id, extension_b->id());
  params = toolbar_model()->GetRequestAccessButtonParams(web_contents);
  EXPECT_TRUE(params.extension_ids.empty());
  EXPECT_TRUE(params.tooltip_text.empty());
  EXPECT_TRUE(params.origin.opaque());
}

// Tests that GetRequestAccessButtonParams returns empty when an extension has
// host permissions but is not actively requesting access.
IN_PROC_BROWSER_TEST_F(
    ExtensionsToolbarViewModelBrowserTest,
    GetRequestAccessButtonParams_ExtensionNotActivelyRequestingAccess) {
  AddExtension("Test Extension", {}, {"*://example.com/*"});

  NavigateTo("example.com");
  auto params =
      toolbar_model()->GetRequestAccessButtonParams(GetActiveWebContents());
  EXPECT_TRUE(params.extension_ids.empty());
  EXPECT_TRUE(params.tooltip_text.empty());
  EXPECT_TRUE(params.origin.opaque());
}

// Tests that GrantSiteAccess succeeds when the expected origin matches the
// current web contents origin.
IN_PROC_BROWSER_TEST_F(ExtensionsToolbarViewModelBrowserTest,
                       GrantSiteAccess_SucceedsIfOriginMatches) {
  auto extension = AddExtension("Test Extension", {}, {"*://example.com/*"},
                                /*withhold_permissions=*/true);

  NavigateTo("example.com");
  auto* web_contents = GetActiveWebContents();
  auto origin = web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin();

  auto* permissions_manager = extensions::PermissionsManager::Get(profile());
  EXPECT_EQ(permissions_manager->GetUserSiteAccess(
                *extension, web_contents->GetLastCommittedURL()),
            extensions::PermissionsManager::UserSiteAccess::kOnClick);

  toolbar_model()->GrantSiteAccess(web_contents, {extension->id()}, origin);

  EXPECT_EQ(permissions_manager->GetUserSiteAccess(
                *extension, web_contents->GetLastCommittedURL()),
            extensions::PermissionsManager::UserSiteAccess::kOnSite);
}

// Tests that GrantSiteAccess fails to grant site access if the expected origin
// does not match the current web contents origin.
IN_PROC_BROWSER_TEST_F(ExtensionsToolbarViewModelBrowserTest,
                       GrantSiteAccess_FailsIfOriginChanges) {
  auto extension = AddExtension("Test Extension", {}, {"*://example.com/*"},
                                /*withhold_permissions=*/true);

  NavigateTo("example.com");
  auto* web_contents = GetActiveWebContents();
  auto origin_a = web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin();

  auto* permissions_manager = extensions::PermissionsManager::Get(profile());
  EXPECT_EQ(permissions_manager->GetUserSiteAccess(
                *extension, web_contents->GetLastCommittedURL()),
            extensions::PermissionsManager::UserSiteAccess::kOnClick);

  // Navigate to a different site before the action is executed.
  NavigateTo("other.com");

  // Attempt to grant site access using the origin of the previous site.
  toolbar_model()->GrantSiteAccess(web_contents, {extension->id()}, origin_a);

  // Site access should NOT be granted for either the previous site or the new
  // site.
  EXPECT_EQ(permissions_manager->GetUserSiteAccess(*extension,
                                                   GURL("http://example.com/")),
            extensions::PermissionsManager::UserSiteAccess::kOnClick);
  EXPECT_EQ(permissions_manager->GetUserSiteAccess(*extension,
                                                   GURL("http://other.com/")),
            extensions::PermissionsManager::UserSiteAccess::kOnClick);
}

// Tests that a pinned action is draggable.
IN_PROC_BROWSER_TEST_F(ExtensionsToolbarViewModelBrowserTest,
                       IsDraggable_Basic) {
  auto extension = AddExtension("Alpha");
  const std::string& id = extension->id();

  // By default, the extension is not pinned, so it should not be draggable.
  EXPECT_FALSE(toolbar_model()->IsActionDraggable(id));

  // Pin the extension.
  ToolbarActionsModel::Get(profile())->SetActionVisibility(id, true);
  EXPECT_TRUE(toolbar_model()->IsActionDraggable(id));

  // Unpin the extension.
  ToolbarActionsModel::Get(profile())->SetActionVisibility(id, false);
  EXPECT_FALSE(toolbar_model()->IsActionDraggable(id));
}

// Tests that actions are never draggable in an Incognito window, even if
// pinned.
IN_PROC_BROWSER_TEST_F(ExtensionsToolbarViewModelBrowserTest,
                       IsDraggable_Incognito) {
  auto extension = AddExtension("Alpha");
  const std::string& id = extension->id();

  // Pin the extension in the main profile.
  ToolbarActionsModel::Get(profile())->SetActionVisibility(id, true);
  // Verify it is draggable in the regular profile.
  EXPECT_TRUE(toolbar_model()->IsActionDraggable(id));

  // Create an Incognito browser.
  BrowserWindowInterface* incognito_window = CreateIncognitoBrowserWindow();

  // Create a view model specific to the Incognito browser.
  auto incognito_delegate =
      std::make_unique<TestExtensionsToolbarDelegate>(incognito_window);
  auto incognito_model = std::make_unique<ExtensionsToolbarViewModel>(
      incognito_delegate.get(), incognito_window,
      ToolbarActionsModel::Get(incognito_window->GetProfile()));

  // Verify the extension is NOT draggable in the Incognito model.
  EXPECT_FALSE(incognito_model->IsActionDraggable(id));
}

// Tests that force-pinned extensions (e.g. by enterprise policy) are NOT
// draggable.
IN_PROC_BROWSER_TEST_F(ExtensionsToolbarViewModelBrowserTest,
                       IsDraggable_ForcePinned) {
  auto extension = AddExtension("Alpha");
  const std::string& id = extension->id();

  // Force-pin the extension via the ExtensionManagement preference.
  base::DictValue management;
  management.Set(id, base::DictValue().Set("toolbar_pin", "force_pinned"));
  profile()->GetPrefs()->SetDict(extensions::pref_names::kExtensionManagement,
                                 std::move(management));

  // Verify the action is not draggable.
  EXPECT_FALSE(toolbar_model()->IsActionDraggable(id));
}

// Tests that OnWebContentsReplaced updates the observed WebContents and
// notifies observers.
IN_PROC_BROWSER_TEST_F(ExtensionsToolbarViewModelBrowserTest,
                       OnWebContentsReplaced_NotifiesObservers) {
  MockExtensionsToolbarObserver observer;
  toolbar_model()->AddObserver(&observer);

  auto* tab_list = TabListInterface::From(browser_window_interface());
  tabs::TabInterface* active_tab = tab_list->GetActiveTab();
  content::WebContents* old_contents = active_tab->GetContents();

  // Create a new WebContents to simulate replacing the tab's WebContents.
  std::unique_ptr<content::WebContents> new_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(profile()));

  EXPECT_CALL(observer, OnActiveWebContentsChanged(false, new_contents.get()));

  toolbar_model()->OnWebContentsReplaced(*tab_list, active_tab, old_contents,
                                         new_contents.get());

  toolbar_model()->RemoveObserver(&observer);
}

// Tests that the extensions toolbar button state changes after site permissions
// updates.
IN_PROC_BROWSER_TEST_F(ExtensionsToolbarViewModelBrowserTest,
                       GetButtonState_SitePermissionsUpdates) {
  // Install an extension that requests host permissions.
  auto extension = AddExtension("Extension", {}, {"<all_urls>"});

  NavigateTo("example.com");
  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(web_contents);
  url::Origin url_origin =
      web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin();

  auto* manager = extensions::PermissionsManager::Get(profile());
  {
    // Extensions button has "all extensions blocked" state when it's a user
    // restricted site.
    extensions::PermissionsManagerWaiter manager_waiter(manager);
    manager->AddUserRestrictedSite(url_origin);
    manager_waiter.WaitForUserPermissionsSettingsChange();
    EXPECT_EQ(toolbar_model()->GetButtonState(*web_contents),
              ExtensionsToolbarViewModel::ExtensionsToolbarButtonState::
                  kAllExtensionsBlocked);
  }

  {
    // Extensions button has "any extension has access" state when it's not a
    // user restricted site and 1+ extensions have site access granted. Note
    // that by default extensions have granted access.
    extensions::PermissionsManagerWaiter manager_waiter(manager);
    manager->RemoveUserRestrictedSite(url_origin);
    manager_waiter.WaitForUserPermissionsSettingsChange();
    EXPECT_EQ(toolbar_model()->GetButtonState(*web_contents),
              ExtensionsToolbarViewModel::ExtensionsToolbarButtonState::
                  kAnyExtensionHasAccess);
  }

  {
    // Extensions button has "default" state when it's not a user restricted
    // site and no extensions have site access granted. To achieve this, we
    // withhold host permissions in the only extension installed.
    extensions::PermissionsManagerWaiter manager_waiter(manager);
    extensions::ScriptingPermissionsModifier(profile(), extension)
        .SetWithholdHostPermissions(true);
    manager_waiter.WaitForExtensionPermissionsUpdate();
    EXPECT_EQ(
        toolbar_model()->GetButtonState(*web_contents),
        ExtensionsToolbarViewModel::ExtensionsToolbarButtonState::kDefault);
  }
}

// Tests that the extensions toolbar button state takes into account chrome
// restricted sites.
IN_PROC_BROWSER_TEST_F(ExtensionsToolbarViewModelBrowserTest,
                       GetButtonState_ChromeRestrictedSite) {
  AddExtension("Extension", {}, {"<all_urls>"});

  const GURL restricted_url("chrome://extensions");
  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(web_contents);
  ASSERT_TRUE(content::NavigateToURL(web_contents, restricted_url));

  // Extensions button has "all extensions blocked" state for chrome
  // restricted sites.
  EXPECT_EQ(toolbar_model()->GetButtonState(*web_contents),
            ExtensionsToolbarViewModel::ExtensionsToolbarButtonState::
                kAllExtensionsBlocked);
}

IN_PROC_BROWSER_TEST_F(ExtensionsToolbarViewModelBrowserTest,
                       GetEligibleExtensionForManageSiteAccessIPH_SiteStates) {
  scoped_refptr<const extensions::Extension> extension =
      extensions::ExtensionBuilder("Eligible Extension")
          .SetManifestVersion(3)
          .SetAction(extensions::ActionInfo::Type::kAction)
          .AddHostPermission("http://example.com/*")
          .SetLocation(extensions::mojom::ManifestLocation::kInternal)
          .AddFlags(extensions::Extension::FROM_WEBSTORE |
                    extensions::Extension::WITHHOLD_PERMISSIONS)
          .Build();
  extension_registrar()->OnExtensionInstalled(
      extension.get(), syncer::StringOrdinal::CreateInitialOrdinal(),
      extensions::kInstallFlagInstallImmediately);

  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(web_contents);

  // Eligible on a matching site with withheld host permissions.
  NavigateTo("example.com");
  EXPECT_EQ(toolbar_model()->GetEligibleExtensionForManageSiteAccessIPH(
                *web_contents),
            extension.get());

  // Ineligible on a non-matching site.
  NavigateTo("other.com");
  EXPECT_EQ(toolbar_model()->GetEligibleExtensionForManageSiteAccessIPH(
                *web_contents),
            nullptr);

  // Ineligible on a restricted URL.
  ASSERT_TRUE(
      content::NavigateToURL(web_contents, GURL("chrome://extensions")));
  EXPECT_EQ(toolbar_model()->GetEligibleExtensionForManageSiteAccessIPH(
                *web_contents),
            nullptr);

  // Navigate back to the matching site.
  NavigateTo("example.com");
  EXPECT_EQ(toolbar_model()->GetEligibleExtensionForManageSiteAccessIPH(
                *web_contents),
            extension.get());

  // Ineligible once the user grants site access.
  auto* permissions_manager = extensions::PermissionsManager::Get(profile());
  {
    extensions::PermissionsManagerWaiter waiter(permissions_manager);
    extensions::ScriptingPermissionsModifier(profile(), extension)
        .GrantHostPermission(web_contents->GetLastCommittedURL());
    waiter.WaitForExtensionPermissionsUpdate();
  }
  EXPECT_EQ(toolbar_model()->GetEligibleExtensionForManageSiteAccessIPH(
                *web_contents),
            nullptr);

  // Eligible again if access is revoked back to withheld.
  {
    extensions::PermissionsManagerWaiter waiter(permissions_manager);
    extensions::ScriptingPermissionsModifier(profile(), extension)
        .RemoveGrantedHostPermission(web_contents->GetLastCommittedURL());
    waiter.WaitForExtensionPermissionsUpdate();
  }
  EXPECT_EQ(toolbar_model()->GetEligibleExtensionForManageSiteAccessIPH(
                *web_contents),
            extension.get());

  // Ineligible when the user blocks all extensions on the site.
  const url::Origin origin =
      web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin();
  {
    extensions::PermissionsManagerWaiter waiter(permissions_manager);
    permissions_manager->AddUserRestrictedSite(origin);
    waiter.WaitForUserPermissionsSettingsChange();
  }
  EXPECT_EQ(toolbar_model()->GetEligibleExtensionForManageSiteAccessIPH(
                *web_contents),
            nullptr);
}

IN_PROC_BROWSER_TEST_F(
    ExtensionsToolbarViewModelBrowserTest,
    GetEligibleExtensionForManageSiteAccessIPH_InstallCriteria) {
  auto install_extension =
      [this](const std::string& name, int creation_flags,
             extensions::mojom::ManifestLocation location =
                 extensions::mojom::ManifestLocation::kInternal) {
        scoped_refptr<const extensions::Extension> extension =
            extensions::ExtensionBuilder(name)
                .SetManifestVersion(3)
                .SetAction(extensions::ActionInfo::Type::kAction)
                .AddHostPermission("http://example.com/*")
                .SetLocation(location)
                .AddFlags(creation_flags)
                .Build();
        extension_registrar()->OnExtensionInstalled(
            extension.get(), syncer::StringOrdinal::CreateInitialOrdinal(),
            extensions::kInstallFlagInstallImmediately);
        return extension;
      };

  // Off-store extension (not from Chrome Web Store).
  install_extension("Offstore Extension",
                    extensions::Extension::WITHHOLD_PERMISSIONS);
  // Default-installed CWS extension.
  install_extension("Default Extension",
                    extensions::Extension::FROM_WEBSTORE |
                        extensions::Extension::WAS_INSTALLED_BY_DEFAULT |
                        extensions::Extension::WITHHOLD_PERMISSIONS);
  // External (non-internal) CWS extension with withheld permissions.
  install_extension("External Pref Extension",
                    extensions::Extension::FROM_WEBSTORE |
                        extensions::Extension::WITHHOLD_PERMISSIONS,
                    extensions::mojom::ManifestLocation::kExternalPref);
  // Policy-installed CWS extension.
  install_extension(
      "Policy Extension", extensions::Extension::FROM_WEBSTORE,
      extensions::mojom::ManifestLocation::kExternalPolicyDownload);
  // Granted at install, then manually withheld later.
  scoped_refptr<const extensions::Extension> manually_withheld =
      install_extension("Manually Withheld Extension",
                        extensions::Extension::FROM_WEBSTORE);
  {
    extensions::PermissionsManagerWaiter waiter(
        extensions::PermissionsManager::Get(profile()));
    extensions::ScriptingPermissionsModifier(profile(), manually_withheld)
        .SetWithholdHostPermissions(true);
    waiter.WaitForExtensionPermissionsUpdate();
  }
  // Eligible at install, but installed more than 48 hours ago.
  scoped_refptr<const extensions::Extension> expired_extension =
      install_extension("Expired Extension",
                        extensions::Extension::FROM_WEBSTORE |
                            extensions::Extension::WITHHOLD_PERMISSIONS);
  extensions::ExtensionPrefs::Get(profile())->UpdateExtensionPref(
      expired_extension->id(), extensions::kPrefFirstInstallTime,
      base::TimeToValue(base::Time::Now() - base::Hours(49)));

  NavigateTo("example.com");
  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(web_contents);
  EXPECT_EQ(toolbar_model()->GetEligibleExtensionForManageSiteAccessIPH(
                *web_contents),
            nullptr);

  // Installing an eligible extension within the 48h window makes it eligible,
  // and when multiple are eligible, the most recently installed one is picked.
  scoped_refptr<const extensions::Extension> older_eligible =
      install_extension("Older Eligible Extension",
                        extensions::Extension::FROM_WEBSTORE |
                            extensions::Extension::WITHHOLD_PERMISSIONS);
  extensions::ExtensionPrefs::Get(profile())->UpdateExtensionPref(
      older_eligible->id(), extensions::kPrefFirstInstallTime,
      base::TimeToValue(base::Time::Now() - base::Hours(10)));

  scoped_refptr<const extensions::Extension> newer_eligible =
      install_extension("Newer Eligible Extension",
                        extensions::Extension::FROM_WEBSTORE |
                            extensions::Extension::WITHHOLD_PERMISSIONS);
  extensions::ExtensionPrefs::Get(profile())->UpdateExtensionPref(
      newer_eligible->id(), extensions::kPrefFirstInstallTime,
      base::TimeToValue(base::Time::Now() - base::Hours(1)));

  EXPECT_EQ(toolbar_model()->GetEligibleExtensionForManageSiteAccessIPH(
                *web_contents),
            newer_eligible.get());
}
