// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_COCOA_APPLESCRIPT_TAB_COMMAND_UTILS_H_
#define CHROME_BROWSER_UI_COCOA_APPLESCRIPT_TAB_COMMAND_UTILS_H_

#import <Foundation/Foundation.h>

#include <optional>

#include "base/memory/weak_ptr.h"
#include "chrome/browser/ui/cocoa/applescript/error_applescript.h"
#include "components/tab_groups/tab_group_id.h"

class BrowserWindowInterface;
class TabStripModel;

@class TabAppleScript;
@class WindowAppleScript;

// This file contains common utilities for tab-related AppleScript commands. It
// is used by the `clone` and `move` commands to hold common logic.

namespace AppleScript {

enum class TabSourceKind {
  // The command does not target TabAppleScript; defer to standard Cocoa
  // Scripting handling.
  kNotTab,
  // The command targets TabAppleScript, but evaluating it failed and an error
  // has already been recorded on the command.
  kError,
  // The command targets zero or more evaluated TabAppleScript objects.
  kTabs,
};

struct TabSourceResult {
  TabSourceResult();
  TabSourceResult(TabSourceResult&&);
  TabSourceResult& operator=(TabSourceResult&&);
  ~TabSourceResult();

  TabSourceKind kind = TabSourceKind::kNotTab;
  // True when the input was a plural specifier or list (e.g. `every tab`,
  // `tabs 1 thru 3`), meaning the command must return a list even if 0 or 1
  // tabs matched rather than a single specifier.
  bool is_multiple = false;
  // Populated when `kind == TabSourceKind::kTabs`; always non-nil in that
  // case, and may be empty for a 0-match query or empty list.
  NSMutableArray<TabAppleScript*>* tabs = nil;
};

struct TabDestination {
  TabDestination();
  TabDestination(WindowAppleScript* window,
                 base::WeakPtr<BrowserWindowInterface> browser,
                 int insertion_index);
  TabDestination(TabDestination&&);
  TabDestination& operator=(TabDestination&&);
  ~TabDestination();

  WindowAppleScript* window = nil;
  base::WeakPtr<BrowserWindowInterface> browser;
  // 0-based insertion gap in `browser->GetTabStripModel()`, in [0, count()].
  int insertion_index = 0;
};

struct TabInsertionPlacement {
  // 0-based index clamped to the pinned or unpinned section of `tab_strip`.
  int index = 0;
  // Tab group to assign so inserting an unpinned tab strictly inside a tab
  // group preserves group contiguity.
  std::optional<tab_groups::TabGroupId> group;
};

// Returns true if `spec` identifies `TabAppleScript`.
bool IsTabSpecifier(NSScriptObjectSpecifier* spec);

// Returns true if `spec` identifies `WindowAppleScript`.
bool IsWindowSpecifier(NSScriptObjectSpecifier* spec);

// Returns true if `browser` is a live, normal tabbed browser window that is
// not closing or scheduled for deletion.
bool CanMutateNormalBrowser(BrowserWindowInterface* browser);

// Extracts the source tabs targeted by a `move` or `duplicate` command.
// `key_specifier` is the innermost specifier split off from
// `receiversSpecifier` (e.g. `NSMoveCommand.keySpecifier` or
// `ChromeCloneCommand.keySpecifier`). When
// `allow_missing_location_for_empty_list` is true (for `duplicate`, where `to`
// is optional), an empty direct-parameter list with no `ToLocation` argument is
// treated as an empty tab list rather than falling through as `kNotTab`.
TabSourceResult ExtractSourceTabs(NSScriptCommand* command,
                                  NSScriptObjectSpecifier* key_specifier,
                                  bool allow_missing_location_for_empty_list);

// Resolves `command.evaluatedArguments[kToLocationArgument]` to a destination
// browser window and 0-based insertion gap. Records an error on `command`
// (using `not_allowed_error` if the resolved window has no live browser/tab
// strip) and returns `std::nullopt` on failure.
std::optional<TabDestination> ResolveTabDestination(NSScriptCommand* command,
                                                    Error not_allowed_error);

// Computes a valid insertion index (clamped to the pinned or unpinned section)
// and surrounding tab group for inserting a tab into `tab_strip`.
TabInsertionPlacement ComputeTabInsertionPlacement(TabStripModel* tab_strip,
                                                   int desired_index,
                                                   bool pinned);

}  // namespace AppleScript

#endif  // CHROME_BROWSER_UI_COCOA_APPLESCRIPT_TAB_COMMAND_UTILS_H_
