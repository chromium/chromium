// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/ui/cocoa/applescript/move_command.h"

#import <Foundation/Foundation.h>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
#include <set>
#include <utility>
#include <vector>

#include "base/memory/weak_ptr.h"
#include "chrome/browser/devtools/devtools_window.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/cocoa/applescript/apple_event_util.h"
#include "chrome/browser/ui/cocoa/applescript/constants_applescript.h"
#include "chrome/browser/ui/cocoa/applescript/error_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/tab_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/tab_command_utils.h"
#import "chrome/browser/ui/cocoa/applescript/window_applescript.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "content/public/browser/web_contents.h"

namespace {

int InsertDetachedTab(TabStripModel* tab_strip,
                      std::unique_ptr<tabs::TabModel> detached_tab,
                      int desired_index,
                      bool was_pinned) {
  AppleScript::TabInsertionPlacement placement =
      AppleScript::ComputeTabInsertionPlacement(tab_strip, desired_index,
                                                was_pinned);
  const int add_types =
      was_pinned ? AddTabTypes::ADD_PINNED : AddTabTypes::ADD_NONE;
  return tab_strip->InsertDetachedTabAt(
      placement.index, std::move(detached_tab), add_types, placement.group);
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
  if (!AppleScript::CanMutateNormalBrowser(dest_browser)) {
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
    if (!AppleScript::CanMutateNormalBrowser(source_browser) ||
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
    if (!AppleScript::CanMutateNormalBrowser(dest_browser_weak.get()) ||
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
    if (!AppleScript::CanMutateNormalBrowser(source_browser) ||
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

      if (!AppleScript::CanMutateNormalBrowser(dest_browser_weak.get())) {
        // Destination became unusable during detach (e.g. closed by an
        // observer). Re-attach to the source browser if still alive so the tab
        // is not silently lost.
        if (AppleScript::CanMutateNormalBrowser(source_browser_weak.get())) {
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
