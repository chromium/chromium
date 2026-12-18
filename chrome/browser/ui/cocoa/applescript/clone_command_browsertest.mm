// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/ui/cocoa/applescript/clone_command.h"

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
#include "chrome/browser/ui/cocoa/applescript/error_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/tab_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/window_applescript.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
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

IN_PROC_BROWSER_TEST_F(CloneCommandAppleScriptTest, DuplicateMultipleTabs) {
  ASSERT_TRUE(EnsureAppleScriptSuiteLoaded());
  ASSERT_TRUE(embedded_test_server()->Start());

  const GURL url1 = embedded_test_server()->GetURL("/title1.html");
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  const GURL url3 = embedded_test_server()->GetURL("/title3.html");

  // window1 = [A(url1), B(url2), C(url3)]
  content::WebContents* tab_a =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(tab_a, url1));
  content::WebContents* tab_b =
      chrome::AddSelectedTabWithURL(browser(), url2, ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(tab_b));
  content::WebContents* tab_c =
      chrome::AddSelectedTabWithURL(browser(), url3, ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(tab_c));

  BrowserWindowInterface* second_browser =
      CreateBrowser(browser()->GetProfile());
  ASSERT_TRUE(second_browser);
  content::WebContents* tab_d =
      second_browser->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(tab_d, url1));

  WindowAppleScript* window1 =
      [[WindowAppleScript alloc] initWithBrowser:browser()];
  WindowAppleScript* window2 =
      [[WindowAppleScript alloc] initWithBrowser:second_browser];

  NSScriptCommandDescription* clone_desc =
      [NSScriptSuiteRegistry.sharedScriptSuiteRegistry
          commandDescriptionWithAppleEventClass:kAECoreSuite
                              andAppleEventCode:kAEClone];
  ASSERT_TRUE(clone_desc);
  NSScriptClassDescription* window_class_desc =
      [NSScriptSuiteRegistry.sharedScriptSuiteRegistry
          classDescriptionWithAppleEventCode:cWindow];
  ASSERT_TRUE(window_class_desc);
  NSScriptClassDescription* tab_class_desc =
      [NSScriptSuiteRegistry.sharedScriptSuiteRegistry
          classDescriptionWithAppleEventCode:kTabClassCode];
  ASSERT_TRUE(tab_class_desc);

  auto make_range = [&](WindowAppleScript* win, NSInteger start_idx,
                        NSInteger end_idx) {
    NSIndexSpecifier* start_spec = [[NSIndexSpecifier alloc]
        initWithContainerClassDescription:window_class_desc
                       containerSpecifier:nil
                                      key:AppleScript::kTabsProperty
                                    index:start_idx];
    start_spec.containerIsRangeContainerObject = YES;
    NSIndexSpecifier* end_spec = [[NSIndexSpecifier alloc]
        initWithContainerClassDescription:window_class_desc
                       containerSpecifier:nil
                                      key:AppleScript::kTabsProperty
                                    index:end_idx];
    end_spec.containerIsRangeContainerObject = YES;
    return [[NSRangeSpecifier alloc]
        initWithContainerClassDescription:window_class_desc
                       containerSpecifier:win.objectSpecifier
                                      key:AppleScript::kTabsProperty
                           startSpecifier:start_spec
                             endSpecifier:end_spec];
  };

  auto make_url_whose = [&](NSScriptObjectSpecifier* container_spec,
                            const GURL& target_url) {
    NSPropertySpecifier* url_spec = [[NSPropertySpecifier alloc]
        initWithContainerClassDescription:tab_class_desc
                       containerSpecifier:nil
                                      key:kURLProperty];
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

  // Test: In-place range `duplicate (tabs 1 thru 2 of window 1)` inserts each
  // copy immediately after its source: [A, A', B, B', C].
  {
    CloneEventResult result =
        ExecuteCloneEvent(make_range(window1, 0, 1).descriptor);
    ASSERT_EQ(0, result.error_number);
    NSArray<TabAppleScript*>* dups =
        ResolveTabListFromDescriptor(result.descriptor);
    ASSERT_EQ(2u, dups.count);
    content::WebContents* tab_a_copy = dups[0].webContents;
    content::WebContents* tab_b_copy = dups[1].webContents;
    EXPECT_EQ((std::vector<content::WebContents*>{tab_a, tab_a_copy, tab_b,
                                                  tab_b_copy, tab_c}),
              GetTabWebContentsOrder(browser()));
    EXPECT_EQ(tab_c, browser()->GetTabStripModel()->GetActiveWebContents());
  }

  // Test: Cross-window range `duplicate (tabs 1 thru 2 of window 1) to end of
  // tabs of window 2`.
  {
    CloneEventResult result = ExecuteCloneEvent(
        make_range(window1, 0, 1).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabsPropertySpecifier(window2).descriptor, kAEEnd));
    ASSERT_EQ(0, result.error_number);
    NSArray<TabAppleScript*>* dups =
        ResolveTabListFromDescriptor(result.descriptor);
    ASSERT_EQ(2u, dups.count);
    EXPECT_EQ((std::vector<content::WebContents*>{tab_d, dups[0].webContents,
                                                  dups[1].webContents}),
              GetTabWebContentsOrder(second_browser));
    EXPECT_EQ(5, browser()->GetTabStripModel()->count());
  }

  // Test: Explicit reverse-order list `{tab 5, tab 1}` to `before tab 2 of
  // window 2`, plus repeated entries `{tab 1, tab 1}` both in-place and with
  // `to`.
  {
    NSAppleEventDescriptor* rev_list = [NSAppleEventDescriptor listDescriptor];
    [rev_list insertDescriptor:MakeTabIndexSpecifier(window1, 4).descriptor
                       atIndex:1];
    [rev_list insertDescriptor:MakeTabIndexSpecifier(window1, 0).descriptor
                       atIndex:2];

    CloneEventResult result = ExecuteCloneEvent(
        rev_list, MakeInsertionLocationDescriptor(
                      MakeTabIndexSpecifier(window2, 1).descriptor, kAEBefore));
    ASSERT_EQ(0, result.error_number);
    NSArray<TabAppleScript*>* dups =
        ResolveTabListFromDescriptor(result.descriptor);
    ASSERT_EQ(2u, dups.count);
    ASSERT_TRUE(content::WaitForLoadStop(dups[0].webContents));
    ASSERT_TRUE(content::WaitForLoadStop(dups[1].webContents));
    EXPECT_EQ(url3, dups[0].webContents->GetLastCommittedURL());
    EXPECT_EQ(url1, dups[1].webContents->GetLastCommittedURL());
    EXPECT_EQ(dups[0].webContents,
              second_browser->GetTabStripModel()->GetWebContentsAt(1));
    EXPECT_EQ(dups[1].webContents,
              second_browser->GetTabStripModel()->GetWebContentsAt(2));

    // Repeated entry `{tab 1, tab 1}` in-place creates 2 distinct copies placed
    // left-to-right right after tab 1: [A, A1, A2, ...].
    NSAppleEventDescriptor* repeated = [NSAppleEventDescriptor listDescriptor];
    [repeated insertDescriptor:MakeTabIndexSpecifier(window1, 0).descriptor
                       atIndex:1];
    [repeated insertDescriptor:MakeTabIndexSpecifier(window1, 0).descriptor
                       atIndex:2];
    CloneEventResult rep_result = ExecuteCloneEvent(repeated);
    ASSERT_EQ(0, rep_result.error_number);
    NSArray<TabAppleScript*>* rep_dups =
        ResolveTabListFromDescriptor(rep_result.descriptor);
    ASSERT_EQ(2u, rep_dups.count);
    EXPECT_NE(rep_dups[0].webContents, rep_dups[1].webContents);
    EXPECT_EQ(rep_dups[0].webContents,
              browser()->GetTabStripModel()->GetWebContentsAt(1));
    EXPECT_EQ(rep_dups[1].webContents,
              browser()->GetTabStripModel()->GetWebContentsAt(2));

    // Repeated entry `{tab 1, tab 1}` with explicit `to end of tabs of window
    // 2` appends 2 distinct copies at the end of window 2.
    const int win2_before = second_browser->GetTabStripModel()->count();
    CloneEventResult rep_to_result = ExecuteCloneEvent(
        repeated, MakeInsertionLocationDescriptor(
                      MakeTabsPropertySpecifier(window2).descriptor, kAEEnd));
    ASSERT_EQ(0, rep_to_result.error_number);
    NSArray<TabAppleScript*>* rep_to_dups =
        ResolveTabListFromDescriptor(rep_to_result.descriptor);
    ASSERT_EQ(2u, rep_to_dups.count);
    EXPECT_NE(rep_to_dups[0].webContents, rep_to_dups[1].webContents);
    EXPECT_EQ(
        rep_to_dups[0].webContents,
        second_browser->GetTabStripModel()->GetWebContentsAt(win2_before));
    EXPECT_EQ(
        rep_to_dups[1].webContents,
        second_browser->GetTabStripModel()->GetWebContentsAt(win2_before + 1));
  }

  // Test: Empty list `{}` (both in-place and with `to`) and nested empty list
  // `@[@[], @[]]` are no-ops returning `@[]`.
  {
    const int w1_count = browser()->GetTabStripModel()->count();
    const int w2_count = second_browser->GetTabStripModel()->count();

    CloneEventResult empty_in_place =
        ExecuteCloneEvent([NSAppleEventDescriptor listDescriptor]);
    ASSERT_EQ(0, empty_in_place.error_number);
    NSArray<TabAppleScript*>* empty_dups =
        ResolveTabListFromDescriptor(empty_in_place.descriptor);
    ASSERT_TRUE(empty_dups);
    EXPECT_EQ(0u, empty_dups.count);

    CloneEventResult empty_to = ExecuteCloneEvent(
        [NSAppleEventDescriptor listDescriptor],
        MakeInsertionLocationDescriptor(
            MakeTabsPropertySpecifier(window2).descriptor, kAEEnd));
    ASSERT_EQ(0, empty_to.error_number);
    NSArray<TabAppleScript*>* empty_to_dups =
        ResolveTabListFromDescriptor(empty_to.descriptor);
    ASSERT_TRUE(empty_to_dups);
    EXPECT_EQ(0u, empty_to_dups.count);

    NSScriptCommand* nested_empty_cmd = [clone_desc createCommandInstance];
    nested_empty_cmd.directParameter = @[ @[], @[] ];
    id nested_result = [nested_empty_cmd executeCommand];
    EXPECT_EQ(0, nested_empty_cmd.scriptErrorNumber);
    EXPECT_NSEQ(@[], nested_result);

    EXPECT_EQ(w1_count, browser()->GetTabStripModel()->count());
    EXPECT_EQ(w2_count, second_browser->GetTabStripModel()->count());
  }

  // Test: `whose` queries: 0-match returns `@[]`, 1-match returns a 1-item
  // list, and cross-window `every tab of every window whose ...` works both
  // with `to` (same profile) and without `to` (even across normal + incognito
  // windows).
  {
    // 0-match `whose` without `to`.
    NSScriptCommand* zero_cmd = [clone_desc createCommandInstance];
    zero_cmd.receiversSpecifier =
        make_url_whose(window1.objectSpecifier, GURL("https://no-match.test/"));
    id zero_result = [zero_cmd executeCommand];
    EXPECT_EQ(0, zero_cmd.scriptErrorNumber);
    EXPECT_NSEQ(@[], zero_result);

    // 1-match `whose` (`url3` in window1 matches only `tab_c`) returns a
    // 1-element list.
    NSScriptCommand* one_cmd = [clone_desc createCommandInstance];
    one_cmd.receiversSpecifier = make_url_whose(window1.objectSpecifier, url3);
    one_cmd.arguments = @{
      kToLocationArgument : [[NSPositionalSpecifier alloc]
          initWithPosition:NSPositionEnd
           objectSpecifier:MakeTabsPropertySpecifier(window2)],
    };
    id one_result = [one_cmd executeCommand];
    ASSERT_EQ(0, one_cmd.scriptErrorNumber);
    NSArray* one_specs = base::apple::ObjCCast<NSArray>(one_result);
    ASSERT_EQ(1u, one_specs.count);

    // Cross-window in-place `every tab of every window whose URL is url3`
    // across normal + incognito windows duplicates each matching tab in its own
    // window without hitting a cross-profile error.
    BrowserWindowInterface* incog_browser = CreateIncognitoBrowser();
    ASSERT_TRUE(incog_browser);
    ASSERT_TRUE(content::NavigateToURL(
        incog_browser->GetTabStripModel()->GetActiveWebContents(), url3));

    NSScriptClassDescription* app_class_desc =
        [NSScriptSuiteRegistry.sharedScriptSuiteRegistry
            classDescriptionWithAppleEventCode:cApplication];
    ASSERT_TRUE(app_class_desc);
    NSPropertySpecifier* all_windows_spec = [[NSPropertySpecifier alloc]
        initWithContainerClassDescription:app_class_desc
                       containerSpecifier:nil
                                      key:AppleScript::kWindowsProperty];

    const int w1_before = browser()->GetTabStripModel()->count();
    const int w2_before = second_browser->GetTabStripModel()->count();
    const int incog_before = incog_browser->GetTabStripModel()->count();

    NSScriptCommand* all_cmd = [clone_desc createCommandInstance];
    all_cmd.receiversSpecifier = make_url_whose(all_windows_spec, url3);
    id all_result = [all_cmd executeCommand];
    ASSERT_EQ(0, all_cmd.scriptErrorNumber);
    NSArray* all_specs = base::apple::ObjCCast<NSArray>(all_result);
    EXPECT_EQ(4u, all_specs.count);  // 1 in window1, 2 in window2, 1 in incog.
    EXPECT_EQ(w1_before + 1, browser()->GetTabStripModel()->count());
    EXPECT_EQ(w2_before + 2, second_browser->GetTabStripModel()->count());
    EXPECT_EQ(incog_before + 1, incog_browser->GetTabStripModel()->count());

    CloseBrowserSynchronously(incog_browser);
  }

  // Test: Array-valued `before`/`after` anchor specifiers use the first/last
  // matched tab, and an empty anchor fails with `kInvalidTab`.
  {
    NSRangeSpecifier* anchor_range = make_range(window2, 1, 2);

    NSScriptCommand* before_cmd = [clone_desc createCommandInstance];
    before_cmd.receiversSpecifier = MakeTabIndexSpecifier(window1, 0);
    before_cmd.arguments = @{
      kToLocationArgument :
          [[NSPositionalSpecifier alloc] initWithPosition:NSPositionBefore
                                          objectSpecifier:anchor_range],
    };
    id before_res = [before_cmd executeCommand];
    ASSERT_EQ(0, before_cmd.scriptErrorNumber);
    TabAppleScript* before_tab = base::apple::ObjCCast<TabAppleScript>(
        base::apple::ObjCCast<NSScriptObjectSpecifier>(before_res)
            .objectsByEvaluatingSpecifier);
    ASSERT_TRUE(before_tab);
    EXPECT_EQ(before_tab.webContents,
              second_browser->GetTabStripModel()->GetWebContentsAt(1));

    NSScriptCommand* after_cmd = [clone_desc createCommandInstance];
    after_cmd.receiversSpecifier = MakeTabIndexSpecifier(window1, 0);
    after_cmd.arguments = @{
      kToLocationArgument :
          [[NSPositionalSpecifier alloc] initWithPosition:NSPositionAfter
                                          objectSpecifier:anchor_range],
    };
    id after_res = [after_cmd executeCommand];
    ASSERT_EQ(0, after_cmd.scriptErrorNumber);
    TabAppleScript* after_tab = base::apple::ObjCCast<TabAppleScript>(
        base::apple::ObjCCast<NSScriptObjectSpecifier>(after_res)
            .objectsByEvaluatingSpecifier);
    ASSERT_TRUE(after_tab);
    EXPECT_EQ(after_tab.webContents,
              second_browser->GetTabStripModel()->GetWebContentsAt(3));

    NSScriptCommand* empty_anchor_cmd = [clone_desc createCommandInstance];
    empty_anchor_cmd.receiversSpecifier = MakeTabIndexSpecifier(window1, 0);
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

IN_PROC_BROWSER_TEST_F(CloneCommandAppleScriptTest,
                       DuplicatePinnedAndGroupedTabs) {
  ASSERT_TRUE(EnsureAppleScriptSuiteLoaded());
  ASSERT_TRUE(embedded_test_server()->Start());

  const GURL url1 = embedded_test_server()->GetURL("/title1.html");
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");

  // window1 = [P0(pinned), P1(pinned), G0(group1), G1(group1), U0].
  content::WebContents* p0 =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(p0, url1));
  content::WebContents* p1 =
      chrome::AddSelectedTabWithURL(browser(), url2, ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(p1));
  content::WebContents* g0 =
      chrome::AddSelectedTabWithURL(browser(), url1, ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(g0));
  content::WebContents* g1 =
      chrome::AddSelectedTabWithURL(browser(), url2, ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(g1));
  content::WebContents* u0 =
      chrome::AddSelectedTabWithURL(browser(), url1, ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(u0));
  browser()->GetTabStripModel()->SetTabPinned(0, true);
  browser()->GetTabStripModel()->SetTabPinned(1, true);
  tab_groups::TabGroupId group1 =
      browser()->GetTabStripModel()->AddToNewGroup({2, 3});

  WindowAppleScript* window1 =
      [[WindowAppleScript alloc] initWithBrowser:browser()];

  // Test: In-place duplication of pinned tab P0 inserts P0' pinned at index 1.
  content::WebContents* p0_copy = nullptr;
  {
    CloneEventResult result =
        ExecuteCloneEvent(MakeTabIndexSpecifier(window1, 0).descriptor);
    ASSERT_EQ(0, result.error_number);
    TabAppleScript* dup_tab = ResolveTabFromDescriptor(result.descriptor);
    ASSERT_TRUE(dup_tab);
    p0_copy = dup_tab.webContents;
    EXPECT_TRUE(dup_tab.pinned);
    EXPECT_EQ((std::vector<content::WebContents*>{p0, p0_copy, p1, g0, g1, u0}),
              GetTabWebContentsOrder(browser()));
    EXPECT_TRUE(browser()->GetTabStripModel()->IsTabPinned(1));
  }

  // Test: Explicit `to end of tabs` on pinned tab P0 constrains it to the end
  // of the pinned section (index 3) and keeps it pinned.
  content::WebContents* p0_end_copy = nullptr;
  {
    CloneEventResult result = ExecuteCloneEvent(
        MakeTabIndexSpecifier(window1, 0).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabsPropertySpecifier(window1).descriptor, kAEEnd));
    ASSERT_EQ(0, result.error_number);
    TabAppleScript* dup_tab = ResolveTabFromDescriptor(result.descriptor);
    ASSERT_TRUE(dup_tab);
    p0_end_copy = dup_tab.webContents;
    EXPECT_TRUE(dup_tab.pinned);
    EXPECT_EQ(
        3, browser()->GetTabStripModel()->GetIndexOfWebContents(p0_end_copy));
    EXPECT_TRUE(browser()->GetTabStripModel()->IsTabPinned(3));
    EXPECT_FALSE(browser()->GetTabStripModel()->IsTabPinned(4));
  }

  // Test: In-place duplication of last grouped tab G1 keeps the clone inside
  // `group1` immediately after G1.
  {
    const int g1_idx = browser()->GetTabStripModel()->GetIndexOfWebContents(g1);
    CloneEventResult result =
        ExecuteCloneEvent(MakeTabIndexSpecifier(window1, g1_idx).descriptor);
    ASSERT_EQ(0, result.error_number);
    TabAppleScript* dup_tab = ResolveTabFromDescriptor(result.descriptor);
    ASSERT_TRUE(dup_tab);
    EXPECT_EQ(g1_idx + 1, browser()->GetTabStripModel()->GetIndexOfWebContents(
                              dup_tab.webContents));
    EXPECT_EQ(group1,
              browser()->GetTabStripModel()->GetTabGroupForTab(g1_idx + 1));
  }

  // Test: Explicit `to end of tabs` on grouped tab G0 places the clone at the
  // end of window1, ungrouped.
  {
    const int g0_idx = browser()->GetTabStripModel()->GetIndexOfWebContents(g0);
    CloneEventResult result = ExecuteCloneEvent(
        MakeTabIndexSpecifier(window1, g0_idx).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabsPropertySpecifier(window1).descriptor, kAEEnd));
    ASSERT_EQ(0, result.error_number);
    TabAppleScript* dup_tab = ResolveTabFromDescriptor(result.descriptor);
    ASSERT_TRUE(dup_tab);
    const int last_idx = browser()->GetTabStripModel()->count() - 1;
    EXPECT_EQ(last_idx, browser()->GetTabStripModel()->GetIndexOfWebContents(
                            dup_tab.webContents));
    EXPECT_EQ(std::nullopt,
              browser()->GetTabStripModel()->GetTabGroupForTab(last_idx));
  }

  // Test: Set up window2 = [P2(pinned), G2_0(group2), G2_1(group2), U2] and
  // verify cross-window pinned, inside-group, and mixed [unpinned, pinned,
  // unpinned] duplications.
  BrowserWindowInterface* second_browser =
      CreateBrowser(browser()->GetProfile());
  ASSERT_TRUE(second_browser);
  content::WebContents* p2 =
      second_browser->GetTabStripModel()->GetActiveWebContents();
  content::WebContents* g2_0 = chrome::AddSelectedTabWithURL(
      second_browser, url1, ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(g2_0));
  content::WebContents* g2_1 = chrome::AddSelectedTabWithURL(
      second_browser, url2, ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(g2_1));
  content::WebContents* u2 = chrome::AddSelectedTabWithURL(
      second_browser, url1, ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(u2));
  second_browser->GetTabStripModel()->SetTabPinned(0, true);
  tab_groups::TabGroupId group2 =
      second_browser->GetTabStripModel()->AddToNewGroup({1, 2});

  WindowAppleScript* window2 =
      [[WindowAppleScript alloc] initWithBrowser:second_browser];

  // Cross-window unpinned tab U0 duplicated `before G2_1` (index 2) joins
  // `group2` without violating group contiguity.
  {
    const int u0_idx = browser()->GetTabStripModel()->GetIndexOfWebContents(u0);
    CloneEventResult result = ExecuteCloneEvent(
        MakeTabIndexSpecifier(window1, u0_idx).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabIndexSpecifier(window2, 2).descriptor, kAEBefore));
    ASSERT_EQ(0, result.error_number);
    TabAppleScript* dup_tab = ResolveTabFromDescriptor(result.descriptor);
    ASSERT_TRUE(dup_tab);
    EXPECT_EQ((std::vector<content::WebContents*>{p2, g2_0, dup_tab.webContents,
                                                  g2_1, u2}),
              GetTabWebContentsOrder(second_browser));
    EXPECT_EQ(group2, second_browser->GetTabStripModel()->GetTabGroupForTab(2));
  }

  // Cross-window mixed [U0(unpinned), P0(pinned), G0(unpinned)] to `beginning
  // of tabs of window 2`: P0' goes to index 0 (pinned), U0' and G0' go in order
  // at the start of the unpinned section (before G2_0, ungrouped).
  {
    const int u0_idx = browser()->GetTabStripModel()->GetIndexOfWebContents(u0);
    const int g0_idx = browser()->GetTabStripModel()->GetIndexOfWebContents(g0);
    NSAppleEventDescriptor* mixed_list =
        [NSAppleEventDescriptor listDescriptor];
    [mixed_list
        insertDescriptor:MakeTabIndexSpecifier(window1, u0_idx).descriptor
                 atIndex:1];
    [mixed_list insertDescriptor:MakeTabIndexSpecifier(window1, 0).descriptor
                         atIndex:2];
    [mixed_list
        insertDescriptor:MakeTabIndexSpecifier(window1, g0_idx).descriptor
                 atIndex:3];

    CloneEventResult result = ExecuteCloneEvent(
        mixed_list,
        MakeInsertionLocationDescriptor(
            MakeTabsPropertySpecifier(window2).descriptor, kAEBeginning));
    ASSERT_EQ(0, result.error_number);
    NSArray<TabAppleScript*>* dups =
        ResolveTabListFromDescriptor(result.descriptor);
    ASSERT_EQ(3u, dups.count);

    // P0' is pinned at index 0; P2 shifts to index 1; U0' and G0' land at
    // indices 2 and 3 (unpinned, ungrouped) ahead of G2_0.
    EXPECT_EQ(dups[1].webContents,
              second_browser->GetTabStripModel()->GetWebContentsAt(0));
    EXPECT_TRUE(second_browser->GetTabStripModel()->IsTabPinned(0));
    EXPECT_EQ(p2, second_browser->GetTabStripModel()->GetWebContentsAt(1));
    EXPECT_TRUE(second_browser->GetTabStripModel()->IsTabPinned(1));
    EXPECT_EQ(dups[0].webContents,
              second_browser->GetTabStripModel()->GetWebContentsAt(2));
    EXPECT_EQ(dups[2].webContents,
              second_browser->GetTabStripModel()->GetWebContentsAt(3));
    EXPECT_FALSE(second_browser->GetTabStripModel()->IsTabPinned(2));
    EXPECT_FALSE(second_browser->GetTabStripModel()->IsTabPinned(3));
    EXPECT_EQ(std::nullopt,
              second_browser->GetTabStripModel()->GetTabGroupForTab(2));
    EXPECT_EQ(std::nullopt,
              second_browser->GetTabStripModel()->GetTabGroupForTab(3));
    EXPECT_EQ(g2_0, second_browser->GetTabStripModel()->GetWebContentsAt(4));
  }

  CloseBrowserSynchronously(second_browser);
}

// Verifies that `duplicate` rejects incompatible profile or mode targets
// (normal/incognito, cross-profile, normal/guest), popup windows, invalid
// destinations or sources (including overly nested lists and unattached tabs),
// and non-editable tab strips, failing atomically without mutating tabs.
IN_PROC_BROWSER_TEST_F(CloneCommandAppleScriptTest,
                       DuplicateErrorsAndBoundaries) {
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

  // Normal -> Incognito and Incognito -> Normal with `to` fail with
  // `kDuplicateTabIncompatibleProfile` and leave both windows unchanged.
  {
    BrowserWindowInterface* incog_browser = CreateIncognitoBrowser();
    ASSERT_TRUE(incog_browser);
    WindowAppleScript* incog_window =
        [[WindowAppleScript alloc] initWithBrowser:incog_browser];

    CloneEventResult result = ExecuteCloneEvent(
        MakeTabIndexSpecifier(window1, 0).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabsPropertySpecifier(incog_window).descriptor, kAEEnd));
    EXPECT_EQ(std::to_underlying(Error::kDuplicateTabIncompatibleProfile),
              result.error_number);
    EXPECT_GT(result.error_string.length, 0u);
    EXPECT_EQ((std::vector<content::WebContents*>{win1_tab1, win1_tab2}),
              GetTabWebContentsOrder(browser()));
    EXPECT_EQ(1, incog_browser->GetTabStripModel()->count());

    result = ExecuteCloneEvent(
        MakeTabIndexSpecifier(incog_window, 0).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabsPropertySpecifier(window1).descriptor, kAEEnd));
    EXPECT_EQ(std::to_underlying(Error::kDuplicateTabIncompatibleProfile),
              result.error_number);
    EXPECT_EQ((std::vector<content::WebContents*>{win1_tab1, win1_tab2}),
              GetTabWebContentsOrder(browser()));
    EXPECT_EQ(1, incog_browser->GetTabStripModel()->count());

    // Atomic multi-tab validation: if the second tab is incompatible, the first
    // compatible tab must NOT be duplicated.
    NSAppleEventDescriptor* mixed_list =
        [NSAppleEventDescriptor listDescriptor];
    [mixed_list insertDescriptor:MakeTabIndexSpecifier(window1, 0).descriptor
                         atIndex:1];
    [mixed_list
        insertDescriptor:MakeTabIndexSpecifier(incog_window, 0).descriptor
                 atIndex:2];
    result = ExecuteCloneEvent(
        mixed_list, MakeInsertionLocationDescriptor(
                        MakeTabsPropertySpecifier(window2).descriptor, kAEEnd));
    EXPECT_EQ(std::to_underlying(Error::kDuplicateTabIncompatibleProfile),
              result.error_number);
    EXPECT_EQ((std::vector<content::WebContents*>{win1_tab1, win1_tab2}),
              GetTabWebContentsOrder(browser()));
    EXPECT_EQ((std::vector<content::WebContents*>{win2_tab1}),
              GetTabWebContentsOrder(second_browser));

    CloseBrowserSynchronously(incog_browser);
  }

  // Cross-profile duplication with `to` fails with
  // `kDuplicateTabIncompatibleProfile`.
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

    CloneEventResult result = ExecuteCloneEvent(
        MakeTabIndexSpecifier(window1, 0).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabsPropertySpecifier(other_profile_window).descriptor,
            kAEEnd));
    EXPECT_EQ(std::to_underlying(Error::kDuplicateTabIncompatibleProfile),
              result.error_number);
    EXPECT_EQ((std::vector<content::WebContents*>{win1_tab1, win1_tab2}),
              GetTabWebContentsOrder(browser()));
    EXPECT_EQ(1, other_profile_browser->GetTabStripModel()->count());

    CloseBrowserSynchronously(other_profile_browser);
  }

  // Normal <-> Guest with `to` fails with `kDuplicateTabIncompatibleProfile`.
  {
    BrowserWindowInterface* guest_browser = CreateGuestBrowser();
    ASSERT_TRUE(guest_browser);
    WindowAppleScript* guest_window =
        [[WindowAppleScript alloc] initWithBrowser:guest_browser];

    CloneEventResult result = ExecuteCloneEvent(
        MakeTabIndexSpecifier(window1, 0).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabsPropertySpecifier(guest_window).descriptor, kAEEnd));
    EXPECT_EQ(std::to_underlying(Error::kDuplicateTabIncompatibleProfile),
              result.error_number);

    result = ExecuteCloneEvent(
        MakeTabIndexSpecifier(guest_window, 0).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabsPropertySpecifier(window1).descriptor, kAEEnd));
    EXPECT_EQ(std::to_underlying(Error::kDuplicateTabIncompatibleProfile),
              result.error_number);

    CloseBrowserSynchronously(guest_browser);
  }

  // Popup windows cannot be duplicate sources (in-place or with `to`) or
  // destinations.
  {
    BrowserWindowInterface* popup_browser =
        CreateBrowserForPopup(browser()->GetProfile());
    ASSERT_TRUE(popup_browser);
    WindowAppleScript* popup_window =
        [[WindowAppleScript alloc] initWithBrowser:popup_browser];

    CloneEventResult result = ExecuteCloneEvent(
        MakeTabIndexSpecifier(window1, 0).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabsPropertySpecifier(popup_window).descriptor, kAEEnd));
    EXPECT_EQ(std::to_underlying(Error::kDuplicateTabNotAllowed),
              result.error_number);
    EXPECT_GT(result.error_string.length, 0u);

    result = ExecuteCloneEvent(
        MakeTabIndexSpecifier(popup_window, 0).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabsPropertySpecifier(window1).descriptor, kAEEnd));
    EXPECT_EQ(std::to_underlying(Error::kDuplicateTabNotAllowed),
              result.error_number);

    result =
        ExecuteCloneEvent(MakeTabIndexSpecifier(popup_window, 0).descriptor);
    EXPECT_EQ(std::to_underlying(Error::kDuplicateTabNotAllowed),
              result.error_number);

    CloseBrowserSynchronously(popup_browser);
  }

  // Invalid destinations: replacing another tab, out-of-bounds anchor tab,
  // non-window container (bookmarks bar), wrong element position (`before
  // window 2`), out-of-bounds bare window, and preserving pre-existing errors.
  {
    CloneEventResult result =
        ExecuteCloneEvent(MakeTabIndexSpecifier(window1, 0).descriptor,
                          MakeTabIndexSpecifier(window2, 0).descriptor);
    EXPECT_EQ(NSArgumentsWrongScriptError, result.error_number);
    EXPECT_EQ(2, browser()->GetTabStripModel()->count());
    EXPECT_EQ(1, second_browser->GetTabStripModel()->count());

    result = ExecuteCloneEvent(
        MakeTabIndexSpecifier(window1, 0).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabIndexSpecifier(window2, 98).descriptor, kAEBefore));
    EXPECT_EQ(std::to_underlying(Error::kInvalidTab), result.error_number);

    BookmarkFolderAppleScript* bookmarks_bar = [NSApp bookmarksBar];
    ASSERT_TRUE(bookmarks_bar);
    result = ExecuteCloneEvent(
        MakeTabIndexSpecifier(window1, 0).descriptor,
        MakeInsertionLocationDescriptor(
            bookmarks_bar.objectSpecifier.descriptor, kAEEnd));
    EXPECT_NE(0, result.error_number);

    result =
        ExecuteCloneEvent(MakeTabIndexSpecifier(window1, 0).descriptor,
                          MakeInsertionLocationDescriptor(
                              window2.objectSpecifier.descriptor, kAEBefore));
    EXPECT_EQ(NSArgumentsWrongScriptError, result.error_number);

    NSScriptClassDescription* app_class_desc =
        [NSScriptSuiteRegistry.sharedScriptSuiteRegistry
            classDescriptionWithAppleEventCode:cApplication];
    ASSERT_TRUE(app_class_desc);
    NSIndexSpecifier* missing_window_spec = [[NSIndexSpecifier alloc]
        initWithContainerClassDescription:app_class_desc
                       containerSpecifier:nil
                                      key:AppleScript::kWindowsProperty
                                    index:98];
    result = ExecuteCloneEvent(MakeTabIndexSpecifier(window1, 0).descriptor,
                               missing_window_spec.descriptor);
    EXPECT_NE(0, result.error_number);
    EXPECT_EQ((std::vector<content::WebContents*>{win1_tab1, win1_tab2}),
              GetTabWebContentsOrder(browser()));

    NSScriptCommandDescription* clone_desc =
        [NSScriptSuiteRegistry.sharedScriptSuiteRegistry
            commandDescriptionWithAppleEventClass:kAECoreSuite
                                andAppleEventCode:kAEClone];
    ASSERT_TRUE(clone_desc);
    NSScriptCommand* pre_errored_cmd = [clone_desc createCommandInstance];
    pre_errored_cmd.receiversSpecifier = MakeTabIndexSpecifier(window1, 0);
    pre_errored_cmd.arguments = @{};
    pre_errored_cmd.scriptErrorNumber = NSArgumentEvaluationScriptError;
    EXPECT_FALSE([pre_errored_cmd performDefaultImplementation]);
    EXPECT_EQ(NSArgumentEvaluationScriptError,
              pre_errored_cmd.scriptErrorNumber);
  }

  // Invalid sources: out-of-bounds tab index, atomic bad list, heterogeneous
  // list, deeply nested arrays exceeding `kMaxListDepth`, and unattached
  // `TabAppleScript`.
  {
    CloneEventResult result =
        ExecuteCloneEvent(MakeTabIndexSpecifier(window1, 98).descriptor);
    EXPECT_EQ(std::to_underlying(Error::kInvalidTab), result.error_number);

    NSAppleEventDescriptor* bad_list = [NSAppleEventDescriptor listDescriptor];
    [bad_list insertDescriptor:MakeTabIndexSpecifier(window1, 0).descriptor
                       atIndex:1];
    [bad_list insertDescriptor:MakeTabIndexSpecifier(window1, 98).descriptor
                       atIndex:2];
    result = ExecuteCloneEvent(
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
    result = ExecuteCloneEvent(heterogeneous_list);
    EXPECT_EQ(NSArgumentsWrongScriptError, result.error_number);

    NSScriptCommandDescription* clone_desc =
        [NSScriptSuiteRegistry.sharedScriptSuiteRegistry
            commandDescriptionWithAppleEventClass:kAECoreSuite
                                andAppleEventCode:kAEClone];
    ASSERT_TRUE(clone_desc);

    id deep_tab_array = MakeTabIndexSpecifier(window1, 0);
    id deep_empty_array = @[];
    for (int depth = 0; depth < 20; ++depth) {
      deep_tab_array = @[ deep_tab_array ];
      deep_empty_array = @[ deep_empty_array ];
    }

    for (id deep_param in @[ deep_tab_array, deep_empty_array ]) {
      // Without `to`.
      NSScriptCommand* deep_cmd = [clone_desc createCommandInstance];
      deep_cmd.directParameter = deep_param;
      EXPECT_FALSE([deep_cmd executeCommand]);
      EXPECT_EQ(NSArgumentsWrongScriptError, deep_cmd.scriptErrorNumber);

      // With `to`.
      NSScriptCommand* deep_to_cmd = [clone_desc createCommandInstance];
      deep_to_cmd.directParameter = deep_param;
      deep_to_cmd.arguments = @{
        kToLocationArgument : [[NSPositionalSpecifier alloc]
            initWithPosition:NSPositionEnd
             objectSpecifier:MakeTabsPropertySpecifier(window2)],
      };
      EXPECT_FALSE([deep_to_cmd executeCommand]);
      EXPECT_EQ(NSArgumentsWrongScriptError, deep_to_cmd.scriptErrorNumber);
    }

    NSScriptCommand* unattached_cmd = [clone_desc createCommandInstance];
    unattached_cmd.directParameter = [[TabAppleScript alloc] init];
    EXPECT_FALSE([unattached_cmd executeCommand]);
    EXPECT_EQ(std::to_underlying(Error::kInvalidTab),
              unattached_cmd.scriptErrorNumber);

    EXPECT_EQ((std::vector<content::WebContents*>{win1_tab1, win1_tab2}),
              GetTabWebContentsOrder(browser()));
    EXPECT_EQ((std::vector<content::WebContents*>{win2_tab1}),
              GetTabWebContentsOrder(second_browser));
  }

  // Non-editable tab strip (active drag session) rejects in-place,
  // within-window, and cross-window duplication without mutating either tab
  // strip.
  {
    BrowserWindow::FromBrowser(second_browser)
        ->DisableTabStripEditingForTesting();

    CloneEventResult result =
        ExecuteCloneEvent(MakeTabIndexSpecifier(window1, 0).descriptor);
    EXPECT_EQ(std::to_underlying(Error::kDuplicateTabNotAllowed),
              result.error_number);

    result = ExecuteCloneEvent(
        MakeTabIndexSpecifier(window1, 0).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabsPropertySpecifier(window1).descriptor, kAEEnd));
    EXPECT_EQ(std::to_underlying(Error::kDuplicateTabNotAllowed),
              result.error_number);

    result = ExecuteCloneEvent(
        MakeTabIndexSpecifier(window1, 0).descriptor,
        MakeInsertionLocationDescriptor(
            MakeTabsPropertySpecifier(window2).descriptor, kAEEnd));
    EXPECT_EQ(std::to_underlying(Error::kDuplicateTabNotAllowed),
              result.error_number);
    EXPECT_EQ((std::vector<content::WebContents*>{win1_tab1, win1_tab2}),
              GetTabWebContentsOrder(browser()));
    EXPECT_EQ((std::vector<content::WebContents*>{win2_tab1}),
              GetTabWebContentsOrder(second_browser));
  }

  CloseBrowserSynchronously(second_browser);
}

// Verifies that `duplicate` commands targeting non-tab objects (single
// specifiers, lists, and empty/nested empty lists with non-tab destinations)
// delegate to stock `NSCloneCommand` with matching behavior, validate raw
// `WithProperties` descriptors as records, and leave browser tabs untouched.
IN_PROC_BROWSER_TEST_F(CloneCommandAppleScriptTest,
                       NonTabDuplicateFallsThrough) {
  ASSERT_TRUE(EnsureAppleScriptSuiteLoaded());

  content::WebContents* tab_a =
      browser()->GetTabStripModel()->GetActiveWebContents();
  content::WebContents* tab_b = chrome::AddSelectedTabWithURL(
      browser(), GURL("about:blank"), ui::PAGE_TRANSITION_TYPED);
  ASSERT_TRUE(content::WaitForLoadStop(tab_b));

  NSScriptCommandDescription* clone_desc =
      [NSScriptSuiteRegistry.sharedScriptSuiteRegistry
          commandDescriptionWithAppleEventClass:kAECoreSuite
                              andAppleEventCode:kAEClone];
  ASSERT_TRUE(clone_desc);
  NSScriptClassDescription* app_class_desc =
      [NSScriptSuiteRegistry.sharedScriptSuiteRegistry
          classDescriptionWithAppleEventCode:cApplication];
  ASSERT_TRUE(app_class_desc);

  WindowAppleScript* window1 =
      [[WindowAppleScript alloc] initWithBrowser:browser()];
  BookmarkFolderAppleScript* bookmarks_bar = [NSApp bookmarksBar];
  ASSERT_TRUE(bookmarks_bar);

  NSIndexSpecifier* profile1_spec = [[NSIndexSpecifier alloc]
      initWithContainerClassDescription:app_class_desc
                     containerSpecifier:nil
                                    key:AppleScript::kProfilesProperty
                                  index:0];
  NSPropertySpecifier* profiles_spec = [[NSPropertySpecifier alloc]
      initWithContainerClassDescription:app_class_desc
                     containerSpecifier:nil
                                    key:AppleScript::kProfilesProperty];

  // Non-tab single specifier (`duplicate profile 1 to end of profiles`)
  // delegates cleanly to `NSCloneCommand`.
  {
    NSScriptCommand* chrome_cmd = [clone_desc createCommandInstance];
    chrome_cmd.receiversSpecifier = [[NSIndexSpecifier alloc]
        initWithContainerClassDescription:app_class_desc
                       containerSpecifier:nil
                                      key:AppleScript::kProfilesProperty
                                    index:0];
    chrome_cmd.arguments = @{
      kToLocationArgument :
          [[NSPositionalSpecifier alloc] initWithPosition:NSPositionEnd
                                          objectSpecifier:profiles_spec],
    };
    id chrome_result = [chrome_cmd executeCommand];

    NSCloneCommand* stock_cmd =
        [[NSCloneCommand alloc] initWithCommandDescription:clone_desc];
    stock_cmd.receiversSpecifier = [[NSIndexSpecifier alloc]
        initWithContainerClassDescription:app_class_desc
                       containerSpecifier:nil
                                      key:AppleScript::kProfilesProperty
                                    index:0];
    stock_cmd.arguments = @{
      kToLocationArgument :
          [[NSPositionalSpecifier alloc] initWithPosition:NSPositionEnd
                                          objectSpecifier:profiles_spec],
    };
    id stock_result = [stock_cmd executeCommand];

    EXPECT_EQ(stock_cmd.scriptErrorNumber, chrome_cmd.scriptErrorNumber);
    EXPECT_EQ(stock_result == nil, chrome_result == nil);
  }

  // Non-tab direct-parameter list (`duplicate {profile 1} to end of profiles`)
  // falls through to `NSCloneCommand`.
  {
    NSScriptCommand* chrome_cmd = [clone_desc createCommandInstance];
    chrome_cmd.directParameter = @[ profile1_spec ];
    chrome_cmd.arguments = @{
      kToLocationArgument :
          [[NSPositionalSpecifier alloc] initWithPosition:NSPositionEnd
                                          objectSpecifier:profiles_spec],
    };
    id chrome_result = [chrome_cmd executeCommand];

    NSCloneCommand* stock_cmd =
        [[NSCloneCommand alloc] initWithCommandDescription:clone_desc];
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
  // 1` and `end of bookmarks bar`) must NOT be intercepted as a tab duplicate.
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
    NSScriptCommand* chrome_cmd = [clone_desc createCommandInstance];
    chrome_cmd.directParameter = @[];
    chrome_cmd.arguments = @{kToLocationArgument : make_location()};
    id chrome_result = [chrome_cmd executeCommand];

    NSCloneCommand* stock_cmd =
        [[NSCloneCommand alloc] initWithCommandDescription:clone_desc];
    stock_cmd.directParameter = @[];
    stock_cmd.arguments = @{kToLocationArgument : make_location()};
    id stock_result = [stock_cmd executeCommand];

    EXPECT_EQ(stock_cmd.scriptErrorNumber, chrome_cmd.scriptErrorNumber);
    EXPECT_EQ(stock_result == nil, chrome_result == nil);
  }

  // Deeply nested empty list targeting a non-tab destination (`before window
  // 1`) falls through to `NSCloneCommand` without reporting a tab error.
  {
    NSArray* deep_empty = @[];
    for (int depth = 0; depth < 20; ++depth) {
      deep_empty = @[ deep_empty ];
    }

    NSScriptCommand* chrome_cmd = [clone_desc createCommandInstance];
    chrome_cmd.directParameter = deep_empty;
    chrome_cmd.arguments = @{
      kToLocationArgument : [[NSPositionalSpecifier alloc]
          initWithPosition:NSPositionBefore
           objectSpecifier:window1.objectSpecifier],
    };
    id chrome_result = [chrome_cmd executeCommand];

    NSCloneCommand* stock_cmd =
        [[NSCloneCommand alloc] initWithCommandDescription:clone_desc];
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

  // Raw Apple Event non-tab `duplicate` with `WithProperties`: valid records
  // and empty `{}` strip the raw descriptor before delegating to
  // `NSCloneCommand`, whereas non-record values (strings, numbers, non-empty
  // lists, object specifiers) fail with `errAECoercionFail`.
  {
    NSAppleEventDescriptor* valid_record =
        [NSAppleEventDescriptor recordDescriptor];
    [valid_record
        setDescriptor:[NSAppleEventDescriptor descriptorWithString:@"Copy"]
           forKeyword:'pnam'];
    CloneEventResult rec_result = ExecuteCloneEvent(
        profile1_spec.descriptor,
        MakeInsertionLocationDescriptor(profiles_spec.descriptor, kAEEnd),
        valid_record);
    EXPECT_NE(0, rec_result.error_number);
    EXPECT_NE(errAECoercionFail, rec_result.error_number);

    CloneEventResult empty_list_props = ExecuteCloneEvent(
        profile1_spec.descriptor,
        MakeInsertionLocationDescriptor(profiles_spec.descriptor, kAEEnd),
        [NSAppleEventDescriptor listDescriptor]);
    EXPECT_NE(0, empty_list_props.error_number);
    EXPECT_NE(errAECoercionFail, empty_list_props.error_number);

    NSAppleEventDescriptor* non_empty_list =
        [NSAppleEventDescriptor listDescriptor];
    [non_empty_list
        insertDescriptor:[NSAppleEventDescriptor descriptorWithInt32:1]
                 atIndex:1];
    for (NSAppleEventDescriptor* bad_props in @[
           [NSAppleEventDescriptor descriptorWithString:@"not a record"],
           [NSAppleEventDescriptor descriptorWithInt32:123],
           non_empty_list,
           window1.objectSpecifier.descriptor,
         ]) {
      CloneEventResult bad_result = ExecuteCloneEvent(
          profile1_spec.descriptor,
          MakeInsertionLocationDescriptor(profiles_spec.descriptor, kAEEnd),
          bad_props);
      EXPECT_EQ(errAECoercionFail, bad_result.error_number);
    }
  }

  // None of the non-tab duplicates mutated browser tabs.
  EXPECT_EQ((std::vector<content::WebContents*>{tab_a, tab_b}),
            GetTabWebContentsOrder(browser()));
}

}  // namespace

}  // namespace AppleScript
