// Copyright 2011 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>

#include <utility>

#include "base/apple/foundation_util.h"
#import "base/apple/scoped_objc_class_swizzler.h"
#import "chrome/browser/app_controller_mac.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_test_util.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#import "chrome/browser/ui/cocoa/applescript/apple_event_util.h"
#import "chrome/browser/ui/cocoa/applescript/bookmark_folder_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/bookmark_node_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/browsercrapplication+applescript.h"
#import "chrome/browser/ui/cocoa/applescript/constants_applescript.h"
#include "chrome/browser/ui/cocoa/applescript/error_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/profile_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/window_applescript.h"
#include "chrome/browser/ui/cocoa/test/run_loop_testing.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "testing/gtest_mac.h"
#include "ui/gfx/geometry/rect.h"

@interface AppController (BrowserCrApplicationAppleScriptTestProfileOverride)
- (Profile*)testBrowserCrApp_nullLastProfile;
- (Profile*)testBrowserCrApp_systemLastProfile;
@end

@implementation
    AppController (BrowserCrApplicationAppleScriptTestProfileOverride)
- (Profile*)testBrowserCrApp_nullLastProfile {
  return nullptr;
}

- (Profile*)testBrowserCrApp_systemLastProfile {
  return g_browser_process->profile_manager()->GetProfileByPath(
      ProfileManager::GetSystemProfilePath());
}
@end

using BrowserCrApplicationAppleScriptTest = InProcessBrowserTest;

// Create windows of different `Type`.
IN_PROC_BROWSER_TEST_F(BrowserCrApplicationAppleScriptTest, Creation) {
  // Create additional `BrowserWindowInterface*` objects of different type.
  Profile* profile = browser()->GetProfile();
  ProfileAppleScript* as_profile =
      [[ProfileAppleScript alloc] initWithProfile:profile];

  BrowserWindowInterface* b1 = CreateBrowserWindow(
      BrowserWindowCreateParams(BrowserWindowInterface::TYPE_POPUP, profile,
                                /*from_user_gesture=*/true));
  BrowserWindowInterface* b2 =
      CreateBrowserWindow(BrowserWindowCreateParams::CreateForApp(
          "Test", /*trusted_source=*/true, gfx::Rect(), profile,
          /*user_gesture=*/true));

  EXPECT_EQ(3U, [NSApp appleScriptWindows].count);
  for (WindowAppleScript* window in [NSApp appleScriptWindows]) {
    EXPECT_NSEQ(AppleScript::kWindowsProperty, window.containerProperty);
    EXPECT_NSEQ(as_profile, window.container);
  }

  // Close the additional browsers.
  b1->GetTabStripModel()->CloseAllTabs();
  b2->GetTabStripModel()->CloseAllTabs();
}

// Insert a new window.
IN_PROC_BROWSER_TEST_F(BrowserCrApplicationAppleScriptTest,
                       DISABLED_InsertWindow) {
  // Emulate what AppleScript would do when creating a new window.
  // Emulate a script like:
  //
  //   set var to make new window with properties {visible:false}
  WindowAppleScript* aWindow = [[WindowAppleScript alloc] init];
  NSString* unique_id = [aWindow.uniqueID copy];
  [aWindow setValue:@YES forKey:@"visible"];

  [NSApp insertInAppleScriptWindows:aWindow];
  chrome::testing::NSRunLoopRunAllPending();

  // Represents the window after it is added.
  WindowAppleScript* window = [NSApp appleScriptWindows][0];
  EXPECT_NSEQ(@YES, [aWindow valueForKey:@"visible"]);
  EXPECT_EQ(window.container, NSApp);
  EXPECT_NSEQ(AppleScript::kWindowsProperty, window.containerProperty);
  EXPECT_NSEQ(unique_id, window.uniqueID);
}

// Inserting and deleting windows.
IN_PROC_BROWSER_TEST_F(BrowserCrApplicationAppleScriptTest,
                       InsertAndDeleteWindows) {
  WindowAppleScript* aWindow;
  NSUInteger count;
  // Create a bunch of windows.
  for (NSUInteger i = 0; i < 5; ++i) {
    for (NSUInteger j = 0; j < 3; ++j) {
      aWindow = [[WindowAppleScript alloc] init];
      [NSApp insertInAppleScriptWindows:aWindow];
    }
    count = 3 * i + 4;
    EXPECT_EQ(count, [NSApp appleScriptWindows].count);
  }

  // Remove all the windows, just created.
  count = [NSApp appleScriptWindows].count;
  for (NSUInteger i = 0; i < 5; ++i) {
    for (NSUInteger j = 0; j < 3; ++j) {
      [NSApp removeFromAppleScriptWindowsAtIndex:0];
    }
    count = count - 3;
    EXPECT_EQ(count, [NSApp appleScriptWindows].count);
  }
}

// Out-of-bounds removal sets Error::kWrongIndex without throwing or closing
// existing windows.
IN_PROC_BROWSER_TEST_F(BrowserCrApplicationAppleScriptTest,
                       RemoveWindowOutOfBounds) {
  ASSERT_EQ(1U, [NSApp appleScriptWindows].count);

  NSScriptCommand* fake_script_command = [[NSScriptCommand alloc] init];
  AppleScript::ScopedCurrentScriptCommand scoped_current_command(
      fake_script_command);

  constexpr int kOutOfBoundsIndices[] = {-1, 1, 99};
  for (int index : kOutOfBoundsIndices) {
    SCOPED_TRACE(index);
    fake_script_command.scriptErrorNumber = 0;
    [NSApp removeFromAppleScriptWindowsAtIndex:index];
    EXPECT_EQ(std::to_underlying(AppleScript::Error::kWrongIndex),
              fake_script_command.scriptErrorNumber);
    EXPECT_EQ(1U, [NSApp appleScriptWindows].count);
  }
}

// Check for object specifier of the root scripting object.
IN_PROC_BROWSER_TEST_F(BrowserCrApplicationAppleScriptTest, ObjectSpecifier) {
  // Should always return nil to indicate its the root scripting object.
  EXPECT_EQ(nil, [NSApp objectSpecifier]);
}

// Bookmark folders at the root level.
IN_PROC_BROWSER_TEST_F(BrowserCrApplicationAppleScriptTest, BookmarkFolders) {
  NSArray* bookmark_folders = [NSApp bookmarkFolders];
  EXPECT_EQ(2U, bookmark_folders.count);

  for (BookmarkFolderAppleScript* bookmark_folder in bookmark_folders) {
    EXPECT_EQ(NSApp, bookmark_folder.container);
    EXPECT_NSEQ(AppleScript::kBookmarkFoldersProperty,
                bookmark_folder.containerProperty);
  }

  BookmarkFolderAppleScript* other_bookmarks =
      base::apple::ObjCCast<BookmarkFolderAppleScript>([NSApp otherBookmarks]);
  EXPECT_NSEQ(@"Other Bookmarks", other_bookmarks.title);
  BookmarkFolderAppleScript* bookmarks_bar =
      base::apple::ObjCCast<BookmarkFolderAppleScript>([NSApp bookmarksBar]);
  EXPECT_NSEQ(@"Bookmarks Bar", bookmarks_bar.title);
}

// Accessing root bookmark folders when no profile or no BookmarkModel is
// available must set the appropriate error and return empty/nil without
// crashing or throwing NSInvalidArgumentException.
IN_PROC_BROWSER_TEST_F(BrowserCrApplicationAppleScriptTest,
                       BookmarkFoldersWhenProfileOrModelUnavailable) {
  auto verify_unavailable = [](AppleScript::Error expected_error) {
    {
      NSScriptCommand* command = [[NSScriptCommand alloc] init];
      AppleScript::ScopedCurrentScriptCommand scoped_command(command);
      EXPECT_EQ(nullptr, AppleScript::GetLoadedBookmarkModel());
      EXPECT_EQ(std::to_underlying(expected_error), command.scriptErrorNumber);
    }
    {
      NSScriptCommand* command = [[NSScriptCommand alloc] init];
      AppleScript::ScopedCurrentScriptCommand scoped_command(command);
      EXPECT_EQ(nil, [NSApp otherBookmarks]);
      EXPECT_EQ(std::to_underlying(expected_error), command.scriptErrorNumber);
    }
    {
      NSScriptCommand* command = [[NSScriptCommand alloc] init];
      AppleScript::ScopedCurrentScriptCommand scoped_command(command);
      EXPECT_EQ(nil, [NSApp bookmarksBar]);
      EXPECT_EQ(std::to_underlying(expected_error), command.scriptErrorNumber);
    }
    {
      NSScriptCommand* command = [[NSScriptCommand alloc] init];
      AppleScript::ScopedCurrentScriptCommand scoped_command(command);
      NSArray<BookmarkFolderAppleScript*>* folders = [NSApp bookmarkFolders];
      ASSERT_TRUE(folders);
      EXPECT_EQ(0U, folders.count);
      EXPECT_EQ(std::to_underlying(expected_error), command.scriptErrorNumber);
    }
  };

  // Null lastProfile -> Error::kGetProfile.
  {
    base::apple::ScopedObjCClassSwizzler swizzler(
        [AppController class], @selector(lastProfile),
        @selector(testBrowserCrApp_nullLastProfile));
    verify_unavailable(AppleScript::Error::kGetProfile);
  }

  // System profile has no BookmarkModel -> Error::kBookmarkModelLoad.
  {
    ProfileManager* profile_manager = g_browser_process->profile_manager();
    ASSERT_TRUE(profile_manager);
    Profile& system_profile = profiles::testing::CreateProfileSync(
        profile_manager, ProfileManager::GetSystemProfilePath());
    ASSERT_EQ(nullptr,
              BookmarkModelFactory::GetForBrowserContext(&system_profile));

    base::apple::ScopedObjCClassSwizzler swizzler(
        [AppController class], @selector(lastProfile),
        @selector(testBrowserCrApp_systemLastProfile));
    verify_unavailable(AppleScript::Error::kBookmarkModelLoad);
  }
}
