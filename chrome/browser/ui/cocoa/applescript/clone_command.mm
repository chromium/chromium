// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/ui/cocoa/applescript/clone_command.h"

#include <Carbon/Carbon.h>
#import <Foundation/Foundation.h>

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#import "base/apple/foundation_util.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/sys_string_conversions.h"
#include "chrome/browser/devtools/devtools_window.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sessions/session_service_base.h"
#include "chrome/browser/sessions/session_service_lookup.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#import "chrome/browser/ui/cocoa/applescript/apple_event_util.h"
#import "chrome/browser/ui/cocoa/applescript/constants_applescript.h"
#include "chrome/browser/ui/cocoa/applescript/error_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/tab_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/tab_command_utils.h"
#import "chrome/browser/ui/cocoa/applescript/window_applescript.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_muted_utils.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/tab_groups/tab_group_id.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "url/gurl.h"
#include "url/url_constants.h"

// `ChromeCloneCommand` subclasses `NSScriptCommand` directly rather than
// `NSCloneCommand` because Foundation's `NSCloneCommand` overrides private
// argument parsing (`+[NSCloneCommand _getArguments:withParameters:]`) to
// hard-code decoding the direct parameter as a single `typeObjectSpecifier`
// (`'obj '`) in order to resolve `with properties` (`type="record"`). As a
// result, any `NSCloneCommand` subclass rejects `typeAEList` direct parameters
// (such as `duplicate {tab 1, tab 3}` or
// `set ts to every tab ...; duplicate ts`) with `errAECoercionFail` (-1700)
// before `-performDefaultImplementation` is ever invoked, even when
// `scripting.sdef` declares `<type type="specifier" list="yes"/>` and
// `with properties` is omitted.
//
// Subclassing `NSScriptCommand` directly avoids that rejection, at the cost of
// also requiring `with properties` to be declared `type="any"` in
// `scripting.sdef`: Foundation's `NSScriptCommand` only special-cases
// `type="record"` decoding for `NSCloneCommand` and `NSCreateCommand` (as
// documented in Foundation's `Intrinsics.sdef`), and otherwise throws an
// unrecognized selector exception in
// `+[NSDictionary scriptingRecordWithDescriptor:]`. `ChromeCloneCommand`
// therefore mirrors `NSCloneCommand`'s `-setReceiversSpecifier:` splitting,
// decodes `with properties` manually against `TabAppleScript`'s class
// description, and delegates non-tab `duplicate` commands to a stock
// `NSCloneCommand`.

namespace {

// Optional properties to apply to the duplicated tabs.
struct DuplicateTabProperties {
  std::optional<GURL> url;
  std::optional<bool> muted;
  std::optional<bool> pinned;
};

bool CanDuplicateTab(BrowserWindowInterface* browser,
                     int index,
                     content::WebContents* web_contents) {
  return AppleScript::CanEditTabStrip(browser) &&
         chrome::CanDuplicateTabAt(browser, index) &&
         !DevToolsWindow::IsDevToolsWindow(web_contents) &&
         !web_contents->IsPrivileged();
}

// Verifies that `key` names a writable property on `tab_class_desc`. On
// failure, records `errAECoercionFail` (unknown key) or `errAENotModifiable`
// (read-only property) on `command` and returns false.
bool ValidateWritableTabKey(NSScriptCommand* command,
                            NSScriptClassDescription* tab_class_desc,
                            NSString* key) {
  if (!key || ![tab_class_desc hasPropertyForKey:key]) {
    command.scriptErrorNumber = errAECoercionFail;
    return false;
  }
  if (![tab_class_desc hasWritablePropertyForKey:key]) {
    command.scriptErrorNumber = errAENotModifiable;
    return false;
  }
  return true;
}

bool ApplyEvaluatedTabProperty(NSScriptCommand* command,
                               NSString* key,
                               id value,
                               DuplicateTabProperties& out_props) {
  if ([key isEqualToString:AppleScript::kURLProperty]) {
    NSString* url_str = base::apple::ObjCCast<NSString>(value);
    if (!url_str) {
      command.scriptErrorNumber = errAECoercionFail;
      return false;
    }
    out_props.url = GURL(base::SysNSStringToUTF8(url_str));
    return true;
  }
  if ([key isEqualToString:AppleScript::kMutedProperty] ||
      [key isEqualToString:AppleScript::kPinnedProperty]) {
    NSNumber* bool_num = base::apple::ObjCCast<NSNumber>(value);
    if (!bool_num) {
      command.scriptErrorNumber = errAECoercionFail;
      return false;
    }
    if ([key isEqualToString:AppleScript::kMutedProperty]) {
      out_props.muted = bool_num.boolValue;
    } else {
      out_props.pinned = bool_num.boolValue;
    }
    return true;
  }
  command.scriptErrorNumber = errAECoercionFail;
  return false;
}

bool ApplyDescriptorTabProperty(NSScriptCommand* command,
                                NSString* key,
                                NSAppleEventDescriptor* value_desc,
                                DuplicateTabProperties& out_props) {
  if (!value_desc) {
    command.scriptErrorNumber = errAECoercionFail;
    return false;
  }

  // Evaluate nested property/object specifiers (e.g.
  // `with properties {URL: URL of tab 1 of window 1}`) before type-checking.
  if (value_desc.descriptorType == typeObjectSpecifier) {
    NSScriptObjectSpecifier* value_spec =
        [NSScriptObjectSpecifier objectSpecifierWithDescriptor:value_desc];
    if (!value_spec) {
      command.scriptErrorNumber = errAECoercionFail;
      return false;
    }
    id evaluated = AppleScript::EvaluateSpecifier(
        command, value_spec, NSArgumentEvaluationScriptError);
    if (!evaluated) {
      if (command.scriptErrorNumber == NSNoScriptError) {
        command.scriptErrorNumber = NSArgumentEvaluationScriptError;
      }
      return false;
    }
    return ApplyEvaluatedTabProperty(command, key, evaluated, out_props);
  }

  if ([key isEqualToString:AppleScript::kURLProperty]) {
    // cf. `+[NSString(NSScriptAppleEventConversion)
    // _scriptingTextWithDescriptor:]`
    NSString* url_str = value_desc.stringValue;
    if (!url_str) {
      command.scriptErrorNumber = errAECoercionFail;
      return false;
    }
    out_props.url = GURL(base::SysNSStringToUTF8(url_str));
    return true;
  }
  if ([key isEqualToString:AppleScript::kMutedProperty] ||
      [key isEqualToString:AppleScript::kPinnedProperty]) {
    // cf. `+[NSNumber(NSScriptAppleEventConversion)
    // _scriptingBooleanWithDescriptor:]`
    NSAppleEventDescriptor* bool_desc =
        [value_desc coerceToDescriptorType:typeBoolean];
    if (!bool_desc) {
      command.scriptErrorNumber = errAECoercionFail;
      return false;
    }
    if ([key isEqualToString:AppleScript::kMutedProperty]) {
      out_props.muted = bool_desc.booleanValue;
    } else {
      out_props.pinned = bool_desc.booleanValue;
    }
    return true;
  }
  command.scriptErrorNumber = errAECoercionFail;
  return false;
}

// Parses and validates the optional `WithProperties` argument. Because
// `scripting.sdef` declares `with properties` as `type="any"` (see file
// comment), Apple Event dispatches deliver a raw `NSAppleEventDescriptor`
// (`typeAERecord`, or an empty `typeAEList` for `{}`), whereas programmatic
// `NSScriptCommand` callers may pass an `NSDictionary` keyed by Cocoa property
// names.
std::optional<DuplicateTabProperties> ParseDuplicateTabProperties(
    NSScriptCommand* command) {
  DuplicateTabProperties props;
  if (!command.arguments[AppleScript::kWithPropertiesArgument]) {
    return props;
  }

  id evaluated_props =
      command.evaluatedArguments[AppleScript::kWithPropertiesArgument];
  if (!evaluated_props) {
    if (command.scriptErrorNumber == NSNoScriptError) {
      command.scriptErrorNumber = NSArgumentEvaluationScriptError;
    }
    return std::nullopt;
  }

  NSScriptClassDescription* tab_class_desc =
      [NSScriptSuiteRegistry.sharedScriptSuiteRegistry
          classDescriptionWithAppleEventCode:AppleScript::kTabClassCode];
  if (!tab_class_desc) {
    command.scriptErrorNumber = NSInternalScriptError;
    return std::nullopt;
  }

  if (NSAppleEventDescriptor* desc =
          base::apple::ObjCCast<NSAppleEventDescriptor>(evaluated_props)) {
    // AppleScript has no separate syntax for an empty record; `{}` compiles as
    // a 0-item `typeAEList`. Accept both an empty list and an empty record as
    // no property overrides.
    if (desc.descriptorType == typeAEList && desc.numberOfItems == 0) {
      return props;
    }
    if (desc.descriptorType != typeAERecord) {
      command.scriptErrorNumber = errAECoercionFail;
      return std::nullopt;
    }
    for (NSInteger i = 1; i <= desc.numberOfItems; ++i) {
      const AEKeyword keyword = [desc keywordForDescriptorAtIndex:i];
      NSString* key = [tab_class_desc keyWithAppleEventCode:keyword];
      if (!ValidateWritableTabKey(command, tab_class_desc, key)) {
        return std::nullopt;
      }
      NSAppleEventDescriptor* value_desc = [desc descriptorAtIndex:i];
      if (!ApplyDescriptorTabProperty(command, key, value_desc, props)) {
        return std::nullopt;
      }
    }
    return props;
  }

  if (NSDictionary* dict =
          base::apple::ObjCCast<NSDictionary>(evaluated_props)) {
    for (id raw_key in dict) {
      NSString* key = base::apple::ObjCCast<NSString>(raw_key);
      if (!ValidateWritableTabKey(command, tab_class_desc, key)) {
        return std::nullopt;
      }
      if (!ApplyEvaluatedTabProperty(command, key, dict[raw_key], props)) {
        return std::nullopt;
      }
    }
    return props;
  }

  command.scriptErrorNumber = errAECoercionFail;
  return std::nullopt;
}

// Validates all source tabs and URL/JavaScript permissions before cloning or
// mutating any tab strip so that an error on a later tab never leaves the
// browser partially mutated. Records an AppleScript error and returns
// `std::nullopt` on failure.
std::optional<std::vector<base::WeakPtr<content::WebContents>>>
ValidateSourceTabsForDuplicate(NSArray<TabAppleScript*>* source_tabs,
                               const DuplicateTabProperties& properties,
                               Profile* dest_profile) {
  if (properties.url && dest_profile &&
      !AppleScript::ValidateScriptURL(*properties.url, dest_profile)) {
    return std::nullopt;
  }

  std::vector<base::WeakPtr<content::WebContents>> tabs_to_duplicate;
  tabs_to_duplicate.reserve(source_tabs.count);

  for (TabAppleScript* tab in source_tabs) {
    content::WebContents* web_contents = tab.webContents;
    std::optional<AppleScript::TabStripLocation> loc =
        AppleScript::FindTabStripLocation(web_contents);
    if (!loc) {
      AppleScript::SetError(AppleScript::Error::kInvalidTab);
      return std::nullopt;
    }

    BrowserWindowInterface* source_browser = &loc->browser.get();
    if (!CanDuplicateTab(source_browser, loc->index, web_contents)) {
      AppleScript::SetError(AppleScript::Error::kDuplicateTabNotAllowed);
      return std::nullopt;
    }

    if (dest_profile && source_browser->GetProfile() != dest_profile) {
      AppleScript::SetError(
          AppleScript::Error::kDuplicateTabIncompatibleProfile);
      return std::nullopt;
    }

    if (properties.url && !dest_profile &&
        !AppleScript::ValidateScriptURL(*properties.url,
                                        source_browser->GetProfile())) {
      return std::nullopt;
    }

    tabs_to_duplicate.push_back(web_contents->GetWeakPtr());
  }

  if (properties.url && !dest_profile && tabs_to_duplicate.empty() &&
      !AppleScript::ValidateScriptURL(*properties.url, nullptr)) {
    return std::nullopt;
  }

  return tabs_to_duplicate;
}

void InsertClonedTabAtDestination(
    TabStripModel* target_strip,
    std::unique_ptr<content::WebContents> cloned_contents,
    bool should_pin,
    AppleScript::TabInsertionCursor& cursor) {
  const int add_types =
      should_pin ? AddTabTypes::ADD_PINNED : AddTabTypes::ADD_NONE;
  AppleScript::TabInsertionPlacement placement =
      cursor.NextInsertionPlacement(*target_strip, should_pin);
  const int actual_index = target_strip->InsertWebContentsAt(
      placement.index, std::move(cloned_contents), add_types, placement.group);
  cursor.AdvanceAfterInsert(actual_index, should_pin);
}

// Inserts `cloned_contents` immediately after `source_weak` (or after its
// previous clone when the same source tab is duplicated repeatedly in one
// command) in `target_strip`, preserving tab group membership when unpinned.
// Returns false if `source_weak` is no longer in `target_strip` after
// `Clone()`.
bool InsertClonedTabInPlace(
    TabStripModel* target_strip,
    base::WeakPtr<content::WebContents> source_weak,
    std::unique_ptr<content::WebContents> cloned_contents,
    bool should_pin,
    std::map<content::WebContents*, base::WeakPtr<content::WebContents>>&
        last_clone_of) {
  // Re-locate `source_weak` in case an observer mutated indices during
  // `Clone()`.
  std::optional<AppleScript::TabStripLocation> live_source_loc =
      AppleScript::FindTabStripLocation(source_weak.get());
  if (!live_source_loc || &live_source_loc->tab_strip.get() != target_strip) {
    return false;
  }

  int desired_index = live_source_loc->index + 1;
  std::optional<tab_groups::TabGroupId> inherited_group =
      should_pin ? std::nullopt
                 : live_source_loc->tab_strip->GetTabGroupForTab(
                       live_source_loc->index);
  if (auto it = last_clone_of.find(source_weak.get());
      it != last_clone_of.end()) {
    std::optional<AppleScript::TabStripLocation> prev_clone_loc =
        AppleScript::FindTabStripLocation(it->second.get());
    if (prev_clone_loc && &prev_clone_loc->tab_strip.get() == target_strip &&
        target_strip->IsTabPinned(prev_clone_loc->index) == should_pin) {
      desired_index = prev_clone_loc->index + 1;
    }
  }
  live_source_loc.reset();

  AppleScript::TabInsertionPlacement placement =
      AppleScript::ComputeTabInsertionPlacement(*target_strip, desired_index,
                                                should_pin);
  std::optional<tab_groups::TabGroupId> target_group = placement.group;
  if (!should_pin && target_strip->SupportsTabGroups() && inherited_group &&
      target_strip->group_model()->ContainsTabGroup(*inherited_group)) {
    target_group = inherited_group;
  }

  const int add_types =
      should_pin ? AddTabTypes::ADD_PINNED : AddTabTypes::ADD_NONE;
  base::WeakPtr<content::WebContents> cloned_weak =
      cloned_contents->GetWeakPtr();
  target_strip->InsertWebContentsAt(placement.index, std::move(cloned_contents),
                                    add_types, target_group);
  if (source_weak && cloned_weak) {
    last_clone_of[source_weak.get()] = cloned_weak;
  }
  return true;
}

// Sizes and hides a background cloned tab, registers it with session restore,
// applies mute overrides or preserves source mute state, and triggers either
// the requested URL navigation or `LoadIfNecessary()`.
void FinalizeClonedWebContents(
    base::WeakPtr<content::WebContents> cloned_weak,
    base::WeakPtr<BrowserWindowInterface> target_browser_weak,
    bool should_pin,
    bool source_was_muted,
    const DuplicateTabProperties& properties) {
  // Because duplicated tabs are inserted in the background (preserving the
  // window's active tab), size and mark the cloned `WebContents` hidden before
  // triggering navigation/reload so its initial layout uses the window's real
  // content dimensions.
  if (cloned_weak && target_browser_weak) {
    TabStripModel* live_target_strip = target_browser_weak->GetTabStripModel();
    if (content::WebContents* active_contents =
            live_target_strip->GetActiveWebContents();
        active_contents && active_contents != cloned_weak.get()) {
      const gfx::Size active_size =
          active_contents->GetContainerBounds().size();
      if (!active_size.IsEmpty()) {
        cloned_weak->Resize(gfx::Rect(active_size));
      }
      cloned_weak->WasHidden();
    }
  }

  if (cloned_weak && target_browser_weak) {
    if (SessionServiceBase* session_service =
            GetAppropriateSessionServiceIfExisting(target_browser_weak.get())) {
      session_service->TabRestored(cloned_weak.get(), should_pin);
    }
  }

  if (cloned_weak) {
    if (properties.muted.has_value()) {
      SetTabAudioMuted(cloned_weak.get(), *properties.muted,
                       TabMutedReason::kAppleScript, std::string());
    } else if (source_was_muted && !cloned_weak->IsAudioMuted()) {
      SetTabAudioMuted(cloned_weak.get(), true, TabMutedReason::kAppleScript,
                       std::string());
    }
  }

  if (cloned_weak) {
    // `WebContents::Clone()` starts with `needs_reload_ = true` and no live
    // RenderFrame; calling `OpenURL()` with a `javascript:` URL would clear
    // `needs_reload_` without loading the cloned page, leaving the tab
    // permanently blank under the source URL. Only invoke `OpenURL()` for
    // `javascript:` URLs when JavaScript is enabled and the frame is live;
    // otherwise fall through to `LoadIfNecessary()`.
    const bool is_javascript_url =
        properties.url && properties.url->SchemeIs(url::kJavaScriptScheme);
    const bool should_open_url =
        properties.url.has_value() &&
        (!is_javascript_url ||
         (target_browser_weak &&
          AppleScript::IsJavaScriptEnabledForProfile(
              target_browser_weak->GetProfile()) &&
          cloned_weak->GetPrimaryMainFrame()->IsRenderFrameLive()));
    if (should_open_url) {
      cloned_weak->OpenURL(
          content::OpenURLParams::CreateBrowserInitiated(
              *properties.url, ui::mojom::WindowOpenDisposition::kCurrentTab,
              ui::PAGE_TRANSITION_TYPED),
          /*navigation_handle_callback=*/{});
      // If `OpenURL()` did not start a pending navigation (e.g. a browser
      // debug URL, blocked renderer debug URL, or synchronously canceled
      // navigation) and left the cloned frame uninitialized, re-arm
      // `SetNeedsReload()` and call `LoadIfNecessary()` so the cloned entry
      // restores cleanly from cache (`RESTORE` / `RESTORE_WITH_POST`) without
      // forcing a reposting `Reload()`.
      if (cloned_weak && !cloned_weak->GetController().GetPendingEntry() &&
          !cloned_weak->GetPrimaryMainFrame()->IsRenderFrameLive()) {
        if (!cloned_weak->GetController().NeedsReload()) {
          cloned_weak->GetController().SetNeedsReload();
        }
        cloned_weak->GetController().LoadIfNecessary();
      }
    } else {
      cloned_weak->GetController().LoadIfNecessary();
    }
  }
}

}  // namespace

@implementation ChromeCloneCommand {
  NSScriptObjectSpecifier* __strong _keySpecifier;
}

@synthesize keySpecifier = _keySpecifier;

// Mirrors `NSCloneCommand`'s `-setReceiversSpecifier:` by splitting the
// innermost child specifier into `_keySpecifier` and leaving its container in
// `super.receiversSpecifier`. This keeps single-specifier evaluation (including
// ranges, `whose` queries with 0 matches, and invalid tab indices) identical to
// `ChromeMoveCommand` and lets `ExtractSourceTabs()` share the same logic.
- (void)setReceiversSpecifier:(NSScriptObjectSpecifier*)receiversRef {
  if (!receiversRef) {
    _keySpecifier = nil;
    [super setReceiversSpecifier:nil];
    return;
  }

  // `NSScriptObjectSpecifier` chains are doubly linked: `containerSpecifier`
  // is a strong (`retain`) pointer upward, while `childSpecifier` is an
  // unretained (`assign`) back-pointer downward. Setting
  // `receiversRef.containerSpecifier = nil` does not clear
  // `container.childSpecifier`, which would leave a dangling pointer if
  // `receiversRef` is later deallocated before `container`.
  //
  // Check `== receiversRef` before clearing `childSpecifier` because a caller
  // can reuse one container specifier across multiple child specifiers:
  //
  //   // `tab1` sets `winSpec.childSpecifier = tab1`.
  //   tab1 = [[NSIndexSpecifier alloc] initWith... containerSpecifier:winSpec
  //                                                ... index:0];
  //   // `tab2` overwrites `winSpec.childSpecifier = tab2`, while
  //   // `tab1.containerSpecifier` still points to `winSpec`.
  //   tab2 = [[NSIndexSpecifier alloc] initWith... containerSpecifier:winSpec
  //                                                ... index:1];
  //
  // Passing `tab1` here should split `tab1` off `winSpec` without clobbering
  // `winSpec.childSpecifier` (which currently points to `tab2`).
  NSScriptObjectSpecifier* container = receiversRef.containerSpecifier;
  if (container.childSpecifier == receiversRef) {
    container.childSpecifier = nil;
  }
  receiversRef.containerSpecifier = nil;
  _keySpecifier = receiversRef;
  [super setReceiversSpecifier:container];
}

// Delegates non-tab `duplicate` commands to a stock `NSCloneCommand` because
// `ChromeCloneCommand` subclasses `NSScriptCommand` directly (see file comment)
// and cannot simply call `[super performDefaultImplementation]`.
- (id)forwardToStockCloneCommand {
  NSMutableDictionary<NSString*, id>* forwarded_args = nil;
  if (NSDictionary<NSString*, id>* args = self.arguments) {
    forwarded_args = [args mutableCopy];
    if (id with_props = forwarded_args[AppleScript::kWithPropertiesArgument]) {
      // Because `scripting.sdef` declares `with properties` as `type="any"`,
      // Foundation can decode non-record Apple Event arguments into arbitrary
      // Cocoa objects (`NSString`, `NSNumber`, `NSScriptObjectSpecifier`, etc.)
      // or non-record `NSAppleEventDescriptor`s. Stock `NSCloneCommand` expects
      // an `NSDictionary` (from `type="record"`), so reject non-record values
      // with `errAECoercionFail` and strip raw record descriptors before
      // delegating.
      if (NSAppleEventDescriptor* desc =
              base::apple::ObjCCast<NSAppleEventDescriptor>(with_props)) {
        if (desc.descriptorType == typeAERecord ||
            (desc.descriptorType == typeAEList && desc.numberOfItems == 0)) {
          [forwarded_args
              removeObjectForKey:AppleScript::kWithPropertiesArgument];
        } else {
          self.scriptErrorNumber = errAECoercionFail;
          return nil;
        }
      } else if (![with_props isKindOfClass:[NSDictionary class]]) {
        self.scriptErrorNumber = errAECoercionFail;
        return nil;
      }
    }
  }

  NSCloneCommand* stock_command = [[NSCloneCommand alloc]
      initWithCommandDescription:self.commandDescription];
  NSScriptObjectSpecifier* original_container = self.receiversSpecifier;
  if (_keySpecifier) {
    _keySpecifier.containerSpecifier = original_container;
    stock_command.receiversSpecifier = _keySpecifier;
  } else {
    stock_command.directParameter = self.directParameter;
  }
  if (forwarded_args) {
    stock_command.arguments = forwarded_args;
  }

  id result = [stock_command performDefaultImplementation];
  // Reattaching `_keySpecifier.containerSpecifier = original_container` above
  // sets `original_container.childSpecifier = _keySpecifier`, and stock
  // `NSCloneCommand`'s `-setReceiversSpecifier:` detaches `_keySpecifier`
  // without clearing that unretained back-pointer; clear it here for the same
  // reason as in `-setReceiversSpecifier:`.
  if (original_container.childSpecifier == _keySpecifier) {
    original_container.childSpecifier = nil;
  }
  if (stock_command.scriptErrorNumber != NSNoScriptError) {
    self.scriptErrorNumber = stock_command.scriptErrorNumber;
    self.scriptErrorString = stock_command.scriptErrorString;
    self.scriptErrorOffendingObjectDescriptor =
        stock_command.scriptErrorOffendingObjectDescriptor;
    self.scriptErrorExpectedTypeDescriptor =
        stock_command.scriptErrorExpectedTypeDescriptor;
  }
  return result;
}

- (id)performDefaultImplementation {
  std::optional<AppleScript::ScopedCurrentScriptCommand> current_command;
  if (!AppleScript::GetCurrentScriptCommand()) {
    current_command.emplace(self);
  }

  AppleScript::TabSourceResult source = AppleScript::ExtractSourceTabs(
      self, _keySpecifier, /*allow_missing_location_for_empty_list=*/true);
  if (source.kind == AppleScript::TabSourceKind::kNotTab) {
    return [self forwardToStockCloneCommand];
  }
  if (source.kind == AppleScript::TabSourceKind::kError) {
    return nil;
  }

  if (self.scriptErrorNumber != NSNoScriptError) {
    return nil;
  }

  std::optional<DuplicateTabProperties> properties =
      ParseDuplicateTabProperties(self);
  if (!properties) {
    return nil;
  }

  std::optional<AppleScript::TabDestination> destination;
  if (self.arguments[AppleScript::kToLocationArgument]) {
    destination = AppleScript::ResolveTabDestination(
        self, AppleScript::Error::kDuplicateTabNotAllowed);
    if (!destination) {
      return nil;
    }
    if (!AppleScript::CanEditTabStrip(destination->browser.get())) {
      AppleScript::SetError(AppleScript::Error::kDuplicateTabNotAllowed);
      return nil;
    }
  }

  Profile* dest_profile =
      destination ? destination->browser->GetProfile() : nullptr;
  std::optional<std::vector<base::WeakPtr<content::WebContents>>>
      tabs_to_duplicate = ValidateSourceTabsForDuplicate(
          source.tabs, *properties, dest_profile);
  if (!tabs_to_duplicate) {
    return nil;
  }

  if (tabs_to_duplicate->empty()) {
    return source.is_multiple ? @[] : nil;
  }

  std::optional<AppleScript::TabInsertionCursor> cursor;
  base::WeakPtr<BrowserWindowInterface> dest_browser_weak;
  if (destination) {
    dest_browser_weak = destination->browser;
    cursor.emplace(*dest_browser_weak->GetTabStripModel(),
                   destination->insertion_index);
  }

  // When duplicating in place without `to`, track the most recently inserted
  // clone of each source tab so repeated entries (e.g. `{tab 1, tab 1}`) place
  // their copies left-to-right in the same order as the returned list.
  std::map<content::WebContents*, base::WeakPtr<content::WebContents>>
      last_clone_of;

  NSMutableArray<NSScriptObjectSpecifier*>* duplicated_specifiers =
      [NSMutableArray arrayWithCapacity:tabs_to_duplicate->size()];

  for (const base::WeakPtr<content::WebContents>& source_weak :
       *tabs_to_duplicate) {
    if (destination && !AppleScript::CanEditTabStrip(dest_browser_weak.get())) {
      AppleScript::SetError(AppleScript::Error::kDuplicateTabNotAllowed);
      return nil;
    }
    content::WebContents* source_wc = source_weak.get();
    std::optional<AppleScript::TabStripLocation> source_loc =
        AppleScript::FindTabStripLocation(source_wc);
    if (!source_loc) {
      continue;
    }

    BrowserWindowInterface* source_browser = &source_loc->browser.get();
    if (!destination && !AppleScript::CanEditTabStrip(source_browser)) {
      AppleScript::SetError(AppleScript::Error::kDuplicateTabNotAllowed);
      return nil;
    }
    if (!CanDuplicateTab(source_browser, source_loc->index, source_wc)) {
      continue;
    }

    base::WeakPtr<BrowserWindowInterface> target_browser_weak;
    WindowAppleScript* target_window = nil;
    if (destination) {
      if (source_browser->GetProfile() != dest_browser_weak->GetProfile()) {
        continue;
      }
      target_browser_weak = dest_browser_weak;
      target_window = destination->window;
    } else {
      target_browser_weak = source_browser->GetWeakPtr();
      target_window =
          [[WindowAppleScript alloc] initWithBrowser:source_browser];
    }

    const bool source_was_pinned =
        source_loc->tab_strip->IsTabPinned(source_loc->index);
    const bool source_was_muted = source_wc->IsAudioMuted();

    // Release `source_loc`'s `raw_ref`s before calling `Clone()`, which
    // notifies `WebContentsObserver::DidCloneToNewWebContents`.
    source_loc.reset();

    std::unique_ptr<content::WebContents> cloned_contents = source_wc->Clone();
    if (!cloned_contents) {
      continue;
    }

    // Re-validate `target_browser_weak` after `Clone()`, whose observer
    // notifications may have closed the target browser or started a drag.
    if (!AppleScript::CanEditTabStrip(target_browser_weak.get())) {
      AppleScript::SetError(AppleScript::Error::kDuplicateTabNotAllowed);
      return nil;
    }

    const bool should_pin = properties->pinned.value_or(source_was_pinned);
    TabStripModel* target_strip = target_browser_weak->GetTabStripModel();
    base::WeakPtr<content::WebContents> cloned_weak =
        cloned_contents->GetWeakPtr();

    if (destination) {
      InsertClonedTabAtDestination(target_strip, std::move(cloned_contents),
                                   should_pin, *cursor);
    } else if (!InsertClonedTabInPlace(target_strip, source_weak,
                                       std::move(cloned_contents), should_pin,
                                       last_clone_of)) {
      continue;
    }

    FinalizeClonedWebContents(cloned_weak, target_browser_weak, should_pin,
                              source_was_muted, *properties);

    if (cloned_weak) {
      TabAppleScript* cloned_tab =
          [[TabAppleScript alloc] initWithWebContents:cloned_weak.get()];
      [cloned_tab setContainer:target_window
                      property:AppleScript::kTabsProperty];
      if (NSScriptObjectSpecifier* spec = cloned_tab.objectSpecifier) {
        [duplicated_specifiers addObject:spec];
      }
    }
  }

  if (source.is_multiple) {
    return duplicated_specifiers;
  }
  return duplicated_specifiers.firstObject;
}

@end
