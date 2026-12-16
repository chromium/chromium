// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/app_shim/app_shim_delegate.h"

#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/memory/raw_ptr.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/app_shim/app_shim_controller.h"
#import "chrome/services/mac_notifications/mac_notification_service_un.h"
#include "net/base/apple/url_conversions.h"
#include "net/base/filename_util.h"
#include "url/gurl.h"

@implementation AppShimDelegate {
  raw_ptr<AppShimController> _appShimController;  // Weak, owns |this|
}

- (instancetype)initWithController:(AppShimController*)controller {
  if (self = [super init]) {
    _appShimController = controller;
  }
  return self;
}

- (void)applicationDidFinishLaunching:(NSNotification*)notification {
  id user_notification = [notification.userInfo
      objectForKey:NSApplicationLaunchUserNotificationKey];
  _appShimController->OnAppFinishedLaunching(user_notification != nil);
}

- (void)application:(NSApplication*)app openURLs:(NSArray<NSURL*>*)urls {
  // Partition local `file://` URLs into `files` while sending both files and
  // non-file URLs together in one atomic launch/IPC.
  std::vector<base::FilePath> files_to_open;
  std::vector<GURL> urls_to_open;
  for (NSURL* url in urls) {
    GURL gurl = net::GURLWithNSURL(url);
    if (!gurl.is_valid()) {
      continue;
    }
    if (gurl.SchemeIsFile()) {
      // Only local file:// URLs convert to a FilePath; drop others (e.g.
      // remote file:// URLs). Also drop bare file:// URLs that canonicalize to
      // "/": the filesystem root is not an openable file and cannot match a web
      // app file handler, so forwarding it would only trigger a spurious app
      // launch.
      base::FilePath file_path;
      if (net::FileURLToFilePath(gurl, &file_path) &&
          file_path.value() != "/") {
        files_to_open.push_back(std::move(file_path));
      }
      continue;
    }
    urls_to_open.push_back(std::move(gurl));
  }
  if (!files_to_open.empty() || !urls_to_open.empty()) {
    _appShimController->OpenFilesAndUrls(files_to_open, urls_to_open);
  }
  [app replyToOpenOrPrint:NSApplicationDelegateReplySuccess];
}

- (void)applicationWillBecomeActive:(NSNotification*)notification {
  return _appShimController->host()->FocusApp();
}

- (BOOL)applicationShouldHandleReopen:(NSApplication*)sender
                    hasVisibleWindows:(BOOL)flag {
  // We want to ignore "re-open" events triggered by the default click action on
  // a notification. Unfortunately there doesn't appear to be a good way to
  // detect specifically those re-open events, so instead we ignore re-open
  // events for a short time after handling such a notification action.
  // See https://crbug.com/330202394 for more details.
  // Note that this unfortunately does not keep the app shim itself from being
  // activated by the OS. This merely prevents unexpected windows from being
  // opened.
  if (_appShimController->notification_service_un() &&
      _appShimController->notification_service_un()
          ->DidRecentlyHandleClickAction()) {
    return YES;
  }

  _appShimController->host()->ReopenApp();
  return YES;
}

- (BOOL)validateUserInterfaceItem:(id<NSValidatedUserInterfaceItem>)item {
  SEL action = [item action];
  if (action == @selector(commandDispatch:)) {
    NSInteger tag = [item tag];
    if (tag == IDC_WEB_APP_SETTINGS || tag == IDC_NEW_WINDOW) {
      return YES;
    }
  }
  return NO;
}

- (void)commandDispatch:(id)sender {
  NSInteger tag = [sender tag];
  NSLog(@"Dispatching: %d", int(tag));
  _appShimController->CommandDispatch(tag);
}

- (NSMenu*)applicationDockMenu:(NSApplication*)sender {
  return _appShimController->GetApplicationDockMenu();
}

// Called when the app is shutting down. Used to persist the current state of
// the app.
- (void)applicationWillTerminate:(NSNotification*)aNotification {
  _appShimController->ApplicationWillTerminate();
}

- (void)enableAccessibilitySupport:
    (chrome::mojom::AppShimScreenReaderSupportMode)mode {
  _appShimController->host()->EnableAccessibilitySupport(mode);
}

@end
