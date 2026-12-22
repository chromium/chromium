// Copyright 2011 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/ui/cocoa/applescript/bookmark_item_applescript.h"

#import <Foundation/Foundation.h>

#include <utility>

#import "base/apple/scoped_objc_class_swizzler.h"
#include "base/strings/sys_string_conversions.h"
#import "chrome/browser/app_controller_mac.h"
#include "chrome/browser/profiles/profile.h"
#import "chrome/browser/ui/cocoa/applescript/apple_event_util.h"
#import "chrome/browser/ui/cocoa/applescript/bookmark_applescript_test_utils.h"
#include "chrome/browser/ui/cocoa/applescript/error_applescript.h"
#include "chrome/common/pref_names.h"
#include "components/prefs/pref_service.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#include "url/gurl.h"

using BookmarkItemAppleScriptTest = BookmarkAppleScriptTest;

@interface AppController (BookmarkItemAppleScriptTestNullProfile)
- (Profile*)testBookmarkItem_nullLastProfile;
@end

@implementation AppController (BookmarkItemAppleScriptTestNullProfile)
- (Profile*)testBookmarkItem_nullLastProfile {
  return nullptr;
}
@end

namespace AppleScript {

namespace {

// Set and get title.
IN_PROC_BROWSER_TEST_F(BookmarkItemAppleScriptTest, GetAndSetTitle) {
  NSArray* bookmark_items = bookmark_bar_.bookmarkItems;
  BookmarkItemAppleScript* item1 = bookmark_items[0];
  item1.title = @"Foo";
  EXPECT_NSEQ(@"Foo", item1.title);
}

// Set and get URL.
IN_PROC_BROWSER_TEST_F(BookmarkItemAppleScriptTest, GetAndSetURL) {
  NSArray* bookmark_items = bookmark_bar_.bookmarkItems;
  BookmarkItemAppleScript* item1 = bookmark_items[0];
  item1.URL = @"http://foo-bar.org";
  EXPECT_EQ(GURL("http://foo-bar.org"),
            GURL(base::SysNSStringToUTF8(item1.URL)));

  // If scripter enters invalid URL.
  NSScriptCommand* fake_script_command = [[NSScriptCommand alloc] init];
  ScopedCurrentScriptCommand scoped_current_command(fake_script_command);
  item1.URL = @"invalid-url.org";
  EXPECT_EQ(std::to_underlying(Error::kInvalidURL),
            fake_script_command.scriptErrorNumber);
}

// Creating bookmarks with javascript: URLs is controlled by a preference.
IN_PROC_BROWSER_TEST_F(BookmarkItemAppleScriptTest, GetAndSetJavascriptURL) {
  PrefService* prefs = profile()->GetPrefs();
  prefs->SetBoolean(prefs::kAllowJavascriptAppleEvents, false);

  NSArray* bookmark_items = bookmark_bar_.bookmarkItems;
  BookmarkItemAppleScript* item1 = bookmark_items[0];
  NSString* original_url = [item1.URL copy];

  NSScriptCommand* fake_script_command = [[NSScriptCommand alloc] init];
  ScopedCurrentScriptCommand scoped_current_command(fake_script_command);
  item1.URL = @"javascript:alert('hi');";
  EXPECT_EQ(std::to_underlying(Error::kJavaScriptUnsupported),
            fake_script_command.scriptErrorNumber);
  EXPECT_NSEQ(original_url, item1.URL);

  prefs->SetBoolean(prefs::kAllowJavascriptAppleEvents, true);
  item1.URL = @"javascript:alert('hi');";
  EXPECT_EQ(GURL("javascript:alert('hi');"),
            GURL(base::SysNSStringToUTF8(item1.URL)));
}

// Accessing or mutating a bookmark node when `lastProfile` is null must report
// Error::kGetProfile instead of crashing.
IN_PROC_BROWSER_TEST_F(BookmarkItemAppleScriptTest,
                       NullLastProfileDoesNotCrash) {
  BookmarkItemAppleScript* item1 = bookmark_bar_.bookmarkItems[0];
  ASSERT_TRUE(item1);

  base::apple::ScopedObjCClassSwizzler swizzler(
      [AppController class], @selector(lastProfile),
      @selector(testBookmarkItem_nullLastProfile));

  auto expect_get_profile_error = [](void (^block)()) {
    NSScriptCommand* fake_script_command = [[NSScriptCommand alloc] init];
    ScopedCurrentScriptCommand scoped_current_command(fake_script_command);
    block();
    EXPECT_EQ(std::to_underlying(Error::kGetProfile),
              fake_script_command.scriptErrorNumber);
  };

  expect_get_profile_error(^{
    EXPECT_EQ(nullptr, item1.bookmarkModel);
  });
  expect_get_profile_error(^{
    EXPECT_EQ(nullptr, item1.bookmarkNode);
  });
  expect_get_profile_error(^{
    EXPECT_EQ(nil, item1.index);
  });
  expect_get_profile_error(^{
    item1.URL = @"https://example.com/";
  });
  expect_get_profile_error(^{
    item1.URL = @"javascript:alert('hi');";
  });
  expect_get_profile_error(^{
    item1.title = @"New Title";
  });
}

}  // namespace

}  // namespace AppleScript
