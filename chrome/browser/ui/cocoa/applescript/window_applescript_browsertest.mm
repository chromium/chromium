// Copyright 2011 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/ui/cocoa/applescript/window_applescript.h"

#import <Foundation/Foundation.h>

#import "base/apple/foundation_util.h"
#include "base/strings/sys_string_conversions.h"
#import "chrome/browser/app_controller_mac.h"
#import "chrome/browser/chrome_browser_application_mac.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/cocoa/applescript/apple_event_util.h"
#import "chrome/browser/ui/cocoa/applescript/applescript_test_utils.h"
#import "chrome/browser/ui/cocoa/applescript/constants_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/error_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/tab_applescript.h"
#include "chrome/browser/ui/cocoa/test/run_loop_testing.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#include "url/gurl.h"

namespace AppleScript {

namespace {

using WindowAppleScriptTest = InProcessBrowserTest;

// Create a window in default/normal mode.
IN_PROC_BROWSER_TEST_F(WindowAppleScriptTest, DefaultCreation) {
  WindowAppleScript* window = [[WindowAppleScript alloc] init];
  EXPECT_TRUE(window);
  NSString* mode = window.mode;
  EXPECT_NSEQ(AppleScript::kNormalWindowMode, mode);
}

// Create a window with a particular profile.
IN_PROC_BROWSER_TEST_F(WindowAppleScriptTest, CreationWithProfile) {
  Profile* lastProfile = AppController.sharedController.lastProfile;
  WindowAppleScript* window =
      [[WindowAppleScript alloc] initWithProfile:lastProfile];
  EXPECT_TRUE(window);
  EXPECT_TRUE(window.uniqueID);
}

// Create a window with `Browser*` already present.
IN_PROC_BROWSER_TEST_F(WindowAppleScriptTest, CreationWithBrowser) {
  WindowAppleScript* window =
      [[WindowAppleScript alloc] initWithBrowser:browser()];
  EXPECT_TRUE(window);
  EXPECT_TRUE(window.uniqueID);
}

// Tabs within the window.
IN_PROC_BROWSER_TEST_F(WindowAppleScriptTest, Tabs) {
  WindowAppleScript* window =
      [[WindowAppleScript alloc] initWithBrowser:browser()];
  NSArray* tabs = window.tabs;
  EXPECT_EQ(1U, tabs.count);
  TabAppleScript* tab1 = tabs[0];
  EXPECT_EQ(tab1.container, window);
  EXPECT_NSEQ(AppleScript::kTabsProperty, tab1.containerProperty);
}

// Insert a new tab.
IN_PROC_BROWSER_TEST_F(WindowAppleScriptTest, InsertTab) {
  // Emulate what AppleScript would do when creating a new tab.
  // Emulates a script like:
  //
  //   set var to make new tab with properties {URL:"http://google.com"}
  TabAppleScript* aTab = [[TabAppleScript alloc] init];
  NSString* unique_id = [aTab.uniqueID copy];
  aTab.URL = @"http://google.com";
  WindowAppleScript* window =
      [[WindowAppleScript alloc] initWithBrowser:browser()];
  [window insertInTabs:aTab];

  // Represents the tab after it is inserted.
  TabAppleScript* tab = window.tabs[1];
  EXPECT_EQ(GURL("http://google.com"), GURL(base::SysNSStringToUTF8(tab.URL)));
  EXPECT_EQ(tab.container, window);
  EXPECT_NSEQ(AppleScript::kTabsProperty, tab.containerProperty);
  EXPECT_NSEQ(unique_id, tab.uniqueID);
}

// Insert a new tab at a particular position
IN_PROC_BROWSER_TEST_F(WindowAppleScriptTest, InsertTabAtPosition) {
  // Emulate what AppleScript would do when creating a new tab.
  // Emulates a script like:
  //
  //   set var to make new tab with properties
  //       {URL:"http://google.com"} at before tab 1
  TabAppleScript* aTab = [[TabAppleScript alloc] init];
  NSString* unique_id = [aTab.uniqueID copy];
  aTab.URL = @"http://google.com";
  WindowAppleScript* window =
      [[WindowAppleScript alloc] initWithBrowser:browser()];
  [window insertInTabs:aTab atIndex:0];

  // Represents the tab after it is inserted.
  TabAppleScript* tab = window.tabs[0];
  EXPECT_EQ(GURL("http://google.com"), GURL(base::SysNSStringToUTF8(tab.URL)));
  EXPECT_EQ(tab.container, window);
  EXPECT_NSEQ(AppleScript::kTabsProperty, tab.containerProperty);
  EXPECT_NSEQ(unique_id, tab.uniqueID);
}

// Inserting and deleting tabs.
IN_PROC_BROWSER_TEST_F(WindowAppleScriptTest, InsertAndDeleteTabs) {
  WindowAppleScript* window =
      [[WindowAppleScript alloc] initWithBrowser:browser()];
  NSUInteger count;
  for (NSUInteger i = 0; i < 5; ++i) {
    for (NSUInteger j = 0; j < 3; ++j) {
      [window insertInTabs:[[TabAppleScript alloc] init]];
    }
    count = 3 * i + 4;
    EXPECT_EQ(window.tabs.count, count);
  }

  count = window.tabs.count;
  for (NSUInteger i = 0; i < 5; ++i) {
    for (NSUInteger j = 0; j < 3; ++j) {
      [window removeFromTabsAtIndex:0];
    }
    count = count - 3;
    EXPECT_EQ(window.tabs.count, count);
  }
}

// Getting and setting values from the NSWindow.
IN_PROC_BROWSER_TEST_F(WindowAppleScriptTest, NSWindowTest) {
  WindowAppleScript* window =
      [[WindowAppleScript alloc] initWithBrowser:browser()];
  [window setValue:@YES forKey:@"miniaturized"];
  EXPECT_TRUE([[window valueForKey:@"miniaturized"] boolValue]);
  [window setValue:@NO forKey:@"miniaturized"];
  EXPECT_FALSE([[window valueForKey:@"miniaturized"] boolValue]);
}

// Getting and setting the active tab via index.
IN_PROC_BROWSER_TEST_F(WindowAppleScriptTest, ActiveTabViaIndex) {
  WindowAppleScript* window =
      [[WindowAppleScript alloc] initWithBrowser:browser()];
  [window insertInTabs:[[TabAppleScript alloc] init]];
  EXPECT_EQ(2, window.activeTabIndex.intValue);

  TabAppleScript* tab1 = window.tabs[0];
  TabAppleScript* tab2 = window.tabs[1];

  // Switch to tab 1, verify.
  window.activeTabIndex = @1;
  EXPECT_EQ(1, window.activeTabIndex.intValue);
  EXPECT_NSEQ(window.activeTab, tab1);

  // Switch to tab 2, verify.
  window.activeTabIndex = @2;
  EXPECT_EQ(2, window.activeTabIndex.intValue);
  EXPECT_NSEQ(window.activeTab, tab2);

  // Switch to bogus tab, verify.
  NSScriptCommand* fake_script_command = [[NSScriptCommand alloc] init];
  ScopedCurrentScriptCommand scoped_current_command(fake_script_command);
  window.activeTabIndex = @100;
  EXPECT_EQ(std::to_underlying(Error::kInvalidTab),
            fake_script_command.scriptErrorNumber);
}

// Getting and setting the active tab via object.
IN_PROC_BROWSER_TEST_F(WindowAppleScriptTest, ActiveTabViaObject) {
  WindowAppleScript* window =
      [[WindowAppleScript alloc] initWithBrowser:browser()];
  [window insertInTabs:[[TabAppleScript alloc] init]];
  EXPECT_EQ(2, window.activeTabIndex.intValue);

  TabAppleScript* tab1 = window.tabs[0];
  TabAppleScript* tab2 = window.tabs[1];

  // Switch to tab 1, verify.
  window.activeTab = tab1;
  EXPECT_EQ(1, window.activeTabIndex.intValue);
  EXPECT_NSEQ(window.activeTab, tab1);

  // Switch to tab 2, verify.
  window.activeTab = tab2;
  EXPECT_EQ(2, window.activeTabIndex.intValue);
  EXPECT_NSEQ(window.activeTab, tab2);

  // Switch to bogus tab, verify.
  WindowAppleScript* window2 =
      [[WindowAppleScript alloc] initWithBrowser:CreateBrowser(GetProfile())];
  NSScriptCommand* fake_script_command = [[NSScriptCommand alloc] init];
  ScopedCurrentScriptCommand scoped_current_command(fake_script_command);
  window.activeTab = window2.tabs[0];
  EXPECT_EQ(std::to_underlying(Error::kInvalidTab),
            fake_script_command.scriptErrorNumber);
}

// Verify that InsertWindowAtIndex() works as expected.
IN_PROC_BROWSER_TEST_F(WindowAppleScriptTest, InsertWindowAtIndex) {
  ASSERT_TRUE(EnsureAppleScriptSuiteLoaded());

  // The existing window will be in the rear, so call it "2".
  WindowAppleScript* window2 =
      [[WindowAppleScript alloc] initWithBrowser:browser()];
  // A window will be in the front, so call it "1".
  WindowAppleScript* window1 =
      [[WindowAppleScript alloc] initWithBrowser:CreateBrowser(GetProfile())];

  NSArray<WindowAppleScript*>* windows = GetWindows();
  ASSERT_EQ(2u, windows.count);
  EXPECT_NSEQ(window1, windows[0]);
  EXPECT_NSEQ(window2, windows[1]);

  // When running a script such as `make new window at end`, the
  // NSCreateCommand looks like:
  //
  // Standard Suite.make
  //  Direct Parameter: (null)
  //  Receivers: (null)
  //  Arguments: {
  //    Location = "<NSPositionalSpecifier: at the end of (null)>";
  //    ObjectClass = 1668770158;  /* 'cwin' aka cWindow */
  //  }
  //
  // Create such a command.

  NSScriptSuiteRegistry* registry =
      NSScriptSuiteRegistry.sharedScriptSuiteRegistry;
  NSScriptCommandDescription* command_desc =
      [registry commandDescriptionWithAppleEventClass:kAECoreSuite
                                    andAppleEventCode:kAECreateElement];
  NSScriptCommand* command = [command_desc createCommandInstance];

  // Passing `nil` (via a typed local to avoid -Wnonnull) creates an
  // `<NSPositionalSpecifier: at the end of (null)>` targeting the top-level
  // application object. Avoid calling `objectSpecifierWithDescriptor:` on
  // `nullDescriptor`, which fails coercion and sets an error on
  // NSScriptExecutionContext that aborts specifier evaluation.
  NSScriptObjectSpecifier* nil_specifier = nil;
  NSPositionalSpecifier* end_specifier =
      [[NSPositionalSpecifier alloc] initWithPosition:NSPositionEnd
                                      objectSpecifier:nil_specifier];

  command.arguments = @{
    @"Location" : end_specifier,
    @"ObjectClass" : @(cWindow),
  };

  NSScriptObjectSpecifier* windowA_specifier;
  {
    ScopedCurrentScriptCommand scoped_current_command(command);
    windowA_specifier = [command executeCommand];
  }
  ASSERT_EQ(0, command.scriptErrorNumber);
  ASSERT_TRUE(
      [windowA_specifier isKindOfClass:[NSScriptObjectSpecifier class]]);
  WindowAppleScript* windowA = [windowA_specifier objectsByEvaluatingSpecifier];
  EXPECT_TRUE([windowA isKindOfClass:[WindowAppleScript class]]);

  windows = GetWindows();
  ASSERT_EQ(3u, windows.count);
  EXPECT_NSEQ(window1, windows[0]);
  EXPECT_NSEQ(window2, windows[1]);
  EXPECT_NSEQ(windowA, windows[2]);
}

}  // namespace

}  // namespace AppleScript
