// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/ui/cocoa/applescript/profile_applescript.h"

#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>

#include <string>
#include <vector>

#include "base/base64.h"
#include "base/check.h"
#include "base/files/file_path.h"
#include "base/strings/sys_string_conversions.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#import "chrome/browser/ui/cocoa/applescript/constants_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/window_applescript.h"
#include "crypto/hash.h"

@interface ProfileAppleScript ()

@property(nonatomic, readonly) ProfileAttributesEntry* profileAttributesEntry;

// Designated initializer.
- (instancetype)initWithProfilePath:(const base::FilePath&)profilePath;

@end

@implementation ProfileAppleScript {
  base::FilePath _profilePath;
}

+ (NSArray<ProfileAppleScript*>*)nonGuestProfiles {
  if (!g_browser_process || !g_browser_process->profile_manager()) {
    return @[];
  }
  std::vector<ProfileAttributesEntry*> entries =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetAllProfilesAttributesSortedForDisplay();
  NSMutableArray<ProfileAppleScript*>* result = [NSMutableArray array];
  for (ProfileAttributesEntry* entry : entries) {
    if (entry->IsOmitted()) {
      continue;
    }
    ProfileAppleScript* aProfile =
        [[ProfileAppleScript alloc] initWithProfileAttributesEntry:entry];
    [result addObject:aProfile];
  }
  return result;
}

- (instancetype)initWithProfileAttributesEntry:(ProfileAttributesEntry*)entry {
  CHECK(entry);
  if (entry->IsOmitted()) {
    return nil;
  }
  return [self initWithProfilePath:entry->GetPath()];
}

- (instancetype)initWithProfile:(Profile*)profile {
  CHECK(profile);
  if (profile->IsGuestSession()) {
    return nil;
  }

  ProfileAttributesEntry* entry =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(
              profile->GetOriginalProfile()->GetPath());
  if (!entry) {
    return nil;
  }

  return [self initWithProfileAttributesEntry:entry];
}

- (instancetype)initWithProfilePathForTesting:
    (const base::FilePath&)profilePath {
  return [self initWithProfilePath:profilePath];
}

// Designated initializer.
- (instancetype)initWithProfilePath:(const base::FilePath&)profilePath {
  CHECK(!profilePath.empty());

  if ((self = [super init])) {
    _profilePath = profilePath;

    // For the unique ID, rely on a hash of the pathname's basename, not the
    // basename itself. The reason is that the basenames are generated as
    // "Default", "Profile 1", "Profile 2", etc, while the default names of
    // profiles are "Profile 1", "Profile 2", "Profile 3", etc. Because these
    // don't match, and it would be easy to get confused why profile ID "Profile
    // 1" has a name "Profile 2", make the ID unreadable.
    auto hashBytes = crypto::hash::Sha256(_profilePath.BaseName().value());
    self.uniqueID =
        base::SysUTF8ToNSString(base::Base64Encode(hashBytes).substr(0, 8));
    [self setContainer:NSApp property:AppleScript::kProfilesProperty];
  }
  return self;
}

- (const base::FilePath&)profilePath {
  return _profilePath;
}

- (ProfileAttributesEntry*)profileAttributesEntry {
  if (!g_browser_process || !g_browser_process->profile_manager()) {
    return nullptr;
  }
  return g_browser_process->profile_manager()
      ->GetProfileAttributesStorage()
      .GetProfileAttributesWithPath(_profilePath);
}

- (NSString*)name {
  if (ProfileAttributesEntry* entry = self.profileAttributesEntry) {
    return base::SysUTF16ToNSString(entry->GetName());
  }
  return base::SysUTF8ToNSString(_profilePath.BaseName().AsUTF8Unsafe());
}

- (NSString*)email {
  ProfileAttributesEntry* entry = self.profileAttributesEntry;
  if (!entry) {
    return nil;
  }

  std::u16string name = entry->GetUserName();
  if (!name.empty()) {
    return base::SysUTF16ToNSString(name);
  }
  return nil;
}

- (NSArray<WindowAppleScript*>*)appleScriptWindows {
  return AppleScript::GetWindowsForContainer(_profilePath);
}

- (void)insertInAppleScriptWindows:(WindowAppleScript*)aWindow {
  // AppleScript has already created the window object, so no work needs to be
  // done.
}

- (void)insertInAppleScriptWindows:(WindowAppleScript*)aWindow
                           atIndex:(int)index {
  // AppleScript has already created the window object, so move it to the
  // correct index. Note that while AppleScript is 1-based, this call is
  // scripting KVC, so that offset has already been handled and the index passed
  // in is 0-based.
  AppleScript::InsertWindowInContainerAtIndex(aWindow, index, _profilePath);
}

- (void)removeFromAppleScriptWindowsAtIndex:(int)index {
  // Invoked by `NSDeleteCommand` (e.g. `delete window 1 of profile ...`). Note
  // that while AppleScript is 1-based, this call is scripting KVC, so that
  // offset has already been handled and the index passed in is 0-based.
  AppleScript::RemoveWindowFromContainerAtIndex(index, _profilePath);
}

@end
