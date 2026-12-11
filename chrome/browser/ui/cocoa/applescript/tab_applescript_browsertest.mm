// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/ui/cocoa/applescript/tab_applescript.h"

#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>

#include <utility>

#include "base/mac/mac_util.h"
#include "base/strings/sys_string_conversions.h"
#import "chrome/browser/chrome_browser_application_mac.h"
#include "chrome/browser/devtools/devtools_window_testing.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/cocoa/applescript/apple_event_util.h"
#include "chrome/browser/ui/cocoa/applescript/applescript_test_utils.h"
#import "chrome/browser/ui/cocoa/applescript/browsercrapplication+applescript.h"
#import "chrome/browser/ui/cocoa/applescript/error_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/window_applescript.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/reload_type.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/navigation_handle_observer.h"
#include "content/public/test/test_navigation_observer.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#include "url/gurl.h"

namespace AppleScript {

namespace {

class TabAppleScriptTest : public InProcessBrowserTest {
 protected:
  void SetUpInProcessBrowserTestFixture() override { disabler_.SetUp(); }

  DevToolsDisabler disabler_;
};

// Calls the method that handles the "View Source" command and returns the
// script error number.
int ExecuteViewSourceCommand(TabAppleScript* tab_applescript) {
  NSScriptCommand* fake_script_command = [[NSScriptCommand alloc] init];
  ScopedCurrentScriptCommand scoped_current_command(fake_script_command);
  [tab_applescript handlesViewSourceScriptCommand:nil];
  return fake_script_command.scriptErrorNumber;
}

// Calls the method that handles the "Execute Javascript" command and returns
// the script error number.
int ExecuteJavascriptCommand(TabAppleScript* tab_applescript) {
  NSScriptCommand* fake_script_command = [[NSScriptCommand alloc] init];
  ScopedCurrentScriptCommand scoped_current_command(fake_script_command);
  [tab_applescript handlesExecuteJavascriptScriptCommand:nil];
  return fake_script_command.scriptErrorNumber;
}

IN_PROC_BROWSER_TEST_F(TabAppleScriptTest, Creation) {
  TabAppleScript* tab_applescript =
      [[TabAppleScript alloc] initWithWebContents:nullptr];
  EXPECT_FALSE(tab_applescript);

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  tab_applescript = [[TabAppleScript alloc] initWithWebContents:web_contents];
  EXPECT_TRUE(tab_applescript);
}

IN_PROC_BROWSER_TEST_F(TabAppleScriptTest, ViewSource) {
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  TabAppleScript* tab_applescript =
      [[TabAppleScript alloc] initWithWebContents:web_contents];

  disabler_.DisableDevTools();
  EXPECT_EQ(std::to_underlying(Error::kDevToolsUnsupported),
            ExecuteViewSourceCommand(tab_applescript));
}

IN_PROC_BROWSER_TEST_F(TabAppleScriptTest, ExecuteJavascript) {
  Profile* profile = browser()->GetProfile();
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  TabAppleScript* tab_applescript =
      [[TabAppleScript alloc] initWithWebContents:web_contents];

  PrefService* prefs = profile->GetPrefs();
  prefs->SetBoolean(prefs::kAllowJavascriptAppleEvents, false);
  EXPECT_EQ(std::to_underlying(Error::kJavaScriptUnsupported),
            ExecuteJavascriptCommand(tab_applescript));

  prefs->SetBoolean(prefs::kAllowJavascriptAppleEvents, true);
  EXPECT_EQ(0, ExecuteJavascriptCommand(tab_applescript));

  disabler_.DisableDevTools();
  EXPECT_EQ(std::to_underlying(Error::kDevToolsUnsupported),
            ExecuteJavascriptCommand(tab_applescript));
}

IN_PROC_BROWSER_TEST_F(TabAppleScriptTest, Reload) {
  ASSERT_TRUE(EnsureAppleScriptSuiteLoaded());
  ASSERT_TRUE(embedded_test_server()->Start());

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  const GURL url = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents, url));

  NSScriptSuiteRegistry* registry =
      NSScriptSuiteRegistry.sharedScriptSuiteRegistry;
  NSScriptCommandDescription* command_desc =
      [registry commandDescriptionWithAppleEventClass:'CrSu'
                                    andAppleEventCode:'Rlod'];
  ASSERT_TRUE(command_desc);
  EXPECT_EQ(FourCharCode{'IgCa'},
            [command_desc appleEventCodeForArgumentWithName:@"ignoringCache"]);
  EXPECT_TRUE([command_desc isOptionalArgumentWithName:@"ignoringCache"]);
  EXPECT_NSEQ(@"boolean",
              [command_desc typeForArgumentWithName:@"ignoringCache"]);

  NSArray<WindowAppleScript*>* windows = [NSApp appleScriptWindows];
  ASSERT_EQ(1u, windows.count);
  TabAppleScript* tab = windows[0].activeTab;
  ASSERT_TRUE(tab);

  auto execute_reload = [&](NSDictionary<NSString*, id>* arguments) {
    content::TestNavigationObserver nav_observer(web_contents, 1);
    content::NavigationHandleObserver handle_observer(web_contents, url);

    NSScriptCommand* command = [command_desc createCommandInstance];
    command.receiversSpecifier = tab.objectSpecifier;
    if (arguments) {
      command.arguments = arguments;
    }

    {
      ScopedCurrentScriptCommand scoped_current_command(command);
      [command executeCommand];
    }
    EXPECT_EQ(0, command.scriptErrorNumber);
    if (command.scriptErrorNumber != 0) {
      return content::ReloadType::NONE;
    }

    nav_observer.Wait();
    EXPECT_TRUE(handle_observer.has_committed());
    return handle_observer.reload_type();
  };

  // Default reload (no `ignoring cache` parameter) is a normal reload.
  EXPECT_EQ(content::ReloadType::NORMAL, execute_reload(nil));

  // Explicit `without ignoring cache` (`ignoring cache false`) is a normal
  // reload.
  EXPECT_EQ(content::ReloadType::NORMAL, execute_reload(
                                             @{@"ignoringCache" : @NO}));

  // Explicit `with ignoring cache` (`ignoring cache true`) bypasses the cache.
  EXPECT_EQ(content::ReloadType::BYPASSING_CACHE,
            execute_reload(
                @{@"ignoringCache" : @YES}));

  // Non-boolean (`missing value` / `NSNull`) falls back to a normal reload.
  EXPECT_EQ(content::ReloadType::NORMAL,
            execute_reload(@{@"ignoringCache" : NSNull.null}));
}

}  // namespace

}  // namespace AppleScript
