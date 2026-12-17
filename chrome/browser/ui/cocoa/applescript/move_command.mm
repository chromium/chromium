// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/ui/cocoa/applescript/move_command.h"

#import <AppKit/AppKit.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>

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

enum class MoveSourceKind {
  // The move command does not target TabAppleScript; defer to NSMoveCommand.
  kNotTab,
  // The move command targets TabAppleScript, but evaluating it failed and an
  // error has already been recorded on the command.
  kError,
  // The move command targets an evaluated TabAppleScript object.
  kTab,
};

struct MoveSourceResult {
  MoveSourceKind kind = MoveSourceKind::kNotTab;
  TabAppleScript* tab = nil;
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

MoveSourceResult ExtractSourceTab(ChromeMoveCommand* command) {
  MoveSourceResult result;

  // For single-specifier direct parameters (e.g. `move tab 1 of window 1`,
  // `move active tab of window 1`), `NSMoveCommand` splits the innermost
  // specifier into `keySpecifier` (e.g. `tab 1`, `active tab`) and leaves its
  // container in `receiversSpecifier` (e.g. `window 1`).
  if (NSScriptObjectSpecifier* key_spec = command.keySpecifier) {
    if (!IsTabSpecifier(key_spec)) {
      return result;
    }

    id receiver = command.evaluatedReceivers;
    if (!receiver) {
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
      receiver = NSApp;
    }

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

    TabAppleScript* tab = base::apple::ObjCCast<TabAppleScript>(evaluated);
    if (!tab) {
      command.scriptErrorNumber = NSArgumentsWrongScriptError;
      result.kind = MoveSourceKind::kError;
      return result;
    }
    result.tab = tab;
    result.kind = MoveSourceKind::kTab;
    return result;
  }

  // While a bare `TabAppleScript` in `directParameter` is not actually hit via
  // Cocoa Scripting today, it is useful for construction during tests, and
  // theoretically it would be valid for Cocoa Scripting to set it, so handle
  // this case.
  if (TabAppleScript* direct_tab =
          base::apple::ObjCCast<TabAppleScript>(command.directParameter)) {
    result.tab = direct_tab;
    result.kind = MoveSourceKind::kTab;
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

      TabAppleScript* anchor_tab =
          base::apple::ObjCCast<TabAppleScript>(evaluated_ref);
      if (!anchor_tab) {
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

  MoveSourceResult source = ExtractSourceTab(self);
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

  content::WebContents* web_contents = source.tab.webContents;
  std::optional<AppleScript::TabStripLocation> source_loc =
      AppleScript::FindTabStripLocation(web_contents);
  if (!source_loc) {
    AppleScript::SetError(AppleScript::Error::kInvalidTab);
    return nil;
  }

  BrowserWindowInterface* source_browser = &source_loc->browser.get();
  // `TabStripModel::DetachTabAtForInsertion` CHECKs that the source tab strip
  // has an active tab.
  if (!CanMutateNormalBrowser(source_browser) ||
      !source_loc->tab_strip->GetActiveTab() ||
      DevToolsWindow::IsDevToolsWindow(web_contents)) {
    AppleScript::SetError(AppleScript::Error::kMoveTabNotAllowed);
    return nil;
  }

  if (source_browser->GetProfile() != dest_browser->GetProfile()) {
    AppleScript::SetError(AppleScript::Error::kMoveTabIncompatibleProfile);
    return nil;
  }

  // Don't mutate any tab strip while a drag session is active in this profile.
  if (!TabListInterface::CanEditTabList(*dest_browser->GetProfile())) {
    AppleScript::SetError(AppleScript::Error::kMoveTabNotAllowed);
    return nil;
  }

  TabStripModel* dest_tab_strip = dest_browser->GetTabStripModel();
  const bool same_window = (&source_loc->tab_strip.get() == dest_tab_strip);
  const int from_index = source_loc->index;
  const bool was_pinned = source_loc->tab_strip->IsTabPinned(from_index);
  base::WeakPtr<BrowserWindowInterface> dest_browser_weak =
      destination->browser;
  base::WeakPtr<BrowserWindowInterface> source_browser_weak =
      source_browser->GetWeakPtr();
  base::WeakPtr<content::WebContents> web_contents_weak =
      web_contents->GetWeakPtr();

  // Release `source_loc`'s `raw_ref`s before mutating any tab strip so they
  // cannot dangle if an observer destroys the source browser synchronously.
  source_loc.reset();

  if (same_window) {
    const int pinned_count = dest_tab_strip->IndexOfFirstNonPinnedTab();
    const int gap =
        was_pinned ? std::clamp(destination->insertion_index, 0, pinned_count)
                   : std::clamp(destination->insertion_index, pinned_count,
                                dest_tab_strip->count());
    const int desired_index = (from_index < gap) ? (gap - 1) : gap;
    if (desired_index != from_index) {
      dest_tab_strip->MoveWebContentsAt(from_index, desired_index,
                                        /*select_after_move=*/false);
    }
  } else {
    std::unique_ptr<tabs::TabModel> detached_tab =
        source_browser_weak->GetTabStripModel()->DetachTabAtForInsertion(
            from_index);
    if (!detached_tab) {
      return nil;
    }

    if (!CanMutateNormalBrowser(dest_browser_weak.get())) {
      // Destination became unusable during detach (e.g. closed by an observer).
      // Re-attach to the source browser if still alive so the tab is not
      // silently lost.
      if (CanMutateNormalBrowser(source_browser_weak.get())) {
        InsertDetachedTab(source_browser_weak->GetTabStripModel(),
                          std::move(detached_tab), from_index, was_pinned);
      }
      AppleScript::SetError(AppleScript::Error::kMoveTabNotAllowed);
      return nil;
    }

    InsertDetachedTab(dest_browser_weak->GetTabStripModel(),
                      std::move(detached_tab), destination->insertion_index,
                      was_pinned);
  }

  if (!web_contents_weak) {
    return nil;
  }
  [source.tab setContainer:destination->window
                  property:AppleScript::kTabsProperty];
  return source.tab.objectSpecifier;
}

@end
