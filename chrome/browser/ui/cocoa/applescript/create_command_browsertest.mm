// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/ui/cocoa/applescript/create_command.h"

#include <Carbon/Carbon.h>
#import <Foundation/Foundation.h>

#include <utility>

#import "base/apple/foundation_util.h"
#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/run_loop.h"
#import "chrome/browser/app_controller_mac.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_init_params.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_test_util.h"
#include "chrome/browser/ui/cocoa/applescript/apple_event_util.h"
#import "chrome/browser/ui/cocoa/applescript/applescript_test_utils.h"
#import "chrome/browser/ui/cocoa/applescript/constants_applescript.h"
#include "chrome/browser/ui/cocoa/applescript/error_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/profile_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/window_applescript.h"
#include "chrome/browser/ui/cocoa/test/run_loop_testing.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"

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

using ChromeCreateCommandTest = InProcessBrowserTest;

// Creating windows targeting loaded/unloaded profiles via ChromeCreateCommand,
// keySubjectAttr, and Location.
IN_PROC_BROWSER_TEST_F(ChromeCreateCommandTest,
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

  // Case: Loaded profile targeted via `keySubjectAttr` (`tell p to make new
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
    command.arguments = @{kObjectClassArgument : @(cWindow)};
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

  // Case: Unloaded profile targeted via `KeyDictionary[@"profile"]`.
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
    key_dict[kProfileProperty] = unloaded_as1;

    TestableChromeCreateCommand* command = [[TestableChromeCreateCommand alloc]
        initWithCommandDescription:command_desc];
    command.arguments = @{
      kObjectClassArgument : @(cWindow),
      kKeyDictionaryArgument : key_dict,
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

  // Case: Unloaded profile targeted via `keySubjectAttr` with incognito mode.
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
    key_dict[kModeProperty] = AppleScript::kIncognitoWindowMode;

    TestableChromeCreateCommand* command = [[TestableChromeCreateCommand alloc]
        initWithCommandDescription:command_desc];
    command.fakeAppleEvent = apple_event;
    command.arguments = @{
      kObjectClassArgument : @(cWindow),
      kKeyDictionaryArgument : key_dict,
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

  // Case: Unloaded profile targeted via `Location` (`make new window at end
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
      kObjectClassArgument : @(cWindow),
      kLocationArgument : location,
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

  // Case: Unregistered/non-existent profile path fails without suspending.
  {
    base::FilePath non_existent_path =
        profile_manager->user_data_dir().AppendASCII("NonExistentProfile");
    ProfileAppleScript* invalid_profile = [[ProfileAppleScript alloc]
        initWithProfilePathForTesting:non_existent_path];

    NSMutableDictionary* key_dict = [NSMutableDictionary dictionary];
    key_dict[kProfileProperty] = invalid_profile;

    TestableChromeCreateCommand* command = [[TestableChromeCreateCommand alloc]
        initWithCommandDescription:command_desc];
    command.arguments = @{
      kObjectClassArgument : @(cWindow),
      kKeyDictionaryArgument : key_dict,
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

}  // namespace

}  // namespace AppleScript
