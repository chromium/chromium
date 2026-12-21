// Copyright 2011 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/ui/cocoa/applescript/window_applescript.h"

#import <AppKit/AppKit.h>
#include <Carbon/Carbon.h>
#import <Foundation/Foundation.h>

#include <optional>
#include <utility>

#include "base/base64.h"
#include "base/files/file_path.h"
#include "base/strings/sys_string_conversions.h"
#import "chrome/browser/app_controller_mac.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_test_util.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#import "chrome/browser/ui/cocoa/applescript/apple_event_util.h"
#import "chrome/browser/ui/cocoa/applescript/applescript_test_utils.h"
#import "chrome/browser/ui/cocoa/applescript/constants_applescript.h"
#include "chrome/browser/ui/cocoa/applescript/error_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/profile_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/tab_applescript.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "content/public/test/browser_test.h"
#include "crypto/hash.h"
#include "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#include "url/gurl.h"

@interface FakeCreateWindowCommand : NSScriptCommand
@property(nonatomic, strong)
    NSDictionary<NSString*, id>* fakeEvaluatedArguments;
@property(nonatomic, strong) id fakeEvaluatedReceivers;
@end

@implementation FakeCreateWindowCommand

@synthesize fakeEvaluatedArguments = _fakeEvaluatedArguments;
@synthesize fakeEvaluatedReceivers = _fakeEvaluatedReceivers;

- (NSDictionary<NSString*, id>*)evaluatedArguments {
  return self.fakeEvaluatedArguments;
}

- (id)evaluatedReceivers {
  return self.fakeEvaluatedReceivers;
}

@end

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

// Profile of the window.
IN_PROC_BROWSER_TEST_F(WindowAppleScriptTest, Profile) {
  WindowAppleScript* window =
      [[WindowAppleScript alloc] initWithBrowser:browser()];
  EXPECT_TRUE(window);

  ProfileManager* profile_manager = g_browser_process->profile_manager();
  ASSERT_TRUE(profile_manager);
  ProfileAttributesEntry* entry =
      profile_manager->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(GetProfile()->GetPath());
  ASSERT_TRUE(entry);

  ProfileAppleScript* window_profile = window.profile;
  EXPECT_TRUE(window_profile);
  auto hash_bytes = crypto::hash::Sha256(GetProfile()->GetBaseName().value());
  EXPECT_TRUE([base::SysUTF8ToNSString(base::Base64Encode(hash_bytes))
      hasPrefix:window_profile.uniqueID]);
  EXPECT_NSEQ(base::SysUTF16ToNSString(entry->GetName()), window_profile.name);
  EXPECT_EQ(NSApp, window_profile.container);
  EXPECT_NSEQ(AppleScript::kProfilesProperty, window_profile.containerProperty);

  entry->SetLocalProfileName(u"Personal", /*is_default_name=*/false);
  EXPECT_NSEQ(@"Personal", window.profile.name);
}

// Creating a window with a specific profile.
IN_PROC_BROWSER_TEST_F(WindowAppleScriptTest, CreationWithSpecificProfile) {
  ProfileManager* profile_manager = g_browser_process->profile_manager();
  ASSERT_TRUE(profile_manager);

  // Create a second profile.
  Profile& second_profile = profiles::testing::CreateProfileSync(
      profile_manager, profile_manager->GenerateNextProfileDirectoryPath());
  ProfileAttributesEntry* entry =
      profile_manager->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(second_profile.GetPath());
  ASSERT_TRUE(entry);
  entry->SetLocalProfileName(u"Work", /*is_default_name=*/false);

  ProfileAppleScript* work_profile_as =
      [[ProfileAppleScript alloc] initWithProfile:&second_profile];

  // Ensure lastProfile remains the original browser profile.
  [AppController.sharedController setLastProfile:GetProfile()];

  FakeCreateWindowCommand* fake_script_command =
      [[FakeCreateWindowCommand alloc] init];
  ScopedCurrentScriptCommand scoped_current_command(fake_script_command);

  // Test: Create window with profile property set to ProfileAppleScript.
  {
    NSMutableDictionary* key_dict = [NSMutableDictionary dictionary];
    key_dict[kProfileProperty] = work_profile_as;
    fake_script_command.fakeEvaluatedArguments =
        @{kKeyDictionaryArgument : key_dict};
    fake_script_command.fakeEvaluatedReceivers = nil;
    fake_script_command.scriptErrorNumber = 0;

    WindowAppleScript* window = [[WindowAppleScript alloc] init];
    EXPECT_TRUE(window);
    EXPECT_NSEQ(work_profile_as.uniqueID, window.profile.uniqueID);
    EXPECT_NSEQ(@"Work", window.profile.name);
    EXPECT_NSEQ(AppleScript::kNormalWindowMode, window.mode);
    EXPECT_EQ(0U, key_dict.count);
    EXPECT_EQ(0, fake_script_command.scriptErrorNumber);
  }

  // Test: Create incognito window with profile as evaluatedReceivers
  // (simulating `tell profile "Work" to make new window`).
  {
    NSMutableDictionary* key_dict = [NSMutableDictionary dictionary];
    key_dict[kModeProperty] = AppleScript::kIncognitoWindowMode;
    fake_script_command.fakeEvaluatedArguments =
        @{kKeyDictionaryArgument : key_dict};
    fake_script_command.fakeEvaluatedReceivers = work_profile_as;
    fake_script_command.scriptErrorNumber = 0;

    WindowAppleScript* window = [[WindowAppleScript alloc] init];
    EXPECT_TRUE(window);
    EXPECT_NSEQ(work_profile_as.uniqueID, window.profile.uniqueID);
    EXPECT_NSEQ(@"Work", window.profile.name);
    EXPECT_NSEQ(AppleScript::kIncognitoWindowMode, window.mode);
    EXPECT_EQ(0U, key_dict.count);
    EXPECT_EQ(0, fake_script_command.scriptErrorNumber);
  }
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

  NSArray<WindowAppleScript*>* windows = GetWindowsForContainer(std::nullopt);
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
    kLocationArgument : end_specifier,
    kObjectClassArgument : @(cWindow),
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

  windows = GetWindowsForContainer(std::nullopt);
  ASSERT_EQ(3u, windows.count);
  EXPECT_NSEQ(window1, windows[0]);
  EXPECT_NSEQ(window2, windows[1]);
  EXPECT_NSEQ(windowA, windows[2]);
}

// Verify that a raw AppleScript `delete window 1` command invokes
// `removeFromAppleScriptWindowsAtIndex:` and closes the target window.
IN_PROC_BROWSER_TEST_F(WindowAppleScriptTest, DeleteWindowScriptCommand) {
  ASSERT_TRUE(EnsureAppleScriptSuiteLoaded());

  // The existing window will be in the rear, so call it "2".
  WindowAppleScript* window2 =
      [[WindowAppleScript alloc] initWithBrowser:browser()];
  // A newly created window will be in the front, so call it "1".
  BrowserWindowInterface* second_browser = CreateBrowser(GetProfile());
  ASSERT_TRUE(second_browser);
  WindowAppleScript* window1 =
      [[WindowAppleScript alloc] initWithBrowser:second_browser];

  NSArray<WindowAppleScript*>* windows = GetWindowsForContainer(std::nullopt);
  ASSERT_EQ(2u, windows.count);
  EXPECT_NSEQ(window1, windows[0]);
  EXPECT_NSEQ(window2, windows[1]);

  NSScriptClassDescription* app_class_desc =
      [NSScriptSuiteRegistry.sharedScriptSuiteRegistry
          classDescriptionWithAppleEventCode:cApplication];
  ASSERT_TRUE(app_class_desc);
  NSIndexSpecifier* window1_spec = [[NSIndexSpecifier alloc]
      initWithContainerClassDescription:app_class_desc
                     containerSpecifier:nil
                                    key:AppleScript::kWindowsProperty
                                  index:0];
  NSAppleEventDescriptor* target_desc = window1_spec.descriptor;
  ASSERT_TRUE(target_desc);

  NSAppleEventDescriptor* event =
      [NSAppleEventDescriptor appleEventWithEventClass:kAECoreSuite
                                               eventID:kAEDelete
                                      targetDescriptor:nil
                                              returnID:kAutoGenerateReturnID
                                         transactionID:kAnyTransactionID];
  [event setParamDescriptor:target_desc forKeyword:keyDirectObject];

  ui_test_utils::BrowserDestroyedObserver destroyed_observer(second_browser);
  NSAppleEventDescriptor* reply = DispatchAppleEvent(event);
  ASSERT_TRUE(reply);
  NSAppleEventDescriptor* err_desc =
      [reply paramDescriptorForKeyword:keyErrorNumber];
  EXPECT_EQ(0, err_desc ? err_desc.int32Value : 0);

  windows = GetWindowsForContainer(std::nullopt);
  ASSERT_EQ(1u, windows.count);
  EXPECT_NSEQ(window2, windows[0]);

  destroyed_observer.Wait();
}

}  // namespace

}  // namespace AppleScript
