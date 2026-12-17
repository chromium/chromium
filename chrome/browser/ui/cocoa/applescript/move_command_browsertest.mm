// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/ui/cocoa/applescript/move_command.h"

#import <AppKit/AppKit.h>
#include <Carbon/Carbon.h>
#import <Foundation/Foundation.h>

#include <optional>
#include <string>
#include <vector>

#import "base/apple/foundation_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#import "chrome/browser/ui/cocoa/applescript/applescript_test_utils.h"
#import "chrome/browser/ui/cocoa/applescript/constants_applescript.h"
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

  CloseBrowserSynchronously(second_browser);
}

}  // namespace

}  // namespace AppleScript
