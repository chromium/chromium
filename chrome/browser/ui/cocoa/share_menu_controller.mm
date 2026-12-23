// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/ui/cocoa/share_menu_controller.h"

#include <cstdint>

#include "base/apple/foundation_util.h"
#include "base/functional/bind.h"
#include "base/mac/mac_util.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_macros.h"
#include "base/strings/escape.h"
#include "base/strings/sys_string_conversions.h"
#include "base/threading/hang_watcher.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/global_keyboard_shortcuts_mac.h"
#include "chrome/browser/platform_util.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#import "chrome/browser/ui/cocoa/accelerators_cocoa.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/grit/generated_resources.h"
#include "components/omnibox/browser/location_bar_model.h"
#include "content/public/browser/web_contents.h"
#include "net/base/apple/url_conversions.h"
#include "ui/base/accelerators/platform_accelerator_cocoa.h"
#include "ui/base/base_window.h"
#import "ui/base/cocoa/macos27_sdk.h"
#include "ui/base/l10n/l10n_util_mac.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/mac/coordinate_conversion.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/snapshot/snapshot.h"
#include "ui/views/view.h"

// Private method, used to identify instantiated services.
@interface NSSharingService (ExposeName)
@property(readonly) NSString* name;
@end

namespace {

// The reminder service doesn't have a convenient NSSharingServiceName*
// constant.
NSString* const kRemindersSharingServiceName =
    @"com.apple.reminders.RemindersShareExtension";

bool CanShare() {
  BrowserWindowInterface* last_active_browser =
      GlobalBrowserCollection::GetInstance()->GetLastActiveBrowser();
  return last_active_browser &&
         LocationBarModel::From(last_active_browser)->ShouldDisplayURL() &&
         last_active_browser->GetTabStripModel()->GetActiveWebContents() &&
         last_active_browser->GetTabStripModel()
             ->GetActiveWebContents()
             ->GetLastCommittedURL()
             .is_valid();
}

}  // namespace

@implementation ShareMenuController {
  // The following three ivars are provided to the system via NSSharingService
  // delegates. They're needed for the transition animation, and to provide a
  // screenshot of the shared site for services that support it.
  NSWindow* __weak _windowForShare;
  NSRect _rectForShare;
  NSImage* __strong _snapshotForShare;

  // The Reminders share extension reads title/URL from the currently active
  // activity.
  NSUserActivity* __strong _activity;

  // The sharing service associated with the latest share request, used so a
  // late delegate callback from an earlier service does not clear transition
  // data belonging to a newer share.
  NSSharingService* __weak _activeSharingService;

  // Monotonically increasing ID for in-flight share requests so stale async
  // snapshot callbacks are ignored if a newer share starts.
  uint64_t _shareRequestId;
}

// NSMenuDelegate

- (BOOL)menuHasKeyEquivalent:(NSMenu*)menu
                    forEvent:(NSEvent*)event
                      target:(id*)target
                      action:(SEL*)action {
  // Load the menu if it hasn't loaded already.
  if (!menu.numberOfItems) {
    // Only populate the "Email Link" item, as it is the only item with a key
    // equivalent. We defer the expensive population of sharing services until
    // the menu is actually opened (see menuNeedsUpdate:).
    // This prevents hangs on key presses when the menu is not open.
    // See https://crbug.com/40829755.
    NSMenuItem* email = [[NSMenuItem alloc]
        initWithTitle:l10n_util::GetNSString(IDS_EMAIL_LINK_MAC)
               action:@selector(emailLink:)
        keyEquivalent:[self keyEquivalentForMail]];
    email.target = self;
    [menu addItem:email];
  }
  // Per tapted@'s comment in BookmarkMenuCocoaController, it's fine
  // to return NO here if an item will handle this. This is why it's
  // necessary to ensure the menu is loaded above.
  return NO;
}

- (void)menuNeedsUpdate:(NSMenu*)menu {
  [menu removeAllItems];

  // Fetching sharing services can take unbounded time since ShareKit enumerates
  // sharing service plugins from the filesystem. This can hang due to TCC
  // (Transparency, Consent, and Control) permissions or slow disk I/O. Never
  // consider the current WatchHangsInScope as hung. HangWatching will resume
  // when the next task is pumped. See https://crbug.com/40829755.
  base::HangWatcher::InvalidateActiveExpectations();

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
  // Using a real URL instead of empty string to avoid system log about relative
  // URLs in the pasteboard. This URL will not actually be shared to, just used
  // to fetch sharing services that can handle the NSURL type.
  //
  // +[NSSharingService sharingServicesForItems:] is deprecated in macOS 13, but
  // the replacement is not adequate for our usage. It creates a menu item that
  // shows a picker that we're not in control of, and conflicts with existing
  // menu items. See https://crbug.com/40846334 for the investigation into the
  // replacement API and why it can't be used.
  NSArray* services = [NSSharingService
      sharingServicesForItems:@[ [NSURL URLWithString:@"https://google.com"] ]];
#pragma clang diagnostic pop
  NSMenuItem* email = [[NSMenuItem alloc]
      initWithTitle:l10n_util::GetNSString(IDS_EMAIL_LINK_MAC)
             action:@selector(emailLink:)
      keyEquivalent:[self keyEquivalentForMail]];
  email.target = self;
  [menu addItem:email];
  for (NSSharingService* service in services) {
    // Email share service causes mysterious crashes, so share directly.
    // See https://crbug.com/356643975
    if ([service.name isEqualToString:NSSharingServiceNameComposeEmail]) {
      continue;
    }
    // Don't include "Add to Reading List".
    if ([service.name
            isEqualToString:NSSharingServiceNameAddToSafariReadingList]) {
      continue;
    }
    NSMenuItem* item = [self menuItemForService:service];
    [menu addItem:item];
  }
  NSMenuItem* moreItem = [[NSMenuItem alloc]
      initWithTitle:l10n_util::GetNSString(IDS_SHARING_MORE_MAC)
             action:@selector(openSharingPrefs:)
      keyEquivalent:@""];
  moreItem.target = self;
  moreItem.image = [self moreImage];
  if (@available(macOS 27, *)) {
    moreItem.preferredImageVisibility = NSMenuItemImageVisibilityVisible;
  }
  [menu addItem:moreItem];
}

// NSMenuItemValidation

- (BOOL)validateMenuItem:(NSMenuItem*)menuItem {
  if (menuItem.action == @selector(openSharingPrefs:)) {
    return YES;
  }

  return CanShare();
}

// NSSharingServiceDelegate

- (void)sharingService:(NSSharingService*)service
         didShareItems:(NSArray*)items {
  UMA_HISTOGRAM_BOOLEAN("Mac.FileMenuNativeShare", true);
  if (service == _activeSharingService) {
    [self clearTransitionData];
  }
}

- (void)sharingService:(NSSharingService*)service
    didFailToShareItems:(NSArray*)items
                  error:(NSError*)error {
  UMA_HISTOGRAM_BOOLEAN("Mac.FileMenuNativeShare", false);
  if (service == _activeSharingService) {
    [self clearTransitionData];
  }
}

- (NSRect)sharingService:(NSSharingService*)service
    sourceFrameOnScreenForShareItem:(id)item {
  return _rectForShare;
}

- (NSWindow*)sharingService:(NSSharingService*)service
    sourceWindowForShareItems:(NSArray*)items
          sharingContentScope:(NSSharingContentScope*)scope {
  *scope = NSSharingContentScopeFull;
  return _windowForShare;
}

- (NSImage*)sharingService:(NSSharingService*)service
    transitionImageForShareItem:(id)item
                    contentRect:(NSRect*)contentRect {
  return _snapshotForShare;
}

// Private methods

- (void)grabSnapshotForWindow:(NSWindow*)window
                         rect:(const gfx::Rect&)rect
                     callback:(base::OnceCallback<void(NSImage*)>)callback {
  ui::GrabWindowSnapshot(
      gfx::NativeWindow(window), rect,
      base::BindOnce(
          [](base::OnceCallback<void(NSImage*)> callback, gfx::Image image) {
            std::move(callback).Run(image.IsEmpty() ? nil : image.ToNSImage());
          },
          std::move(callback)));
}

// Saves details required by delegate methods for the transition animation, and
// calls the provided closure when done (unless superseded by a newer request).
- (void)saveTransitionDataFromBrowser:(BrowserWindowInterface*)browser
                            requestId:(uint64_t)requestId
                         whenComplete:(base::OnceClosure)closure {
  _windowForShare = browser->GetWindow()->GetNativeWindow().GetNativeNSWindow();
  BrowserView* browserView = BrowserView::GetBrowserViewForBrowser(browser);
  if (!browserView) {
    std::move(closure).Run();
    return;
  }

  views::View* contentsView = browserView->contents_container();
  if (!contentsView) {
    std::move(closure).Run();
    return;
  }

  gfx::Rect screenRect = contentsView->bounds();
  views::View::ConvertRectToScreen(browserView, &screenRect);

  _rectForShare = ScreenRectToNSRect(screenRect);

  gfx::Rect rectInWidget =
      browserView->ConvertRectToWidget(contentsView->bounds());
  [self
      grabSnapshotForWindow:_windowForShare
                       rect:rectInWidget
                   callback:base::BindOnce(
                                [](ShareMenuController* controller,
                                   uint64_t requestId,
                                   base::OnceClosure closure, NSImage* image) {
                                  if (controller->_shareRequestId !=
                                      requestId) {
                                    return;
                                  }
                                  controller->_snapshotForShare = image;
                                  std::move(closure).Run();
                                },
                                self, requestId, std::move(closure))];
}

- (void)clearTransitionData {
  _windowForShare = nil;
  _rectForShare = NSZeroRect;
  _snapshotForShare = nil;
  _activeSharingService = nil;
  [_activity invalidate];
  _activity = nil;
}

// Performs the share action using the sharing service represented by |sender|.
- (void)performShare:(NSMenuItem*)sender {
  // The active window or tab may have changed or closed while the Share menu
  // was open, after `validateMenuItem:` already enabled this item.
  if (!CanShare()) {
    return;
  }
  BrowserWindowInterface* browser =
      GlobalBrowserCollection::GetInstance()->GetLastActiveBrowser();
  CHECK(browser);

  content::WebContents* contents =
      browser->GetTabStripModel()->GetActiveWebContents();
  CHECK(contents);
  NSURL* url = net::NSURLWithGURL(contents->GetLastCommittedURL());
  NSString* title = base::SysUTF16ToNSString(contents->GetTitle());

  NSSharingService* service =
      base::apple::ObjCCastStrict<NSSharingService>(sender.representedObject);
  service.delegate = self;
  service.subject = title;

  [self clearTransitionData];
  _activeSharingService = service;
  const uint64_t requestId = ++_shareRequestId;

  if ([service.name isEqual:kRemindersSharingServiceName]) {
    _activity = [[NSUserActivity alloc]
        initWithActivityType:NSUserActivityTypeBrowsingWeb];
    // webpageURL must be http or https or an exception is thrown.
    if ([url.scheme hasPrefix:@"http"]) {
      _activity.webpageURL = url;
    }
    _activity.title = title;
    [_activity becomeCurrent];
  }
  [self saveTransitionDataFromBrowser:browser
                            requestId:requestId
                         whenComplete:base::BindOnce(
                                          [](ShareMenuController* controller,
                                             NSSharingService* service,
                                             NSURL* url,
                                             base::WeakPtr<content::WebContents>
                                                 weakContents) {
                                            if (!weakContents ||
                                                !controller->_windowForShare ||
                                                !controller->_windowForShare
                                                     .visible) {
                                              [controller clearTransitionData];
                                              return;
                                            }
                                            [service performWithItems:@[ url ]];
                                          },
                                          self, service, url,
                                          contents->GetWeakPtr())];
}

// Opens the "Sharing" subpane of the "Extensions" macOS preference pane.
- (void)openSharingPrefs:(NSMenuItem*)sender {
  base::mac::OpenSystemSettingsPane(
      base::mac::SystemSettingsPane::kGeneral_LoginItems_Extensions_Sharing);
}

- (void)emailLink:(id)sender {
  // The active window or tab may have changed or closed while the Share menu
  // was open, after `validateMenuItem:` already enabled this item.
  if (!CanShare()) {
    return;
  }
  BrowserWindowInterface* browser =
      GlobalBrowserCollection::GetInstance()->GetLastActiveBrowser();
  CHECK(browser);

  content::WebContents* contents =
      browser->GetTabStripModel()->GetActiveWebContents();
  CHECK(contents);
  std::string title = base::EscapeQueryParamValue(
      base::UTF16ToUTF8(contents->GetTitle()), false);
  std::string pageUrl = base::EscapeQueryParamValue(
      contents->GetLastCommittedURL().spec(), false);
  std::string mailto =
      std::string("mailto:?subject=%20") + title + "&body=%0A%0A" + pageUrl;
  platform_util::OpenExternal(GURL(mailto));
}

// Returns the image to be used for the "More..." menu item, or nil on macOS
// version where this private method is unsupported.
- (NSImage*)moreImage {
  if ([NSSharingServicePicker
          respondsToSelector:@selector(sharedMoreMenuImage)]) {
    return
        [NSSharingServicePicker performSelector:@selector(sharedMoreMenuImage)];
  }
  return nil;
}

// Creates a menu item that calls |service| when invoked.
- (NSMenuItem*)menuItemForService:(NSSharingService*)service {
  NSMenuItem* item = [[NSMenuItem alloc] initWithTitle:service.menuItemTitle
                                                action:@selector(performShare:)
                                         keyEquivalent:@""];
  item.target = self;
  item.image = service.image;
  if (@available(macOS 27, *)) {
    item.preferredImageVisibility = NSMenuItemImageVisibilityVisible;
  }
  item.representedObject = service;
  return item;
}

- (NSString*)keyEquivalentForMail {
  ui::Accelerator accelerator;
  bool found = GetDefaultMacAcceleratorForCommandId(IDC_EMAIL_PAGE_LOCATION,
                                                    &accelerator);
  CHECK(found, base::NotFatalUntil::M162);
  return GetKeyEquivalentAndModifierMaskFromAccelerator(accelerator)
      .keyEquivalent;
}

@end
