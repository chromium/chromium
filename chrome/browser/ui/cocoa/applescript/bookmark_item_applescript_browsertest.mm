// Copyright 2011 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/ui/cocoa/applescript/bookmark_item_applescript.h"

#import <Foundation/Foundation.h>

#include <utility>

#include "base/strings/sys_string_conversions.h"
#include "chrome/browser/profiles/profile.h"
#import "chrome/browser/ui/cocoa/applescript/applescript_test_utils.h"
#import "chrome/browser/ui/cocoa/applescript/bookmark_applescript_test_utils.h"
#include "chrome/browser/ui/cocoa/applescript/error_applescript.h"
#include "chrome/common/pref_names.h"
#include "components/prefs/pref_service.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#include "url/gurl.h"

using BookmarkItemAppleScriptTest = BookmarkAppleScriptTest;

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
  EXPECT_EQ(std::to_underlying(Error::kInvalidURL),
            RunWithScriptCommand([&] { item1.URL = @"invalid-url.org"; }));
}

// Creating bookmarks with javascript: URLs is controlled by a preference.
IN_PROC_BROWSER_TEST_F(BookmarkItemAppleScriptTest, GetAndSetJavascriptURL) {
  PrefService* prefs = profile()->GetPrefs();
  prefs->SetBoolean(prefs::kAllowJavascriptAppleEvents, false);

  NSArray* bookmark_items = bookmark_bar_.bookmarkItems;
  BookmarkItemAppleScript* item1 = bookmark_items[0];
  NSString* original_url = [item1.URL copy];

  EXPECT_EQ(
      std::to_underlying(Error::kJavaScriptUnsupported),
      RunWithScriptCommand([&] { item1.URL = @"javascript:alert('hi');"; }));
  EXPECT_NSEQ(original_url, item1.URL);

  prefs->SetBoolean(prefs::kAllowJavascriptAppleEvents, true);
  EXPECT_EQ(
      0, RunWithScriptCommand([&] { item1.URL = @"javascript:alert('hi');"; }));
  EXPECT_EQ(GURL("javascript:alert('hi');"),
            GURL(base::SysNSStringToUTF8(item1.URL)));
}

// Accessing or mutating a bookmark node when `lastProfile` is null must report
// Error::kGetProfile instead of crashing.
IN_PROC_BROWSER_TEST_F(BookmarkItemAppleScriptTest,
                       NullLastProfileDoesNotCrash) {
  BookmarkItemAppleScript* item1 = bookmark_bar_.bookmarkItems[0];
  ASSERT_TRUE(item1);

  ScopedLastProfileOverride null_profile(nullptr);

  const int expected = std::to_underlying(Error::kGetProfile);
  EXPECT_EQ(expected, RunWithScriptCommand(
                          [&] { EXPECT_EQ(nullptr, item1.bookmarkModel); }));
  EXPECT_EQ(expected, RunWithScriptCommand(
                          [&] { EXPECT_EQ(nullptr, item1.bookmarkNode); }));
  EXPECT_EQ(expected,
            RunWithScriptCommand([&] { EXPECT_EQ(nil, item1.index); }));
  EXPECT_EQ(expected,
            RunWithScriptCommand([&] { item1.URL = @"https://example.com/"; }));
  EXPECT_EQ(expected, RunWithScriptCommand(
                          [&] { item1.URL = @"javascript:alert('hi');"; }));
  EXPECT_EQ(expected,
            RunWithScriptCommand([&] { item1.title = @"New Title"; }));
}

}  // namespace

}  // namespace AppleScript
