// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/ui/cocoa/applescript/clone_command.h"

#include <Carbon/Carbon.h>
#import <Foundation/Foundation.h>

#include <optional>
#include <string>
#include <utility>
#include <vector>

#import "base/apple/foundation_util.h"
#include "base/strings/sys_string_conversions.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#import "chrome/browser/ui/cocoa/applescript/applescript_test_utils.h"
#import "chrome/browser/ui/cocoa/applescript/constants_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/error_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/tab_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/window_applescript.h"
#include "chrome/browser/ui/tabs/tab_muted_utils.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/prefs/pref_service.h"
#include "components/tab_groups/tab_group_id.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_frame_host.h"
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

IN_PROC_BROWSER_TEST_F(CloneCommandAppleScriptTest, DuplicateWithProperties) {
  ASSERT_TRUE(EnsureAppleScriptSuiteLoaded());
  ASSERT_TRUE(embedded_test_server()->Start());

  const GURL url1 = embedded_test_server()->GetURL("/title1.html");
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  const GURL url3 = embedded_test_server()->GetURL("/title3.html");

  // Set up window1 = [P0(pinned, muted), G0(group1, url1->url2), G1(group1)].
  content::WebContents* p0 =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(p0, url1));
  SetTabAudioMuted(p0, true, TabMutedReason::kAppleScript, std::string());

  content::WebContents* g0 =
      chrome::AddSelectedTabWithURL(browser(), url1, ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(g0));
  ASSERT_TRUE(content::NavigateToURL(g0, url2));

  content::WebContents* g1 =
      chrome::AddSelectedTabWithURL(browser(), url3, ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(g1));

  browser()->GetTabStripModel()->SetTabPinned(0, true);
  tab_groups::TabGroupId group_id =
      browser()->GetTabStripModel()->AddToNewGroup({1, 2});

  WindowAppleScript* window1 =
      [[WindowAppleScript alloc] initWithBrowser:browser()];

  // 1. `duplicate tab 2 of window 1 with properties {URL: url3, muted: true}`:
  // navigates clone to url3 while preserving back history to url2, sets muted
  // via `typeTrue`, and stays unpinned inside `group_id`.
  {
    NSAppleEventDescriptor* props = [NSAppleEventDescriptor recordDescriptor];
    [props setDescriptor:[NSAppleEventDescriptor
                             descriptorWithString:base::SysUTF8ToNSString(
                                                      url3.spec())]
              forKeyword:'URL '];
    [props setDescriptor:[NSAppleEventDescriptor
                             descriptorWithDescriptorType:typeTrue
                                                    bytes:nullptr
                                                   length:0]
              forKeyword:'CrMu'];

    CloneEventResult result = ExecuteCloneEvent(
        MakeTabIndexSpecifier(window1, 1).descriptor, nil, props);
    ASSERT_EQ(0, result.error_number);
    TabAppleScript* dup_tab = ResolveTabFromDescriptor(result.descriptor);
    ASSERT_TRUE(dup_tab);
    content::WebContents* dup_wc = dup_tab.webContents;
    ASSERT_TRUE(dup_wc);
    EXPECT_TRUE(dup_wc->IsAudioMuted());
    EXPECT_FALSE(dup_tab.pinned);
    EXPECT_EQ(group_id, browser()->GetTabStripModel()->GetTabGroupForTab(2));
    EXPECT_EQ(g1, browser()->GetTabStripModel()->GetActiveWebContents());

    ASSERT_TRUE(content::WaitForLoadStop(dup_wc));
    EXPECT_EQ(url3, dup_wc->GetLastCommittedURL());
    EXPECT_TRUE(dup_wc->GetController().CanGoBack());
    dup_wc->GetController().GoBack();
    ASSERT_TRUE(content::WaitForLoadStop(dup_wc));
    EXPECT_EQ(url2, dup_wc->GetLastCommittedURL());
    // Original G0 is untouched.
    EXPECT_FALSE(g0->IsAudioMuted());
    EXPECT_EQ(url2, g0->GetLastCommittedURL());
  }

  // 2. `duplicate G0 with properties {pinned: true}`: places clone in the
  // pinned section (not in `group_id`), leaving G0 unpinned and grouped.
  {
    NSAppleEventDescriptor* props = [NSAppleEventDescriptor recordDescriptor];
    [props setDescriptor:[NSAppleEventDescriptor descriptorWithBoolean:YES]
              forKeyword:'CrPn'];

    const int g0_index =
        browser()->GetTabStripModel()->GetIndexOfWebContents(g0);
    ASSERT_NE(TabStripModel::kNoTab, g0_index);
    CloneEventResult result = ExecuteCloneEvent(
        MakeTabIndexSpecifier(window1, g0_index).descriptor, nil, props);
    ASSERT_EQ(0, result.error_number);
    TabAppleScript* dup_tab = ResolveTabFromDescriptor(result.descriptor);
    ASSERT_TRUE(dup_tab);
    EXPECT_TRUE(dup_tab.pinned);
    EXPECT_NSEQ(@2, dup_tab.index);
    EXPECT_EQ(std::nullopt,
              browser()->GetTabStripModel()->GetTabGroupForTab(1));
    EXPECT_FALSE(browser()->GetTabStripModel()->IsTabPinned(
        browser()->GetTabStripModel()->GetIndexOfWebContents(g0)));
  }

  // 3. `duplicate P0 with properties {pinned: false, muted: false}` (using
  // `typeFalse`): overrides both pinned and muted, placing clone at the start
  // of the unpinned section (ungrouped), leaving P0 pinned and muted.
  {
    NSAppleEventDescriptor* props = [NSAppleEventDescriptor recordDescriptor];
    [props setDescriptor:[NSAppleEventDescriptor
                             descriptorWithDescriptorType:typeFalse
                                                    bytes:nullptr
                                                   length:0]
              forKeyword:'CrPn'];
    [props setDescriptor:[NSAppleEventDescriptor descriptorWithBoolean:NO]
              forKeyword:'CrMu'];

    CloneEventResult result = ExecuteCloneEvent(
        MakeTabIndexSpecifier(window1, 0).descriptor, nil, props);
    ASSERT_EQ(0, result.error_number);
    TabAppleScript* dup_tab = ResolveTabFromDescriptor(result.descriptor);
    ASSERT_TRUE(dup_tab);
    EXPECT_FALSE(dup_tab.pinned);
    EXPECT_FALSE(dup_tab.muted);
    const int pinned_count =
        browser()->GetTabStripModel()->IndexOfFirstNonPinnedTab();
    EXPECT_EQ(dup_tab.webContents,
              browser()->GetTabStripModel()->GetWebContentsAt(pinned_count));
    EXPECT_EQ(std::nullopt,
              browser()->GetTabStripModel()->GetTabGroupForTab(pinned_count));
    EXPECT_TRUE(browser()->GetTabStripModel()->IsTabPinned(0));
    EXPECT_TRUE(p0->IsAudioMuted());
  }

  // 4. Nested property specifiers inside `WithProperties`
  // (`with properties {URL: URL of tab 1 of window 1, muted: muted of tab 1 of
  // window 1, pinned: pinned of tab 3 of window 1}`) and multi-tab list with
  // `WithProperties`.
  {
    NSScriptObjectSpecifier* tab0_spec = MakeTabIndexSpecifier(window1, 0);
    NSPropertySpecifier* url_of_tab0 = [[NSPropertySpecifier alloc]
        initWithContainerClassDescription:tab0_spec.keyClassDescription
                       containerSpecifier:tab0_spec
                                      key:kURLProperty];
    NSPropertySpecifier* muted_of_tab0 = [[NSPropertySpecifier alloc]
        initWithContainerClassDescription:tab0_spec.keyClassDescription
                       containerSpecifier:tab0_spec
                                      key:kMutedProperty];
    NSScriptObjectSpecifier* tab2_spec = MakeTabIndexSpecifier(window1, 2);
    NSPropertySpecifier* pinned_of_tab2 = [[NSPropertySpecifier alloc]
        initWithContainerClassDescription:tab2_spec.keyClassDescription
                       containerSpecifier:tab2_spec
                                      key:kPinnedProperty];
    NSAppleEventDescriptor* props = [NSAppleEventDescriptor recordDescriptor];
    [props setDescriptor:url_of_tab0.descriptor forKeyword:'URL '];
    [props setDescriptor:muted_of_tab0.descriptor forKeyword:'CrMu'];
    [props setDescriptor:pinned_of_tab2.descriptor forKeyword:'CrPn'];

    NSAppleEventDescriptor* list_desc = [NSAppleEventDescriptor listDescriptor];
    [list_desc insertDescriptor:MakeTabIndexSpecifier(window1, 0).descriptor
                        atIndex:1];
    [list_desc insertDescriptor:MakeTabIndexSpecifier(window1, 2).descriptor
                        atIndex:2];

    CloneEventResult result = ExecuteCloneEvent(
        list_desc,
        MakeInsertionLocationDescriptor(
            MakeTabsPropertySpecifier(window1).descriptor, kAEEnd),
        props);
    ASSERT_EQ(0, result.error_number);
    NSArray<TabAppleScript*>* dup_tabs =
        ResolveTabListFromDescriptor(result.descriptor);
    ASSERT_EQ(2u, dup_tabs.count);
    for (TabAppleScript* dup_tab in dup_tabs) {
      EXPECT_TRUE(dup_tab.muted);
      EXPECT_FALSE(dup_tab.pinned);
      ASSERT_TRUE(content::WaitForLoadStop(dup_tab.webContents));
      EXPECT_EQ(url1, dup_tab.webContents->GetLastCommittedURL());
    }
  }

  // 5. Empty record `{}` (`typeAERecord` and 0-item `typeAEList`) and
  // programmatic `NSDictionary` `WithProperties` succeed.
  {
    const int count_before = browser()->GetTabStripModel()->count();
    CloneEventResult empty_rec =
        ExecuteCloneEvent(MakeTabIndexSpecifier(window1, 0).descriptor, nil,
                          [NSAppleEventDescriptor recordDescriptor]);
    EXPECT_EQ(0, empty_rec.error_number);
    EXPECT_EQ(count_before + 1, browser()->GetTabStripModel()->count());

    CloneEventResult empty_list =
        ExecuteCloneEvent(MakeTabIndexSpecifier(window1, 0).descriptor, nil,
                          [NSAppleEventDescriptor listDescriptor]);
    EXPECT_EQ(0, empty_list.error_number);
    EXPECT_EQ(count_before + 2, browser()->GetTabStripModel()->count());

    NSScriptCommandDescription* clone_desc =
        [NSScriptSuiteRegistry.sharedScriptSuiteRegistry
            commandDescriptionWithAppleEventClass:kAECoreSuite
                                andAppleEventCode:kAEClone];
    ASSERT_TRUE(clone_desc);
    NSScriptCommand* dict_cmd = [clone_desc createCommandInstance];
    dict_cmd.receiversSpecifier = MakeTabIndexSpecifier(window1, 0);
    dict_cmd.arguments = @{
      kWithPropertiesArgument : @{
        kURLProperty : base::SysUTF8ToNSString(url2.spec()),
        kMutedProperty : @NO,
        kPinnedProperty : @NO,
      },
    };
    id dict_result = [dict_cmd executeCommand];
    ASSERT_EQ(0, dict_cmd.scriptErrorNumber);
    NSScriptObjectSpecifier* spec =
        base::apple::ObjCCast<NSScriptObjectSpecifier>(dict_result);
    ASSERT_TRUE(spec);
    TabAppleScript* dict_tab = base::apple::ObjCCast<TabAppleScript>(
        spec.objectsByEvaluatingSpecifier);
    ASSERT_TRUE(dict_tab);
    EXPECT_FALSE(dict_tab.muted);
    EXPECT_FALSE(dict_tab.pinned);
    ASSERT_TRUE(content::WaitForLoadStop(dict_tab.webContents));
    EXPECT_EQ(url2, dict_tab.webContents->GetLastCommittedURL());
  }

  // 6. `javascript:` URL respects `prefs::kAllowJavascriptAppleEvents`.
  {
    PrefService* prefs = browser()->GetProfile()->GetPrefs();
    prefs->SetBoolean(prefs::kAllowJavascriptAppleEvents, false);

    NSAppleEventDescriptor* js_props =
        [NSAppleEventDescriptor recordDescriptor];
    [js_props setDescriptor:[NSAppleEventDescriptor
                                descriptorWithString:@"javascript:void(0)"]
                 forKeyword:'URL '];

    const int count_before = browser()->GetTabStripModel()->count();
    CloneEventResult blocked = ExecuteCloneEvent(
        MakeTabIndexSpecifier(window1, 0).descriptor, nil, js_props);
    EXPECT_EQ(std::to_underlying(Error::kJavaScriptUnsupported),
              blocked.error_number);
    EXPECT_EQ(count_before, browser()->GetTabStripModel()->count());

    prefs->SetBoolean(prefs::kAllowJavascriptAppleEvents, true);
    CloneEventResult allowed = ExecuteCloneEvent(
        MakeTabIndexSpecifier(window1, 0).descriptor, nil, js_props);
    ASSERT_EQ(0, allowed.error_number);
    EXPECT_EQ(count_before + 1, browser()->GetTabStripModel()->count());
    TabAppleScript* allowed_tab = ResolveTabFromDescriptor(allowed.descriptor);
    ASSERT_TRUE(allowed_tab);
    ASSERT_TRUE(allowed_tab.webContents);
    // Verify the duplicated tab actually committed its cloned page in the
    // primary main frame instead of staying on an empty initial document with
    // `needs_reload_` cleared.
    ASSERT_TRUE(content::WaitForLoadStop(allowed_tab.webContents));
    EXPECT_TRUE(
        allowed_tab.webContents->GetPrimaryMainFrame()->IsRenderFrameLive());
    EXPECT_FALSE(
        allowed_tab.webContents->GetController().IsInitialNavigation());
    EXPECT_EQ(
        url1,
        allowed_tab.webContents->GetPrimaryMainFrame()->GetLastCommittedURL());
  }

  // 7. Invalid `WithProperties` inputs fail atomically without creating tabs.
  {
    const int count_before = browser()->GetTabStripModel()->count();

    // Read-only property (`title` / `'pnam'`) -> `errAENotModifiable`.
    NSAppleEventDescriptor* readonly_props =
        [NSAppleEventDescriptor recordDescriptor];
    [readonly_props
        setDescriptor:[NSAppleEventDescriptor descriptorWithString:@"Nope"]
           forKeyword:'pnam'];
    EXPECT_EQ(errAENotModifiable,
              ExecuteCloneEvent(MakeTabIndexSpecifier(window1, 0).descriptor,
                                nil, readonly_props)
                  .error_number);

    // Unknown property (`'XXXX'`) -> `errAECoercionFail`.
    NSAppleEventDescriptor* unknown_props =
        [NSAppleEventDescriptor recordDescriptor];
    [unknown_props
        setDescriptor:[NSAppleEventDescriptor descriptorWithString:@"Nope"]
           forKeyword:'XXXX'];
    EXPECT_EQ(errAECoercionFail,
              ExecuteCloneEvent(MakeTabIndexSpecifier(window1, 0).descriptor,
                                nil, unknown_props)
                  .error_number);

    // Wrong types (`muted: missing value`, `pinned: "not a bool"`, `pinned:
    // 42`, `URL: {}`, `URL: missing value`, non-record `WithProperties`,
    // non-empty list).
    NSAppleEventDescriptor* missing_value =
        [NSAppleEventDescriptor descriptorWithTypeCode:cMissingValue];
    NSAppleEventDescriptor* bad_muted =
        [NSAppleEventDescriptor recordDescriptor];
    [bad_muted setDescriptor:missing_value forKeyword:'CrMu'];
    EXPECT_EQ(errAECoercionFail,
              ExecuteCloneEvent(MakeTabIndexSpecifier(window1, 0).descriptor,
                                nil, bad_muted)
                  .error_number);

    NSAppleEventDescriptor* bad_pinned =
        [NSAppleEventDescriptor recordDescriptor];
    [bad_pinned setDescriptor:[NSAppleEventDescriptor
                                  descriptorWithString:@"not a bool"]
                   forKeyword:'CrPn'];
    EXPECT_EQ(errAECoercionFail,
              ExecuteCloneEvent(MakeTabIndexSpecifier(window1, 0).descriptor,
                                nil, bad_pinned)
                  .error_number);

    NSAppleEventDescriptor* bad_pinned_int =
        [NSAppleEventDescriptor recordDescriptor];
    [bad_pinned_int
        setDescriptor:[NSAppleEventDescriptor descriptorWithInt32:42]
           forKeyword:'CrPn'];
    EXPECT_EQ(errAECoercionFail,
              ExecuteCloneEvent(MakeTabIndexSpecifier(window1, 0).descriptor,
                                nil, bad_pinned_int)
                  .error_number);

    NSAppleEventDescriptor* bad_url_record =
        [NSAppleEventDescriptor recordDescriptor];
    [bad_url_record setDescriptor:[NSAppleEventDescriptor recordDescriptor]
                       forKeyword:'URL '];
    EXPECT_EQ(errAECoercionFail,
              ExecuteCloneEvent(MakeTabIndexSpecifier(window1, 0).descriptor,
                                nil, bad_url_record)
                  .error_number);

    NSAppleEventDescriptor* bad_url_missing =
        [NSAppleEventDescriptor recordDescriptor];
    [bad_url_missing setDescriptor:missing_value forKeyword:'URL '];
    EXPECT_EQ(errAECoercionFail,
              ExecuteCloneEvent(MakeTabIndexSpecifier(window1, 0).descriptor,
                                nil, bad_url_missing)
                  .error_number);

    EXPECT_EQ(errAECoercionFail,
              ExecuteCloneEvent(
                  MakeTabIndexSpecifier(window1, 0).descriptor, nil,
                  [NSAppleEventDescriptor descriptorWithString:@"not a record"])
                  .error_number);

    NSAppleEventDescriptor* non_empty_list =
        [NSAppleEventDescriptor listDescriptor];
    [non_empty_list
        insertDescriptor:[NSAppleEventDescriptor descriptorWithInt32:1]
                 atIndex:1];
    EXPECT_EQ(errAECoercionFail,
              ExecuteCloneEvent(MakeTabIndexSpecifier(window1, 0).descriptor,
                                nil, non_empty_list)
                  .error_number);

    // Invalid URL syntax -> `Error::kInvalidURL`.
    NSAppleEventDescriptor* invalid_url =
        [NSAppleEventDescriptor recordDescriptor];
    [invalid_url
        setDescriptor:[NSAppleEventDescriptor descriptorWithString:@"not a url"]
           forKeyword:'URL '];
    EXPECT_EQ(std::to_underlying(Error::kInvalidURL),
              ExecuteCloneEvent(MakeTabIndexSpecifier(window1, 0).descriptor,
                                nil, invalid_url)
                  .error_number);

    // Programmatic `NSDictionary` with non-number value for `muted` and
    // read-only key (`@"title"`).
    NSScriptCommandDescription* clone_desc =
        [NSScriptSuiteRegistry.sharedScriptSuiteRegistry
            commandDescriptionWithAppleEventClass:kAECoreSuite
                                andAppleEventCode:kAEClone];
    ASSERT_TRUE(clone_desc);

    NSScriptCommand* bad_type_cmd = [clone_desc createCommandInstance];
    bad_type_cmd.receiversSpecifier = MakeTabIndexSpecifier(window1, 0);
    bad_type_cmd.arguments =
        @{kWithPropertiesArgument : @{kMutedProperty : @"not a bool"}};
    EXPECT_FALSE([bad_type_cmd executeCommand]);
    EXPECT_EQ(errAECoercionFail, bad_type_cmd.scriptErrorNumber);

    NSScriptCommand* bad_ro_cmd = [clone_desc createCommandInstance];
    bad_ro_cmd.receiversSpecifier = MakeTabIndexSpecifier(window1, 0);
    bad_ro_cmd.arguments = @{kWithPropertiesArgument : @{@"title" : @"Nope"}};
    EXPECT_FALSE([bad_ro_cmd executeCommand]);
    EXPECT_EQ(errAENotModifiable, bad_ro_cmd.scriptErrorNumber);

    EXPECT_EQ(count_before, browser()->GetTabStripModel()->count());
  }
}

}  // namespace

}  // namespace AppleScript
