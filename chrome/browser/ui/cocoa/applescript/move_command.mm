// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/ui/cocoa/applescript/move_command.h"

#import <AppKit/AppKit.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <set>
#include <utility>
#include <vector>

#include "base/apple/foundation_util.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/devtools/devtools_window.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/desktop_browser_window_capabilities.h"
#include "chrome/browser/ui/cocoa/applescript/apple_event_util.h"
#include "chrome/browser/ui/cocoa/applescript/constants_applescript.h"
#include "chrome/browser/ui/cocoa/applescript/error_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/tab_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/window_applescript.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/tab_groups/tab_group_id.h"
#include "content/public/browser/web_contents.h"

namespace {

// Upper bound on nested list depth when flattening direct-parameter lists or
// evaluated results, preventing stack exhaustion on crafted Apple Events.
constexpr int kMaxListDepth = 16;

enum class MoveSourceKind {
  // The move command does not target TabAppleScript; defer to NSMoveCommand.
  kNotTab,
  // The move command targets TabAppleScript, but evaluating it failed and an
  // error has already been recorded on the command.
  kError,
  // The move command targets zero or more evaluated TabAppleScript objects.
  kTabs,
};

struct MoveSourceResult {
  MoveSourceKind kind = MoveSourceKind::kNotTab;
  // True when the input was a plural specifier or list (e.g. `every tab`,
  // `tabs 1 thru 3`), meaning the command must return a list even if 0 or 1
  // tabs matched rather than a single specifier.
  bool is_multiple = false;
  // Populated when `kind == MoveSourceKind::kTabs`; always non-nil in that
  // case, and may be empty for a 0-match query or empty list.
  NSMutableArray<TabAppleScript*>* tabs = nil;
};

struct MoveDestination {
  WindowAppleScript* window = nil;
  base::WeakPtr<BrowserWindowInterface> browser;
  // 0-based insertion gap in `browser->GetTabStripModel()`, in [0, count()].
  int insertion_index = 0;
};

bool IsTabSpecifier(NSScriptObjectSpecifier* spec) {
  return [spec.keyClassDescription.implementationClassName
      isEqualToString:NSStringFromClass([TabAppleScript class])];
}

bool IsWindowSpecifier(NSScriptObjectSpecifier* spec) {
  return [spec.keyClassDescription.implementationClassName
      isEqualToString:NSStringFromClass([WindowAppleScript class])];
}

bool CanMutateNormalBrowser(BrowserWindowInterface* browser) {
  return browser && browser->GetTabStripModel() && browser->GetProfile() &&
         browser->GetType() == BrowserWindowInterface::TYPE_NORMAL &&
         !browser->IsDeleteScheduled() &&
         !browser->GetTabStripModel()->closing_all() &&
         !(browser->capabilities() &&
           browser->capabilities()->IsAttemptingToCloseBrowser());
}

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
// `NSMoveCommand`) without prematurely evaluating specifiers.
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
    if (IsTabSpecifier(spec)) {
      info.mentions_tabs = true;
    }
  }
}

// Inspects the raw `ToLocation` argument without triggering evaluation of
// `command.evaluatedArguments` or an `NSPositionalSpecifier` (which would
// mutate its `_evaluated` flag before falling through to `super`). Used only
// to decide whether an empty or overly deep direct-parameter list is targeting
// tabs.
bool IsTabMoveDestination(id to_location) {
  if ([to_location isKindOfClass:[WindowAppleScript class]]) {
    return true;
  }
  if (NSScriptObjectSpecifier* spec =
          base::apple::ObjCCast<NSScriptObjectSpecifier>(to_location)) {
    return IsWindowSpecifier(spec);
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
      return IsTabSpecifier(spec);
    case NSPositionReplace:
      return IsWindowSpecifier(spec);
    case NSPositionBeginning:
    case NSPositionEnd:
      return IsWindowSpecifier(spec) ||
             [spec.key isEqualToString:AppleScript::kTabsProperty];
  }
  return false;
}

void SetSpecifierEvaluationError(NSScriptCommand* command,
                                 NSInteger specifier_error,
                                 NSInteger fallback_script_error) {
  if (specifier_error == NSInvalidIndexSpecifierError) {
    AppleScript::SetError(AppleScript::Error::kInvalidTab);
    return;
  }
  if (command.scriptErrorNumber == NSNoScriptError) {
    command.scriptErrorNumber = fallback_script_error;
  }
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
      if (!IsTabSpecifier(spec)) {
        command.scriptErrorNumber = NSArgumentsWrongScriptError;
        return false;
      }
      spec.evaluationErrorNumber = NSNoSpecifierError;
      id evaluated = spec.objectsByEvaluatingSpecifier;
      if (spec.evaluationErrorNumber != NSNoSpecifierError) {
        SetSpecifierEvaluationError(command, spec.evaluationErrorNumber,
                                    NSKeySpecifierEvaluationScriptError);
        return false;
      }
      if (!evaluated) {
        AppleScript::SetError(AppleScript::Error::kInvalidTab);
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

MoveSourceResult ExtractSourceTabs(ChromeMoveCommand* command) {
  MoveSourceResult result;
  result.tabs = [NSMutableArray array];

  // For single-specifier direct parameters (e.g. `move tab 1 of window 1`,
  // `move active tab of window 1`, `move tabs 1 thru 2 of window 1`,
  // `move every tab of every window whose ...`), `NSMoveCommand` splits the
  // innermost specifier into `keySpecifier` (e.g. `tab 1`, `active tab`,
  // `tabs 1 thru 2`) and leaves its container in `receiversSpecifier` (e.g.
  // `window 1`, `every window`).
  if (NSScriptObjectSpecifier* key_spec = command.keySpecifier) {
    if (!IsTabSpecifier(key_spec)) {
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
        result.kind = MoveSourceKind::kError;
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

    for (id receiver in receiver_list) {
      key_spec.evaluationErrorNumber = NSNoSpecifierError;
      id evaluated = [key_spec objectsByEvaluatingWithContainers:receiver];
      if (key_spec.evaluationErrorNumber != NSNoSpecifierError) {
        SetSpecifierEvaluationError(command, key_spec.evaluationErrorNumber,
                                    NSKeySpecifierEvaluationScriptError);
        result.kind = MoveSourceKind::kError;
        return result;
      }
      if (!evaluated) {
        AppleScript::SetError(AppleScript::Error::kInvalidTab);
        result.kind = MoveSourceKind::kError;
        return result;
      }
      if ([evaluated isKindOfClass:[NSArray class]]) {
        result.is_multiple = true;
      }
      if (!CollectTabsFromEvaluatedObject(evaluated, result.tabs)) {
        command.scriptErrorNumber = NSArgumentsWrongScriptError;
        result.kind = MoveSourceKind::kError;
        return result;
      }
    }
    result.kind = MoveSourceKind::kTabs;
    return result;
  }

  id direct_param = command.directParameter;

  // While a bare `TabAppleScript` in `directParameter` is not actually hit via
  // Cocoa Scripting today, it is useful for construction during tests, and
  // theoretically it would be valid for Cocoa Scripting to set it, so handle
  // this case.
  if (TabAppleScript* direct_tab =
          base::apple::ObjCCast<TabAppleScript>(direct_param)) {
    [result.tabs addObject:direct_tab];
    result.kind = MoveSourceKind::kTabs;
    return result;
  }

  // For list direct parameters (`move {tab 1 of window 1, tab 3 of window 1}`
  // or `set tabset to every tab ...; move tabset to ...`), `keySpecifier` is
  // nil and `directParameter` holds the list.
  if (NSArray* direct_array = base::apple::ObjCCast<NSArray>(direct_param)) {
    DirectParameterListInfo info;
    InspectDirectParameterList(direct_array, info);
    id raw_to_location = command.arguments[@"ToLocation"];

    if (info.exceeds_max_depth) {
      if (info.mentions_tabs || IsTabMoveDestination(raw_to_location)) {
        command.scriptErrorNumber = NSArgumentsWrongScriptError;
        result.kind = MoveSourceKind::kError;
      }
      return result;
    }

    if (!info.has_leaf) {
      if (IsTabMoveDestination(raw_to_location)) {
        result.is_multiple = true;
        result.kind = MoveSourceKind::kTabs;
      }
      return result;
    }

    if (!info.mentions_tabs) {
      return result;
    }

    result.is_multiple = true;
    if (!EvaluateDirectParameterTabList(command, direct_array, result.tabs)) {
      result.kind = MoveSourceKind::kError;
      return result;
    }
    result.kind = MoveSourceKind::kTabs;
    return result;
  }

  return result;
}

std::optional<MoveDestination> MakeWindowDestination(
    WindowAppleScript* dest_window,
    bool at_beginning) {
  BrowserWindowInterface* browser = dest_window.browser;
  if (!browser || !browser->GetTabStripModel()) {
    AppleScript::SetError(AppleScript::Error::kMoveTabNotAllowed);
    return std::nullopt;
  }
  const int insertion_index =
      at_beginning ? 0 : browser->GetTabStripModel()->count();
  return MoveDestination{dest_window, browser->GetWeakPtr(), insertion_index};
}

std::optional<MoveDestination> ResolveMoveDestination(
    ChromeMoveCommand* command) {
  id to_location = command.evaluatedArguments[@"ToLocation"];
  if (!to_location) {
    if (command.scriptErrorNumber == NSNoScriptError) {
      command.scriptErrorNumber = NSRequiredArgumentsMissingScriptError;
    }
    return std::nullopt;
  }

  // `move <tab(s)> to <window>` appends to the end of the target window.
  if (WindowAppleScript* dest_window =
          base::apple::ObjCCast<WindowAppleScript>(to_location)) {
    return MakeWindowDestination(dest_window, /*at_beginning=*/false);
  }

  NSPositionalSpecifier* positional =
      base::apple::ObjCCast<NSPositionalSpecifier>(to_location);
  if (!positional) {
    command.scriptErrorNumber = NSArgumentsWrongScriptError;
    return std::nullopt;
  }

  switch (positional.position) {
    case NSPositionReplace: {
      // Cocoa Scripting wraps a bare object specifier passed for a `location
      // specifier` parameter (such as `move tab 1 of window 1 to window 2`) in
      // an `NSPositionalSpecifier` with `NSPositionReplace`. Allow moving into
      // a `window` (appending to the end of its tabs), but reject replacing an
      // existing `tab` or any other object.
      NSScriptObjectSpecifier* ref_spec = positional.objectSpecifier;
      if (!IsWindowSpecifier(ref_spec)) {
        command.scriptErrorNumber = NSArgumentsWrongScriptError;
        return std::nullopt;
      }

      ref_spec.evaluationErrorNumber = NSNoSpecifierError;
      id evaluated_ref = ref_spec.objectsByEvaluatingSpecifier;
      if (ref_spec.evaluationErrorNumber != NSNoSpecifierError) {
        if (command.scriptErrorNumber == NSNoScriptError) {
          command.scriptErrorNumber = NSArgumentEvaluationScriptError;
        }
        return std::nullopt;
      }

      WindowAppleScript* dest_window =
          base::apple::ObjCCast<WindowAppleScript>(evaluated_ref);
      if (!dest_window) {
        command.scriptErrorNumber = NSArgumentsWrongScriptError;
        return std::nullopt;
      }
      return MakeWindowDestination(dest_window, /*at_beginning=*/false);
    }

    case NSPositionBefore:
    case NSPositionAfter: {
      // Evaluate the anchor specifier manually instead of calling
      // `-[NSPositionalSpecifier evaluate]`:
      //  - For a case such as `before active tab of window 1`, `active tab` is
      //    not an element but rather a property of the window, and therefore
      //    `-evaluate` fails with `errAENotAnElement`. That is too useful to
      //    disallow.
      //  - For a case such as `before tab 99 of window 1`, `-evaluate` does not
      //    bounds-check `NSIndexSpecifier` and sets `insertionIndex` to 98
      //    without error.
      NSScriptObjectSpecifier* ref_spec = positional.objectSpecifier;
      if (!IsTabSpecifier(ref_spec)) {
        command.scriptErrorNumber = NSArgumentsWrongScriptError;
        return std::nullopt;
      }

      ref_spec.evaluationErrorNumber = NSNoSpecifierError;
      id evaluated_ref = ref_spec.objectsByEvaluatingSpecifier;
      if (ref_spec.evaluationErrorNumber != NSNoSpecifierError) {
        SetSpecifierEvaluationError(command, ref_spec.evaluationErrorNumber,
                                    NSArgumentEvaluationScriptError);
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
          AppleScript::SetError(AppleScript::Error::kInvalidTab);
          return std::nullopt;
        }
        anchor_tab = (positional.position == NSPositionBefore)
                         ? ref_tabs.firstObject
                         : ref_tabs.lastObject;
      } else {
        AppleScript::SetError(AppleScript::Error::kInvalidTab);
        return std::nullopt;
      }

      std::optional<AppleScript::TabStripLocation> anchor_location =
          AppleScript::FindTabStripLocation(anchor_tab.webContents);
      if (!anchor_location) {
        AppleScript::SetError(AppleScript::Error::kInvalidTab);
        return std::nullopt;
      }

      WindowAppleScript* dest_window = [[WindowAppleScript alloc]
          initWithBrowser:&anchor_location->browser.get()];
      const int insertion_index = (positional.position == NSPositionBefore)
                                      ? anchor_location->index
                                      : (anchor_location->index + 1);
      return MoveDestination{
          dest_window, anchor_location->browser->GetWeakPtr(), insertion_index};
    }

    case NSPositionBeginning:
    case NSPositionEnd: {
      NSScriptClassDescription* tab_class_desc =
          [NSScriptSuiteRegistry.sharedScriptSuiteRegistry
              classDescriptionWithAppleEventCode:'CrTb'];
      if (!tab_class_desc) {
        command.scriptErrorNumber = NSInternalScriptError;
        return std::nullopt;
      }

      [positional setInsertionClassDescription:tab_class_desc];
      [positional evaluate];

      WindowAppleScript* dest_window = base::apple::ObjCCast<WindowAppleScript>(
          positional.insertionContainer);
      if (!dest_window ||
          ![positional.insertionKey
              isEqualToString:AppleScript::kTabsProperty] ||
          positional.insertionReplaces) {
        if (command.scriptErrorNumber == NSNoScriptError) {
          command.scriptErrorNumber = NSArgumentsWrongScriptError;
        }
        return std::nullopt;
      }

      return MakeWindowDestination(
          dest_window,
          /*at_beginning=*/positional.position == NSPositionBeginning);
    }
  }

  command.scriptErrorNumber = NSArgumentsWrongScriptError;
  return std::nullopt;
}

int InsertDetachedTab(TabStripModel* tab_strip,
                      std::unique_ptr<tabs::TabModel> detached_tab,
                      int desired_index,
                      bool was_pinned) {
  const int pinned_count = tab_strip->IndexOfFirstNonPinnedTab();
  const int constrained_index =
      was_pinned ? std::clamp(desired_index, 0, pinned_count)
                 : std::clamp(desired_index, pinned_count, tab_strip->count());
  // If inserting an unpinned tab strictly inside a tab group, assign it to
  // that group so group contiguity is preserved instead of tripping
  // TabCollection::ToDirectIndex()'s CHECK.
  const std::optional<tab_groups::TabGroupId> insertion_group =
      (!was_pinned && tab_strip->SupportsTabGroups())
          ? tab_strip->GetSurroundingTabGroup(constrained_index)
          : std::nullopt;
  const int add_types =
      was_pinned ? AddTabTypes::ADD_PINNED : AddTabTypes::ADD_NONE;
  return tab_strip->InsertDetachedTabAt(
      constrained_index, std::move(detached_tab), add_types, insertion_group);
}

}  // namespace

@implementation ChromeMoveCommand

- (id)performDefaultImplementation {
  std::optional<AppleScript::ScopedCurrentScriptCommand> current_command;
  if (!AppleScript::GetCurrentScriptCommand()) {
    current_command.emplace(self);
  }

  MoveSourceResult source = ExtractSourceTabs(self);
  if (source.kind == MoveSourceKind::kNotTab) {
    return [super performDefaultImplementation];
  }
  if (source.kind == MoveSourceKind::kError) {
    return nil;
  }

  std::optional<MoveDestination> destination = ResolveMoveDestination(self);
  if (!destination) {
    return nil;
  }

  BrowserWindowInterface* dest_browser = destination->browser.get();
  if (!CanMutateNormalBrowser(dest_browser)) {
    AppleScript::SetError(AppleScript::Error::kMoveTabNotAllowed);
    return nil;
  }

  // Validate and deduplicate all source tabs before mutating any tab strip so
  // that an error on a later tab never leaves the browser partially mutated.
  Profile* dest_profile = dest_browser->GetProfile();
  std::vector<base::WeakPtr<content::WebContents>> tabs_to_move;
  NSMutableArray<TabAppleScript*>* unique_source_tabs =
      [NSMutableArray arrayWithCapacity:source.tabs.count];
  std::set<content::WebContents*> seen_contents;

  for (TabAppleScript* tab in source.tabs) {
    content::WebContents* web_contents = tab.webContents;
    std::optional<AppleScript::TabStripLocation> loc =
        AppleScript::FindTabStripLocation(web_contents);
    if (!loc) {
      AppleScript::SetError(AppleScript::Error::kInvalidTab);
      return nil;
    }

    BrowserWindowInterface* source_browser = &loc->browser.get();
    // `TabStripModel::DetachTabAtForInsertion` CHECKs that the source tab strip
    // has an active tab.
    if (!CanMutateNormalBrowser(source_browser) ||
        !loc->tab_strip->GetActiveTab() ||
        DevToolsWindow::IsDevToolsWindow(web_contents)) {
      AppleScript::SetError(AppleScript::Error::kMoveTabNotAllowed);
      return nil;
    }

    if (source_browser->GetProfile() != dest_profile) {
      AppleScript::SetError(AppleScript::Error::kMoveTabIncompatibleProfile);
      return nil;
    }

    if (seen_contents.insert(web_contents).second) {
      tabs_to_move.push_back(web_contents->GetWeakPtr());
      [unique_source_tabs addObject:tab];
    }
  }

  if (tabs_to_move.empty()) {
    return source.is_multiple ? @[] : nil;
  }

  // Don't mutate any tab strip while a drag session is active in this profile.
  if (!TabListInterface::CanEditTabList(*dest_profile)) {
    AppleScript::SetError(AppleScript::Error::kMoveTabNotAllowed);
    return nil;
  }

  // Maintain separate insertion gaps for the pinned and unpinned sections so
  // moving multiple tabs (including mixed pinned/unpinned sets) preserves order
  // while respecting TabStripModel's pinned-before-unpinned invariant.
  TabStripModel* dest_tab_strip = dest_browser->GetTabStripModel();
  const int initial_pinned_count = dest_tab_strip->IndexOfFirstNonPinnedTab();
  int pinned_gap =
      std::clamp(destination->insertion_index, 0, initial_pinned_count);
  int unpinned_gap = std::clamp(destination->insertion_index,
                                initial_pinned_count, dest_tab_strip->count());

  NSMutableArray<NSScriptObjectSpecifier*>* moved_specifiers =
      [NSMutableArray arrayWithCapacity:tabs_to_move.size()];
  base::WeakPtr<BrowserWindowInterface> dest_browser_weak =
      destination->browser;

  for (size_t i = 0; i < tabs_to_move.size(); ++i) {
    if (!CanMutateNormalBrowser(dest_browser_weak.get()) ||
        !TabListInterface::CanEditTabList(*dest_browser_weak->GetProfile())) {
      AppleScript::SetError(AppleScript::Error::kMoveTabNotAllowed);
      return nil;
    }

    content::WebContents* web_contents = tabs_to_move[i].get();
    std::optional<AppleScript::TabStripLocation> source_loc =
        AppleScript::FindTabStripLocation(web_contents);
    if (!source_loc) {
      continue;
    }

    BrowserWindowInterface* source_browser = &source_loc->browser.get();
    // `TabStripModel::DetachTabAtForInsertion` CHECKs that the source tab strip
    // has an active tab.
    if (!CanMutateNormalBrowser(source_browser) ||
        source_browser->GetProfile() != dest_browser_weak->GetProfile() ||
        !source_loc->tab_strip->GetActiveTab()) {
      continue;
    }

    TabStripModel* live_dest_tab_strip = dest_browser_weak->GetTabStripModel();
    const bool same_window =
        (&source_loc->tab_strip.get() == live_dest_tab_strip);
    const int from_index = source_loc->index;
    const bool was_pinned = source_loc->tab_strip->IsTabPinned(from_index);
    base::WeakPtr<BrowserWindowInterface> source_browser_weak =
        source_browser->GetWeakPtr();

    // Release `source_loc`'s `raw_ref`s before mutating any tab strip so they
    // cannot dangle if an observer destroys the source browser synchronously.
    source_loc.reset();

    if (same_window) {
      const int current_pinned_count =
          live_dest_tab_strip->IndexOfFirstNonPinnedTab();
      int& gap = was_pinned ? pinned_gap : unpinned_gap;
      gap = was_pinned ? std::clamp(gap, 0, current_pinned_count)
                       : std::clamp(gap, current_pinned_count,
                                    live_dest_tab_strip->count());
      const int desired_index = (from_index < gap) ? (gap - 1) : gap;
      int actual_index = from_index;
      if (desired_index != from_index) {
        actual_index = live_dest_tab_strip->MoveWebContentsAt(
            from_index, desired_index, /*select_after_move=*/false);
      }
      gap = actual_index + 1;
    } else {
      std::unique_ptr<tabs::TabModel> detached_tab =
          source_browser_weak->GetTabStripModel()->DetachTabAtForInsertion(
              from_index);
      if (!detached_tab) {
        continue;
      }

      if (!CanMutateNormalBrowser(dest_browser_weak.get())) {
        // Destination became unusable during detach (e.g. closed by an
        // observer). Re-attach to the source browser if still alive so the tab
        // is not silently lost.
        if (CanMutateNormalBrowser(source_browser_weak.get())) {
          InsertDetachedTab(source_browser_weak->GetTabStripModel(),
                            std::move(detached_tab), from_index, was_pinned);
        }
        AppleScript::SetError(AppleScript::Error::kMoveTabNotAllowed);
        return nil;
      }

      const int actual_index = InsertDetachedTab(
          dest_browser_weak->GetTabStripModel(), std::move(detached_tab),
          was_pinned ? pinned_gap : unpinned_gap, was_pinned);
      if (was_pinned) {
        pinned_gap = actual_index + 1;
        // Inserting a pinned tab shifts all unpinned indices right by 1.
        unpinned_gap += 1;
      } else {
        unpinned_gap = actual_index + 1;
      }
    }

    if (tabs_to_move[i]) {
      TabAppleScript* moved_tab = unique_source_tabs[i];
      [moved_tab setContainer:destination->window
                     property:AppleScript::kTabsProperty];
      if (NSScriptObjectSpecifier* spec = moved_tab.objectSpecifier) {
        [moved_specifiers addObject:spec];
      }
    }
  }

  if (source.is_multiple) {
    return moved_specifiers;
  }
  return moved_specifiers.firstObject;
}

@end
