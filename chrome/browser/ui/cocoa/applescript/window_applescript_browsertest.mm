// Copyright 2011 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/ui/cocoa/applescript/window_applescript.h"

#include <Carbon/Carbon.h>
#import <Foundation/Foundation.h>

#include <optional>
#include <utility>

#import "base/apple/foundation_util.h"
#include "base/base64.h"
#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/run_loop.h"
#include "base/strings/sys_string_conversions.h"
#import "chrome/browser/app_controller_mac.h"
#include "chrome/browser/browser_process.h"
#import "chrome/browser/chrome_browser_application_mac.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_init_params.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_test_util.h"
#include "chrome/browser/ui/cocoa/applescript/apple_event_util.h"
#import "chrome/browser/ui/cocoa/applescript/applescript_test_utils.h"
#import "chrome/browser/ui/cocoa/applescript/constants_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/error_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/profile_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/tab_applescript.h"
#include "chrome/browser/ui/cocoa/test/run_loop_testing.h"
#include "chrome/test/base/in_process_browser_test.h"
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

// Minimal ChromeCreateCommand subclass for testing async profile loading and
// `keySubjectAttr` without dispatching a full raw Apple Event: `appleEvent` is
// read-only on NSScriptCommand, and `suspendExecution` /
// `resumeExecutionWithResult:` require an active Apple Event reply context.
@interface TestableChromeCreateCommand : ChromeCreateCommand
@property(nonatomic, strong) NSAppleEventDescriptor* fakeAppleEvent;
@property(nonatomic, assign) BOOL suspended;
@property(nonatomic, strong) id resumedResult;
- (void)setOnResume:(base::OnceClosure)onResume;
@end

@implementation TestableChromeCreateCommand {
  base::OnceClosure _onResume;
}
@synthesize fakeAppleEvent = _fakeAppleEvent;
@synthesize suspended = _suspended;
@synthesize resumedResult = _resumedResult;

- (void)setOnResume:(base::OnceClosure)onResume {
  _onResume = std::move(onResume);
}

- (NSAppleEventDescriptor*)appleEvent {
  return self.fakeAppleEvent;
}

- (void)suspendExecution {
  self.suspended = YES;
}

- (void)resumeExecutionWithResult:(id)result {
  self.resumedResult = result;
  if (_onResume) {
    std::move(_onResume).Run();
  }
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

  // Test 1: Create window with profile property set to ProfileAppleScript.
  {
    NSMutableDictionary* key_dict = [NSMutableDictionary dictionary];
    key_dict[@"profile"] = work_profile_as;
    fake_script_command.fakeEvaluatedArguments = @{@"KeyDictionary" : key_dict};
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

  // Test 2: Create incognito window with profile as evaluatedReceivers
  // (simulating `tell profile "Work" to make new window`).
  {
    NSMutableDictionary* key_dict = [NSMutableDictionary dictionary];
    key_dict[@"mode"] = AppleScript::kIncognitoWindowMode;
    fake_script_command.fakeEvaluatedArguments = @{@"KeyDictionary" : key_dict};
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

// Creating windows targeting loaded/unloaded profiles via ChromeCreateCommand,
// keySubjectAttr, and Location.
IN_PROC_BROWSER_TEST_F(WindowAppleScriptTest,
                       CreationWithSubjectAttributeAndUnloadedProfile) {
  ASSERT_TRUE(EnsureAppleScriptSuiteLoaded());

  NSScriptCommandDescription* command_desc =
      [NSScriptSuiteRegistry.sharedScriptSuiteRegistry
          commandDescriptionWithAppleEventClass:kAECoreSuite
                              andAppleEventCode:kAECreateElement];
  ASSERT_TRUE(command_desc);

  ProfileManager* profile_manager = g_browser_process->profile_manager();
  ASSERT_TRUE(profile_manager);
  [AppController.sharedController setLastProfile:GetProfile()];

  // Case 1: Loaded profile targeted via `keySubjectAttr` (`tell p to make new
  // window`).
  {
    Profile& work_profile = profiles::testing::CreateProfileSync(
        profile_manager, profile_manager->GenerateNextProfileDirectoryPath());
    ProfileAttributesEntry* entry =
        profile_manager->GetProfileAttributesStorage()
            .GetProfileAttributesWithPath(work_profile.GetPath());
    ASSERT_TRUE(entry);
    entry->SetLocalProfileName(u"Work", /*is_default_name=*/false);

    ProfileAppleScript* work_profile_as =
        [[ProfileAppleScript alloc] initWithProfile:&work_profile];
    NSAppleEventDescriptor* subject_desc =
        work_profile_as.objectSpecifier.descriptor;
    ASSERT_TRUE(subject_desc);

    NSAppleEventDescriptor* apple_event =
        [NSAppleEventDescriptor appleEventWithEventClass:kAECoreSuite
                                                 eventID:kAECreateElement
                                        targetDescriptor:nil
                                                returnID:kAutoGenerateReturnID
                                           transactionID:kAnyTransactionID];
    [apple_event setAttributeDescriptor:subject_desc forKeyword:keySubjectAttr];

    TestableChromeCreateCommand* command = [[TestableChromeCreateCommand alloc]
        initWithCommandDescription:command_desc];
    command.arguments = @{@"ObjectClass" : @(cWindow)};
    command.fakeAppleEvent = apple_event;

    id result = nil;
    {
      AppleScript::ScopedCurrentScriptCommand scoped_command(command);
      result = [command executeCommand];
    }

    EXPECT_FALSE(command.suspended);
    EXPECT_EQ(0, command.scriptErrorNumber);
    NSScriptObjectSpecifier* window_specifier =
        base::apple::ObjCCast<NSScriptObjectSpecifier>(result);
    ASSERT_TRUE(window_specifier);
    WindowAppleScript* window = base::apple::ObjCCast<WindowAppleScript>(
        window_specifier.objectsByEvaluatingSpecifier);
    ASSERT_TRUE(window);
    EXPECT_NSEQ(work_profile_as.uniqueID, window.profile.uniqueID);
    EXPECT_NSEQ(@"Work", window.profile.name);
    [window handlesCloseScriptCommand:nil];
  }

  // Case 2: Unloaded profile targeted via `KeyDictionary[@"profile"]`.
  {
    base::FilePath unloaded_path1 =
        profile_manager->GenerateNextProfileDirectoryPath();
    ProfileAttributesInitParams params;
    params.profile_path = unloaded_path1;
    params.profile_name = u"Unloaded1";
    profile_manager->GetProfileAttributesStorage().AddProfile(
        std::move(params));
    ASSERT_EQ(nullptr, profile_manager->GetProfileByPath(unloaded_path1));

    ProfileAppleScript* unloaded_as1 = [[ProfileAppleScript alloc]
        initWithProfilePathForTesting:unloaded_path1];
    NSMutableDictionary* key_dict = [NSMutableDictionary dictionary];
    key_dict[@"profile"] = unloaded_as1;

    TestableChromeCreateCommand* command = [[TestableChromeCreateCommand alloc]
        initWithCommandDescription:command_desc];
    command.arguments = @{
      @"ObjectClass" : @(cWindow),
      @"KeyDictionary" : key_dict,
    };
    base::RunLoop run_loop;
    [command setOnResume:run_loop.QuitClosure()];

    id sync_result = nil;
    {
      AppleScript::ScopedCurrentScriptCommand scoped_command(command);
      sync_result = [command executeCommand];
    }

    EXPECT_FALSE(sync_result);
    EXPECT_TRUE(command.suspended);
    run_loop.Run();

    EXPECT_NE(nullptr, profile_manager->GetProfileByPath(unloaded_path1));
    EXPECT_EQ(0, command.scriptErrorNumber);
    NSScriptObjectSpecifier* window_specifier =
        base::apple::ObjCCast<NSScriptObjectSpecifier>(command.resumedResult);
    ASSERT_TRUE(window_specifier);
    WindowAppleScript* window = base::apple::ObjCCast<WindowAppleScript>(
        window_specifier.objectsByEvaluatingSpecifier);
    ASSERT_TRUE(window);
    EXPECT_NSEQ(AppleScript::kNormalWindowMode, window.mode);
    EXPECT_NSEQ(@"Unloaded1", window.profile.name);
    [window handlesCloseScriptCommand:nil];
  }

  // Case 3: Unloaded profile targeted via `keySubjectAttr` with incognito mode.
  {
    base::FilePath unloaded_path2 =
        profile_manager->GenerateNextProfileDirectoryPath();
    ProfileAttributesInitParams params;
    params.profile_path = unloaded_path2;
    params.profile_name = u"Unloaded2";
    profile_manager->GetProfileAttributesStorage().AddProfile(
        std::move(params));
    ASSERT_EQ(nullptr, profile_manager->GetProfileByPath(unloaded_path2));

    ProfileAppleScript* unloaded_as2 = [[ProfileAppleScript alloc]
        initWithProfilePathForTesting:unloaded_path2];
    NSAppleEventDescriptor* subject_desc =
        unloaded_as2.objectSpecifier.descriptor;
    ASSERT_TRUE(subject_desc);

    NSAppleEventDescriptor* apple_event =
        [NSAppleEventDescriptor appleEventWithEventClass:kAECoreSuite
                                                 eventID:kAECreateElement
                                        targetDescriptor:nil
                                                returnID:kAutoGenerateReturnID
                                           transactionID:kAnyTransactionID];
    [apple_event setAttributeDescriptor:subject_desc forKeyword:keySubjectAttr];

    NSMutableDictionary* key_dict = [NSMutableDictionary dictionary];
    key_dict[@"mode"] = AppleScript::kIncognitoWindowMode;

    TestableChromeCreateCommand* command = [[TestableChromeCreateCommand alloc]
        initWithCommandDescription:command_desc];
    command.fakeAppleEvent = apple_event;
    command.arguments = @{
      @"ObjectClass" : @(cWindow),
      @"KeyDictionary" : key_dict,
    };
    base::RunLoop run_loop;
    [command setOnResume:run_loop.QuitClosure()];

    id sync_result = nil;
    {
      AppleScript::ScopedCurrentScriptCommand scoped_command(command);
      sync_result = [command executeCommand];
    }

    EXPECT_FALSE(sync_result);
    EXPECT_TRUE(command.suspended);
    run_loop.Run();

    EXPECT_NE(nullptr, profile_manager->GetProfileByPath(unloaded_path2));
    EXPECT_EQ(0, command.scriptErrorNumber);
    NSScriptObjectSpecifier* window_specifier =
        base::apple::ObjCCast<NSScriptObjectSpecifier>(command.resumedResult);
    ASSERT_TRUE(window_specifier);
    WindowAppleScript* window = base::apple::ObjCCast<WindowAppleScript>(
        window_specifier.objectsByEvaluatingSpecifier);
    ASSERT_TRUE(window);
    EXPECT_NSEQ(AppleScript::kIncognitoWindowMode, window.mode);
    EXPECT_NSEQ(@"Unloaded2", window.profile.name);
    [window handlesCloseScriptCommand:nil];
  }

  // Case 4: Unloaded profile targeted via `Location` (`make new window at end
  // of windows of <<profile>>`). Covers walking `location.objectSpecifier` past
  // the `appleScriptWindows` specifier to the profile specifier without
  // triggering lazy evaluation of `NSPositionalSpecifier` before
  // `NSCreateCommand` sets its insertion class description and the profile
  // finishes loading.
  {
    base::FilePath unloaded_path3 =
        profile_manager->GenerateNextProfileDirectoryPath();
    ProfileAttributesInitParams params;
    params.profile_path = unloaded_path3;
    params.profile_name = u"Unloaded3";
    profile_manager->GetProfileAttributesStorage().AddProfile(
        std::move(params));
    ASSERT_EQ(nullptr, profile_manager->GetProfileByPath(unloaded_path3));

    ProfileAppleScript* unloaded_as3 = [[ProfileAppleScript alloc]
        initWithProfilePathForTesting:unloaded_path3];
    NSScriptObjectSpecifier* profile_specifier = unloaded_as3.objectSpecifier;
    ASSERT_TRUE(profile_specifier);
    NSScriptClassDescription* profile_class_desc =
        profile_specifier.keyClassDescription;
    ASSERT_TRUE(profile_class_desc);
    NSPropertySpecifier* windows_specifier = [[NSPropertySpecifier alloc]
        initWithContainerClassDescription:profile_class_desc
                       containerSpecifier:profile_specifier
                                      key:AppleScript::kWindowsProperty];
    NSPositionalSpecifier* location =
        [[NSPositionalSpecifier alloc] initWithPosition:NSPositionEnd
                                        objectSpecifier:windows_specifier];

    TestableChromeCreateCommand* command = [[TestableChromeCreateCommand alloc]
        initWithCommandDescription:command_desc];
    command.arguments = @{
      @"ObjectClass" : @(cWindow),
      @"Location" : location,
    };
    base::RunLoop run_loop;
    [command setOnResume:run_loop.QuitClosure()];

    id sync_result = nil;
    {
      AppleScript::ScopedCurrentScriptCommand scoped_command(command);
      sync_result = [command executeCommand];
    }

    EXPECT_FALSE(sync_result);
    EXPECT_TRUE(command.suspended);
    run_loop.Run();

    EXPECT_NE(nullptr, profile_manager->GetProfileByPath(unloaded_path3));
    EXPECT_EQ(0, command.scriptErrorNumber);
    NSScriptObjectSpecifier* window_specifier =
        base::apple::ObjCCast<NSScriptObjectSpecifier>(command.resumedResult);
    ASSERT_TRUE(window_specifier);
    WindowAppleScript* window = base::apple::ObjCCast<WindowAppleScript>(
        window_specifier.objectsByEvaluatingSpecifier);
    ASSERT_TRUE(window);
    EXPECT_NSEQ(AppleScript::kNormalWindowMode, window.mode);
    EXPECT_NSEQ(unloaded_as3.uniqueID, window.profile.uniqueID);
    EXPECT_NSEQ(@"Unloaded3", window.profile.name);
    EXPECT_NSEQ(unloaded_as3, location.insertionContainer);
    EXPECT_NSEQ(AppleScript::kWindowsProperty, location.insertionKey);
    [window handlesCloseScriptCommand:nil];
  }

  // Case 5: Unregistered/non-existent profile path fails without suspending.
  {
    base::FilePath non_existent_path =
        profile_manager->user_data_dir().AppendASCII("NonExistentProfile");
    ProfileAppleScript* invalid_profile = [[ProfileAppleScript alloc]
        initWithProfilePathForTesting:non_existent_path];

    NSMutableDictionary* key_dict = [NSMutableDictionary dictionary];
    key_dict[@"profile"] = invalid_profile;

    TestableChromeCreateCommand* command = [[TestableChromeCreateCommand alloc]
        initWithCommandDescription:command_desc];
    command.arguments = @{
      @"ObjectClass" : @(cWindow),
      @"KeyDictionary" : key_dict,
    };

    id result = nil;
    {
      AppleScript::ScopedCurrentScriptCommand scoped_command(command);
      result = [command executeCommand];
    }

    EXPECT_FALSE(result);
    EXPECT_FALSE(command.suspended);
    EXPECT_EQ(std::to_underlying(Error::kGetProfile),
              command.scriptErrorNumber);
  }

  chrome::testing::NSRunLoopRunAllPending();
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

  windows = GetWindowsForContainer(std::nullopt);
  ASSERT_EQ(3u, windows.count);
  EXPECT_NSEQ(window1, windows[0]);
  EXPECT_NSEQ(window2, windows[1]);
  EXPECT_NSEQ(windowA, windows[2]);
}

}  // namespace

}  // namespace AppleScript
