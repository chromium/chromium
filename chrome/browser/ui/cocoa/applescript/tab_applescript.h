// Copyright 2011 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_COCOA_APPLESCRIPT_TAB_APPLESCRIPT_H_
#define CHROME_BROWSER_UI_COCOA_APPLESCRIPT_TAB_APPLESCRIPT_H_

#import <Foundation/Foundation.h>

#include <optional>

#include "base/memory/raw_ref.h"
#import "chrome/browser/ui/cocoa/applescript/element_applescript.h"

class BrowserWindowInterface;
class TabStripModel;

namespace content {
class WebContents;
}

@class WindowAppleScript;

// Represents a tab scriptable item in AppleScript.
@interface TabAppleScript : ElementAppleScript

// Doesn't actually create the tab here but just assigns the ID, tab is created
// when it calls insertInTabs: of a particular window, it is used in cases
// where user assigns a tab to a variable like `set var to make new tab`.
- (instancetype)init;

// Does not create a new tab but uses an existing one.
- (instancetype)initWithWebContents:(content::WebContents*)webContents;

// Returns/sets the WebContents contained by this tab.
@property(nonatomic, readwrite) content::WebContents* webContents;

// Whether an unattached tab has a deferred `pinned:true` request (for example,
// from `make new tab with properties {pinned:true}`) that should be honored
// when inserting the tab into a window.
@property(nonatomic, readonly) BOOL pendingPinned;

// Scriptable properties.
// NOTE: When adding a new writable property, update `ChromeCloneCommand`
// (`clone_command.mm`) if it should be specifiable via `duplicate ... with
// properties {...}` or inherited from the source tab on duplication.

// Returns/sets the URL currently visible to the user in the location bar.
@property(copy) NSString* URL;

// The title of the tab.
@property(readonly) NSString* title;

// Is the tab loading any resource?
@property(readonly) BOOL loading;

// Is the tab currently playing audio?
@property(readonly) BOOL playingAudio;

// Is the tab's audio muted?
@property BOOL muted;

// Is the tab pinned?
@property BOOL pinned;

// Is the tab currently sharing microphone audio?
@property(readonly) BOOL sharingAudio;

// Is the tab currently sharing camera video?
@property(readonly) BOOL sharingVideo;

// Is the tab currently sharing a screen, window, or tab?
@property(readonly) BOOL sharingScreen;

// The 1-based index of the tab within its window, or nil if the tab is not in a
// window.
@property(readonly) NSNumber* index;

// The window containing the tab, or nil if the tab is not in a window.
@property(readonly) WindowAppleScript* window;

// Standard user commands.
- (void)handlesUndoScriptCommand:(NSScriptCommand*)command;
- (void)handlesRedoScriptCommand:(NSScriptCommand*)command;

// Edit operations on the page.
- (void)handlesCutScriptCommand:(NSScriptCommand*)command;
- (void)handlesCopyScriptCommand:(NSScriptCommand*)command;
- (void)handlesPasteScriptCommand:(NSScriptCommand*)command;

// Selects all contents on the page.
- (void)handlesSelectAllScriptCommand:(NSScriptCommand*)command;

// Navigation operations.
- (void)handlesGoBackScriptCommand:(NSScriptCommand*)command;
- (void)handlesGoForwardScriptCommand:(NSScriptCommand*)command;
- (void)handlesReloadScriptCommand:(NSScriptCommand*)command;
- (void)handlesStopScriptCommand:(NSScriptCommand*)command;

// Used to print a tab.
- (void)handlesPrintScriptCommand:(NSScriptCommand*)command;

// Used to save a tab, if no file is specified, prompts the user to enter it.
- (void)handlesSaveScriptCommand:(NSScriptCommand*)command;

// Used to close a tab.
- (void)handlesCloseScriptCommand:(NSScriptCommand*)command;

// Displays the HTML of the tab in a new tab.
- (void)handlesViewSourceScriptCommand:(NSScriptCommand*)command;

// Executes a piece of javascript in the tab.
- (id)handlesExecuteJavascriptScriptCommand:(NSScriptCommand*)command;

@end

namespace AppleScript {

// The location of a tab.
struct TabStripLocation {
  // The browser window containing a tab. Non-owning reference; use immediately.
  const raw_ref<BrowserWindowInterface> browser;
  // The tab strip model of `browser`. Non-owning reference; use immediately.
  const raw_ref<TabStripModel> tab_strip;
  // The (0-based) index of the tab within `tab_strip`.
  const int index;
};

// Returns the TabStripLocation of `web_contents` if it is non-null and the
// contents of a tab in a valid browser window. Returns std::nullopt otherwise.
std::optional<TabStripLocation> FindTabStripLocation(
    content::WebContents* web_contents);

}  // namespace AppleScript

#endif  // CHROME_BROWSER_UI_COCOA_APPLESCRIPT_TAB_APPLESCRIPT_H_
