// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/accessibility/platform/inspect/ax_event_recorder_mac.h"

#include <ApplicationServices/ApplicationServices.h>
#import <Cocoa/Cocoa.h>

#include <algorithm>
#include <string>

#include "base/apple/bridging.h"
#include "base/apple/foundation_util.h"
#include "base/apple/scoped_cftyperef.h"
#include "base/logging.h"
#include "base/run_loop.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/strings/sys_string_conversions.h"
#include "ui/accessibility/platform/ax_platform_node.h"
#include "ui/accessibility/platform/ax_platform_tree_manager.h"
#include "ui/accessibility/platform/ax_private_webkit_constants_mac.h"
#include "ui/accessibility/platform/ax_utils_mac.h"
#include "ui/accessibility/platform/inspect/ax_element_wrapper_mac.h"
#include "ui/accessibility/platform/inspect/ax_inspect_utils_mac.h"
#include "ui/accessibility/platform/inspect/ax_tree_formatter_mac.h"
#include "ui/gfx/native_ui_types.h"

using base::apple::CFToNSPtrCast;

namespace ui {

namespace {

// Accessibility identifier assigned to windows that fall outside the recording
// scope passed to the AXEventRecorderMac constructor. An AXUIElementRef cannot
// be mapped back to its in-process NSWindow through public API, but the
// identifier of an element's window can be read through kAXIdentifierAttribute,
// which makes it possible to classify event targets by window.
NSString* const kOutOfScopeWindowIdentifier =
    @"ChromeAXEventRecorderOutOfScopeWindow";

// Returns true if `window` is `scope_window` or one of its descendant child
// windows (or sheets).
bool IsWindowInScope(NSWindow* window, NSWindow* scope_window) {
  for (NSWindow* ancestor = window; ancestor;
       ancestor = ancestor.parentWindow ?: ancestor.sheetParent) {
    if (ancestor == scope_window) {
      return true;
    }
  }
  return false;
}

}  // namespace

// Callback function registered using AXObserverCreate.
static void EventReceivedThunk(AXObserverRef observer_ref,
                               AXUIElementRef element,
                               CFStringRef notification,
                               CFDictionaryRef user_info,
                               void* refcon) {
  AXEventRecorderMac* this_ptr = static_cast<AXEventRecorderMac*>(refcon);
  this_ptr->EventReceived(element, notification, user_info);
}

AXEventRecorderMac::AXEventRecorderMac(
    base::WeakPtr<AXPlatformTreeManager> manager,
    base::ProcessId pid,
    const AXTreeSelector& selector,
    NSWindow* scope_window)
    : manager_(manager),
      scope_window_(scope_window),
      observer_run_loop_source_(nullptr) {
  base::apple::ScopedCFTypeRef<AXUIElementRef> node;
  if (pid) {
    node.reset(AXUIElementCreateApplication(pid));
    if (!node) {
      LOG(FATAL) << "Failed to get AXUIElement for pid " << pid;
    }
  } else {
    std::tie(node, pid) = FindAXUIElement(selector);
    if (!node) {
      LOG(FATAL) << "Failed to get AXUIElement for selector";
    }
  }

  if (kAXErrorSuccess !=
      AXObserverCreateWithInfoCallback(pid, EventReceivedThunk,
                                       observer_ref_.InitializeInto())) {
    LOG(FATAL) << "Failed to create AXObserverRef";
  }

  // Get an AXUIElement for the Chrome application.
  application_ = std::move(node);
  if (!application_.get())
    LOG(FATAL) << "Failed to create AXUIElement for application.";

  // Add the notifications we care about to the observer.
  static NSArray* notifications = @[
    NSAccessibilityAnnouncementRequestedNotification,
    NSAccessibilityApplicationActivatedNotification,
    NSAccessibilityApplicationDeactivatedNotification,
    NSAccessibilityApplicationHiddenNotification,
    NSAccessibilityApplicationShownNotification,
    NSAccessibilityAutocorrectionOccurredNotification,
    NSAccessibilityCreatedNotification,
    NSAccessibilityDrawerCreatedNotification,
    CFToNSPtrCast(kAXElementBusyChangedNotification),
    CFToNSPtrCast(kAXExpandedChangedNotification),
    NSAccessibilityFocusedUIElementChangedNotification,
    NSAccessibilityFocusedWindowChangedNotification,
    NSAccessibilityHelpTagCreatedNotification,
    CFToNSPtrCast(kAXInvalidStatusChangedNotification),
    NSAccessibilityLayoutChangedNotification,
    CFToNSPtrCast(kAXLiveRegionChangedNotification),
    CFToNSPtrCast(kAXLiveRegionCreatedNotification),
    CFToNSPtrCast(kAXLoadCompleteNotification),
    NSAccessibilityMainWindowChangedNotification,
    CFToNSPtrCast(kAXMenuClosedNotification),
    CFToNSPtrCast(kAXMenuItemSelectedNotification),
    CFToNSPtrCast(kAXMenuOpenedNotification),
    NSAccessibilityMovedNotification,
    NSAccessibilityResizedNotification,
    NSAccessibilityRowCollapsedNotification,
    NSAccessibilityRowCountChangedNotification,
    NSAccessibilityRowExpandedNotification,
    NSAccessibilitySelectedCellsChangedNotification,
    NSAccessibilitySelectedChildrenChangedNotification,
    NSAccessibilitySelectedChildrenMovedNotification,
    NSAccessibilitySelectedColumnsChangedNotification,
    NSAccessibilitySelectedRowsChangedNotification,
    NSAccessibilitySelectedTextChangedNotification,
    NSAccessibilitySheetCreatedNotification,
    NSAccessibilityTitleChangedNotification,
    NSAccessibilityUIElementDestroyedNotification,
    NSAccessibilityUnitsChangedNotification,
    NSAccessibilityValueChangedNotification,
    NSAccessibilityWindowCreatedNotification,
    NSAccessibilityWindowDeminiaturizedNotification,
    NSAccessibilityWindowMiniaturizedNotification,
    NSAccessibilityWindowMovedNotification,
    NSAccessibilityWindowResizedNotification,
  ];

  for (NSString* notification : notifications) {
    AddNotification(notification);
  }

  // Add the observer to the current message loop.
  observer_run_loop_source_ = AXObserverGetRunLoopSource(observer_ref_.get());
  CFRunLoopAddSource(CFRunLoopGetCurrent(), observer_run_loop_source_,
                     kCFRunLoopDefaultMode);
}

AXEventRecorderMac::~AXEventRecorderMac() {
  CFRunLoopRemoveSource(CFRunLoopGetCurrent(), observer_run_loop_source_,
                        kCFRunLoopDefaultMode);

  // Remove the markers applied by UpdateWindowScopeMarkers().
  if (scope_window_) {
    for (NSWindow* window in NSApp.windows) {
      if ([window.accessibilityIdentifier
              isEqualToString:kOutOfScopeWindowIdentifier]) {
        window.accessibilityIdentifier = nil;
      }
    }
  }
}

void AXEventRecorderMac::AddNotification(NSString* notification) {
  AXObserverAddNotification(observer_ref_.get(), application_.get(),
                            base::apple::NSToCFPtrCast(notification), this);
}

void AXEventRecorderMac::UpdateWindowScopeMarkers() {
  // Setting accessibilityIdentifier is a plain stored property on
  // NSAccessibilityProtocol; AppKit does not post an accessibility
  // notification when it changes, so it is safe to assign unconditionally on
  // every call.
  for (NSWindow* window in NSApp.windows) {
    window.accessibilityIdentifier = IsWindowInScope(window, scope_window_)
                                         ? nil
                                         : kOutOfScopeWindowIdentifier;
  }
}

bool AXEventRecorderMac::IsElementInWindowScope(AXUIElementRef element) {
  if (!scope_window_) {
    return true;
  }

  // Windows may be created at any time during a test (e.g. menus), so refresh
  // the markers before classifying the event target.
  UpdateWindowScopeMarkers();

  // Resolve the element's window. Window elements themselves don't expose
  // kAXWindowAttribute, so fall back to the element in that case.
  AXElementWrapper element_wrapper((__bridge id)element);
  AXOptionalNSObject window =
      element_wrapper.GetAttributeValue(NSAccessibilityWindowAttribute);
  id window_element =
      window.HasValue() && *window ? *window : (__bridge id)element;

  AXOptionalNSObject identifier =
      AXElementWrapper(window_element)
          .GetAttributeValue(NSAccessibilityIdentifierAttribute);
  if (!identifier.HasValue()) {
    // Be conservative: when the window can't be classified (e.g. the element
    // is already gone), leave it to downstream filtering.
    return true;
  }
  NSString* identifier_string = base::apple::ObjCCast<NSString>(*identifier);
  return ![identifier_string isEqualToString:kOutOfScopeWindowIdentifier];
}

std::string AXEventRecorderMac::SerializeElement(id element) {
  auto formatter = AXTreeFormatterMac();
  formatter.SetPropertyFilters(property_filters_,
                               AXTreeFormatter::kFiltersDefaultSet);

  gfx::NativeViewAccessible element_accessible(element);
  std::string element_str =
      formatter.FormatTree(formatter.BuildNode(element_accessible));

  // Element dumps contain a new line character at the end, remove it.
  if (!element_str.empty() && element_str.back() == '\n') {
    element_str.pop_back();
  }

  return element_str;
}

std::string AXEventRecorderMac::SerializeTextMarkerRangeDescription(
    id marker_range,
    id element) {
  if (!IsAXTextMarkerRange(marker_range) || (!element)) {
    return "";
  }

  AXElementWrapper ax_element(element);
  AXOptionalNSObject text = ax_element.GetParameterizedAttributeValue(
      CFToNSPtrCast(kAXStringForTextMarkerRangeParameterizedAttribute),
      marker_range);
  if (text.HasValue()) {
    NSString* text_string = base::apple::ObjCCast<NSString>(*text);
    if (text_string.length) {
      return "'" + base::SysNSStringToUTF8(text_string) + "'";
    }
  }

  // When the anchor and focus text marker are the same, print
  // the anchor element.
  id start_marker = AXTextMarkerRangeStart(marker_range);
  if (start_marker) {
    AXOptionalNSObject start_element =
        ax_element.GetParameterizedAttributeValue(
            CFToNSPtrCast(kAXUIElementForTextMarkerParameterizedAttribute),
            start_marker);
    if (*start_element && start_element.HasValue()) {
      std::string element_str = SerializeElement(*start_element);
      return "Zero-width text marker range in <" + element_str + ">";
    }
  }
  return "<error>";
}

void AXEventRecorderMac::EventReceived(AXUIElementRef element,
                                       CFStringRef notification,
                                       CFDictionaryRef user_info) {
  std::string notification_str = base::SysCFStringRefToUTF8(notification);

  if (notification_str == "AXApplicationDeactivated") {
    // The application deactivated event is used as an end-of-test signal
    // because it never occurs in tests.
    has_seen_end_of_test_sentinel_ = true;
    if (end_of_test_loop_runner_) {
      end_of_test_loop_runner_->Quit();
    }
    return;
  }

  if (!IsElementInWindowScope(element)) {
    return;
  }

  AXPlatformNode* ax_platform_node = GetAXPlatformNode(element, manager_);

  bool is_web_content = ax_platform_node && ax_platform_node->IsWebContent();
  if (only_web_events_ && !is_web_content) {
    return;
  }

  // Log the AXNodeData for incoming events, for easier debugging.
  if (ax_platform_node) {
    DVLOG(1) << "Receiving event: " << notification_str
             << " with AXNodeData: " << ax_platform_node->ToString();
  }

  std::string element_str = SerializeElement((__bridge id)element);
  std::string log = base::StringPrintf("%s on %s", notification_str.c_str(),
                                       element_str.c_str());

  if (notification_str ==
      base::SysNSStringToUTF8(NSAccessibilitySelectedTextChangedNotification)) {
    const std::string serialized_info =
        SerializeTextSelectionChangedProperties(user_info);
    if (!serialized_info.empty()) {
      log += " " + serialized_info;
    }
  }

  OnEvent(log);
}

std::string AXEventRecorderMac::SerializeTextSelectionChangedProperties(
    CFDictionaryRef user_info) {
  if (user_info == nil) {
    return {};
  }

  NSDictionary* ns_user_info = CFToNSPtrCast(user_info);
  std::vector<std::string> serialized_info;
  for (NSString* key in ns_user_info) {
    NSNumber* value = base::apple::ObjCCast<NSNumber>(ns_user_info[key]);
    std::string value_string;
    if ([key isEqual:NSAccessibilityTextStateChangeTypeKey]) {
      value_string =
          ToString(static_cast<AXTextStateChangeType>(value.intValue));
    } else if ([key isEqual:NSAccessibilityTextSelectionDirection]) {
      value_string =
          ToString(static_cast<AXTextSelectionDirection>(value.intValue));
    } else if ([key isEqual:NSAccessibilityTextSelectionGranularity]) {
      value_string =
          ToString(static_cast<AXTextSelectionGranularity>(value.intValue));
    } else if ([key isEqual:NSAccessibilityTextEditType]) {
      value_string = ToString(static_cast<AXTextEditType>(value.intValue));
    } else if ([key isEqual:NSAccessibilityTextStateSyncKey]) {
      value_string = value.boolValue ? "true" : "false";
    } else if ([key isEqual:NSAccessibilityTextSelectionChangedFocus]) {
      value_string = value.boolValue ? "true" : "false";
    } else if ([key isEqual:NSAccessibilityTextChangeElement]) {
      value_string = "<" + SerializeElement(ns_user_info[key]) + ">";
    } else if ([key isEqual:CFToNSPtrCast(
                                kAXSelectedTextMarkerRangeAttribute)]) {
      value_string = SerializeTextMarkerRangeDescription(
          ns_user_info[key], ns_user_info[NSAccessibilityTextChangeElement]);
    } else {
      continue;
    }
    serialized_info.push_back(base::SysNSStringToUTF8(key) + "=" +
                              value_string);
  }

  // Always sort the info so that we don't depend on CFDictionary for
  // consistent output ordering.
  std::sort(serialized_info.begin(), serialized_info.end());

  return "user_info={" + base::JoinString(serialized_info, " ") + "}";
}

void AXEventRecorderMac::WaitForDoneRecording() {
  if (!manager_) {
    return;
  }
  manager_->FireSentinelEventForTesting();  // IN-TEST
  if (has_seen_end_of_test_sentinel_) {
    return;
  }

  end_of_test_loop_runner_ = std::make_unique<base::RunLoop>();
  end_of_test_loop_runner_->Run();
}

}  // namespace ui
