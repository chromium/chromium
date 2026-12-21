// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/ui/cocoa/applescript/move_command.h"

#import <Foundation/Foundation.h>

#include <memory>
#include <optional>
#include <set>
#include <utility>
#include <vector>

#include "base/memory/weak_ptr.h"
#include "chrome/browser/devtools/devtools_window.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#import "chrome/browser/ui/cocoa/applescript/apple_event_util.h"
#import "chrome/browser/ui/cocoa/applescript/constants_applescript.h"
#include "chrome/browser/ui/cocoa/applescript/error_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/tab_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/tab_command_utils.h"
#import "chrome/browser/ui/cocoa/applescript/window_applescript.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "content/public/browser/web_contents.h"

namespace {

struct MoveTabEntry {
  base::WeakPtr<content::WebContents> web_contents;
  TabAppleScript* script_tab = nil;
};

enum class CrossWindowMoveResult {
  kMoved,
  kSkipped,
  kFailed,
};

int InsertDetachedTab(TabStripModel* tab_strip,
                      std::unique_ptr<tabs::TabModel> detached_tab,
                      const AppleScript::TabInsertionPlacement& placement,
                      bool was_pinned) {
  const int add_types =
      was_pinned ? AddTabTypes::ADD_PINNED : AddTabTypes::ADD_NONE;
  return tab_strip->InsertDetachedTabAt(
      placement.index, std::move(detached_tab), add_types, placement.group);
}

// Validates and deduplicates all source tabs before mutating any tab strip so
// that an error on a later tab never leaves the browser partially mutated.
// Records an AppleScript error and returns `std::nullopt` on failure.
std::optional<std::vector<MoveTabEntry>> ValidateAndDeduplicateSourceTabs(
    NSArray<TabAppleScript*>* source_tabs,
    Profile* dest_profile) {
  std::vector<MoveTabEntry> entries;
  entries.reserve(source_tabs.count);
  std::set<content::WebContents*> seen_contents;

  for (TabAppleScript* tab in source_tabs) {
    content::WebContents* web_contents = tab.webContents;
    std::optional<AppleScript::TabStripLocation> loc =
        AppleScript::FindTabStripLocation(web_contents);
    if (!loc) {
      AppleScript::SetError(AppleScript::Error::kInvalidTab);
      return std::nullopt;
    }

    BrowserWindowInterface* source_browser = &loc->browser.get();
    // `TabStripModel::DetachTabAtForInsertion` CHECKs that the source tab strip
    // has an active tab.
    if (!AppleScript::CanEditTabStrip(source_browser) ||
        !loc->tab_strip->GetActiveTab() ||
        DevToolsWindow::IsDevToolsWindow(web_contents)) {
      AppleScript::SetError(AppleScript::Error::kMoveTabNotAllowed);
      return std::nullopt;
    }

    if (source_browser->GetProfile() != dest_profile) {
      AppleScript::SetError(AppleScript::Error::kMoveTabIncompatibleProfile);
      return std::nullopt;
    }

    if (seen_contents.insert(web_contents).second) {
      entries.push_back({web_contents->GetWeakPtr(), tab});
    }
  }

  return entries;
}

void MoveTabWithinWindow(TabStripModel* tab_strip,
                         int from_index,
                         bool was_pinned,
                         AppleScript::TabInsertionCursor& cursor) {
  const int desired_index =
      cursor.NextSameWindowMoveIndex(*tab_strip, from_index, was_pinned);
  int actual_index = from_index;
  if (desired_index != from_index) {
    actual_index = tab_strip->MoveWebContentsAt(from_index, desired_index,
                                                /*select_after_move=*/false);
  }
  cursor.AdvanceAfterSameWindowMove(actual_index, was_pinned);
}

CrossWindowMoveResult MoveTabAcrossWindows(
    base::WeakPtr<BrowserWindowInterface> source_browser_weak,
    int from_index,
    bool was_pinned,
    base::WeakPtr<BrowserWindowInterface> dest_browser_weak,
    AppleScript::TabInsertionCursor& cursor) {
  std::unique_ptr<tabs::TabModel> detached_tab =
      source_browser_weak->GetTabStripModel()->DetachTabAtForInsertion(
          from_index);
  if (!detached_tab) {
    return CrossWindowMoveResult::kSkipped;
  }

  if (!AppleScript::CanEditTabStrip(dest_browser_weak.get())) {
    // Destination became unusable during detach (e.g. closed by an observer).
    // Re-attach to the source browser if still alive so the tab is not silently
    // lost.
    if (AppleScript::CanEditTabStrip(source_browser_weak.get())) {
      TabStripModel* source_strip = source_browser_weak->GetTabStripModel();
      InsertDetachedTab(source_strip, std::move(detached_tab),
                        AppleScript::ComputeTabInsertionPlacement(
                            *source_strip, from_index, was_pinned),
                        was_pinned);
    }
    AppleScript::SetError(AppleScript::Error::kMoveTabNotAllowed);
    return CrossWindowMoveResult::kFailed;
  }

  TabStripModel* dest_strip = dest_browser_weak->GetTabStripModel();
  const int actual_index = InsertDetachedTab(
      dest_strip, std::move(detached_tab),
      cursor.NextInsertionPlacement(*dest_strip, was_pinned), was_pinned);
  cursor.AdvanceAfterInsert(actual_index, was_pinned);
  return CrossWindowMoveResult::kMoved;
}

}  // namespace

@implementation ChromeMoveCommand

- (id)performDefaultImplementation {
  std::optional<AppleScript::ScopedCurrentScriptCommand> current_command;
  if (!AppleScript::GetCurrentScriptCommand()) {
    current_command.emplace(self);
  }

  AppleScript::TabSourceResult source = AppleScript::ExtractSourceTabs(
      self, self.keySpecifier, /*allow_missing_location_for_empty_list=*/false);
  if (source.kind == AppleScript::TabSourceKind::kNotTab) {
    return [super performDefaultImplementation];
  }
  if (source.kind == AppleScript::TabSourceKind::kError) {
    return nil;
  }

  std::optional<AppleScript::TabDestination> destination =
      AppleScript::ResolveTabDestination(
          self, AppleScript::Error::kMoveTabNotAllowed);
  if (!destination) {
    return nil;
  }

  BrowserWindowInterface* dest_browser = destination->browser.get();
  if (!AppleScript::CanEditTabStrip(dest_browser)) {
    AppleScript::SetError(AppleScript::Error::kMoveTabNotAllowed);
    return nil;
  }

  std::optional<std::vector<MoveTabEntry>> tabs_to_move =
      ValidateAndDeduplicateSourceTabs(source.tabs, dest_browser->GetProfile());
  if (!tabs_to_move) {
    return nil;
  }
  if (tabs_to_move->empty()) {
    return source.is_multiple ? @[] : nil;
  }

  AppleScript::TabInsertionCursor cursor(*dest_browser->GetTabStripModel(),
                                         destination->insertion_index);

  NSMutableArray<NSScriptObjectSpecifier*>* moved_specifiers =
      [NSMutableArray arrayWithCapacity:tabs_to_move->size()];
  base::WeakPtr<BrowserWindowInterface> dest_browser_weak =
      destination->browser;

  for (const MoveTabEntry& entry : *tabs_to_move) {
    if (!AppleScript::CanEditTabStrip(dest_browser_weak.get())) {
      AppleScript::SetError(AppleScript::Error::kMoveTabNotAllowed);
      return nil;
    }

    std::optional<AppleScript::TabStripLocation> source_loc =
        AppleScript::FindTabStripLocation(entry.web_contents.get());
    if (!source_loc) {
      continue;
    }

    BrowserWindowInterface* source_browser = &source_loc->browser.get();
    // `TabStripModel::DetachTabAtForInsertion` CHECKs that the source tab strip
    // has an active tab.
    if (!AppleScript::CanEditTabStrip(source_browser) ||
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
      MoveTabWithinWindow(live_dest_tab_strip, from_index, was_pinned, cursor);
    } else {
      switch (MoveTabAcrossWindows(source_browser_weak, from_index, was_pinned,
                                   dest_browser_weak, cursor)) {
        case CrossWindowMoveResult::kMoved:
          break;
        case CrossWindowMoveResult::kSkipped:
          continue;
        case CrossWindowMoveResult::kFailed:
          return nil;
      }
    }

    if (entry.web_contents) {
      [entry.script_tab setContainer:destination->window
                            property:AppleScript::kTabsProperty];
      if (NSScriptObjectSpecifier* spec = entry.script_tab.objectSpecifier) {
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
