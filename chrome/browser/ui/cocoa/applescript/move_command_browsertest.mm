// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/ui/cocoa/applescript/move_command.h"

#include <Carbon/Carbon.h>
#import <Foundation/Foundation.h>

#include <vector>

#import "base/apple/foundation_util.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#import "chrome/browser/ui/cocoa/applescript/applescript_test_utils.h"
#import "chrome/browser/ui/cocoa/applescript/constants_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/tab_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/window_applescript.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

namespace AppleScript {

namespace {

using MoveCommandAppleScriptTest = InProcessBrowserTest;

// Helper for building a `typeInsertionLoc` descriptor (e.g. `before`, `after`,
// `beginning`, `end` of `object_descriptor`).
NSAppleEventDescriptor* MakeInsertionLocationDescriptor(
    NSAppleEventDescriptor* object_descriptor,
    OSType position) {
  NSAppleEventDescriptor* record = [NSAppleEventDescriptor recordDescriptor];
  [record setDescriptor:object_descriptor forKeyword:keyAEObject];
  [record setDescriptor:[NSAppleEventDescriptor descriptorWithEnumCode:position]
             forKeyword:keyAEPosition];
  return [record coerceToDescriptorType:typeInsertionLoc];
}

struct MoveEventResult {
  NSAppleEventDescriptor* descriptor = nil;
  int error_number = -1;
  NSString* error_string = nil;
};

// Dispatches a raw AppleScript `move` Apple event and returns the reply's
// direct object descriptor and error details.
MoveEventResult ExecuteMoveEvent(NSAppleEventDescriptor* direct_object,
                                 NSAppleEventDescriptor* to_location) {
  NSAppleEventDescriptor* event =
      [NSAppleEventDescriptor appleEventWithEventClass:kAECoreSuite
                                               eventID:kAEMove
                                      targetDescriptor:nil
                                              returnID:kAutoGenerateReturnID
                                         transactionID:kAnyTransactionID];
  if (direct_object) {
    [event setParamDescriptor:direct_object forKeyword:keyDirectObject];
  }
  if (to_location) {
    [event setParamDescriptor:to_location forKeyword:keyAEInsertHere];
  }

  MoveEventResult result;
  NSAppleEventDescriptor* reply = DispatchAppleEvent(event);
  if (!reply) {
    return result;
  }
  NSAppleEventDescriptor* err_desc =
      [reply paramDescriptorForKeyword:keyErrorNumber];
  result.error_number = err_desc ? err_desc.int32Value : 0;
  NSAppleEventDescriptor* err_str_desc =
      [reply paramDescriptorForKeyword:keyErrorString];
  result.error_string = err_str_desc ? err_str_desc.stringValue : nil;
  result.descriptor = [reply paramDescriptorForKeyword:keyDirectObject];
  return result;
}

TabAppleScript* ResolveTabFromDescriptor(NSAppleEventDescriptor* desc) {
  if (!desc || desc.descriptorType != typeObjectSpecifier) {
    return nil;
  }
  NSScriptObjectSpecifier* spec =
      [NSScriptObjectSpecifier objectSpecifierWithDescriptor:desc];
  if (!spec) {
    return nil;
  }
  return base::apple::ObjCCast<TabAppleScript>(
      spec.objectsByEvaluatingSpecifier);
}

NSIndexSpecifier* MakeTabIndexSpecifier(WindowAppleScript* window,
                                        NSInteger index) {
  NSScriptObjectSpecifier* window_spec = window.objectSpecifier;
  return [[NSIndexSpecifier alloc]
      initWithContainerClassDescription:window_spec.keyClassDescription
                     containerSpecifier:window_spec
                                    key:AppleScript::kTabsProperty
                                  index:index];
}

NSPropertySpecifier* MakeTabsPropertySpecifier(WindowAppleScript* window) {
  NSScriptObjectSpecifier* window_spec = window.objectSpecifier;
  return [[NSPropertySpecifier alloc]
      initWithContainerClassDescription:window_spec.keyClassDescription
                     containerSpecifier:window_spec
                                    key:AppleScript::kTabsProperty];
}

NSPropertySpecifier* MakeActiveTabSpecifier(WindowAppleScript* window) {
  NSScriptObjectSpecifier* window_spec = window.objectSpecifier;
  return [[NSPropertySpecifier alloc]
      initWithContainerClassDescription:window_spec.keyClassDescription
                     containerSpecifier:window_spec
                                    key:@"activeTab"];
}

std::vector<content::WebContents*> GetTabWebContentsOrder(
    BrowserWindowInterface* browser) {
  TabStripModel* tab_strip = browser->GetTabStripModel();
  std::vector<content::WebContents*> contents;
  contents.reserve(tab_strip->count());
  for (int i = 0; i < tab_strip->count(); ++i) {
    contents.push_back(tab_strip->GetWebContentsAt(i));
  }
  return contents;
}

IN_PROC_BROWSER_TEST_F(MoveCommandAppleScriptTest, MoveWithinWindow) {
  ASSERT_TRUE(EnsureAppleScriptSuiteLoaded());
  ASSERT_TRUE(embedded_test_server()->Start());

  // Verify the SDEF metadata for `move`.
  NSScriptCommandDescription* move_desc =
      [NSScriptSuiteRegistry.sharedScriptSuiteRegistry
          commandDescriptionWithAppleEventClass:kAECoreSuite
                              andAppleEventCode:kAEMove];
  ASSERT_TRUE(move_desc);
  EXPECT_NSEQ(@"ChromeMoveCommand", move_desc.commandClassName);
  EXPECT_EQ(FourCharCode{keyAEInsertHere},
            [move_desc appleEventCodeForArgumentWithName:@"ToLocation"]);

  const GURL url1 = embedded_test_server()->GetURL("/title1.html");
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  const GURL url3 = embedded_test_server()->GetURL("/title3.html");

  // Create 4 tabs [A, B, C, D], give B navigation history + JS state, and keep
  // C active so we can verify moving other tabs preserves the active tab.
  content::WebContents* tab_a =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(tab_a, url1));

  content::WebContents* tab_b =
      chrome::AddSelectedTabWithURL(browser(), url1, ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(tab_b));
  ASSERT_TRUE(content::NavigateToURL(tab_b, url2));
  ASSERT_TRUE(tab_b->GetController().CanGoBack());
  ASSERT_TRUE(content::ExecJs(tab_b, "window.__moveState = 'preserved';"));

  content::WebContents* tab_c =
      chrome::AddSelectedTabWithURL(browser(), url3, ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(tab_c));

  content::WebContents* tab_d = chrome::AddSelectedTabWithURL(
      browser(), GURL("about:blank"), ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(tab_d));

  browser()->GetTabStripModel()->ActivateTabAt(2);
  ASSERT_EQ(tab_c, browser()->GetTabStripModel()->GetActiveWebContents());

  WindowAppleScript* window =
      [[WindowAppleScript alloc] initWithBrowser:browser()];
  ASSERT_EQ(4u, window.tabs.count);
  NSString* tab_b_id = [window.tabs[1].uniqueID copy];

  // `move tab 2 of window 1 to before tab 4 of window 1`:
  // [A, B, C, D] -> [A, C, B, D].
  {
    MoveEventResult result = ExecuteMoveEvent(
        MakeTabIndexSpecifier(window, 1).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabIndexSpecifier(window, 3).descriptor, kAEBefore));
    ASSERT_EQ(0, result.error_number);
    EXPECT_EQ((std::vector<content::WebContents*>{tab_a, tab_c, tab_b, tab_d}),
              GetTabWebContentsOrder(browser()));
    EXPECT_EQ(tab_c, browser()->GetTabStripModel()->GetActiveWebContents());
    EXPECT_TRUE(tab_b->GetController().CanGoBack());
    EXPECT_EQ("preserved", content::EvalJs(tab_b, "window.__moveState"));

    TabAppleScript* moved = ResolveTabFromDescriptor(result.descriptor);
    ASSERT_TRUE(moved);
    EXPECT_NSEQ(tab_b_id, moved.uniqueID);
    EXPECT_NSEQ(window, moved.window);
    EXPECT_NSEQ(@3, moved.index);
  }

  // `move active tab of window 1 to before tab 1 of window 1`:
  // [A, C, B, D] -> [C, A, B, D].
  {
    MoveEventResult result = ExecuteMoveEvent(
        MakeActiveTabSpecifier(window).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabIndexSpecifier(window, 0).descriptor, kAEBefore));
    ASSERT_EQ(0, result.error_number);
    EXPECT_EQ((std::vector<content::WebContents*>{tab_c, tab_a, tab_b, tab_d}),
              GetTabWebContentsOrder(browser()));
    EXPECT_EQ(tab_c, browser()->GetTabStripModel()->GetActiveWebContents());
    TabAppleScript* moved = ResolveTabFromDescriptor(result.descriptor);
    ASSERT_TRUE(moved);
    EXPECT_EQ(tab_c, moved.webContents);
    EXPECT_NSEQ(@1, moved.index);
  }

  // `move tab 1 of window 1 to after tab 3 of window 1`:
  // [C, A, B, D] -> [A, B, C, D].
  {
    MoveEventResult result = ExecuteMoveEvent(
        MakeTabIndexSpecifier(window, 0).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabIndexSpecifier(window, 2).descriptor, kAEAfter));
    ASSERT_EQ(0, result.error_number);
    EXPECT_EQ((std::vector<content::WebContents*>{tab_a, tab_b, tab_c, tab_d}),
              GetTabWebContentsOrder(browser()));
    TabAppleScript* moved = ResolveTabFromDescriptor(result.descriptor);
    ASSERT_TRUE(moved);
    EXPECT_EQ(tab_c, moved.webContents);
    EXPECT_NSEQ(@3, moved.index);
  }

  // `move tab 1 of window 1 to end of tabs of window 1`:
  // [A, B, C, D] -> [B, C, D, A].
  {
    MoveEventResult result = ExecuteMoveEvent(
        MakeTabIndexSpecifier(window, 0).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabsPropertySpecifier(window).descriptor, kAEEnd));
    ASSERT_EQ(0, result.error_number);
    EXPECT_EQ((std::vector<content::WebContents*>{tab_b, tab_c, tab_d, tab_a}),
              GetTabWebContentsOrder(browser()));
    TabAppleScript* moved = ResolveTabFromDescriptor(result.descriptor);
    ASSERT_TRUE(moved);
    EXPECT_EQ(tab_a, moved.webContents);
    EXPECT_NSEQ(@4, moved.index);
  }

  // `move tab 4 of window 1 to beginning of tabs of window 1`:
  // [B, C, D, A] -> [A, B, C, D].
  {
    MoveEventResult result = ExecuteMoveEvent(
        MakeTabIndexSpecifier(window, 3).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabsPropertySpecifier(window).descriptor, kAEBeginning));
    ASSERT_EQ(0, result.error_number);
    EXPECT_EQ((std::vector<content::WebContents*>{tab_a, tab_b, tab_c, tab_d}),
              GetTabWebContentsOrder(browser()));
    TabAppleScript* moved = ResolveTabFromDescriptor(result.descriptor);
    ASSERT_TRUE(moved);
    EXPECT_EQ(tab_a, moved.webContents);
    EXPECT_NSEQ(@1, moved.index);
  }

  // `end of window 1` and `beginning of window 1` (implicit `tabs` key).
  {
    MoveEventResult result =
        ExecuteMoveEvent(MakeTabIndexSpecifier(window, 0).descriptor,
                         MakeInsertionLocationDescriptor(
                             window.objectSpecifier.descriptor, kAEEnd));
    ASSERT_EQ(0, result.error_number);
    EXPECT_EQ((std::vector<content::WebContents*>{tab_b, tab_c, tab_d, tab_a}),
              GetTabWebContentsOrder(browser()));

    result =
        ExecuteMoveEvent(MakeTabIndexSpecifier(window, 3).descriptor,
                         MakeInsertionLocationDescriptor(
                             window.objectSpecifier.descriptor, kAEBeginning));
    ASSERT_EQ(0, result.error_number);
    EXPECT_EQ((std::vector<content::WebContents*>{tab_a, tab_b, tab_c, tab_d}),
              GetTabWebContentsOrder(browser()));
  }

  // `before active tab of window 1` and `after active tab of window 1` (anchor
  // is a to-one property specifier, active tab is C at index 2).
  {
    MoveEventResult result = ExecuteMoveEvent(
        MakeTabIndexSpecifier(window, 3).descriptor,
        MakeInsertionLocationDescriptor(
            MakeActiveTabSpecifier(window).descriptor, kAEBefore));
    ASSERT_EQ(0, result.error_number);
    EXPECT_EQ((std::vector<content::WebContents*>{tab_a, tab_b, tab_d, tab_c}),
              GetTabWebContentsOrder(browser()));

    result = ExecuteMoveEvent(
        MakeTabIndexSpecifier(window, 2).descriptor,
        MakeInsertionLocationDescriptor(
            MakeActiveTabSpecifier(window).descriptor, kAEAfter));
    ASSERT_EQ(0, result.error_number);
    EXPECT_EQ((std::vector<content::WebContents*>{tab_a, tab_b, tab_c, tab_d}),
              GetTabWebContentsOrder(browser()));
  }

  // No-op moves (`before tab 2` and `after tab 2` for tab 2) succeed and return
  // the tab specifier unchanged.
  for (OSType pos : {OSType{kAEBefore}, OSType{kAEAfter}}) {
    MoveEventResult result =
        ExecuteMoveEvent(MakeTabIndexSpecifier(window, 1).descriptor,
                         MakeInsertionLocationDescriptor(
                             MakeTabIndexSpecifier(window, 1).descriptor, pos));
    ASSERT_EQ(0, result.error_number);
    EXPECT_EQ((std::vector<content::WebContents*>{tab_a, tab_b, tab_c, tab_d}),
              GetTabWebContentsOrder(browser()));
    TabAppleScript* moved = ResolveTabFromDescriptor(result.descriptor);
    ASSERT_TRUE(moved);
    EXPECT_EQ(tab_b, moved.webContents);
    EXPECT_NSEQ(@2, moved.index);
  }
}

}  // namespace

}  // namespace AppleScript
