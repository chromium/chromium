// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/ui/cocoa/applescript/tab_command_utils.h"

#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>

#include <algorithm>
#include <optional>
#include <utility>

#import "base/apple/foundation_util.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/desktop_browser_window_capabilities.h"
#import "chrome/browser/ui/cocoa/applescript/constants_applescript.h"
#include "chrome/browser/ui/cocoa/applescript/error_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/tab_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/window_applescript.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/tab_groups/tab_group_id.h"

namespace AppleScript {

namespace {

// Upper bound on nested list depth when flattening direct-parameter lists or
// evaluated results, preventing stack exhaustion on crafted Apple Events.
constexpr int kMaxListDepth = 16;

// Recursively flattens `object` (either a `TabAppleScript` or a nested
// `NSArray` of them) into `out_tabs`. Returns false if nesting exceeds
// `kMaxListDepth` or any element is neither a `TabAppleScript` nor an
// `NSArray`.
bool CollectTabsFromEvaluatedObject(id object,
                                    NSMutableArray<TabAppleScript*>* out_tabs,
                                    int depth = 0) {
  if (depth > kMaxListDepth) {
    return false;
  }
  if (TabAppleScript* tab = base::apple::ObjCCast<TabAppleScript>(object)) {
    [out_tabs addObject:tab];
    return true;
  }
  if (NSArray* array = base::apple::ObjCCast<NSArray>(object)) {
    for (id item in array) {
      if (!CollectTabsFromEvaluatedObject(item, out_tabs, depth + 1)) {
        return false;
      }
    }
    return true;
  }
  return false;
}

// Summary collected by `InspectDirectParameterList` so `ExtractSourceTabs` can
// decide whether a list direct parameter targets tabs (or should defer to
// standard Cocoa Scripting) without prematurely evaluating specifiers.
struct DirectParameterListInfo {
  // True if array nesting exceeded `kMaxListDepth`, causing traversal to stop
  // descending along that branch.
  bool exceeds_max_depth = false;
  // True if at least one non-`NSArray` element was visited (so false means the
  // list is empty or contains only empty nested arrays such as `@[@[], @[]]`).
  bool has_leaf = false;
  // True if any visited leaf is a `TabAppleScript` or a tab specifier.
  bool mentions_tabs = false;
};

// Walks a direct-parameter list (and any nested `NSArray`s up to
// `kMaxListDepth`) in a single pass without evaluating specifiers.
void InspectDirectParameterList(id object,
                                DirectParameterListInfo& info,
                                int depth = 0) {
  if (info.exceeds_max_depth && info.mentions_tabs) {
    return;
  }
  if (depth > kMaxListDepth) {
    info.exceeds_max_depth = true;
    return;
  }
  if (NSArray* array = base::apple::ObjCCast<NSArray>(object)) {
    for (id item in array) {
      InspectDirectParameterList(item, info, depth + 1);
    }
    return;
  }
  info.has_leaf = true;
  if ([object isKindOfClass:[TabAppleScript class]]) {
    info.mentions_tabs = true;
  } else if (NSScriptObjectSpecifier* spec =
                 base::apple::ObjCCast<NSScriptObjectSpecifier>(object)) {
    if (IsSpecifierForClass(spec, [TabAppleScript class])) {
      info.mentions_tabs = true;
    }
  }
}

// Inspects the raw `ToLocation` argument without triggering evaluation of
// `command.evaluatedArguments` or an `NSPositionalSpecifier` (which would
// mutate its `_evaluated` flag before falling through to standard Cocoa
// Scripting). Used only to decide whether an empty or overly deep
// direct-parameter list is targeting tabs.
bool IsTabDestination(id to_location) {
  if ([to_location isKindOfClass:[WindowAppleScript class]]) {
    return true;
  }
  if (NSScriptObjectSpecifier* spec =
          base::apple::ObjCCast<NSScriptObjectSpecifier>(to_location)) {
    return IsSpecifierForClass(spec, [WindowAppleScript class]);
  }
  NSPositionalSpecifier* positional =
      base::apple::ObjCCast<NSPositionalSpecifier>(to_location);
  if (!positional) {
    return false;
  }
  NSScriptObjectSpecifier* spec = positional.objectSpecifier;
  if (!spec) {
    return false;
  }
  switch (positional.position) {
    case NSPositionBefore:
    case NSPositionAfter:
      return IsSpecifierForClass(spec, [TabAppleScript class]);
    case NSPositionReplace:
      return IsSpecifierForClass(spec, [WindowAppleScript class]);
    case NSPositionBeginning:
    case NSPositionEnd:
      return IsSpecifierForClass(spec, [WindowAppleScript class]) ||
             [spec.key isEqualToString:kTabsProperty];
  }
  return false;
}

// Shared implementation for `EvaluateSpecifier()` and `EvaluateTabSpecifier()`.
// Clears any stale error on `spec`, then resolves it against `container` (when
// non-nil, used for a `keySpecifier` split from its container specifier) or
// through its own container chain (when `container` is nil). On evaluation
// failure, records `Error::kInvalidTab` for out-of-bounds index errors when
// `map_invalid_tab` is true, or `fallback_error` otherwise (preserving any
// error already set on `command`), and returns `nil`. When `map_invalid_tab`
// is true, a `nil` result with no specifier error is also mapped to
// `Error::kInvalidTab`.
id EvaluateSpecifierImpl(NSScriptCommand* command,
                         NSScriptObjectSpecifier* spec,
                         id container,
                         NSInteger fallback_error,
                         bool map_invalid_tab) {
  if (!spec) {
    return nil;
  }
  spec.evaluationErrorNumber = NSNoSpecifierError;
  id evaluated = container ? [spec objectsByEvaluatingWithContainers:container]
                           : spec.objectsByEvaluatingSpecifier;
  if (spec.evaluationErrorNumber != NSNoSpecifierError) {
    if (map_invalid_tab &&
        spec.evaluationErrorNumber == NSInvalidIndexSpecifierError) {
      SetError(Error::kInvalidTab);
    } else if (command.scriptErrorNumber == NSNoScriptError) {
      command.scriptErrorNumber = fallback_error;
    }
    return nil;
  }
  if (!evaluated && map_invalid_tab &&
      command.scriptErrorNumber == NSNoScriptError) {
    SetError(Error::kInvalidTab);
  }
  return evaluated;
}

id EvaluateTabSpecifier(NSScriptCommand* command,
                        NSScriptObjectSpecifier* spec,
                        NSInteger fallback_error,
                        id container = nil) {
  return EvaluateSpecifierImpl(command, spec, container, fallback_error,
                               /*map_invalid_tab=*/true);
}

// Evaluates every item in a direct-parameter list (recursively flattening
// nested arrays up to `kMaxListDepth`) into `out_tabs`. Returns false after
// recording an error on `command` if any item is not a tab, nesting is too
// deep, or evaluation fails.
bool EvaluateDirectParameterTabList(NSScriptCommand* command,
                                    NSArray* items,
                                    NSMutableArray<TabAppleScript*>* out_tabs,
                                    int depth = 0) {
  if (depth > kMaxListDepth) {
    command.scriptErrorNumber = NSArgumentsWrongScriptError;
    return false;
  }
  for (id item in items) {
    if (TabAppleScript* tab = base::apple::ObjCCast<TabAppleScript>(item)) {
      [out_tabs addObject:tab];
    } else if (NSArray* sub_array = base::apple::ObjCCast<NSArray>(item)) {
      if (!EvaluateDirectParameterTabList(command, sub_array, out_tabs,
                                          depth + 1)) {
        return false;
      }
    } else if (NSScriptObjectSpecifier* spec =
                   base::apple::ObjCCast<NSScriptObjectSpecifier>(item)) {
      if (!IsSpecifierForClass(spec, [TabAppleScript class])) {
        command.scriptErrorNumber = NSArgumentsWrongScriptError;
        return false;
      }
      id evaluated = EvaluateTabSpecifier(command, spec,
                                          NSKeySpecifierEvaluationScriptError);
      if (!evaluated) {
        return false;
      }
      if (!CollectTabsFromEvaluatedObject(evaluated, out_tabs)) {
        command.scriptErrorNumber = NSArgumentsWrongScriptError;
        return false;
      }
    } else {
      command.scriptErrorNumber = NSArgumentsWrongScriptError;
      return false;
    }
  }
  return true;
}

std::optional<TabDestination> MakeWindowDestination(
    WindowAppleScript* dest_window,
    bool at_beginning,
    Error not_allowed_error) {
  BrowserWindowInterface* browser = dest_window.browser;
  if (!browser || !browser->GetTabStripModel()) {
    SetError(not_allowed_error);
    return std::nullopt;
  }
  const int insertion_index =
      at_beginning ? 0 : browser->GetTabStripModel()->count();
  return TabDestination(dest_window, browser->GetWeakPtr(), insertion_index);
}

// Extracts source tabs for single-specifier direct parameters (e.g. `tab 1 of
// window 1`, `active tab of window 1`, `tabs 1 thru 2 of window 1`, `every tab
// of every window whose ...`), where the command split the innermost specifier
// into `key_specifier` and left its container in `command.receiversSpecifier`.
TabSourceResult ExtractSourceTabsFromKeySpecifier(
    NSScriptCommand* command,
    NSScriptObjectSpecifier* key_specifier) {
  TabSourceResult result;

  if (!IsSpecifierForClass(key_specifier, [TabAppleScript class])) {
    return result;
  }

  id receivers = command.evaluatedReceivers;
  if (!receivers) {
    // A nil `evaluatedReceivers` could either refer to the implicit root
    // container (`NSApp`), or a specifier which failed to evaluate (e.g.
    // `window "NonExistentWindow" of application "Google Chrome"`). If
    // there's a `receiversSpecifier`, then it's the latter, so set an error
    // if one is not already set and bail.
    if (command.receiversSpecifier) {
      if (command.scriptErrorNumber == NSNoScriptError) {
        command.scriptErrorNumber = NSReceiverEvaluationScriptError;
      }
      result.kind = TabSourceKind::kError;
      return result;
    }
    receivers = NSApp;
  }

  NSArray* receiver_list = nil;
  if (NSArray* receiver_array = base::apple::ObjCCast<NSArray>(receivers)) {
    result.is_multiple = true;
    receiver_list = receiver_array;
  } else {
    receiver_list = @[ receivers ];
  }

  NSMutableArray<TabAppleScript*>* tabs = [NSMutableArray array];
  for (id receiver in receiver_list) {
    id evaluated = EvaluateTabSpecifier(
        command, key_specifier, NSKeySpecifierEvaluationScriptError, receiver);
    if (!evaluated) {
      result.kind = TabSourceKind::kError;
      return result;
    }
    if ([evaluated isKindOfClass:[NSArray class]]) {
      result.is_multiple = true;
    }
    if (!CollectTabsFromEvaluatedObject(evaluated, tabs)) {
      command.scriptErrorNumber = NSArgumentsWrongScriptError;
      result.kind = TabSourceKind::kError;
      return result;
    }
  }
  result.tabs = tabs;
  result.kind = TabSourceKind::kTabs;
  return result;
}

// Extracts source tabs for list direct parameters (e.g. `{tab 1 of window 1,
// tab 3 of window 1}` or `set tabset to every tab ...; <verb> tabset ...`),
// where `key_specifier` is nil and `directParameter` holds the list.
TabSourceResult ExtractSourceTabsFromDirectArray(
    NSScriptCommand* command,
    NSArray* direct_array,
    bool allow_missing_location_for_empty_list) {
  TabSourceResult result;

  DirectParameterListInfo info;
  InspectDirectParameterList(direct_array, info);
  id raw_to_location = command.arguments[kToLocationArgument];
  const bool is_tab_empty_target = raw_to_location
                                       ? IsTabDestination(raw_to_location)
                                       : allow_missing_location_for_empty_list;

  if (info.exceeds_max_depth) {
    if (info.mentions_tabs || is_tab_empty_target) {
      command.scriptErrorNumber = NSArgumentsWrongScriptError;
      result.kind = TabSourceKind::kError;
    }
    return result;
  }

  if (!info.has_leaf) {
    if (is_tab_empty_target) {
      result.is_multiple = true;
      result.tabs = @[];
      result.kind = TabSourceKind::kTabs;
    }
    return result;
  }

  if (!info.mentions_tabs) {
    return result;
  }

  result.is_multiple = true;
  NSMutableArray<TabAppleScript*>* tabs = [NSMutableArray array];
  if (!EvaluateDirectParameterTabList(command, direct_array, tabs)) {
    result.kind = TabSourceKind::kError;
    return result;
  }
  result.tabs = tabs;
  result.kind = TabSourceKind::kTabs;
  return result;
}

// Resolves `NSPositionReplace` destinations. Cocoa Scripting wraps a bare
// object specifier passed for a `location specifier` parameter (such as
// `<verb> tab 1 of window 1 to window 2`) in an `NSPositionalSpecifier` with
// `NSPositionReplace`. Allow targeting a `window` (appending to the end of its
// tabs), but reject replacing an existing `tab` or any other object.
std::optional<TabDestination> ResolveReplaceDestination(
    NSScriptCommand* command,
    NSPositionalSpecifier* positional,
    Error not_allowed_error) {
  NSScriptObjectSpecifier* ref_spec = positional.objectSpecifier;
  if (!IsSpecifierForClass(ref_spec, [WindowAppleScript class])) {
    command.scriptErrorNumber = NSArgumentsWrongScriptError;
    return std::nullopt;
  }

  id evaluated_ref =
      EvaluateSpecifier(command, ref_spec, NSArgumentEvaluationScriptError);
  WindowAppleScript* dest_window =
      base::apple::ObjCCast<WindowAppleScript>(evaluated_ref);
  if (!dest_window) {
    if (command.scriptErrorNumber == NSNoScriptError) {
      command.scriptErrorNumber = NSArgumentsWrongScriptError;
    }
    return std::nullopt;
  }
  return MakeWindowDestination(dest_window, /*at_beginning=*/false,
                               not_allowed_error);
}

// Resolves `NSPositionBefore` / `NSPositionAfter` destinations relative to an
// anchor tab or tab list. Evaluates the anchor specifier manually instead of
// calling `-[NSPositionalSpecifier evaluate]`:
//  - For a case such as `before active tab of window 1`, `active tab` is not
//    an element but rather a property of the window, and therefore `-evaluate`
//    fails with `errAENotAnElement`. That is too useful to disallow.
//  - For a case such as `before tab 99 of window 1`, `-evaluate` does not
//    bounds-check `NSIndexSpecifier` and sets `insertionIndex` to 98 without
//    error.
std::optional<TabDestination> ResolveRelativeTabDestination(
    NSScriptCommand* command,
    NSPositionalSpecifier* positional) {
  NSScriptObjectSpecifier* ref_spec = positional.objectSpecifier;
  if (!IsSpecifierForClass(ref_spec, [TabAppleScript class])) {
    command.scriptErrorNumber = NSArgumentsWrongScriptError;
    return std::nullopt;
  }

  id evaluated_ref =
      EvaluateTabSpecifier(command, ref_spec, NSArgumentEvaluationScriptError);
  if (!evaluated_ref) {
    return std::nullopt;
  }

  TabAppleScript* anchor_tab = nil;
  if (TabAppleScript* single_tab =
          base::apple::ObjCCast<TabAppleScript>(evaluated_ref)) {
    anchor_tab = single_tab;
  } else if ([evaluated_ref isKindOfClass:[NSArray class]]) {
    NSMutableArray<TabAppleScript*>* ref_tabs = [NSMutableArray array];
    if (!CollectTabsFromEvaluatedObject(evaluated_ref, ref_tabs) ||
        ref_tabs.count == 0) {
      SetError(Error::kInvalidTab);
      return std::nullopt;
    }
    anchor_tab = (positional.position == NSPositionBefore)
                     ? ref_tabs.firstObject
                     : ref_tabs.lastObject;
  } else {
    SetError(Error::kInvalidTab);
    return std::nullopt;
  }

  std::optional<TabStripLocation> anchor_location =
      FindTabStripLocation(anchor_tab.webContents);
  if (!anchor_location) {
    SetError(Error::kInvalidTab);
    return std::nullopt;
  }

  WindowAppleScript* dest_window = [[WindowAppleScript alloc]
      initWithBrowser:&anchor_location->browser.get()];
  const int insertion_index = (positional.position == NSPositionBefore)
                                  ? anchor_location->index
                                  : (anchor_location->index + 1);
  return TabDestination(dest_window, anchor_location->browser->GetWeakPtr(),
                        insertion_index);
}

// Resolves `NSPositionBeginning` / `NSPositionEnd` destinations targeting a
// window or its `tabs` collection.
std::optional<TabDestination> ResolveContainerBoundaryDestination(
    NSScriptCommand* command,
    NSPositionalSpecifier* positional,
    Error not_allowed_error) {
  NSScriptClassDescription* tab_class_desc =
      [NSScriptSuiteRegistry.sharedScriptSuiteRegistry
          classDescriptionWithAppleEventCode:kTabClassCode];
  if (!tab_class_desc) {
    command.scriptErrorNumber = NSInternalScriptError;
    return std::nullopt;
  }

  [positional setInsertionClassDescription:tab_class_desc];
  [positional evaluate];

  WindowAppleScript* dest_window =
      base::apple::ObjCCast<WindowAppleScript>(positional.insertionContainer);
  if (!dest_window ||
      ![positional.insertionKey isEqualToString:kTabsProperty] ||
      positional.insertionReplaces) {
    if (command.scriptErrorNumber == NSNoScriptError) {
      command.scriptErrorNumber = NSArgumentsWrongScriptError;
    }
    return std::nullopt;
  }

  return MakeWindowDestination(
      dest_window,
      /*at_beginning=*/positional.position == NSPositionBeginning,
      not_allowed_error);
}

}  // namespace

TabSourceResult::TabSourceResult() = default;
TabSourceResult::TabSourceResult(TabSourceResult&&) = default;
TabSourceResult& TabSourceResult::operator=(TabSourceResult&&) = default;
TabSourceResult::~TabSourceResult() = default;

TabDestination::TabDestination() = default;
TabDestination::TabDestination(WindowAppleScript* window,
                               base::WeakPtr<BrowserWindowInterface> browser,
                               int insertion_index)
    : window(window),
      browser(std::move(browser)),
      insertion_index(insertion_index) {}
TabDestination::TabDestination(TabDestination&&) = default;
TabDestination& TabDestination::operator=(TabDestination&&) = default;
TabDestination::~TabDestination() = default;

TabInsertionCursor::TabInsertionCursor(const TabStripModel& tab_strip,
                                       int desired_index) {
  const int initial_pinned_count = tab_strip.IndexOfFirstNonPinnedTab();
  pinned_gap_ = std::clamp(desired_index, 0, initial_pinned_count);
  unpinned_gap_ =
      std::clamp(desired_index, initial_pinned_count, tab_strip.count());
}

TabInsertionPlacement TabInsertionCursor::NextInsertionPlacement(
    const TabStripModel& tab_strip,
    bool pinned) const {
  return ComputeTabInsertionPlacement(
      tab_strip, pinned ? pinned_gap_ : unpinned_gap_, pinned);
}

void TabInsertionCursor::AdvanceAfterInsert(int actual_index, bool pinned) {
  if (pinned) {
    pinned_gap_ = actual_index + 1;
    // Inserting a pinned tab shifts all unpinned indices right by 1.
    unpinned_gap_ += 1;
  } else {
    unpinned_gap_ = actual_index + 1;
  }
}

int TabInsertionCursor::NextSameWindowMoveIndex(const TabStripModel& tab_strip,
                                                int from_index,
                                                bool pinned) const {
  const int pinned_count = tab_strip.IndexOfFirstNonPinnedTab();
  const int clamped_gap =
      pinned ? std::clamp(pinned_gap_, 0, pinned_count)
             : std::clamp(unpinned_gap_, pinned_count, tab_strip.count());
  return (from_index < clamped_gap) ? (clamped_gap - 1) : clamped_gap;
}

void TabInsertionCursor::AdvanceAfterSameWindowMove(int actual_index,
                                                    bool pinned) {
  if (pinned) {
    pinned_gap_ = actual_index + 1;
  } else {
    unpinned_gap_ = actual_index + 1;
  }
}

bool IsClassDescriptionForClass(NSScriptClassDescription* class_description,
                                Class expected_class) {
  return [class_description.implementationClassName
      isEqualToString:NSStringFromClass(expected_class)];
}

bool IsSpecifierForClass(NSScriptObjectSpecifier* spec, Class expected_class) {
  return IsClassDescriptionForClass(spec.keyClassDescription, expected_class);
}

id EvaluateSpecifier(NSScriptCommand* command,
                     NSScriptObjectSpecifier* spec,
                     NSInteger fallback_error) {
  return EvaluateSpecifierImpl(command, spec, /*container=*/nil, fallback_error,
                               /*map_invalid_tab=*/false);
}

bool CanEditTabStrip(BrowserWindowInterface* browser) {
  return browser && browser->GetTabStripModel() && browser->GetProfile() &&
         browser->GetType() == BrowserWindowInterface::TYPE_NORMAL &&
         !browser->IsDeleteScheduled() &&
         !browser->GetTabStripModel()->closing_all() &&
         !(browser->capabilities() &&
           browser->capabilities()->IsAttemptingToCloseBrowser()) &&
         TabListInterface::CanEditTabList(*browser->GetProfile());
}

TabSourceResult ExtractSourceTabs(NSScriptCommand* command,
                                  NSScriptObjectSpecifier* key_specifier,
                                  bool allow_missing_location_for_empty_list) {
  if (key_specifier) {
    return ExtractSourceTabsFromKeySpecifier(command, key_specifier);
  }

  id direct_param = command.directParameter;

  // While a bare `TabAppleScript` in `directParameter` is not actually hit via
  // Cocoa Scripting today, it is useful for construction during tests, and
  // theoretically it would be valid for Cocoa Scripting to set it, so handle
  // this case.
  if (TabAppleScript* direct_tab =
          base::apple::ObjCCast<TabAppleScript>(direct_param)) {
    TabSourceResult result;
    result.tabs = @[ direct_tab ];
    result.kind = TabSourceKind::kTabs;
    return result;
  }

  if (NSArray* direct_array = base::apple::ObjCCast<NSArray>(direct_param)) {
    return ExtractSourceTabsFromDirectArray(
        command, direct_array, allow_missing_location_for_empty_list);
  }

  return TabSourceResult();
}

std::optional<TabDestination> ResolveTabDestination(NSScriptCommand* command,
                                                    Error not_allowed_error) {
  id to_location = command.evaluatedArguments[kToLocationArgument];
  if (!to_location) {
    if (command.scriptErrorNumber == NSNoScriptError) {
      command.scriptErrorNumber = NSRequiredArgumentsMissingScriptError;
    }
    return std::nullopt;
  }

  // `<verb> <tab(s)> to <window>` appends to the end of the target window.
  if (WindowAppleScript* dest_window =
          base::apple::ObjCCast<WindowAppleScript>(to_location)) {
    return MakeWindowDestination(dest_window, /*at_beginning=*/false,
                                 not_allowed_error);
  }

  NSPositionalSpecifier* positional =
      base::apple::ObjCCast<NSPositionalSpecifier>(to_location);
  if (!positional) {
    command.scriptErrorNumber = NSArgumentsWrongScriptError;
    return std::nullopt;
  }

  switch (positional.position) {
    case NSPositionReplace:
      return ResolveReplaceDestination(command, positional, not_allowed_error);
    case NSPositionBefore:
    case NSPositionAfter:
      return ResolveRelativeTabDestination(command, positional);
    case NSPositionBeginning:
    case NSPositionEnd:
      return ResolveContainerBoundaryDestination(command, positional,
                                                 not_allowed_error);
  }

  command.scriptErrorNumber = NSArgumentsWrongScriptError;
  return std::nullopt;
}

TabInsertionPlacement ComputeTabInsertionPlacement(
    const TabStripModel& tab_strip,
    int desired_index,
    bool pinned) {
  const int pinned_count = tab_strip.IndexOfFirstNonPinnedTab();
  const int constrained_index =
      pinned ? std::clamp(desired_index, 0, pinned_count)
             : std::clamp(desired_index, pinned_count, tab_strip.count());
  // If inserting an unpinned tab strictly inside a tab group, assign it to
  // that group so group contiguity is preserved instead of tripping
  // TabCollection::ToDirectIndex()'s CHECK.
  const std::optional<tab_groups::TabGroupId> insertion_group =
      (!pinned && tab_strip.SupportsTabGroups())
          ? tab_strip.GetSurroundingTabGroup(constrained_index)
          : std::nullopt;
  return {constrained_index, insertion_group};
}

}  // namespace AppleScript
