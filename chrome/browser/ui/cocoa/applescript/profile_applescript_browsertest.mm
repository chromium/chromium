// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/ui/cocoa/applescript/profile_applescript.h"

#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>

#include <utility>

#include "base/base64.h"
#include "base/files/file_path.h"
#include "base/strings/sys_string_conversions.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_test_util.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#import "chrome/browser/ui/cocoa/applescript/apple_event_util.h"
#import "chrome/browser/ui/cocoa/applescript/browsercrapplication+applescript.h"
#import "chrome/browser/ui/cocoa/applescript/constants_applescript.h"
#include "chrome/browser/ui/cocoa/applescript/error_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/window_applescript.h"
#include "chrome/browser/ui/cocoa/test/run_loop_testing.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "content/public/test/browser_test.h"
#include "crypto/hash.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#include "ui/base/base_window.h"

namespace AppleScript {

using ProfileAppleScriptTest = InProcessBrowserTest;

// Test profile enumeration in application.
IN_PROC_BROWSER_TEST_F(ProfileAppleScriptTest, ProfileList) {
  ProfileManager* profile_manager = g_browser_process->profile_manager();
  ASSERT_TRUE(profile_manager);

  NSArray<ProfileAppleScript*>* profiles = [NSApp appleScriptProfiles];
  EXPECT_GE(profiles.count, 1U);

  ProfileAppleScript* default_profile = profiles[0];
  EXPECT_EQ(NSApp, default_profile.container);
  EXPECT_NSEQ(AppleScript::kProfilesProperty,
              default_profile.containerProperty);

  // Create a second profile.
  Profile& second_profile = profiles::testing::CreateProfileSync(
      profile_manager, profile_manager->GenerateNextProfileDirectoryPath());
  ProfileAttributesEntry* entry2 =
      profile_manager->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(second_profile.GetPath());
  ASSERT_TRUE(entry2);
  entry2->SetLocalProfileName(u"Second Profile", /*is_default_name=*/false);

  profiles = [NSApp appleScriptProfiles];
  EXPECT_EQ(2U, profiles.count);

  // Verify omitted profile is filtered out.
  entry2->SetIsEphemeral(true);
  entry2->SetIsOmitted(true);
  profiles = [NSApp appleScriptProfiles];
  EXPECT_EQ(1U, profiles.count);

  entry2->SetIsOmitted(false);
  entry2->SetIsEphemeral(false);
  profiles = [NSApp appleScriptProfiles];
  EXPECT_EQ(2U, profiles.count);
}

// Test profile properties (id, name, email).
IN_PROC_BROWSER_TEST_F(ProfileAppleScriptTest, ProfileProperties) {
  Profile* profile = browser()->GetProfile();
  ProfileManager* profile_manager = g_browser_process->profile_manager();
  ASSERT_TRUE(profile_manager);

  ProfileAttributesEntry* entry =
      profile_manager->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(profile->GetPath());
  ASSERT_TRUE(entry);

  ProfileAppleScript* as_profile =
      [[ProfileAppleScript alloc] initWithProfileAttributesEntry:entry];
  EXPECT_TRUE(as_profile);
  auto hash_bytes = crypto::hash::Sha256(profile->GetBaseName().value());
  EXPECT_TRUE([base::SysUTF8ToNSString(base::Base64Encode(hash_bytes))
      hasPrefix:as_profile.uniqueID]);
  EXPECT_NSEQ(base::SysUTF16ToNSString(entry->GetName()), as_profile.name);

  entry->SetLocalProfileName(u"Custom Profile Name", /*is_default_name=*/false);
  EXPECT_NSEQ(@"Custom Profile Name", as_profile.name);

  // Email is nil ('missing value' in AppleScript) for unsigned-in profiles.
  EXPECT_FALSE(as_profile.email);

  entry->SetAuthInfo(GaiaId("gaia_id"), u"user@example.com",
                     /*is_consented_primary_account=*/false);
  EXPECT_NSEQ(@"user@example.com", as_profile.email);
}

// Test per-profile windows collection.
IN_PROC_BROWSER_TEST_F(ProfileAppleScriptTest, ProfileWindows) {
  ProfileManager* profile_manager = g_browser_process->profile_manager();
  ASSERT_TRUE(profile_manager);

  Profile* first_profile = browser()->GetProfile();
  Profile& second_profile = profiles::testing::CreateProfileSync(
      profile_manager, profile_manager->GenerateNextProfileDirectoryPath());

  ProfileAppleScript* as_profile1 =
      [[ProfileAppleScript alloc] initWithProfile:first_profile];
  ProfileAppleScript* as_profile2 =
      [[ProfileAppleScript alloc] initWithProfile:&second_profile];

  EXPECT_EQ(1U, as_profile1.appleScriptWindows.count);
  EXPECT_EQ(0U, as_profile2.appleScriptWindows.count);

  for (WindowAppleScript* window in as_profile1.appleScriptWindows) {
    EXPECT_NSEQ(as_profile1, window.container);
    EXPECT_NSEQ(AppleScript::kWindowsProperty, window.containerProperty);
  }

  // Create a window for the second profile.
  BrowserWindowInterface* browser2 = CreateBrowserWindowForTesting(
      BrowserWindowCreateParams(&second_profile, /*from_user_gesture=*/false));
  browser2->GetWindow()->Show();

  EXPECT_EQ(1U, as_profile1.appleScriptWindows.count);
  EXPECT_EQ(1U, as_profile2.appleScriptWindows.count);

  for (WindowAppleScript* window in as_profile2.appleScriptWindows) {
    EXPECT_NSEQ(as_profile2, window.container);
    EXPECT_NSEQ(AppleScript::kWindowsProperty, window.containerProperty);
  }

  browser2->GetTabStripModel()->CloseAllTabs();
}

// Test 0-based positional window insertion and out-of-bounds error handling.
IN_PROC_BROWSER_TEST_F(ProfileAppleScriptTest, InsertWindowAtPosition) {
  ProfileManager* profile_manager = g_browser_process->profile_manager();
  ASSERT_TRUE(profile_manager);

  Profile& second_profile = profiles::testing::CreateProfileSync(
      profile_manager, profile_manager->GenerateNextProfileDirectoryPath());
  ProfileAppleScript* as_profile2 =
      [[ProfileAppleScript alloc] initWithProfile:&second_profile];

  WindowAppleScript* w1 =
      [[WindowAppleScript alloc] initWithProfile:&second_profile];
  ASSERT_TRUE(w1);
  [as_profile2 insertInAppleScriptWindows:w1];
  EXPECT_EQ(1U, as_profile2.appleScriptWindows.count);
  EXPECT_NSEQ(w1, as_profile2.appleScriptWindows[0]);

  // Append at 0-based index == count (1).
  WindowAppleScript* w2 =
      [[WindowAppleScript alloc] initWithProfile:&second_profile];
  ASSERT_TRUE(w2);
  [as_profile2 insertInAppleScriptWindows:w2 atIndex:1];
  EXPECT_EQ(2U, as_profile2.appleScriptWindows.count);
  EXPECT_NSEQ(w1, as_profile2.appleScriptWindows[0]);
  EXPECT_NSEQ(w2, as_profile2.appleScriptWindows[1]);

  // Prepend at 0-based index == 0.
  WindowAppleScript* w3 =
      [[WindowAppleScript alloc] initWithProfile:&second_profile];
  ASSERT_TRUE(w3);
  [as_profile2 insertInAppleScriptWindows:w3 atIndex:0];
  EXPECT_EQ(3U, as_profile2.appleScriptWindows.count);
  EXPECT_NSEQ(w3, as_profile2.appleScriptWindows[0]);

  // Out-of-bounds index sets Error::kWrongIndex.
  NSScriptCommand* fake_script_command = [[NSScriptCommand alloc] init];
  ScopedCurrentScriptCommand scoped_current_command(fake_script_command);
  [as_profile2 insertInAppleScriptWindows:w3 atIndex:99];
  EXPECT_EQ(std::to_underlying(AppleScript::Error::kWrongIndex),
            fake_script_command.scriptErrorNumber);

  for (WindowAppleScript* window in as_profile2.appleScriptWindows) {
    [window handlesCloseScriptCommand:nil];
  }
  chrome::testing::NSRunLoopRunAllPending();
}

// Test 0-based profile-scoped window removal and out-of-bounds error handling.
IN_PROC_BROWSER_TEST_F(ProfileAppleScriptTest, RemoveWindowAtPosition) {
  ProfileManager* profile_manager = g_browser_process->profile_manager();
  ASSERT_TRUE(profile_manager);

  Profile* first_profile = browser()->GetProfile();
  Profile& second_profile = profiles::testing::CreateProfileSync(
      profile_manager, profile_manager->GenerateNextProfileDirectoryPath());

  ProfileAppleScript* as_profile1 =
      [[ProfileAppleScript alloc] initWithProfile:first_profile];
  ProfileAppleScript* as_profile2 =
      [[ProfileAppleScript alloc] initWithProfile:&second_profile];
  ASSERT_EQ(1U, as_profile1.appleScriptWindows.count);
  ASSERT_EQ(0U, as_profile2.appleScriptWindows.count);

  NSScriptCommand* fake_script_command = [[NSScriptCommand alloc] init];
  ScopedCurrentScriptCommand scoped_current_command(fake_script_command);

  // Out-of-bounds indices on an empty profile set Error::kWrongIndex without
  // throwing or affecting other profiles.
  constexpr int kEmptyProfileOutOfBoundsIndices[] = {0, -1};
  for (int index : kEmptyProfileOutOfBoundsIndices) {
    SCOPED_TRACE(index);
    fake_script_command.scriptErrorNumber = 0;
    [as_profile2 removeFromAppleScriptWindowsAtIndex:index];
    EXPECT_EQ(std::to_underlying(AppleScript::Error::kWrongIndex),
              fake_script_command.scriptErrorNumber);
    EXPECT_EQ(0U, as_profile2.appleScriptWindows.count);
    EXPECT_EQ(1U, as_profile1.appleScriptWindows.count);
  }

  // Create two windows in the second profile.
  WindowAppleScript* w1 =
      [[WindowAppleScript alloc] initWithProfile:&second_profile];
  ASSERT_TRUE(w1);
  WindowAppleScript* w2 =
      [[WindowAppleScript alloc] initWithProfile:&second_profile];
  ASSERT_TRUE(w2);
  ASSERT_EQ(2U, as_profile2.appleScriptWindows.count);
  ASSERT_EQ(1U, as_profile1.appleScriptWindows.count);

  // Out-of-bounds indices on a non-empty profile set Error::kWrongIndex
  // without throwing or closing any windows.
  constexpr int kOutOfBoundsIndices[] = {-1, 2, 99};
  for (int index : kOutOfBoundsIndices) {
    SCOPED_TRACE(index);
    fake_script_command.scriptErrorNumber = 0;
    [as_profile2 removeFromAppleScriptWindowsAtIndex:index];
    EXPECT_EQ(std::to_underlying(AppleScript::Error::kWrongIndex),
              fake_script_command.scriptErrorNumber);
    EXPECT_EQ(2U, as_profile2.appleScriptWindows.count);
    EXPECT_EQ(1U, as_profile1.appleScriptWindows.count);
  }

  // In-bounds removal closes only windows belonging to the target profile.
  fake_script_command.scriptErrorNumber = 0;
  [as_profile2 removeFromAppleScriptWindowsAtIndex:0];
  EXPECT_EQ(0, fake_script_command.scriptErrorNumber);
  EXPECT_EQ(1U, as_profile2.appleScriptWindows.count);
  EXPECT_EQ(1U, as_profile1.appleScriptWindows.count);

  fake_script_command.scriptErrorNumber = 0;
  [as_profile2 removeFromAppleScriptWindowsAtIndex:0];
  EXPECT_EQ(0, fake_script_command.scriptErrorNumber);
  EXPECT_EQ(0U, as_profile2.appleScriptWindows.count);
  EXPECT_EQ(1U, as_profile1.appleScriptWindows.count);

  chrome::testing::NSRunLoopRunAllPending();
}

}  // namespace AppleScript
