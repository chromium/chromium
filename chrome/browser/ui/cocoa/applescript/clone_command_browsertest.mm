// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/ui/cocoa/applescript/clone_command.h"

#include <Carbon/Carbon.h>
#import <Foundation/Foundation.h>

#include <string>
#include <vector>

#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#import "chrome/browser/ui/cocoa/applescript/applescript_test_utils.h"
#import "chrome/browser/ui/cocoa/applescript/constants_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/tab_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/window_applescript.h"
#include "chrome/browser/ui/tabs/tab_muted_utils.h"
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

using CloneCommandAppleScriptTest = InProcessBrowserTest;
using CloneEventResult = AppleEventResult;

// Dispatches a raw AppleScript `duplicate` (`coreclon`) Apple event and returns
// the reply's direct object descriptor and error details.
CloneEventResult ExecuteCloneEvent(
    NSAppleEventDescriptor* direct_object,
    NSAppleEventDescriptor* to_location = nil,
    NSAppleEventDescriptor* with_properties = nil) {
  NSAppleEventDescriptor* event =
      [NSAppleEventDescriptor appleEventWithEventClass:kAECoreSuite
                                               eventID:kAEClone
                                      targetDescriptor:nil
                                              returnID:kAutoGenerateReturnID
                                         transactionID:kAnyTransactionID];
  if (direct_object) {
    [event setParamDescriptor:direct_object forKeyword:keyDirectObject];
  }
  if (to_location) {
    [event setParamDescriptor:to_location forKeyword:keyAEInsertHere];
  }
  if (with_properties) {
    [event setParamDescriptor:with_properties forKeyword:keyAEPropData];
  }
  return DispatchAppleEventWithResult(event);
}

IN_PROC_BROWSER_TEST_F(CloneCommandAppleScriptTest, DuplicateInPlace) {
  ASSERT_TRUE(EnsureAppleScriptSuiteLoaded());
  ASSERT_TRUE(embedded_test_server()->Start());

  // Verify the SDEF metadata for `duplicate`.
  NSScriptCommandDescription* clone_desc =
      [NSScriptSuiteRegistry.sharedScriptSuiteRegistry
          commandDescriptionWithAppleEventClass:kAECoreSuite
                              andAppleEventCode:kAEClone];
  ASSERT_TRUE(clone_desc);
  EXPECT_NSEQ(@"ChromeCloneCommand", clone_desc.commandClassName);
  EXPECT_EQ(FourCharCode{keyAEInsertHere},
            [clone_desc appleEventCodeForArgumentWithName:kToLocationArgument]);
  EXPECT_TRUE([clone_desc isOptionalArgumentWithName:kToLocationArgument]);
  EXPECT_EQ(
      FourCharCode{keyAEPropData},
      [clone_desc appleEventCodeForArgumentWithName:kWithPropertiesArgument]);
  EXPECT_TRUE([clone_desc isOptionalArgumentWithName:kWithPropertiesArgument]);

  const GURL url1 = embedded_test_server()->GetURL("/title1.html");
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  const GURL url3 = embedded_test_server()->GetURL("/title3.html");

  // Create 3 tabs [A, B, C]: give B navigation history, sessionStorage, and
  // audio mute state, and keep C active so we can verify duplication preserves
  // the active tab.
  content::WebContents* tab_a =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(tab_a, url1));

  content::WebContents* tab_b =
      chrome::AddSelectedTabWithURL(browser(), url1, ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(tab_b));
  ASSERT_TRUE(content::NavigateToURL(tab_b, url2));
  ASSERT_TRUE(tab_b->GetController().CanGoBack());
  ASSERT_TRUE(
      content::ExecJs(tab_b, "sessionStorage.setItem('dupKey', 'preserved');"));
  SetTabAudioMuted(tab_b, true, TabMutedReason::kAppleScript, std::string());

  content::WebContents* tab_c =
      chrome::AddSelectedTabWithURL(browser(), url3, ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(tab_c));
  ASSERT_EQ(tab_c, browser()->GetTabStripModel()->GetActiveWebContents());

  WindowAppleScript* window1 =
      [[WindowAppleScript alloc] initWithBrowser:browser()];
  TabAppleScript* tab_b_script =
      [[TabAppleScript alloc] initWithWebContents:tab_b];

  // 1. In-place duplication (`duplicate tab 2 of window 1`, omitting `to`):
  // inserts immediately after B ([A, B, B', C]), preserves active tab C,
  // copies navigation history, sessionStorage, and muted state, and loads in
  // the background via `LoadIfNecessary()`.
  content::WebContents* tab_b_copy = nullptr;
  {
    CloneEventResult result =
        ExecuteCloneEvent(MakeTabIndexSpecifier(window1, 1).descriptor);
    ASSERT_EQ(0, result.error_number);
    TabAppleScript* dup_tab = ResolveTabFromDescriptor(result.descriptor);
    ASSERT_TRUE(dup_tab);
    tab_b_copy = dup_tab.webContents;
    ASSERT_TRUE(tab_b_copy);
    EXPECT_NE(tab_b, tab_b_copy);
    EXPECT_NSNE(tab_b_script.uniqueID, dup_tab.uniqueID);
    EXPECT_NSEQ(window1, dup_tab.window);
    EXPECT_NSEQ(@3, dup_tab.index);

    EXPECT_EQ(
        (std::vector<content::WebContents*>{tab_a, tab_b, tab_b_copy, tab_c}),
        GetTabWebContentsOrder(browser()));
    EXPECT_EQ(tab_c, browser()->GetTabStripModel()->GetActiveWebContents());
    EXPECT_TRUE(tab_b_copy->IsAudioMuted());
    EXPECT_TRUE(dup_tab.muted);

    // Wait for the background `LoadIfNecessary()` navigation to finish and
    // verify cloned sessionStorage (independent from source) and back history.
    ASSERT_TRUE(content::WaitForLoadStop(tab_b_copy));
    EXPECT_EQ(url2, tab_b_copy->GetLastCommittedURL());
    EXPECT_EQ("preserved",
              content::EvalJs(tab_b_copy, "sessionStorage.getItem('dupKey')"));
    ASSERT_TRUE(content::ExecJs(tab_b_copy,
                                "sessionStorage.setItem('dupKey', 'fork');"));
    EXPECT_EQ("preserved",
              content::EvalJs(tab_b, "sessionStorage.getItem('dupKey')"));

    EXPECT_TRUE(tab_b_copy->GetController().CanGoBack());
    tab_b_copy->GetController().GoBack();
    ASSERT_TRUE(content::WaitForLoadStop(tab_b_copy));
    EXPECT_EQ(url1, tab_b_copy->GetLastCommittedURL());
    EXPECT_EQ(url2, tab_b->GetLastCommittedURL());
  }

  // 2. `duplicate active tab of window 1` (no `to`): inserts right after C
  // ([A, B, B', C, C']) and keeps C active.
  {
    CloneEventResult result =
        ExecuteCloneEvent(MakeActiveTabSpecifier(window1).descriptor);
    ASSERT_EQ(0, result.error_number);
    TabAppleScript* dup_tab = ResolveTabFromDescriptor(result.descriptor);
    ASSERT_TRUE(dup_tab);
    content::WebContents* tab_c_copy = dup_tab.webContents;
    ASSERT_TRUE(tab_c_copy);
    EXPECT_NE(tab_c, tab_c_copy);
    EXPECT_EQ((std::vector<content::WebContents*>{tab_a, tab_b, tab_b_copy,
                                                  tab_c, tab_c_copy}),
              GetTabWebContentsOrder(browser()));
    EXPECT_EQ(tab_c, browser()->GetTabStripModel()->GetActiveWebContents());
    ASSERT_TRUE(content::WaitForLoadStop(tab_c_copy));
    EXPECT_EQ(url3, tab_c_copy->GetLastCommittedURL());
  }
}

IN_PROC_BROWSER_TEST_F(CloneCommandAppleScriptTest, DuplicateWithinWindow) {
  ASSERT_TRUE(EnsureAppleScriptSuiteLoaded());
  ASSERT_TRUE(embedded_test_server()->Start());

  const GURL url1 = embedded_test_server()->GetURL("/title1.html");
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  const GURL url3 = embedded_test_server()->GetURL("/title3.html");

  content::WebContents* tab_a =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(tab_a, url1));
  content::WebContents* tab_b =
      chrome::AddSelectedTabWithURL(browser(), url2, ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(tab_b));
  content::WebContents* tab_c =
      chrome::AddSelectedTabWithURL(browser(), url3, ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(tab_c));
  ASSERT_EQ(tab_c, browser()->GetTabStripModel()->GetActiveWebContents());

  WindowAppleScript* window1 =
      [[WindowAppleScript alloc] initWithBrowser:browser()];

  // Explicit within-window locations: `beginning of tabs`, `end of window`,
  // `before active tab`, `after active tab`, and bare `window 1`.
  {
    // `duplicate tab 3 of window 1 to beginning of tabs of window 1` -> C' at 0
    CloneEventResult result = ExecuteCloneEvent(
        MakeTabIndexSpecifier(window1, 2).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabsPropertySpecifier(window1).descriptor, kAEBeginning));
    ASSERT_EQ(0, result.error_number);
    TabAppleScript* dup_tab = ResolveTabFromDescriptor(result.descriptor);
    ASSERT_TRUE(dup_tab);
    EXPECT_NSEQ(@1, dup_tab.index);
    EXPECT_EQ(dup_tab.webContents,
              browser()->GetTabStripModel()->GetWebContentsAt(0));
    EXPECT_EQ(tab_c, browser()->GetTabStripModel()->GetActiveWebContents());
  }

  {
    // `duplicate tab 1 of window 1 to end of window 1` -> appended at end.
    const int count_before = browser()->GetTabStripModel()->count();
    CloneEventResult result =
        ExecuteCloneEvent(MakeTabIndexSpecifier(window1, 0).descriptor,
                          MakeInsertionLocationDescriptor(
                              window1.objectSpecifier.descriptor, kAEEnd));
    ASSERT_EQ(0, result.error_number);
    TabAppleScript* dup_tab = ResolveTabFromDescriptor(result.descriptor);
    ASSERT_TRUE(dup_tab);
    EXPECT_EQ(count_before + 1, browser()->GetTabStripModel()->count());
    EXPECT_EQ(dup_tab.webContents,
              browser()->GetTabStripModel()->GetWebContentsAt(count_before));
  }

  {
    // `duplicate tab 1 of window 1 to before active tab of window 1`.
    const int active_index_before =
        browser()->GetTabStripModel()->active_index();
    CloneEventResult result = ExecuteCloneEvent(
        MakeTabIndexSpecifier(window1, 0).descriptor,
        MakeInsertionLocationDescriptor(
            MakeActiveTabSpecifier(window1).descriptor, kAEBefore));
    ASSERT_EQ(0, result.error_number);
    TabAppleScript* dup_tab = ResolveTabFromDescriptor(result.descriptor);
    ASSERT_TRUE(dup_tab);
    EXPECT_EQ(
        dup_tab.webContents,
        browser()->GetTabStripModel()->GetWebContentsAt(active_index_before));
    EXPECT_EQ(tab_c, browser()->GetTabStripModel()->GetActiveWebContents());
  }

  {
    // `duplicate tab 1 of window 1 to after active tab of window 1`.
    const int active_index_before =
        browser()->GetTabStripModel()->active_index();
    CloneEventResult result = ExecuteCloneEvent(
        MakeTabIndexSpecifier(window1, 0).descriptor,
        MakeInsertionLocationDescriptor(
            MakeActiveTabSpecifier(window1).descriptor, kAEAfter));
    ASSERT_EQ(0, result.error_number);
    TabAppleScript* dup_tab = ResolveTabFromDescriptor(result.descriptor);
    ASSERT_TRUE(dup_tab);
    EXPECT_EQ(dup_tab.webContents,
              browser()->GetTabStripModel()->GetWebContentsAt(
                  active_index_before + 1));
    EXPECT_EQ(tab_c, browser()->GetTabStripModel()->GetActiveWebContents());
  }

  {
    // `duplicate tab 1 of window 1 to window 1` (bare window appends at end).
    const int count_before = browser()->GetTabStripModel()->count();
    CloneEventResult result =
        ExecuteCloneEvent(MakeTabIndexSpecifier(window1, 0).descriptor,
                          window1.objectSpecifier.descriptor);
    ASSERT_EQ(0, result.error_number);
    TabAppleScript* dup_tab = ResolveTabFromDescriptor(result.descriptor);
    ASSERT_TRUE(dup_tab);
    EXPECT_EQ(count_before + 1, browser()->GetTabStripModel()->count());
    EXPECT_EQ(dup_tab.webContents,
              browser()->GetTabStripModel()->GetWebContentsAt(count_before));
  }
}

IN_PROC_BROWSER_TEST_F(CloneCommandAppleScriptTest, DuplicateAcrossWindows) {
  ASSERT_TRUE(EnsureAppleScriptSuiteLoaded());
  ASSERT_TRUE(embedded_test_server()->Start());

  const GURL url1 = embedded_test_server()->GetURL("/title1.html");
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  const GURL url3 = embedded_test_server()->GetURL("/title3.html");

  content::WebContents* win1_tab1 =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(win1_tab1, url1));
  content::WebContents* win1_tab2 =
      chrome::AddSelectedTabWithURL(browser(), url1, ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(win1_tab2));
  ASSERT_TRUE(content::NavigateToURL(win1_tab2, url2));
  ASSERT_TRUE(
      content::ExecJs(win1_tab2, "sessionStorage.setItem('crossWin', 'ok');"));
  SetTabAudioMuted(win1_tab2, true, TabMutedReason::kAppleScript,
                   std::string());

  BrowserWindowInterface* second_browser =
      CreateBrowser(browser()->GetProfile());
  ASSERT_TRUE(second_browser);
  content::WebContents* win2_tab1 =
      second_browser->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(win2_tab1, url3));

  WindowAppleScript* window1 =
      [[WindowAppleScript alloc] initWithBrowser:browser()];
  WindowAppleScript* window2 =
      [[WindowAppleScript alloc] initWithBrowser:second_browser];

  // Cross-window `duplicate tab 2 of window 1 to end of tabs of window 2`:
  // leaves window 1 intact, appends clone to window 2, preserves active tab
  // in window 2, and preserves history, sessionStorage, and muted state.
  {
    CloneEventResult result = ExecuteCloneEvent(
        MakeTabIndexSpecifier(window1, 1).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabsPropertySpecifier(window2).descriptor, kAEEnd));
    ASSERT_EQ(0, result.error_number);
    TabAppleScript* dup_tab = ResolveTabFromDescriptor(result.descriptor);
    ASSERT_TRUE(dup_tab);
    content::WebContents* dup_end = dup_tab.webContents;
    ASSERT_TRUE(dup_end);
    EXPECT_NE(win1_tab2, dup_end);
    EXPECT_NSEQ(window2, dup_tab.window);
    EXPECT_NSEQ(@2, dup_tab.index);

    EXPECT_EQ((std::vector<content::WebContents*>{win1_tab1, win1_tab2}),
              GetTabWebContentsOrder(browser()));
    EXPECT_EQ((std::vector<content::WebContents*>{win2_tab1, dup_end}),
              GetTabWebContentsOrder(second_browser));
    EXPECT_EQ(win2_tab1,
              second_browser->GetTabStripModel()->GetActiveWebContents());
    EXPECT_TRUE(dup_end->IsAudioMuted());

    ASSERT_TRUE(content::WaitForLoadStop(dup_end));
    EXPECT_EQ(url2, dup_end->GetLastCommittedURL());
    EXPECT_TRUE(dup_end->GetController().CanGoBack());
    EXPECT_EQ("ok",
              content::EvalJs(dup_end, "sessionStorage.getItem('crossWin')"));
  }

  // Cross-window `before tab 1 of window 2` and bare `window 2`.
  {
    CloneEventResult result = ExecuteCloneEvent(
        MakeTabIndexSpecifier(window1, 0).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabIndexSpecifier(window2, 0).descriptor, kAEBefore));
    ASSERT_EQ(0, result.error_number);
    TabAppleScript* dup_before = ResolveTabFromDescriptor(result.descriptor);
    ASSERT_TRUE(dup_before);
    EXPECT_EQ(dup_before.webContents,
              second_browser->GetTabStripModel()->GetWebContentsAt(0));

    CloneEventResult bare_result =
        ExecuteCloneEvent(MakeTabIndexSpecifier(window1, 0).descriptor,
                          window2.objectSpecifier.descriptor);
    ASSERT_EQ(0, bare_result.error_number);
    TabAppleScript* dup_bare = ResolveTabFromDescriptor(bare_result.descriptor);
    ASSERT_TRUE(dup_bare);
    EXPECT_EQ(dup_bare.webContents,
              second_browser->GetTabStripModel()->GetWebContentsAt(3));
  }

  // Cross-window duplication between two incognito windows in the same OTR
  // profile succeeds.
  {
    BrowserWindowInterface* incog1 = CreateIncognitoBrowser();
    BrowserWindowInterface* incog2 =
        CreateIncognitoBrowser(incog1->GetProfile());
    ASSERT_TRUE(incog1);
    ASSERT_TRUE(incog2);
    ASSERT_TRUE(content::NavigateToURL(
        incog1->GetTabStripModel()->GetActiveWebContents(), url1));

    WindowAppleScript* incog_win1 =
        [[WindowAppleScript alloc] initWithBrowser:incog1];
    WindowAppleScript* incog_win2 =
        [[WindowAppleScript alloc] initWithBrowser:incog2];

    CloneEventResult result = ExecuteCloneEvent(
        MakeTabIndexSpecifier(incog_win1, 0).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabsPropertySpecifier(incog_win2).descriptor, kAEEnd));
    ASSERT_EQ(0, result.error_number);
    TabAppleScript* dup_incog = ResolveTabFromDescriptor(result.descriptor);
    ASSERT_TRUE(dup_incog);
    EXPECT_NSEQ(incog_win2, dup_incog.window);
    EXPECT_EQ(1, incog1->GetTabStripModel()->count());
    EXPECT_EQ(2, incog2->GetTabStripModel()->count());
    ASSERT_TRUE(content::WaitForLoadStop(dup_incog.webContents));
    EXPECT_EQ(url1, dup_incog.webContents->GetLastCommittedURL());

    CloseBrowserSynchronously(incog2);
    CloseBrowserSynchronously(incog1);
  }

  // Cross-window duplication between two guest windows in the same guest
  // profile succeeds.
  {
    BrowserWindowInterface* guest1 = CreateGuestBrowser();
    BrowserWindowInterface* guest2 = CreateBrowser(guest1->GetProfile());
    ASSERT_TRUE(guest1);
    ASSERT_TRUE(guest2);
    ASSERT_TRUE(content::NavigateToURL(
        guest1->GetTabStripModel()->GetActiveWebContents(), url1));

    WindowAppleScript* guest_win1 =
        [[WindowAppleScript alloc] initWithBrowser:guest1];
    WindowAppleScript* guest_win2 =
        [[WindowAppleScript alloc] initWithBrowser:guest2];

    CloneEventResult result = ExecuteCloneEvent(
        MakeTabIndexSpecifier(guest_win1, 0).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabsPropertySpecifier(guest_win2).descriptor, kAEEnd));
    ASSERT_EQ(0, result.error_number);
    TabAppleScript* dup_guest = ResolveTabFromDescriptor(result.descriptor);
    ASSERT_TRUE(dup_guest);
    EXPECT_NSEQ(guest_win2, dup_guest.window);
    EXPECT_EQ(1, guest1->GetTabStripModel()->count());
    EXPECT_EQ(2, guest2->GetTabStripModel()->count());

    CloseBrowserSynchronously(guest2);
    CloseBrowserSynchronously(guest1);
  }

  CloseBrowserSynchronously(second_browser);
}

}  // namespace

}  // namespace AppleScript
