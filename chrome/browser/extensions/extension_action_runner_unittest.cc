// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/extension_action_runner.h"

#include <stddef.h>

#include <map>
#include <memory>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "chrome/browser/extensions/api/extension_action/extension_action_api.h"
#include "chrome/browser/extensions/extension_action_dispatcher.h"
#include "chrome/browser/extensions/tab_helper.h"
#include "chrome/browser/ui/extensions/reload_page_dialog_controller.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "components/crx_file/id_util.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/session_id.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/web_contents_tester.h"
#include "extensions/browser/extension_action.h"
#include "extensions/browser/extension_action_manager.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/permissions/active_tab_permission_granter.h"
#include "extensions/browser/permissions/permissions_updater.h"
#include "extensions/browser/permissions/scripting_permissions_modifier.h"
#include "extensions/browser/script_injection_tracker.h"
#include "extensions/buildflags/buildflags.h"
#include "extensions/common/api/extension_action/action_info.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_builder.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/extension_id.h"
#include "extensions/common/manifest.h"
#include "extensions/common/mojom/injection_type.mojom-shared.h"
#include "extensions/common/mojom/run_location.mojom-shared.h"
#include "extensions/common/user_script.h"
#include "extensions/test/permissions_manager_waiter.h"

static_assert(BUILDFLAG(ENABLE_EXTENSIONS_CORE));

namespace extensions {

namespace {

const char kAllHostsPermission[] = "*://*/*";

class CountingExtensionActionDispatcherObserver
    : public ExtensionActionDispatcher::Observer {
 public:
  explicit CountingExtensionActionDispatcherObserver(
      ExtensionActionDispatcher* dispatcher) {
    observation_.Observe(dispatcher);
  }

  int update_count() const { return update_count_; }

  // ExtensionActionDispatcher::Observer:
  void OnExtensionActionUpdated(
      ExtensionAction* extension_action,
      content::WebContents* web_contents,
      content::BrowserContext* browser_context) override {
    ++update_count_;
  }

 private:
  int update_count_ = 0;
  base::ScopedObservation<ExtensionActionDispatcher,
                          ExtensionActionDispatcher::Observer>
      observation_{this};
};

}  // namespace

// Unittests for the ExtensionActionRunner mostly test the internal logic
// of the runner itself (when to allow/deny extension script injection).
// Testing real injection is allowed/denied as expected (i.e., that the
// ExtensionActionRunner correctly interfaces in the system) is done in the
// ExtensionActionRunnerBrowserTests.
class ExtensionActionRunnerUnitTest : public ChromeRenderViewHostTestHarness {
 public:
  ExtensionActionRunnerUnitTest(const ExtensionActionRunnerUnitTest&) = delete;
  ExtensionActionRunnerUnitTest& operator=(
      const ExtensionActionRunnerUnitTest&) = delete;

 protected:
  ExtensionActionRunnerUnitTest();
  ~ExtensionActionRunnerUnitTest() override;

  // Creates an extension with all hosts permission and adds it to the registry.
  const Extension* AddExtension();

  // Reloads |extension_| by removing it from the registry and recreating it.
  const Extension* ReloadExtension();

  // Returns true if the |extension| requires user consent before injecting
  // a script.
  bool RequiresUserConsent(const Extension* extension) const;

  // Request an injection for the given `extension` at idle.
  void RequestInjection(const Extension* extension);
  void RequestInjection(const Extension* extension,
                        mojom::RunLocation run_location);

  // Returns the number of times a given extension has had a script execute.
  size_t GetExecutionCountForExtension(const ExtensionId& extension_id) const;

  ExtensionActionRunner* runner() const { return extension_action_runner_; }

 private:
  // Returns a closure to use as a script execution for a given extension.
  ExtensionActionRunner::ScriptInjectionCallback
  GetExecutionCallbackForExtension(const ExtensionId& extension_id);

  // Increment the number of executions for the given |extension_id|.
  void IncrementExecutionCount(const ExtensionId& extension_id, bool granted);

  void SetUp() override;

  void TearDown() override;

  // The associated ExtensionActionRunner.
  raw_ptr<ExtensionActionRunner> extension_action_runner_ = nullptr;

  // The map of observed executions, keyed by extension id.
  std::map<ExtensionId, int> extension_executions_;

  scoped_refptr<const Extension> extension_;
};

ExtensionActionRunnerUnitTest::ExtensionActionRunnerUnitTest() = default;
ExtensionActionRunnerUnitTest::~ExtensionActionRunnerUnitTest() = default;

const Extension* ExtensionActionRunnerUnitTest::AddExtension() {
  const ExtensionId kId = crx_file::id_util::GenerateId("all_hosts_extension");
  extension_ =
      ExtensionBuilder()
          .SetManifest(base::DictValue()
                           .Set("name", "all_hosts_extension")
                           .Set("description", "an extension")
                           .Set("manifest_version", 2)
                           .Set("version", "1.0.0")
                           .Set("permissions",
                                base::ListValue().Append(kAllHostsPermission)))
          .SetLocation(mojom::ManifestLocation::kInternal)
          .SetID(kId)
          .Build();

  ExtensionRegistry::Get(profile())->AddEnabled(extension_);
  PermissionsUpdater(profile()).InitializePermissions(extension_.get());

  ScriptingPermissionsModifier(profile(), extension_.get())
      .SetWithholdHostPermissions(true);
  return extension_.get();
}

const Extension* ExtensionActionRunnerUnitTest::ReloadExtension() {
  ExtensionRegistry::Get(profile())->RemoveEnabled(extension_->id());
  return AddExtension();
}

bool ExtensionActionRunnerUnitTest::RequiresUserConsent(
    const Extension* extension) const {
  PermissionsData::PageAccess access_type =
      runner()->RequiresUserConsentForScriptInjectionForTesting(
          extension, mojom::InjectionType::kProgrammaticScript);
  // We should never downright refuse access in these tests.
  DCHECK_NE(PermissionsData::PageAccess::kDenied, access_type);
  return access_type == PermissionsData::PageAccess::kWithheld;
}

void ExtensionActionRunnerUnitTest::RequestInjection(
    const Extension* extension) {
  RequestInjection(extension, mojom::RunLocation::kDocumentIdle);
}

void ExtensionActionRunnerUnitTest::RequestInjection(
    const Extension* extension,
    mojom::RunLocation run_location) {
  runner()->RequestScriptInjectionForTesting(
      extension, run_location,
      GetExecutionCallbackForExtension(extension->id()));
}

size_t ExtensionActionRunnerUnitTest::GetExecutionCountForExtension(
    const ExtensionId& extension_id) const {
  auto iter = extension_executions_.find(extension_id);
  if (iter != extension_executions_.end()) {
    return iter->second;
  }
  return 0u;
}

ExtensionActionRunner::ScriptInjectionCallback
ExtensionActionRunnerUnitTest::GetExecutionCallbackForExtension(
    const ExtensionId& extension_id) {
  // We use base unretained here, but if this ever gets executed outside of
  // this test's lifetime, we have a major problem anyway.
  return base::BindOnce(&ExtensionActionRunnerUnitTest::IncrementExecutionCount,
                        base::Unretained(this), extension_id);
}

void ExtensionActionRunnerUnitTest::IncrementExecutionCount(
    const ExtensionId& extension_id,
    bool granted) {
  if (!granted) {
    return;
  }
  ++extension_executions_[extension_id];
}

void ExtensionActionRunnerUnitTest::SetUp() {
  ChromeRenderViewHostTestHarness::SetUp();

  TabHelper::CreateForWebContents(web_contents());
  TabHelper* tab_helper = TabHelper::FromWebContents(web_contents());
  // These should never be null.
  DCHECK(tab_helper);
  extension_action_runner_ = tab_helper->extension_action_runner();
  DCHECK(extension_action_runner_);
}

void ExtensionActionRunnerUnitTest::TearDown() {
  extension_action_runner_ = nullptr;
  ChromeRenderViewHostTestHarness::TearDown();
}

// TODO(crbug.com/40883928): Split the test by need for refresh or not to
// confirm the blocked actions are running as expected. Tests that when an
// extension is granted permissions (independent of page reload) the extension
// is allowed to run.
TEST_F(ExtensionActionRunnerUnitTest, GrantTabPermissions) {
  ActiveTabPermissionGranter* active_tab_permission_granter =
      ActiveTabPermissionGranter::FromWebContents(web_contents());
  ASSERT_TRUE(active_tab_permission_granter);

  const Extension* extension = AddExtension();
  EXPECT_EQ(0u, GetExecutionCountForExtension(extension->id()));
  NavigateAndCommit(GURL("https://www.google.com"));
  RequestInjection(extension);
  EXPECT_TRUE(RequiresUserConsent(extension));
  EXPECT_TRUE(runner()->WantsToRun(extension));

  runner()->GrantTabPermissions({extension}, base::DoNothing());
  task_environment()->RunUntilIdle();

  EXPECT_EQ(1u, GetExecutionCountForExtension(extension->id()));
  EXPECT_FALSE(RequiresUserConsent(extension));
  EXPECT_FALSE(runner()->WantsToRun(extension));
}

// Test that extensions with all_hosts require permission to execute, and, once
// that permission is granted, do execute.
TEST_F(ExtensionActionRunnerUnitTest, RequestPermissionAndExecute) {
  const Extension* extension = AddExtension();
  ASSERT_TRUE(extension);

  NavigateAndCommit(GURL("https://www.google.com"));

  // Ensure that there aren't any executions pending.
  ASSERT_EQ(0u, GetExecutionCountForExtension(extension->id()));
  ASSERT_FALSE(runner()->WantsToRun(extension));

  // Since the extension requests all_hosts, we should require user consent.
  EXPECT_TRUE(RequiresUserConsent(extension));

  // Request an injection. The extension should want to run, but should not have
  // executed.
  RequestInjection(extension);
  EXPECT_TRUE(runner()->WantsToRun(extension));
  EXPECT_EQ(0u, GetExecutionCountForExtension(extension->id()));

  // Click to accept the extension executing.
  {
    PermissionsManagerWaiter waiter(PermissionsManager::Get(profile()));
    runner()->RunForTesting(extension);
    waiter.WaitForActiveTabPermissionGranted(extension->id());
  }

  // The extension should execute, and the extension shouldn't want to run.
  EXPECT_EQ(1u, GetExecutionCountForExtension(extension->id()));
  EXPECT_FALSE(runner()->WantsToRun(extension));

  // Since we already executed on the given page, we shouldn't need permission
  // for a second time.
  EXPECT_FALSE(RequiresUserConsent(extension));

  // Reloading and same-origin navigations shouldn't clear those permissions,
  // and we shouldn't require user consent again.
  content::NavigationSimulator::Reload(web_contents());
  EXPECT_FALSE(RequiresUserConsent(extension));
  NavigateAndCommit(GURL("https://www.google.com/foo"));
  EXPECT_FALSE(RequiresUserConsent(extension));
  NavigateAndCommit(GURL("https://www.google.com/bar"));
  EXPECT_FALSE(RequiresUserConsent(extension));

  // Cross-origin navigations should clear permissions.
  NavigateAndCommit(GURL("https://otherdomain.google.com"));
  EXPECT_TRUE(RequiresUserConsent(extension));

  // Grant access.
  RequestInjection(extension);
  {
    PermissionsManagerWaiter waiter(PermissionsManager::Get(profile()));
    runner()->RunForTesting(extension);
    waiter.WaitForActiveTabPermissionGranted(extension->id());
  }
  EXPECT_EQ(2u, GetExecutionCountForExtension(extension->id()));
  EXPECT_FALSE(runner()->WantsToRun(extension));

  // Navigating to another site should also clear the permissions.
  NavigateAndCommit(GURL("https://www.foo.com"));
  EXPECT_TRUE(RequiresUserConsent(extension));
}

// Test that injections that are not executed by the time the user navigates are
// ignored and never execute.
TEST_F(ExtensionActionRunnerUnitTest, PendingInjectionsRemovedAtNavigation) {
  const Extension* extension = AddExtension();
  ASSERT_TRUE(extension);

  NavigateAndCommit(GURL("https://www.google.com"));

  ASSERT_EQ(0u, GetExecutionCountForExtension(extension->id()));

  // Request an injection. The extension should want to run, but not execute.
  RequestInjection(extension);
  EXPECT_TRUE(runner()->WantsToRun(extension));
  EXPECT_EQ(0u, GetExecutionCountForExtension(extension->id()));

  // Reload. This should remove the pending injection, and we should not
  // execute anything.
  content::NavigationSimulator::Reload(web_contents());
  EXPECT_FALSE(runner()->WantsToRun(extension));
  EXPECT_EQ(0u, GetExecutionCountForExtension(extension->id()));

  // Request and accept a new injection.
  RequestInjection(extension);
  {
    PermissionsManagerWaiter waiter(PermissionsManager::Get(profile()));
    runner()->RunForTesting(extension);
    waiter.WaitForActiveTabPermissionGranted(extension->id());
  }

  // The extension should only have executed once, even though a grand total
  // of two executions were requested.
  EXPECT_EQ(1u, GetExecutionCountForExtension(extension->id()));
  EXPECT_FALSE(runner()->WantsToRun(extension));
}

// Tests that a pending (uncommitted) navigation does not affect whether the
// extension requires user consent for the currently committed page.
TEST_F(ExtensionActionRunnerUnitTest,
       PendingNavigationDoesNotAffectUserConsent) {
  const Extension* extension = AddExtension();
  ASSERT_TRUE(extension);

  const GURL withheld_url("https://www.withheld.com");
  const GURL granted_url("https://www.granted.com");

  // Grant the extension permission to always run on `granted_url`. It still
  // requires user consent on `withheld_url`.
  ScriptingPermissionsModifier(profile(), extension)
      .GrantHostPermission(granted_url);

  NavigateAndCommit(withheld_url);
  EXPECT_TRUE(RequiresUserConsent(extension));

  // Start (but don't commit) a browser-initiated navigation to `granted_url`.
  // The committed page is still `withheld_url`, so user consent should still
  // be required to inject into it.
  std::unique_ptr<content::NavigationSimulator> navigation =
      content::NavigationSimulator::CreateBrowserInitiated(granted_url,
                                                           web_contents());
  navigation->Start();
  ASSERT_EQ(granted_url, web_contents()->GetVisibleURL());
  ASSERT_EQ(withheld_url, web_contents()->GetLastCommittedURL());
  EXPECT_TRUE(RequiresUserConsent(extension));

  // The reverse: committed page is `granted_url`, with a pending navigation
  // to `withheld_url`. The extension should not require user consent.
  navigation->Commit();
  ASSERT_EQ(granted_url, web_contents()->GetLastCommittedURL());
  EXPECT_FALSE(RequiresUserConsent(extension));

  navigation = content::NavigationSimulator::CreateBrowserInitiated(
      withheld_url, web_contents());
  navigation->Start();
  ASSERT_EQ(withheld_url, web_contents()->GetVisibleURL());
  ASSERT_EQ(granted_url, web_contents()->GetLastCommittedURL());
  EXPECT_FALSE(RequiresUserConsent(extension));
}

// Test that queueing multiple pending injections, and then accepting, triggers
// them all.
TEST_F(ExtensionActionRunnerUnitTest, MultiplePendingInjection) {
  const Extension* extension = AddExtension();
  ASSERT_TRUE(extension);
  NavigateAndCommit(GURL("https://www.google.com"));

  ASSERT_EQ(0u, GetExecutionCountForExtension(extension->id()));

  const size_t kNumInjections = 3u;
  // Queue multiple pending injections.
  for (size_t i = 0u; i < kNumInjections; ++i) {
    RequestInjection(extension);
  }

  EXPECT_EQ(0u, GetExecutionCountForExtension(extension->id()));

  {
    PermissionsManagerWaiter waiter(PermissionsManager::Get(profile()));
    runner()->RunForTesting(extension);
    waiter.WaitForActiveTabPermissionGranted(extension->id());
  }

  // All pending injections should have executed.
  EXPECT_EQ(kNumInjections, GetExecutionCountForExtension(extension->id()));
  EXPECT_FALSE(runner()->WantsToRun(extension));
}

TEST_F(ExtensionActionRunnerUnitTest, ActiveScriptsUseActiveTabPermissions) {
  const Extension* extension = AddExtension();
  NavigateAndCommit(GURL("https://www.google.com"));

  // Grant the extension active tab permissions. This normally happens, e.g.,
  // if the user clicks on a browser action.
  ActiveTabPermissionGranter* active_tab_permission_granter =
      ActiveTabPermissionGranter::FromWebContents(web_contents());
  ASSERT_TRUE(active_tab_permission_granter);
  {
    PermissionsManagerWaiter waiter(PermissionsManager::Get(profile()));
    active_tab_permission_granter->GrantIfRequested(extension,
                                                    base::DoNothing());
    waiter.WaitForActiveTabPermissionGranted(extension->id());
  }

  // Since we have active tab permissions, we shouldn't need user consent
  // anymore.
  EXPECT_FALSE(RequiresUserConsent(extension));

  // Reloading and other same-origin navigations maintain the permission to
  // execute.
  content::NavigationSimulator::Reload(web_contents());
  EXPECT_FALSE(RequiresUserConsent(extension));
  NavigateAndCommit(GURL("https://www.google.com/foo"));
  EXPECT_FALSE(RequiresUserConsent(extension));
  NavigateAndCommit(GURL("https://www.google.com/bar"));
  EXPECT_FALSE(RequiresUserConsent(extension));

  // Navigating to a different origin will require user consent again.
  NavigateAndCommit(GURL("https://yahoo.com"));
  EXPECT_TRUE(RequiresUserConsent(extension));

  // Back to the original origin should also re-require consent.
  NavigateAndCommit(GURL("https://www.google.com"));
  EXPECT_TRUE(RequiresUserConsent(extension));

  RequestInjection(extension);
  EXPECT_TRUE(runner()->WantsToRun(extension));
  EXPECT_EQ(0u, GetExecutionCountForExtension(extension->id()));

  // Grant active tab.
  {
    PermissionsManagerWaiter waiter(PermissionsManager::Get(profile()));
    active_tab_permission_granter->GrantIfRequested(extension,
                                                    base::DoNothing());
    waiter.WaitForActiveTabPermissionGranted(extension->id());
  }

  // The pending injections should have run since active tab permission was
  // granted.
  EXPECT_EQ(1u, GetExecutionCountForExtension(extension->id()));
  EXPECT_FALSE(runner()->WantsToRun(extension));
}

TEST_F(ExtensionActionRunnerUnitTest, ActiveScriptsCanHaveAllUrlsPref) {
  const Extension* extension = AddExtension();
  ASSERT_TRUE(extension);

  NavigateAndCommit(GURL("https://www.google.com"));
  EXPECT_TRUE(RequiresUserConsent(extension));

  // Enable the extension on all urls.
  ScriptingPermissionsModifier permissions_modifier(profile(), extension);
  permissions_modifier.SetWithholdHostPermissions(false);

  EXPECT_FALSE(RequiresUserConsent(extension));
  // This should carry across navigations, and websites.
  NavigateAndCommit(GURL("http://www.foo.com"));
  EXPECT_FALSE(RequiresUserConsent(extension));

  // Turning off the preference should have instant effect.
  permissions_modifier.SetWithholdHostPermissions(true);
  EXPECT_TRUE(RequiresUserConsent(extension));

  // And should also persist across navigations and websites.
  NavigateAndCommit(GURL("http://www.bar.com"));
  EXPECT_TRUE(RequiresUserConsent(extension));
}

TEST_F(ExtensionActionRunnerUnitTest, TestAlwaysRun) {
  const Extension* extension = AddExtension();
  ASSERT_TRUE(extension);

  NavigateAndCommit(GURL("https://www.google.com/?gws_rd=ssl"));

  // Ensure that there aren't any executions pending.
  ASSERT_EQ(0u, GetExecutionCountForExtension(extension->id()));
  ASSERT_FALSE(runner()->WantsToRun(extension));

  // Since the extension requests all_hosts, we should require user consent.
  EXPECT_TRUE(RequiresUserConsent(extension));

  // Request an injection. The extension should want to run, but not execute.
  RequestInjection(extension);
  EXPECT_TRUE(runner()->WantsToRun(extension));
  EXPECT_EQ(0u, GetExecutionCountForExtension(extension->id()));

  // Allow the extension to always run on this origin.
  ScriptingPermissionsModifier modifier(profile(), extension);
  modifier.GrantHostPermission(web_contents()->GetLastCommittedURL());
  {
    PermissionsManagerWaiter waiter(PermissionsManager::Get(profile()));
    runner()->RunForTesting(extension);
    waiter.WaitForActiveTabPermissionGranted(extension->id());
  }

  // The extension should execute, and the extension shouldn't want to run.
  EXPECT_EQ(1u, GetExecutionCountForExtension(extension->id()));
  EXPECT_FALSE(runner()->WantsToRun(extension));

  // Since we already executed on the given page, we shouldn't need permission
  // for a second time.
  EXPECT_FALSE(RequiresUserConsent(extension));

  // Navigating to another site that hasn't been granted a persisted permission
  // should necessitate user consent.
  NavigateAndCommit(GURL("https://www.foo.com/bar"));
  EXPECT_TRUE(RequiresUserConsent(extension));

  // We shouldn't need user permission upon returning to the original origin.
  NavigateAndCommit(GURL("https://www.google.com/foo/bar"));
  EXPECT_FALSE(RequiresUserConsent(extension));

  // Reloading the extension should not clear any granted host permissions.
  extension = ReloadExtension();
  content::NavigationSimulator::Reload(web_contents());
  EXPECT_FALSE(RequiresUserConsent(extension));

  // Different host...
  NavigateAndCommit(GURL("https://www.foo.com/bar"));
  EXPECT_TRUE(RequiresUserConsent(extension));
  // Different scheme...
  NavigateAndCommit(GURL("http://www.google.com/foo/bar"));
  EXPECT_TRUE(RequiresUserConsent(extension));
  // Different subdomain...
  NavigateAndCommit(GURL("https://en.google.com/foo/bar"));
  EXPECT_TRUE(RequiresUserConsent(extension));
  // Only the "always run" origin should be allowed to run without user consent.
  NavigateAndCommit(GURL("https://www.google.com/foo/bar"));
  EXPECT_FALSE(RequiresUserConsent(extension));
}

TEST_F(ExtensionActionRunnerUnitTest, TestDifferentScriptRunLocations) {
  const Extension* extension = AddExtension();
  ASSERT_TRUE(extension);

  NavigateAndCommit(GURL("https://www.foo.com"));

  EXPECT_EQ(BLOCKED_ACTION_NONE, runner()->GetBlockedActions(extension->id()));

  RequestInjection(extension, mojom::RunLocation::kDocumentEnd);
  EXPECT_EQ(BLOCKED_ACTION_SCRIPT_OTHER,
            runner()->GetBlockedActions(extension->id()));
  RequestInjection(extension, mojom::RunLocation::kDocumentIdle);
  EXPECT_EQ(BLOCKED_ACTION_SCRIPT_OTHER,
            runner()->GetBlockedActions(extension->id()));
  RequestInjection(extension, mojom::RunLocation::kDocumentStart);
  EXPECT_EQ(BLOCKED_ACTION_SCRIPT_AT_START | BLOCKED_ACTION_SCRIPT_OTHER,
            runner()->GetBlockedActions(extension->id()));

  {
    PermissionsManagerWaiter waiter(PermissionsManager::Get(profile()));
    runner()->RunForTesting(extension);
    waiter.WaitForActiveTabPermissionGranted(extension->id());
  }
  EXPECT_EQ(BLOCKED_ACTION_NONE, runner()->GetBlockedActions(extension->id()));
}

TEST_F(ExtensionActionRunnerUnitTest, TestWebRequestBlocked) {
  const Extension* extension = AddExtension();
  ASSERT_TRUE(extension);

  NavigateAndCommit(GURL("https://www.foo.com"));

  EXPECT_EQ(BLOCKED_ACTION_NONE, runner()->GetBlockedActions(extension->id()));
  EXPECT_FALSE(runner()->WantsToRun(extension));

  runner()->OnWebRequestBlocked(extension);
  EXPECT_EQ(BLOCKED_ACTION_WEB_REQUEST,
            runner()->GetBlockedActions(extension->id()));
  EXPECT_TRUE(runner()->WantsToRun(extension));

  RequestInjection(extension);
  EXPECT_EQ(BLOCKED_ACTION_WEB_REQUEST | BLOCKED_ACTION_SCRIPT_OTHER,
            runner()->GetBlockedActions(extension->id()));
  EXPECT_TRUE(runner()->WantsToRun(extension));

  NavigateAndCommit(GURL("https://www.bar.com"));
  EXPECT_EQ(BLOCKED_ACTION_NONE, runner()->GetBlockedActions(extension->id()));
  EXPECT_FALSE(runner()->WantsToRun(extension));
}

// Tests that `ExtensionActionRunner::RequiresUserConsentForScriptInjection()`
// gates `mojom::InjectionType::kDeclarativeScript` injections (from the
// `RequestContentScript` action of the `chrome.declarativeContent` API) on the
// extension's host permissions (`PermissionsData::GetPageAccess()`), the same
// as `mojom::InjectionType::kProgrammaticScript`, rather than on its manifest
// content script matches (`PermissionsData::GetContentScriptAccess()`).
TEST_F(ExtensionActionRunnerUnitTest, DeclarativeScriptsUseHostPermissions) {
  // Add an extension with withheld all hosts permissions and no manifest
  // content scripts, then navigate to a page it has requested host permissions
  // for.
  const Extension* extension = AddExtension();
  ASSERT_TRUE(extension);
  NavigateAndCommit(GURL("https://www.google.com"));

  // Content script injections are denied since the extension has no manifest
  // content scripts matching the page.
  EXPECT_EQ(PermissionsData::PageAccess::kDenied,
            runner()->RequiresUserConsentForScriptInjectionForTesting(
                extension, mojom::InjectionType::kContentScript));

  // Declarative and programmatic script injections are withheld because they
  // use the extension's withheld host permissions.
  EXPECT_EQ(PermissionsData::PageAccess::kWithheld,
            runner()->RequiresUserConsentForScriptInjectionForTesting(
                extension, mojom::InjectionType::kDeclarativeScript));
  EXPECT_EQ(PermissionsData::PageAccess::kWithheld,
            runner()->RequiresUserConsentForScriptInjectionForTesting(
                extension, mojom::InjectionType::kProgrammaticScript));
}

// Tests that `GrantTabPermissions` with a blocked `kDocumentStart` action
// (which requires a page reload) does not grant permissions or trigger the
// reload page dialog while a newly committed page is still loading before its
// first visually non-empty paint, and does both once first paint completes.
TEST_F(ExtensionActionRunnerUnitTest,
       GrantTabPermissionsRejectedWhileLoadingBeforeFirstPaint) {
  // Auto-accepting the reload page dialog causes `ShowReloadPageBubble()` to
  // immediately call `NavigationController::Reload()`, creating a pending
  // navigation entry.
  auto accept_reload_dialog =
      ReloadPageDialogController::AcceptDialogForTesting(true);

  ActiveTabPermissionGranter* active_tab_permission_granter =
      ActiveTabPermissionGranter::FromWebContents(web_contents());
  ASSERT_TRUE(active_tab_permission_granter);

  const Extension* extension = AddExtension();
  ASSERT_TRUE(extension);

  NavigateAndCommit(GURL("https://www.google.com"));

  auto navigation = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://www.foo.com"), web_contents()->GetPrimaryMainFrame());
  navigation->SetKeepLoading(true);
  navigation->Commit();

  ASSERT_TRUE(web_contents()->IsLoading());
  ASSERT_FALSE(web_contents()->IsDocumentOnLoadCompletedInPrimaryMainFrame());
  ASSERT_FALSE(web_contents()->CompletedFirstVisuallyNonEmptyPaint());

  // Request a `kDocumentStart` injection, which requires a page reload when
  // permissions are granted.
  RequestInjection(extension, mojom::RunLocation::kDocumentStart);
  EXPECT_EQ(BLOCKED_ACTION_SCRIPT_AT_START,
            runner()->GetBlockedActions(extension->id()));
  EXPECT_TRUE(RequiresUserConsent(extension));
  EXPECT_TRUE(runner()->WantsToRun(extension));

  // While the page is still loading before first paint, `GrantTabPermissions`
  // should not grant access (`IsGranted` remains false) or show the reload
  // dialog (`GetPendingEntry()` remains null).
  {
    base::test::TestFuture<void> granted;
    runner()->GrantTabPermissions({extension}, granted.GetCallback());
    EXPECT_TRUE(granted.Wait());

    EXPECT_FALSE(active_tab_permission_granter->IsGranted(extension));
    EXPECT_EQ(nullptr, web_contents()->GetController().GetPendingEntry());
    EXPECT_TRUE(RequiresUserConsent(extension));
    EXPECT_TRUE(runner()->WantsToRun(extension));
  }

  // Once the page completes its first visually non-empty paint,
  // `GrantTabPermissions` should grant access (`IsGranted` becomes true) and
  // show the reload dialog, which starts a reload (`GetPendingEntry()` becomes
  // non-null).
  {
    content::WebContentsTester::For(web_contents())
        ->TestDidFirstVisuallyNonEmptyPaint();
    ASSERT_TRUE(web_contents()->CompletedFirstVisuallyNonEmptyPaint());

    base::test::TestFuture<void> granted;
    runner()->GrantTabPermissions({extension}, granted.GetCallback());
    EXPECT_TRUE(granted.Wait());

    EXPECT_TRUE(active_tab_permission_granter->IsGranted(extension));
    EXPECT_NE(nullptr, web_contents()->GetController().GetPendingEntry());
    EXPECT_FALSE(RequiresUserConsent(extension));
    EXPECT_TRUE(runner()->WantsToRun(extension));
  }
}

// Tests that `OnRequestScriptInjectionPermission` does not record script
// execution in `ScriptInjectionTracker` when the extension has no matching
// content scripts and no pending browser-dispatched programmatic or
// declarative script injection.
TEST_F(ExtensionActionRunnerUnitTest,
       UnrequestedScriptPermissionDoesNotUpdateTracker) {
  const Extension* extension = AddExtension();
  ASSERT_TRUE(extension);
  NavigateAndCommit(GURL("https://www.google.com"));

  // Request permission for programmatic and declarative injections while host
  // permissions are withheld, without any browser-initiated injection having
  // been dispatched.
  runner()->OnRequestScriptInjectionPermission(
      main_rfh(), extension->id(), mojom::InjectionType::kProgrammaticScript,
      mojom::RunLocation::kDocumentIdle, base::DoNothing());
  runner()->OnRequestScriptInjectionPermission(
      main_rfh(), extension->id(), mojom::InjectionType::kDeclarativeScript,
      mojom::RunLocation::kBrowserDriven, base::DoNothing());

  {
    PermissionsManagerWaiter waiter(PermissionsManager::Get(profile()));
    runner()->RunForTesting(extension);
    waiter.WaitForActiveTabPermissionGranted(extension->id());
  }

  // Because no programmatic or declarative injection was initiated by the
  // browser, the process must not be marked as having executed a content
  // script from the extension.
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *main_rfh()->GetProcess(), extension->id()));

  // Grant host permissions and verify that direct permission requests in the
  // allowed state also do not update the tracker when no script was
  // dispatched.
  ScriptingPermissionsModifier(profile(), extension)
      .SetWithholdHostPermissions(false);
  runner()->OnRequestScriptInjectionPermission(
      main_rfh(), extension->id(), mojom::InjectionType::kContentScript,
      mojom::RunLocation::kDocumentIdle, base::DoNothing());
  runner()->OnRequestScriptInjectionPermission(
      main_rfh(), extension->id(), mojom::InjectionType::kProgrammaticScript,
      mojom::RunLocation::kDocumentIdle, base::DoNothing());
  runner()->OnRequestScriptInjectionPermission(
      main_rfh(), extension->id(), mojom::InjectionType::kDeclarativeScript,
      mojom::RunLocation::kBrowserDriven, base::DoNothing());

  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *main_rfh()->GetProcess(), extension->id()));

  // Conversely, an extension that actually declares a matching JS content
  // script updates the tracker when content script permission is requested.
  scoped_refptr<const Extension> content_script_extension =
      ExtensionBuilder("content_script_extension")
          .AddContentScript("script.js", {kAllHostsPermission})
          .SetLocation(mojom::ManifestLocation::kInternal)
          .Build();
  ASSERT_TRUE(content_script_extension);
  ExtensionRegistry::Get(profile())->AddEnabled(content_script_extension);
  PermissionsUpdater(profile()).InitializePermissions(
      content_script_extension.get());

  runner()->OnRequestScriptInjectionPermission(
      main_rfh(), content_script_extension->id(),
      mojom::InjectionType::kContentScript, mojom::RunLocation::kDocumentIdle,
      base::DoNothing());
  EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *main_rfh()->GetProcess(), content_script_extension->id()));
}

TEST_F(ExtensionActionRunnerUnitTest,
       WebContentsDestroyedClearsActionValuesWithoutNotifying) {
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("action_extension")
          .SetManifestVersion(2)
          .SetAction(ActionInfo::Type::kPage)
          .SetLocation(mojom::ManifestLocation::kInternal)
          .Build();
  ASSERT_TRUE(extension);
  ExtensionRegistry::Get(profile())->AddEnabled(extension);

  ExtensionAction* action =
      ExtensionActionManager::Get(profile())->GetExtensionAction(*extension);
  ASSERT_TRUE(action);

  std::unique_ptr<content::WebContents> tab = CreateTestWebContents();
  TabHelper::CreateForWebContents(tab.get());

  const int tab_id = sessions::SessionTabHelper::IdForTab(tab.get()).id();
  ASSERT_NE(tab_id, SessionID::InvalidValue().id());

  CountingExtensionActionDispatcherObserver observer(
      ExtensionActionDispatcher::Get(profile()));

  // Navigation clears per-tab values and notifies observers.
  action->SetBadgeText(tab_id, "nav");
  content::WebContentsTester::For(tab.get())->NavigateAndCommit(
      GURL("https://example.com/"));
  EXPECT_FALSE(action->HasBadgeText(tab_id));
  EXPECT_EQ(observer.update_count(), 1);

  // Destruction clears both per-tab and declarative values without notifying
  // observers, avoiding toolbar fan-out on closed tabs and shutdown.
  ASSERT_FALSE(action->GetIsVisible(tab_id));
  action->SetBadgeText(tab_id, "close");
  action->DeclarativeShow(tab_id);
  ASSERT_TRUE(action->HasBadgeText(tab_id));
  ASSERT_TRUE(action->GetIsVisible(tab_id));

  tab.reset();

  EXPECT_FALSE(action->HasBadgeText(tab_id));
  EXPECT_FALSE(action->GetIsVisible(tab_id));
  EXPECT_EQ(observer.update_count(), 1);
}

}  // namespace extensions
