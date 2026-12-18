// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/ui/cocoa/applescript/move_command.h"

#import <AppKit/AppKit.h>
#include <Carbon/Carbon.h>
#import <Foundation/Foundation.h>

#include <optional>
#include <string>
#include <utility>
#include <vector>

#import "base/apple/foundation_util.h"
#include "base/strings/sys_string_conversions.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_test_util.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#import "chrome/browser/ui/cocoa/applescript/applescript_test_utils.h"
#import "chrome/browser/ui/cocoa/applescript/bookmark_folder_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/browsercrapplication+applescript.h"
#import "chrome/browser/ui/cocoa/applescript/constants_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/error_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/tab_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/window_applescript.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_muted_utils.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/tab_groups/tab_group_id.h"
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

NSArray<TabAppleScript*>* ResolveTabListFromDescriptor(
    NSAppleEventDescriptor* desc) {
  if (!desc || desc.descriptorType != typeAEList) {
    return nil;
  }
  NSMutableArray<TabAppleScript*>* tabs =
      [NSMutableArray arrayWithCapacity:desc.numberOfItems];
  for (NSInteger i = 1; i <= desc.numberOfItems; ++i) {
    TabAppleScript* tab = ResolveTabFromDescriptor([desc descriptorAtIndex:i]);
    if (!tab) {
      return nil;
    }
    [tabs addObject:tab];
  }
  return tabs;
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
            [move_desc appleEventCodeForArgumentWithName:kToLocationArgument]);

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

IN_PROC_BROWSER_TEST_F(MoveCommandAppleScriptTest, MoveAcrossWindows) {
  ASSERT_TRUE(EnsureAppleScriptSuiteLoaded());
  ASSERT_TRUE(embedded_test_server()->Start());

  const GURL url1 = embedded_test_server()->GetURL("/title1.html");
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  const GURL url3 = embedded_test_server()->GetURL("/title3.html");

  // Set up two normal windows in the same profile:
  // window1 = [A, B, C], window2 = [D, E].
  content::WebContents* tab_a =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(tab_a, url1));

  content::WebContents* tab_b =
      chrome::AddSelectedTabWithURL(browser(), url1, ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(tab_b));
  ASSERT_TRUE(content::NavigateToURL(tab_b, url2));
  ASSERT_TRUE(tab_b->GetController().CanGoBack());
  ASSERT_TRUE(content::ExecJs(tab_b, "window.__crossWindowState = 42;"));
  SetTabAudioMuted(tab_b, true, TabMutedReason::kAppleScript, std::string());

  content::WebContents* tab_c =
      chrome::AddSelectedTabWithURL(browser(), url3, ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(tab_c));

  BrowserWindowInterface* second_browser =
      CreateBrowser(browser()->GetProfile());
  ASSERT_TRUE(second_browser);
  content::WebContents* tab_d =
      second_browser->GetTabStripModel()->GetActiveWebContents();
  content::WebContents* tab_e = chrome::AddSelectedTabWithURL(
      second_browser, url1, ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(tab_e));

  WindowAppleScript* window1 =
      [[WindowAppleScript alloc] initWithBrowser:browser()];
  WindowAppleScript* window2 =
      [[WindowAppleScript alloc] initWithBrowser:second_browser];
  NSString* tab_b_id = [window1.tabs[1].uniqueID copy];

  // Move tab B from window1 to end of tabs of window2 without reloading.
  {
    MoveEventResult result = ExecuteMoveEvent(
        MakeTabIndexSpecifier(window1, 1).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabsPropertySpecifier(window2).descriptor, kAEEnd));
    ASSERT_EQ(0, result.error_number);
    EXPECT_EQ((std::vector<content::WebContents*>{tab_a, tab_c}),
              GetTabWebContentsOrder(browser()));
    EXPECT_EQ((std::vector<content::WebContents*>{tab_d, tab_e, tab_b}),
              GetTabWebContentsOrder(second_browser));

    // Active tab of destination window is unchanged, and WebContents state is
    // preserved with no reload.
    EXPECT_EQ(tab_e,
              second_browser->GetTabStripModel()->GetActiveWebContents());
    EXPECT_TRUE(tab_b->GetController().CanGoBack());
    EXPECT_EQ(42, content::EvalJs(tab_b, "window.__crossWindowState"));
    EXPECT_TRUE(tab_b->IsAudioMuted());

    // Returned specifier points to window2, not window1.
    TabAppleScript* moved = ResolveTabFromDescriptor(result.descriptor);
    ASSERT_TRUE(moved);
    EXPECT_EQ(tab_b, moved.webContents);
    EXPECT_NSEQ(tab_b_id, moved.uniqueID);
    EXPECT_NSEQ(window2, moved.window);
    EXPECT_NSEQ(@3, moved.index);
  }

  // Move active tab of window1 (C) to before tab 2 of window2 (E).
  {
    MoveEventResult result = ExecuteMoveEvent(
        MakeActiveTabSpecifier(window1).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabIndexSpecifier(window2, 1).descriptor, kAEBefore));
    ASSERT_EQ(0, result.error_number);
    EXPECT_EQ((std::vector<content::WebContents*>{tab_a}),
              GetTabWebContentsOrder(browser()));
    EXPECT_EQ((std::vector<content::WebContents*>{tab_d, tab_c, tab_e, tab_b}),
              GetTabWebContentsOrder(second_browser));
    TabAppleScript* moved = ResolveTabFromDescriptor(result.descriptor);
    ASSERT_TRUE(moved);
    EXPECT_EQ(tab_c, moved.webContents);
    EXPECT_NSEQ(window2, moved.window);
    EXPECT_NSEQ(@2, moved.index);
  }

  // Moving the last remaining tab out of a source window using a direct
  // `window` destination (`move tab 1 of thirdWindow to window2`) appends it to
  // window2 and closes the empty source window cleanly.
  {
    BrowserWindowInterface* third_browser =
        CreateBrowser(browser()->GetProfile());
    ASSERT_TRUE(third_browser);
    content::WebContents* sole_tab =
        third_browser->GetTabStripModel()->GetActiveWebContents();
    WindowAppleScript* window3 =
        [[WindowAppleScript alloc] initWithBrowser:third_browser];

    ui_test_utils::BrowserDestroyedObserver destroyed_observer(third_browser);
    MoveEventResult result =
        ExecuteMoveEvent(MakeTabIndexSpecifier(window3, 0).descriptor,
                         window2.objectSpecifier.descriptor);
    ASSERT_EQ(0, result.error_number);
    destroyed_observer.Wait();

    EXPECT_EQ((std::vector<content::WebContents*>{tab_d, tab_c, tab_e, tab_b,
                                                  sole_tab}),
              GetTabWebContentsOrder(second_browser));
    TabAppleScript* moved = ResolveTabFromDescriptor(result.descriptor);
    ASSERT_TRUE(moved);
    EXPECT_EQ(sole_tab, moved.webContents);
    EXPECT_NSEQ(window2, moved.window);
    EXPECT_NSEQ(@5, moved.index);
  }

  // Draining a multi-tab window via `every tab of fourthWindow` appends all of
  // its tabs in order and immediately excludes the closing source window from
  // `[NSApp appleScriptWindows]` even before destruction finishes.
  {
    BrowserWindowInterface* fourth_browser =
        CreateBrowser(browser()->GetProfile());
    ASSERT_TRUE(fourth_browser);
    content::WebContents* drain_tab1 =
        fourth_browser->GetTabStripModel()->GetActiveWebContents();
    content::WebContents* drain_tab2 = chrome::AddSelectedTabWithURL(
        fourth_browser, url1, ui::PAGE_TRANSITION_TYPED);
    ASSERT_TRUE(content::WaitForLoadStop(drain_tab2));
    WindowAppleScript* window4 =
        [[WindowAppleScript alloc] initWithBrowser:fourth_browser];
    NSString* window4_id = [window4.uniqueID copy];

    ui_test_utils::BrowserDestroyedObserver destroyed_observer(fourth_browser);
    MoveEventResult result = ExecuteMoveEvent(
        MakeTabsPropertySpecifier(window4).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabsPropertySpecifier(window2).descriptor, kAEEnd));
    ASSERT_EQ(0, result.error_number);

    // Before the run loop finishes tearing down `fourth_browser`,
    // `GetWindowsForContainer` must already filter out `window4`.
    for (WindowAppleScript* live_window in [NSApp appleScriptWindows]) {
      EXPECT_NSNE(window4_id, live_window.uniqueID);
    }

    destroyed_observer.Wait();

    NSArray<TabAppleScript*>* moved =
        ResolveTabListFromDescriptor(result.descriptor);
    ASSERT_EQ(2u, moved.count);
    EXPECT_EQ(drain_tab1, moved[0].webContents);
    EXPECT_EQ(drain_tab2, moved[1].webContents);
    EXPECT_NSEQ(window2, moved[0].window);
    EXPECT_NSEQ(window2, moved[1].window);
    EXPECT_EQ(7, second_browser->GetTabStripModel()->count());
    EXPECT_EQ(drain_tab1,
              second_browser->GetTabStripModel()->GetWebContentsAt(5));
    EXPECT_EQ(drain_tab2,
              second_browser->GetTabStripModel()->GetWebContentsAt(6));
  }

  // Moving between two incognito windows of the same profile succeeds.
  {
    BrowserWindowInterface* incog1 = CreateIncognitoBrowser();
    BrowserWindowInterface* incog2 = CreateIncognitoBrowser();
    ASSERT_TRUE(incog1);
    ASSERT_TRUE(incog2);
    content::WebContents* incog_tab =
        chrome::AddSelectedTabWithURL(incog1, url1, ui::PAGE_TRANSITION_TYPED);
    ASSERT_TRUE(content::WaitForLoadStop(incog_tab));

    WindowAppleScript* incog_win1 =
        [[WindowAppleScript alloc] initWithBrowser:incog1];
    WindowAppleScript* incog_win2 =
        [[WindowAppleScript alloc] initWithBrowser:incog2];

    MoveEventResult result = ExecuteMoveEvent(
        MakeTabIndexSpecifier(incog_win1, 1).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabsPropertySpecifier(incog_win2).descriptor, kAEEnd));
    ASSERT_EQ(0, result.error_number);
    EXPECT_EQ(1, incog1->GetTabStripModel()->count());
    EXPECT_EQ(2, incog2->GetTabStripModel()->count());
    EXPECT_EQ(incog_tab, incog2->GetTabStripModel()->GetWebContentsAt(1));
    TabAppleScript* moved = ResolveTabFromDescriptor(result.descriptor);
    ASSERT_TRUE(moved);
    EXPECT_EQ(incog_tab, moved.webContents);
    EXPECT_NSEQ(incog_win2, moved.window);

    CloseBrowserSynchronously(incog1);
    CloseBrowserSynchronously(incog2);
  }

  // Moving between two guest windows succeeds.
  {
    BrowserWindowInterface* guest1 = CreateGuestBrowser();
    ASSERT_TRUE(guest1);
    BrowserWindowInterface* guest2 = CreateBrowser(guest1->GetProfile());
    ASSERT_TRUE(guest2);
    content::WebContents* guest_tab =
        chrome::AddSelectedTabWithURL(guest1, url1, ui::PAGE_TRANSITION_TYPED);
    ASSERT_TRUE(content::WaitForLoadStop(guest_tab));

    WindowAppleScript* guest_win1 =
        [[WindowAppleScript alloc] initWithBrowser:guest1];
    WindowAppleScript* guest_win2 =
        [[WindowAppleScript alloc] initWithBrowser:guest2];

    MoveEventResult result = ExecuteMoveEvent(
        MakeTabIndexSpecifier(guest_win1, 1).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabsPropertySpecifier(guest_win2).descriptor, kAEEnd));
    ASSERT_EQ(0, result.error_number);
    EXPECT_EQ(1, guest1->GetTabStripModel()->count());
    EXPECT_EQ(2, guest2->GetTabStripModel()->count());
    EXPECT_EQ(guest_tab, guest2->GetTabStripModel()->GetWebContentsAt(1));
    TabAppleScript* moved = ResolveTabFromDescriptor(result.descriptor);
    ASSERT_TRUE(moved);
    EXPECT_EQ(guest_tab, moved.webContents);
    EXPECT_NSEQ(guest_win2, moved.window);
    EXPECT_EQ(NSApp, moved.window.container);

    CloseBrowserSynchronously(guest1);
    CloseBrowserSynchronously(guest2);
  }

  CloseBrowserSynchronously(second_browser);
}

IN_PROC_BROWSER_TEST_F(MoveCommandAppleScriptTest, MoveMultipleTabs) {
  ASSERT_TRUE(EnsureAppleScriptSuiteLoaded());
  ASSERT_TRUE(embedded_test_server()->Start());

  const GURL url1 = embedded_test_server()->GetURL("/title1.html");
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");

  // window1 = [A(url1), B(url2), C(url1), D(url2)].
  content::WebContents* tab_a =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(tab_a, url1));
  content::WebContents* tab_b =
      chrome::AddSelectedTabWithURL(browser(), url2, ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(tab_b));
  content::WebContents* tab_c =
      chrome::AddSelectedTabWithURL(browser(), url1, ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(tab_c));
  content::WebContents* tab_d =
      chrome::AddSelectedTabWithURL(browser(), url2, ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(tab_d));

  BrowserWindowInterface* second_browser =
      CreateBrowser(browser()->GetProfile());
  ASSERT_TRUE(second_browser);
  content::WebContents* tab_e =
      second_browser->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(tab_e, url1));

  WindowAppleScript* window1 =
      [[WindowAppleScript alloc] initWithBrowser:browser()];
  WindowAppleScript* window2 =
      [[WindowAppleScript alloc] initWithBrowser:second_browser];
  NSScriptClassDescription* window_class_desc =
      window1.objectSpecifier.keyClassDescription;
  NSScriptClassDescription* tab_class_desc =
      [NSScriptSuiteRegistry.sharedScriptSuiteRegistry
          classDescriptionWithAppleEventCode:kTabClassCode];
  ASSERT_TRUE(tab_class_desc);

  // Range specifier: `move (tabs 1 thru 2 of window 1) to end of tabs of
  // window 1` -> [C, D, A, B].
  {
    NSIndexSpecifier* start_spec = [[NSIndexSpecifier alloc]
        initWithContainerClassDescription:window_class_desc
                       containerSpecifier:nil
                                      key:AppleScript::kTabsProperty
                                    index:0];
    start_spec.containerIsRangeContainerObject = YES;
    NSIndexSpecifier* end_spec = [[NSIndexSpecifier alloc]
        initWithContainerClassDescription:window_class_desc
                       containerSpecifier:nil
                                      key:AppleScript::kTabsProperty
                                    index:1];
    end_spec.containerIsRangeContainerObject = YES;
    NSRangeSpecifier* range_spec = [[NSRangeSpecifier alloc]
        initWithContainerClassDescription:window_class_desc
                       containerSpecifier:window1.objectSpecifier
                                      key:AppleScript::kTabsProperty
                           startSpecifier:start_spec
                             endSpecifier:end_spec];

    MoveEventResult result = ExecuteMoveEvent(
        range_spec.descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabsPropertySpecifier(window1).descriptor, kAEEnd));
    ASSERT_EQ(0, result.error_number);
    EXPECT_EQ((std::vector<content::WebContents*>{tab_c, tab_d, tab_a, tab_b}),
              GetTabWebContentsOrder(browser()));
    NSArray<TabAppleScript*>* moved =
        ResolveTabListFromDescriptor(result.descriptor);
    ASSERT_EQ(2u, moved.count);
    EXPECT_EQ(tab_a, moved[0].webContents);
    EXPECT_EQ(tab_b, moved[1].webContents);
  }

  // Direct-parameter list straddling the insertion gap in reverse order:
  // window1 is [C, D, A, B]. Move {tab 4 (B), tab 1 (C)} to before tab 3 (A)
  // -> [D, B, C, A].
  {
    NSAppleEventDescriptor* list_desc = [NSAppleEventDescriptor listDescriptor];
    [list_desc insertDescriptor:MakeTabIndexSpecifier(window1, 3).descriptor
                        atIndex:1];
    [list_desc insertDescriptor:MakeTabIndexSpecifier(window1, 0).descriptor
                        atIndex:2];

    MoveEventResult result = ExecuteMoveEvent(
        list_desc,
        MakeInsertionLocationDescriptor(
            MakeTabIndexSpecifier(window1, 2).descriptor, kAEBefore));
    ASSERT_EQ(0, result.error_number);
    EXPECT_EQ((std::vector<content::WebContents*>{tab_d, tab_b, tab_c, tab_a}),
              GetTabWebContentsOrder(browser()));
    NSArray<TabAppleScript*>* moved =
        ResolveTabListFromDescriptor(result.descriptor);
    ASSERT_EQ(2u, moved.count);
    EXPECT_EQ(tab_b, moved[0].webContents);
    EXPECT_EQ(tab_c, moved[1].webContents);
  }

  // Duplicate entries in a direct-parameter list are deduplicated: moving
  // {tab 1 (D), tab 1 (D)} from window1 to end of window2 moves D once.
  {
    NSAppleEventDescriptor* list_desc = [NSAppleEventDescriptor listDescriptor];
    NSAppleEventDescriptor* tab1_desc =
        MakeTabIndexSpecifier(window1, 0).descriptor;
    [list_desc insertDescriptor:tab1_desc atIndex:1];
    [list_desc insertDescriptor:tab1_desc atIndex:2];

    MoveEventResult result = ExecuteMoveEvent(
        list_desc, MakeInsertionLocationDescriptor(
                       MakeTabsPropertySpecifier(window2).descriptor, kAEEnd));
    ASSERT_EQ(0, result.error_number);
    EXPECT_EQ((std::vector<content::WebContents*>{tab_b, tab_c, tab_a}),
              GetTabWebContentsOrder(browser()));
    EXPECT_EQ((std::vector<content::WebContents*>{tab_e, tab_d}),
              GetTabWebContentsOrder(second_browser));
    NSArray<TabAppleScript*>* moved =
        ResolveTabListFromDescriptor(result.descriptor);
    ASSERT_EQ(1u, moved.count);
    EXPECT_EQ(tab_d, moved[0].webContents);
  }

  NSScriptCommandDescription* move_desc =
      [NSScriptSuiteRegistry.sharedScriptSuiteRegistry
          commandDescriptionWithAppleEventClass:kAECoreSuite
                              andAppleEventCode:kAEMove];
  ASSERT_TRUE(move_desc);

  // Empty direct-parameter lists (`{}` via Apple Event and nested `@[@[], @[]]`
  // via `NSScriptCommand`, e.g. from multi-window `whose` results) to a valid
  // tab destination are no-ops returning an empty list.
  {
    NSAppleEventDescriptor* empty_list =
        [NSAppleEventDescriptor listDescriptor];
    MoveEventResult result = ExecuteMoveEvent(
        empty_list, MakeInsertionLocationDescriptor(
                        MakeTabsPropertySpecifier(window2).descriptor, kAEEnd));
    ASSERT_EQ(0, result.error_number);
    NSArray<TabAppleScript*>* moved =
        ResolveTabListFromDescriptor(result.descriptor);
    ASSERT_TRUE(moved);
    EXPECT_EQ(0u, moved.count);

    NSScriptCommand* cmd = [move_desc createCommandInstance];
    cmd.directParameter = @[ @[], @[] ];
    cmd.arguments = @{
      kToLocationArgument : [[NSPositionalSpecifier alloc]
          initWithPosition:NSPositionEnd
           objectSpecifier:MakeTabsPropertySpecifier(window2)],
    };
    id nested_result = [cmd executeCommand];
    EXPECT_EQ(0, cmd.scriptErrorNumber);
    NSArray* nested_moved = base::apple::ObjCCast<NSArray>(nested_result);
    ASSERT_TRUE(nested_moved);
    EXPECT_EQ(0u, nested_moved.count);
  }

  // `NSWhoseSpecifier` (0 matches, 1 match, and cross-window matches):
  // window1 is [B(url2), C(url1), A(url1)], window2 is [E(url1), D(url2)].
  auto make_url_whose = [&](NSScriptObjectSpecifier* container_spec,
                            const GURL& target_url) {
    NSPropertySpecifier* url_spec = [[NSPropertySpecifier alloc]
        initWithContainerClassDescription:tab_class_desc
                       containerSpecifier:nil
                                      key:@"URL"];
    url_spec.containerIsObjectBeingTested = YES;
    NSSpecifierTest* test = [[NSSpecifierTest alloc]
        initWithObjectSpecifier:url_spec
             comparisonOperator:NSEqualToComparison
                     testObject:base::SysUTF8ToNSString(target_url.spec())];
    return [[NSWhoseSpecifier alloc]
        initWithContainerClassDescription:window_class_desc
                       containerSpecifier:container_spec
                                      key:AppleScript::kTabsProperty
                                     test:test];
  };

  // 0 matches returns empty array without error.
  {
    NSScriptCommand* cmd = [move_desc createCommandInstance];
    cmd.receiversSpecifier =
        make_url_whose(window1.objectSpecifier, GURL("https://no-match.test/"));
    cmd.arguments = @{
      kToLocationArgument : [[NSPositionalSpecifier alloc]
          initWithPosition:NSPositionEnd
           objectSpecifier:MakeTabsPropertySpecifier(window2)],
    };
    id result = [cmd executeCommand];
    EXPECT_EQ(0, cmd.scriptErrorNumber);
    NSArray* moved_specs = base::apple::ObjCCast<NSArray>(result);
    ASSERT_TRUE(moved_specs);
    EXPECT_EQ(0u, moved_specs.count);
  }

  // 1 match (`every tab of window 1 whose URL is url2` -> [B]) still returns a
  // 1-element array of specifiers.
  {
    NSScriptCommand* cmd = [move_desc createCommandInstance];
    cmd.receiversSpecifier = make_url_whose(window1.objectSpecifier, url2);
    cmd.arguments = @{
      kToLocationArgument : [[NSPositionalSpecifier alloc]
          initWithPosition:NSPositionEnd
           objectSpecifier:MakeTabsPropertySpecifier(window2)],
    };
    id result = [cmd executeCommand];
    EXPECT_EQ(0, cmd.scriptErrorNumber);
    NSArray* moved_specs = base::apple::ObjCCast<NSArray>(result);
    ASSERT_EQ(1u, moved_specs.count);
    NSScriptObjectSpecifier* spec =
        base::apple::ObjCCast<NSScriptObjectSpecifier>(moved_specs[0]);
    ASSERT_TRUE(spec);
    TabAppleScript* moved_tab = base::apple::ObjCCast<TabAppleScript>(
        spec.objectsByEvaluatingSpecifier);
    ASSERT_TRUE(moved_tab);
    EXPECT_EQ(tab_b, moved_tab.webContents);
    EXPECT_NSEQ(window2, moved_tab.window);
    EXPECT_EQ((std::vector<content::WebContents*>{tab_c, tab_a}),
              GetTabWebContentsOrder(browser()));
    EXPECT_EQ((std::vector<content::WebContents*>{tab_e, tab_d, tab_b}),
              GetTabWebContentsOrder(second_browser));
  }

  // Cross-window `every tab of every window whose URL is url1` moved to
  // beginning of window2 pulls [C, A] from window1 and keeps E from window2.
  {
    NSScriptClassDescription* app_class_desc =
        [NSScriptSuiteRegistry.sharedScriptSuiteRegistry
            classDescriptionWithAppleEventCode:cApplication];
    ASSERT_TRUE(app_class_desc);
    NSPropertySpecifier* all_windows_spec = [[NSPropertySpecifier alloc]
        initWithContainerClassDescription:app_class_desc
                       containerSpecifier:nil
                                      key:AppleScript::kWindowsProperty];

    // Add an extra tab to window1 so window1 stays open during teardown.
    content::WebContents* tab_keep = chrome::AddSelectedTabWithURL(
        browser(), url2, ui::PAGE_TRANSITION_TYPED);
    ASSERT_TRUE(content::WaitForLoadStop(tab_keep));

    NSScriptCommand* cmd = [move_desc createCommandInstance];
    cmd.receiversSpecifier = make_url_whose(all_windows_spec, url1);
    cmd.arguments = @{
      kToLocationArgument : [[NSPositionalSpecifier alloc]
          initWithPosition:NSPositionBeginning
           objectSpecifier:MakeTabsPropertySpecifier(window2)],
    };
    id result = [cmd executeCommand];
    EXPECT_EQ(0, cmd.scriptErrorNumber);
    NSArray* moved_specs = base::apple::ObjCCast<NSArray>(result);
    ASSERT_EQ(3u, moved_specs.count);

    EXPECT_EQ((std::vector<content::WebContents*>{tab_keep}),
              GetTabWebContentsOrder(browser()));
    // All 3 url1 tabs (C, A, E) are now at the beginning of window2 before D
    // and B.
    std::vector<content::WebContents*> win2_order =
        GetTabWebContentsOrder(second_browser);
    ASSERT_EQ(5u, win2_order.size());
    EXPECT_EQ(tab_d, win2_order[3]);
    EXPECT_EQ(tab_b, win2_order[4]);
  }

  // Array-valued `before`/`after` anchor specifiers use the first/last matched
  // tab respectively, and an empty anchor fails with `kInvalidTab`.
  {
    std::vector<content::WebContents*> before_order =
        GetTabWebContentsOrder(second_browser);
    ASSERT_EQ(5u, before_order.size());
    content::WebContents* last_tab = before_order[4];

    NSIndexSpecifier* anchor_start = [[NSIndexSpecifier alloc]
        initWithContainerClassDescription:window_class_desc
                       containerSpecifier:nil
                                      key:AppleScript::kTabsProperty
                                    index:1];
    anchor_start.containerIsRangeContainerObject = YES;
    NSIndexSpecifier* anchor_end = [[NSIndexSpecifier alloc]
        initWithContainerClassDescription:window_class_desc
                       containerSpecifier:nil
                                      key:AppleScript::kTabsProperty
                                    index:2];
    anchor_end.containerIsRangeContainerObject = YES;
    NSRangeSpecifier* anchor_range = [[NSRangeSpecifier alloc]
        initWithContainerClassDescription:window_class_desc
                       containerSpecifier:window2.objectSpecifier
                                      key:AppleScript::kTabsProperty
                           startSpecifier:anchor_start
                             endSpecifier:anchor_end];

    // `before (tabs 2 thru 3 of window2)` anchors before index 1 (first match).
    {
      NSScriptCommand* cmd = [move_desc createCommandInstance];
      cmd.receiversSpecifier = MakeTabIndexSpecifier(window2, 4);
      cmd.arguments = @{
        kToLocationArgument :
            [[NSPositionalSpecifier alloc] initWithPosition:NSPositionBefore
                                            objectSpecifier:anchor_range],
      };
      EXPECT_TRUE([cmd executeCommand]);
      ASSERT_EQ(0, cmd.scriptErrorNumber);
      EXPECT_EQ(last_tab,
                second_browser->GetTabStripModel()->GetWebContentsAt(1));
    }

    // `after (tabs 2 thru 3 of window2)` anchors after index 2 (last match),
    // moving index 0 to index 2.
    {
      content::WebContents* first_tab =
          second_browser->GetTabStripModel()->GetWebContentsAt(0);
      NSScriptCommand* cmd = [move_desc createCommandInstance];
      cmd.receiversSpecifier = MakeTabIndexSpecifier(window2, 0);
      cmd.arguments = @{
        kToLocationArgument :
            [[NSPositionalSpecifier alloc] initWithPosition:NSPositionAfter
                                            objectSpecifier:anchor_range],
      };
      EXPECT_TRUE([cmd executeCommand]);
      ASSERT_EQ(0, cmd.scriptErrorNumber);
      EXPECT_EQ(first_tab,
                second_browser->GetTabStripModel()->GetWebContentsAt(2));
    }

    // `before (every tab of window2 whose URL is "https://no-match.test/")`
    // evaluates to an empty array and fails with `kInvalidTab`.
    NSScriptCommand* empty_anchor_cmd = [move_desc createCommandInstance];
    empty_anchor_cmd.receiversSpecifier = MakeTabIndexSpecifier(window2, 0);
    empty_anchor_cmd.arguments = @{
      kToLocationArgument : [[NSPositionalSpecifier alloc]
          initWithPosition:NSPositionBefore
           objectSpecifier:make_url_whose(window2.objectSpecifier,
                                          GURL("https://no-match.test/"))],
    };
    EXPECT_FALSE([empty_anchor_cmd executeCommand]);
    EXPECT_EQ(std::to_underlying(Error::kInvalidTab),
              empty_anchor_cmd.scriptErrorNumber);
  }

  CloseBrowserSynchronously(second_browser);
}

IN_PROC_BROWSER_TEST_F(MoveCommandAppleScriptTest, MovePinnedAndGroupedTabs) {
  ASSERT_TRUE(EnsureAppleScriptSuiteLoaded());
  ASSERT_TRUE(embedded_test_server()->Start());

  const GURL url1 = embedded_test_server()->GetURL("/title1.html");
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");

  // window1 = [P0(pinned), P1(pinned), U0, U1].
  content::WebContents* p0 =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(p0, url1));
  content::WebContents* p1 =
      chrome::AddSelectedTabWithURL(browser(), url2, ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(p1));
  content::WebContents* u0 =
      chrome::AddSelectedTabWithURL(browser(), url1, ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(u0));
  content::WebContents* u1 =
      chrome::AddSelectedTabWithURL(browser(), url2, ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(u1));
  browser()->GetTabStripModel()->SetTabPinned(0, true);
  browser()->GetTabStripModel()->SetTabPinned(1, true);

  WindowAppleScript* window1 =
      [[WindowAppleScript alloc] initWithBrowser:browser()];

  // Within window1: moving pinned tab P0 to `end of tabs` constrains it to the
  // end of the pinned section ([P1, P0, U0, U1]) and keeps it pinned.
  {
    MoveEventResult result = ExecuteMoveEvent(
        MakeTabIndexSpecifier(window1, 0).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabsPropertySpecifier(window1).descriptor, kAEEnd));
    ASSERT_EQ(0, result.error_number);
    EXPECT_EQ((std::vector<content::WebContents*>{p1, p0, u0, u1}),
              GetTabWebContentsOrder(browser()));
    EXPECT_TRUE(browser()->GetTabStripModel()->IsTabPinned(0));
    EXPECT_TRUE(browser()->GetTabStripModel()->IsTabPinned(1));
    EXPECT_FALSE(browser()->GetTabStripModel()->IsTabPinned(2));
  }

  // Within window1: moving unpinned tab U1 to `beginning of tabs` constrains it
  // to the start of the unpinned section ([P1, P0, U1, U0]) and keeps it
  // unpinned.
  {
    MoveEventResult result = ExecuteMoveEvent(
        MakeTabIndexSpecifier(window1, 3).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabsPropertySpecifier(window1).descriptor, kAEBeginning));
    ASSERT_EQ(0, result.error_number);
    EXPECT_EQ((std::vector<content::WebContents*>{p1, p0, u1, u0}),
              GetTabWebContentsOrder(browser()));
    EXPECT_TRUE(browser()->GetTabStripModel()->IsTabPinned(0));
    EXPECT_TRUE(browser()->GetTabStripModel()->IsTabPinned(1));
    EXPECT_FALSE(browser()->GetTabStripModel()->IsTabPinned(2));
  }

  // Set up window2 with a pinned tab and a 2-tab group:
  // window2 = [P2(pinned), G0(grouped), G1(grouped), U2].
  BrowserWindowInterface* second_browser =
      CreateBrowser(browser()->GetProfile());
  ASSERT_TRUE(second_browser);
  content::WebContents* p2 =
      second_browser->GetTabStripModel()->GetActiveWebContents();
  content::WebContents* g0 = chrome::AddSelectedTabWithURL(
      second_browser, url1, ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(g0));
  content::WebContents* g1 = chrome::AddSelectedTabWithURL(
      second_browser, url2, ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(g1));
  content::WebContents* u2 = chrome::AddSelectedTabWithURL(
      second_browser, url1, ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(u2));
  second_browser->GetTabStripModel()->SetTabPinned(0, true);
  tab_groups::TabGroupId group_id =
      second_browser->GetTabStripModel()->AddToNewGroup({1, 2});

  WindowAppleScript* window2 =
      [[WindowAppleScript alloc] initWithBrowser:second_browser];

  // Cross-window move of a pinned tab preserves its pinned state and places it
  // in window2's pinned section even when requested at `end of tabs`.
  {
    MoveEventResult result = ExecuteMoveEvent(
        MakeTabIndexSpecifier(window1, 0).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabsPropertySpecifier(window2).descriptor, kAEEnd));
    ASSERT_EQ(0, result.error_number);
    EXPECT_EQ((std::vector<content::WebContents*>{p2, p1, g0, g1, u2}),
              GetTabWebContentsOrder(second_browser));
    EXPECT_TRUE(second_browser->GetTabStripModel()->IsTabPinned(0));
    EXPECT_TRUE(second_browser->GetTabStripModel()->IsTabPinned(1));
    EXPECT_FALSE(second_browser->GetTabStripModel()->IsTabPinned(2));
  }

  // Cross-window move of an unpinned tab strictly inside window2's tab group
  // (`before G1`, index 3) joins the group instead of crashing on group
  // contiguity.
  {
    // window1 is currently [P0, U1, U0]. Move U1 (index 1) before G1 (index 3).
    MoveEventResult result = ExecuteMoveEvent(
        MakeTabIndexSpecifier(window1, 1).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabIndexSpecifier(window2, 3).descriptor, kAEBefore));
    ASSERT_EQ(0, result.error_number);
    EXPECT_EQ((std::vector<content::WebContents*>{p2, p1, g0, u1, g1, u2}),
              GetTabWebContentsOrder(second_browser));
    EXPECT_EQ(group_id,
              second_browser->GetTabStripModel()->GetTabGroupForTab(2));
    EXPECT_EQ(group_id,
              second_browser->GetTabStripModel()->GetTabGroupForTab(3));
    EXPECT_EQ(group_id,
              second_browser->GetTabStripModel()->GetTabGroupForTab(4));
    EXPECT_EQ(std::nullopt,
              second_browser->GetTabStripModel()->GetTabGroupForTab(5));
  }

  // Cross-window mixed [unpinned U0, pinned P0] move to `beginning of tabs of
  // window2`: P0 goes to index 0 (beginning of pinned), U0 goes to the
  // beginning of unpinned (before G0, ungrouped).
  {
    // Add a spare tab to window1 so it stays open.
    content::WebContents* spare = chrome::AddSelectedTabWithURL(
        browser(), url1, ui::PAGE_TRANSITION_TYPED);
    ASSERT_TRUE(content::WaitForLoadStop(spare));
    // window1 is [P0(0), U0(1), spare(2)].
    NSAppleEventDescriptor* list_desc = [NSAppleEventDescriptor listDescriptor];
    [list_desc insertDescriptor:MakeTabIndexSpecifier(window1, 1).descriptor
                        atIndex:1];
    [list_desc insertDescriptor:MakeTabIndexSpecifier(window1, 0).descriptor
                        atIndex:2];

    MoveEventResult result = ExecuteMoveEvent(
        list_desc,
        MakeInsertionLocationDescriptor(
            MakeTabsPropertySpecifier(window2).descriptor, kAEBeginning));
    ASSERT_EQ(0, result.error_number);
    EXPECT_EQ(
        (std::vector<content::WebContents*>{p0, p2, p1, u0, g0, u1, g1, u2}),
        GetTabWebContentsOrder(second_browser));
    EXPECT_TRUE(second_browser->GetTabStripModel()->IsTabPinned(0));
    EXPECT_FALSE(second_browser->GetTabStripModel()->IsTabPinned(3));
    EXPECT_EQ(std::nullopt,
              second_browser->GetTabStripModel()->GetTabGroupForTab(3));
  }

  CloseBrowserSynchronously(second_browser);
}

IN_PROC_BROWSER_TEST_F(MoveCommandAppleScriptTest, MoveErrorsAndBoundaries) {
  ASSERT_TRUE(EnsureAppleScriptSuiteLoaded());

  content::WebContents* win1_tab1 =
      browser()->GetTabStripModel()->GetActiveWebContents();
  content::WebContents* win1_tab2 = chrome::AddSelectedTabWithURL(
      browser(), GURL("about:blank"), ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(win1_tab2));

  BrowserWindowInterface* second_browser =
      CreateBrowser(browser()->GetProfile());
  ASSERT_TRUE(second_browser);
  content::WebContents* win2_tab1 =
      second_browser->GetTabStripModel()->GetActiveWebContents();

  WindowAppleScript* window1 =
      [[WindowAppleScript alloc] initWithBrowser:browser()];
  WindowAppleScript* window2 =
      [[WindowAppleScript alloc] initWithBrowser:second_browser];

  // Normal -> Incognito and Incognito -> Normal fail with
  // `kMoveTabIncompatibleProfile` and leave both windows unchanged.
  {
    BrowserWindowInterface* incog_browser = CreateIncognitoBrowser();
    ASSERT_TRUE(incog_browser);
    WindowAppleScript* incog_window =
        [[WindowAppleScript alloc] initWithBrowser:incog_browser];

    MoveEventResult result = ExecuteMoveEvent(
        MakeTabIndexSpecifier(window1, 0).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabsPropertySpecifier(incog_window).descriptor, kAEEnd));
    EXPECT_EQ(std::to_underlying(Error::kMoveTabIncompatibleProfile),
              result.error_number);
    EXPECT_GT(result.error_string.length, 0u);
    EXPECT_EQ((std::vector<content::WebContents*>{win1_tab1, win1_tab2}),
              GetTabWebContentsOrder(browser()));
    EXPECT_EQ(1, incog_browser->GetTabStripModel()->count());

    result = ExecuteMoveEvent(
        MakeTabIndexSpecifier(incog_window, 0).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabsPropertySpecifier(window1).descriptor, kAEEnd));
    EXPECT_EQ(std::to_underlying(Error::kMoveTabIncompatibleProfile),
              result.error_number);
    EXPECT_EQ(1, incog_browser->GetTabStripModel()->count());

    // Atomic multi-tab validation: if the second tab is incompatible, the first
    // compatible tab must NOT be moved.
    NSAppleEventDescriptor* mixed_list =
        [NSAppleEventDescriptor listDescriptor];
    [mixed_list insertDescriptor:MakeTabIndexSpecifier(window1, 0).descriptor
                         atIndex:1];
    [mixed_list
        insertDescriptor:MakeTabIndexSpecifier(incog_window, 0).descriptor
                 atIndex:2];
    result = ExecuteMoveEvent(
        mixed_list, MakeInsertionLocationDescriptor(
                        MakeTabsPropertySpecifier(window2).descriptor, kAEEnd));
    EXPECT_EQ(std::to_underlying(Error::kMoveTabIncompatibleProfile),
              result.error_number);
    EXPECT_EQ((std::vector<content::WebContents*>{win1_tab1, win1_tab2}),
              GetTabWebContentsOrder(browser()));
    EXPECT_EQ((std::vector<content::WebContents*>{win2_tab1}),
              GetTabWebContentsOrder(second_browser));

    CloseBrowserSynchronously(incog_browser);
  }

  // Cross-profile move fails with `kMoveTabIncompatibleProfile`.
  {
    ProfileManager* profile_manager = g_browser_process->profile_manager();
    ASSERT_TRUE(profile_manager);
    Profile& second_profile = profiles::testing::CreateProfileSync(
        profile_manager, profile_manager->GenerateNextProfileDirectoryPath());
    BrowserWindowInterface* other_profile_browser =
        CreateBrowser(&second_profile);
    ASSERT_TRUE(other_profile_browser);
    WindowAppleScript* other_profile_window =
        [[WindowAppleScript alloc] initWithBrowser:other_profile_browser];

    MoveEventResult result = ExecuteMoveEvent(
        MakeTabIndexSpecifier(window1, 0).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabsPropertySpecifier(other_profile_window).descriptor,
            kAEEnd));
    EXPECT_EQ(std::to_underlying(Error::kMoveTabIncompatibleProfile),
              result.error_number);
    EXPECT_EQ((std::vector<content::WebContents*>{win1_tab1, win1_tab2}),
              GetTabWebContentsOrder(browser()));
    EXPECT_EQ(1, other_profile_browser->GetTabStripModel()->count());

    CloseBrowserSynchronously(other_profile_browser);
  }

  // Normal <-> Guest fails with `kMoveTabIncompatibleProfile`.
  {
    BrowserWindowInterface* guest_browser = CreateGuestBrowser();
    ASSERT_TRUE(guest_browser);
    WindowAppleScript* guest_window =
        [[WindowAppleScript alloc] initWithBrowser:guest_browser];

    MoveEventResult result = ExecuteMoveEvent(
        MakeTabIndexSpecifier(window1, 0).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabsPropertySpecifier(guest_window).descriptor, kAEEnd));
    EXPECT_EQ(std::to_underlying(Error::kMoveTabIncompatibleProfile),
              result.error_number);

    result = ExecuteMoveEvent(
        MakeTabIndexSpecifier(guest_window, 0).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabsPropertySpecifier(window1).descriptor, kAEEnd));
    EXPECT_EQ(std::to_underlying(Error::kMoveTabIncompatibleProfile),
              result.error_number);

    CloseBrowserSynchronously(guest_browser);
  }

  // Popup windows cannot be move sources or destinations.
  {
    BrowserWindowInterface* popup_browser =
        CreateBrowserForPopup(browser()->GetProfile());
    ASSERT_TRUE(popup_browser);
    WindowAppleScript* popup_window =
        [[WindowAppleScript alloc] initWithBrowser:popup_browser];

    MoveEventResult result = ExecuteMoveEvent(
        MakeTabIndexSpecifier(window1, 0).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabsPropertySpecifier(popup_window).descriptor, kAEEnd));
    EXPECT_EQ(std::to_underlying(Error::kMoveTabNotAllowed),
              result.error_number);

    result = ExecuteMoveEvent(
        MakeTabIndexSpecifier(popup_window, 0).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabsPropertySpecifier(window1).descriptor, kAEEnd));
    EXPECT_EQ(std::to_underlying(Error::kMoveTabNotAllowed),
              result.error_number);

    CloseBrowserSynchronously(popup_browser);
  }

  // Invalid destinations: replacing another tab, out-of-bounds anchor tab,
  // non-window container (bookmarks bar), wrong element position (`before
  // window 2`), and missing `to` parameter.
  {
    MoveEventResult result =
        ExecuteMoveEvent(MakeTabIndexSpecifier(window1, 0).descriptor,
                         MakeTabIndexSpecifier(window2, 0).descriptor);
    EXPECT_EQ(NSArgumentsWrongScriptError, result.error_number);
    EXPECT_EQ(2, browser()->GetTabStripModel()->count());
    EXPECT_EQ(1, second_browser->GetTabStripModel()->count());

    result = ExecuteMoveEvent(
        MakeTabIndexSpecifier(window1, 0).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabIndexSpecifier(window2, 98).descriptor, kAEBefore));
    EXPECT_EQ(std::to_underlying(Error::kInvalidTab), result.error_number);

    BookmarkFolderAppleScript* bookmarks_bar = [NSApp bookmarksBar];
    ASSERT_TRUE(bookmarks_bar);
    result =
        ExecuteMoveEvent(MakeTabIndexSpecifier(window1, 0).descriptor,
                         MakeInsertionLocationDescriptor(
                             bookmarks_bar.objectSpecifier.descriptor, kAEEnd));
    EXPECT_NE(0, result.error_number);

    result =
        ExecuteMoveEvent(MakeTabIndexSpecifier(window1, 0).descriptor,
                         MakeInsertionLocationDescriptor(
                             window2.objectSpecifier.descriptor, kAEBefore));
    EXPECT_EQ(NSArgumentsWrongScriptError, result.error_number);

    result =
        ExecuteMoveEvent(MakeTabIndexSpecifier(window1, 0).descriptor, nil);
    EXPECT_NE(0, result.error_number);

    // Out-of-bounds bare `window` destination fails cleanly.
    NSScriptClassDescription* app_class_desc =
        [NSScriptSuiteRegistry.sharedScriptSuiteRegistry
            classDescriptionWithAppleEventCode:cApplication];
    ASSERT_TRUE(app_class_desc);
    NSIndexSpecifier* missing_window_spec = [[NSIndexSpecifier alloc]
        initWithContainerClassDescription:app_class_desc
                       containerSpecifier:nil
                                      key:AppleScript::kWindowsProperty
                                    index:98];
    result = ExecuteMoveEvent(MakeTabIndexSpecifier(window1, 0).descriptor,
                              missing_window_spec.descriptor);
    EXPECT_NE(0, result.error_number);
    EXPECT_EQ((std::vector<content::WebContents*>{win1_tab1, win1_tab2}),
              GetTabWebContentsOrder(browser()));

    // A pre-existing script error recorded before `ToLocation` lookup is
    // preserved instead of being overwritten with
    // `NSRequiredArgumentsMissingScriptError`.
    NSScriptCommandDescription* move_desc =
        [NSScriptSuiteRegistry.sharedScriptSuiteRegistry
            commandDescriptionWithAppleEventClass:kAECoreSuite
                                andAppleEventCode:kAEMove];
    ASSERT_TRUE(move_desc);
    NSScriptCommand* pre_errored_cmd = [move_desc createCommandInstance];
    pre_errored_cmd.receiversSpecifier = MakeTabIndexSpecifier(window1, 0);
    pre_errored_cmd.arguments = @{};
    pre_errored_cmd.scriptErrorNumber = NSArgumentEvaluationScriptError;
    EXPECT_FALSE([pre_errored_cmd performDefaultImplementation]);
    EXPECT_EQ(NSArgumentEvaluationScriptError,
              pre_errored_cmd.scriptErrorNumber);
  }

  // Invalid sources: out-of-bounds tab index, list with out-of-bounds second
  // tab (atomic), mixed tab + window list, overly nested lists, and unattached
  // TabAppleScript.
  {
    MoveEventResult result = ExecuteMoveEvent(
        MakeTabIndexSpecifier(window1, 98).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabsPropertySpecifier(window2).descriptor, kAEEnd));
    EXPECT_EQ(std::to_underlying(Error::kInvalidTab), result.error_number);

    NSAppleEventDescriptor* bad_list = [NSAppleEventDescriptor listDescriptor];
    [bad_list insertDescriptor:MakeTabIndexSpecifier(window1, 0).descriptor
                       atIndex:1];
    [bad_list insertDescriptor:MakeTabIndexSpecifier(window1, 98).descriptor
                       atIndex:2];
    result = ExecuteMoveEvent(
        bad_list, MakeInsertionLocationDescriptor(
                      MakeTabsPropertySpecifier(window2).descriptor, kAEEnd));
    EXPECT_EQ(errAENoSuchObject, result.error_number);
    EXPECT_EQ((std::vector<content::WebContents*>{win1_tab1, win1_tab2}),
              GetTabWebContentsOrder(browser()));
    EXPECT_EQ((std::vector<content::WebContents*>{win2_tab1}),
              GetTabWebContentsOrder(second_browser));

    NSAppleEventDescriptor* heterogeneous_list =
        [NSAppleEventDescriptor listDescriptor];
    [heterogeneous_list
        insertDescriptor:MakeTabIndexSpecifier(window1, 0).descriptor
                 atIndex:1];
    [heterogeneous_list insertDescriptor:window2.objectSpecifier.descriptor
                                 atIndex:2];
    result = ExecuteMoveEvent(
        heterogeneous_list,
        MakeInsertionLocationDescriptor(
            MakeTabsPropertySpecifier(window2).descriptor, kAEEnd));
    EXPECT_EQ(NSArgumentsWrongScriptError, result.error_number);

    // Deeply nested `NSArray`s exceeding the recursion bound fail cleanly.
    NSScriptCommandDescription* move_desc =
        [NSScriptSuiteRegistry.sharedScriptSuiteRegistry
            commandDescriptionWithAppleEventClass:kAECoreSuite
                                andAppleEventCode:kAEMove];
    ASSERT_TRUE(move_desc);

    id deep_tab_array = MakeTabIndexSpecifier(window1, 0);
    id deep_empty_array = @[];
    for (int depth = 0; depth < 20; ++depth) {
      deep_tab_array = @[ deep_tab_array ];
      deep_empty_array = @[ deep_empty_array ];
    }

    for (id deep_param in @[ deep_tab_array, deep_empty_array ]) {
      NSScriptCommand* deep_cmd = [move_desc createCommandInstance];
      deep_cmd.directParameter = deep_param;
      deep_cmd.arguments = @{
        kToLocationArgument : [[NSPositionalSpecifier alloc]
            initWithPosition:NSPositionEnd
             objectSpecifier:MakeTabsPropertySpecifier(window2)],
      };
      EXPECT_FALSE([deep_cmd executeCommand]);
      EXPECT_EQ(NSArgumentsWrongScriptError, deep_cmd.scriptErrorNumber);
    }
    EXPECT_EQ((std::vector<content::WebContents*>{win1_tab1, win1_tab2}),
              GetTabWebContentsOrder(browser()));
    EXPECT_EQ((std::vector<content::WebContents*>{win2_tab1}),
              GetTabWebContentsOrder(second_browser));

    NSScriptCommand* cmd = [move_desc createCommandInstance];
    cmd.directParameter = [[TabAppleScript alloc] init];
    cmd.arguments = @{
      kToLocationArgument : [[NSPositionalSpecifier alloc]
          initWithPosition:NSPositionEnd
           objectSpecifier:MakeTabsPropertySpecifier(window2)],
    };
    EXPECT_FALSE([cmd executeCommand]);
    EXPECT_EQ(std::to_underlying(Error::kInvalidTab), cmd.scriptErrorNumber);
  }

  // Non-editable tab strip (active drag session) rejects both within-window and
  // cross-window moves without mutating either tab strip.
  {
    BrowserWindow::FromBrowser(second_browser)
        ->DisableTabStripEditingForTesting();

    MoveEventResult result = ExecuteMoveEvent(
        MakeTabIndexSpecifier(window1, 0).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabsPropertySpecifier(window1).descriptor, kAEEnd));
    EXPECT_EQ(std::to_underlying(Error::kMoveTabNotAllowed),
              result.error_number);
    EXPECT_EQ((std::vector<content::WebContents*>{win1_tab1, win1_tab2}),
              GetTabWebContentsOrder(browser()));

    result = ExecuteMoveEvent(
        MakeTabIndexSpecifier(window1, 0).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabsPropertySpecifier(window2).descriptor, kAEEnd));
    EXPECT_EQ(std::to_underlying(Error::kMoveTabNotAllowed),
              result.error_number);
    EXPECT_EQ((std::vector<content::WebContents*>{win1_tab1, win1_tab2}),
              GetTabWebContentsOrder(browser()));
    EXPECT_EQ((std::vector<content::WebContents*>{win2_tab1}),
              GetTabWebContentsOrder(second_browser));
  }

  CloseBrowserSynchronously(second_browser);
}

IN_PROC_BROWSER_TEST_F(MoveCommandAppleScriptTest,
                       NonTabMoveFallsThroughToSuper) {
  ASSERT_TRUE(EnsureAppleScriptSuiteLoaded());

  content::WebContents* tab_a =
      browser()->GetTabStripModel()->GetActiveWebContents();
  content::WebContents* tab_b = chrome::AddSelectedTabWithURL(
      browser(), GURL("about:blank"), ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(tab_b));

  NSScriptCommandDescription* move_desc =
      [NSScriptSuiteRegistry.sharedScriptSuiteRegistry
          commandDescriptionWithAppleEventClass:kAECoreSuite
                              andAppleEventCode:kAEMove];
  ASSERT_TRUE(move_desc);
  NSScriptClassDescription* app_class_desc =
      [NSScriptSuiteRegistry.sharedScriptSuiteRegistry
          classDescriptionWithAppleEventCode:cApplication];
  ASSERT_TRUE(app_class_desc);

  WindowAppleScript* window1 =
      [[WindowAppleScript alloc] initWithBrowser:browser()];
  BookmarkFolderAppleScript* bookmarks_bar = [NSApp bookmarksBar];
  BookmarkFolderAppleScript* other_bookmarks = [NSApp otherBookmarks];
  ASSERT_TRUE(bookmarks_bar);
  ASSERT_TRUE(other_bookmarks);

  // Non-tab single specifier (`move bookmark folder 1 of bookmarks bar to
  // beginning of bookmark folders of other bookmarks`) delegates cleanly to
  // `NSMoveCommand` and moves the bookmark folder without touching tabs.
  {
    BookmarkFolderAppleScript* moved_folder =
        [[BookmarkFolderAppleScript alloc] init];
    moved_folder.title = @"MoveMe";
    NSString* moved_folder_id = [moved_folder.uniqueID copy];
    [bookmarks_bar insertInBookmarkFolders:moved_folder];

    BookmarkFolderAppleScript* existing_folder =
        [[BookmarkFolderAppleScript alloc] init];
    existing_folder.title = @"Existing";
    [other_bookmarks insertInBookmarkFolders:existing_folder];

    ASSERT_EQ(1u, bookmarks_bar.bookmarkFolders.count);
    ASSERT_EQ(1u, other_bookmarks.bookmarkFolders.count);

    NSScriptObjectSpecifier* bar_spec = bookmarks_bar.objectSpecifier;
    NSIndexSpecifier* source_folder_spec = [[NSIndexSpecifier alloc]
        initWithContainerClassDescription:bar_spec.keyClassDescription
                       containerSpecifier:bar_spec
                                      key:AppleScript::kBookmarkFoldersProperty
                                    index:0];

    NSScriptObjectSpecifier* other_spec = other_bookmarks.objectSpecifier;
    NSPropertySpecifier* other_folders_spec = [[NSPropertySpecifier alloc]
        initWithContainerClassDescription:other_spec.keyClassDescription
                       containerSpecifier:other_spec
                                      key:AppleScript::
                                              kBookmarkFoldersProperty];

    MoveEventResult result =
        ExecuteMoveEvent(source_folder_spec.descriptor,
                         MakeInsertionLocationDescriptor(
                             other_folders_spec.descriptor, kAEBeginning));
    EXPECT_EQ(0, result.error_number);
    EXPECT_EQ(0u, bookmarks_bar.bookmarkFolders.count);
    ASSERT_EQ(2u, other_bookmarks.bookmarkFolders.count);
    EXPECT_NSEQ(moved_folder_id, other_bookmarks.bookmarkFolders[0].uniqueID);
  }

  NSIndexSpecifier* profile1_spec = [[NSIndexSpecifier alloc]
      initWithContainerClassDescription:app_class_desc
                     containerSpecifier:nil
                                    key:AppleScript::kProfilesProperty
                                  index:0];
  NSPropertySpecifier* profiles_spec = [[NSPropertySpecifier alloc]
      initWithContainerClassDescription:app_class_desc
                     containerSpecifier:nil
                                    key:AppleScript::kProfilesProperty];

  // Non-tab direct-parameter list (`move {profile 1} to end of profiles`)
  // falls through to `super`.
  {
    NSScriptCommand* chrome_cmd = [move_desc createCommandInstance];
    chrome_cmd.directParameter = @[ profile1_spec ];
    chrome_cmd.arguments = @{
      kToLocationArgument :
          [[NSPositionalSpecifier alloc] initWithPosition:NSPositionEnd
                                          objectSpecifier:profiles_spec],
    };
    id chrome_result = [chrome_cmd executeCommand];

    NSMoveCommand* stock_cmd =
        [[NSMoveCommand alloc] initWithCommandDescription:move_desc];
    stock_cmd.directParameter = @[ profile1_spec ];
    stock_cmd.arguments = @{
      kToLocationArgument :
          [[NSPositionalSpecifier alloc] initWithPosition:NSPositionEnd
                                          objectSpecifier:profiles_spec],
    };
    id stock_result = [stock_cmd executeCommand];

    EXPECT_EQ(stock_cmd.scriptErrorNumber, chrome_cmd.scriptErrorNumber);
    EXPECT_EQ(stock_result == nil, chrome_result == nil);
  }

  // Empty direct-parameter list targeting non-tab destinations (`before window
  // 1` and `end of bookmarks bar`) must NOT be intercepted as a tab move.
  for (NSPositionalSpecifier* (^make_location)(void)in @[
         ^{
           return [[NSPositionalSpecifier alloc]
               initWithPosition:NSPositionBefore
                objectSpecifier:window1.objectSpecifier];
         },
         ^{
           return [[NSPositionalSpecifier alloc]
               initWithPosition:NSPositionEnd
                objectSpecifier:bookmarks_bar.objectSpecifier];
         },
       ]) {
    NSScriptCommand* chrome_cmd = [move_desc createCommandInstance];
    chrome_cmd.directParameter = @[];
    chrome_cmd.arguments = @{kToLocationArgument : make_location()};
    id chrome_result = [chrome_cmd executeCommand];

    NSMoveCommand* stock_cmd =
        [[NSMoveCommand alloc] initWithCommandDescription:move_desc];
    stock_cmd.directParameter = @[];
    stock_cmd.arguments = @{kToLocationArgument : make_location()};
    id stock_result = [stock_cmd executeCommand];

    EXPECT_EQ(stock_cmd.scriptErrorNumber, chrome_cmd.scriptErrorNumber);
    EXPECT_EQ(stock_result == nil, chrome_result == nil);
  }

  // Deeply nested empty list targeting a non-tab destination (`before window
  // 1`) falls through to `super` without crashing or reporting a tab error.
  {
    NSArray* deep_empty = @[];
    for (int depth = 0; depth < 20; ++depth) {
      deep_empty = @[ deep_empty ];
    }

    NSScriptCommand* chrome_cmd = [move_desc createCommandInstance];
    chrome_cmd.directParameter = deep_empty;
    chrome_cmd.arguments = @{
      kToLocationArgument : [[NSPositionalSpecifier alloc]
          initWithPosition:NSPositionBefore
           objectSpecifier:window1.objectSpecifier],
    };
    id chrome_result = [chrome_cmd executeCommand];

    NSMoveCommand* stock_cmd =
        [[NSMoveCommand alloc] initWithCommandDescription:move_desc];
    stock_cmd.directParameter = deep_empty;
    stock_cmd.arguments = @{
      kToLocationArgument : [[NSPositionalSpecifier alloc]
          initWithPosition:NSPositionBefore
           objectSpecifier:window1.objectSpecifier],
    };
    id stock_result = [stock_cmd executeCommand];

    EXPECT_EQ(stock_cmd.scriptErrorNumber, chrome_cmd.scriptErrorNumber);
    EXPECT_EQ(stock_result == nil, chrome_result == nil);
  }

  // None of the non-tab moves mutated browser tabs.
  EXPECT_EQ((std::vector<content::WebContents*>{tab_a, tab_b}),
            GetTabWebContentsOrder(browser()));
}

}  // namespace

}  // namespace AppleScript
